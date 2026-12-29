/* Browser UART adapter: native builds and all other peripherals stay unchanged. */
#include <emscripten.h>
#include "cu_avr.h"
#include "uzenet_coproc.h"
#include "un_relay.h"
#include "un_voice_core.h"
#include "un_mux_core.h"
#include "un_saved_link.h"
#include "cu_esp_uart_rx.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
static unsigned web_phase,web_low,web_reset_low;
static auint web_edge,web_high_at;
static void web_gpio_tick(auint cycle);
static unsigned web_rx_head,web_rx_tail;
static uint8 web_rx[4096];
static auint web_rx_at,web_tx_at;
static unsigned web_rx_wait,web_connected;
static auint web_service_cycle;
static char web_at_line[160];
static unsigned web_at_size,web_at_overflow;
static unsigned web_radio,web_passthrough,web_pluses;
static auint web_last_raw;
static unsigned web_unmux_mode;
extern void un_put(uint8_t value);

/* ---- Firmware build profile -------------------------------------------
 * Same feature bits as native cu_uzenet_has()/CU_UN_FEAT_* (one per
 * CONFIG_UN_* option). The browser hosts no BL6 boot host, LAN room or LAN
 * terminal, so those are never part of its image; the rest default to the
 * native default (full coprocessor build). */
#define WEB_UN_FEAT_MODELED (CU_UN_FEAT_RELAY | CU_UN_FEAT_BOOT_STREAM | CU_UN_FEAT_COPROC | \
                             CU_UN_FEAT_VOICE | CU_UN_FEAT_UNMUX | CU_UN_FEAT_DEFERRED_LINK)
static auint web_un_features = CU_UN_FEAT_DEFAULT & WEB_UN_FEAT_MODELED;
static int web_has(auint feature){ return (web_un_features & feature) == feature; }
EMSCRIPTEN_KEEPALIVE void web_uzenet_set_features(unsigned mask){
    mask &= WEB_UN_FEAT_MODELED;
    if(!(mask & CU_UN_FEAT_COPROC)) mask &= ~(unsigned)CU_UN_FEAT_VOICE;
    web_un_features = mask;
}
EMSCRIPTEN_KEEPALIVE unsigned web_uzenet_features(void){ return web_un_features; }
/* UN_BUILD_ID: native reads it from the flashed ESP image and falls back to
 * 2026122501; the browser has no image, so the page may supply the real one. */
static uint32_t web_un_build_id = 2026122501u;
EMSCRIPTEN_KEEPALIVE void web_uzenet_set_build_id(unsigned id){ if(id && id != 0xFFFFFFFFu) web_un_build_id = id; }
uint32_t web_uzenet_build_id(void){ return web_un_build_id; }

/* ---- Emulated ESP time base --------------------------------------------
 * Millisecond timers (probe flush, partial-frame reset, PA7 sampling) run
 * on emulated AVR cycles like native un_ms; a cartridge restart that resets
 * the AVR clock just stops the count for one call. Uptime/clock use the page
 * clock, which starts with the emulated module. */
static auint web_clk_last;
static uint64_t web_clk_acc;
static uint32_t web_now_ms;
static auint web_now_cycle;
static void web_clock(auint cycle){
    auint d = WRAP32(cycle - web_clk_last);
    web_clk_last = cycle;
    if(d < 0x80000000u) web_clk_acc += d;
    web_now_ms = (uint32_t)(web_clk_acc / 28636u);
    web_now_cycle = cycle;
}
static uint32_t web_esp_ms(void){ return (uint32_t)emscripten_get_now(); }
static uint32_t web_uart_last_rx_ms;

/* ---- ESP -> AVR output ---------------------------------------------------
 * The 4 KiB ring keeps its capacity semantics for the session endpoint
 * (web_uart_push fails when full). Coprocessor/AT replies never drop: the
 * firmware blocks in at_port_write_data, so bytes beyond the ring wait in an
 * unbounded spill FIFO, in order, and refill the ring as the AVR reads. */
static uint8_t *web_spill;
static unsigned web_spill_head,web_spill_len,web_spill_cap;
static unsigned web_ring_used(void){ return (web_rx_head - web_rx_tail) & 4095; }
static unsigned web_out_total(void){ return web_ring_used() + web_spill_len; }
static void web_spill_refill(void){
    while(web_spill_len && ((web_rx_head + 1) & 4095) != web_rx_tail){
        web_rx[web_rx_head] = web_spill[web_spill_head++];
        web_rx_head = (web_rx_head + 1) & 4095;
        web_spill_len--;
    }
    if(!web_spill_len) web_spill_head = 0;
}
void web_uart_push_nodrop(uint8_t value){
    if(!web_spill_len){
        unsigned next = (web_rx_head + 1) & 4095;
        if(next != web_rx_tail){ web_rx[web_rx_head] = value; web_rx_head = next; return; }
    }
    if(web_spill_head + web_spill_len >= web_spill_cap){
        if(web_spill_head){
            memmove(web_spill, web_spill + web_spill_head, web_spill_len);
            web_spill_head = 0;
        }
        if(web_spill_len >= web_spill_cap){
            unsigned cap = web_spill_cap ? web_spill_cap * 2u : 4096u;
            uint8_t *p = (uint8_t *)realloc(web_spill, cap);
            if(!p) return; /* host out of memory */
            web_spill = p; web_spill_cap = cap;
        }
    }
    web_spill[web_spill_head + web_spill_len++] = value;
}
static unsigned web_gate_fifo;
static void web_out_clear(void){
    web_rx_head = web_rx_tail = web_rx_wait = 0;
    web_spill_head = web_spill_len = 0;
    web_gate_fifo = 0;
}

/* ---- ESP UART baud -------------------------------------------------------
 * 0 = the module follows the AVR divider (stock AT behaviour in the
 * browser). The coprocessor fixes the ESP side: PONG/ACK go at the current
 * baud, the switch happens once those bytes are on the wire (firmware
 * un_uart_switch_baud waits for TX done), and exit restores the saved baud.
 * If the AVR divider does not follow, bytes are garbled both ways. */
static uint32_t web_esp_baud;
static uint32_t web_ucp_saved_baud;
static uint8_t  web_ucp_saved_valid;
static uint32_t web_baud_pending;
static uint8_t  web_baud_pending_valid;
static unsigned web_baud_pending_left;
static auint web_uart_byte_cycles(void){
    const uint8 *io=cu_avr_get_state()->iors;
    unsigned divider=io[0xc4]|((io[0xc5]&15U)<<8);
    return (divider+1U)*((io[0xc0]&2U)?8U:16U)*10U;
}
EMSCRIPTEN_KEEPALIVE unsigned web_uart_baud(void){
    return 286363600UL/web_uart_byte_cycles();
}
static uint32_t web_esp_cur_baud(void){ return web_esp_baud ? web_esp_baud : (uint32_t)web_uart_baud(); }
/* Once the bytes ahead of the switch are out, the ESP stays at the old rate
 * for web_baud_settle_us (un_uart_switch_baud guard plus the measured ESP-12F
 * coprocessor latency, cu_uzenet_coproc_settle_us) and sends nothing. */
static uint32_t web_baud_settle_us;
static uint8_t  web_baud_settling;
static auint    web_baud_settle_at;
static void web_baud_apply(void){
    web_esp_baud = web_baud_pending;
    web_baud_pending_valid = 0u;
    web_baud_settling = 0u;
}
static void web_baud_arm(void){
    if(!web_baud_settle_us){ web_baud_apply(); return; }
    web_baud_settling = 1u;
    web_baud_settle_at = WRAP32(web_now_cycle + cu_uzenet_us_to_cycles(web_baud_settle_us));
}
static void web_esp_switch_baud(uint32_t target, uint32_t settle_us){
    web_baud_pending = target;
    web_baud_pending_valid = 1u;
    web_baud_settle_us = settle_us;
    web_baud_settling = 0u;
    web_baud_pending_left = web_out_total();
    if(!web_baud_pending_left) web_baud_arm();
}
static void web_baud_byte_sent(void){
    if(!web_baud_pending_valid || web_baud_settling) return;
    if(web_baud_pending_left) web_baud_pending_left--;
    if(!web_baud_pending_left) web_baud_arm();
}
static void web_baud_service(void){
    if(web_baud_settling && (sint32)(web_now_cycle - web_baud_settle_at) >= 0) web_baud_apply();
}

/* ESP UART0 hardware RX FIFO, as native (cu_esp_uart_rx.h). The browser runs
 * the full build, so the CONFIG_UN_UART0_FAST driver figures apply. */
static cu_esp_uart_rx_t web_esp_rx;
static uint16_t web_uart_rx_hwm, web_uart_rx_ovf;
static void web_esp_wifi_start(void){
    cu_esp_uart_rx_stall(&web_esp_rx, web_now_cycle, CU_ESP_RX_STALL_WIFI_US);
}
/* firmware ucp_sample_uart_hw(). */
static void web_sample_uart_hw(void){
    cu_esp_uart_rx_advance(&web_esp_rx, web_now_cycle);
    if(web_esp_rx.count > web_uart_rx_hwm) web_uart_rx_hwm = web_esp_rx.count;
    if(web_esp_rx.ovf_raw){ web_esp_rx.ovf_raw = 0u; if(web_uart_rx_ovf < 0xFFFFu) web_uart_rx_ovf++; }
}

/* ATmega644 USART RX: 2-byte FIFO + shift register (datasheet 18.7.2), as
 * native cu_uart.c. Used where the ESP output is paced as on hardware -- a
 * coprocessor or PA7 session -- so a guest that leaves UDR0 unread for more
 * than two frames and a bit (336 clocks at 1.79M) loses bytes (DOR0). Plain
 * AT, Radio and UNMUX output keep the lenient wire, which waits for reads. */
static uint8  web_avr_fifo[2];
static unsigned web_avr_n;
static uint8  web_avr_shift, web_avr_shift_valid, web_avr_dor;
static void web_avr_rx_reset(void){ web_avr_n = 0u; web_avr_shift_valid = 0u; web_avr_dor = 0u; }
static int web_baud_mismatch(void){
    if(!web_esp_baud) return 0;
    uint32_t avr = (uint32_t)web_uart_baud();
    uint32_t d = web_esp_baud > avr ? web_esp_baud - avr : avr - web_esp_baud;
    return d * 25u > avr; /* > 4 %: outside the UART sampling tolerance */
}
static uint8 web_garble(uint8 v){ return (uint8)((((unsigned)v << 3) | ((unsigned)v >> 5)) ^ 0x5Au); }

/* UzeNet AT+UNMUX (legacy browser tunnel) + COPROC_CMD_UMX_IO bridge state. */
#define WEB_UMX_EVQ_CAP 4u /* firmware UN_MUX_EVQ_CAP */
#define WEB_UMX_S1_RING_CAP 8192u
#define WEB_UMX_S1_RING_FALLBACK 4096u
typedef struct {
    uint8_t  type;
    uint8_t  stream_id;
    uint8_t  ext;
    uint8_t  pad;
    uint16_t len;
    uint8_t  data[UMX_MAX_PAYLOAD];
} web_umx_ev_t;
typedef struct {
    uint8_t      head;
    uint8_t      count;
    web_umx_ev_t slots[WEB_UMX_EVQ_CAP];
} web_umx_evq_t;
static web_umx_evq_t *web_umx_evq;
static void *web_umx_ctx_mem; /* stands for the firmware's calloc'd umx_ctx_t */
static uint8_t web_umx_tunnel,web_umx_connected;
static uint8_t web_umx_dbg_rx_pkts,web_umx_dbg_last_rc=0x80u;
static uint8_t *web_umx_s1_ring,*web_umx_s1_lz4_tmp;
static uint16_t web_umx_s1_cap,web_umx_s1_head,web_umx_s1_tail,web_umx_s1_count;
static uint8_t web_umx_s1_flags;
static uint8_t web_umx_rx_staging[256];

