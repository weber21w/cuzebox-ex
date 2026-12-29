#include "cu_esp.h"
#include "cu_uart.h"
#include "cu_avr.h"
#include <stdio.h>
#include <string.h>

static cu_state_esp_t test_state;
static unsigned at_calls;
static unsigned timer_calls;
static unsigned ipd_calls;
static unsigned host_calls;
static char at_command[64];

cu_state_esp_t* cu_esp_get_state(void){ return &test_state; }

void cu_esp_host_serial_write(uint8 c){ (void)c; }
uint8 cu_esp_host_serial_read(void){ return 0u; }
auint cu_esp_host_serial_rx_bytes_ready(void){ return 0u; }
void cu_esp_tcp_serial_write(uint8 c){ (void)c; }
uint8 cu_esp_tcp_serial_read(void){ return 0u; }
auint cu_esp_tcp_serial_rx_bytes_ready(void){ return 0u; }
void cu_esp_serial_midi_write(uint8 c){ (void)c; }
uint8 cu_esp_serial_midi_read(void){ return 0u; }
auint cu_esp_serial_midi_rx_bytes_ready(void){ return 0u; }
void cu_esp_txi(sint32 v){ (void)v; }
void cu_esp_txl(const char *s, auint n){ (void)s; (void)n; }
void cu_esp_txp(const char *s){ (void)s; }
void cu_esp_txp_error(void){}
void cu_esp_txp_ok(void){}
sint32 cu_esp_mqtt_publish(const char *topic, const uint8 *data, uint32 len, uint8 qos, uint8 retain){
    (void)topic; (void)data; (void)len; (void)qos; (void)retain; return -1;
}
sint32 cu_esp_net_send(uint32 s, sint8 *b, sint32 l, sint32 f){ (void)s; (void)b; (void)l; (void)f; return -1; }
void cu_esp_process_at(sint8 *b){
    at_calls++;
    snprintf(at_command, sizeof(at_command), "%s", (char const*)b);
}
sint32 cu_esp_process_ipd(void){ ipd_calls++; return 0; }
auint cu_esp_update_timer_counts(auint cycle){
    auint delta=WRAP32(cycle-test_state.last_cycle_tick);test_state.last_cycle_tick=cycle;timer_calls++;
    for(unsigned i=0;i<sizeof(test_state.delay_len)/sizeof(test_state.delay_len[0]);i++){
#ifdef CU_ESP_AT_CAPTURE_PROFILE
        if(test_state.delay_pos[i]&CU_ESP_CAPTURE_RELATIVE)continue;
#endif
        if(test_state.delay_len[i]<=delta)test_state.delay_len[i]=0;
        else test_state.delay_len[i]-=delta;
    }
    for(unsigned i=0;i<sizeof(test_state.delay_len)/sizeof(test_state.delay_len[0]);i++)
        if(test_state.delay_len[i]&&test_state.delay_pos[i]==test_state.read_buf_pos_out)return test_state.read_buf_pos_out;
    return test_state.read_buf_pos_in;
}
void cu_esp_service_host_state(void){ host_calls++; }

static void init_esp_uart(void){
    memset(&test_state, 0, sizeof(test_state));
    at_calls = timer_calls = ipd_calls = host_calls = 0u;
    at_command[0] = '\0';
    test_state.serial_route = CU_ESP_SERIAL_ESP_MODULE;
    test_state.emulation_model = 1u;
    test_state.user_input_mode = ESP_USER_MODE_AT;
    test_state.uart_profile = CU_UART_PROFILE_FAST;
    test_state.uart_baud_bits = 185u;
    test_state.uart_baud_bits_module = 185u;
    test_state.uart_baud_bits_module_default = 185u;
    test_state.uart_data_bits = 8u;
    test_state.uart_stop_bits = 1u;
    test_state.uart_parity = 0u;
    test_state.uart_synchronous = 0u;
    test_state.uart_double_speed = 0u;
    test_state.uart_rx_enabled = 1u;
    test_state.uart_tx_enabled = 1u;
    cu_esp_reset_uart();
    test_state.uart_baud_bits = 185u;
    test_state.uart_baud_bits_module = 185u;
    test_state.uart_baud_bits_module_default = 185u;
    test_state.uart_data_bits = 8u;
    test_state.uart_stop_bits = 1u;
    test_state.uart_rx_enabled = 1u;
    test_state.uart_tx_enabled = 1u;
}

