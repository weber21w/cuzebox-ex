#ifndef UN_ENDPOINT_H
#define UN_ENDPOINT_H
#include "un_client.h"
#include "un_game.h"
/* One game-facing UART API. Backend UG opcodes are internal test seams. */
#define UE_REQUEST 0x30
#define UE_REPLY 0xb1
#define UE_PREDICTION_SLOTS 16 /* max rollback 8 plus current granted frame */
enum { UE_START=1, UE_POLL, UE_EXCHANGE, UE_CHAT_BEGIN, UE_CHAT_WRITE,
       UE_CHAT_READ, UE_CHAT_NEXT, UE_CHAT_STATUS, UE_CREDIT, UE_REPLAY_READ, UE_REPLAY_NEXT,
       UE_SERVICE_INFO, UE_DELAY_POLICY, UE_NET_STATUS, UE_PEER_STATUS,
       UE_NAME_SET, UE_NAME_GET, UE_CHECK, UE_CHECK_STATUS, UE_PROFILE_SET, UE_PROFILE_GET,
       UE_BARRIER, UE_END, UE_LOBBY, UE_SNAPSHOT, UE_JOIN, UE_SETTLE,
       UE_NAME_FORMAT, UE_NAME_MAP, UE_DISPLAY_NAME, UE_COMPACT_STATUS,
       UE_INPUT_SEND, UE_INPUT_READ, UE_LIVE, UE_LAST_FAILURE, UE_BURST, UE_BURST_ACK,
       UE_SNAPSHOT_STREAM, UE_PERFORMANCE, UE_INPUT_STREAM, UE_CAPTURE_TIME, UE_SCORES,
       UE_STATUS_TEXT, UE_STATUS_ICON };
enum { UE_BURST_REPLAY=1, UE_BURST_INPUT, UE_BURST_LIVE, UE_BURST_SNAPSHOT };
#define UE_JOINING 8
#define UE_OK 0x80
#define UE_OOB 0x40
#define UE_ERROR 0x10
#define UE_REPAIR 0x20
/* START width option: keep WAIT inside the ESP until a useful reply exists.
 * Clear for explicit polling/interleaving chat; wire framing is identical. */
#define UE_DEFER 0x40
/* Optional 22nd UE_START argument byte (p[21]) collapsing post-start setup: */
#define UE_START_OPT_INPUT_STREAM   0x01u /* Auto-arm full-duplex UN_INPUT_WRITE/FRAME */
#define UE_START_OPT_VOICE_STREAM   0x02u /* Auto-open UZENET_SESSION voice + push UN_VOICE_FRAME */
#define UE_START_OPT_NAME_PUSH      0x04u /* Push each remote peer's display name via UN_NAME_FRAME */
#define UE_START_OPT_INPUT_SLIM     0x08u /* Slim 8-bit seq UN_INPUT_SLIM_WRITE/FRAME (implies INPUT_STREAM) */
#define UE_START_OPT_STATUS_PUSH    0x10u /* Push UN_STATUS_FRAME on phase change + auto-retry UE_NOT_READY */
#define UE_START_OPT_JOIN_STREAM    0x20u /* Stream drop-in snapshots via UN_JOIN_WRITE/UN_JOIN_FRAME */
#define UE_START_OPT_OOB_PUSH       0x40u /* Push incoming OOB/chat via UN_OOB_FRAME (auto-ack at EOF) */
#define UE_START_OPT_UPPERCASE_NAME 0x80u /* Collapse UE_NAME_FORMAT(UE_UPPERCASE, ' ') into UE_START */
enum { UE_BAD_REQUEST=1, UE_BAD_SEQUENCE, UE_NOT_READY, UE_BACKEND, UE_EXHAUSTED,
       UE_DESYNC, UE_NEGOTIATION, UE_METADATA, UE_ENDED, UE_SYNC_ERROR, UE_SESSION_TIMEOUT };
enum { UE_ASCII=0, UE_UPPERCASE, UE_CUSTOM_MAP };
enum { UE_STATUS_IDLE=0, UE_STATUS_CONNECTING, UE_STATUS_BINDING,
       UE_STATUS_WAIT_PLAYERS, UE_STATUS_WAIT_READY, UE_STATUS_SYNC,
       UE_STATUS_RUNNING, UE_STATUS_WAIT_INPUT, UE_STATUS_RECONNECTING,
       UE_STATUS_ENDING, UE_STATUS_FAILED };
enum { UE_ICON_NONE=0, UE_ICON_WAIT, UE_ICON_CONNECT, UE_ICON_ONLINE,
       UE_ICON_SYNC, UE_ICON_LAG, UE_ICON_LEFT, UE_ICON_ERROR };
enum { UE_ICON_1BPP=0, UE_ICON_2BPP=1, UE_ICON_4BPP=2 };
/* UE_STATUS_TEXT request flags: bits 0..1 select 2-player waiting noun. */
#define UE_TXT_WAIT_MASK     0x03u
#define UE_TXT_WAIT_PLAYER   0x00u
#define UE_TXT_WAIT_OPPONENT 0x01u
#define UE_TXT_WAIT_TEAMMATE 0x02u
#define UE_TXT_SHOW_CODE     0x04u /* append EX XX even when friendly text exists */
#define UE_TXT_PREFER_NAME   0x08u /* use known peer name when waiting/left */
#define UE_TXT_BY_ROW        0x10u /* offset selects wrapped row (0..lines-1); reply[4]=row_count */
/* UE_STATUS_TEXT meta byte: (severity & 0x0F) | ((action & 0x0F) << 4). */
enum { UE_SEV_IDLE=0, UE_SEV_WAIT, UE_SEV_INFO, UE_SEV_RECOVERING,
       UE_SEV_PEER_LEFT, UE_SEV_FATAL };
