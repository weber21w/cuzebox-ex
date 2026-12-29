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



#include "cu_esp_uzenet.h"
#include "cu_avr.h"
#include "cu_hw_features.h"
#ifdef TARGET_EMSCRIPTEN
extern void web_uart_gpio(auint,auint,auint);
extern void web_uart_reset_gpio(auint,auint);
extern void web_uart_break(void);
extern auint web_uart_pina(auint,auint);
#else
extern void cu_esp_uart_break(auint cycle);
#endif
static uint8  avr_uart_brk_low = 0U;
static auint  avr_uart_brk_start = 0U;
static void cu_avr_check_uart_break(auint ddrd, auint portd, auint ucsr0b, auint cycle){
 uint8 low = (!(ucsr0b & 0x08U) && (ddrd & 0x02U) && !(portd & 0x02U)) ? 1U : 0U;
 if (low && !avr_uart_brk_low){
  avr_uart_brk_low = 1U;
  avr_uart_brk_start = cycle;
 }else if (!low && avr_uart_brk_low){
  auint dur = WRAP32(cycle - avr_uart_brk_start);
  avr_uart_brk_low = 0U;
  if (dur >= 42954U){ /* >= 1.5 ms at 28.63636 MHz */
#ifdef TARGET_EMSCRIPTEN
   web_uart_break();
#else
   cu_esp_uart_break(cycle);
#endif
  }
 }
}
#ifdef ENABLE_DEBUGGER
#include "debug_source.h"
#endif
#ifdef ENABLE_DEBUGGER
#include "debug_timing.h"
#endif
#include "cu_avrc.h"
#include "cu_avrfg.h"
#include "cu_ctr.h"
#include "cu_spi.h"
#include "cu_spir.h"
#include "cu_avr_spi.h"
#include "diagnostics.h"
#include "tv_sync.h"
#include "video_interlace.h"
#include <string.h>
#include <time.h>

/* Hardware-strictness debugging options (see cu_avr.h). Host-side only. */
static auint    spi_margin, spi_jitter;
static uint32   spi_seed, spi_rng;
static uint64_t spi_delayed;
static auint    ram_init_mode;
static uint32   ram_init_seed, ram_init_last_seed, ram_init_counter;
static auint    reset_cause, reset_prev_pc, reset_cycle;
static uint64_t reset_counts[CU_AVR_RESET_CAUSES];

static uint32 cu_avr_xorshift(uint32* s)
{
 uint32 x = (*s != 0U) ? *s : 0x9E3779B9U;
 x ^= x << 13; x ^= x >> 17; x ^= x << 5;
 *s = x;
 return x;
}

void cu_avr_spi_timing_set(auint margin, auint jitter, uint32 seed)
{
 spi_margin = margin; spi_jitter = jitter;
 spi_seed = seed; spi_rng = seed; spi_delayed = 0U;
}

void cu_avr_spi_timing_get(auint* margin, auint* jitter, uint32* seed, uint64_t* delayed)
{
 if (margin)  { *margin = spi_margin; }
 if (jitter)  { *jitter = spi_jitter; }
 if (seed)    { *seed = spi_seed; }
 if (delayed) { *delayed = spi_delayed; }
}

/* Extra cycles for the transfer that just started; 0 when the option is off. */
static auint cu_avr_spi_extra(void)
{
 auint extra = spi_margin;
 if (spi_jitter != 0U){ extra += cu_avr_xorshift(&spi_rng) % (spi_jitter + 1U); }
 if (extra != 0U){ spi_delayed++; }
 return extra;
}

void cu_avr_ram_init_set(auint mode, uint32 seed)
{
 ram_init_mode = (mode <= CU_AVR_RAM_INIT_RANDOM) ? mode : CU_AVR_RAM_INIT_KEEP;
 ram_init_seed = seed; ram_init_counter = 0U;
}

void cu_avr_ram_init_get(auint* mode, uint32* seed, uint32* last_seed)
{
 if (mode)      { *mode = ram_init_mode; }
 if (seed)      { *seed = ram_init_seed; }
 if (last_seed) { *last_seed = ram_init_last_seed; }
}

void cu_avr_reset_info(auint* cause, auint* prev_pc, auint* cycle, uint64_t counts[CU_AVR_RESET_CAUSES])
{
 auint i;
 if (cause)   { *cause = reset_cause; }
 if (prev_pc) { *prev_pc = reset_prev_pc; }
 if (cycle)   { *cycle = reset_cycle; }
 if (counts)  { for (i = 0U; i < CU_AVR_RESET_CAUSES; i++){ counts[i] = reset_counts[i]; } }
}

static void cu_avr_note_reset(auint cause, auint prev_pc, auint cycle)
{
 reset_cause = cause; reset_prev_pc = prev_pc & 0x7FFFU; reset_cycle = cycle;
 reset_counts[cause]++;
}

void cu_avr_note_reset_jump(auint prev_pc)
{
 cu_avr_note_reset(CU_AVR_RESET_JUMP, prev_pc, cu_avr_getcycle());
}

boole cu_avr_strict_off(void)
{
 boole was = ((spi_margin | spi_jitter) != 0U) || (ram_init_mode != CU_AVR_RAM_INIT_KEEP);
 spi_margin = spi_jitter = 0U;
 ram_init_mode = CU_AVR_RAM_INIT_KEEP;
 return was;
}

static boole video_interlace_enabled;
static video_interlace_t video_fields;
void cu_avr_set_interlace(boole enable)
{
 if(video_interlace_enabled==enable) return;
 video_interlace_enabled=enable;
 video_interlace_reset(&video_fields);
}
boole cu_avr_interlace_enabled(void) { return video_interlace_enabled; }
boole cu_avr_interlace_field(auint *parity)
{
 if(parity) *parity=video_fields.completed;
 return video_interlace_enabled && video_fields.active;
}

static boole video_tv_sync;
static auint video_tv_recovery = 100U;
static auint video_tv_strength = 100U;
static tv_sync_t video_tv_pll;
static int video_tv_offset, video_tv_row_offset;

static void video_tv_reset(void)
{
 tv_sync_reset(&video_tv_pll);
 video_tv_offset = video_tv_row_offset = 0;
}

void cu_avr_set_tv_sync(boole enable)
{
 if (video_tv_sync == enable) return;
 video_tv_sync = enable;
 video_tv_reset();
}

void cu_avr_set_tv_sync_recovery(auint percent)
{
 percent = tv_sync_recovery_clamp(percent);
 if (video_tv_recovery == percent) return;
 video_tv_recovery = percent;
 video_tv_reset();
}

void cu_avr_set_tv_sync_strength(auint percent)
{
 video_tv_strength = percent > 100U ? 100U : percent;
}

int cu_avr_get_tv_sync_offset(void)
{
 return video_tv_sync ? tv_sync_scale(video_tv_row_offset, video_tv_strength) : 0;
}
#include "cu_gdbbrk.h" /* GDB stub hooks; all of them compile away without CU_GDB */

extern auint cu_kbd_enabled;
extern auint cu_hap_process(auint prev, auint curr);
extern auint cu_kbd_process(auint prev, auint curr);
extern void cu_esp_uzebox_write(uint8 val, auint cycle);
extern auint cu_esp_uzebox_read(auint cycle);
extern auint cu_esp_uzebox_status(auint cycle);
extern auint cu_esp_uzebox_read_ready(auint cycle);
extern auint cu_esp_uzebox_write_ready(auint cycle);
extern void cu_esp_uzebox_modify(auint port, auint val, auint cycle);
extern void cu_esp_reset_pin(uint8 state, auint cycle);
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
extern void cu_uart_debug_logic_capture_set(boole tx_enable, boole rx_enable);
#endif
/* Marker for this compilation unit for sub-includes */
#define CU_AVR_C



/* CPU state */
cu_state_cpu_t  cpu_state;

/* Compiled AVR instructions */
uint32          cpu_code[32768];

/* Access info structure for SRAM */
uint8           access_mem[4096U];

/* Access info structure for I/O */
uint8           access_io[256U];

/* Precalculated flags */
uint8           cpu_pflags[CU_AVRFG_SIZE];

/* Whether the flags were already precalculated */
boole           pflags_done = FALSE;

#ifdef ENABLE_DEBUGGER
/*
** Lightweight execution profiler. Indexed by AVR word address, so it can be
** resolved against normal Uzebox map / symbol files by external tools. The
** profiler is intentionally debugger-gated so normal release builds do not
** pay the storage cost.
*/
static boole    profiler_enabled = FALSE;
static uint32   profiler_hits[32768U];
static uint64_t profiler_cycles[32768U];
#endif

/* Row generation structure */
cu_row_t        video_row;
#ifdef ENABLE_DEBUGGER
uint8           breakpoint_map[32768U / 8U];
typedef struct{
 uint8 enabled;
 uint8 region;
 uint8 flags;
 uint32 start_addr;
 uint32 end_addr;
} cu_avr_watchpoint_t;

typedef struct{
 boole valid;
 uint8 slot;
 uint8 region;
 uint8 flags;
 uint32 addr;
 uint32 cycle, row, beam;
 uint8 value;
 uint16 pc;
} cu_avr_watchhit_t;

cu_avr_watchpoint_t watchpoint_map[CU_AVR_WATCH_SLOTS];
/* Optional per-slot value match: the slot fires only for this byte value. */
static boole         watch_value_enabled[CU_AVR_WATCH_SLOTS];
static uint8         watch_value[CU_AVR_WATCH_SLOTS];
static boole         watchpoints_armed = FALSE;
static boole         cu_debug_mem_active = FALSE;
cu_avr_watchhit_t    watchpoint_hit;
boole                temp_break_active = FALSE;
uint16               temp_break_addr = 0U;
auint                debug_step_remaining = 0U;
static boole         debug_event_break = FALSE;
#ifdef ENABLE_MEMORY_TRACE
static boole                    memory_trace_on = FALSE;
static cu_avr_memtrace_event_t  memory_trace_buf[CU_AVR_MEMTRACE_CAP];
static uint32                   memory_trace_seq = 0U;
static auint                    memory_trace_count = 0U;
#endif
#ifdef ENABLE_AUDIO_TRACE
static boole                    audio_trace_on = FALSE;
static boole                    audio_debug_active = FALSE;
static cu_avr_audio_event_t     audio_trace_buf[CU_AVR_AUDIO_TRACE_CAP];
static uint32                   audio_trace_seq = 0U;
static auint                    audio_trace_count_ = 0U;
static auint                    audio_break_mode_ = CU_AVR_AUDIO_BREAK_OFF;
static uint8                    audio_break_low_ = 0U;
static uint8                    audio_break_high_ = 255U;
static boole                    audio_break_hit_valid = FALSE;
static cu_avr_audio_event_t     audio_break_hit_event;
static uint64_t                 audio_event_total_ = 0ULL;
static uint64_t                 audio_rail_low_total_ = 0ULL;
static uint64_t                 audio_rail_high_total_ = 0ULL;
static auint                    audio_peak_distance_ = 0U;
#endif
#endif

#ifdef ENABLE_DEBUGGER
static void cu_avr_spir_event(auint flags, auint addr, auint value, auint cycle);
static auint debug_instruction_pc;
static void  cu_avr_debug_mem_refresh(void);
static void  cu_avr_watchpoints_refresh(void);
static void  cu_avr_debug_mem_event(auint region, auint flags, auint addr, auint value);
#ifdef ENABLE_AUDIO_TRACE
static void  cu_avr_audio_debug_refresh(void);
static void  cu_avr_audio_debug_event(auint value);
#endif
#define CU_AVR_SRAM_WRITE(addr, value) \
 do{ \
  auint cu_sram_addr_ = ((auint)(addr)) & 0x0FFFU; \
  auint cu_sram_value_ = ((auint)(value)) & 0xFFU; \
  cpu_state.sram[cu_sram_addr_] = (uint8)cu_sram_value_; \
  access_mem[cu_sram_addr_] |= CU_MEM_W; \
  if (cu_debug_mem_active){ cu_avr_debug_mem_event(CU_AVR_WATCH_REGION_SRAM, CU_AVR_WATCH_WRITE, cu_sram_addr_, cu_sram_value_); } \
 }while(0)
static inline auint cu_avr_sram_read(auint addr)
{
 auint cu_sram_addr_ = addr & 0x0FFFU;
 auint cu_sram_value_ = cpu_state.sram[cu_sram_addr_];
 access_mem[cu_sram_addr_] |= CU_MEM_R;
 if (cu_debug_mem_active){
  cu_avr_debug_mem_event(CU_AVR_WATCH_REGION_SRAM, CU_AVR_WATCH_READ,
                         cu_sram_addr_, cu_sram_value_);
 }
 return cu_sram_value_;
}
#define CU_AVR_SRAM_READ(addr) cu_avr_sram_read((auint)(addr))
#else
#define cu_avr_watchpoints_refresh() ((void)0)
#define CU_AVR_SRAM_WRITE(addr, value) \
 do{ \
  auint cu_sram_addr_ = ((auint)(addr)) & 0x0FFFU; \
  cpu_state.sram[cu_sram_addr_] = (uint8)(((auint)(value)) & 0xFFU); \
  access_mem[cu_sram_addr_] |= CU_MEM_W; \
 }while(0)
static inline auint cu_avr_sram_read(auint addr)
{
 auint cu_sram_addr_ = addr & 0x0FFFU;
 access_mem[cu_sram_addr_] |= CU_MEM_R;
 return (auint)cpu_state.sram[cu_sram_addr_];
}
#define CU_AVR_SRAM_READ(addr) cu_avr_sram_read((auint)(addr))
#endif

/* Frame information structure */
cu_frameinfo_t  video_frame;

/* Sync pulse counter (0 - 270) */
auint           video_pulsectr;

/* Cycle of previous edge of sync signal */
auint           video_pedge;

/* Cycle of previous rising edge of sync signal (used to find VSync) */
auint           video_prise;

/* Row generation flag (passes when a row has to be signalled) */
boole           video_rowflag;

/* Cycle counter within row. At most approx. 2010 */
auint           video_cycle;

/* API/debugger beam state. The renderer row buffer deliberately uses a
** VIDEO_CY_MAX rollover sentinel, so it is not a safe live debugger clock at
** a mid-row break. Keep an absolute line-start timestamp (updated only at row
** sync boundaries) and derive the live beam cycle from cpu_state.cycle. The
** separate PORTC buffer is written only while explicitly armed. */
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
static auint   video_beam_line_start_cycle;
static auint   video_beam_pulse;
static auint   video_beam_prev_pulse;
static auint   video_beam_prev_line_cycles;
#define VIDEO_BEAM_CYCLE_NOW() WRAP32(cpu_state.cycle - video_beam_line_start_cycle)
#if defined(ENABLE_BEAM_CAPTURE)
static uint8   video_beam_pixels[2032U];
static boole   video_beam_capture_on = FALSE;
#endif
#endif

