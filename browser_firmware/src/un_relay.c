#ifndef UN_RELAY_H
#include "un_relay.h"
#endif
#include <string.h>
uint32_t ur_get32(const uint8_t *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
void ur_put32(uint8_t *p,uint32_t n) {unsigned i;for(i=0;i<4;i++){p[i]=(uint8_t)n;n>>=8;}}
int ur_seal(uint8_t *p,const uint8_t key[32],uint8_t domain,
            const uint8_t match[8],uint8_t peer,uint8_t type,uint32_t seq,
            uint32_t frame,uint8_t mask,uint8_t width,const uint8_t pads[8]) {
    if(!seq)return 0;
    unsigned bytes=UR_PAYLOAD(type,width),body=24+bytes;
    if(bytes>32 || (width&63)>4 || ((width&63)>2 && (width>>6) && UR_IS_INPUT(type)))return 0;
    memset(p,0,body);memcpy(p,"UNR2",4);p[4]=type;p[5]=peer;
    memcpy(p+6,match,8);ur_put32(p+14,seq);ur_put32(p+18,frame);p[22]=mask;p[23]=width;
    if(pads)memcpy(p+24,pads,bytes);
    return ur_mac(key,domain,p,body,p+body);
}
int ur_replay(UrReplay *r,uint32_t seq) {
    uint32_t delta;
    if(!seq)return 0;
    if(seq>r->high){delta=seq-r->high;r->bits=delta>=64?1:(r->bits<<delta)|1;r->high=seq;return 1;}
    delta=r->high-seq;
    if(delta>=64 || (r->bits&((uint64_t)1<<delta)))return 0;
    r->bits|=(uint64_t)1<<delta;return 1;
}
int ur_open(const uint8_t *p,size_t n,const uint8_t key[32],uint8_t domain,
            const uint8_t match[8],UrReplay *replay) {
    uint8_t tag[16],diff=0;unsigned i;
    if(n<UR_PACKET || n!=UR_SIZE(p) || (p[23]&63)<1 || (p[23]&63)>4 ||
       memcmp(p,"UNR2",4) || memcmp(p+6,match,8))return 0;
    if(UR_IS_OOB(p[4])){
        if(n!=(UR_IS_OOB_DATA(p[4])?UR_PACKET_MAX:UR_PACKET))return 0;
    }else if(n>UR_PACKET && !(p[4]==UN_JNB_ARENA_STATE && n==56 && p[23]==65 && ur_get32(p+18)) && ((p[4]!=UR_INPUT && p[4]!=UR_INPUT_DIRECT && p[4]!=UR_FRAME && p[4]!=UD_INPUT) ||
       ur_get32(p+18)<(p[23]>>6)))return 0;
    if(UR_IS_INPUT(p[4]) && (p[23]&63)>2 && (p[23]>>6))return 0;
    if(!ur_mac(key,domain,p,n-16,tag))return 0;
    for(i=0;i<16;i++)diff|=tag[i]^p[n-16+i];
    return !diff && ur_replay(replay,ur_get32(p+14));
}
int ur_history_init(UrHistory *h,uint8_t all,uint8_t local,uint8_t width) {
    if(!all || all>15 || (local&~all) || (width<1 || width>4))return 0;
    memset(h,0,sizeof(*h));h->all=all;h->local=local;h->width=width;return 1;
}
UrFrame *ur_frame(UrHistory *h,uint32_t frame,int create) {
    UrFrame *f;
    if(frame<h->floor || frame-h->floor>=UR_WINDOW || frame>=0xffffffc0UL)return 0;
    f=&h->frames[frame&(UR_WINDOW-1)];
    if(!f->valid || f->frame!=frame){if(!create)return 0;memset(f,0,sizeof(*f));f->frame=frame;f->valid=1;}
    return f;
}
static int ur_pads_ok(const UrHistory *h,uint8_t mask,const uint8_t pads[8]) {
    unsigned s;
    if(mask&~h->all)return 0;
    for(s=0;s<4;s++)for(unsigned b=0;b<UR_STRIDE(h->width);b++)
        if((!(mask&(1u<<s)) || b>=h->width) && pads[UR_STRIDE(h->width)*s+b])return 0;
    return 1;
}
int ur_submit(UrHistory *h,uint32_t frame,const uint8_t pads[8]) {
    UrFrame *f;unsigned s;
    if(!h->local || !ur_pads_ok(h,h->local,pads) || !(f=ur_frame(h,frame,1)))return 0;
    for(s=0;s<4;s++)if((h->local&(1u<<s)) && ((f->mask&(1u<<s)) || f->pending) &&
        memcmp(f->pads+UR_STRIDE(h->width)*s,pads+UR_STRIDE(h->width)*s,UR_STRIDE(h->width)))return 0;
    for(s=0;s<4;s++)if(h->local&(1u<<s))memcpy(f->pads+UR_STRIDE(h->width)*s,pads+UR_STRIDE(h->width)*s,UR_STRIDE(h->width));
    if((f->mask&h->local)!=h->local)f->pending=1;
    return 1;
}
int ur_merge(UrHistory *h,uint32_t frame,uint8_t mask,const uint8_t pads[8]) {
    UrFrame *f;unsigned s;
    if(!ur_pads_ok(h,mask,pads) || !(f=ur_frame(h,frame,1)))return 0;
    for(s=0;s<4;s++)if((mask&(1u<<s)) && ((f->mask&(1u<<s)) || (f->pending&&(h->local&(1u<<s)))) &&
        memcmp(f->pads+UR_STRIDE(h->width)*s,pads+UR_STRIDE(h->width)*s,UR_STRIDE(h->width)))return 0;
    for(s=0;s<4;s++)if(mask&(1u<<s))memcpy(f->pads+UR_STRIDE(h->width)*s,pads+UR_STRIDE(h->width)*s,UR_STRIDE(h->width));
    f->mask|=mask;if((mask&h->local)==h->local)f->pending=0;return 1;
}
int ur_release(UrHistory *h,uint32_t next) {
    uint32_t f;
    if(next<h->floor || next-h->floor>UR_WINDOW)return 0;
    for(f=h->floor;f<next;f++){UrFrame *p=ur_frame(h,f,0);if(!p || p->mask!=h->all)return 0;}
    h->floor=next;return 1;
}
uint8_t ur_samples(const UrHistory *h,uint32_t frame,uint8_t mask,uint8_t pads[32],int redundant) {
    unsigned count=0,limit=redundant && h->width<=2?UR_SAMPLES:1;
    memset(pads,0,32);
    do{
        const UrFrame *f=&h->frames[frame&(UR_WINDOW-1)];
        /* Released slots can still supply redundancy until overwritten. Never
         * cross a gap or mistake a reused ring slot for an older frame. */
        if(!f->valid || f->frame!=frame || (f->mask&mask)!=mask)break;
        for(unsigned s=0;s<4;s++)if(mask&(1u<<s))memcpy(pads+UR_PAD_BYTES(h->width)*count+UR_STRIDE(h->width)*s,f->pads+UR_STRIDE(h->width)*s,UR_STRIDE(h->width));
        count++;
    }while(frame-- && count<limit);
    return h->width | ((count?count-1:0)<<6);
}
int ur_merge_packet(UrHistory *h,const uint8_t *packet) {
    uint32_t frame=ur_get32(packet+18);
    for(unsigned i=0;i<=(packet[23]>>6);i++,frame--){
        if(frame<h->floor || frame-h->floor>=UR_WINDOW)continue;
        if(!ur_merge(h,frame,packet[22]&15,packet+24+UR_PAD_BYTES(h->width)*i))return 0;
    }
    return 1;
}

/* =========================================================================
 * UzeNet Unified Wire Protocol v3 (UV3) implementation
 * ========================================================================= */
static int uv3_legacy_to_rec(uint8_t legacy_type,uint8_t flags,
                             uint32_t frame,uint8_t mask,uint8_t width,const uint8_t *pads,
                             uint8_t *out_type,uint8_t *out_data,uint8_t *out_len) {
    uint8_t z[32];
    const uint8_t *src=pads?pads:z;
    if(!pads)memset(z,0,sizeof z);
    switch(legacy_type){
    case UR_HELLO:
        *out_type=UV3_REC_HELLO;out_data[0]=width;*out_len=1;return 1;
    case UR_CHALLENGE:
        *out_type=UV3_REC_CHALLENGE;memcpy(out_data,src,8);*out_len=8;return 1;
    case UR_CONFIRM:
        *out_type=UV3_REC_CONFIRM;memcpy(out_data,src,8);*out_len=8;return 1;
    case UR_BOUND:
        *out_type=UV3_REC_BOUND;*out_len=0;return 1;
    case UR_READY:
        *out_type=UV3_REC_READY;*out_len=0;return 1;
    case UR_PING:
        *out_type=UV3_REC_PING;*out_len=0;return 1;
    case UR_LEAVE:
        *out_type=UV3_REC_LEAVE;*out_len=0;return 1;
    case UR_END:
        *out_type=UV3_REC_END;*out_len=0;return 1;
    case UR_ERROR:
        *out_type=UV3_REC_ERROR;ur_put32(out_data,frame);out_data[4]=src[0];*out_len=5;return 1;
    case UR_INPUT:
    case UR_INPUT_DIRECT:
    case UR_FRAME:
    case UD_INPUT:{
        unsigned bytes=UR_PAYLOAD(legacy_type,width);
        if(bytes>32 || (width&63)<1 || (width&63)>4 || ((width&63)>2 && (width>>6)))return 0;
        *out_type=(legacy_type==UR_FRAME)?UV3_REC_FRAME:
                  (legacy_type==UR_INPUT_DIRECT)?UV3_REC_INPUT_DIRECT:UV3_REC_INPUT;
        ur_put32(out_data,frame);out_data[4]=mask;out_data[5]=width;
        memcpy(out_data+6,src,bytes);*out_len=(uint8_t)(6u+bytes);return 1;
    }
    case UR_FETCH:
        *out_type=UV3_REC_FETCH;ur_put32(out_data,frame);*out_len=4;return 1;
    case UR_RELEASE:
        *out_type=UV3_REC_RELEASE;ur_put32(out_data,frame);*out_len=4;return 1;
    case UR_RELEASED:
        *out_type=UV3_REC_RELEASED;ur_put32(out_data,frame);*out_len=4;return 1;
    case UR_PACE:
    case UR_PACE_FROM:
    case UD_PACE:
        *out_type=UV3_REC_PACE;ur_put32(out_data,frame);out_data[4]=mask;memcpy(out_data+5,src,8);*out_len=13;return 1;
    case UR_PACE_REPLY:
    case UR_PACE_REPLY_FROM:
    case UD_PACE_REPLY:
        *out_type=UV3_REC_PACE_REPLY;ur_put32(out_data,frame);out_data[4]=mask;memcpy(out_data+5,src,8);*out_len=13;return 1;
    case UD_PUNCH:
        *out_type=UV3_REC_PUNCH;ur_put32(out_data,frame);*out_len=4;return 1;
    case UD_PONG:
        *out_type=UV3_REC_PONG;ur_put32(out_data,frame);*out_len=4;return 1;
    case UR_OOB:
    case UR_OOB_FROM:
    case UD_OOB:{
        if(!(flags&UV3_FLAG_OOB))return 0;
        unsigned dlen=24;
        while(dlen>0 && src[8+dlen-1]==0)dlen--;
        *out_type=UV3_REC_OOB;ur_put32(out_data,frame);out_data[4]=mask;
        memcpy(out_data+5,src,8+dlen);*out_len=(uint8_t)(13u+dlen);return 1;
    }
    case UR_OOB_ACK:
    case UR_OOB_ACK_FROM:
    case UD_OOB_ACK:
        if(!(flags&UV3_FLAG_OOB))return 0;
        *out_type=UV3_REC_OOB_ACK;ur_put32(out_data,frame);out_data[4]=mask;
        memcpy(out_data+5,src,8);*out_len=13;return 1;
    case UR_LOBBY_REQUEST:
        *out_type=UV3_REC_LOBBY_REQ;ur_put32(out_data,frame);memcpy(out_data+4,src,8);*out_len=12;return 1;
    case UR_ROSTER:
        *out_type=UV3_REC_ROSTER;ur_put32(out_data,frame);memcpy(out_data+4,src,8);*out_len=12;return 1;
    case UR_ADMIT:
        *out_type=UV3_REC_ADMIT;ur_put32(out_data,frame);out_data[4]=mask;*out_len=5;return 1;
    case 15: /* UR_RECOVERY_REQUEST */
        *out_type=UV3_REC_RECOVERY_REQ;memcpy(out_data,src,8);*out_len=8;return 1;
    case 0x8d: /* UR_RECOVERY_STATUS */
        *out_type=UV3_REC_RECOVERY_STATUS;memcpy(out_data,src,8);*out_len=8;return 1;
    case UN_JNB_ARENA_STATE:
        *out_type=UV3_REC_ARENA_STATE;ur_put32(out_data,frame);memcpy(out_data+4,src,16);*out_len=20;return 1;
    default:
        return 0;
    }
}

int uv3_seal_fields(uint8_t *out,const uint8_t key[32],uint8_t flags,
                    const uint8_t match[8],uint8_t peer,uint8_t legacy_type,uint32_t seq,
                    uint32_t frame,uint8_t mask,uint8_t width,const uint8_t *pads,
                    const uint8_t *voice_rec,uint8_t voice_len) {
    uint8_t rec_type=0,rec_len=0,rec_data[48];
    if(!out || !key || !match || peer>=4 || !seq || (flags&UV3_FLAG_VOICE_ONLY))return 0;
    if((flags&UV3_FLAG_DIRECT) && (flags&UV3_FLAG_S2C))return 0;
    if(!uv3_legacy_to_rec(legacy_type,flags,frame,mask,width,pads,&rec_type,rec_data,&rec_len))return 0;
    unsigned has_voice=(voice_rec && voice_len>=UV3_VOICE_HDR_SIZE && voice_len<=UV3_VOICE_MAX_REC && !(flags&UV3_FLAG_OOB))?1u:0u;
    size_t body=UV3_HEADER_SIZE+2u+rec_len+(has_voice?(2u+voice_len):0u);
    if(body+UV3_MAC_SIZE>UV3_PACKET_MAX)return 0;
    uint8_t hdr0=(uint8_t)(UV3_VERSION_BITS|(peer<<UV3_PEER_SHIFT)|(flags&0x0Fu));
    out[0]=hdr0;
    out[1]=has_voice?UV3_F2_HAS_VOICE:0u;
    memcpy(out+2,match,4);
    ur_put32(out+6,seq);
    size_t pos=UV3_HEADER_SIZE;
    out[pos++]=rec_type;out[pos++]=rec_len;
    if(rec_len){memcpy(out+pos,rec_data,rec_len);pos+=rec_len;}
    if(has_voice){
        out[pos++]=UV3_REC_VOICE;out[pos++]=voice_len;
        memcpy(out+pos,voice_rec,voice_len);pos+=voice_len;
    }
    if(!ur_mac(key,uv3_domain(hdr0),out,pos,out+pos))return 0;
    return (int)(pos+UV3_MAC_SIZE);
}

int uv3_seal_voice_only(uint8_t *out,const uint8_t key[32],uint8_t flags,
                        const uint8_t match[8],uint8_t peer,uint32_t seq,
                        const uint8_t *voice_rec,uint8_t voice_len) {
    if(!out || !key || !match || peer>=4 || !seq || !voice_rec)return 0;
    if(voice_len<UV3_VOICE_HDR_SIZE || voice_len>UV3_VOICE_MAX_REC)return 0;
    if((flags&UV3_FLAG_OOB) || ((flags&UV3_FLAG_DIRECT) && (flags&UV3_FLAG_S2C)))return 0;
    size_t body=UV3_HEADER_SIZE+2u+voice_len;
    if(body+UV3_MAC_SIZE>UV3_PACKET_MAX)return 0;
    uint8_t hdr0=(uint8_t)(UV3_VERSION_BITS|(peer<<UV3_PEER_SHIFT)|((flags&0x03u)|UV3_FLAG_VOICE_ONLY));
    out[0]=hdr0;
    out[1]=UV3_F2_HAS_VOICE;
    memcpy(out+2,match,4);
    ur_put32(out+6,seq);
    out[10]=UV3_REC_VOICE;out[11]=voice_len;
    memcpy(out+12,voice_rec,voice_len);
    if(!ur_mac(key,uv3_domain(hdr0),out,body,out+body))return 0;
    return (int)(body+UV3_MAC_SIZE);
}

static int uv3_decode_primary(uint8_t rec_type,const uint8_t *d,uint8_t len,
                              uint8_t flags,uint8_t room_width,UrV3Decoded *out) {
    int s2c=(flags&UV3_FLAG_S2C)!=0;
    int direct=(flags&UV3_FLAG_DIRECT)!=0;
    int oob=(flags&UV3_FLAG_OOB)!=0;
    out->width=room_width;out->mask=0;out->frame=0;memset(out->pads,0,sizeof out->pads);
    if(oob){
        if(rec_type==UV3_REC_OOB){
            if(len<13 || len>37)return 0;
            out->type=direct?UD_OOB:(s2c?UR_OOB_FROM:UR_OOB);
            out->frame=ur_get32(d);out->mask=d[4];out->width=(uint8_t)(room_width|0xc0u);
            memcpy(out->pads,d+5,len-5);return 1;
        }
        if(rec_type==UV3_REC_OOB_ACK){
            if(len!=13)return 0;
            out->type=direct?UD_OOB_ACK:(s2c?UR_OOB_ACK_FROM:UR_OOB_ACK);
            out->frame=ur_get32(d);out->mask=d[4];out->width=room_width;
            memcpy(out->pads,d+5,8);return 1;
        }
        return 0;
    }
    if(direct){
        switch(rec_type){
        case UV3_REC_PUNCH:
            if(len!=4)return 0;
            out->type=UD_PUNCH;out->frame=ur_get32(d);return 1;
        case UV3_REC_PONG:
            if(len!=4)return 0;
            out->type=UD_PONG;out->frame=ur_get32(d);return 1;
        case UV3_REC_INPUT:{
            if(len<14 || len>38)return 0;
            uint8_t w=d[5];unsigned bytes=UR_PAYLOAD(UD_INPUT,w);
            if((w&63)!=room_width || (w&63)<1 || (w&63)>4 || ((w&63)>2 && (w>>6)) || len!=6u+bytes)return 0;
            out->type=UD_INPUT;out->frame=ur_get32(d);out->mask=d[4];out->width=w;
            if((w>>6) && out->frame<(w>>6))return 0;
            memcpy(out->pads,d+6,bytes);return 1;
        }
        case UV3_REC_PACE:
            if(len!=13)return 0;
            out->type=UD_PACE;out->frame=ur_get32(d);out->mask=d[4];memcpy(out->pads,d+5,8);return 1;
        case UV3_REC_PACE_REPLY:
            if(len!=13)return 0;
            out->type=UD_PACE_REPLY;out->frame=ur_get32(d);out->mask=d[4];memcpy(out->pads,d+5,8);return 1;
        default: return 0;
        }
    }
    if(s2c){
        switch(rec_type){
        case UV3_REC_CHALLENGE:
            if(len!=8)return 0;
            out->type=UR_CHALLENGE;memcpy(out->pads,d,8);return 1;
        case UV3_REC_BOUND:
            if(len!=0)return 0;
            out->type=UR_BOUND;return 1;
        case UV3_REC_READY:
            if(len!=0)return 0;
            out->type=UR_READY;return 1;
        case UV3_REC_FRAME:{
            if(len<14 || len>38)return 0;
            uint8_t w=d[5];unsigned bytes=UR_PAYLOAD(UR_FRAME,w);
            if((w&63)!=room_width || (w&63)<1 || (w&63)>4 || ((w&63)>2 && (w>>6)) || len!=6u+bytes)return 0;
            out->type=UR_FRAME;out->frame=ur_get32(d);out->mask=d[4];out->width=w;
            if((w>>6) && out->frame<(w>>6))return 0;
            memcpy(out->pads,d+6,bytes);return 1;
        }
        case UV3_REC_ERROR:
            if(len!=5)return 0;
            out->type=UR_ERROR;out->frame=ur_get32(d);out->pads[0]=d[4];return 1;
        case UV3_REC_END:
            if(len!=0)return 0;
            out->type=UR_END;return 1;
        case UV3_REC_RELEASED:
            if(len!=4)return 0;
            out->type=UR_RELEASED;out->frame=ur_get32(d);return 1;
        case UV3_REC_PACE:
            if(len!=13)return 0;
            out->type=UR_PACE_FROM;out->frame=ur_get32(d);out->mask=d[4];memcpy(out->pads,d+5,8);return 1;
        case UV3_REC_PACE_REPLY:
            if(len!=13)return 0;
            out->type=UR_PACE_REPLY_FROM;out->frame=ur_get32(d);out->mask=d[4];memcpy(out->pads,d+5,8);return 1;
        case UV3_REC_ROSTER:
            if(len!=12)return 0;
            out->type=UR_ROSTER;out->frame=ur_get32(d);memcpy(out->pads,d+4,8);return 1;
        case UV3_REC_RECOVERY_STATUS:
            if(len!=8)return 0;
            out->type=0x8d;memcpy(out->pads,d,8);return 1;
        case UV3_REC_ARENA_STATE:
            if(len!=20)return 0;
            out->type=UN_JNB_ARENA_STATE;out->frame=ur_get32(d);out->width=65;memcpy(out->pads,d+4,16);return 1;
        default: return 0;
        }
    }
    /* C -> S main lane */
    switch(rec_type){
    case UV3_REC_HELLO:
        if(len!=1 || d[0]!=room_width)return 0;
        out->type=UR_HELLO;out->width=d[0];return 1;
    case UV3_REC_CONFIRM:
        if(len!=8)return 0;
        out->type=UR_CONFIRM;memcpy(out->pads,d,8);return 1;
    case UV3_REC_INPUT:
    case UV3_REC_INPUT_DIRECT:{
        if(len<14 || len>38)return 0;
        uint8_t w=d[5];uint8_t lt=(rec_type==UV3_REC_INPUT_DIRECT)?UR_INPUT_DIRECT:UR_INPUT;
        unsigned bytes=UR_PAYLOAD(lt,w);
        if((w&63)!=room_width || (w&63)<1 || (w&63)>4 || ((w&63)>2 && (w>>6)) || len!=6u+bytes)return 0;
        out->type=lt;out->frame=ur_get32(d);out->mask=d[4];out->width=w;
        if((w>>6) && out->frame<(w>>6))return 0;
        memcpy(out->pads,d+6,bytes);return 1;
    }
    case UV3_REC_FETCH:
        if(len!=4)return 0;
        out->type=UR_FETCH;out->frame=ur_get32(d);return 1;
    case UV3_REC_RELEASE:
        if(len!=4)return 0;
        out->type=UR_RELEASE;out->frame=ur_get32(d);return 1;
    case UV3_REC_PING:
        if(len!=0)return 0;
        out->type=UR_PING;return 1;
    case UV3_REC_LEAVE:
        if(len!=0)return 0;
        out->type=UR_LEAVE;return 1;
    case UV3_REC_PACE:
        if(len!=13)return 0;
        out->type=UR_PACE;out->frame=ur_get32(d);out->mask=d[4];memcpy(out->pads,d+5,8);return 1;
    case UV3_REC_PACE_REPLY:
        if(len!=13)return 0;
        out->type=UR_PACE_REPLY;out->frame=ur_get32(d);out->mask=d[4];memcpy(out->pads,d+5,8);return 1;
    case UV3_REC_LOBBY_REQ:
        if(len!=12)return 0;
        out->type=UR_LOBBY_REQUEST;out->frame=ur_get32(d);memcpy(out->pads,d+4,8);return 1;
    case UV3_REC_ADMIT:
        if(len!=5)return 0;
        out->type=UR_ADMIT;out->frame=ur_get32(d);out->mask=d[4];return 1;
    case UV3_REC_RECOVERY_REQ:
        if(len!=8)return 0;
        out->type=15;memcpy(out->pads,d,8);return 1;
    default: return 0;
    }
}

int uv3_open(const uint8_t *p,size_t n,const uint8_t key[32],uint8_t expected_flags,
             const uint8_t match[8],uint8_t room_width,UrReplay *replay,UrV3Decoded *out) {
    uint8_t tag[16],diff=0;
    if(!p || !key || !match || !out || !uv3_is_packet(p,n))return 0;
    uint8_t hdr0=p[0],flags=(uint8_t)(hdr0&0x0Fu);
    if(flags!=expected_flags)return 0;
    if((p[1]&(uint8_t)~UV3_F2_HAS_VOICE)!=0)return 0;
    if(memcmp(p+2,match,4)!=0)return 0;
    uint32_t seq=ur_get32(p+6);
    if(!seq)return 0;
    size_t body=n-UV3_MAC_SIZE;
    if(!ur_mac(key,uv3_domain(hdr0),p,body,tag))return 0;
    for(unsigned i=0;i<16;i++)diff|=(uint8_t)(tag[i]^p[body+i]);
    if(diff)return 0;

    memset(out,0,sizeof *out);
    out->peer=uv3_peer(hdr0);
    out->flags=flags;
    out->seq=seq;
    size_t pos=UV3_HEADER_SIZE;
    int voice_only=(flags&UV3_FLAG_VOICE_ONLY)!=0;
    while(pos<body){
        if(pos+2u>body)return 0;
        uint8_t rt=p[pos],rl=p[pos+1];
        pos+=2u;
        if(pos+rl>body)return 0;
        if(rt==UV3_REC_VOICE){
            if(out->has_voice || (flags&UV3_FLAG_OOB) || rl<UV3_VOICE_HDR_SIZE || rl>UV3_VOICE_MAX_REC)return 0;
            out->has_voice=1;out->voice=p+pos;out->voice_len=rl;
        }else{
            if(voice_only || out->has_primary)return 0;
            if(!uv3_decode_primary(rt,p+pos,rl,flags,room_width,out))return 0;
            out->has_primary=1;
        }
        pos+=rl;
    }
    if(voice_only){
        if(!out->has_voice || out->has_primary)return 0;
    }else{
        if(!out->has_primary)return 0;
    }
    if(out->has_voice != ((p[1]&UV3_F2_HAS_VOICE)!=0))return 0;
    if(replay && !ur_replay(replay,seq))return 0;
    return 1;
}

size_t uv3_to_legacy_view(const UrV3Decoded *m,const uint8_t match[8],uint8_t view[UR_PACKET_MAX]) {
    if(!m || !match || !view || !m->has_primary)return 0;
    unsigned bytes=UR_PAYLOAD(m->type,m->width);
    if(bytes>32 || 40u+bytes>UR_PACKET_MAX)return 0;
    memset(view,0,40u+bytes);
    memcpy(view,"UNR2",4);
    view[4]=m->type;view[5]=m->peer;
    memcpy(view+6,match,8);
    ur_put32(view+14,m->seq);
    ur_put32(view+18,m->frame);
    view[22]=m->mask;view[23]=m->width;
    memcpy(view+24,m->pads,bytes);
    return 40u+bytes;
}

uint8_t uv3_pack_voice_from_uv(const uint8_t *uv_pkt,uint16_t uv_len,uint8_t out[UV3_VOICE_MAX_REC]) {
    if(!uv_pkt || !out || uv_len<14u)return 0;
    if(uv_pkt[0]!=0x55u || uv_pkt[1]!=0x56u)return 0;
    uint8_t plen=uv_pkt[13];
    if((uint16_t)14u+(uint16_t)plen>uv_len || plen>UV3_VOICE_MAX_AUDIO)return 0;
    memcpy(out,uv_pkt+6,UV3_VOICE_HDR_SIZE);
    if(plen)memcpy(out+UV3_VOICE_HDR_SIZE,uv_pkt+14,plen);
    return (uint8_t)(UV3_VOICE_HDR_SIZE+plen);
}

uint16_t uv3_unpack_voice_to_uv(const uint8_t *rec,uint8_t rec_len,uint32_t room_id,uint8_t *out,uint16_t cap) {
    if(!rec || !out || rec_len<UV3_VOICE_HDR_SIZE || rec_len>UV3_VOICE_MAX_REC)return 0;
    uint8_t plen=(uint8_t)(rec_len-UV3_VOICE_HDR_SIZE);
    if((uint16_t)14u+(uint16_t)plen>cap)return 0;
    out[0]=0x55u;out[1]=0x56u;
    ur_put32(out+2,room_id);
    memcpy(out+6,rec,UV3_VOICE_HDR_SIZE);
    out[13]=plen;
    if(plen)memcpy(out+14,rec+UV3_VOICE_HDR_SIZE,plen);
    return (uint16_t)(14u+plen);
}
