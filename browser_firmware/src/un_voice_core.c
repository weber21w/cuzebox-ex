#ifdef ESP_PLATFORM
#pragma GCC optimize ("Os,no-inline-small-functions,no-inline-functions-called-once")
#include "sdkconfig.h"
#endif
/*
 *  Portable UzeNet Voice Coprocessor Core (ESP8266 / ESP32-C3 / CUzeboxEX)
 *
 *  Pure integer C99/C17, zero dynamic allocation inside the core, zero float.
 */

#include "un_voice_core.h"
#include <stddef.h>
#include <string.h>

#if defined(CONFIG_IDF_TARGET_ESP8266) && defined(__XTENSA__)
#  define UV_ALIGN4 __attribute__((aligned(4)))
static inline uint8_t uv_ro_u8(const uint8_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 2];
    return (uint8_t)(w >> ((i & 3u) << 3));
}
static inline int8_t uv_ro_i8(const int8_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 2];
    return (int8_t)(w >> ((i & 3u) << 3));
}
static inline uint16_t uv_ro_u16(const uint16_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 1];
    return (uint16_t)(w >> ((i & 1u) << 4));
}
static inline int16_t uv_ro_i16(const int16_t *p, uint32_t i) {
    return (int16_t)uv_ro_u16((const uint16_t *)(const void *)p, i);
}
#else
#  define UV_ALIGN4
#  define uv_ro_u8(p, i)  ((p)[i])
#  define uv_ro_i8(p, i)  ((p)[i])
#  define uv_ro_u16(p, i) ((p)[i])
#  define uv_ro_i16(p, i) ((p)[i])
#endif

#if defined(CONFIG_IDF_TARGET_ESP8266) && defined(__XTENSA__) && !defined(UN_COPROC_C_REF)
#  define UN_VOICE_XTENSA_ASM 1
extern uint8_t un_asm_ima4_enc_sample(int16_t *io_pred, uint8_t *io_idx, int16_t sample);
extern int16_t un_asm_ima4_dec_nib(int16_t *io_pred, uint8_t *io_idx, uint8_t nib);
extern uint8_t un_asm_uv_ulaw_enc(int16_t s);
extern int16_t un_asm_uv_ulaw_dec(uint8_t u);
extern uint16_t un_asm_uv_plc_lag(const int16_t *pcm, uint32_t rd, uint32_t mask);
extern uint32_t un_asm_uv_gain_peak(int16_t *mix, uint32_t n, uint32_t gain);
extern int16_t  un_asm_uv_apply_fx(int16_t *fx3, uint32_t *mod_phase, int32_t s,
                                   uint32_t mode_div, const int16_t *sin_q);
extern uint32_t un_asm_uv_mix_peer(int16_t *peer_state, int16_t *mix,
                                   uint32_t want, uint32_t pg_mask);
extern void     un_asm_uv_pack_pcm8(const int16_t *mix, uint8_t *dst,
                                    uint32_t n, uint32_t xor_mask);
_Static_assert(offsetof(un_voice_ctx_t, fx_hpf_y) == offsetof(un_voice_ctx_t, fx_hpf_x) + 2 &&
               offsetof(un_voice_ctx_t, fx_lpf_y) == offsetof(un_voice_ctx_t, fx_hpf_x) + 4,
               "un_asm_uv_apply_fx expects fx_hpf_x/fx_hpf_y/fx_lpf_y adjacent");
_Static_assert(offsetof(un_voice_peer_t, wr)  == offsetof(un_voice_peer_t, last_sample) + 2 &&
               offsetof(un_voice_peer_t, rd)  == offsetof(un_voice_peer_t, last_sample) + 4 &&
               offsetof(un_voice_peer_t, pcm) == offsetof(un_voice_peer_t, last_sample) + 6,
               "un_asm_uv_mix_peer expects last_sample/wr/rd/pcm contiguous");
#endif

static int16_t uv_sat_add16(int16_t a, int32_t b) {
    int32_t acc = (int32_t)a + b;
    if (acc > 32767) return 32767;
    if (acc < -32768) return -32768;
    return (int16_t)acc;
}

#ifdef UN_VOICE_XTENSA_ASM
#define uv_gain_peak(buf_, n_, gain_) un_asm_uv_gain_peak((buf_), (n_), (gain_))
#else
static uint32_t uv_gain_peak(int16_t *buf, uint16_t n, uint8_t gain) {
    uint32_t peak = 0u;
    for (uint16_t i = 0u; i < n; ++i) {
        int32_t s = ((int32_t)buf[i] * (int32_t)gain) >> 7;
        if (s > 32767) s = 32767;
        else if (s < -32768) s = -32768;
        buf[i] = (int16_t)s;
        uint32_t mag = (uint32_t)(s < 0 ? -s : s);
        if (mag > peak) peak = mag;
    }
    return peak;
}
#endif

#ifndef UN_VOICE_XTENSA_ASM
/* Standard Intel/DVI IMA-ADPCM tables (identical to uzemic_protocol.h) */
static const int8_t UV_ALIGN4 uv_idx_tab[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

static const uint16_t UV_ALIGN4 uv_step_tab[90] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767, 0
};
#endif

/* Quarter-wave Q15 sine table (64 entries -> 256-step full sine, zero float!) */
static const int16_t UV_ALIGN4 uv_sin_q[66] = {
        0,   804,  1608,  2410,  3212,  4011,  4808,  5602,
     6393,  7179,  7962,  8739,  9512, 10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
    32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767, 0
};

static int16_t uv_sin256(uint8_t idx) {
    uint8_t q = idx >> 6;
    uint8_t p = idx & 63u;
    switch (q) {
        case 0u: return uv_ro_i16(uv_sin_q, p);
        case 1u: return uv_ro_i16(uv_sin_q, 64u - p);
        case 2u: return (int16_t)(-uv_ro_i16(uv_sin_q, p));
        default: return (int16_t)(-uv_ro_i16(uv_sin_q, 64u - p));
    }
}

static void uv_adpcm_reset(un_voice_adpcm_t *st) {
    st->pred = 0;
    st->step_index = 0u;
}

static uint8_t uv_adpcm_enc(un_voice_adpcm_t *st, int16_t sample) {
#ifdef UN_VOICE_XTENSA_ASM
    return un_asm_ima4_enc_sample(&st->pred, &st->step_index, sample);
#else
    int32_t diff = (int32_t)sample - (int32_t)st->pred;
    uint8_t sign = 0u;
    uint16_t step = uv_ro_u16(uv_step_tab, st->step_index);
    uint8_t delta = 0u;
    int32_t vpdiff = (int32_t)(step >> 3);
    int32_t pred;
    int16_t idx;

    if (diff < 0) { sign = 8u; diff = -diff; }
    if (diff >= (int32_t)step) { delta |= 4u; diff -= (int32_t)step; vpdiff += (int32_t)step; }
    step >>= 1;
    if (diff >= (int32_t)step) { delta |= 2u; diff -= (int32_t)step; vpdiff += (int32_t)step; }
    step >>= 1;
    if (diff >= (int32_t)step) { delta |= 1u; vpdiff += (int32_t)step; }

    pred = (int32_t)st->pred + (sign ? -vpdiff : vpdiff);
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;
    st->pred = (int16_t)pred;

    delta |= sign;
    idx = (int16_t)st->step_index + (int16_t)uv_ro_i8(uv_idx_tab, delta);
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;
    st->step_index = (uint8_t)idx;
    return delta;
#endif
}

static int16_t uv_adpcm_dec(un_voice_adpcm_t *st, uint8_t nibble) {
#ifdef UN_VOICE_XTENSA_ASM
    return un_asm_ima4_dec_nib(&st->pred, &st->step_index, nibble);
#else
    uint8_t delta = nibble & 0x0Fu;
    uint16_t step = uv_ro_u16(uv_step_tab, st->step_index);
    int32_t vpdiff = (int32_t)(step >> 3);
    int32_t pred;
    int16_t idx;

    if (delta & 4u) vpdiff += (int32_t)step;
    if (delta & 2u) vpdiff += (int32_t)(step >> 1);
    if (delta & 1u) vpdiff += (int32_t)(step >> 2);

    pred = (int32_t)st->pred + ((delta & 8u) ? -vpdiff : vpdiff);
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;
    st->pred = (int16_t)pred;

    idx = (int16_t)st->step_index + (int16_t)uv_ro_i8(uv_idx_tab, delta);
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;
    st->step_index = (uint8_t)idx;
    return st->pred;
#endif
}

