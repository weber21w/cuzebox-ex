/*
 * UzeNet Bootloader 6 (ESP8266 Thin-Client) - Portable BL6-RPC v1 Host Module
 *
 * Pure C99 with zero static DRAM: caller allocates UnBoot6Host lazily on
 * receiving the AVR 9600-baud probe (1B 'B' 'L' '6') and frees it on release.
 * Compiles identically for ESP8266 firmware, cuzebox-ex, and standalone hosts.
 */
#ifndef UN_BOOT6_HOST_H
#define UN_BOOT6_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Handshake & sync constants (BL6-RPC v1) */
#define BL6_PROBE_ESC          0x1Bu
#define BL6_TICK_MAGIC         0xB6u
#define BL6_TICK_LEN           8u   /* [B6][flags][joy_lo][joy_hi][ext_lo][ext_hi][audio_rd_pair][kb_scan] */

#define BL6_BAUD_CFG_1790K     0u   /* U2X=0, UBRR=0  -> 1,789,772 baud (emulator default) */
#define BL6_BAUD_CFG_895K      1u   /* U2X=0, UBRR=1  ->   894,886 baud */
#define BL6_BAUD_CFG_3580K     2u   /* U2X=1, UBRR=0  -> 3,579,545 baud */
#define BL6_BAUD_CFG_224K      7u   /* U2X=0, UBRR=7  ->   223,722 baud */
#define BL6_BAUD_CFG_112K      15u  /* U2X=0, UBRR=15 ->   111,861 baud */
#define BL6_BAUD_CFG_99K       17u  /* U2X=0, UBRR=17 ->    99,432 baud (ESP8266 HW overrun-proof) */
#define BL6_BAUD_CFG_MAX       20u

#define BL6_BAUD_PROBE         9600u
#define BL6_BAUD_1790K         1789772u
#define BL6_BAUD_895K          894886u
#define BL6_BAUD_3580K         3579545u
#define BL6_BAUD_224K          223722u
#define BL6_BAUD_112K          111861u
#define BL6_BAUD_99K           99432u

/* ATmega644 Thin-Client SRAM Memory Map (38x24 Full 6x8 Seamless RAM Font, 1:1 UZENET.UZE match) */
#define BL6_COLS               38u
#define BL6_ROWS               24u
#define BL6_VISIBLE_ROWS       23u
#define BL6_VISIBLE_LINES      184u
#define BL6_VRAM_SIZE          (BL6_COLS * BL6_ROWS) /* 912 bytes (fixed AVR SRAM ABI) */

#define BL6_ADDR_RAM_FONT      0x0100u
#define BL6_RAM_FONT_SIZE      1024u   /* 8 rows x 128 glyphs, row-interleaved (pages 0x01..0x04) */
#define BL6_ADDR_VRAM          0x0500u
#define BL6_ADDR_LINECOL       0x0890u
#define BL6_ADDR_PAL_FG        0x0950u
#define BL6_ADDR_PAL_BG        0x0960u
#define BL6_ADDR_UI_CTRL       0x0970u
#define BL6_ADDR_ICON_BUF      0x0A00u
#define BL6_ADDR_CUR_BUF       0x0B00u
#define BL6_CUR_BUF_SIZE       180u    /* 18x10 RGB332 ESP-composited cursor window (page 0x0B) */
#define BL6_CUR_W              8u
#define BL6_CUR_H              10u
#define BL6_CUR_HIDDEN         200u    /* Safe hidden Y (>= 192, never wraps into < 16) */
#define BL6_ADDR_AUDIO_BUF     0x0C00u
#define BL6_AUDIO_BUF_SIZE     512u    /* 256 pairs x 2 B = ~1.95 frames @ 15.734 kHz 8-bit PCM */
#define BL6_AUDIO_SAMPLE_RATE  15734u  /* All 262 NTSC scanlines/frame (including VSYNC) */
#define BL6_RAM_WRITE_LO       0x0100u
#define BL6_RAM_WRITE_HI       0x0E00u /* Exclusive upper bound (protects res_sd_sector @ 0x0E00) */

#define BL6_MAX_FLASH_PAGES    240u    /* 0x0000..0xEFFF (protects 0xF000+ BL6) */
#define BL6_EEPROM_BOOT_ADDR   0x0016u /* 0 = stay in loader, 1 = boot app, 2 = return-to-ROM armed */
#define BL6_EEPROM_FLAGS_ADDR  0x0017u /* High nibble 0xA0 magic + BL6_EEFLAG_* option bits */
#define BL6_EEFLAG_MAGIC       0xA0u
#define BL6_EEFLAG_SAFE_DELAY  (1u << 0) /* 4.25s BL5 chainload delay on Bootld_Request (default 0=OFF) */
#define BL6_EEFLAG_NO_SD_CRC   (1u << 1) /* Skip SD CRC16 & use 14.3 MHz SPI (default 0=CRC ON) */

/* BL6-RPC v1 Opcodes (ESP -> AVR) */
enum {
    BL6_OP_END_FRAME    = 0x00u,
    BL6_OP_MEM_WRITE    = 0x01u,
    BL6_OP_MEM_RLE      = 0x02u,
    BL6_OP_SD_INIT      = 0x03u,
    BL6_OP_SD_READ      = 0x04u,
    BL6_OP_SD_WRITE     = 0x05u,
    BL6_OP_FLASH_PAGE   = 0x06u,
    BL6_OP_EEPROM_RW    = 0x07u,
    BL6_OP_BOOT_SD      = 0x08u,
    BL6_OP_BOOT_APP     = 0x09u,
    BL6_OP_SET_BAUD     = 0x0Au,
    BL6_OP_SPIRAM_WRITE = 0x0Bu,
    BL6_OP_SPIRAM_READ  = 0x0Cu,
    BL6_OP_FLASH_SPIRAM = 0x0Du,
    BL6_OP_SPIRAM_BLIT  = 0x0Eu,
    BL6_OP_RECONNECT    = 0x0Fu
};

/* AVR TICK flag bits */
#define BL6_FLAG_SD_OK         (1u << 0)
#define BL6_FLAG_MOUSE         (1u << 1)
#define BL6_FLAG_OP_ERR        (1u << 2)
#define BL6_FLAG_KBD           (1u << 3)
#define BL6_FLAG_PA7_FLOW      (1u << 4) /* AVR supports open-drain PA7 VBlank flow-pause + OP_SET_BAUD */
#define BL6_FLAG_FAST_PROG     (1u << 5) /* AVR blank_prog VSYNC/bar polls RX (<=37us max blind window) */
#define BL6_FLAG_SPIRAM        (1u << 6) /* AVR supports SPI RAM RPC opcodes 0x0B..0x0E */
#define BL6_FLAG_FAST_SD       (1u << 7) /* AVR PA7-gated fast blank_prog + CMD25 multi-block OP_SD_WRITE */

/* 128 KiB SPI RAM non-overlapping BL6 memory map (0x00000..0x1FFFF) */
#define BL6_SPIRAM_ROM_BASE    0x00000u  /* 60 KiB atomic ROM download staging (240 x 256 B pages) */
#define BL6_SPIRAM_PROBE_LO    0x0FEFFu  /* Non-destructive Bank 0 probe byte */
#define BL6_SPIRAM_CACHE_BASE  0x10000u  /* 40 KiB persistent warm-boot .UZE + icon cache */
#define BL6_SPIRAM_CACHE_SLOTS 103u      /* 103 (prime) x 384 B = 39,552 B (0x10000..0x19A7F) */
#define BL6_SPIRAM_CACHE_SLOT_SZ 384u    /* 64 B header + 256 B RGB332 icon + 64 B desc1/desc2 */
#define BL6_SPIRAM_CACHE_MAGIC 0x43533642u /* "B6SC" */
#define BL6_SPIRAM_BJMB_BASE   0x1A000u  /* BootJacker BJMB v1 auto-flash mailbox (4,128 B) */
#define BL6_SPIRAM_NTBL_BASE   0x1B100u  /* 160 x 32 B = 5,120 B linear ROM name table (0x1B100..0x1C4FF) */
#define BL6_SPIRAM_NTBL_SLOT   32u       /* [0..3] clus, [4..5] fp16, [6] kb, [7] fl, [8] ps, [9] pd, [10..31] name */
#define BL6_SPIRAM_PROBE_HI    0x1FEFFu  /* Non-destructive Bank 1 probe byte (before 0x1FF00 'B','S') */

