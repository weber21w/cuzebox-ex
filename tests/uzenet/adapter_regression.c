/* Exercise the production adapter with a deterministic host/UART boundary. */
/* The LAN room binds real loopback ports. The firmware's default (43810) lies
 * in the ephemeral range, where any other process may hold it, so the test
 * moves the base to a free block below that range. The emulator is unchanged. */
#include "../../third_party/uzenet/include/un_room_core.h"
_Static_assert(UNROOM_DEFAULT_PORT==43810u,"firmware LAN room port changed");
#undef UNROOM_DEFAULT_PORT
#define UNROOM_DEFAULT_PORT test_lan_port()
static unsigned test_lan_port(void);
#include "../../cu_esp_uzenet.c"
#include <assert.h>
#include <errno.h>
#ifndef _WIN32
#include <sys/wait.h>
#endif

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
static unsigned stub_unlink_calls,stub_unlink_fail;
static uint32 stub_build_id = 0x12345678u;
int cu_esp_unlink_start(void){stub_unlink_calls++;if(!stub_unlink_fail && es.translink_state==1u){es.translink_state=2u;return 1;}return 0;}
int cu_esp_un_f_set(uint16 mask){if(mask&~0x3fffu)return 0;es.un_rx_mask=mask;return 1;}
int cu_esp_at_build_id(uint32 *build){if(build)*build=stub_build_id;return 1;}
auint cu_esp_set_baud_rate(auint baud){es.baud_rate=baud;return 0U;}
void cu_esp_save_config(void){}
static unsigned stub_close_calls;
void cu_esp_close_socket(uint32 sock){stub_close_calls++;if(sock<ESP_MAX_LINKS)es.link_state[sock]=CU_ESP_LS_IDLE;}
void cu_uart_esp_rx_kick(auint cycle){(void)cycle;}
#ifdef ENABLE_ESP_ROM
void cu_esp_rom_output(const uint8 *data,unsigned n){(void)data;(void)n;}
#endif
/* Wi-Fi station model (cu_esp_ap.c): the coprocessor's mem_mode 2 Wi-Fi stop
 * drops the station; a join restarts the association timers. */
static unsigned stub_ap_disconnects,stub_wifi_joins,stub_tls_clear_calls,stub_join_calls;
void cu_esp_tls_session_clear(void){stub_tls_clear_calls++;}
void cu_esp_lan_on_cwmode_change(cu_state_esp_t *e){(void)e;}
void cu_esp_ap_disconnect(cu_state_esp_t *e,uint8 close_sockets)
{
 stub_ap_disconnects++;
 if(close_sockets)for(uint32 i=0;i<ESP_MAX_LINKS;i++)cu_esp_close_socket(i);
 e->join_delay_timer=e->ip_delay_timer=0;e->state&=~(uint32)(ESP_AP_CONNECTED|ESP_INTERNET_ACCESS);
}
sint32 cu_esp_ap_start_join(cu_state_esp_t *e,const char *ssid,const char *pwd,const char *bssid){(void)e;(void)ssid;(void)pwd;(void)bssid;return -1;}
void cu_esp_wifi_join_cycles(uint8 boot,auint *connect_cycles,auint *gotip_cycles)
{
 (void)boot;stub_wifi_joins++;stub_join_calls++;*connect_cycles=100;*gotip_cycles=200;
}
/* Bytes the boot-stream / BL6 adapters hand back to the stock AT path. */
static uint8_t replayed[512];
static unsigned replayed_n;
void cu_uart_esp_replay(const uint8 *p,auint n,auint cycle)
{
 (void)cycle;
 assert(replayed_n+n<=sizeof(replayed));
 memcpy(replayed+replayed_n,p,n);replayed_n+=n;
/* the coproc probe tests use these names */
#define stub_replay replayed
#define stub_replay_n replayed_n
}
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
 /* un_net.inc: ue_start also opens the online scoreboard for this ROM. */
 assert(un_scores.bound && !memcmp(un_scores.rom,"TESTGAME",8));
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
/* Coprocessor fidelity against firmware un_coproc.inc / un_esp.inc. */
static coproc_rx_t cp_reply;
static unsigned cp_frames(uint8_t *seqs, unsigned max)
{
 unsigned n=0;coproc_rx_reset(&cp_reply);
 for(unsigned i=0;i<output_n;i++)
  if(coproc_rx_feed(&cp_reply,output[i])>0){if(n<max)seqs[n]=cp_reply.hdr.seq;n++;coproc_rx_reset(&cp_reply);}
 output_n=0;return n;
}
static unsigned cp_ping(uint8_t seq,const coproc_cmd_ping_open_t *op,uint8_t *buf)
{
 return coproc_encode_frame(COPROC_CMD_PING,seq,0,op,op?(uint16_t)sizeof(*op):0u,buf,COPROC_MAX_FRAME_BYTES);
}
static void cp_write(const uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)(void)cu_uzenet_uart_write(b[i],cpu.cycle);}
static void coproc_fidelity(void)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 uint8_t seqs[8];
 auint m=0;
 /* Feature names follow tools/build_firmware.py flags. */
 assert(cu_uzenet_parse_features("stock,+coproc",&m) && m==(CU_UN_FEAT_STOCK|CU_UN_FEAT_COPROC));
 assert(cu_uzenet_parse_features("full,-lan-room",&m) && m==(CU_UN_FEAT_FULL&~CU_UN_FEAT_LAN_ROOM));
 assert(cu_uzenet_parse_features("-voice",&m) && m==(CU_UN_FEAT_DEFAULT&~CU_UN_FEAT_VOICE));
 assert(cu_uzenet_parse_features("stock,+voice",&m) && m==CU_UN_FEAT_STOCK); /* voice needs coproc */
 assert(cu_uzenet_parse_features("STOCK,+Deferred_Link",&m) && m==(CU_UN_FEAT_STOCK|CU_UN_FEAT_DEFERRED_LINK));
 assert(!cu_uzenet_parse_features("stock,+warp",&m));

 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;es.reset_pin=1;
 es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.baud_rate=115200;es.user_input_mode=ESP_USER_MODE_AT;
 cu_uzenet_set_features(CU_UN_FEAT_DEFAULT);
 cu_uzenet_reset();drain();output_n=0;
 /* Probe: a non-matching byte returns the held prefix to AT, in order. */
 stub_replay_n=0;
 /* The breaking byte follows it to AT (ucp_pass_push), never to BL6/boot filters. */
 assert(cu_uzenet_uart_write(0xA5,cpu.cycle));
 assert(cu_uzenet_uart_write('X',cpu.cycle));
 assert(stub_replay_n==2 && stub_replay[0]==0xA5 && stub_replay[1]=='X');
 /* ...and a stalled prefix is flushed after 40 ms (ucp_probe_service). */
 stub_replay_n=0;
 assert(cu_uzenet_uart_write(0xA5,cpu.cycle) && cu_uzenet_uart_write(COPROC_CMD_PING,cpu.cycle));
 step(30);assert(stub_replay_n==0);
 step(15);assert(stub_replay_n==2 && stub_replay[0]==0xA5 && stub_replay[1]==COPROC_CMD_PING);
 /* Not sniffed in transparent passthrough or in a build without coproc. */
 es.user_input_mode=ESP_USER_MODE_UNVARNISHED;
 assert(!cu_uzenet_uart_write(0xA5,cpu.cycle));
 es.user_input_mode=ESP_USER_MODE_AT;
 cu_uzenet_set_features(CU_UN_FEAT_STOCK);
 assert(!cu_uzenet_uart_write(0xA5,cpu.cycle));
 cu_uzenet_set_features(CU_UN_FEAT_DEFAULT);

 /* Binary open, then two requests back to back: both replies, in order. */
 coproc_cmd_ping_open_t op;memset(&op,0,sizeof(op));
 unsigned n=cp_ping(1,&op,f);cp_write(f,n);
 assert(ucp_active && ucp_ctx);
 pump(20);assert(cp_frames(seqs,8)==1 && seqs[0]==1);
 /* Standalone arena: 16 KiB default on the ESP8266. */
 assert(ucp_ctx->arena_cap==16384u);
 n=cp_ping(2,NULL,f);cp_write(f,n);
 n=cp_ping(3,NULL,f);cp_write(f,n);
 pump(20);assert(cp_frames(seqs,8)==2 && seqs[0]==2 && seqs[1]==3);
 /* A partial frame is discarded after 60 ms without input. */
 n=cp_ping(4,NULL,f);cp_write(f,3);
 assert(ucp_rx->pos>0);step(70);assert(ucp_rx->pos==0);
 n=cp_ping(5,NULL,f);cp_write(f,n);
 pump(20);assert(cp_frames(seqs,8)==1 && seqs[0]==5);
 cu_uzenet_coproc_exit();assert(!ucp_active && !ucp_ctx);
 cu_uzenet_reset();drain();output_n=0;

 /* A 500..900 ms PA7 pulse enters without the link and gives the in-session
  * coprocessor a 1 KiB arena; the context dies with the session. */
 cpu.iors[CU_IO_DDRA]=0;step(120);
 cpu.iors[CU_IO_DDRA]=0x80;cpu.iors[CU_IO_PORTA]=0;step(600);
 cpu.iors[CU_IO_DDRA]=0;step(5);
 assert(un_session.active && un_session_no_link);
 cpu.iors[CU_IO_DDRA]=0x80; /* READY */
 pump(100);{UnRx rx;assert(decode(&rx)==11 && rx.data[0]==UN_ENTERED);}
 n=cp_ping(6,NULL,f);cp_write(f,n);step(2);
 assert(ucp_ctx && ucp_ctx->arena_cap==1024u);
 pump(30);output_n=0;
 request(UN_EXIT,NULL,0);
 assert(!un_session.active && !un_session_no_link && !ucp_ctx && !ucp_active);
 /* A normal entry gets the firmware's 10.25 KiB online arena. */
 output_n=0;entry();
 n=cp_ping(7,NULL,f);cp_write(f,n);step(2);
 assert(ucp_ctx && ucp_ctx->arena_cap==CU_COPROC_ONLINE_ARENA_BYTES && CU_COPROC_ONLINE_ARENA_BYTES==10496u);
 pump(30);output_n=0;
 request(UN_EXIT,NULL,0);assert(!un_session.active && !ucp_ctx);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: coproc features, probe replay/40 ms flush/eligibility, reply FIFO, 60 ms reset, no-link 1 KiB and online arenas, exit teardown");
}
/* Voice coprocessor fidelity against firmware un_coproc.inc ucp_voice_io. */
static int voice_io(uint8_t op,const void *p,uint16_t n,uint8_t *rop,uint8_t *out,uint16_t *olen)
{
 return cu_uzenet_voice_bridge_io(op,(const uint8_t *)p,n,rop,out,(uint16_t)(sizeof(coproc_rsp_voice_tick_t)+COPROC_VOICE_MAX_DATA),olen);
}
static uint8_t voice_open(uint8_t mode,uint16_t local_port,uint32_t room)
{
 coproc_cmd_voice_open_t o;uint8_t rop=0,out[160];uint16_t olen=0;
 memset(&o,0,sizeof o);o.mode=mode;o.uart_codec=UN_VOICE_CODEC_ADPCM4;o.sample_div=4;o.local_port=local_port;o.room_id=room;
 assert(voice_io(COPROC_CMD_VOICE_OPEN,&o,sizeof o,&rop,out,&olen)==0);
 assert(rop==COPROC_RSP_VOICE_STATUS && olen==sizeof(coproc_rsp_voice_status_t));
 return out[0];
}
static void voice_fidelity(void)
{
 uint8_t rop=0,out[160];uint16_t olen=0;
 coproc_rsp_voice_status_t st;
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cu_uzenet_reset();drain();output_n=0;
 /* VOICE_DIAL stub was removed: voice bridge rejects it (-1) and coproc returns UNSUPPORTED. */
 coproc_cmd_voice_dial_t dc={COPROC_VOICE_DIAL_CALL,0,3,0};uint8_t dreq[sizeof dc+3];
 memcpy(dreq,&dc,sizeof dc);memcpy(dreq+sizeof dc,"911",3);
 assert(voice_io(COPROC_CMD_VOICE_DIAL,dreq,(uint16_t)sizeof dreq,&rop,out,&olen)==-1);
 assert(cu_uzenet_voice_bridge_io(COPROC_CMD_VOICE_DIAL,NULL,0,&rop,out,sizeof out,&olen)==-1);
 /* LOOPBACK binds nothing and reports cmd.local_port; TICK always answers
  * RSP_VOICE_TICK, DIRECT_PCM included (no raw paced downlink). */
 assert(voice_open(UN_VOICE_MODE_LOOPBACK,4321,0)==0 && uv_h_ctx && uv_h_fd==ESP_INVALID_SOCKET);
 assert(voice_io(COPROC_CMD_VOICE_STATUS,NULL,0,&rop,out,&olen)==0);
 memcpy(&st,out,sizeof st);assert(st.err_code==0 && st.local_port==4321);
 uv_h_ctx->cfg_flags|=UN_VOICE_CFG_DIRECT_PCM;
 {coproc_cmd_voice_tick_t t={0,0};
  assert(voice_io(COPROC_CMD_VOICE_TICK,&t,sizeof t,&rop,out,&olen)==0 && rop==COPROC_RSP_VOICE_TICK && olen>=sizeof(coproc_rsp_voice_tick_t));}
 /* firmware un_net_close resets voice (COPROC && VOICE, relay build). */
 un_net_close();assert(!uv_h_ctx);
 cu_uzenet_set_features(CU_UN_FEAT_STOCK|CU_UN_FEAT_COPROC);
 assert(voice_open(UN_VOICE_MODE_LOOPBACK,0,0)==0 && uv_h_ctx);
 un_net_close();assert(uv_h_ctx); /* no CONFIG_UN_VOICE: nothing to reset */
 cu_uzenet_voice_reset();
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 /* Socket modes: Wi-Fi stopped by COPROC mem_mode 2 -> err 2 before socket(). */
 ucp_stopped_wifi=true;
 assert(voice_open(UN_VOICE_MODE_P2P_UDP,0,0)==2 && !uv_h_ctx && uv_h_fd==ESP_INVALID_SOCKET);
 ucp_stopped_wifi=false;
 assert(voice_open(UN_VOICE_MODE_P2P_UDP,0,0)==0 && uv_h_ctx && uv_h_fd!=ESP_INVALID_SOCKET);
 cu_uzenet_voice_reset();
 /* Relay build SESSION: room/peer defaults and the v3 voice rx hook. */
 assert(voice_open(UN_VOICE_MODE_UZENET_SESSION,0,0)==0 && uv_h_ctx->room_id==0x554E5631u &&
        un_client.voice.rx_cb==uv_h_session_voice_rx);
 /* Relay endpoint auto-voice exists in COPROC+VOICE+RELAY builds only. */
 {uint8_t push[24];
  assert(ue_voice_open_auto(&un_client,un_ms)==1 && uv_h_ctx && uv_h_ctx->mode==UN_VOICE_MODE_UZENET_SESSION);
  assert(ue_voice_poll_push(&un_client,push,un_ms)>=2);
  cu_uzenet_voice_reset();
  cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_RELAY);
  assert(ue_voice_open_auto(&un_client,un_ms)==0 && !uv_h_ctx && ue_voice_poll_push(&un_client,push,un_ms)==0);
  cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_VOICE);
  assert(ue_voice_open_auto(&un_client,un_ms)==0 && !uv_h_ctx);
  /* ...and the stub write is a no-op even with an open context. */
  cu_uzenet_set_features(CU_UN_FEAT_FULL);
  assert(voice_open(UN_VOICE_MODE_LOOPBACK,0,0)==0);
  cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_RELAY);
  uint8_t w[3]={0,0x11,0x22};ue_voice_write_cb(&un_client,w,sizeof w,un_ms);
  assert(ue_voice_poll_push(&un_client,push,un_ms)==0);
  cu_uzenet_voice_reset();}
 /* No CONFIG_UN_RELAY: SESSION opens without defaults or hook, socket modes
  * answer err 2, LOOPBACK still works. */
 cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_RELAY);
 assert(voice_open(UN_VOICE_MODE_UZENET_SESSION,0,0)==0 && uv_h_ctx->room_id==0 && !un_client.voice.rx_cb);
 assert(voice_open(UN_VOICE_MODE_P2P_UDP,0,0)==2 && !uv_h_ctx && uv_h_fd==ESP_INVALID_SOCKET);
 assert(voice_open(UN_VOICE_MODE_ROOM_UDP,0,0)==2 && !uv_h_ctx);
 assert(voice_open(UN_VOICE_MODE_LOOPBACK,77,0)==0 && uv_h_ctx && uv_h_ctx->local_port==77);
 cu_uzenet_voice_reset();
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: voice DIAL stub, LOOPBACK port, TICK reply, un_net_close reset, stopped-Wi-Fi err 2, RELAY gating and endpoint stubs match un_coproc.inc");
}
static void boot_fixture(auint features);
static void avr(uint8_t b,boole consumed);
/* Coprocessor transport/lifecycle against firmware ucp_send_raw/ucp_set_baud/
 * ucp_tick/ucp_exit_locked and the un_boot6_probe_byte reader order. */