/* Standard ITU-T G.711 u-law encode/decode for VoIP/SIP interop */
#ifdef UN_VOICE_XTENSA_ASM
#define uv_ulaw_enc un_asm_uv_ulaw_enc
#define uv_ulaw_dec un_asm_uv_ulaw_dec
#else
static uint8_t uv_ulaw_enc(int16_t s) {
    uint8_t sign = 0u;
    int32_t mag = s;
    uint8_t exp = 7u;
    uint8_t mant;
    if (mag < 0) { sign = 0x80u; mag = -mag; }
    if (mag > 32635) mag = 32635;
    mag += 132;
    for (uint8_t m = 0x4000u >> 7; exp > 0u; exp--) {
        if (mag & (1 << (exp + 7u))) break;
        (void)m;
    }
    mant = (uint8_t)((mag >> (exp + 3u)) & 0x0Fu);
    return (uint8_t)~(sign | (uint8_t)(exp << 4) | mant);
}

static int16_t uv_ulaw_dec(uint8_t u) {
    uint8_t c = (uint8_t)~u;
    int32_t t = (((int32_t)(c & 0x0Fu) << 3) + 0x84) << ((c & 0x70u) >> 4);
    t -= 0x84;
    return (c & 0x80u) ? (int16_t)(-t) : (int16_t)t;
}
#endif

static uint32_t uv_sample_rate(uint8_t div) {
    if (div == 1u) return 15734u;
    if (div == 4u) return 3933u;
    return 7867u;
}

static uint16_t uv_frame_samples(uint8_t div) {
    if (div == 1u) return 262u;
    if (div == 4u) return 66u;
    return 131u;
}

static uint16_t uv_peer_used(const un_voice_peer_t *p) {
    return (uint16_t)((p->wr - p->rd) & (UN_VOICE_JITTER_CAP - 1u));
}

static void uv_peer_push(un_voice_peer_t *p, int16_t s) {
    uint16_t next = (uint16_t)((p->wr + 1u) & (UN_VOICE_JITTER_CAP - 1u));
    if (next == p->rd) {
        p->rd = (uint16_t)((p->rd + 1u) & (UN_VOICE_JITTER_CAP - 1u));
    }
    p->pcm[p->wr] = s;
    p->wr = next;
}

static uint16_t uv_rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t uv_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void uv_wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void uv_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint8_t uv_valid_codec(uint8_t c) {
    return (c >= UN_VOICE_CODEC_ADPCM4 && c <= UN_VOICE_CODEC_BRR2_F01) ? c : UN_VOICE_CODEC_ADPCM4;
}

static uint8_t uv_is_brr_codec(uint8_t c) {
    return (c >= UN_VOICE_CODEC_BRR2 && c <= UN_VOICE_CODEC_BRR2_F01) ? 1u : 0u;
}

static uint8_t uv_brr_block_bytes(uint8_t c) {
    return (c == UN_VOICE_CODEC_BRR3) ? 7u : 5u;
}

static const int8_t UV_ALIGN4 uv_brr_c1[4] = { 0, 60, 122, 115 };
static const int8_t UV_ALIGN4 uv_brr_c2[4] = { 0,  0, -60, -52 };
static const uint8_t UV_ALIGN4 uv_brr_steps[16] = {
    0u, 1u, 2u, 3u, 4u, 5u, 7u, 9u, 12u, 16u, 21u, 27u, 35u, 45u, 55u, 63u
};

static int16_t uv_brrx_pred(uint8_t filt, int8_t s1, int8_t s2) {
    uint8_t f = filt & 3u;
    int32_t num = (int32_t)uv_ro_i8(uv_brr_c1, f) * (int32_t)s1 +
                  (int32_t)uv_ro_i8(uv_brr_c2, f) * (int32_t)s2 +
                  ((f == 1u) ? 60 : 0);
    return (int16_t)((int32_t)(((uint32_t)(num + 32768)) >> 6) - 512);
}

static void uv_brrx_deltas(uint8_t step, uint8_t is_brr3, int8_t dl[8]) {
    uint8_t half = is_brr3 ? 4u : 2u;
    for (uint8_t i = 0u; i < half; ++i) {
        int m = (int)(2u * i + 1u);
        int d = is_brr3 ? ((m * (int)step + 2) >> 2)
                        : ((m * (int)step + 1) >> 1);
        dl[half + i] = (int8_t)d;
        dl[half - 1u - i] = (int8_t)(-d);
    }
}

/* Unified BRR2 (5 B / 16 sm), BRR2_F01 (5 B / 16 sm, no-clamp f0/f1),
 * and BRR3 (7 B / 16 sm, 2+1 bitplane) block encoder. */
void un_voice_brrx_enc_block(const int16_t blk16[16], int8_t *io_s1, int8_t *io_s2,
                             uint8_t *dst, uint8_t codec) {
    const uint8_t is_brr3  = (codec == UN_VOICE_CODEC_BRR3) ? 1u : 0u;
    const uint8_t no_clamp = (codec == UN_VOICE_CODEC_BRR2_F01) ? 1u : 0u;
    const uint8_t max_f    = no_clamp ? 2u : 4u;
    const uint8_t nlevels  = is_brr3 ? 8u : 4u;
    int8_t t8[16];
    int8_t s1_init = *io_s1, s2_init = *io_s2;
    int8_t best_s1 = s1_init, best_s2 = s2_init;
    uint32_t best_err = 0xFFFFFFFFu, best_lo = 0u;
    uint16_t best_hi = 0u;
    uint8_t best_hdr = 0u;

    for (uint8_t k = 0u; k < 16u; ++k) {
        int32_t v = ((int32_t)blk16[k] + 128) >> 8;
        if (v > 127) v = 127;
        else if (v < -128) v = -128;
        t8[k] = (int8_t)v;
    }

    for (uint8_t f = 0u; f < max_f; ++f) {
        for (uint8_t ci = 0u; ci < 16u; ++ci) {
            uint8_t step = uv_ro_u8(uv_brr_steps, ci);
            int8_t dl[8];
            int8_t ts1 = s1_init, ts2 = s2_init;
            uint32_t err = 0u, lo32 = 0u;
            uint16_t hi16 = 0u;
            uv_brrx_deltas(step, is_brr3, dl);

            for (uint8_t k = 0u; k < 16u; ++k) {
                int pr = (int)uv_brrx_pred(f, ts1, ts2);
                int target = (int)t8[k];
                uint32_t be = 0xFFFFFFFFu;
                uint8_t bc = 0u;
                int8_t bv = (int8_t)pr;

                for (uint8_t c = 0u; c < nlevels; ++c) {
                    int v = pr + (int)dl[c];
                    if (no_clamp) {
                        if (v < -128 || v > 127) continue;
                    } else {
                        if (v > 127) v = 127;
                        else if (v < -128) v = -128;
                    }
                    int d = target - v;
                    uint32_t e = (uint32_t)(d * d);
                    if (e < be) {
                        be = e;
                        bc = c;
                        bv = (int8_t)v;
                    }
                }
                if (be == 0xFFFFFFFFu) { err = 0xFFFFFFFFu; break; }
                err += be;
                if (err >= best_err) break;
                ts2 = ts1;
                ts1 = bv;
                lo32 |= (uint32_t)(bc & 3u) << (k << 1);
                if (bc & 4u) hi16 |= (uint16_t)(1u << k);
            }
            if (err < best_err) {
                best_err = err;
                best_hdr = (uint8_t)((step << 2) | f);
                best_lo = lo32;
                best_hi = hi16;
                best_s1 = ts1;
                best_s2 = ts2;
                if (best_err == 0u) goto brrx_done;
            }
        }
    }

brrx_done:
    *io_s1 = best_s1;
    *io_s2 = best_s2;
    dst[0] = best_hdr;
    uv_wr32(dst + 1u, best_lo);
    if (is_brr3) uv_wr16(dst + 5u, best_hi);
}

static void uv_brrx_dec8(const uint8_t *src, int8_t *io_s1, int8_t *io_s2,
                         int8_t out8[16], uint8_t is_brr3) {
    uint8_t hdr = src[0];
    int8_t dl[8];
    int8_t s1 = *io_s1, s2 = *io_s2;
    uint32_t lo32 = uv_rd32(src + 1u);
    uint16_t hi16 = is_brr3 ? uv_rd16(src + 5u) : 0u;
    uv_brrx_deltas((uint8_t)(hdr >> 2), is_brr3, dl);

    for (uint8_t k = 0u; k < 16u; ++k) {
        uint8_t c = (uint8_t)((lo32 & 3u) | ((hi16 & 1u) << 2));
        lo32 >>= 2;
        hi16 >>= 1;
        int v = (int)uv_brrx_pred(hdr, s1, s2) + (int)dl[c];
        if (v > 127) v = 127;
        else if (v < -128) v = -128;
        s2 = s1;
        s1 = (int8_t)v;
        out8[k] = s1;
    }
    *io_s1 = s1;
    *io_s2 = s2;
}

