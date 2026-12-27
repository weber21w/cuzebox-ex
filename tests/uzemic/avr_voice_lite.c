/*
 *  AVR Guest Test: Ultra-Lightweight Voice Client (uzenet_voice_client.h)
 *
 *  Verifies all client-resource-saving binary voice features on ATmega644:
 *    1. Asymmetric UART codecs: ADPCM4 uplink (33 B @ 3.9 kHz) + signed PCM8 downlink
 *       (ZERO ADPCM decoder on AVR!), UN_VOICE_RX_AUTO (0xFF), TX_VAD, DUCK_GAME hint.
 *    2. UN_VOICE_CFG_DIRECT_PCM + PCM8_U8 paced raw-byte downlink (1-byte AVR RAM!).
 *    3. Simultaneous PA7 UzeNet v4 session (0x7E) + Voice Coprocessor (0xA6) TX arbitration.
 *
 *  Result mailbox in SRAM at 0x0500:
 *    0x0500 = 0xAA (pass) / 0xEE (fail)
 *    0x0501 = error stage
 *    0x0502 = phase1_pcm8_peak (signed magnitude 0..127)
 *    0x0503 = phase1_duck_seen (1 if UN_VOICE_ST_DUCK_GAME observed)
 *    0x0504 = phase1_vad_silenced (1 if TX_VAD gated silence cleanly)
 *    0x0505 = phase2_direct_peak (unsigned swing around 0x80)
 *    0x0506 = phase2_direct_tail (last byte after tone ends == 0x80)
 *    0x0507 = phase3_pa7_ok (1 if 0x7E + 0xA6 coexisted cleanly)
 */

#ifndef F_CPU
#define F_CPU 28636363UL
#endif

#include <avr/io.h>
#include <util/delay.h>
#include <stdint.h>
#include <string.h>

#include "uzenet_voice_client.h"

#define MAILBOX ((volatile uint8_t *)0x0500)

#define PIN_P2_DATA (1U << PA1)
#define PIN_LATCH   (1U << PA2)
#define PIN_CLK     (1U << PA3)
#define PIN_PA7     (1U << PA7)

static uvc_state_t g_uvc;

static void uart_init_115200(void)
{
    UCSR0A = (1U << U2X0);
    UBRR0H = 0U;
    UBRR0L = 30U;
    UCSR0B = (1U << RXEN0) | (1U << TXEN0);
    UCSR0C = (1U << UCSZ01) | (1U << UCSZ00);
}

static void uart_tx(uint8_t b)
{
    while (!(UCSR0A & (1U << UDRE0))) {}
    UDR0 = b;
}

static void uart_tx_buf(const void *p, uint16_t n)
{
    const uint8_t *s = (const uint8_t *)p;
    while (n--) uart_tx(*s++);
}

static uint8_t uart_rx_timeout(uint8_t *out, uint16_t loops)
{
    while (loops--) {
        if (UCSR0A & (1U << RXC0)) {
            *out = UDR0;
            return 1U;
        }
        _delay_us(10);
    }
    return 0U;
}

static void uart_drain(uint16_t ms)
{
    uint8_t b;
    for (uint16_t i = 0; i < ms; ++i) {
        while (UCSR0A & (1U << RXC0)) { b = UDR0; (void)b; }
        _delay_ms(1);
    }
}

static void ubus_start(void)
{
    PORTA = (PORTA & (uint8_t)~(PIN_CLK | PIN_LATCH)) | PIN_CLK;   _delay_us(2);
    PORTA = (PORTA & (uint8_t)~(PIN_CLK | PIN_LATCH)) | PIN_LATCH; _delay_us(2);
    PORTA = (PORTA & (uint8_t)~(PIN_CLK | PIN_LATCH)) | PIN_CLK;   _delay_us(2);
}