/* ui_ctrl[16] offsets & flags */
#define BL6_CTRL_ICON_Y        0u      /* 0..176, or 200 (BL6_CUR_HIDDEN) */
#define BL6_CTRL_CUR_COL_P1    1u      /* cur_col + 1 (1..36) for 18x10 RGB332 cursor */
#define BL6_CTRL_ICON_X_COL    1u      /* Legacy alias */
#define BL6_CTRL_HL_LINE       2u      /* 0..184, or 200 (BL6_CUR_HIDDEN) */
#define BL6_CTRL_HL_COLOR      3u
#define BL6_CTRL_VIDEO_FLAGS   4u
#define BL6_CTRL_PROGRESS_PX   5u
#define BL6_CTRL_AUDIO_WR_PAIR 6u      /* Atomic 8-bit write cursor in 2-sample pairs (0..255) */
#define BL6_CTRL_CUR_Y         7u      /* 0..191, or 200 (BL6_CUR_HIDDEN) */

/* Built-in ESP8266 UI sound effects (synthesized at 15.18 kHz 8-bit PCM) */
enum {
    BL6_SFX_NONE    = 0u,
    BL6_SFX_MOVE    = 1u,
    BL6_SFX_CONFIRM = 2u,
    BL6_SFX_BOOT    = 3u
};

#define BL6_VFLAG_BLANK_PROG   (1u << 0)
#define BL6_VFLAG_MOUSE_32BIT  (1u << 1)

/* SNES joypad & mouse button bitmasks */
#define BL6_BTN_B              (1u << 0)
#define BL6_BTN_Y              (1u << 1)
#define BL6_BTN_SELECT         (1u << 2)
#define BL6_BTN_START          (1u << 3)
#define BL6_BTN_UP             (1u << 4)
#define BL6_BTN_DOWN           (1u << 5)
#define BL6_BTN_LEFT           (1u << 6)
#define BL6_BTN_RIGHT          (1u << 7)
#define BL6_BTN_A              (1u << 8)
#define BL6_BTN_X              (1u << 9)
#define BL6_BTN_SL             (1u << 10)
#define BL6_BTN_SR             (1u << 11)
#define BL6_MOUSE_SIG_BIT      (1u << 15)
#define BL6_MOUSE_BTN_R        (1u << 8)
#define BL6_MOUSE_BTN_L        (1u << 9)

/* UI glyph indices (95..127), synchronized with tools/gen_flash_font.py */
enum {
    BL6_GLYPH_BOX_H       = 95u,
    BL6_GLYPH_BOX_V       = 96u,
    BL6_GLYPH_BOX_TL      = 97u,
    BL6_GLYPH_BOX_TR      = 98u,
    BL6_GLYPH_BOX_BL      = 99u,
    BL6_GLYPH_BOX_BR      = 100u,
    BL6_GLYPH_BOX_LT      = 101u,
    BL6_GLYPH_BOX_RT      = 102u,
    BL6_GLYPH_BOX_TT      = 103u,
    BL6_GLYPH_BOX_BT      = 104u,
    BL6_GLYPH_BOX_X       = 105u,
    BL6_GLYPH_BOX_DH      = 106u,
    BL6_GLYPH_ARROW_R     = 107u,
    BL6_GLYPH_ARROW_L     = 108u,
    BL6_GLYPH_ARROW_U     = 109u,
    BL6_GLYPH_ARROW_D     = 110u,
    BL6_GLYPH_PROG_MATCH  = 111u,
    BL6_GLYPH_BLOCK_FULL  = 111u,
    BL6_GLYPH_PROG_FILL   = 112u,
    BL6_GLYPH_PROG_EMPTY  = 113u,
    BL6_GLYPH_PROG_HALF   = 114u,
    BL6_GLYPH_BLOCK_UP    = 115u,
    BL6_GLYPH_BLOCK_DN    = 116u,
    BL6_GLYPH_BULLET      = 117u,
    BL6_GLYPH_CHECK       = 118u,
    BL6_GLYPH_STAR        = 119u,
    BL6_GLYPH_BOX_UNCHECK = 120u,
    BL6_GLYPH_BOX_CHECK   = 121u,
    BL6_GLYPH_FOLDER      = 122u,
    BL6_GLYPH_SD_ICON     = 123u,
    BL6_GLYPH_WIFI_1      = 124u,
    BL6_GLYPH_WIFI_2      = 125u,
    BL6_GLYPH_WIFI_3      = 126u,
    BL6_GLYPH_CURSOR      = 127u
};

/* Release reasons passed to io.on_release */
enum {
    BL6_RELEASE_BOOT_APP = 0u,
    BL6_RELEASE_BOOT_SD  = 1u,
    BL6_RELEASE_ERROR    = 2u
};

/* Host protocol state */
typedef enum {
    BL6_STATE_PROBE = 0,
    BL6_STATE_WAIT_TICK,
    BL6_STATE_WAIT_SD_INIT,
    BL6_STATE_WAIT_SD_READ,
    BL6_STATE_WAIT_SD_WRITE,
    BL6_STATE_WAIT_FLASH_PAGE,
    BL6_STATE_WAIT_EEPROM,
    BL6_STATE_WAIT_BOOT_ACK,
    BL6_STATE_WAIT_SPIRAM_WR,
    BL6_STATE_WAIT_SPIRAM_RD,
    BL6_STATE_WAIT_FLASH_SPIRAM,
    BL6_STATE_RELEASED
} UnBoot6State;

/* Bootloader 6 version & UI limits */
#define BL6_VERSION_STR        "BL6 v6.0"

/* High-level host phase */
typedef enum {
    BL6_PHASE_INIT = 0,
    BL6_PHASE_SPIRAM_PROBE,
    BL6_PHASE_SCAN_MBR,
    BL6_PHASE_SCAN_VBR,
    BL6_PHASE_SCAN_ROOT,
    BL6_PHASE_SCAN_DIR_FAT,
    BL6_PHASE_SCAN_UZE_HDR,
    BL6_PHASE_LOAD_THEME_FAT,
    BL6_PHASE_LOAD_THEME_S1,
    BL6_PHASE_LOAD_THEME_S2,
    BL6_PHASE_READ_BOOT_PREF,
    BL6_PHASE_READ_EE_FLAGS,
    BL6_PHASE_REINIT_SD,
    BL6_PHASE_SD_POLL,
    BL6_PHASE_LOAD_ICON,
    BL6_PHASE_LOAD_VIS_META,
    BL6_PHASE_SPIRAM_CACHE_RD,
    BL6_PHASE_SPIRAM_CACHE_WR,
    BL6_PHASE_SYNC_ONLINE,
    BL6_PHASE_NET_CRC_CHECK,
    BL6_PHASE_UI,
    BL6_PHASE_FLASH_ROM,
    BL6_PHASE_SD_WRITE_STREAM,
    BL6_PHASE_NET_FLASH,
    BL6_PHASE_NET_FLASH_COMMIT,
    BL6_PHASE_BJMB_STAGE,
    BL6_PHASE_NET_SD_FAT_READ,
    BL6_PHASE_NET_SD_WRITE_DATA,
    BL6_PHASE_NET_SD_WRITE_FAT,
    BL6_PHASE_NET_SD_DIR_READ,
    BL6_PHASE_NET_SD_DIR_WRITE,
    BL6_PHASE_UNFS_SEEK_FAT,
    BL6_PHASE_UNFS_UNPK,
    BL6_PHASE_UNFS_SUPER,
    BL6_PHASE_UNFS_HDR,
    BL6_PHASE_UNFS_FLASH,
    BL6_PHASE_BOOTING
} UnBoot6Phase;

