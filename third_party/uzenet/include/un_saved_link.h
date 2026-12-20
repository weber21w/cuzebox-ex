#ifndef UN_SAVED_LINK_H
#define UN_SAVED_LINK_H
/* Deferred saved link (CONFIG_UN_DEFERRED_LINK, DEFERRED_LINK.md). Pure
 * helpers shared by firmware/un_saved_link.inc and tests/test_saved_link.c.
 *
 * The start request is a PA7/GPIO0 low pulse of 150..400 ms after at least
 * 100 ms high, accepted on release. It cannot be mistaken for the 20..100 ms
 * entry pulse: un_trigger_sample drops any low phase over 100 ms, and this
 * sampler rejects anything under 150 ms. */
#include <stdint.h>

#define UN_LINK_ARM_MS 100u
#define UN_LINK_PULSE_MIN_MS 150u
#define UN_LINK_PULSE_MAX_MS 400u

typedef struct{uint32_t since;uint8_t phase;} UnLinkPulse;

/* Feed every pin sample (high: line released). Returns 1 once, on the
 * release that ends a qualifying pulse. Wrap-safe millisecond clock. */
static inline int unlp_sample(UnLinkPulse *p,int high,uint32_t now){
    uint32_t elapsed=now-p->since;
    switch(p->phase){
    case 0: if(high){p->phase=1;p->since=now;} break;          /* wait for high */
    case 1:                                                     /* high must hold */
        if(!high)p->phase=0;
        else if(elapsed>=UN_LINK_ARM_MS)p->phase=2;
        break;
    case 2: if(!high){p->phase=3;p->since=now;} break;         /* armed */
    case 3:                                                     /* low */
        if(high){
            p->phase=1;p->since=now;
            return elapsed>=UN_LINK_PULSE_MIN_MS && elapsed<=UN_LINK_PULSE_MAX_MS;
        }
        if(elapsed>UN_LINK_PULSE_MAX_MS)p->phase=0;            /* held low: never a request */
        break;
    default: p->phase=0; break;
    }
    return 0;
}

/* The saved link's life since boot, as AT+UNLINK? reports it. */
enum{
    UNSL_NONE=0,     /* no enabled saved link */
    UNSL_HELD=1,     /* saved link held at boot, waiting for a start request */
    UNSL_STARTED=2,  /* started on request; the AT core owns reconnects */
    UNSL_FAILED=3,   /* a start request could not start it */
    UNSL_BOOT=4,     /* deferral off: started at boot as stock esp-at does */
    UNSL_STARTING=5  /* claimed by one start request */
};

/* Boot decision for at_trans_client_init(record): hold only an enabled link
 * (record[0]==1). Anything else goes to the real function, which sets the
 * transmission mode from it and opens nothing. */
static inline int unsl_hold(int defer,const uint8_t *record){
    return defer && record && record[0]==1;
}

/* A UN session runs over the saved link, so an entry pulse while the link
 * is held starts it first. Entry then waits until the AT task is in
 * passthrough, the start failed, or UN_LINK_ENTRY_WAIT_MS passed; the game
 * allows 2 s for its whole entry handshake.
 * Returns UNSL_ENTER (enter now), UNSL_WAIT, or UNSL_REQUEST (ask for the
 * start, then wait). Asks once per entry. Wrap-safe millisecond clock. */
#define UN_LINK_ENTRY_WAIT_MS 500u
enum{UNSL_WAIT=0,UNSL_ENTER=1,UNSL_REQUEST=2};
typedef struct{uint32_t at;uint8_t asked;} UnLinkEntry;
static inline int unsl_entry(UnLinkEntry *e,int state,int transparent,uint32_t now){
    if(!e->asked){
        if(state!=UNSL_HELD)return UNSL_ENTER;
        e->asked=1;e->at=now;return UNSL_REQUEST;
    }
    if((state==UNSL_STARTED && transparent) || state==UNSL_FAILED ||
       now-e->at>=UN_LINK_ENTRY_WAIT_MS){e->asked=0;return UNSL_ENTER;}
    return UNSL_WAIT;
}
#endif
