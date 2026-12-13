/*
 *  Virtual FAT16 filesystem
 *
 *  Copyright (C) 2016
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



#ifndef CU_VFAT_H
#define CU_VFAT_H



#include "types.h"


/* Size of Root directory. Should not be changed (this module is designed to
** support changing it, but later the state saves might not be) */
#define CU_VFAT_ROOT_SIZE     512U

/* Size of System area in bytes */
#define CU_VFAT_SYS_SIZE      ((0x201U * 512U) + (CU_VFAT_ROOT_SIZE * 32U))

/* Size of Host filenames. Should not be changed. (this module is designed to
** support changing it, but later the state saves might not be) */
#define CU_VFAT_HNAME_SIZE    64U


/* Virtual FAT16 filesystem structure */
typedef struct{
 uint8 sys[CU_VFAT_SYS_SIZE]; /* The system area of the file system (MBR, FATs, root dir) */
 uint8 rwbuf[512U];           /* Read / Write buffer, collecting a sector of data */
 char  hnames[CU_VFAT_ROOT_SIZE][CU_VFAT_HNAME_SIZE]; /* Host filenames */
 boole isacc;                 /* Whether the Virtual FAT was accessed since reset */
}cu_state_vfat_t;


/*
** Resets the virtual filesystem. This requests it building new filesystem
** structures according to the underlaying source.
*/
void  cu_vfat_reset(void);


/*
** Selects whether the next reset puts the host folder's subfolders on the card
** (default), and tells whether the current card lacks any because of this.
*/
void  cu_vfat_set_subfolders(boole enable);

/*
** Same card for both netplay players: only the files which both have, in the
** same order. The host scans its folder for a list of file ids, the guest finds
** which of these it has (a bit for each), and the host accepts that. After
** that cu_vfat_share_set() makes resets build that card; game is the loaded
** game's 8.3 name on it. cu_vfat_share_hidden() counts the files left off, but
** not emulator files and other games, and gives the first one's name.
*/
#define CU_VFAT_SHARE_MAX 256U
#define CU_VFAT_SHARE_ID  8U
auint cu_vfat_share_scan(uint8* ids);
void  cu_vfat_share_match(uint8 const* ids, auint count, uint8* bits);
void  cu_vfat_share_accept(uint8 const* bits);
void  cu_vfat_share_set(boole enable, uint8 const* game);
auint cu_vfat_share_hidden(char* name, auint len);
void  cu_vfat_tofat(char const* name, uint8* dest);
boole cu_vfat_subfolders_hidden(void);


/*
** Reads a byte from a given byte position in the file system's (virtual) disk
** image. Note that a FAT16 volume is at most 2^31 bytes large (64K * 32Kbytes
** clusters), so a 32 bit value is sufficient to address it. Reading the first
** byte of a sector triggers buffering the sector, subsequent bytes are always
** returned from within the buffer.
*/
auint cu_vfat_read(auint pos);


/*
** Writes a byte to the given byte position in the file system's (virtual)
** disk image. Writing the last byte of a sector triggers writing out the
** buffered sector (so ideally a sector should be filled up as a sequence of
** writes).
*/
void  cu_vfat_write(auint pos, auint data);


/*
** Returns virtual filesystem state. It may be written, then the
** cu_vfat_update() function has to be called to rebuild any internal state
** depending on it.
*/
cu_state_vfat_t* cu_vfat_get_state(void);


/*
** Rebuild internal state according to the current state. Call after writing
** the filesystem state.
*/
void  cu_vfat_update(void);


/*
** Returns whether the virtual filesystem was accessed since reset. If a read
** or write happens to it, then it is accessed. This can be used to decide
** whether to add the filesystem's state to a state save.
*/
boole cu_vfat_isaccessed(void);

/* Stable virtual-FAT role identifiers are also used by debugger breakpoint
** configuration, so keep the small numeric definitions available in all
** builds. The actual snapshot machinery remains debugger-only. */
#define CU_VFAT_DEBUG_ROLE_UNKNOWN     0U
#define CU_VFAT_DEBUG_ROLE_BOOT        1U
#define CU_VFAT_DEBUG_ROLE_FAT1        2U
#define CU_VFAT_DEBUG_ROLE_FAT2        3U
#define CU_VFAT_DEBUG_ROLE_ROOT        4U
#define CU_VFAT_DEBUG_ROLE_FILE        5U
#define CU_VFAT_DEBUG_ROLE_DIRECTORY   6U
#define CU_VFAT_DEBUG_ROLE_SPARSE      7U
#define CU_VFAT_DEBUG_ROLE_UNALLOCATED 8U
#define CU_VFAT_DEBUG_PATH_SIZE      1024U

#ifdef ENABLE_DEBUGGER
/* Side-effect-free debugger snapshot of one virtual FAT sector. System-area
** sectors can be returned directly in "stream"; for data sectors the API may
** overlay the existing rwbuf only when the SD state machine proves it belongs
** to the requested sector. "backing" is reconstructed without moving
** FILESYS_CH_SD. This is intentionally not used by normal emulation. */

typedef struct{
 auint sector;
 auint file_offset;
 auint role;
 auint cluster;
 auint sector_in_cluster;
 auint fat_copy;
 auint fat_first_cluster;
 boole owner_valid;
 boole owner_is_dir;
 auint chain_index;
 auint start_cluster;
 auint next_cluster;
 auint entry_sector;
 auint entry_index;
 auint parent_cluster;
 auint attr;
 boole stream_valid;
 boole backing_valid;
 uint8 stream[512U];
 uint8 backing[512U];
 char source[CU_VFAT_DEBUG_PATH_SIZE];
}cu_vfat_debug_sector_t;
boole cu_vfat_debug_sector_snapshot(auint sector, boole include_backing, cu_vfat_debug_sector_t* out);
#endif

/* Variable-length VFAT savestate helpers. The serialized image begins with
** cu_state_vfat_t for backward compatibility, followed by sparse nested
** directory state only when present. */
auint cu_vfat_state_size(void);
boole cu_vfat_state_save(uint8* dst, auint size);
boole cu_vfat_state_validate(uint8 const* src, auint size);
boole cu_vfat_state_load(uint8 const* src, auint size);

/* Session-local block overlay used by input movies. TRUE means handled. */
typedef boole (*cu_vfat_read_hook_t)(auint pos, auint* data);
typedef boole (*cu_vfat_write_hook_t)(auint pos, auint data);
void cu_vfat_set_io_hooks(cu_vfat_read_hook_t read_hook, cu_vfat_write_hook_t write_hook);

/* Called with a message, once per file each time the card is built, when a
** change to a file cannot reach the host folder (SdAllowNewFiles=0: a new
** file, growth past the host file's size, or a rename). The card keeps the
** refused data in memory, so the program reads back what it wrote, until the
** card is rebuilt. path is the file's name on the card ("saves/hi.dat"). */
typedef void (*cu_vfat_notice_hook_t)(char const* path, char const* msg);
void cu_vfat_set_notice_hook(cu_vfat_notice_hook_t hook);

/* Once SdAllowNewFiles is on: puts what the host refused so far on the host
** (new folders and files, growth), as the card has it. Renames stay refused:
** the host file keeps its old name. Returns the number of files saved. */
auint cu_vfat_commit_refused(void);


#endif
