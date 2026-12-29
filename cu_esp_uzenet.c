/*
 * Host adapter for the portable Uzenet ESP8266 firmware.
 * The protocol, endpoint and game services live in third_party/uzenet.
 * This file replaces GPIO/UART/RTOS scheduling with emulated-cycle scheduling.
 */
#include "cu_esp_uzenet.h"
#include "cu_esp_uart_rx.h"
#ifdef ENABLE_UZENET
#include "cu_esp.h"
#include "cu_uart.h"
#include "cu_avr.h"
#include "cu_types.h"
#include "diagnostics.h"
#include "configfile.h"
#include "third_party/uzenet/include/un_session.h"
#include "third_party/uzenet/include/un_endpoint.h"
#include "third_party/uzenet/include/un_saved_link.h"
#include <stdbool.h>
#include <stdio.h>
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

/* ---- Firmware build feature set (see cu_esp_uzenet.h) ---- */
static auint un_features;
static boole un_features_loaded;
static const struct { const char *name; auint mask; } un_feature_names[] = {
 {"relay",CU_UN_FEAT_RELAY},{"boot-stream",CU_UN_FEAT_BOOT_STREAM},
 {"coproc",CU_UN_FEAT_COPROC},{"voice",CU_UN_FEAT_VOICE},{"unmux",CU_UN_FEAT_UNMUX},
 {"boot6",CU_UN_FEAT_BOOT6},{"lan-room",CU_UN_FEAT_LAN_ROOM},
 {"deferred-link",CU_UN_FEAT_DEFERRED_LINK},
 {"uart0-fast",CU_UN_FEAT_UART0_FAST},
 {"stock",CU_UN_FEAT_STOCK},{"full",CU_UN_FEAT_FULL},
};
boole cu_uzenet_parse_features(const char *spec, auint *out_mask)
{
 auint mask=0u;
 boole first=TRUE;
 if(!spec||!out_mask)return FALSE;
 while(*spec){
  char word[24];unsigned n=0;int sign=0;
  while(*spec==' '||*spec==',')spec++;
  if(!*spec)break;
  if(*spec=='+'||*spec=='-'){sign=(*spec=='-')?-1:1;spec++;}
  while(*spec&&*spec!=','&&*spec!=' '&&n<sizeof(word)-1u){
   char c=*spec++;word[n++]=(c=='_')?'-':(char)((c>='A'&&c<='Z')?c+32:c);
  }
  word[n]=0;
  if(!n)return FALSE;
  auint bits=0u;
  for(unsigned i=0;i<sizeof(un_feature_names)/sizeof(un_feature_names[0]);i++)
   if(!strcmp(word,un_feature_names[i].name)){bits=un_feature_names[i].mask;break;}
  if(!bits)return FALSE;
  /* A leading bare name starts from nothing; a leading +/- edits the default. */
  if(first&&sign)mask=CU_UN_FEAT_DEFAULT;
  if(sign<0)mask&=~bits;
  else mask|=bits;
  first=FALSE;
 }
 if(first)return FALSE;
 /* Same dependencies as firmware/Kconfig: voice needs the coprocessor. */
 if(!(mask&CU_UN_FEAT_COPROC))mask&=~CU_UN_FEAT_VOICE;
 *out_mask=mask;
 return TRUE;
}
auint cu_uzenet_features(void)
{
 if(!un_features_loaded){
  const char *spec=getenv("CUZEBOX_UZENET_FEATURES");
  auint mask=CU_UN_FEAT_DEFAULT;
  if(spec&&*spec&&!cu_uzenet_parse_features(spec,&mask)){
   fprintf(stderr,"CUZEBOX_UZENET_FEATURES: unknown feature in \"%s\"; using full build\n",spec);
   mask=CU_UN_FEAT_DEFAULT;
  }
  un_features=mask;un_features_loaded=TRUE;
 }
 return un_features;
}
void cu_uzenet_set_features(auint mask)
{
 if(!(mask&CU_UN_FEAT_COPROC))mask&=~CU_UN_FEAT_VOICE;
 un_features=mask;un_features_loaded=TRUE;
}

