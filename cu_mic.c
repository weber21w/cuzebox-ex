/*
 *  UzeMic Virtual Microphone Peripheral Emulation (UzeBus)
 *
 *  Bit-exact companion to firmware/uzemic_attiny85/uzemic_attiny85.c.
 */

#include "cu_mic.h"
#include "cu_multitap.h"
#include "cu_vdev.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__EMSCRIPTEN__)
# include <emscripten.h>
# define CU_MIC_HAVE_WEB_CAPTURE 1
#else
# define CU_MIC_HAVE_WEB_CAPTURE 0
#endif

#if defined(SDL_MAJOR_VERSION) && (SDL_MAJOR_VERSION >= 2) && !defined(__EMSCRIPTEN__)
# if SDL_VERSION_ATLEAST(2, 0, 5)
#  define CU_MIC_HAVE_SDL2_CAPTURE 1
# else
#  define CU_MIC_HAVE_SDL2_CAPTURE 0
# endif
#else
# define CU_MIC_HAVE_SDL2_CAPTURE 0
#endif

#define CU_MIC_SAMPLE_RATE      7867U   /* Exact half NTSC HSYNC (15734.26 / 2) */
#define CU_MIC_SAMPLES_PER_FRM  131U    /* Exact 262 / 2 scanlines per frame */
#define CU_MIC_VAD_THRESHOLD    260     /* Matches ATtiny85 firmware */
#define CU_MIC_VAD_HANG_TICKS   1200U   /* ~150 ms hold at 7867 Hz */
#define CU_MIC_STAGE_CAP        4096U   /* Host capture staging FIFO (samples) */

typedef enum{
	CU_MIC_BUS_WAIT_CMD = 0,
	CU_MIC_BUS_PROBE_STATUS,
	CU_MIC_BUS_READ_LEN,
	CU_MIC_BUS_READ_DATA,
	CU_MIC_BUS_CFG_RECV,
	CU_MIC_BUS_DONE
} cu_mic_bus_state_t;

typedef struct{
	uint8                ring[256];
	uint8                wr;
	uint8                rd;
	uzemic_adpcm_state_t adpcm;
	uzemic_brr_state_t   brr;
	int8_t               brr_in[UZEMIC_BRR_BLOCK_SAMPLES];
	uint8                brr_pos;
	uint8                cfg_byte;
	uint8                decim_toggle;
	uint8                nibble_half;
	uint8                nibble_low;
	uint16               vad_hang;
	boole                was_streaming;
	uint8                flags;

	/* Active UzeBus session state */
	cu_mic_bus_state_t   bus_state;
	uint8                bus_tx_next;
	uint8                bus_remaining;
} cu_mic_port_t;

static struct{
	boole               initialized;
	boole               allow_host_audio;
	boole               disabled;
	boole               policy_attached;
	cu_mic_consent_t    consent;
	cu_mic_consent_cb_t consent_cb;
	boole               host_requested;
	boole               muted;
	boole               paused;
	cu_mic_source_t     source;
	char                host_dev_name[CU_MIC_NAME_MAX];
	char                wav_path[CU_MIC_PATH_MAX];
	boole               ptt_only_default;
	boole               vad_default;
	boole               ptt_pressed;
	auint               gain_pct;
	auint               vu_pct;

	/* Synthetic sine generator */
	double              sine_phase;

	/* Loaded WAV PCM (mono int16) */
	int16_t*            wav_samples;
	auint               wav_count;
	auint               wav_rate;
	double              wav_pos;

	/* Per-port virtual UzeMic devices */
	cu_mic_port_t       port[CU_MIC_PORTS];

#if CU_MIC_HAVE_SDL2_CAPTURE
	SDL_AudioDeviceID   sdl_dev;
	boole               sdl_paused;
	char                sdl_opened_name[CU_MIC_NAME_MAX];
	char                sdl_status[160];
	auint               sdl_freq;
	auint               sdl_channels;
	uint32              sdl_resamp_acc;
	uint32              sdl_resamp_step; /* Q16.16: CU_MIC_SAMPLE_RATE / sdl_freq */
	int16_t             stage[CU_MIC_STAGE_CAP];
	auint               stage_wr;
	auint               stage_rd;
#elif CU_MIC_HAVE_WEB_CAPTURE
	boole               web_started;
	boole               web_live;
	char                web_status[96];
	int16_t             web_scratch[256];
	int16_t             stage[CU_MIC_STAGE_CAP];
	auint               stage_wr;
	auint               stage_rd;
#endif
} cu_mic_ctx;


static void cu_mic_copy_str(char* dst, size_t dst_size, char const* src)
{
	if ((dst == NULL) || (dst_size == 0U)){ return; }
	if (src == NULL){ dst[0] = 0; return; }
	strncpy(dst, src, dst_size - 1U);
	dst[dst_size - 1U] = 0;
}

static uint8 cu_mic_default_cfg_byte(void)
{
	uint8 c = UZEMIC_CFG_RATE_7867;
	if (cu_mic_ctx.vad_default){ c |= UZEMIC_CFG_VAD_EN; }
	if (cu_mic_ctx.ptt_only_default){ c |= UZEMIC_CFG_PTT_ONLY; }
	return c;
}

static void cu_mic_port_reset_audio(cu_mic_port_t* p)
{
	p->wr = 0U;
	p->rd = 0U;
	p->decim_toggle = 0U;
	p->nibble_half = 0U;
	p->nibble_low = 0U;
	p->brr_pos = 0U;
	p->vad_hang = 0U;
	p->was_streaming = FALSE;
	uzemic_adpcm_reset(&p->adpcm);
	uzemic_brr_reset(&p->brr);
	p->flags = UZEMIC_FLAG_TX_RESET;
	if ((p->cfg_byte & UZEMIC_CFG_BRR2) != 0U){ p->flags |= UZEMIC_FLAG_BRR2; }
	else if ((p->cfg_byte & UZEMIC_CFG_PCM8) != 0U){ p->flags |= UZEMIC_FLAG_PCM8; }
	if ((p->cfg_byte & UZEMIC_CFG_RATE_MASK) == UZEMIC_CFG_RATE_3933){ p->flags |= UZEMIC_FLAG_RATE_HALF; }
}

static void cu_mic_port_reset_bus(cu_mic_port_t* p)
{
	p->bus_state = CU_MIC_BUS_WAIT_CMD;
	p->bus_tx_next = 0xFFU; /* Hi-Z / pull-up idle while receiving byte 0 */
	p->bus_remaining = 0U;
}

static void cu_mic_port_reset_all(cu_mic_port_t* p)
{
	memset(p, 0, sizeof(*p));
	p->cfg_byte = cu_mic_default_cfg_byte();
	cu_mic_port_reset_audio(p);
	cu_mic_port_reset_bus(p);
}

