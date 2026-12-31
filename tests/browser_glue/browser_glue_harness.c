/* Native harness for the browser UART/coproc glue (EM_JS stubbed). */
#include "cu_uart.c"
#include <stdio.h>
#include <assert.h>
static cu_state_cpu_t h_cpu;
cu_state_cpu_t* cu_avr_get_state(void){ return &h_cpu; }
boole cu_ctr_getsnes_state(auint p, auint* b){(void)p;*b=0;return 1;}
void cu_kbd_debug_enqueue_port_byte(auint p, uint8 v){(void)p;(void)v;}
void cu_kbd_set_enabled(uint8 v){(void)v;}
void cu_mouse_set_enabled(uint8 v){(void)v;}
void cu_multitap_set_tap_present(auint a, auint b){(void)a;(void)b;}
void cu_multitap_set_active_slot(auint a, auint b){(void)a;(void)b;}
void cu_multitap_set_slot_vdev(auint a, auint b, auint c){(void)a;(void)b;(void)c;}
cu_state_spir_t* cu_spir_get_state(void){ return NULL; }
auint cu_vdev_create(cu_vdev_type_t t, char const* n){(void)t;(void)n;return 0;}
boole cu_vdev_delete(auint id){(void)id;return 1;}
cu_vdev_t* cu_vdev_get_mut(auint id){(void)id;return NULL;}
boole cu_vdev_set_binding(auint id, auint b, cu_vdev_host_type_t t, auint i, auint f){(void)id;(void)b;(void)t;(void)i;(void)f;return 1;}
static auint h_cyc = 1000;
double emscripten_get_now(void){ return (double)h_cyc / 28636.36; }
static uint8_t h_js[8192]; static unsigned h_js_n;
void web_send_byte(unsigned v){ if(h_js_n<sizeof h_js) h_js[h_js_n++]=(uint8_t)v; }
void web_reset_connection(void){}
static int h_unmux_close;
void web_unmux_open_js(const char *l){(void)l;}
void web_unmux_close_js(void){ h_unmux_close++; }
static uint8_t h_umx_msg[300]; static unsigned h_umx_len; static int h_umx_bridge;
void web_umx_tx_js(const uint8_t *p, unsigned n){ memcpy(h_umx_msg,p,n); h_umx_len=n; }
int web_umx_start_js(const uint8_t *p, unsigned n){ memcpy(h_umx_msg,p,n); h_umx_len=n; return h_umx_bridge; }
void web_trng_fill(uint8_t *p, unsigned n){ for(unsigned i=0;i<n;i++) p[i]=(uint8_t)(i*37+11); }
static int h_tz_saved=-9999;
int web_ls_get_u32(const char *k, uint32_t *o){ if(!strcmp(k,"uzenet.tz_min") && h_tz_saved!=-9999){*o=(uint32_t)h_tz_saved;return 1;} return 0; }
void web_ls_set_i32(const char *k, int v, int u){ (void)u; if(!strcmp(k,"uzenet.tz_min")) h_tz_saved=v; }
void web_packet_send(unsigned k,const uint8_t *p,unsigned n){(void)k;(void)p;(void)n;}
void web_uart_reply(unsigned v){(void)v;}
void web_nonce(uint8_t *p){memset(p,1,4);}
int web_profile_name(uint8_t *p){(void)p;return -1;}

