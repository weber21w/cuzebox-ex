/*
 * CUzeBox-EX host adapter for the stock-firmware boot stream / local BL6
 * browser service (CONFIG_UN_BOOT_STREAM, firmware/un_boot.inc and
 * firmware/un_boot_browser.inc). Included inside cu_esp_uzenet.c after
 * cu_esp_uzenet_net.inc; uses the identical portable un_boot_stream.c.
 *
 * Firmware -> emulator mapping:
 *  - at_port_read_data (raw AVR->ESP UART)   : bytes handed to the
 *    cu_uzenet_uart_write hook. Owned modes keep them in un_boot_rx (the
 *    firmware's UART RX FIFO) until un_boot_poll() would read them.
 *  - un_boot_up (bytes the AT core reads)    : replayed into the stock AT /
 *    transparent input path with cu_uart_esp_replay().
 *  - un_at_write (AT core -> AVR, i.e. server bytes in transparent mode):
 *    cu_uzenet_stock_write() -> cu_boot_stream_server().
 *  - at_port_write_data (local UART output)  : un_raw_write().
 *  - un_boot_connection_epoch                : transparent-state changes
 *    sampled on every entry point.
 * The firmware frees its scratch block when idle; the emulator keeps it
 * static (allocation therefore never fails here).
 */
#include "third_party/uzenet/include/un_boot_stream.h"

/* Provided by cu_uart.c: deliver bytes to the stock ESP AT / transparent
 * input path exactly as if they had arrived after cu_uzenet_uart_write(). */
extern void cu_uart_esp_replay(const uint8 *bytes, auint n, auint cycle);

enum { UNB_OFF, UNB_BROWSER, UNB_DRAIN, UNB_GREETING, UNB_SWITCH, UNB_ACTIVE, UNB_RESTORE, UNB_COMPLETE, UNB_FAILED };
#define UNB_CACHE_SLOTS 32
#define UNB_REFRESH_MS 5000u
#define UNB_STALE_MS 15000u
#define UNB_ROW_MS 1000u
enum { UNB_PING=0x37, UNB_PONG=0x38 };

static UnBootStream un_boot_stream;
static struct {
    uint8_t crc[4],tag,used,valid,pending,tiles[5];
    uint32_t checked,asked;
} un_boot_cache[UNB_CACHE_SLOTS];
static struct {uint8_t crc[4],used,reply,want;uint32_t seen;} un_boot_rows[16];
static uint8_t un_boot_mode,un_boot_match,un_boot_greeting[8],un_boot_greeting_n;
static uint8_t un_boot_decoded[4],un_boot_decoded_n,un_boot_skip;
static uint8_t un_boot_query[5];
static uint32_t un_boot_query_at;
static uint8_t un_boot_up[1024];
static uint16_t un_boot_up_head,un_boot_up_count;
static uint32_t un_boot_at;
static bool un_boot_restored,un_boot_released,un_boot_returning;
/* Browser state (un_boot_browser.inc). */
static uint8_t un_boot_cache_next,un_boot_row_next;
static uint8_t un_boot_status[10],un_boot_status_n,un_boot_marker;
static uint8_t un_boot_beacon_n;
static bool un_boot_fence_sent;
static uint32_t un_boot_connection_epoch,un_boot_seen_epoch,un_boot_probe_at;
static bool un_boot_server_ready,un_boot_probed,un_boot_probe_pending;
static bool un_boot_probe_want;
static uint32_t un_boot_probe_request_at;
static bool un_boot_discovery,un_boot_action;
static uint8_t un_boot_local[16],un_boot_local_n,un_boot_local_pos;
/* Emulator-only plumbing. */
static uint8_t un_boot_rx[1024];          /* AVR bytes waiting in the "UART FIFO" */
static uint16_t un_boot_rx_head,un_boot_rx_count;
static bool un_boot_transparent_last;
static bool un_boot_replaying;            /* replayed bytes bypass the hook chain */
static bool un_boot_reinjecting;
static uint32_t un_boot_wait_at;          /* at_port_wait_write_complete(250) */

static void un_boot_fail(void);
static void un_boot_observe(uint8_t);
static void un_boot_return(void);

