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
#include "cu_hw_features.h"

/* Optional display-only horizontal sync recovery, disabled by default. */
void cu_avr_set_interlace(boole enable);
boole cu_avr_interlace_enabled(void);
boole cu_avr_interlace_field(auint *parity);
void cu_avr_set_tv_sync(boole enable);
void cu_avr_set_tv_sync_recovery(auint percent);
void cu_avr_set_tv_sync_strength(auint percent);
int cu_avr_get_tv_sync_offset(void);


/*
** Auto-fuses the CPU based on ROM contents and boot priority. The bootpri
** flag requests prioritizing the bootloader when set TRUE, otherwise game is
** prioritized (used when both a game and a bootloader appears to be present
** in the ROM). This should be called before reset unless the CPU state is
** already loaded (which includes fuse bits).
*/
void  cu_avr_autofuse(boole bootpri);

/*
** Fuses given by the user (CLI, config or debugger API) override the
** automatic ones at every cu_avr_autofuse(). Index 0: low, 1: high,
** 2: extended fuse, 3: lock bits; a negative value returns the byte to
** automatic. A user high fuse disables automatic BOOTRST selection. The
** current value changes at once; BOOTRST applies at the next reset and
** BOOTSZ immediately (boot section start for IVSEL and SPM).
*/
void  cu_avr_fuse_set_user(auint index, int value);
boole cu_avr_fuse_get_user(auint index, auint* value);
auint cu_avr_fuse_get(auint index);
void  cu_avr_fuse_set_all(uint8 const* bytes);
auint cu_avr_reset_vector(void);
auint cu_avr_boot_start(void);

/*
** SPM only executes from the boot section when enabled (as on hardware).
** Off by default, so self-programming from anywhere keeps working.
*/
void  cu_avr_set_spm_boot_only(boole enable);

/*
** While an SPM fuse or signature read window is open, LPM sees those bytes
** in place of Code ROM 0..5. A caller running emulation calls resume before
** and suspend after its cu_avr_run() calls, so other code sees real flash.
*/
void  cu_avr_flash_rd_resume(void);
void  cu_avr_flash_rd_suspend(void);
boole cu_avr_get_spm_boot_only(void);


/*
** Resets the CPU as if it was power-cycled. It properly initializes
** everything from the state as if cu_avr_crom_update() and cu_avr_io_update()
** was called.
*/
void  cu_avr_reset(void);

/*
** Hardware-strictness options for debugging, all off by default. They change
** emulation, so they are never saved and the API refuses them during netplay.
**
** SPI timing margin: each SPI transfer completes margin cycles late, plus a
** pseudo-random 0..jitter cycles drawn from seed, like a marginal board.
*/
void  cu_avr_spi_timing_set(auint margin, auint jitter, uint32 seed);
void  cu_avr_spi_timing_get(auint* margin, auint* jitter, uint32* seed, uint64_t* delayed);
/* Power-on SRAM contents at each cu_avr_reset(). KEEP is the historical
** behaviour (contents survive the reset); RANDOM fills from seed, or from a
** fresh host seed when seed is 0. */
#define CU_AVR_RAM_INIT_KEEP   0U
#define CU_AVR_RAM_INIT_ZERO   1U
#define CU_AVR_RAM_INIT_RANDOM 2U
void  cu_avr_ram_init_set(auint mode, uint32 seed);
void  cu_avr_ram_init_get(auint* mode, uint32* seed, uint32* last_seed);
/* Why the CPU last started at its reset vector, and the word PC before it. */
#define CU_AVR_RESET_POWER_ON    0U
#define CU_AVR_RESET_WATCHDOG    1U
#define CU_AVR_RESET_JUMP        2U /* reached the reset vector without a reset */
#define CU_AVR_RESET_CAUSES      3U
void  cu_avr_reset_info(auint* cause, auint* prev_pc, auint* cycle, uint64_t counts[CU_AVR_RESET_CAUSES]);
void  cu_avr_note_reset_jump(auint prev_pc);
/* Turns the SPI timing margin and RAM_INIT ZERO/RANDOM off (netplay session
** start: both sides must emulate the same hardware). TRUE if any was on. */
boole cu_avr_strict_off(void);

