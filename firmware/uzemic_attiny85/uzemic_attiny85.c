/*
 *  UzeMic ATtiny85 UzeBus Peripheral Firmware
 *
 *  Target:  ATtiny85 @ 16 MHz (internal 64 MHz PLL / 4, no external crystal)
 *           Fuses: lfuse=0xF1 (HF PLL), hfuse=0xDF (keep /RESET), efuse=0xFF
 *
 *  Pinout (8-pin DIP/SOIC, hardware USI 3-wire aligned):
 *    Pin 1 (PB5 /RESET) : ISP Reset (keep intact for reprogramming)
 *    Pin 2 (PB3 ADC3)   : Mic preamp output (e.g., MAX9814 on local 3.3V LDO)
 *    Pin 3 (PB4)        : Push-to-Talk button (active-low to GND, internal pull-up)
 *    Pin 4 (GND)        : SNES Port GND
 *    Pin 5 (PB0 DI)     : SNES Latch (Host -> Device command/config bits)
 *    Pin 6 (PB1 DO)     : SNES Data  (Device -> Host; Hi-Z unless selected!)
 *    Pin 7 (PB2 USCK)   : SNES Clock
 *    Pin 8 (VCC)        : SNES Port +5V (0.1uF decoupling)
 *
 *  Protocol: shared with CUzeboxEX via ../../uzemic_protocol.h (opcodes 0xA0..0xAF)
 */

#ifndef F_CPU
#define F_CPU 16000000UL
#endif

#include <avr/io.h>
#include <avr/interrupt.h>
#include <stdint.h>

#include "../../uzemic_protocol.h"

/* Set to 1 for MAX9814 (1.23V bias, 2Vpp -> internal 2.56V ref, no PB0 bypass cap).
 * Set to 0 for 5V-powered MAX4466 (2.5V bias -> VCC 5V ref). */
#ifndef UZEMIC_USE_2V56_REF
#define UZEMIC_USE_2V56_REF 1
#endif

#define PIN_LATCH_MASK  (1U << PB0)
#define PIN_DATA_MASK   (1U << PB1)
#define PIN_CLK_MASK    (1U << PB2)
#define PIN_PTT_MASK    (1U << PB4)

#define VAD_THRESHOLD   260     /* ~1.6% of full-scale 16-bit signed audio */
#define VAD_HANG_TICKS  1200U   /* ~150 ms hold at 7874 Hz so speech tails stay intact */

/* 256-byte power-of-2 ring buffer (~65 ms of IMA4 or ~104 ms of BRR2 @ 7874 Hz) */
static volatile uint8_t  ring_buf[256];
static volatile uint8_t  ring_wr = 0U;
static volatile uint8_t  ring_rd = 0U;

/* Encoder, DC-blocker, and VAD state */
static uzemic_adpcm_state_t adpcm_st;
static uzemic_brr_state_t   brr_st;
static int8_t               brr_in[UZEMIC_BRR_BLOCK_SAMPLES];
static int8_t               brr_work[UZEMIC_BRR_BLOCK_SAMPLES];
static uint8_t              brr_pos = 0U;
static volatile uint8_t     brr_ready = 0U;
static volatile uint8_t     brr_reset_pending = 0U;
static int32_t  dc_accum = 512L << 8; /* Running DC midpoint (Q8 fixed point) */
static uint8_t  cfg_byte = UZEMIC_CFG_RATE_7867; /* Default: 7874 Hz, 4-bit ADPCM, open-mic */
static uint8_t  decim_toggle = 0U;
static uint8_t  nibble_half = 0U;
static uint8_t  nibble_low = 0U;
static uint16_t vad_hang = 0U;
static uint8_t  was_streaming = 0U;

static volatile uint8_t status_flags = UZEMIC_FLAG_TX_RESET;
static volatile uint8_t req_reset_buf = 0U;

/* UzeBus transaction state machine */
typedef enum{
	BUS_IDLE = 0,
	BUS_START_SEEN,
	BUS_WAIT_CMD,
	BUS_PROBE_STATUS,
	BUS_READ_LEN,
	BUS_READ_DATA,
	BUS_CFG_RECV,
	BUS_DONE
} bus_state_t;