/* Timing analyzer hooks are deliberately tiny and only called at already
** occurring hardware events.  The expensive event capture is still guarded
** by the analyzer's opt-in enable/mask state. */
static void cu_avr_timing_irq_enter(auint vector)
{
 DIAG_CALL(diagnostics_irq_enter(cpu_state.pc, cpu_state.spi_tran));
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 if (cu_debug_timing_trace_gate){
  cu_debug_timing_trace_irq_enter(vector, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
 }
#else
 (void)vector;
#endif
}

static void cu_avr_timing_irq_exit(void)
{
 DIAG_CALL(diagnostics_irq_exit());
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 if (cu_debug_timing_trace_gate){
  cu_debug_timing_trace_irq_exit(video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
 }
#endif
}

/* A tiny sample FIFO to align sample output with rows cleanly */
auint           audio_samples[4U];
auint           audio_rp;
auint           audio_wp;

/* Opt-in DAC capture: no extra per-cycle hardware event or instruction check.
** A fixed rational clock samples the held DAC between writes, including lines
** without writes. Timing is independent of video sync and wraps with the CPU. */
#define AUDIO_NATIVE_CAP 1152U
static uint8 audio_native[AUDIO_NATIVE_CAP];
static auint audio_native_count, audio_native_rate = 1U;
static auint audio_native_cycle, audio_native_phase, audio_native_value = 0x80U;

/* Keep the opt-in loop out of the interpreter: inlining spills registers even
** on the inactive OCR2A branch. */
static __attribute__((noinline)) void audio_native_advance(void)
{
 auint elapsed = WRAP32(cpu_state.cycle - audio_native_cycle);
 audio_native_cycle = cpu_state.cycle;
 /* Events service this at least once per row. A restore must reset the clock. */
 uint64_t phase = audio_native_phase + (uint64_t)elapsed * audio_native_rate;
 while (phase >= 1820U){
  if (audio_native_count < AUDIO_NATIVE_CAP) audio_native[audio_native_count++] = audio_native_value;
  phase -= 1820U;
 }
 audio_native_phase = (auint)phase;
}
static void audio_native_set(auint rate)
{
 if (rate < 1U || rate > 3U || rate == audio_native_rate) return;
 audio_native_rate = rate;
 audio_native_cycle = cpu_state.cycle;
 audio_native_phase = 910U; /* sample in the middle of each DAC interval */
 audio_native_value = cpu_state.iors[CU_IO_TCCR2B] ? cpu_state.iors[CU_IO_OCR2A] : 0x80U;
 audio_native_count = 0U; /* never label old-rate samples with the new rate */
 for (auint i=0U;i<4U;i++) audio_samples[i]=0x80U;
 audio_rp = audio_wp = 0U;
}
auint cu_avr_audio_multiplier(void) { return audio_native_rate; }
void cu_avr_audio_begin(void) { audio_native_count = 0U; }
auint cu_avr_audio_end(uint8* dst, auint capacity)
{
 if (audio_native_rate == 1U) return 0U;
 audio_native_advance();
 auint count = audio_native_count < capacity ? audio_native_count : capacity;
 memcpy(dst, audio_native, count);
 audio_native_count = 0U;
 return count;
}


/* Next hardware event's cycle. It can be safely set to
** WRAP32(cpu_state.cycle + 1U) to force full processing next time. */
auint           cycle_next_event;

/* Timer1 TCNT1 adjustment value: WRAP32(cpu_state.cycle - timer1_base)
** gives the correct TCNT1 any time. */
auint           timer1_base;
/* TCNT1 writes inhibit compare matches on the next running timer clock. */
static boole    timer1_compare_blocked;
/* Timer2 in normal mode, counted when it is read or set (a stopwatch's needs):
** timer2_tick0 prescaler ticks at cycle timer2_base, timer2_ovf the overflows
** already flagged in TOV2. Its PWM modes (the audio output) and CTC are not
** counted, and TOV2 is a flag only: no overflow interrupt. Not in cpu_state (a
** saved state keeps its layout): cu_avr_io_update() restarts it from TCNT2. */
static auint    timer2_base;
static auint    timer2_tick0;
static auint    timer2_ovf;
static const uint8 timer2_ps[8] = {0U, 0U, 3U, 5U, 6U, 7U, 8U, 10U}; /* log2 of the prescaler by CS2 */
#if FLAG_AVR_TIMER1_CLOCK
/* Internal Timer1 clock and shared synchronous prescaler phase. */
typedef struct {
 uint32_t cycle, phase_origin;
 uint16_t count;
 uint8_t source, held;
} cu_timer1_clock_t;
static inline uint32_t cu_timer1_period(const cu_timer1_clock_t *s)
{
 static const uint16_t periods[8] = {0, 1, 8, 64, 256, 1024, 0, 0};
 return s->held ? 0U : periods[s->source & 7U];
}
static inline uint32_t cu_timer1_advance(cu_timer1_clock_t *s, uint32_t cycle)
{
 uint32_t delta = cycle - s->cycle;
 uint32_t period = cu_timer1_period(s), ticks = 0U;
 if (period){
  uint32_t first = period - ((s->cycle - s->phase_origin) & (period - 1U));
  if (delta >= first){ ticks = 1U + (delta - first) / period; }
 }
 s->count = (uint16_t)(s->count + ticks);
 s->cycle = cycle;
 return ticks;
}
/* ticks is a positive number of future counter edges. */
static inline uint32_t cu_timer1_until(const cu_timer1_clock_t *s, uint32_t ticks)
{
 uint32_t period = cu_timer1_period(s);
 return period ? period - ((s->cycle - s->phase_origin) & (period - 1U)) +
                 (ticks - 1U) * period : UINT32_MAX;
}

static cu_timer1_clock_t timer1_clock;
static auint timer1_value(void)
{
 cu_timer1_advance(&timer1_clock, (uint32_t)cpu_state.cycle);
 return timer1_clock.count;
}
#endif
#if FLAG_AVR_GPIO
static uint8 gpio_drive_mask[4], gpio_drive_value[4];
static auint gpio_pixels;
#define CU_AVR_PIXEL_VALUE gpio_pixels
#define CU_AVR_PIXEL_WRITE(value) do { \
 cpu_state.iors[CU_IO_PORTC] = (value); \
 gpio_pixels = cpu_state.iors[CU_IO_PORTC] & cpu_state.iors[CU_IO_DDRC]; \
} while(0)
#else
#define CU_AVR_PIXEL_VALUE cpu_state.iors[CU_IO_PORTC]
#define CU_AVR_PIXEL_WRITE(value) do { \
 cpu_state.iors[CU_IO_PORTC] = (value) & cpu_state.iors[CU_IO_DDRC]; \
} while(0)
#endif

/* Interrupt might be waiting to be serviced flag. This is set nonzero by
** any event which should trigger an IT including setting the I flag in the
** status register. It can be safely set nonzero to ask for a certain IT
** check. */
boole           event_it;

/* Interrupt entry necessary if set. */
boole           event_it_enter;

/* Vector to call when entering interrupt */
auint           event_it_vect;

/* EEPROM change indicator for saves to persistent storage */
boole           eeprom_changed;

/* Code ROM change indicator for saves to persistent storage */
boole           crom_changed;
static boole    flash_activity;
static boole    speed_requested;
static void (*hex_hint_hook)(auint, auint);
void cu_avr_set_hex_hint_hook(void (*hook)(auint, auint)) { hex_hint_hook = hook; }

/* Watchdog-based debug counter: Time of last WDR execution */
auint           wd_last;

/* Watchdog-based debug counter: PC of last WDR execution */
auint           wd_last_pc;

/* Watchdog-based debug counter: Smallest interval between two WDR calls in a
** frame. Index 0 is the work value, Index 1 is the latched value. */
auint           wd_interval_min[2];

/* Watchdog-based debug counter: PC of baginning WDR of interval. Index 0 is
** the work value, Index 1 is the latched value. */
auint           wd_interval_beg[2];

/* Watchdog-based debug counter: PC of ending WDR of interval. Index 0 is the
** work value, Index 1 is the latched value. */
auint           wd_interval_end[2];

#ifdef HEADLESS
  SDL_Event qe; /* A quit event for whisper port writes to terminate program(HEADLESS only) */
#endif

/* Watchdog 16 millisecond timer base tick count */
#define WD_16MS_BASE (458176U - 1024U)

/* Watchdog timing seed mask base, used to mask for the 16 ms timer */
#define WD_SEED_MASK 2048U

/* EEPROM programming time base, assume ~1.75ms */
#define EEPROM_EWR_TIM 50000U

/* SPM programming time base, assuming ~4ms */
#define SPM_PROG_TIM 100000U

/* Maximal cycles in a video scanline (above which sync error is returned) */
#define VIDEO_CY_MAX 1920U

/* Watchdog-based debug counter: Maximal interval to display */
#define WD_INTERVAL_MAX (VIDEO_CY_MAX * 262U / 2U)


/* Flags in CU_IO_SREG */
#define SREG_I  7U
#define SREG_T  6U
#define SREG_H  5U
#define SREG_S  4U
#define SREG_V  3U
#define SREG_N  2U
#define SREG_Z  1U
#define SREG_C  0U
#define SREG_IM 0x80U
#define SREG_TM 0x40U
#define SREG_HM 0x20U
#define SREG_SM 0x10U
#define SREG_VM 0x08U
#define SREG_NM 0x04U
#define SREG_ZM 0x02U
#define SREG_CM 0x01U


/* Macros for managing the flags */

/* Clear flags by mask */
#define SREG_CLR(fl, xm) (fl &= (auint)(~((auint)(xm))))

/* Set flags by mask */
#define SREG_SET(fl, xm) (fl |= (xm))

/* Set Zero if (at most) 16 bit "val" is zero */
#define SREG_SET_Z(fl, val) (fl |= SREG_ZM & (((auint)(val) - 1U) >> 16))

/* Set Carry by bit 15 (for multiplications) */
#define SREG_SET_C_BIT15(fl, val) (fl |= ((val) >> 15) & 1U)

/* Set Carry by bit 16 (for float multiplications and adiw & sbiw) */
#define SREG_SET_C_BIT16(fl, val) (fl |= ((val) >> 16) & 1U)

/* Combine N and V into S (for all ops updating N or V) */
#define SREG_COM_NV(fl) (fl |= (((fl) << 1) ^ ((fl) << 2)) & 0x10U)

/* Get carry flag (for carry overs) */
#define SREG_GET_C(fl) ((fl) & 1U)


/* Macro for calculating a multiplication's flags */
#define PROCFLAGS_MUL(fl, res) \
 do{ \
  SREG_CLR(fl, SREG_CM | SREG_ZM); \
  SREG_SET_C_BIT15(fl, res); \
  SREG_SET_Z(fl, res & 0xFFFFU); \
 }while(0)

/* Macro for calculating a floating multiplication's flags */
#define PROCFLAGS_FMUL(fl, res) \
 do{ \
  SREG_CLR(fl, SREG_CM | SREG_ZM); \
  SREG_SET_C_BIT16(fl, res); \
  SREG_SET_Z(fl, res & 0xFFFFU); \
 }while(0)


/* Macro for updating hardware from within instructions */
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER) && defined(ENABLE_BEAM_CAPTURE)
#define UPDATE_VIDEO_BEAM \
 do{ \
  if (video_beam_capture_on){ \
   auint cu_beam_cycle_ = VIDEO_BEAM_CYCLE_NOW(); \
   /* UPDATE_HARDWARE samples after advancing the absolute clock. Convert \
   ** the live instruction-boundary position back to the cycle just emitted. */ \
   if (cu_beam_cycle_ != 0U){ cu_beam_cycle_ --; } \
   if (cu_beam_cycle_ < 2032U){ video_beam_pixels[cu_beam_cycle_] = CU_AVR_PIXEL_VALUE; } \
  } \
 }while(0)
#else
#define UPDATE_VIDEO_BEAM do{}while(0)
#endif

#define UPDATE_HARDWARE \
 do{ \
  cpu_state.cycle = WRAP32(cpu_state.cycle + 1U); \
  if (cycle_next_event == cpu_state.cycle){ cu_avr_hwexec(); } \
  video_row.pixels[video_cycle] = CU_AVR_PIXEL_VALUE; \
  video_cycle ++; \
  UPDATE_VIDEO_BEAM; \
 }while(0)

/* Macro for consuming last instruction cycle before which ITs are triggered */
#define UPDATE_HARDWARE_IT \
 do{ \
  if (event_it){ cu_avr_itcheck(); } \
  UPDATE_HARDWARE; \
 }while(0)


/* Boot loader base with the default Uzebox fuses (BOOTSZ = 01). The reset
** and IVSEL vectors use boot_start, which follows the high fuse. */
#define VBASE_BOOT     0x7800U


/*
** Fuses, lock bits and the signature row.
**
** The ATmega644 returns these to LPM within three cycles after SPMCSR gets
** SPMEN plus BLBSET (Z = 0: low fuse, 1: lock bits, 2: extended fuse,
** 3: high fuse) or SIGRD (Z = 0, 2, 4: signature bytes; odd Z: the RC
** calibration byte). LPM reads crom[] directly and stays free of any extra
** check: instead the six bytes LPM can address are swapped in while the SPM
** window is open. Instructions run from cpu_code[], which is not recompiled,
** so code at address 0 still executes normally.
**
** The swapped bytes only exist while a frame runs: the main loop takes them
** out after each frame_run() and puts them back before the next one
** (cu_avr_flash_rd_suspend / resume), so crom[] holds real flash whenever
** anything else (savestates, CRCs, flash dumps, the debugger, ROM loading)
** sees it. This is per frame and outside frame_run(), never per row: with
** LTO, code added to cu_avr_run() or frame_run() changes how the inlined
** instruction loop compiles and measurably slows emulation.
** Whether a window is open is part of the saved state (SPMCSR, spm_mode,
** spm_end), so a state saved or loaded mid-window resumes identically.
*/
#define FLASH_RD_LEN   6U
#define FLASH_RD_BLB   0x08U  /* SPMCSR mode bits: BLBSET */
#define FLASH_RD_SIG   0x20U  /* SPMCSR mode bits: SIGRD */
#define SIG_CALIB      0x9AU  /* Fixed RC oscillator calibration byte */

/* Rare paths: keep them out of line so the hot functions that call them
** (I/O writes, the instruction decoders, cu_avr_run) compile unchanged. */
#define FLASH_RD_COLD  __attribute__((noinline, cold))

static boole    flash_rd_pending;  /* A BLBSET or SIGRD window may be open */
static boole    flash_rd_active;   /* crom[0..5] holds the swapped-in bytes */
static uint8    flash_rd_saved[FLASH_RD_LEN];

/* Fuses given by the user (CLI, config or debugger API), by fuse[] index */
static auint    fuse_user_mask;    /* Bit n set: byte n is the user's */
static uint8    fuse_user[4];      /* Lock bits (index 3) not inverted */
static uint8    fuse_auto[4] = {0xD7U, 0xD2U, 0xFFU, 0xFFU}; /* At the last autofuse */
static boole    spm_boot_only;     /* SPM only works from the boot section */

/* Boot section start (word address) according to BOOTSZ */
static auint    boot_start = VBASE_BOOT;

static FLASH_RD_COLD void cu_avr_fuse_derive(void)
{
 boot_start = 0x8000U - (0x200U << (3U - ((cpu_state.fuse[1] >> 1) & 3U)));
}

static FLASH_RD_COLD boole cu_avr_flash_rd_open(void)
{
 auint left = WRAP32(cpu_state.spm_end - cpu_state.cycle);
 return ( ((cpu_state.iors[CU_IO_SPMCSR] & 0x01U) != 0U) &&
          (!cpu_state.spm_prge) &&
          ((cpu_state.spm_mode == FLASH_RD_BLB) ||
           (cpu_state.spm_mode == FLASH_RD_SIG)) &&
          (left != 0U) && (left <= 4U) );
}

static FLASH_RD_COLD void cu_avr_flash_rd_apply(void)
{
 uint8* p = &(cpu_state.crom[0]);

 if (flash_rd_active){ return; }
 memcpy(&flash_rd_saved[0], p, FLASH_RD_LEN);
 if (cpu_state.spm_mode == FLASH_RD_BLB){
  p[0] = cpu_state.fuse[0];
  p[1] = (uint8)(~cpu_state.fuse[3]);
  p[2] = cpu_state.fuse[2];
  p[3] = cpu_state.fuse[1];
 }else{
  p[0] = 0x1EU; p[1] = SIG_CALIB;
  p[2] = 0x96U; p[3] = SIG_CALIB;
  p[4] = 0x09U; p[5] = SIG_CALIB;
 }
 flash_rd_active = TRUE;
}

static FLASH_RD_COLD void cu_avr_flash_rd_restore(void)
{
 if (flash_rd_active){
  memcpy(&(cpu_state.crom[0]), &flash_rd_saved[0], FLASH_RD_LEN);
  flash_rd_active = FALSE;
 }
}

/* The window closed (timeout, SPM, SPMCSR write or reset) */
static FLASH_RD_COLD void cu_avr_flash_rd_close(void)
{
 cu_avr_flash_rd_restore();
 flash_rd_pending = FALSE;
}

/* Emulation resumes with a window pending */
static FLASH_RD_COLD void cu_avr_flash_rd_enter(void)
{
 if (cu_avr_flash_rd_open()){ cu_avr_flash_rd_apply(); }
 else                       { flash_rd_pending = FALSE; }
}

/* SPM in BLBSET mode: r0 programs (clears) lock bits, never erases them */
static FLASH_RD_COLD void cu_avr_spm_lock_set(auint r0)
{
 auint lock = (~(auint)(cpu_state.fuse[3])) & (r0 | 0xC0U);
 cu_avr_flash_rd_close();
 cpu_state.fuse[3] = (uint8)(~lock);
}

/* SPM may be restricted to the boot section, as on hardware */
static FLASH_RD_COLD boole cu_avr_spm_allowed(void)
{
 return (!spm_boot_only) ||
        ((WRAP32(cpu_state.pc - 1U) & 0x7FFFU) >= boot_start);
}


/* Various vectors */

/* Reset */
#define VECT_RESET     0x0000U
/* Watchdog */
#define VECT_WDT       0x0010U
/* Timer1 Comparator A */
#define VECT_T1COMPA   0x001AU
/* Timer1 Comparator B */
#define VECT_T1COMPB   0x001CU
/* Timer1 Overflow */
#define VECT_T1OVF     0x001EU
/* SPI */
#define VECT_SPISTC    0x0026U
/* USART0_TXC */
#define VECT_USART0_TX 0x002CU


/* AVR TX timing belongs to the MCU, not its optional ESP/serial peer. Keep
** the shift deadline in the existing saved CPU state; UDRE distinguishes an
** empty holding register from a queued second byte. No host polling is needed
** to complete a frame or request the interrupt used by RLE scanline modes.
**
** ATmega644 §19.3.1: the baud-rate down-counter runs at f_osc with period
** (UBRR0 + 1) and reloads immediately whenever UBRR0L is written. Keep its
** phase anchor host-side so cu_state_cpu_t's savestate layout is unchanged. */
static auint uart_baud_origin;

static auint cu_avr_uart_frame_cycles(void)
{
 auint a = cpu_state.iors[CU_IO_UCSR0A];
 auint b = cpu_state.iors[CU_IO_UCSR0B];
 auint c = cpu_state.iors[CU_IO_UCSR0C];
 auint ubrr = cpu_state.iors[CU_IO_UBRR0L] | ((cpu_state.iors[CU_IO_UBRR0H] & 15U) << 8);
 auint mode = c >> 6;
 auint size = ((c >> 1) & 3U) | (b & 4U);
 auint bits = 1U + (size == 7U ? 9U : 5U + (size & 3U)) +
              ((c & 8U) ? 2U : 1U) + ((c & 0x30U) ? 1U : 0U);
 auint scale = mode ? 2U : ((a & 2U) ? 8U : 16U);
 if (mode == 3U){ bits = 8U; } /* MSPIM has no start/parity/stop bits. */
 return (ubrr + 1U) * scale * bits;
}

/* From idle, the transmitter waits for the next baud-generator tick to load
** UDR0 into the shift register, plus 1 clock for TXC/IRQ sampling (matching
** real ATmega644 hardware: sts UBRR0L=8; sts UDR0=8 @ 7N1 -> 1296 + 8 = 1304). */
static auint cu_avr_uart_start_delay(void)
{
 auint ubrr = cpu_state.iors[CU_IO_UBRR0L] | ((cpu_state.iors[CU_IO_UBRR0H] & 15U) << 8);
 auint period = ubrr + 1U;
 auint elapsed = WRAP32(cpu_state.cycle - uart_baud_origin);
 return (period - (elapsed % period)) + 1U;
}



/*
** Get Watchdog timeout ticks (WDP3 ignored, should be zero)
*/
static auint cu_avr_getwdto(void)
{
 auint presc = cpu_state.iors[CU_IO_WDTCSR] & 7U;
 return ( ((auint)(WD_16MS_BASE) << presc) +
          (cpu_state.wd_seed & (((auint)(WD_SEED_MASK) << presc) - 1U)) );
}