static unsigned cp_cmd(uint8_t op,uint8_t seq,const void *p,uint16_t n)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 unsigned len=coproc_encode_frame(op,seq,0,p,n,f,sizeof f);
 cp_write(f,len);return len;
}
static void coproc_transport(void)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 uint8_t seqs[40];
 coproc_cmd_ping_open_t op;memset(&op,0,sizeof(op));
 coproc_cmd_set_baud_t sb;memset(&sb,0,sizeof(sb));
 coproc_cmd_pa7_mode_t pm;memset(&pm,0,sizeof(pm));
 memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;es.reset_pin=1;
 es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.baud_rate=115200;es.user_input_mode=ESP_USER_MODE_AT;
 cu_uzenet_set_features(CU_UN_FEAT_DEFAULT);
 cu_uzenet_reset();drain();output_n=0;replayed_n=0;
 unsigned n=cp_ping(1,&op,f);cp_write(f,n);pump(5);assert(ucp_active && cp_frames(seqs,8)==1);

 /* 1. SET_BAUD: the ACK leaves at the old baud (un_uart_switch_baud drains
  * TX first); a reply queued behind it uses the new one. Same for restore. */
 sb.baud=500000u;cp_cmd(COPROC_CMD_SET_BAUD,10,&sb,sizeof sb);
 n=cp_ping(11,NULL,f);cp_write(f,n);
 step(1);assert(es.baud_rate==115200 && cp_frames(seqs,8)==1 && seqs[0]==10);
 step(1);assert(es.baud_rate==115200 && !output_n);  /* ACK still on the wire */
 /* Drained: the ESP sits in un_uart_switch_baud for the measured ESP-12F
  * settle (15 ms by default), still at the old rate, sending nothing and
  * reading nothing; input that arrives meanwhile waits and is answered after. */
 drain();step(1);assert(es.baud_rate==115200 && ucp_baud_settling && !output_n);
 n=cp_ping(13,NULL,f);cp_write(f,n);
 step(13);assert(es.baud_rate==115200 && !output_n && ucp_rx_held());
 step(1);assert(es.baud_rate==115200 && !output_n);
 step(1);assert(es.baud_rate==500000 && !ucp_baud_settling && cp_frames(seqs,8)==1 && seqs[0]==11);
 pump(3);assert(cp_frames(seqs,8)==1 && seqs[0]==13 && !ucp_rx_held());
 drain();sb.baud=0;cp_cmd(COPROC_CMD_SET_BAUD,12,&sb,sizeof sb);
 step(1);assert(es.baud_rate==500000 && cp_frames(seqs,8)==1 && seqs[0]==12);
 drain();step(15);assert(es.baud_rate==500000);
 step(1);assert(es.baud_rate==115200 && !ucp_saved_baud);
 /* CUZEBOX_ESP_BAUD_SETTLE_US overrides the measured part; the firmware
  * guard (250 us above 19200 baud) stays. */
 assert(cu_uzenet_coproc_settle_us(115200)==15000u && cu_uzenet_coproc_settle_us(9600)==15000u);
 setenv("CUZEBOX_ESP_BAUD_SETTLE_US","0",1);
 assert(cu_uzenet_coproc_settle_us(115200)==250u && cu_uzenet_coproc_settle_us(9600)==2000u);
 setenv("CUZEBOX_ESP_BAUD_SETTLE_US","4000",1);assert(cu_uzenet_coproc_settle_us(115200)==4000u);
 setenv("CUZEBOX_ESP_BAUD_SETTLE_US","junk",1);assert(cu_uzenet_coproc_settle_us(115200)==15000u);
 setenv("CUZEBOX_ESP_BAUD_SETTLE_US","0",1);
 sb.baud=500000u;cp_cmd(COPROC_CMD_SET_BAUD,14,&sb,sizeof sb);
 step(1);assert(cp_frames(seqs,8)==1 && seqs[0]==14);
 drain();step(1);assert(es.baud_rate==115200 && ucp_baud_settling); /* 250 us guard armed */
 step(1);assert(es.baud_rate==500000);
 sb.baud=0;cp_cmd(COPROC_CMD_SET_BAUD,15,&sb,sizeof sb);
 step(1);assert(cp_frames(seqs,8)==1 && seqs[0]==15);drain();step(2);assert(es.baud_rate==115200);
 unsetenv("CUZEBOX_ESP_BAUD_SETTLE_US");

 /* 2. A PA7 TX_ARM burst is a FIFO entry: it cannot overtake a queued reply. */
 pm.mode=COPROC_PA7_TX_ARM;cp_cmd(COPROC_CMD_PA7_MODE,20,&pm,sizeof pm);pump(3);
 cp_cmd(COPROC_CMD_PA7_STAGE,21,"STAGEDXX",8);pump(3);assert(cp_frames(seqs,8)==2);
 n=cp_ping(22,NULL,f);cp_write(f,n);assert(ucp_tx_pending && !output_n);
 cpu.iors[CU_IO_DDRA]=0x80;cpu.iors[CU_IO_PORTA]=0;     /* PA7 falling edge */
 ucp_pa7_sampled=false;ucp_host_pa7_poll();
 assert(!output_n && ucp_txq_n==2);
 step(1);
 {
  unsigned k=0;coproc_rx_reset(&cp_reply);
  while(k<output_n && coproc_rx_feed(&cp_reply,output[k])<=0)k++;
  assert(k<output_n && cp_reply.hdr.seq==22 && output_n-(k+1)==8 && !memcmp(output+k+1,"STAGEDXX",8));
  output_n=0;drain();
 }

 /* 3. Backpressure: with the queue full the ESP stops reading (ucp_send_frame
  * blocks); nothing is pushed out ungated past the PA7 gate. */
 pm.mode=COPROC_PA7_FLOW;pm.flags=COPROC_PA7_FLAG_TX_GATE;
 cp_cmd(COPROC_CMD_PA7_MODE,23,&pm,sizeof pm);pump(3);assert(cp_frames(seqs,8)==1);
 for(unsigned i=0;i<24;i++){n=cp_ping((uint8_t)(30+i),NULL,f);cp_write(f,n);}
 step(1);
 assert(ucp_rx_held() && ucp_txq_n==UCP_TXQ_FRAMES && output_n==8);
 pump(400);
 assert(!ucp_rx_held() && !ucp_tx_pending && cp_frames(seqs,40)==24);
 for(unsigned i=0;i<24;i++)assert(seqs[i]==30+i);
 pm.flags=0;cp_cmd(COPROC_CMD_PA7_MODE,24,&pm,sizeof pm);pump(3);output_n=0;

 /* 5. After EXIT the parser takes no more input: the rest of the burst waits
  * and then reaches the probe (here a new PING open) or AT -- never dropped. */
 cp_cmd(COPROC_CMD_EXIT,60,NULL,0);
 n=cp_ping(61,&op,f);cp_write(f,n);
 assert(ucp_rx_held() && ucp_ctx->exit_requested);
 pump(10);assert(ucp_active && ucp_ctx && !ucp_ctx->exit_requested);
 assert(cp_frames(seqs,8)==2 && seqs[0]==60 && seqs[1]==61);
 replayed_n=0;cp_cmd(COPROC_CMD_EXIT,62,NULL,0);cp_write((const uint8_t *)"AT\r\n",4);
 assert(!replayed_n);
 pump(10);assert(!ucp_active && !ucp_ctx && replayed_n==4 && !memcmp(replayed,"AT\r\n",4));
 assert(cp_frames(seqs,8)==1 && seqs[0]==62);

 /* 6. UN_EXIT right behind an in-session coproc request: the reply is sent
  * before the session (and its coprocessor context) is torn down. */
 cu_uzenet_reset();drain();output_n=0;entry();
 n=cp_ping(70,NULL,f);cp_write(f,n);queue_request(UN_EXIT,NULL,0);
 pump(100);
 assert(!un_session.active && !ucp_ctx && !ucp_tx_pending);
 {
  unsigned k=0;coproc_rx_reset(&cp_reply);
  while(k<output_n && coproc_rx_feed(&cp_reply,output[k])<=0)k++;
  /* ...and ahead of the UzeNet EXIT reply it was sent before. */
  assert(output[0]==COPROC_SYNC_MAGIC && k<output_n && cp_reply.hdr.seq==70);
  output_n=0;
 }
 cu_uzenet_reset();drain();output_n=0;

 /* 8/10. OFFLINE_MAX on the ESP8266 stops Wi-Fi: AT links closed, station
  * dropped, the arena ladder fits the 48 KiB cap, and EXIT starts a rejoin. */
 es.state|=ESP_AP_CONNECTED;es.link_state[0]=CU_ESP_LS_OPEN;stub_ap_disconnects=stub_wifi_joins=0;
 op.flags=COPROC_OPEN_FLAG_ARENA_RANGE|COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM|COPROC_OPEN_FLAG_AUTO_BORROW;
 op.arena_bytes=(uint16_t)((48u<<8)|8u);
 n=cp_ping(81,&op,f);cp_write(f,n);pump(5);
 assert(ucp_active && ucp_stopped_wifi && stub_ap_disconnects==1 && es.link_state[0]==CU_ESP_LS_IDLE);
 assert(!(es.state&ESP_AP_CONNECTED) && ucp_ctx->arena_cap<=49152u && ucp_ctx->arena_cap>=8192u);
 cp_frames(seqs,8);cp_cmd(COPROC_CMD_EXIT,82,NULL,0);pump(5);
 assert(!ucp_active && !ucp_stopped_wifi && stub_wifi_joins==1 && es.ip_delay_timer);
 /* The ESP32-C3 build (EmulationModel 2/3): same 32 KiB cap, no Wi-Fi stop, no flash cache. */
 es.emulation_model=2;stub_ap_disconnects=0;output_n=0;
 op.flags=COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM;op.arena_bytes=0xFFFFu;
 n=cp_ping(83,&op,f);cp_write(f,n);pump(5);
 assert(ucp_active && !ucp_stopped_wifi && !stub_ap_disconnects && ucp_ctx->arena_cap==32768u);
 assert(!ucp_ctx->plat.flash_info_fn && !ucp_ctx->plat.net_fetch_fn);
 cu_uzenet_coproc_exit();es.emulation_model=1;
 cu_uzenet_reset();drain();output_n=0;

 /* 11. Reader order at 9600 (un_boot6_probe_byte): the BL6 matcher runs
  * first, the probe only when no BL6 prefix is held, and a byte that breaks a
  * held probe goes to AT -- not to BL6 nor the boot-stream filter. */
 boot_fixture(CU_UN_FEAT_FULL);
 avr(0xA5,TRUE);avr(0x1b,TRUE);
 assert(replayed_n==2 && replayed[0]==0xA5 && replayed[1]==0x1b && !boot6_probe_pos);replayed_n=0;
 avr(0xA5,TRUE);avr(0x1e,TRUE);
 assert(replayed_n==2 && replayed[1]==0x1e && un_boot_mode==UNB_OFF);replayed_n=0;
 avr(0x1b,TRUE);avr('B',TRUE);avr(0xA5,TRUE);
 assert(replayed_n==2 && replayed[0]==0x1b && replayed[1]=='B' && ucp_probe_pos==1);replayed_n=0;
 pump(50);assert(replayed_n==1 && replayed[0]==0xA5 && !ucp_probe_pos);
 cu_uzenet_reset();drain();output_n=replayed_n=0;
 puts("PASS: coproc SET_BAUD ack at old baud then 15 ms measured settle (RX held, env override), PA7 burst FIFO order, RX backpressure, post-EXIT routing, session EXIT keeps replies, offline range/Wi-Fi stop, C3 caps, BL6/probe reader order");
}
/* ESP UART0 RX FIFO (cu_esp_uart_rx.h) and the exit-path baud guard. */
static unsigned rxf_stream(cu_esp_uart_rx_t *f,uint32_t *t,unsigned n,uint32_t bc,int fast)
{
 unsigned lost=0;
 for(unsigned i=0;i<n;i++){*t+=bc;if(!cu_esp_uart_rx_byte(f,*t,bc,fast))lost++;}
 return lost;
}
static void esp_uart_fidelity(void)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 uint8_t seqs[8];
 cu_esp_uart_rx_t q;uint32_t t;auint m;
 /* 1. Continuous AVR TX (1.79M = 160, 3.58M = 80 clocks/byte). The stock
  * driver (thresh 100, 125 us flash ISR) keeps up at 1.79M but not 3.58M;
  * CONFIG_UN_UART0_FAST (thresh 32, 24 us IRAM ISR) keeps up at both. */
 cu_esp_uart_rx_reset(&q);t=1000;assert(rxf_stream(&q,&t,4096,160,0)==0);
 cu_esp_uart_rx_reset(&q);t=1000;{unsigned l=rxf_stream(&q,&t,4096,80,0);assert(l>0 && q.overflows>0);}
 cu_esp_uart_rx_reset(&q);t=1000;assert(rxf_stream(&q,&t,4096,160,1)==0);
 cu_esp_uart_rx_reset(&q);t=1000;assert(rxf_stream(&q,&t,4096,80,1)==0);
 /* Below threshold the bytes wait for the rx timeout (4 byte times + ISR). */
 cu_esp_uart_rx_reset(&q);t=1000;assert(!rxf_stream(&q,&t,20,160,1) && q.count==20);
 cu_esp_uart_rx_advance(&q,t+4*160+cu_esp_uart_rx_us(24)-1);assert(q.count==20);
 cu_esp_uart_rx_advance(&q,t+4*160+cu_esp_uart_rx_us(24));assert(q.count==0);
 /* 2. A 357 us Wi-Fi start with 20 bytes already waiting: lost at 3.58M,
  * absorbed at 1.79M (fast driver). */
 cu_esp_uart_rx_reset(&q);t=1000;rxf_stream(&q,&t,20,80,1);
 cu_esp_uart_rx_stall(&q,t,CU_ESP_RX_STALL_WIFI_US);
 {unsigned l=rxf_stream(&q,&t,400,80,1);assert(l>0 && l<40 && q.overflows==1);}
 cu_esp_uart_rx_reset(&q);t=1000;rxf_stream(&q,&t,20,160,1);
 cu_esp_uart_rx_stall(&q,t,CU_ESP_RX_STALL_WIFI_US);assert(rxf_stream(&q,&t,400,160,1)==0);
 /* 3. Build flag: "uart0-fast" is in the full build, not stock. */
 assert(cu_uzenet_parse_features("full",&m) && (m&CU_UN_FEAT_UART0_FAST));
 assert(cu_uzenet_parse_features("stock",&m) && !(m&CU_UN_FEAT_UART0_FAST));
 assert(cu_uzenet_parse_features("full,-uart0-fast",&m) && !(m&CU_UN_FEAT_UART0_FAST) && (m&CU_UN_FEAT_COPROC));
 assert(cu_uzenet_parse_features("stock,+uart0_fast",&m) && (m&CU_UN_FEAT_UART0_FAST));
 /* 4. Through the adapter: bytes lost to a full FIFO never reach the
  * firmware, and ucp_sample_uart_hw reports the depth and the latched OVF. */
 memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;es.reset_pin=1;
 es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.baud_rate=115200;es.user_input_mode=ESP_USER_MODE_AT;
 cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_UART0_FAST);
 cu_uzenet_reset();drain();output_n=0;
 {
  coproc_rsp_perf_t p;unsigned ok=0;
  cpu.cycle=5000;
  for(unsigned i=0;i<50;i++){cpu.cycle+=80;ok+=cu_uzenet_esp_rx_accept(cpu.cycle,80);}
  memset(&p,0,sizeof p);ucp_host_perf(NULL,&p,0);assert(ok==50 && p.uart_rx_hwm==50 && !p.uart_rx_ovf);
  for(unsigned i=0;i<85;i++){cpu.cycle+=80;ok+=cu_uzenet_esp_rx_accept(cpu.cycle,80);}
  memset(&p,0,sizeof p);ucp_host_perf(NULL,&p,1);
  assert(ok==128 && p.uart_rx_hwm==128 && p.uart_rx_ovf==1);
  memset(&p,0,sizeof p);ucp_host_perf(NULL,&p,0);assert(!p.uart_rx_ovf);
  /* Fast driver, Wi-Fi start (esp_wifi_start) masking UART0 mid-stream. */
  cu_uzenet_set_features(CU_UN_FEAT_FULL);cu_uzenet_reset();
  cpu.cycle=200000;ok=0;
  for(unsigned i=0;i<20;i++){cpu.cycle+=80;ok+=cu_uzenet_esp_rx_accept(cpu.cycle,80);}
  cu_uzenet_esp_wifi_start();
  for(unsigned i=0;i<200;i++){cpu.cycle+=80;ok+=cu_uzenet_esp_rx_accept(cpu.cycle,80);}
  assert(ok>=128 && ok<220);
  /* Not with the stock AT firmware profile: the model is UzeNet-only. */
  es.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;cu_uzenet_esp_wifi_start();ok=0;
  for(unsigned i=0;i<200;i++){cpu.cycle+=80;ok+=cu_uzenet_esp_rx_accept(cpu.cycle,80);}
  assert(ok==200);es.at_firmware_profile=CU_ESP_AT_FW_UZENET;
 }
 /* 5. Coprocessor RX held while the ESP is blocked: the AT ring (1024 B) and
  * the hardware FIFO (128 B), no more. */
 assert(sizeof(ucp_rx_hold)==1024u+128u);
 /* 6. Coprocessor EXIT restores the saved baud through un_uart_switch_baud:
  * 250 us after the EXIT ACK drains; AT input meanwhile waits, then reaches AT. */
 setenv("CUZEBOX_ESP_BAUD_SETTLE_US","0",1);
 cu_uzenet_reset();drain();output_n=0;replayed_n=0;
 {
  coproc_cmd_ping_open_t op;memset(&op,0,sizeof op);op.baud=500000u;
  unsigned n=cp_ping(1,&op,f);cp_write(f,n);pump(5);
  assert(ucp_active && es.baud_rate==500000 && cp_frames(seqs,8)==1);
  cp_cmd(COPROC_CMD_EXIT,2,NULL,0);
  for(unsigned i=0;i<20 && ucp_active;i++){step(1);drain();}
  assert(!ucp_active && un_tail_pending && es.baud_rate==500000);
  cp_write((const uint8_t *)"AT\r\n",4);assert(!replayed_n && ucp_rx_held());
  step(1);
  assert(!un_tail_pending && es.baud_rate==115200 && replayed_n==4 && !memcmp(replayed,"AT\r\n",4));
  replayed_n=0;output_n=0;
 }
 unsetenv("CUZEBOX_ESP_BAUD_SETTLE_US");
 cu_uzenet_set_features(CU_UN_FEAT_DEFAULT);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: ESP UART0 RX FIFO (stock/fast driver, Wi-Fi start stall, PERF hwm/ovf), 1152 B RX hold, coproc EXIT baud guard");
}
static void coproc_apu_timing_fidelity(void)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 uint8_t seqs[16];
 coproc_cmd_ping_open_t op;memset(&op,0,sizeof op);op.arena_bytes=8192u;
 memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;es.reset_pin=1;
 es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.baud_rate=275350;es.user_input_mode=ESP_USER_MODE_AT;
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cu_uzenet_coproc_timing_set(0u,0u,0u);
 cu_uzenet_coproc_drop_tx_bytes(0u);
 cu_uzenet_reset();drain();output_n=0;replayed_n=0;

 unsigned n=cp_ping(1,&op,f);cp_write(f,n);pump(5);
 assert(ucp_active && cp_frames(seqs,8)==1);

 /* 1. Configure 6-voice 31.468 kHz BRR4 + GAUSS4 + LP1_HP1 + half-rate echo
  * (matching Lolo's real hardware APU workload). */
 uint8_t brr_blk[18]={0x04,0x12,0x34,0x56,0x78,0x9A,0xBC,0xDE,0xF0,
                      0x04,0x01,0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF};
 uint8_t aload[6+18];memset(aload,0,sizeof aload);
 aload[1]=0x0Cu;aload[4]=sizeof brr_blk;memcpy(aload+6,brr_blk,sizeof brr_blk);
 cp_cmd(COPROC_CMD_ARENA_LOAD,2,aload,sizeof aload);pump(5);assert(cp_frames(seqs,8)==1);

 coproc_cmd_apu_config_t cfg;memset(&cfg,0,sizeof cfg);
 cfg.num_voices=6u;cfg.flags=COPROC_APU_FLAG_SOFT_CLIP;cfg.out_fmt=COPROC_APU_OUT_MONO_BRR4_8;
 cfg.master_vol=164u;cfg.out_rate=31468u;cfg.synth_rate=31468u;cfg.tick_hz=60u;
 cfg.filt_mode=COPROC_APU_FILT_LP1_HP1;cfg.lp_alpha=196u;cfg.hp_alpha=255u;
 cp_cmd(COPROC_CMD_APU_CONFIG,3,&cfg,sizeof cfg);pump(5);assert(cp_frames(seqs,8)==1);

 uint8_t smap[2+24];memset(smap,0,sizeof smap);
 smap[0]=1u;smap[2]=0u;smap[3]=COPROC_APU_SRC_BRR4;smap[4]=COPROC_APU_SAMP_LOOP;
 smap[10]=sizeof brr_blk;smap[22]=0x34;smap[23]=0x3D; /* 15668 Hz */
 cp_cmd(COPROC_CMD_APU_SAMPLE_MAP,4,smap,sizeof smap);pump(5);assert(cp_frames(seqs,8)==1);

 /* Trigger 5 active BRR4+GAUSS4 voices + enable half-rate echo. */
 uint8_t wops[5*sizeof(coproc_apu_op_trigger_t)+sizeof(coproc_apu_op_echo_t)];
 uint16_t wp=0u;
 for(uint8_t v=0u;v<5u;v++){
  coproc_apu_op_trigger_t tr;memset(&tr,0,sizeof tr);
  tr.op=COPROC_APU_W_TRIGGER;tr.voice=v;tr.src_mode=COPROC_APU_SRC_BRR4;
  tr.sample_id=0u;tr.interp=COPROC_APU_INTERP_GAUSS4;tr.vol=200u;
  tr.phase_inc=0x10000u;tr.gate_flags=COPROC_APU_GATE_ON|COPROC_APU_GATE_RST_PHASE;
  memcpy(wops+wp,&tr,sizeof tr);wp=(uint16_t)(wp+sizeof tr);
 }
 coproc_apu_op_echo_t ec;memset(&ec,0,sizeof ec);
 ec.op=COPROC_APU_W_ECHO;ec.flags=COPROC_APU_ECHO_ENABLE|COPROC_APU_ECHO_HALF_RATE;
 ec.delay_bytes=1024u;ec.wet=56u;ec.feedback=86u;ec.damp=160u;ec.echo_mask=0x1Fu;
 memcpy(wops+wp,&ec,sizeof ec);wp=(uint16_t)(wp+sizeof ec);
 cp_cmd(COPROC_CMD_APU_WRITE,5,wops,wp);pump(5);assert(cp_frames(seqs,8)==1);

 /* 2. Compare estimated ESP8266 latency across U8, BRR4_8, and BRR4-f01 (528 samples). */
 cu_uzenet_coproc_timing_t t_u8,t_b8,t_f01,t_ext;
 coproc_cmd_apu_render_t rc;memset(&rc,0,sizeof rc);rc.sample_count=528u;
 rc.out_fmt=COPROC_APU_OUT_MONO_U8;
 cp_cmd(COPROC_CMD_APU_RENDER,10,&rc,sizeof rc);
 assert(ucp_tx_pending && !output_n); /* held back for simulated ESP8266 render! */
 step(1);assert(!output_n);           /* still rendering at 1 ms */
 pump(10);assert(cp_frames(seqs,8)==1 && seqs[0]==10);
 cu_uzenet_coproc_timing_get(&t_u8);

 rc.out_fmt=COPROC_APU_OUT_MONO_BRR4_8;
 cp_cmd(COPROC_CMD_APU_RENDER,11,&rc,sizeof rc);
 step(3);assert(!output_n);           /* 5-voice BRR4+GAUSS4+Echo->BRR4_8 takes > 3.5 ms! */
 pump(10);assert(cp_frames(seqs,8)==1 && seqs[0]==11);
 cu_uzenet_coproc_timing_get(&t_b8);

 rc.out_fmt=COPROC_APU_OUT_MONO_BRR4;
 cp_cmd(COPROC_CMD_APU_RENDER,12,&rc,sizeof rc);
 pump(12);assert(cp_frames(seqs,8)==1 && seqs[0]==12);
 cu_uzenet_coproc_timing_get(&t_f01);

 assert(t_u8.last_apu_us>=3000u && t_u8.last_apu_us<t_b8.last_apu_us);
 assert(t_b8.last_apu_us>=4500u && t_b8.last_apu_us<=8000u);
 /* Xtensa LX106 asm un_asm_apu_enc_brr4_f01_block replaces -Os division with
  * reciprocal multiply (380 vs 360 cyc/sm), keeping U8 < BRR4_8 < BRR4-f01. */
 assert(t_f01.last_apu_us>t_b8.last_apu_us);

 /* 3. Extra APU latency + periodic deterministic Wi-Fi preemption stall. */
 cu_uzenet_coproc_timing_set(3000u,50u,4000u);
 rc.out_fmt=COPROC_APU_OUT_MONO_BRR4_8;
 step(55); /* cross first 50 ms stall boundary */
 cp_cmd(COPROC_CMD_APU_RENDER,13,&rc,sizeof rc);
 step(10);assert(!output_n); /* ~5.6ms base + 3ms extra + 4ms stall > 10 ms! */
 pump(10);assert(cp_frames(seqs,8)==1 && seqs[0]==13);
 cu_uzenet_coproc_timing_get(&t_ext);
 assert(t_ext.last_apu_us==t_b8.last_apu_us+3000u);
 cu_uzenet_coproc_timing_set(0u,0u,0u);

 /* 4. ESP RX FIFO wakeup delay (cu_esp_uart_rx_ready_cycle) defers reply start. */
 cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_UART0_FAST);
 cu_esp_uart_rx_reset(&un_esp_rx);
 (void)cu_uzenet_esp_rx_accept(cpu.cycle,1038u); /* 10*1038 + 125us ISR ~= 488 us */
 cp_cmd(COPROC_CMD_APU_RENDER,14,&rc,sizeof rc);
 cu_uzenet_coproc_timing_get(&t_ext);
 assert(t_ext.rx_fifo_delay_us>=400u && t_ext.rx_fifo_delay_us<=600u);
 pump(10);assert(cp_frames(seqs,8)==1 && seqs[0]==14);

 /* 5. One-shot wire drop injection drops exactly 1 byte from the next reply. */
 cu_uzenet_coproc_drop_tx_bytes(1u);
 output_n=0;
 cp_cmd(COPROC_CMD_APU_RENDER,15,&rc,sizeof rc);
 pump(10);
 /* Full BRR4_8 reply with CRC = 6 + 4 + 33*9 + 1 = 308 B; 1 byte dropped -> 307 B. */
 assert(output_n==307u);
 cu_uzenet_coproc_timing_get(&t_ext);
 assert(t_ext.drop_tx_bytes==0u);

 cu_uzenet_set_features(CU_UN_FEAT_DEFAULT);
 cu_uzenet_coproc_timing_set(0u,0u,0u);
 cu_uzenet_coproc_drop_tx_bytes(0u);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: coprocessor APU_RENDER workload timing (U8 < BRR4_8 < BRR4-f01), RX FIFO wakeup delay, Wi-Fi stall & TX drop injection");
}
static void coproc_3d_pipeline_fidelity(void)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 uint8_t seqs[16];
 coproc_cmd_ping_open_t op;memset(&op,0,sizeof op);op.arena_bytes=16384u;
 memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;es.reset_pin=1;
 es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.baud_rate=275350;es.user_input_mode=ESP_USER_MODE_AT;
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cu_uzenet_coproc_timing_set(0u,0u,0u);
 cu_uzenet_coproc_drop_tx_bytes(0u);
 cu_uzenet_reset();drain();output_n=0;replayed_n=0;

 unsigned n=cp_ping(1,&op,f);cp_write(f,n);pump(5);
 assert(ucp_active && ucp_ctx && cp_frames(seqs,8)==1);

 /* 1. Init 64x48 8bpp framebuffer with Z-buffer. */
 coproc_cmd_fb_config_t fbi;memset(&fbi,0,sizeof fbi);
 fbi.width=64u;fbi.height=48u;fbi.out_fmt=COPROC_FMT_8BPP;fbi.flags=COPROC_FB_FLAG_ZBUFFER;
 cp_cmd(COPROC_CMD_FB_CONFIG,2,&fbi,sizeof fbi);pump(5);assert(cp_frames(seqs,8)==1);

 /* 2. Upload 8x8 heightfield (slot 0), quad mesh verts (slot 1), prims (slot 2). */
 uint8_t hf_map[64];
 for(unsigned i=0;i<64u;i++)hf_map[i]=(uint8_t)(((i&7u)+((i>>3)&7u))*3u);
 uint8_t aload[6+64];memset(aload,0,sizeof aload);
 aload[0]=0u;aload[1]=0x01u;aload[4]=64u;memcpy(aload+6,hf_map,64u);
 cp_cmd(COPROC_CMD_ARENA_LOAD,3,aload,sizeof aload);pump(5);assert(cp_frames(seqs,8)==1);

 coproc_vert3d_t verts[4]={{-20,-20,0,0},{20,-20,0,0},{20,20,0,0},{-20,20,0,0}};
 uint8_t vload[6+sizeof verts];memset(vload,0,sizeof vload);
 vload[0]=1u;vload[1]=0x01u;vload[4]=(uint8_t)sizeof verts;memcpy(vload+6,verts,sizeof verts);
 cp_cmd(COPROC_CMD_ARENA_LOAD,4,vload,sizeof vload);pump(5);assert(cp_frames(seqs,8)==1);

 coproc_prim3d_t prims[2]={{0u,1u,2u,0xE0u,0u},{0u,2u,3u,0xE0u,0u}};
 uint8_t pload[6+sizeof prims];memset(pload,0,sizeof pload);
 pload[0]=2u;pload[1]=0x01u;pload[4]=(uint8_t)sizeof prims;memcpy(pload+6,prims,sizeof prims);
 cp_cmd(COPROC_CMD_ARENA_LOAD,5,pload,sizeof pload);pump(5);assert(cp_frames(seqs,8)==1);

 /* 3. Single FB_DRAW batch: CLEAR + CAMERA_3D + HEIGHTFIELD + MESH_BATCH. */
 uint8_t dl[2+sizeof(coproc_fb_op_camera_3d_t)+sizeof(coproc_fb_op_heightfield_t)+
            sizeof(coproc_fb_op_mesh_batch_t)+sizeof(coproc_mesh_inst_t)];
 uint16_t dp=0u;
 dl[dp++]=COPROC_FB_OP_CLEAR;dl[dp++]=0x03u;
 coproc_fb_op_camera_3d_t cam;memset(&cam,0,sizeof cam);
 cam.op=COPROC_FB_OP_CAMERA_3D;cam.shades=4u;cam.ly=127;cam.aspect=16u;
 cam.cam_y=80;cam.cam_z=-64;cam.focal=48;cam.half_w=32;cam.half_h=24;
 cam.near_z=4;cam.far_z=1024;cam.z_shift=3u;
 memcpy(dl+dp,&cam,sizeof cam);dp=(uint16_t)(dp+sizeof cam);
 coproc_fb_op_heightfield_t hf;memset(&hf,0,sizeof hf);
 hf.op=COPROC_FB_OP_HEIGHTFIELD;hf.height_slot=0u;hf.attr_slot=0xFFu;
 hf.flags=COPROC_HF_FLAG_WRAP|COPROC_HF_FLAG_ZBUFFER|COPROC_HF_FLAG_FACET_ALT;
 hf.map_w_log2=3u;hf.map_h_log2=3u;hf.cell_shift=5u;hf.patch_radius=3u;
 hf.base_color=0x20u;hf.ramp_levels=4u;hf.ramp_shift=4u;hf.height_scale=4u;hf.horizon_y=20;hf.sky_color=0xC0u;
 memcpy(dl+dp,&hf,sizeof hf);dp=(uint16_t)(dp+sizeof hf);
 coproc_fb_op_mesh_batch_t mb;memset(&mb,0,sizeof mb);
 mb.op=COPROC_FB_OP_MESH_BATCH;mb.count=1u;mb.flags=COPROC_MB_FLAG_ZBUFFER;
 memcpy(dl+dp,&mb,sizeof mb);dp=(uint16_t)(dp+sizeof mb);
 coproc_mesh_inst_t inst;memset(&inst,0,sizeof inst);
 inst.vert_slot=1u;inst.prim_slot=2u;inst.norm_slot=0xFFu;
 inst.x=0;inst.y=80;inst.z=40;inst.scale_q4=24u;
 memcpy(dl+dp,&inst,sizeof inst);dp=(uint16_t)(dp+sizeof inst);
 cp_cmd(COPROC_CMD_FB_DRAW,6,dl,dp);
 pump(10);assert(cp_frames(seqs,8)==1 && seqs[0]==6);
 cu_uzenet_coproc_timing_t t3d;cu_uzenet_coproc_timing_get(&t3d);
 assert(t3d.last_esp_cycles>5000u);
 unsigned mesh_px=0u,terr_px=0u,z_wr=0u;
 for(unsigned i=0;i<64u*48u;i++){
  uint8_t px=ucp_ctx->fb_pixels[i];
  if(px==0xE0u)mesh_px++;
  else if(px>=0x20u && px<=0x28u)terr_px++;
  if(ucp_ctx->fb_zbuf && ucp_ctx->fb_zbuf[i]<255u)z_wr++;
 }
 assert(mesh_px>40u && terr_px>100u && z_wr>150u);

 /* 4. COPROC_VM_SYS_XFORM (MAT + BATCH + TRI3D) via VM_CONFIG + VM_STEP. */
 uint8_t vbuf[256];memset(vbuf,0,sizeof vbuf);
 coproc_vm_xform_mat_t xm;memset(&xm,0,sizeof xm);
 xm.dz=64;xm.scale_q8=256u;
 memcpy(vbuf+0,&xm,sizeof xm); /* mat_cfg at 0, mat[12] at 32 */
 int16_t vm_v[3*3]={-16,-16,0, 16,-16,0, 0,16,0};
 memcpy(vbuf+128,vm_v,sizeof vm_v);
 coproc_vm_xform_batch_t xb;memset(&xb,0,sizeof xb);
 xb.mat_off=32u;xb.src_off=128u;xb.dst_off=160u;xb.count=3u;
 xb.focal_x=48;xb.focal_y=48;xb.half_w=32;xb.half_h=24;xb.near_z=4;
 memcpy(vbuf+96,&xb,sizeof xb);
 uint8_t vml[6+sizeof vbuf];memset(vml,0,sizeof vml);
 vml[0]=3u;vml[1]=0x01u;vml[4]=0u;vml[5]=1u;memcpy(vml+6,vbuf,sizeof vbuf);
 cp_cmd(COPROC_CMD_ARENA_LOAD,7,vml,sizeof vml);pump(5);assert(cp_frames(seqs,8)==1);

 uint16_t code[16];unsigned ci=0u;
 /* XFORM_MAT(r1=0, r2=32, r3=0) */
 code[ci++]=(uint16_t)((0x1u<<12)|(1u<<8)|COPROC_VM_XFORM_MAT);
 code[ci++]=(uint16_t)((0x1u<<12)|(2u<<8)|32u);
 code[ci++]=(uint16_t)((0x1u<<12)|(3u<<8)|0u);
 code[ci++]=(uint16_t)COPROC_VM_SYS_XFORM;
 /* XFORM_BATCH(r1=1, r2=96) */
 code[ci++]=(uint16_t)((0x1u<<12)|(1u<<8)|COPROC_VM_XFORM_BATCH);
 code[ci++]=(uint16_t)((0x1u<<12)|(2u<<8)|96u);
 code[ci++]=(uint16_t)COPROC_VM_SYS_XFORM;
 /* YIELD so test sets r1..r5 for TRI3D, then SYSCALL + HALT */
 code[ci++]=(uint16_t)COPROC_VM_SYS_YIELD;
 code[ci++]=(uint16_t)COPROC_VM_SYS_XFORM;
 code[ci++]=(uint16_t)COPROC_VM_SYS_HALT;
 uint8_t cload[6+sizeof code];memset(cload,0,sizeof cload);
 cload[0]=4u;cload[1]=0x01u;cload[4]=(uint8_t)(ci*2u);memcpy(cload+6,code,ci*2u);
 cp_cmd(COPROC_CMD_ARENA_LOAD,8,cload,(uint16_t)(6u+ci*2u));pump(5);assert(cp_frames(seqs,8)==1);

 coproc_cmd_vm_config_t vc;memset(&vc,0,sizeof vc);
 vc.code_slot=4u;vc.data_slot=3u;vc.entry_pc=0u;
 cp_cmd(COPROC_CMD_VM_CONFIG,9,&vc,sizeof vc);pump(5);assert(cp_frames(seqs,8)==1);

 coproc_cmd_vm_step_t vs;memset(&vs,0,sizeof vs);vs.fuel_limit=64u;
 cp_cmd(COPROC_CMD_VM_STEP,10,&vs,sizeof vs);pump(5);assert(cp_frames(seqs,8)==1 && seqs[0]==10);
 assert(ucp_ctx->vm.r[1]==0);
 ucp_ctx->vm.r[1]=(int32_t)(COPROC_VM_XFORM_TRI3D|(0x99u<<8));
 ucp_ctx->vm.r[2]=96;ucp_ctx->vm.r[3]=(int32_t)(0u|(1u<<16));ucp_ctx->vm.r[4]=2;ucp_ctx->vm.r[5]=0;
 cp_cmd(COPROC_CMD_VM_STEP,11,&vs,sizeof vs);pump(5);assert(cp_frames(seqs,8)==1 && seqs[0]==11);
 assert(ucp_ctx->vm.r[1]==1); /* 1 triangle drawn */
 unsigned vm_px=0u;
 for(unsigned i=0;i<64u*48u;i++)if(ucp_ctx->fb_pixels[i]==0x99u)vm_px++;
 assert(vm_px>30u);

 cu_uzenet_set_features(CU_UN_FEAT_DEFAULT);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: Phase 11 3D pipeline (CAMERA_3D, HEIGHTFIELD, MESH_BATCH, VM_SYS_XFORM) & modeled ESP8266 cycles");
}
static void session_fixture(void)
{
 cu_uzenet_reset();memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 output_n=control_n=0;stub_close_calls=0;stub_unlink_calls=0;
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;
 es.baud_rate=223722;es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.reset_pin=1;
 entry();
}
static void echo_diagnostic(void)
{
 session_fixture();UnRx rx;
 uint8_t echo[3]={1,0x7e,3};
 request(UN_ECHO,echo,3);
 assert(decode(&rx)==4 && rx.data[0]==UN_ECHO_REPLY && !memcmp(rx.data+1,echo,3));
 uint8_t page=0;request(UN_DIAGNOSTIC,&page,1);
 assert(decode(&rx)==25 && rx.data[0]==UN_DIAGNOSTIC_REPLY);
 assert(ur_get32(rx.data+1)==stub_build_id && rx.data[5]==1 && rx.data[9]==1);
 page=2;request(UN_DIAGNOSTIC,&page,1);
 assert(decode(&rx)==25 && ur_get32(rx.data+21)==es.baud_rate);
 page=7;request(UN_DIAGNOSTIC,&page,1);
 assert(decode(&rx)==25 && ur_get32(rx.data+1)==0x314b5453u); /* "STK1" */
 page=11;request(UN_DIAGNOSTIC,&page,1); /* past the last page: UN_ERROR[page] */
 assert(decode(&rx)==2 && rx.data[0]==UN_ERROR && rx.data[1]==11);
 uint8_t two[2]={0,0};request(UN_DIAGNOSTIC,two,2); /* bad length: generic UN_ERROR */
 assert(decode(&rx)==3 && rx.data[0]==UN_ERROR && rx.data[1]==UN_DIAGNOSTIC && rx.data[2]==1);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: UN_ECHO and UN_DIAGNOSTIC pages/errors match un_diagnostics.inc");
}
static void online_scores(void)
{
 session_fixture();uint8_t out[22];
 es.user_input_mode=ESP_USER_MODE_UNVARNISHED;es.link_state[0]=CU_ESP_LS_OPEN;step(2);
 uint8_t open[9]={USCORE_OPEN,'T','E','S','T','G','A','M','E'};
 assert(ue_scores(open,9,un_ms,out)==1 && out[0]==USCORE_OK);
 uint8_t submit[6]={USCORE_SUBMIT,2,0xd2,0x04,0,0};
 assert(ue_scores(submit,6,un_ms,out)==5 && out[0]==USCORE_PENDING && ur_get32(out+1)==1);
 control_n=0;step(4);
 assert(control_n==USCORE_REQUEST_BYTES && control[0]==USCORE_CONTROL && control[1]==1 && un_capture);
 /* The in-band UNCS result is consumed, never forwarded to the AVR. */
 uint8_t record[18]={'U','N','C','S',13, 1,0,0,0, 0x90,USCORE_OK,2, 0,0,0x04,0xd2, 0,3};
 cu_esp_txl((const char *)record,5);cu_esp_txl((const char *)record+5,13);
 assert(!output_n && !un_session.count);
 uint8_t status=USCORE_STATUS;
 assert(ue_scores(&status,1,un_ms,out)==8 && out[0]==USCORE_OK && out[1]==2 && out[6]==3);
 /* Link down: immediate error, or PENDING while the held link may start. */
 es.link_state[0]=CU_ESP_LS_IDLE;step(2);
 uint8_t wait[6]={USCORE_SUBMIT|USCORE_WAIT,2,1,0,0,0};
 assert(ue_scores(wait,6,un_ms,out)==1 && out[0]==USCORE_ERROR);
 es.uzenet_link_enabled=1;es.translink_state=UNSL_HELD;
 assert(ue_scores(wait,6,un_ms,out)==1 && out[0]==USCORE_PENDING);
 cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_DEFERRED_LINK);
 assert(ue_scores(wait,6,un_ms,out)==1 && out[0]==USCORE_ERROR);
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: online scores open/submit/UNCS tap/link-down replies match un_net.inc");
}
static uint64_t room_now_us(void *u){(void)u;return (uint64_t)un_ms*1000u;}
static int room_rand(void *u,uint8_t *p,size_t n){(void)u;for(size_t i=0;i<n;i++)p[i]=(uint8_t)(i*37u+11u);return 1;}
static void room_send(void *u,const ur_core_addr_t *a,const uint8_t *p,size_t n){(void)u;(void)a;(void)p;(void)n;}
static int port_free(int type,unsigned port)
{
 int fd=socket(AF_INET,type,0);assert(fd>=0);int one=1;
 setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
 struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons((uint16_t)port);
 int ok=bind(fd,(struct sockaddr*)&a,sizeof a)==0 && (type!=SOCK_STREAM || listen(fd,1)==0);
 close(fd);return ok;
}
/* First free block of 16 (one port per slot), starting from this process's own. */
static unsigned test_lan_port(void)
{
 static unsigned base;
 for(unsigned i=0;!base && i<750u;i++){
  unsigned p=20000u+(((unsigned)getpid()+i)%750u)*16u,n=0;
  while(n<16u && port_free(SOCK_DGRAM,p+n) && port_free(SOCK_STREAM,p+n))n++;
  if(n==16u)base=p;
 }
 assert(base);return base;
}
static int open_fake(int type,uint16_t port)
{
 int fd=socket(AF_INET,type,0);assert(fd>=0);int one=1;
 setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
 struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);a.sin_port=htons(port);
 assert(bind(fd,(struct sockaddr*)&a,sizeof a)==0);
 if(type==SOCK_STREAM)assert(listen(fd,2)==0);
 assert(fcntl(fd,F_SETFL,O_NONBLOCK)==0);return fd;
}
static void lan_room(void)
{
 static const uint8_t lo[4]={127,0,0,1};
 uint8_t cfg[19]={'L','A','N','R','O','O','M','1'};cfg[8]=1;cfg[16]=1;cfg[17]=2;cfg[18]=1;
 uint8_t icon=0,meta=0;auint mode,slot,seats,port;
 session_fixture();
 /* 1. JOIN on the router: STA probe finds the host, async TCP ticket. */
 es.state=ESP_AP_CONNECTED;es.user_input_mode=ESP_USER_MODE_UNVARNISHED;es.link_state[0]=CU_ESP_LS_OPEN;
 int udp=open_fake(SOCK_DGRAM,UNROOM_DEFAULT_PORT+7),tcp=open_fake(SOCK_STREAM,UNROOM_DEFAULT_PORT+7);
 assert(cu_uzenet_unroom_set(UNROOM_MODE_JOIN,7)==0);
 cu_uzenet_unroom_query(&mode,&slot,&seats,&port);
 assert(mode==UNROOM_MODE_JOIN && slot==7 && port==UNROOM_DEFAULT_PORT && !ulr_started);
 assert(ue_start(cfg,un_ms)==0 && un_client.state==UC_TICKET && ulr_state==ULR_ST_STA_PROBE);
 assert(!strcmp(ue_lan_status_text(&icon,&meta),"LAN: FINDING\nHOST..."));
 for(unsigned i=0;i<200 && ulr_state==ULR_ST_STA_PROBE;i++){
  uint8_t pkt[64];struct sockaddr_in src;socklen_t sl=sizeof src;
  ssize_t n=recvfrom(udp,pkt,sizeof pkt,0,(struct sockaddr*)&src,&sl);
  if(n>0 && ur_core_lan_match_probe(pkt,(size_t)n,cfg,7)){
   uint8_t bcn[UR_LAN_BEACON_BYTES];ur_core_lan_beacon(cfg,7,lo,UNROOM_DEFAULT_PORT+7,bcn);
   assert(sendto(udp,bcn,sizeof bcn,0,(struct sockaddr*)&src,sl)==(ssize_t)sizeof bcn);
  }
  usleep(1000);step(1);
 }
 assert(ulr_state==ULR_ST_TCP_OPEN && un_client.state==UC_TICKET);
 int peer=-1;uint8_t req[UR_REQUEST];unsigned got=0;
 for(unsigned i=0;i<500 && got<UR_REQUEST;i++){
  if(peer<0){peer=accept(tcp,NULL,NULL);if(peer>=0)assert(fcntl(peer,F_SETFL,O_NONBLOCK)==0);}
  if(peer>=0){ssize_t n=recv(peer,req+got,UR_REQUEST-got,0);if(n>0)got+=(unsigned)n;}
  usleep(1000);step(1);
 }
 assert(got==UR_REQUEST && req[0]==UR_OPEN && un_client.state==UC_TICKET);
 UrRoomCore *room=calloc(1,sizeof *room);assert(room);
 UrRoomCorePlatform pl={NULL,room_now_us,room_rand,room_send};uint8_t tkt[UR_TICKET];
 assert(ur_core_open(room,&pl,req,lo,UNROOM_DEFAULT_PORT+7,tkt)==0);
 assert(send(peer,tkt,sizeof tkt,0)==(ssize_t)sizeof tkt);
 for(unsigned i=0;i<100 && un_client.state==UC_TICKET;i++){usleep(1000);step(1);}
 assert(un_client.state==UC_BINDING && ulr_state==ULR_ST_JOIN_READY);
 assert((es.state&ESP_AP_CONNECTED) && !stub_close_calls); /* same-router join keeps Wi-Fi */
 close(peer);close(tcp);close(udp);free(room);
 un_net_close();assert(cu_uzenet_unroom_set(UNROOM_MODE_OFF,0)==0);
 /* 2. JOIN with no host: 900 ms probe, then leave the router for the SoftAP
  *    (router link dropped), 6 s Wi-Fi join timeout, ticket failure. */
 es.state=ESP_AP_CONNECTED;es.link_state[0]=CU_ESP_LS_OPEN;stub_close_calls=0;
 assert(cu_uzenet_unroom_set(UNROOM_MODE_JOIN,8)==0);
 uint32_t t0=un_ms;assert(ue_start(cfg,un_ms)==0);
 while(ulr_state==ULR_ST_STA_PROBE)step(1);
 assert(ulr_state==ULR_ST_WIFI_JOIN && un_ms-t0>=ULR_STA_PROBE_JOIN && un_ms-t0<ULR_STA_PROBE_JOIN+10);
 assert(!(es.state&ESP_AP_CONNECTED) && stub_close_calls==1 && es.link_state[0]==CU_ESP_LS_IDLE);
 assert(un_client.state==UC_TICKET); /* control-link loss does not fail a LAN ticket */
 t0=un_ms;while(ulr_state==ULR_ST_WIFI_JOIN)step(1);
 assert(ulr_state==ULR_ST_FAILED && un_ms-t0>=ULR_WIFI_JOIN_MS-5);
 step(2);assert(un_client.state==UC_FAILED);
 assert(!strcmp(ue_lan_status_text(&icon,&meta),"LAN: NO HOST\nFOUND"));
 un_net_close();assert(cu_uzenet_unroom_set(UNROOM_MODE_OFF,0)==0);
 assert(es.state&ESP_AP_CONNECTED); /* ulr_stop() rejoins the router */
 /* 3. AUTO on the router with no host: 600 ms probe, then host on STA. */
 assert(cu_uzenet_unroom_set(UNROOM_MODE_AUTO,9)==0);
 t0=un_ms;assert(ue_start(cfg,un_ms)==0 && ulr_state==ULR_ST_STA_PROBE);
 while(ulr_state==ULR_ST_STA_PROBE)step(1);
 assert(ulr_state==ULR_ST_HOST_READY && !ulr_softap_active && un_ms-t0>=ULR_STA_PROBE_AUTO);
 for(unsigned i=0;i<20 && un_client.state==UC_TICKET;i++)step(1);
 assert(un_client.state>=UC_BINDING && un_client.state<=UC_READY);
 assert(un_lan_room_is_host_endpoint(un_client.endpoint)); /* zero-copy local host path */
 cu_uzenet_unroom_query(&mode,&slot,&seats,&port);
 assert(mode==UNROOM_MODE_AUTO && slot==9 && seats==1 && port==UNROOM_DEFAULT_PORT);
 assert((es.state&ESP_AP_CONNECTED) && !strcmp(ue_lan_status_text(&icon,&meta),"LAN HOST\nREADY"));
 un_net_close();assert(cu_uzenet_unroom_set(UNROOM_MODE_OFF,0)==0);
 /* 4. AUTO offline: 450 ms SoftAP scan, then host a SoftAP. */
 es.state=0;
 assert(cu_uzenet_unroom_set(UNROOM_MODE_AUTO,6)==0);
 t0=un_ms;assert(ue_start(cfg,un_ms)==0 && ulr_state==ULR_ST_AP_SCAN);
 while(ulr_state==ULR_ST_AP_SCAN)step(1);
 assert(ulr_state==ULR_ST_HOST_READY && ulr_softap_active && un_ms-t0>=ULR_AP_SCAN_MAX_MS);
 assert(!strcmp(ue_lan_status_text(&icon,&meta),"LAN SOFTAP\nHOST READY"));
 un_net_close();assert(cu_uzenet_unroom_set(UNROOM_MODE_OFF,0)==0);
 /* Feature gate: no LAN room in builds without --lan-room. */
 cu_uzenet_set_features(CU_UN_FEAT_FULL&~CU_UN_FEAT_LAN_ROOM);
 assert(cu_uzenet_unroom_set(UNROOM_MODE_HOST,0)!=0 && !un_lan_room_active());
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: LAN room async STA probe/Wi-Fi join/TCP ticket/promotion phases and router side effects");
}
static void sys_ctl(void)
{
 session_fixture();
 coproc_cmd_sys_ctl_t cmd={0};uint8_t st=0xff,buf[128];uint16_t len=0;
 /* ROOM_CTL set + query (firmware port), only with --lan-room. */
 uint8_t slot=2;cmd.op=COPROC_SYS_ROOM_CTL;cmd.flags=UNROOM_MODE_AUTO;
 ucp_host_sys_ctl(NULL,&cmd,&slot,1,&st,buf,sizeof buf,&len);
 coproc_sys_room_info_t ri;memcpy(&ri,buf,sizeof ri);
 assert(st==COPROC_SYS_ST_OK && len==sizeof ri && ri.mode==UNROOM_MODE_AUTO && ri.slot==2 && ri.port==UNROOM_DEFAULT_PORT);
 cmd.flags=4;ucp_host_sys_ctl(NULL,&cmd,&slot,1,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BAD_ARG);
 cmd.flags=0;ucp_host_sys_ctl(NULL,&cmd,&slot,1,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_OK && buf[0]==0);
 cu_uzenet_set_features(CU_UN_FEAT_STOCK|CU_UN_FEAT_COPROC);
 cmd.flags=0xff;ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_UNSUPPORTED);
 cmd.op=COPROC_SYS_LINK_STATUS;ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_UNSUPPORTED);
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 cmd.op=COPROC_SYS_LAN_START;ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_UNSUPPORTED);
 /* LINK_SAVE limits. */
 uint8_t save[sizeof(coproc_sys_link_save_t)+4];coproc_sys_link_save_t ls={UN_LINK_KIND_SSL,3,0,1,443,7201,0};
 memcpy(save,&ls,sizeof ls);memcpy(save+sizeof ls,"host",4);
 cmd.op=COPROC_SYS_LINK_SAVE;ucp_host_sys_ctl(NULL,&cmd,save,sizeof save,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BAD_ARG);
 ls.keepalive=60;ls.reconnect=6001;memcpy(save,&ls,sizeof ls);
 ucp_host_sys_ctl(NULL,&cmd,save,sizeof save,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BAD_ARG);
 ls.reconnect=0;ls.pki=16;memcpy(save,&ls,sizeof ls);
 ucp_host_sys_ctl(NULL,&cmd,save,sizeof save,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BAD_ARG);
 ls.pki=0;memcpy(save,&ls,sizeof ls);
 ucp_host_sys_ctl(NULL,&cmd,save,sizeof save,&st,buf,sizeof buf,&len);
 assert(st==COPROC_SYS_ST_OK && es.translink_state==UNSL_HELD && es.uzenet_link_reconnect==10);
 /* LINK_START: BUSY in a session; else claim now, start after coproc exit. */
 cmd.op=COPROC_SYS_LINK_START;stub_unlink_calls=0;
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BUSY);
 request(UN_EXIT,NULL,0);assert(!un_session.active);
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);
 assert(st==COPROC_SYS_ST_OK && es.translink_state==UNSL_STARTING && !stub_unlink_calls);
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BUSY);
 /* at_trans_client_init prints the passthrough prompt once, before CONNECT. */
 drain();output_n=0;step(2);assert(stub_unlink_calls==1 && es.translink_state==UNSL_STARTED);
 assert(output_n==3 && !memcmp(output,"\r\n>",3));
 step(20);assert(stub_unlink_calls==1 && output_n==3);
 /* A start that fails returns the link to HELD and prints nothing. */
 es.translink_state=UNSL_HELD;stub_unlink_fail=1;stub_unlink_calls=0;drain();output_n=0;
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);
 assert(st==COPROC_SYS_ST_OK && es.translink_state==UNSL_STARTING && !output_n);
 step(20);assert(stub_unlink_calls==1 && es.translink_state==UNSL_HELD && !output_n);
 /* An ESP reset before the start runs drops the request, also silently. */
 stub_unlink_fail=0;stub_unlink_calls=0;
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_OK);
 un_net_host_reset();step(20);
 assert(!stub_unlink_calls && es.translink_state==UNSL_HELD && !output_n);
 /* NET_BUF_CTL: query, profiles, clamps, bad profile, defaults after a restart. */
 coproc_sys_net_buf_t nb;uint8_t wnd[4]={0x10,0x27,0x88,0x13}; /* 10000 B, 5000 ms */
 cmd.op=COPROC_SYS_NET_BUF_CTL;cmd.flags=0xff;
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);memcpy(&nb,buf,sizeof nb);
 assert(st==COPROC_SYS_ST_OK && len==sizeof nb && nb.profile==COPROC_NET_BUF_DEFAULT && nb.tcp_wnd==4320 && nb.ota_timeout_ms==20000);
 cmd.flags=COPROC_NET_BUF_FAST_DL;ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);
 memcpy(&nb,buf,sizeof nb);assert(st==COPROC_SYS_ST_OK && nb.tcp_wnd==7200 && nb.ota_timeout_ms==20000);
 cmd.flags=COPROC_NET_BUF_CUSTOM;ucp_host_sys_ctl(NULL,&cmd,wnd,4,&st,buf,sizeof buf,&len);
 memcpy(&nb,buf,sizeof nb);assert(st==COPROC_SYS_ST_OK && nb.tcp_wnd==8640 && nb.ota_timeout_ms==5000);
 cmd.flags=COPROC_NET_BUF_CUSTOM+1;ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);assert(st==COPROC_SYS_ST_BAD_ARG);
 cu_uzenet_esp_boot(CU_UN_BOOT_EXT);cmd.flags=0xff;
 ucp_host_sys_ctl(NULL,&cmd,NULL,0,&st,buf,sizeof buf,&len);
 memcpy(&nb,buf,sizeof nb);assert(nb.profile==COPROC_NET_BUF_DEFAULT && nb.tcp_wnd==4320 && nb.ota_timeout_ms==20000);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: SYS_CTL NET_BUF_CTL and ROOM_CTL/LINK_* gating, limits and deferred LINK_START match un_sys_ctl.inc");
}
/* Stock CONFIG_UN_BOOT_STREAM byte filtering and the BL6 probe at 9600. */
static void boot_fixture(auint features)
{
 cu_uzenet_reset();memset(&es,0,sizeof es);memset(&cpu,0,sizeof cpu);
 output_n=control_n=replayed_n=0;
 es.serial_route=CU_ESP_SERIAL_ESP_MODULE;es.emulation_model=1;
 es.baud_rate=9600;es.at_firmware_profile=CU_ESP_AT_FW_UZENET;es.reset_pin=1;
 cpu.iors[CU_IO_DDRA]=0;
 cu_uzenet_set_features(features);
 pump(5);
}
static void avr(uint8_t b,boole consumed){assert(cu_uzenet_uart_write(b,cpu.cycle)==consumed);}
static void boot_stream_filter(void)
{
 boot_fixture(CU_UN_FEAT_STOCK);
 avr('A',FALSE);                      /* ordinary AT bytes pass */
 avr(0x1d,TRUE);assert(un_boot_mode==UNB_OFF && !replayed_n);
 avr(0x1e,TRUE);assert(un_boot_mode==UNB_BROWSER);
 pump(5);assert(output_n==4 && !memcmp(output,"UNFS",4));output_n=0;
 avr('A',TRUE);avr('+',TRUE);pump(5);  /* browser mode swallows everything else */
 assert(!replayed_n && !output_n);
 {
  static const uint8_t q[6]={0x1f,3,0xde,0xad,0xbe,0xef};
  for(unsigned i=0;i<6;i++)avr(q[i],TRUE);
  pump(5);                            /* offline: '=' row reply, no tiles */
  static const uint8_t want[11]={'=',3,0xde,0xad,0xbe,0xef,0,0,0,0,0};
  assert(output_n==11 && !memcmp(output,want,11));output_n=0;
 }
 avr(0x1d,TRUE);assert(un_boot_mode==UNB_OFF);
 avr('A',FALSE);
 /* A truncated 1f query is abandoned after 100 ms: 1d then releases. */
 avr(0x1f,TRUE);avr(1,TRUE);avr(2,TRUE);assert(un_boot_skip==3);
 pump(150);avr(0x1d,TRUE);assert(un_boot_mode==UNB_OFF && !un_boot_skip);
 /* Within 100 ms the same 1d is still query data. */
 avr(0x1f,TRUE);avr(1,TRUE);pump(50);avr(0x1d,TRUE);assert(un_boot_mode==UNB_BROWSER && un_boot_skip==3);
 pump(150);avr(0x1d,TRUE);assert(un_boot_mode==UNB_OFF);output_n=0;
 /* Only at 9600 baud, and only in firmware built with the boot stream. */
 es.baud_rate=115200;avr(0x1e,FALSE);avr(0x1d,FALSE);es.baud_rate=9600;
 boot_fixture(CU_UN_FEAT_RELAY);avr(0x1e,FALSE);avr(0x1f,FALSE);avr(0x1d,FALSE);
 assert(un_boot_mode==UNB_OFF && !output_n);
 /* Transparent: '1e' probes the server with 'L'; UNFS ESC starts the greeting. */
 boot_fixture(CU_UN_FEAT_STOCK);
 es.user_input_mode=ESP_USER_MODE_UNVARNISHED;es.link_state[0]=CU_ESP_LS_OPEN;
 cu_esp_txl("hi",2);assert(output_n==2 && !memcmp(output,"hi",2));output_n=0;drain();
 avr(0x1e,TRUE);pump(5);
 assert(replayed_n==1 && replayed[0]=='L' && output_n==4);output_n=replayed_n=0;
 cu_esp_txl("UNFS\x1b",5);pump(2);
 assert(un_boot_mode==UNB_GREETING && output_n==5 && !memcmp(output,"UNFS\x1b",5));output_n=0;
 {
  uint16_t crc=un_boot_crc(0x42);
  avr(6,TRUE);avr(0x42,TRUE);avr((uint8_t)crc,TRUE);avr((uint8_t)(crc>>8),TRUE);
  assert(un_boot_mode==UNB_SWITCH);pump(5);
  assert(un_boot_mode==UNB_ACTIVE && es.baud_rate==3579545u);
  assert(output_n==1 && output[0]==UN_BOOT_GO);output_n=0;
  assert(replayed_n==4 && replayed[0]==6 && replayed[1]==0x42);replayed_n=0;
 }
 /* Server frame bytes wait for the AVR grant (0x11 per portion). */
 cu_esp_txl("\x01\x00R",3);pump(2);assert(!output_n);
 avr(UN_BOOT_GO,TRUE);pump(2);assert(output_n==3 && !memcmp(output,"\x01\x00R",3));output_n=0;
 /* A protocol violation fails the stream, NAKs upstream and restores 9600. */
 avr('Z',TRUE);pump(5);
 assert(un_boot_mode==UNB_FAILED && es.baud_rate==9600u && replayed_n==1 && replayed[0]==0x15);
 es.user_input_mode=ESP_USER_MODE_AT;es.link_state[0]=0;pump(5);
 assert(un_boot_mode==UNB_OFF);
 puts("PASS: boot stream 9600 1d/1e/1f filtering, browser replies, 100 ms query gap, UNFS ESC greeting/grants/failure");
}
static void boot6_probe_replay(void)
{
 static const uint8_t esc=0x1b;
 boot_fixture(CU_UN_FEAT_FULL);
 avr(esc,TRUE);avr('B',TRUE);avr('L',TRUE);assert(!replayed_n);
 avr('X',FALSE);                      /* mismatch: prefix replayed first, X follows */
 assert(replayed_n==3 && replayed[0]==esc && replayed[1]=='B' && replayed[2]=='L');replayed_n=0;
 /* The replayed prefix and the mismatching byte pass the boot-stream filter. */
 avr(esc,TRUE);avr(0x1e,TRUE);
 assert(replayed_n==1 && replayed[0]==esc && un_boot_mode==UNB_BROWSER);replayed_n=0;
 avr(0x1d,TRUE);assert(un_boot_mode==UNB_OFF);
 /* ESC ESC B L 6: the first ESC is returned, the second starts the probe. */
 avr(esc,TRUE);avr(esc,TRUE);assert(replayed_n==1 && replayed[0]==esc);replayed_n=0;
 avr('B',TRUE);avr('L',TRUE);assert(!cu_uzenet_boot6_active());
 /* SYS_CTL: RAM boot target consumed at the next BL6 init. */
 {
  uint8_t st=0xff,buf[64];uint16_t n=0;
  assert(cu_boot6_sys_ctl(COPROC_SYS_BL6_SET_BOOT,0,(const uint8_t *)"@u:/demo.uze",12,&st,buf,sizeof buf,&n) && st==COPROC_SYS_ST_OK);
  assert(!strcmp(boot6_ram_boot,"@U:/DEMO.UZE"));
 }
 avr('6',TRUE);assert(cu_uzenet_boot6_active() && !boot6_ram_boot[0]);
 /* No 1B 'U' 'N' <cfg> reply: release after 1.8 s and restore 9600. */
 pump(1700);assert(cu_uzenet_boot6_active());
 pump(200);assert(!cu_uzenet_boot6_active() && !boot6_ctx && es.baud_rate==9600u);
 /* Past INIT the limit is 15 s without RX. */
 avr(esc,TRUE);avr('B',TRUE);avr('L',TRUE);avr('6',TRUE);assert(cu_uzenet_boot6_active());
 boot6_ctx->phase=BL6_PHASE_UI;es.baud_rate=99431u;
 pump(14000);assert(cu_uzenet_boot6_active());
 pump(1100);assert(!boot6_ctx && es.baud_rate==9600u);
 /* un_boot6_io_set_baud: switch 2 ms after TX drains above 19200 baud, 3 ms
  * at or below it (un_boot6_delay_us). */
 es.baud_rate=99431u;boot6_pending_baud=9600u;drain();
 step(1);assert(boot6_baud_settling && es.baud_rate==99431u);
 step(1);assert(es.baud_rate==99431u);
 step(1);assert(es.baud_rate==9600u && !boot6_baud_settling && !boot6_pending_baud);
 boot6_pending_baud=99431u;
 step(3);assert(es.baud_rate==9600u);
 step(1);assert(es.baud_rate==99431u);
 es.baud_rate=9600u;
 /* BL6 off in the firmware build: ESC goes straight to AT. */
 boot_fixture(CU_UN_FEAT_STOCK);avr(esc,FALSE);avr('B',FALSE);
 /* SYS_CTL return handoff: flags=0 RAM-only, flags=1 sticky prefs, 8.3 names only. */
 boot_fixture(CU_UN_FEAT_FULL);
 {
  uint8_t st=0xff,buf[64];uint16_t n=0;coproc_sys_bl6_info_t bi;
  assert(cu_boot6_sys_ctl(COPROC_SYS_BL6_SET_RETURN,0,(const uint8_t *)"game.uze",8,&st,buf,sizeof buf,&n) && st==COPROC_SYS_ST_OK);
  assert(cu_boot6_sys_ctl(COPROC_SYS_BL6_GET,0,NULL,0,&st,buf,sizeof buf,&n) && n==sizeof bi);
  memcpy(&bi,buf,sizeof bi);assert(!strcmp(bi.return_rom,"GAME.UZE") && !bi.return_sticky);
  assert(!cu_boot6_sys_ctl(COPROC_SYS_BL6_SET_RETURN,1,(const uint8_t *)"bad name",8,&st,buf,sizeof buf,&n) && st==COPROC_SYS_ST_BAD_ARG);
  assert(cu_boot6_sys_ctl(COPROC_SYS_BL6_SET_RETURN,1,(const uint8_t *)"menu.uze",8,&st,buf,sizeof buf,&n));
  assert(cu_boot6_sys_ctl(COPROC_SYS_BL6_GET,0,NULL,0,&st,buf,sizeof buf,&n));
  memcpy(&bi,buf,sizeof bi);assert(!strcmp(bi.return_rom,"MENU.UZE") && bi.return_sticky && !boot6_ram_return[0]);
  assert(!cu_boot6_sys_ctl(COPROC_SYS_BL6_SET_THEME,0,buf,2,&st,buf,sizeof buf,&n) && st==COPROC_SYS_ST_BAD_ARG);
 }
 puts("PASS: BL6 probe prefix replay, RAM boot/return handoffs, sticky return prefs, 1.8 s/15 s idle release");
}
static void step_us(unsigned us){cpu.cycle+=cu_uzenet_us_to_cycles(us);cu_uzenet_tick(cpu.cycle);}
/* firmware un_boot6_io_tx with the PA7 gate, and un_boot6_sys_action. */
static void boot6_pa7_pacing(void)
{
 boot_fixture(CU_UN_FEAT_FULL);
 avr(0x1b,TRUE);avr('B',TRUE);avr('L',TRUE);avr('6',TRUE);assert(boot6_ctx);
 pump(5);assert(!boot6_tx_q_len);output_n=0;
 boot6_ctx->phase=BL6_PHASE_UI;boot6_ctx->avr_flags=BL6_FLAG_FAST_SD;
 boot6_ctx->ui_ctrl[BL6_CTRL_VIDEO_FLAGS]=0;
 cu_boot6_io_set_pa7_gate(NULL,true);boot6_need_pace_gap=false;
 cpu.iors[CU_IO_DDRA]=0x80;cpu.iors[CU_IO_PORTA]=0;          /* PA7 LOW: ready */
 cu_boot6_io_tx(NULL,(const uint8_t *)"abcdef",6);
 step_us(100);assert(!output_n);                               /* turnaround */
 step_us(100);assert(output_n==1 && cu_uzenet_coproc_fast_tick());
 step_us(100);assert(output_n==1);                             /* TX FIFO not empty */
 drain();step_us(1);step_us(14);assert(output_n==1);           /* 16 us/byte with FAST_SD */
 step_us(3);assert(output_n==2);
 cpu.iors[CU_IO_DDRA]=0;drain();for(int i=0;i<10;i++)step_us(1000);
 assert(output_n==2);                                          /* PA7 HIGH: held */
 cpu.iors[CU_IO_DDRA]=0x80;step_us(1);assert(output_n==3);     /* a pause drops the gap */
 boot6_ctx->avr_flags=0;drain();step_us(1);step_us(100);assert(output_n==3);
 step_us(12);assert(output_n==4);                              /* 110 us/byte legacy */
 cpu.iors[CU_IO_DDRA]=0;drain();step_us(1);
 for(int i=0;i<39;i++)step_us(1000);
 assert(output_n==4);
 step_us(1500);step_us(200);assert(output_n==5);               /* 40 ms cap per byte */
 cpu.iors[CU_IO_DDRA]=0x80;drain();step_us(1);assert(output_n==6 && !boot6_tx_q_len);
 assert(!memcmp(output,"abcdef",6));

 char msg[48];
 assert(!cu_boot6_io_run_sys_action(NULL,BL6_SYS_ACT_WIFI_JOIN,"",NULL,msg,sizeof msg) && !strcmp(msg,"SSID REQUIRED"));
 unsigned joins=stub_join_calls;
 assert(cu_boot6_io_run_sys_action(NULL,BL6_SYS_ACT_WIFI_JOIN,"net","pw",msg,sizeof msg) && !strcmp(msg,"JOINING net..."));
 assert(stub_join_calls==joins+1 && !strcmp((char *)es.wifi_name,"net") && !strcmp((char *)es.wifi_pass,"pw"));
 assert(cu_boot6_io_run_sys_action(NULL,BL6_SYS_ACT_CRASH_CLEAR,NULL,NULL,msg,sizeof msg));
 static const char *const rooms[]={"LAN ROOM: AUTO","LAN ROOM: HOST","LAN ROOM: JOIN","LAN ROOM: OFF"};
 for(int i=0;i<4;i++)assert(cu_boot6_io_run_sys_action(NULL,BL6_SYS_ACT_ROOM_TOGGLE,NULL,NULL,msg,sizeof msg) && !strcmp(msg,rooms[i]));
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: BL6 PA7-gated 16/110 us byte pacing, pause/40 ms cap, Settings actions run SYS_CTL");
}
/* firmware un_boot6_service: END_FRAME after 250 ms of silence in the menu */
static void boot6_nudge(void)
{
 auint model=es.emulation_model;es.emulation_model=1u;
 boot_fixture(CU_UN_FEAT_FULL);
 avr(0x1b,TRUE);avr('B',TRUE);avr('L',TRUE);avr('6',TRUE);assert(boot6_ctx);
 boot6_pending_baud=0;boot6_tx_q_len=0;boot6_ctx->phase=BL6_PHASE_UI;boot6_ctx->state=BL6_STATE_WAIT_TICK;boot6_ctx->rx_len=2u;
 drain();output_n=0;
 pump(200);assert(!output_n && !boot6_nudge_cnt && boot6_ctx->rx_len==2u);
 pump(80);assert(boot6_nudge_cnt==1 && !boot6_ctx->rx_len);
 pump(190);assert(boot6_nudge_cnt==1);pump(60);assert(boot6_nudge_cnt==2);
 boot6_ctx->state=BL6_STATE_RELEASED;pump(600);assert(boot6_nudge_cnt==2);
 cu_uzenet_reset();drain();output_n=0;es.emulation_model=model;
 puts("PASS: BL6 menu nudge after 250 ms of silence, only while waiting for a TICK");
}
/* firmware un_worker: UART RX notifications wake the worker at once, so a
 * coprocessor session does not wait for the next 1 ms service tick. */
