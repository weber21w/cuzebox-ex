/*
 * UzeNet Bootloader 6 (ESP8266 Thin-Client) - Portable BL6-RPC v1 Host Module
 *
 * Pure C99, zero static mutable DRAM. Designed to compile identically in:
 *   - ESP8266 custom-firmware (lazily allocated via un_boot6.inc)
 *   - cuzebox-ex emulator
 *   - Standalone PC UART hosts and unit tests
 */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "un_boot6_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(CONFIG_IDF_TARGET_ESP8266) && defined(__XTENSA__)
#  define BL6_ALIGN4 __attribute__((aligned(4)))
static inline uint8_t bl6_ro_u8(const uint8_t *p, uint32_t i) {
    uint32_t w = ((const uint32_t *)(const void *)p)[i >> 2];
    return (uint8_t)(w >> ((i & 3u) << 3));
}
#else
#  define BL6_ALIGN4
#  define bl6_ro_u8(p, i) ((p)[i])
#endif

/* Built-in RGB332 themes (UzeNet Blue + CUzeBox-EX presets: Bootloader, Chill, Rave, Snow,
 * D3thAdd3r, CRT Amber, Uzebox Classic, Neutral) quantized to Uzebox BBGGGRRR (slots 0..5). */
static const uint8_t BL6_ALIGN4 k_theme_pal_fg[9][6] = {
    { 0xFFu, 0x3Fu, 0xF8u, 0x38u, 0xB6u, 0x07u }, /* 0: UzeNet Blue */
    { 0xBFu, 0xFFu, 0x3Fu, 0x3Eu, 0x76u, 0x07u }, /* 1: CUEX Bootloader */
    { 0xF6u, 0xFFu, 0xF8u, 0xB8u, 0xB5u, 0x07u }, /* 2: CUEX Chill */
    { 0xFFu, 0x3Fu, 0xCFu, 0xF8u, 0xDCu, 0x07u }, /* 3: CUEX Rave */
    { 0x48u, 0xFFu, 0x80u, 0x10u, 0x51u, 0x06u }, /* 4: CUEX Snow */
    { 0xFFu, 0xFFu, 0x07u, 0x38u, 0xADu, 0x07u }, /* 5: CUEX D3thAdd3r */
    { 0x37u, 0xFFu, 0x3Fu, 0x3Eu, 0x2Du, 0x07u }, /* 6: CUEX CRT Amber */
    { 0xFFu, 0x3Fu, 0x3Fu, 0x38u, 0xB6u, 0x07u }, /* 7: CUEX Uzebox Classic */
    { 0xDBu, 0xFFu, 0xFFu, 0x38u, 0x92u, 0x07u }  /* 8: CUEX Neutral */
};

static const uint8_t BL6_ALIGN4 k_theme_pal_bg[9][6] = {
    { 0x00u, 0x80u, 0x40u, 0x09u, 0x00u, 0x00u }, /* 0: UzeNet Blue */
    { 0x09u, 0x1Cu, 0x0Au, 0x09u, 0x09u, 0x09u }, /* 1: CUEX Bootloader */
    { 0x48u, 0x99u, 0x50u, 0x48u, 0x48u, 0x48u }, /* 2: CUEX Chill */
    { 0x41u, 0xC4u, 0x42u, 0x41u, 0x41u, 0x41u }, /* 3: CUEX Rave */
    { 0xFFu, 0x89u, 0xF6u, 0xEDu, 0xFFu, 0xFFu }, /* 4: CUEX Snow */
    { 0x00u, 0x04u, 0x01u, 0x00u, 0x00u, 0x00u }, /* 5: CUEX D3thAdd3r */
    { 0x00u, 0x13u, 0x09u, 0x09u, 0x00u, 0x00u }, /* 6: CUEX CRT Amber */
    { 0x01u, 0x05u, 0x02u, 0x01u, 0x01u, 0x01u }, /* 7: CUEX Uzebox Classic */
    { 0x00u, 0x92u, 0x49u, 0x49u, 0x00u, 0x00u }  /* 8: CUEX Neutral */
};

/* Base 7-row 128-glyph font expanded to full 6x8 seamless RAM font by build_default_ram_font() */
static const uint8_t BL6_ALIGN4 k_bl6_font_128[7u * 128u] = {
    0x00u, 0x20u, 0x50u, 0x50u, 0x70u, 0x90u, 0x20u, 0x20u, 0x18u, 0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x10u,
    0x70u, 0x10u, 0x70u, 0x70u, 0x30u, 0xF8u, 0x70u, 0xF8u, 0x70u, 0x70u, 0x00u, 0x00u, 0x18u, 0x00u, 0xC0u, 0x70u,
    0x70u, 0x20u, 0xF0u, 0x70u, 0xF0u, 0xF8u, 0xF8u, 0x70u, 0x88u, 0x70u, 0xF8u, 0x98u, 0x80u, 0x88u, 0x88u, 0x70u,
    0xF0u, 0x70u, 0xF0u, 0x70u, 0xF8u, 0x88u, 0x88u, 0x88u, 0x88u, 0x88u, 0xF8u, 0x38u, 0x80u, 0xE0u, 0x20u, 0x00u,
    0x20u, 0x00u, 0x80u, 0x00u, 0x08u, 0x00u, 0x30u, 0x00u, 0x80u, 0x20u, 0x00u, 0x80u, 0x60u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x40u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x18u, 0x20u, 0xC0u, 0x40u, 0x00u,
    0x20u, 0x00u, 0x00u, 0x20u, 0x20u, 0x20u, 0x20u, 0x00u, 0x20u, 0x20u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xF8u,
    0x00u, 0x00u, 0x00u, 0xF8u, 0x00u, 0x00u, 0x00u, 0x20u, 0x00u, 0x00u, 0x60u, 0x78u, 0x00u, 0x00u, 0x00u, 0x80u,
    0x00u, 0x20u, 0x50u, 0x50u, 0xA8u, 0xB0u, 0x50u, 0x60u, 0x30u, 0x60u, 0xA8u, 0x20u, 0x00u, 0x00u, 0x00u, 0x30u,
    0xD8u, 0x30u, 0x98u, 0x98u, 0x60u, 0x80u, 0xC8u, 0x18u, 0x88u, 0x98u, 0x00u, 0x20u, 0x30u, 0x00u, 0x60u, 0x98u,
    0x88u, 0x70u, 0x88u, 0xC8u, 0x98u, 0x80u, 0x80u, 0xC8u, 0x88u, 0x20u, 0x08u, 0xB0u, 0x80u, 0xD8u, 0xC8u, 0xD8u,
    0x88u, 0xD8u, 0x88u, 0x88u, 0x20u, 0x88u, 0x88u, 0x88u, 0xD8u, 0xD8u, 0x18u, 0x20u, 0xC0u, 0x20u, 0x70u, 0x00u,
    0x30u, 0x00u, 0x80u, 0x00u, 0x08u, 0x00u, 0x48u, 0x70u, 0x80u, 0x00u, 0x70u, 0x80u, 0x20u, 0x00u, 0x00u, 0x00u,
    0xF0u, 0x78u, 0x00u, 0x00u, 0x40u, 0x00u, 0x00u, 0x00u, 0x00u, 0x88u, 0x00u, 0x20u, 0x20u, 0x20u, 0xE8u, 0x00u,
    0x20u, 0x00u, 0x00u, 0x20u, 0x20u, 0x20u, 0x20u, 0x00u, 0x20u, 0x20u, 0x00u, 0x40u, 0x10u, 0x20u, 0x00u, 0xF8u,
    0xF8u, 0xF8u, 0xF8u, 0xF8u, 0x00u, 0x00u, 0x08u, 0x20u, 0xF8u, 0xF8u, 0xF8u, 0xF8u, 0x00u, 0x00u, 0x08u, 0xC0u,
    0x00u, 0x20u, 0x50u, 0xF8u, 0xA0u, 0x20u, 0x50u, 0x40u, 0x20u, 0x20u, 0xF8u, 0x20u, 0x00u, 0x00u, 0x00u, 0x20u,
    0x88u, 0x70u, 0x18u, 0x08u, 0xC0u, 0x80u, 0x80u, 0x30u, 0x88u, 0x88u, 0x20u, 0x00u, 0x60u, 0xF8u, 0x30u, 0x18u,
    0xB8u, 0xD8u, 0x88u, 0x80u, 0x88u, 0x80u, 0x80u, 0x80u, 0x88u, 0x20u, 0x08u, 0xE0u, 0x80u, 0xF8u, 0xE8u, 0x88u,
    0x88u, 0x88u, 0x88u, 0xC0u, 0x20u, 0x88u, 0x88u, 0x88u, 0x70u, 0x70u, 0x30u, 0x20u, 0x40u, 0x20u, 0x50u, 0x00u,
    0x10u, 0x70u, 0xF0u, 0x70u, 0x78u, 0x70u, 0x40u, 0x88u, 0xF0u, 0x70u, 0x10u, 0x98u, 0x20u, 0xF0u, 0xF0u, 0x70u,
    0x88u, 0x88u, 0x70u, 0x70u, 0x40u, 0x88u, 0x88u, 0x88u, 0xD8u, 0x88u, 0xF8u, 0x20u, 0x20u, 0x20u, 0xB8u, 0x00u,
    0x20u, 0x00u, 0x00u, 0x20u, 0x20u, 0x20u, 0x20u, 0x00u, 0x20u, 0x20u, 0xF8u, 0x60u, 0x30u, 0x70u, 0xF8u, 0xF8u,
    0xF8u, 0x00u, 0xE0u, 0xF8u, 0x00u, 0x20u, 0x18u, 0xF8u, 0x88u, 0x98u, 0x88u, 0xA8u, 0x00u, 0x00u, 0x08u, 0xE0u,
    0x00u, 0x20u, 0x00u, 0x50u, 0x70u, 0x60u, 0x60u, 0x00u, 0x20u, 0x20u, 0x70u, 0xF8u, 0x00u, 0xF8u, 0x00u, 0x60u,
    0xA8u, 0xD0u, 0x30u, 0x10u, 0x90u, 0xF0u, 0xF0u, 0x60u, 0x70u, 0x78u, 0x00u, 0x00u, 0xC0u, 0x00u, 0x18u, 0x30u,
    0xA8u, 0x88u, 0xF0u, 0x80u, 0x88u, 0xF0u, 0xF0u, 0xB8u, 0xF8u, 0x20u, 0x08u, 0xC0u, 0x80u, 0xA8u, 0xB8u, 0x88u,
    0xF0u, 0x88u, 0xF0u, 0x70u, 0x20u, 0x88u, 0x88u, 0x88u, 0x20u, 0x20u, 0x60u, 0x20u, 0x60u, 0x20u, 0x00u, 0x00u,
    0x00u, 0x08u, 0x98u, 0xC8u, 0xC8u, 0x88u, 0xE0u, 0x88u, 0x98u, 0x20u, 0x10u, 0xB0u, 0x20u, 0xA8u, 0x98u, 0xD8u,
    0x88u, 0x88u, 0x48u, 0x80u, 0xE0u, 0x88u, 0x88u, 0x88u, 0x70u, 0xC8u, 0x98u, 0x60u, 0x20u, 0x30u, 0x10u, 0xF8u,
    0x20u, 0x38u, 0xE0u, 0x38u, 0xE0u, 0x38u, 0xE0u, 0xF8u, 0xF8u, 0xF8u, 0x00u, 0x70u, 0x70u, 0xF8u, 0x70u, 0xF8u,
    0xF8u, 0x50u, 0xE8u, 0xF8u, 0xF8u, 0x70u, 0xB0u, 0x70u, 0x88u, 0xD8u, 0x88u, 0xF8u, 0x00u, 0x20u, 0x28u, 0xF0u,
    0x00u, 0x20u, 0x00u, 0x50u, 0x28u, 0x40u, 0xA8u, 0x00u, 0x20u, 0x20u, 0xF8u, 0x20u, 0x20u, 0x00u, 0x00u, 0x40u,
    0x88u, 0x10u, 0x60u, 0x08u, 0xF8u, 0x08u, 0x88u, 0xC0u, 0x88u, 0x08u, 0x00u, 0x20u, 0x60u, 0xF8u, 0x30u, 0x20u,
    0xB0u, 0xF8u, 0x88u, 0x80u, 0x88u, 0x80u, 0x80u, 0x88u, 0x88u, 0x20u, 0x08u, 0xE0u, 0x80u, 0x88u, 0x98u, 0x88u,
    0x80u, 0x98u, 0xE0u, 0x18u, 0x20u, 0x88u, 0xD8u, 0xA8u, 0x70u, 0x20u, 0xC0u, 0x20u, 0x20u, 0x20u, 0x00u, 0x00u,
    0x00u, 0x78u, 0x88u, 0x80u, 0x88u, 0xF8u, 0x40u, 0x78u, 0x88u, 0x20u, 0x10u, 0xE0u, 0x20u, 0xA8u, 0x88u, 0x88u,
    0xF0u, 0x78u, 0x40u, 0x70u, 0x40u, 0x88u, 0xD8u, 0xA8u, 0x20u, 0x78u, 0x30u, 0x20u, 0x20u, 0x20u, 0x00u, 0x00u,
    0x20u, 0x20u, 0x20u, 0x00u, 0x00u, 0x20u, 0x20u, 0x20u, 0x00u, 0x20u, 0xF8u, 0x60u, 0x30u, 0x00u, 0x20u, 0xF8u,
    0xF8u, 0x00u, 0xE0u, 0x00u, 0xF8u, 0x20u, 0xE0u, 0x50u, 0x88u, 0xF8u, 0x88u, 0xF8u, 0x00u, 0x20u, 0x28u, 0xF8u,
    0x00u, 0x00u, 0x00u, 0xF8u, 0xA8u, 0xD0u, 0x90u, 0x00u, 0x30u, 0x60u, 0xA8u, 0x20u, 0x60u, 0x00u, 0x20u, 0xC0u,
    0xD8u, 0x10u, 0xC0u, 0x98u, 0x10u, 0x98u, 0xC8u, 0x80u, 0x88u, 0x98u, 0x20u, 0x60u, 0x30u, 0x00u, 0x60u, 0x00u,
    0x80u, 0x88u, 0x88u, 0xC8u, 0x98u, 0x80u, 0x80u, 0xC8u, 0x88u, 0x20u, 0x98u, 0xB0u, 0x80u, 0x88u, 0x88u, 0xD8u,
    0x80u, 0xD8u, 0xB0u, 0x88u, 0x20u, 0xD8u, 0x70u, 0xF8u, 0xD8u, 0x20u, 0x80u, 0x20u, 0x30u, 0x20u, 0x00u, 0x00u,
    0x00u, 0x88u, 0x98u, 0xC8u, 0xC8u, 0x80u, 0x40u, 0x08u, 0x88u, 0x20u, 0x10u, 0xB0u, 0x20u, 0xA8u, 0x88u, 0xD8u,
    0x80u, 0x08u, 0x40u, 0x08u, 0x48u, 0xD8u, 0x70u, 0xF8u, 0x70u, 0x08u, 0x60u, 0x20u, 0x20u, 0x20u, 0x00u, 0x00u,
    0x20u, 0x20u, 0x20u, 0x00u, 0x00u, 0x20u, 0x20u, 0x20u, 0x00u, 0x20u, 0x00u, 0x40u, 0x10u, 0x00u, 0x00u, 0xF8u,
    0xF8u, 0xF8u, 0xF8u, 0x00u, 0xF8u, 0x00u, 0x40u, 0x88u, 0xF8u, 0xF8u, 0xF8u, 0xF8u, 0x80u, 0xA0u, 0xA8u, 0xE0u,
    0x00u, 0x20u, 0x00u, 0x50u, 0x70u, 0x90u, 0x68u, 0x00u, 0x18u, 0xC0u, 0x00u, 0x00u, 0x40u, 0x00u, 0x20u, 0x80u,
    0x70u, 0x78u, 0xF8u, 0x70u, 0x10u, 0x70u, 0x70u, 0x80u, 0x70u, 0x70u, 0x00u, 0x40u, 0x18u, 0x00u, 0xC0u, 0x20u,
    0x70u, 0x88u, 0xF0u, 0x70u, 0xF0u, 0xF8u, 0x80u, 0x78u, 0x88u, 0x70u, 0x70u, 0x98u, 0xF8u, 0x88u, 0x88u, 0x70u,
    0x80u, 0x78u, 0x98u, 0x70u, 0x20u, 0x70u, 0x20u, 0x50u, 0x88u, 0x20u, 0xF8u, 0x38u, 0x10u, 0xE0u, 0x00u, 0xF8u,
    0x00u, 0x78u, 0xF0u, 0x70u, 0x78u, 0x70u, 0x40u, 0x70u, 0x88u, 0x70u, 0x60u, 0x98u, 0x70u, 0xA8u, 0x88u, 0x70u,
    0x80u, 0x08u, 0x40u, 0x70u, 0x30u, 0x78u, 0x20u, 0x50u, 0xD8u, 0x70u, 0xF8u, 0x18u, 0x20u, 0xC0u, 0x00u, 0x00u,
    0x20u, 0x20u, 0x20u, 0x00u, 0x00u, 0x20u, 0x20u, 0x20u, 0x00u, 0x20u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xF8u,
    0x00u, 0x00u, 0x00u, 0x00u, 0xF8u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x80u, 0xA0u, 0xA8u, 0x90u
};

/* Crisp 8x10 pointer arrow: 0=transparent, 1=black outline (0x00), 2=white fill (0xFF) */
/* Packed 8x10 pointer arrow bitmasks (bit 7 = x=0): mask=opaque, fill=white (20 B vs 80 B) */
static const uint8_t BL6_ALIGN4 k_cur_mask[12] = {
    0x80u, 0xC0u, 0xE0u, 0xF0u, 0xF8u, 0xFCu, 0xFEu, 0xFEu, 0xECu, 0xC6u, 0u, 0u
};
static const uint8_t BL6_ALIGN4 k_cur_fill[12] = {
    0x00u, 0x00u, 0x40u, 0x60u, 0x70u, 0x78u, 0x7Cu, 0x60u, 0x44u, 0x00u, 0u, 0u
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

static void wr_le24(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
}

uint32_t un_boot6_baud_rate(uint8_t baud_cfg)
{
    if (baud_cfg == BL6_BAUD_CFG_1790K) {
        return BL6_BAUD_1790K;
    }
    if (baud_cfg == BL6_BAUD_CFG_895K) {
        return BL6_BAUD_895K;
    }
    if (baud_cfg == BL6_BAUD_CFG_3580K) {
        return BL6_BAUD_3580K;
    }
    if (baud_cfg >= 3u && baud_cfg <= BL6_BAUD_CFG_MAX) {
        uint32_t div = 16u * ((uint32_t)baud_cfg + 1u);
        return (28636360u + div / 2u) / div;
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

static size_t rle_encode_bounded(const uint8_t *src, size_t len, uint8_t *dst,
                                 size_t dst_cap, size_t max_run)
{
    size_t i = 0;
    size_t out = 0;
    if (max_run < 3u) max_run = 3u;
    if (max_run > 129u) max_run = 129u;
    while (i < len) {
        /* Measure identical run (minimum 3 bytes to beat literal overhead) */
        size_t run = 1;
        while (i + run < len && run < max_run && src[i + run] == src[i]) {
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

size_t un_boot6_rle_encode(const uint8_t *src, size_t len, uint8_t *dst, size_t dst_cap)
{
    return rle_encode_bounded(src, len, dst, dst_cap, 129u);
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

static void __attribute__((noinline)) tx_bytes(UnBoot6Host *h, const uint8_t *data, size_t len)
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

static void __attribute__((noinline)) send_mem_rle_pkt(
    UnBoot6Host *h, uint16_t addr, uint16_t len, const uint8_t *rle, size_t rlen)
{
    uint8_t hdr[5];
    hdr[0] = BL6_OP_MEM_RLE;
    wr_le16(hdr + 1, addr);
    wr_le16(hdr + 3, len);
    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, rle, rlen);
}

/* Send via OP_MEM_RLE when smaller than raw OP_MEM_WRITE; returns wire bytes sent. */
static uint16_t send_mem_auto(UnBoot6Host *h, uint16_t addr, const uint8_t *data, uint16_t len)
{
    if (addr < BL6_RAM_WRITE_LO || (uint32_t)addr + (uint32_t)len > BL6_RAM_WRITE_HI || len == 0u) {
        return 0u;
    }
    uint8_t *rle = h->sec_u.tx_scratch;
    size_t rle_cap = sizeof(h->sec_u.tx_scratch);
    if (data >= h->sec_u.tx_scratch && data < h->sec_u.tx_scratch + sizeof(h->sec_u.tx_scratch)) {
        size_t end_off = (size_t)(data - h->sec_u.tx_scratch) + (size_t)len;
        if (end_off < sizeof(h->sec_u.tx_scratch)) {
            rle = h->sec_u.tx_scratch + end_off;
            rle_cap = sizeof(h->sec_u.tx_scratch) - end_off;
        } else {
            rle_cap = 0u;
        }
    }
    if (len <= 912u && rle_cap > 0u) {
        /* Under FAST_SD (16 us/B UI pacing -> 32 us 2-byte UDR0 headroom), cap RLE runs
         * to <=12 B (12 x 14 cy = 5.9 us + 7.3 us HSYNC = 13.2 us < 32 us, >2.4x margin!).
         * Under legacy PA7 1.79M (110 us/B), cap RLE runs to <=64 B (38.6 us < 220 us). */
        size_t max_run = (h->avr_flags & BL6_FLAG_FAST_SD) ? 12u
                       : (h->pa7_flow_active ? 64u : 129u);
        size_t rlen = rle_encode_bounded(data, len, rle, rle_cap, max_run);
        if (rlen > 0u && rlen < (size_t)len) {
            send_mem_rle_pkt(h, addr, len, rle, rlen);
            return (uint16_t)(5u + rlen);
        }
    }
    send_mem_write(h, addr, data, len);
    return (uint16_t)(5u + len);
}

static void __attribute__((noinline)) await_rx(UnBoot6Host *h, UnBoot6State st, uint16_t need)
{
    h->state = st;
    h->rx_len = 0u;
    h->rx_need = need;
}

static void __attribute__((noinline)) send_end_frame(UnBoot6Host *h)
{
    tx_u8(h, BL6_OP_END_FRAME);
    await_rx(h, BL6_STATE_WAIT_TICK, BL6_TICK_LEN);
}

static void __attribute__((noinline)) send_sd_init(UnBoot6Host *h)
{
    tx_u8(h, BL6_OP_SD_INIT);
    await_rx(h, BL6_STATE_WAIT_SD_INIT, 3u);
}

static void __attribute__((noinline)) start_sd_init(UnBoot6Host *h)
{
    h->sd_init_retry = 0u;
    h->phase = BL6_PHASE_INIT;
    send_sd_init(h);
}

static void __attribute__((noinline)) send_sd_read(UnBoot6Host *h, uint32_t lba)
{
    uint8_t cmd[5];
    cmd[0] = BL6_OP_SD_READ;
    wr_le32(cmd + 1, lba);
    tx_bytes(h, cmd, sizeof(cmd));
    await_rx(h, BL6_STATE_WAIT_SD_READ, 2u);
}

static void __attribute__((noinline)) send_eeprom_rw(UnBoot6Host *h, uint8_t op, uint16_t addr, uint8_t val)
{
    uint8_t cmd[5];
    cmd[0] = BL6_OP_EEPROM_RW;
    cmd[1] = op;
    wr_le16(cmd + 2, addr);
    cmd[4] = val;
    tx_bytes(h, cmd, sizeof(cmd));
    await_rx(h, BL6_STATE_WAIT_EEPROM, 3u);
}

static void __attribute__((noinline)) send_spiram_write(
    UnBoot6Host *h, uint32_t addr, const uint8_t *data, uint16_t len)
{
    uint8_t hdr[6];
    hdr[0] = BL6_OP_SPIRAM_WRITE;
    wr_le24(hdr + 1u, addr);
    wr_le16(hdr + 4u, len);
    uint8_t crc_le[2];
    wr_le16(crc_le, un_boot6_crc16(0u, data, len));
    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, data, len);
    tx_bytes(h, crc_le, sizeof(crc_le));
    await_rx(h, BL6_STATE_WAIT_SPIRAM_WR, 2u);
}

static void __attribute__((noinline)) send_spiram_read(
    UnBoot6Host *h, uint32_t addr, uint16_t len)
{
    uint8_t cmd[6];
    cmd[0] = BL6_OP_SPIRAM_READ;
    wr_le24(cmd + 1u, addr);
    wr_le16(cmd + 4u, len);
    h->sp_rd_len = len;
    tx_bytes(h, cmd, sizeof(cmd));
    await_rx(h, BL6_STATE_WAIT_SPIRAM_RD, 2u);
}

static void __attribute__((noinline)) send_flash_spiram(
    UnBoot6Host *h, uint32_t addr, uint8_t num_pages)
{
    uint8_t cmd[5];
    cmd[0] = BL6_OP_FLASH_SPIRAM;
    wr_le24(cmd + 1u, addr);
    cmd[4] = num_pages;
    tx_bytes(h, cmd, sizeof(cmd));
    await_rx(h, BL6_STATE_WAIT_FLASH_SPIRAM, 2u);
}

static void __attribute__((noinline)) send_spiram_blit(
    UnBoot6Host *h, uint32_t spi_addr, uint16_t sram_addr, uint16_t len)
{
    uint8_t cmd[8];
    cmd[0] = BL6_OP_SPIRAM_BLIT;
    wr_le24(cmd + 1u, spi_addr);
    wr_le16(cmd + 4u, sram_addr);
    wr_le16(cmd + 6u, len);
    tx_bytes(h, cmd, sizeof(cmd));
}

static uint32_t spiram_cache_slot_addr(uint32_t cluster)
{
    return BL6_SPIRAM_CACHE_BASE + (cluster % BL6_SPIRAM_CACHE_SLOTS) * BL6_SPIRAM_CACHE_SLOT_SZ;
}

#ifndef __XTENSA__
static void fill_prog_bar_cells(uint8_t dst[32], uint8_t filled_64)
{
    uint8_t rem = (filled_64 > 64u) ? 64u : filled_64;
    for (uint8_t i = 0u; i < 32u; ++i) {
        if (rem >= 2u) {
            dst[i] = BL6_GLYPH_PROG_FILL;
            rem = (uint8_t)(rem - 2u);
        } else if (rem == 1u) {
            dst[i] = BL6_GLYPH_PROG_HALF;
            rem = 0u;
        } else {
            dst[i] = BL6_GLYPH_PROG_EMPTY;
        }
    }
}

static void update_flash_bar_vram(UnBoot6Host *h, uint8_t filled_64)
{
    uint8_t bar[32];
    fill_prog_bar_cells(bar, filled_64);
    uint16_t off = (uint16_t)(11u * BL6_COLS + 3u);
    if (memcmp(h->vram + off, bar, sizeof(bar)) != 0) {
        memcpy(h->vram + off, bar, sizeof(bar));
        send_mem_write(h, (uint16_t)(BL6_ADDR_VRAM + off), bar, sizeof(bar));
    }
}
#endif

static void __attribute__((noinline)) update_prog_ui(UnBoot6Host *h, uint32_t cur, uint32_t total)
{
    if (total == 0u) return;
    while (total > 0x00FFFFFFu) { cur >>= 8; total >>= 8; }
    uint8_t px = (uint8_t)((cur * 228u) / total);
    if (px != h->ui_ctrl[BL6_CTRL_PROGRESS_PX]) {
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = px;
        send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_PROGRESS_PX), &px, 1u);
    }
#ifndef __XTENSA__
    if (!(h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] & BL6_VFLAG_BLANK_PROG)) {
        update_flash_bar_vram(h, (uint8_t)((cur * 64u) / total));
    }
#endif
}

static void ui_puts(UnBoot6Host *h, uint8_t row, uint8_t col, const char *s, uint8_t max_chars);
static void ui_put_glyph(UnBoot6Host *h, uint8_t row, uint8_t col, uint8_t glyph);
static void ui_draw_box_rows(UnBoot6Host *h, const char *title, uint8_t title_col, uint8_t top_row, uint8_t bot_row);

#ifndef __XTENSA__
static void render_flash_modal(UnBoot6Host *h, const char *heading, const char *title,
                               const char *sub, uint8_t filled_64, bool keep_icon, uint8_t vflags)
{
    memset(h->vram + 2u * BL6_COLS, 0, 15u * BL6_COLS);
    uint8_t hcol = 10u;
    if (heading && heading[0]) {
        size_t hlen = strlen(heading);
        if (hlen > 30u) hlen = 30u;
        hcol = (uint8_t)(2u + (34u - hlen) / 2u);
    }
    ui_draw_box_rows(h, heading ? heading : "", hcol, 6u, 13u);
    if (title && title[0]) ui_puts(h, 8, 3, title, 32u);
    if (sub && sub[0]) ui_puts(h, 9, 3, sub, 32u);
    fill_prog_bar_cells(h->vram + 11u * BL6_COLS + 3u, filled_64);

    uint8_t bar_lc = (h->theme_preset == BL6_THEME_DEFAULT && h->sd_theme_found && h->linecol[191])
                         ? h->linecol[191] : 0x20u;
    uint8_t bar_lcbuf[8];
    memset(bar_lcbuf, bar_lc, sizeof(bar_lcbuf));

    memset(h->vram + 22u * BL6_COLS, 0, 2u * BL6_COLS);
    ui_puts(h, 22, 1, "BL6.0  FLASHING...", 18u);

    h->ui_ctrl[BL6_CTRL_HL_LINE] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_CUR_Y] = BL6_CUR_HIDDEN;
    if (!keep_icon) h->ui_ctrl[BL6_CTRL_ICON_Y] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = (uint8_t)(((uint16_t)filled_64 * 228u) / 64u);
    uint8_t ctrl_tx[8];
    memcpy(ctrl_tx, h->ui_ctrl, 8u);
    ctrl_tx[BL6_CTRL_VIDEO_FLAGS] = vflags;

    /* Keep h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] unchanged during TX so un_boot6_io_tx
     * keeps Active-Video-safe 110 us/B pacing until AVR applies vflags at VSYNC. */
    (void)send_mem_auto(h, BL6_ADDR_VRAM, h->vram, (uint16_t)(BL6_VISIBLE_ROWS * BL6_COLS));
    send_mem_write(h, (uint16_t)(BL6_ADDR_LINECOL + 88u), bar_lcbuf, sizeof(bar_lcbuf));
    send_mem_write(h, BL6_ADDR_UI_CTRL, ctrl_tx, 8u);
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = vflags;
    h->vram_dirty = 0u;
    h->vram_send_row = 0u;
    h->vram_row_valid = 0u;
}
#endif

static void __attribute__((noinline)) send_blank_prog_ctrl(UnBoot6Host *h)
{
    /* Keep h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] cleared during TX so un_boot6_io_tx
     * uses Active-Video-safe 110 us/B pacing until AVR applies vflags at VSYNC. */
    h->ui_ctrl[BL6_CTRL_HL_LINE] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_CUR_Y] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_ICON_Y] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 0u;
    uint8_t ctrl_tx[8];
    memcpy(ctrl_tx, h->ui_ctrl, 8u);
    ctrl_tx[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
    send_mem_write(h, BL6_ADDR_UI_CTRL, ctrl_tx, 8u);
}

static void enter_blank_prog_frame(UnBoot6Host *h)
{
    /* Wait 1 VSYNC (OP_END_FRAME -> next TICK) so AVR mirrors ui_ctrl[4] bit 0 into
     * GPIOR0.7 and turns off 192-line active video BEFORE streaming 260B/520B bursts. */
    send_blank_prog_ctrl(h);
    send_end_frame(h);
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
}

static void delta_cache_clear(UnBoot6Host *h)
{
    if (h->io.delta_cache) {
        memset(h->io.delta_cache, 0, sizeof(*h->io.delta_cache));
    }
}

static bool delta_page_matches(const UnBoot6Host *h, uint16_t page, uint16_t crc)
{
    const UnBoot6DeltaCache *dc = h->io.delta_cache;
    if (!dc || page >= BL6_MAX_FLASH_PAGES) return false;
    return ((dc->valid_bits[page >> 3] & (uint8_t)(1u << (page & 7u))) != 0u) &&
           dc->page_crc[page] == crc;
}

static void delta_page_record(UnBoot6Host *h, uint16_t page, uint16_t crc)
{
    UnBoot6DeltaCache *dc = h->io.delta_cache;
    if (!dc || page >= BL6_MAX_FLASH_PAGES) return;
    dc->valid_bits[page >> 3] |= (uint8_t)(1u << (page & 7u));
    dc->page_crc[page] = crc;
}

static void send_boot_sd(UnBoot6Host *h, uint32_t cluster)
{
    delta_cache_clear(h);
    /* Use the fast 8-line blank progress bar (BL6_VFLAG_BLANK_PROG) for ~2.5-3x
     * faster SD flashing while leaving the 'B','S' SPI RAM custom-loader mailbox
     * (0x1FF00) intact for Bootld_Request() callers. */
    send_blank_prog_ctrl(h);
    uint8_t cmd[5];
    cmd[0] = BL6_OP_BOOT_SD;
    wr_le32(cmd + 1, cluster);
    tx_bytes(h, cmd, sizeof(cmd));
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
    h->pending_boot_reason = BL6_RELEASE_BOOT_SD;
    h->phase = BL6_PHASE_BOOTING;
    h->state = BL6_STATE_WAIT_BOOT_ACK;
    h->rx_len = 0;
    h->rx_need = 2u;
}

static void __attribute__((noinline)) send_boot_app(UnBoot6Host *h)
{
    tx_u8(h, BL6_OP_BOOT_APP);
    h->pending_boot_reason = BL6_RELEASE_BOOT_APP;
    h->phase = BL6_PHASE_BOOTING;
    await_rx(h, BL6_STATE_WAIT_BOOT_ACK, 2u);
}

/* Write ASCII text (converting 0x20..0x7E -> 0..94) into vram row/col */
static void __attribute__((noinline)) ui_puts(UnBoot6Host *h, uint8_t row, uint8_t col, const char *s, uint8_t max_chars)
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

static void __attribute__((noinline)) ui_p36(UnBoot6Host *h, uint8_t row, const char *s)
{
    ui_puts(h, row, 1u, s, 36u);
}

static void __attribute__((noinline)) ui_p30(UnBoot6Host *h, uint8_t row, const char *s)
{
    ui_puts(h, row, 4u, s, 30u);
}

static void __attribute__((noinline)) sfx_move(UnBoot6Host *h)
{
    un_boot6_play_sfx(h, BL6_SFX_MOVE);
}

static void __attribute__((noinline)) sfx_ok(UnBoot6Host *h)
{
    un_boot6_play_sfx(h, BL6_SFX_CONFIRM);
}

static void ui_put_glyph(UnBoot6Host *h, uint8_t row, uint8_t col, uint8_t glyph)
{
    if (row < BL6_ROWS && col < BL6_COLS) {
        h->vram[(size_t)row * BL6_COLS + col] = (uint8_t)(glyph & 0x7Fu);
    }
}

static uint8_t ui_default_linecol_at(uint8_t y)
{
    if (y < 8u) return 0x22u;
    if (y < 16u) return 0x20u;
    if (y >= 136u && y < 144u) return 0x20u;
    if (y >= 144u && y < 176u) return 0x02u;
    if (y >= 176u && y < 184u) return 0x42u;
    if (y >= 184u) return 0x22u;
    return 0x00u;
}

/* Upgraded 6x8 seamless box-drawing & block glyphs (bits 7..2 = 0xFC) */
static const struct {
    uint8_t glyph;
    uint8_t rows[8];
} BL6_ALIGN4 k_box6x8[] = {
    { BL6_GLYPH_BOX_H,      { 0x00, 0x00, 0x00, 0xFC, 0x00, 0x00, 0x00, 0x00 } },
    { BL6_GLYPH_BOX_V,      { 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_TL,     { 0x00, 0x00, 0x00, 0x3C, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_TR,     { 0x00, 0x00, 0x00, 0xE0, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_BL,     { 0x20, 0x20, 0x20, 0x3C, 0x00, 0x00, 0x00, 0x00 } },
    { BL6_GLYPH_BOX_BR,     { 0x20, 0x20, 0x20, 0xE0, 0x00, 0x00, 0x00, 0x00 } },
    { BL6_GLYPH_BOX_LT,     { 0x20, 0x20, 0x20, 0x3C, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_RT,     { 0x20, 0x20, 0x20, 0xE0, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_TT,     { 0x00, 0x00, 0x00, 0xFC, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_BT,     { 0x20, 0x20, 0x20, 0xFC, 0x00, 0x00, 0x00, 0x00 } },
    { BL6_GLYPH_BOX_X,      { 0x20, 0x20, 0x20, 0xFC, 0x20, 0x20, 0x20, 0x20 } },
    { BL6_GLYPH_BOX_DH,     { 0x00, 0x00, 0xFC, 0x00, 0xFC, 0x00, 0x00, 0x00 } },
    { BL6_GLYPH_PROG_MATCH, { 0x00, 0xFC, 0xA8, 0xA8, 0xA8, 0xA8, 0xFC, 0x00 } },
    { BL6_GLYPH_PROG_FILL,  { 0x00, 0xFC, 0xFC, 0xFC, 0xFC, 0xFC, 0xFC, 0x00 } },
    { BL6_GLYPH_PROG_EMPTY, { 0x00, 0xFC, 0x00, 0x00, 0x00, 0x00, 0xFC, 0x00 } },
    { BL6_GLYPH_PROG_HALF,  { 0x00, 0xFC, 0xE0, 0xE0, 0xE0, 0xE0, 0xFC, 0x00 } },
    { BL6_GLYPH_BLOCK_UP,   { 0xFC, 0xFC, 0xFC, 0xFC, 0x00, 0x00, 0x00, 0x00 } },
    { BL6_GLYPH_BLOCK_DN,   { 0x00, 0x00, 0x00, 0x00, 0xFC, 0xFC, 0xFC, 0xFC } }
};

static uint8_t default_font_byte(uint8_t row, uint8_t glyph)
{
    if (glyph >= BL6_GLYPH_BOX_H && glyph <= BL6_GLYPH_BLOCK_DN) {
        const uint8_t *bp = (const uint8_t *)(const void *)k_box6x8;
        for (size_t i = 0; i < sizeof(k_box6x8) / sizeof(k_box6x8[0]); ++i) {
            uint32_t base = (uint32_t)(i * sizeof(k_box6x8[0]));
            if (bl6_ro_u8(bp, base) == glyph) {
                return bl6_ro_u8(bp, base + 1u + row);
            }
        }
    }
    return (row < 7u) ? bl6_ro_u8(k_bl6_font_128, (uint32_t)row * 128u + glyph) : 0u;
}

static inline const uint8_t *ui_custom_font_ptr(const UnBoot6Host *h)
{
    return h->font_is_custom ? h->ram_font : NULL;
}

static void build_default_ram_font(uint8_t dst[BL6_RAM_FONT_SIZE])
{
    for (uint8_t r = 0u; r < 8u; ++r) {
        for (uint8_t g = 0u; g < 128u; ++g) {
            dst[(size_t)r * 128u + g] = default_font_byte(r, g);
        }
    }
}

static int strcasecmp_ascii(const char *a, const char *b);

static const char *theme_preset_name(const UnBoot6Host *h)
{
    static const char *const k_names[BL6_THEME_COUNT] = {
        "UZENET BLUE", "UZENET BLUE", "BOOTLOADER", "CHILL", "RAVE",
        "SNOW", "D3THADD3R", "CRT AMBER", "UZEBOX", "NEUTRAL", "CUSTOM RGB"
    };
    if (h->theme_preset == BL6_THEME_DEFAULT && h->sd_theme_found) {
        return (h->sd_theme_count > 0u && h->sd_theme_active < h->sd_theme_count)
                   ? h->sd_themes[h->sd_theme_active].name
                   : "UZENET.UZE";
    }
    return (h->theme_preset < BL6_THEME_COUNT) ? k_names[h->theme_preset] : k_names[0];
}

static const char *sfx_mode_name(uint8_t mode)
{
    return (mode != BL6_SFX_MODE_OFF) ? "SFX ON" : "OFF";
}

static uint8_t rgb332_luma(uint8_t c)
{
    uint8_t r = (uint8_t)(c & 0x07u);
    uint8_t g = (uint8_t)((c >> 3) & 0x07u);
    uint8_t b = (uint8_t)((c >> 6) & 0x03u);
    return (uint8_t)(r * 3u + g * 6u + b * 2u); /* 0..69 */
}

static void prefs_save(UnBoot6Host *h)
{
    if (!h->io.save_prefs) {
        return;
    }
    UnBoot6Prefs p;
    memset(&p, 0, sizeof(p));
    p.magic = BL6_PREFS_MAGIC;
    p.version = BL6_PREFS_VERSION;
    p.theme_preset = h->theme_preset;
    p.sfx_mode = h->sfx_mode;
    p.auto_update = h->auto_update;
    p.auto_flash_single = h->auto_flash_single;
    p.custom_fg = h->custom_fg;
    p.custom_bg = h->custom_bg;
    p.custom_accent = h->custom_accent;
    p.fav_count = (h->fav_count <= BL6_MAX_FAVS) ? h->fav_count : BL6_MAX_FAVS;
    memcpy(p.favs, h->favs, sizeof(p.favs));
    p.lan_push = h->lan_push ? 1u : 0u;
    if (h->return_ram_only) {
        p.return_sticky = 0u;
        p.return_rom[0] = '\0';
    } else {
        p.return_sticky = h->return_sticky ? 1u : 0u;
        memcpy(p.return_rom, h->return_rom, sizeof(p.return_rom));
        p.return_rom[12] = '\0';
    }
    p.hide_presence = h->hide_presence ? 1u : 0u;
    (void)h->io.save_prefs(h->io.ctx, &p);
}

static void prefs_load(UnBoot6Host *h)
{
    h->theme_preset = BL6_THEME_DEFAULT;
    h->sfx_mode = BL6_SFX_MODE_SFX;
    h->sfx_enabled = 1u;
    h->auto_update = 0u;
    h->auto_flash_single = 0u;
    h->custom_fg = 0xFFu;
    h->custom_bg = 0x00u;
    h->custom_accent = 0xF8u;
    h->fav_count = 0u;
    h->lan_push = 0u;
    h->hide_presence = 0u;
    h->return_sticky = 0u;
    h->return_ram_only = 0u;
    h->return_rom[0] = '\0';
    if (!h->io.load_prefs) {
        return;
    }
    UnBoot6Prefs p;
    memset(&p, 0, sizeof(p));
    if (h->io.load_prefs(h->io.ctx, &p) &&
        p.magic == BL6_PREFS_MAGIC &&
        p.version >= 1u && p.version <= BL6_PREFS_VERSION) {
        if (p.theme_preset < BL6_THEME_COUNT) {
            h->theme_preset = p.theme_preset;
        }
        /* Clamp legacy NVS sfx_mode values (including removed music mode 2) to SFX ON */
        h->sfx_mode = (p.sfx_mode != BL6_SFX_MODE_OFF) ? BL6_SFX_MODE_SFX : BL6_SFX_MODE_OFF;
        h->sfx_enabled = (h->sfx_mode != BL6_SFX_MODE_OFF) ? 1u : 0u;
        h->auto_update = p.auto_update ? 1u : 0u;
        h->auto_flash_single = p.auto_flash_single ? 1u : 0u;
        h->custom_fg = p.custom_fg;
        h->custom_bg = p.custom_bg;
        h->custom_accent = p.custom_accent;
        h->fav_count = (p.fav_count <= BL6_MAX_FAVS) ? p.fav_count : BL6_MAX_FAVS;
        memcpy(h->favs, p.favs, sizeof(h->favs));
        for (uint8_t i = 0u; i < h->fav_count; ++i) {
            h->favs[i][12] = '\0';
        }
        if (p.version >= 2u) {
            h->lan_push = p.lan_push ? 1u : 0u;
            h->return_sticky = p.return_sticky ? 1u : 0u;
            memcpy(h->return_rom, p.return_rom, sizeof(h->return_rom));
            h->return_rom[12] = '\0';
        }
        if (p.version >= 3u) {
            h->hide_presence = p.hide_presence ? 1u : 0u;
        }
    }
}

static bool fav_is_starred(const UnBoot6Host *h, const char *filename)
{
    for (uint8_t i = 0u; i < h->fav_count; ++i) {
        if (strcasecmp_ascii(h->favs[i], filename) == 0) {
            return true;
        }
    }
    return false;
}

#ifdef BL6_COMPACT_ROMS
static bool rom_is_dir(const UnBoot6RomEntry *re) { return (re->flags & BL6_RF_DIR) != 0u; }
static bool rom_is_fav(const UnBoot6RomEntry *re) { return (re->flags & BL6_RF_FAV) != 0u; }
static bool rom_is_upd(const UnBoot6RomEntry *re) { return (re->flags & BL6_RF_UPD) != 0u; }
static void rom_set_fav(UnBoot6RomEntry *re, bool v)
{
    if (v) re->flags |= BL6_RF_FAV; else re->flags &= (uint8_t)~BL6_RF_FAV;
}
static void rom_set_upd(UnBoot6RomEntry *re, bool v)
{
    if (v) re->flags |= BL6_RF_UPD; else re->flags &= (uint8_t)~BL6_RF_UPD;
}

static const char * __attribute__((noinline)) format_fn83_str(
    char out[13], const uint8_t fn83[11], bool base_only)
{
    if (base_only && fn83[0] == '.' && fn83[1] == '.' && fn83[2] == ' ') {
        out[0] = '.'; out[1] = '.'; out[2] = '\0';
        return out;
    }
    uint8_t p = 0u;
    uint8_t lim = base_only ? 8u : 11u;
    bool dot_added = false;
    for (uint8_t i = 0u; i < lim; ++i) {
        uint8_t c = fn83[i];
        if (c == ' ' || c == 0u) continue;
        if (i >= 8u && !dot_added) {
            out[p++] = '.';
            dot_added = true;
        }
        out[p++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '_';
    }
    out[p] = '\0';
    return out;
}

static const char * __attribute__((noinline)) rom_get_filename(const UnBoot6RomEntry *re, char tmp[13])
{
    return format_fn83_str(tmp, re->fn83, rom_is_dir(re));
}

static bool rom_is_parent_dir(const UnBoot6RomEntry *re)
{
    return rom_is_dir(re) && re->fn83[0] == '.' && re->fn83[1] == '.' && re->fn83[2] == ' ';
}

static uint8_t __attribute__((noinline)) rom_find_online_idx(const UnBoot6Host *h, uint8_t rom_idx)
{
    if (!h->online || h->online_count == 0u || rom_idx >= h->rom_count) return 0xFFu;
    for (uint8_t j = 0u; j < h->online_count; ++j) {
        if (h->online[j].local_idx == rom_idx) return j;
    }
    return 0xFFu;
}
#else
static bool rom_is_dir(const UnBoot6RomEntry *re) { return re->is_dir != 0u; }
static bool rom_is_fav(const UnBoot6RomEntry *re) { return re->is_fav != 0u; }
static bool rom_is_upd(const UnBoot6RomEntry *re) { return re->update_avail != 0u; }
static void rom_set_fav(UnBoot6RomEntry *re, bool v) { re->is_fav = v ? 1u : 0u; }
static void rom_set_upd(UnBoot6RomEntry *re, bool v) { re->update_avail = v ? 1u : 0u; }
static const char *rom_get_filename(const UnBoot6RomEntry *re, char tmp[13]) { (void)tmp; return re->filename; }
static bool rom_is_parent_dir(const UnBoot6RomEntry *re) { return re->is_dir && strcmp(re->name, "..") == 0; }
static uint8_t rom_find_online_idx(const UnBoot6Host *h, uint8_t rom_idx) { return h->roms[rom_idx].online_idx; }
#endif

static void sync_rom_fav_flags(UnBoot6Host *h)
{
    for (uint8_t i = 0u; i < h->rom_count; ++i) {
        char ftmp[13];
        rom_set_fav(&h->roms[i], !rom_is_dir(&h->roms[i]) &&
                                 fav_is_starred(h, rom_get_filename(&h->roms[i], ftmp)));
    }
}

static bool fav_toggle(UnBoot6Host *h, const char *filename)
{
    for (uint8_t i = 0u; i < h->fav_count; ++i) {
        if (strcasecmp_ascii(h->favs[i], filename) == 0) {
            for (uint8_t j = i; j + 1u < h->fav_count; ++j) {
                memcpy(h->favs[j], h->favs[j + 1u], 13u);
            }
            h->fav_count--;
            sync_rom_fav_flags(h);
            prefs_save(h);
            return false;
        }
    }
    if (h->fav_count < BL6_MAX_FAVS) {
        strncpy(h->favs[h->fav_count], filename, 12u);
        h->favs[h->fav_count][12] = '\0';
        h->fav_count++;
        sync_rom_fav_flags(h);
        prefs_save(h);
        return true;
    }
    return false;
}

static const char *sd_filter_tag(uint8_t flt)
{
#ifdef BL6_COMPACT_ROMS
    static const char *const k_tags[3] = { "[ALL]", "[FAV]", "[UPD]" };
    return (flt < 3u) ? k_tags[flt] : "[ALL]";
#else
    static const char *const k_tags[BL6_FILTER_COUNT] = {
        "[ALL]", "[FAV]", "[UPD]", "[MSE]", "[KBD]", "[RAM]", "[NET]", "[OTH]"
    };
    return (flt < BL6_FILTER_COUNT) ? k_tags[flt] : "[ALL]";
#endif
}

static bool rom_matches_filter(const UnBoot6Host *h, uint8_t idx)
{
    if (idx >= h->rom_count) {
        return false;
    }
    const UnBoot6RomEntry *re = &h->roms[idx];
    if (h->sd_filter == BL6_FILTER_FAV) {
        return rom_is_fav(re);
    }
    if (h->sd_filter == BL6_FILTER_UPD) {
        return rom_is_upd(re);
    }
#ifndef BL6_COMPACT_ROMS
    if (h->sd_filter >= BL6_FILTER_MOUSE) {
        if (re->is_dir) return false;
        uint8_t m = re->psupport;
        if (h->sd_filter == BL6_FILTER_MOUSE) return (m & BL6_PERIPH_MOUSE) != 0u;
        if (h->sd_filter == BL6_FILTER_KBD)   return (m & BL6_PERIPH_KEYBOARD) != 0u;
        if (h->sd_filter == BL6_FILTER_RAM)   return (m & BL6_PERIPH_SPIRAM) != 0u;
        if (h->sd_filter == BL6_FILTER_NET)   return (m & (BL6_PERIPH_ESP8266 | BL6_PERIPH_ESP8266_AP)) != 0u;
        if (h->sd_filter == BL6_FILTER_OTHER) return (m & (BL6_PERIPH_LIGHTGUN | BL6_PERIPH_MULTITAP)) != 0u;
    }
#endif
    return true;
}

static bool online_matches_filter(const UnBoot6Host *h, uint8_t idx)
{
    if (!h->online || idx >= h->online_count) return false;
    if (!h->online_has_meta) return true;
    uint8_t m = h->online[idx].meta;
    if (!(m & BL6_RUCAT_META_VALID)) {
        return h->online_tier_filter != BL6_TIER_WIP && h->online_cat_filter == BL6_CAT_ALL;
    }
    bool is_wip = (m & BL6_RUCAT_META_EXP) != 0u;
    if (h->online_tier_filter == BL6_TIER_OFFICIAL && is_wip) return false;
    if (h->online_tier_filter == BL6_TIER_WIP && !is_wip) return false;
    if (h->online_cat_filter != BL6_CAT_ALL) {
        uint8_t cat = (uint8_t)(((m >> BL6_RUCAT_META_CAT_SH) & BL6_RUCAT_META_CAT_MSK) + 1u);
        if (cat != h->online_cat_filter) return false;
    }
    return true;
}

static void __attribute__((noinline)) str_copy(char *dst, size_t cap, const char *src);

static void __attribute__((noinline)) format_periph_list(char *dst, size_t cap, uint8_t mask,
                               uint8_t spiram_banks, bool uzelink, const char *none_str)
{
    static const char *const k_names[7] = {
        "MOUSE", "KBD", "GUN", "MTAP", "RAM", "UZENET", "AP"
    };
    size_t pos = 0u;
    dst[0] = '\0';
    for (uint8_t i = 0u; i < 8u; ++i) {
        const char *s = NULL;
        char rbuf[10];
        if (i < 7u) {
            if (!(mask & (uint8_t)(1u << i))) continue;
            if (i == 4u && spiram_banks > 0u) {
                snprintf(rbuf, sizeof(rbuf), "RAM%uK", (unsigned)spiram_banks * 64u);
                s = rbuf;
            } else {
                s = k_names[i];
            }
        } else if (uzelink) {
            s = "UZELINK";
        } else {
            break;
        }
        size_t sl = strlen(s);
        if (pos > 0u && pos + 1u < cap) dst[pos++] = ',';
        if (pos + sl < cap) {
            memcpy(dst + pos, s, sl);
            pos += sl;
            dst[pos] = '\0';
        }
    }
    if (pos == 0u && none_str) {
        str_copy(dst, cap, none_str);
    }
}

/* Unified SD/Online visible-list scanner: mode 0=count, 1=nth(arg), 2=pos_of(arg) */
static uint8_t __attribute__((noinline)) list_vis_scan(const UnBoot6Host *h, bool online, uint8_t mode, uint8_t arg)
{
    uint8_t total = online ? h->online_count : h->rom_count;
    if (!online && h->sd_filter == BL6_FILTER_ALL) {
        if (mode == 0u) return total;
        if (mode == 1u) return (arg < total) ? arg : 0xFFu;
        return arg;
    }
    uint8_t seen = 0u;
    for (uint8_t i = 0u; i < total; ++i) {
        bool ok = online ? online_matches_filter(h, i) : rom_matches_filter(h, i);
        if (!ok) continue;
        if (mode == 1u && seen == arg) return i;
        if (mode == 2u && i == arg) return seen;
        seen++;
    }
    if (mode == 0u) return seen;
    return (mode == 1u) ? 0xFFu : 0u;
}

static uint8_t sd_visible_count(const UnBoot6Host *h) { return list_vis_scan(h, false, 0u, 0u); }
static uint8_t sd_nth_visible(const UnBoot6Host *h, uint8_t n) { return list_vis_scan(h, false, 1u, n); }
static uint8_t sd_visible_pos_of(const UnBoot6Host *h, uint8_t idx) { return list_vis_scan(h, false, 2u, idx); }
static uint8_t online_visible_count(const UnBoot6Host *h) { return list_vis_scan(h, true, 0u, 0u); }
static uint8_t online_nth_visible(const UnBoot6Host *h, uint8_t n) { return list_vis_scan(h, true, 1u, n); }
static uint8_t online_visible_pos_of(const UnBoot6Host *h, uint8_t idx) { return list_vis_scan(h, true, 2u, idx); }

static void trim_copy(char *dst, size_t dst_cap, const uint8_t *src, size_t src_len);

#ifdef BL6_COMPACT_ROMS
static const UnBoot6VisMeta * __attribute__((noinline)) vis_meta_find(
    const UnBoot6Host *h, uint32_t cluster)
{
    if (cluster < 2u) return NULL;
    for (uint8_t i = 0u; i < BL6_LIST_VISIBLE_ROWS; ++i) {
        if (h->vis_meta[i].cluster == cluster) {
            return &h->vis_meta[i];
        }
    }
    return NULL;
}

static bool vis_meta_cluster_visible(const UnBoot6Host *h, uint32_t cluster)
{
    for (uint8_t r = 0u; r < BL6_LIST_VISIBLE_ROWS; ++r) {
        uint8_t idx = sd_nth_visible(h, (uint8_t)(h->scroll_top + r));
        if (idx == 0xFFu) break;
        if (!rom_is_dir(&h->roms[idx]) && h->roms[idx].cluster == cluster) {
            return true;
        }
    }
    return false;
}

static UnBoot6VisMeta * __attribute__((noinline)) vis_meta_store(
    UnBoot6Host *h, uint32_t cluster, const uint8_t *sec)
{
    if (cluster < 2u) return NULL;
    uint8_t slot = 0xFFu;
    uint8_t evict = 0u;
    for (uint8_t i = 0u; i < BL6_LIST_VISIBLE_ROWS; ++i) {
        uint32_t c = h->vis_meta[i].cluster;
        if (c == cluster) { slot = i; break; }
        if (c == 0u) { if (slot == 0xFFu) slot = i; continue; }
        if (evict == 0u && !vis_meta_cluster_visible(h, c)) evict = i;
    }
    if (slot == 0xFFu) slot = evict;
    UnBoot6VisMeta *vm = &h->vis_meta[slot];
    memset(vm, 0, sizeof(*vm));
    vm->cluster = cluster;
    if (sec && memcmp(sec, "UZEBOX", 6u) == 0u) {
        uint32_t kb = (rd_le32(sec + 8u) + 1023u) >> 10;
        vm->prog_kb = (kb > 255u) ? 255u : (uint8_t)kb;
        if (sec[14] >= 0x20u && sec[14] <= 0x7Eu) {
            trim_copy(vm->name, sizeof(vm->name), sec + 14u, 32u);
        }
        for (size_t i = 0u; i < 256u; ++i) {
            if (sec[0x4Eu + i] != 0u) { vm->has_icon = 1u; break; }
        }
        vm->psupport = sec[0x152u];
        vm->pdefault = sec[0x193u];
    }
    return vm;
}

static const char * __attribute__((noinline)) rom_display_name(
    const UnBoot6Host *h, const UnBoot6RomEntry *re, char tmp[13])
{
    if (!rom_is_dir(re)) {
        const UnBoot6VisMeta *vm = vis_meta_find(h, re->cluster);
        if (vm && vm->name[0]) {
            return vm->name;
        }
    }
    /* For dirs or unloaded ROMs, format_fn83_str(..., true) returns clean 8-char stem (or "..") */
    return format_fn83_str(tmp, re->fn83, true);
}

static unsigned __attribute__((noinline)) rom_prog_kb_from(const UnBoot6RomEntry *re, const UnBoot6VisMeta *vm)
{
    if (vm && vm->prog_kb > 0u) {
        return (unsigned)vm->prog_kb;
    }
    uint32_t est = (re->file_size > 512u) ? (re->file_size - 512u) : re->file_size;
    return (unsigned)((est + 1023u) >> 10);
}
#else
static const char *rom_display_name(const UnBoot6Host *h, const UnBoot6RomEntry *re, char tmp[13]) { (void)h; (void)tmp; return re->name; }
static unsigned rom_prog_kb(const UnBoot6Host *h, const UnBoot6RomEntry *re) { (void)h; return (unsigned)((re->prog_size + 1023u) / 1024u); }
static bool rom_has_icon(const UnBoot6Host *h, const UnBoot6RomEntry *re) { (void)h; return re->has_icon != 0u; }
static uint8_t rom_psupport(const UnBoot6Host *h, const UnBoot6RomEntry *re) { (void)h; return re->psupport; }
static uint8_t rom_pdefault(const UnBoot6Host *h, const UnBoot6RomEntry *re) { (void)h; return re->pdefault; }
#endif

static void online_ensure_valid_sel(UnBoot6Host *h)
{
    if (h->online_count == 0u) {
        h->online_sel_idx = 0u;
        h->online_scroll_top = 0u;
        return;
    }
    if (!online_matches_filter(h, h->online_sel_idx)) {
        uint8_t first = online_nth_visible(h, 0u);
        h->online_sel_idx = (first != 0xFFu) ? first : 0u;
        h->online_scroll_top = 0u;
    }
}

static void __attribute__((noinline)) step_list_sel(UnBoot6Host *h, bool online, int delta)
{
    uint8_t vcnt = list_vis_scan(h, online, 0u, 0u);
    if (vcnt == 0u) return;
    uint8_t *sel = online ? &h->online_sel_idx : &h->sel_idx;
    int npos = (int)list_vis_scan(h, online, 2u, *sel) + delta;
    if (delta == 1 || delta == -1) {
        npos = (npos % (int)vcnt + (int)vcnt) % (int)vcnt;
    } else {
        if (npos < 0) npos = 0;
        if (npos >= (int)vcnt) npos = (int)vcnt - 1;
    }
    uint8_t next_idx = list_vis_scan(h, online, 1u, (uint8_t)npos);
    if (next_idx != 0xFFu) {
        *sel = next_idx;
        h->status_msg[0] = '\0';
    }
}

static void online_step_selection(UnBoot6Host *h, int delta) { step_list_sel(h, true, delta); }

static void refresh_sys_info(UnBoot6Host *h, bool check_pki)
{
    if (!h->io.get_sys_info) return;
    if (h->io.get_sys_info(h->io.ctx, check_pki, &h->sys_info)) {
        h->sys_info_valid = 1u;
        if (!h->sys_info.wifi_connected) {
            h->wifi_bars = 0u;
        } else if (h->sys_info.rssi >= -62) {
            h->wifi_bars = 3u;
        } else if (h->sys_info.rssi >= -75) {
            h->wifi_bars = 2u;
        } else {
            h->wifi_bars = 1u;
        }
        if (h->sys_info.ip4 != 0u) {
            uint32_t a = h->sys_info.ip4;
            snprintf(h->lan_ip, sizeof(h->lan_ip), "%u.%u.%u.%u",
                     (unsigned)(a & 0xFFu), (unsigned)((a >> 8) & 0xFFu),
                     (unsigned)((a >> 16) & 0xFFu), (unsigned)((a >> 24) & 0xFFu));
        }
    }
}

static const char BL6_ALIGN4 k_wifi_osk_chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_- .!@#$%&*+/:?";

static void sd_ensure_valid_sel(UnBoot6Host *h)
{
    uint8_t vcnt = sd_visible_count(h);
    if (vcnt == 0u) {
        h->sel_idx = 0u;
        h->scroll_top = 0u;
        return;
    }
    if (h->sel_idx >= h->rom_count || !rom_matches_filter(h, h->sel_idx)) {
        uint8_t first = sd_nth_visible(h, 0u);
        h->sel_idx = (first != 0xFFu) ? first : 0u;
        h->scroll_top = 0u;
    }
}

static void apply_sd_theme_sectors(UnBoot6Host *h, const uint8_t *s1, const uint8_t *s2)
{
#ifdef __XTENSA__
    if (!h->ram_font) {
        h->ram_font = (uint8_t *)malloc(BL6_RAM_FONT_SIZE);
        if (!h->ram_font) {
            return;
        }
    }
#endif
    build_default_ram_font(h->ram_font);
    /* 1:1 UZENET.UZE / .THM theme: transpose 95x8 glyph-major -> row-interleaved ram_font */
    for (uint8_t g = 0u; g < 95u; ++g) {
        for (uint8_t r = 0u; r < 8u; ++r) {
            size_t idx = (size_t)g * 8u + r;
            h->ram_font[(size_t)r * 128u + g] = (idx < 512u) ? s1[idx] : s2[idx - 512u];
        }
    }
    memcpy(h->pal_fg, s2 + (760u - 512u), 16u);
    memcpy(h->pal_bg, s2 + (776u - 512u), 16u);
    memcpy(h->linecol, s2 + (792u - 512u), 192u);
    h->font_is_custom = 1u;
    h->font_loaded = 1u;
    h->theme_sent = 0u;
    h->theme_send_step = 0u;
    h->font_dirty = 1u;
    h->font_send_page = 0u;
    h->vram_dirty = 1u;
    h->vram_send_row = 0u;
    h->ctrl_dirty = 1u;
}

static void apply_theme(UnBoot6Host *h, uint8_t preset)
{
    if (preset >= BL6_THEME_COUNT) {
        preset = BL6_THEME_DEFAULT;
    }
    h->theme_preset = preset;
    bool keep_custom = (preset == BL6_THEME_DEFAULT && h->sd_theme_found && h->font_is_custom != 0u);
    if (keep_custom) {
        h->theme_sent = 0u;
        h->theme_send_step = 0u;
        h->vram_dirty = 1u;
        h->vram_send_row = 0u;
        h->ctrl_dirty = 1u;
        return;
    }
    bool need_font_upload = (!h->font_loaded) || (h->font_is_custom != 0u);
#ifdef __XTENSA__
    if (h->ram_font) {
        free(h->ram_font);
        h->ram_font = NULL;
    }
#else
    if (need_font_upload) {
        build_default_ram_font(h->ram_font);
    }
#endif
    h->font_loaded = 1u;

    if (preset == BL6_THEME_CUSTOM) {
        uint8_t fg = h->custom_fg;
        uint8_t bg = h->custom_bg;
        uint8_t acc = h->custom_accent;
        uint8_t panel = (rgb332_luma(bg) < 35u) ? (uint8_t)(bg | 0x40u) : (uint8_t)(bg & 0xF6u);
        if (panel == bg) {
            panel = (uint8_t)(bg ^ 0x49u);
        }
        uint8_t hl_fg = (rgb332_luma(acc) >= 34u) ? 0x00u : 0xFFu;
        uint8_t rule_fg = (acc != panel) ? acc : fg;
        for (uint8_t i = 0u; i < 16u; ++i) {
            h->pal_fg[i] = fg;
            h->pal_bg[i] = bg;
        }
        h->pal_fg[1] = hl_fg;
        h->pal_fg[2] = rule_fg;
        h->pal_fg[4] = fg;
        h->pal_fg[5] = 0x07u;
        h->pal_bg[1] = acc;
        h->pal_bg[2] = panel;
        for (uint16_t y = 0u; y < 192u; ++y) {
            h->linecol[y] = ui_default_linecol_at((uint8_t)y);
        }
        h->font_is_custom = 0u;
    } else {
        uint8_t p = (preset == BL6_THEME_DEFAULT) ? 0u : (uint8_t)(preset - 1u);
        if (p >= 9u) {
            p = 0u;
        }
        for (uint32_t k = 0u; k < 6u; ++k) {
            h->pal_fg[k] = bl6_ro_u8(&k_theme_pal_fg[0][0], (uint32_t)p * 6u + k);
            h->pal_bg[k] = bl6_ro_u8(&k_theme_pal_bg[0][0], (uint32_t)p * 6u + k);
        }
        memset(h->pal_fg + 6u, h->pal_fg[0], 10u);
        memset(h->pal_bg + 6u, h->pal_bg[0], 10u);
        for (uint16_t y = 0u; y < 192u; ++y) {
            h->linecol[y] = ui_default_linecol_at((uint8_t)y);
        }
        h->font_is_custom = 0u;
    }

    h->theme_sent = 0u;
    h->theme_send_step = 0u;
    if (need_font_upload) {
        h->font_dirty = 1u;
        h->font_send_page = 0u;
    }
    if (h->mouse_active) {
        h->cur_dirty = 1u;
        h->cur_send_part = 0u;
    }
}

static uint8_t ui_hl_color(const UnBoot6Host *h)
{
    if (h->pal_fg[1] != h->pal_bg[1]) {
        return 0x11u;
    }
    return (h->pal_fg[0] != h->pal_bg[1]) ? 0x01u : 0x10u;
}

static void __attribute__((noinline)) str_copy(char *dst, size_t cap, const char *src)
{
    if (!cap) return;
    size_t i = 0u;
    if (src) {
        while (i + 1u < cap && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static void ui_statusf(UnBoot6Host *h, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(h->status_msg, sizeof(h->status_msg), fmt, ap);
    va_end(ap);
}

static void ui_putf(UnBoot6Host *h, uint8_t row, uint8_t col, uint8_t max_chars, const char *fmt, ...)
{
    char buf[48];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ui_puts(h, row, col, buf, max_chars);
}

static void __attribute__((noinline)) ui_draw_box_rows(UnBoot6Host *h, const char *title, uint8_t title_col,
                             uint8_t top_row, uint8_t bot_row)
{
    memset(&h->vram[(size_t)top_row * BL6_COLS + 3u], BL6_GLYPH_BOX_H, 32u);
    memset(&h->vram[(size_t)bot_row * BL6_COLS + 3u], BL6_GLYPH_BOX_H, 32u);
    ui_put_glyph(h, top_row, 2, BL6_GLYPH_BOX_TL);
    ui_put_glyph(h, top_row, 35, BL6_GLYPH_BOX_TR);
    ui_puts(h, top_row, title_col, title, 20);
    for (uint8_t r = (uint8_t)(top_row + 1u); r < bot_row; ++r) {
        ui_put_glyph(h, r, 2, BL6_GLYPH_BOX_V);
        ui_put_glyph(h, r, 35, BL6_GLYPH_BOX_V);
    }
    ui_put_glyph(h, bot_row, 2, BL6_GLYPH_BOX_BL);
    ui_put_glyph(h, bot_row, 35, BL6_GLYPH_BOX_BR);
}

static void ui_draw_box(UnBoot6Host *h, const char *title, uint8_t title_col, bool with_divider)
{
    ui_draw_box_rows(h, title, title_col, 3u, with_divider ? 16u : 15u);
}

static uint8_t find_online_by_rom_id(const UnBoot6Host *h, const char *rom_id)
{
    if (!h || !h->online || !rom_id || !rom_id[0]) {
        return 0xFFu;
    }
    for (uint8_t i = 0u; i < h->online_count; ++i) {
        if (h->online[i].id[0] && strcasecmp_ascii(h->online[i].id, rom_id) == 0) {
            return i;
        }
    }
    return 0xFFu;
}

static uint8_t live_players_for_rom_id(const UnBoot6Host *h, const char *rom_id)
{
    if (!h || !h->live || !rom_id || !rom_id[0]) {
        return 0u;
    }
    uint8_t n = 0u;
    for (uint8_t i = 0u; i < h->live_count; ++i) {
        if (h->live[i].rom_id[0] && strcasecmp_ascii(h->live[i].rom_id, rom_id) == 0) {
            n++;
        }
    }
    return n;
}

static const char *live_game_label(const UnBoot6Host *h, const UnBoot6LiveEntry *le)
{
    if (!le || !le->rom_id[0]) {
        return "UzeNet Web";
    }
    uint8_t oi = find_online_by_rom_id(h, le->rom_id);
    if (oi != 0xFFu) {
        return h->online[oi].title[0] ? h->online[oi].title : h->online[oi].filename;
    }
    if (strcasecmp_ascii(le->rom_id, "UZRADIO1") == 0) {
        return "UzeNet Radio";
    }
    if (strcasecmp_ascii(le->rom_id, "UNOS0002") == 0 ||
        strcasecmp_ascii(le->rom_id, "UNOS0001") == 0) {
        return "UzeNetOS (UNOS)";
    }
    return le->rom_id;
}

static const char *room_mode_name(uint8_t m)
{
    static const char *const k_rm[4] = { "OFF", "HOST", "JOIN", "AUTO" };
    return k_rm[m < 4u ? m : 0u];
}

static void ui_draw_scrollbar(UnBoot6Host *h, uint8_t top, uint8_t total)
{
    if (total <= BL6_LIST_VISIBLE_ROWS) {
        return;
    }
    uint8_t max_top = (uint8_t)(total - BL6_LIST_VISIBLE_ROWS);
    if (top > max_top) top = max_top;
    uint8_t track = (uint8_t)(BL6_LIST_VISIBLE_ROWS - 2u);
    uint8_t thumb = (uint8_t)(((unsigned)top * (unsigned)(track - 1u) + (unsigned)(max_top / 2u)) / (unsigned)max_top);
    ui_put_glyph(h, 2u, 37u, (uint8_t)('^' - 32));
    for (uint8_t i = 0u; i < track; ++i) {
        ui_put_glyph(h, (uint8_t)(3u + i), 37u, (uint8_t)((i == thumb ? '#' : '|') - 32));
    }
    ui_put_glyph(h, (uint8_t)(2u + BL6_LIST_VISIBLE_ROWS - 1u), 37u, (uint8_t)('v' - 32));
}

static const char * __attribute__((noinline)) marquee_slice(
    const UnBoot6Host *h, const char *s, uint8_t vis_w)
{
    if (h->marquee_off > 0u) {
        size_t tl = strlen(s);
        if (tl > (size_t)vis_w) {
            uint8_t off = h->marquee_off;
            if ((size_t)off > tl - (size_t)vis_w) off = (uint8_t)(tl - (size_t)vis_w);
            s += off;
        }
    }
    return s;
}

static void ui_render(UnBoot6Host *h)
{
    memset(h->vram, 0, sizeof(h->vram));

    /* Row 0: Header bar with BL6.0 + clickable [SD] [NET] [LIVE] [SET] tabs (38 cols: 0..37) */
    if (h->sys_info_valid && h->sys_info.time_valid) {
        ui_putf(h, 0, 0, 11, "BL6.0 %02u:%02u",
                (unsigned)(h->sys_info.hour % 24u), (unsigned)(h->sys_info.minute % 60u));
    } else {
        ui_puts(h, 0, 0, "BL6.0 --:--", 11);
    }
    static const struct { uint8_t col, w, mode; const char *a, *b; } k_tabs[4] = {
        { 12u, 4u, BL6_VIEW_SD,       "[SD]",   " SD "   },
        { 16u, 5u, BL6_VIEW_ONLINE,   "[NET]",  " NET "  },
        { 21u, 6u, BL6_VIEW_LIVE,     "[LIVE]", " LIVE " },
        { 27u, 5u, BL6_VIEW_SETTINGS, "[SET]",  " SET "  }
    };
    uint8_t tab_m = (h->view_mode == BL6_VIEW_COLORS || h->view_mode == BL6_VIEW_DIAG ||
                     h->view_mode == BL6_VIEW_WIFI) ? BL6_VIEW_SETTINGS : h->view_mode;
    for (uint8_t i = 0u; i < 4u; ++i) {
        ui_puts(h, 0, k_tabs[i].col, (tab_m == k_tabs[i].mode) ? k_tabs[i].a : k_tabs[i].b, k_tabs[i].w);
    }
    ui_put_glyph(h, 0, 33, h->sd_ok ? BL6_GLYPH_SD_ICON : (uint8_t)('-' - 32));
    if (h->wifi_bars > 0) {
        uint8_t wg = (uint8_t)(BL6_GLYPH_WIFI_1 + (h->wifi_bars > 3 ? 2 : h->wifi_bars - 1));
        ui_put_glyph(h, 0, 35, wg);
    }
    if (h->mouse_active) {
        ui_put_glyph(h, 0, 37, BL6_GLYPH_CURSOR);
    }

    /* Row 1: Seamless 6x8 top rule */
    memset(h->vram + BL6_COLS, BL6_GLYPH_BOX_H, BL6_COLS);

    if (h->view_mode == BL6_VIEW_DIAG) {
        ui_draw_box(h, " SYSTEM INFO ", 12u, false);
        const UnBoot6SysInfo *si = &h->sys_info;
        ui_putf(h, 4, 4, 30, "FW:%lu RST:%u %s",
                (unsigned long)si->fw_build, (unsigned)si->reset_reason,
                h->pa7_flow_active ? "1.79M" : "99K");
        ui_putf(h, 5, 4, 30, "SSID: %.24s",
                si->ssid[0] ? si->ssid : (si->wifi_connected ? "(CONNECTED)" : "DISCONNECTED"));
        ui_putf(h, 6, 4, 30, "IP:%.15s %ddBm",
                h->lan_ip[0] ? h->lan_ip : "0.0.0.0", (int)si->rssi);
        if (si->time_valid) {
            ui_putf(h, 7, 4, 30, "CLK : %02u:%02u (NTP)", (unsigned)si->hour, (unsigned)si->minute);
        } else {
            ui_p30(h, 7, "CLK : NOT SYNCED");
        }
        ui_putf(h, 8, 4, 30, "PKI : CA:%s CRT:%s KEY:%s",
                (si->pki_mask & 1u) ? "OK" : "--",
                (si->pki_mask & 2u) ? "OK" : "--",
                (si->pki_mask & 4u) ? "OK" : "--");
        ui_putf(h, 9, 4, 30, "ROOM: %s", room_mode_name(si->softap_room));
        ui_putf(h, 10, 4, 30, "CRSH: %.24s",
                si->crash_present ? si->crash_summary : "NONE");
        ui_p30(h, 12, "[A] LINK TEST  [X] CLR CRASH");
        ui_p30(h, 13, "[Y] WIFI SETUP [B] BACK");
    } else if (h->view_mode == BL6_VIEW_WIFI) {
        ui_draw_box(h, " WI-FI SETUP ", 12u, false);
        ui_put_glyph(h, (uint8_t)(5u + h->wifi_field * 2u), 3, BL6_GLYPH_ARROW_R);
        ui_putf(h, 5, 5, 29, "SSID: %.22s_", h->wifi_ssid);
        ui_putf(h, 7, 5, 29, "PASS: %.22s_", h->wifi_pass);
        ui_puts(h, 9, 5, "[ SAVE & CONNECT ]", 29);
        size_t clen = sizeof(k_wifi_osk_chars) - 1u;
        char strip[28];
        for (int k = -4; k <= 4; ++k) {
            int ci = ((int)h->wifi_char_idx + k + (int)clen) % (int)clen;
            strip[(k + 4) * 2] = (k == 0) ? '[' : ' ';
            strip[(k + 4) * 2 + 1] = (char)bl6_ro_u8((const uint8_t *)k_wifi_osk_chars, (uint32_t)ci);
        }
        strip[18] = ']';
        strip[19] = '\0';
        ui_putf(h, 11, 5, 29, "CHR: %s", strip);
        ui_p30(h, 13, "KB:TYPE  PAD:U/D=CHR R=ADD");
        ui_p30(h, 14, "L=DEL SEL:FIELD A:NEXT/JOIN");
    } else if (h->view_mode == BL6_VIEW_COLORS) {
        /* Centered RGB332 Color Tweaker modal window (rows 3..15, cols 2..35) */
        ui_draw_box(h, " CUSTOM COLORS ", 11u, false);
        static const char *const k_grp[3] = { "Text", "Back", "Acc " };
        static const char *const k_ch[3]  = { "Red  ", "Green", "Blue " };
        const uint8_t rgb[3] = { h->custom_fg, h->custom_bg, h->custom_accent };
        for (uint8_t i = 0u; i < 9u; ++i) {
            uint8_t vrow = (uint8_t)(4u + i);
            if (i == h->color_sel) ui_put_glyph(h, vrow, 4, BL6_GLYPH_ARROW_R);
            uint8_t ch = (uint8_t)(i % 3u);
            uint8_t mv = (ch == 2u) ? 3u : 7u;
            uint8_t val = (uint8_t)((rgb[i / 3u] >> (ch * 3u)) & mv);
            char bar[8];
            for (uint8_t k = 0u; k < mv; ++k) bar[k] = (k < val) ? '=' : '.';
            bar[mv] = '\0';
            ui_putf(h, vrow, 6, 28, "%s %s [%-7s] %u", k_grp[i / 3u], k_ch[ch], bar, (unsigned)val);
        }
        if (h->color_sel == 9u) {
            ui_put_glyph(h, 13, 4, BL6_GLYPH_ARROW_R);
        }
        ui_puts(h, 13, 6, "Done       : BACK TO SET", 28);
        ui_putf(h, 14, 6, 28, "FG:%02X  BG:%02X  ACC:%02X",
                (unsigned)h->custom_fg, (unsigned)h->custom_bg, (unsigned)h->custom_accent);
    } else if (h->view_mode == BL6_VIEW_SETTINGS) {
        /* Full-height 34x17 bordered Settings window (rows 2..18, cols 2..35):
         * all 15 options fit on one screen at once with zero scrolling or arrows! */
        ui_draw_box_rows(h, " SETTINGS ", 14u, 2u, 18u);

        static const char *const labels[BL6_SETTINGS_COUNT] = {
            "Auto-Boot", "Auto-Update", "Theme", "UI Audio", "Custom RGB",
            "1-ROM Boot", "LAN Push", "Safe Delay", "SD CRC", "Online Sync",
            "Boot Shell", "Presence", "LAN Room", "System Info", "Wi-Fi Setup"
        };
        const char *vals[BL6_SETTINGS_COUNT];
        vals[0] = (h->boot_pref_val == 1u || h->boot_pref_val == 0xFFu) ? "LAST GAME" : "MENU";
        vals[1] = h->auto_update ? "ON" : "OFF";
        vals[2] = theme_preset_name(h);
        vals[3] = sfx_mode_name(h->sfx_mode);
        vals[4] = "EDIT COLORS";
        vals[5] = h->auto_flash_single ? "ON" : "OFF";
        vals[6] = h->lan_push ? "ON (:6060)" : "OFF";
        vals[7] = (h->ee_flags & BL6_EEFLAG_SAFE_DELAY) ? "ON (4.25S)" : "OFF";
        vals[8] = (h->ee_flags & BL6_EEFLAG_NO_SD_CRC) ? "OFF (FAST)" : "ON";
        vals[9] = (h->t5_catalog_active || h->http_cat_pending) ? "SYNCING..." : "SYNC NOW";
        vals[10] = (h->return_sticky && strcasecmp_ascii(h->return_rom, "UNOS.UZE") == 0)
                   ? "UNOS.UZE" : "BL6 MENU";
        vals[11] = h->hide_presence ? "HIDE" : "SHOW";
        vals[12] = room_mode_name(h->sys_info.softap_room);
        vals[13] = "DIAGNOSTICS";
        vals[14] = "JOIN SSID";

        h->settings_scroll = 0u;
        for (uint8_t i = 0u; i < BL6_SETTINGS_COUNT; ++i) {
            uint8_t vrow = (uint8_t)(3u + i);
            if (i == h->settings_sel) {
                ui_put_glyph(h, vrow, 4, BL6_GLYPH_ARROW_R);
            }
            ui_putf(h, vrow, 6, 28, "%-11s: %-14s", labels[i], vals[i]);
        }
    } else if (h->view_mode == BL6_VIEW_ROM_INFO) {
        /* Centered .UZE Peripheral & ROM Details popup (rows 3..16, cols 2..35) */
        ui_draw_box(h, " ROM INFO ", 14u, true);
        const UnBoot6RomEntry *re = NULL;
        bool is_net = (h->prev_view_mode == BL6_VIEW_ONLINE && h->online && h->online_sel_idx < h->online_count);
        if (is_net) {
            const UnBoot6OnlineEntry *oe = &h->online[h->online_sel_idx];
            unsigned kb = (unsigned)((oe->size + 1023u) / 1024u);
            ui_p30(h, 5, oe->title[0] ? oe->title : oe->filename);
            ui_putf(h, 6, 4, 30, "%-12s %3uK B:%lu", oe->filename, kb > 999u ? 999u : kb, (unsigned long)oe->build);
            if (oe->local_idx < h->rom_count) {
                re = &h->roms[oe->local_idx];
            } else if (oe->local_idx == BL6_LOCAL_IDX_OTHER_PAGE) {
                ui_p30(h, 8, "ON SD (OTHER PAGE)");
            } else {
                ui_p30(h, 8, "NOT ON SD (X:SAVE)");
                if (oe->size > 512u + (uint32_t)BL6_MAX_FLASH_PAGES * 256u) {
                    ui_p30(h, 10, "EXTRA DATA: SAVES TO SD");
                }
            }
        } else if (h->sel_idx < h->rom_count) {
            char ntmp[13], ftmp[13];
            re = &h->roms[h->sel_idx];
            const char *rfname = rom_get_filename(re, ftmp);
#ifdef BL6_COMPACT_ROMS
            const UnBoot6VisMeta *vm = vis_meta_find(h, re->cluster);
            unsigned kb = rom_prog_kb_from(re, vm);
            const char *rname = (vm && vm->name[0]) ? vm->name : format_fn83_str(ntmp, re->fn83, true);
            uint16_t ryear = (h->icon_loaded_idx == h->sel_idx) ? h->sel_year : 0u;
            const char *rauth = (h->icon_loaded_idx == h->sel_idx) ? h->sel_author : "";
#else
            unsigned kb = rom_prog_kb(h, re);
            const char *rname = rom_display_name(h, re, ntmp);
            uint16_t ryear = re->year;
            const char *rauth = re->author;
#endif
            if (ryear >= 1970u && ryear <= 2100u) {
                ui_putf(h, 5, 4, 30, "%.23s (%u)", rname, (unsigned)ryear);
            } else {
                ui_p30(h, 5, rname);
            }
            ui_putf(h, 6, 4, 30, "%-12s %2uK %.13s", rfname, kb > 99u ? 99u : kb, rauth);
        }
        if (re) {
            bool loaded = (!is_net && h->icon_loaded_idx == h->sel_idx);
            uint8_t banks = loaded ? h->sel_spiram_banks : 0u;
            uint8_t uart  = loaded ? h->sel_uart : 0u;
#ifdef BL6_COMPACT_ROMS
            const UnBoot6VisMeta *vm = vis_meta_find(h, re->cluster);
            uint8_t pd = vm ? vm->pdefault : 0u;
            uint8_t ps = vm ? vm->psupport : 0u;
#else
            uint8_t pd = rom_pdefault(h, re);
            uint8_t ps = rom_psupport(h, re);
#endif
            char pbuf[31];
            ui_p30(h, 8, "DEFAULT (REC):");
            format_periph_list(pbuf, sizeof(pbuf), pd, banks, (uart & BL6_UART_UZELINK_DEF) != 0u, "JOYPAD");
            ui_p30(h, 9, pbuf);
            ui_p30(h, 11, "SUPPORTED:");
            format_periph_list(pbuf, sizeof(pbuf), ps, banks, (uart & BL6_UART_UZELINK_SUP) != 0u, "JOYPAD ONLY");
            ui_p30(h, 12, pbuf);
            if (loaded && (h->sel_jamma || h->sel_video || h->sel_dep_len)) {
                ui_putf(h, 14, 4, 30, "JM:%02X VID:%02X DATA:+%luK",
                        (unsigned)h->sel_jamma, (unsigned)h->sel_video,
                        (unsigned long)((h->sel_dep_len + 1023u) / 1024u));
            }
        }
    } else if (h->view_mode == BL6_VIEW_LIVE) {
        /* Rows 2..16: Live UzeNet players & active rooms (RULIV1) */
        if (h->live_count == 0u) {
            const char *msg = h->http_live_pending ? "SYNCING LIVE..."
                              : (h->live_synced ? "NO PLAYERS ONLINE (Y:REFRESH)"
                                                : "PRESS Y TO CHECK UZENET LIVE");
            ui_puts(h, 8, 4, msg, 32);
        } else {
            if (h->live_sel_idx >= h->live_count) {
                h->live_sel_idx = (uint8_t)(h->live_count - 1u);
            }
            if (h->live_sel_idx < h->live_scroll_top) {
                h->live_scroll_top = h->live_sel_idx;
            } else if (h->live_sel_idx >= h->live_scroll_top + BL6_LIST_VISIBLE_ROWS) {
                h->live_scroll_top = (uint8_t)(h->live_sel_idx - BL6_LIST_VISIBLE_ROWS + 1u);
            }
            for (uint8_t row = 0u; row < BL6_LIST_VISIBLE_ROWS; ++row) {
                uint8_t idx = (uint8_t)(h->live_scroll_top + row);
                if (idx >= h->live_count) {
                    break;
                }
                uint8_t vrow = (uint8_t)(2u + row);
                if (idx == h->live_sel_idx) {
                    ui_put_glyph(h, vrow, 1, BL6_GLYPH_ARROW_R);
                }
                const UnBoot6LiveEntry *le = &h->live[idx];
                ui_puts(h, vrow, 3, le->name, 12);
                ui_puts(h, vrow, 16, live_game_label(h, le), 16);
                char badge[8];
                if (le->slots > 0u) {
                    snprintf(badge, sizeof(badge), "%u/%u",
                             (unsigned)(le->players > 9u ? 9u : le->players),
                             (unsigned)(le->slots > 9u ? 9u : le->slots));
                } else if (le->state == BL6_LIVE_STATE_WAIT) {
                    strcpy(badge, "WAIT");
                } else if (le->state == BL6_LIVE_STATE_RADIO) {
                    strcpy(badge, "RAD");
                } else if (le->state == BL6_LIVE_STATE_PLAY) {
                    strcpy(badge, "PLAY");
                } else {
                    strcpy(badge, "WEB");
                }
                ui_puts(h, vrow, 33, badge, 4);
            }
            ui_draw_scrollbar(h, h->live_scroll_top, h->live_count);
        }
    } else if (h->view_mode == BL6_VIEW_ONLINE) {
        /* Rows 2..16: Online Catalog (RUCAT3 HTTP / Room Tunnel 5) with Tier/Category filter */
        online_ensure_valid_sel(h);
        uint8_t ovcnt = online_visible_count(h);
        if (h->online_count == 0u) {
            const char *msg = (h->t5_catalog_active || h->http_cat_pending)
                                  ? "SYNCING..."
                                  : "NO ONLINE CATALOG (Y:SYNC)";
            ui_puts(h, 8, 5, msg, 30);
        } else if (ovcnt == 0u) {
            ui_puts(h, 8, 4, "NO ROMS IN FILTER (L/R SHLDR)", 32);
        } else {
            uint8_t opos = online_visible_pos_of(h, h->online_sel_idx);
            if (opos < h->online_scroll_top) {
                h->online_scroll_top = opos;
            } else if (opos >= h->online_scroll_top + BL6_LIST_VISIBLE_ROWS) {
                h->online_scroll_top = (uint8_t)(opos - BL6_LIST_VISIBLE_ROWS + 1u);
            }
            for (uint8_t row = 0; row < BL6_LIST_VISIBLE_ROWS; ++row) {
                uint8_t idx = online_nth_visible(h, (uint8_t)(h->online_scroll_top + row));
                if (idx == 0xFFu) {
                    break;
                }
                uint8_t vrow = (uint8_t)(2u + row);
                if (idx == h->online_sel_idx) {
                    ui_put_glyph(h, vrow, 1, BL6_GLYPH_ARROW_R);
                }
                const UnBoot6OnlineEntry *oe = &h->online[idx];
                const char *otxt = oe->title[0] ? oe->title : oe->filename;
                if (idx == h->online_sel_idx) otxt = marquee_slice(h, otxt, 25u);
                ui_puts(h, vrow, 3, otxt, 25);
                uint8_t lp = live_players_for_rom_id(h, oe->id);
                if (lp > 0u && oe->local_idx != 0xFFu && !oe->update_avail) {
                    ui_putf(h, vrow, 29, 3, "%uP", (unsigned)(lp > 99u ? 99u : lp));
                } else {
                    const char *tag = (oe->local_idx == 0xFFu) ? "NEW"
                                      : (oe->update_avail ? "UPD" : "OK ");
                    ui_puts(h, vrow, 29, tag, 3);
                }
                unsigned kb = (unsigned)((oe->size + 1023u) / 1024u);
                ui_putf(h, vrow, 33, 4, "%3uK", kb > 999u ? 999u : kb);
            }
            ui_draw_scrollbar(h, h->online_scroll_top, ovcnt);
        }
    } else {
        /* Rows 2..16: Scrollable SD ROM & Folder list (filtered by ALL/FAV/UPD) */
        sd_ensure_valid_sel(h);
        uint8_t vcnt = sd_visible_count(h);
        if (vcnt == 0u) {
            const char *msg = !h->sd_ok ? "INSERT SD CARD (AUTO-RETRY)"
                                        : (h->sd_filter == BL6_FILTER_FAV ? "NO FAVORITES (X TO STAR)"
                                        : (h->sd_filter == BL6_FILTER_UPD ? "ALL ROMS UP TO DATE"
#ifndef BL6_COMPACT_ROMS
                                        : (h->sd_filter >= BL6_FILTER_MOUSE ? "NO ROMS MATCH PERIPHERAL"
#endif
                                                                            : "NO .UZE FILES IN FOLDER"
#ifndef BL6_COMPACT_ROMS
                                        )
#endif
                                        ));
            ui_puts(h, 8, 5, msg, 30);
        } else {
            uint8_t spos = sd_visible_pos_of(h, h->sel_idx);
            if (spos < h->scroll_top) {
                h->scroll_top = spos;
            } else if (spos >= h->scroll_top + BL6_LIST_VISIBLE_ROWS) {
                h->scroll_top = (uint8_t)(spos - BL6_LIST_VISIBLE_ROWS + 1u);
            }

            for (uint8_t row = 0; row < BL6_LIST_VISIBLE_ROWS; ++row) {
                uint8_t idx = sd_nth_visible(h, (uint8_t)(h->scroll_top + row));
                if (idx == 0xFFu) {
                    break;
                }
                uint8_t vrow = (uint8_t)(2u + row);
                const UnBoot6RomEntry *re = &h->roms[idx];
                char ntmp[13];
                if (idx == h->sel_idx) {
                    ui_put_glyph(h, vrow, 1, BL6_GLYPH_ARROW_R);
                }
                if (rom_is_dir(re)) {
                    ui_put_glyph(h, vrow, 2, BL6_GLYPH_FOLDER);
                    ui_puts(h, vrow, 4, rom_display_name(h, re, ntmp), 25);
                    ui_puts(h, vrow, 32, "<DIR>", 5);
                } else {
                    if (rom_is_fav(re)) {
                        ui_put_glyph(h, vrow, 2, BL6_GLYPH_STAR);
                    }
#ifdef BL6_COMPACT_ROMS
                    const UnBoot6VisMeta *vm = vis_meta_find(h, re->cluster);
                    const char *rtxt = (vm && vm->name[0]) ? vm->name : format_fn83_str(ntmp, re->fn83, true);
                    unsigned kb = rom_prog_kb_from(re, vm);
#else
                    const char *rtxt = rom_display_name(h, re, ntmp);
                    unsigned kb = rom_prog_kb(h, re);
#endif
                    if (idx == h->sel_idx) rtxt = marquee_slice(h, rtxt, 26u);
                    ui_puts(h, vrow, 3, rtxt, 26);
                    if (rom_is_upd(re)) {
                        ui_puts(h, vrow, 30, "UPD", 3);
                    } else {
                        uint8_t oidx = rom_find_online_idx(h, idx);
                        if (oidx != 0xFFu && h->online && oidx < h->online_count) {
                            uint8_t lp = live_players_for_rom_id(h, h->online[oidx].id);
                            if (lp > 0u) {
                                ui_putf(h, vrow, 30, 3, "%uP", (unsigned)(lp > 99u ? 99u : lp));
                            }
                        }
                    }
                    ui_putf(h, vrow, 34, 3, "%2uK", kb > 99u ? 99u : kb);
                }
            }
            ui_draw_scrollbar(h, h->scroll_top, vcnt);
        }
    }

    /* Row 17: Seamless divider with embedded compact index/filter badge (recovers row 23 -> 184 lines!) */
    if (h->view_mode != BL6_VIEW_SETTINGS) {
    memset(h->vram + 17u * BL6_COLS, BL6_GLYPH_BOX_H, BL6_COLS);
    {
        char badge[32];
        if (h->view_mode == BL6_VIEW_LIVE) {
            unsigned cur = h->live_count ? (unsigned)(h->live_sel_idx + 1u) : 0u;
            snprintf(badge, sizeof(badge), " %u/%u ON:%u ",
                     cur, (unsigned)h->live_count, (unsigned)h->live_total);
        } else if (h->view_mode == BL6_VIEW_ONLINE) {
            uint8_t ovcnt = online_visible_count(h);
            unsigned cur = ovcnt ? (unsigned)(online_visible_pos_of(h, h->online_sel_idx) + 1u) : 0u;
            if (h->online_has_meta) {
                static const char *const k_ts[3] = { "ALL", "OFF", "WIP" };
                static const char *const k_cs[4] = { "ALL", "GAM", "APP", "EMU" };
                snprintf(badge, sizeof(badge), " %u/%u [%s][%s] ", cur, (unsigned)ovcnt,
                         k_ts[h->online_tier_filter < 3u ? h->online_tier_filter : 0u],
                         k_cs[h->online_cat_filter < 4u ? h->online_cat_filter : 0u]);
            } else {
                snprintf(badge, sizeof(badge), " %u/%u NET ", cur, (unsigned)ovcnt);
            }
        } else if (h->view_mode == BL6_VIEW_ROM_INFO) {
            str_copy(badge, sizeof(badge), " .UZE FLAGS ");
        } else if (h->view_mode == BL6_VIEW_COLORS ||
                   h->view_mode == BL6_VIEW_DIAG || h->view_mode == BL6_VIEW_WIFI) {
            snprintf(badge, sizeof(badge), " %.20s ", theme_preset_name(h));
        } else {
            uint8_t vcnt = sd_visible_count(h);
            unsigned cur = vcnt ? (unsigned)(sd_visible_pos_of(h, h->sel_idx) + 1u) : 0u;
            unsigned tot = (unsigned)vcnt;
#ifdef BL6_COMPACT_ROMS
            if (h->sd_filter == BL6_FILTER_ALL && h->sd_total_roms > h->rom_count) {
                cur = vcnt ? (unsigned)(h->sd_page_start + cur) : 0u;
                tot = (unsigned)h->sd_total_roms;
            }
#endif
            const char *flt = sd_filter_tag(h->sd_filter);
            if (h->dir_depth > 0u && h->cur_dir_name[0]) {
                snprintf(badge, sizeof(badge), " %u/%u %s /%.10s ",
                         cur, tot, flt, h->cur_dir_name);
            } else {
                snprintf(badge, sizeof(badge), " %u/%u %s %s ",
                         cur, tot, flt, h->sd_theme_found ? "THM" : "STD");
            }
        }
        size_t blen = strlen(badge);
        if (blen > 34u) blen = 34u;
        uint8_t bcol = (uint8_t)(BL6_COLS - 1u - blen);
        ui_puts(h, 17, bcol, badge, (uint8_t)blen);
    }
    }

    /* Rows 18..21: Details panel + BL5 2-line .UZE description (cols 4..37 beside 16x16 icon!) */
    if (h->view_mode == BL6_VIEW_ROM_INFO) {
        if (h->prev_view_mode == BL6_VIEW_SD && h->sel_desc1[0]) {
            ui_p36(h, 18, h->sel_desc1);
            if (h->sel_desc2[0]) ui_p36(h, 19, h->sel_desc2);
        } else {
            ui_p36(h, 18, ".UZE FLAGS");
            ui_p36(h, 19, "CLICK OR B TO CLOSE");
        }
    } else if (h->view_mode == BL6_VIEW_DIAG || h->view_mode == BL6_VIEW_WIFI ||
               h->view_mode == BL6_VIEW_COLORS) {
        const char *l1 = (h->view_mode == BL6_VIEW_DIAG) ? "DIAGNOSTICS"
                         : (h->view_mode == BL6_VIEW_WIFI ? "WI-FI SETUP" : "RGB332 PALETTE EDITOR");
        const char *l2 = (h->view_mode == BL6_VIEW_DIAG) ? "TLS TEST, PKI & CRASH LOG"
                         : (h->view_mode == BL6_VIEW_WIFI ? "SAVE & CONNECT" : "SAVED AUTOMATICALLY");
        ui_p36(h, 18, l1);
        ui_p36(h, 19, l2);
    } else if (h->view_mode == BL6_VIEW_SETTINGS) {
#ifdef BL6_COMPACT_ROMS
        unsigned sd_cnt = (h->sd_total_roms > h->rom_count) ? (unsigned)h->sd_total_roms : (unsigned)h->rom_count;
#else
        unsigned sd_cnt = (unsigned)h->rom_count;
#endif
        ui_putf(h, 19, 1, 36, "SD:%u NET:%u ON:%u  %.15s",
                sd_cnt, (unsigned)h->online_count,
                (unsigned)h->live_total, h->lan_ip[0] ? h->lan_ip : theme_preset_name(h));
        if (h->return_rom[0]) {
            ui_putf(h, 20, 1, 36, "RET:%.12s(%s) FAV:%u",
                    h->return_rom, h->return_sticky ? "STICKY" : "1X", (unsigned)h->fav_count);
        } else {
            ui_putf(h, 20, 1, 36, "THM:%s FAV:%u %s",
                    h->sd_theme_found ? "OK" : "NO", (unsigned)h->fav_count,
                    h->lan_push ? "LAN:6060" : BL6_VERSION_STR);
        }
    } else if (h->view_mode == BL6_VIEW_LIVE) {
        if (h->live_count > 0u) {
            const UnBoot6LiveEntry *le = &h->live[h->live_sel_idx];
            ui_puts(h, 18, 1, le->name, 22);
            ui_putf(h, 18, 24, 13, h->hide_presence ? "ONLINE:%u(H)" : "ONLINE:%u",
                    (unsigned)h->live_total);
            const char *glabel = live_game_label(h, le);
            if (le->slots > 0u) {
                ui_putf(h, 19, 1, 36, "%.22s  %s %u/%u",
                        glabel, (le->state == BL6_LIVE_STATE_WAIT) ? "WAIT" : "PLAY",
                        (unsigned)le->players, (unsigned)le->slots);
            } else {
                ui_putf(h, 19, 1, 36, "%.24s  %s", glabel,
                        (le->state == BL6_LIVE_STATE_RADIO) ? "RADIO" : (le->rom_id[0] ? "IN GAME" : "IDLE"));
            }
            if (le->rom_id[0]) {
                bool is_full = (le->slots > 0u && le->players >= le->slots);
                uint8_t oi = find_online_by_rom_id(h, le->rom_id);
                const char *act = is_full ? "ROOM FULL - A:SPECTATE"
                                  : ((oi != 0xFFu && h->online[oi].local_idx < h->rom_count) ? "A:LAUNCH LOCAL & JOIN"
                                  : (oi != 0xFFu ? "A:STREAM ROM & JOIN" : "A:LAUNCH SD ROM"));
                ui_p36(h, 20, act);
            } else {
                ui_p36(h, 20, "NOT IN A JOINABLE GAME");
            }
        } else {
            ui_p36(h, 18, h->hide_presence ? "UZENET LIVE (HIDDEN)" : "UZENET LIVE PRESENCE");
            ui_p36(h, 19, "ONLINE PLAYERS & ROOMS");
        }
    } else if (h->view_mode == BL6_VIEW_ONLINE && h->online_count > 0) {
        const UnBoot6OnlineEntry *oe = &h->online[h->online_sel_idx];
        ui_p36(h, 18, oe->title[0] ? oe->title : oe->filename);
        ui_putf(h, 19, 1, 36, "%-12s ID:%-8s B:%lu",
                oe->filename, oe->id, (unsigned long)oe->build);
        uint8_t lp = live_players_for_rom_id(h, oe->id);
        if (lp > 0u) {
            ui_putf(h, 20, 1, 36, "LIVE NOW: %u PLAYER%s ONLINE",
                    (unsigned)lp, lp == 1u ? "" : "S");
        }
    } else if (h->view_mode == BL6_VIEW_SD && sd_visible_count(h) > 0u) {
        const UnBoot6RomEntry *e = &h->roms[h->sel_idx];
        char ntmp[13];
        if (rom_is_dir(e)) {
            ui_p36(h, 18, rom_display_name(h, e, ntmp));
            ui_puts(h, 19, 1, rom_is_parent_dir(e) ? "Parent directory"
                                                   : "SD directory", 36);
        } else {
#ifdef BL6_COMPACT_ROMS
            const UnBoot6VisMeta *vm = vis_meta_find(h, e->cluster);
            const char *ename = (vm && vm->name[0]) ? vm->name : format_fn83_str(ntmp, e->fn83, true);
            bool show_icon = (h->icon_loaded_idx == h->sel_idx) && (vm && vm->has_icon != 0u);
            uint16_t eyear = (h->icon_loaded_idx == h->sel_idx) ? h->sel_year : 0u;
            const char *eauth = (h->icon_loaded_idx == h->sel_idx) ? h->sel_author : "";
            uint8_t ps = vm ? vm->psupport : 0u;
            uint8_t pd = vm ? vm->pdefault : 0u;
#else
            const char *ename = rom_display_name(h, e, ntmp);
            bool show_icon = rom_has_icon(h, e);
            uint16_t eyear = e->year;
            const char *eauth = e->author;
            uint8_t ps = rom_psupport(h, e);
            uint8_t pd = rom_pdefault(h, e);
#endif
            uint8_t text_col = show_icon ? 4u : 1u;
            uint8_t max_w = show_icon ? 28u : 31u;
            ui_puts(h, 18, text_col, ename, max_w);
            if (eyear >= 1970u && eyear <= 2100u) {
                ui_putf(h, 18, 33, 4, "%u", (unsigned)eyear);
            }
            ui_puts(h, 19, text_col, eauth[0] ? eauth : "Uzebox ROM", max_w);
            uint8_t oidx = rom_find_online_idx(h, h->sel_idx);
            if (oidx != 0xFFu && h->online && oidx < h->online_count) {
                uint8_t lp = live_players_for_rom_id(h, h->online[oidx].id);
                if (lp > 0u) {
                    ui_putf(h, 19, 33, 4, "%uP", (unsigned)(lp > 99u ? 99u : lp));
                }
            }
            if (h->sel_desc1[0]) {
                ui_p36(h, 20, h->sel_desc1);
            }
            if (!h->status_msg[0]) {
                if (h->sel_desc2[0]) {
                    ui_p36(h, 21, h->sel_desc2);
                } else if (ps || pd) {
                    char pbuf[31];
                    format_periph_list(pbuf, sizeof(pbuf), pd ? pd : ps,
                                       (h->icon_loaded_idx == h->sel_idx) ? h->sel_spiram_banks : 0u,
                                       false, NULL);
                    ui_putf(h, 21, 1, 36, "%s:%s", pd ? "REC" : "SUP", pbuf);
                }
            }
        }
    }

    /* Row 21: Status / message line (overrides desc2 briefly on action) */
    if (h->status_msg[0]) {
        ui_p36(h, 21, h->status_msg);
    }

    /* Row 22: Controls hint (final visible row of 23-row / 184-line active frame) */
    const char *hint = "A:RUN X:FAV Y:FILT L/R:TAB SEL:SET";
    if (h->view_mode == BL6_VIEW_ROM_INFO) hint = "A:LAUNCH   B/CLICK:CLOSE";
    else if (h->view_mode == BL6_VIEW_DIAG) hint = "A:TEST  X:CLR CRASH  Y:WIFI  B:BACK";
    else if (h->view_mode == BL6_VIEW_WIFI) hint = "A:NEXT/JOIN  SEL:FIELD  B/ESC:BACK";
    else if (h->view_mode == BL6_VIEW_COLORS) hint = "U/D:CHAN  L/R:ADJUST  B/A:BACK";
    else if (h->view_mode == BL6_VIEW_SETTINGS) hint = "U/D:ITEM  L/R/A:CHANGE  B/SEL:BACK";
    else if (h->view_mode == BL6_VIEW_LIVE) {
        bool is_full = (h->live_count > 0u && h->live_sel_idx < h->live_count &&
                        h->live[h->live_sel_idx].slots > 0u &&
                        h->live[h->live_sel_idx].players >= h->live[h->live_sel_idx].slots);
        hint = is_full ? "A:WATCH Y:REFRESH L/R:TAB SEL:SET"
                       : "A:JOIN Y:REFRESH L/R:TAB SEL:SET";
    } else if (h->view_mode == BL6_VIEW_ONLINE) hint = "A:PLAY X:SAVE Y:SYNC L1/R1:FILT";
    ui_p36(h, 22, hint);

    /* Compact 3-row "LAN CONTROL" boxed overlay in bottom-right corner while active */
    if (h->lan_ctl_ticks > 0u) {
        ui_put_glyph(h, 18, 22, BL6_GLYPH_BOX_TL);
        ui_put_glyph(h, 20, 22, BL6_GLYPH_BOX_BL);
        for (uint8_t c = 23u; c <= 35u; ++c) {
            ui_put_glyph(h, 18, c, BL6_GLYPH_BOX_H);
            ui_put_glyph(h, 20, c, BL6_GLYPH_BOX_H);
        }
        ui_put_glyph(h, 18, 36, BL6_GLYPH_BOX_TR);
        ui_put_glyph(h, 20, 36, BL6_GLYPH_BOX_BR);
        ui_put_glyph(h, 19, 22, BL6_GLYPH_BOX_V);
        ui_puts(h, 19, 23, " LAN CONTROL ", 13);
        ui_put_glyph(h, 19, 36, BL6_GLYPH_BOX_V);
    }

    /* Update ui_ctrl highlight & icon placement (200 = BL6_CUR_HIDDEN) */
    uint8_t hl_line = BL6_CUR_HIDDEN;
    uint8_t icon_y = BL6_CUR_HIDDEN;
    if (h->view_mode == BL6_VIEW_WIFI) {
        hl_line = (uint8_t)((5u + h->wifi_field * 2u) * 8u);
    } else if (h->view_mode == BL6_VIEW_COLORS) {
        hl_line = (uint8_t)((4u + h->color_sel) * 8u);
    } else if (h->view_mode == BL6_VIEW_SETTINGS) {
        hl_line = (uint8_t)((3u + h->settings_sel) * 8u);
    } else if (h->view_mode == BL6_VIEW_LIVE && h->live_count > 0u) {
        hl_line = (uint8_t)((2u + (h->live_sel_idx - h->live_scroll_top)) * 8u);
    } else if (h->view_mode == BL6_VIEW_ONLINE && online_visible_count(h) > 0u) {
        hl_line = (uint8_t)((2u + (online_visible_pos_of(h, h->online_sel_idx) - h->online_scroll_top)) * 8u);
    } else if (h->view_mode == BL6_VIEW_SD && sd_visible_count(h) > 0u) {
        hl_line = (uint8_t)((2u + (sd_visible_pos_of(h, h->sel_idx) - h->scroll_top)) * 8u);
#ifdef BL6_COMPACT_ROMS
        const UnBoot6VisMeta *vm = (h->icon_loaded_idx == h->sel_idx && !rom_is_dir(&h->roms[h->sel_idx]))
                                       ? vis_meta_find(h, h->roms[h->sel_idx].cluster) : NULL;
        if (vm && vm->has_icon != 0u) {
#else
        if (!rom_is_dir(&h->roms[h->sel_idx]) && rom_has_icon(h, &h->roms[h->sel_idx])) {
#endif
            icon_y = 144u;
        }
    }
    h->ui_ctrl[BL6_CTRL_HL_LINE] = hl_line;
    h->ui_ctrl[BL6_CTRL_HL_COLOR] = ui_hl_color(h);
    h->ui_ctrl[BL6_CTRL_ICON_Y] = icon_y;
    if (!h->vram_dirty) {
        h->vram_send_row = 0u;
    }
    h->vram_dirty = 1u;
    h->ctrl_dirty = 1u;
    if (h->mouse_active) {
        h->cur_dirty = 1u;
        h->cur_send_part = 0u;
    }
}

/* cur_dirty bit flags: FULL=needs 8x10+glyphs, MOVE=mouse moved (60 Hz 1-frame), HQ=refine next idle frame */
#define BL6_CUR_DIRTY_FULL 0x01u
#define BL6_CUR_DIRTY_MOVE 0x02u
#define BL6_CUR_DIRTY_HQ   0x04u

/* Composite pixel-exact 18x10 RGB332 cursor window from live 6x8 RAM font & theme.
 * When fast_motion is true, renders a crisp 5x7 outlined pointer onto exact per-scanline
 * bg/hl_color (skipping text glyphs) so RLE + ui_ctrl ALWAYS fits in 1 single PA7 frame! */
static void ui_composite_cursor(UnBoot6Host *h, bool fast_motion)
{
    if (!h->mouse_active) {
        h->ui_ctrl[BL6_CTRL_CUR_Y] = BL6_CUR_HIDDEN;
        h->ui_ctrl[BL6_CTRL_CUR_COL_P1] = 1u;
        h->ctrl_dirty = 1u;
        if (h->icon_cur_overlap) {
            memcpy(h->icon_u.icons.icon_buf, h->icon_u.icons.icon_raw, 256u);
            h->icon_dirty = 1u;
            h->icon_send_part = 0u;
            h->icon_cur_overlap = 0u;
        }
        return;
    }

    int mx = (int)h->mouse_x;
    int my = (int)h->mouse_y;
    if (mx < 0) mx = 0;
    if (mx > 227) mx = 227;
    if (my < 0) my = 0;
    if (my >= (int)BL6_VISIBLE_LINES) my = (int)BL6_VISIBLE_LINES - 1;

    int cur_col = mx / 6;
    if (cur_col > 35) {
        cur_col = 35;
    }
    uint8_t new_col_p1 = (uint8_t)(cur_col + 1);
    uint8_t new_cur_y = (uint8_t)my;
    if (h->ui_ctrl[BL6_CTRL_CUR_COL_P1] != new_col_p1 ||
        h->ui_ctrl[BL6_CTRL_CUR_Y] != new_cur_y) {
        h->ui_ctrl[BL6_CTRL_CUR_COL_P1] = new_col_p1;
        h->ui_ctrl[BL6_CTRL_CUR_Y] = new_cur_y;
        h->ctrl_dirty = 1u;
    }

    uint8_t hl_line = h->ui_ctrl[BL6_CTRL_HL_LINE];
    uint8_t hl_color = h->ui_ctrl[BL6_CTRL_HL_COLOR];
    int sub_x = mx - cur_col * 6;

    for (int r = 0; r < (int)BL6_CUR_H; ++r) {
        uint8_t row_px[18];
        int y = my + r;
        if (y >= (int)BL6_VISIBLE_LINES) {
            memset(row_px, 0, sizeof(row_px));
        } else {
            uint8_t lc = (hl_line < 192u && y >= (int)hl_line && y < (int)hl_line + 8)
                             ? hl_color
                             : h->linecol[y];
            uint8_t bg = h->pal_bg[lc & 0x0Fu];
            if (fast_motion) {
                memset(row_px, bg, sizeof(row_px));
            } else {
                uint8_t fg = h->pal_fg[lc >> 4];
                int trow = y >> 3;
                int in_row = y & 7;

                const uint8_t *cf = ui_custom_font_ptr(h);
                for (int dt = 0; dt < 3; ++dt) {
                    int col = cur_col + dt;
                    uint8_t glyph = (uint8_t)(h->vram[trow * (int)BL6_COLS + col] & 0x7Fu);
                    uint8_t bits = cf ? cf[(size_t)in_row * 128u + glyph]
                                      : default_font_byte((uint8_t)in_row, glyph);
                    for (int p = 0; p < 6; ++p) {
                        row_px[dt * 6 + p] = (bits & (uint8_t)(0x80u >> p)) ? fg : bg;
                    }
                }
            }

            /* Overlay pointer arrow at exact 1-pixel sub-tile offset (all 18 px arbitrary RGB332!) */
            uint8_t mask = bl6_ro_u8(k_cur_mask, (uint32_t)r);
            uint8_t fill = bl6_ro_u8(k_cur_fill, (uint32_t)r);
            int cw = (int)BL6_CUR_W;
            if (fast_motion) {
                cw = 5;
                if (r >= 7) {
                    mask = 0u;
                    fill = 0u;
                } else if (r == 6) {
                    mask = 0xE0u;
                    fill = 0x00u;
                } else {
                    mask &= 0xF8u;
                    fill = (r == 5) ? 0x40u : (uint8_t)(fill & 0xF8u);
                }
            }
            for (int cx = 0; cx < cw; ++cx) {
                uint8_t bit = (uint8_t)(0x80u >> cx);
                int px = sub_x + cx;
                if ((mask & bit) && px >= 0 && px < 18) {
                    row_px[px] = (fill & bit) ? 0xFFu : 0x00u;
                }
            }
        }

        /* Pack into exact AVR cur_strip read order */
        static const uint8_t BL6_ALIGN4 k_cur_ord[20] = {
            0u, 1u, 2u, 3u, 4u, 5u, 17u, 6u, 12u, 7u, 13u, 8u, 14u, 9u, 15u, 10u, 16u, 11u, 0u, 0u
        };
        uint8_t *dst = &h->cur_buf[(size_t)r * 18u];
        for (uint8_t i = 0u; i < 18u; ++i) {
            dst[i] = row_px[bl6_ro_u8(k_cur_ord, i)];
        }
    }

    if (fast_motion) {
        return;
    }

    /* Seamless 1:1 6cy/px cursor overlap onto 16x16 ROM icon (cols 0..3 on icon_y..icon_y+15) */
    uint8_t icon_y = h->ui_ctrl[BL6_CTRL_ICON_Y];
    bool over_icon = (icon_y < 192u && my < (int)icon_y + 16 && my + (int)BL6_CUR_H > (int)icon_y &&
                      mx < 24);
    if (over_icon) {
        memcpy(h->icon_u.icons.icon_buf, h->icon_u.icons.icon_raw, 256u);
        for (int r = 0; r < (int)BL6_CUR_H; ++r) {
            int y = my + r;
            if (y < (int)icon_y || y >= (int)icon_y + 16) {
                continue;
            }
            uint8_t cm = bl6_ro_u8(k_cur_mask, (uint32_t)r);
            uint8_t cf2 = bl6_ro_u8(k_cur_fill, (uint32_t)r);
            for (int cx = 0; cx < (int)BL6_CUR_W; ++cx) {
                uint8_t bit = (uint8_t)(0x80u >> cx);
                int ix = mx + cx;
                if ((cm & bit) && ix >= 0 && ix < 16) {
                    h->icon_u.icons.icon_buf[(y - (int)icon_y) * 16 + ix] =
                        (cf2 & bit) ? 0xFFu : 0x00u;
                }
            }
        }
        h->icon_dirty = 1u;
        h->icon_send_part = 0u;
        h->icon_cur_overlap = 1u;
    } else if (h->icon_cur_overlap) {
        memcpy(h->icon_u.icons.icon_buf, h->icon_u.icons.icon_raw, 256u);
        h->icon_dirty = 1u;
        h->icon_send_part = 0u;
        h->icon_cur_overlap = 0u;
    }
}

static uint16_t __attribute__((noinline)) send_mem_try_rle(
    UnBoot6Host *h, uint16_t addr, const uint8_t *src, uint16_t len,
    uint16_t budget, uint16_t reserve, bool allow_raw)
{
    size_t max_run = (h->avr_flags & BL6_FLAG_FAST_SD) ? 12u
                   : (h->pa7_flow_active ? 64u : 129u);
    size_t rlen = rle_encode_bounded(src, len, h->sec_u.tx_scratch, sizeof(h->sec_u.tx_scratch), max_run);
    bool use_rle = (rlen > 0u && (!allow_raw || rlen < (size_t)len));
    if (!use_rle && !allow_raw) return 0u;
    uint16_t wire = (uint16_t)(5u + (use_rle ? rlen : (size_t)len));
    if ((uint32_t)wire + (uint32_t)reserve > (uint32_t)budget) return 0u;
    if (use_rle) {
        send_mem_rle_pkt(h, addr, len, h->sec_u.tx_scratch, rlen);
    } else {
        send_mem_write(h, addr, src, len);
    }
    return wire;
}

static uint16_t send_active_theme(UnBoot6Host *h, uint16_t budget, bool paced)
{
#ifndef __XTENSA__
    if (!paced) {
        uint16_t sent = 0u;
        sent = (uint16_t)(sent + send_mem_auto(h, BL6_ADDR_PAL_FG, h->pal_fg, 16u));
        sent = (uint16_t)(sent + send_mem_auto(h, BL6_ADDR_PAL_BG, h->pal_bg, 16u));
        sent = (uint16_t)(sent + send_mem_auto(h, BL6_ADDR_LINECOL, h->linecol, sizeof(h->linecol)));
        h->theme_sent = 1u;
        h->theme_send_step = 0u;
        return sent;
    }
#else
    (void)paced;
#endif
    uint16_t sent = 0u;
    if (h->theme_send_step == 0u) {
        if (budget < 42u) {
            return 0u;
        }
        sent = (uint16_t)(sent + send_mem_auto(h, BL6_ADDR_PAL_FG, h->pal_fg, 16u));
        sent = (uint16_t)(sent + send_mem_auto(h, BL6_ADDR_PAL_BG, h->pal_bg, 16u));
        h->theme_send_step = 1u;
        budget = (budget > sent) ? (uint16_t)(budget - sent) : 0u;
    }
    if (h->theme_send_step == 1u) {
        uint16_t w = send_mem_try_rle(h, BL6_ADDR_LINECOL, h->linecol, (uint16_t)sizeof(h->linecol),
                                      budget, 0u, false);
        if (w > 0u) {
            h->theme_sent = 1u;
            h->theme_send_step = 0u;
            return (uint16_t)(sent + w);
        }
    }
    /* Stream linecol in 32 B chunks (<=37 B wire) so paced budgets never overflow 1 frame */
    while (h->theme_send_step >= 1u && h->theme_send_step <= 6u && budget >= 37u) {
        uint16_t off = (uint16_t)(h->theme_send_step - 1u) * 32u;
        uint16_t n = send_mem_auto(h, (uint16_t)(BL6_ADDR_LINECOL + off), h->linecol + off, 32u);
        sent = (uint16_t)(sent + n);
        budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
        h->theme_send_step++;
        if (h->theme_send_step > 6u) {
            h->theme_sent = 1u;
            h->theme_send_step = 0u;
        }
    }
    return sent;
}

static void flush_display_updates(UnBoot6Host *h)
{
    const uint16_t vis_vram_bytes = (uint16_t)(BL6_VISIBLE_ROWS * BL6_COLS);
    const uint32_t vis_row_mask = (1u << BL6_VISIBLE_ROWS) - 1u;
    bool slow_link = (un_boot6_baud_rate(h->baud_cfg) < 220000u);
    bool fast_pa7 = ((h->avr_flags & BL6_FLAG_FAST_SD) != 0u);
    bool paced = slow_link || (h->pa7_flow_active != 0u && !fast_pa7);
    /* Under legacy PA7 110 us/B pacing, cap per-frame wire bytes to <=104 B.
     * With BL6_FLAG_FAST_SD (AVR hardware PA7 pause before Active Video + VSYNC),
     * 12 us/B VBlank pacing cleanly delivers >=260 B/frame (~1-2 frame full scroll!). */
    uint16_t budget = slow_link ? 88u : (fast_pa7 ? 260u : (h->pa7_flow_active ? 104u : 360u));
    if (!slow_link && h->pa7_flow_active != 0u && h->audio_tx_bytes > 0u) {
        budget = (budget > h->audio_tx_bytes) ? (uint16_t)(budget - h->audio_tx_bytes) : 0u;
    }
    h->audio_tx_bytes = 0u;

    if (!h->theme_sent) {
        uint16_t n = send_active_theme(h, budget, paced);
        budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
    }
    if (h->vram_dirty && budget > 32u) {
        uint8_t dirty_rows = 0u;
        if ((h->vram_row_valid & vis_row_mask) == vis_row_mask) {
            for (uint8_t r = 0u; r < BL6_VISIBLE_ROWS; ++r) {
                uint16_t hash = un_boot6_crc16(0xFFFFu, h->vram + (size_t)r * BL6_COLS, BL6_COLS);
                if (h->vram_row_hash[r] != hash) dirty_rows++;
            }
        } else {
            dirty_rows = BL6_VISIBLE_ROWS;
        }

        if (dirty_rows == 0u) {
            h->vram_dirty = 0u;
            h->vram_send_row = 0u;
        } else if (h->vram_send_row == 0u && !paced && dirty_rows > 5u) {
            uint16_t w = send_mem_try_rle(h, BL6_ADDR_VRAM, h->vram, vis_vram_bytes, budget, 0u, false);
            if (w > 0u) {
                h->vram_dirty = 0u;
                for (uint8_t r = 0u; r < BL6_VISIBLE_ROWS; ++r) {
                    h->vram_row_hash[r] = un_boot6_crc16(0xFFFFu, h->vram + (size_t)r * BL6_COLS, BL6_COLS);
                }
                h->vram_row_valid = vis_row_mask;
                budget = (uint16_t)(budget - w);
            }
        }
        if (h->vram_dirty && !paced && dirty_rows > 5u && budget >= 233u) {
            uint8_t rows = (uint8_t)(BL6_VISIBLE_ROWS - h->vram_send_row);
            if (rows > 6u) rows = 6u;
            uint16_t off = (uint16_t)h->vram_send_row * BL6_COLS;
            uint16_t n = send_mem_auto(h, (uint16_t)(BL6_ADDR_VRAM + off), h->vram + off, (uint16_t)(rows * BL6_COLS));
            for (uint8_t r = h->vram_send_row; r < (uint8_t)(h->vram_send_row + rows); ++r) {
                h->vram_row_hash[r] = un_boot6_crc16(0xFFFFu, h->vram + (size_t)r * BL6_COLS, BL6_COLS);
                h->vram_row_valid |= (1u << r);
            }
            h->vram_send_row = (uint8_t)((h->vram_send_row + rows) % BL6_VISIBLE_ROWS);
            budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
        } else if (h->vram_dirty) {
            /* Round-robin sweep across all 23 visible rows: never starves bottom rows on rapid scroll! */
            uint8_t checked = 0u;
            while (checked < BL6_VISIBLE_ROWS) {
                uint8_t r = h->vram_send_row;
                const uint8_t *row_ptr = h->vram + (size_t)r * BL6_COLS;
                uint16_t hash = un_boot6_crc16(0xFFFFu, row_ptr, BL6_COLS);
                if ((h->vram_row_valid & (1u << r)) && h->vram_row_hash[r] == hash) {
                    h->vram_send_row = (uint8_t)((r + 1u) % BL6_VISIBLE_ROWS);
                    checked++;
                    continue;
                }
                if (budget < 43u) break;
                uint16_t n = send_mem_auto(h, (uint16_t)(BL6_ADDR_VRAM + (uint16_t)r * BL6_COLS), row_ptr, BL6_COLS);
                h->vram_row_hash[r] = hash;
                h->vram_row_valid |= (1u << r);
                h->vram_send_row = (uint8_t)((r + 1u) % BL6_VISIBLE_ROWS);
                checked++;
                budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
            }
            if (checked >= BL6_VISIBLE_ROWS) {
                h->vram_dirty = 0u;
                h->vram_send_row = 0u;
            }
        }
    }
    bool defer_spiram_blit = (h->icon_dirty && h->spiram_ok && h->sel_sp_icon_addr != 0u &&
                              !h->icon_cur_overlap && h->icon_send_part == 0u && budget >= 8u);
    if (defer_spiram_blit) {
        /* Reserve 8 B and defer fire-and-forget OP_SPIRAM_BLIT (~360 us AVR copy) to the
         * very end of the frame so ONLY 1-byte OP_END_FRAME follows (fits in 2-byte UDR0!). */
        budget = (uint16_t)(budget - 8u);
    } else if (h->icon_dirty) {
        if (!slow_link && h->icon_send_part == 0u) {
            uint16_t w = send_mem_try_rle(h, BL6_ADDR_ICON_BUF, h->icon_u.icons.icon_buf, 256u, budget, 0u, true);
            if (w > 0u) {
                h->icon_dirty = 0u;
                h->icon_send_part = 0u;
                budget = (uint16_t)(budget - w);
            }
        }
        uint8_t parts = slow_link ? 8u : 4u;
        uint16_t chunk = slow_link ? 32u : 64u;
        while (h->icon_dirty && h->icon_send_part < parts && budget >= (uint16_t)(chunk + 5u)) {
            uint16_t off = (uint16_t)h->icon_send_part * chunk;
            uint16_t n = send_mem_auto(h, (uint16_t)(BL6_ADDR_ICON_BUF + off), h->icon_u.icons.icon_buf + off, chunk);
            h->icon_send_part++;
            budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
            if (h->icon_send_part >= parts) {
                h->icon_dirty = 0u;
                h->icon_send_part = 0u;
            }
        }
    }
    if (h->cur_dirty && !h->vram_dirty) {
        if (!h->mouse_active) {
            ui_composite_cursor(h, false);
            h->cur_dirty = 0u;
            h->cur_send_part = 0u;
        } else {
            bool moved = ((h->cur_dirty & BL6_CUR_DIRTY_MOVE) != 0u);
            if (!paced || h->cur_send_part == 0u) {
                ui_composite_cursor(h, false);
                uint16_t ctrl_res = h->ctrl_dirty ? 13u : 0u;
                uint16_t w = send_mem_try_rle(h, BL6_ADDR_CUR_BUF, h->cur_buf, (uint16_t)sizeof(h->cur_buf),
                                              budget, ctrl_res, !paced);
                if (w > 0u) {
                    h->cur_dirty = 0u;
                    h->cur_send_part = 0u;
                    budget = (uint16_t)(budget - w);
                } else if (paced && (moved || h->ctrl_dirty)) {
                    /* 60 Hz atomic motion cursor: crisp 5x7 arrow on exact per-scanline
                     * bg/hl_color fits in <=73 B RLE (+13 B ui_ctrl <= 86 B <= 104 B),
                     * so the cursor NEVER disappears or flashes old BG while moving! */
                    ui_composite_cursor(h, true);
                    w = send_mem_try_rle(h, BL6_ADDR_CUR_BUF, h->cur_buf, (uint16_t)sizeof(h->cur_buf),
                                         budget, ctrl_res, false);
                    if (w > 0u) {
                        h->cur_dirty = BL6_CUR_DIRTY_HQ;
                        h->cur_send_part = 0u;
                        budget = (uint16_t)(budget - w);
                        if (h->ctrl_dirty && budget >= 13u) {
                            send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, 8u);
                            h->ctrl_dirty = 0u;
                            budget = (uint16_t)(budget - 13u);
                        }
                    }
                }
            }
            /* Stream full 8x10 + live glyphs in-place ONLY when position is already
             * committed (!ctrl_dirty) and motion paused (!MOVE) — never hides CUR_Y! */
            if (paced && (h->cur_dirty & (BL6_CUR_DIRTY_FULL | BL6_CUR_DIRTY_HQ)) &&
                !h->ctrl_dirty && !(h->cur_dirty & BL6_CUR_DIRTY_MOVE)) {
                if (h->cur_send_part == 0u && (h->cur_dirty & BL6_CUR_DIRTY_HQ)) {
                    h->cur_dirty = BL6_CUR_DIRTY_FULL;
                } else {
                    while (h->cur_send_part < 6u && budget >= 35u) {
                        uint16_t off = (uint16_t)h->cur_send_part * 30u;
                        uint16_t n = send_mem_auto(h, (uint16_t)(BL6_ADDR_CUR_BUF + off), h->cur_buf + off, 30u);
                        h->cur_send_part++;
                        budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
                        if (h->cur_send_part >= 6u) {
                            h->cur_dirty = 0u;
                            h->cur_send_part = 0u;
                        }
                    }
                }
            }
        }
    }
    if (h->font_dirty) {
        const uint8_t *cf = ui_custom_font_ptr(h);
        while (h->font_dirty && h->font_send_page < 16u && budget >= 69u) {
            uint16_t off = (uint16_t)h->font_send_page * 64u;
            uint8_t fbuf[64];
            const uint8_t *src = cf ? (cf + off) : fbuf;
            if (!cf) {
                uint8_t row = (uint8_t)(off >> 7);
                uint8_t g0 = (uint8_t)(off & 127u);
                for (uint8_t i = 0u; i < 64u; ++i) {
                    fbuf[i] = default_font_byte(row, (uint8_t)(g0 + i));
                }
            }
            uint16_t n = send_mem_auto(h, (uint16_t)(BL6_ADDR_RAM_FONT + off), src, 64u);
            h->font_send_page++;
            budget = (budget > n) ? (uint16_t)(budget - n) : 0u;
            if (h->font_send_page >= 16u) {
                h->font_dirty = 0u;
                h->font_send_page = 0u;
            }
        }
    }
    /* Commit ui_ctrl[0..7] (13 wire B) AFTER cur_buf commits; never hide CUR_Y! */
    if (h->ctrl_dirty && !(h->cur_dirty & (BL6_CUR_DIRTY_FULL | BL6_CUR_DIRTY_MOVE)) &&
        (!paced || budget >= 13u)) {
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, 8u);
        h->ctrl_dirty = 0u;
    }
    /* Emit deferred fire-and-forget OP_SPIRAM_BLIT last so only 1-byte OP_END_FRAME follows! */
    if (defer_spiram_blit) {
        send_spiram_blit(h, h->sel_sp_icon_addr, BL6_ADDR_ICON_BUF, 256u);
        h->icon_dirty = 0u;
        h->icon_send_part = 0u;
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
    h->num_fats = (nfats >= 2u) ? 2u : 1u;
    h->fat_lba = vbr_lba + (uint32_t)rsvd;
    h->fat_sz_sectors = fat_sz;
    h->root_lba = h->fat_lba + (uint32_t)nfats * fat_sz;
    h->root_sectors = root_secs;
    h->data_lba = h->root_lba + root_secs;
    h->is_fat32 = (fsz16 == 0u && root_ents == 0u) ? 1u : 0u;
    h->root_clus = h->is_fat32 ? rd_le32(sec + 44) : 0u;
    h->sd_vbr_fp16 = un_boot6_crc16(0xFFFFu, sec, 512u);
    if (h->sd_vbr_fp16 == 0u) h->sd_vbr_fp16 = 1u;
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

static int rom_cmp(const UnBoot6RomEntry *a, const UnBoot6RomEntry *b)
{
    bool ad = rom_is_dir(a);
    bool bd = rom_is_dir(b);
    if (ad != bd) {
        return ad ? -1 : 1; /* Directories before ROMs */
    }
    if (ad && bd) {
        if (rom_is_parent_dir(a)) return -1;
        if (rom_is_parent_dir(b)) return 1;
    }
#ifdef BL6_COMPACT_ROMS
    for (uint8_t i = 0u; i < 11u; ++i) {
        unsigned char ca = a->fn83[i];
        unsigned char cb = b->fn83[i];
        if (ca >= 'a' && ca <= 'z') ca = (unsigned char)(ca - 32u);
        if (cb >= 'a' && cb <= 'z') cb = (unsigned char)(cb - 32u);
        if (ca != cb) return (int)ca - (int)cb;
    }
    return 0;
#else
    return strcasecmp_ascii(a->name, b->name);
#endif
}

static void sort_roms(UnBoot6Host *h)
{
    /* Insertion sort: zero heap, fast for <= 192 entries */
    for (uint8_t i = 1u; i < h->rom_count; ++i) {
        UnBoot6RomEntry key = h->roms[i];
        int j = (int)i - 1;
        while (j >= 0 && rom_cmp(&h->roms[j], &key) > 0) {
            h->roms[j + 1] = h->roms[j];
            j--;
        }
        h->roms[j + 1] = key;
    }
}

static bool spiram_cache_pack_slot(uint8_t out[BL6_SPIRAM_CACHE_SLOT_SZ],
                                   uint32_t cluster, uint32_t file_size, uint16_t fp16,
                                   const uint8_t sec[512])
{
    if (!sec || memcmp(sec, "UZEBOX", 6u) != 0) return false;
    memset(out, 0, BL6_SPIRAM_CACHE_SLOT_SZ);
    wr_le32(out + 0u, BL6_SPIRAM_CACHE_MAGIC);
    wr_le32(out + 4u, cluster);
    wr_le32(out + 8u, file_size);
    wr_le16(out + 12u, fp16);
    wr_le16(out + 14u, rd_le16(sec + 12u)); /* year */
    uint32_t kb = (rd_le32(sec + 8u) + 1023u) >> 10;
    out[16] = (kb > 255u) ? 255u : (uint8_t)kb;
    uint8_t has_ico = 0u;
    for (size_t i = 0u; i < 256u; ++i) {
        if (sec[0x4Eu + i] != 0u) { has_ico = 1u; break; }
    }
    out[17] = has_ico;
    out[18] = sec[0x152u]; /* psupport */
    out[19] = sec[0x193u]; /* pdefault */
    if (sec[14] >= 0x20u && sec[14] <= 0x7Eu) {
        trim_copy((char *)(out + 20u), 28u, sec + 14u, 32u);
    }
    trim_copy((char *)(out + 48u), 12u, sec + 46u, 32u);
    memcpy(out + 64u, sec + 0x4Eu, 256u);
    trim_copy((char *)(out + 320u), 32u, sec + 0x153u, 32u);
    trim_copy((char *)(out + 352u), 32u, sec + 0x173u, 32u);
    wr_le16(out + 60u, un_boot6_crc16(0u, out + 64u, BL6_SPIRAM_CACHE_SLOT_SZ - 64u));
    wr_le16(out + 62u, un_boot6_crc16(0u, out, 62u));
    return true;
}

static bool spiram_cache_hdr_valid(const uint8_t *slot, uint32_t cluster,
                                   uint32_t file_size, uint16_t fp16)
{
    return rd_le32(slot + 0u) == BL6_SPIRAM_CACHE_MAGIC &&
           rd_le32(slot + 4u) == cluster &&
           rd_le32(slot + 8u) == file_size &&
           rd_le16(slot + 12u) == fp16 &&
           rd_le16(slot + 62u) == un_boot6_crc16(0u, slot, 62u);
}

#ifdef BL6_COMPACT_ROMS
static bool ntbl_is_known(const UnBoot6Host *h, uint8_t idx)
{
    return (idx < 160u) && ((h->ntbl_known[idx >> 3] & (1u << (idx & 7u))) != 0u);
}

static void ntbl_set_known(UnBoot6Host *h, uint8_t idx)
{
    if (idx < 160u) h->ntbl_known[idx >> 3] |= (uint8_t)(1u << (idx & 7u));
}

static uint8_t ntbl_find_rom_idx(const UnBoot6Host *h, uint32_t cluster)
{
    for (uint8_t i = 0u; i < h->rom_count; ++i) {
        if (!rom_is_dir(&h->roms[i]) && h->roms[i].cluster == cluster) return i;
    }
    return 0xFFu;
}

static void ntbl_pack_from_slot64(uint8_t out[BL6_SPIRAM_NTBL_SLOT], const uint8_t slot[64])
{
    memset(out, 0, BL6_SPIRAM_NTBL_SLOT);
    memcpy(out + 0u, slot + 4u, 4u);    /* cluster */
    memcpy(out + 4u, slot + 12u, 2u);   /* sd_vbr_fp16 */
    out[6] = slot[16];                  /* prog_kb */
    out[7] = (uint8_t)(1u | (slot[17] ? 2u : 0u)); /* bit0=valid, bit1=has_icon */
    out[8] = slot[18];                  /* psupport */
    out[9] = slot[19];                  /* pdefault */
    memcpy(out + 10u, slot + 20u, 22u); /* name[22] */
}

static bool ntbl_record_valid(const UnBoot6Host *h, uint8_t idx, const uint8_t rec[BL6_SPIRAM_NTBL_SLOT])
{
    if (idx >= h->rom_count || rom_is_dir(&h->roms[idx])) return false;
    return rd_le32(rec + 0u) == h->roms[idx].cluster &&
           rd_le16(rec + 4u) == h->sd_vbr_fp16 &&
           (rec[7] & 1u) != 0u;
}

static void ntbl_store_vis_from_rec(UnBoot6Host *h, uint8_t idx, const uint8_t rec[BL6_SPIRAM_NTBL_SLOT])
{
    if (!ntbl_record_valid(h, idx, rec)) return;
    ntbl_set_known(h, idx);
    UnBoot6VisMeta *vm = vis_meta_store(h, h->roms[idx].cluster, NULL);
    if (!vm) return;
    vm->prog_kb = rec[6];
    vm->has_icon = (rec[7] & 2u) ? 1u : 0u;
    vm->psupport = rec[8];
    vm->pdefault = rec[9];
    memcpy(vm->name, rec + 10u, 22u);
    vm->name[22] = '\0';
}

/* Instant 1-shot SPI RAM batch read (<= 480 B, ~2.5 ms) for all 15 visible rows on scroll/wrap! */
static bool maybe_batch_load_vis_names(UnBoot6Host *h)
{
    if (!h->sd_ok || h->view_mode != BL6_VIEW_SD || h->rom_count == 0u ||
        !h->spiram_ok || h->sd_vbr_fp16 == 0u || h->sd_filter != BL6_FILTER_ALL) {
        return false;
    }
    sd_ensure_valid_sel(h);
    if (h->sel_idx < h->scroll_top) {
        h->scroll_top = h->sel_idx;
    } else if (h->sel_idx >= (uint8_t)(h->scroll_top + BL6_LIST_VISIBLE_ROWS)) {
        h->scroll_top = (uint8_t)(h->sel_idx - BL6_LIST_VISIBLE_ROWS + 1u);
    }
    uint8_t base = h->scroll_top;
    uint8_t cnt = (h->rom_count > base) ? (uint8_t)(h->rom_count - base) : 0u;
    if (cnt > BL6_LIST_VISIBLE_ROWS) cnt = BL6_LIST_VISIBLE_ROWS;
    if (cnt == 0u) return false;
    bool need_batch = false;
    for (uint8_t r = 0u; r < cnt; ++r) {
        uint8_t idx = (uint8_t)(base + r);
        const UnBoot6RomEntry *re = &h->roms[idx];
        if (rom_is_dir(re) || re->cluster < 2u) continue;
        if (!vis_meta_find(h, re->cluster) && ntbl_is_known(h, idx)) {
            need_batch = true;
            break;
        }
    }
    if (!need_batch) return false;
    h->ntbl_rd_base = base;
    h->ntbl_rd_cnt = cnt;
    h->sp_cache_op = 2u;
    h->phase = BL6_PHASE_SPIRAM_CACHE_RD;
    send_spiram_read(h, BL6_SPIRAM_NTBL_BASE + (uint32_t)base * BL6_SPIRAM_NTBL_SLOT,
                     (uint16_t)cnt * BL6_SPIRAM_NTBL_SLOT);
    return true;
}

static UnBoot6VisMeta *vis_meta_store_from_cache(UnBoot6Host *h, uint32_t cluster, const uint8_t *slot)
{
    UnBoot6VisMeta *vm = vis_meta_store(h, cluster, NULL);
    if (!vm) return NULL;
    vm->prog_kb = slot[16];
    vm->has_icon = slot[17];
    vm->psupport = slot[18];
    vm->pdefault = slot[19];
    memcpy(vm->name, slot + 20u, 28u);
    vm->name[27] = '\0';
    return vm;
}
#endif

static bool maybe_start_icon_load(UnBoot6Host *h)
{
    sd_ensure_valid_sel(h);
    if (sd_visible_count(h) > 0u && h->sel_idx < h->rom_count) {
        const UnBoot6RomEntry *e = &h->roms[h->sel_idx];
        if (rom_is_dir(e)) {
            h->sel_desc1[0] = '\0';
            h->sel_desc2[0] = '\0';
            h->sel_sp_icon_addr = 0u;
            return false;
        }
        if (h->icon_loaded_idx != h->sel_idx) {
            h->sel_sp_icon_addr = 0u;
            if (h->spiram_ok && h->sd_vbr_fp16 != 0u && e->cluster >= 2u) {
                h->sp_cache_op = 1u;
                h->phase = BL6_PHASE_SPIRAM_CACHE_RD;
                send_spiram_read(h, spiram_cache_slot_addr(e->cluster), BL6_SPIRAM_CACHE_SLOT_SZ);
                return true;
            }
            h->phase = BL6_PHASE_LOAD_ICON;
            send_sd_read(h, cluster_to_lba(h, e->cluster));
            return true;
        }
    }
    return false;
}

#ifdef BL6_COMPACT_ROMS
static bool maybe_start_vis_meta_load(UnBoot6Host *h)
{
    if (!h->sd_ok || h->view_mode != BL6_VIEW_SD || h->rom_count == 0u) {
        return false;
    }
    if (maybe_batch_load_vis_names(h)) {
        return true;
    }
    /* Fast warm-boot / post-scan SPI RAM Name Table sweep (16 ROMs/read, 0 SD reads):
     * completes in ~3 frames (50 ms for 41 ROMs) before falling back to per-row loads! */
    if (h->spiram_ok && h->sd_vbr_fp16 != 0u && !h->ntbl_scan_done) {
        if (h->ntbl_warm_idx >= h->rom_count) {
            h->ntbl_scan_done = 1u;
            h->ntbl_warm_idx = 0u;
            if (maybe_batch_load_vis_names(h)) {
                return true;
            }
        } else {
            uint8_t base = h->ntbl_warm_idx;
            uint8_t cnt = (uint8_t)(h->rom_count - base);
            if (cnt > 16u) cnt = 16u;
            h->ntbl_rd_base = base;
            h->ntbl_rd_cnt = cnt;
            h->ntbl_warm_idx = (uint8_t)(base + cnt);
            h->sp_cache_op = 3u;
            h->phase = BL6_PHASE_SPIRAM_CACHE_RD;
            send_spiram_read(h, BL6_SPIRAM_NTBL_BASE + (uint32_t)base * BL6_SPIRAM_NTBL_SLOT,
                             (uint16_t)cnt * BL6_SPIRAM_NTBL_SLOT);
            return true;
        }
    }
    for (uint8_t r = 0u; r < BL6_LIST_VISIBLE_ROWS; ++r) {
        uint8_t idx = sd_nth_visible(h, (uint8_t)(h->scroll_top + r));
        if (idx == 0xFFu) break;
        const UnBoot6RomEntry *re = &h->roms[idx];
        if (rom_is_dir(re) || re->cluster < 2u) continue;
        if (!vis_meta_find(h, re->cluster)) {
            h->vis_load_clus = re->cluster;
            h->ntbl_prewarm_active = 0u;
            if (h->spiram_ok && h->sd_vbr_fp16 != 0u) {
                h->sp_cache_op = 0u;
                h->phase = BL6_PHASE_SPIRAM_CACHE_RD;
                send_spiram_read(h, spiram_cache_slot_addr(re->cluster), 64u);
                return true;
            }
            h->phase = BL6_PHASE_LOAD_VIS_META;
            send_sd_read(h, cluster_to_lba(h, re->cluster));
            return true;
        }
    }
    /* All visible rows cached! Quietly pre-warm any uncached off-screen ROM names in SPI RAM
     * so subsequent scrolling and wrap-around are 100% instant (1 SPI RAM read, 0 SD reads!). */
    if (!h->spiram_ok || h->sd_vbr_fp16 == 0u) {
        return false;
    }
    if (h->ntbl_idle_ticks < 90u) {
        h->ntbl_idle_ticks++;
        return false;
    }
    while (h->ntbl_warm_idx < h->rom_count) {
        uint8_t idx = h->ntbl_warm_idx++;
        const UnBoot6RomEntry *re = &h->roms[idx];
        if (rom_is_dir(re) || re->cluster < 2u || ntbl_is_known(h, idx)) continue;
        h->vis_load_clus = re->cluster;
        h->ntbl_prewarm_active = 1u;
        h->sp_cache_op = 0u;
        h->phase = BL6_PHASE_SPIRAM_CACHE_RD;
        send_spiram_read(h, spiram_cache_slot_addr(re->cluster), 64u);
        return true;
    }
    return false;
}

static void start_net_reconcile_scan(UnBoot6Host *h)
{
    h->net_reconcile_pending = 0u;
    if (!h->sd_ok || !h->online || h->online_count == 0u) {
        return;
    }
    h->net_reconcile_active = 1u;
    h->scan_sec_idx = 0u;
    if (h->is_fat32) {
        h->scan_dir_clus = h->root_clus;
        h->scan_lba = cluster_to_lba(h, h->root_clus);
    } else {
        h->scan_dir_clus = 0u;
        h->scan_lba = h->root_lba;
    }
    h->phase = BL6_PHASE_SCAN_ROOT;
    send_sd_read(h, h->scan_lba);
}
#endif

static void start_read_boot_pref(UnBoot6Host *h)
{
    h->phase = BL6_PHASE_READ_BOOT_PREF;
    send_eeprom_rw(h, 0u, BL6_EEPROM_BOOT_ADDR, 0u);
}

static uint32_t __attribute__((noinline)) fat_lba_of(const UnBoot6Host *h, uint32_t clus)
{
    return h->fat_lba + (h->is_fat32 ? (clus >> 7) : (clus >> 8));
}

static bool start_sd_theme_load(UnBoot6Host *h, uint8_t idx)
{
    if (!h->sd_ok || idx >= h->sd_theme_count || h->sec_per_clus == 0u) {
        return false;
    }
    const UnBoot6SdTheme *t = &h->sd_themes[idx];
    if (t->cluster < 2u) {
        return false;
    }
    h->sd_theme_active = idx;
    uint16_t start_sec = t->is_uze ? 121u : 0u;
    if ((uint32_t)(start_sec + 1u) < (uint32_t)h->sec_per_clus) {
        h->sd_theme_s1_lba = cluster_to_lba(h, t->cluster) + (uint32_t)start_sec;
        h->sd_theme_s2_lba = h->sd_theme_s1_lba + 1u;
        h->phase = BL6_PHASE_LOAD_THEME_S1;
        send_sd_read(h, h->sd_theme_s1_lba);
        return true;
    }
    h->sd_theme_cur_clus = t->cluster;
    h->sd_theme_sec_rem = start_sec;
    h->sd_theme_fat_lba = fat_lba_of(h, h->sd_theme_cur_clus);
    h->phase = BL6_PHASE_LOAD_THEME_FAT;
    send_sd_read(h, h->sd_theme_fat_lba);
    return true;
}

static void start_dir_scan(UnBoot6Host *h)
{
    h->rom_count = 0u;
    h->sel_idx = 0u;
    h->scroll_top = 0u;
    h->icon_loaded_idx = 0xFFu;
    h->sel_desc1[0] = '\0';
    h->sel_desc2[0] = '\0';
#ifdef BL6_COMPACT_ROMS
    h->net_reconcile_active = 0u;
    h->sd_scan_seen = 0u;
    memset(h->vis_meta, 0, sizeof(h->vis_meta));
    memset(h->ntbl_known, 0, sizeof(h->ntbl_known));
    h->ntbl_warm_idx = 0u;
    h->ntbl_scan_done = 0u;
    h->ntbl_wr_idx = 0xFFu;
    h->ntbl_idle_ticks = 0u;
    h->ntbl_prewarm_active = 0u;
#endif
    h->scan_sec_idx = 0u;
    if (h->cur_dir_clus >= 2u) {
        h->scan_dir_clus = h->cur_dir_clus;
        h->scan_lba = cluster_to_lba(h, h->cur_dir_clus);
    } else if (h->is_fat32) {
        h->scan_dir_clus = h->root_clus;
        h->scan_lba = cluster_to_lba(h, h->root_clus);
    } else {
        h->scan_dir_clus = 0u;
        h->scan_lba = h->root_lba;
    }
    h->phase = BL6_PHASE_SCAN_ROOT;
    send_sd_read(h, h->scan_lba);
}

static void ui_commit_frame(UnBoot6Host *h);

static void finish_sd_scan(UnBoot6Host *h)
{
#ifdef BL6_COMPACT_ROMS
    if (h->net_reconcile_active) {
        h->net_reconcile_active = 0u;
        h->phase = BL6_PHASE_UI;
        ui_commit_frame(h);
        return;
    }
    h->sd_total_roms = h->sd_scan_seen;
#endif
    sort_roms(h);
    sync_rom_fav_flags(h);
    h->icon_loaded_idx = 0xFFu;
    h->sel_desc1[0] = '\0';
    h->sel_desc2[0] = '\0';
#ifdef BL6_COMPACT_ROMS
    if (h->sd_page_select_end) {
        h->sd_page_select_end = 0u;
        if (h->rom_count > 0u) {
            h->sel_idx = (uint8_t)(h->rom_count - 1u);
            if (h->rom_count > BL6_LIST_VISIBLE_ROWS) {
                h->scroll_top = (uint8_t)(h->rom_count - BL6_LIST_VISIBLE_ROWS);
            }
        }
    }
#endif
    if (h->sd_ok && h->sd_theme_count > 0u && !h->sd_theme_found && h->sec_per_clus > 0u) {
        if (start_sd_theme_load(h, 0u)) {
            return;
        }
    }
    start_read_boot_pref(h);
}

/* Advance directory scan (root or subdir) to next .UZE / .THM / folder entry or finish */
static void scan_next_dir_entry(UnBoot6Host *h)
{
    while (h->roms) {
        while (h->scan_entry_idx < 16u) {
            const uint8_t *ent = h->sec_u.scan_dir_sec + (size_t)h->scan_entry_idx * 32u;
            h->scan_entry_idx++;
            if (ent[0] == 0x00u) {
                finish_sd_scan(h);
                return;
            }
            /* Skip erased entries, non-ASCII, macOS dotfiles (_*), and volume/LFN entries */
            if (ent[0] == 0xE5u || ent[0] < 0x20u || ent[0] == '_' || (ent[11] & 0x08u) != 0u) {
                continue;
            }
            uint32_t clus = (uint32_t)rd_le16(ent + 26) |
                            ((uint32_t)rd_le16(ent + 20) << 16);
            uint32_t fsize = rd_le32(ent + 28);

#ifdef BL6_COMPACT_ROMS
            if (h->net_reconcile_active) {
                if ((ent[11] & 0x10u) == 0u && clus >= 2u &&
                    ent[8] == 'U' && ent[9] == 'Z' && ent[10] == 'E') {
                    char fname[13];
                    format_fn83_str(fname, ent, false);
                    for (uint8_t j = 0u; j < h->online_count; ++j) {
                        UnBoot6OnlineEntry *oe = &h->online[j];
                        if (oe->local_idx == 0xFFu && strcasecmp_ascii(fname, oe->filename) == 0) {
                            oe->local_idx = BL6_LOCAL_IDX_OTHER_PAGE;
                            if (oe->size > 0u && fsize != oe->size) {
                                oe->update_avail = 1u;
                            }
                            break;
                        }
                    }
                }
                continue;
            }
#endif

            /* Subdirectory entry (attr bit 4); skip Hidden/System folders (0x02/0x04) */
            if ((ent[11] & 0x10u) != 0u) {
                if ((ent[11] & 0x06u) != 0u) {
                    continue;
                }
                if (ent[0] == '.' && ent[1] == ' ') {
                    continue; /* Skip "." */
                }
                bool is_parent = (ent[0] == '.' && ent[1] == '.' && ent[2] == ' ');
                if (is_parent && h->dir_depth == 0u) {
                    continue; /* Skip ".." at root */
                }
                if (!is_parent && clus < 2u) {
                    continue;
                }
#ifdef BL6_COMPACT_ROMS
                uint16_t seen = h->sd_scan_seen++;
                if (seen >= h->sd_page_start && h->rom_count < h->max_roms) {
                    UnBoot6RomEntry *slot = &h->roms[h->rom_count++];
                    memset(slot, 0, sizeof(*slot));
                    if (is_parent) {
                        memset(slot->fn83, ' ', 11u);
                        slot->fn83[0] = '.';
                        slot->fn83[1] = '.';
                    } else {
                        memcpy(slot->fn83, ent, 11u);
                    }
                    slot->cluster = clus;
                    slot->flags = BL6_RF_DIR;
                }
#else
                if (h->rom_count >= h->max_roms) {
                    continue;
                }
                UnBoot6RomEntry *slot = &h->roms[h->rom_count++];
                memset(slot, 0, sizeof(*slot));
                if (is_parent) {
                    strcpy(slot->name, "..");
                    strcpy(slot->filename, "..");
                } else {
                    trim_copy(slot->name, sizeof(slot->name), ent, 8u);
                    trim_copy(slot->filename, sizeof(slot->filename), ent, 8u);
                }
                slot->cluster = clus;
                slot->is_dir = 1u;
                slot->online_idx = 0xFFu;
#endif
                continue;
            }

            if (clus < 2u) {
                continue;
            }

            /* Detect optional SD:/UNOSFS.IMG container in root directory */
            if (h->dir_depth == 0u && memcmp(ent, "UNOSFS  IMG", 11u) == 0 && fsize >= 4096u) {
                h->unfs_img_cluster = clus;
                continue;
            }

            /* Detect 1024-byte raw *.THM theme files in root directory */
            if (h->dir_depth == 0u &&
#ifdef BL6_COMPACT_ROMS
                !h->sd_theme_found && h->sd_page_start == 0u &&
#endif
                ent[8] == 'T' && ent[9] == 'H' && ent[10] == 'M' &&
                fsize == 1024u && h->sd_theme_count < BL6_MAX_SD_THEMES) {
                UnBoot6SdTheme *t = &h->sd_themes[h->sd_theme_count++];
                char base[9];
                trim_copy(base, sizeof(base), ent, 8u);
                snprintf(t->name, sizeof(t->name), "%.8s.THM", base);
                t->cluster = clus;
                t->is_uze = 0u;
                continue;
            }

            if (ent[8] == 'U' && ent[9] == 'Z' && ent[10] == 'E') {
                /* Detect UZENET.UZE (exact 0xF600 = 62,976 B) for 1:1 theme auto-loading */
                if (h->dir_depth == 0u &&
#ifdef BL6_COMPACT_ROMS
                    !h->sd_theme_found && h->sd_page_start == 0u &&
#endif
                    memcmp(ent, "UZENET  UZE", 11u) == 0 && fsize == 0xF600u) {
                    h->sd_theme_cluster = clus;
                    /* Place UZENET.UZE at slot 0 of sd_themes[] so it's the primary SD theme */
                    if (h->sd_theme_count < BL6_MAX_SD_THEMES) {
                        for (uint8_t k = h->sd_theme_count; k > 0u; --k) {
                            h->sd_themes[k] = h->sd_themes[k - 1u];
                        }
                        h->sd_theme_count++;
                    }
                    strcpy(h->sd_themes[0].name, "UZENET.UZE");
                    h->sd_themes[0].cluster = clus;
                    h->sd_themes[0].is_uze = 1u;
                }
#ifdef BL6_COMPACT_ROMS
                uint16_t seen = h->sd_scan_seen++;
                if (seen >= h->sd_page_start && h->rom_count < h->max_roms) {
                    UnBoot6RomEntry *slot = &h->roms[h->rom_count++];
                    memset(slot, 0, sizeof(*slot));
                    memcpy(slot->fn83, ent, 11u);
                    slot->cluster = clus;
                    slot->file_size = fsize;
                }
                continue;
#else
                if (h->rom_count >= h->max_roms) {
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
                slot->file_size = fsize;
                slot->dir_lba = h->scan_lba + (uint32_t)h->scan_sec_idx;
                slot->dir_slot = (uint8_t)(h->scan_entry_idx - 1u);
                slot->online_idx = 0xFFu;
                h->phase = BL6_PHASE_SCAN_UZE_HDR;
                send_sd_read(h, cluster_to_lba(h, clus));
                return;
#endif
            }
        }
        /* Next sector of current directory */
        h->scan_sec_idx++;
        uint32_t max_secs = (h->scan_dir_clus >= 2u) ? (uint32_t)h->sec_per_clus : h->root_sectors;
        if (h->scan_sec_idx >= max_secs) {
            if (h->scan_dir_clus >= 2u) {
                /* Multi-cluster FAT32 root or subdirectory: follow FAT chain to next cluster! */
                h->phase = BL6_PHASE_SCAN_DIR_FAT;
                send_sd_read(h, fat_lba_of(h, h->scan_dir_clus));
                return;
            }
            finish_sd_scan(h);
            return;
        }
        h->phase = BL6_PHASE_SCAN_ROOT;
        send_sd_read(h, h->scan_lba + (uint32_t)h->scan_sec_idx);
        return;
    }
    finish_sd_scan(h);
}

#ifndef __XTENSA__
static void send_next_flash_page(UnBoot6Host *h)
{
    if (h->flash_cur_page >= h->flash_total_pages || h->flash_cur_page >= BL6_MAX_FLASH_PAGES) {
        /* Flashing complete: boot application */
        update_flash_bar_vram(h, 64u);
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        send_boot_app(h);
        return;
    }
    uint8_t *page_buf = h->sec_u.tx_scratch;
    memset(page_buf, 0xFFu, 256u);
    if (h->io.rom_read) {
        (void)h->io.rom_read(h->io.ctx, (uint32_t)h->flash_cur_page * 256u, page_buf, 256u);
    }
    uint16_t crc = un_boot6_crc16(0u, page_buf, 256u);
    uint8_t hdr[2] = { BL6_OP_FLASH_PAGE, (uint8_t)h->flash_cur_page };
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);

    /* Update progress bar before programming page */
    uint8_t px = (uint8_t)(((uint32_t)h->flash_cur_page * 228u) / h->flash_total_pages);
    uint8_t f64 = (uint8_t)(((uint32_t)h->flash_cur_page * 64u) / h->flash_total_pages);
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = px;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_PROGRESS_PX), &px, 1u);
    update_flash_bar_vram(h, f64);

    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, page_buf, 256u);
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
#endif

/* -------------------------------------------------------------------------
 * ESP8266-offloaded 15.18 kHz 8-bit PCM synthesizer & ring streamer
 * ------------------------------------------------------------------------- */
void un_boot6_play_sfx(UnBoot6Host *h, uint8_t sfx)
{
    if (!h || (!h->sfx_enabled && sfx != BL6_SFX_NONE)) return;
    static const uint16_t k_step[3] = {
        (uint16_t)(((uint32_t)740u << 16) / BL6_AUDIO_SAMPLE_RATE),
        (uint16_t)(((uint32_t)659u << 16) / BL6_AUDIO_SAMPLE_RATE),
        (uint16_t)(((uint32_t)523u << 16) / BL6_AUDIO_SAMPLE_RATE)
    };
    static const uint16_t k_len[3] = { 304u, 1064u, 1596u };
    h->audio_sfx_kind = sfx;
    h->audio_phase = 0u;
    if (sfx >= BL6_SFX_MOVE && sfx <= BL6_SFX_BOOT) {
        h->audio_step = k_step[sfx - 1u];
        h->audio_rem = h->audio_total = k_len[sfx - 1u];
    } else {
        h->audio_rem = h->audio_total = 0u;
    }
}

/* Synthesize crisp retro 50%-duty pulse UI blips whose flat half-cycles compress
 * ~4-5x via OP_MEM_RLE (<=88 wire bytes for a full real-time 264-sample NTSC
 * frame -> zero audio underruns inside the drop-free 104 B/frame PA7 budget!). */
static size_t synth_sfx_samples(UnBoot6Host *h, uint8_t *dst, size_t max_samples)
{
    size_t n = 0u;
    /* Lock envelope amplitude per call chunk (<=1 frame) so every half-cycle is a
     * single clean RLE run with zero mid-cycle level splits. */
    int32_t amp = (h->audio_total > 0u)
                      ? (((int32_t)h->audio_rem * 9 / (int32_t)h->audio_total) + 1) * 3
                      : 0;
    if (amp > 33) amp = 33;
    while (n < max_samples && h->audio_rem > 0u) {
        uint16_t elapsed = (uint16_t)(h->audio_total - h->audio_rem);
        uint32_t step = h->audio_step;
        if (h->audio_sfx_kind == BL6_SFX_MOVE) {
            step += (uint32_t)elapsed * 3u;
        } else if (h->audio_sfx_kind == BL6_SFX_CONFIRM && elapsed >= 532u) {
            step = (uint32_t)(((uint64_t)880u << 16) / BL6_AUDIO_SAMPLE_RATE);
        } else if (h->audio_sfx_kind == BL6_SFX_BOOT) {
            if (elapsed >= 1064u) {
                step = (uint32_t)(((uint64_t)784u << 16) / BL6_AUDIO_SAMPLE_RATE);
            } else if (elapsed >= 532u) {
                step = (uint32_t)(((uint64_t)659u << 16) / BL6_AUDIO_SAMPLE_RATE);
            }
        }
        h->audio_phase += step;
        int32_t s = ((h->audio_phase & 0x8000u) != 0u) ? (128 + amp) : (128 - amp);
        dst[n++] = (uint8_t)s;
        h->audio_rem--;
    }
    return n;
}

static void flush_audio_stream(UnBoot6Host *h)
{
    h->audio_tx_bytes = 0u;
    /* 15.73 kHz 8-bit PCM requires >157 kbps; skip on slow ESP8266 links (99.4k) */
    if (un_boot6_baud_rate(h->baud_cfg) < 220000u) {
        h->audio_rem = 0u;
        return;
    }
    if (!h->io.audio_fill && h->audio_rem == 0u) {
        return; /* Zero UART overhead when silent */
    }
    uint8_t buffered = (uint8_t)(h->audio_wr_pair - h->audio_rd_pair);
    const uint8_t target_pairs = 200u; /* ~1.53 frames cushion inside 255-pair ring @ 262/frame */
    if (buffered >= target_pairs) {
        return;
    }
    uint8_t need_pairs = (uint8_t)(target_pairs - buffered);
    bool using_sfx = (!h->io.audio_fill && h->audio_rem > 0u);
    uint8_t max_pairs;
    if (h->pa7_flow_active) {
        /* RLE-compressed pulse SFX delivers >=262 real-time samples/frame in <=80 wire B;
         * external arbitrary PCM streams stay capped inside the 104 B/frame PA7 budget. */
        max_pairs = using_sfx ? 134u
                              : ((h->vram_dirty || h->cur_dirty || !h->theme_sent) ? 16u : 40u);
    } else {
        max_pairs = (h->vram_dirty || h->cur_dirty || !h->theme_sent) ? 72u : 138u;
    }
    if (need_pairs > max_pairs) {
        need_pairs = max_pairs;
    }

    uint8_t *pcm = h->sec_u.tx_scratch;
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
    uint16_t wire = 0u;
    if (using_sfx && h->pa7_flow_active) {
        wire = (uint16_t)(wire + send_mem_auto(h, (uint16_t)(BL6_ADDR_AUDIO_BUF + off), pcm, first));
        if (got > first) {
            wire = (uint16_t)(wire + send_mem_auto(h, BL6_ADDR_AUDIO_BUF, pcm + first, (uint16_t)(got - first)));
        }
    } else {
        send_mem_write(h, (uint16_t)(BL6_ADDR_AUDIO_BUF + off), pcm, first);
        wire = (uint16_t)(wire + 5u + first);
        if (got > first) {
            uint16_t rem = (uint16_t)(got - first);
            send_mem_write(h, BL6_ADDR_AUDIO_BUF, pcm + first, rem);
            wire = (uint16_t)(wire + 5u + rem);
        }
    }
    h->audio_wr_pair = (uint8_t)(h->audio_wr_pair + pairs);
    h->ui_ctrl[BL6_CTRL_AUDIO_WR_PAIR] = h->audio_wr_pair;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_AUDIO_WR_PAIR), &h->audio_wr_pair, 1u);
    h->audio_tx_bytes = (uint16_t)(wire + 6u);
}

/* -------------------------------------------------------------------------
 * Online Catalog & Auto-Updater (RUCAT3 HTTPS + UzeNet Room Tunnel 5)
 * ------------------------------------------------------------------------- */
static uint32_t online_full_crc32(const UnBoot6OnlineEntry *oe)
{
    return (oe->meta & BL6_RUCAT_META_HDR_CRC) ? 0u : oe->crc32;
}

static uint32_t online_hdr_crc32(const UnBoot6OnlineEntry *oe)
{
    return (oe->meta & BL6_RUCAT_META_HDR_CRC) ? oe->crc32 : 0u;
}

static bool maybe_start_net_crc_check(UnBoot6Host *h)
{
    if (!h->sd_ok || !h->online || h->online_count == 0u || h->net_crc_idx >= h->online_count) {
        return false;
    }
    while (h->net_crc_idx < h->online_count) {
        uint8_t j = h->net_crc_idx++;
        const UnBoot6OnlineEntry *oe = &h->online[j];
        if (oe->local_idx >= h->rom_count || oe->update_avail || online_hdr_crc32(oe) == 0u) {
            continue;
        }
        const UnBoot6RomEntry *re = &h->roms[oe->local_idx];
        if (rom_is_dir(re) || re->cluster < 2u) {
            continue;
        }
        h->net_crc_check_idx = j;
        h->net_crc_boot_idx = 0xFFu;
        h->phase = BL6_PHASE_NET_CRC_CHECK;
        send_sd_read(h, cluster_to_lba(h, re->cluster));
        return true;
    }
    return false;
}

static void reconcile_online_catalog(UnBoot6Host *h)
{
    for (uint8_t i = 0u; i < h->rom_count; ++i) {
#ifndef BL6_COMPACT_ROMS
        h->roms[i].online_idx = 0xFFu;
#endif
        rom_set_upd(&h->roms[i], false);
    }
    for (uint8_t j = 0u; j < h->online_count; ++j) {
        UnBoot6OnlineEntry *oe = &h->online[j];
        oe->local_idx = 0xFFu;
        oe->update_avail = 0u;
        for (uint8_t i = 0u; i < h->rom_count; ++i) {
            UnBoot6RomEntry *le = &h->roms[i];
            if (rom_is_dir(le)) continue;
            char ftmp[13];
            const char *lfn = rom_get_filename(le, ftmp);
#ifdef BL6_COMPACT_ROMS
            if (strcasecmp_ascii(lfn, oe->filename) == 0) {
#else
            char ntmp[13];
            const char *lname = rom_display_name(h, le, ntmp);
            if (strcasecmp_ascii(lfn, oe->filename) == 0 ||
                (oe->title[0] && strcasecmp_ascii(lname, oe->title) == 0)) {
#endif
                oe->local_idx = i;
#ifndef BL6_COMPACT_ROMS
                le->online_idx = j;
#endif
                /* Mark update available if file size or .UZE header CRC32 differs */
                if ((oe->size > 0u && le->file_size != oe->size)
#ifndef BL6_COMPACT_ROMS
                    || (online_hdr_crc32(oe) != 0u && le->hdr_crc32 != 0u &&
                        le->hdr_crc32 != online_hdr_crc32(oe))
#endif
                ) {
                    oe->update_avail = 1u;
                    rom_set_upd(le, true);
                }
                break;
            }
        }
    }
    h->net_crc_boot_idx = 0xFFu;
#ifdef BL6_COMPACT_ROMS
    /* Queue lightweight 1-sector/frame .UZE header CRC32 verification for matched SD ROMs */
    h->net_crc_idx = 0u;
    if (h->sd_ok && h->online_count > 0u &&
        (h->sd_total_roms > h->rom_count || h->dir_depth > 0u)) {
        h->net_reconcile_pending = 1u;
    } else {
        h->net_reconcile_pending = 0u;
    }
#else
    h->net_crc_idx = h->online_count;
#endif
}

static void parse_rucat3_rec(UnBoot6Host *h, const uint8_t *r)
{
    UnBoot6OnlineEntry *oe = &h->online[h->online_count++];
    /* Preserve full <=40-char title when ESP8266 JSON streaming populated this slot in-place */
    char keep_title[sizeof(oe->title)];
    keep_title[0] = '\0';
    if (oe->title[0] != '\0' && memcmp(oe->id, r, 8u) == 0) {
        char rcat_t[29];
        trim_copy(rcat_t, sizeof(rcat_t), r + 35u, 28u);
        size_t rl = strlen(rcat_t);
        if (rl > 0u && strlen(oe->title) > rl && strncmp(oe->title, rcat_t, rl) == 0) {
            memcpy(keep_title, oe->title, sizeof(keep_title));
        }
    }
    memset(oe, 0, sizeof(*oe));
    memcpy(oe->id, r, 8u);
    oe->id[8] = '\0';
    oe->build = rd_le32(r + 8u);
    oe->crc32 = rd_le32(r + 12u);
    oe->size = rd_le32(r + 16u);
#ifndef __XTENSA__
    oe->flags = r[20];
#endif
    oe->meta = r[21];
    if (oe->meta & BL6_RUCAT_META_VALID) {
        h->online_has_meta = 1u;
    }
    trim_copy(oe->filename, sizeof(oe->filename), r + 22u, 12u);
    if (keep_title[0] != '\0') {
        memcpy(oe->title, keep_title, sizeof(oe->title));
    } else {
        trim_copy(oe->title, sizeof(oe->title), r + 35u, 28u);
    }
#ifndef __XTENSA__
    oe->source = BL6_NET_SRC_RUCAT3;
#endif
    oe->local_idx = 0xFFu;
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
    h->online_has_meta = 0u;
    for (uint16_t i = 0u; h->online && i < count && h->online_count < h->max_online; ++i) {
        parse_rucat3_rec(h, buf + BL6_RUCAT3_HEADER_LEN + (size_t)i * BL6_RUCAT3_RECORD_LEN);
    }
    h->online_source = BL6_NET_SRC_RUCAT3;
    h->online_synced = 1u;
    if (!h->sys_info_valid) {
        h->wifi_bars = 3u;
    }
    online_ensure_valid_sel(h);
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
    if (!h->io.http_get_range || !h->online || h->max_online == 0u) {
        h->http_cat_pending = 0u;
        return false;
    }
    uint8_t hdr[BL6_RUCAT3_HEADER_LEN];
    uint32_t total = 0u;
    int got = h->io.http_get_range(h->io.ctx, "catalog.rum", 0u, hdr, sizeof(hdr), &total);
    if (got == 0) {
        /* Non-blocking async catalog sync started / still running in background */
        h->http_cat_pending = 1u;
        if (!h->status_msg[0]) {
            ui_statusf(h, "SYNCING...");
        }
        return true;
    }
    h->http_cat_pending = 0u;
    if (got != (int)sizeof(hdr) || memcmp(hdr, BL6_RUCAT3_MAGIC, 8u) != 0) {
        return false;
    }
    uint16_t count = rd_le16(hdr + 8u);
    if (count > 512u) {
        return false;
    }
    h->online_count = 0u;
    h->online_has_meta = 0u;
    uint16_t lim = count < h->max_online ? count : (uint16_t)h->max_online;
    uint16_t parsed = 0u;
    while (parsed < lim) {
        uint16_t batch = (uint16_t)(lim - parsed);
        if (batch > 8u) {
            batch = 8u; /* 8 x 64 B = 512 B fits in net_dl_buf */
        }
        uint32_t off = BL6_RUCAT3_HEADER_LEN + (uint32_t)parsed * BL6_RUCAT3_RECORD_LEN;
        size_t want = (size_t)batch * BL6_RUCAT3_RECORD_LEN;
        int n = h->io.http_get_range(h->io.ctx, "catalog.rum", off, h->sec_u.net_dl_buf, want, NULL);
        if (n != (int)want) {
            return false;
        }
        for (uint16_t i = 0u; i < batch; ++i) {
            parse_rucat3_rec(h, h->sec_u.net_dl_buf + (size_t)i * BL6_RUCAT3_RECORD_LEN);
        }
        parsed = (uint16_t)(parsed + batch);
    }
    h->online_source = BL6_NET_SRC_RUCAT3;
    h->online_synced = 1u;
    if (!h->sys_info_valid) {
        h->wifi_bars = 3u;
    }
    online_ensure_valid_sel(h);
    reconcile_online_catalog(h);
    ui_statusf(h, "HTTPS CATALOG: %u ROMS", (unsigned)h->online_count);
    return true;
}

#ifndef __XTENSA__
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
                h->online && h->online_count < h->max_online) {
                UnBoot6OnlineEntry *oe = &h->online[h->online_count++];
                memset(oe, 0, sizeof(*oe));
                oe->flags = (uint8_t)(msg[3] & 0x07u);
                if (msg[3] & 0x80u) {
                    oe->meta = (uint8_t)(BL6_RUCAT_META_VALID |
                        ((msg[3] & 0x10u) ? BL6_RUCAT_META_EXP : 0u) |
                        (((msg[3] >> 5) & BL6_RUCAT_META_CAT_MSK) << BL6_RUCAT_META_CAT_SH));
                }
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
            ui_statusf(h, "ROOM T5 CATALOG: %u ROMS",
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
#endif

bool un_boot6_sync_online(UnBoot6Host *h)
{
    if (!h) {
        return false;
    }
    if (h->http_cat_pending) {
        return true; /* Background HTTPS sync already running */
    }
    h->online_count = 0u;
    h->online_sel_idx = 0u;
    h->online_scroll_top = 0u;
    h->t5_catalog_active = 0u;
    h->t5_poll_ticks = 0u;

#ifndef __XTENSA__
    /* Prefer authenticated Room Tunnel 5 when connected; fallback to RUCAT3 HTTPS */
    if (h->io.tunnel5_send && h->io.tunnel5_recv) {
        uint8_t cmd = BL6_T5_CMD_CATALOG;
        if (h->io.tunnel5_send(h->io.ctx, &cmd, 1u) == 1) {
            h->t5_catalog_active = 1u;
            (void)poll_tunnel5_catalog(h);
            return true;
        }
    }
#endif
    return sync_online_rucat3_http(h);
}

static void parse_ruliv1_rec(UnBoot6LiveEntry *le, const uint8_t *r)
{
    memset(le, 0, sizeof(*le));
    trim_copy(le->name, sizeof(le->name), r, 15u);
    trim_copy(le->rom_id, sizeof(le->rom_id), r + 16u, 8u);
    le->state = r[24];
    le->players = r[25];
    le->slots = r[26];
}

int un_boot6_parse_ruliv1(UnBoot6Host *h, const uint8_t *buf, size_t len)
{
    if (!h || !buf || len < BL6_RULIV1_HEADER_LEN ||
        memcmp(buf, BL6_RULIV1_MAGIC, 8u) != 0) {
        return -1;
    }
    uint16_t total = rd_le16(buf + 8u);
    uint8_t cnt = buf[10];
    size_t avail = (len - BL6_RULIV1_HEADER_LEN) / BL6_RULIV1_RECORD_LEN;
    uint8_t lim = cnt;
    if ((size_t)lim > avail) {
        lim = (uint8_t)avail;
    }
    if (lim > BL6_MAX_LIVE) {
        lim = (uint8_t)BL6_MAX_LIVE;
    }
#ifdef __XTENSA__
    if (lim > 0u && !h->live) {
        h->live = (UnBoot6LiveEntry *)calloc(BL6_MAX_LIVE, sizeof(UnBoot6LiveEntry));
        if (!h->live) {
            return -1;
        }
    }
#endif
    h->live_count = 0u;
    for (uint8_t i = 0u; i < lim; ++i) {
        parse_ruliv1_rec(&h->live[h->live_count++],
                         buf + BL6_RULIV1_HEADER_LEN + (size_t)i * BL6_RULIV1_RECORD_LEN);
    }
    h->live_total = total;
    h->live_synced = 1u;
    h->live_refresh_ticks = 0u;
    if (h->live_count == 0u || h->live_sel_idx >= h->live_count) {
        h->live_sel_idx = 0u;
        h->live_scroll_top = 0u;
    }
    return (int)h->live_count;
}

static bool sync_live_http(UnBoot6Host *h, bool quiet)
{
    if (!h || !h->io.http_get_range) {
        if (h) h->http_live_pending = 0u;
        return false;
    }
    uint8_t hdr[BL6_RULIV1_HEADER_LEN];
    uint32_t total_bytes = 0u;
    int got = h->io.http_get_range(h->io.ctx, "live.bin", 0u, hdr, sizeof(hdr), &total_bytes);
    if (got == 0) {
        /* Non-blocking async live.bin sync started / still running in background */
        h->http_live_pending = 1u;
        h->http_live_quiet = quiet ? 1u : 0u;
        if (!quiet && h->view_mode == BL6_VIEW_LIVE && !h->status_msg[0]) {
            ui_statusf(h, "SYNCING LIVE...");
        }
        return true;
    }
    h->http_live_pending = 0u;
    if (got != (int)sizeof(hdr) || memcmp(hdr, BL6_RULIV1_MAGIC, 8u) != 0) {
        return false;
    }
    uint16_t live_total = rd_le16(hdr + 8u);
    uint8_t cnt = hdr[10];
    uint8_t lim = (cnt > BL6_MAX_LIVE) ? (uint8_t)BL6_MAX_LIVE : cnt;
#ifdef __XTENSA__
    if (lim > 0u && !h->live) {
        h->live = (UnBoot6LiveEntry *)calloc(BL6_MAX_LIVE, sizeof(UnBoot6LiveEntry));
        if (!h->live) {
            return false;
        }
    }
#endif
    uint8_t parsed = 0u;
    while (parsed < lim) {
        uint8_t batch = (uint8_t)(lim - parsed);
        if (batch > 16u) {
            batch = 16u; /* 16 x 28 B = 448 B fits in net_dl_buf[512] */
        }
        uint32_t off = BL6_RULIV1_HEADER_LEN + (uint32_t)parsed * BL6_RULIV1_RECORD_LEN;
        size_t want = (size_t)batch * BL6_RULIV1_RECORD_LEN;
        int n = h->io.http_get_range(h->io.ctx, "live.bin", off, h->sec_u.net_dl_buf, want, NULL);
        if (n != (int)want) {
            return false;
        }
        for (uint8_t i = 0u; i < batch; ++i) {
            parse_ruliv1_rec(&h->live[parsed + i],
                             h->sec_u.net_dl_buf + (size_t)i * BL6_RULIV1_RECORD_LEN);
        }
        parsed = (uint8_t)(parsed + batch);
    }
    h->live_total = live_total;
    h->live_count = parsed;
    h->live_synced = 1u;
    h->live_refresh_ticks = 0u;
    if (!h->sys_info_valid) {
        h->wifi_bars = 3u;
    }
    if (h->live_count == 0u || h->live_sel_idx >= h->live_count) {
        h->live_sel_idx = 0u;
        h->live_scroll_top = 0u;
    }
    if (!quiet) {
        ui_statusf(h, "LIVE: %u PLAYER%s ONLINE",
                 (unsigned)h->live_total, h->live_total == 1u ? "" : "S");
    }
    return true;
}

bool un_boot6_sync_live(UnBoot6Host *h)
{
    return sync_live_http(h, false);
}

/* Fetch next 512-byte (or tail) block at h->net_dl_offset into dst.
 * Returns bytes fetched (>0), 0 on EOF, or <0 on network error. */
static int net_dl_fetch_block_into(UnBoot6Host *h, uint8_t *dst)
{
    if (h->net_dl_offset >= h->net_dl_total) {
        return 0;
    }
    uint32_t rem = h->net_dl_total - h->net_dl_offset;
    size_t want = rem < 512u ? (size_t)rem : 512u;
    memset(dst, 0xFFu, 512u);

    if (h->net_dl_from_cache && h->io.cache_read) {
        int n = h->io.cache_read(h->io.ctx, h->net_dl_offset, dst, want);
        return (n == (int)want) ? n : -1;
    }

    if (h->lan_dl_active) {
        if (!h->io.lan_read) {
            return -1;
        }
        int n = h->io.lan_read(h->io.ctx, h->net_dl_offset, dst, want);
        return (n == (int)want) ? n : -1;
    }

    const UnBoot6OnlineEntry *oe = &h->online[h->net_dl_idx];
    int got_net = -1;

#ifndef __XTENSA__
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
                memcpy(dst + got, msg + 6u, clen);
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
        got_net = (got == want) ? (int)got : -1;
    } else
#endif
    if (h->io.http_get_range) {
        int n = h->io.http_get_range(h->io.ctx, oe->filename, h->net_dl_offset,
                                     dst, want, NULL);
        got_net = (n == (int)want) ? n : -1;
    }
    if (got_net > 0 && h->net_dl_cache_wr && h->io.cache_write) {
        if (!h->io.cache_write(h->io.ctx, h->net_dl_offset, dst, (size_t)got_net)) {
            h->net_dl_cache_wr = 0u;
        }
    }
    return got_net;
}

static int net_dl_fetch_block(UnBoot6Host *h)
{
    return net_dl_fetch_block_into(h, h->sec_u.net_dl_buf);
}

static void sd_prefetch_free(UnBoot6Host *h)
{
    if (h->sd_prefetch_buf) {
        free(h->sd_prefetch_buf);
        h->sd_prefetch_buf = NULL;
    }
    h->sd_prefetch_len = 0u;
    h->sd_prefetch_err = 0u;
}

static void __attribute__((noinline)) send_flash_page_pkt(
    UnBoot6Host *h, uint8_t page, const uint8_t *page_ptr, uint16_t crc)
{
    uint8_t hdr[2] = { BL6_OP_FLASH_PAGE, page };
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);
    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, page_ptr, 256u);
    tx_bytes(h, crc_le, sizeof(crc_le));
    await_rx(h, BL6_STATE_WAIT_FLASH_PAGE, 2u);
}

static void __attribute__((noinline)) ui_commit_frame(UnBoot6Host *h)
{
    ui_render(h);
    if (!h->pa7_flow_active || (h->avr_flags & BL6_FLAG_FAST_SD)) {
        flush_audio_stream(h);
        flush_display_updates(h);
    }
    send_end_frame(h);
}

static void net_dl_abort(UnBoot6Host *h, const char *reason)
{
    sd_prefetch_free(h);
    if (h->io.log_event) {
        char lmsg[88];
        snprintf(lmsg, sizeof(lmsg), "DL ABORT:%.24s (%.24s %lu/%lu)",
                 reason ? reason : "?", h->status_msg,
                 (unsigned long)h->net_dl_offset, (unsigned long)h->net_dl_total);
        h->io.log_event(h->io.ctx, lmsg);
    }
    if (h->lan_dl_active) {
        h->lan_dl_active = 0u;
        if (h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, false, h->flash_written, h->flash_unchanged, reason);
        }
    }
    h->net_dl_from_cache = 0u;
    h->net_dl_cache_wr = 0u;
    h->net_dl_err = 1u;
    h->net_dl_ok = 0u;
    h->net_t5_win_active = 0u;
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
    h->ctrl_dirty = 1u;
    h->theme_sent = 0u;
    h->theme_send_step = 0u;
    h->phase = BL6_PHASE_UI;
    /* Preserve specific ESP8266 "DL ..." diagnostics instead of overwriting with generic text */
    if (!(strncmp(h->status_msg, "DL ", 3u) == 0 &&
          (strcmp(reason, "INVALID REMOTE .UZE HEADER") == 0 ||
           strcmp(reason, "NET SD DOWNLOAD FAILED") == 0 ||
           strcmp(reason, "NET DOWNLOAD FAILED") == 0))) {
        ui_statusf(h, "%s", reason);
    }
    ui_commit_frame(h);
}

static void __attribute__((noinline)) net_dl_abort_rc(UnBoot6Host *h, const char *tag, uint8_t rc)
{
    char msg[24];
    snprintf(msg, sizeof(msg), "%s %u", tag, (unsigned)rc);
    net_dl_abort(h, msg);
}

static void net_flash_step_block(UnBoot6Host *h);
static void net_sd_need_next_cluster(UnBoot6Host *h);

static void net_flash_finish(UnBoot6Host *h)
{
    uint32_t final_crc = h->net_dl_crc ^ 0xFFFFFFFFu;
    uint32_t expect_crc = h->lan_dl_active ? h->lan_crc32 : online_full_crc32(&h->online[h->net_dl_idx]);
    if (expect_crc != 0u && final_crc != expect_crc) {
        net_dl_abort(h, "CRC32 MISMATCH - ABORTED");
        return;
    }
    if (h->net_dl_cache_wr && h->io.cache_commit) {
        (void)h->io.cache_commit(h->io.ctx, final_crc);
    }
    h->net_dl_cache_wr = 0u;
    h->net_dl_from_cache = 0u;
    if (h->lan_dl_active) {
        h->lan_dl_active = 0u;
        if (h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, true, h->flash_written, h->flash_unchanged, NULL);
        }
    }
    h->net_dl_ok = 1u;
#ifndef __XTENSA__
    if (!(h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] & BL6_VFLAG_BLANK_PROG)) {
        update_flash_bar_vram(h, 64u);
    }
#endif
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
    send_mem_write(h, (uint16_t)(BL6_ADDR_UI_CTRL + BL6_CTRL_PROGRESS_PX),
                   &h->ui_ctrl[BL6_CTRL_PROGRESS_PX], 1u);
    send_boot_app(h);
}

/* Returns true when the entire current 512 B block matched delta_cache so
 * net_flash_step_block() can advance iteratively in O(1) stack space. */
static bool net_flash_send_half(UnBoot6Host *h)
{
    for (;;) {
        uint32_t block_start = h->net_dl_offset - (uint32_t)h->net_dl_buf_fill;
        uint16_t page = (uint16_t)((block_start - 512u) / 256u) + (uint16_t)h->net_dl_page_half;
        const uint8_t *page_ptr = h->sec_u.net_dl_buf + (size_t)h->net_dl_page_half * 256u;
        if (page >= BL6_MAX_FLASH_PAGES || (uint32_t)page * 256u >= h->net_dl_prog_size) {
            h->net_dl_page_half = 0u;
            while (h->net_dl_offset < h->net_dl_total) {
                int got = net_dl_fetch_block(h);
                if (got <= 0) {
                    net_dl_abort(h, "NET DOWNLOAD FAILED");
                    return false;
                }
                h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->sec_u.net_dl_buf, (size_t)got);
                h->net_dl_offset += (uint32_t)got;
            }
            net_flash_finish(h);
            return false;
        }

        uint16_t crc = un_boot6_crc16(0u, page_ptr, 256u);
        update_prog_ui(h, (uint32_t)page, (h->net_dl_prog_size + 255u) / 256u);

        /* Delta LAN/Net Push: skip transmitting 256 B page over UART if identical to last flash */
        if (delta_page_matches(h, page, crc)) {
            h->flash_unchanged++;
            if (h->net_dl_page_half == 0u) {
                h->net_dl_page_half = 1u;
                continue;
            }
            return true;
        }

        send_flash_page_pkt(h, (uint8_t)page, page_ptr, crc);
        return false;
    }
}

static void net_flash_step_block(UnBoot6Host *h)
{
    for (;;) {
        if (h->net_dl_offset == 0u) {
            /* Fetch & validate 512-byte .UZE header first */
            int got = net_dl_fetch_block(h);
            if (got != 512 || memcmp(h->sec_u.net_dl_buf, "UZEBOX", 6u) != 0) {
                net_dl_abort(h, "INVALID REMOTE .UZE HEADER");
                return;
            }
            h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->sec_u.net_dl_buf, 512u);
            h->net_dl_offset = 512u;
            uint32_t psz = rd_le32(h->sec_u.net_dl_buf + 8u);
            uint32_t dep_len = rd_le32(h->sec_u.net_dl_buf + 0x195u);
            if (psz == 0u || psz > (uint32_t)BL6_MAX_FLASH_PAGES * 256u) {
                net_dl_abort(h, "REMOTE ROM SIZE > 60K");
                return;
            }
            if (dep_len != 0u) {
                if (!h->lan_dl_active && h->sd_ok && h->sec_per_clus != 0u && h->fat_sz_sectors != 0u) {
                    if (un_boot6_start_online_download(h, h->net_dl_idx, true, true)) {
                        net_sd_need_next_cluster(h);
                        return;
                    }
                }
                net_dl_abort(h, "EXTRA DATA: USE X:SAVE");
                return;
            }
            h->net_dl_prog_size = psz;
        }

        if (h->net_dl_offset >= h->net_dl_total) {
            if (h->spiram_ok) {
                uint32_t final_crc = h->net_dl_crc ^ 0xFFFFFFFFu;
                uint32_t expect_crc = h->lan_dl_active ? h->lan_crc32 : online_full_crc32(&h->online[h->net_dl_idx]);
                if (expect_crc != 0u && final_crc != expect_crc) {
                    net_dl_abort(h, "CRC32 MISMATCH - ABORTED");
                    return;
                }
                uint8_t pages = (uint8_t)((h->net_dl_prog_size + 255u) / 256u);
                if (pages == 0u || pages > BL6_MAX_FLASH_PAGES) {
                    net_dl_abort(h, "REMOTE ROM SIZE > 60K");
                    return;
                }
                delta_cache_clear(h);
                h->flash_written = pages;
                h->flash_unchanged = 0u;
                h->phase = BL6_PHASE_NET_FLASH_COMMIT;
                send_flash_spiram(h, BL6_SPIRAM_ROM_BASE, pages);
                return;
            }
            net_flash_finish(h);
            return;
        }

        int got = net_dl_fetch_block(h);
        if (got <= 0) {
            net_dl_abort(h, "NET DOWNLOAD FAILED");
            return;
        }
        uint32_t blk_start = h->net_dl_offset;
        h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->sec_u.net_dl_buf, (size_t)got);
        h->net_dl_buf_fill = (uint16_t)got;
        h->net_dl_offset += (uint32_t)got;
        if (h->spiram_ok) {
            uint32_t prog_off = blk_start - 512u;
            if (prog_off < h->net_dl_prog_size) {
                uint32_t rem = h->net_dl_prog_size - prog_off;
                uint16_t wlen = (rem < 512u) ? (uint16_t)((rem + 255u) & ~255u) : 512u;
                update_prog_ui(h, prog_off, (h->net_dl_prog_size * 5u) / 4u);
                h->sp_wr_addr = BL6_SPIRAM_ROM_BASE + prog_off;
                h->sp_wr_len = wlen;
                h->sp_wr_retries = 0u;
                send_spiram_write(h, h->sp_wr_addr, h->sec_u.net_dl_buf, wlen);
                return;
            }
            continue;
        }
        h->net_dl_page_half = 0u;
        if (!net_flash_send_half(h)) {
            return;
        }
    }
}

static void bjmb_stage_step(UnBoot6Host *h)
{
    if (h->net_dl_offset < 4096u) {
        int got = net_dl_fetch_block(h);
        if (got != 512) {
            net_dl_abort(h, "BL READ FAILED");
            return;
        }
        if (h->net_dl_offset == 0u &&
            (h->sec_u.net_dl_buf[2] != 0xB0u || h->sec_u.net_dl_buf[3] != 0x07u ||
             h->sec_u.net_dl_buf[4] != 0x10u || h->sec_u.net_dl_buf[5] != 0xADu)) {
            net_dl_abort(h, "BAD BL SIGNATURE");
            return;
        }
        uint32_t blk_off = h->net_dl_offset;
        h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->sec_u.net_dl_buf, 512u);
        h->net_dl_offset += 512u;
        update_prog_ui(h, h->net_dl_offset, 4096u);
        h->sp_wr_addr = BL6_SPIRAM_BJMB_BASE + 32u + blk_off;
        h->sp_wr_len = 512u;
        h->sp_wr_retries = 0u;
        send_spiram_write(h, h->sp_wr_addr, h->sec_u.net_dl_buf, 512u);
        return;
    }
    if (h->net_dl_offset == 4096u) {
        uint32_t pcrc = h->net_dl_crc ^ 0xFFFFFFFFu;
        if (h->lan_crc32 != 0u && pcrc != h->lan_crc32) {
            net_dl_abort(h, "BL CRC32 MISMATCH");
            return;
        }
        uint8_t *hdr = h->sec_u.net_dl_buf;
        memset(hdr, 0, 32u);
        hdr[0] = 'B'; hdr[1] = 'J'; hdr[2] = 'M'; hdr[3] = 'B';
        hdr[4] = 1u;    /* BJ_MB_VERSION */
        hdr[5] = 0x05u; /* BJ_MB_FLAG_AUTO_WRITE | BJ_MB_FLAG_REBOOT_MENU */
        wr_le16(hdr + 6u, 4096u);
        wr_le32(hdr + 8u, pcrc);
        wr_le32(hdr + 12u, ~pcrc);
        wr_le32(hdr + 28u, un_boot6_crc32_update(0xFFFFFFFFu, hdr, 28u) ^ 0xFFFFFFFFu);
        h->net_dl_offset = 4128u;
        h->sp_wr_addr = BL6_SPIRAM_BJMB_BASE;
        h->sp_wr_len = 32u;
        h->sp_wr_retries = 0u;
        send_spiram_write(h, h->sp_wr_addr, hdr, 32u);
        return;
    }
    h->bjmb_status = 3u;
    h->lan_dl_active = 0u;
    if (h->io.lan_finish) {
        h->io.lan_finish(h->io.ctx, true, 16u, 0u, NULL);
    }
    if (h->net_dl_auto_boot && h->sd_ok && h->roms) {
        for (uint8_t i = 0u; i < h->rom_count; ++i) {
            char ftmp[13];
            if (!rom_is_dir(&h->roms[i]) &&
                strcasecmp_ascii(rom_get_filename(&h->roms[i], ftmp), "BJTOV5.UZE") == 0 &&
                h->roms[i].cluster >= 2u) {
                send_boot_sd(h, h->roms[i].cluster);
                return;
            }
        }
    }
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
    h->ctrl_dirty = 1u;
    h->theme_sent = 0u;
    h->theme_send_step = 0u;
    h->phase = BL6_PHASE_UI;
    sfx_ok(h);
    ui_statusf(h, "BL6 STAGED");
    ui_commit_frame(h);
}

static void net_sd_send_sector_hdr(UnBoot6Host *h, uint32_t lba, uint8_t count, const uint8_t *sec)
{
    uint8_t hdr[6];
    hdr[0] = BL6_OP_SD_WRITE;
    wr_le32(hdr + 1u, lba);
    hdr[5] = count;
    uint16_t crc = un_boot6_crc16(0u, sec, 512u);
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);
    tx_bytes(h, hdr, sizeof(hdr));
    tx_bytes(h, sec, 512u);
    tx_bytes(h, crc_le, sizeof(crc_le));
    await_rx(h, BL6_STATE_WAIT_SD_WRITE, 2u);
}

static void net_sd_send_one_sector(UnBoot6Host *h, uint32_t lba, const uint8_t *sec)
{
    net_sd_send_sector_hdr(h, lba, 1u, sec);
}

static void net_sd_send_burst_next(UnBoot6Host *h, const uint8_t *sec, bool bad_crc)
{
    uint16_t crc = un_boot6_crc16(0u, sec, 512u);
    if (bad_crc) crc ^= 0xFFFFu;
    uint8_t crc_le[2];
    wr_le16(crc_le, crc);
    tx_bytes(h, sec, 512u);
    tx_bytes(h, crc_le, sizeof(crc_le));
    await_rx(h, BL6_STATE_WAIT_SD_WRITE, 2u);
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

/* Streaming multi-sector FAT16/FAT32 allocator/writer (supports arbitrary file sizes,
 * all FAT sectors, FAT1+FAT2 mirroring, and multi-sector/multi-cluster root dirs). */
enum {
    SD_FAT_OP_FIND_NEXT = 0u,
    SD_FAT_OP_LINK_PREV = 1u,
    SD_FAT_OP_FREE_OLD  = 2u,
    SD_FAT_OP_DIR_FAT   = 3u
};
enum {
    SD_FLUSH_NEXT_SCAN  = 0u,
    SD_FLUSH_LINK_PREV  = 1u,
    SD_FLUSH_WRITE_DATA = 2u,
    SD_FLUSH_TO_DIR     = 3u,
    SD_FLUSH_LOAD_SCAN  = 4u,
    SD_FLUSH_FREE_OLD   = 5u
};

static uint32_t fat_ent_per_sec(const UnBoot6Host *h) { return h->is_fat32 ? 128u : 256u; }
static uint32_t fat_sec_of(const UnBoot6Host *h, uint32_t clus) { return h->is_fat32 ? (clus >> 7) : (clus >> 8); }
static uint32_t fat_idx_of(const UnBoot6Host *h, uint32_t clus) { return clus & (h->is_fat32 ? 127u : 255u); }
static uint32_t fat_eof_val(const UnBoot6Host *h) { return h->is_fat32 ? 0x0FFFFFFFu : 0xFFFFu; }
static uint32_t fat_eof_min(const UnBoot6Host *h) { return h->is_fat32 ? 0x0FFFFFF8u : 0xFFF8u; }

static uint32_t fat_buf_get(const UnBoot6Host *h, uint32_t idx)
{
    if (h->is_fat32) {
        return rd_le32(h->icon_u.fat_sec_buf + idx * 4u) & 0x0FFFFFFFu;
    }
    return (uint32_t)rd_le16(h->icon_u.fat_sec_buf + idx * 2u);
}

static void fat_buf_set(UnBoot6Host *h, uint32_t idx, uint32_t val)
{
    if (h->is_fat32) {
        uint32_t hi = rd_le32(h->icon_u.fat_sec_buf + idx * 4u) & 0xF0000000u;
        wr_le32(h->icon_u.fat_sec_buf + idx * 4u, hi | (val & 0x0FFFFFFFu));
    } else {
        wr_le16(h->icon_u.fat_sec_buf + idx * 2u, (uint16_t)val);
    }
}

static void net_sd_read_fat_sec(UnBoot6Host *h, uint32_t fat_sec, uint8_t op)
{
    h->sd_inst_fat_sec = fat_sec;
    h->fat_cur_lba = h->fat_lba + fat_sec;
    h->sd_inst_fat_op = op;
    h->sd_inst_fat_loaded = 0u;
    h->sd_read_retries = 0u;
    h->phase = BL6_PHASE_NET_SD_FAT_READ;
    send_sd_read(h, h->fat_cur_lba);
}

static void net_sd_flush_fat(UnBoot6Host *h, uint8_t after)
{
    h->sd_inst_fat_after = after;
    h->sd_inst_fat_copy = 0u;
    h->sd_write_retries = 0u;
    h->phase = BL6_PHASE_NET_SD_WRITE_FAT;
    net_sd_send_one_sector(h, h->fat_cur_lba, h->icon_u.fat_sec_buf);
}

static void net_sd_start_dir_read(UnBoot6Host *h)
{
    if (h->sd_inst_dir_slot == 0xFFu) {
        h->sd_inst_dir_clus = h->is_fat32 ? h->root_clus : 0u;
        h->sd_inst_dir_sec_idx = 0u;
        h->sd_inst_dir_lba = h->is_fat32 ? cluster_to_lba(h, h->root_clus) : h->root_lba;
    }
    h->sd_read_retries = 0u;
    h->phase = BL6_PHASE_NET_SD_DIR_READ;
    send_sd_read(h, h->sd_inst_dir_lba);
}

static void net_sd_finish_commit(UnBoot6Host *h)
{
    sd_prefetch_free(h);
    const char *saved_name = h->lan_dl_active ? h->lan_filename : h->online[h->net_dl_idx].filename;
    if (h->lan_dl_active) {
        h->lan_dl_active = 0u;
        if (h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, true, 0u, 0u, NULL);
        }
    }
    h->net_dl_ok = 1u;
    h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
    if (h->net_dl_auto_boot) {
        send_boot_sd(h, h->sd_inst_first_clus);
        return;
    }
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
    h->ctrl_dirty = 1u;
    h->theme_sent = 0u;
    h->theme_send_step = 0u;
    sfx_ok(h);
    ui_statusf(h, "SAVED %.12s TO SD", saved_name);
    /* Rescan SD so new/updated ROM appears immediately with OK badge */
    h->rom_count = 0u;
    h->sel_idx = 0u;
    h->scroll_top = 0u;
#ifdef BL6_COMPACT_ROMS
    h->sd_page_start = 0u;
    h->sd_page_select_end = 0u;
#endif
    start_sd_init(h);
}

static void net_sd_free_old_step(UnBoot6Host *h)
{
    uint32_t eof_min = fat_eof_min(h);
    if (h->sd_inst_old_clus < 2u || h->sd_inst_old_clus >= eof_min ||
        h->sd_inst_old_clus == h->sd_inst_first_clus) {
        h->sd_inst_old_clus = 0u;
        net_sd_finish_commit(h);
        return;
    }
    uint32_t fsec = fat_sec_of(h, h->sd_inst_old_clus);
    if (fsec >= h->fat_sz_sectors) {
        h->sd_inst_old_clus = 0u;
        net_sd_finish_commit(h);
        return;
    }
    if (!h->sd_inst_fat_loaded || h->sd_inst_fat_sec != fsec) {
        net_sd_read_fat_sec(h, fsec, SD_FAT_OP_FREE_OLD);
        return;
    }
    uint32_t epc = fat_ent_per_sec(h);
    uint32_t steps = 0u;
    while (h->sd_inst_old_clus >= 2u && h->sd_inst_old_clus < eof_min &&
           fat_sec_of(h, h->sd_inst_old_clus) == fsec && steps++ < epc) {
        uint32_t cur = h->sd_inst_old_clus;
        uint32_t idx = fat_idx_of(h, cur);
        uint32_t nxt = fat_buf_get(h, idx);
        fat_buf_set(h, idx, 0u);
        h->sd_inst_fat_dirty = 1u;
        if (nxt == cur || nxt < 2u || nxt >= eof_min || nxt == h->sd_inst_first_clus) {
            h->sd_inst_old_clus = 0u;
            break;
        }
        h->sd_inst_old_clus = nxt;
    }
    if (h->sd_inst_fat_dirty) {
        net_sd_flush_fat(h, SD_FLUSH_FREE_OLD);
    } else {
        h->sd_inst_old_clus = 0u;
        net_sd_finish_commit(h);
    }
}

static void net_sd_write_data_in_cur_clus(UnBoot6Host *h)
{
    int got;
    if (h->sd_prefetch_len > 0u && h->sd_prefetch_buf) {
        memcpy(h->sec_u.net_dl_buf, h->sd_prefetch_buf, 512u);
        got = (int)h->sd_prefetch_len;
        h->sd_prefetch_len = 0u;
    } else if (h->sd_prefetch_err) {
        h->sd_prefetch_err = 0u;
        got = -1;
    } else {
        got = net_dl_fetch_block(h);
    }
    if (got <= 0) {
        if (h->sd_inst_burst_left > 0u) {
            /* AVR is inside CMD25 op_sd_write waiting for next block: send one
             * bad-CRC block so AVR cleanly executes SD_Write_Multi_Stop (0xFD)
             * and replies [0xB6][0xFE] before we abort back to UI! */
            h->sd_inst_burst_abort = 1u;
            h->sd_inst_burst_left = 0u;
            h->phase = BL6_PHASE_NET_SD_WRITE_DATA;
            net_sd_send_burst_next(h, h->sec_u.net_dl_buf, true);
            return;
        }
        net_dl_abort(h, "NET SD DOWNLOAD FAILED");
        return;
    }
    h->net_dl_crc = un_boot6_crc32_update(h->net_dl_crc, h->sec_u.net_dl_buf, (size_t)got);
    h->net_dl_offset += (uint32_t)got;

    uint32_t lba = h->sd_inst_run_lba;
    h->sd_inst_last_lba = lba;
    h->sd_inst_run_lba++;
    if (h->sd_inst_run_rem > 0u) {
        h->sd_inst_run_rem--;
    }
    h->sd_write_retries = 0u;
    h->phase = BL6_PHASE_NET_SD_WRITE_DATA;

    if (h->sd_inst_burst_left > 0u) {
        /* Continuation block inside an already-open CMD25 OP_SD_WRITE burst:
         * do NOT send OP_MEM_WRITE (progress bar) mid-burst! */
        net_sd_send_burst_next(h, h->sec_u.net_dl_buf, false);
    } else {
        /* Starting a new OP_SD_WRITE burst (AVR is in rpc_cmd_loop -> progress update OK!) */
        uint16_t run_avail = (uint16_t)(h->sd_inst_run_rem + 1u);
        uint8_t max_burst = (h->avr_flags & BL6_FLAG_FAST_SD)
                                ? ((h->net_dl_total >= 131072u) ? 128u : 32u)
                                : 1u;
        uint8_t burst_cnt = (run_avail > (uint16_t)max_burst) ? max_burst : (uint8_t)run_avail;
        h->sd_inst_burst_left = burst_cnt;
        h->sd_inst_burst_abort = 0u;
        update_prog_ui(h, h->net_dl_offset, h->net_dl_total);
        net_sd_send_sector_hdr(h, lba, burst_cnt, h->sec_u.net_dl_buf);
    }

    /* Overlap TCP/TLS/LZ4 fetch of sector N+1 while AVR writes sector N to SD!
     * Keep h->sec_u.net_dl_buf intact for sector N retries on SD error. */
    if (h->sd_prefetch_buf && h->sd_prefetch_len == 0u && !h->sd_prefetch_err &&
        h->net_dl_offset < h->net_dl_total && h->sd_inst_run_rem > 0u) {
        int pg = net_dl_fetch_block_into(h, h->sd_prefetch_buf);
        if (pg > 0) {
            h->sd_prefetch_len = (uint16_t)pg;
        } else {
            h->sd_prefetch_err = 1u;
        }
    }
}

static void net_sd_alloc_from_loaded_fat(UnBoot6Host *h)
{
    uint32_t epc = fat_ent_per_sec(h);
    uint32_t start = (uint32_t)h->sd_inst_fat_scan_ent;
    if (h->sd_inst_fat_sec == 0u && start < 2u) {
        start = 2u;
    }
    uint32_t rem_bytes = (h->net_dl_total > h->net_dl_offset)
                             ? (h->net_dl_total - h->net_dl_offset) : 0u;
    uint32_t rem_secs = (rem_bytes + 511u) / 512u;
    if (rem_secs == 0u) rem_secs = 1u;
    uint32_t spc = h->sec_per_clus ? (uint32_t)h->sec_per_clus : 1u;
    uint32_t need_clus = (rem_secs + spc - 1u) / spc;
    uint32_t max_clus = (h->avr_flags & BL6_FLAG_FAST_SD) ? need_clus : 1u;

    for (uint32_t idx = start; idx < epc; ++idx) {
        if (fat_buf_get(h, idx) == 0u) {
            uint32_t clus = h->sd_inst_fat_sec * epc + idx;
            uint32_t run_clus = 1u;
            while (run_clus < max_clus && (idx + run_clus) < epc &&
                   ((run_clus + 1u) * spc) <= 32768u &&
                   fat_buf_get(h, idx + run_clus) == 0u) {
                run_clus++;
            }
            for (uint32_t k = 0u; k + 1u < run_clus; ++k) {
                fat_buf_set(h, idx + k, clus + k + 1u);
            }
            uint32_t end_clus = clus + run_clus - 1u;
            fat_buf_set(h, idx + run_clus - 1u, fat_eof_val(h));
            h->sd_inst_fat_scan_ent = (uint16_t)(idx + run_clus);
            h->sd_inst_fat_dirty = 1u;

            uint32_t run_secs = run_clus * spc;
            if (run_secs > rem_secs) run_secs = rem_secs;
            h->sd_inst_run_lba = cluster_to_lba(h, clus);
            h->sd_inst_run_rem = (uint16_t)run_secs;
            h->sd_inst_run_end_clus = end_clus;
            h->sd_inst_burst_left = 0u;
            h->sd_inst_burst_abort = 0u;

            if (h->sd_inst_first_clus == 0u) {
                h->sd_inst_first_clus = clus;
            }
            if (h->sd_inst_prev_clus != 0u) {
                if (fat_sec_of(h, h->sd_inst_prev_clus) == h->sd_inst_fat_sec) {
                    fat_buf_set(h, fat_idx_of(h, h->sd_inst_prev_clus), clus);
                    h->sd_inst_cur_clus = clus;
                    h->sd_inst_prev_clus = end_clus;
                    h->sd_inst_sec_in_clus = 0u;
                    net_sd_write_data_in_cur_clus(h);
                    return;
                }
                /* Cross-FAT-sector link: flush new run first, then patch prev's FAT sector */
                h->sd_inst_cur_clus = clus;
                net_sd_flush_fat(h, SD_FLUSH_LINK_PREV);
                return;
            }
            h->sd_inst_cur_clus = clus;
            h->sd_inst_prev_clus = end_clus;
            h->sd_inst_sec_in_clus = 0u;
            net_sd_write_data_in_cur_clus(h);
            return;
        }
    }
    /* No free entry left in this FAT sector -> flush if dirty and advance to next FAT sector */
    h->sd_inst_fat_scan_ent = 0u;
    if (h->sd_inst_fat_dirty) {
        net_sd_flush_fat(h, SD_FLUSH_NEXT_SCAN);
        return;
    }
    h->sd_inst_fat_scan_sec++;
    if (h->sd_inst_fat_scan_sec >= h->fat_sz_sectors) {
        net_dl_abort(h, "NO FREE SD CLUSTERS");
        return;
    }
    net_sd_read_fat_sec(h, h->sd_inst_fat_scan_sec, SD_FAT_OP_FIND_NEXT);
}

static void net_sd_need_next_cluster(UnBoot6Host *h)
{
    if (h->sd_inst_fat_loaded && h->sd_inst_fat_sec == h->sd_inst_fat_scan_sec) {
        net_sd_alloc_from_loaded_fat(h);
    } else if (h->sd_inst_fat_dirty) {
        net_sd_flush_fat(h, SD_FLUSH_LOAD_SCAN);
    } else {
        if (h->sd_inst_fat_scan_sec >= h->fat_sz_sectors) {
            net_dl_abort(h, "NO FREE SD CLUSTERS");
            return;
        }
        net_sd_read_fat_sec(h, h->sd_inst_fat_scan_sec, SD_FAT_OP_FIND_NEXT);
    }
}

static void net_sd_write_next_data_sector(UnBoot6Host *h)
{
    if (h->sd_inst_burst_left > 0u) {
        net_sd_write_data_in_cur_clus(h);
        return;
    }
    if (h->net_dl_offset >= h->net_dl_total) {
        uint32_t final_crc = h->net_dl_crc ^ 0xFFFFFFFFu;
        uint32_t expect_crc = h->lan_dl_active ? h->lan_crc32 : online_full_crc32(&h->online[h->net_dl_idx]);
        if (expect_crc != 0u && final_crc != expect_crc) {
            net_dl_abort(h, "SD DL CRC32 MISMATCH");
            return;
        }
        if (h->sd_inst_fat_dirty) {
            net_sd_flush_fat(h, SD_FLUSH_TO_DIR);
            return;
        }
        net_sd_start_dir_read(h);
        return;
    }
    if (h->sd_inst_cur_clus == 0u || h->sd_inst_run_rem == 0u) {
        net_sd_need_next_cluster(h);
        return;
    }
    net_sd_write_data_in_cur_clus(h);
}

static void net_sd_init_writer_state(UnBoot6Host *h, uint8_t existing_rom_idx)
{
    /* Crash-safe atomic overwrite: always allocate fresh free clusters, commit
     * the root directory entry only after all data + CRC32 pass, then free the
     * replaced file's old cluster chain so mid-transfer aborts never corrupt SD! */
    h->sd_inst_first_clus = 0u;
    h->sd_inst_cur_clus = 0u;
    h->sd_inst_prev_clus = 0u;
    h->sd_inst_old_clus = 0u;
    h->sd_inst_run_lba = 0u;
    h->sd_inst_run_end_clus = 0u;
    h->sd_inst_run_rem = 0u;
    h->sd_inst_burst_left = 0u;
    h->sd_inst_burst_abort = 0u;
    h->sd_inst_fat_sec = 0u;
    h->sd_inst_fat_scan_sec = 0u;
    h->sd_inst_fat_scan_ent = 2u;
    h->sd_inst_sec_in_clus = 0u;
    h->sd_inst_fat_loaded = 0u;
    h->sd_inst_fat_dirty = 0u;
    h->sd_inst_fat_copy = 0u;
    h->sd_inst_fat_op = SD_FAT_OP_FIND_NEXT;
    h->sd_inst_fat_after = SD_FLUSH_WRITE_DATA;
    h->sd_write_retries = 0u;
    h->sd_read_retries = 0u;
    h->sd_retry_total = 0u;
    h->sd_prefetch_len = 0u;
    h->sd_prefetch_err = 0u;
    if (!h->sd_prefetch_buf) {
        h->sd_prefetch_buf = (uint8_t *)malloc(512u);
    }
    h->icon_loaded_idx = 0xFFu;
    h->sd_inst_free_lba = 0u;
    h->sd_inst_free_slot = 0xFFu;
#if !defined(__XTENSA__) && !defined(BL6_COMPACT_ROMS)
    if (existing_rom_idx != 0xFFu && existing_rom_idx < h->rom_count &&
        h->roms[existing_rom_idx].cluster >= 2u) {
        h->sd_inst_old_clus = h->roms[existing_rom_idx].cluster;
        h->sd_inst_dir_lba = h->roms[existing_rom_idx].dir_lba;
        h->sd_inst_dir_slot = h->roms[existing_rom_idx].dir_slot;
    } else
#else
    (void)existing_rom_idx;
#endif
    {
        h->sd_inst_dir_clus = h->is_fat32 ? h->root_clus : 0u;
        h->sd_inst_dir_sec_idx = 0u;
        h->sd_inst_dir_lba = h->is_fat32 ? cluster_to_lba(h, h->root_clus) : h->root_lba;
        h->sd_inst_dir_slot = 0xFFu;
    }
}

static void build_rom_cache_tag(const UnBoot6OnlineEntry *oe, uint8_t tag[8])
{
    memset(tag, 0, 8u);
    tag[0] = 'R';
    tag[1] = 'M';
    const char *src = oe->id[0] ? oe->id : oe->filename;
    for (uint8_t i = 0u; i < 6u && src[i] != '\0'; ++i) {
        tag[2u + i] = (uint8_t)src[i];
    }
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
    /* Auto-route >60K (extra-data) ROMs to Save-to-SD + Auto-Boot when SD card is ready */
    if (!to_sd && auto_boot && oe->size > 512u + (uint32_t)BL6_MAX_FLASH_PAGES * 256u &&
        h->sd_ok && h->sec_per_clus != 0u && h->fat_sz_sectors != 0u) {
        to_sd = true;
    }
    if (to_sd && (!h->sd_ok || h->sec_per_clus == 0u || h->fat_sz_sectors == 0u)) {
        ui_statusf(h, "INSERT SD CARD TO SAVE");
        return false;
    }
    h->status_msg[0] = '\0';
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
    h->net_dl_from_cache = 0u;
    h->net_dl_cache_wr = 0u;
    h->net_t5_win_active = 0u;
    h->net_t5_win_end = 0u;
    h->flash_written = 0u;
    h->flash_unchanged = 0u;
    h->flash_retries = 0u;

    if (!to_sd) {
        uint32_t full_crc = online_full_crc32(oe);
        if (full_crc != 0u && h->io.cache_lookup && h->io.cache_read) {
            uint8_t tag[8];
            build_rom_cache_tag(oe, tag);
            if (h->io.cache_lookup(h->io.ctx, tag, full_crc, oe->size)) {
                h->net_dl_from_cache = 1u;
            } else if (h->io.cache_begin && h->io.cache_write && h->io.cache_commit &&
                       h->io.cache_begin(h->io.ctx, tag, oe->size)) {
                h->net_dl_cache_wr = 1u;
            }
        }
        h->phase = BL6_PHASE_NET_FLASH;
    } else {
        net_sd_init_writer_state(h, oe->local_idx);
        h->phase = BL6_PHASE_NET_SD_FAT_READ;
    }
    return true;
}

static bool start_lan_push(UnBoot6Host *h, const UnBoot6LanReq *req)
{
    if (!h || !req || req->size == 0u || !h->io.lan_read) {
        if (h && h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, false, 0u, 0u, "bad req");
        }
        return false;
    }
    if (req->is_bl_update) {
        if (!h->spiram_ok || req->size != 4096u) {
            if (h->io.lan_finish) {
                h->io.lan_finish(h->io.ctx, false, 0u, 0u, !h->spiram_ok ? "no spiram" : "need 4096B");
            }
            return false;
        }
        h->lan_dl_active = 1u;
        h->lan_crc32 = req->crc32;
        h->lan_filename[0] = '\0';
        h->net_dl_to_sd = 0u;
        h->net_dl_auto_boot = req->no_boot ? 0u : 1u;
        h->net_dl_offset = 0u;
        h->net_dl_total = 4096u;
        h->net_dl_crc = 0xFFFFFFFFu;
        h->net_dl_ok = 0u;
        h->net_dl_err = 0u;
        h->phase = BL6_PHASE_BJMB_STAGE;
        enter_blank_prog_frame(h);
        return true;
    }
    bool to_sd = (req->save_name[0] != '\0');
    if (to_sd && (!h->sd_ok || h->sec_per_clus == 0u || h->fat_sz_sectors == 0u)) {
        if (h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, false, 0u, 0u, "no sd");
        }
        return false;
    }
    if (!to_sd && req->no_boot) {
        if (h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, false, 0u, 0u, "need ?f=NAME");
        }
        return false;
    }
    if (!to_sd && req->size > 512u + (uint32_t)BL6_MAX_FLASH_PAGES * 256u) {
        if (h->io.lan_finish) {
            h->io.lan_finish(h->io.ctx, false, 0u, 0u, ">60k use ?f=");
        }
        return false;
    }
    h->lan_dl_active = 1u;
    h->lan_crc32 = req->crc32;
    str_copy(h->lan_filename, sizeof(h->lan_filename), req->save_name);
    h->net_dl_idx = 0u;
    h->net_dl_to_sd = to_sd ? 1u : 0u;
    h->net_dl_auto_boot = req->no_boot ? 0u : 1u;
    h->net_dl_offset = 0u;
    h->net_dl_total = req->size;
    h->net_dl_crc = 0xFFFFFFFFu;
    h->net_dl_prog_size = 0u;
    h->net_dl_page_half = 0u;
    h->net_dl_ok = 0u;
    h->net_dl_err = 0u;
    h->net_t5_win_active = 0u;
    h->net_t5_win_end = 0u;
    h->flash_written = 0u;
    h->flash_unchanged = 0u;
    h->flash_retries = 0u;

    if (!to_sd) {
        h->phase = BL6_PHASE_NET_FLASH;
        enter_blank_prog_frame(h);
        return true;
    }

    uint8_t existing = 0xFFu;
#if !defined(__XTENSA__) && !defined(BL6_COMPACT_ROMS)
    if (h->dir_depth == 0u) {
        for (uint8_t i = 0u; i < h->rom_count; ++i) {
            char ftmp[13];
            if (!rom_is_dir(&h->roms[i]) && strcasecmp_ascii(rom_get_filename(&h->roms[i], ftmp), h->lan_filename) == 0) {
                existing = i;
                break;
            }
        }
    }
#endif
    net_sd_init_writer_state(h, existing);
    h->phase = BL6_PHASE_NET_SD_FAT_READ;
    enter_blank_prog_frame(h);
    return true;
}

/* =========================================================================
 * UNOSFS (U:/) Container .UZE Direct Flasher (0 ESP8266 Flash Writes)
 * Supports both SD:/UNOSFS.IMG (offset 0) and SD:/UNOS.UZE UNPK save region.
 * ========================================================================= */
static void unfs_abort(UnBoot6Host *h, const char *reason)
{
    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
    h->theme_sent = 0u;
    h->phase = BL6_PHASE_UI;
    ui_statusf(h, "%.44s", reason ? reason : "U:/ BOOT ERROR");
    ui_commit_frame(h);
}

static void unfs_seek_step(UnBoot6Host *h)
{
    if (h->sec_per_clus == 0u || h->unfs_cur_clus < 2u) {
        unfs_abort(h, "U:/ BAD FAT GEOMETRY");
        return;
    }
    if (h->unfs_skip_secs >= (uint16_t)h->sec_per_clus) {
        h->unfs_skip_secs = (uint16_t)(h->unfs_skip_secs - (uint16_t)h->sec_per_clus);
        h->phase = BL6_PHASE_UNFS_SEEK_FAT;
        send_sd_read(h, fat_lba_of(h, h->unfs_cur_clus));
        return;
    }
    h->unfs_sec_in_clus = h->unfs_skip_secs;
    h->unfs_skip_secs = 0u;
    h->phase = (UnBoot6Phase)h->unfs_next_phase;
    send_sd_read(h, cluster_to_lba(h, h->unfs_cur_clus) + (uint32_t)h->unfs_sec_in_clus);
}

static void unfs_seek_start(UnBoot6Host *h, uint32_t start_clus, uint16_t skip_secs, uint8_t next_phase)
{
    h->unfs_cur_clus = start_clus;
    h->unfs_sec_in_clus = 0u;
    h->unfs_skip_secs = skip_secs;
    h->unfs_next_phase = next_phase;
    unfs_seek_step(h);
}

static void unfs_read_next_sector(UnBoot6Host *h, uint8_t next_phase)
{
    h->unfs_sec_in_clus++;
    h->unfs_next_phase = next_phase;
    if (h->unfs_sec_in_clus < (uint16_t)h->sec_per_clus) {
        h->phase = (UnBoot6Phase)next_phase;
        send_sd_read(h, cluster_to_lba(h, h->unfs_cur_clus) + (uint32_t)h->unfs_sec_in_clus);
        return;
    }
    h->unfs_skip_secs = 0u;
    h->phase = BL6_PHASE_UNFS_SEEK_FAT;
    send_sd_read(h, fat_lba_of(h, h->unfs_cur_clus));
}

static void unfs_flash_send_half(UnBoot6Host *h)
{
    if (h->flash_cur_page >= h->flash_total_pages || h->flash_cur_page >= BL6_MAX_FLASH_PAGES) {
#ifndef __XTENSA__
        update_flash_bar_vram(h, 64u);
#endif
        h->ui_ctrl[BL6_CTRL_PROGRESS_PX] = 228u;
        send_mem_write(h, BL6_ADDR_UI_CTRL, h->ui_ctrl, sizeof(h->ui_ctrl));
        send_boot_app(h);
        return;
    }
    const uint8_t *page_ptr = h->sec_u.net_dl_buf + (size_t)h->unfs_page_half * 256u;
    uint16_t crc = un_boot6_crc16(0u, page_ptr, 256u);
    update_prog_ui(h, (uint32_t)h->flash_cur_page, (uint32_t)h->flash_total_pages);
    send_flash_page_pkt(h, (uint8_t)h->flash_cur_page, page_ptr, crc);
}

static bool unfs_start_boot(UnBoot6Host *h, const char *name)
{
    if (!h->sd_ok || !name || !name[0]) {
        return false;
    }
    str_copy(h->unfs_target, sizeof(h->unfs_target), name);
    if (h->unfs_img_cluster >= 2u) {
        h->unfs_cont_clus = h->unfs_img_cluster;
        h->unfs_base_sec = 0u;
        h->unfs_super_sec = 0u;
        unfs_seek_start(h, h->unfs_cont_clus, 0u, BL6_PHASE_UNFS_SUPER);
        return true;
    }
    for (uint8_t i = 0u; i < h->rom_count; ++i) {
        char ftmp[13];
        if (!rom_is_dir(&h->roms[i]) &&
            strcasecmp_ascii(rom_get_filename(&h->roms[i], ftmp), "UNOS.UZE") == 0 &&
            h->roms[i].cluster >= 2u) {
            h->unfs_cont_clus = h->roms[i].cluster;
            unfs_seek_start(h, h->unfs_cont_clus, 121u, BL6_PHASE_UNFS_UNPK);
            return true;
        }
    }
    ui_statusf(h, "NO UNOSFS ON SD");
    return false;
}

/* Dispatch RAM-only AT+UNBOOT target (SD ROM, Online catalog ROM/ID, or "@U:/NAME.UZE").
 * Returns true if an async boot/flash RPC was started. */
static bool start_pending_boot_target(UnBoot6Host *h, const char *target)
{
    if (!target || !target[0]) {
        return false;
    }
    /* 1. UNOSFS container launch: "@U:/<NAME.UZE>" */
    if (target[0] == '@' && (target[1] == 'U' || target[1] == 'u') &&
        target[2] == ':' && target[3] == '/') {
        return unfs_start_boot(h, target + 4);
    }
    /* 2. Exact match on SD root .UZE filename */
    if (h->sd_ok && h->dir_depth == 0u) {
        for (uint8_t i = 0u; i < h->rom_count; ++i) {
            char ftmp[13];
            if (!rom_is_dir(&h->roms[i]) &&
                strcasecmp_ascii(rom_get_filename(&h->roms[i], ftmp), target) == 0 &&
                h->roms[i].cluster >= 2u) {
                send_boot_sd(h, h->roms[i].cluster);
                return true;
            }
        }
    }
    /* 3. Online catalog match by filename or 8-byte Room ROM ID */
    if (!h->online_synced && !h->t5_catalog_active &&
        (h->io.http_get_range || (h->io.tunnel5_send && h->io.tunnel5_recv))) {
        (void)un_boot6_sync_online(h);
    }
    if (h->online && h->online_count > 0u) {
        for (uint8_t i = 0u; i < h->online_count; ++i) {
            const UnBoot6OnlineEntry *oe = &h->online[i];
            if (strcasecmp_ascii(oe->filename, target) == 0 ||
                (oe->id[0] && strcasecmp_ascii(oe->id, target) == 0)) {
                if (oe->local_idx != 0xFFu && oe->local_idx < h->rom_count &&
                    h->roms[oe->local_idx].cluster >= 2u &&
                    (!h->auto_update || !oe->update_avail)) {
                    send_boot_sd(h, h->roms[oe->local_idx].cluster);
                    return true;
                }
                if (un_boot6_start_online_download(h, i, false, true)) {
                    enter_blank_prog_frame(h);
                    return true;
                }
                break;
            }
        }
    }
    ui_statusf(h, "BOOT NOT FOUND: %.16s", target);
    return false;
}

static void open_settings(UnBoot6Host *h)
{
    if (h->view_mode != BL6_VIEW_SETTINGS && h->view_mode != BL6_VIEW_COLORS &&
        h->view_mode != BL6_VIEW_DIAG && h->view_mode != BL6_VIEW_WIFI) {
        h->prev_view_mode = h->view_mode;
        h->view_mode = BL6_VIEW_SETTINGS;
        if (!h->sys_info_valid) {
            refresh_sys_info(h, false);
        }
        sfx_move(h);
    }
}

static void close_settings(UnBoot6Host *h)
{
    if (h->view_mode == BL6_VIEW_SETTINGS || h->view_mode == BL6_VIEW_COLORS ||
        h->view_mode == BL6_VIEW_DIAG || h->view_mode == BL6_VIEW_WIFI) {
        h->view_mode = h->prev_view_mode;
        sfx_move(h);
    }
}

static void adjust_custom_color(UnBoot6Host *h, uint8_t chan, int delta)
{
    uint8_t *target = (chan < 3u) ? &h->custom_fg
                      : (chan < 6u) ? &h->custom_bg
                                    : &h->custom_accent;
    uint8_t sub = (uint8_t)(chan % 3u);
    uint8_t shift = (sub == 0u) ? 0u : (sub == 1u ? 3u : 6u);
    uint8_t mask = (sub == 2u) ? 0x03u : 0x07u;
    int v = (int)((*target >> shift) & mask) + delta;
    if (v < 0) v = (int)mask;
    if (v > (int)mask) v = 0;
    *target = (uint8_t)((*target & (uint8_t)~(mask << shift)) | ((uint8_t)v << shift));
    apply_theme(h, BL6_THEME_CUSTOM);
    prefs_save(h);
    sfx_move(h);
}

static bool enter_sd_dir(UnBoot6Host *h, const UnBoot6RomEntry *dir)
{
    if (!h->sd_ok || !dir || !rom_is_dir(dir)) {
        return false;
    }
    if (rom_is_parent_dir(dir)) {
        if (h->dir_depth > 0u) {
            h->dir_depth--;
            h->cur_dir_clus = h->dir_stack[h->dir_depth];
            if (h->dir_depth == 0u) {
                h->cur_dir_name[0] = '\0';
            }
        } else {
            h->cur_dir_clus = h->is_fat32 ? h->root_clus : 0u;
            h->cur_dir_name[0] = '\0';
        }
    } else {
        char ftmp[13];
        if (h->dir_depth < BL6_MAX_DIR_DEPTH) {
            h->dir_stack[h->dir_depth++] = h->cur_dir_clus;
        }
        h->cur_dir_clus = dir->cluster;
        str_copy(h->cur_dir_name, sizeof(h->cur_dir_name), rom_get_filename(dir, ftmp));
    }
    h->sd_filter = BL6_FILTER_ALL;
#ifdef BL6_COMPACT_ROMS
    h->sd_page_start = 0u;
    h->sd_page_select_end = 0u;
#endif
    sfx_move(h);
    start_dir_scan(h);
    return true;
}

static void __attribute__((noinline)) open_wifi_setup(UnBoot6Host *h)
{
    refresh_sys_info(h, false);
    if (!h->wifi_ssid[0] && h->sys_info.ssid[0]) str_copy(h->wifi_ssid, sizeof(h->wifi_ssid), h->sys_info.ssid);
    h->wifi_field = 0u;
    h->view_mode = BL6_VIEW_WIFI;
}

static void sd_step_selection(UnBoot6Host *h, int delta) { step_list_sel(h, false, delta); }

/* Apply selected Settings item; returns true if an async RPC was started (caller returns). */
static bool activate_setting(UnBoot6Host *h, int dir)
{
    bool rpc = false;
    bool save = false;
    bool play = true;
    switch (h->settings_sel) {
    case 0u:
        h->boot_pref_val = (h->boot_pref_val == 1u || h->boot_pref_val == 0xFFu) ? 0u : 1u;
        h->boot_pref_dirty = 1u;
        h->ee_flags_op = 0u;
        send_eeprom_rw(h, 1u, BL6_EEPROM_BOOT_ADDR, h->boot_pref_val);
        rpc = true;
        break;
    case 1u:
        h->auto_update ^= 1u; save = true;
        ui_statusf(h, "AUTO-UPDATE: %s", h->auto_update ? "ON" : "OFF");
        break;
    case 2u: {
        if (h->theme_preset == BL6_THEME_DEFAULT && h->sd_theme_count > 1u) {
            int next_sd = (int)h->sd_theme_active + (dir < 0 ? -1 : 1);
            if (next_sd >= 0 && next_sd < (int)h->sd_theme_count && start_sd_theme_load(h, (uint8_t)next_sd)) {
                rpc = true;
                break;
            }
        }
        int cur = (int)h->theme_preset;
        for (int tries = 0; tries < (int)BL6_THEME_COUNT; ++tries) {
            cur = (cur + (dir < 0 ? (int)BL6_THEME_COUNT - 1 : 1)) % (int)BL6_THEME_COUNT;
            if (!h->sd_theme_found && cur == (int)BL6_THEME_BLUE) continue;
            break;
        }
        save = true;
        if (cur == (int)BL6_THEME_DEFAULT && h->sd_theme_found && h->sd_theme_count > 0u) {
            h->theme_preset = BL6_THEME_DEFAULT;
            if (start_sd_theme_load(h, h->sd_theme_active)) { rpc = true; break; }
        }
        apply_theme(h, (uint8_t)cur);
        ui_statusf(h, "THEME: %s", theme_preset_name(h));
        break;
    }
    case 3u:
        h->sfx_mode = (h->sfx_mode == BL6_SFX_MODE_OFF) ? BL6_SFX_MODE_SFX : BL6_SFX_MODE_OFF;
        h->sfx_enabled = (h->sfx_mode != BL6_SFX_MODE_OFF) ? 1u : 0u;
        if (!h->sfx_enabled) { h->audio_rem = 0u; play = false; }
        save = true;
        ui_statusf(h, "UI AUDIO: %s", sfx_mode_name(h->sfx_mode));
        break;
    case 4u:
        h->color_sel = 0u;
        h->view_mode = BL6_VIEW_COLORS;
        apply_theme(h, BL6_THEME_CUSTOM);
        save = true;
        break;
    case 5u:
        h->auto_flash_single ^= 1u; save = true;
        ui_statusf(h, "1-ROM AUTO-FLASH: %s", h->auto_flash_single ? "ON" : "OFF");
        break;
    case 6u:
        h->lan_push ^= 1u; save = true;
        if (h->lan_push && h->lan_ip[0]) {
            ui_statusf(h, "LAN PUSH ON: %.15s:%u", h->lan_ip, (unsigned)BL6_LAN_PUSH_PORT);
        } else {
            ui_statusf(h, "LAN PUSH: %s", h->lan_push ? "ON (:6060)" : "OFF");
        }
        break;
    case 7u:
    case 8u: {
        bool is_crc = (h->settings_sel == 8u);
        h->ee_flags ^= is_crc ? BL6_EEFLAG_NO_SD_CRC : BL6_EEFLAG_SAFE_DELAY;
        h->ee_flags_op = (is_crc && h->sd_ok) ? 2u : 1u;
        ui_statusf(h, is_crc ? "SD CRC: %s" : "SAFE DELAY: %s",
                   is_crc ? ((h->ee_flags & BL6_EEFLAG_NO_SD_CRC) ? "OFF (FAST 14MHZ)" : "ON")
                          : ((h->ee_flags & BL6_EEFLAG_SAFE_DELAY) ? "ON (4.25S)" : "OFF (INSTANT)"));
        send_eeprom_rw(h, 1u, BL6_EEPROM_FLAGS_ADDR, (uint8_t)(BL6_EEFLAG_MAGIC | (h->ee_flags & 0x0Fu)));
        rpc = true;
        break;
    }
    case 9u:
        h->status_msg[0] = '\0';
        (void)un_boot6_sync_online(h);
        if (!h->http_cat_pending) (void)sync_live_http(h, true);
        break;
    case 10u:
        h->return_ram_only = 0u;
        if (h->return_sticky && strcasecmp_ascii(h->return_rom, "UNOS.UZE") == 0) {
            h->return_sticky = 0u;
            h->return_rom[0] = '\0';
        } else {
            h->return_sticky = 1u;
            strcpy(h->return_rom, "UNOS.UZE");
        }
        ui_statusf(h, "BOOT SHELL: %s", h->return_sticky ? "UNOS.UZE" : "BL6 MENU");
        save = true;
        break;
    case 11u:
        h->hide_presence ^= 1u; save = true;
        ui_statusf(h, "PRESENCE: %s", h->hide_presence ? "HIDDEN" : "VISIBLE");
        break;
    case 12u:
        if (h->io.run_sys_action) {
            (void)h->io.run_sys_action(h->io.ctx, BL6_SYS_ACT_ROOM_TOGGLE, NULL, NULL,
                                       h->status_msg, sizeof(h->status_msg));
            refresh_sys_info(h, false);
        } else {
            ui_statusf(h, "ESP8266 ONLY");
        }
        break;
    case 13u:
        refresh_sys_info(h, true);
        h->view_mode = BL6_VIEW_DIAG;
        break;
    case 14u:
    default:
        open_wifi_setup(h);
        break;
    }
    if (save) prefs_save(h);
    if (play) sfx_ok(h);
    return rpc;
}

static char __attribute__((noinline)) ps2_scan_to_alnum(uint8_t scan)
{
    static const uint8_t k_sc[36] = {
        0x1Cu,0x32u,0x21u,0x23u,0x24u,0x2Bu,0x34u,0x33u,0x43u,0x3Bu,0x42u,0x4Bu,0x3Au,
        0x31u,0x44u,0x4Du,0x15u,0x2Du,0x1Bu,0x2Cu,0x3Cu,0x2Au,0x1Du,0x22u,0x35u,0x1Au,
        0x45u,0x16u,0x1Eu,0x26u,0x25u,0x2Eu,0x36u,0x3Du,0x3Eu,0x46u
    };
    for (uint8_t i = 0u; i < 36u; ++i) {
        if (k_sc[i] == scan) return (char)(i < 26u ? ('A' + (int)i) : ('0' + (int)i - 26));
    }
    return 0;
}

static char __attribute__((noinline)) ps2_scan_to_text(uint8_t scan, bool shift)
{
    char c = ps2_scan_to_alnum(scan);
    if (c >= 'A' && c <= 'Z') return shift ? c : (char)(c + 32);
    if (c >= '0' && c <= '9') {
        static const char k_sh_num[10] = ")!@#$%^&*(";
        return shift ? k_sh_num[c - '0'] : c;
    }
    static const uint8_t k_pun[12][3] = {
        {0x29u,' ',' '}, {0x4Eu,'-','_'}, {0x55u,'=','+'}, {0x49u,'.','>'},
        {0x41u,',','<'}, {0x4Au,'/','?'}, {0x4Cu,';',':'}, {0x52u,'\'','"'},
        {0x54u,'[','{'}, {0x5Bu,']','}'}, {0x5Du,'\\','|'}, {0u,0,0}
    };
    for (uint8_t i = 0u; k_pun[i][0]; ++i) {
        if (k_pun[i][0] == scan) return (char)k_pun[i][shift ? 2u : 1u];
    }
    return 0;
}

static bool __attribute__((noinline)) ps2_prefix_step(UnBoot6Host *h, uint8_t scan, uint8_t *up, uint8_t *ext)
{
    if (scan == 0x00u || scan == 0xFFu) return false;
    if (h->kb_pause > 0u) { h->kb_pause--; return false; }
    if (scan == 0xE1u) { h->kb_pause = 7u; return false; }
    if (scan == 0xE0u) { h->kb_ext = 1u; return false; }
    if (scan == 0xF0u) { h->kb_up = 1u; return false; }
    *up = h->kb_up;
    *ext = h->kb_ext;
    h->kb_up = 0u;
    h->kb_ext = 0u;
    return true;
}

static bool handle_wifi_kb_scan(UnBoot6Host *h, uint8_t scan)
{
    uint8_t up = 0u, ext = 0u;
    if (!ps2_prefix_step(h, scan, &up, &ext)) return false;
    if (!ext && (scan == 0x12u || scan == 0x59u)) {
        h->kb_shift = up ? 0u : 1u;
        return false;
    }
    if (up) return false;
    if (!ext && scan == 0x76u) { h->view_mode = BL6_VIEW_SETTINGS; sfx_move(h); return true; }
    if (!ext && scan == 0x0Du) { h->wifi_field = (uint8_t)((h->wifi_field + 1u) % 3u); sfx_move(h); return true; }
    if (scan == 0x5Au) {
        if (h->wifi_field < 2u) {
            h->wifi_field++;
            sfx_move(h);
        } else if (h->io.run_sys_action) {
            (void)h->io.run_sys_action(h->io.ctx, BL6_SYS_ACT_WIFI_JOIN,
                                       h->wifi_ssid, h->wifi_pass,
                                       h->status_msg, sizeof(h->status_msg));
            sfx_ok(h);
        }
        return true;
    }
    if (h->wifi_field < 2u && !ext) {
        char *buf = (h->wifi_field == 0u) ? h->wifi_ssid : h->wifi_pass;
        size_t cur = strlen(buf);
        if (scan == 0x66u) {
            if (cur > 0u) { buf[cur - 1u] = '\0'; sfx_move(h); return true; }
            return false;
        }
        char ch = ps2_scan_to_text(scan, h->kb_shift != 0u);
        if (ch != 0 && cur < 32u) {
            buf[cur] = ch;
            buf[cur + 1u] = '\0';
            sfx_move(h);
            return true;
        }
    }
    return false;
}

static void decode_ps2_keyboard(UnBoot6Host *h, uint8_t scan,
                                uint16_t *out_btns, char *out_jump, int *out_home_end)
{
    *out_btns = 0u;
    *out_jump = 0;
    *out_home_end = 0;
    uint8_t up = 0u, ext = 0u;
    if (!ps2_prefix_step(h, scan, &up, &ext) || up) return;
    if (ext) {
        if (scan == 0x6Cu) { *out_home_end = -1; return; }
        if (scan == 0x69u) { *out_home_end = 1; return; }
        static const uint8_t k_es[8] = { 0x75u,0x72u,0x6Bu,0x74u,0x7Du,0x7Au,0x5Au,0x4Au };
        static const uint16_t k_eb[8] = {
            BL6_BTN_UP, BL6_BTN_DOWN, BL6_BTN_LEFT, BL6_BTN_RIGHT,
            BL6_BTN_SL, BL6_BTN_SR, BL6_BTN_A, BL6_BTN_Y
        };
        for (uint8_t i = 0u; i < 8u; ++i) {
            if (k_es[i] == scan) { *out_btns = k_eb[i]; return; }
        }
        return;
    }
    static const uint8_t k_ns[16] = {
        0x5Au,0x29u, 0x76u,0x66u, 0x0Du,0x05u, 0x06u,0x09u,0x0Eu,
        0x04u,0x03u,0x4Au, 0x0Cu,0x7Cu,0x55u,0x79u
    };
    static const uint16_t k_nb[16] = {
        BL6_BTN_A,BL6_BTN_A, BL6_BTN_B,BL6_BTN_B, BL6_BTN_RIGHT,BL6_BTN_RIGHT,
        BL6_BTN_SELECT,BL6_BTN_SELECT,BL6_BTN_SELECT,
        BL6_BTN_Y,BL6_BTN_Y,BL6_BTN_Y, BL6_BTN_X,BL6_BTN_X,BL6_BTN_X,BL6_BTN_X
    };
    for (uint8_t i = 0u; i < 16u; ++i) {
        if (k_ns[i] == scan) { *out_btns = k_nb[i]; return; }
    }
    *out_jump = ps2_scan_to_alnum(scan);
}

static bool jump_list_to_char(UnBoot6Host *h, char ch)
{
    uint8_t mode = h->view_mode;
    uint8_t cnt = (mode == BL6_VIEW_LIVE) ? h->live_count
                  : (mode == BL6_VIEW_ONLINE ? h->online_count
                  : (mode == BL6_VIEW_SD ? sd_visible_count(h) : 0u));
    if (cnt == 0u) return false;
    uint8_t cur = (mode == BL6_VIEW_LIVE) ? h->live_sel_idx
                  : (mode == BL6_VIEW_ONLINE ? h->online_sel_idx : sd_visible_pos_of(h, h->sel_idx));
    for (uint8_t step = 1u; step <= cnt; ++step) {
        uint8_t pos = (uint8_t)((cur + step) % cnt);
        uint8_t idx = (mode == BL6_VIEW_SD) ? sd_nth_visible(h, pos) : pos;
        if (idx == 0xFFu) continue;
        char ntmp[13];
        char first = (mode == BL6_VIEW_LIVE) ? h->live[idx].name[0]
                     : (mode == BL6_VIEW_ONLINE
                        ? (h->online[idx].title[0] ? h->online[idx].title[0] : h->online[idx].filename[0])
                        : rom_display_name(h, &h->roms[idx], ntmp)[0]);
        if (first >= 'a' && first <= 'z') first = (char)(first - 32);
        if (first == ch) {
            if (mode == BL6_VIEW_LIVE) h->live_sel_idx = idx;
            else if (mode == BL6_VIEW_ONLINE) h->online_sel_idx = idx;
            else h->sel_idx = idx;
            h->status_msg[0] = '\0';
            sfx_move(h);
            return true;
        }
    }
    return false;
}

/* One-click join from [LIVE] view: boot local ROM (auto-updating if enabled) or stream from online catalog. */
static bool live_join_selected(UnBoot6Host *h)
{
    if (h->live_count == 0u || h->live_sel_idx >= h->live_count) {
        return false;
    }
    const UnBoot6LiveEntry *le = &h->live[h->live_sel_idx];
    if (!le->rom_id[0]) {
        ui_statusf(h, "PLAYER NOT IN A GAME");
        return false;
    }
    uint8_t oi = find_online_by_rom_id(h, le->rom_id);
    if (oi != 0xFFu) {
        const UnBoot6OnlineEntry *oe = &h->online[oi];
        if (oe->local_idx < h->rom_count) {
            const UnBoot6RomEntry *re = &h->roms[oe->local_idx];
            if (h->auto_update && rom_is_upd(re) &&
                un_boot6_start_online_download(h, oi, true, true)) {
                enter_blank_prog_frame(h);
                return true;
            }
            send_boot_sd(h, re->cluster);
            return true;
        }
        if (un_boot6_start_online_download(h, oi, false, true)) {
            enter_blank_prog_frame(h);
            return true;
        }
    }
    /* Fallback: match SD 8.3 stem directly against Room ROM ID */
    size_t rlen = strlen(le->rom_id);
    for (uint8_t i = 0u; i < h->rom_count; ++i) {
        const UnBoot6RomEntry *re = &h->roms[i];
        char ftmp[13];
        if (rom_is_dir(re)) continue;
        const char *rfn = rom_get_filename(re, ftmp);
        const char *dot = strchr(rfn, '.');
        size_t slen = dot ? (size_t)(dot - rfn) : strlen(rfn);
        if (slen == rlen && strncmp(rfn, le->rom_id, rlen) == 0) {
            send_boot_sd(h, re->cluster);
            return true;
        }
    }
    ui_statusf(h, "ROM %.8s NOT FOUND", le->rom_id);
    return false;
}

static void poll_sys_info_post_frame(UnBoot6Host *h)
{
    /* Run ~2 ms Wi-Fi/NTP/crash queries AFTER OP_END_FRAME (during AVR's
     * 11.7 ms Active Video) so TICK->first_rx VBlank latency stays <200 us. */
    if (!h->io.get_sys_info) {
        return;
    }
    if (!h->sys_info_valid || ++h->sys_poll_ticks >= 120u) {
        uint8_t prev_valid = h->sys_info_valid;
        uint8_t prev_min = h->sys_info.minute;
        uint8_t prev_bars = h->wifi_bars;
        uint8_t prev_tv = h->sys_info.time_valid;
        h->sys_poll_ticks = 0u;
        refresh_sys_info(h, false);
        if (h->sys_info_valid && (!prev_valid || h->sys_info.minute != prev_min ||
                                  h->wifi_bars != prev_bars ||
                                  h->sys_info.time_valid != prev_tv)) {
            ui_render(h);
        }
    }
}

static void switch_view_tab(UnBoot6Host *h, uint8_t target)
{
    h->view_mode = target;
    h->status_msg[0] = '\0';
    if (target == BL6_VIEW_SD && !h->sd_ok) {
        h->sd_retry_ticks = 59u;
    } else if (target == BL6_VIEW_ONLINE && !h->online_synced &&
        !h->t5_catalog_active && !h->http_cat_pending) {
        (void)un_boot6_sync_online(h);
    } else if (target == BL6_VIEW_LIVE && !h->live_synced && !h->http_live_pending) {
        (void)un_boot6_sync_live(h);
    }
    sfx_move(h);
}

static void cycle_sd_filter(UnBoot6Host *h)
{
#ifdef BL6_COMPACT_ROMS
    h->sd_filter = (uint8_t)((h->sd_filter + 1u) % 3u);
#else
    for (uint8_t step = 0u; step < BL6_FILTER_COUNT; ++step) {
        h->sd_filter = (uint8_t)((h->sd_filter + 1u) % BL6_FILTER_COUNT);
        if (h->sd_filter < BL6_FILTER_MOUSE || sd_visible_count(h) > 0u) {
            break;
        }
    }
#endif
    h->scroll_top = 0u;
    sd_ensure_valid_sel(h);
    sfx_move(h);
}

static void launch_sd_rom(UnBoot6Host *h, uint8_t idx)
{
    const UnBoot6RomEntry *re = &h->roms[idx];
    if (rom_is_dir(re)) {
        (void)enter_sd_dir(h, re);
        return;
    }
    uint8_t oidx = rom_find_online_idx(h, idx);
    if (h->auto_update && rom_is_upd(re) && oidx != 0xFFu &&
        un_boot6_start_online_download(h, oidx, true, true)) {
        enter_blank_prog_frame(h);
        return;
    }
    send_boot_sd(h, re->cluster);
}

static void __attribute__((noinline)) online_cycle_filter(UnBoot6Host *h, bool is_cat)
{
    if (is_cat) {
        h->online_cat_filter = (uint8_t)((h->online_cat_filter + 1u) % BL6_CAT_COUNT);
    } else {
        h->online_tier_filter = (uint8_t)((h->online_tier_filter + 1u) % BL6_TIER_COUNT);
    }
    h->online_scroll_top = 0u;
    online_ensure_valid_sel(h);
    sfx_move(h);
}

static bool __attribute__((noinline)) start_online_dl_frame(
    UnBoot6Host *h, uint8_t idx, bool to_sd, bool auto_boot)
{
    if (!to_sd && auto_boot && h->online && idx < h->online_count) {
        const UnBoot6OnlineEntry *oe = &h->online[idx];
        if (h->sd_ok && oe->local_idx < h->rom_count && !oe->update_avail) {
            const UnBoot6RomEntry *re = &h->roms[oe->local_idx];
            if (!rom_is_dir(re) && re->cluster >= 2u) {
                if (online_hdr_crc32(oe) != 0u && h->net_crc_idx <= idx) {
                    /* Verify local .UZE header CRC32 in 1 frame before deciding local boot vs update */
                    h->net_crc_check_idx = idx;
                    h->net_crc_boot_idx = idx;
                    h->phase = BL6_PHASE_NET_CRC_CHECK;
                    send_sd_read(h, cluster_to_lba(h, re->cluster));
                    return true;
                }
                send_boot_sd(h, re->cluster);
                return true;
            }
        }
    }
    if (!un_boot6_start_online_download(h, idx, to_sd, auto_boot)) return false;
    enter_blank_prog_frame(h);
    return true;
}

static bool __attribute__((noinline)) try_open_rom_info(UnBoot6Host *h, uint8_t row)
{
    bool in_list = (row >= 2u && row < 2u + BL6_LIST_VISIBLE_ROWS);
    bool in_det  = (row >= 18u && row <= 21u);
    if (!in_list && !in_det) return false;
    if (h->view_mode == BL6_VIEW_SD) {
        uint8_t idx = in_det ? (sd_visible_count(h) > 0u ? h->sel_idx : 0xFFu)
                             : sd_nth_visible(h, (uint8_t)(h->scroll_top + (row - 2u)));
        if (idx == 0xFFu || rom_is_dir(&h->roms[idx])) return false;
        h->sel_idx = idx;
    } else if (h->view_mode == BL6_VIEW_ONLINE) {
        uint8_t idx = in_det ? (online_visible_count(h) > 0u ? h->online_sel_idx : 0xFFu)
                             : online_nth_visible(h, (uint8_t)(h->online_scroll_top + (row - 2u)));
        if (idx == 0xFFu) return false;
        h->online_sel_idx = idx;
    } else {
        return false;
    }
    h->prev_view_mode = h->view_mode;
    h->view_mode = BL6_VIEW_ROM_INFO;
    sfx_move(h);
    return true;
}

static void handle_ui_input(UnBoot6Host *h)
{
    /* Clean edge detect across simultaneous P1 joypad <-> P2 Hyperkin mouse frames */
    uint16_t pressed = ((h->joy_cur ^ h->joy_prev) & BL6_MOUSE_SIG_BIT)
                           ? (uint16_t)(h->joy_cur & (uint16_t)(~BL6_MOUSE_SIG_BIT))
                           : (uint16_t)(h->joy_cur & (uint16_t)(~h->joy_prev));
    uint16_t kb_btns = 0u;
    char kb_jump = 0;
    int kb_home_end = 0;
    bool dirty = false;

    if (h->view_mode == BL6_VIEW_WIFI) {
        if (handle_wifi_kb_scan(h, h->kb_scan)) {
            dirty = true;
        }
    } else {
        decode_ps2_keyboard(h, h->kb_scan, &kb_btns, &kb_jump, &kb_home_end);
    }
    h->kb_scan = 0u;

    /* D-pad hold-to-repeat (~500 ms initial delay, ~100 ms repeat) for standard joypad;
     * wait until previous scroll finished painting (!vram_dirty) so rows never leave remnants. */
    if (!(h->joy_cur & BL6_MOUSE_SIG_BIT)) {
        uint16_t dir_mask = (uint16_t)(h->joy_cur & (BL6_BTN_UP | BL6_BTN_DOWN | BL6_BTN_LEFT | BL6_BTN_RIGHT));
        if (dir_mask != 0u && dir_mask == h->nav_hold_mask) {
            if (h->nav_hold_ticks < 255u) {
                h->nav_hold_ticks++;
            }
            if (!h->vram_dirty && h->nav_hold_ticks >= 30u && ((h->nav_hold_ticks - 30u) % 6u) == 0u) {
                /* Repeat UP/DOWN everywhere, and LEFT/RIGHT inside Custom Colors */
                uint16_t rep = (h->view_mode == BL6_VIEW_COLORS)
                                   ? dir_mask
                                   : (uint16_t)(dir_mask & (BL6_BTN_UP | BL6_BTN_DOWN));
                pressed |= rep;
            }
        } else {
            h->nav_hold_mask = dir_mask;
            h->nav_hold_ticks = 0u;
        }
    } else {
        /* Clear joypad hold state when Hyperkin mouse frame arrives so nav_hold_mask
         * never sticks non-zero (which would block idle SPI RAM metadata/pre-warm)! */
        h->nav_hold_mask = 0u;
        h->nav_hold_ticks = 0u;
    }

    /* SD card hot-plug / hot-swap auto-poll on [SD] (BL5 parity; works with mouse plugged in!) */
    bool mouse_moving = ((h->joy_cur & BL6_MOUSE_SIG_BIT) != 0u) && ((h->ext_cur & 0x7F7Fu) != 0u);
    if (h->view_mode == BL6_VIEW_SD && pressed == 0u && kb_btns == 0u && !mouse_moving) {
        if (!h->sd_ok) {
            if (++h->sd_retry_ticks >= 60u) {
                h->sd_retry_ticks = 0u;
                start_sd_init(h);
                return;
            }
        } else if (un_boot6_baud_rate(h->baud_cfg) >= 220000u &&
                   !h->http_cat_pending && !h->http_live_pending &&
                   ++h->sd_retry_ticks >= 120u) {
            /* BL5-style ~2 s idle card-presence check: detects removal or card swap (~4 ms) */
            h->sd_retry_ticks = 0u;
            h->phase = BL6_PHASE_SD_POLL;
            send_sd_read(h, 0u);
            return;
        }
    } else if (mouse_moving || pressed != 0u || kb_btns != 0u) {
        h->sd_retry_ticks = 0u;
    }

    /* Live players periodic auto-refresh (~250ms until first sync, then ~10s while viewing [LIVE] tab) */
    if (h->view_mode == BL6_VIEW_LIVE && h->io.http_get_range &&
        !h->http_live_pending && pressed == 0u && kb_btns == 0u) {
        uint16_t interval = h->live_synced ? 600u : 15u;
        if (++h->live_refresh_ticks >= interval) {
            h->live_refresh_ticks = 0u;
            if (sync_live_http(h, true)) {
                dirty = true;
            }
        }
    } else if (h->view_mode != BL6_VIEW_LIVE) {
        h->live_refresh_ticks = 0u;
    }

    /* Keyboard Home/End and A-Z/0-9 type-to-jump (works alongside mouse or joypad!) */
    if (kb_jump != 0 && jump_list_to_char(h, kb_jump)) {
        dirty = true;
    } else if (kb_home_end != 0) {
        bool moved = false;
        if (h->view_mode == BL6_VIEW_LIVE && h->live_count > 0u) {
            h->live_sel_idx = (kb_home_end < 0) ? 0u : (uint8_t)(h->live_count - 1u);
            moved = true;
        } else if (h->view_mode == BL6_VIEW_ONLINE && h->online_count > 0u) {
            h->online_sel_idx = (kb_home_end < 0) ? 0u : (uint8_t)(h->online_count - 1u);
            moved = true;
        } else if (h->view_mode == BL6_VIEW_SD) {
            uint8_t vcnt = sd_visible_count(h);
            uint8_t idx = (vcnt > 0u) ? sd_nth_visible(h, (kb_home_end < 0) ? 0u : (uint8_t)(vcnt - 1u)) : 0xFFu;
            if (idx != 0xFFu) { h->sel_idx = idx; moved = true; }
        }
        if (moved) { h->status_msg[0] = '\0'; sfx_move(h); dirty = true; }
    }

    /* SNES mouse handling when bit 15 is set */
    if (h->joy_cur & BL6_MOUSE_SIG_BIT) {
        h->mouse_absent_ticks = 0u;
        if (!h->mouse_active) {
            h->mouse_active = 1u;
            h->cur_dirty = BL6_CUR_DIRTY_FULL | BL6_CUR_DIRTY_MOVE;
            h->cur_send_part = 0u;
            dirty = true; /* Show mouse glyph in header once */
        }
        int dy_mag = (int)((h->ext_cur >> 8) & 0x7Fu);
        int dx_mag = (int)(h->ext_cur & 0x7Fu);
        int dy = (h->ext_cur & 0x8000u) ? -dy_mag : dy_mag;
        int dx = (h->ext_cur & 0x0080u) ? -dx_mag : dx_mag;
        if (dx != 0 || dy != 0) {
            h->mouse_x = (int16_t)(h->mouse_x + dx);
            h->mouse_y = (int16_t)(h->mouse_y + dy);
            if (h->mouse_x < 0) h->mouse_x = 0;
            if (h->mouse_x > 227) h->mouse_x = 227;
            if (h->mouse_y < 0) h->mouse_y = 0;
            if (h->mouse_y >= (int16_t)BL6_VISIBLE_LINES) h->mouse_y = (int16_t)BL6_VISIBLE_LINES - 1;
            /* Cancel any in-place HQ refine and jump straight to 60 Hz 1-frame motion */
            h->cur_dirty = BL6_CUR_DIRTY_FULL | BL6_CUR_DIRTY_MOVE;
            h->cur_send_part = 0u;
        }
        if (pressed & BL6_MOUSE_BTN_L) {
            uint8_t row = (uint8_t)(h->mouse_y / 8);
            uint8_t col = (uint8_t)(h->mouse_x / 6);
            if (row == 0u) {
                /* Click header bar tabs: [SD] (12..15), [NET] (16..20), [LIVE] (21..26), [SET] (27..31) */
                if (col >= 27u && col <= 31u) {
                    if (h->view_mode == BL6_VIEW_SETTINGS || h->view_mode == BL6_VIEW_COLORS ||
                        h->view_mode == BL6_VIEW_DIAG || h->view_mode == BL6_VIEW_WIFI) {
                        close_settings(h);
                    } else {
                        open_settings(h);
                    }
                } else if (col >= 21u && col <= 26u) {
                    switch_view_tab(h, BL6_VIEW_LIVE);
                } else if (col >= 16u && col <= 20u) {
                    switch_view_tab(h, BL6_VIEW_ONLINE);
                } else if (col >= 12u && col <= 15u) {
                    switch_view_tab(h, BL6_VIEW_SD);
                } else if (h->view_mode == BL6_VIEW_SETTINGS || h->view_mode == BL6_VIEW_COLORS) {
                    close_settings(h);
                } else {
                    uint8_t nxt = (h->view_mode == BL6_VIEW_SD) ? BL6_VIEW_ONLINE
                                  : (h->view_mode == BL6_VIEW_ONLINE ? BL6_VIEW_LIVE : BL6_VIEW_SD);
                    switch_view_tab(h, nxt);
                }
                dirty = true;
            } else if (h->view_mode == BL6_VIEW_ROM_INFO) {
                h->view_mode = h->prev_view_mode;
                sfx_move(h);
                dirty = true;
            } else if (h->view_mode == BL6_VIEW_COLORS) {
                if (row >= 4u && row <= 12u && col >= 2u && col <= 35u) {
                    h->color_sel = (uint8_t)(row - 4u);
                    adjust_custom_color(h, h->color_sel, (col < 18u) ? -1 : 1);
                    dirty = true;
                } else if (row == 13u && col >= 2u && col <= 35u) {
                    h->view_mode = BL6_VIEW_SETTINGS;
                    sfx_move(h);
                    dirty = true;
                }
            } else if (h->view_mode == BL6_VIEW_SETTINGS) {
                if (row >= 3u && row < 3u + BL6_SETTINGS_COUNT && col >= 2u && col <= 35u) {
                    uint8_t idx = (uint8_t)(row - 3u);
                    h->settings_sel = idx;
                    if (activate_setting(h, 1)) {
                        return;
                    }
                    dirty = true;
                }
            } else if (row >= 2u && row < 2u + BL6_LIST_VISIBLE_ROWS) {
                uint8_t sb_tot = (h->view_mode == BL6_VIEW_LIVE) ? h->live_count
                                 : (h->view_mode == BL6_VIEW_ONLINE ? online_visible_count(h) : sd_visible_count(h));
                if (col >= 36u && sb_tot > BL6_LIST_VISIBLE_ROWS) {
                    int npos;
                    uint8_t cur_pos = (h->view_mode == BL6_VIEW_LIVE) ? h->live_sel_idx
                                      : (h->view_mode == BL6_VIEW_ONLINE ? online_visible_pos_of(h, h->online_sel_idx)
                                                                         : sd_visible_pos_of(h, h->sel_idx));
                    if (row == 2u) {
                        npos = (int)cur_pos - 7;
                    } else if (row == (uint8_t)(2u + BL6_LIST_VISIBLE_ROWS - 1u)) {
                        npos = (int)cur_pos + 7;
                    } else {
                        npos = (int)(((unsigned)(row - 3u) * (unsigned)(sb_tot - 1u)) / (unsigned)(BL6_LIST_VISIBLE_ROWS - 3u));
                    }
                    if (npos < 0) npos = 0;
                    if (npos >= (int)sb_tot) npos = (int)sb_tot - 1;
                    if (h->view_mode == BL6_VIEW_LIVE) {
                        h->live_sel_idx = (uint8_t)npos;
                    } else if (h->view_mode == BL6_VIEW_ONLINE) {
                        uint8_t idx = online_nth_visible(h, (uint8_t)npos);
                        if (idx != 0xFFu) h->online_sel_idx = idx;
                    } else {
                        uint8_t idx = sd_nth_visible(h, (uint8_t)npos);
                        if (idx != 0xFFu) h->sel_idx = idx;
                    }
                    h->status_msg[0] = '\0';
                    sfx_move(h);
                    dirty = true;
                } else if (h->view_mode == BL6_VIEW_LIVE) {
                    uint8_t idx = (uint8_t)(h->live_scroll_top + (row - 2u));
                    if (idx < h->live_count) {
                        if (idx == h->live_sel_idx) {
                            if (live_join_selected(h)) {
                                return;
                            }
                            dirty = true;
                        } else {
                            h->live_sel_idx = idx;
                            h->status_msg[0] = '\0';
                            sfx_move(h);
                            dirty = true;
                        }
                    }
                } else if (h->view_mode == BL6_VIEW_ONLINE) {
                    uint8_t idx = online_nth_visible(h, (uint8_t)(h->online_scroll_top + (row - 2u)));
                    if (idx != 0xFFu) {
                        if (idx == h->online_sel_idx && start_online_dl_frame(h, idx, false, true)) {
                            return;
                        }
                        h->online_sel_idx = idx;
                        h->status_msg[0] = '\0';
                        sfx_move(h);
                        dirty = true;
                    }
                } else {
                    uint8_t idx = sd_nth_visible(h, (uint8_t)(h->scroll_top + (row - 2u)));
                    if (idx != 0xFFu) {
                        if (idx == h->sel_idx) {
                            launch_sd_rom(h, idx);
                            return;
                        }
                        h->sel_idx = idx;
                        h->status_msg[0] = '\0';
                        sfx_move(h);
                        dirty = true;
                    }
                }
            } else if (row >= 18u && row <= 21u) {
                if (try_open_rom_info(h, row)) {
                    dirty = true;
                }
            } else if (row == 22u) {
                /* Click controls hint bar */
                if (col >= 28u) {
                    open_settings(h);
                    dirty = true;
                } else if (h->view_mode == BL6_VIEW_LIVE) {
                    if (col >= 7u && col <= 17u) {
                        (void)un_boot6_sync_live(h);
                        sfx_ok(h);
                        dirty = true;
                    }
                } else if (h->view_mode == BL6_VIEW_ONLINE && h->online_count > 0u) {
                    if (col >= 7u && col < 15u) {
                        if (start_online_dl_frame(h, h->online_sel_idx, true, false)) return;
                    } else if (col >= 21u) {
                        (void)un_boot6_sync_online(h);
                        dirty = true;
                    }
                } else if (h->view_mode == BL6_VIEW_SD && col >= 13u && col < 21u) {
                    cycle_sd_filter(h);
                    dirty = true;
                }
            } else if (row == 17u && h->view_mode == BL6_VIEW_ONLINE && h->online_has_meta) {
                if (col >= 24u) {
                    online_cycle_filter(h, col >= 31u);
                    dirty = true;
                }
            } else if (row == 17u && h->view_mode == BL6_VIEW_SD && col >= 20u) {
                /* Click [ALL]/[FAV]/[UPD] badge in row 17 divider */
                cycle_sd_filter(h);
                dirty = true;
            }
        }
        if (pressed & BL6_MOUSE_BTN_R) {
            uint8_t row = (uint8_t)(h->mouse_y / 8);
            if (h->view_mode == BL6_VIEW_ROM_INFO) {
                h->view_mode = h->prev_view_mode;
                sfx_move(h);
                dirty = true;
            } else if (h->view_mode == BL6_VIEW_COLORS || h->view_mode == BL6_VIEW_DIAG ||
                       h->view_mode == BL6_VIEW_WIFI) {
                h->view_mode = BL6_VIEW_SETTINGS;
                sfx_move(h);
                dirty = true;
            } else if (h->view_mode == BL6_VIEW_SETTINGS) {
                close_settings(h);
                dirty = true;
            } else if (try_open_rom_info(h, row)) {
                dirty = true;
            } else {
                send_boot_app(h);
                return;
            }
        }
        /* Allow simultaneous P2 keyboard navigation alongside P1 SNES mouse */
        pressed = kb_btns;
    } else {
        /* Keep cursor active cleanly while P1 joypad is pressed alongside a P2 mouse
         * (AVR keeps BL6_FLAG_MOUSE set whenever P2 has a mouse attached). */
        if (!(h->avr_flags & BL6_FLAG_MOUSE)) {
            if (h->mouse_active && ++h->mouse_absent_ticks >= 3u) {
                h->mouse_active = 0u;
                h->mouse_absent_ticks = 0u;
                h->cur_dirty = 1u;
                h->ctrl_dirty = 1u;
                dirty = true;
            }
        } else {
            h->mouse_absent_ticks = 0u;
        }
        pressed |= kb_btns;
    }

    if (pressed != 0u && h->view_mode == BL6_VIEW_ROM_INFO) {
        if (pressed & (BL6_BTN_A | BL6_BTN_START)) {
            uint8_t pv = h->prev_view_mode;
            h->view_mode = pv;
            if (pv == BL6_VIEW_ONLINE && online_visible_count(h) > 0u) {
                if (start_online_dl_frame(h, h->online_sel_idx, false, true)) return;
            } else if (pv == BL6_VIEW_SD && sd_visible_count(h) > 0u) {
                launch_sd_rom(h, h->sel_idx);
                return;
            }
            dirty = true;
        } else {
            h->view_mode = h->prev_view_mode;
            sfx_move(h);
            dirty = true;
        }
    } else if (pressed != 0u && h->view_mode == BL6_VIEW_DIAG) {
        if (pressed & (BL6_BTN_A | BL6_BTN_START)) {
            if (h->io.run_sys_action) {
                (void)h->io.run_sys_action(h->io.ctx, BL6_SYS_ACT_LINK_TEST, NULL, NULL,
                                           h->status_msg, sizeof(h->status_msg));
            } else {
                ui_statusf(h, "ESP8266 ONLY");
            }
            sfx_ok(h);
            dirty = true;
        } else if (pressed & BL6_BTN_X) {
            if (h->io.run_sys_action) {
                (void)h->io.run_sys_action(h->io.ctx, BL6_SYS_ACT_CRASH_CLEAR, NULL, NULL,
                                           h->status_msg, sizeof(h->status_msg));
                refresh_sys_info(h, false);
            }
            sfx_ok(h);
            dirty = true;
        } else if (pressed & BL6_BTN_Y) {
            open_wifi_setup(h);
            sfx_move(h);
            dirty = true;
        } else if (pressed & (BL6_BTN_B | BL6_BTN_SELECT)) {
            h->view_mode = BL6_VIEW_SETTINGS;
            sfx_move(h);
            dirty = true;
        }
    } else if (pressed != 0u && h->view_mode == BL6_VIEW_WIFI) {
        size_t clen = sizeof(k_wifi_osk_chars) - 1u;
        if (pressed & BL6_BTN_SELECT) {
            h->wifi_field = (uint8_t)((h->wifi_field + 1u) % 3u);
            sfx_move(h);
            dirty = true;
        } else if (pressed & BL6_BTN_B) {
            h->view_mode = BL6_VIEW_SETTINGS;
            sfx_move(h);
            dirty = true;
        } else if (pressed & (BL6_BTN_A | BL6_BTN_START)) {
            if (h->wifi_field < 2u) {
                h->wifi_field++;
                sfx_move(h);
            } else if (h->io.run_sys_action) {
                (void)h->io.run_sys_action(h->io.ctx, BL6_SYS_ACT_WIFI_JOIN,
                                           h->wifi_ssid, h->wifi_pass,
                                           h->status_msg, sizeof(h->status_msg));
                sfx_ok(h);
            } else {
                ui_statusf(h, "ESP8266 ONLY");
            }
            dirty = true;
        } else if (pressed & BL6_BTN_UP) {
            if (h->wifi_field == 2u) {
                h->wifi_field = 1u;
            } else {
                h->wifi_char_idx = (h->wifi_char_idx == 0u) ? (uint8_t)(clen - 1u)
                                                            : (uint8_t)(h->wifi_char_idx - 1u);
            }
            sfx_move(h);
            dirty = true;
        } else if (pressed & BL6_BTN_DOWN) {
            if (h->wifi_field == 2u) {
                h->wifi_field = 0u;
            } else {
                h->wifi_char_idx = (uint8_t)((h->wifi_char_idx + 1u) % clen);
            }
            sfx_move(h);
            dirty = true;
        } else if (h->wifi_field < 2u && (pressed & (BL6_BTN_RIGHT | BL6_BTN_LEFT))) {
            char *buf = (h->wifi_field == 0u) ? h->wifi_ssid : h->wifi_pass;
            size_t cur = strlen(buf);
            if ((pressed & BL6_BTN_RIGHT) && cur < 32u) {
                buf[cur] = (char)bl6_ro_u8((const uint8_t *)k_wifi_osk_chars, h->wifi_char_idx);
                buf[cur + 1u] = '\0';
                sfx_move(h);
                dirty = true;
            } else if ((pressed & BL6_BTN_LEFT) && cur > 0u) {
                buf[cur - 1u] = '\0';
                sfx_move(h);
                dirty = true;
            }
        }
    } else if (pressed != 0u && h->view_mode == BL6_VIEW_COLORS) {
        /* RGB332 Color Tweaker joypad input */
        if (pressed & (BL6_BTN_DOWN | BL6_BTN_UP)) {
            h->color_sel = (uint8_t)((h->color_sel + ((pressed & BL6_BTN_DOWN) ? 1u : 9u)) % 10u);
            sfx_move(h);
            dirty = true;
        }
        if (h->color_sel < 9u && (pressed & (BL6_BTN_RIGHT | BL6_BTN_A | BL6_BTN_LEFT))) {
            adjust_custom_color(h, h->color_sel, (pressed & BL6_BTN_LEFT) ? -1 : 1);
            dirty = true;
        } else if ((h->color_sel >= 9u && (pressed & (BL6_BTN_A | BL6_BTN_START))) ||
                   (pressed & (BL6_BTN_B | BL6_BTN_SELECT))) {
            h->view_mode = BL6_VIEW_SETTINGS;
            sfx_move(h);
            dirty = true;
        }
    } else if (pressed != 0u && h->view_mode == BL6_VIEW_SETTINGS) {
        /* Standard SNES joypad inside Settings window */
        if (pressed & (BL6_BTN_DOWN | BL6_BTN_UP)) {
            h->settings_sel = (uint8_t)((h->settings_sel +
                ((pressed & BL6_BTN_DOWN) ? 1u : (BL6_SETTINGS_COUNT - 1u))) % BL6_SETTINGS_COUNT);
            sfx_move(h);
            dirty = true;
        }
        if (pressed & (BL6_BTN_A | BL6_BTN_START | BL6_BTN_RIGHT | BL6_BTN_LEFT)) {
            if (activate_setting(h, (pressed & BL6_BTN_LEFT) ? -1 : 1)) return;
            dirty = true;
        } else if (pressed & (BL6_BTN_B | BL6_BTN_SELECT)) {
            close_settings(h);
            dirty = true;
        }
    } else if (pressed != 0u) {
        /* Standard SNES joypad / keyboard navigation in SD / ONLINE / LIVE views */
        if (pressed & BL6_BTN_SELECT) {
            open_settings(h);
            dirty = true;
        } else if (pressed & (BL6_BTN_LEFT | BL6_BTN_RIGHT)) {
            static const uint8_t k_order[3] = { BL6_VIEW_SD, BL6_VIEW_ONLINE, BL6_VIEW_LIVE };
            uint8_t cur_t = (h->view_mode == BL6_VIEW_ONLINE) ? 1u : (h->view_mode == BL6_VIEW_LIVE ? 2u : 0u);
            switch_view_tab(h, k_order[(cur_t + ((pressed & BL6_BTN_RIGHT) ? 1u : 2u)) % 3u]);
            dirty = true;
        } else if (h->view_mode == BL6_VIEW_LIVE) {
            if ((pressed & (BL6_BTN_DOWN | BL6_BTN_UP)) && h->live_count > 0u) {
                h->live_sel_idx = (uint8_t)((h->live_sel_idx +
                    ((pressed & BL6_BTN_DOWN) ? 1u : (uint8_t)(h->live_count - 1u))) % h->live_count);
                h->status_msg[0] = '\0';
                sfx_move(h);
                dirty = true;
            }
            if ((pressed & (BL6_BTN_START | BL6_BTN_A)) && h->live_count > 0u) {
                if (live_join_selected(h)) return;
                dirty = true;
            }
            if (pressed & BL6_BTN_B) {
                h->view_mode = BL6_VIEW_SD;
                sfx_move(h);
                dirty = true;
            }
            if (pressed & BL6_BTN_Y) {
                (void)un_boot6_sync_live(h);
                sfx_ok(h);
                dirty = true;
            }
        } else if (h->view_mode == BL6_VIEW_ONLINE) {
            uint8_t ovcnt = online_visible_count(h);
            if ((pressed & (BL6_BTN_DOWN | BL6_BTN_UP)) && ovcnt > 0u) {
                online_step_selection(h, (pressed & BL6_BTN_DOWN) ? 1 : -1);
                sfx_move(h);
                dirty = true;
            }
            if ((pressed & (BL6_BTN_SL | BL6_BTN_SR)) && h->online_has_meta) {
                online_cycle_filter(h, (pressed & BL6_BTN_SR) != 0u);
                dirty = true;
            }
            if ((pressed & (BL6_BTN_START | BL6_BTN_A)) && ovcnt > 0u) {
                if (start_online_dl_frame(h, h->online_sel_idx, false, true)) return;
            }
            if ((pressed & BL6_BTN_X) && ovcnt > 0u) {
                if (start_online_dl_frame(h, h->online_sel_idx, true, false)) return;
            }
            if (pressed & BL6_BTN_B) {
                h->view_mode = BL6_VIEW_SD;
                sfx_move(h);
                dirty = true;
            }
            if (pressed & BL6_BTN_Y) {
                if (!h->http_cat_pending) {
                    h->status_msg[0] = '\0';
                    if (!un_boot6_sync_online(h) && !h->status_msg[0]) {
                        ui_statusf(h, "SYNC FAILED (CHECK WIFI)");
                    }
                }
                dirty = true;
            }
        } else {
            uint8_t vcnt = sd_visible_count(h);
            int delta = (pressed & BL6_BTN_DOWN) ? 1 : (pressed & BL6_BTN_UP) ? -1
                        : (pressed & BL6_BTN_SR) ? (int)BL6_LIST_VISIBLE_ROWS
                        : (pressed & BL6_BTN_SL) ? -(int)BL6_LIST_VISIBLE_ROWS : 0;
            if (delta != 0 && vcnt > 0u) {
#ifdef BL6_COMPACT_ROMS
                if (h->sd_filter == BL6_FILTER_ALL && h->max_roms > 0u &&
                    h->sd_total_roms > (uint16_t)h->max_roms &&
                    ((delta > 0 && h->sel_idx + 1u >= h->rom_count) || (delta < 0 && h->sel_idx == 0u))) {
                    if (delta > 0) {
                        uint16_t nxt = (uint16_t)(h->sd_page_start + h->max_roms);
                        h->sd_page_start = (nxt < h->sd_total_roms) ? nxt : 0u;
                        h->sd_page_select_end = 0u;
                    } else {
                        h->sd_page_start = (h->sd_page_start >= (uint16_t)h->max_roms)
                                               ? (uint16_t)(h->sd_page_start - h->max_roms)
                                               : (uint16_t)(((h->sd_total_roms - 1u) / h->max_roms) * h->max_roms);
                        h->sd_page_select_end = 1u;
                    }
                    sfx_move(h);
                    start_dir_scan(h);
                    return;
                }
#endif
                sd_step_selection(h, delta);
                sfx_move(h);
                dirty = true;
            }
            if ((pressed & (BL6_BTN_START | BL6_BTN_A)) && vcnt > 0u) {
                launch_sd_rom(h, h->sel_idx);
                return;
            }
            if ((pressed & BL6_BTN_X) && vcnt > 0u) {
                const UnBoot6RomEntry *re = &h->roms[h->sel_idx];
                if (!rom_is_dir(re)) {
                    char ftmp[13];
                    const char *rfn = rom_get_filename(re, ftmp);
                    bool added = fav_toggle(h, rfn);
                    sfx_ok(h);
                    ui_statusf(h, "%s %s",
                             added ? "FAVORITED:" : "UNFAVORITED:", rfn);
                    sd_ensure_valid_sel(h);
                    dirty = true;
                }
            }
            if (pressed & BL6_BTN_B) {
                if (h->dir_depth > 0u) {
                    UnBoot6RomEntry up;
                    memset(&up, 0, sizeof(up));
#ifdef BL6_COMPACT_ROMS
                    memset(up.fn83, ' ', 11u);
                    up.fn83[0] = '.';
                    up.fn83[1] = '.';
                    up.flags = BL6_RF_DIR;
#else
                    strcpy(up.name, "..");
                    up.is_dir = 1u;
#endif
                    (void)enter_sd_dir(h, &up);
                    return;
                }
                send_boot_app(h);
                return;
            }
            if (pressed & BL6_BTN_Y) {
                if (!h->sd_ok || (h->sd_filter == BL6_FILTER_ALL && h->rom_count == 0u)) {
                    start_sd_init(h);
                    return;
                }
                cycle_sd_filter(h);
                dirty = true;
            }
        }
    }

#ifndef __XTENSA__
    if (h->t5_catalog_active && poll_tunnel5_catalog(h)) {
        dirty = true;
    }
#endif

    /* Poll optional LAN Dev Push listener (:6060) when user enabled LAN Push */
    if (h->lan_push && h->io.lan_poll) {
        UnBoot6LanReq lan_req;
        memset(&lan_req, 0, sizeof(lan_req));
        if (h->io.lan_poll(h->io.ctx, &lan_req)) {
            if (start_lan_push(h, &lan_req)) {
                return;
            }
            dirty = true;
        }
    }

#ifdef BL6_COMPACT_ROMS
    if (h->net_reconcile_pending && !h->http_cat_pending && !h->http_live_pending) {
        start_net_reconcile_scan(h);
        return;
    }
#endif

    bool slow_link = (un_boot6_baud_rate(h->baud_cfg) < 220000u);

    /* Smooth auto-scrolling marquee on the selected [SD] or [NET] row when title > column width */
    {
        char mtmp[13];
        const char *mtxt = NULL;
        uint8_t mvis = 0u;
        uint16_t mkey = 0xFFFFu;
        if (h->view_mode == BL6_VIEW_SD && h->rom_count > 0u && h->sel_idx < h->rom_count &&
            !rom_is_dir(&h->roms[h->sel_idx])) {
            mtxt = rom_display_name(h, &h->roms[h->sel_idx], mtmp);
            mvis = 26u;
            mkey = (uint16_t)(((uint16_t)BL6_VIEW_SD << 8) | h->sel_idx);
        } else if (h->view_mode == BL6_VIEW_ONLINE && h->online && h->online_count > 0u &&
                   h->online_sel_idx < h->online_count) {
            const UnBoot6OnlineEntry *oe = &h->online[h->online_sel_idx];
            mtxt = oe->title[0] ? oe->title : oe->filename;
            mvis = 25u;
            mkey = (uint16_t)(((uint16_t)BL6_VIEW_ONLINE << 8) | h->online_sel_idx);
        }
        if (mkey != h->marquee_key) {
            h->marquee_key = mkey;
            h->marquee_ticks = 0u;
            if (h->marquee_off != 0u) {
                h->marquee_off = 0u;
                dirty = true;
            }
        } else if (mtxt && !h->vram_dirty && !h->http_cat_pending) {
            size_t mlen = strlen(mtxt);
            if (mlen > (size_t)mvis) {
                uint8_t max_off = (uint8_t)(mlen - (size_t)mvis);
                uint8_t hold = (h->marquee_off == 0u || h->marquee_off >= max_off) ? 45u : 10u;
                if (++h->marquee_ticks >= hold) {
                    h->marquee_ticks = 0u;
                    h->marquee_off = (h->marquee_off >= max_off) ? 0u : (uint8_t)(h->marquee_off + 1u);
                    dirty = true;
                }
            }
        }
    }

    if (h->lan_ctl_ticks > 0u) {
        if (--h->lan_ctl_ticks == 0u) {
            dirty = true;
        }
    }

    if (dirty) {
        h->icon_dwell_ticks = 0u;
#ifdef BL6_COMPACT_ROMS
        h->ntbl_idle_ticks = 0u;
#endif
    }

    /* Paint initial boot theme + font + first full visible screen before SFX;
     * thereafter render UI first so flush_audio_stream knows whether display updates
     * are pending and caps one-shot SFX to preserve 1-frame atomic cursor/VRAM speed. */
    bool initial_paint = (!h->theme_sent || h->font_dirty ||
                          (h->vram_dirty && (h->vram_row_valid & ((1u << BL6_VISIBLE_ROWS) - 1u)) !=
                                            ((1u << BL6_VISIBLE_ROWS) - 1u)));
    bool dwell_icon = (slow_link || h->pa7_flow_active != 0u);
    if (dirty) {
#ifdef BL6_COMPACT_ROMS
        /* Instant 1-shot SPI RAM batch read on scroll/wrap so ALL 15 titles paint on this frame! */
        if (maybe_batch_load_vis_names(h)) {
            return;
        }
#endif
        if (!dwell_icon &&
            (h->view_mode == BL6_VIEW_SD ||
             (h->view_mode == BL6_VIEW_ROM_INFO && h->prev_view_mode == BL6_VIEW_SD)) &&
            maybe_start_icon_load(h)) {
            return;
        }
        ui_render(h);
    }
    if (!initial_paint) {
        flush_audio_stream(h);
    }
    if (dirty || h->vram_dirty || h->font_dirty || h->icon_dirty ||
        h->cur_dirty || h->ctrl_dirty || !h->theme_sent) {
        flush_display_updates(h);
    } else if (dwell_icon &&
               (h->view_mode == BL6_VIEW_SD ||
                (h->view_mode == BL6_VIEW_ROM_INFO && h->prev_view_mode == BL6_VIEW_SD)) &&
               h->sel_idx < h->rom_count &&
               !rom_is_dir(&h->roms[h->sel_idx]) && h->icon_loaded_idx != h->sel_idx) {
        /* Brief dwell before loading 256 B icon + description so rapid D-pad scrolling
         * updates highlight & full ROM list at locked 60 Hz with zero stalls! */
        uint8_t dwell = slow_link ? 10u : ((h->avr_flags & BL6_FLAG_FAST_SD) ? 4u : 6u);
        if (h->view_mode == BL6_VIEW_ROM_INFO || ++h->icon_dwell_ticks >= dwell) {
            h->icon_dwell_ticks = 0u;
            if (maybe_start_icon_load(h)) {
                return;
            }
        }
    } else if (!mouse_moving && pressed == 0u && kb_btns == 0u && h->nav_hold_mask == 0u &&
               !h->http_cat_pending && !h->http_live_pending) {
        if (maybe_start_net_crc_check(h)) {
            return;
        }
#ifdef BL6_COMPACT_ROMS
        if (maybe_start_vis_meta_load(h)) {
            return;
        }
#endif
    }
    send_end_frame(h);
    /* Pump non-blocking async HTTPS catalog sync AFTER OP_END_FRAME (during AVR's
     * 11.7 ms Active Video) so 60 Hz mouse/joypad navigation never stalls! */
    if (h->http_cat_pending && h->io.http_get_range) {
        char prev_msg[40];
        memcpy(prev_msg, h->status_msg, sizeof(prev_msg));
        bool ok = sync_online_rucat3_http(h);
        if (!h->http_cat_pending) {
            if (ok) {
                sfx_ok(h);
            } else if (!h->status_msg[0]) {
                ui_statusf(h, "SYNC FAILED (CHECK WIFI)");
            }
            ui_render(h);
        } else if (strcmp(prev_msg, h->status_msg) != 0) {
            ui_render(h);
        }
    }
    if (h->http_live_pending && h->io.http_get_range) {
        bool quiet = (h->http_live_quiet != 0u);
        bool ok = sync_live_http(h, quiet);
        if (!h->http_live_pending) {
            if (ok && !quiet) {
                sfx_ok(h);
            }
            ui_render(h);
        }
    }
    poll_sys_info_post_frame(h);
}

static void on_tick_received(UnBoot6Host *h)
{
    h->avr_flags = h->rx_buf[1];
    h->joy_prev = h->joy_cur;
    h->joy_cur = rd_le16(h->rx_buf + 2);
    h->ext_cur = rd_le16(h->rx_buf + 4);
    h->audio_rd_pair = h->rx_buf[6];
    h->kb_scan = h->rx_buf[7];

    /* Opt-in LAN remote input injection (active only when lan_push=1) */
    if (h->lan_push && h->inj_frames > 0u) {
        if (h->inj_mouse) {
            h->mouse_x = (int16_t)(h->inj_mx > 227u ? 227u : h->inj_mx);
            h->mouse_y = (int16_t)(h->inj_my >= BL6_VISIBLE_LINES ? (BL6_VISIBLE_LINES - 1u) : h->inj_my);
            h->mouse_active = 1u;
            h->cur_dirty = BL6_CUR_DIRTY_FULL | BL6_CUR_DIRTY_MOVE;
            h->cur_send_part = 0u;
            h->joy_cur = (uint16_t)(BL6_MOUSE_SIG_BIT | (h->inj_joy_mask & (BL6_MOUSE_BTN_L | BL6_MOUSE_BTN_R)));
            h->ext_cur = 0u;
        } else {
            h->joy_cur = (uint16_t)(h->inj_joy_mask & (uint16_t)~BL6_MOUSE_SIG_BIT);
            h->ext_cur = 0u;
            if (h->inj_kb_scan != 0u) {
                h->kb_scan = h->inj_kb_scan;
            }
        }
        h->inj_frames--;
    }

    /* Dynamic PA7 VBlank flow-pause upgrade: if host started at safe 99.4k and
     * AVR advertises BL6_FLAG_PA7_FLOW, switch to 1.79 Mbps + PA7 gating now! */
    if (!h->pa7_flow_active && h->io.set_pa7_gate &&
        (h->avr_flags & BL6_FLAG_PA7_FLOW) &&
        h->baud_cfg != BL6_BAUD_CFG_1790K) {
        uint8_t cmd[2] = { BL6_OP_SET_BAUD, BL6_BAUD_CFG_1790K };
        tx_bytes(h, cmd, sizeof(cmd));
        if (h->io.set_baud) {
            h->io.set_baud(h->io.ctx, un_boot6_baud_rate(BL6_BAUD_CFG_1790K));
        }
        h->baud_cfg = BL6_BAUD_CFG_1790K;
        h->pa7_flow_active = 1u;
        h->io.set_pa7_gate(h->io.ctx, true);
        send_end_frame(h);
        return;
    }

    /* Pending online direct-flash or SD-install request (GPIOR0.7 is now 1 if blanked) */
    if (h->phase == BL6_PHASE_NET_FLASH) {
        if (!(h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] & BL6_VFLAG_BLANK_PROG)) {
            enter_blank_prog_frame(h);
            return;
        }
        net_flash_step_block(h);
        return;
    }
    if (h->phase == BL6_PHASE_NET_SD_FAT_READ) {
        if (!(h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] & BL6_VFLAG_BLANK_PROG)) {
            enter_blank_prog_frame(h);
            return;
        }
        net_sd_need_next_cluster(h);
        return;
    }
    if (h->phase == BL6_PHASE_BJMB_STAGE) {
        if (!(h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] & BL6_VFLAG_BLANK_PROG)) {
            enter_blank_prog_frame(h);
            return;
        }
        bjmb_stage_step(h);
        return;
    }

#ifndef __XTENSA__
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
#endif

    if (h->phase == BL6_PHASE_INIT) {
        if (!h->spiram_probed && (h->avr_flags & BL6_FLAG_SPIRAM)) {
            h->spiram_probed = 1u;
            h->sp_probe_step = 0u;
            h->sp_probe_pass = 0u;
            h->phase = BL6_PHASE_SPIRAM_PROBE;
            send_spiram_read(h, BL6_SPIRAM_PROBE_LO, 1u);
            return;
        }
        start_sd_init(h);
        return;
    }

    if (h->phase == BL6_PHASE_UI) {
        handle_ui_input(h);
        return;
    }

    send_end_frame(h);
}

static void begin_root_dir_scan(UnBoot6Host *h)
{
    if (h->status_msg[0] == 'S' && h->status_msg[1] == 'D' && h->status_msg[2] == ' ') {
        h->status_msg[0] = '\0';
    }
    h->cur_dir_clus = h->is_fat32 ? h->root_clus : 0u;
    h->dir_depth = 0u;
    h->cur_dir_name[0] = '\0';
    h->sd_theme_count = 0u;
    h->sd_theme_found = 0u;
    h->unfs_img_cluster = 0u;
#ifdef BL6_COMPACT_ROMS
    h->sd_page_start = 0u;
    h->sd_total_roms = 0u;
    h->sd_page_select_end = 0u;
    h->net_reconcile_pending = 0u;
    h->net_reconcile_active = 0u;
#endif
    start_dir_scan(h);
}

static uint32_t fat_sec_next_clus(const UnBoot6Host *h, const uint8_t *sec, uint32_t cur)
{
    uint32_t fat_off = h->is_fat32 ? (cur * 4u) : (cur * 2u);
    uint32_t nxt = h->is_fat32
                       ? (rd_le32(sec + (fat_off % 512u)) & 0x0FFFFFFFu)
                       : (uint32_t)rd_le16(sec + (fat_off % 512u));
    uint32_t eof = h->is_fat32 ? 0x0FFFFFF8u : 0xFFF8u;
    return (nxt >= 2u && nxt < eof) ? nxt : 0u;
}

static void clear_return_rom(UnBoot6Host *h)
{
    bool was_ram = (h->return_ram_only != 0u);
    h->return_rom[0] = '\0';
    h->return_sticky = 0u;
    h->return_ram_only = 0u;
    if (!was_ram) {
        prefs_save(h);
    }
}

static bool on_reply_complete(UnBoot6Host *h)
{
    switch (h->state) {
    case BL6_STATE_WAIT_TICK:
        on_tick_received(h);
        break;

    case BL6_STATE_WAIT_SD_INIT: {
        uint8_t rc = h->rx_buf[1];
        h->sd_flags = h->rx_buf[2];
        h->sd_ok = (rc == 0u) ? 1u : 0u;
        if (h->phase == BL6_PHASE_REINIT_SD) {
            h->phase = BL6_PHASE_UI;
            ui_commit_frame(h);
            poll_sys_info_post_frame(h);
            break;
        }
        if (h->sd_ok) {
            h->sd_init_retry = 0u;
            h->phase = BL6_PHASE_SCAN_MBR;
            send_sd_read(h, 0u);
        } else if (h->sd_init_retry == 0u) {
            /* Match BL5 FAT_Init: retry SD_Init once before reporting absent */
            h->sd_init_retry = 1u;
            send_sd_init(h);
        } else {
            h->sd_init_retry = 0u;
            h->rom_count = 0;
            h->phase = BL6_PHASE_READ_BOOT_PREF;
            h->ee_flags_op = 0u;
            send_eeprom_rw(h, 0u, BL6_EEPROM_BOOT_ADDR, 0u);
        }
        break;
    }

    case BL6_STATE_WAIT_SD_READ: {
        uint8_t rc = h->rx_buf[1];
        const uint8_t *sec = h->rx_buf + 2;
        bool crc_bad = (rc == 0u) && (rd_le16(h->rx_buf + 514) != un_boot6_crc16(0u, sec, 512u));
        if (h->phase == BL6_PHASE_SD_POLL) {
            if (rc != 0u || crc_bad) {
                if (h->sd_init_retry == 0u) {
                    /* Tolerate a single transient SPI/UART glitch before declaring SD removed */
                    h->sd_init_retry = 1u;
                    h->sd_retry_ticks = 115u;
                    h->phase = BL6_PHASE_UI;
                    send_end_frame(h);
                } else {
                    h->sd_init_retry = 0u;
                    h->sd_ok = 0u;
                    h->rom_count = 0u;
                    h->dir_depth = 0u;
                    h->status_msg[0] = '\0';
                    start_sd_init(h);
                }
            } else {
                h->sd_init_retry = 0u;
                h->phase = BL6_PHASE_UI;
                send_end_frame(h);
            }
            break;
        }
        if (rc != 0u || crc_bad) {
            if (h->phase == BL6_PHASE_LOAD_ICON) {
#ifdef BL6_COMPACT_ROMS
                (void)vis_meta_store(h, h->roms[h->sel_idx].cluster, NULL);
                h->icon_loaded_idx = h->sel_idx;
#else
                h->roms[h->sel_idx].has_icon = 0u;
#endif
                h->phase = BL6_PHASE_UI;
                ui_commit_frame(h);
#ifdef BL6_COMPACT_ROMS
            } else if (h->phase == BL6_PHASE_LOAD_VIS_META) {
                (void)vis_meta_store(h, h->vis_load_clus, NULL);
                h->phase = BL6_PHASE_UI;
                ui_commit_frame(h);
#endif
            } else if (h->phase == BL6_PHASE_NET_CRC_CHECK) {
                uint8_t bidx = h->net_crc_boot_idx;
                h->net_crc_boot_idx = 0xFFu;
                if (bidx < h->online_count &&
                    un_boot6_start_online_download(h, bidx, false, true)) {
                    enter_blank_prog_frame(h);
                } else {
                    h->phase = BL6_PHASE_UI;
                    send_end_frame(h);
                }
            } else if (h->phase == BL6_PHASE_LOAD_THEME_FAT ||
                       h->phase == BL6_PHASE_LOAD_THEME_S1 ||
                       h->phase == BL6_PHASE_LOAD_THEME_S2) {
                start_read_boot_pref(h);
            } else if (h->phase == BL6_PHASE_NET_SD_FAT_READ ||
                       h->phase == BL6_PHASE_NET_SD_DIR_READ) {
                if (h->sd_read_retries < 3u) {
                    h->sd_read_retries++;
                    send_sd_read(h, (h->phase == BL6_PHASE_NET_SD_FAT_READ)
                                        ? h->fat_cur_lba : h->sd_inst_dir_lba);
                } else if (h->phase == BL6_PHASE_NET_SD_FAT_READ &&
                           h->sd_inst_fat_op == SD_FAT_OP_FREE_OLD) {
                    /* New file is already committed in root dir; finish cleanly */
                    h->sd_inst_old_clus = 0u;
                    net_sd_finish_commit(h);
                } else {
                    if (crc_bad) net_dl_abort(h, "SD RD CRC ERR");
                    else net_dl_abort_rc(h, "SD RD ERR", rc);
                }
            } else {
                if (h->rom_count == 0u) {
                    h->sd_ok = 0u;
                    ui_statusf(h, crc_bad ? "SD CRC ERR (RETRY)" : "SD READ ERR %u", (unsigned)rc);
                } else if (crc_bad) {
                    ui_statusf(h, "SD READ CRC ERROR");
                }
                finish_sd_scan(h);
            }
            break;
        }

        if (h->phase == BL6_PHASE_SCAN_MBR || h->phase == BL6_PHASE_SCAN_VBR) {
            if (parse_fat_vbr(h, sec, (h->phase == BL6_PHASE_SCAN_VBR) ? h->part_lba : 0u)) {
                begin_root_dir_scan(h);
            } else if (h->phase == BL6_PHASE_SCAN_MBR && rd_le16(sec + 510) == 0xAA55u) {
                uint32_t p_lba = rd_le32(sec + 446u + 8u);
                if (p_lba > 0u) {
                    h->part_lba = p_lba;
                    h->phase = BL6_PHASE_SCAN_VBR;
                    send_sd_read(h, p_lba);
                    break;
                }
                goto sd_fat_missing;
            } else {
sd_fat_missing:
                h->sd_ok = 0u;
                ui_statusf(h, "SD FAT NOT FOUND");
                finish_sd_scan(h);
            }
        } else if (h->phase == BL6_PHASE_SCAN_ROOT) {
            memcpy(h->sec_u.scan_dir_sec, sec, 512u);
            h->scan_entry_idx = 0u;
            scan_next_dir_entry(h);
        } else if (h->phase == BL6_PHASE_SCAN_DIR_FAT) {
            /* Follow FAT16/FAT32 cluster chain for multi-cluster FAT32 root or subdir */
            uint32_t nxt = fat_sec_next_clus(h, sec, h->scan_dir_clus);
            if (nxt != 0u) {
                h->scan_dir_clus = nxt;
                h->scan_lba = cluster_to_lba(h, nxt);
                h->scan_sec_idx = 0u;
                h->phase = BL6_PHASE_SCAN_ROOT;
                send_sd_read(h, h->scan_lba);
            } else {
                finish_sd_scan(h);
            }
#ifndef BL6_COMPACT_ROMS
        } else if (h->phase == BL6_PHASE_SCAN_UZE_HDR) {
            if (memcmp(sec, "UZEBOX", 6u) == 0u) {
                UnBoot6RomEntry *slot = &h->roms[h->rom_count];
                slot->prog_size = rd_le32(sec + 8u);
                slot->year = rd_le16(sec + 12u);
                slot->hdr_crc32 = rd_le32(sec + 0x14Eu);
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
                slot->psupport = sec[0x152u];
                slot->pdefault = sec[0x193u];
                h->rom_count++;
            }
            scan_next_dir_entry(h);
#endif
        } else if (h->phase == BL6_PHASE_NET_SD_FAT_READ) {
            memcpy(h->icon_u.fat_sec_buf, sec, 512u);
            h->sd_inst_fat_loaded = 1u;
            h->sd_inst_fat_dirty = 0u;
            h->icon_loaded_idx = 0xFFu;
            if (h->sd_inst_fat_op == SD_FAT_OP_LINK_PREV) {
                fat_buf_set(h, fat_idx_of(h, h->sd_inst_prev_clus), h->sd_inst_cur_clus);
                h->sd_inst_fat_dirty = 1u;
                h->sd_inst_prev_clus = h->sd_inst_run_end_clus;
                net_sd_flush_fat(h, SD_FLUSH_WRITE_DATA);
            } else if (h->sd_inst_fat_op == SD_FAT_OP_FREE_OLD) {
                net_sd_free_old_step(h);
            } else if (h->sd_inst_fat_op == SD_FAT_OP_DIR_FAT) {
                uint32_t nxt = fat_buf_get(h, fat_idx_of(h, h->sd_inst_dir_clus));
                if (nxt >= 2u && nxt < fat_eof_min(h)) {
                    h->sd_inst_dir_clus = nxt;
                    h->sd_inst_dir_sec_idx = 0u;
                    h->sd_inst_dir_lba = cluster_to_lba(h, nxt);
                    h->phase = BL6_PHASE_NET_SD_DIR_READ;
                    send_sd_read(h, h->sd_inst_dir_lba);
                } else if (h->sd_inst_free_slot != 0xFFu) {
                    /* End of FAT32 root chain: reuse earlier remembered 0xE5 deleted slot */
                    h->sd_inst_dir_lba = h->sd_inst_free_lba;
                    h->sd_inst_dir_slot = h->sd_inst_free_slot;
                    h->sd_read_retries = 0u;
                    h->phase = BL6_PHASE_NET_SD_DIR_READ;
                    send_sd_read(h, h->sd_inst_dir_lba);
                } else {
                    net_dl_abort(h, "ROOT DIR FULL");
                }
            } else {
                /* SD_FAT_OP_FIND_NEXT */
                net_sd_need_next_cluster(h);
            }
        } else if (h->phase == BL6_PHASE_NET_SD_DIR_READ) {
            memcpy(h->sec_u.sd_inst_dir_buf, sec, 512u);
            const char *fname = h->lan_dl_active ? h->lan_filename : h->online[h->net_dl_idx].filename;
            uint32_t fsize = h->net_dl_total;
            uint8_t want11[11];
            format_83_dir_name(want11, fname);
            uint8_t slot = h->sd_inst_dir_slot;
            bool matched_existing = false;
            if (slot == 0xFFu) {
                /* Scan full root dir until exact 8.3 match or 0x00 end-of-dir so an
                 * earlier 0xE5 deleted slot never creates a duplicate FAT entry! */
                bool hit_end = false;
                for (uint8_t i = 0u; i < 16u; ++i) {
                    const uint8_t *e = h->sec_u.sd_inst_dir_buf + (size_t)i * 32u;
                    if (e[0] == 0x00u || e[0] == 0xE5u) {
                        if (h->sd_inst_free_slot == 0xFFu) {
                            h->sd_inst_free_lba = h->sd_inst_dir_lba;
                            h->sd_inst_free_slot = i;
                        }
                        if (e[0] == 0x00u) {
                            hit_end = true;
                            break;
                        }
                    } else if ((e[11] & 0x18u) == 0u && memcmp(e, want11, 11u) == 0) {
                        slot = i;
                        matched_existing = true;
                        break;
                    }
                }
                if (!matched_existing && !hit_end) {
                    /* Advance across multi-sector FAT16 root or multi-cluster FAT32 root */
                    h->sd_inst_dir_sec_idx++;
                    uint32_t max_secs = h->is_fat32 ? (uint32_t)h->sec_per_clus : h->root_sectors;
                    if (h->sd_inst_dir_sec_idx < max_secs) {
                        h->sd_inst_dir_lba++;
                        h->sd_read_retries = 0u;
                        send_sd_read(h, h->sd_inst_dir_lba);
                        break;
                    }
                    if (h->is_fat32 && h->sd_inst_dir_clus >= 2u) {
                        net_sd_read_fat_sec(h, fat_sec_of(h, h->sd_inst_dir_clus), SD_FAT_OP_DIR_FAT);
                        break;
                    }
                    hit_end = true;
                }
                if (!matched_existing) {
                    if (h->sd_inst_free_slot == 0xFFu) {
                        net_dl_abort(h, "ROOT DIR FULL");
                        break;
                    }
                    if (h->sd_inst_free_lba != h->sd_inst_dir_lba) {
                        h->sd_inst_dir_lba = h->sd_inst_free_lba;
                        h->sd_inst_dir_slot = h->sd_inst_free_slot;
                        h->sd_read_retries = 0u;
                        send_sd_read(h, h->sd_inst_dir_lba);
                        break;
                    }
                    slot = h->sd_inst_free_slot;
                }
            }
            {
                uint8_t *ent = h->sec_u.sd_inst_dir_buf + (size_t)slot * 32u;
                bool is_new = (ent[0] == 0x00u || ent[0] == 0xE5u);
                if (matched_existing || !is_new) {
                    uint32_t prev_c = ((uint32_t)rd_le16(ent + 20u) << 16) | (uint32_t)rd_le16(ent + 26u);
                    if (prev_c >= 2u && prev_c != h->sd_inst_first_clus) {
                        h->sd_inst_old_clus = prev_c;
                    }
                }
                if (is_new || matched_existing) {
                    memset(ent, 0, 32u);
                    memcpy(ent, want11, 11u);
                    ent[11] = 0x20u; /* Archive attribute */
                }
                wr_le16(ent + 20u, (uint16_t)(h->sd_inst_first_clus >> 16));
                wr_le16(ent + 26u, (uint16_t)(h->sd_inst_first_clus & 0xFFFFu));
                wr_le32(ent + 28u, fsize);
            }
            h->sd_write_retries = 0u;
            h->phase = BL6_PHASE_NET_SD_DIR_WRITE;
            net_sd_send_one_sector(h, h->sd_inst_dir_lba, h->sec_u.sd_inst_dir_buf);
        } else if (h->phase == BL6_PHASE_LOAD_THEME_FAT) {
            /* Walk FAT16/FAT32 cluster chain to UZENET.UZE sectors 121 and 122 (0xF200..0xF5FF) */
            bool ok = true;
            while (h->sd_theme_sec_rem >= (uint16_t)h->sec_per_clus) {
                uint32_t want_fat_lba = fat_lba_of(h, h->sd_theme_cur_clus);
                if (want_fat_lba != h->sd_theme_fat_lba) {
                    h->sd_theme_fat_lba = want_fat_lba;
                    send_sd_read(h, want_fat_lba);
                    ok = false;
                    break;
                }
                uint32_t nxt = fat_sec_next_clus(h, sec, h->sd_theme_cur_clus);
                if (nxt == 0u) {
                    start_read_boot_pref(h);
                    ok = false;
                    break;
                }
                h->sd_theme_cur_clus = nxt;
                h->sd_theme_sec_rem = (uint16_t)(h->sd_theme_sec_rem - h->sec_per_clus);
            }
            if (ok) {
                h->sd_theme_s1_lba = cluster_to_lba(h, h->sd_theme_cur_clus) +
                                     (uint32_t)h->sd_theme_sec_rem;
                if ((uint32_t)h->sd_theme_sec_rem + 1u < (uint32_t)h->sec_per_clus) {
                    h->sd_theme_s2_lba = h->sd_theme_s1_lba + 1u;
                    h->phase = BL6_PHASE_LOAD_THEME_S1;
                    send_sd_read(h, h->sd_theme_s1_lba);
                } else {
                    uint32_t want_fat_lba = fat_lba_of(h, h->sd_theme_cur_clus);
                    if (want_fat_lba != h->sd_theme_fat_lba) {
                        h->sd_theme_fat_lba = want_fat_lba;
                        send_sd_read(h, want_fat_lba);
                    } else {
                        uint32_t nxt2 = fat_sec_next_clus(h, sec, h->sd_theme_cur_clus);
                        if (nxt2 == 0u) {
                            start_read_boot_pref(h);
                        } else {
                            h->sd_theme_s2_lba = cluster_to_lba(h, nxt2);
                            h->phase = BL6_PHASE_LOAD_THEME_S1;
                            send_sd_read(h, h->sd_theme_s1_lba);
                        }
                    }
                }
            }
        } else if (h->phase == BL6_PHASE_LOAD_THEME_S1) {
            memcpy(h->sec_u.scan_dir_sec, sec, 512u);
            h->phase = BL6_PHASE_LOAD_THEME_S2;
            send_sd_read(h, h->sd_theme_s2_lba);
        } else if (h->phase == BL6_PHASE_LOAD_THEME_S2) {
            const uint8_t *s1 = h->sec_u.scan_dir_sec;
            const uint8_t *s2 = sec;
            /* Sanity-check that theme has at least one non-zero glyph byte and palette byte */
            uint8_t has_glyph = 0u;
            uint8_t has_pal = 0u;
            for (size_t i = 0; i < 760u; ++i) {
                uint8_t b = (i < 512u) ? s1[i] : s2[i - 512u];
                if (b != 0u) {
                    has_glyph = 1u;
                    break;
                }
            }
            for (size_t i = 760u; i < 792u; ++i) {
                if (s2[i - 512u] != 0u) {
                    has_pal = 1u;
                    break;
                }
            }
            if (has_glyph && has_pal) {
                h->sd_theme_found = 1u;
                if (h->theme_preset == BL6_THEME_DEFAULT) {
                    apply_sd_theme_sectors(h, s1, s2);
                }
            }
            if (h->view_mode == BL6_VIEW_SETTINGS) {
                /* Live theme switch from Settings: return straight to Settings UI */
                ui_statusf(h, "THEME: %s", theme_preset_name(h));
                h->phase = BL6_PHASE_UI;
                ui_commit_frame(h);
            } else {
                start_read_boot_pref(h);
            }
        } else if (h->phase == BL6_PHASE_LOAD_ICON) {
            h->sel_desc1[0] = '\0';
            h->sel_desc2[0] = '\0';
#ifdef BL6_COMPACT_ROMS
            h->sel_year = 0u;
            h->sel_author[0] = '\0';
#endif
            h->sel_jamma = 0u;
            h->sel_spiram_banks = 0u;
            h->sel_uart = 0u;
            h->sel_video = 0u;
            h->sel_dep_len = 0u;
            if (memcmp(sec, "UZEBOX", 6u) == 0u) {
#ifdef BL6_COMPACT_ROMS
                UnBoot6VisMeta *vm = vis_meta_store(h, h->roms[h->sel_idx].cluster, sec);
                h->sel_year = rd_le16(sec + 12u);
                trim_copy(h->sel_author, sizeof(h->sel_author), sec + 46u, 32u);
                bool has_ico = (vm != NULL && vm->has_icon != 0u);
#else
                h->roms[h->sel_idx].psupport = sec[0x152u];
                h->roms[h->sel_idx].pdefault = sec[0x193u];
                bool has_ico = (h->roms[h->sel_idx].has_icon != 0u);
#endif
                /* Extract BL5 2-line description (0x153..0x172 and 0x173..0x192) & .UZE hints */
                trim_copy(h->sel_desc1, sizeof(h->sel_desc1), sec + 0x153u, 32u);
                trim_copy(h->sel_desc2, sizeof(h->sel_desc2), sec + 0x173u, 32u);
                h->sel_jamma = sec[0x194u];
                h->sel_dep_len = rd_le32(sec + 0x195u);
                h->sel_spiram_banks = sec[0x199u];
                h->sel_uart = sec[0x19Bu];
                h->sel_video = sec[0x19Cu];
                if (has_ico) {
                    memcpy(h->icon_u.icons.icon_raw, sec + 0x4Eu, 256u);
                    memcpy(h->icon_u.icons.icon_buf, h->icon_u.icons.icon_raw, 256u);
                    h->icon_dirty = 1u;
                    h->icon_send_part = 0u;
                    h->icon_cur_overlap = 0u;
                }
                h->icon_loaded_idx = h->sel_idx;
                if (h->spiram_ok && h->sd_vbr_fp16 != 0u &&
                    h->roms[h->sel_idx].cluster >= 2u &&
                    spiram_cache_pack_slot(h->sec_u.tx_scratch, h->roms[h->sel_idx].cluster,
                                           h->roms[h->sel_idx].file_size, h->sd_vbr_fp16, sec)) {
                    uint32_t saddr = spiram_cache_slot_addr(h->roms[h->sel_idx].cluster);
                    if (has_ico) h->sel_sp_icon_addr = saddr + 64u;
                    h->sp_cache_misses++;
#ifdef BL6_COMPACT_ROMS
                    ntbl_pack_from_slot64(h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, h->sec_u.tx_scratch);
                    h->ntbl_wr_idx = h->sel_idx;
#endif
                    h->phase = BL6_PHASE_SPIRAM_CACHE_WR;
                    send_spiram_write(h, saddr, h->sec_u.tx_scratch, BL6_SPIRAM_CACHE_SLOT_SZ);
                    break;
                }
            } else {
#ifdef BL6_COMPACT_ROMS
                (void)vis_meta_store(h, h->roms[h->sel_idx].cluster, NULL);
#else
                h->roms[h->sel_idx].has_icon = 0u;
#endif
                h->icon_loaded_idx = h->sel_idx;
            }
            h->phase = BL6_PHASE_UI;
            ui_commit_frame(h);
            poll_sys_info_post_frame(h);
#ifdef BL6_COMPACT_ROMS
        } else if (h->phase == BL6_PHASE_LOAD_VIS_META) {
            uint8_t ridx = ntbl_find_rom_idx(h, h->vis_load_clus);
            if (!h->ntbl_prewarm_active) {
                (void)vis_meta_store(h, h->vis_load_clus, sec);
            }
            if (h->spiram_ok && h->sd_vbr_fp16 != 0u && ridx < h->rom_count &&
                memcmp(sec, "UZEBOX", 6u) == 0u) {
                if (spiram_cache_pack_slot(h->sec_u.tx_scratch, h->vis_load_clus,
                                           h->roms[ridx].file_size, h->sd_vbr_fp16, sec)) {
                    h->sp_cache_misses++;
                    ntbl_pack_from_slot64(h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, h->sec_u.tx_scratch);
                    h->ntbl_wr_idx = ridx;
                    h->phase = BL6_PHASE_SPIRAM_CACHE_WR;
                    send_spiram_write(h, spiram_cache_slot_addr(h->vis_load_clus),
                                      h->sec_u.tx_scratch, BL6_SPIRAM_CACHE_SLOT_SZ);
                    break;
                }
            } else if (h->ntbl_prewarm_active && ridx < h->rom_count) {
                ntbl_set_known(h, ridx);
            }
            h->ntbl_prewarm_active = 0u;
            h->phase = BL6_PHASE_UI;
            ui_commit_frame(h);
#endif
        } else if (h->phase == BL6_PHASE_NET_CRC_CHECK) {
            bool changed = false;
            if (h->online && h->net_crc_check_idx < h->online_count) {
                UnBoot6OnlineEntry *oe = &h->online[h->net_crc_check_idx];
                uint32_t ohdr = online_hdr_crc32(oe);
                uint32_t lhdr = (memcmp(sec, "UZEBOX", 6u) == 0u) ? rd_le32(sec + 0x14Eu) : 0u;
                if (ohdr != 0u && lhdr != 0u && lhdr != ohdr && !oe->update_avail) {
                    oe->update_avail = 1u;
                    if (oe->local_idx < h->rom_count) {
                        rom_set_upd(&h->roms[oe->local_idx], true);
                    }
                    changed = true;
                }
            }
            if (h->net_crc_boot_idx != 0xFFu) {
                uint8_t bidx = h->net_crc_boot_idx;
                h->net_crc_boot_idx = 0xFFu;
                if (h->online && bidx < h->online_count) {
                    const UnBoot6OnlineEntry *boe = &h->online[bidx];
                    if (boe->local_idx < h->rom_count && !boe->update_avail &&
                        !rom_is_dir(&h->roms[boe->local_idx]) &&
                        h->roms[boe->local_idx].cluster >= 2u) {
                        send_boot_sd(h, h->roms[boe->local_idx].cluster);
                        break;
                    }
                    if (un_boot6_start_online_download(h, bidx, false, true)) {
                        enter_blank_prog_frame(h);
                        break;
                    }
                }
            }
            h->phase = BL6_PHASE_UI;
            if (changed) {
                ui_commit_frame(h);
            } else {
                send_end_frame(h);
            }
        } else if (h->phase == BL6_PHASE_UNFS_SEEK_FAT) {
            uint32_t nxt = fat_sec_next_clus(h, sec, h->unfs_cur_clus);
            if (nxt != 0u) {
                h->unfs_cur_clus = nxt;
                h->unfs_sec_in_clus = 0u;
                unfs_seek_step(h);
            } else {
                unfs_abort(h, "U:/ FAT CHAIN ERROR");
            }
        } else if (h->phase == BL6_PHASE_UNFS_UNPK) {
            if (memcmp(sec, "UNPK", 4u) != 0u) {
                unfs_abort(h, "NO UNOS SAVE REGION");
            } else {
                uint16_t save_sec = rd_le16(sec + 6u);
                uint16_t save_secs = rd_le16(sec + 8u);
                if (save_sec < 122u || save_secs < 40u) {
                    unfs_abort(h, "BAD UNOS SAVE");
                } else {
                    h->unfs_base_sec = (uint16_t)(save_sec + 32u);
                    h->unfs_super_sec = 0u;
                    unfs_seek_start(h, h->unfs_cont_clus, h->unfs_base_sec, BL6_PHASE_UNFS_SUPER);
                }
            }
        } else if (h->phase == BL6_PHASE_UNFS_SUPER) {
            if (h->unfs_super_sec == 0u && rd_le32(sec) != 0x53464E55u) {
                unfs_abort(h, "BAD UNOSFS HEADER");
            } else {
                uint16_t start_off = (h->unfs_super_sec == 0u) ? 256u : 0u;
                uint8_t max_ent = (h->unfs_super_sec == 0u || h->unfs_super_sec == 3u) ? 8u : 16u;
                bool found = false;
                for (uint8_t i = 0u; i < max_ent; ++i) {
                    const uint8_t *e = sec + start_off + (uint16_t)i * 32u;
                    if (e[0] == 0u) {
                        continue;
                    }
                    char ename[13];
                    memcpy(ename, e, 12u);
                    ename[12] = '\0';
                    if (strcasecmp_ascii(ename, h->unfs_target) == 0) {
                        uint16_t sblk = rd_le16(e + 14u);
                        uint32_t fsz = rd_le32(e + 18u);
                        if (sblk == 0u || fsz <= 512u) {
                            unfs_abort(h, "INVALID U:/ .UZE");
                        } else {
                            h->unfs_file_size = fsz;
                            unfs_seek_start(h, h->unfs_cont_clus,
                                            (uint16_t)(h->unfs_base_sec + sblk * 8u),
                                            BL6_PHASE_UNFS_HDR);
                        }
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    h->unfs_super_sec++;
                    if (h->unfs_super_sec < 4u) {
                        unfs_read_next_sector(h, BL6_PHASE_UNFS_SUPER);
                    } else {
                        char msg[32];
                        snprintf(msg, sizeof(msg), "U:/ NOT FOUND: %.12s", h->unfs_target);
                        unfs_abort(h, msg);
                    }
                }
            }
        } else if (h->phase == BL6_PHASE_UNFS_HDR) {
            if (memcmp(sec, "UZEBOX", 6u) != 0u) {
                unfs_abort(h, "BAD U:/ .UZE HEADER");
            } else {
                uint32_t psz = rd_le32(sec + 8u);
                if (psz == 0u || psz > (uint32_t)BL6_MAX_FLASH_PAGES * 256u) {
                    unfs_abort(h, "U:/ ROM SIZE > 60K");
                } else {
                    h->flash_total_pages = (uint16_t)((psz + 255u) / 256u);
                    h->flash_cur_page = 0u;
                    h->flash_written = 0u;
                    h->flash_unchanged = 0u;
                    h->flash_err = 0u;
                    h->unfs_page_half = 0u;
#ifdef __XTENSA__
                    send_blank_prog_ctrl(h);
                    h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = BL6_VFLAG_BLANK_PROG;
                    h->vram_dirty = 0u;
                    h->vram_row_valid = 0u;
#else
                    char title[29];
                    title[0] = '\0';
                    if (sec[14] >= 0x20u && sec[14] <= 0x7Eu) {
                        trim_copy(title, sizeof(title), sec + 14u, 32u);
                    }
                    render_flash_modal(h, " UNOS U:/ FLASH ",
                                       title[0] ? title : h->unfs_target,
                                       h->unfs_target, 0u, false, BL6_VFLAG_BLANK_PROG);
#endif
                    unfs_read_next_sector(h, BL6_PHASE_UNFS_FLASH);
                }
            }
        } else if (h->phase == BL6_PHASE_UNFS_FLASH) {
            memcpy(h->sec_u.net_dl_buf, sec, 512u);
            h->unfs_page_half = 0u;
            unfs_flash_send_half(h);
        } else {
            send_end_frame(h);
        }
        break;
    }

    case BL6_STATE_WAIT_SD_WRITE: {
        uint8_t rc = h->rx_buf[1];
        h->sdw_status = rc;
        if (h->phase == BL6_PHASE_NET_SD_WRITE_DATA) {
            if (h->sd_inst_burst_abort) {
                h->sd_inst_burst_abort = 0u;
                h->sd_inst_burst_left = 0u;
                net_dl_abort(h, "NET SD DOWNLOAD FAILED");
                break;
            }
            if (rc != 0u && h->sd_write_retries < 3u) {
                /* AVR closed CMD25 (Stop-Tran on 0xFE or CMD12 on SD err) and exited
                 * op_sd_write: retry just the failed sector as count=1, then resume! */
                h->sd_write_retries++;
                h->sd_retry_total++;
                h->sd_inst_burst_left = 1u;
                net_sd_send_one_sector(h, h->sd_inst_last_lba, h->sec_u.net_dl_buf);
                break;
            }
            if (rc != 0u) {
                h->sd_inst_burst_left = 0u;
                net_dl_abort_rc(h, "SD WRITE ERR", rc);
                break;
            }
            h->sd_write_retries = 0u;
            if (h->sd_inst_burst_left > 0u) {
                h->sd_inst_burst_left--;
            }
            net_sd_write_next_data_sector(h);
            break;
        }
        if (h->phase == BL6_PHASE_NET_SD_WRITE_FAT) {
            if (rc != 0u && h->sd_write_retries < 3u) {
                h->sd_write_retries++;
                uint32_t flba = h->fat_cur_lba + (h->sd_inst_fat_copy ? h->fat_sz_sectors : 0u);
                net_sd_send_one_sector(h, flba, h->icon_u.fat_sec_buf);
                break;
            }
            if (rc != 0u) {
                if (h->sd_inst_fat_after == SD_FLUSH_FREE_OLD) {
                    /* New file already committed in root dir; finish cleanly */
                    h->sd_inst_old_clus = 0u;
                    net_sd_finish_commit(h);
                } else {
                    net_dl_abort_rc(h, "FAT WRITE ERR", rc);
                }
                break;
            }
            h->sd_write_retries = 0u;
            if (h->num_fats >= 2u && h->sd_inst_fat_copy == 0u) {
                h->sd_inst_fat_copy = 1u;
                net_sd_send_one_sector(h, h->fat_cur_lba + h->fat_sz_sectors, h->icon_u.fat_sec_buf);
                break;
            }
            h->sd_inst_fat_dirty = 0u;
            if (h->sd_inst_fat_after == SD_FLUSH_LINK_PREV) {
                net_sd_read_fat_sec(h, fat_sec_of(h, h->sd_inst_prev_clus), SD_FAT_OP_LINK_PREV);
            } else if (h->sd_inst_fat_after == SD_FLUSH_WRITE_DATA) {
                h->sd_inst_sec_in_clus = 0u;
                net_sd_write_data_in_cur_clus(h);
            } else if (h->sd_inst_fat_after == SD_FLUSH_NEXT_SCAN) {
                h->sd_inst_fat_scan_sec++;
                if (h->sd_inst_fat_scan_sec >= h->fat_sz_sectors) {
                    net_dl_abort(h, "NO FREE SD CLUSTERS");
                } else {
                    net_sd_read_fat_sec(h, h->sd_inst_fat_scan_sec, SD_FAT_OP_FIND_NEXT);
                }
            } else if (h->sd_inst_fat_after == SD_FLUSH_LOAD_SCAN) {
                if (h->sd_inst_fat_scan_sec >= h->fat_sz_sectors) {
                    net_dl_abort(h, "NO FREE SD CLUSTERS");
                } else {
                    net_sd_read_fat_sec(h, h->sd_inst_fat_scan_sec, SD_FAT_OP_FIND_NEXT);
                }
            } else if (h->sd_inst_fat_after == SD_FLUSH_FREE_OLD) {
                net_sd_free_old_step(h);
            } else {
                /* SD_FLUSH_TO_DIR */
                net_sd_start_dir_read(h);
            }
            break;
        }
        if (h->phase == BL6_PHASE_NET_SD_DIR_WRITE) {
            if (rc != 0u && h->sd_write_retries < 3u) {
                h->sd_write_retries++;
                net_sd_send_one_sector(h, h->sd_inst_dir_lba, h->sec_u.sd_inst_dir_buf);
                break;
            }
            if (rc != 0u) {
                net_dl_abort_rc(h, "DIR WRITE ERR", rc);
                break;
            }
            h->sd_write_retries = 0u;
            if (h->sd_inst_old_clus >= 2u && h->sd_inst_old_clus != h->sd_inst_first_clus) {
                net_sd_free_old_step(h);
                break;
            }
            net_sd_finish_commit(h);
            break;
        }
#ifndef __XTENSA__
        if (rc != 0u) {
            h->sdw_remaining = 0u;
            h->sdw_done = 1u;
            h->phase = BL6_PHASE_UI;
            ui_statusf(h, "SD WRITE FAILED (RC=%u)", (unsigned)rc);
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
            ui_statusf(h, "SD WRITE COMPLETE");
            ui_render(h);
            flush_display_updates(h);
            send_end_frame(h);
        }
#endif
        break;
    }

    case BL6_STATE_WAIT_FLASH_PAGE: {
        uint8_t rc = h->rx_buf[1];
        if (h->phase == BL6_PHASE_NET_FLASH) {
            if (rc == 1u || rc == 3u) {
                uint32_t block_start = h->net_dl_offset - (uint32_t)h->net_dl_buf_fill;
                uint16_t page = (uint16_t)((block_start - 512u) / 256u) + (uint16_t)h->net_dl_page_half;
                const uint8_t *page_ptr = h->sec_u.net_dl_buf + (size_t)h->net_dl_page_half * 256u;
                delta_page_record(h, page, un_boot6_crc16(0u, page_ptr, 256u));
                h->flash_retries = 0u;
                if (rc == 1u) {
                    h->flash_written++;
                } else {
                    h->flash_unchanged++;
                }
            } else if (h->flash_retries < 3u) {
                h->flash_retries++;
                (void)net_flash_send_half(h);
                break;
            } else {
                net_dl_abort(h, "NET FLASH FAIL");
                break;
            }
            if (h->net_dl_page_half == 0u) {
                h->net_dl_page_half = 1u;
                if (net_flash_send_half(h)) {
                    net_flash_step_block(h);
                }
            } else {
                net_flash_step_block(h);
            }
            break;
        }
        if (h->phase == BL6_PHASE_UNFS_FLASH) {
            if (rc == 1u) {
                h->flash_written++;
            } else if (rc == 3u) {
                h->flash_unchanged++;
            } else {
                unfs_abort(h, "U:/ FLASH FAIL");
                break;
            }
            h->flash_cur_page++;
            if (h->flash_cur_page >= h->flash_total_pages || h->flash_cur_page >= BL6_MAX_FLASH_PAGES) {
                unfs_flash_send_half(h);
            } else if (h->unfs_page_half == 0u) {
                h->unfs_page_half = 1u;
                unfs_flash_send_half(h);
            } else {
                h->unfs_page_half = 0u;
                unfs_read_next_sector(h, BL6_PHASE_UNFS_FLASH);
            }
            break;
        }
#ifndef __XTENSA__
        if (rc == 1u) {
            h->flash_retries = 0u;
            h->flash_written++;
            h->flash_cur_page++;
            send_next_flash_page(h);
        } else if (rc == 3u) {
            h->flash_retries = 0u;
            h->flash_unchanged++;
            h->flash_cur_page++;
            send_next_flash_page(h);
        } else if (h->flash_retries < 3u) {
            h->flash_retries++;
            send_next_flash_page(h);
        } else {
            h->flash_err = 1u;
            h->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] = 0u;
            h->phase = BL6_PHASE_UI;
            ui_statusf(h, "FLASH FAILED AT PAGE %u",
                     (unsigned)h->flash_cur_page);
            ui_render(h);
            flush_display_updates(h);
            send_end_frame(h);
        }
#endif
        break;
    }

    case BL6_STATE_WAIT_EEPROM: {
        uint8_t rc = h->rx_buf[1];
        if (h->phase == BL6_PHASE_READ_BOOT_PREF) {
            if (rc == 0u) {
                h->boot_pref_val = h->rx_buf[2];
            }
            h->boot_pref_dirty = 0u;
            h->phase = BL6_PHASE_READ_EE_FLAGS;
            h->ee_flags_op = 1u;
            send_eeprom_rw(h, 0u, BL6_EEPROM_FLAGS_ADDR, 0u);
            break;
        }
        if (h->ee_flags_op != 0u) {
            uint8_t op = h->ee_flags_op;
            h->ee_flags_op = 0u;
            if (rc == 0u) {
                uint8_t raw = h->rx_buf[2];
                h->ee_flags = ((raw & 0xF0u) == BL6_EEFLAG_MAGIC) ? (uint8_t)(raw & 0x0Fu) : 0u;
            }
            if (op == 2u) {
                /* Re-run SD_Init so CMD59 + SPI clock divider apply immediately */
                h->phase = BL6_PHASE_REINIT_SD;
                send_sd_init(h);
                break;
            }
        } else {
            if (rc == 0u) {
                h->boot_pref_val = h->rx_buf[2];
            }
            h->boot_pref_dirty = 0u;
        }
        if (h->return_boot_cluster >= 2u) {
            uint32_t rclus = h->return_boot_cluster;
            h->return_boot_cluster = 0u;
            send_boot_sd(h, rclus);
            break;
        }
        if (!h->initial_scan_done) {
            h->initial_scan_done = 1u;
            /* One-shot AT+UNBOOT handoff (SD ROM, Online catalog ROM/ID, or "@U:/NAME.UZE") */
            if (h->pending_boot_target[0] != '\0') {
                char tgt[24];
                memcpy(tgt, h->pending_boot_target, sizeof(tgt));
                h->pending_boot_target[0] = '\0';
                bool cancelled = ((h->joy_cur & BL6_BTN_SELECT) != 0u) || (h->kb_scan == 0x76u);
                if (cancelled) {
                    ui_statusf(h, "BOOT CANCELLED");
                } else if (start_pending_boot_target(h, tgt)) {
                    break;
                }
            }
            /* Return-to-ROM hook (AT+UNRETURN): reload shell (e.g. UNOS.UZE) after child game reset */
            if (h->return_rom[0] != '\0') {
                bool cancelled = ((h->joy_cur & BL6_BTN_SELECT) != 0u) || (h->kb_scan == 0x76u);
                if (cancelled) {
                    clear_return_rom(h);
                    ui_statusf(h, "RETURN CANCELLED");
                    if (h->boot_pref_val == 2u) {
                        send_eeprom_rw(h, 1u, BL6_EEPROM_BOOT_ADDR, 1u);
                        break;
                    }
                } else if (h->sd_ok && h->dir_depth == 0u) {
                    uint32_t ret_clus = 0u;
                    for (uint8_t i = 0u; i < h->rom_count; ++i) {
                        char ftmp[13];
                        if (!rom_is_dir(&h->roms[i]) &&
                            strcasecmp_ascii(rom_get_filename(&h->roms[i], ftmp), h->return_rom) == 0 &&
                            h->roms[i].cluster >= 2u) {
                            ret_clus = h->roms[i].cluster;
                            break;
                        }
                    }
                    if (ret_clus >= 2u) {
                        if (!h->return_sticky) {
                            clear_return_rom(h);
                        }
                        if (h->boot_pref_val == 2u) {
                            h->return_boot_cluster = ret_clus;
                            send_eeprom_rw(h, 1u, BL6_EEPROM_BOOT_ADDR, 1u);
                            break;
                        }
                        send_boot_sd(h, ret_clus);
                        break;
                    }
                    char missing[13];
                    str_copy(missing, sizeof(missing), h->return_rom);
                    if (!h->return_sticky) {
                        clear_return_rom(h);
                    }
                    ui_statusf(h, "RETURN NOT FOUND: %.12s", missing);
                    if (h->boot_pref_val == 2u) {
                        send_eeprom_rw(h, 1u, BL6_EEPROM_BOOT_ADDR, 1u);
                        break;
                    }
                }
            } else if (h->boot_pref_val == 2u) {
                /* Stale armed EEPROM[0x16]==2 with no return target -> restore to 1 */
                send_eeprom_rw(h, 1u, BL6_EEPROM_BOOT_ADDR, 1u);
                break;
            }
            /* BL5 single-ROM auto-flash when enabled, in root, and no button held */
            if (h->auto_flash_single && h->sd_ok && h->dir_depth == 0u && h->joy_cur == 0u
#ifdef BL6_COMPACT_ROMS
                && h->sd_total_roms <= (uint16_t)h->rom_count
#endif
                ) {
                uint8_t game_cnt = 0u;
                uint32_t single_clus = 0u;
                for (uint8_t i = 0u; i < h->rom_count; ++i) {
                    char ftmp[13];
                    if (rom_is_dir(&h->roms[i])) continue;
                    const char *rfn = rom_get_filename(&h->roms[i], ftmp);
                    if (strcasecmp_ascii(rfn, "UZENET.UZE") == 0 ||
                        strcasecmp_ascii(rfn, "UN_TOOL.UZE") == 0) {
                        continue;
                    }
                    game_cnt++;
                    single_clus = h->roms[i].cluster;
                }
                if (game_cnt == 1u && single_clus >= 2u) {
                    send_boot_sd(h, single_clus);
                    break;
                }
            }
        }
        if (!h->online_synced && !h->t5_catalog_active &&
            ((un_boot6_baud_rate(h->baud_cfg) >= 220000u && h->io.http_get_range) ||
             (h->io.tunnel5_send && h->io.tunnel5_recv))) {
            (void)un_boot6_sync_online(h);
        } else if (h->online_synced) {
            reconcile_online_catalog(h);
        }
        if (!h->live_synced && h->io.http_get_range) {
            (void)sync_live_http(h, true);
        }
        if (!h->boot_sfx_played) {
            h->boot_sfx_played = 1u;
            un_boot6_play_sfx(h, BL6_SFX_BOOT);
        }
        if (un_boot6_baud_rate(h->baud_cfg) >= 220000u &&
            h->view_mode == BL6_VIEW_SD && maybe_start_icon_load(h)) {
            break;
        }
        h->phase = BL6_PHASE_UI;
        ui_commit_frame(h);
        poll_sys_info_post_frame(h);
        break;
    }

    case BL6_STATE_WAIT_SPIRAM_RD: {
        uint8_t rc = h->rx_buf[1];
        const uint8_t *data = h->rx_buf + 2u;
        uint16_t dlen = h->sp_rd_len;
        bool bad = (rc != 0u) || (rd_le16(h->rx_buf + 2u + dlen) != un_boot6_crc16(0u, data, dlen));
        if (h->phase == BL6_PHASE_SPIRAM_PROBE) {
            if (h->sp_probe_step == 0u) {
                if (bad) { start_sd_init(h); break; }
                h->sp_probe_b0 = data[0];
                h->sp_probe_step = 1u;
                send_spiram_read(h, BL6_SPIRAM_PROBE_HI, 1u);
            } else if (h->sp_probe_step == 1u) {
                if (bad) { start_sd_init(h); break; }
                h->sp_probe_b1 = data[0];
                uint8_t v0 = 0xA5u;
                h->sp_probe_step = 2u;
                send_spiram_write(h, BL6_SPIRAM_PROBE_LO, &v0, 1u);
            } else if (h->sp_probe_step == 4u) {
                h->sp_probe_pass = (!bad && data[0] == 0xA5u) ? 1u : 0u;
                h->sp_probe_step = 5u;
                send_spiram_read(h, BL6_SPIRAM_PROBE_HI, 1u);
            } else if (h->sp_probe_step == 5u) {
                if (bad || data[0] != 0x5Au) h->sp_probe_pass = 0u;
                h->sp_probe_step = 6u;
                send_spiram_write(h, BL6_SPIRAM_PROBE_LO, &h->sp_probe_b0, 1u);
            } else {
                /* Step 8: inspect 16-byte BootJacker BJOK/BJER result @ 0x1A000 */
                if (!bad && dlen == 16u &&
                    rd_le32(data + 12u) == (un_boot6_crc32_update(0xFFFFFFFFu, data, 12u) ^ 0xFFFFFFFFu)) {
                    if (memcmp(data, "BJOK", 4u) == 0) {
                        h->bjmb_status = 1u;
                        ui_statusf(h, "BL6 AVR UPDATED OK!");
                    } else if (memcmp(data, "BJER", 4u) == 0) {
                        h->bjmb_status = 2u;
                        ui_statusf(h, "BL6 AVR UPDATE ERR %u", (unsigned)data[5]);
                    }
                }
                start_sd_init(h);
            }
            break;
        }
        if (h->phase == BL6_PHASE_SPIRAM_CACHE_RD) {
            if (h->sp_cache_op == 1u && h->sel_idx < h->rom_count) {
                const UnBoot6RomEntry *e = &h->roms[h->sel_idx];
                if (!bad && dlen == BL6_SPIRAM_CACHE_SLOT_SZ &&
                    spiram_cache_hdr_valid(data, e->cluster, e->file_size, h->sd_vbr_fp16) &&
                    rd_le16(data + 60u) == un_boot6_crc16(0u, data + 64u, BL6_SPIRAM_CACHE_SLOT_SZ - 64u)) {
                    h->sp_cache_hits++;
#ifdef BL6_COMPACT_ROMS
                    (void)vis_meta_store_from_cache(h, e->cluster, data);
                    h->sel_year = rd_le16(data + 14u);
                    str_copy(h->sel_author, sizeof(h->sel_author), (const char *)(data + 48u));
#else
                    h->roms[h->sel_idx].psupport = data[18];
                    h->roms[h->sel_idx].pdefault = data[19];
                    h->roms[h->sel_idx].has_icon = data[17];
#endif
                    str_copy(h->sel_desc1, sizeof(h->sel_desc1), (const char *)(data + 320u));
                    str_copy(h->sel_desc2, sizeof(h->sel_desc2), (const char *)(data + 352u));
                    h->sel_jamma = 0u;
                    h->sel_spiram_banks = 0u;
                    h->sel_uart = 0u;
                    h->sel_video = 0u;
                    h->sel_dep_len = 0u;
                    if (data[17] != 0u) {
                        memcpy(h->icon_u.icons.icon_raw, data + 64u, 256u);
                        memcpy(h->icon_u.icons.icon_buf, data + 64u, 256u);
                        h->sel_sp_icon_addr = spiram_cache_slot_addr(e->cluster) + 64u;
                        h->icon_dirty = 1u;
                        h->icon_send_part = 0u;
                        h->icon_cur_overlap = 0u;
                    }
                    h->icon_loaded_idx = h->sel_idx;
#ifdef BL6_COMPACT_ROMS
                    if (!ntbl_is_known(h, h->sel_idx)) {
                        ntbl_pack_from_slot64(h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, data);
                        h->ntbl_wr_idx = 0xFFu;
                        ntbl_set_known(h, h->sel_idx);
                        h->phase = BL6_PHASE_SPIRAM_CACHE_WR;
                        send_spiram_write(h, BL6_SPIRAM_NTBL_BASE + (uint32_t)h->sel_idx * BL6_SPIRAM_NTBL_SLOT,
                                          h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, BL6_SPIRAM_NTBL_SLOT);
                        break;
                    }
#endif
                    h->phase = BL6_PHASE_UI;
                    ui_commit_frame(h);
                    poll_sys_info_post_frame(h);
                    break;
                }
                /* Cache miss -> read 512 B .UZE header from SD */
                h->phase = BL6_PHASE_LOAD_ICON;
                send_sd_read(h, cluster_to_lba(h, e->cluster));
                break;
            }
#ifdef BL6_COMPACT_ROMS
            if (h->sp_cache_op == 2u) {
                /* 1-shot batch Name Table load for up to 15 visible rows! */
                bool ok_len = (!bad && dlen >= (uint16_t)h->ntbl_rd_cnt * BL6_SPIRAM_NTBL_SLOT);
                for (uint8_t k = 0u; k < h->ntbl_rd_cnt; ++k) {
                    uint8_t idx = (uint8_t)(h->ntbl_rd_base + k);
                    if (ok_len && ntbl_record_valid(h, idx, data + (size_t)k * BL6_SPIRAM_NTBL_SLOT)) {
                        h->sp_cache_hits++;
                        ntbl_store_vis_from_rec(h, idx, data + (size_t)k * BL6_SPIRAM_NTBL_SLOT);
                    } else if (idx < (uint8_t)(sizeof(h->ntbl_known) * 8u)) {
                        /* Clear stale/failed bit so fallback per-row load never spins */
                        h->ntbl_known[idx >> 3] &= (uint8_t)~(1u << (idx & 7u));
                    }
                }
                h->phase = BL6_PHASE_UI;
                ui_commit_frame(h);
                break;
            }
            if (h->sp_cache_op == 3u) {
                /* Background 16-slot Name Table verification sweep (0 SD reads!) */
                if (!bad && dlen >= (uint16_t)h->ntbl_rd_cnt * BL6_SPIRAM_NTBL_SLOT) {
                    for (uint8_t k = 0u; k < h->ntbl_rd_cnt; ++k) {
                        uint8_t idx = (uint8_t)(h->ntbl_rd_base + k);
                        if (ntbl_record_valid(h, idx, data + (size_t)k * BL6_SPIRAM_NTBL_SLOT)) {
                            ntbl_set_known(h, idx);
                        }
                    }
                }
                h->phase = BL6_PHASE_UI;
                send_end_frame(h);
                break;
            }
            if (h->sp_cache_op == 0u) {
                uint8_t ridx = ntbl_find_rom_idx(h, h->vis_load_clus);
                uint32_t fsz = (ridx < h->rom_count) ? h->roms[ridx].file_size : 0u;
                if (!bad && dlen >= 64u &&
                    spiram_cache_hdr_valid(data, h->vis_load_clus, fsz, h->sd_vbr_fp16)) {
                    h->sp_cache_hits++;
                    if (!h->ntbl_prewarm_active) {
                        (void)vis_meta_store_from_cache(h, h->vis_load_clus, data);
                    }
                    if (ridx < h->rom_count && !ntbl_is_known(h, ridx)) {
                        ntbl_pack_from_slot64(h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, data);
                        h->ntbl_wr_idx = 0xFFu;
                        ntbl_set_known(h, ridx);
                        h->phase = BL6_PHASE_SPIRAM_CACHE_WR;
                        send_spiram_write(h, BL6_SPIRAM_NTBL_BASE + (uint32_t)ridx * BL6_SPIRAM_NTBL_SLOT,
                                          h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, BL6_SPIRAM_NTBL_SLOT);
                        break;
                    }
                    h->ntbl_prewarm_active = 0u;
                    h->phase = BL6_PHASE_UI;
                    ui_commit_frame(h);
                    break;
                }
                h->phase = BL6_PHASE_LOAD_VIS_META;
                send_sd_read(h, cluster_to_lba(h, h->vis_load_clus));
                break;
            }
#endif
        }
        h->phase = BL6_PHASE_UI;
        ui_commit_frame(h);
        break;
    }

    case BL6_STATE_WAIT_SPIRAM_WR: {
        uint8_t rc = h->rx_buf[1];
        if (h->phase == BL6_PHASE_SPIRAM_PROBE) {
            if (h->sp_probe_step == 2u) {
                if (rc != 0u) { start_sd_init(h); break; }
                uint8_t v1 = 0x5Au;
                h->sp_probe_step = 3u;
                send_spiram_write(h, BL6_SPIRAM_PROBE_HI, &v1, 1u);
            } else if (h->sp_probe_step == 3u) {
                if (rc != 0u) {
                    h->sp_probe_pass = 0u;
                    h->sp_probe_step = 6u;
                    send_spiram_write(h, BL6_SPIRAM_PROBE_LO, &h->sp_probe_b0, 1u);
                    break;
                }
                h->sp_probe_step = 4u;
                send_spiram_read(h, BL6_SPIRAM_PROBE_LO, 1u);
            } else if (h->sp_probe_step == 6u) {
                h->sp_probe_step = 7u;
                send_spiram_write(h, BL6_SPIRAM_PROBE_HI, &h->sp_probe_b1, 1u);
            } else {
                h->spiram_ok = (rc == 0u && h->sp_probe_pass) ? 1u : 0u;
                if (h->spiram_ok) {
                    h->sp_probe_step = 8u;
                    send_spiram_read(h, BL6_SPIRAM_BJMB_BASE, 16u);
                } else {
                    start_sd_init(h);
                }
            }
            break;
        }
        if (h->phase == BL6_PHASE_NET_FLASH || h->phase == BL6_PHASE_BJMB_STAGE) {
            if (rc != 0u) {
                if (h->sp_wr_retries < 3u) {
                    h->sp_wr_retries++;
                    send_spiram_write(h, h->sp_wr_addr, h->sec_u.net_dl_buf, h->sp_wr_len);
                } else {
                    net_dl_abort_rc(h, "SPIRAM WR ERR", rc);
                }
                break;
            }
            h->sp_wr_retries = 0u;
            if (h->phase == BL6_PHASE_BJMB_STAGE) {
                bjmb_stage_step(h);
            } else {
                net_flash_step_block(h);
            }
            break;
        }
        if (h->phase == BL6_PHASE_SPIRAM_CACHE_WR) {
#ifdef BL6_COMPACT_ROMS
            if (h->ntbl_wr_idx < h->rom_count) {
                uint8_t widx = h->ntbl_wr_idx;
                h->ntbl_wr_idx = 0xFFu;
                ntbl_set_known(h, widx);
                send_spiram_write(h, BL6_SPIRAM_NTBL_BASE + (uint32_t)widx * BL6_SPIRAM_NTBL_SLOT,
                                  h->sec_u.tx_scratch + BL6_SPIRAM_CACHE_SLOT_SZ, BL6_SPIRAM_NTBL_SLOT);
                break;
            }
            bool was_prewarm = (h->ntbl_prewarm_active != 0u);
            h->ntbl_prewarm_active = 0u;
            h->phase = BL6_PHASE_UI;
            if (was_prewarm) {
                send_end_frame(h);
            } else {
                ui_commit_frame(h);
                poll_sys_info_post_frame(h);
            }
#else
            h->phase = BL6_PHASE_UI;
            ui_commit_frame(h);
            poll_sys_info_post_frame(h);
#endif
            break;
        }
        h->phase = BL6_PHASE_UI;
        ui_commit_frame(h);
        break;
    }

    case BL6_STATE_WAIT_FLASH_SPIRAM: {
        uint8_t rc = h->rx_buf[1];
        if (rc != 0u) {
            net_dl_abort_rc(h, "SPIRAM FLASH ERR", rc);
        } else {
            net_flash_finish(h);
        }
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
        return true;
    }

    default:
        break;
    }
    return false;
}

void un_boot6_set_lan_ip(UnBoot6Host *h, const char *ip)
{
    if (!h) {
        return;
    }
    if (ip && ip[0]) {
        str_copy(h->lan_ip, sizeof(h->lan_ip), ip);
    } else {
        h->lan_ip[0] = '\0';
    }
}

void un_boot6_set_ram_return(UnBoot6Host *h, const char *rom)
{
    if (!h) {
        return;
    }
    if (rom && rom[0]) {
        str_copy(h->return_rom, sizeof(h->return_rom), rom);
        h->return_sticky = 0u;
        h->return_ram_only = 1u;
    } else if (h->return_ram_only) {
        h->return_rom[0] = '\0';
        h->return_ram_only = 0u;
    }
}

void un_boot6_set_pending_boot(UnBoot6Host *h, const char *target)
{
    if (!h) {
        return;
    }
    if (target && target[0]) {
        str_copy(h->pending_boot_target, sizeof(h->pending_boot_target), target);
    } else {
        h->pending_boot_target[0] = '\0';
    }
}

void un_boot6_notify_lan_ctl(UnBoot6Host *h)
{
    if (!h) return;
    bool was_off = (h->lan_ctl_ticks == 0u);
    h->lan_ctl_ticks = 180u;
    if (was_off && h->phase == BL6_PHASE_UI) {
        ui_render(h);
    }
}

void un_boot6_inject_input(UnBoot6Host *h, uint16_t joy_mask, bool is_mouse,
                           uint8_t mx, uint8_t my, uint8_t kb_scan, uint8_t frames)
{
    if (!h || !h->lan_push || frames == 0u) {
        return;
    }
    h->inj_joy_mask = joy_mask;
    h->inj_mouse = is_mouse ? 1u : 0u;
    h->inj_mx = mx;
    h->inj_my = my;
    h->inj_kb_scan = kb_scan;
    h->inj_frames = (frames > 60u) ? 60u : frames;
    un_boot6_notify_lan_ctl(h);
}

void un_boot6_init(UnBoot6Host *h, const UnBoot6Io *io, uint8_t baud_cfg)
{
    memset(h, 0, sizeof(*h));
#ifdef BL6_COMPACT_ROMS
    h->ntbl_wr_idx = 0xFFu;
#endif
#ifndef __XTENSA__
    h->max_roms = BL6_MAX_ROMS;
    h->max_online = BL6_MAX_ONLINE;
#endif
    if (io) {
        h->io = *io;
    }
    h->baud_cfg = (baud_cfg <= BL6_BAUD_CFG_MAX) ? baud_cfg : BL6_BAUD_CFG_1790K;
    h->state = BL6_STATE_PROBE;
    h->phase = BL6_PHASE_INIT;
    h->icon_loaded_idx = 0xFFu;
    h->net_crc_boot_idx = 0xFFu;
    h->ui_ctrl[BL6_CTRL_ICON_Y] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_CUR_COL_P1] = 1u;
    h->ui_ctrl[BL6_CTRL_HL_LINE] = BL6_CUR_HIDDEN;
    h->ui_ctrl[BL6_CTRL_HL_COLOR] = 0x11u;
    h->ui_ctrl[BL6_CTRL_CUR_Y] = BL6_CUR_HIDDEN;
    h->mouse_x = 114;
    h->mouse_y = 96;
    h->auto_flash_single = 1u; /* BL5 parity: single-ROM auto-flash enabled by default */
    h->online_tier_filter = BL6_TIER_ALL; /* Show all fetched ROMs immediately (L filters OFF/WIP) */
    prefs_load(h);
    apply_theme(h, h->theme_preset);
}

#ifdef __XTENSA__
void un_boot6_set_storage(UnBoot6Host *h, UnBoot6RomEntry *roms, uint8_t max_roms,
                          UnBoot6OnlineEntry *online, uint8_t max_online)
{
    if (!h) {
        return;
    }
    h->roms = roms;
    h->max_roms = roms ? max_roms : 0u;
    h->online = online;
    h->max_online = online ? max_online : 0u;
}
#endif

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
        } else if (h->state == BL6_STATE_WAIT_SPIRAM_RD && h->rx_len == 2u && h->rx_buf[1] == 0u) {
            h->rx_need = (uint16_t)(2u + h->sp_rd_len + 2u);
        }

        if (h->rx_len >= h->rx_need) {
            if (on_reply_complete(h)) {
                return;
            }
        }
    }
}
