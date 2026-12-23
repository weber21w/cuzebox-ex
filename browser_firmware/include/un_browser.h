#ifndef UN_BROWSER_H
#define UN_BROWSER_H
/* Public discovery of current UART-v4/relay matches over Room tunnel 3.
 * No gameplay tickets, keys, peer addresses or private room codes are exposed. */
#define UB_VERSION 1u
#define UB_TUNNEL 3u
#define UB_LIST 0x20u
#define UB_SELECT 0x21u
#define UB_LIST_REPLY 0xa0u
#define UB_SELECT_REPLY 0xa1u
#define UB_RECORD_BYTES 20u /* match[8], game[8], state, humans, slots, bots */
#define UB_MAX_ROOMS 32u
#define UB_CHOICE_US (120ULL*1000000ULL)
enum { UB_OK, UB_DENIED, UB_CLOSED, UB_FULL, UB_RUNNING, UB_BUSY,
       UB_MISMATCH, UB_NO_SPACE, UB_UNSUPPORTED };
enum { UB_WAITING, UB_JOINABLE, UB_PLAYING, UB_FILLED, UB_SYNCING };
/* LIST: op, version, request-id.
 * SELECT: op, version, request-id, match[8]. This pins the next compatible
 * game OPEN on the same console to that exact match for 120 seconds. It does
 * not occupy a seat or start a gameplay lease on UzeSpy's socket.
 * LIST_REPLY: op, version, request-id, status, seq, more, count, records...
 * SELECT_REPLY: op, version, request-id, status, match[8]. */
#endif