static int req(int cond, int code, const char *msg){
    if(!cond){ fprintf(stderr, "FAIL %d: %s\n", code, msg); return code; }
    return 0;
}

static int test_tx_buffering(void){
    const auint frame = 29760u;
    auint st;
    int rc;

    init_esp_uart();
    cu_esp_uzebox_write('A', 0u);
    if((rc=req(test_state.write_buf_pos_in == 0u, 10, "ESP saw TX byte before frame completed"))) return rc;
    st = cu_esp_uzebox_status(1u);
    if((rc=req((st & (1u << UDRE0)) != 0u, 11, "UDRE did not reopen with shift register active"))) return rc;
    if((rc=req((st & (1u << TXC0)) == 0u, 12, "TXC asserted during first frame"))) return rc;

    cu_esp_uzebox_write('T', 1u);
    st = cu_esp_uzebox_status(2u);
    if((rc=req((st & (1u << UDRE0)) == 0u, 13, "UDRE asserted while UDR holding register occupied"))) return rc;

    st = cu_esp_uzebox_status(frame);
    if((rc=req(test_state.write_buf_pos_in == 1u && test_state.write_buf[0] == 'A', 14, "first byte not delivered at frame boundary"))) return rc;
    if((rc=req((st & (1u << UDRE0)) != 0u && (st & (1u << TXC0)) == 0u, 15, "UDR/TXC flags wrong after buffered launch"))) return rc;
    cu_esp_uzebox_write('\r', frame + 1u);

    (void)cu_esp_uzebox_status(frame * 2u);
    if((rc=req(test_state.write_buf_pos_in == 2u && test_state.write_buf[1] == 'T', 16, "second byte timing wrong"))) return rc;
    cu_esp_uzebox_write('\n', frame * 2u + 1u);

    (void)cu_esp_uzebox_status(frame * 3u);
    if((rc=req(at_calls == 0u && test_state.write_buf_pos_in == 3u, 17, "AT command completed before final UART frame"))) return rc;
    (void)cu_esp_uzebox_status(frame * 4u);
    if((rc=req(at_calls == 1u && strcmp(at_command, "AT\r\n") == 0, 18, "AT command not delivered after final frame"))) return rc;
    if((rc=req(test_state.last_cycle_tick==frame*4u,19,"AT delay clock was not anchored at command completion")))return rc;
    return 0;
}

static int test_rx_first_frame(void){
    const auint frame = 29760u;
    const auint base = 200000u;
    auint st;
    int rc;

    init_esp_uart();
    test_state.read_buf[0] = 'O';
    test_state.read_buf_pos_out = 0u;
    test_state.read_buf_pos_in = 1u;

    st = cu_esp_uzebox_status(base);
    if((rc=req((st & (1u << RXC0)) == 0u, 30, "ESP response byte became visible without UART frame time"))) return rc;
    st = cu_esp_uzebox_status(base + frame - 1u);
    if((rc=req((st & (1u << RXC0)) == 0u, 31, "RXC asserted before receive frame completed"))) return rc;
    st = cu_esp_uzebox_status(base + frame);
    if((rc=req((st & (1u << RXC0)) != 0u, 32, "RXC missing at receive frame boundary"))) return rc;
    if((rc=req((uint8)cu_esp_uzebox_read(base + frame) == 'O', 33, "received ESP byte mismatch"))) return rc;
    if((rc=req(test_state.read_ready_cycle == 0u, 34, "idle receiver kept stale ready deadline"))) return rc;
    return 0;
}

