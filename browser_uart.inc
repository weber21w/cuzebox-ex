/* Browser UART adapter: native builds and all other peripherals stay unchanged. */
#include <emscripten.h>
#include "cu_avr.h"
#include <string.h>
static unsigned web_phase,web_low,web_reset_low;
static auint web_edge;
static void web_gpio_tick(auint cycle);
static unsigned web_rx_head,web_rx_tail;
static uint8 web_rx[4096];
static auint web_rx_at,web_tx_at;
static unsigned web_rx_wait,web_connected;
static auint web_service_cycle;
static char web_at_line[64];
static unsigned web_at_size,web_at_overflow;
static unsigned web_radio,web_passthrough,web_pluses;
static auint web_last_raw;
EMSCRIPTEN_KEEPALIVE void web_uart_radio(unsigned enabled){web_radio=enabled;}
static auint web_uart_byte_cycles(void){
    const uint8 *io=cu_avr_get_state()->iors;
    unsigned divider=io[0xc4]|((io[0xc5]&15U)<<8);
    return (divider+1U)*((io[0xc0]&2U)?8U:16U)*10U;
}
EMSCRIPTEN_KEEPALIVE unsigned web_uart_baud(void){
    return 286363600UL/web_uart_byte_cycles();
}
extern void web_endpoint_connect(unsigned);
extern void web_endpoint_byte(uint8_t);
extern void web_net_tick(void);
EM_JS(void, web_send_byte, (unsigned value), {
    if(Module.uzenetByte) Module.uzenetByte(value);
});
EM_JS(void, web_reset_connection, (), {
    if(Module.uzenetReset) Module.uzenetReset();
});
EMSCRIPTEN_KEEPALIVE void web_uart_connect(unsigned enabled){
    web_connected=enabled;web_phase=web_low=0;web_rx_head=web_rx_tail=web_rx_wait=0;
    web_at_size=web_at_overflow=0;
    web_passthrough=1;web_pluses=0;web_last_raw=0;
    web_service_cycle=cu_avr_get_state()->cycle;
    web_tx_at=web_service_cycle; /* A cartridge restart also resets the AVR clock. */
    web_endpoint_connect(enabled && !web_radio);
}
EMSCRIPTEN_KEEPALIVE int web_uart_push(unsigned value){
    unsigned next=(web_rx_head+1)&4095;
    if(next==web_rx_tail)return 0;
    web_rx[web_rx_head]=(uint8)value;web_rx_head=next;return 1;
}
int web_uart_output_idle(void){return web_rx_head==web_rx_tail;}
unsigned web_uart_queued(void){return (web_rx_head-web_rx_tail)&4095;}
unsigned web_uart_is_paused(void){return web_phase==3 && !web_low;}
extern void web_endpoint_uart_delivered(void);
static void web_at_reply(const char *text){
    while(*text)web_uart_push((uint8)*text++);
}
/* Provisioned browser connections expose only the UART bootstrap commands.
 * Wi-Fi configuration and flashing remain native-emulator features. */
