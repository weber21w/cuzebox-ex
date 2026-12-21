/*
 *  UzeNetPhone -- Playable VoIP / Voice Chat Demo ROM for Uzebox + UzeMic + UzeNet Coprocessor
 *
 *  Standalone ATmega644 ROM (no external SDK required):
 *    - Cycle-exact 262-line NTSC video (32x22 color text UI, BBGGGRRR on PORTC, sync on PB0)
 *    - 15,734 Hz OCR2A speaker DAC playing 7,867 Hz / 3,933 Hz voice from a 256B ring buffer
 *    - HSYNC-polled 115,200 baud full-duplex UART0 talking to UzeNet Coprocessor (0xA5/0xA6)
 *    - P1 SNES controller UI + P2 ATtiny85 UzeMic capture over UzeBus (0xA0..0xAF)
 *
 *  Controls (P1 SNES Pad / CUEX Keyboard defaults: Arrows, Z=B, X=A, A=Y, S=X, Enter=START, RShift=SELECT):
 *    D-Pad   : Move cursor on the 4x3 DTMF phone keypad (1-9, *, 0, #)
 *    A       : Dial / play selected DTMF touch tone (sent via COPROC_CMD_VOICE_DTMF)
 *    B       : Play dial tone (350 + 440 Hz)
 *    START   : Call / Hang up (COPROC_CMD_VOICE_OPEN / VOICE_CLOSE)
 *    SELECT  : Cycle mode (LOOPBACK -> PEER A 44100->44101 -> PEER B 44101->44100)
 *    Y       : Cycle codec (ADPCM4 7867Hz -> ADPCM4 3933Hz -> PCM8 7867Hz)
 *    X       : Toggle mic mute (COPROC_CMD_VOICE_CTRL)
 *    L / R   : Hold for Push-to-Talk indicator / toggle echo ducking (L)
 */

#ifndef F_CPU
#define F_CPU 28636363UL
#endif

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include <avr/sleep.h>
#include <util/delay.h>
#include <stdint.h>
#include <string.h>

#include "uzemic_protocol.h"
#include "uzenet_coproc.h"
#include "un_voice_core.h"
#include "uzep_font.h"

/* Uzebox 8-bit BBGGGRRR palette helpers */
#define RGB8(r,g,b) ((uint8_t)(((r) & 7U) | (((g) & 7U) << 3) | (((b) & 3U) << 6)))
#define COL_BLACK   RGB8(0,0,0)
#define COL_NAVY    RGB8(0,0,1)
#define COL_BLUE    RGB8(1,2,3)
#define COL_CYAN    RGB8(2,7,3)
#define COL_GREEN   RGB8(1,7,1)
#define COL_LIME    RGB8(4,7,1)
#define COL_YELLOW  RGB8(7,7,1)
#define COL_ORANGE  RGB8(7,4,0)
#define COL_RED     RGB8(7,1,0)
#define COL_WHITE   RGB8(7,7,3)
#define COL_GRAY    RGB8(4,4,2)
#define COL_DARK    RGB8(1,1,1)

/* SNES Controller / UzeBus PORTA pins */
#define PIN_P1_DATA  (1U << PA0)
#define PIN_P2_DATA  (1U << PA1)
#define PIN_LATCH    (1U << PA2)
#define PIN_CLK      (1U << PA3)

/* SNES button masks (active high after inversion) */
#define BTN_B        (1U << 0)
#define BTN_Y        (1U << 1)
#define BTN_SELECT   (1U << 2)
#define BTN_START    (1U << 3)
#define BTN_UP       (1U << 4)
#define BTN_DOWN     (1U << 5)
#define BTN_LEFT     (1U << 6)
#define BTN_RIGHT    (1U << 7)
#define BTN_A        (1U << 8)
#define BTN_X        (1U << 9)
#define BTN_L        (1U << 10)
#define BTN_R        (1U << 11)

/* 32x22 text framebuffer (each byte stores ASCII - 0x20, 0..63) */
#define SCR_COLS     32U
#define SCR_ROWS     22U
#define VIS_FIRST    32U
#define VIS_LAST     (VIS_FIRST + SCR_ROWS * 9U) /* 32..229 */

static uint8_t  vram[SCR_ROWS][SCR_COLS + 1U];
static uint8_t  row_fg[SCR_ROWS];
static uint8_t  row_bg[SCR_ROWS];

/* Transposed 7x64 font in RAM (448 bytes, 256-byte aligned) for fast single-cycle HSYNC lookup */
static uint8_t  font_ram[7][64] __attribute__((aligned(256)));

/* Audio playback ring buffer (256 bytes unsigned 8-bit PCM for OCR2A) */
static volatile uint8_t audio_ring[256];
static volatile uint8_t audio_wr = 0U;
static volatile uint8_t audio_rd = 0U;
static volatile uint8_t audio_div_mask = 1U; /* 1 = every 2nd line (7867 Hz), 3 = every 4th (3933 Hz) */
static volatile uint8_t audio_cur = 0x80U;
static volatile uint8_t audio_phase = 0U;

/* HSYNC-polled 256-byte UART0 TX/RX ring buffers (zero byte drops at 115,200 baud) */
static volatile uint8_t uart_rx[256];
static volatile uint8_t uart_rx_wr = 0U;
static volatile uint8_t uart_rx_rd = 0U;
static volatile uint8_t uart_tx[256];
static volatile uint8_t uart_tx_wr = 0U;
static volatile uint8_t uart_tx_rd = 0U;

/* Video scanline state */
static volatile uint16_t scanline = 0U;
static volatile uint8_t  vsync_flag = 0U;
static uint8_t           vis_row = 0U;
static uint8_t           vis_sub = 0U;

static void font_init(void)
{
	for (uint8_t ch = 0U; ch < 64U; ++ch) {
		for (uint8_t r = 0U; r < 7U; ++r) {
			font_ram[r][ch] = pgm_read_byte(&uzep_font[ch][r]);
		}
	}
}

/* Busy-wait on Timer1 until target cycle within scanline (eliminates branch jitter) */
static inline void wait_tcnt1(uint16_t target)
{
	while (TCNT1 < target) {}
}

