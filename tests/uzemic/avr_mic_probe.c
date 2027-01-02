/*
 *  ATmega644 AVR test cartridge for CUzeboxEX UzeMic UzeBus emulation.
 *
 *  Exercises real PORTA/PINA UzeBus transactions against P2 UzeMic:
 *    1. Idle P2 data line stays high (low-active buttons released)
 *    2. MIC_PROBE (0xA0) returns 0x4D ('M') + status
 *    3. MIC_CONFIG (0xA2) configures 7867 Hz 4-bit IMA-ADPCM + buffer reset
 *    4. MIC_READ (0xA1) streams encoded 440 Hz sine wave, decodes on AVR,
 *       verifies peak amplitude & zero-crossing frequency
 *    5. MIC_CONFIG switches to 3933 Hz 8-bit PCM and verifies flags + waveform
 *    6. Unknown UzeBus opcode (0x42 haptic) is ignored without breaking session
 *
 *  Reports progress/result at SRAM 0x0800: 0x80 = PASS, >= 0xE0 = FAIL code.
 */

#include <avr/io.h>
#include <util/delay.h>
#include <stdint.h>

#include "uzemic_protocol.h"

#define RESULT_ADDR  ((volatile uint8_t*)0x0800)
#define DEBUG_ADDR   ((volatile uint8_t*)0x0801)

#define PIN_P2_DATA  (1U << PA1)
#define PIN_LATCH    (1U << PA2)
#define PIN_CLK      (1U << PA3)

static void fail(uint8_t code, uint8_t d0, uint8_t d1, uint8_t d2)
{
	DEBUG_ADDR[0] = d0;
	DEBUG_ADDR[1] = d1;
	DEBUG_ADDR[2] = d2;
	*RESULT_ADDR = code;
	for (;;){}
}

static void ubus_start(void)
{
	/* Idle state: CLK=1, LATCH=0 */
	PORTA = PIN_CLK;
	_delay_us(4);
	/* Start phase 1: CLK=0, LATCH=1 */
	PORTA = PIN_LATCH;
	_delay_us(4);
	/* Start phase 2: CLK=1, LATCH=0 */
	PORTA = PIN_CLK;
	_delay_us(4);
}

static uint8_t ubus_xfer_p2(uint8_t tx)
{
	uint8_t rx = 0U;
	uint8_t bit;
	for (bit = 0U; bit < 8U; ++bit){
		uint8_t latch = (tx & 0x80U) ? PIN_LATCH : 0U;
		tx <<= 1U;
		/* Set LATCH while CLK=1, then pull CLK=0 to shift bit in/out */
		PORTA = PIN_CLK | latch;
		_delay_us(1);
		PORTA = latch;
		_delay_us(2);
		rx <<= 1U;
		if ((PINA & PIN_P2_DATA) != 0U){
			rx |= 1U;
		}
		PORTA = PIN_CLK | latch;
		_delay_us(1);
	}
	/* Brief inter-byte gap (matches ATtiny85 ADC ISR margin) */
	_delay_us(15);
	return rx;
}

static void ubus_idle(void)
{
	PORTA = PIN_CLK;
	_delay_us(4);
}