void un_voice_brrx_dec_block(const uint8_t *src, int8_t *io_s1, int8_t *io_s2,
                             int16_t out16[16], uint8_t is_brr3) {
    int8_t out8[16];
    uv_brrx_dec8(src, io_s1, io_s2, out8, is_brr3);
    for (uint8_t k = 0u; k < 16u; ++k) {
        out16[k] = (int16_t)((uint16_t)(uint8_t)out8[k] << 8);
    }
}

static uint16_t uv_preroll_samples(uint8_t sample_div) {
    uint16_t pr = (uint16_t)(uv_frame_samples(sample_div) * 3u);
    if (pr > (UN_VOICE_JITTER_CAP / 2u)) pr = (uint16_t)(UN_VOICE_JITTER_CAP / 2u);
    return pr;
}

static void uv_send_ul_bundle(un_voice_ctx_t *v, uint32_t now_ms, uint8_t flush_tail) {
    uint8_t pkt[UN_VOICE_UDP_MAX_PKT];
    uint16_t n = v->ul_pcm_count;
    uint16_t consumed = n;
    uint8_t payload_len = 0u;
    un_voice_adpcm_t enc;
    uint8_t codec = v->net_codec ? v->net_codec : v->ul_codec;

    if (n == 0u) return;
    if (n > UN_VOICE_TX_BUNDLE_MAX) n = UN_VOICE_TX_BUNDLE_MAX;

    /* Encode self-contained UDP packet with predictor pre-seeded to current signal level */
    uv_adpcm_reset(&enc);
    if (codec == UN_VOICE_CODEC_ADPCM4) {
        if (n & 1u) n--; /* Even sample count for clean nibble packing */
        if (n == 0u) return;
        consumed = n;
        enc.pred = v->ul_pcm[0];
        enc.step_index = (v->ul_codec == UN_VOICE_CODEC_ADPCM4) ? v->ul_uart_dec.step_index : 24u;
        if (enc.step_index > 88u) enc.step_index = 88u;
        un_voice_adpcm_t hdr_st = enc;
        for (uint16_t i = 0u; i < n; i += 2u) {
            uint8_t n0 = uv_adpcm_enc(&enc, v->ul_pcm[i]);
            uint8_t n1 = uv_adpcm_enc(&enc, v->ul_pcm[i + 1u]);
            pkt[UN_VOICE_UDP_HDR_SIZE + payload_len] = (uint8_t)((n0 & 0x0Fu) | ((n1 & 0x0Fu) << 4));
            payload_len++;
        }
        uv_wr16(pkt + 10u, (uint16_t)hdr_st.pred);
        pkt[12u] = hdr_st.step_index;
    } else if (uv_is_brr_codec(codec)) {
        uint8_t blk_b = uv_brr_block_bytes(codec);
        uint16_t nblk = (uint16_t)((n + (flush_tail ? 15u : 0u)) >> 4);
        int16_t tail_blk[16];
        if (nblk == 0u) return;

        int8_t init_s1 = (int8_t)((int16_t)v->ul_pcm[0] >> 8);
        int8_t s1 = init_s1, s2 = init_s1;
        consumed = 0u;
        for (uint16_t b = 0u; b < nblk; ++b) {
            const int16_t *src_blk = v->ul_pcm + consumed;
            if ((uint16_t)(consumed + 16u) > n) {
                uint16_t rem = (uint16_t)(n - consumed);
                for (uint16_t k = 0u; k < 16u; ++k) {
                    tail_blk[k] = (k < rem) ? v->ul_pcm[consumed + k] : v->ul_pcm[n - 1u];
                }
                src_blk = tail_blk;
                consumed = n;
            } else {
                consumed = (uint16_t)(consumed + 16u);
            }
            un_voice_brrx_enc_block(src_blk, &s1, &s2,
                                    pkt + UN_VOICE_UDP_HDR_SIZE + payload_len, codec);
            payload_len = (uint8_t)(payload_len + blk_b);
        }
        pkt[10u] = (uint8_t)init_s1;
        pkt[11u] = (uint8_t)init_s1;
        pkt[12u] = 0u;
    } else if (codec == UN_VOICE_CODEC_ULAW8) {
        if (n > 255u) n = 255u;
        consumed = n;
        for (uint16_t i = 0u; i < n; ++i) {
            pkt[UN_VOICE_UDP_HDR_SIZE + i] = uv_ulaw_enc(v->ul_pcm[i]);
        }
        payload_len = (uint8_t)n;
        uv_wr16(pkt + 10u, 0u);
        pkt[12u] = 0u;
    } else {
        uint8_t xm = (codec == UN_VOICE_CODEC_PCM8_U8) ? 0x80u : 0u;
        if (n > 255u) n = 255u;
        consumed = n;
        for (uint16_t i = 0u; i < n; ++i) {
            pkt[UN_VOICE_UDP_HDR_SIZE + i] = (uint8_t)(((uint16_t)v->ul_pcm[i] >> 8) ^ xm);
        }
        payload_len = (uint8_t)n;
        uv_wr16(pkt + 10u, 0u);
        pkt[12u] = 0u;
    }

    pkt[0u] = UN_VOICE_UDP_MAGIC0;
    pkt[1u] = UN_VOICE_UDP_MAGIC1;
    uv_wr32(pkt + 2u, v->room_id);
    pkt[6u] = v->local_peer_id;
    pkt[7u] = (uint8_t)((codec & 0x07u) | ((v->sample_div & 0x03u) << 3) | (v->ul_talkspurt ? 0x20u : 0u));
    uv_wr16(pkt + 8u, v->ul_udp_seq++);
    pkt[13u] = payload_len;

    v->ul_talkspurt = 0u;
    if (consumed < v->ul_pcm_count) {
        uint16_t left = (uint16_t)(v->ul_pcm_count - consumed);
        memmove(v->ul_pcm, v->ul_pcm + consumed, left * sizeof(int16_t));
        v->ul_pcm_count = left;
    } else {
        v->ul_pcm_count = 0u;
    }

    if (v->mode == UN_VOICE_MODE_LOOPBACK) {
        un_voice_rx_udp(v, pkt, (uint16_t)(UN_VOICE_UDP_HDR_SIZE + payload_len), now_ms);
    } else if (v->plat.send_udp) {
        v->plat.send_udp(v->plat.user, pkt, (uint16_t)(UN_VOICE_UDP_HDR_SIZE + payload_len));
    }
}

#if !defined(__XTENSA__) || defined(CONFIG_UN_VOICE_PHONE)
static int16_t uv_next_tone_sample(un_voice_ctx_t *v) {
    if (v->tone_samples_left == 0u) return 0;
    v->tone_samples_left--;
    int32_t s1 = uv_sin256((uint8_t)(v->tone_phase1 >> 24));
    int32_t s2 = v->tone_step2 ? uv_sin256((uint8_t)(v->tone_phase2 >> 24)) : 0;
    v->tone_phase1 += v->tone_step1;
    v->tone_phase2 += v->tone_step2;
    return (int16_t)((s1 + s2) >> 2); /* Comfortable -6 dBFS tone level */
}
#endif

static int uv_clip_read_byte(un_voice_ctx_t *v, uint8_t *out) {
    if (!v->clip_active || !v->plat.flash_read) return 0;
    if (v->clip_buf_pos >= v->clip_buf_len) {
        uint32_t rem = (v->clip_pos < v->clip_len) ? (v->clip_len - v->clip_pos) : 0u;
        if (rem == 0u) {
            if (v->clip_flags & UN_VOICE_CLIP_LOOP) {
                v->clip_pos = 0u;
                v->clip_nib_hi = 0u;
                uv_adpcm_reset(&v->clip_adpcm);
                v->clip_brr_s1 = 0;
                v->clip_brr_s2 = 0;
                rem = v->clip_len;
            } else {
                v->clip_active = 0u;
                return 0;
            }
        }
        uint16_t want = (rem > sizeof(v->clip_buf)) ? (uint16_t)sizeof(v->clip_buf) : (uint16_t)rem;
        if (v->plat.flash_read(v->plat.user, v->clip_base + v->clip_pos, v->clip_buf, want) != 0) {
            v->clip_active = 0u;
            return 0;
        }
        v->clip_pos += want;
        v->clip_buf_pos = 0u;
        v->clip_buf_len = (uint8_t)want;
    }
    *out = v->clip_buf[v->clip_buf_pos++];
    return 1;
}