/* ---- Coprocessor state (firmware un_coproc.inc names) ------------------ */
#define WEB_COPROC_FLASH_BYTES (1984u * 1024u)
#define WEB_COPROC_ONLINE_ARENA_BYTES 10496u /* UN_COPROC_ONLINE_ARENA_BYTES */
#define WEB_COPROC_ARENA_BYTES 16384u        /* UN_COPROC_ARENA_BYTES */
/* ESP8266 DRAM model, same figures as native cu_esp_coproc.inc. */
#define WEB_COPROC_ONLINE_HEAP_LIMIT  28672u
#define WEB_COPROC_ESP8266_HEAP_LIMIT 29696u
#define WEB_COPROC_OFFLINE_HEAP_LIMIT 51200u
#define WEB_COPROC_CTX_RX_ESP_BYTES   2816u
static coproc_ctx_t *web_ucp_ctx;
static coproc_rx_t  *web_ucp_rx;
static uint8_t      *web_ucp_flash;
static unsigned      web_coproc;          /* ucp_active: standalone binary PING mode */
static uint8_t       web_ucp_reply_flags;
static int           web_ucp_pa7_prev = 1;
static uint8_t       web_ucp_pa7_driving_low,web_ucp_pa7_sampled;
static uint32_t      web_ucp_pa7_sample_ms;
static uint8_t       web_ucp_borrowed,web_ucp_stopped_wifi;
static uint8_t       web_pin_no_link,web_session_no_link;
static size_t        web_heap_used,web_heap_limit;
static uint8_t       web_ucp_probe[16];
static uint8_t       web_ucp_probe_pos;
static uint32_t      web_ucp_probe_last_ms;
static char          web_wifi_cfg_ssid[33];
extern void web_endpoint_coproc_put(uint8_t value);
extern uint8_t *web_endpoint_borrow_client(uint32_t *size);
extern void web_endpoint_return_client(void);
extern void web_endpoint_set_tx_batch(uint32_t baud);

static void *web_heap_alloc(void *user,size_t n){
    (void)user;
    if(n == 0u) return NULL;
    if(web_heap_limit > 0u && (n > web_heap_limit || web_heap_used + n > web_heap_limit)) return NULL;
    size_t *hdr = (size_t *)malloc(sizeof(size_t) + n);
    if(!hdr) return NULL;
    *hdr = n;
    web_heap_used += n;
    return (void *)(hdr + 1);
}
static void web_heap_free(void *user,void *p){
    (void)user;
    if(!p) return;
    size_t *hdr = ((size_t *)p) - 1;
    if(web_heap_used >= *hdr) web_heap_used -= *hdr; else web_heap_used = 0u;
    free(hdr);
}
static uint32_t web_heap_free_bytes(void){
    size_t lim = web_heap_limit ? web_heap_limit : (size_t)WEB_COPROC_ESP8266_HEAP_LIMIT;
    return (uint32_t)(lim > web_heap_used ? lim - web_heap_used : 0u);
}
static int web_session_active(void){ return web_phase == 3u; }
/* Wi-Fi in the browser is the authenticated gateway connection. */
static int web_wifi_up(void){ return web_connected && !web_ucp_stopped_wifi; }

EM_JS(void, web_unmux_open_js, (const char *line), {
    if(Module.uzenetUnmuxOpen) Module.uzenetUnmuxOpen(UTF8ToString(line));
});
EM_JS(void, web_unmux_close_js, (void), {
    if(Module.uzenetUnmuxClose) Module.uzenetUnmuxClose();
});
EM_JS(void, web_umx_tx_js, (const uint8_t *ptr, unsigned len), {
    if(Module.uzenetUmxTx) Module.uzenetUmxTx(HEAPU8.slice(ptr, ptr + len));
});
/* OP_START: hand ip/port/session/key to the page's UDP bridge. 0 = no bridge. */
EM_JS(int, web_umx_start_js, (const uint8_t *ptr, unsigned len), {
    const cfg = HEAPU8.slice(ptr, ptr + len);
    if(Module.uzenetUmxStart) return Module.uzenetUmxStart(cfg) ? 1 : 0;
    if(Module.uzenetUmxTx){ Module.uzenetUmxTx(cfg); return 1; }
    return 0;
});
EM_JS(void, web_trng_fill, (uint8_t *p, unsigned n), {
    HEAPU8.set(crypto.getRandomValues(new Uint8Array(n)), p);
});
EM_JS(int, web_ls_get_u32, (const char *key, uint32_t *out), {
    try{
        const v = localStorage.getItem(UTF8ToString(key));
        if(v === null) return 0;
        const n = parseInt(v, 10);
        if(!isFinite(n)) return 0;
        HEAPU32[out >> 2] = n >>> 0;
        return 1;
    }catch(e){ return 0; }
});
EM_JS(void, web_ls_set_i32, (const char *key, int value, int is_unsigned), {
    try{ localStorage.setItem(UTF8ToString(key), String(is_unsigned ? (value >>> 0) : (value | 0))); }catch(e){}
});