static void coproc_rx_wake(void)
{
 static uint8_t f[COPROC_MAX_FRAME_BYTES];
 session_fixture();
 unsigned n=cp_ping(1,NULL,f);cp_write(f,n);pump(5);assert(un_session.active && ucp_ctx);
 un_service_at=un_ms;
 n=cp_ping(2,NULL,f);cp_write(f,n);
 step_us(20);assert(un_service_at==un_ms && !un_rx_count);
 cu_uzenet_reset();drain();output_n=0;
 puts("PASS: PA7 coprocessor session reads UART RX without waiting for the 1 ms tick");
}
#ifndef _WIN32
/* LAN Dev Push (:6060 in firmware) on a host loopback socket. */
static int lan_client(const char *req)
{
 int fd=socket(AF_INET,SOCK_STREAM,0);assert(fd>=0);
 struct sockaddr_in a;memset(&a,0,sizeof a);a.sin_family=AF_INET;
 a.sin_port=htons(cu_boot6_lan_port());a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
 assert(!connect(fd,(struct sockaddr *)&a,sizeof a));
 assert(send(fd,req,strlen(req),0)==(ssize_t)strlen(req));
 return fd;
}
static unsigned lan_reply(int fd,char *buf,unsigned cap)
{
 unsigned n=0;int r;
 while(n+1<cap && (r=(int)recv(fd,buf+n,cap-1-n,0))>0)n+=(unsigned)r;
 buf[n]=0;close(fd);return n;
}
static void boot6_lan_push(void)
{
 char port[16],buf[1024];UnBoot6LanReq req;
 snprintf(port,sizeof port,"%u",(unsigned)(20000u+(unsigned)getpid()%20000u));
 setenv("CUZEBOX_BL6_LAN_PORT",port,1);
 boot_fixture(CU_UN_FEAT_FULL);
 avr(0x1b,TRUE);avr('B',TRUE);avr('L',TRUE);avr('6',TRUE);assert(boot6_ctx);
 assert(!cu_boot6_lan_poll(NULL,&req));       /* LAN Push is opt-in */
 boot6_ctx->lan_push=1u;
 assert(!cu_boot6_lan_poll(NULL,&req));       /* listening, nobody connected */
 int fd=lan_client("GET /s HTTP/1.1\r\n\r\n");
 assert(!cu_boot6_lan_poll(NULL,&req));lan_reply(fd,buf,sizeof buf);
 assert(strstr(buf,"200 OK") && strstr(buf,"\"ok\":1") && strstr(buf,"\"ip\":\"127.0.0.1\""));
 assert(strstr(buf,"\"cat\":0,\"ts\":0,\"wnd\":") && strstr(buf,"\"sp\":0,\"sph\":0,\"spm\":0,\"bj\":") && strstr(buf,"\"ndg\":0,\"dbg\":"));
 fd=lan_client("GET /nope HTTP/1.1\r\n\r\n");
 assert(!cu_boot6_lan_poll(NULL,&req));lan_reply(fd,buf,sizeof buf);assert(strstr(buf,"404"));
 fd=lan_client("POST /p HTTP/1.1\r\n\r\n");
 assert(!cu_boot6_lan_poll(NULL,&req));lan_reply(fd,buf,sizeof buf);assert(strstr(buf,"400") && strstr(buf,"no len"));
 fd=lan_client("POST /sd?f=bad*name HTTP/1.1\r\nContent-Length: 4\r\n\r\n");
 assert(!cu_boot6_lan_poll(NULL,&req));lan_reply(fd,buf,sizeof buf);assert(strstr(buf,"bad name"));
 {
  char big[700];memset(big,'a',sizeof big);memcpy(big,"GET /s?",7);big[sizeof big-1]=0;
  fd=lan_client(big);                          /* no CRLFCRLF within 511 bytes */
  assert(!cu_boot6_lan_poll(NULL,&req));lan_reply(fd,buf,sizeof buf);assert(strstr(buf,"400"));
 }
 fd=lan_client("POST /p?f=game.uze&boot=0 HTTP/1.1\r\nContent-Length: 6\r\nC: 1a2b3c4d\r\nT: Demo\r\n\r\nABCDEF");
 assert(cu_boot6_lan_poll(NULL,&req));
 assert(req.size==6 && req.crc32==0x1a2b3c4du && req.no_boot && !strcmp(req.save_name,"GAME.UZE") && !strcmp(req.title,"Demo"));
 uint8_t body[6];assert(cu_boot6_lan_read(NULL,0,body,6)==6 && !memcmp(body,"ABCDEF",6));
 cu_boot6_lan_finish(NULL,true,3,1,NULL);lan_reply(fd,buf,sizeof buf);
 assert(strstr(buf,"200 OK") && strstr(buf,"\"w\":3,\"u\":1"));
 /* a sender which stops short: the reason is on the status line and in /log */
 fd=lan_client("POST /p?f=game.uze HTTP/1.1\r\nContent-Length: 6\r\n\r\nAB");
 assert(cu_boot6_lan_poll(NULL,&req));shutdown(fd,SHUT_WR);
 assert(cu_boot6_lan_read(NULL,0,body,6)==-1 && !strncmp(boot6_ctx->status_msg,"DL LANRX 0 H=",13));
 cu_boot6_lan_finish(NULL,false,0,0,"read");lan_reply(fd,buf,sizeof buf);
 fd=lan_client("GET /log HTTP/1.1\r\n\r\n");
 assert(!cu_boot6_lan_poll(NULL,&req));lan_reply(fd,buf,sizeof buf);assert(strstr(buf,"DL LANRX 0 H="));
 cu_uzenet_reset();unsetenv("CUZEBOX_BL6_LAN_PORT");
 puts("PASS: BL6 LAN push /s, 404, no-len, 8.3 name, 511-byte header cap, POST /p headers/body/finish");
}
#endif
/* Coprocessor service hooks against the firmware (un_coproc.inc flash/
 * clock/perf/vm_net, un_diagnostics.inc pages, un_sys_ctl.inc ops). */
