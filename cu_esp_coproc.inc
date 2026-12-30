/* Host emulator adapter for the portable Uzenet coprocessor.
 * Included by cu_esp_uzenet.c; shares the exact same third_party/uzenet
 * implementation as the ESP8266/ESP32-C3 firmware.
 * Reuses UzeNet PA7 networking via idle-boundary 0x7E/0xA5 UART muxing.
 *
 * Includes a rough emulator-only ESP8266 (160 MHz) -> ATmega644 (28.64 MHz)
 * cycle timing model calibrated from real Xtensa LX106 -Os compilation so
 * guest ROMs cannot rely on instantaneous 0-cycle coprocessor replies. */
#include "third_party/uzenet/include/uzenet_coproc.h"
#if defined(ENABLE_REMOTE_ROMS_LIBCURL) && !defined(__EMSCRIPTEN__)
#include <curl/curl.h>
#endif
#if !defined(__EMSCRIPTEN__)
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET ucp_sock_t;
#define UCP_INVALID_SOCK INVALID_SOCKET
#define ucp_sock_close(s) closesocket(s)
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
typedef int ucp_sock_t;
#define UCP_INVALID_SOCK (-1)
#define ucp_sock_close(s) close(s)
#endif
#endif

#define CU_COPROC_ARENA_BYTES        65536u
#define CU_COPROC_DEFAULT_ARENA_BYTES 16384u /* firmware UN_COPROC_ARENA_BYTES */
#define CU_COPROC_ONLINE_ARENA_BYTES 10496u /* firmware UN_COPROC_ONLINE_ARENA_BYTES; falls back to 8 KiB, then 1 KiB */
#define CU_COPROC_ONLINE_HEAP_LIMIT  31744u /* Matches real ESP8266 Build #29 ~31 KiB free DRAM in PA7 online mode */
#define CU_COPROC_ESP8266_HEAP_LIMIT 29696u /* Matches real ESP8266 ~29 KiB free DRAM in standalone binary PING */
#define CU_COPROC_ESP8266_OFFLINE_HEAP_LIMIT 51200u /* Matches real ESP8266 ~50 KiB free DRAM with Wi-Fi stopped (mem_mode=2) */
#define CU_COPROC_CTX_RX_ESP_BYTES   2816u  /* Approximate 32-bit ESP8266 sizeof(ctx)+sizeof(rx) overhead */
#define CU_COPROC_FLASH_BYTES        (1984u * 1024u) /* Matches 4 MiB ESP8266 [0x200000..0x3F0000) */
#define CU_COPROC_ESP_MHZ            160u

static bool          ucp_active;      /* true only in standalone binary PING mode */
static coproc_ctx_t *ucp_ctx;
static coproc_rx_t  *ucp_rx;
static uint32_t      ucp_rng_state = 0x9E3779B9u;
static uint8_t       ucp_reply_flags;
static uint32_t      ucp_saved_baud;
static uint8_t       ucp_probe_buf[16];
static uint8_t       ucp_probe_pos;
extern int           cu_esp_at_build_id(uint32 *build);
static int           ucp_pa7_prev = 1;
static bool          ucp_borrowed_client;
static bool          ucp_stopped_wifi;
static size_t        ucp_heap_used;
static size_t        ucp_heap_limit;  /* 0 = unlimited (standalone), >0 = simulated ESP8266 DRAM cap */
static uint32_t      ucp_sim_us;
static uint32_t      ucp_last_rx_ms;

static void ucp_note_heap(void); /* cu_esp_coproc_svc.inc */
static void *ucp_host_alloc(void *user, size_t n) {
    (void)user;
    if (n == 0u) return NULL;
    if (ucp_heap_limit > 0u && (n > ucp_heap_limit || ucp_heap_used + n > ucp_heap_limit)) {
        DIAGNOSTIC(DIAG_ESP_LEAK, 3U);
        return NULL;
    }
    size_t *hdr = (size_t *)malloc(sizeof(size_t) + n);
    if (!hdr) return NULL;
    *hdr = n;
    ucp_heap_used += n;
    ucp_note_heap();
    return (void *)(hdr + 1);
}

static void ucp_host_free(void *user, void *p) {
    (void)user;
    if (!p) return;
    size_t *hdr = ((size_t *)p) - 1;
    size_t n = *hdr;
    if (ucp_heap_used >= n) ucp_heap_used -= n;
    else ucp_heap_used = 0u;
    free(hdr);
}

/* Deferred reply FIFO for rough simulated ESP8266 execution latency.
 * The firmware (ucp_send_frame -> ucp_send_raw) never drops a reply: each one
 * is appended to un_tx or written through the PA7 gate in order, and a raw
 * PA7 burst (ucp_send_raw_cb) takes the same path. Entries queue here with
 * their own ready time and drain strictly in order. A zero-length entry is a
 * deferred baud switch (ucp_set_baud: un_uart_switch_baud drains TX first).
 *
 * ucp_send_frame blocks while the AVR holds the PA7 gate, so the ESP stops
 * reading UART RX. The emulator models that backpressure: once the queue
 * reaches the depth below, further coprocessor RX bytes wait (ucp_rx_hold, or
 * un_rx inside a PA7 session) until it drains. A single request that emits
 * more replies than that (EXEC_CHAIN) still queues them all. */
#define UCP_TXQ_FRAMES 16u
#define UCP_TXQ_BYTES  (COPROC_MAX_FRAME_BYTES * 4u)
typedef struct {
    uint32_t end;    /* end offset of the entry in ucp_tx_q */
    uint32_t ready;  /* AVR cycle the entry may start leaving */
    uint32_t baud;   /* zero-length entry: baud to switch to once TX drained */
} ucp_txq_ent_t;
static uint8_t      *ucp_tx_q;
static uint32_t      ucp_tx_q_cap;
static uint32_t      ucp_tx_q_len;      /* bytes queued (all entries) */
static uint32_t      ucp_tx_q_pos;      /* bytes of the head entry already sent */
static ucp_txq_ent_t *ucp_txq;
static uint32_t      ucp_txq_cap;
static uint32_t      ucp_txq_n;
static uint32_t      ucp_ready_at_cycle; /* latest ready cycle in the queue */
static uint32_t      ucp_tx_pause_start;
static uint32_t      ucp_svc_blocking_us; /* host time the last service hook blocked (cu_esp_coproc_svc.inc) */
static uint32_t      ucp_async_ready_at_cycle;
static bool          ucp_tx_pending;    /* ucp_txq_n != 0 */
/* A queued baud switch whose TX has drained: the ESP is inside
 * un_uart_switch_baud until this AVR cycle (cu_uzenet_coproc_settle_us). */
static bool          ucp_baud_settling;
static uint32_t      ucp_baud_settle_at;

static void ucp_txq_clear(void) {
    free(ucp_tx_q); ucp_tx_q = NULL; ucp_tx_q_cap = 0u;
    free(ucp_txq); ucp_txq = NULL; ucp_txq_cap = 0u;
    ucp_tx_q_len = ucp_tx_q_pos = 0u;
    ucp_txq_n = 0u;
    ucp_tx_pending = false;
    ucp_tx_pause_start = 0u;
    ucp_baud_settling = false;
}

/* Drop the fully sent head entry and shift the rest down. */
static void ucp_txq_pop(void) {
    uint32_t end = ucp_txq[0].end;
    memmove(ucp_tx_q, ucp_tx_q + end, ucp_tx_q_len - end);
    ucp_tx_q_len -= end;
    for (uint32_t i = 1; i < ucp_txq_n; i++) {
        ucp_txq[i - 1u] = ucp_txq[i];
        ucp_txq[i - 1u].end -= end;
    }
    ucp_txq_n--;
    ucp_tx_q_pos = 0u;
    ucp_tx_pause_start = 0u;
    ucp_tx_pending = ucp_txq_n != 0u;
}

/* Append one entry (bytes, or a baud switch when n == 0). */
static void ucp_txq_push(const uint8_t *bytes, uint32_t n, uint32_t ready, uint32_t baud) {
    if (ucp_txq_n == ucp_txq_cap) {
        uint32_t cap = ucp_txq_cap ? ucp_txq_cap * 2u : UCP_TXQ_FRAMES;
        ucp_txq_ent_t *q = (ucp_txq_ent_t *)realloc(ucp_txq, cap * sizeof(*q));
        if (!q) { if (n) un_raw_write(bytes, n); return; }
        ucp_txq = q; ucp_txq_cap = cap;
    }
    if (ucp_tx_q_len + n > ucp_tx_q_cap) {
        uint32_t cap = ucp_tx_q_cap ? ucp_tx_q_cap : UCP_TXQ_BYTES;
        while (cap < ucp_tx_q_len + n) cap *= 2u;
        uint8_t *q = (uint8_t *)realloc(ucp_tx_q, cap);
        if (!q) { if (n) un_raw_write(bytes, n); return; }
        ucp_tx_q = q; ucp_tx_q_cap = cap;
    }
    if (n) memcpy(ucp_tx_q + ucp_tx_q_len, bytes, n);
    ucp_tx_q_len += n;
    ucp_txq[ucp_txq_n].end = ucp_tx_q_len;
    ucp_txq[ucp_txq_n].ready = ready;
    ucp_txq[ucp_txq_n].baud = baud;
    if (!ucp_tx_pending || (int32_t)(ready - ucp_ready_at_cycle) > 0) ucp_ready_at_cycle = ready;
    ucp_txq_n++;
    ucp_tx_pending = true;
}

/* The ESP is blocked in ucp_send_frame: stop reading coprocessor input. */
static bool ucp_txq_full(void) {
    return ucp_txq_n >= UCP_TXQ_FRAMES || ucp_tx_q_len + COPROC_MAX_FRAME_BYTES > UCP_TXQ_BYTES;
}

/* Baud the UART will run at once every queued switch has happened. */
static uint32_t ucp_scheduled_baud(void) {
    for (uint32_t i = ucp_txq_n; i-- > 0u;) {
        uint32_t len = ucp_txq[i].end - (i ? ucp_txq[i - 1u].end : 0u);
        if (!len && ucp_txq[i].baud) return ucp_txq[i].baud;
    }
    cu_state_esp_t *es = cu_esp_get_state();
    return es ? (uint32_t)es->baud_rate : 0u;
}

