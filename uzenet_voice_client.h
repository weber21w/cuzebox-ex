/*
 *  Ultra-Lightweight AVR Client Header for UzeNet Voice Coprocessor
 *
 *  Designed for RAM/Flash-constrained Uzebox games (e.g. Mode 3 + SOUND_MIXER=1
 *  inline mixer games like MegaBomber or BoneShakers):
 *    - ZERO ADPCM decoder code or lookup tables on the ATmega644!
 *      Uses asymmetric UART codecs: ATtiny85 UzeMic -> ADPCM4 (33 B/frame @ 3.9 kHz)
 *      on uplink, ESP8266 -> signed PCM8 (66 B/frame) on downlink.
 *    - ZERO 160-byte rx_buf / 256-byte audio_ring!
 *      Streaming 0xA6 parser pushes downlink PCM bytes straight into a tiny
 *      power-of-2 ring (default 64 B -> ~76 B total RAM), OR 1-byte RAM in
 *      UN_VOICE_CFG_DIRECT_PCM paced streaming mode.
 *    - Coexists cleanly on UART0 with PA7 UzeNet (0x7E) multiplayer frames:
 *      uvc_rx_byte() returns 1 when a byte belonged to a 0xA6 voice frame and
 *      0 for all other bytes (e.g. 0x7E UzeNet gameplay frames).
 */

#ifndef UZENET_VOICE_CLIENT_H
#define UZENET_VOICE_CLIENT_H

#include <stdint.h>
#include <string.h>
#include "uzemic_protocol.h"
#include "uzenet_coproc.h"
#include "un_voice_core.h"

/* Power-of-2 downlink PCM ring size (64 B = 16 ms @ 3.9 kHz, 128 B = 32 ms @ 3.9 kHz) */
#ifndef UVC_RING_SIZE
#define UVC_RING_SIZE 64U
#endif
#define UVC_RING_MASK (UVC_RING_SIZE - 1U)

typedef struct {
    /* Streaming 0xA6 VOICE_TICK parser (5 bytes) */
    uint8_t  rx_st;       /* 0=idle, 1=op, 2=len, 3=status, 4=talkers, 5=pcm, 6=skip */
    uint8_t  rx_rem;      /* Remaining bytes in current 0xA6 frame */
    uint8_t  status;      /* Latest UN_VOICE_ST_* (bit 3 = UN_VOICE_ST_DUCK_GAME) */
    uint8_t  talkers;     /* Latest remote talker seat bitmask (bits 0..3) */
    int8_t   cur;         /* Current signed PCM8 sample for HSYNC inline mixer */

    /* Compact circular PCM8 playback ring (UVC_RING_SIZE + 2 bytes) */
    volatile uint8_t wr;
    volatile uint8_t rd;
    int8_t   ring[UVC_RING_SIZE];
} uvc_state_t;

static inline void uvc_init(uvc_state_t *v)
{
    memset(v, 0, sizeof(*v));
}

/* Current ring occupancy (0..UVC_RING_SIZE-1) */
static inline uint8_t uvc_ring_used(const uvc_state_t *v)
{
    return (uint8_t)((v->wr - v->rd) & UVC_RING_MASK);
}

/* Free bytes available for next VOICE_TICK.rx_want (clamped to 1..UVC_RING_MASK) */
static inline uint8_t uvc_rx_want(const uvc_state_t *v, uint8_t max_frame_bytes)
{
    uint8_t free_b = (uint8_t)(UVC_RING_MASK - uvc_ring_used(v));
    return (free_b > max_frame_bytes) ? max_frame_bytes : free_b;
}

/* Feed one UART0 RX byte in framed (0xA6) mode.
 * Returns 1 if consumed by a 0xA6 VOICE_TICK frame, 0 if not (pass to 0x7E UzeNet parser). */
