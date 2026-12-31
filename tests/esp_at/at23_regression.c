#define ENABLE_ESP 1
#define CU_ESP_AT_LEGACY_UN 1
#define HEADLESS 0
#include "types.h"
/* AT+UNDIAG reads the flash image, declared only with ENABLE_ESP_ROM; this
 * test has no image. */
const uint8 *cu_esp_rom_read(uint32 offset,uint32 size);
#include "cu_esp_at.c"
#include <stdio.h>
#include <string.h>

const char at_gmr_string[]="AT version:1.7 legacy\r\n";
static unsigned save_count;
void cu_message(char const* fmt, ...){ (void)fmt; }
void cu_error(char const* fmt, ...){ (void)fmt; }
void cu_unf(char const*s){ (void)s; }
void cu_esp_save_config(void){ save_count++; }
void cu_esp_reset_network(void){}
void cu_esp_apply_serial_route_live(void){}
void cu_esp_lan_on_softap_change(cu_state_esp_t *s){ (void)s; }
void cu_esp_lan_on_cwmode_change(cu_state_esp_t *s){ (void)s; }
boole cu_uart_route_is_host_serial(void){return FALSE;}
boole cu_uart_route_is_tcp_serial(void){return FALSE;}
boole cu_uart_route_is_midi(void){return FALSE;}
boole cu_uart_runtime_is_inert(void){return FALSE;}
void cu_esp_ap_join_tick(cu_state_esp_t *s, auint cycles){(void)s;(void)cycles;}
static unsigned transparent_sends;
sint32 cu_esp_get_last_error(void){return 0;}
sint32 cu_esp_net_send(uint32 sock, sint8 *buf, sint32 len, sint32 flags){(void)sock;(void)buf;(void)flags;transparent_sends++;return len;}
static uint8 mqtt_stub_state;
static uint8 mqtt_stub_sub_count;
static char mqtt_stub_topic[CU_ESP_MQTT_TOPIC_MAX+1u]="demo/topic";
static uint8 mqtt_stub_qos=1u;
sint32 cu_esp_mqtt_connect(const char*h,uint16 p,uint8 s,const char*path,uint8 r){(void)h;(void)p;(void)s;(void)path;(void)r;mqtt_stub_state=1u;return 0;}
void cu_esp_mqtt_disconnect(void){mqtt_stub_state=0u;mqtt_stub_sub_count=0u;}
uint8 cu_esp_mqtt_state(void){return mqtt_stub_state;}
sint32 cu_esp_mqtt_publish(const char*t,const uint8*d,uint32 n,uint8 q,uint8 r){(void)t;(void)d;(void)n;(void)q;(void)r;return 0;}
sint32 cu_esp_mqtt_subscribe(const char*t,uint8 q){snprintf(mqtt_stub_topic,sizeof(mqtt_stub_topic),"%s",t);mqtt_stub_qos=q;mqtt_stub_sub_count=1u;return 0;}
sint32 cu_esp_mqtt_unsubscribe(const char*t){(void)t;mqtt_stub_sub_count=0u;return 0;}
uint8 cu_esp_mqtt_subscription_count(void){return mqtt_stub_sub_count;}
sint32 cu_esp_mqtt_subscription_get(uint8 i,char*t,auint z,uint8*q){if(i>=mqtt_stub_sub_count)return -1;if(t&&z)snprintf(t,z,"%s",mqtt_stub_topic);if(q)*q=mqtt_stub_qos;return 0;}
sint32 cu_esp_mqtt_take_event(uint8*k,char*t,auint ts,uint8*d,auint ds,uint32*dl){(void)k;(void)t;(void)ts;(void)d;(void)ds;(void)dl;return 0;}
void cu_esp_mqtt_tick(void){}
/* No module flash unless a test installs one (UN_BUILD_ID lookup below). */
#define FLASH_SIZE 0x200000u
static uint8 *test_flash;
const uint8 *cu_esp_rom_read(uint32 offset,uint32 size){
    if(!test_flash || offset>FLASH_SIZE || size>FLASH_SIZE-offset)return NULL;
    return test_flash+offset;
}
/* AT+F checks reach CWLAP and RST; neither scans nor reboots here. */
void cu_esp_ap_scan_emit(cu_state_esp_t *s, const cu_esp_cwlap_query_t *q){(void)s;(void)q;}
static unsigned close_socket_calls;
void cu_esp_close_socket(uint32 sock){(void)sock;close_socket_calls++;}
const char start_up_string[]="ready\r\n";
void cu_esp_restore_flash(void){ esp_state.baud_rate=ESP_FACTORY_BAUD_RATE; esp_state.uart_baud_rate_default=ESP_FACTORY_BAUD_RATE; }
sint32 cu_esp_ap_query_join(cu_state_esp_t *s, sint8 *b, auint n){ (void)s;(void)b;(void)n;return -1; }
sint32 cu_esp_ap_start_join(cu_state_esp_t *s, const char *a, const char *b, const char *c){ (void)s;(void)a;(void)b;(void)c;return -1; }

static void out_clear(void){ esp_state.read_buf_pos_in=0; esp_state.read_buf_pos_out=0; memset(esp_state.read_buf,0,sizeof(esp_state.read_buf)); }
static const char *out_text(void){ auint n=esp_state.read_buf_pos_in; if(n>=sizeof(esp_state.read_buf)) n=sizeof(esp_state.read_buf)-1; esp_state.read_buf[n]=0; return (const char*)esp_state.read_buf; }
static int has(const char *s){ return strstr(out_text(),s)!=NULL; }
static int no(const char *s){ return strstr(out_text(),s)==NULL; }
#define CHECK(x,msg) do{ if(!(x)){ fprintf(stderr,"FAIL: %s\nOUT=[%s]\n",msg,out_text()); return __LINE__; } }while(0)

