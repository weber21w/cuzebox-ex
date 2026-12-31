#ifndef UZENET_COPROC_H
#define UZENET_COPROC_H

#include <stddef.h>
#include <stdint.h>
#include "uzenet_coproc_timing.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Protocol Version, Capabilities & Transport Framing
 * ========================================================================= */
#define COPROC_PROTO_VERSION    1

#define COPROC_CAP_2D_SPAN      (1u << 0)  /* 2D sprites, affine spans, lines */
#define COPROC_CAP_3D_XFORM     (1u << 1)  /* 3D xform, clip, project, occlude*/
#define COPROC_CAP_TREE_WALK    (1u << 2)  /* Generic plane-partition walker  */
#define COPROC_CAP_COLLIDE_RAY  (1u << 3)  /* Batch raycast & broadphase AABB */
#define COPROC_CAP_MATH_NOISE   (1u << 4)  /* Batch atan2/hypot/2D noise      */
#define COPROC_CAP_SPATIAL_SFX  (1u << 5)  /* 3D sound attenuation -> triggers*/
#define COPROC_CAP_VOICE        (1u << 6)  /* Real-time VoIP/voice chat mixer */
#define COPROC_CAP_HBLANK_BURST (1u << 7)  /* 9us PD1/PD0 HBLANK shift mode   */
#define COPROC_CAP_INTERNAL_FB  (1u << 8)  /* On-ESP8266 1/2/4/8bpp + HAM4 FB */
#define COPROC_CAP_BYTECODE_VM  (1u << 9)  /* 16-bit Q16.16 register VM       */
#define COPROC_CAP_VM_FIBERS    (1u << 10) /* Multi-entity VM fiber scheduler */
#define COPROC_CAP_FB_DELTA_RLE (1u << 11) /* RLE & XOR-delta FB line packing */
#define COPROC_CAP_CPU_6502     (1u << 12) /* Cycle-budgeted MOS 6502 core    */
#define COPROC_CAP_CPU_Z80      (1u << 13) /* Cycle-budgeted Zilog Z80 core   */
#define COPROC_CAP_FLASH_CACHE  (1u << 14) /* Persistent 4MB flash asset store*/
#define COPROC_CAP_PATHFIND     (1u << 15) /* A* / BFS grid pathfinder        */
#define COPROC_CAP_HASH_TRNG    (1UL << 16) /* Hardware TRNG & FNV1a/CRC32 hash*/
#define COPROC_CAP_DECOMPRESS   (1UL << 17) /* LZ4 block decompressor          */
#define COPROC_CAP_HBLANK_3BIT  (1UL << 18) /* Optional +2-wire 3-bit bus      */
#define COPROC_CAP_CPU_68000    (1UL << 19) /* Cycle-budgeted MC68000 core     */
#define COPROC_CAP_CPU_PAGING   (1UL << 20) /* 4 KiB flash/host demand paging  */
#define COPROC_CAP_CPU_160MHZ   (1UL << 21) /* ESP CPU running at >=160 MHz    */
#define COPROC_CAP_PA7_MUX      (1UL << 22) /* Programmable PA7/GPIO0 modes    */
#define COPROC_CAP_INFLATE      (1UL << 23) /* RFC 1951 Deflate inflate        */
#define COPROC_CAP_FB_BTC4      (1UL << 24) /* 4x4 BTC4 + DIRTY_XOR + interlace*/
#define COPROC_CAP_CPU_MMIO     (1UL << 25) /* Guest CPU <-> FB/SFX/pad MMIO   */
#define COPROC_CAP_CPU_SM83     (1UL << 26) /* SM83 mode flag on Z80 core      */
#define COPROC_CAP_PLANAR_TILE  (1UL << 27) /* Generic 2/4bpp planar tile/OAM  */
#define COPROC_CAP_BANK_MAPPER  (1UL << 28) /* Declarative pager bank rules    */
#define COPROC_CAP_MMIO_LOG     (1UL << 29) /* Guest MMIO write/read/IO log    */
#define COPROC_CAP_BITMAP_BLIT  (1UL << 30) /* Generic 1/2/4bpp VRAM blit      */
#define COPROC_CAP_UMX_BRIDGE   (1UL << 31) /* Framed UMX1 UDP tunnel bridge   */

/* Optional Motorola 68000 retro CPU core (~6.2 KiB flash).
 * Disabled by default on ESP8266 (set CONFIG_UN_COPROC_CPU_68K=y to include). */
#ifndef COPROC_ENABLE_68K
#if defined(CONFIG_IDF_TARGET_ESP8266) && !defined(CONFIG_UN_COPROC_CPU_68K)
#define COPROC_ENABLE_68K 0
#else
#define COPROC_ENABLE_68K 1
#endif
#endif

#define COPROC_CAPS_CORE ( \
    COPROC_CAP_2D_SPAN | COPROC_CAP_3D_XFORM | COPROC_CAP_TREE_WALK | \
    COPROC_CAP_COLLIDE_RAY | COPROC_CAP_MATH_NOISE | COPROC_CAP_SPATIAL_SFX | \
    COPROC_CAP_INTERNAL_FB | COPROC_CAP_BYTECODE_VM | COPROC_CAP_VM_FIBERS | \
    COPROC_CAP_FB_DELTA_RLE | COPROC_CAP_CPU_6502 | COPROC_CAP_CPU_Z80 | \
    (COPROC_ENABLE_68K ? COPROC_CAP_CPU_68000 : 0UL) | COPROC_CAP_CPU_PAGING | COPROC_CAP_PA7_MUX | \
    COPROC_CAP_INFLATE | COPROC_CAP_FB_BTC4 | COPROC_CAP_CPU_MMIO | \
    COPROC_CAP_CPU_SM83 | COPROC_CAP_PLANAR_TILE | COPROC_CAP_BANK_MAPPER | \
    COPROC_CAP_MMIO_LOG | COPROC_CAP_BITMAP_BLIT | \
    COPROC_CAP_PATHFIND | COPROC_CAP_HASH_TRNG | COPROC_CAP_DECOMPRESS )

/* Extended capability bits advertised in coproc_rsp_pong_t.ext_caps (byte 3,
 * previously reserved=0 on legacy firmware — zero wire-layout change). */
#define COPROC_EXT_CAP_PORTAL_3D (1u << 0) /* 2.5D BSP+portal wireframe/tex/sky */
#define COPROC_EXT_CAP_APU       (1u << 1) /* Generic 32-voice APU + PIN/STREAM */
#define COPROC_EXT_CAP_CCC_DELTA (1u << 2) /* COPROC_FB_PACK_CCC | READ_DELTA   */
#define COPROC_EXT_CAP_CPU_BEAM  (1u << 3) /* Virtual beam clock / tape / timers*/
#define COPROC_EXT_CAP_CPU_MMU   (1u << 4) /* Sparse MMU / MEM_IO / CTL / HOOK  */
#define COPROC_EXT_CAP_FW_OTA    (1u << 5) /* FW_INFO & dual-slot OTA commands  */
#define COPROC_EXT_CAP_TMS9918   (1u << 6) /* Native TMS9918A VDP + PACKED_4BPP */
#define COPROC_EXT_CAP_UMX_V2    (1u << 7) /* Stream-1 RX ring + OP_DRAIN/S1_CFG*/

#define COPROC_EXT_CAPS_CORE ( \
    COPROC_EXT_CAP_PORTAL_3D | COPROC_EXT_CAP_APU | COPROC_EXT_CAP_CCC_DELTA | \
    COPROC_EXT_CAP_CPU_BEAM | COPROC_EXT_CAP_CPU_MMU | COPROC_EXT_CAP_TMS9918 )

/* Transport modes negotiated via AT+COPROC=<mode>,<param> */
#define COPROC_XPORT_UART       1          /* 1,789,772 bps HW UART (0 wires) */
#define COPROC_XPORT_HBLANK_1B  2          /* PD1=CLK, PD0=D0       (0 wires) */
#define COPROC_XPORT_HBLANK_3B  3          /* PD1=CLK, PD0/2/3=D0..2(+2 wires)*/

#define COPROC_SYNC_MAGIC       0xA5u
#define COPROC_SYNC_SHORT       0xA6u      /* 3B header: [0xA6, op, len_u8] (NO_CRC) */
#define COPROC_MAX_PAYLOAD      2048u
#define COPROC_MAX_ARENA_SLOTS  16u
#define COPROC_MAX_VM_FIBERS    32u
#define COPROC_HDR_SIZE         6u
#define COPROC_SHORT_HDR_SIZE   3u
#define COPROC_FTR_SIZE         1u
#define COPROC_MAX_FB_PIXELS    16384u     /* Up to 160x100 or 128x128 */
#define COPROC_MAX_FRAME_BYTES  (COPROC_HDR_SIZE + COPROC_MAX_PAYLOAD + COPROC_FTR_SIZE)

#define COPROC_FLAG_NO_ACK      (1u << 0)
#define COPROC_FLAG_CHAIN_CONT  (1u << 1)
#define COPROC_FLAG_NO_CRC      (1u << 2)  /* Omit 1-byte CRC8 footer */
#define COPROC_FLAG_DEFER_RSP    (1u << 3) /* Execute & cache reply for ASYNC_POLL (active-video overlap) */
#define COPROC_FLAG_BUNDLE_RSP   (1u << 4) /* EXEC_CHAIN: bundle sub-replies into 1 RSP_CHAIN_BUNDLE */
#define COPROC_FLAG_PATCH_SPARSE (1u << 5) /* ARENA_LOAD: sparse [skip,len,data...] patch */
#define COPROC_FLAG_PATCH_XOR    (1u << 6) /* ARENA_LOAD: XOR sparse [skip,len,data...] patch */

#if defined(__GNUC__) || defined(__clang__)
  #define COPROC_PACKED __attribute__((packed))
#else
  #define COPROC_PACKED
#endif

/* =========================================================================
 * Packet Framing Envelope (6-byte header + payload + 1-byte CRC8)
 * All multi-byte fields are strictly Little-Endian.
 * ========================================================================= */
typedef struct COPROC_PACKED {
    uint8_t  magic;       /* Always COPROC_SYNC_MAGIC (0xA5)                 */
    uint8_t  opcode;      /* COPROC_CMD_* or COPROC_RSP_*                    */
    uint8_t  seq;         /* Rolling sequence ID for resync/drop detection   */
    uint8_t  flags;       /* Bit 0: suppress ACK, Bit 1: chain continuation  */
    uint16_t length;      /* Payload byte count (0..COPROC_MAX_PAYLOAD)      */
} coproc_hdr_t;

typedef struct COPROC_PACKED {
    uint8_t  crc8;        /* CRC-8/MAXIM over header + payload               */
} coproc_ftr_t;

/* =========================================================================
 * Opcodes: ATmega644 -> ESP8266 (0x01 - 0x7F)
 * ========================================================================= */
enum {
    COPROC_CMD_PING          = 0x01,
    COPROC_CMD_ARENA_RESET   = 0x02,
    COPROC_CMD_ARENA_LOAD    = 0x03,
    COPROC_CMD_EXEC_CHAIN    = 0x04,
    COPROC_CMD_WALK_TREE     = 0x05,
    COPROC_CMD_XFORM_PROJECT = 0x06,
    COPROC_CMD_SORT_INDEX    = 0x07,
    COPROC_CMD_RAY_BATCH     = 0x08,
    COPROC_CMD_COLLIDE_BATCH = 0x09,
    COPROC_CMD_MATH_BATCH    = 0x0A,
    COPROC_CMD_SPATIAL_SFX   = 0x0B,
    COPROC_CMD_PATHFIND      = 0x0C,
    COPROC_CMD_STATE_HASH    = 0x0D,
    COPROC_CMD_DECOMPRESS    = 0x0E,
    COPROC_CMD_SPAN_WALLS    = 0x0F,
    COPROC_CMD_PORTAL_RENDER = 0x10, /* 2.5D BSP+frustum+portal wireframe/solid/tex/sky */
    COPROC_CMD_LOCKSTEP      = 0x11, /* Generic multi-seat lockstep/rollback input collector */
    COPROC_CMD_FLOW_FIELD    = 0x12,
    COPROC_CMD_GRID_FOV      = 0x13,
    COPROC_CMD_SET_BAUD      = 0x14,
    COPROC_CMD_PA7_MODE      = 0x15,
    COPROC_CMD_PA7_STAGE     = 0x16,
    COPROC_CMD_INFLATE       = 0x17,
    COPROC_CMD_PHYS_BATCH    = 0x18,
    COPROC_CMD_PROC_GEN      = 0x19,
    COPROC_CMD_LIGHTMAP      = 0x1A,
    COPROC_CMD_RLE_DECODE    = 0x1B, /* PackBits byte-RLE -> slot, blob (0xFF), or FB (0xFE) */
    COPROC_CMD_PERF          = 0x1C, /* Hardware cycle/heap/UART/flash-cache telemetry */
    COPROC_CMD_ASYNC_POLL    = 0x1D, /* Collect deferred reply cached via COPROC_FLAG_DEFER_RSP */
    COPROC_CMD_FRAME_SYNC    = 0x1E, /* VBLANK combo: async reply + APU audio + dirty FB strips */
    COPROC_CMD_STATE_SNAP    = 0x1F, /* Universal compressed save-state snapshot (slot or flash) */
    COPROC_CMD_FB_CONFIG     = 0x20,
    COPROC_CMD_FB_DRAW       = 0x21,
    COPROC_CMD_FB_READ_LINES = 0x22,
    COPROC_CMD_FB_SAMPLE     = 0x23,
    COPROC_CMD_FB_TILE_BLIT  = 0x24,
    COPROC_CMD_FB_BLIT_BITMAP = 0x25,
    COPROC_CMD_FB_READ_RECT  = 0x26,
    COPROC_CMD_FB_READ_STREAM = 0x27,
    COPROC_CMD_FB_READ_DIRTY_BATCH = 0x28, /* Multi-strip dirty RLE batch in 1 round-trip */
    COPROC_CMD_VM_CONFIG     = 0x30,
    COPROC_CMD_VM_STEP       = 0x31,
    COPROC_CMD_VM_FIBER_CTL  = 0x32,
    COPROC_CMD_VM_FIBER_STEP = 0x33,
    COPROC_CMD_CPU_CONFIG    = 0x40,
    COPROC_CMD_CPU_STEP      = 0x41,
    COPROC_CMD_CPU_IRQ       = 0x42,
    COPROC_CMD_CPU_PAGER     = 0x43,
    COPROC_CMD_CPU_PAGE_LOAD = 0x44,
    COPROC_CMD_CPU_MMIO      = 0x45,
    COPROC_CMD_CPU_BANK_MAP  = 0x46,
    COPROC_CMD_CPU_MMIO_LOG  = 0x47,
    COPROC_CMD_CPU_MEM_MAP   = 0x48,
    COPROC_CMD_CPU_MEM_IO    = 0x49,
    COPROC_CMD_CPU_CTL       = 0x4A,
    COPROC_CMD_CPU_IO_HOOK   = 0x4B,
    COPROC_CMD_CPU_BEAM      = 0x4C, /* Virtual beam clock, stamped tape, lazy timers, read-barrier */
    COPROC_CMD_FLASH_INFO    = 0x50,
    COPROC_CMD_FLASH_WRITE   = 0x51,
    COPROC_CMD_FLASH_LOAD    = 0x52,
    COPROC_CMD_FLASH_SLOT    = 0x53, /* Firmware-managed flash cache (OPEN/COMMIT/ABORT/LIST/WIPE) */
    COPROC_CMD_FLASH_KV      = 0x54, /* Persistent 16B-key KV save store in upper flash (GET/PUT/DEL/LIST) */
    COPROC_CMD_NET_FETCH_FLASH = 0x55, /* Stream HTTP/HTTPS URL directly into upper flash UZFC slot */
    COPROC_CMD_FW_INFO       = 0x56, /* Query running ESP firmware build ID & OTA capability */
    COPROC_CMD_FW_OTA        = 0x57, /* Stream 2/4 MiB inactive-slot OTA (BEGIN/WRITE/FINISH/ABORT) */
    COPROC_CMD_CLOCK         = 0x58, /* Firmware NTP/RTC UTC clock + local timezone offset */
    COPROC_CMD_DIAG          = 0x59, /* Binary diagnostics page query (replaces AT+UNDIAG?) */
    COPROC_CMD_SYS_CTL       = 0x5A, /* Binary system/admin control (replaces all AT+UN*) */
    COPROC_CMD_INFLATE_STREAM = 0x5B, /* Deflate/zlib/gzip of any length, a packet at a time */
    COPROC_CMD_UMX_IO        = 0x60,
    COPROC_CMD_VOICE_OPEN    = 0x70,
    COPROC_CMD_VOICE_CLOSE   = 0x71,
    COPROC_CMD_VOICE_CTRL    = 0x72,
    COPROC_CMD_VOICE_DTMF    = 0x73,
    COPROC_CMD_VOICE_TICK    = 0x74,
    COPROC_CMD_VOICE_STATUS  = 0x75,
    COPROC_CMD_VOICE_CLIP    = 0x76,
    COPROC_CMD_VOICE_DIAL    = 0x77,
    COPROC_CMD_APU_CONFIG    = 0x78,
    COPROC_CMD_APU_WRITE     = 0x79,
    COPROC_CMD_APU_RENDER    = 0x7A,
    COPROC_CMD_APU_SAMPLE_MAP = 0x7B,
    COPROC_CMD_APU_SPATIAL   = 0x7C,
    COPROC_CMD_APU_MMIO_BIND = 0x7D,
    COPROC_CMD_VOICE_APU_TICK = 0x7E, /* Combined VOICE_TICK + APU_RENDER (+ optional VM_TICK) */
    COPROC_CMD_EXIT          = 0xFF
};

/* =========================================================================
 * Opcodes: ESP8266 -> ATmega644 (0x81 - 0xFE)
 * ========================================================================= */
enum {
    COPROC_RSP_PONG          = 0x81,
    COPROC_RSP_ACK           = 0x82,
    COPROC_RSP_DRAW_LIST     = 0x83,
    COPROC_RSP_LEAF_LIST     = 0x84,
    COPROC_RSP_RAY_RESULTS   = 0x85,
    COPROC_RSP_COLLIDE_PAIRS = 0x86,
    COPROC_RSP_MATH_RESULTS  = 0x87,
    COPROC_RSP_SFX_TRIGGERS  = 0x88,
    COPROC_RSP_PATH_RESULT   = 0x89,
    COPROC_RSP_HASH_TRNG     = 0x8A,
    COPROC_RSP_DATA_BLOB     = 0x8B,
    COPROC_RSP_SPAN_LIST     = 0x8C,
    COPROC_RSP_GRID_RESULT   = 0x8D,
    COPROC_RSP_PHYS_RESULT   = 0x8E,
    COPROC_RSP_LIGHTMAP      = 0x8F,
    COPROC_RSP_LINE_LIST     = 0x90, /* 2D clipped line list from PORTAL_RENDER */
    COPROC_RSP_PERF          = 0x91, /* Telemetry from COPROC_CMD_PERF */
    COPROC_RSP_ASYNC_STATUS  = 0x92, /* Deferred-execution poll status / envelope */
    COPROC_RSP_FRAME_SYNC    = 0x93, /* Single-packet VBLANK combo (async + audio + FB batch) */
    COPROC_RSP_STATE_SNAP    = 0x94, /* Save-state snapshot save/restore status & CRC32 */
    COPROC_RSP_CHAIN_BUNDLE  = 0x95, /* Bundled sub-replies from EXEC_CHAIN | BUNDLE_RSP */
    COPROC_RSP_LOCKSTEP      = 0x96, /* State/frame reply from COPROC_CMD_LOCKSTEP */
    COPROC_RSP_INFLATE       = 0x97, /* Status + output from COPROC_CMD_INFLATE_STREAM */
    COPROC_RSP_FB_LINES      = 0xA0,
    COPROC_RSP_FB_SAMPLES    = 0xA1,
    COPROC_RSP_FB_BATCH      = 0xA2, /* Multi-strip dirty batch reply */
    COPROC_RSP_VM_RESULT     = 0xB0,
    COPROC_RSP_CPU_RESULT    = 0xC0,
    COPROC_RSP_MMIO_LOG      = 0xC1,
    COPROC_RSP_MMIO_LOG_COMPACT = 0xC2, /* count * { uint8_t off, uint8_t val } */
    COPROC_RSP_CPU_REGS      = 0xC3,
    COPROC_RSP_CPU_MEM       = 0xC4,
    COPROC_RSP_FLASH_INFO    = 0xD0,
    COPROC_RSP_FLASH_SLOT    = 0xD1,
    COPROC_RSP_FLASH_KV      = 0xD2,
    COPROC_RSP_NET_FETCH     = 0xD3,
    COPROC_RSP_FW_INFO       = 0xD6,
    COPROC_RSP_FW_OTA        = 0xD7,
    COPROC_RSP_CLOCK         = 0xD8,
    COPROC_RSP_DIAG          = 0xD9,
    COPROC_RSP_SYS_CTL       = 0xDA,
    COPROC_RSP_UMX_IO        = 0xE0,
    COPROC_RSP_VOICE_STATUS  = 0xE1,
    COPROC_RSP_VOICE_TICK    = 0xE2,
    COPROC_RSP_VOICE_DIAL    = 0xE3,
    COPROC_RSP_APU_PCM       = 0xF0,
    COPROC_RSP_VOICE_APU     = 0xF1, /* Combined voice RX + APU PCM/ADPCM reply */
    COPROC_RSP_ERROR         = 0xFE
};

enum {
    COPROC_ERR_NONE          = 0x00,
    COPROC_ERR_BAD_OPCODE    = 0x01,
    COPROC_ERR_BAD_LENGTH    = 0x02,
    COPROC_ERR_BAD_SLOT      = 0x03,
    COPROC_ERR_ARENA_OOM     = 0x04,
    COPROC_ERR_UNSUPPORTED   = 0x05,
    COPROC_ERR_VM_FAULT      = 0x06,
    COPROC_ERR_CPU_FAULT     = 0x07,
    COPROC_ERR_FLASH_RANGE   = 0x09,
    COPROC_ERR_DECOMP_FAIL   = 0x0A
};

typedef struct COPROC_PACKED {
    uint8_t  err_code;
    uint8_t  bad_opcode;
    uint16_t detail;
} coproc_rsp_error_t;

/* Optional 8-byte payload for COPROC_CMD_PING (0x01) binary open probe.
 * Send as a CRC-8-verified 0xA5 0x01 frame (or len=0 for defaults).
 * Firmware replies COPROC_RSP_PONG (or 3B short ACK when SHORT_ACK is set)
 * at current baud, then switches to baud if >0. */
#define COPROC_OPEN_FLAG_BORROW_NET  (1u << 0) /* Always borrow static net client DRAM */
#define COPROC_OPEN_FLAG_ARENA_RANGE (1u << 1) /* arena_bytes = (min_kb) | (max_kb<<8) */
#define COPROC_OPEN_FLAG_AUTO_BORROW (1u << 2) /* Fall back to borrow_net if heap fails */
#define COPROC_OPEN_FLAG_SHORT_ACK   (1u << 3) /* Reply 3B [0xA6,0x81,0x00] / 4B [0xA6,0xFE,0x01,err] */
#define COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM (1u << 4) /* Stop Wi-Fi radio on ESP8266 for up to 48 KiB offline arena */
/* With OFFLINE_MAX_DRAM: restart the ESP8266 without Wi-Fi and AT first, which
 * leaves room for a 42..48 KiB arena. It takes a moment, and that PING gets no
 * reply: repeat it for up to 3 s. The ESP restarts normally when there has been
 * no session for 2.5 s, or on a BL6 probe or a PING without this flag. Firmware
 * without this feature ignores the flag. */
#define COPROC_OPEN_FLAG_OFFLINE_RESTART (1u << 5)
#define COPROC_OPEN_ARENA_RANGE(min_kb, max_kb) \
    ((uint16_t)(((uint16_t)(min_kb) & 0xFFu) | (((uint16_t)(max_kb) & 0xFFu) << 8)))

typedef struct COPROC_PACKED {
    uint32_t baud;         /* 0 = keep current baud; else switch after reply TX drains */
    uint16_t arena_bytes;  /* 0=default, 0xFFFF=64KiB, exact bytes, or ARENA_RANGE(min,max) */
    uint8_t  flags;        /* COPROC_OPEN_FLAG_* */
    uint8_t  reserved;     /* 0 */
} coproc_cmd_ping_open_t;  /* 8 B */

typedef struct COPROC_PACKED {
    uint8_t  proto_version;
    uint8_t  xport_mode;
    uint8_t  active_flags;
    uint8_t  reserved;    /* Extended capability bitmask (COPROC_EXT_CAP_*); 0 on legacy FW */
    uint32_t capabilities;
    uint32_t arena_cap;
    uint32_t arena_used;
    uint16_t max_payload;
    uint16_t max_fb_pixels;
} coproc_rsp_pong_t;

/* Deferred active-video overlap poll (COPROC_CMD_ASYNC_POLL = 0x1D).
 * Host kicks off VM_STEP / CPU_STEP at the end of VBLANK with COPROC_FLAG_DEFER_RSP;
 * coprocessor executes during the 13.2ms active display and caches the response.
 * Next VBLANK, host sends ASYNC_POLL to collect the cached reply with 0.0ms stall. */
#define COPROC_ASYNC_POLL_ENVELOPE (1u << 0) /* Wrap reply in coproc_rsp_async_status_t */
#define COPROC_ASYNC_POLL_PEEK     (1u << 1) /* Keep cached reply valid after poll */

typedef struct COPROC_PACKED {
    uint8_t  flags;        /* COPROC_ASYNC_POLL_* (0 => unwrap original opcode directly) */
} coproc_cmd_async_poll_t;

typedef struct COPROC_PACKED {
    uint8_t  ready;        /* 1 = cached deferred response present, 0 = none/empty */
    uint8_t  orig_opcode;  /* Cached COPROC_RSP_* opcode */
    uint8_t  orig_seq;     /* Sequence ID of original deferred request */
    uint8_t  reserved;
    /* Followed by cached response payload when ready==1 and ENVELOPE mode */
} coproc_rsp_async_status_t;

/* Single-packet VBLANK combo (COPROC_CMD_FRAME_SYNC = 0x1E / RSP = 0x93).
 * Merges ASYNC_POLL + APU_RENDER + FB_READ_DIRTY_BATCH into ONE UART round-trip:
 * reply body is [async_payload][audio_payload][dirty strip records...]. */
#define COPROC_FSYNC_AUTO_DIRTY    (1u << 0) /* OR in firmware fb_dirty_rows[] */
#define COPROC_FSYNC_INCLUDE_ASYNC (1u << 1) /* Attach cached DEFER_RSP reply */
#define COPROC_FSYNC_INCLUDE_AUDIO (1u << 2) /* Render & attach APU audio frame */
#define COPROC_FSYNC_PEEK_ASYNC    (1u << 3) /* Keep async_ready valid after sync */
#define COPROC_FSYNC_AUDIO_DECIM2  (1u << 4) /* Pass COPROC_APU_RENDER_DECIM2 */

#define COPROC_FSYNC_RSP_MORE_DIRTY (1u << 0) /* Additional dirty strips remain */

typedef struct COPROC_PACKED {
    uint16_t audio_samples; /* 0 => out_rate/60 default */
    uint8_t  audio_fmt;     /* 0xFF => APU default out_fmt */
    uint8_t  strip_lines;   /* 0 => 4, clamped 1..16 */
    uint8_t  pack_mode;     /* COPROC_FB_PACK_RAW / RLE / DIRTY_RLE / SPAN_RLE / RUN4 / DIRTY_RUN4 */
    uint8_t  start_strip;   /* round-robin start strip */
    uint16_t max_bytes;     /* 0 => COPROC_MAX_PAYLOAD */
    uint8_t  flags;         /* COPROC_FSYNC_* */
    uint8_t  reserved;
    uint8_t  dirty_mask[8]; /* optional host-supplied 64-strip bitmask */
} coproc_cmd_frame_sync_t; /* 18 B */

typedef struct COPROC_PACKED {
    uint8_t  async_ready;       /* 1 if deferred reply attached */
    uint8_t  async_op;          /* deferred response opcode */
    uint8_t  async_seq;         /* deferred response seq */
    uint8_t  audio_fmt;         /* rendered audio format (COPROC_APU_OUT_NONE if skipped) */
    uint16_t async_bytes;       /* byte length of attached async payload */
    uint16_t audio_samples;     /* number of rendered audio samples */
    uint16_t audio_bytes;       /* byte length of attached audio payload */
    uint8_t  audio_active_mask; /* APU active voice bitmask */
    uint8_t  strip_lines;       /* lines per strip */
    uint8_t  pack_mode;         /* RAW / RLE / DIRTY_RLE / SPAN_RLE / RUN4 / DIRTY_RUN4 */
    uint8_t  strips_sent;       /* count of strip records following audio */
    uint8_t  next_strip;        /* next round-robin strip index */
    uint8_t  flags;             /* COPROC_FSYNC_RSP_* */
    uint8_t  sent_mask[8];      /* bitmask of strips included */
    /* Followed by:
     *   uint8_t async_payload[async_bytes]
     *   uint8_t audio_payload[audio_bytes]
     *   strips_sent * { coproc_fb_batch_strip_t hdr; uint8_t data[hdr.data_bytes]; } */
} coproc_rsp_frame_sync_t; /* 24 B */

/* Universal Compressed Save-State Snapshot (COPROC_CMD_STATE_SNAP = 0x1F / RSP = 0x94).
 * Packs CPU + VM + MMIO + APU + selected arena slots into a CRC32-verified PackBits
 * "UZSS" container stored in an arena slot or ESP8266 Flash offset. */
enum {
    COPROC_SNAP_OP_SAVE_SLOT     = 0, /* Serialize & RLE-pack into arena dst_slot */
    COPROC_SNAP_OP_RESTORE_SLOT  = 1, /* Verify CRC32 & restore from arena dst_slot */
    COPROC_SNAP_OP_SAVE_FLASH    = 2, /* Serialize & RLE-pack to flash_off via flash_write_fn */
    COPROC_SNAP_OP_RESTORE_FLASH = 3  /* Verify CRC32 & restore from flash_off via flash_read_fn */
};

enum {
    COPROC_SNAP_OK          = 0,
    COPROC_SNAP_ERR_BAD_HDR = 1, /* Missing "UZSS" magic or unsupported version */
    COPROC_SNAP_ERR_BAD_CRC = 2, /* IEEE CRC32 mismatch */
    COPROC_SNAP_ERR_OOM     = 3, /* Destination slot/max_bytes/heap too small */
    COPROC_SNAP_ERR_IO      = 4  /* Flash callback missing or returned error */
};

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_SNAP_OP_* */
    uint8_t  dst_slot;    /* Arena slot for SAVE_SLOT / RESTORE_SLOT (excluded from slot_mask) */
    uint16_t slot_mask;   /* Bitmask of arena slots 0..15 to snapshot (0 => all active != dst_slot) */
    uint32_t flash_off;   /* Flash byte offset for SAVE_FLASH / RESTORE_FLASH */
    uint32_t max_bytes;   /* Max compressed bytes allowed (0 => auto/slot capacity) */
} coproc_cmd_state_snap_t; /* 12 B */

typedef struct COPROC_PACKED {
    uint8_t  status;      /* COPROC_SNAP_* */
    uint8_t  op;          /* echoed COPROC_SNAP_OP_* */
    uint16_t slots_mask;  /* actual bitmask of arena slots saved/restored */
    uint32_t raw_bytes;   /* uncompressed snapshot payload bytes */
    uint32_t comp_bytes;  /* total stored bytes (incl. 20 B UZSS header) */
    uint32_t crc32;       /* IEEE CRC32 of compressed payload */
} coproc_rsp_state_snap_t; /* 16 B */

/* EXEC_CHAIN sub-command header & bundled reply item header */
typedef struct COPROC_PACKED {
    uint8_t  opcode;
    uint8_t  flags;
    uint16_t length;
} coproc_chain_item_t;

typedef struct COPROC_PACKED {
    uint8_t  opcode;      /* COPROC_RSP_* of sub-command */
    uint8_t  reserved;
    uint16_t length;      /* Byte count immediately following */
} coproc_chain_rsp_item_t;

/* =========================================================================
 * Pixel Formats, Compression Modes & Uzebox HAM4 Constants
 * ========================================================================= */
enum {
    COPROC_FMT_1BPP          = 0x01,
    COPROC_FMT_2BPP          = 0x02,
    COPROC_FMT_4BPP          = 0x03,
    COPROC_FMT_8BPP          = 0x04,
    COPROC_FMT_HAM4          = 0x05
};

enum {
    COPROC_FB_PACK_RAW       = 0x00,
    COPROC_FB_PACK_RLE       = 0x01,
    COPROC_FB_PACK_XOR_RLE   = 0x02,
    COPROC_FB_PACK_DIRTY_XOR = 0x03, /* row-dirty bitmask + XOR_RLE changed rows */
    COPROC_FB_PACK_BTC4      = 0x04, /* 4x4 2-color block (4 B/block, optional delta) */
    COPROC_FB_PACK_DIRTY_RLE = 0x05, /* row-dirty bitmask + RLE (0 B shadow FB) */
    COPROC_FB_PACK_CCC       = 0x06, /* 4x4 2-color, UzenetTube CCC row layout */
    COPROC_FB_PACK_SPAN_RLE  = 0x07, /* row-dirty bitmask + per-row [x0_byte, len, RLE] */
    COPROC_FB_PACK_RUN4      = 0x08, /* 16-color pixel runs, 1 B per run (see below) */
    COPROC_FB_PACK_DIRTY_RUN4 = 0x09, /* row-dirty bitmask + RUN4 changed rows */
    COPROC_FB_PACK_LZ4_8      = 0x0A, /* 256B-window 1B-offset LZ4 across lines (+READ_DELTA for XOR) */
    COPROC_FB_PACK_DIRTY_LZ4_8 = 0x0B /* row-dirty bitmask + LZ4_8 across dirty rows (+READ_DELTA for XOR) */
};