static inline uint8_t uvc_rx_byte(uvc_state_t *v, uint8_t b)
{
    switch (v->rx_st) {
        case 0U:
            if (b == COPROC_SYNC_SHORT) {
                v->rx_st = 1U;
                return 1U;
            }
            return 0U;
        case 1U:
            v->rx_st = (b == COPROC_RSP_VOICE_TICK) ? 2U : 7U;
            return 1U;
        case 2U:
            v->rx_rem = b;
            v->rx_st = (b >= 2U) ? 3U : (b ? 6U : 0U);
            return 1U;
        case 3U:
            v->status = b;
            v->rx_rem--;
            v->rx_st = 4U;
            return 1U;
        case 4U:
            v->talkers = b;
            v->rx_rem--;
            v->rx_st = (v->rx_rem > 0U) ? 5U : 0U;
            return 1U;
        case 5U: {
            uint8_t nwr = (uint8_t)((v->wr + 1U) & UVC_RING_MASK);
            if (nwr != v->rd) {
                v->ring[v->wr] = (int8_t)b;
                v->wr = nwr;
            }
            if (--v->rx_rem == 0U) v->rx_st = 0U;
            return 1U;
        }
        case 7U: /* Non-voice 0xA6 short frame: read length then skip */
            v->rx_rem = b;
            v->rx_st = (b > 0U) ? 6U : 0U;
            return 1U;
        case 6U:
            if (--v->rx_rem == 0U) v->rx_st = 0U;
            return 1U;
        default:
            v->rx_st = 0U;
            return 0U;
    }
}

/* Step downlink playback once per sample interval (every 4th scanline @ 3.9 kHz, or 2nd @ 7.8 kHz).
 * Returns signed 8-bit voice sample (-128..+127) ready to add into inline or vsync mixer. */
static inline int8_t uvc_step_sample(uvc_state_t *v)
{
    if (v->rd != v->wr) {
        v->cur = v->ring[v->rd];
        v->rd = (uint8_t)((v->rd + 1U) & UVC_RING_MASK);
    } else if (v->cur > 0) {
        v->cur--;
    } else if (v->cur < 0) {
        v->cur++;
    }
    return v->cur;
}

/* Ultra-low-RAM UN_VOICE_CFG_DIRECT_PCM helper: call from HSYNC when (UCSR0A & (1<<RXC0)) */
static inline void uvc_direct_rx_byte(uvc_state_t *v, uint8_t b)
{
    v->cur = (int8_t)b;
}

/* Saturating signed 8-bit mixer with automatic -6 dB game BGM/SFX ducking while talking */
static inline int8_t uvc_mix_s8(int8_t game_s8, int8_t voice_s8, uint8_t duck_game)
{
    int16_t g = duck_game ? (int16_t)(game_s8 >> 1) : (int16_t)game_s8;
    int16_t sum = g + (int16_t)voice_s8;
    if (sum > 127) return 127;
    if (sum < -128) return -128;
    return (int8_t)sum;
}

/* Fill a minimal VOICE_OPEN command for zero-config UzeNet multiplayer voice chat:
 *   - 3,933 Hz (div=4): 33 B/frame ADPCM4 uplink, 66 B/frame signed PCM8 downlink
 *   - ESP-side TX VAD noise gate + multi-peer mixer + auto-session room binding */
static inline void uvc_fill_game_open(coproc_cmd_voice_open_t *out, uint8_t mode,
                                      uint32_t room_id, uint8_t peer_id,
                                      uint16_t local_port, uint16_t remote_port,
                                      uint8_t extra_cfg_flags)
{
    memset(out, 0, sizeof(*out));
    out->mode        = mode;
    out->uart_codec  = UN_VOICE_UART_CODEC(UN_VOICE_CODEC_ADPCM4, UN_VOICE_CODEC_PCM8);
    out->net_codec   = UN_VOICE_CODEC_ADPCM4;
    out->sample_div  = 4U; /* 3,933 Hz: 33 B UL / 66 B DL, zero AVR ADPCM decode */
    out->cfg_flags   = (uint8_t)(UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI |
                                 UN_VOICE_CFG_TX_VAD | extra_cfg_flags);
    out->peer_id     = peer_id;
    out->local_port  = local_port;
    out->remote_port = remote_port;
    out->room_id     = room_id;
    out->host_len    = 0U;
}

