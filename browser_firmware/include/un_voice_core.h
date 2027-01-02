/*
 *  Portable UzeNet Voice Coprocessor Core (ESP8266 / ESP32-C3 / CUzeboxEX)
 *
 *  Zero OS / zero socket / zero floating-point dependencies.
 *  Lazily allocated only while a voice session is active (0 B RAM idle).
 *
 *  Features:
 *    - Multi-peer mixer (up to UN_VOICE_MAX_PEERS simultaneous talkers -> 1 mono stream)
 *    - Per-peer PCM jitter buffers with packet-loss concealment & clock-slip compensation
 *    - 4-bit IMA-ADPCM, 8-bit PCM, G.711 u-law, and BRR2/BRR3 block codecs (UART & UDP)
 *    - 2-frame UDP bundling (33.3 ms / ~30 pps) with self-contained ADPCM UDP packets
 *    - Optional echo ducking, TX/RX gain scaling, per-peer mute mask, 3-bit VU meter
 *    - Integer-only DTMF & call-progress tone generator (Dial, Ringback, Busy, Ring)
 */

#ifndef UN_VOICE_CORE_H
#define UN_VOICE_CORE_H

#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define UN_VOICE_MAX_PEERS      4u     /* Simultaneous remote speakers mixed on ESP */
#ifndef UN_VOICE_JITTER_CAP
# if defined(ESP8266) || (defined(ESP_PLATFORM) && defined(CONFIG_IDF_TARGET_ESP8266))
#  define UN_VOICE_JITTER_CAP   512u   /* 4.6 KiB total ctx on ESP8266 (~130 ms @ 3933 Hz) */
# else
#  define UN_VOICE_JITTER_CAP   1024u  /* Per-peer PCM ring (power of 2, ~130 ms @ 7867 Hz) */
# endif
#endif
#define UN_VOICE_TX_BUNDLE_MAX  264u   /* 2 Uzebox frames (~262 samples = 33.3 ms) */
#define UN_VOICE_UDP_MAGIC0     0x55u  /* 'U' */
#define UN_VOICE_UDP_MAGIC1     0x56u  /* 'V' */
#define UN_VOICE_UDP_HDR_SIZE   14u
#define UN_VOICE_UDP_MAX_PKT    (UN_VOICE_UDP_HDR_SIZE + 264u)
#define UN_VOICE_MAX_UART_DATA  144u   /* Max encoded audio bytes in a single VOICE_TICK */
#define UN_VOICE_RX_AUTO        0xFFu  /* VOICE_TICK.rx_want: auto-fill 1 exact frame */

/* Session modes */
enum {
    UN_VOICE_MODE_P2P_UDP        = 0,
    UN_VOICE_MODE_ROOM_UDP       = 1,
    UN_VOICE_MODE_SIP_GW         = 2,
    UN_VOICE_MODE_LOOPBACK       = 3,  /* Local self-test: feeds TX directly into peer 0 */
    UN_VOICE_MODE_UZENET_SESSION = 4   /* Auto-bind to active PA7 UzeNet match/room */
};

/* Codecs (can be paired asymmetrically in uart_codec via UN_VOICE_UART_CODEC(ul, dl)) */
enum {
    UN_VOICE_CODEC_ADPCM4   = 1,  /* 4-bit IMA-ADPCM (compact: 33 B/frame @ 3933 Hz) */
    UN_VOICE_CODEC_PCM8     = 2,  /* 8-bit signed linear PCM (ready for SOUND_MIXER add) */
    UN_VOICE_CODEC_ULAW8    = 3,  /* 8-bit G.711 u-law (VoIP / SIP / WebRTC bridge) */
    UN_VOICE_CODEC_PCM8_U8  = 4,  /* 8-bit unsigned PCM (0..255, zero-XOR direct OCR2A) */
    UN_VOICE_CODEC_BRR2     = 5,  /* 2-bit BRR2 (5 B / 16 sm, 2.50 bps, 4f Q6 / f0..f1 UzeMic) */
    UN_VOICE_CODEC_BRR3     = 6,  /* 3-bit BRR3 (7 B / 16 sm, 3.50 bps, 4f Q6, 2+1 bitplane) */
    UN_VOICE_CODEC_BRR2_F01 = 7   /* 2-bit BRR2 zero-clamp f0/f1 (5 B / 16 sm, zero-LUT AVR) */
};

