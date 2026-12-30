/* Custom ESP8266 UART-v4 firmware adapter. Stock profiles remain inert. */
#ifndef CU_ESP_UZENET_H
#define CU_ESP_UZENET_H
#include "types.h"

/* Firmware build features, one per uzenet-main build_firmware.py option /
 * Kconfig symbol. The real ESP firmware is compiled with a subset of these;
 * the emulator selects the same subset at run time so a ROM sees exactly the
 * commands, probes and pulses that the image flashed on hardware provides.
 * Select with CUZEBOX_UZENET_FEATURES: "stock", "full", or a comma list of
 * names (optionally starting from a preset and adding/removing with +name /
 * -name), e.g. "stock,+coproc,+unmux" or "full,-lan-room". */
#define CU_UN_FEAT_RELAY         0x0001u /* CONFIG_UN_RELAY (always in stock)       */
#define CU_UN_FEAT_BOOT_STREAM   0x0002u /* CONFIG_UN_BOOT_STREAM (stock)            */
#define CU_UN_FEAT_COPROC        0x0004u /* --coproc        CONFIG_UN_COPROC         */
#define CU_UN_FEAT_VOICE         0x0008u /* --voice (default with --coproc)          */
#define CU_UN_FEAT_UNMUX         0x0010u /* --unmux         CONFIG_UN_MUX            */
#define CU_UN_FEAT_BOOT6         0x0020u /* --boot6         CONFIG_UN_BOOT6_HOST     */
#define CU_UN_FEAT_LAN_ROOM      0x0040u /* --lan-room      CONFIG_UN_LAN_ROOM       */
/* 0x0080u reserved (retired --lan-terminal / :8077 LAN UART terminal) */
#define CU_UN_FEAT_DEFERRED_LINK 0x0100u /* --deferred-link CONFIG_UN_DEFERRED_LINK  */
#define CU_UN_FEAT_UART0_FAST    0x0200u /* --uart0-fast    CONFIG_UN_UART0_FAST     */
#define CU_UN_FEAT_STOCK (CU_UN_FEAT_RELAY | CU_UN_FEAT_BOOT_STREAM)
#define CU_UN_FEAT_FULL  (CU_UN_FEAT_STOCK | CU_UN_FEAT_COPROC | CU_UN_FEAT_VOICE | \
                          CU_UN_FEAT_UNMUX | CU_UN_FEAT_BOOT6 | CU_UN_FEAT_LAN_ROOM | \
                          CU_UN_FEAT_DEFERRED_LINK | CU_UN_FEAT_UART0_FAST)
/* Default: the full coprocessor build the UzeNet games are developed against
 * (the image qualified at 1.79M/3.58M on hardware includes --uart0-fast).
 * "stock" matches tools/build_firmware.py with no feature flags. */
#define CU_UN_FEAT_DEFAULT CU_UN_FEAT_FULL

/* ESP firmware events the coprocessor services observe (un_diagnostics.inc
 * Wi-Fi/IP handlers, patched esp_tls stage marks, boot record). */
