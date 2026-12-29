/* Host emulator adapter for the coprocessor UMX_IO tunnel (UMX1 multiplexed
 * reliable UDP), mirroring firmware un_mux.inc. Shares
 * third_party/uzenet/src/un_mux_core.c identically with the ESP8266.
 * The firmware has no AT+UNMUX command any more: the tunnel exists only
 * through COPROC_CMD_UMX_IO, and its buffers come from the same heap as the
 * coprocessor arena (charged through ucp_host_alloc). */
#include "third_party/uzenet/include/un_mux_core.h"

static umx_ctx_t         *umx_h_ctx;
static ESP_SOCKET         umx_h_fd = ESP_INVALID_SOCKET;
static struct sockaddr_in umx_h_peer;
static uint16_t           umx_h_port;

#define CU_UMX_S1_RING_CAP      8192u /* firmware UN_MUX_S1_RING_CAP */
#define CU_UMX_S1_RING_FALLBACK 4096u
static uint8_t  *umx_h_s1_ring;
static uint16_t  umx_h_s1_cap;
static uint16_t  umx_h_s1_head;
static uint16_t  umx_h_s1_tail;
static uint16_t  umx_h_s1_count;
static uint8_t   umx_h_s1_flags;
static uint8_t   umx_h_dbg_rx_pkts;
static uint8_t   umx_h_dbg_last_rc = 0x80u;

#define CU_UMX_EVQ_CAP 4u
typedef struct {
    uint8_t  type;
    uint8_t  stream_id;
    uint8_t  ext;
    uint8_t  pad;
    uint16_t len;
    uint8_t  data[UMX_MAX_PAYLOAD];
} cu_umx_ev_t;

typedef struct {
    uint8_t     head;
    uint8_t     count;
    cu_umx_ev_t slots[CU_UMX_EVQ_CAP];
} cu_umx_evq_t;

static cu_umx_evq_t *umx_h_evq;

/* Opt-in simulated Wi-Fi packet RTT delay (default 0 ms = idealized instant localhost). */
#define CU_UMX_RTT_Q_CAP 16u
typedef struct {
    uint32_t deliver_ms;
    uint16_t len;
    uint8_t  wire[UMX_MAX_PACKET];
} cu_umx_rtt_pkt_t;
static cu_umx_rtt_pkt_t umx_rtt_q[CU_UMX_RTT_Q_CAP];
static uint8_t  umx_rtt_head;
static uint8_t  umx_rtt_count;
static auint    umx_net_rtt_ms;
static boole    umx_net_rtt_init;

void cu_uzenet_set_net_rtt_ms(auint ms) {
    umx_net_rtt_ms = (ms > 2000U) ? 2000U : ms;
    umx_net_rtt_init = TRUE;
}
auint cu_uzenet_get_net_rtt_ms(void) {
    if (!umx_net_rtt_init) {
        const char *env = getenv("CUZEBOX_ESP_NET_RTT_MS");
        if (env && env[0]) {
            long v = strtol(env, NULL, 10);
            if (v > 0) umx_net_rtt_ms = (v > 2000L) ? 2000U : (auint)v;
        }
        umx_net_rtt_init = TRUE;
    }
    return umx_net_rtt_ms;
}

static void umx_h_evq_push(const umx_pkt_t *pkt) {
    if (!umx_h_evq) {
        umx_h_evq = (cu_umx_evq_t *)ucp_host_alloc(NULL, sizeof(*umx_h_evq));
        if (!umx_h_evq) return;
        memset(umx_h_evq, 0, sizeof(*umx_h_evq));
    }
    if (umx_h_evq->count >= CU_UMX_EVQ_CAP) return;
    uint8_t idx = (uint8_t)((umx_h_evq->head + umx_h_evq->count) % CU_UMX_EVQ_CAP);
    cu_umx_ev_t *e = &umx_h_evq->slots[idx];
    e->type = pkt->type;
    e->stream_id = pkt->stream_id;
    e->ext = pkt->ext;
    uint16_t n = pkt->payload_len;
    if (n > UMX_MAX_PAYLOAD) n = UMX_MAX_PAYLOAD;
    e->len = n;
    if (n && pkt->payload) memcpy(e->data, pkt->payload, n);
    umx_h_evq->count++;
}

