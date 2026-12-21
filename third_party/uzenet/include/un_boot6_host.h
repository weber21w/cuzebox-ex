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
#define BL6_TICK_LEN           7u   /* [B6][flags][joy_lo][joy_hi][ext_lo][ext_hi][audio_rd_pair] */

#define BL6_BAUD_CFG_1790K     0u   /* U2X=0, UBRR=0 -> 1,789,772 baud (default) */
#define BL6_BAUD_CFG_895K      1u   /* U2X=0, UBRR=1 ->   894,886 baud */
#define BL6_BAUD_CFG_3580K     2u   /* U2X=1, UBRR=0 -> 3,579,545 baud */

#define BL6_BAUD_PROBE         9600u
#define BL6_BAUD_1790K         1789772u
#define BL6_BAUD_895K          894886u
#define BL6_BAUD_3580K         3579545u

/* ATmega644 Thin-Client SRAM Memory Map (spec §4) */
#define BL6_COLS               45u
#define BL6_ROWS               24u
#define BL6_VRAM_SIZE          (BL6_COLS * BL6_ROWS) /* 1,080 bytes */

#define BL6_ADDR_VRAM          0x0100u
#define BL6_ADDR_PAL_FG        0x0540u
#define BL6_ADDR_PAL_BG        0x0550u
#define BL6_ADDR_LINECOL       0x0560u
#define BL6_ADDR_ICON_BUF      0x0620u
#define BL6_ADDR_UI_CTRL       0x0720u
#define BL6_ADDR_AUDIO_BUF     0x0800u
#define BL6_AUDIO_BUF_SIZE     512u    /* 256 pairs x 2 B = ~2 frames @ 15.18 kHz 8-bit PCM */
#define BL6_AUDIO_SAMPLE_RATE  15180u  /* 253 HSYNC scanlines/frame x 60 Hz */
#define BL6_RAM_WRITE_LO       0x0100u
#define BL6_RAM_WRITE_HI       0x0A00u /* Exclusive upper bound (protects res_sd_sector @ 0x0A00) */

#define BL6_MAX_FLASH_PAGES    240u    /* 0x0000..0xEFFF (protects 0xF000+ BL6) */
#define BL6_EEPROM_BOOT_ADDR   0x0016u /* 0 = stay in loader, nonzero = boot app */

/* BL6-RPC v1 Opcodes (ESP -> AVR) */
enum {
    BL6_OP_END_FRAME  = 0x00u,
    BL6_OP_MEM_WRITE  = 0x01u,
    BL6_OP_MEM_RLE    = 0x02u,
    BL6_OP_SD_INIT    = 0x03u,
    BL6_OP_SD_READ    = 0x04u,
    BL6_OP_SD_WRITE   = 0x05u,
    BL6_OP_FLASH_PAGE = 0x06u,
    BL6_OP_EEPROM_RW  = 0x07u,
    BL6_OP_BOOT_SD    = 0x08u,
    BL6_OP_BOOT_APP   = 0x09u
};

/* AVR TICK flag bits */
#define BL6_FLAG_SD_OK         (1u << 0)
#define BL6_FLAG_MOUSE         (1u << 1)
#define BL6_FLAG_OP_ERR        (1u << 2)

/* ui_ctrl[16] offsets & flags */
#define BL6_CTRL_ICON_Y        0u
#define BL6_CTRL_ICON_X_COL    1u
#define BL6_CTRL_HL_LINE       2u
#define BL6_CTRL_HL_COLOR      3u
#define BL6_CTRL_VIDEO_FLAGS   4u
#define BL6_CTRL_PROGRESS_PX   5u
#define BL6_CTRL_AUDIO_WR_PAIR 6u      /* Atomic 8-bit write cursor in 2-sample pairs (0..255) */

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
    BL6_STATE_RELEASED
} UnBoot6State;