/* Compact 20-byte ROM index + 15-row lazy .UZE header cache + unlimited paging
 * (auto-enabled on Xtensa ESP8266; testable on host via -DBL6_COMPACT_ROMS=1). */
#if defined(__XTENSA__) && !defined(BL6_COMPACT_ROMS)
#define BL6_COMPACT_ROMS       1
#endif

/* Keep UnBoot6Host core + roms[160] + online[48] <= 11.0 KiB so all three
 * fit 100% inside ESP8266's ~11.8 KiB IRAM heap with zero DRAM spillover! */
#ifndef BL6_MAX_ROMS
#ifdef BL6_COMPACT_ROMS
#define BL6_MAX_ROMS           160u
#else
#define BL6_MAX_ROMS           128u
#endif
#endif
#ifndef BL6_MAX_ONLINE
#ifdef __XTENSA__
#define BL6_MAX_ONLINE         48u
#else
#define BL6_MAX_ONLINE         64u
#endif
#endif
#ifndef BL6_MAX_LIVE
#ifdef __XTENSA__
#define BL6_MAX_LIVE           16u
#else
#define BL6_MAX_LIVE           32u
#endif
#endif
#define BL6_LIST_VISIBLE_ROWS  15u
#define BL6_MAX_FAVS           12u
#define BL6_MAX_DIR_DEPTH      4u
#define BL6_MAX_SD_THEMES      4u

/* Online catalog / updater protocol constants (exact match to uzenet-api & uzenet-roms) */
#define BL6_RUCAT3_MAGIC       "RUCAT3\0\0"
#define BL6_RUCAT3_HEADER_LEN  10u
#define BL6_RUCAT3_RECORD_LEN  64u

/* Live UzeNet players / active rooms feed (RULIV1 via HTTP "live.bin") */
#define BL6_RULIV1_MAGIC       "RULIV1\0\0"
#define BL6_RULIV1_HEADER_LEN  12u
#define BL6_RULIV1_RECORD_LEN  28u

enum {
    BL6_LIVE_STATE_WEB   = 0u,
    BL6_LIVE_STATE_WAIT  = 1u,
    BL6_LIVE_STATE_PLAY  = 2u,
    BL6_LIVE_STATE_RADIO = 3u
};

#define BL6_T5_CMD_CHECK       0x01u
#define BL6_T5_CMD_CATALOG     0x02u
#define BL6_T5_CMD_GET         0x03u
#define BL6_T5_MSG_ENTRY       ((uint8_t)'E')
#define BL6_T5_MSG_LIST_END    ((uint8_t)'L')
#define BL6_T5_MSG_DATA        ((uint8_t)'D')
#define BL6_T5_MSG_DONE        ((uint8_t)'Z')
#define BL6_T5_MSG_WINDOW      ((uint8_t)'W')
#define BL6_T5_MSG_STATUS      ((uint8_t)'S')
#define BL6_T5_MSG_CHECK       ((uint8_t)'C')
#define BL6_T5_CHECK_MISSING   0u
#define BL6_T5_CHECK_CURRENT   1u
#define BL6_T5_CHECK_UPDATE    2u
#define BL6_T5_CHECK_NEWER     3u

/* RUCAT3 record byte 21 (meta): tier + category + CRC kind bits (0 = legacy unpopulated) */
#define BL6_RUCAT_META_VALID   0x80u
#define BL6_RUCAT_META_HDR_CRC 0x08u   /* oe->crc32 holds .UZE header CRC32 (@0x14E), not full-file CRC32 */
#define BL6_RUCAT_META_EXP     0x01u   /* 0 = Official, 1 = WIP/Experimental */
#define BL6_RUCAT_META_CAT_SH  1u
#define BL6_RUCAT_META_CAT_MSK 0x03u   /* 0 = Games, 1 = Apps, 2 = Emulators */

enum {
    BL6_TIER_ALL      = 0u,
    BL6_TIER_OFFICIAL = 1u,
    BL6_TIER_WIP      = 2u,
    BL6_TIER_COUNT    = 3u
};

enum {
    BL6_CAT_ALL       = 0u,
    BL6_CAT_GAMES     = 1u,
    BL6_CAT_APPS      = 2u,
    BL6_CAT_EMUS      = 3u,
    BL6_CAT_COUNT     = 4u
};

/* .UZE header peripheral & hardware hints (0x152 psupport, 0x193 pdefault, 0x194 jamma, 0x19B uart, 0x19C video) */
#define BL6_PERIPH_MOUSE       (1u << 0)
#define BL6_PERIPH_KEYBOARD    (1u << 1)
#define BL6_PERIPH_LIGHTGUN    (1u << 2)
#define BL6_PERIPH_MULTITAP    (1u << 3)
#define BL6_PERIPH_SPIRAM      (1u << 4)
#define BL6_PERIPH_ESP8266     (1u << 5)
#define BL6_PERIPH_ESP8266_AP  (1u << 6)
#define BL6_UART_UZELINK_SUP   0x01u
#define BL6_UART_UZELINK_DEF   0x10u

enum {
    BL6_VIEW_SD       = 0u,
    BL6_VIEW_ONLINE   = 1u,
    BL6_VIEW_SETTINGS = 2u,
    BL6_VIEW_COLORS   = 3u,
    BL6_VIEW_LIVE     = 4u,
    BL6_VIEW_DIAG     = 5u,
    BL6_VIEW_WIFI     = 6u,
    BL6_VIEW_ROM_INFO = 7u
};

enum {
    BL6_FILTER_ALL   = 0u,
    BL6_FILTER_FAV   = 1u,
    BL6_FILTER_UPD   = 2u,
    BL6_FILTER_MOUSE = 3u,
    BL6_FILTER_KBD   = 4u,
    BL6_FILTER_RAM   = 5u,
    BL6_FILTER_NET   = 6u,
    BL6_FILTER_OTHER = 7u,
    BL6_FILTER_COUNT = 8u
};

enum {
    BL6_SFX_MODE_OFF   = 0u,
    BL6_SFX_MODE_SFX   = 1u
};

enum {
    BL6_THEME_DEFAULT    = 0u, /* Auto-loaded UZENET.UZE if present, else UzeNet Blue */
    BL6_THEME_BLUE       = 1u, /* UzeNet Blue */
    BL6_THEME_BOOTLOADER = 2u, /* CUEX Bootloader (warm copper/mahogany) */
    BL6_THEME_CHILL      = 3u, /* CUEX Chill (slate-teal / ocean) */
    BL6_THEME_RAVE       = 4u, /* CUEX Rave (deep violet / neon magenta) */
    BL6_THEME_SNOW       = 5u, /* CUEX Snow (light frosted ice) */
    BL6_THEME_D3THADD3R  = 6u, /* CUEX D3thAdd3r (black / crimson red) */
    BL6_THEME_CRT_AMBER  = 7u, /* CUEX CRT Amber */
    BL6_THEME_UZEBOX     = 8u, /* CUEX Uzebox Classic (crimson / gold) */
    BL6_THEME_NEUTRAL    = 9u, /* CUEX Neutral (studio charcoal) */
    BL6_THEME_CUSTOM     = 10u,/* User RGB332 custom colors */
    BL6_THEME_COUNT      = 11u
};

