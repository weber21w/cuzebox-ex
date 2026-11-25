#ifndef UN_BOOT_STREAM_H
#define UN_BOOT_STREAM_H
#include <stddef.h>
#include <stdint.h>

/* Local boot-service transport; no game protocol or wire version added.
 * Begin AFTER the boot greeting and coordinated UART baud handoff. The AVR
 * grants each header (3 bytes), nonempty payload (length bytes), and CRC (2
 * bytes) with one raw 0x11. Grants never travel to the TCP server. Ordinary
 * ACK/data/CRC replies retain their original plus/zero quoting on TCP.
 * firmware/un_boot.inc supplies the experimental ESP-AT bridge/baud adapter,
 * quotes raw local replies before this gate, and owns browser commands
 * 1e (enter/discover), 1f (enter/status + five raw bytes), 1d (release).
 * Its un_boot_browser.inc supplies local discovery and CRC-keyed status hints;
 * explicit update actions always bypass that cache. Offline selections use
 * a locally generated X exchange to return to the browser without writes.
 * Online browser release uses the existing Room ping/pong as a fence; the
 * idle frame ring holds early game input until old browser output is drained.
 *
 * Serialize all calls. write_uart accepts up to n bytes (zero means busy;
 * negative means terminal failure), and must preserve order with a bounded
 * physical TX queue. No callback may reenter this module. TCP input is kept
 * in a bounded ring; stop reading TCP when feed returns less than requested.
 * There is no polling cadence, pause-tail allowance, fixed delay or per-chunk
 * grant in this module. A grant permits exactly one named frame portion.
 * The server/AVR keep their existing CRC checks; this is only a framing gate.
 * The adapter owns deadlines, disconnect/reset handling and baud recovery.
 * DONE/FAILED never replay queued input; discard it before a new handshake.
 */
enum { UN_BOOT_GO=0x11, UN_BOOT_BUFFER=512 };
enum {
    UB_HEADER_WAIT, UB_HEADER, UB_PAYLOAD_WAIT, UB_PAYLOAD,
    UB_CRC_WAIT, UB_CRC, UB_REPLY, UB_REPLY_BODY, UB_DONE, UB_FAILED
};
typedef struct {
    uint8_t data[UN_BOOT_BUFFER];
    uint16_t head, count, remaining, length, reply_left;
    uint8_t state, opcode, header_used, quote;
} UnBootStream;
typedef int (*UnBootWrite)(void *, const uint8_t *, size_t);

void un_boot_stream_init(UnBootStream *);
size_t un_boot_stream_feed(UnBootStream *, const uint8_t *, size_t);
/* Consume a grant or already quoted reply byte (the adapter quotes raw UART).
 * 1: consumed, 0: forward queue is full
 * (retain/retry this byte), -1: terminal protocol/I/O failure. forward receives
 * only original reply bytes, never local grant bytes. */
int un_boot_stream_avr(UnBootStream *, uint8_t, UnBootWrite forward, void *);
/* Make as much UART progress as write_uart accepts. Zero is not failure;
 * -1 is terminal. Grants cannot be duplicated to replay earlier portions. */
int un_boot_stream_pump(UnBootStream *, UnBootWrite write_uart, void *);
void un_boot_stream_abort(UnBootStream *);
#endif
