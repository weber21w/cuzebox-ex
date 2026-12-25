/* Host adaptation of custom-firmware/firmware/un_net.inc.
 * Room tickets, UDP scheduling and exit fencing follow that adapter.
 * Host sockets, OpenSSL and a local profile file replace ESP platform APIs.
 */
static UrClient un_client;
static UrGame un_game;
static UnEndpoint un_endpoint;
/* Preserve the historical path unless a process-specific config is selected. */
static char un_profiles_path[512] = "uzenet-profiles.bin";
void cu_uzenet_set_config_path(const char *path)
{
 snprintf(un_profiles_path,sizeof(un_profiles_path),"%s.uzenet-profiles.bin",path);
}
int us_profile_read(uint8_t local,uint8_t text[US_NAME_MAX])
{
 uint8_t slots[4][US_NAME_MAX+1];
 FILE *f=fopen(un_profiles_path,"rb");
 if(!f)return -1;
 size_t n=fread(slots,1,sizeof(slots),f);fclose(f);
 if(n!=sizeof(slots) || local>=4)return -2;
 if(slots[local][0]==0xFF)return -1;
 if(slots[local][0]>US_NAME_MAX)return -2;
 memcpy(text,slots[local]+1,slots[local][0]);return slots[local][0];
}
int us_profile_write(uint8_t local,const uint8_t *text,uint8_t n)
{
 uint8_t slots[4][US_NAME_MAX+1];
 if(local>=4 || n>US_NAME_MAX)return 0;
 memset(slots,0,sizeof(slots));for(unsigned i=0;i<4;i++)slots[i][0]=0xFF;
 FILE *f=fopen(un_profiles_path,"rb");
 if(f){size_t got=fread(slots,1,sizeof(slots),f);fclose(f);if(got!=sizeof(slots))return 0;}
 slots[local][0]=n;memset(slots[local]+1,0,US_NAME_MAX);memcpy(slots[local]+1,text,n);
 char temporary[sizeof(un_profiles_path)+4];
 snprintf(temporary,sizeof(temporary),"%s.tmp",un_profiles_path);
 f=fopen(temporary,"wb");if(!f)return 0;
 bool ok=fwrite(slots,1,sizeof(slots),f)==sizeof(slots);if(fclose(f)!=0)ok=false;
 if(!ok)return 0;
 return configfile_replace(temporary,un_profiles_path)==0;
}
static bool un_power_begin(void){return true;}
static bool un_power_end(void){return true;}
static ESP_SOCKET un_socket=ESP_INVALID_SOCKET;
static volatile bool un_transparent;
static uint8_t un_inject[25],un_open_req[25],un_inject_pos,un_inject_count;
static uint8_t un_control[68],un_control_used;
static bool un_capture,un_ticket_pending;
static uint8_t un_peer_query,un_open_retries;
static uint32_t un_peer_query_at,un_direct_at,un_open_sent_at;
static uint8_t un_cancelling;
static uint32_t un_cancel_at;

static void un_net_send(const uint8_t *packet,size_t len,const uint8_t address[6]) {
    struct sockaddr_in endpoint={0};endpoint.sin_family=AF_INET;
    memcpy(&endpoint.sin_addr.s_addr,address,4);endpoint.sin_port=htons((uint16_t)address[4]|((uint16_t)address[5]<<8));
    if(sendto(un_socket,(const char *)packet,(int)len,0,(struct sockaddr*)&endpoint,sizeof(endpoint))!=(int)len &&
       un_client.tx_errors<65535)un_client.tx_errors++;
}
#ifdef ENABLE_OPENSSL
int ur_mac(const uint8_t key[32],uint8_t domain,const uint8_t *body,size_t bytes,uint8_t tag[16])
{
 uint8_t input[320],output[32];unsigned used=0;
 if(bytes+1>sizeof(input))return 0;
 input[0]=domain;memcpy(input+1,body,bytes);
 if(!HMAC(EVP_sha256(),key,32,input,bytes+1,output,&used) || used!=32)return 0;
 memcpy(tag,output,16);return 1;
}
#else
/* Self-contained C99 SHA-256 + HMAC-SHA256 fallback so UV3 UDP works in
 * default cuzebox-ex builds that do not link OpenSSL. */