static void web_at_byte(uint8 value){
    if(value=='\n'){
        web_at_line[web_at_size]=0;
        if(!web_at_overflow && (!strcmp(web_at_line,"AT") || !strcmp(web_at_line,"ATE0") ||
           !strcmp(web_at_line,"AT+UART_CUR=57600,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=115200,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=223460,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=223722,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=298295,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=9600,8,1,0,0") ||
           (web_radio && (!strcmp(web_at_line,"AT+F=3FFE") ||
                          !strcmp(web_at_line,"AT+UART_CUR=447443,8,1,0,0")))))web_at_reply("\r\nOK\r\n");
        else if(!web_at_overflow && !strcmp(web_at_line,"AT+CIPSTAMAC?"))
            web_at_reply("\r\n+CIPSTAMAC:\"02:55:4e:4f:53:01\"\r\nOK\r\n");
        else if(!web_at_overflow && !strcmp(web_at_line,"AT+CIPSEND")){
            web_at_reply("\r\nOK\r\n>");web_passthrough=1;
        }
        else web_at_reply("\r\nERROR\r\n");
        web_at_size=web_at_overflow=0;
    }else if(value!='\r'){
        if(web_at_size<sizeof(web_at_line)-1)web_at_line[web_at_size++]=(char)value;
        else web_at_overflow=1;
        if(web_at_size==3 && !memcmp(web_at_line,"+++",3)){
            web_at_size=0;web_at_reply("\r\nOK\r\n");
        }
    }
}
void cu_esp_uzebox_write(uint8 val,auint cycle){
    web_tx_at=WRAP32(cycle+web_uart_byte_cycles());
    if(web_connected && web_radio){
        if(!web_passthrough){web_at_byte(val);return;}
        /* ESP-AT escape starts after >20 ms of UART silence. */
        if(val=='+' && (web_pluses || (uint32)(cycle-web_last_raw)>572727U)){
            if(++web_pluses==3){web_pluses=0;web_passthrough=0;web_at_reply("\r\nOK\r\n");}
        }else{
            while(web_pluses){web_send_byte('+');--web_pluses;}
            web_send_byte(val);
        }
        web_last_raw=cycle;return;
    }
    if(web_connected){web_send_byte(val);if(web_phase==3)web_endpoint_byte(val);else web_at_byte(val);}
}
auint cu_esp_uzebox_status(auint cycle){
    web_gpio_tick(cycle);
    auint flags=0;
    if((sint32)(cycle-web_tx_at)>=0)flags=(1u<<UDRE0)|(1u<<TXC0);
    if(web_rx_head!=web_rx_tail && (web_radio || web_phase<2 || (web_phase==3 && web_low))){
        if(!web_rx_wait){web_rx_at=WRAP32(cycle+web_uart_byte_cycles());web_rx_wait=1;}
        if((sint32)(cycle-web_rx_at)>=0)flags|=(1u<<RXC0);
    }
    return flags;
}
auint cu_esp_uzebox_read(auint cycle){
    if(!(cu_esp_uzebox_status(cycle)&(1u<<RXC0)))return 255;
    auint value=web_rx[web_rx_tail];web_rx_tail=(web_rx_tail+1)&4095;
    if(web_connected && !web_radio)web_endpoint_uart_delivered();
    /* Serial reception continues while the AVR handles the previous byte.
     * Starting a whole new character here charged ISR/decoder time twice and
     * reduced 115200-baud Radio to roughly 5.7 KB/s. Keep the wire clock, with
     * at most one already-arrived character after a long CPU service delay. */
    if(web_rx_head!=web_rx_tail){
        web_rx_at=WRAP32(web_rx_at+web_uart_byte_cycles());
        if((sint32)(cycle-web_rx_at)>=(sint32)web_uart_byte_cycles())web_rx_at=cycle;
        web_rx_wait=1;
    }else web_rx_wait=0;
    return value;
}
void cu_esp_uzebox_modify(auint port,auint val,auint cycle){(void)port;(void)val;(void)cycle;}
auint cu_esp_uzebox_read_ready(auint cycle){return cu_esp_uzebox_status(cycle)&(1u<<RXC0);}
auint cu_esp_uzebox_write_ready(auint cycle){return cu_esp_uzebox_status(cycle)&((1u<<UDRE0)|(1u<<TXC0));}
void cu_esp_reset_uart(void){web_rx_head=web_rx_tail=web_rx_wait=0;web_tx_at=0;}

/* GPIO0/PA7 open-drain entry and flow control, in emulated time. */
static void web_gpio_tick(auint cycle){
    if(!web_connected || web_radio)return;
    if((uint32)(cycle-web_service_cycle)>=28636U){
        web_service_cycle=cycle;web_net_tick();
    }
    if(web_phase==2 && (uint32)(cycle-web_edge)>=1145454U){
        uint8 body[]={0x80,85,78,4,2,255,1,0,0,0,40};
        /* Match the physical module's session batch at the selected baud.
         * A fixed 13-byte tail makes bounded 57600/38400 clients reject entry. */
        unsigned period=web_uart_byte_cycles();
        unsigned baud=(286363600U+period/2U)/period;
        unsigned batch=(baud+9999U)/10000U;
        if(batch<1U)batch=1U;
        if(batch>54U)batch=54U;
        body[8]=(uint8)(batch+1U);body[9]=(uint8)batch;
        uint8 crc=0;unsigned i,j;
        web_phase=3;
        web_uart_push(126);
        for(i=0;i<=sizeof(body);i++){
            uint8 b=i<sizeof(body)?body[i]:crc;
            if(i<sizeof(body)){crc^=b;for(j=0;j<8;j++)crc=(uint8)((crc<<1)^((crc&128)?7:0));}
            if(b==125 || b==126){web_uart_push(125);b^=32;}
            web_uart_push(b);
        }
        web_uart_push(126);
    }
}
void web_uart_gpio(auint ddra,auint porta,auint cycle){
    unsigned low=(ddra&128) && !(porta&128);
    web_gpio_tick(cycle);
    if(web_connected && low!=web_low){
        if(web_phase==0 && low){web_phase=1;web_edge=cycle;}
        else if(web_phase==1 && !low){
            auint duration=WRAP32(cycle-web_edge);
            web_phase=(duration>=859090U && duration<=2577273U)?2:0;
            web_edge=cycle;
        }
    }
    web_low=low;
}
auint web_uart_pina(auint value,auint cycle){
    web_gpio_tick(cycle);
    if(!web_connected)return value;
    return (value&127)|((web_low || web_phase==2)?0:128);
}
void web_uart_reset_gpio(auint ddrd,auint portd){
    unsigned low=(ddrd&8) && !(portd&8);
    if(low && !web_reset_low && web_connected){
        web_uart_connect(0);
        web_reset_connection();
    }
    web_reset_low=low;
}

