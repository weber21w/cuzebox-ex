#!/usr/bin/env python3
"""Host regression for opt-in CUzeboxEX audio oscilloscope capture."""
from __future__ import annotations
import os,pathlib,shutil,subprocess,tempfile
ROOT=pathlib.Path(__file__).resolve().parent.parent
SDL=r'''#ifndef SDL_H
#define SDL_H
#include <stdint.h>
typedef uint8_t Uint8; typedef uint16_t Uint16; typedef uint32_t Uint32; typedef int16_t Sint16; typedef int32_t Sint32; typedef uint32_t SDL_AudioDeviceID;
typedef void (*SDL_AudioCallback)(void*,Uint8*,int);
typedef struct SDL_AudioSpec { int freq; Uint16 format; Uint8 channels; Uint8 silence; Uint16 samples; Uint16 padding; Uint32 size; SDL_AudioCallback callback; void* userdata; } SDL_AudioSpec;
#define AUDIO_U8 0x0008
#define AUDIO_S16SYS 0x8010
#define SDL_INIT_AUDIO 0x10U
#define SDL_AUDIO_ALLOW_FREQUENCY_CHANGE 1U
#define SDL_AUDIO_ALLOW_FORMAT_CHANGE 2U
#define SDL_AUDIO_ALLOW_CHANNELS_CHANGE 4U
int SDL_InitSubSystem(Uint32 f); SDL_AudioDeviceID SDL_OpenAudioDevice(const char*,int,const SDL_AudioSpec*,SDL_AudioSpec*,int); void SDL_CloseAudioDevice(SDL_AudioDeviceID); void SDL_PauseAudioDevice(SDL_AudioDeviceID,int); void SDL_LockAudioDevice(SDL_AudioDeviceID); void SDL_UnlockAudioDevice(SDL_AudioDeviceID);
#endif
'''
HARNESS=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "audio.h"
static SDL_AudioCallback g_cb;
static unsigned opens;
int SDL_InitSubSystem(Uint32 f){(void)f;return 0;}
SDL_AudioDeviceID SDL_OpenAudioDevice(const char*a,int b,const SDL_AudioSpec*d,SDL_AudioSpec*h,int flags){(void)a;(void)b;(void)flags;*h=*d;g_cb=d->callback;opens++;return 1U;}
void SDL_CloseAudioDevice(SDL_AudioDeviceID d){(void)d;}
void SDL_PauseAudioDevice(SDL_AudioDeviceID d,int p){(void)d;(void)p;}
void SDL_LockAudioDevice(SDL_AudioDeviceID d){(void)d;}
void SDL_UnlockAudioDevice(SDL_AudioDeviceID d){(void)d;}
int main(void){
 uint8 in[16],got[16]; auint i; SDL_AudioCallback normal,armed; audio_scope_status_t st;
 for(i=0;i<16U;i++)in[i]=(uint8)(0x20U+i);
 assert(audio_init()); normal=g_cb; assert(normal!=0 && !audio_scope_output_enabled());
 audio_reset();
 {unsigned before=opens;
  for(unsigned rate=1;rate<=3;rate++){
   audio_source_multiplier_set(rate);
   assert(opens==before && g_cb==normal);
   assert(audio_output_rate_get()==AUDIO_OUTRATE_48000);
  }
  audio_source_multiplier_set(1);
 }
 audio_sendframe(in,16U); assert(audio_scope_copy_source(got,16U)==16U); assert(memcmp(in,got,16U)==0);
 audio_scope_output_enable(TRUE); armed=g_cb; assert(armed!=0 && armed!=normal && audio_scope_output_enabled());
 audio_scope_get_status(&st); assert(st.output_capture_enabled);
 audio_scope_output_enable(FALSE); assert(g_cb==normal && !audio_scope_output_enabled());
 /* GUI (device) mode: the scope reports what the ring really holds. */
 audio_scope_get_status(&st); assert(st.source_count==16U && st.source_guest_total==16U);
 audio_sendframe(NULL,262U); audio_scope_get_status(&st); assert(st.source_silence_total==262U && st.source_count==278U);
 {uint8 frame[262]; unsigned k; memset(frame,0x40,sizeof(frame));
  for(k=0;k<200U;k++)audio_sendframe(frame,262U); /* nothing drains the ring */
  audio_scope_get_status(&st); assert(st.source_dropped_total>0U && st.source_count<=st.source_capacity);
  assert(audio_scope_copy_source(got,16U)==16U);}
 /* AUDIO_CAPTURE: source from frames, output from the device callback. */
 {static uint8 stream[4096]; static sint16 lr[2048]; audio_capture_status_t cs; audio_capture_frame_t fr[2];
  auint ch=audio_get_output_channels(), s16=(audio_get_output_format()==AUDIO_S16SYS), k, frames=256U;
  assert(audio_capture_start(TRUE,TRUE,1U)); assert(audio_scope_output_enabled() && g_cb==armed);
  audio_capture_guest_frame(in,16U,1U,7U); audio_capture_guest_frame(in,8U,2U,8U);
  g_cb(NULL,stream,(int)(frames*ch*(s16?2U:1U)));
  audio_capture_get_status(&cs);
  assert(cs.source_count==24U && cs.frame_count==2U && cs.first_frame==7U && cs.last_frame==8U && cs.rate_changes==1U);
  assert(cs.output_count==frames && cs.source_rate==15734U);
  assert(audio_capture_read_source(0U,got,16U)==16U && memcmp(got,in,16U)==0);
  assert(audio_capture_read_frames(0U,fr,2U)==2U && fr[1].source_start==16U && fr[1].source_count==8U && fr[1].source_rate==31468U && fr[1].output_start==0U);
  assert(audio_capture_read_output(0U,lr,frames)==frames);
  for(k=0;k<frames;k++){
   sint16 l=s16?((sint16*)stream)[k*ch]:(sint16)(((int)stream[k*ch]-128)*256);
   assert(lr[k*2U]==l);
  }
  audio_capture_stop(); assert(!audio_scope_output_enabled() && g_cb==normal); /* STOP gives the callback back */
  audio_capture_get_status(&cs); assert(!cs.source_armed && cs.source_count==24U);
  audio_capture_guest_frame(in,16U,1U,9U); audio_capture_get_status(&cs); assert(cs.source_count==24U);
  assert(audio_capture_save_wav(FALSE,"capture-test.wav")); remove("capture-test.wav");
  audio_capture_free(); audio_capture_get_status(&cs); assert(cs.source_capacity==0U && !audio_capture_save_wav(FALSE,"capture-test.wav"));}
 puts("audio scope opt-in regression: PASS"); return 0;
}
'''
def main():
 cc=os.environ.get('CC') or shutil.which('cc') or shutil.which('gcc')
 if not cc: raise SystemExit('No host C compiler')
 with tempfile.TemporaryDirectory(prefix='cuzebox-audio-scope-') as td:
  d=pathlib.Path(td);(d/'SDL2').mkdir();(d/'SDL2'/'SDL.h').write_text(SDL);(d/'h.c').write_text(HARNESS)
  exe=d/'t';subprocess.run([cc,'-std=gnu99','-I',str(d),'-I',str(ROOT),str(ROOT/'audio.c'),str(d/'h.c'),'-lm','-o',str(exe)],check=True);subprocess.run([str(exe)],check=True,cwd=td)
 return 0
if __name__=='__main__': raise SystemExit(main())
