/*
 *  UzeMic shared UzeBus wire protocol & audio codecs (IMA-ADPCM4, PCM8, BRR2/BRR3)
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
#define UZEMIC_FLAG_PCM8         0x20U  /* Active codec is 8-bit signed PCM (else ADPCM4/BRR2) */
#define UZEMIC_FLAG_RATE_HALF    0x40U  /* Active rate is quarter-HSYNC (~3933 Hz, else ~7867 Hz) */
#define UZEMIC_FLAG_BRR2         0x80U  /* Active codec is 2-bit BRR2 (5 B / 16 sm, 2.50 bps) */

/* MIC_CONFIG byte */
#define UZEMIC_CFG_RATE_MASK     0x03U  /* 0 = ~7867 Hz (div2), 1 = ~3933 Hz (div4) */
#define UZEMIC_CFG_RATE_7867     0x00U
#define UZEMIC_CFG_RATE_3933     0x01U
#define UZEMIC_CFG_PCM8          0x04U  /* 0 = 4-bit IMA-ADPCM, 1 = 8-bit signed PCM */
#define UZEMIC_CFG_VAD_EN        0x08U  /* Enable energy silence gate */
#define UZEMIC_CFG_PTT_ONLY      0x10U  /* Stream only when PTT is held */
#define UZEMIC_CFG_RESET_BUF     0x20U  /* One-shot: flush ring buffer & reset encoder state */
#define UZEMIC_CFG_BRR2          0x40U  /* Select 2-bit BRR2-f01 (5 B / 16 sm); overrides PCM8 */

#define UZEMIC_CFG_CODEC_MASK    (UZEMIC_CFG_PCM8 | UZEMIC_CFG_BRR2)
#define UZEMIC_CFG_CODEC_IMA4    0x00U
#define UZEMIC_CFG_CODEC_PCM8    UZEMIC_CFG_PCM8
#define UZEMIC_CFG_CODEC_BRR2    UZEMIC_CFG_BRR2

#define UZEMIC_BRR_BLOCK_SAMPLES 16U
#define UZEMIC_BRR2_BLOCK_BYTES  5U
#define UZEMIC_BRR3_BLOCK_BYTES  7U
#define UZEMIC_BRR2_MAX_BURST    70U    /* 14 whole 5 B blocks <= UZEMIC_MAX_BURST_BYTES (72) */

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

/* =========================================================================
 * Canonical UzeMic / UzeNet Voice BRR2 (5 B / 16 sm) & BRR3 (7 B / 16 sm)
 *
 * Block header byte: [ step_6bit (bits 7..2) | filt_2bit (bits 1..0) ]
 *   step == 0 : exact silence (f0) or noiseless IIR ring-down (f1..f3)
 *   filt == 0 : pred = 0
 *   filt == 1 : pred = s1 - floor(s1 / 16)  (exact AVR 4x ASR + SUB, zero MUL)
 *   filt == 2 : pred = floor((122*s1 - 60*s2) / 64)
 *   filt == 3 : pred = floor((115*s1 - 52*s2) / 64)
 *
 * BRR2 symmetric mid-riser deltas (zero MUL, exact symmetry for step 0..63):
 *   d1 = (step + 1) >> 1;  d3 = step + d1;  codes 0..3 => {-d3, -d1, +d1, +d3}
 *   Payload bytes 1..4: 4 samples/byte, LSB-first (bits 1:0 = sm0 .. 7:6 = sm3)
 *
 * BRR3 symmetric mid-riser deltas (2+1 bitplane split, zero cross-byte straddle):
 *   m in {1,3,5,7} => d(m) = (m*step + 2) >> 2;  codes 0..7 => {-d7,-d5,-d3,-d1,+d1,+d3,+d5,+d7}
 *   Payload bytes 1..4: low 2 bits of all 16 codes (4 sm/byte, LSB-first)
 *   Payload bytes 5..6: MSB (bit 2) of all 16 codes (8 sm/byte, LSB-first)
 * ========================================================================= */
typedef struct{
	int8_t s1;
	int8_t s2;
} uzemic_brr_state_t;

#ifdef __AVR__
static const uint8_t uzemic_brr2_step_lut[16] PROGMEM = {
	0U, 1U, 2U, 3U, 4U, 5U, 7U, 9U, 12U, 16U, 21U, 27U, 35U, 45U, 55U, 63U
};

static inline uint8_t uzemic_read_brr2_step(uint8_t idx)
{
	return pgm_read_byte(&uzemic_brr2_step_lut[idx & 0x0FU]);
}
#else
static const uint8_t uzemic_brr2_step_lut[16] = {
	0U, 1U, 2U, 3U, 4U, 5U, 7U, 9U, 12U, 16U, 21U, 27U, 35U, 45U, 55U, 63U
};

static inline uint8_t uzemic_read_brr2_step(uint8_t idx)
{
	return uzemic_brr2_step_lut[idx & 0x0FU];
}
#endif

static inline void uzemic_brr_reset(uzemic_brr_state_t* st)
{
	st->s1 = 0;
	st->s2 = 0;
}