static void web_umx_s1_free(void){
    if(web_umx_s1_ring){ web_heap_free(NULL, web_umx_s1_ring); web_umx_s1_ring = NULL; }
    if(web_umx_s1_lz4_tmp){ web_heap_free(NULL, web_umx_s1_lz4_tmp); web_umx_s1_lz4_tmp = NULL; }
    web_umx_s1_cap = web_umx_s1_head = web_umx_s1_tail = web_umx_s1_count = 0u;
    web_umx_s1_flags = 0u;
}
/* firmware un_mux_stop(): close the tunnel, free ring, queue and context. */
static void web_umx_stop(void){
    if(web_umx_tunnel) web_unmux_close_js();
    web_umx_tunnel = 0u;
    web_umx_connected = 0u;
    web_umx_s1_free();
    if(web_umx_evq){ web_heap_free(NULL, web_umx_evq); web_umx_evq = NULL; }
    if(web_umx_ctx_mem){ web_heap_free(NULL, web_umx_ctx_mem); web_umx_ctx_mem = NULL; }
    web_umx_dbg_rx_pkts = 0u;
    web_umx_dbg_last_rc = 0x80u;
}
static void web_umx_s1_push_raw(const uint8_t *data,uint16_t len){
    if(!web_umx_s1_ring || !data || len == 0u) return;
    uint16_t space = (uint16_t)(web_umx_s1_cap - web_umx_s1_count);
    if(len > space) len = space;
    if(len == 0u) return;
    uint16_t first = (uint16_t)(web_umx_s1_cap - web_umx_s1_head);
    if(first > len) first = len;
    memcpy(web_umx_s1_ring + web_umx_s1_head, data, first);
    if(len > first) memcpy(web_umx_s1_ring, data + first, (uint16_t)(len - first));
    web_umx_s1_head = (uint16_t)((uint32_t)(web_umx_s1_head + len) % web_umx_s1_cap);
    web_umx_s1_count = (uint16_t)(web_umx_s1_count + len);
}
static void web_umx_s1_push(const uint8_t *data,uint16_t len){
    if((web_umx_s1_flags & COPROC_UMX_S1_LZ4) && web_umx_s1_lz4_tmp && len >= 2u){
        uint16_t raw_len = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
        if(raw_len > 0u && raw_len <= 1024u && raw_len <= (uint16_t)(web_umx_s1_cap - web_umx_s1_count)){
            int n = coproc_lz4_decompress_block(data + 2u, (uint32_t)(len - 2u), web_umx_s1_lz4_tmp, raw_len);
            if(n > 0) web_umx_s1_push_raw(web_umx_s1_lz4_tmp, (uint16_t)n);
        }
        return;
    }
    web_umx_s1_push_raw(data, len);
}
EMSCRIPTEN_KEEPALIVE void web_uart_unmux(unsigned enabled);
EMSCRIPTEN_KEEPALIVE uint8_t *web_umx_rx_buf(void){ return web_umx_rx_staging; }
/* One decoded UMX1 packet from the page bridge (firmware umx_fw_event). */
EMSCRIPTEN_KEEPALIVE int web_umx_rx_push(unsigned stream_id, unsigned ev_type, unsigned flags, unsigned len){
    if(!web_umx_tunnel) return 0;
    if(len > UMX_MAX_PAYLOAD) len = UMX_MAX_PAYLOAD;
    if(len > sizeof(web_umx_rx_staging)) len = sizeof(web_umx_rx_staging);
    web_umx_dbg_rx_pkts++;
    web_umx_dbg_last_rc = (uint8_t)UMX_RX_OK;
    if(ev_type != UMX_DATA && ev_type != UMX_HELLO_OK && ev_type != UMX_OPEN_OK &&
       ev_type != UMX_CLOSE && ev_type != UMX_RST) return 0;
    if(ev_type == UMX_DATA && stream_id == 1u && (web_umx_s1_flags & COPROC_UMX_S1_RING) && web_umx_s1_ring){
        web_umx_s1_push(web_umx_rx_staging, (uint16_t)len);
        return 1;
    }
    if(!web_umx_evq){
        web_umx_evq = (web_umx_evq_t *)web_heap_alloc(NULL, sizeof(*web_umx_evq));
        if(!web_umx_evq) return 0;
        memset(web_umx_evq, 0, sizeof(*web_umx_evq));
    }
    if(web_umx_evq->count >= WEB_UMX_EVQ_CAP) return 0;
    web_umx_ev_t *e = &web_umx_evq->slots[(web_umx_evq->head + web_umx_evq->count) % WEB_UMX_EVQ_CAP];
    e->type = (uint8_t)ev_type;
    e->stream_id = (uint8_t)stream_id;
    e->ext = (uint8_t)flags;
    e->len = (uint16_t)len;
    if(len) memcpy(e->data, web_umx_rx_staging, len);
    web_umx_evq->count++;
    return 1;
}
/* Page bridge reports the UMX1 HELLO/session state (umx_ctx->connected). */
EMSCRIPTEN_KEEPALIVE void web_umx_set_connected(unsigned connected){ web_umx_connected = connected ? 1u : 0u; }
EMSCRIPTEN_KEEPALIVE void web_uart_radio(unsigned enabled){web_radio=enabled;}
extern void web_endpoint_connect(unsigned);
extern void web_endpoint_enter(unsigned batch,unsigned baud);
extern void web_endpoint_byte(uint8_t);
extern void web_net_tick(void);
extern int web_endpoint_voice_active(void);
extern uint8_t web_endpoint_voice_peer(void);
extern uint32_t web_endpoint_voice_room_id(void);
extern void web_endpoint_voice_set_rx(void (*fn)(void *user,const uint8_t *rec,uint8_t len,uint32_t now),void *user);
extern int web_endpoint_voice_queue(const uint8_t *rec,uint8_t len);
static un_voice_ctx_t *web_voice_ctx;
static void web_voice_reset(void){
    web_endpoint_voice_set_rx(NULL,NULL);
    if(web_voice_ctx){
        un_voice_close(web_voice_ctx);
        free(web_voice_ctx);
        web_voice_ctx=NULL;
    }
}
static uint32_t web_voice_now_ms(void){
    return (uint32_t)emscripten_get_now();
}
static void web_voice_on_rx(void *user,const uint8_t *rec,uint8_t len,uint32_t now){
    (void)user;
    if(!web_voice_ctx || !web_voice_ctx->active)return;
    uint8_t uv_pkt[UN_VOICE_UDP_MAX_PKT];
    uint16_t uv_len=uv3_unpack_voice_to_uv(rec,len,web_voice_ctx->room_id,uv_pkt,(uint16_t)sizeof(uv_pkt));
    if(uv_len)un_voice_rx_udp(web_voice_ctx,uv_pkt,uv_len,now);
}
static void web_voice_send_udp(void *user,const uint8_t *pkt,uint16_t len){
    (void)user;
    if(!web_voice_ctx || !web_voice_ctx->active || !pkt || !len)return;
    if(web_voice_ctx->mode==UN_VOICE_MODE_UZENET_SESSION){
        uint8_t rec[UV3_VOICE_MAX_REC];
        uint8_t rlen=uv3_pack_voice_from_uv(pkt,len,rec);
        if(rlen)(void)web_endpoint_voice_queue(rec,rlen);
    }
}
static void web_voice_fill_status(coproc_rsp_voice_status_t *st,uint8_t err){
    memset(st,0,sizeof(*st));
    st->err_code=err;
    if(web_voice_ctx && web_voice_ctx->active){
        st->call_state=web_voice_ctx->call_state;
        st->peer_count=un_voice_active_peer_count(web_voice_ctx,web_voice_now_ms());
        st->uart_codec=web_voice_ctx->uart_codec;
        st->local_port=web_voice_ctx->local_port;
        st->sample_div=web_voice_ctx->sample_div;
    }
}
#include "un_endpoint.h"
static int web_ucp_flash_read(void *user,uint32_t off,uint8_t *d,uint16_t n);
uint8_t ue_voice_open_auto(UrClient *c,uint32_t now){
    (void)c;(void)now;
    web_voice_reset();
    web_voice_ctx=(un_voice_ctx_t*)calloc(1,sizeof(*web_voice_ctx));
    if(!web_voice_ctx)return 0u;
    {
        un_voice_plat_t pl={NULL,web_voice_send_udp,web_ucp_flash_read};
        un_voice_init(web_voice_ctx,&pl);
    }
    web_endpoint_voice_set_rx(web_voice_on_rx,NULL);
    un_voice_open(web_voice_ctx,UN_VOICE_MODE_UZENET_SESSION,
                  UN_VOICE_CODEC_ADPCM4,UN_VOICE_CODEC_ADPCM4,
                  4u,(uint8_t)(UN_VOICE_CFG_FULL_DUPLEX|UN_VOICE_CFG_MIX_MULTI|UN_VOICE_CFG_TX_VAD),
                  web_endpoint_voice_room_id(),web_endpoint_voice_peer(),0u,0u);
    return 1u;
}
void ue_voice_write_cb(UrClient *c,const uint8_t *p,uint8_t n,uint32_t now){
    (void)c;
    if(!web_voice_ctx || !web_voice_ctx->active || !p || !n)return;
    (void)un_voice_tick(web_voice_ctx,p[0],0u,p+1u,(uint8_t)(n-1u),NULL,NULL,NULL,0u,now);
}
uint8_t ue_voice_poll_push(UrClient *c,uint8_t out[24],uint32_t now){
    (void)c;
    if(!web_voice_ctx || !web_voice_ctx->active)return 0u;
    uint8_t st=0u,talkers=0u;
    uint8_t rx_n=un_voice_tick(web_voice_ctx,0u,22u,NULL,0u,&st,&talkers,out+2u,22u,now);
    out[0]=st;out[1]=talkers;
    return (uint8_t)(2u+rx_n);
}
/* firmware ucp_voice_io (CONFIG_UN_VOICE). */
static int web_ucp_voice_io(void *user,uint8_t opcode,
                            const uint8_t *payload,uint16_t len,
                            uint8_t *out_opcode,
                            uint8_t *out_buf,uint16_t out_cap,
                            uint16_t *out_len){
    (void)user;
    if(!out_opcode || !out_buf || !out_len)return -1;
    *out_len=0u;
    switch(opcode){
    case COPROC_CMD_VOICE_OPEN:{
        coproc_cmd_voice_open_t cmd;
        coproc_rsp_voice_status_t st;
        uint16_t bound_port=0u;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if((uint16_t)(sizeof(cmd)+cmd.host_len)>len)return -1;
        web_voice_reset();
        web_voice_ctx=(un_voice_ctx_t*)calloc(1,sizeof(*web_voice_ctx));
        if(!web_voice_ctx){
            web_voice_fill_status(&st,1u);
            memcpy(out_buf,&st,sizeof(st));
            *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
            return 0;
        }
        {
            un_voice_plat_t pl={NULL,web_voice_send_udp,web_ucp_flash_read};
            un_voice_init(web_voice_ctx,&pl);
        }
        if(cmd.mode==UN_VOICE_MODE_UZENET_SESSION){
            /* un_client_ready(): the browser client exists while connected. */
            if(web_connected && web_has(CU_UN_FEAT_RELAY)){
                if(cmd.room_id==0u)cmd.room_id=web_endpoint_voice_room_id();
                if(cmd.peer_id==0u)cmd.peer_id=web_endpoint_voice_peer();
                web_endpoint_voice_set_rx(web_voice_on_rx,NULL);
            }
        }else if(cmd.mode!=UN_VOICE_MODE_LOOPBACK){
            /* Direct UDP / SIP modes need a module UDP socket. The browser
             * has none (BROWSER-LIMIT): firmware's socket()-failure path. */
            web_voice_reset();
            web_voice_fill_status(&st,2u);
            memcpy(out_buf,&st,sizeof(st));
            *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
            return 0;
        }else{
            bound_port=cmd.local_port;
        }
        un_voice_open(web_voice_ctx,cmd.mode,cmd.uart_codec,cmd.net_codec,
                      cmd.sample_div,cmd.cfg_flags,cmd.room_id,cmd.peer_id,bound_port,cmd.remote_port);
        web_voice_fill_status(&st,0u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_CLOSE:{
        coproc_rsp_voice_status_t st;
        if(out_cap<sizeof(st))return -1;
        web_voice_reset();
        web_voice_fill_status(&st,0u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_CTRL:{
        coproc_cmd_voice_ctrl_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if(web_voice_ctx && web_voice_ctx->active){
            un_voice_ctrl(web_voice_ctx,cmd.tx_gain,cmd.rx_gain,cmd.ctrl_flags,cmd.mute_peer_mask);
            if(len>=sizeof(cmd)+1u)un_voice_set_fx(web_voice_ctx,payload[sizeof(cmd)]);
            if(len>=sizeof(cmd)+1u+UN_VOICE_MAX_PEERS)un_voice_set_peer_gains(web_voice_ctx,payload+sizeof(cmd)+1u);
            web_voice_fill_status(&st,0u);
        }else web_voice_fill_status(&st,4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_CLIP:{
        coproc_cmd_voice_clip_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if(web_voice_ctx && web_voice_ctx->active){
            un_voice_clip(web_voice_ctx,cmd.flash_off,cmd.byte_len,cmd.codec,cmd.gain,cmd.flags);
            web_voice_fill_status(&st,0u);
        }else web_voice_fill_status(&st,4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_DTMF:{
        coproc_cmd_voice_dtmf_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if(web_voice_ctx && web_voice_ctx->active){
            un_voice_dtmf(web_voice_ctx,cmd.tone_id,cmd.duration_ms,cmd.flags);
            web_voice_fill_status(&st,0u);
        }else web_voice_fill_status(&st,4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_STATUS:{
        coproc_rsp_voice_status_t st;
        if(out_cap<sizeof(st))return -1;
        web_voice_fill_status(&st,(web_voice_ctx && web_voice_ctx->active)?0u:4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_DIAL:{
        coproc_rsp_voice_dial_t rsp;
        if(out_cap<sizeof(rsp))return -1;
        memset(&rsp,0,sizeof(rsp));
        rsp.err_code=1u;
        rsp.call_state=5u;
        memcpy(out_buf,&rsp,sizeof(rsp));
        *out_opcode=COPROC_RSP_VOICE_DIAL;*out_len=(uint16_t)sizeof(rsp);
        return 0;
    }
    case COPROC_CMD_VOICE_TICK:{
        coproc_cmd_voice_tick_t cmd;
        coproc_rsp_voice_tick_t rsp;
        uint8_t rx_n=0u;
        uint16_t tx_len;
        uint8_t max_rx;
        if(len<sizeof(cmd) || out_cap<sizeof(rsp))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        tx_len=(uint16_t)(len-sizeof(cmd));
        if(tx_len>UN_VOICE_MAX_UART_DATA)tx_len=UN_VOICE_MAX_UART_DATA;
        memset(&rsp,0,sizeof(rsp));
        max_rx=(out_cap-sizeof(rsp)>UN_VOICE_MAX_UART_DATA)
               ?(uint8_t)UN_VOICE_MAX_UART_DATA
               :(uint8_t)(out_cap-sizeof(rsp));
        if(web_voice_ctx && web_voice_ctx->active){
            rx_n=un_voice_tick(web_voice_ctx,cmd.flags,cmd.rx_want,
                               payload+sizeof(cmd),(uint8_t)tx_len,
                               &rsp.status,&rsp.talkers,
                               out_buf+sizeof(rsp),max_rx,web_voice_now_ms());
        }
        memcpy(out_buf,&rsp,sizeof(rsp));
        *out_opcode=COPROC_RSP_VOICE_TICK;
        *out_len=(uint16_t)(sizeof(rsp)+rx_n);
        return 0;
    }
    default:
        return -1;
    }
}
EM_JS(void, web_send_byte, (unsigned value), {
    if(Module.uzenetByte) Module.uzenetByte(value);
});
EM_JS(void, web_reset_connection, (), {
    if(Module.uzenetReset) Module.uzenetReset();
});
static void web_ucp_exit(void);
static void web_ucp_probe_reset(void){ web_ucp_probe_pos = 0u; }
EMSCRIPTEN_KEEPALIVE void web_uart_connect(unsigned enabled){
    /* A (re)connect is a fresh module: no coprocessor, stock baud. */
    web_ucp_exit();
    web_ucp_probe_reset();
    web_esp_baud=0;web_baud_pending_valid=0;web_baud_settling=0;web_ucp_saved_valid=0;
    web_connected=enabled;web_phase=web_low=0;web_out_clear();
    web_high_at=cu_avr_get_state()->cycle;
    web_clk_last=web_high_at;
    web_at_size=web_at_overflow=0;
    web_pin_no_link=web_session_no_link=0;
    web_wifi_cfg_ssid[0]=0; /* WIFI_JOIN config is RAM-only in the browser */
    web_passthrough=1;web_pluses=0;web_last_raw=0;
    web_service_cycle=cu_avr_get_state()->cycle;
    web_tx_at=web_service_cycle; /* A cartridge restart also resets the AVR clock. */
    if(!enabled)web_voice_reset();
    web_endpoint_connect(enabled && !web_radio);
}
EMSCRIPTEN_KEEPALIVE int web_uart_push(unsigned value){
    if(web_out_total()>=4095u)return 0;
    web_uart_push_nodrop((uint8_t)value);return 1;
}
int web_uart_output_idle(void){return web_out_total()==0u;}
unsigned web_uart_queued(void){return web_out_total();}
unsigned web_uart_is_paused(void){return web_phase==3 && !web_low;}
extern void web_endpoint_uart_delivered(void);
static void web_at_reply(const char *text){
    while(*text)web_uart_push_nodrop((uint8)*text++);
}
/* firmware ucp_trng: hardware RNG -> crypto.getRandomValues, pooled. */
static uint32_t web_trng_pool[64];
static unsigned web_trng_left;
static uint32_t web_ucp_trng(void *user){
    (void)user;
    if(!web_trng_left){ web_trng_fill((uint8_t *)web_trng_pool, (unsigned)sizeof(web_trng_pool)); web_trng_left = 64u; }
    return web_trng_pool[--web_trng_left];
}
/* firmware ucp_set_baud. */
static int web_ucp_set_baud(void *user, uint32_t baud){
    (void)user;
    uint32_t target = baud;
    if(target == 0u){
        if(!web_ucp_saved_valid) return 0;
        target = web_ucp_saved_baud;
        web_ucp_saved_valid = 0u;
    }else if(!web_ucp_saved_valid){
        web_ucp_saved_baud = web_esp_baud; /* 0: back to following the AVR */
        web_ucp_saved_valid = 1u;
    }
    web_esp_switch_baud(target, cu_uzenet_coproc_settle_us(web_esp_cur_baud()));
    if(web_session_active()) web_endpoint_set_tx_batch(target ? target : (uint32_t)web_uart_baud());
    return 0;
}
static int web_ucp_flash_info(void *user, coproc_rsp_flash_info_t *out){
    (void)user;
    out->total_bytes = WEB_COPROC_FLASH_BYTES;
    out->page_size = 4096u;
    out->writable = 1u;
    out->reserved[0] = out->reserved[1] = out->reserved[2] = 0u;
    return 0;
}
static int web_ucp_flash_write(void *user, uint32_t off, const uint8_t *d, uint16_t n){
    (void)user;
    if(off > WEB_COPROC_FLASH_BYTES || n > WEB_COPROC_FLASH_BYTES - off) return -1;
    if(!web_ucp_flash){
        web_ucp_flash = (uint8_t *)malloc(WEB_COPROC_FLASH_BYTES);
        if(!web_ucp_flash) return -1;
        memset(web_ucp_flash, 0xFF, WEB_COPROC_FLASH_BYTES);
    }
    /* Erase every 4 KiB sector whose boundary starts inside the write. */
    uint32_t first_sec = (off + 4095u) & ~4095u;
    for(uint32_t sa = first_sec; sa < off + n; sa += 4096u){
        memset(web_ucp_flash + sa, 0xFF, 4096u);
    }
    /* NOR programming (spi_flash_write) can only clear bits. */
    for(uint16_t i = 0u; i < n; i++) web_ucp_flash[off + i] &= d[i];
    return 0;
}
static int web_ucp_flash_read(void *user, uint32_t off, uint8_t *d, uint16_t n){
    (void)user;
    if(off > WEB_COPROC_FLASH_BYTES || n > WEB_COPROC_FLASH_BYTES - off) return -1;
    if(!web_ucp_flash){
        memset(d, 0xFF, n);
        return 0;
    }
    memcpy(d, web_ucp_flash + off, n);
    return 0;
}
/* firmware un_mux_bridge_io (CONFIG_UN_MUX). The UMX1 UDP socket and its
 * HMAC live in the page bridge (no UDP from a browser module); everything
 * the firmware keeps on the ESP -- event queue, Stream-1 ring, LZ4, debug
 * counters, heap use -- is modelled here. Bridge messages are
 * [op, stream_id, arg0, data...]; OP_START sends the raw coproc_umx_start_t. */
static int web_ucp_umx_io(void *user, const coproc_cmd_umx_io_t *cmd,
                          const uint8_t *data, uint16_t data_len,
                          coproc_rsp_umx_io_t *out, uint8_t *out_data,
                          uint16_t out_cap, uint16_t *out_len){
    (void)user;
    *out_len = 0u;
    if(cmd->op == COPROC_UMX_OP_STOP){
        web_umx_stop();
        return 0;
    }
    if(cmd->op == COPROC_UMX_OP_START){
        if(!data || data_len != sizeof(coproc_umx_start_t)) return -1;
        coproc_umx_start_t cfg;
        memcpy(&cfg, data, sizeof(cfg));
        const uint8_t *raw = (const uint8_t *)&cfg;
        uint16_t port = (uint16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));
        if(port == 0u){ memset(cfg.key, 0, sizeof(cfg.key)); return -1; }
        web_umx_stop();
        int rc = -1;
        web_umx_ctx_mem = web_heap_alloc(NULL, sizeof(umx_ctx_t));
        if(web_umx_ctx_mem){
            web_umx_evq = (web_umx_evq_t *)web_heap_alloc(NULL, sizeof(*web_umx_evq));
            if(web_umx_evq){
                memset(web_umx_evq, 0, sizeof(*web_umx_evq));
                if(web_umx_start_js((const uint8_t *)&cfg, (unsigned)sizeof(cfg))){
                    web_umx_tunnel = 1u;
                    rc = 0; /* umx_send_hello() */
                }
            }
        }
        memset(cfg.key, 0, sizeof(cfg.key));
        if(rc != 0){ web_umx_stop(); return -1; }
        out->connected = web_umx_connected;
        out->pending = web_umx_evq ? web_umx_evq->count : 0u;
        return rc;
    }
    if(!web_umx_tunnel) return -1;
    int rc = 0;
    switch(cmd->op){
    case COPROC_UMX_OP_POLL:
        if(web_umx_evq && web_umx_evq->count > 0u){
            web_umx_ev_t *e = &web_umx_evq->slots[web_umx_evq->head];
            out->ev_type = e->type;
            out->stream_id = e->stream_id;
            out->ext = e->ext;
            uint16_t n = e->len;
            if(n > out_cap) n = out_cap;
            if(n && out_data) memcpy(out_data, e->data, n);
            *out_len = n;
            web_umx_evq->head = (uint8_t)((web_umx_evq->head + 1u) % WEB_UMX_EVQ_CAP);
            web_umx_evq->count--;
        }else{
            /* firmware reports its RX debug counters on an empty poll */
            out->stream_id = web_umx_dbg_rx_pkts;
            out->ext = web_umx_dbg_last_rc;
        }
        break;
    case COPROC_UMX_OP_DRAIN: {
        uint16_t n = web_umx_s1_count;
        if(n > out_cap) n = out_cap;
        if(n > 0u && web_umx_s1_ring && out_data){
            uint16_t first = (uint16_t)(web_umx_s1_cap - web_umx_s1_tail);
            if(first > n) first = n;
            memcpy(out_data, web_umx_s1_ring + web_umx_s1_tail, first);
            if(n > first) memcpy(out_data + first, web_umx_s1_ring, (uint16_t)(n - first));
            web_umx_s1_tail = (uint16_t)((uint32_t)(web_umx_s1_tail + n) % web_umx_s1_cap);
            web_umx_s1_count = (uint16_t)(web_umx_s1_count - n);
            out->ev_type = UMX_DATA;
            out->stream_id = cmd->stream_id;
            *out_len = n;
        }
        out->connected = web_umx_connected;
        uint16_t rem_q = (uint16_t)(web_umx_s1_count >> 6);
        if(web_umx_s1_count > 0u && rem_q == 0u) rem_q = 1u;
        out->pending = rem_q > 255u ? 255u : (uint8_t)rem_q;
        return 0;
    }
    case COPROC_UMX_OP_S1_CFG: {
        uint8_t fl = cmd->arg0;
        if(fl & COPROC_UMX_S1_RING){
            if(!web_umx_s1_ring){
                uint16_t cap = WEB_UMX_S1_RING_CAP;
                web_umx_s1_ring = (uint8_t *)web_heap_alloc(NULL, cap);
                if(!web_umx_s1_ring){
                    cap = WEB_UMX_S1_RING_FALLBACK;
                    web_umx_s1_ring = (uint8_t *)web_heap_alloc(NULL, cap);
                }
                if(!web_umx_s1_ring) return -1;
                web_umx_s1_cap = cap;
                web_umx_s1_head = web_umx_s1_tail = web_umx_s1_count = 0u;
            }
            if(fl & COPROC_UMX_S1_LZ4){
                if(!web_umx_s1_lz4_tmp){
                    web_umx_s1_lz4_tmp = (uint8_t *)web_heap_alloc(NULL, 1024u);
                    if(!web_umx_s1_lz4_tmp) fl &= (uint8_t)~COPROC_UMX_S1_LZ4;
                }
            }else if(web_umx_s1_lz4_tmp){
                web_heap_free(NULL, web_umx_s1_lz4_tmp);
                web_umx_s1_lz4_tmp = NULL;
            }
            web_umx_s1_flags = fl;
            out->ext = (uint8_t)(web_umx_s1_cap >> 8);
        }else{
            web_umx_s1_free();
        }
        break;
    }
    case COPROC_UMX_OP_OPEN:
    case COPROC_UMX_OP_CLOSE:
    case COPROC_UMX_OP_RESET:
    case COPROC_UMX_OP_SEND: {
        uint8_t msg[3u + COPROC_UMX_MAX_DATA];
        uint16_t dlen = data_len > COPROC_UMX_MAX_DATA ? (uint16_t)COPROC_UMX_MAX_DATA : data_len;
        if(cmd->op == COPROC_UMX_OP_CLOSE && cmd->stream_id == 1u) web_umx_s1_free();
        if(cmd->op == COPROC_UMX_OP_RESET && cmd->stream_id == 1u)
            web_umx_s1_head = web_umx_s1_tail = web_umx_s1_count = 0u;
        msg[0] = cmd->op; msg[1] = cmd->stream_id; msg[2] = cmd->arg0;
        if(dlen && data) memcpy(msg + 3u, data, dlen);
        web_umx_tx_js(msg, 3u + dlen);
        break;
    }
    default:
        return -1;
    }
    out->connected = web_umx_connected;
    out->pending = web_umx_evq ? web_umx_evq->count : 0u;
    return rc;
}

/* firmware ucp_clock_io + ucp_ntp_* : tz defaults to 0 and persists (NVS
 * "tz_min" -> localStorage); the clock is unsynced until the module has had
 * Wi-Fi (the gateway link) to run SNTP, or a cached NVS UTC was loaded. The
 * page clock stands in for the NTP server reply. */
static int16_t  web_ntp_tz_min;
static uint8_t  web_ntp_tz_loaded,web_ntp_live;
static uint32_t web_ntp_utc,web_ntp_mono_s,web_ntp_last_try_ms,web_ntp_saved_utc;
static void web_ntp_load_tz(void){
    if(web_ntp_tz_loaded) return;
    web_ntp_tz_loaded = 1u;
    if(!web_has(CU_UN_FEAT_RELAY)) return;
    uint32_t v = 0u;
    if(web_ls_get_u32("uzenet.tz_min", &v)){
        int32_t tz = (int32_t)v;
        if(tz >= -720 && tz <= 840) web_ntp_tz_min = (int16_t)tz;
    }
    if(web_ls_get_u32("uzenet.ntp_utc", &v) && v >= 1700000000u){
        web_ntp_saved_utc = v;
        if(!web_ntp_utc){ web_ntp_utc = v; web_ntp_mono_s = web_esp_ms() / 1000u; }
    }
}
static void web_ntp_tick(void){
    if(!web_has(CU_UN_FEAT_COPROC) || !web_has(CU_UN_FEAT_RELAY)) return;
    uint32_t now_ms = web_esp_ms();
    uint32_t interval_ms = web_ntp_live ? 21600000u : 15000u;
    if(web_ntp_last_try_ms && (uint32_t)(now_ms - web_ntp_last_try_ms) < interval_ms) return;
    if(!web_wifi_up()) return;
    web_ntp_last_try_ms = now_ms ? now_ms : 1u;
    time_t t = time(NULL);
    if(t <= 0) return;
    uint32_t utc = (uint32_t)t;
    web_ntp_utc = utc;
    web_ntp_mono_s = now_ms / 1000u;
    web_ntp_live = 1u;
    if(!web_ntp_saved_utc || utc > web_ntp_saved_utc + 21600u || utc + 21600u < web_ntp_saved_utc){
        web_ls_set_i32("uzenet.ntp_utc", (int)utc, 1);
        web_ntp_saved_utc = utc;
    }
}
static int web_ucp_clock_io(void *user, const coproc_cmd_clock_t *cmd,
                            coproc_rsp_clock_t *out){
    (void)user;
    web_ntp_load_tz();
    if(cmd && (cmd->flags & COPROC_CLK_FLAG_SET_TZ)){
        int16_t tz = cmd->tz_min;
        if(tz < -720) tz = -720;
        if(tz > 840)  tz = 840;
        web_ntp_tz_min = tz;
        if(web_has(CU_UN_FEAT_RELAY)) web_ls_set_i32("uzenet.tz_min", tz, 0);
    }
    if(cmd && (cmd->flags & COPROC_CLK_FLAG_RESYNC)) web_ntp_last_try_ms = 0u;
    web_ntp_tick();
    uint32_t mono_s = web_esp_ms() / 1000u;
    memset(out, 0, sizeof(*out));
    out->tz_min = web_ntp_tz_min;
    out->uptime_min = (uint16_t)(mono_s / 60u);
    if(web_ntp_utc){
        uint32_t utc = web_ntp_utc + (uint32_t)(mono_s - web_ntp_mono_s);
        int32_t loc = (int32_t)(utc % 86400u) + (int32_t)web_ntp_tz_min * 60;
        while(loc < 0) loc += 86400;
        loc %= 86400;
        out->unix_utc = utc;
        out->hour   = (uint8_t)(loc / 3600);
        out->minute = (uint8_t)((loc % 3600) / 60);
        out->second = (uint8_t)(loc % 60);
        out->flags  = COPROC_CLK_FLAG_SYNCED;
    }
    return 0;
}
static uint32_t web_ucp_us(void *user){
    (void)user;
    return (uint32_t)(emscripten_get_now() * 1000.0);
}
static void web_ucp_perf(void *user, void *out_perf, uint8_t reset){
    (void)user;
    coproc_rsp_perf_t *p = (coproc_rsp_perf_t *)out_perf;
    p->heap_free_8bit  = (web_heap_limit > web_heap_used)
                       ? (uint32_t)(web_heap_limit - web_heap_used) : 262144u;
    p->heap_free_32bit = p->heap_free_8bit + 7800u; /* ~7.8 KiB free IRAM headroom */
    p->cpu_mhz         = 160u;
    web_sample_uart_hw();
    p->uart_rx_hwm     = web_uart_rx_hwm;
    p->uart_rx_ovf     = web_uart_rx_ovf;
    p->wifi_stopped    = web_ucp_stopped_wifi ? 1u : 0u;
    p->turbo_160       = 1u;
    if(reset){ web_uart_rx_hwm = 0u; web_uart_rx_ovf = 0u; }
}
/* Same identity as native ucp_host_fw_info: 4 MiB dual-slot ESP8266. */
static int web_ucp_fw_info(void *user, coproc_rsp_fw_info_t *out){
    (void)user;
    memset(out, 0, sizeof(*out));
    out->build_id    = web_un_build_id;
    out->flash_bytes = 4u * 1024u * 1024u;
    out->ota_capable = 1u;
    return 0;
}
/* un_diagnostics.inc: 11 pages of six LE u32s, filled exactly as native
 * cu_uzenet_diag_fill (build, uptime, baud, Wi-Fi, heap, stack record).
 * Shared with the PA7 session UN_DIAGNOSTIC reply in browser_endpoint.c. */
#define WEB_UN_DIAG_TOTAL_PAGES 11u
int web_uzenet_diag_fill(uint8_t page, uint8_t out[24]){
    uint32_t v[6] = {0};
    if(page >= WEB_UN_DIAG_TOTAL_PAGES) return 0;
    if(page == 0u){
        v[0] = web_un_build_id;
        v[1] = 1u;               /* ESP_RST_POWERON */
        v[2] = 1u;               /* boots */
        v[5] = web_esp_ms();     /* uptime ms */
    }else if(page == 2u){
        v[5] = web_esp_cur_baud();
    }else if(page == 3u){
        uint8_t flags = 4u | 2u; /* event handler registered, PS readable */
        if(web_wifi_up()){
            v[0] = (uint32_t)(uint8_t)(int8_t)-42 | ((uint32_t)6u << 8);
            flags |= 1u;
            v[2] = 1u;
        }
        v[0] |= (uint32_t)flags << 24;
        v[4] = web_heap_free_bytes();
        v[5] = v[4];
    }else if(page == 7u){
        v[0] = 0x314b5453u;      /* "STK1" */
        v[1] = web_has(CU_UN_FEAT_BOOT6) || web_has(CU_UN_FEAT_COPROC) ? 4096u : 3072u;
        v[2] = v[1] / 2u;
        if(web_has(CU_UN_FEAT_RELAY)) v[3] = 1u;
    }
    for(unsigned k = 0; k < 6u; k++){
        out[4u * k + 0u] = (uint8_t)(v[k]);
        out[4u * k + 1u] = (uint8_t)(v[k] >> 8);
        out[4u * k + 2u] = (uint8_t)(v[k] >> 16);
        out[4u * k + 3u] = (uint8_t)(v[k] >> 24);
    }
    return 1;
}
static int web_ucp_diag_page(void *user, uint8_t page, uint8_t out[24], uint8_t *total_pages){
    (void)user;
    if(total_pages) *total_pages = (uint8_t)WEB_UN_DIAG_TOTAL_PAGES;
    memset(out, 0, 24);
    return web_uzenet_diag_fill(page, out) ? 0 : -1;
}
static int web_ucp_reply(uint8_t *out_status, uint8_t *out_buf, uint16_t out_cap,
                         uint16_t *out_len, const void *src, uint16_t len){
    if(out_cap < len){ *out_status = COPROC_SYS_ST_FAILED; return -1; }
    memcpy(out_buf, src, len);
    *out_len = len;
    *out_status = COPROC_SYS_ST_OK;
    return 0;
}
/* firmware un_sys_ctl.inc, gated like its CONFIG_UN_* blocks. Browser model:
 * no saved link in NVS (matches un_session_link_ctrl: saved 0, NONE), no
 * ESP-AT PKI partitions, no module TLS/TCP stack (BROWSER-LIMIT). */
static int web_ucp_sys_ctl(void *user, const coproc_cmd_sys_ctl_t *cmd,
                           const uint8_t *data, uint16_t data_len,
                           uint8_t *out_status, uint8_t *out_buf,
                           uint16_t out_cap, uint16_t *out_len){
    (void)user;
    if(!cmd || !out_status || !out_len) return -1;
    *out_len = 0u;
    uint8_t st = COPROC_SYS_ST_OK;
    int deferred = web_has(CU_UN_FEAT_DEFERRED_LINK);
    switch(cmd->op){
    case COPROC_SYS_LINK_STATUS: {
        if(!deferred){ st = COPROC_SYS_ST_UNSUPPORTED; break; }
        coproc_sys_link_status_t s;
        memset(&s, 0, sizeof(s));
        s.saved = 0u;
        s.state = UNSL_NONE;
        return web_ucp_reply(out_status, out_buf, out_cap, out_len, &s, sizeof(s));
    }
    case COPROC_SYS_LINK_START:
        if(!deferred){ st = COPROC_SYS_ST_UNSUPPORTED; break; }
        /* un_link_claim() needs a HELD saved link; there is none. */
        st = COPROC_SYS_ST_BUSY;
        break;
    case COPROC_SYS_LINK_SAVE: {
        if(!deferred){ st = COPROC_SYS_ST_UNSUPPORTED; break; }
        if(data_len <= sizeof(coproc_sys_link_save_t)){ st = COPROC_SYS_ST_BAD_ARG; break; }
        coproc_sys_link_save_t req;
        memcpy(&req, data, sizeof(req));
        const char *hptr = (const char *)(data + sizeof(req));
        size_t hlen = (size_t)(data_len - sizeof(req));
        while(hlen > 0u && hptr[hlen - 1u] == '\0') hlen--;
        uint16_t reconn = req.reconnect ? req.reconnect : 10u;
        if(!hlen || hlen >= 64u ||
           (req.kind != UN_LINK_KIND_SSL && req.kind != UN_LINK_KIND_SSLV6) ||
           !req.port || req.keepalive > 7200u || req.auth > 3u ||
           req.pki > 15u || req.ca > 15u || reconn > 6000u){
            st = COPROC_SYS_ST_BAD_ARG;
            break;
        }
        /* un_link_nvs_store() fails: the browser module has no link NVS. */
        st = COPROC_SYS_ST_FAILED;
        break;
    }
    case COPROC_SYS_LINK_DEL:
        if(!deferred){ st = COPROC_SYS_ST_UNSUPPORTED; break; }
        break; /* nothing stored: erase succeeds, state stays NONE */
    case COPROC_SYS_CRASH_GET: {
        if(!deferred){ st = COPROC_SYS_ST_UNSUPPORTED; break; }
        coproc_sys_crash_t cr;
        memset(&cr, 0, sizeof(cr));
        cr.reset_reason = 1u; /* ESP_RST_POWERON, no RTC crash record */
        return web_ucp_reply(out_status, out_buf, out_cap, out_len, &cr, sizeof(cr));
    }
    case COPROC_SYS_CRASH_CLEAR:
        if(!deferred){ st = COPROC_SYS_ST_UNSUPPORTED; break; }
        break;
    case COPROC_SYS_SSL_INFO: {
        /* No module TLS link ever starts: un_ssl_timing stays zero. */
        coproc_sys_ssl_info_t si;
        memset(&si, 0, sizeof(si));
        return web_ucp_reply(out_status, out_buf, out_cap, out_len, &si, sizeof(si));
    }
    case COPROC_SYS_PKI_INFO:
        if(cmd->flags > 2u){ st = COPROC_SYS_ST_BAD_ARG; break; }
        st = COPROC_SYS_ST_FAILED; /* ucp_pki_inspect: partition not found */
        break;
    case COPROC_SYS_PKI_WRITE:
        st = COPROC_SYS_ST_BAD_ARG; /* ucp_pki_partition() == NULL */
        break;
    case COPROC_SYS_LINK_TEST: {
        if(web_session_active()){ st = COPROC_SYS_ST_BUSY; break; }
        coproc_sys_link_test_t lt;
        memset(&lt, 0, sizeof(lt));
        /* No STA IP -> NO_WIFI; with one, the absent PKI partitions stop it
         * at BAD_PKI before any TLS (cert/key/ca inspect fails). */
        lt.stage = web_wifi_up() ? COPROC_LINK_TEST_BAD_PKI : COPROC_LINK_TEST_NO_WIFI;
        lt.elapsed_ms = 0u;
        lt.min_heap = web_heap_free_bytes();
        return web_ucp_reply(out_status, out_buf, out_cap, out_len, &lt, sizeof(lt));
    }
    case COPROC_SYS_ENROLL: {
        if(web_session_active() || data_len < 4u){ st = COPROC_SYS_ST_BAD_ARG; break; }
        uint8_t hlen = data[0], rlen = data[1];
        if(!hlen || hlen >= 64u || !rlen || rlen >= 160u || (uint16_t)(2u + hlen + rlen) > data_len){
            st = COPROC_SYS_ST_BAD_ARG; break;
        }
        coproc_sys_enroll_rsp_t er;
        memset(&er, 0, sizeof(er));
        static const char why[] = "CA missing in client_ca";
        uint8_t rsp[sizeof(er) + sizeof(why) - 1u];
        er.server_status = 0xFFu; /* ucp_enroll_task: no client_ca to pin TLS */
        er.name_len = (uint8_t)(sizeof(why) - 1u);
        memcpy(rsp, &er, sizeof(er));
        memcpy(rsp + sizeof(er), why, sizeof(why) - 1u);
        uint16_t copy = (uint16_t)sizeof(rsp) < out_cap ? (uint16_t)sizeof(rsp) : out_cap;
        return web_ucp_reply(out_status, out_buf, out_cap, out_len, rsp, copy);
    }
    case COPROC_SYS_WIFI_INFO: {
        coproc_sys_wifi_info_t wi;
        const char *ss = NULL;
        memset(&wi, 0, sizeof(wi));
        web_ntp_tick();
        if(web_wifi_up()){
            wi.connected = 1u;
            wi.ip4 = 0x0100007Fu; /* 127.0.0.1: the browser has no STA address */
            wi.gw4 = 0x0100007Fu;
            wi.rssi = (int8_t)-42;
            wi.channel = 6u;
            ss = web_wifi_cfg_ssid[0] ? web_wifi_cfg_ssid : "UzeNet";
        }else if(web_wifi_cfg_ssid[0]){
            ss = web_wifi_cfg_ssid; /* esp_wifi_get_config() */
        }
        wi.ntp_synced = web_ntp_utc ? 1u : 0u;
        wi.mac[0] = 0x02u; wi.mac[1] = 0x55u; wi.mac[2] = 0x4Eu;
        wi.mac[3] = 0x4Fu; wi.mac[4] = 0x53u; wi.mac[5] = 0x01u;
        if(ss){
            wi.ssid_len = (uint8_t)strnlen(ss, 32u);
            memcpy(wi.ssid, ss, wi.ssid_len);
        }
        return web_ucp_reply(out_status, out_buf, out_cap, out_len, &wi, sizeof(wi));
    }
    case COPROC_SYS_WIFI_JOIN: {
        if(data_len < 2u){ st = COPROC_SYS_ST_BAD_ARG; break; }
        uint8_t slen = data[0], plen = data[1];
        if(!slen || slen > 32u || plen > 64u || (uint16_t)(2u + slen + plen) > data_len){
            st = COPROC_SYS_ST_BAD_ARG; break;
        }
        /* esp_wifi_set_config + connect succeed; association itself is the
         * gateway's business (BROWSER-LIMIT). The SSID is kept in RAM. */
        memcpy(web_wifi_cfg_ssid, data + 2u, slen);
        web_wifi_cfg_ssid[slen] = '\0';
        break;
    }
    default:
        /* BL6 (CONFIG_UN_BOOT6_HOST), APP_DBG, ROOM_CTL, FAULT_SET: not in
         * the browser image. */
        st = COPROC_SYS_ST_UNSUPPORTED;
        break;
    }
    *out_status = st;
    return st == COPROC_SYS_ST_OK ? 0 : -1;
}
/* firmware ucp_net_fetch: STATUS/ABORT idle; START needs the module's own
 * TCP/TLS client, which a browser module lacks (BROWSER-LIMIT): connect fails. */
static int web_ucp_net_fetch(void *user, const void *cmd_fetch, const char *url,
                             uint32_t flash_off, uint32_t max_bytes, void *out_fetch){
    (void)user; (void)flash_off;
    const coproc_cmd_net_fetch_t *cmd = (const coproc_cmd_net_fetch_t *)cmd_fetch;
    coproc_rsp_net_fetch_t *rsp = (coproc_rsp_net_fetch_t *)out_fetch;
    if(cmd->op == COPROC_NFETCH_OP_STATUS || cmd->op == COPROC_NFETCH_OP_ABORT){
        rsp->state = COPROC_NFETCH_ST_IDLE;
        return 0;
    }
    if(web_ucp_stopped_wifi || !url || !url[0] || max_bytes == 0u){
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 2u;
        return -1;
    }
    /* un_http_parse_url */
    const char *u = url;
    if(strncmp(u, "https://", 8u) == 0) u += 8u;
    else if(strncmp(u, "http://", 7u) == 0) u += 7u;
    const char *slash = strchr(u, '/');
    const char *host_end = slash ? slash : (u + strlen(u));
    const char *colon = strchr(u, ':');
    int parsed;
    if(colon && colon < host_end){
        size_t hl = (size_t)(colon - u), pl = (size_t)(host_end - (colon + 1));
        parsed = hl && hl < 64u && pl && pl < 8u;
    }else{
        size_t hl = (size_t)(host_end - u);
        parsed = hl && hl < 64u;
    }
    rsp->state = COPROC_NFETCH_ST_ERR;
    rsp->err_code = parsed ? 2u : 1u;
    return -1;
}
/* firmware ucp_vm_net with no lwIP socket available (BROWSER-LIMIT): opens
 * fail as a connect timeout, so ucp_vm_sock stays closed. */
static int32_t web_ucp_vm_net(void *user, uint8_t op, uint32_t a, uint32_t b, uint32_t c,
                              uint8_t *buf, uint32_t buf_len){
    (void)user; (void)c; (void)buf; (void)buf_len;
    if(op == COPROC_VM_NET_CLOSE) return 0;
    if(web_ucp_stopped_wifi) return -1;
    if(op == COPROC_VM_NET_MY_IP) return 0;
    if(op == COPROC_VM_NET_OPEN_TCP || op == COPROC_VM_NET_OPEN_UDP){
        if(!a || !b || b > 65535u) return -22;
        return -110;
    }
    return -9; /* ucp_vm_sock < 0 precedes the SEND/RECV/-38 dispatch */
}
/* firmware ucp_ensure_ctx + native heap model. */
static int web_ucp_ensure(uint32_t arena_bytes, uint8_t mem_mode){
    if(web_ucp_ctx && web_ucp_rx) return 1;
    int in_session = web_session_active();
    web_ucp_stopped_wifi = (mem_mode == 2u && !in_session) ? 1u : 0u;
    web_heap_used = 0u;
    web_heap_limit = in_session ? (size_t)WEB_COPROC_ONLINE_HEAP_LIMIT
                   : (size_t)(web_ucp_stopped_wifi ? WEB_COPROC_OFFLINE_HEAP_LIMIT : WEB_COPROC_ESP8266_HEAP_LIMIT);
    web_heap_used += WEB_COPROC_CTX_RX_ESP_BYTES;
    coproc_ctx_t *ctx = (coproc_ctx_t *)calloc(1, sizeof(*ctx));
    coproc_rx_t  *rx  = (coproc_rx_t *)calloc(1, sizeof(*rx));
    uint8_t *arena = NULL;
    uint8_t owns_arena = 1u;
    if(mem_mode == 1u && !in_session && web_has(CU_UN_FEAT_RELAY)){
        uint32_t n = 0u;
        arena = web_endpoint_borrow_client(&n);
        arena_bytes = n;
        owns_arena = 0u;
        web_ucp_borrowed = 1u;
    }else{
        uint32_t max_arena = web_ucp_stopped_wifi ? 49152u : 32768u;
        if(arena_bytes < 1024u) arena_bytes = 1024u;
        if(arena_bytes > max_arena) arena_bytes = max_arena;
        arena = (uint8_t *)web_heap_alloc(NULL, arena_bytes);
        if(!arena && web_ucp_stopped_wifi){
            static const uint32_t ladder[] = { 32768u, 24576u, 16384u, 8192u };
            for(size_t i = 0; i < sizeof(ladder) / sizeof(ladder[0]); i++){
                if(ladder[i] < arena_bytes){
                    arena = (uint8_t *)web_heap_alloc(NULL, ladder[i]);
                    if(arena){ arena_bytes = ladder[i]; break; }
                }
            }
        }
    }
    if(!ctx || !rx || !arena){
        if(web_ucp_borrowed){
            web_endpoint_return_client();
            web_ucp_borrowed = 0u;
        }else{
            web_heap_free(NULL, arena);
        }
        web_ucp_stopped_wifi = 0u;
        web_heap_used = 0u;
        web_heap_limit = 0u;
        free(ctx); free(rx);
        return 0;
    }
    coproc_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.alloc_fn = web_heap_alloc;
    plat.free_fn = web_heap_free;
    plat.trng_fn = web_ucp_trng;
    plat.set_baud_fn = web_ucp_set_baud;
    plat.us_fn = web_ucp_us;
    plat.perf_fn = web_ucp_perf;
    plat.flash_info_fn = web_ucp_flash_info;
    plat.flash_read_fn = web_ucp_flash_read;
    plat.flash_write_fn = web_ucp_flash_write;
    plat.net_fetch_fn = web_ucp_net_fetch;
    if(web_has(CU_UN_FEAT_UNMUX)) plat.umx_io_fn = web_ucp_umx_io;
    if(web_has(CU_UN_FEAT_VOICE)) plat.voice_io_fn = web_ucp_voice_io;
    plat.clock_io_fn = web_ucp_clock_io;
    plat.fw_info_fn = web_ucp_fw_info;
    plat.diag_page_fn = web_ucp_diag_page;
    plat.sys_ctl_fn = web_ucp_sys_ctl;
    plat.vm_net_fn = web_ucp_vm_net;
    plat.cpu_mhz = 160u;
    coproc_ctx_init(ctx, &plat, arena, arena_bytes);
    ctx->owns_arena = owns_arena;
    ctx->xport_mode = COPROC_XPORT_UART;
    coproc_rx_reset(rx);
    web_ucp_ctx = ctx;
    web_ucp_rx = rx;
    return 1;
}
/* firmware ucp_exit_locked: voice reset, PA7 release, VM socket close, UMX
 * stop, free context/rx, return a borrowed client, restore the saved baud. */
static void web_ucp_exit(void){
    web_voice_reset();
    web_ucp_pa7_driving_low = 0u;
    web_ucp_pa7_sampled = 0u;
    web_umx_stop();
    if(web_ucp_ctx){
        coproc_ctx_free(web_ucp_ctx);
        free(web_ucp_ctx);
        web_ucp_ctx = NULL;
    }
    if(web_ucp_borrowed){
        web_endpoint_return_client();
        web_ucp_borrowed = 0u;
    }
    if(web_ucp_rx){
        free(web_ucp_rx);
        web_ucp_rx = NULL;
    }
    web_coproc = 0u;
    web_gate_fifo = 0u;
    web_ucp_pa7_prev = 1;
    if(web_ucp_saved_valid){
        web_ucp_saved_valid = 0u;
        /* ucp_exit_locked -> un_uart_switch_baud: guard, then switch. */
        web_esp_switch_baud(web_ucp_saved_baud, cu_uzenet_switch_guard_us(web_esp_cur_baud()));
    }
    web_heap_used = 0u;
    web_heap_limit = 0u;
    if(web_ucp_stopped_wifi) web_esp_wifi_start(); /* esp_wifi_start() */
    web_ucp_stopped_wifi = 0u;
}
/* PA7 session exit (un_exit_locked -> ucp_exit_locked). */
void web_coproc_session_exit(void){
    web_ucp_exit();
    web_session_no_link = 0u;
}
/* firmware ucp_send_raw. In a PA7 session the frame joins the session
 * output; standalone bytes queue for the AVR (PA7 FLOW gating is applied
 * where they are delivered, see web_ucp_gate_ok). */
static void web_ucp_send_raw(const uint8_t *bytes, uint16_t len){
    if(web_session_active() && !web_coproc){
        for(uint16_t i = 0u; i < len; i++) web_endpoint_coproc_put(bytes[i]);
        return;
    }
    for(uint16_t i = 0u; i < len; i++) web_uart_push_nodrop(bytes[i]);
}
static void web_ucp_send_raw_cb(void *user, const uint8_t *bytes, uint16_t len){
    (void)user;
    web_ucp_send_raw(bytes, len);
}
/* firmware ucp_send_frame. */
static void web_ucp_send(void *user, uint8_t opcode, uint8_t seq, const void *payload, uint16_t len){
    (void)user;
    static uint8_t frame[COPROC_MAX_FRAME_BYTES];
    uint16_t n;
    if(web_ucp_rx && web_ucp_rx->hdr.magic == COPROC_SYNC_SHORT && len <= 255u){
        n = coproc_encode_short(opcode, payload, (uint8_t)len, frame, (uint16_t)sizeof(frame));
    }else{
        uint8_t flags = (uint8_t)(web_ucp_reply_flags & COPROC_FLAG_NO_CRC);
        n = coproc_encode_frame(opcode, seq, flags, payload, len, frame, (uint16_t)sizeof(frame));
    }
    if(n) web_ucp_send_raw(frame, n);
}
/* PA7 FLOW + TX_GATE (standalone): un_uart_tx_bytes writes <=8-byte chunks
 * only while PA7 is LOW (AVR ready) and the TX FIFO holds <=4 bytes, so at
 * most ~12 bytes stay in flight after PA7 rises. Keep-sane, as native
 * cu_esp_coproc.inc: the firmware waits forever while PA7 stays high (its
 * 40 ms bound loops back); here a chunk is released after 40 ms so a guest
 * that leaves PA7 floating cannot hang the link. */
static auint web_gate_pause_start;
static int web_ucp_gate_ok(void){
    if(!(web_ucp_ctx && web_ucp_ctx->pa7_mode == COPROC_PA7_FLOW &&
         (web_ucp_ctx->pa7_flags & COPROC_PA7_FLAG_TX_GATE))){
        web_gate_fifo = 0u;
        web_gate_pause_start = 0u;
        return 1;
    }
    {
        int ready = web_low;
        if(!ready && web_gate_fifo == 0u && web_out_total()){
            if(web_gate_pause_start == 0u) web_gate_pause_start = web_now_cycle ? web_now_cycle : 1u;
            if(WRAP32(web_now_cycle - web_gate_pause_start) >= 1145454u) ready = 1;
        }
        if(ready) web_gate_pause_start = 0u;
        if(!ready) return web_gate_fifo > 0u;
    }
    if(web_gate_fifo <= 4u){
        unsigned queued = web_out_total();
        unsigned add = queued > web_gate_fifo ? queued - web_gate_fifo : 0u;
        if(add > 8u) add = 8u;
        web_gate_fifo += add;
    }
    return web_gate_fifo > 0u;
}
/* firmware ucp_pa7_poll_locked: once per worker pass (~1 ms), standalone or
 * from the PA7 session worker. IRQ_OUT drives PA7 low; other non-FLOW modes
 * execute programmed edge actions. */
static void web_ucp_pa7_poll(void){
    if(!web_ucp_ctx){ web_ucp_pa7_driving_low = 0u; return; }
    if(!web_coproc && !web_session_active()) return;
    if(web_ucp_ctx->pa7_mode == COPROC_PA7_FLOW){ web_ucp_pa7_driving_low = 0u; return; }
    if(web_ucp_pa7_sampled && web_ucp_pa7_sample_ms == web_now_ms) return;
    web_ucp_pa7_sampled = 1u;
    web_ucp_pa7_sample_ms = web_now_ms;
    if(web_ucp_ctx->pa7_mode == COPROC_PA7_IRQ_OUT){
        web_ucp_pa7_driving_low = web_ucp_ctx->pa7_irq_low ? 1u : 0u;
        return;
    }
    web_ucp_pa7_driving_low = 0u;
    int cur = web_low ? 0 : 1;
    if(cur != web_ucp_pa7_prev){
        web_ucp_pa7_prev = cur;
        (void)coproc_pa7_edge_exec(web_ucp_ctx, cur, web_ucp_send_raw_cb, web_ucp_send);
        if(web_ucp_ctx && web_ucp_ctx->exit_requested) web_ucp_exit();
    }
}
static int web_ucp_dispatch(void){
    web_ucp_reply_flags = web_ucp_rx->hdr.flags;
    coproc_handle_packet(web_ucp_ctx, &web_ucp_rx->hdr,
                         web_ucp_rx->buf + COPROC_HDR_SIZE, web_ucp_send);
    if(web_ucp_ctx && web_ucp_ctx->exit_requested){ web_ucp_exit(); return 1; }
    return 0;
}
static void web_ucp_send_open_oom(uint8_t seq, int short_ack){
    if(short_ack){
        uint8_t sh[4] = { COPROC_SYNC_SHORT, COPROC_RSP_ERROR, 1u, (uint8_t)COPROC_ERR_ARENA_OOM };
        web_ucp_send_raw(sh, sizeof(sh));
        return;
    }
    coproc_rsp_error_t err = { COPROC_ERR_ARENA_OOM, COPROC_CMD_PING, 0u };
    web_ucp_reply_flags = 0u;
    web_ucp_send(NULL, COPROC_RSP_ERROR, seq, &err, (uint16_t)sizeof(err));
}
/* firmware ucp_try_binary_open_locked. */
static void web_ucp_try_binary_open(const uint8_t *frame){
    coproc_hdr_t hdr;
    memcpy(&hdr, frame, COPROC_HDR_SIZE);
    uint32_t baud = 0u;
    uint8_t  oflags = 0u;
    uint16_t raw_arena = 0u;
    if(hdr.length == sizeof(coproc_cmd_ping_open_t)){
        coproc_cmd_ping_open_t op;
        memcpy(&op, frame + COPROC_HDR_SIZE, sizeof(op));
        baud = op.baud;
        raw_arena = op.arena_bytes;
        oflags = op.flags;
    }
    int offline_max = (oflags & COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM) != 0u;
    int borrow_net  = (oflags & COPROC_OPEN_FLAG_BORROW_NET) != 0u;
    int auto_borrow = (oflags & COPROC_OPEN_FLAG_AUTO_BORROW) != 0u;
    int short_ack   = (oflags & COPROC_OPEN_FLAG_SHORT_ACK) != 0u;
    uint8_t mem_req = offline_max ? 2u : (borrow_net ? 1u : 0u);
    int ok = 0;
    if(oflags & COPROC_OPEN_FLAG_ARENA_RANGE){
        uint32_t min_b = (uint32_t)(raw_arena & 0xFFu) * 1024u;
        uint32_t max_b = (uint32_t)((raw_arena >> 8) & 0xFFu) * 1024u;
        if(min_b < 1024u) min_b = 1024u;
        if(max_b < min_b) max_b = min_b;
        if(mem_req){
            uint32_t cap = (mem_req == 2u) ? 49152u : 32768u;
            uint32_t try_b = (mem_req == 2u) ? (max_b > cap ? cap : max_b) : min_b;
            for(;;){
                if(web_ucp_ensure(try_b, mem_req)){ ok = 1; break; }
                if(try_b <= min_b) break;
                try_b = (try_b > min_b + 2048u) ? (try_b - 2048u) : min_b;
            }
        }else{
            uint32_t try_b = max_b > 30720u ? 30720u : max_b;
            for(;;){
                if(web_ucp_ensure(try_b, 0u)){ ok = 1; break; }
                if(try_b <= min_b) break;
                try_b = (try_b > min_b + 2048u) ? (try_b - 2048u) : min_b;
            }
            if(!ok && auto_borrow) ok = web_ucp_ensure(min_b, 1u);
        }
    }else{
        uint32_t arena_req = WEB_COPROC_ARENA_BYTES;
        if(raw_arena == 0xFFFFu) arena_req = 65536u;
        else if(raw_arena > 0u) arena_req = raw_arena;
        if(arena_req < 1024u) arena_req = 1024u;
        if(mem_req){
            uint32_t cap = (mem_req == 2u) ? 49152u : 65536u;
            if(arena_req > cap) arena_req = cap;
            ok = web_ucp_ensure(arena_req, mem_req);
        }else if(arena_req <= 32768u){
            ok = web_ucp_ensure(arena_req, 0u);
            if(!ok && auto_borrow) ok = web_ucp_ensure(arena_req, 1u);
        }else if(auto_borrow){
            ok = web_ucp_ensure(arena_req, 1u);
        }
    }
    if(!ok){
        web_ucp_send_open_oom(hdr.seq, short_ack);
        return;
    }
    web_coproc = 1u;
    web_ucp_reply_flags = hdr.flags;
    web_uart_last_rx_ms = web_now_ms;
    if(short_ack){
        uint8_t sh[3] = { COPROC_SYNC_SHORT, COPROC_RSP_PONG, 0u };
        web_ucp_send_raw(sh, sizeof(sh));
    }else{
        coproc_handle_packet(web_ucp_ctx, &hdr, frame + COPROC_HDR_SIZE, web_ucp_send);
    }
    if(baud > 0u){
        web_ucp_saved_baud = web_esp_baud;
        web_ucp_saved_valid = 1u;
        web_esp_switch_baud(baud, cu_uzenet_coproc_settle_us(web_esp_cur_baud())); /* after the PONG */
    }
}
/* firmware ucp_probe_eligible(): idle AT input only -- not in a PA7
 * session, coprocessor mode or transparent passthrough (the browser has no
 * UzeNet capture or boot-stream/BL6 owner). */
static int web_ucp_probe_eligible(void){
    int transparent = web_radio && web_connected && web_passthrough;
    return web_has(CU_UN_FEAT_COPROC) && !web_session_active() && !web_coproc && !transparent;
}
static void web_idle_byte(uint8 val);
/* ucp_probe_flush_pass: held bytes go back to the AT path, in order. */
static void web_ucp_probe_flush(void){
    uint8_t held[sizeof(web_ucp_probe)];
    uint8_t n = web_ucp_probe_pos;
    if(!n) return;
    memcpy(held, web_ucp_probe, n);
    web_ucp_probe_pos = 0u;
    for(uint8_t i = 0u; i < n; i++) web_idle_byte(held[i]);
}
/* firmware ucp_probe_byte: true when the byte was consumed. */
static int web_ucp_probe_byte(uint8_t b){
    if(!web_ucp_probe_eligible()){
        if(web_ucp_probe_pos) web_ucp_probe_flush();
        return 0;
    }
    web_ucp_probe_last_ms = web_now_ms;
    if(web_ucp_probe_pos == 0u){
        if(b != COPROC_SYNC_MAGIC) return 0;
        web_ucp_probe[0] = b;
        web_ucp_probe_pos = 1u;
        return 1;
    }
    int ok = 1;
    if(web_ucp_probe_pos == 1u && b != COPROC_CMD_PING) ok = 0;
    else if(web_ucp_probe_pos == 3u && (b & COPROC_FLAG_NO_CRC) != 0u) ok = 0;
    else if(web_ucp_probe_pos == 4u && b != 0u && b != sizeof(coproc_cmd_ping_open_t)) ok = 0;
    else if(web_ucp_probe_pos == 5u && b != 0u) ok = 0;
    if(!ok){
        web_ucp_probe_flush();
        if(b == COPROC_SYNC_MAGIC){
            web_ucp_probe[0] = b;
            web_ucp_probe_pos = 1u;
            return 1;
        }
        return 0; /* delivered right after the replayed prefix */
    }
    web_ucp_probe[web_ucp_probe_pos++] = b;
    if(web_ucp_probe_pos >= 6u){
        uint8_t need = (uint8_t)(7u + web_ucp_probe[4]); /* 7 or 15 */
        if(web_ucp_probe_pos == need){
            uint8_t want_crc = coproc_crc8(web_ucp_probe, (size_t)(need - 1u));
            if(b == want_crc){
                uint8_t frame[sizeof(web_ucp_probe)];
                memcpy(frame, web_ucp_probe, need);
                web_ucp_probe_pos = 0u;
                web_ucp_try_binary_open(frame);
            }else{
                web_ucp_probe_flush();
            }
        }
    }
    return 1;
}
/* Worker-pass services: ucp_probe_service 40 ms flush, the 60 ms partial
 * frame reset (ucp_tick standalone / session worker), PA7 polling. */
static void web_ucp_service(void){
    web_baud_service();
    if(web_coproc) web_sample_uart_hw(); /* standalone ucp_tick */
    if(web_ucp_probe_pos && (!web_ucp_probe_eligible() || (uint32_t)(web_now_ms - web_ucp_probe_last_ms) > 40u))
        web_ucp_probe_flush();
    if(web_ucp_rx && web_ucp_rx->pos > 0u && (uint32_t)(web_now_ms - web_uart_last_rx_ms) > 60u)
        coproc_rx_reset(web_ucp_rx);
    if(web_ucp_ctx) web_ucp_pa7_poll();
}
/* Standalone coprocessor byte (firmware ucp_tick). */
static void web_ucp_byte(uint8_t v){
    if(!web_ucp_ctx || !web_ucp_rx){ web_coproc = 0u; return; }
    if(coproc_rx_feed(web_ucp_rx, v)) (void)web_ucp_dispatch();
}
/* Idle-boundary 0x7E/0xA5 mux hook for PA7 sessions (firmware ucp_mux_byte). */
int web_coproc_mux_byte(uint8_t v, unsigned idle_boundary){
    if(web_ucp_rx && web_ucp_rx->pos > 0u){
        if(coproc_rx_feed(web_ucp_rx, v)) (void)web_ucp_dispatch();
        return 1;
    }
    if(!web_has(CU_UN_FEAT_COPROC)) return 0;
    if(idle_boundary && (v == COPROC_SYNC_MAGIC || v == COPROC_SYNC_SHORT)){
        if(web_session_no_link){
            if(!web_ucp_ensure(1024u, 0u)) return 0;
        }else if(!web_ucp_ensure(WEB_COPROC_ONLINE_ARENA_BYTES, 0u) &&
                 !(WEB_COPROC_ONLINE_ARENA_BYTES > 8192u && web_ucp_ensure(8192u, 0u)) &&
                 !web_ucp_ensure(1024u, 0u)){
            return 0;
        }
        (void)coproc_rx_feed(web_ucp_rx, v);
        return 1;
    }
    return 0;
}
EMSCRIPTEN_KEEPALIVE void web_uart_unmux(unsigned enabled){
    web_ucp_exit();
    web_ucp_probe_reset();
    web_unmux_mode = enabled ? 1U : 0U;
    web_at_size = web_at_overflow = 0;
}
/* Provisioned browser connections expose only the UART bootstrap commands.
 * Wi-Fi configuration and flashing remain native-emulator features. */
static void web_at_byte(uint8 value){
    if(value=='\n'){
        web_at_line[web_at_size]=0;
        if(!web_at_overflow && !strncmp(web_at_line,"AT+UNMUX=1,",11)){
            /* Legacy browser tunnel: the page bridge opens it for UMX_IO. */
            web_unmux_mode=1;web_umx_stop();web_umx_tunnel=1u;
            web_unmux_open_js(web_at_line);
            web_at_reply("\r\nOK\r\n");

        }else if(!web_connected && !web_unmux_mode){
            /* Stay completely silent for offline non-UNMUX/non-COPROC cartridges. */
        }else if(!web_at_overflow && !strncmp(web_at_line,"AT+UNMUX=2,",11)){
            web_at_reply("\r\nOK\r\n");
        }else if(!web_at_overflow && !strcmp(web_at_line,"AT+UNMUX=0")){
            web_umx_tunnel=1u;web_umx_stop(); /* closes the page tunnel once */
            web_at_reply("\r\nOK\r\n");
        }else if(!web_at_overflow && (!strcmp(web_at_line,"AT") || !strcmp(web_at_line,"ATE0") ||
           !strcmp(web_at_line,"AT+UART_CUR=57600,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=115200,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=149148,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=223460,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=223722,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=298295,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=447443,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=894886,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=1193182,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=1789772,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=9600,8,1,0,0") ||
           (web_radio && !strcmp(web_at_line,"AT+F=3FFE"))))web_at_reply("\r\nOK\r\n");
        else if(!web_at_overflow && !strcmp(web_at_line,"AT+CIPSTAMAC?"))
            web_at_reply("\r\n+CIPSTAMAC:\"02:55:4e:4f:53:01\"\r\nOK\r\n");
        else if(!web_at_overflow && !strcmp(web_at_line,"AT+CIPSEND")){
            web_at_reply("\r\nOK\r\n>");web_passthrough=1;
        }
        else web_at_reply("\r\nERROR\r\n");
        web_at_size=web_at_overflow=0;
    }else if(value!='\r'){
        if(web_at_size<sizeof(web_at_line)-1)web_at_line[web_at_size++]=(char)value;
        else web_at_overflow=1;
        if(web_at_size==3 && !memcmp(web_at_line,"+++",3) && (web_connected || web_unmux_mode)){
            web_at_size=0;web_at_reply("\r\nOK\r\n");
        }
    }
}
/* Every byte the binary-open sniffer passes (or hands back) lands here. */
static void web_idle_byte(uint8 val){
    auint cycle=web_now_cycle;
    if(web_unmux_mode && !web_radio){web_at_byte(val);return;}
    if(web_connected && web_radio){
        if(!web_passthrough){web_at_byte(val);return;}
        if(val=='+' && (web_pluses || (uint32)(cycle-web_last_raw)>=28636360U)){
            if(++web_pluses==3){web_pluses=0;web_passthrough=0;web_at_reply("\r\nOK\r\n");}
        }else{
            while(web_pluses){web_send_byte('+');--web_pluses;}
            web_send_byte(val);
        }
        web_last_raw=cycle;return;
    }
    if(web_connected){
        /* Connect online already authenticated the browser transport. Reply to
         * the ordinary Room link probe before PA7 game entry, and keep this
         * binary byte out of the AT line buffer. Game frames and Radio retain
         * their existing byte paths. */
        if(web_phase<3 && !web_at_size && val==0x37){web_uart_push_nodrop(0x38);return;}
        web_send_byte(val);
        if(web_phase==3)web_endpoint_byte(val);else web_at_byte(val);
    }else if(!web_radio){
        if((web_at_size || val=='A') && (val=='\n' || val=='\r' || (val>=0x20 && val<=0x7E))) web_at_byte(val);
    }
}
void cu_esp_uzebox_write(uint8 val,auint cycle){
    web_clock(cycle);
    web_ucp_service();
    web_tx_at=WRAP32(cycle+web_uart_byte_cycles());
    if(web_baud_mismatch())val=web_garble(val);
    /* The ESP's 128-byte RX FIFO: lost if full while its ISR is late/masked. */
    if(!cu_esp_uart_rx_byte(&web_esp_rx, web_tx_at, web_uart_byte_cycles(), 1)) return;
    web_uart_last_rx_ms=web_now_ms;
    if(web_coproc){web_ucp_byte(val);return;}
    if(web_ucp_probe_byte(val))return;
    web_idle_byte(val);
}
static unsigned web_rx_ready(void){
    if(web_coproc) return (unsigned)web_ucp_gate_ok();
    if(web_radio || web_unmux_mode) return 1u;
    return web_phase<2 || (web_phase==3 && web_low);
}
static int web_rx_strict(void){ return web_coproc || web_session_active(); }
/* One ESP byte has left the ESP and shifted in at the AVR. */
static uint8 web_rx_take(void){
    uint8 v=web_rx[web_rx_tail];web_rx_tail=(web_rx_tail+1)&4095;
    web_spill_refill();
    if(web_gate_fifo)web_gate_fifo--;
    if(web_baud_mismatch())v=web_garble(v);
    web_baud_byte_sent();
    if(web_connected && !web_radio && !web_unmux_mode)web_endpoint_uart_delivered();
    return v;
}
/* Bytes keep arriving one frame apart whether or not the guest reads them. */
static void web_avr_rx_service(auint cycle){
    auint fc=web_uart_byte_cycles(),bc=fc/10u?fc/10u:1u;
    for(;;){
        if(!web_rx_wait){
            if(web_rx_head==web_rx_tail || web_baud_settling || !web_rx_ready()) return;
            web_rx_at=WRAP32(cycle+fc);web_rx_wait=1;
        }
        /* A 3rd byte stalled in the shift register is lost at the next
         * byte's start bit, and DOR0 latches. */
        if(web_avr_shift_valid && (sint32)(cycle-WRAP32(web_rx_at-fc+bc))>=0){
            web_avr_shift_valid=0u;web_avr_dor=1u;
        }
        if((sint32)(cycle-web_rx_at)<0) return;
        uint8 v=web_rx_take();
        if(web_avr_n<2u) web_avr_fifo[web_avr_n++]=v;
        else{ web_avr_shift=v; web_avr_shift_valid=1u; }
        web_rx_wait=0;
        if(web_rx_head!=web_rx_tail && !web_baud_settling && web_rx_ready()){
            web_rx_at=WRAP32(web_rx_at+fc);web_rx_wait=1;
        }
    }
}
auint cu_esp_uzebox_status(auint cycle){
    web_clock(cycle);
    web_gpio_tick(cycle);
    web_ucp_service();
    auint flags=0;
    if((sint32)(cycle-web_tx_at)>=0)flags=(1u<<UDRE0)|(1u<<TXC0);
    if(web_rx_strict()) web_avr_rx_service(cycle);
    if(web_avr_n){
        flags|=(1u<<RXC0);
        if(web_avr_dor)flags|=(1u<<DOR0);
        return flags;
    }
    if(!web_rx_strict() && web_rx_head!=web_rx_tail && !web_baud_settling){
        unsigned ready=web_rx_ready();
        if(ready){
            if(!web_rx_wait){web_rx_at=WRAP32(cycle+web_uart_byte_cycles());web_rx_wait=1;}
            if((sint32)(cycle-web_rx_at)>=0)flags|=(1u<<RXC0);
        }
    }
    return flags;
}
auint cu_esp_uzebox_read(auint cycle){
    if(!(cu_esp_uzebox_status(cycle)&(1u<<RXC0)))return 255;
    if(web_avr_n){
        /* Reading UDR0 pops the FIFO, the shift register moves up, and DOR0
         * (which belonged to this read) clears. */
        auint v=web_avr_fifo[0];web_avr_fifo[0]=web_avr_fifo[1];web_avr_n--;
        if(web_avr_shift_valid){web_avr_fifo[web_avr_n++]=web_avr_shift;web_avr_shift_valid=0u;}
        web_avr_dor=0u;
        return v;
    }
    auint value=web_rx_take();
    /* Serial reception continues while the AVR handles the previous byte.
     * Starting a whole new character here charged ISR/decoder time twice and
     * reduced 115200-baud Radio to roughly 5.7 KB/s. Keep the wire clock, with
     * at most one already-arrived character after a long CPU service delay. */
    if(web_rx_head!=web_rx_tail){
        web_rx_at=WRAP32(web_rx_at+web_uart_byte_cycles());
        if((sint32)(cycle-web_rx_at)>=(sint32)web_uart_byte_cycles())web_rx_at=cycle;
        web_rx_wait=1;
    }else web_rx_wait=0;
    return value;
}
void cu_esp_uzebox_modify(auint port,auint val,auint cycle){(void)port;(void)val;(void)cycle;}
auint cu_esp_uzebox_read_ready(auint cycle){return cu_esp_uzebox_status(cycle)&(1u<<RXC0);}
auint cu_esp_uzebox_write_ready(auint cycle){return cu_esp_uzebox_status(cycle)&((1u<<UDRE0)|(1u<<TXC0));}
void cu_esp_reset_uart(void){
    web_ucp_exit();web_ucp_probe_reset();
    web_esp_baud=0;web_baud_pending_valid=0;web_baud_settling=0;web_ucp_saved_valid=0;
    web_out_clear();web_tx_at=0;web_unmux_mode=0;web_at_size=web_at_overflow=0;
    web_avr_rx_reset();cu_esp_uart_rx_reset(&web_esp_rx);web_uart_rx_hwm=web_uart_rx_ovf=0u;
}

/* GPIO0/PA7 open-drain entry and flow control, in emulated time. */
static void web_gpio_tick(auint cycle){
    if(!web_connected || web_radio)return;
    if((uint32)(cycle-web_service_cycle)>=28636U){
        web_service_cycle=cycle;web_net_tick();web_ntp_tick();
    }
    if(web_phase==2 && (uint32)(cycle-web_edge)>=1145454U){
        /* Match the physical module's session batch at the selected baud.
         * A fixed 13-byte tail makes bounded 57600/38400 clients reject entry. */
        unsigned period=web_uart_byte_cycles();
        unsigned baud=(286363600U+period/2U)/period;
        unsigned batch=(baud+9999U)/10000U;
        if(batch<1U)batch=1U;
        if(batch>54U)batch=54U;
        web_phase=3;
        web_session_no_link=web_pin_no_link;web_pin_no_link=0;
        web_endpoint_enter(batch,baud); /* un_session_enter(): UN_ENTERED */
    }
}
/* UN_EXIT acknowledged by the session core: back to stock UART, re-arm
 * the entry trigger (firmware clears un_trigger in un_exit). */
void web_uart_session_exit(unsigned mode){
    (void)mode;
    web_phase=0;
    web_high_at=cu_avr_get_state()->cycle;
}
void web_uart_gpio(auint ddra,auint porta,auint cycle){
    unsigned low=(ddra&128) && !(porta&128);
    web_clock(cycle);
    web_gpio_tick(cycle);
    if(web_connected && !web_coproc && low!=web_low){
        /* un_trigger_sample(): >=100 ms high arms, then a 20..100 ms low
         * pulse requests entry (28.63636 MHz: 2863636 / 572727 cycles).
         * Coprocessor builds also accept the 500..900 ms no-link pulse
         * (uncp_sample: 14318180..25772724 cycles), entered with a 1 KiB
         * mux arena. */
        if(!low){
            if(web_phase==1){
                auint duration=WRAP32(cycle-web_edge);
                if(duration>=572727U && duration<=2863636U){web_phase=2;web_pin_no_link=0;}
                else if(web_has(CU_UN_FEAT_COPROC) && duration>=14318180U && duration<=25772724U){web_phase=2;web_pin_no_link=1;}
                else web_phase=0;
                web_edge=cycle;
            }
            web_high_at=cycle;
        }else if(web_phase==0 && WRAP32(cycle-web_high_at)>=2863636U){
            web_phase=1;web_edge=cycle;
        }
    }
    web_low=low;
    if(web_ucp_ctx)web_ucp_pa7_poll();
}
auint web_uart_pina(auint value,auint cycle){
    web_clock(cycle);
    web_gpio_tick(cycle);
    if(web_ucp_ctx)web_ucp_pa7_poll();
    if(!web_connected)return web_ucp_pa7_driving_low?(value&127):value;
    return (value&127)|((web_low || web_phase==2 || web_ucp_pa7_driving_low)?0:128);
}
/* un_uart_break_handler: a UART BREAK ends a PA7 session and coprocessor
 * mode (restoring its baud) and clears the binary-open sniffer. */
void web_uart_break(void){
    web_ucp_exit();
    web_ucp_probe_reset();
    web_phase = 0; web_passthrough = 0; web_pluses = 0;
    web_session_no_link = web_pin_no_link = 0;
    web_out_clear();
    web_at_size = web_at_overflow = 0;
}
void web_uart_reset_gpio(auint ddrd,auint portd){
    unsigned low=(ddrd&8) && !(portd&8);
    if(low && !web_reset_low && web_connected && !web_unmux_mode){
        web_uart_connect(0);
        web_reset_connection();
    }
    web_reset_low=low;
}

/* Read-only local diagnostics for repeatable browser cartridge tests. */
#include "cu_ctr.h"
EMSCRIPTEN_KEEPALIVE unsigned web_uart_diagnostic(void){
    auint buttons=0;cu_ctr_getsnes_state(0,&buttons);
    return web_phase|(web_low<<4)|(buttons<<8);
}
EMSCRIPTEN_KEEPALIVE unsigned web_read_sram(unsigned address){
    return cu_avr_get_state()->sram[address&4095];
}
#include "cu_spir.h"
EMSCRIPTEN_KEEPALIVE unsigned web_read_spiram(unsigned address){
    cu_state_spir_t *state=cu_spir_get_state();
    return address<state->size?state->ram[address]:255;
}

/* Dedicated browser combined input (UzenetBrowser cartridge): pad and mouse
 * share P1's 32-bit SuperMouse32 packet; the stock UzeBus keyboard stays on
 * P2. The cartridge opts in by writing 0xB3 to GPIOR0 (iors[0x3e]); until
 * then web_browser_inputs() returns 0 and the frontend retries next frame.
 * Firmware still reads real GPIO. */
#include "cu_kbd.h"
#include "cu_mouse.h"
#include "cu_multitap.h"
#include "cu_vdev.h"
static auint web_browser_device=CU_VDEV_INVALID;
EMSCRIPTEN_KEEPALIVE int web_browser_inputs(void){
    cu_vdev_t *v;
    auint i;
    if(cu_avr_get_state()->iors[0x3e]!=0xb3)return 0;
    cu_mouse_set_enabled(0);cu_kbd_set_enabled(1);
    if(web_browser_device!=CU_VDEV_INVALID)cu_vdev_delete(web_browser_device);
    web_browser_device=cu_vdev_create(CU_VDEV_TYPE_SUPERMOUSE32,"Browser pad and mouse");
    if(web_browser_device==CU_VDEV_INVALID)return 0;
    v=cu_vdev_get_mut(web_browser_device);
    v->low16=0xc000;
    cu_vdev_set_binding(web_browser_device,0,CU_VDEV_HOST_MOUSE,0,CU_VDEV_BIND_BUTTONS|CU_VDEV_BIND_AXES);
    cu_vdev_set_binding(web_browser_device,1,CU_VDEV_HOST_GAMECONTROLLER,0,CU_VDEV_BIND_BUTTONS);
    /* Host mouse left/right land in bits 12/13 of the low word. */
    for(i=0;i<CU_VDEV_REMAP_SLOTS;i++)v->binding[0].map_low16[i]=0;
    v->binding[0].map_low16[0]=0x1000;v->binding[0].map_low16[1]=0x2000;
    cu_multitap_set_tap_present(0,0);cu_multitap_set_active_slot(0,0);
    cu_multitap_set_slot_vdev(0,0,web_browser_device);
    return 1;
}
EMSCRIPTEN_KEEPALIVE void web_browser_pad(unsigned buttons){
    cu_vdev_t *v=cu_vdev_get_mut(web_browser_device);
    if(v)v->low16=0xc000|(buttons&0x0fff);
}
EMSCRIPTEN_KEEPALIVE void web_browser_key_scan(unsigned scan){
    cu_kbd_debug_enqueue_port_byte(1,(uint8)scan);
}