#define BL6_SETTINGS_COUNT     15u
#define BL6_SETTINGS_VISIBLE   15u
#define BL6_LAN_PUSH_PORT      6060u

/* Optional host system telemetry & zero-reboot actions (ESP8266 un_sys_ctl.inc) */
enum {
    BL6_SYS_ACT_LINK_TEST   = 1u,
    BL6_SYS_ACT_CRASH_CLEAR = 2u,
    BL6_SYS_ACT_ROOM_TOGGLE = 3u,
    BL6_SYS_ACT_WIFI_JOIN   = 4u
};

typedef struct {
    uint8_t  wifi_connected;
    int8_t   rssi;             /* dBm (e.g. -58), 0 if disconnected */
    uint32_t ip4;              /* IPv4 in network byte order */
    uint32_t fw_build;         /* UN_BUILD_ID */
    uint8_t  time_valid;       /* 1 if NTP/cached clock is valid */
    uint8_t  hour;             /* 0..23 local time */
    uint8_t  minute;           /* 0..59 */
    uint8_t  pki_mask;         /* bit0=CA, bit1=cert, bit2=key valid */
    uint8_t  pki_checked;      /* 1 if PKI partitions inspected */
    uint8_t  crash_present;    /* 1 if RTC un_crash record valid */
    uint8_t  reset_reason;     /* esp_reset_reason() */
    uint8_t  softap_room;      /* 0=OFF, 1=HOST, 2=JOIN, 3=AUTO */
    char     ssid[33];
    char     crash_summary[28];
} UnBoot6SysInfo;

/* Persistent delta-flash digest (optional caller-owned across AVR resets) */
typedef struct {
    uint8_t  valid_bits[BL6_MAX_FLASH_PAGES / 8u]; /* 30 B: 1 bit per 256B page */
    uint16_t page_crc[BL6_MAX_FLASH_PAGES];        /* 480 B: CRC16/XMODEM per page */
} UnBoot6DeltaCache;

/* Persistent user preferences (stored in ESP8266 NVS or CUzeBox-EX prefs file) */
#define BL6_PREFS_MAGIC        0x364C4255u /* "UBL6" */
#define BL6_PREFS_VERSION      3u

typedef struct {
    uint32_t magic;
    uint8_t  version;
    uint8_t  theme_preset;
    uint8_t  sfx_mode;          /* BL6_SFX_MODE_* */
    uint8_t  auto_update;
    uint8_t  auto_flash_single;
    uint8_t  custom_fg;         /* RGB332 custom text color */
    uint8_t  custom_bg;         /* RGB332 custom background color */
    uint8_t  custom_accent;     /* RGB332 custom header/highlight color */
    uint8_t  fav_count;
    char     favs[BL6_MAX_FAVS][13];
    /* v2 additions (backward-compatible with v1 blobs) */
    uint8_t  lan_push;          /* 0 = OFF (default), 1 = listen on LAN TCP :6060 */
    uint8_t  return_sticky;     /* 0 = one-shot return_rom, 1 = sticky shell return */
    char     return_rom[13];    /* Optional 8.3 SD ROM to auto-boot on next reset (e.g. "UNOS.UZE") */
    /* v3 additions (backward-compatible with v1/v2 blobs) */
    uint8_t  hide_presence;     /* 0 = SHOW (default ON), 1 = HIDE online presence */
} UnBoot6Prefs;

typedef struct {
    uint32_t size;              /* Total bytes in incoming LAN push */
    uint32_t crc32;             /* Optional IEEE CRC32 (0 = skip check) */
    uint8_t  no_boot;           /* 0 = auto-boot after save/flash; 1 = save/stage only & stay in BL6 */
    uint8_t  is_bl_update;      /* 1 = POST /bl: 4 KiB AVR bootloader image -> SPI RAM BJMB @ 0x1A000 */
    char     save_name[13];     /* Empty = direct flash; non-empty = save to SD root */
    char     title[29];         /* Optional display title */
} UnBoot6LanReq;

typedef struct {
    char     name[13];          /* 8.3 filename (e.g. "NEON.THM" or "UZENET.UZE") */
    uint32_t cluster;
    uint8_t  is_uze;            /* 1 = UZENET.UZE (offset 0xF200), 0 = 1024B raw .THM */
} UnBoot6SdTheme;

enum {
    BL6_NET_SRC_NONE    = 0u,
    BL6_NET_SRC_RUCAT3  = 1u,
    BL6_NET_SRC_TUNNEL5 = 2u
};

#define BL6_LOCAL_IDX_OTHER_PAGE 0xFEu

#ifdef BL6_COMPACT_ROMS
#define BL6_RF_DIR             (1u << 0)
#define BL6_RF_FAV             (1u << 1)
#define BL6_RF_UPD             (1u << 2)

typedef struct {
    uint32_t cluster;      /* First cluster on SD */
    uint32_t file_size;    /* Directory entry size on SD */
    uint8_t  fn83[11];     /* Raw FAT 8.3 name (11 space-padded uppercase bytes) */
    uint8_t  flags;        /* BL6_RF_DIR | BL6_RF_FAV | BL6_RF_UPD */
} UnBoot6RomEntry;         /* 20 B exact: 192 entries = 3,840 B */

typedef struct {
    uint32_t cluster;      /* 0 = empty slot */
    uint8_t  prog_kb;      /* Rounded KiB from .UZE header (0 = estimate from file_size) */
    uint8_t  has_icon;     /* 1 if 16x16 RGB332 icon at 0x4E is non-blank */
    uint8_t  psupport;     /* .UZE header 0x152 supported peripherals bitmask */
    uint8_t  pdefault;     /* .UZE header 0x193 recommended peripherals bitmask */
    char     name[32];     /* Null-terminated .UZE title (40 B exact x 15 = 600 B) */
} UnBoot6VisMeta;
#else
typedef struct {
    uint32_t cluster;      /* First cluster on SD */
    uint32_t prog_size;    /* Executable size in bytes from .uze header */
    uint32_t file_size;    /* Directory entry size on SD */
    uint32_t hdr_crc32;    /* .UZE header CRC32 @ offset 0x14E (0 if absent) */
    uint32_t dir_lba;      /* LBA of root directory sector holding this entry */
    uint16_t year;
    uint8_t  dir_slot;     /* Entry index 0..15 inside dir_lba */
    uint8_t  has_icon;
    uint8_t  is_dir;       /* 1 if SD subdirectory or ".." */
    uint8_t  is_fav;       /* 1 if starred favorite */
    uint8_t  online_idx;   /* Index into online[] or 0xFF if unmatched */
    uint8_t  update_avail; /* 1 if newer/different build exists online */
    uint8_t  psupport;     /* .UZE header 0x152 supported peripherals bitmask */
    uint8_t  pdefault;     /* .UZE header 0x193 recommended/default peripherals bitmask */
    char     name[33];     /* Null-terminated title from .uze header or 8.3 name */
    char     filename[13]; /* 8.3 filename on SD (e.g. "RADIO.UZE") */
    char     author[21];   /* Null-terminated author */
} UnBoot6RomEntry;
#endif

typedef struct {
    uint32_t build;
    uint32_t crc32;
    uint32_t size;
#ifndef __XTENSA__
    uint8_t  flags;
    uint8_t  source;       /* BL6_NET_SRC_RUCAT3 or BL6_NET_SRC_TUNNEL5 */
#endif
    uint8_t  local_idx;    /* Index into roms[] or 0xFF if not installed on SD */
    uint8_t  update_avail; /* 1 if installed on SD but outdated */
    uint8_t  meta;         /* RUCAT3 r[21]: bit7=valid, bit0=WIP, bits1..2=cat */
    char     id[9];        /* 8-byte Room ROM ID + NUL */
    char     filename[13]; /* 8.3 destination filename + NUL */
#ifdef __XTENSA__
    char     title[27];    /* 26-char title + NUL (64 B exact -> slli 6 on Xtensa) */
#else
    char     title[41];    /* Display title + NUL (auto-scrolls when >25 cols) */
#endif
} UnBoot6OnlineEntry;

