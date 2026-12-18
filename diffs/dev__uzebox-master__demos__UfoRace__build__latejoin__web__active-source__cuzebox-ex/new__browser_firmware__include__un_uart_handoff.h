#ifndef UN_UART_HANDOFF_H
#define UN_UART_HANDOFF_H
#include <stdint.h>
int32_t un_uart_handoff_send(uint8_t *,int32_t,int32_t (*)(uint8_t *,int32_t));
void un_uart_handoff_stats(uint32_t out[4]);
void __wrap_at_transparent_transmit_preprocess(uint8_t *,int32_t);
#endif
