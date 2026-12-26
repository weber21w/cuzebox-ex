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
        case COPROC_CMD_FW_INFO:
            cyc += 400u;
            break;
        case COPROC_CMD_FW_OTA:
            cyc += 1200u + (uint32_t)req->length * 16u;
            break;
        case COPROC_CMD_APU_RENDER:
            cyc += 400u + (uint32_t)rsp_len * 32u;
            break;
        case COPROC_CMD_VOICE_TICK:
            /* ~45 ESP8266 cycles/sample for ADPCM decode + multi-peer mix + encode */
            cyc += 600u + (uint32_t)(req->length + rsp_len) * 90u;
            break;
        case COPROC_CMD_VOICE_APU_TICK:
            /* Combined VOICE_TICK + optional VM_TICK + APU_RENDER */
            cyc += 1400u + (uint32_t)(req->length + rsp_len) * 90u;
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
            /* Match real ESP8266 un_esp.inc: refill <=8 B once TX FIFO drops to <=4 B
             * so wire stays continuous while PA7 is LOW and <=12 B in-flight on PA7 rise. */
            if (un_output_used() > 4u) return;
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

static bool ucp_trace_enabled(void) {
    static int cached = -1;
    if (cached < 0) cached = (getenv("CU_COPROC_TRACE") != NULL) ? 1 : 0;
    return cached != 0;
}