/* LZ4-8 stream format (COPROC_FB_PACK_LZ4_8 / COPROC_FB_PACK_DIRTY_LZ4_8):
 * Identical to standard LZ4 block format except match offset is 1 byte storing
 * (dist - 1) for dist in 1..256, so an ATmega644 receiver only needs a 256-byte
 * page-aligned ring buffer (single-cycle 8-bit wraparound; reading ring[r++]
 * before writing ring[w++] handles dist=256 naturally!) while spanning 2 full
 * 128B 8bpp rows (Bayer 2x2 y-2!) or 3+ 4bpp rows.
 *   sequence: [token: lit_hi4 | (match-4)_lo4]
 *             [optional lit_ext bytes (255..., <255) if lit_hi4 == 15]
 *             [lit_len raw bytes]
 *             (stop here if end of payload)
 *             [offset_minus_1: 0..255 -> dist = offset_minus_1 + 1 (1..256)]
 *             [optional match_ext bytes (255..., <255) if lo4 == 15]
 * Copy match_len = lo4 + 4 (+ ext) bytes from (out - dist), overlap allowed.
 * In DIRTY_LZ4_8, a row-dirty bitmask of (lines_done + 7) / 8 bytes precedes the
 * LZ4-8 stream covering the concatenated dirty rows. When COPROC_FB_READ_DELTA is
 * set in req.reserved, each encoded row is XOR'd against fb_prev (like DIRTY_XOR). */

/* RUN4 line: one byte per run of equal 4-bit pixels, (color << 4) | n, left pixel first.
 *   n = 1..14  the next n pixels are color
 *   n = 0      the rest of the line is color
 *   n = 15     a length byte follows: 15..255 pixels of color, or 0 at the start of a
 *              line: raw_stride unpacked 4bpp bytes follow (a line never exceeds raw + 2)
 * There is no end-of-line byte: a line ends after raw_stride * 2 pixels. Other pixel
 * formats are coded as if their packed bytes were 4bpp, which is lossless but packs less.
 * Firmware without RUN4 answers COPROC_ERR_UNSUPPORTED. */
#define COPROC_RUN4_LONG 0x0Fu
#define COPROC_RUN4_RAW  0x0Fu

#define COPROC_FB_READ_EVEN      (1u << 0) /* interlace: even rows only */
#define COPROC_FB_READ_ODD       (1u << 1) /* interlace: odd rows only */
#define COPROC_FB_READ_DELTA     (1u << 2) /* BTC4/CCC: delta-encoded changed blocks */
#define COPROC_FB_READ_HALF_X    (1u << 3) /* 2x horizontal downsample (e.g. 320 -> 160) */
#define COPROC_FB_READ_CAP256(n) ((uint8_t)(((n) & 0x0Fu) << 4)) /* cap reply body to n*256 B (0=max) */

#define COPROC_RLE_EOL           0x80u
#define COPROC_HAM4_OP_LOAD      0x00u
#define COPROC_HAM4_OP_MOD_R     0x04u
#define COPROC_HAM4_OP_MOD_G     0x08u
#define COPROC_HAM4_OP_MOD_B     0x0Cu
#define COPROC_PACK_4BPP(hi, lo) ((uint8_t)(((hi) << 4) | ((lo) & 0x0Fu)))

/* =========================================================================
 * 1. Generic Static Arena Buffers (CMD_ARENA_LOAD)
 * ========================================================================= */
enum {
    COPROC_BUF_RAW          = 0x00,
    COPROC_BUF_TEX_LUT      = 0x01,
    COPROC_BUF_PLANE_TREE   = 0x02,
    COPROC_BUF_SEGMENTS_2D  = 0x03,
    COPROC_BUF_VERTS_3D     = 0x04,
    COPROC_BUF_PRIMS_3D     = 0x05,
    COPROC_BUF_SPRITE_SHEET = 0x06,
    COPROC_BUF_TILEMAP      = 0x07,
    COPROC_BUF_VM_CODE      = 0x08,
    COPROC_BUF_VM_DATA      = 0x09,
    COPROC_BUF_CPU_MEM      = 0x0A,
    COPROC_BUF_NAV_GRID     = 0x0B,
    COPROC_BUF_APU_DATA     = 0x0C,
    COPROC_BUF_PORTAL_SCENE = 0x0D
};

typedef struct COPROC_PACKED {
    uint8_t  slot_id;
    uint8_t  buf_type;
    uint16_t byte_offset;
    uint16_t total_bytes;
} coproc_cmd_arena_load_t;

typedef struct COPROC_PACKED {
    uint16_t spiram_addr_lo;
    uint8_t  spiram_addr_hi;
    uint8_t  width_shift;
    uint8_t  height;
    uint8_t  flags;
} coproc_tex_lut_entry_t;

/* =========================================================================
 * 2. Geometry, Tree Walk, Sort, Raycast, Collide, Math, SFX, Pathfind
 * ========================================================================= */
typedef struct COPROC_PACKED {
    int16_t  nx;
    int16_t  ny;
    int32_t  d;
    int16_t  front; /* >=0 node index, <0 leaf (~idx) */
    int16_t  back;  /* >=0 node index, <0 leaf (~idx) */
} coproc_plane_node_t;

typedef struct COPROC_PACKED {
    uint8_t  tree_slot;
    uint8_t  flags;      /* bit 0: back-to-front instead of front-to-back */
    int16_t  root_node;
    int16_t  cam_x;
    int16_t  cam_y;
    uint16_t max_leaves;
} coproc_cmd_walk_tree_t;

typedef struct COPROC_PACKED {
    uint16_t count;
    /* Followed by uint16_t leaves[count] */
} coproc_rsp_leaf_list_t;

typedef struct COPROC_PACKED {
    int16_t  x, y, z;
    uint16_t reserved;
} coproc_vert3d_t;

typedef struct COPROC_PACKED {
    uint16_t v0, v1, v2;
    uint8_t  color;
    uint8_t  flags;        /* COPROC_PRIM3D_* for MESH; XFORM_PROJECT only passes them on */
} coproc_prim3d_t;

/* A flat four-sided face in the same 8 bytes, for MESH only. Corners go round the outline,
 * wound like a triangle's; indices are 12 bits, d being split over the top bits of v0..v2.
 * Use as an initializer: { COPROC_QUAD3D(a, b, c, d, color) } */
#define COPROC_PRIM3D_QUAD 0x80u
#define COPROC_QUAD3D(a, b, c, d, color) \
    (uint16_t)((a) | ((d) & 0x00Fu) << 12), (uint16_t)((b) | ((d) & 0x0F0u) << 8), \
    (uint16_t)((c) | ((d) & 0xF00u) << 4), (color), COPROC_PRIM3D_QUAD

typedef struct COPROC_PACKED {
    uint8_t  vert_slot;
    uint8_t  prim_slot;
    uint8_t  flags;     /* bit 0: cull backface */
    uint8_t  reserved;
    int16_t  cam_x, cam_y, cam_z;
    int16_t  yaw;       /* 0..65535 full circle */
    int16_t  pitch;     /* 0..65535 full circle */
    int16_t  focal_q8;  /* focal length in pixels (Q0) or Q8.0 scale */
    int16_t  half_w, half_h;
    int16_t  near_z;
    uint16_t prim_count;
} coproc_cmd_xform_project_t;

typedef struct COPROC_PACKED {
    int16_t  x0, y0, x1, y1, x2, y2;
    int16_t  depth_z;
    uint8_t  color;
    uint8_t  flags;
    uint16_t prim_id;
} coproc_draw_tri_t;

typedef struct COPROC_PACKED {
    uint16_t count;
    uint16_t item_size;
} coproc_rsp_draw_list_t;

typedef struct COPROC_PACKED {
    uint8_t  flags;     /* bit 0: descending */
    uint8_t  reserved;
    uint16_t count;
    /* Followed by coproc_sort_entry_t entries[count] */
} coproc_cmd_sort_index_t;

typedef struct COPROC_PACKED {
    int32_t  key;
    uint16_t id;
    uint16_t reserved;
} coproc_sort_entry_t;

typedef struct COPROC_PACKED {
    int16_t  x0, y0, x1, y1;
    uint16_t tag;
    uint16_t flags;
} coproc_seg2d_t;

typedef struct COPROC_PACKED {
    int16_t  ox, oy;
    int16_t  dx, dy;
    uint16_t max_dist;
    uint16_t mask;
} coproc_ray_query_t;

typedef struct COPROC_PACKED {
    uint8_t  seg_slot;
    uint8_t  reserved;
    uint16_t ray_count;
    /* Followed by coproc_ray_query_t rays[ray_count] */
} coproc_cmd_ray_batch_t;

typedef struct COPROC_PACKED {
    uint8_t  hit;
    uint8_t  reserved;
    uint16_t seg_idx;
    uint16_t tag;
    uint16_t dist_q8;
    int16_t  hx, hy;
} coproc_ray_hit_t;

typedef struct COPROC_PACKED {
    int16_t  x0, y0, x1, y1;
    uint16_t id;
    uint16_t mask;
} coproc_aabb_t;

typedef struct COPROC_PACKED {
    uint16_t box_count;
    uint16_t max_pairs;
    /* Followed by coproc_aabb_t boxes[box_count] */
} coproc_cmd_collide_batch_t;

typedef struct COPROC_PACKED {
    uint16_t a;
    uint16_t b;
} coproc_collide_pair_t;

enum {
    COPROC_MATH_ATAN2   = 0x01,
    COPROC_MATH_HYPOT   = 0x02,
    COPROC_MATH_SINCOS  = 0x03, /* returns (sin_q14 << 16) | (cos_q14 & 0xFFFF) */
    COPROC_MATH_NOISE2D = 0x04  /* input x,y in Q8.8, returns 0..65535 */
};

typedef struct COPROC_PACKED {
    uint8_t  math_op;
    uint8_t  reserved;
    uint16_t count;
    /* Followed by coproc_math_in_t items[count] */
} coproc_cmd_math_batch_t;

typedef struct COPROC_PACKED {
    int16_t  a;
    int16_t  b;
} coproc_math_in_t;

typedef struct COPROC_PACKED {
    int16_t  x, y, z;
    uint16_t sfx_id;
    uint16_t max_dist;
    uint8_t  base_vol;
    uint8_t  flags;
} coproc_sfx_emitter_t;

typedef struct COPROC_PACKED {
    int16_t  lx, ly, lz;
    int16_t  yaw;       /* 0..65535 */
    uint16_t count;
    uint16_t max_triggers;
    /* Followed by coproc_sfx_emitter_t emitters[count] */
} coproc_cmd_spatial_sfx_t;

typedef struct COPROC_PACKED {
    uint16_t sfx_id;
    uint8_t  volume;
    int8_t   pan;       /* -100..+100 */
    uint16_t dist;
} coproc_sfx_trigger_t;

typedef struct COPROC_PACKED {
    uint8_t  nav_slot;
    uint8_t  flags;     /* bit 0: allow 8-way diagonal, bit 1: A* (default BFS) */
    uint16_t width;
    uint16_t height;
    uint16_t sx, sy;
    uint16_t gx, gy;
    uint16_t max_steps;
} coproc_cmd_pathfind_t;

typedef struct COPROC_PACKED {
    uint8_t  found;
    uint8_t  reserved;
    uint16_t length;
    /* Followed by uint16_t xy[length*2] (x,y pairs) */
} coproc_rsp_path_result_t;

/* Doom-style 2D wall span emitter (from COPROC_BUF_SEGMENTS_2D) */
typedef struct COPROC_PACKED {
    uint8_t  seg_slot;
    uint8_t  col_start;
    uint16_t col_count;
    int16_t  cam_x, cam_y;
    int16_t  yaw;          /* 0..65535 */
    int16_t  focal;
    int16_t  half_h;
    int16_t  wall_h;       /* world wall height in same units as segments */
    int16_t  near_z;
    uint16_t mask;
} coproc_cmd_span_walls_t;

typedef struct COPROC_PACKED {
    uint8_t  x;
    uint8_t  y0;
    uint8_t  y1;
    uint8_t  light;        /* 0..255 distance-attenuated brightness */
    uint16_t tex_tag;
    uint16_t u;            /* horizontal texture coordinate */
} coproc_wall_span_t;

/* Generic 2.5D BSP + Frustum/AABB + Projection + Portal-Aperture HLR Renderer
 * (COPROC_CMD_PORTAL_RENDER = 0x10).
 * Coordinate convention: right-handed Y-up (+X East, +Y North, CCW yaw 0..65535
 * where yaw=0 faces +X; matches Doom WAD BSP / seg winding natively).
 * Supports both Compact (9B node, 2B leaf offset, 6B seg, 4B sector) and
 * Standard (12B coproc_plane_node_t, 4B leaf, 8B seg, 8B sector) scene layouts,
 * wireframe line-list output, solid/Bayer-dithered walls with optional outlines,
 * column-major 1/2/4/8bpp low-res wall textures, world-space textured floors &
 * ceilings, cylindrical parallax skybox, and depth-clipped 3D billboards. */
enum {
    COPROC_PORTAL_OUT_WIRE_LINES  = 0, /* Reply: COPROC_RSP_LINE_LIST (0x90) */
    COPROC_PORTAL_OUT_FB_WIRE     = 1, /* Draw clipped wireframe into FB */
    COPROC_PORTAL_OUT_FB_SOLID    = 2, /* Solid/shaded walls + flats + skybox into FB */
    COPROC_PORTAL_OUT_FB_TEXTURED = 3, /* Textured walls + flats + skybox into FB */
    COPROC_PORTAL_OUT_WALL_SPANS  = 4  /* Reply: COPROC_RSP_SPAN_LIST (0x8C) */
};

#define COPROC_PORTAL_FMT_COMPACT    (1u << 0) /* 9B nodes, 2B leaves, 6B segs, 4B sectors */
#define COPROC_PORTAL_FLAG_CLEAR_FB  (1u << 1) /* Clear FB before rendering */
#define COPROC_PORTAL_FLAG_DITHER    (1u << 2) /* 4x4 Bayer dither shading (1bpp/2bpp) */
#define COPROC_PORTAL_FLAG_OUTLINE   (1u << 3) /* Overlay wire_color outlines on solid/tex */
#define COPROC_PORTAL_FLAG_NS_SHADE  (1u << 4) /* Subtle N/S vs E/W fake wall contrast */
#define COPROC_PORTAL_FLAG_WRITE_Z   (1u << 5) /* Write 8-bit wall depth into fb_zbuf */
#define COPROC_PORTAL_FLAG_TEX_FLATS (1u << 6) /* Perspective-correct textured floors/ceils */
#define COPROC_PORTAL_FLAG_LINE_COL  (1u << 7) /* OUT_WIRE_LINES: 5B {x0,y0,x1,y1,col} */

/* Segment flags (4-bit in compact segs, 8-bit in standard segs) */
#define COPROC_PSEG_SKY_CEIL         (1u << 0) /* Suppress ceiling/upper sky edge */
#define COPROC_PSEG_NO_VERT0         (1u << 1) /* Omit left vertical wireframe/outline */
#define COPROC_PSEG_NO_VERT1         (1u << 2) /* Omit right vertical wireframe/outline */
#define COPROC_PSEG_TWO_SIDE         (1u << 3) /* Explicit two-sided portal flag */

/* Sector flags (4-bit in compact sectors, 8-bit in standard sectors) */
#define COPROC_PSEC_SKY_CEIL         (1u << 0) /* Ceiling renders parallax skybox / sky_color */
#define COPROC_PSEC_SKY_FLOOR        (1u << 1) /* Floor renders sky_color / parallax skybox */

/* Texture / Flat / Sky format byte helpers:
 *   tex_wh_fmt / flat_wh_fmt:
 *     [1:0] = log2(W) - 3 (0=8, 1=16, 2=32, 3=64)
 *     [3:2] = log2(H) - 3 (0=8, 1=16, 2=32, 3=64)
 *     [5:4] = bpp (0=1bpp, 1=2bpp, 2=4bpp, 3=8bpp)
 *     [6]   = scale_2x (1 => 2 world units per texel)
 *     [7]   = in_flash (read from flash store via flash_read_fn)
 *   sky_wh_fmt:
 *     [1:0] = log2(W) - 4 (0=16, 1=32, 2=64, 3=128)
 *     [3:2] = log2(H) - 4 (0=16, 1=32, 2=64, 3=128)
 *     [5:4] = bpp (0=1bpp, 1=2bpp, 2=4bpp, 3=8bpp)
 *     [6]   = tile_2x (1 => 2 full sky repeats per 360 deg, else 1)
 *     [7]   = in_flash */
#define COPROC_PTEX_FMT(w_code, h_code, bpp, opt, flash) \
    ((uint8_t)(((w_code) & 3u) | (((h_code) & 3u) << 2) | \
               (((bpp) & 3u) << 4) | (((opt) & 1u) << 6) | (((flash) & 1u) << 7)))

typedef struct COPROC_PACKED {
    int16_t  x, y;
} coproc_portal_vert_t; /* 4 B */

typedef struct COPROC_PACKED {
    int16_t  x, y;         /* partition origin */
    int8_t   dx, dy;       /* partition direction vector */
    uint8_t  c0_lo;        /* child0[7:0] (front/right side) */
    uint8_t  c1_lo;        /* child1[7:0] (back/left side) */
    uint8_t  c_hi;         /* [3:0]=child0[11:8], [7:4]=child1[11:8]; bit 11 (0x800)=LEAF */
} coproc_portal_node9_t; /* 9 B, up to 2048 nodes & 2048 leaves */

#define COPROC_PNODE9_LEAF  0x0800u

typedef struct COPROC_PACKED {
    uint16_t first_seg;
    uint8_t  seg_count;
    uint8_t  sector;
} coproc_portal_leaf4_t; /* 4 B (standard; compact uses uint16_t first_seg[N+1]) */

typedef struct COPROC_PACKED {
    int16_t  min_x, max_x, min_y, max_y;
} coproc_portal_aabb_t; /* 8 B (optional per-node bounding box) */

typedef struct COPROC_PACKED {
    uint8_t  v0_lo;        /* v0[7:0] */
    uint8_t  v1_lo;        /* v1[7:0] */
    uint8_t  v_hi_flags;   /* [1:0]=v0[9:8], [3:2]=v1[9:8], [7:4]=COPROC_PSEG_* */
    uint8_t  front_sec;    /* 0..254 */
    uint8_t  back_sec;     /* 0xFF = solid 1-sided wall, else 0..254 portal */
    uint8_t  material;     /* wall color or texture ID (0..255) */
} coproc_portal_seg6_t; /* 6 B, up to 1024 verts */

typedef struct COPROC_PACKED {
    uint16_t v0, v1;
    uint8_t  front_sec;
    uint8_t  back_sec;     /* 0xFF = solid 1-sided wall */
    uint8_t  material;     /* wall color or texture ID */
    uint8_t  flags;        /* COPROC_PSEG_* */
} coproc_portal_seg8_t; /* 8 B, up to 65535 verts */

typedef struct COPROC_PACKED {
    int8_t   floor_z;      /* world Z = floor_z << z_shift */
    int8_t   ceil_z;       /* world Z = ceil_z << z_shift */
    uint8_t  fc_mat;       /* [3:0]=floor color/flat ID, [7:4]=ceil color/flat ID */
    uint8_t  light_flags;  /* [3:0]=light (0..15 -> 0..255), [7:4]=COPROC_PSEC_* */
} coproc_portal_sec4_t; /* 4 B */

typedef struct COPROC_PACKED {
    int16_t  floor_z;
    int16_t  ceil_z;
    uint8_t  floor_mat;    /* floor color or flat texture ID */
    uint8_t  ceil_mat;     /* ceiling color or flat texture ID */
    uint8_t  light;        /* 0..255 */
    uint8_t  flags;        /* COPROC_PSEC_* */
} coproc_portal_sec8_t; /* 8 B */

#define COPROC_PSPR_WIRE_BOX  (1u << 0) /* Draw wireframe bounding box */
#define COPROC_PSPR_SOLID     (1u << 1) /* Draw solid/shaded billboard rectangle */
#define COPROC_PSPR_TEXTURED  (1u << 2) /* Draw column-major textured billboard from tex_slot */
#define COPROC_PSPR_KEY_TRANS (1u << 3) /* Skip texel 0 as transparent */

typedef struct COPROC_PACKED {
    int16_t  x, y, z;      /* world base center */
    uint8_t  half_w;       /* world half-width (shifted by z_shift if compact) */
    uint8_t  height;       /* world height (shifted by z_shift if compact) */
    uint8_t  material;     /* color or texture ID in tex_slot */
    uint8_t  flags;        /* COPROC_PSPR_* */
    uint16_t tex_off;      /* optional override byte offset in tex_slot (0 => use material) */
} coproc_portal_sprite_t; /* 12 B */

typedef struct COPROC_PACKED {
    uint8_t  out_mode;     /* COPROC_PORTAL_OUT_* */
    uint8_t  flags;        /* COPROC_PORTAL_FMT_COMPACT | COPROC_PORTAL_FLAG_* */
    uint8_t  vert_slot;
    uint8_t  node_slot;
    uint8_t  leaf_slot;
    uint8_t  seg_slot;
    uint8_t  sector_slot;
    uint8_t  aabb_slot;    /* 0xFF = omit AABB culling */
    uint8_t  tex_slot;     /* 0xFF = none; column-major wall/sprite textures */
    uint8_t  flat_slot;    /* 0xFF = reuse tex_slot (or flat color if !TEX_FLATS) */
    uint8_t  sky_slot;     /* 0xFF = flat sky_color; column-major parallax skybox */
    uint8_t  pal_slot;     /* 0xFF = direct color; else light_bands * (16B or 256B) LUT */
    uint8_t  tex_wh_fmt;   /* wall texture dims/bpp/flash */
    uint8_t  flat_wh_fmt;  /* floor/ceiling flat dims/bpp/flash */
    uint8_t  sky_wh_fmt;   /* skybox dims/bpp/tile_2x/flash */
    uint8_t  z_shift;      /* compact sector Z & sprite scale shift (e.g. 3 => *8) */
    uint16_t root_node;    /* BSP root index */
    int16_t  cam_x, cam_y, cam_z;
    uint16_t yaw;          /* 0..65535 CCW */
    int16_t  pitch_px;     /* Y-shear horizon offset in pixels (+ looks up) */
    uint16_t focal;        /* projection scale in pixels */
    uint16_t near_z;       /* near clip plane (e.g. 4 or 8) */
    uint16_t vp_w, vp_h;   /* viewport size (vp_w <= 256) */
    uint8_t  wire_color;   /* wireframe & solid-outline color */
    uint8_t  sky_color;    /* fallback solid sky color */
    uint16_t max_lines;    /* cap for OUT_WIRE_LINES / OUT_WALL_SPANS (0 = max payload) */
    uint8_t  sprite_count; /* 0..32 trailing coproc_portal_sprite_t items */
    uint8_t  light_bands;  /* 0 = direct color; 1..16 = shade LUT bands in pal_slot */
    /* Followed by sprite_count * coproc_portal_sprite_t */
} coproc_cmd_portal_render_t; /* 40 B */

typedef struct COPROC_PACKED {
    uint8_t  x0, y0, x1, y1;
    uint8_t  color;        /* only present when stride == 5 (COPROC_PORTAL_FLAG_LINE_COL) */
} coproc_line2d_t;

typedef struct COPROC_PACKED {
    uint16_t count;
    uint8_t  stride;       /* 4 = {x0,y0,x1,y1}, 5 = {x0,y0,x1,y1,color} */
    uint8_t  flags;        /* bit 0: truncated at max_lines */
    /* Followed by count * stride bytes */
} coproc_rsp_line_list_t;

/* RTS Flow-Field (shared BFS direction map for many units) */
typedef struct COPROC_PACKED {
    uint8_t  nav_slot;
    uint8_t  flags;        /* bit 0: allow 8-way diagonal */
    uint16_t width;
    uint16_t height;
    uint16_t gx, gy;       /* goal cell */
} coproc_cmd_flow_field_t;

/* Grid FOV / Fog-of-War (1-bit-per-cell visibility mask) */
typedef struct COPROC_PACKED {
    uint8_t  nav_slot;
    uint8_t  radius;
    uint16_t width;
    uint16_t height;
    uint16_t ox, oy;       /* viewer cell */
} coproc_cmd_grid_fov_t;

typedef struct COPROC_PACKED {
    uint16_t width;
    uint16_t height;
    uint16_t data_bytes;
    uint8_t  kind;         /* 0=flow dir map (1 B/cell), 1=FOV bitmap (1 bit/cell) */
    uint8_t  reserved;
} coproc_rsp_grid_result_t;

/* =========================================================================
 * 3. Hash, TRNG & LZ4 Decompress
 * ========================================================================= */
typedef struct COPROC_PACKED {
    uint8_t  slot_id;
    uint8_t  reserved;  /* bit 0: CRC32 instead of FNV-1a 32 */
    uint16_t byte_offset;
    uint16_t byte_len;
} coproc_cmd_state_hash_t;

typedef struct COPROC_PACKED {
    uint32_t fnv1a_hash;
    uint32_t hw_trng;
} coproc_rsp_hash_trng_t;

typedef struct COPROC_PACKED {
    uint8_t  dst_slot;          /* 0xFF => reply with COPROC_RSP_DATA_BLOB */
    uint8_t  buf_type;
    uint16_t uncompressed_len;
} coproc_cmd_decompress_t;

/* Streaming inflate (COPROC_CMD_INFLATE_STREAM = 0x5B -> COPROC_RSP_INFLATE = 0x97).
 *
 * BEGIN once, then FEED compressed bytes until the reply says DONE. A reply that
 * says MORE has filled its output: FEED again, starting at the first byte that
 * was not consumed (with no data if all were). Every operation gets a reply.
 * Older firmware answers COPROC_ERR_BAD_OPCODE, which is how to detect it.
 * The decoder holds about 1.7 KiB of heap from BEGIN to END. */
enum {
    COPROC_INFS_OP_BEGIN = 0, /* coproc_cmd_infs_begin_t; drops a stream already open */
    COPROC_INFS_OP_FEED  = 1, /* coproc_cmd_infs_feed_t, then compressed bytes */
    COPROC_INFS_OP_END   = 2  /* free the decoder */
};
enum {
    COPROC_INFS_FMT_RAW  = 0, /* bare deflate, as inside a ZIP member */
    COPROC_INFS_FMT_ZLIB = 1,
    COPROC_INFS_FMT_GZIP = 2  /* .gz, .vgz */
};
enum {
    /* Output comes back in the replies. Needs a window slot of 2^window_bits. */
    COPROC_INFS_SINK_HOST = 0,
    /* Output goes to an arena slot from slot_off on; the slot is the window. */
    COPROC_INFS_SINK_SLOT = 1,
    /* No window at all: replies carry literals and "copy n bytes from d back" for
     * the host to apply to the output it already holds. Bytes 0x00..0x7F: that
     * many plus one literals follow. 0x80..0xFF: copy (byte & 0x7F) + 3 bytes
     * from the distance that follows as uint16_t. */
    COPROC_INFS_SINK_OPS  = 2
};
enum {
    COPROC_INFS_ST_NEED     = 0x00, /* all input used: send the next piece */
    COPROC_INFS_ST_MORE     = 0x01, /* output full: call again */
    COPROC_INFS_ST_DONE     = 0x02, /* end of the stream, lengths and checksum good */
    COPROC_INFS_ST_DATA     = 0x80, /* not valid deflate data, or a wrong header */
    COPROC_INFS_ST_WINDOW   = 0x81, /* reaches back further than window_bits */
    COPROC_INFS_ST_CHECK    = 0x82, /* wrong length or checksum at the end */
    COPROC_INFS_ST_FULL     = 0x83, /* longer than the slot or than limit */
    COPROC_INFS_ST_NOSTREAM = 0x84  /* FEED without BEGIN, or its slot has gone */
};
#define COPROC_INFS_FLAG_CHECKED (1u << 0) /* DONE: the firmware checked the checksum itself */

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_INFS_OP_BEGIN */
    uint8_t  format;      /* COPROC_INFS_FMT_* */
    uint8_t  sink;        /* COPROC_INFS_SINK_* */
    uint8_t  slot;        /* window (HOST) or destination (SLOT); an existing arena slot */
    uint16_t slot_off;
    uint8_t  window_bits; /* HOST: 8..15; 15 suits any stream */
    uint8_t  reserved;
    uint32_t limit;       /* refuse output beyond this many bytes; 0 = no limit */
} coproc_cmd_infs_begin_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_INFS_OP_FEED */
    uint8_t  reserved;
    uint16_t max_out;     /* most data bytes in the reply, 16 up; 0 = as many as fit.
                           * SLOT: most output bytes before MORE, 0 = no limit */
    /* Followed by compressed bytes */
} coproc_cmd_infs_feed_t;

typedef struct COPROC_PACKED {
    uint8_t  status;      /* COPROC_INFS_ST_* */
    uint8_t  flags;       /* COPROC_INFS_FLAG_* */
    uint16_t consumed;    /* input bytes of this packet that need not be sent again */
    uint32_t total_out;   /* uncompressed bytes so far */
    uint32_t check;       /* DONE: the CRC-32 (gzip) or Adler-32 (zlib) from the stream */
    /* Followed by output bytes (HOST) or literals and copies (OPS) */
} coproc_rsp_inflate_t;

/* =========================================================================
 * 4. UART Baud Switch & Programmable PA7/GPIO0 Mux
 * ========================================================================= */
typedef struct COPROC_PACKED {
    uint32_t baud;         /* e.g. 1789772, 894886, 3579545, 0=restore saved */
    uint8_t  flags;        /* reserved */
    uint8_t  reserved[3];
} coproc_cmd_set_baud_t;

#define COPROC_PA7_STAGE_MAX   128u /* matches ESP8266 UART0 TX FIFO */

enum {
    COPROC_PA7_FLOW      = 0, /* default open-drain pause/resume */
    COPROC_PA7_TX_ARM    = 1, /* fire staged 1..128B burst on PA7 edge */
    COPROC_PA7_STEP_TICK = 2, /* advance step/tick counter on PA7 edge */
    COPROC_PA7_IRQ_OUT   = 3, /* ESP pulls PA7 low when staged/data ready */
    COPROC_PA7_AUTO_EXEC = 4  /* execute staged EXEC_CHAIN body on PA7 edge */
};

#define COPROC_PA7_FLAG_REPEAT  (1u << 0) /* re-arm automatically after burst/exec */
#define COPROC_PA7_FLAG_RISING  (1u << 1) /* trigger on rising edge (else falling) */
#define COPROC_PA7_FLAG_RAW     (1u << 2) /* omit 0xA5 header on staged burst */
#define COPROC_PA7_FLAG_TX_GATE (1u << 3) /* PA7_FLOW: pause UART TX while PA7 is HIGH */
#define COPROC_PA7_FLAG_BUNDLE  (1u << 4) /* AUTO_EXEC: bundle sub-replies via BUNDLE_RSP */

typedef struct COPROC_PACKED {
    uint8_t  mode;         /* COPROC_PA7_* */
    uint8_t  flags;        /* COPROC_PA7_FLAG_* */
    uint16_t burst_len;    /* 1..128 (0 => full staged length) */
} coproc_cmd_pa7_mode_t;

/* =========================================================================
 * 5. Internal Framebuffer, HAM4 & RLE Streaming
 * ========================================================================= */
#define COPROC_FB_FLAG_AUTO_CLEAR   (1u << 0)
#define COPROC_FB_FLAG_ZBUFFER      (1u << 1)
#define COPROC_FB_FLAG_DITHER       (1u << 2)
#define COPROC_FB_FLAG_HAM_LINE_RST (1u << 3)
#define COPROC_FB_FLAG_KEEP_PREV    (1u << 4)
#define COPROC_FB_FLAG_PACKED_2BPP  (1u << 5) /* Store FB packed 4 px/B MSB-first (up to 288x216 / 320x200 in 16 KiB) */
#define COPROC_FB_FLAG_PACKED_4BPP  (1u << 6) /* Store FB packed 2 px/B MSB-first (up to 256x192 in 24 KiB, 16 colors) */

typedef struct COPROC_PACKED {
    uint16_t width;
    uint16_t height;
    uint8_t  out_fmt;
    uint8_t  clear_color;
    uint8_t  flags;
    uint8_t  reserved;
    uint8_t  ham_base[4];
    uint8_t  ham_r_levels[4];
    uint8_t  ham_g_levels[4];
} coproc_cmd_fb_config_t;