static void umx_h_send(void *user, const uint8_t *wire, uint16_t len) {
    (void)user;
    if (umx_h_fd == ESP_INVALID_SOCKET) return;
    (void)sendto(umx_h_fd, (const char *)wire, (int)len, 0,
                 (struct sockaddr *)&umx_h_peer, sizeof(umx_h_peer));
}

static void umx_h_s1_free(void) {
    if (umx_h_s1_ring) { ucp_host_free(NULL, umx_h_s1_ring); umx_h_s1_ring = NULL; }
    umx_h_s1_cap = umx_h_s1_head = umx_h_s1_tail = umx_h_s1_count = 0u;
    umx_h_s1_flags = 0u;
}

static void umx_h_s1_push_raw(const uint8_t *data, uint16_t len) {
    if (!umx_h_s1_ring || !data || len == 0u) return;
    uint16_t space = (uint16_t)(umx_h_s1_cap - umx_h_s1_count);
    if (len > space) len = space;
    if (len == 0u) return;
    uint16_t first = (uint16_t)(umx_h_s1_cap - umx_h_s1_head);
    if (first > len) first = len;
    memcpy(umx_h_s1_ring + umx_h_s1_head, data, first);
    if (len > first) memcpy(umx_h_s1_ring, data + first, (uint16_t)(len - first));
    umx_h_s1_head = (uint16_t)((uint32_t)(umx_h_s1_head + len) % umx_h_s1_cap);
    umx_h_s1_count = (uint16_t)(umx_h_s1_count + len);
}

static void umx_h_s1_push(const uint8_t *data, uint16_t len) {
    if ((umx_h_s1_flags & COPROC_UMX_S1_LZ4) && len >= 2u) {
        uint16_t raw_len = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
        if (raw_len > 0u && raw_len <= 1024u && raw_len <= (uint16_t)(umx_h_s1_cap - umx_h_s1_count)) {
            uint8_t tmp[1024];
            int n = coproc_lz4_decompress_block(data + 2u, (uint32_t)(len - 2u), tmp, raw_len);
            if (n > 0) umx_h_s1_push_raw(tmp, (uint16_t)n);
        }
        return;
    }
    umx_h_s1_push_raw(data, len);
}

static void umx_h_event(void *user, const umx_pkt_t *pkt) {
    (void)user;
    if (!pkt) return;
    if (pkt->type != UMX_DATA && pkt->type != UMX_HELLO_OK &&
        pkt->type != UMX_OPEN_OK && pkt->type != UMX_CLOSE && pkt->type != UMX_RST)
        return;
    /* firmware umx_fw_event: stream 1 goes to the S1 ring when configured,
     * everything else to the 4-slot event queue (no APU ingest, no AT text). */
    if (pkt->type == UMX_DATA && pkt->stream_id == 1u &&
        (umx_h_s1_flags & COPROC_UMX_S1_RING) && umx_h_s1_ring) {
        umx_h_s1_push(pkt->payload, pkt->payload_len);
        return;
    }
    umx_h_evq_push(pkt);
}

void cu_uzenet_unmux_reset(void) {
    ulr_close_sock(&umx_h_fd);
    umx_h_s1_free();
    if (umx_h_evq) { ucp_host_free(NULL, umx_h_evq); umx_h_evq = NULL; }
    if (umx_h_ctx) {
        memset(umx_h_ctx->key, 0, sizeof(umx_h_ctx->key));
        ucp_host_free(NULL, umx_h_ctx);
        umx_h_ctx = NULL;
    }
    umx_h_port = 0;
    umx_h_dbg_rx_pkts = 0u;
    umx_h_dbg_last_rc = 0x80u;
    umx_rtt_head = 0u;
    umx_rtt_count = 0u;
}