/*
** Resets the CPU by watchdog. It initializes CPU state according to CPU reset
** without touching other hardware and timing.
*/
static void  cu_avr_reset_wd(void)
{
 DIAG_CALL(diagnostics_peripheral_reset());
 auint i;

 for (i = 0U; i < 256U; i++){ /* Most I/O regs are reset to zero */
  cpu_state.iors[i] = 0U;
 }
 cpu_state.iors[CU_IO_SPL] = 0xFFU;
 cpu_state.iors[CU_IO_SPH] = 0x10U;
 cpu_state.iors[CU_IO_UCSR0A] = 1U << UDRE0;
 cpu_state.iors[CU_IO_UCSR0C] = 6U; /* USART reset format: asynchronous 8N1. */
 cu_esp_uzebox_modify(CU_IO_UCSR0B, 0U, cpu_state.cycle);
 cpu_state.usr0_tran = FALSE;
 cpu_state.usr0_end = 0U;

 cpu_state.latch = 0U;

 cu_avr_flash_rd_close();
 cu_avr_fuse_derive();
 cpu_state.pc = (((cpu_state.fuse[1] & 1U) ^ 1U) * boot_start) + VECT_RESET;

 cpu_state.spi_tran = FALSE;
 cpu_state.spi_clear = 0U;
 cpu_state.wd_end   = WRAP32(cu_avr_getwdto() + cpu_state.cycle);
 cpu_state.eep_wrte = FALSE;
 cpu_state.spm_prge = FALSE;

 /* A watchdog reset reinitializes the AVR I/O state. Reset the SPI bus-side
 ** peripheral state as well so a bootloader hand-off can not leave SD or
 ** SPI RAM transactions half-open across the reset. External memory contents
 ** are preserved by the peripheral reset helpers. */
 cu_spi_reset(cpu_state.cycle);

 cu_avr_io_update();
 if (hex_hint_hook) hex_hint_hook(0xFFU, 0U);
}



