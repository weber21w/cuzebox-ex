#ifndef UN_RELAY_H
#define UN_RELAY_H
#include <stdint.h>
#include "un_jnb_arena.h"
#include <stddef.h>
#define UR_WINDOW 64
#define UR_PACKET 48
#define UR_BODY 32
#define UR_REDUNDANT 0x80 /* CONFIG width flag; all room peers opt in */
#define UR_LOBBY 0x20 /* Opt-in owner-snapshot lobby; one human per console. */
#define UR_PROFILE_LOBBY 8
#define UR_DROPIN 0x10 /* Lockstep with a frozen host state hand-off. */
#define UR_PROFILE_DROPIN 9
/* Two- and four-seat drop-in select 1..4 input bytes per seat. Four seats
 * additionally opt into repeated admissions; the original wire format stays. */
#define UR_DROPIN_CONFIG(c) ((c)[16]==1 && ((c)[17]==2 || (c)[17]==4) && \
    ((c)[18]&UR_WIDTH_FLAGS)==UR_DROPIN && ((c)[18]&15)>=1 && ((c)[18]&15)<=4)
/* Explicit room-key opt-in; ordinary profile 9 retains its original contract.
 * RJ01 enables departure fences, host election and 60-second seat reservations. */
#define UR_REJOIN_CONFIG(c) (UR_DROPIN_CONFIG(c) && (c)[17]==4 && \
    (c)[12]=='R' && (c)[13]=='J' && (c)[14]=='0' && (c)[15]=='1')
#define UR_READYSTART (UR_LOBBY|UR_DROPIN) /* Initial ready lobby, then frozen lockstep. */
#define UR_PROFILE_READYSTART 10
#define UR_PROFILE_LIVE 11
#define UR_IS_LIVE(flags) ((flags)==(UR_LOBBY|2))
#define UR_IS_READYSTART(flags) (((flags)&UR_READYSTART)==UR_READYSTART)
#define UR_ADMIT 14
#define UR_LOBBY_REQUEST 13
#define UR_ROSTER 0x8c
#define UR_WIDTH_FLAGS (UR_REDUNDANT|UR_LOBBY|UR_DROPIN)
#define UR_SAMPLES 4
#define UR_PACKET_MAX (UR_PACKET + 8 * (UR_SAMPLES - 1))
/* Preserve the two-byte seat stride for existing games. Wide inputs use
 * four-byte seats only in input/frame datagrams; control/OOB stay unchanged. */
#define UR_PAD_MAX 16
#define UR_STRIDE(w) (((w)&63)>2 ? 4u : 2u)
#define UR_PAD_BYTES(w) (4u * UR_STRIDE(w))
#define UR_IS_INPUT(t) ((t)==UR_INPUT || (t)==UR_INPUT_DIRECT || (t)==UR_FRAME || (t)==UD_INPUT)
#define UR_PAYLOAD(t,w) ((UR_IS_INPUT(t) ? UR_PAD_BYTES(w) : 8u) * (1u+((w)>>6)))
#define UR_SIZE(p) (40u + UR_PAYLOAD((p)[4],(p)[23]))
#define UR_TICKET 68
#define UR_CONFIG 19
#define UR_REQUEST 25
#define UR_OPEN 0x79
#define UR_CLOSE 0x7a
#define UR_PEER_INFO 0x7b
#define UR_BOT_LIST 0x7c /* Pinned server bot identities only; no public discovery. */
#define UR_BOT_OPEN 0x7d /* match[8], then the normal 25-byte OPEN request. */
#define UR_BOT_LIST_MAX 32
#define UR_BOT_LIST_HEADER 8
#define UR_BOT_LIST_RECORD 30
#define UR_INPUT_DIRECT 8
#define UD_PUNCH 0x40
#define UD_PONG 0x41
#define UD_INPUT 0x42
#define UD_PACE 0x43
#define UD_PACE_REPLY 0x44
#define UR_PACE 9
#define UR_PACE_REPLY 10
#define UR_PACE_FROM 0x88
#define UR_PACE_REPLY_FROM 0x89
#define UR_OOB 11
#define UR_OOB_ACK 12
#define UR_OOB_FROM 0x8a
#define UR_OOB_ACK_FROM 0x8b
#define UD_OOB 0x45
#define UD_OOB_ACK 0x46
#define UR_IS_OOB(t) ((t)==UR_OOB || (t)==UR_OOB_ACK || (t)==UR_OOB_FROM || (t)==UR_OOB_ACK_FROM || (t)==UD_OOB || (t)==UD_OOB_ACK)
#define UR_IS_OOB_DATA(t) ((t)==UR_OOB || (t)==UR_OOB_FROM || (t)==UD_OOB)
#define UR_PROFILE 6
#define UR_PROFILE_REDUNDANT 7
enum {UR_HELLO=1,UR_CONFIRM,UR_INPUT,UR_FETCH,UR_RELEASE,UR_PING,UR_LEAVE,
      UR_CHALLENGE=0x81,UR_BOUND,UR_READY,UR_FRAME,UR_ERROR,UR_END,UR_RELEASED};
