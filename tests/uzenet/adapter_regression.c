/* Exercise the production adapter with a deterministic host/UART boundary. */
#include "../../cu_esp_uzenet.c"
#include <assert.h>
#include <errno.h>

static cu_state_esp_t es;
static cu_state_cpu_t cpu;
static uint8_t output[8192], control[256];
static unsigned output_n, control_n;
cu_state_esp_t *cu_esp_get_state(void){return &es;}
cu_state_cpu_t *cu_avr_get_state(void){return &cpu;}
void cu_esp_txl(const char *p,auint n)
{
 if(cu_uzenet_stock_write(p,n))return;
 assert(output_n+n<=sizeof(output));
 memcpy(output+output_n,p,n);output_n+=n;
 es.read_buf_pos_in+=n;
}
sint32 cu_esp_process_ipd(void){return 0;}
void cu_esp_txp(const char *s){cu_esp_txl(s,(auint)strlen(s));}
/* No held saved link in this harness: the deferred-link start reports none. */
static unsigned stub_unlink_calls;
static uint32 stub_build_id = 0x12345678u;
int cu_esp_unlink_start(void){stub_unlink_calls++;if(es.translink_state==1u){es.translink_state=2u;return 1;}return 0;}
int cu_esp_un_f_set(uint16 mask){if(mask&~0x3fffu)return 0;es.un_rx_mask=mask;return 1;}
int cu_esp_at_build_id(uint32 *build){if(build)*build=stub_build_id;return 1;}
auint cu_esp_set_baud_rate(auint baud){es.baud_rate=baud;return 0U;}
void cu_esp_save_config(void){}
void cu_uart_esp_rx_kick(auint cycle){(void)cycle;}
sint32 cu_esp_net_send(uint32 sock,sint8 *p,sint32 n,sint32 flags)
{
 (void)sock;(void)flags;
 assert(control_n+(unsigned)n<=sizeof(control));
 memcpy(control+control_n,p,n);control_n+=n;return n;
}
static void step(unsigned milliseconds)
{
 for(unsigned i=0;i<milliseconds;i++){
  cpu.cycle+=28637;cu_uzenet_tick(cpu.cycle);
 }
}
static void drain(void){es.read_buf_pos_out=es.read_buf_pos_in;}
static void pump(unsigned ms){while(ms--){step(1);drain();}}
static unsigned decode(UnRx *rx)
{
 unsigned got=0;memset(rx,0,sizeof(*rx));
 for(unsigned i=0;i<output_n;i++){unsigned n=un_receive(rx,output[i]);if(n)got=n;}
 output_n=0;return got;
}
static void queue_request(uint8_t type,const uint8_t *p,unsigned n)
{
 uint8_t bytes[UN_BODY_MAX],crc=0;bytes[0]=type;
 if(n)memcpy(bytes+1,p,n);
 for(unsigned i=0;i<=n;i++)crc=un_crc8(crc,bytes[i]);
 bytes[n+1]=crc;
 assert(cu_uzenet_uart_write(UN_DELIM,cpu.cycle));
 for(unsigned i=0;i<n+2;i++){
  if(bytes[i]==UN_DELIM || bytes[i]==UN_ESCAPE){
   assert(cu_uzenet_uart_write(UN_ESCAPE,cpu.cycle));
   assert(cu_uzenet_uart_write(bytes[i]^0x20,cpu.cycle));
  }else assert(cu_uzenet_uart_write(bytes[i],cpu.cycle));
 }
 assert(cu_uzenet_uart_write(UN_DELIM,cpu.cycle));
}
static void request(uint8_t type,const uint8_t *p,unsigned n)
{
 queue_request(type,p,n);
 pump(100);
}
static void entry(void)
{
 cpu.iors[CU_IO_DDRA]=0;step(120);
 cpu.iors[CU_IO_DDRA]=0x80;cpu.iors[CU_IO_PORTA]=0;step(30);
 cpu.iors[CU_IO_DDRA]=0;step(5);
 assert(un_session.active && un_ack_low && !(cu_uzenet_pina(0,cpu.cycle)&0x80));
 step(35);assert(un_ack_low && !output_n);
 step(10);assert(!un_ack_low && !output_n);
 assert(cu_uzenet_pina(0,cpu.cycle)&0x80);
 cpu.iors[CU_IO_DDRA]=0x80; /* READY */
 pump(100);
 UnRx rx;assert(decode(&rx)==11 && rx.data[0]==UN_ENTERED);
 assert(rx.data[3]==4 && rx.data[8]==un_session.tx_batch+1 && rx.data[10]==40);
}
static void network(void)
{
 uint8_t cfg[19]={'T','E','S','T','G','A','M','E'};
 cfg[8]=1;cfg[16]=1;cfg[17]=2;cfg[18]=1;
 es.user_input_mode=ESP_USER_MODE_UNVARNISHED;es.link_state[0]=CU_ESP_LS_OPEN;
 step(1);
#ifndef ENABLE_OPENSSL
 assert(ue_start(cfg,un_ms)==UE_BACKEND && !un_io_failed);
#else
 int relay=socket(AF_INET,SOCK_DGRAM,0);assert(relay>=0);
 struct sockaddr_in address={0},client_address;
 address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
 assert(bind(relay,(struct sockaddr*)&address,sizeof(address))==0);
 socklen_t size=sizeof(address);
 assert(getsockname(relay,(struct sockaddr*)&address,&size)==0);
 assert(fcntl(relay,F_SETFL,O_NONBLOCK)==0);
 assert(ue_start(cfg,un_ms)==0);step(1);
 assert(control_n==25 && control[0]==UR_OPEN);
 uint8_t ticket[68]={0};memcpy(ticket,"UNCT",4);ticket[4]=6;
 memcpy(ticket+6,control+21,4);memcpy(ticket+10,"MATCH001",8);
 ticket[23]=1;ticket[24]=3;ticket[25]=1;
 memcpy(ticket+26,&address.sin_addr.s_addr,4);
 unsigned port=ntohs(address.sin_port);ticket[30]=port;ticket[31]=port>>8;
 memset(ticket+32,0x5a,32);ur_put32(ticket+64,60);
 /* Tickets can span reads; secret bytes must never reach the AVR FIFO. */
 cu_esp_txl((const char*)ticket,13);
 cu_esp_txl((const char*)ticket+13,55);
 assert(!output_n && !un_session.count);
 step(1);assert(un_client.state==UC_BINDING);
 uint8_t packet[UV3_PACKET_MAX];int got=-1;
 for(unsigned i=0;i<100 && got<0;i++){
  size=sizeof(client_address);
  got=recvfrom(relay,packet,sizeof(packet),0,(struct sockaddr*)&client_address,&size);
  if(got<0){usleep(1000);step(1);}
 }
 assert(got==29 && uv3_is_packet(packet,(size_t)got));
 UrReplay replay={0};UrV3Decoded dec;
 assert(uv3_open(packet,(size_t)got,ticket+32,0,ticket+10,1,&replay,&dec) && dec.type==UR_HELLO);
 int rlen=uv3_seal_fields(packet,ticket+32,UV3_FLAG_S2C,ticket+10,0,UR_READY,1,0,3,1,NULL,NULL,0);
 assert(rlen==28 && sendto(relay,packet,(size_t)rlen,0,(struct sockaddr*)&client_address,size)==rlen);
 for(unsigned i=0;i<100 && un_client.state!=UC_READY;i++){usleep(1000);step(1);}
 assert(un_client.state==UC_READY);
 /* Reject unauthenticated packets and duplicate authenticated sequences. */
 packet[10]^=1;
 assert(!uc_receive(&un_client,packet,(size_t)rlen,un_ms));
 packet[10]^=1;assert(!uc_receive(&un_client,packet,(size_t)rlen,un_ms));
 un_net_close();step(1);
 assert(control[control_n-1]==UR_CLOSE);
 cu_esp_txl("UNCX",4);assert(!un_capture && !output_n);
 close(relay);
#endif
 es.user_input_mode=ESP_USER_MODE_AT;es.link_state[0]=0;
 step(1);
}
static void stream_fixture(void)
{
 cu_uzenet_reset();memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 output_n=control_n=0;
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;
 es.baud_rate=223722;es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.reset_pin=1;
 entry();
 es.user_input_mode=ESP_USER_MODE_UNVARNISHED;es.link_state[0]=CU_ESP_LS_OPEN;
 un_transparent=true; /* fixture starts after a completed TCP/Room handshake */
 un_client.state=UC_READY;un_client.protocol=UR_PROFILE;un_client.lease_ms=3600000;
 un_client.born=un_client.last_rx=un_client.last_tx=un_ms;
 assert(ur_history_init(&un_client.history,3,1,2));
 memset(un_client.key,0x5a,sizeof un_client.key);un_client.match[0]=7;
 un_client.services.active=un_client.services.ready=1;un_client.services.born=un_ms;
 un_client.relay.samples=1;un_client.relay.rtt=4;up_begin(&un_client,0,un_ms);
 un_endpoint.configured=un_endpoint.running=1;un_game.active=1;
 uint8_t cmd[]={1,UE_INPUT_STREAM,1};
 ue_command(&un_endpoint,&un_game,&un_client,cmd,sizeof cmd,un_ms);
 assert(un_endpoint.input_duplex);un_tx_used=un_tx_pos=0;
 un_peer_query_at=un_direct_at=un_ms;
 for(unsigned f=0;f<2;f++){
  uint8_t local[8]={1,2},remote[8]={0,0,3,4};
  assert(uc_submit(&un_client,f,local));ur_frame(&un_client.history,f,0)->pending=0;
  assert(ur_merge(&un_client.history,f,2,remote));
 }
 un_endpoint.input_sent=2; /* the AVR already received this prefix */
 cpu.iors[CU_IO_DDRA]=0; /* PAUSE with a complete reply retained */
 uint8_t held[]={0x7e,0x7d};assert(un_send(UN_ECHO_REPLY,held,sizeof held));
}
static void duplex_uart(void)
{
 stream_fixture();
 uint8_t held[UN_ENCODED_MAX];unsigned held_n=un_tx_used;
 memcpy(held,un_tx,held_n);
 uint8_t body[11]={0};ur_put32(body,2);ur_put32(body+4,2);body[8]=1;body[9]=0x7e;body[10]=0x7d;
 queue_request(UN_INPUT_WRITE,body,sizeof body);step(2);
 assert(un_endpoint.frame==2 && un_client.next==3 && !un_endpoint.input_error);
 assert(!un_tx_pos && un_tx_used==held_n && !memcmp(un_tx,held,held_n) && !output_n);
 const UrFrame *v=ur_frame(&un_client.history,2,0);assert(v && v->pads[0]==0x7e && v->pads[1]==0x7d);
 /* A later tagged request gets one pending slot; it cannot overwrite the
  * held response or let subsequent uploads overtake the request. */
 queue_request(UN_CAPS,NULL,0);
 ur_put32(body+4,3);queue_request(UN_INPUT_WRITE,body,sizeof body);step(5);
 assert(un_client.next==3 && un_rx_count && !output_n);
 assert(un_tx_used==held_n && !memcmp(un_tx,held,held_n));
 step(300);assert(un_client.next==3 && !un_io_failed);
 cpu.iors[CU_IO_DDRA]=0x80;pump(100);
 assert(un_client.next==4 && !un_rx_count && !un_io_failed && !un_endpoint.input_error);
 UnRx rx={0};unsigned replies=0;
 for(unsigned i=0;i<output_n;i++)if(un_receive(&rx,output[i])){
  if(!replies){assert(rx.data[0]==UN_ECHO_REPLY && rx.data[1]==0x7e && rx.data[2]==0x7d);}
  else if(replies==1)assert(rx.data[0]==0x81);
  replies++;
 }
 assert(replies>=2);cu_uzenet_reset();drain();output_n=0;
 puts("PASS: escaped streaming uploads continue during PAUSE; held replies and one pending command retain order");
}
#ifdef ENABLE_OPENSSL
static unsigned count_fetches(int relay,unsigned duration,unsigned frame,uint32_t *last)
{
 unsigned count=0;uint8_t packet[UV3_PACKET_MAX];
 for(unsigned i=0;i<duration;i++){
  step(1);assert(un_client.state==UC_READY && !un_io_failed && !un_tx_pos && !output_n);
  ssize_t n;
  while((n=recv(relay,packet,sizeof packet,MSG_DONTWAIT))>0){
   if(!uv3_is_packet(packet,(size_t)n) || packet[UV3_HEADER_SIZE]!=UV3_REC_FETCH)continue;
   assert(n==32 && packet[UV3_HEADER_SIZE+1]==4 && ur_get32(packet+UV3_HEADER_SIZE+2)==frame);
   if(*last)assert(un_ms-*last>=40);
   *last=un_ms;count++;
  }
  assert(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK));
 }
 return count;
}
static void stream_recovery(void)
{
 stream_fixture();uint8_t local[8]={1,2};assert(uc_submit(&un_client,2,local));
 ur_frame(&un_client.history,2,0)->pending=0;
 int relay=socket(AF_INET,SOCK_DGRAM,0);assert(relay>=0);
 struct sockaddr_in addr={0};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
 assert(!bind(relay,(struct sockaddr*)&addr,sizeof addr));socklen_t size=sizeof addr;
 assert(!getsockname(relay,(struct sockaddr*)&addr,&size));
 memcpy(un_client.endpoint,&addr.sin_addr.s_addr,4);unsigned port=ntohs(addr.sin_port);
 un_client.endpoint[4]=port;un_client.endpoint[5]=port>>8;
 uint32_t last=0;assert(!count_fetches(relay,40,2,&last));
 uint8_t consumed[9]={0};ur_put32(consumed,2);ur_put32(consumed+4,3);
 queue_request(UN_INPUT_WRITE,consumed,sizeof consumed);
 assert(count_fetches(relay,90,2,&last)==3 && un_endpoint.frame==2);
 uint8_t remote[8]={0,0,3,4};assert(ur_merge(&un_client.history,2,2,remote));
 assert(!count_fetches(relay,40,3,&last)); /* never fetch an unsampled frame */
 assert(uc_submit(&un_client,3,local));ur_frame(&un_client.history,3,0)->pending=0;
 last=0;assert(!count_fetches(relay,20,3,&last));
 un_client.pace.period=100*256;un_client.relay.rtt=60;
 assert(count_fetches(relay,6,3,&last)==1);
 un_endpoint.input_duplex=0;un_client.relay.rtt=4;un_client.wanted=0;last=0;
 assert(count_fetches(relay,6,3,&last)==1);
 close(relay);cu_uzenet_reset();drain();output_n=0;
 puts("PASS: actual adapter owns held-UART recovery, nominal-tick horizon and40ms retries; legacy recovery retained");
}
#endif
static void cancel_fence(void)
{
 stream_fixture();un_tx_used=un_tx_pos=0;cpu.iors[CU_IO_DDRA]=0x80;
 un_capture=un_ticket_pending=true;
 request(UN_CANCEL,NULL,0);
 UnRx rx;assert(decode(&rx)==2 && rx.data[0]==UN_CANCEL_REPLY && rx.data[1]==0);
 assert(control_n==1 && control[0]==UR_CLOSE && un_client.state==UC_IDLE);
 cu_esp_txl("UNC",3);request(UN_CANCEL,NULL,0);
 assert(decode(&rx)==2 && rx.data[1]==0); /* partial close fence is insufficient */
 cu_esp_txl("X",1);request(UN_CANCEL,NULL,0);
 assert(decode(&rx)==2 && rx.data[1]==1 && !un_capture && !un_ticket_pending);
 request(UN_CANCEL,NULL,0);assert(decode(&rx)==2 && rx.data[1]==1 && control_n==1);
 request(UN_EXIT,NULL,0);assert(!un_session.active);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: CANCEL waits for complete Room close fence, remains retry-safe, then permits EXIT");
}
int main(int argc,char **argv)
{
 if(argc==2){
  if(!strcmp(argv[1],"duplex"))duplex_uart();
  else if(!strcmp(argv[1],"cancel"))cancel_fence();
#ifdef ENABLE_OPENSSL
  else if(!strcmp(argv[1],"recovery"))stream_recovery();
#endif
  else assert(!"unknown case");
  return 0;
 }
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;
 es.baud_rate=115200;cu_uzenet_reset();
 step(150);assert(!cu_uzenet_enabled() && !un_session.active);
 es.at_firmware_profile=CU_ESP_AT_FW_UZENET;
 step(150);assert(!cu_uzenet_enabled() && !un_session.active);
 es.reset_pin=1;
 /* A valid entry pulse must survive a stock beacon still in the FIFO. */
 cpu.iors[CU_IO_DDRA]=0;step(120);
 cu_esp_txl("!M\0\0",4);
 cpu.iors[CU_IO_DDRA]=0x80;cpu.iors[CU_IO_PORTA]=0;step(30);
 cpu.iors[CU_IO_DDRA]=0;step(10);
 assert(un_entry_pending && !un_session.active && output_n==4);
 step(90);assert(un_entry_pending && !un_session.active);
 drain();output_n=0;step(5);assert(un_session.active && un_ack_low);
 cu_uzenet_reset();drain();output_n=0;
 entry();
 /* UART completions may be delivered after the periodic firmware tick. */
 uint32_t before=un_ms;
 cu_uzenet_tick(cpu.cycle-1000);
 assert(un_ms==before);
 /* A real 32-bit cycle wrap must still advance time normally. */
 un_cycle=cpu.cycle=0xfffff000U;
 before=un_ms;step(2);assert(un_ms-before==2);
 UnRx rx;
 request(UN_CAPS,NULL,0);assert(decode(&rx)==5 && rx.data[0]==0x81 && rx.data[1]==4);
 uint8_t info[]={1,UE_SERVICE_INFO};
 request(UE_REQUEST,info,sizeof(info));assert(decode(&rx)>=3 && rx.data[2]==UE_OK);
 /* Duplicate transaction has an identical cached response. */
 uint8_t previous[UN_BODY_MAX];memcpy(previous,rx.data,sizeof(previous));
 request(UE_REQUEST,info,sizeof(info));assert(decode(&rx)>=3 && !memcmp(previous,rx.data,7));
 network();
 /* Stock bytes remain deferred until explicitly pulled or exiting. */
 cu_esp_txl("AT\r\n",4);assert(!output_n && un_session.count==4);
 cpu.iors[CU_IO_DDRA]=0; /* PAUSE */
 request(UN_CAPS,NULL,0);assert(!output_n && un_tx_used);
 pump(20);assert(!output_n);
 cpu.iors[CU_IO_DDRA]=0x80;pump(100);assert(decode(&rx)==5);
 uint8_t name[]={0,'L','E','E'};
 assert(us_profile_write(0,name+1,3));
 uint8_t loaded[24];assert(us_profile_read(0,loaded)==3 && !memcmp(loaded,"LEE",3));
 assert(us_profile_read(1,loaded)==-1);
 cu_uzenet_set_config_path("player-a.cfg");
 assert(us_profile_write(0,(const uint8_t *)"ALICE",5));
 cu_uzenet_set_config_path("player-b.cfg");
 assert(us_profile_write(0,(const uint8_t *)"BOB",3));
 cu_uzenet_reset();
 assert(us_profile_read(0,loaded)==3 && !memcmp(loaded,"BOB",3));
 cu_uzenet_set_config_path("player-a.cfg");
 assert(us_profile_read(0,loaded)==5 && !memcmp(loaded,"ALICE",5));
 /* Resume the transport exercise after the deliberate reset above. */
 entry();cu_esp_txl("AT\r\n",4);
 {
  uint8_t b115[4]={0x00,0xc2,0x01,0x00},b0[4]={0,0,0,0},bbad[4]={100,0,0,0};
  es.baud_rate=9600;un_session.tx_batch=UN_PA7_TX_BATCH_FOR_BAUD(9600);
  un_saved_baud=9600;
  request(UN_SET_BAUD,bbad,4);assert(decode(&rx)==3 && rx.data[0]==UN_ERROR && es.baud_rate==9600);
  request(UN_SET_BAUD,b115,4);assert(decode(&rx)==6 && rx.data[0]==UN_SET_BAUD_REPLY && rx.data[5]==12);
  assert(es.baud_rate==115200 && un_session.tx_batch==12);
  request(UN_SET_BAUD,b0,4);assert(decode(&rx)==6 && rx.data[0]==UN_SET_BAUD_REPLY && rx.data[5]==1);
  assert(es.baud_rate==9600 && un_session.tx_batch==1);
  request(UN_SET_BAUD,b115,4);assert(decode(&rx)==6 && es.baud_rate==115200);
  /* UN_SET_FEATURES (0x0A) */
  uint8_t fbad[2]={0x00,0x40},fok[2]={0xfe,0x3f};
  es.un_rx_mask=0;un_saved_features=0;un_saved_features_valid=1u;
  request(UN_SET_FEATURES,fbad,2);assert(decode(&rx)==3 && rx.data[0]==UN_ERROR && es.un_rx_mask==0);
  request(UN_SET_FEATURES,fok,2);assert(decode(&rx)==3 && rx.data[0]==UN_SET_FEATURES_REPLY && es.un_rx_mask==0x3ffe);
  /* UN_LINK_CTRL (0x0B) */
  uint8_t q0=0,q1=1;
  es.uzenet_link_enabled=1u;es.translink_state=1u;es.state|=ESP_AP_CONNECTED;stub_unlink_calls=0;
  request(UN_LINK_CTRL,&q0,1);
  assert(decode(&rx)==9 && rx.data[0]==UN_LINK_CTRL_REPLY && rx.data[1]==1 && rx.data[2]==1 && rx.data[3]==1 && rx.data[5]==0x78 && rx.data[8]==0x12);
  request(UN_LINK_CTRL,&q1,1);
  assert(decode(&rx)==9 && rx.data[0]==UN_LINK_CTRL_REPLY && rx.data[2]==2 && stub_unlink_calls==1);
  /* UN_EXIT(0) restores baud and features */
 }
 request(UN_EXIT,NULL,0);
 assert(!un_session.active && es.baud_rate==9600 && es.un_rx_mask==0 && output_n>=4 && !memcmp(output+output_n-4,"AT\r\n",4));
 /* UN_EXIT(1) keeps baud and feature mask and re-enters passthrough when link 0 is open */
 output_n=0;entry();
 {
  uint8_t b115[4]={0x00,0xc2,0x01,0x00},fok[2]={0xfe,0x3f},em=1;
  es.baud_rate=9600;un_saved_baud=9600;es.un_rx_mask=0;un_saved_features=0;un_saved_features_valid=1u;
  es.link_state[0]=CU_ESP_LS_OPEN;es.cip_mode=0;es.user_input_mode=ESP_USER_MODE_AT;
  request(UN_SET_BAUD,b115,4);assert(decode(&rx)==6 && es.baud_rate==115200);
  request(UN_SET_FEATURES,fok,2);assert(decode(&rx)==3 && es.un_rx_mask==0x3ffe);
  request(UN_EXIT,&em,1);
  assert(!un_session.active && es.baud_rate==115200 && es.un_rx_mask==0x3ffe && es.cip_mode==1u && es.user_input_mode==ESP_USER_MODE_UNVARNISHED);
 }
 es.baud_rate=9600;es.un_rx_mask=0;es.cip_mode=0;es.user_input_mode=ESP_USER_MODE_AT;es.link_state[0]=CU_ESP_LS_IDLE;
 output_n=0;
 /* New entry/reset does not carry transaction or FIFO state across sessions. */
 entry();cu_uzenet_reset();assert(!un_session.active && !un_tx_used && !un_rx_count);
 es.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;
 assert(!cu_uzenet_uart_write(0x7e,cpu.cycle));
 assert(cu_uzenet_pina(0x5a,cpu.cycle)==0x5a);
 puts("Uzenet adapter GPIO/ACK/flow/framing/retry/profiles/EXIT: PASS");
 duplex_uart();cancel_fence();
#ifdef ENABLE_OPENSSL
 stream_recovery();
#endif
 return 0;
}
