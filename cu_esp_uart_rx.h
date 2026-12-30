/* ESP8266 UART0 hardware RX FIFO as measured on an ESP-12F (uzenet-main
 * custom-firmware/docs/esp8266-blobs/HIGH_BAUD_AUDIT.md and
 * HARDWARE_TIMING_REFERENCE.md).
 *
 * AVR bytes land in a 128-byte hardware FIFO. The RX interrupt only drains it
 * once rxfifo_full_thresh bytes are waiting, or after rx_timeout byte times of
 * idle line, and then only after the ISR latency. While interrupts are masked
 * (Wi-Fi start, PHY wake-up) nothing drains. A byte that finds the FIFO full is
 * lost and latches UART_RXFIFO_OVF until the ISR runs.
 *
 *                       stock IDF driver          CONFIG_UN_UART0_FAST
 *   rxfifo_full_thresh  100 (at_uart_task.c)      32 (un_uart0_fast.S)
 *   rx_timeout          10 byte times             4 byte times
 *   RX ISR (avg, used)  125 us (flash-resident)   24 us (IRAM)
 *   phy_wakeup_rf lock  234 us                    40.4 us (UART0 kept)
 *   esp_wifi_start      357 us SPI-flash reads with UART0 masked (both)
 *
 * The emulator still hands each byte to the firmware model when it arrives;
 * this model only decides which bytes the real FIFO would have lost. (The
 * stock driver also flushes the FIFO on overflow; here the bytes already
 * counted are kept and only the ones that found it full are lost.) */
#ifndef CU_ESP_UART_RX_H
#define CU_ESP_UART_RX_H
#include <stdint.h>
#include <string.h>

#define CU_ESP_UART_RX_FIFO      128u
#define CU_ESP_RX_STALL_WIFI_US  357u  /* esp_wifi_start: lower bound (hw_ovf at 3.58M) */
#define CU_ESP_RX_STALL_PHY_STOCK_US 234u
#define CU_ESP_RX_STALL_PHY_FAST_US   41u /* 40.4 us, rounded up */

typedef struct {
    uint16_t count;        /* bytes waiting in the hardware FIFO */
    uint8_t  ovf_raw;      /* UART_RXFIFO_OVF_INT_RAW, cleared by the ISR */
    uint8_t  thr_set;      /* threshold reached: ISR due at thr_at */
    uint8_t  stall_set;
    uint8_t  valid;
    uint32_t thr_at;       /* ISR from rxfifo_full_thresh */
    uint32_t tout_at;      /* ISR from rx_timeout (re-armed by each byte) */
    uint32_t last;         /* last cycle seen */
    uint32_t stall_from, stall_until;
    uint32_t lost;         /* bytes the FIFO dropped */
    uint32_t overflows;    /* overflow events (FIFO found full after a drain) */
} cu_esp_uart_rx_t;

static inline uint32_t cu_esp_uart_rx_us(uint32_t us){
    return (uint32_t)(((uint64_t)us * 28636363ull + 999999ull) / 1000000ull);
}
static inline uint32_t cu_esp_uart_rx_thresh(int fast){ return fast ? 32u : 100u; }
static inline uint32_t cu_esp_uart_rx_tout(int fast){ return fast ? 4u : 10u; }
static inline uint32_t cu_esp_uart_rx_isr_us(int fast){ return fast ? 24u : 125u; }

static inline void cu_esp_uart_rx_reset(cu_esp_uart_rx_t *f){ memset(f, 0, sizeof(*f)); }

/* The cycle the ISR actually drains, given a due time (a stall defers it). */
static inline uint32_t cu_esp_uart_rx_defer(const cu_esp_uart_rx_t *f, uint32_t due){
    if (f->stall_set && (int32_t)(due - f->stall_from) >= 0 &&
        (int32_t)(due - f->stall_until) < 0)
        return f->stall_until;
    return due;
}

static inline void cu_esp_uart_rx_advance(cu_esp_uart_rx_t *f, uint32_t now){
    if (!f->valid) { f->valid = 1u; f->last = now; }
    if ((int32_t)(now - f->last) > 0) f->last = now;
    if (f->count) {
        uint32_t due = cu_esp_uart_rx_defer(f, f->thr_set ? f->thr_at : f->tout_at);
        if ((int32_t)(now - due) >= 0) {
            f->count = 0u;
            f->ovf_raw = 0u;
            f->thr_set = 0u;
        }
    }
    if (f->stall_set && (int32_t)(now - f->stall_until) >= 0) f->stall_set = 0u;
}

/* Earliest AVR cycle the ESP RX ISR will have drained the pending FIFO bytes
 * to the worker task (returns `now` if the FIFO is already empty or inactive). */
static inline uint32_t cu_esp_uart_rx_ready_cycle(const cu_esp_uart_rx_t *f, uint32_t now){
    if (!f->valid || !f->count) return now;
    uint32_t due = cu_esp_uart_rx_defer(f, f->thr_set ? f->thr_at : f->tout_at);
    return ((int32_t)(due - now) > 0) ? due : now;
}

/* One AVR frame finished at `now`; byte_cycles = AVR cycles per frame.
 * Returns 0 when the byte is lost to a full FIFO. */
static inline int cu_esp_uart_rx_byte(cu_esp_uart_rx_t *f, uint32_t now,
                                      uint32_t byte_cycles, int fast){
    cu_esp_uart_rx_advance(f, now);
    if (f->count >= CU_ESP_UART_RX_FIFO) {
        if (!f->ovf_raw) f->overflows++;
        f->ovf_raw = 1u;
        f->lost++;
        return 0;
    }
    f->count++;
    uint32_t lat = cu_esp_uart_rx_us(cu_esp_uart_rx_isr_us(fast));
    if (!f->thr_set && f->count >= cu_esp_uart_rx_thresh(fast)) {
        f->thr_set = 1u;
        f->thr_at = now + lat;
    }
    f->tout_at = now + cu_esp_uart_rx_tout(fast) * byte_cycles + lat;
    return 1;
}

/* UART0 interrupts masked for `us` from `now` (extends a running stall). */
static inline void cu_esp_uart_rx_stall(cu_esp_uart_rx_t *f, uint32_t now, uint32_t us){
    uint32_t until = now + cu_esp_uart_rx_us(us);
    cu_esp_uart_rx_advance(f, now);
    if (f->stall_set && (int32_t)(f->stall_until - now) > 0) {
        if ((int32_t)(until - f->stall_until) > 0) f->stall_until = until;
        return;
    }
    f->stall_set = 1u;
    f->stall_from = now;
    f->stall_until = until;
}
#endif