typedef struct {
    char     name[16];     /* Display name + NUL */
    char     rom_id[9];    /* 8-byte Room ROM ID + NUL (empty if web/idle) */
    uint8_t  state;        /* BL6_LIVE_STATE_* */
    uint8_t  players;      /* Active players in room/game */
    uint8_t  slots;        /* Room slot capacity (0 if solo/web) */
} UnBoot6LiveEntry;

typedef struct {
    /* Transmit bytes to AVR UART */
    void (*tx)(void *ctx, const uint8_t *data, size_t len);
    /* Drain UART TX and switch baud rate */
    void (*set_baud)(void *ctx, uint32_t baud);
    /* Called after AVR ACKs BOOT_APP/BOOT_SD; host may free UnBoot6Host */
    void (*on_release)(void *ctx, uint8_t reason);
    /* Optional: provide 256-byte flash pages for direct OP_FLASH_PAGE flashing */
    size_t (*rom_read)(void *ctx, uint32_t offset, uint8_t *dst, size_t len);
    /* Optional: stream 15.18 kHz 8-bit unsigned PCM samples (0x80 = silence) */
    size_t (*audio_fill)(void *ctx, uint8_t *dst, size_t max_samples);
    /* Optional: RUCAT3 HTTPS range fetch ("catalog.rum" or "NAME.EXT"); returns bytes read, <0 err */
    int (*http_get_range)(void *ctx, const char *path, uint32_t offset,
                          uint8_t *dst, size_t len, uint32_t *out_total);
    /* Optional: UzeNet Room Tunnel 5 (uzenet-roms) binary send/recv */
    int (*tunnel5_send)(void *ctx, const uint8_t *payload, size_t len);
    int (*tunnel5_recv)(void *ctx, uint8_t *dst, size_t cap);
    /* Optional: persistent user preferences (ESP8266 NVS / CUzeBox-EX prefs file) */
    bool (*load_prefs)(void *ctx, UnBoot6Prefs *out);
    bool (*save_prefs)(void *ctx, const UnBoot6Prefs *in);
    /* Optional: LAN Dev Push (TCP :6060 GET /s, POST /p & POST /p?f=NAME.UZE) */
    bool (*lan_poll)(void *ctx, UnBoot6LanReq *out_req);
    int  (*lan_read)(void *ctx, uint32_t offset, uint8_t *dst, size_t len);
    void (*lan_finish)(void *ctx, bool ok, uint16_t pages_written,
                       uint16_t pages_unchanged, const char *err_msg);
    /* Optional: enable hardware PA7 VBlank flow-pause gating on UART TX (upgrades 99.4k -> 1.79M) */
    void (*set_pa7_gate)(void *ctx, bool enabled);
    /* Optional: live system telemetry & zero-reboot admin actions */
    bool (*get_sys_info)(void *ctx, bool check_pki, UnBoot6SysInfo *out);
    bool (*run_sys_action)(void *ctx, uint8_t action, const char *arg1, const char *arg2,
                           char *out_msg, size_t cap);
    /* Optional: 2/4 MiB UZFC upper-flash ROM cache for instant [ONLINE] relaunch */
    bool (*cache_lookup)(void *ctx, const uint8_t tag[8], uint32_t crc32, uint32_t size);
    int  (*cache_read)(void *ctx, uint32_t offset, uint8_t *dst, size_t len);
    bool (*cache_begin)(void *ctx, const uint8_t tag[8], uint32_t size);
    bool (*cache_write)(void *ctx, uint32_t offset, const uint8_t *src, size_t len);
    bool (*cache_commit)(void *ctx, uint32_t crc32);
    /* Optional: persistent delta-flash page CRC16 cache (survives AVR resets) */
    UnBoot6DeltaCache *delta_cache;
    /* Optional: terse diagnostic event logger (e.g. ESP8266 :6060 /log ring) */
    void (*log_event)(void *ctx, const char *msg);
    void *ctx;
} UnBoot6Io;