static UnSession un_session;
static UnTrigger un_trigger;
static UnLinkPulse un_link_pulse;   /* deferred-link start pulse (150..400 ms low) */
static UnLinkPulse un_coproc_pulse; /* no-TLS coproc/UMX PA7 entry (500..900 ms low) */
static UnLinkEntry un_link_entry;
static uint8_t un_entry_link_ready;
/* firmware un_pin_no_link / un_session_no_link: a 500..900 ms PA7 pulse
 * enters the session without the TLS link and with a 1 KiB coproc arena. */
static bool un_pin_no_link, un_session_no_link;
static uint8_t un_tx[UN_ENCODED_MAX], un_tx_used, un_tx_pos;
static uint8_t un_rx_pending[UN_BODY_MAX], un_rx_pending_n;
static uint8_t un_rx[1024];
static unsigned un_rx_head, un_rx_count;
static bool un_exiting, un_ack_low, un_io_failed, un_raw_output;
static bool un_clock_valid, un_servicing, un_entry_pending;
static uint32_t un_entry_at;
static uint32_t un_cycle, un_now_cycle, un_ms, un_remainder;
/* ESP UART0 hardware RX FIFO (cu_esp_uart_rx.h). */
static cu_esp_uart_rx_t un_esp_rx;
static int un_uart0_fast(void){ return cu_uzenet_has(CU_UN_FEAT_UART0_FAST) ? 1 : 0; }
static uint32_t un_avr_cycle(void){ return (uint32_t)cu_avr_get_state()->cycle; }
boole cu_uzenet_esp_rx_accept(auint cycle, auint frame_cycles)
{
 if(!cu_uzenet_enabled())return TRUE;
 return cu_esp_uart_rx_byte(&un_esp_rx,(uint32_t)cycle,(uint32_t)frame_cycles,un_uart0_fast())?TRUE:FALSE;
}
void cu_uzenet_esp_rx_stall(auint us)
{
 if(!cu_uzenet_enabled())return;
 cu_esp_uart_rx_stall(&un_esp_rx,un_avr_cycle(),(uint32_t)us);
}
/* esp_wifi_start(): PHY wake-up and SPI-flash reads mask UART0; the flash
 * reads (>= 357 us) outlast either PHY lock (234 us stock, 40.4 us fast). */
void cu_uzenet_esp_wifi_start(void)
{
 uint32_t phy=un_uart0_fast()?CU_ESP_RX_STALL_PHY_FAST_US:CU_ESP_RX_STALL_PHY_STOCK_US;
 cu_uzenet_esp_rx_stall(phy>CU_ESP_RX_STALL_WIFI_US?phy:CU_ESP_RX_STALL_WIFI_US);
}
/* UN_SET_BAUD switch in un_uart_switch_baud: worker blocked until this cycle. */
static bool un_baud_settling;
static uint32_t un_baud_settle_at;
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
 boole deferred = cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK);
 memset(out, 0, 8);
 /* firmware un_session_link_ctrl: only a deferred-link build has a held
  * saved link to report or start, and it starts only from HELD + saved. */
 if(action == 1u && deferred && es->translink_state == UNSL_HELD && es->uzenet_link_enabled)
  (void)cu_esp_unlink_start();
 out[0] = (deferred && es->uzenet_link_enabled != 0u) ? 1u : 0u;
 out[1] = deferred ? es->translink_state : 0u;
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
static unsigned un_output_used(void)
{
 cu_state_esp_t *es=cu_esp_get_state();
 if(es->read_buf_pos_in>=es->read_buf_pos_out)
  return (unsigned)(es->read_buf_pos_in-es->read_buf_pos_out);
 return (unsigned)(sizeof(es->read_buf)-es->read_buf_pos_out+es->read_buf_pos_in);
}
static bool un_output_empty(void)
{
 return un_output_used()==0u;
}
static void un_raw_write(const uint8_t *bytes,unsigned n)
{
 un_raw_output=true;
 cu_esp_txl((const char *)bytes,n);
 un_raw_output=false;
 cu_uart_esp_rx_kick((auint)un_now_cycle);
}
/* Exit-path baud restore (firmware ucp_exit_locked / un_exit_locked call
 * un_uart_switch_baud): after TX has drained, the worker blocks for the
 * shift-register guard, switches, and only then writes the deferred stock
 * output. Input meanwhile waits (ucp_rx_hold), decoded at the old rate. */