/* Read-only local diagnostics for repeatable browser cartridge tests. */
#include "cu_ctr.h"
EMSCRIPTEN_KEEPALIVE unsigned web_uart_diagnostic(void){
    auint buttons=0;cu_ctr_getsnes_state(0,&buttons);
    return web_phase|(web_low<<4)|(buttons<<8);
}
EMSCRIPTEN_KEEPALIVE unsigned web_read_sram(unsigned address){
    return cu_avr_get_state()->sram[address&4095];
}
#include "cu_spir.h"
EMSCRIPTEN_KEEPALIVE unsigned web_read_spiram(unsigned address){
    cu_state_spir_t *state=cu_spir_get_state();
    return address<state->size?state->ram[address]:255;
}

/* Dedicated browser combined input (UzenetBrowser cartridge): pad and mouse
 * share P1's 32-bit SuperMouse32 packet; the stock UzeBus keyboard stays on
 * P2. The cartridge opts in by writing 0xB3 to GPIOR0 (iors[0x3e]); until
 * then web_browser_inputs() returns 0 and the frontend retries next frame.
 * Firmware still reads real GPIO. */
#include "cu_kbd.h"
#include "cu_mouse.h"
#include "cu_multitap.h"
#include "cu_vdev.h"
static auint web_browser_device=CU_VDEV_INVALID;
EMSCRIPTEN_KEEPALIVE int web_browser_inputs(void){
    cu_vdev_t *v;
    auint i;
    if(cu_avr_get_state()->iors[0x3e]!=0xb3)return 0;
    cu_mouse_set_enabled(0);cu_kbd_set_enabled(1);
    if(web_browser_device!=CU_VDEV_INVALID)cu_vdev_delete(web_browser_device);
    web_browser_device=cu_vdev_create(CU_VDEV_TYPE_SUPERMOUSE32,"Browser pad and mouse");
    if(web_browser_device==CU_VDEV_INVALID)return 0;
    v=cu_vdev_get_mut(web_browser_device);
    v->low16=0xc000;
    cu_vdev_set_binding(web_browser_device,0,CU_VDEV_HOST_MOUSE,0,CU_VDEV_BIND_BUTTONS|CU_VDEV_BIND_AXES);
    cu_vdev_set_binding(web_browser_device,1,CU_VDEV_HOST_GAMECONTROLLER,0,CU_VDEV_BIND_BUTTONS);
    /* Host mouse left/right land in bits 12/13 of the low word. */
    for(i=0;i<CU_VDEV_REMAP_SLOTS;i++)v->binding[0].map_low16[i]=0;
    v->binding[0].map_low16[0]=0x1000;v->binding[0].map_low16[1]=0x2000;
    cu_multitap_set_tap_present(0,0);cu_multitap_set_active_slot(0,0);
    cu_multitap_set_slot_vdev(0,0,web_browser_device);
    return 1;
}
EMSCRIPTEN_KEEPALIVE void web_browser_pad(unsigned buttons){
    cu_vdev_t *v=cu_vdev_get_mut(web_browser_device);
    if(v)v->low16=0xc000|(buttons&0x0fff);
}
EMSCRIPTEN_KEEPALIVE void web_browser_key_scan(unsigned scan){
    cu_kbd_debug_enqueue_port_byte(1,(uint8)scan);
}
