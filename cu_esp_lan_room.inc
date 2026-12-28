/* Host adaptation of custom-firmware/firmware/un_lan_room.inc
 * (COPROC_SYS_ROOM_CTL LAN room host/join/auto engine, CONFIG_UN_LAN_ROOM).
 * Uses the exact same third_party/uzenet/src/un_room_core.c as the ESP8266 and
 * the same non-blocking phases and limits: STA probe (600 ms AUTO / 900 ms
 * JOIN), SoftAP scan (450 ms), Wi-Fi join (6 s), client TCP ticket (2.5 s),
 * host TCP accept (2 slots, 1.5 s) and a zero-copy local host path.
 *
 * Host differences, kept deliberately small:
 *  - Sockets bind 127.0.0.1:(43810 + slot) instead of INADDR_ANY:43810, so
 *    2-4 cuzebox-ex processes on one machine can share a room. Queries
 *    (ROOM_CTL, AT+UNROOM?) report the firmware's port, UNROOM_DEFAULT_PORT.
 *  - Discovery probes go to that loopback port instead of 255.255.255.255.
 *    A SoftAP scan/association succeeds when a matching host answers there.
 *  - Leaving the router (hosting a SoftAP, joining a SoftAP) clears the
 *    emulated AP-connected state and closes link 0; ulr_stop() restores it.
 * Nothing here blocks the emulator thread: every socket is non-blocking. */
#include "third_party/uzenet/include/un_room_core.h"

#define ULR_LOCAL_RX_SLOTS  16u
#define ULR_PENDING_TCP_MAX 2u
#define ULR_TCP_ACCEPT_MS   1500u
#define ULR_TCP_CLIENT_MS   2500u
#define ULR_STA_PROBE_AUTO  600u
#define ULR_STA_PROBE_JOIN  900u
#define ULR_PROBE_INTERVAL  150u
#define ULR_AP_SCAN_POLL_MS 180u
#define ULR_AP_SCAN_MAX_MS  450u
#define ULR_WIFI_JOIN_MS    6000u

enum {
    ULR_ST_IDLE = 0,
    ULR_ST_STA_PROBE,
    ULR_ST_AP_SCAN,
    ULR_ST_WIFI_JOIN,
    ULR_ST_TCP_OPEN,
    ULR_ST_HOST_READY,
    ULR_ST_JOIN_READY,
    ULR_ST_FAILED
};

typedef struct {
    UrRoomCore room;
    uint8_t    rx_buf[ULR_LOCAL_RX_SLOTS][UV3_PACKET_MAX];
    uint8_t    rx_len[ULR_LOCAL_RX_SLOTS];
    uint8_t    rx_head;
    uint8_t    rx_tail;
} UlrHost;

typedef struct {
    ESP_SOCKET fd;
    uint8_t    req[UR_REQUEST];
    uint8_t    got;
    uint32_t   born;
} UlrPendingTcp;

static uint8_t     ulr_mode;          /* UNROOM_MODE_* */
static uint8_t     ulr_slot;          /* 0..9 */
static uint8_t     ulr_state;         /* ULR_ST_* */
static uint8_t     ulr_started;       /* host listener sockets active */
static uint8_t     ulr_softap_active; /* hosting as a SoftAP (router dropped) */
static uint8_t     ulr_wifi_saved;    /* router state saved for ulr_stop() */
static auint       ulr_saved_wifi;    /* saved ESP_AP_CONNECTED|ESP_INTERNET_ACCESS */
static UlrHost    *ulr_host;          /* lazily allocated when hosting */
static UrRoomCore *ulr_room;          /* alias to &ulr_host->room */
static ESP_SOCKET  ulr_tcp_fd   = ESP_INVALID_SOCKET;
static ESP_SOCKET  ulr_udp_fd   = ESP_INVALID_SOCKET;
static ESP_SOCKET  ulr_probe_fd = ESP_INVALID_SOCKET;
static ESP_SOCKET  ulr_cli_fd   = ESP_INVALID_SOCKET;
static UlrPendingTcp ulr_pending[ULR_PENDING_TCP_MAX] = {
    { ESP_INVALID_SOCKET, {0}, 0, 0 }, { ESP_INVALID_SOCKET, {0}, 0, 0 } };