static bool cu_boot_stream_enabled(void){return cu_uzenet_has(CU_UN_FEAT_BOOT_STREAM);}
static bool un_boot_owned(void){return un_boot_mode!=UNB_OFF;}
static bool un_boot_transparent(void)
{
    cu_state_esp_t *es=cu_esp_get_state();
    return es->user_input_mode==ESP_USER_MODE_UNVARNISHED && es->link_state[0]==CU_ESP_LS_OPEN;
}
/* un_at_status(): every transparent transition bumps the connection epoch. */
static void un_boot_epoch_sample(void)
{
    bool t=un_boot_transparent();
    if(t!=un_boot_transparent_last){un_boot_transparent_last=t;++un_boot_connection_epoch;}
}
static unsigned un_boot_out_free(void)
{
    cu_state_esp_t *es=cu_esp_get_state();
    unsigned used=un_output_used();
    unsigned cap=(unsigned)sizeof(es->read_buf)-1u;
    return used<cap?cap-used:0u;
}
/* at_port_write_data(): bounded raw UART output toward the AVR. */
static int un_boot_uart(void *unused,const uint8_t *p,size_t n)
{
    (void)unused;
    unsigned room=un_boot_out_free();
    if(n>room)n=room;
    if(n)un_raw_write(p,(unsigned)n);
    return (int)n;
}
static int un_boot_forward(void *unused,const uint8_t *p,size_t n)
{
    (void)unused;
    if(un_boot_returning)return (int)n;
    size_t used=0;
    while(used<n && un_boot_up_count<sizeof(un_boot_up)){
        un_boot_up[(un_boot_up_head+un_boot_up_count)%sizeof(un_boot_up)]=p[used++];
        ++un_boot_up_count;
    }
    return (int)used;
}
static void un_boot_quote_byte(uint8_t b)
{
    un_boot_forward(NULL,&b,1);
    if(b=='+'){uint8_t zero=0;un_boot_forward(NULL,&zero,1);}
}
static bool un_boot_eligible(void)
{
    return !un_capture && !un_session.active && cu_esp_get_state()->baud_rate==9600u;
}
static void un_boot_replay(const uint8_t *p,unsigned n)
{
    if(!n)return;
    un_boot_replaying=true;
    cu_uart_esp_replay((const uint8 *)p,(auint)n,(auint)un_now_cycle);
    un_boot_replaying=false;
}
/* The AT core reading un_boot_up (un_at_read/un_boot_read/un_boot_idle). */
static void un_boot_up_drain(void)
{
    if(!un_boot_up_count)return;
    if(un_boot_mode==UNB_BROWSER && !un_boot_transparent()){un_boot_up_count=0;return;}
    if(un_boot_mode==UNB_RESTORE)return;
    uint8_t chunk[64];
    while(un_boot_up_count){
        unsigned n=0;
        while(n<sizeof(chunk) && un_boot_up_count){
            chunk[n++]=un_boot_up[un_boot_up_head];
            un_boot_up_head=(uint16_t)((un_boot_up_head+1u)%sizeof(un_boot_up));
            --un_boot_up_count;
        }
        un_boot_replay(chunk,n);
    }
    if(un_boot_mode==UNB_DRAIN)un_boot_fence_sent=true;
}
static void un_boot_rx_discard(void){un_boot_rx_head=un_boot_rx_count=0;}
static bool un_boot_rx_pop(uint8_t *b)
{
    if(!un_boot_rx_count)return false;
    *b=un_boot_rx[un_boot_rx_head];
    un_boot_rx_head=(uint16_t)((un_boot_rx_head+1u)%sizeof(un_boot_rx));
    --un_boot_rx_count;
    return true;
}