static volatile uint8_t bus_state = BUS_IDLE;
static volatile uint8_t bus_remaining = 0U;
static volatile uint8_t bus_activity = 0U;

static inline void bus_release_do(void)
{
	DDRB &= (uint8_t)~PIN_DATA_MASK;   /* Hi-Z: never fight P1 pad or other UzeBus devices */
	PORTB &= (uint8_t)~PIN_DATA_MASK;
	USICR = 0U;
	USISR = (1U << USIOIF);
	bus_state = BUS_IDLE;
	GIFR  = (1U << PCIF);
	GIMSK |= (1U << PCIE);             /* Re-arm hardware start-edge capture */
}

static inline void bus_arm_usi_byte(uint8_t tx_byte, uint8_t drive_do)
{
	if (drive_do){
		DDRB |= PIN_DATA_MASK;
	}else{
		DDRB &= (uint8_t)~PIN_DATA_MASK;
	}
	USIDR = tx_byte;
	USISR = (1U << USIOIF); /* Clear overflow flag and zero 4-bit counter (16 edges = 8 bits) */
	/* 3-wire slave, external negative-edge clock + hardware overflow IRQ so USI
	 * responds in < 3 us even while main() is encoding a BRR2 block. */
	USICR = (1U << USIOIE) | (1U << USIWM0) | (1U << USICS1) | (1U << USICS0);
}

static inline uint8_t ring_used(void)
{
	return (uint8_t)(ring_wr - ring_rd);
}

/* Capture UzeBus start (Phase 1: CLK=0,LATCH=1 -> Phase 2: CLK=1,LATCH=0) in hardware
 * so main-loop BRR2 block encoding never misses a 2 us host start pulse. */
ISR(PCINT0_vect)
{
	uint8_t lines = PINB & (PIN_CLK_MASK | PIN_LATCH_MASK);
	if (bus_state == BUS_IDLE){
		if (lines == PIN_LATCH_MASK){
			bus_state = BUS_START_SEEN;
			bus_activity = 1U;
		}
	}else if (bus_state == BUS_START_SEEN){
		if (lines == PIN_CLK_MASK){
			bus_state = BUS_WAIT_CMD;
			bus_activity = 1U;
			GIMSK &= (uint8_t)~(1U << PCIE); /* Stay quiet during USI data bits */
			bus_arm_usi_byte(0xFFU, 0U);
		}else if ((lines != PIN_LATCH_MASK) && (lines != 0U)){
			bus_state = BUS_IDLE;
		}
	}
}