static int16_t uv_next_clip_sample(un_voice_ctx_t *v, uint8_t *got) {
    int16_t s = 0;
    if (!v->clip_active) {
        if (got) *got = 0u;
        return 0;
    }
    if (v->clip_codec == UN_VOICE_CODEC_ADPCM4) {
        if (!v->clip_nib_hi) {
            if (!uv_clip_read_byte(v, &v->clip_cur_byte)) {
                if (got) *got = 0u;
                return 0;
            }
            s = uv_adpcm_dec(&v->clip_adpcm, (uint8_t)(v->clip_cur_byte & 0x0Fu));
            v->clip_nib_hi = 1u;
        } else {
            s = uv_adpcm_dec(&v->clip_adpcm, (uint8_t)(v->clip_cur_byte >> 4));
            v->clip_nib_hi = 0u;
        }
    } else if (uv_is_brr_codec(v->clip_codec)) {
        if (v->clip_brr_pos >= 16u) {
            uint8_t blk[7];
            uint8_t blk_b = uv_brr_block_bytes(v->clip_codec);
            for (uint8_t i = 0u; i < blk_b; ++i) {
                if (!uv_clip_read_byte(v, &blk[i])) {
                    if (got) *got = 0u;
                    return 0;
                }
            }
            uv_brrx_dec8(blk, &v->clip_brr_s1, &v->clip_brr_s2,
                         v->clip_brr_pcm, (v->clip_codec == UN_VOICE_CODEC_BRR3) ? 1u : 0u);
            v->clip_brr_pos = 0u;
        }
        s = (int16_t)((uint16_t)(uint8_t)v->clip_brr_pcm[v->clip_brr_pos++] << 8);
    } else {
        uint8_t b = 0u;
        if (!uv_clip_read_byte(v, &b)) {
            if (got) *got = 0u;
            return 0;
        }
        if (v->clip_codec == UN_VOICE_CODEC_ULAW8) s = uv_ulaw_dec(b);
        else if (v->clip_codec == UN_VOICE_CODEC_PCM8_U8) s = (int16_t)((uint16_t)(uint8_t)(b ^ 0x80u) << 8);
        else s = (int16_t)((uint16_t)b << 8);
    }
    if (got) *got = 1u;
    int32_t g = ((int32_t)s * (int32_t)v->clip_gain) >> 7;
    if (g > 32767) g = 32767;
    else if (g < -32768) g = -32768;
    return (int16_t)g;
}

/* Optional integer voice FX (walkie-talkie radio, robot ring-mod, narrowband telephone) */
static int16_t uv_apply_fx(un_voice_ctx_t *v, int16_t s) {
#ifdef UN_VOICE_XTENSA_ASM
    return un_asm_uv_apply_fx(&v->fx_hpf_x, &v->fx_mod_phase, s,
                              (uint32_t)v->fx_mode | ((uint32_t)v->sample_div << 8), uv_sin_q);
#else
    if (v->fx_mode == UN_VOICE_FX_NONE) return s;
    if (v->fx_mode == UN_VOICE_FX_RADIO) {
        /* 1-pole high-pass (~500 Hz) + gentle overdrive soft-clip for walkie-talkie grit */
        int32_t y = ((int32_t)v->fx_hpf_y * 6 + ((int32_t)s - (int32_t)v->fx_hpf_x) * 6) >> 3;
        v->fx_hpf_x = s;
        if (y > 24000) y = 24000 + ((y - 24000) >> 2);
        else if (y < -24000) y = -24000 + ((y + 24000) >> 2);
        if (y > 32767) y = 32767;
        else if (y < -32768) y = -32768;
        v->fx_hpf_y = (int16_t)y;
        return (int16_t)y;
    }
    if (v->fx_mode == UN_VOICE_FX_ROBOT) {
        /* 180 Hz integer ring-modulator using uv_sin256 (compile-time folded, 0 runtime div) */
        uint32_t step = (v->sample_div == 1u) ? (uint32_t)(((uint64_t)180u << 32) / 15734u)
                      : (v->sample_div == 4u) ? (uint32_t)(((uint64_t)180u << 32) / 3933u)
                                              : (uint32_t)(((uint64_t)180u << 32) / 7867u);
        int32_t mod = uv_sin256((uint8_t)(v->fx_mod_phase >> 24));
        v->fx_mod_phase += step;
        int32_t y = ((int32_t)s * mod) >> 14;
        if (y > 32767) y = 32767;
        else if (y < -32768) y = -32768;
        return (int16_t)y;
    }
    if (v->fx_mode == UN_VOICE_FX_TELEPHONE) {
        /* Bandpass: HPF (~350 Hz) + 1-pole LPF (~2.4 kHz) */
        int32_t hp = ((int32_t)v->fx_hpf_y * 7 + ((int32_t)s - (int32_t)v->fx_hpf_x) * 7) >> 3;
        v->fx_hpf_x = s;
        if (hp > 32767) hp = 32767; else if (hp < -32768) hp = -32768;
        v->fx_hpf_y = (int16_t)hp;
        int32_t lp = ((int32_t)v->fx_lpf_y * 3 + hp * 5) >> 3;
        v->fx_lpf_y = (int16_t)lp;
        return (int16_t)lp;
    }
    return s;
#endif
}

static int16_t uv_next_roger_sample(un_voice_ctx_t *v) {
    if (v->fx_roger_left == 0u) return 0;
    v->fx_roger_left--;
    uint32_t step = (v->sample_div == 1u) ? (uint32_t)(((uint64_t)1200u << 32) / 15734u)
                  : (v->sample_div == 4u) ? (uint32_t)(((uint64_t)1200u << 32) / 3933u)
                                          : (uint32_t)(((uint64_t)1200u << 32) / 7867u);
    int16_t s = (int16_t)(uv_sin256((uint8_t)(v->fx_roger_phase >> 24)) >> 2);
    v->fx_roger_phase += step;
    return s;
}

void un_voice_init(un_voice_ctx_t *v, const un_voice_plat_t *plat) {
    if (!v) return;
    memset(v, 0, sizeof(*v));
    if (plat) v->plat = *plat;
    v->tx_gain = 128u;
    v->rx_gain = 128u;
    v->sample_div = 2u;
    v->uart_codec = UN_VOICE_CODEC_ADPCM4;
    v->ul_codec = UN_VOICE_CODEC_ADPCM4;
    v->dl_codec = UN_VOICE_CODEC_ADPCM4;
    v->net_codec = UN_VOICE_CODEC_ADPCM4;
}

void un_voice_open(un_voice_ctx_t *v, uint8_t mode, uint8_t uart_codec,
                   uint8_t net_codec, uint8_t sample_div, uint8_t cfg_flags,
                   uint32_t room_id, uint8_t peer_id,
                   uint16_t local_port, uint16_t remote_port) {
    un_voice_plat_t saved_plat;
    uint8_t dl_c, ul_c;
    if (!v) return;
    saved_plat = v->plat;
    memset(v, 0, sizeof(*v));
    v->plat = saved_plat;
    v->active = 1u;
    v->mode = mode;
    dl_c = uv_valid_codec(UN_VOICE_DL_CODEC(uart_codec));
    ul_c = uv_valid_codec(UN_VOICE_UL_CODEC(uart_codec));
    v->dl_codec = dl_c;
    v->ul_codec = ul_c;
    v->uart_codec = (ul_c == dl_c) ? dl_c : UN_VOICE_UART_CODEC(ul_c, dl_c);
    v->net_codec = (net_codec >= UN_VOICE_CODEC_ADPCM4 && net_codec <= UN_VOICE_CODEC_BRR2_F01)
                       ? net_codec : UN_VOICE_CODEC_ADPCM4;
    v->sample_div = (sample_div == 1u || sample_div == 2u || sample_div == 4u) ? sample_div : 2u;
    v->cfg_flags = cfg_flags;
    v->room_id = room_id;
    v->local_peer_id = peer_id;
    v->local_port = local_port;
    v->remote_port = remote_port;
    v->call_state = (remote_port != 0u || mode == UN_VOICE_MODE_LOOPBACK)
                        ? UN_VOICE_CALL_ACTIVE : UN_VOICE_CALL_LISTENING;
    v->tx_gain = 128u;
    v->rx_gain = 128u;
    for (uint8_t i = 0u; i < UN_VOICE_MAX_PEERS; ++i) v->peer_gain[i] = 128u;
    if (cfg_flags & UN_VOICE_CFG_ECHO_DUCK) v->ctrl_flags |= UN_VOICE_CTRL_ECHO_DUCK;
    uv_adpcm_reset(&v->ul_uart_dec);
    uv_adpcm_reset(&v->dl_uart_enc);
}