/* High-level host phase */
typedef enum {
    BL6_PHASE_INIT = 0,
    BL6_PHASE_SCAN_MBR,
    BL6_PHASE_SCAN_VBR,
    BL6_PHASE_SCAN_ROOT,
    BL6_PHASE_SCAN_UZE_HDR,
    BL6_PHASE_READ_BOOT_PREF,
    BL6_PHASE_LOAD_ICON,
    BL6_PHASE_SYNC_ONLINE,
    BL6_PHASE_UI,
    BL6_PHASE_FLASH_ROM,
    BL6_PHASE_SD_WRITE_STREAM,
    BL6_PHASE_NET_FLASH,
    BL6_PHASE_NET_SD_FAT_READ,
    BL6_PHASE_NET_SD_WRITE_DATA,
    BL6_PHASE_NET_SD_WRITE_FAT,
    BL6_PHASE_NET_SD_DIR_READ,
    BL6_PHASE_NET_SD_DIR_WRITE,
    BL6_PHASE_BOOTING
} UnBoot6Phase;

#define BL6_MAX_ROMS           48u
#define BL6_MAX_ONLINE         48u
#define BL6_LIST_VISIBLE_ROWS  15u

/* Online catalog / updater protocol constants (exact match to uzenet-api & uzenet-roms) */
#define BL6_RUCAT3_MAGIC       "RUCAT3\0\0"
#define BL6_RUCAT3_HEADER_LEN  10u
#define BL6_RUCAT3_RECORD_LEN  64u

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

enum {
    BL6_VIEW_SD     = 0u,
    BL6_VIEW_ONLINE = 1u
};

enum {
    BL6_NET_SRC_NONE    = 0u,
    BL6_NET_SRC_RUCAT3  = 1u,
    BL6_NET_SRC_TUNNEL5 = 2u
};

typedef struct {
    char     name[33];     /* Null-terminated title from .uze header or 8.3 name */
    char     filename[13]; /* 8.3 filename on SD (e.g. "RADIO.UZE") */
    char     author[25];   /* Null-terminated author */
    uint16_t year;
    uint32_t cluster;      /* First cluster on SD */
    uint32_t prog_size;    /* Executable size in bytes from .uze header */
    uint32_t file_size;    /* Directory entry size on SD */
    uint32_t dir_lba;      /* LBA of root directory sector holding this entry */
    uint8_t  dir_slot;     /* Entry index 0..15 inside dir_lba */
    uint8_t  has_icon;
    uint8_t  online_idx;   /* Index into online[] or 0xFF if unmatched */
    uint8_t  update_avail; /* 1 if newer/different build exists online */
} UnBoot6RomEntry;

typedef struct {
    char     id[9];        /* 8-byte Room ROM ID + NUL */
    char     filename[13]; /* 8.3 destination filename + NUL */
    char     title[29];    /* Display title + NUL */
    uint32_t build;
    uint32_t crc32;
    uint32_t size;
    uint8_t  flags;
    uint8_t  source;       /* BL6_NET_SRC_RUCAT3 or BL6_NET_SRC_TUNNEL5 */
    uint8_t  local_idx;    /* Index into roms[] or 0xFF if not installed on SD */
    uint8_t  update_avail; /* 1 if installed on SD but outdated */
} UnBoot6OnlineEntry;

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
    void *ctx;
} UnBoot6Io;