static void svc_boot(unsigned reason){cu_uzenet_reset();cu_uzenet_esp_boot(reason);}
static coproc_rsp_clock_t svc_clock(uint8_t flags,int16_t tz)
{
 coproc_cmd_clock_t c;memset(&c,0,sizeof c);c.flags=flags;c.tz_min=tz;
 coproc_rsp_clock_t r;assert(ucp_host_clock_io(NULL,&c,&r)==0);return r;
}
static coproc_rsp_perf_t svc_perf(uint8_t reset)
{
 coproc_rsp_perf_t p;memset(&p,0,sizeof p);ucp_host_perf(NULL,&p,reset);return p;
}
static uint32_t svc_page(uint8_t page,unsigned word)
{
 uint8_t out[24],total=0;assert(ucp_host_diag_page(NULL,page,out,&total)==0 && total==11);
 return ur_get32(out+4*word);
}
static uint8_t svc_sys(uint8_t op,uint8_t flags,const void *data,uint16_t n,void *out,uint16_t *len)
{
 coproc_cmd_sys_ctl_t cmd={0};uint8_t st=0xee,buf[128];uint16_t l=0;
 cmd.op=op;cmd.flags=flags;
 ucp_host_sys_ctl(NULL,&cmd,(const uint8_t*)data,n,&st,buf,sizeof buf,&l);
 if(out)memcpy(out,buf,l);
 if(len)*len=l;
 return st;
}
static void svc_wifi(int ip)
{
 es.wifi_mode=ESP_WIFI_MODE_STATION;es.join_delay_timer=es.ip_delay_timer=0;
 if(ip){es.state|=ESP_AP_CONNECTED;strcpy((char*)es.station_ip,"192.168.4.2");strcpy((char*)es.station_gateway,"192.168.4.1");}
 else es.state&=~(uint32)ESP_AP_CONNECTED;
}
#ifndef _WIN32
/* One-shot loopback HTTP server: a child answers each connection with the
 * next canned response, then exits. */