static inline int16_t uzemic_brr_pred_f1(int8_t s1)
{
	int16_t q = (s1 < 0) ? (int16_t)(-((-(int16_t)s1 + 15) >> 4))
	                     : (int16_t)((int16_t)s1 >> 4);
	return (int16_t)s1 - q;
}

static inline int16_t uzemic_brr_pred(uint8_t filt, int8_t s1, int8_t s2)
{
	switch (filt & 3U){
		case 1U:
			return uzemic_brr_pred_f1(s1);
		case 2U: {
			int16_t num = (int16_t)((int16_t)s1 * 122 - (int16_t)s2 * 60);
			return (num < 0) ? (int16_t)(-(((-num) + 63) >> 6)) : (int16_t)(num >> 6);
		}
		case 3U: {
			int16_t num = (int16_t)((int16_t)s1 * 115 - (int16_t)s2 * 52);
			return (num < 0) ? (int16_t)(-(((-num) + 63) >> 6)) : (int16_t)(num >> 6);
		}
		default:
			return 0;
	}
}

/* Zero-MUL, ATtiny85-friendly BRR2-f01 block encoder (16 signed 8-bit samples -> 5 B).
 * Uses the 16-entry quarter-octave step LUT and L1 error so ATtiny85 needs no hardware MUL.
 * Wire-identical to UN_VOICE_CODEC_BRR2 (filters f0 and f1). */
static inline void uzemic_brr2_encode_block_f01(uzemic_brr_state_t* st,
                                                const int8_t blk[16],
                                                uint8_t out5[5])
{
	int8_t s1_init = st->s1;
	uint16_t best_err = 0xFFFFU;
	uint8_t best_hdr = 0U;
	uint8_t best_pay[4] = { 0U, 0U, 0U, 0U };
	int8_t best_s1 = s1_init;
	int8_t best_s2 = st->s2;
	uint8_t filt;

	for (filt = 0U; filt < 2U; ++filt){
		uint8_t mx = 0U;
		int8_t prev = s1_init;
		uint8_t k, ti, ci;
		uint8_t cands[4];
		uint8_t nc = 0U;

		for (k = 0U; k < 16U; ++k){
			int16_t pr = filt ? uzemic_brr_pred_f1(prev) : 0;
			int16_t r = (int16_t)blk[k] - pr;
			uint8_t ar = (r < 0) ? (uint8_t)(-r) : (uint8_t)r;
			if (ar > mx){ mx = ar; }
			prev = blk[k];
		}

		ti = 0U;
		while (ti < 15U){
			uint8_t s = uzemic_read_brr2_step(ti);
			uint8_t d3 = (uint8_t)(s + ((s + 1U) >> 1U));
			if (d3 >= mx){ break; }
			ti++;
		}
		cands[nc++] = 0U;
		if (ti > 0U){ cands[nc++] = uzemic_read_brr2_step(ti); }
		if (ti > 1U){ cands[nc++] = uzemic_read_brr2_step((uint8_t)(ti - 1U)); }
		if (ti > 2U){ cands[nc++] = uzemic_read_brr2_step((uint8_t)(ti - 2U)); }

		for (ci = 0U; ci < nc; ++ci){
			uint8_t step = cands[ci];
			int16_t d1 = (int16_t)((step + 1U) >> 1U);
			int16_t d3 = (int16_t)(step + (uint8_t)d1);
			int16_t dl[4];
			int8_t ts1 = s1_init;
			int8_t ts2 = st->s2;
			uint16_t err = 0U;
			uint8_t pay[4] = { 0U, 0U, 0U, 0U };

			dl[0] = (int16_t)(-d3);
			dl[1] = (int16_t)(-d1);
			dl[2] = d1;
			dl[3] = d3;

			for (k = 0U; k < 16U; ++k){
				int16_t pr = filt ? uzemic_brr_pred_f1(ts1) : 0;
				int16_t t = (int16_t)blk[k];
				uint8_t bc = 0U;
				uint16_t be = 0xFFFFU;
				int8_t bv = (int8_t)pr;
				uint8_t c;

				for (c = 0U; c < 4U; ++c){
					int16_t v = pr + dl[c];
					int16_t diff;
					uint16_t ae;
					if (v > 127){ v = 127; }
					else if (v < -128){ v = -128; }
					diff = t - v;
					ae = (diff < 0) ? (uint16_t)(-diff) : (uint16_t)diff;
					if (ae < be){
						be = ae;
						bc = c;
						bv = (int8_t)v;
					}
				}
				err = (uint16_t)(err + be);
				if (err >= best_err){ break; }
				ts2 = ts1;
				ts1 = bv;
				pay[k >> 2U] |= (uint8_t)(bc << ((k & 3U) << 1U));
			}

			if (err < best_err){
				best_err = err;
				best_hdr = (uint8_t)((step << 2U) | filt);
				best_pay[0] = pay[0];
				best_pay[1] = pay[1];
				best_pay[2] = pay[2];
				best_pay[3] = pay[3];
				best_s1 = ts1;
				best_s2 = ts2;
				if (best_err == 0U){ goto brr2_done; }
			}
		}
	}

brr2_done:
	st->s1 = best_s1;
	st->s2 = best_s2;
	out5[0] = best_hdr;
	out5[1] = best_pay[0];
	out5[2] = best_pay[1];
	out5[3] = best_pay[2];
	out5[4] = best_pay[3];
}

