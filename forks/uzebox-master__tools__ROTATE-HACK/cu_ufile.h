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



/*
** UzeRom header provided information(512 bytes)
*/
//#pragma pack(1)
typedef struct{
 uint8 marker[6];   /* 0x00-0x05: Marker 'UZEBOX' */
 uint8 version;     /* 0x06: Header version */
 uint8 target;      /* 0x07: Target UC; ATMega644 = 0, ATMega1284 = 1 */
 uint32 pmemsize;   /* 0x08-0x11: Occupied program memory size */
 uint16 year;       /* 0x12-0x13: Release year */
 uint8 name[32];    /* 0x14-0x2D: Name of program (Zero terminated) */
 uint8 author[32];  /* 0x2E-0x4D: Name of author (Zero terminated) */
 uint8 icon[256];   /* 0x4E-0x14D: 16 x 16 icon using the Uzebox palette */
 uint32 crc32;      /* 0x14E-0x151: CRC of the program */
 uint8 psupport;    /* 0x152: Peripherals supported */
 uint8 desc[64];    /* 0x153-0x192: Description (Zero terminated) */
 uint8 pdefault;    /* 0x193: Peripherals default on(Emulator) */
 uint8 jamma;       /* 0x194: JAMMA Options(Rotation/Mirroring) */
 /* uint8 reserved[112] 0x195-0x1FF: Future use */
}cu_ufile_header_t;
//#pragma pack()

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


#endif