/* Cycle-exact 32-character scanline renderer (40 cycles/char = 1,280 cycles) */
static inline __attribute__((always_inline)) void render_text_scanline(
	const uint8_t *row_ptr, const uint8_t *font_row, uint8_t fg, uint8_t bg)
{
	uint8_t cnt = SCR_COLS;
	uint8_t bits;
	uint8_t col;
	uint8_t row_off = (uint8_t)((uint16_t)font_row & 0xFFU);
	uint8_t font_hi = (uint8_t)((uint16_t)font_row >> 8);
	uint8_t zl;

	asm volatile (
		/* Pre-fetch first character's bitmap before pixel 0 */
		"ld   %[zl], %a[rp]+\n\t"
		"or   %[zl], %[roff]\n\t"
		"mov  r30, %[zl]\n\t"
		"mov  r31, %[fhi]\n\t"
		"ld   %[bits], Z\n\t"
		"1:\n\t"
		/* Pixel 0 (bit 4) -- exact 6 cycles */
		"mov  %[col], %[bg]\n\t"
		"sbrc %[bits], 4\n\t"
		"mov  %[col], %[fg]\n\t"
		"out  %[portc], %[col]\n\t"
		"nop\n\t"
		"nop\n\t"
		/* Pixel 1 (bit 3) -- exact 6 cycles */
		"mov  %[col], %[bg]\n\t"
		"sbrc %[bits], 3\n\t"
		"mov  %[col], %[fg]\n\t"
		"out  %[portc], %[col]\n\t"
		"nop\n\t"
		"nop\n\t"
		/* Pixel 2 (bit 2) -- exact 6 cycles */
		"mov  %[col], %[bg]\n\t"
		"sbrc %[bits], 2\n\t"
		"mov  %[col], %[fg]\n\t"
		"out  %[portc], %[col]\n\t"
		"nop\n\t"
		"nop\n\t"
		/* Pixel 3 (bit 1) -- exact 6 cycles */
		"mov  %[col], %[bg]\n\t"
		"sbrc %[bits], 1\n\t"
		"mov  %[col], %[fg]\n\t"
		"out  %[portc], %[col]\n\t"
		"nop\n\t"
		"nop\n\t"
		/* Pixel 4 (bit 0) -- exact 6 cycles */
		"mov  %[col], %[bg]\n\t"
		"sbrc %[bits], 0\n\t"
		"mov  %[col], %[fg]\n\t"
		"out  %[portc], %[col]\n\t"
		"nop\n\t"
		"nop\n\t"
		/* Space pixel + fetch next char bitmap -- 10 cycles */
		"out  %[portc], %[bg]\n\t"
		"ld   %[zl], %a[rp]+\n\t"
		"or   %[zl], %[roff]\n\t"
		"mov  r30, %[zl]\n\t"
		"ld   %[bits], Z\n\t"
		"dec  %[cnt]\n\t"
		"brne 1b\n\t"
		/* Blank back to black at end of row */
		"out  %[portc], __zero_reg__\n\t"
		: [rp] "+x" (row_ptr),
		  [cnt] "+r" (cnt),
		  [bits] "=&r" (bits),
		  [col] "=&r" (col),
		  [zl] "=&r" (zl)
		: [roff] "r" (row_off),
		  [fhi] "r" (font_hi),
		  [fg] "r" (fg),
		  [bg] "r" (bg),
		  [portc] "I" (_SFR_IO_ADDR(PORTC))
		: "r30", "r31"
	);
}

/* Exact 0..7 cycle TCNT1 jitter canceler so sync edges hit the exact single clock cycle.
 * Loop is exact 8 cycles; r24 = (TCNT1 - target) is guaranteed 0..7 when target > arrival TCNT1. */
static inline __attribute__((always_inline)) void sync_to_tcnt1(uint16_t target)
{
	asm volatile (
		"1:\n\t"
		"lds  r24, %[tcntl]\n\t"
		"lds  r25, %[tcnth]\n\t"
		"sub  r24, %[tlo]\n\t"
		"sbc  r25, %[thi]\n\t"
		"brcs 1b\n\t"
		"cpi  r24, 8\n\t"
		"brcc 3f\n\t"
		"sbrs r24, 0\n\t"
		"rjmp .+0\n\t"
		"sbrc r24, 1\n\t"
		"rjmp 2f\n\t"
		"nop\n\t"
		"nop\n\t"
		"nop\n\t"
		"2:\n\t"
		"sbrc r24, 2\n\t"
		"rjmp 3f\n\t"
		"nop\n\t"
		"nop\n\t"
		"nop\n\t"
		"nop\n\t"
		"nop\n\t"
		"3:\n\t"
		:
		: [tcntl] "i" (_SFR_MEM_ADDR(TCNT1L)),
		  [tcnth] "i" (_SFR_MEM_ADDR(TCNT1H)),
		  [tlo]   "r" ((uint8_t)(target & 0xFFU)),
		  [thi]   "r" ((uint8_t)(target >> 8U))
		: "r24", "r25"
	);
}

/* Exact 0-error sync fall anchor inside every scanline/half-line (must exceed worst-case prologue) */
#define SYNC_FALL_TCNT 54U

