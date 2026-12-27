#include "un_game.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static uint8_t wire[UN_ENCODED_MAX];static unsigned used;
void un_put(uint8_t b){assert(used<sizeof(wire));wire[used++]=b;}
static UnRx reply;
static void cmd(UrGame *g,UrClient *c,uint8_t type,const uint8_t *p,uint8_t n,int ok,uint32_t now){
    used=0;assert(ug_command(g,c,type,p,n,now));memset(&reply,0,sizeof(reply));unsigned got=0;
    for(unsigned i=0;i<used;i++){unsigned k=un_receive(&reply,wire[i]);if(k)got=k;}
    assert(got && reply.data[0]==(ok?(type|128):UN_ERROR));
}
static void init(UrClient *c,unsigned i,unsigned count,uint32_t now){
    uc_reset(c);assert(ur_history_init(&c->history,(1u<<count)-1,1u<<i,2));
    c->state=UC_READY;c->protocol=UR_PROFILE_REDUNDANT;c->peer=i;c->match[0]=5;
    c->endpoint[0]=127;c->endpoint[4]=99;up_begin(c,0,now);
    for(unsigned j=0;j<count;j++)if(j!=i){
        UrPeer *p=&c->peers[j];p->known=p->active=1;p->mask=1u<<j;p->last_ok=now;
        p->address[0]=127;p->address[4]=j+1;
    }
}
static void units(void){
    UrClient c,before;UrGame g;uint32_t now=1000;uint8_t tick[5]={0},play[5]={0},payload[8]={1};
    init(&c,0,2,now);ug_reset(&g);cmd(&g,&c,UN_PLAY,play,5,1,now);
    cmd(&g,&c,UN_TICK,tick,5,1,now);assert(!(reply.data[2]&UN_FRAME_RUN));
    before=c;tick[0]=tick[2]=1;cmd(&g,&c,UN_TICK,tick,5,0,now);assert(!memcmp(&c,&before,sizeof(c)));
    tick[0]=tick[2]=0;
    /* Actual input delivery/copying does not establish peer simulation time. */
    uint8_t pads[8]={0};assert(ur_merge(&c.history,0,2,pads));uint8_t read=1;
    cmd(&g,&c,UN_READ,&read,1,1,now);assert(!c.pace.frame && !c.pace.granted && !(reply.data[2]&UN_FRAME_RUN));
    assert(up_receive(&c,1,2,0,0,payload,now));
    cmd(&g,&c,UN_TICK,tick,5,1,now);assert(reply.data[2]==(3|UN_FRAME_RUN));
    /* A lost RUN can be retried after progress telemetry becomes stale. */
    cmd(&g,&c,UN_TICK,tick,5,1,now+2000);assert(reply.data[2]&UN_FRAME_RUN);
    tick[0]=tick[1]=tick[2]=1;cmd(&g,&c,UN_TICK,tick,5,1,now+2000);
    assert(c.pace.frame==1 && !(reply.data[2]&UN_FRAME_RUN));
    before=c;tick[2]=2;cmd(&g,&c,UN_TICK,tick,5,0,now+2000);assert(!memcmp(&c,&before,sizeof(c)));
    /* READ/push, repeat PLAY, UART wrap and local input lead cannot bypass WAIT. */
    read=2;cmd(&g,&c,UN_READ,&read,1,1,now+2000);assert(c.pace.frame==1 && !c.pace.granted);
    cmd(&g,&c,UN_PLAY,play,5,1,now+2000);assert(c.pace.frame==1 && !c.pace.granted);
    play[1]=1;cmd(&g,&c,UN_PLAY,play,5,0,now+2000);
    tick[2]=1;tick[0]=UP_INPUT_LEAD+2;cmd(&g,&c,UN_TICK,tick,5,0,now+2000);
    /* Signed midpoint, no synchronized clocks; reject mismatched echoes. */
    init(&c,0,2,now);UpPeer *p=&c.pace.peer[1];c.pace.frame=100;
    p->token=7;p->sent_frame=96;p->sent_at=now;ur_put32(payload,7);ur_put32(payload+4,95);
    assert(!up_receive(&c,1,2,1,98,payload,now+40));
    ur_put32(payload+4,96);assert(up_receive(&c,1,2,1,98,payload,now+40));
    assert(p->samples==1 && p->lead==0 && p->rtt==40 && !p->jitter);
    assert(!up_receive(&c,1,2,1,98,payload,now+41));
    p->token=8;p->retries=1;ur_put32(payload,8);
    assert(up_receive(&c,1,2,1,99,payload,now+50) && p->samples==1);
    assert(p->rtt==40 && !p->jitter); /* ambiguous retransmit RTT excluded */
    p->token=9;p->retries=0;p->sent_at=now+100;ur_put32(payload,9);
    assert(up_receive(&c,1,2,1,100,payload,now+180));
    assert(p->samples==2 && p->rtt==45 && p->jitter==10);
    /* Soft correction lasts a local tick; a hard-stalled peer cannot wrap storage. */
    p->samples=4;p->lead=3*256;p->frame=100;p->seen_at=now+50;c.pace.correct_at=now-250;
    assert(!up_run(&c,now+50));assert(c.pace.pause_ms==17);
    assert(!up_run(&c,now+66));assert(up_run(&c,now+67));
    c.pace.granted=0;c.pace.frame=p->frame+UP_HARD_LEAD;assert(!up_run(&c,now+100));
    assert(!up_valid(&c,c.pace.frame+1));
    /* Four-player completion requires every remote seat, with no overlap. */
    init(&c,0,4,now);memset(payload,0,8);payload[0]=1;
    assert(up_receive(&c,1,2,0,0,payload,now));assert(!up_run(&c,now));
    assert(!up_receive(&c,2,2,0,0,payload,now));
    assert(up_receive(&c,2,12,0,0,payload,now));assert(up_run(&c,now));
    init(&c,0,2,now);assert(!up_run(&c,now+10000) && c.state==UC_FAILED && c.error==14);
    puts("PASS: RUN/WAIT grants, immutable retry, READ isolation, progress validation, midpoint/echo, retransmit exclusion, soft/hard waits and missing-peer failure");
}
static void wire_security(void){
    UrClient a,b;uint8_t packet[UV3_PACKET_MAX],bad[UV3_PACKET_MAX],dest[6],src[6]={127,0,0,0,1,0};
    int n;
    init(&a,0,2,1000);init(&b,1,2,1000);
    assert((n=up_next(&a,1000,packet,dest))>0 && (packet[0]&UV3_FLAG_DIRECT) && packet[UV3_HEADER_SIZE]==UV3_REC_PACE);
    for(int i=0;i<n;i++){
        memcpy(bad,packet,(size_t)n);bad[i]^=1;
        assert(!ud_receive(&b,bad,(size_t)n,src,1005) && !b.pace.peer[0].mask);
    }
    src[4]=99;assert(!ud_receive(&b,packet,(size_t)n,src,1005));src[4]=1;
    assert(ud_receive(&b,packet,(size_t)n,src,1005));assert(!ud_receive(&b,packet,(size_t)n,src,1005));
    assert((n=up_next(&b,1010,packet,dest))>0 && (packet[0]&UV3_FLAG_DIRECT) && packet[UV3_HEADER_SIZE]==UV3_REC_PACE_REPLY);
    src[4]=2;assert(ud_receive(&a,packet,(size_t)n,src,1015));
    assert(a.pace.peer[1].samples==1 && !a.pace.peer[1].token);
    assert(!ud_receive(&a,packet,(size_t)n,src,1016));
    puts("PASS: pacing HMAC tamper, replay, unproven endpoint and response-token protection");
}
static void health_pair(UrClient *a,UrClient *b,uint32_t now){
    init(a,0,2,now);init(b,1,2,now);
    a->pace.peer[1].mask=2;b->pace.peer[0].mask=1;
    memcpy(a->peers[1].candidate,a->peers[1].address,6);
    memcpy(b->peers[0].candidate,b->peers[0].address,6);
}
static void health_request(UrClient *a,uint32_t now,int direct,uint8_t request[UV3_PACKET_MAX]){
    uint8_t dest[6];int n;a->peers[1].active=direct;
    assert((n=up_next(a,now,request,dest))>0);
    assert(request[UV3_HEADER_SIZE]==UV3_REC_PACE && (!!(request[0]&UV3_FLAG_DIRECT))==!!direct);
    a->peers[1].active=1;
}
static int health_reply(UrClient *a,const uint8_t request[UV3_PACKET_MAX],uint32_t now,int direct,uint32_t seq){
    uint8_t packet[UV3_PACKET_MAX],payload[8];
    ur_put32(payload,ur_get32(request+UV3_HEADER_SIZE+7));
    ur_put32(payload+4,ur_get32(request+UV3_HEADER_SIZE+2));
    int n=uv3_seal_fields(packet,direct?a->peers[1].key:a->key,direct?UV3_FLAG_DIRECT:UV3_FLAG_S2C,a->match,
        direct?1:0,direct?UD_PACE_REPLY:UR_PACE_REPLY_FROM,seq,0,direct?2:0x12,2,payload,NULL,0);
    assert(n>0);
    return direct?ud_receive(a,packet,(size_t)n,a->peers[1].address,now):uc_receive(a,packet,(size_t)n,now);
}
static void route_health(void){
    /* Test wire behavior, including a direct reply to a relayed challenge.
     * Repeating a nonce directly must never erase an earlier relay send. */
    const uint32_t origins[]={1000,UINT32_MAX-150};
    const unsigned ages[]={120,299,300,301,1000,1001};
    for(unsigned o=0;o<2;o++)for(unsigned initial=0;initial<2;initial++)
    for(int retry=-1;retry<2;retry++)for(unsigned direct=0;direct<2;direct++)
    for(unsigned k=0;k<sizeof(ages)/sizeof(*ages);k++){
        uint32_t now=origins[o];UrClient a,b;uint8_t request[UV3_PACKET_MAX];
        health_pair(&a,&b,now);health_request(&a,now,initial,request);
        uint32_t nonce=ur_get32(request+UV3_HEADER_SIZE+7);
        if(retry>=0){health_request(&a,now+100,retry,request);assert(ur_get32(request+UV3_HEADER_SIZE+7)==nonce);}
        int accepted=health_reply(&a,request,now+ages[k],direct,1);
        assert(accepted==(ages[k]<=UP_STALE_MS));
        int proof=accepted && initial && retry!=0 && direct && ages[k]<300;
        assert(a.peers[1].last_ok==(proof?now+ages[k]:now));
        if(accepted){
            assert(!health_reply(&a,request,now+ages[k]+1,direct,1)); /* packet replay */
            assert(!health_reply(&a,request,now+ages[k]+1,direct,2)); /* consumed nonce */
            assert(a.peers[1].last_ok==(proof?now+ages[k]:now));
        }
    }
    /* Incorrect echoes/nonces, authentication, source and inbound-only
     * traffic cannot keep a broken outbound path alive. */
    UrClient a,b;uint8_t request[UV3_PACKET_MAX],packet[UV3_PACKET_MAX],payload[8]={0},dest[6],source[6];
    int n;
    health_pair(&a,&b,1000);health_request(&a,1000,1,request);
    for(unsigned bad=0;bad<6;bad++){
        ur_put32(payload,ur_get32(request+UV3_HEADER_SIZE+7)+(bad==0));
        ur_put32(payload+4,ur_get32(request+UV3_HEADER_SIZE+2)+(bad==1));
        n=uv3_seal_fields(packet,a.peers[1].key,UV3_FLAG_DIRECT,a.match,1,UD_PACE_REPLY,bad+1,
            bad==2?0xffffffc0UL:0,bad==3?1:2,2,payload,NULL,0);
        assert(n>0);
        memcpy(source,a.peers[1].address,6);
        if(bad==4)packet[n-1]^=1;
        if(bad==5)source[4]++;
        assert(!ud_receive(&a,packet,(size_t)n,source,1100+bad) && a.peers[1].last_ok==1000);
    }
    assert(health_reply(&a,request,1120,1,7));assert(a.peers[1].last_ok==1120);
    for(unsigned t=1200;t<=1500;t+=100){
        ur_put32(payload,t);ur_put32(payload+4,0);
        n=uv3_seal_fields(packet,a.peers[1].key,UV3_FLAG_DIRECT,a.match,1,UD_PACE,t,0,2,2,payload,NULL,0);
        assert(n>0 && ud_receive(&a,packet,(size_t)n,a.peers[1].address,t));
        memset(payload,0,8);
        n=uv3_seal_fields(packet,a.peers[1].key,UV3_FLAG_DIRECT,a.match,1,UD_INPUT,t+1,0,2,2,payload,NULL,0);
        assert(n>0 && ud_receive(&a,packet,(size_t)n,a.peers[1].address,t));
    }
    assert(a.peers[1].last_ok==1120 && !ud_mask(&a,1500));
    /* A fresh direct-only proof can finish just after an older proof expires. */
    health_pair(&a,&b,1000);health_request(&a,1250,1,request);
    assert(!ud_mask(&a,1300));assert(health_reply(&a,request,1310,1,1));
    assert(ud_mask(&a,1310)==2);
    /* A new validated address invalidates an outstanding old-address proof.
     * New challenges after it completes may establish health normally. */
    health_pair(&a,&b,1000);health_request(&a,1000,1,request);
    a.peers[1].candidate[4]=9;a.peers[1].token=77;a.peers[1].probe_at=1050;
    n=uv3_seal_fields(packet,a.peers[1].key,UV3_FLAG_DIRECT,a.match,1,UD_PONG,1,77,0,2,0,NULL,0);
    assert(n>0 && ud_receive(&a,packet,(size_t)n,a.peers[1].candidate,1060));
    assert(health_reply(&a,request,1080,1,2) && a.peers[1].last_ok==1060);
    health_request(&a,1100,1,request);
    assert(health_reply(&a,request,1120,1,3) && a.peers[1].last_ok==1120);
    /* START/PLAY and ready/drop-in transitions can restart pacing while the
     * authenticated peer session is unchanged. Never reuse a live nonce. */
    health_pair(&a,&b,1000);health_request(&a,1000,1,request);
    up_begin(&a,0,1010);a.pace.peer[1].mask=2;
    uint8_t fresh[UV3_PACKET_MAX];health_request(&a,1010,1,fresh);
    assert(!health_reply(&a,request,1020,1,1) && a.peers[1].last_ok==1000);
    assert(health_reply(&a,fresh,1025,1,2) && a.peers[1].last_ok==1025);
    a.pace.serial=UINT32_MAX;up_begin(&a,0,1030);a.pace.peer[1].mask=2;
    assert(!up_next(&a,1030,packet,dest) && a.state==UC_FAILED && a.error==9);
    /* No punch replies at all: regular authenticated bidirectional pacing
     * alone keeps an established route usable, across local clock rollover. */
    for(unsigned o=0;o<2;o++){
        uint32_t now=origins[o];health_pair(&a,&b,now);
        for(unsigned elapsed=0;elapsed<5000;elapsed+=100){
            assert((n=up_next(&a,now+elapsed,packet,dest))>0 && (packet[0]&UV3_FLAG_DIRECT) && packet[UV3_HEADER_SIZE]==UV3_REC_PACE);
            assert(ud_receive(&b,packet,(size_t)n,b.peers[0].address,now+elapsed+5));
            assert((n=up_next(&b,now+elapsed+10,packet,dest))>0 && (packet[0]&UV3_FLAG_DIRECT) && packet[UV3_HEADER_SIZE]==UV3_REC_PACE_REPLY);
            assert(ud_receive(&a,packet,(size_t)n,a.peers[1].address,now+elapsed+15));
            assert((n=up_next(&b,now+elapsed+20,packet,dest))>0 && (packet[0]&UV3_FLAG_DIRECT) && packet[UV3_HEADER_SIZE]==UV3_REC_PACE);
            assert(ud_receive(&a,packet,(size_t)n,a.peers[1].address,now+elapsed+25));
            assert((n=up_next(&a,now+elapsed+30,packet,dest))>0 && (packet[0]&UV3_FLAG_DIRECT) && packet[UV3_HEADER_SIZE]==UV3_REC_PACE_REPLY);
            assert(ud_receive(&b,packet,(size_t)n,b.peers[0].address,now+elapsed+35));
            assert(ud_mask(&a,now+elapsed+50)==2 && ud_mask(&b,now+elapsed+50)==1);
        }
    }
    printf("PASS: direct pacing route proofs, relay/mixed retries, age/replay/token/source/endpoint guards, inbound-only expiry, timer wrap; UpPeer=%zu UrClient=%zu bytes\n",sizeof(UpPeer),sizeof(UrClient));
}
typedef struct {uint32_t due;unsigned source,target;int direct;size_t len;uint8_t data[UV3_PACKET_MAX];} Delivery;
static Delivery pending[1024];static unsigned pending_count;static uint32_t rng=7;
static unsigned random_value(void){rng=rng*1664525u+1013904223u;return rng;}
static void simulation(const char *name,unsigned count,int jitter,int loss,int relay,int stall,uint32_t origin){
    UrClient c[4];UrReplay server_rx[4]={{0}};uint32_t server_seq[4]={0};
    uint32_t completed[4]={0},waits[4]={0},next[4]={0};unsigned maxgap=0;
    /* Millionths of a second: actual 60.00 vs 59.94, also differing four-way clocks. */
    const uint32_t period[4]={16667,16683,16670,16675};
    pending_count=0;
    for(unsigned i=0;i<count;i++)init(&c[i],i,count,origin);
    uint32_t duration=stall?30000:300000;
    for(uint32_t t=0;t<duration;t++){
        uint32_t now=origin+t;
        for(unsigned k=0;k<pending_count;){
            Delivery d=pending[k];if(d.due>t){k++;continue;}
            pending[k]=pending[--pending_count];
            if(d.direct){uint8_t address[6]={127,0,0,0,d.source+1,0};(void)ud_receive(&c[d.target],d.data,d.len,address,now);}
            else (void)uc_receive(&c[d.target],d.data,d.len,now);
        }
        for(unsigned i=0;i<count;i++){
            for(unsigned j=0;j<count;j++)c[i].peers[j].last_ok=now;
            if(t*1000>=next[i]){
                next[i]+=period[i];
                if(!(stall && i==1 && t>=5000 && t<10000)){
                    assert(up_valid(&c[i],completed[i]));up_advance(&c[i],completed[i],now);
                    if(up_run(&c[i],now))completed[i]++;else waits[i]++;
                }
            }
            if(relay || (t>=100000 && t<102000))for(unsigned j=0;j<count;j++)c[i].peers[j].active=0;
            else for(unsigned j=0;j<count;j++)if(j!=i)c[i].peers[j].active=1;
            uint8_t packet[UV3_PACKET_MAX],address[6];int n=up_next(&c[i],now,packet,address);
            if(n<=0)continue;
            unsigned target;int direct=(packet[0]&UV3_FLAG_DIRECT)!=0;
            if(direct)target=address[4]-1;
            else{
                UrV3Decoded dec;
                assert(uv3_open(packet,(size_t)n,c[i].key,0u,c[i].match,c[i].history.width,&server_rx[i],&dec));
                target=(unsigned)__builtin_ctz(dec.mask);
                if(target>=count)continue;
                uint8_t forwarded[UV3_PACKET_MAX];
                n=uv3_seal_fields(forwarded,c[target].key,UV3_FLAG_S2C,c[target].match,target,
                    dec.type==UR_PACE?UR_PACE_FROM:UR_PACE_REPLY_FROM,++server_seq[target],
                    dec.frame,(uint8_t)((i<<4)|c[i].history.local),c[i].history.width,dec.pads,NULL,0);
                assert(n>0);
                memcpy(packet,forwarded,(size_t)n);
            }
            if(target>=count || (loss && random_value()%17==0))continue;
            assert(pending_count<1024);Delivery *d=&pending[pending_count++];
            d->source=i;d->target=target;d->direct=direct;d->len=(size_t)n;
            d->due=t+(relay?20:5)+(jitter?random_value()%31:0);memcpy(d->data,packet,(size_t)n);
        }
        uint32_t lo=completed[0],hi=lo;
        for(unsigned i=1;i<count;i++){if(completed[i]<lo)lo=completed[i];if(completed[i]>hi)hi=completed[i];}
        if(hi-lo>maxgap)maxgap=hi-lo;
        assert(hi-lo<=UP_HARD_LEAD+1);
        if(stall && t==9999)assert(completed[0]-completed[1]<=UP_HARD_LEAD+1);
    }
    for(unsigned i=0;i<count;i++)assert(c[i].state==UC_READY && completed[i]>(stall?1300:17500));
    if(!stall){assert(waits[0]>10);assert(abs((int)completed[0]-(int)completed[1])<8);}
    printf("PASS: %s, %u ms, completed %u/%u, waits %u/%u, max lead %u, history bound %u\n",
        name,duration,completed[0],completed[1],waits[0],waits[1],maxgap,UP_HARD_LEAD);
}
int main(void){
    units();
    wire_security();
    route_health();
    simulation("two peers, clock drift, direct then relay recovery",2,0,0,0,0,1000);
    simulation("two peers, jitter/loss, relay only",2,1,1,1,0,1000);
    simulation("four peers, jitter/loss, timer wrap",4,1,1,0,0,0xfffff000u);
    simulation("stalled AVR, networking alive, resume",2,1,1,1,1,1000);
    return 0;
}
