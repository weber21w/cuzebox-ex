#ifndef UN_TLS_SESSION_H
#define UN_TLS_SESSION_H
/* Integrity-checked framing for persisted UzeNet TLS 1.2 session tickets.
 * Pure C helpers shared by firmware/un_tls_session.inc and host tests. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define UN_TLS_TKT_MAGIC     0x554E544Bu /* "UNTK" */
#define UN_TLS_TKT_MAX_BYTES 1536u

typedef struct {
    uint32_t magic;
    uint32_t host_hash;
    uint32_t body_hash;
    uint16_t body_len;
    uint16_t reserved;
} UnTlsTicketHeader;

static inline uint32_t unts_hash(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < len; ++i) {
        h ^= (uint32_t)p[i];
        h *= 16777619u;
    }
    return h;
}

static inline uint32_t unts_endpoint_hash(const char *host, uint16_t port,
                                          uint8_t auth, uint8_t pki, uint8_t ca) {
    uint32_t h = 2166136261u;
    if (host) {
        for (size_t i = 0u; host[i] && i < 64u; ++i) {
            h ^= (uint8_t)host[i];
            h *= 16777619u;
        }
    }
    uint8_t meta[5] = {
        (uint8_t)(port & 0xffu), (uint8_t)(port >> 8), auth, pki, ca
    };
    for (size_t i = 0u; i < sizeof(meta); ++i) {
        h ^= meta[i];
        h *= 16777619u;
    }
    return h;
}

/* Pack header + body into dst; returns total packed bytes, or 0 on error. */
static inline size_t unts_pack(uint8_t *dst, size_t dst_cap, uint32_t host_hash,
                               const uint8_t *body, size_t body_len) {
    if (!dst || !body || !body_len || body_len > UN_TLS_TKT_MAX_BYTES) return 0u;
    size_t total = sizeof(UnTlsTicketHeader) + body_len;
    if (total > dst_cap) return 0u;
    UnTlsTicketHeader hdr;
    hdr.magic = UN_TLS_TKT_MAGIC;
    hdr.host_hash = host_hash;
    hdr.body_hash = unts_hash(body, body_len);
    hdr.body_len = (uint16_t)body_len;
    hdr.reserved = 0u;
    memcpy(dst, &hdr, sizeof(hdr));
    memcpy(dst + sizeof(hdr), body, body_len);
    return total;
}

/* Validate packed blob against expected_host_hash and checksum. Returns 1 on valid. */
static inline int unts_unpack(const uint8_t *src, size_t src_len,
                              uint32_t expected_host_hash,
                              const uint8_t **body_out, size_t *body_len_out) {
    if (!src || src_len <= sizeof(UnTlsTicketHeader)) return 0;
    UnTlsTicketHeader hdr;
    memcpy(&hdr, src, sizeof(hdr));
    if (hdr.magic != UN_TLS_TKT_MAGIC || hdr.reserved != 0u) return 0;
    if (hdr.host_hash != expected_host_hash) return 0;
    if (!hdr.body_len || hdr.body_len > UN_TLS_TKT_MAX_BYTES) return 0;
    if (sizeof(UnTlsTicketHeader) + hdr.body_len != src_len) return 0;
    const uint8_t *body = src + sizeof(UnTlsTicketHeader);
    if (unts_hash(body, hdr.body_len) != hdr.body_hash) return 0;
    if (body_out) *body_out = body;
    if (body_len_out) *body_len_out = hdr.body_len;
    return 1;
}

#endif
