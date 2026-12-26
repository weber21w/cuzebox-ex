/* Custom ESP8266 UART-v4 firmware adapter. Stock profiles remain inert. */
#ifndef CU_ESP_UZENET_H
#define CU_ESP_UZENET_H
#include "types.h"
#ifdef ENABLE_UZENET
void cu_uzenet_set_config_path(const char *path);
boole cu_uzenet_enabled(void);
void cu_uzenet_reset(void);
void cu_uzenet_tick(auint cycle);
auint cu_uzenet_pina(auint value, auint cycle);
boole cu_uzenet_uart_write(uint8 byte, auint cycle);
boole cu_uzenet_stock_write(const char *bytes, auint length);
auint cu_uzenet_stock_capacity(void);
boole cu_uzenet_coproc_active(void);
boole cu_uzenet_coproc_tx_active(void);
boole cu_uzenet_voice_direct_active(void);
int cu_uzenet_coproc_enter(auint mode, auint param, auint arena_bytes);
int cu_uzenet_coproc_enter_ex(auint mode, auint param, auint arena_bytes, auint mem_mode);
void cu_uzenet_coproc_exit(void);
void cu_uzenet_unroom_reset(void);
int cu_uzenet_unroom_set(auint mode, auint slot);
void cu_uzenet_unroom_query(auint *out_mode, auint *out_slot, auint *out_seats, auint *out_port);
void cu_uzenet_unmux_reset(void);
void cu_uzenet_unmux_query(auint *out_en, auint *out_conn, auint *out_port, auint *out_open);
int cu_uzenet_unmux_start(const char *sid_hex, const char *key_hex, const char *ip, auint port);
int cu_uzenet_unmux_open(auint sid, auint svc, const char *target);
int cu_uzenet_unmux_close(auint sid, boole is_rst, auint err_code);
int cu_uzenet_unmux_send(auint sid, const char *data, auint flags);
void cu_uzenet_unreturn_query(char *out_rom, auint out_cap, auint *out_sticky);
int cu_uzenet_unreturn_set(const char *rom, auint sticky);
auint cu_esp_set_baud_rate(auint baud);
#else
static inline void cu_uzenet_set_config_path(const char *path){(void)path;}
static inline boole cu_uzenet_enabled(void){return FALSE;}
static inline void cu_uzenet_reset(void){}
static inline void cu_uzenet_tick(auint cycle){(void)cycle;}
static inline auint cu_uzenet_pina(auint value,auint cycle){(void)cycle;return value;}
static inline boole cu_uzenet_uart_write(uint8 byte,auint cycle){(void)byte;(void)cycle;return FALSE;}
static inline boole cu_uzenet_stock_write(const char *bytes,auint length){(void)bytes;(void)length;return FALSE;}
static inline auint cu_uzenet_stock_capacity(void){return 4096;}
static inline boole cu_uzenet_coproc_active(void){return FALSE;}
static inline boole cu_uzenet_coproc_tx_active(void){return FALSE;}
static inline boole cu_uzenet_voice_direct_active(void){return FALSE;}
static inline int cu_uzenet_coproc_enter(auint mode,auint param,auint arena_bytes){(void)mode;(void)param;(void)arena_bytes;return -1;}
static inline int cu_uzenet_coproc_enter_ex(auint mode,auint param,auint arena_bytes,auint mem_mode){(void)mode;(void)param;(void)arena_bytes;(void)mem_mode;return -1;}
static inline void cu_uzenet_coproc_exit(void){}
static inline void cu_uzenet_unroom_reset(void){}
static inline int cu_uzenet_unroom_set(auint mode,auint slot){(void)mode;(void)slot;return -1;}
static inline void cu_uzenet_unroom_query(auint *m,auint *s,auint *p,auint *pt){if(m)*m=0;if(s)*s=0;if(p)*p=0;if(pt)*pt=0;}
static inline void cu_uzenet_unmux_reset(void){}
static inline void cu_uzenet_unmux_query(auint *e,auint *c,auint *p,auint *o){if(e)*e=0;if(c)*c=0;if(p)*p=0;if(o)*o=0;}
static inline int cu_uzenet_unmux_start(const char *s,const char *k,const char *i,auint p){(void)s;(void)k;(void)i;(void)p;return -1;}
static inline int cu_uzenet_unmux_open(auint s,auint v,const char *t){(void)s;(void)v;(void)t;return -1;}
static inline int cu_uzenet_unmux_close(auint s,boole r,auint e){(void)s;(void)r;(void)e;return -1;}
static inline int cu_uzenet_unmux_send(auint s,const char *d,auint f){(void)s;(void)d;(void)f;return -1;}
static inline void cu_uzenet_unreturn_query(char *r,auint c,auint *st){if(r&&c)r[0]=0;if(st)*st=0;}
static inline int cu_uzenet_unreturn_set(const char *r,auint st){(void)r;(void)st;return -1;}
#endif
#endif
