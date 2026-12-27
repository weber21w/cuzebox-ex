/* Browser UART adapter: native builds and all other peripherals stay unchanged. */
#include <emscripten.h>
#include "cu_avr.h"
#include "uzenet_coproc.h"
#include "un_relay.h"
#include "un_voice_core.h"
#include <stdlib.h>
#include <string.h>
static unsigned web_phase,web_low,web_reset_low;
static auint web_edge;
static void web_gpio_tick(auint cycle);
static unsigned web_rx_head,web_rx_tail;
static uint8 web_rx[4096];
static auint web_rx_at,web_tx_at;
static unsigned web_rx_wait,web_connected;
static auint web_service_cycle;
static char web_at_line[160];
static unsigned web_at_size,web_at_overflow;
static unsigned web_radio,web_passthrough,web_pluses;
static auint web_last_raw;
/* UzeNet AT+UNMUX + binary PING=1 (UCP_CMD_UMX_IO 0x60) browser bridge state.
 * Active only when enabled or when a cartridge sends AT+UNMUX=1,...; all
 * existing uart-v4, packets-v1, and radio-v1 cartridges stay completely untouched. */
static unsigned web_unmux_mode,web_coproc;
#define WEB_UMX_EVQ_CAP 16
#define WEB_UMX_MAX_DATA 248
typedef struct {
    uint8_t stream_id;
    uint8_t ev_type;
    uint8_t flags;
    uint16_t len;
    uint8_t data[WEB_UMX_MAX_DATA];
} web_umx_ev_t;
static web_umx_ev_t web_umx_evq[WEB_UMX_EVQ_CAP];
static unsigned web_umx_qh,web_umx_qt;
static uint8_t web_umx_rx_staging[256];
static unsigned web_ucp_state;
#define WEB_COPROC_ARENA_BYTES 65536u
#define WEB_COPROC_FLASH_BYTES (1984u * 1024u)
static coproc_ctx_t *web_ucp_ctx;
static coproc_rx_t  *web_ucp_rx;
static uint8_t      *web_ucp_flash;
static uint32_t      web_ucp_rng = 0x9E3779B9u;
static uint8_t       web_ucp_probe[16];
static uint8_t       web_ucp_probe_pos;
static uint8_t       web_ucp_offline_max;
static unsigned      web_ucp_pa7_gate;
static coproc_sys_bl6_info_t web_ucp_bl6 = { 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, {0}, {0} };
extern void un_put(uint8_t value);

