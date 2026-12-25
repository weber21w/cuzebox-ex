/* Host emulator adapter for the portable Uzenet coprocessor.
 * Included by cu_esp_uzenet.c; shares the exact same third_party/uzenet
 * implementation as the ESP8266/ESP32-C3 firmware.
 * Reuses UzeNet PA7 networking via idle-boundary 0x7E/0xA5 UART muxing.
 *
 * Includes a rough emulator-only ESP8266 (160 MHz) -> ATmega644 (28.64 MHz)
 * cycle timing model calibrated from real Xtensa LX106 -Os compilation so
 * guest ROMs cannot rely on instantaneous 0-cycle coprocessor replies. */
#include "third_party/uzenet/include/uzenet_coproc.h"

#define CU_COPROC_ARENA_BYTES        65536u
#define CU_COPROC_ONLINE_ARENA_BYTES 12288u /* Matches real ESP8266 un_coproc.inc (12 KiB online arena) */
#define CU_COPROC_ONLINE_HEAP_LIMIT  28672u /* Matches real ESP8266 ~28 KiB free DRAM in PA7 online mode */
#define CU_COPROC_ESP8266_HEAP_LIMIT 29696u /* Matches real ESP8266 ~29 KiB free DRAM in standalone binary PING */
#define CU_COPROC_ESP8266_OFFLINE_HEAP_LIMIT 51200u /* Matches real ESP8266 ~50 KiB free DRAM with Wi-Fi stopped (mem_mode=2) */
#define CU_COPROC_CTX_RX_ESP_BYTES   2816u  /* Approximate 32-bit ESP8266 sizeof(ctx)+sizeof(rx) overhead */
#define CU_COPROC_FLASH_BYTES        (1984u * 1024u) /* Matches 4 MiB ESP8266 [0x200000..0x3F0000) */
#define CU_COPROC_ESP_MHZ            160u

static bool          ucp_active;      /* true only in standalone binary PING mode */
static coproc_ctx_t *ucp_ctx;
static coproc_rx_t  *ucp_rx;
static uint8_t      *ucp_flash;
static uint32_t      ucp_rng_state = 0x9E3779B9u;
static uint8_t       ucp_reply_flags;
static uint32_t      ucp_saved_baud;
static uint32_t      ucp_pending_baud;
static uint8_t       ucp_probe_buf[16];
static uint8_t       ucp_probe_pos;
extern int           cu_esp_at_build_id(uint32 *build);
static int           ucp_pa7_prev = 1;
static bool          ucp_borrowed_client;
static bool          ucp_stopped_wifi;
static size_t        ucp_heap_used;
static size_t        ucp_heap_limit;  /* 0 = unlimited (standalone), >0 = simulated ESP8266 DRAM cap */
static uint32_t      ucp_sim_us;

