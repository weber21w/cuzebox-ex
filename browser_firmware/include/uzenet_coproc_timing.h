#ifndef UZENET_COPROC_TIMING_H
#define UZENET_COPROC_TIMING_H
/* =========================================================================
 * UzeNet Coprocessor Single-Source-of-Truth Timing Constants (160 MHz ESP8266)
 *
 * Calibrated directly on real 160 MHz ESP8266EX silicon (16 KiB direct-mapped
 * iCache, CONFIG_ESP8266_DEFAULT_CPU_FREQ_160=y) via Xtensa RSR CCOUNT
 * benchmarks against the hand-optimized assembly kernels in
 * firmware/un_coproc_asm_xtensa.S, plus QEMU dc232b cycle-ratio scaling for
 * Phase 10 additions (LZ4-8 encoder, retro CPU fast-bus, direct-memset rect).
 *
 * On ESP8266 hardware, COPROC_MODEL_CYCLES is NOT defined, so COPROC_ADD_CYC()
 * compiles to ((void)0) — 0 bytes flash, 0 bytes RAM, 0 runtime cycles.
 *
 * In CUzeBox (compiled with -DCOPROC_MODEL_CYCLES=1), the portable C reference
 * accumulates exact 160 MHz ESP8266 cycles directly into ctx->model_esp_cycles
 * as commands, display-list ops, VM syscalls, APU voices, and CPU steps execute.
 * ========================================================================= */
#include <stdint.h>

#define COPROC_ESP_CPU_HZ               160000000u

/* --- Packet framing, CRC8, and hashes (160 MHz silicon RSR CCOUNT) --- */
#define COPROC_CYC_PKT_OVERHEAD         2845u /* frame dispatch + reply (ping_pkt) */
#define COPROC_CYC_CRC8_PER_BYTE        16u   /* 16.43 cyc/B (IRAM + DRAM LUT)     */
#define COPROC_CYC_FNV1A_PER_BYTE       11u   /* 11.09 cyc/B                       */
#define COPROC_CYC_CRC32_PER_BYTE       28u   /* 28.09 cyc/B                       */
#define COPROC_CYC_ADLER32_PER_BYTE     7u    /*  7.13 cyc/B                       */
#define COPROC_CYC_SET_BAUD             4800u /* command cost (excl. settle guard) */

/* --- Compression & framebuffer readback (160 MHz silicon + Ph10 ASM) --- */
#define COPROC_CYC_LZ4_DEC_PER_BYTE     7u    /*  7.21 cyc/B (~22.2 MB/s)          */
#define COPROC_CYC_LZ4_8_ENC_PER_BYTE   12u   /* Ph10 un_asm_lz4_8_encode_lines    */
#define COPROC_CYC_RLE_DEC_PER_BYTE     6u    /*  5.64 cyc/B (~28.4 MB/s)          */
#define COPROC_CYC_RLE_ENC_PER_PX       15u   /* 14.44 cyc/px kernel               */
#define COPROC_CYC_RLE_ENC_PER_OUT      20u   /* per emitted RLE byte overhead     */
#define COPROC_CYC_RUN4_ENC_PER_PX      32u   /* 32.28 cyc/px end-to-end FB        */
#define COPROC_CYC_BTC4_PER_BLK         928u  /* 928.15 cyc/4x4 blk end-to-end FB  */
#define COPROC_CYC_PACK4_PER_PX         7u    /*  6.90 cyc/px                      */
#define COPROC_CYC_PACK2_PER_PX         14u   /* 13.63 cyc/px                      */
#define COPROC_CYC_HAM4_PER_PX          1061u /* 1060.96 cyc/px exact unwrapped!   */
#define COPROC_CYC_XOR_ROW_PER_BYTE     13u   /* 13.36 cyc/B                       */
#define COPROC_CYC_FBR_RAW_PER_PX       11u   /* 11.22 cyc/px                      */
#define COPROC_CYC_INFLATE_BASE         1200u
#define COPROC_CYC_INFLATE_PER_OUT      42u
#define COPROC_CYC_INFLATE_PER_IN       18u

