/*
 * UzeNet Bootloader 6 (ESP8266 Thin-Client) - Portable BL6-RPC v1 Host Module
 *
 * Pure C99, zero static mutable DRAM. Designed to compile identically in:
 *   - ESP8266 custom-firmware (lazily allocated via un_boot6.inc)
 *   - cuzebox-ex emulator
 *   - Standalone PC UART hosts and unit tests
 */
#include "un_boot6_host.h"

#include <stdio.h>
#include <string.h>

/* Default RGB332 UzeNet theme palette (16 FG + 16 BG colors) */
static const uint8_t k_default_pal_fg[16] = {
    0xFFu, /* 0: bright white (normal text) */
    0x3Fu, /* 1: gold/yellow (selection bar text) */
    0xF8u, /* 2: cyan (header title / accent) */
    0x38u, /* 3: bright green (installed / OK badge) */
    0xB6u, /* 4: light gray (subtitle / metadata) */
    0x07u, /* 5: red (warning / error) */
    0xADu, /* 6: soft white */
    0xFFu, /* 7: white */
    0xADu, 0xB6u, 0xB7u, 0xFFu, 0xFFu, 0xB7u, 0xB6u, 0xADu
};

static const uint8_t k_default_pal_bg[16] = {
    0x00u, /* 0: pure black */
    0x80u, /* 1: dark navy blue (selection bar bg) */
    0x40u, /* 2: deep blue (header/footer panel bg) */
    0x09u, /* 3: subtle slate */
    0x00u, 0x00u, 0x00u, 0x00u,
    0x01u, 0x0Au, 0x0Bu, 0x13u, 0x13u, 0x0Bu, 0x0Au, 0x01u
};

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void wr_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}

uint32_t un_boot6_baud_rate(uint8_t baud_cfg)
{
    if (baud_cfg == BL6_BAUD_CFG_895K) {
        return BL6_BAUD_895K;
    }
    if (baud_cfg == BL6_BAUD_CFG_3580K) {
        return BL6_BAUD_3580K;
    }
    return BL6_BAUD_1790K;
}

/* Exact CRC-16/XMODEM (poly 0x1021, init 0x0000), bit-exact with AVR SD_CRC16_Byte */
uint16_t un_boot6_crc16(uint16_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

/* IEEE 802.3 CRC-32 (poly 0xEDB88320), bit-exact with zlib.crc32 and uzenet-roms */
uint32_t un_boot6_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; ++b) {
            if (crc & 1u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

size_t un_boot6_rle_encode(const uint8_t *src, size_t len, uint8_t *dst, size_t dst_cap)
{
    size_t i = 0;
    size_t out = 0;
    while (i < len) {
        /* Measure identical run (minimum 3 bytes to beat literal overhead) */
        size_t run = 1;
        while (i + run < len && run < 129u && src[i + run] == src[i]) {
            ++run;
        }
        if (run >= 3u) {
            if (out + 2u > dst_cap) {
                return 0;
            }
            dst[out++] = (uint8_t)(0x80u | (run - 2u));
            dst[out++] = src[i];
            i += run;
        } else {
            size_t lit_start = i;
            size_t lit_len = 0;
            while (i < len && lit_len < 128u) {
                /* Stop literal run if a repeat of >= 3 begins here */
                if (i + 2u < len && src[i] == src[i + 1u] && src[i] == src[i + 2u]) {
                    break;
                }
                ++i;
                ++lit_len;
            }
            if (lit_len == 0) {
                /* Edge case: run of 2 at end of buffer */
                lit_len = 1;
                ++i;
            }
            if (out + 1u + lit_len > dst_cap) {
                return 0;
            }
            dst[out++] = (uint8_t)(lit_len - 1u);
            memcpy(dst + out, src + lit_start, lit_len);
            out += lit_len;
        }
    }
    return out;
}

size_t un_boot6_rle_decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len)
{
    size_t si = 0;
    size_t di = 0;
    while (si < src_len && di < dst_len) {
        uint8_t ctrl = src[si++];
        if (ctrl & 0x80u) {
            size_t cnt = (size_t)(ctrl & 0x7Fu) + 2u;
            if (si >= src_len) {
                break;
            }
            uint8_t val = src[si++];
            while (cnt-- > 0 && di < dst_len) {
                dst[di++] = val;
            }
        } else {
            size_t cnt = (size_t)ctrl + 1u;
            while (cnt-- > 0 && si < src_len) {
                uint8_t val = src[si++];
                if (di < dst_len) {
                    dst[di++] = val;
                }
            }
        }
    }
    return di;
}

static void tx_bytes(UnBoot6Host *h, const uint8_t *data, size_t len)
{
    if (h->io.tx && len > 0) {
        h->io.tx(h->io.ctx, data, len);
    }
}

static void tx_u8(UnBoot6Host *h, uint8_t b)
{
    tx_bytes(h, &b, 1u);
}

static void send_mem_write(UnBoot6Host *h, uint16_t addr, const uint8_t *data, uint16_t len)
{
    if (addr < BL6_RAM_WRITE_LO || (uint32_t)addr + (uint32_t)len > BL6_RAM_WRITE_HI) {
        return;
    }
    uint8_t hdr[5];
    hdr[0] = BL6_OP_MEM_WRITE;
    wr_le16(hdr + 1, addr);
    wr_le16(hdr + 3, len);
    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, data, len);
}

static void send_mem_rle(UnBoot6Host *h, uint16_t addr, const uint8_t *data, uint16_t len)
{
    if (addr < BL6_RAM_WRITE_LO || (uint32_t)addr + (uint32_t)len > BL6_RAM_WRITE_HI) {
        return;
    }
    uint8_t rle_buf[BL6_VRAM_SIZE + 32u];
    size_t enc = un_boot6_rle_encode(data, len, rle_buf, sizeof(rle_buf));
    if (enc > 0 && enc < (size_t)len) {
        uint8_t hdr[5];
        hdr[0] = BL6_OP_MEM_RLE;
        wr_le16(hdr + 1, addr);
        wr_le16(hdr + 3, len);
        tx_bytes(h, hdr, sizeof(hdr));
        tx_bytes(h, rle_buf, enc);
    } else {
        send_mem_write(h, addr, data, len);
    }
}

static void send_end_frame(UnBoot6Host *h)
{
    tx_u8(h, BL6_OP_END_FRAME);
    h->state = BL6_STATE_WAIT_TICK;
    h->rx_len = 0;
    h->rx_need = BL6_TICK_LEN;
}

static void send_sd_init(UnBoot6Host *h)
{
    tx_u8(h, BL6_OP_SD_INIT);
    h->state = BL6_STATE_WAIT_SD_INIT;
    h->rx_len = 0;
    h->rx_need = 3u; /* [B6][rc][flags] */
}

static void send_sd_read(UnBoot6Host *h, uint32_t lba)
{
    uint8_t cmd[5];
    cmd[0] = BL6_OP_SD_READ;
    wr_le32(cmd + 1, lba);
    tx_bytes(h, cmd, sizeof(cmd));
    h->state = BL6_STATE_WAIT_SD_READ;
    h->rx_len = 0;
    h->rx_need = 2u; /* [B6][rc], expanded to 516 if rc == 0 */
}

static void send_eeprom_rw(UnBoot6Host *h, uint8_t op, uint16_t addr, uint8_t val)
{
    uint8_t cmd[5];
    cmd[0] = BL6_OP_EEPROM_RW;
    cmd[1] = op;
    wr_le16(cmd + 2, addr);
    cmd[4] = val;
    tx_bytes(h, cmd, sizeof(cmd));
    h->state = BL6_STATE_WAIT_EEPROM;
    h->rx_len = 0;
    h->rx_need = 3u; /* [B6][rc][val] */
}

static void send_boot_sd(UnBoot6Host *h, uint32_t cluster)
{
    uint8_t cmd[5];
    cmd[0] = BL6_OP_BOOT_SD;
    wr_le32(cmd + 1, cluster);
    tx_bytes(h, cmd, sizeof(cmd));
    h->pending_boot_reason = BL6_RELEASE_BOOT_SD;
    h->phase = BL6_PHASE_BOOTING;
    h->state = BL6_STATE_WAIT_BOOT_ACK;
    h->rx_len = 0;
    h->rx_need = 2u;
}

static void send_boot_app(UnBoot6Host *h)
{
    tx_u8(h, BL6_OP_BOOT_APP);
    h->pending_boot_reason = BL6_RELEASE_BOOT_APP;
    h->phase = BL6_PHASE_BOOTING;
    h->state = BL6_STATE_WAIT_BOOT_ACK;
    h->rx_len = 0;
    h->rx_need = 2u;
}

/* Write ASCII text (converting 0x20..0x7E -> 0..94) into vram row/col */
static void ui_puts(UnBoot6Host *h, uint8_t row, uint8_t col, const char *s, uint8_t max_chars)
{
    if (row >= BL6_ROWS || col >= BL6_COLS) {
        return;
    }
    uint8_t *dst = &h->vram[(size_t)row * BL6_COLS + col];
    uint8_t limit = (uint8_t)(BL6_COLS - col);
    if (max_chars < limit) {
        limit = max_chars;
    }
    for (uint8_t i = 0; i < limit && s[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)s[i];
        dst[i] = (c >= 0x20u && c <= 0x7Eu) ? (uint8_t)(c - 0x20u) : 0u;
    }
}

static void ui_put_glyph(UnBoot6Host *h, uint8_t row, uint8_t col, uint8_t glyph)
{
    if (row < BL6_ROWS && col < BL6_COLS) {
        h->vram[(size_t)row * BL6_COLS + col] = (uint8_t)(glyph & 0x7Fu);
    }
}

