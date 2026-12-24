/* Host emulator adapter for AT+UNROOM (SoftAP single-room UzeNet relay).
 * Uses the exact same third_party/uzenet/src/un_room_core.c as the ESP8266.
 * Lazily allocates UrRoomCore (~2.5 KiB) only in HOST/AUTO mode; 0 B idle.
 *
 * Multi-instance UDP loopback: binds TCP (UR_OPEN -> 68B UNCT ticket) and UDP
 * (UNR2 relay) on 127.0.0.1:(43810 + slot) so 2-4 cuzebox-ex processes on the
 * same machine can play together using the exact same UnEndpoint / UrClient
 * protocol as real ESP8266 SoftAP hardware. */
#include "third_party/uzenet/include/un_room_core.h"

static uint8_t     ulr_mode;
static uint8_t     ulr_slot;
static uint8_t     ulr_bound;
static UrRoomCore *ulr_room;
static ESP_SOCKET  ulr_tcp_fd = ESP_INVALID_SOCKET;
static ESP_SOCKET  ulr_udp_fd = ESP_INVALID_SOCKET;

static uint16_t ulr_port(void) {
    return (uint16_t)(UNROOM_DEFAULT_PORT + ulr_slot);
}

static uint64_t ulr_host_now_us(void *user) {
    (void)user;
    return (uint64_t)un_ms * 1000ULL;
}

static int ulr_host_rand(void *user, uint8_t *out, size_t len) {
    (void)user;
    for (size_t i = 0; i < len; i += 4u) {
        uint32_t v = ucp_host_trng(NULL);
        size_t n = (len - i < 4u) ? (len - i) : 4u;
        memcpy(out + i, &v, n);
    }
    return 1;
}

static void ulr_close_sock(ESP_SOCKET *fd) {
    if (*fd == ESP_INVALID_SOCKET) return;
#ifdef _WIN32
    closesocket(*fd);
#else
    close(*fd);
#endif
    *fd = ESP_INVALID_SOCKET;
}

static int ulr_set_nonblock(ESP_SOCKET fd) {
#ifdef _WIN32
    u_long nb = 1;
    return ioctlsocket(fd, FIONBIO, &nb) == 0 ? 0 : -1;
#else
    int fl = fcntl(fd, F_GETFL, 0);
    return (fl >= 0 && fcntl(fd, F_SETFL, fl | O_NONBLOCK) == 0) ? 0 : -1;
#endif
}

static void ulr_host_send_udp(void *user, const ur_core_addr_t *to,
                              const uint8_t *pkt, size_t len) {
    (void)user;
    if (ulr_udp_fd == ESP_INVALID_SOCKET || !to) return;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    memcpy(&sa.sin_addr.s_addr, to->ip, 4);
    sa.sin_port = htons(to->port_le);
    (void)sendto(ulr_udp_fd, (const char *)pkt, (int)len, 0,
                 (struct sockaddr *)&sa, sizeof(sa));
}

static UrRoomCorePlatform ulr_host_plat(void) {
    UrRoomCorePlatform pl = { NULL, ulr_host_now_us, ulr_host_rand, ulr_host_send_udp };
    return pl;
}

static void ulr_close_sockets(void) {
    ulr_close_sock(&ulr_tcp_fd);
    ulr_close_sock(&ulr_udp_fd);
}