/* Pack asymmetric uplink/downlink UART codecs into 1 byte (high nibble 0 => ul == dl) */
#define UN_VOICE_UART_CODEC(ul, dl) ((uint8_t)((((uint8_t)(ul) & 0x0Fu) << 4) | ((uint8_t)(dl) & 0x0Fu)))
#define UN_VOICE_DL_CODEC(c)        ((uint8_t)((c) & 0x0Fu))
#define UN_VOICE_UL_CODEC(c)        ((uint8_t)((((c) >> 4) & 0x0Fu) ? (((c) >> 4) & 0x0Fu) : ((c) & 0x0Fu)))

/* VOICE_OPEN cfg_flags */
#define UN_VOICE_CFG_FULL_DUPLEX (1u << 0)
#define UN_VOICE_CFG_ECHO_DUCK   (1u << 1)
#define UN_VOICE_CFG_AGC_EN      (1u << 2)
#define UN_VOICE_CFG_MIX_MULTI   (1u << 3)
#define UN_VOICE_CFG_TX_VAD      (1u << 4) /* ESP-side uplink noise gate (saves UDP airtime) */
#define UN_VOICE_CFG_DIRECT_PCM  (1u << 5) /* ESP-paced raw PCM8/U8 UART downlink (1 B AVR RAM) */

/* VOICE_TICK request flags (matches uzemic_protocol.h low bits!) */
#define UN_VOICE_TX_RESET        (1u << 0)
#define UN_VOICE_TX_HAS_STATE    (1u << 1)
#define UN_VOICE_TX_PTT          (1u << 2)
#define UN_VOICE_RX_RESET_REQ    (1u << 3)

/* VOICE_TICK response status byte */
#define UN_VOICE_ST_RX_ACTIVE    (1u << 0) /* Someone talking / tone active right now */
#define UN_VOICE_ST_RX_RESET     (1u << 1) /* Reset AVR downlink ADPCM state before decode */
#define UN_VOICE_ST_NET_OK       (1u << 2) /* Voice session active & socket open */
#define UN_VOICE_ST_DUCK_GAME    (1u << 3) /* Smooth 250 ms hang hint: duck game BGM/SFX */
#define UN_VOICE_ST_EVENT_PEND   UN_VOICE_ST_DUCK_GAME
#define UN_VOICE_ST_UNDERRUN     (1u << 4) /* PLC ran due to network loss */
#define UN_VOICE_ST_PEAK_SHIFT   5u        /* Bits 5..7 = 3-bit VU level (0..7) */

/* Call states */
enum {
    UN_VOICE_CALL_IDLE      = 0,
    UN_VOICE_CALL_LISTENING = 1,
    UN_VOICE_CALL_RINGING   = 2,
    UN_VOICE_CALL_CALLING   = 3,
    UN_VOICE_CALL_ACTIVE    = 4
};

/* VOICE_CTRL flags */
#define UN_VOICE_CTRL_MUTE_TX    (1u << 0)
#define UN_VOICE_CTRL_MUTE_RX    (1u << 1)
#define UN_VOICE_CTRL_ECHO_DUCK  (1u << 2)

/* Optional VOICE_CTRL fx_mode (applied on ESP8266, zero AVR cost) */
enum {
    UN_VOICE_FX_NONE      = 0,  /* Clean speech */
    UN_VOICE_FX_RADIO     = 1,  /* Walkie-talkie HPF + soft clip + 1200 Hz roger beep */
    UN_VOICE_FX_ROBOT     = 2,  /* 180 Hz integer ring-modulator (sci-fi/robot) */
    UN_VOICE_FX_TELEPHONE = 3   /* Warm narrowband telephone bandpass */
};

/* VOICE_TICK talkers bitmask: bits 0..6 = remote seats, bit 7 = local mic active */
#define UN_VOICE_TALKER_LOCAL    (1u << 7)

/* VOICE_CLIP flags */
#define UN_VOICE_CLIP_LOOP       (1u << 0)
#define UN_VOICE_CLIP_TX_NET     (1u << 1)