/* Optional zero-cost helpers (static inline: 0 B Flash/RAM if a game doesn't use them) */
static inline uint8_t uvc_local_talking(const uvc_state_t *v)
{
    return (uint8_t)((v->talkers & UN_VOICE_TALKER_LOCAL) != 0U);
}

static inline uint8_t uvc_duck_game(const uvc_state_t *v)
{
    return (uint8_t)((v->status & UN_VOICE_ST_DUCK_GAME) != 0U);
}

/* Fill optional extended VOICE_CTRL (9 B: includes fx_mode + per-peer proximity gains).
 * Games that don't need proximity gain can send just 4 B coproc_cmd_voice_ctrl_t (0 B RAM)! */
static inline void uvc_fill_ctrl_ext(coproc_cmd_voice_ctrl_ext_t *out,
                                     uint8_t tx_gain, uint8_t rx_gain,
                                     uint8_t ctrl_flags, uint8_t mute_peer_mask,
                                     uint8_t fx_mode,
                                     uint8_t g0, uint8_t g1, uint8_t g2, uint8_t g3)
{
    out->tx_gain = tx_gain;
    out->rx_gain = rx_gain;
    out->ctrl_flags = ctrl_flags;
    out->mute_peer_mask = mute_peer_mask;
    out->fx_mode = fx_mode;
    out->peer_gain[0] = g0;
    out->peer_gain[1] = g1;
    out->peer_gain[2] = g2;
    out->peer_gain[3] = g3;
}

/* Fill COPROC_CMD_VOICE_CLIP to mix an ESP-flash announcer/SFX clip into downlink audio */
static inline void uvc_fill_clip(coproc_cmd_voice_clip_t *out,
                                 uint32_t flash_off, uint32_t byte_len,
                                 uint8_t codec, uint8_t gain, uint8_t flags)
{
    out->flash_off = flash_off;
    out->byte_len  = byte_len;
    out->codec     = codec;
    out->gain      = gain;
    out->flags     = flags;
    out->reserved  = 0U;
}

/* Optional 7,867 Hz BRR2/BRR3 game voice setup helper (0 B Flash/RAM if unused):
 *   - Uplink   (UzeMic -> AVR -> ESP): IMA4 (66 B/fr, zero lookahead) or BRR2 (40 B/fr)
 *   - Network  (ESP <-> UDP/UV3):      BRR2 (19.7 kbps, 20 dB SNR) or BRR3 (27.5 kbps, 27 dB)
 *   - Downlink (ESP -> AVR):           PCM8 (0 AVR decode) or BRR2/BRR2_F01 (40 B/fr) or BRR3 (56 B/fr) */
static inline void uvc_fill_game_open_brr(coproc_cmd_voice_open_t *out, uint8_t mode,
                                          uint8_t ul_codec, uint8_t dl_codec,
                                          uint8_t net_codec, uint8_t sample_div,
                                          uint32_t room_id, uint8_t peer_id,
                                          uint16_t local_port, uint16_t remote_port,
                                          uint8_t extra_cfg_flags)
{
    memset(out, 0, sizeof(*out));
    out->mode        = mode;
    out->uart_codec  = UN_VOICE_UART_CODEC(ul_codec, dl_codec);
    out->net_codec   = net_codec;
    out->sample_div  = sample_div;
    out->cfg_flags   = (uint8_t)(UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI |
                                 UN_VOICE_CFG_TX_VAD | extra_cfg_flags);
    out->peer_id     = peer_id;
    out->local_port  = local_port;
    out->remote_port = remote_port;
    out->room_id     = room_id;
    out->host_len    = 0U;
}