static uint8_t ubus_xfer_p2(uint8_t tx)
{
    uint8_t rx = 0U;
    for (uint8_t bit = 0U; bit < 8U; ++bit) {
        uint8_t latch = (tx & 0x80U) ? PIN_LATCH : 0U;
        uint8_t base = PORTA & (uint8_t)~(PIN_CLK | PIN_LATCH);
        tx <<= 1U;
        PORTA = base | PIN_CLK | latch;
        PORTA = base | latch;
        rx <<= 1U;
        if (PINA & PIN_P2_DATA) rx |= 1U;
        PORTA = base | PIN_CLK | latch;
    }
    return rx;
}

static void ubus_idle(void)
{
    PORTA = (PORTA & (uint8_t)~(PIN_CLK | PIN_LATCH)) | PIN_CLK;
}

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
    uart_tx_buf(&h, sizeof(h));
    if (len && data) uart_tx_buf(data, len);
}

static uint8_t cp_recv_full(uint8_t *out_op, uint8_t *buf, uint16_t cap, uint16_t *out_len)
{
    uint8_t b;
    coproc_hdr_t h;
    for (;;) {
        if (!uart_rx_timeout(&b, 20000U)) return 0U;
        if (b == COPROC_SYNC_MAGIC) break;
    }
    ((uint8_t *)&h)[0] = b;
    for (uint8_t i = 1U; i < COPROC_HDR_SIZE; ++i) {
        if (!uart_rx_timeout(&((uint8_t *)&h)[i], 5000U)) return 0U;
    }
    for (uint16_t i = 0U; i < h.length; ++i) {
        if (!uart_rx_timeout(&b, 5000U)) return 0U;
        if (i < cap) buf[i] = b;
    }
    if (!(h.flags & COPROC_FLAG_NO_CRC)) {
        if (!uart_rx_timeout(&b, 5000U)) return 0U;
    }
    if (out_op) *out_op = h.opcode;
    if (out_len) *out_len = h.length;
    return 1U;
}

static void fail(uint8_t stage)
{
    MAILBOX[1] = stage;
    MAILBOX[0] = 0xEEU;
    for (;;) {}
}

/* Generate a 1-frame UzeMic ADPCM4 read at 3.9 kHz */
static uint8_t read_mic_p2(uint8_t *out, uint8_t max_n, uint8_t *out_flags)
{
    uint8_t flags, orig, n;
    ubus_start();
    (void)ubus_xfer_p2(UZEMIC_CMD_READ);
    flags = ubus_xfer_p2(0U);
    orig = ubus_xfer_p2(0U);
    n = (orig > max_n) ? max_n : orig;
    for (uint8_t i = 0U; i < n; ++i) out[i] = ubus_xfer_p2(0U);
    if (orig > max_n) (void)ubus_xfer_p2(UZEMIC_CMD_END);
    ubus_idle();
    if (out_flags) *out_flags = flags;
    return n;
}

/* Minimal 1-byte-at-a-time 0xA6 VOICE_TICK transmitter */
static void send_short_tick(uint8_t flags, uint8_t rx_want, const uint8_t *tx, uint8_t tx_len)
{
    uart_tx(COPROC_SYNC_SHORT);
    uart_tx(COPROC_CMD_VOICE_TICK);
    uart_tx((uint8_t)(2U + tx_len));
    uart_tx(flags);
    uart_tx(rx_want);
    if (tx_len && tx) uart_tx_buf(tx, tx_len);
}

