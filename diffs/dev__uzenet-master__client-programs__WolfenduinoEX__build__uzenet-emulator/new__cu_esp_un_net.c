/* Host transport for the portable ESP8266 Uzenet core. No AT commands here.
 * Reuses the configured, authenticated transparent TLS link; UDP owns its own
 * socket and never occupies an AT link ID. */
#include "cu_esp_un.h"
#include "cu_esp.h"
#include "uzenet/un_endpoint.h"
#include "uzenet/un_session.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

#if defined(ENABLE_ESP) && defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
#include <openssl/hmac.h>
#include <openssl/rand.h>
#ifndef _WIN32
#include <fcntl.h>
#endif
#define esp_state (*cu_esp_get_state())
static UrClient client;
static UrGame game;
static UnEndpoint endpoint;
static ESP_SOCKET udp=ESP_INVALID_SOCKET;
static uint8_t inject[25],inject_pos,inject_n,control[68],control_n;
static uint8_t capture,ticket_pending,peer_query;
static uint32_t query_at,direct_at,last_poll;

static int transparent(void) {
    return esp_state.user_input_mode==ESP_USER_MODE_UNVARNISHED &&
           esp_state.link_state[0]==CU_ESP_LS_OPEN && esp_state.tls_ssl[0]!=NULL;
}
static void disconnect_udp(void) {
    if(udp!=ESP_INVALID_SOCKET) {
#ifdef _WIN32
        closesocket(udp);
#else
        close(udp);
#endif
        udp=ESP_INVALID_SOCKET;
    }
}
static void send_packet(const uint8_t *p,const uint8_t address[6]) {
    struct sockaddr_in to={0};to.sin_family=AF_INET;
    memcpy(&to.sin_addr.s_addr,address,4);
    to.sin_port=htons((uint16_t)address[4]|((uint16_t)address[5]<<8));
    if(sendto(udp,(const char*)p,UR_SIZE(p),0,(struct sockaddr*)&to,sizeof(to))!=(int)UR_SIZE(p) && client.tx_errors<65535)
        client.tx_errors++;
}
int ur_mac(const uint8_t key[32],uint8_t domain,const uint8_t *body,size_t bytes,uint8_t tag[16]) {
    uint8_t input[UR_PACKET_MAX],digest[32];unsigned length=0;
    if(bytes+1>sizeof(input))return 0;
    input[0]=domain;memcpy(input+1,body,bytes);
    if(!HMAC(EVP_sha256(),key,32,input,bytes+1,digest,&length) || length!=32)return 0;
    memcpy(tag,digest,16);return 1;
}
/* Per-instance profiles, like config.cfg: use a separate working directory for
 * each emulated module. Atomic replacement leaves the previous name on error. */
