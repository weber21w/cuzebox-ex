#ifndef UN_FAILURE_RECORD_H
#define UN_FAILURE_RECORD_H
#include <stdint.h>
#define UN_FAILURE_MAGIC UINT32_C(0x4e465231) /* NFR1 */
#define UN_FAILURE_WORDS 24u
#define UN_FAILURE_WIFI 3u
#define UN_FAILURE_IO 10u
#define UN_FAILURE_TLS 17u
typedef struct {uint32_t sequence,data[UN_FAILURE_WORDS],check;} UnFailureRecord;
static uint32_t un_failure_check(uint32_t sequence,const volatile uint32_t *data){
    uint32_t h=(UINT32_C(2166136261)^sequence)*UINT32_C(16777619);
    for(unsigned i=0;i<UN_FAILURE_WORDS;i++)h=(h^data[i])*UINT32_C(16777619);
    return h;
}
static uint8_t un_failure_valid(const volatile UnFailureRecord *r){
    return r->sequence && r->data[0]==UN_FAILURE_MAGIC &&
        r->check==un_failure_check(r->sequence,r->data);
}
static int un_failure_latest(const volatile UnFailureRecord r[2]){
    uint8_t a=un_failure_valid(r),b=un_failure_valid(r+1);
    if(!a)return b?1:-1;
    if(!b)return 0;
    return (int32_t)(r[1].sequence-r[0].sequence)>0?1:0;
}
static void un_failure_store(volatile UnFailureRecord *r,uint32_t sequence,const uint32_t *data){
    r->sequence=0;
    for(unsigned i=0;i<UN_FAILURE_WORDS;i++)r->data[i]=data[i];
    r->check=un_failure_check(sequence,r->data);
    r->sequence=sequence;
}
#endif
