/*
 *  ATmega644 AVR End-to-End Voice Coprocessor ("UzeNetPhone") Test Cartridge
 *
 *  Exercises the entire hardware/emulator stack on TWO live CUzeboxEX instances:
 *    Virtual ATtiny85 UzeMic (P2 UzeBus) -> ATmega644 A -> UART 115200 ->
 *    UzeNet Coprocessor Voice (ADPCM + 2-frame UDP bundle) -> Real UDP Loopback ->
 *    UzeNet Coprocessor Voice B (jitter buffer + multi-peer mix + VU + talkers) ->
 *    UART 115200 -> ATmega644 B -> IMA-ADPCM decode & waveform verification!
 *
 *  Also verifies COPROC_CAP_VOICE in PING, COPROC_SYNC_SHORT (0xA6) VOICE_TICK,
 *  local DTMF tone synthesis (VOICE_DTMF), and clean VOICE_CLOSE.
 */

#include <avr/io.h>
#include <util/delay.h>
#include <stdint.h>
#include <string.h>

#include "uzemic_protocol.h"
#include "uzenet_coproc.h"
#include "un_voice_core.h"

#ifndef LOCAL_PORT
#define LOCAL_PORT  44100U
#endif
#ifndef REMOTE_PORT
#define REMOTE_PORT 44101U
#endif
#ifndef PEER_ID
#define PEER_ID     0U
#endif
#ifndef REMOTE_PEER_ID
#define REMOTE_PEER_ID 1U
#endif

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

/* ---- UART0 @ 115200 baud (28.636363 MHz, U2X0=1, UBRR0=30 -> 0.23% err) ---- */
static void uart_init(void)
{
	UCSR0A = (1U << U2X0);
	UBRR0H = 0U;
	UBRR0L = 30U;
	UCSR0B = (1U << RXEN0) | (1U << TXEN0);
	UCSR0C = (1U << UCSZ01) | (1U << UCSZ00);
}

static void uart_tx(uint8_t b)
{
	while (!(UCSR0A & (1U << UDRE0))){}
	UDR0 = b;
}

static void uart_tx_buf(const uint8_t *p, uint16_t n)
{
	while (n--) uart_tx(*p++);
}

static uint8_t uart_rx_timeout(uint8_t *out, uint32_t spins)
{
	while (spins--) {
		if (UCSR0A & (1U << RXC0)) {
			*out = UDR0;
			return 1U;
		}
	}
	return 0U;
}

static void uart_drain(uint16_t ms)
{
	uint8_t dummy;
	while (ms--) {
		_delay_ms(1);
		while (UCSR0A & (1U << RXC0)) dummy = UDR0;
	}
	(void)dummy;
}

/* ---- UzeBus P2 UzeMic helpers ---- */
static void ubus_start(void)
{
	PORTA = PIN_CLK;   _delay_us(3);
	PORTA = PIN_LATCH; _delay_us(3);
	PORTA = PIN_CLK;   _delay_us(3);
}

static uint8_t ubus_xfer_p2(uint8_t tx)
{
	uint8_t rx = 0U;
	for (uint8_t bit = 0U; bit < 8U; ++bit) {
		uint8_t latch = (tx & 0x80U) ? PIN_LATCH : 0U;
		tx <<= 1U;
		PORTA = PIN_CLK | latch;
		_delay_us(1);
		PORTA = latch;
		_delay_us(1);
		rx <<= 1U;
		if (PINA & PIN_P2_DATA) rx |= 1U;
		PORTA = PIN_CLK | latch;
	}
	_delay_us(8);
	return rx;
}

static void ubus_idle(void)
{
	PORTA = PIN_CLK;
	_delay_us(3);
}

/* ---- Coprocessor framing helpers (NO_CRC standard & 0xA6 short frames) ---- */
static uint8_t cp_seq = 1U;

static uint8_t cp_crc8(const uint8_t *p, uint8_t n)
{
	uint8_t crc = 0U;
	while (n--) {
		crc ^= *p++;
		for (uint8_t b = 0U; b < 8U; ++b) {
			crc = (crc & 1U) ? (uint8_t)((crc >> 1) ^ 0x8CU) : (uint8_t)(crc >> 1);
		}
	}
	return crc;
}