enum {
    COPROC_FB_OP_CLEAR       = 0x01,
    COPROC_FB_OP_RECT        = 0x02,
    COPROC_FB_OP_LINE        = 0x03,
    COPROC_FB_OP_TRI_FLAT    = 0x04,
    COPROC_FB_OP_SPRITE      = 0x05,
    COPROC_FB_OP_TILEMAP     = 0x06,
    COPROC_FB_OP_MODE7       = 0x07,
    COPROC_FB_OP_FLOOD_FILL  = 0x08,
    COPROC_FB_OP_CIRCLE      = 0x09,
    COPROC_FB_OP_TRI_Z       = 0x0A,
    COPROC_FB_OP_BLEND_STATE = 0x0B,
    COPROC_FB_OP_ROTOZOOM    = 0x0C,
    COPROC_FB_OP_CLIP        = 0x0D,
    COPROC_FB_OP_BLIT_COPY   = 0x0E,
    COPROC_FB_OP_GLYPH_RUN      = 0x0F,
    COPROC_FB_OP_TMS9918        = 0x10,
    COPROC_FB_OP_PARTICLE_BATCH = 0x11,
    COPROC_FB_OP_BILLBOARD_Z    = 0x12,
    COPROC_FB_OP_PAL_REMAP      = 0x13,
    COPROC_FB_OP_TRI_TEX        = 0x14,
    COPROC_FB_OP_GRAD_RECT      = 0x15,
    COPROC_FB_OP_COL_CLIP       = 0x16, /* Per-column [top, bottom) clip ranges */
    COPROC_FB_OP_TEX_COLUMNS    = 0x17, /* Batched vertical textured wall columns */
    COPROC_FB_OP_TEX_SPANS      = 0x18, /* Batched horizontal textured floor/ceiling spans */
    COPROC_FB_OP_LIGHT_TABLE    = 0x19, /* Select 256B light remap table bank */
    COPROC_FB_OP_POLY_FLAT      = 0x1A,
    COPROC_FB_OP_STIC           = 0x1B, /* Native Intellivision AY-3-8900 STIC 16-color renderer */
    COPROC_FB_OP_RASTER_LAYERS  = 0x1C, /* Generic 1bpp scanline bit-layer compositor + overlap mask */
    COPROC_FB_OP_SPHERE_Z       = 0x1D, /* 3D lit/rolling/striped/specular sphere with contact shadow */
    COPROC_FB_OP_LINE_BATCH     = 0x1E, /* Batched clipped vector line segments (optional max/add glow) */
    COPROC_FB_OP_STIPPLE_RECT   = 0x1F, /* 8x8 1bpp repeating stipple/dither pattern fill */
    COPROC_FB_OP_TEXT_GRID      = 0x20, /* Arena-backed cols x rows text/attribute grid */
    COPROC_FB_OP_TILEMAP_4BPP   = 0x21, /* Packed 4bpp multi-layer parallax 8x8 tilemap */
    COPROC_FB_OP_UI_BOX         = 0x22, /* Composite 3D beveled GUI panel/button/window box */
    COPROC_FB_OP_BITMAP_SCALE   = 0x23, /* Nearest-neighbor/AA2X scaled 1/2/4bpp VRAM -> FB blit */
    COPROC_FB_OP_TILE_BLIT      = 0x24, /* Display-list wrapper for planar 1/2/4bpp tile+OAM blit */
    COPROC_FB_OP_SCANLINE_CTL   = 0x25, /* Bind per-scanline scroll/palette raster-split table */
    COPROC_FB_OP_MESH           = 0x26, /* Transform, light, depth-sort and fill a 3D mesh of triangles and quads */
    COPROC_FB_OP_CAMERA_3D      = 0x27, /* Bind shared 3D camera, projection, and directional light state */
    COPROC_FB_OP_HEIGHTFIELD    = 0x28, /* Render arena heightmap or local patch terrain using CAMERA_3D */
    COPROC_FB_OP_MESH_BATCH     = 0x29  /* Render 1..64 instanced 3D meshes sorted far-to-near using CAMERA_3D */
};

#define COPROC_SCANLINE_OVERRIDE_X   (1u << 0) /* Replace scroll_x / src X offset on line y */
#define COPROC_SCANLINE_OVERRIDE_Y   (1u << 1) /* Replace scroll_y / src Y row on line y */
#define COPROC_SCANLINE_PAL_SHIFT    (1u << 2) /* Add pal_shift to bg/bitmap palette index */
#define COPROC_SCANLINE_BLANK        (1u << 3) /* Blank scanline y with pal[0] */

typedef struct COPROC_PACKED {
    int16_t  scroll_x;
    int16_t  scroll_y;
    uint8_t  pal_shift;
    uint8_t  flags;      /* COPROC_SCANLINE_* */
} coproc_scanline_entry_t; /* 6 B/line */

typedef struct COPROC_PACKED {
    uint8_t  op;         /* COPROC_FB_OP_SCANLINE_CTL (0x25) */
    uint8_t  slot;       /* Arena slot holding coproc_scanline_entry_t[], or 0xFF = disable */
    uint16_t off;        /* Byte offset in slot */
    uint16_t count;      /* Number of scanline entries indexed by screen y */
    uint8_t  flags;      /* Reserved (0) */
    uint8_t  reserved;
} coproc_fb_op_scanline_ctl_t; /* 8 B */

#define COPROC_BMSCALE_FMT_1BPP        0u /* 1bpp linear (8 px/byte) */
#define COPROC_BMSCALE_FMT_2BPP_CHUNKY 1u /* 2bpp linear (4 px/byte) */
#define COPROC_BMSCALE_FMT_2BPP_PLANAR 2u /* 2bpp row-planar: lo-plane[stride/2], hi-plane[stride/2] */
#define COPROC_BMSCALE_FMT_4BPP_PACKED 3u /* 4bpp linear (2 px/byte) */

#define COPROC_BMSCALE_FLAG_TRANSP0    (1u << 0) /* Skip source color index 0 */
#define COPROC_BMSCALE_FLAG_LSB_FIRST  (1u << 1) /* Pixel 0 in LSB (default MSB-first) */
#define COPROC_BMSCALE_FLAG_DIRTY_MASK (1u << 2) /* Skip source rows whose dirty_lo/hi bit == 0 */
#define COPROC_BMSCALE_FLAG_AA2X       (1u << 3) /* 2x1 horizontal AA/subpixel downsample (1/2bpp -> pal[0..3]) */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_BITMAP_SCALE (0x23); src_w==0||src_h==0 => probe no-op */
    uint8_t  src_slot;     /* Arena slot containing source bitmap */
    uint8_t  fmt;          /* COPROC_BMSCALE_FMT_* */
    uint8_t  flags;        /* COPROC_BMSCALE_FLAG_* */
    uint16_t src_off;      /* Byte offset of source bitmap in src_slot */
    uint16_t src_stride;   /* Source bytes per row (0 => tight packed from src_w & fmt) */
    uint16_t src_w;        /* Source width in pixels */
    uint16_t src_h;        /* Source height in rows */
    int16_t  dst_x;        /* Destination X in internal FB */
    int16_t  dst_y;        /* Destination Y in internal FB */
    uint16_t dst_w;        /* Destination width in internal FB pixels */
    uint16_t dst_h;        /* Destination height in internal FB rows */
    uint32_t dirty_lo;     /* Optional source-row dirty mask for rows 0..31 */
    uint32_t dirty_hi;     /* Optional source-row dirty mask for rows 32..63 */
    uint8_t  pal[16];      /* Palette remap LUT (1bpp: 0..1, 2bpp: 0..3, 4bpp: 0..15) */
} coproc_fb_op_bitmap_scale_t; /* 44 B */

#define COPROC_UIBOX_SUNKEN   (1u << 0) /* Swap hi/lo bevel colors (sunken well) */
#define COPROC_UIBOX_DOUBLE   (1u << 1) /* 2px bevel border (default 1px) */
#define COPROC_UIBOX_SHADOW   (1u << 2) /* 1px drop shadow on right & bottom in out_col */
#define COPROC_UIBOX_NO_FILL  (1u << 3) /* Draw border only, preserve interior */
#define COPROC_UIBOX_OUTLINE  (1u << 4) /* 1px outer frame in out_col around bevel */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_UI_BOX (0x22); w==0||h==0 is a probe no-op */
    uint8_t  flags;        /* COPROC_UIBOX_* */
    int16_t  x, y;
    uint16_t w, h;
    uint8_t  fill_col;
    uint8_t  hi_col;
    uint8_t  lo_col;
    uint8_t  out_col;      /* Used by COPROC_UIBOX_OUTLINE and COPROC_UIBOX_SHADOW */
} coproc_fb_op_ui_box_t;

#define COPROC_STIPPLE_TRANSPARENT (1u << 0) /* Only paint 1-bits (leave 0-bits untouched) */
#define COPROC_STIPPLE_WORLD_ALIGN (1u << 1) /* Align 8x8 tile to FB (x&7, y&7) */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_STIPPLE_RECT (0x1F) */
    uint8_t  flags;        /* COPROC_STIPPLE_* */
    int16_t  x, y;
    uint16_t w, h;
    uint8_t  fg_col;
    uint8_t  bg_col;
    uint8_t  pat[8];       /* 8x8 1bpp row-major MSB-first pattern mask */
} coproc_fb_op_stipple_rect_t;

#define COPROC_TGRID_OPAQUE   (1u << 0) /* Fill each cell_w x cell_h background */
#define COPROC_TGRID_COLMAJ   (1u << 1) /* Column-major 1bpp font (e.g. UNOS 5x7) */
#define COPROC_TGRID_ATTR     (1u << 2) /* 2 B/cell: [char, attr], attr=(bg<<4)|fg */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_TEXT_GRID (0x20) */
    uint8_t  text_slot;    /* Arena slot containing text (or char+attr) grid */
    uint16_t text_off;     /* Byte offset inside text_slot */
    uint8_t  font_slot;    /* Arena slot containing 1bpp font glyphs */
    uint8_t  cols;         /* Grid width in characters (1..128) */
    uint8_t  rows;         /* Grid height in characters (1..64) */
    uint8_t  cell_w;       /* Horizontal advance per column (px) */
    uint8_t  cell_h;       /* Vertical advance per row (px) */
    uint8_t  glyph_w;      /* Glyph bitmap width (px) */
    uint8_t  glyph_h;      /* Glyph bitmap height (px) */
    uint8_t  first_char;   /* First ASCII code at font offset 0 (e.g. 32) */
    uint8_t  glyph_bytes;  /* Bytes per glyph in font_slot (e.g. 5 or 8) */
    uint8_t  fg_col;       /* Default FG color (used when !COPROC_TGRID_ATTR) */
    uint8_t  bg_col;       /* Default BG color (used when OPAQUE && !ATTR) */
    uint8_t  flags;        /* COPROC_TGRID_* */
    int16_t  x, y;         /* Screen origin */
} coproc_fb_op_text_grid_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_TMS9918 */
    uint8_t  vram_slot;    /* arena slot containing 16 KiB TMS9918A VRAM */
    uint16_t vram_off;     /* byte offset of 16 KiB VRAM inside vram_slot */
    uint8_t  regs[8];      /* TMS9918A VDP registers R0..R7 */
    uint8_t  flags;        /* bit0: force all rows dirty */
    uint8_t  reserved;
    uint16_t status_off;   /* optional byte offset in vram_slot for [spr_stat, dmin, dmax, dirty] (0xFFFF=none) */
} coproc_fb_op_tms9918_t;

#define COPROC_RASTER_TRANSPARENT (1u << 0) /* texel value 0 is not drawn */
#define COPROC_RASTER_FLIP_X      (1u << 1)
#define COPROC_RASTER_COLCLIP     (1u << 2) /* also clip to the column clip buffer */
#define COPROC_RASTER_LIGHT       (1u << 3) /* remap texels through the light table */

enum {
    COPROC_COLCLIP_OPEN      = 0, /* columns x0..x0+count-1 become [0, fb_h); no data */
    COPROC_COLCLIP_SET       = 1, /* data: count x {int16 top, int16 bottom} */
    COPROC_COLCLIP_INTERSECT = 2  /* data as SET; top = max, bottom = min */
};

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_COL_CLIP (0x16) */
    uint8_t  mode;         /* COPROC_COLCLIP_* */
    uint16_t x0;
    uint16_t count;        /* followed by count x coproc_colclip_range_t unless OPEN */
} coproc_fb_op_col_clip_t;

typedef struct COPROC_PACKED {
    int16_t  top;          /* first visible row */
    int16_t  bottom;       /* one past the last visible row */
} coproc_colclip_range_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_TEX_COLUMNS (0x17) */
    uint8_t  tex_slot;
    uint8_t  flags;        /* COPROC_RASTER_* */
    uint8_t  log2_h;       /* texture height = 1 << log2_h (0..8) */
    uint16_t count;        /* followed by count x coproc_tex_column_t */
    uint16_t reserved;
} coproc_fb_op_tex_columns_t;

typedef struct COPROC_PACKED {
    int16_t  x;
    int16_t  y0;           /* first row */
    int16_t  y1;           /* one past the last row */
    uint16_t col;          /* texture column */
    int32_t  v0;           /* Q16.16 texel row at y0 */
    int32_t  dv;           /* Q16.16 per row */
    uint8_t  light;        /* light table index (with COPROC_RASTER_LIGHT) */
    uint8_t  reserved[3];
} coproc_tex_column_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_TEX_SPANS (0x18) */
    uint8_t  tex_slot;
    uint8_t  flags;        /* COPROC_RASTER_* */
    uint8_t  log2_w;       /* 0..8 */
    uint8_t  log2_h;       /* 0..8 */
    uint8_t  reserved;
    uint16_t count;        /* followed by count x coproc_tex_span_t */
} coproc_fb_op_tex_spans_t;

typedef struct COPROC_PACKED {
    int16_t  y;
    int16_t  x0;           /* first column */
    int16_t  x1;           /* one past the last column */
    uint8_t  light;
    uint8_t  reserved;
    int32_t  u0, v0;       /* Q16.16 */
    int32_t  du, dv;       /* Q16.16 per column */
} coproc_tex_span_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_LIGHT_TABLE (0x19) */
    uint8_t  slot;         /* 0xFF or count==0 turns light remapping off */
    uint8_t  count;        /* count x 256B remap tables */
    uint8_t  reserved;
} coproc_fb_op_light_table_t;

#define COPROC_TRITEX_FLAG_KEY_TRANS (1u << 0) /* Skip texels equal to key_color */
#define COPROC_TRITEX_FLAG_WRAP      (1u << 1) /* Wrap UVs modulo tex_w/tex_h (else clamp) */
#define COPROC_TRITEX_FLAG_ZTEST     (1u << 2) /* Depth-test against fb_zbuf */
#define COPROC_TRITEX_FLAG_ZWRITE    (1u << 3) /* Update fb_zbuf on pass (implies ZTEST) */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_TRI_TEX */
    uint8_t  tex_slot;     /* Arena slot holding 8bpp texture */
    uint16_t tex_off;      /* Byte offset in tex_slot */
    uint16_t tex_w;        /* Texture width px */
    uint16_t tex_h;        /* Texture height px */
    uint16_t tex_stride;   /* Bytes per texture row (0 => tex_w) */
    uint8_t  depth;        /* 0..255 Z value when ZTEST/ZWRITE set */
    uint8_t  key_color;    /* Transparent texel when KEY_TRANS set */
    uint8_t  flags;        /* COPROC_TRITEX_FLAG_* */
    uint8_t  reserved;
    int16_t  x0, y0, x1, y1, x2, y2;
    uint8_t  u0, v0, u1, v1, u2, v2;
} coproc_fb_op_tri_tex_t;

#define COPROC_GRAD_FLAG_HORIZ  (1u << 0) /* Horizontal gradient (default vertical) */
#define COPROC_GRAD_FLAG_DITHER (1u << 1) /* 4x4 Bayer dither between c0 and c1 */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_GRAD_RECT */
    uint8_t  flags;        /* COPROC_GRAD_FLAG_* */
    int16_t  x, y;
    uint16_t w, h;
    uint8_t  c0;           /* Start color (BBGGGRRR) */
    uint8_t  c1;           /* End color (BBGGGRRR) */
} coproc_fb_op_grad_rect_t;

#define COPROC_BB_FLAG_KEY_TRANS (1u << 0) /* Skip pixels equal to key_color */
#define COPROC_BB_FLAG_FLIP_X    (1u << 1)
#define COPROC_BB_FLAG_FLIP_Y    (1u << 2)
#define COPROC_BB_FLAG_ZTEST     (1u << 3) /* Depth-test against fb_zbuf */
#define COPROC_BB_FLAG_ZWRITE    (1u << 4) /* Update fb_zbuf on pass (implies ZTEST) */
#define COPROC_BB_FLAG_COLCLIP   (1u << 5) /* Clip per column to COL_CLIP buffer */
#define COPROC_BB_FLAG_LIGHT     (1u << 6) /* Remap texels via LIGHT_TABLE[light] */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_BILLBOARD_Z */
    uint8_t  sheet_slot;   /* Arena slot holding 8bpp source sprite */
    uint16_t src_offset;   /* Byte offset into sheet_slot */
    uint16_t src_w;        /* Source width px */
    uint16_t src_h;        /* Source height px */
    uint16_t sheet_stride; /* Source bytes per row */
    int16_t  dst_x;        /* Destination top-left X */
    int16_t  dst_y;        /* Destination top-left Y */
    uint16_t dst_w;        /* Scaled output width px */
    uint16_t dst_h;        /* Scaled output height px */
    uint8_t  depth;        /* 0..255 Z value when ZTEST/ZWRITE set */
    uint8_t  key_color;    /* Transparent pixel when KEY_TRANS set */
    uint8_t  flags;        /* COPROC_BB_FLAG_* */
    uint8_t  light;        /* Light table index (with COPROC_BB_FLAG_LIGHT) */
} coproc_fb_op_billboard_z_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_PAL_REMAP */
    uint8_t  lut_slot;     /* Arena slot holding remap LUT */
    uint16_t lut_off;      /* Byte offset in lut_slot */
    uint16_t lut_size;     /* 0 => 256; else max index table length */
    int16_t  x, y;         /* Target rectangle top-left */
    uint16_t w, h;         /* Width/height (0 => full fb_w / fb_h) */
} coproc_fb_op_pal_remap_t;

#define COPROC_PB_FLAG_INLINE         (1u << 0) /* Records follow header instead of src_slot */
#define COPROC_PB_FLAG_ZTEST          (1u << 1) /* Depth-test against fb_zbuf when active */
#define COPROC_PB_FLAG_ZWRITE         (1u << 2) /* Update fb_zbuf on pass (implies ZTEST) */
#define COPROC_PB_FLAG_CIRCLE         (1u << 3) /* Round disc when size >= 3 (else square) */
#define COPROC_PB_FLAG_COLOR_OVERRIDE (1u << 4) /* Use header color for all particles */

typedef struct COPROC_PACKED {
    int16_t  x;            /* Screen center X */
    int16_t  y;            /* Screen center Y */
    uint8_t  color;        /* Palette / BBGGGRRR color */
    uint8_t  size;         /* 0 = skip/dead, 1..32 = width/diameter in px */
    uint8_t  depth;        /* 0..255 Z value when ZTEST/ZWRITE set */
    uint8_t  pad;          /* Reserved / caller user byte (ignored) */
} coproc_particle_rec_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_PARTICLE_BATCH */
    uint8_t  src_slot;     /* Arena slot (e.g. VM_DATA) if !INLINE */
    uint16_t src_off;      /* Byte offset in src_slot */
    uint16_t count;        /* Number of particles */
    uint8_t  stride;       /* Bytes/record (0 => sizeof(coproc_particle_rec_t)=8) */
    uint8_t  flags;        /* COPROC_PB_FLAG_* */
    uint8_t  default_size; /* Used if rec.size==0xFF (0 => treat rec.size==0 as skip) */
    uint8_t  color;        /* Used when COLOR_OVERRIDE set */
} coproc_fb_op_particle_batch_t;

#define COPROC_MESH_FLAG_CULL    (1u << 0) /* Skip back faces (same winding as XFORM_PROJECT) */
#define COPROC_MESH_FLAG_NO_SORT (1u << 1) /* Draw in list order instead of far to near */

/* One flat-shaded 3D object, drawn into the FB with nothing sent back.
 * Angles are 0..65535 per turn; the model turns by roll, pitch, then yaw.
 * With normals, level = max(0, n.l) * shades selects a LIGHT_TABLE bank if one
 * is bound, otherwise it is added to the face's colour (palette ramps). */
typedef struct {           /* naturally aligned, no padding */
    uint8_t  op;           /* COPROC_FB_OP_MESH (0x26) */
    uint8_t  vert_slot;    /* coproc_vert3d_t[] */
    uint8_t  prim_slot;    /* coproc_prim3d_t[]: triangles and COPROC_QUAD3D in any mix */
    uint8_t  norm_slot;    /* int8_t[3] unit normal * 127 per face; 0xFF = unlit */
    uint8_t  flags;        /* COPROC_MESH_FLAG_* */
    uint8_t  shades;       /* Light levels (0..shades-1) */
    int8_t   lx, ly, lz;   /* World direction towards the light * 127 */
    uint8_t  aspect;       /* Pixel width / height in 1/16ths; 0 = square pixels */
    int16_t  x, y, z;      /* Model position */
    uint16_t yaw, pitch, roll;
    int16_t  cam_x, cam_y, cam_z;
    uint16_t cam_yaw, cam_pitch;
    int16_t  focal;        /* Focal length in rows (in pixels when they are square) */
    int16_t  half_w, half_h; /* Screen centre */
    int16_t  near_z;       /* Near plane (< 1 => 1); crossing faces are clipped */
    uint16_t prim_first;
    uint16_t prim_count;   /* 0 => all from prim_first */
} coproc_fb_op_mesh_t;     /* 44 B */

/* Shared 3D camera, projection, and light state used by COPROC_FB_OP_HEIGHTFIELD
 * and COPROC_FB_OP_MESH_BATCH so per-frame draw lists avoid repeating camera bytes. */
typedef struct {           /* naturally aligned, no padding */
    uint8_t  op;           /* COPROC_FB_OP_CAMERA_3D (0x27) */
    uint8_t  shades;       /* Light levels (0..shades-1) */
    int8_t   lx, ly, lz;   /* World direction towards the light * 127 */
    uint8_t  aspect;       /* Pixel width / height in 1/16ths; 0 = square pixels */
    int16_t  cam_x, cam_y, cam_z;
    uint16_t cam_yaw, cam_pitch; /* 0..65535 (or signed px pitch if HF_FLAG_PITCH_PX) */
    int16_t  focal;        /* Focal length in rows */
    int16_t  half_w, half_h; /* Screen centre */
    int16_t  near_z;       /* Near plane (< 1 => 1) */
    int16_t  far_z;        /* Far cull distance (0 => unlimited) */
    uint8_t  z_shift;      /* Z-buffer right-shift: zb = clamp(z >> z_shift, 0, 254); 0 => 3 */
    uint8_t  reserved;
} coproc_fb_op_camera_3d_t; /* 28 B */

#define COPROC_HF_FLAG_WRAP       (1u << 0) /* Wrap map X/Z modulo map W/H */
#define COPROC_HF_FLAG_ZBUFFER    (1u << 1) /* Depth-test & write fb_zbuf (if active) */
#define COPROC_HF_FLAG_ATTR_SLOT  (1u << 2) /* attr_slot holds per-cell u8 color */
#define COPROC_HF_FLAG_FACET_ALT  (1u << 3) /* Second triangle of each cell uses color + 1 */
#define COPROC_HF_FLAG_CULL_BACK  (1u << 4) /* Backface-cull terrain triangles */
#define COPROC_HF_FLAG_PATCH_MODE (1u << 5) /* height_slot is local (2R+1)^2 patch at origin */
#define COPROC_HF_FLAG_PITCH_PX   (1u << 6) /* Treat cam_pitch as signed screen-Y px offset */
#define COPROC_HF_FLAG_QUAD_FLAT  (1u << 7) /* Draw un-alternated cells as single quads */

typedef struct {           /* naturally aligned, no padding */
    uint8_t  op;           /* COPROC_FB_OP_HEIGHTFIELD (0x28) */
    uint8_t  height_slot;  /* Arena slot: u8 heightmap[W * H] (row-major: z*W + x) */
    uint8_t  attr_slot;    /* Optional per-cell u8 color slot (0xFF = height ramp) */
    uint8_t  flags;        /* COPROC_HF_FLAG_* */
    uint8_t  map_w_log2;   /* Full map W = 1 << map_w_log2 (3..8 => 8..256) */
    uint8_t  map_h_log2;   /* Full map H = 1 << map_h_log2 (3..8 => 8..256) */
    uint8_t  cell_shift;   /* World cell spacing = 1 << cell_shift (2..10 => 4..1024) */
    uint8_t  patch_radius; /* Half-grid radius (1..12 => side = 2*R+1, max 25x25 verts) */
    uint8_t  base_color;   /* Base palette index (also ground fill when horizon_y >= 0) */
    uint8_t  ramp_levels;  /* Max height ramp step (0..15) */
    uint8_t  ramp_shift;   /* Right-shift on 4-corner height sum (0..10) */
    uint8_t  height_scale; /* Height multiplier in Q2 (0 or 4 => 1.0x; (h*scale)>>2) */
    int16_t  origin_x;     /* World X origin of heightmap[0,0] (or patch origin) */
    int16_t  origin_z;     /* World Z origin of heightmap[0,0] (or patch origin) */
    int16_t  horizon_y;    /* Optional sky/ground split Y (< 0 => off; >= 0 fills) */
    uint8_t  sky_color;    /* Sky fill color when horizon_y >= 0 (0xFF => skip sky) */
    uint8_t  reserved;
} coproc_fb_op_heightfield_t; /* 20 B */

#define COPROC_MB_FLAG_ARENA_SRC  (1u << 0) /* Read instances from inst_slot + inst_off */
#define COPROC_MB_FLAG_NO_SORT    (1u << 1) /* Draw in list order instead of far-to-near */
#define COPROC_MB_FLAG_ZBUFFER    (1u << 2) /* Pass per-face Z depth to fb_tri/mesh_quad */

typedef struct {           /* naturally aligned, no padding */
    uint8_t  op;           /* COPROC_FB_OP_MESH_BATCH (0x29) */
    uint8_t  count;        /* Number of instances (1..64) */
    uint8_t  flags;        /* COPROC_MB_FLAG_* */
    uint8_t  inst_slot;    /* Arena slot when ARENA_SRC set */
    uint16_t inst_off;     /* Byte offset in inst_slot when ARENA_SRC set */
    uint16_t reserved;
    /* Followed inline by coproc_mesh_inst_t[count] if !(flags & ARENA_SRC) */
} coproc_fb_op_mesh_batch_t; /* 8 B */

typedef struct {           /* naturally aligned, no padding */
    uint8_t  vert_slot;
    uint8_t  prim_slot;
    uint8_t  norm_slot;    /* 0xFF = unlit */
    uint8_t  flags;        /* COPROC_MESH_FLAG_* */
    int16_t  x, y, z;      /* World position */
    uint8_t  yaw, pitch, roll; /* 0..255 => angle << 8 */
    uint8_t  scale_q4;     /* 0 or 16 => 1.0x; scales model axes by scale_q4 / 16 */
    int8_t   color_shift;  /* Added to each face's base color */
    uint8_t  prim_first;
    uint8_t  prim_count;   /* 0 => all remaining primitives */
    uint8_t  reserved;
} coproc_mesh_inst_t;      /* 18 B */

#define COPROC_POLY_FLAG_OUTLINE  (1u << 0) /* Stroke closed polygon outline only */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_POLY_FLAT */
    uint8_t  color;
    uint8_t  flags;        /* COPROC_POLY_FLAG_* */
    uint8_t  vcount;       /* 3..64 vertices immediately following: { int16_t x, y; } */
} coproc_fb_op_poly_flat_t;

#define COPROC_STIC_FLAG_ENABLE      (1u << 0) /* Display active (write $0020 during VBlank) */
#define COPROC_STIC_FLAG_FGBG        (1u << 1) /* 0=Color Stack mode, 1=FG/BG mode */
#define COPROC_STIC_FLAG_FORCE_DIRTY (1u << 2) /* Force all rows marked dirty */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_STIC (0x1B) */
    uint8_t  sysram_slot;  /* slot containing BACKTAB (240 x u16 LE = 480 B) */
    uint16_t backtab_off;  /* byte offset of BACKTAB ($0200) inside sysram_slot */
    uint8_t  grom_slot;    /* slot containing 2048 B GROM ($3000-$37FF) */
    uint8_t  gram_slot;    /* slot containing 512 B GRAM ($3800-$39FF) */
    uint16_t grom_off;     /* byte offset of GROM inside grom_slot */
    uint16_t gram_off;     /* byte offset of GRAM inside gram_slot */
    uint8_t  stic_slot;    /* slot containing STIC register file (64 x u16 LE = 128 B) */
    uint8_t  flags;        /* COPROC_STIC_FLAG_* */
    uint16_t stic_off;     /* byte offset of STIC regs ($0000..$003F) inside stic_slot */
    uint16_t status_off;   /* optional offset in stic_slot for [dmin, dmax, dcnt, pad] (0xFFFF=none) */
} coproc_fb_op_stic_t;

/* Generic 1bpp scanline bit-layer compositor with 15-bit pairwise overlap mask */
#define COPROC_RL_OP_CLEAR_OVERLAP  (1u << 0) /* Zero uint16 overlap_mask before compositing */
#define COPROC_RL_OP_DIFF_DIRTY     (1u << 1) /* Only mark fb_dirty_rows when pixels change */
#define COPROC_RL_OP_COPPERLIST     (1u << 2) /* batch_slot holds stateful copperlist op stream; span_count=byte_len */
#define COPROC_RL_OP_RESET_STATE    (1u << 3) /* Copperlist: reset persistent 6-layer state before executing */

#define COPROC_RL_LAYER_REFLECT     (1u << 0) /* Bit 0 leftmost (LSB-first); else MSB-first */
#define COPROC_RL_LAYER_WRAP_X      (1u << 1) /* Wrap X modulo fb_w */
#define COPROC_RL_LAYER_COLLIDE     (1u << 2) /* Include in 15-bit pairwise overlap mask */

/* Generic Copperlist Opcodes for COPROC_RL_OP_COPPERLIST (4 B each except BITS40 = 8 B) */
enum {
    COPROC_RLC_SET_BG       = 0x01, /* [op, bg_color, split_x, split_col_l0] (split_x=0 disables L0 right tint) */
    COPROC_RLC_SET_LAYER    = 0x02, /* [op, id(0..5), color, prio_flags] (bits4..6=prio, bits0..2=RL_LAYER_*) */
    COPROC_RLC_SET_GEOM     = 0x03, /* [op, id, x, bit_len] */
    COPROC_RLC_SET_SCALE    = 0x04, /* [op, id, scale_copies, copy_stride] */
    COPROC_RLC_SET_BITS8    = 0x05, /* [op, id, bits8, 0] (sets bits_lo=bits8, bits_hi=0) */
    COPROC_RLC_SET_BITS40   = 0x06, /* [op, id, bits_hi, 0] + uint32_t bits_lo (8 B total) */
    COPROC_RLC_SET_COLOR    = 0x07, /* [op, id, color, 0] */
    COPROC_RLC_SET_X        = 0x08, /* [op, id, x, 0] */
    COPROC_RLC_SET_PRIO     = 0x09, /* [op, id, prio(0..7), flags(RL_LAYER_*)] */
    COPROC_RLC_DRAW_SPAN    = 0x0A, /* [op, y, x0, x1] (composites 1 scanline span [x0, x1) on row y) */
    COPROC_RLC_DRAW_ROWS    = 0x0B, /* [op, y0, count, flags] (flags bit0=blank_black; draws full rows) */
    COPROC_RLC_CLEAR_OV     = 0x0C  /* [op, 0, 0, 0] (zeros overlap accumulator mid-stream) */
};

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_RASTER_LAYERS (0x1C) */
    uint8_t  flags;        /* COPROC_RL_OP_* */
    uint8_t  batch_slot;   /* Arena slot holding span stream */
    uint8_t  overlap_slot; /* Arena slot for uint16_t overlap bitmask (0xFF = none) */
    uint16_t batch_off;    /* Byte offset of span stream in batch_slot */
    uint16_t span_count;   /* Number of spans in batch */
    uint16_t overlap_off;  /* Byte offset of uint16_t overlap mask in overlap_slot */
    uint16_t reserved;
} coproc_fb_op_raster_layers_t;

typedef struct COPROC_PACKED {
    uint16_t y;            /* Target scanline row */
    uint8_t  x0;           /* Span start X (inclusive) */
    uint8_t  x1;           /* Span end X (exclusive; clamped to fb_w) */
    uint8_t  bg_color;     /* Fill color where no layer bit is active */
    uint8_t  layer_count;  /* 0..6 trailing coproc_raster_layer_t entries */
    uint8_t  flags;        /* Reserved (0) */
    uint8_t  pad;
} coproc_raster_span_hdr_t;

typedef struct COPROC_PACKED {
    uint8_t  color;        /* Palette index (low nibble in 4bpp, full byte in 8bpp) */
    uint8_t  prio_id;      /* bits 0..2 = overlap channel (0..5), bits 4..6 = prio (0..7) */
    uint8_t  x;            /* Start X (0..255) */
    uint8_t  bit_len;      /* Pattern bit length (1..40) */
    uint8_t  scale_copies; /* bits 0..3 = px/bit (1..8), bits 4..5 = extra copies (0..3) */
    uint8_t  copy_stride;  /* Pixel spacing between copies */
    uint8_t  flags;        /* COPROC_RL_LAYER_* */
    uint8_t  bits_hi;      /* Pattern bits 32..39 */
    uint32_t bits_lo;      /* Pattern bits 0..31 */
} coproc_raster_layer_t;

#define COPROC_SPHERE_FLAG_STRIPE   (1u << 0) /* Equatorial colored band, alt_color poles */
#define COPROC_SPHERE_FLAG_SPOT     (1u << 1) /* Dual circular alt_color spot around +/-axis */
#define COPROC_SPHERE_FLAG_SPECULAR (1u << 2) /* Glossy white Blinn-Phong specular highlight */
#define COPROC_SPHERE_FLAG_DITHER   (1u << 3) /* 4x4 Bayer ordered dither on RGB332 shading */
#define COPROC_SPHERE_FLAG_ZTEST    (1u << 4) /* Depth-test against fb_zbuf */
#define COPROC_SPHERE_FLAG_ZWRITE   (1u << 5) /* Update fb_zbuf on pass (implies ZTEST) */
#define COPROC_SPHERE_FLAG_SHADOW   (1u << 6) /* Soft ALPHA50 contact shadow ellipse under ball */
#define COPROC_SPHERE_FLAG_CUE_DOTS (1u << 7) /* 6-axis pro-cup alt_color spin dots */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_SPHERE_Z (0x1D) */
    uint8_t  base_color;   /* RGB332 main sphere color */
    uint8_t  alt_color;    /* RGB332 pole/spot/cue-dot color */
    uint8_t  flags;        /* COPROC_SPHERE_FLAG_* */
    int16_t  cx;           /* Screen center X */
    int16_t  cy;           /* Screen center Y */
    uint8_t  radius;       /* Pixel radius 1..63 (0 = skip) */
    uint8_t  depth;        /* 0..255 Z value when ZTEST/ZWRITE set */
    int8_t   ax, ay, az;   /* Q0.7 (-127..127) orientation axis in screen space */
    int8_t   lx, ly, lz;   /* Q0.7 (-127..127) light dir (0,0,0 => default (-38,-56,108)) */
    int8_t   sh_dx, sh_dy; /* Shadow offset px (0,0 => auto (+r/3,+r/2) when SHADOW) */
} coproc_fb_op_sphere_z_t;