/* ---- un_boot_browser.inc ---- */
static void un_boot_browser_reset(void)
{
    memset(un_boot_cache,0,sizeof(un_boot_cache));
    memset(un_boot_rows,0,sizeof(un_boot_rows));
    un_boot_cache_next=un_boot_row_next=un_boot_status_n=un_boot_marker=0;
    un_boot_beacon_n=0;
    un_boot_server_ready=un_boot_probed=un_boot_probe_pending=false;
    un_boot_probe_want=false;
    un_boot_discovery=un_boot_action=false;
    un_boot_local_n=un_boot_local_pos=0;
}
static void un_boot_browser_epoch(void)
{
    if(un_boot_seen_epoch==un_boot_connection_epoch)return;
    un_boot_seen_epoch=un_boot_connection_epoch;
    if(un_boot_returning)return;
    uint8_t n=un_boot_local_n,pos=un_boot_local_pos;
    bool action=un_boot_action;
    un_boot_browser_reset();
    if(un_boot_mode==UNB_DRAIN){
        un_boot_rx_discard();
        un_boot_stream_abort(&un_boot_stream);un_boot_up_count=un_boot_skip=0;
        un_boot_mode=UNB_FAILED;un_boot_restored=false;return;
    }
    if(pos){un_boot_local_n=n;un_boot_local_pos=pos;}
    if(un_boot_mode==UNB_BROWSER){un_boot_up_count=0;un_boot_action=action;}
    else if(un_boot_owned())un_boot_fail();
}
static bool un_boot_hold_game(void)
{
    uint8_t b;
    while(un_boot_rx_count){
        if(un_boot_stream.count>=UN_BOOT_BUFFER){un_boot_fail();return false;}
        (void)un_boot_rx_pop(&b);
        un_boot_stream.data[un_boot_stream.count++]=b;
    }
    return true;
}
static void un_boot_release(void)
{
    un_boot_local_n=un_boot_local_pos=0;
    if(un_boot_transparent() && !un_boot_returning &&
       (un_boot_mode==UNB_BROWSER || un_boot_mode==UNB_GREETING)){
        un_boot_stream_init(&un_boot_stream);
        un_boot_quote_byte(UNB_PING);un_boot_fence_sent=false;
        un_boot_mode=UNB_DRAIN;un_boot_at=un_now();return;
    }
    un_boot_browser_reset();un_boot_returning=false;
    un_boot_mode=UNB_OFF;un_boot_match=0;un_boot_released=true;
}
static void un_boot_release_done(void)
{
    if(!un_boot_hold_game())return;
    un_boot_up_count=0;
    un_boot_forward(NULL,un_boot_stream.data,un_boot_stream.count);
    un_boot_stream.count=0;un_boot_browser_reset();
    un_boot_mode=UNB_OFF;un_boot_match=0;un_boot_released=true;
}
static int un_boot_cache_find(const uint8_t *crc,bool create)
{
    for(unsigned i=0;i<UNB_CACHE_SLOTS;++i)
        if(un_boot_cache[i].used && !memcmp(un_boot_cache[i].crc,crc,4))return (int)i;
    if(create)for(unsigned n=0;n<UNB_CACHE_SLOTS;++n){
        unsigned i=un_boot_cache_next++%UNB_CACHE_SLOTS;
        if(un_boot_cache[i].pending && un_now()-un_boot_cache[i].asked<UNB_REFRESH_MS)continue;
        memset(&un_boot_cache[i],0,sizeof(un_boot_cache[i]));
        memcpy(un_boot_cache[i].crc,crc,4);un_boot_cache[i].used=1;return (int)i;
    }
    return -1;
}
static void un_boot_status_request(const uint8_t *body)
{
    if(body[0]>=0xf0){
        un_boot_action=true;
        if(!un_boot_local_pos)un_boot_local_n=0;
        if(un_boot_transparent()){
            un_boot_quote_byte('?');
            for(unsigned i=0;i<5;++i)un_boot_quote_byte(body[i]);
        }else un_boot_return();
        return;
    }
    if(body[0]>=16)return;
    un_boot_action=false;
    if(!un_boot_server_ready){un_boot_probe_want=true;un_boot_probe_request_at=un_now();}
    unsigned row=body[0];
    memcpy(un_boot_rows[row].crc,body+1,4);
    un_boot_rows[row].used=un_boot_rows[row].reply=un_boot_rows[row].want=1;
    un_boot_rows[row].seen=un_now();
}
static void un_boot_status_result(void)
{
    uint8_t tag=un_boot_status[0];
    if(tag>=16)return;
    for(unsigned j=5;j<10;++j)if(un_boot_status[j]>=95)return;
    int i=un_boot_cache_find(un_boot_status+1,false);
    if(i<0 || !un_boot_cache[i].pending || un_boot_cache[i].tag!=tag)return;
    un_boot_cache[i].pending=0;un_boot_cache[i].valid=1;
    memcpy(un_boot_cache[i].tiles,un_boot_status+5,5);un_boot_cache[i].checked=un_now();
    for(unsigned row=0;row<16;++row)
        if(un_boot_rows[row].used && !memcmp(un_boot_rows[row].crc,un_boot_status+1,4))
            un_boot_rows[row].reply=1;
}
static void un_boot_browser_server(uint8_t b)
{
    static const uint8_t marker[]={'U','N','F','S',0x1b};
    if(un_boot_beacon_n){--un_boot_beacon_n;return;}
    if(un_boot_status_n){
        un_boot_status[un_boot_status_n-1]=b;
        if(++un_boot_status_n==11){
            un_boot_status_n=0;
            if(un_boot_mode==UNB_BROWSER)un_boot_status_result();
        }
        return;
    }
    if(b=='!'){un_boot_beacon_n=3;un_boot_marker=0;return;}
    if(b=='='){un_boot_status_n=1;un_boot_marker=0;return;}
    if(un_boot_mode==UNB_DRAIN && b==UNB_PONG && un_boot_fence_sent){
        un_boot_release_done();return;
    }
    if(b==marker[un_boot_marker])++un_boot_marker;
    else un_boot_marker=b=='U'?1:0;
    if(un_boot_marker==4){un_boot_server_ready=true;un_boot_probe_pending=false;}
    if(un_boot_marker!=5)return;
    if(un_boot_mode==UNB_DRAIN){un_boot_marker=0;return;}
    if(!un_boot_local_pos)un_boot_local_n=0;
    memcpy(un_boot_local+un_boot_local_n,marker,5);un_boot_local_n+=5;
    un_boot_marker=0;un_boot_status_n=0;un_boot_match=0;
    for(unsigned i=0;i<5;++i)un_boot_observe(marker[i]);
}
static void un_boot_local_flush(void)
{
    if(un_boot_local_pos==un_boot_local_n)return;
    if(!un_boot_local_pos && !un_output_empty())return;
    int n=un_boot_uart(NULL,un_boot_local+un_boot_local_pos,un_boot_local_n-un_boot_local_pos);
    if(n<0 || n>un_boot_local_n-un_boot_local_pos){un_boot_fail();return;}
    un_boot_local_pos+=(uint8_t)n;
    if(un_boot_local_pos==un_boot_local_n)un_boot_local_pos=un_boot_local_n=0;
}
static void un_boot_browser_service(void)
{
    if(un_boot_mode!=UNB_BROWSER)return;
    uint32_t now=un_now();
    if(!un_boot_action && un_boot_transparent() && un_boot_up_count<sizeof(un_boot_up)-16){
        uint32_t interval=un_boot_probe_pending?UNB_REFRESH_MS:1000u;
        if(un_boot_probe_want && now-un_boot_probe_request_at<UNB_ROW_MS &&
           (!un_boot_probed || now-un_boot_probe_at>=interval)){
            if(un_boot_probe_pending)un_boot_server_ready=false;
            un_boot_quote_byte('L');un_boot_probe_at=now;
            un_boot_probed=un_boot_probe_pending=true;
            un_boot_probe_want=false;
        }
        if(un_boot_server_ready)for(unsigned n=0;n<16;++n){
            unsigned row=un_boot_row_next++&15;
            if(!un_boot_rows[row].want || now-un_boot_rows[row].seen>=UNB_ROW_MS)continue;
            int i=un_boot_cache_find(un_boot_rows[row].crc,true);
            if(i<0)continue;
            if((un_boot_cache[i].pending && now-un_boot_cache[i].asked<UNB_REFRESH_MS) ||
               (un_boot_cache[i].valid && now-un_boot_cache[i].checked<UNB_REFRESH_MS)){
                un_boot_rows[row].want=0;continue;
            }
            un_boot_quote_byte('?');un_boot_quote_byte((uint8_t)row);
            for(unsigned j=0;j<4;++j)un_boot_quote_byte(un_boot_rows[row].crc[j]);
            un_boot_cache[i].tag=(uint8_t)row;un_boot_cache[i].pending=1;un_boot_cache[i].asked=now;
            un_boot_rows[row].want=0;
            break;
        }
    }
    if(un_boot_local_n || un_boot_action)return;
    if(un_boot_discovery){
        memcpy(un_boot_local,"UNFS",4);un_boot_local_n=4;un_boot_discovery=false;return;
    }
    for(unsigned n=0;n<16;++n){
        unsigned row=un_boot_row_next++&15;
        if(!un_boot_rows[row].reply)continue;
        un_boot_rows[row].reply=0;
        if(now-un_boot_rows[row].seen>=UNB_ROW_MS)continue;
        int i=un_boot_cache_find(un_boot_rows[row].crc,false);
        bool fresh=un_boot_transparent() && un_boot_server_ready && i>=0 && un_boot_cache[i].valid &&
            now-un_boot_cache[i].checked<UNB_STALE_MS;
        un_boot_local[0]='=';un_boot_local[1]=(uint8_t)row;
        memcpy(un_boot_local+2,un_boot_rows[row].crc,4);
        memset(un_boot_local+6,0,5);
        if(fresh)memcpy(un_boot_local+6,un_boot_cache[i].tiles,5);
        un_boot_local_n=11;return;
    }
}