/* Timer1 CTC HSYNC/VSYNC + 15.7 kHz Audio + 115,200 baud UART ISR */
ISR(TIMER1_COMPA_vect)
{
	/* Anchor falling edge at the exact same TCNT1 cycle on ALL 271 pulses (0..270).
	 * Starting at TCNT1=52 keeps VSYNC serration rising edge at ~842 (< 909) with >55 cycles
	 * of epilogue headroom so Timer1 never overruns a 910-cycle half-line. */
	sync_to_tcnt1(SYNC_FALL_TCNT);
	asm volatile ("cbi %[portb], 0" : : [portb] "I" (_SFR_IO_ADDR(PORTB)));

	uint16_t l = scanline;

	if (l <= 252U) {
		/* Normal scanline (1820 cycles, exact 136-cycle HSYNC pulse) */
		sync_to_tcnt1(SYNC_FALL_TCNT + 136U);
		asm volatile ("sbi %[portb], 0" : : [portb] "I" (_SFR_IO_ADDR(PORTB)));
		OCR1A = 1819U;

		/* Step audio sample at 7,867 Hz (div2) or 3,933 Hz (div4) */
		if ((audio_phase++ & audio_div_mask) == 0U) {
			if (audio_rd != audio_wr) {
				audio_cur = audio_ring[audio_rd++];
			} else if (audio_cur > 0x80U) {
				audio_cur--;
			} else if (audio_cur < 0x80U) {
				audio_cur++;
			}
		}
		OCR2A = audio_cur;

		/* Full-duplex UART0 poll (15,734 Hz > 11,520 B/s @ 115,200 baud) */
		if (UCSR0A & (1U << RXC0)) {
			uint8_t nwr = (uint8_t)(uart_rx_wr + 1U);
			uint8_t b = UDR0;
			if (nwr != uart_rx_rd) {
				uart_rx[uart_rx_wr] = b;
				uart_rx_wr = nwr;
			}
		}
		if ((uart_tx_rd != uart_tx_wr) && (UCSR0A & (1U << UDRE0))) {
			UDR0 = uart_tx[uart_tx_rd++];
		}

		/* Active text display window (lines 32..229 = 22 rows * 9 lines) */
		if (l == VIS_FIRST) {
			vis_row = 0U;
			vis_sub = 0U;
		}
		if ((l >= VIS_FIRST) && (l < VIS_LAST)) {
			uint8_t row = vis_row;
			uint8_t sub = vis_sub;
			if (sub < 7U) {
				sync_to_tcnt1(392U);
				render_text_scanline(vram[row], font_ram[sub], row_fg[row], row_bg[row]);
			} else {
				/* 2-line background separator band (aligned flush with text columns) */
				sync_to_tcnt1(418U);
				PORTC = row_bg[row];
				sync_to_tcnt1(1698U);
				PORTC = 0U;
			}
			sub++;
			if (sub >= 9U) {
				sub = 0U;
				vis_row = (uint8_t)(row + 1U);
			}
			vis_sub = sub;
		} else if (l == VIS_LAST) {
			vsync_flag = 1U;
		}
	} else if ((l >= 259U) && (l <= 264U)) {
		/* VSYNC serration half-lines (910 cycles, exact 774 cycles low) */
		OCR1A = 909U;
		if (l & 1U) {
			if ((audio_phase++ & audio_div_mask) == 0U) {
				if (audio_rd != audio_wr) audio_cur = audio_ring[audio_rd++];
			}
			OCR2A = audio_cur;
		}
		if (UCSR0A & (1U << RXC0)) {
			uint8_t nwr = (uint8_t)(uart_rx_wr + 1U);
			uint8_t b = UDR0;
			if (nwr != uart_rx_rd) { uart_rx[uart_rx_wr] = b; uart_rx_wr = nwr; }
		}
		if ((uart_tx_rd != uart_tx_wr) && (UCSR0A & (1U << UDRE0))) {
			UDR0 = uart_tx[uart_tx_rd++];
		}
		sync_to_tcnt1(SYNC_FALL_TCNT + 774U);
		asm volatile ("sbi %[portb], 0" : : [portb] "I" (_SFR_IO_ADDR(PORTB)));
	} else {
		/* VSYNC pre/post-equalizing half-lines (910 cycles, exact 68 cycles low) */
		sync_to_tcnt1(SYNC_FALL_TCNT + 68U);
		asm volatile ("sbi %[portb], 0" : : [portb] "I" (_SFR_IO_ADDR(PORTB)));
		OCR1A = 909U;
		if (l & 1U) {
			if ((audio_phase++ & audio_div_mask) == 0U) {
				if (audio_rd != audio_wr) audio_cur = audio_ring[audio_rd++];
			}
			OCR2A = audio_cur;
		}
		if (UCSR0A & (1U << RXC0)) {
			uint8_t nwr = (uint8_t)(uart_rx_wr + 1U);
			uint8_t b = UDR0;
			if (nwr != uart_rx_rd) { uart_rx[uart_rx_wr] = b; uart_rx_wr = nwr; }
		}
		if ((uart_tx_rd != uart_tx_wr) && (UCSR0A & (1U << UDRE0))) {
			UDR0 = uart_tx[uart_tx_rd++];
		}
	}

	l++;
	if (l > 270U) l = 0U;
	scanline = l;
}

/* ---- UART ring helpers ---- */
static void uart_enqueue(uint8_t b)
{
	while ((uint8_t)(uart_tx_wr + 1U) == uart_tx_rd) {}
	uart_tx[uart_tx_wr++] = b;
}

static void uart_enqueue_buf(const uint8_t *p, uint16_t n)
{
	while (n--) uart_enqueue(*p++);
}

static void uart_enqueue_str(const char *s)
{
	while (*s) uart_enqueue((uint8_t)*s++);
}

static uint8_t uart_pop(uint8_t *out)
{
	if (uart_rx_rd == uart_rx_wr) return 0U;
	*out = uart_rx[uart_rx_rd++];
	return 1U;
}

/* ---- Screen text helpers ---- */
static void scr_clear(uint8_t fg, uint8_t bg)
{
	for (uint8_t r = 0U; r < SCR_ROWS; ++r) {
		row_fg[r] = fg;
		row_bg[r] = bg;
		memset(vram[r], 0, SCR_COLS);
	}
}

static void scr_puts(uint8_t row, uint8_t col, const char *s)
{
	if (row >= SCR_ROWS) return;
	while (*s && col < SCR_COLS) {
		uint8_t c = (uint8_t)*s++;
		if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 32U);
		if (c < 0x20U || c > 0x5FU) c = 0x20U;
		vram[row][col++] = (uint8_t)(c - 0x20U);
	}
}

static void scr_put_u16(uint8_t row, uint8_t col, uint16_t val, uint8_t digits)
{
	char tmp[6];
	for (int8_t i = (int8_t)(digits - 1U); i >= 0; --i) {
		tmp[i] = (char)('0' + (val % 10U));
		val /= 10U;
	}
	tmp[digits] = 0;
	scr_puts(row, col, tmp);
}

static void scr_put_bar(uint8_t row, uint8_t col, uint8_t level, uint8_t max_len)
{
	for (uint8_t i = 0U; i < max_len && (col + i) < SCR_COLS; ++i) {
		vram[row][col + i] = (i < level) ? ('#' - 0x20U) : ('.' - 0x20U);
	}
}

/* ---- P1 SNES controller & P2 UzeMic UzeBus ---- */
static uint16_t read_snes_p1(void)
{
	uint16_t raw = 0U;
	/* Standard Uzebox SNES shift sequence: latch on LATCH rise, sample PINA while CLK low */
	PORTA = PIN_CLK;
	_delay_us(2);
	PORTA = PIN_CLK | PIN_LATCH;
	_delay_us(4);
	PORTA = 0U;
	_delay_us(2);
	for (uint8_t i = 0U; i < 16U; ++i) {
		if ((PINA & PIN_P1_DATA) == 0U) {
			raw |= (1U << i);
		}
		PORTA = PIN_CLK;
		_delay_us(2);
		PORTA = 0U;
		_delay_us(2);
	}
	PORTA = PIN_CLK;
	return raw;
}

