/* Local firmware endpoint. The authenticated WebSocket gateway owns UDP MACs. */
#include <emscripten.h>
#include <string.h>
#include "un_endpoint.h"
#include "un_flow.h"
#include "un_recovery.h"
#include "un_session.h"
#include "un_flow.h"

static UnEndpoint endpoint;
static UrGame game;
static UrClient client;
/* Same session core as the firmware (src/un_session.c): CAPS, STATUS,
 * FLOW_INFO, EXIT, PULL, SET_BAUD, SET_FEATURES, LINK_CTRL and UN_ERROR for
 * anything unknown; the endpoint below is its un_session_extension(). */
static UnSession session;
static uint32_t session_entry_baud;
static uint16_t session_features;
static uint8_t incoming[UV3_PACKET_MAX];
static unsigned connected, serviced, ready_waiting_roster, cancel_state;
static uint32_t cancel_at;
static uint32_t last_service;
extern int web_uart_push(unsigned value);
extern int web_uart_output_idle(void);
extern unsigned web_uart_queued(void);
extern unsigned web_uart_is_paused(void);
#ifdef __EMSCRIPTEN__
extern int web_coproc_mux_byte(uint8_t value, unsigned idle_boundary);
#endif
extern void web_coproc_session_exit(void);
extern int web_uzenet_diag_fill(uint8_t page, uint8_t out[24]);
extern uint32_t web_uzenet_build_id(void);
extern void web_uart_push_nodrop(uint8_t value);
/* COPROC_OPEN_FLAG_BORROW_NET: the coprocessor arena is un_client itself
 * (firmware ucp_ensure_ctx). While borrowed nothing may touch the client. */
static unsigned client_borrowed;
void web_endpoint_uart_delivered(void){if(!client_borrowed)client.metrics.uart_tx++;}

EM_JS(void, web_packet_send, (unsigned kind,const uint8_t *p,unsigned n), {
    if(Module.uzenetPacket) Module.uzenetPacket(kind,HEAPU8.slice(p,p+n));
});
EM_JS(void, web_uart_reply, (unsigned value), {
    if(Module.uzenetReply) Module.uzenetReply(value);
});
EM_JS(void, web_nonce, (uint8_t *p), {
    HEAPU8.set(crypto.getRandomValues(new Uint8Array(4)),p);
});
static uint32_t now_ms(void){return (uint32_t)emscripten_get_now();}

/* The authenticated browser connection supplies its display name. Preserve
 * complete UTF-8 characters within the firmware profile's 24-byte limit. */
EM_JS(int, web_profile_name, (uint8_t *p), {
    const encoder=new TextEncoder();let bytes=[];
    for(const character of String(Module.uzenetPlayerName || '')){
        const part=encoder.encode(character);
        if(bytes.length+part.length>24)break;
        bytes.push(...part);
    }
    HEAPU8.set(bytes,p);return bytes.length || -1;
});
int us_profile_read(uint8_t local,uint8_t text[US_NAME_MAX]){
    return local?-1:web_profile_name(text);
}

/* These records never go directly to UDP. The gateway verifies incoming MACs
 * and seals outgoing records with this connection's server-held traffic key.
 * Reject a non-redacted key so this adapter cannot masquerade as native crypto. */