boole cu_uzenet_coproc_tx_active(void) {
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
        (void)coproc_pa7_edge_exec(ucp_ctx, rising, ucp_host_raw_cb, ucp_host_send);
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

/* Simulated ESP8266 firmware identity & dual-slot 4 MiB OTA state */
static uint32_t ucp_fw_build_id    = 2026122501u;
static uint8_t  ucp_fw_ota_applied = 0u;
static uint32_t ucp_fw_flash_bytes = 4u * 1024u * 1024u;
static uint8_t  ucp_fw_ota_capable = 1u;
static uint8_t  ucp_fw_ota_slot    = 0u;
static uint8_t  ucp_fw_ota_active  = 0u;
static uint32_t ucp_fw_ota_exp_bld = 0u;
static uint32_t ucp_fw_ota_total   = 0u;
static uint32_t ucp_fw_ota_written = 0u;
static uint32_t ucp_fw_ota_crc     = 0xFFFFFFFFu;

static uint32_t ucp_crc32_update(uint32_t crc, const uint8_t *p, uint16_t n) {
    while (n--) {
        crc ^= (uint32_t)(*p++);
        for (uint8_t b = 0; b < 8u; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return crc;
}

static uint32_t ucp_fw_current_build_id(void) {
    if (ucp_fw_ota_applied) return ucp_fw_build_id;
    uint32 bld = 0u;
    return cu_esp_at_build_id(&bld) ? (uint32_t)bld : ucp_fw_build_id;
}

static int ucp_host_fw_info(void *user, coproc_rsp_fw_info_t *out) {
    (void)user;
    memset(out, 0, sizeof(*out));
    out->build_id    = ucp_fw_current_build_id();
    out->flash_bytes = ucp_fw_flash_bytes;
    out->ota_capable = ucp_fw_ota_capable;
    out->ota_active  = ucp_fw_ota_active;
    out->ota_slot    = ucp_fw_ota_slot;
    out->reserved    = 0u;
    return 0;
}

static int ucp_host_fw_ota(void *user, const coproc_cmd_fw_ota_t *cmd,
                           const uint8_t *data, uint16_t data_len,
                           coproc_rsp_fw_ota_t *out) {
    (void)user;
    out->written = ucp_fw_ota_written;
    out->crc32   = ~ucp_fw_ota_crc;
    if (!ucp_fw_ota_capable) {
        out->status = COPROC_OTA_ST_UNSUPPORTED;
        return 0;
    }
    if (cmd->op == COPROC_OTA_OP_BEGIN) {
        if (cmd->arg1 == 0u || cmd->arg1 > 0xE0000u) {
            out->status = COPROC_OTA_ST_BAD_SIZE;
            return 0;
        }
        ucp_fw_ota_active  = 1u;
        ucp_fw_ota_exp_bld = cmd->arg0;
        ucp_fw_ota_total   = cmd->arg1;
        ucp_fw_ota_written = 0u;
        ucp_fw_ota_crc     = 0xFFFFFFFFu;
        out->status  = COPROC_OTA_ST_OK;
        out->written = 0u;
        out->crc32   = 0u;
        return 0;
    }
    if (cmd->op == COPROC_OTA_OP_ABORT) {
        ucp_fw_ota_active = 0u;
        ucp_fw_ota_written = 0u;
        out->status = COPROC_OTA_ST_OK;
        return 0;
    }
    if (!ucp_fw_ota_active) {
        out->status = COPROC_OTA_ST_BAD_STATE;
        return 0;
    }
    if (cmd->op == COPROC_OTA_OP_WRITE) {
        if (cmd->arg0 != ucp_fw_ota_written ||
            (uint32_t)data_len > ucp_fw_ota_total - ucp_fw_ota_written) {
            out->status = COPROC_OTA_ST_BAD_OFFSET;
            return 0;
        }
        if (ucp_fw_ota_written == 0u && data_len > 0u && data[0] != 0xE9u) {
            out->status = COPROC_OTA_ST_BAD_MAGIC;
            return 0;
        }
        ucp_fw_ota_crc = ucp_crc32_update(ucp_fw_ota_crc, data, data_len);
        ucp_fw_ota_written += data_len;
        out->status  = COPROC_OTA_ST_OK;
        out->written = ucp_fw_ota_written;
        out->crc32   = ~ucp_fw_ota_crc;
        return 0;
    }
    if (cmd->op == COPROC_OTA_OP_FINISH) {
        uint32_t final_crc = ~ucp_fw_ota_crc;
        if (ucp_fw_ota_written != ucp_fw_ota_total) {
            out->status = COPROC_OTA_ST_BAD_SIZE;
            return 0;
        }
        if (cmd->arg0 != 0u && final_crc != cmd->arg0) {
            out->status = COPROC_OTA_ST_CRC_MISMATCH;
            ucp_fw_ota_active = 0u;
            return 0;
        }
        ucp_fw_ota_active = 0u;
        ucp_fw_ota_slot ^= 1u;
        if (ucp_fw_ota_exp_bld) {
            ucp_fw_build_id = ucp_fw_ota_exp_bld;
            ucp_fw_ota_applied = 1u;
        }
        out->status  = COPROC_OTA_ST_OK;
        out->written = ucp_fw_ota_written;
        out->crc32   = final_crc;
        return 0;
    }
    out->status = COPROC_OTA_ST_BAD_STATE;
    return 0;
}

static int ucp_host_diag_page(void *user, uint8_t page, uint8_t out[24], uint8_t *total_pages) {
    (void)user;
    if (total_pages) *total_pages = 1u;
    if (page != 0u) return -1;
    memset(out, 0, 24);
    uint32_t bld = ucp_fw_current_build_id();
    out[0] = (uint8_t)(bld);
    out[1] = (uint8_t)(bld >> 8);
    out[2] = (uint8_t)(bld >> 16);
    out[3] = (uint8_t)(bld >> 24);
    return 0;
}

static coproc_sys_bl6_info_t ucp_host_bl6 = { 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, {0}, {0} };

static void ucp_parse_mac_str(const char *s, uint8_t out[6]) {
    memset(out, 0, 6);
    if (!s || !s[0]) return;
    unsigned v[6] = {0, 0, 0, 0, 0, 0};
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
        for (int i = 0; i < 6; i++) out[i] = (uint8_t)(v[i] & 0xFFu);
    }
}

static uint32_t ucp_parse_ipv4_be(const char *s, uint32_t fallback_be) {
    if (!s || !s[0]) return fallback_be;
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 &&
        a <= 255u && b <= 255u && c <= 255u && d <= 255u) {
        return htonl((a << 24) | (b << 16) | (c << 8) | d);
    }
    return fallback_be;
}

static int ucp_host_sys_ctl(void *user, const coproc_cmd_sys_ctl_t *cmd,
                            const uint8_t *data, uint16_t data_len,
                            uint8_t *out_status, uint8_t *out_buf,
                            uint16_t out_cap, uint16_t *out_len) {
    (void)user;
    if (!cmd || !out_status || !out_len) return -1;
    *out_len = 0u;
    *out_status = COPROC_SYS_ST_UNSUPPORTED;
    cu_state_esp_t *es = cu_esp_get_state();
    switch (cmd->op) {
        case COPROC_SYS_LINK_STATUS: {
            if (out_cap < sizeof(coproc_sys_link_status_t)) {
                *out_status = COPROC_SYS_ST_FAILED; return 0;
            }
            coproc_sys_link_status_t st;
            memset(&st, 0, sizeof(st));
            if (es) {
                st.saved = es->uzenet_link_enabled ? 1u : 0u;
                st.state = es->translink_state;
                st.kind  = es->uzenet_link_kind;
                st.port  = es->uzenet_link_port;
                st.keepalive = es->uzenet_link_keepalive;
                size_t hl = strlen((const char *)es->uzenet_link_host);
                if (hl >= sizeof(st.host)) hl = sizeof(st.host) - 1u;
                memcpy(st.host, es->uzenet_link_host, hl);
            }
            memcpy(out_buf, &st, sizeof(st));
            *out_len = (uint16_t)sizeof(st);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_LINK_START:
            *out_status = cu_esp_unlink_start() ? COPROC_SYS_ST_OK : COPROC_SYS_ST_FAILED;
            return 0;
        case COPROC_SYS_LINK_SAVE: {
            if (!es || data_len < sizeof(coproc_sys_link_save_t) + 1u) {
                *out_status = COPROC_SYS_ST_BAD_ARG; return 0;
            }
            coproc_sys_link_save_t ls;
            memcpy(&ls, data, sizeof(ls));
            size_t hl = (size_t)(data_len - sizeof(ls));
            while (hl > 0u && data[sizeof(ls) + hl - 1u] == 0u) hl--;
            if ((ls.kind != 1u && ls.kind != 2u) || ls.port == 0u || hl == 0u || hl >= sizeof(es->uzenet_link_host)) {
                *out_status = COPROC_SYS_ST_BAD_ARG; return 0;
            }
            es->uzenet_link_enabled = 1u;
            es->uzenet_link_kind = ls.kind;
            es->uzenet_link_port = ls.port;
            es->uzenet_link_keepalive = ls.keepalive;
            es->uzenet_link_reconnect = ls.reconnect ? ls.reconnect : 10u;
            es->uzenet_link_auth = ls.auth;
            es->uzenet_link_pki = ls.pki;
            es->uzenet_link_ca = ls.ca;
            memcpy(es->uzenet_link_host, data + sizeof(ls), hl);
            es->uzenet_link_host[hl] = '\0';
            if (es->translink_state == 0u || es->translink_state == 3u) es->translink_state = 1u;
            cu_esp_save_config();
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_LINK_DEL:
            if (es) {
                es->uzenet_link_enabled = 0u;
                es->uzenet_link_kind = 0u;
                es->uzenet_link_port = 0u;
                es->uzenet_link_keepalive = 0u;
                es->uzenet_link_reconnect = 0u;
                es->uzenet_link_auth = 0u;
                es->uzenet_link_pki = 0u;
                es->uzenet_link_ca = 0u;
                es->uzenet_link_host[0] = '\0';
                if (es->translink_state == 1u || es->translink_state == 3u) es->translink_state = 0u;
                cu_esp_save_config();
            }
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_CRASH_GET: {
            if (out_cap < sizeof(coproc_sys_crash_t)) {
                *out_status = COPROC_SYS_ST_FAILED; return 0;
            }
            memset(out_buf, 0, sizeof(coproc_sys_crash_t));
            *out_len = (uint16_t)sizeof(coproc_sys_crash_t);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_CRASH_CLEAR:
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_SSL_INFO: {
            if (out_cap < sizeof(coproc_sys_ssl_info_t)) {
                *out_status = COPROC_SYS_ST_FAILED; return 0;
            }
            memset(out_buf, 0, sizeof(coproc_sys_ssl_info_t));
            *out_len = (uint16_t)sizeof(coproc_sys_ssl_info_t);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_BL6_GET:
            if (out_cap < sizeof(ucp_host_bl6)) {
                *out_status = COPROC_SYS_ST_FAILED; return 0;
            }
            memcpy(out_buf, &ucp_host_bl6, sizeof(ucp_host_bl6));
            *out_len = (uint16_t)sizeof(ucp_host_bl6);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_SET_RETURN: {
            ucp_host_bl6.return_sticky = (cmd->flags & 1u) ? 1u : 0u;
            size_t n = data_len;
            if (n >= sizeof(ucp_host_bl6.return_rom)) n = sizeof(ucp_host_bl6.return_rom) - 1u;
            memset(ucp_host_bl6.return_rom, 0, sizeof(ucp_host_bl6.return_rom));
            if (n) memcpy(ucp_host_bl6.return_rom, data, n);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_BL6_SET_BOOT: {
            size_t n = data_len;
            if (n >= sizeof(ucp_host_bl6.boot_target)) n = sizeof(ucp_host_bl6.boot_target) - 1u;
            memset(ucp_host_bl6.boot_target, 0, sizeof(ucp_host_bl6.boot_target));
            if (n) memcpy(ucp_host_bl6.boot_target, data, n);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_BL6_SET_PRESENCE:
            ucp_host_bl6.presence = (cmd->flags & 1u) ? 1u : 0u;
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_SET_THEME:
            ucp_host_bl6.theme_preset = cmd->flags;
            if (data_len >= 3u) {
                ucp_host_bl6.custom_fg = data[0];
                ucp_host_bl6.custom_bg = data[1];
                ucp_host_bl6.custom_accent = data[2];
            }
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_SET_PUSH:
            ucp_host_bl6.lan_push = (cmd->flags & 1u) ? 1u : 0u;
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_PKI_INFO: {
            if (out_cap < sizeof(coproc_sys_pki_info_t)) {
                *out_status = COPROC_SYS_ST_FAILED; return 0;
            }
            coproc_sys_pki_info_t pi;
            memset(&pi, 0, sizeof(pi));
            pi.slot = cmd->flags;
            const char *path = NULL;
            if (es) {
                if (cmd->flags == 0u) path = (const char *)es->ssl_ca_path[1];
                else if (cmd->flags == 1u) path = (const char *)es->ssl_pki_cert_path[0];
                else if (cmd->flags == 2u) path = (const char *)es->ssl_pki_key_path[0];
            }
            if (path && path[0]) {
                FILE *f = fopen(path, "rb");
                if (f) {
                    fseek(f, 0, SEEK_END);
                    long sz = ftell(f);
                    fclose(f);
                    if (sz > 0) {
                        pi.present = 1u;
                        pi.valid_hdr = 1u;
                        pi.valid_pem = 1u;
                        pi.item_count = 1u;
                        pi.image_bytes = (uint16_t)(sz > 65535L ? 65535u : (uint16_t)sz);
                    }
                }
            }
            memcpy(out_buf, &pi, sizeof(pi));
            *out_len = (uint16_t)sizeof(pi);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_WIFI_INFO: {
            if (out_cap < sizeof(coproc_sys_wifi_info_t)) {
                *out_status = COPROC_SYS_ST_FAILED; return 0;
            }
            coproc_sys_wifi_info_t wi;
            memset(&wi, 0, sizeof(wi));
            if (es) {
                wi.connected = (!ucp_stopped_wifi && (es->state & ESP_AP_CONNECTED)) ? 1u : 0u;
                wi.rssi = wi.connected ? (es->wifi_rssi ? (int8_t)es->wifi_rssi : (int8_t)-45) : (int8_t)0;
                wi.channel = es->wifi_channel ? es->wifi_channel : 6u;
                wi.ntp_synced = 1u;
                wi.ip4 = ucp_parse_ipv4_be((const char *)es->station_ip, htonl(0x7F000001u));
                wi.gw4 = ucp_parse_ipv4_be((const char *)es->station_gateway, htonl(0x7F000001u));
                ucp_parse_mac_str((const char *)es->station_mac, wi.mac);
                size_t sl = strlen((const char *)es->wifi_name);
                if (sl > sizeof(wi.ssid)) sl = sizeof(wi.ssid);
                wi.ssid_len = (uint8_t)sl;
                if (sl) memcpy(wi.ssid, es->wifi_name, sl);
            }
            memcpy(out_buf, &wi, sizeof(wi));
            *out_len = (uint16_t)sizeof(wi);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_WIFI_JOIN: {
            if (!es || data_len < 2u) { *out_status = COPROC_SYS_ST_BAD_ARG; return 0; }
            uint8_t sl = data[0], pl = data[1];
            if ((uint16_t)(2u + sl + pl) > data_len || sl == 0u || sl >= sizeof(es->wifi_name) || pl >= sizeof(es->wifi_pass)) {
                *out_status = COPROC_SYS_ST_BAD_ARG; return 0;
            }
            memcpy(es->wifi_name, data + 2u, sl);
            es->wifi_name[sl] = '\0';
            if (pl) memcpy(es->wifi_pass, data + 2u + sl, pl);
            es->wifi_pass[pl] = '\0';
            es->state |= ESP_AP_CONNECTED;
            if (cmd->flags & 1u) cu_esp_save_config();
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        default:
            return 0;
    }
}

#if defined(ENABLE_REMOTE_ROMS_LIBCURL) && !defined(__EMSCRIPTEN__)
typedef struct {
    uint32_t flash_off;
    uint32_t max_bytes;
    uint32_t done;
    int      err;
} ucp_curl_fetch_t;

static size_t ucp_curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    ucp_curl_fetch_t *st = (ucp_curl_fetch_t *)userdata;
    size_t n = size * nmemb;
    if (n == 0u) return 0u;
    if (st->done + n > st->max_bytes) { st->err = 4; return 0u; }
    size_t pos = 0u;
    while (pos < n) {
        uint16_t chunk = (uint16_t)((n - pos > 4096u) ? 4096u : (n - pos));
        if (ucp_host_flash_write(NULL, st->flash_off + st->done, (const uint8_t *)ptr + pos, chunk) != 0) {
            st->err = 6;
            return 0u;
        }
        st->done += chunk;
        pos += chunk;
    }
    return n;
}
#endif

static int ucp_host_net_fetch(void *user, const void *cmd_fetch, const char *url,
                              uint32_t flash_off, uint32_t max_bytes, void *out_fetch) {
    (void)user;
    const coproc_cmd_net_fetch_t *cmd = (const coproc_cmd_net_fetch_t *)cmd_fetch;
    coproc_rsp_net_fetch_t *rsp = (coproc_rsp_net_fetch_t *)out_fetch;
    if (cmd->op == COPROC_NFETCH_OP_STATUS || cmd->op == COPROC_NFETCH_OP_ABORT) {
        rsp->state = COPROC_NFETCH_ST_IDLE;
        return 0;
    }
    if (ucp_stopped_wifi || !url || !url[0] || max_bytes == 0u ||
        (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 2u;
        return -1;
    }
#if defined(ENABLE_REMOTE_ROMS_LIBCURL) && !defined(__EMSCRIPTEN__)
    CURL *curl = curl_easy_init();
    if (!curl) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 2u;
        return -1;
    }
    ucp_curl_fetch_t st = { flash_off, max_bytes, 0u, 0 };
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, ucp_curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &st);
    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    rsp->http_status = (uint16_t)(code > 0 ? code : 0);
    rsp->bytes_done = st.done;
    rsp->bytes_total = st.done ? st.done : cmd->expected_len;
    if (code != 200L) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 3u;
        return -1;
    }
    if (res != CURLE_OK || st.err != 0 || st.done == 0u) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = (uint8_t)(st.err ? st.err : 2u);
        return -1;
    }
    rsp->state = COPROC_NFETCH_ST_DONE;
    return 0;
#else
    (void)flash_off;
    rsp->state = COPROC_NFETCH_ST_ERR;
    rsp->err_code = 1u;
    return -1;
#endif
}

#if !defined(__EMSCRIPTEN__)
static ucp_sock_t ucp_host_vm_sock = UCP_INVALID_SOCK;

static void ucp_host_vm_net_close(void) {
    if (ucp_host_vm_sock != UCP_INVALID_SOCK) {
        ucp_sock_close(ucp_host_vm_sock);
        ucp_host_vm_sock = UCP_INVALID_SOCK;
    }
}

static int32_t ucp_host_vm_net(void *user, uint8_t op, uint32_t a, uint32_t b, uint32_t c,
                               uint8_t *buf, uint32_t buf_len) {
    (void)user;
    if (op == COPROC_VM_NET_CLOSE) { ucp_host_vm_net_close(); return 0; }
    if (ucp_stopped_wifi) return -1;
    if (op == COPROC_VM_NET_MY_IP) {
        ucp_sock_t fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd == UCP_INVALID_SOCK) return (int32_t)htonl(0x7F000001u);
        struct sockaddr_in dst, loc;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons(53);
        dst.sin_addr.s_addr = htonl(0x01010101u);
        uint32_t ip = htonl(0x7F000001u);
        if (connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0) {
            socklen_t sl = sizeof(loc);
            if (getsockname(fd, (struct sockaddr *)&loc, &sl) == 0 && loc.sin_addr.s_addr != 0u) {
                ip = loc.sin_addr.s_addr;
            }
        }
        ucp_sock_close(fd);
        return (int32_t)ip;
    }
    if (op == COPROC_VM_NET_OPEN_TCP || op == COPROC_VM_NET_OPEN_UDP) {
        ucp_host_vm_net_close();
        if (!a || !b || b > 65535u) return -22;
        ucp_sock_t fd = socket(AF_INET, op == COPROC_VM_NET_OPEN_UDP ? SOCK_DGRAM : SOCK_STREAM, 0);
        if (fd == UCP_INVALID_SOCK) return -1;
        uint32_t ms = (c >= 200u && c <= 5000u) ? c : 2000u;
        struct sockaddr_in dst;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons((uint16_t)b);
        dst.sin_addr.s_addr = a;
        int ok = 0;
        if (op == COPROC_VM_NET_OPEN_TCP) {
#ifdef _WIN32
            u_long nb = 1;
            ioctlsocket(fd, FIONBIO, &nb);
            int cr = connect(fd, (struct sockaddr *)&dst, sizeof(dst));
            if (cr == 0) {
                ok = 1;
            } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
                fd_set wf; FD_ZERO(&wf); FD_SET(fd, &wf);
                struct timeval tv; tv.tv_sec = (long)(ms / 1000u); tv.tv_usec = (long)((ms % 1000u) * 1000u);
                int so_err = 0; int sl = (int)sizeof(so_err);
                if (select(0, NULL, &wf, NULL, &tv) > 0 &&
                    getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&so_err, &sl) == 0 && so_err == 0)
                    ok = 1;
            }
            nb = 0;
            if (ok) ioctlsocket(fd, FIONBIO, &nb);
#else
            int fl = fcntl(fd, F_GETFL, 0);
            if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
            int cr = connect(fd, (struct sockaddr *)&dst, sizeof(dst));
            if (cr == 0) {
                ok = 1;
            } else if (errno == EINPROGRESS) {
                fd_set wf; FD_ZERO(&wf); FD_SET(fd, &wf);
                struct timeval tv; tv.tv_sec = (time_t)(ms / 1000u); tv.tv_usec = (suseconds_t)((ms % 1000u) * 1000u);
                int so_err = 0; socklen_t sl = sizeof(so_err);
                if (select(fd + 1, NULL, &wf, NULL, &tv) > 0 &&
                    getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &sl) == 0 && so_err == 0)
                    ok = 1;
            }
            if (ok && fl >= 0) (void)fcntl(fd, F_SETFL, fl);
#endif
        } else {
            ok = (connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0);
        }
        if (!ok) { ucp_sock_close(fd); return -110; }
#ifdef _WIN32
        DWORD wms = (DWORD)ms;
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&wms, sizeof(wms));
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&wms, sizeof(wms));
#else
        struct timeval tv; tv.tv_sec = (time_t)(ms / 1000u); tv.tv_usec = (suseconds_t)((ms % 1000u) * 1000u);
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
        ucp_host_vm_sock = fd;
        return 0;
    }
    if (ucp_host_vm_sock == UCP_INVALID_SOCK) return -9;
    if (op == COPROC_VM_NET_SEND) {
        int r = (int)send(ucp_host_vm_sock, (const char *)buf, (int)buf_len, 0);
        return (r >= 0) ? (int32_t)r : -5;
    }
    if (op == COPROC_VM_NET_RECV) {
#ifdef _WIN32
        if (c & 1u) { u_long nb = 1; ioctlsocket(ucp_host_vm_sock, FIONBIO, &nb); }
        int r = (int)recv(ucp_host_vm_sock, (char *)buf, (int)buf_len, 0);
        int e = (r < 0) ? WSAGetLastError() : 0;
        if (c & 1u) { u_long nb = 0; ioctlsocket(ucp_host_vm_sock, FIONBIO, &nb); }
        return (r >= 0) ? (int32_t)r : ((e == WSAEWOULDBLOCK) ? -11 : -5);
#else
        int r = (int)recv(ucp_host_vm_sock, buf, buf_len, (c & 1u) ? MSG_DONTWAIT : 0);
        return (r >= 0) ? (int32_t)r : ((errno == EAGAIN || errno == EWOULDBLOCK) ? -11 : -5);
#endif
    }
    return -38;
}
#endif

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
    plat.fw_ota_fn = ucp_host_fw_ota;
    plat.diag_page_fn = ucp_host_diag_page;
    plat.sys_ctl_fn = ucp_host_sys_ctl;
    plat.cpu_mhz = CU_COPROC_ESP_MHZ;
    plat.us_fn = ucp_host_us;
    plat.perf_fn = ucp_host_perf;
    plat.net_fetch_fn = ucp_host_net_fetch;
#if !defined(__EMSCRIPTEN__)
    plat.vm_net_fn = ucp_host_vm_net;
#endif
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
#if !defined(__EMSCRIPTEN__)
    ucp_host_vm_net_close();
#endif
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
        if (ucp_trace_enabled()) {
            fprintf(stderr, "[COPROC_TRACE] OPEN_FAIL baud=%u raw_arena=0x%04X flags=0x%02X\n",
                    (unsigned)target_baud, (unsigned)raw_arena, (unsigned)oflags);
            fflush(stderr);
        }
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
