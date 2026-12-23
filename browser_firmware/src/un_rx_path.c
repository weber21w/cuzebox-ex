#include "un_rx_path.h"
#include <string.h>
static uint16_t be16(const uint8_t *p){return (uint16_t)((unsigned)p[0]*256u+p[1]);}
static uint32_t be32(const uint8_t *p){return ((uint32_t)be16(p)<<16)|be16(p+2);}
void unrp_init(UnRxPath *s,uint32_t build,unsigned copy){memset(s,0,sizeof(*s));s->words[UNRP_MAGIC]=UN_RX_PATH_MAGIC;s->words[UNRP_BUILD]=build;s->words[UNRP_COPY]=copy;s->words[UNRP_MIN_HEAP]=UINT32_MAX;}
UnRxPacket unrp_tcp(const void *data,size_t available,size_t total){
 const uint8_t *p=data;UnRxPacket r={0};
 if(available<20u||total<20u)return r;
 unsigned h=(unsigned)(p[12]>>4)*4u;
 if(h<20u||h>available||h>total||total-h>65535u)return r;
 r.protocol=6;r.valid=be16(p)==18081u;r.seq=r.valid?be32(p+4):((uint32_t)be16(p)<<16)|be16(p+2);r.bytes=(uint16_t)(total-h);return r;
}
UnRxPacket unrp_ethernet(const void *data,size_t length){
 const uint8_t *p=data;UnRxPacket r={0};
 if(length<34u||be16(p+12)!=0x0800u||(p[14]>>4)!=4u)return r;
 unsigned h=(unsigned)(p[14]&15u)*4u,total=be16(p+16);
 if(h<20u||total<h||total>length-14u||(be16(p+20)&0x3fffu))return r;
 if(p[23]==6u)return unrp_tcp(p+14u+h,total-h,total-h);
 r.protocol=p[23];r.bytes=(uint16_t)(total-h);
 if(r.protocol==17u&&r.bytes>=8u){r.seq=((uint32_t)be16(p+14u+h)<<16)|be16(p+16u+h);r.bytes-=8u;}
 return r;
}
static uint32_t oldest(const UnRxPath *s,uint32_t now){uint32_t age=0;for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i)if(s->buffers[i].key){uint32_t a=now-s->buffers[i].born;if(a>age)age=a;}return age;}
void unrp_heap(UnRxPath *s,uint32_t bytes){s->heap=bytes;if(bytes<s->words[UNRP_MIN_HEAP])s->words[UNRP_MIN_HEAP]=bytes;}
/* Keep ownership and sequence accounting; exclude startup maxima from the test. */
void unrp_window(UnRxPath *s,uint32_t now){s->words[UNRP_NOW]=now;s->words[UNRP_MAX_HOLD]=0;s->words[UNRP_SNAPSHOT_AT]=0;s->words[UNRP_SNAPSHOT_N]=0;s->words[UNRP_HEAP_AT_HOLD]=0;s->words[UNRP_MIN_HEAP]=s->heap;s->words[UNRP_PEAK]=s->words[UNRP_HELD];s->words[UNRP_PEAK_ALL]=s->words[UNRP_BINDS]-s->words[UNRP_FREES];memset(s->snapshot,0,sizeof(s->snapshot));}
void unrp_arrival(UnRxPath *s,unsigned stage,UnRxPacket p,uint32_t now){
 if(stage>1u||!p.valid||!p.bytes)return;
 ++s->words[stage?UNRP_TCP_PACKETS:UNRP_DRIVER_PACKETS];s->words[stage?UNRP_TCP_BYTES:UNRP_DRIVER_BYTES]+=p.bytes;
 if(!s->started[stage]){s->started[stage]=1;s->next[stage]=p.seq+p.bytes;return;}
 int32_t delta=(int32_t)(p.seq-s->next[stage]);
 if(delta>0&&!s->gap[stage]){unsigned at=stage?UNRP_TCP_EXPECT:UNRP_DRIVER_EXPECT;s->words[at]=s->next[stage];s->words[at+1]=p.seq;s->words[at+2]=now;s->gap[stage]=1;if(!stage){s->words[UNRP_GAP_HELD]=s->words[UNRP_BINDS]-s->words[UNRP_FREES];s->words[UNRP_GAP_HEAP]=s->heap;s->words[UNRP_GAP_AGE]=oldest(s,now);}}
 uint32_t end=p.seq+p.bytes;if((int32_t)(end-s->next[stage])>0)s->next[stage]=end;
}
void unrp_bind(UnRxPath *s,uintptr_t key,UnRxPacket p,unsigned driver,uint32_t now){
 ++s->words[UNRP_BINDS];
 uint32_t all=s->words[UNRP_BINDS]-s->words[UNRP_FREES];if(all>s->words[UNRP_PEAK_ALL])s->words[UNRP_PEAK_ALL]=all;
 if(driver&&++s->words[UNRP_HELD]>s->words[UNRP_PEAK])s->words[UNRP_PEAK]=s->words[UNRP_HELD];
 for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i)if(!s->buffers[i].key){s->buffers[i]=(UnRxBuffer){key,now,p.seq,p.bytes,(uint16_t)(UNRP_BOUND|(driver?UNRP_DRIVER:0)|(p.valid?UNRP_FLOW:0)|((unsigned)p.protocol<<8)),1};return;}
 ++s->words[UNRP_OVERFLOW];
}
void unrp_mark(UnRxPath *s,uintptr_t key,unsigned flags,uint16_t refs){
 for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i)if(s->buffers[i].key==key){
  UnRxBuffer *b=s->buffers+i;b->refs=refs;
  if((b->flags&UNRP_FLOW)&&!(b->flags&flags)){
   if(flags==UNRP_OOO)++s->words[UNRP_OOO_PACKETS];
   if(flags==UNRP_ACCEPT)s->words[UNRP_ACCEPT_BYTES]+=b->bytes;
   if(flags==UNRP_APP)++s->words[UNRP_APP_PACKETS];
  }
  b->flags|=(uint16_t)flags;return;
 }
}
void unrp_sample(UnRxPath *s,uint32_t now){
 s->words[UNRP_NOW]=now;uint32_t age=0;unsigned held=0;
 for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i)if(s->buffers[i].key){
  uint32_t elapsed=now-s->buffers[i].born;if(elapsed>age)age=elapsed;++held;
 }
 if(!held||age<=s->words[UNRP_MAX_HOLD])return;
 s->words[UNRP_MAX_HOLD]=age;s->words[UNRP_SNAPSHOT_AT]=now;s->words[UNRP_SNAPSHOT_N]=0;
 s->words[UNRP_HEAP_AT_HOLD]=s->heap;
 unsigned used[UN_RX_PATH_SNAPSHOTS];for(unsigned i=0;i<UN_RX_PATH_SNAPSHOTS;++i)used[i]=UN_RX_PATH_SLOTS;
 memset(s->snapshot,0,sizeof(s->snapshot));
 for(unsigned n=0;n<UN_RX_PATH_SNAPSHOTS;++n){unsigned pick=UN_RX_PATH_SLOTS;uint32_t oldest=0;
  for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i){UnRxBuffer *b=s->buffers+i;if(!b->key)continue;
   unsigned seen=0;for(unsigned j=0;j<n;++j)if(used[j]==i)seen=1;
   uint32_t a=now-b->born;if(!seen&&(pick==UN_RX_PATH_SLOTS||a>oldest)){pick=i;oldest=a;}
  }
  if(pick==UN_RX_PATH_SLOTS)break;
  used[n]=pick;UnRxBuffer *b=s->buffers+pick;
  uint32_t *v=s->snapshot[n];v[0]=(uint32_t)b->key;v[1]=b->seq;v[2]=b->bytes;v[3]=oldest;v[4]=b->flags;v[5]=b->refs;++s->words[UNRP_SNAPSHOT_N];
 }
}
void unrp_release(UnRxPath *s,uintptr_t key,unsigned driver,uint16_t refs,uint32_t now){
 ++s->words[UNRP_FREES];unsigned found=0;
 for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i)if(s->buffers[i].key==key){s->buffers[i].refs=refs;found=1;break;}
 unrp_sample(s,now);
 for(unsigned i=0;i<UN_RX_PATH_SLOTS;++i)if(s->buffers[i].key==key){s->buffers[i].key=0;break;}
 if(!found)++s->words[UNRP_RELEASE_MISS];
 if(driver&&s->words[UNRP_HELD])--s->words[UNRP_HELD];
}
unsigned unrp_page(const UnRxPath *s,unsigned page,uint8_t out[24]){
 if(page<1u||page>10u)return 0;
 const uint32_t *v=page<=6u?s->words+(page-1u)*6u:s->snapshot[page-7u];
 for(unsigned i=0;i<6u;++i)for(unsigned b=0;b<4u;++b)out[i*4u+b]=(uint8_t)(v[i]>>(8u*b));
 return 1;
}
