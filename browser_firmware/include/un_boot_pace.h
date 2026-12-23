#ifndef UN_BOOT_PACE_H
#define UN_BOOT_PACE_H
#include <stddef.h>
#include <stdint.h>

/* Experimental BL6 UART framing helper. Activate only after an explicit boot
 * service/baud handoff, at the first length byte after the greeting. Never
 * apply it to ordinary transparent TCP, discovery or game traffic.
 *
 * write must accept ALL bytes or return zero; its queue must be bounded.
 * drain must wait through the final physical stop bit, including SDK queues.
 * delay must wait at least the requested microseconds. Longer waits are safe.
 * Serialize feed calls with every other UART writer. Any I/O failure poisons
 * the session; do not replay a partially transmitted frame. No heap or ROM
 * buffering, CRC transformation, network ACK or protocol version is added.
 * The stock ESP-AT bridge does not activate this helper yet.
 */
enum { UN_BOOT_CONTROL_US = 80, UN_BOOT_HEADER_US = 1000 };
typedef struct {
    uint16_t remaining;
    uint8_t state;
    uint8_t failed;
} UnBootPace;
typedef struct {
    void *context;
    int (*write)(void *, const uint8_t *, size_t);
    int (*drain)(void *);
    void (*delay)(void *, unsigned);
} UnBootPaceIO;

void un_boot_pace_init(UnBootPace *);
int un_boot_pace_feed(UnBootPace *, const UnBootPaceIO *, const uint8_t *, size_t);
#endif