static void ubus_start(void)
{
	PORTA = PIN_CLK;   _delay_us(2);
	PORTA = PIN_LATCH; _delay_us(2);
	PORTA = PIN_CLK;   _delay_us(2);
}

static uint8_t ubus_xfer_p2(uint8_t tx)
{
	uint8_t rx = 0U;
	for (uint8_t bit = 0U; bit < 8U; ++bit) {
		uint8_t latch = (tx & 0x80U) ? PIN_LATCH : 0U;
		tx <<= 1U;
		PORTA = PIN_CLK | latch;
		PORTA = latch;
		rx <<= 1U;
		if (PINA & PIN_P2_DATA) rx |= 1U;
		PORTA = PIN_CLK | latch;
	}
	return rx;
}

static void ubus_idle(void)
{
	PORTA = PIN_CLK;
}

/* ---- Coprocessor framing helpers ---- */
static uint8_t cp_seq = 1U;

static void cp_send_full(uint8_t op, const void *data, uint16_t len)
{
	coproc_hdr_t h;
	h.magic = COPROC_SYNC_MAGIC;
	h.opcode = op;
	h.seq = cp_seq++;
	h.flags = COPROC_FLAG_NO_CRC;
	h.length = len;
	uart_enqueue_buf((const uint8_t *)&h, sizeof(h));
	if (len && data) uart_enqueue_buf((const uint8_t *)data, len);
}

static void cp_send_short(uint8_t op, const void *data, uint8_t len)
{
	uart_enqueue(COPROC_SYNC_SHORT);
	uart_enqueue(op);
	uart_enqueue(len);
	if (len && data) uart_enqueue_buf((const uint8_t *)data, len);
}

/* Streaming coprocessor response parser (handles both 0xA5 and 0xA6 frames) */
static uint8_t  rx_mode = 0U; /* 0=sync, 1=full_hdr, 2=full_pay, 3=short_op, 4=short_len, 5=short_pay */
static uint8_t  rx_op = 0U;
static uint16_t rx_want_len = 0U;
static uint16_t rx_pos = 0U;
static uint8_t  rx_hdr[COPROC_HDR_SIZE];
static uint8_t  rx_buf[160];

/* App state */
static uint8_t  esp_ready = 0U;
static uint8_t  mic_present = 0U;
static uint8_t  call_active = 0U;
static uint8_t  net_mode = 0U;     /* 0=LOOPBACK, 1=PEER A, 2=PEER B, 3=UZENET PHONE (PSTN) */
static uint8_t  codec_preset = 0U; /* 0=ADPCM4 7867, 1=ADPCM4 3933, 2=PCM8 7867 */
static uint8_t  mic_muted = 0U;
static uint8_t  echo_duck = 0U;
static uint8_t  fx_mode = 0U;      /* 0=CLEAN, 1=RADIO, 2=ROBOT, 3=PHONE */
static char     dial_buf[16];
static uint8_t  dial_len = 0U;
static coproc_rsp_voice_dial_t pstn_state;
static uint8_t  pstn_poll_div = 0U;
static uint8_t  key_row = 0U;
static uint8_t  key_col = 0U;
static uint8_t  rx_vu = 0U;
static uint8_t  tx_vu = 0U;
static uint8_t  rx_talkers = 0U;
static uint8_t  last_dtmf = '-';
static uint16_t pkts_rx = 0U;
static uint8_t  tick_inflight = 0U;
static uint8_t  tick_stale_frames = 0U;
static uzemic_adpcm_state_t dl_dec;

static const char keypad[4][3] = {
	{'1','2','3'},
	{'4','5','6'},
	{'7','8','9'},
	{'*','0','#'}
};

static uint8_t active_uart_codec(void)
{
	return (codec_preset == 2U) ? UN_VOICE_CODEC_PCM8 : UN_VOICE_CODEC_ADPCM4;
}

static uint8_t active_sample_div(void)
{
	return (codec_preset == 1U) ? 4U : 2U;
}

static void configure_mic_hardware(void)
{
	if (!mic_present) return;
	uint8_t cfg = UZEMIC_CFG_RESET_BUF;
	if (codec_preset == 1U) cfg |= UZEMIC_CFG_RATE_3933;
	else cfg |= UZEMIC_CFG_RATE_7867;
	if (codec_preset == 2U) cfg |= UZEMIC_CFG_PCM8;
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
	(void)ubus_xfer_p2(cfg);
	(void)ubus_xfer_p2(0U);
	ubus_idle();
}

static void apply_voice_ctrl(void);

static void send_pstn_dial_cmd(uint8_t op, const char *digits, uint8_t dlen)
{
	uint8_t req[sizeof(coproc_cmd_voice_dial_t) + 16U];
	coproc_cmd_voice_dial_t cmd;
	if (dlen > 16U) dlen = 16U;
	cmd.op = op;
	cmd.flags = 0U;
	cmd.digit_len = dlen;
	cmd.reserved = 0U;
	memcpy(req, &cmd, sizeof(cmd));
	if (dlen && digits) memcpy(req + sizeof(cmd), digits, dlen);
	cp_send_full(COPROC_CMD_VOICE_DIAL, req, (uint16_t)(sizeof(cmd) + dlen));
}

