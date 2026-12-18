#ifndef UN_JNB_ARENA_H
#define UN_JNB_ARENA_H
#include <stdint.h>
#include <stddef.h>
#define UN_JNB_ARENA_ABI 2u
#define UN_JNB_ARENA_COMPAT 76u
#define UN_JNB_ARENA_STATE 0x90u
/* Native game module. Room owns scheduling, leases and authenticated I/O;
 * the module owns only one independent world per supplied context. */
typedef struct {uint32_t kills;uint16_t kph;} UnJnbArenaStats;
typedef struct {
    uint32_t abi,compat;
    size_t state_bytes;
    void (*init)(void *state,uint8_t seed);
    void (*step)(void *state,uint8_t humans,const uint8_t pads[4],uint8_t world[44]);
    void (*occupy)(void *state,uint8_t slot,uint64_t now_us);
    void (*stats)(void *state,uint64_t now_us,UnJnbArenaStats out[4]);
} UnJnbArenaEngine;
typedef const UnJnbArenaEngine *(*UnJnbArenaFactory)(void);
#endif