/* Transient host pacing hint; cleared on reset or state restore. */
boole cu_avr_speed_requested(void);
/* HEX hint command: video mask 1..7, SPI banks 0x80, reset 0xFF. */
void cu_avr_set_hex_hint_hook(void (*hook)(auint command, auint value));


/*
** Run emulation. Returns according to the return values defined in cu_types
** (emulating up to about 2050 cycles).
*/
auint cu_avr_run(void);

/* Dynamic DAC hint: 1/2/3 samples per 1820 CPU clocks. Default is legacy 1.
** Bracket a host frame; end returns only samples at the final selected rate. */
auint cu_avr_audio_multiplier(void);
void cu_avr_audio_begin(void);
auint cu_avr_audio_end(uint8* dst, auint capacity);


/*
** Returns emulator's cycle counter. It may be used to time emulation when it
** doesn't generate proper video signal. This is the cycle member of the CPU
** state (32 bits wrapping).
*/
auint cu_avr_getcycle(void);

/* Current cycle offset within the scanline capture buffer. On a correctly
** timed Uzebox line this advances from 0 through 1819. Values beyond 1819
** indicate that the generated line is late; the emulator guard remains 1920. */
auint cu_avr_get_video_cycle(void);

/* Current composite-sync pulse counter used by the video timing core. */
auint cu_avr_get_video_pulse(void);

/* Debug/API beam state. Live row/cycle position remains available without
** PORTC capture. When capture is armed, samples are indexed from an absolute
** line-start timestamp updated at row-producing sync falling edges. */
auint        cu_avr_get_video_beam_cycle(void);
auint        cu_avr_get_video_beam_pulse(void);
uint8 const* cu_avr_get_video_beam_pixels(void);
void         cu_avr_video_beam_capture_enable(boole enable);
boole        cu_avr_video_beam_capture_built(void);
boole        cu_avr_video_beam_capture_enabled(void);

#ifdef ENABLE_DEBUGGER
/*
** Lightweight per-PC execution profiler. Counts instruction executions and
** AVR cycles consumed at each word address. This is meant for developer tools
** and the automation API, not normal-speed release builds.
*/
void  cu_avr_profiler_enable(boole enable);
boole cu_avr_profiler_enabled(void);
void  cu_avr_profiler_reset(void);
boole cu_avr_profiler_get(auint word_addr, uint32* out_hits, uint64_t* out_cycles);
#endif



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

/* Peripheral/debugger helpers can request a one-shot stop at the end of the
** current AVR instruction. The request shares the existing post-instruction
** debugger stop gate rather than adding another per-instruction branch. */
#ifdef ENABLE_DEBUGGER
void  cu_avr_debug_request_break(void);
#endif

/* Called before an instruction executes; TRUE requests a debugger stop. */
void cu_avr_set_execution_hook(boole (*hook)(auint pc));
void cu_avr_cancel_execution_hook(void);

#define CU_AVR_WATCH_REGION_SRAM  0U
#define CU_AVR_WATCH_REGION_IO    1U
#define CU_AVR_WATCH_REGION_SPIRAM 2U
#define CU_AVR_WATCH_OUTSIDE      0x04U
void cu_avr_watchpoint_timing(auint *cycle, auint *row, auint *beam);
#define CU_AVR_WATCH_READ         0x01U
#define CU_AVR_WATCH_WRITE        0x02U
#define CU_AVR_WATCH_SLOTS        8U

/* Historical SRAM/I/O access trace. The storage and hot-path trace writer are
** compiled only when ENABLE_MEMORY_TRACE is enabled. Public functions remain
** available as no-op/status stubs so API code can report the feature cleanly. */
#define CU_AVR_MEMTRACE_CAP       4096U
typedef struct{
 uint32 seq;
 uint32 abs_cycle;
 uint16 pc;
 uint32 addr;
 uint16 row;
 uint16 beam_cycle;
 uint8 region;
 uint8 flags;
 uint8 value;
 uint8 reserved;
} cu_avr_memtrace_event_t;

void  cu_avr_memory_trace_enable(boole enable);
boole cu_avr_memory_trace_built(void);
boole cu_avr_memory_trace_enabled(void);
void  cu_avr_memory_trace_clear(void);
auint cu_avr_memory_trace_count(void);
uint32 cu_avr_memory_trace_first_seq(void);
boole cu_avr_memory_trace_get(uint32 seq, cu_avr_memtrace_event_t* out);

