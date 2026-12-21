/*
 *  UzeMic shared UzeBus wire protocol & 4-bit IMA-ADPCM codec
 *
 *  Portable across both the ATtiny85 peripheral firmware (__AVR__) and the
 *  CUzeboxEX virtual input device so emulator tests match hardware bit-for-bit.
 *
 *  UzeBus opcode allocation:
 *    - 0x00..0x03, 0x7F : PS/2 keyboard dongle
 *    - 0x40..0x7E       : Haptics (0b01iiiMm0)
 *    - 0xA0..0xAF       : UzeMic  (0b1010xxxx) -- collision-free with both!
 */

#ifndef UZEMIC_PROTOCOL_H
#define UZEMIC_PROTOCOL_H

#include <stdint.h>

#ifdef __AVR__
#include <avr/pgmspace.h>
#endif

/* UzeBus class/command definitions (0xA0..0xAF) */
#define UZEMIC_WIRE_CLASS_MASK   0xF0U
#define UZEMIC_WIRE_CLASS_VALUE  0xA0U

#define UZEMIC_CMD_PROBE         0xA0U  /* Reply: [UZEMIC_DEVICE_ID] [STATUS] */
#define UZEMIC_CMD_READ          0xA1U  /* Reply: [FLAGS] [AVAIL_LEN] [DATA...] */
#define UZEMIC_CMD_CONFIG        0xA2U  /* Host sends [CFG_BYTE], reply: [UZEMIC_DEVICE_ID] */
#define UZEMIC_CMD_END           0xAFU  /* End session & tri-state DO */

#define UZEMIC_DEVICE_ID         0x4DU  /* 'M' */
#define UZEMIC_MAX_BURST_BYTES   72U    /* Fits cleanly in a single VBLANK + UART frame */

/* Status / MIC_READ FLAGS byte (aligned with UzeNet VOICE_TICK.FLAGS) */
#define UZEMIC_FLAG_TX_RESET     0x01U  /* Encoder state reset at start of talkspurt */
#define UZEMIC_FLAG_HAS_STATE    0x02U  /* Reserved: payload begins with 3B ADPCM state */
#define UZEMIC_FLAG_PTT_ACTIVE   0x04U  /* Physical PTT button or host PTT hotkey held */
#define UZEMIC_FLAG_VAD_ACTIVE   0x08U  /* Voice activity gate currently open */
#define UZEMIC_FLAG_OVERFLOW     0x10U  /* Ring buffer overflowed since last read */
#define UZEMIC_FLAG_PCM8         0x20U  /* Active codec is 8-bit signed PCM (else 4-bit ADPCM) */
#define UZEMIC_FLAG_RATE_HALF    0x40U  /* Active rate is quarter-HSYNC (~3933 Hz, else ~7867 Hz) */

/* MIC_CONFIG byte */
#define UZEMIC_CFG_RATE_MASK     0x03U  /* 0 = ~7867 Hz (div2), 1 = ~3933 Hz (div4) */
#define UZEMIC_CFG_RATE_7867     0x00U
#define UZEMIC_CFG_RATE_3933     0x01U
#define UZEMIC_CFG_PCM8          0x04U  /* 0 = 4-bit IMA-ADPCM, 1 = 8-bit signed PCM */
#define UZEMIC_CFG_VAD_EN        0x08U  /* Enable energy silence gate */
#define UZEMIC_CFG_PTT_ONLY      0x10U  /* Stream only when PTT is held */
#define UZEMIC_CFG_RESET_BUF     0x20U  /* One-shot: flush ring buffer & reset ADPCM state */

/* Standard IMA-ADPCM tables (Intel/DVI). Low nibble = sample 0, high nibble = sample 1. */
typedef struct{
	int16_t pred;
	uint8_t step_index;
} uzemic_adpcm_state_t;

#ifdef __AVR__
static const int8_t uzemic_adpcm_index_table[16] PROGMEM = {
	-1, -1, -1, -1, 2, 4, 6, 8,
	-1, -1, -1, -1, 2, 4, 6, 8
};