#define CU_UN_WIFI_EV_CONNECTED    1u /* WIFI_EVENT_STA_CONNECTED */
#define CU_UN_WIFI_EV_DISCONNECTED 2u /* WIFI_EVENT_STA_DISCONNECTED, reason */
#define CU_UN_WIFI_EV_GOT_IP       3u /* IP_EVENT_STA_GOT_IP */
#define CU_UN_BOOT_POWERON 1u /* ESP_RST_POWERON */
#define CU_UN_BOOT_EXT     2u /* ESP_RST_EXT (reset pin) */
#define CU_UN_BOOT_SW      3u /* ESP_RST_SW (AT+RST / esp_restart) */
#ifdef ENABLE_UZENET
/* Parse a feature specification; returns 0 on an unknown name. */
boole cu_uzenet_parse_features(const char *spec, auint *out_mask);
auint cu_uzenet_features(void);
void cu_uzenet_set_features(auint mask);
static inline boole cu_uzenet_has(auint feature){ return (cu_uzenet_features() & feature) == feature; }
void cu_uzenet_set_config_path(const char *path);
boole cu_uzenet_enabled(void);
void cu_uzenet_reset(void);
void cu_uzenet_tick(auint cycle);
auint cu_uzenet_pina(auint value, auint cycle);
boole cu_uzenet_uart_write(uint8 byte, auint cycle);
boole cu_uzenet_stock_write(const char *bytes, auint length);
auint cu_uzenet_stock_capacity(void);
boole cu_uzenet_coproc_active(void);
boole cu_uzenet_coproc_fast_tick(void);
void cu_uzenet_coproc_exit(void);
void cu_uzenet_unroom_reset(void);
int cu_uzenet_unroom_set(auint mode, auint slot);
void cu_uzenet_unroom_query(auint *out_mode, auint *out_slot, auint *out_seats, auint *out_port);
void cu_uzenet_unmux_reset(void);
void cu_uzenet_unreturn_query(char *out_rom, auint out_cap, auint *out_sticky);
int cu_uzenet_unreturn_set(const char *rom, auint sticky);
void cu_uzenet_set_net_rtt_ms(auint ms);
auint cu_uzenet_get_net_rtt_ms(void);
auint cu_esp_set_baud_rate(auint baud);
void cu_uzenet_wifi_event(auint event, auint reason);
void cu_uzenet_ssl_mark(auint owner, auint stage, sint32 result);
void cu_uzenet_esp_boot(auint reason);
/* Coprocessor execution timing & deterministic stress controls.
 * Base APU_RENDER cycle cost and ESP RX FIFO wakeup delay are always active;
 * extra_apu_us, periodic Wi-Fi/FreeRTOS stalls, and TX byte drops default to 0
 * unless overridden via CUZEBOX_COPROC_* env vars or SERIAL_SET API commands. */
typedef struct {
 uint32_t apu_extra_us;      /* Extra us added to every APU_RENDER reply */
 uint32_t stall_every_ms;    /* Periodic Wi-Fi/FreeRTOS preemption interval (0=off) */
 uint32_t stall_us;          /* Duration of each periodic preemption stall in us */
 uint32_t drop_tx_bytes;     /* Remaining one-shot ESP->AVR reply bytes to drop */
 uint32_t last_esp_cycles;   /* Estimated ESP8266 cycles of the last coproc reply */
 uint32_t last_apu_us;       /* Estimated ESP8266 us of the last APU_RENDER reply */
 uint32_t rx_fifo_delay_us;  /* RX FIFO timeout+ISR wakeup delay on last reply */
} cu_uzenet_coproc_timing_t;

/* ESP UART0 hardware RX FIFO (cu_esp_uart_rx.h): false when the byte that
 * finished at `cycle` is lost; stall = UART0 interrupts masked for `us`. */