/* Hardware-timed ADC ISR @ 7,874 Hz (auto-triggered by Timer0 Compare Match A) */
ISR(ADC_vect)
{
	uint16_t raw = ADC;
	int16_t  ac;
	int16_t  sample16;
	uint16_t abs_s;
	uint8_t  ptt_held;
	uint8_t  vad_open;
	uint8_t  streaming;
	uint8_t  c = cfg_byte;

	/* Clear Timer0 Compare Match A flag so next tick auto-triggers ADC cleanly */
	TIFR = (1U << OCF0A);

	if (req_reset_buf){
		req_reset_buf = 0U;
		ring_wr = 0U;
		ring_rd = 0U;
		nibble_half = 0U;
		brr_pos = 0U;
		brr_ready = 0U;
		brr_reset_pending = 1U;
		decim_toggle = 0U;
		was_streaming = 0U;
		uzemic_adpcm_reset(&adpcm_st);
		status_flags = (uint8_t)((status_flags & (uint8_t)~UZEMIC_FLAG_OVERFLOW) | UZEMIC_FLAG_TX_RESET);
	}

	/* Optional 2:1 decimation for quarter-HSYNC (~3,937 Hz) low-RAM mode */
	if ((c & UZEMIC_CFG_RATE_MASK) == UZEMIC_CFG_RATE_3933){
		decim_toggle ^= 1U;
		if (decim_toggle == 0U){
			return;
		}
	}

	/* First-order running-mean DC blocker (removes preamp midpoint drift) */
	dc_accum += ((int32_t)raw - (dc_accum >> 8));
	ac = (int16_t)raw - (int16_t)(dc_accum >> 8);
	/* Scale 10-bit signed (-512..+511) to 16-bit signed with 2x headroom margin */
	sample16 = (int16_t)(ac << 5);

	ptt_held = ((PINB & PIN_PTT_MASK) == 0U) ? 1U : 0U;
	abs_s = (sample16 < 0) ? (uint16_t)(-sample16) : (uint16_t)sample16;
	if (abs_s >= VAD_THRESHOLD){
		vad_hang = VAD_HANG_TICKS;
	}else if (vad_hang > 0U){
		vad_hang--;
	}
	vad_open = (vad_hang > 0U) ? 1U : 0U;

	/* Update live status flags */
	{
		uint8_t f = status_flags & (uint8_t)(UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_OVERFLOW);
		if (ptt_held){ f |= UZEMIC_FLAG_PTT_ACTIVE; }
		if (vad_open){ f |= UZEMIC_FLAG_VAD_ACTIVE; }
		if (c & UZEMIC_CFG_BRR2){ f |= UZEMIC_FLAG_BRR2; }
		else if (c & UZEMIC_CFG_PCM8){ f |= UZEMIC_FLAG_PCM8; }
		if ((c & UZEMIC_CFG_RATE_MASK) == UZEMIC_CFG_RATE_3933){ f |= UZEMIC_FLAG_RATE_HALF; }
		status_flags = f;
	}

	/* Gate streaming on PTT / VAD settings */
	streaming = 1U;
	if ((c & UZEMIC_CFG_PTT_ONLY) && !ptt_held){ streaming = 0U; }
	if ((c & UZEMIC_CFG_VAD_EN) && !vad_open){ streaming = 0U; }

	if (!streaming){
		if (was_streaming){
			was_streaming = 0U;
			nibble_half = 0U;
			brr_pos = 0U;
			brr_ready = 0U;
			brr_reset_pending = 1U;
			uzemic_adpcm_reset(&adpcm_st);
			status_flags |= UZEMIC_FLAG_TX_RESET;
		}
		return;
	}

	if (!was_streaming){
		was_streaming = 1U;
		nibble_half = 0U;
		brr_pos = 0U;
		brr_ready = 0U;
		brr_reset_pending = 1U;
		uzemic_adpcm_reset(&adpcm_st);
		status_flags |= UZEMIC_FLAG_TX_RESET;
	}

	/* Encode sample (or stage 16-sample BRR2 block for main-loop encode) */
	if (c & UZEMIC_CFG_BRR2){
		brr_in[brr_pos++] = (int8_t)((uint16_t)sample16 >> 8);
		if (brr_pos >= UZEMIC_BRR_BLOCK_SAMPLES){
			brr_pos = 0U;
			if (!brr_ready){
				uint8_t k;
				for (k = 0U; k < UZEMIC_BRR_BLOCK_SAMPLES; ++k){
					brr_work[k] = brr_in[k];
				}
				brr_ready = 1U;
			}else{
				status_flags |= UZEMIC_FLAG_OVERFLOW;
			}
		}
	}else if (c & UZEMIC_CFG_PCM8){
		uint8_t next_wr = (uint8_t)(ring_wr + 1U);
		if (next_wr == ring_rd){
			ring_rd++;
			status_flags |= UZEMIC_FLAG_OVERFLOW;
		}
		ring_buf[ring_wr] = (uint8_t)((uint16_t)sample16 >> 8);
		ring_wr = next_wr;
	}else{
		uint8_t nib = uzemic_adpcm_encode_nibble(&adpcm_st, sample16);
		if (nibble_half == 0U){
			nibble_low = nib & 0x0FU;
			nibble_half = 1U;
		}else{
			uint8_t packed = (uint8_t)(nibble_low | (uint8_t)((nib & 0x0FU) << 4));
			uint8_t next_wr = (uint8_t)(ring_wr + 1U);
			nibble_half = 0U;
			if (next_wr == ring_rd){
				ring_rd++;
				status_flags |= UZEMIC_FLAG_OVERFLOW;
			}
			ring_buf[ring_wr] = packed;
			ring_wr = next_wr;
		}
	}
}