/* Coprocessor RX that arrived while the ESP could not read it (reply queue
 * full, or EXIT requested and not yet torn down). It stays in order, as in the
 * ESP-AT UART RX buffer, and an ESP-sized buffer overflows like the UART. */
/* ESP-AT UART RX ring (1024 B, stock driver and un_uart0_fast.S alike) plus
 * the 128-byte hardware FIFO behind it: beyond that the bytes are lost. */
static uint8_t       ucp_rx_hold[1024u + 128u];
static uint32_t      ucp_rx_hold_n, ucp_rx_hold_pos;
static bool          ucp_rx_draining;
static bool ucp_host_rx_blocked(void);
static bool ucp_rx_held(void) { return ucp_rx_hold_pos < ucp_rx_hold_n; }
static void ucp_rx_hold_byte(uint8_t b) {
    if (ucp_rx_hold_pos == ucp_rx_hold_n) ucp_rx_hold_pos = ucp_rx_hold_n = 0u;
    if (ucp_rx_hold_n < sizeof(ucp_rx_hold)) ucp_rx_hold[ucp_rx_hold_n++] = b;
}
static uint32_t      ucp_last_cycle;
static uint32_t      ucp_last_esp_cycles;
static uint32_t      ucp_last_apu_us;
static uint32_t      ucp_last_rx_delay_us;

/* Shadow APU configuration tracked from APU_CONFIG / APU_WRITE so the timing
 * estimator reflects real Xtensa LX106 (160 MHz -Os) synth + encoder workload
 * without touching pinned third_party/uzenet sources. */
typedef struct {
    uint8_t  configured;
    uint8_t  num_voices;
    uint8_t  flags;
    uint8_t  filt_mode;
    uint8_t  echo_en;
    uint8_t  echo_half;
    uint8_t  out_fmt;
    uint32_t out_rate;
    uint32_t synth_rate;
    uint8_t  v_src[32];
    uint8_t  v_interp[32];
} ucp_apu_timing_t;
static ucp_apu_timing_t ucp_apu;

/* Optional deterministic ESP8266 stress controls (env vars or SERIAL_SET). */
static uint32_t ucp_cfg_apu_extra_us;
static uint32_t ucp_cfg_stall_every_ms;
static uint32_t ucp_cfg_stall_us;
static uint32_t ucp_cfg_drop_tx_bytes;
static uint32_t ucp_next_stall_ms;
static bool     ucp_cfg_loaded;

static uint32_t ucp_env_u32(const char *name, uint32_t max_val) {
    const char *s = getenv(name);
    if (!s || !*s) return 0u;
    char *e = NULL;
    long v = strtol(s, &e, 10);
    if (!e || *e || v < 0) return 0u;
    return ((uint32_t)v > max_val) ? max_val : (uint32_t)v;
}

static void ucp_timing_ensure_loaded(void) {
    if (ucp_cfg_loaded) return;
    ucp_cfg_loaded = true;
    ucp_cfg_apu_extra_us   = ucp_env_u32("CUZEBOX_COPROC_APU_EXTRA_US", 50000u);
    ucp_cfg_stall_every_ms = ucp_env_u32("CUZEBOX_COPROC_STALL_EVERY_MS", 60000u);
    ucp_cfg_stall_us       = ucp_env_u32("CUZEBOX_COPROC_STALL_US", 50000u);
}

void cu_uzenet_coproc_timing_get(cu_uzenet_coproc_timing_t *out) {
    if (!out) return;
    ucp_timing_ensure_loaded();
    out->apu_extra_us     = ucp_cfg_apu_extra_us;
    out->stall_every_ms   = ucp_cfg_stall_every_ms;
    out->stall_us         = ucp_cfg_stall_us;
    out->drop_tx_bytes    = ucp_cfg_drop_tx_bytes;
    out->last_esp_cycles  = ucp_last_esp_cycles;
    out->last_apu_us      = ucp_last_apu_us;
    out->rx_fifo_delay_us = ucp_last_rx_delay_us;
}

void cu_uzenet_coproc_timing_set(uint32_t apu_extra_us, uint32_t stall_every_ms, uint32_t stall_us) {
    ucp_cfg_loaded = true;
    ucp_cfg_apu_extra_us   = (apu_extra_us > 50000u) ? 50000u : apu_extra_us;
    ucp_cfg_stall_every_ms = (stall_every_ms > 60000u) ? 60000u : stall_every_ms;
    ucp_cfg_stall_us       = (stall_us > 50000u) ? 50000u : stall_us;
    ucp_next_stall_ms      = (ucp_cfg_stall_every_ms > 0u) ? (un_ms + ucp_cfg_stall_every_ms) : 0u;
}

void cu_uzenet_coproc_drop_tx_bytes(uint32_t count) {
    ucp_cfg_drop_tx_bytes = (count > 64u) ? 64u : count;
}

static void ucp_host_observe_apu(const coproc_hdr_t *hdr, const uint8_t *p) {
    if (!hdr || !p) return;
    if (hdr->opcode == COPROC_CMD_APU_CONFIG && hdr->length >= sizeof(coproc_cmd_apu_config_t)) {
        coproc_cmd_apu_config_t c;
        memcpy(&c, p, sizeof(c));
        memset(&ucp_apu, 0, sizeof(ucp_apu));
        ucp_apu.configured = 1u;
        ucp_apu.num_voices = (c.num_voices == 0u) ? 4u : (c.num_voices > 32u ? 32u : c.num_voices);
        ucp_apu.flags      = c.flags;
        ucp_apu.filt_mode  = c.filt_mode;
        ucp_apu.out_fmt    = c.out_fmt;
        ucp_apu.out_rate   = c.out_rate ? c.out_rate : 15734u;
        ucp_apu.synth_rate = c.synth_rate ? c.synth_rate : ucp_apu.out_rate;
        return;
    }
    if (hdr->opcode != COPROC_CMD_APU_WRITE || !ucp_apu.configured) return;
    uint16_t pos = 0u, len = hdr->length;
    while (pos < len) {
        uint8_t op = p[pos];
        if (op == COPROC_APU_W_TRIGGER && pos + sizeof(coproc_apu_op_trigger_t) <= len) {
            coproc_apu_op_trigger_t t; memcpy(&t, p + pos, sizeof(t));
            if (t.voice < 32u) {
                ucp_apu.v_src[t.voice]    = t.src_mode;
                ucp_apu.v_interp[t.voice] = t.interp;
            }
            pos = (uint16_t)(pos + sizeof(t));
        } else if (op == COPROC_APU_W_GATE && pos + sizeof(coproc_apu_op_gate_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_gate_t));
        } else if (op == COPROC_APU_W_PITCH && pos + sizeof(coproc_apu_op_pitch_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_pitch_t));
        } else if (op == COPROC_APU_W_VOL_PAN && pos + sizeof(coproc_apu_op_vol_pan_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_vol_pan_t));
        } else if (op == COPROC_APU_W_PARAM && pos + sizeof(coproc_apu_op_param_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_param_t));
        } else if (op == COPROC_APU_W_ENV && pos + sizeof(coproc_apu_op_env_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_env_t));
        } else if (op == COPROC_APU_W_SWEEP && pos + sizeof(coproc_apu_op_sweep_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_sweep_t));
        } else if (op == COPROC_APU_W_FILTER && pos + sizeof(coproc_apu_op_filter_t) <= len) {
            coproc_apu_op_filter_t fl; memcpy(&fl, p + pos, sizeof(fl));
            ucp_apu.filt_mode = fl.filt_mode;
            pos = (uint16_t)(pos + sizeof(fl));
        } else if (op == COPROC_APU_W_MASTER && pos + sizeof(coproc_apu_op_master_t) <= len) {
            coproc_apu_op_master_t ms; memcpy(&ms, p + pos, sizeof(ms));
            ucp_apu.flags = (uint8_t)(ms.flags & (COPROC_APU_FLAG_STEREO | COPROC_APU_FLAG_SOFT_CLIP | COPROC_APU_FLAG_USE_LUT));
            pos = (uint16_t)(pos + sizeof(ms));
        } else if (op == COPROC_APU_W_MOD && pos + sizeof(coproc_apu_op_mod_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_mod_t));
        } else if (op == COPROC_APU_W_LFO && pos + sizeof(coproc_apu_op_lfo_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_lfo_t));
        } else if (op == COPROC_APU_W_ECHO && pos + sizeof(coproc_apu_op_echo_t) <= len) {
            coproc_apu_op_echo_t ec; memcpy(&ec, p + pos, sizeof(ec));
            ucp_apu.echo_en   = (ec.delay_bytes > 0u && (ec.flags & COPROC_APU_ECHO_ENABLE)) ? 1u : 0u;
            ucp_apu.echo_half = (ec.flags & COPROC_APU_ECHO_HALF_RATE) ? 1u : 0u;
            pos = (uint16_t)(pos + sizeof(ec));
        } else if (op == COPROC_APU_W_PIN_CFG && pos + sizeof(coproc_apu_op_pin_cfg_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_pin_cfg_t));
        } else if (op == COPROC_APU_W_PIN_EDGE && pos + sizeof(coproc_apu_op_pin_edge_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_pin_edge_t));
        } else if (op == COPROC_APU_W_PIN_BATCH && pos + sizeof(coproc_apu_op_pin_batch_t) <= len) {
            coproc_apu_op_pin_batch_t pb; memcpy(&pb, p + pos, sizeof(pb));
            uint16_t need = (uint16_t)(sizeof(pb) + (uint16_t)pb.count * sizeof(coproc_apu_pin_batch_entry_t));
            if (pos + need > len) break;
            pos = (uint16_t)(pos + need);
        } else if (op == COPROC_APU_W_PIN_PATTERN && pos + sizeof(coproc_apu_op_pin_pattern_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_pin_pattern_t));
        } else if (op == COPROC_APU_W_STREAM_CFG && pos + sizeof(coproc_apu_op_stream_cfg_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_stream_cfg_t));
        } else if (op == COPROC_APU_W_MOD_LOAD && pos + sizeof(coproc_apu_op_mod_load_t) <= len) {
            coproc_apu_op_mod_load_t ml; memcpy(&ml, p + pos, sizeof(ml));
            if (!(ml.flags & COPROC_APU_MOD_FLAG_FREE) && ml.base_voice <= 28u) {
                for (uint8_t k = 0u; k < 4u; k++) {
                    ucp_apu.v_src[ml.base_voice + k]    = COPROC_APU_SRC_BRR4;
                    ucp_apu.v_interp[ml.base_voice + k] = (ml.interp <= COPROC_APU_INTERP_GAUSS4)
                                                          ? ml.interp : COPROC_APU_INTERP_LINEAR;
                }
            }
            pos = (uint16_t)(pos + sizeof(ml));
        } else if (op == COPROC_APU_W_MOD_CTL && pos + sizeof(coproc_apu_op_mod_ctl_t) <= len) {
            pos = (uint16_t)(pos + sizeof(coproc_apu_op_mod_ctl_t));
        } else {
            break;
        }
    }
}