void un_voice_close(un_voice_ctx_t *v) {
    if (!v) return;
    v->active = 0u;
    v->call_state = UN_VOICE_CALL_IDLE;
    v->ul_pcm_count = 0u;
    v->tone_samples_left = 0u;
    v->clip_active = 0u;
    v->fx_roger_left = 0u;
    memset(v->peers, 0, sizeof(v->peers));
}

void un_voice_ctrl(un_voice_ctx_t *v, uint8_t tx_gain, uint8_t rx_gain,
                   uint8_t ctrl_flags, uint8_t mute_peer_mask) {
    if (!v) return;
    v->tx_gain = tx_gain;
    v->rx_gain = rx_gain;
    v->ctrl_flags = ctrl_flags;
    v->mute_peer_mask = mute_peer_mask;
}

void un_voice_set_fx(un_voice_ctx_t *v, uint8_t fx_mode) {
    if (!v) return;
    v->fx_mode = (fx_mode <= UN_VOICE_FX_TELEPHONE) ? fx_mode : UN_VOICE_FX_NONE;
    v->fx_hpf_x = 0;
    v->fx_hpf_y = 0;
    v->fx_lpf_y = 0;
    v->fx_roger_left = 0u;
}

void un_voice_set_peer_gains(un_voice_ctx_t *v, const uint8_t gains[UN_VOICE_MAX_PEERS]) {
    if (!v || !gains) return;
    for (uint8_t i = 0u; i < UN_VOICE_MAX_PEERS; ++i) v->peer_gain[i] = gains[i];
}

void un_voice_clip(un_voice_ctx_t *v, uint32_t flash_off, uint32_t byte_len,
                   uint8_t codec, uint8_t gain, uint8_t flags) {
    if (!v) return;
    if (byte_len == 0u || !v->plat.flash_read) {
        v->clip_active = 0u;
        return;
    }
    v->clip_base = flash_off;
    v->clip_len = byte_len;
    v->clip_pos = 0u;
    v->clip_codec = uv_valid_codec(codec);
    v->clip_gain = gain ? gain : 128u;
    v->clip_flags = flags;
    v->clip_buf_pos = 0u;
    v->clip_buf_len = 0u;
    v->clip_nib_hi = 0u;
    v->clip_cur_byte = 0u;
    uv_adpcm_reset(&v->clip_adpcm);
    v->clip_brr_s1 = 0;
    v->clip_brr_s2 = 0;
    v->clip_brr_pos = 16u;
    v->clip_active = 1u;
}

#if !defined(__XTENSA__) || defined(CONFIG_UN_VOICE_PHONE)
void un_voice_dtmf(un_voice_ctx_t *v, uint8_t tone_id, uint16_t duration_ms, uint8_t flags) {
    uint32_t f1 = 0u, f2 = 0u;
    uint32_t sr;
    if (!v) return;
    if (tone_id == UN_VOICE_TONE_STOP || duration_ms == 0u) {
        v->tone_samples_left = 0u;
        v->tone_id = 0u;
        return;
    }
    switch (tone_id) {
        case '1': f1 = 697u; f2 = 1209u; break;
        case '2': f1 = 697u; f2 = 1336u; break;
        case '3': f1 = 697u; f2 = 1477u; break;
        case 'A': f1 = 697u; f2 = 1633u; break;
        case '4': f1 = 770u; f2 = 1209u; break;
        case '5': f1 = 770u; f2 = 1336u; break;
        case '6': f1 = 770u; f2 = 1477u; break;
        case 'B': f1 = 770u; f2 = 1633u; break;
        case '7': f1 = 852u; f2 = 1209u; break;
        case '8': f1 = 852u; f2 = 1336u; break;
        case '9': f1 = 852u; f2 = 1477u; break;
        case 'C': f1 = 852u; f2 = 1633u; break;
        case '*': f1 = 941u; f2 = 1209u; break;
        case '0': f1 = 941u; f2 = 1336u; break;
        case '#': f1 = 941u; f2 = 1477u; break;
        case 'D': f1 = 941u; f2 = 1633u; break;
        case UN_VOICE_TONE_DIAL:     f1 = 350u; f2 = 440u; break;
        case UN_VOICE_TONE_RINGBACK: f1 = 440u; f2 = 480u; break;
        case UN_VOICE_TONE_BUSY:     f1 = 480u; f2 = 620u; break;
        case UN_VOICE_TONE_RING:     f1 = 660u; f2 = 880u; break;
        default: return;
    }
    sr = uv_sample_rate(v->sample_div);
    v->tone_id = tone_id;
    v->tone_flags = flags ? flags : UN_VOICE_DTMF_LOCAL;
    v->tone_phase1 = 0u;
    v->tone_phase2 = 0u;
    v->tone_step1 = (uint32_t)(((uint64_t)f1 << 32) / sr);
    v->tone_step2 = (uint32_t)(((uint64_t)f2 << 32) / sr);
    {
        uint32_t total = (uint32_t)(((uint64_t)sr * duration_ms) / 1000u);
        v->tone_samples_left = (total > 65535u) ? 65535u : (uint16_t)total;
    }
}
#endif

void un_voice_rx_udp(un_voice_ctx_t *v, const uint8_t *pkt, uint16_t len, uint32_t now_ms) {
    uint32_t room;
    uint8_t peer_id, meta, codec, plen;
    uint16_t seq;
    un_voice_peer_t *p = NULL;
    un_voice_adpcm_t dec;

    if (!v || !v->active || !pkt || len < UN_VOICE_UDP_HDR_SIZE) return;
    if (pkt[0u] != UN_VOICE_UDP_MAGIC0 || pkt[1u] != UN_VOICE_UDP_MAGIC1) return;

    room = uv_rd32(pkt + 2u);
    if (v->room_id != 0u && room != v->room_id) return;

    peer_id = pkt[6u];
    meta = pkt[7u];
    codec = meta & 0x07u;
    seq = uv_rd16(pkt + 8u);
    plen = pkt[13u];
    if ((uint16_t)UN_VOICE_UDP_HDR_SIZE + (uint16_t)plen > len) return;

    /* Find existing peer slot or allocate oldest/free slot */
    for (uint8_t i = 0u; i < UN_VOICE_MAX_PEERS; ++i) {
        if (v->peers[i].used && v->peers[i].peer_id == peer_id) {
            p = &v->peers[i];
            break;
        }
    }
    if (!p) {
        uint8_t pick = 0u;
        uint32_t oldest = 0xFFFFFFFFu;
        for (uint8_t i = 0u; i < UN_VOICE_MAX_PEERS; ++i) {
            if (!v->peers[i].used) { pick = i; break; }
            if (v->peers[i].last_rx_ms < oldest) { oldest = v->peers[i].last_rx_ms; pick = i; }
        }
        p = &v->peers[pick];
        memset(p, 0, sizeof(*p));
        p->used = 1u;
        p->peer_id = peer_id;
    }

    /* Deduplicate simultaneous direct+relay or reordered stale voice packets. */
    if (p->speaking && (int16_t)(seq - p->last_seq) <= 0 &&
        (uint32_t)(now_ms - p->last_rx_ms) < 500u) {
        return;
    }

    p->last_seq = seq;
    p->last_rx_ms = now_ms;
    p->speaking = 1u;
    p->plc_streak = 0u;
    if (v->call_state == UN_VOICE_CALL_LISTENING) v->call_state = UN_VOICE_CALL_ACTIVE;

    /* Decode self-contained packet into peer's PCM jitter ring */
    const uint8_t *pay = pkt + UN_VOICE_UDP_HDR_SIZE;
    if (codec == UN_VOICE_CODEC_ADPCM4) {
        dec.pred = (int16_t)uv_rd16(pkt + 10u);
        dec.step_index = pkt[12u] <= 88u ? pkt[12u] : 88u;
        for (uint8_t i = 0u; i < plen; ++i) {
            int16_t s0 = uv_adpcm_dec(&dec, (uint8_t)(pay[i] & 0x0Fu));
            int16_t s1 = uv_adpcm_dec(&dec, (uint8_t)(pay[i] >> 4));
            uv_peer_push(p, s0);
            uv_peer_push(p, s1);
        }
    } else if (uv_is_brr_codec(codec)) {
        uint8_t is_brr3 = (codec == UN_VOICE_CODEC_BRR3) ? 1u : 0u;
        uint8_t blk_b = uv_brr_block_bytes(codec);
        int8_t s1 = (int8_t)pkt[10u];
        int8_t s2 = (int8_t)pkt[11u];
        int8_t out8[16];
        for (uint8_t off = 0u; (uint16_t)off + (uint16_t)blk_b <= (uint16_t)plen; off = (uint8_t)(off + blk_b)) {
            uv_brrx_dec8(pay + off, &s1, &s2, out8, is_brr3);
            for (uint8_t k = 0u; k < 16u; ++k) {
                uv_peer_push(p, (int16_t)((uint16_t)(uint8_t)out8[k] << 8));
            }
        }
    } else if (codec == UN_VOICE_CODEC_ULAW8) {
        for (uint8_t i = 0u; i < plen; ++i) {
            uv_peer_push(p, uv_ulaw_dec(pay[i]));
        }
    } else {
        uint8_t xm = (codec == UN_VOICE_CODEC_PCM8_U8) ? 0x80u : 0u;
        for (uint8_t i = 0u; i < plen; ++i) {
            uv_peer_push(p, (int16_t)((uint16_t)(uint8_t)(pay[i] ^ xm) << 8));
        }
    }
}

