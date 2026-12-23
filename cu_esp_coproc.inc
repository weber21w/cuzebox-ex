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
#define CU_COPROC_ONLINE_ARENA_BYTES 16384u
#define CU_COPROC_FLASH_BYTES        (4u * 1024u * 1024u)
#define CU_COPROC_ESP_MHZ            160u

static bool          ucp_active;      /* true only in standalone AT+COPROC mode */
static coproc_ctx_t *ucp_ctx;
static coproc_rx_t  *ucp_rx;
static uint8_t      *ucp_flash;
static uint32_t      ucp_rng_state = 0x9E3779B9u;
static uint8_t       ucp_reply_flags;
static uint32_t      ucp_saved_baud;
static int           ucp_pa7_prev = 1;
static bool          ucp_borrowed_client;

/* Deferred reply queue for rough simulated ESP8266 execution latency */
static uint8_t       ucp_tx_q[COPROC_MAX_FRAME_BYTES];
static uint16_t      ucp_tx_q_len;
static uint32_t      ucp_ready_at_cycle;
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
        /* During an active PA7 UzeNet session, never interleave mid-packet with 0x7E frames */
        if (un_session.active && (un_tx_used > 0u || un_ack_low || !un_output_empty())) return;
        un_raw_write(ucp_tx_q, ucp_tx_q_len);
        ucp_tx_pending = false;
        ucp_tx_q_len = 0;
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
            un_raw_write(ucp_tx_q, ucp_tx_q_len);
            if ((int32_t)(ucp_ready_at_cycle - start_cyc) > 0) start_cyc = ucp_ready_at_cycle;
        }
        ucp_tx_pending = false;
        ucp_tx_q_len = 0;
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
    ucp_ready_at_cycle = start_cyc + ucp_esp_to_avr_cycles(esp_cyc);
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
        ucp_flash = (uint8_t *)calloc(1, CU_COPROC_FLASH_BYTES);
        if (!ucp_flash) return -1;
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

static int ucp_host_umx_io(void *user, const coproc_cmd_umx_io_t *cmd,
                           const uint8_t *data, uint16_t data_len,
                           coproc_rsp_umx_io_t *out, uint8_t *out_data,
                           uint16_t out_cap, uint16_t *out_len) {
    (void)user;
    return cu_uzenet_unmux_bridge_io(cmd, data, data_len, out, out_data, out_cap, out_len);
}

static bool ucp_host_ensure(auint mode, auint arena_bytes, bool borrow_net) {
    if (ucp_ctx && ucp_rx) return true;
    coproc_ctx_t *ctx = (coproc_ctx_t *)calloc(1, sizeof(*ctx));
    coproc_rx_t  *rx  = (coproc_rx_t *)calloc(1, sizeof(*rx));
    uint8_t *arena = NULL;
    uint8_t owns_arena = 1;
    if (borrow_net && !un_session.active) {
        memset(&un_client, 0, sizeof(un_client));
        arena = (uint8_t *)&un_client;
        arena_bytes = (auint)sizeof(un_client);
        owns_arena = 0;
        ucp_borrowed_client = true;
    } else {
        if (!arena_bytes) arena_bytes = CU_COPROC_ARENA_BYTES;
        if (arena_bytes < 1024u) arena_bytes = 1024u;
        if (arena_bytes > 65536u) arena_bytes = 65536u;
        arena = (uint8_t *)malloc(arena_bytes);
    }
    if (!ctx || !rx || !arena) {
        if (ucp_borrowed_client) {
            uc_reset(&un_client);
            ucp_borrowed_client = false;
        } else {
            free(arena);
        }
        free(ctx); free(rx);
        return false;
    }
    coproc_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.trng_fn = ucp_host_trng;
    plat.flash_info_fn = ucp_host_flash_info;
    plat.flash_write_fn = ucp_host_flash_write;
    plat.flash_read_fn = ucp_host_flash_read;
    plat.set_baud_fn = ucp_host_set_baud;
    plat.umx_io_fn = ucp_host_umx_io;
    plat.voice_io_fn = ucp_host_voice_io;
    plat.cpu_mhz = CU_COPROC_ESP_MHZ;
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
    ucp_pa7_prev = 1;
    ucp_last_esp_cycles = 0;
    if (ucp_ctx) {
        coproc_ctx_free(ucp_ctx);
        free(ucp_ctx);
        ucp_ctx = NULL;
    }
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

int cu_uzenet_coproc_enter_ex(auint mode, auint param, auint arena_bytes, boole borrow_net) {
    if (!cu_uzenet_enabled() || un_session.active || ucp_active) return -1;
    if (mode != COPROC_XPORT_UART && mode != COPROC_XPORT_HBLANK_1B && mode != COPROC_XPORT_HBLANK_3B)
        return -1;
    if (!ucp_host_ensure(mode, arena_bytes, borrow_net != FALSE)) return -1;
    if (param > 0 && !ucp_saved_baud) {
        cu_state_esp_t *es = cu_esp_get_state();
        if (es) ucp_saved_baud = (uint32_t)es->baud_rate;
    }
    un_raw_write((const uint8_t *)"\r\nOK\r\n", 6u);
    ucp_active = true;
    return 0;
}

int cu_uzenet_coproc_enter(auint mode, auint param, auint arena_bytes) {
    return cu_uzenet_coproc_enter_ex(mode, param, arena_bytes, FALSE);
}

static bool ucp_host_rx_byte(uint8_t byte) {
    if (!ucp_active || !ucp_ctx || !ucp_rx) return false;
    if (coproc_rx_feed(ucp_rx, byte)) {
        ucp_reply_flags = ucp_rx->hdr.flags;
        coproc_handle_packet(ucp_ctx, &ucp_rx->hdr,
                             ucp_rx->buf + COPROC_HDR_SIZE, ucp_host_send);
        if (ucp_ctx && ucp_ctx->exit_requested && !ucp_tx_pending && un_output_empty()) cu_uzenet_coproc_exit();
    }
    return true;
}

/* Idle-boundary 0x7E/0xA5 mux hook for PA7 UzeNet sessions. */
static bool ucp_host_mux_byte(uint8_t byte) {
    if (ucp_rx && ucp_rx->pos > 0) {
        if (coproc_rx_feed(ucp_rx, byte)) {
            ucp_reply_flags = ucp_rx->hdr.flags;
            coproc_handle_packet(ucp_ctx, &ucp_rx->hdr,
                                 ucp_rx->buf + COPROC_HDR_SIZE, ucp_host_send);
            if (ucp_ctx && ucp_ctx->exit_requested && !ucp_tx_pending && un_output_empty()) cu_uzenet_coproc_exit();
        }
        return true;
    }
    if ((byte == COPROC_SYNC_MAGIC || byte == COPROC_SYNC_SHORT) &&
        un_session.rx.count == 0 && !(un_session.rx.flags & 2u)) {
        if (!ucp_host_ensure(COPROC_XPORT_UART, CU_COPROC_ONLINE_ARENA_BYTES, false)) return false;
        (void)coproc_rx_feed(ucp_rx, byte);
        return true;
    }
    return false;
}