/* Calibrated Xtensa LX106 (160 MHz, -Os, SPI-flash IROM) cycle estimate for
 * apu_render_into(): synth loop + voice decoders/interpolation + filter/echo +
 * output block encoder (U8 / ADPCM4 / BRR4_8 / BRR4-f01). */
static uint32_t ucp_estimate_apu_cycles(uint16_t sample_count, uint8_t out_fmt, uint8_t active_mask) {
    if (sample_count == 0u) return 400u;
    uint8_t nvoices = ucp_apu.configured ? ucp_apu.num_voices : 4u;
    uint8_t stereo  = (ucp_apu.flags & COPROC_APU_FLAG_STEREO) ? 1u : 0u;
    uint32_t mult = 1u;
    if (ucp_apu.configured && ucp_apu.out_rate > 0u && ucp_apu.synth_rate > ucp_apu.out_rate) {
        mult = (ucp_apu.synth_rate + ucp_apu.out_rate - 1u) / ucp_apu.out_rate;
        if (mult > 4u) mult = 4u;
    }

    uint32_t per_synth = 85u + (stereo ? 20u : 0u);
    uint8_t v_check = (nvoices > 7u) ? 7u : nvoices;
    for (uint8_t i = 0u; i < v_check; i++) {
        if (!(active_mask & (uint8_t)(1u << i))) {
            per_synth += 18u;
            continue;
        }
        uint8_t src = ucp_apu.v_src[i];
        uint32_t vc;
        if (src == COPROC_APU_SRC_BRR4) vc = 140u;
        else if (src >= COPROC_APU_SRC_ADPCM1_PREC && src <= COPROC_APU_SRC_ADPCM4_FAST16) vc = 115u;
        else if (src == COPROC_APU_SRC_TRI_SAW) vc = 95u;
        else if (src == COPROC_APU_SRC_PCM8 || src == COPROC_APU_SRC_WAVE) vc = 70u;
        else vc = 55u;

        if (src >= COPROC_APU_SRC_PCM8 && src <= COPROC_APU_SRC_BRR4) {
            if (ucp_apu.v_interp[i] == COPROC_APU_INTERP_GAUSS4) vc += 65u;
            else if (ucp_apu.v_interp[i] == COPROC_APU_INTERP_LINEAR) vc += 25u;
        }
        vc += 40u + (stereo ? 30u : 0u);
        per_synth += vc;
    }
    if (nvoices > 7u) per_synth += (uint32_t)(nvoices - 7u) * 28u;
    if (active_mask & 0x80u) per_synth += 95u;

    if (ucp_apu.filt_mode == COPROC_APU_FILT_LP1 || ucp_apu.filt_mode == COPROC_APU_FILT_HP1)
        per_synth += 25u;
    else if (ucp_apu.filt_mode == COPROC_APU_FILT_LP1_HP1)
        per_synth += 45u;
    else if (ucp_apu.filt_mode >= COPROC_APU_FILT_SVF_LP)
        per_synth += 75u;

    if (ucp_apu.echo_en) per_synth += ucp_apu.echo_half ? 35u : 55u;

    uint32_t cyc = 600u + (uint32_t)sample_count * per_synth * mult;

    uint32_t blocks = ((uint32_t)sample_count + 15u) >> 4;
    switch (out_fmt) {
        case COPROC_APU_OUT_MONO_BRR4_8:
            /* 4-filter open-loop + 2-shift closed-loop search per 16-sample block */
            cyc += blocks * (active_mask ? 6200u : 2500u);
            break;
        case COPROC_APU_OUT_MONO_BRR4:
            /* BRR4-f01: software division (/ step) inside inner quantizer loop on LX106 */
            cyc += blocks * (active_mask ? 11500u : 3200u);
            break;
        case COPROC_APU_OUT_MONO_ADPCM4_FAST16:
            cyc += (uint32_t)sample_count * 280u;
            break;
        case COPROC_APU_OUT_MONO_ADPCM2_FAST16:
            cyc += (uint32_t)sample_count * 110u;
            break;
        case COPROC_APU_OUT_NONE:
            break;
        default:
            cyc += (uint32_t)sample_count * 15u;
            break;
    }

    ucp_timing_ensure_loaded();
    if (ucp_cfg_apu_extra_us > 0u) {
        cyc += ucp_cfg_apu_extra_us * CU_COPROC_ESP_MHZ;
    }
    return cyc;
}

static uint32_t ucp_esp_to_avr_cycles(uint32_t esp_cyc) {
    /* 28,636,360 / 160,000,000 ≈ 183 / 1024 (rounded up, min 8 AVR cyc) */
    uint32_t avr = (uint32_t)(((uint64_t)esp_cyc * 183u + 1023u) >> 10);
    return avr < 8u ? 8u : avr;
}