/*
** Emulates cycle-precise hardware tasks. This is called through the
** UPDATE_HARDWARE macro if cycle_next_event matches the cycle counter (a new
** HW event is to be processed).
*/
#if FLAG_AVR_TIMER1_CLOCK
static auint timer1_clock_exec(void)
{
 uint32_t ticks = cu_timer1_advance(&timer1_clock, (uint32_t)cpu_state.cycle);
 auint count = timer1_clock.count, flags = 0U, next;
 auint a = ((cpu_state.iors[CU_IO_OCR1AH] << 8) | cpu_state.iors[CU_IO_OCR1AL]) + 1U;
 auint b = ((cpu_state.iors[CU_IO_OCR1BH] << 8) | cpu_state.iors[CU_IO_OCR1BL]) + 1U;
 auint mode = ((cpu_state.iors[CU_IO_TCCR1B] >> 1) & 12U) | (cpu_state.iors[CU_IO_TCCR1A] & 3U);
 a &= 65535U;
 b &= 65535U;
 /* Only a counter edge can consume inhibition or latch a timer flag. */
 if (ticks){
  if (count == 0U){ flags |= 1U; }
  if (timer1_compare_blocked){ timer1_compare_blocked = FALSE; }
  else if (mode == 0U || mode == 4U){
   if (count == b){ flags |= 4U; }
   if (count == a){
    flags |= 2U;
    if (mode == 4U){ timer1_clock.count = 0U; count = 0U; }
   }
  }
 }
 cpu_state.iors[CU_IO_TIFR1] |= flags;
 if (flags){ event_it = TRUE; }
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 if(cu_debug_timing_trace_gate){
  if(flags&1U)cu_debug_timing_trace_event(CU_TIMING_EVT_T1_OVF,1U,0U,video_beam_pulse,VIDEO_BEAM_CYCLE_NOW(),cpu_state.cycle);
  if(flags&2U)cu_debug_timing_trace_event(CU_TIMING_EVT_T1_COMPA,1U,a,video_beam_pulse,VIDEO_BEAM_CYCLE_NOW(),cpu_state.cycle);
  if(flags&4U)cu_debug_timing_trace_event(CU_TIMING_EVT_T1_COMPB,1U,b,video_beam_pulse,VIDEO_BEAM_CYCLE_NOW(),cpu_state.cycle);
 }
#endif
 next = 65536U - count;
 if (timer1_compare_blocked){ next = 1U; }
 else if (mode == 0U || mode == 4U){
  auint distance = (a - count) & 65535U;
  if (distance && distance < next){ next = distance; }
  distance = (b - count) & 65535U;
  if (distance && distance < next){ next = distance; }
 }
 timer1_base = WRAP32(cpu_state.cycle - count);
 return (auint)cu_timer1_until(&timer1_clock, next);
}
#endif
static void cu_avr_hwexec(void)
{
 auint nextev = ~0U;
 auint t0;
 auint t1;
 auint t2;

 /* Timer 1 */

#if FLAG_AVR_TIMER1_CLOCK
 nextev=timer1_clock_exec();
#else
 if ((cpu_state.iors[CU_IO_TCCR1B] & 0x07U) != 0U){ /* Timer 1 started */

  t0 = (cpu_state.cycle - timer1_base) & 0xFFFFU;   /* Current TCNT1 value */
  t1 = ( ( ((auint)(cpu_state.iors[CU_IO_OCR1AL])     ) |
           ((auint)(cpu_state.iors[CU_IO_OCR1AH]) << 8) ) + 1U) & 0xFFFFU;
  t2 = ( ( ((auint)(cpu_state.iors[CU_IO_OCR1BL])     ) |
           ((auint)(cpu_state.iors[CU_IO_OCR1BH]) << 8) ) + 1U) & 0xFFFFU;
  /* Rare TCNT1-write clock: skip compares/CTC clearing, not overflow.
  ** Keep this outside the ordinary compare path; no per-cycle CPU work. */
  if (timer1_compare_blocked){
   if (t0 == 0U){
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
    if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_OVF, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
    cpu_state.iors[CU_IO_TIFR1] |= 0x01U;
    event_it = TRUE;
    timer1_base = cpu_state.cycle;
   }
   timer1_compare_blocked = FALSE;
   nextev = 1U; /* Recompute ordinary targets on the next clock. */
  }else if ((cpu_state.iors[CU_IO_TCCR1B] & 0x08U) != 0U){ /* Timer 1 in CTC mode: Counts to OCR1A, then resets */

   if (t0 == 0x0000U){                    /* Timer overflow (might happen if it starts above Comp. A, or Comp. A is 0) */
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
    if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_OVF, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
    cpu_state.iors[CU_IO_TIFR1] |= 0x01U;
    event_it = TRUE;
   }

   if (t0 == t2){
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
    if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_COMPB, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
    cpu_state.iors[CU_IO_TIFR1] |= 0x04U; /* Comparator B interrupt */
    event_it = TRUE;
   }

   if (t0 == t1){
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
    if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_COMPA, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
    cpu_state.iors[CU_IO_TIFR1] |= 0x02U; /* Comparator A interrupt */
    event_it = TRUE;
    timer1_base = cpu_state.cycle;        /* Reset timer to zero */
    t0 = 0U;                              /* Also reset for event calculation */
   }

   if ( (t0 != t2) &&
        (nextev > (t2 - t0)) ){ nextev = t2 - t0; } /* Next Comp. B match */
   if ( (nextev > (t1 - t0)) ){ nextev = t1 - t0; } /* Next Comp. A match */
   if ( (nextev > (0x10000U - t0)) ){ nextev = 0x10000U - t0; } /* Next Overflow (if timer was set above Comp. A) */

  }else{ /* Timer 1 in normal mode: wrapping 16 bit counter */

   if (t0 == 0x0000U){
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
    if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_OVF, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
    cpu_state.iors[CU_IO_TIFR1] |= 0x01U; /* Overflow interrupt */
    event_it = TRUE;
    timer1_base = cpu_state.cycle;        /* Reset timer to zero */
   }

   if (nextev > (0x10000U - t0)){ nextev = 0x10000U - t0; }

   /* Only WGM=0 is normal mode. PWM modes remain outside this model. */
   if (((cpu_state.iors[CU_IO_TCCR1A] & 0x03U) == 0U) &&
       ((cpu_state.iors[CU_IO_TCCR1B] & 0x18U) == 0U)){
    if (t0 == t1){
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
     if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_COMPA, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
     cpu_state.iors[CU_IO_TIFR1] |= 0x02U;
     event_it = TRUE;
    }
    if (t0 == t2){
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
     if (cu_debug_timing_trace_gate) cu_debug_timing_trace_event(CU_TIMING_EVT_T1_COMPB, 1U, t0, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
#endif
     cpu_state.iors[CU_IO_TIFR1] |= 0x04U;
     event_it = TRUE;
    }
    /* Modular distances include matches after wrap. A zero distance means
    ** this event was just handled; overflow will reschedule the next lap. */
    if (t0 != t1 && nextev > ((t1 - t0) & 0xFFFFU)){
     nextev = (t1 - t0) & 0xFFFFU;
    }
    if (t0 != t2 && nextev > ((t2 - t0) & 0xFFFFU)){
     nextev = (t2 - t0) & 0xFFFFU;
    }
   }

  }


 }

#endif
 /* Watchdog (in Uzebox used to seed random number generators and soft reset) */

 if ((cpu_state.iors[CU_IO_WDTCSR] & 0x48U) != 0U){ /* Watchdog is operational */

  if (cpu_state.cycle == cpu_state.wd_end){ /* Watchdog timed out */
   cpu_state.iors[CU_IO_WDTCSR] |= 0x80U;   /* Watchdog interrupt flag */
   event_it = TRUE;
   cpu_state.wd_end = WRAP32(cu_avr_getwdto() + cpu_state.cycle);
   if ((cpu_state.iors[CU_IO_WDTCSR] & 0x48U) == 0x08U){ /* WDE set & WDIE clear: System reset! */
    DIAGNOSTIC(DIAG_WATCHDOG,cpu_state.iors[CU_IO_WDTCSR]);
    cu_avr_note_reset(CU_AVR_RESET_WATCHDOG, cpu_state.pc, cpu_state.cycle);
    cu_avr_reset_wd();
   }
  }

  t0 = WRAP32(cpu_state.wd_end - cpu_state.cycle);
  if (nextev > t0){ nextev = t0; }

 }

 /* USART0 transmit shift register (also used as a scanline timer). */

 if (cpu_state.usr0_tran){

  if (cpu_state.cycle == cpu_state.usr0_end){

   /* Advance the peer's existing transmitter too, without doing RX/socket
   ** polling. It must see frame completion even when the AVR waits in an ISR. */
   (void)cu_esp_uzebox_write_ready(cpu_state.cycle);
   if (!(cpu_state.iors[CU_IO_UCSR0A] & (1U << UDRE0))){
    cpu_state.iors[CU_IO_UCSR0A] |= 1U << UDRE0;
    cpu_state.usr0_end = WRAP32(cpu_state.cycle + cu_avr_uart_frame_cycles());
   }else{
    cpu_state.usr0_tran = FALSE;
    cpu_state.iors[CU_IO_UCSR0A] |= 1U << TXC0;
    event_it = TRUE;
   }
  }
  if (cpu_state.usr0_tran){
   t0 = WRAP32(cpu_state.usr0_end - cpu_state.cycle);
   if (nextev > t0){ nextev = t0; }
  }

 }

 /* SPI peripherals (SD card, SPI RAM) */

 if (cpu_state.spi_tran){

  if (cpu_state.cycle == cpu_state.spi_end){

   DIAG_CALL(diagnostics_spi_complete());
   cu_avr_spi_complete(&cpu_state);
   event_it = TRUE;
   cu_spi_send(cpu_state.spi_tx, cpu_state.cycle);
   if (nextev > 2U){ nextev = 2U; }

  }else{

   t0 = WRAP32(cpu_state.spi_end - cpu_state.cycle);
   if (nextev > t0){ nextev = t0; }

  }

 }else if ((cpu_state.spi_clear & CU_SPI_WCOL_TAIL) != 0U){

  t0 = WRAP32(cpu_state.cycle - cpu_state.spi_end);
  if (t0 >= 2U){
   cpu_state.spi_clear &= ~CU_SPI_WCOL_TAIL;
  }else{
   t0 = 2U - t0;
   if (nextev > t0){ nextev = t0; }
  }

 }

 /* EEPROM */

 if (cpu_state.eep_wrte){

  if (cpu_state.cycle == cpu_state.eep_end){

   cpu_state.eep_wrte = FALSE;
   t0 = cpu_state.iors[CU_IO_EECR] & 0x30U; /* EEPROM write mode */
   t1 = ( ((auint)(cpu_state.iors[CU_IO_EEARH]) << 8) |
          ((auint)(cpu_state.iors[CU_IO_EEARL])     ) ) & 0x7FFU;
   t2 = cpu_state.eepr[t1];
   if       (t0 == 0x00U){ /* Erase and Write */
    cpu_state.eepr[t1]  = cpu_state.iors[CU_IO_EEDR];
   }else if (t0 == 0x10U){ /* Erase only */
    cpu_state.eepr[t1]  = 0xFFU;
   }else if (t0 == 0x20U){ /* Write only */
    cpu_state.eepr[t1] &= cpu_state.iors[CU_IO_EEDR];
   }else{                  /* Reserved: Do nothing */
   }
   if (t2 != cpu_state.eepr[t1]){ eeprom_changed = TRUE; }
   cpu_state.iors[CU_IO_EECR] &= ~0x02U; /* Clear EEPE (programming completed) */

  }else{

   t0 = WRAP32(cpu_state.eep_end - cpu_state.cycle);
   if (nextev > t0){ nextev = t0; }

  }

 }else if ((cpu_state.iors[CU_IO_EECR] & 0x04U) != 0U){

  if (cpu_state.cycle == cpu_state.eep_end){
   cpu_state.iors[CU_IO_EECR] &= ~0x04U; /* Clear EEMPE (disable programming) */
  }else{
   t0 = WRAP32(cpu_state.eep_end - cpu_state.cycle);
   if (nextev > t0){ nextev = t0; }
  }

 }else{}

 /* SPM */

 if (cpu_state.spm_prge){

  if (cpu_state.cycle == cpu_state.spm_end){

   cpu_state.spm_prge = FALSE; /* Completed erasing / programming */
   cpu_state.iors[CU_IO_SPMCSR] &= ~0x1FU;

  }else{

   t0 = WRAP32(cpu_state.spm_end - cpu_state.cycle);
   if (nextev > t0){ nextev = t0; }

  }

 }else if ((cpu_state.iors[CU_IO_SPMCSR] & 0x01U) != 0U){

  if (cpu_state.cycle == cpu_state.spm_end){
   cpu_state.iors[CU_IO_SPMCSR] &= ~0x01U; /* Cancel SPM instruction */
   if (flash_rd_pending){ cu_avr_flash_rd_close(); } /* Fuse / signature read ends */
  }else{
   t0 = WRAP32(cpu_state.spm_end - cpu_state.cycle);
   if (nextev > t0){ nextev = t0; }
  }

 }else{}

 /* Service the custom firmware even while the AVR is busy or UART is paused. */
 if (cu_uzenet_enabled()){
  cu_uzenet_tick(cpu_state.cycle);
  if (cu_uzenet_coproc_fast_tick()){
   if (nextev > 160U){ nextev = 160U; }
  }else if (nextev > 28636U){ nextev = 28636U; }
 }

 /* Calculate next event's cycle */

 cycle_next_event = WRAP32(cpu_state.cycle + nextev);
}



/*
** Enters requested interrupt (event_it_enter must be true)
*/
static void cu_avr_interrupt(void)
{
 auint tmp;

 event_it_enter = FALSE; /* Requested IT entry performed */
#ifdef ENABLE_DEBUGGER
 if (cu_debug_source_step_active){ cu_debug_source_step_irq_enter(); }
#endif

 SREG_CLR(cpu_state.iors[CU_IO_SREG], SREG_IM);

 tmp   = ((auint)(cpu_state.iors[CU_IO_SPL])     ) +
         ((auint)(cpu_state.iors[CU_IO_SPH]) << 8);
 CU_AVR_SRAM_WRITE(tmp, (cpu_state.pc     ) & 0xFFU);
 tmp --;
 CU_AVR_SRAM_WRITE(tmp, (cpu_state.pc >> 8) & 0xFFU);
 tmp --;
 cpu_state.iors[CU_IO_SPL] = (tmp     ) & 0xFFU;
 cpu_state.iors[CU_IO_SPH] = (tmp >> 8) & 0xFFU;

 cu_avr_timing_irq_enter(event_it_vect);
 cpu_state.pc = event_it_vect;

 UPDATE_HARDWARE;
 UPDATE_HARDWARE;
 UPDATE_HARDWARE;
}



/*
** Checks for interrupts and triggers if any is pending. Clears event_it when
** there are no more interrupts waiting for servicing.
*/
static void cu_avr_itcheck(void)
{
 auint vbase;

 /* Global interrupt enable? */

 if ((cpu_state.iors[CU_IO_SREG] & SREG_IM) == 0U){
  event_it = FALSE;
  return;
 }

 /* Interrupts are enabled, so check them */

 vbase = ((cpu_state.iors[CU_IO_MCUCR] >> 1) & 1U) * boot_start;

 /* Lower vector addresses have higher priority on the ATmega644. */
 if       ( (cpu_state.iors[CU_IO_WDTCSR] & 0xC0U) == 0xC0U ){ /* Watchdog */

  cpu_state.iors[CU_IO_WDTCSR] &= 0x7FU;             /* Always clear WDIF */
  if ((cpu_state.iors[CU_IO_WDTCSR] & 0x08U) != 0U){ /* WDE */
   cpu_state.iors[CU_IO_WDTCSR] &= 0xBFU;            /* Clear WDIE too (next WD timeout is a sys reset) */
  }
  event_it_enter = TRUE;
  event_it_vect  = vbase + VECT_WDT;

 }else if ( (cpu_state.iors[CU_IO_TIFR1] &
             cpu_state.iors[CU_IO_TIMSK1] & 0x02U) !=    0U ){ /* Timer 1 Comparator A */

  cpu_state.iors[CU_IO_TIFR1] ^= 0x02U;
  event_it_enter = TRUE;
  event_it_vect  = vbase + VECT_T1COMPA;

 }else if ( (cpu_state.iors[CU_IO_TIFR1] &
             cpu_state.iors[CU_IO_TIMSK1] & 0x04U) !=    0U ){ /* Timer 1 Comparator B */

  cpu_state.iors[CU_IO_TIFR1] ^= 0x04U;
  event_it_enter = TRUE;
  event_it_vect  = vbase + VECT_T1COMPB;

 }else if ( (cpu_state.iors[CU_IO_TIFR1] &
             cpu_state.iors[CU_IO_TIMSK1] & 0x01U) !=    0U ){ /* Timer 1 Overflow */

  cpu_state.iors[CU_IO_TIFR1] ^= 0x01U;
  event_it_enter = TRUE;
  event_it_vect  = vbase + VECT_T1OVF;

 }else if ( (cpu_state.iors[CU_IO_SPCR] &
             cpu_state.iors[CU_IO_SPSR] & 0x80U)   !=    0U ){ /* SPI */

  cpu_state.iors[CU_IO_SPSR] ^= 0x80U;
  event_it_enter = TRUE;
  event_it_vect  = vbase + VECT_SPISTC;

 }else if ( ((cpu_state.iors[CU_IO_UCSR0A] & (1U << TXC0)) != 0U) &&
             ((cpu_state.iors[CU_IO_UCSR0B] & (1U << TXCIE0)) != 0U) ){ /* USART0 TX complete */

  /* TXC only requests an interrupt when TXCIE is enabled. Polling-only UART
  ** software (including Catacombs of the Damned) leaves TXCIE clear. The old
  ** unconditional check repeatedly entered the USART TX vector merely because
  ** an idle transmitter reports TXC, corrupting video timing and game state. */
  cpu_state.iors[CU_IO_UCSR0A] &= (uint8)~(1U << TXC0);
  event_it_enter = TRUE;
  event_it_vect  = vbase + VECT_USART0_TX;

 }else{ /* No interrupts are pending */

  event_it = FALSE;

 }
}



/*
** Brings Timer2's count up to the current cycle: TCNT2, and TOV2 if it
** overflowed. Not counting (stopped, or a PWM mode), time passes with no tick.
*/
static void  cu_avr_timer2_sync(void)
{
 auint cs = cpu_state.iors[CU_IO_TCCR2B] & 7U;
 auint t0;

 if ( (cs == 0U) ||
      ((cpu_state.iors[CU_IO_TCCR2A] & 3U) != 0U) ||
      ((cpu_state.iors[CU_IO_TCCR2B] & 8U) != 0U) ){
  timer2_base = cpu_state.cycle;
  return;
 }
 t0 = WRAP32(cpu_state.cycle - timer2_base) >> timer2_ps[cs];
 timer2_tick0 = WRAP32(timer2_tick0 + t0);
 timer2_base  = WRAP32(timer2_base + (t0 << timer2_ps[cs]));
 if ((timer2_tick0 >> 8) != timer2_ovf){
  cpu_state.iors[CU_IO_TIFR2] |= 0x01U; /* TOV2 */
  timer2_ovf = timer2_tick0 >> 8;
 }
 cpu_state.iors[CU_IO_TCNT2] = timer2_tick0 & 0xFFU;
}



/*
** Writes an I/O port
*/
static void  cu_avr_write_io(auint port, auint val)
{
 auint pval = cpu_state.iors[port]; /* Previous value */
 auint cval = val & 0xFFU;          /* Current (requested) value */
 auint pio;
 auint cio;
 auint t0;
 auint t1;
 auint t2;
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 auint trace_old_pina = 0U;
 boole trace_pina_valid = FALSE;
#endif

 access_io[port] |= CU_MEM_W;
 /* Writing SPH with interrupts enabled can expose a torn stack pointer.
 ** The usual CLI / SPH / saved-SREG / SPL sequence is intentionally allowed. */
 DIAG_CALL(if(port==CU_IO_SPH && (cpu_state.iors[CU_IO_SREG]&0x80U))
  diagnostics_event(DIAG_STACK_IRQ,cval));
 CU_GDB_WATCH_W(port);
#ifdef ENABLE_DEBUGGER
 if (cu_debug_mem_active){ cu_avr_debug_mem_event(CU_AVR_WATCH_REGION_IO, CU_AVR_WATCH_WRITE, port & 0x00FFU, cval); }
#endif

 /* Writing a one to a PINx bit toggles that bit of PORTx (ATmega644
 ** datasheet, "Toggling the Pin"); PINx itself is not written. Done as a
 ** PORTx write so the port's side effects (sync, chip selects) follow.
 ** Video modes that output pixels as PINC toggles depend on this. */
 if (CU_IO_IS_PIN(port)){
  cu_avr_write_io(port + 2U, cpu_state.iors[port + 2U] ^ cval);
  return;
 }

 switch (port){

  case CU_IO_PORTA:   /* Controller inputs, SPI RAM Chip Select */
  case CU_IO_DDRA:

   if (port == CU_IO_PORTA){
    pio = pval & cpu_state.iors[CU_IO_DDRA];
    cio = cval & cpu_state.iors[CU_IO_DDRA];
   }else{
    pio = pval & cpu_state.iors[CU_IO_PORTA];
    cio = cval & cpu_state.iors[CU_IO_PORTA];
   }
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
   trace_old_pina = cpu_state.iors[CU_IO_PINA];
   trace_pina_valid = TRUE;
#endif
   {
    boole in_boot = ((cpu_state.fuse[1] & 1U) == 0U) &&
                    ((WRAP32(cpu_state.pc - 1U) & 0x7FFFU) >= boot_start);
    boole kbd_was_off;
    if (!in_boot && (cu_kbd_enabled == 2U)){
     cu_kbd_enabled = 0U;
    }
    kbd_was_off = (cu_kbd_enabled == 0U);
    t2 = cu_hap_process(pio, cio);
    t0 = cu_ctr_process(pio, cio);
    t1 = cu_kbd_process(pio, cio);
    if (in_boot && kbd_was_off && (cu_kbd_enabled == 1U)){
     cu_kbd_enabled = 2U;
    }
   }
   cpu_state.iors[CU_IO_PINA] = t2|t1|t0;
#ifdef TARGET_EMSCRIPTEN
   web_uart_gpio(port==CU_IO_DDRA?cval:cpu_state.iors[CU_IO_DDRA],port==CU_IO_PORTA?cval:cpu_state.iors[CU_IO_PORTA],cpu_state.cycle);
#endif

   DIAG_CALL({
    auint pa_ddr = (port == CU_IO_DDRA) ? cval : cpu_state.iors[CU_IO_DDRA];
    auint pa_out = (port == CU_IO_PORTA) ? cval : cpu_state.iors[CU_IO_PORTA];
    if ((pa_ddr & 0x80U) && (pa_out & 0x80U)){ diagnostics_event(DIAG_OPEN_DRAIN_HIGH, 0xA7U); }
   });
   cu_spi_cs_set(CU_SPI_CS_RAM, (cio & 0x10U) == 0U, cpu_state.cycle);
   break;

  case CU_IO_PORTB:   /* Sync output */
  case CU_IO_DDRB:

   if (port == CU_IO_PORTB){
    pio = pval & cpu_state.iors[CU_IO_DDRB];
    cio = cval & cpu_state.iors[CU_IO_DDRB];
   }else{
    pio = pval & cpu_state.iors[CU_IO_PORTB];
    cio = cval & cpu_state.iors[CU_IO_PORTB];
   }

   if (((pio ^ cio) & 1U) != 0U){   /* Sync edge */

    t0 = WRAP32(cpu_state.cycle - video_pedge); /* Cycles elapsed since previous edge */
    video_pedge = cpu_state.cycle;

    if ((cio & 1U) == 1U){      /* Rising edge */

     if ( (video_pulsectr <= 268U) &&
          (video_pulsectr != 251U) ){
      video_pulsectr ++;
     }
     if (video_pulsectr <  252U){
      video_frame.rowcdif ++;
     }
     if (video_pulsectr == 270U){
      video_pulsectr      = 0U;
      video_frame.rowcdif = 0U - 252U;
     }
     t1 = WRAP32(cpu_state.cycle - video_prise);
     video_prise = cpu_state.cycle;
     if (!video_interlace_enabled || !video_fields.active){
     if       ( (t1 >=  944U) &&
                (t1 <= 1012U) && /* Sync to first normal pulse (978 cycles apart from last rise) */
                (video_pulsectr >= 252U) ){
      video_pulsectr = 270U;
     }else if ( (t1 >= 1718U) &&
                (t1 <= 1786U) ){ /* Sync to first VSync pulse (1752 cycles apart from last rise) */
      video_pulsectr = 252U;
     }else{}

     }
     if (video_interlace_enabled){
      auint sync_pulse=video_interlace_sync(&video_fields,t0,t1,(uint32_t)cpu_state.cycle);
      if(sync_pulse!=0U){
       if(sync_pulse==252U && video_fields.active && video_fields.short_entry){
        video_frame.rowcdif--;
       }
       video_pulsectr=sync_pulse;
      }
     }

     if ( (video_pulsectr < 252U) ||
          (video_pulsectr == 270U) ){ /* 0 - 251 & 270 are normal rises 136 cycles after the fall */
      video_frame.pulse[video_pulsectr].rise = t0 - 136U;
     }else{
      switch (video_pulsectr){
       case 252U:
       case 253U:
       case 254U:
       case 255U:
       case 256U:
       case 257U:                /* 251 - 257 come 68 cycles after the fall */
        video_frame.pulse[video_pulsectr].rise = t0 - 68U;
        break;
       case 258U:
       case 259U:
       case 260U:
       case 261U:
       case 262U:
       case 263U:                /* 258 - 263 come 774 cycles after the fall */
        video_frame.pulse[video_pulsectr].rise = t0 - 774U;
        break;
       case 264U:
       case 265U:
       case 266U:
       case 267U:
       case 268U:
       case 269U:                /* 264 - 269 come 68 cycles after the fall */
        video_frame.pulse[video_pulsectr].rise = t0 - 68U;
        break;
       default:                  /* Out of sync */
        break;
      }
     }

    }else{                       /* Falling edge */

     DIAG_CALL(diagnostics_sync(cpu_state.cycle));
     if (video_tv_sync){
      /* The completed row began at the preceding falling edge. */
      video_tv_row_offset = video_tv_offset;
      video_tv_offset = tv_sync_edge(&video_tv_pll, (uint32_t)cpu_state.cycle, video_tv_recovery);
     }

     if ( (video_pulsectr < 252U) ||
          (video_pulsectr == 270U) ){ /* 0 - 251 & 270 are normal falls 1684 cycles after the rise */
      if (video_interlace_enabled && video_fields.active &&
          (video_fields.current != 0U) && (video_pulsectr == 251U) &&
          (video_frame.rowcdif == 0U)){
       /* T254 lower field ends with a half-line (774 cy) before pre-EQ */
       video_frame.pulse[video_pulsectr].fall = t0 - 774U;
      }else{
       video_frame.pulse[video_pulsectr].fall = t0 - 1684U;
      }
      video_rowflag = TRUE;      /* Trigger new row */
      video_cycle   = VIDEO_CY_MAX; /* Also flags new row */
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
      t2 = VIDEO_BEAM_CYCLE_NOW();
      if (cu_debug_timing_scan_gate) cu_debug_timing_row_boundary(video_beam_pulse, t2, video_pulsectr);
      video_beam_prev_pulse = video_beam_pulse;
      video_beam_prev_line_cycles = t2;
      video_beam_line_start_cycle = cpu_state.cycle;
      video_beam_pulse = video_pulsectr;
#endif
     }else{
      switch (video_pulsectr){
       case 252U:
       case 253U:
       case 254U:
       case 255U:
       case 256U:
       case 257U:                /* 252 - 257 come 842 cycles after the rise */
        video_frame.pulse[video_pulsectr].fall = t0 - 842U;
        break;
       case 258U:
       case 259U:
       case 260U:
       case 261U:
       case 262U:
       case 263U:                /* 258 - 263 come 136 cycles after the rise */
        video_frame.pulse[video_pulsectr].fall = t0 - 136U;
        break;
       case 264U:
       case 265U:
       case 266U:
       case 267U:
       case 268U:
       case 269U:                /* 264 - 269 come 842 cycles after the rise (1752 on T254 exit) */
        if (video_interlace_enabled && video_fields.active &&
            video_fields.short_entry && (video_pulsectr == 269U)){
         video_frame.pulse[video_pulsectr].fall = t0 - 1752U;
        }else{
         video_frame.pulse[video_pulsectr].fall = t0 - 842U;
        }
        break;
       default:                  /* Out of sync */
        break;
      }
      if ((video_pulsectr & 1U) != 0U){
       video_rowflag = TRUE;    /* Odd pulses trigger new row */
       video_cycle   = VIDEO_CY_MAX; /* Also flags new row */
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
       t2 = VIDEO_BEAM_CYCLE_NOW();
       if (cu_debug_timing_scan_gate) cu_debug_timing_row_boundary(video_beam_pulse, t2, video_pulsectr);
       video_beam_prev_pulse = video_beam_pulse;
       video_beam_prev_line_cycles = t2;
       video_beam_line_start_cycle = cpu_state.cycle;
       video_beam_pulse = video_pulsectr;
#endif
      }
     }

    }

#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
    if (cu_debug_timing_sync_gate){
     cu_debug_timing_sync_edge(video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), ((cio & 1U) != 0U) ? TRUE : FALSE);
    }
#endif
   }

   break;

  case CU_IO_PORTC:   /* Pixel output */

#if FLAG_AVR_GPIO
   gpio_pixels = cval & cpu_state.iors[CU_IO_DDRC];
#else
   /* Special shortcut masking with the DDR register. This port tolerates a
   ** bit of inaccuracy since it is only graphics and is most frequently
   ** written "normally" (the DDR is used for fade effects on it) */
   cval &= cpu_state.iors[CU_IO_DDRC];
#endif
   break;

#if FLAG_AVR_GPIO
  case CU_IO_DDRC:
   gpio_pixels = cpu_state.iors[CU_IO_PORTC] & cval;
   break;
#endif

  case CU_IO_PORTD:   /* SD card Chip Select */
  case CU_IO_DDRD:
#ifdef TARGET_EMSCRIPTEN
   web_uart_reset_gpio(port==CU_IO_DDRD?cval:cpu_state.iors[CU_IO_DDRD],port==CU_IO_PORTD?cval:cpu_state.iors[CU_IO_PORTD]);
#endif
   if((pval & (1<<3)) != (cval & (1<<3))){ /* ESP8266 reset pin changed */
     /* ESP_RESET has a board pull-up: an input releases the open-drain line. */
     auint esp_ddr=(port==CU_IO_DDRD)?cval:cpu_state.iors[CU_IO_DDRD];
     auint esp_port=(port==CU_IO_PORTD)?cval:cpu_state.iors[CU_IO_PORTD];
     cu_esp_reset_pin((!(esp_ddr&8u)||(esp_port&8u))?1:0, cpu_state.cycle);
   }

   cu_avr_check_uart_break(
    (port==CU_IO_DDRD)?cval:cpu_state.iors[CU_IO_DDRD],
    (port==CU_IO_PORTD)?cval:cpu_state.iors[CU_IO_PORTD],
    cpu_state.iors[CU_IO_UCSR0B], cpu_state.cycle);
   if (port == CU_IO_PORTD){
    cio = cval & cpu_state.iors[CU_IO_DDRD];
   }else{
    cio = cval & cpu_state.iors[CU_IO_PORTD];
   }
   DIAG_CALL({
    auint pd_ddr = (port == CU_IO_DDRD) ? cval : cpu_state.iors[CU_IO_DDRD];
    auint pd_out = (port == CU_IO_PORTD) ? cval : cpu_state.iors[CU_IO_PORTD];
    if ((pd_ddr & 0x08U) && (pd_out & 0x08U)){ diagnostics_event(DIAG_OPEN_DRAIN_HIGH, 0xD3U); }
   });
   cu_spi_cs_set(CU_SPI_CS_SD, (cio & 0x40U) == 0U, cpu_state.cycle);
   break;

  case CU_IO_OCR2A:   /* PWM audio output */

   if (cpu_state.iors[CU_IO_TCCR2B] != 0U){
    if (audio_native_rate != 1U){
     audio_native_advance();
     audio_native_value = cval;
    }
    audio_samples[audio_wp] = cval;
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
    if (audio_debug_active){ cu_avr_audio_debug_event(cval); }
#endif
    if (audio_rp == audio_wp){ audio_rp = (audio_rp + 1U) & 0x3U; }
    audio_wp = (audio_wp + 1U) & 0x3U;
   }
   break;

  case CU_IO_TCNT1H:  /* Timer1 counter, high */
  case CU_IO_OCR1AH:
  case CU_IO_OCR1BH:

   cpu_state.latch = cval; /* Write into latch (value written to the port itself is ignored) */
   cval = pval;
   break;

  case CU_IO_TCNT1L:  /* Timer1 counter, low */

   t0    = (cpu_state.latch << 8) | cval;
   timer1_base = WRAP32(cpu_state.cycle - t0);
#if FLAG_AVR_TIMER1_CLOCK
   timer1_clock.count = (uint16_t)t0;
   timer1_clock.cycle = (uint32_t)cpu_state.cycle;
#endif
   timer1_compare_blocked = TRUE;
   cycle_next_event = WRAP32(cpu_state.cycle + 1U); /* Request HW processing */
   break;

  case CU_IO_TIFR1:   /* Timer1 interrupt flags */

   cval  = pval & (~cval);
   break;

  case CU_IO_TCCR2A:  /* Timer2: counted up to here under the old setting */
  case CU_IO_TCCR2B:

   cu_avr_timer2_sync();
   break;

  case CU_IO_TCNT2:   /* Timer2 counter */

   cu_avr_timer2_sync();
   timer2_tick0 = (timer2_tick0 & (~0xFFU)) | cval;
   break;

  case CU_IO_TIFR2:   /* Timer2 interrupt flags: a one clears */

   cu_avr_timer2_sync();
   cval  = cpu_state.iors[CU_IO_TIFR2] & (~cval);
   break;

  case CU_IO_TIMSK1:
   event_it = TRUE; /* A previously latched flag can become unmasked. */
   break;

  case CU_IO_OCR1AL:
   cpu_state.iors[CU_IO_OCR1AH] = cpu_state.latch;
   cycle_next_event = WRAP32(cpu_state.cycle + 1U);
   break;

  case CU_IO_OCR1BL:
   cpu_state.iors[CU_IO_OCR1BH] = cpu_state.latch;
   cycle_next_event = WRAP32(cpu_state.cycle + 1U);
   break;

  case CU_IO_TCCR1A:  /* Timer1 mode */
  case CU_IO_TCCR1B:  /* Timer1 control */

#if FLAG_AVR_TIMER1_CLOCK
   (void)timer1_value();
   if (port == CU_IO_TCCR1B){ timer1_clock.source = (uint8)(cval & 7U); }
#endif
   cycle_next_event = WRAP32(cpu_state.cycle + 1U); /* Request HW processing */
   break;

#if FLAG_AVR_TIMER1_CLOCK
  case CU_IO_GTCCR:
   (void)timer1_value();
   if ((cval & 1U) || timer1_clock.held){ timer1_clock.phase_origin = (uint32_t)cpu_state.cycle; }
   timer1_clock.held = ((cval & 0x81U) == 0x81U);
   if (!(cval & 0x80U)){ cval &= ~3U; }
   cycle_next_event = WRAP32(cpu_state.cycle + 1U);
   break;
#endif


  case CU_IO_UDR0:    /* USART0 data */
   if ((cpu_state.iors[CU_IO_UCSR0B] & (1U << TXEN0)) &&
       (cpu_state.iors[CU_IO_UCSR0A] & (1U << UDRE0))){
    cu_esp_uzebox_write(cval, cpu_state.cycle);
    if (cpu_state.usr0_tran){
     cpu_state.iors[CU_IO_UCSR0A] &= ~(1U << UDRE0);
    }else{
     cpu_state.usr0_tran = TRUE;
     cpu_state.usr0_end = WRAP32(cpu_state.cycle + cu_avr_uart_frame_cycles() + cu_avr_uart_start_delay());
     if (WRAP32(cycle_next_event - cpu_state.cycle) >
         WRAP32(cpu_state.usr0_end - cpu_state.cycle)){
      cycle_next_event = cpu_state.usr0_end;
     }
    }
   }else{ cval = pval; } /* Disabled or full: hardware ignores the write. */
   break;

  case CU_IO_UCSR0A: /* U2X/MPCM writable; TXC is write-one-to-clear. */
   /* Acknowledging TXC must not reconfigure the peer or flush pending RX. */
   if ((pval ^ cval) & 3U){ cu_esp_uzebox_modify(port, cval, cpu_state.cycle); }
   cval = (pval & ~3U) | (cval & 3U);
   if (val & (1U << TXC0)){ cval &= ~(1U << TXC0); }
   break;

  case CU_IO_UCSR0B: /* Interrupt mask changes may expose a latched TXC. */
   if ((pval ^ cval) & 0x1DU){ cu_esp_uzebox_modify(port, cval, cpu_state.cycle); }
   cu_avr_check_uart_break(cpu_state.iors[CU_IO_DDRD], cpu_state.iors[CU_IO_PORTD], cval, cpu_state.cycle);
   event_it = TRUE;
   break;

  case CU_IO_UBRR0L: /* Baud bits 0-7: writing UBRR0L reloads the baud down-counter */
   uart_baud_origin = cpu_state.cycle;
   cu_esp_uzebox_modify(port, cval, cpu_state.cycle);
   break;

  case CU_IO_UCSR0C: /* UART frame settings(ie 8N1) */
  case CU_IO_UBRR0H: /* Baud bits 8-11 */
   cu_esp_uzebox_modify(port, cval, cpu_state.cycle);
   break;

  case CU_IO_SPDR:    /* SPI data */

   DIAG_CALL(if(cu_avr_spi_busy(&cpu_state) && (cpu_state.iors[CU_IO_SPCR]&0x40U))
    diagnostics_event(DIAG_SPI_COLLISION,cval));
   if (cu_avr_spi_start(&cpu_state, cval)){
     if ((spi_margin | spi_jitter) != 0U){ cpu_state.spi_end = WRAP32(cpu_state.spi_end + cu_avr_spi_extra()); }
     DIAG_CALL(diagnostics_spi_write());
     if ( (WRAP32(cycle_next_event  - cpu_state.cycle)) >
          (WRAP32(cpu_state.spi_end - cpu_state.cycle)) ){
      cycle_next_event = cpu_state.spi_end; /* Set SPI HW processing target */
     }
     cpu_state.spi_rx = cu_spi_recv(cpu_state.cycle);
     cpu_state.spi_tx = cval;
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
     if (cu_debug_timing_trace_gate && cu_debug_timing_trace_event_enabled(CU_TIMING_EVT_SPI)){
      auint spi_flags = 0U;
      if ((cpu_state.iors[CU_IO_SPCR] & 0x08U) != 0U) spi_flags |= CU_TIMING_SPI_CPOL;
      if ((cpu_state.iors[CU_IO_SPCR] & 0x04U) != 0U) spi_flags |= CU_TIMING_SPI_CPHA;
      if ((cpu_state.iors[CU_IO_SPCR] & 0x20U) != 0U) spi_flags |= CU_TIMING_SPI_DORD;
      cu_debug_timing_trace_spi(cval, cpu_state.spi_rx, WRAP32(cpu_state.spi_end - cpu_state.cycle), spi_flags, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
     }
#endif
   }
   cval = pval; /* SPDR reads the receive buffer, never the TX latch. */
   break;

  case CU_IO_SPCR:    /* SPI control */

   if (!(cval & 0x40U)){
    cpu_state.spi_tran = FALSE;
    cpu_state.spi_clear &= ~CU_SPI_WCOL_TAIL;
   }
   break;

  case CU_IO_SPSR:    /* Only SPI2X is writable; flags are read-only. */

   cval = (pval & 0xC0U) | (cval & 1U);
   break;

  case CU_IO_EECR:    /* EEPROM control */

   if (cpu_state.eep_wrte){
    /* EEPE and the programming mode are locked until the operation ends;
    ** read/master-enable strobes cannot interrupt an active write. */
    cval = (cval & ~0x37U) | (pval & 0x32U);
    break;
   }
   if ((pval & 0x04U) == 0U){
    cval &= ~0x02U;   /* Without EEMPE, programming (EEPE) can not start */
   }
   if ((cval & 0x04U) != 0U){
    cpu_state.eep_end  = WRAP32(cpu_state.cycle + 4U); /* Open EEPE window (4 cycles) */
    if ( (WRAP32(cycle_next_event  - cpu_state.cycle)) >
         (WRAP32(cpu_state.eep_end - cpu_state.cycle)) ){
     cycle_next_event = cpu_state.eep_end; /* Set EEPROM HW processing target */
    }
   }

   if ( ((pval & 0x02U) == 0U) &&
        ((cval & 0x02U) != 0U) ){ /* Programming started */
    cpu_state.eep_wrte = TRUE;
    t0 = cval & 0x30U;  /* Mode committed by this register write */
    cpu_state.eep_end  = EEPROM_EWR_TIM;
    if (t0 == 0U){ cpu_state.eep_end *= 2U; } /* Erase + Write */
    cpu_state.eep_end  = WRAP32(cpu_state.eep_end + cpu_state.cycle);
    if ( (WRAP32(cycle_next_event  - cpu_state.cycle)) >
         (WRAP32(cpu_state.eep_end - cpu_state.cycle)) ){
     cycle_next_event = cpu_state.eep_end; /* Set EEPROM HW processing target */
    }
    UPDATE_HARDWARE;  /* 2 cycles write stall. */
    UPDATE_HARDWARE;  /* Note: IT checks are slightly off due to this, but this inaccuracy is tolerable. */
    cval &= ~0x04U;   /* Turn off EEMPE (succesfully entered programming) */
   }

   if (cval & 0x01U){ /* EEPROM read (EERE) strobe */
    if (!cpu_state.eep_wrte){ /* During writing it can't be done */
     t0 = ( ((auint)(cpu_state.iors[CU_IO_EEARH]) << 8) |
            ((auint)(cpu_state.iors[CU_IO_EEARL])     ) ) & 0x7FFU;
     cpu_state.iors[CU_IO_EEDR] = cpu_state.eepr[t0];
     UPDATE_HARDWARE;
     UPDATE_HARDWARE;
     UPDATE_HARDWARE; /* 4 cycles read stall. */
     UPDATE_HARDWARE; /* Note: IT checks are slightly off due to this, but this inaccuracy is tolerable. */
    }
    cval &= ~0x01U;
    /* Note: The EERE bit is a little hazy, it is not described whether it is
    ** cleared after write or not, the SBI / CBI instructions might work
    ** differently on this port than read + mask + write. Clearing it however
    ** works for the documented usage (the bit is never read anyway). */
   }
   break;

  case CU_IO_EEARH:   /* EEPROM address & data registers */
  case CU_IO_EEARL:
  case CU_IO_EEDR:

   if (cpu_state.eep_wrte){
    cval = pval;      /* During EEPROM programming, these can't be modified */
   }
   break;

  case CU_IO_WDTCSR:  /* Watchdog timer control */

   if ( ((pval & 0x48U) == 0U) &&
        ((cval & 0x48U) != 0U) ){ /* Watchdog becomes enabled, so start it */
    cpu_state.wd_end = WRAP32(cu_avr_getwdto() + cpu_state.cycle);
    if ( (WRAP32(cycle_next_event - cpu_state.cycle)) >
         (WRAP32(cpu_state.wd_end - cpu_state.cycle)) ){
     cycle_next_event = cpu_state.wd_end; /* Set Watchdog timeout HW processing target */
    }
   }
   break;

  case CU_IO_SPMCSR:  /* Store program memory control & status */

   cval = (cval & (~0x40U)) | (pval & 0x40U); /* RRWSB bit can not be written */
   if (flash_rd_pending && ((cval & 0x01U) == 0U)){
    cu_avr_flash_rd_close(); /* SPMEN cleared: fuse / signature read ends */
   }
   if ( ((pval & 0x01U) == 0U) &&
        ((cval & 0x01U) != 0U) && /* SPM enable just turned on */
        (!cpu_state.spm_prge) ){
    t0 = cval & 0x3EU;    /* SPM mode select bits */
    if ( (t0 == 0x00U) || /* Page load (filling temp buffer) */
         (t0 == 0x02U) || /* Page erase */
         (t0 == 0x04U) || /* Page write */
         (t0 == 0x08U) || /* Boot lock bit set, fuse and lock bit read */
         (t0 == 0x10U) || /* RWW section read enable */
         (t0 == 0x20U) ){ /* Signature row read */
     cpu_state.spm_mode = t0;
     cpu_state.spm_end  = WRAP32(cpu_state.cycle + 4U);
     if ( (WRAP32(cycle_next_event  - cpu_state.cycle)) >
          (WRAP32(cpu_state.spm_end - cpu_state.cycle)) ){
      cycle_next_event = cpu_state.spm_end; /* Set SPM HW processing target */
     }
     if ((t0 == FLASH_RD_BLB) || (t0 == FLASH_RD_SIG)){
      flash_rd_pending = TRUE; /* LPM reads fuses / signature until spm_end */
      cu_avr_flash_rd_apply();
     }
    }
   }
   break;

  case CU_IO_SREG:    /* Status register */

   if ((((~pval) & cval) & SREG_IM) != 0U){
    event_it = TRUE;  /* Interrupts become enabled, so check them */
   }
   break;

 case 0x39: /* Emulator-only, whisper logging */
#if FLAG_PRINTF_WHISPER || HEADLESS
   printf("%02x", cval);
#endif
   break;
 case 0x3A: /* Purposely printf, so it works with -DHEADLESS=1 */
#if FLAG_PRINTF_WHISPER || HEADLESS
   printf("%c", cval);
   fflush(stdout); /* So a script or an IDE terminal reading the pipe sees it at once */
#endif
   break;

  default:

   break;

 }

#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 if (cu_debug_timing_trace_gate){
  if (port == CU_IO_PORTC && cval != pval){
   cu_debug_timing_trace_event(CU_TIMING_EVT_PORTC, cval, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
  }else if (port == CU_IO_PORTB || port == CU_IO_DDRB){
   auint oldio = (port == CU_IO_PORTB) ? (pval & cpu_state.iors[CU_IO_DDRB]) : (pval & cpu_state.iors[CU_IO_PORTB]);
   auint newio = (port == CU_IO_PORTB) ? (cval & cpu_state.iors[CU_IO_DDRB]) : (cval & cpu_state.iors[CU_IO_PORTB]);
   if (((oldio ^ newio) & 1U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_SYNC, newio & 1U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
  }else if (port == CU_IO_PORTA || port == CU_IO_DDRA){
   auint oldio = (port == CU_IO_PORTA) ? (pval & cpu_state.iors[CU_IO_DDRA]) : (pval & cpu_state.iors[CU_IO_PORTA]);
   auint newio = (port == CU_IO_PORTA) ? (cval & cpu_state.iors[CU_IO_DDRA]) : (cval & cpu_state.iors[CU_IO_PORTA]);
   if (((oldio ^ newio) & 0x10U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_RAM_CS, (newio & 0x10U)?1U:0U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
   if (((oldio ^ newio) & 0x04U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_CTR_LATCH, (newio & 0x04U)?1U:0U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
   if (((oldio ^ newio) & 0x08U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_CTR_CLOCK, (newio & 0x08U)?1U:0U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
   if (trace_pina_valid){
    auint new_pina = cpu_state.iors[CU_IO_PINA];
    if (((trace_old_pina ^ new_pina) & 0x01U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_CTR_DATA0, new_pina & 1U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
    if (((trace_old_pina ^ new_pina) & 0x02U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_CTR_DATA1, (new_pina >> 1) & 1U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
   }
  }else if (port == CU_IO_PORTD || port == CU_IO_DDRD){
   auint oldio = (port == CU_IO_PORTD) ? (pval & cpu_state.iors[CU_IO_DDRD]) : (pval & cpu_state.iors[CU_IO_PORTD]);
   auint newio = (port == CU_IO_PORTD) ? (cval & cpu_state.iors[CU_IO_DDRD]) : (cval & cpu_state.iors[CU_IO_PORTD]);
   if (((oldio ^ newio) & 0x40U) != 0U) cu_debug_timing_trace_event(CU_TIMING_EVT_SD_CS, (newio & 0x40U)?1U:0U, 0U, video_beam_pulse, VIDEO_BEAM_CYCLE_NOW(), cpu_state.cycle);
  }
 }
#endif
 cpu_state.iors[port] = cval;
 if(port==CU_IO_PORTA || port==CU_IO_DDRA){
  cu_uzenet_tick(cpu_state.cycle);
  if (cu_uzenet_enabled()){
   cycle_next_event = WRAP32(cpu_state.cycle + 1U);
  }
 }
}



/*
** Reads from an I/O port
*/
#if FLAG_AVR_GPIO
static auint gpio_read(auint pin)
{
 auint n = (pin - CU_IO_PINA) / 3U;
 auint ddr = cpu_state.iors[pin + 1U], latch = cpu_state.iors[pin + 2U];
 auint mask = 0U, value = 0U, board_pullups = 0U;
 if (n == 0U){ mask = 3U; value = cpu_state.iors[CU_IO_PINA] & 3U; board_pullups = 0x80U; }
 if (n == 3U){ board_pullups = 8U; } /* ESP reset's board pull-up. */
 value = (value & ~gpio_drive_mask[n]) | (gpio_drive_value[n] & gpio_drive_mask[n]);
 mask |= gpio_drive_mask[n];
 auint pulls = (cpu_state.iors[CU_IO_MCUCR] & 0x10U) ? 0U : latch;
 auint inputs = (value & mask) | ((pulls | board_pullups) & ~mask);
 return ((latch & ddr) | (inputs & ~ddr)) & 255U;
}
void cu_avr_gpio_set_input(auint port,auint mask,auint value)
{
 if (port < 4U){
  gpio_drive_mask[port] = (uint8)mask;
  gpio_drive_value[port] = (uint8)value;
 }
}
#endif
static auint cu_avr_read_io(auint port)
{
 auint t0;
 auint ret = 0U;

 access_io[port] |= CU_MEM_R;
 CU_GDB_WATCH_R(port);

 switch (port){

  case CU_IO_PINA:
#if FLAG_AVR_GPIO
   ret=gpio_read(CU_IO_PINA);
#ifdef TARGET_EMSCRIPTEN
   ret=web_uart_pina(ret,cpu_state.cycle);
#else
   ret=cu_uzenet_pina(ret,cpu_state.cycle);
#endif
   if(gpio_drive_mask[0]&0x80U)ret&=gpio_drive_value[0]|0x7fU;
   ret=(ret&~cpu_state.iors[CU_IO_DDRA])|
       (cpu_state.iors[CU_IO_PORTA]&cpu_state.iors[CU_IO_DDRA]);
#else
#ifdef TARGET_EMSCRIPTEN
   ret=web_uart_pina(cpu_state.iors[CU_IO_PINA],cpu_state.cycle);
#else
   ret = cu_uzenet_pina(cpu_state.iors[CU_IO_PINA],cpu_state.cycle);
#endif
#endif
   break;
#if FLAG_AVR_GPIO
  case CU_IO_PINB:
  case CU_IO_PINC:
  case CU_IO_PIND:
   ret=gpio_read(port);
   break;
#endif
  case CU_IO_SPSR:
   ret = cu_avr_spi_status(&cpu_state);
   break;

  case CU_IO_SPDR:
   DIAG_CALL(diagnostics_spi_read());
   ret = cpu_state.iors[CU_IO_SPDR];
   cu_avr_spi_access(&cpu_state);
   break;

  case CU_IO_TCNT1L:
#if FLAG_AVR_TIMER1_CLOCK
   t0=timer1_value();
#else
   t0  = WRAP32(cpu_state.cycle - timer1_base); /* Current TCNT1 value */
#endif
   cpu_state.latch = (t0 >> 8) & 0xFFU;
   ret = t0 & 0xFFU;
   break;

  case CU_IO_TCNT1H:
   ret = cpu_state.latch;
   break;

  case CU_IO_TCNT2:
  case CU_IO_TIFR2:
   cu_avr_timer2_sync();
   ret = cpu_state.iors[port];
   break;

  case CU_IO_UDR0: /* read a UART byte */
   ret = cu_esp_uzebox_read(cpu_state.cycle); /* module will do the appropriate thing based on settings and state... */
   break;

  case CU_IO_UCSR0A: /* UART Rx/Tx ready status */
   /* TX flags are MCU state: importing the peer's idle-level TXC would
   ** reassert an acknowledged interrupt forever. Only RX comes from it. */
   cpu_state.iors[CU_IO_UCSR0A] &= ~((1<<RXC0) | (1<<FE0) | (1<<DOR0) | (1<<UPE0));
   cpu_state.iors[CU_IO_UCSR0A] |= cu_esp_uzebox_read_ready(cpu_state.cycle);

   ret = cpu_state.iors[CU_IO_UCSR0A];
   break;
#ifdef HEADLESS
  case 0x3A: /* reading from first whisper port, allows program to detect if running headless */
  qe.type = SDL_QUIT;
  SDL_PushEvent(&qe);
#endif
  break;
  default:
   ret = cpu_state.iors[port];
   break;
 }

#ifdef ENABLE_DEBUGGER
 if (cu_debug_mem_active){ cu_avr_debug_mem_event(CU_AVR_WATCH_REGION_IO, CU_AVR_WATCH_READ, port & 0x00FFU, ret); }
#endif

 return ret;
}

#ifdef ENABLE_DEBUGGER
static void cu_avr_debug_mem_refresh(void)
{
 cu_debug_mem_active = watchpoints_armed;
#ifdef ENABLE_MEMORY_TRACE
 if (memory_trace_on){ cu_debug_mem_active = TRUE; }
#endif
 cu_spir_set_access_hook(cu_debug_mem_active ? cu_avr_spir_event : NULL);
}

static void cu_avr_watchpoints_refresh(void)
{
 auint i;
 watchpoints_armed = FALSE;
 for (i = 0U; i < CU_AVR_WATCH_SLOTS; i++){
  if ((watchpoint_map[i].enabled != 0U) && ((watchpoint_map[i].flags & (CU_AVR_WATCH_READ | CU_AVR_WATCH_WRITE)) != 0U)){
   watchpoints_armed = TRUE;
   break;
  }
 }
 cu_avr_debug_mem_refresh();
}

static void cu_avr_debug_mem_event(auint region, auint flags, auint addr, auint value)
{
 auint i;
#ifdef ENABLE_MEMORY_TRACE
 if (memory_trace_on){
  uint32 seq = memory_trace_seq++;
  cu_avr_memtrace_event_t* e = &memory_trace_buf[seq % CU_AVR_MEMTRACE_CAP];
  e->seq = seq;
  e->abs_cycle = cpu_state.cycle;
  e->pc = (uint16)(cpu_state.pc & 0x7FFFU);
  e->addr = (uint32)addr;
#if defined(ENABLE_API_SERVER)
  e->row = (uint16)(video_beam_pulse & 0xFFFFU);
  e->beam_cycle = (uint16)((VIDEO_BEAM_CYCLE_NOW() > 0xFFFFU) ? 0xFFFFU : VIDEO_BEAM_CYCLE_NOW());
#else
  e->row = (uint16)(video_pulsectr & 0xFFFFU);
  e->beam_cycle = (uint16)((video_cycle > 0xFFFFU) ? 0xFFFFU : video_cycle);
#endif
  e->region = (uint8)region;
  e->flags = (uint8)flags;
  e->value = (uint8)(value & 0xFFU);
  e->reserved = 0U;
  if (memory_trace_count < CU_AVR_MEMTRACE_CAP){ memory_trace_count++; }
 }
#endif
 if ((!watchpoints_armed) || watchpoint_hit.valid){ return; }
 for (i = 0U; i < CU_AVR_WATCH_SLOTS; i++){
  cu_avr_watchpoint_t const* wp = &watchpoint_map[i];
  if (wp->enabled == 0U){ continue; }
  if (wp->region != (uint8)region){ continue; }
  if ((wp->flags & flags) == 0U){ continue; }
  if (watch_value_enabled[i] && (watch_value[i] != (uint8)(value & 0xFFU))){ continue; }
  boole inside=(addr >= wp->start_addr && addr <= wp->end_addr);
  if ((wp->flags & CU_AVR_WATCH_OUTSIDE) ? inside : !inside){ continue; }
  watchpoint_hit.valid = TRUE;
  watchpoint_hit.slot = (uint8)i;
  watchpoint_hit.region = (uint8)region;
  watchpoint_hit.flags = (uint8)flags;
  watchpoint_hit.addr = (uint32)addr;
  watchpoint_hit.cycle=cpu_state.cycle;
  watchpoint_hit.row=cu_avr_get_video_beam_pulse();
  watchpoint_hit.beam=cu_avr_get_video_beam_cycle();
  watchpoint_hit.value = (uint8)(value & 0xFFU);
  watchpoint_hit.pc = (uint16)(cpu_state.pc & 0x7FFFU);
  if(wp->flags & CU_AVR_WATCH_OUTSIDE) DIAGNOSTIC(DIAG_GUARD,addr);
  debug_event_break = TRUE;
  return;
 }
}
static void cu_avr_spir_event(auint flags, auint addr, auint value, auint cycle)
{
 boole old_hit=watchpoint_hit.valid;
 cu_avr_debug_mem_event(CU_AVR_WATCH_REGION_SPIRAM,flags,addr,value);
 if (!old_hit && watchpoint_hit.valid) { watchpoint_hit.pc=debug_instruction_pc; watchpoint_hit.cycle=cycle; }
#ifdef ENABLE_MEMORY_TRACE
 if(memory_trace_on) {
  cu_avr_memtrace_event_t *e=&memory_trace_buf[(memory_trace_seq-1)%CU_AVR_MEMTRACE_CAP];
  e->pc=debug_instruction_pc; e->abs_cycle=cycle;
 }
#endif
}
#ifdef ENABLE_AUDIO_TRACE
static void cu_avr_audio_debug_refresh(void)
{
 audio_debug_active = (audio_trace_on || (audio_break_mode_ != CU_AVR_AUDIO_BREAK_OFF)) ? TRUE : FALSE;
}

static void cu_avr_audio_debug_event(auint value)
{
 cu_avr_audio_event_t ev;
 auint dist;
 boole hit = FALSE;
 value &= 0xFFU;
 memset(&ev, 0, sizeof(ev));
 ev.seq = audio_trace_seq;
 ev.abs_cycle = cpu_state.cycle;
 ev.pc = (uint16)(cpu_state.pc & 0x7FFFU);
#if defined(ENABLE_API_SERVER)
 ev.row = (uint16)(video_beam_pulse & 0xFFFFU);
 ev.beam_cycle = (uint16)((VIDEO_BEAM_CYCLE_NOW() > 0xFFFFU) ? 0xFFFFU : VIDEO_BEAM_CYCLE_NOW());
#else
 ev.row = (uint16)(video_pulsectr & 0xFFFFU);
 ev.beam_cycle = (uint16)((video_cycle > 0xFFFFU) ? 0xFFFFU : video_cycle);
#endif
 ev.value = (uint8)value;
 if (value == 0U){ ev.flags |= CU_AVR_AUDIO_FLAG_RAIL_LOW; audio_rail_low_total_++; }
 if (value == 255U){ ev.flags |= CU_AVR_AUDIO_FLAG_RAIL_HIGH; audio_rail_high_total_++; }
 dist = (value >= 128U) ? (value - 128U) : (128U - value);
 if (dist > audio_peak_distance_){ audio_peak_distance_ = dist; }
 audio_event_total_++;
 if (audio_break_mode_ == CU_AVR_AUDIO_BREAK_RAIL){
  hit = ((value == 0U) || (value == 255U)) ? TRUE : FALSE;
 }else if (audio_break_mode_ == CU_AVR_AUDIO_BREAK_OUTSIDE){
  hit = ((value <= (auint)audio_break_low_) || (value >= (auint)audio_break_high_)) ? TRUE : FALSE;
 }
 if (hit){ ev.flags |= CU_AVR_AUDIO_FLAG_BREAK; }
 if (audio_trace_on){
  cu_avr_audio_event_t* dst = &audio_trace_buf[audio_trace_seq % CU_AVR_AUDIO_TRACE_CAP];
  ev.seq = audio_trace_seq;
  *dst = ev;
  audio_trace_seq++;
  if (audio_trace_count_ < CU_AVR_AUDIO_TRACE_CAP){ audio_trace_count_++; }
 }
 if (hit && !audio_break_hit_valid){
  audio_break_hit_event = ev;
  audio_break_hit_valid = TRUE;
  debug_event_break = TRUE;
 }
}
#endif
#endif


/*
** Emulates a single (compiled) AVR instruction and any associated hardware
** tasks.
*/
/* The PC already points at the skipped payload. Never read past flash.
** No guest state is changed: this is an ordinary two-cycle RJMP on AVR. */
static void cu_avr_speed_marker(void)
{
 auint addr = (cpu_state.pc & 0x7FFFU) * 2U;
 uint8 const* p;
 if (addr > 65528U){ return; }
 p = &cpu_state.crom[addr];
 if (p[0] == 0x55U && p[1] == 0x43U && p[2] == 0x58U && p[3] == 0x45U &&
     p[4] <= 1U && p[5] == 0U && p[6] == (255U - p[4]) && p[7] == 255U){
  speed_requested = (p[4] != 0U);
 }else if (p[0] == 0x55U && p[1] == 0x43U && p[2] == 0x48U && p[3] == 0x48U &&
           p[6] == (255U - p[4]) && p[7] == (255U - p[5]) && p[4] != 0xFFU){
  /* Dynamic audio hints work in both UZE and HEX, independent of host hooks. */
  if (p[4] == 0x86U) audio_native_set(p[5]);
  else if (hex_hint_hook) hex_hint_hook(p[4], p[5]);
 }
}

boole cu_avr_speed_requested(void){ return speed_requested; }

#ifdef __EMSCRIPTEN__
#ifndef FLAG_NATIVE
#include "cu_avr_e.h"
#else
#include "cu_avr_n.h"
#endif
#else
#include "cu_avr_n.h"
#endif



/*
** Auto-fuses the CPU based on ROM contents and boot priority. The bootpri
** flag requests prioritizing the bootloader when set TRUE, otherwise game is
** prioritized (used when both a game and a bootloader appears to be present
** in the ROM). This should be called before reset unless the CPU state is
** already loaded (which includes fuse bits).
*/
void  cu_avr_autofuse(boole bootpri)
{
 boole hasgame;
 boole hasboot;
 auint i;

 /* Default fuse settings are according to Uzebox. Only the high fuse's
 ** BOOTRST and BOOTSZ change emulation; the rest read back as set. */

 cpu_state.fuse[0] = 0xD7U; /* CLKSEL = 0111; SUT = 01; CKOUT = 1; CKDIV = 1 */
 cpu_state.fuse[1] = 0xD2U; /* BOOTRST = 0; BOOTSZ = 01; EESAVE = 0; WDTON = 1; SPIEN = 0; JTAGEN = 1; OCDEN = 1 */
 cpu_state.fuse[2] = 0xFFU; /* BODLEVEL = 111 */
 cpu_state.fuse[3] = 0x00U; /* Lock bits 0xFF (inverted): unlocked */

 /* Determine boot fuses according to the contents of the ROM and the boot
 ** prioritization parameter. The boot loader is used when it exists and it
 ** is prioritized or when it looks like there is no game in the Code ROM. */

 /* Both all-zero and erased (0xFFFF) reset words are treated as blank.
 ** CUzeBox historically used zero-filled ROM staging, while actual AVR flash
 ** is erased to 0xFF. Supporting both avoids falsely selecting an empty boot
 ** section when a loader path starts from erased flash. */
 hasgame = !(((cpu_state.crom[                    0U] == 0x00U) &&
              (cpu_state.crom[                    1U] == 0x00U)) ||
             ((cpu_state.crom[                    0U] == 0xFFU) &&
              (cpu_state.crom[                    1U] == 0xFFU)));
 hasboot = !(((cpu_state.crom[(VBASE_BOOT * 2U) + 0U] == 0x00U) &&
              (cpu_state.crom[(VBASE_BOOT * 2U) + 1U] == 0x00U)) ||
             ((cpu_state.crom[(VBASE_BOOT * 2U) + 0U] == 0xFFU) &&
              (cpu_state.crom[(VBASE_BOOT * 2U) + 1U] == 0xFFU)));
 if ( (!(hasboot && bootpri)) &&
      (hasgame) ){ cpu_state.fuse[1] |= 0x01U; } /* Turn off bootloader */

 /* Keep the automatic values for a byte the user returns to automatic, then
 ** apply the user's (a user high fuse also decides BOOTRST). */
 for (i = 0U; i < 4U; i++){
  fuse_auto[i] = (i == 3U) ? (uint8)(~cpu_state.fuse[i]) : cpu_state.fuse[i];
  if ((fuse_user_mask & (1U << i)) != 0U){
   cpu_state.fuse[i] = (i == 3U) ? (uint8)(~fuse_user[i]) : fuse_user[i];
  }
 }
 cu_avr_fuse_derive();
}



/*
** Resets the CPU as if it was power-cycled. It properly initializes
** everything from the state as if cu_avr_crom_update() and cu_avr_io_update()
** was called.
*/
void  cu_avr_reset(void)
{
 cu_avr_note_reset(CU_AVR_RESET_POWER_ON, cpu_state.pc, cpu_state.cycle);
#ifdef ENABLE_DEBUGGER
 diagnostics_machine_changed();
#endif
 cu_avr_cancel_execution_hook();
 auint i;

 for (i = 0U; i < 4096U; i++){
  access_mem[i] = 0U;
 }

 for (i = 0U; i < 256U; i++){
  access_io[i] = 0U;
 }

 for (i = 0U; i < 271U; i++){
  video_frame.pulse[i].rise = CU_NOSYNC;
  video_frame.pulse[i].fall = CU_NOSYNC;
 }

 for (i = 0U; i < 4U; i++){
  audio_samples[i] = 0x80U;
 }

 cpu_state.cycle    = 0U;
 avr_uart_brk_low   = 0U;
 avr_uart_brk_start = 0U;
 video_pulsectr     = 0U;
 video_pedge        = cpu_state.cycle;
 video_prise        = cpu_state.cycle;
 video_rowflag      = FALSE;
 video_interlace_reset(&video_fields);
 video_tv_reset();
 video_cycle        = 0U;
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 video_beam_line_start_cycle = cpu_state.cycle;
 video_beam_pulse            = 0U;
 video_beam_prev_pulse       = 0U;
 video_beam_prev_line_cycles = 0U;
#if defined(ENABLE_BEAM_CAPTURE)
 video_beam_capture_on       = FALSE;
#endif
#endif
 audio_rp           = 0U;
 audio_wp           = 0U;
 cycle_next_event   = WRAP32(cpu_state.cycle + 1U);
 timer1_base        = cpu_state.cycle;
 timer1_compare_blocked = FALSE;
#if FLAG_AVR_TIMER1_CLOCK
 memset(&timer1_clock, 0, sizeof(timer1_clock));
 timer1_clock.cycle = (uint32_t)cpu_state.cycle;
#endif
#if FLAG_AVR_GPIO
 memset(gpio_drive_mask, 0, sizeof(gpio_drive_mask));
 memset(gpio_drive_value, 0, sizeof(gpio_drive_value));
 gpio_pixels = 0U;
#endif
 event_it           = TRUE;
 event_it_enter     = FALSE;
 wd_last            = cpu_state.cycle;
 wd_last_pc         = 0U;

 wd_interval_min[0] = WD_INTERVAL_MAX;
 wd_interval_min[1] = 0U;
 wd_interval_beg[0] = 0U;
 wd_interval_beg[1] = 0U;
 wd_interval_end[0] = 0U;
 wd_interval_end[1] = 0U;

 if (!pflags_done){
  cu_avrfg_fill(&cpu_pflags[0]);
  pflags_done = TRUE;
 }

 cu_avr_crom_update(0U, 65536U);

#ifdef ENABLE_DEBUGGER
 memset(&watchpoint_hit, 0, sizeof(watchpoint_hit));
 temp_break_active = FALSE;
 temp_break_addr = 0U;
 debug_step_remaining = 0U;
 debug_event_break = FALSE;
 cu_debug_source_step_clear();
#ifdef ENABLE_MEMORY_TRACE
 memory_trace_on = FALSE;
 memory_trace_seq = 0U;
 memory_trace_count = 0U;
#endif
#ifdef ENABLE_AUDIO_TRACE
 audio_trace_on = FALSE;
 audio_trace_seq = 0U;
 audio_trace_count_ = 0U;
 audio_break_mode_ = CU_AVR_AUDIO_BREAK_OFF;
 audio_break_low_ = 0U;
 audio_break_high_ = 255U;
 audio_break_hit_valid = FALSE;
 audio_event_total_ = 0ULL;
 audio_rail_low_total_ = 0ULL;
 audio_rail_high_total_ = 0ULL;
 audio_peak_distance_ = 0U;
 cu_avr_audio_debug_refresh();
#endif
 cu_avr_debug_mem_refresh();
 cu_debug_timing_reset();
#if defined(ENABLE_API_SERVER)
 cu_uart_debug_logic_capture_set(FALSE,FALSE);
#endif
#endif

 cu_avr_reset_wd();
 if (ram_init_mode == CU_AVR_RAM_INIT_ZERO){
  memset(cpu_state.sram, 0, sizeof(cpu_state.sram));
 }else if (ram_init_mode == CU_AVR_RAM_INIT_RANDOM){
  /* Real SRAM powers up with arbitrary contents. A fixed seed reproduces the
  ** same contents on every reset; without one each reset reports its seed. */
  uint32 rng;
  if (ram_init_seed != 0U){ rng = ram_init_seed; }
  else{ rng = (uint32)time(NULL) ^ (0x9E3779B9U * ++ram_init_counter); if (rng == 0U){ rng = 1U; } }
  ram_init_last_seed = rng;
  for (i = 0U; i < sizeof(cpu_state.sram); i++){ cpu_state.sram[i] = (uint8)(cu_avr_xorshift(&rng) >> 24); }
 }
 cu_ctr_reset();
 cu_spi_reset(cpu_state.cycle);
 cu_esp_reset_pin(0U, 0U);
 cu_esp_reset_pin(1U, 0U); /* ESP_RESET board pull-up releases reset on Hi-Z DDRD=0 */
 if (hex_hint_hook) hex_hint_hook(0xFFU, 0U);
 cpu_state.crom_mod = FALSE; /* Initial code ROM state: not modified. */
}



/*
** Run emulation. Returns according to the return values defined in cu_types
** (emulating up to about 2050 cycles).
*/
static boole (*execution_hook)(auint pc);
void cu_avr_set_execution_hook(boole (*hook)(auint pc)) { execution_hook=hook; }
void cu_avr_cancel_execution_hook(void) { if(execution_hook) execution_hook(0xffffffffU); execution_hook=NULL; }

auint cu_avr_run(void)
{
 auint ret = 0U;
 auint i;

 video_rowflag = FALSE;

 while (video_cycle < VIDEO_CY_MAX){ /* Also signals proper row end */
  /* The GDB stub's breakpoints, steps and halts: one test while no client is
  ** attached. It stops the same way the debugger below does, mid-scanline. */
  if (CU_GDB_EXEC_HOOK(cpu_state.pc)){ return CU_BREAK; }
#ifdef ENABLE_DEBUGGER
  auint curpc = cpu_state.pc & 0x7FFFU;
  if (temp_break_active && (curpc == temp_break_addr)){
   /*
   ** Temporary execute breakpoints are debugger navigation helpers only.
   ** They should stop exactly once and must not pollute the user's normal
   ** persistent breakpoint list, so they are auto-cleared on hit.
   */
   temp_break_active = FALSE;
   temp_break_addr = 0U;
   ret |= CU_BREAK;
   break;
  }
  if (!(cu_debug_source_step_active && cu_debug_source_step_first) && cu_avr_breakpoint_get(curpc)){
   ret |= CU_BREAK;
   break;
  }
#endif
#ifdef ENABLE_DEBUGGER
  if (execution_hook && execution_hook(curpc)){ ret |= CU_BREAK; break; }
  {
   auint profile_pc = cpu_state.pc & 0x7FFFU;
   auint profile_cycle = cpu_state.cycle;
   auint source_op = cu_debug_source_step_active ? (cpu_code[profile_pc] & 0x7FU) : 0U;
   /* AVR-GCC uses RCALL .+0 to reserve two stack bytes, without entering
   ** another function. Its matching POPs must not strand source Step Over. */
   if (source_op == 0x41U && ((cpu_code[profile_pc] >> 16) & 0xFFFFU) == 0U){ source_op = 0U; }
   debug_instruction_pc=profile_pc;
   DIAG_CALL(diagnostics_instruction(profile_pc));
   cu_avr_exec();       /* Note: This inlines as only this single call exists */
   if(diagnostics_gate && diagnostics_pending()){ ret |= CU_BREAK; break; }
   if (cu_debug_source_step_active && cu_debug_source_step_tick(cpu_state.pc & 0x7FFFU, source_op)){
    ret |= CU_BREAK;
   }
   if (profiler_enabled){
    profiler_hits[profile_pc]++;
    profiler_cycles[profile_pc] += (uint32)(WRAP32(cpu_state.cycle - profile_cycle));
   }
#ifdef ENABLE_API_SERVER
   if (cu_debug_timing_instruction_gate){
    auint timing_cycles = WRAP32(cpu_state.cycle - profile_cycle);
    auint timing_end_cycle = VIDEO_BEAM_CYCLE_NOW();
    auint timing_start_row = video_beam_pulse;
    auint timing_start_cycle;
    if (timing_cycles > timing_end_cycle){
     auint crossed = timing_cycles - timing_end_cycle;
     timing_start_row = video_beam_prev_pulse;
     timing_start_cycle = (video_beam_prev_line_cycles > crossed) ? (video_beam_prev_line_cycles - crossed) : 0U;
    }else{
     timing_start_cycle = timing_end_cycle - timing_cycles;
    }
    if (cu_debug_timing_after_instruction(timing_start_row, timing_start_cycle, video_beam_pulse, timing_end_cycle, profile_pc, timing_cycles, cpu_state.cycle)){
     cu_debug_source_step_clear();
     ret |= CU_BREAK;
     break;
    }
   }
#endif
  }
#else
  cu_avr_exec();       /* Note: This inlines as only this single call exists */
#endif
#ifdef ENABLE_DEBUGGER
  if (debug_event_break){
   cu_debug_source_step_clear();
   debug_event_break = FALSE;
   ret |= CU_BREAK;
   break;
  }
  if (ret & CU_BREAK){ break; }
  if (debug_step_remaining != 0U){
   debug_step_remaining --;
   if (debug_step_remaining == 0U){
    ret |= CU_BREAK;
    break;
   }
  }
#endif
 }
#ifdef ENABLE_DEBUGGER
 if ((ret & CU_BREAK) && cu_debug_source_step_active){ cu_debug_source_step_clear(); }
 /* Normal emulation only returns here after the row rollover sentinel has
 ** been reached. Debugger breaks may intentionally stop mid-scanline; in
 ** that case preserving video_cycle lets resume/step continue from the exact
 ** beam position instead of unsigned-underflowing the renderer counter. */
 if (video_cycle >= VIDEO_CY_MAX){ video_cycle -= VIDEO_CY_MAX; }
#else
 video_cycle -= VIDEO_CY_MAX; /* Next line pixels */
#endif

 if (video_rowflag){

  ret |= CU_GET_ROW;

  audio_rp = (audio_rp + 1U) & 0x3U;
  if (audio_rp == audio_wp){ audio_rp = (audio_rp - 1U) & 0x3U; }
  video_row.sample = audio_samples[audio_rp];

  /* In 525i interlace, the 254-HSync (parity 1) field starts its first HSync
  ** half a line earlier after VSync (6.0H vs 6.5H on parity 0), so its pulse
  ** counter runs one ahead of parity 0 for the same physical CRT vertical
  ** height. Shift parity 1 active rows back by one pulse so (pno, parity 0)
  ** and (pno, parity 1) weave at their true +0.5H CRT spacing. */
  if (video_interlace_enabled && video_fields.active &&
      (video_fields.current != 0U) &&
      (video_pulsectr > 0U) && (video_pulsectr < 252U)){
   video_row.pno = video_pulsectr - 1U;
  }else{
   video_row.pno = video_pulsectr;
  }

  if (video_pulsectr == 270U){ /* Frame completed, can return it */

   ret |= CU_GET_FRAME;

   if (wd_interval_min[0] < WD_INTERVAL_MAX){ /* Latch WDR interval debug counter */
    wd_interval_min[1] = wd_interval_min[0];
    wd_interval_end[1] = wd_interval_end[0];
    wd_interval_beg[1] = wd_interval_beg[0];
   }
   wd_interval_min[0] = WD_INTERVAL_MAX; /* Clear for next frame */
   wd_interval_beg[0] = 0U;
   wd_interval_end[0] = 0U;

  }else if (video_pulsectr == 0U){

   for (i = 1U; i < 271U; i++){ /* Clear sync info for next frame (pulse 0 is already produced here) */
    video_frame.pulse[i].rise = CU_NOSYNC;
    video_frame.pulse[i].fall = CU_NOSYNC;
   }

  }

 }else if ((ret & CU_BREAK) == 0U){

  ret |= CU_GET_ROW;
  ret |= CU_SYNCERR;

 }

 return ret;
}



/*
** Clears all debugger breakpoints.
*/
void cu_avr_breakpoints_clear(void)
{
#ifdef ENABLE_DEBUGGER
 memset(&breakpoint_map[0], 0, sizeof(breakpoint_map));
#endif
}


/*
** Sets or clears a debugger breakpoint at the specified program word address.
*/
void cu_avr_breakpoint_set(auint word_addr, boole enable)
{
#ifdef ENABLE_DEBUGGER
 auint idx = word_addr & 0x7FFFU;
 auint bit = 1U << (idx & 0x7U);
 if (enable){
  breakpoint_map[idx >> 3] |= bit;
 }else{
  breakpoint_map[idx >> 3] &= (auint)(~bit) & 0xFFU;
 }
#else
 (void)word_addr;
 (void)enable;
#endif
}


/*
** Returns whether a debugger breakpoint is set at the specified program word
** address.
*/
boole cu_avr_breakpoint_get(auint word_addr)
{
#ifdef ENABLE_DEBUGGER
 auint idx = word_addr & 0x7FFFU;
 return ((breakpoint_map[idx >> 3] & (1U << (idx & 0x7U))) != 0U);
#else
 (void)word_addr;
 return FALSE;
#endif
}


/*
** Finds the next debugger breakpoint at or after the specified program word
** address.
*/
boole cu_avr_breakpoint_next(auint start_word_addr, auint* out_word_addr)
{
#ifdef ENABLE_DEBUGGER
 auint idx;
 for (idx = (start_word_addr & 0x7FFFU); idx < 32768U; idx++){
  if (cu_avr_breakpoint_get(idx)){
   if (out_word_addr != NULL){ *out_word_addr = idx; }
   return TRUE;
  }
 }
#else
 (void)start_word_addr;
 (void)out_word_addr;
#endif
 return FALSE;
}


void cu_avr_temp_break_set(auint word_addr, boole enable)
{
#ifdef ENABLE_DEBUGGER
 temp_break_active = enable;
 temp_break_addr = (uint16)(word_addr & 0x7FFFU);
#else
 (void)word_addr;
 (void)enable;
#endif
}

void cu_avr_temp_break_clear(void)
{
#ifdef ENABLE_DEBUGGER
 temp_break_active = FALSE;
 temp_break_addr = 0U;
#endif
}

boole cu_avr_temp_break_get(auint* out_word_addr)
{
#ifdef ENABLE_DEBUGGER
 if (out_word_addr != NULL){ *out_word_addr = temp_break_addr; }
 return temp_break_active;
#else
 if (out_word_addr != NULL){ *out_word_addr = 0U; }
 return FALSE;
#endif
}

void cu_avr_debug_step_instructions(auint count)
{
#ifdef ENABLE_DEBUGGER
 debug_step_remaining = count;
#else
 (void)count;
#endif
}

void cu_avr_debug_step_clear(void)
{
#ifdef ENABLE_DEBUGGER
 debug_step_remaining = 0U;
#endif
}

boole cu_avr_debug_step_active(void)
{
#ifdef ENABLE_DEBUGGER
 return (debug_step_remaining != 0U);
#else
 return FALSE;
#endif
}

#ifdef ENABLE_DEBUGGER
void cu_avr_debug_request_break(void)
{
 debug_event_break = TRUE;
}
#endif

void cu_avr_audio_trace_enable(boole enable)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 audio_trace_on = enable ? TRUE : FALSE;
 cu_avr_audio_debug_refresh();
#else
 (void)enable;
#endif
}

boole cu_avr_audio_trace_built(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return TRUE;
#else
 return FALSE;
#endif
}

boole cu_avr_audio_trace_enabled(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_trace_on;
#else
 return FALSE;
#endif
}

void cu_avr_audio_trace_clear(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 audio_trace_seq = 0U;
 audio_trace_count_ = 0U;
 audio_event_total_ = 0ULL;
 audio_rail_low_total_ = 0ULL;
 audio_rail_high_total_ = 0ULL;
 audio_peak_distance_ = 0U;
 audio_break_hit_valid = FALSE;
#endif
}

auint cu_avr_audio_trace_count(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_trace_count_;
#else
 return 0U;
#endif
}

uint32 cu_avr_audio_trace_first_seq(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_trace_seq - (uint32)audio_trace_count_;
#else
 return 0U;
#endif
}

boole cu_avr_audio_trace_get(uint32 seq, cu_avr_audio_event_t* out)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 uint32 first = cu_avr_audio_trace_first_seq();
 if ((seq < first) || (seq >= audio_trace_seq)){ return FALSE; }
 if (out != NULL){ *out = audio_trace_buf[seq % CU_AVR_AUDIO_TRACE_CAP]; }
 return TRUE;
#else
 (void)seq; (void)out; return FALSE;
#endif
}

void cu_avr_audio_break_set(auint mode, auint low, auint high)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 if (mode > CU_AVR_AUDIO_BREAK_OUTSIDE){ mode = CU_AVR_AUDIO_BREAK_OFF; }
 if (low > 255U){ low = 255U; }
 if (high > 255U){ high = 255U; }
 if (low > high){ auint t = low; low = high; high = t; }
 audio_break_mode_ = mode;
 audio_break_low_ = (uint8)low;
 audio_break_high_ = (uint8)high;
 audio_break_hit_valid = FALSE;
 cu_avr_audio_debug_refresh();
#else
 (void)mode; (void)low; (void)high;
#endif
}

auint cu_avr_audio_break_mode(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_break_mode_;
#else
 return CU_AVR_AUDIO_BREAK_OFF;
#endif
}

auint cu_avr_audio_break_low(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_break_low_;
#else
 return 0U;
#endif
}

auint cu_avr_audio_break_high(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_break_high_;
#else
 return 255U;
#endif
}

boole cu_avr_audio_break_hit(boole clear, cu_avr_audio_event_t* out)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 boole ret = audio_break_hit_valid;
 if (ret && out != NULL){ *out = audio_break_hit_event; }
 if (clear){ audio_break_hit_valid = FALSE; }
 return ret;
#else
 (void)clear; (void)out; return FALSE;
#endif
}

uint64_t cu_avr_audio_event_total(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_event_total_;
#else
 return 0ULL;
#endif
}
uint64_t cu_avr_audio_rail_low_total(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_rail_low_total_;
#else
 return 0ULL;
#endif
}
uint64_t cu_avr_audio_rail_high_total(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_rail_high_total_;
#else
 return 0ULL;
#endif
}
auint cu_avr_audio_peak_distance(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_AUDIO_TRACE)
 return audio_peak_distance_;
#else
 return 0U;
#endif
}

void cu_avr_memory_trace_enable(boole enable)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 memory_trace_on = enable ? TRUE : FALSE;
 cu_avr_debug_mem_refresh();
#else
 (void)enable;
#endif
}

boole cu_avr_memory_trace_built(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 return TRUE;
#else
 return FALSE;
#endif
}

boole cu_avr_memory_trace_enabled(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 return memory_trace_on;
#else
 return FALSE;
#endif
}

void cu_avr_memory_trace_clear(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 memory_trace_seq = 0U;
 memory_trace_count = 0U;
#endif
}

auint cu_avr_memory_trace_count(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 return memory_trace_count;
#else
 return 0U;
#endif
}

uint32 cu_avr_memory_trace_first_seq(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 return memory_trace_seq - (uint32)memory_trace_count;
#else
 return 0U;
#endif
}

boole cu_avr_memory_trace_get(uint32 seq, cu_avr_memtrace_event_t* out)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_MEMORY_TRACE)
 uint32 first = cu_avr_memory_trace_first_seq();
 if ((seq < first) || (seq >= memory_trace_seq)){ return FALSE; }
 if (out != NULL){ *out = memory_trace_buf[seq % CU_AVR_MEMTRACE_CAP]; }
 return TRUE;
#else
 (void)seq; (void)out;
 return FALSE;
#endif
}

void cu_avr_watchpoints_clear(void)
{
#ifdef ENABLE_DEBUGGER
 memset(&watchpoint_map[0], 0, sizeof(watchpoint_map));
 memset(&watch_value_enabled[0], 0, sizeof(watch_value_enabled));
 cu_avr_watchpoints_refresh();
 memset(&watchpoint_hit, 0, sizeof(watchpoint_hit));
#endif
}

void cu_avr_watchpoint_set(auint slot, boole enable, auint region, auint flags, auint start_addr, auint end_addr)
{
#ifdef ENABLE_DEBUGGER
 cu_avr_watchpoint_t* wp;
 if (slot >= CU_AVR_WATCH_SLOTS){ return; }
 wp = &watchpoint_map[slot];
 wp->enabled = enable ? 1U : 0U;
 if (!enable){ watch_value_enabled[slot] = FALSE; }
 wp->region = (uint8)(region & 0xFFU);
 wp->flags = (uint8)(flags & (CU_AVR_WATCH_READ | CU_AVR_WATCH_WRITE | CU_AVR_WATCH_OUTSIDE));
 wp->start_addr = (uint32)start_addr;
 wp->end_addr = (uint32)end_addr;
 if (wp->end_addr < wp->start_addr){
  uint32 tmp = wp->start_addr;
  wp->start_addr = wp->end_addr;
  wp->end_addr = tmp;
 }
 cu_avr_watchpoints_refresh();
#else
 (void)slot; (void)enable; (void)region; (void)flags; (void)start_addr; (void)end_addr;
#endif
}

void cu_avr_watchpoint_value(auint slot, boole enable, auint value)
{
#ifdef ENABLE_DEBUGGER
 if (slot >= CU_AVR_WATCH_SLOTS){ return; }
 watch_value_enabled[slot] = enable;
 watch_value[slot] = (uint8)(value & 0xFFU);
#else
 (void)slot; (void)enable; (void)value;
#endif
}

boole cu_avr_watchpoint_get_value(auint slot, auint* out_value)
{
#ifdef ENABLE_DEBUGGER
 if ((slot >= CU_AVR_WATCH_SLOTS) || !watch_value_enabled[slot]){ return FALSE; }
 if (out_value != NULL){ *out_value = watch_value[slot]; }
 return TRUE;
#else
 (void)slot; (void)out_value;
 return FALSE;
#endif
}

boole cu_avr_watchpoint_get(auint slot, boole* out_enable, auint* out_region, auint* out_flags, auint* out_start_addr, auint* out_end_addr)
{
#ifdef ENABLE_DEBUGGER
 cu_avr_watchpoint_t const* wp;
 if (slot >= CU_AVR_WATCH_SLOTS){ return FALSE; }
 wp = &watchpoint_map[slot];
 if (out_enable != NULL){ *out_enable = (wp->enabled != 0U); }
 if (out_region != NULL){ *out_region = wp->region; }
 if (out_flags != NULL){ *out_flags = wp->flags; }
 if (out_start_addr != NULL){ *out_start_addr = wp->start_addr; }
 if (out_end_addr != NULL){ *out_end_addr = wp->end_addr; }
 return (wp->enabled != 0U);
#else
 (void)slot;
 if (out_enable != NULL){ *out_enable = FALSE; }
 if (out_region != NULL){ *out_region = 0U; }
 if (out_flags != NULL){ *out_flags = 0U; }
 if (out_start_addr != NULL){ *out_start_addr = 0U; }
 if (out_end_addr != NULL){ *out_end_addr = 0U; }
 return FALSE;
#endif
}

boole cu_avr_watchpoint_next(auint start_slot, auint* out_slot)
{
#ifdef ENABLE_DEBUGGER
 auint idx;
 for (idx = start_slot; idx < CU_AVR_WATCH_SLOTS; idx++){
  if (watchpoint_map[idx].enabled != 0U){
   if (out_slot != NULL){ *out_slot = idx; }
   return TRUE;
  }
 }
#else
 (void)start_slot;
#endif
 if (out_slot != NULL){ *out_slot = 0U; }
 return FALSE;
}

boole cu_avr_watchpoint_get_last(boole clear, auint* out_slot, auint* out_region, auint* out_flags, auint* out_addr, auint* out_value, auint* out_pc)
{
#ifdef ENABLE_DEBUGGER
 boole ret = watchpoint_hit.valid;
 if (out_slot != NULL){ *out_slot = watchpoint_hit.slot; }
 if (out_region != NULL){ *out_region = watchpoint_hit.region; }
 if (out_flags != NULL){ *out_flags = watchpoint_hit.flags; }
 if (out_addr != NULL){ *out_addr = watchpoint_hit.addr; }
 if (out_value != NULL){ *out_value = watchpoint_hit.value; }
 if (out_pc != NULL){ *out_pc = watchpoint_hit.pc; }
 if (clear){ memset(&watchpoint_hit, 0, sizeof(watchpoint_hit)); }
 return ret;
#else
 (void)clear;
 if (out_slot != NULL){ *out_slot = 0U; }
 if (out_region != NULL){ *out_region = 0U; }
 if (out_flags != NULL){ *out_flags = 0U; }
 if (out_addr != NULL){ *out_addr = 0U; }
 if (out_value != NULL){ *out_value = 0U; }
 if (out_pc != NULL){ *out_pc = 0U; }
 return FALSE;
#endif
}


/*
** Returns emulator's cycle counter. It may be used to time emulation when it
** doesn't generate proper video signal. This is the cycle member of the CPU
** state (32 bits wrapping).
*/
auint cu_avr_getcycle(void)
{
 return cpu_state.cycle;
}

auint cu_avr_get_video_cycle(void)
{
 return video_cycle;
}

auint cu_avr_get_video_pulse(void)
{
 return video_pulsectr;
}

auint cu_avr_get_video_beam_cycle(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 return VIDEO_BEAM_CYCLE_NOW();
#else
 return video_cycle;
#endif
}

auint cu_avr_get_video_beam_pulse(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER)
 return video_beam_pulse;
#else
 return video_pulsectr;
#endif
}

uint8 const* cu_avr_get_video_beam_pixels(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER) && defined(ENABLE_BEAM_CAPTURE)
 return &video_beam_pixels[0];
#else
 return &(video_row.pixels[0]);
#endif
}

void cu_avr_video_beam_capture_enable(boole enable)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER) && defined(ENABLE_BEAM_CAPTURE)
 video_beam_capture_on = enable ? TRUE : FALSE;
 if (video_beam_capture_on){
  memset(video_beam_pixels, 0, sizeof(video_beam_pixels));
  video_beam_pulse = video_pulsectr;
 }
#else
 (void)enable;
#endif
}

boole cu_avr_video_beam_capture_built(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER) && defined(ENABLE_BEAM_CAPTURE)
 return TRUE;
#else
 return FALSE;
#endif
}