static int test_fast_poll_budget(void){
    unsigned i;
    int rc;

    init_esp_uart();
    timer_calls = 0u;
    for(i = 0u; i <= 100000u; i += 64u)
        (void)cu_esp_uzebox_status((auint)i);

    /* UART timers remain sampled at roughly 1/4 frame so exact emulated
     * deadlines stay cheap to discover, but host/network work is decoupled to
     * about once per 29,760-cycle character at 9600 baud. */
    if((rc=req(timer_calls >= 12u && timer_calls <= 16u, 40, "FAST UART timer cache cadence changed unexpectedly"))) return rc;
    if((rc=req(host_calls >= 3u && host_calls <= 5u, 41, "FAST host-network servicing is not decoupled to about one frame"))) return rc;
    if((rc=req(ipd_calls == 0u, 42, "IPD polling ran without internet-access state"))) return rc;

    host_calls = 0u;
    for(i = 0u; i < 20000u; i += 8u)
        (void)cu_esp_uzebox_write_ready((auint)(200000u + i));
    if((rc=req(host_calls == 0u, 43, "TX-only UDRE/TXC polling serviced host networking"))) return rc;
    return 0;
}
static int test_reply_deadline(void){
    const auint base=200000u,delay=1234u,frame=29760u;
    int rc;init_esp_uart();
    test_state.read_buf[0]='O';test_state.read_buf_pos_in=1u;
    test_state.last_cycle_tick=base;test_state.delay_len[0]=delay;test_state.delay_pos[0]=0u;
    (void)cu_esp_uzebox_status(base);
    (void)cu_esp_uzebox_status(base+delay-1u);
    (void)cu_esp_uzebox_status(base+delay);
    if((rc=req(test_state.read_ready_cycle==base+delay+frame,60,"host cache hid AT reply deadline")))return rc;
    if((rc=req((cu_esp_uzebox_status(base+delay+frame)&(1u<<RXC0))!=0u,61,"delayed reply missed frame boundary")))return rc;
    return 0;
}

static int test_reply_chunk_boundary(void){
    const auint base=200000u,frame=29760u,pause=12000u;
    int rc;init_esp_uart();
    test_state.read_buf[0]='A';test_state.read_buf[1]='O';test_state.read_buf_pos_in=2u;
    test_state.last_cycle_tick=base;test_state.delay_pos[0]=1u;
    test_state.delay_len[0]=frame+pause;
    (void)cu_esp_uzebox_status(base);
    (void)cu_esp_uzebox_status(base+frame);
    if((rc=req(cu_esp_uzebox_read(base+frame)=='A',62,"echo byte mismatch")))return rc;
    if((rc=req(test_state.read_ready_cycle==0u,63,"delayed reply started shifting before chunk readiness")))return rc;
    (void)cu_esp_uzebox_status(base+frame);
    (void)cu_esp_uzebox_status(base+frame+pause);
    if((rc=req(test_state.read_ready_cycle==base+frame+pause+frame,64,"reply did not receive a full frame after pause")))return rc;
    if((rc=req(!(cu_esp_uzebox_status(base+frame+pause+frame-1u)&(1u<<RXC0)),65,"reply RXC arrived early")))return rc;
    if((rc=req(cu_esp_uzebox_status(base+frame+pause+frame)&(1u<<RXC0),66,"reply RXC missing after pause and frame")))return rc;
    return 0;
}