/* VOICE_DTMF special tone IDs (ASCII '0'-'9','*','#','A'-'D' also accepted) */
#define UN_VOICE_TONE_STOP       0x00u
#define UN_VOICE_TONE_DIAL       0x01u /* 350 + 440 Hz continuous */
#define UN_VOICE_TONE_RINGBACK   0x02u /* 440 + 480 Hz */
#define UN_VOICE_TONE_BUSY       0x03u /* 480 + 620 Hz */
#define UN_VOICE_TONE_RING       0x04u /* 660 + 880 Hz alert */

#define UN_VOICE_DTMF_LOCAL      (1u << 0) /* Mix into downlink audio to Uzebox */
#define UN_VOICE_DTMF_TX_NET     (1u << 1) /* Transmit tone over UDP to remote peer */

typedef struct {
    int16_t pred;
    uint8_t step_index;
} un_voice_adpcm_t;

typedef struct {
    uint8_t  used;
    uint8_t  peer_id;
    uint8_t  speaking;
    uint8_t  plc_streak;
    uint8_t  primed;
    uint8_t  reserved_p;
    uint16_t last_seq;
    uint32_t last_rx_ms;
    int16_t  last_sample;
    uint16_t wr;
    uint16_t rd;
    int16_t  pcm[UN_VOICE_JITTER_CAP];
} un_voice_peer_t;

typedef struct {
    void *user;
    void (*send_udp)(void *user, const uint8_t *pkt, uint16_t len);
    int  (*flash_read)(void *user, uint32_t offset, uint8_t *data, uint16_t len);
} un_voice_plat_t;

typedef struct {
    un_voice_plat_t plat;
    uint8_t  active;
    uint8_t  mode;
    uint8_t  uart_codec;      /* Packed UN_VOICE_UART_CODEC(ul, dl) */
    uint8_t  ul_codec;        /* Effective UART uplink codec (AVR -> ESP) */
    uint8_t  dl_codec;        /* Effective UART downlink codec (ESP -> AVR) */
    uint8_t  net_codec;
    uint8_t  sample_div;      /* 2 = 7867 Hz, 4 = 3933 Hz, 1 = 15734 Hz */
    uint8_t  cfg_flags;
    uint8_t  call_state;
    uint8_t  local_peer_id;
    uint32_t room_id;
    uint16_t local_port;
    uint16_t remote_port;

    /* Runtime controls (peer_gain defaults to 128 = 1.0x; optional on AVR!) */
    uint8_t  tx_gain;         /* 0..255 (128 = 1.0x unity) */
    uint8_t  rx_gain;         /* 0..255 (128 = 1.0x unity) */
    uint8_t  ctrl_flags;
    uint8_t  mute_peer_mask;
    uint8_t  fx_mode;         /* UN_VOICE_FX_* */
    uint8_t  peer_gain[UN_VOICE_MAX_PEERS]; /* Optional per-peer spatial/proximity gain */

    /* Downlink FX state (walkie-talkie HPF/LPF/roger-beep, robot ring-mod) */
    int16_t  fx_hpf_x;
    int16_t  fx_hpf_y;
    int16_t  fx_lpf_y;
    uint32_t fx_mod_phase;
    uint16_t fx_roger_left;
    uint32_t fx_roger_phase;
    uint8_t  fx_peer_was_active;

    /* Streaming ESP-flash voice/announcer clip playback (0 B ATmega644 Flash!) */
    uint8_t  clip_active;
    uint8_t  clip_codec;
    uint8_t  clip_gain;
    uint8_t  clip_flags;
    uint32_t clip_base;
    uint32_t clip_len;
    uint32_t clip_pos;
    uint8_t  clip_buf[64];
    uint8_t  clip_buf_pos;
    uint8_t  clip_buf_len;
    uint8_t  clip_nib_hi;
    uint8_t  clip_cur_byte;
    un_voice_adpcm_t clip_adpcm;

    /* Uplink UART decode -> UDP bundle encoder */
    un_voice_adpcm_t ul_uart_dec;
    int16_t          ul_pcm[UN_VOICE_TX_BUNDLE_MAX];
    uint16_t         ul_pcm_count;
    uint16_t         ul_udp_seq;
    uint8_t          ul_talkspurt;
    uint8_t          ul_vad_hang;     /* ESP-side TX VAD hold frames (0..15) */

    /* Downlink mix -> UART encoder */
    un_voice_adpcm_t dl_uart_enc;
    uint8_t          dl_was_active;
    uint8_t          dl_duck_hang;    /* Smooth game-BGM ducking hold frames (0..15) */
    uint8_t          direct_was_active; /* DIRECT_PCM silence-tail tracker */

    /* Integer dual-sine tone generator (DTMF / dial / ring) */
    uint8_t  tone_id;
    uint8_t  tone_flags;
    uint16_t tone_samples_left;
    uint32_t tone_phase1;
    uint32_t tone_phase2;
    uint32_t tone_step1;
    uint32_t tone_step2;

    /* Per-peer jitter buffers */
    un_voice_peer_t peers[UN_VOICE_MAX_PEERS];

    /* BRR2 / BRR3 block-codec predictor & framing state (0 B idle: heap ctx) */
    int8_t   ul_brr_s1;
    int8_t   ul_brr_s2;
    uint8_t  ul_brr_frag[7];
    uint8_t  ul_brr_frag_len;
    int8_t   dl_brr_s1;
    int8_t   dl_brr_s2;
    uint8_t  dl_brr_frac;      /* Sub-block sample accumulator for exact UN_VOICE_RX_AUTO rate */
    int8_t   clip_brr_s1;
    int8_t   clip_brr_s2;
    uint8_t  clip_brr_pos;     /* Next sample index in clip_brr_pcm (16 => refill) */
    int8_t   clip_brr_pcm[16];
} un_voice_ctx_t;