boole cu_mic_is_port_attached(auint port)
{
	auint slot;
	if (!cu_mic_ctx.initialized || cu_mic_ctx.disabled || (port >= CU_MIC_PORTS)){ return FALSE; }
	if (cu_mic_ctx.policy_attached){ return TRUE; }
	for (slot = 0U; slot < CU_MULTITAP_MAX_SLOTS; ++slot){
		auint id = cu_multitap_get_slot_vdev(port, slot);
		cu_vdev_t const* dev;
		if (id == CU_VDEV_INVALID){ continue; }
		dev = cu_vdev_get(id);
		if (dev == NULL){ continue; }
		if ((dev->type == CU_VDEV_TYPE_MIC) || dev->mic_enabled){
			return TRUE;
		}
	}
	return FALSE;
}

static boole cu_mic_port_attached(auint port)
{
	return cu_mic_is_port_attached(port);
}

#if CU_MIC_HAVE_SDL2_CAPTURE
static void SDLCALL cu_mic_sdl_capture_cb(void* userdata, Uint8* stream, int len)
{
	int16_t const* samples = (int16_t const*)stream;
	auint ch = (cu_mic_ctx.sdl_channels >= 2U) ? cu_mic_ctx.sdl_channels : 1U;
	auint frames;
	auint i;
	uint32 acc = cu_mic_ctx.sdl_resamp_acc;
	uint32 step = cu_mic_ctx.sdl_resamp_step;
	(void)userdata;

	if ((stream == NULL) || (len <= 0)){ return; }
	frames = (auint)(len / (int)(sizeof(int16_t) * ch));
	for (i = 0U; i < frames; ++i){
		int32_t s;
		if (ch == 1U){
			s = samples[i];
		}else{
			int32_t sum = 0;
			auint c;
			for (c = 0U; c < ch; ++c){ sum += samples[i * ch + c]; }
			s = sum / (int32_t)ch;
		}
		acc += step;
		while (acc >= 65536U){
			auint next_wr = (cu_mic_ctx.stage_wr + 1U) & (CU_MIC_STAGE_CAP - 1U);
			acc -= 65536U;
			if (next_wr == cu_mic_ctx.stage_rd){
				cu_mic_ctx.stage_rd = (cu_mic_ctx.stage_rd + 1U) & (CU_MIC_STAGE_CAP - 1U);
			}
			cu_mic_ctx.stage[cu_mic_ctx.stage_wr] = (int16_t)s;
			cu_mic_ctx.stage_wr = next_wr;
		}
	}
	cu_mic_ctx.sdl_resamp_acc = acc;
}

static void cu_mic_sdl_close(void)
{
	if (cu_mic_ctx.sdl_dev != 0U){
		SDL_CloseAudioDevice(cu_mic_ctx.sdl_dev);
		cu_mic_ctx.sdl_dev = 0U;
	}
	cu_mic_ctx.sdl_paused = FALSE;
	cu_mic_ctx.sdl_opened_name[0] = 0;
	cu_mic_ctx.sdl_freq = 0U;
	cu_mic_ctx.sdl_channels = 0U;
	cu_mic_ctx.sdl_resamp_acc = 0U;
	cu_mic_ctx.stage_wr = 0U;
	cu_mic_ctx.stage_rd = 0U;
	cu_mic_copy_str(cu_mic_ctx.sdl_status, sizeof(cu_mic_ctx.sdl_status), "CLOSED");
}

static void cu_mic_sdl_set_paused(boole paused)
{
	if (cu_mic_ctx.sdl_dev == 0U){ return; }
	if (cu_mic_ctx.sdl_paused == (paused ? TRUE : FALSE)){ return; }
	cu_mic_ctx.sdl_paused = paused ? TRUE : FALSE;
	SDL_PauseAudioDevice(cu_mic_ctx.sdl_dev, cu_mic_ctx.sdl_paused ? 1 : 0);
}

static void cu_mic_sdl_ensure_open(void)
{
	SDL_AudioSpec want;
	SDL_AudioSpec have;
	char const* req_name;

	if (!cu_mic_ctx.allow_host_audio){ return; }

	req_name = (cu_mic_ctx.host_dev_name[0] != 0) ? cu_mic_ctx.host_dev_name : NULL;
	if (cu_mic_ctx.sdl_dev != 0U){
		if ((req_name == NULL && cu_mic_ctx.sdl_opened_name[0] == 0) ||
		    (req_name != NULL && strcmp(req_name, cu_mic_ctx.sdl_opened_name) == 0)){
			return;
		}
		cu_mic_sdl_close();
	}

	if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0U){
		if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0){
			snprintf(cu_mic_ctx.sdl_status, sizeof(cu_mic_ctx.sdl_status),
				"AUDIO INIT ERR: %s", SDL_GetError());
			return;
		}
	}

	/* Request native 48 kHz S16 (accepted by PipeWire/PulseAudio/ALSA/WASAPI) and
	** resample cleanly to 7,867 Hz in callback; allow device native rate/channels. */
	memset(&want, 0, sizeof(want));
	want.freq = 48000;
	want.format = AUDIO_S16SYS;
	want.channels = 1;
	want.samples = 512;
	want.callback = cu_mic_sdl_capture_cb;

	cu_mic_ctx.stage_wr = 0U;
	cu_mic_ctx.stage_rd = 0U;
	cu_mic_ctx.sdl_resamp_acc = 0U;
	cu_mic_ctx.sdl_dev = SDL_OpenAudioDevice(
		req_name, 1, &want, &have,
		SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_CHANNELS_CHANGE);
	if (cu_mic_ctx.sdl_dev != 0U){
		auint freq = (have.freq > 0) ? (auint)have.freq : 48000U;
		cu_mic_copy_str(cu_mic_ctx.sdl_opened_name, sizeof(cu_mic_ctx.sdl_opened_name), req_name);
		cu_mic_ctx.sdl_freq = freq;
		cu_mic_ctx.sdl_channels = (have.channels > 0) ? (auint)have.channels : 1U;
		cu_mic_ctx.sdl_resamp_step = (uint32)(((uint64_t)CU_MIC_SAMPLE_RATE << 16) / (uint64_t)freq);
		if (cu_mic_ctx.sdl_resamp_step == 0U){ cu_mic_ctx.sdl_resamp_step = 1U; }
		snprintf(cu_mic_ctx.sdl_status, sizeof(cu_mic_ctx.sdl_status),
			"OPEN %uHz %uch (%s)", (unsigned)freq, (unsigned)cu_mic_ctx.sdl_channels,
			req_name ? req_name : "default");
		print_info("UzeMic: opened host capture '%s' (%u Hz, %u ch -> 7867 Hz)\n",
			req_name ? req_name : "default", (unsigned)freq, (unsigned)cu_mic_ctx.sdl_channels);
		SDL_PauseAudioDevice(cu_mic_ctx.sdl_dev, 0);
		cu_mic_ctx.sdl_paused = FALSE;
	}else{
		snprintf(cu_mic_ctx.sdl_status, sizeof(cu_mic_ctx.sdl_status),
			"OPEN FAILED: %s", SDL_GetError());
		print_error("UzeMic: failed to open host capture '%s': %s\n",
			req_name ? req_name : "default", SDL_GetError());
	}
}
#elif CU_MIC_HAVE_WEB_CAPTURE
EMSCRIPTEN_KEEPALIVE void cu_mic_web_push_pcm(int16_t const* samples, int count)
{
	int i;
	if (!cu_mic_ctx.initialized || (samples == NULL) || (count <= 0)){ return; }
	if (cu_mic_ctx.muted || cu_mic_ctx.paused || (cu_mic_ctx.consent != CU_MIC_CONSENT_ALLOWED)){ return; }
	for (i = 0; i < count; ++i){
		auint next_wr = (cu_mic_ctx.stage_wr + 1U) & (CU_MIC_STAGE_CAP - 1U);
		if (next_wr == cu_mic_ctx.stage_rd){
			cu_mic_ctx.stage_rd = (cu_mic_ctx.stage_rd + 1U) & (CU_MIC_STAGE_CAP - 1U);
		}
		cu_mic_ctx.stage[cu_mic_ctx.stage_wr] = samples[i];
		cu_mic_ctx.stage_wr = next_wr;
	}
}