/* Exercise escape recognition through actual shift-register delivery. */
static int test_escape_packet_boundary(void){
    const auint frame=29760u,first=2000000u;
    for(unsigned profile=0u;profile<=CU_ESP_AT_FW_UZENET;++profile){
        for(unsigned quiet=10u;quiet<=1100u;quiet+=(quiet==10u?40u:1050u)){
            init_esp_uart();test_state.at_firmware_profile=profile;
            test_state.user_input_mode=ESP_USER_MODE_UNVARNISHED;
            test_state.last_plus=first;
            auint t=first+quiet*ESP_AT_MS_DELAY;
            for(unsigned i=0u;i<3u;++i){
                cu_esp_uzebox_write('+',t+i*frame);
                (void)cu_esp_uzebox_status(t+(i+1u)*frame);
            }
            unsigned expect=(quiet>=1000u || (profile>=CU_ESP_AT_FW_ESPAT_230 && quiet>=20u))?3u:0u;
            if(req(test_state.num_plus==expect,80,"escape pre-guard/profile mismatch"))return 80;
            if(expect && req(test_state.unvarnished_end_cycle==t+frame+ESP_UZEBOX_CORE_FREQUENCY,81,"escape lost one-second post-guard"))return 81;
        }
        init_esp_uart();test_state.at_firmware_profile=profile;
        test_state.user_input_mode=ESP_USER_MODE_UNVARNISHED;
        cu_esp_uzebox_write('X',first);(void)cu_esp_uzebox_status(first+frame);
        auint delay=profile>=CU_ESP_AT_FW_ESPAT_230?20u*ESP_AT_MS_DELAY:ESP_UNVARNISHED_DELAY;
        if(req(test_state.unvarnished_end_cycle==first+frame+delay,82,"transparent packet deadline/profile mismatch"))return 82;
    }
    return 0;
}

static int test_esp_rx_fifo_overrun(void){
    const auint frame = 640u; /* 447,443 bps @ 28.636 MHz */
    const auint base = 300000u;
    auint st;
    int rc;

    init_esp_uart();
    test_state.baud_rate = 447443u;
    test_state.uart_baud_bits = 3u;
    test_state.uart_baud_bits_module = 3u;
    test_state.uart_double_speed = 0u;
    test_state.read_buf[0] = 0x11;
    test_state.read_buf[1] = 0x22;
    test_state.read_buf[2] = 0x33;
    test_state.read_buf[3] = 0x44;
    test_state.read_buf_pos_out = 0u;
    test_state.read_buf_pos_in = 4u;

    /* Start wire shift at base; 2 bytes fit in FIFO, 3rd in shift reg, 4th start bit triggers DOR0 */
    (void)cu_esp_uzebox_status(base);
    st = cu_esp_uzebox_status(base + frame * 3u);
    if((rc=req((st & (1u << RXC0)) != 0u && (st & (1u << DOR0)) == 0u, 90, "3 bytes triggered premature DOR0"))) return rc;
    st = cu_esp_uzebox_status(base + frame * 3u + 64u);
    if((rc=req((st & (1u << RXC0)) != 0u && (st & (1u << DOR0)) != 0u, 91, "4th byte start bit did not assert ATmega644 DOR0"))) return rc;
    if((rc=req((uint8)cu_esp_uzebox_read(base + frame * 3u + 64u) == 0x11u, 92, "FIFO byte 0 corrupted on overrun"))) return rc;
    if((rc=req((uint8)cu_esp_uzebox_read(base + frame * 3u + 66u) == 0x22u, 93, "FIFO byte 1 corrupted on overrun"))) return rc;
    return 0;
}

/* uzenet-main HARDWARE_TIMING_REFERENCE.md: at 1,789,772 baud (UBRR0=0,
 * 160 clocks/frame, 16/bit) UDR0 must be read within 336 clocks of the first
 * byte's arrival -- two frames plus the 4th byte's start bit -- or DOR0
 * latches and the 3rd byte, stalled in the shift register, is lost. */