static void *ucp_host_alloc(void *user, size_t n) {
    (void)user;
    if (n == 0u) return NULL;
    if (ucp_heap_limit > 0u && (n > ucp_heap_limit || ucp_heap_used + n > ucp_heap_limit)) {
        return NULL;
    }
    size_t *hdr = (size_t *)malloc(sizeof(size_t) + n);
    if (!hdr) return NULL;
    *hdr = n;
    ucp_heap_used += n;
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

/* Deferred reply queue for rough simulated ESP8266 execution latency */
static uint8_t       ucp_tx_q[COPROC_MAX_FRAME_BYTES];
static uint16_t      ucp_tx_q_len;
static uint16_t      ucp_tx_q_pos;
static uint32_t      ucp_ready_at_cycle;
static uint32_t      ucp_tx_pause_start;
static uint32_t      ucp_async_ready_at_cycle;
static bool          ucp_tx_pending;
static uint32_t      ucp_last_cycle;
static uint32_t      ucp_last_esp_cycles;

static uint32_t ucp_esp_to_avr_cycles(uint32_t esp_cyc) {
    /* 28,636,360 / 160,000,000 ≈ 183 / 1024 (rounded up, min 8 AVR cyc) */
    uint32_t avr = (uint32_t)(((uint64_t)esp_cyc * 183u + 1023u) >> 10);
    return avr < 8u ? 8u : avr;
}

static uint32_t ucp_estimate_esp_cycles(const coproc_hdr_t *req, uint8_t rsp_op,
                                        const uint8_t *rsp_data, uint16_t rsp_len) {
    uint32_t cyc = 420u; /* frame decode + switch dispatch overhead */
    if (!(req->flags & COPROC_FLAG_NO_CRC)) cyc += (uint32_t)(req->length + COPROC_HDR_SIZE) * 14u;
    switch (req->opcode) {
        case COPROC_CMD_VM_STEP:
        case COPROC_CMD_VM_FIBER_STEP:
            if (rsp_op == COPROC_RSP_VM_RESULT && rsp_len >= sizeof(coproc_rsp_vm_result_t)) {
                coproc_rsp_vm_result_t vr; memcpy(&vr, rsp_data, sizeof(vr));
                /* ~38 ESP8266 cycles per VM instruction at -Os */
                cyc += (uint32_t)vr.steps_run * 38u;
            }
            break;
        case COPROC_CMD_CPU_STEP:
            if (rsp_op == COPROC_RSP_CPU_RESULT && rsp_len >= sizeof(coproc_rsp_cpu_result_t)) {
                coproc_rsp_cpu_result_t cr; memcpy(&cr, rsp_data, sizeof(cr));
                /* Power-of-2 fast bus_translate: ~16/14/15 ESP cyc per guest cycle */
                uint32_t mult = (cr.cpu_kind == COPROC_CPU_68000) ? 15u
                              : (cr.cpu_kind == COPROC_CPU_6502)  ? 16u : 14u;
                if (ucp_ctx && ucp_ctx->pager.bank_rule_count > 0u) mult += 2u;
                if (ucp_ctx && ucp_ctx->mmio.log_enabled) mult += 1u;
                if (ucp_ctx && ucp_ctx->cpu_ext) {
                    if (ucp_ctx->cpu_ext->mem_map_enabled) mult += 1u;
                    if (ucp_ctx->cpu_ext->io_mode == COPROC_IO_HOOK_VM) mult += 2u;
                }
                cyc += cr.cycles_run * mult;
                if (cr.status == COPROC_CPU_STATUS_PAGE_MISS) cyc += 4000u;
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
            cyc += 4800u;
            break;
        case COPROC_CMD_PA7_MODE:
        case COPROC_CMD_PA7_STAGE:
            cyc += 200u + (uint32_t)req->length * 4u;
            break;
        case COPROC_CMD_FB_DRAW:
            cyc += (uint32_t)req->length * 90u;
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
                if (fr.pack_mode == COPROC_FB_PACK_BTC4) {
                    uint32_t blocks = (uint32_t)((w + 3u) / 4u) * (uint32_t)((fr.line_count + 3u) / 4u);
                    cyc += 300u + blocks * 850u;
                } else {
                    uint32_t px_cost = (fr.out_fmt == COPROC_FMT_HAM4) ? 260u : 16u;
                    cyc += (uint32_t)fr.line_count * w * px_cost;
                    if (fr.pack_mode == COPROC_FB_PACK_DIRTY_XOR)
                        cyc += (uint32_t)fr.line_count * fr.raw_stride * 12u + (uint32_t)rsp_len * 20u;
                    else if (fr.pack_mode != COPROC_FB_PACK_RAW)
                        cyc += (uint32_t)rsp_len * 20u;
                }
            }
            break;
        case COPROC_CMD_DECOMPRESS:
            cyc += (uint32_t)rsp_len * 18u + (uint32_t)req->length * 10u;
            break;
        case COPROC_CMD_INFLATE:
            cyc += 1200u + (uint32_t)rsp_len * 42u + (uint32_t)req->length * 18u;
            break;
        case COPROC_CMD_STATE_HASH:
            cyc += (uint32_t)ucp_ctx->arena_used / 2u + 200u;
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
        case COPROC_CMD_VOICE_TICK:
            /* ~45 ESP8266 cycles/sample for ADPCM decode + multi-peer mix + encode */
            cyc += 600u + (uint32_t)(req->length + rsp_len) * 90u;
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

static void ucp_host_raw_cb(void *user, const uint8_t *data, uint16_t len) {
    (void)user;
    un_raw_write(data, len);
}

static void ucp_host_flush_pending(uint32_t now_cycle) {
    if (ucp_tx_pending) {
        if ((int32_t)(now_cycle - ucp_ready_at_cycle) < 0) return;
        /* Hardware PA7 VBlank flow-pause matching ESP8266 ucp_send_raw():
         * PA7 LOW (0) = AVR READY; PA7 HIGH (1) = AVR BUSY (active video).
         * Emit <=8-byte chunks while PA7 is LOW, pausing between chunks if PA7
         * rises, with a 40 ms safety timeout so legacy callers never hang. */
        bool pa7_gate = un_session.active ||
                        (ucp_ctx && ucp_ctx->pa7_mode == COPROC_PA7_FLOW &&
                         (ucp_ctx->pa7_flags & COPROC_PA7_FLAG_TX_GATE));
        if (un_session.active && ucp_tx_q_pos == 0u) {
            if (un_ack_low || (un_tx_used > 0u && ucp_tx_q_len > (uint16_t)(sizeof(un_tx) - un_tx_used)))
                return;
            if (ucp_tx_q_len <= (uint16_t)(sizeof(un_tx) - un_tx_used)) {
                memcpy(un_tx + un_tx_used, ucp_tx_q, ucp_tx_q_len);
                un_tx_used = (uint8_t)(un_tx_used + ucp_tx_q_len);
                ucp_tx_pending = false;
                ucp_pending_baud = 0u;
                ucp_probe_pos = 0u;
                ucp_tx_q_len = 0;
                ucp_tx_q_pos = 0;
                return;
            }
            if (un_tx_used > 0u || !un_output_empty()) return;
        }
        if (pa7_gate) {
            if (un_line_high()) {
                if (ucp_tx_pause_start == 0u) ucp_tx_pause_start = now_cycle ? now_cycle : 1u;
                if ((uint32_t)(now_cycle - ucp_tx_pause_start) < 1145454u) return;
            }
            ucp_tx_pause_start = 0u;
            if (!un_output_empty()) return;
            uint16_t rem = (uint16_t)(ucp_tx_q_len - ucp_tx_q_pos);
            uint16_t chunk = (rem > 8u) ? 8u : rem;
            un_raw_write(ucp_tx_q + ucp_tx_q_pos, chunk);
            ucp_tx_q_pos = (uint16_t)(ucp_tx_q_pos + chunk);
            if (ucp_tx_q_pos < ucp_tx_q_len) return;
        } else {
            un_raw_write(ucp_tx_q, ucp_tx_q_len);
        }
        ucp_tx_pending = false;
        ucp_tx_q_len = 0;
        ucp_tx_q_pos = 0;
        ucp_tx_pause_start = 0;
    }
    if (ucp_pending_baud && !ucp_tx_pending && un_output_empty()) {
        uint32_t b = ucp_pending_baud;
        ucp_pending_baud = 0u;
        (void)cu_esp_set_baud_rate((auint)b);
    }
    if (ucp_ctx && ucp_ctx->exit_requested && un_output_empty()) {
        cu_uzenet_coproc_exit();
    }
}

static void ucp_host_send(void *user, uint8_t opcode, uint8_t seq,
                          const void *data, uint16_t len) {
    (void)user;
    uint32_t start_cyc = ucp_last_cycle;
    if (ucp_tx_pending) {
        /* Pipeline safety: emit the earlier reply only if it won't split an active 0x7E frame */
        if (!un_session.active || (un_tx_used == 0u && !un_ack_low && un_output_empty())) {
            un_raw_write(ucp_tx_q + ucp_tx_q_pos, (uint16_t)(ucp_tx_q_len - ucp_tx_q_pos));
            if ((int32_t)(ucp_ready_at_cycle - start_cyc) > 0) start_cyc = ucp_ready_at_cycle;
        }
        ucp_tx_pending = false;
        ucp_tx_q_len = 0;
        ucp_tx_q_pos = 0;
        ucp_tx_pause_start = 0;
    }
    uint16_t frame_n;
    if (ucp_rx && ucp_rx->hdr.magic == COPROC_SYNC_SHORT && len <= 255u) {
        frame_n = coproc_encode_short(opcode, data, (uint8_t)len,
                                      ucp_tx_q, sizeof(ucp_tx_q));
    } else {
        uint8_t flags = (uint8_t)(ucp_reply_flags & COPROC_FLAG_NO_CRC);
        frame_n = coproc_encode_frame(opcode, seq, flags, data, len,
                                      ucp_tx_q, sizeof(ucp_tx_q));
    }
    if (!frame_n) return;
    uint32_t esp_cyc = ucp_estimate_esp_cycles(&ucp_rx->hdr, opcode,
                                               (const uint8_t *)data, len);
    ucp_last_esp_cycles = esp_cyc;
    ucp_tx_q_len = frame_n;
    ucp_tx_q_pos = 0;
    ucp_tx_pause_start = 0;
    ucp_ready_at_cycle = start_cyc + ucp_esp_to_avr_cycles(esp_cyc);
    if (ucp_rx && (ucp_rx->hdr.opcode == COPROC_CMD_FRAME_SYNC ||
                   ucp_rx->hdr.opcode == COPROC_CMD_ASYNC_POLL) &&
        (int32_t)(ucp_async_ready_at_cycle - ucp_ready_at_cycle) > 0) {
        ucp_ready_at_cycle = ucp_async_ready_at_cycle;
    }
    ucp_tx_pending = true;
}

static void ucp_host_pa7_poll(void) {
    if (!ucp_ctx || ucp_ctx->pa7_mode == COPROC_PA7_FLOW) return;
    if (ucp_ctx->pa7_mode == COPROC_PA7_IRQ_OUT) return;
    int cur = un_line_high() ? 1 : 0;
    if (cur != ucp_pa7_prev) {
        int rising = cur;
        ucp_pa7_prev = cur;
        (void)coproc_pa7_edge(ucp_ctx, rising, ucp_host_raw_cb);
    }
}

static bool ucp_host_pa7_irq_low(void) {
    /* While a deferred reply is still "executing" on simulated ESP8266,
     * hold IRQ_OUT high (busy) until ucp_ready_at_cycle arrives. */
    if (ucp_tx_pending) return false;
    return ucp_ctx && ucp_ctx->pa7_mode == COPROC_PA7_IRQ_OUT && ucp_ctx->pa7_irq_low;
}

static int ucp_host_set_baud(void *user, uint32_t baud) {
    (void)user;
    if (baud == 0) {
        if (ucp_saved_baud) {
            (void)cu_esp_set_baud_rate((auint)ucp_saved_baud);
            ucp_saved_baud = 0;
        }
        return 0;
    }
    if (!ucp_saved_baud) {
        cu_state_esp_t *es = cu_esp_get_state();
        if (es) ucp_saved_baud = (uint32_t)es->baud_rate;
    }
    return cu_esp_set_baud_rate((auint)baud) == 0 ? 0 : -1;
}

static int ucp_host_flash_info(void *user, coproc_rsp_flash_info_t *out) {
    (void)user;
    out->total_bytes = CU_COPROC_FLASH_BYTES;
    out->page_size = 4096u;
    out->writable = 1u;
    out->reserved[0] = out->reserved[1] = out->reserved[2] = 0;
    return 0;
}

static int ucp_host_flash_write(void *user, uint32_t off, const uint8_t *d, uint16_t n) {
    (void)user;
    if (off > CU_COPROC_FLASH_BYTES || n > CU_COPROC_FLASH_BYTES - off) return -1;
    if (!ucp_flash) {
        ucp_flash = (uint8_t *)malloc(CU_COPROC_FLASH_BYTES);
        if (!ucp_flash) return -1;
        memset(ucp_flash, 0xFF, CU_COPROC_FLASH_BYTES);
    }
    /* Emulate 4 KiB sector erase on sector-boundary writes */
    uint32_t first_sec = (off + 4095u) & ~4095u;
    for (uint32_t sa = first_sec; sa < off + n; sa += 4096u) {
        memset(ucp_flash + sa, 0xFF, 4096u);
    }
    memcpy(ucp_flash + off, d, n);
    return 0;
}

static int ucp_host_flash_read(void *user, uint32_t off, uint8_t *d, uint16_t n) {
    (void)user;
    if (off > CU_COPROC_FLASH_BYTES || n > CU_COPROC_FLASH_BYTES - off) return -1;
    if (!ucp_flash) {
        memset(d, 0xFF, n);
        return 0;
    }
    memcpy(d, ucp_flash + off, n);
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

static uint32_t ucp_host_us(void *user) {
    (void)user;
    /* Deterministic simulated microsecond clock advancing from calibrated ESP cycles */
    ucp_sim_us += (ucp_last_esp_cycles / CU_COPROC_ESP_MHZ) + 1u;
    return ucp_sim_us;
}

static void ucp_host_perf(void *user, void *out_perf, uint8_t reset) {
    (void)user;
    (void)reset;
    coproc_rsp_perf_t *p = (coproc_rsp_perf_t *)out_perf;
    p->heap_free_8bit  = (ucp_heap_limit > ucp_heap_used)
                       ? (uint32_t)(ucp_heap_limit - ucp_heap_used) : 262144u;
    p->heap_free_32bit = p->heap_free_8bit + 7800u; /* ~7.8 KiB free IRAM headroom */
    p->cpu_mhz         = CU_COPROC_ESP_MHZ;
    p->wifi_stopped    = ucp_stopped_wifi ? 1u : 0u;
    p->turbo_160       = (CU_COPROC_ESP_MHZ >= 160u) ? 1u : 0u;
}

static int16_t ucp_host_tz_override = 0;
static uint8_t ucp_host_tz_set = 0u;
static time_t  ucp_host_boot_sec = 0;

static int ucp_host_clock_io(void *user, const coproc_cmd_clock_t *cmd,
                             coproc_rsp_clock_t *out) {
    (void)user;
    if (!out) return -1;
    time_t now = time(NULL);
    if (!ucp_host_boot_sec) ucp_host_boot_sec = now;
    if (cmd && (cmd->flags & COPROC_CLK_FLAG_SET_TZ)) {
        if (cmd->tz_min >= -720 && cmd->tz_min <= 840) {
            ucp_host_tz_override = cmd->tz_min;
            ucp_host_tz_set = 1u;
        }
    }
    int16_t tz_min = ucp_host_tz_override;
    if (!ucp_host_tz_set) {
        struct tm *lp = localtime(&now);
        if (lp) {
            struct tm lt = *lp;
            struct tm *gp = gmtime(&now);
            if (gp) {
                struct tm gt = *gp;
                int dm = (lt.tm_hour - gt.tm_hour) * 60 + (lt.tm_min - gt.tm_min);
                int dd = lt.tm_yday - gt.tm_yday;
                if (dd > 1) dd = -1; else if (dd < -1) dd = 1;
                tz_min = (int16_t)(dm + dd * 1440);
            } else { tz_min = 0; }
        } else {
            tz_min = 0;
        }
    }
    int64_t loc = (int64_t)now + (int64_t)tz_min * 60;
    int64_t sod = loc % 86400;
    if (sod < 0) sod += 86400;
    out->unix_utc   = (uint32_t)now;
    out->tz_min     = tz_min;
    out->hour       = (uint8_t)(sod / 3600);
    out->minute     = (uint8_t)((sod % 3600) / 60);
    out->second     = (uint8_t)(sod % 60);
    out->flags      = COPROC_CLK_FLAG_SYNCED;
    out->uptime_min = (uint16_t)((now >= ucp_host_boot_sec) ? ((now - ucp_host_boot_sec) / 60) : 0);
    return 0;
}

static int ucp_host_fw_info(void *user, coproc_rsp_fw_info_t *out) {
    (void)user;
    memset(out, 0, sizeof(*out));
    uint32 bld = 0;
    if (cu_esp_at_build_id(&bld)) out->build_id = (uint32_t)bld;
    else out->build_id = 2026122403UL;
    out->ota_capable = 1u;
    return 0;
}

static int ucp_host_diag_page(void *user, uint8_t page, uint8_t out[24], uint8_t *total_pages) {
    (void)user;
    if (total_pages) *total_pages = 1u;
    if (page != 0u) return -1;
    memset(out, 0, 24);
    uint32 bld = 0;
    if (!cu_esp_at_build_id(&bld)) bld = 2026122403UL;
    out[0] = (uint8_t)(bld);
    out[1] = (uint8_t)(bld >> 8);
    out[2] = (uint8_t)(bld >> 16);
    out[3] = (uint8_t)(bld >> 24);
    return 0;
}

static bool ucp_host_ensure(auint mode, auint arena_bytes, auint mem_mode) {
    if (ucp_ctx && ucp_rx) return true;
    /* Enforce realistic ESP8266 DRAM budget in PA7 online (~28 KiB), standalone
     * binary PING (~29 KiB), and offline Wi-Fi-stopped mode (mem_mode=2, ~50 KiB)
     * so ROMs match real ESP8266 hardware! ESP32 models (>=2) remain uncapped. */
    cu_state_esp_t *es_mem = cu_esp_get_state();
    bool is_esp8266 = (!es_mem || es_mem->emulation_model == 1u);
    ucp_stopped_wifi = (mem_mode == 2u && !un_session.active);
    ucp_heap_used = 0u;
    ucp_heap_limit = un_session.active ? (size_t)CU_COPROC_ONLINE_HEAP_LIMIT
                   : (is_esp8266
                      ? (size_t)(ucp_stopped_wifi ? CU_COPROC_ESP8266_OFFLINE_HEAP_LIMIT
                                                  : CU_COPROC_ESP8266_HEAP_LIMIT)
                      : 0u);
    if (ucp_heap_limit > 0u) ucp_heap_used += CU_COPROC_CTX_RX_ESP_BYTES;

    coproc_ctx_t *ctx = (coproc_ctx_t *)calloc(1, sizeof(*ctx));
    coproc_rx_t  *rx  = (coproc_rx_t *)calloc(1, sizeof(*rx));
    uint8_t *arena = NULL;
    uint8_t owns_arena = 1;
    if (mem_mode == 1u && !un_session.active) {
        memset(&un_client, 0, sizeof(un_client));
        arena = (uint8_t *)&un_client;
        arena_bytes = (auint)sizeof(un_client);
        owns_arena = 0;
        ucp_borrowed_client = true;
    } else {
        if (!arena_bytes) arena_bytes = is_esp8266 ? 16384u : CU_COPROC_ARENA_BYTES;
        if (arena_bytes < 1024u) arena_bytes = 1024u;
        if (arena_bytes > 65536u) arena_bytes = 65536u;
        arena = (uint8_t *)ucp_host_alloc(NULL, arena_bytes);
    }
    if (!ctx || !rx || !arena) {
        if (ucp_borrowed_client) {
            uc_reset(&un_client);
            ucp_borrowed_client = false;
        } else {
            ucp_host_free(NULL, arena);
        }
        ucp_stopped_wifi = false;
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
    plat.flash_info_fn = ucp_host_flash_info;
    plat.flash_write_fn = ucp_host_flash_write;
    plat.flash_read_fn = ucp_host_flash_read;
    plat.set_baud_fn = ucp_host_set_baud;
    plat.umx_io_fn = ucp_host_umx_io;
    plat.voice_io_fn = ucp_host_voice_io;
    plat.clock_io_fn = ucp_host_clock_io;
    plat.fw_info_fn = ucp_host_fw_info;
    plat.diag_page_fn = ucp_host_diag_page;
    plat.cpu_mhz = CU_COPROC_ESP_MHZ;
    plat.us_fn = ucp_host_us;
    plat.perf_fn = ucp_host_perf;
    coproc_ctx_init(ctx, &plat, arena, arena_bytes);
    ctx->owns_arena = owns_arena;
    ctx->xport_mode = (uint8_t)mode;
    coproc_rx_reset(rx);
    ucp_ctx = ctx;
    ucp_rx = rx;
    return true;
}

boole cu_uzenet_coproc_active(void) {
    return (boole)(cu_uzenet_enabled() && ucp_active);
}

void cu_uzenet_coproc_exit(void) {
    ucp_tx_pending = false;
    ucp_tx_q_len = 0;
    ucp_probe_pos = 0u;
    ucp_pending_baud = 0u;
    ucp_pa7_prev = 1;
    ucp_last_esp_cycles = 0;
    if (ucp_ctx) {
        coproc_ctx_free(ucp_ctx);
        free(ucp_ctx);
        ucp_ctx = NULL;
    }
    ucp_heap_used = 0u;
    ucp_heap_limit = 0u;
    ucp_stopped_wifi = false;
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
        (void)cu_esp_set_baud_rate((auint)ucp_saved_baud);
        ucp_saved_baud = 0;
    }
}

int cu_uzenet_coproc_enter_ex(auint mode, auint param, auint arena_bytes, auint mem_mode) {
    if (!cu_uzenet_enabled() || un_session.active || ucp_active) return -1;
    if (mode != COPROC_XPORT_UART && mode != COPROC_XPORT_HBLANK_1B && mode != COPROC_XPORT_HBLANK_3B)
        return -1;
    if (!ucp_host_ensure(mode, arena_bytes, mem_mode)) return -1;
    if (param > 0 && !ucp_saved_baud) {
        cu_state_esp_t *es = cu_esp_get_state();
        if (es) ucp_saved_baud = (uint32_t)es->baud_rate;
    }
    un_raw_write((const uint8_t *)"\r\nOK\r\n", 6u);
    ucp_active = true;
    return 0;
}

int cu_uzenet_coproc_enter(auint mode, auint param, auint arena_bytes) {
    return cu_uzenet_coproc_enter_ex(mode, param, arena_bytes, 0u);
}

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
        if (borrow_net && !offline_max) {
            ok = ucp_host_ensure(COPROC_XPORT_UART, min_b, 1u);
        } else {
            cu_state_esp_t *es_mem = cu_esp_get_state();
            bool is_esp8266 = (!es_mem || es_mem->emulation_model == 1u);
            auint esp8266_cap = offline_max ? 49152u : 30720u;
            auint try_b = (is_esp8266 && max_b > esp8266_cap) ? esp8266_cap : (max_b > 65536u ? 65536u : max_b);
            for (;;) {
                if (ucp_host_ensure(COPROC_XPORT_UART, try_b, offline_max ? 2u : 0u)) { ok = true; break; }
                if (try_b <= min_b) break;
                try_b = (try_b > min_b + 2048u) ? (try_b - 2048u) : min_b;
            }
            if (!ok && auto_borrow) {
                ok = ucp_host_ensure(COPROC_XPORT_UART, min_b, 1u);
            }
        }
    } else {
        auint arena_bytes = (raw_arena == 0xFFFFu) ? 65536u : (auint)raw_arena;
        ok = ucp_host_ensure(COPROC_XPORT_UART, arena_bytes, mem_req);
        if (!ok && !borrow_net && !offline_max && auto_borrow) {
            ok = ucp_host_ensure(COPROC_XPORT_UART, arena_bytes, 1u);
        }
    }

    if (!ok) {
        if (short_ack) {
            uint8_t sh[4] = { COPROC_SYNC_SHORT, COPROC_RSP_ERROR, 1u, (uint8_t)COPROC_ERR_ARENA_OOM };
            un_raw_write(sh, sizeof(sh));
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
        un_raw_write(ebuf, sizeof(ebuf));
        return true;
    }
    if (target_baud > 0u) {
        cu_state_esp_t *es = cu_esp_get_state();
        if (es && !ucp_saved_baud) ucp_saved_baud = (uint32_t)es->baud_rate;
        ucp_pending_baud = target_baud;
    }
    ucp_active = true;
    if (short_ack) {
        uint8_t sh[3] = { COPROC_SYNC_SHORT, COPROC_RSP_PONG, 0u };
        un_raw_write(sh, sizeof(sh));
        return true;
    }
    for (uint8_t i = 0u; i < need; i++) {
        if (coproc_rx_feed(ucp_rx, frm[i])) {
            ucp_reply_flags = ucp_rx->hdr.flags;
            coproc_handle_packet(ucp_ctx, &ucp_rx->hdr,
                                 ucp_rx->buf + COPROC_HDR_SIZE, ucp_host_send);
        }
    }
    return true;
}

static void ucp_host_dispatch_rx(void) {
    ucp_reply_flags = ucp_rx->hdr.flags;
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

static bool ucp_host_rx_byte(uint8_t byte) {
    if (!ucp_active || !ucp_ctx || !ucp_rx) {
        if (un_session.active) { ucp_probe_pos = 0u; return false; }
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
            ucp_probe_pos = 0u;
            if (byte == COPROC_SYNC_MAGIC) {
                ucp_probe_buf[0] = byte;
                ucp_probe_pos = 1u;
                return true;
            }
            return false;
        }
        ucp_probe_buf[ucp_probe_pos++] = byte;
        if (ucp_probe_pos >= 6u) {
            uint8_t need = (uint8_t)(7u + ucp_probe_buf[4]);
            if (ucp_probe_pos == need) {
                uint8_t want_crc = coproc_crc8(ucp_probe_buf, (size_t)(need - 1u));
                ucp_probe_pos = 0u;
                if (byte == want_crc) {
                    return ucp_host_try_binary_open(ucp_probe_buf, need);
                }
            }
        }
        return true;
    }
    if (coproc_rx_feed(ucp_rx, byte)) ucp_host_dispatch_rx();
    return true;
}

/* Idle-boundary 0x7E/0xA5 mux hook for PA7 UzeNet sessions. */
static bool ucp_host_mux_byte(uint8_t byte) {
    if (ucp_rx && ucp_rx->pos > 0) {
        if (coproc_rx_feed(ucp_rx, byte)) ucp_host_dispatch_rx();
        return true;
    }
    if ((byte == COPROC_SYNC_MAGIC || byte == COPROC_SYNC_SHORT) &&
        un_session.rx.count == 0 && !(un_session.rx.flags & 2u)) {
        if (!ucp_host_ensure(COPROC_XPORT_UART, CU_COPROC_ONLINE_ARENA_BYTES, 0u)) return false;
        (void)coproc_rx_feed(ucp_rx, byte);
        return true;
    }
    return false;
}
