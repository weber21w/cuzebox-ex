#ifndef UN_NETWORK_BENCH_H
#define UN_NETWORK_BENCH_H
#include <stdint.h>
#define UN_NB_MAGIC UINT32_C(0x4e423031)
enum {UN_NB_BASELINE,UN_NB_DISCOVERY,UN_NB_GROUP,UN_NB_COPY,UN_NB_UART,
      UN_NB_QOS,UN_NB_AMPDU,UN_NB_BG,UN_NB_HT20,UN_NB_BEACON,UN_NB_COUNT};
enum {UN_NB_RX_PACKETS,UN_NB_RX_BYTES,UN_NB_RX_PEAK,UN_NB_RX_HOLD,
      UN_NB_ALLOC_FAIL,UN_NB_COPY_FAIL,UN_NB_UART_CALLS,UN_NB_UART_BYTES,
      UN_NB_UART_MAX,UN_NB_UART_TIME,UN_NB_MIN_HEAP,UN_NB_FILTERED,
      UN_NB_DISCONNECTS,UN_NB_CONNECTS,UN_NB_APPLIED,UN_NB_METRICS};
typedef struct {
    uint32_t magic,sequence,profile,wall_ms,active_ms,boots,flags;
    uint32_t metrics[UN_NB_METRICS],check;
} UnNetworkBenchRecord;
static uint32_t un_nb_check(const volatile UnNetworkBenchRecord *r){
    const volatile uint32_t *v=(const volatile uint32_t *)r;
    uint32_t h=2166136261u;
    for(unsigned i=0;i<sizeof(*r)/4u-1u;++i)h=(h^v[i])*16777619u;
    return h;
}
static int un_nb_valid(const volatile UnNetworkBenchRecord *r,uint32_t magic){
    return r->sequence && r->magic==magic && r->profile<=UN_NB_COUNT && r->check==un_nb_check(r);
}
static int un_nb_latest(const volatile UnNetworkBenchRecord r[2],uint32_t magic){
    int a=un_nb_valid(r,magic),b=un_nb_valid(r+1,magic);
    if(!a)return b?1:-1;
    if(!b)return 0;
    return (int32_t)(r[1].sequence-r[0].sequence)>0?1:0;
}
#endif