static uint8_t     ulr_cfg[UR_CONFIG];
static uint8_t     ulr_cfg_valid;
static uint8_t     ulr_cli_req[UR_REQUEST];
static uint8_t     ulr_cli_tkt[UR_TICKET];
static uint8_t     ulr_cli_sent;
static uint8_t     ulr_cli_got;
static uint8_t     ulr_ticket_ready;
static uint8_t     ulr_ticket_failed;
static uint8_t     ulr_found;         /* a matching host answered a probe */
static uint8_t     ulr_found_ip[4];
static uint16_t    ulr_found_port;
static uint8_t     ulr_assoc;         /* "associated" to the SoftAP host found */
static uint32_t    ulr_state_at;
static uint32_t    ulr_probe_tx_at;

static const uint8_t ulr_lo_ip[4] = { 127u, 0u, 0u, 1u };
/* Synthetic peer address for zero-copy local host UrClient <-> UrRoomCore. */
static const ur_core_addr_t ulr_local_peer_addr = { { 127u, 0u, 0u, 1u }, 1u };

/* Emulator-only: one loopback port per slot (firmware: 43810 for all). */
static uint16_t ulr_port(void) {
    return (uint16_t)(UNROOM_DEFAULT_PORT + ulr_slot);
}
static uint32_t ulr_now_ms(void) { return un_ms; }
static uint64_t ulr_now_us(void *user) {
    (void)user;
    return (uint64_t)ulr_now_ms() * 1000ULL;
}
static int ulr_rand(void *user, uint8_t *out, size_t len) {
    (void)user;
    for (size_t i = 0; i < len; i += 4u) {
        uint32_t v = ucp_host_trng(NULL);
        size_t n = (len - i < 4u) ? (len - i) : 4u;
        memcpy(out + i, &v, n);
    }
    return 1;
}

#ifdef MSG_NOSIGNAL
#define ULR_SEND_FLAGS MSG_NOSIGNAL
#else
#define ULR_SEND_FLAGS 0
#endif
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
/* errno classes the firmware treats as "still in progress". */
static int ulr_again(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}
static int ulr_connecting(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY || e == WSAENOTCONN;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS ||
           errno == EALREADY || errno == ENOTCONN;
#endif
}
static void ulr_loopback(struct sockaddr_in *sa, uint16_t port) {
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa->sin_port = htons(port);
}

/* Station link to the home router (fw: tcpip_adapter STA IP present). */
static bool ulr_get_sta(void) {
    return (cu_esp_get_state()->state & ESP_AP_CONNECTED) != 0 && !ucp_stopped_wifi;
}
/* esp_wifi_get_mode() before the first Wi-Fi change (WIFI_STORAGE_RAM). */
static void ulr_save_wifi(void) {
    if (ulr_wifi_saved) return;
    ulr_saved_wifi = cu_esp_get_state()->state & (ESP_AP_CONNECTED | ESP_INTERNET_ACCESS);
    ulr_wifi_saved = 1u;
}
/* Switching to WIFI_MODE_AP / another SSID drops the router and its TLS link. */
static void ulr_drop_router(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    ulr_save_wifi();
    if (es->state & ESP_AP_CONNECTED) {
        es->state &= ~(uint32)(ESP_AP_CONNECTED | ESP_INTERNET_ACCESS);
        cu_esp_close_socket(0u);
    }
}

static bool ulr_is_local_peer(const ur_core_addr_t *a) {
    return a && a->port_le == ulr_local_peer_addr.port_le &&
           memcmp(a->ip, ulr_local_peer_addr.ip, 4u) == 0;
}
static void ulr_send_udp(void *user, const ur_core_addr_t *to,
                         const uint8_t *pkt, size_t len) {
    (void)user;
    if (!to || !pkt || !len || len > UV3_PACKET_MAX) return;
    if (ulr_host && ulr_is_local_peer(to)) {
        uint8_t next = (uint8_t)((ulr_host->rx_tail + 1u) % ULR_LOCAL_RX_SLOTS);
        if (next != ulr_host->rx_head) {
            memcpy(ulr_host->rx_buf[ulr_host->rx_tail], pkt, len);
            ulr_host->rx_len[ulr_host->rx_tail] = (uint8_t)len;
            ulr_host->rx_tail = next;
        }
        return;
    }
    if (ulr_udp_fd == ESP_INVALID_SOCKET) return;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    memcpy(&sa.sin_addr.s_addr, to->ip, 4u);
    sa.sin_port = htons(to->port_le);
    (void)sendto(ulr_udp_fd, (const char *)pkt, (int)len, 0, (struct sockaddr *)&sa, sizeof(sa));
}
static UrRoomCorePlatform ulr_plat(void) {
    UrRoomCorePlatform p = { NULL, ulr_now_us, ulr_rand, ulr_send_udp };
    return p;
}