static bool un_tail_pending;
static uint32_t un_tail_at, un_tail_baud;
static uint8_t un_tail_out[UN_DEFERRED_BYTES];
static unsigned un_tail_out_n;
static void un_tail_switch(uint32_t target)
{
 uint32_t cur=un_tail_pending?un_tail_baud:(uint32_t)cu_esp_get_state()->baud_rate;
 if(!target||target==cur)return;
 un_tail_at=(un_tail_pending?un_tail_at:un_now_cycle)+
            cu_uzenet_us_to_cycles(cu_uzenet_switch_guard_us(cur));
 un_tail_baud=target;un_tail_pending=true;
}
static void un_tail_write(const uint8_t *bytes,unsigned n)
{
 if(!un_tail_pending){un_raw_write(bytes,n);return;}
 if(n>sizeof(un_tail_out)-un_tail_out_n)n=(unsigned)(sizeof(un_tail_out)-un_tail_out_n);
 memcpy(un_tail_out+un_tail_out_n,bytes,n);un_tail_out_n+=n;
}
static void un_tail_service(void)
{
 if(!un_tail_pending||(int32_t)(un_now_cycle-un_tail_at)<0)return;
 un_tail_pending=false;
 (void)cu_esp_set_baud_rate((auint)un_tail_baud);
 if(un_tail_out_n){unsigned n=un_tail_out_n;un_tail_out_n=0;un_raw_write(un_tail_out,n);}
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
#include "cu_esp_boot_stream.inc" /* CONFIG_UN_BOOT_STREAM */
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
 un_pin_no_link=un_session_no_link=false;
 ucp_rx_hold_n=ucp_rx_hold_pos=0u;
 cu_uzenet_coproc_exit();
 /* A reset does not wait out the exit-path switch guard. */
 if(un_tail_pending){un_tail_pending=false;(void)cu_esp_set_baud_rate((auint)un_tail_baud);}
 un_tail_out_n=0;
 cu_uzenet_unroom_reset();
 cu_uzenet_unmux_reset();
 cu_uzenet_voice_reset();
 cu_uzenet_boot6_reset();
 cu_boot_stream_reset(); /* CONFIG_UN_BOOT_STREAM */
 un_net_disconnect();
 un_net_host_reset(); /* scores + post-coproc action (cu_esp_uzenet_net.inc) */
 ucp_svc_reset(); /* service clocks keep counting ESP uptime across un_ms resets */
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
 un_saved_baud=un_pending_baud=0;un_baud_settling=false;
 cu_esp_uart_rx_reset(&un_esp_rx);
 un_tail_pending=false;un_tail_out_n=0;
 un_saved_features=0;un_saved_features_valid=un_exit_mode=un_pending_batch=0;
}
/* firmware un_uart_switch_baud guard for UN_SET_BAUD: called once TX has
 * drained; true while the worker is still inside the guard delay. */