#define COPROC_LB_FLAG_U8_COORDS  (1u << 0) /* 6-byte {u8 x0,y0,x1,y1,color,flags} vs 10-byte i16 */
#define COPROC_LB_FLAG_MAX_BLEND  (1u << 1) /* dst = max(dst, color) for CRT phosphor intensity */
#define COPROC_LB_FLAG_ADD_CLAMP  (1u << 2) /* dst = min(max_c, dst + color) for additive glow */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_LINE_BATCH (0x1E) */
    uint8_t  slot_id;      /* Arena slot holding packed line records */
    uint16_t byte_offset;  /* Byte offset into slot */
    uint16_t count;        /* Number of line segments */
    uint8_t  flags;        /* COPROC_LB_FLAG_* */
    uint8_t  color_max;    /* Clamp max for ADD_CLAMP (0 => 15 in 4bpp, 255 in 8bpp) */
} coproc_fb_op_line_batch_t;

typedef struct COPROC_PACKED {
    uint8_t x0, y0, x1, y1;
    uint8_t color;
    uint8_t flags;         /* bit0=skip, bit1=endpoint glow dot */
} coproc_line_rec6_t;

typedef struct COPROC_PACKED {
    int16_t x0, y0, x1, y1;
    uint8_t color;
    uint8_t flags;         /* bit0=skip, bit1=endpoint glow dot */
} coproc_line_rec10_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_CLIP (w==0 or h==0 resets to full FB) */
    uint8_t  reserved;
    int16_t  x, y;
    uint16_t w, h;
} coproc_fb_op_clip_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_BLIT_COPY (overlap-safe rect move) */
    uint8_t  reserved;
    int16_t  sx, sy;
    int16_t  dx, dy;
    uint16_t w, h;
} coproc_fb_op_blit_copy_t;

#define COPROC_GLYPH_FLAG_OPAQUE  (1u << 0) /* Paint background pixels with bg_color */
#define COPROC_GLYPH_FLAG_COLMAJ  (1u << 1) /* Column-major 1bpp (e.g. UNOS 5x7 font) */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_GLYPH_RUN */
    uint8_t  font_slot;    /* Arena slot holding 1bpp glyphs */
    uint8_t  fg_color;
    uint8_t  bg_color;
    uint8_t  glyph_w;
    uint8_t  glyph_h;
    uint8_t  stride_x;     /* Horizontal advance per glyph */
    uint8_t  first_char;   /* First ASCII code stored at offset 0 (e.g. 32) */
    uint8_t  glyph_bytes;  /* Bytes per glyph in font_slot (e.g. 5 or 8) */
    uint8_t  flags;        /* COPROC_GLYPH_FLAG_* */
    int16_t  x, y;
    uint8_t  count;        /* Number of character bytes immediately following */
} coproc_fb_op_glyph_run_t;

enum {
    COPROC_BLEND_REPLACE     = 0u,
    COPROC_BLEND_ALPHA50     = 1u,
    COPROC_BLEND_ALPHA25     = 2u,
    COPROC_BLEND_ALPHA75     = 3u,
    COPROC_BLEND_ADD         = 4u,
    COPROC_BLEND_SUB         = 5u,
    COPROC_BLEND_MUL_TINT    = 6u,
    COPROC_BLEND_BAYER50     = 7u,
    COPROC_BLEND_SILHOUETTE  = 8u,
    COPROC_BLEND_XOR         = 9u
};

#define COPROC_BLEND_FLAG_USE_TINT (1u << 0) /* Override src color with tint_color */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_BLEND_STATE */
    uint8_t  mode;         /* COPROC_BLEND_* */
    uint8_t  flags;        /* COPROC_BLEND_FLAG_* */
    uint8_t  tint_color;   /* Used by MUL_TINT, SILHOUETTE, or USE_TINT */
} coproc_fb_op_blend_state_t;

#define COPROC_ROTO_FLAG_KEY_TRANS (1u << 0) /* Skip pixels equal to key_color */
#define COPROC_ROTO_FLAG_FLIP_X    (1u << 1)
#define COPROC_ROTO_FLAG_FLIP_Y    (1u << 2)
#define COPROC_ROTO_FLAG_WRAP      (1u << 3) /* Tile/wrap source UVs (rotozoom plane) */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_ROTOZOOM */
    uint8_t  sheet_slot;   /* Arena slot holding 8bpp source pixels */
    uint16_t src_offset;   /* Byte offset into sheet_slot */
    uint16_t src_w;        /* Source width in pixels */
    uint16_t src_h;        /* Source height in pixels */
    uint16_t sheet_stride; /* Bytes per source row */
    int16_t  dst_cx;       /* Destination center X */
    int16_t  dst_cy;       /* Destination center Y */
    uint16_t dst_w;        /* Output box width (0 = auto bounding box) */
    uint16_t dst_h;        /* Output box height (0 = auto bounding box) */
    uint16_t angle;        /* 0..65535 full rotation */
    uint16_t scale_x_q8;   /* Q8.8 scale X (256 = 1.0x) */
    uint16_t scale_y_q8;   /* Q8.8 scale Y (256 = 1.0x) */
    uint8_t  flags;        /* COPROC_ROTO_FLAG_* */
    uint8_t  key_color;    /* Transparent pixel when KEY_TRANS set */
} coproc_fb_op_rotozoom_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  color;
    uint8_t  flags;      /* bit 0: outline only (else filled disc / crater carve) */
    uint8_t  radius;
    int16_t  cx;
    int16_t  cy;
} coproc_fb_op_circle_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  color;
    uint8_t  depth;      /* 0..255 Z value when COPROC_FB_FLAG_ZBUFFER active */
    uint8_t  reserved;
    int16_t  x0, y0, x1, y1, x2, y2;
} coproc_fb_op_tri_z_t;

typedef struct COPROC_PACKED {
    int16_t  x;
    int16_t  y;
    uint8_t  mode;       /* 0=pixel read at (x,y), 1=first nonzero Y scanning down */
    uint8_t  reserved;
} coproc_fb_sample_q_t;

typedef struct COPROC_PACKED {
    uint16_t count;
    /* Followed by coproc_fb_sample_q_t queries[count] */
} coproc_cmd_fb_sample_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  color;
} coproc_fb_op_clear_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  color;
    int16_t  x, y;
    uint16_t w, h;
} coproc_fb_op_rect_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  color;
    int16_t  x0, y0, x1, y1;
} coproc_fb_op_line_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  color;
    int16_t  x0, y0, x1, y1, x2, y2;
} coproc_fb_op_tri_t;

#define COPROC_SPR_FLAG_TRANSPARENT (1u << 0) /* color-0 transparent */
#define COPROC_SPR_FLAG_FLIP_X      (1u << 1) /* mirror horizontally */
#define COPROC_SPR_FLAG_PACKED_4BPP (1u << 2) /* 4bpp packed sheet (2 px/B MSB-first; stride/offset in bytes) */
#define COPROC_SPR_FLAG_FLIP_Y      (1u << 3) /* mirror vertically */

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  sheet_slot;
    uint8_t  flags;      /* COPROC_SPR_FLAG_* */
    uint8_t  reserved;
    int16_t  dst_x, dst_y;
    uint16_t src_w, src_h;
    uint16_t src_offset;
    uint16_t sheet_stride;
} coproc_fb_op_sprite_t;

#define COPROC_TM4_TRANSPARENT (1u << 0) /* Skip color index 0 (for multi-layer parallax) */
#define COPROC_TM4_WRAP_X      (1u << 1) /* Seamless horizontal wrap across map_w */
#define COPROC_TM4_WRAP_Y      (1u << 2) /* Seamless vertical wrap across map_h */
#define COPROC_TM4_TILE0_SKIP  (1u << 3) /* Skip tile ID 0 immediately (fast empty cells) */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FB_OP_TILEMAP_4BPP (0x21) */
    uint8_t  map_slot;     /* Arena slot holding uint8_t tilemap [map_h][map_w] */
    uint8_t  sheet_slot;   /* Arena slot holding linear packed-4bpp 8x8 tiles (32 B/tile) */
    uint8_t  flags;        /* COPROC_TM4_* */
    uint16_t map_off;      /* Byte offset of tilemap inside map_slot */
    uint16_t sheet_off;    /* Byte offset of tile 0 inside sheet_slot */
    uint16_t map_w;        /* Tilemap width in 8x8 tiles */
    uint16_t map_h;        /* Tilemap height in 8x8 tiles */
    int16_t  scroll_x;     /* World pixel X at screen x=0 */
    int16_t  scroll_y;     /* World pixel Y at screen y=dst_y */
    uint8_t  dst_y;        /* First FB scanline to render */
    uint8_t  view_h;       /* Scanlines to render (0 => fb_h - dst_y) */
} coproc_fb_op_tilemap_4bpp_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  tile_slot;
    uint8_t  sheet_slot;
    uint8_t  tile_size;  /* e.g. 8 */
    uint16_t map_w, map_h;
    int16_t  scroll_x, scroll_y;
    uint16_t tiles_per_row;
} coproc_fb_op_tilemap_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  sheet_slot;
    uint8_t  tex_size;   /* power-of-2 side length, e.g. 64 */
    uint8_t  reserved;
    int16_t  start_y;
    int16_t  end_y;
    int16_t  cam_x, cam_y, cam_z; /* Q8.8 or world units */
    int16_t  yaw;        /* 0..65535 */
    int16_t  horizon_y;
} coproc_fb_op_mode7_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  fill_color;
    uint8_t  border_color;
    uint8_t  mode;
    int16_t  seed_x;
    int16_t  seed_y;
} coproc_fb_op_flood_fill_t;

typedef struct COPROC_PACKED {
    uint16_t start_line;
    uint16_t line_count;
    uint8_t  pack_mode;
    uint8_t  reserved;
} coproc_cmd_fb_read_lines_t;

typedef struct COPROC_PACKED {
    uint16_t start_line;
    uint16_t line_count;
    uint16_t raw_stride;
    uint8_t  out_fmt;
    uint8_t  pack_mode;
} coproc_rsp_fb_lines_t;

#define COPROC_FB_RRECT_KEEP_DIRTY (1u << 0) /* Do not clear fb_dirty_rows bit on partial read */

typedef struct COPROC_PACKED {
    uint16_t x_byte;       /* Starting packed byte offset within each scanline */
    uint16_t start_line;   /* First Y scanline */
    uint16_t w_bytes;      /* Packed bytes per row to read (0 => remainder of row) */
    uint16_t line_count;   /* Number of scanlines */
    uint8_t  pack_mode;    /* COPROC_FB_PACK_RAW / RLE / DIRTY_RLE / SPAN_RLE / DIRTY_XOR / RUN4 / DIRTY_RUN4 */
    uint8_t  flags;        /* COPROC_FB_RRECT_* | COPROC_FB_READ_CAP256(n) */
} coproc_cmd_fb_read_rect_t;

#define COPROC_FB_RSTREAM_SKIP_CLEAN (1u << 0) /* Omit chunks with 0 dirty rows (always emit final sentinel if all clean) */

typedef struct COPROC_PACKED {
    uint16_t start_line;   /* First Y scanline */
    uint16_t line_count;   /* Total scanlines to stream */
    uint8_t  chunk_rows;   /* Lines per emitted COPROC_RSP_FB_LINES packet (1..16, 0=>2) */
    uint8_t  pack_mode;    /* COPROC_FB_PACK_RAW / RLE / DIRTY_RLE / SPAN_RLE / DIRTY_XOR / RUN4 / DIRTY_RUN4 */
    uint16_t x_byte;       /* Optional sub-rect starting packed byte offset (0 => full row) */
    uint16_t w_bytes;      /* Optional sub-rect packed byte width (0 => full row) */
    uint8_t  flags;        /* COPROC_FB_RSTREAM_* | COPROC_FB_READ_CAP256(n) */
    uint8_t  reserved;
} coproc_cmd_fb_read_stream_t;

/* Multi-strip dirty batch read (COPROC_CMD_FB_READ_DIRTY_BATCH = 0x28).
 * Packs as many dirty strips as fit inside max_bytes into one COPROC_RSP_FB_BATCH
 * frame, returning sent_mask[8] so AVR clears only completely delivered strips. */
#define COPROC_FB_BATCH_AUTO_DIRTY (1u << 0) /* OR internal ctx->fb_dirty_rows into dirty_mask */

typedef struct COPROC_PACKED {
    uint8_t  strip_lines;   /* Lines per strip (1..16, 0 => 4) */
    uint8_t  pack_mode;     /* COPROC_FB_PACK_RAW / RLE / DIRTY_RLE / SPAN_RLE / RUN4 / DIRTY_RUN4 */
    uint16_t max_bytes;     /* Max total payload bytes (0 => COPROC_MAX_PAYLOAD) */
    uint8_t  start_strip;   /* First strip index to scan (0..63, round-robin) */
    uint8_t  flags;         /* COPROC_FB_BATCH_* */
    uint8_t  dirty_mask[8]; /* Up to 64 strips (256 lines at 4 lines/strip) */
} coproc_cmd_fb_read_dirty_batch_t; /* 14 B */

typedef struct COPROC_PACKED {
    uint8_t  strip_idx;     /* Strip index (y0 = strip_idx * strip_lines) */
    uint8_t  line_count;    /* Actual lines covered by this strip (<= strip_lines) */
    uint16_t data_len;      /* Byte length of encoded strip payload following header */
} coproc_fb_batch_strip_t;  /* 4 B */

typedef struct COPROC_PACKED {
    uint8_t  strip_lines;
    uint8_t  pack_mode;
    uint8_t  strips_sent;   /* Number of coproc_fb_batch_strip_t records following */
    uint8_t  next_strip;    /* Next round-robin strip index for subsequent call */
    uint8_t  sent_mask[8];  /* Bitmask of strips completely included in this batch */
} coproc_rsp_fb_batch_t;    /* 12 B + packed strip records */

/* =========================================================================
 * 6. 16-Bit Register Fixed-Point Bytecode VM & Fibers
 *
 * Instruction format: [op:4][rd:4][ra:4][rb:4] or [op:4][rd:4][imm8:8]
 *   r[0] is hardwired 0.
 *   r[13] is stack pointer (grows downward inside data slot).
 *   r[15] is program counter (word offset in code slot).
 *   SYS/ADDI (op=0x0): [0x0][rd:4][imm8:8]
 *        rd=0: SYS (0x00=HALT, 0x01=YIELD, 0x02=FB_DRAW(r1=data_off,r2=len)->r1=err;
 *              0x03..0xFF reserved no-op).
 *        rd=1..15: ADDI r[rd] += (int8_t)imm8, setting Z/N/V/C.
 *   BIT (op=0x7): [0x7][rd:4][ra:4][sub:4]
 *        0=AND r[rd]&r[ra], 1=OR, 2=XOR, 3=NOT(~r[ra]),
 *        4=SHL r[rd]<<r[ra], 5=SHR, 6=ASR, 7=MOV r[rd]=r[ra],
 *        8=CMP(r[rd]-r[ra]) updating Z/N/V/C,
 *        9=MUL (low 32), 10=SDIV, 11=UDIV, 12=SMOD, 13=UMOD,
 *        14=SXTB((int8_t)r[ra]), 15=ZXTH((uint16_t)r[ra]).
 *   BR (op=0xE): [0xE][cond:4][imm8:8] testing ALU flags Z/N/V/C:
 *        ADD/ADDI set Z/N/V/C; SUB/CMP set Z/N/V/C (C=1 on borrow, a<b unsigned);
 *        LDI/MULQ16/DIVQ16/BIT(except CMP) set Z/N and clear V=0, C=0.
 *        0=EQ(Z), 1=NE(!Z), 2=LT(N!=V), 3=GE(N==V), 4=GT(!Z&&N==V), 5=LE(Z||N!=V),
 *        6=ALWAYS, 7=LO(C), 8=HS(!C), 9=HI(!Z&&!C), 10=LS(Z||C),
 *        11=MI(N), 12=PL(!N), 13=VS(V), 14=VC(!V).
 *   CALL/EXT (op=0xF): [0xF][flags:4][imm8:8]
 *        flags=0: push return PC to data[sp-2] (sp-=2), pc += (int8_t)imm8.
 *        flags=1: RET (pop PC from data[sp], sp+=2).
 *        flags=2: push return PC, pc = r[imm8 & 0xF].
 *        flags=3..10: 2-word LD/ST [0xF][flag][dst:4][base:4], [int16_t off16]
 *          addr = (uint32_t)r[base] + (int16_t)off16:
 *          3=LD8(u), 4=LD16(s), 5=LD32, 6=ST8, 7=ST16, 8=ST32, 9=LD8S(s), 10=LD16U(u).
 *        flags=11: 3-word LDI32 [0xF][11][0:4][dst:4], [imm32_lo], [imm32_hi].
 *        flags=12: 2-word BR16  [0xF][12][0:4][cond:4], [int16_t rel16].
 *        flags=13: 2-word CALL16 [0xF][13][0:4][0:4], [int16_t rel16].
 *        (rel16 is relative to the word immediately following rel16.)
 * ========================================================================= */
enum {
    COPROC_VM_OP_SYS    = 0x0,
    COPROC_VM_OP_LDI8   = 0x1,
    COPROC_VM_OP_LDI16  = 0x2,
    COPROC_VM_OP_ADD    = 0x3,
    COPROC_VM_OP_SUB    = 0x4,
    COPROC_VM_OP_MULQ16 = 0x5,
    COPROC_VM_OP_DIVQ16 = 0x6,
    COPROC_VM_OP_BIT    = 0x7,
    COPROC_VM_OP_LD8    = 0x8,
    COPROC_VM_OP_LD16   = 0x9,
    COPROC_VM_OP_LD32   = 0xA,
    COPROC_VM_OP_ST8    = 0xB,
    COPROC_VM_OP_ST16   = 0xC,
    COPROC_VM_OP_ST32   = 0xD,
    COPROC_VM_OP_BR     = 0xE,
    COPROC_VM_OP_CALL   = 0xF
};

enum {
    COPROC_VM_BIT_AND  = 0,
    COPROC_VM_BIT_OR   = 1,
    COPROC_VM_BIT_XOR  = 2,
    COPROC_VM_BIT_NOT  = 3,
    COPROC_VM_BIT_SHL  = 4,
    COPROC_VM_BIT_SHR  = 5,
    COPROC_VM_BIT_ASR  = 6,
    COPROC_VM_BIT_MOV  = 7,
    COPROC_VM_BIT_CMP  = 8,
    COPROC_VM_BIT_MUL  = 9,
    COPROC_VM_BIT_SDIV = 10,
    COPROC_VM_BIT_UDIV = 11,
    COPROC_VM_BIT_SMOD = 12,
    COPROC_VM_BIT_UMOD = 13,
    COPROC_VM_BIT_SXTB = 14,
    COPROC_VM_BIT_ZXTH = 15
};

enum {
    COPROC_VM_BR_EQ     = 0,
    COPROC_VM_BR_NE     = 1,
    COPROC_VM_BR_LT     = 2,
    COPROC_VM_BR_GE     = 3,
    COPROC_VM_BR_GT     = 4,
    COPROC_VM_BR_LE     = 5,
    COPROC_VM_BR_ALWAYS = 6,
    COPROC_VM_BR_LO     = 7,
    COPROC_VM_BR_HS     = 8,
    COPROC_VM_BR_HI     = 9,
    COPROC_VM_BR_LS     = 10,
    COPROC_VM_BR_MI     = 11,
    COPROC_VM_BR_PL     = 12,
    COPROC_VM_BR_VS     = 13,
    COPROC_VM_BR_VC     = 14
};

enum {
    COPROC_VM_CALL_REL   = 0,
    COPROC_VM_CALL_RET   = 1,
    COPROC_VM_CALL_REG   = 2,
    COPROC_VM_EXT_LD8    = 3,
    COPROC_VM_EXT_LD16   = 4,
    COPROC_VM_EXT_LD32   = 5,
    COPROC_VM_EXT_ST8    = 6,
    COPROC_VM_EXT_ST16   = 7,
    COPROC_VM_EXT_ST32   = 8,
    COPROC_VM_EXT_LD8S   = 9,
    COPROC_VM_EXT_LD16U  = 10,
    COPROC_VM_EXT_LDI32  = 11,
    COPROC_VM_EXT_BR16   = 12,
    COPROC_VM_EXT_CALL16 = 13,
    COPROC_VM_EXT_JMP_REG   = 14, /* [0xF][14][0:4][rb:4]: pc = (uint16_t)r[rb] */
    COPROC_VM_EXT_LD_CODE16 = 15  /* [0xF][15][ra:4][rb:4]: r[ra] = code_word[r[rb]] (jump tables) */
};

enum {
    COPROC_VM_SYS_HALT        = 0x00,
    COPROC_VM_SYS_YIELD       = 0x01,
    COPROC_VM_SYS_FB_DRAW     = 0x02,
    COPROC_VM_SYS_APU_WRITE   = 0x03,
    COPROC_VM_SYS_RAND        = 0x04, /* r1 = hardware TRNG uint32 */
    COPROC_VM_SYS_MATH        = 0x05, /* r1=op(0=sin,1=cos,2=isqrt,3=hypot,4=atan2), r2/r3=args -> r1 */
    COPROC_VM_SYS_MEMOP       = 0x06, /* r1=COPROC_VM_MEMOP_*, r2..r4=args -> r1=res */
    COPROC_VM_SYS_CPU_STEP    = 0x07, /* r1=cycle_budget, r2=flags -> r1=cycles_run, r2=status|(fault_page<<16) */
    COPROC_VM_SYS_CPU_IRQ     = 0x08, /* r1=irq_type(COPROC_CPU_IRQ_*), r2=vector -> r1=0/err */
    COPROC_VM_SYS_FLASH_READ  = 0x09, /* r1=flash_off, r2=dst_off(data_slot), r3=len -> r1=err */
    COPROC_VM_SYS_NET         = 0x0A, /* r1=op(COPROC_VM_NET_*), r2..r4=args -> r1=res/err (-38=ENOSYS) */
    COPROC_VM_SYS_RO_BASE     = 0x0B, /* r1=flash_off, r2=byte_len -> r1=err (maps loads >=0x8000 to Flash) */
    COPROC_VM_SYS_DISPATCH    = 0x0C, /* r1=cmd_op, r2=in_off, r3=in_len, r4=out_off, r5=out_cap -> r1=len/-err, r2=rsp_op */
    COPROC_VM_SYS_FB_PRIM     = 0x0D, /* register-direct FB draw: r1=op|(color<<8)|(flags<<16), r2..r5=args -> r1=0/err */
    COPROC_VM_SYS_XFORM       = 0x0E  /* native 3D matrix/batch xform+proj/clipped tri3d: r1=subop|..., r2..r5=args */
};

enum {
    COPROC_VM_XFORM_MAT       = 0, /* r2=mat_off(48B), r3=cfg_off(coproc_vm_xform_mat_t 18B) -> r1=0/err */
    COPROC_VM_XFORM_BATCH     = 1, /* r1=1|(flags<<8), r2=cfg_off(coproc_vm_xform_batch_t 20B) -> r1=0/err, r2=zmin, r3=zmax */
    COPROC_VM_XFORM_TRI3D     = 2  /* r1=2|(col<<8)|(flags<<16), r2=cfg_off, r3=v0|(v1<<16), r4=v2|(v3<<16), r5=depth -> r1=tris/-err */
};

#define COPROC_VM_XF_STRIDE8     (1u << 0) /* BATCH: src stride=8B (coproc_vert3d_t) vs 6B (int16_t[3]) */
#define COPROC_VM_XF_TRI_CULL    (1u << 0) /* TRI3D: backface cull (mesh_area <= 0) */
#define COPROC_VM_XF_TRI_ZBUF    (1u << 1) /* TRI3D: pass r5 & 0xFF as Z depth to fb_tri */
#define COPROC_VM_XF_TRI_QUAD    (1u << 2) /* TRI3D: 4-corner quad (v0,v1,v2,v3) */
#define COPROC_VM_XF_TRI_STRIDE8 (1u << 3) /* TRI3D: src vertex stride is 8B (else 6B) */

typedef struct {           /* naturally aligned, no padding */
    int16_t  dx, dy, dz;         /* model_pos - cam_pos */
    uint16_t roll, pitch, yaw;   /* 0..65535 */
    uint16_t cam_yaw, cam_pitch; /* 0..65535 */
    uint16_t scale_q8;           /* 0 or 256 => 1.0x */
} coproc_vm_xform_mat_t;         /* 18 B */

typedef struct {           /* naturally aligned, no padding */
    uint16_t mat_off;   /* 48 B int32_t m[12] in VM data RAM */
    uint16_t src_off;   /* count * (6 or 8 B) int16_t[3] vertices */
    uint16_t dst_off;   /* count * 8 B { int16_t sx, sy; int32_t z; } */
    uint16_t count;     /* vertex count */
    int16_t  focal_x;
    int16_t  focal_y;
    int16_t  half_w;
    int16_t  half_h;
    int16_t  near_z;    /* < 1 => 1 */
    uint16_t reserved;
} coproc_vm_xform_batch_t; /* 20 B */

enum {
    COPROC_VM_PRIM_CLEAR      = 0, /* r1=0|(color<<8) */
    COPROC_VM_PRIM_PIXEL      = 1, /* r2=x, r3=y */
    COPROC_VM_PRIM_RECT       = 2, /* r2=x, r3=y, r4=w, r5=h */
    COPROC_VM_PRIM_LINE       = 3, /* r2=x0, r3=y0, r4=x1, r5=y1 */
    COPROC_VM_PRIM_CIRCLE     = 4, /* r2=cx, r3=cy, r4=radius; flags bit0=outline */
    COPROC_VM_PRIM_TRI        = 5, /* r2=x0|(y0<<16), r3=x1|(y1<<16), r4=x2|(y2<<16), r5=depth (if flags&1) */
    COPROC_VM_PRIM_CLIP       = 6, /* r2=x, r3=y, r4=w, r5=h */
    COPROC_VM_PRIM_BLEND      = 7  /* color=mode, flags=blend_flags, r2=tint */
};

enum {
    COPROC_VM_NET_OPEN_TCP    = 0, /* r2=ipv4_le (in_addr), r3=port, r4=tmo_ms -> 0 or -err */
    COPROC_VM_NET_SEND        = 1, /* r2=vm_data_off, r3=len, r4=flags -> bytes_sent or -err */
    COPROC_VM_NET_RECV        = 2, /* r2=vm_data_off, r3=cap, r4=flags (bit0=nonblock) -> bytes or -err */
    COPROC_VM_NET_CLOSE       = 3, /* close active VM socket -> 0 */
    COPROC_VM_NET_MY_IP       = 4, /* -> STA IPv4 in_addr (a0|a1<<8|a2<<16|a3<<24) or 0 */
    COPROC_VM_NET_OPEN_UDP    = 5  /* r2=ipv4_le (in_addr), r3=port, r4=tmo_ms -> 0 or -err */
};

enum {
    COPROC_VM_MEMOP_MEMCPY    = 0,    /* dst=r2, src=r3, len=r4 (overlap-safe) -> r1=0 */
    COPROC_VM_MEMOP_MEMSET    = 1,    /* dst=r2, val=r3, len=r4 -> r1=0 */
    COPROC_VM_MEMOP_MEMCMP    = 2,    /* a=r2, b=r3, len=r4 -> r1=<0/0/>0 */
    COPROC_VM_MEMOP_SLOT_COPY = 3,    /* r1=3|(src_slot<<8)|(dst_slot<<16); 0xFF=data_slot */
    COPROC_VM_MEMOP_CRC32     = 4,    /* src=r2, len=r3 -> r1=IEEE CRC32 */
    COPROC_VM_MEMOP_LUT_REMAP = 5,    /* dst=r2, lut256=r3, len=r4 -> dst[i]=lut[dst[i]] */
    COPROC_VM_MEMOP_FIND_BYTE = 6     /* src=r2, val=r3, len=r4 -> r1=index or -1 */
};

#define COPROC_VM_RO_WINDOW_ADDR  0x8000u

/* Generic sparse input patch modes for VM_STEP.reserved */
enum {
    COPROC_PATCH_RAW        = 0,      /* Plain raw memcpy (default) */
    COPROC_PATCH_SPARSE     = 1,      /* Repeated [u8 skip, u8 len, u8 data[len]] */
    COPROC_PATCH_XOR_SPARSE = 2       /* Repeated [u8 skip, u8 len, u8 xor_data[len]] */
};

/* Special FLASH_LOAD dst_slot / VM code_slot for Flash-resident XIP VM code (0 B arena) */
#define COPROC_SLOT_VM_XIP        0xFEu
#define COPROC_VM_XIP_SETS        4u
#define COPROC_VM_XIP_WAYS        2u
#define COPROC_VM_XIP_LINES       (COPROC_VM_XIP_SETS * COPROC_VM_XIP_WAYS) /* 8 lines */
#define COPROC_VM_XIP_LINE_SHIFT  7u   /* 128 B per cache line (1 KiB total, 2-way set-assoc) */
#define COPROC_VM_XIP_LINE_BYTES  (1u << COPROC_VM_XIP_LINE_SHIFT)

enum {
    COPROC_VM_STATUS_HALTED   = 0x00,
    COPROC_VM_STATUS_YIELDED  = 0x01,
    COPROC_VM_STATUS_NO_FUEL  = 0x02,
    COPROC_VM_STATUS_FAULT    = 0xFF
};

typedef struct COPROC_PACKED {
    uint8_t  code_slot;
    uint8_t  data_slot;
    uint16_t entry_pc;
    uint16_t stack_top;
    uint16_t tick_pc;   /* Optional entry PC auto-stepped on COPROC_APU_RENDER_VM_TICK (0 = off) */
} coproc_cmd_vm_config_t;

/* May follow coproc_cmd_vm_config_t. Older firmware ignores it. */
typedef struct COPROC_PACKED {
    uint16_t tick_fuel; /* most VM steps per tick (0 = COPROC_VM_TICK_FUEL) */
} coproc_vm_config_tail_t;
#define COPROC_VM_TICK_FUEL 8192u

typedef struct COPROC_PACKED {
    uint16_t fuel_limit;
    uint16_t in_offset;
    uint16_t in_bytes;
    uint16_t out_offset;
    uint16_t out_bytes;
    uint8_t  reset_pc;
    uint8_t  reserved;
} coproc_cmd_vm_step_t;

typedef struct COPROC_PACKED {
    uint8_t  status;
    uint8_t  fault_code;
    uint16_t steps_run;
    uint16_t pc;
    uint16_t out_bytes;
} coproc_rsp_vm_result_t;

enum {
    COPROC_FIBER_RESET_ALL = 0x00,
    COPROC_FIBER_SPAWN     = 0x01,
    COPROC_FIBER_KILL      = 0x02,
    COPROC_FIBER_QUERY     = 0x03
};

typedef struct COPROC_PACKED {
    uint8_t  ctl_op;
    uint8_t  fiber_id;
    uint8_t  code_slot;
    uint8_t  data_slot;
    uint16_t entry_pc;
    uint16_t stack_top;
} coproc_cmd_vm_fiber_ctl_t;

typedef struct COPROC_PACKED {
    uint16_t fuel_per_fiber;
    uint16_t max_fibers;
} coproc_cmd_vm_fiber_step_t;

/* =========================================================================
 * 7. Cycle-Budgeted MOS 6502, Zilog Z80 & Motorola 68000 Cores + 4KB Pager
 * ========================================================================= */
#define COPROC_PAGE_SIZE       4096u
#define COPROC_PAGE_SHIFT      12u
#define COPROC_MAX_PAGE_CACHE  16u
#define COPROC_MAX_BANK_RULES  4u
#define COPROC_MMIO_LOG_CAP    64u

#define COPROC_CPU_CFG_RESET   (1u << 0)
#define COPROC_CPU_CFG_SM83    (1u << 1) /* SM83 opcodes & flags on Z80 core */
#define COPROC_CPU_CFG_HUC6280 (1u << 2) /* HuC6280 on the 6502 core (feature level 1). Give init_pc; banks: IO_HOOK_VM ops 5, 6 */

#define COPROC_BANK_FLAG_ENABLE     (1u << 0)
#define COPROC_BANK_FLAG_ZERO_IS_1  (1u << 1) /* MBC1-style bank 0 -> 1 quirk */
#define COPROC_BANK_FLAG_SWALLOW_WR (1u << 2) /* Trap write without storing */
#define COPROC_BANK_FLAG_ON_READ    (1u << 3) /* Also trigger bank rule on mem_rd() */
#define COPROC_BANK_FLAG_ADDR_IDX   (1u << 4) /* Bank = ((addr - wr_lo) >> shift) & mask */

#define COPROC_MMIO_LOG_PASS_THROUGH (1u << 0) /* Mirror logged write to RAM */
#define COPROC_MMIO_LOG_DRAIN        (1u << 1) /* Return & clear ring buffer */
#define COPROC_MMIO_LOG_COMPACT      (1u << 2) /* Emit 2B {off, val} vs 4B {addr, val} */
#define COPROC_MMIO_LOG_TRAP_READS   (1u << 3) /* Also log guest reads in [lo, hi] */
#define COPROC_MMIO_LOG_Z80_IO       (1u << 4) /* Treat [lo, hi] as Z80 I/O ports */

#define COPROC_TILE_FMT_2BPP          0u
#define COPROC_TILE_FMT_4BPP_PLANAR   1u
#define COPROC_TILE_FMT_1BPP          2u
#define COPROC_TILE_FMT_2BPP_PACKED   3u /* Packed 2bpp (4 px/byte MSB-first) */
#define COPROC_TILE_FLAG_SIGNED_IDX   (1u << 0) /* Signed int8 tile index (+128 bias) */
#define COPROC_TILE_FLAG_SPRITE_8X16  (1u << 1) /* 8x16 sprites (tile & 0xFE) */
#define COPROC_TILE_FLAG_CLEAR_FIRST  (1u << 2) /* Clear target lines to bg_pal[0] */
#define COPROC_TILE_FLAG_GB_SPR_OFF   (1u << 3) /* Apply OAM offset (x-8, y-16) */
#define COPROC_TILE_FLAG_SPR_PAL_B4   (1u << 4) /* attr bit 4 selects upper sprite palette */
#define COPROC_TILE_FLAG_SPR_X2       (1u << 5) /* 2x horizontal sprite expansion */
#define COPROC_TILE_FLAG_SPR_Y2       (1u << 6) /* 2x vertical sprite expansion */
#define COPROC_TILE_ATTR_PAL_SEL      (1u << 4)
#define COPROC_TILE_ATTR_XFLIP        (1u << 5)
#define COPROC_TILE_ATTR_YFLIP        (1u << 6)
#define COPROC_TILE_ATTR_BG_PRI       (1u << 7) /* Behind non-zero BG pixel */