static void flash_words(uint32 at,const uint32 *w,unsigned n){
    for(unsigned i=0;i<n;i++)for(unsigned b=0;b<4;b++)test_flash[at+i*4u+b]=(uint8)(w[i]>>(8u*b));
}
/* Running-app UN_BUILD_ID, same rules as build_id() in UNTool's esp_extras.py. */
#define APP_WORDS(at,...) do{ const uint32 w_[]={__VA_ARGS__}; flash_words((at),w_,sizeof(w_)/sizeof(w_[0])); }while(0)
#define STK1 0x314b5453u
static int build_id_regression(void){
    static const uint32 sizes[]={0x800u,0xc00u,0x1000u};
    static const uint32 not_dram[]={0u,0x3ffdffffu,0x40000000u,0xffffffffu};
    static const uint32 no_id[]={0u,0xffffffffu};
    const uint32 app=0x10000u,app2=0x110000u;
    uint32 id=0;
    CHECK(!cu_esp_at_build_id(&id),"no module flash has no build ID");
    test_flash=malloc(FLASH_SIZE);
    CHECK(test_flash,"test flash");
#define BLANK() (memset(test_flash,0xff,FLASH_SIZE),id=0)
    BLANK();
    CHECK(!cu_esp_at_build_id(&id),"blank flash has no build ID");
    for(unsigned i=0;i<3;i++){
        BLANK(); APP_WORDS(app+0x15d0u,STK1,sizes[i],0x3ffea738u,0x78c42d05u,0x3ffea590u);
        CHECK(cu_esp_at_build_id(&id) && id==0x78c42d05u,"stack size literal: build ID at +12");
    }
    /* Words of the released build 2026123004: 4096-byte stack, no size literal. */
    BLANK(); APP_WORDS(app+0x15d0u,STK1,0x3ffea738u,0x2055e9bbu,0x3ffea590u);
    CHECK(cu_esp_at_build_id(&id) && id==0x2055e9bbu,"no stack size literal: build ID at +8");
    APP_WORDS(app+0x400u,STK1,0x12345678u,0x11111111u,0x22222222u);
    CHECK(cu_esp_at_build_id(&id) && id==0x2055e9bbu,"an unrelated STK1 word is skipped");
    APP_WORDS(app+0x2000u,STK1,0x800u,0x3ffea738u,0x78c42d05u);
    CHECK(cu_esp_at_build_id(&id) && id==0x78c42d05u,"the size literal layout takes precedence");
    for(unsigned i=0;i<4;i++){
        BLANK(); APP_WORDS(app+0x15d0u,STK1,not_dram[i],0x2055e9bbu,0x3ffea590u);
        CHECK(!cu_esp_at_build_id(&id),"STK1 without a DRAM pointer is not a marker");
    }
    for(unsigned i=0;i<2;i++){
        BLANK(); APP_WORDS(app+0x15d0u,STK1,0x3ffea738u,no_id[i],0x3ffea590u);
        CHECK(!cu_esp_at_build_id(&id),"an erased or zero build ID is rejected");
    }
    /* otadata sequence 2 selects the second OTA slot. */
    BLANK(); APP_WORDS(app+0x15d0u,STK1,0x3ffea738u,0x11111111u,0x3ffea590u);
    APP_WORDS(app2+0x15d0u,STK1,0x3ffea738u,0x2055e9bbu,0x3ffea590u);
    APP_WORDS(0xa000u,2u);
    APP_WORDS(0xa000u+28u,~cu_esp_at_crc(0,test_flash+0xa000u,4));
    CHECK(cu_esp_at_build_id(&id) && id==0x2055e9bbu,"build ID comes from the selected OTA slot");
#undef BLANK
    free(test_flash);test_flash=NULL;
    return 0;
}