static bool un_baud_guard_waiting(void)
{
 if(!un_baud_settling){
  un_baud_settling=true;
  un_baud_settle_at=un_now_cycle+cu_uzenet_us_to_cycles(
   cu_uzenet_switch_guard_us((uint32_t)cu_esp_get_state()->baud_rate));
 }
 if((int32_t)(un_now_cycle-un_baud_settle_at)<0)return true;
 un_baud_settling=false;
 return false;
}
static void un_flush_reply(void)
{
 if(!un_tx_used || un_ack_low || un_io_failed || un_ms-un_ack_at<2 ||
    !un_output_empty() || un_line_high())return;
 /* A coprocessor frame part-way through the PA7 gate finishes first: the
  * firmware writes it synchronously, so nothing can interleave with it. */
 if(ucp_tx_q_pos)return;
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
 /* firmware un_exit_locked: un_mux_stop() + ucp_exit_locked() -- an in-session
  * coprocessor context, its arena and the UMX tunnel never outlive the
  * session. (A standalone binary-PING coproc keeps running.) */
 if(!ucp_active)cu_uzenet_coproc_exit();
 cu_uzenet_unmux_reset();
 un_pending_baud=0;un_pending_batch=0;un_baud_settling=false;
 if(!un_exit_mode){
  if(un_saved_baud)un_tail_switch(un_saved_baud);
  if(un_saved_features_valid)(void)cu_esp_un_f_set(un_saved_features);
 }else{
  /* firmware: exit mode 1 only requests the held saved link (deferred-link
   * builds); it does not force an open link into passthrough. */
  cu_state_esp_t *es=cu_esp_get_state();
  if(cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK) &&
     es->translink_state==UNSL_HELD && es->uzenet_link_enabled)(void)cu_esp_unlink_start();
 }
 un_saved_baud=0;un_saved_features_valid=0;un_exit_mode=0;
 while(un_deferred_pop(&un_session,&bytes[count]))count++;
 un_session.active=0;un_session_rx_reset(&un_session);
 un_exiting=un_ack_low=un_entry_pending=false;un_entry_link_ready=0u;un_rx_pending_n=0;
 un_pin_no_link=un_session_no_link=false;
 memset(&un_trigger,0,sizeof(un_trigger));memset(&un_link_pulse,0,sizeof(un_link_pulse));
 memset(&un_coproc_pulse,0,sizeof(un_coproc_pulse));
 memset(&un_link_entry,0,sizeof(un_link_entry));
 if(count)un_tail_write(bytes,count);
}
/* un_service() receive loop.
 * firmware ucp_send_frame is synchronous: the worker reads nothing while it
 * blocks (queue full) or after a coprocessor EXIT, and a UzeNet request cannot
 * be answered ahead of a coprocessor reply still owed. */