boole cu_avr_video_beam_capture_enabled(void)
{
#if defined(ENABLE_DEBUGGER) && defined(ENABLE_API_SERVER) && defined(ENABLE_BEAM_CAPTURE)
 return video_beam_capture_on;
#else
 return FALSE;
#endif
}

#ifdef ENABLE_DEBUGGER
void cu_avr_profiler_enable(boole enable)
{
 profiler_enabled = enable;
}

boole cu_avr_profiler_enabled(void)
{
 return profiler_enabled;
}

void cu_avr_profiler_reset(void)
{
 memset(profiler_hits, 0, sizeof(profiler_hits));
 memset(profiler_cycles, 0, sizeof(profiler_cycles));
}

boole cu_avr_profiler_get(auint word_addr, uint32* out_hits, uint64_t* out_cycles)
{
 if (word_addr >= 32768U){ return FALSE; }
 if (out_hits != NULL){ *out_hits = profiler_hits[word_addr]; }
 if (out_cycles != NULL){ *out_cycles = profiler_cycles[word_addr]; }
 return TRUE;
}
#endif



/*
** Return current row. Note that continuing emulation will modify the returned
** structure's contents.
*/
cu_row_t const* cu_avr_get_row(void)
{
 return &video_row;
}



/*
** Return frame info. Note that continuing emulation will modify the returned
** structure's contents.
*/
cu_frameinfo_t const* cu_avr_get_frameinfo(void)
{
 return &video_frame;
}