EMSCRIPTEN_KEEPALIVE void cu_mic_web_on_state(int state)
{
	if (!cu_mic_ctx.initialized){ return; }
	switch (state){
		case 2:
			cu_mic_ctx.web_live = TRUE;
			cu_mic_copy_str(cu_mic_ctx.web_status, sizeof(cu_mic_ctx.web_status), "LIVE (BROWSER MIC)");
			break;
		case 3:
			cu_mic_ctx.web_started = FALSE;
			cu_mic_ctx.web_live = FALSE;
			cu_mic_copy_str(cu_mic_ctx.web_status, sizeof(cu_mic_ctx.web_status), "BROWSER MIC DENIED");
			break;
		case 4:
			cu_mic_ctx.web_started = FALSE;
			cu_mic_ctx.web_live = FALSE;
			cu_mic_copy_str(cu_mic_ctx.web_status, sizeof(cu_mic_ctx.web_status), "BROWSER MIC UNAVAILABLE");
			break;
		default:
			cu_mic_ctx.web_started = FALSE;
			cu_mic_ctx.web_live = FALSE;
			cu_mic_copy_str(cu_mic_ctx.web_status, sizeof(cu_mic_ctx.web_status), "CLOSED");
			break;
	}
}

static void cu_mic_web_close(void)
{
	if (cu_mic_ctx.web_started || cu_mic_ctx.web_live){
		EM_ASM({
			window._cuMicSession = (window._cuMicSession || 0) + 1;
			window._cuMicActive = false;
			try { if (window._cuMicProc) { window._cuMicProc.onaudioprocess = null; window._cuMicProc.disconnect(); } } catch (e) {}
			try { if (window._cuMicGain) { window._cuMicGain.disconnect(); } } catch (e) {}
			try { if (window._cuMicSrc) { window._cuMicSrc.disconnect(); } } catch (e) {}
			try {
				if (window._cuMicStream) {
					var tracks = window._cuMicStream.getTracks();
					for (var i = 0; i < tracks.length; ++i) tracks[i].stop();
				}
			} catch (e) {}
			try { if (window._cuMicCtx && window._cuMicCtx.close) window._cuMicCtx.close(); } catch (e) {}
			window._cuMicProc = null;
			window._cuMicGain = null;
			window._cuMicSrc = null;
			window._cuMicStream = null;
			window._cuMicCtx = null;
		});
	}
	cu_mic_ctx.web_started = FALSE;
	cu_mic_ctx.web_live = FALSE;
	cu_mic_ctx.stage_wr = 0U;
	cu_mic_ctx.stage_rd = 0U;
	cu_mic_copy_str(cu_mic_ctx.web_status, sizeof(cu_mic_ctx.web_status), "CLOSED");
}

static void cu_mic_web_ensure_open(void)
{
	if (!cu_mic_ctx.allow_host_audio || cu_mic_ctx.web_started){ return; }
	cu_mic_ctx.web_started = TRUE;
	cu_mic_ctx.web_live = FALSE;
	cu_mic_copy_str(cu_mic_ctx.web_status, sizeof(cu_mic_ctx.web_status), "REQUESTING BROWSER MIC...");
	EM_ASM({
		var scratchPtr = $0;
		if (typeof window === 'undefined' || !navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
			_cu_mic_web_on_state(4);
			return;
		}
		if (window._cuMicActive) return;
		var session = (window._cuMicSession || 0) + 1;
		window._cuMicSession = session;
		window._cuMicActive = true;
		navigator.mediaDevices.getUserMedia({ audio: true, video: false }).then(function(stream) {
			if (window._cuMicSession !== session) {
				try { stream.getTracks().forEach(function(t) { t.stop(); }); } catch (e) {}
				return;
			}
			var AC = window.AudioContext || window.webkitAudioContext;
			var ctx = new AC();
			var src = ctx.createMediaStreamSource(stream);
			var proc = ctx.createScriptProcessor(1024, 1, 1);
			var gain = ctx.createGain();
			gain.gain.value = 0.0;
			var step = 7867.0 / ctx.sampleRate;
			var acc = 0.0;
			proc.onaudioprocess = function(ev) {
				if (window._cuMicSession !== session) return;
				var inp = ev.inputBuffer.getChannelData(0);
				var outp = ev.outputBuffer.getChannelData(0);
				if (outp) outp.fill(0);
				var n = 0;
				var base = scratchPtr >> 1;
				for (var i = 0; i < inp.length; ++i) {
					acc += step;
					while (acc >= 1.0 && n < 256) {
						acc -= 1.0;
						var s = Math.max(-32768, Math.min(32767, (inp[i] * 32767) | 0));
						HEAP16[base + n++] = s;
					}
				}
				if (n > 0) {
					_cu_mic_web_push_pcm(scratchPtr, n);
				}
			};
			src.connect(proc);
			proc.connect(gain);
			gain.connect(ctx.destination);
			if (ctx.state === 'suspended' && ctx.resume) ctx.resume().catch(function() {});
			window._cuMicStream = stream;
			window._cuMicCtx = ctx;
			window._cuMicSrc = src;
			window._cuMicProc = proc;
			window._cuMicGain = gain;
			_cu_mic_web_on_state(2);
		}).catch(function() {
			if (window._cuMicSession !== session) return;
			window._cuMicActive = false;
			_cu_mic_web_on_state(3);
		});
	}, cu_mic_ctx.web_scratch);
}
#endif

static void cu_mic_host_close_backend(void)
{
#if CU_MIC_HAVE_SDL2_CAPTURE
	if (cu_mic_ctx.sdl_dev != 0U){ cu_mic_sdl_close(); }
#elif CU_MIC_HAVE_WEB_CAPTURE
	if (cu_mic_ctx.web_started || cu_mic_ctx.web_live){ cu_mic_web_close(); }
#endif
}