void    un_voice_init(un_voice_ctx_t *v, const un_voice_plat_t *plat);
void    un_voice_open(un_voice_ctx_t *v, uint8_t mode, uint8_t uart_codec,
                      uint8_t net_codec, uint8_t sample_div, uint8_t cfg_flags,
                      uint32_t room_id, uint8_t peer_id,
                      uint16_t local_port, uint16_t remote_port);
void    un_voice_close(un_voice_ctx_t *v);
void    un_voice_ctrl(un_voice_ctx_t *v, uint8_t tx_gain, uint8_t rx_gain,
                      uint8_t ctrl_flags, uint8_t mute_peer_mask);
void    un_voice_set_fx(un_voice_ctx_t *v, uint8_t fx_mode);
void    un_voice_set_peer_gains(un_voice_ctx_t *v, const uint8_t gains[UN_VOICE_MAX_PEERS]);
void    un_voice_clip(un_voice_ctx_t *v, uint32_t flash_off, uint32_t byte_len,
                      uint8_t codec, uint8_t gain, uint8_t flags);
void    un_voice_dtmf(un_voice_ctx_t *v, uint8_t tone_id, uint16_t duration_ms, uint8_t flags);

/* Feed an incoming Wi-Fi/UDP voice datagram into the matching peer's jitter buffer */
void    un_voice_rx_udp(un_voice_ctx_t *v, const uint8_t *pkt, uint16_t len, uint32_t now_ms);

/* Process one VBLANK VOICE_TICK from Uzebox and produce mixed downlink audio.
 * Returns number of encoded RX audio bytes written to out_rx (<= rx_want). */
uint8_t un_voice_tick(un_voice_ctx_t *v, uint8_t tx_flags, uint8_t rx_want,
                      const uint8_t *tx_data, uint8_t tx_len,
                      uint8_t *out_status, uint8_t *out_talkers,
                      uint8_t *out_rx, uint8_t out_rx_cap, uint32_t now_ms);

/* Pull one paced PCM8 / PCM8_U8 downlink sample for UN_VOICE_CFG_DIRECT_PCM mode.
 * Returns 1 when *out_byte should be transmitted on UART0 (or end-of-talkspurt silence),
 * or 0 when completely idle (zero UART bytes while silent). */
int     un_voice_pull_sample(un_voice_ctx_t *v, uint8_t *out_byte, uint32_t now_ms);

uint8_t un_voice_active_peer_count(const un_voice_ctx_t *v, uint32_t now_ms);

/* Portable BRR2 / BRR2_F01 (5 B / 16 sm) & BRR3 (7 B / 16 sm) block codecs */
void un_voice_brrx_enc_block(const int16_t blk16[16], int8_t *io_s1, int8_t *io_s2,
                             uint8_t *dst, uint8_t codec);
void un_voice_brrx_dec_block(const uint8_t *src, int8_t *io_s1, int8_t *io_s2,
                             int16_t out16[16], uint8_t is_brr3);

#ifdef __cplusplus
}
#endif

#endif /* UN_VOICE_CORE_H */