/*
** Returns memory access info block. It can be written (with zeros) to clear
** flags which are only set by the emulator. Note that the highest 256 bytes
** of the RAM come first here! (so address 0x0100 corresponds to AVR address
** 0x0100)
*/
uint8* cu_avr_get_meminfo(void)
{
 return &access_mem[0];
}


/*
** Returns I/O register access info block. It can be written (with zeros) to
** clear flags which are only set by the emulator.
*/
uint8* cu_avr_get_ioinfo(void)
{
 return &access_io[0];
}


/*
** Returns whether the EEPROM changed since the last clear of this indicator.
** Calling cu_avr_io_update() clears this indicator (as well as resetting by
** cu_avr_reset()). Passing TRUE also clears it. This can be used to save
** EEPROM state to persistent storage when it changes.
*/
boole cu_avr_eeprom_ischanged(boole clear)
{
 boole ret = eeprom_changed;
 if (clear){ eeprom_changed = FALSE; }
 return ret;
}


/*
** Returns whether the Code ROM changed since the last clear of this
** indicator. Calling cu_avr_io_update() clears this indicator (as well as
** resetting by cu_avr_reset()). Passing TRUE also clears it. This can be used
** to save Code ROM state to persistent storage when it changes.
*/
boole cu_avr_flash_active(boole clear)
{
 boole active = flash_activity || cpu_state.spm_prge;
 if (clear){ flash_activity = FALSE; }
 return active;
}