static void ulr_close_pending_tcp(void) {
    for (unsigned i = 0; i < ULR_PENDING_TCP_MAX; i++) {
        ulr_close_sock(&ulr_pending[i].fd);
        ulr_pending[i].got = 0u;
    }
}
static void ulr_close_client_sockets(void) {
    ulr_close_sock(&ulr_probe_fd);
    ulr_close_sock(&ulr_cli_fd);
    ulr_cli_sent = 0u;
    ulr_cli_got = 0u;
}
static void ulr_close_host_sockets(void) {
    ulr_close_pending_tcp();
    ulr_close_sock(&ulr_tcp_fd);
    ulr_close_sock(&ulr_udp_fd);
    ulr_started = 0u;
}

static void ulr_stop(void) {
    ulr_close_client_sockets();
    ulr_close_host_sockets();
    if (ulr_host) {
        UrRoomCorePlatform pl = ulr_plat();
        ur_core_end(&ulr_host->room, &pl);
        ur_core_reset(&ulr_host->room);
        free(ulr_host);
        ulr_host = NULL;
        ulr_room = NULL;
    }
    if (ulr_wifi_saved) {
        /* esp_wifi_set_mode(saved) + esp_wifi_connect(): rejoin the router. */
        cu_esp_get_state()->state |= ulr_saved_wifi;
        ulr_wifi_saved = 0u;
        ulr_saved_wifi = 0u;
    }
    ulr_softap_active = 0u;
    ulr_cfg_valid = 0u;
    ulr_ticket_ready = 0u;
    ulr_ticket_failed = 0u;
    ulr_found = 0u;
    ulr_assoc = 0u;
    ulr_state = ULR_ST_IDLE;
    ulr_mode = UNROOM_MODE_OFF;
}

