#include "un_mux_core.h"
#include <string.h>

static int umx_seal(umx_ctx_t *ctx, uint8_t type, uint8_t stream_id,
                    uint8_t flags, uint8_t ext, uint32_t seq,
                    const void *payload, uint16_t len, uint8_t *out) {
    if (len > UMX_MAX_PAYLOAD) return -1;
    out[0] = 'U'; out[1] = 'M'; out[2] = 'X'; out[3] = '1';
    ur_put32(out + 4, ctx->session_id);
    ur_put32(out + 8, seq);
    ur_put32(out + 12, ctx->rx_contig);
    out[16] = type;
    out[17] = stream_id;
    out[18] = flags;
    out[19] = ext;
    out[20] = (uint8_t)(len & 0xFFu);
    out[21] = (uint8_t)(len >> 8);
    if (len && payload) memcpy(out + UMX_HDR_SIZE, payload, len);
    if (!ur_mac(ctx->key, ctx->tx_domain, out, (size_t)UMX_HDR_SIZE + len,
                out + UMX_HDR_SIZE + len)) {
        return -1;
    }
    return (int)(UMX_OVERHEAD + len);
}

static int umx_send_queued(umx_ctx_t *ctx, uint8_t type, uint8_t stream_id,
                           uint8_t flags, uint8_t ext, const void *payload,
                           uint16_t len, uint32_t now_ms) {
    int slot = -1;
    for (uint8_t i = 0; i < UMX_TX_SLOTS; i++) {
        if (!ctx->txq[i].in_use) { slot = (int)i; break; }
    }
    if (slot < 0) return -1;
    uint32_t seq = ctx->tx_seq + 1u;
    umx_tx_slot_t *q = &ctx->txq[slot];
    int n = umx_seal(ctx, type, stream_id, flags, ext, seq, payload, len, q->wire);
    if (n < 0) return -1;
    ctx->tx_seq = seq;
    q->in_use = 1u;
    q->retries = 0u;
    q->wire_len = (uint16_t)n;
    q->seq = seq;
    q->last_sent_ms = now_ms;
    if (ctx->send_fn) ctx->send_fn(ctx->user, q->wire, q->wire_len);
    return 0;
}

static int umx_send_direct(umx_ctx_t *ctx, uint8_t type, uint8_t stream_id,
                           uint8_t flags, uint8_t ext, const void *payload,
                           uint16_t len) {
    uint32_t seq = ctx->tx_seq + 1u;
    int n = umx_seal(ctx, type, stream_id, flags, ext, seq, payload, len, ctx->scratch_wire);
    if (n < 0) return -1;
    ctx->tx_seq = seq;
    if (ctx->send_fn) ctx->send_fn(ctx->user, ctx->scratch_wire, (uint16_t)n);
    return 0;
}

static void umx_retire_acks(umx_ctx_t *ctx, uint32_t ack_seq) {
    for (uint8_t i = 0; i < UMX_TX_SLOTS; i++) {
        if (ctx->txq[i].in_use && (int32_t)(ack_seq - ctx->txq[i].seq) >= 0) {
            ctx->txq[i].in_use = 0u;
        }
    }
}

void umx_init(umx_ctx_t *ctx, uint32_t session_id, const uint8_t key[32],
              uint8_t is_server, umx_send_fn_t send_fn, umx_event_fn_t event_fn,
              void *user) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->session_id = session_id;
    if (key) memcpy(ctx->key, key, 32u);
    ctx->tx_domain = is_server ? 1u : 0u;
    ctx->send_fn = send_fn;
    ctx->event_fn = event_fn;
    ctx->user = user;
}

int umx_send_hello(umx_ctx_t *ctx, uint32_t now_ms) {
    return umx_send_queued(ctx, UMX_HELLO, 0u, UMX_FLAG_ACK_REQ, 0u, NULL, 0u, now_ms);
}

int umx_send_ping(umx_ctx_t *ctx, uint32_t now_ms) {
    uint8_t ts[4];
    ur_put32(ts, now_ms);
    return umx_send_direct(ctx, UMX_PING, 0u, UMX_FLAG_UNRELIABLE, 0u, ts, 4u);
}

int umx_open_stream(umx_ctx_t *ctx, uint8_t stream_id, uint8_t svc_type,
                    const void *target, uint16_t target_len, uint32_t now_ms) {
    if (stream_id >= UMX_MAX_STREAMS || 1u + target_len > UMX_MAX_PAYLOAD) return -1;
    uint8_t *body = ctx->scratch_wire;
    body[0] = svc_type;
    if (target_len && target) memcpy(body + 1u, target, target_len);
    umx_stream_t *st = &ctx->streams[stream_id];
    umx_stream_t prev = *st;
    st->state = UMX_ST_OPENING;
    st->svc_type = svc_type;
    st->rx_credits = UMX_INIT_CREDITS;
    st->tx_credits = 0u;
    int rc = umx_send_queued(ctx, UMX_OPEN, stream_id, UMX_FLAG_ACK_REQ,
                             UMX_INIT_CREDITS, body, (uint16_t)(1u + target_len), now_ms);
    if (rc != 0) *st = prev;
    return rc;
}