static uint32_t ucp_estimate_esp_cycles(const coproc_hdr_t *req, uint8_t rsp_op,
                                        const uint8_t *rsp_data, uint16_t rsp_len) {
    uint32_t base = COPROC_CYC_PKT_OVERHEAD;
    if (!(req->flags & COPROC_FLAG_NO_CRC)) {
        base += (uint32_t)(req->length + COPROC_HDR_SIZE) * COPROC_CYC_CRC8_PER_BYTE;
    }
#ifdef COPROC_MODEL_CYCLES
    /* When uzenet_coproc.c directly accumulated silicon-calibrated cycles
     * during command execution (including nested VM/FB_DRAW/FB_PRIM/CPU/APU/
     * EXEC_CHAIN/HAM4/LZ4-8/Portal/Mesh/Sphere work), consume it directly while
     * preserving APU extra-latency stress injection and telemetry. */
    if (ucp_ctx && ucp_ctx->model_esp_cycles > base) {
        uint32_t modeled = ucp_ctx->model_esp_cycles;
        /* Reset to base so multi-packet FB_READ_STREAM replies each bill their own work. */
        ucp_ctx->model_esp_cycles = base;
        if (req->opcode == COPROC_CMD_APU_RENDER ||
            req->opcode == COPROC_CMD_FRAME_SYNC ||
            req->opcode == COPROC_CMD_VOICE_APU_TICK) {
            ucp_timing_ensure_loaded();
            if (ucp_cfg_apu_extra_us > 0u) {
                modeled += ucp_cfg_apu_extra_us * CU_COPROC_ESP_MHZ;
            }
            if (req->opcode == COPROC_CMD_APU_RENDER &&
                rsp_op == COPROC_RSP_APU_PCM && rsp_len >= sizeof(coproc_rsp_apu_pcm_t)) {
                ucp_last_apu_us = (modeled > base ? modeled - base : modeled) / CU_COPROC_ESP_MHZ;
            }
        }
        return modeled;
    }
#endif
    uint32_t cyc = base;
    switch (req->opcode) {
        case COPROC_CMD_VM_STEP:
        case COPROC_CMD_VM_FIBER_STEP:
            if (rsp_op == COPROC_RSP_VM_RESULT && rsp_len >= sizeof(coproc_rsp_vm_result_t)) {
                coproc_rsp_vm_result_t vr; memcpy(&vr, rsp_data, sizeof(vr));
                cyc += (uint32_t)vr.steps_run * COPROC_CYC_VM_PER_INST;
            }
            break;
        case COPROC_CMD_CPU_STEP:
            if (rsp_op == COPROC_RSP_CPU_RESULT && rsp_len >= sizeof(coproc_rsp_cpu_result_t)) {
                coproc_rsp_cpu_result_t cr; memcpy(&cr, rsp_data, sizeof(cr));
                int slow = (ucp_ctx && (ucp_ctx->pager.mode != COPROC_PAGER_OFF ||
                            ucp_ctx->beam != NULL ||
                            (ucp_ctx->cpu_ext && ucp_ctx->cpu_ext->mem_map_enabled)));
                uint32_t mult = (cr.cpu_kind == COPROC_CPU_6502)   ? (slow ? COPROC_CYC_CPU_6502_SLOW_GC : COPROC_CYC_CPU_6502_FAST_GC)
                              : (cr.cpu_kind == COPROC_CPU_Z80)    ? (slow ? COPROC_CYC_CPU_Z80_SLOW_GC  : COPROC_CYC_CPU_Z80_FAST_GC)
                              : (cr.cpu_kind == COPROC_CPU_6809)   ? (slow ? COPROC_CYC_CPU_6809_SLOW_GC : COPROC_CYC_CPU_6809_FAST_GC)
                              : (cr.cpu_kind == COPROC_CPU_68000)  ? (slow ? COPROC_CYC_CPU_68K_SLOW_GC  : COPROC_CYC_CPU_68K_FAST_GC)
                              : (cr.cpu_kind == COPROC_CPU_CP1610) ? COPROC_CYC_CPU_CP1610_GC
                              : COPROC_CYC_CPU_6502_FAST_GC;
                cyc += cr.cycles_run * mult;
                if (cr.status == COPROC_CPU_STATUS_PAGE_MISS) cyc += COPROC_CYC_CPU_PAGE_MISS;
            }
            break;
        case COPROC_CMD_CPU_BANK_MAP:
            cyc += 200u + (uint32_t)req->length * 8u;
            break;
        case COPROC_CMD_CPU_MEM_MAP:
            cyc += 220u + (uint32_t)req->length * 6u;
            break;
        case COPROC_CMD_CPU_MEM_IO:
            cyc += 200u + (uint32_t)(req->length + rsp_len) * 10u;
            break;
        case COPROC_CMD_CPU_CTL:
            cyc += 180u + (uint32_t)(req->length + rsp_len) * 8u;
            break;
        case COPROC_CMD_CPU_IO_HOOK:
            cyc += 260u + (uint32_t)req->length * 8u;
            break;
        case COPROC_CMD_CPU_MMIO:
            cyc += 180u + (uint32_t)rsp_len * 12u;
            break;
        case COPROC_CMD_CPU_MMIO_LOG:
            cyc += 220u + (uint32_t)rsp_len * 10u;
            break;
        case COPROC_CMD_SET_BAUD:
            /* Command cost only: the drain and the measured switch latency are
             * modelled in ucp_host_flush_pending(), after the ACK has left. */
            cyc += 4800u;
            break;
        case COPROC_CMD_PA7_MODE:
        case COPROC_CMD_PA7_STAGE:
            cyc += 200u + (uint32_t)req->length * 4u;
            break;
        case COPROC_CMD_FB_DRAW:
            cyc += 600u + (uint32_t)req->length * 160u;
            break;
        case COPROC_CMD_FRAME_SYNC:
            /* Real ESP8266 dirty-row scan (~220 cyc/row) + SPAN_RLE pack (~28 cyc/B) + optional audio */
            cyc += 1200u + (uint32_t)(ucp_ctx ? ucp_ctx->fb_h : 64u) * 220u + (uint32_t)rsp_len * 28u;
            if (rsp_op == COPROC_RSP_FRAME_SYNC && rsp_len >= sizeof(coproc_rsp_frame_sync_t)) {
                coproc_rsp_frame_sync_t fs;
                memcpy(&fs, rsp_data, sizeof(fs));
                if (fs.audio_fmt != COPROC_APU_OUT_NONE && fs.audio_bytes > 0u) {
                    uint16_t est_s = fs.audio_bytes;
                    if (fs.audio_fmt == COPROC_APU_OUT_MONO_BRR4_8 || fs.audio_fmt == COPROC_APU_OUT_MONO_BRR4)
                        est_s = (uint16_t)((fs.audio_bytes / 9u) * 16u);
                    else if (fs.audio_fmt == COPROC_APU_OUT_MONO_ADPCM4_FAST16)
                        est_s = (uint16_t)(fs.audio_bytes * 2u);
                    else if (fs.audio_fmt == COPROC_APU_OUT_MONO_ADPCM2_FAST16)
                        est_s = (uint16_t)(fs.audio_bytes * 4u);
                    else if (fs.audio_fmt == COPROC_APU_OUT_STEREO_U8 || fs.audio_fmt == COPROC_APU_OUT_STEREO_S8)
                        est_s = (uint16_t)(fs.audio_bytes / 2u);
                    cyc += ucp_estimate_apu_cycles(est_s, fs.audio_fmt, fs.audio_active_mask);
                }
            }
            break;
        case COPROC_CMD_FB_SAMPLE:
            cyc += 300u + (uint32_t)rsp_len * 14u;
            break;
        case COPROC_CMD_FB_TILE_BLIT: {
            uint32_t w = ucp_ctx ? ucp_ctx->fb_w : 128u;
            uint32_t h = ucp_ctx ? ucp_ctx->fb_h : 100u;
            uint32_t px_cost = 24u, spr_c = 0u;
            if (ucp_rx && req->length >= sizeof(coproc_cmd_fb_tile_blit_t)) {
                coproc_cmd_fb_tile_blit_t tb;
                memcpy(&tb, ucp_rx->buf + COPROC_HDR_SIZE, sizeof(tb));
                if (tb.fmt == COPROC_TILE_FMT_4BPP_PLANAR) px_cost = 34u;
                spr_c = tb.spr_count;
                if (tb.line_count && tb.line_count < h) h = tb.line_count;
            }
            cyc += 600u + h * w * px_cost + h * spr_c * 12u;
            break;
        }
        case COPROC_CMD_FB_BLIT_BITMAP: {
            uint32_t w = ucp_ctx ? ucp_ctx->fb_w : 128u;
            uint32_t h = ucp_ctx ? ucp_ctx->fb_h : 100u;
            if (ucp_rx && req->length >= sizeof(coproc_cmd_fb_blit_bitmap_t)) {
                coproc_cmd_fb_blit_bitmap_t bm;
                memcpy(&bm, ucp_rx->buf + COPROC_HDR_SIZE, sizeof(bm));
                if (bm.width) w = bm.width;
                if (bm.height) h = bm.height;
            }
            cyc += 500u + w * h * 26u;
            break;
        }
        case COPROC_CMD_FB_READ_LINES:
            if (rsp_op == COPROC_RSP_FB_LINES && rsp_len >= sizeof(coproc_rsp_fb_lines_t)) {
                coproc_rsp_fb_lines_t fr; memcpy(&fr, rsp_data, sizeof(fr));
                uint32_t w = ucp_ctx ? ucp_ctx->fb_w : 64u;
                if (fr.pack_mode == COPROC_FB_PACK_BTC4 || fr.pack_mode == COPROC_FB_PACK_CCC) {
                    uint32_t blocks = (uint32_t)((w + 3u) / 4u) * (uint32_t)((fr.line_count + 3u) / 4u);
                    cyc += 300u + blocks * COPROC_CYC_BTC4_PER_BLK;
                } else if (fr.pack_mode == COPROC_FB_PACK_LZ4_8 || fr.pack_mode == COPROC_FB_PACK_DIRTY_LZ4_8) {
                    cyc += (uint32_t)fr.line_count * fr.raw_stride * COPROC_CYC_LZ4_8_ENC_PER_BYTE;
                } else {
                    uint32_t px_cost = (fr.out_fmt == COPROC_FMT_HAM4) ? COPROC_CYC_HAM4_PER_PX : COPROC_CYC_FBR_RAW_PER_PX;
                    cyc += (uint32_t)fr.line_count * w * px_cost;
                    if (fr.pack_mode == COPROC_FB_PACK_DIRTY_XOR)
                        cyc += (uint32_t)fr.line_count * fr.raw_stride * COPROC_CYC_XOR_ROW_PER_BYTE +
                               (uint32_t)rsp_len * COPROC_CYC_RLE_ENC_PER_OUT;
                    else if (fr.pack_mode == COPROC_FB_PACK_RUN4 || fr.pack_mode == COPROC_FB_PACK_DIRTY_RUN4)
                        cyc += (uint32_t)fr.line_count * w * COPROC_CYC_RUN4_ENC_PER_PX;
                    else if (fr.pack_mode != COPROC_FB_PACK_RAW)
                        cyc += (uint32_t)rsp_len * COPROC_CYC_RLE_ENC_PER_OUT;
                }
            }
            break;
        case COPROC_CMD_DECOMPRESS:
            cyc += (uint32_t)rsp_len * COPROC_CYC_LZ4_DEC_PER_BYTE + (uint32_t)req->length * COPROC_CYC_RLE_DEC_PER_BYTE;
            break;
        case COPROC_CMD_INFLATE:
            cyc += COPROC_CYC_INFLATE_BASE + (uint32_t)rsp_len * COPROC_CYC_INFLATE_PER_OUT +
                   (uint32_t)req->length * COPROC_CYC_INFLATE_PER_IN;
            break;
        case COPROC_CMD_STATE_HASH:
            cyc += (uint32_t)ucp_ctx->arena_used * COPROC_CYC_FNV1A_PER_BYTE;
            break;
        case COPROC_CMD_SPAN_WALLS:
            cyc += (uint32_t)rsp_len * 120u + 800u;
            break;
        case COPROC_CMD_FLOW_FIELD:
        case COPROC_CMD_PATHFIND:
            cyc += (uint32_t)rsp_len * 160u + 1200u;
            break;
        case COPROC_CMD_GRID_FOV:
            cyc += (uint32_t)rsp_len * 240u + 800u;
            break;
        case COPROC_CMD_XFORM_PROJECT:
        case COPROC_CMD_RAY_BATCH:
        case COPROC_CMD_COLLIDE_BATCH:
        case COPROC_CMD_MATH_BATCH:
        case COPROC_CMD_SPATIAL_SFX:
            cyc += (uint32_t)rsp_len * 28u + 400u;
            break;
        case COPROC_CMD_FLASH_LOAD:
        case COPROC_CMD_FLASH_WRITE:
        case COPROC_CMD_FLASH_SLOT:
            cyc += 60000u + (uint32_t)req->length * 16u;
            break;
        case COPROC_CMD_FW_INFO:
            cyc += 400u;
            break;
        case COPROC_CMD_FW_OTA:
            cyc += 1200u + (uint32_t)req->length * 16u;
            break;
        case COPROC_CMD_APU_RENDER:
            if (rsp_op == COPROC_RSP_APU_PCM && rsp_len >= sizeof(coproc_rsp_apu_pcm_t)) {
                coproc_rsp_apu_pcm_t ap;
                memcpy(&ap, rsp_data, sizeof(ap));
                uint32_t acyc = ucp_estimate_apu_cycles(ap.sample_count, ap.out_fmt, ap.active_mask);
                ucp_last_apu_us = acyc / CU_COPROC_ESP_MHZ;
                cyc += acyc;
            } else {
                cyc += 400u + (uint32_t)rsp_len * 32u;
            }
            break;
        case COPROC_CMD_VOICE_TICK:
            /* ~45 ESP8266 cycles/sample for ADPCM decode + multi-peer mix + encode */
            cyc += 600u + (uint32_t)(req->length + rsp_len) * 90u;
            break;
        case COPROC_CMD_VOICE_APU_TICK:
            /* Combined VOICE_TICK + optional VM_TICK + APU_RENDER */
            cyc += 1400u + (uint32_t)(req->length + rsp_len) * 90u;
            if (ucp_apu.configured && rsp_len >= sizeof(coproc_rsp_apu_pcm_t)) {
                uint16_t est_s = (uint16_t)(ucp_apu.out_rate / 60u);
                if (est_s == 0u) est_s = 262u;
                cyc += ucp_estimate_apu_cycles(est_s, ucp_apu.out_fmt, 0x0Fu);
            }
            break;
        case COPROC_CMD_VOICE_OPEN:
        case COPROC_CMD_VOICE_CLOSE:
        case COPROC_CMD_VOICE_CTRL:
        case COPROC_CMD_VOICE_DTMF:
        case COPROC_CMD_VOICE_STATUS:
        case COPROC_CMD_VOICE_CLIP:
        case COPROC_CMD_VOICE_DIAL:
            cyc += 800u;
            break;
        default:
            cyc += (uint32_t)(req->length + rsp_len) * 8u;
            break;
    }
    return cyc;
}