static void ui_render(UnBoot6Host *h)
{
    memset(h->vram, 0, sizeof(h->vram));

    /* Row 0: Header bar */
    if (h->view_mode == BL6_VIEW_ONLINE) {
        const char *hdr = (h->online_source == BL6_NET_SRC_TUNNEL5)
                              ? "UZENET ONLINE [ROOM T5]"
                              : "UZENET ONLINE [HTTPS]";
        ui_puts(h, 0, 1, hdr, 30);
    } else {
        ui_puts(h, 0, 1, "UZENET BOOTLOADER 6", 24);
    }
    ui_put_glyph(h, 0, 38, h->sd_ok ? BL6_GLYPH_SD_ICON : (uint8_t)('-' - 32));
    if (h->wifi_bars > 0) {
        uint8_t wg = (uint8_t)(BL6_GLYPH_WIFI_1 + (h->wifi_bars > 3 ? 2 : h->wifi_bars - 1));
        ui_put_glyph(h, 0, 41, wg);
    }
    if (h->mouse_active) {
        ui_put_glyph(h, 0, 43, BL6_GLYPH_CURSOR);
    }

    /* Row 1: Top rule */
    for (uint8_t c = 0; c < BL6_COLS; ++c) {
        ui_put_glyph(h, 1, c, BL6_GLYPH_BOX_H);
    }

    if (h->view_mode == BL6_VIEW_ONLINE) {
        /* Rows 2..16: Online Catalog (RUCAT3 HTTPS / Room Tunnel 5) */
        if (h->online_count == 0) {
            const char *msg = h->t5_catalog_active ? "SYNCING UZENET CATALOG..."
                                                   : "NO ONLINE CATALOG (PRESS Y TO SYNC)";
            ui_puts(h, 8, 4, msg, 38);
        } else {
            if (h->online_sel_idx >= h->online_count) {
                h->online_sel_idx = (uint8_t)(h->online_count - 1u);
            }
            if (h->online_sel_idx < h->online_scroll_top) {
                h->online_scroll_top = h->online_sel_idx;
            } else if (h->online_sel_idx >= h->online_scroll_top + BL6_LIST_VISIBLE_ROWS) {
                h->online_scroll_top = (uint8_t)(h->online_sel_idx - BL6_LIST_VISIBLE_ROWS + 1u);
            }
            for (uint8_t row = 0; row < BL6_LIST_VISIBLE_ROWS; ++row) {
                uint8_t idx = (uint8_t)(h->online_scroll_top + row);
                if (idx >= h->online_count) {
                    break;
                }
                uint8_t vrow = (uint8_t)(2u + row);
                if (idx == h->online_sel_idx) {
                    ui_put_glyph(h, vrow, 1, BL6_GLYPH_ARROW_R);
                }
                const UnBoot6OnlineEntry *oe = &h->online[idx];
                ui_puts(h, vrow, 3, oe->title[0] ? oe->title : oe->filename, 30);
                const char *tag = (oe->local_idx == 0xFFu) ? "NEW"
                                  : (oe->update_avail ? "UPD" : "OK ");
                ui_puts(h, vrow, 35, tag, 3);
                char sz[8];
                unsigned kb = (unsigned)((oe->size + 1023u) / 1024u);
                snprintf(sz, sizeof(sz), "%3uK", kb > 999u ? 999u : kb);
                ui_puts(h, vrow, 39, sz, 5);
            }
        }
    } else {
        /* Rows 2..16: Scrollable SD ROM list (15 visible rows) */
        if (h->rom_count == 0) {
            const char *msg = h->sd_ok ? "NO .UZE FILES FOUND ON SD CARD" : "NO SD CARD DETECTED";
            ui_puts(h, 8, 6, msg, 36);
        } else {
            if (h->sel_idx >= h->rom_count) {
                h->sel_idx = (uint8_t)(h->rom_count - 1u);
            }
            if (h->sel_idx < h->scroll_top) {
                h->scroll_top = h->sel_idx;
            } else if (h->sel_idx >= h->scroll_top + BL6_LIST_VISIBLE_ROWS) {
                h->scroll_top = (uint8_t)(h->sel_idx - BL6_LIST_VISIBLE_ROWS + 1u);
            }

            for (uint8_t row = 0; row < BL6_LIST_VISIBLE_ROWS; ++row) {
                uint8_t idx = (uint8_t)(h->scroll_top + row);
                if (idx >= h->rom_count) {
                    break;
                }
                uint8_t vrow = (uint8_t)(2u + row);
                if (idx == h->sel_idx) {
                    ui_put_glyph(h, vrow, 1, BL6_GLYPH_ARROW_R);
                }
                ui_puts(h, vrow, 3, h->roms[idx].name, 31);
                if (h->roms[idx].update_avail) {
                    ui_puts(h, vrow, 35, "UPD", 3);
                }
                char sz[8];
                unsigned kb = (unsigned)((h->roms[idx].prog_size + 1023u) / 1024u);
                snprintf(sz, sizeof(sz), "%2uK", kb > 99u ? 99u : kb);
                ui_puts(h, vrow, 40, sz, 4);
            }
        }
    }

    /* Row 17: Divider */
    for (uint8_t c = 0; c < BL6_COLS; ++c) {
        ui_put_glyph(h, 17, c, BL6_GLYPH_BOX_H);
    }

    /* Rows 18..20: Details panel (columns 5..44 align cleanly beside 16x16 icon!) */
    if (h->view_mode == BL6_VIEW_ONLINE && h->online_count > 0) {
        const UnBoot6OnlineEntry *oe = &h->online[h->online_sel_idx];
        ui_puts(h, 18, 1, oe->title[0] ? oe->title : oe->filename, 38);
        char meta[44];
        snprintf(meta, sizeof(meta), "%-12s  ID:%-8s  B:%lu",
                 oe->filename, oe->id, (unsigned long)oe->build);
        ui_puts(h, 19, 1, meta, 43);
    } else if (h->view_mode == BL6_VIEW_SD && h->rom_count > 0) {
        const UnBoot6RomEntry *e = &h->roms[h->sel_idx];
        ui_puts(h, 18, 5, e->name, 38);
        ui_puts(h, 19, 5, e->author[0] ? e->author : "Uzebox ROM", 28);
        if (e->year >= 1970 && e->year <= 2100) {
            char yr[8];
            snprintf(yr, sizeof(yr), "%u", (unsigned)e->year);
            ui_puts(h, 19, 39, yr, 5);
        }
    }

    /* Row 21: Status / message line */
    if (h->status_msg[0]) {
        ui_puts(h, 21, 1, h->status_msg, 43);
    }

    /* Row 22: Boot preference & controls */
    char foot[46];
    if (h->view_mode == BL6_VIEW_ONLINE) {
        snprintf(foot, sizeof(foot), "A/ST:PLAY  X:SAVE-SD  L/R:SD  Y:SYNC");
    } else {
        snprintf(foot, sizeof(foot), "A:RUN X:UPD L/R:NET SEL:AUTO[%s]",
                 h->boot_pref_val ? "GAME" : "MENU");
    }
    ui_puts(h, 22, 1, foot, 43);

    /* Row 23: Footer bar */
    char info[46];
    snprintf(info, sizeof(info), "SD:%u NET:%u  45x24 BL6-RPC  %lu BD",
             (unsigned)h->rom_count, (unsigned)h->online_count,
             (unsigned long)un_boot6_baud_rate(h->baud_cfg));
    ui_puts(h, 23, 1, info, 43);

    /* Optional mouse tile cursor overlay */
    if (h->mouse_active) {
        uint8_t mc = (uint8_t)(h->mouse_x / 6);
        uint8_t mr = (uint8_t)(h->mouse_y / 8);
        if (mc < BL6_COLS && mr < BL6_ROWS) {
            ui_put_glyph(h, mr, mc, BL6_GLYPH_CURSOR);
        }
    }

    /* Update ui_ctrl highlight & icon placement */
    if (h->view_mode == BL6_VIEW_ONLINE && h->online_count > 0) {
        uint8_t vis_row = (uint8_t)(h->online_sel_idx - h->online_scroll_top);
        h->ui_ctrl[BL6_CTRL_HL_LINE] = (uint8_t)((2u + vis_row) * 8u);
        h->ui_ctrl[BL6_CTRL_HL_COLOR] = 0x11u;
        h->ui_ctrl[BL6_CTRL_ICON_Y] = 0xFFu;
    } else if (h->view_mode == BL6_VIEW_SD && h->rom_count > 0) {
        uint8_t vis_row = (uint8_t)(h->sel_idx - h->scroll_top);
        h->ui_ctrl[BL6_CTRL_HL_LINE] = (uint8_t)((2u + vis_row) * 8u);
        h->ui_ctrl[BL6_CTRL_HL_COLOR] = 0x11u;
        h->ui_ctrl[BL6_CTRL_ICON_Y] = h->roms[h->sel_idx].has_icon ? 144u : 0xFFu;
    } else {
        h->ui_ctrl[BL6_CTRL_HL_LINE] = 0xFFu;
        h->ui_ctrl[BL6_CTRL_ICON_Y] = 0xFFu;
    }
    h->vram_dirty = 1u;
    h->ctrl_dirty = 1u;
}

static void send_default_theme(UnBoot6Host *h)
{
    uint8_t linecol[192];
    memset(linecol, 0x00u, sizeof(linecol));
    /* Header row 0 (lines 0..7): cyan text on deep blue */
    memset(linecol + 0, 0x22u, 8u);
    /* Divider row 1 (lines 8..15): cyan on black */
    memset(linecol + 8, 0x20u, 8u);
    /* Divider row 17 (lines 136..143): cyan on black */
    memset(linecol + 136, 0x20u, 8u);
    /* Details + status + footer (lines 144..191): light panel */
    memset(linecol + 144, 0x02u, 32u);
    memset(linecol + 176, 0x42u, 8u);
    memset(linecol + 184, 0x22u, 8u);

    send_mem_write(h, BL6_ADDR_PAL_FG, k_default_pal_fg, 16u);
    send_mem_write(h, BL6_ADDR_PAL_BG, k_default_pal_bg, 16u);
    send_mem_rle(h, BL6_ADDR_LINECOL, linecol, sizeof(linecol));
    h->theme_sent = 1u;
}

static void flush_display_updates(UnBoot6Host *h)
{
    if (!h->theme_sent) {
        send_default_theme(h);
    }
    if (h->icon_dirty) {
        send_mem_write(h, BL6_ADDR_ICON_BUF, h->icon_buf, sizeof(h->icon_buf));
        h->icon_dirty = 0u;
    }
    if (h->vram_dirty) {
        send_mem_rle(h, BL6_ADDR_VRAM, h->vram, sizeof(h->vram));
        h->vram_dirty = 0u;
    }
    if (h->ctrl_dirty) {
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        h->ctrl_dirty = 0u;
    }
}

static uint32_t cluster_to_lba(const UnBoot6Host *h, uint32_t cluster)
{
    if (cluster < 2u) {
        return h->data_lba;
    }
    return h->data_lba + (cluster - 2u) * (uint32_t)h->sec_per_clus;
}

