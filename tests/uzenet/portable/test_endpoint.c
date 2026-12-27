#include "un_endpoint.h"
#include "un_scores.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
/* PE/COFF does not resolve the ELF weak default across translation units. */
int us_profile_read(uint8_t local,uint8_t text[US_NAME_MAX]){(void)local;(void)text;return -1;}
#endif
static UnEndpoint e;static UrClient c;static UrGame g;static uint8_t wire[54],last[24];
static unsigned used,starts,start_not_ready_left;static uint8_t tag,last_n;static UnRx rx;
static uint8_t score_tls_pending_left,score_reply_ready,score_empty_board;
void un_put(uint8_t b){assert(used<54);wire[used++]=b;}
uint8_t ue_start(const uint8_t p[19],uint32_t now){
    assert(!(p[18]&UE_DEFER));(void)now;starts++;
    if(start_not_ready_left){start_not_ready_left--;return UE_NOT_READY;}
    memcpy(c.config,p,19);c.state=UC_TICKET;return 0;
}
uint8_t ue_scores(const uint8_t *p,uint8_t n,uint32_t now,uint8_t out[22]){
    (void)now;
    if(!n)return 0;
    uint8_t op=(p[0]&USCORE_SUBMIT24)?p[0]:(uint8_t)(p[0]&(uint8_t)~USCORE_WAIT);
    if(op==USCORE_SUBMIT || op==USCORE_TOP){
        if(score_tls_pending_left){score_tls_pending_left--;out[0]=USCORE_PENDING;return 1;}
        out[0]=USCORE_PENDING;ur_put32(out+1,77u);return 5;
    }
    if(op==USCORE_STATUS){
        out[0]=score_reply_ready?USCORE_OK:USCORE_PENDING;
        out[1]=0;ur_put32(out+2,1234u);out[6]=3u;out[7]=0u;return 8;
    }
    if(op==USCORE_READ){
        if(!score_reply_ready){out[0]=USCORE_PENDING;return 1;}
        uint8_t idx=(n==6)?p[5]:p[1];
        if(score_empty_board || idx>=2u){out[0]=USCORE_EMPTY;out[1]=score_empty_board?0u:2u;out[2]=idx;return 3;}
        out[0]=USCORE_OK;out[1]=2u;out[2]=idx;out[3]=(uint8_t)(idx+1u);
        ur_put32(out+4,idx?500u:1000u);out[8]=4u;
        memcpy(out+9,idx?"dave":"hero",4);return 13;
    }
    return 0;
}
static unsigned decode(void){unsigned n=0;memset(&rx,0,sizeof(rx));for(unsigned i=0;i<used;i++){unsigned k=un_receive(&rx,wire[i]);if(k)n=k;}assert(n>=3 && rx.data[0]==UE_REPLY);return n;}
static unsigned request(uint8_t op,const uint8_t *p,uint8_t n,uint32_t now){
    last[0]=++tag;last[1]=op;if(n)memcpy(last+2,p,n);last_n=n+2;
    used=0;ue_command(&e,&g,&c,last,last_n,now);return decode();
}
static void retry(uint32_t now){
    uint8_t old[54];unsigned n=used;memcpy(old,wire,n);used=0;
    ue_command(&e,&g,&c,last,last_n,now);assert(n==used && !memcmp(old,wire,n));decode();
}
static void setup(unsigned all,unsigned local,unsigned width){
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=starts=0;
    uint8_t cfg[21]={0};request(UE_START,cfg,21,0);retry(10);assert(starts==1 && !e.running);
    assert(ur_history_init(&c.history,all,local,width));c.state=UC_READY;
    request(UE_POLL,0,0,20);assert(rx.data[2]==UE_OK && e.running);
    for(unsigned s=0;s<4;s++)if((all&~local)&(1u<<s)){
        c.pace.peer[s].mask=1u<<s;c.peers[s].known=1;c.peers[s].mask=1u<<s;
    }
}
static uint16_t value(unsigned frame,unsigned seat){return (frame/3)*71+seat*13;}
static uint32_t simulate(uint32_t hash,unsigned frame,const uint8_t pads[8]){
    hash=hash*33+frame;for(unsigned i=0;i<8;i++)hash=hash*33+pads[i];return hash;
}
static void rollback_test(void){
    setup(3,1,2);e.window=4;
    uint32_t hash=0,reference=0,snapshots[16]={0};unsigned done=0,repairs=0,waits=0,remote=0;
    for(unsigned tick=0;done<300 && tick<3000;tick++){
        c.history.floor=c.released;
        c.pace.peer[1].seen_at=tick*17+30;c.pace.peer[1].frame=done;
        /* Delayed actual inputs repeatedly invalidate prediction, including
         * when the prediction window is full and no new frames can run. */
        if(tick%7==6)while(remote<c.next){
            uint16_t v=value(remote,1);uint8_t pads[8]={0,0,v,v>>8};
            assert(ur_merge(&c.history,remote++,2,pads));
        }
        uint16_t local=value(done,0);uint8_t input[2]={local,local>>8};
        unsigned n=request(UE_EXCHANGE,input,2,tick*17+30);
        if(rx.data[2]&UE_REPAIR){
            unsigned first=e.repair_first,end=e.repair_end;assert(first<done && end==done && done-first<=4);
            hash=snapshots[first&15];n=request(UE_REPLAY_READ,0,0,tick*17+31);repairs++;
            for(unsigned f=first;f<end;f++){
                assert(n==8 && rx.data[3]==(uint8_t)f);uint8_t pads[8]={0};memcpy(pads,rx.data+4,4);
                snapshots[f&15]=hash;hash=simulate(hash,f,pads);retry(tick*17+32);
                n=request(UE_REPLAY_NEXT,0,0,tick*17+33);
            }
            assert(n==3 && !e.repair);
        }else if(rx.data[2]&UE_OK){
            assert(n==7);uint8_t pads[8]={0};memcpy(pads,rx.data+3,4);
            snapshots[done&15]=hash;hash=simulate(hash,done,pads);done++;
        }else{assert(!(rx.data[2]&UE_ERROR));waits++;}
    }
    if(!(done==300 && repairs>20 && waits))fprintf(stderr,"rollback counts: done=%u repairs=%u waits=%u frame=%u release=%u next=%u\n",done,repairs,waits,(unsigned)e.frame,(unsigned)c.released,(unsigned)c.next);
    assert(done==300 && repairs>20 && waits);
    /* Finish with actuals for every completed step, then ask for the next
     * step to trigger reconciliation without executing it. */
    while(remote<c.next){uint16_t v=value(remote,1);uint8_t p[8]={0,0,v,v>>8};assert(ur_merge(&c.history,remote++,2,p));}
    uint16_t v=value(done,0);uint8_t in[2]={v,v>>8};request(UE_EXCHANGE,in,2,60000);
    if(e.repair){
        unsigned f=e.repair_first,end=e.repair_end;hash=snapshots[f&15];request(UE_REPLAY_READ,0,0,60001);
        for(;f<end;f++){uint8_t p[8]={0};memcpy(p,rx.data+4,4);hash=simulate(hash,f,p);request(UE_REPLAY_NEXT,0,0,60002);}
    }
    for(unsigned f=0;f<done;f++){
        uint16_t a=value(f,0),b=value(f,1);uint8_t p[8]={a,a>>8,b,b>>8};reference=simulate(reference,f,p);
    }
    assert(hash==reference);
    printf("PASS: ESP prediction/correction, %u rollbacks and %u waits, replayed game hash matches 300-frame all-actual reference\n",repairs,waits);
    /* Delay primes neutral local inputs without extra AVR samples. */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=0;uint8_t cfg[21]={0};cfg[19]=2;
    request(UE_START,cfg,21,0);c.state=UC_READY;assert(ur_history_init(&c.history,3,1,2));request(UE_POLL,0,0,1);
    assert(c.next==2);c.pace.peer[1].mask=2;c.pace.peer[1].seen_at=2;
    uint8_t pads[8]={0,0,5};assert(ur_merge(&c.history,0,2,pads));
    request(UE_EXCHANGE,(uint8_t[]){9,10},2,2);
    assert(rx.data[2]&UE_OK);assert(!rx.data[3] && !rx.data[4] && c.next==3);
    assert(c.history.frames[2].pads[0]==9 && c.history.frames[2].pads[1]==10);
    /* Four seats/two local pads: prediction must preserve per-seat layout,
     * and an early NEXT must not skip the first replay input. */
    setup(15,3,2);e.window=1;
    request(UE_EXCHANGE,(uint8_t[]){1,2,3,4},4,30);assert(rx.data[2]&UE_OK);
    uint8_t future[8]={0,0,0,0,9,10,11,12};assert(ur_merge(&c.history,1,12,future));
    request(UE_EXCHANGE,(uint8_t[]){1,2,3,4},4,31);assert(!rx.data[2]); /* older gap, window full */
    assert(ur_merge(&c.history,0,12,future));request(UE_EXCHANGE,(uint8_t[]){1,2,3,4},4,32);
    assert(rx.data[2]==UE_REPAIR && e.repair_cursor==0);
    request(UE_REPLAY_NEXT,0,0,33);assert(rx.data[2]==UE_ERROR && e.repair_cursor==0);
    assert(request(UE_REPLAY_READ,0,0,34)==12);
    assert(!memcmp(rx.data+4,(uint8_t[]){1,2,3,4,9,10,11,12},8));
    request(UE_REPLAY_NEXT,0,0,35);assert(!e.repair);
    /* Actuals arriving mid-replay cannot change that replay's snapshot. A
     * subsequent EXCHANGE reports a second correction before granting RUN. */
    setup(3,1,2);e.window=4;
    request(UE_EXCHANGE,(uint8_t[]){1,2},2,30);assert(rx.data[2]&UE_OK);
    request(UE_EXCHANGE,(uint8_t[]){3,4},2,31);assert(rx.data[2]&UE_OK);
    assert(ur_merge(&c.history,0,2,(uint8_t[]){0,0,5,6,0,0,0,0}));
    request(UE_EXCHANGE,(uint8_t[]){7,8},2,32);assert(e.repair_first==0 && e.repair_end==2);
    request(UE_REPLAY_READ,0,0,33);
    assert(ur_merge(&c.history,1,2,(uint8_t[]){0,0,9,10,0,0,0,0}));
    request(UE_REPLAY_NEXT,0,0,34);assert(rx.data[6]==5 && rx.data[7]==6);
    request(UE_REPLAY_NEXT,0,0,35);assert(!e.repair);
    request(UE_EXCHANGE,(uint8_t[]){7,8},2,36);assert(rx.data[2]==UE_REPAIR && e.repair_first==1);
    request(UE_REPLAY_READ,0,0,37);assert(rx.data[6]==9 && rx.data[7]==10);
    request(UE_REPLAY_NEXT,0,0,38);assert(!e.repair);
}
static void deferred_test(void){
    ue_reset(&e);uc_reset(&c);ug_reset(&g);starts=used=0;
    uint8_t cfg[23]={1,UE_START};cfg[20]=UE_DEFER|0x82;
    ue_command(&e,&g,&c,cfg,sizeof cfg,0);
    assert(!used && e.awaiting && starts==1);
    for(unsigned i=0;i<10;i++){
        ue_command(&e,&g,&c,cfg,sizeof cfg,i);
        assert(!ue_service(&e,&g,&c,i) && !used && starts==1);
    }
    uint8_t conflict[4]={2,UE_EXCHANGE,7,8};
    ue_command(&e,&g,&c,conflict,sizeof conflict,10);decode();
    assert(rx.data[2]==UE_ERROR && e.awaiting && e.tag==1);
    used=0;assert(ur_history_init(&c.history,3,1,2));c.state=UC_READY;
    assert(ue_service(&e,&g,&c,20));decode();
    assert(rx.data[2]==UE_OK && !e.awaiting && e.running);
    used=0;assert(!ue_service(&e,&g,&c,21) && !used);
    c.pace.peer[1].mask=2;c.peers[1].known=1;c.peers[1].mask=2;
    for(unsigned frame=0;frame<600;frame++){
        uint32_t now=frame*17+30;
        c.history.floor=c.acked=c.released;
        c.pace.peer[1].seen_at=now;c.pace.peer[1].frame=frame;
        uint8_t req[4]={(uint8_t)(frame+2),UE_EXCHANGE,(uint8_t)frame,0x7e};
        used=0;ue_command(&e,&g,&c,req,4,now);
        assert(!used && e.awaiting && e.frame==frame && c.next==frame+1);
        ue_command(&e,&g,&c,req,4,now+1);
        assert(!used && !ue_service(&e,&g,&c,now+1) && c.next==frame+1);
        assert(ur_merge(&c.history,frame,2,(uint8_t[]){0,0,0x7d,5,0,0,0,0}));
        assert(ue_service(&e,&g,&c,now+2));assert(decode()==7);
        assert(rx.data[2]==UE_OK && rx.data[3]==(uint8_t)frame && rx.data[4]==0x7e && rx.data[5]==0x7d);
        uint8_t cached[54];unsigned count=used;memcpy(cached,wire,count);used=0;
        ue_command(&e,&g,&c,req,4,now+3);
        assert(used==count && !memcmp(cached,wire,count) && e.frame==frame);
        used=0;assert(!ue_service(&e,&g,&c,now+4) && !used);
    }
    /* Failure while waiting is delivered, and reset abandons the request. */
    uint8_t req[4]={(uint8_t)(e.tag+1),UE_EXCHANGE,1,2};
    c.history.floor=c.released;used=0;ue_command(&e,&g,&c,req,4,20000);
    assert(e.awaiting && !used);c.state=UC_FAILED;
    assert(ue_service(&e,&g,&c,20001));decode();assert(rx.data[2]==UE_ERROR);
    ue_reset(&e);used=0;assert(!ue_service(&e,&g,&c,20002) && !used);
    puts("PASS: deferred START/RUN, 600 frames/tag wrap, pending conflicts/retries, immutable samples, single replies, failure/reset");
}
static void settle_test(void){
    setup(3,1,2);e.window=4;
    uint8_t input[2]={7,0},actual[8]={0,0,9,0};
    request(UE_EXCHANGE,input,2,40);assert(rx.data[2]==UE_OK && e.granted);
    uint8_t hash[4]={0x12,0x34,0x56,0x78};
    request(UE_CHECK,hash,4,40);assert(rx.data[2]==UE_ERROR);
    /* Commit must wait rather than silently confirm a prediction, and must
     * not submit another sample or acknowledge the last grant twice. */
    request(UE_SETTLE,0,0,41);assert(!rx.data[2] && e.frame==1 && c.next==1);retry(42);
    request(UE_SETTLE,0,0,43);assert(!rx.data[2] && e.frame==1 && c.next==1);
    assert(ur_merge(&c.history,0,2,actual));
    request(UE_SETTLE,0,0,44);assert(rx.data[2]==UE_REPAIR && rx.data[3]==0 && rx.data[4]==1);retry(45);
    request(UE_REPLAY_READ,0,0,46);assert(rx.data[3]==0 && rx.data[4]==7 && rx.data[6]==9);
    request(UE_REPLAY_NEXT,0,0,47);assert(rx.data[2]==UE_OK);
    request(UE_SETTLE,0,0,48);assert(rx.data[2]==UE_OK && c.released==1 && e.frame==1);retry(49);
    c.services.active=1;
    request(UE_CHECK,hash,4,49);assert(!(rx.data[2]&UE_ERROR));
    assert(c.services.check_frame==0 && c.services.check_hash==0x78563412);
    /* A new exchange resumes at one, never replaying or skipping zero. */
    c.history.floor=c.released;c.pace.peer[1].frame=1;c.pace.peer[1].seen_at=50;
    request(UE_EXCHANGE,input,2,50);assert(rx.data[2]==UE_OK && e.frame==1 && c.next==2);
    /* Worker-driven settling also waits, then repairs after actuals arrive. */
    e.defer=1;last[0]=++tag;last[1]=UE_SETTLE;last_n=2;used=0;
    ue_command(&e,&g,&c,last,last_n,51);assert(!used && e.awaiting && e.frame==2);
    assert(!ue_service(&e,&g,&c,52) && e.frame==2);
    actual[2]=11;assert(ur_merge(&c.history,1,2,actual));
    assert(ue_service(&e,&g,&c,53));decode();assert(rx.data[2]==UE_REPAIR && e.frame==2);
    request(UE_REPLAY_READ,0,0,54);assert(rx.data[6]==11);
    request(UE_REPLAY_NEXT,0,0,55);
    request(UE_SETTLE,0,0,56);assert(rx.data[2]==UE_OK && c.released==2);
    puts("PASS: settle waits, repairs final grant, retry safety, deferred worker, resume frame");
}
static void display_status_test(void){
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=0;
    assert(request(UE_COMPACT_STATUS,0,0,0)==7 && rx.data[3]==UE_STATUS_IDLE);
    uint8_t format[2]={UE_UPPERCASE,'?'};
    request(UE_NAME_FORMAT,format,2,1);retry(2);assert(rx.data[2]==UE_OK);
    c.state=UC_READY;c.protocol=UR_PROFILE_READYSTART;c.history.all=3;c.history.local=1;
    c.services.active=1;c.services.known=1;
    const uint8_t name[]={'A','b','c','!',1,0xc3,0xa9};
    memcpy(c.services.names[0],name,sizeof name);c.services.length[0]=sizeof name;
    uint8_t get[2]={0,20};assert(request(UE_DISPLAY_NAME,get,2,3)==12);
    assert(rx.data[4]==7 && !memcmp(rx.data+5,"ABC!???",7));retry(4);
    assert(!memcmp(c.services.names[0],name,sizeof name));
    get[1]=3;assert(request(UE_DISPLAY_NAME,get,2,5)==8 && !memcmp(rx.data+5,"ABC",3));
    get[0]=1;assert(request(UE_DISPLAY_NAME,get,2,6)==3 && !rx.data[2]);
    format[0]=UE_CUSTOM_MAP;format[1]='_';request(UE_NAME_FORMAT,format,2,7);
    uint8_t map[3]={'b'-32,'B','C'};request(UE_NAME_MAP,map,3,8);retry(9);
    uint8_t bad[3]={'b'-32,'X',127};request(UE_NAME_MAP,bad,3,10);
    assert(rx.data[2]==UE_ERROR && e.name_map['b'-32]=='B');
    get[0]=0;get[1]=20;request(UE_DISPLAY_NAME,get,2,11);assert(!memcmp(rx.data+5,"_BC____",7));
    map[0]=94;request(UE_NAME_MAP,map,3,12);assert(rx.data[2]==UE_ERROR);
    /* Complete table uploaded in UART-sized pieces, with exact last boundary. */
    for(unsigned offset=0;offset<95;){
        uint8_t chunk[22];unsigned count=95-offset;if(count>21)count=21;
        chunk[0]=offset;for(unsigned i=0;i<count;i++)chunk[i+1]=32+offset+i;
        request(UE_NAME_MAP,chunk,count+1,13+offset);assert(rx.data[2]==UE_OK);offset+=count;
    }
    request(UE_DISPLAY_NAME,get,2,110);assert(!memcmp(rx.data+5,"Abc!___",7));
    format[0]=UE_ASCII;format[1]='?';request(UE_NAME_FORMAT,format,2,110);
    request(UE_DISPLAY_NAME,get,2,110);assert(!memcmp(rx.data+5,"Abc!???",7));
    memset(c.services.names[0],'~',US_NAME_MAX);c.services.length[0]=US_NAME_MAX;
    assert(request(UE_DISPLAY_NAME,get,2,110)==25 && rx.data[4]==20);retry(110);
    get[1]=21;request(UE_DISPLAY_NAME,get,2,110);assert(rx.data[2]==UE_ERROR);
    e.configured=1;request(UE_NAME_FORMAT,format,2,111);assert(rx.data[2]==UE_ERROR);
    e.running=0;c.state=UC_TICKET;request(UE_COMPACT_STATUS,0,0,112);assert(rx.data[3]==UE_STATUS_CONNECTING);
    c.state=UC_BINDING;request(UE_COMPACT_STATUS,0,0,113);assert(rx.data[3]==UE_STATUS_BINDING);
    c.state=UC_WAITING;request(UE_COMPACT_STATUS,0,0,114);assert(rx.data[3]==UE_STATUS_WAIT_PLAYERS);
    c.state=UC_READY;c.lobby.active=1;request(UE_COMPACT_STATUS,0,0,115);assert(rx.data[3]==UE_STATUS_WAIT_READY);
    c.lobby.phase=2;request(UE_COMPACT_STATUS,0,0,116);assert(rx.data[3]==UE_STATUS_SYNC);
    e.running=1;request(UE_COMPACT_STATUS,0,0,117);assert(rx.data[3]==UE_STATUS_RUNNING);
    e.sampled=1;request(UE_COMPACT_STATUS,0,0,118);assert(rx.data[3]==UE_STATUS_WAIT_INPUT && rx.data[6]==3);
    e.granted=1;request(UE_COMPACT_STATUS,0,0,119);assert(rx.data[3]==UE_STATUS_RUNNING);
    c.state=UC_BINDING;request(UE_COMPACT_STATUS,0,0,120);assert(rx.data[3]==UE_STATUS_RECONNECTING);
    c.state=UC_FAILED;c.error=11;request(UE_COMPACT_STATUS,0,0,121);assert(rx.data[3]==UE_STATUS_FAILED && rx.data[4]==1 && rx.data[5]==11);
    c.state=UC_READY;c.services.failure=7;request(UE_COMPACT_STATUS,0,0,122);assert(rx.data[4]==2 && rx.data[5]==7);
    c.services.failure=0;c.services.desync=1;request(UE_COMPACT_STATUS,0,0,123);assert(rx.data[4]==3 && rx.data[5]==UE_DESYNC);
    c.services.desync=0;c.services.end_code=US_ENDED;request(UE_COMPACT_STATUS,0,0,124);assert(rx.data[3]==UE_STATUS_ENDING && rx.data[4]==4 && rx.data[5]==US_ENDED);
    assert(e.frame==0 && c.next==0); /* status is observational */
    ue_reset(&e);assert(e.name_mode==UE_ASCII && e.name_fallback=='?');
    puts("PASS: display ASCII/uppercase/custom maps, bounds/atomic chunks/retries, original names, compact status phases/reasons without simulation advance");
}
static void stream_test(void){
    setup(3,1,3);c.protocol=UR_PROFILE;c.lease_ms=3600000;
    uint8_t p[7]={0};
    /* All 64 sends succeed before the first remote input or relay ACK. */
    for(unsigned i=0;i<UR_WINDOW;i++){
        ur_put32(p,i);p[4]=i;
        request(UE_INPUT_SEND,p,sizeof p,100+i);
        assert(rx.data[2]==UE_OK && c.next==i+1);retry(200+i);
    }
    ur_put32(p,UR_WINDOW);request(UE_INPUT_SEND,p,sizeof p,300);
    assert(rx.data[2]==0 && c.next==UR_WINDOW);
    request(UE_INPUT_READ,0,0,301);assert(!rx.data[2] && !e.frame);
    uint8_t pads[UR_PAD_MAX]={0};pads[4]=0x55;
    assert(ur_merge(&c.history,0,2,pads));
    assert(request(UE_INPUT_READ,0,0,302)==10 && rx.data[2]==UE_OK);
    assert(ur_get32(rx.data+3)==0 && rx.data[7]==0x55 && e.frame==1);
    retry(303);assert(e.frame==1 && c.released==1);
    request(UE_INPUT_SEND,p,sizeof p,304);assert(!rx.data[2]); /* relay still owes its ACK */
    UrFrame *f=ur_frame(&c.history,0,0);f->pending=0;
    uint8_t packet[UR_PACKET_MAX];uc_next(&c,305,packet);
    request(UE_INPUT_SEND,p,sizeof p,306);assert(rx.data[2]==UE_OK && c.next==65);
    request(UE_INPUT_SEND,p,sizeof p,307);assert(rx.data[2]==UE_ERROR); /* wrong sequence */
    request(UE_INPUT_READ,p,1,308);assert(rx.data[2]==UE_ERROR);
    request(UE_EXCHANGE,p,3,309);assert(rx.data[2]==UE_ERROR);
    request(UE_SETTLE,0,0,310);assert(rx.data[2]==UE_ERROR);
    request(UE_BARRIER,p,1,311);assert(rx.data[2]==UE_ERROR);
    request(UE_SERVICE_INFO,0,0,312);assert(rx.data[3]>=5 && (rx.data[4]&128));
    setup(3,1,3);c.protocol=UR_PROFILE;c.lease_ms=3600000;
    assert(ur_merge(&c.history,0,2,pads));
    ur_put32(p,0);
    assert(request(UE_INPUT_SEND,p,sizeof p,400)==10 && rx.data[2]==UE_OK);
    assert(ur_get32(rx.data+3)==0 && rx.data[7]==0x55 && e.frame==1 && c.next==1);
    retry(401);assert(e.frame==1 && c.next==1);
    request(UE_INPUT_READ,0,0,402);assert(!rx.data[2] && e.frame==1);
    puts("PASS: independent input submission, 64-frame bound, gap wait, cached READ and retention ACK");
}
static void last_failure_test(void){
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=0;
    uint8_t action=0;
    assert(request(UE_LAST_FAILURE,&action,1,0)==7 && !rx.data[3]);
    for(unsigned protocol=UR_PROFILE;protocol<=UR_PROFILE_LIVE;protocol++){
        uc_reset(&c);c.protocol=protocol;c.state=UC_BINDING;
        memset(c.key,0xa5,sizeof c.key);uc_fail(&c,13);
        assert(c.failure.source==1 && c.failure.reason==13 && c.failure.stage==UC_BINDING && !c.failure.peers);
        for(unsigned i=0;i<sizeof c.key;i++)assert(!c.key[i]);
        uc_fail(&c,11);assert(c.failure.reason==13); /* later fallout cannot overwrite */
        uc_restart(&c);ue_reset(&e);tag=0;
        assert(c.state==UC_IDLE && !c.key[0]);
        assert(request(UE_LAST_FAILURE,&action,1,1)==7);
        assert(rx.data[3]==1 && rx.data[4]==13 && rx.data[5]==UC_BINDING && !rx.data[6]);retry(2);
        uint8_t config[19]={0},nonce[4]={0},open[25];config[16]=1;config[17]=2;config[18]=1;
        assert(uc_begin(&c,config,nonce,3,open) && c.failure.reason==13);
        action=1;request(UE_LAST_FAILURE,&action,1,4);assert(!rx.data[3]);
        c.state=UC_READY;uc_note_failure(&c,4,US_SESSION_TIMEOUT,2);
        retry(5);assert(c.failure.reason==US_SESSION_TIMEOUT); /* cached clear must not clear again */
        action=0;request(UE_LAST_FAILURE,&action,1,6);assert(rx.data[3]==4 && rx.data[6]==2);
        action=2;request(UE_LAST_FAILURE,&action,1,7);assert(rx.data[2]==UE_ERROR);
        action=0;
    }
    uc_reset(&c);c.state=UC_READY;c.history.local=1;c.history.all=3;
    us_begin(&c,(uint8_t[]){US_AUTO_DELAY,0,4,17},0,0,0);
    us_tick(&c,10001);assert(c.failure.source==2 && c.failure.reason==7);
    uc_reset(&c);c.state=UC_READY;c.history.local=1;c.history.all=3;
    us_begin(&c,(uint8_t[]){0,0,4,17},0,0,0);
    c.services.check[0]=(UsCheck){.frame=0,.hash=123,.mask=2};
    assert(us_check(&c,0,456));assert(c.failure.source==3 && c.failure.reason==UE_DESYNC && c.failure.peers==3);
    uc_reset(&c);c.state=UC_READY;c.history.local=1;c.history.all=3;
    us_end(&c,US_ENDED,0);assert(!c.failure.source); /* ordinary END is not a failure */
    assert(us_end_status(&c,US_END_MS)==US_SESSION_TIMEOUT && c.failure.source==4);
    uc_reset(&c);c.state=UC_READY;c.history.local=1;c.history.all=3;
    us_end(&c,US_SYNC_ERROR,0);assert(c.failure.reason==US_SYNC_ERROR);
    uc_reset(&c);assert(!c.failure.source); /* module/cold reset clears */
    puts("PASS: first failure per client retained through cleanup/start, cached read/clear, cold reset, services/desync/end across profiles 6..11");
}
static void cancel_test(void){
    setup(3,1,2);e.awaiting=1;e.snapshot_stream=1;uc_note_failure(&c,1,13,0);
    /* Leaving also fences the newer duplex/timed streams and recovery lease.
     * A delayed upload must not revive the old session after cleanup. */
    e.input_duplex=e.input_dirty=e.input_error=1;e.input_sent=9;
    e.snapshot_epoch=7;e.recovery_reported=3;
    c.recovery.generation=3;c.recovery.ack=2;c.recovery.dirty=1;
    used=0;ue_cancel_control(&e,&g,&c,1);
    assert(e.cancelling==2 && !e.awaiting && !e.snapshot_stream && c.state==UC_IDLE && c.failure.reason==13);
    assert(!e.input_duplex && !e.input_dirty && !e.input_error && !e.input_sent && !e.recovery_reported);
    assert(!c.recovery.generation && !c.recovery.ack && !c.recovery.dirty);
    uint8_t stale[24]={7};
    ue_snapshot_write(&e,&c,stale,13,2);ue_timed_write(&e,&c,stale,17,2);ue_input_write(&e,&c,stale,11,2);
    assert(c.state==UC_IDLE && !e.snapshot_error && !e.input_error && !c.next && !c.recovery.dirty);
    assert(!ue_service(&e,&g,&c,2));
    used=0;ue_cancel_control(&e,&g,&c,3);assert(e.cancelling==2);
    tag=0;uint8_t format[2]={UE_ASCII,'?'};request(UE_NAME_FORMAT,format,2,4);
    assert(rx.data[2]==UE_OK && e.tag==1 && !e.cancelling && c.failure.reason==13);
    puts("PASS: out-of-band cancel clears deferred/burst/duplex/timed/recovery state, ignores stale uploads, preserves diagnostic and restarts at tag 1");
}
static void status_text_icon_test(void){
    char out[96];unsigned icon=0,meta=0,len=0,off=0;
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=0;
    /* Icons: 1bpp (8B), 2bpp (16B), 4bpp (32B = 2x16B), animation counts & wrap */
    static const uint8_t expect_frames[8]={1,4,4,2,4,4,1,2};
    for(unsigned i=0;i<=UE_ICON_ERROR;i++){
        uint8_t q1[4]={(uint8_t)i,UE_ICON_1BPP,0,0};
        assert(request(UE_STATUS_ICON,q1,4,1)==15 && rx.data[2]==UE_OK && rx.data[3]==i);
        assert(rx.data[4]==expect_frames[i] && rx.data[5]==8 && rx.data[6]==0);
        uint8_t q2[4]={(uint8_t)i,UE_ICON_2BPP,0,0};
        assert(request(UE_STATUS_ICON,q2,4,2)==23 && rx.data[2]==UE_OK && rx.data[5]==16);
        uint8_t b4[32],b1[8];memcpy(b1,q1,0);
        assert(request(UE_STATUS_ICON,q1,4,3)==15);memcpy(b1,rx.data+7,8);
        uint8_t q4a[4]={(uint8_t)i,UE_ICON_4BPP,0,0},q4b[4]={(uint8_t)i,UE_ICON_4BPP,0,16};
        assert(request(UE_STATUS_ICON,q4a,4,4)==23 && rx.data[2]==UE_OK && rx.data[5]==32);
        memcpy(b4,rx.data+7,16);
        assert(request(UE_STATUS_ICON,q4b,4,5)==23 && rx.data[2]==UE_OK && rx.data[6]==16);
        memcpy(b4+16,rx.data+7,16);
        /* 1bpp silhouette matches non-zero pixels of 4bpp */
        for(unsigned r=0;r<8;r++){
            uint8_t mask=0;
            for(unsigned k=0;k<4;k++){
                uint8_t px=b4[r*4+k];
                if(px>>4)mask|=(uint8_t)(1u<<(7-k*2));
                if(px&15)mask|=(uint8_t)(1u<<(6-k*2));
            }
            assert(b1[r]==mask);
        }
    }
    /* WAIT hourglass animates and wraps modulo frame_count */
    {uint8_t w0[8],w2[8],w4[8];
     assert(request(UE_STATUS_ICON,(uint8_t[]){UE_ICON_WAIT,UE_ICON_1BPP,0,0},4,6)==15);memcpy(w0,rx.data+7,8);
     assert(request(UE_STATUS_ICON,(uint8_t[]){UE_ICON_WAIT,UE_ICON_1BPP,2,0},4,7)==15);memcpy(w2,rx.data+7,8);
     assert(request(UE_STATUS_ICON,(uint8_t[]){UE_ICON_WAIT,UE_ICON_1BPP,4,0},4,8)==15);memcpy(w4,rx.data+7,8);
     assert(memcmp(w0,w2,8)!=0 && !memcmp(w0,w4,8));}
    assert(request(UE_STATUS_ICON,(uint8_t[]){UE_ICON_ERROR+1,0,0,0},4,9)==4 && rx.data[2]==UE_ERROR);
    assert(request(UE_STATUS_ICON,(uint8_t[]){0,3,0,0},4,10)==4 && rx.data[2]==UE_ERROR);
    assert(request(UE_STATUS_ICON,(uint8_t[]){0,UE_ICON_1BPP,0,9},4,11)==4 && rx.data[2]==UE_ERROR);
    /* Status text v2: invalid dimensions and offset */
    assert(request(UE_STATUS_TEXT,(uint8_t[]){7,2,0,0},4,12)==4 && rx.data[2]==UE_ERROR);
    assert(request(UE_STATUS_TEXT,(uint8_t[]){33,2,0,0},4,13)==4 && rx.data[2]==UE_ERROR);
    assert(request(UE_STATUS_TEXT,(uint8_t[]){16,0,0,0},4,14)==4 && rx.data[2]==UE_ERROR);
    assert(request(UE_STATUS_TEXT,(uint8_t[]){16,7,0,0},4,15)==4 && rx.data[2]==UE_ERROR);
    assert(request(UE_STATUS_TEXT,(uint8_t[]){16,2,0,0},4,16)==14 && rx.data[2]==UE_OK);
    assert(rx.data[3]==UE_ICON_NONE && rx.data[4]==UE_META(UE_SEV_IDLE,UE_ACT_NONE) && rx.data[5]==7 && !memcmp(rx.data+7,"OFFLINE",7));
    assert(request(UE_STATUS_TEXT,(uint8_t[]){16,2,0,8},4,17)==4 && rx.data[2]==UE_ERROR);
    /* Helper to fetch full wrapped string across 18-byte chunks */
    #define FETCH_STATUS(COLS,LINES,FLAGS) do { \
        off=0;len=0;memset(out,0,sizeof out); \
        for(;;){ \
            uint8_t q_[4]={(COLS),(LINES),(FLAGS),(uint8_t)off}; \
            unsigned n_=request(UE_STATUS_TEXT,q_,4,20+off); \
            assert(n_>=7 && rx.data[2]==UE_OK); \
            icon=rx.data[3];meta=rx.data[4];len=rx.data[5];assert(rx.data[6]==off && len<sizeof out); \
            unsigned c_=n_-7;assert(off+c_<=len && c_<=18); \
            if(c_)memcpy(out+off,rx.data+7,c_); \
            off+=c_;if(off>=len)break; \
        } \
    } while(0)
    /* 2-player waiting noun flags: PLAYER / OPPONENT / TEAMMATE; 3-4 player: PLAYERS */
    c.state=UC_WAITING;c.config[17]=2;
    FETCH_STATUS(20,2,UE_TXT_WAIT_PLAYER);
    assert(icon==UE_ICON_WAIT && meta==UE_META(UE_SEV_WAIT,UE_ACT_WAIT) && !strcmp(out,"WAITING FOR\nPLAYER"));
    FETCH_STATUS(20,2,UE_TXT_WAIT_OPPONENT);
    assert(icon==UE_ICON_WAIT && meta==UE_META(UE_SEV_WAIT,UE_ACT_WAIT) && !strcmp(out,"WAITING FOR\nOPPONENT"));
    FETCH_STATUS(20,2,UE_TXT_WAIT_TEAMMATE);
    assert(icon==UE_ICON_WAIT && meta==UE_META(UE_SEV_WAIT,UE_ACT_WAIT) && !strcmp(out,"WAITING FOR\nTEAMMATE"));
    c.config[17]=4;
    FETCH_STATUS(20,2,UE_TXT_WAIT_OPPONENT);
    assert(icon==UE_ICON_WAIT && !strcmp(out,"WAITING FOR\nPLAYERS"));
    /* Named peer left */
    setup(3,1,2);c.services.known=2;c.services.length[1]=4;memcpy(c.services.names[1],"Hero",4);
    c.services.end_code=US_ENDED;
    FETCH_STATUS(20,2,0);
    assert(icon==UE_ICON_LEFT && meta==UE_META(UE_SEV_PEER_LEFT,UE_ACT_FIND_MATCH) && !strcmp(out,"Hero\nLEFT"));
    /* UE_UPPERCASE mapping applies to status text too */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=0;
    {uint8_t fmt[2]={UE_UPPERCASE,'?'};assert(request(UE_NAME_FORMAT,fmt,2,40)==3 && rx.data[2]==UE_OK);}
    c.history.all=3;c.history.local=1;
    c.services.known=2;c.services.length[1]=4;memcpy(c.services.names[1],"Hero",4);
    c.services.end_code=US_ENDED;
    FETCH_STATUS(20,2,0);
    assert(icon==UE_ICON_LEFT && !strcmp(out,"HERO\nLEFT"));
    /* Friendly error text drops E4 code by default; UE_TXT_SHOW_CODE appends it */
    e.name_mode=UE_ASCII;
    c.services.end_code=0;c.services.failure=UE_NEGOTIATION;
    FETCH_STATUS(20,2,0);assert(icon==UE_ICON_ERROR && meta==UE_META(UE_SEV_FATAL,UE_ACT_CHECK_ROM) && !strcmp(out,"SETTINGS\nMISMATCH"));
    c.services.failure=UE_METADATA;
    FETCH_STATUS(20,2,0);assert(icon==UE_ICON_ERROR && !strcmp(out,"INVALID\nPEER DATA"));
    c.services.failure=0;c.services.desync=1;
    FETCH_STATUS(20,2,0);assert(icon==UE_ICON_ERROR && !strcmp(out,"OUT OF SYNC\nCHECK ROM"));
    c.services.desync=0;c.state=UC_FAILED;
    c.error=4;FETCH_STATUS(20,3,0);
    assert(icon==UE_ICON_ERROR && meta==UE_META(UE_SEV_FATAL,UE_ACT_FIND_MATCH) && !strcmp(out,"ROOM FULL\nOR CLOSED"));
    FETCH_STATUS(20,3,UE_TXT_SHOW_CODE);
    assert(!strcmp(out,"ROOM FULL\nOR CLOSED\nE4 04"));
    c.error=13;FETCH_STATUS(20,2,0);
    assert(icon==UE_ICON_ERROR && meta==UE_META(UE_SEV_FATAL,UE_ACT_OPEN_UNTOOL) && !strcmp(out,"NETWORK\nUNAVAILABLE"));
    c.error=8;FETCH_STATUS(20,2,0);
    assert(icon==UE_ICON_LEFT && meta==UE_META(UE_SEV_PEER_LEFT,UE_ACT_FIND_MATCH) && !strcmp(out,"MATCH ENDED"));
    c.error=11;FETCH_STATUS(20,2,0);
    assert(icon==UE_ICON_ERROR && meta==UE_META(UE_SEV_FATAL,UE_ACT_RETRY) && !strcmp(out,"CONNECTION\nLOST"));
    c.error=0x63;FETCH_STATUS(20,2,0);
    assert(icon==UE_ICON_ERROR && !strcmp(out,"ROOM ERROR\nE4 63"));
    /* Waiting for input respects UE_TXT_PREFER_NAME */
    setup(3,1,2);c.services.known=2;c.services.length[1]=4;memcpy(c.services.names[1],"Hero",4);
    e.sampled=1;e.granted=0;e.running=1;
    FETCH_STATUS(20,2,0);assert(icon==UE_ICON_LAG && meta==UE_META(UE_SEV_RECOVERING,UE_ACT_WAIT) && !strcmp(out,"WAITING FOR\nINPUT"));
    FETCH_STATUS(20,2,UE_TXT_PREFER_NAME);assert(!strcmp(out,"WAITING FOR\nHero"));
    /* Wrapping on narrow cols=10 */
    c.state=UC_WAITING;c.config[17]=2;
    FETCH_STATUS(10,3,UE_TXT_WAIT_OPPONENT);
    assert(icon==UE_ICON_WAIT && !strcmp(out,"WAITING\nFOR\nOPPONENT"));
    /* Line-indexed mode (UE_TXT_BY_ROW): 1 frame per row, zero chunk loop. */
    assert(request(UE_STATUS_TEXT,(uint8_t[]){10,3,UE_TXT_WAIT_OPPONENT|UE_TXT_BY_ROW,0},4,60)==14 &&
           rx.data[2]==UE_OK && rx.data[5]==3 && rx.data[6]==0 && !memcmp(rx.data+7,"WAITING",7));
    assert(request(UE_STATUS_TEXT,(uint8_t[]){10,3,UE_TXT_WAIT_OPPONENT|UE_TXT_BY_ROW,1},4,61)==10 &&
           rx.data[2]==UE_OK && rx.data[5]==3 && rx.data[6]==1 && !memcmp(rx.data+7,"FOR",3));
    assert(request(UE_STATUS_TEXT,(uint8_t[]){10,3,UE_TXT_WAIT_OPPONENT|UE_TXT_BY_ROW,2},4,62)==15 &&
           rx.data[2]==UE_OK && rx.data[5]==3 && rx.data[6]==2 && !memcmp(rx.data+7,"OPPONENT",8));
    assert(request(UE_STATUS_TEXT,(uint8_t[]){10,3,UE_TXT_WAIT_OPPONENT|UE_TXT_BY_ROW,3},4,63)==4 && rx.data[2]==UE_ERROR);
    /* Single-row text reports row_count=1 and returns empty (0 text bytes) for row 1 < lines. */
    c.state=UC_TICKET;
    assert(request(UE_STATUS_TEXT,(uint8_t[]){24,2,UE_TXT_BY_ROW,0},4,64)==20 &&
           rx.data[2]==UE_OK && rx.data[5]==1 && rx.data[6]==0 && !memcmp(rx.data+7,"CONNECTING...",13));
    assert(request(UE_STATUS_TEXT,(uint8_t[]){24,2,UE_TXT_BY_ROW,1},4,65)==7 &&
           rx.data[2]==UE_OK && rx.data[5]==1 && rx.data[6]==1);
    /* cols > 18 clamps wrapping cleanly to 18 so every row fits in a single UART frame. */
    c.state=UC_FAILED;c.error=13;
    assert(request(UE_STATUS_TEXT,(uint8_t[]){24,2,UE_TXT_BY_ROW,0},4,66)==14 &&
           rx.data[5]==2 && !memcmp(rx.data+7,"NETWORK",7));
    assert(request(UE_STATUS_TEXT,(uint8_t[]){24,2,UE_TXT_BY_ROW,1},4,67)==18 &&
           rx.data[5]==2 && !memcmp(rx.data+7,"UNAVAILABLE",11));
    #undef FETCH_STATUS
    puts("PASS: v2 status text (flags/severity/friendly errors/code toggle/peer name/wrapping) and 1/2/4-bpp animated icons");
}
static void ergonomics_test(void){
    /* 1. Profile 10 UE_LOBBY phase==2 waits on services.ready (when US_AUTO_DELAY),
     *    auto-starts gameplay (e.running=1 + neutral delay frames), and returns 4-byte seed. */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=starts=start_not_ready_left=0;
    uint8_t cfg[21]={0};cfg[16]=1;cfg[17]=4;cfg[18]=UR_READYSTART|UE_DEFER|1u;cfg[19]=0x80u|2u;
    assert(request(UE_START,cfg,21,0)==3 && !rx.data[2] && !e.awaiting);
    assert(ur_history_init(&c.history,3,1,1));
    c.protocol=UR_PROFILE_READYSTART;c.state=UC_READY;
    c.lobby.active=3;c.lobby.ready=3;c.lobby.phase=2;c.lobby.epoch=1;
    uint32_t want_seed=0xCAFEBABEUL;memcpy(c.seed,&want_seed,4);
    uint8_t poll[3]={0,1,0};
    /* Before auto-delay services.ready completes, phase==2 holds as WAIT instead of returning unready match. */
    assert(request(UE_LOBBY,poll,3,10)==3 && !rx.data[2] && !e.running);
    c.services.ready=1;c.services.delay=2;
    assert(request(UE_LOBBY,poll,3,20)==14 && rx.data[2]==UE_OK && rx.data[5]==2 && e.running);
    assert(ur_get32(rx.data+10)==want_seed && c.next==2); /* 2 neutral delay frames primed! */
    /* Immediate EXCHANGE works with zero UE_POLL round-trip, and UE_POLL remains idempotent. */
    c.pace.peer[1].mask=2;c.pace.peer[1].seen_at=30;c.pace.peer[1].frame=0;
    assert(ur_merge(&c.history,0,2,(uint8_t[]){0,0,0x42,0,0,0,0,0}));
    assert(request(UE_EXCHANGE,(uint8_t[]){0x11},1,30)==7 && rx.data[2]==UE_OK && rx.data[3]==0 && rx.data[4]==0x42);
    assert(request(UE_POLL,0,0,31)==10 && rx.data[2]==UE_OK && ur_get32(rx.data+6)==want_seed);
    puts("PASS: Profile 10 UE_LOBBY phase==2 auto-starts gameplay and embeds 4-byte match seed");

    /* 2. General UE_START UE_DEFER holds UE_NOT_READY during Wi-Fi/TLS bring-up
     *    without requiring UE_START_OPT_STATUS_PUSH (both non-READYSTART and READYSTART). */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=starts=0;start_not_ready_left=2;
    uint8_t rs_cfg[21]={0};rs_cfg[16]=1;rs_cfg[17]=4;rs_cfg[18]=UR_READYSTART|UE_DEFER|1u;rs_cfg[19]=2u;
    assert(request(UE_START,rs_cfg,21,100)==3 && !rx.data[2] && !e.awaiting && e.start_retry && starts==1);
    /* Status text & compact status report CONNECTING while start_retry is active. */
    assert(request(UE_COMPACT_STATUS,0,0,150)==7 && rx.data[3]==UE_STATUS_CONNECTING);
    assert(request(UE_STATUS_TEXT,(uint8_t[]){20,2,0,0},4,160)>=7 && !memcmp(rx.data+7,"CONNECTING...",13));
    /* First retry at +250ms still returns UE_NOT_READY; second at +500ms succeeds! */
    assert(request(UE_LOBBY,(uint8_t[]){0,0,0},3,360)==3 && !rx.data[2] && e.start_retry && starts==2);
    assert(request(UE_LOBBY,(uint8_t[]){0,0,0},3,620)==3 && !rx.data[2] && !e.start_retry && starts==3 && c.state==UC_TICKET);
    /* Timeout after 30s surfaces UE_NOT_READY error on UE_LOBBY + NETWORK UNAVAILABLE status. */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=starts=0;start_not_ready_left=200;
    assert(request(UE_START,rs_cfg,21,100)==3 && e.start_retry);
    assert(request(UE_LOBBY,(uint8_t[]){0,0,0},3,30200)==4 && rx.data[2]==UE_ERROR && rx.data[3]==UE_NOT_READY);
    assert(request(UE_STATUS_TEXT,(uint8_t[]){20,2,0,0},4,30201)==25 && rx.data[5]==19 && !memcmp(rx.data+7,"NETWORK\nUNAVAILABL",18));
    /* Non-READYSTART UE_DEFER holds reply in awaiting until link comes up. */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=starts=0;start_not_ready_left=1;
    uint8_t nr_req[23]={1,UE_START};nr_req[18]=1;nr_req[19]=2;nr_req[20]=UE_DEFER|1u;
    used=0;ue_command(&e,&g,&c,nr_req,sizeof nr_req,1000);
    assert(!used && e.awaiting && e.start_retry && starts==1);
    assert(!ue_service(&e,&g,&c,1260) && !e.start_retry && starts==2 && c.state==UC_TICKET);
    assert(ur_history_init(&c.history,3,1,1));c.state=UC_READY;c.services.active=c.services.ready=1;
    assert(ue_service(&e,&g,&c,1270) && decode()==10 && rx.data[2]==UE_OK && e.running);
    puts("PASS: UE_START UE_DEFER retries UE_NOT_READY internally for both READYSTART and standard profiles");

    /* 3. Deferred UE_SCORES (USCORE_WAIT) + TLS wait + uppercase display_char + 2-byte READ. */
    ue_reset(&e);uc_reset(&c);ug_reset(&g);tag=0;
    assert(request(UE_NAME_FORMAT,(uint8_t[]){UE_UPPERCASE,' '},2,0)==3 && rx.data[2]==UE_OK);
    /* Deferred SUBMIT waiting for TLS bring-up then server reply. */
    score_tls_pending_left=1;score_reply_ready=0;score_empty_board=0;
    uint8_t sub_req[16]={++tag,UE_SCORES,USCORE_WAIT|USCORE_SUBMIT,0,0xd2,0x04,0,0,'T','O','W','R','U','B','0','1'};
    used=0;ue_command(&e,&g,&c,sub_req,sizeof sub_req,100);
    assert(!used && e.awaiting && e.score_wait_op==USCORE_SUBMIT && !e.score_wait_qid);
    assert(!ue_service(&e,&g,&c,200)); /* <250ms, still waiting */
    assert(!ue_service(&e,&g,&c,360) && e.score_wait_qid==77u); /* TLS came up, qid acquired */
    assert(!ue_service(&e,&g,&c,400)); /* score reply still pending */
    score_reply_ready=1;
    assert(ue_service(&e,&g,&c,420) && decode()==11 && rx.data[2]==UE_OK && rx.data[3]==USCORE_OK && rx.data[9]==3u);
    assert(!e.awaiting && !e.score_wait_op);
    /* Deferred TOP returns row 0 directly (with uppercase applied), then 2-byte READ gets row 1. */
    score_tls_pending_left=0;score_reply_ready=0;
    uint8_t top_req[13]={++tag,UE_SCORES,USCORE_WAIT|USCORE_TOP,0,8,'T','O','W','R','U','B','0','1'};
    used=0;ue_command(&e,&g,&c,top_req,sizeof top_req,500);
    assert(!used && e.awaiting && e.score_wait_op==USCORE_TOP && e.score_wait_qid==77u);
    assert(!ue_service(&e,&g,&c,510));
    score_reply_ready=1;
    assert(ue_service(&e,&g,&c,520) && decode()==16 && rx.data[2]==UE_OK && rx.data[3]==USCORE_OK);
    assert(rx.data[4]==2u && rx.data[5]==0u && ur_get32(rx.data+7)==1000u && !memcmp(rx.data+12,"HERO",4));
    assert(request(UE_SCORES,(uint8_t[]){USCORE_READ,1u},2,530)==16 && rx.data[3]==USCORE_OK && !memcmp(rx.data+12,"DAVE",4));
    /* Empty board on deferred TOP returns USCORE_EMPTY cleanly. */
    score_empty_board=1;score_reply_ready=1;
    uint8_t top_empty[13]={++tag,UE_SCORES,USCORE_WAIT|USCORE_TOP,0,8,'T','O','W','R','U','B','0','1'};
    used=0;ue_command(&e,&g,&c,top_empty,sizeof top_empty,600);
    assert(!used && e.awaiting);
    assert(ue_service(&e,&g,&c,610) && decode()==6 && rx.data[2]==UE_OK && rx.data[3]==USCORE_EMPTY && rx.data[4]==0u);
    /* TLS timeout at 15s returns USCORE_TIMEOUT. */
    score_tls_pending_left=200;
    uint8_t top_to[5]={++tag,UE_SCORES,USCORE_WAIT|USCORE_TOP,0,8};
    used=0;ue_command(&e,&g,&c,top_to,sizeof top_to,1000);
    assert(!used && e.awaiting && !e.score_wait_qid);
    assert(ue_service(&e,&g,&c,16100) && decode()==4 && rx.data[2]==UE_OK && rx.data[3]==USCORE_TIMEOUT);
    score_tls_pending_left=0;
    puts("PASS: deferred UE_SCORES (USCORE_WAIT submit/top/empty/TLS-retry/timeout + 2-byte READ uppercase)");
}
int main(void){
    cancel_test();
    last_failure_test();
    stream_test();
    display_status_test();
    status_text_icon_test();
    ergonomics_test();
    /* BOUND may precede the first roster: never expose an empty ready lobby. */
    for(unsigned width=1;width<=4;width++){
        setup(15,1,width);e.running=0;c.protocol=UR_PROFILE_READYSTART;
        c.config[18]=UR_READYSTART|width;c.lobby.active=0;
        uint8_t poll[3]={0};
        assert(request(UE_LOBBY,poll,3,30)==3 && !rx.data[2]);retry(31);
        c.lobby.active=1;
        assert(request(UE_LOBBY,poll,3,32)==10 && rx.data[2]==UE_OK && rx.data[3]==1 && rx.data[9]==1);
    }
    puts("PASS: ready lobby waits for first nonempty roster at widths 1..4");
    /* 600 exchanges per topology cross both UART tag and history wrap. */
    for(unsigned variant=0;variant<3;variant++){
        unsigned all=variant?15:3,local=variant==2?3:1,width=variant==1?1:2;
        setup(all,local,width);
        for(unsigned frame=0;frame<600;frame++){
            uint8_t input[8],pads[8]={0};unsigned at=0;
            for(unsigned s=0;s<4;s++)if(local&(1u<<s)){
                input[at]=(frame+s)^0x7e;pads[2*s]=input[at++];
                if(width==2){input[at]=frame^0x7d;pads[2*s+1]=input[at++];}
            }
            uint32_t now=frame*17+30;
            for(unsigned s=0;s<4;s++)if((all&~local)&(1u<<s)){
                c.pace.peer[s].seen_at=now;c.pace.peer[s].frame=frame;
                pads[2*s]=frame+s;pads[2*s+1]=width==2?s:0;
            }
            /* Simulate network release acknowledgement for ring recycling. */
            c.acked=c.released;c.history.floor=c.released;
            request(UE_EXCHANGE,input,at,now);assert(!(rx.data[2]&UE_OK));
            assert(c.next==frame+1 && e.frame==frame);retry(now+1);
            uint8_t remote[8];memcpy(remote,pads,8);
            for(unsigned s=0;s<4;s++)if(local&(1u<<s))remote[2*s]=remote[2*s+1]=0;
            assert(ur_merge(&c.history,frame,all&~local,remote));
            retry(now+2);assert(!(rx.data[2]&UE_OK)); /* cached WAIT stays WAIT */
            memset(input,0xff,at);unsigned n=request(UE_EXCHANGE,input,at,now+3);
            assert(rx.data[2]==UE_OK && n==3+__builtin_popcount(all)*width);
            unsigned pos=3;for(unsigned s=0;s<4;s++)if(all&(1u<<s)){
                assert(!memcmp(rx.data+pos,pads+2*s,width));pos+=width;
            }
            retry(now+4);request(UE_CHAT_STATUS,0,0,now+5);assert(e.frame==frame);
            uint8_t bad[24];memcpy(bad,last,last_n);bad[1]^=1;used=0;ue_command(&e,&g,&c,bad,last_n,now+6);
            decode();assert(rx.data[2]==UE_ERROR && e.frame==frame);
        }
    }
    setup(3,1,2);
    /* ESP owns outgoing ID/offset. Duplicate UART chunks never append twice. */
    uint8_t begin[3]={2,3,24},data[18];memset(data,0x7e,18);
    request(UE_CHAT_BEGIN,begin,3,40);assert(rx.data[2]==UE_OK);retry(41);
    request(UE_CHAT_WRITE,data,18,42);retry(43);assert(c.oob.uploaded==18 && c.oob.id==1);
    request(UE_CHAT_WRITE,data,6,44);retry(45);assert(c.oob.uploaded==24 && !e.chat_writing);
    request(UE_CHAT_BEGIN,begin,3,46);assert(!rx.data[2]); /* busy, preserve current */
    /* Two chunks; READ is repeatable, NEXT explicitly consumes one chunk. */
    uint8_t chat[32]={3,24,0,24,1};memset(chat+8,0x7d,24);
    assert(uo_receive(&c,1,2,0,1,chat,50));
    assert(request(UE_CHAT_READ,0,0,51)==22);retry(52);assert(e.read_offset==0 && uo_pending(&c));
    request(UE_CHAT_STATUS,0,0,53);assert(e.read_offset==0 && uo_pending(&c));
    assert(request(UE_CHAT_NEXT,0,0,54)==18 && e.read_offset==14);retry(55);
    assert(request(UE_CHAT_NEXT,0,0,56)==3 && !uo_pending(&c));
    assert(uo_receive(&c,1,2,0,2,chat,57));retry(58);assert(uo_pending(&c));
    /* Lobby snapshot maintenance must leave game-owned messages available to
     * the explicit CHAT_READ/NEXT consumer (JumpnBump uses channel 0xcb). */
    c.protocol=UR_PROFILE_LOBBY;c.lobby.active=3;c.lobby.phase=2;
    c.oob.peer[1].rx_channel=0xcb;
    ue_tick(&e,&c,58);
    assert(uo_pending(&c));
    assert(request(UE_CHAT_READ,0,0,58)==22 && rx.data[5]==0xcb);
    assert(request(UE_CHAT_NEXT,0,0,58)==18);
    assert(request(UE_CHAT_NEXT,0,0,58)==3 && !uo_pending(&c));
    c.protocol=UR_PROFILE;
    request(UE_CREDIT,(uint8_t[]){30},1,59);retry(60);assert(g.credit==30);
    rollback_test();
    settle_test();
    deferred_test();
    puts("PASS: endpoint startup, 1800 paced frames/two-four seats/multilocal/tag wrap, immutable WAIT, cached replies, cursor chat and credit retries");
    return 0;
}