/* Decode one 5-byte BRR2 block (supports all 4 filters f0..f3) -> 16 signed 8-bit samples. */
static inline void uzemic_brr2_decode_block(uzemic_brr_state_t* st,
                                            const uint8_t blk5[5],
                                            int8_t out16[16])
{
	uint8_t hdr = blk5[0];
	uint8_t step = (uint8_t)(hdr >> 2U);
	uint8_t filt = (uint8_t)(hdr & 3U);
	int16_t d1 = (int16_t)((step + 1U) >> 1U);
	int16_t d3 = (int16_t)(step + (uint8_t)d1);
	int16_t dl[4];
	int8_t s1 = st->s1;
	int8_t s2 = st->s2;
	uint8_t k;

	dl[0] = (int16_t)(-d3);
	dl[1] = (int16_t)(-d1);
	dl[2] = d1;
	dl[3] = d3;

	for (k = 0U; k < 16U; ++k){
		uint8_t c = (uint8_t)((blk5[1U + (k >> 2U)] >> ((k & 3U) << 1U)) & 3U);
		int16_t v = uzemic_brr_pred(filt, s1, s2) + dl[c];
		if (v > 127){ v = 127; }
		else if (v < -128){ v = -128; }
		s2 = s1;
		s1 = (int8_t)v;
		out16[k] = s1;
	}
	st->s1 = s1;
	st->s2 = s2;
}

/* Zero-MUL, no-clamp BRR2-f01 block decoder for UN_VOICE_CODEC_BRR2_F01 streams. */
static inline void uzemic_brr2_decode_block_f01(uzemic_brr_state_t* st,
                                                const uint8_t blk5[5],
                                                int8_t out16[16])
{
	uint8_t hdr = blk5[0];
	uint8_t step = (uint8_t)(hdr >> 2U);
	uint8_t filt = (uint8_t)(hdr & 1U);
	int8_t d1 = (int8_t)((step + 1U) >> 1U);
	int8_t d3 = (int8_t)(step + (uint8_t)d1);
	int8_t dl[4];
	int8_t s1 = st->s1;
	uint8_t k;

	dl[0] = (int8_t)(-d3);
	dl[1] = (int8_t)(-d1);
	dl[2] = d1;
	dl[3] = d3;

	for (k = 0U; k < 16U; ++k){
		uint8_t c = (uint8_t)((blk5[1U + (k >> 2U)] >> ((k & 3U) << 1U)) & 3U);
		int8_t pr = filt ? (int8_t)uzemic_brr_pred_f1(s1) : 0;
		s1 = (int8_t)(pr + dl[c]);
		out16[k] = s1;
	}
	st->s2 = out16[UZEMIC_BRR_BLOCK_SAMPLES - 2U];
	st->s1 = s1;
}

/* Decode one 7-byte BRR3 block (2+1 bitplane split, filters f0..f3) -> 16 signed 8-bit samples. */
static inline void uzemic_brr3_decode_block(uzemic_brr_state_t* st,
                                            const uint8_t blk7[7],
                                            int8_t out16[16])
{
	uint8_t hdr = blk7[0];
	uint8_t step = (uint8_t)(hdr >> 2U);
	uint8_t filt = (uint8_t)(hdr & 3U);
	int16_t d1 = (int16_t)((step + 2U) >> 2U);
	int16_t d3 = (int16_t)((3U * (uint16_t)step + 2U) >> 2U);
	int16_t d5 = (int16_t)((5U * (uint16_t)step + 2U) >> 2U);
	int16_t d7 = (int16_t)((7U * (uint16_t)step + 2U) >> 2U);
	int16_t dl[8];
	int8_t s1 = st->s1;
	int8_t s2 = st->s2;
	uint8_t k;

	dl[0] = (int16_t)(-d7); dl[1] = (int16_t)(-d5);
	dl[2] = (int16_t)(-d3); dl[3] = (int16_t)(-d1);
	dl[4] = d1;             dl[5] = d3;
	dl[6] = d5;             dl[7] = d7;

	for (k = 0U; k < 16U; ++k){
		uint8_t lo = (uint8_t)((blk7[1U + (k >> 2U)] >> ((k & 3U) << 1U)) & 3U);
		uint8_t hi = (uint8_t)((blk7[5U + (k >> 3U)] >> (k & 7U)) & 1U);
		uint8_t c = (uint8_t)(lo | (uint8_t)(hi << 2U));
		int16_t v = uzemic_brr_pred(filt, s1, s2) + dl[c];
		if (v > 127){ v = 127; }
		else if (v < -128){ v = -128; }
		s2 = s1;
		s1 = (int8_t)v;
		out16[k] = s1;
	}
	st->s1 = s1;
	st->s2 = s2;
}

#endif /* UZEMIC_PROTOCOL_H */