static uint32_t ucp_host_trng(void *user) {
    (void)user;
#ifdef ENABLE_OPENSSL
    uint32_t v = 0;
    if (RAND_bytes((unsigned char *)&v, sizeof(v)) == 1) return v;
#endif
    uint32_t x = ucp_rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    ucp_rng_state = x ? x : 0xA5A5A5A5u;
    return ucp_rng_state;
}

/* firmware ucp_send_raw_cb: a PA7 TX_ARM burst goes through ucp_send_raw like
 * any reply, so it joins the FIFO (ready now) and can never overtake one. */
static void ucp_host_raw_cb(void *user, const uint8_t *data, uint16_t len) {
    (void)user;
    if (data && len) ucp_txq_push(data, len, ucp_last_cycle, 0u);
}

/* Emit ESP->AVR bytes on the wire, optionally dropping 1 mid-packet byte when
 * COPROC_DROP_TX_BYTES fault injection is armed (simulates real-hardware DOR0/glitch). */
static void ucp_emit_wire(const uint8_t *buf, uint16_t n) {
    if (n == 0u) return;
    if (ucp_cfg_drop_tx_bytes > 0u) {
        uint16_t skip = (n > 20u) ? 16u : (uint16_t)(n >> 1);
        ucp_cfg_drop_tx_bytes--;
        if (skip > 0u) un_raw_write(buf, skip);
        if ((uint16_t)(skip + 1u) < n) un_raw_write(buf + skip + 1u, (uint16_t)(n - skip - 1u));
        return;
    }
    un_raw_write(buf, n);
}

static void ucp_host_flush_pending(uint32_t now_cycle) {
    while (ucp_tx_pending) {
        if ((int32_t)(now_cycle - ucp_txq[0].ready) < 0) return;
        uint32_t head_len = ucp_txq[0].end;
        if (head_len == 0u) {
            /* ucp_set_baud -> un_uart_switch_baud: drain TX, wait out the
             * guard plus the measured ESP-12F switch latency, then switch, and
             * a PA7 session re-derives its TX burst batch. Until then the old
             * rate stays (AVR bytes sent at the new one are garbled) and
             * nothing else leaves. */
            if (!un_output_empty()) return;
            if (!ucp_baud_settling) {
                cu_state_esp_t *es = cu_esp_get_state();
                uint32_t prev = es ? (uint32_t)es->baud_rate : 0u;
                ucp_baud_settling = true;
                ucp_baud_settle_at = now_cycle +
                    cu_uzenet_us_to_cycles(cu_uzenet_coproc_settle_us(prev));
            }
            if ((int32_t)(now_cycle - ucp_baud_settle_at) < 0) return;
            ucp_baud_settling = false;
            uint32_t b = ucp_txq[0].baud;
            ucp_txq_pop();
            if (b && cu_esp_set_baud_rate((auint)b) == 0 && un_session.active)
                un_session.tx_batch = UN_PA7_TX_BATCH_FOR_BAUD(b);
            continue;
        }
        if (un_session.active && !ucp_active && ucp_tx_q_pos == 0u) {
            /* firmware ucp_send_raw: only while a UzeNet reply is still pending
             * does a whole frame join it in un_tx (so it cannot split a 0x7E
             * frame); otherwise it is written directly. */
            if (un_ack_low) return;
            if (un_tx_used > 0u) {
                if (head_len <= (uint32_t)(sizeof(un_tx) - un_tx_used)) {
                    memcpy(un_tx + un_tx_used, ucp_tx_q, head_len);
                    un_tx_used = (uint8_t)(un_tx_used + head_len);
                    ucp_txq_pop();
                    continue;
                }
                /* Keep-sane: the firmware would write this frame directly and
                 * interleave it with the pending un_tx bytes. Wait instead. */
                return;
            }
        }
        /* firmware ucp_send_raw gate: PA7_FLOW only, always inside a PA7
         * session, else only with COPROC_PA7_FLAG_TX_GATE. Hardware PA7 VBlank
         * flow-pause matching un_uart_tx_bytes(): PA7 LOW (0) = AVR READY;
         * PA7 HIGH (1) = AVR BUSY. Emit <=8-byte chunks while PA7 is LOW,
         * pausing between chunks if PA7 rises. Keep-sane: a 40 ms per-chunk
         * timeout (the firmware waits forever) so legacy callers never hang. */
        bool pa7_gate = ucp_ctx && ucp_ctx->pa7_mode == COPROC_PA7_FLOW &&
                        (un_session.active || (ucp_ctx->pa7_flags & COPROC_PA7_FLAG_TX_GATE));
        if (pa7_gate) {
            if (un_line_high()) {
                if (ucp_tx_pause_start == 0u) ucp_tx_pause_start = now_cycle ? now_cycle : 1u;
                if ((uint32_t)(now_cycle - ucp_tx_pause_start) < 1145454u) return;
            }
            ucp_tx_pause_start = 0u;
            /* Match real ESP8266 un_esp.inc: refill <=8 B once TX FIFO drops to <=4 B
             * so wire stays continuous while PA7 is LOW and <=12 B in-flight on PA7 rise. */
            if (un_output_used() > 4u) return;
            uint32_t rem = head_len - ucp_tx_q_pos;
            uint16_t chunk = (rem > 8u) ? 8u : (uint16_t)rem;
            ucp_emit_wire(ucp_tx_q + ucp_tx_q_pos, chunk);
            ucp_tx_q_pos += chunk;
            if (ucp_tx_q_pos < head_len) return;
        } else {
            ucp_emit_wire(ucp_tx_q + ucp_tx_q_pos, (uint16_t)(head_len - ucp_tx_q_pos));
        }
        ucp_txq_pop();
    }
    if (ucp_ctx && ucp_ctx->exit_requested && un_output_empty()) {
        cu_uzenet_coproc_exit();
    }
}

static bool ucp_trace_enabled(void) {
    static int cached = -1;
    if (cached < 0) cached = (getenv("CU_COPROC_TRACE") != NULL) ? 1 : 0;
    return cached != 0;
}

static boole cu_uzenet_coproc_tx_active(void) {
    return (boole)(ucp_tx_pending && !un_line_high());
}

static void ucp_host_send(void *user, uint8_t opcode, uint8_t seq,
                          const void *data, uint16_t len) {
    (void)user;
    if (ucp_trace_enabled() && opcode == COPROC_RSP_ERROR) {
        const uint8_t *p = (const uint8_t *)data;
        fprintf(stderr, "[COPROC_TRACE] ERR req_op=0x%02X err=0x%02X cmd=0x%02X len=%u arena=%u/%u heap=%zu/%zu\n",
                ucp_rx ? ucp_rx->hdr.opcode : 0u,
                (len >= 1u && p) ? p[0] : 0u,
                (len >= 2u && p) ? p[1] : 0u,
                (unsigned)len,
                ucp_ctx ? (unsigned)ucp_ctx->arena_used : 0u,
                ucp_ctx ? (unsigned)ucp_ctx->arena_cap : 0u,
                ucp_heap_used, ucp_heap_limit);
        fflush(stderr);
    }
    uint32_t start_cyc = ucp_last_cycle;
    /* Account for ESP8266 UART0 RX FIFO timeout + RX ISR drain latency before
     * the worker task receives the final request byte (cu_esp_uart_rx.h). */
    uint32_t rx_ready = cu_esp_uart_rx_ready_cycle(&un_esp_rx, ucp_last_cycle);
    if ((int32_t)(rx_ready - start_cyc) > 0) {
        uint32_t dc = (uint32_t)(rx_ready - start_cyc);
        ucp_last_rx_delay_us = (uint32_t)(((uint64_t)dc * 1000000ull) / ESP_UZEBOX_CORE_FREQUENCY);
        start_cyc = rx_ready;
    } else {
        ucp_last_rx_delay_us = 0u;
    }
    /* The ESP works through requests one at a time: a reply queued behind an
     * earlier one cannot be ready before it. */
    if (ucp_tx_pending && (int32_t)(ucp_ready_at_cycle - start_cyc) > 0) start_cyc = ucp_ready_at_cycle;
    uint8_t frame[COPROC_MAX_FRAME_BYTES];
    uint16_t frame_n;
    if (ucp_rx && ucp_rx->hdr.magic == COPROC_SYNC_SHORT && len <= 255u) {
        frame_n = coproc_encode_short(opcode, data, (uint8_t)len, frame, sizeof(frame));
    } else {
        uint8_t flags = (uint8_t)(ucp_reply_flags & COPROC_FLAG_NO_CRC);
        frame_n = coproc_encode_frame(opcode, seq, flags, data, len, frame, sizeof(frame));
    }
    if (!frame_n) return;
    uint32_t esp_cyc = ucp_estimate_esp_cycles(&ucp_rx->hdr, opcode,
                                               (const uint8_t *)data, len);
    ucp_last_esp_cycles = esp_cyc;
    uint32_t ready = start_cyc + ucp_esp_to_avr_cycles(esp_cyc);
    /* Optional deterministic periodic Wi-Fi beacon / FreeRTOS preemption stall
     * (only while Wi-Fi is active, i.e. not stopped via mem_mode=2). */
    ucp_timing_ensure_loaded();
    if (ucp_cfg_stall_every_ms > 0u && ucp_cfg_stall_us > 0u && !ucp_stopped_wifi) {
        if (ucp_next_stall_ms == 0u) ucp_next_stall_ms = un_ms + ucp_cfg_stall_every_ms;
        if ((int32_t)(un_ms - ucp_next_stall_ms) >= 0) {
            ready += cu_uzenet_us_to_cycles(ucp_cfg_stall_us);
            do { ucp_next_stall_ms += ucp_cfg_stall_every_ms; }
            while ((int32_t)(un_ms - ucp_next_stall_ms) >= 0);
        }
    }
    if (ucp_svc_blocking_us) {
        /* NET_FETCH / LINK_TEST / ENROLL block the ESP worker on hardware
         * while the AVR keeps running: the reply leaves that much later in
         * emulated time (capped at 60 s to stay within the cycle window). */
        uint64_t us = ucp_svc_blocking_us > 60000000u ? 60000000u : ucp_svc_blocking_us;
        ready += (uint32_t)(us * (uint64_t)ESP_UZEBOX_CORE_FREQUENCY / 1000000u);
        ucp_svc_blocking_us = 0u;
    }
    if (ucp_rx && (ucp_rx->hdr.opcode == COPROC_CMD_FRAME_SYNC ||
                   ucp_rx->hdr.opcode == COPROC_CMD_ASYNC_POLL) &&
        (int32_t)(ucp_async_ready_at_cycle - ready) > 0) {
        ready = ucp_async_ready_at_cycle;
    }
    /* Never dropped and never pushed out ungated: a queue past its depth
     * only stops further RX (ucp_host_rx_blocked). */
    ucp_txq_push(frame, frame_n, ready, 0u);
}

