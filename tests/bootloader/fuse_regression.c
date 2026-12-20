/*
** Fuse, lock bit and signature row reads (SPMCSR BLBSET / SIGRD, then LPM),
** SPM lock bit programming, BOOTSZ and boot-section-only SPM, on both
** production decoders. Code ROM bytes 0..5 must always come back intact.
*/
#define SDL_MAIN_HANDLED
#undef main
#include "../../cu_vfat.h"
#define main fuse_emulator_main
#include "../../main.c"
#undef main
#include "../../cu_avr.c"

#define cu_avr_exec cu_avr_exec_table
#include "../../cu_avr_e.h"
#undef cu_avr_exec

#define CHECK(c, message) do { \
 if (!(c)){ fprintf(stderr, "FAIL: %s: %s (line %d)\n", decoder, message, __LINE__); return 1; } \
} while (0)

#define BOOT    0x7800U  /* Boot section with the default high fuse 0xD2 */
#define APP     0x0100U

static char const* decoder;
static void (*step)(void);
static uint8 const flash0[6] = {0x0CU, 0x94U, 0x3EU, 0x00U, 0x0CU, 0x94U}; /* jmp at 0 */

/* AVR instruction words */
static auint ldi(auint d, auint k){ return 0xE000U | ((k & 0xF0U) << 4) | ((d - 16U) << 4) | (k & 0x0FU); }
static auint out_spmcsr(auint r){ return 0xB800U | (0x37U & 0x30U) << 5 | (r << 4) | (0x37U & 0x0FU); }
#define LPM_R0     0x95C8U
#define LPM_R17_Z  0x9114U
#define LPM_R17_ZP 0x9115U
#define SPM        0x95E8U
#define NOP        0x0000U
#define MOV_R0_R16 0x2E00U
#define STS_R16    0x9300U  /* followed by the address word */

static void setup(void)
{
 memset(&cpu_state, 0, sizeof(cpu_state));
 memcpy(&cpu_state.crom[0], flash0, sizeof(flash0));
 cu_avr_autofuse(FALSE);
 cu_avr_reset();
 cpu_state.iors[CU_IO_SREG] = 0U;
 cycle_next_event = WRAP32(cpu_state.cycle + 10000U);
}

/* Loads a program at pc and runs it, then "idle" NOPs (8 let any SPM
** window expire) */
static void run_idle(auint pc, auint const* words, auint count, auint idle)
{
 auint i;
 auint end = pc + count + idle;
 for (i = 0U; i < count + idle; i++){
  auint w = (i < count) ? words[i] : NOP;
  cpu_state.crom[(pc + i) * 2U] = w & 0xFFU;
  cpu_state.crom[(pc + i) * 2U + 1U] = (w >> 8) & 0xFFU;
 }
 cu_avr_crom_update(pc * 2U, (count + idle) * 2U);
 cpu_state.pc = pc;
 while (cpu_state.pc != end){
  video_cycle = 0U;
  step();
 }
}

static void run(auint pc, auint const* words, auint count){ run_idle(pc, words, count, 8U); }

static boole flash_intact(void)
{
 return (memcmp(&cpu_state.crom[0], flash0, sizeof(flash0)) == 0) && !flash_rd_active;
}

/* LPM r17, Z after SPMCSR = mode, with "gap" NOPs in between */
static auint read_byte(auint pc, auint mode, auint z, auint gap, auint lpm)
{
 auint w[12];
 auint n = 0U;
 auint i;
 w[n++] = ldi(30U, z);
 w[n++] = ldi(31U, 0U);
 w[n++] = ldi(16U, mode);
 w[n++] = out_spmcsr(16U);
 for (i = 0U; i < gap; i++){ w[n++] = NOP; }
 w[n++] = lpm;
 cpu_state.iors[17] = 0x55U;
 cpu_state.iors[0] = 0x55U;
 run(pc, w, n);
 return (lpm == LPM_R0) ? cpu_state.iors[0] : cpu_state.iors[17];
}