boole cu_avr_crom_ischanged(boole clear)
{
 boole ret = crom_changed;
 if (clear){ crom_changed = FALSE; }
 return ret;
}



/*
** Returns whether the Code ROM was modified since reset. This can be used to
** determine if it is necessary to include the Code ROM in a save state.
** Internal Code ROM writes and the cu_avr_crom_update() function can set it.
*/
boole cu_avr_crom_ismod(void)
{
 return cpu_state.crom_mod;
}



/*
** Returns AVR CPU state structure. It may be written, the Code ROM must be
** recompiled (by cu_avr_crom_update()) if anything in that area was updated
** or freshly written.
*/
cu_state_cpu_t* cu_avr_get_state(void)
{
#if FLAG_AVR_TIMER1_CLOCK
 auint t0=timer1_value();
#else
 auint t0 = WRAP32(cpu_state.cycle - timer1_base); /* Current TCNT1 value */
#endif

 cpu_state.iors[CU_IO_TCNT1H] = (t0 >> 8) & 0xFFU;
 cpu_state.iors[CU_IO_TCNT1L] = (t0     ) & 0xFFU;
 cu_avr_timer2_sync(); /* TCNT2 and TOV2 as they are now */

 return &cpu_state;
}



/*
** Updates a section of the Code ROM. This must be called after writing into
** the Code ROM so the emulator recompiles the affected instructions. The
** "base" and "len" parameters specify the range to update in bytes.
*/
void  cu_avr_crom_update(auint base, auint len)
{
 auint wbase = base >> 1;
 auint wlen  = (len + (base & 1U) + 1U) >> 1;
 auint i;

 if (wbase > 0x7FFFU){ wbase = 0x7FFFU; }
 if ((wbase + wlen) > 0x8000U){ wlen = 0x8000U - wbase; }

 /* A changed word can be the operand of the preceding two-word instruction.
 ** Include that word, including the flash wrap used by the decoder. */
 if ((wlen != 0U) && (wlen < 0x8000U)){
  wbase = (wbase - 1U) & 0x7FFFU;
  wlen ++;
 }
 for (i = 0U; i < wlen; i++){
  auint word = (wbase + i) & 0x7FFFU;
  cpu_code[word] = cu_avrc_compile(
      ((auint)(cpu_state.crom[((word << 1) + 0U) & 0xFFFFU])     ) |
      ((auint)(cpu_state.crom[((word << 1) + 1U) & 0xFFFFU]) << 8),
      ((auint)(cpu_state.crom[((word << 1) + 2U) & 0xFFFFU])     ) |
      ((auint)(cpu_state.crom[((word << 1) + 3U) & 0xFFFFU]) << 8) );
 }

 cpu_state.crom_mod = TRUE;
 crom_changed = TRUE;
}