static int test_esp_dor_179m(void){
    static const uint8 msg[4] = {0x41u, 0x42u, 0x43u, 0x44u};
    const auint base = 300000u, frame = 160u;
    int rc;
    for(unsigned late = 0u; late < 2u; ++late){
        auint first = base + frame, t = first + 336u - 1u + late, st;
        uint8 got[4]; unsigned n = 0u;
        init_esp_uart();
        test_state.baud_rate = 1789772u;
        test_state.uart_baud_bits = 0u;
        test_state.uart_baud_bits_module = 0u;
        memcpy(test_state.read_buf, msg, sizeof msg);
        test_state.read_buf_pos_out = 0u;
        test_state.read_buf_pos_in = sizeof msg;
        (void)cu_esp_uzebox_status(base);
        st = cu_esp_uzebox_status(first - 1u);
        if((rc=req(!(st & (1u << RXC0)), 95, "1.79M byte arrived before its frame"))) return rc;
        st = cu_esp_uzebox_status(t);
        if((rc=req((st & (1u << RXC0)) && !late == !(st & (1u << DOR0)), 96 + (int)late,
                   late ? "DOR0 not latched at 336 clocks (1.79M)" : "DOR0 latched before 336 clocks (1.79M)"))) return rc;
        if((rc=req((uint8)cu_esp_uzebox_read(t) == 0x41u, 98, "first 1.79M byte corrupted"))) return rc;
        for(unsigned i = 1u; i < 8u && n < 4u; ++i){
            auint c = t + i * frame;
            if(cu_esp_uzebox_status(c) & (1u << RXC0)) got[n++] = (uint8)cu_esp_uzebox_read(c);
        }
        if(!late) rc = req(n == 3u && got[0] == 0x42u && got[1] == 0x43u && got[2] == 0x44u, 99, "on-time 1.79M read lost bytes");
        else rc = req(n == 2u && got[0] == 0x42u && got[1] == 0x44u, 100, "late 1.79M read did not lose the shift-register byte");
        if(rc) return rc;
    }
    return 0;
}