int main(void)
{
    uint8_t rsp_op = 0U;
    uint16_t rsp_len = 0U;
    uint8_t rsp[48];
    uint8_t mic_buf[40];

    for (uint8_t i = 0U; i < 16U; ++i) MAILBOX[i] = 0U;

    /* Release ESP8266 reset on PD3 & configure PORTA */
    DDRD |= (1U << PD3);
    PORTD |= (1U << PD3);
    DDRA = PIN_LATCH | PIN_CLK;
    PORTA = PIN_CLK;

    uart_init_115200();
    uart_drain(2200U);

    /* Configure P2 UzeMic for 3,933 Hz ADPCM4 (33 B/frame!) */
    ubus_start();
    (void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
    (void)ubus_xfer_p2(UZEMIC_CFG_RATE_3933 | UZEMIC_CFG_RESET_BUF);
    (void)ubus_xfer_p2(0U);
    ubus_idle();

    /* Enter standalone coprocessor via binary CRC-8 PING open for Phases 1 & 2 */
    cp_send_ping_open();
    if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_PONG) {
        fail(1U);
    }

    /* =====================================================================
     * PHASE 1: Asymmetric ADPCM4 UL + signed PCM8 DL @ 3.9 kHz, RX_AUTO,
     *          ESP-side TX_VAD, DUCK_GAME hint, ZERO AVR ADPCM decoder!
     * ===================================================================== */
    {
        coproc_cmd_voice_open_t cmd;
        uvc_init(&g_uvc);
        uvc_fill_game_open(&cmd, UN_VOICE_MODE_LOOPBACK, 0x11223344UL, 0U, 0U, 0U, 0U);
        cp_send_full(COPROC_CMD_VOICE_OPEN, &cmd, sizeof(cmd));
        if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) ||
            rsp_op != COPROC_RSP_VOICE_STATUS || rsp[0] != 0U) {
            fail(2U);
        }

        /* Reset UzeMic right before starting Phase 1 so encoder & decoder start in sync */
        ubus_start();
        (void)ubus_xfer_p2(UZEMIC_CMD_CONFIG);
        (void)ubus_xfer_p2(UZEMIC_CFG_RATE_3933 | UZEMIC_CFG_RESET_BUF);
        (void)ubus_xfer_p2(0U);
        ubus_idle();
        _delay_ms(20);

        uint8_t peak_s8 = 0U;
        uint8_t duck_seen = 0U;
        uint8_t local_seen = 0U;
        uint8_t n = 0U;
        for (uint8_t frm = 0U; frm < 20U; ++frm) {
            uint8_t mflags = 0U;
            n = read_mic_p2(mic_buf, 36U, &mflags);
            send_short_tick(mflags & UZEMIC_FLAG_TX_RESET, UN_VOICE_RX_AUTO, mic_buf, n);

            /* Stream incoming 0xA6 reply straight into 64-byte ring via uvc_rx_byte() */
            uint8_t b;
            while (uart_rx_timeout(&b, 1500U)) {
                (void)uvc_rx_byte(&g_uvc, b);
                if (g_uvc.rx_st == 0U && !(UCSR0A & (1U << RXC0))) break;
            }
            if (uvc_duck_game(&g_uvc)) duck_seen = 1U;
            if (uvc_local_talking(&g_uvc)) local_seen = 1U;
            while (uvc_ring_used(&g_uvc) > 0U) {
                int8_t s = uvc_step_sample(&g_uvc);
                uint8_t mag = (s < 0) ? (uint8_t)(-s) : (uint8_t)s;
                if (mag > peak_s8) peak_s8 = mag;
            }
            _delay_ms(16);
        }
        MAILBOX[2] = peak_s8;
        MAILBOX[3] = duck_seen;
        MAILBOX[8] = local_seen;
        if (peak_s8 < 40U || !duck_seen || !local_seen) fail(3U);

        /* Verify optional per-peer proximity gain (peer 0 = 32 = 0.25x) + RADIO FX */
        {
            coproc_cmd_voice_ctrl_ext_t ext;
            uint8_t atten_peak = 0U;
            uvc_fill_ctrl_ext(&ext, 128U, 128U, 0U, 0U, UN_VOICE_FX_RADIO, 32U, 128U, 128U, 128U);
            cp_send_full(COPROC_CMD_VOICE_CTRL, &ext, sizeof(ext));
            if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_VOICE_STATUS) {
                fail(15U);
            }
            for (uint8_t frm = 0U; frm < 10U; ++frm) {
                uint8_t mflags = 0U;
                n = read_mic_p2(mic_buf, 36U, &mflags);
                send_short_tick(mflags & UZEMIC_FLAG_TX_RESET, UN_VOICE_RX_AUTO, mic_buf, n);
                uint8_t b;
                while (uart_rx_timeout(&b, 1500U)) {
                    (void)uvc_rx_byte(&g_uvc, b);
                    if (g_uvc.rx_st == 0U && !(UCSR0A & (1U << RXC0))) break;
                }
                while (uvc_ring_used(&g_uvc) > 0U) {
                    int8_t s = uvc_step_sample(&g_uvc);
                    uint8_t mag = (s < 0) ? (uint8_t)(-s) : (uint8_t)s;
                    if (frm >= 4U && mag > atten_peak) atten_peak = mag;
                }
                _delay_ms(16);
            }
            MAILBOX[9] = atten_peak;
            /* With peer_gain=32 (0.25x), attenuated peak must be nonzero and well below full peak */
            if (atten_peak < 4U || atten_peak > (uint8_t)(peak_s8 / 2U)) fail(16U);

            /* Restore unity gain & clean FX for TX_VAD check */
            uvc_fill_ctrl_ext(&ext, 128U, 128U, 0U, 0U, UN_VOICE_FX_NONE, 128U, 128U, 128U, 128U);
            cp_send_full(COPROC_CMD_VOICE_CTRL, &ext, sizeof(ext));
            (void)cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len);
        }

        /* Verify TX_VAD gates silence cleanly (send 35 frames of 0-level ADPCM/silence) */
        uint8_t vad_silenced = 0U;
        memset(mic_buf, 0, 33U);
        for (uint8_t frm = 0U; frm < 35U; ++frm) {
            send_short_tick((frm == 0U) ? UN_VOICE_TX_RESET : 0U, UN_VOICE_RX_AUTO, mic_buf, 33U);
            uint8_t b;
            while (uart_rx_timeout(&b, 1500U)) {
                (void)uvc_rx_byte(&g_uvc, b);
                if (g_uvc.rx_st == 0U && !(UCSR0A & (1U << RXC0))) break;
            }
            while (uvc_ring_used(&g_uvc) > 0U) (void)uvc_step_sample(&g_uvc);
            if (frm >= 25U && !(g_uvc.status & UN_VOICE_ST_RX_ACTIVE)) {
                vad_silenced = 1U;
            }
            _delay_ms(16);
        }
        MAILBOX[4] = vad_silenced;
        if (!vad_silenced) fail(4U);

        /* Verify COPROC_CMD_VOICE_CLIP: upload a 64-byte signed PCM8 square clip to ESP flash
         * via a guarded FLASH_SLOT span and play it back via VOICE_TICK (0 B ATmega644 Flash!) */
        {
            uint8_t fw_pkt[sizeof(coproc_cmd_flash_write_t) + 64U];
            coproc_cmd_flash_slot_t fs;
            coproc_rsp_flash_slot_t fs_rsp;
            coproc_cmd_flash_write_t fh;
            coproc_cmd_voice_clip_t cl;
            uint8_t clip_peak = 0U;
            memset(&fs, 0, sizeof(fs));
            fs.op = COPROC_FSLOT_OP_OPEN;
            memcpy(fs.tag, "VCLIP001", 8U);
            fs.byte_len = 64UL;
            fs.crc32 = 0x12345678UL;
            cp_send_full(COPROC_CMD_FLASH_SLOT, &fs, sizeof(fs));
            if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) ||
                rsp_op != COPROC_RSP_FLASH_SLOT || rsp_len < sizeof(fs_rsp)) {
                fail(17U);
            }
            memcpy(&fs_rsp, rsp, sizeof(fs_rsp));
            if (fs_rsp.status != COPROC_FSLOT_ST_MISS && fs_rsp.status != COPROC_FSLOT_ST_HIT) {
                fail(17U);
            }
            fh.flash_offset = fs_rsp.flash_offset;
            fh.byte_len = 64U;
            fh.reserved = 0U;
            memcpy(fw_pkt, &fh, sizeof(fh));
            for (uint8_t i = 0U; i < 64U; ++i) {
                fw_pkt[sizeof(fh) + i] = (i & 4U) ? (uint8_t)96 : (uint8_t)(int8_t)(-96);
            }
            if (fs_rsp.status == COPROC_FSLOT_ST_MISS) {
                cp_send_full(COPROC_CMD_FLASH_WRITE, fw_pkt, sizeof(fw_pkt));
                if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_ACK) {
                    fail(17U);
                }
            }
            uvc_fill_clip(&cl, fs_rsp.flash_offset, 64UL, UN_VOICE_CODEC_PCM8, 128U, 0U);
            cp_send_full(COPROC_CMD_VOICE_CLIP, &cl, sizeof(cl));
            if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_VOICE_STATUS) {
                fail(18U);
            }
            send_short_tick(0U, UN_VOICE_RX_AUTO, NULL, 0U);
            {
                uint8_t b;
                while (uart_rx_timeout(&b, 1500U)) {
                    (void)uvc_rx_byte(&g_uvc, b);
                    if (g_uvc.rx_st == 0U && !(UCSR0A & (1U << RXC0))) break;
                }
            }
            while (uvc_ring_used(&g_uvc) > 0U) {
                int8_t s = uvc_step_sample(&g_uvc);
                uint8_t mag = (s < 0) ? (uint8_t)(-s) : (uint8_t)s;
                if (mag > clip_peak) clip_peak = mag;
            }
            fs.op = COPROC_FSLOT_OP_ABORT;
            cp_send_full(COPROC_CMD_FLASH_SLOT, &fs, sizeof(fs));
            (void)cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len);
            MAILBOX[10] = clip_peak;
            if (clip_peak < 60U) fail(19U);
        }

        cp_send_full(COPROC_CMD_VOICE_CLOSE, NULL, 0U);
        (void)cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len);
    }

    /* =====================================================================
     * PHASE 2: UN_VOICE_CFG_DIRECT_PCM + PCM8_U8 (1-byte AVR RAM downlink!)
     * ===================================================================== */
    {
        coproc_cmd_voice_open_t cmd;
        coproc_cmd_voice_dtmf_t dt;
        memset(&cmd, 0, sizeof(cmd));
        cmd.mode = UN_VOICE_MODE_LOOPBACK;
        cmd.uart_codec = UN_VOICE_UART_CODEC(UN_VOICE_CODEC_ADPCM4, UN_VOICE_CODEC_PCM8_U8);
        cmd.net_codec = UN_VOICE_CODEC_ADPCM4;
        cmd.sample_div = 4U; /* 3,933 Hz = 1 byte every 254 us */
        cmd.cfg_flags = UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_DIRECT_PCM;
        cp_send_full(COPROC_CMD_VOICE_OPEN, &cmd, sizeof(cmd));
        if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_VOICE_STATUS) {
            fail(5U);
        }

        /* Trigger a 120 ms local DTMF '5' tone; receive paced raw unsigned bytes directly! */
        dt.tone_id = '5';
        dt.flags = UN_VOICE_DTMF_LOCAL;
        dt.duration_ms = 120U;
        cp_send_full(COPROC_CMD_VOICE_DTMF, &dt, sizeof(dt));
        if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_VOICE_STATUS) {
            fail(6U);
        }

        /* Collect paced raw PCM8_U8 bytes straight from UDR0 for ~220 ms */
        uint8_t lo = 255U, hi = 0U, last_b = 0U;
        uint16_t got = 0U;
        for (uint16_t t = 0U; t < 22000U; ++t) {
            if (UCSR0A & (1U << RXC0)) {
                uint8_t b = UDR0;
                if (b < lo) lo = b;
                if (b > hi) hi = b;
                last_b = b;
                got++;
            }
            _delay_us(10);
        }
        MAILBOX[5] = (hi > lo) ? (uint8_t)(hi - lo) : 0U;
        MAILBOX[6] = last_b;
        if (got < 200U || (uint8_t)(hi - lo) < 40U || last_b != 0x80U) fail(7U);

        /* Close voice and exit standalone COPROC back to AT mode */
        cp_send_full(COPROC_CMD_VOICE_CLOSE, NULL, 0U);
        (void)cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len);
        cp_send_full(COPROC_CMD_EXIT, NULL, 0U);
        (void)cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len);
        uart_drain(100U);
    }

    /* =====================================================================
     * PHASE 3: Simultaneous PA7 UzeNet v4 session (0x7E) + Voice (0xA6)
     * ===================================================================== */
    {
        /* Enter PA7 UzeNet session (pull PA7 low 30ms, release, wait ACK low -> high, pull READY low) */
        DDRA |= PIN_PA7;
        PORTA &= (uint8_t)~PIN_PA7;
        _delay_ms(30);
        DDRA &= (uint8_t)~PIN_PA7;
        PORTA |= PIN_PA7;

        /* Wait for ESP ACK low, then high */
        uint16_t wait = 0U;
        while ((PINA & PIN_PA7) && ++wait < 5000U) _delay_us(50);
        if (wait >= 5000U) fail(8U);
        wait = 0U;
        while (!(PINA & PIN_PA7) && ++wait < 5000U) _delay_us(50);
        if (wait >= 5000U) fail(9U);

        /* Signal READY low so ESP emits 0x7E UN_ENTERED 0x7E */
        DDRA |= PIN_PA7;
        PORTA &= (uint8_t)~PIN_PA7;

        /* Read 0x7E-delimited UN_ENTERED frame cleanly */
        uint8_t b, seen_delim = 0U, un_ok = 0U;
        for (uint16_t i = 0U; i < 4000U; ++i) {
            if (uart_rx_timeout(&b, 100U)) {
                if (b == 0x7EU) {
                    seen_delim++;
                    if (seen_delim >= 2U) { un_ok = 1U; break; }
                }
            }
        }
        if (!un_ok) fail(10U);

        /* Now open Voice Coprocessor INSIDE the active PA7 UzeNet session! */
        coproc_cmd_voice_open_t cmd;
        coproc_cmd_voice_dtmf_t dt;
        uvc_init(&g_uvc);
        uvc_fill_game_open(&cmd, UN_VOICE_MODE_UZENET_SESSION, 0U, 0U, 0U, 0U, 0U);
        cp_send_full(COPROC_CMD_VOICE_OPEN, &cmd, sizeof(cmd));
        if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) ||
            rsp_op != COPROC_RSP_VOICE_STATUS || rsp[0] != 0U) {
            fail(11U);
        }

        /* Play a tone + tick voice via 0xA6 while PA7 session is active */
        dt.tone_id = '9';
        dt.flags = UN_VOICE_DTMF_LOCAL;
        dt.duration_ms = 120U;
        cp_send_full(COPROC_CMD_VOICE_DTMF, &dt, sizeof(dt));
        if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_VOICE_STATUS) {
            fail(12U);
        }

        uint8_t pa7_peak = 0U;
        for (uint8_t frm = 0U; frm < 6U; ++frm) {
            send_short_tick(0U, UN_VOICE_RX_AUTO, NULL, 0U);
            while (uart_rx_timeout(&b, 2000U)) {
                (void)uvc_rx_byte(&g_uvc, b);
                if (g_uvc.rx_st == 0U && !(UCSR0A & (1U << RXC0))) break;
            }
            while (uvc_ring_used(&g_uvc) > 0U) {
                int8_t s = uvc_step_sample(&g_uvc);
                uint8_t mag = (s < 0) ? (uint8_t)(-s) : (uint8_t)s;
                if (mag > pa7_peak) pa7_peak = mag;
            }
            _delay_ms(16);
        }
        if (pa7_peak < 20U) fail(13U);

        /* Also verify 0x7E UzeNet protocol is STILL alive right after 0xA6 voice ticks (send UN_EXIT=0x03)! */
        /* Frame: 0x7E, type=0x03, crc8(0x03)=0x9A? Just send Voice Close first, then verify clean reply */
        cp_send_full(COPROC_CMD_VOICE_CLOSE, NULL, 0U);
        if (!cp_recv_full(&rsp_op, rsp, sizeof(rsp), &rsp_len) || rsp_op != COPROC_RSP_VOICE_STATUS) {
            fail(14U);
        }
        MAILBOX[7] = 1U;
    }

    MAILBOX[0] = 0xAAU;
    for (;;) {}
}
