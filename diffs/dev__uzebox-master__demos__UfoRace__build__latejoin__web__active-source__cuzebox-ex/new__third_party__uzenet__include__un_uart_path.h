#ifndef UN_UART_PATH_H
#define UN_UART_PATH_H
#include <stdint.h>
#include <stddef.h>
#define UN_UART_PATH_MAGIC UINT32_C(0x55545032)
#define UN_UART_PATH_FRAME 528u
/* One task owns each stage. Pages are read only after the benchmark stops.
 * No payload buffer, allocator, ISR hook, or interrupt masking is used. */
typedef struct {
 uint32_t bytes,frames,first_bad,bad_word,bad_at,rng,crc,sequence;
 uint16_t at;
 uint8_t armed,finished,prefix_n,match;
 uint8_t prefix[4];
} UnUartStream;
void unut_init(UnUartStream *);
void unut_generate(UnUartStream *,uint8_t *,size_t);
void unut_feed(UnUartStream *,const uint8_t *,size_t,uint32_t now);
uint32_t unut_crc(const uint8_t *,size_t);
/* Header metadata only. TCP callback is after checksum/header validation;
 * Ethernet callback is before IP/TCP validation. No payload is inspected. */
int unut_ack_tcp(const void *,size_t available,size_t total,uint32_t *ack);
int unut_ack_ethernet(const void *,size_t length,uint32_t *ack);
typedef struct {uint32_t seq,ack;uint16_t length;uint8_t flags;} UnPacketHeader;
int unut_packet_tcp(const void *,size_t available,size_t total,int receive,UnPacketHeader *);
int unut_packet_ethernet(const void *,size_t available,size_t total,int receive,UnPacketHeader *);
#endif