static void cu_mic_wav_free(void)
{
	if (cu_mic_ctx.wav_samples != NULL){
		free(cu_mic_ctx.wav_samples);
		cu_mic_ctx.wav_samples = NULL;
	}
	cu_mic_ctx.wav_count = 0U;
	cu_mic_ctx.wav_rate = CU_MIC_SAMPLE_RATE;
	cu_mic_ctx.wav_pos = 0.0;
}

static uint16 cu_mic_rd16(uint8 const* p)
{
	return (uint16)((uint16)p[0] | ((uint16)p[1] << 8U));
}

static uint32 cu_mic_rd32(uint8 const* p)
{
	return (uint32)p[0] | ((uint32)p[1] << 8U) | ((uint32)p[2] << 16U) | ((uint32)p[3] << 24U);
}

static boole cu_mic_wav_load(char const* path)
{
	FILE* f;
	uint8 hdr[12];
	uint16 audio_fmt = 0U;
	uint16 channels = 0U;
	uint32 sample_rate = 0U;
	uint16 bits_per_sample = 0U;
	boole have_fmt = FALSE;
	int16_t* samples = NULL;
	auint count = 0U;

	cu_mic_wav_free();
	if ((path == NULL) || (path[0] == 0)){
		return FALSE;
	}

	f = fopen(path, "rb");
	if (f == NULL){
		return FALSE;
	}
	if ((fread(hdr, 1U, 12U, f) != 12U) ||
	    (memcmp(hdr, "RIFF", 4U) != 0) ||
	    (memcmp(hdr + 8, "WAVE", 4U) != 0)){
		fclose(f);
		return FALSE;
	}

	while (!feof(f)){
		uint8 chdr[8];
		uint32 csize;
		if (fread(chdr, 1U, 8U, f) != 8U){ break; }
		csize = cu_mic_rd32(chdr + 4);
		if (memcmp(chdr, "fmt ", 4U) == 0){
			uint8 fmt[16];
			if ((csize < 16U) || (fread(fmt, 1U, 16U, f) != 16U)){ break; }
			audio_fmt = cu_mic_rd16(fmt + 0);
			channels = cu_mic_rd16(fmt + 2);
			sample_rate = cu_mic_rd32(fmt + 4);
			bits_per_sample = cu_mic_rd16(fmt + 14);
			have_fmt = TRUE;
			if (csize > 16U){
				if (fseek(f, (long)(csize - 16U + (csize & 1U)), SEEK_CUR) != 0){ break; }
			}
		}else if ((memcmp(chdr, "data", 4U) == 0) && have_fmt){
			auint bytes_per_sample = (auint)(bits_per_sample / 8U);
			auint frame_bytes = bytes_per_sample * (auint)channels;
			uint8* raw;
			auint frames;
			auint i;

			if ((audio_fmt != 1U) || (channels == 0U) || (channels > 2U) ||
			    ((bits_per_sample != 8U) && (bits_per_sample != 16U)) ||
			    (sample_rate < 1000U) || (sample_rate > 192000U) ||
			    (frame_bytes == 0U) || (csize > (16U * 1024U * 1024U))){
				break;
			}
			frames = (auint)(csize / frame_bytes);
			if (frames == 0U){ break; }
			raw = (uint8*)malloc(csize);
			samples = (int16_t*)malloc(frames * sizeof(int16_t));
			if ((raw == NULL) || (samples == NULL)){
				free(raw);
				free(samples);
				samples = NULL;
				break;
			}
			if (fread(raw, 1U, csize, f) != csize){
				free(raw);
				free(samples);
				samples = NULL;
				break;
			}
			for (i = 0U; i < frames; ++i){
				int32_t acc = 0;
				auint ch;
				for (ch = 0U; ch < (auint)channels; ++ch){
					uint8 const* p = raw + (i * frame_bytes) + (ch * bytes_per_sample);
					if (bits_per_sample == 8U){
						acc += ((int32_t)p[0] - 128) << 8;
					}else{
						acc += (int16_t)cu_mic_rd16(p);
					}
				}
				samples[i] = (int16_t)(acc / (int32_t)channels);
			}
			free(raw);
			count = frames;
			break;
		}else{
			if (fseek(f, (long)(csize + (csize & 1U)), SEEK_CUR) != 0){ break; }
		}
	}

	fclose(f);
	if ((samples == NULL) || (count == 0U)){
		return FALSE;
	}
	cu_mic_ctx.wav_samples = samples;
	cu_mic_ctx.wav_count = count;
	cu_mic_ctx.wav_rate = (auint)sample_rate;
	cu_mic_ctx.wav_pos = 0.0;
	return TRUE;
}

static void cu_mic_port_push_sample(cu_mic_port_t* p, int16_t sample16)
{
	uint8 c = p->cfg_byte;
	uint16 abs_s;
	boole ptt_held;
	boole vad_open;
	boole streaming;
	uint8 f;

	if ((c & UZEMIC_CFG_RATE_MASK) == UZEMIC_CFG_RATE_3933){
		p->decim_toggle ^= 1U;
		if (p->decim_toggle == 0U){
			return;
		}
	}

	ptt_held = cu_mic_ctx.ptt_pressed;
	abs_s = (sample16 < 0) ? (uint16)(-(int32_t)sample16) : (uint16)sample16;
	if (abs_s >= CU_MIC_VAD_THRESHOLD){
		p->vad_hang = CU_MIC_VAD_HANG_TICKS;
	}else if (p->vad_hang > 0U){
		p->vad_hang--;
	}
	vad_open = (p->vad_hang > 0U) ? TRUE : FALSE;

	f = (uint8)(p->flags & (UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_OVERFLOW));
	if (ptt_held){ f |= UZEMIC_FLAG_PTT_ACTIVE; }
	if (vad_open){ f |= UZEMIC_FLAG_VAD_ACTIVE; }
	if ((c & UZEMIC_CFG_BRR2) != 0U){ f |= UZEMIC_FLAG_BRR2; }
	else if ((c & UZEMIC_CFG_PCM8) != 0U){ f |= UZEMIC_FLAG_PCM8; }
	if ((c & UZEMIC_CFG_RATE_MASK) == UZEMIC_CFG_RATE_3933){ f |= UZEMIC_FLAG_RATE_HALF; }
	p->flags = f;

	streaming = TRUE;
	if (((c & UZEMIC_CFG_PTT_ONLY) != 0U) && !ptt_held){ streaming = FALSE; }
	if (((c & UZEMIC_CFG_VAD_EN) != 0U) && !vad_open){ streaming = FALSE; }

	if (!streaming){
		if (p->was_streaming){
			p->was_streaming = FALSE;
			p->nibble_half = 0U;
			p->brr_pos = 0U;
			uzemic_adpcm_reset(&p->adpcm);
			uzemic_brr_reset(&p->brr);
			p->flags |= UZEMIC_FLAG_TX_RESET;
		}
		return;
	}

	if (!p->was_streaming){
		p->was_streaming = TRUE;
		p->nibble_half = 0U;
		p->brr_pos = 0U;
		uzemic_adpcm_reset(&p->adpcm);
		uzemic_brr_reset(&p->brr);
		p->flags |= UZEMIC_FLAG_TX_RESET;
	}

	if ((c & UZEMIC_CFG_BRR2) != 0U){
		p->brr_in[p->brr_pos++] = (int8_t)((uint16)sample16 >> 8U);
		if (p->brr_pos >= UZEMIC_BRR_BLOCK_SAMPLES){
			uint8 out5[UZEMIC_BRR2_BLOCK_BYTES];
			uint8 used = (uint8)(p->wr - p->rd);
			uint8 free_b = (uint8)(255U - used);
			uint8 k;
			p->brr_pos = 0U;
			uzemic_brr2_encode_block_f01(&p->brr, p->brr_in, out5);
			if (free_b < UZEMIC_BRR2_BLOCK_BYTES){
				p->rd = (uint8)(p->rd + UZEMIC_BRR2_BLOCK_BYTES);
				p->flags |= UZEMIC_FLAG_OVERFLOW;
			}
			for (k = 0U; k < UZEMIC_BRR2_BLOCK_BYTES; ++k){
				p->ring[p->wr++] = out5[k];
			}
		}
	}else if ((c & UZEMIC_CFG_PCM8) != 0U){
		uint8 next_wr = (uint8)(p->wr + 1U);
		if (next_wr == p->rd){
			p->rd++;
			p->flags |= UZEMIC_FLAG_OVERFLOW;
		}
		p->ring[p->wr] = (uint8)((uint16)sample16 >> 8U);
		p->wr = next_wr;
	}else{
		uint8 nib = uzemic_adpcm_encode_nibble(&p->adpcm, sample16);
		if (p->nibble_half == 0U){
			p->nibble_low = (uint8)(nib & 0x0FU);
			p->nibble_half = 1U;
		}else{
			uint8 packed = (uint8)(p->nibble_low | (uint8)((nib & 0x0FU) << 4U));
			uint8 next_wr = (uint8)(p->wr + 1U);
			p->nibble_half = 0U;
			if (next_wr == p->rd){
				p->rd++;
				p->flags |= UZEMIC_FLAG_OVERFLOW;
			}
			p->ring[p->wr] = packed;
			p->wr = next_wr;
		}
	}
}

