#ifndef UN_BEACON_TRACE_H
#define UN_BEACON_TRACE_H
/* Bench-only accounting of the connected router's beacons and probe replies.
 * Pure helpers shared by the ESP8266 hooks (un_beacon_trace.inc) and the host
 * test. Nothing here changes, delays or drops a frame. */
#include <stdint.h>
#include <string.h>
#define UNBT_INLINE static inline __attribute__((always_inline))
#define UNBT_MAGIC 0x5542u /* "UB" */
enum{UNBT_NONE,UNBT_BEACON,UNBT_PROBE_RESP};
typedef struct{
    /* Written by the Wi-Fi receive interrupt only. */
    volatile uint32_t irq_beacons,irq_probe_resp,irq_frames,pool_ok,pool_fail;
    volatile uint32_t irq_last_ccount,irq_frames_at_last,pool_fail_at_last;
    /* Written by Wi-Fi/event tasks. */
    uint32_t stack_beacons,stack_probe_resp,probes_sent;
    uint32_t stack_last_ms,max_stack_gap_ms,connected_ms,connected_at;
    uint32_t snap_irq_gap_ms,snap_stack_gap_ms,snap_frames,snap_pool_fail;
    uint16_t interval_tu;uint8_t bssid[6];volatile uint8_t connected;
    /* Sibling beacons: same router, transmitter differs only in its first octet. */
    uint32_t sibling_beacons,sibling_mbssid,sibling_lists_us,fed;
    uint8_t sample[8],ssid[32],ssid_len,sampled;
} UnBeaconTrace;
/* Records a beacon-timer reset. Event and Wi-Fi tasks stamp separately, so a
 * stamp older than the last one is ignored rather than wrapping the gap. */
UNBT_INLINE void unbt_mark(UnBeaconTrace *t,uint32_t now_ms){
    int32_t gap=(int32_t)(now_ms-t->stack_last_ms);
    if(gap<0)return;
    if((uint32_t)gap>t->max_stack_gap_ms)t->max_stack_gap_ms=(uint32_t)gap;
    t->stack_last_ms=now_ms;
}
enum{UNBT_SIBLING_NONE,UNBT_SIBLING,UNBT_SIBLING_MBSSID,UNBT_SIBLING_LISTS_US};
/* Walks a beacon body (after the 24-byte header) for a Multiple BSSID element
 * (71) whose nontransmitted profile (subelement 0) carries this SSID. Every
 * length is bounded by its parent; truncated elements end the walk. */