/* Generic raw bitmap blit formats/layouts (C64, BBC Micro, Apple II, ZX Spectrum, MSX) */
#define COPROC_BM_1BPP                0u
#define COPROC_BM_2BPP                1u
#define COPROC_BM_4BPP                2u

#define COPROC_BM_LAYOUT_LINEAR       0u /* Row-major packed scanlines */
#define COPROC_BM_LAYOUT_CELL8        1u /* 8-row character-cell order (C64 / BBC Micro) */
#define COPROC_BM_LAYOUT_APPLE_HGR    2u /* 192-line interleaved 7px/byte (Apple II HGR) */
#define COPROC_BM_LAYOUT_SPEC_192     3u /* 256x192 interleaved thirds (ZX Spectrum) */
#define COPROC_BM_LAYOUT_BITPLANE     4u /* Stacked 1bpp planes (Amiga/Atari ST/PCE; color_off=plane_stride) */

#define COPROC_BM_FLAG_LSB_FIRST      (1u << 0) /* Pixel 0 in LSB (default MSB-first) */
#define COPROC_BM_FLAG_HAS_ATTR       (1u << 1) /* 8x8 cell attr byte: lo=fg, hi=bg */
#define COPROC_BM_FLAG_7PX_BYTE       (1u << 2) /* Use bits 0..6 (7 px/byte) in any layout */
#define COPROC_BM_FLAG_ARTIFACT       (1u << 3) /* Apple II HGR 2-bit pair color via pal[] */
#define COPROC_BM_FLAG_SPEC_ATTR      (1u << 4) /* ZX Spectrum attr: B<<6|PAPER<<3|INK */
#define COPROC_BM_FLAG_CLEAR_FIRST    (1u << 5) /* Clear target rectangle to pal[0] */
#define COPROC_BM_FLAG_ATTR2          (1u << 6) /* 2bpp cell attr: 0=pal[0], 1=attr hi, 2=attr lo, 3=color lo */
#define COPROC_BM_FLAG_INTERLEAVE     (1u << 7) /* Bit-interleaved 2/4bpp (BBC Micro ULA Modes 1/2/5) */

typedef struct COPROC_PACKED {
    uint8_t  mem_slot;     /* arena slot holding raw guest VRAM */
    uint8_t  fmt;          /* COPROC_BM_* */
    uint8_t  layout;       /* COPROC_BM_LAYOUT_* */
    uint8_t  flags;        /* COPROC_BM_FLAG_* */
    uint16_t width;        /* source pixels (e.g. 280, 256, 320, 160) */
    uint16_t height;       /* source rows */
    int16_t  dst_x;        /* destination X in internal FB */
    int16_t  dst_y;        /* destination Y in internal FB */
    uint16_t src_off;      /* byte offset of bitmap in mem_slot */
    uint16_t attr_off;     /* byte offset of 8x8 attr grid (if HAS_ATTR/SPEC_ATTR) */
    uint16_t src_stride;   /* bytes/row or bytes/cell-row (0 = auto) */
    uint16_t color_off;    /* byte offset of 2nd cell color RAM (if ATTR2) */
    uint8_t  pal[16];      /* palette LUT (BBGGGRRR) */
} coproc_cmd_fb_blit_bitmap_t;

typedef struct COPROC_PACKED {
    uint16_t wr_lo;        /* guest write address range (inclusive) */
    uint16_t wr_hi;
    uint16_t win_lo;       /* guest mapped window base (4 KiB aligned) */
    uint16_t win_pages;    /* window size in 4 KiB pages */
    uint16_t bank_mask;    /* mask applied after val_shift */
    uint16_t bank_base;    /* physical 4 KiB page offset */
    uint8_t  val_shift;    /* right-shift written byte before masking */
    uint8_t  flags;        /* COPROC_BANK_FLAG_* */
    uint16_t cur_bank;     /* active bank index */
} coproc_bank_rule_t;

typedef struct COPROC_PACKED {
    uint8_t  rule_count;   /* 0..COPROC_MAX_BANK_RULES */
    uint8_t  reserved[3];
    /* Followed by rule_count * coproc_bank_rule_t */
} coproc_cmd_cpu_bank_map_t;

typedef struct COPROC_PACKED {
    uint16_t addr;
    uint8_t  val;
    uint8_t  reserved;
} coproc_mmio_log_entry_t;

typedef struct COPROC_PACKED {
    uint8_t  enabled;
    uint8_t  flags;        /* COPROC_MMIO_LOG_* */
    uint16_t lo;           /* inclusive guest addr low */
    uint16_t hi;           /* inclusive guest addr high */
    uint16_t reserved;
} coproc_cmd_cpu_mmio_log_t;

typedef struct COPROC_PACKED {
    uint16_t count;
    uint16_t dropped;
    /* Followed by count * coproc_mmio_log_entry_t */
} coproc_rsp_mmio_log_t;

typedef struct COPROC_PACKED {
    uint8_t  mem_slot;     /* arena slot holding tiles/map/OAM */
    uint8_t  fmt;          /* COPROC_TILE_FMT_* */
    uint8_t  flags;        /* COPROC_TILE_FLAG_* */
    uint8_t  map_w_tiles;  /* tilemap width in 8x8 tiles */
    uint8_t  map_h_tiles;  /* tilemap height in 8x8 tiles */
    uint8_t  spr_count;    /* 0..64 sprites (4B each: y, x, tile, attr) */
    uint16_t tile_off;     /* byte offset of tile 0 in mem_slot */
    uint16_t map_off;      /* byte offset of tilemap in mem_slot */
    uint16_t oam_off;      /* byte offset of OAM table in mem_slot */
    uint16_t y_start;      /* first FB scanline to render */
    uint16_t line_count;   /* scanlines to render (0 => to fb_h) */
    uint16_t scroll_x;     /* BG scroll X in pixels */
    uint16_t scroll_y;     /* BG scroll Y in pixels */
    uint16_t x_start;      /* X clip start (0 = full width) */
    uint16_t x_count;      /* X clip width (0 = to fb_w) */
    uint16_t attr_off;     /* 1bpp per-tile attr map offset (0xFFFF = none) */
    uint8_t  spr_w;        /* custom sprite width px (0 => 8; max 64) */
    uint8_t  spr_h;        /* custom sprite height px (0 => 8 or 16 if 8X16; max 64) */
    uint8_t  bg_pal[16];   /* 1/2/4bpp BG palette LUT */
    uint8_t  spr_pal[16];  /* index 0 is transparent */
} coproc_cmd_fb_tile_blit_t;

typedef struct COPROC_PACKED {
    uint8_t                   op;  /* COPROC_FB_OP_TILE_BLIT (0x24) */
    coproc_cmd_fb_tile_blit_t cfg; /* Identical payload to COPROC_CMD_FB_TILE_BLIT */
} coproc_fb_op_tile_blit_t;

/* Convenience alias: Sharp LR35902 / SM83 runs on the Z80 core via COPROC_CPU_CFG_SM83 */
#define COPROC_CPU_LR35902 COPROC_CPU_Z80

enum {
    COPROC_PAGER_OFF   = 0,
    COPROC_PAGER_FLASH = 1, /* auto-fault 4 KiB pages via flash_read_fn */
    COPROC_PAGER_HOST  = 2  /* return PAGE_MISS; host uploads via PAGE_LOAD */
};

enum {
    COPROC_CPU_NONE   = 0,
    COPROC_CPU_6502   = 1,
    COPROC_CPU_Z80    = 2,
    COPROC_CPU_68000  = 3,
    COPROC_CPU_CP1610 = 4, /* General Instrument CP1610 16-bit word-addressed core (Intellivision) */
    COPROC_CPU_6809   = 5  /* Motorola 6809 8/16-bit CPU core (Vectrex, CoCo, Dragon, arcade) */
};

enum {
    COPROC_CPU_STATUS_OK         = 0x00,
    COPROC_CPU_STATUS_HALTED     = 0x01,
    COPROC_CPU_STATUS_PAGE_MISS  = 0x02,
    COPROC_CPU_STATUS_BREAKPOINT = 0x03,
    COPROC_CPU_STATUS_IO_READ    = 0x04,
    COPROC_CPU_STATUS_IO_WRITE   = 0x05,
    COPROC_CPU_STATUS_IO_TRAP    = 0x06,
    COPROC_CPU_STATUS_SYNC_VIDEO = 0x07, /* Stopped on stop_at_line or barrier read */
    COPROC_CPU_STATUS_TAPE_FULL  = 0x08, /* Event tape full; flush & resume */
    COPROC_CPU_STATUS_FAULT      = 0xFF
};

enum {
    COPROC_CPU_IRQ_PULSE     = 0,
    COPROC_CPU_IRQ_NMI       = 1,
    COPROC_CPU_IRQ_LEVEL_ON  = 2,
    COPROC_CPU_IRQ_LEVEL_OFF = 3
};

#define COPROC_MEM_MAP_PAGES       16u
#define COPROC_MAX_CPU_BREAKPOINTS 4u
#define COPROC_MAX_ADDR_MAP_RULES  8u

typedef struct COPROC_PACKED {
    uint16_t mask;         /* bits tested against match */
    uint16_t match;        /* required value of (addr & mask) */
    uint16_t keep_mask;    /* bits preserved from addr */
    uint16_t base;         /* OR'd with (addr & keep_mask) */
} coproc_addr_map_rule_t;

enum {
    COPROC_MAP_UNMAPPED  = 0, /* reads return fill_byte; writes ignored */
    COPROC_MAP_ARENA_RW  = 1, /* arena slot[slot_id] + slot_off (clamped to limit_bytes) */
    COPROC_MAP_ARENA_RO  = 2, /* read-only arena region (ROM; writes ignored) */
    COPROC_MAP_FLASH_RO  = 3, /* read-only flash 4 KiB page at ((uint32_t)slot_off << 12) */
    COPROC_MAP_ARENA_RW8 = 4  /* CP1610: 8-bit byte-per-word region (reserved*256 low bytes RO) */
};

typedef struct COPROC_PACKED {
    uint8_t  kind;         /* COPROC_MAP_* */
    uint8_t  slot_id;      /* arena slot for ARENA_RW/RO */
    uint16_t slot_off;     /* byte offset in slot, or 4 KiB page index for FLASH_RO */
    uint16_t limit_bytes;  /* 0 => full 4096 B; else 1..4096 (beyond => fill_byte) */
    uint8_t  fill_byte;    /* open-bus read value for UNMAPPED / beyond limit_bytes */
    uint8_t  reserved;
} coproc_mem_region_t;

typedef struct COPROC_PACKED {
    uint8_t  enabled;      /* 0=disable sparse map, 1=enable */
    uint8_t  first_page;   /* 0..15 */
    uint8_t  page_count;   /* 0..16 coproc_mem_region_t entries following */
    uint8_t  reserved;
} coproc_cmd_cpu_mem_map_t;

enum {
    COPROC_MEM_OP_READ       = 0, /* raw virtual-bus read */
    COPROC_MEM_OP_READ_RLE   = 1, /* RLE-encoded virtual-bus read */
    COPROC_MEM_OP_WRITE      = 2, /* virtual-bus write */
    COPROC_MEM_OP_WATCH_CFG  = 3, /* configure dirty-chunk watch window (len <= 4096, 32 chunks) */
    COPROC_MEM_OP_READ_DIRTY = 4  /* emit dirty_mask + dirty chunks from watch window */
};

#define COPROC_MEM_FLAG_RLE       (1u << 0)
#define COPROC_MEM_FLAG_FORCE_ALL (1u << 1)
#define COPROC_MEM_FLAG_BYPASS_RO (1u << 2)
#define COPROC_MEM_FLAG_CLEAR     (1u << 3)

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_MEM_OP_* */
    uint8_t  flags;        /* COPROC_MEM_FLAG_* */
    uint16_t addr;         /* guest virtual address */
    uint16_t len;          /* byte count (or watch window size for WATCH_CFG) */
    uint16_t reserved;
} coproc_cmd_cpu_mem_io_t;

typedef struct COPROC_PACKED {
    uint8_t  op;
    uint8_t  flags;
    uint16_t addr;
    uint16_t raw_len;      /* uncompressed bytes (or chunk size for READ_DIRTY) */
    uint16_t data_len;     /* payload bytes following header */
    uint32_t dirty_mask;   /* chunk bitmask for READ_DIRTY */
} coproc_rsp_cpu_mem_t;

enum {
    COPROC_CPU_CTL_GET_REGS        = 0,
    COPROC_CPU_CTL_SET_REGS        = 1,
    COPROC_CPU_CTL_SET_BREAKPOINTS = 2,
    COPROC_CPU_CTL_IO_REPLY        = 3,
    COPROC_CPU_CTL_SET_ADDR_MAP    = 4 /* arg0 = rule_count (0..8), followed by coproc_addr_map_rule_t[] */
};

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_CPU_CTL_* */
    uint8_t  arg0;         /* bp count (SET_BREAKPOINTS) or reply byte (IO_REPLY) */
    uint16_t arg1;         /* trap addr (IO_REPLY) */
} coproc_cmd_cpu_ctl_t;

typedef struct COPROC_PACKED {
    uint8_t  cpu_kind;
    uint8_t  halted;
    uint8_t  a, x, y, sp, p;
    uint8_t  irq_level;    /* persistent level-triggered IRQ state (0/1) */
    uint16_t pc;
    uint16_t trap_addr;    /* last breakpoint / IO_READ / IO_WRITE / IO_TRAP addr */
    uint8_t  trap_val;     /* last IO_WRITE value or VM trap code */
    uint8_t  trap_kind;    /* COPROC_CPU_STATUS_* of last stop */
    uint16_t reserved;
    uint32_t total_cycles; /* monotonic guest cycle counter */
} coproc_cpu_regs_6502_t;

enum {
    COPROC_IO_HOOK_OFF  = 0,
    COPROC_IO_HOOK_TRAP = 1, /* synchronous host trap on [io_lo, io_hi] */
    COPROC_IO_HOOK_VM   = 2  /* invoke Bytecode VM on [io_lo, io_hi] & timer ticks */
};

#define COPROC_IO_HOOK_FLAG_VM_RESET   (1u << 0)
#define COPROC_IO_HOOK_FLAG_INIT_TICK  (1u << 1) /* invoke VM with op=3 (INIT) immediately */
#define COPROC_IO_HOOK_FLAG_Z80_IO     (1u << 2) /* hook Z80 IN/OUT ports (0x00..0xFF) instead of memory */
#define COPROC_IO_HOOK_FLAG_INTV_SPLIT (1u << 3) /* CP1610: hook $0000-$003F & $01F0-$01FF, skip $0100-$01EF RAM */

typedef struct COPROC_PACKED {
    uint8_t  mode;         /* COPROC_IO_HOOK_* */
    uint8_t  flags;        /* COPROC_IO_HOOK_FLAG_* */
    uint16_t io_lo;        /* inclusive guest I/O range low */
    uint16_t io_hi;        /* inclusive guest I/O range high */
    uint8_t  code_slot;    /* VM code slot (mode == VM) */
    uint8_t  data_slot;    /* VM data slot (mode == VM) */
    uint16_t entry_pc;     /* VM entry word PC */
    uint16_t stack_top;    /* VM stack top in data_slot */
    uint16_t mbox_off;     /* byte offset of coproc_io_vm_mbox_t in data_slot */
    uint16_t fuel_limit;   /* max VM steps per callback (0 => 512) */
} coproc_cmd_cpu_io_hook_t;

/* 24-byte mailbox in VM data_slot at mbox_off for COPROC_IO_HOOK_VM */
typedef struct COPROC_PACKED {
    uint32_t addr;           /* +0:  in: guest addr (0 on timer tick) */
    uint32_t val;            /* +4:  in: write byte; out: read byte */
    uint32_t op;             /* +8:  in: 0=READ, 1=WRITE, 2=TICK; HuC6280: 5=TAM (addr=mask), 6=TMA */
    uint32_t total_cycles;   /* +12: in: monotonic guest cycle counter */
    uint32_t ctl_flags;      /* +16: out: bit0=irq_level, bit1=nmi_edge, bit2=trap_host, bits8..15=trap_code */
    uint32_t next_event_cyc; /* +20: out: next guest cycle for op=2 TICK (0=none) */
} coproc_io_vm_mbox_t;

#define COPROC_BEAM_MAX_TIMERS        2u
#define COPROC_BEAM_FLAG_ENABLE       (1u << 0)
#define COPROC_BEAM_FLAG_HALT_EOL     (1u << 1) /* Write to halt_eol_addr snaps beam to next line */
#define COPROC_BEAM_FLAG_STOP_LINE    (1u << 2) /* Stop CPU_STEP when beam line >= stop_at_line */
#define COPROC_BEAM_FLAG_TAPE_ENABLE  (1u << 3) /* Log writes in [tape_lo, tape_hi] to tape_slot */
#define COPROC_BEAM_FLAG_BARRIER_EN   (1u << 4) /* SYNC_VIDEO on read in [barrier_lo, barrier_hi] */
#define COPROC_BEAM_FLAG_RESET_BEAM   (1u << 5) /* Reset beam_cyc and tape_count */
#define COPROC_BEAM_FLAG_TAPE_RESET   (1u << 6) /* Reset tape_count (keep beam_cyc) */
#define COPROC_BEAM_FLAG_BARRIER_VBL  (1u << 7) /* Barrier fires only when line < vblank_line */

#define COPROC_BEAM_EXT_TAPE_SWALLOW  (1u << 0) /* Swallow logged writes in [tape_lo, tape_hi] (preserve RAM) */
#define COPROC_BEAM_EXT_VM_FLUSH      (1u << 1) /* Auto-invoke IO_HOOK_VM (op=4) on barrier/tape_full/end */
#define COPROC_BEAM_EXT_TAPE_256      (1u << 2) /* Raise VM_FLUSH tape cap from 64 to 256 events (1024 B) */
#define COPROC_BEAM_EXT_SKIP_HALT     (1u << 3) /* Do not log halt_eol_addr writes into beam tape */

#define COPROC_BTMR_FLAG_ENABLE       (1u << 0)
#define COPROC_BTMR_FLAG_16BIT        (1u << 1) /* val_addr=lo, val_addr+1=hi */
#define COPROC_BTMR_FLAG_COUNT_UP     (1u << 2) /* Count up (GB TIMA) vs down (RIOT/CIA) */
#define COPROC_BTMR_FLAG_AUTO_RELOAD  (1u << 3) /* Reload on wrap */
#define COPROC_BTMR_FLAG_RIOT_UNDER   (1u << 4) /* After underflow to 0, drop prescale to 1 */
#define COPROC_BTMR_FLAG_CLR_ON_RD    (1u << 5) /* Reading stat_addr clears stat_mask */
#define COPROC_BTMR_FLAG_FIRE_IRQ     (1u << 6) /* Assert CPU IRQ on wrap */
#define COPROC_BTMR_FLAG_LOAD_RANGE   (1u << 7) /* Writes in [load_lo, load_hi] pick prescale_tab[addr-load_lo] */

typedef struct COPROC_PACKED {
    uint8_t  flags;           /* COPROC_BTMR_FLAG_* */
    uint8_t  stat_mask;       /* Bit OR'd into stat_addr on wrap (e.g. 0x80 for TIMINT) */
    uint16_t val_addr;        /* Counter read (lo if 16-bit) / load write */
    uint16_t stat_addr;       /* Sticky wrap status read */
    uint16_t ctrl_addr;       /* Prescaler index write (bits 0..1) */
    uint16_t load_lo;         /* Optional prescaler-select write range low */
    uint16_t load_hi;         /* Optional prescaler-select write range high */
    uint16_t prescale_tab[4]; /* e.g. 2600: {1,8,64,1024}; GB: {256,4,16,64} */
} coproc_beam_timer_cfg_t;

typedef struct COPROC_PACKED {
    uint16_t line_dot;        /* (line<<7)|(dot&0x7F) if cyc_per_line<=128 else (line<<8)|dot */
    uint8_t  reg;             /* (uint8_t)(addr - tape_lo) */
    uint8_t  val;             /* Written value */
} coproc_beam_event_t;

/* tape_slot layout: [0..1] uint16_t event_count, [2..3] uint16_t cur_line, [4..] events[] */
typedef struct COPROC_PACKED {
    uint8_t  flags;           /* COPROC_BEAM_FLAG_* */
    uint8_t  tape_slot;       /* Arena slot for stamped event tape */
    uint16_t cyc_per_line;    /* e.g. 76 (2600), 114 (NES/GB), 63 (C64 PAL) */
    uint16_t lines_per_frame; /* e.g. 262 (NTSC), 312 (PAL), 154 (GB) */
    uint16_t stop_at_line;    /* Stop when frame line >= stop_at_line */
    uint16_t vblank_line;     /* Active display ends here (for BARRIER_VBL) */
    uint16_t halt_eol_addr;   /* Write snaps beam to dot 0 of next line */
    uint16_t tape_lo;         /* Logged write addr low */
    uint16_t tape_hi;         /* Logged write addr high */
    uint16_t barrier_lo;      /* Read-barrier addr low */
    uint16_t barrier_hi;      /* Read-barrier addr high */
    uint8_t  timer_count;     /* 0..COPROC_BEAM_MAX_TIMERS trailing timer cfgs */
    uint8_t  ext_flags;       /* COPROC_BEAM_EXT_* */
} coproc_cmd_cpu_beam_t;

typedef struct {
    coproc_beam_timer_cfg_t cfg;
    uint32_t start_cyc;
    uint32_t next_irq_cyc;
    uint16_t load_val;
    uint16_t cur_prescale;
    uint8_t  stat;
    uint8_t  active;
    uint8_t  expired;
    uint8_t  pad;
} coproc_beam_timer_state_t;

typedef struct coproc_beam_state_s {
    uint8_t  enabled;
    uint8_t  flags;
    uint8_t  ext_flags;
    uint8_t  tape_slot;
    uint8_t  timer_count;
    uint8_t  sync_hit;
    uint8_t  tape_full;
    uint8_t  eol_snapped;
    uint8_t  barrier_skip_once;
    uint16_t cyc_per_line;
    uint16_t lines_per_frame;
    uint16_t stop_at_line;
    uint16_t vblank_line;
    uint16_t halt_eol_addr;
    uint16_t tape_lo;
    uint16_t tape_hi;
    uint16_t barrier_lo;
    uint16_t barrier_hi;
    uint32_t beam_cyc;
    uint8_t *tape_ptr;        /* Set per CPU_STEP from tape_slot + 4 */
    uint16_t tape_cap;        /* Max coproc_beam_event_t entries */
    uint16_t tape_count;
    coproc_beam_timer_state_t timers[COPROC_BEAM_MAX_TIMERS];
} coproc_beam_state_t;

typedef struct COPROC_PACKED {
    uint8_t  mode;         /* COPROC_PAGER_OFF / FLASH / HOST */
    uint8_t  num_frames;   /* 0 => fit as many 4 KiB frames as mem_slot holds */
    uint16_t page_count;   /* virtual address space size in 4 KiB pages */
    uint32_t flash_base;   /* byte offset in flash store (FLASH mode) */
    uint16_t ram_pages;    /* low pages kept writable/dirty (not evicted) */
    uint16_t reserved;
} coproc_cmd_cpu_pager_t;

typedef struct COPROC_PACKED {
    uint8_t  enabled;      /* 0=off, 1=on */
    uint8_t  clear_sfx;    /* 1=drain/return queued SFX IDs after update */
    uint16_t pad0;
    uint16_t pad1;
    uint32_t mmio_base;    /* guest base address (e.g. 0xF000 or 0xFF0000) */
    uint32_t frame_tick;
} coproc_cmd_cpu_mmio_t;

typedef struct COPROC_PACKED {
    uint16_t vpage;        /* virtual 4 KiB page index */
    uint16_t byte_offset;  /* offset within the 4 KiB page */
    /* Followed by payload bytes for that page */
} coproc_cmd_cpu_page_load_t;

typedef struct COPROC_PACKED {
    uint8_t  cpu_kind;     /* COPROC_CPU_6502, Z80 or 68000 */
    uint8_t  mem_slot;     /* COPROC_BUF_CPU_MEM slot */
    uint16_t init_pc;      /* 0xFFFF => use reset vector (6502/68000) */
    uint16_t init_sp;
    uint16_t flags;        /* bit 0: reset CPU state */
} coproc_cmd_cpu_config_t;

typedef struct COPROC_PACKED {
    uint32_t cycle_budget;
    uint16_t out_offset;
    uint16_t out_bytes;
} coproc_cmd_cpu_step_t;

typedef struct COPROC_PACKED {
    uint8_t  irq_type;     /* 0=IRQ, 1=NMI */
    uint8_t  vector;       /* RST/IM2 vector for Z80, IPL 1..7 for 68000 */
    uint16_t reserved;
} coproc_cmd_cpu_irq_t;

typedef struct COPROC_PACKED {
    uint8_t  status;
    uint8_t  cpu_kind;
    uint16_t pc;
    uint16_t sp;
    uint8_t  a;
    uint8_t  flags;
    uint32_t cycles_run;
    uint16_t out_bytes;
    uint16_t fault_page;   /* valid when status == COPROC_CPU_STATUS_PAGE_MISS */
} coproc_rsp_cpu_result_t;

/* =========================================================================
 * 8. Persistent Flash Asset Store
 * ========================================================================= */
typedef struct COPROC_PACKED {
    uint32_t total_bytes;
    uint32_t page_size;
    uint8_t  writable;
    uint8_t  reserved[3];
} coproc_rsp_flash_info_t;

typedef struct COPROC_PACKED {
    uint32_t flash_offset;
    uint16_t byte_len;
    uint16_t reserved;
    /* Followed by data bytes */
} coproc_cmd_flash_write_t;

#define COPROC_FLOAD_FLAG_LZ4     (1u << 7) /* High bit of buf_type: LZ4-decompress from Flash */
#define COPROC_FLOAD_TYPE_MASK    0x3Fu

typedef struct COPROC_PACKED {
    uint32_t flash_offset;
    uint16_t byte_len;     /* Raw bytes, or compressed byte count when COPROC_FLOAD_FLAG_LZ4 */
    uint8_t  dst_slot;     /* 0xFF=DATA_BLOB, 0xFE=VM_XIP, else arena slot */
    uint8_t  buf_type;     /* COPROC_BUF_* | optional COPROC_FLOAD_FLAG_LZ4 */
    /* Optional trailing uint16_t uncompressed_len when LZ4 (else 2B LE prefix at flash_offset) */
} coproc_cmd_flash_load_t;

/* Firmware-managed multi-game flash cache (COPROC_CMD_FLASH_SLOT = 0x53).
 * Top 2 sectors hold an alternating ping-pong directory ("UZFC" + gen + CRC32).
 * Data sectors below form a contiguous wear-leveled circular ring.
 * COPROC_CMD_FLASH_WRITE is guarded to the active OPEN allocation span. */
#define COPROC_FSLOT_MAX_ENTRIES 31u

enum {
    COPROC_FSLOT_OP_OPEN   = 0, /* tag[8], byte_len, crc32 -> HIT or MISS (+pending span) */
    COPROC_FSLOT_OP_COMMIT = 1, /* tag[8], crc32 -> verifies flash CRC32 & commits dir */
    COPROC_FSLOT_OP_ABORT  = 2, /* cancel pending OPEN reservation */
    COPROC_FSLOT_OP_LIST   = 3, /* return directory entries */
    COPROC_FSLOT_OP_WIPE   = 4  /* clear directory (writes empty ping-pong sector) */
};

enum {
    COPROC_FSLOT_ST_UNSUPPORTED = 0,
    COPROC_FSLOT_ST_HIT         = 1, /* exact tag+len+crc match; 0 flash writes */
    COPROC_FSLOT_ST_MISS        = 2, /* span reserved in RAM; stream via FLASH_WRITE */
    COPROC_FSLOT_ST_TOO_BIG     = 3, /* requested byte_len exceeds cache capacity or == 0 */
    COPROC_FSLOT_ST_BAD_CRC     = 4, /* COMMIT flash CRC32 mismatch; directory untouched */
    COPROC_FSLOT_ST_COMMITTED   = 5, /* CRC verified and directory atomically updated */
    COPROC_FSLOT_ST_OK          = 6, /* ABORT / LIST / WIPE succeeded */
    COPROC_FSLOT_ST_ERR         = 7  /* invalid op / no pending OPEN / I/O error */
};

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FSLOT_OP_* */
    uint8_t  flags;        /* reserved */
    uint16_t reserved;
    uint8_t  tag[8];       /* 8-byte game/asset ID (e.g. "JNBMOD01") */
    uint32_t byte_len;     /* OPEN: exact asset payload length in bytes */
    uint32_t crc32;        /* OPEN/COMMIT: expected IEEE CRC32 of payload */
} coproc_cmd_flash_slot_t; /* 20 B */

typedef struct COPROC_PACKED {
    uint8_t  status;       /* COPROC_FSLOT_ST_* */
    uint8_t  entry_count;  /* LIST: entries trailing; OPEN/COMMIT: total entries */
    uint16_t reserved;
    uint32_t flash_offset; /* HIT/MISS/COMMIT: byte offset in flash cache */
    uint32_t byte_len;     /* HIT/MISS/COMMIT: payload bytes; LIST: total data bytes */
    uint32_t alloc_bytes;  /* HIT/MISS/COMMIT: sector-rounded span; LIST: free/ring bytes */
} coproc_rsp_flash_slot_t; /* 16 B */

typedef struct COPROC_PACKED {
    uint8_t  tag[8];
    uint32_t flash_offset;
    uint32_t byte_len;
    uint32_t crc32;
} coproc_flash_slot_entry_t; /* 20 B */

/* =========================================================================
 * Portable Coprocessor Context, Framing & Platform Callbacks
 * ========================================================================= */
enum {
    COPROC_UMX_OP_POLL       = 0,
    COPROC_UMX_OP_OPEN       = 1,
    COPROC_UMX_OP_CLOSE      = 2,
    COPROC_UMX_OP_RESET      = 3,
    COPROC_UMX_OP_SEND       = 4,
    COPROC_UMX_OP_START      = 5, /* payload: coproc_umx_start_t (42 B) */
    COPROC_UMX_OP_STOP       = 6, /* close UDP socket & free umx_ctx */
    COPROC_UMX_OP_DRAIN      = 7, /* drain Stream-1 RX ring (arg0 = max_bytes/16, 0=512) */
    COPROC_UMX_OP_S1_CFG     = 8  /* configure Stream-1 RX ring (arg0 = COPROC_UMX_S1_*) */
};

#define COPROC_UMX_S1_RING       (1u << 0) /* Route Stream-1 DATA into dedicated RX byte ring */
#define COPROC_UMX_S1_LZ4        (1u << 1) /* Decompress [u16_le raw_len][lz4_block] into ring */
#define COPROC_UMX_DRAIN_MAX     768u      /* Max bytes per OP_DRAIN reply (fits 1 KiB arena) */

typedef struct COPROC_PACKED {
    uint32_t session_id; /* UMX1 session_id, little-endian (e.g. 0x555A5442) */
    uint16_t port;       /* UDP port, little-endian (e.g. 8444) */
    uint8_t  ip[4];      /* IPv4 octets in network order, e.g. {54,91,103,195} */
    uint8_t  key[32];    /* 32-byte HMAC-SHA256 shared key */
} coproc_umx_start_t;

#define COPROC_UMX_MAX_DATA  256u

typedef struct COPROC_PACKED {
    uint8_t  op;         /* COPROC_UMX_OP_* */
    uint8_t  stream_id;  /* Logical UMX1 stream ID (0..15) */
    uint8_t  arg0;       /* svc_type (OPEN), err_code (RESET), umx_flags (SEND) */
    uint8_t  reserved;
} coproc_cmd_umx_io_t;

typedef struct COPROC_PACKED {
    uint8_t  status;     /* 0 = OK, 0xFF = error / UMX inactive */
    uint8_t  ev_type;    /* 0 = none, else UMX_* packet type */
    uint8_t  stream_id;
    uint8_t  ext;        /* credit grant or error code */
    uint8_t  connected;  /* 1 when UMX1 session is connected */
    uint8_t  pending;    /* queued events remaining after this reply */
} coproc_rsp_umx_io_t;

/* Firmware identity & dual-slot 2/4 MiB OTA stream (0x56 / 0x57 -> 0xD6 / 0xD7) */
enum {
    COPROC_OTA_OP_BEGIN     = 0, /* arg0=expected_build, arg1=total_bytes */
    COPROC_OTA_OP_WRITE     = 1, /* arg0=byte_offset, followed by chunk bytes */
    COPROC_OTA_OP_FINISH    = 2, /* arg0=expected_crc32 (verifies, flips slot, reboots) */
    COPROC_OTA_OP_ABORT     = 3,
    COPROC_OTA_OP_FETCH_URL = 4  /* payload=HTTP/HTTPS URL (replaces text AT+USEROTA) */
};

#define COPROC_OTA_FLAG_NO_REBOOT (1u << 0) /* Skip automatic esp_restart() after FINISH/FETCH_URL */

enum {
    COPROC_OTA_ST_OK           = 0,
    COPROC_OTA_ST_UNSUPPORTED  = 1, /* 1 MiB single-slot chip: use UN_TOOL.UZE */
    COPROC_OTA_ST_BAD_STATE    = 2,
    COPROC_OTA_ST_BAD_SIZE     = 3,
    COPROC_OTA_ST_BAD_OFFSET   = 4,
    COPROC_OTA_ST_CRC_MISMATCH = 5,
    COPROC_OTA_ST_BAD_MAGIC    = 6,
    COPROC_OTA_ST_WRITE_ERR    = 7,
    COPROC_OTA_ST_NET_ERR      = 8  /* HTTP/HTTPS URL fetch failed */
};