/* Parse FAT16/FAT32 VBR at sector buf; returns true if valid FAT */
static bool parse_fat_vbr(UnBoot6Host *h, const uint8_t *sec, uint32_t vbr_lba)
{
    if (rd_le16(sec + 510) != 0xAA55u) {
        return false;
    }
    uint16_t bps = rd_le16(sec + 11);
    uint8_t spc = sec[13];
    uint16_t rsvd = rd_le16(sec + 14);
    uint8_t nfats = sec[16];
    uint16_t root_ents = rd_le16(sec + 17);
    uint16_t fsz16 = rd_le16(sec + 22);
    uint32_t fsz32 = rd_le32(sec + 36);
    if (bps != 512u || spc == 0u || (spc & (spc - 1u)) != 0u || rsvd == 0u || nfats == 0u) {
        return false;
    }
    uint32_t fat_sz = fsz16 ? (uint32_t)fsz16 : fsz32;
    if (fat_sz == 0u) {
        return false;
    }
    uint32_t root_secs = ((uint32_t)root_ents * 32u + 511u) / 512u;
    h->part_lba = vbr_lba;
    h->sec_per_clus = spc;
    h->fat_lba = vbr_lba + (uint32_t)rsvd;
    h->fat_sz_sectors = fat_sz;
    h->root_lba = h->fat_lba + (uint32_t)nfats * fat_sz;
    h->root_sectors = root_secs;
    h->data_lba = h->root_lba + root_secs;
    h->is_fat32 = (fsz16 == 0u && root_ents == 0u) ? 1u : 0u;
    h->root_clus = h->is_fat32 ? rd_le32(sec + 44) : 0u;
    return true;
}

static void trim_copy(char *dst, size_t dst_cap, const uint8_t *src, size_t src_len)
{
    size_t n = src_len < (dst_cap - 1u) ? src_len : (dst_cap - 1u);
    size_t actual = 0;
    for (size_t i = 0; i < n; ++i) {
        if (src[i] == 0u) {
            break;
        }
        dst[actual++] = (src[i] >= 0x20u && src[i] <= 0x7Eu) ? (char)src[i] : ' ';
    }
    while (actual > 0 && dst[actual - 1u] == ' ') {
        --actual;
    }
    dst[actual] = '\0';
}

static int strcasecmp_ascii(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 32u);
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 32u);
        if (ca != cb) {
            return (int)ca - (int)cb;
        }
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static void sort_roms(UnBoot6Host *h)
{
    /* Insertion sort: zero heap, fast for <= 48 ROMs */
    for (uint8_t i = 1u; i < h->rom_count; ++i) {
        UnBoot6RomEntry key = h->roms[i];
        int j = (int)i - 1;
        while (j >= 0 && strcasecmp_ascii(h->roms[j].name, key.name) > 0) {
            h->roms[j + 1] = h->roms[j];
            j--;
        }
        h->roms[j + 1] = key;
    }
}

static bool maybe_start_icon_load(UnBoot6Host *h)
{
    if (h->rom_count > 0u && h->sel_idx < h->rom_count &&
        h->roms[h->sel_idx].has_icon && h->icon_loaded_idx != h->sel_idx) {
        h->phase = BL6_PHASE_LOAD_ICON;
        send_sd_read(h, cluster_to_lba(h, h->roms[h->sel_idx].cluster));
        return true;
    }
    return false;
}

static void finish_sd_scan(UnBoot6Host *h)
{
    sort_roms(h);
    h->icon_loaded_idx = 0xFFu;
    h->phase = BL6_PHASE_READ_BOOT_PREF;
    send_eeprom_rw(h, 0u, BL6_EEPROM_BOOT_ADDR, 0u);
}

/* Advance root-directory scan to next .UZE entry or finish */
static void scan_next_dir_entry(UnBoot6Host *h)
{
    while (h->rom_count < BL6_MAX_ROMS) {
        while (h->scan_entry_idx < 16u) {
            const uint8_t *ent = h->scan_dir_sec + (size_t)h->scan_entry_idx * 32u;
            h->scan_entry_idx++;
            if (ent[0] == 0x00u) {
                finish_sd_scan(h);
                return;
            }
            if (ent[0] == 0xE5u || (ent[11] & 0x18u) != 0u) {
                continue;
            }
            if (ent[8] == 'U' && ent[9] == 'Z' && ent[10] == 'E') {
                uint32_t clus = (uint32_t)rd_le16(ent + 26) |
                                ((uint32_t)rd_le16(ent + 20) << 16);
                if (clus < 2u) {
                    continue;
                }
                UnBoot6RomEntry *slot = &h->roms[h->rom_count];
                memset(slot, 0, sizeof(*slot));
                trim_copy(slot->name, sizeof(slot->name), ent, 8u);
                /* Format canonical 8.3 filename ("NAME.UZE") */
                {
                    char base[9];
                    trim_copy(base, sizeof(base), ent, 8u);
                    snprintf(slot->filename, sizeof(slot->filename), "%.8s.UZE", base);
                }
                slot->cluster = clus;
                slot->file_size = rd_le32(ent + 28);
                slot->dir_lba = h->scan_lba + (uint32_t)h->scan_sec_idx;
                slot->dir_slot = (uint8_t)(h->scan_entry_idx - 1u);
                slot->online_idx = 0xFFu;
                h->phase = BL6_PHASE_SCAN_UZE_HDR;
                send_sd_read(h, cluster_to_lba(h, clus));
                return;
            }
        }
        /* Next sector of root directory */
        h->scan_sec_idx++;
        uint32_t max_secs = h->is_fat32 ? (uint32_t)h->sec_per_clus : h->root_sectors;
        if (h->scan_sec_idx >= max_secs) {
            finish_sd_scan(h);
            return;
        }
        h->phase = BL6_PHASE_SCAN_ROOT;
        send_sd_read(h, h->scan_lba + (uint32_t)h->scan_sec_idx);
        return;
    }
    finish_sd_scan(h);
}

static void send_next_flash_page(UnBoot6Host *h)
{
    if (h->flash_cur_page >= h->flash_total_pages || h->flash_cur_page >= BL6_MAX_FLASH_PAGES) {
        /* Flashing complete: boot application */
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        send_boot_app(h);
        return;
    }
    uint8_t page_buf[256];
    memset(page_buf, 0xFFu, sizeof(page_buf));
    if (h->io.rom_read) {
        (void)h->io.rom_read(h->io.ctx, (uint32_t)h->flash_cur_page * 256u, page_buf, 256u);
    }
    uint16_t crc = un_boot6_crc16(0u, page_buf, sizeof(page_buf));
    uint8_t hdr[2] = { BL6_OP_FLASH_PAGE, (uint8_t)h->flash_cur_page };
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);

    /* Update blank progress bar before programming page */
    uint8_t px = (uint8_t)(((uint32_t)h->flash_cur_page * 228u) / h->flash_total_pages);
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = px;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_PROGRESS_PX), &px, 1u);

    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, page_buf, sizeof(page_buf));
    tx_bytes(h, crc_le, sizeof(crc_le));
    h->state = BL6_STATE_WAIT_FLASH_PAGE;
    h->rx_len = 0;
    h->rx_need = 2u; /* [B6][rc] */
}

static void send_next_sd_write_sector(UnBoot6Host *h)
{
    uint16_t crc = un_boot6_crc16(0u, h->sdw_data, 512u);
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);
    tx_bytes(h, h->sdw_data, 512u);
    tx_bytes(h, crc_le, sizeof(crc_le));
    h->state = BL6_STATE_WAIT_SD_WRITE;
    h->rx_len = 0;
    h->rx_need = 2u; /* [B6][rc] */
}

/* -------------------------------------------------------------------------
 * ESP8266-offloaded 15.18 kHz 8-bit PCM synthesizer & ring streamer
 * ------------------------------------------------------------------------- */
void un_boot6_play_sfx(UnBoot6Host *h, uint8_t sfx)
{
    if (!h) {
        return;
    }
    h->audio_sfx_kind = sfx;
    h->audio_phase = 0u;
    if (sfx == BL6_SFX_MOVE) {
        /* Crisp 20 ms pitch-swept navigation blip (~880 -> 1320 Hz) */
        h->audio_step = (uint32_t)(((uint64_t)880u << 16) / BL6_AUDIO_SAMPLE_RATE);
        h->audio_rem = 304u;
        h->audio_total = 304u;
    } else if (sfx == BL6_SFX_CONFIRM) {
        /* Snappy 70 ms two-note confirmation chime (660 Hz -> 990 Hz) */
        h->audio_step = (uint32_t)(((uint64_t)660u << 16) / BL6_AUDIO_SAMPLE_RATE);
        h->audio_rem = 1064u;
        h->audio_total = 1064u;
    } else if (sfx == BL6_SFX_BOOT) {
        /* Subtle 105 ms ascending startup chime (523 Hz -> 659 Hz -> 784 Hz) */
        h->audio_step = (uint32_t)(((uint64_t)523u << 16) / BL6_AUDIO_SAMPLE_RATE);
        h->audio_rem = 1596u;
        h->audio_total = 1596u;
    } else {
        h->audio_rem = 0u;
        h->audio_total = 0u;
    }
}

static size_t synth_sfx_samples(UnBoot6Host *h, uint8_t *dst, size_t max_samples)
{
    size_t n = 0u;
    while (n < max_samples && h->audio_rem > 0u) {
        uint16_t elapsed = (uint16_t)(h->audio_total - h->audio_rem);
        uint32_t step = h->audio_step;
        if (h->audio_sfx_kind == BL6_SFX_MOVE) {
            step += (uint32_t)elapsed * 6u;
        } else if (h->audio_sfx_kind == BL6_SFX_CONFIRM && elapsed >= 532u) {
            step = (uint32_t)(((uint64_t)990u << 16) / BL6_AUDIO_SAMPLE_RATE);
        } else if (h->audio_sfx_kind == BL6_SFX_BOOT) {
            if (elapsed >= 1064u) {
                step = (uint32_t)(((uint64_t)784u << 16) / BL6_AUDIO_SAMPLE_RATE);
            } else if (elapsed >= 532u) {
                step = (uint32_t)(((uint64_t)659u << 16) / BL6_AUDIO_SAMPLE_RATE);
            }
        }
        h->audio_phase += step;
        uint8_t p = (uint8_t)((h->audio_phase >> 8) & 0xFFu);
        /* Triangle wave in [-64, +63] scaled by linear decay envelope */
        int32_t tri = (p < 128u) ? ((int32_t)p - 64) : (191 - (int32_t)p);
        int32_t env = (h->audio_total > 0u) ? ((int32_t)h->audio_rem * 96 / (int32_t)h->audio_total) : 0;
        int32_t s = 128 + ((tri * env) >> 7);
        if (s < 0) s = 0;
        if (s > 255) s = 255;
        dst[n++] = (uint8_t)s;
        h->audio_rem--;
    }
    return n;
}