typedef struct {
    UnBoot6Io    io;
    UnBoot6State state;
    UnBoot6Phase phase;
    uint8_t      baud_cfg;
    uint8_t      pa7_flow_active; /* 1 after OP_SET_BAUD upgraded link to 1.79M w/ PA7 gate */
    uint8_t      wifi_bars;     /* 0..3 for status bar */

    /* Handshake / RX parser */
    uint8_t      probe_pos;
    uint8_t      rx_buf[516];   /* Max reply: [B6][rc][512B][crc16] = 516 bytes */
    uint16_t     rx_len;
    uint16_t     rx_need;

    /* Latest AVR TICK input & audio state */
    uint8_t      avr_flags;
    uint16_t     joy_cur;
    uint16_t     joy_prev;
    uint16_t     ext_cur;
    int16_t      mouse_x;       /* 0..227 px (38*6) */
    int16_t      mouse_y;       /* 0..183 px (23*8) */
    uint8_t      mouse_active;
    uint8_t      mouse_absent_ticks; /* Debounce frames without BL6_MOUSE_SIG_BIT */
    uint8_t      audio_rd_pair; /* Latest AVR OCR0B ring read cursor (0..255 pairs) */
    uint8_t      audio_wr_pair; /* Shadow of ui_ctrl[6] ring write cursor (0..255 pairs) */
    uint32_t     audio_phase;   /* 16.16 fixed-point synth phase */
    uint32_t     audio_step;    /* 16.16 phase step per sample */
    uint16_t     audio_rem;     /* Remaining built-in SFX samples */
    uint16_t     audio_total;   /* Initial SFX duration for envelope decay */
    uint8_t      audio_sfx_kind;
    uint8_t      boot_sfx_played;
    uint16_t     audio_tx_bytes;/* Wire bytes sent by flush_audio_stream this tick */

    /* FAT16 / FAT32 geometry & subdirectory navigation discovered via OP_SD_READ */
    uint8_t      sd_ok;
    uint8_t      sd_flags;
    uint8_t      is_fat32;
    uint8_t      sec_per_clus;
    uint32_t     part_lba;
    uint32_t     fat_lba;
    uint32_t     root_lba;      /* FAT16 root start LBA */
    uint32_t     root_sectors;  /* FAT16 root sector count */
    uint32_t     root_clus;     /* FAT32 root cluster */
    uint32_t     data_lba;
    uint32_t     cur_dir_clus;  /* 0 = FAT16 root, >= 2 = FAT32 root or subdir */
    uint32_t     scan_dir_clus; /* Current cluster while walking multi-cluster dir */
    uint32_t     dir_stack[BL6_MAX_DIR_DEPTH];
    uint8_t      dir_depth;
    char         cur_dir_name[13];
    uint32_t     scan_lba;
    uint16_t     scan_sec_idx;
    /* Mutually exclusive 528 B 4-byte-aligned sector / TX RLE / JSON work buffer */
    union {
        uint32_t align_u32;
        uint8_t  scan_dir_sec[512];
        uint8_t  net_dl_buf[512];
        uint8_t  sd_inst_dir_buf[512];
        uint8_t  tx_scratch[528];
    } sec_u;
    uint8_t      scan_entry_idx;
    uint8_t      sd_retry_ticks;
    uint8_t      sd_init_retry;
    uint8_t      initial_scan_done;

    /* Cached SD ROM catalog & active selection details */
#ifdef __XTENSA__
    UnBoot6RomEntry   *roms;
#else
    UnBoot6RomEntry    roms[BL6_MAX_ROMS];
#endif
    uint8_t            max_roms;
    uint8_t            rom_count;
    uint8_t            sel_idx;
    uint8_t            scroll_top;
    uint8_t            sd_filter;      /* BL6_FILTER_* */
    uint8_t            icon_loaded_idx;
    char               sel_desc1[33];  /* 2-line .UZE description (0x153..0x172) */
    char               sel_desc2[33];  /* 2-line .UZE description (0x173..0x192) */
#ifdef BL6_COMPACT_ROMS
    uint16_t           sel_year;       /* Selected ROM .UZE year (loaded on demand) */
    char               sel_author[21]; /* Selected ROM .UZE author (loaded on demand) */
    uint16_t           sd_page_start;  /* Global index of roms[0] in current directory */
    uint16_t           sd_total_roms;  /* Total dir + .UZE entries discovered in current dir */
    uint16_t           sd_scan_seen;   /* Running entry counter during directory scan */
    uint8_t            sd_page_select_end;    /* 1 = land on last row after page-up scan */
    uint8_t            net_reconcile_pending; /* 1 = run FAT-only root sweep for [NET] OK/UPD */
    uint8_t            net_reconcile_active;  /* 1 = BL6_PHASE_SCAN_ROOT/DIR_FAT in reconcile mode */
    uint32_t           vis_load_clus;  /* Cluster currently being fetched by LOAD_VIS_META */
    UnBoot6VisMeta     vis_meta[BL6_LIST_VISIBLE_ROWS];
#endif
    uint8_t            sel_jamma;      /* .UZE header 0x194 JAMMA rotation/flip */
    uint8_t            sel_spiram_banks;/* .UZE header 0x199 SPI RAM 64K bank count */
    uint8_t            sel_uart;       /* .UZE header 0x19B UzeLink support/default */
    uint8_t            sel_video;      /* .UZE header 0x19C video hints */
    uint32_t           sel_dep_len;    /* .UZE header 0x195..0x198 extra data length */
    uint8_t            nav_hold_ticks; /* D-pad hold-to-repeat counter */
    uint16_t           nav_hold_mask;
    uint8_t            boot_pref_val; /* Cached AVR EEPROM[0x16] */
    uint8_t            boot_pref_dirty;
    uint8_t            ee_flags;      /* Cached decoded AVR EEPROM[0x17] low nibble (0 if unset) */
    uint8_t            ee_flags_op;   /* 0=0x16, 1=0x17 write, 2=0x17 write + reinit SD */
    uint8_t            pending_boot_reason;
    uint32_t           pending_boot_cluster;

    /* Online ROM catalog & auto-update state (RUCAT3 HTTPS + Tunnel 5) */
#ifdef __XTENSA__
    UnBoot6OnlineEntry *online;
#else
    UnBoot6OnlineEntry online[BL6_MAX_ONLINE];
#endif
    uint8_t            max_online;
    uint8_t            online_count;
    uint8_t            online_sel_idx;
    uint8_t            online_scroll_top;
    uint8_t            online_source;     /* BL6_NET_SRC_* */
    uint8_t            online_synced;
    uint8_t            online_has_meta;   /* 1 if RUCAT3 r[21] tier/category metadata present */
    uint8_t            online_tier_filter;/* BL6_TIER_* */
    uint8_t            online_cat_filter; /* BL6_CAT_* */
    uint8_t            net_crc_idx;       /* Background .UZE header CRC32 reconcile cursor */
    uint8_t            net_crc_check_idx; /* Active online[] index in BL6_PHASE_NET_CRC_CHECK */
    uint8_t            net_crc_boot_idx;  /* 0xFF=none; else launch online[idx] after CRC check */
    uint8_t            net_dl_from_cache; /* 1 when streaming [ONLINE] ROM from UZFC cache */
    uint8_t            net_dl_cache_wr;   /* 1 when mirroring HTTP ROM into UZFC cache */
    uint8_t            view_mode;         /* BL6_VIEW_* */
    uint16_t           marquee_key;       /* (view_mode<<8)|sel_idx for selected-row auto-scroll */
    uint8_t            marquee_ticks;     /* Frame timer for smooth CRT marquee */
    uint8_t            marquee_off;       /* Current character scroll offset on selected row */

    /* Live UzeNet players & active rooms (RULIV1 via HTTP "live.bin") */
#ifdef __XTENSA__
    UnBoot6LiveEntry  *live;      /* Lazily allocated on [LIVE] sync (saves 444 B DRAM) */
#else
    UnBoot6LiveEntry   live[BL6_MAX_LIVE];
#endif
    uint16_t           live_total;
    uint8_t            live_count;
    uint8_t            live_sel_idx;
    uint8_t            live_scroll_top;
    uint8_t            live_synced;
    uint16_t           live_refresh_ticks;
    uint8_t            auto_update;       /* 1 = auto-update outdated ROMs on launch */
    uint8_t            t5_catalog_active;
    uint8_t            t5_poll_ticks;
    uint8_t            http_cat_pending;  /* 1 while non-blocking async HTTPS catalog sync runs */
    uint8_t            http_live_pending; /* 1 while non-blocking async live.bin sync runs */
    uint8_t            http_live_quiet;   /* 1 to suppress status toast on async live completion */
    uint8_t            net_dl_idx;        /* Index into online[] being downloaded */
    uint8_t            net_dl_to_sd;      /* 0 = direct flash, 1 = save/update SD */
    uint8_t            net_dl_auto_boot;  /* 1 = boot after SD save */
    uint8_t            net_dl_page_half;  /* 0 or 1 within 512 B sector for OP_FLASH_PAGE */
    uint8_t            net_dl_ok;         /* 1 on last completed download */
    uint8_t            net_dl_err;        /* 1 on last failed download */
    uint32_t           net_dl_offset;
    uint32_t           net_dl_total;
    uint32_t           net_dl_crc;
    uint32_t           net_dl_prog_size;
    uint16_t           net_dl_buf_fill;
    uint8_t            net_t5_win_active;
    uint32_t           net_t5_win_end;

    /* Streaming FAT16/FAT32 writer state for SD install/update via OP_SD_WRITE */
    uint8_t            num_fats;
    uint32_t           fat_sz_sectors;
    uint32_t           fat_cur_lba;
    uint32_t           sd_inst_first_clus;
    uint32_t           sd_inst_cur_clus;
    uint32_t           sd_inst_prev_clus;
    uint32_t           sd_inst_fat_sec;      /* FAT sector index currently in fat_sec_buf */
    uint32_t           sd_inst_fat_scan_sec; /* Next FAT sector index to scan for free clusters */
    uint16_t           sd_inst_fat_scan_ent; /* Next entry index inside sd_inst_fat_scan_sec */
    uint32_t           sd_inst_dir_clus;     /* Current FAT32 root cluster while scanning dir */
    uint16_t           sd_inst_dir_sec_idx;  /* Sector index within FAT16 root or FAT32 cluster */
    uint32_t           sd_inst_dir_lba;
    uint32_t           sd_inst_free_lba;     /* First deleted (0xE5) root dir sector seen */
    uint32_t           sd_inst_last_lba;     /* Last data LBA written (for CRC/SPI retry) */
    uint32_t           sd_inst_old_clus;     /* Replaced file's old cluster chain (freed after dir commit) */
    uint32_t           sd_inst_run_lba;      /* Next LBA in current contiguous allocated cluster run */
    uint32_t           sd_inst_run_end_clus; /* Final cluster of current contiguous allocated run */
    uint16_t           sd_inst_run_rem;      /* Remaining sectors in current contiguous allocated run */
    uint8_t            sd_inst_burst_left;   /* Remaining ACKs in currently-open CMD25 OP_SD_WRITE burst */
    uint8_t            sd_inst_burst_abort;  /* 1 = sent bad-CRC block to close open CMD25 before abort */
    uint8_t            sd_inst_dir_slot;
    uint8_t            sd_inst_free_slot;    /* First deleted (0xE5) slot in sd_inst_free_lba (0xFF=none) */
    uint8_t            sd_inst_sec_in_clus;
    uint8_t            sd_inst_fat_loaded;   /* 1 when fat_sec_buf holds sd_inst_fat_sec */
    uint8_t            sd_inst_fat_dirty;    /* 1 when fat_sec_buf has uncommitted writes */
    uint8_t            sd_inst_fat_copy;     /* 0 = FAT1, 1 = FAT2 during multi-FAT flush */
    uint8_t            sd_inst_fat_op;       /* Current FAT read action */
    uint8_t            sd_inst_fat_after;    /* Action after FAT flush completes */
    uint8_t            sd_write_retries;
    uint8_t            sd_read_retries;
    uint8_t           *sd_prefetch_buf;      /* Optional 512 B next-sector buffer overlapped with SD writes */
    uint16_t           sd_prefetch_len;      /* Prefetched bytes ready for next net_dl_offset (0 = empty) */
    uint8_t            sd_prefetch_err;      /* 1 if prefetched fetch hit error/EOF */
    uint16_t           sd_retry_total;       /* Cumulative sector write retries for telemetry */

    /* Direct OP_FLASH_PAGE streaming state */
    uint16_t     flash_total_pages;
    uint16_t     flash_cur_page;
    uint16_t     flash_written;
    uint16_t     flash_unchanged;
    uint8_t      flash_err;
    uint8_t      flash_retries;

    /* Direct OP_SD_WRITE streaming state (for installers / tests) */
    const uint8_t *sdw_data;
    uint32_t     sdw_lba;
    uint8_t      sdw_remaining;
    uint8_t      sdw_status;
    uint8_t      sdw_done;

    /* Display shadow, 6x8 RAM font, UZENET.UZE 1:1 theme & Settings state */
#ifdef __XTENSA__
    uint8_t     *ram_font;      /* Lazily allocated 1024 B only for SD .THM / UZENET.UZE fonts */
#else
    uint8_t      ram_font[BL6_RAM_FONT_SIZE];
#endif
    uint8_t      pal_fg[16];
    uint8_t      pal_bg[16];
    uint8_t      linecol[192];
    uint8_t      vram[BL6_VRAM_SIZE];
    /* Mutually exclusive 512 B icon vs FAT write sector buffer (saves 512 B DRAM) */
    union {
        struct {
            uint8_t icon_buf[256];
            uint8_t icon_raw[256];
        } icons;
        uint8_t fat_sec_buf[512];
    } icon_u;
    uint8_t      cur_buf[BL6_CUR_BUF_SIZE];
    uint8_t      ui_ctrl[16];
    uint8_t      theme_sent;
    uint8_t      theme_send_step;
    uint8_t      font_dirty;
    uint8_t      font_send_page;
    uint8_t      font_loaded;    /* 1 after initial default or custom font upload queued */
    uint8_t      font_is_custom; /* 1 when ram_font holds SD UZENET.UZE/.THM glyphs */
    uint8_t      vram_dirty;
    uint8_t      vram_send_row;
    uint32_t     vram_row_valid;
    uint16_t     vram_row_hash[BL6_ROWS];
    uint8_t      icon_dirty;
    uint8_t      icon_send_part;
    uint8_t      icon_dwell_ticks;
    uint8_t      icon_cur_overlap;
    uint8_t      cur_dirty;
    uint8_t      cur_send_part;
    uint8_t      ctrl_dirty;
    uint8_t      theme_preset;
    uint8_t      sd_theme_found;
    uint32_t     sd_theme_cluster;
    uint32_t     sd_theme_cur_clus;
    uint16_t     sd_theme_sec_rem;
    uint32_t     sd_theme_fat_lba;
    uint32_t     sd_theme_s1_lba;
    uint32_t     sd_theme_s2_lba;
    UnBoot6SdTheme sd_themes[BL6_MAX_SD_THEMES];
    uint8_t      sd_theme_count;
    uint8_t      sd_theme_active;    /* Active index in sd_themes[] when theme_preset==0 */
    uint8_t      sfx_enabled;        /* Legacy alias: nonzero iff sfx_mode != OFF */
    uint8_t      sfx_mode;           /* BL6_SFX_MODE_* (OFF / SFX / MUSIC) */
    uint8_t      auto_flash_single;  /* BL5 single-ROM auto-flash toggle */
    uint8_t      custom_fg;          /* RGB332 custom text color */
    uint8_t      custom_bg;          /* RGB332 custom background color */
    uint8_t      custom_accent;      /* RGB332 custom accent/highlight color */
    uint8_t      color_sel;          /* 0..8 inside BL6_VIEW_COLORS */
    uint8_t      fav_count;
    char         favs[BL6_MAX_FAVS][13];
    uint8_t      settings_sel;
    uint8_t      settings_scroll;
    uint8_t      prev_view_mode;
    uint8_t      kb_scan;
    uint8_t      kb_up;
    uint8_t      kb_ext;
    uint8_t      kb_pause;
    uint8_t      kb_shift;
    /* Live system telemetry + Wi-Fi quick-join OSK state */
    UnBoot6SysInfo sys_info;
    uint8_t      sys_info_valid;
    uint8_t      sys_poll_ticks;
    uint8_t      wifi_field;         /* 0=SSID, 1=PASS, 2=CONNECT */
    uint8_t      wifi_char_idx;      /* OSK joypad character cursor */
    char         wifi_ssid[33];
    char         wifi_pass[33];
    /* Return-to-ROM (AT+UNRETURN), Presence Privacy, AT+UNBOOT & U:/ UNOSFS state */
    uint8_t      lan_push;
    uint8_t      hide_presence;      /* 0 = SHOW (default), 1 = HIDE */
    uint8_t      return_sticky;
    uint8_t      return_ram_only;    /* 1 = transient RAM-only return (0 NVS flash writes) */
    char         return_rom[13];
    uint32_t     return_boot_cluster;
    char         pending_boot_target[24]; /* RAM-only AT+UNBOOT target (ROM, ID, or "@U:/NAME.UZE") */
    uint32_t     unfs_img_cluster;   /* Optional SD:/UNOSFS.IMG root cluster */
    uint32_t     unfs_cont_clus;     /* Active container first cluster (UNOSFS.IMG or UNOS.UZE) */
    uint32_t     unfs_cur_clus;      /* Current FAT cluster while seeking/streaming UNOSFS */
    uint16_t     unfs_sec_in_clus;   /* Sector offset within unfs_cur_clus */
    uint16_t     unfs_skip_secs;     /* Remaining sectors to skip during FAT seek */
    uint16_t     unfs_base_sec;      /* Sector offset of UNOSFS Block 0 inside container */
    uint8_t      unfs_super_sec;     /* 0..3 sector index inside Block 0 scan */
    uint8_t      unfs_next_phase;    /* Phase to enter when FAT seek completes */
    uint8_t      unfs_page_half;     /* 0 or 1 within 512 B sector for OP_FLASH_PAGE */
    uint32_t     unfs_file_size;     /* Matched .UZE size in bytes inside U:/ */
    char         unfs_target[13];    /* Target 8.3 filename inside U:/ */
    char         lan_ip[16];
    uint8_t      lan_dl_active;
    char         lan_filename[13];
    uint32_t     lan_crc32;
    /* 128 KiB SPI RAM RPC state (probe, atomic flash, warm-boot cache, BJMB) */
    uint8_t      spiram_ok;        /* 1 after non-destructive 128 KiB SPI RAM probe passes */
    uint8_t      spiram_probed;    /* 1 once startup probe ran */
    uint8_t      sp_probe_step;    /* 0..8 startup probe + BJMB result read step */
    uint8_t      sp_probe_b0;      /* Saved byte @ 0x0FEFF */
    uint8_t      sp_probe_b1;      /* Saved byte @ 0x1FEFF */
    uint8_t      sp_probe_pass;    /* 1 if Bank 0 + Bank 1 verified distinct */
    uint8_t      sp_cache_op;      /* 0=vis_meta lookup, 1=sel_icon lookup */
    uint8_t      sp_wr_retries;
    uint8_t      bjmb_status;      /* 0=none, 1=BJOK, 2=BJER, 3=staged */
    uint16_t     sp_rd_len;        /* Expected data bytes in BL6_STATE_WAIT_SPIRAM_RD (1..512) */
    uint16_t     sd_vbr_fp16;      /* 16-bit SD VBR CRC16 for O(1) SPI RAM cache invalidation */
    uint32_t     sel_sp_icon_addr; /* SPI RAM addr of selected ROM's 256 B icon (0 = none) */
    uint32_t     sp_wr_addr;       /* Pending SPI RAM write address (retry/cache fill) */
    uint16_t     sp_wr_len;        /* Pending SPI RAM write len */
    uint16_t     sp_cache_hits;    /* Warm-boot SPI RAM cache hits */
    uint16_t     sp_cache_misses;  /* SD .UZE header reads populated into SPI RAM cache */
#ifdef BL6_COMPACT_ROMS
    uint8_t      ntbl_known[20];   /* 160-bit mask: ROM index verified present in SPI RAM Name Table */
    uint8_t      ntbl_warm_idx;    /* Background Name Table scan/pre-warm cursor (0..rom_count) */
    uint8_t      ntbl_scan_done;   /* 1 once initial SPI RAM Name Table scan completed */
    uint8_t      ntbl_wr_idx;      /* Pending 32 B Name Table write index (0xFF = none) */
    uint8_t      ntbl_rd_base;     /* Starting ROM index of in-flight batch Name Table read */
    uint8_t      ntbl_rd_cnt;      /* Count (1..16) of in-flight batch Name Table read */
    uint8_t      ntbl_idle_ticks;  /* Idle frame counter before background off-screen SD pre-warm */
    uint8_t      ntbl_prewarm_active; /* 1 when current SD read is off-screen background pre-warm */
#endif
    uint8_t      lan_ctl_ticks;    /* >0 while remote LAN control overlay ("LAN CONTROL") is active */
    /* Opt-in LAN remote input injection (active only when lan_push=1) */
    uint16_t     inj_joy_mask;
    uint8_t      inj_mouse;
    uint8_t      inj_mx;
    uint8_t      inj_my;
    uint8_t      inj_kb_scan;
    uint8_t      inj_frames;
    char         status_msg[46];
} UnBoot6Host;