void cu_uzenet_unmux_tick(void) {
    if (!umx_h_ctx || umx_h_fd == ESP_INVALID_SOCKET) return;
    uint32_t now = (uint32_t)un_ms;
    auint rtt = cu_uzenet_get_net_rtt_ms();
    uint8_t buf[UMX_MAX_PACKET];
    for (int i = 0; i < 8; i++) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = (int)recvfrom(umx_h_fd, (char *)buf, (int)sizeof(buf), 0,
                              (struct sockaddr *)&from, &flen);
        if (n <= 0) break;
        if (rtt == 0U) {
            umx_h_dbg_rx_pkts++;
            umx_h_dbg_last_rc = (uint8_t)umx_rx(umx_h_ctx, buf, (uint16_t)n, now);
        } else if (umx_rtt_count < CU_UMX_RTT_Q_CAP && n <= (int)UMX_MAX_PACKET) {
            uint8_t idx = (uint8_t)((umx_rtt_head + umx_rtt_count) % CU_UMX_RTT_Q_CAP);
            umx_rtt_q[idx].deliver_ms = now + (uint32_t)rtt;
            umx_rtt_q[idx].len = (uint16_t)n;
            memcpy(umx_rtt_q[idx].wire, buf, (size_t)n);
            umx_rtt_count++;
        }
    }
    while (umx_rtt_count > 0u && (int32_t)(now - umx_rtt_q[umx_rtt_head].deliver_ms) >= 0) {
        cu_umx_rtt_pkt_t *p = &umx_rtt_q[umx_rtt_head];
        umx_h_dbg_rx_pkts++;
        umx_h_dbg_last_rc = (uint8_t)umx_rx(umx_h_ctx, p->wire, p->len, now);
        umx_rtt_head = (uint8_t)((umx_rtt_head + 1u) % CU_UMX_RTT_Q_CAP);
        umx_rtt_count--;
    }
    (void)umx_tick(umx_h_ctx, now);
}

static int cu_uzenet_unmux_start_raw(uint32_t sid, const uint8_t key[32],
                                     const struct sockaddr_in *sa, uint16_t port) {
    if (!cu_uzenet_enabled() || !key || port == 0u) return -1;
    cu_uzenet_unmux_reset();
    umx_h_ctx = (umx_ctx_t *)ucp_host_alloc(NULL, sizeof(*umx_h_ctx));
    if (!umx_h_ctx) return -1;
    memset(umx_h_ctx, 0, sizeof(*umx_h_ctx));
    /* firmware: pre-allocate the event queue so OOM fails OP_START */
    umx_h_evq = (cu_umx_evq_t *)ucp_host_alloc(NULL, sizeof(*umx_h_evq));
    if (!umx_h_evq) { cu_uzenet_unmux_reset(); return -1; }
    memset(umx_h_evq, 0, sizeof(*umx_h_evq));
    umx_h_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (umx_h_fd == ESP_INVALID_SOCKET) { cu_uzenet_unmux_reset(); return -1; }
    (void)ulr_set_nonblock(umx_h_fd);
    struct sockaddr_in local;
    memset(&local, 0, sizeof(local));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = 0;
    (void)bind(umx_h_fd, (struct sockaddr *)&local, sizeof(local));
    umx_h_peer = *sa;
    umx_h_port = port;
    umx_init(umx_h_ctx, sid, key, 0u, umx_h_send, umx_h_event, NULL);
    return umx_send_hello(umx_h_ctx, (uint32_t)un_ms);
}