static pid_t http_pid;
static unsigned http_port;
static void http_serve(const char *const *responses,unsigned count)
{
 int srv=socket(AF_INET,SOCK_STREAM,0);assert(srv>=0);
 int one=1;setsockopt(srv,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
 struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
 assert(bind(srv,(struct sockaddr*)&a,sizeof a)==0 && listen(srv,4)==0);
 socklen_t sl=sizeof a;assert(getsockname(srv,(struct sockaddr*)&a,&sl)==0);
 http_port=ntohs(a.sin_port);
 fflush(NULL);
 http_pid=fork();assert(http_pid>=0);
 if(http_pid==0){
  for(unsigned i=0;i<count;i++){
   int c=accept(srv,NULL,NULL);if(c<0)_exit(1);
   char req[512];unsigned got=0;
   while(got<sizeof req-1){ssize_t r=recv(c,req+got,sizeof req-1-got,0);if(r<=0)break;got+=(unsigned)r;req[got]=0;if(strstr(req,"\r\n\r\n"))break;}
   /* the exact firmware request line set */
   if(!strstr(req,"HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n"))_exit(2);
   (void)!send(c,responses[i],strlen(responses[i]),MSG_NOSIGNAL);
   close(c);
  }
  _exit(0);
 }
 close(srv);
}
static int http_done(void){int status=0;waitpid(http_pid,&status,0);return WIFEXITED(status)?WEXITSTATUS(status):-1;}
static coproc_rsp_net_fetch_t svc_fetch(const char *url,uint32_t max,uint32_t expected)
{
 coproc_cmd_net_fetch_t c;memset(&c,0,sizeof c);c.op=COPROC_NFETCH_OP_START;c.expected_len=expected;
 coproc_rsp_net_fetch_t r;memset(&r,0,sizeof r);
 (void)ucp_host_net_fetch(NULL,&c,url,0x10000u,max,&r);return r;
}
#endif
static void coproc_services(void)
{
 session_fixture();request(UN_EXIT,NULL,0);assert(!un_session.active);
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
#ifdef ENABLE_ESP_ROM
 remove("svc-rom.cfg.esp-flash.bin");cu_esp_rom_set_path("svc-rom.cfg");assert(cu_esp_rom_reset(0)==0);
#endif
 remove("svc-nvs.bin");ucp_nvs_mem_valid=false; /* earlier cases may have cached UTC */
 setenv("CUZEBOX_UZENET_NVS_PATH","svc-nvs.bin",1);
 /* ---- flash: chip size, region, NOR program, sector erase, read cache ---- */
 coproc_rsp_flash_info_t fi;coproc_rsp_fw_info_t fw;uint8_t b[600];
 setenv("CUZEBOX_ESP_FLASH_MB","1",1);svc_boot(CU_UN_BOOT_EXT);
 assert(ucp_host_flash_info(NULL,&fi)!=0 && ucp_host_flash_read(NULL,0,b,4)!=0 && ucp_host_flash_write(NULL,0,b,4)!=0);
 assert(ucp_host_fw_info(NULL,&fw)==0 && fw.flash_bytes==1u<<20 && !fw.ota_capable);
 setenv("CUZEBOX_ESP_FLASH_MB","2",1);svc_boot(CU_UN_BOOT_EXT);
 assert(ucp_host_flash_info(NULL,&fi)!=0 && ucp_host_fw_info(NULL,&fw)==0 && fw.flash_bytes==2u<<20 && fw.ota_capable);
 unsetenv("CUZEBOX_ESP_FLASH_MB");svc_boot(CU_UN_BOOT_EXT);
 assert(ucp_host_flash_info(NULL,&fi)==0 && fi.total_bytes==1984u*1024u && fi.page_size==4096 && fi.writable);
 assert(ucp_host_fw_info(NULL,&fw)==0 && fw.flash_bytes==4u<<20 && fw.ota_capable);
 assert(ucp_host_flash_read(NULL,fi.total_bytes-4,b,4)==0 && ucp_host_flash_read(NULL,fi.total_bytes-4,b,5)!=0);
 memset(b,0xF0,8);assert(ucp_host_flash_write(NULL,0,b,8)==0);  /* sector 0 starts here: erased */
 memset(b,0x0F,8);assert(ucp_host_flash_write(NULL,4,b,8)==0);  /* no boundary inside: NOR AND */
 assert(ucp_host_flash_read(NULL,0,b,12)==0 && b[0]==0xF0 && b[3]==0xF0 && b[4]==0 && b[7]==0 && b[8]==0x0F && b[11]==0x0F);
 memset(b,0x11,8);assert(ucp_host_flash_write(NULL,4092,b,8)==0); /* erases sector 1 only */
 assert(ucp_host_flash_read(NULL,0,b,1)==0 && b[0]==0xF0);
 (void)svc_perf(1);
 assert(ucp_host_flash_read(NULL,8192,b,16)==0 && b[0]==0xFF);
 coproc_rsp_perf_t pf=svc_perf(0);assert(pf.flash_misses==1 && pf.flash_hits==0);
 assert(ucp_host_flash_read(NULL,8200,b,300)==0);                  /* blocks 32 (hit) + 33 (miss) */
 pf=svc_perf(0);assert(pf.flash_misses==2 && pf.flash_hits==1);
 for(unsigned k=0;k<4;k++)assert(ucp_host_flash_read(NULL,(40u+k)*256u,b,1)==0); /* evicts 32, 33 */
 assert(ucp_host_flash_read(NULL,8192,b,1)==0);
 pf=svc_perf(0);assert(pf.flash_misses==7 && pf.flash_hits==1);
 assert(ucp_host_flash_write(NULL,20000,b,1)==0);                  /* write drops the cache */
 assert(ucp_host_flash_read(NULL,8192,b,1)==0);
 pf=svc_perf(1);assert(pf.flash_misses==8 && pf.flash_hits==1 && pf.uart_rx_hwm==0 && pf.uart_rx_ovf==0);
 pf=svc_perf(0);assert(pf.flash_misses==0 && pf.flash_hits==0);
 /* ---- us: monotonic emulated microseconds ---- */
 step(1);uint32_t u0=ucp_host_us(NULL);step(5);uint32_t u1=ucp_host_us(NULL);
 if(!(u1-u0>=4900u && u1-u0<=5200u))fprintf(stderr,"us %u %u ms=%u\n",u0,u1,un_ms);
 assert(u1-u0>=4900u && u1-u0<=5200u && ucp_host_us(NULL)>=u1);
 /* ---- clock: unsynced without an address, tz clamp + NVS, live poll, cache ---- */
 svc_wifi(0);
 coproc_rsp_clock_t ck=svc_clock(0,0);
 assert(ck.unix_utc==0 && ck.flags==0 && ck.tz_min==0 && ck.uptime_min==0 && ck.hour==0);
 ck=svc_clock(COPROC_CLK_FLAG_SET_TZ,900);assert(ck.tz_min==840);
 ck=svc_clock(COPROC_CLK_FLAG_SET_TZ,-1000);assert(ck.tz_min==-720);
 ck=svc_clock(COPROC_CLK_FLAG_SET_TZ,60);assert(ck.tz_min==60);
 svc_boot(CU_UN_BOOT_EXT);ck=svc_clock(0,0);assert(ck.tz_min==60 && !ck.unix_utc);
 uint8_t wi_raw[128];uint16_t wl=0;coproc_sys_wifi_info_t wi;
 assert(svc_sys(COPROC_SYS_WIFI_INFO,0,NULL,0,wi_raw,&wl)==COPROC_SYS_ST_OK && wl==sizeof wi);
 memcpy(&wi,wi_raw,sizeof wi);assert(!wi.connected && !wi.ip4 && !wi.ntp_synced && !wi.rssi && !wi.channel);
 svc_wifi(1);
 ck=svc_clock(0,0);assert(!ck.unix_utc);                         /* request in flight */
 step(40);uint32_t now=(uint32_t)time(NULL);
 ck=svc_clock(0,0);
 assert(ck.flags==COPROC_CLK_FLAG_SYNCED && ck.unix_utc+2u>=now && ck.unix_utc<=now+2u);
 assert(ck.hour==(uint8_t)(((ck.unix_utc+3600u)%86400u)/3600u));
 step(2000);coproc_rsp_clock_t ck2=svc_clock(0,0);assert(ck2.unix_utc-ck.unix_utc>=1u && ck2.unix_utc-ck.unix_utc<=3u);
 assert(svc_sys(COPROC_SYS_WIFI_INFO,0,NULL,0,wi_raw,&wl)==COPROC_SYS_ST_OK);
 memcpy(&wi,wi_raw,sizeof wi);assert(wi.connected && wi.ntp_synced && wi.ip4==htonl(0xC0A80402u) && wi.gw4==htonl(0xC0A80401u));
 svc_wifi(0);svc_boot(CU_UN_BOOT_EXT);                           /* NVS ntp_utc cache */
 ck=svc_clock(0,0);assert(ck.flags==COPROC_CLK_FLAG_SYNCED && ck.unix_utc+3u>=now && ck.tz_min==60);
 /* without CONFIG_UN_RELAY: no NTP and no NVS tz */
 cu_uzenet_set_features(CU_UN_FEAT_COPROC);svc_boot(CU_UN_BOOT_EXT);
 ck=svc_clock(0,0);assert(!ck.unix_utc && ck.tz_min==0);
 cu_uzenet_set_features(CU_UN_FEAT_FULL);remove("svc-nvs.bin");
 unsetenv("CUZEBOX_UZENET_NVS_PATH");setenv("CUZEBOX_UZENET_NVS_PATH","",1);
 /* ---- diagnostics: boot record, Wi-Fi counters, page 7 ---- */
 svc_boot(CU_UN_BOOT_EXT);
 uint32_t boots=svc_page(0,2);assert(svc_page(0,1)==CU_UN_BOOT_EXT && boots>=2);
 svc_boot(CU_UN_BOOT_SW);assert(svc_page(0,1)==CU_UN_BOOT_SW && svc_page(0,2)==boots+1 && svc_page(0,4)==stub_build_id);
 cu_uzenet_wifi_event(CU_UN_WIFI_EV_CONNECTED,0);cu_uzenet_wifi_event(CU_UN_WIFI_EV_DISCONNECTED,201);
 cu_uzenet_wifi_event(CU_UN_WIFI_EV_CONNECTED,0);
 svc_wifi(0);
 assert(svc_page(3,2)==2 && svc_page(3,1)==1 && svc_page(3,3)==201 && svc_page(3,5)<=svc_page(3,4) && svc_page(3,5));
 assert((svc_page(3,0)&0xffffu)==0 && svc_page(3,0)>>24==6u);
 svc_wifi(1);es.wifi_rssi=-61;es.wifi_channel=11;
 assert(svc_page(3,0)==((uint32_t)(uint8_t)-61|11u<<8|7u<<24));
 assert(svc_page(7,4)==0x80000006u && svc_page(7,5)==0x80000007u && svc_page(7,3)==1u);
 ucp_stopped_wifi=true;assert(svc_page(7,4)==0 && svc_page(7,5)==0 && (svc_page(3,0)&0xffffu)==0);ucp_stopped_wifi=false;
 /* ---- SYS_CTL ---- */
 coproc_sys_crash_t cr;uint8_t raw[128];uint16_t l=0;
 assert(svc_sys(COPROC_SYS_CRASH_GET,0,NULL,0,raw,&l)==COPROC_SYS_ST_OK && l==sizeof cr);
 memcpy(&cr,raw,sizeof cr);assert(cr.valid && cr.kind==3 && cr.reset_reason==CU_UN_BOOT_SW);
 assert(svc_sys(COPROC_SYS_CRASH_CLEAR,0,NULL,0,NULL,&l)==COPROC_SYS_ST_OK);
 assert(svc_sys(COPROC_SYS_CRASH_GET,0,NULL,0,raw,&l)==COPROC_SYS_ST_OK);memcpy(&cr,raw,sizeof cr);assert(!cr.valid);
 cu_uzenet_set_features(CU_UN_FEAT_STOCK|CU_UN_FEAT_COPROC);
 assert(svc_sys(COPROC_SYS_CRASH_GET,0,NULL,0,raw,&l)==COPROC_SYS_ST_UNSUPPORTED && !l);
 assert(svc_sys(COPROC_SYS_CRASH_CLEAR,0,NULL,0,raw,&l)==COPROC_SYS_ST_UNSUPPORTED);
 /* Retired :8077 COPROC_SYS_LAN_START stays reserved and unsupported. */
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 uint16_t lt=8077;assert(svc_sys(COPROC_SYS_LAN_START,0,&lt,2,NULL,&l)==COPROC_SYS_ST_UNSUPPORTED);
 /* Opt-in :6060 App Debug (COPROC_SYS_APP_DBG) requires BOOT6. */
 cu_uzenet_set_features(CU_UN_FEAT_STOCK|CU_UN_FEAT_COPROC);
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_POLL,NULL,0,raw,&l)==COPROC_SYS_ST_UNSUPPORTED);
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 coproc_sys_app_dbg_t ad;
 uint8_t dims[2]={40,20};
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_ENABLE,dims,2,raw,&l)==COPROC_SYS_ST_OK && l==sizeof ad);
 memcpy(&ad,raw,sizeof ad);assert(ad.enabled==1 && ad.scr_req==0 && ad.btn==0 && ad.key==0);
 boot6_app_dbg_btn=0x0100;boot6_app_dbg_key='A';boot6_app_dbg_scr_req=1;
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_POLL,NULL,0,raw,&l)==COPROC_SYS_ST_OK && l==sizeof ad);
 memcpy(&ad,raw,sizeof ad);assert(ad.enabled==1 && ad.scr_req==1 && ad.btn==0x0100 && ad.key=='A');
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_POLL,NULL,0,raw,&l)==COPROC_SYS_ST_OK && l==sizeof ad);
 memcpy(&ad,raw,sizeof ad);assert(ad.btn==0 && ad.key==0);
 uint8_t scr_chunk[2+8]={0,0,'H','I',0,0,0,0,0,0};
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_SCR,scr_chunk,4,NULL,&l)==COPROC_SYS_ST_OK);
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_MSG,"UNTool",6,NULL,&l)==COPROC_SYS_ST_OK);
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_DISABLE,NULL,0,NULL,&l)==COPROC_SYS_ST_OK);
 assert(svc_sys(COPROC_SYS_APP_DBG,COPROC_APP_DBG_POLL,NULL,0,raw,&l)==COPROC_SYS_ST_OK && l==sizeof ad);
 memcpy(&ad,raw,sizeof ad);assert(ad.enabled==0);
 /* SSL_INFO: patched esp_tls stage marks + failure ring */
 coproc_sys_ssl_info_t si;
 assert(svc_sys(COPROC_SYS_SSL_INFO,0,NULL,0,raw,&l)==COPROC_SYS_ST_OK && l==sizeof si);
 memcpy(&si,raw,sizeof si);assert(!si.attempts && !si.err_count && !si.last_min_heap8);
 cu_uzenet_ssl_mark(1,0,0);step(3);cu_uzenet_ssl_mark(1,1,0);step(4);cu_uzenet_ssl_mark(1,2,0);step(5);cu_uzenet_ssl_mark(1,3,-1);
 svc_sys(COPROC_SYS_SSL_INFO,0,NULL,0,raw,&l);memcpy(&si,raw,sizeof si);
 assert(si.attempts==1 && si.failures==1 && si.stage==4 && si.result==-1 && si.err_count==1 && si.last_min_heap8);
 assert(si.dns_ms-si.start_ms>=2 && si.tcp_ms-si.dns_ms>=3 && si.done_ms-si.tcp_ms>=4);
 cu_uzenet_ssl_mark(2,0,0);cu_uzenet_ssl_mark(2,1,0);cu_uzenet_ssl_mark(2,2,0);cu_uzenet_ssl_mark(2,3,1);
 svc_sys(COPROC_SYS_SSL_INFO,0,NULL,0,raw,&l);memcpy(&si,raw,sizeof si);
 assert(si.attempts==2 && si.failures==1 && si.result==1 && si.err_count==1);
 /* LINK_SAVE / LINK_DEL drop the TLS session and the active-link flag */
 uint8_t save[sizeof(coproc_sys_link_save_t)+4];coproc_sys_link_save_t ls={UN_LINK_KIND_SSL,3,0,1,443,60,0};
 memcpy(save,&ls,sizeof ls);memcpy(save+sizeof ls,"host",4);stub_tls_clear_calls=0;
 assert(svc_sys(COPROC_SYS_LINK_SAVE,0,save,sizeof save,NULL,&l)==COPROC_SYS_ST_OK && stub_tls_clear_calls==1);
 es.uzenet_link_active=1;
 assert(svc_sys(COPROC_SYS_LINK_DEL,0,NULL,0,NULL,&l)==COPROC_SYS_ST_OK && stub_tls_clear_calls==2 && !es.uzenet_link_active);
 assert(svc_sys(COPROC_SYS_PKI_INFO,3,NULL,0,NULL,&l)==COPROC_SYS_ST_BAD_ARG);