/* Optional compact BRR2 / BRR2_F01 / BRR3 downlink decoder state for AVR clients
 * that choose compressed UART downlink instead of PCM8 (11 B RAM, 0 B if unused). */
typedef struct {
    uzemic_brr_state_t dec;
    uint8_t            blk[UZEMIC_BRR3_BLOCK_BYTES];
    uint8_t            pos;
    uint8_t            codec; /* UN_VOICE_CODEC_BRR2 / BRR3 / BRR2_F01 */
} uvc_brr_rx_t;

static inline void uvc_brr_rx_init(uvc_brr_rx_t *b, uint8_t codec)
{
    uzemic_brr_reset(&b->dec);
    b->pos   = 0U;
    b->codec = codec;
}

/* Feed one 0xA6 VOICE_TICK UART0 byte for BRR2/BRR2_F01/BRR3 downlink, decoding
 * each completed 5 B or 7 B block directly into v->ring[UVC_RING_SIZE].
 * Tip: use UVC_RING_SIZE >= 128 when decoding 7,867 Hz BRR blocks (16 sm/block). */
static inline uint8_t uvc_rx_byte_brr(uvc_state_t *v, uvc_brr_rx_t *b, uint8_t byte)
{
    switch (v->rx_st) {
        case 0U:
            if (byte == COPROC_SYNC_SHORT) { v->rx_st = 1U; return 1U; }
            return 0U;
        case 1U:
            v->rx_st = (byte == COPROC_RSP_VOICE_TICK) ? 2U : 7U;
            return 1U;
        case 2U:
            v->rx_rem = byte;
            v->rx_st = (byte >= 2U) ? 3U : (byte ? 6U : 0U);
            return 1U;
        case 3U:
            v->status = byte;
            if ((byte & UN_VOICE_ST_RX_RESET) != 0U) {
                uzemic_brr_reset(&b->dec);
                b->pos = 0U;
            }
            v->rx_rem--;
            v->rx_st = 4U;
            return 1U;
        case 4U:
            v->talkers = byte;
            v->rx_rem--;
            v->rx_st = (v->rx_rem > 0U) ? 5U : 0U;
            return 1U;
        case 5U: {
            uint8_t blk_b = (b->codec == UN_VOICE_CODEC_BRR3)
                                ? UZEMIC_BRR3_BLOCK_BYTES
                                : UZEMIC_BRR2_BLOCK_BYTES;
            b->blk[b->pos++] = byte;
            if (b->pos >= blk_b) {
                int8_t out16[UZEMIC_BRR_BLOCK_SAMPLES];
                uint8_t k;
                b->pos = 0U;
                if (b->codec == UN_VOICE_CODEC_BRR3) {
                    uzemic_brr3_decode_block(&b->dec, b->blk, out16);
                } else if (b->codec == UN_VOICE_CODEC_BRR2_F01) {
                    uzemic_brr2_decode_block_f01(&b->dec, b->blk, out16);
                } else {
                    uzemic_brr2_decode_block(&b->dec, b->blk, out16);
                }
                for (k = 0U; k < UZEMIC_BRR_BLOCK_SAMPLES; ++k) {
                    uint8_t nwr = (uint8_t)((v->wr + 1U) & UVC_RING_MASK);
                    if (nwr != v->rd) {
                        v->ring[v->wr] = out16[k];
                        v->wr = nwr;
                    }
                }
            }
            if (--v->rx_rem == 0U) v->rx_st = 0U;
            return 1U;
        }
        case 7U:
            v->rx_rem = byte;
            v->rx_st = (byte > 0U) ? 6U : 0U;
            return 1U;
        case 6U:
            if (--v->rx_rem == 0U) v->rx_st = 0U;
            return 1U;
        default:
            v->rx_st = 0U;
            return 0U;
    }
}

#endif /* UZENET_VOICE_CLIENT_H */