static void un_drain_rx(void)
{
 unsigned budget=512;
 while(!un_ack_low && !un_baud_settling && (!un_tx_used || un_full_duplex()) && !un_rx_pending_n &&
       !un_exiting && !un_io_failed && un_rx_count && !ucp_host_rx_blocked() &&
       (!ucp_tx_pending || ucp_host_mux_wants(un_rx[un_rx_head])) && budget--){
  uint8_t byte=un_rx[un_rx_head++];un_rx_head%=sizeof(un_rx);un_rx_count--;
  un_last_rx=un_ms;un_receive_byte(byte);
  un_flush_reply();
 }
}
void cu_uzenet_tick(auint cycle)
{
 if(!cu_uzenet_enabled() || un_servicing)return;
 un_servicing=true;
 un_now_cycle=(uint32_t)cycle;
 ucp_last_cycle=(uint32_t)cycle;
 un_tail_service();
 ucp_host_flush_pending((uint32_t)cycle);
 ucp_host_service_timeouts();
 ucp_host_pa7_poll();
 ucp_host_drain_held(); /* RX the ESP could not read yet (queue full / EXIT) */
 if(ucp_active){
  ucp_sample_uart_hw(); /* standalone ucp_tick */
  if(!un_clock_valid){un_cycle=cycle;un_clock_valid=true;}
  uint32_t d=(uint32_t)(cycle-un_cycle);
  if(d<=0x7fffffffU){
   un_cycle=cycle;
   uint64_t sc=(uint64_t)d*1000U+un_remainder;
   un_ms+=(uint32_t)(sc/ESP_UZEBOX_CORE_FREQUENCY);
   un_remainder=(uint32_t)(sc%ESP_UZEBOX_CORE_FREQUENCY);
  }
  cu_uzenet_unmux_tick();
  cu_uzenet_unroom_tick(); /* un_esp.inc: LAN room also ticks during coproc */
  cu_boot6_app_dbg_tick(); /* un_esp.inc: :6060 App Debug also ticks during coproc */
  if(!(un_session.active && ucp_ctx))ucp_ntp_tick(); /* un_esp.inc worker loop */
  un_servicing=false;return;
 }
 ucp_svc_on_exit(); /* ucp_exit_locked: the flash read cache is gone with the session */
 ucp_run_post_exit_action(); /* un_coproc.inc: deferred LINK_START after exit */
 cu_uzenet_unroom_tick();
 cu_uzenet_unmux_tick();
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
 cu_boot_stream_tick(); /* CONFIG_UN_BOOT_STREAM worker service */
 if(!(un_session.active && ucp_ctx))ucp_ntp_tick(); /* SNTP poll (CONFIG_UN_RELAY) */
 if(un_ms-un_sample_at>=5){
  un_sample_at=un_ms;
  if(!un_session.active && un_trigger_sample(&un_trigger,un_line_high(),un_ms)){
   un_entry_pending=true;un_entry_at=un_ms;un_pin_no_link=false;
   un_entry_link_ready=0u;memset(&un_link_entry,0,sizeof(un_link_entry));
  }
  /* The 500..900 ms no-link pulse exists only in coprocessor builds and the
   * 150..400 ms link-start pulse only in deferred-link builds (un_gpio_sample). */
  if(!un_session.active && cu_uzenet_has(CU_UN_FEAT_COPROC) &&
     uncp_sample(&un_coproc_pulse,un_line_high(),un_ms)){
   un_entry_pending=true;un_entry_at=un_ms;un_pin_no_link=true;
   un_entry_link_ready=1u;memset(&un_link_entry,0,sizeof(un_link_entry));
  }
  if(!un_session.active && cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK) &&
     cu_esp_get_state()->translink_state==UNSL_HELD &&
     unlp_sample(&un_link_pulse,un_line_high(),un_ms) && cu_esp_unlink_start())
   cu_esp_txp("\r\n>");
 }
 if(un_session.active && ucp_ctx && un_rx_count && !un_tx_used){
  /* firmware un_worker(): the UART RX notification wakes the worker at once
   * instead of at the next 1 ms service tick. */
  un_drain_rx();
  ucp_host_flush_pending((uint32_t)cycle);
 }
 if(un_ms-un_service_at>=UN_PA7_SERVICE_MS){
  un_service_at=un_ms;
  if(!un_session.active && un_entry_pending){
   cu_state_esp_t *es=cu_esp_get_state();
   int transparent=es->user_input_mode==ESP_USER_MODE_UNVARNISHED && es->link_state[0]==CU_ESP_LS_OPEN;
   /* Without CONFIG_UN_DEFERRED_LINK the firmware enters at once. */
   if(!un_entry_link_ready && !cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK))un_entry_link_ready=1u;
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
              un_output_empty() && es->baud_rate &&
              !cu_boot_stream_blocks_entry(); /* un_enter(): boot service owns UART */
    if(idle){
     un_entry_pending=false;un_entry_link_ready=0u;
     un_session.capabilities=UN_CAPABILITIES|UN_CAP_RELAY|UN_CAP_DIRECT|UN_CAP_GAME|UN_CAP_OOB;
     un_session.tx_batch=UN_PA7_TX_BATCH_FOR_BAUD(es->baud_rate);
     un_saved_baud=es->baud_rate;un_pending_baud=0;un_pending_batch=0;un_exit_mode=0;un_baud_settling=false;
     un_saved_features=es->un_rx_mask;un_saved_features_valid=1u;
     un_io_failed=un_exiting=false;un_tx_used=un_tx_pos=0;
     un_session_enter(&un_session);un_ack_low=true;un_ack_at=un_ms;
     un_session_no_link=un_pin_no_link;un_pin_no_link=false;
    }else if((uint32_t)(un_ms-un_entry_at)>=UN_ENTRY_RETRY_MS){
     un_entry_pending=false;un_entry_link_ready=0u;un_pin_no_link=false;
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
   un_drain_rx();
   if(un_pending_baud && !un_tx_used && !un_io_failed && un_output_empty() &&
      !cu_esp_get_state()->uart_tx_shift_valid && !cu_esp_get_state()->uart_tx_udr_valid &&
      !un_baud_guard_waiting()){
    /* un_uart_switch_baud's shift-register guard has elapsed. */
    uint32_t target=un_pending_baud;uint8_t cap=un_pending_batch;
    un_pending_baud=0;un_pending_batch=0;
    if(!cu_esp_set_baud_rate(target)){
     uint8_t batch=UN_PA7_TX_BATCH_FOR_BAUD(target);
     if(cap && cap<batch)batch=cap;
     un_session.tx_batch=batch;
    }
   }
   /* firmware un_exit_locked runs after every coprocessor reply has left. */
   if(un_exiting && !un_baud_settling && !un_tx_used && !ucp_tx_pending && !un_io_failed && un_output_empty() &&
      !un_line_high())un_exit();
  }
  un_net_poll();
  if(un_session.active && !un_ack_low && !un_exiting && !un_io_failed &&
     !un_tx_used && !ucp_tx_pending && !un_rx_pending_n && !un_session.rx.count && !un_rx_count){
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
/* One AVR->ESP byte through the firmware's readers. FALSE: plain AT input. */
static boole un_uart_route(uint8 byte)
{
 if(un_tail_pending && !ucp_rx_draining){ucp_rx_hold_byte(byte);return TRUE;}
 if(cu_uzenet_boot6_active()&&cu_uzenet_boot6_rx_byte(byte))return TRUE;
 if(cu_boot_stream_rx_owned(byte))return TRUE; /* CONFIG_UN_BOOT_STREAM owns UART */
 if(ucp_host_rx_byte(byte))return TRUE; /* standalone coproc, or RX held for it */
 /* firmware un_boot6_probe_byte: the BL6 matcher runs first unless the PING
  * probe already holds bytes; non-BL6 bytes then reach the probe. */
 if(!ucp_probe_pos && cu_uzenet_boot6_rx_byte(byte))return TRUE;
 if(ucp_host_probe_byte(byte))return TRUE;
 if(cu_boot_stream_filter(byte))return TRUE; /* 9600: 1d/1e/1f browser commands */
 if(!un_session.active)return FALSE;
 if(un_rx_count==sizeof(un_rx)){
  /* firmware un_uart_overflow: a no-link session only resets the coproc
   * parser; otherwise the session fails. */
  if(un_session_no_link){if(ucp_rx)coproc_rx_reset(ucp_rx);}
  else{un_session_rx_reset(&un_session);un_io_failed=true;}
 }
 else{un_rx[(un_rx_head+un_rx_count)%sizeof(un_rx)]=byte;un_rx_count++;}
 return TRUE;
}
boole cu_uzenet_uart_write(uint8 byte,auint cycle)
{
 if(!cu_uzenet_enabled())return FALSE;
 if(un_boot_replaying)return FALSE; /* boot-stream/BL6 bytes replayed to AT */
 cu_uzenet_tick(cycle);
 return un_uart_route(byte);
}
boole cu_uzenet_stock_write(const char *bytes,auint length)
{
 if(un_raw_output || !cu_uzenet_enabled())return FALSE;
 if(!ucp_active&&!cu_uzenet_boot6_active()&&cu_boot_stream_server((const uint8_t *)bytes,length))return TRUE;
 if(!un_session.active&&!un_capture&&!ucp_active&&!cu_uzenet_boot6_active())return FALSE;
 if(ucp_active)return TRUE;
 if(cu_uzenet_boot6_active())return TRUE;
 while(length--){
  if(un_capture)(void)un_net_tap((uint8_t)*bytes++);
  else if(un_defer(&un_session,(const uint8_t *)bytes++,1)!=1)un_io_failed=true;
 }
 return TRUE;
}
auint cu_uzenet_stock_capacity(void)
{
 auint boot_cap;
 if(cu_uzenet_enabled() && cu_boot_stream_capacity(&boot_cap))return boot_cap;
 if(!cu_uzenet_enabled() || !un_session.active)return 4096;
 /* Prefix mismatches can emit three retained bytes plus the current byte. */
 return (UN_DEFERRED_BYTES-un_session.count)/4;
}
/* Paced or gated ESP output, or received bytes a coprocessor session has yet
 * to read, need finer servicing than the idle interval. */
boole cu_uzenet_coproc_fast_tick(void)
{
 return (cu_uzenet_coproc_tx_active() || boot6_tx_q_len>0u ||
         (un_session.active && ucp_ctx && un_rx_count>0u)) ? TRUE : FALSE;
}
#endif