/* --- 2D / 3D Framebuffer & Rasterizers (160 MHz silicon excl. pkt hdr) --- */
#define COPROC_CYC_FB_DRAW_OP_BASE      120u  /* per display-list op dispatch      */
#define COPROC_CYC_FB_CLEAR_PER_BYTE    1u    /*  0.77 cyc/B (ROM word memset)     */
#define COPROC_CYC_FB_RECT_BASE         180u
#define COPROC_CYC_FB_RECT_PER_ROW      36u   /* Ph10 direct ROM memset/row        */
#define COPROC_CYC_FB_RECT_PER_PX       1u
#define COPROC_CYC_FB_LINE_BASE         250u
#define COPROC_CYC_FB_LINE_PER_PX       38u   /* 37.9 cyc/px                       */
#define COPROC_CYC_FB_CIRCLE_BASE       300u
#define COPROC_CYC_FB_CIRCLE_PER_PX     9u    /* 15.7 Ph9 / 1.67x Ph10 fast rect   */
#define COPROC_CYC_FB_TRI_BASE          450u
#define COPROC_CYC_FB_TRI_FLAT_PER_PX   6u    /*  6.20 cyc/px                      */
#define COPROC_CYC_FB_TRI_Z_PER_PX      7u    /*  6.79 cyc/px                      */
#define COPROC_CYC_FB_PUT_PX            45u
#define COPROC_CYC_FB_BLEND_PER_PX      99u   /* 99.46 cyc/px                      */
#define COPROC_CYC_FB_TEX_COL_PER_PX    15u   /* 15.41 cyc/px                      */
#define COPROC_CYC_FB_TEX_SPAN_PER_PX   20u   /* 20.26 cyc/px                      */
#define COPROC_CYC_FB_ROTOZOOM_PER_PX   20u   /* 19.83 cyc/px                      */
#define COPROC_CYC_FB_TILEMAP4_PER_PX   29u   /* 28.67 cyc/px                      */
#define COPROC_CYC_FB_SPHERE_PER_PX     132u  /* 131.56 cyc/px                     */
#define COPROC_CYC_FB_PORTAL_BASE       2400u
#define COPROC_CYC_FB_PORTAL_FLAT_STEP  82u   /* 81.59 cyc/px                      */
#define COPROC_CYC_FB_PORTAL_SHADE_PX   35u   /* 35.27 cyc/px                      */
#define COPROC_CYC_FB_MESH_PER_VERT     140u  /* Ph11 asm mat3 + batch xform+proj  */
#define COPROC_CYC_FB_MESH_PER_FACE     300u
#define COPROC_CYC_FB_HF_PER_VERT       130u  /* COPROC_FB_OP_HEIGHTFIELD vertex   */
#define COPROC_CYC_FB_HF_PER_CELL       90u   /* COPROC_FB_OP_HEIGHTFIELD cell     */
#define COPROC_CYC_FB_MESH_BATCH_INST   220u  /* per-instance sort + dispatch      */

/* --- Bytecode VM (160 MHz silicon) --- */
#define COPROC_CYC_VM_PER_INST          52u   /* 51.82 cyc/inst (~3.09 MIPS)       */
#define COPROC_CYC_VM_SYS_FB_PRIM       95u   /* register-direct syscall dispatch  */
#define COPROC_CYC_VM_SYS_XFORM_BASE    140u  /* COPROC_VM_SYS_XFORM dispatch      */
#define COPROC_CYC_VM_SYS_XFORM_VERT    130u  /* per-vertex batch xform+proj       */

/* --- Retro CPUs (160 MHz silicon + Ph10 2.4-3.2x fast-bus speedup) --- */
#define COPROC_CYC_CPU_6502_FAST_GC     13u   /* 40.0 Ph9 / 3.05x Ph10 fast-bus    */
#define COPROC_CYC_CPU_Z80_FAST_GC      36u   /* 108.1 Ph9 / 2.99x Ph10 fast-bus   */
#define COPROC_CYC_CPU_6809_FAST_GC     10u   /* 32.2 Ph9 / 3.16x Ph10 fast-bus    */
#define COPROC_CYC_CPU_68K_FAST_GC      24u   /* 56.0 Ph9 / 2.37x Ph10 fast-bus    */
#define COPROC_CYC_CPU_CP1610_GC        93u   /* 93.2 cyc/gcyc silicon             */
#define COPROC_CYC_CPU_6502_SLOW_GC     40u   /* paged/beam/MMU slow-bus silicon   */
#define COPROC_CYC_CPU_Z80_SLOW_GC      108u  /* paged/MMU slow-bus silicon        */
#define COPROC_CYC_CPU_6809_SLOW_GC     32u   /* paged/MMU slow-bus silicon        */
#define COPROC_CYC_CPU_68K_SLOW_GC      56u
#define COPROC_CYC_CPU_PAGE_MISS        4000u