int us_profile_read(uint8_t local,uint8_t text[US_NAME_MAX]) {
    char path[40];if(local>=4)return -2;
    snprintf(path,sizeof(path),"uzenet-player%u.name",local);
    FILE *f=fopen(path,"rb");if(!f)return errno==ENOENT?-1:-2;
    size_t n=fread(text,1,US_NAME_MAX,f);int extra=fgetc(f),bad=ferror(f);fclose(f);
    return bad || extra!=EOF?-2:(int)n;
}
int us_profile_write(uint8_t local,const uint8_t *text,uint8_t n) {
    char path[40],tmp[44];if(local>=4 || n>US_NAME_MAX)return 0;
    snprintf(path,sizeof(path),"uzenet-player%u.name",local);
    snprintf(tmp,sizeof(tmp),"%s.tmp",path);
    FILE *f=fopen(tmp,"wb");if(!f)return 0;
    int ok=fwrite(text,1,n,f)==n;if(fclose(f))ok=0;
#ifdef _WIN32
    if(ok)ok=MoveFileExA(tmp,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
    if(ok)ok=rename(tmp,path)==0;
#endif
    if(!ok)remove(tmp);
    return ok;
}
void cu_esp_un_net_reset(void) {
    disconnect_udp();uc_reset(&client);ug_reset(&game);ue_reset(&endpoint);
    memset(control,0,sizeof(control));memset(inject,0,sizeof(inject));
    inject_pos=inject_n=control_n=capture=ticket_pending=peer_query=0;
    query_at=direct_at=last_poll=0;
}
void cu_esp_un_net_close(void) {
    if(capture && transparent()){inject[0]=UR_CLOSE;inject_pos=0;inject_n=1;}
    if(udp!=ESP_INVALID_SOCKET && client.state>=UC_BINDING && client.state<=UC_READY && client.seq<UINT32_MAX) {
        uint8_t p[UR_PACKET_MAX];
        if(ur_seal(p,client.key,0,client.match,client.peer,UR_LEAVE,++client.seq,0,0,client.history.width,0))send_packet(p,client.endpoint);
    }
    disconnect_udp();uc_reset(&client);ug_reset(&game);ue_reset(&endpoint);
    /* Keep capture until UNCX, including a ticket split across EXIT. */
}
uint8_t cu_esp_un_net_caps(void) {return UN_CAP_GAME|UN_CAP_RELAY|UN_CAP_DIRECT|UN_CAP_OOB;}
uint8_t cu_esp_un_net_can_exit(void) {return inject_n==0;}
uint8_t cu_esp_un_net_owns_link(unsigned link) {return link==0 && capture;}
uint8_t ue_start(const uint8_t config[19],uint32_t now) {
    uint8_t nonce[4];
    if(!transparent() || capture || inject_n || client.state!=UC_IDLE)return UE_NOT_READY;
    if(!(SSL_get_verify_mode(esp_state.tls_ssl[0])&SSL_VERIFY_PEER) ||
       SSL_get_verify_result(esp_state.tls_ssl[0])!=X509_V_OK ||
       !SSL_get_certificate(esp_state.tls_ssl[0]))return UE_BACKEND;
    if(RAND_bytes(nonce,sizeof(nonce))!=1)return UE_BACKEND;
    if(!uc_begin(&client,config,nonce,now,inject))return UE_BAD_REQUEST;
    ug_reset(&game);inject_pos=0;inject_n=25;capture=ticket_pending=1;
    query_at=now;peer_query=0;return 0;
}
uint8_t cu_esp_un_net_command(uint8_t type,const uint8_t *p,uint8_t n) {
    if(type!=UE_REQUEST)return 0;
    ue_command(&endpoint,&game,&client,p,n,cu_esp_now_ms());return 1;
}
void cu_esp_un_net_reply(void) {ue_service(&endpoint,&game,&client,cu_esp_now_ms());}
static void control_byte(uint8_t byte,uint32_t now) {
    static const uint8_t prefix[3]={'U','N','C'};
    if(control_n<3) {
        if(byte==prefix[control_n]){control[control_n++]=byte;return;}
        if(control_n)cu_esp_txl((char*)control,control_n);
        control_n=0;
        if(byte=='U')control[control_n++]=byte;
        else cu_esp_txl((char*)&byte,1);
        return;
    }
    if(control_n==3 && byte=='X') {
        memset(control,0,sizeof(control));control_n=0;capture=ticket_pending=0;return;
    }
    if(control_n==3 && byte!='T' && byte!='P') {
        cu_esp_txl((char*)control,3);control_n=0;
        if(byte=='U')control[control_n++]=byte;else cu_esp_txl((char*)&byte,1);
        return;
    }
    control[control_n++]=byte;
    if(control_n==sizeof(control)) {
        if(control[3]=='P')ud_offer(&client,control,now);else uc_ticket(&client,control,now);
        memset(control,0,sizeof(control));control_n=0;ticket_pending=0;
    }
}
void cu_esp_un_net_poll(void) {
    uint32_t now=cu_esp_now_ms();
    if(now==last_poll)return;
    last_poll=now;
    if(!transparent()) {
        if(client.state==UC_TICKET)uc_fail(&client,12);
        inject_pos=inject_n=0;
        /* TLS is gone: incomplete secret bytes are discarded, never replayed. */
        control_n=capture=ticket_pending=0;memset(control,0,sizeof(control));
    } else {
        if(inject_n) {
            int n=cu_esp_net_send(0,(sint8*)inject+inject_pos,inject_n,0);
            if(n>0){inject_pos+=n;inject_n-=n;}
        }
        if(capture && (cu_esp_net_rx_ready_mask()&1)) {
            /* Reserve enough legacy queue space for a mismatched prefix.
             * Never overflow that queue while AVR is paused. */
            unsigned size=sizeof(esp_state.read_buf);
            unsigned used=(esp_state.read_buf_pos_in+size-esp_state.read_buf_pos_out)%size;
            unsigned budget=size-used-1; if(budget>256)budget=256;
            while(capture && budget>=4) {
                uint8_t b;int n=cu_esp_net_recv(0,(sint8*)&b,1,0);
                if(n<=0){if(n==0){cu_esp_close_socket(0);if(client.state==UC_TICKET)uc_fail(&client,12);}break;}
                control_byte(b,now);budget-=4;
            }
        }
    }
    if(client.state>=UC_BINDING && client.state<=UC_READY && udp==ESP_INVALID_SOCKET) {
        udp=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if(udp==ESP_INVALID_SOCKET){uc_fail(&client,13);return;}
        struct sockaddr_in local={0};local.sin_family=AF_INET;
#ifdef _WIN32
        u_long nonblock=1;int bad=ioctlsocket(udp,FIONBIO,&nonblock)!=0;
#else
        int flags=fcntl(udp,F_GETFL,0);int bad=flags<0 || fcntl(udp,F_SETFL,flags|O_NONBLOCK)<0;
#endif
        if(bad || bind(udp,(struct sockaddr*)&local,sizeof(local))<0){uc_fail(&client,13);disconnect_udp();return;}
    }
    uint8_t p[UR_PACKET_MAX+1],direct[UR_PACKET_MAX],address[6];
    if(udp!=ESP_INVALID_SOCKET)for(unsigned i=0;i<8;i++) {
        struct sockaddr_in source;socklen_t size=sizeof(source);
        int n=recvfrom(udp,(char*)p,sizeof(p),0,(struct sockaddr*)&source,&size);if(n<=0)break;
        memcpy(address,&source.sin_addr.s_addr,4);uint16_t port=ntohs(source.sin_port);
        address[4]=port;address[5]=port>>8;
        if(!memcmp(address,client.endpoint,6))uc_receive(&client,p,n,now);else ud_receive(&client,p,n,address,now);
    }
    ue_tick(&endpoint,&client,now);ug_recover(&game,&client);
    if(uc_next(&client,now,p) && udp!=ESP_INVALID_SOCKET) {
        for(unsigned i=0;i<4;i++)if(ud_input(&client,i,p,now,direct,address))send_packet(direct,address);
        send_packet(p,client.endpoint);
    }
    if(udp!=ESP_INVALID_SOCKET && now-direct_at>=5) {
        direct_at=now;
        for(unsigned i=0;i<4;i++)if(ud_next(&client,i,now,direct,address))send_packet(direct,address);
    }
    if(udp!=ESP_INVALID_SOCKET && up_next(&client,now,p,address))send_packet(p,address);
    else if(udp!=ESP_INVALID_SOCKET && now-client.last_tx>=2 && now-direct_at>=2 && uo_next(&client,now,p,address))send_packet(p,address);
    if(cu_esp_un_active() && transparent() && client.protocol>=UR_PROFILE && client.state>=UC_WAITING && client.state<=UC_READY &&
       !inject_n && !ticket_pending && now-query_at>=(now-client.born<5000?250u:2000u)) {
        query_at=now;peer_query=(peer_query+1)&3;if(peer_query==client.peer)peer_query=(peer_query+1)&3;
        inject[0]=UR_PEER_INFO;inject[1]=peer_query;inject_pos=0;inject_n=2;capture=ticket_pending=1;
    }
    if(client.state==UC_FAILED)disconnect_udp();
}
#else
/* No TLS library (or ESP disabled): handshake/control are still testable,
 * but never advertise authenticated networking that cannot be provided. */
void cu_esp_un_net_reset(void){}
void cu_esp_un_net_close(void){}
void cu_esp_un_net_poll(void){}
uint8_t cu_esp_un_net_caps(void){return 0;}
uint8_t cu_esp_un_net_can_exit(void){return 1;}
uint8_t cu_esp_un_net_owns_link(unsigned link){(void)link;return 0;}
uint8_t cu_esp_un_net_command(uint8_t t,const uint8_t*p,uint8_t n){(void)t;(void)p;(void)n;return 0;}
void cu_esp_un_net_reply(void){}
int ur_mac(const uint8_t k[32],uint8_t d,const uint8_t*b,size_t n,uint8_t t[16]){(void)k;(void)d;(void)b;(void)n;(void)t;return 0;}
uint8_t ue_start(const uint8_t c[19],uint32_t now){(void)c;(void)now;return UE_BACKEND;}
#endif
