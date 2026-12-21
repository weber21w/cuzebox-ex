/*
 *  UzeMic Virtual Microphone Peripheral Emulation (UzeBus)
 *
 *  Emulates the ATtiny85 UzeBus microphone peripheral (firmware/uzemic_attiny85)
 *  using the shared wire protocol and 4-bit IMA-ADPCM codec in uzemic_protocol.h.
 */

#ifndef CU_MIC_H
#define CU_MIC_H

#include "types.h"
#include "uzemic_protocol.h"

#define CU_MIC_PORTS        2U
#define CU_MIC_NAME_MAX     128U
#define CU_MIC_PATH_MAX     256U

typedef enum{
	CU_MIC_SRC_HOST = 0,
	CU_MIC_SRC_SINE = 1,
	CU_MIC_SRC_WAV  = 2,
	CU_MIC_SRC_SILENCE = 3
} cu_mic_source_t;

/* Lifecycle */
void  cu_mic_init(boole allow_host_audio);
void  cu_mic_quit(void);
void  cu_mic_reset_sessions(void);

/* Called once per emulated frame at frame boundary */
void  cu_mic_frame_boundary(void);

/* UzeBus hooks called by cu_ctr.c */
void  cu_mic_ubus_begin(auint port);
auint cu_mic_ubus_peek_tx(auint port);
boole cu_mic_ubus_on_byte(auint port, uint8 rx_byte);

/* Host input / PTT hotkey */
void  cu_mic_set_ptt_pressed(boole pressed);
boole cu_mic_get_ptt_pressed(void);

/* Configuration */
void            cu_mic_set_source(cu_mic_source_t src);
cu_mic_source_t cu_mic_get_source(void);
char const*     cu_mic_source_name(cu_mic_source_t src);

void        cu_mic_set_host_device(char const* dev_name);
char const* cu_mic_get_host_device(void);
auint       cu_mic_get_host_device_count(void);
char const* cu_mic_get_host_device_name(auint index);

boole       cu_mic_set_wav_path(char const* path);
char const* cu_mic_get_wav_path(void);

void  cu_mic_set_ptt_only(boole ptt_only);
boole cu_mic_get_ptt_only(void);

void  cu_mic_set_vad_enabled(boole enabled);
boole cu_mic_get_vad_enabled(void);

void  cu_mic_set_gain_pct(auint pct);
auint cu_mic_get_gain_pct(void);

/* Diagnostics / UI helpers */
auint       cu_mic_get_vu_pct(void);
auint       cu_mic_get_port_ring_used(auint port);
uint8       cu_mic_get_port_flags(auint port);
boole       cu_mic_is_host_open(void);
char const* cu_mic_get_host_status(void);

#endif /* CU_MIC_H */