static void cp_send_ping_open(void)
{
	uint8_t frm[7];
	frm[0] = COPROC_SYNC_MAGIC;
	frm[1] = COPROC_CMD_PING;
	frm[2] = cp_seq++;
	frm[3] = 0U;
	frm[4] = 0U;
	frm[5] = 0U;
	frm[6] = cp_crc8(frm, 6U);
	uart_tx_buf(frm, sizeof(frm));
}

static void cp_send_full(uint8_t op, const void *data, uint16_t len)
{
	coproc_hdr_t h;
	h.magic = COPROC_SYNC_MAGIC;
	h.opcode = op;
	h.seq = cp_seq++;
	h.flags = COPROC_FLAG_NO_CRC;
	h.length = len;
	uart_tx_buf((const uint8_t *)&h, sizeof(h));
	if (len && data) uart_tx_buf((const uint8_t *)data, len);
}

static uint8_t cp_recv_full(uint8_t *out_op, uint8_t *out_buf, uint16_t cap, uint16_t *out_len)
{
	uint8_t b;
	coproc_hdr_t h;
	uint8_t *hp = (uint8_t *)&h;
	for (uint16_t tries = 0; tries < 2000U; ++tries) {
		if (!uart_rx_timeout(&b, 8000UL)) return 0U;
		if (b == COPROC_SYNC_MAGIC) { hp[0] = b; break; }
		if (tries == 1999U) return 0U;
	}
	for (uint8_t i = 1U; i < sizeof(h); ++i) {
		if (!uart_rx_timeout(&hp[i], 40000UL)) return 0U;
	}
	if (h.length > cap) return 0U;
	for (uint16_t i = 0; i < h.length; ++i) {
		if (!uart_rx_timeout(&out_buf[i], 40000UL)) return 0U;
	}
	if (!(h.flags & COPROC_FLAG_NO_CRC)) {
		uint8_t crc;
		if (!uart_rx_timeout(&crc, 40000UL)) return 0U;
	}
	*out_op = h.opcode;
	*out_len = h.length;
	return 1U;
}

static void cp_send_short(uint8_t op, const void *data, uint8_t len)
{
	uart_tx(COPROC_SYNC_SHORT);
	uart_tx(op);
	uart_tx(len);
	if (len && data) uart_tx_buf((const uint8_t *)data, len);
}

static uint8_t cp_recv_short(uint8_t *out_op, uint8_t *out_buf, uint8_t cap, uint8_t *out_len)
{
	uint8_t b, op, len;
	for (uint16_t tries = 0; tries < 2000U; ++tries) {
		if (!uart_rx_timeout(&b, 8000UL)) return 0U;
		if (b == COPROC_SYNC_SHORT) break;
		if (tries == 1999U) return 0U;
	}
	if (!uart_rx_timeout(&op, 40000UL)) return 0U;
	if (!uart_rx_timeout(&len, 40000UL)) return 0U;
	if (len > cap) return 0U;
	for (uint8_t i = 0; i < len; ++i) {
		if (!uart_rx_timeout(&out_buf[i], 40000UL)) return 0U;
	}
	*out_op = op;
	*out_len = len;
	return 1U;
}