/* ---- un_boot.inc ---- */
/* Reserved local commands at 9600: 1e enters/probes, 1f enters and sends a
 * five-byte raw status body, 1d releases. Returns false only when the byte
 * was forwarded toward the AT core (OFF mode). */
static bool un_boot_browser_byte(uint8_t b)
{
    un_boot_query_at=un_now();
    if(un_boot_skip){
        un_boot_query[5-un_boot_skip]=b;
        if(!--un_boot_skip){
            if(un_boot_mode==UNB_BROWSER)un_boot_status_request(un_boot_query);
        }
        return true;
    }
    if(b==0x1d){un_boot_release();return true;}
    if(b==0x1e || b==0x1f){
        un_boot_skip=b==0x1f?5:0;
        if(un_boot_mode==UNB_OFF){
            un_boot_browser_reset();un_boot_mode=UNB_BROWSER;
            un_boot_probe_want=true;un_boot_probe_request_at=un_now();
        }
        if(un_boot_skip)return true;
        if(un_boot_mode==UNB_BROWSER){
            un_boot_discovery=true;un_boot_action=false;
            un_boot_probe_want=true;un_boot_probe_request_at=un_now();
        }
        return true;
    }
    if(un_boot_mode==UNB_OFF){un_boot_forward(NULL,&b,1);return false;}
    return true;
}
static void un_boot_fail(void)
{
    if(un_boot_mode!=UNB_FAILED){
        uint8_t nak=0x15;
        if(!un_boot_up_count)un_boot_forward(NULL,&nak,1);
        un_boot_stream_abort(&un_boot_stream);
        un_boot_local_n=un_boot_local_pos=0;
        un_boot_mode=UNB_FAILED;un_boot_restored=false;
    }
}
/* un_boot_baud(): the firmware waits up to 250 ms for TX completion. The
 * emulator cannot block, so callers retry while busy (1) and fail after the
 * same 250 ms (0); 2 means switched. */