uint8_t un_voice_tick(un_voice_ctx_t *v, uint8_t tx_flags, uint8_t rx_want,
                      const uint8_t *tx_data, uint8_t tx_len,
                      uint8_t *out_status, uint8_t *out_talkers,
                      uint8_t *out_rx, uint8_t out_rx_cap, uint32_t now_ms) {
    uint8_t status = 0u;
    uint8_t talkers = 0u;
    uint8_t rx_bytes = 0u;
    uint16_t want_samples;
    int16_t mix[288];
    uint8_t any_dl = 0u;
    uint8_t any_underrun = 0u;
    uint32_t peak = 0u;
    uint16_t bundle_thresh;

    if (out_status) *out_status = 0u;
    if (out_talkers) *out_talkers = 0u;
    if (!v || !v->active) return 0u;

    status |= UN_VOICE_ST_NET_OK;
    if (tx_flags & UN_VOICE_RX_RESET_REQ) {
        uv_adpcm_reset(&v->dl_uart_enc);
        v->dl_brr_s1 = 0;
        v->dl_brr_s2 = 0;
        v->dl_brr_frac = 0u;
        v->dl_was_active = 0u;
    }

    /* 1. Determine requested downlink sample count from rx_want */
    if (rx_want == UN_VOICE_RX_AUTO) {
        uint16_t fs = uv_frame_samples(v->sample_div);
        if (v->dl_codec == UN_VOICE_CODEC_ADPCM4) {
            rx_want = (uint8_t)((fs + 1u) >> 1);
        } else if (uv_is_brr_codec(v->dl_codec)) {
            uint16_t tot = (uint16_t)(fs + (uint16_t)v->dl_brr_frac);
            uint8_t nblk = (uint8_t)(tot >> 4);
            v->dl_brr_frac = (uint8_t)(tot & 15u);
            rx_want = (uint8_t)(nblk * uv_brr_block_bytes(v->dl_codec));
        } else {
            rx_want = (uint8_t)((fs > UN_VOICE_MAX_UART_DATA) ? UN_VOICE_MAX_UART_DATA : fs);
        }
    }
    if (v->cfg_flags & UN_VOICE_CFG_DIRECT_PCM) {
        /* Downlink is paced directly onto UART0 by un_voice_pull_sample() */
        rx_want = 0u;
    }
    if (rx_want > UN_VOICE_MAX_UART_DATA) rx_want = UN_VOICE_MAX_UART_DATA;
    if (rx_want > out_rx_cap) rx_want = out_rx_cap;
    if (v->dl_codec == UN_VOICE_CODEC_ADPCM4) {
        want_samples = (uint16_t)((uint16_t)rx_want * 2u);
    } else if (uv_is_brr_codec(v->dl_codec)) {
        uint8_t blk_b = uv_brr_block_bytes(v->dl_codec);
        uint16_t nblk = 0u;
        for (uint8_t rem = rx_want; rem >= blk_b; rem = (uint8_t)(rem - blk_b)) nblk++;
        want_samples = (uint16_t)(nblk << 4);
    } else {
        want_samples = (uint16_t)rx_want;
    }
    if (want_samples > 288u) want_samples = 288u;

    /* 2. Mix active peers (with optional per-peer proximity gain) + FX + clips + tones */
    memset(mix, 0, want_samples * sizeof(int16_t));
    if (!(v->ctrl_flags & UN_VOICE_CTRL_MUTE_RX) && want_samples > 0u) {
        uint8_t any_peer_now = 0u;
        for (uint8_t pi = 0u; pi < UN_VOICE_MAX_PEERS; ++pi) {
            un_voice_peer_t *p = &v->peers[pi];
            if (!p->used) continue;
            uint8_t pg = (p->peer_id < UN_VOICE_MAX_PEERS) ? v->peer_gain[p->peer_id] : 128u;
            if (((p->peer_id < 8u) && (v->mute_peer_mask & (uint8_t)(1u << p->peer_id))) || pg == 0u) {
                /* Drain muted peer without mixing */
                uint16_t u = uv_peer_used(p);
                uint16_t drop = (u < want_samples) ? u : want_samples;
                p->rd = (uint16_t)((p->rd + drop) & (UN_VOICE_JITTER_CAP - 1u));
                continue;
            }
            uint16_t avail = uv_peer_used(p);
            uint16_t preroll = uv_preroll_samples(v->sample_div);
            if (!p->primed) {
                if (avail >= preroll) {
                    p->primed = 1u;
                } else {
                    continue;
                }
            }
            if (avail == 0u) {
                if (p->speaking && (now_ms - p->last_rx_ms) < 120u && p->plc_streak < 4u) {
                    /* Pitch-period waveform-extrapolated PLC using recent decoded samples
                     * already retained behind p->rd in p->pcm[] (zero extra RAM). */
                    const uint16_t mask = (uint16_t)(UN_VOICE_JITTER_CAP - 1u);
#ifdef UN_VOICE_XTENSA_ASM
                    uint16_t best_lag = un_asm_uv_plc_lag(p->pcm, p->rd, mask);
#else
                    uint16_t best_lag = 32u;
                    uint32_t best_sad = 0xFFFFFFFFu;
                    for (uint16_t lag = 12u; lag <= 64u; lag += 2u) {
                        uint32_t sad = 0u;
                        for (uint16_t k = 0u; k < 24u; ++k) {
                            int32_t a = p->pcm[(uint16_t)((p->rd - 1u - k) & mask)];
                            int32_t b = p->pcm[(uint16_t)((p->rd - 1u - k - lag) & mask)];
                            int32_t d = a - b;
                            sad += (uint32_t)(d < 0 ? -d : d);
                        }
                        if (sad < best_sad) { best_sad = sad; best_lag = lag; }
                    }
#endif
                    static const uint8_t UV_ALIGN4 plc_g0[4] = { 224u, 176u, 112u, 48u };
                    static const uint8_t UV_ALIGN4 plc_g1[4] = { 176u, 112u,  48u,  0u };
                    int32_t g0 = (int32_t)uv_ro_u8(plc_g0, p->plc_streak);
                    int32_t g1 = (int32_t)uv_ro_u8(plc_g1, p->plc_streak);
                    uint16_t base = (uint16_t)((p->rd - best_lag) & mask);
                    int16_t s = p->last_sample;
                    uint16_t lag_i = 0u;
                    for (uint16_t i = 0u; i < want_samples; ++i) {
                        int32_t raw = p->pcm[(uint16_t)((base + lag_i) & mask)];
                        if (++lag_i >= best_lag) lag_i = 0u;
                        int32_t g = g0 + (((g1 - g0) * (int32_t)i) / (int32_t)(want_samples ? want_samples : 1u));
                        s = (int16_t)((raw * g) >> 8);
                        int32_t sp = (pg == 128u) ? (int32_t)s : (((int32_t)s * (int32_t)pg) >> 7);
                        mix[i] = uv_sat_add16(mix[i], sp);
                    }
                    p->last_sample = s;
                    p->plc_streak++;
                    any_underrun = 1u;
                    any_dl = 1u;
                    any_peer_now = 1u;
                } else {
                    p->speaking = 0u;
                    p->primed = 0u;
                }
                continue;
            }

            /* Clock-slip guard: if jitter ring gets > 75% full, drop 1 extra sample */
            uint16_t slip_drop = (avail > (UN_VOICE_JITTER_CAP * 3u / 4u)) ? 1u : 0u;
            any_dl = 1u;
            any_peer_now = 1u;
            p->speaking = 1u;
            if (p->peer_id < 7u) talkers |= (uint8_t)(1u << p->peer_id);
            else talkers |= 1u;

#ifdef UN_VOICE_XTENSA_ASM
            if (un_asm_uv_mix_peer(&p->last_sample, mix, want_samples,
                                   (uint32_t)pg | ((uint32_t)(UN_VOICE_JITTER_CAP - 1u) << 8))) {
                any_underrun = 1u;
            }
#else
            for (uint16_t i = 0u; i < want_samples; ++i) {
                int16_t s;
                if (p->rd != p->wr) {
                    s = p->pcm[p->rd];
                    p->rd = (uint16_t)((p->rd + 1u) & (UN_VOICE_JITTER_CAP - 1u));
                    p->last_sample = s;
                } else {
                    s = (int16_t)((p->last_sample * 7) >> 3);
                    p->last_sample = s;
                    any_underrun = 1u;
                }
                int32_t sp = (pg == 128u) ? (int32_t)s : (((int32_t)s * (int32_t)pg) >> 7);
                int32_t acc = (int32_t)mix[i] + sp;
                if (acc > 32767) acc = 32767;
                else if (acc < -32768) acc = -32768;
                mix[i] = (int16_t)acc;
            }
#endif
            if (slip_drop && p->rd != p->wr) {
                p->rd = (uint16_t)((p->rd + 1u) & (UN_VOICE_JITTER_CAP - 1u));
            }
        }

        /* Apply optional voice FX to peer speech + trigger walkie-talkie roger beep on talkspurt end */
        if (any_peer_now && v->fx_mode != UN_VOICE_FX_NONE) {
            for (uint16_t i = 0u; i < want_samples; ++i) {
                mix[i] = uv_apply_fx(v, mix[i]);
            }
        }
        if (v->fx_mode == UN_VOICE_FX_RADIO) {
            if (v->fx_peer_was_active && !any_peer_now) {
                uint32_t sr = uv_sample_rate(v->sample_div);
                v->fx_roger_left = (uint16_t)((sr * 70u) / 1000u); /* 70 ms 1200 Hz roger beep */
                v->fx_roger_phase = 0u;
            }
            v->fx_peer_was_active = any_peer_now;
            if (v->fx_roger_left > 0u) {
                any_dl = 1u;
                for (uint16_t i = 0u; i < want_samples; ++i) {
                    mix[i] = uv_sat_add16(mix[i], uv_next_roger_sample(v));
                }
            }
        } else {
            v->fx_peer_was_active = any_peer_now;
        }

        /* Mix streaming ESP-flash voice/announcer clip if active (0 B ATmega644 Flash!) */
        if (v->clip_active) {
            for (uint16_t i = 0u; i < want_samples; ++i) {
                uint8_t got = 0u;
                int16_t cs = uv_next_clip_sample(v, &got);
                if (!got) break;
                any_dl = 1u;
                mix[i] = uv_sat_add16(mix[i], cs);
            }
        }

#if !defined(__XTENSA__) || defined(CONFIG_UN_VOICE_PHONE)
        /* Mix local DTMF / dial / ringback tones if active */
        if (v->tone_samples_left > 0u && (v->tone_flags & UN_VOICE_DTMF_LOCAL)) {
            any_dl = 1u;
            for (uint16_t i = 0u; i < want_samples; ++i) {
                mix[i] = uv_sat_add16(mix[i], uv_next_tone_sample(v));
            }
        }
#endif
    }

    /* 3. Scale RX gain, compute 3-bit VU peak, and encode UART downlink */
    if (any_dl && want_samples > 0u && out_rx) {
        status |= UN_VOICE_ST_RX_ACTIVE;
        if (any_underrun) status |= UN_VOICE_ST_UNDERRUN;
        if (!v->dl_was_active) {
            uv_adpcm_reset(&v->dl_uart_enc);
            v->dl_brr_s1 = 0;
            v->dl_brr_s2 = 0;
            v->dl_was_active = 1u;
            status |= UN_VOICE_ST_RX_RESET;
        }
        peak = uv_gain_peak(mix, want_samples, v->rx_gain);
        if (v->dl_codec == UN_VOICE_CODEC_ADPCM4) {
            for (uint16_t i = 0u; i + 1u < want_samples; i += 2u) {
                uint8_t n0 = uv_adpcm_enc(&v->dl_uart_enc, mix[i]);
                uint8_t n1 = uv_adpcm_enc(&v->dl_uart_enc, mix[i + 1u]);
                out_rx[rx_bytes++] = (uint8_t)((n0 & 0x0Fu) | ((n1 & 0x0Fu) << 4));
            }
        } else if (uv_is_brr_codec(v->dl_codec)) {
            uint8_t blk_b = uv_brr_block_bytes(v->dl_codec);
            for (uint16_t i = 0u; i + 16u <= want_samples; i += 16u) {
                un_voice_brrx_enc_block(mix + i, &v->dl_brr_s1, &v->dl_brr_s2,
                                        out_rx + rx_bytes, v->dl_codec);
                rx_bytes = (uint8_t)(rx_bytes + blk_b);
            }
        } else if (v->dl_codec == UN_VOICE_CODEC_ULAW8) {
            for (uint16_t i = 0u; i < want_samples; ++i) {
                out_rx[rx_bytes++] = uv_ulaw_enc(mix[i]);
            }
        } else {
            uint8_t xm = (v->dl_codec == UN_VOICE_CODEC_PCM8_U8) ? 0x80u : 0u;
#ifdef UN_VOICE_XTENSA_ASM
            un_asm_uv_pack_pcm8(mix, out_rx, want_samples, xm);
            rx_bytes = (uint8_t)want_samples;
#else
            for (uint16_t i = 0u; i < want_samples; ++i) {
                out_rx[rx_bytes++] = (uint8_t)(((uint16_t)mix[i] >> 8) ^ xm);
            }
#endif
        }
        uint8_t vu3 = (uint8_t)((peak * 7u) / 32767u);
        if (vu3 > 7u) vu3 = 7u;
        status |= (uint8_t)(vu3 << UN_VOICE_ST_PEAK_SHIFT);
        if (peak >= 1024u) {
            v->dl_duck_hang = 15u; /* ~250 ms smooth game-BGM ducking hold */
        }
    } else {
        v->dl_was_active = 0u;
    }
    if (v->dl_duck_hang > 0u) {
        status |= UN_VOICE_ST_DUCK_GAME;
        if (!any_dl || peak < 1024u) v->dl_duck_hang--;
    }

    /* 4. Decode uplink UART audio -> optional TX VAD + echo ducking -> UDP 2-frame bundle */
    if (tx_len > 0u && tx_data && !(v->ctrl_flags & UN_VOICE_CTRL_MUTE_TX)) {
        uint8_t off = 0u;
        uint8_t eff_gain = v->tx_gain;
        int16_t dec_tmp[288];
        uint16_t dec_n = 0u;
        uint32_t ul_peak = 0u;

        if ((v->ctrl_flags & UN_VOICE_CTRL_ECHO_DUCK) && (any_dl || v->dl_duck_hang > 0u)) {
            eff_gain >>= 2; /* -12 dB speakerphone echo ducking */
        }
        if (tx_flags & UN_VOICE_TX_RESET) {
            uv_adpcm_reset(&v->ul_uart_dec);
            v->ul_brr_s1 = 0;
            v->ul_brr_s2 = 0;
            v->ul_brr_frag_len = 0u;
            v->ul_talkspurt = 1u;
        }
        if ((tx_flags & UN_VOICE_TX_HAS_STATE) && tx_len >= 3u) {
            if (uv_is_brr_codec(v->ul_codec)) {
                v->ul_brr_s1 = (int8_t)tx_data[0u];
                v->ul_brr_s2 = (int8_t)tx_data[1u];
                v->ul_brr_frag_len = 0u;
            } else {
                v->ul_uart_dec.pred = (int16_t)uv_rd16(tx_data);
                v->ul_uart_dec.step_index = tx_data[2u] <= 88u ? tx_data[2u] : 88u;
            }
            off = 3u;
        }
        if (uv_is_brr_codec(v->ul_codec)) {
            uint8_t blk_b = uv_brr_block_bytes(v->ul_codec);
            uint8_t is_brr3 = (v->ul_codec == UN_VOICE_CODEC_BRR3) ? 1u : 0u;
            for (uint8_t i = off; i < tx_len; ++i) {
                v->ul_brr_frag[v->ul_brr_frag_len++] = tx_data[i];
                if (v->ul_brr_frag_len >= blk_b) {
                    int8_t blk8[16];
                    uv_brrx_dec8(v->ul_brr_frag, &v->ul_brr_s1, &v->ul_brr_s2,
                                 blk8, is_brr3);
                    v->ul_brr_frag_len = 0u;
                    for (uint8_t k = 0u; k < 16u && dec_n < 288u; ++k) {
                        dec_tmp[dec_n++] = (int16_t)((uint16_t)(uint8_t)blk8[k] << 8);
                    }
                }
            }
        } else {
            for (uint8_t i = off; i < tx_len; ++i) {
                if (v->ul_codec == UN_VOICE_CODEC_ADPCM4) {
                    int16_t s0 = uv_adpcm_dec(&v->ul_uart_dec, (uint8_t)(tx_data[i] & 0x0Fu));
                    int16_t s1 = uv_adpcm_dec(&v->ul_uart_dec, (uint8_t)(tx_data[i] >> 4));
                    if (dec_n < 288u) dec_tmp[dec_n++] = s0;
                    if (dec_n < 288u) dec_tmp[dec_n++] = s1;
                } else {
                    int16_t s;
                    if (v->ul_codec == UN_VOICE_CODEC_ULAW8) s = uv_ulaw_dec(tx_data[i]);
                    else if (v->ul_codec == UN_VOICE_CODEC_PCM8_U8) s = (int16_t)((uint16_t)(uint8_t)(tx_data[i] ^ 0x80u) << 8);
                    else s = (int16_t)((uint16_t)tx_data[i] << 8);
                    if (dec_n < 288u) dec_tmp[dec_n++] = s;
                }
            }
        }
        ul_peak = uv_gain_peak(dec_tmp, dec_n, eff_gain);
        {
            uint8_t gate_open = 1u;
            if (v->cfg_flags & UN_VOICE_CFG_TX_VAD) {
                if (ul_peak >= 260u || (tx_flags & UN_VOICE_TX_PTT)) {
                    v->ul_vad_hang = 12u; /* ~200 ms hang */
                } else if (v->ul_vad_hang > 0u) {
                    v->ul_vad_hang--;
                }
                gate_open = (v->ul_vad_hang > 0u) ? 1u : 0u;
            }
            if (gate_open) {
                talkers |= UN_VOICE_TALKER_LOCAL;
                bundle_thresh = (uint16_t)(uv_frame_samples(v->sample_div) * 2u);
                if (bundle_thresh > UN_VOICE_TX_BUNDLE_MAX) bundle_thresh = UN_VOICE_TX_BUNDLE_MAX;
                for (uint16_t k = 0u; k < dec_n; ++k) {
                    if (v->ul_pcm_count < UN_VOICE_TX_BUNDLE_MAX) v->ul_pcm[v->ul_pcm_count++] = dec_tmp[k];
                    if (v->ul_pcm_count >= bundle_thresh) {
                        uv_send_ul_bundle(v, now_ms, 0u);
                    }
                }
            } else if (v->ul_pcm_count > 0u) {
                uv_send_ul_bundle(v, now_ms, 1u);
            }
        }
    } else if (v->ul_pcm_count > 0u) {
        /* Flush tail of talkspurt immediately when speaker stops */
        uv_send_ul_bundle(v, now_ms, 1u);
    }

#if !defined(__XTENSA__) || defined(CONFIG_UN_VOICE_PHONE)
    /* Optional network DTMF TX when no mic audio is running */
    if (v->tone_samples_left > 0u && (v->tone_flags & UN_VOICE_DTMF_TX_NET) && !(v->tone_flags & UN_VOICE_DTMF_LOCAL)) {
        uint16_t n = uv_frame_samples(v->sample_div);
        for (uint16_t i = 0u; i < n && v->ul_pcm_count < UN_VOICE_TX_BUNDLE_MAX; ++i) {
            v->ul_pcm[v->ul_pcm_count++] = uv_next_tone_sample(v);
        }
        uv_send_ul_bundle(v, now_ms, 1u);
    }
#endif

    if (out_status) *out_status = status;
    if (out_talkers) *out_talkers = talkers;
    return rx_bytes;
}