int main(void)
{
	uint8_t rsp_op = 0U, rx_short_len = 0U;
	uint16_t rsp_len = 0U;
	uint8_t buf[160];
	uint8_t tx_pkt[80];
	uzemic_adpcm_state_t dec;
	int16_t peak = 0;
	int16_t prev = 0;
	uint16_t total_rx_bytes = 0U;
	uint16_t total_zcross = 0U;
	uint8_t seen_talkers = 0U;
	uint8_t max_vu = 0U;

	*RESULT_ADDR = 0x01;
	DDRA = PIN_LATCH | PIN_CLK;
	PORTA = PIN_CLK;

	/* Release ESP8266 reset pin (PD3) and allow emulated ESP boot banner to finish */
	DDRD |= (1U << PD3);
	PORTD |= (1U << PD3);
	uart_init();
	uart_drain(2000);

	/* 1. Enter standalone coprocessor via binary CRC-8 PING open & verify COPROC_CAP_VOICE */
	cp_send_ping_open();
	if (!cp_recv_full(&rsp_op, buf, sizeof(buf), &rsp_len) ||
	    rsp_op != COPROC_RSP_PONG || rsp_len < sizeof(coproc_rsp_pong_t)) {
		fail(0xE2, rsp_op, (uint8_t)rsp_len, 0);
	}
	{
		coproc_rsp_pong_t pong;
		memcpy(&pong, buf, sizeof(pong));
		if ((pong.capabilities & COPROC_CAP_VOICE) == 0UL) {
			fail(0xE3, (uint8_t)pong.capabilities, (uint8_t)(pong.capabilities >> 8), 0);
		}
	}

	/* 3. Probe & configure P2 UzeMic (7867 Hz 4-bit IMA-ADPCM) */
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_PROBE);
	{
		uint8_t id = ubus_xfer_p2(0U);
		(void)ubus_xfer_p2(0U);
		ubus_idle();
		if (id != UZEMIC_DEVICE_ID) fail(0xE4, id, 0, 0);
	}
	ubus_start();
	(void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
	(void)ubus_xfer_p2(UZEMIC_CFG_RATE_7867 | UZEMIC_CFG_RESET_BUF);
	(void)ubus_xfer_p2(0U);
	ubus_idle();

	/* 4. Open UDP P2P voice session to peer instance on 127.0.0.1 */
	{
		const char host[] = "127.0.0.1";
		uint8_t open_req[sizeof(coproc_cmd_voice_open_t) + 9U];
		coproc_cmd_voice_open_t cmd;
		memset(&cmd, 0, sizeof(cmd));
		cmd.mode = UN_VOICE_MODE_P2P_UDP;
		cmd.uart_codec = UN_VOICE_CODEC_ADPCM4;
		cmd.net_codec = UN_VOICE_CODEC_ADPCM4;
		cmd.sample_div = 2U;
		cmd.cfg_flags = UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI;
		cmd.peer_id = PEER_ID;
		cmd.local_port = LOCAL_PORT;
		cmd.remote_port = REMOTE_PORT;
		cmd.room_id = 0x1234UL;
		cmd.host_len = 9U;
		memcpy(open_req, &cmd, sizeof(cmd));
		memcpy(open_req + sizeof(cmd), host, 9U);

		cp_send_full(COPROC_CMD_VOICE_OPEN, open_req, sizeof(open_req));
		if (!cp_recv_full(&rsp_op, buf, sizeof(buf), &rsp_len) ||
		    rsp_op != COPROC_RSP_VOICE_STATUS || rsp_len < sizeof(coproc_rsp_voice_status_t)) {
			fail(0xE5, rsp_op, (uint8_t)rsp_len, 0);
		}
		coproc_rsp_voice_status_t st;
		memcpy(&st, buf, sizeof(st));
		if (st.err_code != 0U || st.local_port != LOCAL_PORT) {
			fail(0xE6, st.err_code, (uint8_t)st.local_port, (uint8_t)(st.local_port >> 8));
		}
	}

	/* 5. Stream UzeMic -> Coprocessor -> UDP -> Peer Coprocessor -> AVR for ~35 frames */
	uzemic_adpcm_reset(&dec);
	for (uint8_t frame = 0U; frame < 45U; ++frame) {
		uint8_t mic_flags, avail;
		_delay_ms(16);

		/* Poll P2 UzeMic over UzeBus */
		ubus_start();
		(void)ubus_xfer_p2(UZEMIC_CMD_READ);
		mic_flags = ubus_xfer_p2(0U);
		avail = ubus_xfer_p2(0U);
		if (avail > 66U) avail = 66U;
		tx_pkt[0] = (uint8_t)(mic_flags & (UZEMIC_FLAG_TX_RESET | UZEMIC_FLAG_PTT_ACTIVE));
		tx_pkt[1] = 66U; /* rx_want */
		for (uint8_t i = 0U; i < avail; ++i) {
			tx_pkt[2U + i] = ubus_xfer_p2(0U);
		}
		if (avail < 66U) {
			/* Already finished burst cleanly */
		} else {
			(void)ubus_xfer_p2(UZEMIC_CMD_END);
		}
		ubus_idle();

		/* Send compact 0xA6 short-frame VOICE_TICK */
		cp_send_short(COPROC_CMD_VOICE_TICK, tx_pkt, (uint8_t)(2U + avail));
		if (!cp_recv_short(&rsp_op, buf, sizeof(buf), &rx_short_len) ||
		    rsp_op != COPROC_RSP_VOICE_TICK || rx_short_len < 2U) {
			fail(0xE7, rsp_op, rx_short_len, frame);
		}

		uint8_t st = buf[0];
		uint8_t talkers = buf[1];
		uint8_t rx_n = (uint8_t)(rx_short_len - 2U);
		if ((st & UN_VOICE_ST_RX_ACTIVE) && rx_n > 0U) {
			uint8_t vu = (uint8_t)(st >> UN_VOICE_ST_PEAK_SHIFT);
			if (vu > max_vu) max_vu = vu;
			seen_talkers |= talkers;
			if (st & UN_VOICE_ST_RX_RESET) uzemic_adpcm_reset(&dec);
			total_rx_bytes += rx_n;
			for (uint8_t i = 0U; i < rx_n; ++i) {
				uint8_t b = buf[2U + i];
				for (uint8_t n = 0U; n < 2U; ++n) {
					uint8_t nib = (n == 0U) ? (b & 0x0FU) : (b >> 4U);
					int16_t s = uzemic_adpcm_decode_nibble(&dec, nib);
					int16_t mag = (s < 0) ? (int16_t)(-s) : s;
					if (mag > peak) peak = mag;
					if ((prev < 0 && s >= 0) || (prev >= 0 && s < 0)) total_zcross++;
					prev = s;
				}
			}
		}
		if (total_rx_bytes >= 200U && total_zcross >= 24U && peak >= 8000 &&
		    (seen_talkers & (uint8_t)(1U << REMOTE_PEER_ID))) {
			break;
		}
	}

	if (total_rx_bytes < 130U || peak < 8000 || total_zcross < 12U ||
	    !(seen_talkers & (uint8_t)(1U << REMOTE_PEER_ID)) || max_vu < 2U) {
		fail(0xE8, (uint8_t)(peak >> 8), seen_talkers, (uint8_t)total_rx_bytes);
	}

	/* 6. Test local DTMF tone generation inside coprocessor + VOICE_CLOSE */
	{
		coproc_cmd_voice_dtmf_t dt;
		dt.tone_id = '5';
		dt.flags = UN_VOICE_DTMF_LOCAL;
		dt.duration_ms = 80U;
		cp_send_full(COPROC_CMD_VOICE_DTMF, &dt, sizeof(dt));
		if (!cp_recv_full(&rsp_op, buf, sizeof(buf), &rsp_len) ||
		    rsp_op != COPROC_RSP_VOICE_STATUS || buf[0] != 0U) {
			fail(0xE9, rsp_op, buf[0], 0);
		}
		tx_pkt[0] = 0U;
		tx_pkt[1] = 66U;
		cp_send_short(COPROC_CMD_VOICE_TICK, tx_pkt, 2U);
		if (!cp_recv_short(&rsp_op, buf, sizeof(buf), &rx_short_len) ||
		    rsp_op != COPROC_RSP_VOICE_TICK || !(buf[0] & UN_VOICE_ST_RX_ACTIVE) || rx_short_len < 68U) {
			fail(0xEA, rsp_op, buf[0], rx_short_len);
		}

		cp_send_full(COPROC_CMD_VOICE_CLOSE, NULL, 0U);
		if (!cp_recv_full(&rsp_op, buf, sizeof(buf), &rsp_len) ||
		    rsp_op != COPROC_RSP_VOICE_STATUS || buf[1] != UN_VOICE_CALL_IDLE) {
			fail(0xEB, rsp_op, buf[0], buf[1]);
		}
	}

	DEBUG_ADDR[0] = (uint8_t)(peak >> 8);
	DEBUG_ADDR[1] = seen_talkers;
	DEBUG_ADDR[2] = max_vu;
	*RESULT_ADDR = 0x80;
	for (;;){}
}
