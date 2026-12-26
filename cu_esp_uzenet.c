/*
 * Host adapter for the portable Uzenet ESP8266 firmware.
 * The protocol, endpoint and game services live in third_party/uzenet.
 * This file replaces GPIO/UART/RTOS scheduling with emulated-cycle scheduling.
 */
#include "cu_esp_uzenet.h"
#ifdef ENABLE_UZENET
#include "cu_esp.h"
#include "cu_uart.h"
#include "cu_avr.h"
#include "cu_types.h"
#include "configfile.h"
#include "third_party/uzenet/include/un_session.h"
#include "third_party/uzenet/include/un_endpoint.h"
#include "third_party/uzenet/include/un_saved_link.h"
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#ifndef _WIN32
#include <fcntl.h>
#endif
#ifdef ENABLE_OPENSSL
#include <openssl/hmac.h>
#include <openssl/rand.h>
#endif

#define UN_ENTRY_RETRY_MS 1500u
static UnSession un_session;
static UnTrigger un_trigger;
static UnLinkPulse un_link_pulse;   /* deferred-link start pulse (150..400 ms low) */
static UnLinkPulse un_coproc_pulse; /* no-TLS coproc/UMX PA7 entry (500..900 ms low) */
static UnLinkEntry un_link_entry;
static uint8_t un_entry_link_ready;
static uint8_t un_tx[UN_ENCODED_MAX], un_tx_used, un_tx_pos;
static uint8_t un_rx_pending[UN_BODY_MAX], un_rx_pending_n;
static uint8_t un_rx[1024];
static unsigned un_rx_head, un_rx_count;
static bool un_exiting, un_ack_low, un_io_failed, un_raw_output;
static bool un_clock_valid, un_servicing, un_entry_pending;
static uint32_t un_entry_at;
static uint32_t un_cycle, un_now_cycle, un_ms, un_remainder;
static uint32_t un_ack_at, un_last_rx, un_sample_at, un_service_at;
static uint32_t un_saved_baud, un_pending_baud;
static uint16_t un_saved_features;
static uint8_t un_saved_features_valid, un_exit_mode, un_pending_batch;

uint8_t un_session_set_baud(uint32_t baud, uint32_t *actual)
{
 uint32_t target = baud ? baud : un_saved_baud;
 if(target < 9600u || target > 2000000u) return 0;
 if(actual) *actual = target;
 un_pending_baud = target;
 return 1;
}
uint8_t un_session_set_baud_cap(uint8_t max_batch)
{
 if(max_batch > UN_ENCODED_MAX) return 0;
 un_pending_batch = max_batch;
 return 1;
}
uint8_t un_session_set_features(uint16_t mask, uint16_t *actual)
{
 if(!cu_esp_un_f_set(mask)) return 0;
 if(actual) *actual = cu_esp_get_state()->un_rx_mask;
 return 1;
}
uint8_t un_session_link_ctrl(uint8_t action, uint8_t out[8])
{
 cu_state_esp_t *es = cu_esp_get_state();
 uint32 build = 0u;
 memset(out, 0, 8);
 if(action == 1u) (void)cu_esp_unlink_start();
 out[0] = (es->uzenet_link_enabled != 0u) ? 1u : 0u;
 out[1] = es->translink_state;
 out[2] = ((es->state & ESP_AP_CONNECTED) != 0u) ? 1u : 0u;
 out[3] = (es->link_state[0] == CU_ESP_LS_OPEN &&
           (es->user_input_mode == ESP_USER_MODE_UNVARNISHED || es->cip_mode)) ? 1u : 0u;
 (void)cu_esp_at_build_id(&build);
 out[4] = (uint8_t)build;
 out[5] = (uint8_t)(build >> 8);
 out[6] = (uint8_t)(build >> 16);
 out[7] = (uint8_t)(build >> 24);
 return 1;
}
void un_session_set_exit_mode(uint8_t mode)
{
 un_exit_mode = mode ? 1u : 0u;
}