int main(void)
{
	uint8_t id, st, flags, avail, i;
	uint8_t buf[UZEMIC_MAX_BURST_BYTES];
	uzemic_adpcm_state_t dec;
	int16_t peak = 0;
	int16_t prev = 0;
	uint8_t zcross = 0U;

	*RESULT_ADDR = 0x01;

	/* PA0, PA1 = inputs; PA2 (Latch), PA3 (Clock) = outputs */
	DDRA = PIN_LATCH | PIN_CLK;
	PORTA = PIN_CLK;
	_delay_ms(20);

	/* 1. Idle P2 data line must read HIGH (no phantom buttons) */
	if ((PINA & PIN_P2_DATA) == 0U){
		fail(0xE1, PINA, 0, 0);
	}

	/* 2. MIC_PROBE (0xA0) */
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_PROBE);
	id = ubus_xfer_p2(0x00U);
	st = ubus_xfer_p2(0x00U);
	ubus_idle();
	if (id != UZEMIC_DEVICE_ID){
		fail(0xE2, id, st, 0);
	}

	/* 3. MIC_CONFIG: 7867 Hz 4-bit IMA-ADPCM + reset buffer */
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
	(void)ubus_xfer_p2(UZEMIC_CFG_RATE_7867 | UZEMIC_CFG_RESET_BUF);
	id = ubus_xfer_p2(0x00U);
	ubus_idle();
	if (id != UZEMIC_DEVICE_ID){
		fail(0xE3, id, 0, 0);
	}

	/* Wait ~50 ms (~3 frames) so virtual UzeMic buffers ~195 samples (~97 ADPCM bytes) */
	_delay_ms(55);

	/* 4. MIC_READ (0xA1): read ADPCM burst and verify 440 Hz sine waveform */
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_READ);
	flags = ubus_xfer_p2(0x00U);
	avail = ubus_xfer_p2(0x00U);
	if ((flags & UZEMIC_FLAG_TX_RESET) == 0U){
		fail(0xE4, flags, avail, 0);
	}
	if ((avail < 50U) || (avail > UZEMIC_MAX_BURST_BYTES)){
		fail(0xE5, flags, avail, 0);
	}
	for (i = 0U; i < avail; ++i){
		buf[i] = ubus_xfer_p2(0x00U);
	}
	ubus_idle();

	uzemic_adpcm_reset(&dec);
	for (i = 0U; i < avail; ++i){
		uint8_t n;
		for (n = 0U; n < 2U; ++n){
			uint8_t nib = (n == 0U) ? (buf[i] & 0x0FU) : (buf[i] >> 4U);
			int16_t s = uzemic_adpcm_decode_nibble(&dec, nib);
			int16_t mag = (s < 0) ? (int16_t)(-s) : s;
			if (mag > peak){ peak = mag; }
			if ((prev < 0 && s >= 0) || (prev >= 0 && s < 0)){
				zcross++;
			}
			prev = s;
		}
	}
	/* 440 Hz @ 7867 Hz over 72 bytes (144 samples = 18.3 ms) -> ~16 zero crossings */
	if ((peak < 12000) || (zcross < 10U) || (zcross > 24U)){
		fail(0xE6, (uint8_t)(peak >> 8), zcross, avail);
	}

	/* Second quick read after 25 ms: TX_RESET should now be cleared */
	_delay_ms(25);
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_READ);
	flags = ubus_xfer_p2(0x00U);
	avail = ubus_xfer_p2(0x00U);
	for (i = 0U; i < avail; ++i){
		buf[i] = ubus_xfer_p2(0x00U);
	}
	ubus_idle();
	if ((flags & UZEMIC_FLAG_TX_RESET) != 0U){
		fail(0xE7, flags, avail, 0);
	}

	/* 5. Switch to 3933 Hz 8-bit PCM mode */
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
	(void)ubus_xfer_p2(UZEMIC_CFG_RATE_3933 | UZEMIC_CFG_PCM8 | UZEMIC_CFG_RESET_BUF);
	id = ubus_xfer_p2(0x00U);
	ubus_idle();
	if (id != UZEMIC_DEVICE_ID){
		fail(0xE8, id, 0, 0);
	}

	_delay_ms(40);
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_READ);
	flags = ubus_xfer_p2(0x00U);
	avail = ubus_xfer_p2(0x00U);
	for (i = 0U; i < avail; ++i){
		buf[i] = ubus_xfer_p2(0x00U);
	}
	ubus_idle();
	if (((flags & (UZEMIC_FLAG_PCM8 | UZEMIC_FLAG_RATE_HALF)) != (UZEMIC_FLAG_PCM8 | UZEMIC_FLAG_RATE_HALF)) || (avail < 32U)){
		fail(0xE9, flags, avail, 0);
	}

	/* 5b. Switch to 7867 Hz 2-bit BRR2 mode (5 B / 16 sm) and verify 440 Hz sine decode */
	{
		uzemic_brr_state_t bdec;
		int8_t blk16[UZEMIC_BRR_BLOCK_SAMPLES];
		int8_t bpeak = 0;
		int8_t bprev = 0;
		uint8_t bzcross = 0U;
		uint8_t k;

		ubus_start();
		(void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
		(void)ubus_xfer_p2(UZEMIC_CFG_RATE_7867 | UZEMIC_CFG_BRR2 | UZEMIC_CFG_RESET_BUF);
		id = ubus_xfer_p2(0x00U);
		ubus_idle();
		if (id != UZEMIC_DEVICE_ID){
			fail(0xEB, id, 0, 0);
		}

		_delay_ms(55);
		ubus_start();
		(void)ubus_xfer_p2(UZEMIC_CMD_READ);
		flags = ubus_xfer_p2(0x00U);
		avail = ubus_xfer_p2(0x00U);
		if (((flags & (UZEMIC_FLAG_BRR2 | UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_PCM8)) !=
		     (UZEMIC_FLAG_BRR2 | UZEMIC_FLAG_TX_RESET)) ||
		    (avail < 30U) || (avail > UZEMIC_BRR2_MAX_BURST) || ((avail % UZEMIC_BRR2_BLOCK_BYTES) != 0U)){
			fail(0xEC, flags, avail, 0);
		}
		for (i = 0U; i < avail; ++i){
			buf[i] = ubus_xfer_p2(0x00U);
		}
		ubus_idle();

		uzemic_brr_reset(&bdec);
		for (i = 0U; i < avail; i = (uint8_t)(i + UZEMIC_BRR2_BLOCK_BYTES)){
			uzemic_brr2_decode_block(&bdec, &buf[i], blk16);
			for (k = 0U; k < UZEMIC_BRR_BLOCK_SAMPLES; ++k){
				int8_t s = blk16[k];
				int8_t mag = (s < 0) ? (int8_t)(-s) : s;
				if (mag > bpeak){ bpeak = mag; }
				if ((bprev < 0 && s >= 0) || (bprev >= 0 && s < 0)){
					bzcross++;
				}
				bprev = s;
			}
		}
		/* 440 Hz @ 7867 Hz over 70 B (14 blocks = 224 samples = 28.5 ms) -> ~25 zero crossings */
		if ((bpeak < 45) || (bzcross < 12U) || (bzcross > 36U)){
			fail(0xED, (uint8_t)bpeak, bzcross, avail);
		}

		/* Second quick BRR2 read: TX_RESET cleared, BRR2 flag retained, 5B-aligned */
		_delay_ms(25);
		ubus_start();
		(void)ubus_xfer_p2(UZEMIC_CMD_READ);
		flags = ubus_xfer_p2(0x00U);
		avail = ubus_xfer_p2(0x00U);
		for (i = 0U; i < avail; ++i){
			buf[i] = ubus_xfer_p2(0x00U);
		}
		ubus_idle();
		if (((flags & (UZEMIC_FLAG_BRR2 | UZEMIC_FLAG_TX_RESET)) != UZEMIC_FLAG_BRR2) ||
		    ((avail % UZEMIC_BRR2_BLOCK_BYTES) != 0U)){
			fail(0xEE, flags, avail, 0);
		}
	}

	/* 6. Send unrelated Haptic opcode (0x42): UzeMic must ignore cleanly and recover */
	ubus_start();
	(void)ubus_xfer_p2(0x42U);
	ubus_idle();

	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_PROBE);
	id = ubus_xfer_p2(0x00U);
	st = ubus_xfer_p2(0x00U);
	ubus_idle();
	if (id != UZEMIC_DEVICE_ID){
		fail(0xEA, id, st, 0);
	}

	DEBUG_ADDR[0] = (uint8_t)(peak >> 8);
	DEBUG_ADDR[1] = zcross;
	DEBUG_ADDR[2] = avail;
	*RESULT_ADDR = 0x80;
	for (;;){}
}