void cu_mic_init(boole allow_host_audio)
{
	auint i;
	memset(&cu_mic_ctx, 0, sizeof(cu_mic_ctx));
	cu_mic_ctx.initialized = TRUE;
	cu_mic_ctx.allow_host_audio = allow_host_audio;
	cu_mic_ctx.source = allow_host_audio ? CU_MIC_SRC_HOST : CU_MIC_SRC_SINE;
	cu_mic_ctx.ptt_only_default = FALSE;
	cu_mic_ctx.vad_default = FALSE;
	cu_mic_ctx.gain_pct = 100U;
	cu_mic_ctx.wav_rate = CU_MIC_SAMPLE_RATE;
	for (i = 0U; i < CU_MIC_PORTS; ++i){
		cu_mic_port_reset_all(&cu_mic_ctx.port[i]);
	}
}

void cu_mic_quit(void)
{
	cu_mic_host_close_backend();
	cu_mic_wav_free();
	memset(&cu_mic_ctx, 0, sizeof(cu_mic_ctx));
}

void cu_mic_reset_sessions(void)
{
	auint i;
	for (i = 0U; i < CU_MIC_PORTS; ++i){
		cu_mic_port_reset_bus(&cu_mic_ctx.port[i]);
	}
}

void cu_mic_reset_rom_session(void)
{
	auint i;
	if (!cu_mic_ctx.initialized){ return; }
	cu_mic_host_close_backend();
	cu_mic_ctx.host_requested = FALSE;
	cu_mic_ctx.vu_pct = 0U;
	for (i = 0U; i < CU_MIC_PORTS; ++i){
		cu_mic_port_reset_all(&cu_mic_ctx.port[i]);
	}
}

static boole cu_mic_any_port_attached(void)
{
	auint port;
	for (port = 0U; port < CU_MIC_PORTS; ++port){
		if (cu_mic_port_attached(port)){ return TRUE; }
	}
	return FALSE;
}

void cu_mic_notify_host_open_if_ready(void)
{
	if (!cu_mic_ctx.initialized || cu_mic_ctx.disabled){ return; }
	if (!cu_mic_ctx.allow_host_audio || (cu_mic_ctx.source != CU_MIC_SRC_HOST)){ return; }
	if (cu_mic_ctx.consent != CU_MIC_CONSENT_ALLOWED){ return; }
	if (cu_mic_ctx.muted || cu_mic_ctx.paused){ return; }
	if (!cu_mic_ctx.host_requested || !cu_mic_any_port_attached()){ return; }
#if CU_MIC_HAVE_SDL2_CAPTURE
	cu_mic_sdl_ensure_open();
	cu_mic_sdl_set_paused(FALSE);
#elif CU_MIC_HAVE_WEB_CAPTURE
	cu_mic_web_ensure_open();
#endif
}