static uint32_t un_now(void){return un_ms;}
static bool un_line_high(void)
{
 cu_state_cpu_t *cpu=cu_avr_get_state();
 /* PA7/GPIO0 has an external pullup. Both endpoints may pull it low. */
 return !(cpu->iors[CU_IO_DDRA]&0x80U) || (cpu->iors[CU_IO_PORTA]&0x80U);
}
static bool un_output_empty(void)
{
 cu_state_esp_t *es=cu_esp_get_state();
 return es->read_buf_pos_in==es->read_buf_pos_out;
}
static unsigned un_output_used(void)
{
 cu_state_esp_t *es=cu_esp_get_state();
 if(es->read_buf_pos_in>=es->read_buf_pos_out)
  return (unsigned)(es->read_buf_pos_in-es->read_buf_pos_out);
 return (unsigned)(sizeof(es->read_buf)-es->read_buf_pos_out+es->read_buf_pos_in);
}
static void un_raw_write(const uint8_t *bytes,unsigned n)
{
 un_raw_output=true;
 cu_esp_txl((const char *)bytes,n);
 un_raw_output=false;
 cu_uart_esp_rx_kick((auint)un_now_cycle);
}
void un_put(uint8_t byte)
{
 if(un_tx_used<sizeof(un_tx))un_tx[un_tx_used++]=byte;
 else un_io_failed=true;
}

#include "cu_esp_uzenet_net.inc"
#include "cu_esp_coproc.inc"
#include "cu_esp_lan_room.inc"
#include "cu_esp_mux.inc"
#include "cu_esp_voice.inc"
#include "cu_esp_boot6.inc"