int main(void){
    { int line=build_id_regression(); if(line)return line>255?1:line; }
    out_clear(); { sint8 c[]="AT+CWLAPOPT=1,31\r\n"; cu_esp_at_cwlapopt(c); }
    CHECK(has("OK") && no("ERROR") && esp_state.cwlap_print_mask==31 && esp_state.cwlap_sort_rssi==1,"scan options accepted");
    memset(&esp_state,0,sizeof(esp_state));
    esp_state.user_input_mode=ESP_USER_MODE_UNVARNISHED;
    esp_state.unvarnished_bytes=3;
    esp_state.num_plus=3;
    memcpy(esp_state.write_buf,"+++",3);
    esp_state.unvarnished_end_cycle=ESP_UZEBOX_CORE_FREQUENCY;
    cu_esp_update_timer_counts(1000);
    CHECK(esp_state.user_input_mode==ESP_USER_MODE_UNVARNISHED && !transparent_sends,"escape must wait for guard interval");
    cu_esp_update_timer_counts(ESP_UZEBOX_CORE_FREQUENCY);
    CHECK(esp_state.user_input_mode==ESP_USER_MODE_AT && !transparent_sends,"guarded escape must not reach network");
    memset(&esp_state,0,sizeof(esp_state));
    esp_state.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;
    esp_state.wifi_mode=2;
    esp_state.soft_ap_max_conn=4;
    esp_state.soft_ap_dhcp_lease_min=5;
    out_clear();cu_esp_at();
    CHECK(!strcmp(out_text(),"\r\nOK\r\n"),"physical RTOS AT exact CRLF bytes");
    out_clear();{sint8 c[]="AT+SLEEP?\r\n";cu_esp_at_sleep(c);}
    CHECK(!strcmp(out_text(),"+SLEEP:0\r\n\r\nOK\r\n"),"physical RTOS query exact CRLF bytes");
    out_clear();cu_esp_txp_error();
    CHECK(!strcmp(out_text(),"\r\nERROR\r\n"),"physical RTOS error exact CRLF bytes");
    esp_state.baud_rate=115200;out_clear();cu_esp_uart_emit(FALSE);
    CHECK(!strcmp(out_text(),"+UART_CUR:115273,8,1,0,0\r\n\r\nOK\r\n"),"physical RTOS UART divider query");
#ifdef CU_ESP_AT_CAPTURE_PROFILE
    /* Physical capture 30 pauses between the query payload and final OK.
     * Exercise the selected trace and ring wrap without running a host net. */
    esp_state.sleep_mode=1;esp_state.last_cycle_tick=30u*ESP_AT_MS_DELAY;
    memset(esp_state.delay_len,0,sizeof(esp_state.delay_len));
    cu_esp_at_capture_pause("AT+CIPMUX?\r\n",sizeof(esp_state.read_buf)-4u);
    CHECK(esp_state.delay_pos[0]==7u && esp_state.delay_len[0]==95948u,"physical internal pause position and deadline");
    memset(esp_state.delay_len,0,sizeof(esp_state.delay_len));
    esp_state.last_cycle_tick=29u*ESP_AT_MS_DELAY;
    cu_esp_at_capture_pause("AT+CIPMUX?\r\n",0u);
    CHECK(!esp_state.delay_len[0],"ordinary captured reply has no invented internal pause");
    esp_state.sleep_mode=0;esp_state.last_cycle_tick=0;
#endif

    esp_state.uart_double_speed=0;
    CHECK(!cu_esp_set_baud_rate(19200) && esp_state.uart_baud_bits_module==92,"normal-speed 19200 baud divisor");
    esp_state.uart_double_speed=1;
    CHECK(!cu_esp_set_baud_rate(19200) && esp_state.uart_baud_bits_module==185,"double-speed 19200 baud divisor");
    CHECK(cu_esp_set_baud_rate(0) && cu_esp_set_baud_rate(0xFFFFFFFFu),"reject invalid baud without overflow");
    /* Baud tolerance: actual AVR F/(8*(UBRR+1)) against ESP 80 MHz/round(80 MHz/baud), 2.5% limit. */
    esp_state.uart_double_speed=1;esp_state.uart_baud_bits=15;esp_state.uart_synchronous=0;
    esp_state.uart_data_bits=8;esp_state.uart_stop_bits=1;esp_state.uart_parity=0;esp_state.uart_scramble=1;
    CHECK(!cu_esp_set_baud_rate(230400) && esp_state.uart_baud_bits_module==15 && esp_state.uart_scramble,
          "230400 vs U2X UBRR 15 (223722, 3.0% slow) stays scrambled though it is the nearest divisor");
    CHECK(!cu_esp_set_baud_rate(223722) && !esp_state.uart_scramble,"exact UzeNet 223722 baud is clean");
    esp_state.uart_double_speed=0;esp_state.uart_baud_bits=186;esp_state.uart_scramble=1;
    CHECK(!cu_esp_set_baud_rate(9600) && esp_state.uart_baud_bits_module==185 && !esp_state.uart_scramble,
          "9600 vs UBRR 186 (0.3% slow) is clean on hardware");
    esp_state.uart_baud_bits=180;esp_state.uart_scramble=1;
    CHECK(!cu_esp_set_baud_rate(9600) && esp_state.uart_scramble,"9600 vs UBRR 180 (3.0% fast) stays scrambled");
    esp_state.uart_baud_bits=0;esp_state.uart_scramble=0;
    { sint8 c[]="AT+UART_DEF=9600,8,1,0,0\r\n"; cu_esp_at_uart_def(c); }
    CHECK(esp_state.uart_baud_rate_default==9600,"UART_DEF stores boot baud");
    esp_state.flash_dirty=0;
    { sint8 c[]="AT+UART_CUR=19200,8,1,0,0\r\n"; cu_esp_at_uart_cur(c); }
    CHECK(esp_state.baud_rate==19200 && esp_state.uart_baud_rate_default==9600 && !esp_state.flash_dirty,"UART_CUR preserves boot baud");
    out_clear(); { sint8 c[]="AT+UART_DEF?\r\n"; cu_esp_at_uart_def(c); }
    CHECK(has("+UART_DEF:9600,8,1,0,0"),"UART_DEF query reports saved baud");
    save_count=0; esp_state.sysstore_mode=1; esp_state.flash_dirty=0;
    { sint8 c[]="AT+CWMODE_CUR=2\r\n"; cu_esp_at_cwmode(c); }
    CHECK(esp_state.wifi_mode==2 && !save_count && !esp_state.flash_dirty,"CWMODE_CUR must not replace saved station profile");
    esp_state.translink_boot_pending=1;
    { sint8 c[]="AT+CIPMODE=0\r\n"; cu_esp_at_cipmode(c); }
    CHECK(!esp_state.translink_boot_pending,"manual command mode cancels pending saved tunnel retry");

    out_clear(); cu_esp_at_gmr();
    CHECK(has("AT version:2.3.0.0"),"modern GMR version");

    out_clear(); { sint8 c[]="AT+SYSMSG=7\r\n"; cu_esp_at_sysmsg(c); }
    CHECK(esp_state.sysmsg_flags==7 && has("OK\r\n"),"SYSMSG set");
    out_clear(); { sint8 c[]="AT+SYSMSG?\r\n"; cu_esp_at_sysmsg(c); }
    CHECK(!strcmp(out_text(),"+SYSMSG:7\r\nOK\r\n"),"physical SYSMSG query exact CRLF bytes");
    esp_state.state|=ESP_AUTOCONNECT;out_clear();
    {sint8 c[]="AT+CWAUTOCONN?\r\n";cu_esp_at_cwautoconn(c);}
    CHECK(!strcmp(out_text(),"+CWAUTOCONN:1\r\nOK\r\n"),"physical CWAUTOCONN query exact bytes");
    out_clear();{sint8 c[]="AT+CWAUTOCONN=0\r\n";cu_esp_at_cwautoconn(c);}
    out_clear();{sint8 c[]="AT+CWAUTOCONN?\r\n";cu_esp_at_cwautoconn(c);}
    CHECK(!strcmp(out_text(),"+CWAUTOCONN:0\r\nOK\r\n"),"CWAUTOCONN query reflects setter");
    esp_state.at_firmware_profile=CU_ESP_AT_FW_LEGACY_17;out_clear();
    {sint8 c[]="AT+CWAUTOCONN?\r\n";cu_esp_at_cwautoconn(c);}
    CHECK(!strcmp(out_text(),"ERROR\r\n"),"legacy CWAUTOCONN query behavior retained");
    esp_state.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;

    save_count=0; esp_state.sysstore_mode=0;
    { sint8 c[]="AT+CWSAP=\"TEST\",\"12345678\",6,3,7,1\r\n"; cu_esp_at_cwsap(c); }
    CHECK(save_count==0 && esp_state.soft_ap_max_conn==7 && esp_state.soft_ap_hidden==1,"CWSAP RAM-only when SYSSTORE=0");
    out_clear(); { sint8 c[]="AT+CWSAP?\r\n"; cu_esp_at_cwsap(c); }
    CHECK(has("+CWSAP:\"TEST\",\"12345678\",6,3,7,1\r\n"),"CWSAP full query");
    esp_state.sysstore_mode=1; out_clear();
    { sint8 c[]="AT+CWSAP=\"TEST2\",\"abcdefgh\",1,3,4,0\r\n"; cu_esp_at_cwsap(c); }
    CHECK(save_count==1,"CWSAP persisted when SYSSTORE=1");

    esp_state.state|=ESP_MUX; out_clear();
    { const uint8 d[3]={'a','b','c'}; cu_esp_cipbuf_push(&esp_state,0,d,3); sint8 c[]="AT+CIPRECVLEN?\r\n"; cu_esp_at_ciprecvlen(c); }
    CHECK(!strcmp(out_text(),"+CIPRECVLEN:3,0,0,0,0\r\n\r\nOK\r\n"),"physical RTOS CIPRECVLEN explicit zero fields");
    esp_state.at_firmware_profile=CU_ESP_AT_FW_LEGACY_17;out_clear();
    {sint8 c[]="AT+CIPRECVLEN?\r\n";cu_esp_at_ciprecvlen(c);}
    CHECK(has("+CIPRECVLEN:3,,,,\r\n"),"legacy CIPRECVLEN blank-zero format retained");
    out_clear();{sint8 c[]="AT+CIPDINFO?\r\n";cu_esp_at_cipdinfo(c);}
    CHECK(!strcmp(out_text(),"ERROR\r\n"),"legacy unsupported CIPDINFO query retained");
    esp_state.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;
    esp_state.state&=~ESP_CIPDINFO;out_clear();
    {sint8 c[]="AT+CIPDINFO?\r\n";cu_esp_at_cipdinfo(c);}
    CHECK(!strcmp(out_text(),"+CIPDINFO:false\r\nOK\r\n"),"physical CIPDINFO false query exact bytes");
    out_clear();{sint8 c[]="AT+CIPDINFO=1\r\n";cu_esp_at_cipdinfo(c);}
    CHECK(esp_state.state&ESP_CIPDINFO,"CIPDINFO setter still enables peer fields");
    out_clear();{sint8 c[]="AT+CIPDINFO?\r\n";cu_esp_at_cipdinfo(c);}
    CHECK(!strcmp(out_text(),"+CIPDINFO:true\r\nOK\r\n"),"CIPDINFO query reflects enabled peer fields");

    out_clear(); { sint8 c[]="AT+CIPSSLCCONF=5,3,0,0\r\n"; cu_esp_at_cipsslcconf(c); }
    for(int i=0;i<ESP_MAX_LINKS;i++) CHECK(esp_state.ssl_auth_mode[i]==3,"SSL all-link CCONF");
    out_clear(); { sint8 c[]="AT+CIPSSLCSNI=5,\"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-\"\r\n"; cu_esp_at_cipsslcsni(c); }
    for(int i=0;i<ESP_MAX_LINKS;i++) CHECK(strlen((char*)esp_state.ssl_sni[i])==64,"64-byte SNI all links");
    out_clear(); { sint8 c[]="AT+CIPSSLCALPN=5,5,\"h2\",\"http/1.1\",\"mqtt\",\"x\",\"y\"\r\n"; cu_esp_at_cipsslcalpn(c); }
    for(int i=0;i<ESP_MAX_LINKS;i++) CHECK(esp_state.ssl_alpn_count[i]==5 && !strcmp((char*)esp_state.ssl_alpn4[i],"y"),"five ALPN all links");
    out_clear(); { sint8 c[]="AT+CIPSSLCPSK=5,\"identity\",\"hint\"\r\n"; cu_esp_at_cipsslcpsk(c); }
    for(int i=0;i<ESP_MAX_LINKS;i++) CHECK(!strcmp((char*)esp_state.ssl_psk_id[i],"identity")&&!strcmp((char*)esp_state.ssl_psk_key[i],"hint"),"PSK wire state");

    out_clear(); { sint8 c[]="AT+CIPSSLCCIPHER?\r\n"; cu_esp_at_cipsslccipher(c); }
    CHECK(has("+CIPSSLCCIPHER:0,0x") && no("ECDHE"),"cipher query is ESP IDs only");

    out_clear(); { sint8 c[]="AT+CMD?\r\n"; cu_esp_at_cmd(c); }
    CHECK(has("\"AT+CWDHCPS\"") && has("\"AT+CIFSR\"") && has("\"AT+CIPDNS\"") && has("\"AT+MDNS\"") && has("\"AT+MQTTUSERCFG\""),"CMD contains stock groups");
    CHECK(no("CIPSSLCPSKHEX"),"2.3 CMD excludes later PSKHEX extension");

    CHECK(cu_esp_at_dispatch_find("CIPSTATE",8u)!=NULL,"exact dispatcher finds command");
    CHECK(cu_esp_at_dispatch_find("CIPSTATEX",9u)==NULL,"exact dispatcher rejects prefix extension");
    out_clear(); cu_esp_txi((sint32)(-2147483647-1));
    CHECK(!strcmp(out_text(),"-2147483648"),"direct integer formatter handles INT32_MIN");

    /* ESP8266 stock MQTT command limits/wire responses. */
    out_clear(); { sint8 c[]="AT+MQTTUSERCFG=0,1,\"id\",\"user\",\"pass\",0,0,\"/mqtt\"\r\n"; cu_esp_at_mqttusercfg(c); }
    CHECK(esp_state.mqtt_user_configured==1u && esp_state.mqtt_scheme==1u && has("OK\r\n"),"MQTTUSERCFG stock TCP scheme");
    out_clear(); { sint8 c[]="AT+MQTTUSERCFG=0,2,\"id\",\"\",\"\",0,0,\"\"\r\n"; cu_esp_at_mqttusercfg(c); }
    CHECK(has("ERROR\r\n"),"ESP8266 stock MQTT rejects TLS schemes");
    out_clear(); { sint8 c[]="AT+MQTTLONGUSERNAME=0,1024\r\n"; cu_esp_at_mqttlongusername(c); }
    CHECK(esp_state.mqtt_input_expected==1024u && has("OK\r\n>"),"MQTTLONGUSERNAME accepts 1024 bytes");
    esp_state.mqtt_input_kind=CU_ESP_MQTT_INPUT_NONE; esp_state.mqtt_input_expected=0u; esp_state.rx_await_bytes=0u;
    out_clear(); { sint8 c[]="AT+MQTTPUBRAW=0,\"t\",500,0,0\r\n"; cu_esp_at_mqttpubraw(c); }
    CHECK(esp_state.mqtt_input_expected==500u && has("OK\r\n>"),"MQTTPUBRAW stock 512-byte packet budget accepts fitting payload");
    esp_state.mqtt_input_kind=CU_ESP_MQTT_INPUT_NONE; esp_state.mqtt_input_expected=0u; esp_state.rx_await_bytes=0u;
    out_clear(); { sint8 c[]="AT+MQTTPUBRAW=0,\"t\",507,0,0\r\n"; cu_esp_at_mqttpubraw(c); }
    CHECK(has("ERROR\r\n"),"MQTTPUBRAW rejects packet beyond stock 512-byte MQTT buffer");
    mqtt_stub_state=1u; mqtt_stub_sub_count=1u; out_clear(); { sint8 c[]="AT+MQTTSUB?\r\n"; cu_esp_at_mqttsub(c); }
    CHECK(has("+MQTTSUB:0,6,\"demo/topic\",1\r\n"),"MQTTSUB query includes connected/subscribed state");
    out_clear(); { sint8 c[]="AT+MQTTSUB=0,\"demo/topic\",1\r\n"; cu_esp_at_mqttsub(c); }
    CHECK(has("ALREADY SUBSCRIBE\r\n") && has("OK\r\n"),"duplicate MQTT subscription wire response");
    out_clear(); { sint8 c[]="AT+MQTTUNSUB=0,\"missing/topic\"\r\n"; cu_esp_at_mqttunsub(c); }
    CHECK(has("NO UNSUBSCRIBE\r\n") && has("OK\r\n"),"missing MQTT unsubscribe wire response");

    /* Separate UzeNet-only saved link (UZENET_LINK.md): stock translink_*
     * belongs to user programs; UzeNet link is saved separately, held at boot,
     * and started only by AT+UNLINK or PA7 trigger. Stock firmware answers ERROR. */
    esp_state.at_firmware_profile=CU_ESP_AT_FW_UZENET;
    esp_state.translink_enabled=1;esp_state.translink_kind=CU_ESP_TRANSLINK_TCP;
    esp_state.translink_port=1234;snprintf((char*)esp_state.translink_host,sizeof(esp_state.translink_host),"stock.example");
    esp_state.uzenet_link_enabled=0;esp_state.uzenet_link_active=0;
    esp_state.translink_state=0;esp_state.translink_boot_pending=0;
    out_clear(); { sint8 c[]="AT+UNLINK?\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("+UNLINK:0,0\r\n\r\nOK\r\n"),"UNLINK query reports no saved UzeNet link");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE?\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("ERROR"),"UNLINKSAVE? fails when no UzeNet link is saved");
    out_clear(); { sint8 c[]="AT+UNLINK=1\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("ERROR"),"UNLINK=1 setup handler removed");
    out_clear(); { sint8 c[]="AT+UNLINK=0\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("ERROR"),"UNLINK=0 setup handler removed");
    out_clear(); { sint8 c[]="AT+UNLINK\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("ERROR") && !esp_state.translink_boot_pending,"UNLINK with nothing held is an error");
    /* Validation errors */
    save_count=0;
    out_clear(); { sint8 c[]="AT+UNLINKSAVE=\"uzenet.us\",34567,\"TCP\"\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("ERROR") && !esp_state.uzenet_link_enabled && save_count==0,"UNLINKSAVE rejects non-SSL kind");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE=\"uzenet.us\",65536,\"SSL\"\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("ERROR") && !esp_state.uzenet_link_enabled,"UNLINKSAVE rejects out-of-range port");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE=\"uzenet.us\",34567,\"SSL\",0,10,3,0\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("ERROR") && !esp_state.uzenet_link_enabled,"UNLINKSAVE rejects 7-arg partial TLS tuple");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE=\"uzenet.us\",34567,\"SSL\",7201\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("ERROR") && !esp_state.uzenet_link_enabled,"UNLINKSAVE rejects keepalive > 7200");
    /* Valid save (defaults + full 8-arg form) does not touch stock translink_* */
    out_clear(); { sint8 c[]="AT+UNLINKSAVE=\"uzenet.us\",34567,\"SSL\",60\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("OK") && save_count==1 && esp_state.uzenet_link_enabled==1 && esp_state.uzenet_link_kind==1 &&
          esp_state.uzenet_link_port==34567 && esp_state.uzenet_link_keepalive==60 && esp_state.uzenet_link_reconnect==10 &&
          esp_state.uzenet_link_auth==3 && esp_state.uzenet_link_ca==1 && esp_state.translink_state==1 &&
          esp_state.translink_enabled==1 && esp_state.translink_port==1234 && !strcmp((char*)esp_state.translink_host,"stock.example"),
          "UNLINKSAVE saves separate link without touching stock translink");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE?\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("+UNLINKSAVE:\"uzenet.us\",34567,\"SSL\",60\r\n\r\nOK\r\n"),"UNLINKSAVE? reports saved link");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE=\"v6.uzenet.us\",34567,\"SSLv6\",30,25,2,1,2\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("OK") && esp_state.uzenet_link_kind==2 && esp_state.uzenet_link_reconnect==25 &&
          esp_state.uzenet_link_auth==2 && esp_state.uzenet_link_pki==1 && esp_state.uzenet_link_ca==2,
          "UNLINKSAVE accepts full 8-arg SSLv6 form");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE?\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("+UNLINKSAVE:\"v6.uzenet.us\",34567,\"SSLv6\",30\r\n\r\nOK\r\n"),"UNLINKSAVE? reports SSLv6 link");
    out_clear(); { sint8 c[]="AT+UNLINK?\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("+UNLINK:1,1\r\n\r\nOK\r\n"),"UNLINK? reports saved and held");
    /* AT+UNLINK closes running stock link while keeping stock config intact */
    esp_state.cip_mode=1;esp_state.user_input_mode=ESP_USER_MODE_UNVARNISHED;close_socket_calls=0;
    out_clear(); { sint8 c[]="AT+UNLINK\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("OK\r\n\r\n>") && esp_state.translink_state==2 && esp_state.translink_boot_pending==1 &&
          esp_state.uzenet_link_active==1 && esp_state.cip_mode==0 && esp_state.user_input_mode==ESP_USER_MODE_AT &&
          close_socket_calls==ESP_MAX_LINKS && esp_state.translink_enabled==1 && esp_state.translink_port==1234,
          "UNLINK stops stock link and activates separate UzeNet link");
    out_clear(); { sint8 c[]="AT+UNLINK\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("ERROR"),"a started link cannot start again");
    /* RST clears RAM-only uzenet_link_active, holds UzeNet link, keeps stock boot_pending */
    cu_esp_at_rst();
    CHECK(esp_state.uzenet_link_active==0 && esp_state.translink_state==1 && esp_state.translink_boot_pending==1,
          "RST returns UzeNet link to held and keeps stock boot link pending");
    /* AT+UNLINKDEL clears saved UzeNet link without touching stock translink */
    save_count=0;
    out_clear(); { sint8 c[]="AT+UNLINKDEL\r\n"; cu_esp_at_unlinkdel(c); }
    CHECK(has("OK") && save_count==1 && esp_state.uzenet_link_enabled==0 && esp_state.translink_state==0 &&
          esp_state.translink_enabled==1 && esp_state.translink_port==1234,"UNLINKDEL clears only UzeNet link");
    /* The firmware registers only +UZFW, +F and +FD (un_esp.inc): every
     * AT+UN* command now answers ERROR; SYS_CTL replaced them. */
    CHECK(!cu_esp_at_dispatch_find("UNLINK",6) && !cu_esp_at_dispatch_find("UNLINKDEL",9) &&
          !cu_esp_at_dispatch_find("UNLINKSAVE",10) && !cu_esp_at_dispatch_find("UNCRASH",7) &&
          !cu_esp_at_dispatch_find("UNMUX",5) && !cu_esp_at_dispatch_find("UNROOM",6) &&
          !cu_esp_at_dispatch_find("UNRETURN",8) && cu_esp_at_dispatch_find("UZFW",4) &&
          cu_esp_at_dispatch_find("F",1) && cu_esp_at_dispatch_find("FD",2),
          "only UZFW, F and FD remain as UzeNet AT commands");
    out_clear(); { sint8 c[]="AT+UNCRASH?\r\n"; cu_esp_at_uncrash(c); }
    CHECK(has("+UNCRASH:1,0,0,0x00000000,0x00000000\r\n\r\nOK"),"UNCRASH reports power-on and no crash");
    out_clear(); { sint8 c[]="AT+UNCRASH\r\n"; cu_esp_at_uncrash(c); }
    CHECK(has("OK") && no("ERROR"),"UNCRASH clears");
    /* AT+F receive filter and feature policy (UzeNet firmware). */
    CHECK(cu_esp_at_dispatch_find("F",1)->id==CU_AT_ID_F && cu_esp_at_dispatch_find("FD",2)->id==CU_AT_ID_FD,"F and FD dispatch");
    esp_state.un_rx_mask=0u;esp_state.un_mode_saved=0u;esp_state.wifi_mode=ESP_WIFI_MODE_SOFTAP_STATION;
    out_clear(); { sint8 c[]="AT+F=?\r\n"; cu_esp_at_f(c); }
    CHECK(has("+F:3FFF\r\n\r\nOK\r\n"),"F=? reports the supported bits");
    out_clear(); { sint8 c[]="AT+F=3ffe\r\n"; cu_esp_at_f(c); }
    CHECK(has("OK") && esp_state.un_rx_mask==0x3ffe && esp_state.wifi_mode==ESP_WIFI_MODE_STATION,"F=3ffe sets the mask and drops the softAP");
    out_clear(); { sint8 c[]="AT+F?\r\n"; cu_esp_at_f(c); }
    CHECK(has("+F:3FFE\r\n\r\nOK\r\n"),"F? reports the mask");
    out_clear(); { sint8 c[]="AT+FD?\r\n"; cu_esp_at_fd(c); }
    CHECK(has("+FD:3FFE,3FFF,0,0,0,0,0,0\r\n") && has("+FCLASS:7,0,0\r\n\r\nOK"),"FD? reports the mask and empty counters");
    out_clear(); { sint8 c[]="AT+CWMODE=3\r\n"; cu_esp_at_cwmode(c); }
    CHECK(has("ERROR") && esp_state.wifi_mode==ESP_WIFI_MODE_STATION,"NO_SOFTAP refuses AP modes");
    out_clear(); { sint8 c[]="AT+CWLAP\r\n"; cu_esp_at_cwlap(c); }
    CHECK(has("ERROR"),"NO_SCAN refuses CWLAP");
    out_clear(); { sint8 c[]="AT+CWSTARTSMART\r\n"; cu_esp_at_cwstartsmart(c); }
    CHECK(has("ERROR") && !(esp_state.state&ESP_SMARTCONFIG_ACTIVE),"NO_PROVISION refuses SmartConfig");
    save_count=0;
    out_clear(); { sint8 c[]="AT+F=4000\r\n"; cu_esp_at_f(c); }
    CHECK(has("ERROR") && esp_state.un_rx_mask==0x3ffe,"F refuses unsupported bits");
    out_clear(); { sint8 c[]="AT+F=12345\r\n"; cu_esp_at_f(c); }
    CHECK(has("ERROR"),"F refuses more than four digits");
    out_clear(); { sint8 c[]="AT+F=0\r\n"; cu_esp_at_f(c); }
    CHECK(has("OK") && esp_state.un_rx_mask==0u && esp_state.wifi_mode==ESP_WIFI_MODE_SOFTAP_STATION && save_count==0,"F=0 restores the softAP without saving");
    out_clear(); { sint8 c[]="AT+F=800\r\n"; cu_esp_at_f(c); }
    cu_esp_at_rst();
    CHECK(esp_state.un_rx_mask==0u && esp_state.wifi_mode==ESP_WIFI_MODE_SOFTAP_STATION,"RST clears the mask and restores the mode");

    /* AT 1.7 _CUR/_DEF compatibility (PR #60: AT17_COMPAT.md). */
    save_count=0; esp_state.sysstore_mode=0; esp_state.wifi_mode=1;
    out_clear(); { sint8 c[]="AT+CWMODE_CUR?\r\n"; cu_esp_at_cwmode(c); }
    CHECK(has("+CWMODE_CUR:1\r\n"),"CWMODE_CUR query echoes suffix");
    out_clear(); { sint8 c[]="AT+CWMODE_DEF=3\r\n"; cu_esp_at_cwmode(c); }
    CHECK(has("OK") && esp_state.wifi_mode==3 && save_count==1,"CWMODE_DEF saves even when SYSSTORE=0");
    out_clear(); { sint8 c[]="AT+CWMODE_DEF?\r\n"; cu_esp_at_cwmode(c); }
    CHECK(has("+CWMODE_DEF:3\r\n"),"CWMODE_DEF query echoes suffix");
    save_count=0; esp_state.sysstore_mode=1;
    out_clear(); { sint8 c[]="AT+SYSMSG_CUR=3\r\n"; cu_esp_at_sysmsg(c); }
    CHECK(has("OK") && esp_state.sysmsg_flags==3 && save_count==0,"SYSMSG_CUR does not save when SYSSTORE=1");
    out_clear(); { sint8 c[]="AT+SYSMSG_CUR?\r\n"; cu_esp_at_sysmsg(c); }
    CHECK(has("+SYSMSG_CUR:3\r\n"),"SYSMSG_CUR query echoes suffix");
    esp_state.sysstore_mode=0;
    out_clear(); { sint8 c[]="AT+SYSMSG_DEF=2\r\n"; cu_esp_at_sysmsg(c); }
    CHECK(has("OK") && esp_state.sysmsg_flags==2 && save_count==1,"SYSMSG_DEF saves when SYSSTORE=0");
    out_clear(); { sint8 c[]="AT+SYSMSG_DEF?\r\n"; cu_esp_at_sysmsg(c); }
    CHECK(has("+SYSMSG_DEF:2\r\n"),"SYSMSG_DEF query echoes suffix");
    esp_state.lan.dhcp_enable_ap=0; esp_state.lan.dhcp_enable_sta=0;
    out_clear(); { sint8 c[]="AT+CWDHCP_CUR=0,1\r\n"; cu_esp_at_cwdhcp(c); }
    CHECK(has("OK") && esp_state.lan.dhcp_enable_ap==1 && esp_state.lan.dhcp_enable_sta==0,"CWDHCP_CUR mode 0 enables AP");
    out_clear(); { sint8 c[]="AT+CWDHCP_CUR?\r\n"; cu_esp_at_cwdhcp(c); }
    CHECK(has("+CWDHCP_CUR:1\r\n"),"CWDHCP_CUR reports AP in bit 0");
    out_clear(); { sint8 c[]="AT+CWDHCP?\r\n"; cu_esp_at_cwdhcp(c); }
    CHECK(has("+CWDHCP:2\r\n"),"plain CWDHCP reports AP in bit 1");
    out_clear(); { sint8 c[]="AT+CWDHCP_DEF=1,1\r\n"; cu_esp_at_cwdhcp(c); }
    CHECK(has("OK") && esp_state.lan.dhcp_enable_sta==1,"CWDHCP_DEF mode 1 enables STA");
    out_clear(); { sint8 c[]="AT+CWDHCP_DEF?\r\n"; cu_esp_at_cwdhcp(c); }
    CHECK(has("+CWDHCP_DEF:3\r\n"),"CWDHCP_DEF reports both bits");
    out_clear(); { sint8 c[]="AT+CWDHCP_DEF=3,1\r\n"; cu_esp_at_cwdhcp(c); }
    CHECK(has("ERROR"),"CWDHCP_DEF rejects out-of-range 1.7 mode");
    out_clear(); { sint8 c[]="AT+CWDHCPS_CUR?\r\n"; cu_esp_at_cwdhcps(c); }
    CHECK(has("+CWDHCPS_CUR:"),"CWDHCPS_CUR query echoes suffix");
    snprintf((char*)esp_state.dns_server[0],sizeof(esp_state.dns_server[0]),"1.1.1.1");
    snprintf((char*)esp_state.dns_server[1],sizeof(esp_state.dns_server[1]),"8.8.8.8");
    out_clear(); { sint8 c[]="AT+CIPDNS_CUR?\r\n"; cu_esp_at_cipdns(c); }
    CHECK(has("+CIPDNS_CUR:1.1.1.1\r\n+CIPDNS_CUR:8.8.8.8\r\n"),"CIPDNS_CUR prints one server per line");
    out_clear(); { sint8 c[]="AT+CIPDNS?\r\n"; cu_esp_at_cipdns(c); }
    CHECK(has("+CIPDNS:"),"plain CIPDNS retains combined 2.3 reply");
    esp_state.state|=ESP_AP_CONNECTED;
    snprintf((char*)esp_state.wifi_name,sizeof(esp_state.wifi_name),"home");
    snprintf((char*)esp_state.wifi_mac,sizeof(esp_state.wifi_mac),"18:fe:35:98:d3:7b");
    esp_state.wifi_channel=11; esp_state.wifi_rssi=-52; esp_state.wifi_pci_en=0;
    out_clear(); { sint8 c[]="AT+CWJAP_CUR?\r\n"; cu_esp_at_cwjap(c); }
    CHECK(has("+CWJAP_CUR:\"home\",\"18:fe:35:98:d3:7b\",11,-52,0\r\nOK\r\n"),"CWJAP_CUR ends at pci_en");
    CHECK(cu_esp_at_dispatch_find("CWCOUNTRY",9u)!=NULL,"dispatch table includes CWCOUNTRY");
    out_clear(); { sint8 c[]="AT+CWCOUNTRY_CUR=1,\"US\",1,11\r\n"; cu_esp_at_cwcountry(c); }
    CHECK(has("OK") && esp_state.country_policy==1 && !strcmp((char*)esp_state.country_code,"US") && esp_state.country_count==11,"CWCOUNTRY_CUR sets country");
    out_clear(); { sint8 c[]="AT+CWCOUNTRY_CUR?\r\n"; cu_esp_at_cwcountry(c); }
    CHECK(has("+CWCOUNTRY_CUR:1,\"US\",1,11\r\n"),"CWCOUNTRY_CUR query echoes suffix");
    out_clear(); { sint8 c[]="AT+CWCOUNTRY_DEF=1,\"US\",1,11\r\n"; cu_esp_at_cwcountry(c); }
    CHECK(has("ERROR"),"CWCOUNTRY_DEF answers ERROR");
    /* AT+RESTORE runs the single following boot at 115200 while keeping saved 9600. */
    esp_state.baud_rate=57600; esp_state.uart_baud_rate_default=57600;
    out_clear(); { sint8 c[]="AT+RESTORE\r\n"; cu_esp_at_restore(c); }
    CHECK(has("OK") && has("ready\r\n") && esp_state.baud_rate==115200 && esp_state.uart_baud_rate_default==9600,"RESTORE boots once at 115200 with saved 9600");
    out_clear(); cu_esp_at_rst();
    CHECK(esp_state.baud_rate==9600 && esp_state.uart_baud_rate_default==9600,"subsequent RST returns to saved 9600");

    esp_state.at_firmware_profile=CU_ESP_AT_FW_ESPAT_230;
    out_clear(); { sint8 c[]="AT+UNLINK?\r\n"; cu_esp_at_unlink(c); }
    CHECK(has("ERROR"),"stock firmware has no UNLINK");
    out_clear(); { sint8 c[]="AT+UNLINKSAVE?\r\n"; cu_esp_at_unlinksave(c); }
    CHECK(has("ERROR"),"stock firmware has no UNLINKSAVE");
    out_clear(); { sint8 c[]="AT+UNLINKDEL\r\n"; cu_esp_at_unlinkdel(c); }
    CHECK(has("ERROR"),"stock firmware has no UNLINKDEL");
    out_clear(); { sint8 c[]="AT+UNCRASH?\r\n"; cu_esp_at_uncrash(c); }
    CHECK(has("ERROR"),"stock firmware has no UNCRASH");
    out_clear(); { sint8 c[]="AT+F=3ffe\r\n"; cu_esp_at_f(c); }
    CHECK(has("ERROR"),"stock firmware has no F");

    puts("esp_at23_regression: PASS");
    return 0;
}