/* CRC-16/XMODEM (poly=0x1021, init=0x0000), bit-exact with AVR SD_CRC16_Byte */
uint16_t un_boot6_crc16(uint16_t crc, const uint8_t *data, size_t len);

/* IEEE 802.3 CRC-32 (poly=0xEDB88320), bit-exact with zlib.crc32 and uzenet-roms */
uint32_t un_boot6_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

/* Parse a RUCAT3 binary catalog buffer into h->online[]; returns parsed count or <0 on invalid header */
int un_boot6_parse_rucat3(UnBoot6Host *h, const uint8_t *buf, size_t len);

/* Parse a RULIV1 binary live-players payload into h->live[]; returns parsed count or <0 on invalid header */
int un_boot6_parse_ruliv1(UnBoot6Host *h, const uint8_t *buf, size_t len);

/* Sync live UzeNet players from HTTP "live.bin" (RULIV1) */
bool un_boot6_sync_live(UnBoot6Host *h);

/* Encode a 25-byte Room Tunnel 5 CMD_GET request (matching uzenet_roms_encode_get) */
size_t un_boot6_t5_encode_get(uint8_t out[25], const char id[8], uint32_t build,
                              uint32_t offset, uint32_t window, uint32_t rate);

/* Encode a 13-byte Room Tunnel 5 CMD_CHECK request */
size_t un_boot6_t5_encode_check(uint8_t out[13], const char id[8], uint32_t build);