static void hw_init(void)
{
	/* PB0 (Latch), PB2 (Clock), PB1 (Data Hi-Z), PB3 (ADC3) = inputs; PB4 (PTT) = input w/ pull-up */
	DDRB = 0U;
	PORTB = PIN_PTT_MASK;

	/* Disable digital input buffer on ADC3 (PB3) to eliminate analog shoot-through */
	DIDR0 = (1U << ADC3D);

	/* Timer0 CTC: 16 MHz / 8 / 254 = 7,874.0 Hz sample clock */
	TCCR0A = (1U << WGM01);
	OCR0A  = 253U;
	TCCR0B = (1U << CS01);

	/* ADC3 auto-triggered by Timer0 Compare Match A, 125 kHz ADC clock */
#if UZEMIC_USE_2V56_REF
	ADMUX = (1U << REFS2) | (1U << REFS1) | 3U; /* Internal 2.56V ref without PB0 bypass cap */
#else
	ADMUX = 3U; /* VCC (5V) reference */
#endif
	ADCSRB = (1U << ADTS1) | (1U << ADTS0);
	ADCSRA = (1U << ADEN) | (1U << ADATE) | (1U << ADIE) |
	         (1U << ADPS2) | (1U << ADPS1) | (1U << ADPS0);

	uzemic_adpcm_reset(&adpcm_st);
	uzemic_brr_reset(&brr_st);

	/* Arm Pin Change Interrupt on PB0 (LATCH) and PB2 (CLK) for UzeBus start capture */
	PCMSK = (1U << PCINT0) | (1U << PCINT2);
	GIFR  = (1U << PCIF);
	GIMSK = (1U << PCIE);

	sei();
}

/* Runs inside ISR(USI_OVF_vect) with interrupts already disabled. */
static void handle_bus_byte(uint8_t rx)
{
	switch (bus_state){
		case BUS_WAIT_CMD:
			if ((rx & UZEMIC_WIRE_CLASS_MASK) != UZEMIC_WIRE_CLASS_VALUE){
				/* Not a UzeMic command (e.g., Keyboard or Haptics): stay Hi-Z! */
				bus_release_do();
				return;
			}
			switch (rx){
				case UZEMIC_CMD_PROBE:
					bus_state = BUS_PROBE_STATUS;
					bus_arm_usi_byte(UZEMIC_DEVICE_ID, 1U);
					break;
				case UZEMIC_CMD_READ: {
					uint8_t f = status_flags;
					status_flags &= (uint8_t)~(UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_OVERFLOW);
					bus_state = BUS_READ_LEN;
					bus_arm_usi_byte(f, 1U);
					break;
				}
				case UZEMIC_CMD_CONFIG:
					bus_state = BUS_CFG_RECV;
					bus_arm_usi_byte(0xFFU, 0U); /* Wait for config byte */
					break;
				case UZEMIC_CMD_END:
				default:
					bus_release_do();
					break;
			}
			break;

		case BUS_PROBE_STATUS:
			bus_state = BUS_DONE;
			bus_arm_usi_byte(status_flags, 1U);
			break;

		case BUS_READ_LEN: {
			uint8_t avail = ring_used();
			if (rx == UZEMIC_CMD_END){ bus_release_do(); return; }
			if (cfg_byte & UZEMIC_CFG_BRR2){
				uint8_t aligned = 0U;
				if (avail > UZEMIC_BRR2_MAX_BURST){ avail = UZEMIC_BRR2_MAX_BURST; }
				while (avail >= UZEMIC_BRR2_BLOCK_BYTES){
					avail = (uint8_t)(avail - UZEMIC_BRR2_BLOCK_BYTES);
					aligned = (uint8_t)(aligned + UZEMIC_BRR2_BLOCK_BYTES);
				}
				avail = aligned;
			}else if (avail > UZEMIC_MAX_BURST_BYTES){
				avail = UZEMIC_MAX_BURST_BYTES;
			}
			bus_remaining = avail;
			bus_state = (avail > 0U) ? BUS_READ_DATA : BUS_DONE;
			bus_arm_usi_byte(avail, 1U);
			break;
		}

		case BUS_READ_DATA: {
			uint8_t b;
			if (rx == UZEMIC_CMD_END || bus_remaining == 0U){
				bus_release_do();
				return;
			}
			if (ring_wr != ring_rd){
				b = ring_buf[ring_rd++];
			}else{
				b = 0U;
			}
			bus_remaining--;
			if (bus_remaining == 0U){
				bus_state = BUS_DONE;
			}
			bus_arm_usi_byte(b, 1U);
			break;
		}

		case BUS_CFG_RECV:
			cfg_byte = rx & (uint8_t)~UZEMIC_CFG_RESET_BUF;
			if (rx & UZEMIC_CFG_RESET_BUF){
				req_reset_buf = 1U;
			}
			bus_state = BUS_DONE;
			bus_arm_usi_byte(UZEMIC_DEVICE_ID, 1U);
			break;

		case BUS_DONE:
		default:
			bus_release_do();
			break;
	}
}