void cu_mic_frame_boundary(void)
{
	boole active[CU_MIC_PORTS];
	boole any_active = FALSE;
	int16_t pcm[256];
	auint count = 0U;
	auint i;
	auint port;
	uint32 peak = 0U;

	if (!cu_mic_ctx.initialized){ return; }

	for (port = 0U; port < CU_MIC_PORTS; ++port){
		active[port] = cu_mic_port_attached(port);
		if (active[port]){ any_active = TRUE; }
	}

	if (!any_active){
		cu_mic_host_close_backend();
		cu_mic_ctx.vu_pct = 0U;
		return;
	}

	if (cu_mic_ctx.source == CU_MIC_SRC_HOST){
		if (!cu_mic_ctx.allow_host_audio || !cu_mic_ctx.host_requested){
			cu_mic_host_close_backend();
			count = CU_MIC_SAMPLES_PER_FRM;
			memset(pcm, 0, count * sizeof(int16_t));
		}else if (cu_mic_ctx.consent == CU_MIC_CONSENT_UNASKED){
			cu_mic_host_close_backend();
			if (cu_mic_ctx.consent_cb != NULL){
				cu_mic_ctx.consent_cb();
			}
			count = CU_MIC_SAMPLES_PER_FRM;
			memset(pcm, 0, count * sizeof(int16_t));
		}else if ((cu_mic_ctx.consent != CU_MIC_CONSENT_ALLOWED) || cu_mic_ctx.muted){
			cu_mic_host_close_backend();
			count = CU_MIC_SAMPLES_PER_FRM;
			memset(pcm, 0, count * sizeof(int16_t));
		}else if (cu_mic_ctx.paused){
#if CU_MIC_HAVE_SDL2_CAPTURE
			cu_mic_sdl_set_paused(TRUE);
#endif
			cu_mic_ctx.vu_pct = 0U;
			return;
		}else{
#if CU_MIC_HAVE_SDL2_CAPTURE
			cu_mic_sdl_ensure_open();
			cu_mic_sdl_set_paused(FALSE);
			if (cu_mic_ctx.sdl_dev != 0U){
				SDL_LockAudioDevice(cu_mic_ctx.sdl_dev);
				/* Trim stale capture backlog (e.g. while paused or in menu) so voice stays low-latency */
				{
					auint avail_st = (cu_mic_ctx.stage_wr - cu_mic_ctx.stage_rd) & (CU_MIC_STAGE_CAP - 1U);
					if (avail_st > (CU_MIC_SAMPLES_PER_FRM * 4U)){
						cu_mic_ctx.stage_rd = (cu_mic_ctx.stage_wr - CU_MIC_SAMPLES_PER_FRM) & (CU_MIC_STAGE_CAP - 1U);
					}
				}
				/* Pace to <= 144 samples (72 ADPCM bytes = UZEMIC_MAX_BURST_BYTES) per frame */
				while ((cu_mic_ctx.stage_rd != cu_mic_ctx.stage_wr) && (count < (UZEMIC_MAX_BURST_BYTES * 2U))){
					pcm[count++] = cu_mic_ctx.stage[cu_mic_ctx.stage_rd];
					cu_mic_ctx.stage_rd = (cu_mic_ctx.stage_rd + 1U) & (CU_MIC_STAGE_CAP - 1U);
				}
				SDL_UnlockAudioDevice(cu_mic_ctx.sdl_dev);
			}
#elif CU_MIC_HAVE_WEB_CAPTURE
			{
				auint avail_st;
				cu_mic_web_ensure_open();
				avail_st = (cu_mic_ctx.stage_wr - cu_mic_ctx.stage_rd) & (CU_MIC_STAGE_CAP - 1U);
				if (avail_st > (CU_MIC_SAMPLES_PER_FRM * 4U)){
					cu_mic_ctx.stage_rd = (cu_mic_ctx.stage_wr - CU_MIC_SAMPLES_PER_FRM) & (CU_MIC_STAGE_CAP - 1U);
				}
				while ((cu_mic_ctx.stage_rd != cu_mic_ctx.stage_wr) && (count < (UZEMIC_MAX_BURST_BYTES * 2U))){
					pcm[count++] = cu_mic_ctx.stage[cu_mic_ctx.stage_rd];
					cu_mic_ctx.stage_rd = (cu_mic_ctx.stage_rd + 1U) & (CU_MIC_STAGE_CAP - 1U);
				}
			}
#endif
		}
	}else{
		cu_mic_host_close_backend();
		count = CU_MIC_SAMPLES_PER_FRM;
		if (cu_mic_ctx.muted){
			memset(pcm, 0, count * sizeof(int16_t));
		}else if (cu_mic_ctx.source == CU_MIC_SRC_SINE){
			const double step = (2.0 * 3.14159265358979323846 * 440.0) / (double)CU_MIC_SAMPLE_RATE;
			for (i = 0U; i < count; ++i){
				pcm[i] = (int16_t)(sin(cu_mic_ctx.sine_phase) * 24000.0);
				cu_mic_ctx.sine_phase += step;
				if (cu_mic_ctx.sine_phase >= (2.0 * 3.14159265358979323846)){
					cu_mic_ctx.sine_phase -= (2.0 * 3.14159265358979323846);
				}
			}
		}else if ((cu_mic_ctx.source == CU_MIC_SRC_WAV) && (cu_mic_ctx.wav_samples != NULL) && (cu_mic_ctx.wav_count > 0U)){
			const double step = (double)cu_mic_ctx.wav_rate / (double)CU_MIC_SAMPLE_RATE;
			for (i = 0U; i < count; ++i){
				auint idx0 = (auint)cu_mic_ctx.wav_pos % cu_mic_ctx.wav_count;
				auint idx1 = (idx0 + 1U) % cu_mic_ctx.wav_count;
				double frac = cu_mic_ctx.wav_pos - floor(cu_mic_ctx.wav_pos);
				double v = ((double)cu_mic_ctx.wav_samples[idx0] * (1.0 - frac)) +
				           ((double)cu_mic_ctx.wav_samples[idx1] * frac);
				pcm[i] = (int16_t)v;
				cu_mic_ctx.wav_pos += step;
				if (cu_mic_ctx.wav_pos >= (double)cu_mic_ctx.wav_count){
					cu_mic_ctx.wav_pos -= (double)cu_mic_ctx.wav_count;
				}
			}
		}else{
			memset(pcm, 0, count * sizeof(int16_t));
		}
	}

	/* Apply host gain & track VU meter */
	for (i = 0U; i < count; ++i){
		int32_t s = pcm[i];
		uint32 mag;
		if (cu_mic_ctx.gain_pct != 100U){
			s = (s * (int32_t)cu_mic_ctx.gain_pct) / 100;
			if (s > 32767){ s = 32767; }
			else if (s < -32768){ s = -32768; }
			pcm[i] = (int16_t)s;
		}
		mag = (uint32)((s < 0) ? -s : s);
		if (mag > peak){ peak = mag; }
	}
	cu_mic_ctx.vu_pct = (auint)((peak * 100U) / 32767U);
	if (cu_mic_ctx.vu_pct > 100U){ cu_mic_ctx.vu_pct = 100U; }

	for (port = 0U; port < CU_MIC_PORTS; ++port){
		if (!active[port]){ continue; }
		for (i = 0U; i < count; ++i){
			cu_mic_port_push_sample(&cu_mic_ctx.port[port], pcm[i]);
		}
	}
}

void cu_mic_ubus_begin(auint port)
{
	if (port >= CU_MIC_PORTS){ return; }
	cu_mic_port_reset_bus(&cu_mic_ctx.port[port]);
}

auint cu_mic_ubus_peek_tx(auint port)
{
	if (port >= CU_MIC_PORTS){ return 0xFFU; }
	return (auint)cu_mic_ctx.port[port].bus_tx_next;
}

