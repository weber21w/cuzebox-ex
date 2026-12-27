#ifndef UN_ROOM_CORE_H
#define UN_ROOM_CORE_H

#include <stddef.h>
#include <stdint.h>
#include "un_relay.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Portable Single-Room UzeNet Relay Core (zero OS/TLS/pthread dependencies)
 *
 * Implements the exact wire protocol of server/un_room.inc for ONE room so
 * an ESP8266 SoftAP host (or cuzebox-ex) can serve up to 4 players locally
 * while every ATmega644 and UrClient runs the exact same UzeNet protocol
 * code as online play (UR_OPEN -> 68B UNCT ticket -> authenticated UDP).
 *
 * Excludes server-only features: multi-room pool, TLS cert identity pins,
 * browser pool, arena simulation, bots, recovery/rejoin, and NAT punch.
 * ========================================================================= */

#define UR_CORE_LIFETIME_US      (3600ULL * 1000000ULL)
#define UR_CORE_WAIT_TIMEOUT_US  (15000000ULL)
#define UR_CORE_UNSTARTED_MAX_US (120000000ULL)
#define UR_CORE_ENDED_LINGER_US  (2000000ULL)
#define UR_CORE_CHALLENGE_US     (2000000ULL)

#define UNROOM_DEFAULT_PORT      43810u
#define UNROOM_MAX_SLOT          9u
#define UR_CORE_SPECTATORS       2u

enum {
    UNROOM_MODE_OFF  = 0, /* Online mode / SoftAP room stopped */
    UNROOM_MODE_HOST = 1, /* Host SoftAP + lazy UrRoomCore (127.0.0.1 local) */
    UNROOM_MODE_JOIN = 2, /* Auto-scan UZN-<hash8>-<slot> and join */
    UNROOM_MODE_AUTO = 3  /* Try online; else join matching SoftAP; else host */
};

typedef struct {
    uint8_t  ip[4];    /* IPv4 bytes in network order (e.g. {127,0,0,1}) */
    uint16_t port_le;  /* UDP port in little-endian value order */
} ur_core_addr_t;

typedef struct {
    void     *user;
    uint64_t (*now_us)(void *user);
    int      (*random_bytes)(void *user, uint8_t *out, size_t len);
    void     (*send_udp)(void *user, const ur_core_addr_t *to,
                         const uint8_t *packet, size_t len);
} UrRoomCorePlatform;

typedef struct {
    uint8_t        used;
    uint8_t        mask;
    uint8_t        bound;
    uint8_t        protocol;
    uint8_t        key[32];
    uint8_t        nonce[4];
    uint8_t        challenge[8];
    ur_core_addr_t addr;
    ur_core_addr_t candidate;
    uint64_t       challenge_until;
    uint64_t       last_seen;
    uint64_t       bucket_time;
    uint64_t       oob_at;
    unsigned       tokens;
    uint32_t       seq;
    uint32_t       released;
    uint32_t       generation;
    uint32_t       oob_seq;
    uint32_t       lobby_nonce;
    uint16_t       lobby_epoch;
    uint8_t        lobby_action;
    uint8_t        lobby_error;
    UrReplay       replay;
    UrReplay       oob_replay;
    UrReplay       voice_replay;
    uint32_t       voice_seq;
    uint64_t       voice_at;
} UrCorePeer;

typedef struct {
    uint8_t    used;
    uint8_t    started;
    uint8_t    ended;
    uint8_t    config[UR_CONFIG];
    uint8_t    match[8];
    uint8_t    seed[4];
    uint8_t    claimed;
    uint8_t    active;
    uint8_t    phase;
    uint8_t    ready;
    uint8_t    host;
    uint8_t    replaced;
    uint8_t    next_replaced;
    uint16_t   epoch;
    uint32_t   join_base;
    uint64_t   born;
    uint64_t   ended_at;
    UrHistory  history;
    UrCorePeer peer[4];
    UrCorePeer spec[UR_CORE_SPECTATORS];
} UrRoomCore;

/* Zero/initialize a single room core instance. */
void ur_core_reset(UrRoomCore *r);

/* Handle a 25-byte UR_OPEN request and emit a 68-byte UNCT ticket reply.
 * advertise_ip/advertise_port are written into UNCT bytes [26..31]
 * (e.g. {127,0,0,1} for the host's own client, {192,168,4,1} for SoftAP clients).
 * Returns 0 on success (reply[5] == 0), nonzero on rejection (reply[5] set). */
int ur_core_open(UrRoomCore *r, const UrRoomCorePlatform *plat,
                 const uint8_t request[UR_REQUEST],
                 const uint8_t advertise_ip[4], uint16_t advertise_port,
                 uint8_t reply[UR_TICKET]);

/* Handle an incoming UDP datagram from `src`.
 * Returns 1 if recognized as a UV3 room datagram, 0 otherwise. */
int ur_core_receive(UrRoomCore *r, const UrRoomCorePlatform *plat,
                    const uint8_t *packet, size_t len,
                    const ur_core_addr_t *src);

/* Run idle/lifetime expiration checks and emit UR_END when needed. */
void ur_core_tick(UrRoomCore *r, const UrRoomCorePlatform *plat);

/* Force-close the room and notify bound peers with UR_END. */
void ur_core_end(UrRoomCore *r, const UrRoomCorePlatform *plat);

/* Deterministic SoftAP discovery helpers derived from UE_START config[19].
 * Saves the ATmega644 from storing or formatting SSIDs, PSKs, or scan lines. */
void ur_core_derive_ssid(const uint8_t cfg[UR_CONFIG], uint8_t slot, char out[16]);
void ur_core_derive_psk(const uint8_t cfg[UR_CONFIG], uint8_t slot, char out[17]);
size_t ur_core_format_scan_line(uint8_t slot, int8_t rssi, char out[24]);

/* Same-router STA LAN UDP discovery helpers (port UNROOM_DEFAULT_PORT).
 * Byte 0 ('U' = 0x55) has (b & 0xC0) != 0xC0 so it never collides with UV3. */
#define UR_LAN_PROBE_BYTES  24u /* "UNLP" + slot(1) + cfg(19) */
#define UR_LAN_BEACON_BYTES 30u /* "UNLB" + slot(1) + cfg(19) + ip(4) + port_le(2) */
size_t ur_core_lan_probe(const uint8_t cfg[UR_CONFIG], uint8_t slot,
                         uint8_t out[UR_LAN_PROBE_BYTES]);
int ur_core_lan_match_probe(const uint8_t *pkt, size_t len,
                            const uint8_t cfg[UR_CONFIG], uint8_t slot);
size_t ur_core_lan_beacon(const uint8_t cfg[UR_CONFIG], uint8_t slot,
                          const uint8_t ip[4], uint16_t port,
                          uint8_t out[UR_LAN_BEACON_BYTES]);
int ur_core_lan_parse_beacon(const uint8_t *pkt, size_t len,
                             const uint8_t cfg[UR_CONFIG], uint8_t slot,
                             uint8_t ip_out[4], uint16_t *port_out);

#ifdef __cplusplus
}
#endif

#endif /* UN_ROOM_CORE_H */