static void start_call(void)
{
	const char host[] = "127.0.0.1";
	uint8_t open_req[sizeof(coproc_cmd_voice_open_t) + 9U];
	coproc_cmd_voice_open_t cmd;

	memset(&cmd, 0, sizeof(cmd));
	if (net_mode == 0U) {
		cmd.mode = UN_VOICE_MODE_LOOPBACK;
		cmd.peer_id = 0U;
		cmd.local_port = 0U;
		cmd.remote_port = 0U;
		cmd.net_codec = UN_VOICE_CODEC_ADPCM4;
	} else if (net_mode == 1U) {
		cmd.mode = UN_VOICE_MODE_P2P_UDP;
		cmd.peer_id = 0U;
		cmd.local_port = 44100U;
		cmd.remote_port = 44101U;
		cmd.net_codec = UN_VOICE_CODEC_ADPCM4;
	} else if (net_mode == 2U) {
		cmd.mode = UN_VOICE_MODE_P2P_UDP;
		cmd.peer_id = 1U;
		cmd.local_port = 44101U;
		cmd.remote_port = 44100U;
		cmd.net_codec = UN_VOICE_CODEC_ADPCM4;
	} else {
		cmd.mode = UN_VOICE_MODE_SIP_GW;
		cmd.peer_id = 0U;
		cmd.local_port = 0U;
		cmd.remote_port = 57431U;
		cmd.net_codec = UN_VOICE_CODEC_ULAW8;
	}
	cmd.uart_codec = active_uart_codec();
	cmd.sample_div = active_sample_div();
	cmd.cfg_flags = UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI |
	                (echo_duck ? UN_VOICE_CFG_ECHO_DUCK : 0U);
	cmd.room_id = 0x1234UL;
	cmd.host_len = 9U;

	cli();
	audio_div_mask = (cmd.sample_div == 4U) ? 3U : 1U;
	audio_rd = 0U;
	audio_wr = 0U;
	sei();
	uzemic_adpcm_reset(&dl_dec);
	configure_mic_hardware();

	memcpy(open_req, &cmd, sizeof(cmd));
	memcpy(open_req + sizeof(cmd), host, 9U);
	cp_send_full(COPROC_CMD_VOICE_OPEN, open_req, sizeof(open_req));
	call_active = 1U;
	if (fx_mode != 0U || mic_muted || echo_duck) apply_voice_ctrl();
	if (net_mode == 3U && dial_len > 0U) {
		send_pstn_dial_cmd(COPROC_VOICE_DIAL_CALL, dial_buf, dial_len);
	}
	tick_inflight = 0U;
	tick_stale_frames = 0U;
	rx_mode = 0U;
}

static void stop_call(void)
{
	if (net_mode == 3U) {
		send_pstn_dial_cmd(COPROC_VOICE_DIAL_HANGUP, NULL, 0U);
	}
	cp_send_full(COPROC_CMD_VOICE_CLOSE, NULL, 0U);
	call_active = 0U;
	tick_inflight = 0U;
	tick_stale_frames = 0U;
	rx_vu = 0U;
	rx_talkers = 0U;
	cli();
	audio_rd = 0U;
	audio_wr = 0U;
	sei();
}

static void apply_voice_ctrl(void)
{
	uint8_t ctrl[5];
	ctrl[0] = 128U; /* tx_gain */
	ctrl[1] = 128U; /* rx_gain */
	ctrl[2] = (mic_muted ? UN_VOICE_CTRL_MUTE_TX : 0U) |
	          (echo_duck ? UN_VOICE_CTRL_ECHO_DUCK : 0U);
	ctrl[3] = 0U;   /* mute_peer_mask */
	ctrl[4] = fx_mode;
	cp_send_full(COPROC_CMD_VOICE_CTRL, ctrl, sizeof(ctrl));
}

static void send_dtmf_tone(uint8_t tone_id, uint16_t ms)
{
	coproc_cmd_voice_dtmf_t dt;
	if (!call_active) start_call();
	dt.tone_id = tone_id;
	dt.flags = UN_VOICE_DTMF_LOCAL | UN_VOICE_DTMF_TX_NET;
	dt.duration_ms = ms;
	cp_send_full(COPROC_CMD_VOICE_DTMF, &dt, sizeof(dt));
}

static void handle_coproc_packet(uint8_t op, const uint8_t *data, uint16_t len)
{
	if (op == COPROC_RSP_PONG && len >= sizeof(coproc_rsp_pong_t)) {
		coproc_rsp_pong_t pong;
		memcpy(&pong, data, sizeof(pong));
		if (pong.capabilities & COPROC_CAP_VOICE) {
			esp_ready = 1U;
		}
	} else if (op == COPROC_RSP_VOICE_DIAL && len >= sizeof(coproc_rsp_voice_dial_t)) {
		memcpy(&pstn_state, data, sizeof(pstn_state));
		if (net_mode == 3U && call_active &&
		    (pstn_state.call_state == 4U || pstn_state.call_state == 5U)) {
			cp_send_full(COPROC_CMD_VOICE_CLOSE, NULL, 0U);
			call_active = 0U;
			tick_inflight = 0U;
			rx_vu = 0U;
		}
	} else if (op == COPROC_RSP_VOICE_TICK && len >= 2U) {
		uint8_t st = data[0];
		uint8_t talkers = data[1];
		uint8_t n = (uint8_t)(len - 2U);
		tick_inflight = 0U;
		tick_stale_frames = 0U;
		rx_talkers = talkers;
		rx_vu = (st & UN_VOICE_ST_RX_ACTIVE) ? (uint8_t)(st >> UN_VOICE_ST_PEAK_SHIFT) : 0U;
		if ((st & UN_VOICE_ST_RX_ACTIVE) && n > 0U) {
			pkts_rx++;
			if (st & UN_VOICE_ST_RX_RESET) uzemic_adpcm_reset(&dl_dec);
			if (active_uart_codec() == UN_VOICE_CODEC_ADPCM4) {
				for (uint8_t i = 0U; i < n; ++i) {
					uint8_t b = data[2U + i];
					int16_t s0 = uzemic_adpcm_decode_nibble(&dl_dec, b & 0x0FU);
					int16_t s1 = uzemic_adpcm_decode_nibble(&dl_dec, b >> 4U);
					audio_ring[audio_wr++] = (uint8_t)((uint8_t)(s0 >> 8) ^ 0x80U);
					audio_ring[audio_wr++] = (uint8_t)((uint8_t)(s1 >> 8) ^ 0x80U);
				}
			} else {
				for (uint8_t i = 0U; i < n; ++i) {
					audio_ring[audio_wr++] = (uint8_t)(data[2U + i] ^ 0x80U);
				}
			}
		}
	}
}

