#ifndef UN_STREAM_RECORD_H
#define UN_STREAM_RECORD_H
#include <stdint.h>
#define UN_STREAM_MAGIC UINT32_C(0x53545231) /* STR1 */
#define UN_STREAM_WORDS 18u
typedef struct {uint32_t sequence,data[UN_STREAM_WORDS],check;} UnStreamRecord;
static uint32_t un_stream_check(uint32_t sequence,const volatile uint32_t *data){
    uint32_t h=(UINT32_C(2166136261)^sequence)*UINT32_C(16777619);
    for(unsigned i=0;i<UN_STREAM_WORDS;i++)h=(h^data[i])*UINT32_C(16777619);
    return h;
}
static uint8_t un_stream_valid(const volatile UnStreamRecord *r){
    return r->sequence && r->data[0]==UN_STREAM_MAGIC && r->check==un_stream_check(r->sequence,r->data);
}
static int un_stream_latest(const volatile UnStreamRecord r[2]){
    uint8_t a=un_stream_valid(r),b=un_stream_valid(r+1);
    if(!a)return b?1:-1;
    return b && (int32_t)(r[1].sequence-r[0].sequence)>0?1:0;
}
static void un_stream_store(volatile UnStreamRecord *r,uint32_t sequence,const uint32_t *data){
    r->sequence=0;
    for(unsigned i=0;i<UN_STREAM_WORDS;i++)r->data[i]=data[i];
    r->check=un_stream_check(sequence,r->data);r->sequence=sequence;
}
#endif