/* Hardware USI 8-bit transfer complete IRQ: services UzeBus within ~2 us
 * even if main() is currently encoding a 16-sample BRR2 block. */
ISR(USI_OVF_vect)
{
	uint8_t rx = USIDR;
	bus_activity = 1U;
	handle_bus_byte(rx);
}

int main(void)
{
	uint16_t idle_guard = 0U;

	hw_init();

	for (;;){
		/* Encode staged 16-sample BRR2 block in foreground; PCINT0/USI_OVF/ADC
		 * preempt cleanly so UzeBus transactions never stall during encode. */
		if (brr_ready){
			int8_t local_blk[UZEMIC_BRR_BLOCK_SAMPLES];
			uint8_t out5[UZEMIC_BRR2_BLOCK_BYTES];
			uint8_t k, do_rst;

			cli();
			do_rst = brr_reset_pending;
			brr_reset_pending = 0U;
			for (k = 0U; k < UZEMIC_BRR_BLOCK_SAMPLES; ++k){
				local_blk[k] = brr_work[k];
			}
			brr_ready = 0U;
			sei();

			if (do_rst){
				uzemic_brr_reset(&brr_st);
			}
			uzemic_brr2_encode_block_f01(&brr_st, local_blk, out5);

			cli();
			/* Only commit if still in BRR2 mode and no buffer reset occurred mid-encode */
			if ((cfg_byte & UZEMIC_CFG_BRR2) && !req_reset_buf && !brr_reset_pending){
				uint8_t free_b = (uint8_t)(255U - ring_used());
				if (free_b < UZEMIC_BRR2_BLOCK_BYTES){
					status_flags |= UZEMIC_FLAG_OVERFLOW;
					if (bus_state == BUS_IDLE){
						/* Drop oldest whole 5-byte block to keep alignment */
						ring_rd = (uint8_t)(ring_rd + UZEMIC_BRR2_BLOCK_BYTES);
						for (k = 0U; k < UZEMIC_BRR2_BLOCK_BYTES; ++k){
							ring_buf[ring_wr++] = out5[k];
						}
					}
				}else{
					for (k = 0U; k < UZEMIC_BRR2_BLOCK_BYTES; ++k){
						ring_buf[ring_wr++] = out5[k];
					}
				}
			}
			sei();
		}

		/* Watchdog guarantees DO never stays driven if host aborts mid-transaction */
		if (bus_state == BUS_IDLE){
			idle_guard = 0U;
		}else if (bus_activity){
			bus_activity = 0U;
			idle_guard = 0U;
		}else{
			uint16_t lim = (bus_state == BUS_START_SEEN) ? 2000U : 40000U;
			if (++idle_guard > lim){
				cli();
				if (!bus_activity && bus_state != BUS_IDLE){
					bus_release_do();
				}
				sei();
				idle_guard = 0U;
			}
		}
	}
}