typedef struct {uint32_t high;uint64_t bits;} UrReplay;
typedef struct {uint32_t frame,sent;uint8_t pads[UR_PAD_MAX],mask,valid,pending,transmitted;} UrFrame;
typedef struct {UrFrame frames[UR_WINDOW];uint32_t floor;uint8_t all,local,width;} UrHistory;
uint32_t ur_get32(const uint8_t *p);
void ur_put32(uint8_t *p,uint32_t n);
/* Implement with the platform crypto library. Domain 0=C->S, 1=S->C. */
int ur_mac(const uint8_t key[32],uint8_t domain,const uint8_t *body,size_t n,uint8_t tag[16]);
/* Output needs UR_SIZE bytes. Input pads use UR_PAD_BYTES(width) per
 * sample; control/OOB pads retain eight bytes per encoded sample. */
int ur_seal(uint8_t *p,const uint8_t key[32],uint8_t domain,
            const uint8_t match[8],uint8_t peer,uint8_t type,uint32_t seq,
            uint32_t frame,uint8_t mask,uint8_t width,const uint8_t pads[8]);
int ur_open(const uint8_t *p,size_t n,const uint8_t key[32],uint8_t domain,
            const uint8_t match[8],UrReplay *replay);
int ur_replay(UrReplay *r,uint32_t seq);
int ur_history_init(UrHistory *h,uint8_t all,uint8_t local,uint8_t width);
UrFrame *ur_frame(UrHistory *h,uint32_t frame,int create);
/* local submit / authenticated merge: immutable once seen, never invent input. */
int ur_submit(UrHistory *h,uint32_t frame,const uint8_t pads[8]);
int ur_merge(UrHistory *h,uint32_t frame,uint8_t mask,const uint8_t pads[8]);
int ur_release(UrHistory *h,uint32_t next);
/* Gather current and up to three consecutive earlier actual samples. The
 * returned width encodes count-1 in bits 7:6. Caller provides 32 pad bytes. */
uint8_t ur_samples(const UrHistory *h,uint32_t frame,uint8_t mask,uint8_t pads[32],int redundant);
int ur_merge_packet(UrHistory *h,const uint8_t *packet);

/* =========================================================================
 * UzeNet Unified Wire Protocol v3 (UV3)
 *
 * Compact 10-byte WireGuard-style header + TLV multi-record body + 16-byte
 * HMAC-SHA256[:16]. Runs on the single match UDP socket (direct P2P and
 * relay fallback) and lets live voice piggyback on gameplay packets with
 * zero extra packets per second and a single HMAC.
 *
 *   [0]       hdr0: 0xC0 | (peer << 4) | flags
 *               flags: bit0=S2C, bit1=DIRECT, bit2=OOB, bit3=VOICE_ONLY
 *   [1]       hdr1: bit0=HAS_VOICE (set whenever a UV3_REC_VOICE TLV follows)
 *   [2..5]    session_id: match[0..3] (4-byte room lookup token)
 *   [6..9]    seq: monotonic uint32 LE per lane
 *   [10..N-17] 1..2 TLV records: [rec_type:1][rec_len:1][rec_data:rec_len]
 *   [N-16..N-1] HMAC-SHA256(key, uv3_domain(hdr0) || packet[0..N-17])[:16]
 * ========================================================================= */