static const uint16_t uzemic_adpcm_step_table[89] PROGMEM = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
	19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
	50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
	130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
	337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
	876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
	2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
	5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
	15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static inline int8_t uzemic_read_index_delta(uint8_t nibble)
{
	return (int8_t)pgm_read_byte(&uzemic_adpcm_index_table[nibble & 0x0FU]);
}

static inline uint16_t uzemic_read_step(uint8_t idx)
{
	return pgm_read_word(&uzemic_adpcm_step_table[idx]);
}
#else
static const int8_t uzemic_adpcm_index_table[16] = {
	-1, -1, -1, -1, 2, 4, 6, 8,
	-1, -1, -1, -1, 2, 4, 6, 8
};

static const uint16_t uzemic_adpcm_step_table[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
	19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
	50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
	130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
	337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
	876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
	2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
	5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
	15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static inline int8_t uzemic_read_index_delta(uint8_t nibble)
{
	return uzemic_adpcm_index_table[nibble & 0x0FU];
}

static inline uint16_t uzemic_read_step(uint8_t idx)
{
	return uzemic_adpcm_step_table[idx];
}
#endif

static inline void uzemic_adpcm_reset(uzemic_adpcm_state_t* st)
{
	st->pred = 0;
	st->step_index = 0U;
}

static inline uint8_t uzemic_adpcm_encode_nibble(uzemic_adpcm_state_t* st, int16_t sample)
{
	int32_t diff = (int32_t)sample - (int32_t)st->pred;
	uint8_t sign = 0U;
	uint16_t step = uzemic_read_step(st->step_index);
	uint8_t delta = 0U;
	int32_t vpdiff = (int32_t)(step >> 3U);
	int32_t pred;
	int16_t idx;

	if (diff < 0){
		sign = 8U;
		diff = -diff;
	}
	if (diff >= (int32_t)step){
		delta |= 4U;
		diff -= (int32_t)step;
		vpdiff += (int32_t)step;
	}
	step >>= 1U;
	if (diff >= (int32_t)step){
		delta |= 2U;
		diff -= (int32_t)step;
		vpdiff += (int32_t)step;
	}
	step >>= 1U;
	if (diff >= (int32_t)step){
		delta |= 1U;
		vpdiff += (int32_t)step;
	}

	pred = (int32_t)st->pred + (sign ? -vpdiff : vpdiff);
	if (pred > 32767){ pred = 32767; }
	else if (pred < -32768){ pred = -32768; }
	st->pred = (int16_t)pred;

	delta |= sign;
	idx = (int16_t)st->step_index + (int16_t)uzemic_read_index_delta(delta);
	if (idx < 0){ idx = 0; }
	else if (idx > 88){ idx = 88; }
	st->step_index = (uint8_t)idx;

	return delta;
}

static inline int16_t uzemic_adpcm_decode_nibble(uzemic_adpcm_state_t* st, uint8_t nibble)
{
	uint8_t delta = nibble & 0x0FU;
	uint16_t step = uzemic_read_step(st->step_index);
	int32_t vpdiff = (int32_t)(step >> 3U);
	int32_t pred;
	int16_t idx;

	if ((delta & 4U) != 0U){ vpdiff += (int32_t)step; }
	if ((delta & 2U) != 0U){ vpdiff += (int32_t)(step >> 1U); }
	if ((delta & 1U) != 0U){ vpdiff += (int32_t)(step >> 2U); }

	pred = (int32_t)st->pred + ((delta & 8U) ? -vpdiff : vpdiff);
	if (pred > 32767){ pred = 32767; }
	else if (pred < -32768){ pred = -32768; }
	st->pred = (int16_t)pred;

	idx = (int16_t)st->step_index + (int16_t)uzemic_read_index_delta(delta);
	if (idx < 0){ idx = 0; }
	else if (idx > 88){ idx = 88; }
	st->step_index = (uint8_t)idx;

	return st->pred;
}

#endif /* UZEMIC_PROTOCOL_H */