/* firmware ucp_send_frame blocks (queue full) and EXIT tears the context down
 * before the next byte is read: either way the parser takes no more input. */
static bool ucp_host_rx_blocked(void) {
    /* ucp_baud_settling: the worker is blocked in un_uart_switch_baud; RX
     * waits in the UART buffer (already decoded at the old rate). */
    return ucp_ctx && (ucp_ctx->exit_requested || ucp_txq_full() || ucp_baud_settling);
}

static uint32_t ucp_pa7_sample_ms;
static bool ucp_pa7_sampled;
static void ucp_host_pa7_poll(void) {
    if (!ucp_ctx || ucp_ctx->pa7_mode == COPROC_PA7_FLOW) return;
    if (ucp_ctx->pa7_mode == COPROC_PA7_IRQ_OUT) return;
    /* firmware polls PA7 only from ucp_tick (standalone) or the PA7 session
     * worker, once per ~1 ms pass: sub-millisecond pulses are missed and
     * several edges inside one pass collapse into one sample. */
    if (!ucp_active && !un_session.active) return;
    if (ucp_pa7_sampled && ucp_pa7_sample_ms == un_ms) return;
    ucp_pa7_sampled = true;
    ucp_pa7_sample_ms = un_ms;
    int cur = un_line_high() ? 1 : 0;
    if (cur != ucp_pa7_prev) {
        int rising = cur;
        ucp_pa7_prev = cur;
        (void)coproc_pa7_edge_exec(ucp_ctx, rising, ucp_host_raw_cb, ucp_host_send);
    }
}

static bool ucp_host_pa7_irq_low(void) {
    /* While a deferred reply is still "executing" on simulated ESP8266,
     * hold IRQ_OUT high (busy) until ucp_ready_at_cycle arrives. */
    if (ucp_tx_pending) return false;
    /* firmware ucp_exit_locked releases PA7 (ucp_pa7_release) */
    if (!ucp_active && !un_session.active) return false;
    return ucp_ctx && ucp_ctx->pa7_mode == COPROC_PA7_IRQ_OUT && ucp_ctx->pa7_irq_low;
}

/* firmware ucp_set_baud: the core has already queued the ACK, and
 * un_uart_switch_baud waits for TX to drain, so the ACK leaves at the old
 * baud. The switch is a FIFO entry behind it; later replies use the new baud. */
static int ucp_host_set_baud(void *user, uint32_t baud) {
    (void)user;
    uint32_t target = baud;
    if (target == 0u) {
        if (!ucp_saved_baud) return 0;
        target = ucp_saved_baud;
        ucp_saved_baud = 0u;
    } else if (!ucp_saved_baud) {
        ucp_saved_baud = ucp_scheduled_baud();
    }
    ucp_txq_push(NULL, 0u, ucp_tx_pending ? ucp_ready_at_cycle : ucp_last_cycle, target);
    return 0;
}

static int cu_uzenet_unmux_bridge_io(const coproc_cmd_umx_io_t *cmd,
                                   const uint8_t *data, uint16_t data_len,
                                   coproc_rsp_umx_io_t *out, uint8_t *out_data,
                                   uint16_t out_cap, uint16_t *out_len);

static int cu_uzenet_voice_bridge_io(uint8_t opcode,
                                     const uint8_t *payload, uint16_t len,
                                     uint8_t *out_opcode,
                                     uint8_t *out_buf, uint16_t out_cap,
                                     uint16_t *out_len);

static int ucp_host_voice_io(void *user, uint8_t opcode,
                             const uint8_t *payload, uint16_t len,
                             uint8_t *out_opcode,
                             uint8_t *out_buf, uint16_t out_cap,
                             uint16_t *out_len) {
    (void)user;
    return cu_uzenet_voice_bridge_io(opcode, payload, len,
                                     out_opcode, out_buf, out_cap, out_len);
}

#include <time.h>

static int ucp_host_umx_io(void *user, const coproc_cmd_umx_io_t *cmd,
                           const uint8_t *data, uint16_t data_len,
                           coproc_rsp_umx_io_t *out, uint8_t *out_data,
                           uint16_t out_cap, uint16_t *out_len) {
    (void)user;
    return cu_uzenet_unmux_bridge_io(cmd, data, data_len, out, out_data, out_cap, out_len);
}

#include "cu_esp_coproc_svc.inc"

/* firmware mem_mode 2 (ESP8266 only): esp_wifi_stop() drops the station and,
 * with it, every AT link; exit or a failed ensure runs esp_wifi_start() +
 * esp_wifi_connect(). The emulator closes the AT links, drops the association
 * and later rejoins with its normal measured association timing. */
void cu_esp_wifi_join_cycles(uint8 boot, auint *connect_cycles, auint *gotip_cycles);
static bool ucp_wifi_stop_rejoin;
static void ucp_wifi_stop(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    if (es) {
        ucp_wifi_stop_rejoin = (es->state & ESP_AP_CONNECTED) != 0u || es->ip_delay_timer != 0u;
        cu_esp_ap_disconnect(es, 1u);
    }
    ucp_stopped_wifi = true;
}
static void ucp_wifi_restart(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    if (!ucp_stopped_wifi) return;
    ucp_stopped_wifi = false;
    cu_uzenet_esp_wifi_start(); /* esp_wifi_start() */
    if (es && ucp_wifi_stop_rejoin && !(es->state & ESP_AP_CONNECTED))
        cu_esp_wifi_join_cycles(0u, &es->join_delay_timer, &es->ip_delay_timer);
    ucp_wifi_stop_rejoin = false;
}

static void cu_uzenet_boot6_free_delta_cache(void);
static bool ucp_host_ensure(auint mode, auint arena_bytes, auint mem_mode) {
    if (ucp_ctx && ucp_rx) return true;
    /* firmware un_boot6_free_delta_cache(): reclaim the BL6 LAN delta cache. */
    if (cu_uzenet_has(CU_UN_FEAT_BOOT6)) cu_uzenet_boot6_free_delta_cache();
    /* EmulationModel 1 is the ESP8266 build. Models 2/3 (ESP32, ESP32-ETH01)
     * stand for the firmware's only other target, the ESP32-C3 build: it shares
     * every target-independent cap but has no Wi-Fi stop, no flash cache and
     * no simulated DRAM limit. */
    cu_state_esp_t *es_mem = cu_esp_get_state();
    bool is_esp8266 = (!es_mem || es_mem->emulation_model == 1u);
    if (is_esp8266 && mem_mode == 2u && !ucp_stopped_wifi && !un_session.active) ucp_wifi_stop();
    /* Enforce realistic ESP8266 DRAM budget in PA7 online (~28 KiB), standalone
     * binary PING (~29 KiB), and offline Wi-Fi-stopped mode (mem_mode=2, ~50 KiB). */
    ucp_heap_used = 0u;
    ucp_heap_limit = !is_esp8266 ? 0u
                   : un_session.active ? (size_t)CU_COPROC_ONLINE_HEAP_LIMIT
                   : (size_t)(ucp_stopped_wifi ? CU_COPROC_ESP8266_OFFLINE_HEAP_LIMIT
                                               : CU_COPROC_ESP8266_HEAP_LIMIT);
    if (ucp_heap_limit > 0u) ucp_heap_used += CU_COPROC_CTX_RX_ESP_BYTES;

    coproc_ctx_t *ctx = (coproc_ctx_t *)calloc(1, sizeof(*ctx));
    coproc_rx_t  *rx  = (coproc_rx_t *)calloc(1, sizeof(*rx));
    uint8_t *arena = NULL;
    uint8_t owns_arena = 1;
    /* firmware: borrowing un_client needs CONFIG_UN_RELAY without a lazily
     * allocated client, and ESP8266 BL6+HTTP builds always allocate it lazily. */
    bool can_borrow = cu_uzenet_has(CU_UN_FEAT_RELAY) &&
                      !(is_esp8266 && cu_uzenet_has(CU_UN_FEAT_BOOT6));
    if (mem_mode == 1u && !un_session.active && can_borrow) {
        memset(&un_client, 0, sizeof(un_client));
        arena = (uint8_t *)&un_client;
        arena_bytes = (auint)sizeof(un_client);
        owns_arena = 0;
        ucp_borrowed_client = true;
    } else {
        /* firmware ucp_ensure_ctx: 32 KiB cap, 48 KiB with Wi-Fi stopped, and
         * a 32/24/16/8 KiB ladder when that first malloc fails. */
        uint32_t max_arena = ucp_stopped_wifi ? 49152u : 32768u;
        if (arena_bytes < 1024u) arena_bytes = 1024u;
        if (arena_bytes > max_arena) arena_bytes = max_arena;
        arena = (uint8_t *)ucp_host_alloc(NULL, arena_bytes);
        if (!arena && ucp_stopped_wifi) {
            static const uint32_t ladder[] = { 32768u, 24576u, 16384u, 8192u };
            for (size_t i = 0; i < sizeof(ladder) / sizeof(ladder[0]); i++) {
                if (ladder[i] < arena_bytes) {
                    arena = (uint8_t *)ucp_host_alloc(NULL, ladder[i]);
                    if (arena) { arena_bytes = ladder[i]; break; }
                }
            }
        }
    }
    if (!ctx || !rx || !arena) {
        if (ucp_borrowed_client) {
            uc_reset(&un_client);
            ucp_borrowed_client = false;
        } else {
            ucp_host_free(NULL, arena);
        }
        ucp_wifi_restart();
        ucp_heap_used = 0u;
        ucp_heap_limit = 0u;
        free(ctx); free(rx);
        return false;
    }
    coproc_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.alloc_fn = ucp_host_alloc;
    plat.free_fn = ucp_host_free;
    plat.trng_fn = ucp_host_trng;
    plat.set_baud_fn = ucp_host_set_baud;
    /* Same hook set as firmware un_coproc.inc ucp_ensure_ctx: the flash cache
     * and NET_FETCH only on the ESP8266 (UN_COPROC_FLASH_CACHE_ESP8266), UMX
     * and voice only in builds that include them. Real ESP8266 firmware wires
     * fw_ota_fn (stream + COPROC_OTA_OP_FETCH_URL); the emulator leaves it
     * unset so FW_OTA returns OTA_ST_UNSUPPORTED. */
    /* ...and only when the chip leaves >= 3 sectors above 0x200000, i.e.
     * not on 1/2 MiB parts (CUZEBOX_ESP_FLASH_MB), where firmware keeps the
     * hooks unset and CAP_FLASH_CACHE is not advertised. */
    if (is_esp8266 && ucp_flash_region_bytes() != 0u) {
        plat.flash_info_fn = ucp_host_flash_info;
        plat.flash_write_fn = ucp_host_flash_write;
        plat.flash_read_fn = ucp_host_flash_read;
        plat.net_fetch_fn = ucp_host_net_fetch;
    }
    if (cu_uzenet_has(CU_UN_FEAT_UNMUX)) plat.umx_io_fn = ucp_host_umx_io;
    if (cu_uzenet_has(CU_UN_FEAT_VOICE)) plat.voice_io_fn = ucp_host_voice_io;
    plat.clock_io_fn = ucp_host_clock_io;
    plat.fw_info_fn = ucp_host_fw_info;
    plat.diag_page_fn = ucp_host_diag_page;
    plat.sys_ctl_fn = ucp_host_sys_ctl;
    plat.cpu_mhz = CU_COPROC_ESP_MHZ;
    plat.us_fn = ucp_host_us;
    plat.perf_fn = ucp_host_perf;
#if !defined(__EMSCRIPTEN__)
    plat.vm_net_fn = ucp_host_vm_net;
#endif
    coproc_ctx_init(ctx, &plat, arena, arena_bytes);
    ctx->owns_arena = owns_arena;
    ctx->xport_mode = (uint8_t)mode;
    coproc_rx_reset(rx);
    memset(&ucp_apu, 0, sizeof(ucp_apu));
    ucp_next_stall_ms = 0u;
    ucp_ctx = ctx;
    ucp_rx = rx;
    return true;
}