#ifndef ENABLE_ESP_ROM
 /* no ESP-AT partition table without the module flash model */
 assert(svc_sys(COPROC_SYS_PKI_INFO,1,NULL,0,NULL,&l)==COPROC_SYS_ST_FAILED);
 assert(svc_sys(COPROC_SYS_PKI_WRITE,0x01,"\x10\x00",2,NULL,&l)==COPROC_SYS_ST_BAD_ARG);
#endif
 /* WIFI_JOIN: 64-byte raw PSK, asynchronous reassociation, FAILED with the radio off */
 uint8_t join[2+4+64];join[0]=4;join[1]=64;memcpy(join+2,"Home",4);memset(join+6,'a',64);
 svc_wifi(1);stub_join_calls=0;
 assert(svc_sys(COPROC_SYS_WIFI_JOIN,0,join,sizeof join,NULL,&l)==COPROC_SYS_ST_OK);
 assert(strlen((const char*)es.wifi_pass)==64 && !strcmp((const char*)es.wifi_name,"Home") && stub_join_calls==1);
 assert(!(es.state&ESP_AP_CONNECTED) && es.join_delay_timer && !es.wifi_join_pending);
 assert(svc_sys(COPROC_SYS_WIFI_INFO,0,NULL,0,wi_raw,&wl)==COPROC_SYS_ST_OK);
 memcpy(&wi,wi_raw,sizeof wi);assert(!wi.connected && !wi.ip4 && wi.ssid_len==4 && !memcmp(wi.ssid,"Home",4) && !wi.rssi);
 join[1]=65;assert(svc_sys(COPROC_SYS_WIFI_JOIN,0,join,sizeof join,NULL,&l)==COPROC_SYS_ST_BAD_ARG);
 join[1]=8;ucp_stopped_wifi=true;
 assert(svc_sys(COPROC_SYS_WIFI_JOIN,0,join,14,NULL,&l)==COPROC_SYS_ST_FAILED);ucp_stopped_wifi=false;
 /* LINK_TEST without an address: NO_WIFI */
 svc_wifi(0);coproc_sys_link_test_t lnk;
 assert(svc_sys(COPROC_SYS_LINK_TEST,0,"127.0.0.1",9,raw,&l)==COPROC_SYS_ST_OK && l==sizeof lnk);
 memcpy(&lnk,raw,sizeof lnk);assert(lnk.stage==COPROC_LINK_TEST_NO_WIFI);
 /* ---- VM sockets ---- */
 cu_uzenet_set_features(CU_UN_FEAT_COPROC);
 assert(ucp_host_vm_net(NULL,COPROC_VM_NET_MY_IP,0,0,0,NULL,0)==-38 && ucp_host_vm_net(NULL,COPROC_VM_NET_CLOSE,0,0,0,NULL,0)==-38);
 cu_uzenet_set_features(CU_UN_FEAT_FULL);
 svc_wifi(0);
 assert(ucp_host_vm_net(NULL,COPROC_VM_NET_MY_IP,0,0,0,NULL,0)==0);
 assert(ucp_host_vm_net(NULL,COPROC_VM_NET_OPEN_TCP,htonl(INADDR_LOOPBACK),9,200,NULL,0)==-110);
 svc_wifi(1);
 assert((uint32_t)ucp_host_vm_net(NULL,COPROC_VM_NET_MY_IP,0,0,0,NULL,0)==htonl(0xC0A80402u));
 assert(ucp_host_vm_net(NULL,COPROC_VM_NET_OPEN_UDP,htonl(INADDR_LOOPBACK),9,200,NULL,0)==0);
 assert(ucp_host_vm_net(NULL,COPROC_VM_NET_RECV,0,0,1,b,16)==-11);
 assert(ucp_host_vm_net(NULL,COPROC_VM_NET_CLOSE,0,0,0,NULL,0)==0);