/* --- helpers --- */
static void h_set_div(unsigned div){ h_cpu.iors[0xc4]=(uint8)div; h_cpu.iors[0xc5]=(uint8)(div>>8); h_cpu.iors[0xc0]=0; }
static void h_adv(auint c){ h_cyc += c; }
static void h_tx(const uint8_t *p, unsigned n){ for(unsigned i=0;i<n;i++){ h_adv(web_uart_byte_cycles()); cu_esp_uzebox_write(p[i],h_cyc);} }
static unsigned h_rx(uint8_t *out, unsigned cap){
    unsigned n=0, idle=0;
    while(idle<200 && n<cap){
        h_adv(web_uart_byte_cycles());
        if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)){ out[n++]=(uint8_t)cu_esp_uzebox_read(h_cyc); idle=0; }
        else idle++;
    }
    return n;
}
static uint8_t h_seq;
static void h_cmd(uint8_t op, const void *pl, uint16_t len){
    uint8_t f[COPROC_MAX_FRAME_BYTES];
    uint16_t n = coproc_encode_frame(op, h_seq++, 0, pl, len, f, sizeof f);
    h_tx(f,n);
}
/* send cmd, read one full-CRC reply, return payload len, payload in pl */
static int h_req(uint8_t op, const void *pl, uint16_t len, uint8_t *rop, uint8_t *out){
    uint8_t buf[9000]; h_cmd(op,pl,len); unsigned n=h_rx(buf,sizeof buf);
    if(n<7 || buf[0]!=0xA5) return -1;
    uint16_t L = buf[4]|(buf[5]<<8);
    if(n < 7u+L) return -2;
    if(coproc_crc8(buf,6+L)!=buf[6+L]) return -3;
    *rop=buf[1]; memcpy(out,buf+6,L); return L;
}
static int fails;
#define CHECK(c,msg) do{ if(!(c)){ printf("FAIL: %s (line %d)\n",msg,__LINE__); fails++; } else printf("ok: %s\n",msg);}while(0)
static void h_open(uint32_t baud, uint16_t arena, uint8_t flags, uint8_t *rop, int *len, uint8_t *pl){
    coproc_cmd_ping_open_t o={baud,arena,flags,0};
    *len = h_req(COPROC_CMD_PING,&o,sizeof o,rop,pl);
}
int main(void){
    uint8_t pl[9000], rop; int len;
    h_set_div(30); /* ~57735 baud */
    web_uart_connect(1);
    /* 1. probe mismatch replays held bytes then current byte */
    h_js_n=0; { uint8_t b[]={0xA5,'X'}; h_tx(b,2); }
    CHECK(h_js_n==2 && h_js[0]==0xA5 && h_js[1]=='X', "probe mismatch replays A5 then X");
    /* bad CRC replays all 7 */
    h_js_n=0; { uint8_t b[]={0xA5,0x01,0x00,0x00,0x00,0x00,0x00}; b[6]=(uint8_t)(coproc_crc8(b,6)^1); h_tx(b,7); }
    CHECK(h_js_n==7 && h_js[0]==0xA5 && h_js[1]==0x01, "bad CRC replays 7 held bytes");
    /* 40 ms flush */
    h_js_n=0; { uint8_t b[]={0xA5,0x01}; h_tx(b,2); }
    CHECK(h_js_n==0, "probe holds partial header");
    h_adv(28636u*45u); (void)cu_esp_uzebox_status(h_cyc);
    CHECK(h_js_n==2, "40 ms probe flush");
    /* mid-AT-line sniffing: "AT" then PING open is still detected */
    { uint8_t b[]={'A','T'}; h_tx(b,2); }
    /* 2. OOM without SHORT_ACK: 40000 B arena, no auto-borrow */
    h_seq=0x33; h_open(0,40000,0,&rop,&len,pl);
    CHECK(len==4 && rop==COPROC_RSP_ERROR && pl[0]==COPROC_ERR_ARENA_OOM && pl[1]==COPROC_CMD_PING, "OOM full CRC RSP_ERROR {OOM,PING,0}");
    CHECK(!web_coproc, "OOM leaves coproc closed");
    /* 3. open with baud switch: PONG at current baud, then switch */
    h_open(230400,0,0,&rop,&len,pl);
    CHECK(len>=0 && rop==COPROC_RSP_PONG, "PONG received at current baud");
    CHECK(web_coproc && web_esp_baud==230400, "ESP switched to 230400 after PONG drained");
    CHECK(web_ucp_ctx && web_ucp_ctx->arena_cap==16384u, "default arena 16384");
    CHECK(web_baud_mismatch(), "AVR divider not following -> mismatch (garble)");
    h_set_div(11); /* 28636360/(12*16)=149148: still != 230400 */
    h_set_div(7); /* 223722 within 4% of 230400 */
    CHECK(!web_baud_mismatch(), "AVR at 223722 matches 230400 within 4%");
    /* 3b. SET_BAUD: ACK at the old rate, then the measured ESP-12F settle
     * (cu_uzenet_coproc_settle_us, 15 ms): nothing leaves meanwhile. */
    {
        coproc_cmd_set_baud_t sb; memset(&sb,0,sizeof sb); sb.baud=230400u;
        uint8_t b[64]; unsigned n;
        h_cmd(COPROC_CMD_SET_BAUD,&sb,sizeof sb);
        n=h_rx(b,sizeof b); /* ACK, then ~9 ms idle at 223722 */
        CHECK(n>=7 && b[0]==0xA5 && b[1]==COPROC_RSP_ACK, "SET_BAUD ACK at the old rate");
        sint32 left=(sint32)(web_baud_settle_at-h_cyc);
        CHECK(web_baud_settling && left>0 && left<(sint32)cu_uzenet_us_to_cycles(15000u), "ESP inside the 15 ms switch settle");
        uint8_t pg=10; h_cmd(COPROC_CMD_DIAG,&pg,1);
        int rxc=0; while(web_baud_settling){ h_adv(1000u); if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)) rxc++; }
        CHECK(!rxc && web_esp_baud==230400u, "no reply leaves before the switch lands");
        n=h_rx(b,sizeof b);
        CHECK(n>=7 && b[0]==0xA5 && b[1]==COPROC_RSP_DIAG, "queued reply follows the switch");
    }
    /* 4. diag 11 pages */
    { uint8_t pg=10; len=h_req(COPROC_CMD_DIAG,&pg,1,&rop,pl); CHECK(len>0 && rop==COPROC_RSP_DIAG, "diag page 10 ok"); }
    { uint8_t pg=11; len=h_req(COPROC_CMD_DIAG,&pg,1,&rop,pl); CHECK(len>0 && rop==COPROC_RSP_DIAG && pl[1]==11 && pl[2]==0, "diag page 11 invalid, total 11"); }
    { uint8_t pg=7; len=h_req(COPROC_CMD_DIAG,&pg,1,&rop,pl); printf("  diag7 len=%d rop=%02X first=%02X%02X%02X%02X\n",len,rop,pl[0],pl[1],pl[2],pl[3]); }
    /* 4b. AVR USART overrun in a coprocessor session: the reply keeps
     * arriving while UDR0 is unread, so only the 2-byte FIFO and the shift
     * register survive and DOR0 latches (as native cu_uart.c). */
    {
        uint8_t pg=10, b[16]; unsigned n=0; auint st;
        h_cmd(COPROC_CMD_DIAG,&pg,1);
        for(int i=0;i<200;i++){ h_adv(web_uart_byte_cycles()); (void)cu_esp_uzebox_status(h_cyc); }
        st=cu_esp_uzebox_status(h_cyc);
        CHECK((st&(1u<<RXC0)) && (st&(1u<<DOR0)), "unread UDR0 in a coproc session: DOR0 latches");
        while(n<sizeof b && (cu_esp_uzebox_status(h_cyc)&(1u<<RXC0))) b[n++]=(uint8_t)cu_esp_uzebox_read(h_cyc);
        CHECK(n==3 && b[0]==0xA5 && b[1]==COPROC_RSP_DIAG, "only the FIFO (2 B) and shift register (1 B) survive");
        CHECK(!(cu_esp_uzebox_status(h_cyc)&(1u<<DOR0)), "reading UDR0 clears DOR0");
    }
    /* 4c. ESP RX FIFO: a Wi-Fi start masks UART0 for 357 us. At 3.58M
     * (UBRR0=0, U2X0) with 20 bytes already waiting, the 128-byte FIFO
     * overflows; PERF reports the depth and the latched overflow. */
    {
        uint8_t perf_flags=COPROC_PERF_FLAG_RESET; coproc_rsp_perf_t pr;
        len=h_req(COPROC_CMD_PERF,&perf_flags,1,&rop,pl); /* clear counters */
        cu_esp_uart_rx_reset(&web_esp_rx);
        h_set_div(0); h_cpu.iors[0xc0]=2u; /* 3,579,545 baud */
        for(int i=0;i<20;i++){ h_adv(80u); cu_esp_uzebox_write(0x00u,h_cyc); }
        web_esp_wifi_start();
        for(int i=0;i<200;i++){ h_adv(80u); cu_esp_uzebox_write(0x00u,h_cyc); }
        CHECK(web_esp_rx.lost>0u && web_esp_rx.lost<40u && web_esp_rx.overflows>=1u, "Wi-Fi start at 3.58M: ESP RX FIFO overflows");
        h_set_div(7); h_adv(28636u*70u); (void)cu_esp_uzebox_status(h_cyc); /* 60 ms partial-frame reset */
        len=h_req(COPROC_CMD_PERF,&perf_flags,1,&rop,pl); memcpy(&pr,pl,sizeof pr);
        CHECK(len==(int)sizeof pr && rop==COPROC_RSP_PERF && pr.uart_rx_hwm==128u && pr.uart_rx_ovf>=1u, "PERF uart_rx_hwm 128, uart_rx_ovf counted");
    }
    /* 5. sys_ctl */
    { uint8_t s[2]={COPROC_SYS_LINK_STATUS,0}; len=h_req(COPROC_CMD_SYS_CTL,s,2,&rop,pl); CHECK(len==2+(int)sizeof(coproc_sys_link_status_t) && pl[1]==COPROC_SYS_ST_OK && pl[2]==0, "LINK_STATUS saved 0"); }
    { uint8_t s[2]={COPROC_SYS_CRASH_GET,0}; len=h_req(COPROC_CMD_SYS_CTL,s,2,&rop,pl); CHECK(pl[1]==0 && pl[2]==1, "CRASH_GET reset_reason 1"); }
    { uint8_t s[2]={COPROC_SYS_BL6_GET,0}; len=h_req(COPROC_CMD_SYS_CTL,s,2,&rop,pl); CHECK(pl[1]==COPROC_SYS_ST_UNSUPPORTED, "BL6_GET unsupported (no BOOT6 host)"); }
    { uint8_t s[2]={COPROC_SYS_LINK_TEST,0}; len=h_req(COPROC_CMD_SYS_CTL,s,2,&rop,pl); CHECK(pl[1]==0 && pl[2]==COPROC_LINK_TEST_BAD_PKI, "LINK_TEST online -> BAD_PKI"); }
    { uint8_t s[2]={COPROC_SYS_WIFI_INFO,0}; len=h_req(COPROC_CMD_SYS_CTL,s,2,&rop,pl); coproc_sys_wifi_info_t wi; memcpy(&wi,pl+2,sizeof wi); CHECK(pl[1]==0 && wi.connected==1 && wi.ntp_synced==1, "WIFI_INFO connected, ntp synced"); }
    { uint8_t s[6]={COPROC_SYS_WIFI_JOIN,0,2,0,'h','i'}; len=h_req(COPROC_CMD_SYS_CTL,s,6,&rop,pl); CHECK(pl[1]==0, "WIFI_JOIN ok"); }
    { uint8_t s[2]={COPROC_SYS_PKI_INFO,0}; len=h_req(COPROC_CMD_SYS_CTL,s,2,&rop,pl); CHECK(pl[1]==COPROC_SYS_ST_FAILED, "PKI_INFO failed"); }
    /* 6. clock tz default 0, clamp + persist */
    { coproc_cmd_clock_t c={0,0,0}; len=h_req(COPROC_CMD_CLOCK,&c,sizeof c,&rop,pl); coproc_rsp_clock_t r; memcpy(&r,pl,sizeof r); CHECK(r.tz_min==0 && (r.flags&1), "clock tz 0, synced online"); }
    { coproc_cmd_clock_t c={COPROC_CLK_FLAG_SET_TZ,0,1000}; len=h_req(COPROC_CMD_CLOCK,&c,sizeof c,&rop,pl); coproc_rsp_clock_t r; memcpy(&r,pl,sizeof r); CHECK(r.tz_min==840 && h_tz_saved==840, "SET_TZ clamps 840 and persists"); }
    /* 7. UMX without tunnel -> status 0xFF; with bridge START ok */
    { coproc_cmd_umx_io_t u={COPROC_UMX_OP_POLL,0,0,0}; len=h_req(COPROC_CMD_UMX_IO,&u,sizeof u,&rop,pl); CHECK(len>=6 && pl[0]==0xFF, "UMX POLL w/o tunnel -> 0xFF"); }
    { uint8_t b[4+42]={COPROC_UMX_OP_START,0,0,0}; b[4]=0x42; b[8]=0xFC; b[9]=0x20; h_umx_bridge=1; len=h_req(COPROC_CMD_UMX_IO,b,sizeof b,&rop,pl); CHECK(len>=6 && pl[0]==0 && web_umx_tunnel, "UMX START forwards to bridge"); }
    { coproc_cmd_umx_io_t u={COPROC_UMX_OP_POLL,0,0,0}; len=h_req(COPROC_CMD_UMX_IO,&u,sizeof u,&rop,pl); CHECK(pl[0]==0 && pl[2]==0 && pl[3]==0x80, "empty POLL debug fields rx_pkts=0 last_rc=0x80"); }
    /* 8. TX never drops: 300 diag replies without reading */
    { uint8_t f[16]; unsigned tot=0; for(int i=0;i<300;i++){ uint8_t pg=0; uint16_t n=coproc_encode_frame(COPROC_CMD_DIAG,(uint8_t)i,0,&pg,1,f,sizeof f); for(unsigned k=0;k<n;k++){ h_adv(web_uart_byte_cycles()); cu_esp_uzebox_write(f[k],h_cyc);} }
      static uint8_t big[20000]; tot=h_rx(big,sizeof big); unsigned frames=0; for(unsigned p=0;p+7<=tot;){ if(big[p]!=0xA5) break; uint16_t L=big[p+4]|(big[p+5]<<8); p+=7+L; frames++; }
      printf("  bytes=%u frames=%u\n",tot,frames); CHECK(frames==300, "300 replies (>4 KiB) all delivered in order"); }
    /* 9. partial frame reset after 60 ms */
    { uint8_t b[3]={0xA5,COPROC_CMD_DIAG,0}; h_tx(b,3); h_adv(28636u*70u); (void)cu_esp_uzebox_status(h_cyc);
      uint8_t pg=0; len=h_req(COPROC_CMD_DIAG,&pg,1,&rop,pl); CHECK(len>0 && rop==COPROC_RSP_DIAG, "60 ms partial-frame reset"); }
    /* 10. EXIT stops UMX and restores baud */
    h_unmux_close=0; h_cmd(COPROC_CMD_EXIT,NULL,0);
    {   /* ucp_exit_locked -> un_uart_switch_baud: the ACK leaves at the
         * session rate, then 250 us at it before the saved rate returns. */
        uint8_t b[32]; unsigned n=0, idle=0;
        while(idle<3 && n<sizeof b){ h_adv(web_uart_byte_cycles()); if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)){ b[n++]=(uint8_t)cu_esp_uzebox_read(h_cyc); idle=0; } else idle++; }
        CHECK(n>=7 && b[0]==0xA5 && web_baud_settling && web_esp_baud==230400u, "EXIT reply at the session rate, then the 250 us switch guard");
        h_adv(cu_uzenet_us_to_cycles(250u)); (void)cu_esp_uzebox_status(h_cyc);
        CHECK(!web_baud_settling, "saved rate restored after the guard");
    }
    h_adv(28636u*5u); (void)cu_esp_uzebox_status(h_cyc);
    CHECK(!web_coproc && !web_ucp_ctx && h_unmux_close==1 && !web_umx_tunnel, "EXIT tears down, closes UMX bridge");
    CHECK(web_esp_baud==0, "EXIT restores baud (follow AVR)");
    /* 11. SHORT_ACK OOM */
    { coproc_cmd_ping_open_t o={0,40000,COPROC_OPEN_FLAG_SHORT_ACK,0}; h_cmd(COPROC_CMD_PING,&o,sizeof o); uint8_t b[16]; unsigned n=h_rx(b,16); CHECK(n==4 && b[0]==0xA6 && b[1]==COPROC_RSP_ERROR && b[3]==COPROC_ERR_ARENA_OOM, "SHORT_ACK OOM 4-byte reply"); }
    /* 12. OFFLINE_MAX arena 49152 and ARENA_RANGE step-down */
    h_open(0,0xFFFF,COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM,&rop,&len,pl);
    CHECK(rop==COPROC_RSP_PONG && web_ucp_ctx && web_ucp_ctx->arena_cap==32768u && web_ucp_stopped_wifi && web_heap_limit==51200u, "offline max: 48 KiB over 50 KiB heap -> ladder 32 KiB, Wi-Fi stopped");
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);
    h_open(0,COPROC_OPEN_ARENA_RANGE(8,40),COPROC_OPEN_FLAG_ARENA_RANGE,&rop,&len,pl);
    printf("  range arena=%u\n", web_ucp_ctx?web_ucp_ctx->arena_cap:0);
    CHECK(rop==COPROC_RSP_PONG && web_ucp_ctx && web_ucp_ctx->arena_cap<=30720u && web_ucp_ctx->arena_cap>=8192u, "ARENA_RANGE capped at 30 KiB and stepped down to fit heap");
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);
    /* 13. borrow */
    h_open(0,0,COPROC_OPEN_FLAG_BORROW_NET,&rop,&len,pl);
    CHECK(rop==COPROC_RSP_PONG && web_ucp_borrowed, "BORROW_NET uses un_client arena");
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);
    CHECK(!web_ucp_borrowed, "borrowed client returned");

    /* 14. PA7 IRQ_OUT: ESP drives PA7 low once data is staged */
    h_open(0,0,0,&rop,&len,pl);
    { coproc_cmd_pa7_mode_t m={COPROC_PA7_IRQ_OUT,0,0}; len=h_req(COPROC_CMD_PA7_MODE,&m,sizeof m,&rop,pl); }
    h_adv(28636u*2u); CHECK((web_uart_pina(0xFF,h_cyc)&0x80)!=0, "IRQ_OUT idle: PA7 high");
    { uint8_t st[4]={1,2,3,4}; len=h_req(COPROC_CMD_PA7_STAGE,st,4,&rop,pl); }
    h_adv(28636u*2u); CHECK((web_uart_pina(0xFF,h_cyc)&0x80)==0, "IRQ_OUT staged: ESP holds PA7 low");
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);
    h_adv(28636u*2u); CHECK((web_uart_pina(0xFF,h_cyc)&0x80)!=0, "exit releases PA7");
    /* 15. FLOW + TX_GATE: held while PA7 high (<40 ms), <=12 B in flight after rise,
     *     keep-sane 40 ms (1145454-cycle) release of one <=8 B chunk while PA7 stays high */
    h_open(0,0,0,&rop,&len,pl);
    { coproc_cmd_pa7_mode_t m={COPROC_PA7_FLOW,COPROC_PA7_FLAG_TX_GATE,0}; len=h_req(COPROC_CMD_PA7_MODE,&m,sizeof m,&rop,pl); }
    web_uart_gpio(0x00,0x00,h_cyc); h_rx(pl,sizeof pl); web_out_clear(); web_gate_fifo=0u; web_gate_pause_start=0u;
    { uint8_t pg=0; uint8_t b[64]; unsigned n, got, total=0;
      h_cmd(COPROC_CMD_DIAG,&pg,1);
      /* (a) nothing for 30 ms with PA7 high */
      auint t0=h_cyc; n=0;
      while(h_cyc-t0 < 28636u*30u){ h_adv(web_uart_byte_cycles()); if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)){ cu_esp_uzebox_read(h_cyc); n++; } }
      CHECK(n==0, "TX_GATE: PA7 high holds replies for 30 ms");
      /* (b) by ~41 ms one chunk (1..8 B) is released, nothing more until the next 40 ms */
      auint first=0; n=0;
      while(h_cyc-t0 < 28636u*60u){ h_adv(web_uart_byte_cycles()); if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)){ cu_esp_uzebox_read(h_cyc); if(!n) first=h_cyc-t0; n++; } }
      printf("  keep-sane: first byte at %.2f ms, %u bytes by 60 ms\n", first/28636.36, n);
      CHECK(n>=1 && n<=8 && first>=1145454u && first<1145454u+28636u*3u, "TX_GATE: keep-sane chunk (<=8 B) released after 40 ms with PA7 high");
      total+=n;
      /* (c) a second chunk after another 40 ms */
      got=0; while(h_cyc-t0 < 28636u*100u){ h_adv(web_uart_byte_cycles()); if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)){ cu_esp_uzebox_read(h_cyc); got++; } }
      printf("  keep-sane: %u more bytes by 100 ms\n", got);
      CHECK(got>=1 && got<=8, "TX_GATE: next keep-sane chunk after another 40 ms");
      total+=got;
      /* (d) PA7 low: some bytes, then PA7 high: <=12 B in flight */
      web_uart_gpio(0x80,0x00,h_cyc);
      got=0; for(int i=0;i<3;i++){ h_adv(web_uart_byte_cycles()); if(cu_esp_uzebox_status(h_cyc)&(1u<<RXC0)){cu_esp_uzebox_read(h_cyc);got++;} }
      web_uart_gpio(0x00,0x00,h_cyc);
      n=h_rx(b,64); printf("  before-rise=%u after-rise=%u\n",got,n);
      CHECK(got+n<=12 && n>0, "TX_GATE: bounded in-flight bytes after PA7 rises");
      total+=got+n;
      /* (e) PA7 low drains the rest: full 35-byte DIAG reply, nothing lost */
      web_uart_gpio(0x80,0x00,h_cyc); n=h_rx(b,64); total+=n;
      printf("  total=%u\n", total);
      CHECK(total==35u, "TX_GATE: whole 35 B DIAG reply delivered (no drop/dup)");
    }
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);
    /* 16. voice DIAL (removed -> UNSUPPORTED) / non-loopback open */
    h_open(0,0,0,&rop,&len,pl);
    len=h_req(COPROC_CMD_VOICE_DIAL,NULL,0,&rop,pl);
    CHECK(rop==COPROC_RSP_ERROR && pl[0]==COPROC_ERR_UNSUPPORTED && len>=1, "VOICE_DIAL UNSUPPORTED");
    printf("  dial: op=%02X err=%02X\n", rop, pl[0]);
    { uint8_t vo[64]; memset(vo,0,sizeof vo); coproc_cmd_voice_open_t c; memset(&c,0,sizeof c); c.mode=UN_VOICE_MODE_LOOPBACK; c.local_port=4321; c.sample_div=4; memcpy(vo,&c,sizeof c);
      len=h_req(COPROC_CMD_VOICE_OPEN,vo,sizeof c,&rop,pl); coproc_rsp_voice_status_t st; memcpy(&st,pl,sizeof st); CHECK(st.err_code==0 && st.local_port==4321, "LOOPBACK local_port = cmd.local_port"); }
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);
    /* 17. offline: LINK_TEST NO_WIFI, clock remains synced (cached), WIFI_INFO zeros */
    web_uart_connect(0);
    h_open(0,0,0,&rop,&len,pl);
    { uint8_t s2[2]={COPROC_SYS_LINK_TEST,0}; len=h_req(COPROC_CMD_SYS_CTL,s2,2,&rop,pl); CHECK(pl[1]==0 && pl[2]==COPROC_LINK_TEST_NO_WIFI, "LINK_TEST offline -> NO_WIFI"); }
    { uint8_t s2[2]={COPROC_SYS_WIFI_INFO,0}; len=h_req(COPROC_CMD_SYS_CTL,s2,2,&rop,pl); coproc_sys_wifi_info_t wi; memcpy(&wi,pl+2,sizeof wi); CHECK(wi.connected==0 && wi.ip4==0 && wi.channel==0, "WIFI_INFO offline zeros"); }
    h_req(COPROC_CMD_EXIT,NULL,0,&rop,pl);

    /* 18. PA7 session mux: 10.25 KiB arena, 28 KiB heap, torn down on session exit */
    web_uart_connect(1); web_phase=3;
    { uint8_t f[16]; uint8_t pg=0; uint16_t n=coproc_encode_frame(COPROC_CMD_DIAG,1,0,&pg,1,f,sizeof f);
      for(unsigned k=0;k<n;k++){ CHECK(web_coproc_mux_byte(f[k],k==0)==1, "mux byte consumed"); } }
    CHECK(web_ucp_ctx && web_ucp_ctx->arena_cap==10496u && web_heap_limit==28672u, "session mux arena 10496, heap 28 KiB");
    CHECK(web_out_total()>0, "session mux reply queued");
    web_coproc_session_exit();
    CHECK(!web_ucp_ctx && !web_ucp_rx, "session exit tears down mux coproc ctx");
    web_session_no_link=1;
    { uint8_t f[16]; uint8_t pg=0; uint16_t n=coproc_encode_frame(COPROC_CMD_DIAG,1,0,&pg,1,f,sizeof f);
      for(unsigned k=0;k<n;k++) (void)web_coproc_mux_byte(f[k],k==0); }
    CHECK(web_ucp_ctx && web_ucp_ctx->arena_cap==1024u, "no-link session mux arena 1 KiB");
    web_coproc_session_exit(); web_phase=0; web_out_clear();
    printf("%s (%d failures)\n", fails?"FAILED":"PASSED", fails);
    return fails?1:0;
}