#define UV3_VERSION_MASK    0xC0u
#define UV3_VERSION_BITS    0xC0u
#define UV3_PEER_SHIFT      4u
#define UV3_PEER_MASK       0x30u
#define UV3_FLAG_S2C        0x01u
#define UV3_FLAG_DIRECT     0x02u
#define UV3_FLAG_OOB        0x04u
#define UV3_FLAG_VOICE_ONLY 0x08u
#define UV3_F2_HAS_VOICE    0x01u

#define UV3_HEADER_SIZE     10u
#define UV3_MAC_SIZE        16u
#define UV3_PACKET_MIN      (UV3_HEADER_SIZE + 2u + UV3_MAC_SIZE) /* 28 B */
#define UV3_PACKET_MAX      256u

#define UV3_VOICE_HDR_SIZE  7u   /* [0]sender [1]meta [2..3]vseq [4..5]pred [6]step */
#define UV3_VOICE_MAX_AUDIO 144u /* Up to 2 frames @ 7867 Hz ADPCM4 */
#define UV3_VOICE_MAX_REC   (UV3_VOICE_HDR_SIZE + UV3_VOICE_MAX_AUDIO) /* 151 B */

enum {
    UV3_REC_HELLO           = 0x01, /* len 1:     [width] */
    UV3_REC_CHALLENGE       = 0x02, /* len 8:     challenge[8] */
    UV3_REC_CONFIRM         = 0x03, /* len 8:     challenge[8] */
    UV3_REC_BOUND           = 0x04, /* len 0 */
    UV3_REC_READY           = 0x05, /* len 0 */
    UV3_REC_PING            = 0x06, /* len 0 */
    UV3_REC_LEAVE           = 0x07, /* len 0 */
    UV3_REC_END             = 0x08, /* len 0 */
    UV3_REC_ERROR           = 0x09, /* len 5:     [frame:4][code:1] */
    UV3_REC_INPUT           = 0x10, /* len 6+P:   [frame:4][mask:1][width_cnt:1][pads:P] */
    UV3_REC_INPUT_DIRECT    = 0x11, /* len 6+P:   [frame:4][mask:1][width_cnt:1][pads:P] */
    UV3_REC_FRAME           = 0x12, /* len 6+P:   [frame:4][mask:1][width_cnt:1][pads:P] */
    UV3_REC_FETCH           = 0x13, /* len 4:     [frame:4] */
    UV3_REC_RELEASE         = 0x14, /* len 4:     [frame:4] */
    UV3_REC_RELEASED        = 0x15, /* len 4:     [frame:4] */
    UV3_REC_PACE            = 0x16, /* len 13:    [frame:4][mask:1][data:8] */
    UV3_REC_PACE_REPLY      = 0x17, /* len 13:    [frame:4][mask:1][data:8] */
    UV3_REC_PUNCH           = 0x18, /* len 4:     [token:4] */
    UV3_REC_PONG            = 0x19, /* len 4:     [token:4] */
    UV3_REC_OOB             = 0x20, /* len 13..37:[msg_id:4][mask:1][oob_hdr:8][data:0..24] */
    UV3_REC_OOB_ACK         = 0x21, /* len 13:    [msg_id:4][mask:1][oob_hdr:8] */
    UV3_REC_LOBBY_REQ       = 0x22, /* len 12:    [req_id:4][data:8] */
    UV3_REC_ROSTER          = 0x23, /* len 12:    [frame:4][data:8] */
    UV3_REC_ADMIT           = 0x24, /* len 5:     [base:4][mask:1] */
    UV3_REC_RECOVERY_REQ    = 0x25, /* len 8:     [data:8] */
    UV3_REC_RECOVERY_STATUS = 0x26, /* len 8:     [data:8] */
    UV3_REC_ARENA_STATE     = 0x27, /* len 20:    [frame:4][data:16] */
    UV3_REC_VOICE           = 0x30  /* len 7..151:[sender:1][meta:1][vseq:2][pred:2][step:1][audio] */
};