static int un_boot_baud(uint32_t baud)
{
    if(!un_output_empty()){
        if(!un_boot_wait_at)un_boot_wait_at=un_now()|1u;
        if(un_now()-un_boot_wait_at>=250u){un_boot_wait_at=0;return 0;}
        return 1;
    }
    un_boot_wait_at=0;
    if(cu_esp_get_state()->baud_rate!=baud && cu_esp_set_baud_rate((auint)baud))return 0;
    return 2;
}
static uint16_t un_boot_crc(uint8_t b)
{
    uint16_t crc=(uint16_t)b<<8;
    for(unsigned i=0;i<8;++i)crc=(uint16_t)((crc<<1)^((crc&0x8000)?0x1021:0));
    return crc;
}
static void un_boot_return(void)
{
    un_boot_returning=true;un_boot_up_count=0;
    un_boot_marker=un_boot_status_n=0;
    static const uint8_t entry[]={'U','N','F','S',0x1b};
    for(unsigned i=0;i<sizeof(entry);++i)un_boot_browser_server(entry[i]);
    uint16_t crc=un_boot_crc('X');
    uint8_t frame[]={0,0,'X',(uint8_t)crc,(uint8_t)(crc>>8)};
    (void)un_boot_stream_feed(&un_boot_stream,frame,sizeof(frame));
}
static void un_boot_observe(uint8_t b)
{
    static const uint8_t marker[]={'U','N','F','S',0x1b};
    if(b==marker[un_boot_match])++un_boot_match;
    else un_boot_match=b=='U'?1:0;
    if(un_boot_match!=sizeof(marker))return;
    un_boot_match=0;un_boot_mode=UNB_GREETING;un_boot_at=un_now();
    un_boot_greeting_n=un_boot_decoded_n=0;
    un_boot_restored=false;
    un_boot_stream_init(&un_boot_stream);
}
static void un_boot_receive(uint8_t b)
{
    if(un_boot_mode==UNB_ACTIVE){
        if(un_boot_returning && un_boot_stream.state==UB_REPLY_BODY){
            uint16_t crc=un_boot_crc('X');
            uint8_t expected=un_boot_stream.reply_left==2?(uint8_t)crc:(uint8_t)(crc>>8);
            if(b!=expected){un_boot_fail();return;}
        }
        if(un_boot_stream_avr(&un_boot_stream,b,un_boot_forward,NULL)<0){un_boot_fail();return;}
        if(b=='+' && un_boot_stream_avr(&un_boot_stream,0,un_boot_forward,NULL)<0){un_boot_fail();return;}
        if(un_boot_stream.state==UB_DONE){un_boot_mode=UNB_RESTORE;un_boot_at=un_now();}
        return;
    }
    if(un_boot_mode!=UNB_GREETING){un_boot_fail();return;}
    if(!un_boot_decoded_n){
        if(b==0x1d){un_boot_release();return;}
        if(un_boot_skip || b==0x1f || b==0x1e){(void)un_boot_browser_byte(b);return;}
        if(b!=6){un_boot_fail();return;}
    }
    if(un_boot_decoded_n==sizeof(un_boot_decoded)){un_boot_fail();return;}
    un_boot_decoded[un_boot_decoded_n++]=b;
    un_boot_greeting[un_boot_greeting_n++]=b;
    if(b=='+')un_boot_greeting[un_boot_greeting_n++]=0;
    if(un_boot_decoded_n==4){
        if(un_boot_crc(un_boot_decoded[1])!=
            ((uint16_t)un_boot_decoded[2]|(uint16_t)un_boot_decoded[3]<<8)){un_boot_fail();return;}
        un_boot_mode=UNB_SWITCH;un_boot_at=un_now();
    }
}
static void un_boot_pump(void)
{
    if(un_boot_mode==UNB_ACTIVE && un_boot_stream_pump(&un_boot_stream,un_boot_uart,NULL)<0)
        un_boot_fail();
}
/* AVR bytes that reach the AT path after un_boot leaves its owned modes go
 * back through the normal hook chain (BL6 probe, coproc probe, AT). */