/* --- 32-Voice APU (160 MHz silicon per-sample costs, 256-sm = 16 blk) --- */
#define COPROC_CYC_APU_BASE_PER_SM      75u   /* 19,307 / 256 = 75.4 cyc/sm (0v)   */
#define COPROC_CYC_APU_V_SINE_SM        170u
#define COPROC_CYC_APU_V_PULSE_SM       237u
#define COPROC_CYC_APU_V_PBLEP_SM       279u
#define COPROC_CYC_APU_V_TRI_SM         281u
#define COPROC_CYC_APU_V_SBLEP_SM       289u
#define COPROC_CYC_APU_V_LFSR_SM        270u
#define COPROC_CYC_APU_V_SID_SM         389u
#define COPROC_CYC_APU_V_PCM8_NN_SM     210u
#define COPROC_CYC_APU_V_PCM8_LIN_SM    388u
#define COPROC_CYC_APU_V_PCM8_G4_SM     154u
#define COPROC_CYC_APU_V_BRR4_G4_SM     192u
#define COPROC_CYC_APU_V_PREC_SM        260u
#define COPROC_CYC_APU_V_FAST16_SM      230u
#define COPROC_CYC_APU_V_FM_EXTRA_SM    60u   /* FM carrier delta over pure sine   */
#define COPROC_CYC_APU_ECHO_PER_SM      54u   /* +54 cyc/sm silicon                */
#define COPROC_CYC_APU_SVF2_PER_SM      119u  /* +119 cyc/sm silicon               */
#define COPROC_CYC_APU_FILT1_PER_SM     48u   /* 1-pole LP/HP                      */
#define COPROC_CYC_APU_ENC_FAST16_4_SM  174u  /* +174 cyc/sm silicon               */
#define COPROC_CYC_APU_ENC_FAST16_2_SM  95u
#define COPROC_CYC_APU_ENC_BRR4_4_SM    380u
#define COPROC_CYC_APU_ENC_BRR4_8_SM    360u

/* --- Voice Core DSP (160 MHz silicon, 160-sm frames) --- */
#define COPROC_CYC_UV_IMA4_ENC_SM       91u   /* 91.1 cyc/sm                       */
#define COPROC_CYC_UV_IMA4_DEC_SM       98u   /* 98.2 cyc/sm                       */
#define COPROC_CYC_UV_BRR2_ENC_SM       310u  /* ~310 cyc/sm (4f Q6 16-sm block)   */
#define COPROC_CYC_UV_BRR2_DEC_SM       42u   /* ~42 cyc/sm  (4f Q6 16-sm block)   */
#define COPROC_CYC_UV_BRR3_ENC_SM       410u  /* ~410 cyc/sm (4f Q6 16-sm block)   */
#define COPROC_CYC_UV_BRR3_DEC_SM       48u   /* ~48 cyc/sm  (4f Q6 16-sm block)   */
#define COPROC_CYC_UV_ULAW_ENC_SM       47u   /* 46.9 cyc/sm                       */
#define COPROC_CYC_UV_ULAW_DEC_SM       33u   /* 32.9 cyc/sm                       */
#define COPROC_CYC_UV_MIX_PEER_SM       28u   /* 27.5 cyc/sm                       */
#define COPROC_CYC_UV_GAIN_PEAK_SM      20u   /* 20.4 cyc/sm                       */
#define COPROC_CYC_UV_APPLY_FX_SM       78u   /* 77.9 cyc/sm                       */
#define COPROC_CYC_UV_PLC_LAG_CALL      11429u
#define COPROC_CYC_UV_PACK_PCM8_SM      10u   /*  9.9 cyc/sm                       */

/* Zero-hardware-cost cycle accumulator hook */
#ifdef COPROC_MODEL_CYCLES
#  define COPROC_ADD_CYC(ctx, c) do { if (ctx) (ctx)->model_esp_cycles += (uint32_t)(c); } while (0)
#else
#  define COPROC_ADD_CYC(ctx, c) ((void)0)
#endif

#endif /* UZENET_COPROC_TIMING_H */