int un_voice_pull_sample(un_voice_ctx_t *v, uint8_t *out_byte, uint32_t now_ms) {
    int32_t acc = 0;
    uint8_t any = 0u;
    if (!v || !v->active || !out_byte) return 0;

    if (!(v->ctrl_flags & UN_VOICE_CTRL_MUTE_RX)) {
        uint16_t preroll = uv_preroll_samples(v->sample_div);
        uint8_t any_peer = 0u;
        for (uint8_t pi = 0u; pi < UN_VOICE_MAX_PEERS; ++pi) {
            un_voice_peer_t *p = &v->peers[pi];
            if (!p->used) continue;
            uint8_t pg = (p->peer_id < UN_VOICE_MAX_PEERS) ? v->peer_gain[p->peer_id] : 128u;
            if (((p->peer_id < 8u) && (v->mute_peer_mask & (uint8_t)(1u << p->peer_id))) || pg == 0u) {
                if (p->rd != p->wr) p->rd = (uint16_t)((p->rd + 1u) & (UN_VOICE_JITTER_CAP - 1u));
                continue;
            }
            uint16_t avail = uv_peer_used(p);
            if (!p->primed) {
                if (avail >= preroll) p->primed = 1u;
                else continue;
            }
            if (p->rd != p->wr) {
                int16_t s = p->pcm[p->rd];
                p->rd = (uint16_t)((p->rd + 1u) & (UN_VOICE_JITTER_CAP - 1u));
                p->last_sample = s;
                p->speaking = 1u;
                acc += (pg == 128u) ? (int32_t)s : (((int32_t)s * (int32_t)pg) >> 7);
                any = 1u;
                any_peer = 1u;
                if (avail > (UN_VOICE_JITTER_CAP * 3u / 4u) && p->rd != p->wr) {
                    p->rd = (uint16_t)((p->rd + 1u) & (UN_VOICE_JITTER_CAP - 1u));
                }
            } else if (p->speaking && (now_ms - p->last_rx_ms) < 80u) {
                p->last_sample = (int16_t)((p->last_sample * 15) >> 4);
                acc += (pg == 128u) ? (int32_t)p->last_sample : (((int32_t)p->last_sample * (int32_t)pg) >> 7);
                any = 1u;
                any_peer = 1u;
            } else {
                p->speaking = 0u;
                p->primed = 0u;
            }
        }
        if (any_peer && v->fx_mode != UN_VOICE_FX_NONE) {
            if (acc > 32767) acc = 32767;
            else if (acc < -32768) acc = -32768;
            acc = (int32_t)uv_apply_fx(v, (int16_t)acc);
        }
        if (v->clip_active) {
            uint8_t got = 0u;
            int16_t cs = uv_next_clip_sample(v, &got);
            if (got) { acc += (int32_t)cs; any = 1u; }
        }
#if !defined(__XTENSA__) || defined(CONFIG_UN_VOICE_PHONE)
        if (v->tone_samples_left > 0u && (v->tone_flags & UN_VOICE_DTMF_LOCAL)) {
            acc += (int32_t)uv_next_tone_sample(v);
            any = 1u;
        }
#endif
    }

    if (!any) {
        if (v->direct_was_active) {
            v->direct_was_active = 0u;
            *out_byte = (v->dl_codec == UN_VOICE_CODEC_PCM8_U8) ? 0x80u : 0x00u;
            return 1; /* Emit 1 clean silence byte at end of talkspurt */
        }
        return 0;
    }

    v->direct_was_active = 1u;
    acc = (acc * (int32_t)v->rx_gain) >> 7;
    if (acc > 32767) acc = 32767;
    else if (acc < -32768) acc = -32768;
    if (v->dl_codec == UN_VOICE_CODEC_PCM8_U8) {
        *out_byte = (uint8_t)(((uint16_t)(int16_t)acc >> 8) ^ 0x80u);
    } else if (v->dl_codec == UN_VOICE_CODEC_ULAW8) {
        *out_byte = uv_ulaw_enc((int16_t)acc);
    } else {
        *out_byte = (uint8_t)((uint16_t)(int16_t)acc >> 8);
    }
    return 1;
}

uint8_t un_voice_active_peer_count(const un_voice_ctx_t *v, uint32_t now_ms) {
    uint8_t n = 0u;
    if (!v || !v->active) return 0u;
    for (uint8_t i = 0u; i < UN_VOICE_MAX_PEERS; ++i) {
        if (v->peers[i].used && (now_ms - v->peers[i].last_rx_ms) < 5000u) n++;
    }
    return n;
}