static bool ulr_open_host_sockets(void) {
    if (!ulr_host) {
        ulr_host = (UlrHost *)calloc(1, sizeof(*ulr_host));
        if (!ulr_host) return false;
        ulr_room = &ulr_host->room;
    } else {
        ur_core_reset(&ulr_host->room);
        ulr_host->rx_head = ulr_host->rx_tail = 0u;
    }
    ulr_close_host_sockets();
    ulr_tcp_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    ulr_udp_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (ulr_tcp_fd == ESP_INVALID_SOCKET || ulr_udp_fd == ESP_INVALID_SOCKET) {
        ulr_close_host_sockets();
        return false;
    }
    int one = 1;
    setsockopt(ulr_tcp_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    setsockopt(ulr_udp_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    struct sockaddr_in sa;
    ulr_loopback(&sa, ulr_port());
    if (bind(ulr_tcp_fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        listen(ulr_tcp_fd, 4) != 0 ||
        bind(ulr_udp_fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        ulr_set_nonblock(ulr_tcp_fd) != 0 ||
        ulr_set_nonblock(ulr_udp_fd) != 0) {
        ulr_close_host_sockets();
        return false;
    }
    ulr_started = 1u;
    ulr_state = ULR_ST_HOST_READY;
    ulr_state_at = ulr_now_ms();
    return true;
}
static bool ulr_start_host_sta(void) {
    ulr_softap_active = 0u;
    return ulr_open_host_sockets();
}
static bool ulr_start_host_ap(void) {
    ulr_drop_router();
    if (!ulr_open_host_sockets()) return false;
    ulr_softap_active = 1u;
    return true;
}
static bool ulr_start_host_best(const uint8_t cfg[UR_CONFIG]) {
    /* Rematch fast-path: keep SoftAP/STA sockets up for the same game+slot. */
    if (ulr_started && ulr_host && ulr_cfg_valid &&
        memcmp(ulr_cfg, cfg, UR_CONFIG) == 0) {
        if (ulr_host->room.used && (ulr_host->room.ended || !ulr_host->room.claimed))
            ur_core_reset(&ulr_host->room);
        ulr_host->rx_head = ulr_host->rx_tail = 0u;
        ulr_state = ULR_ST_HOST_READY;
        return true;
    }
    if (ulr_get_sta() && !ulr_softap_active) {
        if (ulr_start_host_sta()) return true;
    }
    return ulr_start_host_ap();
}

static bool ulr_begin_tcp_open(const uint8_t ip[4], uint16_t port, uint32_t now) {
    ulr_close_client_sockets();
    ulr_cli_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ulr_cli_fd == ESP_INVALID_SOCKET || ulr_set_nonblock(ulr_cli_fd) != 0) {
        ulr_close_client_sockets();
        ulr_state = ULR_ST_FAILED;
        ulr_ticket_failed = 1u;
        return false;
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    memcpy(&sa.sin_addr.s_addr, ip, 4u);
    sa.sin_port = htons(port);
    int rc = connect(ulr_cli_fd, (struct sockaddr *)&sa, sizeof(sa));
    if (rc != 0 && !ulr_connecting()) {
        ulr_close_client_sockets();
        ulr_state = ULR_ST_FAILED;
        ulr_ticket_failed = 1u;
        return false;
    }
    ulr_cli_sent = 0u;
    ulr_cli_got = 0u;
    ulr_state = ULR_ST_TCP_OPEN;
    ulr_state_at = now;
    return true;
}

/* Discovery socket: UNLP probes out, UNLB beacons back. */
static bool ulr_open_probe(void) {
    ulr_close_client_sockets();
    ulr_probe_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (ulr_probe_fd == ESP_INVALID_SOCKET || ulr_set_nonblock(ulr_probe_fd) != 0) {
        ulr_close_client_sockets();
        return false;
    }
    struct sockaddr_in sa;
    ulr_loopback(&sa, 0u);
    if (bind(ulr_probe_fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        ulr_close_client_sockets();
        return false;
    }
    ulr_probe_tx_at = ulr_now_ms() - ULR_PROBE_INTERVAL;
    return true;
}
/* Sends a probe every ULR_PROBE_INTERVAL; true when a matching beacon arrived. */
static bool ulr_probe_service(uint32_t now) {
    if (ulr_probe_fd == ESP_INVALID_SOCKET) return false;
    if ((uint32_t)(now - ulr_probe_tx_at) >= ULR_PROBE_INTERVAL) {
        uint8_t probe[UR_LAN_PROBE_BYTES];
        struct sockaddr_in dst;
        ur_core_lan_probe(ulr_cfg, ulr_slot, probe);
        ulr_loopback(&dst, ulr_port());
        (void)sendto(ulr_probe_fd, (const char *)probe, (int)sizeof(probe), 0,
                     (struct sockaddr *)&dst, sizeof(dst));
        ulr_probe_tx_at = now;
    }
    for (unsigned n = 0; n < 4u; n++) {
        uint8_t buf[UR_LAN_BEACON_BYTES + 8u];
        struct sockaddr_in src;
        socklen_t slen = sizeof(src);
        int got = recvfrom(ulr_probe_fd, (char *)buf, (int)sizeof(buf), 0,
                           (struct sockaddr *)&src, &slen);
        if (got <= 0) break;
        uint8_t hip[4];
        uint16_t hport = 0u;
        if (ur_core_lan_parse_beacon(buf, (size_t)got, ulr_cfg, ulr_slot, hip, &hport)) {
            memcpy(ulr_found_ip, hip, 4u);
            ulr_found_port = hport;
            ulr_found = 1u;
            return true;
        }
    }
    return false;
}

static bool ulr_begin_wifi_join(uint32_t now) {
    /* Rematch fast-path: still associated to this SoftAP host. */
    if (ulr_wifi_saved && ulr_assoc)
        return ulr_begin_tcp_open(ulr_found_ip, ulr_found_port, now);
    ulr_drop_router();
    if (!ulr_found && !ulr_open_probe()) {
        ulr_state = ULR_ST_FAILED;
        ulr_ticket_failed = 1u;
        return false;
    }
    ulr_state = ULR_ST_WIFI_JOIN;
    ulr_state_at = now;
    return true;
}
static bool ulr_begin_sta_probe(uint32_t now) {
    if (!ulr_open_probe()) return false;
    ulr_found = 0u;
    ulr_state = ULR_ST_STA_PROBE;
    ulr_state_at = now;
    return true;
}
static bool ulr_begin_ap_scan(uint32_t now) {
    ulr_save_wifi();
    if (!ulr_open_probe()) return false;
    ulr_found = 0u;
    ulr_state = ULR_ST_AP_SCAN;
    ulr_state_at = now;
    return true;
}

static int ulr_local_open_now(const uint8_t req[UR_REQUEST], uint8_t reply[UR_TICKET]) {
    if (!ulr_host) return -1;
    UrRoomCorePlatform pl = ulr_plat();
    return ur_core_open(&ulr_host->room, &pl, req, ulr_lo_ip, ulr_port(), reply);
}

/* ---- Hooks used by cu_esp_uzenet_net.inc (un_net.inc) ---- */
static uint8_t cu_uzenet_unroom_mode(void) {
    return cu_uzenet_has(CU_UN_FEAT_LAN_ROOM) ? ulr_mode : (uint8_t)UNROOM_MODE_OFF;
}
static bool un_lan_room_active(void) {
    return cu_uzenet_unroom_mode() != UNROOM_MODE_OFF;
}
static bool un_lan_room_is_host_endpoint(const uint8_t address[6]) {
    if (!ulr_host || !address) return false;
    uint16_t port = (uint16_t)address[4] | ((uint16_t)address[5] << 8);
    return port == ulr_port() && memcmp(address, ulr_lo_ip, 4u) == 0;
}
static void un_lan_room_local_tx(const uint8_t *pkt, size_t len) {
    if (!ulr_host || !pkt || !len) return;
    UrRoomCorePlatform pl = ulr_plat();
    (void)ur_core_receive(&ulr_host->room, &pl, pkt, len, &ulr_local_peer_addr);
}
static int un_lan_room_local_rx(uint8_t *out, size_t cap) {
    if (!ulr_host || ulr_host->rx_head == ulr_host->rx_tail) return 0;
    uint8_t len = ulr_host->rx_len[ulr_host->rx_head];
    if (len > cap) len = (uint8_t)cap;
    memcpy(out, ulr_host->rx_buf[ulr_host->rx_head], len);
    ulr_host->rx_head = (uint8_t)((ulr_host->rx_head + 1u) % ULR_LOCAL_RX_SLOTS);
    return (int)len;
}

/* Begin LAN matchmaking (non-blocking):
 *   0 -> host ticket ready in tkt_out
 *   1 -> discovery/join in progress (poll un_lan_room_take_ticket)
 *  -1 -> hard startup failure */
static int un_lan_room_begin(const uint8_t cfg[UR_CONFIG], const uint8_t req[UR_REQUEST],
                             uint8_t tkt_out[UR_TICKET], uint32_t now) {
    if (!un_lan_room_active()) return -1;
    ulr_close_client_sockets();
    ulr_ticket_ready = 0u;
    ulr_ticket_failed = 0u;
    memcpy(ulr_cli_req, req, UR_REQUEST);

    if (ulr_mode == UNROOM_MODE_HOST) {
        if (!ulr_start_host_best(cfg)) {
            ulr_state = ULR_ST_FAILED;
            return -1;
        }
        memcpy(ulr_cfg, cfg, UR_CONFIG);
        ulr_cfg_valid = 1u;
        return ulr_local_open_now(req, tkt_out) == 0 ? 0 : -1;
    }

    memcpy(ulr_cfg, cfg, UR_CONFIG);
    ulr_cfg_valid = 1u;

    /* Already hosting from a prior AUTO promotion for the same game: reuse it. */
    if (ulr_mode == UNROOM_MODE_AUTO && ulr_started && ulr_host) {
        if (ulr_host->room.used && (ulr_host->room.ended || !ulr_host->room.claimed))
            ur_core_reset(&ulr_host->room);
        ulr_host->rx_head = ulr_host->rx_tail = 0u;
        ulr_state = ULR_ST_HOST_READY;
        return ulr_local_open_now(req, tkt_out) == 0 ? 0 : -1;
    }

    bool has_sta = ulr_get_sta();
    if (ulr_mode == UNROOM_MODE_JOIN) {
        if (has_sta && !ulr_wifi_saved && ulr_begin_sta_probe(now))
            return 1;
        return ulr_begin_wifi_join(now) ? 1 : -1;
    }

    /* AUTO: probe same-router STA first; if offline, scan for the SoftAP. */
    if (has_sta && !ulr_wifi_saved) {
        if (ulr_begin_sta_probe(now)) return 1;
        if (ulr_start_host_sta() && ulr_local_open_now(req, tkt_out) == 0)
            return 0;
        ulr_state = ULR_ST_FAILED;
        return -1;
    }
    if (ulr_begin_ap_scan(now)) return 1;
    if (ulr_start_host_ap() && ulr_local_open_now(req, tkt_out) == 0)
        return 0;
    ulr_state = ULR_ST_FAILED;
    return -1;
}

/* 1 -> ticket copied, 0 -> in progress, -1 -> failed */
static int un_lan_room_take_ticket(uint8_t tkt_out[UR_TICKET]) {
    if (ulr_ticket_ready) {
        memcpy(tkt_out, ulr_cli_tkt, UR_TICKET);
        ulr_ticket_ready = 0u;
        return 1;
    }
    if (ulr_ticket_failed) {
        ulr_ticket_failed = 0u;
        return -1;
    }
    return 0;
}

/* Match close / UM_CANCEL: keep the SoftAP and mode so rematches are fast. */
static void un_lan_room_on_close(void) {
    if (ulr_mode == UNROOM_MODE_OFF) return;
    ulr_close_client_sockets();
    ulr_ticket_ready = 0u;
    ulr_ticket_failed = 0u;
    if (ulr_host) {
        UrRoomCorePlatform pl = ulr_plat();
        if (ulr_host->room.used) {
            ur_core_end(&ulr_host->room, &pl);
            ur_core_reset(&ulr_host->room);
        }
        ulr_host->rx_head = ulr_host->rx_tail = 0u;
        ulr_state = ulr_started ? ULR_ST_HOST_READY : ULR_ST_IDLE;
    } else {
        ulr_state = ULR_ST_IDLE;
    }
}

static void ulr_promote_to_host(void) {
    bool ok;
    if (ulr_get_sta() && !ulr_wifi_saved)
        ok = ulr_start_host_sta();
    else
        ok = ulr_start_host_ap();
    if (ok && ulr_local_open_now(ulr_cli_req, ulr_cli_tkt) == 0) {
        ulr_ticket_ready = 1u;
    } else {
        ulr_state = ULR_ST_FAILED;
        ulr_ticket_failed = 1u;
    }
}

static void ulr_tick_async_join(uint32_t now) {
    if (ulr_state == ULR_ST_STA_PROBE && ulr_probe_fd != ESP_INVALID_SOCKET) {
        if (ulr_probe_service(now)) {
            (void)ulr_begin_tcp_open(ulr_found_ip, ulr_found_port, now);
            return;
        }
        uint32_t limit = (ulr_mode == UNROOM_MODE_AUTO) ? ULR_STA_PROBE_AUTO : ULR_STA_PROBE_JOIN;
        if ((uint32_t)(now - ulr_state_at) >= limit) {
            ulr_close_client_sockets();
            if (ulr_mode == UNROOM_MODE_AUTO) ulr_promote_to_host();
            else (void)ulr_begin_wifi_join(now);
        }
        return;
    }

    if (ulr_state == ULR_ST_AP_SCAN) {
        uint32_t elapsed = (uint32_t)(now - ulr_state_at);
        (void)ulr_probe_service(now);
        if (elapsed < ULR_AP_SCAN_POLL_MS) return;
        if (ulr_found) {
            (void)ulr_begin_wifi_join(now);
            return;
        }
        if (elapsed >= ULR_AP_SCAN_MAX_MS) {
            ulr_close_client_sockets();
            ulr_promote_to_host();
        }
        return;
    }

    if (ulr_state == ULR_ST_WIFI_JOIN) {
        if (ulr_found || ulr_probe_service(now)) {
            ulr_assoc = 1u;
            (void)ulr_begin_tcp_open(ulr_found_ip, ulr_found_port, now);
            return;
        }
        if ((uint32_t)(now - ulr_state_at) >= ULR_WIFI_JOIN_MS) {
            ulr_close_client_sockets();
            ulr_state = ULR_ST_FAILED;
            ulr_ticket_failed = 1u;
        }
        return;
    }

    if (ulr_state == ULR_ST_TCP_OPEN && ulr_cli_fd != ESP_INVALID_SOCKET) {
        if ((uint32_t)(now - ulr_state_at) >= ULR_TCP_CLIENT_MS) {
            ulr_close_client_sockets();
            ulr_state = ULR_ST_FAILED;
            ulr_ticket_failed = 1u;
            return;
        }
        if (ulr_cli_sent < UR_REQUEST) {
            int n = send(ulr_cli_fd, (const char *)ulr_cli_req + ulr_cli_sent,
                         (int)(UR_REQUEST - ulr_cli_sent), ULR_SEND_FLAGS);
            if (n > 0) {
                ulr_cli_sent = (uint8_t)(ulr_cli_sent + (uint8_t)n);
            } else if (n < 0 && !ulr_connecting()) {
                ulr_close_client_sockets();
                ulr_state = ULR_ST_FAILED;
                ulr_ticket_failed = 1u;
                return;
            }
        }
        if (ulr_cli_sent == UR_REQUEST) {
            int n = recv(ulr_cli_fd, (char *)ulr_cli_tkt + ulr_cli_got,
                         (int)(UR_TICKET - ulr_cli_got), 0);
            if (n > 0) {
                ulr_cli_got = (uint8_t)(ulr_cli_got + (uint8_t)n);
                if (ulr_cli_got == UR_TICKET) {
                    ulr_close_client_sockets();
                    if (ulr_cli_tkt[5] == 0u) {
                        ulr_state = ULR_ST_JOIN_READY;
                        ulr_ticket_ready = 1u;
                    } else {
                        ulr_state = ULR_ST_FAILED;
                        ulr_ticket_failed = 1u;
                    }
                }
            } else if (n == 0 || !ulr_again()) {
                ulr_close_client_sockets();
                ulr_state = ULR_ST_FAILED;
                ulr_ticket_failed = 1u;
            }
        }
    }
}

static void ulr_tick_host(uint32_t now) {
    if (!ulr_host || !ulr_started) return;
    UrRoomCorePlatform pl = ulr_plat();

    /* 1. Accept incoming TCP ticket connections without blocking. */
    if (ulr_tcp_fd != ESP_INVALID_SOCKET) {
        struct sockaddr_in cli;
        socklen_t clen = sizeof(cli);
        ESP_SOCKET cfd = accept(ulr_tcp_fd, (struct sockaddr *)&cli, &clen);
        if (cfd != ESP_INVALID_SOCKET) {
            int placed = 0;
            if (ulr_set_nonblock(cfd) == 0) {
                for (unsigned i = 0; i < ULR_PENDING_TCP_MAX; i++) {
                    if (ulr_pending[i].fd == ESP_INVALID_SOCKET) {
                        ulr_pending[i].fd = cfd;
                        ulr_pending[i].got = 0u;
                        ulr_pending[i].born = now;
                        placed = 1;
                        break;
                    }
                }
            }
            if (!placed) ulr_close_sock(&cfd);
        }
    }

    /* 2. Incrementally read 25-byte UR_OPEN on accepted sockets (1.5 s cap). */
    for (unsigned i = 0; i < ULR_PENDING_TCP_MAX; i++) {
        UlrPendingTcp *slot = &ulr_pending[i];
        if (slot->fd == ESP_INVALID_SOCKET) continue;
        if ((uint32_t)(now - slot->born) >= ULR_TCP_ACCEPT_MS) {
            ulr_close_sock(&slot->fd);
            slot->got = 0u;
            continue;
        }
        int n = recv(slot->fd, (char *)slot->req + slot->got, (int)(UR_REQUEST - slot->got), 0);
        if (n > 0) {
            slot->got = (uint8_t)(slot->got + (uint8_t)n);
            if (slot->got == UR_REQUEST) {
                uint8_t tkt[UR_TICKET];
                (void)ur_core_open(&ulr_host->room, &pl, slot->req, ulr_lo_ip, ulr_port(), tkt);
                (void)send(slot->fd, (const char *)tkt, (int)sizeof(tkt), ULR_SEND_FLAGS);
                ulr_close_sock(&slot->fd);
                slot->got = 0u;
            }
        } else if (n == 0 || !ulr_again()) {
            ulr_close_sock(&slot->fd);
            slot->got = 0u;
        }
    }

    /* 3. Pump incoming UDP: answer UNLP discovery probes, else feed UrRoomCore. */
    if (ulr_udp_fd != ESP_INVALID_SOCKET) {
        uint8_t pkt[UV3_PACKET_MAX];
        for (unsigned n = 0; n < 16u; n++) {
            struct sockaddr_in src;
            socklen_t slen = sizeof(src);
            int got = recvfrom(ulr_udp_fd, (char *)pkt, (int)sizeof(pkt), 0,
                               (struct sockaddr *)&src, &slen);
            if (got <= 0) break;
            if (ulr_cfg_valid &&
                ur_core_lan_match_probe(pkt, (size_t)got, ulr_cfg, ulr_slot)) {
                uint8_t bcn[UR_LAN_BEACON_BYTES];
                ur_core_lan_beacon(ulr_cfg, ulr_slot, ulr_lo_ip, ulr_port(), bcn);
                (void)sendto(ulr_udp_fd, (const char *)bcn, (int)sizeof(bcn), 0,
                             (struct sockaddr *)&src, slen);
                continue;
            }
            ur_core_addr_t addr;
            memcpy(addr.ip, &src.sin_addr.s_addr, 4u);
            addr.port_le = ntohs(src.sin_port);
            (void)ur_core_receive(&ulr_host->room, &pl, pkt, (size_t)got, &addr);
        }
    }

    ur_core_tick(&ulr_host->room, &pl);
}

/* un_esp.inc ticks this whenever a room mode is set, including in coproc. */
static void cu_uzenet_unroom_tick(void) {
    if (!un_lan_room_active()) return;
    uint32_t now = ulr_now_ms();
    ulr_tick_async_join(now);
    ulr_tick_host(now);
}

/* LAN-aware status override for UM_STATUS_TEXT v2 (zero AVR bytes). */
const char *ue_lan_status_text(uint8_t *icon, uint8_t *meta) {
    if (!un_lan_room_active()) return NULL;
    switch (ulr_state) {
        case ULR_ST_STA_PROBE:
            *icon = UE_ICON_CONNECT; *meta = UE_META(UE_SEV_WAIT, UE_ACT_WAIT);
            return "LAN: FINDING\nHOST...";
        case ULR_ST_AP_SCAN:
            *icon = UE_ICON_CONNECT; *meta = UE_META(UE_SEV_WAIT, UE_ACT_WAIT);
            return "LAN: SCANNING\nSOFTAP...";
        case ULR_ST_WIFI_JOIN:
            *icon = UE_ICON_CONNECT; *meta = UE_META(UE_SEV_WAIT, UE_ACT_WAIT);
            return "LAN: JOINING\nWIFI...";
        case ULR_ST_TCP_OPEN:
            *icon = UE_ICON_CONNECT; *meta = UE_META(UE_SEV_WAIT, UE_ACT_WAIT);
            return "LAN: OPENING\nROOM...";
        case ULR_ST_HOST_READY:
            *icon = UE_ICON_ONLINE; *meta = UE_META(UE_SEV_INFO, UE_ACT_NONE);
            return ulr_softap_active ? "LAN SOFTAP\nHOST READY" : "LAN HOST\nREADY";
        case ULR_ST_FAILED:
            *icon = UE_ICON_ERROR; *meta = UE_META(UE_SEV_FATAL, UE_ACT_RETRY);
            return "LAN: NO HOST\nFOUND";
        default:
            return NULL;
    }
}

/* ESP reset: firmware reboots with no room (and rejoins its router). */
void cu_uzenet_unroom_reset(void) {
    ulr_stop();
    ulr_slot = 0u;
}

/* COPROC_SYS_ROOM_CTL set (un_sys_ctl.inc): stop, then arm the mode. The
 * room itself starts on the game's UM_START (un_lan_room_begin). */
int cu_uzenet_unroom_set(auint mode, auint slot) {
    if (!cu_uzenet_enabled() || !cu_uzenet_has(CU_UN_FEAT_LAN_ROOM)) return -1;
    if (mode > UNROOM_MODE_AUTO || slot > UNROOM_MAX_SLOT) return -1;
    ulr_stop();
    if (mode != UNROOM_MODE_OFF) {
        ulr_mode = (uint8_t)mode;
        ulr_slot = (uint8_t)slot;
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
    if (out_port)  *out_port  = UNROOM_DEFAULT_PORT; /* firmware port, not the loopback slot port */
}