EM_JS(void, web_unmux_open_js, (const char *line), {
    if(Module.uzenetUnmuxOpen) Module.uzenetUnmuxOpen(UTF8ToString(line));
});
EM_JS(void, web_unmux_close_js, (void), {
    if(Module.uzenetUnmuxClose) Module.uzenetUnmuxClose();
});
EM_JS(void, web_umx_tx_js, (const uint8_t *ptr, unsigned len), {
    if(Module.uzenetUmxTx) Module.uzenetUmxTx(HEAPU8.slice(ptr, ptr + len));
});
static unsigned web_umx_evq_count(void){
    return (web_umx_qh - web_umx_qt) & (WEB_UMX_EVQ_CAP - 1);
}
EMSCRIPTEN_KEEPALIVE void web_uart_unmux(unsigned enabled){
    web_unmux_mode = enabled ? 1U : 0U;
    web_coproc = 0; web_ucp_state = 0; web_ucp_probe_pos = 0; web_ucp_offline_max = 0; web_ucp_pa7_gate = 0; web_umx_qh = web_umx_qt = 0;
    web_at_size = web_at_overflow = 0;
}
EMSCRIPTEN_KEEPALIVE uint8_t *web_umx_rx_buf(void){ return web_umx_rx_staging; }
EMSCRIPTEN_KEEPALIVE int web_umx_rx_push(unsigned stream_id, unsigned ev_type, unsigned flags, unsigned len){
    unsigned next = (web_umx_qh + 1U) & (WEB_UMX_EVQ_CAP - 1U);
    if(next == web_umx_qt) return 0;
    if(len > WEB_UMX_MAX_DATA) len = WEB_UMX_MAX_DATA;
    web_umx_ev_t *ev = &web_umx_evq[web_umx_qh];
    ev->stream_id = (uint8_t)stream_id;
    ev->ev_type = (uint8_t)ev_type;
    ev->flags = (uint8_t)flags;
    ev->len = (uint16_t)len;
    if(len) memcpy(ev->data, web_umx_rx_staging, len);
    web_umx_qh = next;
    return 1;
}
EMSCRIPTEN_KEEPALIVE void web_uart_radio(unsigned enabled){web_radio=enabled;}
static auint web_uart_byte_cycles(void){
    const uint8 *io=cu_avr_get_state()->iors;
    unsigned divider=io[0xc4]|((io[0xc5]&15U)<<8);
    return (divider+1U)*((io[0xc0]&2U)?8U:16U)*10U;
}
EMSCRIPTEN_KEEPALIVE unsigned web_uart_baud(void){
    return 286363600UL/web_uart_byte_cycles();
}
extern void web_endpoint_connect(unsigned);
extern void web_endpoint_byte(uint8_t);
extern void web_net_tick(void);
extern int web_endpoint_voice_active(void);
extern uint8_t web_endpoint_voice_peer(void);
extern uint32_t web_endpoint_voice_room_id(void);
extern void web_endpoint_voice_set_rx(void (*fn)(void *user,const uint8_t *rec,uint8_t len,uint32_t now),void *user);
extern int web_endpoint_voice_queue(const uint8_t *rec,uint8_t len);
static un_voice_ctx_t *web_voice_ctx;
static void web_voice_reset(void){
    web_endpoint_voice_set_rx(NULL,NULL);
    if(web_voice_ctx){
        un_voice_close(web_voice_ctx);
        free(web_voice_ctx);
        web_voice_ctx=NULL;
    }
}
static uint32_t web_voice_now_ms(void){
    return (uint32_t)emscripten_get_now();
}
static void web_voice_on_rx(void *user,const uint8_t *rec,uint8_t len,uint32_t now){
    (void)user;
    if(!web_voice_ctx || !web_voice_ctx->active)return;
    uint8_t uv_pkt[UN_VOICE_UDP_MAX_PKT];
    uint16_t uv_len=uv3_unpack_voice_to_uv(rec,len,web_voice_ctx->room_id,uv_pkt,(uint16_t)sizeof(uv_pkt));
    if(uv_len)un_voice_rx_udp(web_voice_ctx,uv_pkt,uv_len,now);
}
static void web_voice_send_udp(void *user,const uint8_t *pkt,uint16_t len){
    (void)user;
    if(!web_voice_ctx || !web_voice_ctx->active || !pkt || !len)return;
    if(web_voice_ctx->mode==UN_VOICE_MODE_UZENET_SESSION){
        uint8_t rec[UV3_VOICE_MAX_REC];
        uint8_t rlen=uv3_pack_voice_from_uv(pkt,len,rec);
        if(rlen)(void)web_endpoint_voice_queue(rec,rlen);
    }
}
static void web_voice_fill_status(coproc_rsp_voice_status_t *st,uint8_t err){
    memset(st,0,sizeof(*st));
    st->err_code=err;
    if(web_voice_ctx && web_voice_ctx->active){
        st->call_state=web_voice_ctx->call_state;
        st->peer_count=un_voice_active_peer_count(web_voice_ctx,web_voice_now_ms());
        st->uart_codec=web_voice_ctx->uart_codec;
        st->local_port=web_voice_ctx->local_port;
        st->sample_div=web_voice_ctx->sample_div;
    }
}
#include "un_endpoint.h"
static int web_ucp_flash_read(void *user,uint32_t off,uint8_t *d,uint16_t n);
uint8_t ue_voice_open_auto(UrClient *c,uint32_t now){
    (void)c;(void)now;
    web_voice_reset();
    web_voice_ctx=(un_voice_ctx_t*)calloc(1,sizeof(*web_voice_ctx));
    if(!web_voice_ctx)return 0u;
    {
        un_voice_plat_t pl={NULL,web_voice_send_udp,web_ucp_flash_read};
        un_voice_init(web_voice_ctx,&pl);
    }
    web_endpoint_voice_set_rx(web_voice_on_rx,NULL);
    un_voice_open(web_voice_ctx,UN_VOICE_MODE_UZENET_SESSION,
                  UN_VOICE_CODEC_ADPCM4,UN_VOICE_CODEC_ADPCM4,
                  4u,(uint8_t)(UN_VOICE_CFG_FULL_DUPLEX|UN_VOICE_CFG_MIX_MULTI|UN_VOICE_CFG_TX_VAD),
                  web_endpoint_voice_room_id(),web_endpoint_voice_peer(),0u,0u);
    return 1u;
}
void ue_voice_write_cb(UrClient *c,const uint8_t *p,uint8_t n,uint32_t now){
    (void)c;
    if(!web_voice_ctx || !web_voice_ctx->active || !p || !n)return;
    (void)un_voice_tick(web_voice_ctx,p[0],0u,p+1u,(uint8_t)(n-1u),NULL,NULL,NULL,0u,now);
}
uint8_t ue_voice_poll_push(UrClient *c,uint8_t out[24],uint32_t now){
    (void)c;
    if(!web_voice_ctx || !web_voice_ctx->active)return 0u;
    uint8_t st=0u,talkers=0u;
    uint8_t rx_n=un_voice_tick(web_voice_ctx,0u,22u,NULL,0u,&st,&talkers,out+2u,22u,now);
    out[0]=st;out[1]=talkers;
    return (uint8_t)(2u+rx_n);
}
static int web_ucp_voice_io(void *user,uint8_t opcode,
                            const uint8_t *payload,uint16_t len,
                            uint8_t *out_opcode,
                            uint8_t *out_buf,uint16_t out_cap,
                            uint16_t *out_len){
    (void)user;
    if(!out_opcode || !out_buf || !out_len)return -1;
    *out_len=0u;
    switch(opcode){
    case COPROC_CMD_VOICE_OPEN:{
        coproc_cmd_voice_open_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if((uint16_t)(sizeof(cmd)+cmd.host_len)>len)return -1;
        web_voice_reset();
        web_voice_ctx=(un_voice_ctx_t*)calloc(1,sizeof(*web_voice_ctx));
        if(!web_voice_ctx){
            web_voice_fill_status(&st,1u);
            memcpy(out_buf,&st,sizeof(st));
            *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
            return 0;
        }
        {
            un_voice_plat_t pl={NULL,web_voice_send_udp,web_ucp_flash_read};
            un_voice_init(web_voice_ctx,&pl);
        }
        if(cmd.mode==UN_VOICE_MODE_UZENET_SESSION){
            if(cmd.room_id==0u)cmd.room_id=web_endpoint_voice_room_id();
            if(cmd.peer_id==0u && web_endpoint_voice_active())cmd.peer_id=web_endpoint_voice_peer();
            web_endpoint_voice_set_rx(web_voice_on_rx,NULL);
        }
        un_voice_open(web_voice_ctx,cmd.mode,cmd.uart_codec,cmd.net_codec,
                      cmd.sample_div,cmd.cfg_flags,cmd.room_id,cmd.peer_id,0u,cmd.remote_port);
        web_voice_fill_status(&st,0u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_CLOSE:{
        coproc_rsp_voice_status_t st;
        if(out_cap<sizeof(st))return -1;
        web_voice_reset();
        web_voice_fill_status(&st,0u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_CTRL:{
        coproc_cmd_voice_ctrl_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if(web_voice_ctx && web_voice_ctx->active){
            un_voice_ctrl(web_voice_ctx,cmd.tx_gain,cmd.rx_gain,cmd.ctrl_flags,cmd.mute_peer_mask);
            if(len>=sizeof(cmd)+1u)un_voice_set_fx(web_voice_ctx,payload[sizeof(cmd)]);
            if(len>=sizeof(cmd)+1u+UN_VOICE_MAX_PEERS)un_voice_set_peer_gains(web_voice_ctx,payload+sizeof(cmd)+1u);
            web_voice_fill_status(&st,0u);
        }else web_voice_fill_status(&st,4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_CLIP:{
        coproc_cmd_voice_clip_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if(web_voice_ctx && web_voice_ctx->active){
            un_voice_clip(web_voice_ctx,cmd.flash_off,cmd.byte_len,cmd.codec,cmd.gain,cmd.flags);
            web_voice_fill_status(&st,0u);
        }else web_voice_fill_status(&st,4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_DTMF:{
        coproc_cmd_voice_dtmf_t cmd;
        coproc_rsp_voice_status_t st;
        if(len<sizeof(cmd) || out_cap<sizeof(st))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        if(web_voice_ctx && web_voice_ctx->active){
            un_voice_dtmf(web_voice_ctx,cmd.tone_id,cmd.duration_ms,cmd.flags);
            web_voice_fill_status(&st,0u);
        }else web_voice_fill_status(&st,4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_STATUS:{
        coproc_rsp_voice_status_t st;
        if(out_cap<sizeof(st))return -1;
        web_voice_fill_status(&st,(web_voice_ctx && web_voice_ctx->active)?0u:4u);
        memcpy(out_buf,&st,sizeof(st));
        *out_opcode=COPROC_RSP_VOICE_STATUS;*out_len=(uint16_t)sizeof(st);
        return 0;
    }
    case COPROC_CMD_VOICE_TICK:{
        coproc_cmd_voice_tick_t cmd;
        coproc_rsp_voice_tick_t rsp;
        uint8_t rx_n=0u;
        uint16_t tx_len;
        uint8_t max_rx;
        if(len<sizeof(cmd) || out_cap<sizeof(rsp))return -1;
        memcpy(&cmd,payload,sizeof(cmd));
        tx_len=(uint16_t)(len-sizeof(cmd));
        if(tx_len>UN_VOICE_MAX_UART_DATA)tx_len=UN_VOICE_MAX_UART_DATA;
        memset(&rsp,0,sizeof(rsp));
        max_rx=(out_cap-sizeof(rsp)>UN_VOICE_MAX_UART_DATA)
               ?(uint8_t)UN_VOICE_MAX_UART_DATA
               :(uint8_t)(out_cap-sizeof(rsp));
        if(web_voice_ctx && web_voice_ctx->active){
            rx_n=un_voice_tick(web_voice_ctx,cmd.flags,cmd.rx_want,
                               payload+sizeof(cmd),(uint8_t)tx_len,
                               &rsp.status,&rsp.talkers,
                               out_buf+sizeof(rsp),max_rx,web_voice_now_ms());
        }
        memcpy(out_buf,&rsp,sizeof(rsp));
        *out_opcode=COPROC_RSP_VOICE_TICK;
        *out_len=(uint16_t)(sizeof(rsp)+rx_n);
        return 0;
    }
    default:
        return -1;
    }
}
EM_JS(void, web_send_byte, (unsigned value), {
    if(Module.uzenetByte) Module.uzenetByte(value);
});
EM_JS(void, web_reset_connection, (), {
    if(Module.uzenetReset) Module.uzenetReset();
});
EMSCRIPTEN_KEEPALIVE void web_uart_connect(unsigned enabled){
    web_connected=enabled;web_phase=web_low=0;web_rx_head=web_rx_tail=web_rx_wait=0;
    web_at_size=web_at_overflow=0;
    web_coproc=0;web_ucp_state=0;web_ucp_probe_pos=0;web_ucp_offline_max=0;web_ucp_pa7_gate=0;web_umx_qh=web_umx_qt=0;
    web_passthrough=1;web_pluses=0;web_last_raw=0;
    web_service_cycle=cu_avr_get_state()->cycle;
    web_tx_at=web_service_cycle; /* A cartridge restart also resets the AVR clock. */
    if(!enabled)web_voice_reset();
    web_endpoint_connect(enabled && !web_radio);
}
EMSCRIPTEN_KEEPALIVE int web_uart_push(unsigned value){
    unsigned next=(web_rx_head+1)&4095;
    if(next==web_rx_tail)return 0;
    web_rx[web_rx_head]=(uint8)value;web_rx_head=next;return 1;
}
int web_uart_output_idle(void){return web_rx_head==web_rx_tail;}
unsigned web_uart_queued(void){return (web_rx_head-web_rx_tail)&4095;}
unsigned web_uart_is_paused(void){return web_phase==3 && !web_low;}
extern void web_endpoint_uart_delivered(void);
static void web_at_reply(const char *text){
    while(*text)web_uart_push((uint8)*text++);
}
static void web_ucp_reply_short(uint8_t op, const uint8_t *pl, uint8_t len){
    web_uart_push(0xA6);
    web_uart_push(op);
    web_uart_push(len);
    for(unsigned i=0;i<len;i++) web_uart_push(pl[i]);
}
static uint32_t web_ucp_trng(void *user){
    (void)user;
    uint32_t x = web_ucp_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    web_ucp_rng = x ? x : 0x9E3779B9u;
    return web_ucp_rng;
}
static int web_ucp_set_baud(void *user, uint32_t baud){
    (void)user; (void)baud;
    return 0;
}
static int web_ucp_flash_info(void *user, coproc_rsp_flash_info_t *out){
    (void)user;
    out->total_bytes = WEB_COPROC_FLASH_BYTES;
    out->page_size = 4096u;
    out->writable = 1u;
    out->reserved[0] = out->reserved[1] = out->reserved[2] = 0u;
    return 0;
}
static int web_ucp_flash_write(void *user, uint32_t off, const uint8_t *d, uint16_t n){
    (void)user;
    if(off > WEB_COPROC_FLASH_BYTES || n > WEB_COPROC_FLASH_BYTES - off) return -1;
    if(!web_ucp_flash){
        web_ucp_flash = (uint8_t *)malloc(WEB_COPROC_FLASH_BYTES);
        if(!web_ucp_flash) return -1;
        memset(web_ucp_flash, 0xFF, WEB_COPROC_FLASH_BYTES);
    }
    uint32_t first_sec = (off + 4095u) & ~4095u;
    for(uint32_t sa = first_sec; sa < off + n; sa += 4096u){
        memset(web_ucp_flash + sa, 0xFF, 4096u);
    }
    memcpy(web_ucp_flash + off, d, n);
    return 0;
}
static int web_ucp_flash_read(void *user, uint32_t off, uint8_t *d, uint16_t n){
    (void)user;
    if(off > WEB_COPROC_FLASH_BYTES || n > WEB_COPROC_FLASH_BYTES - off) return -1;
    if(!web_ucp_flash){
        memset(d, 0xFF, n);
        return 0;
    }
    memcpy(d, web_ucp_flash + off, n);
    return 0;
}
static int web_ucp_umx_io(void *user, const coproc_cmd_umx_io_t *cmd,
                          const uint8_t *data, uint16_t data_len,
                          coproc_rsp_umx_io_t *out, uint8_t *out_data,
                          uint16_t out_cap, uint16_t *out_len){
    (void)user;
    memset(out, 0, sizeof(*out));
    *out_len = 0u;
    if(cmd->op == COPROC_UMX_OP_POLL){
        if(web_umx_qh != web_umx_qt){
            web_umx_ev_t *ev = &web_umx_evq[web_umx_qt];
            web_umx_qt = (web_umx_qt + 1U) & (WEB_UMX_EVQ_CAP - 1U);
            unsigned rem = web_umx_evq_count();
            unsigned dlen = ev->len;
            if(dlen > out_cap) dlen = out_cap;
            out->status = 0u;
            out->ev_type = ev->ev_type;
            out->stream_id = ev->stream_id;
            out->ext = ev->flags;
            out->connected = 0u;
            out->pending = (uint8_t)(rem > 255U ? 255U : rem);
            if(dlen) memcpy(out_data, ev->data, dlen);
            *out_len = (uint16_t)dlen;
        }
        return 0;
    }
    if(cmd->op == COPROC_UMX_OP_SEND){
        uint8_t msg[260];
        unsigned dlen = data_len;
        if(dlen > 256U) dlen = 256U;
        msg[0] = 4u; msg[1] = cmd->stream_id; msg[2] = cmd->arg0;
        if(dlen) memcpy(&msg[3], data, dlen);
        web_umx_tx_js(msg, 3U + dlen);
        out->stream_id = cmd->stream_id;
        out->pending = (uint8_t)web_umx_evq_count();
        return 0;
    }
    {
        uint8_t msg[2] = {cmd->op, cmd->stream_id};
        web_umx_tx_js(msg, 2u);
        if(cmd->op == COPROC_UMX_OP_RESET) web_umx_qh = web_umx_qt = 0u;
        out->stream_id = cmd->stream_id;
        out->pending = (uint8_t)web_umx_evq_count();
        return 0;
    }
}
#include <time.h>

static int16_t web_ucp_tz_override = 0;
static uint8_t web_ucp_tz_set = 0u;
static time_t  web_ucp_boot_sec = 0;

static int web_ucp_clock_io(void *user, const coproc_cmd_clock_t *cmd,
                            coproc_rsp_clock_t *out){
    (void)user;
    if(!out) return -1;
    time_t now = time(NULL);
    if(!web_ucp_boot_sec) web_ucp_boot_sec = now;
    if(cmd && (cmd->flags & COPROC_CLK_FLAG_SET_TZ)){
        if(cmd->tz_min >= -720 && cmd->tz_min <= 840){
            web_ucp_tz_override = cmd->tz_min;
            web_ucp_tz_set = 1u;
        }
    }
    int16_t tz_min = web_ucp_tz_override;
    if(!web_ucp_tz_set){
        struct tm *lp = localtime(&now);
        if(lp){
            struct tm lt = *lp;
            struct tm *gp = gmtime(&now);
            if(gp){
                struct tm gt = *gp;
                int dm = (lt.tm_hour - gt.tm_hour) * 60 + (lt.tm_min - gt.tm_min);
                int dd = lt.tm_yday - gt.tm_yday;
                if(dd > 1) dd = -1; else if(dd < -1) dd = 1;
                tz_min = (int16_t)(dm + dd * 1440);
            }else{ tz_min = 0; }
        }else{
            tz_min = 0;
        }
    }
    int64_t loc = (int64_t)now + (int64_t)tz_min * 60;
    int64_t sod = loc % 86400;
    if(sod < 0) sod += 86400;
    out->unix_utc   = (uint32_t)now;
    out->tz_min     = tz_min;
    out->hour       = (uint8_t)(sod / 3600);
    out->minute     = (uint8_t)((sod % 3600) / 60);
    out->second     = (uint8_t)(sod % 60);
    out->flags      = COPROC_CLK_FLAG_SYNCED;
    out->uptime_min = (uint16_t)((now >= web_ucp_boot_sec) ? ((now - web_ucp_boot_sec) / 60) : 0);
    return 0;
}
static uint32_t web_ucp_us(void *user){
    (void)user;
    return (uint32_t)(emscripten_get_now() * 1000.0);
}
static void web_ucp_perf(void *user, void *out_perf, uint8_t reset){
    (void)user;
    (void)reset;
    coproc_rsp_perf_t *p = (coproc_rsp_perf_t *)out_perf;
    uint32_t used = web_ucp_ctx ? web_ucp_ctx->arena_used : 0u;
    p->heap_free_8bit  = (WEB_COPROC_ARENA_BYTES > used) ? (WEB_COPROC_ARENA_BYTES - used) : 0u;
    p->heap_free_32bit = p->heap_free_8bit + 7800u;
    p->cpu_mhz         = 160u;
    p->wifi_stopped    = web_ucp_offline_max ? 1u : 0u;
    p->turbo_160       = 1u;
}
static int web_ucp_fw_info(void *user, coproc_rsp_fw_info_t *out){
    (void)user;
    memset(out, 0, sizeof(*out));
    out->build_id = 2026122501UL;
    out->ota_capable = 0u;
    return 0;
}
static int web_ucp_diag_page(void *user, uint8_t page, uint8_t out[24], uint8_t *total_pages){
    (void)user;
    if(total_pages) *total_pages = 1u;
    if(page != 0u) return -1;
    memset(out, 0, 24);
    uint32_t bld = 2026122501UL;
    out[0] = (uint8_t)(bld);
    out[1] = (uint8_t)(bld >> 8);
    out[2] = (uint8_t)(bld >> 16);
    out[3] = (uint8_t)(bld >> 24);
    return 0;
}
static int web_ucp_sys_ctl(void *user, const coproc_cmd_sys_ctl_t *cmd,
                           const uint8_t *data, uint16_t data_len,
                           uint8_t *out_status, uint8_t *out_buf,
                           uint16_t out_cap, uint16_t *out_len){
    (void)user;
    if(!cmd || !out_status || !out_len) return -1;
    *out_len = 0u;
    *out_status = COPROC_SYS_ST_UNSUPPORTED;
    switch(cmd->op){
        case COPROC_SYS_LINK_STATUS: {
            if(out_cap < sizeof(coproc_sys_link_status_t)){ *out_status = COPROC_SYS_ST_FAILED; return 0; }
            coproc_sys_link_status_t st;
            memset(&st, 0, sizeof(st));
            st.saved = web_connected ? 1u : 0u;
            st.state = web_connected ? 4u : 0u;
            st.kind  = web_connected ? 1u : 0u;
            st.port  = 34567u;
            if(web_connected) memcpy(st.host, "uzenet.us", 9u);
            memcpy(out_buf, &st, sizeof(st));
            *out_len = (uint16_t)sizeof(st);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_CRASH_GET:
            if(out_cap < sizeof(coproc_sys_crash_t)){ *out_status = COPROC_SYS_ST_FAILED; return 0; }
            memset(out_buf, 0, sizeof(coproc_sys_crash_t));
            *out_len = (uint16_t)sizeof(coproc_sys_crash_t);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_CRASH_CLEAR:
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_SSL_INFO:
            if(out_cap < sizeof(coproc_sys_ssl_info_t)){ *out_status = COPROC_SYS_ST_FAILED; return 0; }
            memset(out_buf, 0, sizeof(coproc_sys_ssl_info_t));
            *out_len = (uint16_t)sizeof(coproc_sys_ssl_info_t);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_GET:
            if(out_cap < sizeof(web_ucp_bl6)){ *out_status = COPROC_SYS_ST_FAILED; return 0; }
            memcpy(out_buf, &web_ucp_bl6, sizeof(web_ucp_bl6));
            *out_len = (uint16_t)sizeof(web_ucp_bl6);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_SET_RETURN: {
            web_ucp_bl6.return_sticky = (cmd->flags & 1u) ? 1u : 0u;
            size_t n = data_len;
            if(n >= sizeof(web_ucp_bl6.return_rom)) n = sizeof(web_ucp_bl6.return_rom) - 1u;
            memset(web_ucp_bl6.return_rom, 0, sizeof(web_ucp_bl6.return_rom));
            if(n) memcpy(web_ucp_bl6.return_rom, data, n);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_BL6_SET_BOOT: {
            size_t n = data_len;
            if(n >= sizeof(web_ucp_bl6.boot_target)) n = sizeof(web_ucp_bl6.boot_target) - 1u;
            memset(web_ucp_bl6.boot_target, 0, sizeof(web_ucp_bl6.boot_target));
            if(n) memcpy(web_ucp_bl6.boot_target, data, n);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        case COPROC_SYS_BL6_SET_PRESENCE:
            web_ucp_bl6.presence = (cmd->flags & 1u) ? 1u : 0u;
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_SET_THEME:
            web_ucp_bl6.theme_preset = cmd->flags;
            if(data_len >= 3u){
                web_ucp_bl6.custom_fg = data[0];
                web_ucp_bl6.custom_bg = data[1];
                web_ucp_bl6.custom_accent = data[2];
            }
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_BL6_SET_PUSH:
            web_ucp_bl6.lan_push = (cmd->flags & 1u) ? 1u : 0u;
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        case COPROC_SYS_WIFI_INFO: {
            if(out_cap < sizeof(coproc_sys_wifi_info_t)){ *out_status = COPROC_SYS_ST_FAILED; return 0; }
            coproc_sys_wifi_info_t wi;
            memset(&wi, 0, sizeof(wi));
            wi.connected = (web_connected && !web_ucp_offline_max) ? 1u : 0u;
            wi.rssi = wi.connected ? (int8_t)-42 : (int8_t)0;
            wi.channel = 6u;
            wi.ntp_synced = 1u;
            wi.ip4 = 0x0100007Fu; /* 127.0.0.1 in network byte order */
            wi.gw4 = 0x0100007Fu;
            wi.mac[0] = 0x02u; wi.mac[1] = 0x55u; wi.mac[2] = 0x4Eu;
            wi.mac[3] = 0x4Fu; wi.mac[4] = 0x53u; wi.mac[5] = 0x01u;
            wi.ssid_len = 6u;
            memcpy(wi.ssid, "UzeNet", 6u);
            memcpy(out_buf, &wi, sizeof(wi));
            *out_len = (uint16_t)sizeof(wi);
            *out_status = COPROC_SYS_ST_OK;
            return 0;
        }
        default:
            return 0;
    }
}
static int web_ucp_ensure(void){
    if(web_ucp_ctx && web_ucp_rx) return 1;
    coproc_ctx_t *ctx = (coproc_ctx_t *)calloc(1, sizeof(*ctx));
    coproc_rx_t  *rx  = (coproc_rx_t *)calloc(1, sizeof(*rx));
    uint8_t *arena = (uint8_t *)malloc(WEB_COPROC_ARENA_BYTES);
    if(!ctx || !rx || !arena){
        free(ctx); free(rx); free(arena);
        return 0;
    }
    coproc_platform_t plat;
    memset(&plat, 0, sizeof(plat));
    plat.trng_fn = web_ucp_trng;
    plat.flash_info_fn = web_ucp_flash_info;
    plat.flash_write_fn = web_ucp_flash_write;
    plat.flash_read_fn = web_ucp_flash_read;
    plat.set_baud_fn = web_ucp_set_baud;
    plat.umx_io_fn = web_ucp_umx_io;
    plat.clock_io_fn = web_ucp_clock_io;
    plat.voice_io_fn = web_ucp_voice_io;
    plat.fw_info_fn = web_ucp_fw_info;
    plat.diag_page_fn = web_ucp_diag_page;
    plat.sys_ctl_fn = web_ucp_sys_ctl;
    plat.us_fn = web_ucp_us;
    plat.perf_fn = web_ucp_perf;
    plat.cpu_mhz = 160u;
    coproc_ctx_init(ctx, &plat, arena, WEB_COPROC_ARENA_BYTES);
    ctx->owns_arena = 1u;
    ctx->xport_mode = COPROC_XPORT_UART;
    coproc_rx_reset(rx);
    web_ucp_ctx = ctx;
    web_ucp_rx = rx;
    return 1;
}
static void web_ucp_teardown(void){
    web_voice_reset();
    if(web_ucp_ctx){
        coproc_ctx_free(web_ucp_ctx);
        free(web_ucp_ctx);
        web_ucp_ctx = NULL;
    }
    if(web_ucp_rx){
        free(web_ucp_rx);
        web_ucp_rx = NULL;
    }
    web_ucp_state = 0u;
    web_ucp_probe_pos = 0u;
    web_ucp_offline_max = 0u;
    web_ucp_pa7_gate = 0u;
}
static void web_ucp_send(void *user, uint8_t opcode, uint8_t seq, const void *payload, uint16_t len){
    (void)user;
    uint8_t frame[COPROC_MAX_FRAME_BYTES];
    uint16_t n;
    if(web_ucp_rx && web_ucp_rx->hdr.magic == COPROC_SYNC_SHORT && len <= 255u){
        n = coproc_encode_short(opcode, payload, (uint8_t)len, frame, (uint16_t)sizeof(frame));
    }else{
        uint8_t flags = web_ucp_rx ? (uint8_t)(web_ucp_rx->hdr.flags & COPROC_FLAG_NO_CRC) : 0u;
        n = coproc_encode_frame(opcode, seq, flags, payload, len, frame, (uint16_t)sizeof(frame));
    }
    for(uint16_t i = 0u; i < n; i++){
        if(web_phase == 3u && !web_coproc) un_put(frame[i]);
        else web_uart_push(frame[i]);
    }
}
static int web_ucp_try_binary_open(const uint8_t *frm, uint8_t need){
    uint8_t oflags = 0u;
    if(frm[4] == sizeof(coproc_cmd_ping_open_t)){
        coproc_cmd_ping_open_t op;
        memcpy(&op, frm + COPROC_HDR_SIZE, sizeof(op));
        oflags = op.flags;
    }
    web_ucp_teardown();
    if(!web_ucp_ensure()){
        if(oflags & COPROC_OPEN_FLAG_SHORT_ACK){
            uint8_t sh[4] = { COPROC_SYNC_SHORT, COPROC_RSP_ERROR, 1u, (uint8_t)COPROC_ERR_ARENA_OOM };
            for(unsigned i = 0; i < sizeof(sh); i++) web_uart_push(sh[i]);
        }
        return 1;
    }
    web_ucp_offline_max = (oflags & COPROC_OPEN_FLAG_OFFLINE_MAX_DRAM) ? 1u : 0u;
    web_coproc = 1u;
    web_ucp_state = 1u;
    if(oflags & COPROC_OPEN_FLAG_SHORT_ACK){
        uint8_t sh[3] = { COPROC_SYNC_SHORT, COPROC_RSP_PONG, 0u };
        for(unsigned i = 0; i < sizeof(sh); i++) web_uart_push(sh[i]);
        return 1;
    }
    for(uint8_t i = 0u; i < need; i++){
        if(coproc_rx_feed(web_ucp_rx, frm[i])){
            coproc_handle_packet(web_ucp_ctx, &web_ucp_rx->hdr,
                                 web_ucp_rx->buf + COPROC_HDR_SIZE, web_ucp_send);
        }
    }
    return 1;
}
static int web_ucp_probe_byte(uint8_t byte){
    if(web_ucp_probe_pos == 0u){
        if(byte != COPROC_SYNC_MAGIC) return 0;
        web_ucp_probe[0] = byte;
        web_ucp_probe_pos = 1u;
        return 1;
    }
    int ok = 1;
    if(web_ucp_probe_pos == 1u && byte != COPROC_CMD_PING) ok = 0;
    else if(web_ucp_probe_pos == 3u && (byte & COPROC_FLAG_NO_CRC) != 0u) ok = 0;
    else if(web_ucp_probe_pos == 4u && byte != 0u && byte != sizeof(coproc_cmd_ping_open_t)) ok = 0;
    else if(web_ucp_probe_pos == 5u && byte != 0u) ok = 0;
    if(!ok){
        web_ucp_probe_pos = 0u;
        if(byte == COPROC_SYNC_MAGIC){
            web_ucp_probe[0] = byte;
            web_ucp_probe_pos = 1u;
            return 1;
        }
        return 0;
    }
    web_ucp_probe[web_ucp_probe_pos++] = byte;
    if(web_ucp_probe_pos >= 6u){
        uint8_t need = (uint8_t)(7u + web_ucp_probe[4]);
        if(web_ucp_probe_pos == need){
            uint8_t want_crc = coproc_crc8(web_ucp_probe, (size_t)(need - 1u));
            web_ucp_probe_pos = 0u;
            if(byte == want_crc){
                return web_ucp_try_binary_open(web_ucp_probe, need);
            }
        }
    }
    return 1;
}
static void web_ucp_byte(uint8_t v){
    (void)web_ucp_reply_short;
    if(!web_ucp_state){
        web_ucp_teardown();
        if(!web_ucp_ensure()){ web_coproc = 0u; return; }
        web_ucp_state = 1u;
    }
    if(coproc_rx_feed(web_ucp_rx, v)){
        coproc_handle_packet(web_ucp_ctx, &web_ucp_rx->hdr,
                             web_ucp_rx->buf + COPROC_HDR_SIZE, web_ucp_send);
        web_ucp_pa7_gate = (web_ucp_ctx && web_ucp_ctx->pa7_mode == COPROC_PA7_FLOW &&
                            (web_ucp_ctx->pa7_flags & COPROC_PA7_FLAG_TX_GATE)) ? 1u : 0u;
        if(web_ucp_ctx && web_ucp_ctx->exit_requested){
            web_coproc = 0u;
            web_ucp_teardown();
        }
    }
}
int web_coproc_mux_byte(uint8_t v, unsigned idle_boundary){
    if(web_ucp_state && web_ucp_rx && web_ucp_rx->pos > 0u){
        if(coproc_rx_feed(web_ucp_rx, v)){
            coproc_handle_packet(web_ucp_ctx, &web_ucp_rx->hdr,
                                 web_ucp_rx->buf + COPROC_HDR_SIZE, web_ucp_send);
            if(web_ucp_ctx && web_ucp_ctx->exit_requested){
                web_ucp_teardown();
            }
        }
        return 1;
    }
    if(idle_boundary && (v == COPROC_SYNC_MAGIC || v == COPROC_SYNC_SHORT)){
        if(!web_ucp_state){
            web_ucp_teardown();
            if(!web_ucp_ensure()) return 0;
            web_ucp_state = 1u;
        }
        (void)coproc_rx_feed(web_ucp_rx, v);
        return 1;
    }
    return 0;
}
/* Provisioned browser connections expose only the UART bootstrap commands.
 * Wi-Fi configuration and flashing remain native-emulator features. */
static void web_at_byte(uint8 value){
    if(value=='\n'){
        web_at_line[web_at_size]=0;
        if(!web_at_overflow && !strncmp(web_at_line,"AT+UNMUX=1,",11)){
            web_unmux_mode=1;web_coproc=0;web_ucp_state=0;web_umx_qh=web_umx_qt=0;
            web_unmux_open_js(web_at_line);
            web_at_reply("\r\nOK\r\n");

        }else if(!web_connected && !web_unmux_mode){
            /* Stay completely silent for offline non-UNMUX/non-COPROC cartridges. */
        }else if(!web_at_overflow && !strncmp(web_at_line,"AT+UNMUX=2,",11)){
            web_at_reply("\r\nOK\r\n");
        }else if(!web_at_overflow && !strcmp(web_at_line,"AT+UNMUX=0")){
            web_unmux_close_js();
            web_at_reply("\r\nOK\r\n");
        }else if(!web_at_overflow && (!strcmp(web_at_line,"AT") || !strcmp(web_at_line,"ATE0") ||
           !strcmp(web_at_line,"AT+UART_CUR=57600,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=115200,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=149148,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=223460,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=223722,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=298295,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=447443,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=894886,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=1193182,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=1789772,8,1,0,0") ||
           !strcmp(web_at_line,"AT+UART_CUR=9600,8,1,0,0") ||
           (web_radio && !strcmp(web_at_line,"AT+F=3FFE"))))web_at_reply("\r\nOK\r\n");
        else if(!web_at_overflow && !strcmp(web_at_line,"AT+CIPSTAMAC?"))
            web_at_reply("\r\n+CIPSTAMAC:\"02:55:4e:4f:53:01\"\r\nOK\r\n");
        else if(!web_at_overflow && !strcmp(web_at_line,"AT+CIPSEND")){
            web_at_reply("\r\nOK\r\n>");web_passthrough=1;
        }
        else web_at_reply("\r\nERROR\r\n");
        web_at_size=web_at_overflow=0;
    }else if(value!='\r'){
        if(web_at_size<sizeof(web_at_line)-1)web_at_line[web_at_size++]=(char)value;
        else web_at_overflow=1;
        if(web_at_size==3 && !memcmp(web_at_line,"+++",3) && (web_connected || web_unmux_mode)){
            web_at_size=0;web_at_reply("\r\nOK\r\n");
        }
    }
}
void cu_esp_uzebox_write(uint8 val,auint cycle){
    web_tx_at=WRAP32(cycle+web_uart_byte_cycles());
    if(web_coproc){web_ucp_byte(val);return;}
    if(web_unmux_mode && !web_radio){
        if(!web_at_size && web_ucp_probe_byte(val)) return;
        web_at_byte(val);return;
    }
    if(web_connected && web_radio){
        if(!web_passthrough){web_at_byte(val);return;}
        if(val=='+' && (web_pluses || (uint32)(cycle-web_last_raw)>=28636360U)){
            if(++web_pluses==3){web_pluses=0;web_passthrough=0;web_at_reply("\r\nOK\r\n");}
        }else{
            while(web_pluses){web_send_byte('+');--web_pluses;}
            web_send_byte(val);
        }
        web_last_raw=cycle;return;
    }
    if(web_connected){
        /* Connect online already authenticated the browser transport. Reply to
         * the ordinary Room link probe before PA7 game entry, and keep this
         * binary byte out of the AT line buffer. Game frames and Radio retain
         * their existing byte paths. */
        if(web_phase<3 && !web_at_size && val==0x37){web_uart_push(0x38);return;}
        if(web_phase<3 && !web_at_size && web_ucp_probe_byte(val)) return;
        web_send_byte(val);
        if(web_phase==3)web_endpoint_byte(val);else web_at_byte(val);
    }else if(!web_radio){
        /* Allow AT+UNMUX / binary PING cartridges to bootstrap directly on boot. */
        if(!web_at_size && web_ucp_probe_byte(val)) return;
        if((web_at_size || val=='A') && (val=='\n' || val=='\r' || (val>=0x20 && val<=0x7E))) web_at_byte(val);
    }
}
auint cu_esp_uzebox_status(auint cycle){
    web_gpio_tick(cycle);
    auint flags=0;
    if((sint32)(cycle-web_tx_at)>=0)flags=(1u<<UDRE0)|(1u<<TXC0);
    if(web_rx_head!=web_rx_tail && (web_radio || web_unmux_mode || (web_coproc ? (!web_ucp_pa7_gate || web_low) : (web_phase<2 || (web_phase==3 && web_low))))){
        if(!web_rx_wait){web_rx_at=WRAP32(cycle+web_uart_byte_cycles());web_rx_wait=1;}
        if((sint32)(cycle-web_rx_at)>=0)flags|=(1u<<RXC0);
    }
    return flags;
}
auint cu_esp_uzebox_read(auint cycle){
    if(!(cu_esp_uzebox_status(cycle)&(1u<<RXC0)))return 255;
    auint value=web_rx[web_rx_tail];web_rx_tail=(web_rx_tail+1)&4095;
    if(web_connected && !web_radio && !web_unmux_mode)web_endpoint_uart_delivered();
    /* Serial reception continues while the AVR handles the previous byte.
     * Starting a whole new character here charged ISR/decoder time twice and
     * reduced 115200-baud Radio to roughly 5.7 KB/s. Keep the wire clock, with
     * at most one already-arrived character after a long CPU service delay. */
    if(web_rx_head!=web_rx_tail){
        web_rx_at=WRAP32(web_rx_at+web_uart_byte_cycles());
        if((sint32)(cycle-web_rx_at)>=(sint32)web_uart_byte_cycles())web_rx_at=cycle;
        web_rx_wait=1;
    }else web_rx_wait=0;
    return value;
}
void cu_esp_uzebox_modify(auint port,auint val,auint cycle){(void)port;(void)val;(void)cycle;}
auint cu_esp_uzebox_read_ready(auint cycle){return cu_esp_uzebox_status(cycle)&(1u<<RXC0);}
auint cu_esp_uzebox_write_ready(auint cycle){return cu_esp_uzebox_status(cycle)&((1u<<UDRE0)|(1u<<TXC0));}
void cu_esp_reset_uart(void){web_rx_head=web_rx_tail=web_rx_wait=0;web_tx_at=0;web_unmux_mode=0;web_coproc=0;web_ucp_state=0;web_ucp_probe_pos=0;web_ucp_offline_max=0;web_ucp_pa7_gate=0;web_umx_qh=web_umx_qt=0;web_at_size=web_at_overflow=0;}

/* GPIO0/PA7 open-drain entry and flow control, in emulated time. */
static void web_gpio_tick(auint cycle){
    if(!web_connected || web_radio)return;
    if((uint32)(cycle-web_service_cycle)>=28636U){
        web_service_cycle=cycle;web_net_tick();
    }
    if(web_phase==2 && (uint32)(cycle-web_edge)>=1145454U){
        uint8 body[]={0x80,85,78,4,2,255,1,0,0,0,40};
        /* Match the physical module's session batch at the selected baud.
         * A fixed 13-byte tail makes bounded 57600/38400 clients reject entry. */
        unsigned period=web_uart_byte_cycles();
        unsigned baud=(286363600U+period/2U)/period;
        unsigned batch=(baud+9999U)/10000U;
        if(batch<1U)batch=1U;
        if(batch>54U)batch=54U;
        body[8]=(uint8)(batch+1U);body[9]=(uint8)batch;
        uint8 crc=0;unsigned i,j;
        web_phase=3;
        web_uart_push(126);
        for(i=0;i<=sizeof(body);i++){
            uint8 b=i<sizeof(body)?body[i]:crc;
            if(i<sizeof(body)){crc^=b;for(j=0;j<8;j++)crc=(uint8)((crc<<1)^((crc&128)?7:0));}
            if(b==125 || b==126){web_uart_push(125);b^=32;}
            web_uart_push(b);
        }
        web_uart_push(126);
    }
}
void web_uart_gpio(auint ddra,auint porta,auint cycle){
    unsigned low=(ddra&128) && !(porta&128);
    web_gpio_tick(cycle);
    if(web_connected && !web_coproc && low!=web_low){
        if(web_phase==0 && low){web_phase=1;web_edge=cycle;}
        else if(web_phase==1 && !low){
            auint duration=WRAP32(cycle-web_edge);
            web_phase=(duration>=859090U && duration<=2577273U)?2:0;
            web_edge=cycle;
        }
    }
    web_low=low;
}
auint web_uart_pina(auint value,auint cycle){
    web_gpio_tick(cycle);
    if(!web_connected)return value;
    return (value&127)|((web_low || web_phase==2)?0:128);
}
void web_uart_break(void){
    web_coproc = 0; web_ucp_state = 0; web_ucp_probe_pos = 0; web_ucp_offline_max = 0; web_ucp_pa7_gate = 0;
    web_phase = 0; web_passthrough = 0; web_pluses = 0;
    web_rx_head = web_rx_tail = web_rx_wait = 0;
    web_at_size = web_at_overflow = 0;
}
void web_uart_reset_gpio(auint ddrd,auint portd){
    unsigned low=(ddrd&8) && !(portd&8);
    if(low && !web_reset_low && web_connected && !web_unmux_mode){
        web_uart_connect(0);
        web_reset_connection();
    }
    web_reset_low=low;
}

/* Read-only local diagnostics for repeatable browser cartridge tests. */
#include "cu_ctr.h"
EMSCRIPTEN_KEEPALIVE unsigned web_uart_diagnostic(void){
    auint buttons=0;cu_ctr_getsnes_state(0,&buttons);
    return web_phase|(web_low<<4)|(buttons<<8);
}
EMSCRIPTEN_KEEPALIVE unsigned web_read_sram(unsigned address){
    return cu_avr_get_state()->sram[address&4095];
}
#include "cu_spir.h"
EMSCRIPTEN_KEEPALIVE unsigned web_read_spiram(unsigned address){
    cu_state_spir_t *state=cu_spir_get_state();
    return address<state->size?state->ram[address]:255;
}

/* Dedicated browser combined input (UzenetBrowser cartridge): pad and mouse
 * share P1's 32-bit SuperMouse32 packet; the stock UzeBus keyboard stays on
 * P2. The cartridge opts in by writing 0xB3 to GPIOR0 (iors[0x3e]); until
 * then web_browser_inputs() returns 0 and the frontend retries next frame.
 * Firmware still reads real GPIO. */
#include "cu_kbd.h"
#include "cu_mouse.h"
#include "cu_multitap.h"
#include "cu_vdev.h"
static auint web_browser_device=CU_VDEV_INVALID;
EMSCRIPTEN_KEEPALIVE int web_browser_inputs(void){
    cu_vdev_t *v;
    auint i;
    if(cu_avr_get_state()->iors[0x3e]!=0xb3)return 0;
    cu_mouse_set_enabled(0);cu_kbd_set_enabled(1);
    if(web_browser_device!=CU_VDEV_INVALID)cu_vdev_delete(web_browser_device);
    web_browser_device=cu_vdev_create(CU_VDEV_TYPE_SUPERMOUSE32,"Browser pad and mouse");
    if(web_browser_device==CU_VDEV_INVALID)return 0;
    v=cu_vdev_get_mut(web_browser_device);
    v->low16=0xc000;
    cu_vdev_set_binding(web_browser_device,0,CU_VDEV_HOST_MOUSE,0,CU_VDEV_BIND_BUTTONS|CU_VDEV_BIND_AXES);
    cu_vdev_set_binding(web_browser_device,1,CU_VDEV_HOST_GAMECONTROLLER,0,CU_VDEV_BIND_BUTTONS);
    /* Host mouse left/right land in bits 12/13 of the low word. */
    for(i=0;i<CU_VDEV_REMAP_SLOTS;i++)v->binding[0].map_low16[i]=0;
    v->binding[0].map_low16[0]=0x1000;v->binding[0].map_low16[1]=0x2000;
    cu_multitap_set_tap_present(0,0);cu_multitap_set_active_slot(0,0);
    cu_multitap_set_slot_vdev(0,0,web_browser_device);
    return 1;
}
EMSCRIPTEN_KEEPALIVE void web_browser_pad(unsigned buttons){
    cu_vdev_t *v=cu_vdev_get_mut(web_browser_device);
    if(v)v->low16=0xc000|(buttons&0x0fff);
}
EMSCRIPTEN_KEEPALIVE void web_browser_key_scan(unsigned scan){
    cu_kbd_debug_enqueue_port_byte(1,(uint8)scan);
}
