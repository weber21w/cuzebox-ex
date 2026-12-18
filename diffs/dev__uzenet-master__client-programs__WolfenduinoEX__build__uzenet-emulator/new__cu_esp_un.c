/* UART/GPIO adapter for the same portable protocol used by ESP8266 firmware.
 * All state is owned by the emulation thread. Network time is host time;
 * PA7 qualification, ACK and UART serialization use emulated CPU time. */
#include "cu_esp_un.h"
#include "uzenet/un_session.h"
#include <string.h>
#define CPU_HZ 28636360UL
static UnSession session;
static UnTrigger trigger;
static uint64_t clocks, ack_until, next_byte;
static uint32_t previous_cycle;
static uint8_t have_cycle, avr_low, exiting;
static uint8_t reply[UN_ENCODED_MAX], reply_n, reply_pos;
/* One admitted FIFO batch, plus the already shifting byte. */
static uint8_t admitted, received, received_valid;

static void advance(uint32_t cycle) {
    if(have_cycle) clocks+=(uint32_t)(cycle-previous_cycle);
    else have_cycle=1;
    previous_cycle=cycle;
}
void un_put(uint8_t byte) {
    /* un_send is synchronous; callers only enter with an empty reply slot. */
    if(reply_n<sizeof(reply)) reply[reply_n++]=byte;
}
uint8_t un_session_extension(uint8_t type,const uint8_t *p,uint8_t n) {
    return cu_esp_un_net_command(type,p,n);
}
uint8_t un_session_can_exit(void) {return cu_esp_un_net_can_exit();}
void cu_esp_un_reset(void) {
    cu_esp_un_net_reset();
    memset(&session,0,sizeof(session));memset(&trigger,0,sizeof(trigger));
    clocks=ack_until=next_byte=0;previous_cycle=0;have_cycle=0;
    avr_low=exiting=reply_n=reply_pos=admitted=received_valid=0;
}
uint8_t cu_esp_un_active(void) {return session.active;}
uint8_t cu_esp_un_gpio(uint8_t ddr,uint8_t port,uint32_t cycle,
                      uint8_t enabled,uint32_t baud) {
    advance(cycle);
    if(!enabled) return avr_low?0:0x80;
    /* Account for an unchanged line between GPIO accesses before the edge. */
    if(!session.active)un_trigger_sample(&trigger,!avr_low,(uint32_t)(clocks*1000/CPU_HZ));
    avr_low=(ddr&0x80) && !(port&0x80);
    if(!session.active && un_trigger_sample(&trigger,!avr_low,(uint32_t)(clocks*1000/CPU_HZ))) {
        session.capabilities=UN_CAP_CONTROL|UN_CAP_GPIO_ENTRY|UN_CAP_PA7_FLOW|cu_esp_un_net_caps();
        session.tx_batch=UN_PA7_TX_BATCH_FOR_BAUD(baud);
        reply_n=reply_pos=admitted=received_valid=0;exiting=0;
        ack_until=clocks+(uint64_t)CPU_HZ*UN_PA7_ACK_MS/1000;
        un_session_enter(&session);
    }
    return (avr_low || (session.active && clocks<ack_until))?0:0x80;
}
uint8_t cu_esp_un_write(uint8_t byte) {
    if(!session.active)return 0;
    /* A conforming client has one outstanding request. Pipelined/unsolicited
     * input is discarded, never passed to AT or appended to a binary reply. */
    if(!reply_n && !received_valid && !exiting)
        exiting=un_session_byte(&session,byte);
    return 1;
}
void cu_esp_un_service(void) {
    cu_esp_un_net_poll();
    if(session.active && !reply_n && !received_valid && !exiting)
        cu_esp_un_net_reply();
}
uint8_t cu_esp_un_ready(uint32_t cycle,uint32_t frame_cycles) {
    advance(cycle);
    if(!session.active)return 0;
    if(received_valid)return 1;
    if(clocks<ack_until+(uint64_t)CPU_HZ*2/1000)return 0;
    if(!admitted && avr_low && reply_pos<reply_n) {
        admitted=reply_n-reply_pos;
        if(admitted>session.tx_batch)admitted=session.tx_batch;
        next_byte=clocks+(frame_cycles?frame_cycles:1);
    }
    if(admitted && clocks>=next_byte) {
        received=reply[reply_pos++];received_valid=1;admitted--;
        next_byte=clocks+(frame_cycles?frame_cycles:1);
    }
    return received_valid;
}
uint8_t cu_esp_un_read(uint32_t cycle,uint32_t frame_cycles,uint8_t *byte) {
    if(!cu_esp_un_ready(cycle,frame_cycles))return 0;
    *byte=received;received_valid=0;
    if(reply_pos==reply_n) {
        reply_pos=reply_n=0;
        if(exiting) {
            cu_esp_un_net_close();session.active=0;exiting=0;
            memset(&trigger,0,sizeof(trigger));
        }
    }
    return 1;
}