static void spm_lock(auint pc, auint r0)
{
 auint w[] = { ldi(16U, r0), MOV_R0_R16, ldi(16U, 0x09U), out_spmcsr(16U), SPM };
 run(pc, w, sizeof(w) / sizeof(w[0]));
}

static int decoder_test(void)
{
 static auint const sig[6] = {0x1EU, SIG_CALIB, 0x96U, SIG_CALIB, 0x09U, SIG_CALIB};
 auint z;
 auint sbuf0;

 setup();
 CHECK(cpu_state.pc == 0U, "game at 0: automatic BOOTRST selects the application");
 CHECK(cu_avr_fuse_get(0U) == 0xD7U && cu_avr_fuse_get(1U) == 0xD3U &&
       cu_avr_fuse_get(2U) == 0xFFU && cu_avr_fuse_get(3U) == 0xFFU, "Uzebox default fuses, unlocked");

 /* BLBSET: Z = 0 low fuse, 1 lock bits, 2 extended fuse, 3 high fuse */
 CHECK(read_byte(BOOT, 0x09U, 0U, 0U, LPM_R17_Z) == 0xD7U, "low fuse");
 CHECK(flash_intact(), "flash restored after low fuse read");
 CHECK(read_byte(BOOT, 0x09U, 1U, 0U, LPM_R17_Z) == 0xFFU, "lock bits");
 CHECK(read_byte(BOOT, 0x09U, 2U, 0U, LPM_R17_Z) == 0xFFU, "extended fuse");
 CHECK(read_byte(BOOT, 0x09U, 3U, 0U, LPM_R17_Z) == 0xD3U, "high fuse");
 CHECK(read_byte(BOOT, 0x09U, 0U, 0U, LPM_R0) == 0xD7U, "LPM (r0 form)");
 CHECK(read_byte(BOOT, 0x09U, 3U, 0U, LPM_R17_ZP) == 0xD3U && cpu_state.iors[30] == 4U, "LPM Z+");
 CHECK(read_byte(APP, 0x09U, 3U, 0U, LPM_R17_Z) == 0xD3U, "fuses read from the application section");
 CHECK(flash_intact(), "flash restored after fuse reads");

 /* SIGRD: even Z signature bytes, odd Z the calibration byte */
 sbuf0 = cpu_state.sbuf[0];
 for (z = 0U; z < 6U; z++){
  CHECK(read_byte(BOOT, 0x21U, z, 0U, LPM_R17_Z) == sig[z], "signature row");
  CHECK(flash_intact(), "flash restored after signature read");
 }

 /* The existing 4-cycle SPMEN window: OUT writes on its last cycle, so three
 ** one-cycle instructions may come between it and LPM, four may not. */
 CHECK(read_byte(BOOT, 0x21U, 0U, 3U, LPM_R17_Z) == 0x1EU, "LPM inside the SPM window");
 CHECK(read_byte(BOOT, 0x21U, 0U, 4U, LPM_R17_Z) == flash0[0], "LPM after the window reads flash");
 CHECK(read_byte(BOOT, 0x00U, 0U, 0U, LPM_R17_Z) == flash0[0], "plain LPM reads flash");
 CHECK(flash_intact(), "flash restored after the window");

 /* STS (as avr-libc's boot.h) works the same */
 {
  auint w[] = { ldi(30U, 2U), ldi(31U, 0U), ldi(16U, 0x21U), STS_R16, 0x0057U, LPM_R17_Z };
  run(BOOT, w, sizeof(w) / sizeof(w[0]));
  CHECK(cpu_state.iors[17] == 0x96U && flash_intact(), "STS SPMCSR then LPM");
 }

 /* SPM in SIGRD mode has no effect (it used to fill the page buffer) */
 {
  auint w[] = { ldi(30U, 0U), ldi(31U, 0U), ldi(16U, 0xA5U), MOV_R0_R16, ldi(16U, 0x21U), out_spmcsr(16U), SPM };
  run(BOOT, w, sizeof(w) / sizeof(w[0]));
  CHECK(cpu_state.sbuf[0] == sbuf0 && flash_intact(), "SPM with SIGRD leaves the page buffer");
 }

 /* Software clearing SPMEN closes the window; so does a reset */
 {
  auint w[] = { ldi(16U, 0x09U), out_spmcsr(16U), ldi(16U, 0x00U), out_spmcsr(16U) };
  run_idle(BOOT, w, 2U, 0U);
  CHECK(flash_rd_active && cpu_state.crom[0] == 0xD7U, "window open after the SPMCSR write");
  run_idle(BOOT, w, sizeof(w) / sizeof(w[0]), 0U);
  CHECK(flash_intact() && !flash_rd_pending, "SPMEN cleared by software restores flash");
  run_idle(BOOT, w, 2U, 0U);
  cu_avr_reset_wd();
  CHECK(flash_intact() && !flash_rd_pending, "reset restores flash");
 }

 /* A frame ending mid-window: flash is real between frames, a saved and
 ** restored state reopens the window, and LPM still reads the fuse. */
 {
  static cu_state_cpu_t saved;
  auint w[] = { ldi(30U, 3U), ldi(31U, 0U), ldi(16U, 0x09U), out_spmcsr(16U), LPM_R17_Z };
  auint i;
  setup();
  cpu_state.crom[(BOOT + 4U) * 2U] = LPM_R17_Z & 0xFFU;      /* Loaded, not run yet */
  cpu_state.crom[(BOOT + 4U) * 2U + 1U] = LPM_R17_Z >> 8;
  run_idle(BOOT, w, 4U, 0U);                               /* Up to the SPMCSR write */
  CHECK(flash_rd_active, "window open before LPM");
  cu_avr_flash_rd_suspend();                               /* after frame_run() */
  CHECK(flash_intact(), "real flash between frames");
  memcpy(&saved, &cpu_state, sizeof(saved));                /* savestate */
  memset(&cpu_state, 0, sizeof(cpu_state));
  memcpy(&cpu_state, &saved, sizeof(saved));                /* load */
  cu_avr_crom_update(0U, 65536U);
  cu_avr_io_update();
  CHECK(flash_intact() && flash_rd_pending, "loaded state keeps the window pending");
  cu_avr_flash_rd_resume();                                /* before frame_run() */
  video_cycle = 0U;
  step();
  CHECK(cpu_state.iors[17] == 0xD3U, "LPM reads the high fuse across the boundary");
  for (i = 0U; i < 4U; i++){ video_cycle = 0U; step(); }    /* NOPs (blank flash) */
  CHECK(flash_intact(), "flash restored after the resumed read");
 }

 /* Lock bits: SPM with BLBSET programs from r0, and only clears bits */
 setup();
 spm_lock(BOOT, 0xEFU);
 CHECK(flash_intact(), "flash intact after SPM lock set");
 CHECK(cu_avr_fuse_get(3U) == 0xEFU, "BLB11 programmed");
 CHECK(read_byte(BOOT, 0x09U, 1U, 0U, LPM_R17_Z) == 0xEFU, "lock bits read back");
 spm_lock(BOOT, 0xFBU);
 CHECK(cu_avr_fuse_get(3U) == 0xEBU, "BLB01 programmed too");
 spm_lock(BOOT, 0xFFU);
 CHECK(cu_avr_fuse_get(3U) == 0xEBU, "SPM can not erase lock bits");
 spm_lock(BOOT, 0x00U);
 CHECK(cu_avr_fuse_get(3U) == 0xC0U, "bits 7:6 stay unprogrammed");
 CHECK(read_byte(BOOT, 0x09U, 1U, 0U, LPM_R17_Z) == 0xC0U && flash_intact(), "all lock bits read back");

 /* Optional boot-section-only SPM */
 setup();
 cu_avr_set_spm_boot_only(TRUE);
 spm_lock(APP, 0xEFU);
 CHECK(cu_avr_fuse_get(3U) == 0xFFU, "SPM from the application section ignored");
 spm_lock(BOOT, 0xEFU);
 CHECK(cu_avr_fuse_get(3U) == 0xEFU, "SPM from the boot section works");
 cu_avr_set_spm_boot_only(FALSE);
 spm_lock(APP, 0xDFU);
 CHECK(cu_avr_fuse_get(3U) == 0xCFU, "SPM from anywhere when off (default)");
 CHECK(flash_intact(), "flash intact after boot-only checks");

 /* User fuses: values read back, BOOTSZ moves the boot section and reset
 ** vector, a user high fuse overrides automatic BOOTRST. */
 cu_avr_fuse_set_user(0U, 0xE2);
 cu_avr_fuse_set_user(2U, 0xFD);
 cu_avr_fuse_set_user(3U, 0x3F);
 cu_avr_fuse_set_user(1U, 0xD0); /* BOOTRST = 0, BOOTSZ = 00: 4096 words */
 setup();
 CHECK(cu_avr_boot_start() == 0x7000U && cpu_state.pc == 0x7000U, "BOOTSZ 00 reset vector at 0x7000 despite the game");
 CHECK(read_byte(BOOT, 0x09U, 0U, 0U, LPM_R17_Z) == 0xE2U, "user low fuse");
 CHECK(read_byte(BOOT, 0x09U, 1U, 0U, LPM_R17_Z) == 0x3FU, "user lock bits");
 CHECK(read_byte(BOOT, 0x09U, 2U, 0U, LPM_R17_Z) == 0xFDU, "user extended fuse");
 CHECK(read_byte(BOOT, 0x09U, 3U, 0U, LPM_R17_Z) == 0xD0U, "user high fuse");
 cu_avr_fuse_set_user(1U, 0xD6); /* BOOTSZ = 11: 512 words */
 CHECK(cu_avr_boot_start() == 0x7E00U && cu_avr_reset_vector() == 0x7E00U, "BOOTSZ 11 at 0x7E00");
 cu_avr_fuse_set_user(1U, 0xD3); /* BOOTRST = 1 */
 CHECK(cu_avr_boot_start() == BOOT && cu_avr_reset_vector() == 0U, "BOOTRST 1: application reset");
 cu_avr_fuse_set_user(1U, 0xD2); /* BOOTRST = 0 */
 CHECK(cu_avr_reset_vector() == BOOT, "BOOTRST 0: bootloader reset");
 cu_avr_fuse_set_user(1U, -1);
 CHECK(cu_avr_fuse_get(1U) == 0xD3U && cu_avr_reset_vector() == 0U, "automatic again: the BOOTRST picked for the game");
 cu_avr_fuse_set_user(1U, 0xD3);
 {
  auint v = 0U;
  CHECK(cu_avr_fuse_get_user(1U, &v) && v == 0xD3U, "user high fuse reported");
 }
 for (z = 0U; z < 4U; z++){ cu_avr_fuse_set_user(z, -1); }
 CHECK(!cu_avr_fuse_get_user(1U, NULL), "automatic again");
 setup();
 CHECK(cu_avr_fuse_get(0U) == 0xD7U && cu_avr_fuse_get(1U) == 0xD3U && cu_avr_fuse_get(3U) == 0xFFU,
       "automatic fuses after the user's are cleared");
 memset(&cpu_state.crom[0], 0xFF, 6U);
 cu_avr_autofuse(FALSE);
 CHECK(cu_avr_fuse_get(1U) == 0xD2U && cu_avr_reset_vector() == BOOT, "no game: bootloader reset");
 printf("PASS: %s decoder\n", decoder);
 return 0;
}

int main(void)
{
 decoder = "native";
 step = cu_avr_exec;
 if (decoder_test() != 0){ return 1; }
 decoder = "table";
 step = cu_avr_exec_table;
 if (decoder_test() != 0){ return 1; }
 printf("PASS: fuse, lock bit and signature reads\n");
 return 0;
}