static void poll_coproc_rx(void)
{
	uint8_t b;
	while (uart_pop(&b)) {
		switch (rx_mode) {
			case 0U:
				if (b == COPROC_SYNC_MAGIC) {
					rx_hdr[0] = b;
					rx_pos = 1U;
					rx_mode = 1U;
				} else if (b == COPROC_SYNC_SHORT) {
					rx_mode = 3U;
				}
				break;
			case 1U:
				rx_hdr[rx_pos++] = b;
				if (rx_pos >= COPROC_HDR_SIZE) {
					coproc_hdr_t h;
					memcpy(&h, rx_hdr, sizeof(h));
					rx_op = h.opcode;
					rx_want_len = h.length;
					rx_pos = 0U;
					if (rx_want_len == 0U) {
						handle_coproc_packet(rx_op, rx_buf, 0U);
						rx_mode = 0U;
					} else if (rx_want_len <= sizeof(rx_buf)) {
						rx_mode = 2U;
					} else {
						rx_mode = 0U;
					}
				}
				break;
			case 2U:
				rx_buf[rx_pos++] = b;
				if (rx_pos >= rx_want_len) {
					handle_coproc_packet(rx_op, rx_buf, rx_want_len);
					rx_mode = 0U;
				}
				break;
			case 3U:
				rx_op = b;
				rx_mode = 4U;
				break;
			case 4U:
				rx_want_len = b;
				rx_pos = 0U;
				if (rx_want_len == 0U) {
					handle_coproc_packet(rx_op, rx_buf, 0U);
					rx_mode = 0U;
				} else if (rx_want_len <= sizeof(rx_buf)) {
					rx_mode = 5U;
				} else {
					rx_mode = 0U;
				}
				break;
			case 5U:
				rx_buf[rx_pos++] = b;
				if (rx_pos >= rx_want_len) {
					handle_coproc_packet(rx_op, rx_buf, rx_want_len);
					rx_mode = 0U;
				}
				break;
			default:
				rx_mode = 0U;
				break;
		}
	}
}

static void draw_ui(void)
{
	/* Row 0: Banner */
	row_fg[0] = COL_WHITE; row_bg[0] = COL_BLUE;
	scr_puts(0, 1, "UZENETPHONE V1.0  COPROC VOICE");

	/* Row 2-4: Hardware & link status */
	row_fg[2] = esp_ready ? COL_GREEN : COL_YELLOW; row_bg[2] = COL_NAVY;
	scr_puts(2, 1, esp_ready ? "ESP8266: READY (CAP_VOICE)    " : "ESP8266: INITIALIZING...      ");

	row_fg[3] = mic_present ? COL_CYAN : COL_ORANGE; row_bg[3] = COL_NAVY;
	scr_puts(3, 1, mic_present ? "UZEMIC : P2 ATTINY85 DETECTED " : "UZEMIC : NO P2 MIC (TONES OK) ");

	row_fg[4] = call_active ? COL_LIME : COL_GRAY; row_bg[4] = COL_NAVY;
	if (net_mode == 0U)      scr_puts(4, 1, "MODE   : LOOPBACK SELF-TEST   ");
	else if (net_mode == 1U) scr_puts(4, 1, "MODE   : PEER A 44100->44101  ");
	else if (net_mode == 2U) scr_puts(4, 1, "MODE   : PEER B 44101->44100  ");
	else                     scr_puts(4, 1, "MODE   : UZENET PHONE (PSTN)  ");

	row_fg[5] = call_active ? COL_YELLOW : COL_GRAY; row_bg[5] = COL_NAVY;
	if (net_mode == 3U) {
		scr_puts(5, 1, "                              ");
		if (pstn_state.err_code == 1U) {
			row_fg[5] = COL_ORANGE;
			scr_puts(5, 1, "GW     : CONNECT UZENET FIRST ");
		} else if (pstn_state.call_state == 1U) {
			scr_puts(5, 1, "PSTN   : DIALING...           ");
		} else if (pstn_state.call_state == 2U) {
			scr_puts(5, 1, "PSTN   : RINGING...           ");
		} else if (pstn_state.call_state == 3U) {
			row_fg[5] = COL_LIME;
			scr_puts(5, 1, "PSTN   : ACTIVE  LEFT:");
			scr_put_u16(5, 23, pstn_state.remaining_sec, 4U);
			scr_puts(5, 27, "S ");
		} else if (pstn_state.call_state == 5U) {
			row_fg[5] = COL_RED;
			if (pstn_state.reason_code == 1U)      scr_puts(5, 1, "ERR    : GUEST DENIED (PSTN)  ");
			else if (pstn_state.reason_code == 3U) scr_puts(5, 1, "ERR    : DAILY QUOTA USED UP  ");
			else if (pstn_state.reason_code == 4U) scr_puts(5, 1, "ERR    : NUMBER BLOCKED       ");
			else if (pstn_state.reason_code == 5U) scr_puts(5, 1, "ERR    : NO SIP TRUNK SET     ");
			else if (pstn_state.reason_code == 6U) scr_puts(5, 1, "ERR    : LINE BUSY            ");
			else if (pstn_state.reason_code == 8U) scr_puts(5, 1, "ERR    : SIP AUTH FAILED      ");
			else                                   scr_puts(5, 1, "ERR    : CALL FAILED          ");
		} else if (pstn_state.trunk_kind == 2U) {
			row_fg[5] = COL_CYAN;
			scr_puts(5, 1, "TRUNK  : PERSONAL SIP (READY) ");
		} else if (pstn_state.trunk_kind == 1U) {
			row_fg[5] = COL_CYAN;
			scr_puts(5, 1, "TRUNK  : SHARED  LEFT:");
			scr_put_u16(5, 23, pstn_state.remaining_sec, 4U);
			scr_puts(5, 27, "S ");
		} else {
			scr_puts(5, 1, "TRUNK  : PRESS A TO ENTER NUM ");
		}
	} else {
		scr_puts(5, 1, call_active ? "CALL   : ACTIVE  " : "CALL   : IDLE    ");
		if (codec_preset == 0U)      scr_puts(5, 18, "ADPCM4 7.8K ");
		else if (codec_preset == 1U) scr_puts(5, 18, "ADPCM4 3.9K ");
		else                         scr_puts(5, 18, "PCM8   7.8K ");
	}

	/* Row 7-9: Live VU meters & buffers */
	row_fg[7] = mic_muted ? COL_RED : COL_LIME; row_bg[7] = COL_BLACK;
	scr_puts(7, 1, "TX MIC [");
	scr_put_bar(7, 9, mic_muted ? 0U : tx_vu, 12U);
	scr_puts(7, 21, mic_muted ? "] MUTED   " : (echo_duck ? "] DUCK ON " : "] LIVE    "));

	row_fg[8] = rx_vu ? COL_CYAN : COL_GRAY; row_bg[8] = COL_BLACK;
	scr_puts(8, 1, "RX SPK [");
	scr_put_bar(8, 9, (uint8_t)((rx_vu * 12U) / 7U), 12U);
	scr_puts(8, 21, "] PKT:");
	scr_put_u16(8, 27, pkts_rx, 4U);

	row_fg[9] = COL_GRAY; row_bg[9] = COL_BLACK;
	scr_puts(9, 1, "BUF:");
	scr_put_u16(9, 5, (uint8_t)(audio_wr - audio_rd), 3U);
	scr_puts(9, 8, "/256  TALK:");
	scr_puts(9, 19, (rx_talkers & 1U) ? "P0 " : "-- ");
	scr_puts(9, 22, (rx_talkers & 2U) ? "P1 " : "-- ");
	scr_puts(9, 25, "DTMF:");
	vram[9][30] = (uint8_t)(last_dtmf - 0x20U);

	/* Row 11-15: 4x3 Interactive Touch-Tone Keypad / PSTN Dialer */
	row_fg[11] = COL_WHITE; row_bg[11] = COL_DARK;
	if (net_mode == 3U) {
		scr_puts(11, 1, "DIAL:                         ");
		for (uint8_t i = 0U; i < dial_len && i < 15U; ++i) {
			vram[11][7U + i] = (uint8_t)((uint8_t)dial_buf[i] - 0x20U);
		}
		if (!call_active && dial_len < 15U) vram[11][7U + dial_len] = ('_' - 0x20U);
	} else {
		scr_puts(11, 1, "     TOUCH-TONE DTMF KEYPAD   ");
	}
	for (uint8_t r = 0U; r < 4U; ++r) {
		uint8_t sr = (uint8_t)(12U + r);
		row_fg[sr] = COL_YELLOW; row_bg[sr] = COL_DARK;
		scr_puts(sr, 0, "                                ");
		for (uint8_t c = 0U; c < 3U; ++c) {
			uint8_t x = (uint8_t)(7U + c * 6U);
			uint8_t sel = (r == key_row && c == key_col);
			vram[sr][x]     = sel ? ('>' - 0x20U) : ('[' - 0x20U);
			vram[sr][x + 1] = (uint8_t)(keypad[r][c] - 0x20U);
			vram[sr][x + 2] = sel ? ('<' - 0x20U) : (']' - 0x20U);
		}
	}

	/* Row 17-21: Controls legend */
	row_fg[17] = COL_CYAN;  row_bg[17] = COL_BLACK;
	scr_puts(17, 1, "START : CALL / HANG UP        ");
	row_fg[18] = COL_WHITE; row_bg[18] = COL_BLACK;
	scr_puts(18, 1, "SELECT: LOOP/PEER A/B/PSTN    ");
	row_fg[19] = COL_WHITE; row_bg[19] = COL_BLACK;
	scr_puts(19, 1, net_mode == 3U ? "A/B   : ADD DIGIT / BACKSPACE " : "A/B   : DIAL DTMF / DIAL TONE ");
	row_fg[20] = COL_WHITE; row_bg[20] = COL_BLACK;
	scr_puts(20, 1, "X / Y : MUTE MIC / CODEC RATE ");
	row_fg[21] = COL_GRAY;  row_bg[21] = COL_BLACK;
	scr_puts(21, 1, "L:DUCK  R:FX(");
	if (fx_mode == 0U)      scr_puts(21, 14, "CLEAN) ");
	else if (fx_mode == 1U) scr_puts(21, 14, "RADIO) ");
	else if (fx_mode == 2U) scr_puts(21, 14, "ROBOT) ");
	else                    scr_puts(21, 14, "PHONE) ");
	scr_puts(21, 21, "RCTRL:PTT ");
}