static bool ulr_start_host_sockets(void) {
    if (ulr_bound && ulr_tcp_fd != ESP_INVALID_SOCKET && ulr_udp_fd != ESP_INVALID_SOCKET)
        return true;
    if (!ulr_room) {
        ulr_room = (UrRoomCore *)calloc(1, sizeof(*ulr_room));
        if (!ulr_room) return false;
    }
    ulr_close_sockets();
    ulr_tcp_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ulr_udp_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (ulr_tcp_fd == ESP_INVALID_SOCKET || ulr_udp_fd == ESP_INVALID_SOCKET) {
        ulr_close_sockets();
        return false;
    }
    int one = 1;
    setsockopt(ulr_tcp_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    setsockopt(ulr_udp_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(ulr_port());
    if (bind(ulr_tcp_fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        listen(ulr_tcp_fd, 4) != 0 ||
        bind(ulr_udp_fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        ulr_set_nonblock(ulr_tcp_fd) != 0 ||
        ulr_set_nonblock(ulr_udp_fd) != 0) {
        ulr_close_sockets();
        return false;
    }
    ulr_bound = 1u;
    return true;
}

static int ulr_host_remote_open(const uint8_t req[UR_REQUEST], uint8_t reply[UR_TICKET]) {
    ESP_SOCKET fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == ESP_INVALID_SOCKET) return -1;
#ifdef _WIN32
    DWORD tv = 500;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof(tv));
#else
    struct timeval tv = { 0, 500000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(ulr_port());
    int ok = -1;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0 &&
        send(fd, (const char *)req, UR_REQUEST, 0) == (int)UR_REQUEST) {
        size_t got = 0;
        while (got < UR_TICKET) {
            int n = recv(fd, (char *)(reply + got), (int)(UR_TICKET - got), 0);
            if (n <= 0) break;
            got += (size_t)n;
        }
        if (got == UR_TICKET && reply[5] == 0u) ok = 0;
    }
    ulr_close_sock(&fd);
    return ok;
}

static uint8_t cu_uzenet_unroom_mode(void) {
    return ulr_mode;
}

static int cu_uzenet_unroom_open(const uint8_t req[UR_REQUEST], uint8_t reply[UR_TICKET]) {
    static const uint8_t lo_ip[4] = { 127, 0, 0, 1 };
    if (ulr_mode == UNROOM_MODE_OFF) return -1;
    if (ulr_mode == UNROOM_MODE_JOIN) return ulr_host_remote_open(req, reply);
    if (ulr_mode == UNROOM_MODE_AUTO) {
        if (ulr_host_remote_open(req, reply) == 0) return 0;
        /* No host listening on 127.0.0.1:(43810+slot) -> become host */
    }
    if (!ulr_start_host_sockets()) return -1;
    UrRoomCorePlatform pl = ulr_host_plat();
    return ur_core_open(ulr_room, &pl, req, lo_ip, ulr_port(), reply);
}

static void cu_uzenet_unroom_tick(void) {
    if (!ulr_room || !ulr_bound) return;
    UrRoomCorePlatform pl = ulr_host_plat();
    /* 1. Accept any pending 25-byte UR_OPEN ticket request on 127.0.0.1:(43810+slot) */
    if (ulr_tcp_fd != ESP_INVALID_SOCKET) {
        struct sockaddr_in cli;
        socklen_t clen = sizeof(cli);
        ESP_SOCKET cfd = accept(ulr_tcp_fd, (struct sockaddr *)&cli, &clen);
        if (cfd != ESP_INVALID_SOCKET) {
            uint8_t req[UR_REQUEST], tkt[UR_TICKET];
            int got = recv(cfd, (char *)req, UR_REQUEST, 0);
            if (got == (int)UR_REQUEST) {
                static const uint8_t lo_ip[4] = { 127, 0, 0, 1 };
                (void)ur_core_open(ulr_room, &pl, req, lo_ip, ulr_port(), tkt);
                (void)send(cfd, (const char *)tkt, UR_TICKET, 0);
            }
            ulr_close_sock(&cfd);
        }
    }
    /* 2. Pump incoming UNR2 UDP datagrams */
    if (ulr_udp_fd != ESP_INVALID_SOCKET) {
        uint8_t pkt[UV3_PACKET_MAX];
        for (unsigned n = 0; n < 16u; n++) {
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            int got = recvfrom(ulr_udp_fd, (char *)pkt, sizeof(pkt), 0,
                               (struct sockaddr *)&src, &slen);
            if (got <= 0) break;
            ur_core_addr_t addr;
            memcpy(addr.ip, &src.sin_addr.s_addr, 4);
            addr.port_le = ntohs(src.sin_port);
            (void)ur_core_receive(ulr_room, &pl, pkt, (size_t)got, &addr);
        }
    }
    ur_core_tick(ulr_room, &pl);
}

void cu_uzenet_unroom_reset(void) {
    ulr_close_sockets();
    if (ulr_room) {
        UrRoomCorePlatform pl = ulr_host_plat();
        ur_core_end(ulr_room, &pl);
        ur_core_reset(ulr_room);
        free(ulr_room);
        ulr_room = NULL;
    }
    ulr_bound = 0u;
    ulr_mode = UNROOM_MODE_OFF;
    ulr_slot = 0u;
}

int cu_uzenet_unroom_set(auint mode, auint slot) {
    if (!cu_uzenet_enabled()) return -1;
    if (mode > UNROOM_MODE_AUTO || slot > UNROOM_MAX_SLOT) return -1;
    cu_uzenet_unroom_reset();
    if (mode == UNROOM_MODE_OFF) return 0;
    ulr_mode = (uint8_t)mode;
    ulr_slot = (uint8_t)slot;
    if (mode == UNROOM_MODE_HOST) {
        if (!ulr_start_host_sockets()) { cu_uzenet_unroom_reset(); return -1; }
    }
    return 0;
}

void cu_uzenet_unroom_query(auint *out_mode, auint *out_slot, auint *out_seats, auint *out_port) {
    auint seats = 0;
    if (ulr_room && ulr_room->used) {
        uint8_t c = ulr_room->claimed;
        seats = (auint)((c & 1u) + ((c >> 1) & 1u) + ((c >> 2) & 1u) + ((c >> 3) & 1u));
    }
    if (out_mode)  *out_mode  = ulr_mode;
    if (out_slot)  *out_slot  = ulr_slot;
    if (out_seats) *out_seats = seats;
    if (out_port)  *out_port  = ulr_port();
}
