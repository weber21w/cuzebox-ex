#ifndef UN_RUNTIME_TRACE_H
#define UN_RUNTIME_TRACE_H
#include <stdint.h>
#define UN_RUNTIME_WORDS 24u
#define UN_RUNTIME_MAGIC UINT32_C(0x52544332)
typedef struct {uint32_t sequence,data[UN_RUNTIME_WORDS],check;} UnRuntimeRecord;
static uint32_t un_runtime_check(uint32_t sequence,const volatile uint32_t *data){
    uint32_t h=(UINT32_C(2166136261)^sequence)*UINT32_C(16777619);
    for(unsigned i=0;i<UN_RUNTIME_WORDS;i++)h=(h^data[i])*UINT32_C(16777619);
    return h;
}
static uint8_t un_runtime_valid(const volatile UnRuntimeRecord *r){
    return r->sequence && r->data[0]==UN_RUNTIME_MAGIC &&
           r->check==un_runtime_check(r->sequence,r->data);
}
static int un_runtime_latest(const volatile UnRuntimeRecord records[2]){
    uint8_t a=un_runtime_valid(records),b=un_runtime_valid(records+1);
    if(!a)return b?1:-1;
    if(!b)return 0;
    return (int32_t)(records[1].sequence-records[0].sequence)>0?1:0;
}
static void un_runtime_store(volatile UnRuntimeRecord *r,uint32_t sequence,const uint32_t *data){
    /* Invalidate first; publish last. The other slot survives a torn write. */
    r->sequence=0;
    for(unsigned i=0;i<UN_RUNTIME_WORDS;i++)r->data[i]=data[i];
    r->check=un_runtime_check(sequence,r->data);r->sequence=sequence;
}
#endif