/* Trigger online catalog sync (Tunnel 5 if available, else RUCAT3 HTTPS) */
bool un_boot6_sync_online(UnBoot6Host *h);

/* Start downloading online[online_idx]: to_sd=false -> direct OP_FLASH_PAGE + boot;
 * to_sd=true -> save/update on SD via OP_SD_WRITE (optional auto_boot via OP_BOOT_SD). */
bool un_boot6_start_online_download(UnBoot6Host *h, uint8_t online_idx,
                                    bool to_sd, bool auto_boot);

/* Encode src[len] into BL6-RPC OP_MEM_RLE byte stream; returns encoded length or 0 if dst_cap too small */
size_t un_boot6_rle_encode(const uint8_t *src, size_t len, uint8_t *dst, size_t dst_cap);

/* Decode BL6-RPC OP_MEM_RLE stream (utility/self-test); returns decoded bytes */
size_t un_boot6_rle_decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

/* Initialize host context (zero-initializes, sets baud_cfg and IO callbacks) */
void un_boot6_init(UnBoot6Host *h, const UnBoot6Io *io, uint8_t baud_cfg);

#ifdef __XTENSA__
/* Attach separately allocated catalog arrays on heap-constrained Xtensa targets */
void un_boot6_set_storage(UnBoot6Host *h, UnBoot6RomEntry *roms, uint8_t max_roms,
                          UnBoot6OnlineEntry *online, uint8_t max_online);
#endif

/* Feed bytes received from AVR UART into the BL6 host state machine */
void un_boot6_feed(UnBoot6Host *h, const uint8_t *data, size_t len);

/* Start direct 60 KiB ROM flashing via OP_FLASH_PAGE using io.rom_read (prog_size <= 61440) */
bool un_boot6_start_flash_rom(UnBoot6Host *h, uint32_t prog_size);

/* Queue a verified multi-sector SD write via OP_SD_WRITE (runs on next TICK) */
bool un_boot6_start_sd_write(UnBoot6Host *h, uint32_t lba, const uint8_t *sectors, uint8_t count);

/* Map BL6_BAUD_CFG_* to numeric baud rate */
uint32_t un_boot6_baud_rate(uint8_t baud_cfg);

/* Trigger a built-in UI sound effect (streamed at 15.18 kHz 8-bit PCM) */
void un_boot6_play_sfx(UnBoot6Host *h, uint8_t sfx);

/* Set the station IPv4 string shown in Settings for LAN Dev Push (:6060) */
void un_boot6_set_lan_ip(UnBoot6Host *h, const char *ip);

/* Arm a transient RAM-only one-shot return-to-ROM (0 NVS flash writes) */
void un_boot6_set_ram_return(UnBoot6Host *h, const char *rom);

/* Arm a transient RAM-only one-shot launch handoff (SD ROM, Online ID, or "@U:/NAME.UZE") */
void un_boot6_set_pending_boot(UnBoot6Host *h, const char *target);

/* Inject synthetic joypad / mouse / keyboard input for N frames (requires lan_push=1) */
void un_boot6_inject_input(UnBoot6Host *h, uint16_t joy_mask, bool is_mouse,
                           uint8_t mx, uint8_t my, uint8_t kb_scan, uint8_t frames);

/* Show compact "LAN CONTROL" overlay badge for ~3 seconds when remote LAN control is active */
void un_boot6_notify_lan_ctl(UnBoot6Host *h);

#ifdef __cplusplus
}
#endif

#endif /* UN_BOOT6_HOST_H */