static int cu_uzenet_unmux_bridge_io(const coproc_cmd_umx_io_t *cmd,
                                   const uint8_t *data, uint16_t data_len,
                                   coproc_rsp_umx_io_t *out, uint8_t *out_data,
                                   uint16_t out_cap, uint16_t *out_len) {
    *out_len = 0;
    if (cmd->op == COPROC_UMX_OP_STOP) {
        cu_uzenet_unmux_reset();
        return 0;
    }
    if (cmd->op == COPROC_UMX_OP_START) {
        if (!data || data_len != sizeof(coproc_umx_start_t)) return -1;
        coproc_umx_start_t cfg;
        memcpy(&cfg, data, sizeof(cfg));
        const uint8_t *raw = (const uint8_t *)&cfg;
        uint32_t sid = (uint32_t)raw[0] | ((uint32_t)raw[1] << 8)
                     | ((uint32_t)raw[2] << 16) | ((uint32_t)raw[3] << 24);
        uint16_t port = (uint16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));
        if (port == 0u) {
            memset(cfg.key, 0, sizeof(cfg.key));
            return -1;
        }
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons(port);
        memcpy(&sa.sin_addr, cfg.ip, 4);
        int rc = cu_uzenet_unmux_start_raw(sid, cfg.key, &sa, port);
        memset(cfg.key, 0, sizeof(cfg.key));
        if (umx_h_ctx) {
            out->connected = umx_h_ctx->connected ? 1u : 0u;
            out->pending = umx_h_evq ? umx_h_evq->count : 0u;
        }
        return rc;
    }
    if (!umx_h_ctx || umx_h_fd == ESP_INVALID_SOCKET) return -1;
    uint32_t now = (uint32_t)un_ms;
    int rc = 0;
    switch (cmd->op) {
        case COPROC_UMX_OP_POLL:
            cu_uzenet_unmux_tick();
            if (umx_h_evq && umx_h_evq->count > 0) {
                cu_umx_ev_t *e = &umx_h_evq->slots[umx_h_evq->head];
                out->ev_type = e->type;
                out->stream_id = e->stream_id;
                out->ext = e->ext;
                uint16_t n = e->len;
                if (n > out_cap) n = out_cap;
                if (n && out_data) memcpy(out_data, e->data, n);
                *out_len = n;
                umx_h_evq->head = (uint8_t)((umx_h_evq->head + 1u) % CU_UMX_EVQ_CAP);
                umx_h_evq->count--;
            } else {
                /* firmware reports its RX debug counters on an empty poll */
                out->stream_id = umx_h_dbg_rx_pkts;
                out->ext = umx_h_dbg_last_rc;
            }
            break;
        case COPROC_UMX_OP_DRAIN: {
            cu_uzenet_unmux_tick();
            uint16_t n = umx_h_s1_count;
            if (n > out_cap) n = out_cap;
            if (n > 0u && umx_h_s1_ring && out_data) {
                uint16_t first = (uint16_t)(umx_h_s1_cap - umx_h_s1_tail);
                if (first > n) first = n;
                memcpy(out_data, umx_h_s1_ring + umx_h_s1_tail, first);
                if (n > first) memcpy(out_data + first, umx_h_s1_ring, (uint16_t)(n - first));
                umx_h_s1_tail = (uint16_t)((uint32_t)(umx_h_s1_tail + n) % umx_h_s1_cap);
                umx_h_s1_count = (uint16_t)(umx_h_s1_count - n);
                out->ev_type = UMX_DATA;
                out->stream_id = cmd->stream_id;
                *out_len = n;
            }
            out->connected = umx_h_ctx->connected ? 1u : 0u;
            uint16_t rem_q = (uint16_t)(umx_h_s1_count >> 6);
            if (umx_h_s1_count > 0u && rem_q == 0u) rem_q = 1u;
            out->pending = rem_q > 255u ? 255u : (uint8_t)rem_q;
            return 0;
        }
        case COPROC_UMX_OP_S1_CFG: {
            uint8_t fl = cmd->arg0;
            if (fl & COPROC_UMX_S1_RING) {
                if (!umx_h_s1_ring) {
                    uint16_t cap = CU_UMX_S1_RING_CAP;
                    umx_h_s1_ring = (uint8_t *)ucp_host_alloc(NULL, cap);
                    if (!umx_h_s1_ring) {
                        cap = CU_UMX_S1_RING_FALLBACK;
                        umx_h_s1_ring = (uint8_t *)ucp_host_alloc(NULL, cap);
                    }
                    if (!umx_h_s1_ring) return -1;
                    umx_h_s1_cap = cap;
                    umx_h_s1_head = umx_h_s1_tail = umx_h_s1_count = 0u;
                }
                umx_h_s1_flags = fl;
                out->ext = (uint8_t)(umx_h_s1_cap >> 8);
            } else {
                umx_h_s1_free();
            }
            break;
        }
        case COPROC_UMX_OP_OPEN:
            rc = umx_open_stream(umx_h_ctx, cmd->stream_id, cmd->arg0, data, data_len, now);
            break;
        case COPROC_UMX_OP_CLOSE:
            if (cmd->stream_id == 1u) umx_h_s1_free();
            rc = umx_close_stream(umx_h_ctx, cmd->stream_id, now);
            break;
        case COPROC_UMX_OP_RESET:
            if (cmd->stream_id == 1u) umx_h_s1_head = umx_h_s1_tail = umx_h_s1_count = 0u;
            rc = umx_reset_stream(umx_h_ctx, cmd->stream_id, cmd->arg0);
            break;
        case COPROC_UMX_OP_SEND:
            rc = umx_send_data(umx_h_ctx, cmd->stream_id, data, data_len, cmd->arg0, now);
            break;
        default:
            return -1;
    }
    out->connected = umx_h_ctx->connected ? 1u : 0u;
    out->pending = umx_h_evq ? umx_h_evq->count : 0u;
    return rc;
}