static void hw_init(void)
{
	/* Video DAC on PORTC, NTSC sync on PB0 */
	DDRC = 0xFFU;
	PORTC = 0U;
	DDRB = (1U << PB0);
	PORTB = (1U << PB0);

	/* Controller / UzeBus on PORTA (PA0/PA1 in, PA2/PA3 out) */
	DDRA = PIN_LATCH | PIN_CLK;
	PORTA = PIN_CLK;

	/* Release ESP8266 reset on PD3 */
	DDRD |= (1U << PD3);
	PORTD |= (1U << PD3);

	/* Audio PWM on Timer2 OC2A (PD7) */
	DDRD |= (1U << PD7);
	TCCR2A = (1U << COM2A1) | (1U << WGM21) | (1U << WGM20);
	TCCR2B = (1U << CS20);
	OCR2A = 0x80U;

	/* UART0 @ 115,200 baud (28.636363 MHz, U2X0=1, UBRR0=30 -> 0.23% err) */
	UCSR0A = (1U << U2X0);
	UBRR0H = 0U;
	UBRR0L = 30U;
	UCSR0B = (1U << RXEN0) | (1U << TXEN0);
	UCSR0C = (1U << UCSZ01) | (1U << UCSZ00);

	font_init();
	scr_clear(COL_WHITE, COL_BLACK);
	draw_ui();

	/* Timer1 CTC mode @ 28.636363 MHz (1820 cycles/scanline) */
	TCCR1A = 0U;
	TCCR1B = (1U << WGM12) | (1U << CS10);
	OCR1A = 1819U;
	TCNT1 = 0U;
	TIMSK1 = (1U << OCIE1A);

	set_sleep_mode(SLEEP_MODE_IDLE);
	sei();
}