boole cu_mic_ubus_on_byte(auint port, uint8 rx_byte)
{
	cu_mic_port_t* p;

	if (port >= CU_MIC_PORTS){ return FALSE; }
	p = &cu_mic_ctx.port[port];

	switch (p->bus_state){
		case CU_MIC_BUS_WAIT_CMD:
			if ((rx_byte & UZEMIC_WIRE_CLASS_MASK) != UZEMIC_WIRE_CLASS_VALUE){
				cu_mic_port_reset_bus(p);
				return FALSE;
			}
			switch (rx_byte){
				case UZEMIC_CMD_PROBE:
					cu_mic_ctx.host_requested = TRUE;
					if ((cu_mic_ctx.source == CU_MIC_SRC_HOST) && cu_mic_ctx.allow_host_audio &&
					    (cu_mic_ctx.consent == CU_MIC_CONSENT_UNASKED) && (cu_mic_ctx.consent_cb != NULL)){
						cu_mic_ctx.consent_cb();
					}
					p->bus_state = CU_MIC_BUS_PROBE_STATUS;
					p->bus_tx_next = UZEMIC_DEVICE_ID;
					return TRUE;

				case UZEMIC_CMD_READ:
					cu_mic_ctx.host_requested = TRUE;
					if ((cu_mic_ctx.source == CU_MIC_SRC_HOST) && cu_mic_ctx.allow_host_audio &&
					    (cu_mic_ctx.consent == CU_MIC_CONSENT_UNASKED) && (cu_mic_ctx.consent_cb != NULL)){
						cu_mic_ctx.consent_cb();
					}
					p->bus_tx_next = p->flags;
					p->flags &= (uint8)~(UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_OVERFLOW);
					p->bus_state = CU_MIC_BUS_READ_LEN;
					return TRUE;

				case UZEMIC_CMD_CONFIG:
					cu_mic_ctx.host_requested = TRUE;
					if ((cu_mic_ctx.source == CU_MIC_SRC_HOST) && cu_mic_ctx.allow_host_audio &&
					    (cu_mic_ctx.consent == CU_MIC_CONSENT_UNASKED) && (cu_mic_ctx.consent_cb != NULL)){
						cu_mic_ctx.consent_cb();
					}
					p->bus_state = CU_MIC_BUS_CFG_RECV;
					p->bus_tx_next = 0xFFU;
					return TRUE;

				case UZEMIC_CMD_END:
				default:
					cu_mic_port_reset_bus(p);
					return FALSE;
			}

		case CU_MIC_BUS_PROBE_STATUS:
			p->bus_tx_next = p->flags;
			p->bus_state = CU_MIC_BUS_DONE;
			return TRUE;

		case CU_MIC_BUS_READ_LEN: {
			uint8 avail;
			if (rx_byte == UZEMIC_CMD_END){
				cu_mic_port_reset_bus(p);
				return FALSE;
			}
			avail = (uint8)(p->wr - p->rd);
			if ((p->cfg_byte & UZEMIC_CFG_BRR2) != 0U){
				if (avail > UZEMIC_BRR2_MAX_BURST){ avail = UZEMIC_BRR2_MAX_BURST; }
				avail = (uint8)((avail / UZEMIC_BRR2_BLOCK_BYTES) * UZEMIC_BRR2_BLOCK_BYTES);
			}else if (avail > UZEMIC_MAX_BURST_BYTES){
				avail = UZEMIC_MAX_BURST_BYTES;
			}
			p->bus_remaining = avail;
			p->bus_tx_next = avail;
			p->bus_state = (avail > 0U) ? CU_MIC_BUS_READ_DATA : CU_MIC_BUS_DONE;
			return TRUE;
		}

		case CU_MIC_BUS_READ_DATA: {
			uint8 b;
			if ((rx_byte == UZEMIC_CMD_END) || (p->bus_remaining == 0U)){
				cu_mic_port_reset_bus(p);
				return FALSE;
			}
			if (p->wr != p->rd){
				b = p->ring[p->rd++];
			}else{
				b = 0U;
			}
			p->bus_remaining--;
			p->bus_tx_next = b;
			if (p->bus_remaining == 0U){
				p->bus_state = CU_MIC_BUS_DONE;
			}
			return TRUE;
		}

		case CU_MIC_BUS_CFG_RECV:
			p->cfg_byte = (uint8)(rx_byte & (uint8)~UZEMIC_CFG_RESET_BUF);
			if ((rx_byte & UZEMIC_CFG_RESET_BUF) != 0U){
				cu_mic_port_reset_audio(p);
			}else{
				p->flags &= (uint8)~(UZEMIC_FLAG_PCM8 | UZEMIC_FLAG_BRR2 | UZEMIC_FLAG_RATE_HALF);
				if ((p->cfg_byte & UZEMIC_CFG_BRR2) != 0U){ p->flags |= UZEMIC_FLAG_BRR2; }
				else if ((p->cfg_byte & UZEMIC_CFG_PCM8) != 0U){ p->flags |= UZEMIC_FLAG_PCM8; }
				if ((p->cfg_byte & UZEMIC_CFG_RATE_MASK) == UZEMIC_CFG_RATE_3933){ p->flags |= UZEMIC_FLAG_RATE_HALF; }
			}
			p->bus_tx_next = UZEMIC_DEVICE_ID;
			p->bus_state = CU_MIC_BUS_DONE;
			return TRUE;

		case CU_MIC_BUS_DONE:
		default:
			cu_mic_port_reset_bus(p);
			return FALSE;
	}
}

void cu_mic_set_disabled(boole disabled)
{
	cu_mic_ctx.disabled = disabled ? TRUE : FALSE;
	if (cu_mic_ctx.disabled){
		cu_mic_host_close_backend();
		cu_mic_ctx.vu_pct = 0U;
	}
}

boole cu_mic_is_disabled(void)
{
	return cu_mic_ctx.disabled;
}

void cu_mic_set_policy_attached(boole attached)
{
	cu_mic_ctx.policy_attached = attached ? TRUE : FALSE;
	if (!cu_mic_any_port_attached()){
		cu_mic_host_close_backend();
		cu_mic_ctx.vu_pct = 0U;
	}
}

boole cu_mic_get_policy_attached(void)
{
	return cu_mic_ctx.policy_attached;
}

void cu_mic_set_consent(cu_mic_consent_t consent)
{
	cu_mic_ctx.consent = consent;
	if (consent != CU_MIC_CONSENT_ALLOWED){
		cu_mic_host_close_backend();
		cu_mic_ctx.vu_pct = 0U;
	}
}

cu_mic_consent_t cu_mic_get_consent(void)
{
	return cu_mic_ctx.consent;
}

void cu_mic_set_consent_hook(cu_mic_consent_cb_t cb)
{
	cu_mic_ctx.consent_cb = cb;
}

void cu_mic_set_muted(boole muted)
{
	cu_mic_ctx.muted = muted ? TRUE : FALSE;
	if (cu_mic_ctx.muted){
		cu_mic_host_close_backend();
		cu_mic_ctx.vu_pct = 0U;
	}
}

boole cu_mic_get_muted(void)
{
	return cu_mic_ctx.muted;
}

void cu_mic_set_paused(boole paused)
{
	boole next = paused ? TRUE : FALSE;
	if (cu_mic_ctx.paused == next){ return; }
	cu_mic_ctx.paused = next;
#if CU_MIC_HAVE_SDL2_CAPTURE
	if (cu_mic_ctx.sdl_dev != 0U){
		cu_mic_sdl_set_paused(next);
	}
#endif
	if (next){
		cu_mic_ctx.vu_pct = 0U;
	}
}

boole cu_mic_has_rom_requested(void)
{
	return cu_mic_ctx.host_requested;
}

void cu_mic_set_ptt_pressed(boole pressed)
{
	cu_mic_ctx.ptt_pressed = pressed ? TRUE : FALSE;
}

boole cu_mic_get_ptt_pressed(void)
{
	return cu_mic_ctx.ptt_pressed;
}