static inline unsigned unbt_mbssid(const uint8_t *body,unsigned len,const uint8_t *ssid,unsigned ssid_len){
    unsigned found=UNBT_SIBLING;
    if(len<12u)return found;
    const uint8_t *p=body+12,*end=body+len;
    while(end-p>=2 && (unsigned)(end-p)>=2u+p[1]){
        unsigned id=p[0],n=p[1];
        if(id==71u && n>=1u){
            found=UNBT_SIBLING_MBSSID;
            const uint8_t *q=p+3,*qe=p+2+n;
            while(qe-q>=2 && (unsigned)(qe-q)>=2u+q[1]){
                if(q[0]==0u){
                    const uint8_t *r=q+2,*re=q+2+q[1];
                    while(re-r>=2 && (unsigned)(re-r)>=2u+r[1]){
                        if(r[0]==0u && r[1]==ssid_len && ssid_len && !memcmp(r+2,ssid,ssid_len))return UNBT_SIBLING_LISTS_US;
                        r+=2+r[1];
                    }
                }
                q+=2+q[1];
            }
        }
        p+=2+n;
    }
    return found;
}
static inline int unbt_is_sibling(const uint8_t *f,const uint8_t bssid[6]){
    return f[0]==0x80u && f[10]!=bssid[0] && !memcmp(f+11,bssid+1,5);
}
/* First eight element IDs of one sibling beacon, for decoding by hand. */
static inline void unbt_sample(UnBeaconTrace *t,const uint8_t *body,unsigned len){
    if(t->sampled || len<12u)return;
    const uint8_t *p=body+12,*end=body+len;unsigned n=0;
    while(n<8u && end-p>=2 && (unsigned)(end-p)>=2u+p[1]){t->sample[n++]=p[0];p+=2+p[1];}
    while(n<8u)t->sample[n++]=0xffu;
    t->sampled=1;
}
static inline void unbt_sibling(UnBeaconTrace *t,unsigned kind,int fed,uint32_t now_ms){
    if(!t->connected || !kind)return;
    ++t->sibling_beacons;
    if(kind>=UNBT_SIBLING_MBSSID)++t->sibling_mbssid;
    if(kind==UNBT_SIBLING_LISTS_US)++t->sibling_lists_us;
    if(fed){++t->fed;unbt_mark(t,now_ms);}
}
/* f is a raw 802.11 header: frame control first, transmitter address at 10. */
UNBT_INLINE unsigned unbt_classify(const uint8_t *f,const uint8_t bssid[6]){
    unsigned kind=f[0]==0x80u?UNBT_BEACON:f[0]==0x50u?UNBT_PROBE_RESP:UNBT_NONE;
    if(kind)for(unsigned i=0;i<6u;i++)if(f[10+i]!=bssid[i])return UNBT_NONE;
    return kind;
}
UNBT_INLINE void unbt_irq(UnBeaconTrace *t,unsigned kind,uint32_t ccount){
    if(!t->connected)return;
    ++t->irq_frames;
    if(!kind)return;
    if(kind==UNBT_BEACON)++t->irq_beacons;else ++t->irq_probe_resp;
    t->irq_last_ccount=ccount;t->irq_frames_at_last=t->irq_frames;t->pool_fail_at_last=t->pool_fail;
}
UNBT_INLINE void unbt_pool(UnBeaconTrace *t,int ok){if(ok)++t->pool_ok;else ++t->pool_fail;}
UNBT_INLINE void unbt_stack(UnBeaconTrace *t,unsigned kind,uint32_t now_ms,const uint8_t *f){
    if(!kind || !t->connected)return;
    if(kind==UNBT_BEACON){++t->stack_beacons;t->interval_tu=(uint16_t)(f[32]|f[33]<<8);}
    else ++t->stack_probe_resp;
    unbt_mark(t,now_ms);
}
static inline void unbt_connect(UnBeaconTrace *t,const uint8_t bssid[6],const uint8_t *ssid,unsigned ssid_len,uint32_t now_ms,uint32_t ccount){
    t->connected=0;__asm__ __volatile__("":::"memory");
    memcpy(t->bssid,bssid,6);t->ssid_len=(uint8_t)(ssid_len>32u?32u:ssid_len);memcpy(t->ssid,ssid,t->ssid_len);t->connected_at=t->stack_last_ms=now_ms;
    t->irq_last_ccount=ccount;t->irq_frames_at_last=t->irq_frames;t->pool_fail_at_last=t->pool_fail;
    __asm__ __volatile__("":::"memory");t->connected=1;
}
/* Freezes the silence that ended the link: time since the router's last
 * beacon/probe reply at each layer, frames and pool failures in between. */
static inline void unbt_disconnect(UnBeaconTrace *t,uint32_t now_ms,uint32_t ccount,uint32_t cycles_per_ms){
    if(!t->connected)return;
    t->connected=0;__asm__ __volatile__("":::"memory");
    t->connected_ms+=now_ms-t->connected_at;
    t->snap_stack_gap_ms=(int32_t)(now_ms-t->stack_last_ms)<0?0:now_ms-t->stack_last_ms;
    if(t->snap_stack_gap_ms>t->max_stack_gap_ms)t->max_stack_gap_ms=t->snap_stack_gap_ms;
    t->snap_irq_gap_ms=cycles_per_ms?(ccount-t->irq_last_ccount)/cycles_per_ms:0;
    t->snap_frames=t->irq_frames-t->irq_frames_at_last;t->snap_pool_fail=t->pool_fail-t->pool_fail_at_last;
}
static inline uint32_t unbt_half(uint32_t v){return v>0xffffu?0xffffu:v;}
static inline void unbt_pages(const UnBeaconTrace *t,uint32_t now_ms,uint32_t p5[6],uint32_t p6[6]){
    p5[0]=UNBT_MAGIC<<16|t->interval_tu;p5[1]=t->irq_beacons;p5[2]=t->stack_beacons;
    p5[3]=unbt_half(t->irq_probe_resp)|unbt_half(t->stack_probe_resp)<<16;p5[4]=t->probes_sent;
    p5[5]=t->connected_ms+(t->connected?now_ms-t->connected_at:0);
    p6[0]=t->pool_fail;p6[1]=t->pool_ok;p6[2]=t->max_stack_gap_ms;p6[3]=t->snap_irq_gap_ms;
    p6[4]=t->snap_stack_gap_ms;p6[5]=unbt_half(t->snap_frames)|unbt_half(t->snap_pool_fail)<<16;
}
static inline void unbt_page7(const UnBeaconTrace *t,uint32_t p7[6]){
    p7[0]=t->sibling_beacons;p7[1]=0;p7[2]=0; /* data liveness fills these */p7[3]=t->fed;
    p7[4]=t->sample[0]|t->sample[1]<<8|t->sample[2]<<16|(uint32_t)t->sample[3]<<24;
    p7[5]=t->sample[4]|t->sample[5]<<8|t->sample[6]<<16|(uint32_t)t->sample[7]<<24;
}
#endif