typedef struct {
    uint8_t  type;        /* Mapped UR_* / UD_* / UN_JNB_ARENA_STATE, or 0 if voice-only */
    uint8_t  peer;        /* 0..3 */
    uint8_t  flags;       /* Low 4 bits of hdr0 */
    uint8_t  mask;        /* Seat mask / target / routes */
    uint8_t  width;       /* Room width (or width|count<<6 for INPUT/FRAME/OOB, 65 for arena) */
    uint32_t seq;         /* Outer lane sequence */
    uint32_t frame;       /* Frame / msg_id / token / nonce */
    uint8_t  pads[32];    /* Zero-extended payload bytes */
    uint8_t  has_primary; /* 1 if a non-voice TLV was present */
    uint8_t  has_voice;   /* 1 if a UV3_REC_VOICE TLV was present */
    uint8_t  voice_len;   /* Length of voice TLV data (7..UV3_VOICE_MAX_REC) */
    const uint8_t *voice; /* Pointer into caller's wire buffer (valid while wire buffer lives) */
} UrV3Decoded;

static inline int uv3_is_packet(const uint8_t *p,size_t n){
    return p && n>=UV3_PACKET_MIN && n<=UV3_PACKET_MAX && (p[0]&UV3_VERSION_MASK)==UV3_VERSION_BITS;
}
static inline uint8_t uv3_peer(uint8_t hdr0){
    return (uint8_t)((hdr0>>UV3_PEER_SHIFT)&3u);
}
static inline uint8_t uv3_domain(uint8_t hdr0){
    uint8_t peer=uv3_peer(hdr0);
    if(hdr0&UV3_FLAG_VOICE_ONLY){
        if(hdr0&UV3_FLAG_DIRECT)return (uint8_t)(14u+peer);
        return (hdr0&UV3_FLAG_S2C)?13u:12u;
    }
    if(hdr0&UV3_FLAG_OOB){
        if(hdr0&UV3_FLAG_DIRECT)return (uint8_t)(8u+peer);
        return (hdr0&UV3_FLAG_S2C)?7u:6u;
    }
    if(hdr0&UV3_FLAG_DIRECT)return (uint8_t)(2u+peer);
    return (hdr0&UV3_FLAG_S2C)?1u:0u;
}

/* Seal a v3 packet carrying a primary gameplay/control/OOB record, optionally
 * piggybacking a UV3_REC_VOICE TLV in the same datagram under a single HMAC.
 * Caller must provide at least UV3_PACKET_MAX bytes when wire_v3 is enabled.
 * Returns total wire length (28..UV3_PACKET_MAX), or 0 on error. */
int uv3_seal_fields(uint8_t *out,const uint8_t key[32],uint8_t flags,
                    const uint8_t match[8],uint8_t peer,uint8_t legacy_type,uint32_t seq,
                    uint32_t frame,uint8_t mask,uint8_t width,const uint8_t *pads,
                    const uint8_t *voice_rec,uint8_t voice_len);

/* Seal a standalone voice-only v3 packet (UV3_FLAG_VOICE_ONLY).
 * Returns total wire length (35..UV3_PACKET_MAX), or 0 on error. */
int uv3_seal_voice_only(uint8_t *out,const uint8_t key[32],uint8_t flags,
                        const uint8_t match[8],uint8_t peer,uint32_t seq,
                        const uint8_t *voice_rec,uint8_t voice_len);

/* Authenticate and parse a v3 packet. Checks version, session_id (match[0..3]),
 * flags, TLV framing, HMAC-SHA256[:16], and replay filter. Returns 1 on success. */
int uv3_open(const uint8_t *p,size_t n,const uint8_t key[32],uint8_t expected_flags,
             const uint8_t match[8],uint8_t room_width,UrReplay *replay,UrV3Decoded *out);

/* Materialize a decoded v3 primary record into a legacy 48..72 B UNR2-shaped view
 * (no MAC computation) so existing state machines can inspect p[4], p[18..23], p+24.
 * Returns view length (48..72), or 0 if no primary record. */
size_t uv3_to_legacy_view(const UrV3Decoded *m,const uint8_t match[8],uint8_t view[UR_PACKET_MAX]);

/* Convert between un_voice_core's 14-byte 'UV' UDP packet and the compact 7-byte
 * UV3_REC_VOICE payload (dropping redundant 'U','V', room_id[4], and plen[1]). */
uint8_t uv3_pack_voice_from_uv(const uint8_t *uv_pkt,uint16_t uv_len,uint8_t out[UV3_VOICE_MAX_REC]);
uint16_t uv3_unpack_voice_to_uv(const uint8_t *rec,uint8_t rec_len,uint32_t room_id,uint8_t *out,uint16_t cap);
#endif