boole cu_uzenet_enabled(void)
{
 cu_state_esp_t *es=cu_esp_get_state();
 return es->at_firmware_profile==CU_ESP_AT_FW_UZENET &&
        es->serial_route==CU_ESP_SERIAL_ESP_MODULE && es->emulation_model!=0 &&
        es->reset_pin && !cu_esp_rom_blocked();
}
void cu_uzenet_reset(void)
{
 cu_uzenet_coproc_exit();
 cu_uzenet_unroom_reset();
 cu_uzenet_unmux_reset();
 cu_uzenet_voice_reset();
 cu_uzenet_boot6_reset();
 un_net_disconnect();
 memset(&un_session,0,sizeof(un_session));
 memset(&un_trigger,0,sizeof(un_trigger));memset(&un_link_pulse,0,sizeof(un_link_pulse));
 memset(&un_coproc_pulse,0,sizeof(un_coproc_pulse));
 memset(&un_link_entry,0,sizeof(un_link_entry));un_entry_link_ready=0u;
 uc_reset(&un_client);ug_reset(&un_game);ue_reset(&un_endpoint);
 un_capture=un_ticket_pending=false;un_control_used=0;un_cancelling=0;un_cancel_at=0;
 memset(un_control,0,sizeof(un_control));
 un_inject_count=un_inject_pos=0;un_peer_query=0;un_open_retries=0;
 un_peer_query_at=un_direct_at=un_open_sent_at=0;
 un_tx_used=un_tx_pos=un_rx_pending_n=0;un_rx_head=un_rx_count=0;
 un_exiting=un_ack_low=un_io_failed=un_raw_output=false;
 un_clock_valid=un_servicing=un_entry_pending=false;un_entry_at=0;un_now_cycle=0;un_ms=un_remainder=0;
 un_ack_at=un_last_rx=un_sample_at=un_service_at=0;
 un_saved_baud=un_pending_baud=0;
 un_saved_features=0;un_saved_features_valid=un_exit_mode=un_pending_batch=0;
}
static void un_flush_reply(void)
{
 if(!un_tx_used || un_ack_low || un_io_failed || un_ms-un_ack_at<2 ||
    !un_output_empty() || un_line_high())return;
 unsigned n=un_tx_used-un_tx_pos;
 if(n>un_session.tx_batch)n=un_session.tx_batch;
 un_raw_write(un_tx+un_tx_pos,n);
 un_tx_pos+=(uint8_t)n;
 if(un_tx_pos==un_tx_used)un_tx_pos=un_tx_used=0;
}
static bool un_full_duplex(void)
{
 return un_endpoint.snapshot_stream || un_endpoint.input_duplex ||
        un_endpoint.voice_stream ||
        (un_endpoint.start_opts & (UE_START_OPT_VOICE_STREAM | UE_START_OPT_NAME_PUSH |
                                   UE_START_OPT_INPUT_SLIM | UE_START_OPT_STATUS_PUSH |
                                   UE_START_OPT_JOIN_STREAM | UE_START_OPT_OOB_PUSH));
}
static void un_receive_byte(uint8_t byte)
{
 if(ucp_host_mux_byte(byte))return;
 if(!un_full_duplex()){un_exiting=un_session_byte(&un_session,byte)!=0;return;}
 uint8_t n=un_receive(&un_session.rx,byte);
 if(!n)return;
 if(un_session.rx.data[0]==UN_SNAPSHOT_WRITE){
  ue_snapshot_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1,un_now());return;
 }
 if(un_session.rx.data[0]==UN_INPUT_WRITE){
  ue_input_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1,un_now());return;
 }
 if(un_session.rx.data[0]==UN_INPUT_SLIM_WRITE){
  ue_input_slim_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1,un_now());return;
 }
 if(un_session.rx.data[0]==UN_JOIN_WRITE){
  ue_join_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1,un_now());return;
 }
 if(un_session.rx.data[0]==UN_TIMED_WRITE){
  ue_timed_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1,un_now());return;
 }
 if(un_session.rx.data[0]==UN_VOICE_WRITE){
  ue_voice_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1,un_now());return;
 }
 if(un_session.rx.data[0]==UN_CHECK_WRITE){
  ue_check_write(&un_endpoint,&un_client,un_session.rx.data+1,n-1);return;
 }
 /* One complete control request may wait behind an encoded reply. Stop RX
  * until it can dispatch; stream uploads cannot overtake that request. */
 if(un_tx_used){memcpy(un_rx_pending,un_session.rx.data,n);un_rx_pending_n=n;}
 else un_exiting=un_session_dispatch(&un_session,n)!=0;
}
static void un_exit(void)
{
 uint8_t bytes[UN_DEFERRED_BYTES];
 unsigned count=0;
 un_net_close();
 un_pending_baud=0;un_pending_batch=0;
 if(!un_exit_mode){
  if(un_saved_baud){
   if(cu_esp_get_state()->baud_rate!=un_saved_baud)(void)cu_esp_set_baud_rate(un_saved_baud);
  }
  if(un_saved_features_valid)(void)cu_esp_un_f_set(un_saved_features);
 }else{
  cu_state_esp_t *es=cu_esp_get_state();
  if(es->translink_state==UNSL_HELD && es->uzenet_link_enabled)(void)cu_esp_unlink_start();
  if(es->link_state[0]==CU_ESP_LS_OPEN){
   es->cip_mode=1u;es->user_input_mode=ESP_USER_MODE_UNVARNISHED;
   es->unvarnished_bytes=0u;es->unvarnished_end_cycle=0u;
  }
 }
 un_saved_baud=0;un_saved_features_valid=0;un_exit_mode=0;
 while(un_deferred_pop(&un_session,&bytes[count]))count++;
 un_session.active=0;un_session_rx_reset(&un_session);
 un_exiting=un_ack_low=un_entry_pending=false;un_entry_link_ready=0u;un_rx_pending_n=0;
 memset(&un_trigger,0,sizeof(un_trigger));memset(&un_link_pulse,0,sizeof(un_link_pulse));
 memset(&un_coproc_pulse,0,sizeof(un_coproc_pulse));
 memset(&un_link_entry,0,sizeof(un_link_entry));
 if(count)un_raw_write(bytes,count);
}
void cu_uzenet_tick(auint cycle)
{
 if(!cu_uzenet_enabled() || un_servicing)return;
 un_servicing=true;
 un_now_cycle=(uint32_t)cycle;
 ucp_last_cycle=(uint32_t)cycle;
 ucp_host_flush_pending((uint32_t)cycle);
 ucp_host_pa7_poll();
 if(ucp_active){
  if(!un_clock_valid){un_cycle=cycle;un_clock_valid=true;}
  uint32_t d=(uint32_t)(cycle-un_cycle);
  if(d<=0x7fffffffU){
   un_cycle=cycle;
   uint64_t sc=(uint64_t)d*1000U+un_remainder;
   un_ms+=(uint32_t)(sc/ESP_UZEBOX_CORE_FREQUENCY);
   un_remainder=(uint32_t)(sc%ESP_UZEBOX_CORE_FREQUENCY);
  }
  cu_uzenet_unmux_tick();
  cu_uzenet_voice_tick();
  cu_uzenet_voice_pace((uint32_t)cycle);
  un_servicing=false;return;
 }
 cu_uzenet_unroom_tick();
 cu_uzenet_unmux_tick();
 cu_uzenet_voice_tick();
 cu_uzenet_voice_pace((uint32_t)cycle);
 cu_uzenet_boot6_tick();
 if(cu_uzenet_boot6_active()){un_servicing=false;return;}
 if(!un_clock_valid){un_cycle=cycle;un_clock_valid=true;}
 uint32_t delta=(uint32_t)(cycle-un_cycle);
 /* A lazily serviced UART completion can carry an earlier cycle timestamp.
  * Do not mistake it for a full counter wrap and expire the receive frame. */
 if(delta>0x7fffffffU){un_servicing=false;return;}
 un_cycle=cycle;
 uint64_t scaled=(uint64_t)delta*1000U+un_remainder;
 un_ms+=(uint32_t)(scaled/ESP_UZEBOX_CORE_FREQUENCY);
 un_remainder=(uint32_t)(scaled%ESP_UZEBOX_CORE_FREQUENCY);
 if(un_ms-un_sample_at>=5){
  un_sample_at=un_ms;
  if(!un_session.active && un_trigger_sample(&un_trigger,un_line_high(),un_ms)){
   un_entry_pending=true;un_entry_at=un_ms;
   un_entry_link_ready=0u;memset(&un_link_entry,0,sizeof(un_link_entry));
  }
  if(!un_session.active && uncp_sample(&un_coproc_pulse,un_line_high(),un_ms)){
   un_entry_pending=true;un_entry_at=un_ms;
   un_entry_link_ready=1u;memset(&un_link_entry,0,sizeof(un_link_entry));
  }
  if(!un_session.active && cu_esp_get_state()->translink_state==UNSL_HELD &&
     unlp_sample(&un_link_pulse,un_line_high(),un_ms) && cu_esp_unlink_start())
   cu_esp_txp("\r\n>");
 }
 if(un_ms-un_service_at>=UN_PA7_SERVICE_MS){
  un_service_at=un_ms;
  if(!un_session.active && un_entry_pending){
   cu_state_esp_t *es=cu_esp_get_state();
   int transparent=es->user_input_mode==ESP_USER_MODE_UNVARNISHED && es->link_state[0]==CU_ESP_LS_OPEN;
   if(!un_entry_link_ready){
    int step=unsl_entry(&un_link_entry,es->translink_state,transparent,un_ms);
    if(step==UNSL_REQUEST)(void)cu_esp_unlink_start();
    else if(step==UNSL_ENTER){un_entry_link_ready=1u;un_entry_at=un_ms;}
   }
   if(un_entry_link_ready){
    /* Mirror un_esp.inc: retry un_enter() every 1 ms for up to UN_ENTRY_RETRY_MS
     * (1500 ms) while UART/TX drains instead of dropping the pulse on the first
     * busy check. */
    bool idle=un_line_high() && !es->write_buf_pos_in && !es->unvarnished_bytes &&
              !es->uart_tx_shift_valid && !es->uart_tx_udr_valid &&
              un_output_empty() && es->baud_rate;
    if(idle){
     un_entry_pending=false;un_entry_link_ready=0u;
     un_session.capabilities=UN_CAPABILITIES|UN_CAP_RELAY|UN_CAP_DIRECT|UN_CAP_GAME|UN_CAP_OOB;
     un_session.tx_batch=UN_PA7_TX_BATCH_FOR_BAUD(es->baud_rate);
     un_saved_baud=es->baud_rate;un_pending_baud=0;un_pending_batch=0;un_exit_mode=0;
     un_saved_features=es->un_rx_mask;un_saved_features_valid=1u;
     un_io_failed=un_exiting=false;un_tx_used=un_tx_pos=0;
     un_session_enter(&un_session);un_ack_low=true;un_ack_at=un_ms;
    }else if((uint32_t)(un_ms-un_entry_at)>=UN_ENTRY_RETRY_MS){
     un_entry_pending=false;un_entry_link_ready=0u;
    }
   }
  }
  if(un_session.active){
   if(un_ack_low && un_ms-un_ack_at>=UN_PA7_ACK_MS+1){un_ack_low=false;un_ack_at=un_ms;}
   un_flush_reply();
   if(!un_tx_used && un_rx_pending_n){
    memcpy(un_session.rx.data,un_rx_pending,un_rx_pending_n);
    un_exiting=un_session_dispatch(&un_session,un_rx_pending_n)!=0;
    un_rx_pending_n=0;un_flush_reply();
   }
   if(!un_tx_used && un_ms-un_last_rx>250)un_session_rx_reset(&un_session);
   unsigned budget=64;
   while(!un_ack_low && (!un_tx_used || un_full_duplex()) && !un_rx_pending_n &&
         !un_exiting && !un_io_failed && un_rx_count && budget--){
    uint8_t byte=un_rx[un_rx_head++];un_rx_head%=sizeof(un_rx);un_rx_count--;
    un_last_rx=un_ms;un_receive_byte(byte);
    un_flush_reply();
   }
   if(un_pending_baud && !un_tx_used && !un_io_failed && un_output_empty() &&
      !cu_esp_get_state()->uart_tx_shift_valid && !cu_esp_get_state()->uart_tx_udr_valid){
    uint32_t target=un_pending_baud;uint8_t cap=un_pending_batch;
    un_pending_baud=0;un_pending_batch=0;
    if(!cu_esp_set_baud_rate(target)){
     uint8_t batch=UN_PA7_TX_BATCH_FOR_BAUD(target);
     if(cap && cap<batch)batch=cap;
     un_session.tx_batch=batch;
    }
   }
   if(un_exiting && !un_tx_used && !un_io_failed && un_output_empty() && !un_line_high())un_exit();
  }
  un_net_poll();
  if(un_session.active && !un_ack_low && !un_exiting && !un_io_failed &&
     !un_tx_used && !un_rx_pending_n && !un_session.rx.count && !un_rx_count){
   if(!ue_service(&un_endpoint,&un_game,&un_client,un_ms))ug_push(&un_game,&un_client);
   un_flush_reply();
  }
 }
 un_servicing=false;
}
auint cu_uzenet_pina(auint value,auint cycle)
{
 if(!cu_uzenet_enabled())return value;
 cu_uzenet_tick(cycle);
 return (value&~0x80U)|((un_line_high()&&!un_ack_low&&!ucp_host_pa7_irq_low())?0x80U:0U);
}
boole cu_uzenet_uart_write(uint8 byte,auint cycle)
{
 if(!cu_uzenet_enabled())return FALSE;
 cu_uzenet_tick(cycle);
 if(cu_uzenet_boot6_active()&&cu_uzenet_boot6_rx_byte(byte))return TRUE;
 if(ucp_host_rx_byte(byte))return TRUE;
 if(cu_uzenet_boot6_rx_byte(byte))return TRUE;
 if(!un_session.active)return FALSE;
 if(un_rx_count==sizeof(un_rx)){un_session_rx_reset(&un_session);un_io_failed=true;}
 else{un_rx[(un_rx_head+un_rx_count)%sizeof(un_rx)]=byte;un_rx_count++;}
 return TRUE;
}
boole cu_uzenet_stock_write(const char *bytes,auint length)
{
 if(un_raw_output || !cu_uzenet_enabled() || (!un_session.active&&!un_capture&&!ucp_active&&!cu_uzenet_boot6_active()))return FALSE;
 if(ucp_active){cu_uzenet_voice_room_rx((const uint8_t *)bytes,(unsigned)length);return TRUE;}
 if(cu_uzenet_boot6_active())return TRUE;
 while(length--){
  if(un_capture)(void)un_net_tap((uint8_t)*bytes++);
  else if(un_defer(&un_session,(const uint8_t *)bytes++,1)!=1)un_io_failed=true;
 }
 return TRUE;
}
auint cu_uzenet_stock_capacity(void)
{
 if(!cu_uzenet_enabled() || !un_session.active)return 4096;
 /* Prefix mismatches can emit three retained bytes plus the current byte. */
 return (UN_DEFERRED_BYTES-un_session.count)/4;
}
#endif