static void flush_audio_stream(UnBoot6Host *h)
{
    if (!h->io.audio_fill && h->audio_rem == 0u) {
        return; /* Zero UART overhead when silent */
    }
    uint8_t buffered = (uint8_t)(h->audio_wr_pair - h->audio_rd_pair);
    const uint8_t target_pairs = 160u; /* ~1.26 frames cushion inside 255-pair ring */
    if (buffered >= target_pairs) {
        return;
    }
    uint8_t need_pairs = (uint8_t)(target_pairs - buffered);
    if (need_pairs > 132u) {
        need_pairs = 132u; /* <= 264 B/frame (~1.47 ms @ 1.79 Mbps) */
    }

    uint8_t pcm[264];
    size_t want = (size_t)need_pairs * 2u;
    size_t got = 0u;
    if (h->io.audio_fill) {
        got = h->io.audio_fill(h->io.ctx, pcm, want);
    }
    if (got == 0u && h->audio_rem > 0u) {
        got = synth_sfx_samples(h, pcm, want);
    }
    if (got == 0u) {
        return;
    }
    /* Pad odd tail sample with DC silence so write pointer advances in atomic pairs */
    if (got & 1u) {
        pcm[got++] = 0x80u;
    }

    uint8_t pairs = (uint8_t)(got >> 1);
    uint16_t off = (uint16_t)h->audio_wr_pair * 2u;
    uint16_t first = (uint16_t)(BL6_AUDIO_BUF_SIZE - off);
    if (first > (uint16_t)got) {
        first = (uint16_t)got;
    }
    send_mem_write(h, (uint16_t)(BL6_ADDR_AUDIO_BUF + off), pcm, first);
    if (got > first) {
        send_mem_write(h, BL6_ADDR_AUDIO_BUF, pcm + first, (uint16_t)(got - first));
    }
    h->audio_wr_pair = (uint8_t)(h->audio_wr_pair + pairs);
    h->ui_ctrl[BL6_CTRL_AUDIO_WR_PAIR] = h->audio_wr_pair;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_AUDIO_WR_PAIR), &h->audio_wr_pair, 1u);
}

/* -------------------------------------------------------------------------
 * Online Catalog & Auto-Updater (RUCAT3 HTTPS + UzeNet Room Tunnel 5)
 * ------------------------------------------------------------------------- */
static void reconcile_online_catalog(UnBoot6Host *h)
{
    for (uint8_t i = 0u; i < h->rom_count; ++i) {
        h->roms[i].online_idx = 0xFFu;
        h->roms[i].update_avail = 0u;
    }
    for (uint8_t j = 0u; j < h->online_count; ++j) {
        UnBoot6OnlineEntry *oe = &h->online[j];
        oe->local_idx = 0xFFu;
        oe->update_avail = 0u;
        for (uint8_t i = 0u; i < h->rom_count; ++i) {
            UnBoot6RomEntry *le = &h->roms[i];
            if (strcasecmp_ascii(le->filename, oe->filename) == 0 ||
                (oe->title[0] && strcasecmp_ascii(le->name, oe->title) == 0)) {
                oe->local_idx = i;
                le->online_idx = j;
                /* Mark update available if file size differs from catalog transfer size */
                if (oe->size > 0u && le->file_size != oe->size) {
                    oe->update_avail = 1u;
                    le->update_avail = 1u;
                }
                break;
            }
        }
    }
}

int un_boot6_parse_rucat3(UnBoot6Host *h, const uint8_t *buf, size_t len)
{
    if (!h || !buf || len < BL6_RUCAT3_HEADER_LEN ||
        memcmp(buf, BL6_RUCAT3_MAGIC, 8u) != 0) {
        return -1;
    }
    uint16_t count = rd_le16(buf + 8u);
    if (count > 512u || len < (size_t)BL6_RUCAT3_HEADER_LEN + (size_t)count * BL6_RUCAT3_RECORD_LEN) {
        return -1;
    }
    h->online_count = 0u;
    for (uint16_t i = 0u; i < count && h->online_count < BL6_MAX_ONLINE; ++i) {
        const uint8_t *r = buf + BL6_RUCAT3_HEADER_LEN + (size_t)i * BL6_RUCAT3_RECORD_LEN;
        UnBoot6OnlineEntry *oe = &h->online[h->online_count++];
        memset(oe, 0, sizeof(*oe));
        memcpy(oe->id, r, 8u);
        oe->id[8] = '\0';
        oe->build = rd_le32(r + 8u);
        oe->crc32 = rd_le32(r + 12u);
        oe->size = rd_le32(r + 16u);
        oe->flags = r[20];
        trim_copy(oe->filename, sizeof(oe->filename), r + 22u, 12u);
        trim_copy(oe->title, sizeof(oe->title), r + 35u, 28u);
        oe->source = BL6_NET_SRC_RUCAT3;
        oe->local_idx = 0xFFu;
    }
    h->online_source = BL6_NET_SRC_RUCAT3;
    h->online_synced = 1u;
    h->wifi_bars = 3u;
    reconcile_online_catalog(h);
    return (int)h->online_count;
}

size_t un_boot6_t5_encode_get(uint8_t out[25], const char id[8], uint32_t build,
                              uint32_t offset, uint32_t window, uint32_t rate)
{
    if (!out || !id || build == 0u || window == 0u || window > 65536u) {
        return 0u;
    }
    out[0] = BL6_T5_CMD_GET;
    memcpy(out + 1u, id, 8u);
    wr_le32(out + 9u, build);
    wr_le32(out + 13u, offset);
    wr_le32(out + 17u, window);
    wr_le32(out + 21u, rate);
    return 25u;
}

size_t un_boot6_t5_encode_check(uint8_t out[13], const char id[8], uint32_t build)
{
    if (!out || !id) {
        return 0u;
    }
    out[0] = BL6_T5_CMD_CHECK;
    memcpy(out + 1u, id, 8u);
    wr_le32(out + 9u, build);
    return 13u;
}

static bool sync_online_rucat3_http(UnBoot6Host *h)
{
    if (!h->io.http_get_range) {
        return false;
    }
    uint8_t hdr[BL6_RUCAT3_HEADER_LEN];
    uint32_t total = 0u;
    int got = h->io.http_get_range(h->io.ctx, "catalog.rum", 0u, hdr, sizeof(hdr), &total);
    if (got != (int)sizeof(hdr) || memcmp(hdr, BL6_RUCAT3_MAGIC, 8u) != 0) {
        return false;
    }
    uint16_t count = rd_le16(hdr + 8u);
    if (count > 512u) {
        return false;
    }
    h->online_count = 0u;
    uint16_t lim = count < BL6_MAX_ONLINE ? count : (uint16_t)BL6_MAX_ONLINE;
    uint16_t parsed = 0u;
    while (parsed < lim) {
        uint16_t batch = (uint16_t)(lim - parsed);
        if (batch > 8u) {
            batch = 8u; /* 8 x 64 B = 512 B fits in net_dl_buf */
        }
        uint32_t off = BL6_RUCAT3_HEADER_LEN + (uint32_t)parsed * BL6_RUCAT3_RECORD_LEN;
        size_t want = (size_t)batch * BL6_RUCAT3_RECORD_LEN;
        int n = h->io.http_get_range(h->io.ctx, "catalog.rum", off, h->net_dl_buf, want, NULL);
        if (n != (int)want) {
            return false;
        }
        for (uint16_t i = 0u; i < batch; ++i) {
            const uint8_t *r = h->net_dl_buf + (size_t)i * BL6_RUCAT3_RECORD_LEN;
            UnBoot6OnlineEntry *oe = &h->online[h->online_count++];
            memset(oe, 0, sizeof(*oe));
            memcpy(oe->id, r, 8u);
            oe->id[8] = '\0';
            oe->build = rd_le32(r + 8u);
            oe->crc32 = rd_le32(r + 12u);
            oe->size = rd_le32(r + 16u);
            oe->flags = r[20];
            trim_copy(oe->filename, sizeof(oe->filename), r + 22u, 12u);
            trim_copy(oe->title, sizeof(oe->title), r + 35u, 28u);
            oe->source = BL6_NET_SRC_RUCAT3;
            oe->local_idx = 0xFFu;
        }
        parsed = (uint16_t)(parsed + batch);
    }
    h->online_source = BL6_NET_SRC_RUCAT3;
    h->online_synced = 1u;
    h->wifi_bars = 3u;
    reconcile_online_catalog(h);
    snprintf(h->status_msg, sizeof(h->status_msg), "HTTPS CATALOG: %u ROMS", (unsigned)h->online_count);
    return true;
}

static bool poll_tunnel5_catalog(UnBoot6Host *h)
{
    if (!h->t5_catalog_active || !h->io.tunnel5_recv) {
        return false;
    }
    uint8_t msg[128];
    for (unsigned iter = 0u; iter < 64u; ++iter) {
        int n = h->io.tunnel5_recv(h->io.ctx, msg, sizeof(msg));
        if (n < 0) {
            h->t5_catalog_active = 0u;
            /* Fallback to anonymous RUCAT3 HTTPS if Tunnel 5 dropped */
            (void)sync_online_rucat3_http(h);
            return true;
        }
        if (n == 0) {
            break;
        }
        if (msg[0] == BL6_T5_MSG_ENTRY && n >= 26) {
            uint8_t fn_len = msg[24];
            uint8_t lbl_len = msg[25];
            if ((size_t)n >= 26u + (size_t)fn_len + (size_t)lbl_len &&
                h->online_count < BL6_MAX_ONLINE) {
                UnBoot6OnlineEntry *oe = &h->online[h->online_count++];
                memset(oe, 0, sizeof(*oe));
                oe->flags = msg[3];
                memcpy(oe->id, msg + 4u, 8u);
                oe->id[8] = '\0';
                oe->build = rd_le32(msg + 12u);
                oe->size = rd_le32(msg + 16u);
                oe->crc32 = rd_le32(msg + 20u);
                trim_copy(oe->filename, sizeof(oe->filename), msg + 26u, fn_len);
                trim_copy(oe->title, sizeof(oe->title), msg + 26u + fn_len, lbl_len);
                oe->source = BL6_NET_SRC_TUNNEL5;
                oe->local_idx = 0xFFu;
            }
        } else if (msg[0] == BL6_T5_MSG_LIST_END) {
            h->t5_catalog_active = 0u;
            h->online_source = BL6_NET_SRC_TUNNEL5;
            h->online_synced = 1u;
            h->wifi_bars = 3u;
            reconcile_online_catalog(h);
            snprintf(h->status_msg, sizeof(h->status_msg), "ROOM T5 CATALOG: %u ROMS",
                     (unsigned)h->online_count);
            return true;
        }
    }
    if (++h->t5_poll_ticks > 120u) {
        h->t5_catalog_active = 0u;
        (void)sync_online_rucat3_http(h);
        return true;
    }
    return false;
}