boole cu_uzenet_coproc_active(void) {
    return (boole)(cu_uzenet_enabled() && ucp_active);
}

static void cu_uzenet_voice_reset(void);
void cu_uzenet_coproc_exit(void) {
    /* firmware ucp_exit_locked: voice reset, PA7 release, VM socket close,
     * UMX stop, then free the context, rx and flash cache, restore the baud
     * and restart Wi-Fi if mem_mode 2 stopped it. Every queued reply has
     * already left (callers wait for the FIFO); RX still held for the
     * coprocessor is handed to the idle AT/probe path afterwards. */
    cu_uzenet_voice_reset();
#if !defined(__EMSCRIPTEN__)
    ucp_host_vm_net_close();
#endif
    cu_uzenet_unmux_reset();
    ucp_pa7_sampled = false;
    ucp_txq_clear();
    ucp_probe_pos = 0u;
    ucp_pa7_prev = 1;
    ucp_last_esp_cycles = 0;
    ucp_last_apu_us = 0;
    ucp_last_rx_delay_us = 0;
    ucp_next_stall_ms = 0u;
    memset(&ucp_apu, 0, sizeof(ucp_apu));
    ucp_svc_on_exit(); /* the flash read cache goes with the context */
    if (ucp_ctx) {
        coproc_ctx_free(ucp_ctx);
        free(ucp_ctx);
        ucp_ctx = NULL;
    }
    ucp_heap_used = 0u;
    ucp_heap_limit = 0u;
    if (ucp_borrowed_client) {
        uc_reset(&un_client);
        ucp_borrowed_client = false;
    }
    if (ucp_rx) {
        free(ucp_rx);
        ucp_rx = NULL;
    }
    ucp_active = false;
    if (ucp_saved_baud) {
        un_tail_switch(ucp_saved_baud); /* un_uart_switch_baud: guard, then switch */
        ucp_saved_baud = 0;
    }
    ucp_wifi_restart();
}

/* firmware ucp_send_open_oom / PONG: written through ucp_send_raw. */
static void ucp_host_open_reply(const uint8_t *b, uint16_t n) {
    if (ucp_tx_pending) ucp_txq_push(b, n, ucp_last_cycle, 0u);
    else un_raw_write(b, n);
}

/* firmware ucp_try_binary_open_locked. */
static bool ucp_host_try_binary_open(const uint8_t *frm, uint8_t need) {
    if (un_session.active || ucp_active) return false;
    uint32_t target_baud = 0u;
    uint16_t raw_arena = 0u;
    uint8_t  oflags = 0u;
    if (frm[4] == sizeof(coproc_cmd_ping_open_t)) {
        coproc_cmd_ping_open_t op;
        memcpy(&op, frm + COPROC_HDR_SIZE, sizeof(op));
        target_baud = op.baud;
        raw_arena = op.arena_bytes;
        oflags = op.flags;
    }
    bool borrow_net  = (oflags & COPROC_OPEN_FLAG_BORROW_NET) != 0u;
    bool auto_borrow = (oflags & COPROC_OPEN_FLAG_AUTO_BORROW) != 0u;
    bool short_ack   = (oflags & COPROC_OPEN_FLAG_SHORT_ACK) != 0u;
    bool offline_max = (oflags & COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM) != 0u;
    auint mem_req    = offline_max ? 2u : (borrow_net ? 1u : 0u);
    bool ok = false;

    if (oflags & COPROC_OPEN_FLAG_ARENA_RANGE) {
        auint min_b = (auint)(raw_arena & 0xFFu) * 1024u;
        auint max_b = (auint)((raw_arena >> 8) & 0xFFu) * 1024u;
        if (min_b < 1024u) min_b = 1024u;
        if (max_b < min_b) max_b = min_b;
        if (mem_req) {
            /* Borrow tries the minimum; offline steps down from 48 KiB. No
             * AUTO_BORROW fallback once a memory mode was requested. */
            auint cap = (mem_req == 2u) ? 49152u : 32768u;
            auint try_b = (mem_req == 2u) ? (max_b > cap ? cap : max_b) : min_b;
            for (;;) {
                if (ucp_host_ensure(COPROC_XPORT_UART, try_b, mem_req)) { ok = true; break; }
                if (try_b <= min_b) break;
                try_b = (try_b > min_b + 2048u) ? (try_b - 2048u) : min_b;
            }
        } else {
            auint try_b = max_b > 30720u ? 30720u : max_b;
            for (;;) {
                if (ucp_host_ensure(COPROC_XPORT_UART, try_b, 0u)) { ok = true; break; }
                if (try_b <= min_b) break;
                try_b = (try_b > min_b + 2048u) ? (try_b - 2048u) : min_b;
            }
            if (!ok && auto_borrow) ok = ucp_host_ensure(COPROC_XPORT_UART, min_b, 1u);
        }
    } else {
        auint arena_req = CU_COPROC_DEFAULT_ARENA_BYTES;
        if (raw_arena == 0xFFFFu) arena_req = 65536u;
        else if (raw_arena > 0u) arena_req = raw_arena;
        if (arena_req < 1024u) arena_req = 1024u;
        if (mem_req) {
            auint cap = (mem_req == 2u) ? 49152u : 65536u;
            if (arena_req > cap) arena_req = cap;
            ok = ucp_host_ensure(COPROC_XPORT_UART, arena_req, mem_req);
        } else if (arena_req <= 32768u) {
            ok = ucp_host_ensure(COPROC_XPORT_UART, arena_req, 0u);
            if (!ok && auto_borrow) ok = ucp_host_ensure(COPROC_XPORT_UART, arena_req, 1u);
        } else if (auto_borrow) {
            ok = ucp_host_ensure(COPROC_XPORT_UART, arena_req, 1u);
        }
    }

    if (!ok) {
        if (ucp_trace_enabled()) {
            fprintf(stderr, "[COPROC_TRACE] OPEN_FAIL baud=%u raw_arena=0x%04X flags=0x%02X\n",
                    (unsigned)target_baud, (unsigned)raw_arena, (unsigned)oflags);
            fflush(stderr);
        }
        if (short_ack) {
            uint8_t sh[4] = { COPROC_SYNC_SHORT, COPROC_RSP_ERROR, 1u, (uint8_t)COPROC_ERR_ARENA_OOM };
            ucp_host_open_reply(sh, sizeof(sh));
            return true;
        }
        uint8_t err_pl[4] = { (uint8_t)COPROC_ERR_ARENA_OOM, COPROC_CMD_PING, 0u, 0u };
        uint8_t ebuf[COPROC_HDR_SIZE + 4u + 1u];
        ebuf[0] = COPROC_SYNC_MAGIC;
        ebuf[1] = COPROC_RSP_ERROR;
        ebuf[2] = frm[2];
        ebuf[3] = 0u;
        ebuf[4] = 4u;
        ebuf[5] = 0u;
        memcpy(ebuf + COPROC_HDR_SIZE, err_pl, 4u);
        ebuf[COPROC_HDR_SIZE + 4u] = coproc_crc8(ebuf, COPROC_HDR_SIZE + 4u);
        ucp_host_open_reply(ebuf, sizeof(ebuf));
        return true;
    }
    ucp_active = true;
    ucp_last_rx_ms = un_ms;
    if (ucp_trace_enabled()) {
        fprintf(stderr, "[COPROC_TRACE] OPEN_OK baud=%u arena_cap=%u mem_req=%u flags=0x%02X heap=%zu/%zu\n",
                (unsigned)target_baud,
                ucp_ctx ? (unsigned)ucp_ctx->arena_cap : 0u,
                (unsigned)mem_req, (unsigned)oflags,
                ucp_heap_used, ucp_heap_limit);
        fflush(stderr);
    }
    if (short_ack) {
        uint8_t sh[3] = { COPROC_SYNC_SHORT, COPROC_RSP_PONG, 0u };
        ucp_host_open_reply(sh, sizeof(sh));
    } else {
        for (uint8_t i = 0u; i < need; i++) {
            if (coproc_rx_feed(ucp_rx, frm[i])) {
                ucp_reply_flags = ucp_rx->hdr.flags;
                coproc_handle_packet(ucp_ctx, &ucp_rx->hdr,
                                     ucp_rx->buf + COPROC_HDR_SIZE, ucp_host_send);
            }
        }
    }
    /* The PONG leaves at the current baud; then un_uart_switch_baud. */
    if (target_baud > 0u) {
        ucp_saved_baud = ucp_scheduled_baud();
        ucp_txq_push(NULL, 0u, ucp_tx_pending ? ucp_ready_at_cycle : ucp_last_cycle, target_baud);
    }
    return true;
}

