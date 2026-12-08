#include "un_client.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void init(UrClient *c,unsigned peer,unsigned total) {
    uint8_t cfg[19]={0},nonce[4]={1},request[25],t[68]={0};
    cfg[16]=1;cfg[17]=(uint8_t)total;cfg[18]=2;uc_reset(c);assert(uc_begin(c,cfg,nonce,1000,request));
    memcpy(t,"UNCT",4);t[4]=UR_PROFILE;memcpy(t+6,nonce,4);t[10]=99;t[22]=(uint8_t)peer;
    t[23]=(uint8_t)(1u<<peer);t[24]=(uint8_t)((1u<<total)-1);t[25]=2;t[26]=127;t[29]=1;t[30]=1;
    memset(t+32,42,32);ur_put32(t+64,3600);assert(uc_ticket(c,t,1000));c->state=UC_READY;
}
static void address(unsigned i,uint8_t out[6]) {uint8_t a[6]={127,0,0,1,0,0};memcpy(out,a,6);out[4]=(uint8_t)(10+i);}
static void offer(UrClient *c,unsigned other) {
    uint8_t t[68]={0};memcpy(t,"UNCP",4);t[4]=1;t[6]=(uint8_t)other;t[7]=c->peer;
    memcpy(t+8,c->match,8);t[16]=(uint8_t)(1u<<other);t[17]=2;address(other,t+18);ur_put32(t+30,1);
    memset(t+34,1+(c->peer<other?16*c->peer+other:16*other+c->peer),32);assert(ud_offer(c,t,1000));
}
static void pump(UrClient *c,unsigned count,uint32_t now) {
    uint8_t p[48],dst[6],src[6];
    for(unsigned i=0;i<count;i++)for(unsigned j=0;j<count;j++)if(i!=j && ud_next(&c[i],j,now,p,dst)){
        address(i,src);assert(ud_receive(&c[j],p,48,src,now));
    }
}
int main(void) {
    UrClient c[4];uint8_t p[48],q[48],d[6],a[6],pads[8]={0x12,0x34};
    for(unsigned i=0;i<4;i++){init(&c[i],i,4);for(unsigned j=0;j<4;j++)if(i!=j)offer(&c[i],j);}
    for(uint32_t now=1000;now<1150;now+=5)pump(c,4,now);
    for(unsigned i=0;i<4;i++)assert(ud_mask(&c[i],1150)==(15u^(1u<<i)));
    assert(uc_submit(&c[0],0,pads));assert(c[0].history.frames[0].mask==1 && c[0].history.frames[0].pending);
    assert(uc_next(&c[0],1150,p) && p[4]==UR_INPUT_DIRECT && p[22]==0xe1);
    assert(ud_input(&c[0],1,p,1150,q,d));address(0,a);
    for(unsigned i=0;i<48;i++){uint8_t bad[48];memcpy(bad,q,48);bad[i]^=1;assert(!ud_receive(&c[1],bad,48,a,1150));}
    a[4]=99;assert(!ud_receive(&c[1],q,48,a,1150));address(0,a);
    assert(ud_receive(&c[1],q,48,a,1150));assert(!ud_receive(&c[1],q,48,a,1150));
    assert(c[1].history.frames[0].mask==1 && !memcmp(c[1].history.frames[0].pads,pads,8));
    /* A third participant lacks the key for 0->1; reversing the direction
     * also cannot turn a packet into a valid input. */
    assert(ur_seal(q,c[1].peers[2].key,2,c[0].match,0,UD_INPUT,999,0,1,2,pads));
    assert(!ud_receive(&c[1],q,48,a,1150));
    assert(ur_seal(q,c[1].peers[0].key,3,c[0].match,0,UD_INPUT,999,0,1,2,pads));
    assert(!ud_receive(&c[1],q,48,a,1150));
    /* A validly authenticated contradictory input ends the match. */
    p[24]^=1;assert(ud_input(&c[0],1,p,1150,q,d));assert(!ud_receive(&c[1],q,48,a,1150));
    assert(c[1].state==UC_FAILED && c[1].error==7);
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<32;j++)assert(!c[1].peers[i].key[j]);
    /* Direct routes expire independently; the same input API falls back. */
    assert(!ud_mask(&c[0],1500));assert(uc_next(&c[0],1500,p) && p[4]==UR_INPUT && p[22]==1);
    /* The game can consume actual peer input before the relay replies, but
     * release must not free an unacknowledged local recovery copy. */
    init(&c[0],0,2);init(&c[1],1,2);offer(&c[0],1);offer(&c[1],0);
    for(uint32_t now=1000;now<1150;now+=5)pump(c,2,now);
    assert(uc_submit(&c[0],0,pads));uint8_t remote[8]={0,0,7,8};assert(uc_submit(&c[1],0,remote));
    assert(uc_next(&c[1],1150,p));assert(ud_input(&c[1],0,p,1150,q,d));address(1,a);
    assert(ud_receive(&c[0],q,48,a,1150));assert(uc_fetch(&c[0],0)->mask==3);
    assert(uc_release(&c[0],1) && c[0].released==1 && c[0].history.floor==0);
    assert(uc_next(&c[0],1150,p) && ur_get32(p+18)==0 && (p[4]==UR_INPUT_DIRECT || p[4]==UR_INPUT));
    assert(!uc_submit(&c[0],64,pads)); /* retention window has not advanced */
    assert(ur_seal(q,c[0].key,1,c[0].match,0,UR_FRAME,1,0,1,2,pads));
    assert(uc_receive(&c[0],q,48,1155));(void)uc_next(&c[0],1160,p);
    assert(c[0].history.floor==1 && uc_submit(&c[0],64,pads));
    puts("PASS: four-peer authenticated paths, tamper/replay/source/direction/seat isolation, conflicting input failure, route expiry and release-before-upload-ACK retention");
    return 0;
}
