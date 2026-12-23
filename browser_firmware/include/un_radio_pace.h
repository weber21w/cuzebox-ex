#ifndef UN_RADIO_PACE_H
#define UN_RADIO_PACE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* Radio-only transparent TCP comparison. Preserve bytes exactly, buffer at
 * most one Room frame, and bound each UART burst by decoded samples. The
 * caller owns the writer mutex; callbacks must not hold RX/TX bridge locks.
 * drain includes driver queues and the physical final stop bit. */
#define UN_RADIO_PCM_WINDOW 1200u
#define UN_RADIO_PCM_RATE 51923u
typedef struct {
    uint8_t recent[20],used,linked,enabled;
} UnRadioArm;
static inline void un_radio_arm_reset(UnRadioArm *a){memset(a,0,sizeof *a);}
static inline void un_radio_arm_feed(UnRadioArm *a,const uint8_t *p,size_t n)
{
    static const uint8_t link1[]="\xf1\x12" "Link 298295/PCM128";
    static const uint8_t link2[]="\xf1\x12" "Link 447443/PCM128";
    static const uint8_t audio[]="\xf1\x07" "Audio47";
    while(n--){
        if(a->used==sizeof a->recent){memmove(a->recent,a->recent+1,sizeof a->recent-1u);--a->used;}
        a->recent[a->used++]=*p++;
        if(a->used==20u && (!memcmp(a->recent,link1,20) || !memcmp(a->recent,link2,20))){a->linked=1;a->enabled=0;}
        if(a->used>=9u && !memcmp(a->recent+a->used-9u,audio,9))a->enabled=a->linked;
    }
}
typedef struct {
    uint8_t frame[257],failed;
    uint16_t used,wanted,window_samples;
    uint32_t window_start,frames,samples,windows,waits,wait_us;
} UnRadioPace;
typedef struct {
    void *context;
    uint32_t (*now)(void *);
    int (*write)(void *,const uint8_t *,size_t);
    int (*drain)(void *);
    void (*delay)(void *,uint32_t);
} UnRadioPaceIO;
static inline void un_radio_pace_reset(UnRadioPace *s){memset(s,0,sizeof *s);}
static inline unsigned un_radio_frame_samples(const uint8_t *frame,unsigned n)
{
    if(n<2u || frame[0]!=0xf1u || n!=2u+frame[1])return 0;
    const uint8_t *p=frame+2u;unsigned len=frame[1],prefix;
    if(!len)return 0;
    if(*p=='A')prefix=0;
    else if(*p=='X')prefix=9;
    else if(*p=='Y')prefix=17;
    else return 0;
    if(len<prefix+8u || p[prefix]!='A')return 0;
    p+=prefix;len-=prefix;
    unsigned samples=p[1],bits=p[2]&15u;
    if(p[2]<0x41u || p[2]>0x44u || !samples || samples>240u ||
       len!=7u+(samples*bits+7u)/8u)return 0;
    return samples;
}
static inline int un_radio_pace_output(UnRadioPace *s,const UnRadioPaceIO *io,
                                      const uint8_t *p,size_t n)
{
    unsigned pcm=un_radio_frame_samples(p,n);
    if(pcm){
        if(!s->window_samples || s->window_samples+pcm>UN_RADIO_PCM_WINDOW){
            if(!io->drain(io->context))return 0;
            uint32_t now=io->now(io->context);
            if(s->window_samples){
                uint32_t due=s->window_start+
                    ((uint32_t)s->window_samples*1000000u+UN_RADIO_PCM_RATE-1u)/UN_RADIO_PCM_RATE;
                if((int32_t)(due-now)>0){
                    uint32_t wait=due-now;s->waits++;s->wait_us+=wait;
                    io->delay(io->context,wait);
                }
            }
            /* Start from actual release time, never repay a transport stall
             * with accumulated catch-up credit. */
            s->window_start=io->now(io->context);s->window_samples=0;s->windows++;
        }
        s->window_samples+=pcm;
    }
    if(!io->write(io->context,p,n))return 0;
    if(pcm){s->frames++;s->samples+=pcm;}
    return 1;
}
static inline int un_radio_pace_feed(UnRadioPace *s,const UnRadioPaceIO *io,
                                    const uint8_t *p,size_t n)
{
    if(s->failed)return -1;
    size_t accepted=n;
    while(n--){
        uint8_t b=*p++;
        if(!s->used && (b&0xf8u)!=0xf0u){
            if(!io->write(io->context,&b,1))goto failed;
            continue;
        }
        s->frame[s->used++]=b;
        if(s->used==2u)s->wanted=2u+s->frame[1];
        if(s->used>=2u && s->used==s->wanted){
            if(!un_radio_pace_output(s,io,s->frame,s->used))goto failed;
            s->used=s->wanted=0;
        }
    }
    return (int)accepted;
failed:
    s->failed=1;return -1;
}
#endif