void cu_mic_set_source(cu_mic_source_t src)
{
	if ((auint)src > (auint)CU_MIC_SRC_SILENCE){ src = CU_MIC_SRC_HOST; }
	cu_mic_ctx.source = src;
	if (src == CU_MIC_SRC_WAV && cu_mic_ctx.wav_samples == NULL && cu_mic_ctx.wav_path[0] != 0){
		(void)cu_mic_wav_load(cu_mic_ctx.wav_path);
	}
	if (src != CU_MIC_SRC_HOST){
		cu_mic_host_close_backend();
	}
}

cu_mic_source_t cu_mic_get_source(void)
{
	return cu_mic_ctx.source;
}

char const* cu_mic_source_name(cu_mic_source_t src)
{
	switch (src){
		case CU_MIC_SRC_HOST:    return "HOST MIC";
		case CU_MIC_SRC_SINE:    return "SINE 440HZ";
		case CU_MIC_SRC_WAV:     return "WAV FILE";
		case CU_MIC_SRC_SILENCE: return "SILENCE";
		default:                 return "UNKNOWN";
	}
}

void cu_mic_set_host_device(char const* dev_name)
{
	cu_mic_copy_str(cu_mic_ctx.host_dev_name, sizeof(cu_mic_ctx.host_dev_name), dev_name);
#if CU_MIC_HAVE_SDL2_CAPTURE
	if (cu_mic_ctx.sdl_dev != 0U){
		cu_mic_sdl_close();
	}
#endif
}

char const* cu_mic_get_host_device(void)
{
	return cu_mic_ctx.host_dev_name;
}

auint cu_mic_get_host_device_count(void)
{
#if CU_MIC_HAVE_SDL2_CAPTURE
	int n;
	if (!cu_mic_ctx.allow_host_audio){ return 0U; }
	if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0U){
		if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0){ return 0U; }
	}
	n = SDL_GetNumAudioDevices(1);
	return (n > 0) ? (auint)n : 0U;
#else
	return 0U;
#endif
}

char const* cu_mic_get_host_device_name(auint index)
{
#if CU_MIC_HAVE_SDL2_CAPTURE
	char const* s;
	if (!cu_mic_ctx.allow_host_audio){ return NULL; }
	s = SDL_GetAudioDeviceName((int)index, 1);
	return s;
#else
	(void)index;
	return NULL;
#endif
}

boole cu_mic_set_wav_path(char const* path)
{
	cu_mic_copy_str(cu_mic_ctx.wav_path, sizeof(cu_mic_ctx.wav_path), path);
	if (cu_mic_ctx.wav_path[0] == 0){
		cu_mic_wav_free();
		return TRUE;
	}
	return cu_mic_wav_load(cu_mic_ctx.wav_path);
}

char const* cu_mic_get_wav_path(void)
{
	return cu_mic_ctx.wav_path;
}

void cu_mic_set_ptt_only(boole ptt_only)
{
	auint i;
	cu_mic_ctx.ptt_only_default = ptt_only ? TRUE : FALSE;
	for (i = 0U; i < CU_MIC_PORTS; ++i){
		if (cu_mic_ctx.ptt_only_default){
			cu_mic_ctx.port[i].cfg_byte |= UZEMIC_CFG_PTT_ONLY;
		}else{
			cu_mic_ctx.port[i].cfg_byte &= (uint8)~UZEMIC_CFG_PTT_ONLY;
		}
	}
}

boole cu_mic_get_ptt_only(void)
{
	return cu_mic_ctx.ptt_only_default;
}

void cu_mic_set_vad_enabled(boole enabled)
{
	auint i;
	cu_mic_ctx.vad_default = enabled ? TRUE : FALSE;
	for (i = 0U; i < CU_MIC_PORTS; ++i){
		if (cu_mic_ctx.vad_default){
			cu_mic_ctx.port[i].cfg_byte |= UZEMIC_CFG_VAD_EN;
		}else{
			cu_mic_ctx.port[i].cfg_byte &= (uint8)~UZEMIC_CFG_VAD_EN;
		}
	}
}

boole cu_mic_get_vad_enabled(void)
{
	return cu_mic_ctx.vad_default;
}

void cu_mic_set_gain_pct(auint pct)
{
	if (pct > 400U){ pct = 400U; }
	cu_mic_ctx.gain_pct = pct;
}

auint cu_mic_get_gain_pct(void)
{
	return cu_mic_ctx.gain_pct;
}

auint cu_mic_get_vu_pct(void)
{
	return cu_mic_ctx.vu_pct;
}

auint cu_mic_get_port_ring_used(auint port)
{
	if (port >= CU_MIC_PORTS){ return 0U; }
	return (auint)(uint8)(cu_mic_ctx.port[port].wr - cu_mic_ctx.port[port].rd);
}

uint8 cu_mic_get_port_flags(auint port)
{
	if (port >= CU_MIC_PORTS){ return 0U; }
	return cu_mic_ctx.port[port].flags;
}

boole cu_mic_is_host_open(void)
{
#if CU_MIC_HAVE_SDL2_CAPTURE
	return (cu_mic_ctx.sdl_dev != 0U) ? TRUE : FALSE;
#elif CU_MIC_HAVE_WEB_CAPTURE
	return cu_mic_ctx.web_live;
#else
	return FALSE;
#endif
}

boole cu_mic_is_host_capturing(void)
{
	if (!cu_mic_ctx.initialized || cu_mic_ctx.disabled){ return FALSE; }
	if ((cu_mic_ctx.source != CU_MIC_SRC_HOST) || (cu_mic_ctx.consent != CU_MIC_CONSENT_ALLOWED)){ return FALSE; }
	if (cu_mic_ctx.muted || cu_mic_ctx.paused){ return FALSE; }
	return cu_mic_is_host_open();
}

char const* cu_mic_get_host_status(void)
{
	if (cu_mic_ctx.disabled){ return "DISABLED"; }
	if (cu_mic_ctx.muted){ return "MUTED"; }
	if (cu_mic_ctx.consent == CU_MIC_CONSENT_DENIED){ return "DENIED (SESSION)"; }
#if CU_MIC_HAVE_SDL2_CAPTURE
	if ((cu_mic_ctx.sdl_dev == 0U) && (cu_mic_ctx.consent == CU_MIC_CONSENT_UNASKED)){
		return cu_mic_ctx.host_requested ? "AWAITING CONSENT" : "STANDBY (PROMPT ON USE)";
	}
	return cu_mic_ctx.sdl_status[0] ? cu_mic_ctx.sdl_status : "CLOSED";
#elif CU_MIC_HAVE_WEB_CAPTURE
	if (!cu_mic_ctx.web_started && !cu_mic_ctx.web_live && (cu_mic_ctx.consent == CU_MIC_CONSENT_UNASKED)){
		return cu_mic_ctx.host_requested ? "AWAITING CONSENT" : "STANDBY (PROMPT ON USE)";
	}
	return cu_mic_ctx.web_status[0] ? cu_mic_ctx.web_status : "IDLE";
#else
	return "UNSUPPORTED";
#endif
}