typedef struct COPROC_PACKED {
    uint32_t build_id;    /* Running ESP8266 firmware build ID (same as AT+UNDIAG? page 0) */
    uint32_t flash_bytes; /* Detected SPI flash capacity in bytes (1/2/4 MiB) */
    uint8_t  ota_capable; /* 1 on 2/4 MiB dual-slot chips, 0 on 1 MiB */
    uint8_t  ota_active;  /* 1 while an OTA session is open */
    uint8_t  ota_slot;    /* Running OTA slot (0 or 1) */
    union {
        uint8_t feature_level; /* COPROC_FEATURE_LEVEL of the running firmware */
        uint8_t reserved;      /* its name when it was always 0 */
    };
} coproc_rsp_fw_info_t;

/* One number for everything the coprocessor can do, so that a program asks once
 * instead of trying commands out. Each level includes the ones before it.
 * 0: firmware from before this number, and the 1 MiB build.
 * 1: INFLATE_STREAM; APU: W_AT, W_SVF, 64 voices, ADPCM4_TAB, BLEP, MOD_AND, MOD_LATCH_XOR,
 *    sine shapes 4..7, LFSR steps, own LFO depths, LFO B, VM tick fuel. */
#ifdef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
#define COPROC_FEATURE_LEVEL 0u
#else
#define COPROC_FEATURE_LEVEL 1u
#endif

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_OTA_OP_* */
    uint8_t  flags;
    uint32_t arg0;        /* BEGIN: expected_build | WRITE: offset | FINISH: expected_crc32 */
    uint32_t arg1;        /* BEGIN: total_bytes    | WRITE/FINISH: 0 */
    /* Followed by chunk bytes when op == COPROC_OTA_OP_WRITE */
} coproc_cmd_fw_ota_t;

typedef struct COPROC_PACKED {
    uint8_t  status;      /* COPROC_OTA_ST_* */
    uint8_t  reserved[3];
    uint32_t written;     /* Cumulative bytes written in active OTA session */
    uint32_t crc32;       /* Running IEEE CRC32 (finalized: ~state) */
} coproc_rsp_fw_ota_t;

/* Firmware NTP/RTC wall-clock + timezone offset (0x58 -> 0xD8) */
#define COPROC_CLK_FLAG_SYNCED  (1u << 0) /* Response: NTP/RTC has valid UTC time */
#define COPROC_CLK_FLAG_SET_TZ  (1u << 1) /* Request: persist/apply tz_min (-720..+840) */
#define COPROC_CLK_FLAG_RESYNC  (1u << 2) /* Request: trigger non-blocking UDP NTP poll */

typedef struct COPROC_PACKED {
    uint8_t  flags;       /* COPROC_CLK_FLAG_SET_TZ / RESYNC (0 = pure query) */
    uint8_t  reserved;
    int16_t  tz_min;      /* Signed UTC offset in minutes when SET_TZ is set */
} coproc_cmd_clock_t;     /* 4 B (0-byte payload also valid as pure query) */

typedef struct COPROC_PACKED {
    uint32_t unix_utc;    /* Seconds since 1970-01-01 UTC (0 if unsynced) */
    int16_t  tz_min;      /* Active timezone offset in minutes (e.g. -360 = CST) */
    uint8_t  hour;        /* Local hour 0..23 (pre-computed on ESP/host) */
    uint8_t  minute;      /* Local minute 0..59 */
    uint8_t  second;      /* Local second 0..59 */
    uint8_t  flags;       /* COPROC_CLK_FLAG_SYNCED */
    uint16_t uptime_min;  /* ESP uptime in minutes */
} coproc_rsp_clock_t;     /* 12 B */

typedef struct COPROC_PACKED {
    uint8_t  page;        /* 0..10 (0-byte payload also valid -> page 0) */
} coproc_cmd_diag_t;

typedef struct COPROC_PACKED {
    uint8_t  page;
    uint8_t  total_pages;
    uint8_t  valid;       /* 1 if page was populated, 0 if unavailable */
    uint8_t  reserved;
    uint8_t  data[24];
} coproc_rsp_diag_t;      /* 28 B */

/* Binary System / Admin Control (0x5A -> 0xDA): replaces all AT+UN* commands */
enum {
    COPROC_SYS_LINK_STATUS      = 0,  /* Query saved UzeNet link state & host/port/kind/keepalive */
    COPROC_SYS_LINK_START       = 1,  /* Exit coproc & start held UzeNet link (-> "\r\n>" passthrough) */
    COPROC_SYS_LINK_SAVE        = 2,  /* Save UzeNet link to NVS */
    COPROC_SYS_LINK_DEL         = 3,  /* Delete saved UzeNet link from NVS */
    COPROC_SYS_CRASH_GET        = 4,  /* Read RTC crash record */
    COPROC_SYS_CRASH_CLEAR      = 5,  /* Clear RTC crash record */
    COPROC_SYS_SSL_INFO         = 6,  /* Read SSL startup timings + latest TLS failure detail */
    COPROC_SYS_BL6_GET          = 7,  /* Read BL6 prefs (presence, lan_push, theme, return, boot) */
    COPROC_SYS_BL6_SET_RETURN   = 8,  /* Set return_rom (flags=sticky 0|1, trailing ASCII name) */
    COPROC_SYS_BL6_SET_BOOT     = 9,  /* Set RAM-only one-shot boot_target (trailing ASCII) */
    COPROC_SYS_BL6_SET_PRESENCE = 10, /* Set presence visibility (flags=0 hide, 1 show) */
    COPROC_SYS_BL6_SET_THEME    = 11, /* Set custom BL6 theme (3 bytes: fg, bg, accent RGB332) */
    COPROC_SYS_BL6_SET_PUSH     = 12, /* Set LAN Dev Push :6060 enable (flags=0|1) */
    COPROC_SYS_LAN_START        = 13, /* Reserved (retired :8077 LAN UART terminal) */
    COPROC_SYS_ROOM_CTL         = 14, /* Query (flags=0xFF) or set SoftAP LAN room (flags=mode, data[0]=slot) */
    COPROC_SYS_FAULT_SET        = 15, /* Configure UDP fault injection when compiled in */
    COPROC_SYS_PKI_INFO         = 16, /* Validate PKI partition (flags=0:ca,1:cert,2:key): hdr+mbedTLS+CRC32 */
    COPROC_SYS_PKI_WRITE        = 17, /* Framed binary PKI write (flags=(slot&3)|(sub<<4): 0=BEGIN,1=CHUNK,2=COMMIT) */
    COPROC_SYS_LINK_TEST        = 18, /* Zero-reboot mutual-TLS + Room proof test (optional trailing host) */
    COPROC_SYS_ENROLL           = 19, /* Autonomous on-ESP TLS enrollment (:34568/:34569) -> direct PKI flash */
    COPROC_SYS_WIFI_INFO        = 20, /* Binary Wi-Fi STA status (connected, RSSI, ch, IPv4, GW, MAC, SSID, NTP) */
    COPROC_SYS_WIFI_JOIN        = 21, /* Binary Wi-Fi STA join (flags bit0=persist; payload: ssid_len,pass_len,ssid,pass) */
    COPROC_SYS_NET_BUF_CTL      = 22, /* Query (flags=0xFF) or tune runtime lwIP TCP_WND & OTA timeout (0=def,1=heap,2=fast,3=custom) */
    COPROC_SYS_APP_DBG          = 23  /* Opt-in :6060 App Debug bridge (flags=COPROC_APP_DBG_*) */
};

enum {
    COPROC_APP_DBG_ENABLE  = 0, /* Start/keep :6060 outside BL6; opt payload [cols, rows] */
    COPROC_APP_DBG_POLL    = 1, /* Poll state + pop queued button/key + check scr_req */
    COPROC_APP_DBG_DISABLE = 2, /* Disable :6060 App Debug, close socket & free scr buf */
    COPROC_APP_DBG_SCR     = 3, /* Upload screen chunk: [u16 offset_le, bytes...] */
    COPROC_APP_DBG_MSG     = 4  /* Set status message string (up to 47 ASCII bytes) */
};

typedef struct COPROC_PACKED {
    uint8_t  enabled;  /* 1 if :6060 App Debug is active */
    uint8_t  ip[4];    /* Local STA IPv4 (0.0.0.0 if disconnected) */
    uint8_t  scr_req;  /* 1 if a LAN client requested GET /scr */
    uint16_t btn;      /* Queued joypad bitmask (consumed on POLL) */
    uint8_t  key;      /* Queued ASCII key byte (consumed on POLL) */
} coproc_sys_app_dbg_t; /* 9 B */

enum {
    COPROC_NET_BUF_DEFAULT    = 0,    /* Compile-time baseline (4320 B = 3 MSS) + smart BL6 auto-tuning */
    COPROC_NET_BUF_HEAP_SAVER = 1,    /* 2880 B (2 MSS): max contiguous DRAM for TLS / heavy coproc */
    COPROC_NET_BUF_FAST_DL    = 2,    /* 7200 B (5 MSS): max bulk HTTP / LAN streaming throughput */
    COPROC_NET_BUF_CUSTOM     = 3     /* Explicit tcp_wnd (1440..8640 B) + optional ota_timeout_ms */
};

enum {
    COPROC_SYS_ST_OK          = 0,
    COPROC_SYS_ST_UNSUPPORTED = 1,
    COPROC_SYS_ST_BAD_ARG     = 2,
    COPROC_SYS_ST_BUSY        = 3,
    COPROC_SYS_ST_FAILED      = 4
};

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_SYS_* */
    uint8_t  flags;       /* Op-specific flag / mode byte */
    /* Followed by op-specific payload */
} coproc_cmd_sys_ctl_t;   /* 2 B header */

typedef struct COPROC_PACKED {
    uint8_t  op;          /* Echoes request op */
    uint8_t  status;      /* COPROC_SYS_ST_* */
    /* Followed by op-specific response when status == COPROC_SYS_ST_OK */
} coproc_rsp_sys_ctl_t;   /* 2 B header */

typedef struct COPROC_PACKED {
    uint8_t  saved;       /* 1 if saved UzeNet link exists */
    uint8_t  state;       /* un_saved_link.h state (0..5) */
    uint8_t  kind;        /* 0=none, 1=SSL, 2=SSLv6 */
    uint8_t  reserved;
    uint16_t port;
    uint16_t keepalive;
    char     host[64];
} coproc_sys_link_status_t; /* 72 B */

typedef struct COPROC_PACKED {
    uint8_t  kind;        /* 1=SSL, 2=SSLv6 */
    uint8_t  auth;        /* 0..3 (default 3) */
    uint8_t  pki;         /* 0..15 (default 0) */
    uint8_t  ca;          /* 0..15 (default 1) */
    uint16_t port;        /* 1..65535 */
    uint16_t keepalive;   /* 0..7200 */
    uint16_t reconnect;   /* 1..6000 (0 -> default 10) */
    /* Followed by ASCII host (1..63 bytes, optional NUL) */
} coproc_sys_link_save_t; /* 10 B + host */

typedef struct COPROC_PACKED {
    uint8_t  reset_reason;
    uint8_t  kind;        /* 0=none, 1=exception, 2=wdt, 3=esp_restart */
    uint8_t  exccause;
    uint8_t  valid;
    uint32_t pc;
    uint32_t excvaddr;
} coproc_sys_crash_t;     /* 12 B */

typedef struct COPROC_PACKED {
    uint32_t ip_ms;
    uint32_t start_ms;
    uint32_t dns_ms;
    uint32_t tcp_ms;
    uint32_t done_ms;
    uint16_t attempts;
    uint16_t failures;
    uint8_t  stage;
    int8_t   result;
    uint8_t  err_count;
    uint8_t  last_conn_state;
    uint8_t  last_hs_state;
    uint8_t  reserved;
    int16_t  last_esp_err;
    int16_t  last_tls_err;
    int16_t  last_cert_flags;
    int16_t  last_sys_err;
    uint32_t last_min_heap8;
} coproc_sys_ssl_info_t;  /* 42 B */

typedef struct COPROC_PACKED {
    uint8_t  presence;      /* 1=show, 0=hide */
    uint8_t  lan_push;      /* 1=enabled, 0=disabled */
    uint8_t  return_sticky; /* 1=sticky NVS, 0=1x/none */
    uint8_t  theme_preset;
    uint8_t  custom_fg;
    uint8_t  custom_bg;
    uint8_t  custom_accent;
    uint8_t  reserved;
    char     return_rom[24];
    char     boot_target[24];
} coproc_sys_bl6_info_t;  /* 56 B */

typedef struct COPROC_PACKED {
    uint8_t  mode;
    uint8_t  slot;
    uint8_t  seats;
    uint8_t  reserved;
    uint16_t port;
} coproc_sys_room_info_t; /* 6 B */

typedef struct COPROC_PACKED {
    uint32_t seed;
    uint16_t every;
    uint8_t  mask;
    uint8_t  reserved;
    uint16_t delay_ms;
} coproc_sys_fault_t;     /* 10 B */

typedef struct COPROC_PACKED {
    uint8_t  slot;        /* 0=client_ca, 1=client_cert, 2=client_key */
    uint8_t  present;     /* 1=partition found */
    uint8_t  valid_hdr;   /* 1=valid 0xF1F1 ESP-AT PKI header */
    uint8_t  valid_pem;   /* 1=mbedTLS parsed cert/key cleanly */
    uint16_t image_bytes; /* Total 0xF1F1 image length (0 if invalid) */
    uint16_t item_count;  /* Number of PKI items */
    uint32_t crc32;       /* IEEE CRC32 of image_bytes */
} coproc_sys_pki_info_t;  /* 12 B */

enum {
    COPROC_LINK_TEST_OK        = 0,
    COPROC_LINK_TEST_NO_WIFI   = 1,
    COPROC_LINK_TEST_BAD_PKI   = 2,
    COPROC_LINK_TEST_TLS_FAIL  = 3,
    COPROC_LINK_TEST_PING_FAIL = 4,
    COPROC_LINK_TEST_RSVP_FAIL = 5
};

typedef struct COPROC_PACKED {
    uint8_t  stage;       /* COPROC_LINK_TEST_* */
    uint8_t  reserved;
    int16_t  tls_err;     /* mbedTLS error if stage==TLS_FAIL */
    int16_t  cert_flags;  /* mbedTLS cert verify flags */
    uint16_t elapsed_ms;  /* Handshake + proof duration */
    uint32_t min_heap;    /* Free heap observed */
} coproc_sys_link_test_t; /* 12 B */

/* COPROC_SYS_ENROLL (op=19):
 * Request flags: bit0=rotation_port_first (0=:34568 then :34569 fallback, 1=:34569 only)
 * Request payload: { uint8_t host_len, uint8_t req_len, char host[host_len], char req_line[req_len] }
 * Response payload: coproc_sys_enroll_rsp_t followed by name[name_len] + recovery[recovery_len] */
typedef struct COPROC_PACKED {
    uint8_t  server_status; /* UZE2 server_status (0=OK, 1..6=server error, 0xFE=TLS fail, 0xFF=PKI flash fail) */
    uint8_t  pki_verified;  /* 1 if client_cert & client_key written, read back & mbedTLS-verified */
    uint8_t  name_len;      /* Account name (status=0) or server error text (status!=0) */
    uint8_t  recovery_len;  /* Recovery code length (status=0) */
} coproc_sys_enroll_rsp_t;  /* 4 B + trailing ASCII */

typedef struct COPROC_PACKED {
    uint8_t  connected;   /* 1=STA has IPv4 */
    int8_t   rssi;        /* dBm (0 if disconnected) */
    uint8_t  channel;     /* Wi-Fi channel 1..14 */
    uint8_t  ntp_synced;  /* 1=valid UTC clock */
    uint32_t ip4;         /* IPv4 address (network byte order) */
    uint32_t gw4;         /* Gateway IPv4 (network byte order) */
    uint8_t  mac[6];      /* STA MAC */
    uint8_t  ssid_len;
    uint8_t  reserved;
    char     ssid[32];    /* Connected or configured SSID */
} coproc_sys_wifi_info_t; /* 52 B */

typedef struct COPROC_PACKED {
    uint8_t  profile;            /* COPROC_NET_BUF_* */
    uint8_t  wifi_rx_pkt_cap;    /* Compiled CONFIG_ESP8266_WIFI_RX_PKT_NUM */
    uint16_t tcp_wnd;            /* Active runtime lwIP TCP_WND cap (bytes) */
    uint16_t ota_timeout_ms;     /* Active AT+USEROTA HTTP read timeout (ms) */
    uint16_t tcp_wnd_default;    /* Compile-time TCP_WND baseline (bytes) */
    uint32_t free_heap;          /* Current free DRAM (bytes) */
    uint32_t largest_free_block; /* Largest contiguous free block (bytes) */
} coproc_sys_net_buf_t;   /* 16 B */

/* =========================================================================
 * 9. Voice Chat / UzeNetPhone Coprocessor Service (COPROC_CMD_VOICE_*)
 * ========================================================================= */
#define COPROC_VOICE_MAX_DATA 144u

typedef struct COPROC_PACKED {
    uint8_t  mode;        /* 0=P2P_UDP, 1=ROOM_UDP, 2=SIP_GW, 3=LOOPBACK */
    uint8_t  uart_codec;  /* 1=ADPCM4, 2=PCM8, 3=ULAW8 */
    uint8_t  net_codec;   /* 0=match uart_codec, else 1..3 */
    uint8_t  sample_div;  /* 2=7867 Hz, 4=3933 Hz, 1=15734 Hz */
    uint8_t  cfg_flags;   /* UN_VOICE_CFG_* */
    uint8_t  peer_id;     /* Local slot 0..7 or 0xFF */
    uint16_t local_port;  /* UDP bind port (0 = ephemeral) */
    uint16_t remote_port; /* Remote UDP port (0 = listen-only) */
    uint32_t room_id;     /* Room/session token (0 = P2P) */
    uint8_t  host_len;    /* Length of trailing ASCII IPv4/hostname */
    uint8_t  reserved;
} coproc_cmd_voice_open_t;

typedef struct COPROC_PACKED {
    uint8_t  tx_gain;        /* 0..255 (128 = 1.0x unity) */
    uint8_t  rx_gain;        /* 0..255 (128 = 1.0x unity) */
    uint8_t  ctrl_flags;     /* UN_VOICE_CTRL_* */
    uint8_t  mute_peer_mask; /* Bitmask of muted peers 0..7 */
    /* Optional trailing fields (0 B AVR RAM when omitted):
     *   byte 4:     fx_mode (UN_VOICE_FX_*)
     *   bytes 5..8: peer_gain[4] (0=muted, 128=1.0x, 255=~2.0x) */
} coproc_cmd_voice_ctrl_t;

typedef struct COPROC_PACKED {
    uint8_t  tx_gain;
    uint8_t  rx_gain;
    uint8_t  ctrl_flags;
    uint8_t  mute_peer_mask;
    uint8_t  fx_mode;        /* UN_VOICE_FX_* */
    uint8_t  peer_gain[4];   /* Optional per-peer proximity gain */
} coproc_cmd_voice_ctrl_ext_t;

typedef struct COPROC_PACKED {
    uint32_t flash_off;      /* Offset in ESP 4 MiB flash */
    uint32_t byte_len;       /* Length in bytes (0 = stop clip) */
    uint8_t  codec;          /* UN_VOICE_CODEC_ADPCM4 / PCM8 / PCM8_U8 / ULAW8 */
    uint8_t  gain;           /* 0..255 (0 or 128 = 1.0x unity) */
    uint8_t  flags;          /* UN_VOICE_CLIP_* */
    uint8_t  reserved;
} coproc_cmd_voice_clip_t;

typedef struct COPROC_PACKED {
    uint8_t  tone_id;     /* '0'-'9','*','#','A'-'D' or UN_VOICE_TONE_* */
    uint8_t  flags;       /* UN_VOICE_DTMF_LOCAL / TX_NET */
    uint16_t duration_ms; /* Duration in ms (0 = stop) */
} coproc_cmd_voice_dtmf_t;

typedef struct COPROC_PACKED {
    uint8_t  flags;       /* UN_VOICE_TX_* (aligns with UZEMIC_FLAG_*) */
    uint8_t  rx_want;     /* Max downlink bytes Uzebox can accept (0..144, or 0xFF=auto 1 frame) */
    /* Followed by TX audio bytes (tx_len = hdr.length - 2) */
} coproc_cmd_voice_tick_t;

typedef struct COPROC_PACKED {
    uint8_t  err_code;    /* 0 = OK, else nonzero */
    uint8_t  call_state;  /* UN_VOICE_CALL_* */
    uint8_t  peer_count;  /* Active remote peers */
    uint8_t  uart_codec;  /* Active UART codec */
    uint16_t local_port;  /* Bound UDP port */
    uint8_t  sample_div;  /* Active HSYNC divider */
    uint8_t  reserved;
} coproc_rsp_voice_status_t;

typedef struct COPROC_PACKED {
    uint8_t  status;      /* UN_VOICE_ST_* (bits 5..7 = 3-bit VU meter) */
    uint8_t  talkers;     /* Active speaker bitmask (bits 0..7) */
    /* Followed by RX mixed audio bytes (rx_len = hdr.length - 2) */
} coproc_rsp_voice_tick_t;

enum {
    COPROC_VOICE_DIAL_INFO   = 0,  /* Query server PSTN trunk & daily quota */
    COPROC_VOICE_DIAL_CALL   = 1,  /* Dial ASCII digits via UzeNet Phone GW */
    COPROC_VOICE_DIAL_HANGUP = 2,  /* Hang up active PSTN call */
    COPROC_VOICE_DIAL_DTMF   = 3,  /* Send RFC 4733 DTMF digit */
    COPROC_VOICE_DIAL_POLL   = 4   /* Poll cached PSTN call/quota state */
};

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_VOICE_DIAL_* */
    uint8_t  flags;       /* Reserved (0) */
    uint8_t  digit_len;   /* Length of trailing ASCII digits/DTMF (0..20) */
    uint8_t  reserved;
} coproc_cmd_voice_dial_t;

typedef struct COPROC_PACKED {
    uint8_t  err_code;      /* 0=OK, 1=not connected to UzeNet Room, 2=bad arg */
    uint8_t  call_state;    /* 0=IDLE, 1=DIALING, 2=RINGING, 3=ACTIVE, 4=ENDED, 5=ERROR */
    uint8_t  trunk_kind;    /* 0=NONE, 1=SHARED, 2=PERSONAL */
    uint8_t  reason_code;   /* Server PHN_RSN_* reason code */
    uint16_t remaining_sec; /* Remaining seconds in call or today's shared quota */
    uint16_t daily_limit;   /* Daily shared trunk limit (0=unlimited/personal) */
} coproc_rsp_voice_dial_t;

typedef void (*coproc_send_fn_t)(void *user, uint8_t opcode, uint8_t seq,
                                 const void *data, uint16_t len);

typedef struct {
    void    *user;
    void    *(*alloc_fn)(void *user, size_t bytes);
    void    *(*alloc32_fn)(void *user, size_t bytes); /* optional: for what is mostly used 32 bits at a time */
    void     (*free_fn)(void *user, void *ptr);
    uint32_t (*trng_fn)(void *user);
    /* Optional flash store backend (return 0 on success). */
    int      (*flash_info_fn)(void *user, coproc_rsp_flash_info_t *out);
    int      (*flash_write_fn)(void *user, uint32_t offset,
                               const uint8_t *data, uint16_t len);
    int      (*flash_read_fn)(void *user, uint32_t offset,
                              uint8_t *data, uint16_t len);
    /* Optional fast UART baud switch (0 => restore saved baud). */
    int      (*set_baud_fn)(void *user, uint32_t baud);
    /* Optional framed UMX1 bridge while standalone AT+COPROC is active. */
    int      (*umx_io_fn)(void *user, const coproc_cmd_umx_io_t *cmd,
                          const uint8_t *data, uint16_t data_len,
                          coproc_rsp_umx_io_t *out, uint8_t *out_data,
                          uint16_t out_cap, uint16_t *out_len);
    /* Optional real-time voice chat / VoIP coprocessor service. */
    int      (*voice_io_fn)(void *user, uint8_t opcode,
                            const uint8_t *payload, uint16_t len,
                            uint8_t *out_opcode,
                            uint8_t *out_buf, uint16_t out_cap,
                            uint16_t *out_len);
    /* Optional ESP8266 firmware identity & dual-slot 2/4 MiB OTA backend. */
    int      (*fw_info_fn)(void *user, coproc_rsp_fw_info_t *out);
    int      (*fw_ota_fn)(void *user, const coproc_cmd_fw_ota_t *cmd,
                          const uint8_t *data, uint16_t data_len,
                          coproc_rsp_fw_ota_t *out);
    uint16_t cpu_mhz;      /* >=160 advertises COPROC_CAP_CPU_160MHZ */
    uint16_t plat_reserved;
    /* Optional firmware NTP/RTC wall-clock & timezone service. */
    int      (*clock_io_fn)(void *user, const coproc_cmd_clock_t *cmd,
                            coproc_rsp_clock_t *out);
    /* Optional binary diagnostics page reader (replaces AT+UNDIAG?). */
    int      (*diag_page_fn)(void *user, uint8_t page, uint8_t out[24],
                             uint8_t *total_pages);
    /* Optional binary system/admin control backend (replaces all AT+UN*). */
    int      (*sys_ctl_fn)(void *user, const coproc_cmd_sys_ctl_t *cmd,
                           const uint8_t *data, uint16_t data_len,
                           uint8_t *out_status, uint8_t *out_buf,
                           uint16_t out_cap, uint16_t *out_len);
    /* Optional monotonic microsecond clock & live HW telemetry (COPROC_CMD_PERF). */
    uint32_t (*us_fn)(void *user);
    void     (*perf_fn)(void *user, void *out_perf, uint8_t reset);
    /* Optional direct HTTP/HTTPS -> upper-flash streamer (COPROC_CMD_NET_FETCH_FLASH). */
    int      (*net_fetch_fn)(void *user, const void *cmd_fetch, const char *url,
                             uint32_t flash_off, uint32_t max_bytes,
                             void *out_fetch);
    /* Optional universal raw LAN TCP/UDP socket backend for VM apps (COPROC_VM_SYS_NET). */
    int32_t  (*vm_net_fn)(void *user, uint8_t op, uint32_t a, uint32_t b, uint32_t c,
                          uint8_t *buf, uint32_t buf_len);
} coproc_platform_t;

typedef struct {
    uint32_t offset;
    uint16_t size;
    uint8_t  buf_type;
    uint8_t  allocated;
} coproc_arena_slot_t;

typedef struct {
    uint8_t  code_slot;
    uint8_t  data_slot;
    uint16_t entry_pc;
    uint16_t stack_top;
    uint8_t  alu_flags; /* bit0=Z, bit1=N, bit2=V, bit3=C */
    uint8_t  alu_reserved;
    int32_t  r[16];
} coproc_vm_state_t;

typedef struct {
    coproc_vm_state_t vm;
    uint8_t           active;
    uint8_t           status;
    uint8_t           fault_code;
    uint8_t           reserved;
    uint16_t          steps_total;
    uint16_t          reserved2;
} coproc_vm_fiber_t;

/* Opaque-ish CPU state structs (defined cleanly in uzenet_coproc_cpu.c) */
typedef struct {
    uint8_t  a, x, y, sp, p;
    uint16_t pc;
    uint8_t  halted, irq_pending, nmi_pending, irq_level;
    uint16_t zb;     /* where the zero page and stack are: 0x2000 makes it a HuC6280 */
    uint8_t  t, t_a; /* HuC6280: instructions until SET is done, A meanwhile */
} coproc_6502_t;

typedef struct {
    uint8_t  a, f, b, c, d, e, h, l;
    uint8_t  a2, f2, b2, c2, d2, e2, h2, l2;
    uint16_t ix, iy, sp, pc;
    uint8_t  i, r, iff1, iff2, im;
    uint8_t  halted, irq_pending, irq_vec, nmi_pending;
    uint8_t  sm83_mode;    /* 1 => SM83 colliding opcodes & flags */
} coproc_z80_t;

typedef struct {
    uint32_t d[8];
    uint32_t a[8];
    uint32_t pc;
    uint32_t usp;
    uint32_t ssp;
    uint16_t sr;
    uint8_t  halted;
    uint8_t  irq_pending;
    uint8_t  irq_level;
    uint8_t  nmi_pending;
} coproc_68k_t;

typedef struct {
    uint16_t r[8];         /* R0..R5 general, R6=SP (grows up), R7=PC */
    uint8_t  flags;        /* S=0x80, Z=0x40, O=0x20, C=0x10 */
    uint8_t  ie;           /* Interrupt Enable (EIS/DIS) */
    uint8_t  sdbd;         /* Shift Double Byte Data prefix active */
    uint8_t  non_int;      /* Previous instruction was non-interruptible */
    uint8_t  int_pending;  /* Maskable INTRM pending -> vector $1004 */
    uint8_t  halted;
} coproc_cp1610_t;

typedef struct {
    uint8_t  a, b, dp, cc; /* CC: E=80 F=40 H=20 I=10 N=08 Z=04 V=02 C=01 */
    uint16_t x, y, u, s, pc;
    uint8_t  irq_line;
    uint8_t  firq_line;
    uint8_t  nmi_pending;
    uint8_t  nmi_armed;    /* Armed after first load/write to S */
    uint8_t  halted;       /* 1=CWAI, 2=SYNC */
    uint8_t  reserved;
} coproc_6809_t;

typedef struct {
    uint8_t   mode;         /* COPROC_PAGER_OFF / FLASH / HOST */
    uint8_t   num_frames;   /* 1..COPROC_MAX_PAGE_CACHE */
    uint16_t  page_count;   /* virtual page limit (0 => unwrapped within slot) */
    uint16_t  ram_pages;    /* low pinned writable pages (not evicted) */
    uint16_t  fault_page;   /* last missed vpage */
    uint32_t  flash_base;
    uint32_t  tick;
    uint8_t   page_miss;    /* set on miss in HOST mode or flash read failure */
    uint8_t   reserved[3];
    uint16_t  frame_vpage[COPROC_MAX_PAGE_CACHE]; /* 0xFFFF = empty */
    uint32_t  frame_age[COPROC_MAX_PAGE_CACHE];
    uint8_t   frame_valid[COPROC_MAX_PAGE_CACHE];
    uint8_t            frame_dirty[COPROC_MAX_PAGE_CACHE];
    uint8_t            bank_rule_count;
    uint8_t            bank_pad[3];
    coproc_bank_rule_t bank_rules[COPROC_MAX_BANK_RULES];
} coproc_pager_t;

/* Opt-in guest CPU <-> Uzebox MMIO mailbox (32 bytes at mmio_base):
 *   +0x00..0x03: pad0/pad1 (LE16, read-only)
 *   +0x04..0x07: frame_tick (LE32, read-only)
 *   +0x08:       sfx_push (write pushes byte into sfx_fifo[16])
 *   +0x0C:       fb_x, +0x0D: fb_y, +0x0E: fb_color, +0x0F: fb_radius
 *   +0x10:       fb_cmd (write 1=put_pixel, 2=circle_fill, 3=clear_fb) */
#define COPROC_MMIO_SIZE     32u
#define COPROC_MMIO_SFX_MAX  16u

typedef struct {
    uint8_t   enabled;
    uint8_t   sfx_count;
    uint8_t   sfx_fifo[COPROC_MMIO_SFX_MAX];
    uint16_t  pad0, pad1;
    uint32_t  base;
    uint32_t  frame_tick;
    uint8_t   fb_x, fb_y, fb_color, fb_radius;
    void    (*fb_action)(void *ctx, uint8_t cmd, uint8_t x, uint8_t y, uint8_t col, uint8_t rad);
    void     *fb_ctx;
    /* Optional MMIO write-trap ring log (lazily allocated buffer) */
    uint8_t                  log_enabled;
    uint8_t                  log_flags;
    uint16_t                 log_lo;
    uint16_t                 log_hi;
    uint16_t                 log_count;
    uint16_t                 log_dropped;
    coproc_mmio_log_entry_t *log_buf;
    /* Optional direct guest CPU -> APU register route (0 B when unbound) */
    uint8_t                  apu_mmio_flags;
    uint8_t                  apu_mmio_pad;
    uint16_t                 apu_mmio_lo;
    uint16_t                 apu_mmio_hi;
    void                   (*apu_write)(void *ctx, uint16_t addr, uint8_t val);
    void                    *apu_ctx;
} coproc_mmio_t;

/* 16-line x 256 B (4-way set-associative) CPU FLASH_RO cache in the same 4 KiB buffer */
#define COPROC_FCACHE_LINE_SHIFT 8u
#define COPROC_FCACHE_LINE_SIZE  (1u << COPROC_FCACHE_LINE_SHIFT)
#define COPROC_FCACHE_LINES      16u
#define COPROC_FCACHE_SETS       4u
#define COPROC_FCACHE_WAYS       4u

/* Lazily allocated CPU emulation-offload extensions (0 B when unused) */
typedef struct coproc_cpu_ext_s {
    uint8_t             mem_map_enabled;
    uint8_t             flash_cache_last_slot;
    uint16_t            flash_cache_valid_mask;
    uint8_t             flash_cache_rr[COPROC_FCACHE_SETS];
    uint32_t            flash_cache_tag[COPROC_FCACHE_LINES];
    uint8_t            *flash_cache;       /* lazily allocated 4 KiB (16x256B) for FLASH_RO */
    coproc_mem_region_t mem_map[COPROC_MEM_MAP_PAGES];

    uint8_t             watch_enabled;
    uint8_t             watch_shift;       /* chunk size = 1 << watch_shift (min 32 B) */
    uint16_t            watch_lo;
    uint16_t            watch_hi;
    uint16_t            watch_pad;
    uint32_t            watch_dirty_mask;

    uint8_t             bp_count;
    uint8_t             bp_skip_once;
    uint16_t            bp_pc[COPROC_MAX_CPU_BREAKPOINTS];

    uint8_t                addr_map_count;
    uint8_t                addr_map_pad;
    coproc_addr_map_rule_t addr_map[COPROC_MAX_ADDR_MAP_RULES];

    uint8_t             io_mode;           /* COPROC_IO_HOOK_* */
    uint8_t             io_flags;
    uint16_t            io_lo;
    uint16_t            io_hi;
    uint16_t            io_mbox_off;
    uint16_t            io_fuel;
    uint8_t             io_vm_started;
    uint8_t             io_irq_level;
    uint8_t             io_nmi_edge;
    uint8_t             stop_reason;       /* COPROC_CPU_STATUS_* (0 = none) */
    uint16_t            trap_addr;
    uint8_t             trap_val;
    uint8_t             trap_reply_ready;
    uint16_t            trap_reply_addr;
    uint8_t             trap_reply_val;
    uint8_t             io_firq_level;     /* 6809 FIRQ level from IO_HOOK_VM ctl_flags bit4 */
    uint32_t            total_cycles;
    uint32_t            io_next_event;
    uint32_t            io_fast_fwd_until;
    coproc_vm_state_t   io_vm;

    uint8_t           (*vm_step_cb)(void *ctx, coproc_vm_state_t *vm, uint16_t fuel,
                                    uint16_t *out_steps, uint8_t *out_fault);
    uint8_t          *(*slot_ptr_cb)(void *ctx, uint8_t slot_id, uint16_t *out_sz);
    void               *cb_ctx;
} coproc_cpu_ext_t;

