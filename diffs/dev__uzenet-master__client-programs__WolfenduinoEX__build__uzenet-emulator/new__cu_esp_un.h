/* PA7 Uzenet personality. Stock ESP-AT stays in cu_esp_at.c. */
#ifndef CU_ESP_UN_H
#define CU_ESP_UN_H
#include <stdint.h>
void cu_esp_un_reset(void);
/* GPIO0 is open drain: AVR output-low or ESP ACK-low wins. */
uint8_t cu_esp_un_gpio(uint8_t ddr, uint8_t port, uint32_t cycle,
                      uint8_t enabled, uint32_t baud);
uint8_t cu_esp_un_active(void);
uint8_t cu_esp_un_write(uint8_t byte);
uint8_t cu_esp_un_ready(uint32_t cycle, uint32_t frame_cycles);
uint8_t cu_esp_un_read(uint32_t cycle, uint32_t frame_cycles, uint8_t *byte);
void cu_esp_un_service(void);
/* Backend hooks; not part of the AT command parser. */
void cu_esp_un_net_reset(void);
void cu_esp_un_net_close(void);
void cu_esp_un_net_poll(void);
uint8_t cu_esp_un_net_caps(void);
uint8_t cu_esp_un_net_can_exit(void);
uint8_t cu_esp_un_net_command(uint8_t type,const uint8_t *p,uint8_t n);
void cu_esp_un_net_reply(void);
uint8_t cu_esp_un_net_owns_link(unsigned link);
#endif