int main(void)
{
	uint16_t prev_btn = 0U;
	uint16_t boot_frames = 0U;
	uint8_t  esp_stage = 0U; /* 0=wait boot, 1=sent AT+COPROC, 2=sent PING, 3=ready */
	uint8_t  tx_pkt[76];

	hw_init();

	for (;;) {
		/* Atomic sleep during active video so Timer1 ISR wakes with exact 0-cycle jitter */
		for (;;) {
			cli();
			if (vsync_flag) {
				vsync_flag = 0U;
				sei();
				break;
			}
			sleep_enable();
			sei();
			sleep_cpu();
			sleep_disable();
		}
		boot_frames++;

		/* 1. Probe P2 UzeMic on boot & periodically if unplugged */
		if (boot_frames == 4U || (!mic_present && (boot_frames & 63U) == 0U)) {
			uint8_t id;
			ubus_start();
			(void)ubus_xfer_p2(UZEMIC_CMD_PROBE);
			id = ubus_xfer_p2(0U);
			(void)ubus_xfer_p2(0U);
			ubus_idle();
			if (id == UZEMIC_DEVICE_ID) {
				mic_present = 1U;
				configure_mic_hardware();
			}
		}

		/* 2. Bring up ESP8266 AT+COPROC=1,115200 -> PING -> auto-start Loopback! */
		if (esp_stage == 0U) {
			uint8_t dummy;
			while (uart_pop(&dummy)) {}
			if (boot_frames >= 125U) { /* ~2.1s ESP boot banner settle */
				uart_enqueue_str("AT+COPROC=1,115200\r\n");
				esp_stage = 1U;
			}
		} else if (esp_stage == 1U) {
			uint8_t dummy;
			while (uart_pop(&dummy)) {}
			if (boot_frames >= 135U) {
				cp_send_full(COPROC_CMD_PING, NULL, 0U);
				esp_stage = 2U;
			}
		} else {
			poll_coproc_rx();
			if (esp_stage == 2U && esp_ready) {
				esp_stage = 3U;
				start_call(); /* Auto-start in LOOPBACK so audio works immediately! */
			} else if (esp_stage == 2U && (boot_frames & 31U) == 0U) {
				cp_send_full(COPROC_CMD_PING, NULL, 0U);
			}
		}

		/* 3. Handle P1 SNES controller input */
		{
			uint16_t btn = read_snes_p1();
			uint16_t edge = (uint16_t)(btn & ~prev_btn);
			prev_btn = btn;

			if (edge & BTN_UP)    { key_row = (key_row == 0U) ? 3U : (uint8_t)(key_row - 1U); }
			if (edge & BTN_DOWN)  { key_row = (key_row >= 3U) ? 0U : (uint8_t)(key_row + 1U); }
			if (edge & BTN_LEFT)  { key_col = (key_col == 0U) ? 2U : (uint8_t)(key_col - 1U); }
			if (edge & BTN_RIGHT) { key_col = (key_col >= 2U) ? 0U : (uint8_t)(key_col + 1U); }

			if (esp_ready) {
				if (edge & BTN_START) {
					if (call_active) stop_call();
					else if (net_mode != 3U || dial_len >= 3U) start_call();
				}
				if (edge & BTN_SELECT) {
					if (call_active && net_mode == 3U) stop_call();
					net_mode = (uint8_t)((net_mode + 1U) % 4U);
					if (net_mode == 3U) {
						if (call_active) stop_call();
						send_pstn_dial_cmd(COPROC_VOICE_DIAL_INFO, NULL, 0U);
					} else if (call_active) {
						start_call();
					}
				}
				if (edge & BTN_Y) {
					codec_preset = (uint8_t)((codec_preset + 1U) % 3U);
					if (call_active) start_call();
				}
				if (edge & BTN_X) {
					mic_muted ^= 1U;
					if (call_active) apply_voice_ctrl();
				}
				if (edge & BTN_L) {
					echo_duck ^= 1U;
					if (call_active) apply_voice_ctrl();
				}
				if (edge & BTN_R) {
					fx_mode = (uint8_t)((fx_mode + 1U) & 3U);
					if (call_active) apply_voice_ctrl();
				}
				if (edge & BTN_A) {
					last_dtmf = (uint8_t)keypad[key_row][key_col];
					if (net_mode == 3U) {
						if (!call_active) {
							if (dial_len < 15U) dial_buf[dial_len++] = (char)last_dtmf;
						} else {
							char d = (char)last_dtmf;
							send_pstn_dial_cmd(COPROC_VOICE_DIAL_DTMF, &d, 1U);
							send_dtmf_tone(last_dtmf, 140U);
						}
					} else {
						send_dtmf_tone(last_dtmf, 160U);
					}
				}
				if (edge & BTN_B) {
					if (net_mode == 3U && !call_active) {
						if (dial_len > 0U) dial_len--;
					} else {
						last_dtmf = 'D';
						send_dtmf_tone(UN_VOICE_TONE_DIAL, 400U);
					}
				}
			}
		}

		/* Poll PSTN call/quota state ~4x/sec while in PSTN mode */
		if (esp_ready && net_mode == 3U && (++pstn_poll_div >= 15U)) {
			pstn_poll_div = 0U;
			send_pstn_dial_cmd(COPROC_VOICE_DIAL_POLL, NULL, 0U);
		}

		/* 4. Per-frame full-duplex Voice Tick (UzeMic -> UART TX, UART RX -> OCR2A ring) */
		if (esp_ready && call_active) {
			uint8_t mic_flags = 0U;
			uint8_t orig_avail = 0U;
			uint8_t avail = 0U;
			uint8_t max_tx = (codec_preset == 1U) ? 36U : UZEMIC_MAX_BURST_BYTES;
			uint8_t used = (uint8_t)(audio_wr - audio_rd);
			uint8_t frame_samp = (codec_preset == 1U) ? 66U : 131U;
			uint8_t predicted = (used > frame_samp) ? (uint8_t)(used - frame_samp) : 0U;
			uint8_t target = (codec_preset == 1U) ? 120U : 196U;
			uint8_t need = (predicted < target) ? (uint8_t)(target - predicted) : 0U;
			uint8_t rx_want = (active_uart_codec() == UN_VOICE_CODEC_ADPCM4)
			                      ? (uint8_t)((need + 1U) >> 1U) : need;
			if (rx_want > 72U) rx_want = 72U;

			/* Stall watchdog: recover automatically if a UART reply was ever dropped/desynced */
			if (tick_inflight > 0U) {
				tick_stale_frames++;
				if (tick_stale_frames >= 8U) {
					tick_inflight = 0U;
					tick_stale_frames = 0U;
					rx_mode = 0U;
				}
			}

			if (mic_present && !mic_muted) {
				ubus_start();
				(void)ubus_xfer_p2(UZEMIC_CMD_READ);
				mic_flags = ubus_xfer_p2(0U);
				orig_avail = ubus_xfer_p2(0U);
				avail = (orig_avail > max_tx) ? max_tx : orig_avail;
				for (uint8_t i = 0U; i < avail; ++i) {
					tx_pkt[2U + i] = ubus_xfer_p2(0U);
				}
				if (orig_avail > max_tx) {
					(void)ubus_xfer_p2(UZEMIC_CMD_END);
				}
				ubus_idle();
				tx_vu = (avail > 0U) ? ((mic_flags & UZEMIC_FLAG_VAD_ACTIVE) ? 10U : 4U) : 0U;
			} else {
				tx_vu = 0U;
			}

			tx_pkt[0] = (uint8_t)(mic_flags & (UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_PTT_ACTIVE));
			tx_pkt[1] = rx_want;
			if (tick_inflight < 3U && (uint8_t)(uart_tx_wr - uart_tx_rd) < 128U) {
				cp_send_short(COPROC_CMD_VOICE_TICK, tx_pkt, (uint8_t)(2U + avail));
				tick_inflight++;
			}
		}

		/* 5. Refresh UI text */
		draw_ui();
	}
}
