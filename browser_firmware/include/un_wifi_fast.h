#ifndef UN_WIFI_FAST_H
#define UN_WIFI_FAST_H
/* Fast Wi-Fi station reconnect hint (BSSID + primary channel cached in NVS).
 * Applied in RAM only (WIFI_STORAGE_RAM) so stock flash Wi-Fi config is never
 * altered. If association fails before connecting, the hint is cleared in RAM
 * so the next retry immediately falls back to a normal all-channel scan. */
#include <stdint.h>
#include <string.h>

#define UN_WIFI_FAST_MAGIC 0x554E5746u /* "UNWF" */

typedef struct {
    uint32_t magic;
    uint32_t ssid_hash;
    uint8_t  bssid[6];
    uint8_t  channel;
    uint8_t  check;
} UnWifiFastHint;

typedef struct {
    UnWifiFastHint hint;
    UnWifiFastHint pending;
    uint8_t loaded;
    uint8_t applied;
    uint8_t connected;
    uint8_t save_pending;
} UnWifiFastState;

static inline uint32_t unwf_hash_ssid(const uint8_t *ssid, unsigned len) {
    uint32_t h = 2166136261u;
    if (!ssid) return 0u;
    if (len > 32u) len = 32u;
    for (unsigned i = 0u; i < len && ssid[i]; ++i) {
        h ^= (uint32_t)ssid[i];
        h *= 16777619u;
    }
    return h;
}

static inline uint8_t unwf_checksum(const UnWifiFastHint *h) {
    uint32_t x = h->magic ^ h->ssid_hash ^ h->channel;
    for (unsigned i = 0u; i < 6u; ++i) x = (x * 33u) ^ h->bssid[i];
    x ^= x >> 16;
    x ^= x >> 8;
    return (uint8_t)(x & 0xffu);
}

static inline int unwf_bssid_nonzero(const uint8_t bssid[6]) {
    uint8_t acc = 0u;
    for (unsigned i = 0u; i < 6u; ++i) acc |= bssid[i];
    return acc != 0u;
}

static inline int unwf_valid(const UnWifiFastHint *h) {
    return h && h->magic == UN_WIFI_FAST_MAGIC &&
           h->channel >= 1u && h->channel <= 14u &&
           unwf_bssid_nonzero(h->bssid) &&
           h->check == unwf_checksum(h);
}

static inline void unwf_build(UnWifiFastHint *out, const uint8_t *ssid, unsigned ssid_len,
                              const uint8_t bssid[6], uint8_t channel) {
    memset(out, 0, sizeof(*out));
    out->magic = UN_WIFI_FAST_MAGIC;
    out->ssid_hash = unwf_hash_ssid(ssid, ssid_len);
    memcpy(out->bssid, bssid, 6u);
    out->channel = channel;
    out->check = unwf_checksum(out);
}

/* Returns 1 if the loaded hint matches the configured SSID and can be applied
 * (caller must check that user did not already pin bssid_set or channel). */
static inline int unwf_should_apply(const UnWifiFastState *s, const uint8_t *ssid,
                                    unsigned ssid_len, int user_bssid_set, uint8_t user_channel) {
    if (!s || !s->loaded || s->connected || user_bssid_set || user_channel) return 0;
    if (!ssid || !ssid[0] || !unwf_valid(&s->hint)) return 0;
    return s->hint.ssid_hash == unwf_hash_ssid(ssid, ssid_len);
}

/* Record a successful STA connection; returns 1 if NVS should be updated. */
static inline int unwf_on_connected(UnWifiFastState *s, const uint8_t *ssid, unsigned ssid_len,
                                    const uint8_t bssid[6], uint8_t channel) {
    UnWifiFastHint next;
    if (!s || !ssid || !ssid[0] || !bssid || channel < 1u || channel > 14u || !unwf_bssid_nonzero(bssid))
        return 0;
    s->connected = 1u;
    unwf_build(&next, ssid, ssid_len, bssid, channel);
    if (s->loaded && memcmp(&s->hint, &next, sizeof(next)) == 0) return 0;
    s->hint = next;
    s->pending = next;
    s->loaded = 1u;
    s->save_pending = 1u;
    return 1;
}

/* On disconnect before connecting, return 1 to clear the RAM fast-scan hint and
 * fall back to an all-channel scan. */
static inline int unwf_on_disconnected(UnWifiFastState *s) {
    if (!s) return 0;
    if (s->applied && !s->connected) {
        s->applied = 0u;
        return 1;
    }
    return 0;
}

#endif