int umx_send_data(umx_ctx_t *ctx, uint8_t stream_id, const void *data,
                  uint16_t len, uint8_t flags, uint32_t now_ms) {
    if (stream_id >= UMX_MAX_STREAMS || len > UMX_MAX_PAYLOAD) return -1;
    umx_stream_t *st = &ctx->streams[stream_id];
    if (st->state != UMX_ST_OPEN) return -1;
    if (flags & UMX_FLAG_UNRELIABLE) {
        return umx_send_direct(ctx, UMX_DATA, stream_id, flags, 0u, data, len);
    }
    if (st->tx_credits == 0u) return -2; /* flow-controlled */
    int rc = umx_send_queued(ctx, UMX_DATA, stream_id, flags, 0u, data, len, now_ms);
    if (rc == 0) st->tx_credits--;
    return rc;
}

int umx_send_ack(umx_ctx_t *ctx, uint8_t stream_id, uint8_t credit_grant) {
    if (stream_id < UMX_MAX_STREAMS) {
        uint16_t nc = (uint16_t)ctx->streams[stream_id].rx_credits + credit_grant;
        ctx->streams[stream_id].rx_credits = (nc > 255u) ? 255u : (uint8_t)nc;
    }
    return umx_send_direct(ctx, UMX_ACK, stream_id, UMX_FLAG_UNRELIABLE,
                           credit_grant, NULL, 0u);
}

int umx_close_stream(umx_ctx_t *ctx, uint8_t stream_id, uint32_t now_ms) {
    if (stream_id >= UMX_MAX_STREAMS) return -1;
    uint8_t prev = ctx->streams[stream_id].state;
    ctx->streams[stream_id].state = UMX_ST_CLOSING;
    int rc = umx_send_queued(ctx, UMX_CLOSE, stream_id, UMX_FLAG_ACK_REQ, 0u, NULL, 0u, now_ms);
    if (rc != 0) ctx->streams[stream_id].state = prev;
    return rc;
}

int umx_reset_stream(umx_ctx_t *ctx, uint8_t stream_id, uint8_t err_code) {
    if (stream_id >= UMX_MAX_STREAMS) return -1;
    ctx->streams[stream_id].state = UMX_ST_CLOSED;
    return umx_send_direct(ctx, UMX_RST, stream_id, UMX_FLAG_UNRELIABLE,
                           err_code, NULL, 0u);
}