int ur_mac(const uint8_t key[32],uint8_t domain,const uint8_t *body,size_t n,uint8_t tag[16]){
    (void)body;
    if(n>UV3_PACKET_MAX-16 || (domain!=0 && domain!=1 && domain!=6 && domain!=7 && domain!=12 && domain!=13))return 0;
    for(unsigned i=0;i<32;i++)if(key[i])return 0;
    memset(tag,0,16);return 1;
}
void un_put(uint8_t value){
    if(!web_uart_push(value)){uc_fail(&client,7);return;}
    if(web_uart_queued()>client.metrics.uart_peak)client.metrics.uart_peak=web_uart_queued();
    web_uart_reply(value);
}
/* Coprocessor frames in a PA7 session (firmware ucp_send_raw): never dropped. */
void web_endpoint_coproc_put(uint8_t value){
    web_uart_push_nodrop(value);
    if(web_uart_queued()>client.metrics.uart_peak)client.metrics.uart_peak=web_uart_queued();
    web_uart_reply(value);
}
uint8_t *web_endpoint_borrow_client(uint32_t *size){
    memset(&client,0,sizeof(client));
    client_borrowed=1;
    if(size)*size=(uint32_t)sizeof(client);
    return (uint8_t *)&client;
}
void web_endpoint_return_client(void){
    uc_reset(&client);
    client_borrowed=0;
}
/* firmware ucp_set_baud: a PA7 session re-derives its TX burst batch. */
void web_endpoint_set_tx_batch(uint32_t baud){
    if(session.active)session.tx_batch=(uint8_t)UN_PA7_TX_BATCH_FOR_BAUD(baud);
}
uint8_t ue_start(const uint8_t config[19],uint32_t now){
    uint8_t request[UR_REQUEST],nonce[4];web_nonce(nonce);
    if(!uc_begin(&client,config,nonce,now,request))return UE_BAD_REQUEST;
    web_packet_send(1,request,sizeof(request));return 0;
}
uint8_t ue_stop(UrClient *c,uint8_t begin,uint32_t now){
    if(begin){cancel_state=1;cancel_at=now;web_packet_send(3,0,0);}
    if(cancel_state==2)return 1;
    if(cancel_state==3)return 2;
    if(now-cancel_at>=5000){uc_note_failure(c,5,UE_SESSION_TIMEOUT,0);return 2;}
    return 0;
}
EMSCRIPTEN_KEEPALIVE void web_net_tick(void);
extern void web_uart_session_exit(unsigned mode);
static uint8_t session_exit_mode;
void web_endpoint_connect(unsigned enabled){
    uint16_t generation=session.generation;
    connected=enabled;serviced=0;cancel_state=0;ready_waiting_roster=0;
    ue_reset(&endpoint);ug_reset(&game);uc_restart(&client);
    memset(&session,0,sizeof(session));session.generation=generation;
    session_features=0;session_exit_mode=0;
    memset(incoming,0,sizeof(incoming));
}
/* PA7 entry accepted: firmware un_session_enter() emits UN_ENTERED. */
void web_endpoint_enter(unsigned batch,unsigned baud){
    session.capabilities=UN_CAPABILITIES|UN_CAP_RELAY|UN_CAP_DIRECT|UN_CAP_GAME|UN_CAP_OOB;
    session.tx_batch=(uint8_t)batch;session_entry_baud=baud;session_exit_mode=0;
    /* A BREAK/reset dropped the previous session without UN_EXIT. */
    if(session.active){session.active=0;un_session_rx_reset(&session);}
    un_session_enter(&session);
}
uint8_t un_session_set_baud(uint32_t baud,uint32_t *actual){
    uint32_t target=baud?baud:session_entry_baud;
    if(target<9600u || target>2000000u)return 0;
    if(actual)*actual=target;
    return 1;
}
uint8_t un_session_set_baud_cap(uint8_t max_batch){return max_batch<=UN_ENCODED_MAX;}
/* un_rx_filter_set_mask(): the browser has no radio, so every supported
 * policy bit is accepted and simply reported back. */
uint8_t un_session_set_features(uint16_t mask,uint16_t *actual){
    if(mask&~0x3fffu)return 0;
    session_features=mask;
    if(actual)*actual=session_features;
    return 1;
}
/* No saved UzeNet link in the browser: [saved=0,state=NONE,wifi,tls,build].
 * The authenticated gateway connection stands in for Wi-Fi + TLS; the
 * coprocessor's SYS_CTL LINK_STATUS reports the same saved=0/NONE. */
