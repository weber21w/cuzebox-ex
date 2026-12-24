/*
 *  UzeRom file parser
 *
 *  Copyright (C) 2016 - 2017
 *    Sandor Zsuga (Jubatian)
 *  Uzem (the base of CUzeBox) is copyright (C)
 *    David Etherton,
 *    Eric Anderton,
 *    Alec Bourque (Uze),
 *    Filipe Rinaldi,
 *    Sandor Zsuga (Jubatian),
 *    Matt Pandina (Artcfox)
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/



#ifndef CU_UFILE_H
#define CU_UFILE_H



#include "types.h"



#define PERIPHERAL_MOUSE 1
#define PERIPHERAL_KEYBOARD 2
#define PERIPHERAL_LIGHTGUN 4
#define PERIPHERAL_MULTITAP 8
#define PERIPHERAL_SPIRAM 16
#define PERIPHERAL_ESP8266 32
#define PERIPHERAL_ESP8266_AP 64
#define PERIPHERAL_MIC 128

/* 0x19B: low nibble = supported UART types, high nibble = defaults. */
#define VIDEO_AREA_WEIGHTED 0x04U /* 0x19C: areaweight=0/1 */

#define UART_UZELINK_SUPPORT 0x01U
#define UART_UZELINK_DEFAULT 0x10U

#define JAMMA_ROTATE_90 1
#define JAMMA_ROTATE_180 2
#define JAMMA_ROTATE_270 4
#define JAMMA_FLIP_H 8
#define JAMMA_FLIP_V 16
#define JAMMA_B0 32 //future use...
#define JAMMA_B1 64
#define JAMMA_B2 128



/*
** UzeRom header provided information
*/
typedef struct{
 auint version;     /* Header version (always 1) */
 auint target;      /* Target UC; ATMega644 = 0 */
 auint pmemsize;    /* Occupied program memory size */
 auint year;        /* Release year */
 uint8 name[32];    /* Name of program (Zero terminated) */
 uint8 author[32];  /* Name of author (Zero terminated) */
 uint8 icon[256];   /* 16 x 16 icon using the Uzebox palette */
 auint crc32;       /* CRC of the program */
 uint8 psupport;    /* Peripherals supported */
 uint8 desc[64];    /* Description (Zero terminated) */
 uint8 pdefault;    /* Peripherals default on(Emulator) */
 uint8 jamma;       /* JAMMA Options(Rotation/Mirroring) */
 uint8 spiram_banks;/* Ideal SPI RAM size(in 64K banks) */
 uint8 sd_timing;   /* 0x19A: 0=unspecified, 1=slow, 2=normal, 3=fast; other values reserved */
 uint8 video;       /* 0x19C: bit 0 enables interlace, bit 1 selects weave, bit 2 requests area sampling */
 uint8 uart;        /* 0x19B: UART connection support/default flags */
}cu_ufile_header_t;


/*
** Attempts to load the passed file into code memory. The code memory is not
** cleared, so bootloader image or other contents may be added before this if
** there are any.
**
** The code memory must be 64 KBytes.
**
** Returns TRUE if the loading was successful.
*/
boole cu_ufile_load(char const* fname, uint8* cmem, cu_ufile_header_t* head);

/*
** Attempts to load a UzeRom image from a memory buffer.
*/
boole cu_ufile_load_buf(uint8 const* src, auint src_len, uint8* cmem, cu_ufile_header_t* head);

/*
** Builds a UzeRom image into the supplied destination buffer. Returns the
** image size on success or zero on failure.
*/
auint cu_ufile_build_image(uint8* dst, auint dst_cap, uint8 const* cmem, cu_ufile_header_t const* head);

/*
** Returns a CRC32 over a block of data using the standard reflected
** polynomial used by UzeRom program CRC fields.
*/
uint32 cu_ufile_crc32(uint8 const* data, auint len);


#endif