bool un_boot6_sync_online(UnBoot6Host *h)
{
    if (!h) {
        return false;
    }
    h->online_count = 0u;
    h->online_sel_idx = 0u;
    h->online_scroll_top = 0u;
    h->t5_catalog_active = 0u;
    h->t5_poll_ticks = 0u;

    /* Prefer authenticated Room Tunnel 5 when connected; fallback to RUCAT3 HTTPS */
    if (h->io.tunnel5_send && h->io.tunnel5_recv) {
        uint8_t cmd = BL6_T5_CMD_CATALOG;
        if (h->io.tunnel5_send(h->io.ctx, &cmd, 1u) == 1) {
            h->t5_catalog_active = 1u;
            (void)poll_tunnel5_catalog(h);
            return true;
        }
    }
    return sync_online_rucat3_http(h);
}

/* Fetch next 512-byte (or tail) block at h->net_dl_offset into h->net_dl_buf.
 * Returns bytes fetched (>0), 0 on EOF, or <0 on network error. */
static int net_dl_fetch_block(UnBoot6Host *h)
{
    const UnBoot6OnlineEntry *oe = &h->online[h->net_dl_idx];
    if (h->net_dl_offset >= h->net_dl_total) {
        return 0;
    }
    uint32_t rem = h->net_dl_total - h->net_dl_offset;
    size_t want = rem < 512u ? (size_t)rem : 512u;
    memset(h->net_dl_buf, 0xFFu, sizeof(h->net_dl_buf));

    if (oe->source == BL6_NET_SRC_TUNNEL5 && h->io.tunnel5_send && h->io.tunnel5_recv) {
        size_t got = 0u;
        while (got < want) {
            if (!h->net_t5_win_active || h->net_dl_offset + got >= h->net_t5_win_end) {
                uint32_t win = h->net_dl_total - (h->net_dl_offset + (uint32_t)got);
                if (win > 4096u) {
                    win = 4096u;
                }
                uint8_t req[25];
                un_boot6_t5_encode_get(req, oe->id, oe->build,
                                       h->net_dl_offset + (uint32_t)got, win, 40000u);
                if (h->io.tunnel5_send(h->io.ctx, req, sizeof(req)) != (int)sizeof(req)) {
                    return -1;
                }
                h->net_t5_win_active = 1u;
                h->net_t5_win_end = h->net_dl_offset + (uint32_t)got + win;
            }
            uint8_t msg[128];
            int n = h->io.tunnel5_recv(h->io.ctx, msg, sizeof(msg));
            if (n <= 0) {
                return -1;
            }
            if (msg[0] == BL6_T5_MSG_DATA && n >= 6) {
                uint32_t off = rd_le32(msg + 1u);
                uint8_t clen = msg[5];
                if ((size_t)n < 6u + (size_t)clen || off != h->net_dl_offset + got ||
                    got + (size_t)clen > want) {
                    return -1;
                }
                memcpy(h->net_dl_buf + got, msg + 6u, clen);
                got += clen;
            } else if (msg[0] == BL6_T5_MSG_WINDOW) {
                h->net_t5_win_active = 0u;
            } else if (msg[0] == BL6_T5_MSG_DONE) {
                h->net_t5_win_active = 0u;
                break;
            } else if (msg[0] == BL6_T5_MSG_STATUS && n >= 2 && msg[1] != 0u) {
                return -1;
            }
        }
        return (got == want) ? (int)got : -1;
    }

    if (h->io.http_get_range) {
        int n = h->io.http_get_range(h->io.ctx, oe->filename, h->net_dl_offset,
                                     h->net_dl_buf, want, NULL);
        return (n == (int)want) ? n : -1;
    }
    return -1;
}

static void net_dl_abort(UnBoot6Host *h, const char *reason)
{
    h->net_dl_err = 1u;
    h->net_dl_ok = 0u;
    h->net_t5_win_active = 0u;
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
    h->phase = BL6_PHASE_UI;
    snprintf(h->status_msg, sizeof(h->status_msg), "%s", reason);
    ui_render(h);
    flush_display_updates(h);
    flush_audio_stream(h);
    send_end_frame(h);
}

static void net_flash_send_half(UnBoot6Host *h)
{
    uint32_t block_start = h->net_dl_offset - (uint32_t)h->net_dl_buf_fill;
    uint16_t page = (uint16_t)((block_start - 512u) / 256u) + (uint16_t)h->net_dl_page_half;
    const uint8_t *page_ptr = h->net_dl_buf + (size_t)h->net_dl_page_half * 256u;
    if (page >= BL6_MAX_FLASH_PAGES || (uint32_t)page * 256u >= h->net_dl_prog_size) {
        /* Remaining bytes in padded transfer are 0xFF padding; continue CRC32 check */
        h->net_dl_page_half = 0u;
        while (h->net_dl_offset < h->net_dl_total) {
            int got = net_dl_fetch_block(h);
            if (got <= 0) {
                net_dl_abort(h, "NET DOWNLOAD FAILED");
                return;
            }
            h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->net_dl_buf, (size_t)got);
            h->net_dl_offset += (uint32_t)got;
        }
        uint32_t final_crc = h->net_dl_crc ^ 0xFFFFFFFFu;
        const UnBoot6OnlineEntry *oe = &h->online[h->net_dl_idx];
        if (oe->crc32 != 0u && final_crc != oe->crc32) {
            net_dl_abort(h, "CRC32 MISMATCH - ABORTED");
            return;
        }
        h->net_dl_ok = 1u;
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        send_boot_app(h);
        return;
    }

    uint16_t crc = un_boot6_crc16(0u, page_ptr, 256u);
    uint8_t hdr[2] = { BL6_OP_FLASH_PAGE, (uint8_t)page };
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);
    uint8_t px = (uint8_t)(((uint32_t)page * 228u) / ((h->net_dl_prog_size + 255u) / 256u));
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = px;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_PROGRESS_PX), &px, 1u);

    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, page_ptr, 256u);
    tx_bytes(h, crc_le, sizeof(crc_le));
    h->state = BL6_STATE_WAIT_FLASH_PAGE;
    h->rx_len = 0;
    h->rx_need = 2u;
}

static void net_flash_step_block(UnBoot6Host *h)
{
    if (h->net_dl_offset == 0u) {
        /* Fetch & validate 512-byte .UZE header first */
        int got = net_dl_fetch_block(h);
        if (got != 512 || memcmp(h->net_dl_buf, "UZEBOX", 6u) != 0) {
            net_dl_abort(h, "INVALID REMOTE .UZE HEADER");
            return;
        }
        h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->net_dl_buf, 512u);
        h->net_dl_offset = 512u;
        uint32_t psz = rd_le32(h->net_dl_buf + 8u);
        uint32_t dep_len = rd_le32(h->net_dl_buf + 0x195u);
        if (psz == 0u || psz > (uint32_t)BL6_MAX_FLASH_PAGES * 256u) {
            net_dl_abort(h, "REMOTE ROM SIZE > 60K");
            return;
        }
        if (dep_len != 0u) {
            net_dl_abort(h, "HAS EXTRA DATA - USE SAVE-SD");
            return;
        }
        h->net_dl_prog_size = psz;
    }

    if (h->net_dl_offset >= h->net_dl_total) {
        uint32_t final_crc = h->net_dl_crc ^ 0xFFFFFFFFu;
        const UnBoot6OnlineEntry *oe = &h->online[h->net_dl_idx];
        if (oe->crc32 != 0u && final_crc != oe->crc32) {
            net_dl_abort(h, "CRC32 MISMATCH - ABORTED");
            return;
        }
        h->net_dl_ok = 1u;
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        send_boot_app(h);
        return;
    }

    int got = net_dl_fetch_block(h);
    if (got <= 0) {
        net_dl_abort(h, "NET DOWNLOAD FAILED");
        return;
    }
    h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->net_dl_buf, (size_t)got);
    h->net_dl_buf_fill = (uint16_t)got;
    h->net_dl_offset += (uint32_t)got;
    h->net_dl_page_half = 0u;
    net_flash_send_half(h);
}

static void net_sd_send_one_sector(UnBoot6Host *h, uint32_t lba, const uint8_t *sec)
{
    uint8_t hdr[6];
    hdr[0] = BL6_OP_SD_WRITE;
    wr_le32(hdr + 1u, lba);
    hdr[5] = 1u;
    uint16_t crc = un_boot6_crc16(0u, sec, 512u);
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);
    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, sec, 512u);
    tx_bytes(h, crc_le, sizeof(crc_le));
    h->state = BL6_STATE_WAIT_SD_WRITE;
    h->rx_len = 0;
    h->rx_need = 2u;
}

static void format_83_dir_name(uint8_t dst11[11], const char *filename)
{
    memset(dst11, ' ', 11u);
    size_t i = 0u;
    const char *p = filename;
    while (*p && *p != '.' && i < 8u) {
        unsigned char c = (unsigned char)*p++;
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32u);
        dst11[i++] = c;
    }
    if (*p == '.') {
        p++;
        size_t e = 0u;
        while (*p && e < 3u) {
            unsigned char c = (unsigned char)*p++;
            if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32u);
            dst11[8u + e++] = c;
        }
    }
}

static void net_sd_write_next_data_sector(UnBoot6Host *h)
{
    if (h->net_dl_offset >= h->net_dl_total) {
        uint32_t final_crc = h->net_dl_crc ^ 0xFFFFFFFFu;
        const UnBoot6OnlineEntry *oe = &h->online[h->net_dl_idx];
        if (oe->crc32 != 0u && final_crc != oe->crc32) {
            net_dl_abort(h, "SD DL CRC32 MISMATCH");
            return;
        }
        /* Data verified! Now atomically commit FAT chain & root directory entry */
        if (h->sd_inst_is_new) {
            /* Write updated FAT sector first, then read root dir to insert 8.3 entry */
            h->phase = BL6_PHASE_NET_SD_WRITE_FAT;
            net_sd_send_one_sector(h, h->fat_cur_lba, h->fat_sec_buf);
        } else {
            /* Update existing directory entry size */
            h->phase = BL6_PHASE_NET_SD_DIR_READ;
            send_sd_read(h, h->sd_inst_dir_lba);
        }
        return;
    }
    if (h->sd_inst_clus_pos >= h->sd_inst_clus_count) {
        net_dl_abort(h, "SD CLUSTER CHAIN SHORT");
        return;
    }
    int got = net_dl_fetch_block(h);
    if (got <= 0) {
        net_dl_abort(h, "NET SD DOWNLOAD FAILED");
        return;
    }
    h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->net_dl_buf, (size_t)got);
    h->net_dl_offset += (uint32_t)got;

    uint32_t lba = cluster_to_lba(h, h->sd_inst_clusters[h->sd_inst_clus_pos]) +
                   (uint32_t)h->sd_inst_sec_in_clus;
    h->sd_inst_sec_in_clus++;
    if (h->sd_inst_sec_in_clus >= h->sec_per_clus) {
        h->sd_inst_sec_in_clus = 0u;
        h->sd_inst_clus_pos++;
    }
    uint8_t px = (uint8_t)(((uint64_t)h->net_dl_offset * 228u) / h->net_dl_total);
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = px;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_PROGRESS_PX), &px, 1u);
    net_sd_send_one_sector(h, lba, h->net_dl_buf);
}