enum { UE_ACT_NONE=0, UE_ACT_WAIT, UE_ACT_RETRY, UE_ACT_FIND_MATCH,
       UE_ACT_OPEN_UNTOOL, UE_ACT_CHECK_ROM, UE_ACT_UPDATE_FW };
#define UE_META(sev,act) ((uint8_t)(((sev)&0x0fu)|(((act)&0x0fu)<<4)))
/* Shared Uzebox BBGGGRRR palette for UE_ICON_4BPP (index 0 = transparent). */
#define UE_ICON_PALETTE_BBGGGRRR { \
    0x00, 0x49, 0xb6, 0xff, 0x1c, 0x0b, 0x3f, 0x17, \
    0x07, 0x03, 0xf0, 0xd0, 0xc0, 0x80, 0xef, 0x2f }
/* Failure source: 0 none, 1 UrClient.error, 2 UrServices.failure,
 * 3 desync (UE_DESYNC), 4 session end code. */
typedef struct {
    uint8_t request[24],reply[24],request_n,reply_n,tag,valid;
    uint8_t configured,running,granted,sampled,defer,awaiting;
    uint8_t input_stream,burst_count,cancelling;
    uint8_t join_gate; /* 0 automatic, 1 closed, 2 application-open */
    uint8_t snapshot_stream,snapshot_error;
    uint16_t snapshot_epoch;
    uint16_t recovery_reported,join_epoch;
    uint32_t snapshot_at;
    uint32_t snapshot_roster_at,snapshot_roster;
    uint8_t input_duplex,input_error,input_dirty;
    uint32_t input_at,input_sent,direct_rx_at;
    uint8_t start_opts,voice_stream,voice_was_active,names_pushed;
    uint32_t voice_push_at;
    uint8_t status_pushed,start_retry,start_error,join_pushed_hdr,join_pushed_done;
    uint32_t status_pushed_sig,start_born,start_retry_at;
    uint8_t score_wait_op;
    uint32_t score_wait_qid;
    uint8_t oob_push_peer,oob_push_offset;
    uint32_t oob_push_id;
    uint16_t performance_serial;
    uint8_t performance[6][20];
    uint32_t frame;
    uint8_t delay,window,repair,baseline[UR_PAD_MAX],used[UE_PREDICTION_SLOTS][UR_PAD_MAX];
    uint8_t policy[4]; /* auto flag, minimum, maximum, milliseconds per tick */
    uint32_t repair_first,repair_cursor,repair_end;
    uint8_t chat_dest,chat_channel,chat_total,chat_writing;
    uint8_t read_peer,read_offset,read_count;
    uint32_t read_id;
    uint8_t name_mode,name_fallback,name_map[95];
    uint8_t name_read[US_NAME_MAX],name_seat,name_length,name_valid;
} UnEndpoint;
/* Optional asynchronous score backend. Returns up to 22 payload bytes, or
 * zero when unsupported. Never blocks or writes UART directly. */
uint8_t ue_scores(const uint8_t *p,uint8_t n,uint32_t now,uint8_t out[22]);
void ue_reset(UnEndpoint *e);
/* Out-of-band cancel: 0 busy, 1 idle/ready for a new tag-1 request, 2 failed. */
uint8_t ue_stop(UrClient *c,uint8_t begin,uint32_t now);
void ue_cancel_control(UnEndpoint *e,UrGame *g,UrClient *c,uint32_t now);
/* START hook begins saved-TLS matchmaking; zero = accepted, nonzero = error.
 * It must not send UART bytes. */
uint8_t ue_start(const uint8_t config[19],uint32_t now);
void ue_command(UnEndpoint *e,UrGame *g,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
/* CRC-validated UART payload: epoch LE16 + one/two 11-byte car records.
 * No reply, tag advance, retry or allocation. Invalid batches commit nothing. */
void ue_snapshot_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
void ue_input_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
void ue_input_slim_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
void ue_join_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
void ue_timed_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
/* Fire-and-forget uplink voice and periodic state checksum writes (zero reply). */
void ue_voice_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
void ue_check_write(UnEndpoint *e,UrClient *c,const uint8_t *p,uint8_t n);
/* Optional platform voice hooks (weak defaults in un_endpoint.c). */
uint8_t ue_voice_open_auto(UrClient *c,uint32_t now);
void ue_voice_write_cb(UrClient *c,const uint8_t *p,uint8_t n,uint32_t now);
uint8_t ue_voice_poll_push(UrClient *c,uint8_t out[24],uint32_t now);
/* Optional LAN room status text override (weak default returns NULL). */
const char *ue_lan_status_text(uint8_t *icon,uint8_t *meta);
/* Call only when the UART reply slot is free. Returns 1 if a reply was sent. */
uint8_t ue_service(UnEndpoint *e,UrGame *g,UrClient *c,uint32_t now);
/* Network-worker service, including while UART is paused or a reply is held. */
void ue_tick(UnEndpoint *e,UrClient *c,uint32_t now);
#endif