static void ucp_host_dispatch_rx(void) {
    ucp_reply_flags = ucp_rx->hdr.flags;
    ucp_host_observe_apu(&ucp_rx->hdr, ucp_rx->buf + COPROC_HDR_SIZE);
    coproc_handle_packet(ucp_ctx, &ucp_rx->hdr,
                         ucp_rx->buf + COPROC_HDR_SIZE, ucp_host_send);
    if ((ucp_rx->hdr.flags & COPROC_FLAG_DEFER_RSP) && ucp_ctx && ucp_ctx->async_ready) {
        uint32_t esp_cyc = ucp_estimate_esp_cycles(&ucp_rx->hdr, ucp_ctx->async_op,
                                                   ucp_ctx->async_buf, ucp_ctx->async_len);
        ucp_last_esp_cycles = esp_cyc;
        ucp_async_ready_at_cycle = ucp_last_cycle + ucp_esp_to_avr_cycles(esp_cyc);
    }
    if (ucp_ctx && ucp_ctx->exit_requested && !ucp_tx_pending && un_output_empty()) cu_uzenet_coproc_exit();
}

static bool cu_uzenet_boot6_active(void);
static uint32_t ucp_probe_last_ms;

/* firmware ucp_probe_eligible(): the binary-open sniffer only watches idle AT
 * input -- never inside a PA7 session, transparent passthrough, a UzeNet
 * capture or a BL6/boot-stream owned UART. */
static bool ucp_probe_eligible(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    bool transparent = es && es->user_input_mode == ESP_USER_MODE_UNVARNISHED;
    return cu_uzenet_has(CU_UN_FEAT_COPROC) && !un_session.active && !ucp_active &&
           !transparent && !un_capture && !cu_uzenet_boot6_active();
}

/* firmware ucp_probe_flush_pass(): bytes held while matching a PING-open
 * header are handed back to the AT parser in order, never dropped. */
static void ucp_probe_flush(void) {
    uint8_t held[sizeof(ucp_probe_buf)];
    uint8_t n = ucp_probe_pos;
    if (!n) return;
    memcpy(held, ucp_probe_buf, n);
    ucp_probe_pos = 0u;
    cu_uart_esp_replay(held, n, (auint)un_now_cycle);
}

/* Called from cu_uzenet_tick: the firmware's ucp_probe_service() 40 ms probe
 * flush and the 60 ms partial-frame reset (ucp_tick standalone, the session
 * worker in PA7 mode). Keep-sane: no reset while the input is only waiting
 * behind a blocked reply queue. */
static void ucp_host_service_timeouts(void) {
    if (ucp_probe_pos && (!ucp_probe_eligible() || (uint32_t)(un_ms - ucp_probe_last_ms) > 40u))
        ucp_probe_flush();
    if (ucp_rx && ucp_rx->pos > 0 && !ucp_rx_held() && !ucp_host_rx_blocked()) {
        uint32_t last = (un_session.active && !ucp_active) ? un_last_rx : ucp_last_rx_ms;
        if ((uint32_t)(un_ms - last) > 60u) coproc_rx_reset(ucp_rx);
    }
}

/* firmware ucp_probe_byte(): returns false when the byte is not taken. A byte
 * that breaks a held header goes to AT right after the held prefix
 * (ucp_pass_push), never to the BL6 matcher or the boot-stream filter. */
static bool ucp_host_probe_byte(uint8_t byte) {
    if (!ucp_probe_eligible()) {
        if (ucp_probe_pos) ucp_probe_flush();
        return false;
    }
    ucp_probe_last_ms = un_ms;
    if (ucp_probe_pos == 0u) {
        if (byte != COPROC_SYNC_MAGIC) return false;
        ucp_probe_buf[0] = byte;
        ucp_probe_pos = 1u;
        return true;
    }
    bool ok = true;
    if (ucp_probe_pos == 1u && byte != COPROC_CMD_PING) ok = false;
    else if (ucp_probe_pos == 3u && (byte & COPROC_FLAG_NO_CRC) != 0u) ok = false;
    else if (ucp_probe_pos == 4u && byte != 0u && byte != sizeof(coproc_cmd_ping_open_t)) ok = false;
    else if (ucp_probe_pos == 5u && byte != 0u) ok = false;
    if (!ok) {
        ucp_probe_flush();
        if (byte == COPROC_SYNC_MAGIC) {
            ucp_probe_buf[0] = byte;
            ucp_probe_pos = 1u;
            return true;
        }
        cu_uart_esp_replay(&byte, 1u, (auint)un_now_cycle);
        return true;
    }
    ucp_probe_buf[ucp_probe_pos++] = byte;
    if (ucp_probe_pos >= 6u) {
        uint8_t need = (uint8_t)(7u + ucp_probe_buf[4]);
        if (ucp_probe_pos == need) {
            uint8_t want_crc = coproc_crc8(ucp_probe_buf, (size_t)(need - 1u));
            if (byte == want_crc) {
                ucp_probe_pos = 0u;
                (void)ucp_host_try_binary_open(ucp_probe_buf, need);
            } else {
                ucp_probe_flush();
            }
        }
    }
    return true;
}

/* Standalone binary-PING coprocessor input (firmware ucp_tick). Bytes the ESP
 * cannot read yet wait in ucp_rx_hold, in order, behind earlier held ones. */
static bool ucp_host_rx_byte(uint8_t byte) {
    if (!ucp_rx_draining && ucp_rx_held()) { ucp_rx_hold_byte(byte); return true; }
    if (!ucp_active || !ucp_ctx || !ucp_rx) return false;
    if (ucp_host_rx_blocked()) { ucp_rx_hold_byte(byte); return true; }
    ucp_last_rx_ms = un_ms;
    if (coproc_rx_feed(ucp_rx, byte)) ucp_host_dispatch_rx();
    return true;
}

/* Hand held RX on once the ESP can read again: to the coprocessor while it
 * runs, else (after EXIT) through the idle probe/BL6/AT path. Keep-sane: the
 * firmware drops the rest of the chunk it read with the EXIT frame. */
static boole un_uart_route(uint8 byte);
static void ucp_host_drain_held(void) {
    if (un_tail_pending) return; /* still inside the exit-path baud switch */
    while (ucp_rx_held()) {
        if (ucp_active && ucp_host_rx_blocked()) return;
        uint8_t b = ucp_rx_hold[ucp_rx_hold_pos++];
        ucp_rx_draining = true;
        if (!un_uart_route(b)) cu_uart_esp_replay(&b, 1u, (auint)un_now_cycle);
        ucp_rx_draining = false;
    }
    ucp_rx_hold_pos = ucp_rx_hold_n = 0u;
}

/* Idle-boundary 0x7E/0xA5 mux hook for PA7 UzeNet sessions. */
static bool ucp_host_mux_wants(uint8_t byte) {
    if (ucp_rx && ucp_rx->pos > 0) return true;
    return cu_uzenet_has(CU_UN_FEAT_COPROC) &&
           (byte == COPROC_SYNC_MAGIC || byte == COPROC_SYNC_SHORT) &&
           un_session.rx.count == 0 && !(un_session.rx.flags & 2u);
}
static bool ucp_host_mux_byte(uint8_t byte) {
    if (ucp_rx && ucp_rx->pos > 0) {
        if (coproc_rx_feed(ucp_rx, byte)) ucp_host_dispatch_rx();
        return true;
    }
    if (!cu_uzenet_has(CU_UN_FEAT_COPROC)) return false;
    if ((byte == COPROC_SYNC_MAGIC || byte == COPROC_SYNC_SHORT) &&
        un_session.rx.count == 0 && !(un_session.rx.flags & 2u)) {
        /* firmware ucp_mux_byte: 1 KiB in a no-link (500..900 ms pulse)
         * session; otherwise 10.25 KiB, then 8 KiB, then 1 KiB. */
        if (un_session_no_link) {
            if (!ucp_host_ensure(COPROC_XPORT_UART, 1024u, 0u)) return false;
        } else if (!ucp_host_ensure(COPROC_XPORT_UART, CU_COPROC_ONLINE_ARENA_BYTES, 0u) &&
                   !(CU_COPROC_ONLINE_ARENA_BYTES > 8192u &&
                     ucp_host_ensure(COPROC_XPORT_UART, 8192u, 0u)) &&
                   !ucp_host_ensure(COPROC_XPORT_UART, 1024u, 0u)) {
            return false;
        }
        (void)coproc_rx_feed(ucp_rx, byte);
        return true;
    }
    return false;
}