bool un_boot6_start_online_download(UnBoot6Host *h, uint8_t online_idx,
                                    bool to_sd, bool auto_boot)
{
    if (!h || online_idx >= h->online_count) {
        return false;
    }
    const UnBoot6OnlineEntry *oe = &h->online[online_idx];
    if (oe->size == 0u) {
        return false;
    }
    if (to_sd && (!h->sd_ok || h->sec_per_clus == 0u)) {
        return false;
    }
    h->net_dl_idx = online_idx;
    h->net_dl_to_sd = to_sd ? 1u : 0u;
    h->net_dl_auto_boot = auto_boot ? 1u : 0u;
    h->net_dl_offset = 0u;
    h->net_dl_total = oe->size;
    h->net_dl_crc = 0xFFFFFFFFu;
    h->net_dl_prog_size = 0u;
    h->net_dl_page_half = 0u;
    h->net_dl_ok = 0u;
    h->net_dl_err = 0u;
    h->net_t5_win_active = 0u;
    h->net_t5_win_end = 0u;
    h->flash_written = 0u;
    h->flash_unchanged = 0u;

    if (!to_sd) {
        h->phase = BL6_PHASE_NET_FLASH;
    } else {
        uint32_t clus_bytes = (uint32_t)h->sec_per_clus * 512u;
        uint32_t need = (oe->size + clus_bytes - 1u) / clus_bytes;
        if (need == 0u || need > 64u) {
            return false;
        }
        h->sd_inst_clus_need = (uint8_t)need;
        h->sd_inst_clus_count = 0u;
        h->sd_inst_clus_pos = 0u;
        h->sd_inst_sec_in_clus = 0u;
        h->sd_inst_fat_scan_idx = 0u;
        if (oe->local_idx != 0xFFu) {
            h->sd_inst_is_new = 0u;
            h->sd_inst_clusters[0] = h->roms[oe->local_idx].cluster;
            h->sd_inst_clus_count = 1u;
            h->sd_inst_dir_lba = h->roms[oe->local_idx].dir_lba;
            h->sd_inst_dir_slot = h->roms[oe->local_idx].dir_slot;
        } else {
            h->sd_inst_is_new = 1u;
            h->sd_inst_dir_lba = h->is_fat32 ? cluster_to_lba(h, h->root_clus) : h->root_lba;
            h->sd_inst_dir_slot = 0u;
        }
        h->phase = BL6_PHASE_NET_SD_FAT_READ;
    }
    return true;
}