int main(void){
    int rc;
    if((rc=test_esp_dor_179m()))return rc;
#ifdef CU_ESP_AT_CAPTURE_PROFILE
    /* The host completes late. The ESP's internal chunk pause must still
     * follow actual reply transmission, rather than expiring beforehand. */
    init_esp_uart();
    test_state.last_cycle_tick=200000u;
    test_state.delay_pos[0]=CU_ESP_CAPTURE_RELATIVE|1u;
    test_state.delay_len[0]=29760u+1234u;
    (void)cu_esp_uzebox_status(200000u);
    (void)cu_esp_uzebox_status(400000u);
    if((rc=req(test_state.delay_len[0]==30994u,70,"internal pause expired while host connect was pending")))return rc;
    test_state.read_buf[0]='A';test_state.read_buf[1]='B';test_state.read_buf_pos_in=2u;
    (void)cu_esp_uzebox_status(500000u);
    if((rc=req(test_state.delay_pos[0]==1u,71,"relative pause did not anchor at actual first frame")))return rc;
    (void)cu_esp_uzebox_status(529760u);(void)cu_esp_uzebox_read(529760u);
    (void)cu_esp_uzebox_status(530994u);
    if((rc=req(test_state.read_ready_cycle==560754u,72,"late host result lost internal response gap")))return rc;
    init_esp_uart();
    test_state.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;
    test_state.baud_rate=115200u;test_state.uart_baud_bits=30u;test_state.uart_double_speed=1u;
    test_state.read_buf[0]='A';test_state.read_buf[1]='B';test_state.read_buf_pos_in=2u;
    (void)cu_esp_uzebox_status(200000u);
    if((rc=req(test_state.read_ready_cycle==202484u,67,"ESP frame uses AVR rather than module divider")))return rc;
    (void)cu_esp_uzebox_status(202484u);
    (void)cu_esp_uzebox_read(202514u);
    if((rc=req(test_state.read_ready_cycle==204968u,68,"prompt UDR read restarted continuous module TX")))return rc;
    if((rc=req(cu_esp_uzebox_status(204968u)&(1u<<RXC0),69,"continuous module frame boundary missing")))return rc;
#endif
    if((rc=test_reply_deadline()))return rc;
    if((rc=test_reply_chunk_boundary()))return rc;
    init_esp_uart();
    test_state.uart_baud_rate_default = 9600u;
    test_state.baud_rate = 19200u;
    cu_esp_reset_uart();
    if((rc=req(test_state.baud_rate==9600u && test_state.uart_baud_bits_module==185u, 54, "reset did not restore saved 9600 baud"))) return rc;
    cu_esp_uzebox_modify(CU_IO_UCSR0A, 1u << U2X0, 0u);
    if((rc=req(test_state.uart_baud_bits_module==372u, 55, "U2X changed ESP physical baud"))) return rc;
    cu_esp_uzebox_modify(CU_IO_UBRR0H, 1u, 1u);
    cu_esp_uzebox_modify(CU_IO_UBRR0L, 116u, 2u);
    if((rc=req(!test_state.uart_scramble, 56, "valid double-speed 9600 baud was scrambled"))) return rc;
    /* Actual-rate tolerance (2.5%), not nearest-divisor equality. */
    test_state.baud_rate = 230400u;
    cu_esp_uzebox_modify(CU_IO_UBRR0H, 0u, 3u);
    cu_esp_uzebox_modify(CU_IO_UBRR0L, 15u, 4u);
    if((rc=req(test_state.uart_baud_bits_module==15u && test_state.uart_scramble, 120, "230400 accepted on U2X UBRR 15 (3.0% slow)"))) return rc;
    test_state.baud_rate = 223722u;
    cu_esp_uzebox_modify(CU_IO_UBRR0L, 15u, 5u);
    if((rc=req(!test_state.uart_scramble, 121, "exact 223722 baud on U2X UBRR 15 was scrambled"))) return rc;
    cu_esp_uzebox_modify(CU_IO_UCSR0A, 0u, 6u);
    test_state.baud_rate = 9600u;
    cu_esp_uzebox_modify(CU_IO_UBRR0L, 186u, 7u);
    if((rc=req(!test_state.uart_scramble, 122, "9600 on UBRR 186 (0.3% slow) was scrambled"))) return rc;
    cu_esp_uzebox_modify(CU_IO_UBRR0L, 180u, 8u);
    if((rc=req(test_state.uart_scramble, 123, "9600 on UBRR 180 (3.0% fast) accepted"))) return rc;
    init_esp_uart();
    test_state.uart_rx_enabled = 0u;
    test_state.read_buf[0] = 'X';
    test_state.read_buf_pos_in = 1u;
    if((rc=req(!(cu_esp_uzebox_status(200000u) & (1u << RXC0)), 50, "RXC asserted with receiver disabled"))) return rc;
    if((rc=req(test_state.read_buf_pos_out == 1u, 51, "disabled receiver retained startup bytes"))) return rc;
    init_esp_uart();
    test_state.soft_ap_enabled = 1u;
    test_state.wifi_mode = ESP_WIFI_MODE_SOFTAP;
    (void)cu_esp_uzebox_status(200000u);
    if((rc=req(ipd_calls == 1u, 52, "AP-only UART did not poll incoming UDP"))) return rc;
    rc = test_escape_packet_boundary(); if(rc) return rc;
    rc = test_tx_buffering(); if(rc) return rc;
    init_esp_uart();
    test_state.uart_scramble = 1u;
    cu_esp_uzebox_write('A', 0u);
    (void)cu_esp_uzebox_status(29760u);
    if((rc=req(!test_state.write_buf_pos_in && !at_calls, 53, "bad-baud probe polluted AT parser"))) return rc;
    rc = test_rx_first_frame(); if(rc) return rc;
    rc = test_esp_rx_fifo_overrun(); if(rc) return rc;
    rc = test_fast_poll_budget(); if(rc) return rc;
    puts("ESP UART hot path OK: buffered TX, frame-timed RX, decoupled host polling, TX-only status, 1.79M DOR0 at 336 clocks");
    return 0;
}