/* Memory view handed to CPU cores (flat arena slot or 4 KiB paged cache). */
typedef struct {
    uint8_t             *mem;
    uint32_t             mem_sz;
    coproc_pager_t      *pager;
    coproc_mmio_t       *mmio;
    int                (*flash_read_fn)(void *user, uint32_t offset, uint8_t *data, uint16_t len);
    void                *plat_user;
    coproc_beam_state_t *beam;
    coproc_cpu_ext_t    *ext;
    uint32_t             fast_rd_lim; /* internal: flat direct-read bound computed on step */
    uint32_t             fast_wr_lim; /* internal: flat direct-write bound computed on step */
} coproc_cpu_bus_t;

enum {
    COPROC_ENGINE_NONE   = 0,
    COPROC_ENGINE_VM     = 1,
    COPROC_ENGINE_FIBERS = 2,
    COPROC_ENGINE_6502   = 3,
    COPROC_ENGINE_Z80    = 4,
    COPROC_ENGINE_68000  = 5,
    COPROC_ENGINE_CP1610 = 6,
    COPROC_ENGINE_6809   = 7
};

typedef struct {
    coproc_platform_t   plat;
    uint8_t             xport_mode;
    uint8_t             exit_requested;
    uint8_t             owns_arena;
    uint8_t             reserved;
    uint8_t            *arena;
    uint32_t            arena_cap;
    uint32_t            arena_used;
    coproc_arena_slot_t slots[COPROC_MAX_ARENA_SLOTS];

    /* Lazily allocated framebuffer buffers */
    uint8_t            *fb_pixels;
    uint8_t            *fb_prev;
    uint8_t            *fb_zbuf;    /* lazily allocated only with COPROC_FB_FLAG_ZBUFFER */
    uint32_t            fb_prev_cap;
    uint16_t            fb_w;
    uint16_t            fb_h;
    uint16_t            fb_row_stride; /* bytes/row: fb_w (8bpp) or (fb_w+3)/4 (PACKED_2BPP) */
    uint16_t            fb_bytes;      /* total allocated fb_pixels bytes */
    int16_t             clip_x0, clip_y0, clip_x1, clip_y1;
    uint8_t             fb_dirty_rows[32]; /* 256-row dirty bitmask (0 B shadow FB) */
    uint8_t             fb_prev_rows[8];   /* 64-block-row valid bitmask for CCC delta */
    uint8_t             fb_fmt;
    uint8_t             fb_clear;
    uint8_t             fb_flags;
    uint8_t             fb_dirty_x0;   /* min dirty byte offset since last clean frame */
    uint8_t             fb_dirty_x1;   /* max dirty byte offset since last clean frame */
    uint8_t             blend_mode;
    uint8_t             blend_flags;
    uint8_t             blend_tint;
    uint8_t             light_slot;    /* COPROC_FB_OP_LIGHT_TABLE (0xFF = off) */
    uint8_t             light_count;
    uint8_t             scanline_slot; /* COPROC_FB_OP_SCANLINE_CTL (0xFF = off) */
    uint8_t             scanline_flags;
    uint16_t            scanline_off;
    uint16_t            scanline_count;
    int16_t            *col_clip;      /* fb_w x {top, bottom}, lazily allocated */
    uint8_t             ham_base[4];
    uint8_t             ham_r[4];
    uint8_t             ham_g[4];
    coproc_fb_op_camera_3d_t cam3d; /* Shared 3D camera bound by COPROC_FB_OP_CAMERA_3D */

    /* Reusable scratch buffer (avoids multi-KB stack frames on ESP8266) */
    uint8_t            *tx_scratch;
    uint32_t            tx_scratch_cap;

    /* Programmable PA7/GPIO0 mux state (pa7_stage allocated lazily for TX_ARM) */
    uint8_t            *pa7_stage;
    uint16_t            pa7_stage_len;
    uint16_t            pa7_burst_len;
    uint8_t             pa7_mode;
    uint8_t             pa7_flags;
    uint8_t             pa7_armed;
    uint8_t             pa7_irq_low;
    uint32_t            pa7_ticks;

    /* Bytecode VM state (decoupled from CPU union so VM & native CPU cores can
     * coexist simultaneously for COPROC_VM_SYS_CPU_STEP / CPU_IRQ hybrid glue). */
    coproc_vm_state_t   vm;
    uint8_t             vm_configured;
    uint8_t             vm_pad[3];

    /* Deferred-response cache for COPROC_FLAG_DEFER_RSP / COPROC_CMD_ASYNC_POLL
     * (lazily allocated: 0 B heap when unused). */
    uint8_t            *async_buf;
    uint16_t            async_cap;
    uint16_t            async_len;
    uint8_t             async_op;
    uint8_t             async_seq;
    uint8_t             async_ready;
    uint8_t             async_pad;

    /* Mutually exclusive CPU / Fiber execution engine union */
    uint8_t             engine_kind;
    uint8_t             cpu_mem_slot;
    uint16_t            cpu_reserved;
    coproc_pager_t      pager;
    coproc_mmio_t       mmio;
    union {
        coproc_vm_fiber_t  *fibers; /* lazily allocated only in FIBERS mode */
        coproc_6502_t       cpu6502;
        coproc_z80_t        cpuz80;
        coproc_68k_t        cpu68k;
        coproc_cp1610_t     cp1610;
        coproc_6809_t       cpu6809;
    } exec;

    /* Lazily allocated generic APU / synth bank (0 B when inactive) */
    struct coproc_apu_state_s *apu;

    /* Lazily allocated virtual beam clock / stamped event tape / timers (0 B when inactive) */
    coproc_beam_state_t       *beam;

    /* Lazily allocated CPU emulation-offload extensions (0 B when inactive) */
    coproc_cpu_ext_t          *cpu_ext;

    /* Lazily allocated stateful raster-layer compositor scratch + copperlist state (0 B when inactive) */
    struct coproc_rl_state_s  *rl;

    /* Lazily allocated 8x128 B (4-set x 2-way) Flash XIP instruction cache (0 B arena) */
    uint32_t            vm_xip_base;
    uint32_t            vm_xip_bytes;
    uint8_t            *vm_xip_cache;
    uint32_t            vm_xip_tag[COPROC_VM_XIP_LINES];
    uint16_t            vm_tick_pc; /* Auto-tick entry PC for COPROC_APU_RENDER_VM_TICK (0 = off) */
    uint8_t             vm_xip_lru; /* 1-bit MRU way per set (4 sets) */
    uint8_t             vm_tick_pad;
    uint16_t            vm_tick_fuel; /* VM steps per tick (0 = COPROC_VM_TICK_FUEL) */
    uint16_t            vm_tick_pad2;
    struct coproc_infs_s *infs; /* open COPROC_CMD_INFLATE_STREAM decoder (0 B when closed) */
    uint32_t            vm_ro_flash_base;  /* Optional RO Flash window mapped at >= 0x8000 */
    uint32_t            vm_ro_flash_bytes;

    /* Lazily allocated generic lockstep/rollback input collector (0 B when inactive) */
    struct coproc_lockstep_s *lockstep;

    /* Pending managed flash-cache write reservation (0 B heap) */
    uint8_t             fslot_pending;
    uint8_t             fslot_pad[3];
    uint8_t             fslot_tag[8];
    uint16_t            fslot_start_sec;
    uint16_t            fslot_sec_cnt;
    uint32_t            fslot_byte_len;
    uint32_t            fslot_crc32;
    uint32_t            fslot_page_sz;

    /* Per-command timing telemetry (microseconds, 0 when plat.us_fn == NULL) */
    uint32_t            perf_last_cmd_us;
    uint32_t            perf_last_draw_us;
    uint32_t            perf_last_cpu_us;
    uint32_t            perf_last_apu_us;
    uint32_t            perf_max_cmd_us;
#ifdef COPROC_MODEL_CYCLES
    uint32_t            model_esp_cycles; /* accumulated 160 MHz ESP8266 cycles */
#endif
} coproc_ctx_t;

/* =========================================================================
 * Hardware Telemetry (COPROC_CMD_PERF = 0x1C -> COPROC_RSP_PERF = 0x91)
 * ========================================================================= */
#define COPROC_PERF_FLAG_RESET  (1u << 0) /* Reset max_cmd_us and HW counters after read */

typedef struct COPROC_PACKED {
    uint8_t  flags;        /* COPROC_PERF_FLAG_* (0-byte payload also valid) */
} coproc_cmd_perf_t;

typedef struct COPROC_PACKED {
    uint32_t last_cmd_us;      /* Elapsed us of previous dispatched command */
    uint32_t last_draw_us;     /* Elapsed us of last COPROC_CMD_FB_DRAW */
    uint32_t last_cpu_us;      /* Elapsed us of last COPROC_CMD_CPU_STEP */
    uint32_t last_apu_us;      /* Elapsed us of last COPROC_CMD_APU_RENDER */
    uint32_t max_cmd_us;       /* Peak single-command elapsed us since reset */
    uint32_t heap_free_8bit;   /* Free 8-bit DRAM bytes (0 on host if unset) */
    uint32_t heap_free_32bit;  /* Free 32-bit IRAM/DRAM bytes (0 on host if unset) */
    uint16_t cpu_mhz;          /* Live CPU frequency MHz (80 / 160 / host) */
    uint16_t uart_rx_hwm;      /* Peak hardware UART0 RX FIFO depth observed */
    uint16_t uart_rx_ovf;      /* Observed hardware UART0 RX FIFO overflow count */
    uint16_t flash_hits;       /* RAM flash block-cache hits */
    uint16_t flash_misses;     /* RAM flash block-cache misses */
    uint8_t  wifi_stopped;     /* 1 when Wi-Fi radio stopped for offline max-DRAM */
    uint8_t  turbo_160;        /* 1 when ESP8266 160 MHz turbo is active */
} coproc_rsp_perf_t;

/* =========================================================================
 * Persistent 16-Byte-Key KV Save Store (COPROC_CMD_FLASH_KV = 0x54 -> 0xD2)
 * Stored durably inside the upper-flash UZFC ping-pong directory (pinned
 * against normal FLASH_SLOT ring eviction until explicitly deleted).
 * ========================================================================= */
enum {
    COPROC_FKV_OP_GET  = 0,
    COPROC_FKV_OP_PUT  = 1,
    COPROC_FKV_OP_DEL  = 2,
    COPROC_FKV_OP_LIST = 3
};

enum {
    COPROC_FKV_ST_OK          = 0,
    COPROC_FKV_ST_NOT_FOUND   = 1,
    COPROC_FKV_ST_FULL        = 2,
    COPROC_FKV_ST_TOO_BIG     = 3,
    COPROC_FKV_ST_UNSUPPORTED = 4,
    COPROC_FKV_ST_ERR         = 5,
    COPROC_FKV_ST_UNCHANGED   = 6 /* PUT matched existing bytes+CRC32 (0 flash wear) */
};

#define COPROC_FKV_MAX_VALUE 1920u

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_FKV_OP_* */
    uint8_t  flags;        /* Reserved (0) */
    uint16_t value_len;    /* For PUT: byte count following header (0..1920) */
    uint8_t  key[16];      /* Exact 16-byte NUL-padded key (or prefix for LIST) */
    /* Followed by uint8_t value[value_len] for PUT */
} coproc_cmd_flash_kv_t;

typedef struct COPROC_PACKED {
    uint8_t  key[16];
    uint16_t value_len;
    uint16_t flags;
} coproc_fkv_list_ent_t; /* 20 B per entry in LIST response */

typedef struct COPROC_PACKED {
    uint8_t  status;       /* COPROC_FKV_ST_* */
    uint8_t  entry_count;  /* Total KV entries (or returned count for LIST) */
    uint16_t value_len;    /* Payload bytes immediately following this header */
    uint32_t crc32;        /* IEEE CRC32 of value (GET/PUT/UNCHANGED) */
} coproc_rsp_flash_kv_t;

/* =========================================================================
 * Direct HTTP/HTTPS -> Upper Flash Streamer (COPROC_CMD_NET_FETCH_FLASH = 0x55)
 * Streams ROMs / tilepacks / UZMOD banks directly from URL into a named
 * UZFC FLASH_SLOT without moving megabytes across the AVR UART.
 * ========================================================================= */
enum {
    COPROC_NFETCH_OP_START  = 0,
    COPROC_NFETCH_OP_STATUS = 1,
    COPROC_NFETCH_OP_ABORT  = 2
};

enum {
    COPROC_NFETCH_ST_IDLE        = 0,
    COPROC_NFETCH_ST_RUNNING     = 1,
    COPROC_NFETCH_ST_DONE        = 2,
    COPROC_NFETCH_ST_HIT         = 3, /* Already cached in flash with matching CRC32 */
    COPROC_NFETCH_ST_ERR         = 4,
    COPROC_NFETCH_ST_UNSUPPORTED = 5
};

#define COPROC_NFETCH_FLAG_SKIP_IF_HIT (1u << 0) /* Instant HIT if tag+len+crc already in UZFC */
#define COPROC_NFETCH_MAX_URL          255u

typedef struct COPROC_PACKED {
    uint8_t  op;             /* COPROC_NFETCH_OP_* */
    uint8_t  flags;          /* COPROC_NFETCH_FLAG_* */
    uint16_t url_len;        /* For START: byte length of URL string (1..255) */
    uint32_t expected_crc32; /* 0 = accept any CRC32; else verify & enable HIT */
    uint32_t expected_len;   /* 0 = Content-Length; else max/expected bytes */
    uint8_t  tag[8];         /* Target UZFC 8-byte FLASH_SLOT tag */
    /* Followed by char url[url_len] for START */
} coproc_cmd_net_fetch_t;

typedef struct COPROC_PACKED {
    uint8_t  state;          /* COPROC_NFETCH_ST_* */
    uint8_t  err_code;       /* 0=ok, 1=bad_url, 2=net, 3=http, 4=too_big, 5=crc, 6=flash */
    uint16_t http_status;    /* HTTP response code (e.g. 200) */
    uint32_t bytes_done;
    uint32_t bytes_total;
    uint32_t flash_offset;   /* Byte offset in upper flash region once DONE/HIT */
    uint32_t crc32;          /* Computed IEEE CRC32 once DONE/HIT */
    uint32_t alloc_bytes;    /* Sector-aligned bytes allocated in UZFC */
} coproc_rsp_net_fetch_t;

/* =========================================================================
 * Generic APU / Synth Engine (0x78..0x7D / 0xF0, VM SYS 0x03)
 * ========================================================================= */
#define COPROC_APU_MAX_VOICES     64u /* dynamically allocated 1..64 */
#define COPROC_APU_MAX_SAMPLES    64u
#define COPROC_APU_MAX_MMIO_RULES 16u
#define COPROC_APU_CACHE_BYTES    128u
#define COPROC_APU_DEFAULT_RATE   15734u /* Uzebox native NTSC HSYNC rate */

enum {
    COPROC_APU_SRC_OFF          = 0,
    COPROC_APU_SRC_PULSE        = 1, /* duty 0..255 (12.5/25/50/75% + PWM) */
    COPROC_APU_SRC_TRI_SAW      = 2, /* shape 0..255 (0x80=tri, 0xFF=saw) */
    COPROC_APU_SRC_LFSR         = 3, /* configurable width/tap_mask noise */
    COPROC_APU_SRC_WAVE         = 4, /* 4/8-bit wavetable from sample_id */
    COPROC_APU_SRC_PCM8         = 5, /* signed/unsigned 8-bit PCM */
    COPROC_APU_SRC_ADPCM1_PREC  = 6, /* dconvert transform 5 (1-bit prec.) */
    COPROC_APU_SRC_ADPCM2_PREC  = 7, /* dconvert transform 6 (2-bit prec.) */
    COPROC_APU_SRC_ADPCM4_PREC  = 8, /* dconvert transform 7 (4-bit prec.) */
    COPROC_APU_SRC_ADPCM4_FAST16 = 9, /* DoomNew/Amoebax 16-state 4-bit LUT */
    COPROC_APU_SRC_BRR4         = 10, /* SNES SPC700 9-byte 16-sample blocks */
    COPROC_APU_SRC_SINE         = 11, /* OPL2/OPL3 waveforms 0..7 via duty_shape&7 */
    COPROC_APU_SRC_ADPCM4_TAB   = 13, /* 4-bit ADPCM, rules and deltas in an arena slot */
    COPROC_APU_SRC_SID_COMBO    = 12  /* duty_shape: lo4=wave mask, hi4=PW */
};

enum {
    COPROC_APU_INTERP_NEAREST = 0,
    COPROC_APU_INTERP_LINEAR  = 1,
    COPROC_APU_INTERP_GAUSS4  = 2,
    COPROC_APU_INTERP_BLEP    = 3  /* PULSE, and TRI_SAW at shape 255: band-limited edges */
};

enum {
    COPROC_APU_ENV_CONST    = 0,
    COPROC_APU_ENV_LIN_DEC  = 1,
    COPROC_APU_ENV_LIN_INC  = 2,
    COPROC_APU_ENV_BENT_INC = 3, /* SPC700 bent-line increase */
    COPROC_APU_ENV_EXP_DEC  = 4, /* SPC700 exponential decay */
    COPROC_APU_ENV_ADSR     = 5,
    COPROC_APU_ENV_ADSR_EXP = 6  /* linear A, exponential D/R (SID/YM) */
};

enum {
    COPROC_APU_MOD_NONE       = 0,
    COPROC_APU_MOD_HARD_SYNC  = 1,
    COPROC_APU_MOD_RING_MOD   = 2,
    COPROC_APU_MOD_PHASE_MOD  = 3, /* 2-op FM / PCE LFO */
    COPROC_APU_MOD_PITCH_MOD  = 4, /* SPC700 PMON */
    COPROC_APU_MOD_CLK_GATE   = 5, /* advance phase only when mod_src > 0 (TIA POLY5->POLY4) */
    COPROC_APU_MOD_AND        = 6, /* low unless mod_src is high (AY tone & noise); depth bit 0: unless low */
    COPROC_APU_MOD_LATCH_XOR  = 7  /* 1-bit: XOR with own level latched when mod_src wraps (POKEY
                                    * high-pass); depth bit 0: also at mod_src's half turn */
};

/* LFSR mode flags in duty_shape when src_mode == COPROC_APU_SRC_LFSR (or shared LFSR voice=0xFF) */
#define COPROC_APU_LFSR_XNOR       (1u << 0) /* inverted feedback (Lynx/VB/WonderSwan/POKEY) */
#define COPROC_APU_LFSR_OUT_MASK   (3u << 1)
#define COPROC_APU_LFSR_OUT_1BIT   (0u << 1) /* 1-bit +/-24576 (NES/GB/SN/AY/PCE/TIA/OPL) */
#define COPROC_APU_LFSR_OUT_SIGNED (1u << 1) /* full width-bit signed PCM (SNES S-DSP) */
#define COPROC_APU_LFSR_OUT_SID8   (2u << 1) /* 8-bit spread-tap DAC (C64 SID 6581/8580) */
#define COPROC_APU_LFSR_OUT_LSB8   (3u << 1) /* raw 8-bit LSB ((st & 0xFF) - 128) << 8 */
#define COPROC_APU_LFSR_RST_SEED   (1u << 3) /* reload seed on COPROC_APU_GATE_RST_PHASE */

enum {
    COPROC_APU_OUT_MONO_U8            = 0, /* (L+R)>>1 + 128 */
    COPROC_APU_OUT_MONO_S8            = 1,
    COPROC_APU_OUT_MONO_ADPCM4_FAST16 = 2, /* 2:1 UART savings */
    COPROC_APU_OUT_STEREO_U8          = 3, /* interleaved L,R */
    COPROC_APU_OUT_STEREO_S8          = 4,
    COPROC_APU_OUT_NONE               = 5, /* internal render only */
    COPROC_APU_OUT_MONO_ADPCM2_FAST16 = 6, /* 4:1 UART savings (66B/frame @ 15.7kHz) */
    COPROC_APU_OUT_MONO_BRR4_8        = 7, /* 9B/16-sample 8-bit Q6 SPC700 BRR4 stream (4.5 bits/sample) */
    COPROC_APU_OUT_MONO_BRR4          = 8  /* Zero-LUT overflow-free 8-bit BRR4-f01 (9B/16 samples) */
};

/* coproc_cmd_apu_render_t.flags bits */
#define COPROC_APU_RENDER_DECIM2   0x01u /* step stream 2x per output sample (exact pitch, half UART) */
#define COPROC_APU_RENDER_VM_TICK  0x02u /* run VM tick_pc (fuel: coproc_vm_config_tail_t) before synthesizing audio */

/* Combined VOICE_TICK + APU_RENDER request/response (0x7E -> 0xF1) */
#define COPROC_VA_FLAG_PREMIX_IMA4 (1u << 4) /* PREMIX: voice_rx is 4-bit IMA-ADPCM (else signed PCM8) */
#define COPROC_VA_FLAG_PREMIX_DUCK (1u << 5) /* PREMIX: duck APU -6 dB when UN_VOICE_ST_DUCK_GAME set */
#define COPROC_VA_FLAG_PREMIX      (1u << 6) /* mix voice_rx into APU before encode; voice_rx_len=0 */
#define COPROC_VA_FLAG_SKIP_VOICE  (1u << 7) /* skip voice_io_fn, render APU only */

typedef struct COPROC_PACKED {
    uint8_t  voice_flags;   /* UN_VOICE_TX_* (bit 7 = COPROC_VA_FLAG_SKIP_VOICE) */
    uint8_t  voice_rx_want; /* Max voice downlink bytes (0..144, or 0xFF = auto) */
    uint16_t sample_count;  /* APU sample frames (0 => out_rate / 60) */
    uint8_t  out_fmt;       /* APU out_fmt (0xFF => configured out_fmt) */
    uint8_t  apu_flags;     /* COPROC_APU_RENDER_* (bit 1 = VM_TICK) */
    uint16_t reserved;
    /* Followed by voice TX audio bytes (tx_len = hdr.length - 8) */
} coproc_cmd_voice_apu_tick_t;

typedef struct COPROC_PACKED {
    uint8_t  voice_status;  /* UN_VOICE_ST_* (bits 5..7 = 3-bit VU meter) */
    uint8_t  voice_talkers; /* Active speaker bitmask (bits 0..7) */
    uint8_t  voice_rx_len;  /* Voice downlink bytes immediately following header */
    uint8_t  apu_active;    /* Bit per active APU voice (0..7) */
    uint16_t sample_count;  /* APU sample frames rendered */
    uint8_t  out_fmt;       /* COPROC_APU_OUT_* */
    uint8_t  reserved;
    /* Followed by uint8_t voice_rx[voice_rx_len], then encoded APU sample bytes */
} coproc_rsp_voice_apu_t;

enum {
    COPROC_APU_FILT_OFF     = 0,
    COPROC_APU_FILT_LP1     = 1,
    COPROC_APU_FILT_HP1     = 2,
    COPROC_APU_FILT_LP1_HP1 = 3,
    COPROC_APU_FILT_SVF_LP  = 4,
    COPROC_APU_FILT_SVF_BP  = 5,
    COPROC_APU_FILT_SVF_HP  = 6,
    COPROC_APU_FILT_SVF2    = 7  /* set by W_SVF */
};

#define COPROC_APU_FLAG_STEREO     (1u << 0)
#define COPROC_APU_FLAG_SOFT_CLIP  (1u << 1)
#define COPROC_APU_FLAG_USE_LUT    (1u << 2) /* 256 B curve LUT in lut_slot */
#define COPROC_APU_FLAG_FREE       (1u << 3) /* free all APU DRAM */

#define COPROC_APU_SAMP_LOOP       (1u << 0)
#define COPROC_APU_SAMP_UNSIGNED   (1u << 1)
#define COPROC_APU_SAMP_FLASH      (1u << 2) /* offset is in 4 MiB flash */
#define COPROC_APU_SAMP_WAVE_4BIT  (1u << 3) /* nibble-packed WAVE table */

#define COPROC_APU_GATE_ON         (1u << 0)
#define COPROC_APU_GATE_OFF        (1u << 1)
#define COPROC_APU_GATE_RST_PHASE  (1u << 2)
#define COPROC_APU_GATE_RST_ENV    (1u << 3)

#define COPROC_APU_SWEEP_ENABLE    (1u << 0)
#define COPROC_APU_SWEEP_NEGATE    (1u << 1)

#define COPROC_APU_MMIO_Z80_IO     (1u << 0)
#define COPROC_APU_MMIO_SWALLOW    (1u << 1)
#define COPROC_APU_MMIO_RULE_TRIG  (1u << 0) /* trigger key-on/reset */
#define COPROC_APU_MMIO_RULE_OFF_V (1u << 1) /* voice += (addr - lo) */
/* Stateful sound-chip decoder modes in coproc_apu_mmio_rule_t.flags bits 2..4 */
#define COPROC_APU_MMIO_MODE_SHIFT   2u
#define COPROC_APU_MMIO_MODE_MASK    (0x07u << 2)
#define COPROC_APU_MMIO_MODE_DIRECT  (0u << 2) /* Direct linear param write (legacy) */
#define COPROC_APU_MMIO_MODE_SN76489 (1u << 2) /* Latch-nibble 3-tone+noise PSG (SMS/Coleco/BBC) */
#define COPROC_APU_MMIO_MODE_AY8910  (2u << 2) /* Index(lo)/Data(hi) 3-tone+noise PSG (AY/YM) */
#define COPROC_APU_MMIO_MODE_LO_HI   (3u << 2) /* 2-byte period lo(lo)/hi(hi) -> voice pitch */
/* Clock presets in coproc_apu_mmio_rule_t.reg for stateful decoder modes */
#define COPROC_APU_MMIO_CLK_NTSC     0u /* 3.579545 MHz (SN76489) / 1.789772 MHz (AY/LO_HI) */
#define COPROC_APU_MMIO_CLK_PAL      1u /* 3.546893 MHz (SN76489) / 1.773447 MHz (AY/LO_HI) */
#define COPROC_APU_MMIO_CLK_4MHZ     2u /* 4.000000 MHz (SN76489) / 2.000000 MHz (AY/LO_HI) */
#define COPROC_APU_MMIO_CLK_1MHZ     3u /* 1.000000 MHz (BBC/C64/PET/Atari) */

enum {
    COPROC_APU_W_TRIGGER = 0x01,
    COPROC_APU_W_GATE    = 0x02,
    COPROC_APU_W_PITCH   = 0x03,
    COPROC_APU_W_VOL_PAN = 0x04,
    COPROC_APU_W_PARAM   = 0x05,
    COPROC_APU_W_ENV     = 0x06,
    COPROC_APU_W_SWEEP   = 0x07,
    COPROC_APU_W_FILTER  = 0x08,
    COPROC_APU_W_MASTER  = 0x09,
    COPROC_APU_W_MOD         = 0x0A,
    COPROC_APU_W_ECHO        = 0x0B,
    COPROC_APU_W_PIN_CFG     = 0x0C, /* configure/free cycle-stamped pin/DAC integrator */
    COPROC_APU_W_PIN_EDGE    = 0x0D, /* cycle-stamped pin/DAC level edge or flush */
    COPROC_APU_W_PIN_PATTERN = 0x0E, /* cycle-stamped rotating/1-shot bit pattern (VIA SR, PIT) */
    COPROC_APU_W_STREAM_CFG  = 0x0F, /* bind UMX1 audio stream -> ESP jitter ring + ADPCM decode */
    COPROC_APU_W_LFO         = 0x10,
    COPROC_APU_W_MOD_LOAD    = 0x11, /* load UZMOD ("UZM1") ProTracker pack from flash or arena */
    COPROC_APU_W_MOD_CTL     = 0x12, /* play/stop/pause/resume/switch song/set vol/free UZMOD */
    COPROC_APU_W_PIN_BATCH   = 0x13, /* compact delta-cycle batch of pin/DAC edges (3 B/edge) */
    COPROC_APU_W_SVF         = 0x15, /* precise state-variable filter, outputs can be combined */
    COPROC_APU_W_AT          = 0x14, /* the ops behind it wait for a sample of the next render */
    COPROC_APU_W_PIN_RUN     = 0x16  /* evenly clocked run of DAC levels (1 or 1.5 B/level) */
};

/* Parameter IDs for COPROC_APU_W_PARAM */
#define COPROC_APU_ECHO_ENABLE       (1u << 0)
#define COPROC_APU_ECHO_HALF_RATE    (1u << 1) /* 2x delay time, warmer tail */
#define COPROC_APU_ECHO_MAX_BYTES    8192u

/* Flags for COPROC_APU_W_PIN_CFG */
#define COPROC_APU_PIN_ENABLE        (1u << 0) /* 0 => disable & free pin DRAM */
#define COPROC_APU_PIN_FILT_EN       (1u << 1) /* route pin stream through APU filter */
#define COPROC_APU_PIN_ECHO_EN       (1u << 2) /* send pin stream to APU echo */
#define COPROC_APU_PIN_AUTO_CPU_CYC  (1u << 3) /* auto-advance to guest CPU cycle on APU_RENDER */

/* Flags for COPROC_APU_W_PIN_EDGE */
#define COPROC_APU_PIN_EDGE_KEEP_LVL (1u << 0) /* flush to cycle without changing level */
#define COPROC_APU_PIN_EDGE_STOP_PAT (1u << 1) /* stop active bit-pattern generator */

/* Flags for COPROC_APU_W_PIN_PATTERN */
#define COPROC_APU_PIN_PAT_MSB_FIRST (1u << 0) /* shift bit (len-1)->0 (6522 VIA SR) vs 0->(len-1) */
#define COPROC_APU_PIN_PAT_ROTATE    (1u << 1) /* free-running rotate (else one-shot len bits) */
#define COPROC_APU_PIN_PAT_RESET     (1u << 2) /* reset bit index & period phase */

/* Flags for COPROC_APU_W_STREAM_CFG */
#define COPROC_APU_STREAM_ENABLE     (1u << 0) /* 0 => disable & free ring DRAM */
#define COPROC_APU_STREAM_HALF_RATE  (1u << 1) /* 2x linear interp (7.8k -> 15.7k) */
#define COPROC_APU_STREAM_FILT_EN    (1u << 2) /* route stream through APU filter */
#define COPROC_APU_STREAM_ECHO_EN    (1u << 3) /* send stream to APU echo */
#define COPROC_APU_STREAM_AUTO_FB    (1u << 4) /* auto-send 'B' fill feedback on UMX1 */
#define COPROC_APU_STREAM_RESET      (1u << 5) /* clear ring & restart prebuffer */
#define COPROC_APU_STREAM_RING_CAP   4096u     /* 4 KiB PCM jitter ring in ESP DRAM */

enum {
    COPROC_APU_P_SRC_MODE    = 0,
    COPROC_APU_P_DUTY_SHAPE  = 1,
    COPROC_APU_P_SAMPLE_ID   = 2,
    COPROC_APU_P_INTERP      = 3,
    COPROC_APU_P_VOL         = 4,
    COPROC_APU_P_PAN         = 5, /* int8_t -100..+100 */
    COPROC_APU_P_LFSR_WIDTH  = 6, /* 2..32 bits (0 => 15); voice=0xFF configures shared LFSR */
    COPROC_APU_P_LFSR_TAP_LO = 7, /* lfsr_tap bits 0..7 */
    COPROC_APU_P_LFSR_TAP_HI = 8, /* lfsr_tap bits 8..15 */
    COPROC_APU_P_NOISE_CLK   = 9, /* voice<N: 1=>shared LFSR; voice=0xFF: set noise_shift */
    COPROC_APU_P_LEN_CNT     = 10,
    COPROC_APU_P_ENV_MODE    = 11,
    COPROC_APU_P_GAIN_RATE   = 12,
    COPROC_APU_P_PITCH_LO    = 13, /* phase_inc bits 0..7 */
    COPROC_APU_P_PITCH_B1    = 14, /* phase_inc bits 8..15 */
    COPROC_APU_P_PITCH_B2    = 15, /* phase_inc bits 16..23 */
    COPROC_APU_P_PITCH_HI    = 16, /* phase_inc bits 24..31 */
    COPROC_APU_P_FILT_EN     = 17, /* 0=dry (bypass filter), 1=wet */
    COPROC_APU_P_FILT_MASK   = 18, /* byte (voice&3) of 32-bit filter mask */
    COPROC_APU_P_ECHO_EN     = 19, /* 0=dry, 1=send voice to echo */
    COPROC_APU_P_ECHO_MASK   = 20, /* byte (voice&3) of 32-bit echo mask */
    COPROC_APU_P_MUTE_OUT    = 21, /* 1=silent FM mod (still drives last_out) */
    COPROC_APU_P_MOD_SRC2    = 22, /* 2nd summed mod source (0xFF=none) */
    COPROC_APU_P_LFO_FLAGS   = 23, /* bit0=vibrato, bit1=tremolo */
    COPROC_APU_P_LFSR_TAP_B2 = 24, /* lfsr_tap bits 16..23 (HuC6280 bit17, OPL2 bit22) */
    COPROC_APU_P_LFSR_TAP_B3 = 25, /* lfsr_tap bits 24..31 */
    /* These came with COPROC_APU_W_AT: feature level 1 */
    COPROC_APU_P_LFSR_STEPS  = 26, /* LFSR steps per phase wrap, 1..64 (0 => 1): noise clocked faster
                                    * than the synth rate; 1-bit output is averaged over them */
    COPROC_APU_P_VIB_DEPTH   = 27, /* this voice's own vibrato depth, 255 = +-12.5% (0 => the LFO's) */
    COPROC_APU_P_TREM_DEPTH  = 28  /* own tremolo depth: attenuates by up to n/256 (0 => the LFO's) */
};