typedef struct {
    UnBoot6Io    io;
    UnBoot6State state;
    UnBoot6Phase phase;
    uint8_t      baud_cfg;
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
    int16_t      mouse_x;       /* 0..269 px (45*6) */
    int16_t      mouse_y;       /* 0..191 px (24*8) */
    uint8_t      mouse_active;
    uint8_t      audio_rd_pair; /* Latest AVR OCR0B ring read cursor (0..255 pairs) */
    uint8_t      audio_wr_pair; /* Shadow of ui_ctrl[6] ring write cursor (0..255 pairs) */
    uint32_t     audio_phase;   /* 16.16 fixed-point synth phase */
    uint32_t     audio_step;    /* 16.16 phase step per sample */
    uint16_t     audio_rem;     /* Remaining built-in SFX samples */
    uint16_t     audio_total;   /* Initial SFX duration for envelope decay */
    uint8_t      audio_sfx_kind;
    uint8_t      boot_sfx_played;

    /* FAT16 / FAT32 geometry discovered via OP_SD_READ */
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
    uint32_t     scan_lba;
    uint16_t     scan_sec_idx;
    uint8_t      scan_dir_sec[512];
    uint8_t      scan_entry_idx;

    /* Cached SD ROM catalog */
    UnBoot6RomEntry    roms[BL6_MAX_ROMS];
    uint8_t            rom_count;
    uint8_t            sel_idx;
    uint8_t            scroll_top;
    uint8_t            icon_loaded_idx;
    uint8_t            boot_pref_val; /* Cached AVR EEPROM[0x16] */
    uint8_t            boot_pref_dirty;
    uint8_t            pending_boot_reason;
    uint32_t           pending_boot_cluster;

    /* Online ROM catalog & auto-update state (RUCAT3 HTTPS + Tunnel 5) */
    UnBoot6OnlineEntry online[BL6_MAX_ONLINE];
    uint8_t            online_count;
    uint8_t            online_sel_idx;
    uint8_t            online_scroll_top;
    uint8_t            online_source;     /* BL6_NET_SRC_* */
    uint8_t            online_synced;
    uint8_t            view_mode;         /* BL6_VIEW_SD or BL6_VIEW_ONLINE */
    uint8_t            auto_update;       /* 1 = auto-update outdated ROMs on launch */
    uint8_t            t5_catalog_active;
    uint8_t            t5_poll_ticks;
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
    uint8_t            net_dl_buf[512];
    uint16_t           net_dl_buf_fill;
    uint8_t            net_t5_win_active;
    uint32_t           net_t5_win_end;

    /* Minimal FAT16/FAT32 writer state for SD install/update via OP_SD_WRITE */
    uint32_t           fat_sz_sectors;
    uint32_t           fat_cur_lba;
    uint8_t            fat_sec_buf[512];
    uint32_t           sd_inst_clusters[64]; /* Up to 64 clusters (>= 64 KiB even @ 1K/clus) */
    uint8_t            sd_inst_clus_count;
    uint8_t            sd_inst_clus_need;
    uint8_t            sd_inst_is_new;
    uint8_t            sd_inst_clus_pos;
    uint8_t            sd_inst_sec_in_clus;
    uint32_t           sd_inst_dir_lba;
    uint8_t            sd_inst_dir_slot;
    uint8_t            sd_inst_dir_buf[512];
    uint16_t           sd_inst_fat_scan_idx;

    /* Direct OP_FLASH_PAGE streaming state */
    uint16_t     flash_total_pages;
    uint16_t     flash_cur_page;
    uint16_t     flash_written;
    uint16_t     flash_unchanged;
    uint8_t      flash_err;

    /* Direct OP_SD_WRITE streaming state (for installers / tests) */
    const uint8_t *sdw_data;
    uint32_t     sdw_lba;
    uint8_t      sdw_remaining;
    uint8_t      sdw_status;
    uint8_t      sdw_done;

    /* Display shadow & dirty tracking */
    uint8_t      vram[BL6_VRAM_SIZE];
    uint8_t      icon_buf[256];
    uint8_t      ui_ctrl[16];
    uint8_t      theme_sent;
    uint8_t      vram_dirty;
    uint8_t      icon_dirty;
    uint8_t      ctrl_dirty;
    char         status_msg[46];
} UnBoot6Host;

/* CRC-16/XMODEM (poly=0x1021, init=0x0000), bit-exact with AVR SD_CRC16_Byte */
uint16_t un_boot6_crc16(uint16_t crc, const uint8_t *data, size_t len);

/* IEEE 802.3 CRC-32 (poly=0xEDB88320), bit-exact with zlib.crc32 and uzenet-roms */
uint32_t un_boot6_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

/* Parse a RUCAT3 binary catalog buffer into h->online[]; returns parsed count or <0 on invalid header */
int un_boot6_parse_rucat3(UnBoot6Host *h, const uint8_t *buf, size_t len);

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

#ifdef __cplusplus
}
#endif

#endif /* UN_BOOT6_HOST_H */
