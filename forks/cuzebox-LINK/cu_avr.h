/*
 *  AVR microcontroller emulation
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



#ifndef CU_AVR_H
#define CU_AVR_H



#include "cu_types.h"


/*
** Auto-fuses the CPU based on ROM contents and boot priority. The bootpri
** flag requests prioritizing the bootloader when set TRUE, otherwise game is
** prioritized (used when both a game and a bootloader appears to be present
** in the ROM). This should be called before reset unless the CPU state is
** already loaded (which includes fuse bits).
*/
void  cu_avr_autofuse(boole bootpri);


/*
** Resets the CPU as if it was power-cycled. It properly initializes
** everything from the state as if cu_avr_crom_update() and cu_avr_io_update()
** was called.
*/
void  cu_avr_reset(void);


/*
** Run emulation. Returns according to the return values defined in cu_types
** (emulating up to about 2050 cycles).
*/
auint cu_avr_run(void);


/*
** Returns emulator's cycle counter. It may be used to time emulation when it
** doesn't generate proper video signal. This is the cycle member of the CPU
** state (32 bits wrapping).
*/
auint cu_avr_getcycle(void);



/*
** Clears all debugger breakpoints.
*/
void  cu_avr_breakpoints_clear(void);


/*
** Sets or clears a debugger breakpoint at the specified program word address.
*/
void  cu_avr_breakpoint_set(auint word_addr, boole enable);


/*
** Returns whether a debugger breakpoint is set at the specified program word
** address.
*/
boole cu_avr_breakpoint_get(auint word_addr);


/*
** Finds the next debugger breakpoint at or after the specified program word
** address. Returns TRUE if found and stores the address into out_word_addr.
*/
boole cu_avr_breakpoint_next(auint start_word_addr, auint* out_word_addr);

/*
** Sets or clears a temporary execute breakpoint used by debugger navigation
** helpers such as run-to-cursor / step-over / step-out. This breakpoint is
** not part of the normal user breakpoint map and is cleared automatically
** when it fires.
*/
void  cu_avr_temp_break_set(auint word_addr, boole enable);
void  cu_avr_temp_break_clear(void);
boole cu_avr_temp_break_get(auint* out_word_addr);

/*
** Arms a debugger single-instruction step countdown. When nonzero, the AVR
** core stops with CU_BREAK after the requested number of instructions have
** executed. This is separate from frame stepping.
*/
void  cu_avr_debug_step_instructions(auint count);
void  cu_avr_debug_step_clear(void);
boole cu_avr_debug_step_active(void);

#define CU_AVR_WATCH_REGION_SRAM  0U
#define CU_AVR_WATCH_REGION_IO    1U
#define CU_AVR_WATCH_READ         0x01U
#define CU_AVR_WATCH_WRITE        0x02U
#define CU_AVR_WATCH_SLOTS        8U

void  cu_avr_watchpoints_clear(void);
void  cu_avr_watchpoint_set(auint slot, boole enable, auint region, auint flags, auint start_addr, auint end_addr);
boole cu_avr_watchpoint_get(auint slot, boole* out_enable, auint* out_region, auint* out_flags, auint* out_start_addr, auint* out_end_addr);
boole cu_avr_watchpoint_next(auint start_slot, auint* out_slot);
boole cu_avr_watchpoint_get_last(boole clear, auint* out_slot, auint* out_region, auint* out_flags, auint* out_addr, auint* out_value, auint* out_pc);

/*
** Return current row. Note that continuing emulation will modify the returned
** structure's contents.
*/
cu_row_t const* cu_avr_get_row(void);


/*
** Return frame info. Note that continuing emulation will modify the returned
** structure's contents.
*/
cu_frameinfo_t const* cu_avr_get_frameinfo(void);


/*
** Returns memory access info block. It can be written (with zeros) to clear
** flags which are only set by the emulator. Note that the highest 256 bytes
** of the RAM come first here! (so address 0x0100 corresponds to AVR address
** 0x0100)
*/
uint8* cu_avr_get_meminfo(void);


/*
** Returns I/O register access info block. It can be written (with zeros) to
** clear flags which are only set by the emulator. It doesn't reflect implicit
** accesses, only those explicitly performed by read or write operations.
*/
uint8* cu_avr_get_ioinfo(void);


/*
** Returns whether the EEPROM changed since the last clear of this indicator.
** Calling cu_avr_io_update() clears this indicator (as well as resetting by
** cu_avr_reset()). Passing TRUE also clears it. This can be used to save
** EEPROM state to persistent storage when it changes.
*/
boole cu_avr_eeprom_ischanged(boole clear);


/*
** Returns whether the Code ROM changed since the last clear of this
** indicator. Calling cu_avr_io_update() clears this indicator (as well as
** resetting by cu_avr_reset()). Passing TRUE also clears it. This can be used
** to save Code ROM state to persistent storage when it changes.
*/
boole cu_avr_crom_ischanged(boole clear);


/*
** Returns whether the Code ROM was modified since reset. This can be used to
** determine if it is necessary to include the Code ROM in a save state.
** Internal Code ROM writes and the cu_avr_crom_update() function can set it.
*/
boole cu_avr_crom_ismod(void);


/*
** Returns AVR CPU state structure. It may be written, the Code ROM must be
** recompiled (by cu_avr_crom_update()) if anything in that area was updated
** or freshly written, and the IO space needs to be updated (by
** cu_avr_io_update()) if anything in that area was modified.
*/
cu_state_cpu_t* cu_avr_get_state(void);


/*
** Updates a section of the Code ROM. This must be called after writing into
** the Code ROM so the emulator recompiles the affected instructions. The
** "base" and "len" parameters specify the range to update in bytes.
*/
void  cu_avr_crom_update(auint base, auint len);


/*
** Updates the I/O area. If any change is performed in the I/O register
** contents (iors, 0x20 - 0xFF), this have to be called to update internal
** emulator state over it. It also updates state related to additional
** variables in the structure (such as the watchdog timer).
*/
void  cu_avr_io_update(void);


/*
** Returns last measured interval between WDR calls. Returns begin and end
** (word) addresses of WDR instructions into beg and end.
*/
auint cu_avr_get_lastwdrinterval(auint* beg, auint* end);


#endif