static void un_boot_rx_reinject(void)
{
    uint8_t b;
    if(un_boot_reinjecting)return;
    un_boot_reinjecting=true;
    while(!un_boot_owned() && un_boot_rx_pop(&b)){
        if(!cu_uzenet_uart_write(b,(auint)un_now_cycle))un_boot_replay(&b,1);
    }
    un_boot_reinjecting=false;
}
static void un_boot_poll(void)
{
    if(!un_boot_transparent())un_boot_match=0;
    un_boot_browser_epoch();
    if(un_boot_mode==UNB_BROWSER && !un_boot_transparent())un_boot_up_count=0;
    /* un_boot_idle(): browser mode consumes queued AVR bytes. A console
     * reset can truncate a query; a 100 ms gap discards its remainder. */
    if(un_boot_mode==UNB_BROWSER && un_boot_eligible()){
        uint8_t b;
        if(un_boot_rx_count && un_now()-un_boot_query_at>=100)un_boot_skip=0;
        while(un_boot_up_count<sizeof(un_boot_up)-16 && un_boot_rx_pop(&b)){
            (void)un_boot_browser_byte(b);
            if(un_boot_mode!=UNB_OFF && un_boot_mode!=UNB_BROWSER)break;
        }
    }
    un_boot_local_flush();
    uint32_t now=un_now();
    if(!un_boot_owned())return;
    if(un_boot_mode==UNB_BROWSER){
        un_boot_browser_service();un_boot_local_flush();return;
    }
    if(un_boot_mode==UNB_DRAIN){
        if(now-un_boot_at>=20000)un_boot_fail();
        else (void)un_boot_hold_game();
        return;
    }
    if(!un_boot_transparent() && !un_boot_returning)un_boot_fail();
    if(un_boot_mode==UNB_FAILED){
        if(!un_boot_restored){
            int r=un_boot_baud(9600);
            /* A failed restore is retried, as the firmware retries each poll. */
            un_boot_restored=r==2;
        }
        un_boot_rx_discard();
        if((!un_boot_transparent() || un_boot_returning) && un_boot_restored){
            un_boot_mode=UNB_OFF;un_boot_match=0;un_boot_skip=0;un_boot_up_count=0;un_boot_released=true;
            un_boot_returning=false;
        }
        return;
    }
    if(now-un_boot_at>=20000){un_boot_fail();return;}
    if((un_boot_mode==UNB_SWITCH || un_boot_mode==UNB_RESTORE) && now-un_boot_at>=3){
        bool starting=un_boot_mode==UNB_SWITCH;
        uint8_t go=UN_BOOT_GO;
        int r=un_boot_baud(starting?3579545u:9600u);
        if(r==1)return;
        if(!r || un_boot_uart(NULL,&go,1)!=1){un_boot_fail();return;}
        if(starting){
            un_boot_forward(NULL,un_boot_greeting,un_boot_greeting_n);
            un_boot_mode=UNB_ACTIVE;
        }else un_boot_mode=UNB_COMPLETE;
        un_boot_at=now;
    }
    if(un_boot_mode==UNB_COMPLETE){
        if(now-un_boot_at>=3 && !un_boot_up_count && un_output_empty()){
            un_boot_mode=UNB_OFF;un_boot_match=0;un_boot_released=true;
            un_boot_returning=false;
        }
        return;
    }
    if(un_boot_mode==UNB_GREETING || un_boot_mode==UNB_ACTIVE){
        uint8_t b;
        while(un_boot_up_count<sizeof(un_boot_up)-16 && un_boot_rx_pop(&b)){
            un_boot_at=now;un_boot_receive(b);
            if(un_boot_mode!=UNB_GREETING && un_boot_mode!=UNB_ACTIVE)break;
        }
    }
    un_boot_pump();
}
static void cu_boot_stream_service(void)
{
    static bool busy; /* replayed AT bytes may echo back into stock_write */
    if(busy)return;
    busy=true;
    un_boot_poll();
    un_boot_up_drain();
    un_boot_released=false; /* firmware: worker exit flag only */
    busy=false;
    if(!un_boot_owned() && un_boot_rx_count)un_boot_rx_reinject();
}