uint8_t un_session_link_ctrl(uint8_t action,uint8_t out[8]){
    uint32_t build=web_uzenet_build_id();
    (void)action;memset(out,0,8);
    out[2]=connected?1u:0u;out[3]=connected?1u:0u;
    for(unsigned i=0;i<4;i++)out[4+i]=(uint8_t)(build>>(8*i));
    return 1;
}
void un_session_set_exit_mode(uint8_t mode){session_exit_mode=mode?1u:0u;}
/* un_diagnostics.inc: same 11-page filler as the coprocessor DIAG command. */
static uint8_t web_diag_control(uint8_t type,const uint8_t *p,uint8_t n){
    if(type==UN_DIAGNOSTIC && n==1){
        uint8_t page[24];memset(page,0,sizeof page);
        if(web_uzenet_diag_fill(p[0],page))un_send(UN_DIAGNOSTIC_REPLY,page,sizeof page);
        else{uint8_t error=p[0];un_send(UN_ERROR,&error,1);}
        return 1;
    }
    if(type==UN_ECHO){un_send(UN_ECHO_REPLY,p,n);return 1;}
    return 0;
}
uint8_t un_session_extension(uint8_t type,const uint8_t *p,uint8_t n){
    uint32_t now=now_ms();
    if(web_diag_control(type,p,n))return 1;
    if(type==UN_CANCEL && !n){ue_cancel_control(&endpoint,&game,&client,now);return 1;}
    if(type==UE_REQUEST){ue_command(&endpoint,&game,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_SNAPSHOT_WRITE){ue_snapshot_write(&endpoint,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_INPUT_WRITE){ue_input_write(&endpoint,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_INPUT_SLIM_WRITE){ue_input_slim_write(&endpoint,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_JOIN_WRITE){ue_join_write(&endpoint,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_TIMED_WRITE){ue_timed_write(&endpoint,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_VOICE_WRITE){ue_voice_write(&endpoint,&client,p,n,now);web_net_tick();return 1;}
    if(type==UN_CHECK_WRITE){ue_check_write(&endpoint,&client,p,n);web_net_tick();return 1;}
    return 0;
}
/* un_exit(): close the match (un_net_close) and release the session. */
static void web_session_exit(void){
    if(client.state!=UC_IDLE)web_packet_send(3,0,0);
    ue_reset(&endpoint);ug_reset(&game);uc_restart(&client);
    cancel_state=0;ready_waiting_roster=0;
    session.active=0;un_session_rx_reset(&session);
    web_coproc_session_exit(); /* un_exit_locked -> ucp_exit_locked */
    web_uart_session_exit(session_exit_mode);session_exit_mode=0;
}
int web_endpoint_voice_active(void){
    return connected && client.state>=UC_BINDING && client.state<=UC_READY;
}
uint8_t web_endpoint_voice_peer(void){
    return (connected && client.state>=UC_BINDING)?client.peer:0u;
}
uint32_t web_endpoint_voice_room_id(void){
    if(!connected || client.state<UC_BINDING)return 0x554E5631u;
    uint32_t h=2166136261u;
    for(unsigned i=0;i<8u;i++){h^=client.match[i];h*=16777619u;}
    return h?h:1u;
}
void web_endpoint_voice_set_rx(void (*fn)(void *user,const uint8_t *rec,uint8_t len,uint32_t now),void *user){
    uc_set_voice_rx(&client,fn,user);
}
int web_endpoint_voice_queue(const uint8_t *rec,uint8_t len){
    if(!connected)return 0;
    int ok=uc_voice_queue(&client,rec,len,now_ms());
    if(ok)web_net_tick();
    return ok;
}
void web_endpoint_byte(uint8_t value){
    if(!connected)return;
#ifdef __EMSCRIPTEN__
    if(web_coproc_mux_byte(value, session.rx.count == 0u && !(session.rx.flags & 2u)))return;
#endif
    client.metrics.uart_rx++;
    if(un_session_byte(&session,value))web_session_exit();
}
static void web_rtc_mirror(const uint8_t *pkt, int pkt_len){
    if(client.state!=UC_READY || !client.history.local ||
       (client.protocol!=UR_PROFILE && client.protocol!=UR_PROFILE_REDUNDANT))return;
    if(pkt_len<(int)UV3_PACKET_MIN || pkt_len>(int)UV3_PACKET_MAX)return;
    size_t body=(size_t)pkt_len-UV3_MAC_SIZE,pos=UV3_HEADER_SIZE;
    while(pos+2u<=body){
        uint8_t rt=pkt[pos],rl=pkt[pos+1];
        pos+=2u;
        if(pos+rl>body)break;
        if(rt==UV3_REC_INPUT && rl>=14u && rl<=38u){
            uint8_t d[48];
            d[0]=0xD3u;memcpy(d+1,client.match,4);d[5]=client.peer;d[6]=1u;
            memcpy(d+7,pkt+pos,rl);
            web_packet_send(4,d,(unsigned)(7u+rl));
        }else if(rt==UV3_REC_VOICE && rl>=UV3_VOICE_HDR_SIZE && rl<=UV3_VOICE_MAX_REC){
            uint8_t v[UV3_VOICE_MAX_REC+8u];
            v[0]=0xD3u;memcpy(v+1,client.match,4);v[5]=client.peer;v[6]=2u;v[7]=rl;
            memcpy(v+8,pkt+pos,rl);
            web_packet_send(4,v,(unsigned)(8u+rl));
        }
        pos+=rl;
    }
}
EMSCRIPTEN_KEEPALIVE void web_net_tick(void){
    uint32_t now=now_ms();
    if(!connected || endpoint.cancelling || client_borrowed)return;
    uc_uart_metrics(&client,now,0,0,web_uart_queued(),web_uart_queued() && web_uart_is_paused());
    if(!serviced || now!=last_service){
        serviced=1;last_service=now;
        ue_tick(&endpoint,&client,now);
    }
    uint8_t packet[UV3_PACKET_MAX],destination[6];
    int pkt_len;
    if((pkt_len=uc_next(&client,now,packet))>0){
        web_packet_send(2,packet,(unsigned)pkt_len);
        web_rtc_mirror(packet,pkt_len);
    }
    if((pkt_len=up_next(&client,now,packet,destination))>0)web_packet_send(2,packet,(unsigned)pkt_len);
    if((pkt_len=uo_next(&client,now,packet,destination))>0)web_packet_send(2,packet,(unsigned)pkt_len);
    if((pkt_len=uc_voice_next(&client,now,packet,destination))>0){
        web_packet_send(2,packet,(unsigned)pkt_len);
        web_rtc_mirror(packet,pkt_len);
    }
    if(web_uart_output_idle())ue_service(&endpoint,&game,&client,now);
}
EMSCRIPTEN_KEEPALIVE uint8_t *web_net_buffer(void){return incoming;}
EMSCRIPTEN_KEEPALIVE int web_net_receive(unsigned kind,unsigned n){
    if(!connected)return 0;
    if(client_borrowed)return 1; /* the worker does not service the net while coproc owns it */
    if(kind==3 && n==1 && cancel_state==1){cancel_state=3;return 1;}
    if(kind==3 && !n && cancel_state==1){uc_restart(&client);cancel_state=2;return 1;}
    if(cancel_state==1)return 1; /* old in-flight traffic precedes CLOSE fence */
    if(kind==1 && n==UR_TICKET){
        if(!uc_ticket(&client,incoming,now_ms()))return 0;
    }else if(kind==2 && n>=UV3_PACKET_MIN && n<=UV3_PACKET_MAX){
        (void)uc_receive(&client,incoming,n,now_ms());
        /* READY and the initial roster are separate relay datagrams. Do not
         * start services with the ticket's capacity mask: a solo drop-in host
         * would queue reliable metadata for an absent peer and block fences. */
        if(client.protocol==UR_PROFILE_DROPIN){
            if(client.state==UC_READY && !client.lobby.roster_seq){
                ready_waiting_roster=1;client.state=UC_BINDING;
            }else if(ready_waiting_roster && client.state==UC_BINDING && client.lobby.roster_seq){
                ready_waiting_roster=0;client.state=UC_READY;
            }
        }
    }else if(kind==4 && n>=8u && n<=UV3_PACKET_MAX){
        /* Direct browser-to-browser WebRTC DataChannel fast path (DTLS-authenticated). */
        uint32_t now=now_ms();
        if(client.state!=UC_READY || (client.protocol!=UR_PROFILE && client.protocol!=UR_PROFILE_REDUNDANT))return 1;
        if(incoming[0]!=0xD3u || memcmp(incoming+1,client.match,4)!=0)return 1;
        uint8_t from=incoming[5];
        if(from>=4u || from==client.peer)return 1;
        if(incoming[6]==1u && n>=21u && n<=45u){
            uint32_t frame=ur_get32(incoming+7);
            uint8_t mask=incoming[11],width=incoming[12];
            if(!mask || mask>15u || (mask&client.history.local) || (mask&~client.history.all))return 1;
            if((width&63u)!=client.history.width || ((width>>6) && client.protocol!=UR_PROFILE_REDUNDANT))return 1;
            unsigned bytes=UR_PAYLOAD(UR_FRAME,width);
            if(n!=13u+bytes)return 1;
            if(ur_merge_fields(&client.history,frame,mask,width,incoming+13)){
                if(frame>=client.relay.next)client.relay.next=frame+1u;
                endpoint.direct_rx_at=now?now:1u;
            }
        }else if(incoming[6]==2u){
            uint8_t vlen=incoming[7];
            if(vlen>=UV3_VOICE_HDR_SIZE && vlen<=UV3_VOICE_MAX_REC && n==8u+vlen){
                incoming[8]=from;
                if(client.voice.rx_cb)client.voice.rx_cb(client.voice.rx_user,incoming+8,vlen,now);
            }
        }
    }else return 0;
    web_net_tick();return 1;
}
/* Local diagnostics: agreed input delay, endpoint frame, backend state. */
EMSCRIPTEN_KEEPALIVE unsigned web_net_delay(void){return endpoint.delay;}
EMSCRIPTEN_KEEPALIVE unsigned web_net_frame(void){return endpoint.frame;}
EMSCRIPTEN_KEEPALIVE unsigned web_net_state(void){return client.state;}
/* Local UART diagnostics; no identity, network key or game state. */
EMSCRIPTEN_KEEPALIVE unsigned web_net_uart_debug(void){
    return endpoint.tag | ((unsigned)endpoint.request[1]<<8) |
        ((unsigned)endpoint.reply[1]<<16) | ((unsigned)endpoint.awaiting<<24);
}
/* A transport reconnect preserves the cartridge, UART and current Room lease. */
EMSCRIPTEN_KEEPALIVE unsigned web_net_recoverable(void){
    return un_recovery_enabled(client.config) && client.lobby.phase!=1 && endpoint.running && !endpoint.cancelling &&
        !client.recovery.game_failed && client.state>=UC_BINDING && client.state<=UC_READY;
}

EMSCRIPTEN_KEEPALIVE unsigned web_net_jnb_diagnostics(unsigned n){
 switch(n){
 case 0:return client.metrics.uart_rx;case 1:return client.metrics.uart_tx;case 2:return client.metrics.captures;case 3:return client.metrics.delivered;case 4:return client.metrics.replaced;case 5:return client.metrics.stream_tx;case 6:return client.metrics.stream_rx;case 7:return client.snapshots.unread;case 8:return client.metrics.paused_ms;case 9:return web_uart_queued();default:return 0;}
}