/*
** Updates the I/O area. If any change is performed in the I/O register
** contents (iors, 0x20 - 0xFF), this have to be called to update internal
** emulator state over it. It also updates state related to additional
** variables in the structure (such as the watchdog timer).
*/
void  cu_avr_io_update(void)
{
 auint t0;

 video_interlace_reset(&video_fields);
 /* Presentation reacquires after state restore; it is not machine state. */
 video_tv_reset();

 eeprom_changed = FALSE;
 crom_changed   = FALSE;
 flash_activity = FALSE;
 speed_requested = FALSE;
 audio_native_rate = 1U;
 audio_native_count = audio_native_phase = 0U;
 audio_native_cycle = cpu_state.cycle;
 audio_native_value = 0x80U;

 t0    = (cpu_state.iors[CU_IO_TCNT1H] << 8) |
         (cpu_state.iors[CU_IO_TCNT1L]     );
 timer1_base = WRAP32(cpu_state.cycle - t0);
 timer1_compare_blocked = FALSE;
#if FLAG_AVR_TIMER1_CLOCK
 timer1_clock.count = (uint16_t)t0;
 timer1_clock.cycle = (uint32_t)cpu_state.cycle;
 timer1_clock.phase_origin = (uint32_t)cpu_state.cycle;
 timer1_clock.source = (uint8)(cpu_state.iors[CU_IO_TCCR1B] & 7U);
 timer1_clock.held = ((cpu_state.iors[CU_IO_GTCCR] & 0x81U) == 0x81U);
#endif
#if FLAG_AVR_GPIO
 gpio_pixels = cpu_state.iors[CU_IO_PORTC] & cpu_state.iors[CU_IO_DDRC];
#endif
 timer2_base  = cpu_state.cycle; /* Timer2 goes on from TCNT2 */
 timer2_tick0 = cpu_state.iors[CU_IO_TCNT2];
 timer2_ovf   = 0U;
 uart_baud_origin = cpu_state.cycle;

 cycle_next_event = WRAP32(cpu_state.cycle + 1U); /* Request HW processing */
 event_it         = TRUE; /* Request interrupt processing */

 /* Between frames crom[] is real flash; a restored state's open fuse or
 ** signature window is put back in when emulation resumes. */
 cu_avr_flash_rd_restore();
 flash_rd_pending = cu_avr_flash_rd_open();
 cu_avr_fuse_derive();
}



/*
** Fuse, lock bit and SPM options from the CLI, config or debugger API.
** Index 0: low fuse, 1: high fuse, 2: extended fuse, 3: lock bits. A
** negative value returns the byte to automatic. The value applies at once;
** BOOTRST moves the reset vector at the next reset. A byte returned to
** automatic takes the value the last cu_avr_autofuse() chose for it (the
** high fuse with the BOOTRST picked for the ROM); one already automatic is
** left as it is, keeping SPM-programmed lock bits.
*/
void  cu_avr_fuse_set_user(auint index, int value)
{
 uint8 v;

 if (index > 3U){ return; }
 if (value < 0){
  if ((fuse_user_mask & (1U << index)) == 0U){ return; } /* Already automatic */
  fuse_user_mask &= ~(1U << index);
  v = fuse_auto[index];
 }else{
  fuse_user_mask |= (1U << index);
  fuse_user[index] = (uint8)(value & 0xFF);
  v = fuse_user[index];
 }
 cpu_state.fuse[index] = (index == 3U) ? (uint8)(~v) : v;
 cu_avr_fuse_derive();
}

boole cu_avr_fuse_get_user(auint index, auint* value)
{
 if ((index > 3U) || ((fuse_user_mask & (1U << index)) == 0U)){ return FALSE; }
 if (value != NULL){ *value = fuse_user[index]; }
 return TRUE;
}

/* Current fuse byte; index 3 gives the lock bits (not inverted) */
auint cu_avr_fuse_get(auint index)
{
 if (index > 3U){ return 0xFFU; }
 if (index == 3U){ return (auint)((uint8)(~cpu_state.fuse[3])); }
 return cpu_state.fuse[index];
}

/* Sets all four bytes as returned by cu_avr_fuse_get() (netplay start) */
void  cu_avr_fuse_set_all(uint8 const* bytes)
{
 cpu_state.fuse[0] = bytes[0];
 cpu_state.fuse[1] = bytes[1];
 cpu_state.fuse[2] = bytes[2];
 cpu_state.fuse[3] = (uint8)(~bytes[3]);
 cu_avr_fuse_derive();
}

/* Reset vector (word address) for the current fuses */
auint cu_avr_reset_vector(void)
{
 cu_avr_fuse_derive();
 return (((cpu_state.fuse[1] & 1U) ^ 1U) * boot_start) + VECT_RESET;
}

/* Boot section start (word address) for the current fuses */
auint cu_avr_boot_start(void)
{
 cu_avr_fuse_derive();
 return boot_start;
}

/* The main loop brackets each frame_run() with these, see "Fuses, lock bits
** and the signature row" above */
void  cu_avr_flash_rd_resume(void)
{
 if (flash_rd_pending){ cu_avr_flash_rd_enter(); }
}

void  cu_avr_flash_rd_suspend(void)
{
 if (flash_rd_active){ cu_avr_flash_rd_restore(); }
}

void  cu_avr_set_spm_boot_only(boole enable){ spm_boot_only = enable ? TRUE : FALSE; }
boole cu_avr_get_spm_boot_only(void){ return spm_boot_only; }

/* Auxiliary one-clock timer state, saved separately from the legacy CPU blob. */
boole cu_avr_timer1_compare_blocked(void){ return timer1_compare_blocked; }
void cu_avr_timer1_restore_compare_block(boole blocked)
{
 timer1_compare_blocked = blocked;
 cycle_next_event = WRAP32(cpu_state.cycle + 1U);
}

#if CU_HW_FEATURES
void cu_avr_hardware_state(uint32 *phase,uint32 *mask,uint32 *value)
{
 *phase=0U;*mask=0U;*value=0U;
#if FLAG_AVR_TIMER1_CLOCK
 *phase=((uint32)cpu_state.cycle-timer1_clock.phase_origin)&1023U;
#endif
#if FLAG_AVR_GPIO
 for(auint i=0;i<4U;i++){
  *mask|=(uint32)gpio_drive_mask[i]<<(i*8U);
  *value|=(uint32)gpio_drive_value[i]<<(i*8U);
 }
#endif
}
void cu_avr_hardware_restore(uint32 phase,uint32 mask,uint32 value)
{
#if FLAG_AVR_TIMER1_CLOCK
 timer1_clock.phase_origin=(uint32)cpu_state.cycle-(phase&1023U);
#else
 (void)phase;
#endif
#if FLAG_AVR_GPIO
 for(auint i=0;i<4U;i++){
  gpio_drive_mask[i]=(uint8)(mask>>(i*8U));gpio_drive_value[i]=(uint8)(value>>(i*8U));
 }
 gpio_pixels=cpu_state.iors[CU_IO_PORTC]&cpu_state.iors[CU_IO_DDRC];
#else
 (void)mask;(void)value;
#endif
 cycle_next_event = WRAP32(cpu_state.cycle + 1U);
}
#endif



/*
** Returns last measured interval between WDR calls. Returns begin and end
** (word) addresses of WDR instructions into beg and end.
*/
auint cu_avr_get_lastwdrinterval(auint* beg, auint* end)
{
 *beg = wd_interval_beg[1];
 *end = wd_interval_end[1];
 return wd_interval_min[1];
}

void cu_avr_watchpoint_timing(auint *cycle, auint *row, auint *beam)
{
#ifdef ENABLE_DEBUGGER
 *cycle=watchpoint_hit.cycle; *row=watchpoint_hit.row; *beam=watchpoint_hit.beam;
#else
 *cycle=*row=*beam=0;
#endif
}