static void handle_ui_input(UnBoot6Host *h)
{
    uint16_t pressed = (uint16_t)(h->joy_cur & (uint16_t)(~h->joy_prev));
    bool dirty = false;

    /* SNES mouse handling when bit 15 is set */
    if (h->joy_cur & BL6_MOUSE_SIG_BIT) {
        h->mouse_active = 1u;
        int dy_mag = (int)((h->ext_cur >> 8) & 0x7Fu);
        int dx_mag = (int)(h->ext_cur & 0x7Fu);
        int dy = (h->ext_cur & 0x8000u) ? -dy_mag : dy_mag;
        int dx = (h->ext_cur & 0x0080u) ? -dx_mag : dx_mag;
        if (dx != 0 || dy != 0) {
            h->mouse_x = (int16_t)(h->mouse_x + dx);
            h->mouse_y = (int16_t)(h->mouse_y + dy);
            if (h->mouse_x < 0) h->mouse_x = 0;
            if (h->mouse_x > 269) h->mouse_x = 269;
            if (h->mouse_y < 0) h->mouse_y = 0;
            if (h->mouse_y > 191) h->mouse_y = 191;
            dirty = true;
        }
        if (pressed & BL6_MOUSE_BTN_L) {
            uint8_t row = (uint8_t)(h->mouse_y / 8);
            if (row >= 2u && row < 2u + BL6_LIST_VISIBLE_ROWS) {
                uint8_t idx = (uint8_t)(h->scroll_top + (row - 2u));
                if (idx < h->rom_count) {
                    if (idx == h->sel_idx) {
                        send_boot_sd(h, h->roms[idx].cluster);
                        return;
                    }
                    h->sel_idx = idx;
                    un_boot6_play_sfx(h, BL6_SFX_MOVE);
                    dirty = true;
                }
            }
        }
        if (pressed & BL6_MOUSE_BTN_R) {
            send_boot_app(h);
            return;
        }
    } else {
        /* Standard SNES joypad navigation */
        if (pressed & (BL6_BTN_LEFT | BL6_BTN_RIGHT)) {
            if (h->view_mode == BL6_VIEW_SD) {
                h->view_mode = BL6_VIEW_ONLINE;
                if (!h->online_synced && !h->t5_catalog_active) {
                    (void)un_boot6_sync_online(h);
                }
            } else {
                h->view_mode = BL6_VIEW_SD;
            }
            un_boot6_play_sfx(h, BL6_SFX_MOVE);
            dirty = true;
        } else if (h->view_mode == BL6_VIEW_ONLINE) {
            if ((pressed & BL6_BTN_DOWN) && h->online_count > 0) {
                h->online_sel_idx = (uint8_t)((h->online_sel_idx + 1u) % h->online_count);
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if ((pressed & BL6_BTN_UP) && h->online_count > 0) {
                h->online_sel_idx = (h->online_sel_idx == 0u) ? (uint8_t)(h->online_count - 1u)
                                                              : (uint8_t)(h->online_sel_idx - 1u);
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if ((pressed & (BL6_BTN_START | BL6_BTN_A)) && h->online_count > 0) {
                if (un_boot6_start_online_download(h, h->online_sel_idx, false, true)) {
                    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
                    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
                    send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
                    net_flash_step_block(h);
                    return;
                }
            }
            if ((pressed & BL6_BTN_X) && h->online_count > 0) {
                if (un_boot6_start_online_download(h, h->online_sel_idx, true, false)) {
                    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
                    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
                    send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
                    h->fat_cur_lba = h->fat_lba;
                    send_sd_read(h, h->fat_cur_lba);
                    return;
                }
            }
            if (pressed & BL6_BTN_B) {
                h->view_mode = BL6_VIEW_SD;
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if (pressed & BL6_BTN_Y) {
                (void)un_boot6_sync_online(h);
                dirty = true;
            }
        } else {
            if ((pressed & BL6_BTN_DOWN) && h->rom_count > 0) {
                h->sel_idx = (uint8_t)((h->sel_idx + 1u) % h->rom_count);
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if ((pressed & BL6_BTN_UP) && h->rom_count > 0) {
                h->sel_idx = (h->sel_idx == 0u) ? (uint8_t)(h->rom_count - 1u)
                                                : (uint8_t)(h->sel_idx - 1u);
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if ((pressed & BL6_BTN_SR) && h->rom_count > 0) {
                uint8_t next = (uint8_t)(h->sel_idx + BL6_LIST_VISIBLE_ROWS);
                h->sel_idx = (next < h->rom_count) ? next : (uint8_t)(h->rom_count - 1u);
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if ((pressed & BL6_BTN_SL) && h->rom_count > 0) {
                h->sel_idx = (h->sel_idx > BL6_LIST_VISIBLE_ROWS)
                                 ? (uint8_t)(h->sel_idx - BL6_LIST_VISIBLE_ROWS)
                                 : 0u;
                un_boot6_play_sfx(h, BL6_SFX_MOVE);
                dirty = true;
            }
            if ((pressed & (BL6_BTN_START | BL6_BTN_A)) && h->rom_count > 0) {
                const UnBoot6RomEntry *re = &h->roms[h->sel_idx];
                if (h->auto_update && re->update_avail && re->online_idx != 0xFFu &&
                    un_boot6_start_online_download(h, re->online_idx, true, true)) {
                    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
                    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
                    send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
                    h->fat_cur_lba = h->fat_lba;
                    send_sd_read(h, h->fat_cur_lba);
                    return;
                }
                send_boot_sd(h, re->cluster);
                return;
            }
            if ((pressed & BL6_BTN_X) && h->rom_count > 0) {
                const UnBoot6RomEntry *re = &h->roms[h->sel_idx];
                if (re->online_idx != 0xFFu &&
                    un_boot6_start_online_download(h, re->online_idx, true, false)) {
                    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
                    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
                    send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
                    h->fat_cur_lba = h->fat_lba;
                    send_sd_read(h, h->fat_cur_lba);
                    return;
                }
            }
            if (pressed & BL6_BTN_B) {
                send_boot_app(h);
                return;
            }
            if (pressed & BL6_BTN_SELECT) {
                h->boot_pref_val = h->boot_pref_val ? 0u : 1u;
                h->boot_pref_dirty = 1u;
                un_boot6_play_sfx(h, BL6_SFX_CONFIRM);
                send_eeprom_rw(h, 1u, BL6_EEPROM_BOOT_ADDR, h->boot_pref_val);
                return;
            }
            if (pressed & BL6_BTN_Y) {
                h->rom_count = 0;
                h->sel_idx = 0;
                h->scroll_top = 0;
                h->online_synced = 0u;
                h->phase = BL6_PHASE_INIT;
                send_sd_init(h);
                return;
            }
        }
    }

    if (h->t5_catalog_active && poll_tunnel5_catalog(h)) {
        dirty = true;
    }

    if (dirty || h->vram_dirty || h->ctrl_dirty || !h->theme_sent) {
        if (dirty) {
            if (h->view_mode == BL6_VIEW_SD && maybe_start_icon_load(h)) {
                return;
            }
            ui_render(h);
        }
        flush_display_updates(h);
    }
    flush_audio_stream(h);
    send_end_frame(h);
}

static void on_tick_received(UnBoot6Host *h)
{
    h->avr_flags = h->rx_buf[1];
    h->joy_prev = h->joy_cur;
    h->joy_cur = rd_le16(h->rx_buf + 2);
    h->ext_cur = rd_le16(h->rx_buf + 4);
    h->audio_rd_pair = h->rx_buf[6];

    /* Pending online direct-flash or SD-install request */
    if (h->phase == BL6_PHASE_NET_FLASH) {
        h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        net_flash_step_block(h);
        return;
    }
    if (h->phase == BL6_PHASE_NET_SD_FAT_READ) {
        h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        h->fat_cur_lba = h->fat_lba;
        send_sd_read(h, h->fat_cur_lba);
        return;
    }

    /* Pending direct ROM flash request */
    if (h->phase == BL6_PHASE_FLASH_ROM) {
        h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        send_next_flash_page(h);
        return;
    }

    /* Pending multi-sector SD write request */
    if (h->phase == BL6_PHASE_SD_WRITE_STREAM) {
        uint8_t hdr[6];
        hdr[0] = BL6_OP_SD_WRITE;
        wr_le32(hdr + 1, h->sdw_lba);
        hdr[5] = h->sdw_remaining;
        tx_bytes(h, hdr, sizeof(hdr));
        send_next_sd_write_sector(h);
        return;
    }

    if (h->phase == BL6_PHASE_INIT) {
        send_sd_init(h);
        return;
    }

    if (h->phase == BL6_PHASE_UI) {
        handle_ui_input(h);
        return;
    }

    send_end_frame(h);
}

static void on_reply_complete(UnBoot6Host *h)
{
    switch (h->state) {
    case BL6_STATE_WAIT_TICK:
        on_tick_received(h);
        break;

    case BL6_STATE_WAIT_SD_INIT: {
        uint8_t rc = h->rx_buf[1];
        h->sd_flags = h->rx_buf[2];
        h->sd_ok = (rc == 0u) ? 1u : 0u;
        if (h->sd_ok) {
            h->phase = BL6_PHASE_SCAN_MBR;
            send_sd_read(h, 0u);
        } else {
            h->rom_count = 0;
            h->phase = BL6_PHASE_READ_BOOT_PREF;
            send_eeprom_rw(h, 0u, BL6_EEPROM_BOOT_ADDR, 0u);
        }
        break;
    }

    case BL6_STATE_WAIT_SD_READ: {
        uint8_t rc = h->rx_buf[1];
        if (rc != 0u) {
            if (h->phase == BL6_PHASE_LOAD_ICON) {
                h->roms[h->sel_idx].has_icon = 0u;
                h->phase = BL6_PHASE_UI;
                ui_render(h);
                flush_display_updates(h);
                flush_audio_stream(h);
                send_end_frame(h);
            } else {
                finish_sd_scan(h);
            }
            break;
        }
        const uint8_t *sec = h->rx_buf + 2;
        uint16_t rx_crc = rd_le16(h->rx_buf + 514);
        uint16_t calc_crc = un_boot6_crc16(0u, sec, 512u);
        if (rx_crc != calc_crc) {
            if (h->phase == BL6_PHASE_LOAD_ICON) {
                h->roms[h->sel_idx].has_icon = 0u;
                h->phase = BL6_PHASE_UI;
                ui_render(h);
                flush_display_updates(h);
                flush_audio_stream(h);
                send_end_frame(h);
            } else {
                snprintf(h->status_msg, sizeof(h->status_msg), "SD READ CRC ERROR");
                finish_sd_scan(h);
            }
            break;
        }

        if (h->phase == BL6_PHASE_SCAN_MBR) {
            if (parse_fat_vbr(h, sec, 0u)) {
                h->scan_lba = h->is_fat32 ? cluster_to_lba(h, h->root_clus) : h->root_lba;
                h->scan_sec_idx = 0u;
                h->phase = BL6_PHASE_SCAN_ROOT;
                send_sd_read(h, h->scan_lba);
            } else if (rd_le16(sec + 510) == 0xAA55u) {
                uint32_t p_lba = rd_le32(sec + 446u + 8u);
                if (p_lba > 0u) {
                    h->part_lba = p_lba;
                    h->phase = BL6_PHASE_SCAN_VBR;
                    send_sd_read(h, p_lba);
                } else {
                    finish_sd_scan(h);
                }
            } else {
                finish_sd_scan(h);
            }
        } else if (h->phase == BL6_PHASE_SCAN_VBR) {
            if (parse_fat_vbr(h, sec, h->part_lba)) {
                h->scan_lba = h->is_fat32 ? cluster_to_lba(h, h->root_clus) : h->root_lba;
                h->scan_sec_idx = 0u;
                h->phase = BL6_PHASE_SCAN_ROOT;
                send_sd_read(h, h->scan_lba);
            } else {
                finish_sd_scan(h);
            }
        } else if (h->phase == BL6_PHASE_SCAN_ROOT) {
            memcpy(h->scan_dir_sec, sec, 512u);
            h->scan_entry_idx = 0u;
            scan_next_dir_entry(h);
        } else if (h->phase == BL6_PHASE_SCAN_UZE_HDR) {
            if (memcmp(sec, "UZEBOX", 6u) == 0u) {
                UnBoot6RomEntry *slot = &h->roms[h->rom_count];
                slot->prog_size = rd_le32(sec + 8u);
                slot->year = rd_le16(sec + 12u);
                if (sec[14] >= 0x20u && sec[14] <= 0x7Eu) {
                    trim_copy(slot->name, sizeof(slot->name), sec + 14u, 32u);
                }
                trim_copy(slot->author, sizeof(slot->author), sec + 46u, 32u);
                /* Check if 16x16 RGB332 icon at header offset 0x4E is non-blank */
                uint8_t nonzero = 0u;
                for (size_t i = 0; i < 256u; ++i) {
                    if (sec[0x4Eu + i] != 0u) {
                        nonzero = 1u;
                        break;
                    }
                }
                slot->has_icon = nonzero;
                h->rom_count++;
            }
            scan_next_dir_entry(h);
        } else if (h->phase == BL6_PHASE_NET_SD_FAT_READ) {
            memcpy(h->fat_sec_buf, sec, 512u);
            if (!h->sd_inst_is_new) {
                /* Follow existing cluster chain inside FAT sector 0 (FAT16/FAT32) */
                while (h->sd_inst_clus_count < h->sd_inst_clus_need) {
                    uint32_t cur = h->sd_inst_clusters[h->sd_inst_clus_count - 1u];
                    uint32_t nxt = 0u;
                    if (h->is_fat32) {
                        if (cur >= 128u) break;
                        nxt = rd_le32(h->fat_sec_buf + cur * 4u) & 0x0FFFFFFFu;
                        if (nxt >= 0x0FFFFFF8u || nxt < 2u) break;
                    } else {
                        if (cur >= 256u) break;
                        nxt = rd_le16(h->fat_sec_buf + cur * 2u);
                        if (nxt >= 0xFFF8u || nxt < 2u) break;
                    }
                    h->sd_inst_clusters[h->sd_inst_clus_count++] = nxt;
                }
                /* If existing file is shorter than update, allocate extra clusters in FAT */
                if (h->sd_inst_clus_count < h->sd_inst_clus_need) {
                    uint32_t max_ent = h->is_fat32 ? 128u : 256u;
                    for (uint32_t c = 2u; c < max_ent && h->sd_inst_clus_count < h->sd_inst_clus_need; ++c) {
                        uint32_t v = h->is_fat32 ? (rd_le32(h->fat_sec_buf + c * 4u) & 0x0FFFFFFFu)
                                                 : (uint32_t)rd_le16(h->fat_sec_buf + c * 2u);
                        if (v == 0u) {
                            uint32_t prev = h->sd_inst_clusters[h->sd_inst_clus_count - 1u];
                            if (h->is_fat32) {
                                wr_le32(h->fat_sec_buf + prev * 4u, c);
                                wr_le32(h->fat_sec_buf + c * 4u, 0x0FFFFFFFu);
                            } else {
                                wr_le16(h->fat_sec_buf + prev * 2u, (uint16_t)c);
                                wr_le16(h->fat_sec_buf + c * 2u, 0xFFFFu);
                            }
                            h->sd_inst_clusters[h->sd_inst_clus_count++] = c;
                            h->sd_inst_is_new = 1u; /* Must flush updated FAT sector! */
                        }
                    }
                }
            } else {
                /* Allocate brand-new cluster chain inside FAT sector 0 */
                uint32_t max_ent = h->is_fat32 ? 128u : 256u;
                for (uint32_t c = 2u; c < max_ent && h->sd_inst_clus_count < h->sd_inst_clus_need; ++c) {
                    uint32_t v = h->is_fat32 ? (rd_le32(h->fat_sec_buf + c * 4u) & 0x0FFFFFFFu)
                                             : (uint32_t)rd_le16(h->fat_sec_buf + c * 2u);
                    if (v == 0u) {
                        if (h->sd_inst_clus_count > 0u) {
                            uint32_t prev = h->sd_inst_clusters[h->sd_inst_clus_count - 1u];
                            if (h->is_fat32) {
                                wr_le32(h->fat_sec_buf + prev * 4u, c);
                            } else {
                                wr_le16(h->fat_sec_buf + prev * 2u, (uint16_t)c);
                            }
                        }
                        if (h->is_fat32) {
                            wr_le32(h->fat_sec_buf + c * 4u, 0x0FFFFFFFu);
                        } else {
                            wr_le16(h->fat_sec_buf + c * 2u, 0xFFFFu);
                        }
                        h->sd_inst_clusters[h->sd_inst_clus_count++] = c;
                    }
                }
            }
            if (h->sd_inst_clus_count < h->sd_inst_clus_need) {
                net_dl_abort(h, "NO FREE SD CLUSTERS");
                break;
            }
            h->phase = BL6_PHASE_NET_SD_WRITE_DATA;
            net_sd_write_next_data_sector(h);
        } else if (h->phase == BL6_PHASE_NET_SD_DIR_READ) {
            memcpy(h->sd_inst_dir_buf, sec, 512u);
            const UnBoot6OnlineEntry *oe = &h->online[h->net_dl_idx];
            uint8_t slot = h->sd_inst_dir_slot;
            if (oe->local_idx == 0xFFu) {
                /* Find first empty (0x00) or deleted (0xE5) slot */
                slot = 0xFFu;
                for (uint8_t i = 0u; i < 16u; ++i) {
                    uint8_t b0 = h->sd_inst_dir_buf[(size_t)i * 32u];
                    if (b0 == 0x00u || b0 == 0xE5u) {
                        slot = i;
                        break;
                    }
                }
                if (slot == 0xFFu) {
                    net_dl_abort(h, "ROOT DIR FULL");
                    break;
                }
                uint8_t *ent = h->sd_inst_dir_buf + (size_t)slot * 32u;
                memset(ent, 0, 32u);
                format_83_dir_name(ent, oe->filename);
                ent[11] = 0x20u; /* Archive attribute */
                wr_le16(ent + 20u, (uint16_t)(h->sd_inst_clusters[0] >> 16));
                wr_le16(ent + 26u, (uint16_t)(h->sd_inst_clusters[0] & 0xFFFFu));
                wr_le32(ent + 28u, oe->size);
            } else {
                uint8_t *ent = h->sd_inst_dir_buf + (size_t)slot * 32u;
                wr_le32(ent + 28u, oe->size);
            }
            h->phase = BL6_PHASE_NET_SD_DIR_WRITE;
            net_sd_send_one_sector(h, h->sd_inst_dir_lba, h->sd_inst_dir_buf);
        } else if (h->phase == BL6_PHASE_LOAD_ICON) {
            if (memcmp(sec, "UZEBOX", 6u) == 0u) {
                memcpy(h->icon_buf, sec + 0x4Eu, 256u);
                h->icon_loaded_idx = h->sel_idx;
                h->icon_dirty = 1u;
            } else {
                h->roms[h->sel_idx].has_icon = 0u;
            }
            h->phase = BL6_PHASE_UI;
            ui_render(h);
            flush_display_updates(h);
            flush_audio_stream(h);
            send_end_frame(h);
        } else {
            send_end_frame(h);
        }
        break;
    }

    case BL6_STATE_WAIT_SD_WRITE: {
        uint8_t rc = h->rx_buf[1];
        h->sdw_status = rc;
        if (h->phase == BL6_PHASE_NET_SD_WRITE_DATA) {
            if (rc != 0u) {
                net_dl_abort(h, "SD WRITE ERROR");
                break;
            }
            net_sd_write_next_data_sector(h);
            break;
        }
        if (h->phase == BL6_PHASE_NET_SD_WRITE_FAT) {
            if (rc != 0u) {
                net_dl_abort(h, "FAT WRITE ERROR");
                break;
            }
            h->phase = BL6_PHASE_NET_SD_DIR_READ;
            send_sd_read(h, h->sd_inst_dir_lba);
            break;
        }
        if (h->phase == BL6_PHASE_NET_SD_DIR_WRITE) {
            if (rc != 0u) {
                net_dl_abort(h, "DIR WRITE ERROR");
                break;
            }
            h->net_dl_ok = 1u;
            h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
            if (h->net_dl_auto_boot) {
                send_boot_sd(h, h->sd_inst_clusters[0]);
                break;
            }
            h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
            un_boot6_play_sfx(h, BL6_SFX_CONFIRM);
            snprintf(h->status_msg, sizeof(h->status_msg), "SAVED %.12s TO SD",
                     h->online[h->net_dl_idx].filename);
            /* Rescan SD so new/updated ROM appears immediately with OK badge */
            h->rom_count = 0u;
            h->sel_idx = 0u;
            h->scroll_top = 0u;
            h->phase = BL6_PHASE_INIT;
            send_sd_init(h);
            break;
        }
        if (rc != 0u) {
            h->sdw_remaining = 0u;
            h->sdw_done = 1u;
            h->phase = BL6_PHASE_UI;
            snprintf(h->status_msg, sizeof(h->status_msg), "SD WRITE FAILED (RC=%u)", (unsigned)rc);
            ui_render(h);
            flush_display_updates(h);
            send_end_frame(h);
            break;
        }
        h->sdw_data += 512u;
        h->sdw_lba++;
        h->sdw_remaining--;
        if (h->sdw_remaining > 0u) {
            send_next_sd_write_sector(h);
        } else {
            h->sdw_done = 1u;
            h->phase = BL6_PHASE_UI;
            snprintf(h->status_msg, sizeof(h->status_msg), "SD WRITE COMPLETE");
            ui_render(h);
            flush_display_updates(h);
            send_end_frame(h);
        }
        break;
    }

    case BL6_STATE_WAIT_FLASH_PAGE: {
        uint8_t rc = h->rx_buf[1];
        if (h->phase == BL6_PHASE_NET_FLASH) {
            if (rc == 1u) {
                h->flash_written++;
            } else if (rc == 3u) {
                h->flash_unchanged++;
            } else {
                net_dl_abort(h, "NET FLASH PAGE FAILED");
                break;
            }
            if (h->net_dl_page_half == 0u) {
                h->net_dl_page_half = 1u;
                net_flash_send_half(h);
            } else {
                net_flash_step_block(h);
            }
            break;
        }
        if (rc == 1u) {
            h->flash_written++;
            h->flash_cur_page++;
            send_next_flash_page(h);
        } else if (rc == 3u) {
            h->flash_unchanged++;
            h->flash_cur_page++;
            send_next_flash_page(h);
        } else {
            h->flash_err = 1u;
            h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
            h->phase = BL6_PHASE_UI;
            snprintf(h->status_msg, sizeof(h->status_msg), "FLASH FAILED AT PAGE %u",
                     (unsigned)h->flash_cur_page);
            ui_render(h);
            flush_display_updates(h);
            send_end_frame(h);
        }
        break;
    }

    case BL6_STATE_WAIT_EEPROM: {
        uint8_t rc = h->rx_buf[1];
        if (rc == 0u) {
            h->boot_pref_val = h->rx_buf[2];
        }
        h->boot_pref_dirty = 0u;
        if (!h->online_synced && !h->t5_catalog_active &&
            (h->io.http_get_range || (h->io.tunnel5_send && h->io.tunnel5_recv))) {
            (void)un_boot6_sync_online(h);
        } else if (h->online_synced) {
            reconcile_online_catalog(h);
        }
        if (!h->boot_sfx_played) {
            h->boot_sfx_played = 1u;
            un_boot6_play_sfx(h, BL6_SFX_BOOT);
        }
        if (h->view_mode == BL6_VIEW_SD && maybe_start_icon_load(h)) {
            break;
        }
        h->phase = BL6_PHASE_UI;
        ui_render(h);
        flush_display_updates(h);
        flush_audio_stream(h);
        send_end_frame(h);
        break;
    }

    case BL6_STATE_WAIT_BOOT_ACK: {
        uint8_t reason = h->pending_boot_reason;
        h->state = BL6_STATE_RELEASED;
        if (h->io.set_baud) {
            h->io.set_baud(h->io.ctx, BL6_BAUD_PROBE);
        }
        if (h->io.on_release) {
            h->io.on_release(h->io.ctx, reason);
        }
        break;
    }

    default:
        break;
    }
}

void un_boot6_init(UnBoot6Host *h, const UnBoot6Io *io, uint8_t baud_cfg)
{
    memset(h, 0, sizeof(*h));
    if (io) {
        h->io = *io;
    }
    h->baud_cfg = (baud_cfg <= BL6_BAUD_CFG_3580K) ? baud_cfg : BL6_BAUD_CFG_1790K;
    h->state = BL6_STATE_PROBE;
    h->phase = BL6_PHASE_INIT;
    h->icon_loaded_idx = 0xFFu;
    h->ui_ctrl[BL6_CTRL_ICON_Y] = 0xFFu;
    h->ui_ctrl[BL6_CTRL_HL_LINE] = 0xFFu;
    h->ui_ctrl[BL6_CTRL_HL_COLOR] = 0x11u;
    h->mouse_x = 135;
    h->mouse_y = 96;
}

bool un_boot6_start_flash_rom(UnBoot6Host *h, uint32_t prog_size)
{
    if (!h || prog_size == 0u || prog_size > (uint32_t)BL6_MAX_FLASH_PAGES * 256u) {
        return false;
    }
    h->flash_total_pages = (uint16_t)((prog_size + 255u) / 256u);
    h->flash_cur_page = 0u;
    h->flash_written = 0u;
    h->flash_unchanged = 0u;
    h->flash_err = 0u;
    h->phase = BL6_PHASE_FLASH_ROM;
    return true;
}

bool un_boot6_start_sd_write(UnBoot6Host *h, uint32_t lba, const uint8_t *sectors, uint8_t count)
{
    if (!h || !sectors || count == 0u) {
        return false;
    }
    h->sdw_lba = lba;
    h->sdw_data = sectors;
    h->sdw_remaining = count;
    h->sdw_status = 0u;
    h->sdw_done = 0u;
    h->phase = BL6_PHASE_SD_WRITE_STREAM;
    return true;
}

void un_boot6_feed(UnBoot6Host *h, const uint8_t *data, size_t len)
{
    static const uint8_t k_probe[4] = { BL6_PROBE_ESC, 'B', 'L', '6' };

    for (size_t i = 0; i < len; ++i) {
        uint8_t b = data[i];

        if (h->state == BL6_STATE_RELEASED) {
            return;
        }

        if (h->state == BL6_STATE_PROBE) {
            if (b == k_probe[h->probe_pos]) {
                h->probe_pos++;
                if (h->probe_pos == 4u) {
                    uint8_t ack[4] = { BL6_PROBE_ESC, 'U', 'N', h->baud_cfg };
                    tx_bytes(h, ack, sizeof(ack));
                    if (h->io.set_baud) {
                        h->io.set_baud(h->io.ctx, un_boot6_baud_rate(h->baud_cfg));
                    }
                    h->probe_pos = 0u;
                    h->state = BL6_STATE_WAIT_TICK;
                    h->rx_len = 0u;
                    h->rx_need = BL6_TICK_LEN;
                }
            } else {
                h->probe_pos = (b == BL6_PROBE_ESC) ? 1u : 0u;
            }
            continue;
        }

        /* Synchronize on leading 0xB6 magic for every AVR frame/reply */
        if (h->rx_len == 0u && b != BL6_TICK_MAGIC) {
            continue;
        }

        if (h->rx_len < sizeof(h->rx_buf)) {
            h->rx_buf[h->rx_len++] = b;
        }

        /* OP_SD_READ expands from 2 bytes to 516 bytes when rc == 0 */
        if (h->state == BL6_STATE_WAIT_SD_READ && h->rx_len == 2u && h->rx_buf[1] == 0u) {
            h->rx_need = 516u;
        }

        if (h->rx_len >= h->rx_need) {
            on_reply_complete(h);
            if (h->state == BL6_STATE_RELEASED) {
                return;
            }
        }
    }
}
