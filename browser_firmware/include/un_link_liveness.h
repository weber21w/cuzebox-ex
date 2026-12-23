#ifndef UN_LINK_LIVENESS_H
#define UN_LINK_LIVENESS_H
/* Rate limit for treating router data as proof of life (CONFIG_UN_DATA_LIVENESS).
 * Pure helper shared by firmware/un_link_liveness.inc and the host test. */
#include <stdint.h>
typedef struct{uint32_t last_ms,frames,rearms;uint8_t started;} UnLiveness;
/* Counts a data frame; returns 1 when a re-arm is due. */
static inline int unl_due(UnLiveness *l,uint32_t now_ms,uint32_t interval_ms){
    ++l->frames;
    return !l->started || (uint32_t)(now_ms-l->last_ms)>=interval_ms;
}
static inline void unl_done(UnLiveness *l,uint32_t now_ms){l->started=1;l->last_ms=now_ms;++l->rearms;}
#endif
