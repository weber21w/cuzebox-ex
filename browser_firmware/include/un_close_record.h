#ifndef UN_CLOSE_RECORD_H
#define UN_CLOSE_RECORD_H
#include <stdint.h>
#define UN_CLOSE_MAGIC UINT32_C(0x4e434c31) /* NCL1 */
#define UN_CLOSE_WORDS 12u
typedef struct {uint32_t sequence,data[UN_CLOSE_WORDS],check;} UnCloseRecord;
static uint32_t un_close_check(uint32_t sequence,const volatile uint32_t *data){
    uint32_t h=(UINT32_C(2166136261)^sequence)*UINT32_C(16777619);
    for(unsigned i=0;i<UN_CLOSE_WORDS;i++)h=(h^data[i])*UINT32_C(16777619);
    return h;
}
static uint8_t un_close_valid(const volatile UnCloseRecord *r){
    return r->sequence && r->data[0]==UN_CLOSE_MAGIC &&
        r->check==un_close_check(r->sequence,r->data);
}
static int un_close_latest(const volatile UnCloseRecord r[2]){
    uint8_t a=un_close_valid(r),b=un_close_valid(r+1);
    if(!a)return b?1:-1;
    if(!b)return 0;
    return (int32_t)(r[1].sequence-r[0].sequence)>0?1:0;
}
static void un_close_store(volatile UnCloseRecord *r,uint32_t sequence,const uint32_t *data){
    r->sequence=0;
    for(unsigned i=0;i<UN_CLOSE_WORDS;i++)r->data[i]=data[i];
    r->check=un_close_check(sequence,r->data);
    r->sequence=sequence;
}
#endif
