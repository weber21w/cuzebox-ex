#ifndef UN_SAVED_LINK_H
#define UN_SAVED_LINK_H
/* Deferred saved link (CONFIG_UN_DEFERRED_LINK, DEFERRED_LINK.md). Pure
 * helpers shared by firmware/un_saved_link.inc and tests/test_saved_link.c.
 *
 * The start request is a PA7/GPIO0 low pulse of 150..400 ms after at least
 * 100 ms high, accepted on release. It cannot be mistaken for the 20..100 ms
 * entry pulse: un_trigger_sample drops any low phase over 100 ms, and this
 * sampler rejects anything under 150 ms. */
#include <stdint.h>

#define UN_LINK_ARM_MS 100u
#define UN_LINK_PULSE_MIN_MS 150u
#define UN_LINK_PULSE_MAX_MS 400u
#define UN_COPROC_PULSE_MIN_MS 500u
#define UN_COPROC_PULSE_MAX_MS 900u

typedef struct{uint32_t since;uint8_t phase;} UnLinkPulse;

/* Feed every pin sample (high: line released). Returns 1 once, on the
 * release that ends a qualifying pulse. Wrap-safe millisecond clock. */
static inline int unlp_sample(UnLinkPulse *p,int high,uint32_t now){
    uint32_t elapsed=now-p->since;
    switch(p->phase){
    case 0: if(high){p->phase=1;p->since=now;} break;          /* wait for high */
    case 1:                                                     /* high must hold */
        if(!high)p->phase=0;
        else if(elapsed>=UN_LINK_ARM_MS)p->phase=2;
        break;
    case 2: if(!high){p->phase=3;p->since=now;} break;         /* armed */
    case 3:                                                     /* low */
        if(high){
            p->phase=1;p->since=now;
            return elapsed>=UN_LINK_PULSE_MIN_MS && elapsed<=UN_LINK_PULSE_MAX_MS;
        }
        if(elapsed>UN_LINK_PULSE_MAX_MS)p->phase=0;            /* held low: never a request */
        break;
    default: p->phase=0; break;
    }
    return 0;
}

/* No-TLS coprocessor/UMX PA7 entry pulse: 500..900 ms low after >=100 ms high.
 * Enters PA7 binary mode WITHOUT starting the deferred mbedTLS UzeNet link,
 * keeping ~34 KiB DRAM free for UMX1 + Stream-1 RX ring + coprocessor ops.
 * Non-overlapping with 20..100 ms (PA7+link) and 150..400 ms (link-only). */
static inline int uncp_sample(UnLinkPulse *p,int high,uint32_t now){
    uint32_t elapsed=now-p->since;
    switch(p->phase){
    case 0: if(high){p->phase=1;p->since=now;} break;
    case 1:
        if(!high)p->phase=0;
        else if(elapsed>=UN_LINK_ARM_MS)p->phase=2;
        break;
    case 2: if(!high){p->phase=3;p->since=now;} break;
    case 3:
        if(high){
            p->phase=1;p->since=now;
            return elapsed>=UN_COPROC_PULSE_MIN_MS && elapsed<=UN_COPROC_PULSE_MAX_MS;
        }
        if(elapsed>UN_COPROC_PULSE_MAX_MS)p->phase=0;
        break;
    default: p->phase=0; break;
    }
    return 0;
}

/* The saved link's life since boot, as AT+UNLINK? reports it. */
enum{
    UNSL_NONE=0,     /* no enabled saved link */
    UNSL_HELD=1,     /* saved link held at boot, waiting for a start request */
    UNSL_STARTED=2,  /* started on request; the AT core owns reconnects */
    UNSL_FAILED=3,   /* a start request could not start it */
    UNSL_BOOT=4,     /* deferral off: started at boot as stock esp-at does */
    UNSL_STARTING=5  /* claimed by one start request */
};

#define UN_LINK_VERSION 1u
#define UN_LINK_KIND_SSL 1u
#define UN_LINK_KIND_SSLV6 2u
#define UN_LINK_MIGRATE_PORT 34567u
#define UN_LINK_HOST_BYTES 64u
#define UN_LINK_RECORD_BYTES 144u   /* at_nvm_init clears and reads 144 bytes */

/* Separate UzeNet-only saved link (NVS namespace "uzenet", key "link").
 * Never starts at power-on; stock AT+SAVETRANSLINK belongs to user programs. */
typedef struct{
    uint8_t version,kind;
    uint16_t port,keepalive,reconnect;
    uint8_t auth,pki,ca,pad;
    char host[UN_LINK_HOST_BYTES];
    char sni[UN_LINK_HOST_BYTES];
    char cn[UN_LINK_HOST_BYTES];
} UnLinkRecord;

