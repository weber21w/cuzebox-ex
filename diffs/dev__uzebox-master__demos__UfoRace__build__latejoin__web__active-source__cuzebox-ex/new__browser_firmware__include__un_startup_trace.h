#ifndef UN_STARTUP_TRACE_H
#define UN_STARTUP_TRACE_H
#include <stdint.h>
#include <string.h>
#define UN_STARTUP_WIFI_SLOTS 16u
#define UN_STARTUP_TLS_STATES 20u
typedef struct {uint32_t ms;uint16_t event,detail;} UnStartupWifi;
typedef struct {uint32_t calls,total_us,max_us;} UnStartupTlsStep;
typedef struct {
    UnStartupWifi wifi[UN_STARTUP_WIFI_SLOTS];
    UnStartupTlsStep steps[UN_STARTUP_TLS_STATES];
    const void *owner,*ssl;
    uint32_t start_us,wifi_total;
    uint8_t wifi_next,wifi_count,active;
    unsigned state;
} UnStartupTrace;
/* Caller holds its short diagnostic snapshot lock. No driver calls, allocation,
 * credential data, packet storage or TLS control flow changes. */
static inline void un_startup_wifi(UnStartupTrace *t,uint32_t ms,unsigned event,unsigned detail){
    t->wifi[t->wifi_next]=(UnStartupWifi){ms,event,detail};
    t->wifi_next=(t->wifi_next+1u)%UN_STARTUP_WIFI_SLOTS;
    if(t->wifi_count<UN_STARTUP_WIFI_SLOTS)++t->wifi_count;
    ++t->wifi_total;
}
static inline void un_startup_attempt(UnStartupTrace *t,const void *owner){
    memset(t->steps,0,sizeof(t->steps));t->owner=owner;t->ssl=0;t->active=0;
}
static inline void un_startup_bind(UnStartupTrace *t,const void *owner,const void *ssl){
    if(owner==t->owner)t->ssl=ssl;
}
static inline void un_startup_step(UnStartupTrace *t,const void *ssl,unsigned state,int end,uint32_t now){
    if(!ssl || ssl!=t->ssl || state>=UN_STARTUP_TLS_STATES)return;
    if(!end){t->state=state;t->start_us=now;t->active=1;return;}
    if(!t->active || state!=t->state)return;
    uint32_t elapsed=now-t->start_us;UnStartupTlsStep *p=&t->steps[state];
    ++p->calls;p->total_us+=elapsed;if(elapsed>p->max_us)p->max_us=elapsed;
    t->active=0;
}
#endif