#ifndef _WIN32
 /* ---- NET_FETCH: URL rules, Wi-Fi, no redirects, size limit, bodies ---- */
 coproc_rsp_net_fetch_t nf;
 nf=svc_fetch("http://:80/x",4096,0);assert(nf.state==COPROC_NFETCH_ST_ERR && nf.err_code==1);
 nf=svc_fetch("http://h:12345678/x",4096,0);assert(nf.err_code==1);
 nf=svc_fetch("http://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/",4096,0);assert(nf.err_code==1);
 nf=svc_fetch("http://h:/x",4096,0);assert(nf.err_code==1);
 nf=svc_fetch("http://127.0.0.1/x",0,0);assert(nf.err_code==2);
 svc_wifi(0);nf=svc_fetch("http://127.0.0.1:9/x",4096,0);assert(nf.state==COPROC_NFETCH_ST_ERR && nf.err_code==2 && !nf.http_status);
 svc_wifi(1);
 static const char *const responses[]={
  "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1/y\r\nContent-Length: 0\r\n\r\n",
  "HTTP/1.1 200 OK\r\ncontent-LENGTH: 5000\r\n\r\nabc",
  "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc",
  "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n4\r\ndefg\r\n0\r\n\r\n",
  "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"};
 http_serve(responses,5);
 char url[64];snprintf(url,sizeof url,"http://127.0.0.1:%u/rom.uze",http_port);
 nf=svc_fetch(url,4096,0);assert(nf.state==COPROC_NFETCH_ST_ERR && nf.err_code==3 && nf.http_status==302);
 nf=svc_fetch(url,4096,0);assert(nf.err_code==4 && nf.bytes_total==5000 && nf.bytes_done==0);
 nf=svc_fetch(url,4096,0);assert(nf.err_code==2 && nf.bytes_done==3);  /* short body is not DONE */
 nf=svc_fetch(url,4096,0);
 assert(nf.state==COPROC_NFETCH_ST_DONE && nf.bytes_done==7 && nf.bytes_total==7 && nf.http_status==200);
 assert(ucp_host_flash_read(NULL,0x10000u,b,8)==0 && !memcmp(b,"abcdefg",7));
 nf=svc_fetch(url,4096,0);assert(nf.state==COPROC_NFETCH_ST_DONE && nf.bytes_done==5 && nf.bytes_total==5);
 assert(ucp_host_flash_read(NULL,0x10000u,b,5)==0 && !memcmp(b,"hello",5));
 assert(http_done()==0);
 nf=svc_fetch(url,4096,0);assert(nf.err_code==2);                      /* refused */