static inline int unsl_str_ok(const char *s,unsigned max){
    for(unsigned i=0;i<max;i++)if(!s[i])return 1;
    return 0;
}
static inline int unsl_valid(const UnLinkRecord *r){
    return r && r->version==UN_LINK_VERSION &&
           (r->kind==UN_LINK_KIND_SSL || r->kind==UN_LINK_KIND_SSLV6) &&
           r->port && r->auth<=3u &&
           r->host[0] && unsl_str_ok(r->host,sizeof r->host) &&
           unsl_str_ok(r->sni,sizeof r->sni) &&
           unsl_str_ok(r->cn,sizeof r->cn);
}
static inline void unsl_to_stock(const UnLinkRecord *r,uint8_t stock[UN_LINK_RECORD_BYTES]){
    for(unsigned i=0;i<UN_LINK_RECORD_BYTES;i++)stock[i]=0;
    stock[0]=1;                                /* enabled */
    stock[1]=0;                                /* client */
    stock[2]=(r->kind==UN_LINK_KIND_SSLV6)?5:2;/* SSLv6=5, SSL=2 */
    for(unsigned i=0;i<UN_LINK_HOST_BYTES;i++){
        stock[4+i]=(uint8_t)r->host[i];
        if(!r->host[i])break;
    }
    stock[72]=(uint8_t)(r->port&0xffu);
    stock[73]=(uint8_t)(r->port>>8);
    stock[76]=(uint8_t)(r->keepalive&0xffu);
    stock[77]=(uint8_t)(r->keepalive>>8);
}
/* Returns 1 iff stock holds an enabled UzeNet SSL/SSLv6 link on port 34567. */
static inline int unsl_from_stock(const uint8_t stock[UN_LINK_RECORD_BYTES],UnLinkRecord *out){
    uint16_t port;
    if(!stock || !out || stock[0]!=1 || stock[1]!=0)return 0;
    if(stock[2]!=2 && stock[2]!=5)return 0;
    port=(uint16_t)stock[72]|((uint16_t)stock[73]<<8);
    if(port!=UN_LINK_MIGRATE_PORT || !stock[4])return 0;
    for(unsigned i=0;i<sizeof *out;i++)((uint8_t *)out)[i]=0;
    out->version=UN_LINK_VERSION;
    out->kind=(stock[2]==5)?UN_LINK_KIND_SSLV6:UN_LINK_KIND_SSL;
    out->port=port;
    out->keepalive=(uint16_t)stock[76]|((uint16_t)stock[77]<<8);
    out->reconnect=10u;
    out->auth=3u;out->pki=0u;out->ca=1u;
    unsigned i;
    for(i=0;i<UN_LINK_HOST_BYTES-1u && stock[4+i];i++){
        out->host[i]=(char)stock[4+i];
        out->sni[i]=(char)stock[4+i];
        out->cn[i]=(char)stock[4+i];
    }
    return unsl_valid(out);
}

/* Boot decision for at_trans_client_init(record): kept for unit tests. */
static inline int unsl_hold(int defer,const uint8_t *record){
    return defer && record && record[0]==1;
}

/* A UN session runs over the saved link, so an entry pulse while the link
 * is held starts it first. Entry then waits until the AT task is in
 * passthrough, the start failed, or UN_LINK_ENTRY_WAIT_MS passed; the game
 * allows 2 s for its whole entry handshake.
 * Returns UNSL_ENTER (enter now), UNSL_WAIT, or UNSL_REQUEST (ask for the
 * start, then wait). Asks once per entry. Wrap-safe millisecond clock. */
#define UN_LINK_ENTRY_WAIT_MS 50u
#define UN_LINK_FAST_KICK_MS 10u
#define UN_LINK_FAST_RETRY_100MS 1u
static inline uint16_t unsl_reconnect_100ms(const UnLinkRecord *r,int fast_initial){
    if(fast_initial)return UN_LINK_FAST_RETRY_100MS;
    return (r && r->reconnect)?r->reconnect:10u;
}
enum{UNSL_WAIT=0,UNSL_ENTER=1,UNSL_REQUEST=2};
typedef struct{uint32_t at;uint8_t asked;} UnLinkEntry;
static inline int unsl_entry(UnLinkEntry *e,int state,int transparent,uint32_t now){
    if(!e->asked){
        if(state!=UNSL_HELD)return UNSL_ENTER;
        e->asked=1;e->at=now;return UNSL_REQUEST;
    }
    if((state==UNSL_STARTED && transparent) || state==UNSL_FAILED ||
       now-e->at>=UN_LINK_ENTRY_WAIT_MS){e->asked=0;return UNSL_ENTER;}
    return UNSL_WAIT;
}
#endif