boole cu_uzenet_esp_rx_accept(auint cycle, auint frame_cycles);
void cu_uzenet_esp_rx_stall(auint us);
void cu_uzenet_esp_wifi_start(void);
void cu_uzenet_coproc_timing_get(cu_uzenet_coproc_timing_t *out);
void cu_uzenet_coproc_timing_set(uint32_t apu_extra_us, uint32_t stall_every_ms, uint32_t stall_us);
void cu_uzenet_coproc_drop_tx_bytes(uint32_t count);
#else
typedef struct {
 uint32_t apu_extra_us, stall_every_ms, stall_us, drop_tx_bytes;
 uint32_t last_esp_cycles, last_apu_us, rx_fifo_delay_us;
} cu_uzenet_coproc_timing_t;
static inline boole cu_uzenet_esp_rx_accept(auint cycle, auint frame_cycles){(void)cycle;(void)frame_cycles;return TRUE;}
static inline void cu_uzenet_esp_rx_stall(auint us){(void)us;}
static inline void cu_uzenet_esp_wifi_start(void){}
static inline void cu_uzenet_coproc_timing_get(cu_uzenet_coproc_timing_t *out){if(out){out->apu_extra_us=0;out->stall_every_ms=0;out->stall_us=0;out->drop_tx_bytes=0;out->last_esp_cycles=0;out->last_apu_us=0;out->rx_fifo_delay_us=0;}}
static inline void cu_uzenet_coproc_timing_set(uint32_t a, uint32_t b, uint32_t c){(void)a;(void)b;(void)c;}
static inline void cu_uzenet_coproc_drop_tx_bytes(uint32_t count){(void)count;}
static inline void cu_uzenet_wifi_event(auint event, auint reason){(void)event;(void)reason;}
static inline void cu_uzenet_ssl_mark(auint owner, auint stage, sint32 result){(void)owner;(void)stage;(void)result;}
static inline void cu_uzenet_esp_boot(auint reason){(void)reason;}
static inline auint cu_uzenet_features(void){return 0u;}
static inline boole cu_uzenet_has(auint feature){(void)feature;return FALSE;}
static inline void cu_uzenet_set_config_path(const char *path){(void)path;}
static inline boole cu_uzenet_enabled(void){return FALSE;}
static inline void cu_uzenet_reset(void){}
static inline void cu_uzenet_tick(auint cycle){(void)cycle;}
static inline auint cu_uzenet_pina(auint value,auint cycle){(void)cycle;return value;}
static inline boole cu_uzenet_uart_write(uint8 byte,auint cycle){(void)byte;(void)cycle;return FALSE;}
static inline boole cu_uzenet_stock_write(const char *bytes,auint length){(void)bytes;(void)length;return FALSE;}
static inline auint cu_uzenet_stock_capacity(void){return 4096;}
static inline boole cu_uzenet_coproc_active(void){return FALSE;}
static inline boole cu_uzenet_coproc_fast_tick(void){return FALSE;}
static inline void cu_uzenet_coproc_exit(void){}
static inline void cu_uzenet_unroom_reset(void){}
static inline int cu_uzenet_unroom_set(auint mode,auint slot){(void)mode;(void)slot;return -1;}
static inline void cu_uzenet_unroom_query(auint *m,auint *s,auint *p,auint *pt){if(m)*m=0;if(s)*s=0;if(p)*p=0;if(pt)*pt=0;}
static inline void cu_uzenet_unmux_reset(void){}
static inline void cu_uzenet_unreturn_query(char *r,auint c,auint *st){if(r&&c)r[0]=0;if(st)*st=0;}
static inline int cu_uzenet_unreturn_set(const char *r,auint st){(void)r;(void)st;return -1;}
static inline void cu_uzenet_set_net_rtt_ms(auint ms){(void)ms;}
static inline auint cu_uzenet_get_net_rtt_ms(void){return 0U;}
#endif
/* ESP UART baud-switch timing.
 * firmware un_uart_switch_baud(): uart_wait_tx_done(), then
 * ets_delay_us(prev <= 19200 ? 2000 : 250) so the final byte leaves the shift
 * register, then uart_set_baudrate(). The worker task is blocked meanwhile,
 * so it neither reads RX nor sends anything until the switch is done. */
#include <stdint.h>
#include <stdlib.h>
static inline uint32_t cu_uzenet_switch_guard_us(uint32_t prev_baud){
 return prev_baud <= 19200u ? 2000u : 250u;
}
/* Coprocessor switch (SET_BAUD, CONFIG baud, PING_OPEN baud) as measured on
 * an ESP-12F: after the ACK the ESP keeps the old rate for ~5-15 ms
 * (uzenet-main HARDWARE_TIMING_REFERENCE.md, UNOS 1.79M baud-switch race).
 * The emulator uses the slow end so a ROM that waits too little fails here
 * as it can on hardware. CUZEBOX_ESP_BAUD_SETTLE_US overrides it (0..1000000);
 * the firmware guard above is always the minimum. */
#define CU_UZENET_COPROC_SETTLE_US_DEFAULT 15000u
static inline uint32_t cu_uzenet_coproc_settle_us(uint32_t prev_baud){
 uint32_t us = CU_UZENET_COPROC_SETTLE_US_DEFAULT, g = cu_uzenet_switch_guard_us(prev_baud);
 const char *s = getenv("CUZEBOX_ESP_BAUD_SETTLE_US");
 if(s && *s){
  char *e; long v = strtol(s, &e, 10);
  if(!*e && v >= 0 && v <= 1000000L) us = (uint32_t)v;
 }
 return us > g ? us : g;
}
/* AVR cycles (ESP_UZEBOX_CORE_FREQUENCY, 28,636,363 Hz) for a microsecond span. */
static inline uint32_t cu_uzenet_us_to_cycles(uint32_t us){
 return (uint32_t)(((uint64_t)us * 28636363ull + 999999ull) / 1000000ull);
}

#endif
