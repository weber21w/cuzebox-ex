#ifndef UN_RX_PATH_H
#define UN_RX_PATH_H
#include <stdint.h>
#include <stddef.h>
#define UN_RX_PATH_MAGIC UINT32_C(0x52585032)
#define UN_RX_PATH_SLOTS 32
#define UN_RX_PATH_SNAPSHOTS 4
enum {UNRP_MAGIC,UNRP_BUILD,UNRP_COPY,UNRP_NOW,UNRP_DRIVER_PACKETS,UNRP_TCP_PACKETS,
 UNRP_DRIVER_BYTES,UNRP_TCP_BYTES,UNRP_ACCEPT_BYTES,UNRP_OOO_PACKETS,UNRP_ALLOC_FAIL,UNRP_QUEUE_FAIL,
 UNRP_BINDS,UNRP_FREES,UNRP_HELD,UNRP_PEAK,UNRP_MAX_HOLD,UNRP_OVERFLOW,
 UNRP_DRIVER_EXPECT,UNRP_DRIVER_GOT,UNRP_DRIVER_GAP_AT,UNRP_TCP_EXPECT,UNRP_TCP_GOT,UNRP_TCP_GAP_AT,
 UNRP_APP_PACKETS,UNRP_CHECKSUM_FAIL,UNRP_COPY_FAIL,UNRP_RELEASE_MISS,UNRP_SNAPSHOT_AT,UNRP_SNAPSHOT_N,
 UNRP_MIN_HEAP,UNRP_HEAP_AT_HOLD,UNRP_PEAK_ALL,UNRP_GAP_HELD,UNRP_GAP_HEAP,UNRP_GAP_AGE,UNRP_WORDS};
enum {UNRP_BOUND=1,UNRP_TCP=2,UNRP_OOO=4,UNRP_ACCEPT=8,UNRP_APP=16,UNRP_FLOW=32,UNRP_DRIVER=64};
typedef struct {uintptr_t key;uint32_t born,seq;uint16_t bytes,flags,refs;} UnRxBuffer;
typedef struct {
 uint32_t words[UNRP_WORDS],snapshot[UN_RX_PATH_SNAPSHOTS][6],next[2],heap;
 uint8_t started[2],gap[2];
 UnRxBuffer buffers[UN_RX_PATH_SLOTS];
} UnRxPath;
/* Non-flow seq stores source/destination ports; flags high byte stores IP protocol. */
typedef struct {uint32_t seq;uint16_t bytes;uint8_t valid,protocol;} UnRxPacket;
void unrp_init(UnRxPath *,uint32_t build,unsigned copy);
UnRxPacket unrp_tcp(const void *,size_t header_available,size_t total);
UnRxPacket unrp_ethernet(const void *,size_t);
void unrp_arrival(UnRxPath *,unsigned stage,UnRxPacket,uint32_t now);
void unrp_bind(UnRxPath *,uintptr_t,UnRxPacket,unsigned driver,uint32_t now);
void unrp_mark(UnRxPath *,uintptr_t,unsigned flags,uint16_t refs);
void unrp_sample(UnRxPath *,uint32_t now);
void unrp_heap(UnRxPath *,uint32_t bytes);
void unrp_window(UnRxPath *,uint32_t now);
void unrp_release(UnRxPath *,uintptr_t,unsigned driver,uint16_t refs,uint32_t now);
unsigned unrp_page(const UnRxPath *,unsigned page,uint8_t out[24]);
#endif