/* ---- Emulator entry points ---- */
static void cu_boot_stream_reset(void)
{
    memset(&un_boot_stream,0,sizeof(un_boot_stream));
    un_boot_browser_reset();
    un_boot_mode=UNB_OFF;un_boot_match=un_boot_greeting_n=un_boot_decoded_n=un_boot_skip=0;
    un_boot_query_at=un_boot_at=0;
    un_boot_up_head=un_boot_up_count=0;
    un_boot_restored=un_boot_released=un_boot_returning=false;
    un_boot_fence_sent=false;
    un_boot_rx_head=un_boot_rx_count=0;
    un_boot_replaying=un_boot_reinjecting=false;
    un_boot_wait_at=0;
    un_boot_transparent_last=false;
    un_boot_seen_epoch=un_boot_connection_epoch;
}
/* Worker cadence: called from cu_uzenet_tick after the ms clock advances. */
static void cu_boot_stream_tick(void)
{
    if(!cu_boot_stream_enabled())return;
    un_boot_epoch_sample();
    if(!un_boot_owned() && !un_boot_up_count && !un_boot_local_n && !un_boot_rx_count)return;
    cu_boot_stream_service();
}
/* PA7 un_enter() refuses entry while boot service owns or queues bytes. */
static bool cu_boot_stream_blocks_entry(void)
{
    return cu_boot_stream_enabled() && (un_boot_owned() || un_boot_up_count);
}
/* AVR byte while the boot service owns the UART (any non-OFF mode). */
static boole cu_boot_stream_rx_owned(uint8_t b)
{
    if(!cu_boot_stream_enabled() || !un_boot_owned())return FALSE;
    un_boot_epoch_sample();
    if(un_boot_rx_count<sizeof(un_boot_rx)){
        un_boot_rx[(un_boot_rx_head+un_boot_rx_count)%sizeof(un_boot_rx)]=b;
        ++un_boot_rx_count;
    }else if(un_boot_owned())un_boot_fail(); /* un_uart_overflow() */
    cu_boot_stream_service();
    return TRUE;
}
/* OFF-mode 9600 filter for a byte that would otherwise reach AT. Returns
 * TRUE when consumed (0x1d/0x1e/0x1f and query bodies). */