void  cu_avr_watchpoints_clear(void);
/* Restrict a slot to accesses of one byte value (enable FALSE: any value). */
void  cu_avr_watchpoint_value(auint slot, boole enable, auint value);
boole cu_avr_watchpoint_get_value(auint slot, auint* out_value);
void  cu_avr_watchpoint_set(auint slot, boole enable, auint region, auint flags, auint start_addr, auint end_addr);
boole cu_avr_watchpoint_get(auint slot, boole* out_enable, auint* out_region, auint* out_flags, auint* out_start_addr, auint* out_end_addr);
boole cu_avr_watchpoint_next(auint start_slot, auint* out_slot);
boole cu_avr_watchpoint_get_last(boole clear, auint* out_slot, auint* out_region, auint* out_flags, auint* out_addr, auint* out_value, auint* out_pc);

/* Cycle-correlated native Uzebox DAC (OCR2A) tracing. This observes the final
** 8-bit sample written by the emulated kernel mixer; it does not pretend to
** expose individual logical mixer channels. Storage and the OCR2A hot-path
** gate are compiled only with ENABLE_AUDIO_TRACE. */
#define CU_AVR_AUDIO_TRACE_CAP       4096U
#define CU_AVR_AUDIO_BREAK_OFF       0U
#define CU_AVR_AUDIO_BREAK_RAIL      1U
#define CU_AVR_AUDIO_BREAK_OUTSIDE   2U
#define CU_AVR_AUDIO_FLAG_RAIL_LOW   0x01U
#define CU_AVR_AUDIO_FLAG_RAIL_HIGH  0x02U
#define CU_AVR_AUDIO_FLAG_BREAK      0x04U

typedef struct{
 uint32 seq;
 uint32 abs_cycle;
 uint16 pc;
 uint16 row;
 uint16 beam_cycle;
 uint8 value;
 uint8 flags;
 uint16 reserved;
} cu_avr_audio_event_t;

void   cu_avr_audio_trace_enable(boole enable);
boole  cu_avr_audio_trace_built(void);
boole  cu_avr_audio_trace_enabled(void);
void   cu_avr_audio_trace_clear(void);
auint  cu_avr_audio_trace_count(void);
uint32 cu_avr_audio_trace_first_seq(void);
boole  cu_avr_audio_trace_get(uint32 seq, cu_avr_audio_event_t* out);
void   cu_avr_audio_break_set(auint mode, auint low, auint high);
auint  cu_avr_audio_break_mode(void);
auint  cu_avr_audio_break_low(void);
auint  cu_avr_audio_break_high(void);
boole  cu_avr_audio_break_hit(boole clear, cu_avr_audio_event_t* out);
uint64_t cu_avr_audio_event_total(void);
uint64_t cu_avr_audio_rail_low_total(void);
uint64_t cu_avr_audio_rail_high_total(void);
auint  cu_avr_audio_peak_distance(void);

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

/* Actual SPM page erase/write activity since the last clear, or an ongoing
** programming operation. ROM loading and debugger patches do not set this.
** Reset and cu_avr_io_update() clear the history. Not part of save states. */
boole cu_avr_flash_active(boole clear);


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
boole cu_avr_timer1_compare_blocked(void);
/* External digital input fixture: ports A..D are 0..3; zero mask releases. */
#if FLAG_AVR_GPIO
void cu_avr_gpio_set_input(auint port,auint mask,auint value);
#else
static inline void cu_avr_gpio_set_input(auint port,auint mask,auint value)
{ (void)port; (void)mask; (void)value; }
#endif
#if CU_HW_FEATURES
void cu_avr_hardware_state(uint32 *phase,uint32 *mask,uint32 *value);
void cu_avr_hardware_restore(uint32 phase,uint32 mask,uint32 value);
#else
static inline void cu_avr_hardware_state(uint32 *phase,uint32 *mask,uint32 *value)
{ *phase=0U; *mask=0U; *value=0U; }
static inline void cu_avr_hardware_restore(uint32 phase,uint32 mask,uint32 value)
{ (void)phase; (void)mask; (void)value; }
#endif
void cu_avr_timer1_restore_compare_block(boole blocked);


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