typedef struct COPROC_PACKED {
    uint8_t  num_voices;  /* 0 => free APU, else 1..64 (lazy pool) */
    uint8_t  flags;       /* COPROC_APU_FLAG_* */
    uint8_t  out_fmt;     /* COPROC_APU_OUT_* */
    uint8_t  oversample;  /* 0 or 1 => 1x; 2..4 => synth at out_rate*N */
    uint32_t out_rate;    /* 0 => 15734 Hz (Uzebox native) */
    uint32_t synth_rate;  /* 0 => out_rate * oversample */
    uint16_t tick_hz;     /* 0 => 60 Hz; e.g. 60, 120, 240, 512 */
    uint8_t  master_vol;  /* 0 => 255 */
    uint8_t  lut_slot;    /* arena slot with 256 B curve LUT (USE_LUT) */
    uint8_t  filt_mode;   /* COPROC_APU_FILT_* */
    uint8_t  lp_alpha;    /* 0..255 (higher = brighter) */
    uint8_t  hp_alpha;    /* 0..255 (DC blocker, e.g. 250) */
    uint8_t  svf_f;       /* 0..255 */
    uint8_t  svf_q;       /* 0..255 */
    uint8_t  noise_shift; /* shared LFSR prescale divisor (0..31) */
    uint16_t reserved;
} coproc_cmd_apu_config_t;

typedef struct COPROC_PACKED {
    uint8_t  sample_id;   /* 0..COPROC_APU_MAX_SAMPLES-1 */
    uint8_t  codec;       /* COPROC_APU_SRC_WAVE..BRR4 */
    uint8_t  flags;       /* COPROC_APU_SAMP_* */
    uint8_t  slot;        /* arena slot when !FLASH */
    uint32_t offset;      /* byte offset in slot or 4 MiB flash */
    uint32_t byte_len;    /* encoded byte length */
    uint32_t loop_start;  /* sample index (0 for start) */
    uint32_t loop_end;    /* sample count / loop end (0 => auto/end) */
    uint16_t base_rate;   /* nominal sample rate in Hz (0 => out_rate) */
    uint16_t reserved;
} coproc_apu_sample_entry_t;

/* In the arena slot named by the sample entry's reserved field (slot | 256 * unit of 4 bytes):
 * then rows x 8 int16 deltas; rows 0: step = step * adj >> 6 within 127..24576 */
typedef struct COPROC_PACKED {
    uint8_t rows;
    uint8_t flags;        /* bit 0: high nibble first, 1: 12-bit accumulator wraps, 2: 12-bit clamps, 3: adj is signed */
    uint8_t adj[8];
    uint8_t reserved[2];
} coproc_apu_adpcm_rules_t;

typedef struct COPROC_PACKED {
    uint8_t  count;
    uint8_t  reserved;
    /* Followed by coproc_apu_sample_entry_t entries[count] */
} coproc_cmd_apu_sample_map_t;

typedef struct COPROC_PACKED {
    uint16_t sample_count; /* 0 => out_rate / 60 (e.g. 262) */
    uint8_t  out_fmt;      /* 0xFF => use configured out_fmt */
    uint8_t  flags;        /* reserved */
} coproc_cmd_apu_render_t;

typedef struct COPROC_PACKED {
    uint16_t sample_count; /* output sample frames */
    uint8_t  out_fmt;      /* COPROC_APU_OUT_* */
    uint8_t  active_mask;  /* bit per active voice (0..7) */
    /* Followed by encoded sample bytes */
} coproc_rsp_apu_pcm_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_TRIGGER */
    uint8_t  voice;
    uint8_t  src_mode;    /* COPROC_APU_SRC_* */
    uint8_t  duty_shape;  /* PULSE duty or TRI_SAW shape */
    uint8_t  sample_id;
    uint8_t  interp;      /* COPROC_APU_INTERP_* */
    uint8_t  vol;         /* 0..255 */
    int8_t   pan;         /* -100..+100 */
    uint32_t phase_inc;   /* 32-bit phase increment per synth sample */
    uint8_t  gate_flags;  /* COPROC_APU_GATE_* */
    uint8_t  lfsr_width;  /* 0 => 15; else 2..32 */
    uint16_t len_cnt;     /* 0 => unlimited */
} coproc_apu_op_trigger_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_GATE */
    uint8_t  voice;
    uint8_t  gate_flags;  /* COPROC_APU_GATE_* */
    uint8_t  reserved;
} coproc_apu_op_gate_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PITCH */
    uint8_t  voice;
    uint16_t reserved;
    uint32_t phase_inc;
} coproc_apu_op_pitch_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_VOL_PAN */
    uint8_t  voice;
    uint8_t  vol;
    int8_t   pan;         /* -100..+100 */
} coproc_apu_op_vol_pan_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PARAM */
    uint8_t  voice;
    uint8_t  reg;         /* COPROC_APU_P_* */
    uint8_t  val;
} coproc_apu_op_param_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_ENV */
    uint8_t  voice;
    uint8_t  env_mode;    /* COPROC_APU_ENV_* */
    uint8_t  gain_rate;
    uint8_t  a;
    uint8_t  d;
    uint8_t  s;
    uint8_t  r;
    uint16_t len_cnt;
    uint16_t reserved;
} coproc_apu_op_env_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_SWEEP */
    uint8_t  voice;
    uint8_t  flags;       /* COPROC_APU_SWEEP_* */
    uint8_t  period;
    uint8_t  shift;
    uint8_t  reserved;
} coproc_apu_op_sweep_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_FILTER */
    uint8_t  filt_mode;
    uint8_t  lp_alpha;
    uint8_t  hp_alpha;
    uint8_t  svf_f;
    uint8_t  svf_q;
} coproc_apu_op_filter_t;

/* g = tan(pi * cutoff / synth_rate), k = 1/Q: a1 = 1/(1+g(g+k)), a2 = g*a1, a3 = g*a2, all x32768; k x16384 */
typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_SVF */
    uint8_t  mix;         /* bit 0 low, 1 band, 2 high pass */
    uint16_t a1, a2, a3, k;
} coproc_apu_op_svf_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_MASTER */
    uint8_t  master_vol;
    uint8_t  flags;       /* COPROC_APU_FLAG_STEREO|SOFT_CLIP|USE_LUT */
    uint8_t  noise_shift;
} coproc_apu_op_master_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_MOD */
    uint8_t  voice;
    uint8_t  mod_src;     /* source voice index */
    uint8_t  mod_op;      /* COPROC_APU_MOD_* */
    uint8_t  mod_depth;   /* 0..255 */
    uint8_t  reserved;
} coproc_apu_op_mod_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_ECHO */
    uint8_t  flags;       /* COPROC_APU_ECHO_* */
    uint16_t delay_bytes; /* 0 => free buffer, else 64..8192 */
    uint8_t  wet;         /* 0..255 */
    uint8_t  feedback;    /* 0..255 */
    uint8_t  damp;        /* 0..255 (1-pole LP alpha; higher = brighter) */
    uint8_t  echo_mask;   /* bit i = 1 => voice i feeds echo */
} coproc_apu_op_echo_t;

#define COPROC_APU_LFO_VIB         (1u << 0)
#define COPROC_APU_LFO_TREM        (1u << 1)
#define COPROC_APU_LFO_VIB_B       (1u << 2) /* own vibrato follows LFO B */
#define COPROC_APU_LFO_VIB_X4      (1u << 4) /* own vibrato reaches +-50 % */
#define COPROC_APU_LFO_TREM_B      (1u << 3) /* own tremolo follows LFO B */
#define COPROC_APU_LFO_SHAPE_B     0x80u     /* in shape: set LFO B, which only voices' own depths use */

/* COPROC_APU_W_AT: the ops that follow, up to the next W_AT or the end of the
 * write, take effect `at` output samples into the next render. 0 is its first
 * sample; stamps past its end carry over to the one after. Ops run in the order
 * they were written, never before one written earlier. PIN_* ops have a clock
 * of their own and do not wait. Up to COPROC_APU_EVQ_CAP bytes wait (4 + ops for
 * each W_AT); if more come, the oldest take effect early. Older firmware answers
 * COPROC_ERR_BAD_OPCODE: a W_AT with AT_CLEAR and nothing behind it is a probe. */
#define COPROC_APU_AT_CLEAR        (1u << 0) /* first drop everything still waiting */
#define COPROC_APU_AT_QUEUE(n)     ((uint8_t)((n) << 4)) /* 1..15: hold n x 256 bytes, not
                                              * COPROC_APU_EVQ_CAP; counts in the first W_AT with ops */
#define COPROC_APU_EVQ_CAP         1024u
typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_AT */
    uint8_t  flags;       /* COPROC_APU_AT_* */
    uint16_t at;          /* output samples */
} coproc_apu_op_at_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_LFO */
    uint8_t  shape;       /* 0=sine, 1=tri, 2=square, 3=ramp */
    uint8_t  rate;        /* phase step per tick_hz tick (0..255) */
    uint8_t  vib_depth;   /* pitch mod depth (0..255) */
    uint8_t  trem_depth;  /* volume mod depth (0..255) */
    uint8_t  reserved;
} coproc_apu_op_lfo_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PIN_CFG */
    uint8_t  flags;       /* COPROC_APU_PIN_* (0 => disable & free DRAM) */
    uint8_t  vol;         /* 0..255 output gain */
    int8_t   pan;         /* -100..+100 */
    uint32_t cpu_hz;      /* guest clock Hz (e.g. 1000000 for 1 MHz 6502) */
    uint32_t init_cycle;  /* starting guest cycle */
} coproc_apu_op_pin_cfg_t;

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PIN_EDGE */
    int8_t   level;       /* -127..+127 (0 = mute, -100/+100 = 1-bit pin) */
    uint8_t  flags;       /* COPROC_APU_PIN_EDGE_* */
    uint8_t  reserved;
    uint32_t cycle;       /* guest cycle timestamp */
} coproc_apu_op_pin_edge_t;

#define COPROC_APU_PIN_BATCH_STOP_PAT (1u << 0) /* Stop active shift pattern before batch */
#define COPROC_APU_PIN_BATCH_FLUSH    (1u << 1) /* Final entry keeps current level (flush) */

typedef struct COPROC_PACKED {
    uint16_t dt_cycles;   /* Delta guest cycles since previous edge / last_cycle */
    int8_t   level;       /* -127..+127 target pin/DAC level */
} coproc_apu_pin_batch_entry_t; /* 3 B */

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PIN_BATCH (0x13) */
    uint8_t  flags;       /* COPROC_APU_PIN_BATCH_* */
    uint8_t  count;       /* Number of 3-byte entries following (1..64) */
    uint8_t  reserved;
    /* Followed by count * coproc_apu_pin_batch_entry_t */
} coproc_apu_op_pin_batch_t; /* 4 B + 3*count B */

/* COPROC_APU_W_PIN_RUN (feature level 1): the same as `count` PIN_EDGE ops, the
 * first at `cycle` + frac/256 and each `step`/256 cycles after the one before.
 * With WAITS, 4-bit counts follow the levels, high nibble first: the time from
 * a level to the next is that many steps. Edges are rounded down to a cycle. */
#define COPROC_APU_PIN_RUN_UNSIGNED  (1u << 0) /* levels are 0..255 around 128 */
#define COPROC_APU_PIN_RUN_WAITS     (1u << 1) /* (count + 1) / 2 bytes of waits follow */
typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PIN_RUN (0x16) */
    uint8_t  flags;       /* COPROC_APU_PIN_RUN_* */
    uint8_t  count;       /* level bytes following */
    uint8_t  frac;        /* 1/256 cycles */
    uint32_t cycle;       /* guest cycle timestamp of the first level */
    uint32_t step;        /* guest cycles, 24.8; below 2^28 */
} coproc_apu_op_pin_run_t; /* 12 B + levels + waits */

typedef struct COPROC_PACKED {
    uint8_t  op;          /* COPROC_APU_W_PIN_PATTERN */
    uint8_t  pattern;     /* 8-bit shift-register pattern (e.g. VIA SR) */
    uint8_t  bit_len;     /* 0 => stop pattern, 1..8 => bits in pattern */
    uint8_t  flags;       /* COPROC_APU_PIN_PAT_* */
    uint16_t bit_period;  /* guest cycles per bit shift (0 => stop pattern) */
    int8_t   hi_level;    /* output level when bit == 1 */
    int8_t   lo_level;    /* output level when bit == 0 */
    uint32_t cycle;       /* guest cycle timestamp */
} coproc_apu_op_pin_pattern_t;

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_APU_W_STREAM_CFG */
    uint8_t  stream_id;    /* UMX1 stream ID (1..15) */
    uint8_t  flags;        /* COPROC_APU_STREAM_* */
    uint8_t  vol;          /* 0..255 (128 = 1.0x, 255 = ~2.0x boost) */
    uint16_t prebuf_bytes; /* 0 => auto (1024 full / 512 half) */
    uint16_t reserved;
} coproc_apu_op_stream_cfg_t;

/* UZMOD ("UZM1") compact multi-song ProTracker .mod pack & APU sequencer */
#define COPROC_UZMOD_FLAG_BRR_HALF_SCALE (1u << 0) /* BRR4 encoded at +/-16384 => 2x voice gain */
#define COPROC_UZMOD_INST_LOOP           (1u << 0)

#define COPROC_APU_MOD_FLAG_FLASH        (1u << 0) /* read pack from COPROC_CAP_FLASH_CACHE */
#define COPROC_APU_MOD_FLAG_AUTOPLAY     (1u << 1) /* start playing immediately */
#define COPROC_APU_MOD_FLAG_LOOP_SONG    (1u << 2) /* loop at song end / backward B-jump */
#define COPROC_APU_MOD_FLAG_FREE         (1u << 3) /* stop and free MOD sequencer DRAM */

enum {
    COPROC_APU_MOD_CTL_STOP     = 0,
    COPROC_APU_MOD_CTL_PLAY     = 1, /* param0=song_idx, param1=flags (LOOP_SONG) */
    COPROC_APU_MOD_CTL_PAUSE    = 2,
    COPROC_APU_MOD_CTL_RESUME   = 3,
    COPROC_APU_MOD_CTL_SET_SONG = 4, /* param0=song_idx, resets row/order & plays */
    COPROC_APU_MOD_CTL_SET_VOL  = 5, /* param0=music_vol (0..255) */
    COPROC_APU_MOD_CTL_FREE     = 6  /* stop & free MOD sequencer DRAM */
};

typedef struct COPROC_PACKED {
    uint8_t  magic[4];     /* "UZM1" */
    uint8_t  num_songs;    /* 1..32 */
    uint8_t  num_blobs;    /* 1..64 */
    uint8_t  codec;        /* COPROC_APU_SRC_PCM8 (5) or COPROC_APU_SRC_BRR4 (10) */
    uint8_t  flags;        /* COPROC_UZMOD_FLAG_* */
    uint16_t num_patterns; /* total 1024-byte ProTracker patterns */
    uint16_t reserved;
    uint32_t pat_data_off; /* byte offset from UZM1 start to patterns */
} coproc_uzmod_hdr_t; /* 16 B */

typedef struct COPROC_PACKED {
    uint8_t  song_len;       /* 1..128 order entries */
    uint8_t  pat_base;       /* starting pattern index in pat_data */
    uint8_t  num_pats;       /* number of patterns owned by this song */
    uint8_t  num_insts;      /* 1..31 instruments */
    uint8_t  orders[128];    /* pattern order table */
    uint32_t inst_table_off; /* byte offset from UZM1 start to num_insts * coproc_uzmod_inst_t */
} coproc_uzmod_song_t; /* 136 B */

typedef struct COPROC_PACKED {
    uint8_t  blob_id;      /* 0..num_blobs-1, or 0xFF = unused */
    uint8_t  vol;          /* default ProTracker volume 0..64 */
    uint8_t  finetune;     /* ProTracker finetune 0..15 (signed 4-bit -8..+7) */
    uint8_t  flags;        /* COPROC_UZMOD_INST_* */
    uint32_t loop_start;   /* PCM8: sample offset; BRR4: 9-byte-aligned byte offset */
    uint32_t loop_end;     /* PCM8: loop end sample (0 => full len); BRR4: 0 (end-flag) */
} coproc_uzmod_inst_t; /* 12 B */

typedef struct COPROC_PACKED {
    uint32_t data_off;     /* byte offset from UZM1 start to sample data */
    uint32_t byte_len;     /* byte length of sample data */
} coproc_uzmod_blob_t; /* 8 B */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_APU_W_MOD_LOAD (0x11) */
    uint8_t  flags;        /* COPROC_APU_MOD_FLAG_* */
    uint8_t  slot;         /* arena slot when !FLASH */
    uint8_t  base_voice;   /* uses base_voice..base_voice+3 (must be <= num_voices-4) */
    uint32_t offset;       /* byte offset in flash or arena slot */
    uint8_t  song_idx;     /* initial song index (0..num_songs-1) */
    uint8_t  interp;       /* COPROC_APU_INTERP_* */
    uint8_t  music_vol;    /* 0 => 255 default */
    uint8_t  reserved;
} coproc_apu_op_mod_load_t; /* 12 B */

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_APU_W_MOD_CTL (0x12) */
    uint8_t  cmd;          /* COPROC_APU_MOD_CTL_* */
    uint8_t  param0;       /* song_idx or music_vol */
    uint8_t  param1;       /* flags (e.g. COPROC_APU_MOD_FLAG_LOOP_SONG) */
    uint16_t reserved;
} coproc_apu_op_mod_ctl_t; /* 6 B */

typedef struct COPROC_PACKED {
    uint8_t  voice;
    uint8_t  flags;       /* reserved */
    int16_t  x, y, z;
    uint16_t max_dist;
    uint8_t  base_vol;
    uint8_t  reserved;
} coproc_apu_spatial_item_t;

typedef struct COPROC_PACKED {
    int16_t  lx, ly, lz;
    int16_t  yaw;         /* 0..65535 (same as COPROC_CMD_SPATIAL_SFX) */
    uint8_t  count;
    uint8_t  reserved;
    /* Followed by coproc_apu_spatial_item_t items[count] */
} coproc_cmd_apu_spatial_t;

typedef struct COPROC_PACKED {
    uint16_t lo;
    uint16_t hi;
    uint8_t  voice;
    uint8_t  reg;         /* COPROC_APU_P_* */
    uint8_t  flags;       /* COPROC_APU_MMIO_RULE_* */
    uint8_t  reserved;
} coproc_apu_mmio_rule_t;

typedef struct COPROC_PACKED {
    uint8_t  enabled;
    uint8_t  flags;       /* COPROC_APU_MMIO_Z80_IO | COPROC_APU_MMIO_SWALLOW */
    uint8_t  rule_count;  /* 0..COPROC_APU_MAX_MMIO_RULES */
    uint8_t  reserved;
    /* Followed by coproc_apu_mmio_rule_t rules[rule_count] */
} coproc_cmd_apu_mmio_bind_t;

/* =========================================================================
 * Generic Physics / Particle Batch, Procedural Gen & 2D Lightmap (0x18..0x1A)
 * ========================================================================= */
#define COPROC_PHYS_FLAG_KILL_ON_HIT  (1u << 0)
#define COPROC_PHYS_FLAG_DEC_LIFE     (1u << 1)
#define COPROC_PHYS_FLAG_WRAP_BOUNDS  (1u << 2)
#define COPROC_PHYS_FLAG_RETURN_BODIES (1u << 3)

#define COPROC_PHYS_BODY_ACTIVE       (1u << 0)
#define COPROC_PHYS_BODY_HIT          (1u << 1)

typedef struct COPROC_PACKED {
    int16_t  x, y;        /* Q8.8 or pixel coords (scaled by tile_shift) */
    int16_t  vx, vy;
    uint8_t  radius;
    uint8_t  life;        /* frames left when DEC_LIFE set */
    uint8_t  flags;       /* COPROC_PHYS_BODY_* */
    uint8_t  tag;
} coproc_phys_body_t;

typedef struct COPROC_PACKED {
    uint8_t  slot;        /* 0xFF => inline bodies after header, else arena slot */
    uint8_t  grid_slot;   /* 0xFF => no tilemap collision */
    uint8_t  grid_w;
    uint8_t  grid_h;
    uint8_t  tile_shift;  /* e.g. 3 (8px), 4 (16px), 8 (Q8.8 1 tile) */
    uint8_t  bounce;      /* 0..255 restitution */
    uint8_t  drag;        /* 0..255 (255 = no drag) */
    uint8_t  flags;       /* COPROC_PHYS_FLAG_* */
    int16_t  gx, gy;      /* gravity per substep */
    uint16_t count;       /* number of bodies */
    uint8_t  substeps;    /* 0 or 1 => 1 step */
    uint8_t  reserved;
    /* Followed by coproc_phys_body_t[count] when slot == 0xFF */
} coproc_cmd_phys_batch_t;

typedef struct COPROC_PACKED {
    uint16_t alive_count;
    uint16_t hit_count;
    /* Followed by updated coproc_phys_body_t[count] when RETURN_BODIES set */
} coproc_rsp_phys_result_t;

enum {
    COPROC_PROC_FBM_NOISE = 0, /* p0=octaves (1..4), p1=freq shift (0..6) */
    COPROC_PROC_VORONOI   = 1, /* p0=sites (2..32), p1=0(id)|1(dist) */
    COPROC_PROC_CAVE_CA   = 2, /* p0=fill % (1..99), p1=iterations (1..8) */
    COPROC_PROC_BSP_ROOMS = 3  /* p0=target rooms (1..16), p1=min size (>=4) */
};

typedef struct COPROC_PACKED {
    uint8_t  dst_slot;    /* 0xFF => return via COPROC_RSP_DATA_BLOB */
    uint8_t  mode;        /* COPROC_PROC_* */
    uint8_t  width;
    uint8_t  height;
    uint8_t  param0;
    uint8_t  param1;
    uint16_t reserved;
    uint32_t seed;
} coproc_cmd_proc_gen_t;

#define COPROC_LIGHT_PACK4      (1u << 0) /* 4-bit nibbles (2 tiles/byte) */
#define COPROC_LIGHT_LIT_WALLS  (1u << 1) /* illuminate struck wall tile */
#define COPROC_LIGHT_MAX_BLEND  (1u << 2) /* max() instead of additive */

typedef struct COPROC_PACKED {
    uint8_t  x, y;        /* light tile coords */
    uint8_t  radius;      /* in tiles */
    uint8_t  intensity;   /* 0..255 */
} coproc_light_src_t;

typedef struct COPROC_PACKED {
    uint8_t  grid_slot;   /* 0xFF => open space (no wall occlusion) */
    uint8_t  grid_w;
    uint8_t  grid_h;
    uint8_t  ambient;     /* 0..255 base level */
    uint8_t  light_count; /* 0..32 */
    uint8_t  flags;       /* COPROC_LIGHT_* */
    uint16_t reserved;
    /* Followed by coproc_light_src_t[light_count] */
} coproc_cmd_lightmap_t;

typedef struct COPROC_PACKED {
    uint8_t  width;
    uint8_t  height;
    uint8_t  flags;       /* COPROC_LIGHT_* */
    uint8_t  reserved;
    /* Followed by w*h bytes (or (w*h+1)/2 when COPROC_LIGHT_PACK4) */
} coproc_rsp_lightmap_t;

/* =========================================================================
 * Generic Lockstep / Rollback Input Collector (0x1D -> 0x93)
 * Lazily allocated on ESP8266 (0 B when inactive); supports up to 8 seats,
 * 1..8 B input/seat, 32-frame ring, strict lockstep or rollback prediction,
 * mid-match active_mask updates (drop-in bots), and arena state snapshots.
 * ========================================================================= */
#define COPROC_LS_MAX_SEATS    8u
#define COPROC_LS_MAX_INPUT    8u
#define COPROC_LS_RING_DEPTH   32u

enum {
    COPROC_LS_OP_CFG         = 0, /* arg0=num_seats(0=free), arg1=input_bytes, mask0=local, mask1=active, tick=delay|flags<<8 */
    COPROC_LS_OP_PUSH_LOCAL  = 1, /* mask0=seat_mask (0=>local_mask), tick=0xFFFFFFFF=>auto, trailing inputs */
    COPROC_LS_OP_PUSH_REMOTE = 2, /* arg0=seat_id, tick=target_tick, trailing input_bytes */
    COPROC_LS_OP_POP_FRAME   = 3, /* pop play_tick frame (strict or predict); optional commit into VM slot */
    COPROC_LS_OP_SET_ACTIVE  = 4, /* mask1=new active_mask (mid-match disconnect/bot takeover) */
    COPROC_LS_OP_POLL        = 5, /* query ticks/masks without mutating */
    COPROC_LS_OP_SNAPSHOT    = 6  /* arg0=0:save/1:restore, arg1=src_slot, mask0=snap_slot, tick=byte_len|(src_off<<16) */
};

#define COPROC_LS_FLAG_PREDICT    (1u << 0) /* POP_FRAME repeats last input if remote missing */
#define COPROC_LS_FLAG_COMMIT_VM  (1u << 1) /* POP_FRAME copies assembled frame to vm_slot+vm_off */

#define COPROC_LS_ST_OK           0u
#define COPROC_LS_ST_WAIT         1u /* Strict POP_FRAME: missing active seats */
#define COPROC_LS_ST_PREDICTED    2u /* Rollback POP_FRAME: filled missing seats with prediction */
#define COPROC_LS_ST_MISPREDICT   3u /* PUSH_REMOTE contradicted an already-played predicted frame */
#define COPROC_LS_ST_ERR          0xFFu

typedef struct COPROC_PACKED {
    uint8_t  op;           /* COPROC_LS_OP_* */
    uint8_t  arg0;         /* num_seats / seat_id / snap_dir */
    uint8_t  arg1;         /* input_bytes / src_slot */
    uint8_t  flags;        /* COPROC_LS_FLAG_* */
    uint8_t  mask0;        /* local_mask / seat_mask / snap_slot */
    uint8_t  mask1;        /* active_mask / vm_slot */
    uint16_t aux;          /* input_delay (CFG) or vm_off (CFG/POP) or snap_idx (SNAPSHOT) */
    uint32_t tick;         /* target tick (0xFFFFFFFF = auto) or snap len|(src_off<<16) */
    /* Trailing payload: input bytes for PUSH_LOCAL / PUSH_REMOTE */
} coproc_cmd_lockstep_t;   /* 12 B */

typedef struct COPROC_PACKED {
    uint8_t  status;          /* COPROC_LS_ST_* */
    uint8_t  active_mask;     /* current active seat bitmask */
    uint8_t  present_mask;    /* seats present for returned/next play_tick */
    uint8_t  predicted_mask;  /* seats predicted on POP_FRAME */
    uint32_t confirmed_tick;  /* highest contiguous tick with all active seats confirmed (0xFFFFFFFF=none) */
    uint32_t play_tick;       /* tick returned by POP_FRAME (or next tick to play) */
    uint32_t mispredict_tick; /* earliest unacknowledged misprediction tick (0xFFFFFFFF=none) */
    /* Trailing payload on POP_FRAME (OK/PREDICTED): num_seats * input_bytes */
} coproc_rsp_lockstep_t;      /* 16 B */

/* Streaming RX frame parser (zero dynamic allocation) */
typedef struct {
    uint8_t      buf[COPROC_MAX_FRAME_BYTES];
    uint16_t     pos;
    uint16_t     expected;
    coproc_hdr_t hdr;
} coproc_rx_t;

/* Framing helpers */
uint8_t  coproc_crc8_update(uint8_t crc, uint8_t byte);
uint8_t  coproc_crc8(const uint8_t *data, size_t len);
uint16_t coproc_encode_frame(uint8_t opcode, uint8_t seq, uint8_t flags,
                             const void *payload, uint16_t len,
                             uint8_t *out_buf, uint16_t out_cap);
uint16_t coproc_encode_short(uint8_t opcode, const void *payload, uint8_t len,
                             uint8_t *out_buf, uint16_t out_cap);
void     coproc_rx_reset(coproc_rx_t *rx);
/* Returns 1 when a complete CRC-valid packet is ready in rx->hdr and
 * rx->buf + COPROC_HDR_SIZE. Returns 0 otherwise. */
int      coproc_rx_feed(coproc_rx_t *rx, uint8_t byte);
/* Block-mode feeder: consumes up to len bytes, returning bytes consumed.
 * Sets *got_pkt=1 immediately upon completing a valid packet so caller can
 * dispatch before continuing with the remaining bytes in data. */
size_t   coproc_rx_feed_buf(coproc_rx_t *rx, const uint8_t *data, size_t len, int *got_pkt);

/* Context lifecycle */
void     coproc_ctx_init(coproc_ctx_t *ctx, const coproc_platform_t *plat,
                         uint8_t *arena_mem, uint32_t arena_bytes);
void     coproc_ctx_free(coproc_ctx_t *ctx);
void     coproc_ctx_reset_arena(coproc_ctx_t *ctx);
uint32_t coproc_ctx_capabilities(const coproc_ctx_t *ctx);
uint8_t  coproc_ctx_ext_capabilities(const coproc_ctx_t *ctx);
int      coproc_lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                     uint8_t *dst, uint32_t dst_cap);
uint16_t coproc_lz4_8_encode_lines(const uint8_t *src, uint16_t stride,
                                   uint16_t line_count,
                                   uint8_t *dst, uint16_t cap,
                                   uint16_t *out_lines_done);
int      coproc_lz4_8_decode_block(const uint8_t *src, uint32_t src_len,
                                   uint8_t *dst, uint32_t dst_cap);
#ifndef CONFIG_ESPTOOLPY_FLASHSIZE_1MB
/* Standalone UZFC upper-flash cache helpers (shared with Bootloader 6 host) */
int      coproc_uzfc_find(const coproc_platform_t *plat, const uint8_t tag[8],
                          uint32_t byte_len, uint32_t crc32, uint32_t *out_flash_off);
int      coproc_uzfc_alloc(const coproc_platform_t *plat, uint32_t byte_len,
                           uint32_t *out_flash_off, uint16_t *out_start_sec,
                           uint16_t *out_sec_cnt);
int      coproc_uzfc_commit(const coproc_platform_t *plat, const uint8_t tag[8],
                            uint16_t start_sec, uint16_t sec_cnt,
                            uint32_t byte_len, uint32_t crc32);
#endif
void     coproc_handle_packet(coproc_ctx_t *ctx, const coproc_hdr_t *hdr,
                              const uint8_t *payload, coproc_send_fn_t send_fn);
/* Programmable PA7/GPIO0 edge trigger (returns raw bytes sent). */
uint16_t coproc_pa7_edge(coproc_ctx_t *ctx, int rising,
                         void (*send_raw)(void *user, const uint8_t *data, uint16_t len));
/* Extended PA7/GPIO0 edge trigger supporting COPROC_PA7_AUTO_EXEC via send_fn. */
uint16_t coproc_pa7_edge_exec(coproc_ctx_t *ctx, int rising,
                              void (*send_raw)(void *user, const uint8_t *data, uint16_t len),
                              coproc_send_fn_t send_fn);
/* Direct UMX1 audio packet ingest into active APU stream sink (returns 1 if consumed). */
int      coproc_apu_umx_ingest(coproc_ctx_t *ctx, uint8_t stream_id,
                               const uint8_t *payload, uint16_t len);
int      coproc_lz4_decompress_block(const uint8_t *src, uint32_t src_len,
                                     uint8_t *dst, uint32_t dst_cap);
uint16_t coproc_lz4_8_encode_lines(const uint8_t *src, uint16_t stride,
                                   uint16_t line_count,
                                   uint8_t *dst, uint16_t cap,
                                   uint16_t *out_lines_done);
int      coproc_lz4_8_decode_block(const uint8_t *src, uint32_t src_len,
                                   uint8_t *dst, uint32_t dst_cap);

/* CPU backend helpers (uzenet_coproc_cpu.c) */
void     coproc_pager_reset(coproc_pager_t *pg, uint8_t mode, uint8_t num_frames,
                            uint16_t page_count, uint16_t ram_pages, uint32_t flash_base);
int      coproc_pager_map_for_load(coproc_pager_t *pg, uint8_t *mem, uint32_t mem_sz,
                                   uint16_t vpage, uint32_t *out_frame_off);
void     coproc_6502_reset(coproc_6502_t *c, coproc_cpu_bus_t *bus,
                           uint16_t init_pc, uint16_t init_sp);
uint32_t coproc_6502_step(coproc_6502_t *c, coproc_cpu_bus_t *bus, uint32_t budget);
void     coproc_z80_reset(coproc_z80_t *c, uint16_t init_pc, uint16_t init_sp);
uint32_t coproc_z80_step(coproc_z80_t *c, coproc_cpu_bus_t *bus, uint32_t budget);
#if COPROC_ENABLE_68K
void     coproc_68k_reset(coproc_68k_t *c, coproc_cpu_bus_t *bus,
                          uint32_t init_pc, uint32_t init_sp);
uint32_t coproc_68k_step(coproc_68k_t *c, coproc_cpu_bus_t *bus, uint32_t budget);
#endif
void     coproc_cp1610_reset(coproc_cp1610_t *c, uint16_t init_pc, uint16_t init_sp);
uint32_t coproc_cp1610_step(coproc_cp1610_t *c, coproc_cpu_bus_t *bus, uint32_t budget);
void     coproc_6809_reset(coproc_6809_t *c, coproc_cpu_bus_t *bus,
                           uint16_t init_pc, uint16_t init_sp);
uint32_t coproc_6809_step(coproc_6809_t *c, coproc_cpu_bus_t *bus, uint32_t budget);
uint8_t  coproc_cpu_bus_read(coproc_cpu_bus_t *bus, uint32_t addr);
void     coproc_cpu_bus_write(coproc_cpu_bus_t *bus, uint32_t addr, uint8_t val, int bypass_ro);
uint8_t  coproc_cpu_io_vm_invoke(coproc_cpu_ext_t *ext, uint32_t addr, uint8_t val, uint32_t op);

#ifdef __cplusplus
}
#endif

#endif /* UZENET_COPROC_H */
