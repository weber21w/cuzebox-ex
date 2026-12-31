#if defined(__XTENSA__) && !defined(__clang__)
#pragma GCC optimize ("Os,no-inline-small-functions,no-inline-functions-called-once")
#endif
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "uzenet_coproc.h"
#include <stdlib.h>
#include <string.h>

#ifndef COPROC_HOT
#  ifdef CONFIG_IDF_TARGET_ESP8266
#    include "esp_attr.h"
#    define COPROC_HOT IRAM_ATTR
#    define COPROC_RO_DRAM DRAM_ATTR
#  else
#    define COPROC_HOT
#    define COPROC_RO_DRAM
#  endif
#endif

/* ESP8266 flash .rodata (0x40200000+) only supports 32-bit aligned loads;
 * l8ui/l16ui/l16si trigger ~80-cycle LoadStoreError exceptions on silicon.
 * Reading 4-byte-aligned const tables through 32-bit words avoids every trap. */
#if defined(CONFIG_IDF_TARGET_ESP8266) && defined(__XTENSA__)
#  define COPROC_ALIGN4 __attribute__((aligned(4)))
static inline uint8_t coproc_ro_u8(const uint8_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 2];
    return (uint8_t)(w >> ((i & 3u) << 3));
}
static inline int8_t coproc_ro_i8(const int8_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 2];
    return (int8_t)(w >> ((i & 3u) << 3));
}
static inline uint16_t coproc_ro_u16(const uint16_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 1];
    return (uint16_t)(w >> ((i & 1u) << 4));
}
static inline int16_t coproc_ro_i16(const int16_t *p, uint32_t i) {
    return (int16_t)coproc_ro_u16((const uint16_t *)(const void *)p, i);
}
#else
#  define COPROC_ALIGN4
#  define coproc_ro_u8(p, i)  ((p)[i])
#  define coproc_ro_i8(p, i)  ((p)[i])
#  define coproc_ro_u16(p, i) ((p)[i])
#  define coproc_ro_i16(p, i) ((p)[i])
#endif

/* Exact 4x4 ordered Bayer threshold (0..15) with zero flash-rodata table reads. */
static inline uint8_t coproc_bayer4(int x, int y) {
    uint32_t ux = (uint32_t)x, uy = (uint32_t)y, xy = ux ^ uy;
    return (uint8_t)(((xy & 1u) << 3) | ((uy & 1u) << 2) | (xy & 2u) | ((uy & 2u) >> 1));
}

/* Speed over size for the few loops that run per pixel row. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#  define COPROC_FAST __attribute__((optimize("O2")))
#else
#  define COPROC_FAST
#endif

#ifndef COPROC_NOINLINE
#  if defined(__XTENSA__) && defined(__GNUC__)
#    define COPROC_NOINLINE __attribute__((noinline))
#  else
#    define COPROC_NOINLINE
#  endif
#endif

/* Portable C reference implementations below remain intact for cuzebox-ex,
 * ESP32-C3, and host tests/sanitizers. On ESP8266 Xtensa LX106, dispatch hot
 * inner loops to hand-optimized assembly in firmware/un_coproc_asm_xtensa.S
 * (verified bit-exact against the C reference by tools/check_xtensa_asm.py). */
#if defined(CONFIG_IDF_TARGET_ESP8266) && defined(__XTENSA__) && !defined(UN_COPROC_C_REF)
#  define UN_COPROC_XTENSA_ASM 1
extern uint32_t un_asm_fnv1a_32(const uint8_t *d, uint32_t n);
extern uint32_t un_asm_crc32_ieee_update(uint32_t c, const uint8_t *d, uint32_t n);
extern int      un_asm_lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                            uint8_t *dst, uint32_t dst_cap);
extern uint16_t un_asm_run4_encode_line(const uint8_t *src, uint16_t len,
                                        uint8_t *dst, uint16_t cap);
extern void     un_asm_apu_to_bus(int32_t *l, int32_t *r, int32_t *e,
                                  const int16_t *o, uint32_t n, int32_t pan);
extern uint32_t un_asm_apu_fm0(uint32_t p, uint32_t pinc, uint32_t dep, int32_t gain,
                               const int16_t *m1, int16_t *o, uint32_t n);
extern void     un_asm_apu_enc_brr4_f01_block(const int8_t blk[16], int8_t *io_s1,
                                              uint8_t dst[9]);
extern void     un_asm_apu_enc_brr4_8_block(int8_t *io_s1, int8_t *io_s2,
                                            const int16_t blk[16], uint8_t out9[9]);
extern uint32_t un_asm_vm_run_fast(coproc_vm_state_t *vm, const uint16_t *code,
                                   uint32_t cwords, uint8_t *data, uint32_t dsz,
                                   uint32_t fuel);
extern uint16_t un_asm_rle_encode_line(const uint8_t *src, uint16_t len,
                                       uint8_t *dst, uint16_t cap);
extern int      un_asm_rle_decode_packbits(const uint8_t *src, uint32_t src_len,
                                           uint8_t *dst, uint32_t dst_cap);
extern uint32_t un_asm_adler32_update(uint32_t c, const uint8_t *d, uint32_t n);
extern uint32_t un_asm_isqrt32(uint32_t x);
extern int16_t  un_asm_sin_q14(uint16_t angle);
extern uint32_t un_asm_apu_lfsr_step(uint32_t st, uint8_t width,
                                     uint32_t tap_mask, uint8_t mode);
extern int      un_asm_coproc_apply_patch(uint8_t *dst, uint16_t dst_cap,
                                          const uint8_t *src, uint16_t src_len,
                                          uint8_t mode);
extern int      un_asm_huff_decode(uint32_t *io_bit_buf, uint8_t *io_bit_cnt,
                                   const uint8_t *src, uint32_t *io_pos,
                                   uint32_t src_n, const uint16_t *tree);
extern int16_t  un_asm_ima4_dec_nib(int16_t *io_pred, uint8_t *io_idx, uint8_t nib);
extern int16_t  un_asm_apu_interp_sample(const int16_t hist[4], uint32_t phase,
                                         uint32_t interp, const int16_t *gauss);
extern int32_t  un_asm_apu_blep(uint32_t ph, uint32_t inc);
extern uint8_t  un_asm_apu_lfsr_sid8(uint32_t st);
extern int16_t  un_asm_apu_lfsr_sample(uint32_t st, uint8_t width, uint8_t mode);
extern uint8_t  un_asm_fb_blend_px(int16_t x, int16_t y, uint8_t dst, uint8_t src,
                                   uint32_t mode_flags_tint);
extern void     un_asm_fb_put_packed(uint8_t *row, uint32_t x, uint32_t y,
                                     uint32_t c, uint32_t mode_bpp, uint32_t tint);
extern uint32_t un_asm_fb_tilemap_4bpp_row(uint8_t *dst_row, const uint8_t *trow,
                                           uint32_t ix, uint32_t px,
                                           uint32_t run, uint32_t transp);
extern uint8_t  un_asm_planar_px(const uint8_t *row, uint8_t fmt, uint8_t bit);
extern int8_t   un_asm_apu_adpcm_fast16_step(uint8_t state, uint8_t code,
                                             uint8_t *next_state, uint32_t is_2bit);
extern int16_t  un_asm_apu_lfo_step(uint16_t *phase, uint8_t shape, uint8_t rate);
extern void     un_asm_rot2_q14(int32_t *a, int32_t *b, int32_t c, int32_t s);
extern void     un_asm_mesh_view(const int32_t m[12], const int16_t v[3], int32_t out[3]);
extern int      un_asm_clip_tri_near(const int32_t in[9], int32_t near_z, int32_t out[12]);
extern void     un_asm_mat3_rot5(int32_t m[15], const int32_t cs[10]);
extern void     un_asm_mesh_proj_batch(const int32_t m[12], const void *verts, uint32_t nv_stride,
                                       const int32_t proj[5], void *vt_out, int32_t zmm[2]);
extern void     un_asm_fb_edge_init(void *e, const int16_t *a, const int16_t *b, int32_t y);
extern void     un_asm_fb_rows_fast(uint8_t *const ptrs[3], void *e, uint32_t y_end,
                                    uint32_t clip_x, uint32_t stride_mode, uint32_t fill_cd);
extern void     un_asm_raster_tex_col(uint8_t *dst, const uint8_t *src, const uint8_t *lt,
                                      uint32_t v, uint32_t dv, uint32_t packed);
extern void     un_asm_raster_tex_span(uint8_t *dst, const uint8_t *tex, const uint8_t *lt,
                                       const uint32_t uv_step[4], uint32_t cnt_l2w_tr,
                                       uint32_t masks);
extern uint8_t  un_asm_portal_eff_light(uint8_t sec_light, int32_t dist_world, int32_t contrast);
extern uint8_t  un_asm_portal_shade_px(const uint8_t *pal, uint32_t cfg,
                                       uint32_t raw_eff, uint32_t xy_wire);
extern void     un_asm_portal_flat_step(const int32_t p[6], uint32_t inv, int32_t out[3]);
extern uint8_t  un_asm_sphere_shade_px(int32_t nx, int32_t ny, int32_t nz,
                                       const int32_t lhv[6], uint32_t col_fl_xy);
extern uint16_t un_asm_atan2_u16(int16_t y, int16_t x);
extern void     un_asm_apu_echo(void *echo_blk, int32_t *e, uint32_t n, uint32_t mv);
extern void     un_asm_apu_finish(int32_t *out, const void *const ptrs[3], void *z,
                                  const void *apu_hdr, uint32_t n_flags);
extern int32_t  un_asm_apu_sine(uint32_t ph, uint32_t ws);
extern uint8_t  un_asm_apu_enc_fast16_sym(uint8_t *io_state, uint8_t *io_accum,
                                          uint8_t target, uint32_t is_2bit);
extern int16_t  un_asm_apu_scale_mix(int16_t *o, void *bus_or_mv, uint32_t m, uint32_t gain_mode);
extern uint32_t un_asm_apu_pinc_mod(uint32_t pinc, int32_t scale, uint32_t sh_add);
extern int16_t  un_asm_apu_brr4_step(int16_t *io_s1_s2, uint32_t hdr, uint32_t b, uint32_t odd);
extern int16_t  un_asm_apu_prec_step(uint8_t *io_state5, uint32_t code, uint32_t mode);
extern void     un_asm_expand_1bpp(uint8_t *dst, uint32_t bits, uint32_t fg, uint32_t bg, uint32_t count);
extern void     un_asm_expand_1bpp_mask(uint8_t *dst, uint8_t *mask, uint32_t bits, uint32_t fg, uint32_t bg);
extern void     un_asm_lut_remap(const uint8_t *src, const uint8_t *lut, uint8_t *dst, uint32_t n);
extern uint32_t un_asm_rotozoom_span(uint8_t *dst, const uint8_t *sh_base, const int32_t uv_step[4],
                                     uint32_t cnt_stride, uint32_t wh_flags, int32_t key_or_neg);
extern void     un_asm_fb_line_8bpp(uint8_t *fb_pixels, uint8_t *dirty_rows, uint32_t fb_w,
                                    uint32_t x0_y0, uint32_t x1_y1, uint32_t color);
extern void     un_asm_btc4_encode_block(const uint8_t *fb, uint32_t wh, uint32_t bx_by, uint8_t out[4]);
extern uint16_t un_asm_rgb_err(uint32_t c1, uint32_t c2);
extern uint16_t un_asm_pack_scanline_124(const uint8_t *src, uint8_t *dst, uint32_t w, uint32_t fmt);
extern uint32_t un_asm_xor_row(const uint8_t *row, const uint8_t *prev, uint8_t *dst, uint32_t n);
extern uint8_t  un_asm_bmscale_sample_px(const uint8_t *srow, uint32_t fmt_lsb, uint32_t plane_sz, uint32_t sx);
extern int      un_asm_vm_cond_true(uint32_t alu_flags, uint32_t cond);
extern void     un_asm_vm_set_zn(coproc_vm_state_t *vm, int32_t v);
extern void     un_asm_vm_set_add(coproc_vm_state_t *vm, uint32_t ua, uint32_t ub, uint32_t ur);
extern void     un_asm_vm_set_sub(coproc_vm_state_t *vm, uint32_t ua, uint32_t ub, uint32_t ur);
extern void     un_asm_apu_env_tick(void *v);
extern void     un_asm_apu_pulse_fast(const uint32_t *pe, int16_t *s, uint32_t n, uint32_t duty);
extern void     un_asm_apu_pulse_blep(const uint32_t *pe, const uint32_t *inc,
                                      int16_t *s, uint32_t n, uint32_t duty);
extern void     un_asm_apu_trisaw_fast(const uint32_t *pe, int16_t *s, uint32_t n,
                                       uint32_t duty, const uint32_t inv[2]);
extern void     un_asm_apu_trisaw_blep(const uint32_t *pe, const uint32_t *inc,
                                       int16_t *s, uint32_t n);
extern void     un_asm_apu_sine_block(const uint32_t *pe, int16_t *s, uint32_t n, uint32_t ws);
extern void     un_asm_apu_sid_combo(void *v, const uint32_t *pe, const uint32_t *inc,
                                     int16_t *s, uint32_t sync_n);
extern uint32_t un_asm_apu_phase_gen(uint32_t *pe, const uint32_t *inc, const int16_t *mv,
                                     uint32_t p, uint32_t dep, uint32_t sync_n);
extern void     un_asm_apu_wraps_block(uint32_t p0, uint32_t phase_inc, const uint32_t *inc,
                                       uint32_t sync_n, uint32_t out_wh[2]);
extern uint16_t un_asm_lz4_8_encode_lines(const uint8_t *src, uint32_t stride_lines,
                                          uint8_t *dst, uint32_t cap,
                                          uint16_t *out_lines_done);
_Static_assert(offsetof(coproc_vm_state_t, alu_flags) == 6,
               "un_asm_vm_run_fast expects alu_flags at offset 6");
_Static_assert(offsetof(coproc_vm_state_t, r) == 8,
               "un_asm_vm_run_fast expects r[0] at offset 8");
#endif

/* =========================================================================
 * Default Allocators & Safe Little-Endian Helpers
 * ========================================================================= */
static void *default_alloc(void *user, size_t n) { (void)user; return malloc(n); }
static void  default_free(void *user, void *p)   { (void)user; free(p); }

static void *cp_alloc(coproc_ctx_t *ctx, size_t n) {
    return ctx->plat.alloc_fn ? ctx->plat.alloc_fn(ctx->plat.user, n) : NULL;
}
static void cp_free(coproc_ctx_t *ctx, void *p) {
    if (p && ctx->plat.free_fn) ctx->plat.free_fn(ctx->plat.user, p);
}

static inline uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}
static inline int16_t rd_i16(const uint8_t *p) { return (int16_t)rd_u16(p); }
static inline uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline int32_t rd_i32(const uint8_t *p) { return (int32_t)rd_u32(p); }
static inline void wr_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)(v >> 8);
}
static inline void wr_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);    p[3] = (uint8_t)(v >> 24);
}

static uint8_t *ensure_scratch(coproc_ctx_t *ctx, uint32_t need) {
    if (ctx->tx_scratch && ctx->tx_scratch_cap >= need) return ctx->tx_scratch;
    uint32_t cap = need < 256u ? 256u : need;
    if (cap > COPROC_MAX_PAYLOAD) cap = COPROC_MAX_PAYLOAD;
    if (need > cap) return NULL;
    uint8_t *mem = (uint8_t *)(ctx->plat.alloc32_fn ? ctx->plat.alloc32_fn(ctx->plat.user, cap) : cp_alloc(ctx, cap));
    if (!mem) return NULL;
    cp_free(ctx, ctx->tx_scratch);
    ctx->tx_scratch = mem;
    ctx->tx_scratch_cap = cap;
    return mem;
}

/* =========================================================================
 * Framing & CRC-8/MAXIM (reflected polynomial 0x8C, init 0x00, 32B nibble LUT)
 * ========================================================================= */
static const uint8_t COPROC_RO_DRAM k_crc8_lo[16] = {
    0x00u, 0x5Eu, 0xBCu, 0xE2u, 0x61u, 0x3Fu, 0xDDu, 0x83u,
    0xC2u, 0x9Cu, 0x7Eu, 0x20u, 0xA3u, 0xFDu, 0x1Fu, 0x41u
};
static const uint8_t COPROC_RO_DRAM k_crc8_hi[16] = {
    0x00u, 0x9Du, 0x23u, 0xBEu, 0x46u, 0xDBu, 0x65u, 0xF8u,
    0x8Cu, 0x11u, 0xAFu, 0x32u, 0xCAu, 0x57u, 0xE9u, 0x74u
};

COPROC_HOT uint8_t coproc_crc8_update(uint8_t crc, uint8_t byte) {
    uint8_t x = (uint8_t)(crc ^ byte);
    return (uint8_t)(k_crc8_lo[x & 0x0Fu] ^ k_crc8_hi[x >> 4]);
}

COPROC_HOT uint8_t coproc_crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t x = (uint8_t)(crc ^ data[i]);
        crc = (uint8_t)(k_crc8_lo[x & 0x0Fu] ^ k_crc8_hi[x >> 4]);
    }
    return crc;
}

uint16_t coproc_encode_frame(uint8_t opcode, uint8_t seq, uint8_t flags,
                             const void *payload, uint16_t len,
                             uint8_t *out_buf, uint16_t out_cap) {
    uint32_t ftr = (flags & COPROC_FLAG_NO_CRC) ? 0u : COPROC_FTR_SIZE;
    uint32_t total = (uint32_t)COPROC_HDR_SIZE + len + ftr;
    if (!out_buf || len > COPROC_MAX_PAYLOAD || total > out_cap) return 0;
    out_buf[0] = COPROC_SYNC_MAGIC;
    out_buf[1] = opcode;
    out_buf[2] = seq;
    out_buf[3] = flags;
    wr_u16(out_buf + 4, len);
    if (len > 0 && payload) memcpy(out_buf + COPROC_HDR_SIZE, payload, len);
    if (ftr) out_buf[COPROC_HDR_SIZE + len] = coproc_crc8(out_buf, COPROC_HDR_SIZE + len);
    return (uint16_t)total;
}

uint16_t coproc_encode_short(uint8_t opcode, const void *payload, uint8_t len,
                             uint8_t *out_buf, uint16_t out_cap) {
    uint32_t total = (uint32_t)COPROC_SHORT_HDR_SIZE + len;
    if (!out_buf || total > out_cap) return 0;
    out_buf[0] = COPROC_SYNC_SHORT;
    out_buf[1] = opcode;
    out_buf[2] = len;
    if (len > 0 && payload) memcpy(out_buf + COPROC_SHORT_HDR_SIZE, payload, len);
    return (uint16_t)total;
}

void coproc_rx_reset(coproc_rx_t *rx) {
    rx->pos = 0;
    rx->expected = 0;
}

int coproc_rx_feed(coproc_rx_t *rx, uint8_t byte) {
    if (rx->pos == 0) {
        if (byte == COPROC_SYNC_MAGIC) {
            rx->buf[0] = byte;
            rx->pos = 1;
            rx->expected = COPROC_HDR_SIZE;
        } else if (byte == COPROC_SYNC_SHORT) {
            rx->buf[0] = byte;
            rx->pos = 1;
            rx->expected = COPROC_SHORT_HDR_SIZE;
        }
        return 0;
    }
    rx->buf[rx->pos++] = byte;
    if (rx->buf[0] == COPROC_SYNC_SHORT && rx->pos == COPROC_SHORT_HDR_SIZE &&
        rx->expected == COPROC_SHORT_HDR_SIZE) {
        uint16_t plen = rx->buf[2];
        rx->hdr.magic  = COPROC_SYNC_SHORT;
        rx->hdr.opcode = rx->buf[1];
        rx->hdr.seq    = 0u;
        rx->hdr.flags  = COPROC_FLAG_NO_CRC;
        rx->hdr.length = plen;
        /* Place short-frame payload at COPROC_HDR_SIZE so all callers stay unchanged. */
        rx->pos = COPROC_HDR_SIZE;
        rx->expected = (uint16_t)(COPROC_HDR_SIZE + plen);
        if (rx->pos < rx->expected) return 0;
    } else if (rx->buf[0] == COPROC_SYNC_MAGIC && rx->pos == COPROC_HDR_SIZE) {
        uint16_t plen = rd_u16(rx->buf + 4);
        if (plen > COPROC_MAX_PAYLOAD) {
            coproc_rx_reset(rx);
            if (byte == COPROC_SYNC_MAGIC) { rx->buf[0] = byte; rx->pos = 1; rx->expected = COPROC_HDR_SIZE; }
            else if (byte == COPROC_SYNC_SHORT) { rx->buf[0] = byte; rx->pos = 1; rx->expected = COPROC_SHORT_HDR_SIZE; }
            return 0;
        }
        rx->hdr.magic  = rx->buf[0];
        rx->hdr.opcode = rx->buf[1];
        rx->hdr.seq    = rx->buf[2];
        rx->hdr.flags  = rx->buf[3];
        rx->hdr.length = plen;
        uint16_t ftr = (rx->hdr.flags & COPROC_FLAG_NO_CRC) ? 0u : COPROC_FTR_SIZE;
        rx->expected = (uint16_t)(COPROC_HDR_SIZE + plen + ftr);
        if (rx->pos < rx->expected) return 0;
    }
    if (rx->pos >= rx->expected) {
        int ok = 1;
        if (!(rx->hdr.flags & COPROC_FLAG_NO_CRC)) {
            uint16_t body = (uint16_t)(COPROC_HDR_SIZE + rx->hdr.length);
            ok = (rx->buf[body] == coproc_crc8(rx->buf, body)) ? 1 : 0;
        }
        rx->pos = 0;
        rx->expected = 0;
        return ok;
    }
    return 0;
}

size_t coproc_rx_feed_buf(coproc_rx_t *rx, const uint8_t *data, size_t len, int *got_pkt) {
    size_t consumed = 0u;
    if (got_pkt) *got_pkt = 0;
    if (!rx || !data || len == 0u) return 0u;
    while (consumed < len) {
        if (rx->pos >= COPROC_HDR_SIZE && rx->expected > rx->pos) {
            uint16_t need = (uint16_t)(rx->expected - rx->pos);
            size_t avail = len - consumed;
            size_t take = (avail < (size_t)need) ? avail : (size_t)need;
            memcpy(rx->buf + rx->pos, data + consumed, take);
            rx->pos = (uint16_t)(rx->pos + take);
            consumed += take;
            if (rx->pos >= rx->expected) {
                int ok = 1;
                if (!(rx->hdr.flags & COPROC_FLAG_NO_CRC)) {
                    uint16_t body = (uint16_t)(COPROC_HDR_SIZE + rx->hdr.length);
                    ok = (rx->buf[body] == coproc_crc8(rx->buf, body)) ? 1 : 0;
                }
                rx->pos = 0u;
                rx->expected = 0u;
                if (ok) {
                    if (got_pkt) *got_pkt = 1;
                    return consumed;
                }
            }
        } else {
            if (coproc_rx_feed(rx, data[consumed++])) {
                if (got_pkt) *got_pkt = 1;
                return consumed;
            }
        }
    }
    return consumed;
}

/* =========================================================================
 * Context Lifecycle & Arena Helpers
 * ========================================================================= */
static void cpu_ext_free(coproc_ctx_t *ctx) {
    if (!ctx || !ctx->cpu_ext) return;
    cp_free(ctx, ctx->cpu_ext->flash_cache);
    cp_free(ctx, ctx->cpu_ext);
    ctx->cpu_ext = NULL;
}

static void coproc_vm_xip_invalidate(coproc_ctx_t *ctx) {
    for (uint8_t i = 0; i < COPROC_VM_XIP_LINES; i++) ctx->vm_xip_tag[i] = 0xFFFFFFFFu;
    ctx->vm_xip_lru = 0u;
}

void coproc_ctx_reset_arena(coproc_ctx_t *ctx) {
    cp_free(ctx, ctx->infs);
    ctx->infs = NULL;
    ctx->arena_used = 0;
    memset(ctx->slots, 0, sizeof(ctx->slots));
    ctx->vm_xip_base = 0u;
    ctx->vm_xip_bytes = 0u;
    ctx->vm_ro_flash_base = 0u;
    ctx->vm_ro_flash_bytes = 0u;
    coproc_vm_xip_invalidate(ctx);
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
    coproc_pager_reset(&ctx->pager, COPROC_PAGER_OFF, 0, 0, 0, 0);
#else
    memset(&ctx->pager, 0, sizeof(ctx->pager));
#endif
    if (ctx->beam) ctx->beam->enabled = 0u;
    if (ctx->rl) memset(ctx->rl, 0, sizeof(coproc_raster_layer_t) * 6u + 4u);
    if (ctx->cpu_ext) {
        ctx->cpu_ext->mem_map_enabled = 0u;
        ctx->cpu_ext->flash_cache_valid_mask = 0u;
        ctx->cpu_ext->io_vm_started = 0u;
        ctx->cpu_ext->watch_dirty_mask = 0u;
        ctx->cpu_ext->addr_map_count = 0u;
    }
}

void coproc_ctx_init(coproc_ctx_t *ctx, const coproc_platform_t *plat,
                     uint8_t *arena_mem, uint32_t arena_bytes) {
    memset(ctx, 0, sizeof(*ctx));
    if (plat) ctx->plat = *plat;
    if (!ctx->plat.alloc_fn) ctx->plat.alloc_fn = default_alloc;
    if (!ctx->plat.free_fn)  ctx->plat.free_fn  = default_free;
    ctx->xport_mode = COPROC_XPORT_UART;
    ctx->arena = arena_mem;
    ctx->arena_cap = arena_bytes;
    ctx->fb_fmt = COPROC_FMT_8BPP;
    ctx->light_slot = 0xFFu;
    ctx->scanline_slot = 0xFFu;
    ctx->ham_base[0] = 0x00u; ctx->ham_base[1] = 0x49u;
    ctx->ham_base[2] = 0x92u; ctx->ham_base[3] = 0xFFu;
    ctx->ham_r[0] = 0; ctx->ham_r[1] = 2; ctx->ham_r[2] = 5; ctx->ham_r[3] = 7;
    ctx->ham_g[0] = 0; ctx->ham_g[1] = 2; ctx->ham_g[2] = 5; ctx->ham_g[3] = 7;
    coproc_ctx_reset_arena(ctx);
}

static void fb_put(coproc_ctx_t *ctx, int16_t x, int16_t y, uint8_t c);
static void fb_clear_all(coproc_ctx_t *ctx, uint8_t color);
static void fb_circle(coproc_ctx_t *ctx, int16_t cx, int16_t cy, uint8_t r, uint8_t c, uint8_t flags);

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static void ctx_mmio_fb_action(void *vctx, uint8_t cmd, uint8_t x, uint8_t y,
                               uint8_t col, uint8_t rad) {
    coproc_ctx_t *ctx = (coproc_ctx_t *)vctx;
    if (!ctx || !ctx->fb_pixels) return;
    if (cmd == 1u) fb_put(ctx, (int16_t)x, (int16_t)y, col);
    else if (cmd == 2u) fb_circle(ctx, (int16_t)x, (int16_t)y, rad, col, 0);
    else if (cmd == 3u) fb_clear_all(ctx, col);
}
#endif

typedef struct coproc_apu_state_s coproc_apu_state_t;
static void coproc_apu_free(coproc_ctx_t *ctx);
static void coproc_apu_invalidate_cache(coproc_ctx_t *ctx);
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static void coproc_apu_reset_enc(coproc_ctx_t *ctx);
#endif
static uint8_t coproc_exec_apu_write(coproc_ctx_t *ctx, const uint8_t *p, uint16_t len);
static void cmd_flash_slot(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *payload, coproc_send_fn_t send_fn);
static void cmd_flash_kv(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *payload, coproc_send_fn_t send_fn);
static void cmd_net_fetch_flash(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *payload, coproc_send_fn_t send_fn);
static void cmd_perf(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *payload, coproc_send_fn_t send_fn);
static void cmd_apu_config(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_apu_write(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_apu_render(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_voice_apu_tick(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static uint8_t apu_render_into(coproc_ctx_t *ctx, uint16_t req_samples, uint8_t req_fmt,
                               uint8_t rflags, uint8_t *dst, uint16_t dst_cap,
                               uint16_t *out_samples, uint8_t *out_fmt,
                               uint16_t *out_bytes, uint8_t *out_amask);
static void cmd_state_snap(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_apu_sample_map(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_apu_spatial(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_apu_mmio_bind(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_phys_batch(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_proc_gen(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_lightmap(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_portal_render(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);
static void cmd_lockstep(coproc_ctx_t *ctx, const coproc_hdr_t *hdr, const uint8_t *p, coproc_send_fn_t fn);

static void switch_engine(coproc_ctx_t *ctx, uint8_t next) {
    if (ctx->engine_kind == next) return;
    if (ctx->engine_kind == COPROC_ENGINE_FIBERS && ctx->exec.fibers) {
        cp_free(ctx, ctx->exec.fibers);
        ctx->exec.fibers = NULL;
    }
    memset(&ctx->exec, 0, sizeof(ctx->exec));
    ctx->vm_tick_pc = 0u;
    ctx->engine_kind = next;
}

void coproc_ctx_free(coproc_ctx_t *ctx) {
    switch_engine(ctx, COPROC_ENGINE_NONE);
    if (ctx->owns_arena) cp_free(ctx, ctx->arena);
    cp_free(ctx, ctx->fb_pixels);
    cp_free(ctx, ctx->fb_prev);
    cp_free(ctx, ctx->fb_zbuf);
    cp_free(ctx, ctx->col_clip);
    ctx->col_clip = NULL;
    ctx->light_slot = 0xFFu;
    ctx->light_count = 0u;
    ctx->scanline_slot = 0xFFu;
    ctx->scanline_flags = 0u;
    ctx->scanline_off = 0u;
    ctx->scanline_count = 0u;
    cp_free(ctx, ctx->tx_scratch);
    cp_free(ctx, ctx->async_buf);
    cp_free(ctx, ctx->pa7_stage);
    cp_free(ctx, ctx->mmio.log_buf);
    cp_free(ctx, ctx->beam);
    cp_free(ctx, ctx->rl);
    cp_free(ctx, ctx->vm_xip_cache);
    cp_free(ctx, ctx->lockstep);
    cp_free(ctx, ctx->infs);
    ctx->infs = NULL;
    cpu_ext_free(ctx);
    if (ctx->apu) coproc_apu_free(ctx);
    ctx->arena = NULL; ctx->arena_cap = 0; ctx->arena_used = 0; ctx->owns_arena = 0;
    ctx->fb_pixels = NULL; ctx->fb_prev = NULL; ctx->fb_zbuf = NULL; ctx->fb_prev_cap = 0;
    memset(ctx->fb_prev_rows, 0, sizeof(ctx->fb_prev_rows));
    ctx->tx_scratch = NULL; ctx->tx_scratch_cap = 0;
    ctx->async_buf = NULL; ctx->async_cap = 0; ctx->async_len = 0; ctx->async_ready = 0;
    ctx->vm_configured = 0; memset(&ctx->vm, 0, sizeof(ctx->vm));
    ctx->pa7_stage = NULL; ctx->pa7_stage_len = 0;
    ctx->pa7_mode = COPROC_PA7_FLOW; ctx->pa7_flags = 0;
    ctx->pa7_armed = 0; ctx->pa7_irq_low = 0; ctx->pa7_ticks = 0;
    ctx->mmio.log_buf = NULL; ctx->mmio.log_enabled = 0;
    ctx->mmio.log_count = 0; ctx->mmio.log_dropped = 0;
    ctx->beam = NULL;
    ctx->rl = NULL;
    ctx->vm_xip_cache = NULL;
    ctx->vm_xip_base = 0u;
    ctx->vm_xip_bytes = 0u;
    ctx->vm_ro_flash_base = 0u;
    ctx->vm_ro_flash_bytes = 0u;
    ctx->lockstep = NULL;
    coproc_ctx_reset_arena(ctx);
}

uint32_t coproc_ctx_capabilities(const coproc_ctx_t *ctx) {
    uint32_t caps = COPROC_CAPS_CORE;
    if (ctx->plat.flash_info_fn && ctx->plat.flash_read_fn) caps |= COPROC_CAP_FLASH_CACHE;
    if (ctx->plat.cpu_mhz >= 160u) caps |= COPROC_CAP_CPU_160MHZ;
    if (ctx->plat.umx_io_fn) caps |= COPROC_CAP_UMX_BRIDGE;
    if (ctx->plat.voice_io_fn) caps |= COPROC_CAP_VOICE;
    return caps;
}

uint8_t coproc_ctx_ext_capabilities(const coproc_ctx_t *ctx) {
    uint8_t ext = COPROC_EXT_CAPS_CORE;
    if (ctx->plat.fw_info_fn) ext |= COPROC_EXT_CAP_FW_OTA;
    if (ctx->plat.umx_io_fn)  ext |= COPROC_EXT_CAP_UMX_V2;
    return ext;
}

uint16_t coproc_pa7_edge_exec(coproc_ctx_t *ctx, int rising,
                              void (*send_raw)(void *user, const uint8_t *data, uint16_t len),
                              coproc_send_fn_t send_fn) {
    if (!ctx || ctx->pa7_mode == COPROC_PA7_FLOW) return 0;
    int want_rising = (ctx->pa7_flags & COPROC_PA7_FLAG_RISING) != 0;
    if (rising != want_rising) return 0;
    if (ctx->pa7_mode == COPROC_PA7_STEP_TICK) {
        ctx->pa7_ticks++;
        return 0;
    }
    if (ctx->pa7_mode == COPROC_PA7_TX_ARM) {
        if (!ctx->pa7_armed || !ctx->pa7_stage || ctx->pa7_stage_len == 0 || !send_raw) return 0;
        uint16_t n = ctx->pa7_stage_len;
        if (ctx->pa7_burst_len && ctx->pa7_burst_len < n) n = ctx->pa7_burst_len;
        send_raw(ctx->plat.user, ctx->pa7_stage, n);
        if (!(ctx->pa7_flags & COPROC_PA7_FLAG_REPEAT)) ctx->pa7_armed = 0;
        return n;
    }
    if (ctx->pa7_mode == COPROC_PA7_AUTO_EXEC) {
        if (!ctx->pa7_armed || !ctx->pa7_stage || ctx->pa7_stage_len == 0 || !send_fn) return 0;
        uint16_t n = ctx->pa7_stage_len;
        uint8_t flags = (ctx->pa7_flags & COPROC_PA7_FLAG_BUNDLE)
                      ? COPROC_FLAG_BUNDLE_RSP : COPROC_FLAG_NO_ACK;
        coproc_hdr_t hdr = { COPROC_SYNC_MAGIC, COPROC_CMD_EXEC_CHAIN,
                             (uint8_t)(ctx->pa7_ticks & 0xFFu), flags, n };
        ctx->pa7_ticks++;
        if (!(ctx->pa7_flags & COPROC_PA7_FLAG_REPEAT)) ctx->pa7_armed = 0;
        coproc_handle_packet(ctx, &hdr, ctx->pa7_stage, send_fn);
        return n;
    }
    return 0;
}

uint16_t coproc_pa7_edge(coproc_ctx_t *ctx, int rising,
                         void (*send_raw)(void *user, const uint8_t *data, uint16_t len)) {
    return coproc_pa7_edge_exec(ctx, rising, send_raw, NULL);
}

static void send_err(coproc_send_fn_t fn, void *u, uint8_t seq,
                     uint8_t err, uint8_t bad_op, uint16_t detail) {
    coproc_rsp_error_t rsp = { err, bad_op, detail };
    fn(u, COPROC_RSP_ERROR, seq, &rsp, (uint16_t)sizeof(rsp));
}

static void send_err_hdr(coproc_send_fn_t fn, void *u, const coproc_hdr_t *hdr,
                         uint8_t err, uint16_t detail) {
    send_err(fn, u, hdr->seq, err, hdr->opcode, detail);
}

static void send_err_len(coproc_send_fn_t fn, void *u, const coproc_hdr_t *hdr) {
    send_err(fn, u, hdr->seq, COPROC_ERR_BAD_LENGTH, hdr->opcode, hdr->length);
}

static uint8_t *slot_ptr(coproc_ctx_t *ctx, uint8_t id, uint16_t *out_sz) {
    if (!ctx->arena || id >= COPROC_MAX_ARENA_SLOTS || !ctx->slots[id].allocated) return NULL;
    if (out_sz) *out_sz = ctx->slots[id].size;
    return ctx->arena + ctx->slots[id].offset;
}

static uint8_t *slot_alloc(coproc_ctx_t *ctx, uint8_t id, uint8_t type, uint16_t bytes) {
    if (!ctx->arena || id >= COPROC_MAX_ARENA_SLOTS) return NULL;
    coproc_arena_slot_t *s = &ctx->slots[id];
    if (s->allocated) {
        if (s->size < bytes) return NULL;
        s->buf_type = type;
        return ctx->arena + s->offset;
    }
    uint32_t aligned = ((uint32_t)bytes + 3u) & ~3u;
    if (aligned < bytes || ctx->arena_used > ctx->arena_cap ||
        aligned > ctx->arena_cap - ctx->arena_used) return NULL;
    s->offset = ctx->arena_used;
    s->size = bytes;
    s->buf_type = type;
    s->allocated = 1;
    ctx->arena_used += aligned;
    if (bytes) memset(ctx->arena + s->offset, 0, bytes);
    return ctx->arena + s->offset;
}

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static uint8_t cpu_ext_vm_step_cb(void *vctx, coproc_vm_state_t *vm, uint16_t fuel,
                                  uint16_t *out_steps, uint8_t *out_fault);
static uint8_t *cpu_ext_slot_ptr_cb(void *vctx, uint8_t slot_id, uint16_t *out_sz) {
    return slot_ptr((coproc_ctx_t *)vctx, slot_id, out_sz);
}

static coproc_cpu_ext_t *cpu_ext_ensure(coproc_ctx_t *ctx) {
    if (ctx->cpu_ext) return ctx->cpu_ext;
    coproc_cpu_ext_t *e = (coproc_cpu_ext_t *)cp_alloc(ctx, sizeof(*e));
    if (!e) return NULL;
    memset(e, 0, sizeof(*e));
    e->vm_step_cb = cpu_ext_vm_step_cb;
    e->slot_ptr_cb = cpu_ext_slot_ptr_cb;
    e->cb_ctx = ctx;
    ctx->cpu_ext = e;
    return e;
}
#endif

/* =========================================================================
 * Hash (FNV-1a 32 & CRC-32), Deterministic Trig, Integer Sqrt, Noise, LZ4
 * ========================================================================= */
#ifdef UN_COPROC_XTENSA_ASM
#define fnv1a_32          un_asm_fnv1a_32
#define crc32_ieee_update un_asm_crc32_ieee_update
#else
static uint32_t fnv1a_32(const uint8_t *d, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) { h ^= d[i]; h *= 16777619u; }
    return h;
}

static uint32_t crc32_ieee_update(uint32_t c, const uint8_t *d, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int b = 0; b < 8; b++) c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
    }
    return c;
}
#endif

static uint32_t crc32_ieee(const uint8_t *d, uint32_t n) {
    return ~crc32_ieee_update(0xFFFFFFFFu, d, n);
}

#ifdef UN_COPROC_XTENSA_ASM
#define isqrt32 un_asm_isqrt32
#define sin_q14 un_asm_sin_q14
#else
static uint32_t isqrt32(uint32_t x) {
    uint32_t res = 0, bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0) {
        if (x >= res + bit) { x -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

/* Fast integer sin in Q1.14 (-16384..+16384) for angle 0..65535 */
static int16_t sin_q14(uint16_t angle) {
    /* Bhaskara/parabolic quarter-wave approximation (<1% error, zero float) */
    uint16_t q = angle & 0x3FFFu;
    int32_t neg = (angle & 0x8000u) ? -1 : 1;
    if (angle & 0x4000u) q = (uint16_t)(0x4000u - q);
    /* y = x*(2 - x) scaled; x in 0..16384 */
    int32_t x = q;
    int32_t y = (int32_t)((x * (32768 - x)) >> 14);
    /* Refine slightly with 0.225*(y^2 - y) */
    int32_t y2 = (y * y) >> 14;
    y = y + (((y2 - y) * 3686) >> 14);
    if (y > 16384) y = 16384;
    return (int16_t)(neg * y);
}
#endif
#ifdef UN_COPROC_XTENSA_ASM
static inline int16_t cos_q14(uint16_t angle) { return un_asm_sin_q14((uint16_t)(angle + 16384u)); }
#else
static int16_t cos_q14(uint16_t angle) { return sin_q14((uint16_t)(angle + 16384u)); }
#endif

static uint16_t atan2_q16(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0u;
    uint32_t ax = (x < 0) ? (uint32_t)(-(int64_t)x) : (uint32_t)x;
    uint32_t ay = (y < 0) ? (uint32_t)(-(int64_t)y) : (uint32_t)y;
    uint32_t mn = (ax < ay) ? ax : ay;
    uint32_t mx = (ax < ay) ? ay : ax;
    uint32_t r = (mx != 0u) ? ((mn * 1024u) / mx) : 0u;
    uint32_t a = (r * (10240u - (r * 2u))) >> 10;
    if (a > 8192u) a = 8192u;
    uint32_t res = (ay > ax) ? (16384u - a) : a;
    if (x < 0) res = 32768u - res;
    if (y < 0) res = 65536u - res;
    return (uint16_t)(res & 0xFFFFu);
}

/* Integer atan2 returning angle 0..65535 */
#ifdef UN_COPROC_XTENSA_ASM
#define atan2_u16 un_asm_atan2_u16
#else
static uint16_t atan2_u16(int16_t y, int16_t x) {
    if (x == 0 && y == 0) return 0;
    int32_t ay = y < 0 ? -(int32_t)y : (int32_t)y;
    int32_t ax = x < 0 ? -(int32_t)x : (int32_t)x;
    int32_t num, den;
    uint16_t base;
    if (ax >= ay) { num = ay; den = ax; base = 0; }
    else          { num = ax; den = ay; base = 16384u; }
    /* r in 0..1024; atan(r) ~ (8192*r)/1024 - corrections */
    int32_t r = (num << 10) / den;
    int32_t ang = (r * 10430) >> 10; /* pi/4 = 8192, slope ~10430 */
    ang -= (int32_t)(((int64_t)r * (1024 - r) * 2240) >> 20);
    if (ang < 0) ang = 0;
    if (ang > 8192) ang = 8192;
    uint16_t oct = (ax >= ay) ? (uint16_t)ang : (uint16_t)(base - ang);
    if (x < 0 && y >= 0) return (uint16_t)(32768u - oct);
    if (x < 0 && y < 0)  return (uint16_t)(32768u + oct);
    if (x >= 0 && y < 0) return (uint16_t)(65536u - oct);
    return oct;
}
#endif

static uint16_t hash2d_u16(int32_t x, int32_t y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (uint16_t)(h & 0xFFFFu);
}

static uint16_t noise2d_q8(int16_t x_q8, int16_t y_q8) {
    int32_t xi = x_q8 >> 8, yi = y_q8 >> 8;
    uint32_t fx = (uint32_t)(x_q8 & 0xFF);
    uint32_t fy = (uint32_t)(y_q8 & 0xFF);
    /* smoothstep t*t*(3 - 2t) in 0..256 */
    uint32_t sx = (fx * fx * (768u - 2u * fx)) >> 16;
    uint32_t sy = (fy * fy * (768u - 2u * fy)) >> 16;
    uint32_t n00 = hash2d_u16(xi, yi);
    uint32_t n10 = hash2d_u16(xi + 1, yi);
    uint32_t n01 = hash2d_u16(xi, yi + 1);
    uint32_t n11 = hash2d_u16(xi + 1, yi + 1);
    uint32_t a = n00 + (((int32_t)(n10 - n00) * (int32_t)sx) >> 8);
    uint32_t b = n01 + (((int32_t)(n11 - n01) * (int32_t)sx) >> 8);
    return (uint16_t)(a + (((int32_t)(b - a) * (int32_t)sy) >> 8));
}

/* =========================================================================
 * Compact RFC 1951 Deflate Inflater (stored, fixed & dynamic Huffman)
 * Heap-allocates only its small Huffman tables during inflation (0 B BSS).
 * ========================================================================= */
typedef struct {
    uint16_t count[16];
    uint16_t sym[320];
} inf_tree_t;
#ifdef UN_COPROC_XTENSA_ASM
_Static_assert(offsetof(inf_tree_t, sym) == 32,
               "un_asm_huff_decode expects sym at offset 32");
#endif

static void inf_build(inf_tree_t *t, const uint8_t *lens, int num) {
    uint16_t offs[16];
    memset(t->count, 0, sizeof(t->count));
    for (int i = 0; i < num; i++) if (lens[i] && lens[i] < 16) t->count[lens[i]]++;
    offs[0] = 0;
    for (int i = 1; i < 16; i++) offs[i] = (uint16_t)(offs[i - 1] + t->count[i - 1]);
    for (int i = 0; i < num; i++) {
        if (lens[i] && lens[i] < 16) t->sym[offs[lens[i]]++] = (uint16_t)i;
    }
}

/* =========================================================================
 * Streaming inflate (COPROC_CMD_INFLATE_STREAM)
 *
 * A decoder that can stop anywhere: when the input runs out in the middle of a
 * symbol it steps back to the symbol's start and keeps those few bytes; when the
 * output is full it remembers what is left of a match.
 * ========================================================================= */
enum { INFS_HEAD, INFS_GZ_FLAGS, INFS_GZ_XLEN, INFS_GZ_SKIP, INFS_GZ_NAME, INFS_GZ_COMMENT, INFS_GZ_HCRC,
       INFS_BLOCK, INFS_STORED_LEN, INFS_STORED, INFS_DYN, INFS_DYN_CL, INFS_DYN_LENS,
       INFS_CODES, INFS_TRAILER, INFS_DONE, INFS_FAILED };

typedef struct coproc_infs_s {
    inf_tree_t lt, dt;
    uint8_t  lens[320];
    uint8_t  format, sink, slot, state;
    uint8_t  gz_flags, last, hclen, status;
    uint16_t slot_off, hlit, hdist, idx;
    uint16_t left;        /* bytes left of a stored block, a header field or a match */
    uint16_t dist;        /* ... of a match */
    uint32_t wsize;       /* HOST: window size; SLOT: room from slot_off on */
    uint32_t limit, total, check, sum;
    uint32_t bit_buf;
    uint8_t  bit_cnt, hold_n, hold_pos, lit_run;
    uint8_t  hold[16];    /* input kept from the packets before */
    /* This call only */
    const uint8_t *src;
    uint8_t  *mem, *out;
    uint32_t src_n, src_pos, out_n, out_cap, sum_from, call_out, call_max;
    uint32_t lit_at;
} coproc_infs_t;

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
#define INFS_FORMAT(s) ((s)->format)
#define INFS_SINK(s)   ((s)->sink)
#define INFS_RESUMES   1
#else /* only COPROC_CMD_INFLATE is there: the rest falls away */
#define INFS_FORMAT(s) COPROC_INFS_FMT_RAW
#define INFS_SINK(s)   COPROC_INFS_SINK_SLOT
#define INFS_RESUMES   0
#endif

static int infs_byte(coproc_infs_t *s) {
    if (INFS_RESUMES && s->hold_pos < s->hold_n) return s->hold[s->hold_pos++];
    return s->src_pos < s->src_n ? s->src[s->src_pos++] : -1;
}
static int infs_bits(coproc_infs_t *s, uint8_t n) { /* -1: input ran out */
    while (s->bit_cnt < n) {
        int b = infs_byte(s);
        if (b < 0) return -1;
        s->bit_buf |= (uint32_t)b << s->bit_cnt;
        s->bit_cnt = (uint8_t)(s->bit_cnt + 8u);
    }
    int v = (int)(s->bit_buf & ((1u << n) - 1u));
    s->bit_buf >>= n;
    s->bit_cnt = (uint8_t)(s->bit_cnt - n);
    return v;
}
static int infs_sym(coproc_infs_t *s, const inf_tree_t *t) { /* -1: input ran out, -2: no such code */
#ifdef UN_COPROC_XTENSA_ASM
    if (!INFS_RESUMES || s->hold_pos >= s->hold_n) {
        return un_asm_huff_decode(&s->bit_buf, &s->bit_cnt, s->src, &s->src_pos, s->src_n, t->count);
    }
#endif
    int code = 0, first = 0, idx = 0;
    for (int len = 1; len <= 15; len++) {
        if (!s->bit_cnt) {
            int b = infs_byte(s);
            if (b < 0) return -1;
            s->bit_buf = (uint32_t)b;
            s->bit_cnt = 8u;
        }
        code |= (int)(s->bit_buf & 1u);
        s->bit_buf >>= 1;
        s->bit_cnt--;
        int cnt = t->count[len];
        if (code - cnt < first) return (int)t->sym[idx + (code - first)];
        idx += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -2;
}
/* A set of code lengths must describe a full code; one lone code is allowed. */
static int infs_tree(inf_tree_t *t, const uint8_t *lens, int num, int lone_ok) {
    int left = 1, used = 0;
    inf_build(t, lens, num);
    for (int i = 1; i < 16; i++) {
        left = (left << 1) - t->count[i];
        if (left < 0) return 0;
        used += t->count[i];
    }
    return left == 0 || (lone_ok && (used == 0 || (used == 1 && t->count[1] == 1)));
}
#ifdef UN_COPROC_XTENSA_ASM
#define adler32_update un_asm_adler32_update
#else
static uint32_t adler32_update(uint32_t c, const uint8_t *d, uint32_t n) {
    uint32_t a = c & 0xFFFFu, b = c >> 16;
    while (n) {
        uint32_t k = n < 3800u ? n : 3800u;
        n -= k;
        while (k--) { a += *d++; b += a; }
        a %= 65521u; b %= 65521u;
    }
    return a | (b << 16);
}
#endif
/* Bring the checksum up to the output so far. */
static void infs_sum(coproc_infs_t *s) {
    const uint8_t *d;
    uint32_t n;
    if (INFS_SINK(s) == COPROC_INFS_SINK_OPS || INFS_FORMAT(s) == COPROC_INFS_FMT_RAW) return;
    if (INFS_SINK(s) == COPROC_INFS_SINK_HOST) { d = s->out + s->sum_from; n = s->out_n - s->sum_from; s->sum_from = s->out_n; }
    else { d = s->mem + s->sum_from; n = s->total - s->sum_from; s->sum_from = s->total; }
    s->sum = INFS_FORMAT(s) == COPROC_INFS_FMT_GZIP ? crc32_ieee_update(s->sum, d, n) : adler32_update(s->sum, d, n);
}
/* 0 if the byte fits, else the status to return */
static int infs_put(coproc_infs_t *s, uint8_t b) {
    if (INFS_RESUMES && s->limit && s->total >= s->limit) return COPROC_INFS_ST_FULL;
    if (INFS_SINK(s) == COPROC_INFS_SINK_HOST) {
        if (s->out_n >= s->out_cap) return COPROC_INFS_ST_MORE;
        s->out[s->out_n++] = b;
        s->mem[s->total & (s->wsize - 1u)] = b;
    } else if (INFS_SINK(s) == COPROC_INFS_SINK_SLOT) {
        if (s->total >= s->wsize) return COPROC_INFS_ST_FULL;
        if (INFS_RESUMES && s->call_max && s->call_out >= s->call_max) return COPROC_INFS_ST_MORE;
        s->mem[s->total] = b;
        s->call_out++;
    } else {
        if (s->lit_run && s->lit_run < 128u) {
            if (s->out_n >= s->out_cap) return COPROC_INFS_ST_MORE;
            s->out[s->lit_at] = s->lit_run++;
        } else {
            if (s->out_n + 2u > s->out_cap) return COPROC_INFS_ST_MORE;
            s->lit_at = s->out_n;
            s->out[s->out_n++] = 0u;
            s->lit_run = 1u;
        }
        s->out[s->out_n++] = b;
    }
    s->total++;
    return 0;
}
static int infs_copy(coproc_infs_t *s) { /* the rest of a match */
    if (INFS_SINK(s) == COPROC_INFS_SINK_OPS) {
        while (s->left) {
            uint16_t n = s->left > 130u ? (uint16_t)(s->left - 130u < 3u ? s->left - 3u : 130u) : s->left;
            if (s->limit && s->limit - s->total < n) return COPROC_INFS_ST_FULL;
            if (s->out_n + 3u > s->out_cap) return COPROC_INFS_ST_MORE;
            s->out[s->out_n++] = (uint8_t)(0x80u | (n - 3u));
            s->out[s->out_n++] = (uint8_t)s->dist;
            s->out[s->out_n++] = (uint8_t)(s->dist >> 8);
            s->lit_run = 0u;
            s->total += n;
            s->left = (uint16_t)(s->left - n);
        }
        return 0;
    }
    uint32_t mask = INFS_SINK(s) == COPROC_INFS_SINK_HOST ? s->wsize - 1u : 0xFFFFFFFFu;
    while (s->left) {
        int st = infs_put(s, s->mem[(s->total - s->dist) & mask]);
        if (st) return st;
        s->left--;
    }
    return 0;
}

/* One step of the header, a block or the data. 0: go on. -1: the input ran out,
 * take the step again later. Else a status. */
static int infs_step(coproc_infs_t *s) {
    static const uint16_t COPROC_ALIGN4 lbase[30] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258,0
    };
    static const uint8_t COPROC_ALIGN4 lext[32] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0,0,0,0
    };
    static const uint8_t COPROC_ALIGN4 cl_ord[20] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15,0
    };
    int a, b, c, d;
    switch (s->state) {
        case INFS_HEAD:
            if (INFS_FORMAT(s) == COPROC_INFS_FMT_RAW) { s->state = INFS_BLOCK; return 0; }
            a = infs_byte(s); b = infs_byte(s);
            if (b < 0) return -1;
            if (INFS_FORMAT(s) == COPROC_INFS_FMT_ZLIB) {
                if ((a & 15) != 8 || (a >> 4) > 7 || (b & 0x20) || (((unsigned)a << 8) | (unsigned)b) % 31u)
                    return COPROC_INFS_ST_DATA;
                s->sum = 1u;
                s->state = INFS_BLOCK;
                return 0;
            }
            if (a != 0x1F || b != 0x8B) return COPROC_INFS_ST_DATA;
            s->sum = 0xFFFFFFFFu;
            s->state = INFS_GZ_FLAGS;
            return 0;
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        case INFS_GZ_FLAGS: /* method, flags, time (4), extra flags, system */
            a = infs_byte(s); b = infs_byte(s);
            if (b < 0) return -1;
            if (a != 8 || (b & 0xE0)) return COPROC_INFS_ST_DATA;
            s->gz_flags = (uint8_t)b;
            s->left = 6u;
            s->state = INFS_GZ_SKIP;
            return 0;
        case INFS_GZ_XLEN:
            a = infs_byte(s); b = infs_byte(s);
            if (b < 0) return -1;
            s->left = (uint16_t)(a | (b << 8));
            s->state = INFS_GZ_SKIP;
            return 0;
        case INFS_GZ_SKIP: /* then on to the next field there is */
            if (s->left) {
                if (infs_byte(s) < 0) return -1;
                s->left--;
                return 0;
            }
            if (s->gz_flags & 4u) { s->gz_flags &= (uint8_t)~4u; s->state = INFS_GZ_XLEN; }
            else if (s->gz_flags & 8u) { s->gz_flags &= (uint8_t)~8u; s->state = INFS_GZ_NAME; }
            else if (s->gz_flags & 16u) { s->gz_flags &= (uint8_t)~16u; s->state = INFS_GZ_COMMENT; }
            else if (s->gz_flags & 2u) { s->gz_flags &= (uint8_t)~2u; s->state = INFS_GZ_HCRC; }
            else s->state = INFS_BLOCK;
            return 0;
        case INFS_GZ_NAME:
        case INFS_GZ_COMMENT:
            a = infs_byte(s);
            if (a < 0) return -1;
            if (!a) s->state = INFS_GZ_SKIP;
            return 0;
        case INFS_GZ_HCRC:
            s->left = 2u;
            s->state = INFS_GZ_SKIP;
            return 0;
#endif

        case INFS_BLOCK:
            if (s->last) { s->bit_buf = 0u; s->bit_cnt = 0u; s->state = INFS_TRAILER; return 0; }
            a = infs_bits(s, 3);
            if (a < 0) return -1;
            s->last = (uint8_t)(a & 1);
            a >>= 1;
            if (a == 0) { s->bit_buf = 0u; s->bit_cnt = 0u; s->state = INFS_STORED_LEN; }
            else if (a == 1) {
                memset(s->lens, 8, 144); memset(s->lens + 144, 9, 112);
                memset(s->lens + 256, 7, 24); memset(s->lens + 280, 8, 8);
                inf_build(&s->lt, s->lens, 288);
                memset(s->lens, 5, 32);
                inf_build(&s->dt, s->lens, 32);
                s->left = 0u;
                s->state = INFS_CODES;
            } else if (a == 2) s->state = INFS_DYN;
            else return COPROC_INFS_ST_DATA;
            return 0;
        case INFS_STORED_LEN:
            a = infs_bits(s, 16); b = a < 0 ? -1 : infs_bits(s, 16);
            if (b < 0) return -1;
            if ((a ^ b) != 0xFFFF) return COPROC_INFS_ST_DATA;
            s->left = (uint16_t)a;
            s->state = INFS_STORED;
            return 0;
        case INFS_STORED:
            for (a = 0; s->left; a = 1) {
                /* Going back for more input must not undo bytes already put out. */
                if ((!INFS_RESUMES || s->hold_pos >= s->hold_n) && s->src_pos >= s->src_n) return a - 1;
                c = INFS_RESUMES && s->hold_pos < s->hold_n ? s->hold[s->hold_pos] : s->src[s->src_pos];
                b = infs_put(s, (uint8_t)c);
                if (b) return b;
                (void)infs_byte(s);
                s->left--;
            }
            s->state = INFS_BLOCK;
            return 0;
        case INFS_DYN:
            a = infs_bits(s, 14);
            if (a < 0) return -1;
            s->hlit = (uint16_t)((a & 31) + 257);
            s->hdist = (uint16_t)(((a >> 5) & 31) + 1);
            s->hclen = (uint8_t)((a >> 10) + 4);
            if (s->hlit > 286u || s->hdist > 30u) return COPROC_INFS_ST_DATA;
            memset(s->lens, 0, 19);
            s->idx = 0u;
            s->state = INFS_DYN_CL;
            return 0;
        case INFS_DYN_CL:
            if (s->idx < s->hclen) {
                a = infs_bits(s, 3);
                if (a < 0) return -1;
                s->lens[coproc_ro_u8(cl_ord, s->idx++)] = (uint8_t)a;
                return 0;
            }
            if (!infs_tree(&s->lt, s->lens, 19, 0)) return COPROC_INFS_ST_DATA;
            s->idx = 0u;
            s->state = INFS_DYN_LENS;
            return 0;
        case INFS_DYN_LENS:
            if (s->idx < s->hlit + s->hdist) {
                a = infs_sym(s, &s->lt);
                if (a == -1) return -1;
                if (a < 0) return COPROC_INFS_ST_DATA;
                if (a < 16) { s->lens[s->idx++] = (uint8_t)a; return 0; }
                b = infs_bits(s, a == 16 ? 2 : a == 17 ? 3 : 7);
                if (b < 0) return -1;
                b += a == 18 ? 11 : 3;
                if (s->idx + b > s->hlit + s->hdist || (a == 16 && !s->idx)) return COPROC_INFS_ST_DATA;
                c = a == 16 ? s->lens[s->idx - 1u] : 0;
                memset(s->lens + s->idx, c, (size_t)b);
                s->idx = (uint16_t)(s->idx + b);
                return 0;
            }
            if (!s->lens[256] || !infs_tree(&s->lt, s->lens, s->hlit, 1) ||
                !infs_tree(&s->dt, s->lens + s->hlit, s->hdist, 1)) return COPROC_INFS_ST_DATA;
            s->left = 0u;
            s->state = INFS_CODES;
            return 0;

        case INFS_CODES:
            if (s->left) return infs_copy(s);
            a = infs_sym(s, &s->lt);
            if (a == -1) return -1;
            if (a < 0) return COPROC_INFS_ST_DATA;
            if (a < 256) return infs_put(s, (uint8_t)a);
            if (a == 256) { s->state = INFS_BLOCK; return 0; }
            a -= 257;
            if (a >= 29) return COPROC_INFS_ST_DATA;
            { uint8_t eb = coproc_ro_u8(lext, (uint32_t)a);
              b = eb ? infs_bits(s, eb) : 0; }
            if (b < 0) return -1;
            c = infs_sym(s, &s->dt);
            if (c == -1) return -1;
            if (c < 0 || c >= 30) return COPROC_INFS_ST_DATA;
            d = 0;
            if (c > 3) {
                d = infs_bits(s, (uint8_t)((c >> 1) - 1));
                if (d < 0) return -1;
                d += (2 + (c & 1)) << ((c >> 1) - 1);
            } else d = c;
            if ((uint32_t)d >= s->total) return COPROC_INFS_ST_DATA;
            if (INFS_SINK(s) == COPROC_INFS_SINK_HOST && (uint32_t)d >= s->wsize) return COPROC_INFS_ST_WINDOW;
            s->dist = (uint16_t)(d + 1);
            s->left = (uint16_t)(coproc_ro_u16(lbase, (uint32_t)a) + b);
            return 0;

        case INFS_TRAILER: {
            uint32_t v = 0u, n = 0u;
            if (INFS_FORMAT(s) == COPROC_INFS_FMT_RAW) { s->state = INFS_DONE; return COPROC_INFS_ST_DONE; }
            for (int i = 0; i < 8; i++) {
                if (i == 4 && INFS_FORMAT(s) == COPROC_INFS_FMT_ZLIB) break;
                a = infs_byte(s);
                if (a < 0) return -1;
                if (INFS_FORMAT(s) == COPROC_INFS_FMT_ZLIB) v = (v << 8) | (uint32_t)a;
                else if (i < 4) v |= (uint32_t)a << (8 * i);
                else n |= (uint32_t)a << (8 * (i - 4));
            }
            infs_sum(s);
            s->check = v;
            if (INFS_FORMAT(s) == COPROC_INFS_FMT_GZIP) { s->sum = ~s->sum; if (n != s->total) return COPROC_INFS_ST_CHECK; }
            if (INFS_SINK(s) != COPROC_INFS_SINK_OPS && v != s->sum) return COPROC_INFS_ST_CHECK;
            s->state = INFS_DONE;
            return COPROC_INFS_ST_DONE;
        }
        default:
            return s->status;
    }
}

static int infs_run(coproc_infs_t *s) {
    for (;;) {
        uint32_t bit_buf = s->bit_buf, src_pos = s->src_pos;
        uint8_t bit_cnt = s->bit_cnt, hold_pos = s->hold_pos;
        int st = infs_step(s);
        if (!st) continue;
        if (!INFS_RESUMES) return st;
        if (st == COPROC_INFS_ST_MORE && s->state == INFS_CODES && !s->left) st = -2; /* a literal did not fit */
        if (st < 0) {
            s->bit_buf = bit_buf; s->bit_cnt = bit_cnt;
            s->hold_pos = hold_pos; s->src_pos = src_pos;
            if (st == -2) return COPROC_INFS_ST_MORE;
            /* No step takes more than eight bytes: what is left is less. */
            s->hold_n = (uint8_t)(s->hold_n - s->hold_pos);
            memmove(s->hold, s->hold + s->hold_pos, s->hold_n);
            s->hold_pos = 0u;
            while (s->src_pos < s->src_n && s->hold_n < sizeof(s->hold)) s->hold[s->hold_n++] = s->src[s->src_pos++];
            return COPROC_INFS_ST_NEED;
        }
        return st;
    }
}

/* All of a raw stream at once (COPROC_CMD_INFLATE): its length, or -1 */
static int inflate_raw(coproc_ctx_t *ctx, const uint8_t *src, uint32_t src_len,
                       uint8_t *dst, uint32_t dst_cap) {
    coproc_infs_t *s = (coproc_infs_t *)cp_alloc(ctx, sizeof(*s));
    if (!s) return -1;
    memset(s, 0, sizeof(*s));
    s->format = COPROC_INFS_FMT_RAW;
    s->sink = COPROC_INFS_SINK_SLOT;
    s->mem = dst;
    s->wsize = dst_cap;
    s->src = src;
    s->src_n = src_len;
    int n = infs_run(s) == COPROC_INFS_ST_DONE ? (int)s->total : -1;
    cp_free(ctx, s);
    return n;
}

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static void cmd_inflate_stream(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                               const uint8_t *p, coproc_send_fn_t fn) {
    coproc_rsp_inflate_t r;
    memset(&r, 0, sizeof(r));
    uint8_t *out = NULL;
    uint32_t out_n = 0u;
    uint8_t op = hdr->length ? p[0] : 0xFFu;
    if (op == COPROC_INFS_OP_BEGIN) {
        if (hdr->length < sizeof(coproc_cmd_infs_begin_t)) { send_err_len(fn, ctx->plat.user, hdr); return; }
        coproc_cmd_infs_begin_t b; memcpy(&b, p, sizeof(b));
        cp_free(ctx, ctx->infs);
        ctx->infs = NULL;
        uint16_t sz = 0u;
        uint32_t room = 0u;
        if (b.format > COPROC_INFS_FMT_GZIP || b.sink > COPROC_INFS_SINK_OPS ||
            (b.sink == COPROC_INFS_SINK_HOST && (b.window_bits < 8u || b.window_bits > 15u))) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_UNSUPPORTED, b.sink); return;
        }
        if (b.sink != COPROC_INFS_SINK_OPS) {
            if (!slot_ptr(ctx, b.slot, &sz) || b.slot_off >= sz) {
                send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, b.slot); return;
            }
            room = (uint32_t)sz - b.slot_off;
            if (b.sink == COPROC_INFS_SINK_HOST) {
                if (room < (1u << b.window_bits)) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, b.slot); return; }
                room = 1u << b.window_bits;
            }
        }
        coproc_infs_t *s = (coproc_infs_t *)cp_alloc(ctx, sizeof(*s));
        if (!s) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)sizeof(*s)); return; }
        memset(s, 0, sizeof(*s));
        s->format = b.format; s->sink = b.sink; s->slot = b.slot; s->slot_off = b.slot_off;
        s->wsize = room; s->limit = b.limit;
        ctx->infs = s;
    } else if (op == COPROC_INFS_OP_FEED) {
        if (hdr->length < sizeof(coproc_cmd_infs_feed_t)) { send_err_len(fn, ctx->plat.user, hdr); return; }
        coproc_cmd_infs_feed_t f; memcpy(&f, p, sizeof(f));
        coproc_infs_t *s = ctx->infs;
        uint16_t sz = 0u;
        uint8_t *mem = s && s->sink != COPROC_INFS_SINK_OPS ? slot_ptr(ctx, s->slot, &sz) : NULL;
        if (!s || (s->sink != COPROC_INFS_SINK_OPS && (!mem || sz < s->slot_off + s->wsize))) {
            r.status = COPROC_INFS_ST_NOSTREAM;
        } else {
            uint32_t cap = 0u;
            if (s->sink != COPROC_INFS_SINK_SLOT) {
                cap = COPROC_MAX_PAYLOAD - sizeof(r);
                if (f.max_out && f.max_out < cap) cap = f.max_out < 16u ? 16u : f.max_out;
                out = ensure_scratch(ctx, cap + sizeof(r));
                if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)cap); return; }
            }
            s->mem = mem ? mem + s->slot_off : NULL;
            s->out = out ? out + sizeof(r) : NULL;
            s->src = p + sizeof(f);
            s->src_n = (uint32_t)hdr->length - sizeof(f);
            s->src_pos = s->out_n = s->call_out = 0u;
            s->out_cap = cap;
            s->call_max = f.max_out;
            s->lit_run = 0u;
            s->sum_from = s->sink == COPROC_INFS_SINK_SLOT ? s->total : 0u;
            int st = infs_run(s);
            if (s->state != INFS_DONE && s->state != INFS_FAILED) infs_sum(s);
            if (st & 0x80) s->state = INFS_FAILED;
            s->status = (uint8_t)st;
            r.status = (uint8_t)st;
            r.consumed = (uint16_t)s->src_pos;
            r.total_out = s->total;
            if (st == COPROC_INFS_ST_DONE) {
                r.check = s->check;
                if (s->sink != COPROC_INFS_SINK_OPS && s->format != COPROC_INFS_FMT_RAW) r.flags = COPROC_INFS_FLAG_CHECKED;
            }
            out_n = s->out_n;
        }
    } else if (op == COPROC_INFS_OP_END) {
        cp_free(ctx, ctx->infs);
        ctx->infs = NULL;
    } else { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, op); return; }
    if (out) {
        memcpy(out, &r, sizeof(r));
        fn(ctx->plat.user, COPROC_RSP_INFLATE, hdr->seq, out, (uint16_t)(sizeof(r) + out_n));
    } else fn(ctx->plat.user, COPROC_RSP_INFLATE, hdr->seq, &r, (uint16_t)sizeof(r));
}
#endif

#ifdef UN_COPROC_XTENSA_ASM
static inline void btc4_encode_block(const uint8_t *fb, uint16_t w, uint16_t h,
                                     uint16_t bx, uint16_t by, uint8_t out[4]) {
    un_asm_btc4_encode_block(fb, (uint32_t)w | ((uint32_t)h << 16),
                             (uint32_t)bx | ((uint32_t)by << 16), out);
}
#else
static uint16_t bbgggrrr_luma(uint8_t c) {
    uint16_t r = (uint16_t)(c & 0x07u);
    uint16_t g = (uint16_t)((c >> 3) & 0x07u);
    uint16_t b = (uint16_t)((c >> 6) & 0x03u);
    return (uint16_t)(r * 3u + g * 6u + b * 2u);
}

/* Encode one 4x4 BBGGGRRR tile into 4 bytes: [c0, c1, mask_lo, mask_hi]. */
static void btc4_encode_block(const uint8_t *fb, uint16_t w, uint16_t h,
                              uint16_t bx, uint16_t by, uint8_t out[4]) {
    uint16_t sum = 0;
    uint8_t px[16], lu[16];
    for (uint16_t y = 0; y < 4; y++) {
        uint16_t sy = (by + y < h) ? (uint16_t)(by + y) : (uint16_t)(h - 1u);
        for (uint16_t x = 0; x < 4; x++) {
            uint16_t sx = (bx + x < w) ? (uint16_t)(bx + x) : (uint16_t)(w - 1u);
            uint8_t c = fb[(uint32_t)sy * w + sx];
            px[y * 4 + x] = c;
            lu[y * 4 + x] = (uint8_t)bbgggrrr_luma(c);
            sum = (uint16_t)(sum + lu[y * 4 + x]);
        }
    }
    uint8_t avg = (uint8_t)(sum >> 4);
    uint16_t mask = 0;
    uint8_t c0 = px[0], c1 = px[0], min_l = 255, max_l = 0;
    for (uint16_t i = 0; i < 16; i++) {
        if (lu[i] <= min_l) { min_l = lu[i]; c0 = px[i]; }
        if (lu[i] >= max_l) { max_l = lu[i]; c1 = px[i]; }
        if (lu[i] > avg) mask |= (uint16_t)(1u << i);
    }
    out[0] = c0; out[1] = c1;
    out[2] = (uint8_t)(mask & 0xFFu);
    out[3] = (uint8_t)(mask >> 8);
}
#endif

/* PackBits byte-RLE decoder:
 *   0x00..0x7F: copy (n+1) literal bytes
 *   0x81..0xFF: repeat next byte (257-n) times
 *   0x80:       no-op / pad marker */
#ifdef UN_COPROC_XTENSA_ASM
#define rle_decode_packbits un_asm_rle_decode_packbits
#else
static int rle_decode_packbits(const uint8_t *src, uint32_t src_len,
                               uint8_t *dst, uint32_t dst_cap) {
    uint32_t ip = 0, op = 0;
    while (ip < src_len) {
        uint8_t b = src[ip++];
        if (b == 0x80u) continue;
        if (b < 0x80u) {
            uint32_t n = (uint32_t)b + 1u;
            if (ip + n > src_len || op + n > dst_cap) return -1;
            memcpy(dst + op, src + ip, n);
            ip += n; op += n;
        } else {
            uint32_t n = 257u - (uint32_t)b;
            if (ip >= src_len || op + n > dst_cap) return -1;
            memset(dst + op, src[ip++], n);
            op += n;
        }
    }
    return (int)op;
}
#endif

/* Standard LZ4 block decompression (returns output bytes, or -1 on error) */
#ifdef UN_COPROC_XTENSA_ASM
#define lz4_decompress_block un_asm_lz4_decompress_block
int coproc_lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                uint8_t *dst, uint32_t dst_cap) {
    return un_asm_lz4_decompress_block(src, src_len, dst, dst_cap);
}
#else
static int lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                uint8_t *dst, uint32_t dst_cap);
int coproc_lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                uint8_t *dst, uint32_t dst_cap) {
    return lz4_decompress_block(src, src_len, dst, dst_cap);
}
static int lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                uint8_t *dst, uint32_t dst_cap) {
    uint32_t ip = 0, op = 0;
    while (ip < src_len) {
        uint8_t tok = src[ip++];
        uint32_t lit_len = (uint32_t)(tok >> 4);
        if (lit_len == 15u) {
            uint8_t s;
            do {
                if (ip >= src_len) return -1;
                s = src[ip++];
                lit_len += s;
                if (lit_len > dst_cap) return -1;
            } while (s == 255u);
        }
        if (ip + lit_len > src_len || op + lit_len > dst_cap) return -1;
        if (lit_len) { memcpy(dst + op, src + ip, lit_len); ip += lit_len; op += lit_len; }
        if (ip >= src_len) break; /* end of block */
        if (ip + 2u > src_len) return -1;
        uint32_t off = (uint32_t)src[ip] | ((uint32_t)src[ip + 1u] << 8);
        ip += 2u;
        if (off == 0 || off > op) return -1;
        uint32_t match_len = (uint32_t)(tok & 0x0Fu) + 4u;
        if ((tok & 0x0Fu) == 15u) {
            uint8_t s;
            do {
                if (ip >= src_len) return -1;
                s = src[ip++];
                match_len += s;
                if (match_len > dst_cap) return -1;
            } while (s == 255u);
        }
        if (op + match_len > dst_cap) return -1;
        for (uint32_t m = 0; m < match_len; m++) {
            dst[op] = dst[op - off];
            op++;
        }
    }
    return (int)op;
}
#endif

/* LZ4-8 (255B window, 1-byte match offset, min_match=4) multi-line encoder.
 * Checkpoints at every clean line boundary so output never exceeds cap. */
#ifdef UN_COPROC_XTENSA_ASM
uint16_t coproc_lz4_8_encode_lines(const uint8_t *src, uint16_t stride,
                                   uint16_t line_count,
                                   uint8_t *dst, uint16_t cap,
                                   uint16_t *out_lines_done) {
    return un_asm_lz4_8_encode_lines(src,
                                     (uint32_t)stride | ((uint32_t)line_count << 16),
                                     dst, cap, out_lines_done);
}
#else
static inline uint32_t lz4_8_ext_cnt(uint32_t n) {
    uint32_t c = 0u;
    if (n >= 15u) {
        n -= 15u;
        c = 1u;
        while (n >= 255u) { n -= 255u; c++; }
    }
    return c;
}
static inline uint32_t lz4_8_emit_ext(uint8_t *dst, uint32_t op, uint32_t n) {
    if (n >= 15u) {
        uint32_t rem = n - 15u;
        while (rem >= 255u) { dst[op++] = 255u; rem -= 255u; }
        dst[op++] = (uint8_t)rem;
    }
    return op;
}
uint16_t coproc_lz4_8_encode_lines(const uint8_t *src, uint16_t stride,
                                   uint16_t line_count,
                                   uint8_t *dst, uint16_t cap,
                                   uint16_t *out_lines_done) {
    uint16_t ht[256];
    uint32_t ip = 0u, anchor = 0u, op = 0u;
    uint32_t chk_op = 0u, chk_anchor = 0u, chk_ip = 0u;
    uint16_t chk_lines = 0u;

    if (line_count == 0u) {
        if (out_lines_done) *out_lines_done = 0u;
        return 0u;
    }
    if (stride == 0u) {
        if (out_lines_done) *out_lines_done = line_count;
        return 0u;
    }
    memset(ht, 0, sizeof(ht));

    uint32_t line_end = stride;
    for (uint16_t li = 0u; li < line_count; li++, line_end += stride) {
        while (ip + 4u <= line_end) {
            uint32_t v = (uint32_t)src[ip] | ((uint32_t)src[ip + 1u] << 8) |
                         ((uint32_t)src[ip + 2u] << 16) | ((uint32_t)src[ip + 3u] << 24);
            uint32_t h = (v * 2654435761u) >> 24;
            uint16_t ref1 = ht[h];
            ht[h] = (uint16_t)(ip + 1u);
            if (ref1 != 0u) {
                uint32_t ref = (uint32_t)ref1 - 1u;
                if (ref < ip) {
                    uint32_t dist = ip - ref;
                    if (dist <= 256u &&
                        src[ref] == src[ip] && src[ref + 1u] == src[ip + 1u] &&
                        src[ref + 2u] == src[ip + 2u] && src[ref + 3u] == src[ip + 3u]) {
                        uint32_t ml = 4u;
                        while (ip + ml < line_end && src[ref + ml] == src[ip + ml]) ml++;
                        uint32_t ll = ip - anchor;
                        uint32_t ml4 = ml - 4u;
                        uint32_t need = 2u + ll + lz4_8_ext_cnt(ll) + lz4_8_ext_cnt(ml4);
                        if (op + need > cap) goto rewind;
                        dst[op++] = (uint8_t)(((ll < 15u ? ll : 15u) << 4) | (ml4 < 15u ? ml4 : 15u));
                        op = lz4_8_emit_ext(dst, op, ll);
                        if (ll) { memcpy(dst + op, src + anchor, ll); op += ll; }
                        dst[op++] = (uint8_t)(dist - 1u);
                        op = lz4_8_emit_ext(dst, op, ml4);
                        ip += ml;
                        anchor = ip;
                        continue;
                    }
                }
            }
            ip++;
        }
        uint32_t rem_ll = line_end - anchor;
        uint32_t tail_need = (rem_ll == 0u) ? 0u : (1u + lz4_8_ext_cnt(rem_ll) + rem_ll);
        if (op + tail_need > cap) goto rewind;
        chk_op = op;
        chk_anchor = anchor;
        chk_ip = line_end;
        chk_lines = (uint16_t)(li + 1u);
    }

rewind:
    if (out_lines_done) *out_lines_done = chk_lines;
    if (chk_lines == 0u) return 0u;
    op = chk_op;
    uint32_t ll = chk_ip - chk_anchor;
    if (ll != 0u) {
        dst[op++] = (uint8_t)((ll < 15u ? ll : 15u) << 4);
        op = lz4_8_emit_ext(dst, op, ll);
        memcpy(dst + op, src + chk_anchor, ll);
        op += ll;
    }
    return (uint16_t)op;
}
#endif

int coproc_lz4_8_decode_block(const uint8_t *src, uint32_t src_len,
                              uint8_t *dst, uint32_t dst_cap) {
    uint32_t ip = 0u, op = 0u;
    while (ip < src_len) {
        uint8_t tok = src[ip++];
        uint32_t lit_len = (uint32_t)(tok >> 4);
        if (lit_len == 15u) {
            uint8_t s;
            do {
                if (ip >= src_len) return -1;
                s = src[ip++];
                lit_len += s;
                if (lit_len > dst_cap) return -1;
            } while (s == 255u);
        }
        if (ip + lit_len > src_len || op + lit_len > dst_cap) return -1;
        if (lit_len) { memcpy(dst + op, src + ip, lit_len); ip += lit_len; op += lit_len; }
        if (ip >= src_len) break;
        uint32_t off = (uint32_t)src[ip++] + 1u;
        if (off > op) return -1;
        uint32_t match_len = (uint32_t)(tok & 0x0Fu) + 4u;
        if ((tok & 0x0Fu) == 15u) {
            uint8_t s;
            do {
                if (ip >= src_len) return -1;
                s = src[ip++];
                match_len += s;
                if (match_len > dst_cap) return -1;
            } while (s == 255u);
        }
        if (op + match_len > dst_cap) return -1;
        for (uint32_t m = 0u; m < match_len; m++) {
            dst[op] = dst[op - off];
            op++;
        }
    }
    return (int)op;
}

/* =========================================================================
 * Geometry, BSP Tree Walk, Sort, Raycast, Collide, Spatial SFX, Pathfind
 * ========================================================================= */
static void walk_tree_rec(const coproc_plane_node_t *nodes, uint16_t n_nodes,
                          int16_t idx, int16_t cx, int16_t cy, uint8_t b2f,
                          uint16_t *out, uint16_t *count, uint16_t max_out, int depth) {
    if (*count >= max_out || depth > 32) return;
    if (idx < 0) {
        out[(*count)++] = (uint16_t)(~idx);
        return;
    }
    if ((uint16_t)idx >= n_nodes) return;
    const coproc_plane_node_t *nd = &nodes[idx];
    int64_t side = (int64_t)nd->nx * cx + (int64_t)nd->ny * cy - nd->d;
    int16_t first = (side >= 0) ? (b2f ? nd->back : nd->front) : (b2f ? nd->front : nd->back);
    int16_t second = (side >= 0) ? (b2f ? nd->front : nd->back) : (b2f ? nd->back : nd->front);
    walk_tree_rec(nodes, n_nodes, first, cx, cy, b2f, out, count, max_out, depth + 1);
    walk_tree_rec(nodes, n_nodes, second, cx, cy, b2f, out, count, max_out, depth + 1);
}

static void cmd_walk_tree(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                          const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_walk_tree_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_walk_tree_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint16_t sz = 0;
    const uint8_t *raw = slot_ptr(ctx, cmd.tree_slot, &sz);
    if (!raw || sz < sizeof(coproc_plane_node_t)) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.tree_slot); return;
    }
    uint16_t n_nodes = (uint16_t)(sz / sizeof(coproc_plane_node_t));
    uint16_t cap_leaves = (uint16_t)((COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_leaf_list_t)) / 2u);
    uint16_t max_leaves = cmd.max_leaves < cap_leaves ? cmd.max_leaves : cap_leaves;
    uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_leaf_list_t) + (uint32_t)max_leaves * 2u);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, max_leaves); return; }
    uint16_t count = 0;
    walk_tree_rec((const coproc_plane_node_t *)raw, n_nodes, cmd.root_node,
                  cmd.cam_x, cmd.cam_y, cmd.flags & 1u,
                  (uint16_t *)(out + sizeof(coproc_rsp_leaf_list_t)), &count, max_leaves, 0);
    wr_u16(out, count);
    fn(ctx->plat.user, COPROC_RSP_LEAF_LIST, hdr->seq, out,
       (uint16_t)(sizeof(coproc_rsp_leaf_list_t) + count * 2u));
}

/* Rotate the (a, b) pair by a Q14 cosine/sine. */
#ifdef UN_COPROC_XTENSA_ASM
#define rot2_q14 un_asm_rot2_q14
#else
static void rot2_q14(int32_t *a, int32_t *b, int32_t c, int32_t s) {
    int32_t t = (*a * c - *b * s) >> 14;
    *b = (*a * s + *b * c) >> 14;
    *a = t;
}
#endif

typedef struct { int32_t x, y, z; } cp_v3_t;

#ifdef UN_COPROC_XTENSA_ASM
#define clip_tri_near(in_, nz_, out_) un_asm_clip_tri_near(&(in_)[0].x, (nz_), &(out_)[0].x)
#else
static int clip_tri_near(const cp_v3_t in[3], int32_t near_z, cp_v3_t out[4]) {
    int n_out = 0;
    for (int i = 0; i < 3; i++) {
        cp_v3_t a = in[i], b = in[(i + 1) % 3];
        int ina = (a.z >= near_z), inb = (b.z >= near_z);
        if (ina) out[n_out++] = a;
        if (ina != inb) {
            int64_t dz = (int64_t)b.z - a.z;
            int64_t num = (int64_t)near_z - a.z;
            cp_v3_t iv;
            iv.x = (int32_t)(a.x + ((int64_t)(b.x - a.x) * num) / dz);
            iv.y = (int32_t)(a.y + ((int64_t)(b.y - a.y) * num) / dz);
            iv.z = near_z;
            out[n_out++] = iv;
        }
    }
    return n_out;
}
#endif

static void emit_proj_tri(const coproc_cmd_xform_project_t *cmd,
                          const cp_v3_t *v0, const cp_v3_t *v1, const cp_v3_t *v2,
                          const coproc_prim3d_t *t, uint16_t prim_id,
                          coproc_draw_tri_t *tris, uint16_t *emit, uint16_t max_out) {
    if (*emit >= max_out) return;
    const cp_v3_t *v[3] = { v0, v1, v2 };
    int16_t p[6];
    for (uint8_t i = 0; i < 3u; i++) {
        p[2u * i]      = (int16_t)(cmd->half_w + (v[i]->x * cmd->focal_q8) / v[i]->z);
        p[2u * i + 1u] = (int16_t)(cmd->half_h - (v[i]->y * cmd->focal_q8) / v[i]->z);
    }
    if ((cmd->flags & 1u) &&
        (int32_t)(p[2] - p[0]) * (p[5] - p[1]) - (int32_t)(p[3] - p[1]) * (p[4] - p[0]) <= 0) return;
    coproc_draw_tri_t *d = &tris[(*emit)++];
    memcpy(d, p, sizeof(p));
    d->depth_z = (int16_t)((v0->z + v1->z + v2->z) / 3);
    d->color = t->color; d->flags = t->flags; d->prim_id = prim_id;
}

static void cmd_xform_project(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                              const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_xform_project_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_xform_project_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint16_t vsz = 0, psz = 0;
    const uint8_t *vr = slot_ptr(ctx, cmd.vert_slot, &vsz);
    const uint8_t *pr = slot_ptr(ctx, cmd.prim_slot, &psz);
    if (!vr || !pr) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.vert_slot); return; }
    uint16_t nv = (uint16_t)(vsz / sizeof(coproc_vert3d_t));
    uint16_t np = (uint16_t)(psz / sizeof(coproc_prim3d_t));
    if (cmd.prim_count < np) np = cmd.prim_count;
    uint16_t max_out = (uint16_t)((COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_draw_list_t)) / sizeof(coproc_draw_tri_t));
    uint16_t alloc_tris = (uint16_t)((np * 2u < max_out) ? np * 2u : max_out);
    uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_draw_list_t) + (uint32_t)alloc_tris * sizeof(coproc_draw_tri_t));
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, alloc_tris); return; }
    const coproc_vert3d_t *verts = (const coproc_vert3d_t *)vr;
    const coproc_prim3d_t *prims = (const coproc_prim3d_t *)pr;
    coproc_draw_tri_t *tris = (coproc_draw_tri_t *)(out + sizeof(coproc_rsp_draw_list_t));
    uint16_t emit = 0;
    int32_t near_z = cmd.near_z > 0 ? cmd.near_z : 1;
    int32_t cy = cos_q14((uint16_t)cmd.yaw), sy = sin_q14((uint16_t)cmd.yaw);
    int32_t cp = cos_q14((uint16_t)cmd.pitch), sp = sin_q14((uint16_t)cmd.pitch);
    for (uint16_t i = 0; i < np && emit < alloc_tris; i++) {
        const coproc_prim3d_t *t = &prims[i];
        if (t->v0 >= nv || t->v1 >= nv || t->v2 >= nv) continue;
        cp_v3_t tri[3], clipped[4];
        for (uint8_t k = 0; k < 3u; k++) {
            const coproc_vert3d_t *v = &verts[k == 0u ? t->v0 : k == 1u ? t->v1 : t->v2];
            tri[k].x = (int32_t)v->x - cmd.cam_x;
            tri[k].y = (int32_t)v->y - cmd.cam_y;
            tri[k].z = (int32_t)v->z - cmd.cam_z;
            rot2_q14(&tri[k].x, &tri[k].z, cy, sy);
            rot2_q14(&tri[k].y, &tri[k].z, cp, sp);
        }
        int nc = clip_tri_near(tri, near_z, clipped);
        if (nc >= 3) emit_proj_tri(&cmd, &clipped[0], &clipped[1], &clipped[2], t, i, tris, &emit, alloc_tris);
        if (nc == 4) emit_proj_tri(&cmd, &clipped[0], &clipped[2], &clipped[3], t, i, tris, &emit, alloc_tris);
    }
    coproc_rsp_draw_list_t rh = { emit, (uint16_t)sizeof(coproc_draw_tri_t) };
    memcpy(out, &rh, sizeof(rh));
    fn(ctx->plat.user, COPROC_RSP_DRAW_LIST, hdr->seq, out,
       (uint16_t)(sizeof(rh) + emit * sizeof(coproc_draw_tri_t)));
}

static void cmd_span_walls(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_span_walls_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_span_walls_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint16_t ssz = 0;
    const uint8_t *sr = slot_ptr(ctx, cmd.seg_slot, &ssz);
    if (!sr || cmd.col_count == 0) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.seg_slot); return;
    }
    uint16_t max_cols = (uint16_t)((COPROC_MAX_PAYLOAD - 2u) / sizeof(coproc_wall_span_t));
    uint16_t ncols = cmd.col_count > max_cols ? max_cols : cmd.col_count;
    uint16_t nseg = (uint16_t)(ssz / sizeof(coproc_seg2d_t));
    const coproc_seg2d_t *segs = (const coproc_seg2d_t *)sr;
    uint8_t *out = ensure_scratch(ctx, 2u + (uint32_t)ncols * sizeof(coproc_wall_span_t));
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, ncols); return; }
    coproc_wall_span_t *spans = (coproc_wall_span_t *)(out + 2);
    int32_t cy = cos_q14((uint16_t)cmd.yaw), sy = sin_q14((uint16_t)cmd.yaw);
    int32_t near_z = cmd.near_z > 0 ? cmd.near_z : 1;
    int32_t hw = (int32_t)(ncols >> 1);
    uint16_t emit = 0;
    for (uint16_t c = 0; c < ncols; c++) {
        int32_t sx = (int32_t)c - hw;
        /* Ray direction in world space rotated by yaw (yaw=0 faces +X) */
        int32_t rdx = ((int32_t)cmd.focal * cy - sx * sy) >> 14;
        int32_t rdy = ((int32_t)cmd.focal * sy + sx * cy) >> 14;
        if (rdx == 0 && rdy == 0) continue;
        int32_t best_t_q8 = 0x7FFFFFFF;
        uint16_t best_tag = 0, best_u = 0;
        for (uint16_t s = 0; s < nseg; s++) {
            coproc_seg2d_t sg; memcpy(&sg, &segs[s], sizeof(sg));
            if (cmd.mask && !(sg.flags & cmd.mask)) continue;
            int64_t ex = (int64_t)sg.x1 - sg.x0, ey = (int64_t)sg.y1 - sg.y0;
            int64_t denom = (int64_t)rdx * ey - (int64_t)rdy * ex;
            if (denom == 0) continue;
            int64_t qpx = (int64_t)sg.x0 - cmd.cam_x, qpy = (int64_t)sg.y0 - cmd.cam_y;
            int64_t t_num = qpx * ey - qpy * ex;
            int64_t u_num = qpx * rdy - qpy * rdx;
            if (denom > 0 ? (t_num < 0 || u_num < 0 || u_num > denom)
                          : (t_num > 0 || u_num > 0 || u_num < denom)) continue;
            int64_t t_q8 = (t_num * 256) / denom;
            if (t_q8 >= near_z && t_q8 < best_t_q8) {
                best_t_q8 = (int32_t)t_q8;
                best_tag = sg.tag;
                best_u = (uint16_t)((u_num * 256) / denom);
            }
        }
        if (best_t_q8 != 0x7FFFFFFF) {
            /* Perpendicular depth avoids fisheye: dist * focal / 256 */
            int32_t z = (best_t_q8 * (cmd.focal > 0 ? cmd.focal : 1)) >> 8;
            if (z < near_z) z = near_z;
            int32_t hh = ((int32_t)cmd.wall_h * (cmd.focal > 0 ? cmd.focal : 1)) / (z * 2);
            int32_t y0 = cmd.half_h - hh;
            int32_t y1 = cmd.half_h + hh;
            if (y0 < 0) y0 = 0;
            if (y1 > 255) y1 = 255;
            int32_t light = 255 - (z >> 1);
            if (light < 16) light = 16;
            coproc_wall_span_t sp = {
                (uint8_t)(cmd.col_start + c), (uint8_t)y0, (uint8_t)y1,
                (uint8_t)light, best_tag, best_u
            };
            memcpy(&spans[emit++], &sp, sizeof(sp));
        }
    }
    wr_u16(out, emit);
    fn(ctx->plat.user, COPROC_RSP_SPAN_LIST, hdr->seq, out,
       (uint16_t)(2u + emit * sizeof(coproc_wall_span_t)));
}

static void cmd_flow_field(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_flow_field_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_flow_field_t c; memcpy(&c, p, sizeof(c));
    uint16_t gsz = 0;
    const uint8_t *grid = slot_ptr(ctx, c.nav_slot, &gsz);
    uint32_t n = (uint32_t)c.width * c.height;
    if (!grid || n == 0 || n > gsz || n > 1024u || c.gx >= c.width || c.gy >= c.height) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, c.nav_slot); return;
    }
    uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_grid_result_t) + n);
    uint16_t *dist = (uint16_t *)cp_alloc(ctx, n * sizeof(uint16_t));
    uint16_t *q    = (uint16_t *)cp_alloc(ctx, n * sizeof(uint16_t));
    if (!out || !dist || !q) {
        cp_free(ctx, dist); cp_free(ctx, q);
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)n); return;
    }
    uint8_t *dirs = out + sizeof(coproc_rsp_grid_result_t);
    for (uint32_t i = 0; i < n; i++) { dist[i] = 0xFFFFu; dirs[i] = 0xFFu; }
    static const int8_t  COPROC_ALIGN4 dx8[8]  = { 1, -1, 0, 0, 1, -1, 1, -1 };
    static const int8_t  COPROC_ALIGN4 dy8[8]  = { 0, 0, 1, -1, 1, 1, -1, -1 };
    /* Reverse direction from neighbor back toward goal */
    static const uint8_t COPROC_ALIGN4 rev8[8] = { 1, 0, 3, 2, 7, 6, 5, 4 };
    uint16_t ndirs = (c.flags & 1u) ? 8u : 4u;
    uint16_t goal = (uint16_t)(c.gy * c.width + c.gx);
    uint16_t qh = 0, qt = 0;
    dist[goal] = 0;
    dirs[goal] = 0xFEu; /* at goal */
    q[qt++] = goal;
    while (qh != qt) {
        uint16_t cur = q[qh++];
        int cx = cur % c.width, cy = cur / c.width;
        for (uint16_t d = 0; d < ndirs; d++) {
            int nx = cx + coproc_ro_i8(dx8, d), ny = cy + coproc_ro_i8(dy8, d);
            if (nx < 0 || ny < 0 || nx >= c.width || ny >= c.height) continue;
            uint16_t ni = (uint16_t)(ny * c.width + nx);
            if (grid[ni] != 0 || dist[ni] != 0xFFFFu) continue;
            dist[ni] = (uint16_t)(dist[cur] + 1u);
            dirs[ni] = coproc_ro_u8(rev8, d);
            if (qt < n) q[qt++] = ni;
        }
    }
    cp_free(ctx, dist); cp_free(ctx, q);
    coproc_rsp_grid_result_t rh = { c.width, c.height, (uint16_t)n, 0, 0 };
    memcpy(out, &rh, sizeof(rh));
    fn(ctx->plat.user, COPROC_RSP_GRID_RESULT, hdr->seq, out, (uint16_t)(sizeof(rh) + n));
}

static void cmd_grid_fov(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_grid_fov_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_grid_fov_t c; memcpy(&c, p, sizeof(c));
    uint16_t gsz = 0;
    const uint8_t *grid = slot_ptr(ctx, c.nav_slot, &gsz);
    uint32_t n = (uint32_t)c.width * c.height;
    uint32_t nbytes = (n + 7u) / 8u;
    if (!grid || n == 0 || n > gsz || nbytes + sizeof(coproc_rsp_grid_result_t) > COPROC_MAX_PAYLOAD ||
        c.ox >= c.width || c.oy >= c.height) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, c.nav_slot); return;
    }
    uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_grid_result_t) + nbytes);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)nbytes); return; }
    uint8_t *bits = out + sizeof(coproc_rsp_grid_result_t);
    memset(bits, 0, nbytes);
    int32_t r2 = (int32_t)c.radius * c.radius;
    int32_t y0 = (int32_t)c.oy - c.radius; if (y0 < 0) y0 = 0;
    int32_t y1 = (int32_t)c.oy + c.radius; if (y1 >= c.height) y1 = c.height - 1;
    int32_t x0 = (int32_t)c.ox - c.radius; if (x0 < 0) x0 = 0;
    int32_t x1 = (int32_t)c.ox + c.radius; if (x1 >= c.width) x1 = c.width - 1;
    for (int32_t ty = y0; ty <= y1; ty++) {
        for (int32_t tx = x0; tx <= x1; tx++) {
            int32_t dx = tx - (int32_t)c.ox, dy = ty - (int32_t)c.oy;
            if (dx * dx + dy * dy > r2) continue;
            /* Bresenham LOS from (ox,oy) to (tx,ty) */
            int32_t x = c.ox, y = c.oy;
            int32_t adx = dx < 0 ? -dx : dx, sx = dx < 0 ? -1 : 1;
            int32_t ady = dy < 0 ? dy : -dy, sy = dy < 0 ? -1 : 1;
            int32_t err = adx + ady, vis = 1;
            while (!(x == tx && y == ty)) {
                if (!(x == (int32_t)c.ox && y == (int32_t)c.oy) && grid[y * c.width + x] != 0) {
                    vis = 0; break;
                }
                int32_t e2 = 2 * err;
                if (e2 >= ady) { err += ady; x += sx; }
                if (e2 <= adx) { err += adx; y += sy; }
            }
            if (vis) {
                uint32_t idx = (uint32_t)(ty * c.width + tx);
                bits[idx >> 3] |= (uint8_t)(1u << (idx & 7u));
            }
        }
    }
    coproc_rsp_grid_result_t rh = { c.width, c.height, (uint16_t)nbytes, 1, 0 };
    memcpy(out, &rh, sizeof(rh));
    fn(ctx->plat.user, COPROC_RSP_GRID_RESULT, hdr->seq, out, (uint16_t)(sizeof(rh) + nbytes));
}

static void cmd_sort_index(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_sort_index_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_sort_index_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t need = (uint32_t)sizeof(cmd) + (uint32_t)cmd.count * sizeof(coproc_sort_entry_t);
    if (need > hdr->length) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return;
    }
    uint32_t out_bytes = (uint32_t)sizeof(coproc_rsp_draw_list_t) + (uint32_t)cmd.count * sizeof(coproc_sort_entry_t);
    uint8_t *out = ensure_scratch(ctx, out_bytes);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, cmd.count); return; }
    coproc_sort_entry_t *arr = (coproc_sort_entry_t *)(out + sizeof(coproc_rsp_draw_list_t));
    if (cmd.count) memcpy(arr, p + sizeof(cmd), (size_t)cmd.count * sizeof(coproc_sort_entry_t));
    int desc = cmd.flags & 1u;
    /* Stable insertion sort (tiny code, fast on ESP8266 for <=250 items) */
    for (uint16_t i = 1; i < cmd.count; i++) {
        coproc_sort_entry_t cur; memcpy(&cur, &arr[i], sizeof(cur));
        int32_t ck = rd_i32((const uint8_t *)&cur);
        uint16_t j = i;
        while (j > 0) {
            int32_t pk = rd_i32((const uint8_t *)&arr[j - 1]);
            int swap = desc ? (pk < ck) : (pk > ck);
            if (!swap) break;
            memcpy(&arr[j], &arr[j - 1], sizeof(cur));
            j--;
        }
        memcpy(&arr[j], &cur, sizeof(cur));
    }
    coproc_rsp_draw_list_t rh = { cmd.count, (uint16_t)sizeof(coproc_sort_entry_t) };
    memcpy(out, &rh, sizeof(rh));
    fn(ctx->plat.user, COPROC_RSP_DRAW_LIST, hdr->seq, out, (uint16_t)out_bytes);
}

static void cmd_ray_batch(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                          const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_ray_batch_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_ray_batch_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t need = (uint32_t)sizeof(cmd) + (uint32_t)cmd.ray_count * sizeof(coproc_ray_query_t);
    if (need > hdr->length) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.ray_count); return; }
    uint16_t ssz = 0;
    const uint8_t *sr = slot_ptr(ctx, cmd.seg_slot, &ssz);
    if (!sr) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.seg_slot); return; }
    uint16_t nseg = (uint16_t)(ssz / sizeof(coproc_seg2d_t));
    const coproc_seg2d_t *segs = (const coproc_seg2d_t *)sr;
    uint32_t out_bytes = (uint32_t)cmd.ray_count * sizeof(coproc_ray_hit_t);
    uint8_t *out = ensure_scratch(ctx, out_bytes ? out_bytes : 1u);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, cmd.ray_count); return; }
    coproc_ray_hit_t *hits = (coproc_ray_hit_t *)out;
    for (uint16_t r = 0; r < cmd.ray_count; r++) {
        coproc_ray_query_t q; memcpy(&q, p + sizeof(cmd) + (size_t)r * sizeof(q), sizeof(q));
        coproc_ray_hit_t best; memset(&best, 0, sizeof(best));
        int32_t best_t_q8 = (int32_t)q.max_dist << 8;
        if (q.max_dist == 0) best_t_q8 = 0x7FFFFFFF;
        for (uint16_t s = 0; s < nseg; s++) {
            coproc_seg2d_t sg; memcpy(&sg, &segs[s], sizeof(sg));
            if (q.mask && !(sg.flags & q.mask)) continue;
            int64_t sx = (int64_t)sg.x1 - sg.x0, sy = (int64_t)sg.y1 - sg.y0;
            int64_t denom = (int64_t)q.dx * sy - (int64_t)q.dy * sx;
            if (denom == 0) continue;
            int64_t qpx = (int64_t)sg.x0 - q.ox, qpy = (int64_t)sg.y0 - q.oy;
            int64_t t_num = qpx * sy - qpy * sx;
            int64_t u_num = qpx * q.dy - qpy * q.dx;
            if (denom > 0 ? (t_num < 0 || u_num < 0 || u_num > denom)
                          : (t_num > 0 || u_num > 0 || u_num < denom)) continue;
            int64_t t_q8 = (t_num * 256) / denom;
            if (t_q8 >= 0 && t_q8 < best_t_q8) {
                best_t_q8 = (int32_t)t_q8;
                best.hit = 1; best.seg_idx = s; best.tag = sg.tag;
                best.dist_q8 = (uint16_t)(t_q8 > 65535 ? 65535 : t_q8);
                best.hx = (int16_t)(q.ox + ((int64_t)q.dx * t_q8) / 256);
                best.hy = (int16_t)(q.oy + ((int64_t)q.dy * t_q8) / 256);
            }
        }
        memcpy(&hits[r], &best, sizeof(best));
    }
    fn(ctx->plat.user, COPROC_RSP_RAY_RESULTS, hdr->seq, out, (uint16_t)out_bytes);
}

static void cmd_collide_batch(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                              const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_collide_batch_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_collide_batch_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t need = (uint32_t)sizeof(cmd) + (uint32_t)cmd.box_count * sizeof(coproc_aabb_t);
    if (need > hdr->length) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.box_count); return; }
    uint16_t cap = (uint16_t)((COPROC_MAX_PAYLOAD - 2u) / sizeof(coproc_collide_pair_t));
    uint16_t max_p = (cmd.max_pairs && cmd.max_pairs < cap) ? cmd.max_pairs : cap;
    uint8_t *out = ensure_scratch(ctx, 2u + (uint32_t)max_p * sizeof(coproc_collide_pair_t));
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, max_p); return; }
    coproc_collide_pair_t *pairs = (coproc_collide_pair_t *)(out + 2);
    uint16_t cnt = 0;
    for (uint16_t i = 0; i < cmd.box_count && cnt < max_p; i++) {
        coproc_aabb_t a; memcpy(&a, p + sizeof(cmd) + (size_t)i * sizeof(a), sizeof(a));
        for (uint16_t j = (uint16_t)(i + 1u); j < cmd.box_count && cnt < max_p; j++) {
            coproc_aabb_t b; memcpy(&b, p + sizeof(cmd) + (size_t)j * sizeof(b), sizeof(b));
            if (a.mask && b.mask && !(a.mask & b.mask)) continue;
            if (a.x0 <= b.x1 && a.x1 >= b.x0 && a.y0 <= b.y1 && a.y1 >= b.y0) {
                coproc_collide_pair_t pr = { a.id, b.id };
                memcpy(&pairs[cnt++], &pr, sizeof(pr));
            }
        }
    }
    wr_u16(out, cnt);
    fn(ctx->plat.user, COPROC_RSP_COLLIDE_PAIRS, hdr->seq, out,
       (uint16_t)(2u + cnt * sizeof(coproc_collide_pair_t)));
}

static void cmd_math_batch(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_math_batch_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_math_batch_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t need = (uint32_t)sizeof(cmd) + (uint32_t)cmd.count * sizeof(coproc_math_in_t);
    if (need > hdr->length || (uint32_t)cmd.count * 4u > COPROC_MAX_PAYLOAD) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return;
    }
    uint8_t *out = ensure_scratch(ctx, cmd.count ? (uint32_t)cmd.count * 4u : 4u);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, cmd.count); return; }
    for (uint16_t i = 0; i < cmd.count; i++) {
        coproc_math_in_t in; memcpy(&in, p + sizeof(cmd) + (size_t)i * sizeof(in), sizeof(in));
        uint32_t r = 0;
        switch (cmd.math_op) {
            case COPROC_MATH_ATAN2:   r = atan2_u16(in.a, in.b); break;
            case COPROC_MATH_HYPOT:   r = isqrt32((uint32_t)((int32_t)in.a * in.a + (int32_t)in.b * in.b)); break;
            case COPROC_MATH_SINCOS: {
                uint16_t s = (uint16_t)sin_q14((uint16_t)in.a);
                uint16_t c = (uint16_t)cos_q14((uint16_t)in.a);
                r = ((uint32_t)s << 16) | c;
                break;
            }
            case COPROC_MATH_NOISE2D: r = noise2d_q8(in.a, in.b); break;
            default:
                send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_OPCODE, cmd.math_op);
                return;
        }
        wr_u32(out + (size_t)i * 4u, r);
    }
    fn(ctx->plat.user, COPROC_RSP_MATH_RESULTS, hdr->seq, out, (uint16_t)(cmd.count * 4u));
}

static int coproc_spatial_eval(int16_t lx, int16_t ly, int16_t lz, int32_t cy, int32_t sy,
                               int16_t ex, int16_t ey, int16_t ez, uint16_t max_dist,
                               uint8_t base_vol, uint8_t *out_vol, int8_t *out_pan, uint32_t *out_dist) {
    int32_t dx = (int32_t)ex - lx, dy = (int32_t)ey - ly, dz = (int32_t)ez - lz;
    uint32_t d = isqrt32((uint32_t)(dx * dx + dy * dy + dz * dz));
    if (out_dist) *out_dist = d;
    if (max_dist == 0 || d >= max_dist) {
        *out_vol = 0; *out_pan = 0;
        return 0;
    }
    uint32_t vol = ((uint32_t)base_vol * (max_dist - d)) / max_dist;
    int32_t right = (dx * cy - dz * sy) >> 14;
    int32_t pan = d ? (right * 100) / (int32_t)d : 0;
    if (pan < -100) pan = -100;
    if (pan > 100)  pan = 100;
    *out_vol = (uint8_t)vol;
    *out_pan = (int8_t)pan;
    return vol != 0;
}

static void cmd_spatial_sfx(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                            const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_spatial_sfx_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_spatial_sfx_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t need = (uint32_t)sizeof(cmd) + (uint32_t)cmd.count * sizeof(coproc_sfx_emitter_t);
    if (need > hdr->length) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return; }
    uint16_t cap = (uint16_t)((COPROC_MAX_PAYLOAD - 2u) / sizeof(coproc_sfx_trigger_t));
    uint16_t max_t = (cmd.max_triggers && cmd.max_triggers < cap) ? cmd.max_triggers : cap;
    uint8_t *out = ensure_scratch(ctx, 2u + (uint32_t)max_t * sizeof(coproc_sfx_trigger_t));
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, max_t); return; }
    coproc_sfx_trigger_t *trigs = (coproc_sfx_trigger_t *)(out + 2);
    uint16_t cnt = 0;
    int32_t cy = cos_q14((uint16_t)cmd.yaw), sy = sin_q14((uint16_t)cmd.yaw);
    for (uint16_t i = 0; i < cmd.count && cnt < max_t; i++) {
        coproc_sfx_emitter_t e; memcpy(&e, p + sizeof(cmd) + (size_t)i * sizeof(e), sizeof(e));
        uint8_t vol = 0; int8_t pan = 0; uint32_t d = 0;
        if (!coproc_spatial_eval(cmd.lx, cmd.ly, cmd.lz, cy, sy,
                                 e.x, e.y, e.z, e.max_dist, e.base_vol,
                                 &vol, &pan, &d)) continue;
        coproc_sfx_trigger_t t = { e.sfx_id, vol, pan, (uint16_t)(d > 65535u ? 65535u : d) };
        memcpy(&trigs[cnt++], &t, sizeof(t));
    }
    /* Sort descending by volume */
    for (uint16_t i = 1; i < cnt; i++) {
        coproc_sfx_trigger_t cur; memcpy(&cur, &trigs[i], sizeof(cur));
        uint16_t j = i;
        while (j > 0 && trigs[j - 1].volume < cur.volume) {
            memcpy(&trigs[j], &trigs[j - 1], sizeof(cur)); j--;
        }
        memcpy(&trigs[j], &cur, sizeof(cur));
    }
    wr_u16(out, cnt);
    fn(ctx->plat.user, COPROC_RSP_SFX_TRIGGERS, hdr->seq, out,
       (uint16_t)(2u + cnt * sizeof(coproc_sfx_trigger_t)));
}

static void cmd_pathfind(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_pathfind_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_pathfind_t c; memcpy(&c, p, sizeof(c));
    uint16_t gsz = 0;
    const uint8_t *grid = slot_ptr(ctx, c.nav_slot, &gsz);
    if (!grid || c.width == 0 || c.height == 0 || (uint32_t)c.width * c.height > gsz) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, c.nav_slot); return;
    }
    uint32_t n = (uint32_t)c.width * c.height;
    if (c.sx >= c.width || c.sy >= c.height || c.gx >= c.width || c.gy >= c.height || n > 1024u) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, (uint16_t)n); return;
    }
    int16_t *parent = (int16_t *)cp_alloc(ctx, n * sizeof(int16_t));
    uint16_t *gscore = (uint16_t *)cp_alloc(ctx, n * sizeof(uint16_t));
    uint16_t *queue  = (uint16_t *)cp_alloc(ctx, n * sizeof(uint16_t));
    if (!parent || !gscore || !queue) {
        cp_free(ctx, parent); cp_free(ctx, gscore); cp_free(ctx, queue);
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)n); return;
    }
    for (uint32_t i = 0; i < n; i++) { parent[i] = -1; gscore[i] = 0xFFFFu; }
    uint16_t start = (uint16_t)(c.sy * c.width + c.sx);
    uint16_t goal  = (uint16_t)(c.gy * c.width + c.gx);
    uint16_t qh = 0, qt = 0, found = 0;
    uint16_t use_astar = (c.flags & 2u) != 0;
    uint16_t ndirs = (c.flags & 1u) ? 8u : 4u;
    static const int8_t COPROC_ALIGN4 dx8[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
    static const int8_t COPROC_ALIGN4 dy8[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };
    parent[start] = (int16_t)start;
    gscore[start] = 0;
    queue[qt++] = start;
    uint32_t steps = 0, max_s = c.max_steps ? c.max_steps : n * 4u;
    while (qh != qt && steps < max_s) {
        steps++;
        uint16_t cur;
        if (use_astar) {
            uint16_t best_i = qh, best_f = 0xFFFFu;
            for (uint16_t i = qh; i < qt; i++) {
                uint16_t idx = queue[i];
                int cx = idx % c.width, cy = idx / c.width;
                int h = (cx > (int)c.gx ? cx - (int)c.gx : (int)c.gx - cx) +
                        (cy > (int)c.gy ? cy - (int)c.gy : (int)c.gy - cy);
                uint16_t f = (uint16_t)(gscore[idx] + h);
                if (f < best_f) { best_f = f; best_i = i; }
            }
            cur = queue[best_i];
            queue[best_i] = queue[qh++];
        } else {
            cur = queue[qh++];
        }
        if (cur == goal) { found = 1; break; }
        int cx = cur % c.width, cy = cur / c.width;
        for (uint16_t d = 0; d < ndirs; d++) {
            int nx = cx + coproc_ro_i8(dx8, d), ny = cy + coproc_ro_i8(dy8, d);
            if (nx < 0 || ny < 0 || nx >= c.width || ny >= c.height) continue;
            uint16_t ni = (uint16_t)(ny * c.width + nx);
            if (grid[ni] != 0 || parent[ni] != -1) continue;
            parent[ni] = (int16_t)cur;
            gscore[ni] = (uint16_t)(gscore[cur] + 1u);
            if (qt < n) queue[qt++] = ni;
        }
    }
    uint16_t max_wp = (uint16_t)((COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_path_result_t)) / 4u);
    uint16_t path_len = 0;
    if (found) {
        uint16_t cur = goal;
        while (path_len < max_wp) {
            queue[path_len++] = cur;
            if (cur == start) break;
            cur = (uint16_t)parent[cur];
        }
    }
    uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_path_result_t) + (uint32_t)path_len * 4u);
    if (out) {
        coproc_rsp_path_result_t rh = { (uint8_t)found, 0, path_len };
        memcpy(out, &rh, sizeof(rh));
        for (uint16_t i = 0; i < path_len; i++) {
            uint16_t idx = queue[path_len - 1u - i];
            wr_u16(out + sizeof(rh) + i * 4u, (uint16_t)(idx % c.width));
            wr_u16(out + sizeof(rh) + i * 4u + 2u, (uint16_t)(idx / c.width));
        }
        fn(ctx->plat.user, COPROC_RSP_PATH_RESULT, hdr->seq, out,
           (uint16_t)(sizeof(rh) + path_len * 4u));
    } else {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, path_len);
    }
    cp_free(ctx, parent); cp_free(ctx, gscore); cp_free(ctx, queue);
}

/* =========================================================================
 * Internal Framebuffer Rasterizer, HAM4, RLE & XOR-RLE Packing
 * ========================================================================= */
static inline uint8_t rgb332_blend50(uint8_t dst, uint8_t src) {
    return (uint8_t)(((dst & 0xB6u) >> 1) + ((src & 0xB6u) >> 1) + (dst & src & 0x49u));
}

#ifdef UN_COPROC_XTENSA_ASM
static inline uint8_t fb_blend_px(const coproc_ctx_t *ctx, int16_t x, int16_t y, uint8_t dst, uint8_t src) {
    uint32_t mft = (uint32_t)ctx->blend_mode |
                   ((uint32_t)ctx->blend_flags << 8) |
                   ((uint32_t)ctx->blend_tint << 16);
    return un_asm_fb_blend_px(x, y, dst, src, mft);
}
#else
static uint8_t fb_blend_px(const coproc_ctx_t *ctx, int16_t x, int16_t y, uint8_t dst, uint8_t src) {
    uint8_t s = (ctx->blend_flags & COPROC_BLEND_FLAG_USE_TINT) ? ctx->blend_tint : src;
    switch (ctx->blend_mode) {
        case COPROC_BLEND_ALPHA50:
            return rgb332_blend50(dst, s);
        case COPROC_BLEND_ALPHA25:
            return rgb332_blend50(dst, rgb332_blend50(dst, s));
        case COPROC_BLEND_ALPHA75:
            return rgb332_blend50(s, rgb332_blend50(dst, s));
        case COPROC_BLEND_ADD: {
            uint8_t r = (uint8_t)((dst & 0x07u) + (s & 0x07u));
            uint8_t g = (uint8_t)(((dst >> 3) & 0x07u) + ((s >> 3) & 0x07u));
            uint8_t b = (uint8_t)(((dst >> 6) & 0x03u) + ((s >> 6) & 0x03u));
            if (r > 7u) r = 7u;
            if (g > 7u) g = 7u;
            if (b > 3u) b = 3u;
            return (uint8_t)((b << 6) | (g << 3) | r);
        }
        case COPROC_BLEND_SUB: {
            int r = (int)(dst & 0x07u) - (int)(s & 0x07u);
            int g = (int)((dst >> 3) & 0x07u) - (int)((s >> 3) & 0x07u);
            int b = (int)((dst >> 6) & 0x03u) - (int)((s >> 6) & 0x03u);
            if (r < 0) r = 0;
            if (g < 0) g = 0;
            if (b < 0) b = 0;
            return (uint8_t)((b << 6) | (g << 3) | r);
        }
        case COPROC_BLEND_MUL_TINT: {
            uint8_t t = ctx->blend_tint;
            uint8_t r = (uint8_t)(((dst & 0x07u) * (t & 0x07u) + 3u) / 7u);
            uint8_t g = (uint8_t)((((dst >> 3) & 0x07u) * ((t >> 3) & 0x07u) + 3u) / 7u);
            uint8_t b = (uint8_t)((((dst >> 6) & 0x03u) * ((t >> 6) & 0x03u) + 1u) / 3u);
            return (uint8_t)((b << 6) | (g << 3) | r);
        }
        case COPROC_BLEND_BAYER50:
            return (((x ^ y) & 1) == 0) ? s : dst;
        case COPROC_BLEND_SILHOUETTE:
            return ctx->blend_tint;
        case COPROC_BLEND_XOR:
            return (uint8_t)(dst ^ s);
        default:
            return src;
    }
}
#endif

static inline int fb_is_2bpp(const coproc_ctx_t *ctx) {
    return (ctx->fb_flags & COPROC_FB_FLAG_PACKED_2BPP) != 0u;
}

static inline int fb_is_4bpp(const coproc_ctx_t *ctx) {
    return (ctx->fb_flags & COPROC_FB_FLAG_PACKED_4BPP) != 0u;
}
#ifdef UN_COPROC_XTENSA_ASM
static COPROC_NOINLINE int fb_is_8bpp_replace(const coproc_ctx_t *ctx) {
    return ctx->blend_mode == COPROC_BLEND_REPLACE &&
           !(ctx->fb_flags & (COPROC_FB_FLAG_PACKED_2BPP | COPROC_FB_FLAG_PACKED_4BPP));
}
#endif

static inline void fb_mark_dirty(coproc_ctx_t *ctx, int16_t y) {
    if (y >= 0 && (uint16_t)y < 256u) {
        ctx->fb_dirty_rows[(uint16_t)y >> 3] |= (uint8_t)(1u << (y & 7));
    }
}

static inline uint8_t fb_get(const coproc_ctx_t *ctx, int16_t x, int16_t y) {
    if (!ctx->fb_pixels || x < 0 || y < 0 || (uint16_t)x >= ctx->fb_w || (uint16_t)y >= ctx->fb_h) return 0u;
    if (fb_is_2bpp(ctx)) {
        uint8_t b = ctx->fb_pixels[(uint32_t)y * ctx->fb_row_stride + ((uint32_t)x >> 2)];
        return (uint8_t)((b >> (6u - ((uint8_t)x & 3u) * 2u)) & 3u);
    }
    if (fb_is_4bpp(ctx)) {
        uint8_t b = ctx->fb_pixels[(uint32_t)y * ctx->fb_row_stride + ((uint32_t)x >> 1)];
        return (x & 1) ? (uint8_t)(b & 0x0Fu) : (uint8_t)(b >> 4);
    }
    return ctx->fb_pixels[(uint32_t)y * ctx->fb_w + (uint32_t)x];
}

static void fb_put(coproc_ctx_t *ctx, int16_t x, int16_t y, uint8_t c) {
    if (!ctx->fb_pixels || x < ctx->clip_x0 || x >= ctx->clip_x1 ||
        y < ctx->clip_y0 || y >= ctx->clip_y1) return;
    fb_mark_dirty(ctx, y);
#ifdef UN_COPROC_XTENSA_ASM
    if (fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) {
        un_asm_fb_put_packed(ctx->fb_pixels + (uint32_t)y * ctx->fb_row_stride,
                             (uint32_t)x, (uint32_t)y, c,
                             (uint32_t)ctx->blend_mode | (fb_is_2bpp(ctx) ? 0x100u : 0u),
                             ctx->blend_tint);
        return;
    }
#else
    if (fb_is_2bpp(ctx)) {
        uint32_t bi = (uint32_t)y * ctx->fb_row_stride + ((uint32_t)x >> 2);
        uint8_t sh = (uint8_t)(6u - ((uint8_t)x & 3u) * 2u);
        uint8_t v = (uint8_t)(c & 3u);
        if (ctx->blend_mode == COPROC_BLEND_BAYER50) {
            if (((x ^ y) & 1) != 0) return;
        } else if (ctx->blend_mode == COPROC_BLEND_XOR) {
            ctx->fb_pixels[bi] ^= (uint8_t)(v << sh);
            return;
        } else if (ctx->blend_mode == COPROC_BLEND_SILHOUETTE) {
            v = (uint8_t)(ctx->blend_tint & 3u);
        }
        ctx->fb_pixels[bi] = (uint8_t)((ctx->fb_pixels[bi] & ~(3u << sh)) | (v << sh));
        return;
    }
    if (fb_is_4bpp(ctx)) {
        uint32_t bi = (uint32_t)y * ctx->fb_row_stride + ((uint32_t)x >> 1);
        uint8_t v = (uint8_t)(c & 0x0Fu);
        if (ctx->blend_mode == COPROC_BLEND_BAYER50) {
            if (((x ^ y) & 1) != 0) return;
        } else if (ctx->blend_mode == COPROC_BLEND_XOR) {
            if (x & 1) ctx->fb_pixels[bi] ^= v;
            else       ctx->fb_pixels[bi] ^= (uint8_t)(v << 4);
            return;
        } else if (ctx->blend_mode == COPROC_BLEND_SILHOUETTE) {
            v = (uint8_t)(ctx->blend_tint & 0x0Fu);
        }
        if (x & 1) ctx->fb_pixels[bi] = (uint8_t)((ctx->fb_pixels[bi] & 0xF0u) | v);
        else       ctx->fb_pixels[bi] = (uint8_t)((ctx->fb_pixels[bi] & 0x0Fu) | (uint8_t)(v << 4));
        return;
    }
#endif
    uint32_t idx = (uint32_t)y * ctx->fb_w + (uint32_t)x;
    ctx->fb_pixels[idx] = (ctx->blend_mode == COPROC_BLEND_REPLACE)
                        ? c : fb_blend_px(ctx, x, y, ctx->fb_pixels[idx], c);
}

static uint8_t fb_fill_byte(const coproc_ctx_t *ctx, uint8_t c) {
    return fb_is_2bpp(ctx) ? (uint8_t)((c & 3u) * 0x55u)
         : fb_is_4bpp(ctx) ? (uint8_t)((c & 0x0Fu) * 0x11u) : c;
}

#if defined(__GNUC__) || defined(__clang__)
typedef uint32_t __attribute__((may_alias)) fb_word_t;
#endif

/* Exact x of an edge on each pixel row, stepped as whole + r/d. */
typedef struct { int32_t x, dx; uint32_t r, dr, d; } fb_edge_t;
#ifdef UN_COPROC_XTENSA_ASM
_Static_assert(sizeof(fb_edge_t) == 20 && offsetof(fb_edge_t, x) == 0 &&
               offsetof(fb_edge_t, dx) == 4 && offsetof(fb_edge_t, r) == 8 &&
               offsetof(fb_edge_t, dr) == 12 && offsetof(fb_edge_t, d) == 16,
               "un_asm_fb_edge_init/fb_rows_fast expect packed 20B fb_edge_t");
#endif

/* One row through fb_put(): blend modes, and depth >= 0 with a Z buffer. */
static COPROC_NOINLINE void fb_row_put(coproc_ctx_t *ctx, int32_t y, int32_t x0, int32_t x1,
                                       uint8_t c, int depth) {
    uint8_t *z = depth < 0 ? NULL : ctx->fb_zbuf + (uint32_t)y * ctx->fb_w;
    for (; x0 < x1; x0++) {
        if (z) {
            if (depth >= z[x0]) continue;
            z[x0] = (uint8_t)depth;
        }
        fb_put(ctx, (int16_t)x0, (int16_t)y, c);
    }
}

/* Fill e[0].x..e[1].x-1 on rows y..end-1, stepping both edges. The caller has clipped the
 * rows. Draws and marks exactly what fb_put() on every pixel would. */
static void fb_rows(coproc_ctx_t *ctx, fb_edge_t *e, int32_t y, int32_t end,
                    uint8_t c, int depth) {
    uint32_t sh = fb_is_2bpp(ctx) ? 2u : fb_is_4bpp(ctx) ? 1u : 0u;
    int is_xor = ctx->blend_mode == COPROC_BLEND_XOR && sh != 0u;
    int32_t bx0 = ctx->clip_x0, bx1 = ctx->clip_x1;
#ifdef UN_COPROC_XTENSA_ASM
    int zfast = (depth >= 0 && ctx->fb_zbuf != NULL &&
                 ctx->blend_mode == COPROC_BLEND_REPLACE && sh == 0u);
    if (zfast || (depth < 0 && (ctx->blend_mode == COPROC_BLEND_REPLACE || is_xor))) {
        uint32_t stride = ctx->fb_row_stride;
        uint32_t ro = (uint32_t)y * stride;
        uint8_t *ptrs[3] = {
            ctx->fb_pixels + ro,
            ctx->fb_dirty_rows,
            zfast ? (ctx->fb_zbuf + ro) : NULL
        };
        uint32_t mode = zfast ? 8u : (sh | (is_xor ? 4u : 0u));
        un_asm_fb_rows_fast(ptrs, e,
                            (uint32_t)(uint16_t)y | ((uint32_t)(uint16_t)end << 16),
                            (uint32_t)(uint16_t)bx0 | ((uint32_t)(uint16_t)bx1 << 16),
                            stride | (mode << 16),
                            zfast ? ((uint32_t)c | ((uint32_t)(uint8_t)depth << 8))
                                  : (uint32_t)fb_fill_byte(ctx, c));
        return;
    }
    int32_t lx = e[0].x, rx = e[1].x;
    uint32_t lr = e[0].r, rr = e[1].r;
    for (; y < end; y++) {
        int32_t x0 = lx < bx0 ? bx0 : lx, x1 = rx > bx1 ? bx1 : rx;
        lx += e[0].dx; lr += e[0].dr;
        if (lr >= e[0].d) { lr -= e[0].d; lx++; }
        rx += e[1].dx; rr += e[1].dr;
        if (rr >= e[1].d) { rr -= e[1].d; rx++; }
        if (x0 < x1) fb_row_put(ctx, y, x0, x1, c, depth);
    }
    e[0].x = lx; e[0].r = lr; e[1].x = rx; e[1].r = rr;
#else
    int slow = depth >= 0 || (ctx->blend_mode != COPROC_BLEND_REPLACE && !is_xor);
    uint32_t stride = ctx->fb_row_stride;
    uint8_t *row = ctx->fb_pixels + (uint32_t)y * stride, fill = fb_fill_byte(ctx, c);
    int32_t lx = e[0].x, rx = e[1].x;
    uint32_t lr = e[0].r, rr = e[1].r;
    for (; y < end; y++, row += stride) {
        int32_t x0 = lx < bx0 ? bx0 : lx, x1 = rx > bx1 ? bx1 : rx;
        lx += e[0].dx; lr += e[0].dr;
        if (lr >= e[0].d) { lr -= e[0].d; lx++; }
        rx += e[1].dx; rr += e[1].dr;
        if (rr >= e[1].d) { rr -= e[1].d; rx++; }
        if (x0 >= x1) continue;
        if (slow) { fb_row_put(ctx, y, x0, x1, c, depth); continue; }
        if (y < 256) ctx->fb_dirty_rows[y >> 3] |= (uint8_t)(1u << (y & 7));
        uint8_t *p = row + ((uint32_t)x0 >> sh), *q = row + ((uint32_t)x1 >> sh);
        if (sh) { /* The first and last bytes may be shared (pixels are MSB first). */
            uint32_t m = (1u << sh) - 1u, bs = 3u - sh;
            uint32_t head = 0xFFu >> (((uint32_t)x0 & m) << bs);
            uint32_t tail = 0xFFu & ~(0xFFu >> (((uint32_t)x1 & m) << bs));
            uint32_t keep = is_xor ? 0u : 0xFFu;
            if (p == q) { head &= tail; tail = 0u; }
            if (head != 0xFFu) { *p = (uint8_t)(*p ^ (((*p & keep) ^ fill) & head)); p++; }
            if (tail) *q = (uint8_t)(*q ^ (((*q & keep) ^ fill) & tail));
            if (is_xor) { while (p < q) *p++ ^= fill; continue; }
        }
#if defined(__GNUC__) || defined(__clang__)
        if (q - p >= 8) {
            uint32_t w = fill * 0x01010101u;
            while ((uintptr_t)p & 3u) *p++ = fill;
            do { *(fb_word_t *)p = w; p += 4; } while (q - p >= 4);
        }
#endif
        for (; q - p >= 4; p += 4) p[0] = p[1] = p[2] = p[3] = fill;
        while (p < q) *p++ = fill;
    }
    e[0].x = lx; e[1].x = rx; e[0].r = lr; e[1].r = rr;
#endif
}

static void fb_clear_all(coproc_ctx_t *ctx, uint8_t color) {
    if (!ctx->fb_pixels) return;
    memset(ctx->fb_pixels, fb_fill_byte(ctx, color), ctx->fb_bytes);
    if (ctx->fb_zbuf) memset(ctx->fb_zbuf, 0xFF, ctx->fb_bytes);
    memset(ctx->fb_dirty_rows, 0xFF, sizeof(ctx->fb_dirty_rows));
    ctx->fb_dirty_x0 = 0u;
    ctx->fb_dirty_x1 = 0xFFu;
    COPROC_ADD_CYC(ctx, ctx->fb_bytes * (ctx->fb_zbuf ? 2u : 1u) * COPROC_CYC_FB_CLEAR_PER_BYTE);
}

static void fb_set_clip(coproc_ctx_t *ctx, int16_t x, int16_t y, uint16_t w, uint16_t h) {
    if (w == 0u || h == 0u) {
        ctx->clip_x0 = 0; ctx->clip_y0 = 0;
        ctx->clip_x1 = (int16_t)ctx->fb_w;
        ctx->clip_y1 = (int16_t)ctx->fb_h;
        ctx->fb_dirty_x0 = 0u;
        ctx->fb_dirty_x1 = 0xFFu;
        return;
    }
    int32_t x0 = x, y0 = y;
    int32_t x1 = (int32_t)x + (int32_t)w;
    int32_t y1 = (int32_t)y + (int32_t)h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int32_t)ctx->fb_w) x1 = (int32_t)ctx->fb_w;
    if (y1 > (int32_t)ctx->fb_h) y1 = (int32_t)ctx->fb_h;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    ctx->clip_x0 = (int16_t)x0; ctx->clip_y0 = (int16_t)y0;
    ctx->clip_x1 = (int16_t)x1; ctx->clip_y1 = (int16_t)y1;
    if (x1 > x0 && y1 > y0) {
        uint8_t sh = fb_is_2bpp(ctx) ? 2u : (fb_is_4bpp(ctx) ? 1u : 0u);
        uint16_t b0 = (uint16_t)x0 >> sh, b1 = (uint16_t)(x1 - 1) >> sh;
        if (b0 < ctx->fb_dirty_x0) ctx->fb_dirty_x0 = (uint8_t)b0;
        if (b1 > 255u) b1 = 255u;
        if ((uint8_t)b1 > ctx->fb_dirty_x1) ctx->fb_dirty_x1 = (uint8_t)b1;
    }
}

static void fb_rect(coproc_ctx_t *ctx, int16_t x, int16_t y, uint16_t w, uint16_t h, uint8_t c) {
    if (!ctx->fb_pixels || w == 0u || h == 0u) return;
    int32_t x0 = x < ctx->clip_x0 ? ctx->clip_x0 : x;
    int32_t y0 = y < ctx->clip_y0 ? ctx->clip_y0 : y;
    int32_t x1 = (int32_t)x + (int32_t)w;
    int32_t y1 = (int32_t)y + (int32_t)h;
    if (x1 > ctx->clip_x1) x1 = ctx->clip_x1;
    if (y1 > ctx->clip_y1) y1 = ctx->clip_y1;
    if (x0 >= x1 || y0 >= y1) return;
    COPROC_ADD_CYC(ctx, COPROC_CYC_FB_RECT_BASE +
                   (uint32_t)(y1 - y0) * (COPROC_CYC_FB_RECT_PER_ROW +
                   (uint32_t)(x1 - x0) * COPROC_CYC_FB_RECT_PER_PX));
#ifdef UN_COPROC_XTENSA_ASM
    if (fb_is_8bpp_replace(ctx)) {
#else
    if (ctx->blend_mode == COPROC_BLEND_REPLACE && !fb_is_2bpp(ctx) && !fb_is_4bpp(ctx)) {
#endif
        uint32_t stride = ctx->fb_row_stride;
        uint32_t span = (uint32_t)(x1 - x0);
        uint8_t *row = ctx->fb_pixels + (uint32_t)y0 * stride + (uint32_t)x0;
        for (int32_t yy = y0; yy < y1; yy++, row += stride) {
            memset(row, c, span);
            if (yy < 256) ctx->fb_dirty_rows[yy >> 3] |= (uint8_t)(1u << (yy & 7));
        }
        return;
    }
    fb_edge_t e[2] = { { x0, 0, 0u, 0u, 1u }, { x1, 0, 0u, 0u, 1u } };
    fb_rows(ctx, e, y0, y1, c, -1);
}

static void fb_blit_copy(coproc_ctx_t *ctx, int16_t sx, int16_t sy, int16_t dx, int16_t dy,
                         uint16_t w, uint16_t h) {
    if (!ctx->fb_pixels || w == 0u || h == 0u) return;
    int32_t rx0 = 0, ry0 = 0, rx1 = (int32_t)w, ry1 = (int32_t)h;
    if (sx < 0) rx0 = -sx;
    if (sy < 0) ry0 = -sy;
    if (dx + rx0 < ctx->clip_x0) rx0 = ctx->clip_x0 - dx;
    if (dy + ry0 < ctx->clip_y0) ry0 = ctx->clip_y0 - dy;
    if (sx + rx1 > (int32_t)ctx->fb_w) rx1 = (int32_t)ctx->fb_w - sx;
    if (sy + ry1 > (int32_t)ctx->fb_h) ry1 = (int32_t)ctx->fb_h - sy;
    if (dx + rx1 > ctx->clip_x1) rx1 = ctx->clip_x1 - dx;
    if (dy + ry1 > ctx->clip_y1) ry1 = ctx->clip_y1 - dy;
    if (rx0 >= rx1 || ry0 >= ry1) return;
    int16_t cw = (int16_t)(rx1 - rx0), ch = (int16_t)(ry1 - ry0);
    int16_t s0x = (int16_t)(sx + rx0), s0y = (int16_t)(sy + ry0);
    int16_t d0x = (int16_t)(dx + rx0), d0y = (int16_t)(dy + ry0);
    int y_rev = (d0y > s0y);
    int x_rev = (d0y == s0y && d0x > s0x);
    int fast_bytes = (!fb_is_2bpp(ctx) && !fb_is_4bpp(ctx)) ||
                     (fb_is_2bpp(ctx) && (((s0x | d0x | cw) & 3) == 0)) ||
                     (fb_is_4bpp(ctx) && (((s0x | d0x | cw) & 1) == 0));
    for (int16_t yi = 0; yi < ch; yi++) {
        int16_t row_off = y_rev ? (int16_t)(ch - 1 - yi) : yi;
        int16_t spy = (int16_t)(s0y + row_off);
        int16_t dpy = (int16_t)(d0y + row_off);
        fb_mark_dirty(ctx, dpy);
        if (fast_bytes) {
            uint16_t bx_s = fb_is_2bpp(ctx) ? (uint16_t)(s0x >> 2)
                          : fb_is_4bpp(ctx) ? (uint16_t)(s0x >> 1) : (uint16_t)s0x;
            uint16_t bx_d = fb_is_2bpp(ctx) ? (uint16_t)(d0x >> 2)
                          : fb_is_4bpp(ctx) ? (uint16_t)(d0x >> 1) : (uint16_t)d0x;
            uint16_t bn   = fb_is_2bpp(ctx) ? (uint16_t)(cw >> 2)
                          : fb_is_4bpp(ctx) ? (uint16_t)(cw >> 1)  : (uint16_t)cw;
            memmove(ctx->fb_pixels + (uint32_t)dpy * ctx->fb_row_stride + bx_d,
                    ctx->fb_pixels + (uint32_t)spy * ctx->fb_row_stride + bx_s, bn);
        } else {
            uint8_t saved_blend = ctx->blend_mode;
            ctx->blend_mode = COPROC_BLEND_REPLACE;
            for (int16_t xi = 0; xi < cw; xi++) {
                int16_t col_off = x_rev ? (int16_t)(cw - 1 - xi) : xi;
                uint8_t pv = fb_get(ctx, (int16_t)(s0x + col_off), spy);
                fb_put(ctx, (int16_t)(d0x + col_off), dpy, pv);
            }
            ctx->blend_mode = saved_blend;
        }
    }
}

static void fb_draw_glyph_1bpp(coproc_ctx_t *ctx, int16_t cx, int16_t cy,
                               const uint8_t *gp, uint8_t gw, uint8_t gh,
                               uint8_t gbytes, uint8_t colmaj, uint8_t opaque,
                               uint8_t fg, uint8_t bg) {
    uint8_t row_bytes = (uint8_t)((gw + 7u) >> 3);
    for (uint8_t gy = 0; gy < gh; gy++) {
        int16_t py = (int16_t)(cy + gy);
        if (py < ctx->clip_y0 || py >= ctx->clip_y1) continue;
        for (uint8_t gx = 0; gx < gw; gx++) {
            uint8_t on;
            if (colmaj) {
                on = (gx < gbytes) ? (uint8_t)((gp[gx] >> gy) & 1u) : 0u;
            } else {
                uint32_t ro = (uint32_t)gy * row_bytes + (gx >> 3);
                on = (ro < gbytes) ? (uint8_t)((gp[ro] >> (7u - (gx & 7u))) & 1u) : 0u;
            }
            if (on) fb_put(ctx, (int16_t)(cx + gx), py, fg);
            else if (opaque) fb_put(ctx, (int16_t)(cx + gx), py, bg);
        }
    }
}

static void fb_glyph_run(coproc_ctx_t *ctx, const uint8_t *font, uint16_t fsz,
                         const coproc_fb_op_glyph_run_t *g, const uint8_t *chars) {
    if (!ctx->fb_pixels || !font || !g->glyph_w || !g->glyph_h || !g->glyph_bytes) return;
    uint8_t opaque = (g->flags & COPROC_GLYPH_FLAG_OPAQUE) != 0u;
    uint8_t colmaj = (g->flags & COPROC_GLYPH_FLAG_COLMAJ) != 0u;
    int16_t cx = g->x;
    for (uint8_t ci = 0; ci < g->count; ci++, cx = (int16_t)(cx + g->stride_x)) {
        uint8_t ch = chars[ci];
        uint8_t idx = (ch >= g->first_char) ? (uint8_t)(ch - g->first_char) : 0u;
        uint32_t off = (uint32_t)idx * g->glyph_bytes;
        if (off + g->glyph_bytes > fsz) continue;
        fb_draw_glyph_1bpp(ctx, cx, g->y, font + off, g->glyph_w, g->glyph_h,
                           g->glyph_bytes, colmaj, opaque, g->fg_color, g->bg_color);
    }
}

static void fb_ui_box(coproc_ctx_t *ctx, const coproc_fb_op_ui_box_t *ub) {
    if (!ctx->fb_pixels || ub->w == 0u || ub->h == 0u) return;
    int16_t x = ub->x, y = ub->y;
    uint16_t w = ub->w, h = ub->h;
    if (ub->flags & COPROC_UIBOX_SHADOW) {
        fb_rect(ctx, (int16_t)(x + (int16_t)w), (int16_t)(y + 1), 1u, h, ub->out_col);
        fb_rect(ctx, (int16_t)(x + 1), (int16_t)(y + (int16_t)h), w, 1u, ub->out_col);
    }
    if (ub->flags & COPROC_UIBOX_OUTLINE) {
        fb_rect(ctx, x, y, w, 1u, ub->out_col);
        fb_rect(ctx, x, (int16_t)(y + (int16_t)h - 1), w, 1u, ub->out_col);
        if (h > 2u) {
            fb_rect(ctx, x, (int16_t)(y + 1), 1u, (uint16_t)(h - 2u), ub->out_col);
            fb_rect(ctx, (int16_t)(x + (int16_t)w - 1), (int16_t)(y + 1), 1u, (uint16_t)(h - 2u), ub->out_col);
        }
        if (w <= 2u || h <= 2u) return;
        x = (int16_t)(x + 1); y = (int16_t)(y + 1);
        w = (uint16_t)(w - 2u); h = (uint16_t)(h - 2u);
    }
    uint8_t sunken = (ub->flags & COPROC_UIBOX_SUNKEN) != 0u;
    uint8_t tl = sunken ? ub->lo_col : ub->hi_col;
    uint8_t br = sunken ? ub->hi_col : ub->lo_col;
    uint16_t thick = (ub->flags & COPROC_UIBOX_DOUBLE) ? 2u : 1u;
    if (thick * 2u > w) thick = (uint16_t)(w >> 1);
    if (thick * 2u > h) thick = (uint16_t)(h >> 1);
    if (!(ub->flags & COPROC_UIBOX_NO_FILL)) {
        if (w > thick * 2u && h > thick * 2u) {
            fb_rect(ctx, (int16_t)(x + (int16_t)thick), (int16_t)(y + (int16_t)thick),
                    (uint16_t)(w - thick * 2u), (uint16_t)(h - thick * 2u), ub->fill_col);
        } else {
            fb_rect(ctx, x, y, w, h, ub->fill_col);
            return;
        }
    }
    for (uint16_t t = 0; t < thick; t++) {
        int16_t bx = (int16_t)(x + (int16_t)t), by = (int16_t)(y + (int16_t)t);
        uint16_t bw = (uint16_t)(w - t * 2u), bh = (uint16_t)(h - t * 2u);
        fb_rect(ctx, bx, by, bw, 1u, tl);
        fb_rect(ctx, bx, by, 1u, bh, tl);
        fb_rect(ctx, bx, (int16_t)(by + (int16_t)bh - 1), bw, 1u, br);
        fb_rect(ctx, (int16_t)(bx + (int16_t)bw - 1), by, 1u, bh, br);
    }
}

static void fb_stipple_rect(coproc_ctx_t *ctx, const coproc_fb_op_stipple_rect_t *sr) {
    if (!ctx->fb_pixels || sr->w == 0u || sr->h == 0u) return;
    int32_t x0 = sr->x < ctx->clip_x0 ? ctx->clip_x0 : sr->x;
    int32_t y0 = sr->y < ctx->clip_y0 ? ctx->clip_y0 : sr->y;
    int32_t x1 = (int32_t)sr->x + (int32_t)sr->w;
    int32_t y1 = (int32_t)sr->y + (int32_t)sr->h;
    if (x1 > ctx->clip_x1) x1 = ctx->clip_x1;
    if (y1 > ctx->clip_y1) y1 = ctx->clip_y1;
    if (x0 >= x1 || y0 >= y1) return;
    int trans = (sr->flags & COPROC_STIPPLE_TRANSPARENT) != 0u;
    int world = (sr->flags & COPROC_STIPPLE_WORLD_ALIGN) != 0u;
    for (int16_t py = (int16_t)y0; py < (int16_t)y1; py++) {
        uint8_t row_bits = sr->pat[(uint8_t)(world ? (py & 7) : ((py - sr->y) & 7))];
        for (int16_t px = (int16_t)x0; px < (int16_t)x1; px++) {
            uint8_t tx = (uint8_t)(world ? (px & 7) : ((px - sr->x) & 7));
            if ((row_bits >> (7u - tx)) & 1u) fb_put(ctx, px, py, sr->fg_col);
            else if (!trans) fb_put(ctx, px, py, sr->bg_col);
        }
    }
}

static void fb_text_grid(coproc_ctx_t *ctx, const uint8_t *tmem, uint16_t tsz,
                         const uint8_t *font, uint16_t fsz,
                         const coproc_fb_op_text_grid_t *tg) {
    if (!ctx->fb_pixels || !tmem || !font || !tg->cols || !tg->rows ||
        !tg->cell_w || !tg->cell_h || !tg->glyph_w || !tg->glyph_h || !tg->glyph_bytes) return;
    uint8_t opaque = (tg->flags & COPROC_TGRID_OPAQUE) != 0u;
    uint8_t colmaj = (tg->flags & COPROC_TGRID_COLMAJ) != 0u;
    uint8_t has_attr = (tg->flags & COPROC_TGRID_ATTR) != 0u;
    uint8_t step = has_attr ? 2u : 1u;
    for (uint8_t r = 0; r < tg->rows; r++) {
        int16_t cy = (int16_t)(tg->y + (int16_t)r * (int16_t)tg->cell_h);
        if (cy + (int16_t)tg->cell_h <= ctx->clip_y0 || cy >= ctx->clip_y1) continue;
        uint32_t row_off = (uint32_t)tg->text_off + (uint32_t)r * tg->cols * step;
        for (uint8_t c = 0; c < tg->cols; c++) {
            int16_t cx = (int16_t)(tg->x + (int16_t)c * (int16_t)tg->cell_w);
            if (cx + (int16_t)tg->cell_w <= ctx->clip_x0 || cx >= ctx->clip_x1) continue;
            uint32_t co = row_off + (uint32_t)c * step;
            if (co + step > tsz) return;
            uint8_t ch = tmem[co];
            uint8_t fg = tg->fg_col, bg = tg->bg_col;
            if (has_attr) {
                uint8_t at = tmem[co + 1u];
                fg = (uint8_t)(at & 0x0Fu);
                bg = (uint8_t)(at >> 4);
            }
            if (opaque) fb_rect(ctx, cx, cy, tg->cell_w, tg->cell_h, bg);
            if (ch < tg->first_char || ch == ' ') continue;
            uint32_t goff = (uint32_t)(ch - tg->first_char) * tg->glyph_bytes;
            if (goff + tg->glyph_bytes > fsz) continue;
            fb_draw_glyph_1bpp(ctx, cx, cy, font + goff, tg->glyph_w, tg->glyph_h,
                               tg->glyph_bytes, colmaj, 0u, fg, bg);
        }
    }
}

static void fb_line(coproc_ctx_t *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t c) {
#ifdef UN_COPROC_XTENSA_ASM
    uint32_t cw = (uint32_t)(ctx->clip_x1 - ctx->clip_x0);
    uint32_t ch = (uint32_t)(ctx->clip_y1 - ctx->clip_y0);
    if (ctx->fb_pixels && !fb_is_2bpp(ctx) && !fb_is_4bpp(ctx) &&
        ctx->blend_mode == COPROC_BLEND_REPLACE &&
        (uint32_t)((int32_t)x0 - ctx->clip_x0) < cw &&
        (uint32_t)((int32_t)x1 - ctx->clip_x0) < cw &&
        (uint32_t)((int32_t)y0 - ctx->clip_y0) < ch &&
        (uint32_t)((int32_t)y1 - ctx->clip_y0) < ch) {
        un_asm_fb_line_8bpp(ctx->fb_pixels, ctx->fb_dirty_rows, ctx->fb_w,
                            (uint32_t)(uint16_t)x0 | ((uint32_t)(uint16_t)y0 << 16),
                            (uint32_t)(uint16_t)x1 | ((uint32_t)(uint16_t)y1 << 16), c);
        return;
    }
#endif
    int16_t dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int16_t sx = (x0 < x1) ? 1 : -1;
    int16_t dy = (y1 > y0) ? (y0 - y1) : (y1 - y0);
    int16_t sy = (y0 < y1) ? 1 : -1;
    COPROC_ADD_CYC(ctx, COPROC_CYC_FB_LINE_BASE +
                   (uint32_t)((dx > -dy ? dx : -dy) + 1) * COPROC_CYC_FB_LINE_PER_PX);
    int16_t err = (int16_t)(dx + dy);
    for (;;) {
        fb_put(ctx, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int16_t e2 = (int16_t)(2 * err);
        if (e2 >= dy) { err = (int16_t)(err + dy); x0 = (int16_t)(x0 + sx); }
        if (e2 <= dx) { err = (int16_t)(err + dx); y0 = (int16_t)(y0 + sy); }
    }
}

/* Edge a-b (a above b) from row y down: the first pixel whose centre is on or right of it. */
#ifdef UN_COPROC_XTENSA_ASM
#define fb_edge_init un_asm_fb_edge_init
#else
static void fb_edge_init(fb_edge_t *e, const int16_t *a, const int16_t *b, int32_t y) {
    int32_t w = (int32_t)b[0] - a[0], d = (int32_t)b[1] - a[1];
    int32_t q = w / d, r = w - q * d, m = y - a[1];
    if (r < 0) { q--; r += d; }
    e->dx = q; e->dr = 2u * (uint32_t)r; e->d = 2u * (uint32_t)d;
    uint32_t t = (uint32_t)r * (2u * (uint32_t)m + 1u) + (uint32_t)((q & 1) ? d : 0) + (uint32_t)d - 1u;
    e->x = a[0] + q * m + (q >> 1) + (int32_t)(t / e->d);
    e->r = t % e->d;
}
#endif

/* Fill the pixels whose centres are inside, vertices being pixel corners. Triangles that
 * share an edge meet without gaps or overlap. depth < 0: no Z test. */
static void fb_tri(coproc_ctx_t *ctx, const int16_t *a, const int16_t *b,
                   const int16_t *k, uint8_t c, int depth) {
    const int16_t *t;
    if (b[1] < a[1]) { t = a; a = b; b = t; }
    if (k[1] < a[1]) { t = a; a = k; k = t; }
    if (k[1] < b[1]) { t = b; b = k; k = t; }
    int32_t area = (int32_t)((uint32_t)(b[0] - a[0]) * (uint32_t)(k[1] - a[1]) -
                             (uint32_t)(b[1] - a[1]) * (uint32_t)(k[0] - a[0]));
    int32_t y = a[1] > ctx->clip_y0 ? a[1] : ctx->clip_y0;
    int32_t ye = k[1] < ctx->clip_y1 ? k[1] : ctx->clip_y1;
    if (area == 0 || y >= ye) return;
    if (!ctx->fb_zbuf) depth = -1;
    COPROC_ADD_CYC(ctx, COPROC_CYC_FB_TRI_BASE +
                   ((uint32_t)(area < 0 ? -area : area) >> 1) *
                   (depth >= 0 ? COPROC_CYC_FB_TRI_Z_PER_PX : COPROC_CYC_FB_TRI_FLAT_PER_PX));
    fb_edge_t e[2];                 /* left, right */
    fb_edge_t *lng = &e[area < 0], *sht = &e[area > 0];
    fb_edge_init(lng, a, k, y);
    /* Rows above the middle vertex follow a-b, the rest b-k. */
    int32_t end = b[1] < ye ? b[1] : ye;
    if (y < end) {
        fb_edge_init(sht, a, b, y);
        fb_rows(ctx, e, y, end, c, depth);
        y = end;
    }
    if (y < ye) {
        fb_edge_init(sht, b, k, y);
        fb_rows(ctx, e, y, ye, c, depth);
    }
}

static void fb_tri_z(coproc_ctx_t *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                     int16_t x2, int16_t y2, uint8_t c, int depth) {
    int16_t v[6] = { x0, y0, x1, y1, x2, y2 };
    fb_tri(ctx, v, v + 2, v + 4, c, depth);
}

static void fb_tri_flat(coproc_ctx_t *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                        int16_t x2, int16_t y2, uint8_t c) {
    fb_tri_z(ctx, x0, y0, x1, y1, x2, y2, c, -1);
}

static void fb_circle(coproc_ctx_t *ctx, int16_t cx, int16_t cy, uint8_t r, uint8_t c, uint8_t flags) {
    int32_t r2 = (int32_t)r * r;
    if (flags & 1u) { /* Midpoint circle outline */
        COPROC_ADD_CYC(ctx, COPROC_CYC_FB_CIRCLE_BASE + (uint32_t)r * 6u * COPROC_CYC_FB_PUT_PX);
        int16_t x = r, y = 0, err = (int16_t)(1 - r);
        while (x >= y) {
            for (int16_t sy = -1; sy <= 1; sy += 2) {
                for (int16_t sx = -1; sx <= 1; sx += 2) {
                    fb_put(ctx, (int16_t)(cx + sx * x), (int16_t)(cy + sy * y), c);
                    fb_put(ctx, (int16_t)(cx + sx * y), (int16_t)(cy + sy * x), c);
                }
            }
            y++;
            if (err < 0) err = (int16_t)(err + 2 * y + 1);
            else { x--; err = (int16_t)(err + 2 * (y - x) + 1); }
        }
        return;
    }
    for (int16_t dy = 0; dy <= (int16_t)r; dy++) {
        int16_t hw = (int16_t)isqrt32((uint32_t)(r2 - (int32_t)dy * dy));
        uint16_t w = (uint16_t)(hw * 2 + 1);
        fb_rect(ctx, (int16_t)(cx - hw), (int16_t)(cy + dy), w, 1u, c);
        if (dy) fb_rect(ctx, (int16_t)(cx - hw), (int16_t)(cy - dy), w, 1u, c);
    }
}

static COPROC_NOINLINE void vec3_norm127(int32_t v[3]) {
    uint32_t mag = isqrt32((uint32_t)(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
    if (mag > 0u) {
        v[0] = (v[0] * 127) / (int32_t)mag;
        v[1] = (v[1] * 127) / (int32_t)mag;
        v[2] = (v[2] * 127) / (int32_t)mag;
    }
}

static void fb_sphere_z(coproc_ctx_t *ctx, const coproc_fb_op_sphere_z_t *sp) {
    if (!ctx->fb_pixels || sp->radius == 0u || fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) return;
    int16_t r = (sp->radius > 63u) ? 63 : (int16_t)sp->radius;
    COPROC_ADD_CYC(ctx, COPROC_CYC_FB_CIRCLE_BASE +
                   (uint32_t)r * (uint32_t)r * 3u * COPROC_CYC_FB_SPHERE_PER_PX);
    int zwrite = (sp->flags & COPROC_SPHERE_FLAG_ZWRITE) != 0u;
    int ztest = ((sp->flags & COPROC_SPHERE_FLAG_ZTEST) != 0u || zwrite) && (ctx->fb_zbuf != NULL);

    /* Optional soft ALPHA50 contact shadow ellipse underneath sphere */
    if (sp->flags & COPROC_SPHERE_FLAG_SHADOW) {
        int16_t sdx = (sp->sh_dx || sp->sh_dy) ? (int16_t)sp->sh_dx : (int16_t)((r + 2) / 3);
        int16_t sdy = (sp->sh_dx || sp->sh_dy) ? (int16_t)sp->sh_dy : (int16_t)((r + 1) / 2);
        int16_t scx = (int16_t)(sp->cx + sdx);
        int16_t scy = (int16_t)(sp->cy + sdy);
        int32_t rx = (int32_t)r;
        int32_t ry = (int32_t)((r * 3) / 4);
        if (ry < 1) ry = 1;
        int32_t rx2 = rx * rx, ry2 = ry * ry;
        int32_t lim = rx2 * ry2;
        for (int16_t dy = (int16_t)-ry; dy <= (int16_t)ry; dy++) {
            int16_t yy = (int16_t)(scy + dy);
            if (yy < ctx->clip_y0 || yy >= ctx->clip_y1) continue;
            int32_t dy_term = (int32_t)dy * dy * rx2;
            uint32_t row_off = (uint32_t)yy * ctx->fb_w;
            int sdrew = 0;
            for (int16_t dx = (int16_t)-rx; dx <= (int16_t)rx; dx++) {
                if ((int32_t)dx * dx * ry2 + dy_term > lim) continue;
                int16_t xx = (int16_t)(scx + dx);
                if (xx < ctx->clip_x0 || xx >= ctx->clip_x1) continue;
                uint32_t idx = row_off + (uint32_t)xx;
                if (ztest && sp->depth >= ctx->fb_zbuf[idx]) continue;
                ctx->fb_pixels[idx] = rgb332_blend50(ctx->fb_pixels[idx], 0x00u);
                sdrew = 1;
            }
            if (sdrew) fb_mark_dirty(ctx, yy);
        }
    }

    /* Normalize light vector L and Blinn-Phong half-vector H = norm(L + V) */
    int32_t lhv[6] = { sp->lx, sp->ly, sp->lz, 0, 0, 0 };
    if ((lhv[0] | lhv[1] | lhv[2]) == 0) { lhv[0] = -38; lhv[1] = -56; lhv[2] = 108; }
    else vec3_norm127(&lhv[0]);
    lhv[3] = lhv[0]; lhv[4] = lhv[1]; lhv[5] = lhv[2] + 127;
    vec3_norm127(&lhv[3]);

    /* Orientation axis A (and orthogonal B, C for 6-axis cue-ball spin dots) */
    int32_t av[3] = { sp->ax, sp->ay, sp->az };
    if ((av[0] | av[1] | av[2]) == 0) { av[0] = 0; av[1] = 0; av[2] = 127; }
    else vec3_norm127(av);
    int32_t bv[3] = { 0, 0, 0 }, cx_a = 0, cy_a = 0, cz_a = 0;
    if (sp->flags & COPROC_SPHERE_FLAG_CUE_DOTS) {
        if (av[0] < 90 && av[0] > -90) { bv[1] = av[2]; bv[2] = -av[1]; }
        else { bv[0] = -av[2]; bv[2] = av[0]; }
        vec3_norm127(bv);
        cx_a = (av[1] * bv[2] - av[2] * bv[1]) >> 7;
        cy_a = (av[2] * bv[0] - av[0] * bv[2]) >> 7;
        cz_a = (av[0] * bv[1] - av[1] * bv[0]) >> 7;
    }

    int32_t r2 = (int32_t)r * r + (int32_t)(r >> 1);
    int use_stripe = (sp->flags & COPROC_SPHERE_FLAG_STRIPE) != 0u;
    int use_spot   = (sp->flags & COPROC_SPHERE_FLAG_SPOT) != 0u;
    int use_dots   = (sp->flags & COPROC_SPHERE_FLAG_CUE_DOTS) != 0u;
    int use_spec   = (sp->flags & COPROC_SPHERE_FLAG_SPECULAR) != 0u;
    int use_dither = (sp->flags & COPROC_SPHERE_FLAG_DITHER) != 0u;
    int rep = (ctx->blend_mode == COPROC_BLEND_REPLACE);
    /* Exact reciprocal for (d * 127) / r across all r in 1..63, d in -r..r */
    int32_t inv_r = (int32_t)(((127u << 16) + (uint32_t)r - 1u) / (uint32_t)r);
#ifdef UN_COPROC_XTENSA_ASM
    uint32_t sh_fl = (use_spec ? 0x100u : 0u) | (use_dither ? 0x200u : 0u);
#endif

    for (int16_t dy = (int16_t)-r; dy <= r; dy++) {
        int16_t yy = (int16_t)(sp->cy + dy);
        if (yy < ctx->clip_y0 || yy >= ctx->clip_y1) continue;
        int32_t dy2 = (int32_t)dy * dy;
        int32_t ny = ((int32_t)dy * inv_r + (dy < 0 ? 65535 : 0)) >> 16;
        uint32_t row_off = (uint32_t)yy * ctx->fb_w;
        int drew = 0;
        for (int16_t dx = (int16_t)-r; dx <= r; dx++) {
            if ((int32_t)dx * dx + dy2 > r2) continue;
            int16_t xx = (int16_t)(sp->cx + dx);
            if (xx < ctx->clip_x0 || xx >= ctx->clip_x1) continue;
            uint32_t zi = row_off + (uint32_t)xx;
            if (ztest) {
                if (sp->depth >= ctx->fb_zbuf[zi]) continue;
                if (zwrite) ctx->fb_zbuf[zi] = sp->depth;
            }
            int32_t nx = ((int32_t)dx * inv_r + (dx < 0 ? 65535 : 0)) >> 16;
            int32_t rem = 16129 - nx * nx - ny * ny;
            int32_t nz = (rem > 0) ? (int32_t)isqrt32((uint32_t)rem) : 0;

            uint8_t col = sp->base_color;
            int32_t da = (nx * av[0] + ny * av[1] + nz * av[2]) >> 7;
            int32_t ada = (da < 0) ? -da : da;
            if (use_stripe) {
                if (ada > 70) col = sp->alt_color;
            } else if (use_spot) {
                if (ada >= 106) {
                    col = (ada >= 121 && r >= 5) ? 0x00u : sp->alt_color;
                }
            } else if (use_dots) {
                int32_t db = (nx * bv[0] + ny * bv[1] + nz * bv[2]) >> 7;
                int32_t dc = (nx * cx_a + ny * cy_a + nz * cz_a) >> 7;
                if (ada >= 120 || db >= 120 || db <= -120 || dc >= 120 || dc <= -120)
                    col = sp->alt_color;
            }

            uint8_t out_c;
#ifdef UN_COPROC_XTENSA_ASM
            out_c = un_asm_sphere_shade_px(nx, ny, nz, lhv,
                                           (uint32_t)col | sh_fl |
                                           (((uint32_t)xx & 3u) << 10) |
                                           (((uint32_t)yy & 3u) << 12));
#else
            /* Lambert diffuse + soft ambient + Blinn-Phong specular */
            int32_t ndotl = (nx * lhv[0] + ny * lhv[1] + nz * lhv[2]) >> 7;
            int32_t lit = 56 + ((ndotl > 0) ? ((ndotl * 200) >> 7) : 0);
            int32_t spec = 0;
            if (use_spec) {
                int32_t ndoth = (nx * lhv[3] + ny * lhv[4] + nz * lhv[5]) >> 7;
                if (ndoth > 105) {
                    int32_t s = ndoth - 105;
                    spec = (s * s * 3) >> 2;
                    if (spec > 255) spec = 255;
                }
            }

            /* Unpack RGB332 (give pure-black 8-ball subtle charcoal curvature on lit side) */
            int32_t rv, gv, bv2;
            if (col == 0x00u) {
                rv = ((26 * lit) >> 8) + spec;
                gv = ((26 * lit) >> 8) + spec;
                bv2 = ((34 * lit) >> 8) + spec;
            } else {
                rv = ((((int32_t)(col & 7u) * 36) * lit) >> 8) + spec;
                gv = ((((int32_t)((col >> 3) & 7u) * 36) * lit) >> 8) + spec;
                bv2 = ((((int32_t)((col >> 6) & 3u) * 85) * lit) >> 8) + spec;
            }
            if (use_dither) {
                int32_t d = (int32_t)coproc_bayer4(xx, yy) - 8;
                rv += d * 2;
                gv += d * 2;
                bv2 += d * 5;
            }
            if (rv < 0) rv = 0; else if (rv > 255) rv = 255;
            if (gv < 0) gv = 0; else if (gv > 255) gv = 255;
            if (bv2 < 0) bv2 = 0; else if (bv2 > 255) bv2 = 255;
            out_c = (uint8_t)(((bv2 >> 6) << 6) | ((gv >> 5) << 3) | (rv >> 5));
#endif
            if (rep) { ctx->fb_pixels[zi] = out_c; drew = 1; }
            else fb_put(ctx, xx, yy, out_c);
        }
        if (drew) fb_mark_dirty(ctx, yy);
    }
}

static void fb_flood_fill(coproc_ctx_t *ctx, int16_t sx, int16_t sy,
                          uint8_t fill_c, uint8_t border_c, uint8_t mode) {
    if (!ctx->fb_pixels || sx < 0 || sy < 0 || (uint16_t)sx >= ctx->fb_w || (uint16_t)sy >= ctx->fb_h) return;
    if (fb_is_2bpp(ctx)) { fill_c &= 3u; border_c &= 3u; }
    else if (fb_is_4bpp(ctx)) { fill_c &= 0x0Fu; border_c &= 0x0Fu; }
    uint8_t target = fb_get(ctx, sx, sy);
    if (mode == 0 && target == fill_c) return;
    if (mode == 1 && (target == border_c || target == fill_c)) return;
    /* Heap/platform stack instead of 512B on ESP8266 worker stack */
    int16_t *st = (int16_t *)cp_alloc(ctx, 256u * sizeof(int16_t));
    if (!st) return;
    int sp = 0;
    st[sp * 2] = sx; st[sp * 2 + 1] = sy; sp++;
    while (sp > 0) {
        sp--;
        int16_t x = st[sp * 2], y = st[sp * 2 + 1];
        int16_t lx = x, rx = x;
        while (lx > 0) {
            uint8_t pv = fb_get(ctx, (int16_t)(lx - 1), y);
            if ((mode == 0 && pv != target) || (mode == 1 && (pv == border_c || pv == fill_c))) break;
            lx--;
        }
        while ((uint16_t)(rx + 1) < ctx->fb_w) {
            uint8_t pv = fb_get(ctx, (int16_t)(rx + 1), y);
            if ((mode == 0 && pv != target) || (mode == 1 && (pv == border_c || pv == fill_c))) break;
            rx++;
        }
        int up_on = 0, dn_on = 0;
        for (int16_t i = lx; i <= rx; i++) {
            fb_put(ctx, i, y, fill_c);
            if (y > 0) {
                uint8_t u = fb_get(ctx, i, (int16_t)(y - 1));
                int m = (mode == 0) ? (u == target) : (u != border_c && u != fill_c);
                if (m && !up_on && sp < 128) { st[sp * 2] = i; st[sp * 2 + 1] = (int16_t)(y - 1); sp++; up_on = 1; }
                else if (!m) up_on = 0;
            }
            if ((uint16_t)(y + 1) < ctx->fb_h) {
                uint8_t d = fb_get(ctx, i, (int16_t)(y + 1));
                int m = (mode == 0) ? (d == target) : (d != border_c && d != fill_c);
                if (m && !dn_on && sp < 128) { st[sp * 2] = i; st[sp * 2 + 1] = (int16_t)(y + 1); sp++; dn_on = 1; }
                else if (!m) dn_on = 0;
            }
        }
    }
    cp_free(ctx, st);
}

#ifdef UN_COPROC_XTENSA_ASM
#define planar_px un_asm_planar_px
#else
static inline uint8_t planar_px(const uint8_t *row, uint8_t fmt, uint8_t bit) {
    if (fmt == COPROC_TILE_FMT_2BPP_PACKED) {
        uint8_t col_x = (uint8_t)(7u - bit);
        uint8_t sh = (uint8_t)(6u - (col_x & 3u) * 2u);
        return (uint8_t)((row[col_x >> 2] >> sh) & 3u);
    }
    uint8_t m = (uint8_t)(1u << bit);
    uint8_t idx = (uint8_t)(((row[0] & m) ? 1u : 0u) | ((row[1] & m) ? 2u : 0u));
    if (fmt == COPROC_TILE_FMT_4BPP_PLANAR) {
        idx |= (uint8_t)(((row[2] & m) ? 4u : 0u) | ((row[3] & m) ? 8u : 0u));
    }
    return idx;
}
#endif

static void fb_rotozoom(coproc_ctx_t *ctx, const uint8_t *sh, uint16_t ssz,
                        const coproc_fb_op_rotozoom_t *rz) {
    if (!ctx->fb_pixels || !sh || !rz->src_w || !rz->src_h || !rz->sheet_stride ||
        !rz->scale_x_q8 || !rz->scale_y_q8) return;
    int32_t cs = cos_q14(rz->angle);
    int32_t sn = sin_q14(rz->angle);
    /* Inverse step per destination pixel in Q16.16:
     * cos/sin are Q14, scale is Q8.8 -> (cos * 65536) / ((scale_q8 * 16384) >> 8) = (cos << 10) / scale_q8 */
    int32_t sx = (int32_t)rz->scale_x_q8;
    int32_t sy = (int32_t)rz->scale_y_q8;
    int32_t du_dx = (cs * 1024) / sx; /* Q16.16, overflow-free for all uint16 scales */
    int32_t dv_dx = (-sn * 1024) / sy;
    int32_t du_dy = (sn * 1024) / sx;
    int32_t dv_dy = (cs * 1024) / sy;
    if (rz->flags & COPROC_ROTO_FLAG_FLIP_X) { du_dx = -du_dx; du_dy = -du_dy; }
    if (rz->flags & COPROC_ROTO_FLAG_FLIP_Y) { dv_dx = -dv_dx; dv_dy = -dv_dy; }

    uint16_t out_w = rz->dst_w;
    uint16_t out_h = rz->dst_h;
    if (!out_w || !out_h) {
        int32_t abs_c = cs < 0 ? -cs : cs;
        int32_t abs_s = sn < 0 ? -sn : sn;
        uint32_t sw_s = ((uint32_t)rz->src_w * rz->scale_x_q8) >> 8;
        uint32_t sh_s = ((uint32_t)rz->src_h * rz->scale_y_q8) >> 8;
        if (!out_w) out_w = (uint16_t)(((sw_s * (uint32_t)abs_c + sh_s * (uint32_t)abs_s) >> 14) + 2u);
        if (!out_h) out_h = (uint16_t)(((sw_s * (uint32_t)abs_s + sh_s * (uint32_t)abs_c) >> 14) + 2u);
    }
    int16_t x0 = (int16_t)(rz->dst_cx - (int16_t)(out_w >> 1));
    int16_t y0 = (int16_t)(rz->dst_cy - (int16_t)(out_h >> 1));
    int32_t half_ow = (int32_t)(out_w >> 1);
    int32_t half_oh = (int32_t)(out_h >> 1);
    int32_t cx_u = (int32_t)rz->src_w << 15;
    int32_t cy_v = (int32_t)rz->src_h << 15;
    int32_t row_u = cx_u - half_ow * du_dx - half_oh * du_dy;
    int32_t row_v = cy_v - half_ow * dv_dx - half_oh * dv_dy;
    int wrap = (rz->flags & COPROC_ROTO_FLAG_WRAP) != 0u;
    int use_key = (rz->flags & COPROC_ROTO_FLAG_KEY_TRANS) != 0u;
    uint32_t wmask = ((rz->src_w & (rz->src_w - 1u)) == 0u) ? (uint32_t)(rz->src_w - 1u) : 0u;
    uint32_t hmask = ((rz->src_h & (rz->src_h - 1u)) == 0u) ? (uint32_t)(rz->src_h - 1u) : 0u;
    int32_t dx0 = (x0 < ctx->clip_x0) ? ((int32_t)ctx->clip_x0 - x0) : 0;
    int32_t dx1 = ((int32_t)x0 + (int32_t)out_w > ctx->clip_x1)
                ? ((int32_t)ctx->clip_x1 - x0) : (int32_t)out_w;
    int32_t dy0 = (y0 < ctx->clip_y0) ? ((int32_t)ctx->clip_y0 - y0) : 0;
    int32_t dy1 = ((int32_t)y0 + (int32_t)out_h > ctx->clip_y1)
                ? ((int32_t)ctx->clip_y1 - y0) : (int32_t)out_h;
    if (dx0 >= dx1 || dy0 >= dy1) return;
    row_u = (int32_t)((uint32_t)row_u + (uint32_t)dx0 * (uint32_t)du_dx + (uint32_t)dy0 * (uint32_t)du_dy);
    row_v = (int32_t)((uint32_t)row_v + (uint32_t)dx0 * (uint32_t)dv_dx + (uint32_t)dy0 * (uint32_t)dv_dy);
    uint16_t span_w = (uint16_t)(dx1 - dx0);
    int16_t px0 = (int16_t)(x0 + dx0), py0 = (int16_t)(y0 + dy0), py1 = (int16_t)(y0 + dy1);
#ifdef UN_COPROC_XTENSA_ASM
    if (!fb_is_2bpp(ctx) && !fb_is_4bpp(ctx) && ctx->blend_mode == COPROC_BLEND_REPLACE &&
        (!wrap || (wmask && hmask)) && rz->src_w <= 32767u && rz->src_h <= 32767u &&
        (uint32_t)rz->src_offset + (uint32_t)(rz->src_h - 1u) * rz->sheet_stride + rz->src_w <= ssz) {
        int32_t uvs[4] = { row_u, du_dx, row_v, dv_dx };
        uint32_t cnt_str = (uint32_t)span_w | ((uint32_t)rz->sheet_stride << 16);
        uint32_t wh_fl = wrap ? (wmask | 0x8000u | (hmask << 16))
                              : ((uint32_t)rz->src_w | ((uint32_t)rz->src_h << 16));
        int32_t key = use_key ? (int32_t)rz->key_color : -1;
        uint8_t *dst = ctx->fb_pixels + (uint32_t)py0 * ctx->fb_w + (uint32_t)px0;
        const uint8_t *sh_base = sh + rz->src_offset;
        for (int16_t py = py0; py < py1; py++, dst += ctx->fb_w) {
            if (un_asm_rotozoom_span(dst, sh_base, uvs, cnt_str, wh_fl, key))
                fb_mark_dirty(ctx, py);
            uvs[0] += du_dy;
            uvs[2] += dv_dy;
        }
        return;
    }
#endif

    for (int16_t py = py0; py < py1; py++) {
        int32_t u = row_u, v = row_v;
        row_u += du_dy;
        row_v += dv_dy;
        for (uint16_t dx = 0; dx < span_w; dx++) {
            int32_t iu = u >> 16, iv = v >> 16;
            u += du_dx; v += dv_dx;
            if (wrap) {
                if (wmask) iu = (int32_t)((uint32_t)iu & wmask);
                else { iu %= (int32_t)rz->src_w; if (iu < 0) iu += rz->src_w; }
                if (hmask) iv = (int32_t)((uint32_t)iv & hmask);
                else { iv %= (int32_t)rz->src_h; if (iv < 0) iv += rz->src_h; }
            } else if (iu < 0 || iv < 0 || iu >= (int32_t)rz->src_w || iv >= (int32_t)rz->src_h) {
                continue;
            }
            uint32_t off = (uint32_t)rz->src_offset + (uint32_t)iv * rz->sheet_stride + (uint32_t)iu;
            if (off >= ssz) continue;
            uint8_t c = sh[off];
            if (use_key && c == rz->key_color) continue;
            fb_put(ctx, (int16_t)(px0 + (int16_t)dx), py, c);
        }
    }
}

static int fb_get_scanline_ctl(coproc_ctx_t *ctx, uint16_t y,
                               coproc_scanline_entry_t *out) {
    if (ctx->scanline_slot >= COPROC_MAX_ARENA_SLOTS || y >= ctx->scanline_count) return 0;
    uint16_t ssz = 0u;
    const uint8_t *base = slot_ptr(ctx, ctx->scanline_slot, &ssz);
    if (!base) return 0;
    uint32_t off = (uint32_t)ctx->scanline_off + (uint32_t)y * sizeof(coproc_scanline_entry_t);
    if (off + sizeof(coproc_scanline_entry_t) > ssz) return 0;
    memcpy(out, base + off, sizeof(coproc_scanline_entry_t));
    return 1;
}

static void fb_planar_tile_blit(coproc_ctx_t *ctx, const uint8_t *mem, uint16_t msz,
                                const coproc_cmd_fb_tile_blit_t *c) {
    if (!ctx->fb_pixels || !ctx->fb_w || !ctx->fb_h) return;
    if (c->map_w_tiles == 0u || c->map_h_tiles == 0u) return;
    uint16_t y0 = c->y_start;
    if (y0 >= ctx->fb_h) return;
    uint16_t y_end = c->line_count ? (uint16_t)(y0 + c->line_count) : ctx->fb_h;
    if (y_end > ctx->fb_h) y_end = ctx->fb_h;

    uint16_t x0 = (c->x_start < ctx->fb_w) ? c->x_start : 0u;
    uint16_t x_end = c->x_count ? (uint16_t)(x0 + c->x_count) : ctx->fb_w;
    if (x_end > ctx->fb_w) x_end = ctx->fb_w;
    uint16_t attr_off = c->attr_off;

    uint8_t row_bytes = (c->fmt == COPROC_TILE_FMT_4BPP_PLANAR) ? 4u
                      : (c->fmt == COPROC_TILE_FMT_1BPP)        ? 1u : 2u;
    uint16_t tile_bytes = (uint16_t)(8u * row_bytes);
    uint16_t map_w_px = (uint16_t)((uint16_t)c->map_w_tiles * 8u);
    uint16_t map_h_px = (uint16_t)((uint16_t)c->map_h_tiles * 8u);
    uint8_t is_signed = (c->flags & COPROC_TILE_FLAG_SIGNED_IDX) != 0u;
    uint8_t is_8x16 = (c->flags & COPROC_TILE_FLAG_SPRITE_8X16) != 0u;
    uint8_t spr_off = (c->flags & COPROC_TILE_FLAG_GB_SPR_OFF) != 0u;
    uint8_t pal_b4 = (c->flags & COPROC_TILE_FLAG_SPR_PAL_B4) != 0u;
    uint8_t spr_x2 = (c->flags & COPROC_TILE_FLAG_SPR_X2) != 0u;
    uint8_t spr_y2 = (c->flags & COPROC_TILE_FLAG_SPR_Y2) != 0u;
    uint8_t use_custom_spr = (c->spr_w != 0u || c->spr_h != 0u);
    uint8_t sw = c->spr_w ? c->spr_w : 8u;
    if (sw > 64u) sw = 64u;
    uint8_t spr_h = c->spr_h ? c->spr_h : (is_8x16 ? 16u : 8u);
    if (spr_h > 64u) spr_h = 64u;
    uint16_t draw_w = spr_x2 ? (uint16_t)(sw * 2u) : sw;
    uint16_t draw_h = spr_y2 ? (uint16_t)(spr_h * 2u) : spr_h;
    uint8_t spr_rb = !use_custom_spr ? row_bytes
                   : (c->fmt == COPROC_TILE_FMT_1BPP)        ? (uint8_t)((sw + 7u) / 8u)
                   : (c->fmt == COPROC_TILE_FMT_2BPP_PACKED) ? (uint8_t)((sw + 3u) / 4u)
                   : (c->fmt == COPROC_TILE_FMT_4BPP_PLANAR) ? (uint8_t)(((sw + 7u) / 8u) * 4u)
                   : (uint8_t)(((sw + 7u) / 8u) * 2u);
    uint32_t spr_bytes = use_custom_spr ? (uint32_t)spr_rb * spr_h : (uint32_t)tile_bytes;
    uint8_t spr_n = (c->spr_count > 64u) ? 64u : c->spr_count;
    uint8_t map_w_pow2 = (uint8_t)((map_w_px & (map_w_px - 1u)) == 0u);
    uint8_t map_h_pow2 = (uint8_t)((map_h_px & (map_h_px - 1u)) == 0u);

    int packed = fb_is_2bpp(ctx) || fb_is_4bpp(ctx);
    for (uint16_t y = y0; y < y_end; y++) {
        uint8_t *dst = packed ? NULL : (ctx->fb_pixels + (uint32_t)y * ctx->fb_w);
        coproc_scanline_entry_t sc;
        int has_sc = fb_get_scanline_ctl(ctx, y, &sc);
        if (has_sc && (sc.flags & COPROC_SCANLINE_BLANK)) {
            if (packed) {
                for (uint16_t cx = x0; cx < x_end; cx++) fb_put(ctx, (int16_t)cx, (int16_t)y, c->bg_pal[0]);
            } else {
                memset(dst + x0, c->bg_pal[0], (size_t)(x_end - x0));
                fb_mark_dirty(ctx, (int16_t)y);
            }
            continue;
        }
        uint8_t bg_nz[32];
        memset(bg_nz, 0, sizeof(bg_nz));
        if (c->flags & COPROC_TILE_FLAG_CLEAR_FIRST) {
            if (packed) {
                for (uint16_t cx = x0; cx < x_end; cx++) fb_put(ctx, (int16_t)cx, (int16_t)y, c->bg_pal[0]);
            } else {
                memset(dst + x0, c->bg_pal[0], (size_t)(x_end - x0));
            }
        }

        uint16_t eff_sx = (has_sc && (sc.flags & COPROC_SCANLINE_OVERRIDE_X))
                        ? (uint16_t)sc.scroll_x : c->scroll_x;
        uint16_t eff_sy = (has_sc && (sc.flags & COPROC_SCANLINE_OVERRIDE_Y))
                        ? (uint16_t)sc.scroll_y : c->scroll_y;
        uint8_t pshift = (has_sc && (sc.flags & COPROC_SCANLINE_PAL_SHIFT))
                       ? sc.pal_shift : 0u;

        uint32_t sy_raw = (uint32_t)y + eff_sy;
        uint16_t sy = map_h_pow2 ? (uint16_t)(sy_raw & (map_h_px - 1u)) : (uint16_t)(sy_raw % map_h_px);
        uint16_t ty = (uint16_t)(sy >> 3);
        uint8_t py = (uint8_t)(sy & 7u);
        uint32_t map_row_off = (uint32_t)c->map_off + (uint32_t)ty * c->map_w_tiles;
        uint32_t attr_row_off = (uint32_t)attr_off + (uint32_t)ty * c->map_w_tiles;

        for (uint16_t x = x0; x < x_end; x++) {
            uint32_t sx_raw = (uint32_t)x + eff_sx;
            uint16_t sx = map_w_pow2 ? (uint16_t)(sx_raw & (map_w_px - 1u)) : (uint16_t)(sx_raw % map_w_px);
            uint16_t tx = (uint16_t)(sx >> 3);
            uint32_t maddr = map_row_off + tx;
            if (maddr >= msz) continue;
            uint8_t tidx = mem[maddr];
            int32_t tnum = is_signed ? (int32_t)(int8_t)tidx : (int32_t)tidx;
            int32_t toff = (int32_t)c->tile_off + tnum * (int32_t)tile_bytes + (int32_t)py * row_bytes;
            if (toff < 0 || (uint32_t)toff + row_bytes > msz) continue;
            uint8_t bit = (uint8_t)(7u - (sx & 7u));
            uint8_t cidx;
            uint8_t out_col;
            if (c->fmt == COPROC_TILE_FMT_1BPP) {
                cidx = (uint8_t)((mem[toff] >> bit) & 1u);
                if (attr_off != 0xFFFFu && attr_row_off + tx < msz) {
                    uint8_t at = mem[attr_row_off + tx];
                    out_col = cidx ? c->bg_pal[((at & 0x0Fu) + pshift) & 0x0Fu]
                                   : c->bg_pal[(((at >> 4) & 0x0Fu) + pshift) & 0x0Fu];
                } else {
                    out_col = c->bg_pal[(cidx + pshift) & 0x0Fu];
                }
            } else {
                cidx = planar_px(mem + toff, c->fmt, bit);
                out_col = c->bg_pal[(cidx + pshift) & 0x0Fu];
            }
            if (packed) fb_put(ctx, (int16_t)x, (int16_t)y, out_col);
            else dst[x] = out_col;
            if (cidx && x < 256u) bg_nz[x >> 3] |= (uint8_t)(1u << (x & 7u));
        }
        if (!packed) fb_mark_dirty(ctx, (int16_t)y);

        /* Draw sprites overlapping scanline y (lower OAM index wins) */
        for (int s = (int)spr_n - 1; s >= 0; s--) {
            uint32_t oa = (uint32_t)c->oam_off + (uint32_t)s * 4u;
            if (oa + 4u > msz) continue;
            int16_t sp_y = (int16_t)mem[oa] - (spr_off ? 16 : 0);
            int16_t sp_x = (int16_t)mem[oa + 1u] - (spr_off ? 8 : 0);
            uint8_t tile = mem[oa + 2u];
            uint8_t attr = mem[oa + 3u];
            if ((int16_t)y < sp_y || (int16_t)y >= sp_y + (int16_t)draw_h) continue;
            uint8_t dy = (uint8_t)((uint16_t)((int16_t)y - sp_y) >> (spr_y2 ? 1u : 0u));
            if (attr & COPROC_TILE_ATTR_YFLIP) dy = (uint8_t)((spr_h - 1u) - dy);
            if (!use_custom_spr && is_8x16) {
                tile = (uint8_t)((tile & 0xFEu) | (dy >= 8u ? 1u : 0u));
                dy &= 7u;
            }
            uint32_t toff = (uint32_t)c->tile_off + (uint32_t)tile * spr_bytes + (uint32_t)dy * spr_rb;
            if (toff + spr_rb > msz) continue;
            uint8_t xflip = (attr & COPROC_TILE_ATTR_XFLIP) != 0u;
            uint8_t bg_pri = (attr & COPROC_TILE_ATTR_BG_PRI) != 0u;
            uint8_t pal_off = (pal_b4 && (attr & COPROC_TILE_ATTR_PAL_SEL))
                            ? (uint8_t)((c->fmt == COPROC_TILE_FMT_4BPP_PLANAR) ? 8u : 4u)
                            : 0u;
            for (uint16_t dx = 0; dx < draw_w; dx++) {
                int16_t px = (int16_t)(sp_x + (int16_t)dx);
                if (px < (int16_t)x0 || (uint16_t)px >= x_end) continue;
                uint8_t sx = spr_x2 ? (uint8_t)(dx >> 1) : (uint8_t)dx;
                if (xflip) sx = (uint8_t)((sw - 1u) - sx);
                uint8_t cidx;
                if (!use_custom_spr) {
                    uint8_t bit = (uint8_t)(7u - sx);
                    cidx = (c->fmt == COPROC_TILE_FMT_1BPP)
                         ? (uint8_t)((mem[toff] >> bit) & 1u)
                         : planar_px(mem + toff, c->fmt, bit);
                } else if (c->fmt == COPROC_TILE_FMT_1BPP) {
                    cidx = (uint8_t)((mem[toff + (sx >> 3)] >> (7u - (sx & 7u))) & 1u);
                } else if (c->fmt == COPROC_TILE_FMT_2BPP_PACKED) {
                    cidx = (uint8_t)((mem[toff + (sx >> 2)] >> (6u - (sx & 3u) * 2u)) & 3u);
                } else {
                    uint8_t pstride = (c->fmt == COPROC_TILE_FMT_4BPP_PLANAR) ? 4u : 2u;
                    cidx = planar_px(mem + toff + (sx >> 3) * pstride, c->fmt, (uint8_t)(7u - (sx & 7u)));
                }
                if (cidx == 0u) continue;
                if (bg_pri && px < 256 && (bg_nz[px >> 3] & (uint8_t)(1u << (px & 7u)))) continue;
                uint8_t scol = c->spr_pal[(cidx + pal_off) & 0x0Fu];
                if (packed) fb_put(ctx, px, (int16_t)y, scol);
                else dst[px] = scol;
            }
        }
    }
}

/* Generic raw 1/2/4bpp bitmap blitter (linear, 8x8 cell, Apple II HGR, ZX Spectrum) */
static void fb_blit_bitmap(coproc_ctx_t *ctx, const uint8_t *mem, uint16_t msz,
                           const coproc_cmd_fb_blit_bitmap_t *c) {
    if (!ctx->fb_pixels || !ctx->fb_w || !ctx->fb_h || !c->width || !c->height) return;
    uint8_t bpp = (c->fmt == COPROC_BM_4BPP) ? 4u : (c->fmt == COPROC_BM_2BPP) ? 2u : 1u;
    uint8_t px_per_byte = (c->flags & COPROC_BM_FLAG_7PX_BYTE || c->layout == COPROC_BM_LAYOUT_APPLE_HGR)
                        ? 7u : (uint8_t)(8u / bpp);
    uint16_t auto_stride = (uint16_t)((c->width + px_per_byte - 1u) / px_per_byte);
    uint16_t stride = c->src_stride ? c->src_stride : auto_stride;
    uint16_t cols_cells = (uint16_t)((c->width + 7u) / 8u);
    uint8_t lsb = (c->flags & COPROC_BM_FLAG_LSB_FIRST) || (c->layout == COPROC_BM_LAYOUT_APPLE_HGR);
    uint8_t has_attr = (c->flags & (COPROC_BM_FLAG_HAS_ATTR | COPROC_BM_FLAG_SPEC_ATTR)) != 0u;
    uint8_t spec_attr = (c->flags & COPROC_BM_FLAG_SPEC_ATTR) != 0u;
    uint8_t artifact = (c->flags & COPROC_BM_FLAG_ARTIFACT) != 0u;
    uint8_t pmask = (uint8_t)((1u << bpp) - 1u);

    int packed = fb_is_2bpp(ctx) || fb_is_4bpp(ctx);
    if (c->layout == COPROC_BM_LAYOUT_BITPLANE) {
        uint16_t row_bytes = c->src_stride ? c->src_stride : (uint16_t)((c->width + 7u) / 8u);
        uint32_t plane_bytes = c->color_off ? (uint32_t)c->color_off : (uint32_t)row_bytes * c->height;
        for (uint16_t y = 0; y < c->height; y++) {
            int16_t py = (int16_t)(c->dst_y + (int16_t)y);
            if (py < 0 || (uint16_t)py >= ctx->fb_h) continue;
            uint8_t *dst = packed ? NULL : (ctx->fb_pixels + (uint32_t)py * ctx->fb_w);
            if (c->flags & COPROC_BM_FLAG_CLEAR_FIRST) {
                int16_t cx0 = c->dst_x < 0 ? 0 : c->dst_x;
                int16_t cx1 = (int16_t)(c->dst_x + (int16_t)c->width);
                if (cx1 > (int16_t)ctx->fb_w) cx1 = (int16_t)ctx->fb_w;
                if (cx1 > cx0) {
                    if (packed) {
                        for (int16_t cx = cx0; cx < cx1; cx++) fb_put(ctx, cx, py, c->pal[0]);
                    } else {
                        memset(dst + cx0, c->pal[0], (size_t)(cx1 - cx0));
                    }
                }
            }
            uint32_t y_off = (uint32_t)c->src_off + (uint32_t)y * row_bytes;
            for (uint16_t x = 0; x < c->width; x++) {
                int16_t px = (int16_t)(c->dst_x + (int16_t)x);
                if (px < 0 || (uint16_t)px >= ctx->fb_w) continue;
                uint32_t bi = (uint32_t)(x >> 3);
                uint8_t bit = lsb ? (uint8_t)(x & 7u) : (uint8_t)(7u - (x & 7u));
                uint8_t v = 0u;
                for (uint8_t p = 0; p < bpp; p++) {
                    uint32_t addr = y_off + (uint32_t)p * plane_bytes + bi;
                    if (addr < msz && ((mem[addr] >> bit) & 1u)) v |= (uint8_t)(1u << p);
                }
                uint8_t out_col = c->pal[v & 0x0Fu];
                if (packed) fb_put(ctx, px, py, out_col);
                else dst[px] = out_col;
            }
        }
        return;
    }

    for (uint16_t y = 0; y < c->height; y++) {
        int16_t py = (int16_t)(c->dst_y + (int16_t)y);
        if (py < 0 || (uint16_t)py >= ctx->fb_h) continue;
        uint8_t *dst = packed ? NULL : (ctx->fb_pixels + (uint32_t)py * ctx->fb_w);
        if (c->flags & COPROC_BM_FLAG_CLEAR_FIRST) {
            int16_t cx0 = c->dst_x < 0 ? 0 : c->dst_x;
            int16_t cx1 = (int16_t)(c->dst_x + (int16_t)c->width);
            if (cx1 > (int16_t)ctx->fb_w) cx1 = (int16_t)ctx->fb_w;
            if (cx1 > cx0) {
                if (packed) {
                    for (int16_t cx = cx0; cx < cx1; cx++) fb_put(ctx, cx, py, c->pal[0]);
                } else {
                    memset(dst + cx0, c->pal[0], (size_t)(cx1 - cx0));
                }
            }
        }

        uint32_t row_off;
        if (c->layout == COPROC_BM_LAYOUT_APPLE_HGR) {
            uint32_t y_grp = ((uint32_t)(y & 7u) << 10) |
                             ((uint32_t)((y >> 3) & 7u) << 7) |
                             ((uint32_t)((y >> 6) & 3u) * 40u);
            row_off = (uint32_t)c->src_off + y_grp;
        } else if (c->layout == COPROC_BM_LAYOUT_SPEC_192) {
            uint32_t y_grp = ((uint32_t)(y & 0xC0u) << 5) |
                             ((uint32_t)(y & 0x07u) << 8) |
                             ((uint32_t)(y & 0x38u) << 2);
            row_off = (uint32_t)c->src_off + y_grp;
        } else if (c->layout == COPROC_BM_LAYOUT_CELL8) {
            row_off = (uint32_t)c->src_off + (uint32_t)(y >> 3) * (uint32_t)stride * 8u + (y & 7u);
        } else {
            row_off = (uint32_t)c->src_off + (uint32_t)y * stride;
        }

        for (uint16_t x = 0; x < c->width; x++) {
            int16_t px = (int16_t)(c->dst_x + (int16_t)x);
            if (px < 0 || (uint16_t)px >= ctx->fb_w) continue;
            uint32_t bi = (px_per_byte == 7u) ? (uint32_t)(x / 7u) : (uint32_t)(x / px_per_byte);
            uint32_t baddr = (c->layout == COPROC_BM_LAYOUT_CELL8)
                           ? row_off + bi * 8u : row_off + bi;
            if (baddr >= msz) continue;
            uint8_t byte = mem[baddr];
            uint8_t sub = (px_per_byte == 7u) ? (uint8_t)(x % 7u) : (uint8_t)(x % px_per_byte);
            uint8_t v;
            if ((c->flags & COPROC_BM_FLAG_INTERLEAVE) && bpp == 2u) {
                uint8_t s = (uint8_t)(3u - sub);
                v = (uint8_t)((((byte >> (s + 4u)) & 1u) << 1) | ((byte >> s) & 1u));
            } else if ((c->flags & COPROC_BM_FLAG_INTERLEAVE) && bpp == 4u) {
                uint8_t s = (uint8_t)(1u - sub);
                v = (uint8_t)((((byte >> (s + 6u)) & 1u) << 3) |
                              (((byte >> (s + 4u)) & 1u) << 2) |
                              (((byte >> (s + 2u)) & 1u) << 1) |
                              ((byte >> s) & 1u));
            } else {
                uint8_t shift = lsb ? (uint8_t)(sub * bpp) : (uint8_t)(8u - bpp - sub * bpp);
                v = (uint8_t)((byte >> shift) & pmask);
            }

            uint8_t out_col;
            if (artifact && px_per_byte == 7u) {
                uint8_t pgroup = (byte & 0x80u) ? 4u : 0u;
                uint8_t odd = (uint8_t)(x & 1u);
                out_col = !v ? c->pal[0] : c->pal[pgroup + (odd ? 2u : 1u)];
            } else if (has_attr && bpp == 1u) {
                uint32_t aaddr = (uint32_t)c->attr_off + (uint32_t)(y >> 3) * cols_cells + (x >> 3);
                if (aaddr >= msz) {
                    out_col = c->pal[v];
                } else {
                    uint8_t at = mem[aaddr];
                    if (spec_attr) {
                        uint8_t br = (at & 0x40u) ? 8u : 0u;
                        uint8_t ci = v ? (uint8_t)((at & 7u) | br) : (uint8_t)(((at >> 3) & 7u) | br);
                        out_col = c->pal[ci & 0x0Fu];
                    } else {
                        out_col = v ? c->pal[at & 0x0Fu] : c->pal[(at >> 4) & 0x0Fu];
                    }
                }
            } else if (bpp == 2u && (c->flags & COPROC_BM_FLAG_ATTR2)) {
                if (v == 0u) {
                    out_col = c->pal[0];
                } else {
                    uint32_t cell_idx = (uint32_t)(y >> 3) * auto_stride + bi;
                    if (v == 3u) {
                        uint32_t caddr = (uint32_t)c->color_off + cell_idx;
                        out_col = (caddr < msz) ? c->pal[mem[caddr] & 0x0Fu] : c->pal[3];
                    } else {
                        uint32_t aaddr = (uint32_t)c->attr_off + cell_idx;
                        if (aaddr < msz) {
                            uint8_t at = mem[aaddr];
                            out_col = c->pal[(v == 1u) ? ((at >> 4) & 0x0Fu) : (at & 0x0Fu)];
                        } else {
                            out_col = c->pal[v];
                        }
                    }
                }
            } else {
                out_col = c->pal[v & 0x0Fu];
            }
            if (packed) fb_put(ctx, px, py, out_col);
            else dst[px] = out_col;
        }
    }
}

/* Native TMS9918A VDP full-frame renderer (Graphics I/II, Multicolor, Text +
 * 32 hardware 8x8/16x16/2x sprites + 4-per-line + collision + 5th-sprite status).
 * Renders into packed 4bpp (or 8bpp) framebuffer with automatic horizontal scaling
 * 256 -> ctx->fb_w and exact per-row change detection for minimal DIRTY_RLE traffic. */
static void fb_tms9918_render(coproc_ctx_t *ctx, uint8_t *slot_mem, uint16_t ssz,
                              const coproc_fb_op_tms9918_t *t) {
    if (!ctx->fb_pixels || !slot_mem || !ctx->fb_w || !ctx->fb_h) return;
    if ((uint32_t)t->vram_off + 16384u > ssz) return;
    const uint8_t *vram = slot_mem + t->vram_off;
    const uint8_t *r = t->regs;

    uint8_t blank = (uint8_t)((r[1] & 0x40u) == 0u);
    uint8_t m1 = (uint8_t)((r[1] & 0x10u) != 0u); /* Text 40x24 */
    uint8_t m2 = (uint8_t)((r[1] & 0x08u) != 0u); /* Multicolor 64x48 */
    uint8_t m3 = (uint8_t)((r[0] & 0x02u) != 0u); /* Graphics II */
    uint8_t sp_size = (uint8_t)((r[1] & 0x02u) != 0u); /* 16x16 */
    uint8_t sp_mag  = (uint8_t)((r[1] & 0x01u) != 0u); /* 2x */
    uint8_t bg_col  = (uint8_t)(r[7] & 0x0Fu);
    uint8_t txt_fg  = (uint8_t)((r[7] >> 4) & 0x0Fu);
    if (txt_fg == 0u) txt_fg = bg_col;

    uint16_t name_base = (uint16_t)((uint16_t)(r[2] & 0x0Fu) << 10);
    uint16_t col_base  = m3 ? (uint16_t)((uint16_t)(r[3] & 0x80u) << 6)
                            : (uint16_t)((uint16_t)r[3] << 6);
    uint16_t col_mask  = (uint16_t)(((uint16_t)(r[3] & 0x7Fu) << 3) | 7u);
    uint16_t pat_base  = m3 ? (uint16_t)((uint16_t)(r[4] & 0x04u) << 11)
                            : (uint16_t)((uint16_t)(r[4] & 0x07u) << 11);
    uint16_t pat_mask  = (uint16_t)(((uint16_t)(r[4] & 0x03u) << 8) | 0xFFu);
    uint16_t sat_base  = (uint16_t)((uint16_t)(r[5] & 0x7Fu) << 7);
    uint16_t spt_base  = (uint16_t)((uint16_t)(r[6] & 0x07u) << 11);

    uint16_t fb_w = ctx->fb_w;
    uint16_t fb_h = (ctx->fb_h < 192u) ? ctx->fb_h : 192u;
    int packed4 = fb_is_4bpp(ctx);
    int packed2 = fb_is_2bpp(ctx);
    uint16_t rstride = (packed4 || packed2) ? ctx->fb_row_stride : fb_w;

    uint8_t x_lut[256];
    uint16_t out_w = (fb_w <= 256u) ? fb_w : 256u;
    for (uint16_t x = 0; x < out_w; x++) {
        x_lut[x] = (uint8_t)(((uint32_t)x * 256u) / out_w);
    }

    uint8_t line256[256];
    uint8_t spr_mask[256];
    uint8_t out_row[256];
    uint8_t spr_status = 0u;
    uint8_t dmin = 192u, dmax = 0u, dirty_cnt = 0u;
    uint8_t force_dirty = (uint8_t)(t->flags & 1u);
    int spr_h = (sp_size ? 16 : 8) << sp_mag;
    int spr_w = spr_h;

    for (uint16_t y = 0; y < fb_h; y++) {
        if (blank) {
            memset(line256, bg_col, 256);
        } else if (m1) {
            memset(line256, bg_col, 8);
            memset(line256 + 248, bg_col, 8);
            uint16_t row_off = (uint16_t)((y >> 3) * 40u);
            uint8_t py = (uint8_t)(y & 7u);
            for (uint16_t col = 0; col < 40u; col++) {
                uint8_t ch = vram[(name_base + row_off + col) & 0x3FFFu];
                uint8_t bits = vram[(pat_base + (uint16_t)ch * 8u + py) & 0x3FFFu];
                uint8_t *dp = line256 + 8u + col * 6u;
#ifdef UN_COPROC_XTENSA_ASM
                un_asm_expand_1bpp(dp, bits, txt_fg, bg_col, 6u);
#else
                for (uint8_t b = 0; b < 6u; b++) {
                    dp[b] = (bits & (uint8_t)(0x80u >> b)) ? txt_fg : bg_col;
                }
#endif
            }
        } else if (m2) {
            uint16_t row = (uint16_t)(y >> 3);
            uint16_t row_off = (uint16_t)(row * 32u);
            uint8_t sub = (uint8_t)(((row & 3u) * 2u) + ((y >> 2) & 1u));
            for (uint16_t col = 0; col < 32u; col++) {
                uint8_t ch = vram[(name_base + row_off + col) & 0x3FFFu];
                uint8_t pb = vram[(pat_base + (uint16_t)ch * 8u + sub) & 0x3FFFu];
                uint8_t c_hi = (uint8_t)(pb >> 4);
                uint8_t c_lo = (uint8_t)(pb & 0x0Fu);
                if (c_hi == 0u) c_hi = bg_col;
                if (c_lo == 0u) c_lo = bg_col;
                uint8_t *dp = line256 + col * 8u;
                dp[0] = dp[1] = dp[2] = dp[3] = c_hi;
                dp[4] = dp[5] = dp[6] = dp[7] = c_lo;
            }
        } else {
            uint16_t row = (uint16_t)(y >> 3);
            uint16_t row_off = (uint16_t)(row * 32u);
            uint8_t py = (uint8_t)(y & 7u);
            uint16_t bank = (uint16_t)((y & 0xC0u) << 2);
            for (uint16_t col = 0; col < 32u; col++) {
                uint8_t ch = vram[(name_base + row_off + col) & 0x3FFFu];
                uint8_t bits, cb;
                if (m3) {
                    uint16_t idx = (uint16_t)(bank | ch);
                    bits = vram[(pat_base + ((idx & pat_mask) << 3) + py) & 0x3FFFu];
                    cb   = vram[(col_base + ((idx & col_mask) << 3) + py) & 0x3FFFu];
                } else {
                    bits = vram[(pat_base + (uint16_t)ch * 8u + py) & 0x3FFFu];
                    cb   = vram[(col_base + (ch >> 3)) & 0x3FFFu];
                }
                uint8_t fg = (uint8_t)(cb >> 4);
                uint8_t bg = (uint8_t)(cb & 0x0Fu);
                if (fg == 0u) fg = bg_col;
                if (bg == 0u) bg = bg_col;
                uint8_t *dp = line256 + col * 8u;
#ifdef UN_COPROC_XTENSA_ASM
                un_asm_expand_1bpp(dp, bits, fg, bg, 8u);
#else
                dp[0] = (bits & 0x80u) ? fg : bg;
                dp[1] = (bits & 0x40u) ? fg : bg;
                dp[2] = (bits & 0x20u) ? fg : bg;
                dp[3] = (bits & 0x10u) ? fg : bg;
                dp[4] = (bits & 0x08u) ? fg : bg;
                dp[5] = (bits & 0x04u) ? fg : bg;
                dp[6] = (bits & 0x02u) ? fg : bg;
                dp[7] = (bits & 0x01u) ? fg : bg;
#endif
            }
        }

        if (!blank && !m1) {
            uint8_t active_idx[4];
            uint8_t active_cnt = 0u;
            for (uint8_t si = 0; si < 32u; si++) {
                uint16_t sa = (uint16_t)((sat_base + (uint16_t)si * 4u) & 0x3FFFu);
                uint8_t sy_raw = vram[sa];
                if (sy_raw == 0xD0u) break;
                int sy = (int)sy_raw + 1;
                if (sy > 240) sy -= 256;
                int dy = (int)y - sy;
                if (dy >= 0 && dy < spr_h) {
                    if (active_cnt < 4u) {
                        active_idx[active_cnt++] = si;
                    } else {
                        if (!(spr_status & 0x40u)) spr_status = (uint8_t)((spr_status & 0x20u) | 0x40u | si);
                        break;
                    }
                }
            }
            if (active_cnt > 0u) {
                memset(spr_mask, 0, 256);
                for (uint8_t k = 0; k < active_cnt; k++) {
                    uint8_t si = active_idx[k];
                    uint16_t sa = (uint16_t)((sat_base + (uint16_t)si * 4u) & 0x3FFFu);
                    int sy = (int)vram[sa] + 1;
                    if (sy > 240) sy -= 256;
                    int sx = (int)vram[(sa + 1u) & 0x3FFFu];
                    uint8_t pat = vram[(sa + 2u) & 0x3FFFu];
                    uint8_t attr = vram[(sa + 3u) & 0x3FFFu];
                    if (attr & 0x80u) sx -= 32;
                    uint8_t scol = (uint8_t)(attr & 0x0Fu);
                    int dy = ((int)y - sy) >> sp_mag;
                    if (sp_size) pat &= 0xFCu;
                    uint16_t p0 = (uint16_t)((spt_base + (uint16_t)pat * 8u + (uint16_t)dy) & 0x3FFFu);
                    uint8_t b_left  = vram[p0];
                    uint8_t b_right = sp_size ? vram[(p0 + 16u) & 0x3FFFu] : 0u;
                    for (int px = 0; px < spr_w; px++) {
                        int dx = sx + px;
                        if (dx < 0 || dx >= 256) continue;
                        int bit_i = px >> sp_mag;
                        uint8_t on = (bit_i < 8) ? (uint8_t)((b_left >> (7 - bit_i)) & 1u)
                                                 : (uint8_t)((b_right >> (15 - bit_i)) & 1u);
                        if (!on) continue;
                        if (spr_mask[dx]) {
                            spr_status |= 0x20u;
                        } else {
                            spr_mask[dx] = 1u;
                            if (scol != 0u) line256[dx] = scol;
                        }
                    }
                }
            }
        }

#ifdef UN_COPROC_XTENSA_ASM
        if (packed4 || packed2) {
            un_asm_lut_remap(line256, x_lut, spr_mask, out_w);
            (void)un_asm_pack_scanline_124(spr_mask, out_row, out_w, packed4 ? 3u : 2u);
        } else {
            un_asm_lut_remap(line256, x_lut, out_row, out_w);
        }
#else
        if (packed4) {
            uint16_t bi = 0u;
            for (uint16_t x = 0; x < out_w; x += 2u) {
                uint8_t p0 = (uint8_t)(line256[x_lut[x]] & 0x0Fu);
                uint8_t p1 = (x + 1u < out_w) ? (uint8_t)(line256[x_lut[x + 1u]] & 0x0Fu) : 0u;
                out_row[bi++] = (uint8_t)((p0 << 4) | p1);
            }
        } else if (packed2) {
            uint16_t bi = 0u;
            for (uint16_t x = 0; x < out_w; x += 4u) {
                uint8_t b = 0u;
                for (uint8_t p = 0; p < 4u && (x + p) < out_w; p++) {
                    b |= (uint8_t)((line256[x_lut[x + p]] & 3u) << (6u - p * 2u));
                }
                out_row[bi++] = b;
            }
        } else {
            for (uint16_t x = 0; x < out_w; x++) out_row[x] = line256[x_lut[x]];
        }
#endif

        uint8_t *dst_row = ctx->fb_pixels + (uint32_t)y * rstride;
        if (force_dirty || memcmp(dst_row, out_row, rstride) != 0) {
            memcpy(dst_row, out_row, rstride);
            fb_mark_dirty(ctx, (int16_t)y);
            if ((uint8_t)y < dmin) dmin = (uint8_t)y;
            if ((uint8_t)y > dmax) dmax = (uint8_t)y;
            dirty_cnt++;
        }
    }

    if (t->status_off != 0xFFFFu && (uint32_t)t->status_off + 4u <= ssz) {
        slot_mem[t->status_off]     = spr_status;
        slot_mem[t->status_off + 1] = (dirty_cnt > 0u) ? dmin : 0u;
        slot_mem[t->status_off + 2] = (dirty_cnt > 0u) ? dmax : 0u;
        slot_mem[t->status_off + 3] = dirty_cnt;
    }
}

/* Native Intellivision AY-3-8900 STIC 16-color full-frame renderer.
 * Renders 160x192 (20x12 BACKTAB cards @ 8x16 Y-px) in Color Stack, Colored
 * Squares, or FG/BG mode with fine X/Y scroll, border extension, and all 8
 * hardware MOBs (2x X, 1x/2x/4x/8x Y, double-res, X/Y flip, behind-BG prio)
 * plus hardware MOB-MOB, MOB-BG, and MOB-border collision writeback ($18-$1F). */
static void fb_stic_render(coproc_ctx_t *ctx, const coproc_fb_op_stic_t *c) {
    if (!ctx->fb_pixels || ctx->fb_w == 0u || ctx->fb_h == 0u) return;
    uint16_t sys_sz = 0, grom_sz = 0, gram_sz = 0, stic_sz = 0;
    const uint8_t *sys_mem  = slot_ptr(ctx, c->sysram_slot, &sys_sz);
    const uint8_t *grom_mem = slot_ptr(ctx, c->grom_slot, &grom_sz);
    const uint8_t *gram_mem = slot_ptr(ctx, c->gram_slot, &gram_sz);
    uint8_t       *stic_mem = slot_ptr(ctx, c->stic_slot, &stic_sz);
    if (!sys_mem || !grom_mem || !gram_mem || !stic_mem) return;
    if ((uint32_t)c->backtab_off + 480u > sys_sz) return;
    if ((uint32_t)c->grom_off + 2048u > grom_sz) return;
    if ((uint32_t)c->gram_off + 512u > gram_sz) return;
    if ((uint32_t)c->stic_off + 128u > stic_sz) return;

    const uint8_t *btab = sys_mem + c->backtab_off;
    const uint8_t *grom = grom_mem + c->grom_off;
    const uint8_t *gram = gram_mem + c->gram_off;
    uint8_t       *sreg = stic_mem + c->stic_off;

    uint16_t stic[64];
    for (uint8_t i = 0; i < 64u; i++) stic[i] = rd_u16(sreg + (uint32_t)i * 2u);

    uint8_t enabled     = (c->flags & COPROC_STIC_FLAG_ENABLE) != 0u;
    uint8_t fgbg_mode   = (c->flags & COPROC_STIC_FLAG_FGBG) != 0u;
    uint8_t force_dirty = (c->flags & COPROC_STIC_FLAG_FORCE_DIRTY) != 0u;
    uint8_t border      = (uint8_t)(stic[0x2Cu] & 0x0Fu);
    int dx              = (int)(stic[0x30u] & 7u);
    int dy              = (int)(stic[0x31u] & 7u) * 2;
    uint8_t bext        = (uint8_t)(stic[0x32u] & 3u);
    int left_clip       = (bext & 1u) ? 8 : 0;
    int top_clip        = (bext & 2u) ? 16 : 0;

    uint16_t bt[240];
    uint8_t  cs_bg[240];
    uint8_t  cs_idx = 0u;
    for (uint16_t i = 0; i < 240u; i++) {
        uint16_t w = rd_u16(btab + (uint32_t)i * 2u);
        bt[i] = w;
        if (!fgbg_mode && ((w & 0x1800u) != 0x1000u) && (w & 0x2000u)) {
            cs_idx = (uint8_t)((cs_idx + 1u) & 3u);
        }
        cs_bg[i] = (uint8_t)(stic[0x28u + cs_idx] & 0x0Fu);
    }

    uint16_t out_w = ctx->fb_w > 160u ? 160u : ctx->fb_w;
    uint16_t out_h = ctx->fb_h > 192u ? 192u : ctx->fb_h;
    int packed4 = fb_is_4bpp(ctx);
    uint16_t rstride = ctx->fb_row_stride;

    uint16_t coll[8] = {0,0,0,0,0,0,0,0};
    uint8_t line160[168];
    uint8_t bg_fg[168];
    uint8_t mob_drawn[160];
    uint8_t mob_bits[160];
    uint8_t out_row[160];
    uint8_t dmin = 0xFFu, dmax = 0u, dcnt = 0u;

    for (uint16_t y = 0; y < out_h; y++) {
        memset(line160, border, 160);
        memset(bg_fg, 0, 160);
        if (enabled && (int)y >= top_clip) {
            int sy = (int)y - dy;
            if (sy >= 0 && sy < 192) {
                uint16_t crow = (uint16_t)(sy >> 4);
                uint8_t  grow = (uint8_t)((sy >> 1) & 7);
                for (uint16_t col = 0; col < 20u; col++) {
                    uint16_t ci = (uint16_t)(crow * 20u + col);
                    uint16_t w  = bt[ci];
                    int bx = (int)(col * 8u) + dx;
                    if (!fgbg_mode && (w & 0x1800u) == 0x1000u) {
                        uint8_t c_l = (grow < 4u) ? (uint8_t)(w & 7u) : (uint8_t)((w >> 6) & 7u);
                        uint8_t c_r = (grow < 4u) ? (uint8_t)((w >> 3) & 7u)
                                                  : (uint8_t)(((w >> 9) & 3u) | ((w >> 11) & 4u));
                        uint8_t sbg = cs_bg[ci];
                        for (int px = 0; px < 8; px++) {
                            int sx = bx + px;
                            if (sx < left_clip || sx >= 160) continue;
                            uint8_t q = (px < 4) ? c_l : c_r;
                            if (q == 7u) {
                                line160[sx] = sbg;
                            } else {
                                line160[sx] = q;
                                bg_fg[sx] = 1u;
                            }
                        }
                    } else {
                        uint8_t fg, bg;
                        uint16_t card;
                        uint8_t is_gram = (uint8_t)((w >> 11) & 1u);
                        if (fgbg_mode) {
                            fg = (uint8_t)(w & 7u);
                            bg = (uint8_t)(((w >> 9) & 3u) | ((w >> 10) & 0x0Cu));
                            card = (uint16_t)((w >> 3) & 0x3Fu);
                        } else {
                            fg = (uint8_t)((w & 7u) | ((w >> 9) & 8u));
                            bg = cs_bg[ci];
                            card = is_gram ? (uint16_t)((w >> 3) & 0x3Fu) : (uint16_t)((w >> 3) & 0xFFu);
                        }
                        uint8_t bits = is_gram ? gram[card * 8u + grow] : grom[card * 8u + grow];
#ifdef UN_COPROC_XTENSA_ASM
                        un_asm_expand_1bpp_mask(line160 + bx, bg_fg + bx, bits, fg, bg);
#else
                        for (int px = 0; px < 8; px++) {
                            int sx = bx + px;
                            if (sx < left_clip || sx >= 160) continue;
                            if ((bits >> (7 - px)) & 1u) {
                                line160[sx] = fg;
                                bg_fg[sx] = 1u;
                            } else {
                                line160[sx] = bg;
                            }
                        }
#endif
                    }
                }
#ifdef UN_COPROC_XTENSA_ASM
                if (left_clip) {
                    memset(line160, border, 8);
                    memset(bg_fg, 0, 8);
                }
#endif
            }

            memset(mob_drawn, 0, 160);
            memset(mob_bits, 0, 160);
            for (uint8_t m = 0; m < 8u; m++) {
                uint16_t xr = stic[0x00u + m];
                uint8_t xraw = (uint8_t)(xr & 0xFFu);
                if (xraw == 0u) continue;
                uint8_t vis  = (uint8_t)((xr >> 9) & 1u);
                uint8_t intr = (uint8_t)((xr >> 8) & 1u);
                if (!vis && !intr) continue;
                uint8_t xsize = (uint8_t)((xr >> 10) & 1u);
                int mw = xsize ? 16 : 8;
                int mx = (int)xraw - 8 + dx;

                uint16_t yr = stic[0x08u + m];
                int my = ((int)(yr & 0x7Fu) - 8) * 2 + dy;
                uint8_t yres = (uint8_t)((yr >> 7) & 1u);
                uint8_t ys2  = (uint8_t)((yr >> 8) & 1u);
                uint8_t ys4  = (uint8_t)((yr >> 9) & 1u);
                int yscale   = (ys2 ? 2 : 1) * (ys4 ? 4 : 1);
                int nrows    = yres ? 16 : 8;
                int mh       = nrows * yscale;
                int ry       = (int)y - my;
                if (ry < 0 || ry >= mh) continue;

                int gr = ry / yscale;
                if (yr & 0x0800u) gr = (nrows - 1) - gr;
                uint16_t ar = stic[0x10u + m];
                uint8_t fg = (uint8_t)((ar & 7u) | ((ar >> 9) & 8u));
                uint8_t is_gram = (uint8_t)((ar >> 11) & 1u);
                uint8_t behind  = (uint8_t)((ar >> 13) & 1u);
                uint16_t card = is_gram ? (uint16_t)((ar >> 3) & 0x3Fu) : (uint16_t)((ar >> 3) & 0xFFu);
                if (yres) {
                    card = (uint16_t)((card & ~1u) | ((gr >= 8) ? 1u : 0u));
                    gr &= 7;
                }
                uint8_t bits = is_gram ? gram[(card & 0x3Fu) * 8u + (uint16_t)gr]
                                       : grom[(card & 0xFFu) * 8u + (uint16_t)gr];
                if (!bits) continue;

                uint8_t xflip = (uint8_t)((yr >> 10) & 1u);
                for (int px = 0; px < mw; px++) {
                    int bi = xsize ? (px >> 1) : px;
                    if (xflip) bi = 7 - bi;
                    if (!((bits >> (7 - bi)) & 1u)) continue;
                    int sx = mx + px;
                    if (sx < left_clip || sx >= 160) {
                        if (intr) coll[m] |= (1u << 9);
                        continue;
                    }
                    if (intr) {
                        if (bg_fg[sx]) coll[m] |= (1u << 8);
                        uint8_t prev = mob_bits[sx];
                        if (prev) {
                            coll[m] |= prev;
                            for (uint8_t k = 0; k < m; k++) {
                                if (prev & (uint8_t)(1u << k)) coll[k] |= (uint16_t)(1u << m);
                            }
                        }
                        mob_bits[sx] |= (uint8_t)(1u << m);
                    }
                    if (vis && !mob_drawn[sx]) {
                        mob_drawn[sx] = 1u;
                        if (!behind || !bg_fg[sx]) line160[sx] = fg;
                    }
                }
            }
        }

        if (packed4) {
#ifdef UN_COPROC_XTENSA_ASM
            (void)un_asm_pack_scanline_124(line160, out_row, out_w, 3u);
#else
            uint16_t bi = 0u;
            for (uint16_t x = 0; x < out_w; x += 2u) {
                uint8_t p0 = (uint8_t)(line160[x] & 0x0Fu);
                uint8_t p1 = (x + 1u < out_w) ? (uint8_t)(line160[x + 1u] & 0x0Fu) : 0u;
                out_row[bi++] = (uint8_t)((p0 << 4) | p1);
            }
#endif
        } else {
            memcpy(out_row, line160, out_w);
        }

        uint8_t *dst_row = ctx->fb_pixels + (uint32_t)y * rstride;
        if (force_dirty || memcmp(dst_row, out_row, rstride) != 0) {
            memcpy(dst_row, out_row, rstride);
            fb_mark_dirty(ctx, (int16_t)y);
            if (dmin == 0xFFu) dmin = (uint8_t)y;
            dmax = (uint8_t)y;
            dcnt++;
        }
    }

    for (uint8_t m = 0; m < 8u; m++) {
        uint16_t cur = (uint16_t)((stic[0x18u + m] | coll[m]) & 0x03FFu);
        cur &= (uint16_t)~(1u << m);
        wr_u16(sreg + (uint32_t)(0x18u + m) * 2u, cur);
    }
    if (c->status_off != 0xFFFFu && (uint32_t)c->status_off + 4u <= stic_sz) {
        stic_mem[c->status_off + 0u] = (dcnt > 0u) ? dmin : 0u;
        stic_mem[c->status_off + 1u] = (dcnt > 0u) ? dmax : 0u;
        stic_mem[c->status_off + 2u] = dcnt;
        stic_mem[c->status_off + 3u] = 0u;
    }
}

#ifdef UN_COPROC_XTENSA_ASM
#define rgb_err(c1_, c2_) un_asm_rgb_err((c1_), (c2_))
#else
static uint16_t rgb_err(uint8_t c1, uint8_t c2) {
    int dr = (int)((c1 & 0x07u) * 36u) - (int)((c2 & 0x07u) * 36u);
    int dg = (int)(((c1 >> 3) & 0x07u) * 36u) - (int)(((c2 >> 3) & 0x07u) * 36u);
    int db = (int)(((c1 >> 6) & 0x03u) * 85u) - (int)(((c2 >> 6) & 0x03u) * 85u);
    return (uint16_t)(dr * dr + dg * dg + db * db);
}
#endif

static uint16_t fb_stride(uint16_t w, uint8_t fmt) {
    switch (fmt) {
        case COPROC_FMT_1BPP: return (uint16_t)((w + 7u) / 8u);
        case COPROC_FMT_2BPP: return (uint16_t)((w + 3u) / 4u);
        case COPROC_FMT_4BPP:
        case COPROC_FMT_HAM4: return (uint16_t)((w + 1u) / 2u);
        default:              return w;
    }
}

static uint16_t pack_scanline(const coproc_ctx_t *ctx, const uint8_t *src, uint8_t *dst) {
    uint16_t w = ctx->fb_w;
    if (ctx->fb_fmt == COPROC_FMT_8BPP) { memcpy(dst, src, w); return w; }
    if (ctx->fb_fmt == COPROC_FMT_HAM4) {
        uint16_t st = (uint16_t)((w + 1u) / 2u);
        uint8_t cur = ctx->ham_base[0];
        for (uint16_t x = 0; x < w; x++) {
            uint8_t target = src[x], best_nib = 0, best_col = cur;
            uint16_t best_err = 0xFFFFu;
            for (uint8_t d = 0; d < 4; d++) {
                uint8_t c0 = ctx->ham_base[d];
                uint16_t e0 = rgb_err(target, c0);
                if (e0 < best_err) { best_err = e0; best_nib = (uint8_t)(COPROC_HAM4_OP_LOAD | d); best_col = c0; }
                uint8_t c1 = (uint8_t)((cur & 0xF8u) | (ctx->ham_r[d] & 0x07u));
                uint16_t e1 = rgb_err(target, c1);
                if (e1 < best_err) { best_err = e1; best_nib = (uint8_t)(COPROC_HAM4_OP_MOD_R | d); best_col = c1; }
                uint8_t c2 = (uint8_t)((cur & 0xC7u) | ((ctx->ham_g[d] & 0x07u) << 3));
                uint16_t e2 = rgb_err(target, c2);
                if (e2 < best_err) { best_err = e2; best_nib = (uint8_t)(COPROC_HAM4_OP_MOD_G | d); best_col = c2; }
                uint8_t c3 = (uint8_t)((cur & 0x3Fu) | (d << 6));
                uint16_t e3 = rgb_err(target, c3);
                if (e3 < best_err) { best_err = e3; best_nib = (uint8_t)(COPROC_HAM4_OP_MOD_B | d); best_col = c3; }
            }
            cur = best_col;
            if ((x & 1u) == 0) dst[x >> 1] = (uint8_t)(best_nib << 4);
            else               dst[x >> 1] |= (uint8_t)(best_nib & 0x0Fu);
        }
        return st;
    }
#ifdef UN_COPROC_XTENSA_ASM
    return un_asm_pack_scanline_124(src, dst, w, ctx->fb_fmt);
#else
    if (ctx->fb_fmt == COPROC_FMT_1BPP) {
        uint16_t st = (uint16_t)((w + 7u) / 8u);
        for (uint16_t i = 0; i < st; i++) {
            uint8_t b = 0;
            for (uint8_t p = 0; p < 8 && (i * 8u + p) < w; p++)
                if (src[i * 8u + p]) b |= (uint8_t)(1u << (7u - p));
            dst[i] = b;
        }
        return st;
    }
    if (ctx->fb_fmt == COPROC_FMT_2BPP) {
        uint16_t st = (uint16_t)((w + 3u) / 4u);
        for (uint16_t i = 0; i < st; i++) {
            uint8_t b = 0;
            for (uint8_t p = 0; p < 4 && (i * 4u + p) < w; p++)
                b |= (uint8_t)((src[i * 4u + p] & 0x03u) << (6u - p * 2u));
            dst[i] = b;
        }
        return st;
    }
    uint16_t st = (uint16_t)((w + 1u) / 2u);
    for (uint16_t i = 0; i < st; i++) {
        uint8_t hi = src[i * 2u] & 0x0Fu;
        uint8_t lo = ((i * 2u + 1u) < w) ? (src[i * 2u + 1u] & 0x0Fu) : 0;
        dst[i] = COPROC_PACK_4BPP(hi, lo);
    }
    return st;
#endif
}

/* Pack one line with RLE (ctrl 0x81..0xFF => repeat next byte (ctrl&0x7F)+1,
 * 0x01..0x7F => literal run of ctrl bytes, 0x80 => COPROC_RLE_EOL). */
#ifdef UN_COPROC_XTENSA_ASM
#define rle_encode_line un_asm_rle_encode_line
#else
static COPROC_HOT uint16_t rle_encode_line(const uint8_t *src, uint16_t len, uint8_t *dst, uint16_t cap) {
    uint16_t ip = 0, op = 0;
    while (ip < len) {
        uint16_t run = 1;
        while (ip + run < len && run < 127u && src[ip + run] == src[ip]) run++;
        if (run >= 3u) {
            if (op + 2u >= cap) return 0xFFFFu;
            dst[op++] = (uint8_t)(0x80u | run);
            dst[op++] = src[ip];
            ip = (uint16_t)(ip + run);
        } else {
            uint16_t lit_start = ip, lit = 0;
            while (ip < len && lit < 127u) {
                uint16_t r2 = 1;
                while (ip + r2 < len && r2 < 3u && src[ip + r2] == src[ip]) r2++;
                if (r2 >= 3u) break;
                ip++; lit++;
            }
            if (op + 1u + lit >= cap) return 0xFFFFu;
            dst[op++] = (uint8_t)lit;
            memcpy(dst + op, src + lit_start, lit);
            op = (uint16_t)(op + lit);
        }
    }
    if (op + 1u > cap) return 0xFFFFu;
    dst[op++] = COPROC_RLE_EOL;
    return op;
}
#endif

/* Pack one line as COPROC_FB_PACK_RUN4 pixel runs (format in uzenet_coproc.h).
 * A line that would not shrink is sent raw behind COPROC_RUN4_RAW, 0. */
#ifdef UN_COPROC_XTENSA_ASM
#define run4_encode_line un_asm_run4_encode_line
#else
static uint16_t run4_encode_line(const uint8_t *src, uint16_t len, uint8_t *dst, uint16_t cap) {
    uint32_t n = (uint32_t)len * 2u, x = 0u, op = 0u;
    while (x < n) {
        uint32_t k = x >> 1, e;
        uint8_t c = (uint8_t)((x & 1u) ? src[k] & 0x0Fu : src[k] >> 4);
        uint8_t cc = (uint8_t)(c * 0x11u);
        if (!(x & 1u) && src[k] != cc) {
            e = x + 1u;
        } else {
            do k++; while (k < len && src[k] == cc);
            e = k * 2u + (uint32_t)(k < len && (src[k] >> 4) == c);
        }
        uint32_t run = e - x;
        if (op + 2u > len + 2u || op + 2u > cap) {
            if (len + 2u > cap) return 0xFFFFu;
            dst[0] = COPROC_RUN4_RAW;
            dst[1] = 0u;
            memcpy(dst + 2, src, len);
            return (uint16_t)(len + 2u);
        }
        if (e == n) run = 0u;
        else if (run > 255u) { run = 255u; e = x + 255u; }
        dst[op++] = (uint8_t)((c << 4) | (run < COPROC_RUN4_LONG ? run : COPROC_RUN4_LONG));
        if (run >= COPROC_RUN4_LONG) dst[op++] = (uint8_t)run;
        x = e;
    }
    return (uint16_t)op;
}
#endif

typedef uint16_t (*fb_line_enc_t)(const uint8_t *src, uint16_t len, uint8_t *dst, uint16_t cap);

/* RUN4 / DIRTY_RUN4 frame lines exactly like RLE / DIRTY_RLE; only the line coder differs. */
static fb_line_enc_t fb_line_encoder(uint8_t *mode) {
    if (*mode == COPROC_FB_PACK_RUN4)            *mode = COPROC_FB_PACK_RLE;
    else if (*mode == COPROC_FB_PACK_DIRTY_RUN4) *mode = COPROC_FB_PACK_DIRTY_RLE;
    else return rle_encode_line;
    return run4_encode_line;
}

static void fb_ensure_prev(coproc_ctx_t *ctx, uint32_t need) {
    if ((!ctx->fb_prev && !(ctx->fb_flags & COPROC_FB_FLAG_KEEP_PREV)) ||
        (ctx->fb_prev && ctx->fb_prev_cap < need)) {
        cp_free(ctx, ctx->fb_prev);
        ctx->fb_prev = (uint8_t *)cp_alloc(ctx, need);
        if (ctx->fb_prev) {
            memset(ctx->fb_prev, 0, need);
            ctx->fb_prev_cap = need;
        } else {
            ctx->fb_prev_cap = 0;
        }
    }
}

static COPROC_NOINLINE const uint8_t *fb_row_slice(coproc_ctx_t *ctx, uint16_t y,
                                                 uint16_t x_byte, uint16_t w_bytes,
                                                 int half_x, uint16_t out_w,
                                                 uint8_t *line_buf, uint8_t *half_src) {
    if (fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) {
        memcpy(line_buf, ctx->fb_pixels + (uint32_t)y * ctx->fb_row_stride + x_byte, w_bytes);
        return line_buf;
    }
    if (half_x) {
        uint16_t saved_w = ctx->fb_w;
        const uint8_t *srow = &ctx->fb_pixels[(uint32_t)y * saved_w];
        for (uint16_t hx = 0u; hx < out_w; hx++) half_src[hx] = srow[hx * 2u];
        ctx->fb_w = out_w;
        (void)pack_scanline(ctx, half_src, line_buf);
        ctx->fb_w = saved_w;
        return line_buf + x_byte;
    }
    (void)pack_scanline(ctx, &ctx->fb_pixels[(uint32_t)y * ctx->fb_w], line_buf);
    return line_buf + x_byte;
}

typedef struct {
    uint16_t start_line, line_count, x_byte, w_bytes;
    uint16_t y_base, y_step, out_w, st, avail;
    uint8_t  mode, flags; /* bit0=half_x, bit1=keep_dirty, bit2=skip_clean, bit3=delta */
} fb_lz4_req_t;

static COPROC_NOINLINE int32_t fb_read_lz4_8_emit(
        coproc_ctx_t *ctx, const fb_lz4_req_t *r, uint8_t *out, uint8_t *dst,
        uint16_t *out_written, int *out_dirty) {
    const uint16_t w_bytes = r->w_bytes, st = r->st, avail = r->avail;
    const int is_dirty = (r->mode == COPROC_FB_PACK_DIRTY_LZ4_8);
    const int half_x = (r->flags & 1u) != 0u;
    const int keep_dirty = (r->flags & 2u) != 0u;
    const int delta = (r->flags & 8u) != 0u;
    uint16_t max_rows = 0u;
    while (max_rows < r->line_count && (uint16_t)(r->y_base + max_rows * r->y_step) < ctx->fb_h) max_rows++;
    if (delta) {
        fb_ensure_prev(ctx, (uint32_t)st * ctx->fb_h);
        if (!ctx->fb_prev || ctx->fb_prev_cap < (uint32_t)st * ctx->fb_h) return -1;
    }
    uint16_t mask_bytes = is_dirty ? (uint16_t)((max_rows + 7u) / 8u) : 0u;
    if (mask_bytes > avail) return -1;
    uint16_t lines_done = 0u;
    if (!is_dirty && !delta && !half_x && r->y_step == 1u &&
        r->x_byte == 0u && w_bytes == ctx->fb_row_stride &&
        (fb_is_2bpp(ctx) || fb_is_4bpp(ctx) || ctx->fb_fmt == COPROC_FMT_8BPP)) {
        *out_written = coproc_lz4_8_encode_lines(ctx->fb_pixels + (uint32_t)r->y_base * w_bytes,
                                                 w_bytes, max_rows, dst, avail, &lines_done);
        *out_dirty = (int)lines_done;
        COPROC_ADD_CYC(ctx, (uint32_t)lines_done * w_bytes * COPROC_CYC_LZ4_8_ENC_PER_BYTE);
        (void)out;
        return (int32_t)lines_done;
    }
    uint16_t stage_cap = (uint16_t)(2048u / w_bytes);
    if (stage_cap == 0u) stage_cap = 1u;
    if (stage_cap > max_rows) stage_cap = max_rows;
    if (stage_cap > 256u) stage_cap = 256u;
    size_t lsz = (size_t)st * 2u + (half_x ? r->out_w : 0u);
    uint8_t *buf = (uint8_t *)cp_alloc(ctx, lsz + (size_t)stage_cap * w_bytes);
    if (!buf) return -1;
    uint8_t *line_buf = buf, *xor_buf = buf + st, *half_src = buf + (size_t)st * 2u, *stage = buf + lsz;
    uint8_t dirty_idx[256];
    uint16_t stage_cnt = 0u, scan_rows = 0u;
    uint16_t scan_lim = (max_rows > 256u) ? 256u : max_rows;
    for (uint16_t i = 0u; i < scan_lim; i++) {
        uint16_t y = (uint16_t)(r->y_base + i * r->y_step);
        if (is_dirty && !delta && y < 256u &&
            !(ctx->fb_dirty_rows[y >> 3] & (uint8_t)(1u << (y & 7u)))) {
            scan_rows = (uint16_t)(i + 1u);
            continue;
        }
        const uint8_t *row = fb_row_slice(ctx, y, r->x_byte, w_bytes, half_x, r->out_w, line_buf, half_src);
        uint32_t prev_off = (uint32_t)y * st + r->x_byte;
        const uint8_t *src_row = row;
        if (delta) {
#ifdef UN_COPROC_XTENSA_ASM
            uint32_t diff = un_asm_xor_row(row, ctx->fb_prev + prev_off, xor_buf, w_bytes);
#else
            uint8_t diff = 0u;
            for (uint16_t k = 0u; k < w_bytes; k++) {
                xor_buf[k] = (uint8_t)(row[k] ^ ctx->fb_prev[prev_off + k]);
                diff |= xor_buf[k];
            }
#endif
            if (is_dirty && !diff) { scan_rows = (uint16_t)(i + 1u); continue; }
            src_row = xor_buf;
        } else if (is_dirty && ctx->fb_prev && prev_off + w_bytes <= ctx->fb_prev_cap &&
                   memcmp(row, ctx->fb_prev + prev_off, w_bytes) == 0) {
            if (!keep_dirty && y < 256u) ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
            scan_rows = (uint16_t)(i + 1u);
            continue;
        }
        if (stage_cnt >= stage_cap) break;
        memcpy(stage + (uint32_t)stage_cnt * w_bytes, src_row, w_bytes);
        dirty_idx[stage_cnt++] = (uint8_t)i;
        scan_rows = (uint16_t)(i + 1u);
    }
    if (mask_bytes) memset(dst, 0, mask_bytes);
    uint16_t enc_rows = 0u, comp_len = 0u;
    if (stage_cnt > 0u) {
        comp_len = coproc_lz4_8_encode_lines(stage, w_bytes, stage_cnt,
                                             dst + mask_bytes, (uint16_t)(avail - mask_bytes), &enc_rows);
    }
    lines_done = (enc_rows < stage_cnt) ? (uint16_t)dirty_idx[enc_rows] : scan_rows;
    *out_dirty = (int)enc_rows;
    for (uint16_t k = 0u; k < enc_rows; k++) {
        uint16_t idx = dirty_idx[k];
        uint16_t y = (uint16_t)(r->y_base + idx * r->y_step);
        if (is_dirty) dst[idx >> 3] |= (uint8_t)(1u << (idx & 7u));
        if (!keep_dirty && is_dirty && y < 256u)
            ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
        uint32_t prev_off = (uint32_t)y * st + r->x_byte;
        const uint8_t *sr = stage + (uint32_t)k * w_bytes;
        if (delta) {
            uint8_t *pr = ctx->fb_prev + prev_off;
            for (uint16_t b = 0u; b < w_bytes; b++) pr[b] ^= sr[b];
        } else if (is_dirty && !keep_dirty && ctx->fb_prev && prev_off + w_bytes <= ctx->fb_prev_cap) {
            memcpy(ctx->fb_prev + prev_off, sr, w_bytes);
        }
    }
    uint16_t mask_used = is_dirty ? (uint16_t)((lines_done + 7u) / 8u) : 0u;
    if (mask_bytes > mask_used) memmove(dst + mask_used, dst + mask_bytes, comp_len);
    *out_written = (uint16_t)(mask_used + comp_len);
    COPROC_ADD_CYC(ctx, (uint32_t)enc_rows * w_bytes * COPROC_CYC_LZ4_8_ENC_PER_BYTE +
                   (delta ? (uint32_t)scan_rows * w_bytes * COPROC_CYC_XOR_ROW_PER_BYTE : 0u));
    cp_free(ctx, buf);
    (void)out;
    return (int32_t)lines_done;
}

/* Shared scanline/sub-rect/span readback helper used by FB_READ_LINES,
 * FB_READ_RECT, and FB_READ_STREAM. Returns lines_done (>= 0) or -1 on error. */
static int32_t fb_read_rect_emit(coproc_ctx_t *ctx,
                                 uint16_t start_line, uint16_t line_count,
                                 uint16_t x_byte, uint16_t w_bytes,
                                 uint8_t mode, uint16_t y_base, uint16_t y_step,
                                 int half_x, uint16_t cap_avail,
                                 int keep_dirty, int skip_clean, int delta,
                                 uint8_t seq, const coproc_hdr_t *hdr,
                                 coproc_send_fn_t send_fn, void *u,
                                 int *out_emitted) {
    uint16_t saved_w = ctx->fb_w;
    uint16_t out_w = half_x ? (uint16_t)((saved_w + 1u) / 2u) : saved_w;
    uint16_t st = fb_stride(out_w, ctx->fb_fmt);
    uint16_t avail = cap_avail;

    const uint8_t req_mode = mode;
    fb_line_enc_t enc_line = fb_line_encoder(&mode);

    if (out_emitted) *out_emitted = 0;

    if (mode != COPROC_FB_PACK_RAW && mode != COPROC_FB_PACK_RLE &&
        mode != COPROC_FB_PACK_XOR_RLE && mode != COPROC_FB_PACK_DIRTY_XOR &&
        mode != COPROC_FB_PACK_DIRTY_RLE && mode != COPROC_FB_PACK_SPAN_RLE &&
        mode != COPROC_FB_PACK_LZ4_8 && mode != COPROC_FB_PACK_DIRTY_LZ4_8) {
        send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, mode);
        return -1;
    }

    if (x_byte >= st) {
        w_bytes = 0u;
    } else if (w_bytes == 0u || (uint32_t)x_byte + w_bytes > st) {
        w_bytes = (uint16_t)(st - x_byte);
    }
    if (mode == COPROC_FB_PACK_SPAN_RLE && w_bytes > 255u) {
        mode = COPROC_FB_PACK_DIRTY_RLE;
    }

    uint32_t max_out = (uint32_t)sizeof(coproc_rsp_fb_lines_t) + avail;
    if (line_count > 0u && line_count <= 16u && w_bytes <= 256u) {
        uint32_t est = (uint32_t)sizeof(coproc_rsp_fb_lines_t) + (uint32_t)line_count * ((uint32_t)w_bytes * 2u + 8u) + 16u;
        if (est < max_out) max_out = est;
    }
    uint8_t *out = ensure_scratch(ctx, max_out);
    if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, st); return -1; }
    uint8_t *dst = out + sizeof(coproc_rsp_fb_lines_t);

    if (w_bytes == 0u || line_count == 0u || y_base >= ctx->fb_h) {
        if (!skip_clean) {
            coproc_rsp_fb_lines_t rsp = { start_line, 0u, w_bytes, ctx->fb_fmt, enc_line == run4_encode_line ? req_mode : mode };
            memcpy(out, &rsp, sizeof(rsp));
            send_fn(u, COPROC_RSP_FB_LINES, seq, out, (uint16_t)sizeof(rsp));
            if (out_emitted) *out_emitted = 1;
        }
        return 0;
    }

    if (mode == COPROC_FB_PACK_LZ4_8 || mode == COPROC_FB_PACK_DIRTY_LZ4_8) {
        fb_lz4_req_t lr = {
            start_line, line_count, x_byte, w_bytes, y_base, y_step, out_w, st, avail, mode,
            (uint8_t)((half_x ? 1u : 0u) | (keep_dirty ? 2u : 0u) | (skip_clean ? 4u : 0u) | (delta ? 8u : 0u))
        };
        uint16_t lwr = 0u;
        int ldirty = 0;
        int32_t ldone = fb_read_lz4_8_emit(ctx, &lr, out, dst, &lwr, &ldirty);
        if (ldone < 0) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, st); return -1; }
        if (skip_clean && ldirty == 0) return ldone;
        coproc_rsp_fb_lines_t rsp = { start_line, (uint16_t)ldone, w_bytes, ctx->fb_fmt, mode };
        memcpy(out, &rsp, sizeof(rsp));
        send_fn(u, COPROC_RSP_FB_LINES, seq, out, (uint16_t)(sizeof(rsp) + lwr));
        if (out_emitted) *out_emitted = 1;
        return ldone;
    }

    uint8_t *line_buf = (uint8_t *)cp_alloc(ctx, st ? (size_t)st * 2u + (half_x ? out_w : 0u) : 2u);
    if (!line_buf) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, st); return -1; }
    uint8_t *half_src = line_buf + (size_t)st * 2u;

    if (mode == COPROC_FB_PACK_XOR_RLE || mode == COPROC_FB_PACK_DIRTY_XOR ||
        mode == COPROC_FB_PACK_SPAN_RLE) {
        fb_ensure_prev(ctx, (uint32_t)st * ctx->fb_h);
        if (!ctx->fb_prev && mode != COPROC_FB_PACK_SPAN_RLE) {
            mode = COPROC_FB_PACK_RLE;
        }
    }

    uint16_t mask_bytes = (mode == COPROC_FB_PACK_DIRTY_XOR ||
                           mode == COPROC_FB_PACK_DIRTY_RLE ||
                           mode == COPROC_FB_PACK_SPAN_RLE)
                        ? (uint16_t)((line_count + 7u) / 8u) : 0u;
    if (mask_bytes > avail) {
        cp_free(ctx, line_buf);
        send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, mask_bytes);
        return -1;
    }

    uint8_t *dmask = dst;
    uint16_t written = 0u, lines_done = 0u, dirty_cnt = 0u;
    if (mask_bytes) { memset(dmask, 0, mask_bytes); written = mask_bytes; }
    uint8_t *xor_buf = line_buf + st;

    for (uint16_t i = 0; i < line_count; i++) {
        uint16_t y = (uint16_t)(y_base + i * y_step);
        if (y >= ctx->fb_h) break;
        if (mode == COPROC_FB_PACK_DIRTY_RLE ||
            (mode == COPROC_FB_PACK_SPAN_RLE && !ctx->fb_prev)) {
            if (y < 256u && !(ctx->fb_dirty_rows[y >> 3] & (uint8_t)(1u << (y & 7u)))) {
                lines_done++;
                continue;
            }
        }

        const uint8_t *row = fb_row_slice(ctx, y, x_byte, w_bytes, half_x, out_w, line_buf, half_src);

        if (mode == COPROC_FB_PACK_RAW) {
            if (written + w_bytes > avail) break;
            memcpy(dst + written, row, w_bytes);
            written = (uint16_t)(written + w_bytes);
            dirty_cnt++;
        } else if (mode == COPROC_FB_PACK_RLE) {
            uint16_t enc = enc_line(row, w_bytes, dst + written, (uint16_t)(avail - written));
            if (enc == 0xFFFFu) break;
            written = (uint16_t)(written + enc);
            dirty_cnt++;
        } else if (mode == COPROC_FB_PACK_DIRTY_RLE) {
            uint32_t prev_off = (uint32_t)y * st + x_byte;
            int has_prev = (ctx->fb_prev && prev_off + w_bytes <= ctx->fb_prev_cap);
            if (has_prev) {
                if (memcmp(row, ctx->fb_prev + prev_off, w_bytes) == 0) {
                    if (!keep_dirty && y < 256u) ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
                    lines_done++;
                    continue;
                }
            }
            uint16_t enc = enc_line(row, w_bytes, dst + written, (uint16_t)(avail - written));
            if (enc == 0xFFFFu) break;
            dmask[i >> 3] |= (uint8_t)(1u << (i & 7u));
            if (has_prev && !keep_dirty) {
                memcpy(ctx->fb_prev + prev_off, row, w_bytes);
            }
            if (!keep_dirty && y < 256u) ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
            written = (uint16_t)(written + enc);
            dirty_cnt++;
        } else if (mode == COPROC_FB_PACK_SPAN_RLE) {
            uint16_t first_k = 0u, last_k = (uint16_t)(w_bytes - 1u);
            if (ctx->fb_prev) {
                uint32_t prev_off = (uint32_t)y * st + x_byte;
                uint16_t k = 0u;
                while (k < w_bytes && row[k] == ctx->fb_prev[prev_off + k]) k++;
                if (k == w_bytes) {
                    if (!keep_dirty && y < 256u) ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
                    lines_done++;
                    continue;
                }
                first_k = k;
                last_k = (uint16_t)(w_bytes - 1u);
                while (last_k > first_k && row[last_k] == ctx->fb_prev[prev_off + last_k]) last_k--;
            }
            uint16_t slen = (uint16_t)(last_k - first_k + 1u);
            if (written + 2u > avail) break;
            uint16_t enc = rle_encode_line(row + first_k, slen, dst + written + 2u,
                                           (uint16_t)(avail - written - 2u));
            if (enc == 0xFFFFu) break;
            dst[written]      = (uint8_t)first_k;
            dst[written + 1u] = (uint8_t)slen;
            written = (uint16_t)(written + 2u + enc);
            dmask[i >> 3] |= (uint8_t)(1u << (i & 7u));
            if (ctx->fb_prev) {
                memcpy(ctx->fb_prev + (uint32_t)y * st + x_byte + first_k, row + first_k, slen);
            }
            if (!keep_dirty && y < 256u) ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
            dirty_cnt++;
        } else if (mode == COPROC_FB_PACK_DIRTY_XOR) {
            uint32_t prev_off = (uint32_t)y * st + x_byte;
#ifdef UN_COPROC_XTENSA_ASM
            if (!un_asm_xor_row(row, ctx->fb_prev + prev_off, xor_buf, w_bytes)) { lines_done++; continue; }
#else
            uint8_t diff = 0;
            for (uint16_t k = 0; k < w_bytes; k++) {
                xor_buf[k] = (uint8_t)(row[k] ^ ctx->fb_prev[prev_off + k]);
                diff |= xor_buf[k];
            }
            if (!diff) { lines_done++; continue; }
#endif
            uint16_t enc = rle_encode_line(xor_buf, w_bytes, dst + written, (uint16_t)(avail - written));
            if (enc == 0xFFFFu) break;
            dmask[i >> 3] |= (uint8_t)(1u << (i & 7u));
            memcpy(ctx->fb_prev + prev_off, row, w_bytes);
            written = (uint16_t)(written + enc);
            dirty_cnt++;
        } else {
            uint32_t prev_off = (uint32_t)y * st + x_byte;
#ifdef UN_COPROC_XTENSA_ASM
            (void)un_asm_xor_row(row, ctx->fb_prev + prev_off, xor_buf, w_bytes);
#else
            for (uint16_t k = 0; k < w_bytes; k++)
                xor_buf[k] = (uint8_t)(row[k] ^ ctx->fb_prev[prev_off + k]);
#endif
            uint16_t enc = rle_encode_line(xor_buf, w_bytes, dst + written, (uint16_t)(avail - written));
            if (enc == 0xFFFFu) break;
            memcpy(ctx->fb_prev + prev_off, row, w_bytes);
            written = (uint16_t)(written + enc);
            dirty_cnt++;
        }
        lines_done++;
    }

    cp_free(ctx, line_buf);
    if (skip_clean && dirty_cnt == 0u) {
        return (int32_t)lines_done;
    }
    /* A reply cut short by its size limit: older modes keep the mask of the requested
     * lines, which only the requester can size. DIRTY_RUN4's mask matches line_count. */
    uint16_t mask_used = (uint16_t)((lines_done + 7u) / 8u);
    if (enc_line == run4_encode_line && mask_bytes > mask_used) {
        memmove(dst + mask_used, dst + mask_bytes, (size_t)written - mask_bytes);
        written = (uint16_t)(written - (mask_bytes - mask_used));
    }
    coproc_rsp_fb_lines_t rsp = { start_line, lines_done, w_bytes, ctx->fb_fmt, enc_line == run4_encode_line ? req_mode : mode };
#ifdef COPROC_MODEL_CYCLES
    {
        uint32_t px_per_row = out_w;
        uint32_t pack_c = (ctx->fb_fmt == COPROC_FMT_HAM4) ? COPROC_CYC_HAM4_PER_PX
                        : (ctx->fb_fmt == COPROC_FMT_2BPP) ? COPROC_CYC_PACK2_PER_PX
                        : (ctx->fb_fmt == COPROC_FMT_4BPP) ? COPROC_CYC_PACK4_PER_PX
                        : COPROC_CYC_FBR_RAW_PER_PX;
        uint32_t enc_c = (uint32_t)dirty_cnt * px_per_row * pack_c;
        if (enc_line == run4_encode_line) enc_c += (uint32_t)dirty_cnt * px_per_row * COPROC_CYC_RUN4_ENC_PER_PX;
        else if (mode == COPROC_FB_PACK_DIRTY_XOR || mode == COPROC_FB_PACK_XOR_RLE)
            enc_c += (uint32_t)lines_done * w_bytes * COPROC_CYC_XOR_ROW_PER_BYTE +
                     (uint32_t)written * COPROC_CYC_RLE_ENC_PER_OUT;
        else if (mode != COPROC_FB_PACK_RAW)
            enc_c += (uint32_t)dirty_cnt * w_bytes * COPROC_CYC_RLE_ENC_PER_PX +
                     (uint32_t)written * COPROC_CYC_RLE_ENC_PER_OUT;
        COPROC_ADD_CYC(ctx, enc_c);
    }
#endif
    memcpy(out, &rsp, sizeof(rsp));
    send_fn(u, COPROC_RSP_FB_LINES, seq, out, (uint16_t)(sizeof(rsp) + written));
    if (out_emitted) *out_emitted = 1;
    return (int32_t)lines_done;
}

/* =========================================================================
 * 16-Bit Register Q16.16 Bytecode VM & Multi-Fiber Scheduler
 * ========================================================================= */
#define VM_FLAG_Z 1u
#define VM_FLAG_N 2u
#define VM_FLAG_V 4u
#define VM_FLAG_C 8u

#ifdef UN_COPROC_XTENSA_ASM
#define vm_set_zn  un_asm_vm_set_zn
#define vm_set_add un_asm_vm_set_add
#define vm_set_sub un_asm_vm_set_sub
static inline int vm_cond_true(const coproc_vm_state_t *vm, uint8_t cond) {
    return un_asm_vm_cond_true(vm->alu_flags, cond);
}
#else
static void vm_set_zn(coproc_vm_state_t *vm, int32_t v) {
    vm->alu_flags = (uint8_t)(((v == 0) ? VM_FLAG_Z : 0u) |
                              ((v < 0) ? VM_FLAG_N : 0u));
}

static void vm_set_add(coproc_vm_state_t *vm, uint32_t ua, uint32_t ub, uint32_t ur) {
    vm->alu_flags = (uint8_t)(((ur == 0u) ? VM_FLAG_Z : 0u) |
                              (((int32_t)ur < 0) ? VM_FLAG_N : 0u) |
                              (((((~(ua ^ ub)) & (ua ^ ur)) >> 31) & 1u) ? VM_FLAG_V : 0u) |
                              ((ur < ua) ? VM_FLAG_C : 0u));
}

static void vm_set_sub(coproc_vm_state_t *vm, uint32_t ua, uint32_t ub, uint32_t ur) {
    vm->alu_flags = (uint8_t)(((ur == 0u) ? VM_FLAG_Z : 0u) |
                              (((int32_t)ur < 0) ? VM_FLAG_N : 0u) |
                              (((((ua ^ ub) & (ua ^ ur)) >> 31) & 1u) ? VM_FLAG_V : 0u) |
                              ((ua < ub) ? VM_FLAG_C : 0u));
}
static int vm_cond_true(const coproc_vm_state_t *vm, uint8_t cond) {
    uint8_t f = vm->alu_flags;
    int z = (f & VM_FLAG_Z) != 0;
    int n = (f & VM_FLAG_N) != 0;
    int v = (f & VM_FLAG_V) != 0;
    int c = (f & VM_FLAG_C) != 0;
    switch (cond) {
        case COPROC_VM_BR_EQ:     return z;
        case COPROC_VM_BR_NE:     return !z;
        case COPROC_VM_BR_LT:     return n != v;
        case COPROC_VM_BR_GE:     return n == v;
        case COPROC_VM_BR_GT:     return (!z && n == v);
        case COPROC_VM_BR_LE:     return (z || n != v);
        case COPROC_VM_BR_ALWAYS: return 1;
        case COPROC_VM_BR_LO:     return c;
        case COPROC_VM_BR_HS:     return !c;
        case COPROC_VM_BR_HI:     return (!z && !c);
        case COPROC_VM_BR_LS:     return (z || c);
        case COPROC_VM_BR_MI:     return n;
        case COPROC_VM_BR_PL:     return !n;
        case COPROC_VM_BR_VS:     return v;
        case COPROC_VM_BR_VC:     return !v;
        default:                  return 0;
    }
}
#endif

/* =========================================================================
 * Batched textured raster ops (COPROC_FB_OP_COL_CLIP .. LIGHT_TABLE)
 * ========================================================================= */
static int raster_col_clip_alloc(coproc_ctx_t *ctx) {
    if (ctx->col_clip) return 1;
    if (!ctx->fb_w) return 0;
    ctx->col_clip = (int16_t *)cp_alloc(ctx, (size_t)ctx->fb_w * 2u * sizeof(int16_t));
    if (!ctx->col_clip) return 0;
    for (uint16_t x = 0; x < ctx->fb_w; x++) {
        ctx->col_clip[2u * x] = 0;
        ctx->col_clip[2u * x + 1u] = (int16_t)ctx->fb_h;
    }
    return 1;
}

static const uint8_t *raster_light(coproc_ctx_t *ctx, uint8_t flags, uint8_t light) {
    if (!(flags & COPROC_RASTER_LIGHT) || !ctx->light_count) return NULL;
    uint16_t sz = 0;
    const uint8_t *t = slot_ptr(ctx, ctx->light_slot, &sz);
    if (!t) return NULL;
    uint8_t i = light < ctx->light_count ? light : (uint8_t)(ctx->light_count - 1u);
    if ((uint32_t)(i + 1u) * 256u > sz) return NULL;
    return t + (uint32_t)i * 256u;
}

/* =========================================================================
 * Shared 3D Math Core (used by VM_SYS_XFORM on 1M & 2M, and MESH /
 * HEIGHTFIELD / MESH_BATCH on 2M)
 * ========================================================================= */
/* Aligned views of coproc_vert3d_t / coproc_prim3d_t: arena slots start on 4 bytes. */
typedef struct { int16_t x, y, z, w; } mesh_vert_t;
typedef struct { uint16_t v[3]; uint8_t color, flags; } mesh_prim_t;
typedef struct { int16_t sx, sy; int32_t z; } mesh_vtx_t; /* sx, sy: an fb_tri() vertex */

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(mesh_vtx_t) == 8 && offsetof(mesh_vtx_t, sy) == 2 &&
               offsetof(mesh_vtx_t, z) == 4,
               "un_asm_mesh_proj_batch expects packed 8B mesh_vtx_t");
_Static_assert(sizeof(cp_v3_t) == 12 && offsetof(cp_v3_t, y) == 4 &&
               offsetof(cp_v3_t, z) == 8,
               "un_asm_clip_tri_near/mat3_rot5 expect packed 12B cp_v3_t");
_Static_assert(sizeof(coproc_fb_op_camera_3d_t) == 28 &&
               sizeof(coproc_fb_op_heightfield_t) == 20 &&
               sizeof(coproc_fb_op_mesh_batch_t) == 8 &&
               sizeof(coproc_mesh_inst_t) == 18 &&
               sizeof(coproc_vm_xform_mat_t) == 18 &&
               sizeof(coproc_vm_xform_batch_t) == 20,
               "Phase 11 3D wire structs must remain naturally aligned with zero padding");
#else
typedef char coproc_sa_3d_structs_[
    (sizeof(mesh_vtx_t) == 8 && offsetof(mesh_vtx_t, sy) == 2 && offsetof(mesh_vtx_t, z) == 4 &&
     sizeof(cp_v3_t) == 12 && offsetof(cp_v3_t, y) == 4 && offsetof(cp_v3_t, z) == 8 &&
     sizeof(coproc_fb_op_camera_3d_t) == 28 && sizeof(coproc_fb_op_heightfield_t) == 20 &&
     sizeof(coproc_fb_op_mesh_batch_t) == 8 && sizeof(coproc_mesh_inst_t) == 18 &&
     sizeof(coproc_vm_xform_mat_t) == 18 && sizeof(coproc_vm_xform_batch_t) == 20) ? 1 : -1];
#endif

static int16_t mesh_proj(int32_t v, int32_t focal, int32_t z) {
    v = (int32_t)((uint32_t)v * (uint32_t)focal) / z;
    return (int16_t)(v < -8000 ? -8000 : v > 8000 ? 8000 : v);
}

static COPROC_NOINLINE void mesh_point_p(const int32_t proj[5], const cp_v3_t *p, mesh_vtx_t *out) {
    out->z = p->z;
    if (p->z < proj[4]) return;
    out->sx = (int16_t)(proj[2] + mesh_proj(p->x, proj[0], p->z));
    out->sy = (int16_t)(proj[3] - mesh_proj(p->y, proj[1], p->z));
}

/* m[0..2] are the rotated model axes (Q14), m[3] the model origin in view space. */
#ifdef UN_COPROC_XTENSA_ASM
#define mesh_view(m_, v_, o_) un_asm_mesh_view(&(m_)[0].x, (const int16_t *)(v_), &(o_)->x)
#else
static void mesh_view(const cp_v3_t *m, const void *vp, cp_v3_t *out) {
    const int16_t *v = (const int16_t *)vp;
    int32_t x = v[0], y = v[1], z = v[2];
    out->x = ((x * m[0].x + y * m[1].x + z * m[2].x) >> 14) + m[3].x;
    out->y = ((x * m[0].y + y * m[1].y + z * m[2].y) >> 14) + m[3].y;
    out->z = ((x * m[0].z + y * m[1].z + z * m[2].z) >> 14) + m[3].z;
}
#endif

/* Five-pass Q14 rotation: roll(0), pitch(1), yaw(2) on m[0..2],
 * then cam_yaw(3), cam_pitch(4) on m[0..4]. */
#ifdef UN_COPROC_XTENSA_ASM
#define mat3_rot5(m_, cs_) un_asm_mat3_rot5(&(m_)[0].x, (cs_))
#else
static void mat3_rot5(cp_v3_t m[5], const int32_t cs[10]) {
    for (uint8_t i = 0; i < 5u; i++) {
        int32_t c = cs[2u * i], s = cs[2u * i + 1u];
        if (c == 16384 && s == 0) continue;
        for (cp_v3_t *p = m; p < m + (i < 3u ? 3 : 5); p++)
            rot2_q14((i == 1u || i == 4u) ? &p->y : &p->x, i == 0u ? &p->y : &p->z, c, s);
    }
}
#endif

static COPROC_NOINLINE void mat3_build(cp_v3_t m[5], int32_t *light_out,
                       int32_t dx, int32_t dy, int32_t dz,
                       const uint16_t ang[5], int8_t lx, int8_t ly, int8_t lz,
                       uint16_t scale_q8) {
    memset(m, 0, sizeof(cp_v3_t) * 5u);
    m[0].x = m[1].y = m[2].z = 16384;
    m[3].x = dx; m[3].y = dy; m[3].z = dz;
    m[4].x = (int32_t)lx * 128; m[4].y = (int32_t)ly * 128; m[4].z = (int32_t)lz * 128;
    int32_t cs[10];
    for (uint8_t i = 0; i < 5u; i++) {
        cs[2u * i]      = cos_q14(ang[i]);
        cs[2u * i + 1u] = sin_q14(ang[i]);
    }
    mat3_rot5(m, cs);
    if (light_out) {
        for (uint8_t i = 0; i < 3u; i++)
            light_out[i] = (m[i].x * m[4].x + m[i].y * m[4].y + m[i].z * m[4].z) >> 14;
    }
    if (scale_q8 && scale_q8 != 256u) {
        for (uint8_t i = 0; i < 3u; i++) {
            m[i].x = (m[i].x * (int32_t)scale_q8) >> 8;
            m[i].y = (m[i].y * (int32_t)scale_q8) >> 8;
            m[i].z = (m[i].z * (int32_t)scale_q8) >> 8;
        }
    }
}

#ifdef UN_COPROC_XTENSA_ASM
#define mesh_proj_batch(m_, v_, nv_, st_, pr_, vt_, zm_) \
    un_asm_mesh_proj_batch(&(m_)[0].x, (v_), ((uint32_t)(nv_) | ((uint32_t)(st_) << 16)), (pr_), (vt_), (zm_))
#else
static void mesh_proj_batch(const cp_v3_t m[4], const void *verts, uint16_t nv, uint8_t stride,
                            const int32_t proj[5], mesh_vtx_t *vt, int32_t zmm[2]) {
    const uint8_t *vp = (const uint8_t *)verts;
    int32_t zmin = INT32_MAX, zmax = INT32_MIN;
    for (uint16_t i = 0; i < nv; i++, vp += stride) {
        cp_v3_t p;
        mesh_view(m, vp, &p);
        mesh_point_p(proj, &p, &vt[i]);
        if (p.z < zmin) zmin = p.z;
        if (p.z > zmax) zmax = p.z;
    }
    zmm[0] = zmin;
    zmm[1] = zmax;
}
#endif

/* Twice the signed area on screen; > 0 faces the viewer. */
static inline int32_t mesh_area(const mesh_vtx_t *a, const mesh_vtx_t *b, const mesh_vtx_t *c) {
    return (int32_t)((uint32_t)(b->sx - a->sx) * (uint32_t)(c->sy - a->sy) -
                     (uint32_t)(b->sy - a->sy) * (uint32_t)(c->sx - a->sx));
}

static COPROC_NOINLINE int mesh_tri_z(coproc_ctx_t *ctx, const mesh_vtx_t *a, const mesh_vtx_t *b,
                      const mesh_vtx_t *c, uint8_t color, uint8_t cull, int depth) {
    if (cull && mesh_area(a, b, c) <= 0) return 0;
    fb_tri(ctx, &a->sx, &b->sx, &c->sx, color, depth);
    return 1;
}

static COPROC_NOINLINE int clip_draw_tri3d(coproc_ctx_t *ctx, const cp_v3_t m[4],
                           const void *v0, const void *v1, const void *v2,
                           const int32_t proj[5], uint8_t color, uint8_t cull, int depth) {
    cp_v3_t raw[3], cl[4];
    mesh_vtx_t q[4];
    mesh_view(m, v0, &raw[0]);
    mesh_view(m, v1, &raw[1]);
    mesh_view(m, v2, &raw[2]);
    int nc = clip_tri_near(raw, proj[4], cl);
    for (int k = 0; k < nc; k++) mesh_point_p(proj, &cl[k], &q[k]);
    int drawn = 0;
    for (int k = 2; k < nc; k++)
        drawn += mesh_tri_z(ctx, &q[0], &q[k - 1], &q[k], color, cull, depth);
    return drawn;
}

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
/* =========================================================================
 * Lit, depth-sorted flat-shaded mesh straight into the FB (COPROC_FB_OP_MESH),
 * General Heightfield Terrain (COPROC_FB_OP_HEIGHTFIELD), and Instanced Mesh
 * Batch (COPROC_FB_OP_MESH_BATCH)
 * ========================================================================= */
#define MESH_BUCKETS 128u

static int mesh_z_to_depth(int32_t z, int8_t z_shift) {
    if (z_shift < 0) return -1;
    if (z <= 0) return 0;
    int32_t d = z >> (uint8_t)z_shift;
    return d > 254 ? 254 : (int)d;
}

/* Fills exactly what triangles 0-1-2 and 0-2-3 would, walking the outline once.
 * The caller has culled it. */
static COPROC_NOINLINE void mesh_quad(coproc_ctx_t *ctx, const mesh_vtx_t *const *v,
                      uint8_t color, uint8_t cull, int depth) {
    int32_t s = mesh_area(v[0], v[1], v[2]), t = mesh_area(v[0], v[2], v[3]);
    int32_t p = mesh_area(v[0], v[1], v[3]), q = mesh_area(v[1], v[2], v[3]);
    if (!((s > 0 && t > 0 && p > 0 && q > 0) || (s < 0 && t < 0 && p < 0 && q < 0))) {
        /* Bent, folded or squashed to a line on screen. */
        mesh_tri_z(ctx, v[0], v[1], v[2], color, cull, depth);
        mesh_tri_z(ctx, v[0], v[2], v[3], color, cull, depth);
        return;
    }
    unsigned top = 0, bot = 0;
    for (unsigned i = 1; i < 4u; i++) {
        if (v[i]->sy < v[top]->sy) top = i;
        if (v[i]->sy > v[bot]->sy) bot = i;
    }
    int32_t y = v[top]->sy > ctx->clip_y0 ? v[top]->sy : ctx->clip_y0;
    int32_t ye = v[bot]->sy < ctx->clip_y1 ? v[bot]->sy : ctx->clip_y1;
    /* Both sides run down from the top corner: forwards round the quad on the right
     * (left when it faces away), backwards on the other. */
    fb_edge_t e[2];                 /* left, right */
    unsigned at[2] = { top, top }, step[2] = { s > 0 ? 3u : 1u, s > 0 ? 1u : 3u };
    int32_t stop[2] = { y, y };
    while (y < ye) {
        int32_t end = ye;
        for (unsigned i = 0; i < 2u; i++) {
            if (stop[i] <= y) {
                const mesh_vtx_t *a, *b = v[at[i]];
                do {
                    a = b;
                    at[i] = (at[i] + step[i]) & 3u;
                    b = v[at[i]];
                } while (b->sy <= y);
                fb_edge_init(&e[i], &a->sx, &b->sx, y);
                stop[i] = b->sy;
            }
            if (stop[i] < end) end = stop[i];
        }
        fb_rows(ctx, e, y, end, color, depth);
        y = end;
    }
}

/* Corner numbers of a triangle or COPROC_QUAD3D; returns 3 or 4. */
static inline unsigned mesh_corners(const mesh_prim_t *t, uint16_t *v) {
    v[0] = t->v[0]; v[1] = t->v[1]; v[2] = t->v[2];
    if (!(t->flags & COPROC_PRIM3D_QUAD)) return 3;
    v[3] = (uint16_t)(v[0] >> 12 | (v[1] >> 12) << 4 | (v[2] >> 12) << 8);
    v[0] &= 0xFFFu; v[1] &= 0xFFFu; v[2] &= 0xFFFu;
    return 4;
}

static COPROC_NOINLINE uint8_t fb_mesh_ex(coproc_ctx_t *ctx, coproc_fb_op_mesh_t *o,
                          uint8_t scale_q4, int8_t color_shift, int8_t z_shift) {
    uint16_t vsz = 0, psz = 0, nsz = 0;
    const mesh_vert_t *verts = (const mesh_vert_t *)slot_ptr(ctx, o->vert_slot, &vsz);
    const mesh_prim_t *prims = (const mesh_prim_t *)slot_ptr(ctx, o->prim_slot, &psz);
    const int8_t *norms = (const int8_t *)slot_ptr(ctx, o->norm_slot, &nsz);
    if (!verts || !prims || (!norms && o->norm_slot != 0xFFu)) return COPROC_ERR_BAD_SLOT;
    uint16_t nv = (uint16_t)(vsz / sizeof(*verts)), np = (uint16_t)(psz / sizeof(*prims));
    if (!nv || o->prim_first >= np) return COPROC_ERR_NONE;
    np = (uint16_t)(np - o->prim_first);
    if (o->prim_count && o->prim_count < np) np = o->prim_count;
    COPROC_ADD_CYC(ctx, (uint32_t)nv * COPROC_CYC_FB_MESH_PER_VERT +
                   (uint32_t)np * COPROC_CYC_FB_MESH_PER_FACE);
    if (o->near_z < 1) o->near_z = 1;
    int32_t focal_x = o->aspect ? o->focal * 16 / o->aspect : o->focal;
    int32_t proj[5] = { focal_x, o->focal, o->half_w, o->half_h, o->near_z };

    /* Model axes, then origin and light, carried through roll/pitch/yaw and the camera. */
    cp_v3_t m[5];
    int32_t light[3];
    uint16_t ang[5] = { o->roll, o->pitch, o->yaw, o->cam_yaw, o->cam_pitch };
    uint16_t scale_q8 = (scale_q4 && scale_q4 != 16u) ? (uint16_t)((uint16_t)scale_q4 << 4) : 256u;
    mat3_build(m, light, (int32_t)o->x - o->cam_x, (int32_t)o->y - o->cam_y,
               (int32_t)o->z - o->cam_z, ang, o->lx, o->ly, o->lz, scale_q8);

    mesh_vtx_t *vt = (mesh_vtx_t *)cp_alloc(ctx, (size_t)nv * sizeof(*vt) +
                                            ((size_t)np + MESH_BUCKETS) * sizeof(uint16_t));
    if (!vt) return COPROC_ERR_ARENA_OOM;
    uint16_t *next = (uint16_t *)(vt + nv), *head = next + np;
    memset(head, 0xFF, MESH_BUCKETS * sizeof(uint16_t));
    int32_t zmm[2];
    mesh_proj_batch(m, verts, nv, (uint8_t)sizeof(*verts), proj, vt, zmm);
    int32_t zmin = zmm[0], zmax = zmm[1] < 0 ? 0 : zmm[1];
    uint8_t sh = 0;
    while (zmax > zmin && ((12 * (zmax - zmin)) >> sh) >= (int32_t)MESH_BUCKETS) sh++;
    uint8_t cull = (o->flags & COPROC_MESH_FLAG_CULL) ? 1u : 0u;
    int8_t eff_z = (z_shift >= 0 && ctx->fb_zbuf) ? z_shift : -1;
    prims += o->prim_first;
    /* Backwards, so equal depths (or NO_SORT) keep the list order. */
    for (uint16_t i = np; i-- > 0u;) {
        uint16_t v[4];
        unsigned n = mesh_corners(&prims[i], v);
        if (v[0] >= nv || v[1] >= nv || v[2] >= nv || (n == 4u && v[3] >= nv)) continue;
        const mesh_vtx_t *a = &vt[v[0]], *b = &vt[v[1]], *c = &vt[v[2]], *d = n == 4u ? &vt[v[3]] : c;
        /* Hidden faces go first; one that crosses the near plane is culled after clipping. */
        if (cull && a->z >= o->near_z && b->z >= o->near_z &&
            c->z >= o->near_z && d->z >= o->near_z && mesh_area(a, b, c) <= 0 &&
            (n == 3u || mesh_area(a, c, d) <= 0)) continue;
        uint16_t *h = head;
        if (!(o->flags & COPROC_MESH_FLAG_NO_SORT)) {   /* 12 x the mean depth */
            int32_t z = a->z + b->z + c->z;
            z = n == 3u ? 4 * z : 3 * (z + d->z);
            int32_t bi = (z - 12 * zmin) >> sh;
            if (bi < 0) bi = 0;
            if (bi >= (int32_t)MESH_BUCKETS) bi = (int32_t)MESH_BUCKETS - 1;
            h += bi;
        }
        next[i] = *h;
        *h = i;
    }
    for (uint16_t *h = next + np + MESH_BUCKETS; h-- > head;) {
        for (uint16_t i = *h; i != 0xFFFFu; i = next[i]) {
            const mesh_prim_t *t = &prims[i];
            uint8_t color = (uint8_t)(t->color + color_shift);
            uint32_t ni = ((uint32_t)o->prim_first + i) * 3u;
            if (norms && ni + 3u <= nsz) {
                const int8_t *n = norms + ni;
                int32_t d = n[0] * light[0] + n[1] * light[1] + n[2] * light[2];
                uint8_t lv = d > 0 ? (uint8_t)((d * o->shades) >> 21) : 0u;
                const uint8_t *lt = raster_light(ctx, COPROC_RASTER_LIGHT, lv);
                color = lt ? lt[color] : (uint8_t)(color + lv);
            }
            uint16_t v[4];
            const mesh_vtx_t *c[4];
            unsigned n = mesh_corners(t, v), in = 0;
            int32_t zsum = 0;
            for (unsigned k = 0; k < n; k++) {
                c[k] = &vt[v[k]];
                in += c[k]->z >= o->near_z;
                zsum += c[k]->z;
            }
            int depth = mesh_z_to_depth((n == 4u) ? (zsum >> 2) : (zsum / 3), eff_z);
            if (in == n) {
                if (n == 3u) fb_tri(ctx, &c[0]->sx, &c[1]->sx, &c[2]->sx, color, depth);
                else mesh_quad(ctx, c, color, cull, depth);
            } else if (in) {
                for (unsigned j = 2; j < n; j++)
                    clip_draw_tri3d(ctx, m, &verts[v[0]], &verts[v[j - 1u]], &verts[v[j]],
                                    proj, color, cull, depth);
            }
        }
    }
    cp_free(ctx, vt);
    return COPROC_ERR_NONE;
}

static uint8_t fb_mesh(coproc_ctx_t *ctx, coproc_fb_op_mesh_t *o) {
    return fb_mesh_ex(ctx, o, 0u, 0, -1);
}

static inline int32_t hf_floor_shr(int32_t v, uint8_t sh) {
    return v >= 0 ? (int32_t)((uint32_t)v >> sh) : -1 - (int32_t)((uint32_t)(~v) >> sh);
}

static COPROC_NOINLINE uint8_t fb_heightfield(coproc_ctx_t *ctx, const coproc_fb_op_heightfield_t *o) {
    uint16_t hsz = 0, asz = 0;
    const uint8_t *hmap = slot_ptr(ctx, o->height_slot, &hsz);
    if (!hmap) return COPROC_ERR_BAD_SLOT;
    const uint8_t *amap = NULL;
    if ((o->flags & COPROC_HF_FLAG_ATTR_SLOT) && o->attr_slot != 0xFFu) {
        amap = slot_ptr(ctx, o->attr_slot, &asz);
        if (!amap) return COPROC_ERR_BAD_SLOT;
    }
    if (o->cell_shift < 2u || o->cell_shift > 10u) return COPROC_ERR_BAD_LENGTH;
    int patch_mode = (o->flags & COPROC_HF_FLAG_PATCH_MODE) != 0u;
    uint16_t side_x, side_z;
    uint32_t map_w = 0, map_h = 0;
    if (patch_mode) {
        if (o->map_w_log2 >= 2u && o->map_w_log2 <= 25u) {
            side_x = o->map_w_log2;
            side_z = (o->map_h_log2 >= 2u && o->map_h_log2 <= 25u) ? o->map_h_log2 : side_x;
        } else {
            if (o->patch_radius < 1u || o->patch_radius > 12u) return COPROC_ERR_BAD_LENGTH;
            side_x = side_z = (uint16_t)(2u * o->patch_radius + 1u);
        }
        if ((uint32_t)side_x * side_z > hsz) return COPROC_ERR_BAD_LENGTH;
    } else {
        if (o->map_w_log2 < 3u || o->map_w_log2 > 8u ||
            o->map_h_log2 < 3u || o->map_h_log2 > 8u ||
            o->patch_radius < 1u || o->patch_radius > 12u) return COPROC_ERR_BAD_LENGTH;
        map_w = 1u << o->map_w_log2;
        map_h = 1u << o->map_h_log2;
        if (map_w * map_h > hsz) return COPROC_ERR_BAD_LENGTH;
        side_x = side_z = (uint16_t)(2u * o->patch_radius + 1u);
    }

    if (o->horizon_y >= 0) {
        if (o->sky_color != 0xFFu && o->horizon_y > 0)
            fb_rect(ctx, 0, 0, ctx->fb_w, (uint16_t)o->horizon_y, o->sky_color);
        if ((uint16_t)o->horizon_y < ctx->fb_h)
            fb_rect(ctx, 0, o->horizon_y, ctx->fb_w, (uint16_t)(ctx->fb_h - (uint16_t)o->horizon_y), o->base_color);
    }

    const coproc_fb_op_camera_3d_t *cam = &ctx->cam3d;
    int32_t near_z = cam->near_z < 1 ? 1 : cam->near_z;
    int32_t focal  = cam->focal ? cam->focal : 80;
    int32_t focal_x = cam->aspect ? focal * 16 / cam->aspect : focal;
    int pitch_px = (o->flags & COPROC_HF_FLAG_PITCH_PX) != 0u;
    int32_t half_h = (int32_t)cam->half_h + (pitch_px ? (int32_t)(int16_t)cam->cam_pitch : 0);
    int32_t proj[5] = { focal_x, focal, cam->half_w, half_h, near_z };
    uint16_t ang[5] = { 0u, 0u, 0u, cam->cam_yaw, pitch_px ? 0u : cam->cam_pitch };
    cp_v3_t m[5];
    mat3_build(m, NULL, 0, 0, 0, ang, 0, 0, 0, 256u);

    uint16_t nv = (uint16_t)(side_x * side_z);
    uint8_t *tmp = (uint8_t *)cp_alloc(ctx, (size_t)nv * (sizeof(mesh_vtx_t) + 6u + 1u));
    if (!tmp) return COPROC_ERR_ARENA_OOM;
    mesh_vtx_t *vt = (mesh_vtx_t *)tmp;
    int16_t *raw = (int16_t *)(vt + nv);
    uint8_t *hsamp = (uint8_t *)(raw + (size_t)nv * 3u);

    int32_t step = 1 << o->cell_shift;
    int32_t cam_ix = hf_floor_shr((int32_t)cam->cam_x - o->origin_x, o->cell_shift);
    int32_t cam_iz = hf_floor_shr((int32_t)cam->cam_z - o->origin_z, o->cell_shift);
    int32_t base_wx = patch_mode ? 0 : (cam_ix - (int32_t)o->patch_radius);
    int32_t base_wz = patch_mode ? 0 : (cam_iz - (int32_t)o->patch_radius);
    int32_t center_x = patch_mode ? (cam_ix < 0 ? 0 : cam_ix > (int32_t)side_x - 2 ? (int32_t)side_x - 2 : cam_ix) : (int32_t)o->patch_radius;
    int32_t center_z = patch_mode ? (cam_iz < 0 ? 0 : cam_iz > (int32_t)side_z - 2 ? (int32_t)side_z - 2 : cam_iz) : (int32_t)o->patch_radius;

    int wrap = (o->flags & COPROC_HF_FLAG_WRAP) != 0u;
    uint32_t hscale = o->height_scale ? o->height_scale : 4u;
    uint32_t idx = 0;
    for (uint16_t gz = 0; gz < side_z; gz++) {
        int32_t wz = base_wz + (int32_t)gz;
        int32_t dz = (wz * step) + o->origin_z - cam->cam_z;
        int32_t mz = wrap ? (int32_t)((uint32_t)wz & (map_h - 1u))
                          : (wz < 0 ? 0 : wz >= (int32_t)map_h ? (int32_t)map_h - 1 : wz);
        for (uint16_t gx = 0; gx < side_x; gx++, idx++) {
            int32_t wx = base_wx + (int32_t)gx;
            uint8_t h = patch_mode ? hmap[idx] :
                hmap[(uint32_t)mz * map_w + (uint32_t)(wrap ? ((uint32_t)wx & (map_w - 1u))
                     : (uint32_t)(wx < 0 ? 0 : wx >= (int32_t)map_w ? (int32_t)map_w - 1 : wx))];
            hsamp[idx] = h;
            raw[3u * idx + 0u] = (int16_t)((wx * step) + o->origin_x - cam->cam_x);
            raw[3u * idx + 1u] = (int16_t)((int32_t)((h * hscale) >> 2) - cam->cam_y);
            raw[3u * idx + 2u] = (int16_t)dz;
        }
    }

    int32_t zmm[2];
    mesh_proj_batch(m, raw, nv, 6u, proj, vt, zmm);
    uint16_t cx_n = (uint16_t)(side_x - 1u), cz_n = (uint16_t)(side_z - 1u);
    COPROC_ADD_CYC(ctx, (uint32_t)nv * COPROC_CYC_FB_HF_PER_VERT +
                   (uint32_t)cx_n * cz_n * COPROC_CYC_FB_HF_PER_CELL);

    uint8_t cull = (o->flags & COPROC_HF_FLAG_CULL_BACK) ? 1u : 0u;
    uint8_t facet_alt = (o->flags & COPROC_HF_FLAG_FACET_ALT) ? 1u : 0u;
    uint8_t quad_flat = ((o->flags & COPROC_HF_FLAG_QUAD_FLAT) && !facet_alt) ? 1u : 0u;
    int8_t eff_z = ((o->flags & COPROC_HF_FLAG_ZBUFFER) && ctx->fb_zbuf)
                   ? (int8_t)(cam->z_shift ? cam->z_shift : 3u) : -1;
    int32_t far_z = cam->far_z > 0 ? cam->far_z : 0;

    /* Exact topological far-to-near painter walk using 1-line index folding. */
    for (uint16_t kx = 0; kx < cx_n; kx++) {
        int32_t ix = (int32_t)kx < center_x ? (int32_t)kx : (int32_t)cx_n - 1 - ((int32_t)kx - center_x);
        int32_t wx = base_wx + ix;
        if (!patch_mode && !wrap && (wx < 0 || wx + 1 >= (int32_t)map_w)) continue;
        for (uint16_t kz = 0; kz < cz_n; kz++) {
            int32_t iz = (int32_t)kz < center_z ? (int32_t)kz : (int32_t)cz_n - 1 - ((int32_t)kz - center_z);
            int32_t wz = base_wz + iz;
            if (!patch_mode && !wrap && (wz < 0 || wz + 1 >= (int32_t)map_h)) continue;
            uint16_t i0 = (uint16_t)((uint32_t)iz * side_x + (uint32_t)ix);
            uint16_t ci[4] = { i0, (uint16_t)(i0 + 1u), (uint16_t)(i0 + side_x), (uint16_t)(i0 + side_x + 1u) };
            const mesh_vtx_t *c[4];
            unsigned in = 0, far_cnt = 0;
            uint8_t out_mask = 0x0Fu;
            int32_t zsum = 0;
            for (unsigned k = 0; k < 4u; k++) {
                c[k] = &vt[ci[k]];
                zsum += c[k]->z;
                if (c[k]->z >= near_z) in++;
                if (far_z && c[k]->z > far_z) far_cnt++;
                if (c[k]->sx >= ctx->clip_x0) out_mask &= ~1u;
                if (c[k]->sx <  ctx->clip_x1) out_mask &= ~2u;
                if (c[k]->sy >= ctx->clip_y0) out_mask &= ~4u;
                if (c[k]->sy <  ctx->clip_y1) out_mask &= ~8u;
            }
            if (!in || far_cnt == 4u || (in == 4u && out_mask)) continue;
            uint8_t col0;
            if (amap) {
                uint32_t aidx = patch_mode
                    ? ((uint32_t)iz * cx_n + (uint32_t)ix)
                    : (((uint32_t)wz & (map_h - 1u)) * map_w + ((uint32_t)wx & (map_w - 1u)));
                col0 = (aidx < asz) ? amap[aidx] : o->base_color;
            } else {
                uint32_t sum = (uint32_t)hsamp[ci[0]] + hsamp[ci[1]] + hsamp[ci[2]] + hsamp[ci[3]];
                uint32_t lv = (o->ramp_shift <= 10u) ? (sum >> o->ramp_shift) : 0u;
                if (lv > o->ramp_levels) lv = o->ramp_levels;
                col0 = (uint8_t)(o->base_color + lv);
            }
            uint8_t col1 = facet_alt ? (uint8_t)(col0 + 1u) : col0;
            int depth = mesh_z_to_depth(zsum >> 2, eff_z);
            if (in == 4u) {
                if (quad_flat) {
                    const mesh_vtx_t *qv[4] = { c[0], c[2], c[3], c[1] };
                    if (!cull || mesh_area(c[0], c[2], c[1]) > 0 || mesh_area(c[1], c[2], c[3]) > 0)
                        mesh_quad(ctx, qv, col0, cull, depth);
                } else {
                    mesh_tri_z(ctx, c[0], c[2], c[1], col0, cull, depth);
                    mesh_tri_z(ctx, c[1], c[2], c[3], col1, cull, depth);
                }
            } else {
                clip_draw_tri3d(ctx, m, &raw[3u * ci[0]], &raw[3u * ci[2]], &raw[3u * ci[1]],
                                proj, col0, cull, depth);
                clip_draw_tri3d(ctx, m, &raw[3u * ci[1]], &raw[3u * ci[2]], &raw[3u * ci[3]],
                                proj, col1, cull, depth);
            }
        }
    }
    cp_free(ctx, tmp);
    return COPROC_ERR_NONE;
}

static COPROC_NOINLINE uint8_t fb_mesh_batch(coproc_ctx_t *ctx, const coproc_fb_op_mesh_batch_t *b,
                             const uint8_t *inst_bytes) {
    uint8_t n = b->count;
    if (!n || n > 64u) return COPROC_ERR_BAD_LENGTH;
    const coproc_fb_op_camera_3d_t *cam = &ctx->cam3d;
    int32_t cy = cos_q14(cam->cam_yaw), sy = sin_q14(cam->cam_yaw);
    int32_t cp = cos_q14(cam->cam_pitch), sp = sin_q14(cam->cam_pitch);
    int32_t cz[64];
    uint8_t order[64];
    uint8_t vis = 0;
    int32_t far_z = cam->far_z > 0 ? cam->far_z : 0;
    for (uint8_t i = 0; i < n; i++) {
        coproc_mesh_inst_t inst;
        memcpy(&inst, inst_bytes + (size_t)i * sizeof(inst), sizeof(inst));
        int32_t dx = (int32_t)inst.x - cam->cam_x;
        int32_t dy = (int32_t)inst.y - cam->cam_y;
        int32_t dz = (int32_t)inst.z - cam->cam_z;
        rot2_q14(&dx, &dz, cy, sy);
        rot2_q14(&dy, &dz, cp, sp);
        if (far_z && dz > far_z) continue;
        cz[vis] = dz;
        order[vis++] = i;
    }
    COPROC_ADD_CYC(ctx, (uint32_t)n * COPROC_CYC_FB_MESH_BATCH_INST);
    if (!(b->flags & COPROC_MB_FLAG_NO_SORT)) {
        for (uint8_t i = 1; i < vis; i++) {
            int32_t kz = cz[i]; uint8_t ko = order[i];
            int j = (int)i - 1;
            while (j >= 0 && cz[j] < kz) { cz[j + 1] = cz[j]; order[j + 1] = order[j]; j--; }
            cz[j + 1] = kz; order[j + 1] = ko;
        }
    }
    int8_t z_shift = ((b->flags & COPROC_MB_FLAG_ZBUFFER) && ctx->fb_zbuf)
                     ? (int8_t)(cam->z_shift ? cam->z_shift : 3u) : -1;
    coproc_fb_op_mesh_t mo;
    mo.op = COPROC_FB_OP_MESH;
    memcpy(&mo.shades, &cam->shades, 5u);
    memcpy(&mo.cam_x, &cam->cam_x, 18u);
    if (!mo.focal) mo.focal = 80;
    for (uint8_t k = 0; k < vis; k++) {
        coproc_mesh_inst_t inst;
        memcpy(&inst, inst_bytes + (size_t)order[k] * sizeof(inst), sizeof(inst));
        memcpy(&mo.vert_slot, &inst.vert_slot, 4u);
        memcpy(&mo.x, &inst.x, 6u);
        mo.yaw        = (uint16_t)((uint16_t)inst.yaw << 8);
        mo.pitch      = (uint16_t)((uint16_t)inst.pitch << 8);
        mo.roll       = (uint16_t)((uint16_t)inst.roll << 8);
        mo.prim_first = inst.prim_first;
        mo.prim_count = inst.prim_count;
        uint8_t err = fb_mesh_ex(ctx, &mo, inst.scale_q4, inst.color_shift, z_shift);
        if (err) return err;
    }
    return COPROC_ERR_NONE;
}
#endif /* !CONFIG_ESPTOOLPY_FLASHSIZE_1MB */

static int raster_clip_column(const coproc_ctx_t *ctx, uint8_t flags, int16_t x,
                              int32_t *y0, int32_t *y1) {
    if (x < ctx->clip_x0 || x >= ctx->clip_x1) return 0;
    if (*y0 < ctx->clip_y0) *y0 = ctx->clip_y0;
    if (*y1 > ctx->clip_y1) *y1 = ctx->clip_y1;
    if ((flags & COPROC_RASTER_COLCLIP) && ctx->col_clip) {
        int32_t t = ctx->col_clip[2u * (uint16_t)x], b = ctx->col_clip[2u * (uint16_t)x + 1u];
        if (*y0 < t) *y0 = t;
        if (*y1 > b) *y1 = b;
    }
    return *y0 < *y1;
}

static inline void raster_put(coproc_ctx_t *ctx, int16_t x, int16_t y, uint8_t c) {
    if (ctx->blend_mode == COPROC_BLEND_REPLACE && !fb_is_2bpp(ctx) && !fb_is_4bpp(ctx)) {
        ctx->fb_pixels[(uint32_t)y * ctx->fb_w + (uint32_t)x] = c;
        return;
    }
    fb_put(ctx, x, y, c);
}

static void raster_mark_rows(coproc_ctx_t *ctx, int32_t y0, int32_t y1) {
    for (int32_t y = y0; y < y1; y++) fb_mark_dirty(ctx, (int16_t)y);
}

static void raster_col_clip(coproc_ctx_t *ctx, const coproc_fb_op_col_clip_t *op,
                            const uint8_t *data) {
    if (!raster_col_clip_alloc(ctx)) return;
    for (uint16_t i = 0; i < op->count; i++) {
        uint32_t x = (uint32_t)op->x0 + i;
        if (x >= ctx->fb_w) break;
        int16_t *c = ctx->col_clip + 2u * x;
        if (op->mode == COPROC_COLCLIP_OPEN) {
            c[0] = 0; c[1] = (int16_t)ctx->fb_h;
            continue;
        }
        coproc_colclip_range_t r; memcpy(&r, data + (size_t)i * sizeof(r), sizeof(r));
        if (op->mode == COPROC_COLCLIP_SET) {
            c[0] = r.top; c[1] = r.bottom;
        } else if (op->mode == COPROC_COLCLIP_INTERSECT) {
            if (r.top > c[0]) c[0] = r.top;
            if (r.bottom < c[1]) c[1] = r.bottom;
        }
    }
}

static void raster_tex_columns(coproc_ctx_t *ctx, const coproc_fb_op_tex_columns_t *op,
                               const uint8_t *data) {
    uint16_t tsz = 0;
    const uint8_t *tex = slot_ptr(ctx, op->tex_slot, &tsz);
    if (!tex || op->log2_h > 8u) return;
    uint32_t h = 1u << op->log2_h, hmask = h - 1u;
#ifdef UN_COPROC_XTENSA_ASM
    int fast8 = (fb_is_8bpp_replace(ctx) && ctx->fb_w <= 1023u && ctx->fb_h <= 511u);
    uint32_t pk_base = ((uint32_t)ctx->fb_w << 9) | (hmask << 19) |
                       ((op->flags & COPROC_RASTER_TRANSPARENT) ? (1u << 27) : 0u);
#endif
    for (uint16_t i = 0; i < op->count; i++) {
        coproc_tex_column_t c; memcpy(&c, data + (size_t)i * sizeof(c), sizeof(c));
        uint32_t base = (uint32_t)c.col << op->log2_h;
        if (base + h > tsz) continue;
        int32_t y0 = c.y0, y1 = c.y1;
        if (!raster_clip_column(ctx, op->flags, c.x, &y0, &y1)) continue;
        const uint8_t *src = tex + base;
        const uint8_t *lt = raster_light(ctx, op->flags, c.light);
        uint32_t v = (uint32_t)((int64_t)c.v0 + (int64_t)(y0 - c.y0) * c.dv);
        raster_mark_rows(ctx, y0, y1);
#ifdef UN_COPROC_XTENSA_ASM
        if (fast8) {
            un_asm_raster_tex_col(ctx->fb_pixels + (uint32_t)y0 * ctx->fb_w + (uint32_t)c.x,
                                  src, lt, v, (uint32_t)c.dv, (uint32_t)(y1 - y0) | pk_base);
            continue;
        }
#endif
        for (int32_t y = y0; y < y1; y++, v += (uint32_t)c.dv) {
            uint8_t px = src[(v >> 16) & hmask];
            if ((op->flags & COPROC_RASTER_TRANSPARENT) && px == 0u) continue;
            raster_put(ctx, c.x, (int16_t)y, lt ? lt[px] : px);
        }
    }
}

static void raster_tex_spans(coproc_ctx_t *ctx, const coproc_fb_op_tex_spans_t *op,
                             const uint8_t *data) {
    uint16_t tsz = 0;
    const uint8_t *tex = slot_ptr(ctx, op->tex_slot, &tsz);
    if (!tex || op->log2_w > 8u || op->log2_h > 8u) return;
    if (((uint32_t)1u << (op->log2_w + op->log2_h)) > tsz) return;
    uint32_t wmask = (1u << op->log2_w) - 1u, hmask = (1u << op->log2_h) - 1u;
    int colclip = (op->flags & COPROC_RASTER_COLCLIP) && ctx->col_clip;
#ifdef UN_COPROC_XTENSA_ASM
    int fast8 = (!colclip && fb_is_8bpp_replace(ctx));
    uint32_t cft_base = ((uint32_t)op->log2_w << 16) |
                        ((op->flags & COPROC_RASTER_TRANSPARENT) ? (1u << 24) : 0u);
    uint32_t masks = wmask | (hmask << 16);
#endif
    for (uint16_t i = 0; i < op->count; i++) {
        coproc_tex_span_t s; memcpy(&s, data + (size_t)i * sizeof(s), sizeof(s));
        if (s.y < ctx->clip_y0 || s.y >= ctx->clip_y1) continue;
        int32_t x0 = s.x0 < ctx->clip_x0 ? ctx->clip_x0 : s.x0;
        int32_t x1 = s.x1 > ctx->clip_x1 ? ctx->clip_x1 : s.x1;
        if (x0 >= x1) continue;
        const uint8_t *lt = raster_light(ctx, op->flags, s.light);
        uint32_t u = (uint32_t)((int64_t)s.u0 + (int64_t)(x0 - s.x0) * s.du);
        uint32_t v = (uint32_t)((int64_t)s.v0 + (int64_t)(x0 - s.x0) * s.dv);
        fb_mark_dirty(ctx, s.y);
#ifdef UN_COPROC_XTENSA_ASM
        if (fast8) {
            uint32_t uvs[4] = { u, (uint32_t)s.du, v, (uint32_t)s.dv };
            un_asm_raster_tex_span(ctx->fb_pixels + (uint32_t)s.y * ctx->fb_w + (uint32_t)x0,
                                   tex, lt, uvs, (uint32_t)(x1 - x0) | cft_base, masks);
            continue;
        }
#endif
        for (int32_t x = x0; x < x1; x++, u += (uint32_t)s.du, v += (uint32_t)s.dv) {
            if (colclip && (s.y < ctx->col_clip[2u * (uint32_t)x] ||
                            s.y >= ctx->col_clip[2u * (uint32_t)x + 1u])) continue;
            uint8_t px = tex[(((v >> 16) & hmask) << op->log2_w) | ((u >> 16) & wmask)];
            if ((op->flags & COPROC_RASTER_TRANSPARENT) && px == 0u) continue;
            raster_put(ctx, (int16_t)x, s.y, lt ? lt[px] : px);
        }
    }
}

typedef struct coproc_rl_state_s {
    coproc_raster_layer_t layers[6];
    uint8_t               bg_color;
    uint8_t               split_x;
    uint8_t               split_col_l0;
    uint8_t               pad;
    uint8_t               row_col[256];
    uint8_t               row_prio[256];
    uint8_t               row_hit[256];
} coproc_rl_state_t;

static inline uint16_t rl_pair6_mask(uint8_t m) {
    uint16_t o = 0u;
    if (m & 0x01u) o |= (uint16_t)((m >> 1) & 0x1Fu);
    if (m & 0x02u) o |= (uint16_t)(((m >> 2) & 0x0Fu) << 5);
    if (m & 0x04u) o |= (uint16_t)(((m >> 3) & 0x07u) << 9);
    if (m & 0x08u) o |= (uint16_t)(((m >> 4) & 0x03u) << 12);
    if ((m & 0x30u) == 0x30u) o |= 0x4000u;
    return o;
}

static void rl_composite_span(coproc_ctx_t *ctx, coproc_rl_state_t *st,
                              const coproc_raster_layer_t *lays, uint8_t lc,
                              uint16_t y, uint16_t x0, uint16_t x1,
                              uint8_t bg_color, uint8_t split_x, uint8_t split_col_l0,
                              int diff_dirty, uint16_t *overlap) {
    uint16_t fb_w = ctx->fb_w;
    if (y >= ctx->fb_h) return;
    if (x1 > fb_w) x1 = fb_w;
    if (x0 >= x1) return;
    uint16_t w = (uint16_t)(x1 - x0);
    if (w > 256u) w = 256u;

    uint8_t *row_col  = st->row_col;
    uint8_t *row_prio = st->row_prio;
    uint8_t *row_hit  = st->row_hit;
    memset(row_col, bg_color, w);
    memset(row_prio, 0, w);
    memset(row_hit, 0, w);

    for (uint8_t li = 0u; li < lc; li++) {
        const coproc_raster_layer_t *lay = &lays[li];
        if (lay->bits_lo == 0u && lay->bits_hi == 0u) continue;
        uint8_t blen = lay->bit_len;
        if (blen == 0u) continue;
        if (blen > 40u) blen = 40u;
        uint8_t scale = (uint8_t)(lay->scale_copies & 0x0Fu);
        if (scale == 0u) scale = 1u;
        uint8_t copies = (uint8_t)(1u + ((lay->scale_copies >> 4) & 3u));
        uint8_t prio1 = (uint8_t)(((lay->prio_id >> 4) & 7u) + 1u);
        uint8_t cid = (uint8_t)(lay->prio_id & 7u);
        uint8_t id_bit = ((lay->flags & COPROC_RL_LAYER_COLLIDE) && cid < 6u)
                       ? (uint8_t)(1u << cid) : 0u;
        int reflect = (lay->flags & COPROC_RL_LAYER_REFLECT) != 0u;
        int wrap_x = (lay->flags & COPROC_RL_LAYER_WRAP_X) != 0u;
        int use_split = (li == 0u && split_x != 0u);

        for (uint8_t cp = 0u; cp < copies; cp++) {
            uint32_t cx = (uint32_t)lay->x + (uint32_t)cp * lay->copy_stride;
            for (uint8_t bi = 0u; bi < blen; bi++) {
                uint8_t bit_idx = reflect ? bi : (uint8_t)(blen - 1u - bi);
                uint8_t on = (bit_idx < 32u)
                           ? (uint8_t)((lay->bits_lo >> bit_idx) & 1u)
                           : (uint8_t)((lay->bits_hi >> (bit_idx - 32u)) & 1u);
                if (!on) continue;
                uint32_t base_px = cx + (uint32_t)bi * scale;
                for (uint8_t s = 0u; s < scale; s++) {
                    uint32_t px = base_px + s;
                    if (wrap_x) {
                        while (px >= fb_w) px -= fb_w;
                    } else if (px >= x1) {
                        break;
                    }
                    if (px >= x0 && px < x1) {
                        uint16_t idx = (uint16_t)(px - x0);
                        row_hit[idx] |= id_bit;
                        if (prio1 > row_prio[idx]) {
                            row_prio[idx] = prio1;
                            row_col[idx] = (use_split && px >= split_x) ? split_col_l0 : lay->color;
                        }
                    }
                }
            }
        }
    }

    int changed = 0;
    uint16_t ov = *overlap;
    if (fb_is_4bpp(ctx)) {
        uint8_t *dst = ctx->fb_pixels + (uint32_t)y * ctx->fb_row_stride;
        for (uint16_t idx = 0u; idx < w; idx++) {
            uint8_t h = row_hit[idx];
            if (h & (uint8_t)(h - 1u)) ov |= rl_pair6_mask(h);
            uint16_t px = (uint16_t)(x0 + idx);
            uint8_t c = (uint8_t)(row_col[idx] & 0x0Fu);
            uint8_t *bp = &dst[px >> 1];
            uint8_t old = *bp;
            uint8_t nv = (px & 1u) ? (uint8_t)((old & 0xF0u) | c)
                                   : (uint8_t)((old & 0x0Fu) | (uint8_t)(c << 4));
            if (nv != old) { *bp = nv; changed = 1; }
        }
    } else if (!fb_is_2bpp(ctx)) {
        uint8_t *dst = ctx->fb_pixels + (uint32_t)y * fb_w;
        for (uint16_t idx = 0u; idx < w; idx++) {
            uint8_t h = row_hit[idx];
            if (h & (uint8_t)(h - 1u)) ov |= rl_pair6_mask(h);
            uint16_t px = (uint16_t)(x0 + idx);
            if (dst[px] != row_col[idx]) { dst[px] = row_col[idx]; changed = 1; }
        }
    } else {
        for (uint16_t idx = 0u; idx < w; idx++) {
            uint8_t h = row_hit[idx];
            if (h & (uint8_t)(h - 1u)) ov |= rl_pair6_mask(h);
            fb_put(ctx, (int16_t)(x0 + idx), (int16_t)y, row_col[idx]);
            changed = 1;
        }
    }
    *overlap = ov;
    if (changed || !diff_dirty) fb_mark_dirty(ctx, (int16_t)y);
}

static void raster_layers_exec(coproc_ctx_t *ctx, const coproc_fb_op_raster_layers_t *rl) {
    if (!ctx || !ctx->fb_pixels || !ctx->fb_w || !ctx->fb_h) return;
    uint16_t bsz = 0u;
    const uint8_t *batch = slot_ptr(ctx, rl->batch_slot, &bsz);
    if (!batch || rl->batch_off > bsz) return;

    if (!ctx->rl) {
        ctx->rl = (coproc_rl_state_t *)cp_alloc(ctx, sizeof(coproc_rl_state_t));
        if (!ctx->rl) return;
        memset(ctx->rl, 0, sizeof(*ctx->rl));
    }
    coproc_rl_state_t *st = ctx->rl;

    uint16_t overlap = 0u;
    uint8_t *ov_ptr = NULL;
    if (rl->overlap_slot != 0xFFu) {
        uint16_t osz = 0u;
        uint8_t *obase = slot_ptr(ctx, rl->overlap_slot, &osz);
        if (obase && (uint32_t)rl->overlap_off + 2u <= osz) {
            ov_ptr = obase + rl->overlap_off;
            if (!(rl->flags & COPROC_RL_OP_CLEAR_OVERLAP)) {
                memcpy(&overlap, ov_ptr, 2u);
            }
        }
    }

    int diff_dirty = (rl->flags & COPROC_RL_OP_DIFF_DIRTY) != 0u;

    if (rl->flags & COPROC_RL_OP_COPPERLIST) {
        if (rl->flags & COPROC_RL_OP_RESET_STATE) {
            memset(st->layers, 0, sizeof(st->layers));
            for (uint8_t i = 0u; i < 6u; i++) st->layers[i].prio_id = i;
            st->bg_color = 0u; st->split_x = 0u; st->split_col_l0 = 0u;
        }
        uint32_t off = rl->batch_off;
        uint32_t end = (uint32_t)rl->batch_off + rl->span_count;
        if (end > bsz) end = bsz;
        uint16_t stride = (fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) ? ctx->fb_row_stride : ctx->fb_w;
        while (off + 4u <= end) {
            uint8_t cop = batch[off];
            uint8_t a1  = batch[off + 1u];
            uint8_t a2  = batch[off + 2u];
            uint8_t a3  = batch[off + 3u];
            off += 4u;
            switch (cop) {
                case COPROC_RLC_SET_BG:
                    st->bg_color = a1;
                    st->split_x = a2;
                    st->split_col_l0 = a3;
                    break;
                case COPROC_RLC_SET_LAYER:
                    if (a1 < 6u) {
                        st->layers[a1].color = a2;
                        st->layers[a1].prio_id = (uint8_t)((a3 & 0x70u) | a1);
                        st->layers[a1].flags = (uint8_t)(a3 & 0x07u);
                    }
                    break;
                case COPROC_RLC_SET_GEOM:
                    if (a1 < 6u) {
                        st->layers[a1].x = a2;
                        st->layers[a1].bit_len = a3;
                    }
                    break;
                case COPROC_RLC_SET_SCALE:
                    if (a1 < 6u) {
                        st->layers[a1].scale_copies = a2;
                        st->layers[a1].copy_stride = a3;
                    }
                    break;
                case COPROC_RLC_SET_BITS8:
                    if (a1 < 6u) {
                        st->layers[a1].bits_lo = a2;
                        st->layers[a1].bits_hi = 0u;
                    }
                    break;
                case COPROC_RLC_SET_BITS40:
                    if (off + 4u > end) { off = end; break; }
                    if (a1 < 6u) {
                        uint32_t blo = 0u;
                        memcpy(&blo, batch + off, 4u);
                        st->layers[a1].bits_lo = blo;
                        st->layers[a1].bits_hi = a2;
                    }
                    off += 4u;
                    break;
                case COPROC_RLC_SET_COLOR:
                    if (a1 < 6u) st->layers[a1].color = a2;
                    break;
                case COPROC_RLC_SET_X:
                    if (a1 < 6u) st->layers[a1].x = a2;
                    break;
                case COPROC_RLC_SET_PRIO:
                    if (a1 < 6u) {
                        st->layers[a1].prio_id = (uint8_t)(((a2 & 7u) << 4) | a1);
                        st->layers[a1].flags = a3;
                    }
                    break;
                case COPROC_RLC_DRAW_SPAN:
                    rl_composite_span(ctx, st, st->layers, 6u, a1, a2, a3,
                                      st->bg_color, st->split_x, st->split_col_l0,
                                      diff_dirty, &overlap);
                    break;
                case COPROC_RLC_DRAW_ROWS: {
                    uint16_t y0 = a1;
                    uint16_t cnt = a2;
                    if (y0 >= ctx->fb_h || cnt == 0u) break;
                    if (y0 + cnt > ctx->fb_h) cnt = (uint16_t)(ctx->fb_h - y0);
                    if (a3 & 1u) {
                        /* Fast blank black rows */
                        for (uint16_t r = 0u; r < cnt; r++) {
                            uint16_t yy = (uint16_t)(y0 + r);
                            uint8_t *dst = ctx->fb_pixels + (uint32_t)yy * stride;
                            int changed = 0;
                            if (diff_dirty) {
                                for (uint16_t i = 0u; i < stride; i++) {
                                    if (dst[i] != 0u) { changed = 1; break; }
                                }
                            } else {
                                changed = 1;
                            }
                            if (changed) {
                                memset(dst, 0, stride);
                                fb_mark_dirty(ctx, (int16_t)yy);
                            }
                        }
                    } else {
                        /* Composite row y0 once, then fast-copy to y0+1..y0+cnt-1 */
                        rl_composite_span(ctx, st, st->layers, 6u, y0, 0u, ctx->fb_w,
                                          st->bg_color, st->split_x, st->split_col_l0,
                                          diff_dirty, &overlap);
                        if (cnt > 1u && !fb_is_2bpp(ctx)) {
                            const uint8_t *src = ctx->fb_pixels + (uint32_t)y0 * stride;
                            for (uint16_t r = 1u; r < cnt; r++) {
                                uint16_t yy = (uint16_t)(y0 + r);
                                uint8_t *dst = ctx->fb_pixels + (uint32_t)yy * stride;
                                if (!diff_dirty || memcmp(dst, src, stride) != 0) {
                                    memcpy(dst, src, stride);
                                    fb_mark_dirty(ctx, (int16_t)yy);
                                }
                            }
                        } else if (cnt > 1u) {
                            for (uint16_t r = 1u; r < cnt; r++) {
                                rl_composite_span(ctx, st, st->layers, 6u, (uint16_t)(y0 + r),
                                                  0u, ctx->fb_w, st->bg_color, st->split_x,
                                                  st->split_col_l0, diff_dirty, &overlap);
                            }
                        }
                    }
                    break;
                }
                case COPROC_RLC_CLEAR_OV:
                    overlap = 0u;
                    break;
                default:
                    break;
            }
        }
        if (ov_ptr) memcpy(ov_ptr, &overlap, 2u);
        return;
    }

    uint32_t off = rl->batch_off;
    coproc_raster_layer_t tmp_lays[6];
    for (uint16_t si = 0u; si < rl->span_count; si++) {
        if (off + sizeof(coproc_raster_span_hdr_t) > bsz) break;
        coproc_raster_span_hdr_t sh;
        memcpy(&sh, batch + off, sizeof(sh));
        off += (uint32_t)sizeof(sh);
        uint32_t lbytes = (uint32_t)sh.layer_count * (uint32_t)sizeof(coproc_raster_layer_t);
        if (off + lbytes > bsz) break;
        const uint8_t *lptr = batch + off;
        off += lbytes;
        uint8_t lc = (sh.layer_count > 6u) ? 6u : sh.layer_count;
        for (uint8_t li = 0u; li < lc; li++) {
            memcpy(&tmp_lays[li], lptr + (uint32_t)li * sizeof(coproc_raster_layer_t), sizeof(coproc_raster_layer_t));
        }
        rl_composite_span(ctx, st, tmp_lays, lc, sh.y, sh.x0, sh.x1,
                          sh.bg_color, 0u, 0u, diff_dirty, &overlap);
    }

    if (ov_ptr) memcpy(ov_ptr, &overlap, 2u);
}

static void fb_tilemap_4bpp(coproc_ctx_t *ctx, const uint8_t *mp, uint16_t msz,
                            const uint8_t *sh, uint16_t ssz,
                            const coproc_fb_op_tilemap_4bpp_t *tm) {
    if (!ctx->fb_pixels || !tm->map_w || !tm->map_h) return;
    if (tm->map_off >= msz || tm->sheet_off >= ssz) return;
    const uint8_t *map_base = mp + tm->map_off;
    uint16_t map_avail = (uint16_t)(msz - tm->map_off);
    const uint8_t *sh_base = sh + tm->sheet_off;
    uint16_t sh_avail = (uint16_t)(ssz - tm->sheet_off);

    uint16_t y0 = tm->dst_y;
    if (y0 >= ctx->fb_h) return;
    uint16_t y1 = tm->view_h ? (uint16_t)(y0 + tm->view_h) : ctx->fb_h;
    if (y1 > ctx->fb_h) y1 = ctx->fb_h;
    if (y0 < (uint16_t)ctx->clip_y0) y0 = (uint16_t)ctx->clip_y0;
    if (y1 > (uint16_t)ctx->clip_y1) y1 = (uint16_t)ctx->clip_y1;
    if (y0 >= y1) return;

    int16_t x0 = ctx->clip_x0 < 0 ? 0 : ctx->clip_x0;
    int16_t x1 = ctx->clip_x1 > (int16_t)ctx->fb_w ? (int16_t)ctx->fb_w : ctx->clip_x1;
    if (x0 >= x1) return;

    int32_t mw_px = (int32_t)tm->map_w * 8;
    int32_t mh_px = (int32_t)tm->map_h * 8;
    uint8_t transp = (tm->flags & COPROC_TM4_TRANSPARENT) != 0u;
    uint8_t wrap_x = (tm->flags & COPROC_TM4_WRAP_X) != 0u;
    uint8_t wrap_y = (tm->flags & COPROC_TM4_WRAP_Y) != 0u;
    uint8_t skip0  = (tm->flags & COPROC_TM4_TILE0_SKIP) != 0u;
    int fast4 = fb_is_4bpp(ctx) && ctx->blend_mode == COPROC_BLEND_REPLACE;

    /* Precompute scanline-invariant X start once per frame (eliminates per-tile %). */
    int16_t row_px0 = x0;
    int32_t row_wx0 = (int32_t)x0 + (int32_t)tm->scroll_x;
    if (wrap_x) {
        row_wx0 %= mw_px;
        if (row_wx0 < 0) row_wx0 += mw_px;
    } else if (row_wx0 < 0) {
        int32_t adv = -row_wx0;
        if ((int32_t)row_px0 + adv >= (int32_t)x1) return;
        row_px0 = (int16_t)(row_px0 + adv);
        row_wx0 = 0;
    } else if (row_wx0 >= mw_px) {
        return;
    }

    for (uint16_t py = y0; py < y1; py++) {
        int32_t wy = (int32_t)(py - tm->dst_y) + (int32_t)tm->scroll_y;
        if (wrap_y) {
            wy %= mh_px;
            if (wy < 0) wy += mh_px;
        } else if (wy < 0 || wy >= mh_px) {
            continue;
        }
        uint16_t ty = (uint16_t)(wy >> 3);
        uint8_t  iy = (uint8_t)(wy & 7);
        uint32_t row_mi = (uint32_t)ty * tm->map_w;
        if (row_mi >= map_avail) continue;

        uint8_t *dst_row = fast4 ? (ctx->fb_pixels + (uint32_t)py * ctx->fb_row_stride) : NULL;
        uint8_t row_touched = 0u;

        int16_t px = row_px0;
        int32_t wx = row_wx0;
        while (px < x1) {
            if (!wrap_x && wx >= mw_px) break;

            uint16_t tx = (uint16_t)(wx >> 3);
            uint8_t  ix = (uint8_t)(wx & 7);
            uint8_t  run = (uint8_t)(8u - ix);
            if (px + (int16_t)run > x1) run = (uint8_t)(x1 - px);

            if (row_mi + tx < map_avail) {
                uint8_t tid = map_base[row_mi + tx];
                if (!skip0 || tid != 0u) {
                    uint32_t toff = (uint32_t)tid * 32u + (uint32_t)iy * 4u;
                    if (toff + 4u <= sh_avail) {
                        const uint8_t *trow = sh_base + toff;
                        if (fast4) {
#ifdef UN_COPROC_XTENSA_ASM
                            if (un_asm_fb_tilemap_4bpp_row(dst_row, trow, ix, (uint32_t)px, run, transp))
                                row_touched = 1u;
#else
                            for (uint8_t k = 0; k < run; k++) {
                                uint8_t sx = (uint8_t)(ix + k);
                                uint8_t tb = trow[sx >> 1];
                                uint8_t c  = (sx & 1u) ? (uint8_t)(tb & 0x0Fu) : (uint8_t)(tb >> 4);
                                if (transp && c == 0u) continue;
                                int16_t dx = (int16_t)(px + k);
                                uint16_t bi = (uint16_t)((uint16_t)dx >> 1);
                                if (dx & 1) dst_row[bi] = (uint8_t)((dst_row[bi] & 0xF0u) | c);
                                else        dst_row[bi] = (uint8_t)((dst_row[bi] & 0x0Fu) | (uint8_t)(c << 4));
                                row_touched = 1u;
                            }
#endif
                        } else {
                            for (uint8_t k = 0; k < run; k++) {
                                uint8_t sx = (uint8_t)(ix + k);
                                uint8_t tb = trow[sx >> 1];
                                uint8_t c  = (sx & 1u) ? (uint8_t)(tb & 0x0Fu) : (uint8_t)(tb >> 4);
                                if (transp && c == 0u) continue;
                                fb_put(ctx, (int16_t)(px + k), (int16_t)py, c);
                            }
                        }
                    }
                }
            }
            px = (int16_t)(px + run);
            wx += run;
            if (wrap_x && wx >= mw_px) wx -= mw_px;
        }
        if (row_touched) fb_mark_dirty(ctx, (int16_t)py);
    }
}

#ifdef UN_COPROC_XTENSA_ASM
static inline uint8_t bmscale_sample_px(const uint8_t *srow, uint8_t fmt,
                                        uint16_t plane_sz, int lsb_first, uint16_t sx) {
    return un_asm_bmscale_sample_px(srow, (uint32_t)fmt | ((uint32_t)(lsb_first ? 1u : 0u) << 8),
                                    plane_sz, sx);
}
#else
static inline uint8_t bmscale_sample_px(const uint8_t *srow, uint8_t fmt,
                                        uint16_t plane_sz, int lsb_first, uint16_t sx) {
    if (fmt == COPROC_BMSCALE_FMT_1BPP) {
        uint8_t b = srow[sx >> 3];
        uint8_t bit = lsb_first ? (uint8_t)(sx & 7u) : (uint8_t)(7u - (sx & 7u));
        return (uint8_t)((b >> bit) & 1u);
    } else if (fmt == COPROC_BMSCALE_FMT_2BPP_CHUNKY) {
        uint8_t b = srow[sx >> 2];
        uint8_t sh = lsb_first ? (uint8_t)((sx & 3u) << 1) : (uint8_t)(6u - ((sx & 3u) << 1));
        return (uint8_t)((b >> sh) & 3u);
    } else if (fmt == COPROC_BMSCALE_FMT_2BPP_PLANAR) {
        uint16_t bx = (uint16_t)(sx >> 3);
        uint8_t bit = lsb_first ? (uint8_t)(sx & 7u) : (uint8_t)(7u - (sx & 7u));
        uint8_t p0 = (bx < plane_sz) ? (uint8_t)((srow[bx] >> bit) & 1u) : 0u;
        uint8_t p1 = (bx < plane_sz) ? (uint8_t)((srow[plane_sz + bx] >> bit) & 1u) : 0u;
        return (uint8_t)(p0 | (p1 << 1));
    } else {
        uint8_t b = srow[sx >> 1];
        return ((sx & 1u) ^ (lsb_first ? 1u : 0u))
             ? (uint8_t)(b & 0x0Fu) : (uint8_t)(b >> 4);
    }
}
#endif

/* Nearest-neighbor or 2x1 AA/subpixel scaled 1bpp / 2bpp / 4bpp bitmap blit.
 * Honors optional per-scanline COPROC_FB_OP_SCANLINE_CTL overrides and uses fast
 * row memcpy duplication when dst_h > src_h (e.g. 64x32 -> 160x192 CHIP-8/StudioII). */
static void fb_bitmap_scale(coproc_ctx_t *ctx, const coproc_fb_op_bitmap_scale_t *bm) {
    if (!ctx->fb_pixels || bm->src_w == 0u || bm->src_h == 0u ||
        bm->dst_w == 0u || bm->dst_h == 0u) return;
    uint16_t ssz = 0u;
    const uint8_t *src = slot_ptr(ctx, bm->src_slot, &ssz);
    if (!src) return;

    uint8_t fmt = bm->fmt;
    uint16_t stride = bm->src_stride;
    if (stride == 0u) {
        if (fmt == COPROC_BMSCALE_FMT_1BPP)             stride = (uint16_t)((bm->src_w + 7u) >> 3);
        else if (fmt == COPROC_BMSCALE_FMT_2BPP_CHUNKY) stride = (uint16_t)((bm->src_w + 3u) >> 2);
        else if (fmt == COPROC_BMSCALE_FMT_2BPP_PLANAR) stride = (uint16_t)(((bm->src_w + 7u) >> 3) << 1);
        else                                            stride = (uint16_t)((bm->src_w + 1u) >> 1);
    }
    if (stride == 0u) return;

    int transp0   = (bm->flags & COPROC_BMSCALE_FLAG_TRANSP0) != 0u;
    int lsb_first = (bm->flags & COPROC_BMSCALE_FLAG_LSB_FIRST) != 0u;
    int use_dirty = (bm->flags & COPROC_BMSCALE_FLAG_DIRTY_MASK) != 0u;
    int aa2x      = ((bm->flags & COPROC_BMSCALE_FLAG_AA2X) != 0u) &&
                    (bm->src_w > bm->dst_w) && (fmt != COPROC_BMSCALE_FMT_4BPP_PACKED);
    uint16_t plane_sz = (uint16_t)(stride >> 1);
    int full_row_dup = (!transp0 && bm->dst_x == 0 && bm->dst_w == ctx->fb_w &&
                        ctx->clip_x0 == 0 && ctx->clip_x1 == (int16_t)ctx->fb_w &&
                        ctx->blend_mode == 0u && ctx->scanline_slot >= COPROC_MAX_ARENA_SLOTS);
    uint16_t last_sy = 0xFFFFu;
    int16_t  last_dy = -1;

    uint32_t y_acc = 0u;
    uint16_t sy = 0u;
    for (uint16_t dy = 0u; dy < bm->dst_h; dy++) {
        int16_t y = (int16_t)(bm->dst_y + (int16_t)dy);
        if (y >= ctx->clip_y0 && y < ctx->clip_y1) {
            coproc_scanline_entry_t sc;
            int has_sc = fb_get_scanline_ctl(ctx, (uint16_t)y, &sc);
            if (has_sc && (sc.flags & COPROC_SCANLINE_BLANK)) {
                for (uint16_t dx = 0u; dx < bm->dst_w; dx++) {
                    int16_t x = (int16_t)(bm->dst_x + (int16_t)dx);
                    if (x >= ctx->clip_x0 && x < ctx->clip_x1) fb_put(ctx, x, y, bm->pal[0]);
                }
            } else {
                uint16_t eff_sy = (has_sc && (sc.flags & COPROC_SCANLINE_OVERRIDE_Y))
                                ? (uint16_t)((uint16_t)sc.scroll_y % bm->src_h) : sy;
                int32_t sx_off = (has_sc && (sc.flags & COPROC_SCANLINE_OVERRIDE_X))
                               ? (int32_t)sc.scroll_x : 0;
                uint8_t pshift = (has_sc && (sc.flags & COPROC_SCANLINE_PAL_SHIFT))
                               ? sc.pal_shift : 0u;
                int skip = 0;
                if (use_dirty && eff_sy < 64u) {
                    if (eff_sy < 32u) skip = ((bm->dirty_lo & (1u << eff_sy)) == 0u);
                    else              skip = ((bm->dirty_hi & (1u << (eff_sy - 32u))) == 0u);
                }
                if (!skip) {
                    if (full_row_dup && eff_sy == last_sy && last_dy >= 0) {
                        memcpy(ctx->fb_pixels + (uint32_t)y * ctx->fb_row_stride,
                               ctx->fb_pixels + (uint32_t)last_dy * ctx->fb_row_stride,
                               ctx->fb_row_stride);
                        fb_mark_dirty(ctx, y);
                    } else {
                        uint32_t rbase = (uint32_t)bm->src_off + (uint32_t)eff_sy * stride;
                        if (rbase + stride <= ssz) {
                            const uint8_t *srow = src + rbase;
                            uint32_t x_acc = 0u;
                            uint16_t sx = 0u;
                            for (uint16_t dx = 0u; dx < bm->dst_w; dx++) {
                                int16_t x = (int16_t)(bm->dst_x + (int16_t)dx);
                                if (x >= ctx->clip_x0 && x < ctx->clip_x1) {
                                    uint16_t usx = sx;
                                    if (sx_off != 0) {
                                        int32_t wx = ((int32_t)sx + sx_off) % (int32_t)bm->src_w;
                                        if (wx < 0) wx += (int32_t)bm->src_w;
                                        usx = (uint16_t)wx;
                                    }
                                    uint8_t p0 = bmscale_sample_px(srow, fmt, plane_sz, lsb_first, usx);
                                    uint8_t idx = p0;
                                    if (aa2x) {
                                        uint16_t usx1 = (usx + 1u < bm->src_w) ? (uint16_t)(usx + 1u) : usx;
                                        uint8_t p1 = bmscale_sample_px(srow, fmt, plane_sz, lsb_first, usx1);
                                        if (fmt == COPROC_BMSCALE_FMT_1BPP) {
                                            idx = (uint8_t)(p0 | (p1 << 1));
                                        } else {
                                            idx = (uint8_t)((p0 + p1 + 1u) >> 1);
                                        }
                                    }
                                    if (!transp0 || idx != 0u) {
                                        fb_put(ctx, x, y, bm->pal[(idx + pshift) & 0x0Fu]);
                                    }
                                }
                                x_acc += bm->src_w;
                                while (x_acc >= bm->dst_w) { x_acc -= bm->dst_w; sx++; }
                            }
                            if (full_row_dup) { last_sy = eff_sy; last_dy = y; }
                        }
                    }
                }
            }
        }
        y_acc += bm->src_h;
        while (y_acc >= bm->dst_h) { y_acc -= bm->dst_h; sy++; }
    }
}

/* Non-recursive display-list executor shared by COPROC_CMD_FB_DRAW and
 * COPROC_VM_SYS_FB_DRAW. Returns 0 on success or COPROC_ERR_*. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("Os,no-tree-loop-im")))
#endif
static uint8_t coproc_exec_fb_draw(coproc_ctx_t *ctx, const uint8_t *payload,
                                   uint16_t length, uint16_t *out_err_pos,
                                   uint8_t *out_err_op, uint16_t *out_ops) {
    if (!ctx->fb_pixels) {
        if (out_err_pos) *out_err_pos = 0;
        if (out_err_op) *out_err_op = 0;
        return COPROC_ERR_ARENA_OOM;
    }
    uint16_t pos = 0, ops = 0;
    while (pos < length) {
        uint8_t op = payload[pos];
        if (op == COPROC_FB_OP_CLEAR && pos + sizeof(coproc_fb_op_clear_t) <= length) {
            coproc_fb_op_clear_t c; memcpy(&c, payload + pos, sizeof(c));
            fb_clear_all(ctx, c.color);
            pos = (uint16_t)(pos + sizeof(c));
        } else if (op == COPROC_FB_OP_RECT && pos + sizeof(coproc_fb_op_rect_t) <= length) {
            coproc_fb_op_rect_t r; memcpy(&r, payload + pos, sizeof(r));
            fb_rect(ctx, r.x, r.y, r.w, r.h, r.color);
            pos = (uint16_t)(pos + sizeof(r));
        } else if (op == COPROC_FB_OP_LINE && pos + sizeof(coproc_fb_op_line_t) <= length) {
            coproc_fb_op_line_t l; memcpy(&l, payload + pos, sizeof(l));
            fb_line(ctx, l.x0, l.y0, l.x1, l.y1, l.color);
            pos = (uint16_t)(pos + sizeof(l));
        } else if (op == COPROC_FB_OP_TRI_FLAT && pos + sizeof(coproc_fb_op_tri_t) <= length) {
            coproc_fb_op_tri_t t; memcpy(&t, payload + pos, sizeof(t));
            fb_tri_flat(ctx, t.x0, t.y0, t.x1, t.y1, t.x2, t.y2, t.color);
            pos = (uint16_t)(pos + sizeof(t));
        } else if (op == COPROC_FB_OP_SPRITE && pos + sizeof(coproc_fb_op_sprite_t) <= length) {
            coproc_fb_op_sprite_t sp; memcpy(&sp, payload + pos, sizeof(sp));
            uint16_t ssz = 0;
            const uint8_t *sh = slot_ptr(ctx, sp.sheet_slot, &ssz);
            if (sh) {
                uint8_t is_4bpp = (sp.flags & COPROC_SPR_FLAG_PACKED_4BPP) != 0u;
                uint8_t flip_x  = (sp.flags & COPROC_SPR_FLAG_FLIP_X) != 0u;
                uint8_t flip_y  = (sp.flags & COPROC_SPR_FLAG_FLIP_Y) != 0u;
                uint8_t transp  = (sp.flags & COPROC_SPR_FLAG_TRANSPARENT) != 0u;
                for (uint16_t sy = 0; sy < sp.src_h; sy++) {
                    uint16_t src_y = flip_y ? (uint16_t)(sp.src_h - 1u - sy) : sy;
                    uint32_t row_off = (uint32_t)sp.src_offset + (uint32_t)src_y * sp.sheet_stride;
                    for (uint16_t sx = 0; sx < sp.src_w; sx++) {
                        uint8_t px;
                        if (is_4bpp) {
                            uint32_t off = row_off + (sx >> 1);
                            if (off >= ssz) continue;
                            uint8_t b = sh[off];
                            px = (sx & 1u) ? (uint8_t)(b & 0x0Fu) : (uint8_t)(b >> 4);
                        } else {
                            uint32_t off = row_off + sx;
                            if (off >= ssz) continue;
                            px = sh[off];
                        }
                        if (transp && px == 0u) continue;
                        int16_t dx = flip_x ? (int16_t)(sp.dst_x + (sp.src_w - 1u - sx))
                                            : (int16_t)(sp.dst_x + sx);
                        fb_put(ctx, dx, (int16_t)(sp.dst_y + sy), px);
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(sp));
        } else if (op == COPROC_FB_OP_TILEMAP && pos + sizeof(coproc_fb_op_tilemap_t) <= length) {
            coproc_fb_op_tilemap_t tm; memcpy(&tm, payload + pos, sizeof(tm));
            uint16_t msz = 0, ssz = 0;
            const uint8_t *mp = slot_ptr(ctx, tm.tile_slot, &msz);
            const uint8_t *sh = slot_ptr(ctx, tm.sheet_slot, &ssz);
            if (mp && sh && tm.tile_size > 0 && tm.tiles_per_row > 0) {
                uint16_t ts = tm.tile_size;
                uint16_t sh_stride = (uint16_t)(tm.tiles_per_row * ts);
                for (uint16_t py = 0; py < ctx->fb_h; py++) {
                    int32_t wy = (int32_t)py + tm.scroll_y;
                    if (wy < 0) continue;
                    uint16_t ty = (uint16_t)(wy / ts), iy = (uint16_t)(wy % ts);
                    if (ty >= tm.map_h) continue;
                    uint32_t row_mi = (uint32_t)ty * tm.map_w;
                    uint32_t iy_off = (uint32_t)iy * sh_stride;
                    uint16_t last_tx = 0xFFFFu;
                    uint32_t tile_base = 0;
                    uint16_t ix = 0;
                    for (uint16_t px = 0; px < ctx->fb_w; px++) {
                        int32_t wx = (int32_t)px + tm.scroll_x;
                        if (wx < 0) continue;
                        if (last_tx == 0xFFFFu) {
                            ix = (uint16_t)(wx % ts);
                            last_tx = (uint16_t)(wx / ts);
                            goto load_tile;
                        } else if (++ix >= ts) {
                            ix = 0; last_tx++;
                        load_tile:
                            if (last_tx >= tm.map_w || row_mi + last_tx >= msz) break;
                            uint8_t tile = mp[row_mi + last_tx];
                            tile_base = (uint32_t)(tile / tm.tiles_per_row) * ts * sh_stride +
                                        (uint32_t)(tile % tm.tiles_per_row) * ts + iy_off;
                        }
                        uint32_t so = tile_base + ix;
                        if (so < ssz) fb_put(ctx, (int16_t)px, (int16_t)py, sh[so]);
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(tm));
        } else if (op == COPROC_FB_OP_MODE7 && pos + sizeof(coproc_fb_op_mode7_t) <= length) {
            coproc_fb_op_mode7_t m7; memcpy(&m7, payload + pos, sizeof(m7));
            uint16_t ssz = 0;
            const uint8_t *tex = slot_ptr(ctx, m7.sheet_slot, &ssz);
            if (tex && m7.tex_size > 0 && (uint32_t)m7.tex_size * m7.tex_size <= ssz) {
                int32_t cy = cos_q14((uint16_t)m7.yaw), sy = sin_q14((uint16_t)m7.yaw);
                uint8_t mask = (uint8_t)(m7.tex_size - 1u);
                int16_t y0 = m7.start_y < 0 ? 0 : m7.start_y;
                int16_t y1 = m7.end_y > (int16_t)ctx->fb_h ? (int16_t)ctx->fb_h : m7.end_y;
                int32_t hw = (int32_t)(ctx->fb_w >> 1);
                for (int16_t py = y0; py < y1; py++) {
                    int32_t pden = (int32_t)py - m7.horizon_y;
                    if (pden <= 0) continue;
                    int32_t dist = ((int32_t)m7.cam_z << 8) / pden;
                    for (uint16_t px = 0; px < ctx->fb_w; px++) {
                        int32_t sx = ((int32_t)px - hw) * dist / 64;
                        int32_t tx = m7.cam_x + ((dist * cy - sx * sy) >> 14);
                        int32_t ty = m7.cam_y + ((dist * sy + sx * cy) >> 14);
                        uint32_t u = (uint32_t)(tx >> 4) & mask;
                        uint32_t v = (uint32_t)(ty >> 4) & mask;
                        fb_put(ctx, (int16_t)px, py, tex[v * m7.tex_size + u]);
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(m7));
        } else if (op == COPROC_FB_OP_FLOOD_FILL && pos + sizeof(coproc_fb_op_flood_fill_t) <= length) {
            coproc_fb_op_flood_fill_t f; memcpy(&f, payload + pos, sizeof(f));
            fb_flood_fill(ctx, f.seed_x, f.seed_y, f.fill_color, f.border_color, f.mode);
            pos = (uint16_t)(pos + sizeof(f));
        } else if (op == COPROC_FB_OP_CIRCLE && pos + sizeof(coproc_fb_op_circle_t) <= length) {
            coproc_fb_op_circle_t ci; memcpy(&ci, payload + pos, sizeof(ci));
            fb_circle(ctx, ci.cx, ci.cy, ci.radius, ci.color, ci.flags);
            pos = (uint16_t)(pos + sizeof(ci));
        } else if (op == COPROC_FB_OP_TRI_Z && pos + sizeof(coproc_fb_op_tri_z_t) <= length) {
            coproc_fb_op_tri_z_t tz; memcpy(&tz, payload + pos, sizeof(tz));
            fb_tri_z(ctx, tz.x0, tz.y0, tz.x1, tz.y1, tz.x2, tz.y2, tz.color, tz.depth);
            pos = (uint16_t)(pos + sizeof(tz));
        } else if (op == COPROC_FB_OP_BLEND_STATE && pos + sizeof(coproc_fb_op_blend_state_t) <= length) {
            coproc_fb_op_blend_state_t bs; memcpy(&bs, payload + pos, sizeof(bs));
            ctx->blend_mode = bs.mode;
            ctx->blend_flags = bs.flags;
            ctx->blend_tint = bs.tint_color;
            pos = (uint16_t)(pos + sizeof(bs));
        } else if (op == COPROC_FB_OP_ROTOZOOM && pos + sizeof(coproc_fb_op_rotozoom_t) <= length) {
            coproc_fb_op_rotozoom_t rz; memcpy(&rz, payload + pos, sizeof(rz));
            uint16_t ssz = 0;
            const uint8_t *sh = slot_ptr(ctx, rz.sheet_slot, &ssz);
            if (sh) fb_rotozoom(ctx, sh, ssz, &rz);
            pos = (uint16_t)(pos + sizeof(rz));
        } else if (op == COPROC_FB_OP_CLIP && pos + sizeof(coproc_fb_op_clip_t) <= length) {
            coproc_fb_op_clip_t cl; memcpy(&cl, payload + pos, sizeof(cl));
            fb_set_clip(ctx, cl.x, cl.y, cl.w, cl.h);
            pos = (uint16_t)(pos + sizeof(cl));
        } else if (op == COPROC_FB_OP_BLIT_COPY && pos + sizeof(coproc_fb_op_blit_copy_t) <= length) {
            coproc_fb_op_blit_copy_t bc; memcpy(&bc, payload + pos, sizeof(bc));
            fb_blit_copy(ctx, bc.sx, bc.sy, bc.dx, bc.dy, bc.w, bc.h);
            pos = (uint16_t)(pos + sizeof(bc));
        } else if (op == COPROC_FB_OP_GLYPH_RUN && pos + sizeof(coproc_fb_op_glyph_run_t) <= length) {
            coproc_fb_op_glyph_run_t gr; memcpy(&gr, payload + pos, sizeof(gr));
            if (pos + sizeof(gr) + gr.count > length) {
                if (out_err_pos) *out_err_pos = pos;
                if (out_err_op) *out_err_op = op;
                if (out_ops) *out_ops = ops;
                return COPROC_ERR_BAD_LENGTH;
            }
            uint16_t fsz = 0;
            const uint8_t *font = slot_ptr(ctx, gr.font_slot, &fsz);
            if (font) fb_glyph_run(ctx, font, fsz, &gr, payload + pos + sizeof(gr));
            pos = (uint16_t)(pos + sizeof(gr) + gr.count);
        } else if (op == COPROC_FB_OP_TMS9918 && pos + sizeof(coproc_fb_op_tms9918_t) <= length) {
            coproc_fb_op_tms9918_t tm; memcpy(&tm, payload + pos, sizeof(tm));
            uint16_t vsz = 0;
            uint8_t *vmem = slot_ptr(ctx, tm.vram_slot, &vsz);
            if (vmem) fb_tms9918_render(ctx, vmem, vsz, &tm);
            pos = (uint16_t)(pos + sizeof(tm));
        } else if (op == COPROC_FB_OP_STIC && pos + sizeof(coproc_fb_op_stic_t) <= length) {
            coproc_fb_op_stic_t stc; memcpy(&stc, payload + pos, sizeof(stc));
            fb_stic_render(ctx, &stc);
            pos = (uint16_t)(pos + sizeof(stc));
        } else if (op == COPROC_FB_OP_SPHERE_Z && pos + sizeof(coproc_fb_op_sphere_z_t) <= length) {
            coproc_fb_op_sphere_z_t sp; memcpy(&sp, payload + pos, sizeof(sp));
            fb_sphere_z(ctx, &sp);
            pos = (uint16_t)(pos + sizeof(sp));
        } else if (op == COPROC_FB_OP_UI_BOX && pos + sizeof(coproc_fb_op_ui_box_t) <= length) {
            coproc_fb_op_ui_box_t ub; memcpy(&ub, payload + pos, sizeof(ub));
            fb_ui_box(ctx, &ub);
            pos = (uint16_t)(pos + sizeof(ub));
        } else if (op == COPROC_FB_OP_STIPPLE_RECT && pos + sizeof(coproc_fb_op_stipple_rect_t) <= length) {
            coproc_fb_op_stipple_rect_t sr; memcpy(&sr, payload + pos, sizeof(sr));
            fb_stipple_rect(ctx, &sr);
            pos = (uint16_t)(pos + sizeof(sr));
        } else if (op == COPROC_FB_OP_TEXT_GRID && pos + sizeof(coproc_fb_op_text_grid_t) <= length) {
            coproc_fb_op_text_grid_t tg; memcpy(&tg, payload + pos, sizeof(tg));
            uint16_t tsz = 0, fsz = 0;
            const uint8_t *tmem = slot_ptr(ctx, tg.text_slot, &tsz);
            const uint8_t *fmem = slot_ptr(ctx, tg.font_slot, &fsz);
            if (tmem && fmem) fb_text_grid(ctx, tmem, tsz, fmem, fsz, &tg);
            pos = (uint16_t)(pos + sizeof(tg));
        } else if (op == COPROC_FB_OP_TILEMAP_4BPP && pos + sizeof(coproc_fb_op_tilemap_4bpp_t) <= length) {
            coproc_fb_op_tilemap_4bpp_t tm; memcpy(&tm, payload + pos, sizeof(tm));
            uint16_t msz = 0, ssz = 0;
            const uint8_t *mp = slot_ptr(ctx, tm.map_slot, &msz);
            const uint8_t *sh = slot_ptr(ctx, tm.sheet_slot, &ssz);
            if (mp && sh) fb_tilemap_4bpp(ctx, mp, msz, sh, ssz, &tm);
            pos = (uint16_t)(pos + sizeof(tm));
        } else if (op == COPROC_FB_OP_LINE_BATCH && pos + sizeof(coproc_fb_op_line_batch_t) <= length) {
            coproc_fb_op_line_batch_t lb; memcpy(&lb, payload + pos, sizeof(lb));
            uint16_t ssz = 0u;
            const uint8_t *src = slot_ptr(ctx, lb.slot_id, &ssz);
            if (src && ctx->fb_pixels && lb.count && lb.byte_offset < ssz) {
                uint8_t is_u8 = (lb.flags & COPROC_LB_FLAG_U8_COORDS) ? 1u : 0u;
                uint16_t rsz = is_u8 ? (uint16_t)sizeof(coproc_line_rec6_t) : (uint16_t)sizeof(coproc_line_rec10_t);
                uint16_t max_n = (uint16_t)((ssz - lb.byte_offset) / rsz);
                uint16_t cnt = (lb.count < max_n) ? lb.count : max_n;
                uint8_t max_c = lb.color_max ? lb.color_max : (fb_is_4bpp(ctx) ? 15u : 255u);
                uint8_t mode = (lb.flags & COPROC_LB_FLAG_ADD_CLAMP) ? 2u
                             : ((lb.flags & COPROC_LB_FLAG_MAX_BLEND) ? 1u : 0u);
                for (uint16_t i = 0u; i < cnt; i++) {
                    const uint8_t *rp = src + lb.byte_offset + (uint32_t)i * rsz;
                    int32_t x0, y0, x1, y1;
                    uint8_t col, rfl;
                    if (is_u8) {
                        x0 = rp[0]; y0 = rp[1]; x1 = rp[2]; y1 = rp[3];
                        col = rp[4]; rfl = rp[5];
                    } else {
                        coproc_line_rec10_t rec; memcpy(&rec, rp, sizeof(rec));
                        x0 = rec.x0; y0 = rec.y0; x1 = rec.x1; y1 = rec.y1;
                        col = rec.color; rfl = rec.flags;
                    }
                    if (rfl & 1u) continue;
                    /* Quick bbox reject against clip rect */
                    int32_t mnx = (x0 < x1) ? x0 : x1, mxx = (x0 > x1) ? x0 : x1;
                    int32_t mny = (y0 < y1) ? y0 : y1, mxy = (y0 > y1) ? y0 : y1;
                    if (mxx < ctx->clip_x0 || mnx >= ctx->clip_x1 ||
                        mxy < ctx->clip_y0 || mny >= ctx->clip_y1) continue;
                    int32_t dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
                    int32_t sx = (x0 < x1) ? 1 : -1;
                    int32_t dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1));
                    int32_t sy = (y0 < y1) ? 1 : -1;
                    int32_t err = dx + dy;
                    int32_t steps = dx - dy + 1;
                    if (steps > 1024) steps = 1024;
                    while (steps-- > 0) {
                        if (x0 >= ctx->clip_x0 && x0 < ctx->clip_x1 &&
                            y0 >= ctx->clip_y0 && y0 < ctx->clip_y1) {
                            uint8_t out_c = col;
                            if (mode == 1u) {
                                uint8_t cur = fb_get(ctx, (int16_t)x0, (int16_t)y0);
                                if (cur >= out_c) out_c = cur;
                            } else if (mode == 2u) {
                                uint16_t sum = (uint16_t)fb_get(ctx, (int16_t)x0, (int16_t)y0) + out_c;
                                out_c = (sum > max_c) ? max_c : (uint8_t)sum;
                            }
                            fb_put(ctx, (int16_t)x0, (int16_t)y0, out_c);
                        }
                        if (x0 == x1 && y0 == y1) break;
                        int32_t e2 = err * 2;
                        if (e2 >= dy) { err += dy; x0 += sx; }
                        if (e2 <= dx) { err += dx; y0 += sy; }
                    }
                    if ((rfl & 2u) && x1 >= ctx->clip_x0 && x1 < ctx->clip_x1 &&
                        y1 >= ctx->clip_y0 && y1 < ctx->clip_y1) {
                        uint8_t dot_c = (col < max_c) ? (uint8_t)(col + 1u) : max_c;
                        if (mode == 1u) {
                            uint8_t cur = fb_get(ctx, (int16_t)x1, (int16_t)y1);
                            if (cur > dot_c) dot_c = cur;
                        }
                        fb_put(ctx, (int16_t)x1, (int16_t)y1, dot_c);
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(lb));
        } else if (op == COPROC_FB_OP_POLY_FLAT && pos + sizeof(coproc_fb_op_poly_flat_t) <= length) {
            coproc_fb_op_poly_flat_t pf; memcpy(&pf, payload + pos, sizeof(pf));
            uint32_t vbytes = (uint32_t)pf.vcount * 4u;
            if (pf.vcount > 64u || pos + sizeof(pf) + vbytes > length) {
                if (out_err_pos) *out_err_pos = pos;
                if (out_err_op) *out_err_op = op;
                if (out_ops) *out_ops = ops;
                return COPROC_ERR_BAD_LENGTH;
            }
            const uint8_t *vp = payload + pos + sizeof(pf);
            if (pf.vcount >= 3u) {
                int16_t v0x, v0y, vax, vay, vbx, vby;
                memcpy(&v0x, vp, 2); memcpy(&v0y, vp + 2, 2);
                memcpy(&vax, vp + 4, 2); memcpy(&vay, vp + 6, 2);
                if (pf.flags & COPROC_POLY_FLAG_OUTLINE) {
                    fb_line(ctx, v0x, v0y, vax, vay, pf.color);
                    for (uint8_t i = 2u; i < pf.vcount; i++) {
                        memcpy(&vbx, vp + (uint32_t)i * 4u, 2);
                        memcpy(&vby, vp + (uint32_t)i * 4u + 2u, 2);
                        fb_line(ctx, vax, vay, vbx, vby, pf.color);
                        vax = vbx; vay = vby;
                    }
                    fb_line(ctx, vax, vay, v0x, v0y, pf.color);
                } else {
                    for (uint8_t i = 2u; i < pf.vcount; i++) {
                        memcpy(&vbx, vp + (uint32_t)i * 4u, 2);
                        memcpy(&vby, vp + (uint32_t)i * 4u + 2u, 2);
                        fb_tri_flat(ctx, v0x, v0y, vax, vay, vbx, vby, pf.color);
                        vax = vbx; vay = vby;
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(pf) + (uint16_t)vbytes);
        } else if (op == COPROC_FB_OP_PARTICLE_BATCH && pos + sizeof(coproc_fb_op_particle_batch_t) <= length) {
            coproc_fb_op_particle_batch_t pb; memcpy(&pb, payload + pos, sizeof(pb));
            uint8_t stride = pb.stride ? pb.stride : (uint8_t)sizeof(coproc_particle_rec_t);
            const uint8_t *base = NULL;
            uint32_t avail = 0u;
            uint16_t step_bytes = (uint16_t)sizeof(pb);
            if (pb.flags & COPROC_PB_FLAG_INLINE) {
                uint32_t rec_bytes = (uint32_t)pb.count * stride;
                if (stride < 6u || pos + sizeof(pb) + rec_bytes > length) {
                    if (out_err_pos) *out_err_pos = pos;
                    if (out_err_op) *out_err_op = op;
                    if (out_ops) *out_ops = ops;
                    return COPROC_ERR_BAD_LENGTH;
                }
                base = payload + pos + sizeof(pb);
                avail = rec_bytes;
                step_bytes = (uint16_t)(sizeof(pb) + rec_bytes);
            } else {
                uint16_t ssz = 0u;
                const uint8_t *sl = slot_ptr(ctx, pb.src_slot, &ssz);
                if (sl && stride >= 6u && pb.src_off < ssz) {
                    base = sl + pb.src_off;
                    avail = (uint32_t)(ssz - pb.src_off);
                }
            }
            if (base && ctx->fb_pixels) {
                int zwrite = (pb.flags & COPROC_PB_FLAG_ZWRITE) != 0u;
                int ztest = ((pb.flags & COPROC_PB_FLAG_ZTEST) != 0u || zwrite) &&
                            (ctx->fb_zbuf != NULL) && !fb_is_2bpp(ctx);
                int is_circle = (pb.flags & COPROC_PB_FLAG_CIRCLE) != 0u;
                int c_ovr = (pb.flags & COPROC_PB_FLAG_COLOR_OVERRIDE) != 0u;
                for (uint16_t i = 0; i < pb.count; i++) {
                    uint32_t roff = (uint32_t)i * stride;
                    if (roff + 6u > avail) break;
                    int16_t px, py;
                    memcpy(&px, base + roff, 2);
                    memcpy(&py, base + roff + 2u, 2);
                    uint8_t pcol = c_ovr ? pb.color : base[roff + 4u];
                    uint8_t psz = base[roff + 5u];
                    if (psz == 0xFFu) psz = pb.default_size;
                    if (psz == 0u) continue;
                    if (psz > 32u) psz = 32u;
                    uint8_t pz = (ztest && stride >= 7u && roff + 7u <= avail) ? base[roff + 6u] : 0u;

                    if (psz == 1u) {
                        if (px < ctx->clip_x0 || px >= ctx->clip_x1 ||
                            py < ctx->clip_y0 || py >= ctx->clip_y1) continue;
                        if (ztest) {
                            uint32_t zi = (uint32_t)py * ctx->fb_w + (uint32_t)px;
                            if (pz >= ctx->fb_zbuf[zi]) continue;
                            if (zwrite) ctx->fb_zbuf[zi] = pz;
                        }
                        fb_put(ctx, px, py, pcol);
                    } else {
                        int16_t half = (int16_t)(psz >> 1);
                        int16_t x0 = (int16_t)(px - half);
                        int16_t y0 = (int16_t)(py - half);
                        int16_t x1 = (int16_t)(x0 + (int16_t)psz);
                        int16_t y1 = (int16_t)(y0 + (int16_t)psz);
                        if (x1 <= ctx->clip_x0 || x0 >= ctx->clip_x1 ||
                            y1 <= ctx->clip_y0 || y0 >= ctx->clip_y1) continue;
                        int16_t cx0 = (x0 < ctx->clip_x0) ? ctx->clip_x0 : x0;
                        int16_t cy0 = (y0 < ctx->clip_y0) ? ctx->clip_y0 : y0;
                        int16_t cx1 = (x1 > ctx->clip_x1) ? ctx->clip_x1 : x1;
                        int16_t cy1 = (y1 > ctx->clip_y1) ? ctx->clip_y1 : y1;
                        int32_t r2 = (int32_t)half * half;
                        for (int16_t yy = cy0; yy < cy1; yy++) {
                            int32_t dy = (int32_t)(yy - py);
                            for (int16_t xx = cx0; xx < cx1; xx++) {
                                if (is_circle && psz >= 3u) {
                                    int32_t dx = (int32_t)(xx - px);
                                    if (dx * dx + dy * dy > r2) continue;
                                }
                                if (ztest) {
                                    uint32_t zi = (uint32_t)yy * ctx->fb_w + (uint32_t)xx;
                                    if (pz >= ctx->fb_zbuf[zi]) continue;
                                    if (zwrite) ctx->fb_zbuf[zi] = pz;
                                }
                                fb_put(ctx, xx, yy, pcol);
                            }
                        }
                    }
                }
            }
            pos = (uint16_t)(pos + step_bytes);
        } else if (op == COPROC_FB_OP_BILLBOARD_Z && pos + sizeof(coproc_fb_op_billboard_z_t) <= length) {
            coproc_fb_op_billboard_z_t bb; memcpy(&bb, payload + pos, sizeof(bb));
            uint16_t ssz = 0u;
            const uint8_t *sh = slot_ptr(ctx, bb.sheet_slot, &ssz);
            if (sh && ctx->fb_pixels && bb.src_w && bb.src_h && bb.dst_w && bb.dst_h && bb.sheet_stride) {
                int32_t dx0 = bb.dst_x, dy0 = bb.dst_y;
                int32_t dx1 = dx0 + bb.dst_w, dy1 = dy0 + bb.dst_h;
                int32_t cx0 = (dx0 < ctx->clip_x0) ? ctx->clip_x0 : dx0;
                int32_t cy0 = (dy0 < ctx->clip_y0) ? ctx->clip_y0 : dy0;
                int32_t cx1 = (dx1 > ctx->clip_x1) ? ctx->clip_x1 : dx1;
                int32_t cy1 = (dy1 > ctx->clip_y1) ? ctx->clip_y1 : dy1;
                if (cx0 < cx1 && cy0 < cy1) {
                    int use_key = (bb.flags & COPROC_BB_FLAG_KEY_TRANS) != 0u;
                    int flip_x = (bb.flags & COPROC_BB_FLAG_FLIP_X) != 0u;
                    int flip_y = (bb.flags & COPROC_BB_FLAG_FLIP_Y) != 0u;
                    int zwrite = (bb.flags & COPROC_BB_FLAG_ZWRITE) != 0u;
                    int ztest = ((bb.flags & COPROC_BB_FLAG_ZTEST) != 0u || zwrite) &&
                                (ctx->fb_zbuf != NULL) && !fb_is_2bpp(ctx);
                    int use_colclip = (bb.flags & COPROC_BB_FLAG_COLCLIP) != 0u && (ctx->col_clip != NULL);
                    const uint8_t *lt = raster_light(ctx,
                        (bb.flags & COPROC_BB_FLAG_LIGHT) ? COPROC_RASTER_LIGHT : 0u, bb.light);
                    uint32_t step_x = ((uint32_t)bb.src_w << 16) / bb.dst_w;
                    uint32_t step_y = ((uint32_t)bb.src_h << 16) / bb.dst_h;
                    for (int32_t xx = cx0; xx < cx1; xx++) {
                        int32_t y0 = cy0, y1 = cy1;
                        if (use_colclip) {
                            int32_t ct = ctx->col_clip[2u * (uint32_t)xx];
                            int32_t cb = ctx->col_clip[2u * (uint32_t)xx + 1u];
                            if (y0 < ct) y0 = ct;
                            if (y1 > cb) y1 = cb;
                            if (y0 >= y1) continue;
                        }
                        uint32_t sx = ((uint32_t)(xx - dx0) * step_x) >> 16;
                        if (sx >= bb.src_w) sx = bb.src_w - 1u;
                        if (flip_x) sx = (uint32_t)(bb.src_w - 1u) - sx;
                        for (int32_t yy = y0; yy < y1; yy++) {
                            uint32_t sy = ((uint32_t)(yy - dy0) * step_y) >> 16;
                            if (sy >= bb.src_h) sy = bb.src_h - 1u;
                            if (flip_y) sy = (uint32_t)(bb.src_h - 1u) - sy;
                            uint32_t so = (uint32_t)bb.src_offset + sy * bb.sheet_stride + sx;
                            if (so >= ssz) continue;
                            uint8_t col = sh[so];
                            if (use_key && col == bb.key_color) continue;
                            if (ztest) {
                                uint32_t zi = (uint32_t)yy * ctx->fb_w + (uint32_t)xx;
                                if (bb.depth >= ctx->fb_zbuf[zi]) continue;
                                if (zwrite) ctx->fb_zbuf[zi] = bb.depth;
                            }
                            fb_put(ctx, (int16_t)xx, (int16_t)yy, lt ? lt[col] : col);
                        }
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(bb));
        } else if (op == COPROC_FB_OP_PAL_REMAP && pos + sizeof(coproc_fb_op_pal_remap_t) <= length) {
            coproc_fb_op_pal_remap_t pr; memcpy(&pr, payload + pos, sizeof(pr));
            uint16_t lsz = 0u;
            const uint8_t *lut = slot_ptr(ctx, pr.lut_slot, &lsz);
            if (lut && ctx->fb_pixels && !fb_is_2bpp(ctx) && pr.lut_off < lsz) {
                uint16_t lmax = pr.lut_size ? pr.lut_size : 256u;
                if ((uint32_t)pr.lut_off + lmax > lsz) lmax = (uint16_t)(lsz - pr.lut_off);
                const uint8_t *lp = lut + pr.lut_off;
                int32_t x0 = pr.x, y0 = pr.y;
                int32_t x1 = pr.w ? (x0 + pr.w) : (int32_t)ctx->fb_w;
                int32_t y1 = pr.h ? (y0 + pr.h) : (int32_t)ctx->fb_h;
                if (x0 < ctx->clip_x0) x0 = ctx->clip_x0;
                if (y0 < ctx->clip_y0) y0 = ctx->clip_y0;
                if (x1 > ctx->clip_x1) x1 = ctx->clip_x1;
                if (y1 > ctx->clip_y1) y1 = ctx->clip_y1;
                if (fb_is_4bpp(ctx)) {
                    for (int32_t yy = y0; yy < y1; yy++) {
                        uint8_t *row = ctx->fb_pixels + (uint32_t)yy * ctx->fb_row_stride;
                        uint8_t changed = 0u;
                        int32_t bx0 = x0 >> 1;
                        int32_t bx1 = (x1 + 1) >> 1;
                        if (x0 == 0 && x1 == (int32_t)ctx->fb_w) {
                            uint8_t zero_stays_zero = (lmax > 0u && (lp[0] & 0x0Fu) == 0u) ? 1u : 0u;
                            for (int32_t bx = 0; bx < (int32_t)ctx->fb_row_stride; bx++) {
                                uint8_t b = row[bx];
                                if (!b && zero_stays_zero) continue;
                                uint8_t hi = (uint8_t)(b >> 4);
                                uint8_t lo = (uint8_t)(b & 0x0Fu);
                                if (hi < lmax) hi = (uint8_t)(lp[hi] & 0x0Fu);
                                if (lo < lmax) lo = (uint8_t)(lp[lo] & 0x0Fu);
                                uint8_t nb = (uint8_t)((hi << 4) | lo);
                                if (nb != b) { row[bx] = nb; changed = 1u; }
                            }
                        } else {
                            (void)bx0; (void)bx1;
                            for (int32_t xx = x0; xx < x1; xx++) {
                                uint8_t pv = fb_get(ctx, (int16_t)xx, (int16_t)yy);
                                if (pv < lmax && (lp[pv] & 0x0Fu) != pv) {
                                    fb_put(ctx, (int16_t)xx, (int16_t)yy, (uint8_t)(lp[pv] & 0x0Fu));
                                    changed = 1u;
                                }
                            }
                        }
                        if (changed) fb_mark_dirty(ctx, (int16_t)yy);
                    }
                } else {
                    for (int32_t yy = y0; yy < y1; yy++) {
                        fb_mark_dirty(ctx, (int16_t)yy);
                        uint8_t *row = ctx->fb_pixels + (uint32_t)yy * ctx->fb_w;
                        for (int32_t xx = x0; xx < x1; xx++) {
                            uint8_t pv = row[xx];
                            if (pv < lmax) row[xx] = lp[pv];
                        }
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(pr));
        } else if (op == COPROC_FB_OP_TRI_TEX && pos + sizeof(coproc_fb_op_tri_tex_t) <= length) {
            coproc_fb_op_tri_tex_t tt; memcpy(&tt, payload + pos, sizeof(tt));
            uint16_t tsz = 0u;
            const uint8_t *tex = slot_ptr(ctx, tt.tex_slot, &tsz);
            if (tex && ctx->fb_pixels && tt.tex_w && tt.tex_h && tt.tex_off < tsz) {
                uint16_t tstride = tt.tex_stride ? tt.tex_stride : tt.tex_w;
                int32_t area = (int32_t)(tt.x1 - tt.x0) * (tt.y2 - tt.y0) -
                               (int32_t)(tt.y1 - tt.y0) * (tt.x2 - tt.x0);
                if (area != 0) {
                    int16_t minx = tt.x0, maxx = tt.x0, miny = tt.y0, maxy = tt.y0;
                    if (tt.x1 < minx) minx = tt.x1;
                    if (tt.x2 < minx) minx = tt.x2;
                    if (tt.x1 > maxx) maxx = tt.x1;
                    if (tt.x2 > maxx) maxx = tt.x2;
                    if (tt.y1 < miny) miny = tt.y1;
                    if (tt.y2 < miny) miny = tt.y2;
                    if (tt.y1 > maxy) maxy = tt.y1;
                    if (tt.y2 > maxy) maxy = tt.y2;
                    if (minx < ctx->clip_x0) minx = ctx->clip_x0;
                    if (miny < ctx->clip_y0) miny = ctx->clip_y0;
                    if (maxx >= ctx->clip_x1) maxx = (int16_t)(ctx->clip_x1 - 1);
                    if (maxy >= ctx->clip_y1) maxy = (int16_t)(ctx->clip_y1 - 1);
                    int use_key = (tt.flags & COPROC_TRITEX_FLAG_KEY_TRANS) != 0u;
                    int wrap = (tt.flags & COPROC_TRITEX_FLAG_WRAP) != 0u;
                    int zwrite = (tt.flags & COPROC_TRITEX_FLAG_ZWRITE) != 0u;
                    int ztest = ((tt.flags & COPROC_TRITEX_FLAG_ZTEST) != 0u || zwrite) &&
                                (ctx->fb_zbuf != NULL) && !fb_is_2bpp(ctx);
                    for (int16_t yy = miny; yy <= maxy; yy++) {
                        for (int16_t xx = minx; xx <= maxx; xx++) {
                            int32_t e0 = (int32_t)(tt.x1 - tt.x0) * (yy - tt.y0) - (int32_t)(tt.y1 - tt.y0) * (xx - tt.x0);
                            int32_t e1 = (int32_t)(tt.x2 - tt.x1) * (yy - tt.y1) - (int32_t)(tt.y2 - tt.y1) * (xx - tt.x1);
                            int32_t e2 = (int32_t)(tt.x0 - tt.x2) * (yy - tt.y2) - (int32_t)(tt.y0 - tt.y2) * (xx - tt.x2);
                            if (!(area > 0 ? (e0 >= 0 && e1 >= 0 && e2 >= 0) : (e0 <= 0 && e1 <= 0 && e2 <= 0)))
                                continue;
                            int32_t u = (int32_t)(((int64_t)e1 * tt.u0 + (int64_t)e2 * tt.u1 + (int64_t)e0 * tt.u2) / area);
                            int32_t v = (int32_t)(((int64_t)e1 * tt.v0 + (int64_t)e2 * tt.v1 + (int64_t)e0 * tt.v2) / area);
                            if (wrap) {
                                u = ((u % (int32_t)tt.tex_w) + (int32_t)tt.tex_w) % (int32_t)tt.tex_w;
                                v = ((v % (int32_t)tt.tex_h) + (int32_t)tt.tex_h) % (int32_t)tt.tex_h;
                            } else {
                                if (u < 0) u = 0; else if (u >= (int32_t)tt.tex_w) u = (int32_t)(tt.tex_w - 1u);
                                if (v < 0) v = 0; else if (v >= (int32_t)tt.tex_h) v = (int32_t)(tt.tex_h - 1u);
                            }
                            uint32_t toff = (uint32_t)tt.tex_off + (uint32_t)v * tstride + (uint32_t)u;
                            if (toff >= tsz) continue;
                            uint8_t col = tex[toff];
                            if (use_key && col == tt.key_color) continue;
                            if (ztest) {
                                uint32_t zi = (uint32_t)yy * ctx->fb_w + (uint32_t)xx;
                                if (tt.depth >= ctx->fb_zbuf[zi]) continue;
                                if (zwrite) ctx->fb_zbuf[zi] = tt.depth;
                            }
                            fb_put(ctx, xx, yy, col);
                        }
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(tt));
        } else if (op == COPROC_FB_OP_GRAD_RECT && pos + sizeof(coproc_fb_op_grad_rect_t) <= length) {
            coproc_fb_op_grad_rect_t gr; memcpy(&gr, payload + pos, sizeof(gr));
            if (ctx->fb_pixels) {
                int32_t x0 = gr.x, y0 = gr.y;
                int32_t x1 = gr.w ? (x0 + gr.w) : (int32_t)ctx->fb_w;
                int32_t y1 = gr.h ? (y0 + gr.h) : (int32_t)ctx->fb_h;
                int32_t span = (gr.flags & COPROC_GRAD_FLAG_HORIZ) ? (x1 - x0 - 1) : (y1 - y0 - 1);
                if (span < 1) span = 1;
                int32_t cx0 = (x0 < ctx->clip_x0) ? ctx->clip_x0 : x0;
                int32_t cy0 = (y0 < ctx->clip_y0) ? ctx->clip_y0 : y0;
                int32_t cx1 = (x1 > ctx->clip_x1) ? ctx->clip_x1 : x1;
                int32_t cy1 = (y1 > ctx->clip_y1) ? ctx->clip_y1 : y1;
                int horiz = (gr.flags & COPROC_GRAD_FLAG_HORIZ) != 0u;
                int dither = (gr.flags & COPROC_GRAD_FLAG_DITHER) != 0u;
                int32_t r0 = (gr.c0 & 0x07u), r1 = (gr.c1 & 0x07u);
                int32_t g0 = ((gr.c0 >> 3) & 0x07u), g1 = ((gr.c1 >> 3) & 0x07u);
                int32_t b0 = ((gr.c0 >> 6) & 0x03u), b1 = ((gr.c1 >> 6) & 0x03u);
                for (int32_t yy = cy0; yy < cy1; yy++) {
                    for (int32_t xx = cx0; xx < cx1; xx++) {
                        int32_t k = horiz ? (xx - x0) : (yy - y0);
                        uint8_t col;
                        if (dither) {
                            int32_t thr = (k * 16) / span;
                            col = (thr > (int32_t)coproc_bayer4((int)xx, (int)yy)) ? gr.c1 : gr.c0;
                        } else {
                            int32_t rr = r0 + ((r1 - r0) * k) / span;
                            int32_t gg = g0 + ((g1 - g0) * k) / span;
                            int32_t bb = b0 + ((b1 - b0) * k) / span;
                            col = (uint8_t)((bb << 6) | (gg << 3) | rr);
                        }
                        fb_put(ctx, (int16_t)xx, (int16_t)yy, col);
                    }
                }
            }
            pos = (uint16_t)(pos + sizeof(gr));
        } else if (op == COPROC_FB_OP_COL_CLIP && pos + sizeof(coproc_fb_op_col_clip_t) <= length) {
            coproc_fb_op_col_clip_t cc; memcpy(&cc, payload + pos, sizeof(cc));
            uint32_t n = (cc.mode == COPROC_COLCLIP_OPEN) ? 0u : (uint32_t)cc.count * sizeof(coproc_colclip_range_t);
            if (pos + sizeof(cc) + n > length) goto bad_length;
            raster_col_clip(ctx, &cc, payload + pos + sizeof(cc));
            pos = (uint16_t)(pos + sizeof(cc) + n);
        } else if (op == COPROC_FB_OP_TEX_COLUMNS && pos + sizeof(coproc_fb_op_tex_columns_t) <= length) {
            coproc_fb_op_tex_columns_t tc; memcpy(&tc, payload + pos, sizeof(tc));
            uint32_t n = (uint32_t)tc.count * sizeof(coproc_tex_column_t);
            if (pos + sizeof(tc) + n > length) goto bad_length;
            raster_tex_columns(ctx, &tc, payload + pos + sizeof(tc));
            pos = (uint16_t)(pos + sizeof(tc) + n);
        } else if (op == COPROC_FB_OP_TEX_SPANS && pos + sizeof(coproc_fb_op_tex_spans_t) <= length) {
            coproc_fb_op_tex_spans_t ts; memcpy(&ts, payload + pos, sizeof(ts));
            uint32_t n = (uint32_t)ts.count * sizeof(coproc_tex_span_t);
            if (pos + sizeof(ts) + n > length) goto bad_length;
            raster_tex_spans(ctx, &ts, payload + pos + sizeof(ts));
            pos = (uint16_t)(pos + sizeof(ts) + n);
        } else if (op == COPROC_FB_OP_LIGHT_TABLE && pos + sizeof(coproc_fb_op_light_table_t) <= length) {
            coproc_fb_op_light_table_t lt; memcpy(&lt, payload + pos, sizeof(lt));
            ctx->light_slot = lt.slot;
            ctx->light_count = (lt.slot == 0xFFu) ? 0u : lt.count;
            pos = (uint16_t)(pos + sizeof(lt));
        } else if (op == COPROC_FB_OP_RASTER_LAYERS && pos + sizeof(coproc_fb_op_raster_layers_t) <= length) {
            coproc_fb_op_raster_layers_t rl; memcpy(&rl, payload + pos, sizeof(rl));
            raster_layers_exec(ctx, &rl);
            pos = (uint16_t)(pos + sizeof(rl));
        } else if (op == COPROC_FB_OP_BITMAP_SCALE && pos + sizeof(coproc_fb_op_bitmap_scale_t) <= length) {
            coproc_fb_op_bitmap_scale_t bm; memcpy(&bm, payload + pos, sizeof(bm));
            fb_bitmap_scale(ctx, &bm);
            pos = (uint16_t)(pos + sizeof(bm));
        } else if (op == COPROC_FB_OP_TILE_BLIT && pos + sizeof(coproc_fb_op_tile_blit_t) <= length) {
            coproc_fb_op_tile_blit_t tb; memcpy(&tb, payload + pos, sizeof(tb));
            uint16_t msz = 0u;
            const uint8_t *mem = slot_ptr(ctx, tb.cfg.mem_slot, &msz);
            if (mem) fb_planar_tile_blit(ctx, mem, msz, &tb.cfg);
            pos = (uint16_t)(pos + sizeof(tb));
        } else if (op == COPROC_FB_OP_SCANLINE_CTL && pos + sizeof(coproc_fb_op_scanline_ctl_t) <= length) {
            coproc_fb_op_scanline_ctl_t sc; memcpy(&sc, payload + pos, sizeof(sc));
            ctx->scanline_slot = sc.slot;
            ctx->scanline_off = (sc.slot == 0xFFu) ? 0u : sc.off;
            ctx->scanline_count = (sc.slot == 0xFFu) ? 0u : sc.count;
            ctx->scanline_flags = sc.flags;
            pos = (uint16_t)(pos + sizeof(sc));
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        } else if (op == COPROC_FB_OP_MESH && pos + sizeof(coproc_fb_op_mesh_t) <= length) {
            coproc_fb_op_mesh_t mo; memcpy(&mo, payload + pos, sizeof(mo));
            uint8_t err = fb_mesh(ctx, &mo);
            if (err) {
                if (out_err_pos) *out_err_pos = pos;
                if (out_err_op) *out_err_op = op;
                if (out_ops) *out_ops = ops;
                return err;
            }
            pos = (uint16_t)(pos + sizeof(mo));
        } else if (op == COPROC_FB_OP_CAMERA_3D && pos + sizeof(coproc_fb_op_camera_3d_t) <= length) {
            memcpy(&ctx->cam3d, payload + pos, sizeof(ctx->cam3d));
            pos = (uint16_t)(pos + sizeof(ctx->cam3d));
        } else if (op == COPROC_FB_OP_HEIGHTFIELD && pos + sizeof(coproc_fb_op_heightfield_t) <= length) {
            coproc_fb_op_heightfield_t hf; memcpy(&hf, payload + pos, sizeof(hf));
            uint8_t err = fb_heightfield(ctx, &hf);
            if (err) {
                if (out_err_pos) *out_err_pos = pos;
                if (out_err_op) *out_err_op = op;
                if (out_ops) *out_ops = ops;
                return err;
            }
            pos = (uint16_t)(pos + sizeof(hf));
        } else if (op == COPROC_FB_OP_MESH_BATCH && pos + sizeof(coproc_fb_op_mesh_batch_t) <= length) {
            coproc_fb_op_mesh_batch_t mb; memcpy(&mb, payload + pos, sizeof(mb));
            pos = (uint16_t)(pos + sizeof(mb));
            const uint8_t *inst_bytes = NULL;
            uint32_t need = (uint32_t)mb.count * sizeof(coproc_mesh_inst_t);
            uint8_t err = COPROC_ERR_NONE;
            if (mb.flags & COPROC_MB_FLAG_ARENA_SRC) {
                uint16_t isz = 0;
                const uint8_t *sp = slot_ptr(ctx, mb.inst_slot, &isz);
                if (!sp) err = COPROC_ERR_BAD_SLOT;
                else if (mb.inst_off > isz || (uint32_t)(isz - mb.inst_off) < need) err = COPROC_ERR_BAD_LENGTH;
                else inst_bytes = sp + mb.inst_off;
            } else {
                if ((uint32_t)(length - pos) < need) err = COPROC_ERR_BAD_LENGTH;
                else { inst_bytes = payload + pos; pos = (uint16_t)(pos + need); }
            }
            if (!err) err = fb_mesh_batch(ctx, &mb, inst_bytes);
            if (err) {
                if (out_err_pos) *out_err_pos = pos;
                if (out_err_op) *out_err_op = op;
                if (out_ops) *out_ops = ops;
                return err;
            }
#endif
        } else {
            if (out_err_pos) *out_err_pos = pos;
            if (out_err_op) *out_err_op = op;
            if (out_ops) *out_ops = ops;
            return COPROC_ERR_BAD_OPCODE;
        }
        ops++;
    }
    if (out_ops) *out_ops = ops;
    return 0;
bad_length:
    if (out_err_pos) *out_err_pos = pos;
    if (out_err_op) *out_err_op = payload[pos];
    if (out_ops) *out_ops = ops;
    return COPROC_ERR_BAD_LENGTH;
}

#ifdef UN_COPROC_XTENSA_ASM
#define coproc_apply_patch un_asm_coproc_apply_patch
#else
static int coproc_apply_patch(uint8_t *dst, uint16_t dst_cap,
                              const uint8_t *src, uint16_t src_len, uint8_t mode) {
    uint16_t sp = 0u, dp = 0u;
    while (sp < src_len) {
        if ((uint16_t)(src_len - sp) < 2u) return -1;
        uint8_t skip = src[sp];
        uint8_t run  = src[sp + 1u];
        sp = (uint16_t)(sp + 2u);
        if ((uint32_t)dp + skip > dst_cap) return -1;
        dp = (uint16_t)(dp + skip);
        if ((uint16_t)(src_len - sp) < run || (uint32_t)dp + run > dst_cap) return -1;
        if (run) {
            if (mode == COPROC_PATCH_XOR_SPARSE) {
                for (uint8_t k = 0u; k < run; k++) dst[dp + k] ^= src[sp + k];
            } else {
                memcpy(dst + dp, src + sp, run);
            }
            dp = (uint16_t)(dp + run);
            sp = (uint16_t)(sp + run);
        }
    }
    return 0;
}
#endif

typedef struct {
    uint8_t *dst;
    uint16_t cap;
    uint16_t rsp_len;
    uint8_t  rsp_op;
    uint8_t  got;
    uint8_t  err_code;
} vm_dispatch_cap_t;

static vm_dispatch_cap_t *s_vm_disp_cap;

static void vm_dispatch_sink(void *user, uint8_t opcode, uint8_t seq,
                             const void *data, uint16_t len) {
    (void)user; (void)seq;
    vm_dispatch_cap_t *c = s_vm_disp_cap;
    if (!c) return;
    c->got = 1u;
    c->rsp_op = opcode;
    c->rsp_len = len;
    if (opcode == COPROC_RSP_ERROR && data && len >= 1u) {
        c->err_code = ((const uint8_t *)data)[0];
    }
    if (c->dst && data && len > 0u && c->cap > 0u) {
        uint16_t n = (len > c->cap) ? c->cap : len;
        memcpy(c->dst, data, n);
    }
}

static inline int32_t vm_fetch_u16_slow(coproc_ctx_t *ctx, uint32_t boff, void *plat_u,
                                        uint32_t *cur_base, const uint8_t **cur_ptr) {
    uint32_t line_base = boff & ~(uint32_t)(COPROC_VM_XIP_LINE_BYTES - 1u);
    uint8_t set = (uint8_t)((line_base >> COPROC_VM_XIP_LINE_SHIFT) & (COPROC_VM_XIP_SETS - 1u));
    uint8_t w0 = (uint8_t)(set * COPROC_VM_XIP_WAYS);
    uint8_t w1 = (uint8_t)(w0 + 1u);
    uint8_t hit;
    if (ctx->vm_xip_tag[w0] == line_base) {
        hit = w0;
        ctx->vm_xip_lru &= (uint8_t)~(1u << set); /* w0 is MRU */
    } else if (ctx->vm_xip_tag[w1] == line_base) {
        hit = w1;
        ctx->vm_xip_lru |= (uint8_t)(1u << set);  /* w1 is MRU */
    } else {
        if (ctx->vm_xip_tag[w0] == 0xFFFFFFFFu) hit = w0;
        else if (ctx->vm_xip_tag[w1] == 0xFFFFFFFFu) hit = w1;
        else hit = (ctx->vm_xip_lru & (1u << set)) ? w0 : w1;
        uint8_t *dst_line = ctx->vm_xip_cache + (size_t)hit * COPROC_VM_XIP_LINE_BYTES;
        uint32_t rem = ctx->vm_xip_bytes - line_base;
        uint16_t rlen = (rem > COPROC_VM_XIP_LINE_BYTES)
                      ? (uint16_t)COPROC_VM_XIP_LINE_BYTES : (uint16_t)rem;
        if (ctx->plat.flash_read_fn(plat_u, ctx->vm_xip_base + line_base, dst_line, rlen) != 0)
            return -1;
        ctx->vm_xip_tag[hit] = line_base;
        if (hit == w0) ctx->vm_xip_lru &= (uint8_t)~(1u << set);
        else           ctx->vm_xip_lru |= (uint8_t)(1u << set);
    }
    const uint8_t *lp = ctx->vm_xip_cache + (size_t)hit * COPROC_VM_XIP_LINE_BYTES;
    *cur_base = line_base;
    *cur_ptr = lp;
    return (int32_t)rd_u16(lp + (boff & (COPROC_VM_XIP_LINE_BYTES - 1u)));
}

static inline int32_t vm_fetch_u16(coproc_ctx_t *ctx, const uint8_t *cb, int is_xip,
                                   uint16_t pc, void *plat_u,
                                   uint32_t *cur_base, const uint8_t **cur_ptr) {
    uint32_t boff = (uint32_t)pc << 1;
    if (!is_xip) return (int32_t)rd_u16(cb + boff);
    uint32_t line_base = boff & ~(uint32_t)(COPROC_VM_XIP_LINE_BYTES - 1u);
    if (line_base == *cur_base) {
        return (int32_t)rd_u16((*cur_ptr) + (boff & (COPROC_VM_XIP_LINE_BYTES - 1u)));
    }
    return vm_fetch_u16_slow(ctx, boff, plat_u, cur_base, cur_ptr);
}

static inline int vm_ro_flash_rd(coproc_ctx_t *ctx, uint32_t addr, uint8_t *dst,
                                 uint16_t n, void *plat_u) {
    if (addr < COPROC_VM_RO_WINDOW_ADDR || !ctx->vm_ro_flash_bytes || !ctx->plat.flash_read_fn)
        return 0;
    uint32_t roff = addr - COPROC_VM_RO_WINDOW_ADDR;
    if (roff > ctx->vm_ro_flash_bytes || (ctx->vm_ro_flash_bytes - roff) < n)
        return 0;
    return (ctx->plat.flash_read_fn(plat_u, ctx->vm_ro_flash_base + roff, dst, n) == 0) ? 1 : 0;
}
/* Shared native CPU step/IRQ helpers used by both COPROC_CMD_CPU_* and
 * COPROC_VM_SYS_CPU_* so hybrid VM+CPU emulators run with 0 UART round-trips. */
#ifdef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static int coproc_step_active_cpu(coproc_ctx_t *ctx, uint32_t cycle_budget,
                                  coproc_rsp_cpu_result_t *out_res,
                                  uint8_t **out_mem, uint16_t *out_msz) {
    (void)ctx; (void)cycle_budget; (void)out_mem; (void)out_msz;
    if (out_res) memset(out_res, 0, sizeof(*out_res));
    return -1;
}
static int coproc_apply_cpu_irq(coproc_ctx_t *ctx, uint8_t irq_type, uint8_t vector) {
    (void)ctx; (void)irq_type; (void)vector;
    return -1;
}
#else
static int coproc_step_active_cpu(coproc_ctx_t *ctx, uint32_t cycle_budget,
                                  coproc_rsp_cpu_result_t *out_res,
                                  uint8_t **out_mem, uint16_t *out_msz) {
    uint16_t msz = 0u;
    uint8_t *mem = slot_ptr(ctx, ctx->cpu_mem_slot, &msz);
    int has_map = (ctx->cpu_ext && ctx->cpu_ext->mem_map_enabled) ? 1 : 0;
    if ((!mem && !has_map) || (ctx->engine_kind != COPROC_ENGINE_6502 &&
                               ctx->engine_kind != COPROC_ENGINE_Z80 &&
                               ctx->engine_kind != COPROC_ENGINE_68000 &&
                               ctx->engine_kind != COPROC_ENGINE_CP1610 &&
                               ctx->engine_kind != COPROC_ENGINE_6809)) {
        return -1;
    }
    if (out_mem) *out_mem = mem;
    if (out_msz) *out_msz = msz;
    coproc_beam_state_t *bm = (ctx->beam && ctx->beam->enabled) ? ctx->beam : NULL;
    uint8_t *tbase = NULL;
    if (bm) {
        bm->sync_hit = 0u; bm->tape_full = 0u; bm->eol_snapped = 0u;
        bm->tape_ptr = NULL; bm->tape_cap = 0u;
        if (bm->flags & COPROC_BEAM_FLAG_TAPE_ENABLE) {
            uint16_t tsz = 0u;
            tbase = slot_ptr(ctx, bm->tape_slot, &tsz);
            if (tbase && tsz >= 8u) {
                bm->tape_ptr = tbase + 4u;
                bm->tape_cap = (uint16_t)((tsz - 4u) / sizeof(coproc_beam_event_t));
                if (bm->ext_flags & COPROC_BEAM_EXT_VM_FLUSH) {
                    uint16_t max_cap = (bm->ext_flags & COPROC_BEAM_EXT_TAPE_256) ? 256u : 64u;
                    if (bm->tape_cap > max_cap) bm->tape_cap = max_cap;
                }
            }
        }
    }
    coproc_cpu_bus_t bus = {
        mem, msz, &ctx->pager, &ctx->mmio, ctx->plat.flash_read_fn, ctx->plat.user, bm, ctx->cpu_ext, 0u, 0u
    };
    ctx->pager.page_miss = 0;
    if (ctx->cpu_ext) ctx->cpu_ext->stop_reason = 0u;
    uint32_t cyc = 0u;
    memset(out_res, 0, sizeof(*out_res));
    if (ctx->engine_kind == COPROC_ENGINE_6502) {
        out_res->cpu_kind = COPROC_CPU_6502;
        cyc = coproc_6502_step(&ctx->exec.cpu6502, &bus, cycle_budget);
        out_res->status = ctx->pager.page_miss ? COPROC_CPU_STATUS_PAGE_MISS
                        : (ctx->cpu_ext && ctx->cpu_ext->stop_reason) ? ctx->cpu_ext->stop_reason
                        : (bm && bm->tape_full) ? COPROC_CPU_STATUS_TAPE_FULL
                        : (bm && bm->sync_hit)  ? COPROC_CPU_STATUS_SYNC_VIDEO
                        : (ctx->exec.cpu6502.halted ? COPROC_CPU_STATUS_HALTED : COPROC_CPU_STATUS_OK);
        out_res->pc = ctx->exec.cpu6502.pc; out_res->sp = ctx->exec.cpu6502.sp;
        out_res->a = ctx->exec.cpu6502.a; out_res->flags = ctx->exec.cpu6502.p;
    } else if (ctx->engine_kind == COPROC_ENGINE_Z80) {
        out_res->cpu_kind = COPROC_CPU_Z80;
        cyc = coproc_z80_step(&ctx->exec.cpuz80, &bus, cycle_budget);
        out_res->status = ctx->pager.page_miss ? COPROC_CPU_STATUS_PAGE_MISS
                        : (ctx->cpu_ext && ctx->cpu_ext->stop_reason) ? ctx->cpu_ext->stop_reason
                        : (ctx->exec.cpuz80.halted ? COPROC_CPU_STATUS_HALTED : COPROC_CPU_STATUS_OK);
        out_res->pc = ctx->exec.cpuz80.pc; out_res->sp = ctx->exec.cpuz80.sp;
        out_res->a = ctx->exec.cpuz80.a; out_res->flags = ctx->exec.cpuz80.f;
    } else if (ctx->engine_kind == COPROC_ENGINE_CP1610) {
        out_res->cpu_kind = COPROC_CPU_CP1610;
        cyc = coproc_cp1610_step(&ctx->exec.cp1610, &bus, cycle_budget);
        out_res->status = ctx->pager.page_miss ? COPROC_CPU_STATUS_PAGE_MISS
                        : (ctx->cpu_ext && ctx->cpu_ext->stop_reason) ? ctx->cpu_ext->stop_reason
                        : (ctx->exec.cp1610.halted ? COPROC_CPU_STATUS_HALTED : COPROC_CPU_STATUS_OK);
        out_res->pc = ctx->exec.cp1610.r[7];
        out_res->sp = ctx->exec.cp1610.r[6];
        out_res->a  = (uint8_t)(ctx->exec.cp1610.r[0] & 0xFFu);
        out_res->flags = ctx->exec.cp1610.flags;
    } else if (ctx->engine_kind == COPROC_ENGINE_6809) {
        out_res->cpu_kind = COPROC_CPU_6809;
        cyc = coproc_6809_step(&ctx->exec.cpu6809, &bus, cycle_budget);
        out_res->status = ctx->pager.page_miss ? COPROC_CPU_STATUS_PAGE_MISS
                        : (ctx->cpu_ext && ctx->cpu_ext->stop_reason) ? ctx->cpu_ext->stop_reason
                        : (ctx->exec.cpu6809.halted ? COPROC_CPU_STATUS_HALTED : COPROC_CPU_STATUS_OK);
        out_res->pc = ctx->exec.cpu6809.pc;
        out_res->sp = ctx->exec.cpu6809.s;
        out_res->a  = ctx->exec.cpu6809.a;
        out_res->flags = ctx->exec.cpu6809.cc;
#if COPROC_ENABLE_68K
    } else {
        out_res->cpu_kind = COPROC_CPU_68000;
        cyc = coproc_68k_step(&ctx->exec.cpu68k, &bus, cycle_budget);
        out_res->status = ctx->pager.page_miss ? COPROC_CPU_STATUS_PAGE_MISS
                        : (ctx->cpu_ext && ctx->cpu_ext->stop_reason) ? ctx->cpu_ext->stop_reason
                        : (ctx->exec.cpu68k.halted ? COPROC_CPU_STATUS_HALTED : COPROC_CPU_STATUS_OK);
        out_res->pc = (uint16_t)(ctx->exec.cpu68k.pc & 0xFFFFu);
        out_res->sp = (uint16_t)(ctx->exec.cpu68k.a[7] & 0xFFFFu);
        out_res->a = (uint8_t)(ctx->exec.cpu68k.d[0] & 0xFFu);
        out_res->flags = (uint8_t)(ctx->exec.cpu68k.sr & 0xFFu);
#endif
    }
#ifdef COPROC_MODEL_CYCLES
    {
        int fast = (bus.fast_rd_lim != 0u);
        uint32_t mult = (out_res->cpu_kind == COPROC_CPU_6502)   ? (fast ? COPROC_CYC_CPU_6502_FAST_GC : COPROC_CYC_CPU_6502_SLOW_GC)
                      : (out_res->cpu_kind == COPROC_CPU_Z80)    ? (fast ? COPROC_CYC_CPU_Z80_FAST_GC  : COPROC_CYC_CPU_Z80_SLOW_GC)
                      : (out_res->cpu_kind == COPROC_CPU_6809)   ? (fast ? COPROC_CYC_CPU_6809_FAST_GC : COPROC_CYC_CPU_6809_SLOW_GC)
                      : (out_res->cpu_kind == COPROC_CPU_CP1610) ? COPROC_CYC_CPU_CP1610_GC
                      : (fast ? COPROC_CYC_CPU_68K_FAST_GC : COPROC_CYC_CPU_68K_SLOW_GC);
        COPROC_ADD_CYC(ctx, cyc * mult + (ctx->pager.page_miss ? COPROC_CYC_CPU_PAGE_MISS : 0u));
    }
#endif
    if (bm && tbase) {
        uint16_t fline = bm->cyc_per_line
            ? (uint16_t)((bm->lines_per_frame
                ? (bm->beam_cyc % ((uint32_t)bm->cyc_per_line * bm->lines_per_frame))
                : bm->beam_cyc) / bm->cyc_per_line)
            : 0u;
        memcpy(tbase, &bm->tape_count, 2);
        memcpy(tbase + 2u, &fline, 2);
        bm->tape_ptr = NULL;
    }
    out_res->fault_page = ctx->pager.page_miss ? ctx->pager.fault_page
                        : (ctx->cpu_ext && ctx->cpu_ext->stop_reason) ? ctx->cpu_ext->trap_addr : 0u;
    out_res->cycles_run = cyc;
    return 0;
}

static int coproc_apply_cpu_irq(coproc_ctx_t *ctx, uint8_t irq_type, uint8_t vector) {
    if (ctx->engine_kind == COPROC_ENGINE_6502) {
        if (irq_type == COPROC_CPU_IRQ_NMI) ctx->exec.cpu6502.nmi_pending = 1;
        else if (irq_type == COPROC_CPU_IRQ_LEVEL_ON) ctx->exec.cpu6502.irq_level = 1;
        else if (irq_type == COPROC_CPU_IRQ_LEVEL_OFF) ctx->exec.cpu6502.irq_level = 0;
        else ctx->exec.cpu6502.irq_pending = 1;
    } else if (ctx->engine_kind == COPROC_ENGINE_Z80) {
        if (irq_type == COPROC_CPU_IRQ_NMI) ctx->exec.cpuz80.nmi_pending = 1;
        else { ctx->exec.cpuz80.irq_pending = 1; ctx->exec.cpuz80.irq_vec = vector; }
#if COPROC_ENABLE_68K
    } else if (ctx->engine_kind == COPROC_ENGINE_68000) {
        if (irq_type == COPROC_CPU_IRQ_NMI) ctx->exec.cpu68k.nmi_pending = 1;
        else { ctx->exec.cpu68k.irq_pending = 1; ctx->exec.cpu68k.irq_level = vector ? (uint8_t)(vector & 7u) : 1u; }
#endif
    } else if (ctx->engine_kind == COPROC_ENGINE_CP1610) {
        ctx->exec.cp1610.int_pending = 1u;
    } else if (ctx->engine_kind == COPROC_ENGINE_6809) {
        if (irq_type == COPROC_CPU_IRQ_NMI) {
            if (ctx->exec.cpu6809.nmi_armed) ctx->exec.cpu6809.nmi_pending = 1u;
        } else if (vector == 1u) {
            ctx->exec.cpu6809.firq_line = (irq_type == COPROC_CPU_IRQ_LEVEL_OFF) ? 0u : 1u;
        } else if (irq_type == COPROC_CPU_IRQ_LEVEL_OFF) {
            ctx->exec.cpu6809.irq_line = 0u;
        } else {
            ctx->exec.cpu6809.irq_line = 1u;
        }
    } else {
        return -1;
    }
    return 0;
}
#endif /* !CONFIG_ESPTOOLPY_FLASHSIZE_1MB */

/* The common instructions of a program held in RAM, with flags worked out only
 * when something reads them. Stops at anything else, with the machine exactly as
 * the general loop below expects it; that loop then does the one instruction.
 * The 1 MiB build has no room for it: the same results, at half the speed. */
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
#ifdef UN_COPROC_XTENSA_ASM
#define vm_run_fast un_asm_vm_run_fast
#else
#define VMF_O2 __attribute__((optimize("O2,no-tree-pre")))
/* p[i]: the chip has instructions for this that the compiler does not know how to use */
#ifdef __XTENSA__
static inline __attribute__((always_inline)) uint32_t vm_x2(uint32_t i, uint32_t b) {
    uint32_t q; __asm__("addx2 %0, %1, %2" : "=r"(q) : "r"(i), "r"(b)); return q;
}
static inline __attribute__((always_inline)) uint32_t vm_x4(uint32_t i, uint32_t b) {
    uint32_t q; __asm__("addx4 %0, %1, %2" : "=r"(q) : "r"(i), "r"(b)); return q;
}
#define VM_WORD(i)     (*(const uint16_t *)vm_x2((i), (uint32_t)code))
#define VM_REG(i)      ((int32_t *)vm_x4((i), (uint32_t)r))
#else
static uint32_t vm_x2(uint32_t i, uint32_t b) { return b + i * 2u; }
static uint32_t vm_x4(uint32_t i, uint32_t b) { return b + i * 4u; }
#define VM_WORD(i)     (code[i])
#define VM_REG(i)      (r + (i))
#endif
#define VM_RD          VM_REG((ins >> 8) & 15u)
#define VM_RA          VM_REG((ins >> 4) & 15u)
#define VM_RB          VM_REG(ins & 15u)
static VMF_O2 uint32_t vm_run_fast(coproc_vm_state_t *vm, const uint16_t *code, uint32_t cwords,
                                   uint8_t *data, uint32_t dsz, uint32_t fuel) {
    int32_t *r = vm->r;
    uint32_t left = fuel;
    /* Flags are those of fa - fb. If 'odd', that is only right for zero or not:
     * the rest is in alu_flags (1), or that of the sum fa = fx + something (2). */
    uint32_t fa = (vm->alu_flags & VM_FLAG_Z) ? 0u : 1u, fb = 0u, fx = 0u, odd = 1u;
    dsz &= ~3u; /* so that one comparison does for every size */
    if (r[0]) return 0u;
    while (left) {
        uint32_t pc = (uint16_t)r[15];
        if (__builtin_expect(pc >= cwords, 0)) break;
        uint32_t ins = VM_WORD(pc), x, y;
        int32_t *d, *s;
        pc++;
        r[15] = (int32_t)pc;
        switch (ins >> 12) {
            case COPROC_VM_OP_SYS:
                if (!((ins >> 8) & 15u)) goto undo;
                d = VM_RD;
                x = (uint32_t)*d; y = (uint32_t)(int32_t)(int8_t)ins;
            sum:
                fx = x; fa = x + y; fb = 0u; odd = 2u;
                if (d != r) *d = (int32_t)fa;
                break;
            case COPROC_VM_OP_LDI8:
                x = (uint32_t)(int32_t)(int8_t)ins;
                goto load;
            case COPROC_VM_OP_LDI16:
                if (__builtin_expect(pc >= cwords, 0)) goto undo;
                x = (uint32_t)(int32_t)(int16_t)VM_WORD(pc);
                if (((ins >> 8) & 15u) == 15u) goto undo;
                r[15] = (int32_t)(pc + 1u);
            load:
                d = VM_RD;
                if (d == r) break;
                fa = x; fb = 0u; odd = 0u; *d = (int32_t)x;
                break;
            case COPROC_VM_OP_ADD:
                x = (uint32_t)*VM_RA; y = (uint32_t)*VM_RB;
                d = VM_RD;
                goto sum;
            case COPROC_VM_OP_SUB:
                fa = (uint32_t)*VM_RA; fb = (uint32_t)*VM_RB; odd = 0u;
                d = VM_RD;
                if (d != r) *d = (int32_t)(fa - fb);
                break;
            case COPROC_VM_OP_BIT:
                d = VM_RD;
                x = (uint32_t)*d; y = (uint32_t)*VM_RA;
                switch (ins & 15u) {
                    case COPROC_VM_BIT_AND: x &= y; break;
                    case COPROC_VM_BIT_OR:  x |= y; break;
                    case COPROC_VM_BIT_XOR: x ^= y; break;
                    case COPROC_VM_BIT_NOT: x = ~y; break;
                    case COPROC_VM_BIT_SHL: x <<= (y & 31u); break;
                    case COPROC_VM_BIT_SHR: x >>= (y & 31u); break;
                    case COPROC_VM_BIT_ASR: x = (uint32_t)((int32_t)x >> (y & 31u)); break;
                    case COPROC_VM_BIT_MOV: x = y; break;
                    case COPROC_VM_BIT_MUL: x *= y; break;
                    case COPROC_VM_BIT_CMP: fa = x; fb = y; odd = 0u; goto next;
                    case COPROC_VM_BIT_SXTB: x = (uint32_t)(int32_t)(int8_t)y; break;
                    case COPROC_VM_BIT_ZXTH: x = y & 0xFFFFu; break;
                    default: goto undo;
                }
                fa = x; fb = 0u; odd = 0u;
                if (d != r) *d = (int32_t)x;
                break;
            case COPROC_VM_OP_LD8:
                x = (uint32_t)*VM_RA + (ins & 15u);
                d = VM_RD;
            ld8:
                if (__builtin_expect(x >= dsz, 0)) goto undo;
                x = data[x];
                goto put;
            case COPROC_VM_OP_LD16:
                x = vm_x2(ins & 15u, (uint32_t)*VM_RA);
                d = VM_RD;
            ld16:
                if (__builtin_expect(x >= dsz || (x & 1u), 0)) goto undo;
                x = (uint32_t)(int32_t)*(const int16_t *)(const void *)(data + x);
                goto put;
            case COPROC_VM_OP_LD32:
                x = vm_x4(ins & 15u, (uint32_t)*VM_RA);
                d = VM_RD;
            ld32:
                if (__builtin_expect(x >= dsz || (x & 3u), 0)) goto undo;
                x = *(const uint32_t *)(const void *)(data + x);
            put:
                if (d != r) *d = (int32_t)x;
                break;
            case COPROC_VM_OP_ST8:
                x = (uint32_t)*VM_RA + (ins & 15u);
                s = VM_RD;
            st8:
                if (__builtin_expect(x >= dsz, 0)) goto undo;
                data[x] = (uint8_t)*s;
                break;
            case COPROC_VM_OP_ST16:
                x = vm_x2(ins & 15u, (uint32_t)*VM_RA);
                s = VM_RD;
            st16:
                if (__builtin_expect(x >= dsz || (x & 1u), 0)) goto undo;
                *(uint16_t *)(void *)(data + x) = (uint16_t)*s;
                break;
            case COPROC_VM_OP_ST32:
                x = vm_x4(ins & 15u, (uint32_t)*VM_RA);
                s = VM_RD;
            st32:
                if (__builtin_expect(x >= dsz || (x & 3u), 0)) goto undo;
                *(uint32_t *)(void *)(data + x) = (uint32_t)*s;
                break;
            case COPROC_VM_OP_BR:
                y = (uint32_t)(int32_t)(int8_t)ins; x = (ins >> 8) & 15u;
            branch:
                if (x == COPROC_VM_BR_EQ) { if (fa != fb) break; }
                else if (x == COPROC_VM_BR_NE) { if (fa == fb) break; }
                else if (x != COPROC_VM_BR_ALWAYS) {
                    if (odd) {
                        if (odd == 2u) vm_set_add(vm, fx, fa - fx, fa);
                    odd_br:
                        odd = 1u;
                        if (!vm_cond_true(vm, (uint8_t)x)) break;
                    } else switch (x) {
                        case COPROC_VM_BR_LT: if ((int32_t)fa >= (int32_t)fb) goto next; break;
                        case COPROC_VM_BR_GE: if ((int32_t)fa < (int32_t)fb) goto next; break;
                        case COPROC_VM_BR_GT: if ((int32_t)fa <= (int32_t)fb) goto next; break;
                        case COPROC_VM_BR_LE: if ((int32_t)fa > (int32_t)fb) goto next; break;
                        case COPROC_VM_BR_LO: if (fa >= fb) goto next; break;
                        case COPROC_VM_BR_HS: if (fa < fb) goto next; break;
                        case COPROC_VM_BR_HI: if (fa <= fb) goto next; break;
                        case COPROC_VM_BR_LS: if (fa > fb) goto next; break;
                        default: vm_set_sub(vm, fa, fb, fa - fb); goto odd_br;
                    }
                }
                r[15] = (int32_t)(pc + y);
                break;
            case COPROC_VM_OP_CALL:
                x = (ins >> 8) & 15u;
                if (x == COPROC_VM_CALL_RET) {
                    x = (uint32_t)r[13];
                    if (__builtin_expect(x >= dsz || (x & 1u), 0)) goto undo;
                    r[15] = *(const uint16_t *)(const void *)(data + x); r[13] = (int32_t)(x + 2u);
                    break;
                }
                y = (uint32_t)(int32_t)(int8_t)ins;
                if (x == COPROC_VM_CALL_REL) goto call;
                if (__builtin_expect(pc >= cwords, 0)) goto undo;
                y = (uint32_t)(int32_t)(int16_t)VM_WORD(pc); /* the others have a second word */
                if (x == COPROC_VM_EXT_BR16) { x = ins & 15u; y++; r[15] = (int32_t)(pc + 1u); goto branch; }
                if (x == COPROC_VM_EXT_CALL16) {
                    y++; pc++;
                call:
                    x = (uint32_t)r[13] - 2u;
                    if (x >= dsz || (x & 1u)) { pc = (uint32_t)r[15]; goto undo; }
                    *(uint16_t *)(void *)(data + x) = (uint16_t)pc; r[13] = (int32_t)x;
                    r[15] = (int32_t)((uint32_t)r[15] + y);
                    break;
                }
                if (x == COPROC_VM_EXT_LDI32) {
                    if (pc + 1u >= cwords) goto undo;
                    x = (y & 0xFFFFu) | ((uint32_t)VM_WORD(pc + 1u) << 16);
                    r[15] = (int32_t)(pc + 2u); fa = x; fb = 0u; odd = 0u;
                    d = VM_RB;
                    goto put;
                }
                if (x < COPROC_VM_EXT_LD8 || x > COPROC_VM_EXT_LD16U) goto undo;
                r[15] = (int32_t)(pc + 1u); /* from here 'undo' still knows the way back */
                y += (uint32_t)*VM_RB; d = s = VM_RA;
                switch (x) {
                    case COPROC_VM_EXT_LD8:  x = y; goto ld8;
                    case COPROC_VM_EXT_LD16: x = y; goto ld16;
                    case COPROC_VM_EXT_LD32: x = y; goto ld32;
                    case COPROC_VM_EXT_ST8:  x = y; goto st8;
                    case COPROC_VM_EXT_ST16: x = y; goto st16;
                    case COPROC_VM_EXT_ST32: x = y; goto st32;
                    default: /* LD8S, LD16U */
                        if (y >= dsz) goto undo;
                        if (x == COPROC_VM_EXT_LD8S) x = (uint32_t)(int32_t)(int8_t)data[y];
                        else if (y & 1u) goto undo;
                        else x = *(const uint16_t *)(const void *)(data + y);
                        goto put;
                }
            default:
            undo:
                r[15] = (int32_t)(pc - 1u); goto out;
        }
    next:
        left--;
    }
out:
    if (!odd) vm_set_sub(vm, fa, fb, fa - fb);
    else if (odd == 2u) vm_set_add(vm, fx, fa - fx, fa);
    return fuel - left;
}
#endif /* !UN_COPROC_XTENSA_ASM */
#endif

static COPROC_NOINLINE uint8_t vm_exec_fb_prim(coproc_ctx_t *ctx, const coproc_vm_state_t *vm) {
    if (!ctx->fb_pixels) return COPROC_ERR_ARENA_OOM;
    COPROC_ADD_CYC(ctx, COPROC_CYC_VM_SYS_FB_PRIM);
    uint32_t p1 = (uint32_t)vm->r[1];
    uint8_t pop = (uint8_t)(p1 & 0xFFu);
    uint8_t pcol = (uint8_t)((p1 >> 8) & 0xFFu);
    uint8_t pflg = (uint8_t)((p1 >> 16) & 0xFFu);
    int32_t r2 = vm->r[2], r3 = vm->r[3], r4 = vm->r[4], r5 = vm->r[5];
    switch (pop) {
        case COPROC_VM_PRIM_CLEAR:  fb_clear_all(ctx, pcol); break;
        case COPROC_VM_PRIM_PIXEL:  fb_put(ctx, (int16_t)r2, (int16_t)r3, pcol); break;
        case COPROC_VM_PRIM_RECT:   fb_rect(ctx, (int16_t)r2, (int16_t)r3, (uint16_t)r4, (uint16_t)r5, pcol); break;
        case COPROC_VM_PRIM_LINE:   fb_line(ctx, (int16_t)r2, (int16_t)r3, (int16_t)r4, (int16_t)r5, pcol); break;
        case COPROC_VM_PRIM_CIRCLE: fb_circle(ctx, (int16_t)r2, (int16_t)r3, (uint8_t)r4, pcol, pflg); break;
        case COPROC_VM_PRIM_TRI:
            fb_tri_z(ctx,
                     (int16_t)((uint32_t)r2 & 0xFFFFu), (int16_t)((uint32_t)r2 >> 16),
                     (int16_t)((uint32_t)r3 & 0xFFFFu), (int16_t)((uint32_t)r3 >> 16),
                     (int16_t)((uint32_t)r4 & 0xFFFFu), (int16_t)((uint32_t)r4 >> 16),
                     pcol, (pflg & 1u) ? (int)(uint8_t)r5 : -1);
            break;
        case COPROC_VM_PRIM_CLIP:   fb_set_clip(ctx, (int16_t)r2, (int16_t)r3, (uint16_t)r4, (uint16_t)r5); break;
        case COPROC_VM_PRIM_BLEND:
            ctx->blend_mode = pcol; ctx->blend_flags = pflg; ctx->blend_tint = (uint8_t)r2;
            break;
        default: return COPROC_ERR_BAD_OPCODE;
    }
    return 0u;
}

static COPROC_NOINLINE int vm_range_ok(uint32_t off, uint32_t len, uint16_t dsz) {
    return off <= dsz && (uint32_t)(dsz - off) >= len;
}

static COPROC_NOINLINE int32_t vm_exec_xform(coproc_ctx_t *ctx, coproc_vm_state_t *vm,
                                             uint8_t *data, uint16_t dsz) {
    uint32_t p1 = (uint32_t)vm->r[1];
    uint8_t sub = (uint8_t)(p1 & 0xFFu);
    COPROC_ADD_CYC(ctx, COPROC_CYC_VM_SYS_XFORM_BASE);
    if (sub == COPROC_VM_XFORM_MAT) {
        uint32_t moff = (uint32_t)vm->r[2], coff = (uint32_t)vm->r[3];
        if (!vm_range_ok(moff, 48u, dsz) || !vm_range_ok(coff, sizeof(coproc_vm_xform_mat_t), dsz))
            return -(int32_t)COPROC_ERR_BAD_LENGTH;
        coproc_vm_xform_mat_t cfg;
        memcpy(&cfg, data + coff, sizeof(cfg));
        cp_v3_t m[5];
        uint16_t ang[5] = { cfg.roll, cfg.pitch, cfg.yaw, cfg.cam_yaw, cfg.cam_pitch };
        mat3_build(m, NULL, cfg.dx, cfg.dy, cfg.dz, ang, 0, 0, 0,
                   cfg.scale_q8 ? cfg.scale_q8 : 256u);
        memcpy(data + moff, m, 48u);
        return 0;
    }
    if (sub != COPROC_VM_XFORM_BATCH && sub != COPROC_VM_XFORM_TRI3D)
        return -(int32_t)COPROC_ERR_BAD_OPCODE;
    uint32_t coff = (uint32_t)vm->r[2];
    if (!vm_range_ok(coff, sizeof(coproc_vm_xform_batch_t), dsz))
        return -(int32_t)COPROC_ERR_BAD_LENGTH;
    coproc_vm_xform_batch_t cfg;
    memcpy(&cfg, data + coff, sizeof(cfg));
    uint8_t flg = (uint8_t)(p1 >> (sub == COPROC_VM_XFORM_BATCH ? 8 : 16));
    uint8_t stride = (flg & (sub == COPROC_VM_XFORM_BATCH ? COPROC_VM_XF_STRIDE8 : COPROC_VM_XF_TRI_STRIDE8)) ? 8u : 6u;
    if (!vm_range_ok(cfg.mat_off, 48u, dsz) ||
        !vm_range_ok(cfg.src_off, (uint32_t)cfg.count * stride, dsz) ||
        !vm_range_ok(cfg.dst_off, (uint32_t)cfg.count * sizeof(mesh_vtx_t), dsz))
        return -(int32_t)COPROC_ERR_BAD_LENGTH;
    cp_v3_t m[4];
    memcpy(m, data + cfg.mat_off, 48u);
    int32_t near_z = cfg.near_z < 1 ? 1 : cfg.near_z;
    int32_t proj[5] = { cfg.focal_x, cfg.focal_y, cfg.half_w, cfg.half_h, near_z };
    if (sub == COPROC_VM_XFORM_BATCH) {
        COPROC_ADD_CYC(ctx, (uint32_t)cfg.count * COPROC_CYC_VM_SYS_XFORM_VERT);
        int32_t zmm[2] = { INT32_MAX, INT32_MIN };
        uint8_t *sp = data + cfg.src_off, *dp = data + cfg.dst_off;
        if ((((uintptr_t)sp & 1u) | ((uintptr_t)dp & 3u)) == 0u) {
            mesh_proj_batch(m, sp, cfg.count, stride, proj, (mesh_vtx_t *)(void *)dp, zmm);
        } else {
            for (uint16_t i = 0; i < cfg.count; i++, sp += stride, dp += sizeof(mesh_vtx_t)) {
                int16_t v[3]; mesh_vtx_t out; int32_t zm1[2];
                memcpy(v, sp, 6u);
                mesh_proj_batch(m, v, 1u, 6u, proj, &out, zm1);
                memcpy(dp, &out, sizeof(out));
                if (zm1[0] < zmm[0]) zmm[0] = zm1[0];
                if (zm1[1] > zmm[1]) zmm[1] = zm1[1];
            }
        }
        vm->r[2] = zmm[0]; vm->r[3] = zmm[1];
        return 0;
    }
    if (!ctx->fb_pixels) return -(int32_t)COPROC_ERR_ARENA_OOM;
    uint8_t color = (uint8_t)((p1 >> 8) & 0xFFu);
    uint8_t cull = (flg & COPROC_VM_XF_TRI_CULL) ? 1u : 0u;
    int depth = (flg & COPROC_VM_XF_TRI_ZBUF) ? (int)(uint8_t)(vm->r[5] & 0xFF) : -1;
    unsigned n = (flg & COPROC_VM_XF_TRI_QUAD) ? 4u : 3u;
    uint16_t idx[4] = {
        (uint16_t)((uint32_t)vm->r[3] & 0xFFFFu), (uint16_t)((uint32_t)vm->r[3] >> 16),
        (uint16_t)((uint32_t)vm->r[4] & 0xFFFFu), (uint16_t)((uint32_t)vm->r[4] >> 16)
    };
    mesh_vtx_t c[4];
    unsigned in = 0;
    for (unsigned k = 0; k < n; k++) {
        if (idx[k] >= cfg.count) return -(int32_t)COPROC_ERR_BAD_LENGTH;
        memcpy(&c[k], data + cfg.dst_off + (uint32_t)idx[k] * sizeof(mesh_vtx_t), sizeof(c[k]));
        in += (c[k].z >= near_z);
    }
    int drawn = 0;
    if (in == n) {
        for (unsigned j = 2; j < n; j++)
            drawn += mesh_tri_z(ctx, &c[0], &c[j - 1u], &c[j], color, cull, depth);
    } else if (in) {
        int16_t rv[4][3];
        for (unsigned k = 0; k < n; k++)
            memcpy(rv[k], data + cfg.src_off + (uint32_t)idx[k] * stride, 6u);
        for (unsigned j = 2; j < n; j++)
            drawn += clip_draw_tri3d(ctx, m, rv[0], rv[j - 1u], rv[j], proj, color, cull, depth);
    }
    return drawn;
}

static uint8_t vm_run_core(coproc_ctx_t *ctx, coproc_vm_state_t *vm,
                           uint16_t fuel, uint16_t *out_steps, uint8_t *out_fault,
                           void *plat_u) {
    uint16_t csz = 0, dsz = 0;
    int is_xip = (vm->code_slot == COPROC_SLOT_VM_XIP);
    const uint8_t *cb = NULL;
    uint32_t cwords = 0;
    uint32_t cur_xip_base = 0xFFFFFFFFu;
    const uint8_t *cur_xip_ptr = NULL;
    uint8_t *data = slot_ptr(ctx, vm->data_slot, &dsz);
    if (!data) { *out_fault = 10; return COPROC_VM_STATUS_FAULT; }
    if (is_xip) {
        if (!ctx->plat.flash_read_fn || ctx->vm_xip_bytes < 2u) {
            *out_fault = 10; return COPROC_VM_STATUS_FAULT;
        }
        if (!ctx->vm_xip_cache) {
            ctx->vm_xip_cache = (uint8_t *)cp_alloc(ctx, COPROC_VM_XIP_LINES * COPROC_VM_XIP_LINE_BYTES);
            if (!ctx->vm_xip_cache) { *out_fault = 10; return COPROC_VM_STATUS_FAULT; }
            coproc_vm_xip_invalidate(ctx);
        }
        cwords = ctx->vm_xip_bytes >> 1;
    } else {
        cb = slot_ptr(ctx, vm->code_slot, &csz);
        if (!cb) { *out_fault = 10; return COPROC_VM_STATUS_FAULT; }
        cwords = (uint32_t)(csz >> 1);
    }
    uint16_t steps = 0;
    uint8_t status = COPROC_VM_STATUS_NO_FUEL;
    *out_fault = 0;
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
    int fast_ok = !is_xip && !((uintptr_t)cb & 1u) && !((uintptr_t)data & 3u);
#endif
    while (steps < fuel) {
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        if (fast_ok) {
            steps = (uint16_t)(steps + vm_run_fast(vm, (const uint16_t *)(const void *)cb, cwords, data, dsz, (uint32_t)fuel - steps));
            if (steps >= fuel) break;
        }
#endif
        uint16_t pc = (uint16_t)vm->r[15];
        if ((uint32_t)pc >= cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; break; }
        int32_t w0 = vm_fetch_u16(ctx, cb, is_xip, pc, plat_u, &cur_xip_base, &cur_xip_ptr);
        if (w0 < 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; break; }
        uint16_t ins = (uint16_t)w0;
        vm->r[15] = pc + 1;
        steps++;
        uint8_t op = (uint8_t)(ins >> 12);
        uint8_t rd = (uint8_t)((ins >> 8) & 0x0Fu);
        uint8_t ra = (uint8_t)((ins >> 4) & 0x0Fu);
        uint8_t rb = (uint8_t)(ins & 0x0Fu);
        uint8_t imm8 = (uint8_t)(ins & 0xFFu);
        switch (op) {
            case COPROC_VM_OP_SYS:
                if (rd) {
                    uint32_t ua = (uint32_t)vm->r[rd];
                    uint32_t ub = (uint32_t)(int32_t)(int8_t)imm8;
                    uint32_t ur = ua + ub;
                    vm->r[rd] = (int32_t)ur;
                    vm_set_add(vm, ua, ub, ur);
                } else {
                    if (imm8 == COPROC_VM_SYS_HALT)  { status = COPROC_VM_STATUS_HALTED;  goto done; }
                    if (imm8 == COPROC_VM_SYS_YIELD) { status = COPROC_VM_STATUS_YIELDED; goto done; }
                    if (imm8 == COPROC_VM_SYS_FB_DRAW) {
                        uint32_t off = (uint32_t)vm->r[1];
                        uint32_t len = (uint32_t)vm->r[2];
                        if (len > 65535u || off > dsz || (uint32_t)(dsz - off) < len) {
                            status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done;
                        }
                        if (!len) { vm->r[1] = 0; break; }
                        uint16_t ops = 0;
                        uint8_t err = coproc_exec_fb_draw(ctx, data + off, (uint16_t)len, NULL, NULL, &ops);
                        vm->r[1] = err;
                        if (ops > (uint16_t)(fuel - steps)) steps = fuel;
                        else steps = (uint16_t)(steps + ops);
                    } else if (imm8 == COPROC_VM_SYS_FB_PRIM) {
                        vm->r[1] = vm_exec_fb_prim(ctx, vm);
                    } else if (imm8 == COPROC_VM_SYS_XFORM) {
                        vm->r[1] = vm_exec_xform(ctx, vm, data, dsz);
                    } else if (imm8 == COPROC_VM_SYS_APU_WRITE) {
                        uint32_t off = (uint32_t)vm->r[1];
                        uint32_t len = (uint32_t)vm->r[2];
                        if (len > 65535u || off > dsz || (uint32_t)(dsz - off) < len) {
                            status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done;
                        }
                        vm->r[1] = len ? coproc_exec_apu_write(ctx, data + off, (uint16_t)len) : 0u;
                    } else if (imm8 == COPROC_VM_SYS_RAND) {
                        uint32_t r = ctx->plat.trng_fn
                                   ? ctx->plat.trng_fn(plat_u)
                                   : (0x9E3779B9u ^ ((uint32_t)steps << 7) ^ (uint32_t)vm->r[1]);
                        vm->r[1] = (int32_t)r;
                    } else if (imm8 == COPROC_VM_SYS_MATH) {
                        uint32_t mop = (uint32_t)vm->r[1];
                        if (mop == 0u) vm->r[1] = sin_q14((uint16_t)vm->r[2]);
                        else if (mop == 1u) vm->r[1] = cos_q14((uint16_t)vm->r[2]);
                        else if (mop == 2u) vm->r[1] = (int32_t)isqrt32((uint32_t)vm->r[2]);
                        else if (mop == 3u) {
                            int32_t a = vm->r[2], b = vm->r[3];
                            vm->r[1] = (int32_t)isqrt32((uint32_t)(a * a + b * b));
                        } else if (mop == 4u) {
                            vm->r[1] = (int32_t)atan2_q16(vm->r[2], vm->r[3]);
                        } else vm->r[1] = 0;
                    } else if (imm8 == COPROC_VM_SYS_FLASH_READ) {
                        uint32_t foff = (uint32_t)vm->r[1];
                        uint32_t doff = (uint32_t)vm->r[2];
                        uint32_t len  = (uint32_t)vm->r[3];
                        if (len == 0u) {
                            vm->r[1] = 0;
                        } else if (len > 65535u || doff > dsz || (uint32_t)(dsz - doff) < len) {
                            status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done;
                        } else if (!ctx->plat.flash_read_fn) {
                            vm->r[1] = COPROC_ERR_UNSUPPORTED;
                        } else if (ctx->plat.flash_read_fn(plat_u, foff, data + doff, (uint16_t)len) != 0) {
                            vm->r[1] = COPROC_ERR_FLASH_RANGE;
                        } else {
                            vm->r[1] = 0;
                        }
                    } else if (imm8 == COPROC_VM_SYS_DISPATCH) {
                        uint8_t  cop  = (uint8_t)(vm->r[1] & 0xFF);
                        uint32_t ioff = (uint32_t)vm->r[2];
                        uint32_t ilen = (uint32_t)vm->r[3];
                        uint32_t ooff = (uint32_t)vm->r[4];
                        uint32_t ocap = (uint32_t)vm->r[5];
                        if (s_vm_disp_cap != NULL ||
                            cop == COPROC_CMD_VM_STEP || cop == COPROC_CMD_VM_FIBER_STEP ||
                            cop == COPROC_CMD_VM_CONFIG || cop == COPROC_CMD_EXEC_CHAIN ||
                            cop == COPROC_CMD_ARENA_RESET || cop == COPROC_CMD_EXIT) {
                            vm->r[1] = -(int32_t)COPROC_ERR_BAD_OPCODE;
                            vm->r[2] = COPROC_RSP_ERROR;
                        } else if (ilen > COPROC_MAX_PAYLOAD || ioff > dsz || (uint32_t)(dsz - ioff) < ilen ||
                                   ocap > dsz || ooff > dsz || (uint32_t)(dsz - ooff) < ocap) {
                            status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done;
                        } else {
                            uint8_t *in_copy = NULL;
                            const uint8_t *in_ptr = ilen ? (data + ioff) : NULL;
                            if (ilen && ocap && ioff < ooff + ocap && ooff < ioff + ilen) {
                                in_copy = (uint8_t *)cp_alloc(ctx, ilen);
                                if (!in_copy) {
                                    vm->r[1] = -(int32_t)COPROC_ERR_ARENA_OOM;
                                    vm->r[2] = COPROC_RSP_ERROR;
                                    break;
                                }
                                memcpy(in_copy, in_ptr, ilen);
                                in_ptr = in_copy;
                            }
                            vm_dispatch_cap_t cap = { ocap ? (data + ooff) : NULL, (uint16_t)ocap, 0u, 0u, 0u, 0u };
                            vm_dispatch_cap_t *prev_cap = s_vm_disp_cap;
                            s_vm_disp_cap = &cap;
                            coproc_hdr_t dhdr = { COPROC_SYNC_MAGIC, cop, 0u, 0u, (uint16_t)ilen };
                            coproc_handle_packet(ctx, &dhdr, in_ptr, vm_dispatch_sink);
                            s_vm_disp_cap = prev_cap;
                            cp_free(ctx, in_copy);
                            cur_xip_base = 0xFFFFFFFFu;
                            if (cap.got && cap.rsp_op == COPROC_RSP_ERROR) {
                                vm->r[1] = -(int32_t)(cap.err_code ? cap.err_code : COPROC_ERR_BAD_OPCODE);
                                vm->r[2] = COPROC_RSP_ERROR;
                            } else {
                                vm->r[1] = (int32_t)cap.rsp_len;
                                vm->r[2] = (int32_t)cap.rsp_op;
                            }
                        }
} else if (imm8 == COPROC_VM_SYS_RO_BASE) {
                        uint32_t foff = (uint32_t)vm->r[1];
                        uint32_t flen = (uint32_t)vm->r[2];
                        if (flen == 0u) {
                            ctx->vm_ro_flash_base = 0u;
                            ctx->vm_ro_flash_bytes = 0u;
                            vm->r[1] = 0;
                        } else if (!ctx->plat.flash_read_fn) {
                            vm->r[1] = COPROC_ERR_UNSUPPORTED;
                        } else {
                            ctx->vm_ro_flash_base = foff;
                            ctx->vm_ro_flash_bytes = flen;
                            vm->r[1] = 0;
                        }
                    } else if (imm8 == COPROC_VM_SYS_MEMOP) {
                        uint32_t raw_op = (uint32_t)vm->r[1];
                        uint8_t mop = (uint8_t)(raw_op & 0xFFu);
                        uint32_t dst_o = (uint32_t)vm->r[2];
                        uint32_t src_v = (uint32_t)vm->r[3];
                        uint32_t n = (uint32_t)vm->r[4];
                        if (mop == COPROC_VM_MEMOP_MEMCPY) {
                            if (dst_o > dsz || (uint32_t)(dsz - dst_o) < n ||
                                src_v > dsz || (uint32_t)(dsz - src_v) < n) {
                                status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done;
                            }
                            if (n) memmove(data + dst_o, data + src_v, n);
                            vm->r[1] = 0;
                        } else if (mop == COPROC_VM_MEMOP_MEMSET) {
                            if (dst_o > dsz || (uint32_t)(dsz - dst_o) < n) {
                                status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done;
                            }
                            if (n) memset(data + dst_o, (int)(src_v & 0xFFu), n);
                            vm->r[1] = 0;
                        } else if (mop == COPROC_VM_MEMOP_MEMCMP) {
                            if (dst_o > dsz || (uint32_t)(dsz - dst_o) < n ||
                                src_v > dsz || (uint32_t)(dsz - src_v) < n) {
                                status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done;
                            }
                            vm->r[1] = n ? memcmp(data + dst_o, data + src_v, n) : 0;
                        } else if (mop == COPROC_VM_MEMOP_SLOT_COPY) {
                            uint8_t s_sl = (uint8_t)((raw_op >> 8) & 0xFFu);
                            uint8_t d_sl = (uint8_t)((raw_op >> 16) & 0xFFu);
                            if (s_sl == 0xFFu) s_sl = vm->data_slot;
                            if (d_sl == 0xFFu) d_sl = vm->data_slot;
                            uint16_t s_sz = 0u, d_sz = 0u;
                            uint8_t *sp = slot_ptr(ctx, s_sl, &s_sz);
                            uint8_t *dp = slot_ptr(ctx, d_sl, &d_sz);
                            if (!sp || !dp || dst_o > d_sz || (uint32_t)(d_sz - dst_o) < n ||
                                src_v > s_sz || (uint32_t)(s_sz - src_v) < n) {
                                status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done;
                            }
                            if (n) memmove(dp + dst_o, sp + src_v, n);
                            vm->r[1] = 0;
                        } else if (mop == COPROC_VM_MEMOP_CRC32) {
                            if (dst_o > dsz || (uint32_t)(dsz - dst_o) < src_v) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            vm->r[1] = (int32_t)crc32_ieee(data + dst_o, src_v);
                        } else if (mop == COPROC_VM_MEMOP_LUT_REMAP) {
                            if (dst_o > dsz || (uint32_t)(dsz - dst_o) < n || src_v > dsz || (uint32_t)(dsz - src_v) < 256u) {
                                status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done;
                            }
                            const uint8_t *lut = data + src_v;
                            uint8_t *dp = data + dst_o;
                            for (uint32_t k = 0u; k < n; k++) dp[k] = lut[dp[k]];
                            vm->r[1] = 0;
                        } else if (mop == COPROC_VM_MEMOP_FIND_BYTE) {
                            if (dst_o > dsz || (uint32_t)(dsz - dst_o) < n) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            const uint8_t *sp = data + dst_o;
                            uint8_t needle = (uint8_t)(src_v & 0xFFu);
                            int32_t found = -1;
                            for (uint32_t k = 0u; k < n; k++) {
                                if (sp[k] == needle) { found = (int32_t)k; break; }
                            }
                            vm->r[1] = found;
                        } else {
                            vm->r[1] = -1;
                        }
                    } else if (imm8 == COPROC_VM_SYS_CPU_STEP) {
                        coproc_rsp_cpu_result_t cres;
                        if (coproc_step_active_cpu(ctx, (uint32_t)vm->r[1], &cres, NULL, NULL) == 0) {
                            vm->r[1] = (int32_t)cres.cycles_run;
                            vm->r[2] = (int32_t)((uint32_t)cres.status | ((uint32_t)cres.fault_page << 16));
                        } else {
                            vm->r[1] = -1;
                            vm->r[2] = COPROC_CPU_STATUS_FAULT;
                        }
                    } else if (imm8 == COPROC_VM_SYS_CPU_IRQ) {
                        vm->r[1] = coproc_apply_cpu_irq(ctx, (uint8_t)vm->r[1], (uint8_t)vm->r[2]);
                    } else if (imm8 == COPROC_VM_SYS_NET) {
                        if (!ctx->plat.vm_net_fn) {
                            vm->r[1] = -38;
                        } else {
                            uint8_t nop = (uint8_t)((uint32_t)vm->r[1] & 0xFFu);
                            uint32_t a = (uint32_t)vm->r[2];
                            uint32_t b = (uint32_t)vm->r[3];
                            uint32_t c = (uint32_t)vm->r[4];
                            uint8_t *nbuf = NULL;
                            uint32_t nlen = 0u;
                            if (nop == COPROC_VM_NET_SEND || nop == COPROC_VM_NET_RECV) {
                                if (a > dsz || (uint32_t)(dsz - a) < b) {
                                    status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done;
                                }
                                nbuf = data + a;
                                nlen = b;
                            }
                            vm->r[1] = ctx->plat.vm_net_fn(plat_u, nop, a, b, c, nbuf, nlen);
                        }
                    }
                }
                break;
            case COPROC_VM_OP_LDI8:
                if (rd) { vm->r[rd] = (int8_t)imm8; vm_set_zn(vm, vm->r[rd]); }
                break;
            case COPROC_VM_OP_LDI16: {
                if ((uint32_t)(uint16_t)vm->r[15] >= cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                int32_t w1 = vm_fetch_u16(ctx, cb, is_xip, (uint16_t)vm->r[15], plat_u, &cur_xip_base, &cur_xip_ptr);
                if (w1 < 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                if (rd) { vm->r[rd] = (int16_t)(uint16_t)w1; vm_set_zn(vm, vm->r[rd]); }
                vm->r[15]++;
                break;
            }
            case COPROC_VM_OP_ADD: {
                uint32_t ua = (uint32_t)vm->r[ra], ub = (uint32_t)vm->r[rb];
                uint32_t ur = ua + ub;
                if (rd) vm->r[rd] = (int32_t)ur;
                vm_set_add(vm, ua, ub, ur);
                break;
            }
            case COPROC_VM_OP_SUB: {
                uint32_t ua = (uint32_t)vm->r[ra], ub = (uint32_t)vm->r[rb];
                uint32_t ur = ua - ub;
                if (rd) vm->r[rd] = (int32_t)ur;
                vm_set_sub(vm, ua, ub, ur);
                break;
            }
            case COPROC_VM_OP_MULQ16: {
                int32_t res = (int32_t)(((int64_t)vm->r[ra] * vm->r[rb]) >> 16);
                if (rd) vm->r[rd] = res;
                vm_set_zn(vm, res);
                break;
            }
            case COPROC_VM_OP_DIVQ16: {
                if (vm->r[rb] == 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 2; goto done; }
                int32_t res = (int32_t)(((int64_t)vm->r[ra] << 16) / vm->r[rb]);
                if (rd) vm->r[rd] = res;
                vm_set_zn(vm, res);
                break;
            }
            case COPROC_VM_OP_BIT: {
                int32_t res = 0;
                uint32_t sh = (uint32_t)vm->r[ra] & 31u;
                switch (rb) {
                    case COPROC_VM_BIT_AND: res = vm->r[rd] & vm->r[ra]; break;
                    case COPROC_VM_BIT_OR:  res = vm->r[rd] | vm->r[ra]; break;
                    case COPROC_VM_BIT_XOR: res = vm->r[rd] ^ vm->r[ra]; break;
                    case COPROC_VM_BIT_NOT: res = ~vm->r[ra]; break;
                    case COPROC_VM_BIT_SHL: res = (int32_t)((uint32_t)vm->r[rd] << sh); break;
                    case COPROC_VM_BIT_SHR: res = (int32_t)((uint32_t)vm->r[rd] >> sh); break;
                    case COPROC_VM_BIT_ASR: res = vm->r[rd] >> sh; break;
                    case COPROC_VM_BIT_MOV: res = vm->r[ra]; break;
                    case COPROC_VM_BIT_CMP: {
                        uint32_t ua = (uint32_t)vm->r[rd], ub = (uint32_t)vm->r[ra];
                        vm_set_sub(vm, ua, ub, ua - ub);
                        break;
                    }
                    case COPROC_VM_BIT_MUL:
                        res = (int32_t)((uint32_t)vm->r[rd] * (uint32_t)vm->r[ra]);
                        break;
                    case COPROC_VM_BIT_SDIV:
                        if (vm->r[ra] == 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 2; goto done; }
                        res = (vm->r[rd] == (int32_t)0x80000000 && vm->r[ra] == -1) ? vm->r[rd] : (vm->r[rd] / vm->r[ra]);
                        break;
                    case COPROC_VM_BIT_UDIV:
                        if (vm->r[ra] == 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 2; goto done; }
                        res = (int32_t)((uint32_t)vm->r[rd] / (uint32_t)vm->r[ra]);
                        break;
                    case COPROC_VM_BIT_SMOD:
                        if (vm->r[ra] == 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 2; goto done; }
                        res = (vm->r[rd] == (int32_t)0x80000000 && vm->r[ra] == -1) ? 0 : (vm->r[rd] % vm->r[ra]);
                        break;
                    case COPROC_VM_BIT_UMOD:
                        if (vm->r[ra] == 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 2; goto done; }
                        res = (int32_t)((uint32_t)vm->r[rd] % (uint32_t)vm->r[ra]);
                        break;
                    case COPROC_VM_BIT_SXTB:
                        res = (int32_t)(int8_t)(vm->r[ra] & 0xFF);
                        break;
                    case COPROC_VM_BIT_ZXTH:
                        res = (int32_t)(uint16_t)(vm->r[ra] & 0xFFFF);
                        break;
        default: break;
                }
                if (rb != COPROC_VM_BIT_CMP) {
                    if (rd) vm->r[rd] = res;
                    vm_set_zn(vm, res);
                }
                break;
            }
            case COPROC_VM_OP_LD8: {
                uint32_t a = (uint32_t)vm->r[ra] + rb;
                if (a < dsz) {
                    if (rd) vm->r[rd] = data[a];
                } else {
                    uint8_t b = 0u;
                    if (!vm_ro_flash_rd(ctx, a, &b, 1u, plat_u)) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                    if (rd) vm->r[rd] = b;
                }
                break;
            }
            case COPROC_VM_OP_LD16: {
                uint32_t a = (uint32_t)vm->r[ra] + rb * 2u;
                if (a <= dsz && (uint32_t)(dsz - a) >= 2u) {
                    if (rd) vm->r[rd] = (int16_t)rd_u16(data + a);
                } else {
                    uint8_t tmp[2];
                    if (!vm_ro_flash_rd(ctx, a, tmp, 2u, plat_u)) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                    if (rd) vm->r[rd] = (int16_t)rd_u16(tmp);
                }
                break;
            }
            case COPROC_VM_OP_LD32: {
                uint32_t a = (uint32_t)vm->r[ra] + rb * 4u;
                if (a <= dsz && (uint32_t)(dsz - a) >= 4u) {
                    if (rd) vm->r[rd] = rd_i32(data + a);
                } else {
                    uint8_t tmp[4];
                    if (!vm_ro_flash_rd(ctx, a, tmp, 4u, plat_u)) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                    if (rd) vm->r[rd] = rd_i32(tmp);
                }
                break;
            }
            case COPROC_VM_OP_ST8: {
                uint32_t a = (uint32_t)vm->r[ra] + rb;
                if (a >= dsz) { status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done; }
                data[a] = (uint8_t)(vm->r[rd] & 0xFF);
                break;
            }
            case COPROC_VM_OP_ST16: {
                uint32_t a = (uint32_t)vm->r[ra] + rb * 2u;
                if (a > dsz || (uint32_t)(dsz - a) < 2u) { status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done; }
                wr_u16(data + a, (uint16_t)vm->r[rd]);
                break;
            }
            case COPROC_VM_OP_ST32: {
                uint32_t a = (uint32_t)vm->r[ra] + rb * 4u;
                if (a > dsz || (uint32_t)(dsz - a) < 4u) { status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done; }
                wr_u32(data + a, (uint32_t)vm->r[rd]);
                break;
            }
            case COPROC_VM_OP_BR:
                if (vm_cond_true(vm, rd)) vm->r[15] += (int8_t)imm8;
                break;
            case COPROC_VM_OP_CALL: {
                if (rd == COPROC_VM_CALL_RET) { /* RET */
                    uint32_t sp = (uint32_t)vm->r[13];
                    if (sp > dsz || (uint32_t)(dsz - sp) < 2u) { status = COPROC_VM_STATUS_FAULT; *out_fault = 5; goto done; }
                    vm->r[15] = rd_u16(data + sp);
                    vm->r[13] = (int32_t)(sp + 2u);
                } else if (rd == COPROC_VM_CALL_REL || rd == COPROC_VM_CALL_REG) {
                    uint32_t sp = (uint32_t)vm->r[13];
                    if (sp < 2u || sp > dsz) { status = COPROC_VM_STATUS_FAULT; *out_fault = 5; goto done; }
                    sp -= 2u;
                    wr_u16(data + sp, (uint16_t)vm->r[15]);
                    vm->r[13] = (int32_t)sp;
                    vm->r[15] = (rd == COPROC_VM_CALL_REG) ? (uint16_t)vm->r[rb] : (int32_t)(vm->r[15] + (int8_t)imm8);
                } else if (rd >= COPROC_VM_EXT_LD8 && rd <= COPROC_VM_EXT_LD16U) {
                    if ((uint32_t)(uint16_t)vm->r[15] >= cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int32_t wo = vm_fetch_u16(ctx, cb, is_xip, (uint16_t)vm->r[15], plat_u, &cur_xip_base, &cur_xip_ptr);
                    if (wo < 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int16_t off = (int16_t)(uint16_t)wo;
                    vm->r[15]++;
                    uint32_t a = (uint32_t)vm->r[rb] + (uint32_t)(int32_t)off;
                    switch (rd) {
                        case COPROC_VM_EXT_LD8: {
                            uint8_t b = 0u;
                            if (a < dsz) b = data[a];
                            else if (!vm_ro_flash_rd(ctx, a, &b, 1u, plat_u)) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            if (ra) vm->r[ra] = b;
                            break;
                        }
                        case COPROC_VM_EXT_LD8S: {
                            uint8_t b = 0u;
                            if (a < dsz) b = data[a];
                            else if (!vm_ro_flash_rd(ctx, a, &b, 1u, plat_u)) { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            if (ra) vm->r[ra] = (int8_t)b;
                            break;
                        }
                        case COPROC_VM_EXT_LD16: {
                            uint8_t tmp[2];
                            if (a <= dsz && (uint32_t)(dsz - a) >= 2u) { if (ra) vm->r[ra] = (int16_t)rd_u16(data + a); }
                            else if (vm_ro_flash_rd(ctx, a, tmp, 2u, plat_u)) { if (ra) vm->r[ra] = (int16_t)rd_u16(tmp); }
                            else { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            break;
                        }
                        case COPROC_VM_EXT_LD16U: {
                            uint8_t tmp[2];
                            if (a <= dsz && (uint32_t)(dsz - a) >= 2u) { if (ra) vm->r[ra] = (uint16_t)rd_u16(data + a); }
                            else if (vm_ro_flash_rd(ctx, a, tmp, 2u, plat_u)) { if (ra) vm->r[ra] = (uint16_t)rd_u16(tmp); }
                            else { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            break;
                        }
                        case COPROC_VM_EXT_LD32: {
                            uint8_t tmp[4];
                            if (a <= dsz && (uint32_t)(dsz - a) >= 4u) { if (ra) vm->r[ra] = rd_i32(data + a); }
                            else if (vm_ro_flash_rd(ctx, a, tmp, 4u, plat_u)) { if (ra) vm->r[ra] = rd_i32(tmp); }
                            else { status = COPROC_VM_STATUS_FAULT; *out_fault = 3; goto done; }
                            break;
                        }
                        case COPROC_VM_EXT_ST8:
                            if (a >= dsz) { status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done; }
                            data[a] = (uint8_t)(vm->r[ra] & 0xFF);
                            break;
                        case COPROC_VM_EXT_ST16:
                            if (a > dsz || (uint32_t)(dsz - a) < 2u) { status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done; }
                            wr_u16(data + a, (uint16_t)vm->r[ra]);
                            break;
                        case COPROC_VM_EXT_ST32:
                            if (a > dsz || (uint32_t)(dsz - a) < 4u) { status = COPROC_VM_STATUS_FAULT; *out_fault = 4; goto done; }
                            wr_u32(data + a, (uint32_t)vm->r[ra]);
                            break;
        default: break;
                    }
                } else if (rd == COPROC_VM_EXT_LDI32) {
                    if ((uint32_t)(uint16_t)vm->r[15] + 2u > cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int32_t wlo = vm_fetch_u16(ctx, cb, is_xip, (uint16_t)vm->r[15], plat_u, &cur_xip_base, &cur_xip_ptr);
                    int32_t whi = vm_fetch_u16(ctx, cb, is_xip, (uint16_t)(vm->r[15] + 1), plat_u, &cur_xip_base, &cur_xip_ptr);
                    if (wlo < 0 || whi < 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    uint16_t lo = (uint16_t)wlo;
                    uint16_t hi = (uint16_t)whi;
                    vm->r[15] += 2;
                    int32_t val = (int32_t)((uint32_t)lo | ((uint32_t)hi << 16));
                    if (rb) vm->r[rb] = val;
                    vm_set_zn(vm, val);
                } else if (rd == COPROC_VM_EXT_BR16) {
                    if ((uint32_t)(uint16_t)vm->r[15] >= cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int32_t wr = vm_fetch_u16(ctx, cb, is_xip, (uint16_t)vm->r[15], plat_u, &cur_xip_base, &cur_xip_ptr);
                    if (wr < 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int16_t rel = (int16_t)(uint16_t)wr;
                    vm->r[15]++;
                    if (vm_cond_true(vm, rb)) vm->r[15] += rel;
                } else if (rd == COPROC_VM_EXT_CALL16) {
                    if ((uint32_t)(uint16_t)vm->r[15] >= cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int32_t wr = vm_fetch_u16(ctx, cb, is_xip, (uint16_t)vm->r[15], plat_u, &cur_xip_base, &cur_xip_ptr);
                    if (wr < 0) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    int16_t rel = (int16_t)(uint16_t)wr;
                    vm->r[15]++;
                    uint32_t sp = (uint32_t)vm->r[13];
                    if (sp < 2u || sp > dsz) { status = COPROC_VM_STATUS_FAULT; *out_fault = 5; goto done; }
                    sp -= 2u;
                    wr_u16(data + sp, (uint16_t)vm->r[15]);
                    vm->r[13] = (int32_t)sp;
                    vm->r[15] += rel;
                } else if (rd == COPROC_VM_EXT_JMP_REG) {
                    vm->r[15] = (uint16_t)vm->r[rb];
                } else if (rd == COPROC_VM_EXT_LD_CODE16) {
                    uint16_t widx = (uint16_t)vm->r[rb];
                    if (widx >= cwords) { status = COPROC_VM_STATUS_FAULT; *out_fault = 1; goto done; }
                    if (ra) vm->r[ra] = (int32_t)rd_u16(cb + (size_t)widx * 2u);
                }
                break;
            }
        }
        vm->r[0] = 0;
    }
done:
    COPROC_ADD_CYC(ctx, (uint32_t)steps * COPROC_CYC_VM_PER_INST);
    *out_steps = steps;
    return status;
}

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static uint8_t cpu_ext_vm_step_cb(void *vctx, coproc_vm_state_t *vm, uint16_t fuel,
                                  uint16_t *out_steps, uint8_t *out_fault) {
    coproc_ctx_t *ctx = (coproc_ctx_t *)vctx;
    return vm_run_core(ctx, vm, fuel, out_steps, out_fault, ctx->plat.user);
}
#endif

typedef struct {
    uint8_t *buf;
    uint16_t used;
    uint16_t cap;
    uint8_t  overflow;
} chain_bundle_ctx_t;

static chain_bundle_ctx_t *s_chain_bundle;

static void chain_bundle_sink(void *user, uint8_t opcode, uint8_t seq,
                              const void *data, uint16_t len) {
    (void)user; (void)seq;
    chain_bundle_ctx_t *b = s_chain_bundle;
    if (!b || b->overflow) return;
    uint32_t need = (uint32_t)sizeof(coproc_chain_rsp_item_t) + len;
    if ((uint32_t)b->used + need > b->cap) {
        b->overflow = 1u;
        return;
    }
    coproc_chain_rsp_item_t hdr = { opcode, 0u, len };
    memcpy(b->buf + b->used, &hdr, sizeof(hdr));
    b->used = (uint16_t)(b->used + sizeof(hdr));
    if (len && data) {
        memcpy(b->buf + b->used, data, len);
        b->used = (uint16_t)(b->used + len);
    }
}

/* Shared multi-strip dirty RLE batch packer used by both
 * COPROC_CMD_FB_READ_DIRTY_BATCH and COPROC_CMD_FRAME_SYNC. */
static inline const uint8_t *fb_get_packed_row(const coproc_ctx_t *ctx, uint16_t y, uint8_t *line_buf) {
    if (fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) return ctx->fb_pixels + (uint32_t)y * ctx->fb_row_stride;
    (void)pack_scanline(ctx, &ctx->fb_pixels[(uint32_t)y * ctx->fb_w], line_buf);
    return line_buf;
}

static uint8_t fb_pack_dirty_batch_into(coproc_ctx_t *ctx,
                                        uint8_t strip_lines, uint8_t mode,
                                        uint8_t start_strip, uint8_t bflags,
                                        const uint8_t dirty_mask[8],
                                        uint8_t *dst, uint16_t avail,
                                        coproc_rsp_fb_batch_t *out_meta,
                                        uint16_t *out_bytes,
                                        uint8_t *out_more_dirty) {
    if (!ctx->fb_pixels) return COPROC_ERR_ARENA_OOM;
    uint8_t sl = strip_lines ? strip_lines : 4u;
    if (sl > 16u) sl = 16u;
    const uint8_t req_mode = mode;
    fb_line_enc_t enc_line = fb_line_encoder(&mode);
    if (mode != COPROC_FB_PACK_RAW && mode != COPROC_FB_PACK_RLE &&
        mode != COPROC_FB_PACK_DIRTY_RLE && mode != COPROC_FB_PACK_SPAN_RLE &&
        mode != COPROC_FB_PACK_LZ4_8) {
        return COPROC_ERR_UNSUPPORTED;
    }
    uint16_t st = fb_stride(ctx->fb_w, ctx->fb_fmt);
    if (mode == COPROC_FB_PACK_SPAN_RLE && st > 255u) mode = COPROC_FB_PACK_DIRTY_RLE;
    if (mode == COPROC_FB_PACK_SPAN_RLE) {
        fb_ensure_prev(ctx, (uint32_t)st * ctx->fb_h);
    }
    uint16_t total_strips = (uint16_t)((ctx->fb_h + sl - 1u) / sl);
    if (total_strips > 64u) total_strips = 64u;
    uint8_t work_mask[8];
    memcpy(work_mask, dirty_mask, 8u);
    if (bflags & COPROC_FB_BATCH_AUTO_DIRTY) {
        for (uint16_t y = 0u; y < ctx->fb_h && y < 256u; y++) {
            if (ctx->fb_dirty_rows[y >> 3] & (uint8_t)(1u << (y & 7u))) {
                uint8_t s = (uint8_t)(y / sl);
                if (s < 64u) work_mask[s >> 3] |= (uint8_t)(1u << (s & 7u));
            }
        }
    }
    uint8_t *line_buf = (uint8_t *)cp_alloc(ctx, (mode == COPROC_FB_PACK_LZ4_8)
                                                 ? (st ? (size_t)st * sl : 1u)
                                                 : (st ? st : 1u));
    if (!line_buf) return COPROC_ERR_ARENA_OOM;

    memset(out_meta, 0, sizeof(*out_meta));
    out_meta->strip_lines = sl;
    out_meta->pack_mode = enc_line == run4_encode_line ? req_mode : mode;
    uint8_t start_s = (total_strips > 0u) ? (uint8_t)(start_strip % total_strips) : 0u;
    out_meta->next_strip = start_s;

    uint16_t pos = 0u;
    uint8_t more = 0u;
    for (uint16_t k = 0u; k < total_strips; k++) {
        uint8_t s = (uint8_t)((start_s + k) % total_strips);
        if (!(work_mask[s >> 3] & (uint8_t)(1u << (s & 7u)))) continue;
        uint16_t y0 = (uint16_t)s * sl;
        if (y0 >= ctx->fb_h) continue;
        uint8_t lc = (uint8_t)((y0 + sl <= ctx->fb_h) ? sl : (ctx->fb_h - y0));
        if ((uint32_t)pos + sizeof(coproc_fb_batch_strip_t) >= avail) {
            out_meta->next_strip = s;
            more = 1u;
            break;
        }
        uint8_t *sbody = dst + pos + sizeof(coproc_fb_batch_strip_t);
        uint16_t savail = (uint16_t)(avail - pos - sizeof(coproc_fb_batch_strip_t));
        uint16_t swr = 0u;
        int fits = 1;
        uint16_t mbytes = (mode == COPROC_FB_PACK_DIRTY_RLE || mode == COPROC_FB_PACK_SPAN_RLE)
                        ? (uint16_t)((lc + 7u) >> 3) : 0u;
        if (mbytes > savail) { fits = 0; }
        else if (mbytes) { memset(sbody, 0, mbytes); swr = mbytes; }

        uint8_t span_dirty = 0u;
        if (mode == COPROC_FB_PACK_LZ4_8) {
            for (uint8_t li = 0u; li < lc; li++) {
                uint16_t y = (uint16_t)(y0 + li);
                const uint8_t *row = fb_get_packed_row(ctx, y, line_buf + (uint32_t)li * st);
                if (row != line_buf + (uint32_t)li * st) memcpy(line_buf + (uint32_t)li * st, row, st);
            }
            uint16_t enc_lines = 0u;
            swr = coproc_lz4_8_encode_lines(line_buf, st, lc, sbody, savail, &enc_lines);
            if (enc_lines < lc) fits = 0;
            else span_dirty = 1u;
        } else for (uint8_t li = 0u; fits && li < lc; li++) {
            uint16_t y = (uint16_t)(y0 + li);
            const uint8_t *row = fb_get_packed_row(ctx, y, line_buf);
            if (mode == COPROC_FB_PACK_RAW) {
                if (swr + st > savail) { fits = 0; break; }
                memcpy(sbody + swr, row, st);
                swr = (uint16_t)(swr + st);
                span_dirty = 1u;
            } else if (mode == COPROC_FB_PACK_RLE) {
                uint16_t enc = enc_line(row, st, sbody + swr, (uint16_t)(savail - swr));
                if (enc == 0xFFFFu) { fits = 0; break; }
                swr = (uint16_t)(swr + enc);
                span_dirty = 1u;
            } else if (mode == COPROC_FB_PACK_SPAN_RLE) {
                uint16_t first_k = 0u, last_k = (uint16_t)(st - 1u);
                if (ctx->fb_prev && (uint32_t)(y + 1u) * st <= ctx->fb_prev_cap) {
                    const uint8_t *pr = ctx->fb_prev + (uint32_t)y * st;
                    uint16_t fk = 0u;
                    while (fk < st && row[fk] == pr[fk]) fk++;
                    if (fk == st) continue;
                    first_k = fk;
                    last_k = (uint16_t)(st - 1u);
                    while (last_k > first_k && row[last_k] == pr[last_k]) last_k--;
                } else {
                    int is_dirty = !(bflags & COPROC_FB_BATCH_AUTO_DIRTY) ||
                                   (y < 256u && (ctx->fb_dirty_rows[y >> 3] & (uint8_t)(1u << (y & 7u))));
                    if (!is_dirty) continue;
                    if (ctx->fb_dirty_x0 <= ctx->fb_dirty_x1 && ctx->fb_dirty_x0 < st) {
                        first_k = ctx->fb_dirty_x0;
                        last_k  = (ctx->fb_dirty_x1 < st) ? ctx->fb_dirty_x1 : (uint16_t)(st - 1u);
                    }
                }
                uint16_t slen = (uint16_t)(last_k - first_k + 1u);
                if (swr + 2u > savail) { fits = 0; break; }
                uint16_t enc = rle_encode_line(row + first_k, slen, sbody + swr + 2u,
                                               (uint16_t)(savail - swr - 2u));
                if (enc == 0xFFFFu) { fits = 0; break; }
                sbody[swr]      = (uint8_t)first_k;
                sbody[swr + 1u] = (uint8_t)slen;
                swr = (uint16_t)(swr + 2u + enc);
                sbody[li >> 3] |= (uint8_t)(1u << (li & 7u));
                span_dirty = 1u;
            } else {
                int is_dirty = !(bflags & COPROC_FB_BATCH_AUTO_DIRTY) ||
                               (y < 256u && (ctx->fb_dirty_rows[y >> 3] & (uint8_t)(1u << (y & 7u))));
                if (!is_dirty) continue;
                uint16_t enc = enc_line(row, st, sbody + swr, (uint16_t)(savail - swr));
                if (enc == 0xFFFFu) { fits = 0; break; }
                sbody[li >> 3] |= (uint8_t)(1u << (li & 7u));
                swr = (uint16_t)(swr + enc);
                span_dirty = 1u;
            }
        }
        if (!fits) {
            out_meta->next_strip = s;
            more = 1u;
            break;
        }
        if (span_dirty) {
            coproc_fb_batch_strip_t shdr = { s, lc, swr };
            memcpy(dst + pos, &shdr, sizeof(shdr));
            pos = (uint16_t)(pos + sizeof(shdr) + swr);
            out_meta->sent_mask[s >> 3] |= (uint8_t)(1u << (s & 7u));
            out_meta->strips_sent++;
            if (mode == COPROC_FB_PACK_SPAN_RLE && ctx->fb_prev) {
                for (uint8_t li = 0u; li < lc; li++) {
                    if (!(sbody[li >> 3] & (uint8_t)(1u << (li & 7u)))) continue;
                    uint16_t y = (uint16_t)(y0 + li);
                    if ((uint32_t)(y + 1u) * st > ctx->fb_prev_cap) continue;
                    const uint8_t *row = fb_get_packed_row(ctx, y, line_buf);
                    memcpy(ctx->fb_prev + (uint32_t)y * st, row, st);
                }
            }
        }
        out_meta->next_strip = (uint8_t)((s + 1u) % total_strips);
        for (uint8_t li = 0u; li < lc; li++) {
            uint16_t y = (uint16_t)(y0 + li);
            if (y < 256u) ctx->fb_dirty_rows[y >> 3] &= (uint8_t)~(1u << (y & 7u));
        }
    }
    if (!more) {
        ctx->fb_dirty_x0 = 0xFFu;
        ctx->fb_dirty_x1 = 0u;
    }
    cp_free(ctx, line_buf);
    if (out_bytes) *out_bytes = pos;
    if (out_more_dirty) *out_more_dirty = more;
    return 0u;
}

/* =========================================================================
 * Deferred-Response Interception (COPROC_FLAG_DEFER_RSP / COPROC_CMD_ASYNC_POLL)
 * ========================================================================= */
static coproc_ctx_t *g_async_capture_ctx = NULL;

static void coproc_async_capture_send(void *u, uint8_t op, uint8_t seq,
                                      const void *data, uint16_t len) {
    (void)u;
    coproc_ctx_t *ctx = g_async_capture_ctx;
    if (!ctx) return;
    if (len > ctx->async_cap) {
        uint16_t ncap = (len < 64u) ? 64u : len;
        uint8_t *nb = (uint8_t *)cp_alloc(ctx, ncap);
        if (!nb) { ctx->async_ready = 0u; return; }
        cp_free(ctx, ctx->async_buf);
        ctx->async_buf = nb;
        ctx->async_cap = ncap;
    }
    if (len && data) memcpy(ctx->async_buf, data, len);
    ctx->async_op = op;
    ctx->async_seq = seq;
    ctx->async_len = len;
    ctx->async_ready = 1u;
}

/* =========================================================================
 * Main Command Packet Dispatcher
 * ========================================================================= */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("Os,no-tree-loop-im")))
#endif
static void coproc_handle_packet_inner(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                                       const uint8_t *payload, coproc_send_fn_t send_fn) {
    if ((hdr->flags & COPROC_FLAG_DEFER_RSP) &&
        hdr->opcode != COPROC_CMD_ASYNC_POLL &&
        hdr->opcode != COPROC_CMD_FRAME_SYNC &&
        hdr->opcode != COPROC_CMD_STATE_SNAP &&
        hdr->opcode != COPROC_CMD_PING &&
        hdr->opcode != COPROC_CMD_EXIT) {
        coproc_hdr_t ihdr = *hdr;
        ihdr.flags = (uint8_t)(ihdr.flags & (uint8_t)~COPROC_FLAG_DEFER_RSP);
        ctx->async_ready = 0u;
        coproc_ctx_t *prev_cap = g_async_capture_ctx;
        g_async_capture_ctx = ctx;
        coproc_handle_packet_inner(ctx, &ihdr, payload, coproc_async_capture_send);
        g_async_capture_ctx = prev_cap;
        return;
    }
    void *u = ctx->plat.user;
    uint8_t seq = hdr->seq;

    switch (hdr->opcode) {
        case COPROC_CMD_ASYNC_POLL: {
            uint8_t pflags = (hdr->length >= 1u) ? payload[0] : 0u;
            if (!ctx->async_ready) {
                coproc_rsp_async_status_t st = { 0u, 0u, 0u, 0u };
                send_fn(u, COPROC_RSP_ASYNC_STATUS, seq, &st, (uint16_t)sizeof(st));
                break;
            }
            if (pflags & COPROC_ASYNC_POLL_ENVELOPE) {
                uint16_t max_d = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_async_status_t));
                uint16_t clen = (ctx->async_len > max_d) ? max_d : ctx->async_len;
                uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_async_status_t) + clen);
                if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, clen); return; }
                coproc_rsp_async_status_t st = { 1u, ctx->async_op, ctx->async_seq, 0u };
                memcpy(out, &st, sizeof(st));
                if (clen) memcpy(out + sizeof(st), ctx->async_buf, clen);
                if (!(pflags & COPROC_ASYNC_POLL_PEEK)) ctx->async_ready = 0u;
                send_fn(u, COPROC_RSP_ASYNC_STATUS, seq, out, (uint16_t)(sizeof(st) + clen));
            } else {
                uint8_t rop = ctx->async_op;
                uint16_t rlen = ctx->async_len;
                if (!(pflags & COPROC_ASYNC_POLL_PEEK)) ctx->async_ready = 0u;
                send_fn(u, rop, seq, ctx->async_buf, rlen);
            }
            break;
        }

        case COPROC_CMD_FRAME_SYNC: {
            if (hdr->length < sizeof(coproc_cmd_frame_sync_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_frame_sync_t req; memcpy(&req, payload, sizeof(req));
            uint16_t cap = (req.max_bytes && req.max_bytes < COPROC_MAX_PAYLOAD)
                         ? req.max_bytes : COPROC_MAX_PAYLOAD;
            if (cap < sizeof(coproc_rsp_frame_sync_t)) cap = (uint16_t)sizeof(coproc_rsp_frame_sync_t);
            uint8_t *out = ensure_scratch(ctx, cap);
            if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cap); return; }

            coproc_rsp_frame_sync_t rsp;
            memset(&rsp, 0, sizeof(rsp));
            rsp.audio_fmt = COPROC_APU_OUT_NONE;
            rsp.strip_lines = req.strip_lines ? req.strip_lines : 4u;
            if (rsp.strip_lines > 16u) rsp.strip_lines = 16u;
            rsp.pack_mode = req.pack_mode;
            uint16_t pos = (uint16_t)sizeof(rsp);

            /* 1) Optional deferred async reply */
            if ((req.flags & COPROC_FSYNC_INCLUDE_ASYNC) && ctx->async_ready) {
                uint16_t avail = (uint16_t)(cap - pos);
                uint16_t alen = (ctx->async_len > avail) ? avail : ctx->async_len;
                rsp.async_ready = 1u;
                rsp.async_op = ctx->async_op;
                rsp.async_seq = ctx->async_seq;
                rsp.async_bytes = alen;
                if (alen && ctx->async_buf) memcpy(out + pos, ctx->async_buf, alen);
                pos = (uint16_t)(pos + alen);
                if (!(req.flags & COPROC_FSYNC_PEEK_ASYNC)) ctx->async_ready = 0u;
            }

            /* 2) Optional APU audio frame render */
            if ((req.flags & COPROC_FSYNC_INCLUDE_AUDIO) && ctx->apu) {
                uint16_t avail = (uint16_t)(cap - pos);
                uint16_t asamps = 0u, abytes = 0u;
                uint8_t afmt = COPROC_APU_OUT_NONE, amask = 0u;
                uint8_t rfl = (req.flags & COPROC_FSYNC_AUDIO_DECIM2) ? COPROC_APU_RENDER_DECIM2 : 0u;
                uint8_t aerr = apu_render_into(ctx, req.audio_samples, req.audio_fmt, rfl,
                                               out + pos, avail, &asamps, &afmt, &abytes, &amask);
                if (aerr) { send_err_hdr(send_fn, u, hdr, aerr, req.audio_samples); return; }
                rsp.audio_samples = asamps;
                rsp.audio_fmt = afmt;
                rsp.audio_bytes = abytes;
                rsp.audio_active_mask = amask;
                pos = (uint16_t)(pos + abytes);
            }

            /* 3) Optional dirty framebuffer strip batch */
            int want_fb = (req.flags & COPROC_FSYNC_AUTO_DIRTY) != 0u;
            for (int mi = 0; !want_fb && mi < 8; mi++) {
                if (req.dirty_mask[mi]) want_fb = 1;
            }
            if (want_fb && ctx->fb_pixels && pos < cap) {
                coproc_rsp_fb_batch_t bmeta;
                uint16_t fbytes = 0u;
                uint8_t more = 0u;
                uint8_t bfl = (req.flags & COPROC_FSYNC_AUTO_DIRTY) ? COPROC_FB_BATCH_AUTO_DIRTY : 0u;
                uint8_t berr = fb_pack_dirty_batch_into(ctx, req.strip_lines, req.pack_mode,
                                                        req.start_strip, bfl, req.dirty_mask,
                                                        out + pos, (uint16_t)(cap - pos),
                                                        &bmeta, &fbytes, &more);
                if (berr) { send_err_hdr(send_fn, u, hdr, berr, req.pack_mode); return; }
                rsp.strip_lines = bmeta.strip_lines;
                rsp.pack_mode = bmeta.pack_mode;
                rsp.strips_sent = bmeta.strips_sent;
                rsp.next_strip = bmeta.next_strip;
                memcpy(rsp.sent_mask, bmeta.sent_mask, 8u);
                if (more) rsp.flags |= COPROC_FSYNC_RSP_MORE_DIRTY;
                pos = (uint16_t)(pos + fbytes);
            }

            memcpy(out, &rsp, sizeof(rsp));
            send_fn(u, COPROC_RSP_FRAME_SYNC, seq, out, pos);
            break;
        }

        case COPROC_CMD_STATE_SNAP:
            cmd_state_snap(ctx, hdr, payload, send_fn);
            break;

        case COPROC_CMD_PING: {
            coproc_rsp_pong_t rsp = {
                COPROC_PROTO_VERSION,
                ctx->xport_mode,
                (uint8_t)((ctx->fb_pixels ? 1u : 0u) |
                          (ctx->engine_kind == COPROC_ENGINE_FIBERS ? 2u : 0u) |
                          ((ctx->engine_kind == COPROC_ENGINE_6502 || ctx->engine_kind == COPROC_ENGINE_Z80 ||
                            ctx->engine_kind == COPROC_ENGINE_68000 || ctx->engine_kind == COPROC_ENGINE_CP1610 ||
                            ctx->engine_kind == COPROC_ENGINE_6809) ? 4u : 0u)),
                coproc_ctx_ext_capabilities(ctx),
                coproc_ctx_capabilities(ctx),
                ctx->arena_cap,
                ctx->arena_used,
                COPROC_MAX_PAYLOAD,
                COPROC_MAX_FB_PIXELS
            };
            send_fn(u, COPROC_RSP_PONG, seq, &rsp, (uint16_t)sizeof(rsp));
            break;
        }

        case COPROC_CMD_EXIT:
            ctx->pa7_mode = COPROC_PA7_FLOW;
            ctx->pa7_armed = 0;
            ctx->pa7_irq_low = 0;
            ctx->exit_requested = 1;
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;

        case COPROC_CMD_ARENA_RESET:
            coproc_ctx_reset_arena(ctx);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;

        case COPROC_CMD_ARENA_LOAD: {
            if (hdr->length < sizeof(coproc_cmd_arena_load_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_arena_load_t cmd; memcpy(&cmd, payload, sizeof(cmd));
            uint16_t chunk = (uint16_t)(hdr->length - sizeof(cmd));
            if (!ctx->arena || cmd.slot_id >= COPROC_MAX_ARENA_SLOTS) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, cmd.slot_id); return;
            }
            coproc_arena_slot_t *s = &ctx->slots[cmd.slot_id];
            if (!s->allocated) {
                if (!slot_alloc(ctx, cmd.slot_id, cmd.buf_type, cmd.total_bytes)) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cmd.total_bytes); return;
                }
            } else if (cmd.total_bytes != s->size || cmd.buf_type != s->buf_type) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, cmd.total_bytes); return;
            }
            if (hdr->flags & (COPROC_FLAG_PATCH_SPARSE | COPROC_FLAG_PATCH_XOR)) {
                if (cmd.byte_offset > s->size) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, cmd.byte_offset); return;
                }
                uint8_t pmode = (hdr->flags & COPROC_FLAG_PATCH_XOR)
                              ? COPROC_PATCH_XOR_SPARSE : COPROC_PATCH_SPARSE;
                if (coproc_apply_patch(ctx->arena + s->offset + cmd.byte_offset,
                                       (uint16_t)(s->size - cmd.byte_offset),
                                       payload + sizeof(cmd), chunk, pmode) != 0) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, chunk); return;
                }
            } else {
                if ((uint32_t)cmd.byte_offset + chunk > s->size) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, cmd.byte_offset); return;
                }
                if (chunk) memcpy(ctx->arena + s->offset + cmd.byte_offset, payload + sizeof(cmd), chunk);
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_EXEC_CHAIN: {
            uint16_t pos = 0;
            uint8_t failed = 0;
            int bundled = ((hdr->flags & COPROC_FLAG_BUNDLE_RSP) != 0) && (s_chain_bundle == NULL);
            uint8_t *bbuf = NULL;
            chain_bundle_ctx_t bctx;
            chain_bundle_ctx_t *prev_bundle = s_chain_bundle;
            coproc_send_fn_t sub_send = send_fn;
            if (bundled) {
                bbuf = (uint8_t *)cp_alloc(ctx, COPROC_MAX_PAYLOAD);
                if (!bbuf) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, COPROC_MAX_PAYLOAD); return;
                }
                bctx.buf = bbuf; bctx.used = 0u; bctx.cap = COPROC_MAX_PAYLOAD; bctx.overflow = 0u;
                s_chain_bundle = &bctx;
                sub_send = chain_bundle_sink;
            }
            while (pos < hdr->length) {
                if (pos + sizeof(coproc_chain_item_t) > hdr->length) {
                    if (bundled) { s_chain_bundle = prev_bundle; cp_free(ctx, bbuf); }
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, pos);
                    failed = 1; break;
                }
                coproc_chain_item_t item; memcpy(&item, payload + pos, sizeof(item));
                pos = (uint16_t)(pos + sizeof(item));
                if (item.opcode == COPROC_CMD_EXEC_CHAIN || pos + item.length > hdr->length) {
                    if (bundled) { s_chain_bundle = prev_bundle; cp_free(ctx, bbuf); }
                    send_err(send_fn, u, seq, COPROC_ERR_BAD_LENGTH, item.opcode, item.length);
                    failed = 1; break;
                }
                uint8_t sflags = bundled ? item.flags : (uint8_t)(item.flags | COPROC_FLAG_NO_ACK);
                coproc_hdr_t sub = { COPROC_SYNC_MAGIC, item.opcode, seq, sflags, item.length };
                coproc_handle_packet(ctx, &sub, payload + pos, sub_send);
                pos = (uint16_t)(pos + item.length);
            }
            if (bundled && !failed) {
                s_chain_bundle = prev_bundle;
                if (bctx.overflow) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, bctx.cap);
                } else if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                    send_fn(u, COPROC_RSP_CHAIN_BUNDLE, seq, bbuf, bctx.used);
                }
                cp_free(ctx, bbuf);
            } else if (!failed && !(hdr->flags & COPROC_FLAG_NO_ACK)) {
                send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            }
            break;
        }

        case COPROC_CMD_WALK_TREE:     cmd_walk_tree(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_XFORM_PROJECT: cmd_xform_project(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_SORT_INDEX:    cmd_sort_index(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_RAY_BATCH:     cmd_ray_batch(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_COLLIDE_BATCH: cmd_collide_batch(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_MATH_BATCH:    cmd_math_batch(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_SPATIAL_SFX:   cmd_spatial_sfx(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_PATHFIND:      cmd_pathfind(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_SPAN_WALLS:    cmd_span_walls(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_PORTAL_RENDER: cmd_portal_render(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_FLOW_FIELD:    cmd_flow_field(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_GRID_FOV:      cmd_grid_fov(ctx, hdr, payload, send_fn); break;

        case COPROC_CMD_SET_BAUD: {
            if (hdr->length < sizeof(coproc_cmd_set_baud_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->plat.set_baud_fn) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            coproc_cmd_set_baud_t sb; memcpy(&sb, payload, sizeof(sb));
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            (void)ctx->plat.set_baud_fn(u, sb.baud);
            break;
        }

        case COPROC_CMD_PA7_MODE: {
            if (hdr->length < sizeof(coproc_cmd_pa7_mode_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_pa7_mode_t pm; memcpy(&pm, payload, sizeof(pm));
            if (pm.mode > COPROC_PA7_AUTO_EXEC) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, pm.mode); return;
            }
            ctx->pa7_mode = pm.mode;
            ctx->pa7_flags = pm.flags;
            ctx->pa7_burst_len = pm.burst_len > COPROC_PA7_STAGE_MAX ? COPROC_PA7_STAGE_MAX : pm.burst_len;
            ctx->pa7_armed = 0;
            ctx->pa7_irq_low = 0;
            ctx->pa7_ticks = 0;
            if (pm.mode == COPROC_PA7_FLOW && ctx->pa7_stage) {
                cp_free(ctx, ctx->pa7_stage);
                ctx->pa7_stage = NULL;
                ctx->pa7_stage_len = 0;
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_PA7_STAGE: {
            if (hdr->length == 0 || hdr->length > COPROC_PA7_STAGE_MAX) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->pa7_stage) {
                ctx->pa7_stage = (uint8_t *)cp_alloc(ctx, COPROC_PA7_STAGE_MAX);
                if (!ctx->pa7_stage) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, COPROC_PA7_STAGE_MAX); return;
                }
            }
            memcpy(ctx->pa7_stage, payload, hdr->length);
            ctx->pa7_stage_len = hdr->length;
            ctx->pa7_armed = 1;
            if (ctx->pa7_mode == COPROC_PA7_IRQ_OUT) ctx->pa7_irq_low = 1;
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_STATE_HASH: {
            if (hdr->length < sizeof(coproc_cmd_state_hash_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_state_hash_t cmd; memcpy(&cmd, payload, sizeof(cmd));
            uint32_t h = 0;
            if (cmd.slot_id != 0xFFu) {
                uint16_t sz = 0;
                const uint8_t *p = slot_ptr(ctx, cmd.slot_id, &sz);
                if (!p || cmd.byte_offset > sz || (uint32_t)cmd.byte_offset + cmd.byte_len > sz) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, cmd.slot_id); return;
                }
                uint16_t len = cmd.byte_len ? cmd.byte_len : (uint16_t)(sz - cmd.byte_offset);
                h = (cmd.reserved & 1u) ? crc32_ieee(p + cmd.byte_offset, len)
                                        : fnv1a_32(p + cmd.byte_offset, len);
            }
            uint32_t trng = ctx->plat.trng_fn ? ctx->plat.trng_fn(u) : 0x12345678u;
            coproc_rsp_hash_trng_t rsp = { h, trng };
            send_fn(u, COPROC_RSP_HASH_TRNG, seq, &rsp, (uint16_t)sizeof(rsp));
            break;
        }

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        case COPROC_CMD_INFLATE_STREAM: cmd_inflate_stream(ctx, hdr, payload, send_fn); break;
#endif
        case COPROC_CMD_DECOMPRESS:
        case COPROC_CMD_INFLATE:
        case COPROC_CMD_RLE_DECODE: {
            if (hdr->length < sizeof(coproc_cmd_decompress_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_decompress_t cmd; memcpy(&cmd, payload, sizeof(cmd));
            const uint8_t *src = payload + sizeof(cmd);
            uint32_t src_len = (uint32_t)(hdr->length - sizeof(cmd));
            int is_inf = (hdr->opcode == COPROC_CMD_INFLATE);
            int is_rle = (hdr->opcode == COPROC_CMD_RLE_DECODE);
            if (is_rle && cmd.dst_slot == 0xFEu) {
                uint32_t start_off = (uint32_t)cmd.buf_type * ctx->fb_row_stride;
                if (!ctx->fb_pixels || !ctx->fb_row_stride || start_off >= ctx->fb_bytes) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_DECOMP_FAIL, cmd.uncompressed_len); return;
                }
                uint32_t cap = (uint32_t)(ctx->fb_bytes - start_off);
                if (cmd.uncompressed_len && cmd.uncompressed_len < cap) cap = cmd.uncompressed_len;
                int out_n = rle_decode_packbits(src, src_len, ctx->fb_pixels + start_off, cap);
                if (out_n < 0) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_DECOMP_FAIL, 0); return; }
                if (out_n > 0) {
                    uint32_t r0 = cmd.buf_type;
                    uint32_t r1 = (start_off + (uint32_t)out_n - 1u) / ctx->fb_row_stride;
                    for (uint32_t ry = r0; ry <= r1 && ry < 256u; ry++)
                        ctx->fb_dirty_rows[ry >> 3] |= (uint8_t)(1u << (ry & 7u));
                    ctx->fb_dirty_x0 = 0u;
                    ctx->fb_dirty_x1 = 0xFFu;
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            } else if (cmd.dst_slot == 0xFFu) {
                if (cmd.uncompressed_len > COPROC_MAX_PAYLOAD) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_DECOMP_FAIL, cmd.uncompressed_len); return;
                }
                uint8_t *dst = ensure_scratch(ctx, cmd.uncompressed_len ? cmd.uncompressed_len : 1u);
                if (!dst) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cmd.uncompressed_len); return; }
                int out_n = is_rle ? rle_decode_packbits(src, src_len, dst, cmd.uncompressed_len)
                          : is_inf ? inflate_raw(ctx, src, src_len, dst, cmd.uncompressed_len)
                                   : lz4_decompress_block(src, src_len, dst, cmd.uncompressed_len);
                if (out_n < 0) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_DECOMP_FAIL, 0); return; }
                send_fn(u, COPROC_RSP_DATA_BLOB, seq, dst, (uint16_t)out_n);
            } else {
                uint8_t *dst = slot_alloc(ctx, cmd.dst_slot, cmd.buf_type, cmd.uncompressed_len);
                if (!dst) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cmd.uncompressed_len); return; }
                int out_n = is_rle ? rle_decode_packbits(src, src_len, dst, cmd.uncompressed_len)
                          : is_inf ? inflate_raw(ctx, src, src_len, dst, cmd.uncompressed_len)
                                   : lz4_decompress_block(src, src_len, dst, cmd.uncompressed_len);
                if (out_n < 0) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_DECOMP_FAIL, 0); return; }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            }
            break;
        }

        case COPROC_CMD_FB_CONFIG: {
            if (hdr->length < sizeof(coproc_cmd_fb_config_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_fb_config_t cfg; memcpy(&cfg, payload, sizeof(cfg));
            int packed2 = (cfg.flags & COPROC_FB_FLAG_PACKED_2BPP) != 0u;
            int packed4 = !packed2 && ((cfg.flags & COPROC_FB_FLAG_PACKED_4BPP) != 0u);
            uint8_t fmt = packed2 ? COPROC_FMT_2BPP : packed4 ? COPROC_FMT_4BPP : cfg.out_fmt;
            uint16_t rstride = packed2 ? fb_stride(cfg.width, COPROC_FMT_2BPP)
                             : packed4 ? fb_stride(cfg.width, COPROC_FMT_4BPP) : cfg.width;
            uint32_t bytes = (uint32_t)rstride * cfg.height;
            uint32_t max_bytes = packed4 ? 24576u : COPROC_MAX_FB_PIXELS;
            if (cfg.width == 0 || cfg.height == 0 || bytes == 0 || bytes > max_bytes) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cfg.width); return;
            }
            uint8_t *fb = (uint8_t *)cp_alloc(ctx, bytes);
            if (!fb) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cfg.width); return; }
            cp_free(ctx, ctx->fb_pixels);
            ctx->fb_pixels = fb;
            cp_free(ctx, ctx->fb_prev);
            ctx->fb_prev = NULL;
            ctx->fb_prev_cap = 0;
            memset(ctx->fb_prev_rows, 0, sizeof(ctx->fb_prev_rows));
            if (cfg.flags & COPROC_FB_FLAG_KEEP_PREV) {
                uint32_t need = (uint32_t)fb_stride(cfg.width, fmt) * cfg.height;
                ctx->fb_prev = (uint8_t *)cp_alloc(ctx, need);
                if (ctx->fb_prev) { memset(ctx->fb_prev, 0, need); ctx->fb_prev_cap = need; }
            }
            cp_free(ctx, ctx->fb_zbuf);
            ctx->fb_zbuf = NULL;
            if (!packed2 && !packed4 && (cfg.flags & COPROC_FB_FLAG_ZBUFFER)) {
                ctx->fb_zbuf = (uint8_t *)cp_alloc(ctx, bytes);
                if (ctx->fb_zbuf) memset(ctx->fb_zbuf, 0xFF, bytes);
            }
            ctx->fb_w = cfg.width; ctx->fb_h = cfg.height;
            ctx->fb_row_stride = rstride; ctx->fb_bytes = (uint16_t)bytes;
            ctx->fb_fmt = fmt; ctx->fb_clear = cfg.clear_color; ctx->fb_flags = cfg.flags;
            fb_set_clip(ctx, 0, 0, 0, 0);
            ctx->blend_mode = COPROC_BLEND_REPLACE;
            ctx->blend_flags = 0u;
            ctx->blend_tint = 0u;
            ctx->light_slot = 0xFFu;
            ctx->light_count = 0u;
            ctx->scanline_slot = 0xFFu;
            ctx->scanline_flags = 0u;
            ctx->scanline_off = 0u;
            ctx->scanline_count = 0u;
            cp_free(ctx, ctx->col_clip);
            ctx->col_clip = NULL;
            memcpy(ctx->ham_base, cfg.ham_base, 4);
            memcpy(ctx->ham_r, cfg.ham_r_levels, 4);
            memcpy(ctx->ham_g, cfg.ham_g_levels, 4);
            fb_clear_all(ctx, ctx->fb_clear);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_FB_DRAW: {
            if (!ctx->fb_pixels) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            if (ctx->fb_flags & COPROC_FB_FLAG_AUTO_CLEAR) {
                fb_clear_all(ctx, ctx->fb_clear);
            }
            uint16_t err_pos = 0;
            uint8_t err_op = 0;
            uint8_t err = coproc_exec_fb_draw(ctx, payload, hdr->length, &err_pos, &err_op, NULL);
            if (err) {
                send_err(send_fn, u, seq, err, err_op, err_pos);
                return;
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_FB_SAMPLE: {
            if (hdr->length < sizeof(coproc_cmd_fb_sample_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->fb_pixels) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            coproc_cmd_fb_sample_t req; memcpy(&req, payload, sizeof(req));
            uint32_t need = (uint32_t)sizeof(req) + (uint32_t)req.count * sizeof(coproc_fb_sample_q_t);
            if (need > hdr->length || (uint32_t)req.count * 2u > COPROC_MAX_PAYLOAD) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, req.count); return;
            }
            uint8_t *out = ensure_scratch(ctx, req.count ? (uint32_t)req.count * 2u : 2u);
            if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, req.count); return; }
            for (uint16_t i = 0; i < req.count; i++) {
                coproc_fb_sample_q_t q; memcpy(&q, payload + sizeof(req) + (size_t)i * sizeof(q), sizeof(q));
                uint16_t val = 0;
                if (q.mode == 0) {
                    val = fb_get(ctx, q.x, q.y);
                } else {
                    val = ctx->fb_h;
                    if (q.x >= 0 && (uint16_t)q.x < ctx->fb_w) {
                        int16_t sy = q.y < 0 ? 0 : q.y;
                        for (uint16_t y = (uint16_t)sy; y < ctx->fb_h; y++) {
                            if (fb_get(ctx, q.x, (int16_t)y) != 0) { val = y; break; }
                        }
                    }
                }
                wr_u16(out + (size_t)i * 2u, val);
            }
            send_fn(u, COPROC_RSP_FB_SAMPLES, seq, out, (uint16_t)(req.count * 2u));
            break;
        }

        case COPROC_CMD_FB_TILE_BLIT: {
            if (hdr->length < sizeof(coproc_cmd_fb_tile_blit_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_fb_tile_blit_t req; memcpy(&req, payload, sizeof(req));
            uint16_t msz = 0;
            uint8_t *mem = slot_ptr(ctx, req.mem_slot, &msz);
            if (!mem) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, req.mem_slot); return; }
            if (!ctx->fb_pixels) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
            fb_planar_tile_blit(ctx, mem, msz, &req);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_FB_BLIT_BITMAP: {
            if (hdr->length < sizeof(coproc_cmd_fb_blit_bitmap_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_fb_blit_bitmap_t req; memcpy(&req, payload, sizeof(req));
            uint16_t msz = 0;
            uint8_t *mem = slot_ptr(ctx, req.mem_slot, &msz);
            if (!mem) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, req.mem_slot); return; }
            if (!ctx->fb_pixels) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
            fb_blit_bitmap(ctx, mem, msz, &req);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_FB_READ_LINES: {
            if (hdr->length < sizeof(coproc_cmd_fb_read_lines_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->fb_pixels) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            coproc_cmd_fb_read_lines_t req; memcpy(&req, payload, sizeof(req));
            uint8_t rflags = req.reserved;
            uint16_t y_step = (rflags & (COPROC_FB_READ_EVEN | COPROC_FB_READ_ODD)) ? 2u : 1u;
            uint16_t y_base = (uint16_t)(req.start_line + ((rflags & COPROC_FB_READ_ODD) ? 1u : 0u));
            int half_x = (rflags & COPROC_FB_READ_HALF_X) != 0 && !fb_is_2bpp(ctx) && !fb_is_4bpp(ctx);
            uint16_t saved_w = ctx->fb_w;
            uint16_t out_w = half_x ? (uint16_t)((saved_w + 1u) / 2u) : saved_w;
            uint16_t st = fb_stride(out_w, ctx->fb_fmt);
            uint8_t *out = ensure_scratch(ctx, COPROC_MAX_PAYLOAD);
            if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, st); return; }
            uint8_t *dst = out + sizeof(coproc_rsp_fb_lines_t);
            uint16_t avail = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_fb_lines_t));
            uint8_t cap_blocks = (uint8_t)(rflags >> 4);
            if (cap_blocks != 0u) {
                uint16_t user_cap = (uint16_t)((uint16_t)cap_blocks * 256u);
                if (user_cap < avail) avail = user_cap;
            }
            uint16_t written = 0, lines_done = 0;
            uint8_t mode = req.pack_mode;

            if (mode == COPROC_FB_PACK_CCC) {
                /* BTC4 blocks laid out as the UzenetTube CCC kernel reads them.
                 * When COPROC_FB_READ_DELTA is set in req.reserved, each 4-line
                 * block row begins with a 1-byte tag:
                 *   0x00       : row unchanged vs fb_prev (0 trailing bytes)
                 *   0x01..0xFE : N changed blocks, each 5 B { bx, fg, bg, pat_hi, pat_lo }
                 *   0xFF       : full raw CCC row (bw*4 B: 2*bw fg/bg, bw pat_hi, bw pat_lo)
                 */
                if ((req.start_line & 3u) || fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, req.start_line); return;
                }
                uint16_t bw = (uint16_t)((ctx->fb_w + 3u) / 4u);
                uint16_t row_bytes = (uint16_t)(bw * 4u);
                int delta = (rflags & COPROC_FB_READ_DELTA) != 0;
                if (delta) {
                    uint32_t need = (uint32_t)ctx->fb_w * ctx->fb_h;
                    if (!ctx->fb_prev || ctx->fb_prev_cap < need) {
                        cp_free(ctx, ctx->fb_prev);
                        ctx->fb_prev = (uint8_t *)cp_alloc(ctx, need);
                        if (ctx->fb_prev) {
                            memset(ctx->fb_prev, 0, need);
                            ctx->fb_prev_cap = need;
                            memset(ctx->fb_prev_rows, 0, sizeof(ctx->fb_prev_rows));
                        } else {
                            ctx->fb_prev_cap = 0;
                            delta = 0;
                        }
                    }
                }
                for (uint16_t by = 0; lines_done < req.line_count; by++) {
                    uint16_t y = (uint16_t)(req.start_line + by * 4u);
                    if (y >= ctx->fb_h) break;
                    if (!delta) {
                        if (written + row_bytes > avail) break;
                        uint8_t *row = dst + written;
                        for (uint16_t bx = 0; bx < bw; bx++) {
                            uint8_t blk[4];
                            btc4_encode_block(ctx->fb_pixels, ctx->fb_w, ctx->fb_h, (uint16_t)(bx * 4u), y, blk);
                            uint16_t m = (uint16_t)(blk[2] | ((uint16_t)blk[3] << 8));
                            uint8_t nib[4];
                            for (uint8_t r = 0; r < 4u; r++) {
                                uint8_t bits = (uint8_t)((m >> (r * 4u)) & 0x0Fu);
                                nib[r] = (uint8_t)(((bits & 1u) << 3) | ((bits & 2u) << 1) |
                                                   ((bits & 4u) >> 1) | ((bits & 8u) >> 3));
                            }
                            row[2u * bx] = blk[1];
                            row[2u * bx + 1u] = blk[0];
                            row[2u * bw + bx] = (uint8_t)((nib[0] << 4) | nib[1]);
                            row[3u * bw + bx] = (uint8_t)((nib[2] << 4) | nib[3]);
                        }
                        written = (uint16_t)(written + row_bytes);
                        if (ctx->fb_prev && ctx->fb_prev_cap >= (uint32_t)ctx->fb_w * ctx->fb_h) {
                            uint16_t brow = (uint16_t)(y >> 2);
                            uint16_t copy_h = (uint16_t)((y + 4u <= ctx->fb_h) ? 4u : (uint16_t)(ctx->fb_h - y));
                            memcpy(ctx->fb_prev + (uint32_t)y * ctx->fb_w,
                                   ctx->fb_pixels + (uint32_t)y * ctx->fb_w,
                                   (size_t)copy_h * ctx->fb_w);
                            if (brow < 64u) ctx->fb_prev_rows[brow >> 3] |= (uint8_t)(1u << (brow & 7u));
                        }
                    } else {
                        uint16_t brow = (uint16_t)(y >> 2);
                        int prev_valid = (brow < 64u) &&
                                         ((ctx->fb_prev_rows[brow >> 3] & (uint8_t)(1u << (brow & 7u))) != 0u);
                        uint8_t ch_bx[64], ch_fg[64], ch_bg[64], ch_hi[64], ch_lo[64];
                        uint16_t cnt = 0;
                        int force_full = (!prev_valid || bw > 64u);
                        if (!force_full) {
                            for (uint16_t bx = 0; bx < bw; bx++) {
                                uint8_t blk[4], pblk[4];
                                btc4_encode_block(ctx->fb_pixels, ctx->fb_w, ctx->fb_h, (uint16_t)(bx * 4u), y, blk);
                                btc4_encode_block(ctx->fb_prev, ctx->fb_w, ctx->fb_h, (uint16_t)(bx * 4u), y, pblk);
                                if (memcmp(blk, pblk, 4) == 0) continue;
                                if ((uint16_t)(cnt * 5u) + 5u >= row_bytes || cnt >= 64u) {
                                    force_full = 1;
                                    break;
                                }
                                uint16_t m = (uint16_t)(blk[2] | ((uint16_t)blk[3] << 8));
                                uint8_t nib[4];
                                for (uint8_t r = 0; r < 4u; r++) {
                                    uint8_t bits = (uint8_t)((m >> (r * 4u)) & 0x0Fu);
                                    nib[r] = (uint8_t)(((bits & 1u) << 3) | ((bits & 2u) << 1) |
                                                       ((bits & 4u) >> 1) | ((bits & 8u) >> 3));
                                }
                                ch_bx[cnt] = (uint8_t)bx;
                                ch_fg[cnt] = blk[1];
                                ch_bg[cnt] = blk[0];
                                ch_hi[cnt] = (uint8_t)((nib[0] << 4) | nib[1]);
                                ch_lo[cnt] = (uint8_t)((nib[2] << 4) | nib[3]);
                                cnt++;
                            }
                        }
                        if (force_full) {
                            if (written + 1u + row_bytes > avail) break;
                            dst[written++] = 0xFFu;
                            uint8_t *row = dst + written;
                            for (uint16_t bx = 0; bx < bw; bx++) {
                                uint8_t blk[4];
                                btc4_encode_block(ctx->fb_pixels, ctx->fb_w, ctx->fb_h, (uint16_t)(bx * 4u), y, blk);
                                uint16_t m = (uint16_t)(blk[2] | ((uint16_t)blk[3] << 8));
                                uint8_t nib[4];
                                for (uint8_t r = 0; r < 4u; r++) {
                                    uint8_t bits = (uint8_t)((m >> (r * 4u)) & 0x0Fu);
                                    nib[r] = (uint8_t)(((bits & 1u) << 3) | ((bits & 2u) << 1) |
                                                       ((bits & 4u) >> 1) | ((bits & 8u) >> 3));
                                }
                                row[2u * bx] = blk[1];
                                row[2u * bx + 1u] = blk[0];
                                row[2u * bw + bx] = (uint8_t)((nib[0] << 4) | nib[1]);
                                row[3u * bw + bx] = (uint8_t)((nib[2] << 4) | nib[3]);
                            }
                            written = (uint16_t)(written + row_bytes);
                        } else if (cnt == 0u) {
                            if (written + 1u > avail) break;
                            dst[written++] = 0x00u;
                        } else {
                            uint16_t need_b = (uint16_t)(1u + cnt * 5u);
                            if (written + need_b > avail) break;
                            dst[written++] = (uint8_t)cnt;
                            for (uint16_t k = 0; k < cnt; k++) {
                                dst[written++] = ch_bx[k];
                                dst[written++] = ch_fg[k];
                                dst[written++] = ch_bg[k];
                                dst[written++] = ch_hi[k];
                                dst[written++] = ch_lo[k];
                            }
                        }
                        if ((force_full || cnt > 0u) && ctx->fb_prev &&
                            ctx->fb_prev_cap >= (uint32_t)ctx->fb_w * ctx->fb_h) {
                            uint16_t copy_h = (uint16_t)((y + 4u <= ctx->fb_h) ? 4u : (uint16_t)(ctx->fb_h - y));
                            memcpy(ctx->fb_prev + (uint32_t)y * ctx->fb_w,
                                   ctx->fb_pixels + (uint32_t)y * ctx->fb_w,
                                   (size_t)copy_h * ctx->fb_w);
                            if (brow < 64u) ctx->fb_prev_rows[brow >> 3] |= (uint8_t)(1u << (brow & 7u));
                        }
                    }
                    lines_done = (uint16_t)(lines_done + 4u);
                }
                if (lines_done > req.line_count) lines_done = req.line_count;
                COPROC_ADD_CYC(ctx, (uint32_t)bw * ((uint32_t)(lines_done + 3u) >> 2) *
                               (delta ? COPROC_CYC_BTC4_PER_BLK * 2u : COPROC_CYC_BTC4_PER_BLK));
                coproc_rsp_fb_lines_t rsp = { req.start_line, lines_done, bw, ctx->fb_fmt, mode };
                memcpy(out, &rsp, sizeof(rsp));
                send_fn(u, COPROC_RSP_FB_LINES, seq, out, (uint16_t)(sizeof(rsp) + written));
                break;
            }

            if (mode == COPROC_FB_PACK_BTC4) {
                if (fb_is_2bpp(ctx) || fb_is_4bpp(ctx)) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, mode); return;
                }
                uint16_t bw = (uint16_t)((ctx->fb_w + 3u) / 4u);
                uint16_t bh = (uint16_t)((req.line_count + 3u) / 4u);
                uint32_t nb = (uint32_t)bw * bh;
                int delta = (rflags & COPROC_FB_READ_DELTA) != 0;
                uint16_t mask_bytes = delta ? (uint16_t)((nb + 7u) / 8u) : 0u;
                if (delta && !ctx->fb_prev) {
                    uint32_t need = (uint32_t)ctx->fb_w * ctx->fb_h;
                    ctx->fb_prev = (uint8_t *)cp_alloc(ctx, need);
                    if (ctx->fb_prev) { memset(ctx->fb_prev, 0, need); ctx->fb_prev_cap = need; }
                    else { delta = 0; mask_bytes = 0; }
                }
                if (mask_bytes > avail) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, mask_bytes); return;
                }
                uint8_t *dmask = dst;
                if (mask_bytes) memset(dmask, 0, mask_bytes);
                written = mask_bytes;
                uint32_t bi = 0;
                for (uint16_t by = 0; by < bh; by++) {
                    uint16_t y = (uint16_t)(req.start_line + by * 4u);
                    if (y >= ctx->fb_h) break;
                    for (uint16_t bx = 0; bx < bw; bx++, bi++) {
                        uint8_t blk[4];
                        btc4_encode_block(ctx->fb_pixels, ctx->fb_w, ctx->fb_h, (uint16_t)(bx * 4u), y, blk);
                        if (delta) {
                            uint8_t pblk[4];
                            btc4_encode_block(ctx->fb_prev, ctx->fb_w, ctx->fb_h, (uint16_t)(bx * 4u), y, pblk);
                            if (memcmp(blk, pblk, 4) == 0) continue;
                            dmask[bi >> 3] |= (uint8_t)(1u << (bi & 7u));
                        }
                        if (written + 4u > avail) goto btc_done;
                        memcpy(dst + written, blk, 4);
                        written = (uint16_t)(written + 4u);
                    }
                    lines_done = (uint16_t)(lines_done + 4u);
                    if (lines_done > req.line_count) lines_done = req.line_count;
                }
btc_done:
                if (delta && lines_done > 0u && req.start_line < ctx->fb_h &&
                    ctx->fb_prev && ctx->fb_prev_cap >= (uint32_t)ctx->fb_w * ctx->fb_h) {
                    uint32_t copy_h = lines_done;
                    if (req.start_line + copy_h > ctx->fb_h) copy_h = ctx->fb_h - req.start_line;
                    memcpy(ctx->fb_prev + (uint32_t)req.start_line * ctx->fb_w,
                           ctx->fb_pixels + (uint32_t)req.start_line * ctx->fb_w,
                           copy_h * ctx->fb_w);
                }
                COPROC_ADD_CYC(ctx, (uint32_t)bw * ((uint32_t)(lines_done + 3u) >> 2) *
                               (delta ? COPROC_CYC_BTC4_PER_BLK * 2u : COPROC_CYC_BTC4_PER_BLK));
                coproc_rsp_fb_lines_t rsp = { req.start_line, lines_done, bw, ctx->fb_fmt, mode };
                memcpy(out, &rsp, sizeof(rsp));
                send_fn(u, COPROC_RSP_FB_LINES, seq, out, (uint16_t)(sizeof(rsp) + written));
                break;
            }

            (void)fb_read_rect_emit(ctx, req.start_line, req.line_count,
                                    0u, st, mode, y_base, y_step, half_x, avail,
                                    0, 0, (rflags & COPROC_FB_READ_DELTA) != 0,
                                    seq, hdr, send_fn, u, NULL);
            break;
        }

        case COPROC_CMD_FB_READ_DIRTY_BATCH: {
            if (hdr->length < sizeof(coproc_cmd_fb_read_dirty_batch_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->fb_pixels) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            coproc_cmd_fb_read_dirty_batch_t req; memcpy(&req, payload, sizeof(req));
            uint16_t cap = (req.max_bytes && req.max_bytes < COPROC_MAX_PAYLOAD)
                         ? req.max_bytes : COPROC_MAX_PAYLOAD;
            if (cap < sizeof(coproc_rsp_fb_batch_t)) cap = (uint16_t)sizeof(coproc_rsp_fb_batch_t);
            uint8_t *out = ensure_scratch(ctx, cap);
            if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cap); return; }

            coproc_rsp_fb_batch_t rsp;
            uint16_t pos = 0u;
            uint8_t berr = fb_pack_dirty_batch_into(ctx, req.strip_lines, req.pack_mode,
                                                    req.start_strip, req.flags, req.dirty_mask,
                                                    out + sizeof(rsp),
                                                    (uint16_t)(cap - sizeof(rsp)),
                                                    &rsp, &pos, NULL);
            if (berr) { send_err_hdr(send_fn, u, hdr, berr, req.pack_mode); return; }
            memcpy(out, &rsp, sizeof(rsp));
            send_fn(u, COPROC_RSP_FB_BATCH, seq, out, (uint16_t)(sizeof(rsp) + pos));
            break;
        }

        case COPROC_CMD_FB_READ_RECT: {
            if (hdr->length < sizeof(coproc_cmd_fb_read_rect_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->fb_pixels) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            coproc_cmd_fb_read_rect_t req; memcpy(&req, payload, sizeof(req));
            uint16_t avail = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_fb_lines_t));
            uint8_t cap_blocks = (uint8_t)(req.flags >> 4);
            if (cap_blocks != 0u) {
                uint16_t user_cap = (uint16_t)((uint16_t)cap_blocks * 256u);
                if (user_cap < avail) avail = user_cap;
            }
            int keep_dirty = (req.flags & COPROC_FB_RRECT_KEEP_DIRTY) != 0;
            (void)fb_read_rect_emit(ctx, req.start_line, req.line_count,
                                    req.x_byte, req.w_bytes, req.pack_mode,
                                    req.start_line, 1u, 0, avail,
                                    keep_dirty, 0, (req.flags & COPROC_FB_READ_DELTA) != 0,
                                    seq, hdr, send_fn, u, NULL);
            break;
        }

        case COPROC_CMD_FB_READ_STREAM: {
            if (hdr->length < sizeof(coproc_cmd_fb_read_stream_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->fb_pixels) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            coproc_cmd_fb_read_stream_t req; memcpy(&req, payload, sizeof(req));
            uint16_t avail = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_fb_lines_t));
            uint8_t cap_blocks = (uint8_t)(req.flags >> 4);
            if (cap_blocks != 0u) {
                uint16_t user_cap = (uint16_t)((uint16_t)cap_blocks * 256u);
                if (user_cap < avail) avail = user_cap;
            }
            uint8_t chunk_rows = req.chunk_rows ? req.chunk_rows : 2u;
            if (chunk_rows > 16u) chunk_rows = 16u;
            int skip_clean = (req.flags & COPROC_FB_RSTREAM_SKIP_CLEAN) != 0;

            uint16_t y_cur = req.start_line;
            uint16_t rem = req.line_count;
            uint16_t emitted_pkts = 0u;
            uint16_t last_emitted_end = req.start_line;

            while (rem > 0u && y_cur < ctx->fb_h) {
                uint16_t want = rem < chunk_rows ? rem : chunk_rows;
                int emitted = 0;
                int32_t done = fb_read_rect_emit(ctx, y_cur, want,
                                                 req.x_byte, req.w_bytes, req.pack_mode,
                                                 y_cur, 1u, 0, avail,
                                                 0, skip_clean, (req.flags & COPROC_FB_READ_DELTA) != 0,
                                                 seq, hdr, send_fn, u, &emitted);
                if (done < 0) return;
                if (emitted) {
                    emitted_pkts++;
                    last_emitted_end = (uint16_t)(y_cur + (uint16_t)done);
                }
                if (done == 0) break;
                y_cur = (uint16_t)(y_cur + (uint16_t)done);
                rem = (uint16_t)(rem - (uint16_t)done);
            }
            if (emitted_pkts == 0u || (skip_clean && last_emitted_end < y_cur)) {
                uint16_t st_full = fb_stride(ctx->fb_w, ctx->fb_fmt);
                uint16_t rw = (req.x_byte >= st_full) ? 0u :
                              ((req.w_bytes == 0u || (uint32_t)req.x_byte + req.w_bytes > st_full)
                               ? (uint16_t)(st_full - req.x_byte) : req.w_bytes);
                coproc_rsp_fb_lines_t rsp = { y_cur, 0u, rw, ctx->fb_fmt, req.pack_mode };
                send_fn(u, COPROC_RSP_FB_LINES, seq, &rsp, (uint16_t)sizeof(rsp));
            }
            break;
        }

        case COPROC_CMD_VM_CONFIG: {
            if (hdr->length < sizeof(coproc_cmd_vm_config_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_vm_config_t cfg; memcpy(&cfg, payload, sizeof(cfg));
            if (ctx->engine_kind == COPROC_ENGINE_FIBERS || ctx->engine_kind == COPROC_ENGINE_NONE) {
                switch_engine(ctx, COPROC_ENGINE_VM);
            }
            memset(&ctx->vm, 0, sizeof(ctx->vm));
            if (ctx->plat.vm_net_fn) {
                (void)ctx->plat.vm_net_fn(ctx->plat.user, COPROC_VM_NET_CLOSE, 0u, 0u, 0u, NULL, 0u);
            }
            ctx->vm.code_slot = cfg.code_slot;
            ctx->vm.data_slot = cfg.data_slot;
            ctx->vm.entry_pc  = cfg.entry_pc;
            ctx->vm.stack_top = cfg.stack_top;
            ctx->vm_configured = 1u;
            ctx->vm_tick_pc        = cfg.tick_pc;
            ctx->vm_tick_fuel      = 0u;
            if (hdr->length >= sizeof(cfg) + sizeof(coproc_vm_config_tail_t)) {
                coproc_vm_config_tail_t tail; memcpy(&tail, payload + sizeof(cfg), sizeof(tail));
                ctx->vm_tick_fuel = tail.tick_fuel;
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_VM_STEP: {
            if (hdr->length < sizeof(coproc_cmd_vm_step_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->vm_configured || ctx->engine_kind == COPROC_ENGINE_FIBERS) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_VM_FAULT, ctx->engine_kind); return;
            }
            coproc_cmd_vm_step_t step; memcpy(&step, payload, sizeof(step));
            if (sizeof(step) + step.in_bytes > hdr->length) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, step.in_bytes); return;
            }
            uint16_t dsz = 0;
            uint8_t *data = slot_ptr(ctx, ctx->vm.data_slot, &dsz);
            if (!data) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, ctx->vm.data_slot); return; }
            if (step.in_bytes) {
                if (step.reserved == COPROC_PATCH_SPARSE || step.reserved == COPROC_PATCH_XOR_SPARSE) {
                    if (step.in_offset > dsz ||
                        coproc_apply_patch(data + step.in_offset, (uint16_t)(dsz - step.in_offset),
                                           payload + sizeof(step), step.in_bytes, step.reserved) != 0) {
                        send_err_hdr(send_fn, u, hdr, COPROC_ERR_VM_FAULT, step.in_offset); return;
                    }
                } else {
                    if ((uint32_t)step.in_offset + step.in_bytes > dsz) {
                        send_err_hdr(send_fn, u, hdr, COPROC_ERR_VM_FAULT, step.in_offset); return;
                    }
                    memcpy(data + step.in_offset, payload + sizeof(step), step.in_bytes);
                }
            }
            if (step.reset_pc) {
                memset(ctx->vm.r, 0, sizeof(ctx->vm.r));
                ctx->vm.alu_flags = 0;
                ctx->vm.r[13] = ctx->vm.stack_top;
                ctx->vm.r[15] = ctx->vm.entry_pc;
            }
            uint16_t steps_run = 0;
            uint8_t fault = 0;
            uint8_t status = vm_run_core(ctx, &ctx->vm, step.fuel_limit, &steps_run, &fault, u);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                uint16_t max_out = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_vm_result_t));
                uint16_t out_len = (step.out_bytes <= max_out && (uint32_t)step.out_offset + step.out_bytes <= dsz)
                                 ? step.out_bytes : 0;
                uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_vm_result_t) + out_len);
                if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, out_len); return; }
                coproc_rsp_vm_result_t res = { status, fault, steps_run, (uint16_t)ctx->vm.r[15], out_len };
                memcpy(out, &res, sizeof(res));
                if (out_len) memcpy(out + sizeof(res), data + step.out_offset, out_len);
                send_fn(u, COPROC_RSP_VM_RESULT, seq, out, (uint16_t)(sizeof(res) + out_len));
            }
            break;
        }

        case COPROC_CMD_VM_FIBER_CTL: {
            if (hdr->length < sizeof(coproc_cmd_vm_fiber_ctl_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_vm_fiber_ctl_t cmd; memcpy(&cmd, payload, sizeof(cmd));
            ctx->vm_configured = 0u;
            switch_engine(ctx, COPROC_ENGINE_FIBERS);
            if (!ctx->exec.fibers) {
                ctx->exec.fibers = (coproc_vm_fiber_t *)cp_alloc(ctx, sizeof(coproc_vm_fiber_t) * COPROC_MAX_VM_FIBERS);
                if (!ctx->exec.fibers) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
                memset(ctx->exec.fibers, 0, sizeof(coproc_vm_fiber_t) * COPROC_MAX_VM_FIBERS);
            }
            if (cmd.ctl_op == COPROC_FIBER_RESET_ALL) {
                memset(ctx->exec.fibers, 0, sizeof(coproc_vm_fiber_t) * COPROC_MAX_VM_FIBERS);
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            } else if (cmd.fiber_id >= COPROC_MAX_VM_FIBERS) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, cmd.fiber_id);
            } else if (cmd.ctl_op == COPROC_FIBER_SPAWN) {
                coproc_vm_fiber_t *f = &ctx->exec.fibers[cmd.fiber_id];
                memset(f, 0, sizeof(*f));
                f->active = 1;
                f->status = COPROC_VM_STATUS_YIELDED;
                f->vm.code_slot = cmd.code_slot;
                f->vm.data_slot = cmd.data_slot;
                f->vm.entry_pc  = cmd.entry_pc;
                f->vm.stack_top = cmd.stack_top;
                f->vm.r[13] = cmd.stack_top;
                f->vm.r[15] = cmd.entry_pc;
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            } else if (cmd.ctl_op == COPROC_FIBER_KILL) {
                ctx->exec.fibers[cmd.fiber_id].active = 0;
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            } else if (cmd.ctl_op == COPROC_FIBER_QUERY) {
                coproc_vm_fiber_t *f = &ctx->exec.fibers[cmd.fiber_id];
                coproc_rsp_vm_result_t res = {
                    f->active ? f->status : COPROC_VM_STATUS_HALTED,
                    f->fault_code, f->steps_total, (uint16_t)f->vm.r[15], 0
                };
                send_fn(u, COPROC_RSP_VM_RESULT, seq, &res, (uint16_t)sizeof(res));
            } else {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_OPCODE, cmd.ctl_op);
            }
            break;
        }

        case COPROC_CMD_VM_FIBER_STEP: {
            if (hdr->length < sizeof(coproc_cmd_vm_fiber_step_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (ctx->engine_kind != COPROC_ENGINE_FIBERS || !ctx->exec.fibers) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_VM_FAULT, ctx->engine_kind); return;
            }
            coproc_cmd_vm_fiber_step_t st; memcpy(&st, payload, sizeof(st));
            uint16_t ran = 0, total_steps = 0, max_f = st.max_fibers ? st.max_fibers : COPROC_MAX_VM_FIBERS;
            uint8_t faults = 0;
            for (uint16_t i = 0; i < COPROC_MAX_VM_FIBERS && ran < max_f; i++) {
                coproc_vm_fiber_t *f = &ctx->exec.fibers[i];
                if (!f->active || f->status == COPROC_VM_STATUS_HALTED || f->status == COPROC_VM_STATUS_FAULT) continue;
                uint16_t sr = 0; uint8_t fc = 0;
                f->status = vm_run_core(ctx, &f->vm, st.fuel_per_fiber, &sr, &fc, u);
                f->fault_code = fc;
                f->steps_total = (uint16_t)(f->steps_total + sr);
                total_steps = (uint16_t)(total_steps + sr);
                if (f->status == COPROC_VM_STATUS_FAULT) faults++;
                ran++;
            }
            coproc_rsp_vm_result_t res = {
                faults ? COPROC_VM_STATUS_FAULT : COPROC_VM_STATUS_YIELDED,
                faults, total_steps, ran, 0
            };
            send_fn(u, COPROC_RSP_VM_RESULT, seq, &res, (uint16_t)sizeof(res));
            break;
        }

#ifdef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        case COPROC_CMD_CPU_CONFIG:
        case COPROC_CMD_CPU_PAGER:
        case COPROC_CMD_CPU_PAGE_LOAD:
        case COPROC_CMD_CPU_MMIO:
        case COPROC_CMD_CPU_BANK_MAP:
        case COPROC_CMD_CPU_MMIO_LOG:
        case COPROC_CMD_CPU_BEAM:
        case COPROC_CMD_CPU_STEP:
        case COPROC_CMD_CPU_IRQ:
        case COPROC_CMD_CPU_MEM_MAP:
        case COPROC_CMD_CPU_MEM_IO:
        case COPROC_CMD_CPU_CTL:
        case COPROC_CMD_CPU_IO_HOOK:
            send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0);
            break;
#else
        case COPROC_CMD_CPU_CONFIG: {
            if (hdr->length < sizeof(coproc_cmd_cpu_config_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_config_t cfg; memcpy(&cfg, payload, sizeof(cfg));
            uint16_t msz = 0;
            uint8_t *mem = slot_ptr(ctx, cfg.mem_slot, &msz);
            if (!mem && !(ctx->cpu_ext && ctx->cpu_ext->mem_map_enabled)) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, cfg.mem_slot); return;
            }
            uint8_t next_eng = 0;
            if (cfg.cpu_kind == COPROC_CPU_6502) next_eng = COPROC_ENGINE_6502;
            else if (cfg.cpu_kind == COPROC_CPU_Z80) next_eng = COPROC_ENGINE_Z80;
#if COPROC_ENABLE_68K
            else if (cfg.cpu_kind == COPROC_CPU_68000) next_eng = COPROC_ENGINE_68000;
#endif
            else if (cfg.cpu_kind == COPROC_CPU_CP1610) next_eng = COPROC_ENGINE_CP1610;
            else if (cfg.cpu_kind == COPROC_CPU_6809) next_eng = COPROC_ENGINE_6809;
            else { send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, cfg.cpu_kind); return; }
            switch_engine(ctx, next_eng);
            ctx->cpu_mem_slot = cfg.mem_slot;
            if (ctx->pager.mode != COPROC_PAGER_OFF &&
                (!mem || (uint32_t)ctx->pager.num_frames * COPROC_PAGE_SIZE > msz)) {
                coproc_pager_reset(&ctx->pager, COPROC_PAGER_OFF, 0, 0, 0, 0);
            }
            if (cfg.flags & COPROC_CPU_CFG_RESET) {
                if (ctx->cpu_ext) {
                    ctx->cpu_ext->total_cycles = 0u;
                    ctx->cpu_ext->io_next_event = 0u;
                    ctx->cpu_ext->io_irq_level = 0u;
                    ctx->cpu_ext->io_firq_level = 0u;
                    ctx->cpu_ext->io_nmi_edge = 0u;
                    ctx->cpu_ext->stop_reason = 0u;
                    ctx->cpu_ext->bp_skip_once = 0u;
                    ctx->cpu_ext->trap_reply_ready = 0u;
                    ctx->cpu_ext->flash_cache_valid_mask = 0u;
                }
                coproc_apu_reset_enc(ctx);
                coproc_cpu_bus_t bus = {
                    mem, msz, &ctx->pager, &ctx->mmio, ctx->plat.flash_read_fn, u, NULL, ctx->cpu_ext, 0u, 0u
                };
                ctx->pager.page_miss = 0;
                if (next_eng == COPROC_ENGINE_6502) coproc_6502_reset(&ctx->exec.cpu6502, &bus, cfg.init_pc, cfg.init_sp);
                else if (next_eng == COPROC_ENGINE_Z80) coproc_z80_reset(&ctx->exec.cpuz80, cfg.init_pc, cfg.init_sp);
                else if (next_eng == COPROC_ENGINE_CP1610) coproc_cp1610_reset(&ctx->exec.cp1610, cfg.init_pc, cfg.init_sp);
                else if (next_eng == COPROC_ENGINE_6809) coproc_6809_reset(&ctx->exec.cpu6809, &bus, cfg.init_pc, cfg.init_sp);
#if COPROC_ENABLE_68K
                else coproc_68k_reset(&ctx->exec.cpu68k, &bus, cfg.init_pc, cfg.init_sp);
#endif
            }
            if (next_eng == COPROC_ENGINE_6502) {
                ctx->exec.cpu6502.zb = (cfg.flags & COPROC_CPU_CFG_HUC6280) ? 0x2000u : 0u;
            }
            if (next_eng == COPROC_ENGINE_Z80) {
                ctx->exec.cpuz80.sm83_mode = (cfg.flags & COPROC_CPU_CFG_SM83) ? 1u : 0u;
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_PAGER: {
            if (hdr->length < sizeof(coproc_cmd_cpu_pager_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_pager_t pc; memcpy(&pc, payload, sizeof(pc));
            if (pc.mode > COPROC_PAGER_HOST) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, pc.mode); return;
            }
            if (pc.mode == COPROC_PAGER_OFF) {
                coproc_pager_reset(&ctx->pager, COPROC_PAGER_OFF, 0, 0, 0, 0);
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            uint16_t msz = 0;
            uint8_t *mem = slot_ptr(ctx, ctx->cpu_mem_slot, &msz);
            if (!mem || msz < COPROC_PAGE_SIZE) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, msz); return;
            }
            uint8_t avail = (uint8_t)(msz >> COPROC_PAGE_SHIFT);
            uint8_t frames = pc.num_frames ? pc.num_frames : avail;
            if (frames == 0 || frames > avail || frames > COPROC_MAX_PAGE_CACHE) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, frames); return;
            }
            coproc_pager_reset(&ctx->pager, pc.mode, frames, pc.page_count, pc.ram_pages, pc.flash_base);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_PAGE_LOAD: {
            if (hdr->length < sizeof(coproc_cmd_cpu_page_load_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_page_load_t pl; memcpy(&pl, payload, sizeof(pl));
            uint16_t chunk = (uint16_t)(hdr->length - sizeof(pl));
            if ((uint32_t)pl.byte_offset + chunk > COPROC_PAGE_SIZE) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, pl.byte_offset); return;
            }
            uint16_t msz = 0;
            uint8_t *mem = slot_ptr(ctx, ctx->cpu_mem_slot, &msz);
            uint32_t frame_off = 0;
            if (!mem || coproc_pager_map_for_load(&ctx->pager, mem, msz, pl.vpage, &frame_off) < 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, pl.vpage); return;
            }
            if (chunk) memcpy(mem + frame_off + pl.byte_offset, payload + sizeof(pl), chunk);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_MMIO: {
            if (hdr->length < sizeof(coproc_cmd_cpu_mmio_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_mmio_t mm; memcpy(&mm, payload, sizeof(mm));
            ctx->mmio.enabled = mm.enabled;
            ctx->mmio.base = mm.mmio_base;
            ctx->mmio.pad0 = mm.pad0;
            ctx->mmio.pad1 = mm.pad1;
            ctx->mmio.frame_tick = mm.frame_tick;
            ctx->mmio.fb_action = ctx_mmio_fb_action;
            ctx->mmio.fb_ctx = ctx;
            if (mm.clear_sfx) {
                uint8_t n = ctx->mmio.sfx_count;
                uint8_t sfx_out[COPROC_MMIO_SFX_MAX];
                if (n) memcpy(sfx_out, ctx->mmio.sfx_fifo, n);
                ctx->mmio.sfx_count = 0;
                send_fn(u, COPROC_RSP_DATA_BLOB, seq, sfx_out, n);
            } else if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            }
            break;
        }

        case COPROC_CMD_CPU_BANK_MAP: {
            if (hdr->length < sizeof(coproc_cmd_cpu_bank_map_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_bank_map_t bm; memcpy(&bm, payload, sizeof(bm));
            if (bm.rule_count > COPROC_MAX_BANK_RULES ||
                hdr->length < sizeof(bm) + (size_t)bm.rule_count * sizeof(coproc_bank_rule_t)) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, bm.rule_count); return;
            }
            ctx->pager.bank_rule_count = bm.rule_count;
            memset(ctx->pager.bank_rules, 0, sizeof(ctx->pager.bank_rules));
            for (uint8_t i = 0; i < bm.rule_count; i++) {
                memcpy(&ctx->pager.bank_rules[i],
                       payload + sizeof(bm) + (size_t)i * sizeof(coproc_bank_rule_t),
                       sizeof(coproc_bank_rule_t));
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_MMIO_LOG: {
            if (hdr->length < sizeof(coproc_cmd_cpu_mmio_log_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_mmio_log_t ml; memcpy(&ml, payload, sizeof(ml));
            if (ml.enabled && !ctx->mmio.log_buf) {
                ctx->mmio.log_buf = (coproc_mmio_log_entry_t *)cp_alloc(
                    ctx, COPROC_MMIO_LOG_CAP * sizeof(coproc_mmio_log_entry_t));
                if (!ctx->mmio.log_buf) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, COPROC_MMIO_LOG_CAP);
                    return;
                }
            }
            ctx->mmio.log_enabled = ml.enabled;
            ctx->mmio.log_flags = ml.flags;
            ctx->mmio.log_lo = ml.lo;
            ctx->mmio.log_hi = ml.hi;
            if (ml.flags & COPROC_MMIO_LOG_DRAIN) {
                uint16_t cnt = ctx->mmio.log_count;
                int compact = (ml.flags & COPROC_MMIO_LOG_COMPACT) &&
                              (ctx->mmio.log_hi >= ctx->mmio.log_lo) &&
                              ((uint32_t)(ctx->mmio.log_hi - ctx->mmio.log_lo) <= 255u);
                uint32_t esz = compact ? 2u : sizeof(coproc_mmio_log_entry_t);
                uint32_t out_sz = (uint32_t)sizeof(coproc_rsp_mmio_log_t) + (uint32_t)cnt * esz;
                uint8_t *out = ensure_scratch(ctx, out_sz);
                if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, cnt); return; }
                coproc_rsp_mmio_log_t rsp = { cnt, ctx->mmio.log_dropped };
                memcpy(out, &rsp, sizeof(rsp));
                if (cnt && ctx->mmio.log_buf) {
                    if (compact) {
                        uint8_t *dst = out + sizeof(rsp);
                        for (uint16_t i = 0; i < cnt; i++) {
                            dst[i * 2u]      = (uint8_t)(ctx->mmio.log_buf[i].addr - ctx->mmio.log_lo);
                            dst[i * 2u + 1u] = ctx->mmio.log_buf[i].val;
                        }
                    } else {
                        memcpy(out + sizeof(rsp), ctx->mmio.log_buf,
                               (size_t)cnt * sizeof(coproc_mmio_log_entry_t));
                    }
                }
                ctx->mmio.log_count = 0;
                ctx->mmio.log_dropped = 0;
                send_fn(u, compact ? COPROC_RSP_MMIO_LOG_COMPACT : COPROC_RSP_MMIO_LOG,
                        seq, out, (uint16_t)out_sz);
            } else if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            }
            break;
        }

        case COPROC_CMD_CPU_BEAM: {
            if (hdr->length < sizeof(coproc_cmd_cpu_beam_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_beam_t bm; memcpy(&bm, payload, sizeof(bm));
            uint8_t tc = (bm.timer_count > COPROC_BEAM_MAX_TIMERS) ? COPROC_BEAM_MAX_TIMERS : bm.timer_count;
            if (hdr->length < sizeof(bm) + (uint32_t)tc * sizeof(coproc_beam_timer_cfg_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->beam) {
                if (!(bm.flags & COPROC_BEAM_FLAG_ENABLE)) {
                    if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                    break;
                }
                ctx->beam = (coproc_beam_state_t *)cp_alloc(ctx, sizeof(coproc_beam_state_t));
                if (!ctx->beam) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, sizeof(coproc_beam_state_t));
                    return;
                }
                memset(ctx->beam, 0, sizeof(*ctx->beam));
            }
            coproc_beam_state_t *st = ctx->beam;
            st->enabled = (bm.flags & COPROC_BEAM_FLAG_ENABLE) != 0u;
            st->flags = bm.flags;
            st->ext_flags = bm.ext_flags;
            st->tape_slot = bm.tape_slot;
            st->cyc_per_line = bm.cyc_per_line;
            st->lines_per_frame = bm.lines_per_frame;
            st->stop_at_line = bm.stop_at_line;
            st->vblank_line = bm.vblank_line;
            st->halt_eol_addr = bm.halt_eol_addr;
            st->tape_lo = bm.tape_lo;
            st->tape_hi = bm.tape_hi;
            st->barrier_lo = bm.barrier_lo;
            st->barrier_hi = bm.barrier_hi;
            st->sync_hit = 0u;
            st->tape_full = 0u;
            if (bm.flags & COPROC_BEAM_FLAG_RESET_BEAM) {
                st->beam_cyc = 0u;
                st->tape_count = 0u;
                st->barrier_skip_once = 0u;
            } else if (bm.flags & COPROC_BEAM_FLAG_TAPE_RESET) {
                st->tape_count = 0u;
            }
            if (tc > 0u || (bm.flags & COPROC_BEAM_FLAG_RESET_BEAM)) {
                st->timer_count = tc;
                for (uint8_t i = 0; i < tc; i++) {
                    coproc_beam_timer_cfg_t tcfg;
                    memcpy(&tcfg, payload + sizeof(bm) + (uint32_t)i * sizeof(tcfg), sizeof(tcfg));
                    memset(&st->timers[i], 0, sizeof(st->timers[i]));
                    st->timers[i].cfg = tcfg;
                    st->timers[i].cur_prescale = tcfg.prescale_tab[0] ? tcfg.prescale_tab[0] : 1u;
                    st->timers[i].next_irq_cyc = 0xFFFFFFFFu;
                }
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_STEP: {
            if (hdr->length < sizeof(coproc_cmd_cpu_step_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_step_t st; memcpy(&st, payload, sizeof(st));
            coproc_rsp_cpu_result_t res;
            uint8_t *mem = NULL;
            uint16_t msz = 0u;
            if (coproc_step_active_cpu(ctx, st.cycle_budget, &res, &mem, &msz) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_CPU_FAULT, ctx->engine_kind); return;
            }
            uint16_t max_out = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(res));
            uint16_t out_len = (mem && st.out_bytes <= max_out && (uint32_t)st.out_offset + st.out_bytes <= msz)
                             ? st.out_bytes : 0;
            res.out_bytes = out_len;
            uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(res) + out_len);
            if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, out_len); return; }
            memcpy(out, &res, sizeof(res));
            if (out_len) memcpy(out + sizeof(res), mem + st.out_offset, out_len);
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                send_fn(u, COPROC_RSP_CPU_RESULT, seq, out, (uint16_t)(sizeof(res) + out_len));
            }
            break;
        }

        case COPROC_CMD_CPU_IRQ: {
            if (hdr->length < sizeof(coproc_cmd_cpu_irq_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_irq_t irq; memcpy(&irq, payload, sizeof(irq));
            if (coproc_apply_cpu_irq(ctx, irq.irq_type, irq.vector) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_CPU_FAULT, ctx->engine_kind); return;
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_MEM_MAP: {
            if (hdr->length < sizeof(coproc_cmd_cpu_mem_map_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_mem_map_t mm; memcpy(&mm, payload, sizeof(mm));
            if (mm.first_page > COPROC_MEM_MAP_PAGES ||
                mm.page_count > COPROC_MEM_MAP_PAGES - mm.first_page ||
                hdr->length < sizeof(mm) + (size_t)mm.page_count * sizeof(coproc_mem_region_t)) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, mm.page_count); return;
            }
            coproc_cpu_ext_t *ext = cpu_ext_ensure(ctx);
            if (!ext) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
            ext->mem_map_enabled = mm.enabled ? 1u : 0u;
            uint8_t need_flash = 0u;
            for (uint8_t i = 0; i < mm.page_count; i++) {
                coproc_mem_region_t r;
                memcpy(&r, payload + sizeof(mm) + (size_t)i * sizeof(r), sizeof(r));
                ext->mem_map[mm.first_page + i] = r;
                if (r.kind == COPROC_MAP_FLASH_RO) need_flash = 1u;
            }
            if (need_flash && !ext->flash_cache) {
                ext->flash_cache = (uint8_t *)cp_alloc(ctx, COPROC_PAGE_SIZE);
                if (!ext->flash_cache) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, COPROC_PAGE_SIZE); return;
                }
                ext->flash_cache_valid_mask = 0u;
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_CPU_MEM_IO: {
            if (hdr->length < sizeof(coproc_cmd_cpu_mem_io_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_mem_io_t mio; memcpy(&mio, payload, sizeof(mio));
            uint16_t msz = 0;
            uint8_t *mem = slot_ptr(ctx, ctx->cpu_mem_slot, &msz);
            coproc_cpu_bus_t bus = { mem, msz, &ctx->pager, &ctx->mmio, ctx->plat.flash_read_fn, u, NULL, ctx->cpu_ext, 0u, 0u };
            if (mio.op == COPROC_MEM_OP_WATCH_CFG) {
                coproc_cpu_ext_t *ext = cpu_ext_ensure(ctx);
                if (!ext) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
                if (mio.len == 0u) {
                    ext->watch_enabled = 0u;
                    ext->watch_dirty_mask = 0u;
                } else {
                    uint8_t sh = 5u;
                    while (sh < 8u && ((uint32_t)32u << sh) < mio.len) sh++;
                    ext->watch_enabled = 1u;
                    ext->watch_shift = sh;
                    ext->watch_lo = mio.addr;
                    ext->watch_hi = (uint16_t)(mio.addr + mio.len);
                    ext->watch_dirty_mask = (mio.flags & COPROC_MEM_FLAG_FORCE_ALL) ? 0xFFFFFFFFu : 0u;
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            if (mio.op == COPROC_MEM_OP_WRITE) {
                uint16_t wlen = (uint16_t)(hdr->length - sizeof(mio));
                if (mio.len && mio.len < wlen) wlen = mio.len;
                int bypass = (mio.flags & COPROC_MEM_FLAG_BYPASS_RO) ? 1 : 0;
                const uint8_t *src = payload + sizeof(mio);
                for (uint16_t i = 0; i < wlen; i++) {
                    coproc_cpu_bus_write(&bus, (uint32_t)((uint16_t)(mio.addr + i)), src[i], bypass);
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            if (mio.op == COPROC_MEM_OP_READ || mio.op == COPROC_MEM_OP_READ_RLE) {
                uint16_t max_body = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_cpu_mem_t));
                if (mio.len > max_body) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, mio.len); return;
                }
                uint8_t *out = ensure_scratch(ctx, COPROC_MAX_PAYLOAD);
                if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, mio.len); return; }
                uint8_t *dst = out + sizeof(coproc_rsp_cpu_mem_t);
                coproc_rsp_cpu_mem_t rsp; memset(&rsp, 0, sizeof(rsp));
                rsp.op = mio.op; rsp.flags = mio.flags; rsp.addr = mio.addr; rsp.raw_len = mio.len;
                if (mio.op == COPROC_MEM_OP_READ) {
                    for (uint16_t i = 0; i < mio.len; i++)
                        dst[i] = coproc_cpu_bus_read(&bus, (uint32_t)((uint16_t)(mio.addr + i)));
                    rsp.data_len = mio.len;
                } else {
                    if (mio.len > 1024u) {
                        send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, mio.len); return;
                    }
                    uint8_t *tmp = out + COPROC_MAX_PAYLOAD - mio.len;
                    for (uint16_t i = 0; i < mio.len; i++)
                        tmp[i] = coproc_cpu_bus_read(&bus, (uint32_t)((uint16_t)(mio.addr + i)));
                    uint16_t enc = rle_encode_line(tmp, mio.len, dst, (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(rsp) - mio.len));
                    if (enc == 0xFFFFu) {
                        memmove(dst, tmp, mio.len);
                        rsp.op = COPROC_MEM_OP_READ;
                        rsp.data_len = mio.len;
                    } else {
                        rsp.data_len = enc;
                    }
                }
                memcpy(out, &rsp, sizeof(rsp));
                send_fn(u, COPROC_RSP_CPU_MEM, seq, out, (uint16_t)(sizeof(rsp) + rsp.data_len));
                break;
            }
            if (mio.op == COPROC_MEM_OP_READ_DIRTY) {
                coproc_cpu_ext_t *ext = ctx->cpu_ext;
                if (!ext || !ext->watch_enabled) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_CPU_FAULT, 0); return;
                }
                uint16_t chunk_sz = (uint16_t)(1u << ext->watch_shift);
                uint16_t win_len = (uint16_t)(ext->watch_hi - ext->watch_lo);
                uint8_t nchunks = (uint8_t)((win_len + chunk_sz - 1u) >> ext->watch_shift);
                if (nchunks > 32u) nchunks = 32u;
                uint32_t valid_mask = (nchunks == 32u) ? 0xFFFFFFFFu : ((1UL << nchunks) - 1u);
                uint32_t req_mask = ((mio.flags & COPROC_MEM_FLAG_FORCE_ALL) ? 0xFFFFFFFFu : ext->watch_dirty_mask) & valid_mask;
                uint8_t *out = ensure_scratch(ctx, COPROC_MAX_PAYLOAD);
                if (!out) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
                uint16_t max_body = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_cpu_mem_t));
                uint8_t *dst = out + sizeof(coproc_rsp_cpu_mem_t);
                uint16_t pos = 0;
                uint32_t sent_mask = 0;
                for (uint8_t c = 0; c < nchunks; c++) {
                    if (!(req_mask & (1UL << c))) continue;
                    uint16_t off = (uint16_t)c << ext->watch_shift;
                    uint16_t clen = (win_len - off < chunk_sz) ? (uint16_t)(win_len - off) : chunk_sz;
                    if ((uint32_t)pos + clen > max_body) break;
                    for (uint16_t j = 0; j < clen; j++)
                        dst[pos + j] = coproc_cpu_bus_read(&bus, (uint32_t)((uint16_t)(ext->watch_lo + off + j)));
                    pos = (uint16_t)(pos + clen);
                    sent_mask |= (1UL << c);
                }
                if (!(mio.flags & COPROC_MEM_FLAG_FORCE_ALL) || (mio.flags & COPROC_MEM_FLAG_CLEAR)) {
                    ext->watch_dirty_mask &= ~sent_mask;
                }
                coproc_rsp_cpu_mem_t rsp; memset(&rsp, 0, sizeof(rsp));
                rsp.op = COPROC_MEM_OP_READ_DIRTY;
                rsp.flags = mio.flags;
                rsp.addr = ext->watch_lo;
                rsp.raw_len = chunk_sz;
                rsp.data_len = pos;
                rsp.dirty_mask = sent_mask;
                memcpy(out, &rsp, sizeof(rsp));
                send_fn(u, COPROC_RSP_CPU_MEM, seq, out, (uint16_t)(sizeof(rsp) + pos));
                break;
            }
            send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, mio.op);
            break;
        }

        case COPROC_CMD_CPU_CTL: {
            if (hdr->length < sizeof(coproc_cmd_cpu_ctl_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_ctl_t ctl; memcpy(&ctl, payload, sizeof(ctl));
            if (ctl.op == COPROC_CPU_CTL_GET_REGS) {
                if (ctx->engine_kind != COPROC_ENGINE_6502) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, ctx->engine_kind); return;
                }
                coproc_cpu_regs_6502_t r; memset(&r, 0, sizeof(r));
                r.cpu_kind = COPROC_CPU_6502;
                r.halted = ctx->exec.cpu6502.halted;
                r.a = ctx->exec.cpu6502.a; r.x = ctx->exec.cpu6502.x; r.y = ctx->exec.cpu6502.y;
                r.sp = ctx->exec.cpu6502.sp; r.p = ctx->exec.cpu6502.p;
                r.irq_level = (ctx->exec.cpu6502.irq_level || (ctx->cpu_ext && ctx->cpu_ext->io_irq_level)) ? 1u : 0u;
                r.pc = ctx->exec.cpu6502.pc;
                if (ctx->cpu_ext) {
                    r.trap_addr = ctx->cpu_ext->trap_addr;
                    r.trap_val = ctx->cpu_ext->trap_val;
                    r.trap_kind = ctx->cpu_ext->stop_reason;
                    r.total_cycles = ctx->cpu_ext->total_cycles;
                }
                send_fn(u, COPROC_RSP_CPU_REGS, seq, &r, (uint16_t)sizeof(r));
                break;
            }
            if (ctl.op == COPROC_CPU_CTL_SET_REGS) {
                if (ctx->engine_kind != COPROC_ENGINE_6502 ||
                    hdr->length < sizeof(ctl) + sizeof(coproc_cpu_regs_6502_t)) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, hdr->length); return;
                }
                coproc_cpu_regs_6502_t r; memcpy(&r, payload + sizeof(ctl), sizeof(r));
                ctx->exec.cpu6502.a = r.a; ctx->exec.cpu6502.x = r.x; ctx->exec.cpu6502.y = r.y;
                ctx->exec.cpu6502.sp = r.sp; ctx->exec.cpu6502.p = r.p; ctx->exec.cpu6502.pc = r.pc;
                ctx->exec.cpu6502.halted = r.halted; ctx->exec.cpu6502.irq_level = r.irq_level ? 1u : 0u;
                if (ctx->cpu_ext) {
                    ctx->cpu_ext->bp_skip_once = 0u;
                    ctx->cpu_ext->stop_reason = 0u;
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            if (ctl.op == COPROC_CPU_CTL_SET_BREAKPOINTS) {
                if (ctl.arg0 > COPROC_MAX_CPU_BREAKPOINTS ||
                    hdr->length < sizeof(ctl) + (size_t)ctl.arg0 * 2u) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, ctl.arg0); return;
                }
                coproc_cpu_ext_t *ext = cpu_ext_ensure(ctx);
                if (!ext) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
                ext->bp_count = ctl.arg0;
                ext->bp_skip_once = 0u;
                for (uint8_t i = 0; i < ctl.arg0; i++) {
                    ext->bp_pc[i] = rd_u16(payload + sizeof(ctl) + (size_t)i * 2u);
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            if (ctl.op == COPROC_CPU_CTL_IO_REPLY) {
                coproc_cpu_ext_t *ext = cpu_ext_ensure(ctx);
                if (!ext) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
                ext->trap_reply_addr = ctl.arg1;
                ext->trap_reply_val = ctl.arg0;
                ext->trap_reply_ready = 1u;
                ext->stop_reason = 0u;
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            if (ctl.op == COPROC_CPU_CTL_SET_ADDR_MAP) {
                if (ctl.arg0 > COPROC_MAX_ADDR_MAP_RULES ||
                    hdr->length < sizeof(ctl) + (size_t)ctl.arg0 * sizeof(coproc_addr_map_rule_t)) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, ctl.arg0); return;
                }
                coproc_cpu_ext_t *ext = cpu_ext_ensure(ctx);
                if (!ext) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
                ext->addr_map_count = ctl.arg0;
                for (uint8_t i = 0u; i < ctl.arg0; i++) {
                    memcpy(&ext->addr_map[i],
                           payload + sizeof(ctl) + (size_t)i * sizeof(coproc_addr_map_rule_t),
                           sizeof(coproc_addr_map_rule_t));
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                break;
            }
            send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, ctl.op);
            break;
        }

        case COPROC_CMD_CPU_IO_HOOK: {
            if (hdr->length < sizeof(coproc_cmd_cpu_io_hook_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_cpu_io_hook_t ih; memcpy(&ih, payload, sizeof(ih));
            if (ih.mode > COPROC_IO_HOOK_VM) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, ih.mode); return;
            }
            coproc_cpu_ext_t *ext = cpu_ext_ensure(ctx);
            if (!ext) { send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
            ext->io_mode = ih.mode;
            ext->io_flags = ih.flags;
            ext->io_lo = ih.io_lo;
            ext->io_hi = ih.io_hi;
            ext->io_mbox_off = ih.mbox_off;
            ext->io_fuel = ih.fuel_limit ? ih.fuel_limit : 512u;
            ext->io_vm.code_slot = ih.code_slot;
            ext->io_vm.data_slot = ih.data_slot;
            ext->io_vm.entry_pc = ih.entry_pc;
            ext->io_vm.stack_top = ih.stack_top;
            if ((ih.flags & COPROC_IO_HOOK_FLAG_VM_RESET) || ih.mode != COPROC_IO_HOOK_VM) {
                ext->io_vm_started = 0u;
                ext->io_next_event = 0u;
                ext->io_irq_level = 0u;
                ext->io_nmi_edge = 0u;
                ext->stop_reason = 0u;
                ext->trap_reply_ready = 0u;
            }
            if (ih.mode == COPROC_IO_HOOK_VM && (ih.flags & COPROC_IO_HOOK_FLAG_INIT_TICK)) {
                (void)coproc_cpu_io_vm_invoke(ext, 0u, 0u, 3u);
            }
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }
#endif /* !CONFIG_ESPTOOLPY_FLASHSIZE_1MB */

        case COPROC_CMD_FLASH_INFO: {
            coproc_rsp_flash_info_t info; memset(&info, 0, sizeof(info));
            if (!ctx->plat.flash_info_fn || ctx->plat.flash_info_fn(u, &info) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            send_fn(u, COPROC_RSP_FLASH_INFO, seq, &info, (uint16_t)sizeof(info));
            break;
        }

        case COPROC_CMD_FW_INFO: {
            coproc_rsp_fw_info_t info; memset(&info, 0, sizeof(info));
            if (!ctx->plat.fw_info_fn || ctx->plat.fw_info_fn(u, &info) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            info.feature_level = COPROC_FEATURE_LEVEL;
            send_fn(u, COPROC_RSP_FW_INFO, seq, &info, (uint16_t)sizeof(info));
            break;
        }

        case COPROC_CMD_FW_OTA: {
            if (hdr->length < sizeof(coproc_cmd_fw_ota_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_fw_ota_t oc; memcpy(&oc, payload, sizeof(oc));
            coproc_rsp_fw_ota_t rsp; memset(&rsp, 0, sizeof(rsp));
            if (!ctx->plat.fw_ota_fn) {
                rsp.status = COPROC_OTA_ST_UNSUPPORTED;
            } else {
                const uint8_t *odata = payload + sizeof(oc);
                uint16_t olen = (uint16_t)(hdr->length - sizeof(oc));
                (void)ctx->plat.fw_ota_fn(u, &oc, odata, olen, &rsp);
            }
            send_fn(u, COPROC_RSP_FW_OTA, seq, &rsp, (uint16_t)sizeof(rsp));
            break;
        }

        case COPROC_CMD_CLOCK: {
            coproc_cmd_clock_t cc; memset(&cc, 0, sizeof(cc));
            if (hdr->length >= sizeof(cc)) memcpy(&cc, payload, sizeof(cc));
            else if (hdr->length > 0u) { send_err_len(send_fn, u, hdr); return; }
            coproc_rsp_clock_t rsp; memset(&rsp, 0, sizeof(rsp));
            if (!ctx->plat.clock_io_fn || ctx->plat.clock_io_fn(u, &cc, &rsp) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            send_fn(u, COPROC_RSP_CLOCK, seq, &rsp, (uint16_t)sizeof(rsp));
            break;
        }

        case COPROC_CMD_DIAG: {
            uint8_t page = (hdr->length >= 1u) ? payload[0] : 0u;
            coproc_rsp_diag_t rsp; memset(&rsp, 0, sizeof(rsp));
            rsp.page = page;
            if (!ctx->plat.diag_page_fn) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            uint8_t tot = 0u;
            int r = ctx->plat.diag_page_fn(u, page, rsp.data, &tot);
            rsp.total_pages = tot;
            rsp.valid = (r == 0) ? 1u : 0u;
            send_fn(u, COPROC_RSP_DIAG, seq, &rsp, (uint16_t)sizeof(rsp));
            break;
        }

        case COPROC_CMD_SYS_CTL: {
            if (hdr->length < sizeof(coproc_cmd_sys_ctl_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_sys_ctl_t cmd; memcpy(&cmd, payload, sizeof(cmd));
            uint8_t out_frame[sizeof(coproc_rsp_sys_ctl_t) + 128u];
            coproc_rsp_sys_ctl_t rsp;
            rsp.op = cmd.op;
            rsp.status = COPROC_SYS_ST_UNSUPPORTED;
            uint16_t out_len = 0u;
            if (ctx->plat.sys_ctl_fn) {
                (void)ctx->plat.sys_ctl_fn(
                    u, &cmd,
                    payload + sizeof(cmd), (uint16_t)(hdr->length - sizeof(cmd)),
                    &rsp.status,
                    out_frame + sizeof(rsp),
                    (uint16_t)(sizeof(out_frame) - sizeof(rsp)),
                    &out_len);
                if (out_len > sizeof(out_frame) - sizeof(rsp))
                    out_len = (uint16_t)(sizeof(out_frame) - sizeof(rsp));
            }
            memcpy(out_frame, &rsp, sizeof(rsp));
            send_fn(u, COPROC_RSP_SYS_CTL, seq, out_frame, (uint16_t)(sizeof(rsp) + out_len));
            if (rsp.status == COPROC_SYS_ST_OK && cmd.op == COPROC_SYS_LINK_START) {
                ctx->exit_requested = 1u;
            }
            break;
        }

        case COPROC_CMD_FLASH_WRITE: {
            if (hdr->length < sizeof(coproc_cmd_flash_write_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_flash_write_t fw; memcpy(&fw, payload, sizeof(fw));
            if (sizeof(fw) + fw.byte_len > hdr->length) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, fw.byte_len); return;
            }
            if (!ctx->plat.flash_write_fn || !ctx->fslot_pending) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fw.byte_len); return;
            }
            uint32_t span_off = (uint32_t)ctx->fslot_start_sec * ctx->fslot_page_sz;
            uint32_t span_len = (uint32_t)ctx->fslot_sec_cnt * ctx->fslot_page_sz;
            if (fw.flash_offset < span_off ||
                fw.flash_offset > span_off + span_len ||
                fw.byte_len > (span_off + span_len) - fw.flash_offset) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fw.byte_len); return;
            }
            if (ctx->plat.flash_write_fn(u, fw.flash_offset, payload + sizeof(fw), fw.byte_len) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fw.byte_len); return;
            }
            coproc_apu_invalidate_cache(ctx);
            coproc_vm_xip_invalidate(ctx);
            if (ctx->cpu_ext) ctx->cpu_ext->flash_cache_valid_mask = 0u;
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            break;
        }

        case COPROC_CMD_FLASH_SLOT:
            cmd_flash_slot(ctx, hdr, payload, send_fn);
            break;

        case COPROC_CMD_FLASH_KV:
            cmd_flash_kv(ctx, hdr, payload, send_fn);
            break;

        case COPROC_CMD_NET_FETCH_FLASH:
            cmd_net_fetch_flash(ctx, hdr, payload, send_fn);
            break;

        case COPROC_CMD_PERF:
            cmd_perf(ctx, hdr, payload, send_fn);
            break;

        case COPROC_CMD_LOCKSTEP:
            cmd_lockstep(ctx, hdr, payload, send_fn);
            break;

        case COPROC_CMD_FLASH_LOAD: {
            if (hdr->length < sizeof(coproc_cmd_flash_load_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            coproc_cmd_flash_load_t fl; memcpy(&fl, payload, sizeof(fl));
            if (!ctx->plat.flash_read_fn) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            if (fl.buf_type & COPROC_FLOAD_FLAG_LZ4) {
                uint8_t btype = (uint8_t)(fl.buf_type & COPROC_FLOAD_TYPE_MASK);
                uint32_t src_off = fl.flash_offset;
                uint16_t comp_len = fl.byte_len;
                uint16_t dst_len = 0u;
                if (hdr->length >= sizeof(fl) + 2u) {
                    dst_len = rd_u16(payload + sizeof(fl));
                } else {
                    if (comp_len < 2u) {
                        send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, comp_len); return;
                    }
                    uint8_t lhdr[2];
                    if (ctx->plat.flash_read_fn(u, src_off, lhdr, 2u) != 0) {
                        send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, comp_len); return;
                    }
                    dst_len = rd_u16(lhdr);
                    src_off += 2u;
                    comp_len = (uint16_t)(comp_len - 2u);
                }
                if (fl.dst_slot == COPROC_SLOT_VM_XIP || comp_len == 0u || dst_len == 0u) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, dst_len); return;
                }
                if (fl.dst_slot == 0xFFu && dst_len > COPROC_MAX_PAYLOAD) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, dst_len); return;
                }
                uint8_t *comp = (uint8_t *)cp_alloc(ctx, comp_len);
                if (!comp) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, comp_len); return;
                }
                if (ctx->plat.flash_read_fn(u, src_off, comp, comp_len) != 0) {
                    cp_free(ctx, comp);
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, comp_len); return;
                }
                uint8_t *dst = (fl.dst_slot == 0xFFu)
                             ? ensure_scratch(ctx, dst_len)
                             : slot_alloc(ctx, fl.dst_slot, btype, dst_len);
                if (!dst) {
                    cp_free(ctx, comp);
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, dst_len); return;
                }
                int dec = coproc_lz4_decompress_block(comp, comp_len, dst, dst_len);
                cp_free(ctx, comp);
                if (dec != (int)dst_len) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_DECOMP_FAIL, dst_len); return;
                }
                if (fl.dst_slot == 0xFFu) {
                    send_fn(u, COPROC_RSP_DATA_BLOB, seq, dst, dst_len);
                } else if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                    send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
                }
                break;
            }
            if (fl.dst_slot == 0xFFu) {
                if (fl.byte_len > COPROC_MAX_PAYLOAD) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fl.byte_len); return;
                }
                uint8_t *buf = ensure_scratch(ctx, fl.byte_len ? fl.byte_len : 1u);
                if (!buf || ctx->plat.flash_read_fn(u, fl.flash_offset, buf, fl.byte_len) != 0) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fl.byte_len); return;
                }
                send_fn(u, COPROC_RSP_DATA_BLOB, seq, buf, fl.byte_len);
            } else if (fl.dst_slot == COPROC_SLOT_VM_XIP) {
                if (fl.buf_type != COPROC_BUF_VM_CODE || fl.byte_len < 2u) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_SLOT, fl.dst_slot); return;
                }
                uint8_t probe[2];
                if (ctx->plat.flash_read_fn(u, fl.flash_offset, probe, 2u) != 0 ||
                    ctx->plat.flash_read_fn(u, fl.flash_offset + (uint32_t)fl.byte_len - 2u, probe, 2u) != 0) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fl.byte_len); return;
                }
                ctx->vm_xip_base = fl.flash_offset;
                ctx->vm_xip_bytes = fl.byte_len;
                coproc_vm_xip_invalidate(ctx);
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            } else {
                uint8_t *dst = slot_alloc(ctx, fl.dst_slot, fl.buf_type, fl.byte_len);
                if (!dst || ctx->plat.flash_read_fn(u, fl.flash_offset, dst, fl.byte_len) != 0) {
                    send_err_hdr(send_fn, u, hdr, COPROC_ERR_FLASH_RANGE, fl.byte_len); return;
                }
                if (!(hdr->flags & COPROC_FLAG_NO_ACK)) send_fn(u, COPROC_RSP_ACK, seq, NULL, 0);
            }
            break;
        }

        case COPROC_CMD_UMX_IO: {
            if (hdr->length < sizeof(coproc_cmd_umx_io_t)) {
                send_err_len(send_fn, u, hdr); return;
            }
            if (!ctx->plat.umx_io_fn) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            coproc_cmd_umx_io_t cmd; memcpy(&cmd, payload, sizeof(cmd));
            uint16_t dlen = (uint16_t)(hdr->length - sizeof(cmd));
            if (dlen > COPROC_UMX_MAX_DATA) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, dlen); return;
            }
            uint16_t max_out = COPROC_UMX_MAX_DATA;
            if (cmd.op == COPROC_UMX_OP_DRAIN) {
                uint16_t req = cmd.arg0 ? (uint16_t)((uint16_t)cmd.arg0 * 16u) : 512u;
                if (req > COPROC_UMX_DRAIN_MAX) req = COPROC_UMX_DRAIN_MAX;
                max_out = req;
            }
            uint8_t *buf = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_umx_io_t) + max_out);
            if (!buf) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            coproc_rsp_umx_io_t rsp; memset(&rsp, 0, sizeof(rsp));
            uint16_t out_len = 0;
            int rc = ctx->plat.umx_io_fn(u, &cmd, payload + sizeof(cmd), dlen,
                                         &rsp, buf + sizeof(rsp), max_out, &out_len);
            if (rc != 0) rsp.status = 0xFFu;
            if (out_len > max_out) out_len = max_out;
            memcpy(buf, &rsp, sizeof(rsp));
            send_fn(u, COPROC_RSP_UMX_IO, seq, buf, (uint16_t)(sizeof(rsp) + out_len));
            break;
        }

        case COPROC_CMD_VOICE_OPEN:
        case COPROC_CMD_VOICE_CLOSE:
        case COPROC_CMD_VOICE_CTRL:
        case COPROC_CMD_VOICE_DTMF:
        case COPROC_CMD_VOICE_TICK:
        case COPROC_CMD_VOICE_STATUS:
        case COPROC_CMD_VOICE_CLIP:
        case COPROC_CMD_VOICE_DIAL: {
            if (!ctx->plat.voice_io_fn) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_UNSUPPORTED, 0); return;
            }
            uint16_t cap = (uint16_t)(sizeof(coproc_rsp_voice_tick_t) + COPROC_VOICE_MAX_DATA);
            if (cap < sizeof(coproc_rsp_voice_status_t)) cap = (uint16_t)sizeof(coproc_rsp_voice_status_t);
            uint8_t *buf = ensure_scratch(ctx, cap);
            if (!buf) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_ARENA_OOM, 0); return;
            }
            uint8_t rsp_op = COPROC_RSP_VOICE_STATUS;
            uint16_t out_len = 0;
            if (ctx->plat.voice_io_fn(u, hdr->opcode, payload, hdr->length,
                                      &rsp_op, buf, cap, &out_len) != 0) {
                send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_LENGTH, hdr->length); return;
            }
            if (out_len > cap) out_len = cap;
            if (!(hdr->flags & COPROC_FLAG_NO_ACK) && rsp_op != 0u) send_fn(u, rsp_op, seq, buf, out_len);
            break;
        }

        case COPROC_CMD_APU_CONFIG:     cmd_apu_config(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_APU_WRITE:      cmd_apu_write(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_APU_RENDER:     cmd_apu_render(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_APU_SAMPLE_MAP: cmd_apu_sample_map(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_APU_SPATIAL:    cmd_apu_spatial(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_APU_MMIO_BIND:  cmd_apu_mmio_bind(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_VOICE_APU_TICK: cmd_voice_apu_tick(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_PHYS_BATCH:     cmd_phys_batch(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_PROC_GEN:       cmd_proc_gen(ctx, hdr, payload, send_fn); break;
        case COPROC_CMD_LIGHTMAP:       cmd_lightmap(ctx, hdr, payload, send_fn); break;

        default:
            send_err_hdr(send_fn, u, hdr, COPROC_ERR_BAD_OPCODE, 0);
            break;
    }
}

void coproc_handle_packet(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                          const uint8_t *payload, coproc_send_fn_t send_fn) {
#ifdef COPROC_MODEL_CYCLES
    if (s_vm_disp_cap == NULL && s_chain_bundle == NULL) {
        ctx->model_esp_cycles = COPROC_CYC_PKT_OVERHEAD +
            ((hdr->flags & COPROC_FLAG_NO_CRC) ? 0u : (uint32_t)(hdr->length + COPROC_HDR_SIZE) * COPROC_CYC_CRC8_PER_BYTE);
    }
#endif
    uint32_t t0 = (ctx->plat.us_fn && hdr->opcode != COPROC_CMD_PERF)
                ? ctx->plat.us_fn(ctx->plat.user) : 0u;
    coproc_handle_packet_inner(ctx, hdr, payload, send_fn);
    if (ctx->plat.us_fn && hdr->opcode != COPROC_CMD_PERF) {
        uint32_t dt = ctx->plat.us_fn(ctx->plat.user) - t0;
        ctx->perf_last_cmd_us = dt;
        if (dt > ctx->perf_max_cmd_us) ctx->perf_max_cmd_us = dt;
        if (hdr->opcode == COPROC_CMD_FB_DRAW) ctx->perf_last_draw_us = dt;
        else if (hdr->opcode == COPROC_CMD_CPU_STEP) ctx->perf_last_cpu_us = dt;
        else if (hdr->opcode == COPROC_CMD_APU_RENDER || hdr->opcode == COPROC_CMD_VOICE_APU_TICK) ctx->perf_last_apu_us = dt;
    }
}

/* =========================================================================
 * Generic APU / Synth Engine (0x78..0x7D / 0xF0, VM SYS 0x03)
 * ========================================================================= */
#ifdef UN_COPROC_XTENSA_ASM
static inline int8_t apu_adpcm4_fast16_step(uint8_t state, uint8_t code, uint8_t *next_state) {
    return un_asm_apu_adpcm_fast16_step(state, code, next_state, 0u);
}
#else
static const uint8_t COPROC_ALIGN4 k_adpcm4_fast16_steps[16] = {
    1, 2, 3, 4, 6, 9, 13, 18, 25, 35, 49, 68, 88, 106, 120, 127
};
static const int8_t COPROC_ALIGN4 k_adpcm4_fast16_adj[8] = { -1, -1, -1, 0, 1, 2, 3, 4 };

static int8_t apu_adpcm4_fast16_step(uint8_t state, uint8_t code, uint8_t *next_state) {
    uint8_t step = coproc_ro_u8(k_adpcm4_fast16_steps, state & 15u);
    uint8_t mag = code & 7u;
    int32_t delta = ((2 * (int32_t)mag + 1) * (int32_t)step + 4) / 8;
    if (delta < 1) delta = 1;
    else if (delta > 127) delta = 127;
    if (code & 8u) delta = -delta;
    int32_t ns = (int32_t)(state & 15u) + coproc_ro_i8(k_adpcm4_fast16_adj, mag);
    if (ns < 0) ns = 0;
    else if (ns > 15) ns = 15;
    *next_state = (uint8_t)ns;
    return (int8_t)delta;
}
#endif

typedef struct {
    uint8_t  active;
    uint8_t  src_mode;
    uint8_t  duty_shape;
    uint8_t  sample_id;
    uint8_t  interp;
    uint8_t  vol;
    int8_t   pan;           /* -100..+100 */
    uint8_t  gate;          /* 1 = key held */

    uint8_t  env_mode;
    uint8_t  env_stage;     /* 0=off, 1=A, 2=D, 3=S, 4=R */
    uint8_t  env_a, env_d, env_s, env_r;
    uint8_t  gain_rate;
    uint8_t  vib_depth;     /* own LFO depths (0 = the shared ones) */
    uint16_t env_level;     /* 0..255 << 8 = 0..65280 */
    uint16_t len_cnt;

    uint8_t  sweep_flags;
    uint8_t  sweep_period;
    uint8_t  sweep_shift;
    uint8_t  sweep_cnt;

    uint8_t  mod_src;
    uint8_t  mod_op;
    uint8_t  mod_depth;
    uint8_t  noise_shared;  /* 1 => clocked by shared LFSR */
    uint8_t  mod_src2;      /* 2nd summed mod source (0xFF = none) */
    uint8_t  mute_out;      /* 1 => FM mod only (skip L/R/echo output) */
    uint8_t  lfo_flags;     /* COPROC_APU_LFO_* */
    uint8_t  trem_depth;

    uint32_t phase;         /* osc: full-turn u32; sample: Q16.16 frac */
    uint32_t phase_inc;
    int32_t  vib_add;       /* own vibrato now, added to phase_inc */
    uint32_t lfsr;
    uint32_t lfsr_tap;      /* full 32-bit feedback tap mask (bits 0..31) */
    uint8_t  lfsr_width;    /* 2..32 (0 => 15) */
    uint8_t  sub_pos;       /* bit/nibble/BRR sample index */
    uint8_t  lfsr_steps;    /* per phase wrap (0 => 1) */
    uint8_t  latch;         /* COPROC_APU_MOD_LATCH_XOR */

    uint32_t sample_pos;
    uint32_t byte_pos;
    int16_t  s1, s2;        /* BRR4 history */
    uint8_t  accum;         /* ADPCM unsigned accumulator (init 0x80) */
    uint8_t  slope;         /* Precedent Scaling slope */
    uint8_t  up_cnt, dn_cnt, neut_cnt;
    uint8_t  adpcm_state;   /* ADPCM4_FAST16 state (0..15) */
    uint8_t  brr_hdr;
    uint8_t  order;         /* plan: which voice comes at this place */
    int16_t  hist[4];       /* hist[3]=newest, hist[2], hist[1], hist[0]=oldest */
    int16_t  last_out;
    uint8_t  rec;           /* plan: where its samples are kept, APU_NONE: nowhere */
    uint8_t  raw;           /* the same for its level before the envelope */
} coproc_apu_voice_t;
#ifdef UN_COPROC_XTENSA_ASM
_Static_assert(offsetof(coproc_apu_voice_t, s2) == offsetof(coproc_apu_voice_t, s1) + 2,
               "un_asm_apu_brr4_step expects s1,s2 adjacent");
_Static_assert(offsetof(coproc_apu_voice_t, slope)    == offsetof(coproc_apu_voice_t, accum) + 1 &&
               offsetof(coproc_apu_voice_t, up_cnt)   == offsetof(coproc_apu_voice_t, accum) + 2 &&
               offsetof(coproc_apu_voice_t, dn_cnt)   == offsetof(coproc_apu_voice_t, accum) + 3 &&
               offsetof(coproc_apu_voice_t, neut_cnt) == offsetof(coproc_apu_voice_t, accum) + 4,
               "un_asm_apu_prec_step expects accum..neut_cnt contiguous");
_Static_assert(offsetof(coproc_apu_voice_t, active) == 0 && offsetof(coproc_apu_voice_t, gate) == 7 &&
               offsetof(coproc_apu_voice_t, duty_shape) == 2 && offsetof(coproc_apu_voice_t, phase) == 32 &&
               offsetof(coproc_apu_voice_t, lfsr) == 44 && offsetof(coproc_apu_voice_t, lfsr_tap) == 48 &&
               offsetof(coproc_apu_voice_t, lfsr_width) == 52 &&
               offsetof(coproc_apu_voice_t, env_mode) == 8 && offsetof(coproc_apu_voice_t, env_stage) == 9 &&
               offsetof(coproc_apu_voice_t, env_a) == 10 && offsetof(coproc_apu_voice_t, env_d) == 11 &&
               offsetof(coproc_apu_voice_t, env_s) == 12 && offsetof(coproc_apu_voice_t, env_r) == 13 &&
               offsetof(coproc_apu_voice_t, gain_rate) == 14 && offsetof(coproc_apu_voice_t, env_level) == 16 &&
               offsetof(coproc_apu_voice_t, len_cnt) == 18 && offsetof(coproc_apu_voice_t, sweep_flags) == 20 &&
               offsetof(coproc_apu_voice_t, sweep_period) == 21 && offsetof(coproc_apu_voice_t, sweep_shift) == 22 &&
               offsetof(coproc_apu_voice_t, sweep_cnt) == 23 && offsetof(coproc_apu_voice_t, phase_inc) == 36,
               "un_asm_apu_env_tick expects packed coproc_apu_voice_t offsets");
#endif

/* What the renderer keeps (see "renderer"). The heap is as tight as the stack: what one
 * block needs is on the stack (0.7 KiB), what outlives it is here (0.3 KiB). */
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
#define APU_BLK  16u
#define APU_SERIAL(a) ((a)->w.serial)
#define APU_RECS 8u
#else /* smaller, not faster: one sample at a time, and what only blocks need falls away */
#define APU_BLK  1u
#define APU_SERIAL(a) 1
#define APU_RECS 2u
#endif
#define APU_REC(a, i) ((a)->w.recs[i])
#define APU_NONE 0xFFu
#define APU_TRIG 0x40u /* in rec: readers also need to know when this voice wraps */

typedef struct {
    int32_t bus[5][APU_BLK]; /* 0,1: left and right to the filter; 2,3: past it; 4: echo */
} apu_mix_t;

typedef struct {
    int16_t recs[APU_RECS][APU_BLK + 1u]; /* modulating voices, from the sample before the block on */
    uint8_t serial;                     /* voices depend on each other in a ring: one sample at a time */
} apu_work_t;

typedef struct { int32_t lp, hp_x, hp_y, svf_lp, svf_bp; } coproc_apu_filt_t;

struct coproc_apu_state_s {
    uint8_t  num_voices;
    uint8_t  flags;
    uint8_t  out_fmt;
    uint8_t  master_vol;
    uint8_t  lut_slot;
    uint8_t  filt_mode;
    uint8_t  lp_alpha;
    uint8_t  hp_alpha;
    uint8_t  svf_f;
    uint8_t  svf_mix;
    uint16_t svf_c[4];
    uint8_t  svf_q;
    uint8_t  noise_shift;
    uint8_t  enc_state;     /* MONO_ADPCM4_FAST16 encoder state */
    uint8_t  enc_accum;     /* MONO_ADPCM4_FAST16 encoder accum */
    int8_t   brr_s1;        /* MONO_BRR4_8 encoder prev sample s[n-1] */
    int8_t   brr_s2;        /* MONO_BRR4_8 encoder prev sample s[n-2] */
    uint8_t  mmio_rule_count;
    uint8_t  cache_valid;
    int8_t   brr4_s1;       /* MONO_BRR4 (BRR4-f01) persistent predictor state */

    uint32_t filt_mask;     /* bit i = 1 => voice i routed through filter */
    uint32_t echo_mask;     /* bit i = 1 => voice i feeds echo */

    uint32_t out_rate;
    uint32_t synth_rate;
    uint16_t tick_hz;
    uint16_t noise_cnt;
    uint32_t tick_acc;
    uint32_t resample_acc;
    uint32_t shared_lfsr;
    int16_t  shared_noise_out;
    uint8_t  shared_lfsr_width; /* 2..32 (default 15) */
    uint8_t  shared_lfsr_mode;  /* COPROC_APU_LFSR_* (default 0 = XOR 1-bit) */
    uint32_t shared_lfsr_tap;   /* 32-bit tap mask (default 0x0003) */

    /* Filter state (L/R) */
    coproc_apu_filt_t filt[2];

    /* Lazily allocated sub-tables (0 B until used) */
    coproc_apu_sample_entry_t *samples;
    uint32_t                  *vcache_base; /* [num_voices] 0xFFFFFFFF = empty */
    uint8_t                   *flash_cache; /* [num_voices * COPROC_APU_CACHE_BYTES] */
    coproc_apu_mmio_rule_t    *mmio_rules;

    /* Shared tick_hz LFO (vibrato + tremolo) */
    uint8_t                    lfo_shape;
    uint8_t                    lfo_rate;
    uint8_t                    lfo_vib_depth;
    uint8_t                    lfo_trem_depth;

    /* Voice+APU premix IMA-ADPCM decoder state (COPROC_VA_FLAG_PREMIX_IMA4) */
    int16_t                    premix_pred;
    uint8_t                    premix_idx;
    uint8_t                    premix_pad;
    uint16_t                   lfo_phase;
    int16_t                    lfo_val;     /* -128..+127 */
    uint16_t                   lfo_b_phase; /* LFO B, for voices with depths of their own */
    int16_t                    lfo_b_val;
    uint8_t                    lfo_b_shape;
    uint8_t                    lfo_b_rate;
    uint16_t                   evq_rd, evq_wr, evq_cap;

    /* Lazily allocated ops waiting for their sample (COPROC_APU_W_AT, 0 B default):
     * { uint16_t at, len; uint8_t ops[len] } from evq_rd to evq_wr */
    uint8_t                   *evq;

    /* Lazily allocated mono 8-bit damped echo / delay line (0 B default) */
    int8_t                    *echo_buf;
    uint16_t                   echo_len;
    uint16_t                   echo_pos;
    int32_t                    echo_lp;
    int32_t                    echo_last;
    uint8_t                    echo_flags;
    uint8_t                    echo_wet;
    uint8_t                    echo_feedback;
    uint8_t                    echo_damp;
    uint8_t                    echo_div;
    uint16_t                   echo_pad;

    /* Lazily allocated cycle-stamped pin/DAC stream integrator (0 B default) */
    struct coproc_apu_pin_s    *pin;

    /* Lazily allocated UMX1 radio/audio stream jitter ring (0 B default) */
    struct coproc_apu_stream_s *stream;

    /* Lazily allocated UZMOD ("UZM1") ProTracker sequencer (0 B default) */
    struct coproc_apu_mod_s    *mod;

    /* Stateful MMIO sound-chip decoder latches (SN76489 / AY-3-8910 / LO_HI) */
    uint8_t                    mmio_psg_latch;
    uint8_t                    mmio_psg_pad;
    uint16_t                   mmio_psg_tone[4];
    uint8_t                    mmio_psg_reg[16];
    uint8_t                    mmio_lohi_lo[COPROC_APU_MAX_MMIO_RULES];

    coproc_apu_voice_t        *voices; /* dynamically sized [num_voices] */

    apu_work_t                 w;
};
#ifdef UN_COPROC_XTENSA_ASM
_Static_assert(offsetof(coproc_apu_state_t, flags) == 1 &&
               offsetof(coproc_apu_state_t, master_vol) == 3 &&
               offsetof(coproc_apu_state_t, filt_mode) == 5 &&
               offsetof(coproc_apu_state_t, lp_alpha) == 6 &&
               offsetof(coproc_apu_state_t, hp_alpha) == 7 &&
               offsetof(coproc_apu_state_t, svf_f) == 8 &&
               offsetof(coproc_apu_state_t, svf_mix) == 9 &&
               offsetof(coproc_apu_state_t, svf_c) == 10 &&
               offsetof(coproc_apu_state_t, svf_q) == 18,
               "un_asm_apu_finish expects fixed coproc_apu_state_t header layout");
_Static_assert(offsetof(coproc_apu_filt_t, lp) == 0 &&
               offsetof(coproc_apu_filt_t, hp_x) == 4 &&
               offsetof(coproc_apu_filt_t, hp_y) == 8 &&
               offsetof(coproc_apu_filt_t, svf_lp) == 12 &&
               offsetof(coproc_apu_filt_t, svf_bp) == 16,
               "un_asm_apu_finish expects packed coproc_apu_filt_t");
_Static_assert(offsetof(coproc_apu_state_t, echo_len) - offsetof(coproc_apu_state_t, echo_buf) == 4 &&
               offsetof(coproc_apu_state_t, echo_pos) - offsetof(coproc_apu_state_t, echo_buf) == 6 &&
               offsetof(coproc_apu_state_t, echo_lp) - offsetof(coproc_apu_state_t, echo_buf) == 8 &&
               offsetof(coproc_apu_state_t, echo_last) - offsetof(coproc_apu_state_t, echo_buf) == 12 &&
               offsetof(coproc_apu_state_t, echo_flags) - offsetof(coproc_apu_state_t, echo_buf) == 16 &&
               offsetof(coproc_apu_state_t, echo_wet) - offsetof(coproc_apu_state_t, echo_buf) == 17 &&
               offsetof(coproc_apu_state_t, echo_feedback) - offsetof(coproc_apu_state_t, echo_buf) == 18 &&
               offsetof(coproc_apu_state_t, echo_damp) - offsetof(coproc_apu_state_t, echo_buf) == 19 &&
               offsetof(coproc_apu_state_t, echo_div) - offsetof(coproc_apu_state_t, echo_buf) == 20,
               "un_asm_apu_echo expects contiguous echo block");
#endif

#define COPROC_APU_PIN_RING_CAP 512u /* power of 2 (~32 ms @ 15734 Hz) */
typedef struct coproc_apu_pin_s {
    uint8_t  flags;        /* COPROC_APU_PIN_* */
    uint8_t  vol;          /* 0..255 */
    int8_t   pan;          /* -100..+100 */
    int8_t   cur_level;    /* -127..+127 */

    uint32_t cpu_hz;       /* guest clock Hz */
    uint32_t last_cycle;   /* last integrated guest cycle */
    uint32_t samp_phase;   /* [0, cpu_hz) fractional output bucket progress */
    int64_t  samp_acc;     /* integral of level * phase in current bucket */

    uint8_t  pat_bits;     /* 8-bit shift pattern */
    uint8_t  pat_len;      /* 0 = disabled, 1..8 = bits */
    uint8_t  pat_idx;      /* current bit index */
    uint8_t  pat_flags;    /* COPROC_APU_PIN_PAT_* */
    int8_t   pat_hi;       /* level when bit == 1 */
    int8_t   pat_lo;       /* level when bit == 0 */
    uint16_t pat_period;   /* guest cycles per bit shift */
    uint16_t pat_rem;      /* remaining cycles until next shift */
    uint16_t pat_left;     /* remaining shifts in one-shot mode */

    int16_t  last_sample;  /* current/held rendered sample */
    uint16_t rd;           /* ring read index */
    uint16_t wr;           /* ring write index */
    uint16_t count;        /* buffered sample count */
    int16_t  ring[COPROC_APU_PIN_RING_CAP];
} coproc_apu_pin_t;

static void apu_pin_ring_push(coproc_apu_pin_t *pin, int16_t s) {
    if (pin->count >= COPROC_APU_PIN_RING_CAP) {
        pin->rd = (uint16_t)((pin->rd + 1u) & (COPROC_APU_PIN_RING_CAP - 1u));
        pin->count--;
    }
    pin->ring[pin->wr] = s;
    pin->wr = (uint16_t)((pin->wr + 1u) & (COPROC_APU_PIN_RING_CAP - 1u));
    pin->count++;
}

static void apu_pin_push_const(coproc_apu_pin_t *pin, uint32_t out_rate,
                               int8_t level, uint32_t dt) {
    if (!dt || !pin->cpu_hz || !out_rate) return;
    uint64_t add_phase = (uint64_t)dt * (uint64_t)out_rate;
    uint64_t cpu_hz = (uint64_t)pin->cpu_hz;
    if ((uint64_t)pin->samp_phase + add_phase < cpu_hz) {
        pin->samp_phase = (uint32_t)((uint64_t)pin->samp_phase + add_phase);
        pin->samp_acc += (int64_t)level * (int64_t)add_phase;
        return;
    }
    uint64_t rem = cpu_hz - (uint64_t)pin->samp_phase;
    pin->samp_acc += (int64_t)level * (int64_t)rem;
    int32_t s;
    if (pin->cpu_hz < (1u << 23)) { /* |samp_acc| <= 128 * cpu_hz: the same quotient without 64-bit divisions */
        uint32_t m = (uint32_t)(pin->samp_acc < 0 ? -pin->samp_acc : pin->samp_acc), q = m / pin->cpu_hz;
        q = q * 256u + (m - q * pin->cpu_hz) * 256u / pin->cpu_hz;
        s = pin->samp_acc < 0 ? -(int32_t)q : (int32_t)q;
    } else {
        s = (int32_t)((pin->samp_acc * 256) / (int64_t)cpu_hz);
    }
    if (s < -32767) s = -32767; else if (s > 32767) s = 32767;
    apu_pin_ring_push(pin, (int16_t)s);
    add_phase -= rem;

    uint32_t full, tail;
    if (add_phase < cpu_hz) {
        full = 0u; tail = (uint32_t)add_phase;
    } else {
        uint64_t f = add_phase / cpu_hz;
        tail = (uint32_t)(add_phase - f * cpu_hz);
        full = f > COPROC_APU_PIN_RING_CAP ? COPROC_APU_PIN_RING_CAP : (uint32_t)f;
    }
    int16_t flat = (int16_t)((int32_t)level * 256);
    while (full--) apu_pin_ring_push(pin, flat);
    pin->samp_phase = tail;
    pin->samp_acc = (int64_t)level * (int64_t)tail;
}

static int8_t apu_pin_pat_level(const coproc_apu_pin_t *pin, uint8_t idx) {
    uint8_t sh = (pin->pat_flags & COPROC_APU_PIN_PAT_MSB_FIRST)
                 ? (uint8_t)(pin->pat_len - 1u - idx) : idx;
    return ((pin->pat_bits >> sh) & 1u) ? pin->pat_hi : pin->pat_lo;
}

static void apu_pin_advance(coproc_apu_pin_t *pin, uint32_t out_rate, uint32_t target_cycle) {
    if (!pin || !(pin->flags & COPROC_APU_PIN_ENABLE) || !pin->cpu_hz || !out_rate) return;
    int32_t sdiff = (int32_t)(target_cycle - pin->last_cycle);
    if (sdiff <= 0) return;
    uint32_t dt = (uint32_t)sdiff;
    uint32_t max_dt = pin->cpu_hz / 2u;
    if (max_dt < 1024u) max_dt = 1024u;
    if (dt > max_dt) dt = max_dt;
    pin->last_cycle = target_cycle;

    if (pin->pat_len == 0u || pin->pat_period == 0u) {
        apu_pin_push_const(pin, out_rate, pin->cur_level, dt);
        return;
    }

    uint8_t mask = (pin->pat_len >= 8u) ? 0xFFu : (uint8_t)((1u << pin->pat_len) - 1u);
    uint8_t masked = (uint8_t)(pin->pat_bits & mask);
    if ((pin->pat_flags & COPROC_APU_PIN_PAT_ROTATE) && (masked == 0u || masked == mask)) {
        pin->cur_level = masked ? pin->pat_hi : pin->pat_lo;
        apu_pin_push_const(pin, out_rate, pin->cur_level, dt);
        return;
    }

    while (dt > 0u) {
        if (!(pin->pat_flags & COPROC_APU_PIN_PAT_ROTATE) && pin->pat_left == 0u) {
            apu_pin_push_const(pin, out_rate, pin->cur_level, dt);
            pin->pat_period = 0u;
            break;
        }
        if (pin->pat_rem == 0u) pin->pat_rem = pin->pat_period;
        uint32_t step = (dt < (uint32_t)pin->pat_rem) ? dt : (uint32_t)pin->pat_rem;
        apu_pin_push_const(pin, out_rate, pin->cur_level, step);
        dt -= step;
        pin->pat_rem = (uint16_t)(pin->pat_rem - step);
        if (pin->pat_rem == 0u) {
            pin->pat_rem = pin->pat_period;
            if (!(pin->pat_flags & COPROC_APU_PIN_PAT_ROTATE)) {
                if (pin->pat_left > 0u) pin->pat_left--;
                if (pin->pat_left == 0u) continue;
            }
            pin->pat_idx++;
            if (pin->pat_idx >= pin->pat_len) pin->pat_idx = 0u;
            pin->cur_level = apu_pin_pat_level(pin, pin->pat_idx);
        }
    }
}

typedef struct coproc_apu_stream_s {
    uint8_t  stream_id;
    uint8_t  flags;
    uint8_t  vol;
    uint8_t  started;
    uint8_t  half_phase;
    uint8_t  prev_u8;
    uint8_t  cur_u8;
    uint8_t  fb_tick;
    uint16_t prebuf;
    uint16_t rd;
    uint16_t wr;
    uint16_t fill;
    int16_t  last_sample;
    uint8_t  ring[COPROC_APU_STREAM_RING_CAP];
} coproc_apu_stream_t;

int coproc_apu_umx_ingest(coproc_ctx_t *ctx, uint8_t stream_id,
                          const uint8_t *p, uint16_t len) {
    if (!ctx || !ctx->apu || !ctx->apu->stream || !p || len < 5u) return 0;
    coproc_apu_stream_t *s = ctx->apu->stream;
    if (!(s->flags & COPROC_APU_STREAM_ENABLE) || s->stream_id == 0u || s->stream_id != stream_id)
        return 0;
    if (p[0] != (uint8_t)'A') return 0;
    uint8_t count = p[1], bits = p[2], accum = p[3], slope = p[4];
    if (bits < 1u || bits > 7u || count == 0u || slope < 2u || slope > 127u) return 1;
    uint16_t enc = (uint16_t)(((uint16_t)count * bits + 7u) >> 3);
    if (len != (uint16_t)(5u + enc)) return 1;

    uint8_t levels = (uint8_t)(1u << bits);
    uint8_t half = (uint8_t)(levels >> 1);
    uint8_t mask = (uint8_t)(levels - 1u);
    uint8_t last_sign = 0u, sign_run = 0u, quiet = 0u;
    uint16_t packed = 0u;
    uint8_t avail = 0u;
    uint16_t in_idx = 5u;
    for (uint8_t i = 0u; i < count; i++) {
        if (avail < bits) {
            packed |= (uint16_t)p[in_idx++] << avail;
            avail = (uint8_t)(avail + 8u);
        }
        uint8_t code = (uint8_t)(packed & mask);
        packed >>= bits;
        avail = (uint8_t)(avail - bits);
        uint8_t pos_sign = (uint8_t)((code & half) != 0u);
        uint8_t mag = pos_sign ? (uint8_t)(2u * code + 1u - levels)
                               : (uint8_t)(levels - 1u - 2u * code);
        uint8_t delta = (uint8_t)(((uint16_t)mag * slope + half) >> bits);
        if (!delta) delta = 1u;
        int16_t v = pos_sign ? (int16_t)accum + delta : (int16_t)accum - delta;
        if (v < 0) v = 0; else if (v > 255) v = 255;
        accum = (uint8_t)v;
        if (s->fill < COPROC_APU_STREAM_RING_CAP) {
            s->ring[s->wr] = accum;
            s->wr = (uint16_t)((s->wr + 1u) & (COPROC_APU_STREAM_RING_CAP - 1u));
            s->fill++;
        }
        if (sign_run && pos_sign == last_sign) sign_run++;
        else { last_sign = pos_sign; sign_run = 1u; }
        if (++quiet >= 4u) { quiet = 0u; sign_run = 0u; if (slope > 2u) slope--; }
        if (sign_run >= 2u) { sign_run = 0u; quiet = 0u; if (slope < 127u) slope++; }
    }
    if (!s->started && s->fill >= s->prebuf) s->started = 1u;
    return 1;
}

static void apu_stream_step_sample(coproc_apu_stream_t *s) {
    uint8_t out_u8;
    if (!s->started) {
        if (s->prev_u8 > 128u) s->prev_u8--;
        else if (s->prev_u8 < 128u) s->prev_u8++;
        out_u8 = s->prev_u8;
    } else if (s->flags & COPROC_APU_STREAM_HALF_RATE) {
        if (s->half_phase == 0u) {
            if (s->fill == 0u) {
                s->started = 0u;
                out_u8 = s->prev_u8;
            } else {
                s->cur_u8 = s->ring[s->rd];
                s->rd = (uint16_t)((s->rd + 1u) & (COPROC_APU_STREAM_RING_CAP - 1u));
                s->fill--;
                out_u8 = (uint8_t)(((uint16_t)s->prev_u8 + (uint16_t)s->cur_u8) >> 1);
                s->half_phase = 1u;
            }
        } else {
            out_u8 = s->cur_u8;
            s->prev_u8 = s->cur_u8;
            s->half_phase = 0u;
        }
    } else {
        if (s->fill == 0u) {
            s->started = 0u;
            out_u8 = s->prev_u8;
        } else {
            out_u8 = s->ring[s->rd];
            s->rd = (uint16_t)((s->rd + 1u) & (COPROC_APU_STREAM_RING_CAP - 1u));
            s->fill--;
            s->prev_u8 = out_u8;
        }
    }
    s->last_sample = (int16_t)(((int32_t)out_u8 - 128) * 256);
}

static void coproc_apu_invalidate_cache(coproc_ctx_t *ctx) {
    if (ctx && ctx->apu && ctx->apu->vcache_base) {
        for (uint8_t k = 0; k < ctx->apu->num_voices; k++)
            ctx->apu->vcache_base[k] = 0xFFFFFFFFu;
    }
}

#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static void coproc_apu_reset_enc(coproc_ctx_t *ctx) {
    if (ctx && ctx->apu) {
        ctx->apu->enc_state = 0u;
        ctx->apu->enc_accum = 0x80u;
        ctx->apu->brr_s1 = 0;
        ctx->apu->brr_s2 = 0;
        ctx->apu->brr4_s1 = 0;
    }
}
#endif

static void coproc_apu_free(coproc_ctx_t *ctx) {
    if (!ctx) return;
    ctx->mmio.apu_write = NULL;
    ctx->mmio.apu_ctx = NULL;
    ctx->mmio.apu_mmio_flags = 0;
    ctx->mmio.apu_mmio_lo = 0;
    ctx->mmio.apu_mmio_hi = 0;
    if (!ctx->apu) return;
    cp_free(ctx, ctx->apu->samples);
    cp_free(ctx, ctx->apu->flash_cache);
    cp_free(ctx, ctx->apu->vcache_base);
    cp_free(ctx, ctx->apu->mmio_rules);
    cp_free(ctx, ctx->apu->echo_buf);
    cp_free(ctx, ctx->apu->pin);
    cp_free(ctx, ctx->apu->stream);
    cp_free(ctx, ctx->apu->mod);
    cp_free(ctx, ctx->apu->evq);
    cp_free(ctx, ctx->apu->voices);
    cp_free(ctx, ctx->apu);
    ctx->apu = NULL;
}

/* Sound features that came with feature level 1: the 1 MiB build has no room for them */
#define APU_NEW (COPROC_FEATURE_LEVEL >= 1u)

static int apu_read_byte(coproc_ctx_t *ctx, uint8_t vi, const coproc_apu_sample_entry_t *se,
                         uint32_t rel_off, uint8_t *out) {
    if (rel_off >= se->byte_len) return 0;
    if (se->flags & COPROC_APU_SAMP_FLASH) {
        if (!ctx->plat.flash_read_fn) return 0;
        coproc_apu_state_t *a = ctx->apu;
        if (vi >= a->num_voices) vi = 0;
        if (!a->flash_cache || !a->vcache_base) {
            uint8_t *fc = (uint8_t *)cp_alloc(ctx, (size_t)a->num_voices * COPROC_APU_CACHE_BYTES);
            uint32_t *fb = (uint32_t *)cp_alloc(ctx, (size_t)a->num_voices * sizeof(uint32_t));
            if (!fc || !fb) {
                cp_free(ctx, fc);
                cp_free(ctx, fb);
                return 0;
            }
            for (uint8_t k = 0; k < a->num_voices; k++) fb[k] = 0xFFFFFFFFu;
            a->flash_cache = fc;
            a->vcache_base = fb;
        }
        uint32_t abs_off = se->offset + rel_off;
        uint32_t base = abs_off & ~(uint32_t)(COPROC_APU_CACHE_BYTES - 1u);
        uint8_t *vc = a->flash_cache + (size_t)vi * COPROC_APU_CACHE_BYTES;
        if (a->vcache_base[vi] != base) {
            if (ctx->plat.flash_read_fn(ctx->plat.user, base, vc, COPROC_APU_CACHE_BYTES) != 0) {
                a->vcache_base[vi] = 0xFFFFFFFFu;
                return 0;
            }
            a->vcache_base[vi] = base;
        }
        *out = vc[abs_off & (COPROC_APU_CACHE_BYTES - 1u)];
        return 1;
    }
    uint16_t sz = 0;
    const uint8_t *slot = slot_ptr(ctx, se->slot, &sz);
    if (!slot) return 0;
    uint32_t abs_off = se->offset + rel_off;
    if (abs_off >= sz) return 0;
    *out = slot[abs_off];
    return 1;
}

static void apu_voice_push_hist(coproc_apu_voice_t *v, int16_t s) {
    v->hist[0] = v->hist[1];
    v->hist[1] = v->hist[2];
    v->hist[2] = v->hist[3];
    v->hist[3] = s;
}

static void apu_voice_reset_decoder(coproc_apu_voice_t *v) {
    v->sample_pos = 0;
    v->byte_pos = 0;
    v->sub_pos = 0;
    v->accum = 0x80u;
    v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
    v->adpcm_state = 0;
    v->s1 = v->s2 = 0;
    v->brr_hdr = 0;
    if (v->src_mode == COPROC_APU_SRC_ADPCM4_PREC) v->slope = 7u;
    else v->slope = 2u;
    v->hist[0] = v->hist[1] = v->hist[2] = v->hist[3] = 0;
}

static int16_t apu_clamp_s16(int32_t x) {
    if (x < -32768) return -32768;
    if (x > 32767) return 32767;
    return (int16_t)x;
}

#ifndef UN_COPROC_XTENSA_ASM
static uint8_t apu_prec_step_bit(coproc_apu_voice_t *v, uint8_t up, uint8_t delta) {
    if (up) {
        v->accum = (uint8_t)(v->accum + delta);
        v->up_cnt++;
        v->dn_cnt = 0;
    } else {
        v->accum = (uint8_t)(v->accum - delta);
        v->dn_cnt++;
        v->up_cnt = 0;
    }
    return v->accum;
}
#endif

static int apu_read_byte_loop(coproc_ctx_t *ctx, uint8_t vi,
                              const coproc_apu_sample_entry_t *se,
                              coproc_apu_voice_t *v, uint8_t *out,
                              uint8_t loop_mode) {
    if (apu_read_byte(ctx, vi, se, v->byte_pos, out)) return 1;
    if (se->flags & COPROC_APU_SAMP_LOOP) {
        if (loop_mode == 1u) {
            apu_voice_reset_decoder(v);
        } else {
            v->byte_pos = se->loop_start;
            if (loop_mode == 2u) v->sample_pos = se->loop_start;
        }
        if (apu_read_byte(ctx, vi, se, v->byte_pos, out)) return 1;
    }
    v->active = 0;
    return 0;
}

static int apu_decode_sample_step(coproc_ctx_t *ctx, uint8_t vi, coproc_apu_voice_t *v) {
    coproc_apu_state_t *a = ctx->apu;
    if (!a->samples || v->sample_id >= COPROC_APU_MAX_SAMPLES) {
        v->active = 0; return 0;
    }
    const coproc_apu_sample_entry_t *se = &a->samples[v->sample_id];
    if (se->byte_len == 0) { v->active = 0; return 0; }
    if (se->loop_end && v->sample_pos >= se->loop_end) {
        if (se->flags & COPROC_APU_SAMP_LOOP) {
            apu_voice_reset_decoder(v);
            if (se->loop_start && v->src_mode == COPROC_APU_SRC_PCM8) {
                v->sample_pos = se->loop_start;
                v->byte_pos = se->loop_start;
            }
        } else {
            v->active = 0; return 0;
        }
    }

    int16_t s = 0;
    uint8_t b = 0;
    switch (v->src_mode) {
        case COPROC_APU_SRC_PCM8: {
            if (!apu_read_byte_loop(ctx, vi, se, v, &b, 2u)) return 0;
            v->byte_pos++;
            v->sample_pos++;
            int32_t sv = (se->flags & COPROC_APU_SAMP_UNSIGNED) ? ((int32_t)b - 128) : (int32_t)(int8_t)b;
            s = (int16_t)(sv * 256);
            break;
        }
        case COPROC_APU_SRC_ADPCM1_PREC: {
            if (!apu_read_byte_loop(ctx, vi, se, v, &b, 1u)) return 0;
            uint8_t bit = (uint8_t)((b >> v->sub_pos) & 1u);
#ifdef UN_COPROC_XTENSA_ASM
            s = un_asm_apu_prec_step(&v->accum, bit, 0u);
#else
            (void)apu_prec_step_bit(v, bit, v->slope);
            if (++v->neut_cnt == 6u) {
                v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
                if (v->slope) v->slope--;
            }
            if (v->up_cnt == 3u || v->dn_cnt == 3u) {
                v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
                if (v->slope < 16u) v->slope = (uint8_t)(v->slope + 2u);
            }
            s = (int16_t)(((int32_t)v->accum - 128) * 256);
#endif
            if (++v->sub_pos >= 8u) { v->sub_pos = 0; v->byte_pos++; }
            v->sample_pos++;
            break;
        }
        case COPROC_APU_SRC_ADPCM2_PREC: {
            if (!apu_read_byte_loop(ctx, vi, se, v, &b, 1u)) return 0;
            uint8_t code = (uint8_t)((b >> (v->sub_pos * 2u)) & 3u);
#ifdef UN_COPROC_XTENSA_ASM
            s = un_asm_apu_prec_step(&v->accum, code, 1u);
#else
            (void)apu_prec_step_bit(v, (code & 2u) != 0, v->slope);
            (void)apu_prec_step_bit(v, (code & 1u) != 0, (uint8_t)(v->slope / 2u));
            if (++v->neut_cnt == 4u) {
                v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
                if (v->slope > 2u) v->slope--;
            }
            if (v->up_cnt == 2u || v->dn_cnt == 2u) {
                v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
                if (v->slope < 16u) v->slope++;
            }
            s = (int16_t)(((int32_t)v->accum - 128) * 256);
#endif
            if (++v->sub_pos >= 4u) { v->sub_pos = 0; v->byte_pos++; }
            v->sample_pos++;
            break;
        }
        case COPROC_APU_SRC_ADPCM4_PREC: {
            if (!apu_read_byte_loop(ctx, vi, se, v, &b, 1u)) return 0;
            uint8_t code = (uint8_t)((b >> (v->sub_pos * 4u)) & 15u);
#ifdef UN_COPROC_XTENSA_ASM
            s = un_asm_apu_prec_step(&v->accum, code, 2u);
#else
            (void)apu_prec_step_bit(v, (code & 8u) != 0, v->slope);
            (void)apu_prec_step_bit(v, (code & 4u) != 0, (uint8_t)(v->slope / 2u));
            (void)apu_prec_step_bit(v, (code & 2u) != 0, (uint8_t)(v->slope / 4u));
            (void)apu_prec_step_bit(v, (code & 1u) != 0, (uint8_t)(v->slope / 8u));
            if (++v->neut_cnt > 2u) {
                v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
                if (v->slope > 4u) v->slope--;
            }
            if (v->up_cnt > 3u || v->dn_cnt > 3u) {
                v->up_cnt = v->dn_cnt = v->neut_cnt = 0;
                if (v->slope < 24u) v->slope = (uint8_t)(v->slope + 2u);
            }
            s = (int16_t)(((int32_t)v->accum - 128) * 256);
#endif
            if (++v->sub_pos >= 2u) { v->sub_pos = 0; v->byte_pos++; }
            v->sample_pos++;
            break;
        }
        case COPROC_APU_SRC_ADPCM4_FAST16: {
            if (!apu_read_byte_loop(ctx, vi, se, v, &b, 1u)) return 0;
            uint8_t code = (uint8_t)((b >> (v->sub_pos * 4u)) & 15u);
            uint8_t ns = 0;
            int8_t d = apu_adpcm4_fast16_step(v->adpcm_state, code, &ns);
            v->adpcm_state = ns;
            v->accum = (uint8_t)(v->accum + d);
            if (++v->sub_pos >= 2u) { v->sub_pos = 0; v->byte_pos++; }
            v->sample_pos++;
            s = (int16_t)(((int32_t)v->accum - 128) * 256);
            break;
        }
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        case COPROC_APU_SRC_ADPCM4_TAB: { /* s1: scaled step, s2: accumulator, adpcm_state: row */
            uint16_t rsz = 0;
            const uint8_t *rp = slot_ptr(ctx, (uint8_t)se->reserved, &rsz);
            uint32_t ro = (uint32_t)(se->reserved >> 8) * 4u;
            const coproc_apu_adpcm_rules_t *ru = (const coproc_apu_adpcm_rules_t *)(const void *)(rp + ro);
            if (!rp || ro + sizeof(*ru) > rsz || ro + sizeof(*ru) + ru->rows * 16u > rsz) { v->active = 0; return 0; }
            if (!apu_read_byte_loop(ctx, vi, se, v, &b, 1u)) return 0;
            uint32_t c = (v->sub_pos ^ (ru->flags & 1u)) ? b >> 4 : b & 15u, m = c & 7u;
            int32_t d;
            if (ru->rows) {
                int32_t ix = v->adpcm_state;
                d = (int16_t)rd_u16((const uint8_t *)(ru + 1) + ((uint32_t)ix * 8u + m) * 2u);
                ix += (int8_t)ru->adj[m];
                v->adpcm_state = (uint8_t)(ix < 0 ? 0 : ix >= ru->rows ? ru->rows - 1 : ix);
            } else {
                int32_t st = v->s1 < 127 ? 127 : v->s1;
                d = ((int32_t)(2u * m + 1u) * st) >> 3;
                st = (st * ru->adj[m]) >> 6;
                v->s1 = (int16_t)(st < 127 ? 127 : st > 24576 ? 24576 : st);
            }
            d = (c & 8u) ? v->s2 - d : v->s2 + d;
            if (ru->flags & 2u) d = (int32_t)((uint32_t)d << 20) >> 20;
            else if (ru->flags & 4u) d = d > 2047 ? 2047 : d < -2048 ? -2048 : d;
            else d = apu_clamp_s16(d);
            v->s2 = (int16_t)d;
            if (++v->sub_pos >= 2u) { v->sub_pos = 0; v->byte_pos++; }
            v->sample_pos++;
            s = (int16_t)((ru->flags & 6u) ? d * 16 : d);
            break;
        }
#endif
        case COPROC_APU_SRC_BRR4: {
            if (v->sub_pos == 0 && !apu_read_byte_loop(ctx, vi, se, v, &v->brr_hdr, 0u)) return 0;
            uint32_t doff = v->byte_pos + 1u + (v->sub_pos >> 1);
            if (!apu_read_byte(ctx, vi, se, doff, &b)) { v->active = 0; return 0; }
#ifdef UN_COPROC_XTENSA_ASM
            s = un_asm_apu_brr4_step(&v->s1, v->brr_hdr, b, v->sub_pos & 1u);
#else
            int32_t nib = (v->sub_pos & 1u) ? (int32_t)(b & 0x0Fu) : (int32_t)(b >> 4);
            if (nib >= 8) nib -= 16;
            uint8_t shift = (uint8_t)(v->brr_hdr >> 4);
            uint8_t filt = (uint8_t)((v->brr_hdr >> 2) & 3u);
            int32_t samp = (shift <= 12u) ? ((nib * (1 << shift)) >> 1) : ((nib < 0) ? -2048 : 0);
            int32_t s1 = v->s1, s2 = v->s2;
            switch (filt) {
                case 1: samp += s1 + ((-s1) >> 4); break;
                case 2: samp += (s1 * 2) + ((-s1 * 3) >> 5) - s2 + (s2 >> 4); break;
                case 3: samp += (s1 * 2) + ((-s1 * 13) >> 6) - s2 + ((s2 * 3) >> 4); break;
                default: break;
            }
            int16_t out15 = (int16_t)((int16_t)((uint16_t)apu_clamp_s16(samp) << 1) >> 1);
            v->s2 = v->s1;
            v->s1 = out15;
            s = (int16_t)((uint16_t)out15 << 1);
#endif
            v->sample_pos++;
            if (++v->sub_pos >= 16u) {
                v->sub_pos = 0;
                uint8_t hdr = v->brr_hdr;
                v->byte_pos += 9u;
                if (hdr & 1u) {
                    if ((hdr & 2u) || (se->flags & COPROC_APU_SAMP_LOOP)) {
                        v->byte_pos = se->loop_start;
                    } else {
                        v->active = 0;
                    }
                }
            }
            break;
        }
        default:
            v->active = 0;
            return 0;
    }
    apu_voice_push_hist(v, s);
    return 1;
}

/* Authentic 512-entry SNES S-DSP Gaussian interpolation table (11-bit scale). */
static const int16_t COPROC_ALIGN4 k_snes_gauss[512] = {
       0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
       1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   2,   2,   2,   2,   2,
       2,   2,   3,   3,   3,   3,   3,   4,   4,   4,   4,   4,   5,   5,   5,   5,
       6,   6,   6,   6,   7,   7,   7,   8,   8,   8,   9,   9,   9,  10,  10,  10,
      11,  11,  11,  12,  12,  13,  13,  14,  14,  15,  15,  15,  16,  16,  17,  17,
      18,  19,  19,  20,  20,  21,  21,  22,  23,  23,  24,  24,  25,  26,  27,  27,
      28,  29,  29,  30,  31,  32,  32,  33,  34,  35,  36,  36,  37,  38,  39,  40,
      41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  52,  53,  54,  55,  56,
      58,  59,  60,  61,  62,  64,  65,  66,  67,  69,  70,  71,  73,  74,  76,  77,
      78,  80,  81,  83,  84,  86,  87,  89,  90,  92,  94,  95,  97,  99, 100, 102,
     104, 106, 107, 109, 111, 113, 115, 117, 118, 120, 122, 124, 126, 128, 130, 132,
     134, 137, 139, 141, 143, 145, 147, 150, 152, 154, 156, 159, 161, 163, 166, 168,
     171, 173, 175, 178, 180, 183, 186, 188, 191, 193, 196, 199, 201, 204, 207, 210,
     212, 215, 218, 221, 224, 227, 230, 233, 236, 239, 242, 245, 248, 251, 254, 257,
     260, 263, 267, 270, 273, 276, 280, 283, 286, 290, 293, 297, 300, 304, 307, 311,
     314, 318, 321, 325, 328, 332, 336, 339, 343, 347, 351, 354, 358, 362, 366, 370,
     374, 378, 381, 385, 389, 393, 397, 401, 405, 410, 414, 418, 422, 426, 430, 434,
     439, 443, 447, 451, 456, 460, 464, 469, 473, 477, 482, 486, 491, 495, 499, 504,
     508, 513, 517, 522, 527, 531, 536, 540, 545, 550, 554, 559, 563, 568, 573, 577,
     582, 587, 592, 596, 601, 606, 611, 615, 620, 625, 630, 635, 640, 644, 649, 654,
     659, 664, 669, 674, 678, 683, 688, 693, 698, 703, 708, 713, 718, 723, 728, 732,
     737, 742, 747, 752, 757, 762, 767, 772, 777, 782, 787, 792, 797, 802, 806, 811,
     816, 821, 826, 831, 836, 841, 846, 851, 855, 860, 865, 870, 875, 880, 884, 889,
     894, 899, 904, 908, 913, 918, 923, 927, 932, 937, 941, 946, 951, 955, 960, 965,
     969, 974, 978, 983, 988, 992, 997,1001,1005,1010,1014,1019,1023,1027,1032,1036,
    1040,1045,1049,1053,1057,1061,1066,1070,1074,1078,1082,1086,1090,1094,1098,1102,
    1106,1109,1113,1117,1121,1125,1128,1132,1136,1139,1143,1146,1150,1153,1157,1160,
    1164,1167,1170,1174,1177,1180,1183,1186,1190,1193,1196,1199,1202,1205,1207,1210,
    1213,1216,1219,1221,1224,1227,1229,1232,1234,1237,1239,1241,1244,1246,1248,1251,
    1253,1255,1257,1259,1261,1263,1265,1267,1269,1270,1272,1274,1275,1277,1279,1280,
    1282,1283,1284,1286,1287,1288,1290,1291,1292,1293,1294,1295,1296,1297,1297,1298,
    1299,1300,1300,1301,1302,1302,1303,1303,1303,1304,1304,1304,1304,1304,1305,1305
};

#ifdef UN_COPROC_XTENSA_ASM
static inline int16_t apu_interp_sample(const coproc_apu_voice_t *v) {
    return un_asm_apu_interp_sample(v->hist, v->phase, v->interp, k_snes_gauss);
}
#else
static int16_t apu_interp_sample(const coproc_apu_voice_t *v) {
    if (v->interp == COPROC_APU_INTERP_NEAREST) return v->hist[3];
    uint32_t frac = (v->phase >> 8) & 0xFFu; /* 0..255 */
    if (v->interp == COPROC_APU_INTERP_LINEAR) {
        return (int16_t)(v->hist[2] + (((int32_t)(v->hist[3] - v->hist[2]) * (int32_t)frac) >> 8));
    }
    /* GAUSS4: authentic SNES S-DSP 4-point symmetric Gaussian interpolation */
    int32_t out;
    out  = ((int32_t)coproc_ro_i16(k_snes_gauss, 255u - frac) * (int32_t)v->hist[0]) >> 11;
    out += ((int32_t)coproc_ro_i16(k_snes_gauss, 511u - frac) * (int32_t)v->hist[1]) >> 11;
    out += ((int32_t)coproc_ro_i16(k_snes_gauss, 256u + frac) * (int32_t)v->hist[2]) >> 11;
    out += ((int32_t)coproc_ro_i16(k_snes_gauss,        frac) * (int32_t)v->hist[3]) >> 11;
    return apu_clamp_s16(out);
}
#endif

#ifdef UN_COPROC_XTENSA_ASM
#define apu_lfsr_step un_asm_apu_lfsr_step
#else
static uint32_t apu_lfsr_step(uint32_t st, uint8_t width, uint32_t tap_mask, uint8_t mode) {
    if (width < 2u || width > 32u) width = 15u;
    uint32_t mask = (width == 32u) ? 0xFFFFFFFFu : ((1u << width) - 1u);
    uint8_t xnor = (uint8_t)(mode & COPROC_APU_LFSR_XNOR);
    st &= mask;
    if (!xnor) {
        if (st == 0u) st = 1u;
    } else {
        if (st == mask) st = 0u;
    }
    if (tap_mask == 0u) tap_mask = 0x0003u; /* bit0 ^ bit1 */
    uint32_t m = st & tap_mask & mask;
    m ^= m >> 16;
    m ^= m >> 8;
    m ^= m >> 4;
    uint32_t fb = (uint32_t)((0x6996u >> (m & 0x0Fu)) & 1u) ^ (uint32_t)xnor;
    return ((st >> 1) | (fb << (width - 1u))) & mask;
}
#endif

#ifdef UN_COPROC_XTENSA_ASM
#define apu_lfsr_sid8   un_asm_apu_lfsr_sid8
#define apu_lfsr_sample un_asm_apu_lfsr_sample
#else
/* Real MOS 6581/8580 SID 8-bit spread-tap DAC extraction (mirrored right-shift bits 22,20,17,13,11,8,4,2) */
static uint8_t apu_lfsr_sid8(uint32_t st) {
    return (uint8_t)(((st >> 15) & 0x80u) |
                     ((st >> 14) & 0x40u) |
                     ((st >> 12) & 0x20u) |
                     ((st >>  9) & 0x10u) |
                     ((st >>  8) & 0x08u) |
                     ((st >>  6) & 0x04u) |
                     ((st >>  3) & 0x02u) |
                     ((st >>  2) & 0x01u));
}

static int16_t apu_lfsr_sample(uint32_t st, uint8_t width, uint8_t mode) {
    if (width < 2u || width > 32u) width = 15u;
    switch (mode & COPROC_APU_LFSR_OUT_MASK) {
        case COPROC_APU_LFSR_OUT_SIGNED: {
            /* SNES S-DSP style: full width-bit two's-complement register scaled to int16_t */
            uint32_t s = (width < 16u) ? (st << (16u - width)) : (st >> (width - 16u));
            return (int16_t)(uint16_t)s;
        }
        case COPROC_APU_LFSR_OUT_SID8: {
            uint8_t b = (width >= 23u) ? apu_lfsr_sid8(st) : (uint8_t)(st & 0xFFu);
            return (int16_t)(((int32_t)b - 128) * 256);
        }
        case COPROC_APU_LFSR_OUT_LSB8:
            return (int16_t)(((int32_t)(st & 0xFFu) - 128) * 256);
        default: /* COPROC_APU_LFSR_OUT_1BIT */
            return (st & 1u) ? 24576 : -24576;
    }
}
#endif

#ifdef UN_COPROC_XTENSA_ASM
#define apu_lfo_step un_asm_apu_lfo_step
#else
static int16_t apu_lfo_step(uint16_t *phase, uint8_t shape, uint8_t rate) {
    if (!rate) return 0;
    *phase = (uint16_t)(*phase + ((uint16_t)rate << 6));
    uint8_t p8 = (uint8_t)(*phase >> 8);
    if (shape == 1u) /* tri */
        return (int16_t)((p8 < 128u) ? ((int32_t)p8 * 2 - 128) : (383 - (int32_t)p8 * 2));
    if (shape == 2u) return (p8 < 128u) ? 127 : -128; /* square */
    if (shape == 3u) return (int16_t)((int32_t)p8 - 128); /* ramp */
    return (int16_t)(sin_q14(*phase) >> 7); /* sine */
}
#endif

static void apu_tick_voices(coproc_apu_state_t *a) {
    a->lfo_val = apu_lfo_step(&a->lfo_phase, a->lfo_shape, a->lfo_rate);
    if (APU_NEW) a->lfo_b_val = apu_lfo_step(&a->lfo_b_phase, a->lfo_b_shape, a->lfo_b_rate);
    for (uint8_t i = 0; i < a->num_voices; i++) {
        coproc_apu_voice_t *v = &a->voices[i];
        if (!v->active) continue;
        if (APU_NEW && v->vib_depth) {
            int32_t lv = (v->lfo_flags & COPROC_APU_LFO_VIB_B) ? a->lfo_b_val : a->lfo_val;
#ifdef UN_COPROC_XTENSA_ASM
            v->vib_add = (int32_t)un_asm_apu_pinc_mod(v->phase_inc, lv * (int32_t)v->vib_depth,
                                                      (v->lfo_flags & COPROC_APU_LFO_VIB_X4) ? 16u : 18u);
#else
            v->vib_add = (int32_t)(((int64_t)v->phase_inc * (lv * (int32_t)v->vib_depth)) >> ((v->lfo_flags & COPROC_APU_LFO_VIB_X4) ? 16 : 18));
#endif
        }
#ifdef UN_COPROC_XTENSA_ASM
        un_asm_apu_env_tick(v);
#else
        if (v->len_cnt) {
            if (--v->len_cnt == 0u) { v->active = 0; continue; }
        }
        if ((v->sweep_flags & COPROC_APU_SWEEP_ENABLE) && v->sweep_shift) {
            if (v->sweep_cnt == 0u) {
                uint32_t d = v->phase_inc >> v->sweep_shift;
                if (v->sweep_flags & COPROC_APU_SWEEP_NEGATE) {
                    v->phase_inc = (v->phase_inc > d) ? (v->phase_inc - d) : 0u;
                } else {
                    v->phase_inc = (d > 0xFFFFFFFFu - v->phase_inc) ? 0xFFFFFFFFu : (v->phase_inc + d);
                }
                v->sweep_cnt = v->sweep_period;
            } else {
                v->sweep_cnt--;
            }
        }
        int32_t lvl = (int32_t)v->env_level;
        int32_t rate = (int32_t)(v->gain_rate ? v->gain_rate : 1u) << 8;
        switch (v->env_mode) {
            case COPROC_APU_ENV_LIN_DEC:
                lvl -= rate;
                if (lvl < 0) lvl = 0;
                break;
            case COPROC_APU_ENV_LIN_INC:
                lvl += rate;
                if (lvl > 65280) lvl = 65280;
                break;
            case COPROC_APU_ENV_BENT_INC:
                lvl += (lvl < 49152) ? rate : (rate >> 2);
                if (lvl > 65280) lvl = 65280;
                break;
            case COPROC_APU_ENV_EXP_DEC:
                lvl -= ((lvl >> 8) * (int32_t)(v->gain_rate ? v->gain_rate : 1u) + 1);
                if (lvl < 0) lvl = 0;
                break;
            case COPROC_APU_ENV_ADSR:
            case COPROC_APU_ENV_ADSR_EXP:
                if (!v->gate && v->env_stage > 0u && v->env_stage < 4u) v->env_stage = 4u;
                if (v->env_stage == 1u) {
                    lvl += (int32_t)(v->env_a ? v->env_a : 255u) << 8;
                    if (lvl >= 65280) { lvl = 65280; v->env_stage = 2u; }
                } else if (v->env_stage == 2u) {
                    int32_t sus = (int32_t)v->env_s << 8;
                    if (v->env_mode == COPROC_APU_ENV_ADSR_EXP)
                        lvl -= ((lvl >> 8) * (int32_t)(v->env_d ? v->env_d : 255u) / 16) + 1;
                    else
                        lvl -= (int32_t)(v->env_d ? v->env_d : 255u) << 8;
                    if (lvl <= sus) { lvl = sus; v->env_stage = 3u; }
                } else if (v->env_stage == 3u) {
                    lvl = (int32_t)v->env_s << 8;
                    if (!v->gate) v->env_stage = 4u;
                } else if (v->env_stage == 4u) {
                    if (v->env_mode == COPROC_APU_ENV_ADSR_EXP)
                        lvl -= ((lvl >> 8) * (int32_t)(v->env_r ? v->env_r : 255u) / 16) + 1;
                    else
                        lvl -= (int32_t)(v->env_r ? v->env_r : 255u) << 8;
                    if (lvl <= 0) { lvl = 0; v->env_stage = 0u; v->active = 0; }
                }
                break;
            default:
                lvl = 65280;
                break;
        }
        v->env_level = (uint16_t)lvl;
#endif
    }
}

/* PolyBLEP: what to add around a rising edge of height 2 x 32768 at phase 0. */
#ifdef UN_COPROC_XTENSA_ASM
#define apu_blep un_asm_apu_blep
#else
static int32_t apu_blep(uint32_t ph, uint32_t inc) {
    uint32_t d = (inc >> 15) + 1u;
    if (ph < inc) { /* just past it */
        int32_t x = 32768 - (int32_t)(ph / d);
        return -((x * (x >> 1)) >> 14);
    }
    ph = 0u - ph;
    if (ph <= inc) { /* just before it */
        int32_t x = 32768 - (int32_t)(ph / d);
        return (x * (x >> 1)) >> 14;
    }
    return 0;
}
#endif

#ifdef UN_COPROC_XTENSA_ASM
static inline int8_t apu_adpcm2_fast16_step(uint8_t state, uint8_t code, uint8_t *next_state) {
    return un_asm_apu_adpcm_fast16_step(state, code, next_state, 1u);
}
#else
static int8_t apu_adpcm2_fast16_step(uint8_t state, uint8_t code, uint8_t *next_state) {
    uint8_t step = coproc_ro_u8(k_adpcm4_fast16_steps, state & 15u);
    int32_t delta = (code & 1u) ? (((int32_t)step * 3 + 1) >> 1) : (((int32_t)step + 1) >> 1);
    if (delta < 1) delta = 1;
    else if (delta > 127) delta = 127;
    if (code & 2u) delta = -delta;
    int32_t ns = (int32_t)(state & 15u) + ((code & 1u) ? 2 : -1);
    if (ns < 0) ns = 0; else if (ns > 15) ns = 15;
    *next_state = (uint8_t)ns;
    return (int8_t)delta;
}
#endif

#ifdef UN_COPROC_XTENSA_ASM
static inline uint8_t apu_enc_adpcm2_fast16_sym(coproc_apu_state_t *a, uint8_t target) {
    return un_asm_apu_enc_fast16_sym(&a->enc_state, &a->enc_accum, target, 1u);
}
static inline uint8_t apu_enc_adpcm4_fast16_sym(coproc_apu_state_t *a, uint8_t target) {
    return un_asm_apu_enc_fast16_sym(&a->enc_state, &a->enc_accum, target, 0u);
}
#else
static uint8_t apu_enc_adpcm2_fast16_sym(coproc_apu_state_t *a, uint8_t target) {
    uint8_t best_c = 0, best_ns = 0, best_acc = 0;
    int32_t best_err = 9999;
    for (uint8_t c = 0; c < 4u; c++) {
        uint8_t ns = 0;
        int8_t d = apu_adpcm2_fast16_step(a->enc_state, c, &ns);
        int32_t cv = (int32_t)a->enc_accum + d;
        if (cv < 0) cv = 0; else if (cv > 255) cv = 255;
        uint8_t cand = (uint8_t)cv;
        int32_t err = cv - (int32_t)target;
        if (err < 0) err = -err;
        if (err < best_err) {
            best_err = err;
            best_c = c;
            best_ns = ns;
            best_acc = cand;
        }
    }
    a->enc_state = best_ns;
    a->enc_accum = best_acc;
    return best_c;
}

static uint8_t apu_enc_adpcm4_fast16_sym(coproc_apu_state_t *a, uint8_t target) {
    uint8_t best_c = 0, best_ns = 0, best_acc = a->enc_accum;
    int32_t best_err = 9999;
    for (uint8_t c = 0; c < 16u; c++) {
        uint8_t ns = 0;
        int8_t d = apu_adpcm4_fast16_step(a->enc_state, c, &ns);
        int32_t cv = (int32_t)a->enc_accum + (int32_t)d;
        if (cv < 0 || cv > 255) continue; /* never wrap 8-bit unsigned accumulator! */
        uint8_t cand = (uint8_t)cv;
        int32_t err = cv - (int32_t)target;
        if (err < 0) err = -err;
        if (err < best_err) {
            best_err = err;
            best_c = c;
            best_ns = ns;
            best_acc = cand;
        }
    }
    a->enc_state = best_ns;
    a->enc_accum = best_acc;
    return best_c;
}
#endif

/* Native 8-bit Q6 SNES SPC700 BRR4 streaming output encoder (COPROC_APU_OUT_MONO_BRR4_8 = 7):
 *   Encodes 16 signed 16-bit mixed mono samples into 1 exact 9-byte block:
 *     Byte 0: hdr = step4 | filt  (step4 in {0x04,0x08,0x10,0x20,0x40} => step=1..16; filt in 0..3)
 *     Bytes 1..8: 16 signed 4-bit residuals (high nibble = even sample, low nibble = odd sample)
 *   Decoder step (bit-exact in C and ATmega644 8x8 muls ASM):
 *     pred = (a1*s1 + a2*s2) >> 6;  a1={0,60,122,115}, a2={0,0,-60,-52}
 *     out_s8 = clamp_s8((a1*s1 + a2*s2 + (nib * step) * 64) >> 6);  dac_u8 = (uint8_t)(out_s8 ^ 0x80) */
static void apu_enc_brr4_8_block(coproc_apu_state_t *a, const int16_t blk[16], uint8_t out9[9]) {
#ifdef UN_COPROC_XTENSA_ASM
    un_asm_apu_enc_brr4_8_block(&a->brr_s1, &a->brr_s2, blk, out9);
#else
    static const int8_t k_a1[4] = { 0, 60, 122, 115 };
    static const int8_t k_a2[4] = { 0,  0, -60, -52 };
    int32_t best_err = 0x7FFFFFFF;
    uint8_t best_hdr = 0x04u;
    uint8_t best_nibs[16];
    int8_t bs1 = a->brr_s1, bs2 = a->brr_s2;
    memset(best_nibs, 0, sizeof(best_nibs));

    for (uint8_t f = 0u; f < 4u; f++) {
        int32_t a1 = k_a1[f], a2 = k_a2[f];
        /* Open-loop peak residual in 8-bit units selects the 2 best shifts (0.00 dB loss vs brute force!) */
        int32_t mx = 0;
        int32_t p1 = a->brr_s1, p2 = a->brr_s2;
        for (uint8_t k = 0u; k < 16u; k++) {
            int32_t pr = (a1 * p1 + a2 * p2) >> 6;
            int32_t t8 = ((int32_t)blk[k] + 128) >> 8;
            if (t8 > 127) t8 = 127; else if (t8 < -128) t8 = -128;
            int32_t r = t8 - pr;
            if (r < 0) r = -r;
            if (r > mx) mx = r;
            p2 = p1; p1 = t8;
        }
        uint8_t sh_hi = 0u;
        while (sh_hi < 4u && (7 << sh_hi) < mx) sh_hi++;
        uint8_t sh_lo = (sh_hi > 0u) ? (uint8_t)(sh_hi - 1u) : 0u;

        for (uint8_t sh = sh_lo; sh <= sh_hi; sh++) {
            int32_t ts1 = a->brr_s1, ts2 = a->brr_s2;
            int32_t err = 0;
            uint8_t nibs[16];
            int32_t half = 1 << (sh + 7u);
            uint8_t qsh = (uint8_t)(sh + 8u);
            for (uint8_t k = 0u; k < 16u; k++) {
                int32_t pr = (a1 * ts1 + a2 * ts2) >> 6;
                int32_t diff16 = (int32_t)blk[k] - pr * 256;
                int32_t q = (diff16 >= 0) ? ((diff16 + half) >> qsh)
                                          : -((-diff16 + half) >> qsh);
                if (q > 7) q = 7; else if (q < -8) q = -8;
                int32_t v = (a1 * ts1 + a2 * ts2 + q * (int32_t)(64u << sh)) >> 6;
                if (v > 127) v = 127; else if (v < -128) v = -128;
                int32_t e12 = ((int32_t)blk[k] - v * 256) >> 4;
                err += e12 * e12;
                if (err >= best_err) break;
                ts2 = ts1; ts1 = v;
                nibs[k] = (uint8_t)(q & 0x0Fu);
            }
            if (err < best_err) {
                best_err = err;
                best_hdr = (uint8_t)((1u << (sh + 2u)) | f);
                memcpy(best_nibs, nibs, 16u);
                bs1 = (int8_t)ts1;
                bs2 = (int8_t)ts2;
            }
        }
    }
    a->brr_s1 = bs1;
    a->brr_s2 = bs2;
    out9[0] = best_hdr;
    for (uint8_t k = 0u; k < 8u; k++) {
        out9[1u + k] = (uint8_t)((best_nibs[k * 2u] << 4) | best_nibs[k * 2u + 1u]);
    }
#endif
}

static void apu_apply_param(coproc_apu_voice_t *v, uint8_t reg, uint8_t val) {
    switch (reg) {
        case COPROC_APU_P_SRC_MODE:    v->src_mode = val; break;
        case COPROC_APU_P_DUTY_SHAPE:  v->duty_shape = val; break;
        case COPROC_APU_P_SAMPLE_ID:   v->sample_id = val; break;
        case COPROC_APU_P_INTERP:      v->interp = val; break;
        case COPROC_APU_P_VOL:         v->vol = val; break;
        case COPROC_APU_P_PAN:         v->pan = (int8_t)val; break;
        case COPROC_APU_P_LFSR_WIDTH:  v->lfsr_width = val; break;
        case COPROC_APU_P_LFSR_TAP_LO: v->lfsr_tap = (v->lfsr_tap & 0xFFFFFF00u) | (uint32_t)val; break;
        case COPROC_APU_P_LFSR_TAP_HI: v->lfsr_tap = (v->lfsr_tap & 0xFFFF00FFu) | ((uint32_t)val << 8); break;
        case COPROC_APU_P_LFSR_TAP_B2: v->lfsr_tap = (v->lfsr_tap & 0xFF00FFFFu) | ((uint32_t)val << 16); break;
        case COPROC_APU_P_LFSR_TAP_B3: v->lfsr_tap = (v->lfsr_tap & 0x00FFFFFFu) | ((uint32_t)val << 24); break;
        case COPROC_APU_P_NOISE_CLK:   v->noise_shared = val ? 1u : 0u; break;
        case COPROC_APU_P_LEN_CNT:     v->len_cnt = val; break;
        case COPROC_APU_P_ENV_MODE:    v->env_mode = val; break;
        case COPROC_APU_P_GAIN_RATE:   v->gain_rate = val; break;
        case COPROC_APU_P_PITCH_LO:    v->phase_inc = (v->phase_inc & 0xFFFFFF00u) | val; break;
        case COPROC_APU_P_PITCH_B1:    v->phase_inc = (v->phase_inc & 0xFFFF00FFu) | ((uint32_t)val << 8); break;
        case COPROC_APU_P_PITCH_B2:    v->phase_inc = (v->phase_inc & 0xFF00FFFFu) | ((uint32_t)val << 16); break;
        case COPROC_APU_P_PITCH_HI:    v->phase_inc = (v->phase_inc & 0x00FFFFFFu) | ((uint32_t)val << 24); break;
        case COPROC_APU_P_MUTE_OUT:    v->mute_out = val ? 1u : 0u; break;
        case COPROC_APU_P_MOD_SRC2:    v->mod_src2 = val; break;
        case COPROC_APU_P_LFO_FLAGS:   v->lfo_flags = val; break;
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
        case COPROC_APU_P_LFSR_STEPS:  v->lfsr_steps = val > 64u ? 64u : val; break;
        case COPROC_APU_P_VIB_DEPTH:   v->vib_depth = val; if (!val) v->vib_add = 0; break;
        case COPROC_APU_P_TREM_DEPTH:  v->trem_depth = val; break;
#endif
        default: break;
    }
}

static void apu_gate_voice(coproc_apu_voice_t *v, uint8_t flags) {
    if (flags & COPROC_APU_GATE_RST_PHASE) {
        v->phase = 0;
        if (v->src_mode == COPROC_APU_SRC_LFSR && (v->duty_shape & COPROC_APU_LFSR_RST_SEED)) {
            v->lfsr = (v->duty_shape & COPROC_APU_LFSR_XNOR) ? 0u : 1u;
        }
        apu_voice_reset_decoder(v);
    }
    if (flags & COPROC_APU_GATE_RST_ENV) {
        v->env_stage = 1u;
        v->env_level = (v->env_mode == COPROC_APU_ENV_ADSR ||
                        v->env_mode == COPROC_APU_ENV_ADSR_EXP ||
                        v->env_mode == COPROC_APU_ENV_LIN_INC ||
                        v->env_mode == COPROC_APU_ENV_BENT_INC) ? 0u : 65280u;
    }
    if (flags & COPROC_APU_GATE_ON) {
        v->active = 1u;
        v->gate = 1u;
        if ((v->env_mode == COPROC_APU_ENV_ADSR || v->env_mode == COPROC_APU_ENV_ADSR_EXP) &&
            v->env_stage == 0u) v->env_stage = 1u;
    }
    if (flags & COPROC_APU_GATE_OFF) {
        v->gate = 0u;
        if (v->env_mode == COPROC_APU_ENV_ADSR || v->env_mode == COPROC_APU_ENV_ADSR_EXP)
            v->env_stage = 4u;
        else v->active = 0u;
    }
}

/* =========================================================================
 * UZMOD ("UZM1") 4-Channel ProTracker Sequencer (0 B DRAM when inactive)
 * ========================================================================= */
typedef struct {
    uint8_t  sample;
    uint8_t  vol;
    uint8_t  ft;
    uint8_t  eff;
    uint8_t  param;
    uint8_t  porta_speed;
    uint8_t  vib_param;
    uint8_t  vib_pos;
    uint8_t  sample_off_mem;
    uint8_t  pad0;
    uint16_t period;
    uint16_t eff_period;
    uint16_t porta_target;
} apu_mod_ch_t;

typedef struct coproc_apu_mod_s {
    uint8_t  in_flash;
    uint8_t  slot;
    uint8_t  base_voice;
    uint8_t  interp;
    uint8_t  music_vol;
    uint8_t  loop_song;
    uint8_t  playing;
    uint8_t  song_idx;

    uint8_t  order;
    uint8_t  row;
    uint8_t  tick;
    uint8_t  speed;
    uint8_t  bpm;
    uint8_t  jump_order; /* 0xFF = none */
    uint8_t  break_row;  /* 0xFF = none */
    uint8_t  pad1;

    uint32_t pack_off;
    int32_t  tick_rem;

    coproc_uzmod_hdr_t  hdr;
    coproc_uzmod_song_t song;
    uint8_t  inst_vol[31];
    uint8_t  inst_ft[31];
    uint8_t  inst_valid[31];
    uint8_t  pad2;
    apu_mod_ch_t ch[4];
} coproc_apu_mod_t;

static const uint16_t COPROC_ALIGN4 k_uzmod_pt_periods[36] = {
    856,808,762,720,678,640,604,570,538,508,480,453,
    428,404,381,360,339,320,302,285,269,254,240,226,
    214,202,190,180,170,160,151,143,135,127,120,113
};

/* Q15 period multipliers for signed 4-bit ProTracker finetune (0..7=+0..+7, 8..15=-8..-1) */
static const uint16_t COPROC_ALIGN4 k_uzmod_ft_q15[16] = {
    32768, 32532, 32298, 32066, 31835, 31606, 31379, 31153,
    34716, 34466, 34218, 33972, 33728, 33485, 33244, 33005
};

static const uint8_t COPROC_ALIGN4 k_uzmod_vib_sine[32] = {
      0, 24, 49, 74, 97,120,141,161,180,197,212,224,235,244,250,253,
    255,253,250,244,235,224,212,197,180,161,141,120, 97, 74, 49, 24
};

static int apu_mod_read(coproc_ctx_t *ctx, const coproc_apu_mod_t *m,
                        uint32_t rel_off, void *dst, uint16_t len) {
    if (m->in_flash) {
        if (!ctx->plat.flash_read_fn) return 0;
        return ctx->plat.flash_read_fn(ctx->plat.user, m->pack_off + rel_off,
                                       (uint8_t *)dst, len) == 0;
    }
    uint16_t sz = 0;
    const uint8_t *slot = slot_ptr(ctx, m->slot, &sz);
    if (!slot || m->pack_off + rel_off + len > sz) return 0;
    memcpy(dst, slot + m->pack_off + rel_off, len);
    return 1;
}

static uint16_t apu_mod_apply_ft(uint16_t period, uint8_t ft) {
    if (!period || !(ft & 15u)) return period;
    uint32_t p = ((uint32_t)period * coproc_ro_u16(k_uzmod_ft_q15, ft & 15u) + 16384u) >> 15;
    if (p < 28u) p = 28u;
    if (p > 1712u) p = 1712u;
    return (uint16_t)p;
}

static uint16_t apu_mod_arp_period(uint16_t base_per, uint8_t semi, uint8_t ft) {
    if (!base_per || !semi) return apu_mod_apply_ft(base_per, ft);
    uint8_t oct_up = 0u;
    uint16_t norm = base_per;
    while (norm < 113u && oct_up < 3u) { norm = (uint16_t)(norm << 1); oct_up++; }
    int best = 0, best_d = 9999;
    for (int i = 0; i < 36; i++) {
        int d = (int)coproc_ro_u16(k_uzmod_pt_periods, (uint32_t)i) - (int)norm;
        if (d < 0) d = -d;
        if (d < best_d) { best_d = d; best = i; }
    }
    int ni = best + (int)semi;
    while (ni >= 36 && oct_up < 3u) { ni -= 12; oct_up++; }
    if (ni >= 36) ni = 35;
    uint16_t p = (uint16_t)(coproc_ro_u16(k_uzmod_pt_periods, (uint32_t)ni) >> oct_up);
    return apu_mod_apply_ft(p, ft);
}

static uint32_t apu_mod_period_to_pinc(uint16_t eff_per, uint32_t synth_rate) {
    if (!eff_per || !synth_rate) return 0u;
    /* Amiga PAL clock 7,093,789.2 Hz: (7093789.2 / (2 * P)) * 65536 / synth_rate */
    uint64_t denom = (uint64_t)eff_per * (uint64_t)synth_rate;
    return (uint32_t)((232449284096ULL + (denom >> 1)) / denom);
}

static uint8_t apu_mod_vol_to_gain(const coproc_apu_mod_t *m, uint8_t pt_vol) {
    uint32_t base_max = ((m->hdr.codec == COPROC_APU_SRC_BRR4) &&
                         (m->hdr.flags & COPROC_UZMOD_FLAG_BRR_HALF_SCALE)) ? 160u : 80u;
    uint32_t g = ((uint32_t)pt_vol * base_max * (uint32_t)m->music_vol) / (64u * 255u);
    if (g > 255u) g = 255u;
    return (uint8_t)g;
}

static void apu_mod_silence_voices(coproc_apu_state_t *a, const coproc_apu_mod_t *m) {
    for (uint8_t c = 0; c < 4u; c++) {
        uint8_t vi = (uint8_t)(m->base_voice + c);
        if (vi < a->num_voices) {
            a->voices[vi].active = 0u;
            a->voices[vi].gate = 0u;
        }
    }
}

static int apu_mod_select_song(coproc_ctx_t *ctx, uint8_t song_idx, uint8_t autoplay) {
    coproc_apu_state_t *a = ctx->apu;
    coproc_apu_mod_t *m = a ? a->mod : NULL;
    if (!m || song_idx >= m->hdr.num_songs) return 0;

    uint32_t song_off = (uint32_t)sizeof(coproc_uzmod_hdr_t) +
                        (uint32_t)song_idx * sizeof(coproc_uzmod_song_t);
    if (!apu_mod_read(ctx, m, song_off, &m->song, (uint16_t)sizeof(m->song))) return 0;
    if (m->song.song_len == 0u || m->song.song_len > 128u || m->song.num_insts > 31u) return 0;

    if (!a->samples) {
        a->samples = (coproc_apu_sample_entry_t *)cp_alloc(
            ctx, COPROC_APU_MAX_SAMPLES * sizeof(coproc_apu_sample_entry_t));
        if (!a->samples) return 0;
        memset(a->samples, 0, COPROC_APU_MAX_SAMPLES * sizeof(coproc_apu_sample_entry_t));
    }

    uint32_t blobs_base = (uint32_t)sizeof(coproc_uzmod_hdr_t) +
                          (uint32_t)m->hdr.num_songs * sizeof(coproc_uzmod_song_t);
    memset(m->inst_vol, 0, sizeof(m->inst_vol));
    memset(m->inst_ft, 0, sizeof(m->inst_ft));
    memset(m->inst_valid, 0, sizeof(m->inst_valid));

    for (uint8_t i = 0; i < m->song.num_insts; i++) {
        coproc_uzmod_inst_t inst;
        if (!apu_mod_read(ctx, m, m->song.inst_table_off + (uint32_t)i * sizeof(inst),
                          &inst, (uint16_t)sizeof(inst))) return 0;
        if (inst.blob_id >= m->hdr.num_blobs) continue;
        coproc_uzmod_blob_t bl;
        if (!apu_mod_read(ctx, m, blobs_base + (uint32_t)inst.blob_id * sizeof(bl),
                          &bl, (uint16_t)sizeof(bl))) return 0;
        coproc_apu_sample_entry_t *se = &a->samples[i];
        memset(se, 0, sizeof(*se));
        se->sample_id = i;
        se->codec = m->hdr.codec;
        se->flags = (uint8_t)((m->in_flash ? COPROC_APU_SAMP_FLASH : 0u) |
                              ((inst.flags & COPROC_UZMOD_INST_LOOP) ? COPROC_APU_SAMP_LOOP : 0u));
        se->slot = m->slot;
        se->offset = m->pack_off + bl.data_off;
        se->byte_len = bl.byte_len;
        se->loop_start = inst.loop_start;
        se->loop_end = (m->hdr.codec == COPROC_APU_SRC_BRR4) ? 0u : inst.loop_end;
        m->inst_vol[i] = (inst.vol > 64u) ? 64u : inst.vol;
        m->inst_ft[i] = inst.finetune & 15u;
        m->inst_valid[i] = 1u;
    }
    if (a->vcache_base) {
        for (uint8_t k = 0; k < a->num_voices; k++) a->vcache_base[k] = 0xFFFFFFFFu;
    }

    m->song_idx = song_idx;
    m->order = 0u;
    m->row = 0u;
    m->tick = 0u;
    m->speed = 6u;
    m->bpm = 125u;
    m->jump_order = 0xFFu;
    m->break_row = 0xFFu;
    m->tick_rem = 0;
    memset(m->ch, 0, sizeof(m->ch));
    apu_mod_silence_voices(a, m);
    m->playing = autoplay ? 1u : 0u;
    return 1;
}

static void apu_mod_step_tick(coproc_ctx_t *ctx) {
    coproc_apu_state_t *a = ctx->apu;
    coproc_apu_mod_t *m = a ? a->mod : NULL;
    if (!m || !m->playing) return;

    if (m->tick == 0u) {
        uint8_t pat_id = (uint8_t)(m->song.pat_base + m->song.orders[m->order]);
        uint32_t row_off = m->hdr.pat_data_off + (uint32_t)pat_id * 1024u + (uint32_t)m->row * 16u;
        uint8_t cells[16];
        if (!apu_mod_read(ctx, m, row_off, cells, 16u)) {
            m->playing = 0u;
            apu_mod_silence_voices(a, m);
            return;
        }
        m->jump_order = 0xFFu;
        m->break_row = 0xFFu;

        for (uint8_t c = 0; c < 4u; c++) {
            const uint8_t *cell = cells + c * 4u;
            uint8_t snum = (uint8_t)((cell[0] & 0xF0u) | (cell[2] >> 4));
            uint16_t per = (uint16_t)(((uint16_t)(cell[0] & 0x0Fu) << 8) | cell[1]);
            uint8_t eff = cell[2] & 0x0Fu;
            uint8_t prm = cell[3];
            apu_mod_ch_t *ch = &m->ch[c];

            ch->eff = eff;
            ch->param = prm;
            uint8_t need_trig = 0u;
            uint32_t trig_off_blk = 0u;

            if (snum >= 1u && snum <= 31u && m->inst_valid[snum - 1u]) {
                ch->sample = snum;
                ch->vol = m->inst_vol[snum - 1u];
                ch->ft = m->inst_ft[snum - 1u];
            }
            if (per > 0u) {
                if (eff == 0x3u || eff == 0x5u) {
                    ch->porta_target = per;
                } else {
                    ch->period = per;
                    ch->eff_period = apu_mod_apply_ft(per, ch->ft);
                    ch->vib_pos = 0u;
                    if (ch->sample >= 1u) {
                        need_trig = 1u;
                        if (eff == 0x9u) {
                            if (prm) ch->sample_off_mem = prm;
                            trig_off_blk = ch->sample_off_mem;
                        }
                    }
                }
            }

            if (eff == 0x3u && prm) ch->porta_speed = prm;
            else if (eff == 0x4u) {
                if (prm & 0xF0u) ch->vib_param = (uint8_t)((ch->vib_param & 0x0Fu) | (prm & 0xF0u));
                if (prm & 0x0Fu) ch->vib_param = (uint8_t)((ch->vib_param & 0xF0u) | (prm & 0x0Fu));
            } else if (eff == 0xBu) {
                m->jump_order = prm;
            } else if (eff == 0xCu) {
                ch->vol = (prm > 64u) ? 64u : prm;
            } else if (eff == 0xDu) {
                uint8_t br = (uint8_t)((prm >> 4) * 10u + (prm & 0x0Fu));
                m->break_row = (br >= 64u) ? 0u : br;
            } else if (eff == 0xEu) {
                uint8_t sub = prm >> 4, val = prm & 0x0Fu;
                if (sub == 0x1u) {
                    int p = (int)ch->period - (int)val;
                    ch->period = (uint16_t)(p < 28 ? 28 : p);
                } else if (sub == 0x2u) {
                    int p = (int)ch->period + (int)val;
                    ch->period = (uint16_t)(p > 1712 ? 1712 : p);
                } else if (sub == 0xAu) {
                    int v = (int)ch->vol + (int)val;
                    ch->vol = (uint8_t)(v > 64 ? 64 : v);
                } else if (sub == 0xBu) {
                    int v = (int)ch->vol - (int)val;
                    ch->vol = (uint8_t)(v < 0 ? 0 : v);
                }
            } else if (eff == 0xFu && prm > 0u) {
                if (prm < 32u) m->speed = prm;
                else m->bpm = prm;
            }

            if (eff != 0x0u && eff != 0x4u && eff != 0x6u) {
                ch->eff_period = apu_mod_apply_ft(ch->period, ch->ft);
            }

            uint8_t vi = (uint8_t)(m->base_voice + c);
            if (vi >= a->num_voices) continue;
            coproc_apu_voice_t *v = &a->voices[vi];
            uint32_t pinc = apu_mod_period_to_pinc(ch->eff_period, a->synth_rate);
            uint8_t gain = apu_mod_vol_to_gain(m, ch->vol);

            if (need_trig && ch->sample >= 1u) {
                uint8_t sid = (uint8_t)(ch->sample - 1u);
                v->src_mode = m->hdr.codec;
                v->sample_id = sid;
                v->interp = m->interp;
                v->vol = gain;
                v->pan = 0;
                v->phase_inc = pinc;
                v->env_mode = COPROC_APU_ENV_CONST;
                v->len_cnt = 0u;
                apu_gate_voice(v, COPROC_APU_GATE_ON | COPROC_APU_GATE_RST_PHASE | COPROC_APU_GATE_RST_ENV);
                if (trig_off_blk > 0u && a->samples) {
                    const coproc_apu_sample_entry_t *se = &a->samples[sid];
                    uint32_t boff = (m->hdr.codec == COPROC_APU_SRC_BRR4)
                                  ? (trig_off_blk * 144u) /* 16 BRR blocks * 9 B = exact 256 samples */
                                  : (trig_off_blk * 256u);
                    if (boff < se->byte_len) {
                        v->byte_pos = boff;
                        v->sample_pos = trig_off_blk * 256u;
                    } else {
                        v->active = 0u;
                    }
                }
            } else {
                v->phase_inc = pinc;
                v->vol = gain;
            }
        }
    } else {
        for (uint8_t c = 0; c < 4u; c++) {
            apu_mod_ch_t *ch = &m->ch[c];
            uint8_t eff = ch->eff, prm = ch->param;
            uint16_t ep = apu_mod_apply_ft(ch->period, ch->ft);

            if (eff == 0x0u && prm) {
                uint8_t step = (uint8_t)(m->tick % 3u);
                uint8_t semi = (step == 1u) ? (prm >> 4) : (step == 2u ? (prm & 0x0Fu) : 0u);
                ep = apu_mod_arp_period(ch->period, semi, ch->ft);
            } else if (eff == 0x1u) {
                int p = (int)ch->period - (int)prm;
                if (p < 28) p = 28;
                ch->period = (uint16_t)p;
                ep = apu_mod_apply_ft(ch->period, ch->ft);
            } else if (eff == 0x2u) {
                int p = (int)ch->period + (int)prm;
                if (p > 1712) p = 1712;
                ch->period = (uint16_t)p;
                ep = apu_mod_apply_ft(ch->period, ch->ft);
            } else if (eff == 0x3u || eff == 0x5u) {
                if (ch->porta_target > 0u) {
                    if (ch->period < ch->porta_target) {
                        int p = (int)ch->period + (int)ch->porta_speed;
                        if (p > (int)ch->porta_target) p = ch->porta_target;
                        ch->period = (uint16_t)p;
                    } else if (ch->period > ch->porta_target) {
                        int p = (int)ch->period - (int)ch->porta_speed;
                        if (p < (int)ch->porta_target) p = ch->porta_target;
                        ch->period = (uint16_t)p;
                    }
                }
                ep = apu_mod_apply_ft(ch->period, ch->ft);
            }
            if (eff == 0x4u || eff == 0x6u) {
                uint8_t spd = ch->vib_param >> 4;
                uint8_t dep = ch->vib_param & 0x0Fu;
                int32_t delta = ((int32_t)coproc_ro_u8(k_uzmod_vib_sine, ch->vib_pos & 31u) * (int32_t)dep) / 128;
                if (ch->vib_pos & 32u) delta = -delta;
                ch->vib_pos = (uint8_t)((ch->vib_pos + spd) & 63u);
                int p = (int)ep + (int)delta;
                if (p < 28) p = 28;
                if (p > 1712) p = 1712;
                ep = (uint16_t)p;
            }
            if (eff == 0xAu || eff == 0x5u || eff == 0x6u) {
                int v = (int)ch->vol + (int)(prm >> 4) - (int)(prm & 0x0Fu);
                if (v < 0) v = 0; else if (v > 64) v = 64;
                ch->vol = (uint8_t)v;
            } else if (eff == 0xEu && (prm >> 4) == 0xCu && m->tick == (prm & 0x0Fu)) {
                ch->vol = 0u; /* ECx note cut */
            }
            ch->eff_period = ep;
            uint8_t vi = (uint8_t)(m->base_voice + c);
            if (vi < a->num_voices) {
                a->voices[vi].phase_inc = apu_mod_period_to_pinc(ep, a->synth_rate);
                a->voices[vi].vol = apu_mod_vol_to_gain(m, ch->vol);
            }
        }
    }

    if (++m->tick >= m->speed) {
        m->tick = 0u;
        if (m->jump_order != 0xFFu) {
            if (!m->loop_song && m->jump_order <= m->order) {
                m->playing = 0u;
                apu_mod_silence_voices(a, m);
            } else {
                m->order = (m->jump_order < m->song.song_len) ? m->jump_order : 0u;
                m->row = (m->break_row != 0xFFu) ? m->break_row : 0u;
            }
        } else if (m->break_row != 0xFFu) {
            m->row = m->break_row;
            if (++m->order >= m->song.song_len) {
                if (m->loop_song) m->order = 0u;
                else { m->playing = 0u; apu_mod_silence_voices(a, m); }
            }
        } else {
            if (++m->row >= 64u) {
                m->row = 0u;
                if (++m->order >= m->song.song_len) {
                    if (m->loop_song) m->order = 0u;
                    else { m->playing = 0u; apu_mod_silence_voices(a, m); }
                }
            }
        }
    }
}

/* Bytes of the op at p, or 0 if it is unknown or cut short */
static uint16_t apu_op_len(const uint8_t *p, uint16_t rem) {
    uint16_t n;
    switch (p[0]) {
        case COPROC_APU_W_TRIGGER:     n = sizeof(coproc_apu_op_trigger_t); break;
        case COPROC_APU_W_GATE:        n = sizeof(coproc_apu_op_gate_t); break;
        case COPROC_APU_W_PITCH:       n = sizeof(coproc_apu_op_pitch_t); break;
        case COPROC_APU_W_VOL_PAN:     n = sizeof(coproc_apu_op_vol_pan_t); break;
        case COPROC_APU_W_PARAM:       n = sizeof(coproc_apu_op_param_t); break;
        case COPROC_APU_W_ENV:         n = sizeof(coproc_apu_op_env_t); break;
        case COPROC_APU_W_SWEEP:       n = sizeof(coproc_apu_op_sweep_t); break;
        case COPROC_APU_W_FILTER:      n = sizeof(coproc_apu_op_filter_t); break;
        case COPROC_APU_W_SVF:         n = sizeof(coproc_apu_op_svf_t); break;
        case COPROC_APU_W_MASTER:      n = sizeof(coproc_apu_op_master_t); break;
        case COPROC_APU_W_MOD:         n = sizeof(coproc_apu_op_mod_t); break;
        case COPROC_APU_W_ECHO:        n = sizeof(coproc_apu_op_echo_t); break;
        case COPROC_APU_W_PIN_CFG:     n = sizeof(coproc_apu_op_pin_cfg_t); break;
        case COPROC_APU_W_PIN_EDGE:    n = sizeof(coproc_apu_op_pin_edge_t); break;
        case COPROC_APU_W_PIN_PATTERN: n = sizeof(coproc_apu_op_pin_pattern_t); break;
        case COPROC_APU_W_STREAM_CFG:  n = sizeof(coproc_apu_op_stream_cfg_t); break;
        case COPROC_APU_W_LFO:         n = sizeof(coproc_apu_op_lfo_t); break;
        case COPROC_APU_W_MOD_LOAD:    n = sizeof(coproc_apu_op_mod_load_t); break;
        case COPROC_APU_W_MOD_CTL:     n = sizeof(coproc_apu_op_mod_ctl_t); break;
        case COPROC_APU_W_PIN_BATCH: {
            coproc_apu_op_pin_batch_t pb;
            if (rem < sizeof(pb)) return 0u;
            memcpy(&pb, p, sizeof(pb));
            n = (uint16_t)(sizeof(pb) + (uint16_t)pb.count * sizeof(coproc_apu_pin_batch_entry_t));
            break;
        }
        case COPROC_APU_W_PIN_RUN:
            if (!APU_NEW || rem < sizeof(coproc_apu_op_pin_run_t)) return 0u;
            n = (uint16_t)(sizeof(coproc_apu_op_pin_run_t) + p[2] +
                           ((p[1] & COPROC_APU_PIN_RUN_WAITS) ? (p[2] + 1u) >> 1 : 0u));
            break;
        default: return 0u;
    }
    return n <= rem ? n : 0u;
}
/* Take the oldest waiting ops off the queue and carry them out. */
static void apu_evq_pop(coproc_ctx_t *ctx) {
    coproc_apu_state_t *a = ctx->apu;
    const uint8_t *e = a->evq + a->evq_rd;
    uint16_t n = rd_u16(e + 2);
    (void)coproc_exec_apu_write(ctx, e + 4, n);
    a->evq_rd = (uint16_t)(a->evq_rd + 4u + n);
    if (a->evq_rd >= a->evq_wr) a->evq_rd = a->evq_wr = 0u;
}
static uint8_t apu_evq_push(coproc_ctx_t *ctx, uint8_t flags, uint16_t at, const uint8_t *ops, uint16_t n) {
    coproc_apu_state_t *a = ctx->apu;
    if (!n) return 0u;
    if (!a->evq) {
        a->evq_cap = (flags >> 4) ? (uint16_t)((flags >> 4) * 256u) : COPROC_APU_EVQ_CAP;
        a->evq = (uint8_t *)cp_alloc(ctx, a->evq_cap);
        if (!a->evq) return COPROC_ERR_ARENA_OOM;
        a->evq_rd = a->evq_wr = 0u;
    }
    if (4u + (uint32_t)n > a->evq_cap) return COPROC_ERR_BAD_LENGTH;
    while ((uint32_t)(a->evq_wr - a->evq_rd) + 4u + n > a->evq_cap) apu_evq_pop(ctx);
    if ((uint32_t)a->evq_wr + 4u + n > a->evq_cap) {
        a->evq_wr = (uint16_t)(a->evq_wr - a->evq_rd);
        memmove(a->evq, a->evq + a->evq_rd, a->evq_wr);
        a->evq_rd = 0u;
    }
    uint8_t *e = a->evq + a->evq_wr;
    e[0] = (uint8_t)at; e[1] = (uint8_t)(at >> 8); e[2] = (uint8_t)n; e[3] = (uint8_t)(n >> 8);
    memcpy(e + 4, ops, n);
    a->evq_wr = (uint16_t)(a->evq_wr + 4u + n);
    return 0u;
}

#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("Os,no-tree-loop-im")))
#endif
static uint8_t coproc_exec_apu_write(coproc_ctx_t *ctx, const uint8_t *p, uint16_t len) {
    coproc_apu_state_t *a = ctx->apu;
    if (!a) return COPROC_ERR_ARENA_OOM;
    uint16_t pos = 0;
    while (pos < len) {
        uint8_t op = p[pos];
        if (op == COPROC_APU_W_TRIGGER && pos + sizeof(coproc_apu_op_trigger_t) <= len) {
            coproc_apu_op_trigger_t t; memcpy(&t, p + pos, sizeof(t));
            if (t.voice < a->num_voices) {
                coproc_apu_voice_t *v = &a->voices[t.voice];
                v->src_mode = t.src_mode;
                v->duty_shape = t.duty_shape;
                v->sample_id = t.sample_id;
                v->interp = t.interp;
                v->vol = t.vol;
                v->pan = t.pan;
                v->phase_inc = t.phase_inc;
                v->lfsr_width = t.lfsr_width ? t.lfsr_width : 15u;
                if (v->lfsr == 0u && !(v->src_mode == COPROC_APU_SRC_LFSR && (v->duty_shape & COPROC_APU_LFSR_XNOR))) {
                    v->lfsr = 1u;
                }
                if (v->lfsr_tap == 0u) v->lfsr_tap = 0x0003u;
                v->len_cnt = t.len_cnt;
                apu_gate_voice(v, t.gate_flags);
            }
            pos = (uint16_t)(pos + sizeof(t));
        } else if (op == COPROC_APU_W_GATE && pos + sizeof(coproc_apu_op_gate_t) <= len) {
            coproc_apu_op_gate_t g; memcpy(&g, p + pos, sizeof(g));
            if (g.voice < a->num_voices) apu_gate_voice(&a->voices[g.voice], g.gate_flags);
            pos = (uint16_t)(pos + sizeof(g));
        } else if (op == COPROC_APU_W_PITCH && pos + sizeof(coproc_apu_op_pitch_t) <= len) {
            coproc_apu_op_pitch_t pt; memcpy(&pt, p + pos, sizeof(pt));
            if (pt.voice < a->num_voices) a->voices[pt.voice].phase_inc = pt.phase_inc;
            pos = (uint16_t)(pos + sizeof(pt));
        } else if (op == COPROC_APU_W_VOL_PAN && pos + sizeof(coproc_apu_op_vol_pan_t) <= len) {
            coproc_apu_op_vol_pan_t vp; memcpy(&vp, p + pos, sizeof(vp));
            if (vp.voice < a->num_voices) {
                a->voices[vp.voice].vol = vp.vol;
                a->voices[vp.voice].pan = vp.pan;
            }
            pos = (uint16_t)(pos + sizeof(vp));
        } else if (op == COPROC_APU_W_PARAM && pos + sizeof(coproc_apu_op_param_t) <= len) {
            coproc_apu_op_param_t pr; memcpy(&pr, p + pos, sizeof(pr));
            if (pr.reg == COPROC_APU_P_FILT_MASK) {
                uint32_t sh = (uint32_t)(pr.voice & 3u) * 8u;
                a->filt_mask = (a->filt_mask & ~(0xFFu << sh)) | ((uint32_t)pr.val << sh);
            } else if (pr.reg == COPROC_APU_P_ECHO_MASK) {
                uint32_t sh = (uint32_t)(pr.voice & 3u) * 8u;
                a->echo_mask = (a->echo_mask & ~(0xFFu << sh)) | ((uint32_t)pr.val << sh);
            } else if (pr.voice == 0xFFu) {
                /* Global shared LFSR configuration (AY-3-8910 17-bit, SNES S-DSP 15-bit signed, etc.) */
                if (pr.reg == COPROC_APU_P_LFSR_WIDTH)       a->shared_lfsr_width = pr.val ? pr.val : 15u;
                else if (pr.reg == COPROC_APU_P_LFSR_TAP_LO) a->shared_lfsr_tap = (a->shared_lfsr_tap & 0xFFFFFF00u) | (uint32_t)pr.val;
                else if (pr.reg == COPROC_APU_P_LFSR_TAP_HI) a->shared_lfsr_tap = (a->shared_lfsr_tap & 0xFFFF00FFu) | ((uint32_t)pr.val << 8);
                else if (pr.reg == COPROC_APU_P_LFSR_TAP_B2) a->shared_lfsr_tap = (a->shared_lfsr_tap & 0xFF00FFFFu) | ((uint32_t)pr.val << 16);
                else if (pr.reg == COPROC_APU_P_LFSR_TAP_B3) a->shared_lfsr_tap = (a->shared_lfsr_tap & 0x00FFFFFFu) | ((uint32_t)pr.val << 24);
                else if (pr.reg == COPROC_APU_P_DUTY_SHAPE) {
                    a->shared_lfsr_mode = pr.val;
                    if (pr.val & COPROC_APU_LFSR_RST_SEED) a->shared_lfsr = (pr.val & COPROC_APU_LFSR_XNOR) ? 0u : 1u;
                } else if (pr.reg == COPROC_APU_P_NOISE_CLK) {
                    a->noise_shift = pr.val;
                }
            } else if (pr.voice < a->num_voices) {
                if (pr.reg == COPROC_APU_P_FILT_EN) {
                    if (pr.val) a->filt_mask |= pr.voice < 32u ? 1u << pr.voice : 0u;
                    else a->filt_mask &= ~(pr.voice < 32u ? 1u << pr.voice : 0u);
                } else if (pr.reg == COPROC_APU_P_ECHO_EN) {
                    if (pr.val) a->echo_mask |= pr.voice < 32u ? 1u << pr.voice : 0u;
                    else a->echo_mask &= ~(pr.voice < 32u ? 1u << pr.voice : 0u);
                } else {
                    apu_apply_param(&a->voices[pr.voice], pr.reg, pr.val);
                }
            }
            pos = (uint16_t)(pos + sizeof(pr));
        } else if (op == COPROC_APU_W_ENV && pos + sizeof(coproc_apu_op_env_t) <= len) {
            coproc_apu_op_env_t e; memcpy(&e, p + pos, sizeof(e));
            if (e.voice < a->num_voices) {
                coproc_apu_voice_t *v = &a->voices[e.voice];
                v->env_mode = e.env_mode;
                v->gain_rate = e.gain_rate;
                v->env_a = e.a; v->env_d = e.d; v->env_s = e.s; v->env_r = e.r;
                v->len_cnt = e.len_cnt;
            }
            pos = (uint16_t)(pos + sizeof(e));
        } else if (op == COPROC_APU_W_SWEEP && pos + sizeof(coproc_apu_op_sweep_t) <= len) {
            coproc_apu_op_sweep_t sw; memcpy(&sw, p + pos, sizeof(sw));
            if (sw.voice < a->num_voices) {
                coproc_apu_voice_t *v = &a->voices[sw.voice];
                v->sweep_flags = sw.flags;
                v->sweep_period = sw.period;
                v->sweep_shift = sw.shift;
                v->sweep_cnt = sw.period;
            }
            pos = (uint16_t)(pos + sizeof(sw));
        } else if (APU_NEW && op == COPROC_APU_W_SVF && pos + sizeof(coproc_apu_op_svf_t) <= len) {
            coproc_apu_op_svf_t sv; memcpy(&sv, p + pos, sizeof(sv));
            a->svf_mix = sv.mix; a->svf_c[0] = sv.a1; a->svf_c[1] = sv.a2; a->svf_c[2] = sv.a3; a->svf_c[3] = sv.k;
            a->filt_mode = COPROC_APU_FILT_SVF2;
            pos = (uint16_t)(pos + sizeof(sv));
        } else if (op == COPROC_APU_W_FILTER && pos + sizeof(coproc_apu_op_filter_t) <= len) {
            coproc_apu_op_filter_t fl; memcpy(&fl, p + pos, sizeof(fl));
            a->filt_mode = fl.filt_mode;
            a->lp_alpha = fl.lp_alpha;
            a->hp_alpha = fl.hp_alpha;
            a->svf_f = fl.svf_f;
            a->svf_q = fl.svf_q;
            pos = (uint16_t)(pos + sizeof(fl));
        } else if (op == COPROC_APU_W_MASTER && pos + sizeof(coproc_apu_op_master_t) <= len) {
            coproc_apu_op_master_t ms; memcpy(&ms, p + pos, sizeof(ms));
            a->master_vol = ms.master_vol;
            a->flags = (uint8_t)(ms.flags & (COPROC_APU_FLAG_STEREO | COPROC_APU_FLAG_SOFT_CLIP | COPROC_APU_FLAG_USE_LUT));
            a->noise_shift = ms.noise_shift;
            pos = (uint16_t)(pos + sizeof(ms));
        } else if (op == COPROC_APU_W_MOD && pos + sizeof(coproc_apu_op_mod_t) <= len) {
            coproc_apu_op_mod_t md; memcpy(&md, p + pos, sizeof(md));
            if (md.voice < a->num_voices) {
                coproc_apu_voice_t *v = &a->voices[md.voice];
                v->mod_src = md.mod_src;
                v->mod_op = md.mod_op;
                v->mod_depth = md.mod_depth;
            }
            pos = (uint16_t)(pos + sizeof(md));
        } else if (op == COPROC_APU_W_LFO && pos + sizeof(coproc_apu_op_lfo_t) <= len) {
            coproc_apu_op_lfo_t lf; memcpy(&lf, p + pos, sizeof(lf));
            if (lf.shape & COPROC_APU_LFO_SHAPE_B) {
                a->lfo_b_shape = (uint8_t)(lf.shape & 0x7Fu);
                a->lfo_b_rate = lf.rate;
            } else {
                a->lfo_shape = lf.shape;
                a->lfo_rate = lf.rate;
                a->lfo_vib_depth = lf.vib_depth;
                a->lfo_trem_depth = lf.trem_depth;
            }
            pos = (uint16_t)(pos + sizeof(lf));
        } else if (op == COPROC_APU_W_ECHO && pos + sizeof(coproc_apu_op_echo_t) <= len) {
            coproc_apu_op_echo_t ec; memcpy(&ec, p + pos, sizeof(ec));
            if (ec.delay_bytes == 0u || !(ec.flags & COPROC_APU_ECHO_ENABLE)) {
                cp_free(ctx, a->echo_buf);
                a->echo_buf = NULL;
                a->echo_len = a->echo_pos = 0;
                a->echo_lp = a->echo_last = 0;
                a->echo_flags = 0;
                a->echo_div = 0;
            } else {
                uint16_t dlen = ec.delay_bytes;
                if (dlen < 64u) dlen = 64u;
                if (dlen > COPROC_APU_ECHO_MAX_BYTES) dlen = COPROC_APU_ECHO_MAX_BYTES;
                if (dlen != a->echo_len || !a->echo_buf) {
                    int8_t *nb = (int8_t *)cp_alloc(ctx, dlen);
                    if (!nb) return COPROC_ERR_ARENA_OOM;
                    cp_free(ctx, a->echo_buf);
                    memset(nb, 0, dlen);
                    a->echo_buf = nb;
                    a->echo_len = dlen;
                    a->echo_pos = 0;
                    a->echo_lp = a->echo_last = 0;
                    a->echo_div = 0;
                }
                a->echo_flags = ec.flags;
                a->echo_wet = ec.wet;
                a->echo_feedback = ec.feedback;
                a->echo_damp = ec.damp;
                a->echo_mask = (a->echo_mask & ~0xFFu) | ec.echo_mask;
            }
            pos = (uint16_t)(pos + sizeof(ec));
        } else if (op == COPROC_APU_W_PIN_CFG && pos + sizeof(coproc_apu_op_pin_cfg_t) <= len) {
            coproc_apu_op_pin_cfg_t pc; memcpy(&pc, p + pos, sizeof(pc));
            if (!(pc.flags & COPROC_APU_PIN_ENABLE) || pc.cpu_hz == 0u) {
                cp_free(ctx, a->pin);
                a->pin = NULL;
            } else {
                if (!a->pin) {
                    a->pin = (coproc_apu_pin_t *)cp_alloc(ctx, sizeof(coproc_apu_pin_t));
                    if (!a->pin) return COPROC_ERR_ARENA_OOM;
                }
                memset(a->pin, 0, sizeof(*a->pin));
                a->pin->flags = pc.flags;
                a->pin->vol = pc.vol ? pc.vol : 255u;
                a->pin->pan = pc.pan;
                a->pin->cpu_hz = pc.cpu_hz;
                a->pin->last_cycle = pc.init_cycle;
            }
            pos = (uint16_t)(pos + sizeof(pc));
        } else if (op == COPROC_APU_W_PIN_EDGE && pos + sizeof(coproc_apu_op_pin_edge_t) <= len) {
            coproc_apu_op_pin_edge_t pe; memcpy(&pe, p + pos, sizeof(pe));
            if (a->pin && (a->pin->flags & COPROC_APU_PIN_ENABLE)) {
                apu_pin_advance(a->pin, a->out_rate, pe.cycle);
                if (pe.flags & COPROC_APU_PIN_EDGE_STOP_PAT) {
                    a->pin->pat_len = 0u;
                    a->pin->pat_period = 0u;
                    a->pin->pat_left = 0u;
                }
                if (!(pe.flags & COPROC_APU_PIN_EDGE_KEEP_LVL)) {
                    a->pin->cur_level = pe.level;
                }
            }
            pos = (uint16_t)(pos + sizeof(pe));
        } else if (op == COPROC_APU_W_PIN_BATCH && pos + sizeof(coproc_apu_op_pin_batch_t) <= len) {
            coproc_apu_op_pin_batch_t pb; memcpy(&pb, p + pos, sizeof(pb));
            uint16_t need = (uint16_t)(sizeof(pb) + (uint16_t)pb.count * sizeof(coproc_apu_pin_batch_entry_t));
            if (pos + need > len) return COPROC_ERR_BAD_LENGTH;
            if (a->pin && (a->pin->flags & COPROC_APU_PIN_ENABLE)) {
                if (pb.flags & COPROC_APU_PIN_BATCH_STOP_PAT) {
                    a->pin->pat_len = 0u;
                    a->pin->pat_period = 0u;
                    a->pin->pat_left = 0u;
                }
                const uint8_t *ep = p + pos + sizeof(pb);
                for (uint8_t i = 0u; i < pb.count; i++) {
                    coproc_apu_pin_batch_entry_t e;
                    memcpy(&e, ep + (size_t)i * sizeof(e), sizeof(e));
                    apu_pin_advance(a->pin, a->out_rate, a->pin->last_cycle + (uint32_t)e.dt_cycles);
                    if (!((pb.flags & COPROC_APU_PIN_BATCH_FLUSH) && i + 1u == pb.count)) {
                        a->pin->cur_level = e.level;
                    }
                }
            }
            pos = (uint16_t)(pos + need);
        } else if (APU_NEW && op == COPROC_APU_W_PIN_RUN && pos + sizeof(coproc_apu_op_pin_run_t) <= len) {
            coproc_apu_op_pin_run_t pr; memcpy(&pr, p + pos, sizeof(pr));
            uint16_t need = apu_op_len(p + pos, (uint16_t)(len - pos));
            if (!need) return COPROC_ERR_BAD_LENGTH;
            if (a->pin && (a->pin->flags & COPROC_APU_PIN_ENABLE)) {
                const uint8_t *lv = p + pos + sizeof(pr), *wt = lv + pr.count;
                uint32_t at = pr.frac;
                for (uint32_t i = 0u; i < pr.count; i++) {
                    apu_pin_advance(a->pin, a->out_rate, pr.cycle);
                    a->pin->cur_level = (int8_t)(lv[i] ^ ((pr.flags & COPROC_APU_PIN_RUN_UNSIGNED) ? 0x80u : 0u));
                    at += (pr.flags & COPROC_APU_PIN_RUN_WAITS)
                          ? pr.step * ((i & 1u) ? wt[i >> 1] & 15u : wt[i >> 1] >> 4) : pr.step;
                    pr.cycle += at >> 8;
                    at &= 255u;
                }
            }
            pos = (uint16_t)(pos + need);
        } else if (op == COPROC_APU_W_PIN_PATTERN && pos + sizeof(coproc_apu_op_pin_pattern_t) <= len) {
            coproc_apu_op_pin_pattern_t pp; memcpy(&pp, p + pos, sizeof(pp));
            if (a->pin && (a->pin->flags & COPROC_APU_PIN_ENABLE)) {
                apu_pin_advance(a->pin, a->out_rate, pp.cycle);
                if (pp.bit_len == 0u || pp.bit_period == 0u) {
                    a->pin->pat_len = 0u;
                    a->pin->pat_period = 0u;
                    a->pin->pat_left = 0u;
                    a->pin->cur_level = pp.lo_level;
                } else {
                    uint8_t bl = (pp.bit_len > 8u) ? 8u : pp.bit_len;
                    uint8_t was_off = (a->pin->pat_len == 0u || a->pin->pat_period == 0u);
                    a->pin->pat_bits = pp.pattern;
                    a->pin->pat_len = bl;
                    a->pin->pat_flags = pp.flags;
                    a->pin->pat_hi = pp.hi_level;
                    a->pin->pat_lo = pp.lo_level;
                    a->pin->pat_period = pp.bit_period;
                    if (was_off || (pp.flags & COPROC_APU_PIN_PAT_RESET) || a->pin->pat_idx >= bl) {
                        a->pin->pat_idx = 0u;
                        a->pin->pat_rem = pp.bit_period;
                        a->pin->pat_left = bl;
                    } else if (a->pin->pat_rem == 0u || a->pin->pat_rem > pp.bit_period) {
                        a->pin->pat_rem = pp.bit_period;
                    }
                    a->pin->cur_level = apu_pin_pat_level(a->pin, a->pin->pat_idx);
                }
            }
            pos = (uint16_t)(pos + sizeof(pp));
        } else if (op == COPROC_APU_W_STREAM_CFG && pos + sizeof(coproc_apu_op_stream_cfg_t) <= len) {
            coproc_apu_op_stream_cfg_t sc; memcpy(&sc, p + pos, sizeof(sc));
            if (!(sc.flags & COPROC_APU_STREAM_ENABLE)) {
                cp_free(ctx, a->stream);
                a->stream = NULL;
            } else {
                uint8_t is_new = 0u;
                if (!a->stream) {
                    a->stream = (coproc_apu_stream_t *)cp_alloc(ctx, sizeof(coproc_apu_stream_t));
                    if (!a->stream) return COPROC_ERR_ARENA_OOM;
                    memset(a->stream, 0, sizeof(*a->stream));
                    a->stream->prev_u8 = 128u;
                    a->stream->cur_u8 = 128u;
                    is_new = 1u;
                }
                coproc_apu_stream_t *s = a->stream;
                if (is_new || (sc.flags & COPROC_APU_STREAM_RESET) || s->stream_id != sc.stream_id) {
                    s->rd = s->wr = s->fill = 0u;
                    s->started = 0u;
                    s->half_phase = 0u;
                    s->prev_u8 = 128u;
                    s->cur_u8 = 128u;
                    s->last_sample = 0;
                    s->fb_tick = 0u;
                    a->enc_state = 0u;
                    a->enc_accum = 0x80u;
                }
                s->stream_id = sc.stream_id;
                s->flags = (uint8_t)(sc.flags & (uint8_t)~COPROC_APU_STREAM_RESET);
                s->vol = sc.vol ? sc.vol : 128u;
                uint16_t pb = sc.prebuf_bytes;
                if (pb == 0u) pb = (s->flags & COPROC_APU_STREAM_HALF_RATE) ? 512u : 1024u;
                if (pb > COPROC_APU_STREAM_RING_CAP - 256u) pb = COPROC_APU_STREAM_RING_CAP - 256u;
                s->prebuf = pb;
            }
            pos = (uint16_t)(pos + sizeof(sc));
        } else if (op == COPROC_APU_W_MOD_LOAD && pos + sizeof(coproc_apu_op_mod_load_t) <= len) {
            coproc_apu_op_mod_load_t ml; memcpy(&ml, p + pos, sizeof(ml));
            if (ml.flags & COPROC_APU_MOD_FLAG_FREE) {
                if (a->mod) {
                    apu_mod_silence_voices(a, a->mod);
                    cp_free(ctx, a->mod);
                    a->mod = NULL;
                }
            } else {
                if (a->num_voices < 4u || ml.base_voice > (uint8_t)(a->num_voices - 4u))
                    return COPROC_ERR_BAD_SLOT;
                if (!a->mod) {
                    a->mod = (coproc_apu_mod_t *)cp_alloc(ctx, sizeof(coproc_apu_mod_t));
                    if (!a->mod) return COPROC_ERR_ARENA_OOM;
                }
                memset(a->mod, 0, sizeof(*a->mod));
                a->mod->in_flash = (ml.flags & COPROC_APU_MOD_FLAG_FLASH) ? 1u : 0u;
                a->mod->slot = ml.slot;
                a->mod->base_voice = ml.base_voice;
                a->mod->interp = (ml.interp <= COPROC_APU_INTERP_GAUSS4) ? ml.interp : COPROC_APU_INTERP_LINEAR;
                a->mod->music_vol = ml.music_vol ? ml.music_vol : 255u;
                a->mod->loop_song = (ml.flags & COPROC_APU_MOD_FLAG_LOOP_SONG) ? 1u : 0u;
                a->mod->pack_off = ml.offset;
                if (!apu_mod_read(ctx, a->mod, 0u, &a->mod->hdr, (uint16_t)sizeof(a->mod->hdr)) ||
                    a->mod->hdr.magic[0] != 'U' || a->mod->hdr.magic[1] != 'Z' ||
                    a->mod->hdr.magic[2] != 'M' || a->mod->hdr.magic[3] != '1' ||
                    a->mod->hdr.num_songs == 0u || a->mod->hdr.num_blobs == 0u ||
                    a->mod->hdr.num_blobs > COPROC_APU_MAX_SAMPLES ||
                    (a->mod->hdr.codec != COPROC_APU_SRC_PCM8 &&
                     a->mod->hdr.codec != COPROC_APU_SRC_BRR4)) {
                    cp_free(ctx, a->mod);
                    a->mod = NULL;
                    return COPROC_ERR_BAD_LENGTH;
                }
                if (!apu_mod_select_song(ctx, ml.song_idx,
                                         (ml.flags & COPROC_APU_MOD_FLAG_AUTOPLAY) ? 1u : 0u)) {
                    cp_free(ctx, a->mod);
                    a->mod = NULL;
                    return COPROC_ERR_FLASH_RANGE;
                }
            }
            pos = (uint16_t)(pos + sizeof(ml));
        } else if (op == COPROC_APU_W_MOD_CTL && pos + sizeof(coproc_apu_op_mod_ctl_t) <= len) {
            coproc_apu_op_mod_ctl_t mc; memcpy(&mc, p + pos, sizeof(mc));
            if (a->mod) {
                if (mc.cmd == COPROC_APU_MOD_CTL_STOP) {
                    a->mod->playing = 0u;
                    apu_mod_silence_voices(a, a->mod);
                } else if (mc.cmd == COPROC_APU_MOD_CTL_PAUSE) {
                    a->mod->playing = 0u;
                } else if (mc.cmd == COPROC_APU_MOD_CTL_RESUME) {
                    a->mod->playing = 1u;
                } else if (mc.cmd == COPROC_APU_MOD_CTL_PLAY ||
                           mc.cmd == COPROC_APU_MOD_CTL_SET_SONG) {
                    if (mc.cmd == COPROC_APU_MOD_CTL_PLAY)
                        a->mod->loop_song = (mc.param1 & COPROC_APU_MOD_FLAG_LOOP_SONG) ? 1u : 0u;
                    if (!apu_mod_select_song(ctx, mc.param0, 1u))
                        return COPROC_ERR_BAD_SLOT;
                } else if (mc.cmd == COPROC_APU_MOD_CTL_SET_VOL) {
                    a->mod->music_vol = mc.param0 ? mc.param0 : 255u;
                } else if (mc.cmd == COPROC_APU_MOD_CTL_FREE) {
                    apu_mod_silence_voices(a, a->mod);
                    cp_free(ctx, a->mod);
                    a->mod = NULL;
                }
            }
            pos = (uint16_t)(pos + sizeof(mc));
        } else if (APU_NEW && op == COPROC_APU_W_AT && pos + sizeof(coproc_apu_op_at_t) <= len) {
            coproc_apu_op_at_t at; memcpy(&at, p + pos, sizeof(at));
            pos = (uint16_t)(pos + sizeof(at));
            if (at.flags & COPROC_APU_AT_CLEAR) a->evq_rd = a->evq_wr = 0u;
            uint16_t end = pos;
            for (;;) {
                uint8_t o = end < len ? p[end] : COPROC_APU_W_AT, err = 0u;
                int pin = o == COPROC_APU_W_PIN_CFG || o == COPROC_APU_W_PIN_EDGE ||
                          o == COPROC_APU_W_PIN_PATTERN || o == COPROC_APU_W_PIN_BATCH ||
                          o == COPROC_APU_W_PIN_RUN;
                uint16_t n = o == COPROC_APU_W_AT ? 0u : apu_op_len(p + end, (uint16_t)(len - end));
                if (o != COPROC_APU_W_AT && !n) return COPROC_ERR_BAD_OPCODE;
                if (pin || !n) { /* what waits, up to here */
                    err = apu_evq_push(ctx, at.flags, at.at, p + pos, (uint16_t)(end - pos));
                    if (!err && pin) err = coproc_exec_apu_write(ctx, p + end, n);
                    if (err) return err;
                    pos = (uint16_t)(end + n);
                    if (!n) break;
                }
                end = (uint16_t)(end + n);
            }
        } else {
            return COPROC_ERR_BAD_OPCODE;
        }
    }
    return 0u;
}

static const uint8_t COPROC_ALIGN4 k_sn76489_vol[16] = {
    255u, 203u, 161u, 128u, 102u, 81u, 64u, 51u, 40u, 32u, 26u, 20u, 16u, 13u, 10u, 0u
};
static const uint8_t COPROC_ALIGN4 k_ay8910_vol[16] = {
    0u, 4u, 6u, 9u, 13u, 19u, 27u, 38u, 53u, 75u, 105u, 148u, 180u, 210u, 235u, 255u
};

static uint32_t apu_mmio_clock_hz(uint8_t preset, int is_sn) {
    if (preset == COPROC_APU_MMIO_CLK_PAL)  return is_sn ? 3546893u : 1773447u;
    if (preset == COPROC_APU_MMIO_CLK_4MHZ) return is_sn ? 4000000u : 2000000u;
    if (preset == COPROC_APU_MMIO_CLK_1MHZ) return 1000000u;
    return is_sn ? 3579545u : 1789772u;
}

static void apu_psg_ensure_voice(coproc_apu_voice_t *v, int is_noise,
                                 uint8_t lfsr_width, uint32_t tap, uint32_t seed) {
    if (v->src_mode == COPROC_APU_SRC_OFF) {
        v->src_mode = is_noise ? COPROC_APU_SRC_LFSR : COPROC_APU_SRC_PULSE;
        v->duty_shape = is_noise ? 0u : 0x80u;
        v->lfsr = seed;
        v->lfsr_width = lfsr_width;
        v->lfsr_tap = tap;
        v->env_mode = COPROC_APU_ENV_CONST;
        v->env_level = (uint16_t)(255u << 8);
        v->active = 1u;
        v->gate = 1u;
    }
}

static uint32_t apu_psg_period_inc(uint32_t clk_hz, uint32_t synth_rate,
                                   uint32_t div_shift, uint32_t period) {
    if (!synth_rate) return 0u;
    if (period == 0u) period = 1u;
    uint64_t num = ((uint64_t)clk_hz << (32u - div_shift));
    uint64_t den = (uint64_t)period * (uint64_t)synth_rate;
    uint64_t inc = num / den;
    return (inc > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t)inc;
}

static void apu_ay8910_refresh_vols(coproc_apu_state_t *a, uint8_t base_v, uint8_t gain) {
    uint8_t mix = a->mmio_psg_reg[7];
    uint8_t noise_max = 0u;
    for (uint8_t ch = 0u; ch < 3u; ch++) {
        uint8_t raw_v = coproc_ro_u8(k_ay8910_vol, a->mmio_psg_reg[8u + ch] & 0x0Fu);
        uint8_t sv = (uint8_t)(((uint16_t)raw_v * gain) >> 8);
        if ((uint8_t)(base_v + ch) < a->num_voices) {
            coproc_apu_voice_t *tv = &a->voices[base_v + ch];
            apu_psg_ensure_voice(tv, 0, 17u, 0x0009u, 1u);
            tv->vol = (mix & (uint8_t)(1u << ch)) ? 0u : sv;
        }
        if (!(mix & (uint8_t)(1u << (3u + ch))) && sv > noise_max) {
            noise_max = sv;
        }
    }
    if ((uint8_t)(base_v + 3u) < a->num_voices) {
        coproc_apu_voice_t *nv = &a->voices[base_v + 3u];
        apu_psg_ensure_voice(nv, 1, 17u, 0x0009u, 1u);
        nv->vol = noise_max;
    }
}

static void apu_mmio_write_cb(void *u, uint16_t addr, uint8_t val) {
    coproc_ctx_t *ctx = (coproc_ctx_t *)u;
    coproc_apu_state_t *a = ctx ? ctx->apu : NULL;
    if (!a || !a->mmio_rules) return;
    for (uint8_t i = 0; i < a->mmio_rule_count; i++) {
        const coproc_apu_mmio_rule_t *r = &a->mmio_rules[i];
        uint16_t maddr = ((ctx->mmio.apu_mmio_flags & COPROC_APU_MMIO_Z80_IO) && r->hi <= 0xFFu)
                       ? (uint16_t)(addr & 0xFFu) : addr;
        if (maddr < r->lo || maddr > r->hi) continue;
        uint8_t mode = (uint8_t)(r->flags & COPROC_APU_MMIO_MODE_MASK);
        if (mode == COPROC_APU_MMIO_MODE_DIRECT) {
            uint8_t vi = r->voice;
            if (r->flags & COPROC_APU_MMIO_RULE_OFF_V) vi = (uint8_t)(vi + (maddr - r->lo));
            if (vi < a->num_voices) {
                coproc_apu_voice_t *v = &a->voices[vi];
                apu_apply_param(v, r->reg, val);
                if (r->flags & COPROC_APU_MMIO_RULE_TRIG) {
                    apu_gate_voice(v, COPROC_APU_GATE_ON | COPROC_APU_GATE_RST_PHASE | COPROC_APU_GATE_RST_ENV);
                }
            }
        } else if (mode == COPROC_APU_MMIO_MODE_SN76489) {
            uint32_t clk = apu_mmio_clock_hz(r->reg, 1);
            uint8_t gain = r->reserved ? r->reserved : 200u;
            uint8_t ch, is_vol;
            if (val & 0x80u) {
                a->mmio_psg_latch = val;
                ch = (uint8_t)((val >> 5) & 3u);
                is_vol = (uint8_t)((val >> 4) & 1u);
                if (is_vol) {
                    uint8_t vi = (uint8_t)(r->voice + ch);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, ch == 3u, 16u, 0x0009u, 0x8000u);
                        v->vol = (uint8_t)(((uint16_t)coproc_ro_u8(k_sn76489_vol, val & 0x0Fu) * gain) >> 8);
                    }
                } else if (ch < 3u) {
                    a->mmio_psg_tone[ch] = (uint16_t)((a->mmio_psg_tone[ch] & 0x03F0u) | (val & 0x0Fu));
                    uint8_t vi = (uint8_t)(r->voice + ch);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, 0, 16u, 0x0009u, 0x8000u);
                        uint32_t per = a->mmio_psg_tone[ch] ? a->mmio_psg_tone[ch] : 1024u;
                        v->phase_inc = apu_psg_period_inc(clk, a->synth_rate, 5u, per);
                    }
                } else {
                    a->mmio_psg_tone[3] = (uint16_t)(val & 0x07u);
                    uint8_t vi = (uint8_t)(r->voice + 3u);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, 1, 16u, 0x0009u, 0x8000u);
                        v->lfsr_width = 16u;
                        v->lfsr_tap = (val & 4u) ? 0x0009u : 0x0001u;
                        v->lfsr = 0x8000u;
                        uint8_t rate = (uint8_t)(val & 3u);
                        uint32_t per = (rate == 0u) ? 16u : (rate == 1u) ? 32u
                                     : (rate == 2u) ? 64u : (a->mmio_psg_tone[2] ? a->mmio_psg_tone[2] : 1024u);
                        v->phase_inc = apu_psg_period_inc(clk, a->synth_rate, 5u, per);
                    }
                }
            } else {
                ch = (uint8_t)((a->mmio_psg_latch >> 5) & 3u);
                is_vol = (uint8_t)((a->mmio_psg_latch >> 4) & 1u);
                if (is_vol) {
                    uint8_t vi = (uint8_t)(r->voice + ch);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, ch == 3u, 16u, 0x0009u, 0x8000u);
                        v->vol = (uint8_t)(((uint16_t)coproc_ro_u8(k_sn76489_vol, val & 0x0Fu) * gain) >> 8);
                    }
                } else if (ch < 3u) {
                    a->mmio_psg_tone[ch] = (uint16_t)((a->mmio_psg_tone[ch] & 0x000Fu) | ((uint16_t)(val & 0x3Fu) << 4));
                    uint8_t vi = (uint8_t)(r->voice + ch);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, 0, 16u, 0x0009u, 0x8000u);
                        uint32_t per = a->mmio_psg_tone[ch] ? a->mmio_psg_tone[ch] : 1024u;
                        v->phase_inc = apu_psg_period_inc(clk, a->synth_rate, 5u, per);
                    }
                    if (ch == 2u && (a->mmio_psg_tone[3] & 3u) == 3u && (uint8_t)(r->voice + 3u) < a->num_voices) {
                        uint32_t per = a->mmio_psg_tone[2] ? a->mmio_psg_tone[2] : 1024u;
                        a->voices[r->voice + 3u].phase_inc = apu_psg_period_inc(clk, a->synth_rate, 5u, per);
                    }
                }
            }
        } else if (mode == COPROC_APU_MMIO_MODE_AY8910) {
            if (maddr == r->lo) {
                a->mmio_psg_latch = (uint8_t)(val & 0x0Fu);
            } else {
                uint8_t reg = (uint8_t)(a->mmio_psg_latch & 0x0Fu);
                uint32_t clk = apu_mmio_clock_hz(r->reg, 0);
                uint8_t gain = r->reserved ? r->reserved : 200u;
                a->mmio_psg_reg[reg] = val;
                if (reg < 6u) {
                    uint8_t ch = (uint8_t)(reg >> 1);
                    uint16_t per = (uint16_t)(a->mmio_psg_reg[ch * 2u] |
                                              ((uint16_t)(a->mmio_psg_reg[ch * 2u + 1u] & 0x0Fu) << 8));
                    uint8_t vi = (uint8_t)(r->voice + ch);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, 0, 17u, 0x0009u, 1u);
                        v->phase_inc = apu_psg_period_inc(clk, a->synth_rate, 4u, per ? per : 1u);
                    }
                } else if (reg == 6u) {
                    uint8_t np = (uint8_t)(val & 0x1Fu);
                    uint8_t vi = (uint8_t)(r->voice + 3u);
                    if (vi < a->num_voices) {
                        coproc_apu_voice_t *v = &a->voices[vi];
                        apu_psg_ensure_voice(v, 1, 17u, 0x0009u, 1u);
                        v->phase_inc = apu_psg_period_inc(clk, a->synth_rate, 4u, np ? np : 1u);
                    }
                } else if (reg >= 7u && reg <= 10u) {
                    apu_ay8910_refresh_vols(a, r->voice, gain);
                }
            }
        } else if (mode == COPROC_APU_MMIO_MODE_LO_HI) {
            if (maddr == r->lo) {
                a->mmio_lohi_lo[i] = val;
            } else if (r->voice < a->num_voices) {
                uint8_t hi_mask = r->reserved ? r->reserved : 0x0Fu;
                uint16_t per = (uint16_t)(a->mmio_lohi_lo[i] | ((uint16_t)(val & hi_mask) << 8));
                uint32_t clk = apu_mmio_clock_hz(r->reg, 0);
                coproc_apu_voice_t *v = &a->voices[r->voice];
                apu_psg_ensure_voice(v, 0, 15u, 0x0003u, 0x4000u);
                v->phase_inc = apu_psg_period_inc(clk, a->synth_rate, 4u, (uint32_t)per + 1u);
                if (r->flags & COPROC_APU_MMIO_RULE_TRIG) {
                    apu_gate_voice(v, COPROC_APU_GATE_ON | COPROC_APU_GATE_RST_PHASE | COPROC_APU_GATE_RST_ENV);
                }
            }
        }
    }
}

/* =========================================================================
 * Firmware-Managed Flash Cache (COPROC_CMD_FLASH_SLOT = 0x53)
 * Top 2 sectors = ping-pong directory ("UZFC" + gen + CRC32).
 * Remaining sectors = contiguous wear-leveled circular ring.
 * ========================================================================= */
#ifdef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
static void cmd_flash_slot(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *payload, coproc_send_fn_t send_fn) {
    void *u = ctx->plat.user;
    if (hdr->length < sizeof(coproc_cmd_flash_slot_t)) {
        send_err_len(send_fn, u, hdr); return;
    }
    (void)payload;
    coproc_rsp_flash_slot_t rsp; memset(&rsp, 0, sizeof(rsp));
    rsp.status = COPROC_FSLOT_ST_UNSUPPORTED;
    send_fn(u, COPROC_RSP_FLASH_SLOT, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
}
static void cmd_flash_kv(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *payload, coproc_send_fn_t send_fn) {
    void *u = ctx->plat.user;
    if (hdr->length < sizeof(coproc_cmd_flash_kv_t)) {
        send_err_len(send_fn, u, hdr); return;
    }
    (void)payload;
    coproc_rsp_flash_kv_t rsp; memset(&rsp, 0, sizeof(rsp));
    rsp.status = COPROC_FKV_ST_UNSUPPORTED;
    send_fn(u, COPROC_RSP_FLASH_KV, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
}
static void cmd_net_fetch_flash(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                                const uint8_t *payload, coproc_send_fn_t send_fn) {
    void *u = ctx->plat.user;
    if (hdr->length < sizeof(coproc_cmd_net_fetch_t)) {
        send_err_len(send_fn, u, hdr); return;
    }
    (void)payload;
    coproc_rsp_net_fetch_t rsp; memset(&rsp, 0, sizeof(rsp));
    rsp.state = COPROC_NFETCH_ST_UNSUPPORTED;
    send_fn(u, COPROC_RSP_NET_FETCH, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
}
#else
typedef struct COPROC_PACKED {
    uint8_t  tag[8];
    uint16_t start_sec;
    uint16_t sec_cnt;
    uint32_t byte_len;
    uint32_t crc32;
    uint32_t reserved[3];
} fslot_dir_ent_t; /* 32 B */

#define FSLOT_ENT_FLAG_KV 1u /* reserved[2] bit 0: pinned 16B-key KV entry */

static int fslot_ent_is_kv(const fslot_dir_ent_t *e) {
    return (e->reserved[2] & FSLOT_ENT_FLAG_KV) != 0u;
}

static void fslot_ent_get_kv_key(const fslot_dir_ent_t *e, uint8_t out_key[16]) {
    memcpy(out_key, e->tag, 8u);
    memcpy(out_key + 8u, &e->reserved[0], 8u);
}

static void fslot_ent_set_kv_key(fslot_dir_ent_t *e, const uint8_t key[16]) {
    memcpy(e->tag, key, 8u);
    memcpy(&e->reserved[0], key + 8u, 8u);
    e->reserved[2] = FSLOT_ENT_FLAG_KV;
}

typedef struct COPROC_PACKED {
    uint8_t         magic[4];
    uint8_t         version;
    uint8_t         entry_count;
    uint16_t        head_sec;
    uint32_t        gen;
    uint32_t        dir_crc32;
    fslot_dir_ent_t entries[COPROC_FSLOT_MAX_ENTRIES];
} fslot_dir_t; /* 1008 B */

static uint32_t fslot_dir_calc_crc(const fslot_dir_t *d) {
    uint32_t c = crc32_ieee_update(0xFFFFFFFFu, (const uint8_t *)d, 12u);
    c = crc32_ieee_update(c, (const uint8_t *)d->entries, sizeof(d->entries));
    return ~c;
}

static int fslot_dir_valid(const fslot_dir_t *d, uint16_t data_secs) {
    if (d->magic[0] != 'U' || d->magic[1] != 'Z' ||
        d->magic[2] != 'F' || d->magic[3] != 'C') return 0;
    if (d->version != 1u || d->entry_count > COPROC_FSLOT_MAX_ENTRIES) return 0;
    if (d->head_sec >= data_secs) return 0;
    if (d->dir_crc32 != fslot_dir_calc_crc(d)) return 0;
    for (uint8_t i = 0; i < d->entry_count; i++) {
        uint32_t s = d->entries[i].start_sec;
        uint32_t n = d->entries[i].sec_cnt;
        if (n == 0u || s + n > (uint32_t)data_secs) return 0;
    }
    return 1;
}

static int fslot_geom(coproc_ctx_t *ctx, uint32_t *out_page_sz, uint16_t *out_data_secs) {
    if (!ctx->plat.flash_info_fn || !ctx->plat.flash_read_fn || !ctx->plat.flash_write_fn)
        return 0;
    coproc_rsp_flash_info_t info; memset(&info, 0, sizeof(info));
    if (ctx->plat.flash_info_fn(ctx->plat.user, &info) != 0) return 0;
    if (!info.writable || info.page_size < sizeof(fslot_dir_t)) return 0;
    uint32_t total_secs = info.total_bytes / info.page_size;
    if (total_secs < 3u) return 0;
    if (total_secs > 65535u) total_secs = 65535u;
    *out_page_sz = info.page_size;
    *out_data_secs = (uint16_t)(total_secs - 2u);
    return 1;
}

static fslot_dir_t *fslot_load_dir(coproc_ctx_t *ctx, uint32_t page_sz,
                                   uint16_t data_secs, int *out_active_slot) {
    uint8_t *sc = ensure_scratch(ctx, (uint32_t)(sizeof(fslot_dir_t) * 2u));
    if (!sc) return NULL;
    fslot_dir_t *da = (fslot_dir_t *)sc;
    fslot_dir_t *db = (fslot_dir_t *)(sc + sizeof(fslot_dir_t));
    uint32_t off_a = (uint32_t)data_secs * page_sz;
    uint32_t off_b = (uint32_t)(data_secs + 1u) * page_sz;
    int va = (ctx->plat.flash_read_fn(ctx->plat.user, off_a, (uint8_t *)da, sizeof(*da)) == 0)
             && fslot_dir_valid(da, data_secs);
    int vb = (ctx->plat.flash_read_fn(ctx->plat.user, off_b, (uint8_t *)db, sizeof(*db)) == 0)
             && fslot_dir_valid(db, data_secs);
    if (va && vb) {
        if ((int32_t)(db->gen - da->gen) > 0) {
            memcpy(da, db, sizeof(*da));
            *out_active_slot = 1;
        } else {
            *out_active_slot = 0;
        }
        return da;
    }
    if (va) { *out_active_slot = 0; return da; }
    if (vb) { memcpy(da, db, sizeof(*da)); *out_active_slot = 1; return da; }
    memset(da, 0, sizeof(*da));
    da->magic[0] = 'U'; da->magic[1] = 'Z'; da->magic[2] = 'F'; da->magic[3] = 'C';
    da->version = 1u;
    *out_active_slot = -1;
    return da;
}

static int fslot_save_dir(coproc_ctx_t *ctx, fslot_dir_t *d, uint32_t page_sz,
                          uint16_t data_secs, int active_slot) {
    d->magic[0] = 'U'; d->magic[1] = 'Z'; d->magic[2] = 'F'; d->magic[3] = 'C';
    d->version = 1u;
    d->gen++;
    d->dir_crc32 = fslot_dir_calc_crc(d);
    uint32_t target_off = (active_slot == 0)
                        ? ((uint32_t)(data_secs + 1u) * page_sz)
                        : ((uint32_t)data_secs * page_sz);
    return ctx->plat.flash_write_fn(ctx->plat.user, target_off,
                                    (const uint8_t *)d, (uint16_t)sizeof(*d));
}

static int fslot_span_hits_kv(const fslot_dir_t *dir, uint32_t s0, uint32_t s1,
                              const uint8_t *skip_kv_key) {
    for (uint8_t i = 0; i < dir->entry_count; i++) {
        const fslot_dir_ent_t *e = &dir->entries[i];
        if (!fslot_ent_is_kv(e)) continue;
        if (skip_kv_key) {
            uint8_t k[16];
            fslot_ent_get_kv_key(e, k);
            if (memcmp(k, skip_kv_key, 16u) == 0) continue;
        }
        uint32_t es0 = e->start_sec;
        uint32_t es1 = es0 + e->sec_cnt;
        if (es0 < s1 && s0 < es1) return 1;
    }
    return 0;
}

static int fslot_find_free_span(const fslot_dir_t *dir, uint16_t data_secs,
                                uint32_t need, const uint8_t *skip_kv_key,
                                uint16_t *out_start) {
    if (need == 0u || need > (uint32_t)data_secs) return 0;
    uint32_t start = dir->head_sec;
    if (start + need > (uint32_t)data_secs) start = 0u;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        uint32_t limit = (pass == 0u) ? ((uint32_t)data_secs - need + 1u)
                                      : ((dir->head_sec < (uint32_t)data_secs - need + 1u)
                                         ? (uint32_t)dir->head_sec : ((uint32_t)data_secs - need + 1u));
        for (uint32_t s = (pass == 0u) ? start : 0u; s < limit; ) {
            uint32_t s1 = s + need;
            uint32_t jump = s;
            int hit = 0;
            for (uint8_t i = 0; i < dir->entry_count; i++) {
                const fslot_dir_ent_t *e = &dir->entries[i];
                if (!fslot_ent_is_kv(e)) continue;
                if (skip_kv_key) {
                    uint8_t k[16];
                    fslot_ent_get_kv_key(e, k);
                    if (memcmp(k, skip_kv_key, 16u) == 0) continue;
                }
                uint32_t es0 = e->start_sec;
                uint32_t es1 = es0 + e->sec_cnt;
                if (es0 < s1 && s < es1) {
                    hit = 1;
                    if (es1 > jump) jump = es1;
                }
            }
            if (!hit) {
                *out_start = (uint16_t)s;
                return 1;
            }
            s = (jump > s) ? jump : (s + 1u);
        }
    }
    (void)fslot_span_hits_kv;
    return 0;
}

static int fslot_geom_plat(const coproc_platform_t *plat, uint32_t *out_page_sz, uint16_t *out_data_secs) {
    if (!plat || !plat->flash_info_fn || !plat->flash_read_fn || !plat->flash_write_fn)
        return 0;
    coproc_rsp_flash_info_t info; memset(&info, 0, sizeof(info));
    if (plat->flash_info_fn(plat->user, &info) != 0) return 0;
    if (!info.writable || info.page_size < sizeof(fslot_dir_t)) return 0;
    uint32_t total_secs = info.total_bytes / info.page_size;
    if (total_secs < 3u) return 0;
    if (total_secs > 65535u) total_secs = 65535u;
    *out_page_sz = info.page_size;
    *out_data_secs = (uint16_t)(total_secs - 2u);
    return 1;
}

static fslot_dir_t *fslot_load_dir_plat(const coproc_platform_t *plat, uint32_t page_sz,
                                        uint16_t data_secs, int *out_active_slot) {
    fslot_dir_t *da = (fslot_dir_t *)malloc(sizeof(fslot_dir_t));
    fslot_dir_t *db = (fslot_dir_t *)malloc(sizeof(fslot_dir_t));
    if (!da || !db) { free(da); free(db); return NULL; }
    uint32_t off_a = (uint32_t)data_secs * page_sz;
    uint32_t off_b = (uint32_t)(data_secs + 1u) * page_sz;
    int va = (plat->flash_read_fn(plat->user, off_a, (uint8_t *)da, sizeof(*da)) == 0)
             && fslot_dir_valid(da, data_secs);
    int vb = (plat->flash_read_fn(plat->user, off_b, (uint8_t *)db, sizeof(*db)) == 0)
             && fslot_dir_valid(db, data_secs);
    if (va && vb) {
        if ((int32_t)(db->gen - da->gen) > 0) {
            memcpy(da, db, sizeof(*da));
            *out_active_slot = 1;
        } else {
            *out_active_slot = 0;
        }
    } else if (va) {
        *out_active_slot = 0;
    } else if (vb) {
        memcpy(da, db, sizeof(*da));
        *out_active_slot = 1;
    } else {
        memset(da, 0, sizeof(*da));
        da->magic[0] = 'U'; da->magic[1] = 'Z'; da->magic[2] = 'F'; da->magic[3] = 'C';
        da->version = 1u;
        *out_active_slot = -1;
    }
    free(db);
    return da;
}

int coproc_uzfc_find(const coproc_platform_t *plat, const uint8_t tag[8],
                     uint32_t byte_len, uint32_t crc32, uint32_t *out_flash_off) {
    uint32_t page_sz = 0;
    uint16_t data_secs = 0;
    if (!fslot_geom_plat(plat, &page_sz, &data_secs) || !tag || !byte_len) return 0;
    int active_slot = -1;
    fslot_dir_t *dir = fslot_load_dir_plat(plat, page_sz, data_secs, &active_slot);
    if (!dir) return 0;
    int found = 0;
    for (uint8_t i = 0; i < dir->entry_count; i++) {
        const fslot_dir_ent_t *e = &dir->entries[i];
        if (fslot_ent_is_kv(e)) continue;
        if (memcmp(e->tag, tag, 8u) == 0 && e->byte_len == byte_len && e->crc32 == crc32) {
            if (out_flash_off) *out_flash_off = (uint32_t)e->start_sec * page_sz;
            found = 1;
            break;
        }
    }
    free(dir);
    return found;
}

int coproc_uzfc_alloc(const coproc_platform_t *plat, uint32_t byte_len,
                      uint32_t *out_flash_off, uint16_t *out_start_sec,
                      uint16_t *out_sec_cnt) {
    uint32_t page_sz = 0;
    uint16_t data_secs = 0;
    if (!fslot_geom_plat(plat, &page_sz, &data_secs) || !byte_len) return 0;
    uint32_t need = (byte_len + page_sz - 1u) / page_sz;
    if (need == 0u || need > (uint32_t)data_secs) return 0;
    int active_slot = -1;
    fslot_dir_t *dir = fslot_load_dir_plat(plat, page_sz, data_secs, &active_slot);
    if (!dir) return 0;
    uint16_t start = 0u;
    int ok = fslot_find_free_span(dir, data_secs, need, NULL, &start);
    free(dir);
    if (!ok) return 0;
    if (out_flash_off) *out_flash_off = (uint32_t)start * page_sz;
    if (out_start_sec) *out_start_sec = start;
    if (out_sec_cnt) *out_sec_cnt = (uint16_t)need;
    return 1;
}

int coproc_uzfc_commit(const coproc_platform_t *plat, const uint8_t tag[8],
                       uint16_t start_sec, uint16_t sec_cnt,
                       uint32_t byte_len, uint32_t crc32) {
    uint32_t page_sz = 0;
    uint16_t data_secs = 0;
    if (!fslot_geom_plat(plat, &page_sz, &data_secs) || !tag || !sec_cnt || !byte_len) return 0;
    if ((uint32_t)start_sec + sec_cnt > (uint32_t)data_secs) return 0;
    int active_slot = -1;
    fslot_dir_t *dir = fslot_load_dir_plat(plat, page_sz, data_secs, &active_slot);
    if (!dir) return 0;
    uint32_t ns0 = start_sec, ns1 = ns0 + sec_cnt;
    uint8_t wr = 0u;
    for (uint8_t i = 0; i < dir->entry_count; i++) {
        const fslot_dir_ent_t *e = &dir->entries[i];
        uint32_t es0 = e->start_sec, es1 = es0 + e->sec_cnt;
        int same_tag = (!fslot_ent_is_kv(e) && memcmp(e->tag, tag, 8u) == 0);
        int overlap = (es0 < ns1 && ns0 < es1);
        if (!same_tag && !overlap) {
            if (wr != i) dir->entries[wr] = dir->entries[i];
            wr++;
        }
    }
    if (wr >= COPROC_FSLOT_MAX_ENTRIES) {
        uint8_t evict = 0u;
        for (uint8_t i = 0; i < wr; i++) {
            if (!fslot_ent_is_kv(&dir->entries[i])) { evict = i; break; }
        }
        if (evict + 1u < wr) {
            memmove(&dir->entries[evict], &dir->entries[evict + 1u],
                    (size_t)(wr - evict - 1u) * sizeof(fslot_dir_ent_t));
        }
        wr--;
    }
    fslot_dir_ent_t *ne = &dir->entries[wr++];
    memset(ne, 0, sizeof(*ne));
    memcpy(ne->tag, tag, 8u);
    ne->start_sec = start_sec;
    ne->sec_cnt = sec_cnt;
    ne->byte_len = byte_len;
    ne->crc32 = crc32;
    dir->entry_count = wr;
    dir->head_sec = (uint16_t)((ns1 < (uint32_t)data_secs) ? ns1 : 0u);
    dir->magic[0] = 'U'; dir->magic[1] = 'Z'; dir->magic[2] = 'F'; dir->magic[3] = 'C';
    dir->version = 1u;
    dir->gen++;
    dir->dir_crc32 = fslot_dir_calc_crc(dir);
    uint32_t target_off = (active_slot == 0)
                        ? ((uint32_t)(data_secs + 1u) * page_sz)
                        : ((uint32_t)data_secs * page_sz);
    int ok = (plat->flash_write_fn(plat->user, target_off,
                                   (const uint8_t *)dir, (uint16_t)sizeof(*dir)) == 0);
    free(dir);
    return ok;
}

static void cmd_flash_slot(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *payload, coproc_send_fn_t send_fn) {
    void *u = ctx->plat.user;
    uint8_t seq = hdr->seq;
    if (hdr->length < sizeof(coproc_cmd_flash_slot_t)) {
        send_err_len(send_fn, u, hdr); return;
    }
    coproc_cmd_flash_slot_t cmd; memcpy(&cmd, payload, sizeof(cmd));
    coproc_rsp_flash_slot_t rsp; memset(&rsp, 0, sizeof(rsp));

    uint32_t page_sz = 0;
    uint16_t data_secs = 0;
    if (!fslot_geom(ctx, &page_sz, &data_secs)) {
        rsp.status = COPROC_FSLOT_ST_UNSUPPORTED;
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_FSLOT_OP_ABORT) {
        ctx->fslot_pending = 0u;
        rsp.status = COPROC_FSLOT_ST_OK;
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    int active_slot = -1;
    fslot_dir_t *dir = fslot_load_dir(ctx, page_sz, data_secs, &active_slot);
    if (!dir) {
        rsp.status = COPROC_FSLOT_ST_ERR;
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_FSLOT_OP_OPEN) {
        uint32_t need = (cmd.byte_len + page_sz - 1u) / page_sz;
        if (cmd.byte_len == 0u || need == 0u || need > (uint32_t)data_secs) {
            ctx->fslot_pending = 0u;
            rsp.status = COPROC_FSLOT_ST_TOO_BIG;
            rsp.entry_count = dir->entry_count;
            send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            const fslot_dir_ent_t *e = &dir->entries[i];
            if (fslot_ent_is_kv(e)) continue;
            if (memcmp(e->tag, cmd.tag, 8u) == 0 &&
                e->byte_len == cmd.byte_len &&
                e->crc32 == cmd.crc32) {
                ctx->fslot_pending = 0u;
                rsp.status = COPROC_FSLOT_ST_HIT;
                rsp.entry_count = dir->entry_count;
                rsp.flash_offset = (uint32_t)e->start_sec * page_sz;
                rsp.byte_len = e->byte_len;
                rsp.alloc_bytes = (uint32_t)e->sec_cnt * page_sz;
                send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
        }
        uint16_t start = 0u;
        if (!fslot_find_free_span(dir, data_secs, need, NULL, &start)) {
            ctx->fslot_pending = 0u;
            rsp.status = COPROC_FSLOT_ST_TOO_BIG;
            rsp.entry_count = dir->entry_count;
            send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        ctx->fslot_pending = 1u;
        memcpy(ctx->fslot_tag, cmd.tag, 8u);
        ctx->fslot_start_sec = start;
        ctx->fslot_sec_cnt = (uint16_t)need;
        ctx->fslot_byte_len = cmd.byte_len;
        ctx->fslot_crc32 = cmd.crc32;
        ctx->fslot_page_sz = page_sz;
        rsp.status = COPROC_FSLOT_ST_MISS;
        rsp.entry_count = dir->entry_count;
        rsp.flash_offset = (uint32_t)start * page_sz;
        rsp.byte_len = cmd.byte_len;
        rsp.alloc_bytes = need * page_sz;
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_FSLOT_OP_COMMIT) {
        if (!ctx->fslot_pending ||
            memcmp(ctx->fslot_tag, cmd.tag, 8u) != 0 ||
            ctx->fslot_crc32 != cmd.crc32) {
            rsp.status = COPROC_FSLOT_ST_ERR;
            send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        uint32_t span_off = (uint32_t)ctx->fslot_start_sec * page_sz;
        uint32_t rem = ctx->fslot_byte_len;
        uint32_t pos = 0u;
        uint32_t crc = 0xFFFFFFFFu;
        uint8_t chk[256];
        while (rem > 0u) {
            uint16_t n = (rem > sizeof(chk)) ? (uint16_t)sizeof(chk) : (uint16_t)rem;
            if (ctx->plat.flash_read_fn(u, span_off + pos, chk, n) != 0) {
                ctx->fslot_pending = 0u;
                rsp.status = COPROC_FSLOT_ST_ERR;
                send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
            crc = crc32_ieee_update(crc, chk, n);
            pos += n;
            rem -= n;
        }
        crc = ~crc;
        if (crc != ctx->fslot_crc32) {
            ctx->fslot_pending = 0u;
            rsp.status = COPROC_FSLOT_ST_BAD_CRC;
            rsp.flash_offset = span_off;
            rsp.byte_len = ctx->fslot_byte_len;
            send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        /* Evict matching tag or overlapping sector spans */
        uint32_t ns0 = ctx->fslot_start_sec;
        uint32_t ns1 = ns0 + ctx->fslot_sec_cnt;
        uint8_t wr = 0u;
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            const fslot_dir_ent_t *e = &dir->entries[i];
            uint32_t es0 = e->start_sec;
            uint32_t es1 = es0 + e->sec_cnt;
            int same_tag = (!fslot_ent_is_kv(e) && memcmp(e->tag, ctx->fslot_tag, 8u) == 0);
            int overlap = (es0 < ns1 && ns0 < es1);
            if (!same_tag && !overlap) {
                if (wr != i) dir->entries[wr] = dir->entries[i];
                wr++;
            }
        }
        if (wr >= COPROC_FSLOT_MAX_ENTRIES) {
            uint8_t evict = 0u;
            for (uint8_t i = 0; i < wr; i++) {
                if (!fslot_ent_is_kv(&dir->entries[i])) { evict = i; break; }
            }
            if (evict + 1u < wr) {
                memmove(&dir->entries[evict], &dir->entries[evict + 1u],
                        (size_t)(wr - evict - 1u) * sizeof(fslot_dir_ent_t));
            }
            wr--;
        }
        fslot_dir_ent_t *ne = &dir->entries[wr++];
        memset(ne, 0, sizeof(*ne));
        memcpy(ne->tag, ctx->fslot_tag, 8u);
        ne->start_sec = ctx->fslot_start_sec;
        ne->sec_cnt = ctx->fslot_sec_cnt;
        ne->byte_len = ctx->fslot_byte_len;
        ne->crc32 = ctx->fslot_crc32;
        dir->entry_count = wr;
        dir->head_sec = (uint16_t)((ns1 < (uint32_t)data_secs) ? ns1 : 0u);
        if (fslot_save_dir(ctx, dir, page_sz, data_secs, active_slot) != 0) {
            ctx->fslot_pending = 0u;
            rsp.status = COPROC_FSLOT_ST_ERR;
            send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        rsp.status = COPROC_FSLOT_ST_COMMITTED;
        rsp.entry_count = dir->entry_count;
        rsp.flash_offset = span_off;
        rsp.byte_len = ctx->fslot_byte_len;
        rsp.alloc_bytes = (uint32_t)ctx->fslot_sec_cnt * page_sz;
        ctx->fslot_pending = 0u;
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_FSLOT_OP_LIST) {
        uint8_t cnt = dir->entry_count;
        uint32_t used_secs = 0u;
        for (uint8_t i = 0; i < cnt; i++) used_secs += dir->entries[i].sec_cnt;
        uint32_t out_sz = (uint32_t)sizeof(rsp) + (uint32_t)cnt * sizeof(coproc_flash_slot_entry_t);
        /* Copy entries into second half of scratch (dir lives in first 1008 B) */
        uint8_t *sc = ensure_scratch(ctx, (uint32_t)sizeof(fslot_dir_t) + out_sz);
        if (!sc) {
            rsp.status = COPROC_FSLOT_ST_ERR;
            send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        dir = (fslot_dir_t *)sc;
        uint8_t *out = sc + sizeof(fslot_dir_t);
        rsp.status = COPROC_FSLOT_ST_OK;
        rsp.entry_count = cnt;
        rsp.flash_offset = (uint32_t)dir->head_sec * page_sz;
        rsp.byte_len = (uint32_t)data_secs * page_sz;
        rsp.alloc_bytes = (used_secs < (uint32_t)data_secs)
                        ? ((uint32_t)data_secs - used_secs) * page_sz : 0u;
        memcpy(out, &rsp, sizeof(rsp));
        for (uint8_t i = 0; i < cnt; i++) {
            coproc_flash_slot_entry_t le;
            memcpy(le.tag, dir->entries[i].tag, 8u);
            le.flash_offset = (uint32_t)dir->entries[i].start_sec * page_sz;
            le.byte_len = dir->entries[i].byte_len;
            le.crc32 = dir->entries[i].crc32;
            memcpy(out + sizeof(rsp) + (size_t)i * sizeof(le), &le, sizeof(le));
        }
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, out, (uint16_t)out_sz);
        return;
    }

    if (cmd.op == COPROC_FSLOT_OP_WIPE) {
        ctx->fslot_pending = 0u;
        coproc_apu_invalidate_cache(ctx);
        coproc_vm_xip_invalidate(ctx);
        dir->entry_count = 0u;
        dir->head_sec = 0u;
        memset(dir->entries, 0, sizeof(dir->entries));
        if (fslot_save_dir(ctx, dir, page_sz, data_secs, active_slot) != 0) {
            rsp.status = COPROC_FSLOT_ST_ERR;
        } else {
            rsp.status = COPROC_FSLOT_ST_OK;
            rsp.byte_len = (uint32_t)data_secs * page_sz;
            rsp.alloc_bytes = (uint32_t)data_secs * page_sz;
        }
        send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    rsp.status = COPROC_FSLOT_ST_ERR;
    send_fn(u, COPROC_RSP_FLASH_SLOT, seq, &rsp, (uint16_t)sizeof(rsp));
}

/* =========================================================================
 * Persistent 16-Byte-Key KV Save Store (COPROC_CMD_FLASH_KV = 0x54)
 * ========================================================================= */
static void cmd_flash_kv(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *payload, coproc_send_fn_t send_fn) {
    void *u = ctx->plat.user;
    uint8_t seq = hdr->seq;
    if (hdr->length < sizeof(coproc_cmd_flash_kv_t)) {
        send_err_len(send_fn, u, hdr); return;
    }
    coproc_cmd_flash_kv_t cmd; memcpy(&cmd, payload, sizeof(cmd));
    coproc_rsp_flash_kv_t rsp; memset(&rsp, 0, sizeof(rsp));

    uint32_t page_sz = 0;
    uint16_t data_secs = 0;
    if (!fslot_geom(ctx, &page_sz, &data_secs)) {
        rsp.status = COPROC_FKV_ST_UNSUPPORTED;
        send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    int active_slot = -1;
    fslot_dir_t *dir = fslot_load_dir(ctx, page_sz, data_secs, &active_slot);
    if (!dir) {
        rsp.status = COPROC_FKV_ST_ERR;
        send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    uint8_t kv_total = 0u;
    int match_idx = -1;
    for (uint8_t i = 0; i < dir->entry_count; i++) {
        const fslot_dir_ent_t *e = &dir->entries[i];
        if (!fslot_ent_is_kv(e)) continue;
        kv_total++;
        uint8_t k[16];
        fslot_ent_get_kv_key(e, k);
        if (memcmp(k, cmd.key, 16u) == 0) match_idx = (int)i;
    }
    rsp.entry_count = kv_total;

    if (cmd.op == COPROC_FKV_OP_GET) {
        if (match_idx < 0) {
            rsp.status = COPROC_FKV_ST_NOT_FOUND;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        const fslot_dir_ent_t e = dir->entries[match_idx];
        if (e.byte_len > COPROC_FKV_MAX_VALUE) {
            rsp.status = COPROC_FKV_ST_TOO_BIG;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        uint32_t out_sz = (uint32_t)sizeof(rsp) + e.byte_len;
        uint8_t *out = ensure_scratch(ctx, out_sz);
        if (!out) {
            rsp.status = COPROC_FKV_ST_ERR;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        if (e.byte_len > 0u) {
            uint32_t off = (uint32_t)e.start_sec * page_sz;
            if (ctx->plat.flash_read_fn(u, off, out + sizeof(rsp), (uint16_t)e.byte_len) != 0) {
                rsp.status = COPROC_FKV_ST_ERR;
                send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
            uint32_t crc = ~crc32_ieee_update(0xFFFFFFFFu, out + sizeof(rsp), e.byte_len);
            if (crc != e.crc32) {
                rsp.status = COPROC_FKV_ST_ERR;
                send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
        }
        rsp.status = COPROC_FKV_ST_OK;
        rsp.value_len = (uint16_t)e.byte_len;
        rsp.crc32 = e.crc32;
        memcpy(out, &rsp, sizeof(rsp));
        send_fn(u, COPROC_RSP_FLASH_KV, seq, out, (uint16_t)out_sz);
        return;
    }

    if (cmd.op == COPROC_FKV_OP_PUT) {
        if (cmd.value_len > COPROC_FKV_MAX_VALUE ||
            sizeof(cmd) + cmd.value_len > hdr->length) {
            rsp.status = COPROC_FKV_ST_TOO_BIG;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        const uint8_t *val = payload + sizeof(cmd);
        uint32_t new_crc = cmd.value_len ? ~crc32_ieee_update(0xFFFFFFFFu, val, cmd.value_len) : 0u;
        uint32_t need = cmd.value_len ? ((cmd.value_len + page_sz - 1u) / page_sz) : 1u;

        /* Skip flash erase/write completely if key already holds identical bytes */
        if (match_idx >= 0) {
            const fslot_dir_ent_t *e = &dir->entries[match_idx];
            if (e->byte_len == cmd.value_len && e->crc32 == new_crc) {
                int same = 1;
                uint32_t off = (uint32_t)e->start_sec * page_sz;
                uint32_t pos = 0u;
                uint8_t chk[128];
                while (pos < cmd.value_len) {
                    uint16_t n = (uint16_t)((cmd.value_len - pos > sizeof(chk))
                                            ? sizeof(chk) : (cmd.value_len - pos));
                    if (ctx->plat.flash_read_fn(u, off + pos, chk, n) != 0 ||
                        memcmp(chk, val + pos, n) != 0) {
                        same = 0; break;
                    }
                    pos += n;
                }
                if (same) {
                    rsp.status = COPROC_FKV_ST_UNCHANGED;
                    rsp.value_len = cmd.value_len;
                    rsp.crc32 = new_crc;
                    send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
                    return;
                }
            }
        }

        uint16_t start = 0u;
        if (!fslot_find_free_span(dir, data_secs, need, cmd.key, &start)) {
            rsp.status = COPROC_FKV_ST_FULL;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        if (cmd.value_len > 0u) {
            uint32_t dst_off = (uint32_t)start * page_sz;
            if (ctx->plat.flash_write_fn(u, dst_off, val, cmd.value_len) != 0) {
                rsp.status = COPROC_FKV_ST_ERR;
                send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
        }
        uint32_t ns0 = start, ns1 = start + need;
        uint8_t wr = 0u;
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            const fslot_dir_ent_t *e = &dir->entries[i];
            int same_kv = 0;
            if (fslot_ent_is_kv(e)) {
                uint8_t k[16];
                fslot_ent_get_kv_key(e, k);
                same_kv = (memcmp(k, cmd.key, 16u) == 0);
            }
            uint32_t es0 = e->start_sec, es1 = es0 + e->sec_cnt;
            int overlap = (es0 < ns1 && ns0 < es1);
            if (!same_kv && !overlap) {
                if (wr != i) dir->entries[wr] = dir->entries[i];
                wr++;
            }
        }
        if (wr >= COPROC_FSLOT_MAX_ENTRIES) {
            int evict = -1;
            for (uint8_t i = 0; i < wr; i++) {
                if (!fslot_ent_is_kv(&dir->entries[i])) { evict = (int)i; break; }
            }
            if (evict < 0) {
                rsp.status = COPROC_FKV_ST_FULL;
                send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
            if ((uint8_t)evict + 1u < wr) {
                memmove(&dir->entries[evict], &dir->entries[evict + 1],
                        (size_t)(wr - (uint8_t)evict - 1u) * sizeof(fslot_dir_ent_t));
            }
            wr--;
        }
        fslot_dir_ent_t *ne = &dir->entries[wr++];
        memset(ne, 0, sizeof(*ne));
        fslot_ent_set_kv_key(ne, cmd.key);
        ne->start_sec = start;
        ne->sec_cnt = (uint16_t)need;
        ne->byte_len = cmd.value_len;
        ne->crc32 = new_crc;
        dir->entry_count = wr;
        dir->head_sec = (uint16_t)((ns1 < (uint32_t)data_secs) ? ns1 : 0u);
        if (fslot_save_dir(ctx, dir, page_sz, data_secs, active_slot) != 0) {
            rsp.status = COPROC_FKV_ST_ERR;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        kv_total = 0u;
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            if (fslot_ent_is_kv(&dir->entries[i])) kv_total++;
        }
        rsp.status = COPROC_FKV_ST_OK;
        rsp.entry_count = kv_total;
        rsp.value_len = cmd.value_len;
        rsp.crc32 = new_crc;
        send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_FKV_OP_DEL) {
        if (match_idx < 0) {
            rsp.status = COPROC_FKV_ST_NOT_FOUND;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        if ((uint8_t)(match_idx + 1) < dir->entry_count) {
            memmove(&dir->entries[match_idx], &dir->entries[match_idx + 1],
                    (size_t)(dir->entry_count - (uint8_t)match_idx - 1u) * sizeof(fslot_dir_ent_t));
        }
        dir->entry_count--;
        if (fslot_save_dir(ctx, dir, page_sz, data_secs, active_slot) != 0) {
            rsp.status = COPROC_FKV_ST_ERR;
        } else {
            rsp.status = COPROC_FKV_ST_OK;
            rsp.entry_count = (uint8_t)(kv_total > 0u ? kv_total - 1u : 0u);
        }
        send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_FKV_OP_LIST) {
        size_t plen = 0u;
        while (plen < 16u && cmd.key[plen] != 0u) plen++;
        uint8_t matched = 0u;
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            const fslot_dir_ent_t *e = &dir->entries[i];
            if (!fslot_ent_is_kv(e)) continue;
            uint8_t k[16];
            fslot_ent_get_kv_key(e, k);
            if (plen == 0u || memcmp(k, cmd.key, plen) == 0) matched++;
        }
        uint32_t out_sz = (uint32_t)sizeof(rsp) + (uint32_t)matched * sizeof(coproc_fkv_list_ent_t);
        uint8_t *sc = ensure_scratch(ctx, (uint32_t)sizeof(fslot_dir_t) + out_sz);
        if (!sc) {
            rsp.status = COPROC_FKV_ST_ERR;
            send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        dir = (fslot_dir_t *)sc;
        uint8_t *out = sc + sizeof(fslot_dir_t);
        rsp.status = COPROC_FKV_ST_OK;
        rsp.entry_count = matched;
        rsp.value_len = (uint16_t)((uint32_t)matched * sizeof(coproc_fkv_list_ent_t));
        memcpy(out, &rsp, sizeof(rsp));
        uint8_t idx = 0u;
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            const fslot_dir_ent_t *e = &dir->entries[i];
            if (!fslot_ent_is_kv(e)) continue;
            coproc_fkv_list_ent_t le;
            fslot_ent_get_kv_key(e, le.key);
            if (plen != 0u && memcmp(le.key, cmd.key, plen) != 0) continue;
            le.value_len = (uint16_t)e->byte_len;
            le.flags = (uint16_t)(e->reserved[2] & 0xFFFFu);
            memcpy(out + sizeof(rsp) + (size_t)idx * sizeof(le), &le, sizeof(le));
            idx++;
        }
        send_fn(u, COPROC_RSP_FLASH_KV, seq, out, (uint16_t)out_sz);
        return;
    }

    rsp.status = COPROC_FKV_ST_ERR;
    send_fn(u, COPROC_RSP_FLASH_KV, seq, &rsp, (uint16_t)sizeof(rsp));
}

/* =========================================================================
 * Direct HTTP/HTTPS -> Upper Flash Streamer (COPROC_CMD_NET_FETCH_FLASH)
 * ========================================================================= */
static void cmd_net_fetch_flash(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                                const uint8_t *payload, coproc_send_fn_t send_fn) {
    void *u = ctx->plat.user;
    uint8_t seq = hdr->seq;
    if (hdr->length < sizeof(coproc_cmd_net_fetch_t)) {
        send_err_len(send_fn, u, hdr); return;
    }
    coproc_cmd_net_fetch_t cmd; memcpy(&cmd, payload, sizeof(cmd));
    coproc_rsp_net_fetch_t rsp; memset(&rsp, 0, sizeof(rsp));

    uint32_t page_sz = 0;
    uint16_t data_secs = 0;
    if (!fslot_geom(ctx, &page_sz, &data_secs)) {
        rsp.state = COPROC_NFETCH_ST_UNSUPPORTED;
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_NFETCH_OP_STATUS || cmd.op == COPROC_NFETCH_OP_ABORT) {
        if (!ctx->plat.net_fetch_fn) {
            rsp.state = (cmd.op == COPROC_NFETCH_OP_STATUS)
                      ? COPROC_NFETCH_ST_IDLE : COPROC_NFETCH_ST_UNSUPPORTED;
            send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        (void)ctx->plat.net_fetch_fn(u, &cmd, "", 0u, 0u, &rsp);
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op != COPROC_NFETCH_OP_START || cmd.url_len == 0u ||
        cmd.url_len > COPROC_NFETCH_MAX_URL ||
        sizeof(cmd) + cmd.url_len > hdr->length) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 1u; /* bad_url */
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    int active_slot = -1;
    fslot_dir_t *dir = fslot_load_dir(ctx, page_sz, data_secs, &active_slot);
    if (!dir) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 6u;
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    /* Instant cache hit if expected_len & expected_crc32 already exist in UZFC */
    if ((cmd.flags & COPROC_NFETCH_FLAG_SKIP_IF_HIT) &&
        cmd.expected_len != 0u && cmd.expected_crc32 != 0u) {
        for (uint8_t i = 0; i < dir->entry_count; i++) {
            const fslot_dir_ent_t *e = &dir->entries[i];
            if (fslot_ent_is_kv(e)) continue;
            if (memcmp(e->tag, cmd.tag, 8u) == 0 &&
                e->byte_len == cmd.expected_len &&
                e->crc32 == cmd.expected_crc32) {
                rsp.state = COPROC_NFETCH_ST_HIT;
                rsp.http_status = 200u;
                rsp.bytes_done = e->byte_len;
                rsp.bytes_total = e->byte_len;
                rsp.flash_offset = (uint32_t)e->start_sec * page_sz;
                rsp.crc32 = e->crc32;
                rsp.alloc_bytes = (uint32_t)e->sec_cnt * page_sz;
                send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
        }
    }

    if (!ctx->plat.net_fetch_fn) {
        rsp.state = COPROC_NFETCH_ST_UNSUPPORTED;
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    /* Pick largest contiguous non-KV span (or exact expected_len span) */
    uint32_t req_secs = cmd.expected_len ? ((cmd.expected_len + page_sz - 1u) / page_sz) : 1u;
    uint16_t start_sec = 0u;
    if (!fslot_find_free_span(dir, data_secs, req_secs, NULL, &start_sec)) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 4u; /* too_big */
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }
    /* Compute max contiguous non-KV sectors available from start_sec */
    uint32_t end_sec = data_secs;
    for (uint8_t i = 0; i < dir->entry_count; i++) {
        const fslot_dir_ent_t *e = &dir->entries[i];
        if (!fslot_ent_is_kv(e)) continue;
        if (e->start_sec >= start_sec && e->start_sec < end_sec) {
            end_sec = e->start_sec;
        }
    }
    uint32_t max_bytes = (end_sec - start_sec) * page_sz;
    uint32_t flash_off = (uint32_t)start_sec * page_sz;

    char url_buf[COPROC_NFETCH_MAX_URL + 1u];
    memcpy(url_buf, payload + sizeof(cmd), cmd.url_len);
    url_buf[cmd.url_len] = '\0';

    int rc = ctx->plat.net_fetch_fn(u, &cmd, url_buf, flash_off, max_bytes, &rsp);
    if (rc != 0 || rsp.state != COPROC_NFETCH_ST_DONE || rsp.bytes_done == 0u) {
        if (rsp.state == COPROC_NFETCH_ST_IDLE) {
            rsp.state = COPROC_NFETCH_ST_ERR;
            if (!rsp.err_code) rsp.err_code = 2u;
        }
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (rsp.bytes_done > max_bytes) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 4u;
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    /* Verify CRC32 over flashed bytes */
    uint32_t rem = rsp.bytes_done, pos = 0u, crc = 0xFFFFFFFFu;
    uint8_t chk[256];
    while (rem > 0u) {
        uint16_t n = (rem > sizeof(chk)) ? (uint16_t)sizeof(chk) : (uint16_t)rem;
        if (ctx->plat.flash_read_fn(u, flash_off + pos, chk, n) != 0) {
            rsp.state = COPROC_NFETCH_ST_ERR;
            rsp.err_code = 6u;
            send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        crc = crc32_ieee_update(crc, chk, n);
        pos += n;
        rem -= n;
    }
    crc = ~crc;
    rsp.crc32 = crc;
    if (cmd.expected_crc32 != 0u && crc != cmd.expected_crc32) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 5u; /* bad_crc */
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    /* Reload directory (scratch may have been touched) and commit atomically */
    dir = fslot_load_dir(ctx, page_sz, data_secs, &active_slot);
    if (!dir) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 6u;
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }
    uint16_t need_secs = (uint16_t)((rsp.bytes_done + page_sz - 1u) / page_sz);
    uint32_t ns0 = start_sec, ns1 = (uint32_t)start_sec + need_secs;
    uint8_t wr = 0u;
    for (uint8_t i = 0; i < dir->entry_count; i++) {
        const fslot_dir_ent_t *e = &dir->entries[i];
        int same_tag = (!fslot_ent_is_kv(e) && memcmp(e->tag, cmd.tag, 8u) == 0);
        uint32_t es0 = e->start_sec, es1 = es0 + e->sec_cnt;
        int overlap = (es0 < ns1 && ns0 < es1);
        if (!same_tag && !overlap) {
            if (wr != i) dir->entries[wr] = dir->entries[i];
            wr++;
        }
    }
    if (wr >= COPROC_FSLOT_MAX_ENTRIES) {
        uint8_t evict = 0u;
        for (uint8_t i = 0; i < wr; i++) {
            if (!fslot_ent_is_kv(&dir->entries[i])) { evict = i; break; }
        }
        if (evict + 1u < wr) {
            memmove(&dir->entries[evict], &dir->entries[evict + 1u],
                    (size_t)(wr - evict - 1u) * sizeof(fslot_dir_ent_t));
        }
        wr--;
    }
    fslot_dir_ent_t *ne = &dir->entries[wr++];
    memset(ne, 0, sizeof(*ne));
    memcpy(ne->tag, cmd.tag, 8u);
    ne->start_sec = start_sec;
    ne->sec_cnt = need_secs;
    ne->byte_len = rsp.bytes_done;
    ne->crc32 = crc;
    dir->entry_count = wr;
    dir->head_sec = (uint16_t)((ns1 < (uint32_t)data_secs) ? ns1 : 0u);
    if (fslot_save_dir(ctx, dir, page_sz, data_secs, active_slot) != 0) {
        rsp.state = COPROC_NFETCH_ST_ERR;
        rsp.err_code = 6u;
        send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }
    coproc_apu_invalidate_cache(ctx);
    if (ctx->cpu_ext) ctx->cpu_ext->flash_cache_valid_mask = 0u;
    rsp.flash_offset = flash_off;
    rsp.alloc_bytes = (uint32_t)need_secs * page_sz;
    send_fn(u, COPROC_RSP_NET_FETCH, seq, &rsp, (uint16_t)sizeof(rsp));
}
#endif /* !CONFIG_ESPTOOLPY_FLASHSIZE_1MB */

/* =========================================================================
 * Hardware Telemetry (COPROC_CMD_PERF = 0x1C -> COPROC_RSP_PERF = 0x91)
 * ========================================================================= */
static void cmd_perf(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                     const uint8_t *payload, coproc_send_fn_t send_fn) {
    uint8_t flags = (hdr->length >= 1u && payload) ? payload[0] : 0u;
    coproc_rsp_perf_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.last_cmd_us  = ctx->perf_last_cmd_us;
    rsp.last_draw_us = ctx->perf_last_draw_us;
    rsp.last_cpu_us  = ctx->perf_last_cpu_us;
    rsp.last_apu_us  = ctx->perf_last_apu_us;
    rsp.max_cmd_us   = ctx->perf_max_cmd_us;
    rsp.cpu_mhz      = ctx->plat.cpu_mhz;
    rsp.turbo_160    = (ctx->plat.cpu_mhz >= 160u) ? 1u : 0u;
    if (ctx->plat.perf_fn) {
        ctx->plat.perf_fn(ctx->plat.user, &rsp, (flags & COPROC_PERF_FLAG_RESET) ? 1u : 0u);
    }
    if (flags & COPROC_PERF_FLAG_RESET) {
        ctx->perf_max_cmd_us = 0u;
    }
    send_fn(ctx->plat.user, COPROC_RSP_PERF, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
}

static void cmd_apu_config(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_apu_config_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_apu_config_t c; memcpy(&c, p, sizeof(c));
    if (c.num_voices == 0u || (c.flags & COPROC_APU_FLAG_FREE)) {
        coproc_apu_free(ctx);
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
        return;
    }
    if (c.num_voices > COPROC_APU_MAX_VOICES) c.num_voices = COPROC_APU_MAX_VOICES;
    if (!ctx->apu) {
        ctx->apu = (coproc_apu_state_t *)cp_alloc(ctx, sizeof(coproc_apu_state_t));
        if (!ctx->apu) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
        memset(ctx->apu, 0, sizeof(*ctx->apu));
        ctx->apu->shared_lfsr = 1u;
        ctx->apu->shared_lfsr_width = 15u;
        ctx->apu->shared_lfsr_tap = 0x0003u;
        ctx->apu->shared_lfsr_mode = 0u;
        ctx->apu->enc_accum = 0x80u;
        ctx->apu->filt_mask = 0xFFFFFFFFu;
        ctx->apu->echo_mask = 0xFFFFFFFFu;
    }
    coproc_apu_state_t *a = ctx->apu;
    if (!a->voices || a->num_voices != c.num_voices) {
        coproc_apu_voice_t *nv = (coproc_apu_voice_t *)cp_alloc(
            ctx, (size_t)c.num_voices * sizeof(coproc_apu_voice_t));
        if (!nv) {
            if (!a->voices) coproc_apu_free(ctx);
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, c.num_voices);
            return;
        }
        cp_free(ctx, a->voices);
        cp_free(ctx, a->flash_cache);
        cp_free(ctx, a->vcache_base);
        a->flash_cache = NULL;
        a->vcache_base = NULL;
        memset(nv, 0, (size_t)c.num_voices * sizeof(coproc_apu_voice_t));
        a->voices = nv;
        a->num_voices = c.num_voices;
        for (uint8_t i = 0; i < a->num_voices; i++) a->voices[i].mod_src2 = 0xFFu;
    }
    a->evq_rd = a->evq_wr = 0u;
    a->flags = c.flags;
    a->enc_state = 0u;
    a->enc_accum = 0x80u;
    a->brr_s1 = 0;
    a->brr_s2 = 0;
    a->brr4_s1 = 0;
    a->out_fmt = (c.out_fmt <= COPROC_APU_OUT_MONO_BRR4) ? c.out_fmt : COPROC_APU_OUT_MONO_U8;
    a->out_rate = c.out_rate ? c.out_rate : COPROC_APU_DEFAULT_RATE;
    uint32_t os = c.oversample ? c.oversample : 1u;
    if (os > 4u) os = 4u;
    a->synth_rate = c.synth_rate ? c.synth_rate : (a->out_rate * os);
    if (a->synth_rate < a->out_rate) a->synth_rate = a->out_rate;
    a->tick_hz = c.tick_hz ? c.tick_hz : 60u;
    a->master_vol = c.master_vol ? c.master_vol : 255u;
    a->lut_slot = c.lut_slot;
    a->filt_mode = c.filt_mode;
    a->lp_alpha = c.lp_alpha;
    a->hp_alpha = c.hp_alpha;
    a->svf_f = c.svf_f;
    a->svf_q = c.svf_q;
    a->noise_shift = c.noise_shift;
    for (uint8_t i = 0; i < a->num_voices; i++) {
        if (a->voices[i].lfsr == 0u) a->voices[i].lfsr = 1u;
        if (a->voices[i].lfsr_width == 0u) a->voices[i].lfsr_width = 15u;
        if (a->voices[i].lfsr_tap == 0u) a->voices[i].lfsr_tap = 0x0003u;
    }
    if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
}

static void cmd_apu_write(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                          const uint8_t *p, coproc_send_fn_t fn) {
    uint8_t err = coproc_exec_apu_write(ctx, p, hdr->length);
    if (err) { send_err_hdr(fn, ctx->plat.user, hdr, err, 0); return; }
    if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
}

static void cmd_apu_sample_map(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                               const uint8_t *p, coproc_send_fn_t fn) {
    if (!ctx->apu) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
    if (hdr->length < sizeof(coproc_cmd_apu_sample_map_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_apu_sample_map_t m; memcpy(&m, p, sizeof(m));
    uint32_t need = (uint32_t)sizeof(m) + (uint32_t)m.count * sizeof(coproc_apu_sample_entry_t);
    if (need > hdr->length) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, m.count); return; }
    if (!ctx->apu->samples) {
        ctx->apu->samples = (coproc_apu_sample_entry_t *)cp_alloc(
            ctx, COPROC_APU_MAX_SAMPLES * sizeof(coproc_apu_sample_entry_t));
        if (!ctx->apu->samples) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
        memset(ctx->apu->samples, 0, COPROC_APU_MAX_SAMPLES * sizeof(coproc_apu_sample_entry_t));
    }
    for (uint8_t i = 0; i < m.count; i++) {
        coproc_apu_sample_entry_t e;
        memcpy(&e, p + sizeof(m) + (size_t)i * sizeof(e), sizeof(e));
        if (e.sample_id < COPROC_APU_MAX_SAMPLES) {
            ctx->apu->samples[e.sample_id] = e;
            if (ctx->apu->vcache_base) {
                for (uint8_t k = 0; k < ctx->apu->num_voices; k++)
                    ctx->apu->vcache_base[k] = 0xFFFFFFFFu;
            }
        }
    }
    if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
}

static void apu_run_vm_tick_if_set(coproc_ctx_t *ctx, uint8_t apu_flags) {
    if (!(apu_flags & COPROC_APU_RENDER_VM_TICK)) return;
    if (!ctx->vm_configured || ctx->vm_tick_pc == 0u) return;
    coproc_vm_state_t tvm;
    memset(&tvm, 0, sizeof(tvm));
    tvm.code_slot = ctx->vm.code_slot;
    tvm.data_slot = ctx->vm.data_slot;
    tvm.entry_pc  = ctx->vm_tick_pc;
    tvm.stack_top = ctx->vm.stack_top;
    uint32_t sp = (uint32_t)ctx->vm.r[13];
    if (sp == 0u || sp > ctx->vm.stack_top) sp = ctx->vm.stack_top;
    sp &= ~3u;
    tvm.r[13] = (int32_t)sp;
    tvm.r[15] = ctx->vm_tick_pc;
    uint16_t tsteps = 0;
    uint8_t tfault = 0;
    uint16_t fuel = ctx->vm_tick_fuel ? ctx->vm_tick_fuel : COPROC_VM_TICK_FUEL;
    (void)vm_run_core(ctx, &tvm, fuel, &tsteps, &tfault, ctx->plat.user);
}

#ifndef UN_COPROC_XTENSA_ASM
static const int8_t COPROC_ALIGN4 k_ima4_idx_tab[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8
};
static const uint16_t COPROC_ALIGN4 k_ima4_step_tab[90] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
    724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767, 0
};
#endif

static int16_t apu_ima4_dec_nib(coproc_apu_state_t *a, uint8_t nib) {
#ifdef UN_COPROC_XTENSA_ASM
    return un_asm_ima4_dec_nib(&a->premix_pred, &a->premix_idx, nib);
#else
    uint8_t delta = nib & 0x0Fu;
    uint16_t step = coproc_ro_u16(k_ima4_step_tab, a->premix_idx);
    int32_t vp = (int32_t)(step >> 3);
    if (delta & 4u) vp += (int32_t)step;
    if (delta & 2u) vp += (int32_t)(step >> 1);
    if (delta & 1u) vp += (int32_t)(step >> 2);
    int32_t pred = (int32_t)a->premix_pred + ((delta & 8u) ? -vp : vp);
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;
    a->premix_pred = (int16_t)pred;
    int16_t idx = (int16_t)a->premix_idx + (int16_t)coproc_ro_i8(k_ima4_idx_tab, delta);
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;
    a->premix_idx = (uint8_t)idx;
    return a->premix_pred;
#endif
}

static int16_t apu_premix_fetch(coproc_apu_state_t *a, const uint8_t *vbuf,
                                uint16_t vlen, int is_ima4, uint16_t sidx) {
    if (is_ima4) {
        uint16_t bi = sidx >> 1;
        if (bi >= vlen) return a->premix_pred;
        uint8_t nib = (sidx & 1u) ? (uint8_t)(vbuf[bi] >> 4) : (uint8_t)(vbuf[bi] & 0x0Fu);
        return apu_ima4_dec_nib(a, nib);
    }
    if (sidx >= vlen) return 0;
    return (int16_t)((int32_t)(int8_t)vbuf[sidx] * 256);
}

#ifdef UN_COPROC_XTENSA_ASM
#define apu_enc_brr4_f01_block un_asm_apu_enc_brr4_f01_block
#else
static inline int32_t apu_brr4_pred(uint8_t filt1, int8_t s1) {
    if (!filt1) return 0;
    int32_t q = (s1 < 0) ? -((-(int32_t)s1 + 15) >> 4) : ((int32_t)s1 >> 4);
    return (int32_t)s1 - q;
}

static inline int32_t apu_brr4_delta(int32_t nib, int32_t step_q1) {
    int32_t prod = nib * step_q1;
    return (prod < 0) ? -((-prod + 1) >> 1) : (prod >> 1);
}

/* Zero-LUT 8-bit BRR4-f01 real-time encoder (9 B / 16 samples).
 * Rejects any nibble whose pred+delta exits [-128,+127] so AVR HSYNC decoding
 * needs zero per-sample clamping and zero Flash LUTs. */
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
__attribute__((optimize("O2")))
#endif
static void apu_enc_brr4_f01_block(const int8_t blk[16], int8_t *io_s1, uint8_t dst[9]) {
    int8_t s1_init = *io_s1;
    uint32_t best_err = 0xFFFFFFFFu;
    uint8_t best_hdr = (1u << 3);
    uint8_t best_nibs[16];
    int8_t best_s1 = s1_init;
    memset(best_nibs, 0, sizeof(best_nibs));

    for (uint8_t filt = 0u; filt < 2u; filt++) {
        int32_t max_r = 0;
        int8_t prev = s1_init;
        for (uint8_t k = 0u; k < 16u; k++) {
            int32_t r = (int32_t)blk[k] - apu_brr4_pred(filt, prev);
            if (r < 0) r = -r;
            if (r > max_r) max_r = r;
            prev = blk[k];
        }
        int32_t s_est = (max_r * 2 + 6) / 7;
        if (s_est < 1) s_est = 1;
        else if (s_est > 31) s_est = 31;

        int32_t cands[4];
        uint8_t nc = 0u;
        cands[nc++] = s_est;
        if (s_est < 31) cands[nc++] = s_est + 1;
        if (s_est > 1)  cands[nc++] = s_est - 1;
        if (s_est < 30) cands[nc++] = s_est + 2;

        for (uint8_t ci = 0u; ci < nc; ci++) {
            int32_t step = cands[ci];
            uint32_t rec = 65535u / (uint32_t)step + 1u; /* exact below 2048 */
            int32_t dl[18]; /* delta of nibble -8..7, guarded at both ends */
            for (int32_t j = 1, e = step; j <= 8; j++, e += step) { dl[9 + j] = e >> 1; dl[9 - j] = -((e + 1) >> 1); }
            dl[9] = 0; dl[0] = dl[17] = 100000;
            int8_t ts1 = s1_init;
            uint32_t err = 0u;
            uint8_t nibs[16];
            for (uint8_t k = 0u; k < 16u; k++) {
                int32_t target = (int32_t)blk[k];
                int32_t pred = apu_brr4_pred(filt, ts1);
                int32_t r = target - pred;
                int32_t n0 = (r >= 0) ? (int32_t)(((uint32_t)(r * 2 + (step >> 1)) * rec) >> 16)
                                      : -(int32_t)(((uint32_t)(-r * 2 + (step >> 1)) * rec) >> 16);
                if (n0 < -8) n0 = -8; else if (n0 > 7) n0 = 7;

                int32_t b_nib = 0, b_d = r < 0 ? -r : r, b_out = pred;
                const int32_t *dp = dl + 9 + n0;
                int32_t lo = -128 - pred, hi = 127 - pred;
                int32_t e0 = dp[-1], e1 = dp[0], e2 = dp[1], q;
                if (e0 >= lo && e0 <= hi && (q = e0 < r ? r - e0 : e0 - r) < b_d) { b_d = q; b_nib = n0 - 1; b_out = pred + e0; }
                if (e1 >= lo && e1 <= hi && (q = e1 < r ? r - e1 : e1 - r) < b_d) { b_d = q; b_nib = n0; b_out = pred + e1; }
                if (e2 >= lo && e2 <= hi && (q = e2 < r ? r - e2 : e2 - r) < b_d) { b_d = q; b_nib = n0 + 1; b_out = pred + e2; }
                int32_t b_e = b_d * b_d;
                nibs[k] = (uint8_t)(b_nib & 0x0Fu);
                ts1 = (int8_t)b_out;
                err += (uint32_t)b_e;
                if (err >= best_err) break;
            }
            if (err < best_err) {
                best_err = err;
                best_hdr = (uint8_t)(((uint8_t)step << 3) | (filt ? 2u : 0u));
                memcpy(best_nibs, nibs, 16u);
                best_s1 = ts1;
                if (best_err == 0u) goto done;
            }
        }
    }
done:
    dst[0] = best_hdr;
    for (uint8_t k = 0u; k < 8u; k++) {
        dst[1u + k] = (uint8_t)(best_nibs[k * 2u] | (best_nibs[k * 2u + 1u] << 4));
    }
    *io_s1 = best_s1;
}
#endif /* !UN_COPROC_XTENSA_ASM */

/* ---- renderer ---------------------------------------------------------------
 * Up to APU_BLK synth samples at a time, one voice after another: phases, then
 * the source, then what its modulator does to it, then the level. Settings only
 * change between blocks (at envelope ticks, timed ops and music rows).
 * A voice that modulates others is rendered before them and keeps its samples. */
static int apu_fast_noise(const coproc_apu_voice_t *v) {
    return APU_NEW && v->src_mode == COPROC_APU_SRC_LFSR && v->lfsr_steps > 1u && !v->noise_shared;
}

/* sources that repeat with the 32-bit phase */
static int apu_cyclic(const coproc_apu_voice_t *v) {
    return (0x1816u >> (v->src_mode & 31u)) & 1u; /* PULSE, TRI_SAW, WAVE, SINE, SID_COMBO */
}

static void apu_make_plan(coproc_apu_state_t *a) {
    if (APU_BLK == 1u) return;
    coproc_apu_voice_t *vs = a->voices;
    uint32_t n = a->num_voices, placed = 0u;
    uint8_t last[COPROC_APU_MAX_VOICES], until[APU_RECS];
    for (uint32_t i = 0u; i < n; i++) vs[i].rec = vs[i].raw = APU_NONE;
    memset(last, 0, n);
    memset(until, 0, sizeof(until));
    a->w.serial = 0u;
    while (placed < n) { /* 'last' marks the voices already in order */
        uint32_t before = placed;
        for (uint32_t i = 0u; i < n; i++) {
            const coproc_apu_voice_t *v = &a->voices[i];
            if (last[i]) continue;
            if (v->active && v->mod_op != COPROC_APU_MOD_NONE && v->mod_src < n) {
                uint32_t s = v->mod_src, t = v->mod_src2;
                if (s == i && t >= n && v->mod_op == COPROC_APU_MOD_PHASE_MOD && v->src_mode == COPROC_APU_SRC_SINE) ;
                else if (s == i || t == i) goto serial;
                else if (!last[s] || (t < n && !last[t])) continue;
            }
            last[i] = 1u;
            vs[placed++].order = (uint8_t)i;
        }
        if (placed == before) goto serial;
    }
    memset(last, 0, n); /* from here: 1 + the place of the last reader */
    for (uint32_t k = 0u; k < n; k++) {
        uint32_t i = vs[k].order;
        const coproc_apu_voice_t *v = &a->voices[i];
        if (!v->active || v->mod_op == COPROC_APU_MOD_NONE || v->mod_src >= n || v->mod_src == i) continue;
        last[v->mod_src] = (uint8_t)(k + 1u);
        if (v->mod_src2 < n) last[v->mod_src2] = (uint8_t)(k + 1u);
        if (v->mod_op == COPROC_APU_MOD_HARD_SYNC || v->mod_op == COPROC_APU_MOD_LATCH_XOR) {
            const coproc_apu_voice_t *s = &a->voices[v->mod_src];
            if (!apu_cyclic(s) && (s->src_mode != COPROC_APU_SRC_LFSR || s->noise_shared)) goto serial;
            vs[v->mod_src].rec = APU_TRIG;
        }
        if (v->mod_op == COPROC_APU_MOD_AND && apu_fast_noise(&a->voices[v->mod_src])) vs[v->mod_src].raw = 0u;
    }
    for (uint32_t k = 0u; k < n; k++) {
        uint32_t i = vs[k].order;
        if (!last[i]) continue;
        for (uint32_t pass = 0u; pass < 2u; pass++) {
            if (pass && vs[i].raw == APU_NONE) break;
            uint32_t r = 0u;
            while (r < APU_RECS && until[r] > k) r++;
            if (r == APU_RECS) goto serial;
            until[r] = last[i];
            if (pass) vs[i].raw = (uint8_t)r;
            else vs[i].rec = (uint8_t)(r | (vs[i].rec == APU_TRIG ? APU_TRIG : 0u));
        }
    }
    return;
serial:
    a->w.serial = 1u; /* rec and raw are not looked at */
    for (uint32_t i = 0u; i < n; i++) vs[i].order = (uint8_t)i;
}

/* OPL waveforms 0..7 at phase ph */
#ifdef UN_COPROC_XTENSA_ASM
#define apu_sine un_asm_apu_sine
#else
static inline __attribute__((always_inline)) int32_t apu_sine(uint32_t ph, uint32_t ws) {
    uint32_t ang = ph >> (16u - (ws >> 2));
    int32_t q = (int32_t)(ang & 0x3FFFu);
    if (ang & 0x4000u) q = 0x4000 - q;
    int32_t y = (q * (32768 - q)) >> 14; /* as sin_q14 */
    int32_t y2 = (y * y) >> 14;
    y = (y + (((y2 - y) * 3686) >> 14)) * 2;
    if (ang & 0x8000u) y = -y;
    if (ws) {
        if (ws < 4u) {
            if (ws == 1u) { if (y < 0) y = 0; }
            else if (ws == 3u && (ph & 0x40000000u)) y = 0;
            else if (y < 0) y = -y;
        } else if (ws < 6u) { /* sine and |sine| at double speed in the first half */
            if (ph >> 31) y = 0;
            else if (ws == 5u && y < 0) y = -y;
        } else {
            uint32_t x = (ph >> 31) ? ~ph : ph;
            /* square; or a logarithmic ramp, halved 16 times */
            y = ws == 6u ? 32767 : (32767 - (int32_t)((x >> 16 & 0x7FFu) * 8u)) >> (x >> 27);
            if (ph >> 31) y = -y;
        }
    }
    return y > 32767 ? 32767 : y;
}
#endif

/* n samples of an FM operator, its phase modulated by m1 */
static void apu_fm(coproc_apu_voice_t *v, uint32_t n, uint32_t pinc, int32_t gain, const int16_t *m1, int16_t *o) {
    uint32_t p = v->phase, dep = v->mod_op == COPROC_APU_MOD_NONE ? 0u : (uint32_t)v->mod_depth << 10, ws = v->duty_shape & 7u;
#ifdef UN_COPROC_XTENSA_ASM
    if (!ws) {
        v->phase = un_asm_apu_fm0(p, pinc, dep, gain, m1, o, n);
        return;
    }
    const int16_t *end = o + n;
    v->phase = p + pinc * n;
    do {
        *o++ = (int16_t)((apu_sine(p + (uint32_t)(int32_t)*m1++ * dep, ws) * gain) >> 8);
        p += pinc;
    } while (o != end);
#else
    const int16_t *end = o + n;
    v->phase = p + pinc * n;
    if (ws) do {
        *o++ = (int16_t)((apu_sine(p + (uint32_t)(int32_t)*m1++ * dep, ws) * gain) >> 8);
        p += pinc;
    } while (o != end);
    else do { /* apu_sine() for shape 0, with its last steps and the level in one */
        uint32_t ang = (p + (uint32_t)(int32_t)*m1++ * dep) >> 16;
        int32_t u = (int32_t)(ang & 0x7FFFu) - 0x4000, y = (0x10000000 - u * u) >> 14, top;
        y += ((((y * y) >> 14) - y) * 3686) >> 14;
        top = y >> 14; /* 1 at the very top, which is 32767, not 32768 */
        if (ang & 0x8000u) { y = -y; top = 0; }
        *o++ = (int16_t)((y * gain - top) >> 7);
        p += pinc;
    } while (o != end);
#endif
}

/* n samples of the source of voice i into s[], from phases pe[] with steps inc[].
 * Returns how many before a recorded sample came to its end. */
static uint32_t apu_source(coproc_ctx_t *ctx, coproc_apu_voice_t *v, uint8_t i, uint32_t n, const uint32_t *pe,
                       const uint32_t *inc, uint32_t sync, const int16_t *shared, int16_t *s) {
    coproc_apu_state_t *a = ctx->apu;
    uint32_t k, duty = v->duty_shape;
    if (APU_BLK == 1u) n = 1u;
    switch (v->src_mode) {
        case COPROC_APU_SRC_PULSE: {
#if defined(UN_COPROC_XTENSA_ASM) && !defined(CONFIG_ESPTOOLPY_FLASHSIZE_1MB)
            if (APU_NEW && v->interp == COPROC_APU_INTERP_BLEP)
                un_asm_apu_pulse_blep(pe, inc, s, n, duty);
            else
                un_asm_apu_pulse_fast(pe, s, n, duty);
#else
            for (k = 0u; k < n; k++) {
                uint32_t p = pe[k], pinc = inc[k], fall = p - (duty << 24);
                int32_t y = (p >> 24) < duty ? 24576 : -24576;
                if (APU_NEW && v->interp == COPROC_APU_INTERP_BLEP) {
                    if (pinc >= 0x80000000u) y = ((int32_t)duty - 128) * 192;
                    else if (duty && (p + pinc < 2u * pinc || fall + pinc < 2u * pinc || !p || !fall)) {
                        y += ((apu_blep(p, pinc) - apu_blep(fall, pinc)) * 3) / 4;
                        y = y > 24576 ? 24576 : y < -24576 ? -24576 : y;
                    }
                }
                s[k] = (int16_t)y;
            }
#endif
            break;
        }
        case COPROC_APU_SRC_TRI_SAW: {
            if (!duty) duty = 128u;
#if defined(UN_COPROC_XTENSA_ASM) && !defined(CONFIG_ESPTOOLPY_FLASHSIZE_1MB)
            if (APU_NEW && v->interp == COPROC_APU_INTERP_BLEP && duty == 255u) {
                un_asm_apu_trisaw_blep(pe, inc, s, n);
            } else {
                uint32_t d2 = 256u - duty;
                uint32_t inv[2] = {
                    ((65535u << 16) + duty - 1u) / duty,
                    ((65535u << 16) + d2 - 1u) / d2
                };
                un_asm_apu_trisaw_fast(pe, s, n, duty, inv);
            }
#else
            uint32_t is_blep = (APU_NEW && v->interp == COPROC_APU_INTERP_BLEP && duty == 255u) ? 1u : 0u;
            uint32_t inv[2] = { 0u, 0u };
            if (!is_blep) {
                /* Exact zero-div reciprocals for (x * 65535u) / d across all d in 1..255 */
                uint32_t d2 = 256u - duty;
                inv[0] = ((65535u << 16) + duty - 1u) / duty;
                inv[1] = ((65535u << 16) + d2 - 1u) / d2;
            }
            uint32_t was = 256u;
            int32_t y = 0;
            for (k = 0u; k < n; k++) {
                uint32_t p = pe[k], p8 = p >> 24;
                if (is_blep)
                    y = inc[k] >= 0x80000000u ? 0 : apu_clamp_s16((int32_t)(p >> 16) - 32768 - apu_blep(p, inc[k]));
                else if (p8 != was)
                    y = p8 < duty ? -32768 + (int32_t)((p8 * inv[0]) >> 16)
                                  : 32767 - (int32_t)(((p8 - duty) * inv[1]) >> 16);
                was = p8;
                s[k] = (int16_t)y;
            }
#endif
            break;
        }
        case COPROC_APU_SRC_SINE:
#if defined(UN_COPROC_XTENSA_ASM) && !defined(CONFIG_ESPTOOLPY_FLASHSIZE_1MB)
            un_asm_apu_sine_block(pe, s, n, duty & (APU_NEW ? 7u : 3u));
#else
            for (k = 0u; k < n; k++) s[k] = (int16_t)apu_sine(pe[k], duty & (APU_NEW ? 7u : 3u));
#endif
            break;
        case COPROC_APU_SRC_SID_COMBO: {
#if defined(UN_COPROC_XTENSA_ASM) && !defined(CONFIG_ESPTOOLPY_FLASHSIZE_1MB)
            un_asm_apu_sid_combo(v, pe, inc, s, (sync & 0xFFFFu) | (n << 16));
#else
            uint32_t pw = (duty & 0xF0u) ? duty & 0xF0u : 128u, p = v->phase;
            for (k = 0u; k < n; k++) {
                uint32_t p8 = pe[k] >> 24, c = 0xFFu;
                if (sync >> k & 1u) p = 0u;
                if (duty & 1u) c &= p8 < 128u ? p8 * 2u : 255u - (p8 - 128u) * 2u;
                if (duty & 2u) c &= p8;
                if ((duty & 4u) && p8 >= pw) c = 0u;
                if (duty & 8u) {
                    if (p + inc[k] < p) v->lfsr = apu_lfsr_step(v->lfsr, v->lfsr_width, v->lfsr_tap, 0u);
                    c &= (v->lfsr_width >= 23u) ? apu_lfsr_sid8(v->lfsr) : v->lfsr & 0xFFu;
                }
                p += inc[k];
                s[k] = (int16_t)(((int32_t)c - 128) * 256);
            }
#endif
            break;
        }
        case COPROC_APU_SRC_WAVE: {
            const coproc_apu_sample_entry_t *se = a->samples && v->sample_id < COPROC_APU_MAX_SAMPLES ? &a->samples[v->sample_id] : NULL;
            uint32_t half = se && (se->flags & COPROC_APU_SAMP_WAVE_4BIT) ? 1u : 0u;
            uint32_t len = se ? se->byte_len << half : 0u, was = 0xFFFFFFFFu;
            uint32_t flip = se && (se->flags & COPROC_APU_SAMP_UNSIGNED) ? 128u : 0u;
            int32_t y = 0;
            for (k = 0u; k < n && len; k++) {
                uint32_t p = pe[k];
                uint32_t at = len <= 65535u ? ((p >> 16) * len + (((p & 0xFFFFu) * len) >> 16)) >> 16
                                            : (uint32_t)(((uint64_t)p * len) >> 32);
                if (at != was) {
                    uint8_t b = 0u;
                    was = at;
                    if (!apu_read_byte(ctx, i, se, at >> half, &b)) y = 0;
                    else if (half) y = ((int32_t)((at & 1u) ? (b & 15u) : (b >> 4)) - 8) * 4096;
                    else y = (int32_t)(int8_t)(b ^ flip) * 256;
                }
                s[k] = (int16_t)y;
            }
            for (; k < n; k++) s[k] = 0;
            break;
        }
        case COPROC_APU_SRC_LFSR: {
            uint32_t p = v->phase, steps = APU_NEW ? v->lfsr_steps : 1u;
            if (v->noise_shared) {
                if (sync) v->phase = 0u;
                memcpy(s, shared, n * sizeof(int16_t));
                break;
            }
            int16_t y = steps > 1u ? v->s1 : apu_lfsr_sample(v->lfsr, v->lfsr_width, v->duty_shape);
            for (k = 0u; k < n; k++) {
                if (sync >> k & 1u) p = 0u;
                if (p + inc[k] < p) {
                    int32_t ones = 0;
                    uint32_t j = 0u;
                    do {
                        v->lfsr = apu_lfsr_step(v->lfsr, v->lfsr_width, v->lfsr_tap, v->duty_shape);
                        ones += (int32_t)(v->lfsr & 1u);
                    } while (++j < steps);
                    if (steps > 1u && !(duty & COPROC_APU_LFSR_OUT_MASK)) y = (int16_t)((ones * 49152) / (int32_t)steps - 24576);
                    else y = apu_lfsr_sample(v->lfsr, v->lfsr_width, v->duty_shape);
                    if (steps > 1u) v->s1 = y; /* holds the level between wraps */
                }
                p += inc[k];
                s[k] = y;
            }
            v->phase = p;
            break;
        }
        default: { /* recorded samples, 16.16 steps */
            const uint8_t *w = NULL;
            uint32_t flip = 0u;
            if (v->src_mode < COPROC_APU_SRC_PCM8 || v->src_mode > COPROC_APU_SRC_ADPCM4_TAB) {
                if (sync) v->phase = 0u;
                memset(s, 0, n * sizeof(int16_t));
                break;
            }
            if (v->src_mode == COPROC_APU_SRC_PCM8 && a->samples && v->sample_id < COPROC_APU_MAX_SAMPLES) {
                /* straight from RAM or the flash line while no end, loop or line break is near */
                const coproc_apu_sample_entry_t *se = &a->samples[v->sample_id];
                uint32_t pos = v->byte_pos, need = v->phase & 0xFFFFu, off = se->offset + pos, fast = 0u;
                uint16_t sz = 0u;
                uint8_t b;
                for (k = 0u; k < n; k++) { need += inc[k]; fast |= inc[k]; }
                need = (need >> 16) + 1u;
                if (fast >> 24 || pos + need > se->byte_len || (se->loop_end && v->sample_pos + need > se->loop_end)) ;
                else if (!(se->flags & COPROC_APU_SAMP_FLASH)) {
                    w = slot_ptr(ctx, se->slot, &sz);
                    w = w && off + need <= sz ? w + off : NULL;
                } else if ((off & (COPROC_APU_CACHE_BYTES - 1u)) + need <= COPROC_APU_CACHE_BYTES && apu_read_byte(ctx, i, se, pos, &b))
                    w = a->flash_cache + (size_t)(i < a->num_voices ? i : 0u) * COPROC_APU_CACHE_BYTES + (off & (COPROC_APU_CACHE_BYTES - 1u));
                flip = (se->flags & COPROC_APU_SAMP_UNSIGNED) ? 128u : 0u;
            }
            for (k = 0u; k < n; k++) {
                if (!v->active) return k;
                if (sync >> k & 1u) v->phase = 0u;
                uint32_t np = v->phase + inc[k], adv = np >> 16;
                v->phase = np & 0xFFFFu;
                while (adv-- && v->active) {
                    if (w) {
                        v->hist[0] = v->hist[1]; v->hist[1] = v->hist[2]; v->hist[2] = v->hist[3];
                        v->hist[3] = (int16_t)((int32_t)(int8_t)(*w++ ^ flip) * 256);
                        v->byte_pos++; v->sample_pos++;
                    } else if (!apu_decode_sample_step(ctx, i, v)) break;
                }
                s[k] = apu_interp_sample(v);
            }
            break;
        }
    }
    return n;
}

static void apu_to_bus(coproc_apu_state_t *a, apu_mix_t *mx, const int16_t *o, uint32_t n, int32_t pan, int filt, int echo) {
    int32_t *l = mx->bus[filt ? 0 : 2], *e = mx->bus[4];
#ifdef UN_COPROC_XTENSA_ASM
    un_asm_apu_to_bus(l,
                      (a->flags & COPROC_APU_FLAG_STEREO) ? (l + APU_BLK) : NULL,
                      (echo && a->echo_buf) ? e : NULL,
                      o, n, pan);
#else
    uint32_t k;
    if (a->flags & COPROC_APU_FLAG_STEREO) {
        int32_t gl = pan <= 0 ? 100 : 100 - pan, gr = pan >= 0 ? 100 : 100 + pan; /* -100..+100 */
        for (k = 0u; k < n; k++) {
            l[k] += (o[k] * gl) / 100;
            l[k + APU_BLK] += (o[k] * gr) / 100;
        }
    } else for (k = 0u; k < n; k++) l[k] += o[k];
    if (echo && a->echo_buf) for (k = 0u; k < n; k++) e[k] += o[k];
#endif
}

/* where a voice wrapped (and passed its middle), sample by sample from bit 0 */
static uint32_t apu_wraps(const coproc_apu_voice_t *v, uint32_t p) {
    return (p < v->phase_inc ? 1u : 0u) | (((p ^ (p - v->phase_inc)) >> 31) << 16);
}

static void apu_render_voices(coproc_ctx_t *ctx, apu_mix_t *mx, uint32_t n) {
    coproc_apu_state_t *a = ctx->apu;
    uint32_t nv = a->num_voices, inc[APU_BLK], pe[APU_BLK], k; /* phase steps, phases */
    uint32_t wrap[APU_RECS], half[APU_RECS]; /* bit 0: before this block */
    int16_t shared[APU_BLK], sum[APU_BLK], temp[APU_BLK + 1u];
    if (APU_BLK == 1u) n = 1u;
    for (k = 0u; k < n; k++) {
        if (++a->noise_cnt >= (uint16_t)(1u + a->noise_shift)) {
            a->noise_cnt = 0u;
            a->shared_lfsr = apu_lfsr_step(a->shared_lfsr, a->shared_lfsr_width, a->shared_lfsr_tap, a->shared_lfsr_mode);
            a->shared_noise_out = apu_lfsr_sample(a->shared_lfsr, a->shared_lfsr_width, a->shared_lfsr_mode);
        }
        shared[k] = a->shared_noise_out;
    }
    for (uint32_t at = 0u; at < nv; at++) {
        uint8_t i = APU_BLK == 1u ? (uint8_t)at : a->voices[at].order, op;
        coproc_apu_voice_t *v = &a->voices[i];
        uint32_t r = APU_SERIAL(a) ? APU_NONE : v->rec, w = APU_SERIAL(a) ? APU_NONE : v->raw, sync = 0u, trig = 0u, p0 = v->phase, x;
        int16_t *o = r != APU_NONE ? APU_REC(a, r & 15u) + 1u : temp + 1u;
        int16_t *raw = w != APU_NONE ? APU_REC(a, w) + 1u : NULL;
        const int16_t *gate = NULL;
        int16_t raw1;
        o[-1] = v->last_out;
        if (raw) raw[-1] = v->active ? v->s1 : -24576;
        if (!v->active) {
            v->last_out = 0;
            if (r != APU_NONE) {
                memset(o, 0, n * sizeof(int16_t));
                x = apu_wraps(v, p0);
                wrap[r & 7u] = (x & 1u) ? ~0u : 0u;
                half[r & 7u] = (x >> 16) ? ~0u : 0u;
            }
            if (raw) for (k = 0u; k < n; k++) raw[k] = -24576;
            continue;
        }

        /* the modulator: mv[], and where it wrapped */
        op = v->mod_op;
        int has = op != COPROC_APU_MOD_NONE && v->mod_src < nv, self = has && v->mod_src == i && !APU_SERIAL(a);
        const int16_t *mv = sum;
        if (op != COPROC_APU_MOD_NONE && !has) memset(sum, 0, n * sizeof(int16_t));
        if (has && !self) {
            const coproc_apu_voice_t *s1 = &a->voices[v->mod_src];
            const int16_t *m1 = &s1->last_out, *m2 = v->mod_src2 < nv ? &a->voices[v->mod_src2].last_out : NULL;
            uint32_t ws, hs;
            if (APU_SERIAL(a)) {
                x = apu_wraps(s1, s1->phase);
                ws = x & 1u; hs = x >> 16;
                if (s1 != v && apu_fast_noise(s1)) { raw1 = s1->active ? s1->s1 : -24576; gate = &raw1; }
            } else { /* a voice further on is heard one sample late, as when all advance together */
                uint32_t r1 = s1->rec & 15u, late = v->mod_src > i ? 0u : 1u;
                m1 = APU_REC(a, r1) + late;
                ws = wrap[r1] >> late; hs = half[r1] >> late;
                if (s1->raw != APU_NONE) gate = APU_REC(a, s1->raw) + late;
                if (m2) m2 = APU_REC(a, a->voices[v->mod_src2].rec & 15u) + (v->mod_src2 > i ? 0u : 1u);
            }
            if (!m2) mv = m1;
            else for (k = 0u; k < n; k++) sum[k] = apu_clamp_s16((int32_t)m1[k] + m2[k]);
            if (op == COPROC_APU_MOD_HARD_SYNC) sync = ws;
            if (APU_NEW && op == COPROC_APU_MOD_LATCH_XOR) trig = (v->mod_depth & 1u) ? ws | hs : ws;
        }

        int filt = i < 32u && (a->filt_mask >> i & 1u);
        uint32_t pinc = v->phase_inc, gain = ((uint32_t)v->vol * (v->env_level >> 8)) >> 8; /* 0..255 */
        if (APU_NEW && v->vib_depth) pinc += (uint32_t)v->vib_add;
        else if ((v->lfo_flags & COPROC_APU_LFO_VIB) && a->lfo_vib_depth) {
#ifdef UN_COPROC_XTENSA_ASM
            pinc = un_asm_apu_pinc_mod(pinc, (int32_t)a->lfo_val * (int32_t)a->lfo_vib_depth, 18u | 0x100u);
#else
            int64_t np = (int64_t)pinc + (int32_t)(((int64_t)pinc * a->lfo_val * a->lfo_vib_depth) >> 18);
            pinc = np < 0 ? 0u : np > 0xFFFFFFFFLL ? 0xFFFFFFFFu : (uint32_t)np;
#endif
        }
        if (APU_NEW && v->trem_depth) {
            uint8_t lb = v->lfo_flags & COPROC_APU_LFO_TREM_B;
            if (lb ? a->lfo_b_rate : a->lfo_rate)
                gain -= (gain * v->trem_depth * (uint32_t)((lb ? a->lfo_b_val : a->lfo_val) + 128)) >> 16;
        } else if ((v->lfo_flags & COPROC_APU_LFO_TREM) && a->lfo_trem_depth) {
            int32_t g2 = (int32_t)gain + ((a->lfo_val * (int32_t)a->lfo_trem_depth) >> 8);
            gain = g2 < 0 ? 0u : g2 > 255 ? 255u : (uint32_t)g2;
        }

        int plain = APU_BLK > 1u && (op == COPROC_APU_MOD_NONE || op == COPROC_APU_MOD_PHASE_MOD), quiet = plain && !gain && (0x0816u >> (v->src_mode & 31u) & 1u);
        if (quiet || (plain && v->src_mode == COPROC_APU_SRC_SINE)) {
            if (!quiet) apu_fm(v, n, pinc, (int32_t)gain, self ? o - 1 : mv, o);
            else { /* only the phase moves on */
                v->phase = p0 + pinc * n;
                v->last_out = 0;
                if (r == APU_NONE) continue;
                memset(o, 0, n * sizeof(int16_t));
            }
            if (r != APU_NONE && (r & APU_TRIG)) for (k = 0u; k < n; k++) inc[k] = pinc;
        } else {
            uint32_t p = p0, m = n;
            if (op == COPROC_APU_MOD_PITCH_MOD) for (k = 0u; k < n; k++) {
#ifdef UN_COPROC_XTENSA_ASM
                inc[k] = un_asm_apu_pinc_mod(pinc, (int32_t)mv[k] * (int32_t)v->mod_depth, 23u | 0x100u);
#else
                int64_t np = (int64_t)pinc + (int32_t)(((int64_t)pinc * mv[k] * v->mod_depth) >> 23);
                inc[k] = np < 0 ? 0u : np > 0xFFFFFFFFLL ? 0xFFFFFFFFu : (uint32_t)np;
#endif
            } else for (k = 0u; k < n; k++) inc[k] = op == COPROC_APU_MOD_CLK_GATE && mv[k] <= 0 ? 0u : pinc;
            if (apu_cyclic(v)) {
                uint32_t dep = op == COPROC_APU_MOD_PHASE_MOD ? (uint32_t)v->mod_depth << 10 : 0u;
#if defined(UN_COPROC_XTENSA_ASM) && !defined(CONFIG_ESPTOOLPY_FLASHSIZE_1MB)
                p = un_asm_apu_phase_gen(pe, inc, mv, p, dep, (sync & 0xFFFFu) | (n << 16));
#else
                for (k = 0u; k < n; k++) {
                    if (sync >> k & 1u) p = 0u;
                    pe[k] = dep ? p + (uint32_t)(int32_t)mv[k] * dep : p;
                    p += inc[k];
                }
#endif
                apu_source(ctx, v, i, n, pe, inc, sync, shared, o);
                v->phase = p;
            } else {
                m = apu_source(ctx, v, i, n, pe, inc, sync, shared, o);
            }
            if (raw) memcpy(raw, o, n * sizeof(int16_t));

            if (op == COPROC_APU_MOD_RING_MOD) {
#ifdef UN_COPROC_XTENSA_ASM
                (void)un_asm_apu_scale_mix(o, (void *)(uintptr_t)mv, m, 2u << 16);
#else
                for (k = 0u; k < m; k++) o[k] = (int16_t)(((int32_t)o[k] * mv[k]) >> 15);
#endif
            } else if (APU_NEW && op == COPROC_APU_MOD_AND) for (k = 0u; k < m; k++) {
                if (gate) { /* noise faster than this rate is high for a share of the sample */
                    int32_t g = ((int32_t)gate[k] + 24576) / 192; /* 0..256 */
                    if (v->mod_depth & 1u) g = 256 - g;
                    o[k] = (int16_t)(((((int32_t)o[k] + 24576) * g) >> 8) - 24576);
                } else if ((mv[k] > 0) == ((v->mod_depth & 1u) != 0u)) o[k] = -24576;
            } else if (APU_NEW && op == COPROC_APU_MOD_LATCH_XOR && has) for (k = 0u; k < m; k++) {
                if (trig >> k & 1u) v->latch = o[k] > 0;
                if (v->latch) o[k] = (int16_t)-o[k];
            }
            if (r == APU_NONE && !v->mute_out && !(a->flags & COPROC_APU_FLAG_STEREO) && !a->echo_buf) {
                int32_t *bus = mx->bus[filt ? 0 : 2], y = 0;
#ifdef UN_COPROC_XTENSA_ASM
                y = un_asm_apu_scale_mix(o, bus, m, gain);
#else
                for (k = 0u; k < m; k++) bus[k] += y = ((int32_t)o[k] * (int32_t)gain) >> 8;
#endif
                v->last_out = m == n ? (int16_t)y : 0;
                continue;
            }
#ifdef UN_COPROC_XTENSA_ASM
            (void)un_asm_apu_scale_mix(o, NULL, m, gain | (1u << 16));
            for (k = m; k < n; k++) o[k] = 0;
#else
            for (k = 0u; k < m; k++) o[k] = (int16_t)(((int32_t)o[k] * (int32_t)gain) >> 8);
            for (; k < n; k++) o[k] = 0;
#endif
        }
        /* envelope and level drive the modulated voices, too */
        v->last_out = o[n - 1u];
        if (r != APU_NONE && (r & APU_TRIG)) {
#ifdef UN_COPROC_XTENSA_ASM
            uint32_t wh[2];
            un_asm_apu_wraps_block(p0, v->phase_inc, inc, (sync & 0xFFFFu) | (n << 16), wh);
            wrap[r & 7u] = wh[0]; half[r & 7u] = wh[1];
#else
            uint32_t p = p0, wb, hb;
            x = apu_wraps(v, p0); wb = x & 1u; hb = x >> 16;
            for (k = 0u; k < n; k++) {
                if (sync >> k & 1u) p = 0u;
                p += inc[k];
                x = apu_wraps(v, p); wb |= (x & 1u) << (k + 1u); hb |= (x >> 16) << (k + 1u);
            }
            wrap[r & 7u] = wb; half[r & 7u] = hb;
#endif
        }
        if (!v->mute_out)
            apu_to_bus(a, mx, o, n, v->pan, filt, i < 32u && (a->echo_mask >> i & 1u));
    }
}

/* One channel of the mix: level, curve, filter, dry part, echo, limits. In place in bus[ch]. */
static void apu_finish(coproc_ctx_t *ctx, apu_mix_t *mx, uint32_t ch, const int32_t *wet, uint32_t n) {
    coproc_apu_state_t *a = ctx->apu;
    coproc_apu_filt_t *z = &a->filt[ch];
    int32_t *out = mx->bus[ch], *dry = mx->bus[2u + ch];
    uint16_t lsz = 0u;
    const uint8_t *lut = (a->flags & COPROC_APU_FLAG_USE_LUT) ? slot_ptr(ctx, a->lut_slot, &lsz) : NULL;
    if (lsz < 256u) lut = NULL;
    if (APU_BLK == 1u) n = 1u;
#ifdef UN_COPROC_XTENSA_ASM
    const void *ptrs[3] = { dry, wet, lut };
    un_asm_apu_finish(out, ptrs, z, a, n | (APU_NEW ? 0x100u : 0u));
#else
    int32_t mv = (int32_t)a->master_vol;
    uint8_t fm = a->filt_mode;
    for (uint32_t k = 0u; k < n; k++) {
        int32_t m = (out[k] * mv) >> 8;
        if (lut) { /* e.g. the NES's nonlinear mixer, or soft limiting */
            int32_t ix = (m >> 8) + 128;
            m = ((int32_t)lut[ix < 0 ? 0 : ix > 255 ? 255 : ix] - 128) * 256;
        }
        if (fm == COPROC_APU_FILT_LP1 || fm == COPROC_APU_FILT_LP1_HP1) {
            z->lp += ((m - z->lp) * (int32_t)(a->lp_alpha ? a->lp_alpha : 128u)) >> 8;
            m = z->lp;
        }
        if (fm == COPROC_APU_FILT_HP1 || fm == COPROC_APU_FILT_LP1_HP1) {
            int32_t y = m - z->hp_x + ((z->hp_y * (int32_t)(a->hp_alpha ? a->hp_alpha : 250u)) >> 8);
            z->hp_x = m; z->hp_y = y; m = y;
        }
        if (APU_NEW && fm == COPROC_APU_FILT_SVF2) { /* trapezoidal state-variable filter on a quarter of the level */
            int32_t a1 = a->svf_c[0], a2 = a->svf_c[1], a3 = a->svf_c[2], x = m, y = z->svf_lp, v3, v1, v2;
            x = (x > 131071 ? 131071 : x < -131072 ? -131072 : x) >> 2;
            v3 = x - z->svf_bp;
            v3 = v3 > 65535 ? 65535 : v3 < -65535 ? -65535 : v3;
            v1 = (a1 * (y >> 1) + a2 * (v3 >> 1)) >> 14;
            v2 = z->svf_bp + ((a2 * (y >> 1) + a3 * (v3 >> 1)) >> 14);
            y = 2 * v1 - y; z->svf_lp = y > 65535 ? 65535 : y < -65535 ? -65535 : y;
            y = 2 * v2 - z->svf_bp; z->svf_bp = y > 65535 ? 65535 : y < -65535 ? -65535 : y;
            m = 0;
            if (a->svf_mix & 1u) m += v2;
            if (a->svf_mix & 2u) m += v1;
            if (a->svf_mix & 4u) m += x - (((int32_t)a->svf_c[3] * (v1 >> 1)) >> 13) - v2;
            m *= 4;
        } else if (fm >= COPROC_APU_FILT_SVF_LP && fm <= COPROC_APU_FILT_SVF_HP) {
            int32_t f = (int32_t)(a->svf_f ? a->svf_f : 64u), q = (int32_t)(a->svf_q ? a->svf_q : 200u);
            int32_t hp = m - z->svf_lp - ((q * z->svf_bp) >> 8);
            z->svf_bp += (f * hp) >> 8;
            z->svf_lp += (f * z->svf_bp) >> 8;
            m = fm == COPROC_APU_FILT_SVF_LP ? z->svf_lp : fm == COPROC_APU_FILT_SVF_BP ? z->svf_bp : hp;
        }
        m += (dry[k] * mv) >> 8;
        if (wet) m += wet[k];
        if (a->flags & COPROC_APU_FLAG_SOFT_CLIP) {
            if (m > 24576) m = 24576 + ((m - 24576) >> 2);
            else if (m < -24576) m = -24576 + ((m + 24576) >> 2);
        }
        out[k] = apu_clamp_s16(m);
    }
#endif
}

/* The echo line: its input on bus 4 becomes what to add. */
static void apu_echo(coproc_apu_state_t *a, int32_t *e, uint32_t n) {
#ifdef UN_COPROC_XTENSA_ASM
    un_asm_apu_echo(&a->echo_buf, e, n, a->master_vol);
#else
    for (uint32_t k = 0u; k < n; k++) {
        uint8_t step = 1u;
        if (a->echo_flags & COPROC_APU_ECHO_HALF_RATE) step = a->echo_div ^= 1u;
        if (step) {
            int32_t tap = (int32_t)a->echo_buf[a->echo_pos] * 256;
            a->echo_lp += ((tap - a->echo_lp) * (int32_t)(a->echo_damp ? a->echo_damp : 128u)) >> 8;
            int32_t nxt = ((e[k] * (int32_t)a->master_vol) >> 8) + ((a->echo_lp * (int32_t)a->echo_feedback) >> 8);
            nxt /= 256;
            a->echo_buf[a->echo_pos] = (int8_t)(nxt < -128 ? -128 : nxt > 127 ? 127 : nxt);
            if (++a->echo_pos >= a->echo_len) a->echo_pos = 0u;
            a->echo_last = a->echo_lp;
        }
        e[k] = (a->echo_last * (int32_t)a->echo_wet) >> 8;
    }
#endif
}

/* Render up to 'want' (<= APU_BLK) output samples, left and right; returns how many. */
static uint32_t apu_render_block(coproc_ctx_t *ctx, int16_t (*out)[APU_BLK], uint32_t want, uint8_t rflags) {
    coproc_apu_state_t *a = ctx->apu;
    apu_mix_t mix, *mx = &mix;
    int32_t suml = 0, sumr = 0;
    uint16_t per[APU_BLK]; /* synth samples in each output sample */
    coproc_apu_pin_t *pin = a->pin && (a->pin->flags & COPROC_APU_PIN_ENABLE) ? a->pin : NULL;
    coproc_apu_stream_t *st = a->stream && (a->stream->flags & COPROC_APU_STREAM_ENABLE) ? a->stream : NULL;
    int echo = a->echo_buf && a->echo_len && (a->echo_flags & COPROC_APU_ECHO_ENABLE);
    uint32_t stereo = a->flags & COPROC_APU_FLAG_STEREO, outs = 0u, frames = 0u, done = 0u, left = 0u, cur = 0u;
    if (APU_BLK == 1u) want = 1u;
    int16_t pv = 0, sv = 0;
    while (outs < want) { /* whole output samples; the first may take more than a block */
        uint32_t acc = a->resample_acc + a->synth_rate, c = 0u;
        while (acc >= a->out_rate) { acc -= a->out_rate; c++; }
        if (APU_BLK > 1u && outs && frames + c > APU_BLK) break;
        a->resample_acc = acc;
        frames += c;
        per[outs++] = (uint16_t)c;
    }
    for (uint32_t in = 0u, inleft = 0u; done < frames; ) {
        uint32_t n = 1u, max = frames - done, k;
        if (max > APU_BLK) max = APU_BLK;
        if (APU_SERIAL(a)) max = 1u;
        a->tick_acc += a->tick_hz;
        while (a->tick_acc >= a->synth_rate) { a->tick_acc -= a->synth_rate; apu_tick_voices(a); }
        while (n < max && a->tick_acc + a->tick_hz < a->synth_rate) { a->tick_acc += a->tick_hz; n++; }
        memset(mx->bus, 0, sizeof(mx->bus));
        if (pin || st) for (k = 0u; k < n; k++) {
            if (!inleft) { /* one value of each per output sample */
                inleft = per[in++];
                if (pin) {
                    if (pin->count) {
                        pin->last_sample = pin->ring[pin->rd];
                        pin->rd = (uint16_t)((pin->rd + 1u) & (COPROC_APU_PIN_RING_CAP - 1u));
                        pin->count--;
                    }
                    pv = (int16_t)(((int32_t)pin->last_sample * (int32_t)pin->vol) >> 8);
                }
                if (st) {
                    apu_stream_step_sample(st);
                    if (rflags & COPROC_APU_RENDER_DECIM2) {
                        int32_t s0 = st->last_sample;
                        apu_stream_step_sample(st);
                        st->last_sample = (int16_t)((s0 + (int32_t)st->last_sample) >> 1);
                    }
                    sv = apu_clamp_s16(((int32_t)st->last_sample * (int32_t)st->vol) >> 7);
                }
            }
            inleft--;
            APU_REC(a, 0)[k] = pv; APU_REC(a, 1)[k] = sv; /* no voice needs them yet */
        }
        if (pin) apu_to_bus(a, mx, APU_REC(a, 0), n, pin->pan, pin->flags & COPROC_APU_PIN_FILT_EN, pin->flags & COPROC_APU_PIN_ECHO_EN);
        if (st) apu_to_bus(a, mx, APU_REC(a, 1), n, 0, st->flags & COPROC_APU_STREAM_FILT_EN, st->flags & COPROC_APU_STREAM_ECHO_EN);
        apu_render_voices(ctx, mx, n);
        if (echo) apu_echo(a, mx->bus[4], n);
        apu_finish(ctx, mx, 0u, echo ? mx->bus[4] : NULL, n);
        if (stereo) apu_finish(ctx, mx, 1u, echo ? mx->bus[4] : NULL, n);
        else a->filt[1] = a->filt[0];
        for (k = 0u; k < n; k++) {
            if (!left) left = per[cur];
            suml += mx->bus[0][k];
            sumr += mx->bus[stereo ? 1 : 0][k];
            if (!--left) {
                int32_t c = (int32_t)per[cur];
                if (c == 2) { suml /= 2; sumr /= 2; } else if (c > 2) { suml /= c; sumr /= c; }
                out[0][cur] = (int16_t)suml; out[1][cur++] = (int16_t)sumr;
                suml = sumr = 0;
            }
        }
        done += n;
    }
    return outs;
}

static int32_t apu_s8(int32_t x) {
    x >>= 8;
    return x < -128 ? -128 : x > 127 ? 127 : x;
}

static uint8_t apu_render_encode_ex(coproc_ctx_t *ctx, uint16_t count, uint8_t fmt,
                                    uint8_t apu_flags, uint8_t *dst,
                                    const uint8_t *vbuf, uint16_t vlen,
                                    int v_is_ima4, int v_duck) {
    coproc_apu_state_t *a = ctx->apu;

    if (a->pin && (a->pin->flags & COPROC_APU_PIN_ENABLE)) {
        if ((a->pin->flags & COPROC_APU_PIN_AUTO_CPU_CYC) && ctx->cpu_ext) {
            apu_pin_advance(a->pin, a->out_rate, ctx->cpu_ext->total_cycles);
        }
        uint16_t max_keep = (uint16_t)(count + 8u);
        if (max_keep < COPROC_APU_PIN_RING_CAP && a->pin->count > max_keep) {
            uint16_t drop = (uint16_t)(a->pin->count - max_keep);
            a->pin->rd = (uint16_t)((a->pin->rd + drop) & (COPROC_APU_PIN_RING_CAP - 1u));
            a->pin->count = (uint16_t)(a->pin->count - drop);
        }
    }

    if (a->stream && (a->stream->flags & COPROC_APU_STREAM_ENABLE)) {
        coproc_apu_stream_t *s = a->stream;
        if ((s->flags & COPROC_APU_STREAM_AUTO_FB) && s->stream_id && ctx->plat.umx_io_fn &&
            ++s->fb_tick >= 12u) {
            s->fb_tick = 0u;
            coproc_cmd_umx_io_t ucmd = { COPROC_UMX_OP_SEND, s->stream_id, 1u, 0u };
            coproc_rsp_umx_io_t ursp;
            uint16_t ulen = 0u;
            uint8_t fb[3] = { 'B', (uint8_t)(s->fill & 0xFFu), (uint8_t)(s->fill >> 8) };
            (void)ctx->plat.umx_io_fn(ctx->plat.user, &ucmd, fb, 3u, &ursp, NULL, 0u, &ulen);
        }
    }

    uint16_t v_total = (vbuf && vlen) ? (v_is_ima4 ? (uint16_t)(vlen * 2u) : vlen) : 0u;
    uint16_t v_cur_idx = 0u;
    int16_t  v_s0 = 0, v_s1 = 0;
    if (v_total > 0u) {
        v_s0 = apu_premix_fetch(a, vbuf, vlen, v_is_ima4, 0u);
        v_s1 = (v_total > 1u) ? apu_premix_fetch(a, vbuf, vlen, v_is_ima4, 1u) : v_s0;
    }

    uint8_t pending_nib = 0u, last_u8 = 128u;
    int16_t brr_blk[16];
    uint8_t brr_pos = 0u;
    uint16_t brr_out = 0u;
    int8_t  brr4_blk[16];
    int8_t  brr4_last = 0;
    int16_t pcm[2][APU_BLK]; /* rendered ahead */
    uint32_t bn = 0u, bp = 0u;
    apu_make_plan(a);
    for (uint16_t i = 0u; i < count; i++) {
        if (bp == bn) { /* the next few samples, up to the next timed op or music row */
            uint32_t want = (uint32_t)count - i, d = 0u;
            int again = 0;
            while (APU_NEW && a->evq_rd != a->evq_wr && rd_u16(a->evq + a->evq_rd) <= i) { apu_evq_pop(ctx); again = 1; }
            if (a->mod && a->mod->playing) {
                if (a->mod->tick_rem <= 0) {
                    apu_mod_step_tick(ctx);
                    a->mod->tick_rem += (int32_t)(a->out_rate * 5u);
                    again = 1;
                }
                d = 2u * (uint32_t)a->mod->bpm;
            }
            if (again) apu_make_plan(a);
            if (want > APU_BLK) want = APU_BLK;
            if (APU_NEW && a->evq_rd != a->evq_wr && (uint32_t)rd_u16(a->evq + a->evq_rd) - i < want) want = (uint32_t)rd_u16(a->evq + a->evq_rd) - i;
            if (d) for (uint32_t k = 1u; k < want; k++) if (a->mod->tick_rem <= (int32_t)(k * d)) want = k;
            bn = apu_render_block(ctx, pcm, want, apu_flags);
            if (d) a->mod->tick_rem -= (int32_t)(bn * d);
            bp = 0u;
        }
        int32_t acc_l = pcm[0][bp], acc_r = pcm[1][bp++];
        if (v_duck) { acc_l >>= 1; acc_r >>= 1; }
        if (v_total > 0u) {
            uint32_t pos_q8 = (((uint32_t)i * (uint32_t)v_total) << 8) / (uint32_t)count;
            uint16_t want = (uint16_t)(pos_q8 >> 8);
            uint8_t  frac = (uint8_t)(pos_q8 & 0xFFu);
            while (v_cur_idx < want && (uint16_t)(v_cur_idx + 1u) < v_total) {
                v_cur_idx++;
                v_s0 = v_s1;
                v_s1 = ((uint16_t)(v_cur_idx + 1u) < v_total)
                     ? apu_premix_fetch(a, vbuf, vlen, v_is_ima4, (uint16_t)(v_cur_idx + 1u))
                     : v_s0;
            }
            int32_t vs = (int32_t)v_s0 + ((((int32_t)v_s1 - (int32_t)v_s0) * (int32_t)frac) >> 8);
            acc_l += vs;
            acc_r += vs;
        }
        int32_t mono = (acc_l + acc_r) >> 1;
        int32_t s8m = apu_s8(mono);
        uint8_t mid = (fmt == COPROC_APU_OUT_MONO_U8 || fmt == COPROC_APU_OUT_STEREO_U8) ? 128u : 0u;

        if (fmt == COPROC_APU_OUT_MONO_U8 || fmt == COPROC_APU_OUT_MONO_S8) {
            dst[i] = (uint8_t)(s8m + mid);
        } else if (fmt == COPROC_APU_OUT_STEREO_U8 || fmt == COPROC_APU_OUT_STEREO_S8) {
            dst[i * 2u] = (uint8_t)(apu_s8(acc_l) + mid);
            dst[i * 2u + 1u] = (uint8_t)(apu_s8(acc_r) + mid);
        } else if (fmt == COPROC_APU_OUT_MONO_ADPCM4_FAST16) {
            last_u8 = (uint8_t)(s8m + 128);
            uint8_t sym = apu_enc_adpcm4_fast16_sym(a, last_u8);
            if ((i & 1u) == 0u) pending_nib = sym;
            else dst[i >> 1] = (uint8_t)(pending_nib | (sym << 4));
        } else if (fmt == COPROC_APU_OUT_MONO_ADPCM2_FAST16) {
            last_u8 = (uint8_t)(s8m + 128);
            uint8_t sym = apu_enc_adpcm2_fast16_sym(a, last_u8);
            uint8_t sh = (uint8_t)((i & 3u) << 1);
            if (sh == 0u) pending_nib = sym;
            else pending_nib = (uint8_t)(pending_nib | (sym << sh));
            if (sh == 6u || i + 1u == count) dst[i >> 2] = pending_nib;
        } else if (fmt == COPROC_APU_OUT_MONO_BRR4_8) {
            int32_t m16 = mono;
            if (m16 < -32768) m16 = -32768; else if (m16 > 32767) m16 = 32767;
            brr_blk[brr_pos++] = (int16_t)m16;
            if (brr_pos == 16u) {
                apu_enc_brr4_8_block(a, brr_blk, dst + brr_out);
                brr_out = (uint16_t)(brr_out + 9u);
                brr_pos = 0u;
            }
        } else if (fmt == COPROC_APU_OUT_MONO_BRR4) {
            brr4_last = (int8_t)s8m;
            brr4_blk[i & 15u] = brr4_last;
            if ((i & 15u) == 15u) {
                apu_enc_brr4_f01_block(brr4_blk, &a->brr4_s1, dst + (uint32_t)(i >> 4) * 9u);
            }
        }
    }
    if (APU_NEW) for (uint16_t e = a->evq_rd; e != a->evq_wr; e = (uint16_t)(e + 4u + rd_u16(a->evq + e + 2))) {
        uint16_t at = rd_u16(a->evq + e);
        at = at > count ? (uint16_t)(at - count) : 0u;
        a->evq[e] = (uint8_t)at; a->evq[e + 1u] = (uint8_t)(at >> 8);
    }
    if (v_total > 0u && v_is_ima4) {
        /* Drain any trailing IMA4 sample so predictor tracks end of frame accurately. */
        while ((uint16_t)(v_cur_idx + 2u) < v_total) {
            v_cur_idx++;
            (void)apu_premix_fetch(a, vbuf, vlen, 1, (uint16_t)(v_cur_idx + 1u));
        }
    }
    if (fmt == COPROC_APU_OUT_MONO_ADPCM4_FAST16 && (count & 1u)) {
        uint8_t sym = apu_enc_adpcm4_fast16_sym(a, last_u8);
        dst[count >> 1] = (uint8_t)(pending_nib | (sym << 4));
    } else if (fmt == COPROC_APU_OUT_MONO_BRR4_8 && brr_pos > 0u) {
        int16_t pad = brr_blk[brr_pos - 1u];
        while (brr_pos < 16u) brr_blk[brr_pos++] = pad;
        apu_enc_brr4_8_block(a, brr_blk, dst + brr_out);
    } else if (fmt == COPROC_APU_OUT_MONO_BRR4 && (count & 15u) != 0u) {
        for (uint16_t k = (count & 15u); k < 16u; k++) brr4_blk[k] = brr4_last;
        apu_enc_brr4_f01_block(brr4_blk, &a->brr4_s1, dst + (uint32_t)(count >> 4) * 9u);
    }

    uint8_t amask = 0u;
    for (uint8_t i = 0u; i < a->num_voices && i < 8u; i++) {
        if (a->voices[i].active) amask |= (uint8_t)(1u << i);
    }
#ifdef COPROC_MODEL_CYCLES
    {
        uint32_t per_sm = COPROC_CYC_APU_BASE_PER_SM;
        for (uint8_t vi = 0u; vi < a->num_voices; vi++) {
            const coproc_apu_voice_t *v = &a->voices[vi];
            if (!v->active || v->src_mode == COPROC_APU_SRC_OFF) continue;
            uint32_t vc = COPROC_CYC_APU_V_PULSE_SM;
            switch (v->src_mode) {
                case COPROC_APU_SRC_SINE:          vc = COPROC_CYC_APU_V_SINE_SM; break;
                case COPROC_APU_SRC_PULSE:         vc = (v->interp == COPROC_APU_INTERP_BLEP) ? COPROC_CYC_APU_V_PBLEP_SM : COPROC_CYC_APU_V_PULSE_SM; break;
                case COPROC_APU_SRC_TRI_SAW:       vc = (v->interp == COPROC_APU_INTERP_BLEP) ? COPROC_CYC_APU_V_SBLEP_SM : COPROC_CYC_APU_V_TRI_SM; break;
                case COPROC_APU_SRC_LFSR:          vc = COPROC_CYC_APU_V_LFSR_SM; break;
                case COPROC_APU_SRC_SID_COMBO:     vc = COPROC_CYC_APU_V_SID_SM; break;
                case COPROC_APU_SRC_PCM8:
                case COPROC_APU_SRC_WAVE:
                    vc = (v->interp == COPROC_APU_INTERP_GAUSS4) ? COPROC_CYC_APU_V_PCM8_G4_SM
                       : (v->interp == COPROC_APU_INTERP_LINEAR) ? COPROC_CYC_APU_V_PCM8_LIN_SM
                       : COPROC_CYC_APU_V_PCM8_NN_SM;
                    break;
                case COPROC_APU_SRC_BRR4:          vc = COPROC_CYC_APU_V_BRR4_G4_SM; break;
                case COPROC_APU_SRC_ADPCM1_PREC:
                case COPROC_APU_SRC_ADPCM2_PREC:
                case COPROC_APU_SRC_ADPCM4_PREC:
                case COPROC_APU_SRC_ADPCM4_TAB:    vc = COPROC_CYC_APU_V_PREC_SM; break;
                case COPROC_APU_SRC_ADPCM4_FAST16: vc = COPROC_CYC_APU_V_FAST16_SM; break;
                default: break;
            }
            if (v->mod_src != 0xFFu && v->mod_depth) vc += COPROC_CYC_APU_V_FM_EXTRA_SM;
            per_sm += vc;
        }
        if (a->echo_buf) per_sm += COPROC_CYC_APU_ECHO_PER_SM;
        if (a->filt_mode == COPROC_APU_FILT_SVF2) per_sm += COPROC_CYC_APU_SVF2_PER_SM;
        else if (a->filt_mode != COPROC_APU_FILT_OFF) per_sm += COPROC_CYC_APU_FILT1_PER_SM;
        if (fmt == COPROC_APU_OUT_MONO_ADPCM4_FAST16) per_sm += COPROC_CYC_APU_ENC_FAST16_4_SM;
        else if (fmt == COPROC_APU_OUT_MONO_ADPCM2_FAST16) per_sm += COPROC_CYC_APU_ENC_FAST16_2_SM;
        else if (fmt == COPROC_APU_OUT_MONO_BRR4) per_sm += COPROC_CYC_APU_ENC_BRR4_4_SM;
        else if (fmt == COPROC_APU_OUT_MONO_BRR4_8) per_sm += COPROC_CYC_APU_ENC_BRR4_8_SM;
        COPROC_ADD_CYC(ctx, (uint32_t)count * per_sm);
    }
#endif
    if (a->stream && (a->stream->flags & COPROC_APU_STREAM_ENABLE) && a->stream->started) {
        amask |= 0x80u;
    }
    return amask;
}

static uint8_t apu_render_encode(coproc_ctx_t *ctx, uint16_t count, uint8_t fmt,
                                 uint8_t apu_flags, uint8_t *dst) {
    return apu_render_encode_ex(ctx, count, fmt, apu_flags, dst, NULL, 0u, 0, 0);
}

static uint8_t apu_render_into(coproc_ctx_t *ctx, uint16_t req_samples, uint8_t req_fmt,
                               uint8_t rflags, uint8_t *dst, uint16_t dst_cap,
                               uint16_t *out_samples, uint8_t *out_fmt,
                               uint16_t *out_bytes, uint8_t *out_amask) {
    coproc_apu_state_t *a = ctx->apu;
    if (!a) return COPROC_ERR_ARENA_OOM;
    uint8_t fmt = (req_fmt == 0xFFu) ? a->out_fmt : req_fmt;
    uint16_t count = req_samples ? req_samples : (uint16_t)(a->out_rate / 60u);
    if (count == 0u) count = 262u;
    uint32_t data_bytes = 0u;
    if (fmt == COPROC_APU_OUT_MONO_U8 || fmt == COPROC_APU_OUT_MONO_S8) data_bytes = count;
    else if (fmt == COPROC_APU_OUT_MONO_ADPCM4_FAST16) data_bytes = (uint32_t)(count + 1u) / 2u;
    else if (fmt == COPROC_APU_OUT_MONO_ADPCM2_FAST16) data_bytes = (uint32_t)(count + 3u) / 4u;
    else if (fmt == COPROC_APU_OUT_MONO_BRR4_8 || fmt == COPROC_APU_OUT_MONO_BRR4) data_bytes = ((uint32_t)(count + 15u) >> 4) * 9u;
    else if (fmt == COPROC_APU_OUT_STEREO_U8 || fmt == COPROC_APU_OUT_STEREO_S8) data_bytes = (uint32_t)count * 2u;
    else if (fmt != COPROC_APU_OUT_NONE) return COPROC_ERR_BAD_OPCODE;
    if (data_bytes > dst_cap) return COPROC_ERR_BAD_LENGTH;
    apu_run_vm_tick_if_set(ctx, rflags);
    uint8_t amask = apu_render_encode(ctx, count, fmt, rflags, dst);
    if (out_samples) *out_samples = count;
    if (out_fmt) *out_fmt = fmt;
    if (out_bytes) *out_bytes = (uint16_t)data_bytes;
    if (out_amask) *out_amask = amask;
    return 0u;
}

static void cmd_apu_render(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (!ctx->apu) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
    if (hdr->length < sizeof(coproc_cmd_apu_render_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_apu_render_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint16_t max_d = (uint16_t)(COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_apu_pcm_t));
    uint8_t *out = ensure_scratch(ctx, COPROC_MAX_PAYLOAD);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, cmd.sample_count); return; }
    uint16_t count = 0u, data_bytes = 0u;
    uint8_t fmt = 0u, amask = 0u;
    uint8_t err = apu_render_into(ctx, cmd.sample_count, cmd.out_fmt, cmd.flags,
                                  out + sizeof(coproc_rsp_apu_pcm_t), max_d,
                                  &count, &fmt, &data_bytes, &amask);
    if (err) {
        send_err_hdr(fn, ctx->plat.user, hdr, err,
                     (err == COPROC_ERR_BAD_OPCODE) ? cmd.out_fmt : cmd.sample_count);
        return;
    }
    coproc_rsp_apu_pcm_t rsp = { count, fmt, amask };
    memcpy(out, &rsp, sizeof(rsp));
    fn(ctx->plat.user, COPROC_RSP_APU_PCM, hdr->seq, out,
       (uint16_t)(sizeof(rsp) + data_bytes));
}

static void cmd_voice_apu_tick(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                               const uint8_t *p, coproc_send_fn_t fn) {
    if (!ctx->apu) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
    if (hdr->length < sizeof(coproc_cmd_voice_apu_tick_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_voice_apu_tick_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint16_t voice_tx_len = (uint16_t)(hdr->length - sizeof(cmd));
    if (voice_tx_len > COPROC_VOICE_MAX_DATA) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, voice_tx_len); return;
    }
    coproc_apu_state_t *a = ctx->apu;
    uint8_t fmt = (cmd.out_fmt == 0xFFu) ? a->out_fmt : cmd.out_fmt;
    uint16_t count = cmd.sample_count ? cmd.sample_count : (uint16_t)(a->out_rate / 60u);
    if (count == 0u) count = 262u;

    uint32_t data_bytes = 0;
    if (fmt == COPROC_APU_OUT_MONO_U8 || fmt == COPROC_APU_OUT_MONO_S8) data_bytes = count;
    else if (fmt == COPROC_APU_OUT_MONO_ADPCM4_FAST16) data_bytes = (uint32_t)(count + 1u) / 2u;
    else if (fmt == COPROC_APU_OUT_MONO_ADPCM2_FAST16) data_bytes = (uint32_t)(count + 3u) / 4u;
    else if (fmt == COPROC_APU_OUT_MONO_BRR4_8 || fmt == COPROC_APU_OUT_MONO_BRR4) data_bytes = ((uint32_t)(count + 15u) >> 4) * 9u;
    else if (fmt == COPROC_APU_OUT_STEREO_U8 || fmt == COPROC_APU_OUT_STEREO_S8) data_bytes = (uint32_t)count * 2u;
    else if (fmt != COPROC_APU_OUT_NONE) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_OPCODE, fmt); return; }

    int do_premix = (cmd.voice_flags & COPROC_VA_FLAG_PREMIX) != 0;
    uint16_t max_vrx = ((cmd.voice_flags & COPROC_VA_FLAG_SKIP_VOICE) || !ctx->plat.voice_io_fn)
                     ? 0u : (uint16_t)COPROC_VOICE_MAX_DATA;
    uint16_t wire_vrx_max = do_premix ? 0u : max_vrx;
    if (sizeof(coproc_rsp_voice_apu_t) + wire_vrx_max + data_bytes > COPROC_MAX_PAYLOAD) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, count); return;
    }

    apu_run_vm_tick_if_set(ctx, cmd.apu_flags);

    uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_voice_apu_t) + wire_vrx_max + data_bytes);
    if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, count); return; }

    uint8_t v_status = 0, v_talkers = 0, v_rx_len = 0;
    uint8_t premix_buf[2u + COPROC_VOICE_MAX_DATA];
    if (max_vrx) {
        uint8_t vtx[sizeof(coproc_cmd_voice_tick_t) + COPROC_VOICE_MAX_DATA];
        vtx[0] = (uint8_t)(cmd.voice_flags & 0x0Fu);
        vtx[1] = cmd.voice_rx_want;
        if (voice_tx_len) memcpy(vtx + 2u, p + sizeof(cmd), voice_tx_len);
        uint8_t vrsp_op = COPROC_RSP_VOICE_TICK;
        uint16_t vout_len = 0;
        uint8_t *v_dst = do_premix ? premix_buf : (out + 6u);
        if (ctx->plat.voice_io_fn(ctx->plat.user, COPROC_CMD_VOICE_TICK,
                                  vtx, (uint16_t)(2u + voice_tx_len),
                                  &vrsp_op, v_dst,
                                  (uint16_t)(2u + COPROC_VOICE_MAX_DATA), &vout_len) == 0 &&
            vout_len >= 2u) {
            v_status = v_dst[0];
            v_talkers = v_dst[1];
            uint16_t rlen = (uint16_t)(vout_len - 2u);
            if (rlen > COPROC_VOICE_MAX_DATA) rlen = COPROC_VOICE_MAX_DATA;
            v_rx_len = (uint8_t)rlen;
        }
    }

    uint8_t wire_vrx = do_premix ? 0u : v_rx_len;
    uint8_t amask;
    if (do_premix) {
        if (v_status & 0x02u) { a->premix_pred = 0; a->premix_idx = 0u; }
        int v_ima4 = (cmd.voice_flags & COPROC_VA_FLAG_PREMIX_IMA4) != 0;
        int v_duck = ((cmd.voice_flags & COPROC_VA_FLAG_PREMIX_DUCK) != 0) && ((v_status & 0x08u) != 0);
        amask = apu_render_encode_ex(ctx, count, fmt, cmd.apu_flags,
                                     out + sizeof(coproc_rsp_voice_apu_t),
                                     v_rx_len ? (premix_buf + 2u) : NULL,
                                     v_rx_len, v_ima4, v_duck);
    } else {
        amask = apu_render_encode(ctx, count, fmt, cmd.apu_flags,
                                  out + sizeof(coproc_rsp_voice_apu_t) + wire_vrx);
    }
    coproc_rsp_voice_apu_t rsp;
    rsp.voice_status  = v_status;
    rsp.voice_talkers = v_talkers;
    rsp.voice_rx_len  = wire_vrx;
    rsp.apu_active    = amask;
    rsp.sample_count  = count;
    rsp.out_fmt       = fmt;
    rsp.reserved      = 0u;
    memcpy(out, &rsp, sizeof(rsp));
    fn(ctx->plat.user, COPROC_RSP_VOICE_APU, hdr->seq, out,
       (uint16_t)(sizeof(rsp) + wire_vrx + data_bytes));
}

static void cmd_apu_spatial(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                            const uint8_t *p, coproc_send_fn_t fn) {
    if (!ctx->apu) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
    if (hdr->length < sizeof(coproc_cmd_apu_spatial_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_apu_spatial_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t need = (uint32_t)sizeof(cmd) + (uint32_t)cmd.count * sizeof(coproc_apu_spatial_item_t);
    if (need > hdr->length) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return; }
    int32_t cy = cos_q14((uint16_t)cmd.yaw), sy = sin_q14((uint16_t)cmd.yaw);
    for (uint8_t i = 0; i < cmd.count; i++) {
        coproc_apu_spatial_item_t it;
        memcpy(&it, p + sizeof(cmd) + (size_t)i * sizeof(it), sizeof(it));
        if (it.voice >= ctx->apu->num_voices) continue;
        uint8_t vol = 0; int8_t pan = 0;
        (void)coproc_spatial_eval(cmd.lx, cmd.ly, cmd.lz, cy, sy,
                                  it.x, it.y, it.z, it.max_dist, it.base_vol,
                                  &vol, &pan, NULL);
        ctx->apu->voices[it.voice].vol = vol;
        ctx->apu->voices[it.voice].pan = pan;
    }
    if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
}

static void cmd_apu_mmio_bind(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                              const uint8_t *p, coproc_send_fn_t fn) {
    if (!ctx->apu) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
    if (hdr->length < sizeof(coproc_cmd_apu_mmio_bind_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_apu_mmio_bind_t mb; memcpy(&mb, p, sizeof(mb));
    if (mb.rule_count > COPROC_APU_MAX_MMIO_RULES ||
        hdr->length < sizeof(mb) + (size_t)mb.rule_count * sizeof(coproc_apu_mmio_rule_t)) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, mb.rule_count); return;
    }
    if (!mb.enabled || mb.rule_count == 0u) {
        ctx->mmio.apu_write = NULL;
        ctx->mmio.apu_ctx = NULL;
        ctx->apu->mmio_rule_count = 0;
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
        return;
    }
    if (!ctx->apu->mmio_rules) {
        ctx->apu->mmio_rules = (coproc_apu_mmio_rule_t *)cp_alloc(
            ctx, COPROC_APU_MAX_MMIO_RULES * sizeof(coproc_apu_mmio_rule_t));
        if (!ctx->apu->mmio_rules) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, 0); return; }
    }
    uint16_t lo = 0xFFFFu, hi = 0u;
    for (uint8_t i = 0; i < mb.rule_count; i++) {
        coproc_apu_mmio_rule_t r;
        memcpy(&r, p + sizeof(mb) + (size_t)i * sizeof(r), sizeof(r));
        ctx->apu->mmio_rules[i] = r;
        if (r.lo < lo) lo = r.lo;
        if (r.hi > hi) hi = r.hi;
    }
    ctx->apu->mmio_rule_count = mb.rule_count;
    ctx->apu->mmio_psg_latch = 0u;
    memset(ctx->apu->mmio_psg_tone, 0, sizeof(ctx->apu->mmio_psg_tone));
    memset(ctx->apu->mmio_psg_reg, 0, sizeof(ctx->apu->mmio_psg_reg));
    memset(ctx->apu->mmio_lohi_lo, 0, sizeof(ctx->apu->mmio_lohi_lo));
    ctx->mmio.apu_mmio_flags = mb.flags;
    ctx->mmio.apu_mmio_lo = lo;
    ctx->mmio.apu_mmio_hi = hi;
    ctx->mmio.apu_ctx = ctx;
    ctx->mmio.apu_write = apu_mmio_write_cb;
    if (!(hdr->flags & COPROC_FLAG_NO_ACK)) fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
}

/* =========================================================================
 * Generic Physics / Particle Batch, Procedural Gen & 2D Lightmap (0x18..0x1A)
 * ========================================================================= */
static uint32_t pg_xorshift32(uint32_t *st) {
    uint32_t x = *st ? *st : 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static int16_t phys_clamp16(int32_t v) {
    if (v < -32768) return -32768;
    if (v > 32767) return 32767;
    return (int16_t)v;
}

static int phys_grid_solid(const uint8_t *g, uint8_t gw, uint8_t gh,
                           int32_t px, int32_t py, uint8_t sh) {
    if (!g || gw == 0u || gh == 0u) return 0;
    int32_t tx = px >> sh, ty = py >> sh;
    if (tx < 0 || ty < 0 || tx >= (int32_t)gw || ty >= (int32_t)gh) return 1;
    return g[ty * (int32_t)gw + tx] != 0u;
}

static void cmd_phys_batch(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_phys_batch_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_phys_batch_t cmd; memcpy(&cmd, p, sizeof(cmd));
    uint32_t bbytes = (uint32_t)cmd.count * sizeof(coproc_phys_body_t);
    coproc_phys_body_t *bodies = NULL;
    uint8_t *scratch = NULL;
    if (cmd.slot == 0xFFu) {
        if (hdr->length < sizeof(cmd) + bbytes) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return;
        }
        uint32_t need = (uint32_t)sizeof(coproc_rsp_phys_result_t) +
                        ((cmd.flags & COPROC_PHYS_FLAG_RETURN_BODIES) ? bbytes : 0u);
        if (need > COPROC_MAX_PAYLOAD) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return;
        }
        scratch = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_phys_result_t) + bbytes);
        if (!scratch) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, cmd.count); return; }
        bodies = (coproc_phys_body_t *)(scratch + sizeof(coproc_rsp_phys_result_t));
        if (bbytes) memcpy(bodies, p + sizeof(cmd), bbytes);
    } else {
        uint16_t ssz = 0;
        uint8_t *sp = slot_ptr(ctx, cmd.slot, &ssz);
        if (!sp || ssz < bbytes) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.slot); return;
        }
        bodies = (coproc_phys_body_t *)sp;
        uint32_t need = (uint32_t)sizeof(coproc_rsp_phys_result_t) +
                        ((cmd.flags & COPROC_PHYS_FLAG_RETURN_BODIES) ? bbytes : 0u);
        if (need > COPROC_MAX_PAYLOAD) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.count); return;
        }
        scratch = ensure_scratch(ctx, need);
        if (!scratch) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, cmd.count); return; }
    }

    const uint8_t *grid = NULL;
    uint16_t gsz = 0;
    if (cmd.grid_slot != 0xFFu) {
        grid = slot_ptr(ctx, cmd.grid_slot, &gsz);
        if (!grid || gsz < (uint32_t)cmd.grid_w * cmd.grid_h) grid = NULL;
    }
    uint8_t sh = (cmd.tile_shift <= 12u) ? cmd.tile_shift : 8u;
    uint8_t steps = cmd.substeps ? cmd.substeps : 1u;
    int32_t max_px = (cmd.grid_w ? ((int32_t)cmd.grid_w << sh) : 0);
    int32_t max_py = (cmd.grid_h ? ((int32_t)cmd.grid_h << sh) : 0);

    uint16_t alive = 0, hits = 0;
    for (uint16_t i = 0; i < cmd.count; i++) {
        coproc_phys_body_t b;
        memcpy(&b, &bodies[i], sizeof(b));
        b.flags = (uint8_t)(b.flags & ~COPROC_PHYS_BODY_HIT);
        if (!(b.flags & COPROC_PHYS_BODY_ACTIVE)) {
            memcpy(&bodies[i], &b, sizeof(b));
            continue;
        }
        int32_t x = b.x, y = b.y, vx = b.vx, vy = b.vy;
        int hit = 0;
        for (uint8_t st = 0; st < steps; st++) {
            vx += cmd.gx;
            vy += cmd.gy;
            if (cmd.drag < 255u) {
                vx = (vx * (int32_t)cmd.drag) / 256;
                vy = (vy * (int32_t)cmd.drag) / 256;
            }
            int32_t nx = x + vx;
            int32_t ny = y + vy;
            if ((cmd.flags & COPROC_PHYS_FLAG_WRAP_BOUNDS) && max_px > 0 && max_py > 0) {
                while (nx < 0) nx += max_px;
                while (nx >= max_px) nx -= max_px;
                while (ny < 0) ny += max_py;
                while (ny >= max_py) ny -= max_py;
                x = nx; y = ny;
            } else if (grid) {
                int32_t rx = (vx >= 0) ? (int32_t)b.radius : -(int32_t)b.radius;
                int32_t ry = (vy >= 0) ? (int32_t)b.radius : -(int32_t)b.radius;
                if (phys_grid_solid(grid, cmd.grid_w, cmd.grid_h, nx + rx, y, sh)) {
                    vx = -((vx * (int32_t)cmd.bounce) / 256);
                    hit = 1;
                } else {
                    x = nx;
                }
                if (phys_grid_solid(grid, cmd.grid_w, cmd.grid_h, x, ny + ry, sh)) {
                    vy = -((vy * (int32_t)cmd.bounce) / 256);
                    hit = 1;
                } else {
                    y = ny;
                }
            } else {
                x = nx; y = ny;
            }
        }
        b.x = phys_clamp16(x);
        b.y = phys_clamp16(y);
        b.vx = phys_clamp16(vx);
        b.vy = phys_clamp16(vy);
        if (hit) {
            b.flags |= COPROC_PHYS_BODY_HIT;
            hits++;
            if (cmd.flags & COPROC_PHYS_FLAG_KILL_ON_HIT) b.flags &= (uint8_t)~COPROC_PHYS_BODY_ACTIVE;
        }
        if ((cmd.flags & COPROC_PHYS_FLAG_DEC_LIFE) && (b.flags & COPROC_PHYS_BODY_ACTIVE)) {
            if (b.life <= 1u) { b.life = 0u; b.flags &= (uint8_t)~COPROC_PHYS_BODY_ACTIVE; }
            else b.life--;
        }
        if (b.flags & COPROC_PHYS_BODY_ACTIVE) alive++;
        memcpy(&bodies[i], &b, sizeof(b));
    }

    coproc_rsp_phys_result_t rsp = { alive, hits };
    memcpy(scratch, &rsp, sizeof(rsp));
    uint16_t rlen = (uint16_t)sizeof(rsp);
    if (cmd.flags & COPROC_PHYS_FLAG_RETURN_BODIES) {
        if (cmd.slot != 0xFFu && bbytes) memcpy(scratch + sizeof(rsp), bodies, bbytes);
        rlen = (uint16_t)(rlen + bbytes);
    }
    fn(ctx->plat.user, COPROC_RSP_PHYS_RESULT, hdr->seq, scratch, rlen);
}

static void cmd_proc_gen(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_proc_gen_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_proc_gen_t c; memcpy(&c, p, sizeof(c));
    uint32_t total = (uint32_t)c.width * (uint32_t)c.height;
    if (c.width == 0u || c.height == 0u || total > 16384u) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, (uint16_t)total); return;
    }
    uint8_t *dst = NULL;
    if (c.dst_slot == 0xFFu) {
        if (total > COPROC_MAX_PAYLOAD) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, (uint16_t)total); return;
        }
        dst = ensure_scratch(ctx, total);
    } else {
        dst = slot_alloc(ctx, c.dst_slot, COPROC_BUF_RAW, (uint16_t)total);
    }
    if (!dst) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)total); return; }

    uint32_t rng = c.seed ? c.seed : 0x12345678u;
    uint32_t w = c.width, h = c.height;

    if (c.mode == COPROC_PROC_FBM_NOISE) {
        uint8_t oct = c.param0 ? c.param0 : 3u;
        if (oct > 4u) oct = 4u;
        uint8_t sh = (c.param1 <= 6u) ? c.param1 : 3u;
        int16_t ox = (int16_t)(pg_xorshift32(&rng) & 0x3FFu);
        int16_t oy = (int16_t)(pg_xorshift32(&rng) & 0x3FFu);
        for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
                uint32_t acc = 0, wsum = 0, amp = 128u;
                for (uint8_t o = 0; o < oct; o++) {
                    int16_t nx = (int16_t)(ox + ((int32_t)x << (sh + o)));
                    int16_t ny = (int16_t)(oy + ((int32_t)y << (sh + o)));
                    acc += ((uint32_t)(noise2d_q8(nx, ny) >> 8)) * amp;
                    wsum += amp;
                    amp >>= 1;
                }
                dst[y * w + x] = (uint8_t)(wsum ? (acc / wsum) : 0u);
            }
        }
    } else if (c.mode == COPROC_PROC_VORONOI) {
        uint8_t ns = c.param0 ? c.param0 : 8u;
        if (ns < 2u) ns = 2u;
        if (ns > 32u) ns = 32u;
        uint8_t sx[32], sy[32];
        for (uint8_t k = 0; k < ns; k++) {
            sx[k] = (uint8_t)(pg_xorshift32(&rng) % w);
            sy[k] = (uint8_t)(pg_xorshift32(&rng) % h);
        }
        for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
                uint32_t best = 0xFFFFFFFFu;
                uint8_t best_id = 0;
                for (uint8_t k = 0; k < ns; k++) {
                    int32_t dx = (int32_t)x - sx[k], dy = (int32_t)y - sy[k];
                    uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
                    if (d2 < best) { best = d2; best_id = k; }
                }
                if (c.param1) {
                    uint32_t d = isqrt32(best) * 8u;
                    dst[y * w + x] = (uint8_t)(d > 255u ? 255u : d);
                } else {
                    dst[y * w + x] = best_id;
                }
            }
        }
    } else if (c.mode == COPROC_PROC_CAVE_CA) {
        uint8_t fill = c.param0 ? c.param0 : 45u;
        if (fill > 99u) fill = 99u;
        uint8_t iters = c.param1 ? c.param1 : 4u;
        if (iters > 8u) iters = 8u;
        uint8_t *tmp = (uint8_t *)cp_alloc(ctx, total);
        if (!tmp) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)total); return; }
        for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
                uint8_t wall = (x == 0u || y == 0u || x == w - 1u || y == h - 1u)
                               ? 1u : ((pg_xorshift32(&rng) % 100u) < fill ? 1u : 0u);
                dst[y * w + x] = wall;
            }
        }
        for (uint8_t it = 0; it < iters; it++) {
            for (uint32_t y = 0; y < h; y++) {
                for (uint32_t x = 0; x < w; x++) {
                    if (x == 0u || y == 0u || x == w - 1u || y == h - 1u) {
                        tmp[y * w + x] = 1u;
                        continue;
                    }
                    uint8_t cnt = 0;
                    for (int dy = -1; dy <= 1; dy++) {
                        for (int dx = -1; dx <= 1; dx++) {
                            if (dx == 0 && dy == 0) continue;
                            cnt += dst[(y + (uint32_t)dy) * w + (x + (uint32_t)dx)] ? 1u : 0u;
                        }
                    }
                    tmp[y * w + x] = (dst[y * w + x] ? (cnt >= 4u) : (cnt >= 5u)) ? 1u : 0u;
                }
            }
            memcpy(dst, tmp, total);
        }
        cp_free(ctx, tmp);
    } else if (c.mode == COPROC_PROC_BSP_ROOMS) {
        uint8_t target = c.param0 ? c.param0 : 6u;
        if (target > 16u) target = 16u;
        uint8_t min_sz = (c.param1 >= 3u) ? c.param1 : 4u;
        memset(dst, 1u, total); /* 1 = wall, 0 = floor */
        uint8_t rcx[16], rcy[16], rcnt = 0;
        for (uint8_t attempt = 0; attempt < 64u && rcnt < target; attempt++) {
            if (w <= (uint32_t)min_sz + 2u || h <= (uint32_t)min_sz + 2u) break;
            uint32_t rw = min_sz + (pg_xorshift32(&rng) % (w / 3u + 1u));
            uint32_t rh = min_sz + (pg_xorshift32(&rng) % (h / 3u + 1u));
            if (rw >= w - 2u) rw = w - 2u;
            if (rh >= h - 2u) rh = h - 2u;
            uint32_t rx = 1u + (pg_xorshift32(&rng) % (w - rw - 1u));
            uint32_t ry = 1u + (pg_xorshift32(&rng) % (h - rh - 1u));
            for (uint32_t y = ry; y < ry + rh; y++)
                for (uint32_t x = rx; x < rx + rw; x++)
                    dst[y * w + x] = 0u;
            rcx[rcnt] = (uint8_t)(rx + rw / 2u);
            rcy[rcnt] = (uint8_t)(ry + rh / 2u);
            if (rcnt > 0u) {
                int32_t cx = rcx[rcnt - 1u], cy = rcy[rcnt - 1u];
                int32_t tx = rcx[rcnt], ty = rcy[rcnt];
                while (cx != tx) { dst[cy * (int32_t)w + cx] = 0u; cx += (cx < tx) ? 1 : -1; }
                while (cy != ty) { dst[cy * (int32_t)w + cx] = 0u; cy += (cy < ty) ? 1 : -1; }
            }
            rcnt++;
        }
    } else {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_OPCODE, c.mode);
        return;
    }

    if (c.dst_slot == 0xFFu) {
        fn(ctx->plat.user, COPROC_RSP_DATA_BLOB, hdr->seq, dst, (uint16_t)total);
    } else if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
        fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
    }
}

static int light_los(const uint8_t *g, uint8_t gw, uint8_t gh,
                     int32_t x0, int32_t y0, int32_t x1, int32_t y1, int lit_walls) {
    if (!g) return 1;
    int32_t dx = x1 - x0; if (dx < 0) dx = -dx;
    int32_t dy = y1 - y0; if (dy < 0) dy = -dy;
    int32_t sx = (x0 < x1) ? 1 : -1;
    int32_t sy = (y0 < y1) ? 1 : -1;
    int32_t err = dx - dy;
    int32_t x = x0, y = y0;
    for (;;) {
        if (x == x1 && y == y1) return 1;
        if (!(x == x0 && y == y0)) {
            if (x < 0 || y < 0 || x >= (int32_t)gw || y >= (int32_t)gh) return 0;
            if (g[y * (int32_t)gw + x]) return 0;
        }
        int32_t e2 = err * 2;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 < dx) { err += dx; y += sy; }
        if (!lit_walls && x == x1 && y == y1 && g[y * (int32_t)gw + x]) return 0;
    }
}

static void cmd_lightmap(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_lightmap_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_lightmap_t c; memcpy(&c, p, sizeof(c));
    if (c.grid_w == 0u || c.grid_h == 0u || c.light_count > 32u ||
        hdr->length < sizeof(c) + (size_t)c.light_count * sizeof(coproc_light_src_t)) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, c.light_count); return;
    }
    uint32_t cells = (uint32_t)c.grid_w * (uint32_t)c.grid_h;
    uint32_t out_bytes = (c.flags & COPROC_LIGHT_PACK4) ? ((cells + 1u) / 2u) : cells;
    if (sizeof(coproc_rsp_lightmap_t) + out_bytes > COPROC_MAX_PAYLOAD) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, (uint16_t)out_bytes); return;
    }
    uint8_t *buf = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_lightmap_t) + cells);
    if (!buf) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)cells); return; }

    const uint8_t *grid = NULL;
    uint16_t gsz = 0;
    if (c.grid_slot != 0xFFu) {
        grid = slot_ptr(ctx, c.grid_slot, &gsz);
        if (!grid || gsz < cells) grid = NULL;
    }

    uint8_t *map = buf + sizeof(coproc_rsp_lightmap_t);
    memset(map, c.ambient, cells);
    int lit_walls = (c.flags & COPROC_LIGHT_LIT_WALLS) != 0;
    int max_blend = (c.flags & COPROC_LIGHT_MAX_BLEND) != 0;

    for (uint8_t li = 0; li < c.light_count; li++) {
        coproc_light_src_t ls;
        memcpy(&ls, p + sizeof(c) + (size_t)li * sizeof(ls), sizeof(ls));
        if (ls.radius == 0u || ls.intensity == 0u) continue;
        int32_t x0 = (int32_t)ls.x - ls.radius, x1 = (int32_t)ls.x + ls.radius;
        int32_t y0 = (int32_t)ls.y - ls.radius, y1 = (int32_t)ls.y + ls.radius;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= (int32_t)c.grid_w) x1 = (int32_t)c.grid_w - 1;
        if (y1 >= (int32_t)c.grid_h) y1 = (int32_t)c.grid_h - 1;
        for (int32_t y = y0; y <= y1; y++) {
            for (int32_t x = x0; x <= x1; x++) {
                int32_t dx = x - (int32_t)ls.x, dy = y - (int32_t)ls.y;
                uint32_t d = isqrt32((uint32_t)(dx * dx + dy * dy));
                if (d >= ls.radius) continue;
                if (grid && !light_los(grid, c.grid_w, c.grid_h, ls.x, ls.y, x, y, lit_walls)) continue;
                uint32_t lv = ((uint32_t)ls.intensity * (ls.radius - d)) / ls.radius;
                uint32_t idx = (uint32_t)(y * (int32_t)c.grid_w + x);
                if (max_blend) {
                    if (lv > map[idx]) map[idx] = (uint8_t)lv;
                } else {
                    uint32_t sum = (uint32_t)map[idx] + lv;
                    map[idx] = (uint8_t)(sum > 255u ? 255u : sum);
                }
            }
        }
    }

    if (c.flags & COPROC_LIGHT_PACK4) {
        for (uint32_t i = 0; i < out_bytes; i++) {
            uint8_t hi = (uint8_t)(map[i * 2u] >> 4);
            uint8_t lo = (i * 2u + 1u < cells) ? (uint8_t)(map[i * 2u + 1u] >> 4) : 0u;
            map[i] = (uint8_t)((hi << 4) | lo);
        }
    }

    coproc_rsp_lightmap_t rsp = { c.grid_w, c.grid_h, c.flags, 0u };
    memcpy(buf, &rsp, sizeof(rsp));
    fn(ctx->plat.user, COPROC_RSP_LIGHTMAP, hdr->seq, buf,
       (uint16_t)(sizeof(rsp) + out_bytes));
}

/* =========================================================================
 * Generic 2.5D BSP + Frustum/AABB + Projection + Portal-Aperture Renderer
 * (COPROC_CMD_PORTAL_RENDER = 0x10)
 * ========================================================================= */
typedef struct {
    int16_t  floor_z;
    int16_t  ceil_z;
    uint8_t  floor_mat;
    uint8_t  ceil_mat;
    uint8_t  light;
    uint8_t  flags;
} portal_sec_t;

typedef struct {
    uint16_t v0, v1;
    uint8_t  front_sec;
    uint8_t  back_sec;
    uint8_t  material;
    uint8_t  flags;
} portal_seg_t;

typedef struct {
    uint8_t  idx;
    int32_t  vz, vx;
    int16_t  sx0, sx1, sy0, sy1;
    int16_t  x_lo, x_hi;
    uint16_t clip_off;
} portal_vis_spr_t;

typedef struct {
    coproc_ctx_t             *ctx;
    coproc_cmd_portal_render_t cmd;
    const uint8_t            *verts;
    uint16_t                  n_verts;
    const uint8_t            *nodes;
    uint16_t                  n_nodes;
    const uint8_t            *leaves;
    uint16_t                  n_leaves;
    const uint8_t            *segs;
    uint16_t                  n_segs;
    const uint8_t            *sectors;
    uint16_t                  n_sectors;
    const uint8_t            *aabbs;
    uint16_t                  n_aabbs;
    const uint8_t            *tex;
    uint16_t                  tex_sz;
    const uint8_t            *flat;
    uint16_t                  flat_sz;
    const uint8_t            *sky;
    uint16_t                  sky_sz;
    const uint8_t            *pal;
    uint16_t                  pal_sz;
    uint16_t                  vp_w, vp_h;
    int16_t                   half_w, half_h, horizon;
    int32_t                   focal, near_z, near_z_q4;
    int32_t                   cy, sy;
    int16_t                  *clip_top;
    int16_t                  *clip_bot;
    uint16_t                 *col_z;
    uint16_t                 *inv_row;
    uint8_t                   vis_spr_count;
    uint8_t                  *spr_clip_top;
    uint8_t                  *spr_clip_bot;
    uint16_t                  open_cols;
    uint8_t                  *out_buf;
    uint16_t                  out_count;
    uint16_t                  out_max;
    uint8_t                   out_stride;
    uint8_t                   truncated;
    uint8_t                   compact;
#ifdef UN_COPROC_XTENSA_ASM
    uint8_t                   fast_wall8;
    uint32_t                  shade_cfg;
#endif
    /* Tiny 16-byte flash read cache to avoid per-texel flash callbacks */
    uint32_t                  fcache_tag;
    uint8_t                   fcache_valid;
    uint8_t                   fcache[16];
    portal_vis_spr_t          vis_spr[32];
} portal_state_t;

static uint8_t portal_read_byte(portal_state_t *st, const uint8_t *base, uint16_t sz,
                                int is_flash, uint32_t off) {
    if (!is_flash) {
        return (base && off < sz) ? base[off] : 0u;
    }
    if (!st->ctx->plat.flash_read_fn) return 0u;
    uint32_t tag = off & ~15u;
    if (!st->fcache_valid || st->fcache_tag != tag) {
        if (st->ctx->plat.flash_read_fn(st->ctx->plat.user, tag, st->fcache, 16u) != 0)
            return 0u;
        st->fcache_tag = tag;
        st->fcache_valid = 1u;
    }
    return st->fcache[off & 15u];
}

static uint8_t portal_fetch_texel(portal_state_t *st, const uint8_t *base, uint16_t sz,
                                  int is_flash, uint8_t bpp_code,
                                  uint32_t tex_bytes, uint8_t tex_id, uint32_t idx) {
    uint32_t off = (uint32_t)tex_id * tex_bytes;
    uint8_t b;
    if (bpp_code == 3u) {
        return portal_read_byte(st, base, sz, is_flash, off + idx);
    } else if (bpp_code == 2u) {
        b = portal_read_byte(st, base, sz, is_flash, off + (idx >> 1));
        return (idx & 1u) ? (uint8_t)(b & 0x0Fu) : (uint8_t)(b >> 4);
    } else if (bpp_code == 1u) {
        b = portal_read_byte(st, base, sz, is_flash, off + (idx >> 2));
        return (uint8_t)((b >> (6u - ((uint8_t)idx & 3u) * 2u)) & 3u);
    }
    b = portal_read_byte(st, base, sz, is_flash, off + (idx >> 3));
    return (uint8_t)((b >> (7u - ((uint8_t)idx & 7u))) & 1u);
}

static uint32_t portal_tex_stride(uint16_t w, uint16_t h, uint8_t bpp_code) {
    uint32_t px = (uint32_t)w * h;
    if (bpp_code == 3u) return px;
    if (bpp_code == 2u) return (px + 1u) >> 1;
    if (bpp_code == 1u) return (px + 3u) >> 2;
    return (px + 7u) >> 3;
}

#ifdef UN_COPROC_XTENSA_ASM
#define portal_eff_light un_asm_portal_eff_light
static uint8_t portal_shade_px(const portal_state_t *st, uint8_t raw, uint8_t eff,
                               uint8_t bpp_code, int16_t x, int16_t y) {
    uint32_t xyw = ((uint32_t)x & 3u) | (((uint32_t)y & 3u) << 2) |
                   ((uint32_t)st->cmd.wire_color << 8);
    return un_asm_portal_shade_px(st->pal,
                                  st->shade_cfg | ((uint32_t)(bpp_code & 3u) << 24),
                                  (uint32_t)raw | ((uint32_t)eff << 8), xyw);
}
#else
static uint8_t portal_eff_light(uint8_t sec_light, int32_t dist_world, int contrast) {
    int32_t atten = dist_world >> 2;
    if (atten < 0) atten = 0;
    if (atten > 255) atten = 255;
    int32_t v = (int32_t)sec_light + contrast - atten;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)v;
}

static uint8_t portal_shade_px(const portal_state_t *st, uint8_t raw, uint8_t eff,
                               uint8_t bpp_code, int16_t x, int16_t y) {
    if (st->pal && st->cmd.light_bands > 0u) {
        uint16_t row_sz = (bpp_code == 3u) ? 256u : 16u;
        uint32_t band = ((uint32_t)(255u - eff) * st->cmd.light_bands) >> 8;
        if (band >= st->cmd.light_bands) band = (uint32_t)(st->cmd.light_bands - 1u);
        uint32_t idx = band * row_sz + (raw & (row_sz - 1u));
        if (idx < st->pal_sz) return st->pal[idx];
    }
    if (st->cmd.flags & COPROC_PORTAL_FLAG_DITHER) {
        uint8_t thr = (uint8_t)(coproc_bayer4(x, y) << 4);
        if (bpp_code == 0u) {
            return (raw && eff > thr) ? (st->cmd.wire_color ? st->cmd.wire_color : 1u) : 0u;
        }
        if (bpp_code == 1u) {
            uint16_t val = (uint16_t)(((uint16_t)raw * eff) / 3u);
            if (fb_is_2bpp(st->ctx)) {
                uint8_t q = (uint8_t)(val >> 6);
                if (q < 3u && ((val & 63u) << 2) > thr) q++;
                return q;
            }
            return (val > thr) ? (st->cmd.wire_color ? st->cmd.wire_color : 1u) : 0u;
        }
        return (raw && eff > thr) ? raw : 0u;
    }
    return raw;
}
#endif

static int portal_load_sector(const portal_state_t *st, uint8_t id, portal_sec_t *out) {
    if (id >= st->n_sectors) return 0;
    if (st->compact) {
        coproc_portal_sec4_t s;
        memcpy(&s, st->sectors + (uint32_t)id * sizeof(s), sizeof(s));
        uint8_t sh = st->cmd.z_shift & 7u;
        out->floor_z = (int16_t)((int32_t)s.floor_z * (1 << sh));
        out->ceil_z  = (int16_t)((int32_t)s.ceil_z * (1 << sh));
        out->floor_mat = (uint8_t)(s.fc_mat & 0x0Fu);
        out->ceil_mat  = (uint8_t)(s.fc_mat >> 4);
        uint8_t l4 = (uint8_t)(s.light_flags & 0x0Fu);
        out->light = (uint8_t)((l4 << 4) | l4);
        out->flags = (uint8_t)(s.light_flags >> 4);
    } else {
        coproc_portal_sec8_t s;
        memcpy(&s, st->sectors + (uint32_t)id * sizeof(s), sizeof(s));
        out->floor_z = s.floor_z;
        out->ceil_z  = s.ceil_z;
        out->floor_mat = s.floor_mat;
        out->ceil_mat  = s.ceil_mat;
        out->light = s.light;
        out->flags = s.flags;
    }
    return 1;
}

static int portal_load_seg(const portal_state_t *st, uint16_t idx, portal_seg_t *out) {
    if (idx >= st->n_segs) return 0;
    if (st->compact) {
        coproc_portal_seg6_t s;
        memcpy(&s, st->segs + (uint32_t)idx * sizeof(s), sizeof(s));
        out->v0 = (uint16_t)(s.v0_lo | ((uint16_t)(s.v_hi_flags & 3u) << 8));
        out->v1 = (uint16_t)(s.v1_lo | ((uint16_t)((s.v_hi_flags >> 2) & 3u) << 8));
        out->front_sec = s.front_sec;
        out->back_sec  = s.back_sec;
        out->material  = s.material;
        out->flags     = (uint8_t)(s.v_hi_flags >> 4);
    } else {
        coproc_portal_seg8_t s;
        memcpy(&s, st->segs + (uint32_t)idx * sizeof(s), sizeof(s));
        out->v0 = s.v0;
        out->v1 = s.v1;
        out->front_sec = s.front_sec;
        out->back_sec  = s.back_sec;
        out->material  = s.material;
        out->flags     = s.flags;
    }
    return (out->v0 < st->n_verts && out->v1 < st->n_verts);
}

static void portal_load_vert(const portal_state_t *st, uint16_t idx, int16_t *x, int16_t *y) {
    coproc_portal_vert_t v;
    memcpy(&v, st->verts + (uint32_t)idx * sizeof(v), sizeof(v));
    *x = v.x; *y = v.y;
}

static void portal_push_line(portal_state_t *st, int16_t x0, int16_t y0,
                             int16_t x1, int16_t y1, uint8_t col) {
    if (st->cmd.out_mode == COPROC_PORTAL_OUT_FB_WIRE) {
        fb_line(st->ctx, x0, y0, x1, y1, col);
        return;
    }
    if (st->out_count >= st->out_max) { st->truncated = 1u; return; }
    uint8_t *dst = st->out_buf + sizeof(coproc_rsp_line_list_t) +
                   (uint32_t)st->out_count * st->out_stride;
    dst[0] = (uint8_t)x0;
    dst[1] = (uint8_t)y0;
    dst[2] = (uint8_t)x1;
    dst[3] = (uint8_t)y1;
    if (st->out_stride == 5u) dst[4] = col;
    st->out_count++;
}

static void portal_emit_clipped_line(portal_state_t *st, int32_t x0, int32_t y0,
                                     int32_t x1, int32_t y1, uint8_t col) {
    if (x0 == x1) {
        if (x0 < 0 || x0 >= (int32_t)st->vp_w) return;
        int16_t ct = st->clip_top[x0], cb = st->clip_bot[x0];
        if (ct >= cb) return;
        int32_t a = y0 < y1 ? y0 : y1;
        int32_t b = y0 < y1 ? y1 : y0;
        if (a < ct) a = ct;
        if (b >= cb) b = cb - 1;
        if (a <= b) portal_push_line(st, (int16_t)x0, (int16_t)a, (int16_t)x0, (int16_t)b, col);
        return;
    }
    if (x0 > x1) {
        int32_t t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    int32_t lo = x0 < 0 ? 0 : x0;
    int32_t hi = x1 >= (int32_t)st->vp_w ? (int32_t)st->vp_w - 1 : x1;
    if (lo > hi) return;
    int32_t dx = x1 - x0;
    int32_t dy = y1 - y0;
    int in_run = 0;
    int16_t rx0 = 0, ry0 = 0, px = 0, py = 0;
    for (int32_t x = lo; x <= hi; x++) {
        int32_t y = y0 + (dy * (x - x0)) / dx;
        int16_t ct = st->clip_top[x], cb = st->clip_bot[x];
        int vis = (ct < cb && y >= ct && y < cb);
        if (vis) {
            if (!in_run) { rx0 = (int16_t)x; ry0 = (int16_t)y; in_run = 1; }
            px = (int16_t)x; py = (int16_t)y;
        } else if (in_run) {
            portal_push_line(st, rx0, ry0, px, py, col);
            in_run = 0;
        }
    }
    if (in_run) portal_push_line(st, rx0, ry0, px, py, col);
}

static void portal_draw_sky_col(portal_state_t *st, int16_t x, int16_t y0, int16_t y1) {
    if (y0 >= y1) return;
    if (st->cmd.sky_slot == 0xFFu) {
        uint8_t c = st->cmd.sky_color;
        for (int16_t y = y0; y < y1; y++) fb_put(st->ctx, x, y, c);
        return;
    }
    uint8_t fmt = st->cmd.sky_wh_fmt;
    uint16_t sw = (uint16_t)(16u << (fmt & 3u));
    uint16_t sh = (uint16_t)(16u << ((fmt >> 2) & 3u));
    uint8_t bpp = (uint8_t)((fmt >> 4) & 3u);
    uint32_t tile = (fmt & 0x40u) ? 2u : 1u;
    int is_flash = (fmt & 0x80u) != 0u;
    uint32_t stride = portal_tex_stride(sw, sh, bpp);
    int32_t col_ang = (int32_t)st->cmd.yaw -
                      (int32_t)(((int32_t)(x - st->half_w) * 10430) / st->focal);
    uint16_t u = (uint16_t)((((uint32_t)((uint16_t)col_ang) * sw * tile) >> 16) & (sw - 1u));
    uint32_t col_off = (uint32_t)u * sh;
    for (int16_t y = y0; y < y1; y++) {
        int32_t sy = ((int32_t)(y - st->cmd.pitch_px) * (int32_t)sh) / (int32_t)st->vp_h;
        if (sy < 0) sy = 0;
        if (sy >= (int32_t)sh) sy = (int32_t)sh - 1;
        uint8_t raw = portal_fetch_texel(st, st->sky, st->sky_sz, is_flash, bpp, stride, 0u,
                                         col_off + (uint32_t)sy);
        uint8_t col = portal_shade_px(st, raw, 255u, bpp, x, y);
        fb_put(st->ctx, x, y, col);
    }
}

static void portal_draw_flat_col(portal_state_t *st, int16_t x, int16_t y0, int16_t y1,
                                 int is_ceil, int16_t plane_z, uint8_t mat,
                                 uint8_t sec_light, uint8_t sec_flags) {
    if (y0 >= y1) return;
    if ((is_ceil && (sec_flags & COPROC_PSEC_SKY_CEIL)) ||
        (!is_ceil && (sec_flags & COPROC_PSEC_SKY_FLOOR))) {
        portal_draw_sky_col(st, x, y0, y1);
        return;
    }
    int use_tex = ((st->cmd.flags & COPROC_PORTAL_FLAG_TEX_FLATS) != 0u) &&
                  (st->flat != NULL || (st->cmd.flat_wh_fmt & 0x80u));
    int32_t abs_dz = is_ceil ? ((int32_t)plane_z - st->cmd.cam_z)
                             : ((int32_t)st->cmd.cam_z - plane_z);
    if (abs_dz < 1) abs_dz = 1;

    if (!use_tex) {
        if (!st->pal && !(st->cmd.flags & COPROC_PORTAL_FLAG_DITHER)) {
            for (int16_t y = y0; y < y1; y++) fb_put(st->ctx, x, y, mat);
            return;
        }
        uint8_t bpp = st->compact ? 2u : 3u;
        for (int16_t y = y0; y < y1; y++) {
            int32_t dy = is_ceil ? ((int32_t)st->horizon - y) : ((int32_t)y - st->horizon);
            if (dy < 1) dy = 1;
            uint32_t inv = (dy < (int32_t)st->vp_h) ? (uint32_t)st->inv_row[dy] : (65536u / (uint32_t)dy);
            int32_t dist = (int32_t)(((int64_t)abs_dz * st->focal * (int64_t)inv) >> 16);
            uint8_t eff = portal_eff_light(sec_light, dist, 0);
            fb_put(st->ctx, x, y, portal_shade_px(st, mat, eff, bpp, x, y));
        }
        return;
    }

    uint8_t fmt = st->cmd.flat_wh_fmt;
    uint16_t fw = (uint16_t)(8u << (fmt & 3u));
    uint16_t fh = (uint16_t)(8u << ((fmt >> 2) & 3u));
    uint8_t bpp = (uint8_t)((fmt >> 4) & 3u);
    uint8_t fshift = (fmt & 0x40u) ? 1u : 0u;
    int is_flash = (fmt & 0x80u) != 0u;
    uint32_t stride = portal_tex_stride(fw, fh, bpp);
    int32_t sx = (int32_t)x - st->half_w;
    int32_t col_rx_q3 = ((int32_t)st->focal * st->cy + sx * st->sy) >> 11;
    int32_t col_ry_q3 = ((int32_t)st->focal * st->sy - sx * st->cy) >> 11;
#ifdef UN_COPROC_XTENSA_ASM
    const int32_t fp[6] = { abs_dz, st->cmd.cam_x, st->cmd.cam_y, col_rx_q3, col_ry_q3, st->focal };
#endif
    for (int16_t y = y0; y < y1; y++) {
        int32_t dy = is_ceil ? ((int32_t)st->horizon - y) : ((int32_t)y - st->horizon);
        if (dy < 1) dy = 1;
        uint32_t inv = (dy < (int32_t)st->vp_h) ? (uint32_t)st->inv_row[dy] : (65536u / (uint32_t)dy);
        int32_t wx, wy, dist;
#ifdef UN_COPROC_XTENSA_ASM
        int32_t uvd[3];
        un_asm_portal_flat_step(fp, inv, uvd);
        wx = uvd[0]; wy = uvd[1]; dist = uvd[2];
#else
        int32_t ratio_q8 = (int32_t)(((int64_t)abs_dz * (int64_t)inv) >> 8);
        wx = st->cmd.cam_x + (int32_t)(((int64_t)ratio_q8 * col_rx_q3) >> 11);
        wy = st->cmd.cam_y + (int32_t)(((int64_t)ratio_q8 * col_ry_q3) >> 11);
        dist = (int32_t)(((int64_t)ratio_q8 * st->focal) >> 8);
#endif
        uint16_t u = (uint16_t)(((uint32_t)wx >> fshift) & (fw - 1u));
        uint16_t v = (uint16_t)(((uint32_t)wy >> fshift) & (fh - 1u));
        uint8_t raw = portal_fetch_texel(st, st->flat, st->flat_sz, is_flash, bpp, stride, mat,
                                         (uint32_t)v * fw + u);
        uint8_t eff = portal_eff_light(sec_light, dist, 0);
        fb_put(st->ctx, x, y, portal_shade_px(st, raw, eff, bpp, x, y));
    }
}

static void portal_draw_wall_span(portal_state_t *st, int16_t x,
                                  int16_t draw_y0, int16_t draw_y1,
                                  int32_t wall_y0, int32_t wall_y1,
                                  int32_t world_h, uint16_t u_tex,
                                  uint8_t mat, uint8_t eff, uint8_t z8) {
    if (draw_y0 >= draw_y1) return;
    int write_z = ((st->cmd.flags & COPROC_PORTAL_FLAG_WRITE_Z) != 0u) &&
                  (st->ctx->fb_zbuf != NULL) && !fb_is_2bpp(st->ctx);
    int use_tex = (st->cmd.out_mode == COPROC_PORTAL_OUT_FB_TEXTURED) &&
                  (st->tex != NULL || (st->cmd.tex_wh_fmt & 0x80u));
    if (!use_tex) {
        uint8_t bpp = st->compact ? 2u : 3u;
        for (int16_t y = draw_y0; y < draw_y1; y++) {
            uint8_t col = portal_shade_px(st, mat, eff, bpp, x, y);
            fb_put(st->ctx, x, y, col);
            if (write_z) st->ctx->fb_zbuf[(uint32_t)y * st->ctx->fb_w + (uint32_t)x] = z8;
        }
        return;
    }
    uint8_t fmt = st->cmd.tex_wh_fmt;
    uint16_t tw = (uint16_t)(8u << (fmt & 3u));
    uint16_t th = (uint16_t)(8u << ((fmt >> 2) & 3u));
    uint8_t bpp = (uint8_t)((fmt >> 4) & 3u);
    uint8_t tshift = (fmt & 0x40u) ? 1u : 0u;
    int is_flash = (fmt & 0x80u) != 0u;
    uint32_t stride = portal_tex_stride(tw, th, bpp);
    uint16_t tu = (uint16_t)(u_tex & (tw - 1u));
    uint32_t col_off = (uint32_t)tu * th;
    int32_t scr_h = wall_y1 - wall_y0;
    if (scr_h < 1) scr_h = 1;
    int32_t wh = world_h >> tshift;
    if (wh < 1) wh = 1;
    int32_t dv_q16 = (int32_t)(((int64_t)wh << 16) / scr_h);
    /* th <= 64, so bits 16..21 of 32-bit v_q16 are bit-exact with 64-bit! */
    uint32_t v_q16 = (uint32_t)((int64_t)(draw_y0 - wall_y0) * dv_q16);
#ifdef UN_COPROC_XTENSA_ASM
    uint32_t woff = (uint32_t)mat * stride + col_off;
    if (st->fast_wall8 && woff + th <= st->tex_sz) {
        const uint8_t *lt = NULL;
        if (st->pal && st->cmd.light_bands > 0u) {
            uint32_t band = ((uint32_t)(255u - eff) * st->cmd.light_bands) >> 8;
            if ((band + 1u) * 256u <= st->pal_sz) lt = st->pal + band * 256u;
        }
        uint32_t fbw = st->ctx->fb_w;
        raster_mark_rows(st->ctx, draw_y0, draw_y1);
        un_asm_raster_tex_col(st->ctx->fb_pixels + (uint32_t)draw_y0 * fbw + (uint32_t)x,
                              st->tex + woff, lt, v_q16, (uint32_t)dv_q16,
                              (uint32_t)(draw_y1 - draw_y0) | (fbw << 9) |
                              ((uint32_t)(th - 1u) << 19));
        return;
    }
#endif
    for (int16_t y = draw_y0; y < draw_y1; y++) {
        uint16_t tv = (uint16_t)((v_q16 >> 16) & (th - 1u));
        uint8_t raw = portal_fetch_texel(st, st->tex, st->tex_sz, is_flash, bpp, stride, mat,
                                         col_off + tv);
        uint8_t col = portal_shade_px(st, raw, eff, bpp, x, y);
        fb_put(st->ctx, x, y, col);
        if (write_z) st->ctx->fb_zbuf[(uint32_t)y * st->ctx->fb_w + (uint32_t)x] = z8;
        v_q16 += (uint32_t)dv_q16;
    }
}

static void portal_draw_outline_edge(portal_state_t *st, int16_t x, int32_t prev_y, int32_t cur_y,
                                     int16_t ct, int16_t cb) {
    int32_t a = prev_y < cur_y ? prev_y : cur_y;
    int32_t b = prev_y < cur_y ? cur_y : prev_y;
    if (a < ct) a = ct;
    if (b >= cb) b = cb - 1;
    uint8_t wc = st->cmd.wire_color;
    for (int32_t y = a; y <= b; y++) fb_put(st->ctx, x, (int16_t)y, wc);
}

static COPROC_NOINLINE int32_t portal_proj_y(const portal_state_t *st, int16_t z, int32_t vz) {
    return (int32_t)st->horizon - (((int32_t)z - st->cmd.cam_z) * (st->focal << 4)) / vz;
}

static COPROC_NOINLINE void portal_emit_wire_quad(portal_state_t *st, int32_t sx0, int32_t sx1,
                                                  int32_t y00, int32_t y01, int32_t y10, int32_t y11,
                                                  uint8_t vflags, uint8_t col) {
    if (!(vflags & 1u)) portal_emit_clipped_line(st, sx0, y00, sx1 - 1, y01, col);
    portal_emit_clipped_line(st, sx0, y10, sx1 - 1, y11, col);
    if (!(vflags & 2u)) portal_emit_clipped_line(st, sx0, y00, sx0, y10, col);
    if (!(vflags & 4u)) portal_emit_clipped_line(st, sx1 - 1, y01, sx1 - 1, y11, col);
}

static COPROC_NOINLINE void portal_clip_sprites_col(portal_state_t *st, const uint8_t *ov_spr,
                                                    uint8_t n_ov, int32_t x, int32_t z_world,
                                                    uint8_t ct8, uint8_t cb8) {
    for (uint8_t oi = 0; oi < n_ov; oi++) {
        const portal_vis_spr_t *vs = &st->vis_spr[ov_spr[oi]];
        if (x >= vs->x_lo && x <= vs->x_hi && vs->vz > z_world) {
            uint16_t co = (uint16_t)(vs->clip_off + (uint16_t)(x - vs->x_lo));
            if (ct8 > st->spr_clip_top[co]) st->spr_clip_top[co] = ct8;
            if (cb8 < st->spr_clip_bot[co]) st->spr_clip_bot[co] = cb8;
        }
    }
}

static void portal_render_seg(portal_state_t *st, uint16_t seg_idx) {
    portal_seg_t seg;
    if (!portal_load_seg(st, seg_idx, &seg)) return;
    portal_sec_t fsec, bsec;
    if (!portal_load_sector(st, seg.front_sec, &fsec)) return;
    int has_back = (seg.back_sec != 0xFFu) && portal_load_sector(st, seg.back_sec, &bsec);

    int16_t wx0, wy0, wx1, wy1;
    portal_load_vert(st, seg.v0, &wx0, &wy0);
    portal_load_vert(st, seg.v1, &wx1, &wy1);

    int32_t dx0 = (int32_t)wx0 - st->cmd.cam_x;
    int32_t dy0 = (int32_t)wy0 - st->cmd.cam_y;
    int32_t dx1 = (int32_t)wx1 - st->cmd.cam_x;
    int32_t dy1 = (int32_t)wy1 - st->cmd.cam_y;

    /* Right-handed Y-up view transform in Q4 fixed point */
    int32_t vx0 = (dx0 * st->sy - dy0 * st->cy) >> 10;
    int32_t vz0 = (dx0 * st->cy + dy0 * st->sy) >> 10;
    int32_t vx1 = (dx1 * st->sy - dy1 * st->cy) >> 10;
    int32_t vz1 = (dx1 * st->cy + dy1 * st->sy) >> 10;

    if (vz0 < st->near_z_q4 && vz1 < st->near_z_q4) return;

    int32_t edx = (int32_t)wx1 - wx0, edy = (int32_t)wy1 - wy0;
    int32_t ax = edx < 0 ? -edx : edx, ay = edy < 0 ? -edy : edy;
    int32_t seg_len = (ax > ay) ? (ax + (ay >> 1)) : (ay + (ax >> 1));
    uint8_t tshift = (st->cmd.tex_wh_fmt & 0x40u) ? 1u : 0u;
    int32_t u0_q8 = 0;
    int32_t u1_q8 = (seg_len >> tshift) << 8;
    int clipped_l = 0, clipped_r = 0;

    if (vz0 < st->near_z_q4) {
        int32_t dz = vz1 - vz0;
        if (dz == 0) return;
        int64_t num = (int64_t)(st->near_z_q4 - vz0);
        vx0 = vx0 + (int32_t)(((int64_t)(vx1 - vx0) * num) / dz);
        u0_q8 = u0_q8 + (int32_t)(((int64_t)(u1_q8 - u0_q8) * num) / dz);
        vz0 = st->near_z_q4;
        clipped_l = 1;
    } else if (vz1 < st->near_z_q4) {
        int32_t dz = vz0 - vz1;
        if (dz == 0) return;
        int64_t num = (int64_t)(st->near_z_q4 - vz1);
        vx1 = vx1 + (int32_t)(((int64_t)(vx0 - vx1) * num) / dz);
        u1_q8 = u1_q8 + (int32_t)(((int64_t)(u0_q8 - u1_q8) * num) / dz);
        vz1 = st->near_z_q4;
        clipped_r = 1;
    }

    int32_t sx0 = (int32_t)st->half_w + (int32_t)(((int64_t)vx0 * st->focal) / vz0);
    int32_t sx1 = (int32_t)st->half_w + (int32_t)(((int64_t)vx1 * st->focal) / vz1);
    if (sx0 >= sx1) return; /* back-facing or degenerate */
    if (sx1 <= 0 || sx0 >= (int32_t)st->vp_w) return;

    int32_t x_lo = sx0 < 0 ? 0 : sx0;
    int32_t x_hi = sx1 > (int32_t)st->vp_w ? (int32_t)st->vp_w - 1 : sx1 - 1;
    int any_open = 0;
    for (int32_t x = x_lo; x <= x_hi; x++) {
        if (st->clip_top[x] < st->clip_bot[x]) { any_open = 1; break; }
    }
    if (!any_open) return;

    int32_t fc0 = portal_proj_y(st, fsec.ceil_z,  vz0);
    int32_t fc1 = portal_proj_y(st, fsec.ceil_z,  vz1);
    int32_t ff0 = portal_proj_y(st, fsec.floor_z, vz0);
    int32_t ff1 = portal_proj_y(st, fsec.floor_z, vz1);

    int is_solid = (!has_back) || (bsec.ceil_z <= bsec.floor_z) ||
                   (bsec.ceil_z <= fsec.floor_z) || (bsec.floor_z >= fsec.ceil_z);
    int32_t bc0 = 0, bc1 = 0, bf0 = 0, bf1 = 0;
    if (!is_solid) {
        bc0 = portal_proj_y(st, bsec.ceil_z,  vz0);
        bc1 = portal_proj_y(st, bsec.ceil_z,  vz1);
        bf0 = portal_proj_y(st, bsec.floor_z, vz0);
        bf1 = portal_proj_y(st, bsec.floor_z, vz1);
    }

    int both_sky = (!is_solid) && ((fsec.flags & COPROC_PSEC_SKY_CEIL) != 0u) &&
                   ((bsec.flags & COPROC_PSEC_SKY_CEIL) != 0u);
    int sky_seg = ((seg.flags & COPROC_PSEG_SKY_CEIL) != 0u) ||
                  ((fsec.flags & COPROC_PSEC_SKY_CEIL) != 0u);

    /* Path A: Wireframe line list or FB wireframe */
    if (st->cmd.out_mode == COPROC_PORTAL_OUT_WIRE_LINES ||
        st->cmd.out_mode == COPROC_PORTAL_OUT_FB_WIRE) {
        uint8_t col = (st->cmd.flags & COPROC_PORTAL_FLAG_LINE_COL)
                    ? seg.material : st->cmd.wire_color;
        int32_t dx = sx1 - sx0;
        uint8_t vfl = (uint8_t)(((clipped_l || (seg.flags & COPROC_PSEG_NO_VERT0)) ? 2u : 0u) |
                                ((clipped_r || (seg.flags & COPROC_PSEG_NO_VERT1)) ? 4u : 0u));
        if (is_solid) {
            portal_emit_wire_quad(st, sx0, sx1, fc0, fc1, ff0, ff1,
                                  (uint8_t)(vfl | (sky_seg ? 1u : 0u)), col);
            for (int32_t x = x_lo; x <= x_hi; x++) {
                if (st->clip_top[x] < st->clip_bot[x]) {
                    int32_t zq4 = vz0 + (int32_t)(((int64_t)(vz1 - vz0) * (x - sx0)) / dx);
                    uint16_t zw = (uint16_t)(zq4 > 16 ? (zq4 >> 4) : 1);
                    if (zw < st->col_z[x]) st->col_z[x] = zw;
                    st->clip_top[x] = (int16_t)st->vp_h;
                    st->clip_bot[x] = 0;
                    if (st->open_cols > 0u) st->open_cols--;
                }
            }
        } else {
            if (bsec.ceil_z < fsec.ceil_z && !both_sky)
                portal_emit_wire_quad(st, sx0, sx1, fc0, fc1, bc0, bc1,
                                      (uint8_t)(vfl | (sky_seg ? 1u : 0u)), col);
            if (bsec.floor_z > fsec.floor_z)
                portal_emit_wire_quad(st, sx0, sx1, bf0, bf1, ff0, ff1, vfl, col);
            for (int32_t x = x_lo; x <= x_hi; x++) {
                int16_t ct = st->clip_top[x], cb = st->clip_bot[x];
                if (ct >= cb) continue;
                int32_t t = x - sx0;
                int32_t fc = fc0 + ((fc1 - fc0) * t) / dx;
                int32_t ff = ff0 + ((ff1 - ff0) * t) / dx;
                int32_t top_lim = fc;
                int32_t bot_lim = ff;
                if (bsec.ceil_z < fsec.ceil_z) {
                    int32_t bc = bc0 + ((bc1 - bc0) * t) / dx;
                    if (bc > top_lim) top_lim = bc;
                }
                if (bsec.floor_z > fsec.floor_z) {
                    int32_t bf = bf0 + ((bf1 - bf0) * t) / dx;
                    if (bf < bot_lim) bot_lim = bf;
                }
                if (top_lim > ct) ct = (int16_t)(top_lim > (int32_t)st->vp_h ? (int32_t)st->vp_h : top_lim);
                if (bot_lim < cb) cb = (int16_t)(bot_lim < 0 ? 0 : bot_lim);
                st->clip_top[x] = ct;
                st->clip_bot[x] = cb;
                if (ct >= cb && st->open_cols > 0u) st->open_cols--;
            }
        }
        return;
    }

    /* Path B: Solid / Textured / Spans with perspective-correct U, flats, skybox, outlines */
    int32_t dx = sx1 - sx0;
    int64_t invz0 = ((int64_t)1 << 28) / vz0;
    int64_t invz1 = ((int64_t)1 << 28) / vz1;
    int64_t uoz0  = ((int64_t)u0_q8 << 20) / vz0;
    int64_t uoz1  = ((int64_t)u1_q8 << 20) / vz1;
    int contrast = (st->cmd.flags & COPROC_PORTAL_FLAG_NS_SHADE)
                 ? ((ay > ax) ? 16 : -16) : 0;
    int do_outline = (st->cmd.flags & COPROC_PORTAL_FLAG_OUTLINE) != 0u &&
                     st->cmd.out_mode != COPROC_PORTAL_OUT_WALL_SPANS;
    int has_prev = 0;
    int32_t p_fc = 0, p_ff = 0, p_bc = 0, p_bf = 0;

    /* Collect sprites overlapping this seg in X and farther than seg's closest endpoint */
    uint8_t ov_spr[32];
    uint8_t n_ov = 0u;
    if (st->spr_clip_top && st->vis_spr_count > 0u &&
        st->cmd.out_mode != COPROC_PORTAL_OUT_WALL_SPANS) {
        int32_t min_seg_z = ((vz0 < vz1) ? vz0 : vz1) >> 4;
        for (uint8_t si = 0; si < st->vis_spr_count; si++) {
            const portal_vis_spr_t *vs = &st->vis_spr[si];
            if (vs->x_hi >= x_lo && vs->x_lo <= x_hi && vs->vz > min_seg_z) {
                ov_spr[n_ov++] = si;
            }
        }
    }

    for (int32_t x = x_lo; x <= x_hi; x++) {
        int16_t ct = st->clip_top[x], cb = st->clip_bot[x];
        if (ct >= cb) { has_prev = 0; continue; }

        int32_t t = x - sx0;
        int32_t fc = fc0 + ((fc1 - fc0) * t) / dx;
        int32_t ff = ff0 + ((ff1 - ff0) * t) / dx;
        int64_t invz = invz0 + ((invz1 - invz0) * t) / dx;
        if (invz < 1) invz = 1;
        int64_t uoz  = uoz0 + ((uoz1 - uoz0) * t) / dx;
        int32_t z_world = (int32_t)(0x01000000u / (uint32_t)invz);
        if (z_world < st->near_z) z_world = st->near_z;
        uint16_t u_tex = (uint16_t)((uoz / invz) & 0xFFFFu);
        uint8_t eff = portal_eff_light(fsec.light, z_world, contrast);
        uint8_t z8 = (uint8_t)((z_world >> 2) > 254 ? 254 : (z_world >> 2));

        if (st->cmd.out_mode == COPROC_PORTAL_OUT_WALL_SPANS) {
            if (is_solid) {
                int16_t y0 = (int16_t)(fc < ct ? ct : (fc > cb ? cb : fc));
                int16_t y1 = (int16_t)(ff < ct ? ct : (ff > cb ? cb : ff));
                if (y0 < y1 && st->out_count < st->out_max) {
                    coproc_wall_span_t sp = {
                        (uint8_t)x, (uint8_t)y0, (uint8_t)(y1 - 1), eff,
                        (uint16_t)seg.material, u_tex
                    };
                    memcpy(st->out_buf + 2u + (uint32_t)st->out_count * sizeof(sp), &sp, sizeof(sp));
                    st->out_count++;
                }
                if ((uint16_t)z_world < st->col_z[x]) st->col_z[x] = (uint16_t)z_world;
                st->clip_top[x] = (int16_t)st->vp_h;
                st->clip_bot[x] = 0;
                if (st->open_cols > 0u) st->open_cols--;
            } else {
                int32_t bc = bc0 + ((bc1 - bc0) * t) / dx;
                int32_t bf = bf0 + ((bf1 - bf0) * t) / dx;
                int32_t top_lim = (bsec.ceil_z < fsec.ceil_z && bc > fc) ? bc : fc;
                int32_t bot_lim = (bsec.floor_z > fsec.floor_z && bf < ff) ? bf : ff;
                if (top_lim > ct) ct = (int16_t)(top_lim > (int32_t)st->vp_h ? (int32_t)st->vp_h : top_lim);
                if (bot_lim < cb) cb = (int16_t)(bot_lim < 0 ? 0 : bot_lim);
                st->clip_top[x] = ct; st->clip_bot[x] = cb;
                if (ct >= cb && st->open_cols > 0u) st->open_cols--;
            }
            continue;
        }

        /* 1. Front sector ceiling strip [ct, min(fc, cb)) */
        int16_t ceil_end = (int16_t)(fc < ct ? ct : (fc > cb ? cb : fc));
        if (ceil_end > ct) {
            portal_draw_flat_col(st, (int16_t)x, ct, ceil_end, 1,
                                 fsec.ceil_z, fsec.ceil_mat, fsec.light, fsec.flags);
        }

        /* 2. Front sector floor strip [max(ff, ct), cb) */
        int16_t floor_beg = (int16_t)(ff < ct ? ct : (ff > cb ? cb : ff));
        if (cb > floor_beg) {
            portal_draw_flat_col(st, (int16_t)x, floor_beg, cb, 0,
                                 fsec.floor_z, fsec.floor_mat, fsec.light, fsec.flags);
        }

        /* 3. Solid wall OR two-sided portal upper/lower steps */
        int vert_ol = do_outline &&
                      ((x == sx0 && !clipped_l && !(seg.flags & COPROC_PSEG_NO_VERT0)) ||
                       (x == sx1 - 1 && !clipped_r && !(seg.flags & COPROC_PSEG_NO_VERT1)));
        if (is_solid) {
            portal_draw_wall_span(st, (int16_t)x, ceil_end, floor_beg, fc, ff,
                                  (int32_t)fsec.ceil_z - fsec.floor_z, u_tex,
                                  seg.material, eff, z8);
            if (do_outline) {
                if (!sky_seg) portal_draw_outline_edge(st, (int16_t)x, has_prev ? p_fc : fc, fc, ct, cb);
                portal_draw_outline_edge(st, (int16_t)x, has_prev ? p_ff : ff, ff - 1, ct, cb);
                if (vert_ol) portal_draw_outline_edge(st, (int16_t)x, ceil_end, floor_beg - 1, ceil_end, floor_beg);
            }
            if ((uint16_t)z_world < st->col_z[x]) st->col_z[x] = (uint16_t)z_world;
            st->clip_top[x] = (int16_t)st->vp_h;
            st->clip_bot[x] = 0;
            if (st->open_cols > 0u) st->open_cols--;
            if (n_ov > 0u) {
                uint8_t vh8 = (uint8_t)(st->vp_h > 255u ? 255u : st->vp_h);
                portal_clip_sprites_col(st, ov_spr, n_ov, x, z_world, vh8, 0u);
            }
            p_fc = fc; p_ff = ff; has_prev = 1;
        } else {
            int32_t bc = bc0 + ((bc1 - bc0) * t) / dx;
            int32_t bf = bf0 + ((bf1 - bf0) * t) / dx;
            int16_t new_ct = ceil_end;
            int16_t new_cb = floor_beg;
            if (bsec.ceil_z < fsec.ceil_z) {
                int16_t u_end = (int16_t)(bc < ct ? ct : (bc > cb ? cb : bc));
                if (!both_sky && u_end > ceil_end) {
                    portal_draw_wall_span(st, (int16_t)x, ceil_end, u_end, fc, bc,
                                          (int32_t)fsec.ceil_z - bsec.ceil_z, u_tex,
                                          seg.material, eff, z8);
                    if (do_outline) {
                        if (!sky_seg) portal_draw_outline_edge(st, (int16_t)x, has_prev ? p_fc : fc, fc, ct, cb);
                        portal_draw_outline_edge(st, (int16_t)x, has_prev ? p_bc : bc, bc, ct, cb);
                        if (vert_ol) portal_draw_outline_edge(st, (int16_t)x, ceil_end, u_end - 1, ceil_end, u_end);
                    }
                } else if (both_sky && u_end > ceil_end) {
                    portal_draw_sky_col(st, (int16_t)x, ceil_end, u_end);
                }
                if (u_end > new_ct) new_ct = u_end;
            }
            if (bsec.floor_z > fsec.floor_z) {
                int16_t l_beg = (int16_t)(bf < ct ? ct : (bf > cb ? cb : bf));
                if (floor_beg > l_beg) {
                    portal_draw_wall_span(st, (int16_t)x, l_beg, floor_beg, bf, ff,
                                          (int32_t)bsec.floor_z - fsec.floor_z, u_tex,
                                          seg.material, eff, z8);
                    if (do_outline) {
                        portal_draw_outline_edge(st, (int16_t)x, has_prev ? p_bf : bf, bf, ct, cb);
                        portal_draw_outline_edge(st, (int16_t)x, has_prev ? p_ff : ff, ff - 1, ct, cb);
                        if (vert_ol) portal_draw_outline_edge(st, (int16_t)x, l_beg, floor_beg - 1, l_beg, floor_beg);
                    }
                }
                if (l_beg < new_cb) new_cb = l_beg;
            }
            st->clip_top[x] = new_ct;
            st->clip_bot[x] = new_cb;
            if (n_ov > 0u) {
                uint8_t ct8 = (uint8_t)(new_ct < 0 ? 0 : (new_ct > 255 ? 255 : new_ct));
                uint8_t cb8 = (uint8_t)(new_cb < 0 ? 0 : (new_cb > 255 ? 255 : new_cb));
                portal_clip_sprites_col(st, ov_spr, n_ov, x, z_world, ct8, cb8);
            }
            if (new_ct >= new_cb) {
                if ((uint16_t)z_world < st->col_z[x]) st->col_z[x] = (uint16_t)z_world;
                if (st->open_cols > 0u) st->open_cols--;
            }
            p_fc = fc; p_ff = ff; p_bc = bc; p_bf = bf; has_prev = 1;
        }
    }
}

static int portal_aabb_visible(const portal_state_t *st, uint16_t node_idx) {
    if (!st->aabbs || node_idx >= st->n_aabbs) return 1;
    coproc_portal_aabb_t b;
    memcpy(&b, st->aabbs + (uint32_t)node_idx * sizeof(b), sizeof(b));
    if (st->cmd.cam_x >= b.min_x && st->cmd.cam_x <= b.max_x &&
        st->cmd.cam_y >= b.min_y && st->cmd.cam_y <= b.max_y) return 1;
    int16_t cx[4] = { b.min_x, b.max_x, b.min_x, b.max_x };
    int16_t cy[4] = { b.min_y, b.min_y, b.max_y, b.max_y };
    int any_front = 0, any_near_cross = 0;
    int32_t min_sx = (int32_t)st->vp_w, max_sx = -1;
    for (int i = 0; i < 4; i++) {
        int32_t dx = (int32_t)cx[i] - st->cmd.cam_x;
        int32_t dy = (int32_t)cy[i] - st->cmd.cam_y;
        int32_t vz = (dx * st->cy + dy * st->sy) >> 10;
        if (vz >= st->near_z_q4) {
            any_front = 1;
            int32_t vx = (dx * st->sy - dy * st->cy) >> 10;
            int32_t sx = (int32_t)st->half_w + (int32_t)(((int64_t)vx * st->focal) / vz);
            if (sx < min_sx) min_sx = sx;
            if (sx > max_sx) max_sx = sx;
        } else {
            any_near_cross = 1;
        }
    }
    if (!any_front) return 0;
    if (any_near_cross) return 1;
    if (max_sx < 0 || min_sx >= (int32_t)st->vp_w) return 0;
    int32_t lo = min_sx < 0 ? 0 : min_sx;
    int32_t hi = max_sx >= (int32_t)st->vp_w ? (int32_t)st->vp_w - 1 : max_sx;
    for (int32_t x = lo; x <= hi; x++) {
        if (st->clip_top[x] < st->clip_bot[x]) return 1;
    }
    return 0;
}

static uint16_t portal_prepare_sprites(portal_state_t *st, const uint8_t *spr_data) {
    uint8_t n = st->cmd.sprite_count;
    st->vis_spr_count = 0u;
    if (n == 0u || st->cmd.out_mode == COPROC_PORTAL_OUT_WALL_SPANS) return 0u;
    if (n > 32u) n = 32u;
    uint8_t sh = st->compact ? (st->cmd.z_shift & 7u) : 0u;
    uint8_t vis = 0u;
    for (uint8_t i = 0; i < n; i++) {
        coproc_portal_sprite_t sp;
        memcpy(&sp, spr_data + (size_t)i * sizeof(sp), sizeof(sp));
        int32_t dx = (int32_t)sp.x - st->cmd.cam_x;
        int32_t dy = (int32_t)sp.y - st->cmd.cam_y;
        int32_t vz = (dx * st->cy + dy * st->sy) >> 14;
        if (vz < st->near_z) continue;
        int32_t vx = (dx * st->sy - dy * st->cy) >> 14;
        int32_t hw = (int32_t)sp.half_w << sh;
        int32_t hh = (int32_t)sp.height << sh;
        if (hw < 1) hw = 1;
        if (hh < 1) hh = 1;
        int32_t sx0 = (int32_t)st->half_w + (int32_t)(((int64_t)(vx - hw) * st->focal) / vz);
        int32_t sx1 = (int32_t)st->half_w + (int32_t)(((int64_t)(vx + hw) * st->focal) / vz);
        int32_t sy0 = (int32_t)st->horizon - (int32_t)(((int64_t)(sp.z + hh - st->cmd.cam_z) * st->focal) / vz);
        int32_t sy1 = (int32_t)st->horizon - (int32_t)(((int64_t)(sp.z - st->cmd.cam_z) * st->focal) / vz);
        if (sx0 >= sx1 || sy0 >= sy1) continue;
        if (sx1 <= 0 || sx0 >= (int32_t)st->vp_w || sy1 <= 0 || sy0 >= (int32_t)st->vp_h) continue;
        portal_vis_spr_t vs;
        vs.idx      = i;
        vs.vz       = vz;
        vs.vx       = vx;
        vs.sx0      = (int16_t)(sx0 < -16384 ? -16384 : (sx0 > 16384 ? 16384 : sx0));
        vs.sx1      = (int16_t)(sx1 < -16384 ? -16384 : (sx1 > 16384 ? 16384 : sx1));
        vs.sy0      = (int16_t)(sy0 < -16384 ? -16384 : (sy0 > 16384 ? 16384 : sy0));
        vs.sy1      = (int16_t)(sy1 < -16384 ? -16384 : (sy1 > 16384 ? 16384 : sy1));
        vs.x_lo     = (int16_t)(sx0 < 0 ? 0 : sx0);
        vs.x_hi     = (int16_t)(sx1 > (int32_t)st->vp_w ? (int32_t)st->vp_w - 1 : sx1 - 1);
        vs.clip_off = 0u;
        st->vis_spr[vis] = vs;
        /* Insertion sort descending by depth (back-to-front) */
        for (uint8_t j = vis; j > 0u && st->vis_spr[j].vz > st->vis_spr[j - 1u].vz; j--) {
            portal_vis_spr_t tmp = st->vis_spr[j];
            st->vis_spr[j] = st->vis_spr[j - 1u];
            st->vis_spr[j - 1u] = tmp;
        }
        vis++;
    }
    st->vis_spr_count = vis;
    uint32_t total_cols = 0u;
    for (uint8_t k = 0; k < vis; k++) {
        uint16_t span = (uint16_t)(st->vis_spr[k].x_hi - st->vis_spr[k].x_lo + 1);
        if (total_cols + span > 4096u) {
            st->vis_spr_count = k;
            break;
        }
        st->vis_spr[k].clip_off = (uint16_t)total_cols;
        total_cols += span;
    }
    return (uint16_t)total_cols;
}

static void portal_push_box(portal_state_t *st, int16_t x0, int16_t y0,
                            int16_t x1, int16_t y1, uint8_t col) {
    portal_push_line(st, x0, y0, x1, y0, col);
    portal_push_line(st, x0, y1, x1, y1, col);
    portal_push_line(st, x0, y0, x0, y1, col);
    portal_push_line(st, x1, y0, x1, y1, col);
}

static void portal_render_sprites(portal_state_t *st, const uint8_t *spr_data) {
    uint8_t vis = st->vis_spr_count;
    if (vis == 0u || st->cmd.out_mode == COPROC_PORTAL_OUT_WALL_SPANS) return;
    uint8_t fmt = st->cmd.tex_wh_fmt;
    uint16_t tw = (uint16_t)(8u << (fmt & 3u));
    uint16_t th = (uint16_t)(8u << ((fmt >> 2) & 3u));
    uint8_t bpp = (uint8_t)((fmt >> 4) & 3u);
    int is_flash = (fmt & 0x80u) != 0u;
    uint32_t stride = portal_tex_stride(tw, th, bpp);

    for (uint8_t k = 0; k < vis; k++) {
        const portal_vis_spr_t *vs = &st->vis_spr[k];
        coproc_portal_sprite_t sp;
        memcpy(&sp, spr_data + (size_t)vs->idx * sizeof(sp), sizeof(sp));
        int32_t vz = vs->vz;
        int32_t sx0 = vs->sx0, sx1 = vs->sx1;
        int32_t sy0 = vs->sy0, sy1 = vs->sy1;
        int32_t x_lo = vs->x_lo, x_hi = vs->x_hi;
        int32_t y_lo = sy0 < 0 ? 0 : sy0;
        int32_t y_hi = sy1 > (int32_t)st->vp_h ? (int32_t)st->vp_h - 1 : sy1 - 1;

        if ((sp.flags & COPROC_PSPR_WIRE_BOX) ||
            st->cmd.out_mode == COPROC_PORTAL_OUT_WIRE_LINES ||
            st->cmd.out_mode == COPROC_PORTAL_OUT_FB_WIRE) {
            uint8_t col = sp.material ? sp.material : st->cmd.wire_color;
            int in_run = 0; int16_t rx0 = 0, rx1 = 0;
            for (int32_t x = x_lo; x <= x_hi; x++) {
                if ((uint16_t)vz < st->col_z[x]) {
                    if (!in_run) { rx0 = (int16_t)x; in_run = 1; }
                    rx1 = (int16_t)x;
                } else if (in_run) {
                    portal_push_box(st, rx0, (int16_t)y_lo, rx1, (int16_t)y_hi, col);
                    in_run = 0;
                }
            }
            if (in_run) {
                portal_push_box(st, rx0, (int16_t)y_lo, rx1, (int16_t)y_hi, col);
            }
            continue;
        }

        int use_tex = ((sp.flags & COPROC_PSPR_TEXTURED) != 0u) && (st->tex != NULL || is_flash);
        int key_trans = (sp.flags & COPROC_PSPR_KEY_TRANS) != 0u;
        uint8_t eff = portal_eff_light(255u, vz, 0);
        int32_t sw = sx1 - sx0, sh_px = sy1 - sy0;
        if (sw < 1) sw = 1;
        if (sh_px < 1) sh_px = 1;
        const uint8_t *sp_tex = sp.tex_off ? (st->tex + sp.tex_off) : st->tex;
        uint16_t sp_tex_sz = sp.tex_off
            ? (uint16_t)(st->tex_sz > sp.tex_off ? (uint16_t)(st->tex_sz - sp.tex_off) : 0u)
            : st->tex_sz;
        uint8_t sp_mat = sp.tex_off ? 0u : sp.material;
        for (int32_t x = x_lo; x <= x_hi; x++) {
            int32_t col_y0 = y_lo, col_y1 = y_hi;
            if (st->spr_clip_top) {
                uint16_t co = (uint16_t)(vs->clip_off + (uint16_t)(x - x_lo));
                int32_t sct = (int32_t)st->spr_clip_top[co];
                int32_t scb = (int32_t)st->spr_clip_bot[co] - 1;
                if (sct > col_y0) col_y0 = sct;
                if (scb < col_y1) col_y1 = scb;
                if (col_y0 > col_y1) continue;
            } else {
                if ((uint16_t)vz >= st->col_z[x]) continue;
            }
            if (!use_tex) {
                for (int32_t y = col_y0; y <= col_y1; y++) {
                    fb_put(st->ctx, (int16_t)x, (int16_t)y,
                           portal_shade_px(st, sp.material, eff, 3u, (int16_t)x, (int16_t)y));
                }
            } else {
                uint16_t tu = (uint16_t)(((x - sx0) * (int32_t)tw) / sw);
                if (tu >= tw) tu = (uint16_t)(tw - 1u);
                uint32_t col_base = (uint32_t)tu * th;
                /* Exact 0-division Bresenham vertical stepping: tv_cur == ((y - sy0) * th) / sh_px */
                int32_t tv_num = (col_y0 - sy0) * (int32_t)th;
                int32_t tv_cur = tv_num / sh_px;
                int32_t tv_rem = tv_num - tv_cur * sh_px;
                for (int32_t y = col_y0; y <= col_y1; y++) {
                    uint16_t tv = (tv_cur < (int32_t)th) ? (uint16_t)tv_cur : (uint16_t)(th - 1u);
                    uint8_t raw = portal_fetch_texel(st, sp_tex, sp_tex_sz, is_flash, bpp,
                                                     stride, sp_mat, col_base + tv);
                    if (!key_trans || raw != 0u) {
                        fb_put(st->ctx, (int16_t)x, (int16_t)y,
                               portal_shade_px(st, raw, eff, bpp, (int16_t)x, (int16_t)y));
                    }
                    tv_rem += (int32_t)th;
                    while (tv_rem >= sh_px) { tv_rem -= sh_px; tv_cur++; }
                }
            }
        }
    }
}

static void cmd_portal_render(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                              const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_portal_render_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_portal_render_t cmd;
    memcpy(&cmd, p, sizeof(cmd));
    if (cmd.sprite_count > 32u ||
        hdr->length < sizeof(cmd) + (uint32_t)cmd.sprite_count * sizeof(coproc_portal_sprite_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }

    int is_fb = (cmd.out_mode == COPROC_PORTAL_OUT_FB_WIRE ||
                 cmd.out_mode == COPROC_PORTAL_OUT_FB_SOLID ||
                 cmd.out_mode == COPROC_PORTAL_OUT_FB_TEXTURED);
    if (is_fb && !ctx->fb_pixels) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, 0xFFu); return;
    }

    portal_state_t st;
    memset(&st, 0, sizeof(st));
    st.ctx = ctx;
    st.cmd = cmd;
    st.compact = (cmd.flags & COPROC_PORTAL_FMT_COMPACT) != 0u;

    uint16_t vsz = 0, nsz = 0, lsz = 0, ssz = 0, csz = 0;
    st.verts   = slot_ptr(ctx, cmd.vert_slot, &vsz);
    st.nodes   = slot_ptr(ctx, cmd.node_slot, &nsz);
    st.leaves  = slot_ptr(ctx, cmd.leaf_slot, &lsz);
    st.segs    = slot_ptr(ctx, cmd.seg_slot, &ssz);
    st.sectors = slot_ptr(ctx, cmd.sector_slot, &csz);
    if (!st.verts || !st.nodes || !st.leaves || !st.segs || !st.sectors) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.vert_slot); return;
    }
    st.n_verts   = (uint16_t)(vsz / sizeof(coproc_portal_vert_t));
    st.n_nodes   = (uint16_t)(nsz / (st.compact ? sizeof(coproc_portal_node9_t) : sizeof(coproc_plane_node_t)));
    st.n_leaves  = st.compact ? (uint16_t)(lsz >= 4u ? (lsz / 2u) - 1u : 0u)
                              : (uint16_t)(lsz / sizeof(coproc_portal_leaf4_t));
    st.n_segs    = (uint16_t)(ssz / (st.compact ? sizeof(coproc_portal_seg6_t) : sizeof(coproc_portal_seg8_t)));
    st.n_sectors = (uint16_t)(csz / (st.compact ? sizeof(coproc_portal_sec4_t) : sizeof(coproc_portal_sec8_t)));
    if (st.n_verts == 0u || st.n_leaves == 0u || st.n_segs == 0u || st.n_sectors == 0u) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, cmd.seg_slot); return;
    }

    if (cmd.aabb_slot != 0xFFu) {
        uint16_t asz = 0;
        st.aabbs = slot_ptr(ctx, cmd.aabb_slot, &asz);
        if (st.aabbs) st.n_aabbs = (uint16_t)(asz / sizeof(coproc_portal_aabb_t));
    }
    if (cmd.tex_slot != 0xFFu) st.tex = slot_ptr(ctx, cmd.tex_slot, &st.tex_sz);
    if (cmd.flat_slot != 0xFFu) {
        st.flat = slot_ptr(ctx, cmd.flat_slot, &st.flat_sz);
    } else if (cmd.flags & COPROC_PORTAL_FLAG_TEX_FLATS) {
        st.flat = st.tex; st.flat_sz = st.tex_sz;
    }
    if (cmd.sky_slot != 0xFFu) st.sky = slot_ptr(ctx, cmd.sky_slot, &st.sky_sz);
    if (cmd.pal_slot != 0xFFu) st.pal = slot_ptr(ctx, cmd.pal_slot, &st.pal_sz);

    uint16_t w = cmd.vp_w ? cmd.vp_w : (is_fb ? ctx->fb_w : 128u);
    COPROC_ADD_CYC(ctx, COPROC_CYC_FB_PORTAL_BASE +
                   (uint32_t)w * (uint32_t)(cmd.vp_h ? cmd.vp_h : (is_fb ? ctx->fb_h : 96u)) *
                   (cmd.out_mode == COPROC_PORTAL_OUT_FB_TEXTURED ? COPROC_CYC_FB_PORTAL_SHADE_PX : 24u));
    uint16_t h = cmd.vp_h ? cmd.vp_h : (is_fb ? ctx->fb_h : 64u);
    if (is_fb) {
        if (w > ctx->fb_w) w = ctx->fb_w;
        if (h > ctx->fb_h) h = ctx->fb_h;
    }
    if (w > 256u) w = 256u;
    if (h > 256u) h = 256u;
    if (w == 0u || h == 0u) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    st.vp_w = w; st.vp_h = h;
    st.half_w = (int16_t)(w >> 1);
    st.half_h = (int16_t)(h >> 1);
    st.horizon = (int16_t)(st.half_h + cmd.pitch_px);
    st.focal = cmd.focal ? (int32_t)cmd.focal : (int32_t)st.half_w;
    st.near_z = cmd.near_z > 0u ? (int32_t)cmd.near_z : 4;
    st.near_z_q4 = st.near_z << 4;
    st.cy = cos_q14(cmd.yaw);
    st.sy = sin_q14(cmd.yaw);
    st.open_cols = w;
#ifdef UN_COPROC_XTENSA_ASM
    st.shade_cfg = (uint32_t)st.pal_sz |
                   ((uint32_t)cmd.light_bands << 16) |
                   ((cmd.flags & COPROC_PORTAL_FLAG_DITHER) ? (1u << 26) : 0u) |
                   (fb_is_2bpp(ctx) ? (1u << 27) : 0u);
    st.fast_wall8 = (uint8_t)(!(cmd.tex_wh_fmt & 0x80u) &&
                    (((cmd.tex_wh_fmt >> 4) & 3u) == 3u) &&
                    !((cmd.flags & COPROC_PORTAL_FLAG_WRITE_Z) && ctx->fb_zbuf) &&
                    !(cmd.flags & COPROC_PORTAL_FLAG_DITHER) &&
                    st.tex != NULL && fb_is_8bpp_replace(ctx) &&
                    ctx->clip_x0 <= 0 && ctx->clip_x1 >= (int16_t)w &&
                    ctx->clip_y0 <= 0 && ctx->clip_y1 >= (int16_t)h &&
                    ctx->fb_w <= 1023u);
#endif

    /* Pre-project sprites so BSP seg traversal can record per-column vertical portal clips */
    uint16_t spr_clip_cols = 0u;
    if (cmd.sprite_count > 0u) {
        spr_clip_cols = portal_prepare_sprites(&st, p + sizeof(cmd));
    }
    int use_spr_clip = (spr_clip_cols > 0u) &&
                       (cmd.out_mode == COPROC_PORTAL_OUT_FB_SOLID ||
                        cmd.out_mode == COPROC_PORTAL_OUT_FB_TEXTURED);

    /* Allocate transient per-column / per-row workspace (0 B static BSS, low stack) */
    size_t base_work = (size_t)w * 6u + (size_t)h * 2u;
    size_t work_bytes = base_work + (use_spr_clip ? ((size_t)spr_clip_cols * 2u) : 0u);
    uint8_t *work = (uint8_t *)cp_alloc(ctx, work_bytes);
    if (!work) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)work_bytes); return;
    }
    st.clip_top = (int16_t *)work;
    st.clip_bot = (int16_t *)(work + (size_t)w * 2u);
    st.col_z    = (uint16_t *)(work + (size_t)w * 4u);
    st.inv_row  = (uint16_t *)(work + (size_t)w * 6u);
    if (use_spr_clip) {
        st.spr_clip_top = work + base_work;
        st.spr_clip_bot = work + base_work + spr_clip_cols;
        memset(st.spr_clip_top, 0, spr_clip_cols);
        memset(st.spr_clip_bot, (int)(h > 255u ? 255u : h), spr_clip_cols);
    }
    for (uint16_t x = 0; x < w; x++) {
        st.clip_top[x] = 0;
        st.clip_bot[x] = (int16_t)h;
        st.col_z[x] = 0xFFFFu;
    }
    st.inv_row[0] = 0xFFFFu;
    for (uint16_t dy = 1u; dy < h; dy++) {
        uint32_t iv = 65536u / dy;
        st.inv_row[dy] = (uint16_t)(iv > 0xFFFFu ? 0xFFFFu : iv);
    }

    if (cmd.out_mode == COPROC_PORTAL_OUT_WIRE_LINES) {
        st.out_stride = (cmd.flags & COPROC_PORTAL_FLAG_LINE_COL) ? 5u : 4u;
        uint16_t cap = (uint16_t)((COPROC_MAX_PAYLOAD - sizeof(coproc_rsp_line_list_t)) / st.out_stride);
        st.out_max = (cmd.max_lines && cmd.max_lines < cap) ? cmd.max_lines : cap;
        st.out_buf = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_line_list_t) +
                                         (uint32_t)st.out_max * st.out_stride);
        if (!st.out_buf) {
            cp_free(ctx, work);
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, st.out_max); return;
        }
    } else if (cmd.out_mode == COPROC_PORTAL_OUT_WALL_SPANS) {
        uint16_t cap = (uint16_t)((COPROC_MAX_PAYLOAD - 2u) / sizeof(coproc_wall_span_t));
        st.out_max = (cmd.max_lines && cmd.max_lines < cap) ? cmd.max_lines : cap;
        st.out_buf = ensure_scratch(ctx, 2u + (uint32_t)st.out_max * sizeof(coproc_wall_span_t));
        if (!st.out_buf) {
            cp_free(ctx, work);
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, st.out_max); return;
        }
    } else if (is_fb && (cmd.flags & COPROC_PORTAL_FLAG_CLEAR_FB)) {
        fb_clear_all(ctx, ctx->fb_clear);
    }

    /* Iterative front-to-back BSP traversal */
    uint16_t bsp_stack[64];
    uint8_t sp = 0u;
    uint16_t nid = cmd.root_node;
    int check_aabb = 0;

    for (uint32_t guard = 0; guard < 4096u; guard++) {
        int is_leaf = st.compact ? ((nid & COPROC_PNODE9_LEAF) != 0u)
                                 : (((int16_t)nid) < 0);
        if (check_aabb && !is_leaf) {
            check_aabb = 0;
            if (!portal_aabb_visible(&st, nid)) {
                if (sp == 0u) break;
                nid = bsp_stack[--sp];
                check_aabb = 1;
                continue;
            }
        }
        check_aabb = 0;

        if (is_leaf) {
            uint16_t lidx = st.compact ? (uint16_t)(nid & 0x07FFu)
                                       : (uint16_t)(~(int16_t)nid);
            if (lidx < st.n_leaves) {
                uint16_t first = 0u, end = 0u;
                if (st.compact) {
                    first = rd_u16(st.leaves + (uint32_t)lidx * 2u);
                    end   = rd_u16(st.leaves + (uint32_t)(lidx + 1u) * 2u);
                } else {
                    coproc_portal_leaf4_t lf;
                    memcpy(&lf, st.leaves + (uint32_t)lidx * sizeof(lf), sizeof(lf));
                    first = lf.first_seg;
                    end   = (uint16_t)(first + lf.seg_count);
                }
                if (end > st.n_segs) end = st.n_segs;
                for (uint16_t si = first; si < end && st.open_cols > 0u; si++) {
                    portal_render_seg(&st, si);
                }
            }
            if (st.open_cols == 0u || sp == 0u) break;
            nid = bsp_stack[--sp];
            check_aabb = 1;
            continue;
        }

        if (nid >= st.n_nodes) {
            if (sp == 0u) break;
            nid = bsp_stack[--sp];
            check_aabb = 1;
            continue;
        }

        uint16_t near_c, far_c;
        if (st.compact) {
            coproc_portal_node9_t nd;
            memcpy(&nd, st.nodes + (uint32_t)nid * sizeof(nd), sizeof(nd));
            int32_t cross = (int32_t)nd.dy * ((int32_t)cmd.cam_x - nd.x) -
                            (int32_t)nd.dx * ((int32_t)cmd.cam_y - nd.y);
            uint16_t c0 = (uint16_t)(nd.c0_lo | ((uint16_t)(nd.c_hi & 0x0Fu) << 8));
            uint16_t c1 = (uint16_t)(nd.c1_lo | ((uint16_t)(nd.c_hi >> 4) << 8));
            near_c = (cross > 0) ? c0 : c1;
            far_c  = (cross > 0) ? c1 : c0;
        } else {
            coproc_plane_node_t nd;
            memcpy(&nd, st.nodes + (uint32_t)nid * sizeof(nd), sizeof(nd));
            int64_t side = (int64_t)nd.nx * cmd.cam_x + (int64_t)nd.ny * cmd.cam_y - nd.d;
            near_c = (side >= 0) ? (uint16_t)nd.front : (uint16_t)nd.back;
            far_c  = (side >= 0) ? (uint16_t)nd.back  : (uint16_t)nd.front;
        }
        if (sp < 64u) bsp_stack[sp++] = far_c;
        nid = near_c;
    }

    /* Fill any remaining open sky pixels above horizon when skybox is enabled */
    if ((cmd.out_mode == COPROC_PORTAL_OUT_FB_SOLID ||
         cmd.out_mode == COPROC_PORTAL_OUT_FB_TEXTURED) &&
        cmd.sky_slot != 0xFFu && st.open_cols > 0u) {
        for (uint16_t x = 0; x < w; x++) {
            int16_t ct = st.clip_top[x], cb = st.clip_bot[x];
            if (ct >= cb) continue;
            int16_t sky_end = (st.horizon < cb) ? st.horizon : cb;
            if (sky_end > ct) portal_draw_sky_col(&st, (int16_t)x, ct, sky_end);
        }
    }

    /* Render optional trailing depth-clipped billboards */
    if (cmd.sprite_count > 0u) {
        portal_render_sprites(&st, p + sizeof(cmd));
    }

    cp_free(ctx, work);

    if (cmd.out_mode == COPROC_PORTAL_OUT_WIRE_LINES) {
        coproc_rsp_line_list_t rsp = { st.out_count, st.out_stride, st.truncated };
        memcpy(st.out_buf, &rsp, sizeof(rsp));
        fn(ctx->plat.user, COPROC_RSP_LINE_LIST, hdr->seq, st.out_buf,
           (uint16_t)(sizeof(rsp) + (uint32_t)st.out_count * st.out_stride));
    } else if (cmd.out_mode == COPROC_PORTAL_OUT_WALL_SPANS) {
        wr_u16(st.out_buf, st.out_count);
        fn(ctx->plat.user, COPROC_RSP_SPAN_LIST, hdr->seq, st.out_buf,
           (uint16_t)(2u + (uint32_t)st.out_count * sizeof(coproc_wall_span_t)));
    } else if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
        fn(ctx->plat.user, COPROC_RSP_ACK, hdr->seq, NULL, 0);
    }
}

/* =========================================================================
 * Generic Lockstep / Rollback Input Collector (COPROC_CMD_LOCKSTEP = 0x1D)
 * ========================================================================= */
typedef struct coproc_lockstep_s {
    uint8_t  num_seats;
    uint8_t  input_bytes;
    uint8_t  local_mask;
    uint8_t  active_mask;
    uint8_t  flags;
    uint8_t  vm_slot;
    uint8_t  input_delay;
    uint8_t  pad0;
    uint16_t vm_off;
    uint16_t pad1;
    uint32_t local_tick;
    uint32_t play_tick;
    uint32_t confirmed_tick;
    uint32_t mispredict_tick;
    uint32_t r_tick[COPROC_LS_RING_DEPTH];
    uint8_t  r_present[COPROC_LS_RING_DEPTH];
    uint8_t  r_predicted[COPROC_LS_RING_DEPTH];
    uint8_t  r_played[COPROC_LS_RING_DEPTH];
    uint8_t  r_data[COPROC_LS_RING_DEPTH][COPROC_LS_MAX_SEATS * COPROC_LS_MAX_INPUT];
    uint8_t  last_input[COPROC_LS_MAX_SEATS * COPROC_LS_MAX_INPUT];
} coproc_lockstep_t;

static void ls_prepare_slot(coproc_lockstep_t *ls, uint32_t t) {
    uint8_t s = (uint8_t)(t & (COPROC_LS_RING_DEPTH - 1u));
    if (ls->r_tick[s] != t) {
        ls->r_tick[s] = t;
        ls->r_present[s] = 0u;
        ls->r_predicted[s] = 0u;
        ls->r_played[s] = 0u;
        memset(ls->r_data[s], 0, (size_t)ls->num_seats * ls->input_bytes);
    }
}

static void ls_advance_confirmed(coproc_lockstep_t *ls) {
    uint32_t next = (ls->confirmed_tick == 0xFFFFFFFFu) ? 0u : (ls->confirmed_tick + 1u);
    for (uint8_t guard = 0u; guard < COPROC_LS_RING_DEPTH; guard++) {
        uint8_t s = (uint8_t)(next & (COPROC_LS_RING_DEPTH - 1u));
        if (ls->r_tick[s] != next) break;
        if ((ls->r_present[s] & ls->active_mask) != ls->active_mask) break;
        ls->confirmed_tick = next;
        next++;
    }
}

static void ls_fill_rsp(const coproc_lockstep_t *ls, coproc_rsp_lockstep_t *rsp,
                        uint8_t status, uint32_t tick, uint8_t pred_mask) {
    uint8_t s = (uint8_t)(tick & (COPROC_LS_RING_DEPTH - 1u));
    rsp->status          = status;
    rsp->active_mask     = ls->active_mask;
    rsp->present_mask    = (ls->r_tick[s] == tick) ? ls->r_present[s] : 0u;
    rsp->predicted_mask  = pred_mask;
    rsp->confirmed_tick  = ls->confirmed_tick;
    rsp->play_tick       = tick;
    rsp->mispredict_tick = ls->mispredict_tick;
}

static void cmd_lockstep(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                         const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_lockstep_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_lockstep_t cmd; memcpy(&cmd, p, sizeof(cmd));
    const uint8_t *tail = p + sizeof(cmd);
    uint16_t tail_len = (uint16_t)(hdr->length - sizeof(cmd));

    if (cmd.op == COPROC_LS_OP_CFG) {
        if (cmd.arg0 == 0u) {
            cp_free(ctx, ctx->lockstep);
            ctx->lockstep = NULL;
            if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
                coproc_rsp_lockstep_t rsp = { COPROC_LS_ST_OK, 0u, 0u, 0u, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu };
                fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            }
            return;
        }
        if (cmd.arg0 > COPROC_LS_MAX_SEATS || cmd.arg1 == 0u || cmd.arg1 > COPROC_LS_MAX_INPUT) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, cmd.arg0); return;
        }
        if (!ctx->lockstep) {
            ctx->lockstep = (coproc_lockstep_t *)cp_alloc(ctx, sizeof(coproc_lockstep_t));
            if (!ctx->lockstep) {
                send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, (uint16_t)sizeof(coproc_lockstep_t)); return;
            }
        }
        coproc_lockstep_t *ls = ctx->lockstep;
        memset(ls, 0, sizeof(*ls));
        for (uint8_t i = 0u; i < COPROC_LS_RING_DEPTH; i++) ls->r_tick[i] = 0xFFFFFFFFu;
        uint8_t all_mask = (uint8_t)((1u << cmd.arg0) - 1u);
        ls->num_seats       = cmd.arg0;
        ls->input_bytes     = cmd.arg1;
        ls->local_mask      = (uint8_t)(cmd.mask0 & all_mask);
        ls->active_mask     = (uint8_t)((cmd.mask1 ? cmd.mask1 : all_mask) & all_mask);
        ls->flags           = cmd.flags;
        ls->input_delay     = (uint8_t)(cmd.tick & 0xFFu);
        if (ls->input_delay > 8u) ls->input_delay = 8u;
        ls->vm_slot         = (uint8_t)((cmd.tick >> 8) & 0xFFu);
        ls->vm_off          = cmd.aux;
        ls->confirmed_tick  = 0xFFFFFFFFu;
        ls->mispredict_tick = 0xFFFFFFFFu;
        /* Pre-seed zero inputs for initial delay ticks [0..input_delay-1] */
        for (uint8_t d = 0u; d < ls->input_delay; d++) {
            ls_prepare_slot(ls, d);
            ls->r_present[d & (COPROC_LS_RING_DEPTH - 1u)] = all_mask;
        }
        ls_advance_confirmed(ls);
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
            coproc_rsp_lockstep_t rsp;
            ls_fill_rsp(ls, &rsp, COPROC_LS_ST_OK, ls->play_tick, 0u);
            fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        }
        return;
    }

    coproc_lockstep_t *ls = ctx->lockstep;
    if (!ls) {
        send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_SLOT, 0u); return;
    }

    if (cmd.op == COPROC_LS_OP_PUSH_LOCAL) {
        uint8_t smask = cmd.mask0 ? cmd.mask0 : ls->local_mask;
        uint32_t t = (cmd.tick == 0xFFFFFFFFu) ? (ls->local_tick++ + ls->input_delay) : cmd.tick;
        ls_prepare_slot(ls, t);
        uint8_t s = (uint8_t)(t & (COPROC_LS_RING_DEPTH - 1u));
        uint16_t off = 0u;
        for (uint8_t seat = 0u; seat < ls->num_seats; seat++) {
            if (!(smask & (1u << seat))) continue;
            if ((uint16_t)(tail_len - off) < ls->input_bytes) {
                send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, tail_len); return;
            }
            memcpy(ls->r_data[s] + (size_t)seat * ls->input_bytes, tail + off, ls->input_bytes);
            memcpy(ls->last_input + (size_t)seat * ls->input_bytes, tail + off, ls->input_bytes);
            ls->r_present[s] |= (uint8_t)(1u << seat);
            off = (uint16_t)(off + ls->input_bytes);
        }
        ls_advance_confirmed(ls);
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
            coproc_rsp_lockstep_t rsp;
            ls_fill_rsp(ls, &rsp, COPROC_LS_ST_OK, ls->play_tick, 0u);
            fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        }
        return;
    }

    if (cmd.op == COPROC_LS_OP_PUSH_REMOTE) {
        uint8_t seat = cmd.arg0;
        if (seat >= ls->num_seats || tail_len < ls->input_bytes) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, seat); return;
        }
        uint32_t t = cmd.tick;
        uint8_t st = COPROC_LS_ST_OK;
        /* Ignore inputs older than the ring window relative to play_tick */
        if (ls->play_tick <= COPROC_LS_RING_DEPTH || t + COPROC_LS_RING_DEPTH > ls->play_tick) {
            ls_prepare_slot(ls, t);
            uint8_t s = (uint8_t)(t & (COPROC_LS_RING_DEPTH - 1u));
            uint8_t *slot_seat = ls->r_data[s] + (size_t)seat * ls->input_bytes;
            if (ls->r_played[s] && (ls->r_predicted[s] & (1u << seat))) {
                if (memcmp(slot_seat, tail, ls->input_bytes) != 0) {
                    st = COPROC_LS_ST_MISPREDICT;
                    if (ls->mispredict_tick == 0xFFFFFFFFu || t < ls->mispredict_tick) {
                        ls->mispredict_tick = t;
                    }
                }
                ls->r_predicted[s] &= (uint8_t)~(1u << seat);
            }
            memcpy(slot_seat, tail, ls->input_bytes);
            memcpy(ls->last_input + (size_t)seat * ls->input_bytes, tail, ls->input_bytes);
            ls->r_present[s] |= (uint8_t)(1u << seat);
            ls_advance_confirmed(ls);
        }
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
            coproc_rsp_lockstep_t rsp;
            ls_fill_rsp(ls, &rsp, st, ls->play_tick, 0u);
            fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        }
        return;
    }

    if (cmd.op == COPROC_LS_OP_POP_FRAME) {
        uint32_t t = ls->play_tick;
        ls_prepare_slot(ls, t);
        uint8_t s = (uint8_t)(t & (COPROC_LS_RING_DEPTH - 1u));
        uint8_t miss = (uint8_t)(ls->active_mask & (uint8_t)~ls->r_present[s]);
        uint8_t eff_flags = (uint8_t)(ls->flags | cmd.flags);
        uint8_t st = COPROC_LS_ST_OK;
        uint8_t pred = 0u;
        if (miss != 0u) {
            if (!(eff_flags & COPROC_LS_FLAG_PREDICT)) {
                coproc_rsp_lockstep_t rsp;
                ls_fill_rsp(ls, &rsp, COPROC_LS_ST_WAIT, t, 0u);
                fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
            for (uint8_t seat = 0u; seat < ls->num_seats; seat++) {
                if (miss & (1u << seat)) {
                    memcpy(ls->r_data[s] + (size_t)seat * ls->input_bytes,
                           ls->last_input + (size_t)seat * ls->input_bytes, ls->input_bytes);
                }
            }
            ls->r_predicted[s] |= miss;
            pred = miss;
            st = COPROC_LS_ST_PREDICTED;
        }
        ls->r_played[s] = 1u;
        uint16_t fbytes = (uint16_t)((uint16_t)ls->num_seats * ls->input_bytes);
        if (eff_flags & COPROC_LS_FLAG_COMMIT_VM) {
            uint8_t vslot = cmd.mask1 ? cmd.mask1 : ls->vm_slot;
            uint16_t voff = cmd.aux ? cmd.aux : ls->vm_off;
            uint16_t vsz = 0u;
            uint8_t *vp = slot_ptr(ctx, vslot, &vsz);
            if (vp && (uint32_t)voff + fbytes <= vsz) {
                memcpy(vp + voff, ls->r_data[s], fbytes);
            }
        }
        ls->play_tick = t + 1u;
        uint8_t *out = ensure_scratch(ctx, (uint32_t)sizeof(coproc_rsp_lockstep_t) + fbytes);
        if (!out) { send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_ARENA_OOM, fbytes); return; }
        coproc_rsp_lockstep_t rsp;
        ls_fill_rsp(ls, &rsp, st, t, pred);
        memcpy(out, &rsp, sizeof(rsp));
        memcpy(out + sizeof(rsp), ls->r_data[s], fbytes);
        fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, out, (uint16_t)(sizeof(rsp) + fbytes));
        return;
    }

    if (cmd.op == COPROC_LS_OP_SET_ACTIVE) {
        uint8_t all_mask = (uint8_t)((1u << ls->num_seats) - 1u);
        ls->active_mask = (uint8_t)(cmd.mask1 & all_mask);
        ls_advance_confirmed(ls);
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
            coproc_rsp_lockstep_t rsp;
            ls_fill_rsp(ls, &rsp, COPROC_LS_ST_OK, ls->play_tick, 0u);
            fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        }
        return;
    }

    if (cmd.op == COPROC_LS_OP_POLL) {
        coproc_rsp_lockstep_t rsp;
        ls_fill_rsp(ls, &rsp, COPROC_LS_ST_OK, ls->play_tick, 0u);
        fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_LS_OP_SNAPSHOT) {
        uint16_t slen = (uint16_t)(cmd.tick & 0xFFFFu);
        uint16_t soff = (uint16_t)(cmd.tick >> 16);
        uint16_t src_sz = 0u, snap_sz = 0u;
        uint8_t *src_p  = slot_ptr(ctx, cmd.arg1, &src_sz);
        uint8_t *snap_p = slot_ptr(ctx, cmd.mask0, &snap_sz);
        uint32_t snap_off = (uint32_t)cmd.aux * (uint32_t)slen;
        if (!src_p || !snap_p || slen == 0u ||
            (uint32_t)soff + slen > src_sz || snap_off + slen > snap_sz) {
            send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_LENGTH, slen); return;
        }
        if (cmd.arg0 == 0u) {
            memcpy(snap_p + snap_off, src_p + soff, slen);
        } else {
            memcpy(src_p + soff, snap_p + snap_off, slen);
            if (cmd.flags & 0x80u) {
                if (ls->mispredict_tick != 0xFFFFFFFFu) ls->play_tick = ls->mispredict_tick;
                ls->mispredict_tick = 0xFFFFFFFFu;
            }
        }
        if (!(hdr->flags & COPROC_FLAG_NO_ACK)) {
            coproc_rsp_lockstep_t rsp;
            ls_fill_rsp(ls, &rsp, COPROC_LS_ST_OK, ls->play_tick, 0u);
            fn(ctx->plat.user, COPROC_RSP_LOCKSTEP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        }
    }
}

/* =========================================================================
 * Universal Compressed Save-State Snapshot (COPROC_CMD_STATE_SNAP = 0x1F)
 * Two-pass zero-heap streaming PackBits encoder & CRC32-verified decoder.
 * ========================================================================= */
typedef struct COPROC_PACKED {
    uint8_t  magic[4];    /* "UZSS" */
    uint16_t version;     /* 1 */
    uint16_t slots_mask;  /* bitmask of arena slots stored */
    uint32_t raw_bytes;   /* uncompressed payload bytes */
    uint32_t comp_bytes;  /* compressed PackBits payload bytes */
    uint32_t crc32;       /* IEEE CRC32 of compressed payload */
} snap_file_hdr_t; /* 20 B */

typedef struct COPROC_PACKED {
    uint8_t  engine_kind;
    uint8_t  cpu_mem_slot;
    uint8_t  vm_configured;
    uint8_t  apu_voices;
    uint16_t fb_w;
    uint16_t fb_h;
    uint8_t  scanline_slot;
    uint8_t  scanline_flags;
    uint16_t scanline_off;
    uint16_t scanline_count;
    uint8_t  mmio_enabled;
    uint8_t  mmio_apu_flags;
    uint16_t mmio_pad0, mmio_pad1;
    uint32_t mmio_base;
    uint32_t mmio_frame_tick;
    uint16_t mmio_apu_lo, mmio_apu_hi;
} snap_core_t; /* 32 B */

typedef struct {
    coproc_ctx_t *ctx;
    int           dry_run;
    int           to_flash;
    uint8_t      *dst;
    uint32_t      dst_cap;
    uint32_t      flash_off;
    uint32_t      out_pos;
    uint32_t      raw_total;
    uint32_t      crc;
    int           err;
    uint8_t       raw_buf[128];
    uint16_t      raw_len;
    uint8_t       fbuf[128];
    uint16_t      flen;
} snap_writer_t;

static void snap_emit_out(snap_writer_t *w, const uint8_t *data, uint16_t len, int hash_crc) {
    if (w->err || !len) return;
    if (hash_crc) w->crc = crc32_ieee_update(w->crc, data, len);
    if (w->out_pos + len > w->dst_cap) { w->err = COPROC_SNAP_ERR_OOM; return; }
    if (!w->dry_run) {
        if (!w->to_flash) {
            memcpy(w->dst + w->out_pos, data, len);
        } else {
            uint16_t p = 0u;
            while (p < len) {
                uint16_t space = (uint16_t)(sizeof(w->fbuf) - w->flen);
                uint16_t take = (uint16_t)((len - p < space) ? (len - p) : space);
                memcpy(w->fbuf + w->flen, data + p, take);
                w->flen = (uint16_t)(w->flen + take);
                p = (uint16_t)(p + take);
                if (w->flen == sizeof(w->fbuf)) {
                    uint32_t fpos = w->flash_off + (w->out_pos + p - w->flen);
                    if (w->ctx->plat.flash_write_fn(w->ctx->plat.user, fpos, w->fbuf, w->flen) != 0) {
                        w->err = COPROC_SNAP_ERR_IO;
                        return;
                    }
                    w->flen = 0u;
                }
            }
        }
    }
    w->out_pos += len;
}

static void snap_flush_raw(snap_writer_t *w) {
    if (w->err || w->raw_len == 0u) return;
    uint16_t ip = 0u, len = w->raw_len;
    const uint8_t *s = w->raw_buf;
    while (ip < len && !w->err) {
        uint16_t run = 1u;
        while (ip + run < len && run < 128u && s[ip + run] == s[ip]) run++;
        if (run >= 3u) {
            uint8_t pair[2] = { (uint8_t)(257u - run), s[ip] };
            snap_emit_out(w, pair, 2u, 1);
            ip = (uint16_t)(ip + run);
        } else {
            uint16_t start = ip, lit = 0u;
            while (ip < len && lit < 128u) {
                uint16_t r2 = 1u;
                while (ip + r2 < len && r2 < 3u && s[ip + r2] == s[ip]) r2++;
                if (r2 >= 3u) break;
                ip++; lit++;
            }
            uint8_t hdr_b = (uint8_t)(lit - 1u);
            snap_emit_out(w, &hdr_b, 1u, 1);
            snap_emit_out(w, s + start, lit, 1);
        }
    }
    w->raw_len = 0u;
}

static void snap_write_raw(snap_writer_t *w, const void *data, uint32_t len) {
    const uint8_t *p = (const uint8_t *)data;
    while (len > 0u && !w->err) {
        uint16_t space = (uint16_t)(sizeof(w->raw_buf) - w->raw_len);
        uint16_t take = (len < space) ? (uint16_t)len : space;
        memcpy(w->raw_buf + w->raw_len, p, take);
        w->raw_len = (uint16_t)(w->raw_len + take);
        w->raw_total += take;
        p += take;
        len -= take;
        if (w->raw_len == sizeof(w->raw_buf)) snap_flush_raw(w);
    }
}

static void snap_finish_writer(snap_writer_t *w) {
    snap_flush_raw(w);
    if (!w->err && !w->dry_run && w->to_flash && w->flen > 0u) {
        uint32_t fpos = w->flash_off + (w->out_pos - w->flen);
        if (w->ctx->plat.flash_write_fn(w->ctx->plat.user, fpos, w->fbuf, w->flen) != 0) {
            w->err = COPROC_SNAP_ERR_IO;
        }
        w->flen = 0u;
    }
}

static uint32_t snap_cpu_struct_size(uint8_t ek) {
    switch (ek) {
        case COPROC_ENGINE_6502:   return (uint32_t)sizeof(coproc_6502_t);
        case COPROC_ENGINE_Z80:    return (uint32_t)sizeof(coproc_z80_t);
        case COPROC_ENGINE_68000:  return (uint32_t)sizeof(coproc_68k_t);
        case COPROC_ENGINE_CP1610: return (uint32_t)sizeof(coproc_cp1610_t);
        case COPROC_ENGINE_6809:   return (uint32_t)sizeof(coproc_6809_t);
        default:                   return 0u;
    }
}

static void snap_serialize_all(coproc_ctx_t *ctx, uint16_t slots_mask, snap_writer_t *w) {
    snap_core_t core;
    memset(&core, 0, sizeof(core));
    core.engine_kind = ctx->engine_kind;
    core.cpu_mem_slot = ctx->cpu_mem_slot;
    core.vm_configured = ctx->vm_configured;
    core.apu_voices = ctx->apu ? ctx->apu->num_voices : 0u;
    core.fb_w = ctx->fb_w;
    core.fb_h = ctx->fb_h;
    core.scanline_slot = ctx->scanline_slot;
    core.scanline_flags = ctx->scanline_flags;
    core.scanline_off = ctx->scanline_off;
    core.scanline_count = ctx->scanline_count;
    core.mmio_enabled = ctx->mmio.enabled;
    core.mmio_apu_flags = ctx->mmio.apu_mmio_flags;
    core.mmio_pad0 = ctx->mmio.pad0;
    core.mmio_pad1 = ctx->mmio.pad1;
    core.mmio_base = ctx->mmio.base;
    core.mmio_frame_tick = ctx->mmio.frame_tick;
    core.mmio_apu_lo = ctx->mmio.apu_mmio_lo;
    core.mmio_apu_hi = ctx->mmio.apu_mmio_hi;
    snap_write_raw(w, &core, sizeof(core));

    uint32_t csz = snap_cpu_struct_size(ctx->engine_kind);
    if (csz) snap_write_raw(w, &ctx->exec, csz);
    if (ctx->vm_configured) snap_write_raw(w, &ctx->vm, sizeof(ctx->vm));
    if (ctx->apu && ctx->apu->num_voices) {
        snap_write_raw(w, &ctx->apu->master_vol, 1u);
        snap_write_raw(w, &ctx->apu->mmio_psg_latch, 1u);
        snap_write_raw(w, ctx->apu->mmio_psg_tone, sizeof(ctx->apu->mmio_psg_tone));
        snap_write_raw(w, ctx->apu->mmio_psg_reg, sizeof(ctx->apu->mmio_psg_reg));
        snap_write_raw(w, ctx->apu->mmio_lohi_lo, sizeof(ctx->apu->mmio_lohi_lo));
        snap_write_raw(w, ctx->apu->voices, (uint32_t)ctx->apu->num_voices * sizeof(coproc_apu_voice_t));
    }
    for (uint8_t s = 0u; s < COPROC_MAX_ARENA_SLOTS; s++) {
        if (!(slots_mask & (uint16_t)(1u << s))) continue;
        uint16_t ssz = 0u;
        const uint8_t *sp = slot_ptr(ctx, s, &ssz);
        uint8_t shdr[4] = { s, ctx->slots[s].buf_type, (uint8_t)(ssz & 0xFFu), (uint8_t)(ssz >> 8) };
        snap_write_raw(w, shdr, 4u);
        if (sp && ssz) snap_write_raw(w, sp, ssz);
    }
}

typedef struct {
    coproc_ctx_t *ctx;
    int           from_flash;
    const uint8_t *src;
    uint32_t      flash_off;
    uint32_t      comp_len;
    uint32_t      in_pos;
    uint8_t       fbuf[128];
    uint16_t      fpos, flen;
    uint8_t       mode; /* 0=idle, 1=literal, 2=repeat */
    uint16_t      rem;
    uint8_t       rep_byte;
    int           err;
} snap_reader_t;

static int snap_next_comp_byte(snap_reader_t *r, uint8_t *out) {
    if (r->err || r->in_pos >= r->comp_len) { r->err = COPROC_SNAP_ERR_BAD_HDR; return 0; }
    if (!r->from_flash) {
        *out = r->src[r->in_pos++];
        return 1;
    }
    if (r->fpos >= r->flen) {
        uint32_t left = r->comp_len - r->in_pos;
        uint16_t take = (left < sizeof(r->fbuf)) ? (uint16_t)left : (uint16_t)sizeof(r->fbuf);
        if (r->ctx->plat.flash_read_fn(r->ctx->plat.user, r->flash_off + r->in_pos, r->fbuf, take) != 0) {
            r->err = COPROC_SNAP_ERR_IO;
            return 0;
        }
        r->fpos = 0u;
        r->flen = take;
    }
    *out = r->fbuf[r->fpos++];
    r->in_pos++;
    return 1;
}

static int snap_read_raw(snap_reader_t *r, void *dst, uint32_t len) {
    uint8_t *out = (uint8_t *)dst;
    uint32_t got = 0u;
    while (got < len && !r->err) {
        if (r->rem == 0u) {
            uint8_t tok = 0u;
            if (!snap_next_comp_byte(r, &tok)) return 0;
            if (tok == 0x80u) continue;
            if (tok < 0x80u) {
                r->mode = 1u;
                r->rem = (uint16_t)(tok + 1u);
            } else {
                r->mode = 2u;
                r->rem = (uint16_t)(257u - tok);
                if (!snap_next_comp_byte(r, &r->rep_byte)) return 0;
            }
        }
        if (r->mode == 1u) {
            uint8_t b = 0u;
            if (!snap_next_comp_byte(r, &b)) return 0;
            if (out) out[got] = b;
            got++;
            r->rem--;
        } else {
            uint32_t take = (len - got < r->rem) ? (len - got) : r->rem;
            if (out) memset(out + got, r->rep_byte, take);
            got += take;
            r->rem = (uint16_t)(r->rem - take);
        }
    }
    return !r->err;
}

static void cmd_state_snap(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                           const uint8_t *p, coproc_send_fn_t fn) {
    if (hdr->length < sizeof(coproc_cmd_state_snap_t)) {
        send_err_len(fn, ctx->plat.user, hdr); return;
    }
    coproc_cmd_state_snap_t cmd; memcpy(&cmd, p, sizeof(cmd));
    coproc_rsp_state_snap_t rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.op = cmd.op;

    if (cmd.op == COPROC_SNAP_OP_SAVE_SLOT || cmd.op == COPROC_SNAP_OP_SAVE_FLASH) {
        int to_flash = (cmd.op == COPROC_SNAP_OP_SAVE_FLASH);
        if (to_flash && !ctx->plat.flash_write_fn) {
            rsp.status = COPROC_SNAP_ERR_IO;
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        if (!to_flash && cmd.dst_slot >= COPROC_MAX_ARENA_SLOTS) {
            rsp.status = COPROC_SNAP_ERR_OOM;
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        uint16_t mask = cmd.slot_mask;
        if (mask == 0u) {
            for (uint8_t s = 0u; s < COPROC_MAX_ARENA_SLOTS; s++) {
                if (ctx->slots[s].size > 0u) mask |= (uint16_t)(1u << s);
            }
        }
        if (!to_flash) mask &= (uint16_t)~(1u << cmd.dst_slot);
        /* Only include allocated slots */
        uint16_t real_mask = 0u;
        for (uint8_t s = 0u; s < COPROC_MAX_ARENA_SLOTS; s++) {
            if ((mask & (uint16_t)(1u << s)) && ctx->slots[s].size > 0u) {
                real_mask |= (uint16_t)(1u << s);
            }
        }

        /* Pass 1: dry-run to compute exact raw_bytes, comp_bytes, crc32 (0 B heap) */
        snap_writer_t w;
        memset(&w, 0, sizeof(w));
        w.ctx = ctx;
        w.dry_run = 1;
        w.dst_cap = 0x7FFFFFFFu;
        w.crc = 0xFFFFFFFFu;
        snap_serialize_all(ctx, real_mask, &w);
        snap_finish_writer(&w);
        uint32_t raw_bytes = w.raw_total;
        uint32_t comp_bytes = w.out_pos;
        uint32_t total_bytes = (uint32_t)sizeof(snap_file_hdr_t) + comp_bytes;
        uint32_t crc = ~w.crc;

        uint32_t limit = cmd.max_bytes;
        uint8_t *slot_dst = NULL;
        if (!to_flash) {
            coproc_arena_slot_t *ds = &ctx->slots[cmd.dst_slot];
            if (ds->allocated && ds->size > 0u) {
                if (total_bytes > ds->size) {
                    rsp.status = COPROC_SNAP_ERR_OOM;
                    rsp.raw_bytes = raw_bytes;
                    rsp.comp_bytes = total_bytes;
                    fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                    return;
                }
                slot_dst = ctx->arena + ds->offset;
                if (!limit || limit > ds->size) limit = ds->size;
            } else {
                uint32_t avail_arena = (ctx->arena && ctx->arena_cap > ctx->arena_used)
                                     ? (ctx->arena_cap - ctx->arena_used) : 0u;
                uint32_t alloc_bytes = total_bytes;
                if (cmd.max_bytes > alloc_bytes && cmd.max_bytes <= 0xFFFFu &&
                    ((cmd.max_bytes + 3u) & ~3u) <= avail_arena) {
                    alloc_bytes = cmd.max_bytes;
                }
                if (alloc_bytes > 0xFFFFu) {
                    rsp.status = COPROC_SNAP_ERR_OOM;
                    rsp.raw_bytes = raw_bytes;
                    rsp.comp_bytes = total_bytes;
                    fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                    return;
                }
                slot_dst = slot_alloc(ctx, cmd.dst_slot, COPROC_BUF_RAW, (uint16_t)alloc_bytes);
                if (!slot_dst) {
                    rsp.status = COPROC_SNAP_ERR_OOM;
                    rsp.raw_bytes = raw_bytes;
                    rsp.comp_bytes = total_bytes;
                    fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                    return;
                }
                if (!limit || limit > ds->size) limit = ds->size;
            }
        }
        if (limit && total_bytes > limit) {
            rsp.status = COPROC_SNAP_ERR_OOM;
            rsp.raw_bytes = raw_bytes;
            rsp.comp_bytes = total_bytes;
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }

        /* Pass 2: emit finalized 20 B "UZSS" header + compressed stream sequentially */
        snap_file_hdr_t fhdr;
        fhdr.magic[0] = 'U'; fhdr.magic[1] = 'Z'; fhdr.magic[2] = 'S'; fhdr.magic[3] = 'S';
        fhdr.version = 1u;
        fhdr.slots_mask = real_mask;
        fhdr.raw_bytes = raw_bytes;
        fhdr.comp_bytes = comp_bytes;
        fhdr.crc32 = crc;

        memset(&w, 0, sizeof(w));
        w.ctx = ctx;
        w.dry_run = 0;
        w.to_flash = to_flash;
        w.dst = slot_dst;
        w.dst_cap = total_bytes;
        w.flash_off = cmd.flash_off;
        w.crc = 0xFFFFFFFFu;
        snap_emit_out(&w, (const uint8_t *)&fhdr, (uint16_t)sizeof(fhdr), 0);
        snap_serialize_all(ctx, real_mask, &w);
        snap_finish_writer(&w);

        rsp.status = (uint8_t)w.err;
        rsp.slots_mask = real_mask;
        rsp.raw_bytes = raw_bytes;
        rsp.comp_bytes = total_bytes;
        rsp.crc32 = crc;
        fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    if (cmd.op == COPROC_SNAP_OP_RESTORE_SLOT || cmd.op == COPROC_SNAP_OP_RESTORE_FLASH) {
        int from_flash = (cmd.op == COPROC_SNAP_OP_RESTORE_FLASH);
        snap_file_hdr_t fhdr;
        const uint8_t *slot_src = NULL;
        uint16_t slot_sz = 0u;
        if (from_flash) {
            if (!ctx->plat.flash_read_fn) {
                rsp.status = COPROC_SNAP_ERR_IO;
                fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
            if (ctx->plat.flash_read_fn(ctx->plat.user, cmd.flash_off,
                                        (uint8_t *)&fhdr, (uint16_t)sizeof(fhdr)) != 0) {
                rsp.status = COPROC_SNAP_ERR_IO;
                fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
        } else {
            slot_src = slot_ptr(ctx, cmd.dst_slot, &slot_sz);
            if (!slot_src || slot_sz < sizeof(fhdr)) {
                rsp.status = COPROC_SNAP_ERR_BAD_HDR;
                fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                return;
            }
            memcpy(&fhdr, slot_src, sizeof(fhdr));
        }

        if (fhdr.magic[0] != 'U' || fhdr.magic[1] != 'Z' ||
            fhdr.magic[2] != 'S' || fhdr.magic[3] != 'S' || fhdr.version != 1u) {
            rsp.status = COPROC_SNAP_ERR_BAD_HDR;
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        if (!from_flash && (uint32_t)sizeof(fhdr) + fhdr.comp_bytes > slot_sz) {
            rsp.status = COPROC_SNAP_ERR_BAD_HDR;
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }

        /* Pass 1: Verify CRC32 BEFORE modifying any live machine state */
        uint32_t calc_crc = 0xFFFFFFFFu;
        if (!from_flash) {
            calc_crc = ~crc32_ieee_update(calc_crc, slot_src + sizeof(fhdr), fhdr.comp_bytes);
        } else {
            uint8_t chk[128];
            uint32_t off = 0u;
            while (off < fhdr.comp_bytes) {
                uint32_t left = fhdr.comp_bytes - off;
                uint16_t take = (left < sizeof(chk)) ? (uint16_t)left : (uint16_t)sizeof(chk);
                if (ctx->plat.flash_read_fn(ctx->plat.user,
                                            cmd.flash_off + (uint32_t)sizeof(fhdr) + off,
                                            chk, take) != 0) {
                    rsp.status = COPROC_SNAP_ERR_IO;
                    fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
                    return;
                }
                calc_crc = crc32_ieee_update(calc_crc, chk, take);
                off += take;
            }
            calc_crc = ~calc_crc;
        }
        if (calc_crc != fhdr.crc32) {
            rsp.status = COPROC_SNAP_ERR_BAD_CRC;
            rsp.crc32 = calc_crc;
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }

        /* Pass 2: Stream-decode and restore CPU + VM + MMIO + APU + arena slots */
        snap_reader_t r;
        memset(&r, 0, sizeof(r));
        r.ctx = ctx;
        r.from_flash = from_flash;
        r.src = from_flash ? NULL : (slot_src + sizeof(fhdr));
        r.flash_off = cmd.flash_off + (uint32_t)sizeof(fhdr);
        r.comp_len = fhdr.comp_bytes;

        snap_core_t core;
        if (!snap_read_raw(&r, &core, sizeof(core))) {
            rsp.status = (uint8_t)(r.err ? r.err : COPROC_SNAP_ERR_BAD_HDR);
            fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
            return;
        }
        switch_engine(ctx, core.engine_kind);
        ctx->cpu_mem_slot = core.cpu_mem_slot;
        ctx->vm_configured = core.vm_configured;
        ctx->scanline_slot = core.scanline_slot;
        ctx->scanline_flags = core.scanline_flags;
        ctx->scanline_off = core.scanline_off;
        ctx->scanline_count = core.scanline_count;
        ctx->mmio.enabled = core.mmio_enabled;
        ctx->mmio.apu_mmio_flags = core.mmio_apu_flags;
        ctx->mmio.pad0 = core.mmio_pad0;
        ctx->mmio.pad1 = core.mmio_pad1;
        ctx->mmio.base = core.mmio_base;
        ctx->mmio.frame_tick = core.mmio_frame_tick;
        ctx->mmio.apu_mmio_lo = core.mmio_apu_lo;
        ctx->mmio.apu_mmio_hi = core.mmio_apu_hi;

        uint32_t csz = snap_cpu_struct_size(core.engine_kind);
        if (csz) (void)snap_read_raw(&r, &ctx->exec, csz);
        if (core.vm_configured) (void)snap_read_raw(&r, &ctx->vm, sizeof(ctx->vm));
        if (core.apu_voices > 0u) {
            uint8_t mv = 0u, pl = 0u;
            uint16_t pt[4]; uint8_t pr[16]; uint8_t lo[COPROC_APU_MAX_MMIO_RULES];
            (void)snap_read_raw(&r, &mv, 1u);
            (void)snap_read_raw(&r, &pl, 1u);
            (void)snap_read_raw(&r, pt, sizeof(pt));
            (void)snap_read_raw(&r, pr, sizeof(pr));
            (void)snap_read_raw(&r, lo, sizeof(lo));
            if (ctx->apu) {
                ctx->apu->master_vol = mv;
                ctx->apu->mmio_psg_latch = pl;
                memcpy(ctx->apu->mmio_psg_tone, pt, sizeof(pt));
                memcpy(ctx->apu->mmio_psg_reg, pr, sizeof(pr));
                memcpy(ctx->apu->mmio_lohi_lo, lo, sizeof(lo));
            }
            for (uint8_t vi = 0u; vi < core.apu_voices; vi++) {
                coproc_apu_voice_t tmpv;
                if (!snap_read_raw(&r, &tmpv, sizeof(tmpv))) break;
                if (ctx->apu && vi < ctx->apu->num_voices) ctx->apu->voices[vi] = tmpv;
            }
        }
        uint16_t restored_mask = 0u;
        for (uint8_t s = 0u; s < COPROC_MAX_ARENA_SLOTS && !r.err; s++) {
            if (!(fhdr.slots_mask & (uint16_t)(1u << s))) continue;
            uint8_t shdr[4];
            if (!snap_read_raw(&r, shdr, 4u)) break;
            uint8_t sid = shdr[0];
            uint16_t ssz = (uint16_t)((uint16_t)shdr[2] | ((uint16_t)shdr[3] << 8));
            uint16_t dsz = 0u;
            uint8_t *dp = slot_ptr(ctx, sid, &dsz);
            if (dp && dsz >= ssz) {
                if (ssz) (void)snap_read_raw(&r, dp, ssz);
                restored_mask |= (uint16_t)(1u << sid);
            } else if (ssz) {
                (void)snap_read_raw(&r, NULL, ssz); /* skip safely */
            }
        }
        rsp.status = (uint8_t)r.err;
        rsp.slots_mask = restored_mask;
        rsp.raw_bytes = fhdr.raw_bytes;
        rsp.comp_bytes = (uint32_t)sizeof(fhdr) + fhdr.comp_bytes;
        rsp.crc32 = fhdr.crc32;
        fn(ctx->plat.user, COPROC_RSP_STATE_SNAP, hdr->seq, &rsp, (uint16_t)sizeof(rsp));
        return;
    }

    send_err_hdr(fn, ctx->plat.user, hdr, COPROC_ERR_BAD_OPCODE, cmd.op);
}
