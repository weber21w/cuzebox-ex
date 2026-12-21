/*
 *  Portable UzeNet Voice Coprocessor Core (ESP8266 / ESP32-C3 / CUzeboxEX)
 *
 *  Zero OS / zero socket / zero floating-point dependencies.
 *  Lazily allocated only while a voice session is active (0 B RAM idle).
 *
 *  Features:
 *    - Multi-peer mixer (up to UN_VOICE_MAX_PEERS simultaneous talkers -> 1 mono stream)
 *    - Per-peer PCM jitter buffers with packet-loss concealment & clock-slip compensation
 *    - 4-bit IMA-ADPCM, 8-bit signed PCM, and G.711 u-law codecs (UART & UDP bridged)
 *    - 2-frame UDP bundling (33.3 ms / ~30 pps) with self-contained ADPCM UDP packets
 *    - Optional echo ducking, TX/RX gain scaling, per-peer mute mask, 3-bit VU meter
 *    - Integer-only DTMF & call-progress tone generator (Dial, Ringback, Busy, Ring)
 */

#ifndef UN_VOICE_CORE_H
#define UN_VOICE_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UN_VOICE_MAX_PEERS      4u     /* Simultaneous remote speakers mixed on ESP */
#define UN_VOICE_JITTER_CAP     1024u  /* Per-peer PCM ring (power of 2, ~130 ms @ 7867 Hz) */
#define UN_VOICE_TX_BUNDLE_MAX  264u   /* 2 Uzebox frames (~262 samples = 33.3 ms) */
#define UN_VOICE_UDP_MAGIC0     0x55u  /* 'U' */
#define UN_VOICE_UDP_MAGIC1     0x56u  /* 'V' */
#define UN_VOICE_UDP_HDR_SIZE   14u
#define UN_VOICE_UDP_MAX_PKT    (UN_VOICE_UDP_HDR_SIZE + 264u)
#define UN_VOICE_MAX_UART_DATA  144u   /* Max encoded audio bytes in a single VOICE_TICK */

/* Session modes */
enum {
    UN_VOICE_MODE_P2P_UDP   = 0,
    UN_VOICE_MODE_ROOM_UDP  = 1,
    UN_VOICE_MODE_SIP_GW    = 2,
    UN_VOICE_MODE_LOOPBACK  = 3   /* Local self-test: feeds TX directly into peer 0 */
};

/* Codecs */
enum {
    UN_VOICE_CODEC_ADPCM4   = 1,  /* 4-bit IMA-ADPCM (default: 66 B/frame @ 7867 Hz) */
    UN_VOICE_CODEC_PCM8     = 2,  /* 8-bit signed linear PCM (zero-CPU AVR playback) */
    UN_VOICE_CODEC_ULAW8    = 3   /* 8-bit G.711 u-law (VoIP / SIP / WebRTC bridge) */
};

/* VOICE_OPEN cfg_flags */
#define UN_VOICE_CFG_FULL_DUPLEX (1u << 0)
#define UN_VOICE_CFG_ECHO_DUCK   (1u << 1)
#define UN_VOICE_CFG_AGC_EN      (1u << 2)
#define UN_VOICE_CFG_MIX_MULTI   (1u << 3)

/* VOICE_TICK request flags (matches uzemic_protocol.h low bits!) */
#define UN_VOICE_TX_RESET        (1u << 0)
#define UN_VOICE_TX_HAS_STATE    (1u << 1)
#define UN_VOICE_TX_PTT          (1u << 2)
#define UN_VOICE_RX_RESET_REQ    (1u << 3)

/* VOICE_TICK response status byte */
#define UN_VOICE_ST_RX_ACTIVE    (1u << 0) /* Someone talking / tone active (duck BGM) */
#define UN_VOICE_ST_RX_RESET     (1u << 1) /* Reset AVR downlink ADPCM state before decode */
#define UN_VOICE_ST_NET_OK       (1u << 2) /* Voice session active & socket open */
#define UN_VOICE_ST_EVENT_PEND   (1u << 3) /* Call state change pending */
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
} un_voice_plat_t;

typedef struct {
    un_voice_plat_t plat;
    uint8_t  active;
    uint8_t  mode;
    uint8_t  uart_codec;
    uint8_t  net_codec;
    uint8_t  sample_div;      /* 2 = 7867 Hz, 4 = 3933 Hz, 1 = 15734 Hz */
    uint8_t  cfg_flags;
    uint8_t  call_state;
    uint8_t  local_peer_id;
    uint32_t room_id;
    uint16_t local_port;
    uint16_t remote_port;

    /* Runtime controls */
    uint8_t  tx_gain;         /* 0..255 (128 = 1.0x unity) */
    uint8_t  rx_gain;         /* 0..255 (128 = 1.0x unity) */
    uint8_t  ctrl_flags;
    uint8_t  mute_peer_mask;

    /* Uplink UART decode -> UDP bundle encoder */
    un_voice_adpcm_t ul_uart_dec;
    int16_t          ul_pcm[UN_VOICE_TX_BUNDLE_MAX];
    uint16_t         ul_pcm_count;
    uint16_t         ul_udp_seq;
    uint8_t          ul_talkspurt;

    /* Downlink mix -> UART encoder */
    un_voice_adpcm_t dl_uart_enc;
    uint8_t          dl_was_active;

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
} un_voice_ctx_t;

void    un_voice_init(un_voice_ctx_t *v, const un_voice_plat_t *plat);
void    un_voice_open(un_voice_ctx_t *v, uint8_t mode, uint8_t uart_codec,
                      uint8_t net_codec, uint8_t sample_div, uint8_t cfg_flags,
                      uint32_t room_id, uint8_t peer_id,
                      uint16_t local_port, uint16_t remote_port);
void    un_voice_close(un_voice_ctx_t *v);
void    un_voice_ctrl(un_voice_ctx_t *v, uint8_t tx_gain, uint8_t rx_gain,
                      uint8_t ctrl_flags, uint8_t mute_peer_mask);
void    un_voice_dtmf(un_voice_ctx_t *v, uint8_t tone_id, uint16_t duration_ms, uint8_t flags);

/* Feed an incoming Wi-Fi/UDP voice datagram into the matching peer's jitter buffer */
void    un_voice_rx_udp(un_voice_ctx_t *v, const uint8_t *pkt, uint16_t len, uint32_t now_ms);

/* Process one VBLANK VOICE_TICK from Uzebox and produce mixed downlink audio.
 * Returns number of encoded RX audio bytes written to out_rx (<= rx_want). */
uint8_t un_voice_tick(un_voice_ctx_t *v, uint8_t tx_flags, uint8_t rx_want,
                      const uint8_t *tx_data, uint8_t tx_len,
                      uint8_t *out_status, uint8_t *out_talkers,
                      uint8_t *out_rx, uint8_t out_rx_cap, uint32_t now_ms);

uint8_t un_voice_active_peer_count(const un_voice_ctx_t *v, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* UN_VOICE_CORE_H */
