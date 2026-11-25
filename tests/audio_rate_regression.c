#define SDL_MAIN_HANDLED
#undef main
#define main audio_rate_emulator_main
#include "../main.c"
#undef main
#include "../cu_avr.c"
#include "../audio.c"
#include <assert.h>
#define cu_avr_exec cu_avr_exec_table
#include "../cu_avr_e.h"
#undef cu_avr_exec

static void word(unsigned addr,unsigned value)
{
 cpu_state.crom[addr*2]=value;cpu_state.crom[addr*2+1]=value>>8;
}
static void hint(void (*exec)(void),unsigned rate)
{
 unsigned cycle=cpu_state.cycle;
 uint8 flags=cpu_state.iors[CU_IO_SREG],regs[32];
 memcpy(regs,cpu_state.iors,32);
 word(0,0xc004);word(1,0x4355);word(2,0x4848);
 word(3,0x86|(rate<<8));word(4,(0x86|(rate<<8))^0xffff);
 cu_avr_crom_update(0,10);cpu_state.pc=0;
 exec();
 assert(cpu_state.pc==5 && cpu_state.cycle==cycle+2);
 assert(cpu_state.iors[CU_IO_SREG]==flags && !memcmp(regs,cpu_state.iors,32));
}
static void core(void (*exec)(void))
{
 uint8 samples[1152];
 cu_avr_reset();cycle_next_event=100000;
 assert(cu_avr_audio_multiplier()==1);
 hint(exec,0);assert(cu_avr_audio_multiplier()==1);
 hint(exec,4);assert(cu_avr_audio_multiplier()==1);
 for(unsigned rate=2;rate<=3;rate++){
  hint(exec,rate);assert(cu_avr_audio_multiplier()==rate);
  /* Nonperiodic DAC values at 910 or 606/607 CPU clocks must all survive.
   * Cross the wrapping CPU counter, half-line VSYNC is irrelevant. */
  cpu_state.cycle=0xfffff000U;audio_native_cycle=cpu_state.cycle;
  unsigned start=cpu_state.cycle;
  cu_avr_audio_begin();cpu_state.iors[CU_IO_TCCR2B]=1;
  for(unsigned i=0;i<rate*200;i++){
   cpu_state.cycle=start+(i*1820U)/rate;
   cu_avr_write_io(CU_IO_OCR2A,(i*73+19)&255);
  }
  cpu_state.cycle=start+200*1820;
  unsigned n=cu_avr_audio_end(samples,sizeof samples);
  assert(n==rate*200);
  for(unsigned i=0;i<n;i++)assert(samples[i]==((i*73+19)&255));
  /* Sparse/repeated writes hold the DAC instead of accelerating/slowing it. */
  cu_avr_audio_begin();cpu_state.cycle+=1820*10;
  n=cu_avr_audio_end(samples,sizeof samples);assert(n==rate*10);
  for(unsigned i=0;i<n;i++)assert(samples[i]==samples[0]);
  unsigned phase=audio_native_phase;
  hint(exec,rate);assert(audio_native_phase==phase); /* idempotent */
 }
 hint(exec,1);assert(cu_avr_audio_multiplier()==1 && !audio_native_count);
 hint(exec,3);cu_avr_io_update();assert(cu_avr_audio_multiplier()==1);
 hint(exec,2);cu_avr_reset_wd();assert(cu_avr_audio_multiplier()==1);
 hint(exec,3);cu_avr_reset();assert(cu_avr_audio_multiplier()==1);
 puts("PASS: both decoders, marker timing, complete DAC sequence, clock wrap, held samples, transitions and reset/restore");
}
static void output(void)
{
 uint8 data[786];audio_scope_status_t status;
 audio_set_headless(TRUE);audio_source_multiplier_set(1);
 assert(audio_init());
 /* Equal emulated duration at every cadence, output rate and resampler.
  * All existing monitor/DSP preferences must survive source switches. */
 for(unsigned format=0;format<2;format++)for(unsigned out=0;out<3;out++)for(unsigned res=0;res<3;res++){
  audio_output_rate_set(out);audio_resampler_set(res);audio_latency_set(out);
  audio_output_s16_ena(format);
  audio_dcblock_ena(res&1);audio_lowpass_set((out+res)%4);
  audio_lowpass_quality_set(res&1);
  audio_monitor_mode_set(out&1);audio_reverb_set((out+res)%4);
  audio_master_volume_set(75);audio_freqscale_ena(res&1);
  for(unsigned rate=1;rate<=3;rate++){
   audio_source_multiplier_set(rate);audio_reset();
   assert(audio_output_rate_get()==out && audio_resampler_get()==res);
   assert(audio_output_s16_get()==format && audio_dcblock_get()==(res&1));
   assert(audio_lowpass_get()==(out+res)%4 && audio_lowpass_quality_get()==(res&1));
   assert(audio_monitor_mode_get()==(out&1) && audio_master_volume_get()==75);
   assert(audio_reverb_get()==(out+res)%4 && audio_fs_isena==(res&1));
   assert(audio_getfreq()==15734*rate && audio_latency_get()==out);
   assert(audio_fill_target+1152<=AUDIO_BUF_SIZE);
   audio_scope_output_enable(TRUE);audio_scope_clear();
   for(unsigned i=0;i<262*rate;i++)data[i]=((i/rate)&16)?200:60;
   for(unsigned i=0;i<10;i++)audio_sendframe(data,262*rate);
   audio_scope_get_status(&status);
   assert(status.output_frames_total==2620ULL*status.output_rate/15734);
   assert(status.output_peak_left>0 && status.output_peak_right>0);
   assert(audio_scope_copy_source(data,262*rate)==262*rate);
   assert(audio_dev==0);
  }
 }
 audio_source_multiplier_set(2);audio_source_multiplier_set(0);audio_source_multiplier_set(4);
 assert(audio_getfreq()==31468);
 audio_source_multiplier_set(1);audio_quit();
 puts("PASS: all source/output rates and resamplers, equal duration, source/output scope, preferences preserved");
}
int main(void){core(cu_avr_exec);core(cu_avr_exec_table);output();return 0;}