static uint32_t un_rotr32(uint32_t x,unsigned n){return (x>>n)|(x<<(32u-n));}
static void un_sha256_block(uint32_t st[8],const uint8_t blk[64])
{
 static const uint32_t k[64]={
  0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
  0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
  0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
  0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
  0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
  0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
  0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
  0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
 };
 uint32_t w[64],a=st[0],b=st[1],c=st[2],d=st[3],e=st[4],f=st[5],g=st[6],h=st[7];
 for(unsigned i=0;i<16;i++)
  w[i]=((uint32_t)blk[i*4]<<24)|((uint32_t)blk[i*4+1]<<16)|((uint32_t)blk[i*4+2]<<8)|blk[i*4+3];
 for(unsigned i=16;i<64;i++){
  uint32_t s0=un_rotr32(w[i-15],7)^un_rotr32(w[i-15],18)^(w[i-15]>>3);
  uint32_t s1=un_rotr32(w[i-2],17)^un_rotr32(w[i-2],19)^(w[i-2]>>10);
  w[i]=w[i-16]+s0+w[i-7]+s1;
 }
 for(unsigned i=0;i<64;i++){
  uint32_t S1=un_rotr32(e,6)^un_rotr32(e,11)^un_rotr32(e,25);
  uint32_t ch=(e&f)^((~e)&g);
  uint32_t t1=h+S1+ch+k[i]+w[i];
  uint32_t S0=un_rotr32(a,2)^un_rotr32(a,13)^un_rotr32(a,22);
  uint32_t maj=(a&b)^(a&c)^(b&c);
  uint32_t t2=S0+maj;
  h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
 }
 st[0]+=a;st[1]+=b;st[2]+=c;st[3]+=d;st[4]+=e;st[5]+=f;st[6]+=g;st[7]+=h;
}
static void un_sha256(const uint8_t *msg,size_t len,uint8_t out[32])
{
 uint32_t st[8]={0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
 uint8_t blk[64];size_t pos=0;
 while(pos+64<=len){un_sha256_block(st,msg+pos);pos+=64;}
 size_t rem=len-pos;memset(blk,0,sizeof(blk));if(rem)memcpy(blk,msg+pos,rem);
 blk[rem]=0x80u;
 if(rem>55){un_sha256_block(st,blk);memset(blk,0,sizeof(blk));}
 uint64_t bits=(uint64_t)len*8u;
 for(unsigned i=0;i<8;i++)blk[63-i]=(uint8_t)(bits>>(i*8u));
 un_sha256_block(st,blk);
 for(unsigned i=0;i<8;i++){
  out[i*4]=(uint8_t)(st[i]>>24);out[i*4+1]=(uint8_t)(st[i]>>16);
  out[i*4+2]=(uint8_t)(st[i]>>8);out[i*4+3]=(uint8_t)st[i];
 }
}
int ur_mac(const uint8_t key[32],uint8_t domain,const uint8_t *body,size_t bytes,uint8_t tag[16])
{
 uint8_t inner[64+320],outer[96],ihash[32],ohash[32];
 if(bytes+1>320)return 0;
 memset(inner,0x36,64);memset(outer,0x5c,64);
 for(unsigned i=0;i<32;i++){inner[i]^=key[i];outer[i]^=key[i];}
 inner[64]=domain;memcpy(inner+65,body,bytes);
 un_sha256(inner,65+bytes,ihash);
 memcpy(outer+64,ihash,32);
 un_sha256(outer,96,ohash);
 memcpy(tag,ohash,16);
 return 1;
}
#endif
static bool un_random(uint32_t *value)
{
#ifdef ENABLE_OPENSSL
 return RAND_bytes((unsigned char *)value,sizeof(*value))==1;
#else
 (void)value;return false;
#endif
}
static void un_socket_close(void)
{
 if(un_socket==ESP_INVALID_SOCKET)return;
#ifdef _WIN32
 closesocket(un_socket);
#else
 close(un_socket);
#endif
 un_socket=ESP_INVALID_SOCKET;
}
static void un_net_disconnect(void) {
    un_socket_close();
    (void)un_power_end();
}
static void un_net_close(void) {
    un_cancelling=0;
    /* The TLS CLOSE acknowledgement fences all ticket bytes, even if EXIT
     * happens halfway through a ticket. Keep filtering until that fence. */
    if(un_capture && un_transparent){un_inject[0]=UR_CLOSE;un_inject_pos=0;un_inject_count=1;}
    if(un_socket!=ESP_INVALID_SOCKET && un_client.state>=UC_BINDING && un_client.state<=UC_READY && un_client.seq<UINT32_MAX){
        uint8_t packet[UV3_PACKET_MAX];
        int out_n=uv3_seal_fields(packet,un_client.key,0u,un_client.match,un_client.peer,UR_LEAVE,++un_client.seq,0,0,un_client.history.width,0,NULL,0);
        if(out_n>0)un_net_send(packet,(size_t)out_n,un_client.endpoint);
    }
    un_net_disconnect();uc_restart(&un_client);ug_reset(&un_game);ue_reset(&un_endpoint);
}
static uint8_t un_cancel_step(uint32_t now) {
    un_discard_ready_beacons(&un_session);
    if(un_cancelling==1 && !un_inject_count){un_net_close();un_endpoint.cancelling=1;un_cancelling=2;}
    if(un_cancelling==2 && !un_capture && !un_ticket_pending && !un_control_used &&
       !un_inject_count && un_transparent && un_power_end())un_cancelling=3;
    if(un_cancelling<3 && (un_io_failed || now-un_cancel_at>=3000)){
        uc_note_failure(&un_client,5,UE_SESSION_TIMEOUT,0);un_cancelling=4;
    }
    return un_cancelling==3?1:un_cancelling==4?2:0;
}
uint8_t ue_stop(UrClient *c,uint8_t begin,uint32_t now) {
    (void)c;if(begin){un_cancelling=1;un_cancel_at=now;}
    return un_cancel_step(now);
}
uint8_t un_session_can_exit(void) {return un_inject_count==0 && un_power_end();}
static bool un_net_emit(uint8_t byte) {
    if(un_session.active)return un_defer(&un_session,&byte,1)==1;
    un_raw_write(&byte,1);return true;
}
static bool un_net_tap(uint8_t byte) {
    static const uint8_t prefix[3]={'U','N','C'};
    if(!un_capture)return false;
    /* Caller reserves four ring bytes before each call, so a mismatched
     * partial prefix can be restored without losing or reordering data. */
    if(un_control_used<3){
        if(byte==prefix[un_control_used]){un_control[un_control_used++]=byte;return true;}
        for(unsigned i=0;i<un_control_used;i++)if(!un_net_emit(un_control[i]))un_io_failed=true;
        un_control_used=0;
        if(byte=='U'){un_control[un_control_used++]=byte;return true;}
        if(!un_net_emit(byte))un_io_failed=true;
        return true;
    }
    if(un_control_used==3 && byte=='X'){
        memset(un_control,0,sizeof(un_control));un_control_used=0;un_capture=un_ticket_pending=false;return true;
    }
    if(un_control_used==3 && byte!='T' && byte!='P'){
        for(unsigned i=0;i<3;i++)if(!un_net_emit(un_control[i]))un_io_failed=true;
        un_control_used=0;
        if(byte=='U')un_control[un_control_used++]=byte;
        else if(!un_net_emit(byte))un_io_failed=true;
        return true;
    }
    un_control[un_control_used++]=byte;
    if(un_control_used==sizeof(un_control)){
        if(un_control[3]=='P')(void)ud_offer(&un_client,un_control,un_now());
        else (void)uc_ticket(&un_client,un_control,un_now());
        un_ticket_pending=false;
        /* A stale nonce's ticket is also secret; never forward it to AVR. */
        memset(un_control,0,sizeof(un_control));un_control_used=0;
    }
    return true;
}
static uint8_t cu_uzenet_unroom_mode(void);
static int     cu_uzenet_unroom_open(const uint8_t req[UR_REQUEST], uint8_t reply[UR_TICKET]);

uint8_t ue_start(const uint8_t p[19],uint32_t now) {
    if(cu_uzenet_unroom_mode()!=0){
        if(un_client.state!=UC_IDLE)return UE_NOT_READY;
        uint32_t nonce=0;
        if(!un_random(&nonce) || !nonce)nonce=now^0x9E3779B9u;
        if(!uc_begin(&un_client,p,(uint8_t*)&nonce,now,un_inject))return UE_BAD_REQUEST;
        if(!un_power_begin()){uc_restart(&un_client);return UE_BACKEND;}
        uint8_t tkt[UR_TICKET];
        if(cu_uzenet_unroom_open(un_inject,tkt)!=0 || !uc_ticket(&un_client,tkt,now)){uc_restart(&un_client);return UE_BACKEND;}
        un_cancelling=0;ug_reset(&un_game);un_inject_pos=0;un_inject_count=0;
        un_capture=un_ticket_pending=false;un_peer_query_at=now;un_peer_query=0;return 0;
    }
    if(!un_transparent || un_capture || un_inject_count || un_client.state!=UC_IDLE)return UE_NOT_READY;
    uint32_t nonce;
    if(!un_random(&nonce))return UE_BACKEND;
    if(!uc_begin(&un_client,p,(uint8_t*)&nonce,now,un_inject))return UE_BAD_REQUEST;
    if(!un_power_begin()){uc_restart(&un_client);return UE_BACKEND;}
    memcpy(un_open_req,un_inject,25);
    un_cancelling=0;ug_reset(&un_game);un_inject_pos=0;un_inject_count=25;
    un_open_sent_at=now;un_open_retries=0;
    un_capture=un_ticket_pending=true;un_peer_query_at=now;un_peer_query=0;return 0;
}
uint8_t un_session_extension(uint8_t type,const uint8_t *p,uint8_t n) {
    if(type==UN_CANCEL && !n){ue_cancel_control(&un_endpoint,&un_game,&un_client,un_now());return 1;}
    if(type==UN_SNAPSHOT_WRITE){ue_snapshot_write(&un_endpoint,&un_client,p,n,un_now());return 1;}
    if(type==UN_INPUT_WRITE){ue_input_write(&un_endpoint,&un_client,p,n,un_now());return 1;}
    if(type==UN_INPUT_SLIM_WRITE){ue_input_slim_write(&un_endpoint,&un_client,p,n,un_now());return 1;}
    if(type==UN_JOIN_WRITE){ue_join_write(&un_endpoint,&un_client,p,n,un_now());return 1;}
    if(type==UN_TIMED_WRITE){ue_timed_write(&un_endpoint,&un_client,p,n,un_now());return 1;}
    if(type==UN_VOICE_WRITE){ue_voice_write(&un_endpoint,&un_client,p,n,un_now());return 1;}
    if(type==UN_CHECK_WRITE){ue_check_write(&un_endpoint,&un_client,p,n);return 1;}
    if(type!=UE_REQUEST)return 0;
    ue_command(&un_endpoint,&un_game,&un_client,p,n,un_now());return 1;
}
static void un_net_poll(void) {
    uint8_t packet[UV3_PACKET_MAX+1],direct[UV3_PACKET_MAX],address[6];uint32_t now=un_now();
    cu_state_esp_t *es=cu_esp_get_state();
    un_transparent=es->user_input_mode==ESP_USER_MODE_UNVARNISHED && es->link_state[0]==CU_ESP_LS_OPEN;
    if(un_inject_count && un_transparent){
        sint32 sent=cu_esp_net_send(0,(sint8 *)un_inject+un_inject_pos,un_inject_count,0);
        if(sent>0 && sent<=un_inject_count){un_inject_pos+=(uint8_t)sent;un_inject_count-=(uint8_t)sent;}
    }
    /* TCP tickets and UDP recovery keep progressing while AVR RX is paused. */
    if(un_capture && cu_uzenet_stock_capacity())(void)cu_esp_process_ipd();
    if(!un_transparent){
        if(un_client.state==UC_TICKET)uc_fail(&un_client,12);
        un_inject_count=un_inject_pos=0;
        /* An established UDP lease survives control-TCP loss. Only a ticket
         * still in flight must remain filtered until its close fence/reset. */
        if(!un_ticket_pending && !un_control_used)un_capture=false;
    }
    /* Hardware AT/TCP callbacks run independently of the firmware worker.
     * This adapter services that transport above before waiting for CLOSE. */
    if(un_cancelling){if(un_cancelling<3)(void)un_cancel_step(un_now());return;}
    if(un_client.state>=UC_BINDING && un_client.state<=UC_READY && un_socket==ESP_INVALID_SOCKET){
        un_socket=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if(un_socket==ESP_INVALID_SOCKET){uc_fail(&un_client,13);return;}
        struct sockaddr_in local={0};local.sin_family=AF_INET;
#ifdef _WIN32
        u_long nonblock=1;
        int result=ioctlsocket(un_socket,FIONBIO,&nonblock);
#else
        int flags=fcntl(un_socket,F_GETFL,0);
        int result=flags<0?-1:fcntl(un_socket,F_SETFL,flags|O_NONBLOCK);
#endif
        if(result<0 || bind(un_socket,(struct sockaddr*)&local,sizeof(local))<0){
            uc_fail(&un_client,13);un_net_disconnect();return;
        }
    }
    if(un_socket!=ESP_INVALID_SOCKET){
        for(unsigned budget=0;budget<8;budget++){
            struct sockaddr_in source;socklen_t length=sizeof(source);
            int n=recvfrom(un_socket,(char *)packet,sizeof(packet),0,(struct sockaddr*)&source,&length);if(n<=0)break;
            memcpy(address,&source.sin_addr.s_addr,4);uint16_t port=ntohs(source.sin_port);
            address[4]=(uint8_t)port;address[5]=(uint8_t)(port>>8);
            if(!memcmp(address,un_client.endpoint,6))(void)uc_receive(&un_client,packet,(size_t)n,now);
            else (void)ud_receive(&un_client,packet,(size_t)n,address,now);
        }
    }
    ue_tick(&un_endpoint,&un_client,now);
    if(!un_endpoint.input_duplex)ug_recover(&un_game,&un_client);
    int pkt_len;
    if((pkt_len=uc_next(&un_client,now,packet))>0 && un_socket!=ESP_INVALID_SOCKET){
        for(unsigned i=0;i<4;i++){
            int dlen=ud_input(&un_client,i,packet,now,direct,address);
            if(dlen>0)un_net_send(direct,(size_t)dlen,address);
        }
        un_net_send(packet,(size_t)pkt_len,un_client.endpoint);
    }
    if(un_socket!=ESP_INVALID_SOCKET && now-un_direct_at>=5){
        un_direct_at=now;
        for(unsigned i=0;i<4;i++){
            int dlen=ud_next(&un_client,i,now,direct,address);
            if(dlen>0)un_net_send(direct,(size_t)dlen,address);
        }
    }
    if(un_socket!=ESP_INVALID_SOCKET && (pkt_len=up_next(&un_client,now,packet,address))>0)un_net_send(packet,(size_t)pkt_len,address);
    /* OOB gets idle scheduling slots only, after inputs/recovery and control.
     * It continues buffering while PA7 is paused, never pushes UART text. */
    else if(un_socket!=ESP_INVALID_SOCKET && now-un_client.last_tx>=2 && now-un_direct_at>=2 &&
        (pkt_len=uo_next(&un_client,now,packet,address))>0)un_net_send(packet,(size_t)pkt_len,address);
    if(un_socket!=ESP_INVALID_SOCKET && (pkt_len=uc_voice_next(&un_client,now,packet,address))>0)un_net_send(packet,(size_t)pkt_len,address);
    /* Mirror un_net.inc: retry UR_OPEN with the same nonce after 1 s (up to 4
     * times) if it was dropped or unacknowledged while entering passthrough. */
    if(un_session.active && un_transparent && un_client.state==UC_TICKET && un_ticket_pending &&
       !un_inject_count && !un_control_used && un_open_retries<4u &&
       (uint32_t)(now-un_open_sent_at)>=1000u){
        memcpy(un_inject,un_open_req,25);
        un_inject_pos=0;un_inject_count=25;
        un_open_sent_at=now;un_open_retries++;
    }
    if(un_session.active && un_transparent && un_client.protocol>=UR_PROFILE && un_client.state>=UC_WAITING && un_client.state<=UC_READY &&
       !un_inject_count && !un_ticket_pending && now-un_peer_query_at>=(now-un_client.born<5000?250u:2000u)){
        un_peer_query_at=now;un_peer_query=(un_peer_query+1)&3;
        if(un_peer_query==un_client.peer)un_peer_query=(un_peer_query+1)&3;
        un_inject[0]=UR_PEER_INFO;un_inject[1]=un_peer_query;un_inject_pos=0;un_inject_count=2;un_capture=un_ticket_pending=true;
    }
    /* Optional transport diagnosis; never log tickets or traffic keys. */
    if(getenv("CUZEBOX_UZENET_TRACE")){
        static unsigned previous=255;
        if(previous!=un_client.state){
            fprintf(stderr,"Uzenet state=%u error=%u pending=%u transparent=%u\n",
                un_client.state,un_client.error,un_inject_count,un_transparent);
            fflush(stderr);previous=un_client.state;
        }
    }
    if(un_client.state==UC_FAILED)un_net_disconnect();
}