static boole cu_boot_stream_filter(uint8_t b)
{
    if(!cu_boot_stream_enabled() || un_boot_owned() || !un_boot_eligible())return FALSE;
    un_boot_epoch_sample();
    un_boot_browser_epoch();
    if(un_boot_browser_byte(b)){cu_boot_stream_service();return TRUE;}
    /* Forwarded: keep order behind anything already queued for AT. */
    if(un_boot_up_count==1u){un_boot_up_count=0;return FALSE;}
    un_boot_up_drain();
    return TRUE;
}
/* Same filter for bytes a probe consumed and gives back (BL6 prefix). */
static void cu_boot_stream_passthrough(uint8_t b)
{
    if(!cu_boot_stream_filter(b))un_boot_replay(&b,1);
}
/* Server/AT-core bytes on their way to the AVR (un_at_write). Returns TRUE
 * when the boot service consumed or routed the whole buffer. */
static boole cu_boot_stream_server(const uint8_t *p,auint n)
{
    if(!cu_boot_stream_enabled())return FALSE;
    un_boot_epoch_sample();
    bool deferred=un_session.active!=0;
    bool transparent=un_boot_transparent();
    if(deferred || un_capture || !transparent)un_boot_match=0;
    un_boot_browser_epoch();
    if(un_capture)return FALSE;
    auint done=0;
    while(done<n){
        if(un_boot_returning){done=n;break;}
        if((un_boot_mode==UNB_BROWSER || un_boot_mode==UNB_DRAIN) && !deferred && transparent){
            un_boot_browser_server(p[done++]);un_boot_local_flush();
            continue;
        }
        if(un_boot_owned() && un_boot_mode!=UNB_BROWSER){
            if(un_boot_mode==UNB_FAILED){done=n;break;}
            size_t part=un_boot_stream_feed(&un_boot_stream,p+done,n-done);
            if(!part){done=n;break;} /* capacity is limited; see cu_boot_stream_capacity */
            done+=(auint)part;un_boot_at=un_now();un_boot_pump();
            continue;
        }
        if(!deferred && transparent && cu_esp_get_state()->baud_rate==9600u){
            un_boot_observe(p[done]);
            un_raw_write(p+done,1);
            done++;
            continue;
        }
        if(!done)return FALSE;
        un_raw_write(p+done,(unsigned)(n-done));done=n;
    }
    cu_boot_stream_service();
    return TRUE;
}
/* TCP backpressure: the firmware stops reading TCP while the stream ring is
 * full. Returns TRUE and sets *cap when the boot service limits IPD reads. */
static boole cu_boot_stream_capacity(auint *cap)
{
    if(!cu_boot_stream_enabled() || !un_boot_owned() || un_boot_mode==UNB_BROWSER ||
       un_boot_mode==UNB_DRAIN || un_boot_mode==UNB_FAILED || un_boot_returning)return FALSE;
    *cap=(un_boot_stream.state>=UB_DONE)?0u:(auint)(UN_BOOT_BUFFER-un_boot_stream.count);
    return TRUE;
}