#endif
 svc_wifi(0);
 setenv("CUZEBOX_UZENET_NVS_PATH","",1);
 cu_uzenet_reset();drain();output_n=0;memset(&es,0,sizeof es);
 unsetenv("CUZEBOX_UZENET_NVS_PATH");
 puts("PASS: coprocessor flash/cache/us/clock/diag/SYS_CTL/NET_FETCH/VM-net services match the firmware");
}
#ifdef ENABLE_ESP_ROM
#ifdef ENABLE_OPENSSL
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#endif
/* PKI partitions and the upper-flash region on the persistent module image. */
static unsigned pki_image(uint8_t *img,uint8_t type,const char *pem)
{
 unsigned n=(unsigned)strlen(pem),pad=(n+3u)&~3u,total=8u+4u+pad;
 memset(img,0xff,total);
 img[0]=img[1]=0xf1;img[2]=1;img[3]=0;ur_put32(img+4,total-8u);
 img[8]=type;img[9]=0;img[10]=(uint8_t)n;img[11]=(uint8_t)(n>>8);memcpy(img+12,pem,n);
 return total;
}
static uint8_t pki_write(uint8_t slot,const uint8_t *img,unsigned total,uint32_t expect,coproc_sys_pki_info_t *pi)
{
 uint8_t d[2+256],st;uint16_t l=0;
 d[0]=(uint8_t)total;d[1]=(uint8_t)(total>>8);
 if((st=svc_sys(COPROC_SYS_PKI_WRITE,slot,d,2,NULL,&l))!=COPROC_SYS_ST_OK)return st;
 for(unsigned off=0;off<total;off+=256u){
  unsigned n=total-off<256u?total-off:256u;
  d[0]=(uint8_t)off;d[1]=(uint8_t)(off>>8);memcpy(d+2,img+off,n);
  if((st=svc_sys(COPROC_SYS_PKI_WRITE,(uint8_t)(slot|0x10u),d,(uint16_t)(2u+n),NULL,&l))!=COPROC_SYS_ST_OK)return st;
 }
 ur_put32(d,expect);uint8_t raw[128];
 st=svc_sys(COPROC_SYS_PKI_WRITE,(uint8_t)(slot|0x20u),d,4,raw,&l);
 assert(l==sizeof *pi);memcpy(pi,raw,sizeof *pi);return st;
}
static void coproc_pki(void)
{
 static uint8_t img[8192];char cert[4096],key[4096];
#ifdef ENABLE_OPENSSL
 EVP_PKEY *k=EVP_EC_gen("P-256");X509 *x=X509_new();assert(k&&x);
 ASN1_INTEGER_set(X509_get_serialNumber(x),1);X509_gmtime_adj(X509_getm_notBefore(x),0);
 X509_gmtime_adj(X509_getm_notAfter(x),86400);X509_set_pubkey(x,k);
 X509_NAME_add_entry_by_txt(X509_get_subject_name(x),"CN",MBSTRING_ASC,(const unsigned char*)"svc",-1,-1,0);
 X509_set_issuer_name(x,X509_get_subject_name(x));assert(X509_sign(x,k,EVP_sha256())>0);
 BIO *b=BIO_new(BIO_s_mem());PEM_write_bio_X509(b,x);int n=BIO_read(b,cert,sizeof cert-1);assert(n>0);cert[n]=0;BIO_free(b);
 b=BIO_new(BIO_s_mem());PEM_write_bio_PrivateKey(b,k,NULL,NULL,0,NULL,NULL);n=BIO_read(b,key,sizeof key-1);assert(n>0);key[n]=0;BIO_free(b);
 X509_free(x);EVP_PKEY_free(k);
#else
 strcpy(cert,"-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----\n");
 strcpy(key,"-----BEGIN " "PRIVATE KEY-----\nMIIB\n-----END PRIVATE KEY-----\n"); /* split: dummy PEM, not a key (source_audit.py) */
#endif
 assert(ucp_crc32_le(0,(const uint8_t*)"123456789",9)==0xCBF43926u); /* zlib crc32 */
 remove("svc-rom.cfg.esp-flash.bin");cu_esp_rom_set_path("svc-rom.cfg");assert(cu_esp_rom_reset(0)==0);
 svc_boot(CU_UN_BOOT_EXT);
 coproc_sys_pki_info_t pi;uint8_t raw[128];uint16_t l=0;
 assert(svc_sys(COPROC_SYS_PKI_INFO,1,NULL,0,raw,&l)==COPROC_SYS_ST_OK);memcpy(&pi,raw,sizeof pi);
 assert(pi.slot==1 && pi.present && !pi.valid_hdr && !pi.valid_pem && !pi.image_bytes);
 unsigned total=pki_image(img,2,cert);uint32_t crc=ucp_crc32_le(0,img,total);
 assert(pki_write(1,img,total,crc^1u,&pi)==COPROC_SYS_ST_FAILED && pi.valid_hdr && pi.crc32==crc);
 assert(pki_write(1,img,total,crc,&pi)==COPROC_SYS_ST_OK && pi.valid_pem && pi.image_bytes==total && pi.item_count==1);
 total=pki_image(img,3,key);assert(pki_write(2,img,total,0,&pi)==COPROC_SYS_ST_OK && pi.valid_pem);
 total=pki_image(img,2,cert);img[8]=3;                                /* wrong item type for slot 0 */
 assert(pki_write(0,img,total,0,&pi)==COPROC_SYS_ST_FAILED && !pi.valid_hdr && pi.present);
 uint8_t d[6]={0,0,1,2,3,4};
 assert(svc_sys(COPROC_SYS_PKI_WRITE,0x11,d,6,NULL,&l)==COPROC_SYS_ST_BAD_ARG);  /* no open write */
 d[0]=6;assert(svc_sys(COPROC_SYS_PKI_WRITE,0x00,d,2,NULL,&l)==COPROC_SYS_ST_BAD_ARG); /* not 4-aligned */
 assert(svc_sys(COPROC_SYS_PKI_WRITE,0x30,d,2,NULL,&l)==COPROC_SYS_ST_BAD_ARG);
 /* LINK_TEST needs CA (id 1), client cert and key */
 svc_wifi(1);coproc_sys_link_test_t lt;
 assert(svc_sys(COPROC_SYS_LINK_TEST,0,"127.0.0.1",9,raw,&l)==COPROC_SYS_ST_OK);memcpy(&lt,raw,sizeof lt);
 assert(lt.stage==COPROC_LINK_TEST_BAD_PKI);
 /* ENROLL without a CA: status 0xFF */
 uint8_t en[2+9+3]={9,3};memcpy(en+2,"127.0.0.1",9);memcpy(en+11,"req",3);
 assert(svc_sys(COPROC_SYS_ENROLL,0,en,sizeof en,raw,&l)==COPROC_SYS_ST_OK && l==sizeof(coproc_sys_enroll_rsp_t)+23 && raw[0]==0xFF && raw[2]==23 &&
        !memcmp(raw+sizeof(coproc_sys_enroll_rsp_t),"CA missing in client_ca",23));
 svc_wifi(0);
 /* the asset region is the module image's [0x200000, 0x3F0000), persisted */
 assert(ucp_host_flash_write(NULL,100,(const uint8_t*)"persist",7)==0);
 cu_esp_rom_set_path("svc-rom.cfg");assert(cu_esp_rom_reset(0)==0);
 uint8_t fb[8];assert(ucp_host_flash_read(NULL,100,fb,7)==0 && !memcmp(fb,"persist",7));
 const uint8 *rd=cu_esp_rom_read(0x200000u+100u,7);assert(rd && !memcmp(rd,"persist",7));
 remove("svc-rom.cfg.esp-flash.bin");
 puts("PASS: coprocessor PKI_INFO/PKI_WRITE/LINK_TEST/ENROLL PKI checks and persistent flash region on the module image");
}
#endif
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
  /* un_uart_switch_baud guard: once the reply has drained the worker waits
   * 2 ms when leaving <= 19200 baud and 250 us above it, reading nothing. */
  {
   unsigned held=0,i;
   queue_request(UN_SET_BAUD,b115,4);
   for(i=0;i<200 && es.baud_rate==9600;i++){step(1);if(un_baud_settling && es.baud_rate==9600)held++;drain();}
   assert(es.baud_rate==115200 && held==2 && !un_baud_settling && decode(&rx)==6);
   held=0;queue_request(UN_SET_BAUD,b0,4);
   for(i=0;i<200 && es.baud_rate==115200;i++){step(1);if(un_baud_settling && es.baud_rate==115200)held++;drain();}
   assert(es.baud_rate==9600 && held==1 && decode(&rx)==6);
   pump(20);output_n=0;
  }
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
 /* un_exit_locked: un_uart_switch_baud (250 us guard above 19200 baud) runs
  * before the deferred stock output is written. */
 queue_request(UN_EXIT,NULL,0);
 for(unsigned i=0;i<200 && un_session.active;i++){step(1);drain();}
 assert(!un_session.active && un_tail_pending && es.baud_rate==115200 && un_tail_out_n==4);
 assert(output_n<4 || memcmp(output+output_n-4,"AT\r\n",4));
 step(1);
 assert(!un_tail_pending && es.baud_rate==9600 && es.un_rx_mask==0 && output_n>=4 && !memcmp(output+output_n-4,"AT\r\n",4));
 drain();
 /* UN_EXIT(1) keeps baud and feature mask and re-enters passthrough when link 0 is open */
 output_n=0;entry();
 {
  uint8_t b115[4]={0x00,0xc2,0x01,0x00},fok[2]={0xfe,0x3f},em=1;
  es.baud_rate=9600;un_saved_baud=9600;es.un_rx_mask=0;un_saved_features=0;un_saved_features_valid=1u;
  es.link_state[0]=CU_ESP_LS_OPEN;es.cip_mode=0;es.user_input_mode=ESP_USER_MODE_AT;
  request(UN_SET_BAUD,b115,4);assert(decode(&rx)==6 && es.baud_rate==115200);
  request(UN_SET_FEATURES,fok,2);assert(decode(&rx)==3 && es.un_rx_mask==0x3ffe);
  es.translink_state=UNSL_HELD;es.uzenet_link_enabled=1u;stub_unlink_calls=0;
  request(UN_EXIT,&em,1);
  /* firmware un_exit_locked: mode 1 keeps baud and features and only requests
   * the held saved link; it never forces an open link 0 into passthrough. */
  assert(!un_session.active && es.baud_rate==115200 && es.un_rx_mask==0x3ffe && es.cip_mode==0u &&
         es.user_input_mode==ESP_USER_MODE_AT && stub_unlink_calls==1);
 }
 es.translink_state=0;es.uzenet_link_enabled=0;
 es.baud_rate=9600;es.un_rx_mask=0;es.cip_mode=0;es.user_input_mode=ESP_USER_MODE_AT;es.link_state[0]=CU_ESP_LS_IDLE;
 output_n=0;
 /* New entry/reset does not carry transaction or FIFO state across sessions. */
 entry();cu_uzenet_reset();assert(!un_session.active && !un_tx_used && !un_rx_count);
 es.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;
 assert(!cu_uzenet_uart_write(0x7e,cpu.cycle));
 assert(cu_uzenet_pina(0x5a,cpu.cycle)==0x5a);
 puts("Uzenet adapter GPIO/ACK/flow/framing/retry/profiles/EXIT: PASS");
 duplex_uart();cancel_fence();coproc_fidelity();voice_fidelity();coproc_transport();esp_uart_fidelity();coproc_apu_timing_fidelity();coproc_3d_pipeline_fidelity();
 echo_diagnostic();online_scores();lan_room();sys_ctl();coproc_services();
#ifdef ENABLE_ESP_ROM
 coproc_pki();
#endif
 boot_stream_filter();boot6_probe_replay();boot6_pa7_pacing();boot6_nudge();coproc_rx_wake();
#ifndef _WIN32
 boot6_lan_push();
#endif
#ifdef ENABLE_OPENSSL
 stream_recovery();
#endif
 return 0;
}
