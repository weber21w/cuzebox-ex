#ifndef UN_MUX_CORE_H
#define UN_MUX_CORE_H

#include <stddef.h>
#include <stdint.h>
#include "un_relay.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * UMX1 — Lightweight Authenticated Reliable Multiplexed UDP Tunnel
 *
 * Lets ESP8266 close mbedTLS (~24-32 KiB heap freed) after initial login
 * and multiplex up to UMX_MAX_STREAMS concurrent streams over 1 UDP socket.
 * Zero malloc, zero static BSS; reuses un_relay.h ur_mac() and ur_replay().
 * ========================================================================= */
#define UMX_HDR_SIZE        22u
#define UMX_TAG_SIZE        16u
#define UMX_OVERHEAD        (UMX_HDR_SIZE + UMX_TAG_SIZE) /* 38 B */
#define UMX_MAX_PAYLOAD     256u
#define UMX_MAX_PACKET      (UMX_OVERHEAD + UMX_MAX_PAYLOAD)
#define UMX_MAX_STREAMS     16u
#define UMX_TX_SLOTS        4u
#define UMX_INIT_CREDITS    4u
#define UMX_RETRY_MS        200u
#define UMX_MAX_RETRIES     8u

/* Packet types */
enum {
    UMX_HELLO    = 0x01,
    UMX_OPEN     = 0x02,
    UMX_DATA     = 0x03,
    UMX_ACK      = 0x04,
    UMX_CLOSE    = 0x05,
    UMX_RST      = 0x06,
    UMX_PING     = 0x07,
    UMX_HELLO_OK = 0x81,
    UMX_OPEN_OK  = 0x82,
    UMX_PONG     = 0x87
};

/* Packet flags */
#define UMX_FLAG_UNRELIABLE (1u << 0) /* Skip retry queue & ordering */
#define UMX_FLAG_ACK_REQ    (1u << 1) /* Ask peer to emit UMX_ACK promptly */
#define UMX_FLAG_FIN        (1u << 2) /* Half/full close hint on DATA */

/* Service types carried in UMX_OPEN payload[0] */
enum {
    UMX_SVC_TCP   = 0x01,
    UMX_SVC_HTTP  = 0x02,
    UMX_SVC_SWAP  = 0x03,
    UMX_SVC_RPC   = 0x04,
    UMX_SVC_AUDIO = 0x05
};

/* Stream states */
enum {
    UMX_ST_CLOSED   = 0,
    UMX_ST_OPENING  = 1,
    UMX_ST_OPEN     = 2,
    UMX_ST_CLOSING  = 3
};

/* Reset error codes (header ext byte on UMX_RST) */
enum {
    UMX_ERR_OK       = 0,
    UMX_ERR_REFUSED  = 1,
    UMX_ERR_NO_MEM   = 2,
    UMX_ERR_BAD_ID   = 3,
    UMX_ERR_TIMEOUT  = 4,
    UMX_ERR_PROTO    = 5
};

/* Decode/receive return codes */
enum {
    UMX_RX_OK        = 0,  /* Valid packet decoded into out_pkt */
    UMX_RX_DUP       = 1,  /* Valid replay/duplicate packet (ignored safely) */
    UMX_RX_ERR_FMT   = -1, /* Bad magic/length */
    UMX_RX_ERR_SESS  = -2, /* Wrong session_id */
    UMX_RX_ERR_MAC   = -3  /* HMAC-SHA256 verification failed */
};

typedef struct {
    uint8_t  type;
    uint8_t  stream_id;
    uint8_t  flags;
    uint8_t  ext;
    uint32_t pkt_seq;
    uint32_t ack_seq;
    uint16_t payload_len;
    uint8_t  payload[UMX_MAX_PAYLOAD];
} umx_pkt_t;

typedef struct {
    uint8_t  state;
    uint8_t  tx_credits;
    uint8_t  rx_credits;
    uint8_t  svc_type;
} umx_stream_t;

typedef struct {
    uint8_t  in_use;
    uint8_t  retries;
    uint16_t wire_len;
    uint32_t seq;
    uint32_t last_sent_ms;
    uint8_t  wire[UMX_MAX_PACKET];
} umx_tx_slot_t;

typedef void (*umx_send_fn_t)(void *user, const uint8_t *wire, uint16_t len);
typedef void (*umx_event_fn_t)(void *user, const umx_pkt_t *pkt);

typedef struct {
    uint32_t       session_id;
    uint8_t        key[32];
    uint8_t        tx_domain;    /* 0 = client->server, 1 = server->client */
    uint8_t        connected;
    uint8_t        reserved[2];
    uint32_t       tx_seq;
    uint32_t       rx_contig;    /* Highest contiguous reliable pkt_seq received */
    UrReplay       replay;
    umx_stream_t   streams[UMX_MAX_STREAMS];
    umx_tx_slot_t  txq[UMX_TX_SLOTS];
    uint8_t        scratch_wire[UMX_MAX_PACKET];
    uint8_t        scratch_pad[2];
    uint8_t        rx_wire[UMX_MAX_PACKET];
    uint8_t        rx_pad[2];
    umx_pkt_t      rx_pkt;
    void          *user;
    umx_send_fn_t  send_fn;
    umx_event_fn_t event_fn;
} umx_ctx_t;

void umx_init(umx_ctx_t *ctx, uint32_t session_id, const uint8_t key[32],
              uint8_t is_server, umx_send_fn_t send_fn, umx_event_fn_t event_fn,
              void *user);

int umx_send_hello(umx_ctx_t *ctx, uint32_t now_ms);
int umx_send_ping(umx_ctx_t *ctx, uint32_t now_ms);
int umx_open_stream(umx_ctx_t *ctx, uint8_t stream_id, uint8_t svc_type,
                    const void *target, uint16_t target_len, uint32_t now_ms);
int umx_send_data(umx_ctx_t *ctx, uint8_t stream_id, const void *data,
                  uint16_t len, uint8_t flags, uint32_t now_ms);
int umx_send_ack(umx_ctx_t *ctx, uint8_t stream_id, uint8_t credit_grant);
int umx_close_stream(umx_ctx_t *ctx, uint8_t stream_id, uint32_t now_ms);
int umx_reset_stream(umx_ctx_t *ctx, uint8_t stream_id, uint8_t err_code);

/* Feed an incoming UDP datagram. Verifies magic, session_id, HMAC, and replay. */
int umx_rx(umx_ctx_t *ctx, const uint8_t *wire, uint16_t len, uint32_t now_ms);

/* Retransmit unACKed reliable packets past UMX_RETRY_MS.
 * Returns number of packets retransmitted, or -1 if a slot exceeded UMX_MAX_RETRIES. */
int umx_tick(umx_ctx_t *ctx, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* UN_MUX_CORE_H */