int umx_rx(umx_ctx_t *ctx, const uint8_t *wire, uint16_t len, uint32_t now_ms) {
    (void)now_ms;
    if (!wire || len < UMX_OVERHEAD || len > UMX_MAX_PACKET) return UMX_RX_ERR_FMT;
    if (wire[0] != 'U' || wire[1] != 'M' || wire[2] != 'X' || wire[3] != '1')
        return UMX_RX_ERR_FMT;
    if (ur_get32(wire + 4) != ctx->session_id) return UMX_RX_ERR_SESS;
    uint16_t plen = (uint16_t)((uint16_t)wire[20] | ((uint16_t)wire[21] << 8));
    if (plen > UMX_MAX_PAYLOAD || (uint32_t)UMX_OVERHEAD + plen != len)
        return UMX_RX_ERR_FMT;

    uint8_t rx_domain = ctx->tx_domain ? 0u : 1u;
    uint8_t tag[UMX_TAG_SIZE];
    if (!ur_mac(ctx->key, rx_domain, wire, (size_t)UMX_HDR_SIZE + plen, tag))
        return UMX_RX_ERR_MAC;
    uint8_t diff = 0u;
    for (uint8_t i = 0; i < UMX_TAG_SIZE; i++) diff |= (uint8_t)(tag[i] ^ wire[UMX_HDR_SIZE + plen + i]);
    if (diff != 0u) return UMX_RX_ERR_MAC;

    umx_pkt_t *pkt = &ctx->rx_pkt;
    pkt->pkt_seq = ur_get32(wire + 8);
    pkt->ack_seq = ur_get32(wire + 12);
    pkt->type = wire[16];
    pkt->stream_id = wire[17];
    pkt->flags = wire[18];
    pkt->ext = wire[19];
    pkt->payload_len = plen;
    if (plen) memcpy(pkt->payload, wire + UMX_HDR_SIZE, plen);

    /* Always retire ACKs on authenticated packets, then enforce replay window. */
    umx_retire_acks(ctx, pkt->ack_seq);
    if (!ur_replay(&ctx->replay, pkt->pkt_seq)) {
        if ((pkt->flags & UMX_FLAG_ACK_REQ) || !(pkt->flags & UMX_FLAG_UNRELIABLE)) {
            (void)umx_send_ack(ctx, pkt->stream_id, 0u);
        }
        return UMX_RX_DUP;
    }

    /* Advance cumulative contiguous ACK strictly through received replay bitmap
     * so missing reliable packets are never silently skipped and retired early. */
    while ((int32_t)(ctx->replay.high - ctx->rx_contig) > 0) {
        uint32_t next = ctx->rx_contig + 1u;
        uint32_t diff = ctx->replay.high - next;
        if (diff < 64u && (ctx->replay.bits & ((uint64_t)1u << diff))) {
            ctx->rx_contig = next;
        } else {
            break;
        }
    }

    switch (pkt->type) {
        case UMX_HELLO:
            ctx->connected = 1u;
            (void)umx_send_direct(ctx, UMX_HELLO_OK, 0u, UMX_FLAG_UNRELIABLE, 0u, NULL, 0u);
            break;
        case UMX_HELLO_OK:
            ctx->connected = 1u;
            break;
        case UMX_PING:
            (void)umx_send_direct(ctx, UMX_PONG, 0u, UMX_FLAG_UNRELIABLE, 0u,
                                  pkt->payload, pkt->payload_len);
            break;
        case UMX_OPEN:
            if (pkt->stream_id < UMX_MAX_STREAMS && pkt->payload_len >= 1u) {
                umx_stream_t *st = &ctx->streams[pkt->stream_id];
                st->state = UMX_ST_OPEN;
                st->svc_type = pkt->payload[0];
                st->tx_credits = pkt->ext ? pkt->ext : UMX_INIT_CREDITS;
                st->rx_credits = UMX_INIT_CREDITS;
                (void)umx_send_direct(ctx, UMX_OPEN_OK, pkt->stream_id,
                                      UMX_FLAG_UNRELIABLE, UMX_INIT_CREDITS, NULL, 0u);
            }
            break;
        case UMX_OPEN_OK:
            if (pkt->stream_id < UMX_MAX_STREAMS) {
                ctx->streams[pkt->stream_id].state = UMX_ST_OPEN;
                ctx->streams[pkt->stream_id].tx_credits = pkt->ext ? pkt->ext : UMX_INIT_CREDITS;
            }
            break;
        case UMX_ACK:
            if (pkt->stream_id < UMX_MAX_STREAMS && pkt->ext) {
                uint16_t nc = (uint16_t)ctx->streams[pkt->stream_id].tx_credits + pkt->ext;
                ctx->streams[pkt->stream_id].tx_credits = (nc > 255u) ? 255u : (uint8_t)nc;
            }
            break;
        case UMX_DATA:
            if (pkt->stream_id < UMX_MAX_STREAMS && !(pkt->flags & UMX_FLAG_UNRELIABLE) &&
                ctx->streams[pkt->stream_id].rx_credits > 0u) {
                ctx->streams[pkt->stream_id].rx_credits--;
            }
            if (pkt->flags & UMX_FLAG_ACK_REQ) {
                (void)umx_send_ack(ctx, pkt->stream_id, 0u);
            }
            break;
        case UMX_CLOSE:
            if (pkt->stream_id < UMX_MAX_STREAMS) {
                ctx->streams[pkt->stream_id].state = UMX_ST_CLOSED;
                (void)umx_send_ack(ctx, pkt->stream_id, 0u);
            }
            break;
        case UMX_RST:
            if (pkt->stream_id < UMX_MAX_STREAMS) {
                ctx->streams[pkt->stream_id].state = UMX_ST_CLOSED;
            }
            break;
        default:
            break;
    }

    if (ctx->event_fn) ctx->event_fn(ctx->user, pkt);
    return UMX_RX_OK;
}

int umx_tick(umx_ctx_t *ctx, uint32_t now_ms) {
    int sent = 0;
    for (uint8_t i = 0; i < UMX_TX_SLOTS; i++) {
        umx_tx_slot_t *q = &ctx->txq[i];
        if (!q->in_use) continue;
        if ((uint32_t)(now_ms - q->last_sent_ms) >= UMX_RETRY_MS) {
            if (q->retries >= UMX_MAX_RETRIES) {
                q->in_use = 0u;
                return -1;
            }
            q->retries++;
            q->last_sent_ms = now_ms;
            if (ctx->send_fn) ctx->send_fn(ctx->user, q->wire, q->wire_len);
            sent++;
        }
    }
    return sent;
}
