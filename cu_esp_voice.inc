/* Host emulator adapter for the UzeNet Voice Coprocessor (COPROC_CMD_VOICE_*).
 * Shares third_party/uzenet/src/un_voice_core.c identically with ESP8266.
 * Lazily allocates un_voice_ctx_t only while a voice session is open (0 B idle).
 * Opens a non-blocking UDP socket for live P2P / Room / SIP-gateway audio and
 * supports local LOOPBACK mode for single-instance testing. */
#include "third_party/uzenet/include/un_voice_core.h"

static un_voice_ctx_t    *uv_h_ctx;
static ESP_SOCKET         uv_h_fd = ESP_INVALID_SOCKET;
static struct sockaddr_in uv_h_peer;
static bool               uv_h_peer_valid;
static uint32_t           uv_h_pace_next_cyc;
static bool               uv_h_pace_valid;

/* Server-routed UzeNet Phone (TUNNEL_PHONE = 12) signaling state */
#define UV_PHN_TUNNEL_ID      12u
#define UV_PHN_CL_HELLO       0x01u
#define UV_PHN_CL_DIAL        0x02u
#define UV_PHN_CL_HANGUP      0x03u
#define UV_PHN_CL_DTMF        0x04u
#define UV_PHN_SV_INFO        0x81u
#define UV_PHN_SV_MEDIA_READY 0x82u
#define UV_PHN_SV_STATE       0x83u

static coproc_rsp_voice_dial_t uv_h_dial;
static uint8_t                 uv_h_t12_state; /* 0=wait 0xFC, 1=len, 2=payload */
static uint8_t                 uv_h_t12_len;
static uint8_t                 uv_h_t12_pos;
static uint8_t                 uv_h_t12_buf[64];
static bool                    uv_h_dial_watch;
static bool                    uv_h_room_logged_in;
static bool                    uv_h_hello_pending;
static uint16_t                uv_h_gw_udp_port;

static bool uv_h_resolve_peer(const char *host, uint16_t port);

static const char *uv_h_room_host(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    if (es->uzenet_link_host[0]) return (const char *)es->uzenet_link_host;
    if (es->translink_host[0]) return (const char *)es->translink_host;
    return "127.0.0.1";
}

static bool uv_h_ensure_room_login(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    if (es->link_state[0] != CU_ESP_LS_OPEN) {
        uv_h_room_logged_in = false;
        if (es->uzenet_link_enabled && es->translink_state == 1u) {
            (void)cu_esp_unlink_start();
        }
        return false;
    }
    if (!uv_h_room_logged_in) {
        /* 14-byte UzeNet Room certificate login probe for ROM ID "UZPHONE1" */
        static const uint8_t probe[14] = {
            0x20u, 'U','Z','P','H','O','N','E','1', 0x26u, 0x00u, 0x00u, 0x35u, 0x20u
        };
        if (cu_esp_net_send(0, (sint8 *)probe, (sint32)sizeof(probe), 0) != (sint32)sizeof(probe)) {
            return false;
        }
        uv_h_room_logged_in = true;
    }
    return true;
}

static bool uv_h_send_tunnel12(const uint8_t *payload, uint8_t len) {
    uint8_t frame[2u + 32u];
    if (len == 0u || len > 32u) return false;
    uv_h_dial_watch = true;
    if (!uv_h_ensure_room_login()) return false;
    frame[0] = (uint8_t)(0xF0u | UV_PHN_TUNNEL_ID);
    frame[1] = len;
    memcpy(frame + 2u, payload, len);
    return cu_esp_net_send(0, (sint8 *)frame, (sint32)(2u + len), 0) == (sint32)(2u + len);
}

static void uv_h_handle_phone_msg(const uint8_t *p, uint8_t n) {
    if (!p || n == 0u) return;
    switch (p[0]) {
        case UV_PHN_SV_INFO:
            if (n >= 11u) {
                uint16_t dlim = (uint16_t)(((uint16_t)p[3] << 8) | p[4]);
                uint16_t used = (uint16_t)(((uint16_t)p[5] << 8) | p[6]);
                uv_h_dial.err_code = 0u;
                uv_h_dial.trunk_kind = p[2];
                uv_h_dial.daily_limit = dlim;
                uv_h_dial.remaining_sec = (p[2] == 1u && dlim > used) ? (uint16_t)(dlim - used) : (p[2] == 2u ? 3600u : 0u);
                uv_h_gw_udp_port = (uint16_t)(((uint16_t)p[9] << 8) | p[10]);
            }
            break;
        case UV_PHN_SV_MEDIA_READY:
            if (n >= 11u) {
                uint32_t tok = ((uint32_t)p[1] << 24) | ((uint32_t)p[2] << 16) |
                               ((uint32_t)p[3] << 8) | (uint32_t)p[4];
                uint16_t port = (uint16_t)(((uint16_t)p[5] << 8) | p[6]);
                uint8_t codec = p[7];
                uint16_t rem = (uint16_t)(((uint16_t)p[8] << 8) | p[9]);
                uv_h_dial.trunk_kind = p[10];
                uv_h_dial.remaining_sec = rem;
                uv_h_gw_udp_port = port;
                if (uv_h_ctx && uv_h_ctx->active) {
                    uv_h_ctx->mode = UN_VOICE_MODE_SIP_GW;
                    uv_h_ctx->room_id = tok;
                    uv_h_ctx->net_codec = codec ? codec : UN_VOICE_CODEC_ULAW8;
                    uv_h_ctx->remote_port = port;
                    uv_h_peer_valid = uv_h_resolve_peer(uv_h_room_host(), port);
                }
            }
            break;
        case UV_PHN_SV_STATE:
            if (n >= 5u) {
                uv_h_dial.err_code = 0u;
                uv_h_dial.call_state = p[1];
                uv_h_dial.reason_code = p[2];
                uv_h_dial.remaining_sec = (uint16_t)(((uint16_t)p[3] << 8) | p[4]);
                if (uv_h_ctx && uv_h_ctx->active) {
                    if (p[1] == 2u) { /* RINGING */
                        uv_h_ctx->call_state = UN_VOICE_CALL_RINGING;
                        un_voice_dtmf(uv_h_ctx, UN_VOICE_TONE_RINGBACK, 4000u, UN_VOICE_DTMF_LOCAL);
                    } else if (p[1] == 3u) { /* ACTIVE */
                        uv_h_ctx->call_state = UN_VOICE_CALL_ACTIVE;
                        un_voice_dtmf(uv_h_ctx, UN_VOICE_TONE_STOP, 0u, UN_VOICE_DTMF_LOCAL);
                    } else if (p[1] == 4u || p[1] == 5u) { /* ENDED / ERROR */
                        uv_h_ctx->call_state = UN_VOICE_CALL_IDLE;
                        if (p[2] == 6u) { /* BUSY */
                            un_voice_dtmf(uv_h_ctx, UN_VOICE_TONE_BUSY, 1200u, UN_VOICE_DTMF_LOCAL);
                        } else {
                            un_voice_dtmf(uv_h_ctx, UN_VOICE_TONE_STOP, 0u, UN_VOICE_DTMF_LOCAL);
                        }
                    }
                }
            }
            break;
        default:
            break;
    }
}

static void cu_uzenet_voice_room_rx(const uint8_t *bytes, unsigned len) {
    for (unsigned i = 0u; i < len; ++i) {
        uint8_t b = bytes[i];
        if (uv_h_t12_state == 0u) {
            if (b == (uint8_t)(0xF0u | UV_PHN_TUNNEL_ID)) {
                uv_h_t12_state = 1u;
            }
        } else if (uv_h_t12_state == 1u) {
            uv_h_t12_len = b;
            uv_h_t12_pos = 0u;
            if (uv_h_t12_len == 0u || uv_h_t12_len > sizeof(uv_h_t12_buf)) {
                uv_h_t12_state = 0u;
            } else {
                uv_h_t12_state = 2u;
            }
        } else {
            uv_h_t12_buf[uv_h_t12_pos++] = b;
            if (uv_h_t12_pos >= uv_h_t12_len) {
                uv_h_handle_phone_msg(uv_h_t12_buf, uv_h_t12_len);
                uv_h_t12_state = 0u;
            }
        }
    }
}

static uint32_t uv_h_fnv1a(const uint8_t *data, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < n; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static void uv_h_session_voice_rx(void *user, const uint8_t *rec, uint8_t len, uint32_t now) {
    (void)user;
    if (!uv_h_ctx || !uv_h_ctx->active) return;
    uint8_t uv_pkt[UN_VOICE_UDP_MAX_PKT];
    uint16_t uv_len = uv3_unpack_voice_to_uv(rec, len, uv_h_ctx->room_id, uv_pkt, (uint16_t)sizeof(uv_pkt));
    if (uv_len) un_voice_rx_udp(uv_h_ctx, uv_pkt, uv_len, now);
}

static void uv_h_send_udp(void *user, const uint8_t *pkt, uint16_t len) {
    (void)user;
    if (!pkt || !len) return;
    /* In UZENET_SESSION mode, route voice over the unified v3 match UDP socket
     * (piggybacked on gameplay packets or standalone voice-only; direct P2P + relay). */
    if (uv_h_ctx && uv_h_ctx->mode == UN_VOICE_MODE_UZENET_SESSION) {
        if (un_client.state >= UC_WAITING && un_client.state <= UC_READY) {
            uint8_t rec[UV3_VOICE_MAX_REC];
            uint8_t rlen = uv3_pack_voice_from_uv(pkt, len, rec);
            if (rlen) (void)uc_voice_queue(&un_client, rec, rlen, un_ms);
        }
        return;
    }
    if (uv_h_fd == ESP_INVALID_SOCKET) return;
    if (uv_h_peer_valid) {
        (void)sendto(uv_h_fd, (const char *)pkt, (int)len, 0,
                     (struct sockaddr *)&uv_h_peer, sizeof(uv_h_peer));
        return;
    }
}

static void cu_uzenet_voice_reset(void) {
    uc_set_voice_rx(&un_client, NULL, NULL);
    ulr_close_sock(&uv_h_fd);
    uv_h_peer_valid = false;
    uv_h_pace_valid = false;
    uv_h_pace_next_cyc = 0u;
    uv_h_t12_state = 0u;
    uv_h_t12_len = 0u;
    uv_h_t12_pos = 0u;
    uv_h_dial_watch = false;
    uv_h_hello_pending = false;
    memset(&uv_h_dial, 0, sizeof(uv_h_dial));
    memset(&uv_h_peer, 0, sizeof(uv_h_peer));
    if (uv_h_ctx) {
        un_voice_close(uv_h_ctx);
        free(uv_h_ctx);
        uv_h_ctx = NULL;
    }
}

uint8_t ue_voice_open_auto(UrClient *c, uint32_t now) {
    (void)now;
    if (!c) return 0u;
    cu_uzenet_voice_reset();
    uv_h_ctx = (un_voice_ctx_t *)calloc(1, sizeof(*uv_h_ctx));
    if (!uv_h_ctx) return 0u;
    {
        un_voice_plat_t pl = { NULL, uv_h_send_udp, NULL };
        un_voice_init(uv_h_ctx, &pl);
    }
    uint32_t room_id = uv_h_fnv1a(c->match, sizeof(c->match));
    uc_set_voice_rx(c, uv_h_session_voice_rx, NULL);
    un_voice_open(uv_h_ctx, UN_VOICE_MODE_UZENET_SESSION,
                  UN_VOICE_CODEC_ADPCM4, UN_VOICE_CODEC_ADPCM4,
                  4u, (uint8_t)(UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI | UN_VOICE_CFG_TX_VAD),
                  room_id, c->peer, 0u, 0u);
    return 1u;
}

void ue_voice_write_cb(UrClient *c, const uint8_t *p, uint8_t n, uint32_t now) {
    (void)c;
    if (!uv_h_ctx || !uv_h_ctx->active || !p || !n) return;
    (void)un_voice_tick(uv_h_ctx, p[0], 0u, p + 1u, (uint8_t)(n - 1u), NULL, NULL, NULL, 0u, now);
}

uint8_t ue_voice_poll_push(UrClient *c, uint8_t out[24], uint32_t now) {
    (void)c;
    if (!uv_h_ctx || !uv_h_ctx->active) return 0u;
    uint8_t st = 0u, talkers = 0u;
    uint8_t rx_n = un_voice_tick(uv_h_ctx, 0u, 22u, NULL, 0u, &st, &talkers, out + 2u, 22u, now);
    out[0] = st;
    out[1] = talkers;
    return (uint8_t)(2u + rx_n);
}

boole cu_uzenet_voice_direct_active(void) {
    return (boole)(uv_h_ctx && uv_h_ctx->active &&
                   (uv_h_ctx->cfg_flags & UN_VOICE_CFG_DIRECT_PCM) &&
                   !un_session.active);
}

static void cu_uzenet_voice_pace(uint32_t now_cycle) {
    uint32_t step;
    if (!uv_h_ctx || !uv_h_ctx->active) return;
    if (!(uv_h_ctx->cfg_flags & UN_VOICE_CFG_DIRECT_PCM)) return;
    if (un_session.active) return; /* Raw PCM stream requires dedicated UART0 RX */
    step = 1820u * (uint32_t)(uv_h_ctx->sample_div ? uv_h_ctx->sample_div : 2u);
    if (!uv_h_pace_valid) {
        uv_h_pace_next_cyc = now_cycle + step;
        uv_h_pace_valid = true;
        return;
    }
    if ((int32_t)(now_cycle - uv_h_pace_next_cyc) < 0) return;
    /* Emit at most 1 byte per tick (and realign if badly stalled) so AVR UDR0 never overruns */
    if ((int32_t)(now_cycle - uv_h_pace_next_cyc) > (int32_t)(step * 4u)) {
        uv_h_pace_next_cyc = now_cycle;
    }
    uv_h_pace_next_cyc += step;
    {
        uint8_t sample_b = 0u;
        if (un_voice_pull_sample(uv_h_ctx, &sample_b, un_ms)) {
            un_raw_write(&sample_b, 1u);
        }
    }
}

static void cu_uzenet_voice_tick(void) {
    uint8_t pkt[UN_VOICE_UDP_MAX_PKT];
    if (uv_h_dial_watch) {
        cu_state_esp_t *es = cu_esp_get_state();
        if (es->link_state[0] == CU_ESP_LS_OPEN) {
            if (uv_h_hello_pending) {
                uint8_t msg[2] = { UV_PHN_CL_HELLO, 1u };
                if (uv_h_send_tunnel12(msg, sizeof(msg))) {
                    uv_h_hello_pending = false;
                    uv_h_dial.err_code = 0u;
                }
            }
            (void)cu_esp_process_ipd();
        } else {
            uv_h_room_logged_in = false;
        }
    }
    if (!uv_h_ctx || !uv_h_ctx->active || uv_h_fd == ESP_INVALID_SOCKET) return;
    for (unsigned budget = 0u; budget < 16u; ++budget) {
        struct sockaddr_in from;
        socklen_t flen = (socklen_t)sizeof(from);
        int n = (int)recvfrom(uv_h_fd, (char *)pkt, (int)sizeof(pkt), 0,
                              (struct sockaddr *)&from, &flen);
        if (n <= 0) break;
        if (!uv_h_peer_valid && uv_h_ctx->mode == UN_VOICE_MODE_P2P_UDP) {
            uv_h_peer = from;
            uv_h_peer_valid = true;
            uv_h_ctx->remote_port = ntohs(from.sin_port);
        }
        un_voice_rx_udp(uv_h_ctx, pkt, (uint16_t)n, un_ms);
    }
}

static bool uv_h_resolve_peer(const char *host, uint16_t port) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (!host || !host[0] || !port) return false;
    unsigned long ip = inet_addr(host);
    if (ip != INADDR_NONE) {
        sa.sin_addr.s_addr = (uint32_t)ip;
        uv_h_peer = sa;
        return true;
    }
#if !defined(__EMSCRIPTEN__)
    {
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(host, NULL, &hints, &res) == 0 && res) {
            memcpy(&sa.sin_addr, &((struct sockaddr_in *)res->ai_addr)->sin_addr,
                   sizeof(sa.sin_addr));
            freeaddrinfo(res);
            uv_h_peer = sa;
            return true;
        }
        if (res) freeaddrinfo(res);
    }
#endif
    return false;
}

static void uv_h_fill_status(coproc_rsp_voice_status_t *st, uint8_t err) {
    memset(st, 0, sizeof(*st));
    st->err_code = err;
    if (uv_h_ctx && uv_h_ctx->active) {
        st->call_state = uv_h_ctx->call_state;
        st->peer_count = un_voice_active_peer_count(uv_h_ctx, un_ms);
        st->uart_codec = uv_h_ctx->uart_codec;
        st->local_port = uv_h_ctx->local_port;
        st->sample_div = uv_h_ctx->sample_div;
    }
}

static int cu_uzenet_voice_bridge_io(uint8_t opcode,
                                     const uint8_t *payload, uint16_t len,
                                     uint8_t *out_opcode,
                                     uint8_t *out_buf, uint16_t out_cap,
                                     uint16_t *out_len) {
    if (!out_opcode || !out_buf || !out_len) return -1;
    *out_len = 0u;

    switch (opcode) {
        case COPROC_CMD_VOICE_OPEN: {
            coproc_cmd_voice_open_t cmd;
            coproc_rsp_voice_status_t st;
            char host[128];
            uint16_t bound_port = 0u;

            if (len < sizeof(cmd) || out_cap < sizeof(st)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if ((uint16_t)(sizeof(cmd) + cmd.host_len) > len) return -1;

            {
                coproc_rsp_voice_dial_t saved_dial = uv_h_dial;
                bool keep_dial = (cmd.mode == UN_VOICE_MODE_SIP_GW);
                cu_uzenet_voice_reset();
                if (keep_dial) uv_h_dial = saved_dial;
            }
            uv_h_ctx = (un_voice_ctx_t *)calloc(1, sizeof(*uv_h_ctx));
            if (!uv_h_ctx) {
                uv_h_fill_status(&st, 1u);
                memcpy(out_buf, &st, sizeof(st));
                *out_opcode = COPROC_RSP_VOICE_STATUS;
                *out_len = (uint16_t)sizeof(st);
                return 0;
            }
            {
                un_voice_plat_t pl = { NULL, uv_h_send_udp, ucp_host_flash_read };
                un_voice_init(uv_h_ctx, &pl);
            }

            memset(host, 0, sizeof(host));
            if (cmd.host_len > 0u) {
                uint8_t copy_n = cmd.host_len < (sizeof(host) - 1u) ? cmd.host_len : (uint8_t)(sizeof(host) - 1u);
                memcpy(host, payload + sizeof(cmd), copy_n);
            }

            if (cmd.mode == UN_VOICE_MODE_UZENET_SESSION) {
                if (cmd.room_id == 0u) {
                    cmd.room_id = (un_client.state >= UC_BINDING)
                                      ? uv_h_fnv1a(un_client.match, sizeof(un_client.match))
                                      : 0x554E5631u;
                }
                if (cmd.peer_id == 0u && un_client.state >= UC_BINDING) {
                    cmd.peer_id = un_client.peer;
                }
                bound_port = 0u;
                uc_set_voice_rx(&un_client, uv_h_session_voice_rx, NULL);
            } else if (cmd.mode != UN_VOICE_MODE_LOOPBACK) {
                struct sockaddr_in sa;
                socklen_t salen = (socklen_t)sizeof(sa);
                uv_h_fd = socket(AF_INET, SOCK_DGRAM, 0);
                if (uv_h_fd == ESP_INVALID_SOCKET) {
                    cu_uzenet_voice_reset();
                    uv_h_fill_status(&st, 2u);
                    memcpy(out_buf, &st, sizeof(st));
                    *out_opcode = COPROC_RSP_VOICE_STATUS;
                    *out_len = (uint16_t)sizeof(st);
                    return 0;
                }
                {
                    int reuse = 1;
                    (void)setsockopt(uv_h_fd, SOL_SOCKET, SO_REUSEADDR,
                                     (const char *)&reuse, sizeof(reuse));
                }
                (void)ulr_set_nonblock(uv_h_fd);
                memset(&sa, 0, sizeof(sa));
                sa.sin_family = AF_INET;
                sa.sin_addr.s_addr = htonl(INADDR_ANY);
                sa.sin_port = htons(cmd.local_port);
                if (bind(uv_h_fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
                    cu_uzenet_voice_reset();
                    uv_h_fill_status(&st, 3u);
                    memcpy(out_buf, &st, sizeof(st));
                    *out_opcode = COPROC_RSP_VOICE_STATUS;
                    *out_len = (uint16_t)sizeof(st);
                    return 0;
                }
                if (getsockname(uv_h_fd, (struct sockaddr *)&sa, &salen) == 0) {
                    bound_port = ntohs(sa.sin_port);
                } else {
                    bound_port = cmd.local_port;
                }
                uv_h_peer_valid = uv_h_resolve_peer(host, cmd.remote_port);
            } else {
                bound_port = cmd.local_port;
            }

            un_voice_open(uv_h_ctx, cmd.mode, cmd.uart_codec, cmd.net_codec,
                          cmd.sample_div, cmd.cfg_flags, cmd.room_id, cmd.peer_id,
                          bound_port, cmd.remote_port);
            uv_h_pace_valid = false;
            uv_h_fill_status(&st, 0u);
            memcpy(out_buf, &st, sizeof(st));
            *out_opcode = COPROC_RSP_VOICE_STATUS;
            *out_len = (uint16_t)sizeof(st);
            return 0;
        }

        case COPROC_CMD_VOICE_CLOSE: {
            coproc_rsp_voice_status_t st;
            if (out_cap < sizeof(st)) return -1;
            cu_uzenet_voice_reset();
            uv_h_fill_status(&st, 0u);
            memcpy(out_buf, &st, sizeof(st));
            *out_opcode = COPROC_RSP_VOICE_STATUS;
            *out_len = (uint16_t)sizeof(st);
            return 0;
        }

        case COPROC_CMD_VOICE_CTRL: {
            coproc_cmd_voice_ctrl_t cmd;
            coproc_rsp_voice_status_t st;
            if (len < sizeof(cmd) || out_cap < sizeof(st)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if (uv_h_ctx && uv_h_ctx->active) {
                un_voice_ctrl(uv_h_ctx, cmd.tx_gain, cmd.rx_gain,
                              cmd.ctrl_flags, cmd.mute_peer_mask);
                if (len >= sizeof(cmd) + 1u) {
                    un_voice_set_fx(uv_h_ctx, payload[sizeof(cmd)]);
                }
                if (len >= sizeof(cmd) + 1u + UN_VOICE_MAX_PEERS) {
                    un_voice_set_peer_gains(uv_h_ctx, payload + sizeof(cmd) + 1u);
                }
                uv_h_fill_status(&st, 0u);
            } else {
                uv_h_fill_status(&st, 4u);
            }
            memcpy(out_buf, &st, sizeof(st));
            *out_opcode = COPROC_RSP_VOICE_STATUS;
            *out_len = (uint16_t)sizeof(st);
            return 0;
        }

        case COPROC_CMD_VOICE_CLIP: {
            coproc_cmd_voice_clip_t cmd;
            coproc_rsp_voice_status_t st;
            if (len < sizeof(cmd) || out_cap < sizeof(st)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if (uv_h_ctx && uv_h_ctx->active) {
                un_voice_clip(uv_h_ctx, cmd.flash_off, cmd.byte_len,
                              cmd.codec, cmd.gain, cmd.flags);
                uv_h_fill_status(&st, 0u);
            } else {
                uv_h_fill_status(&st, 4u);
            }
            memcpy(out_buf, &st, sizeof(st));
            *out_opcode = COPROC_RSP_VOICE_STATUS;
            *out_len = (uint16_t)sizeof(st);
            return 0;
        }

        case COPROC_CMD_VOICE_DTMF: {
            coproc_cmd_voice_dtmf_t cmd;
            coproc_rsp_voice_status_t st;
            if (len < sizeof(cmd) || out_cap < sizeof(st)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if (uv_h_ctx && uv_h_ctx->active) {
                un_voice_dtmf(uv_h_ctx, cmd.tone_id, cmd.duration_ms, cmd.flags);
                uv_h_fill_status(&st, 0u);
            } else {
                uv_h_fill_status(&st, 4u);
            }
            memcpy(out_buf, &st, sizeof(st));
            *out_opcode = COPROC_RSP_VOICE_STATUS;
            *out_len = (uint16_t)sizeof(st);
            return 0;
        }

        case COPROC_CMD_VOICE_STATUS: {
            coproc_rsp_voice_status_t st;
            if (out_cap < sizeof(st)) return -1;
            cu_uzenet_voice_tick();
            uv_h_fill_status(&st, (uv_h_ctx && uv_h_ctx->active) ? 0u : 4u);
            memcpy(out_buf, &st, sizeof(st));
            *out_opcode = COPROC_RSP_VOICE_STATUS;
            *out_len = (uint16_t)sizeof(st);
            return 0;
        }

        case COPROC_CMD_VOICE_DIAL: {
            coproc_cmd_voice_dial_t cmd;
            coproc_rsp_voice_dial_t rsp;
            if (len < sizeof(cmd) || out_cap < sizeof(rsp)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if ((uint16_t)(sizeof(cmd) + cmd.digit_len) > len || cmd.digit_len > 20u) {
                memset(&rsp, 0, sizeof(rsp));
                rsp.err_code = 2u;
                memcpy(out_buf, &rsp, sizeof(rsp));
                *out_opcode = COPROC_RSP_VOICE_DIAL;
                *out_len = (uint16_t)sizeof(rsp);
                return 0;
            }
            cu_uzenet_voice_tick();
            if (cmd.op == COPROC_VOICE_DIAL_INFO) {
                uint8_t msg[2] = { UV_PHN_CL_HELLO, 1u };
                if (uv_h_send_tunnel12(msg, sizeof(msg))) {
                    uv_h_dial.err_code = 0u;
                    uv_h_hello_pending = false;
                } else {
                    uv_h_dial.err_code = 1u;
                    uv_h_hello_pending = true;
                }
            } else if (cmd.op == COPROC_VOICE_DIAL_CALL) {
                uint8_t msg[3u + 20u];
                msg[0] = UV_PHN_CL_DIAL;
                msg[1] = cmd.flags;
                msg[2] = cmd.digit_len;
                if (cmd.digit_len > 0u) memcpy(msg + 3u, payload + sizeof(cmd), cmd.digit_len);
                uv_h_dial.reason_code = 0u;
                if (uv_h_send_tunnel12(msg, (uint8_t)(3u + cmd.digit_len))) {
                    uv_h_dial.err_code = 0u;
                    uv_h_dial.call_state = 1u; /* DIALING */
                } else {
                    uv_h_dial.err_code = 1u;
                    uv_h_dial.call_state = 5u; /* ERROR */
                }
            } else if (cmd.op == COPROC_VOICE_DIAL_HANGUP) {
                uint8_t msg[1] = { UV_PHN_CL_HANGUP };
                (void)uv_h_send_tunnel12(msg, sizeof(msg));
                uv_h_dial.call_state = 0u;
                uv_h_dial.reason_code = 0u;
                uv_h_dial.err_code = 0u;
            } else if (cmd.op == COPROC_VOICE_DIAL_DTMF && cmd.digit_len >= 1u) {
                uint8_t msg[2] = { UV_PHN_CL_DTMF, payload[sizeof(cmd)] };
                uv_h_dial.err_code = uv_h_send_tunnel12(msg, sizeof(msg)) ? 0u : 1u;
            } else if (cmd.op == COPROC_VOICE_DIAL_POLL) {
                /* Just return latest cached state pumped by cu_uzenet_voice_tick() */
            }
            rsp = uv_h_dial;
            memcpy(out_buf, &rsp, sizeof(rsp));
            *out_opcode = COPROC_RSP_VOICE_DIAL;
            *out_len = (uint16_t)sizeof(rsp);
            return 0;
        }

        case COPROC_CMD_VOICE_TICK: {
            coproc_cmd_voice_tick_t cmd;
            coproc_rsp_voice_tick_t rsp;
            uint8_t rx_n = 0u;
            uint16_t tx_len;
            uint8_t max_rx;

            if (len < sizeof(cmd) || out_cap < sizeof(rsp)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            tx_len = (uint16_t)(len - sizeof(cmd));
            if (tx_len > UN_VOICE_MAX_UART_DATA) tx_len = UN_VOICE_MAX_UART_DATA;

            cu_uzenet_voice_tick();
            memset(&rsp, 0, sizeof(rsp));
            max_rx = (out_cap - sizeof(rsp) > UN_VOICE_MAX_UART_DATA)
                         ? (uint8_t)UN_VOICE_MAX_UART_DATA
                         : (uint8_t)(out_cap - sizeof(rsp));
            if (uv_h_ctx && uv_h_ctx->active) {
                rx_n = un_voice_tick(uv_h_ctx, cmd.flags, cmd.rx_want,
                                     payload + sizeof(cmd), (uint8_t)tx_len,
                                     &rsp.status, &rsp.talkers,
                                     out_buf + sizeof(rsp), max_rx, un_ms);
                if ((uv_h_ctx->cfg_flags & UN_VOICE_CFG_DIRECT_PCM) && cmd.rx_want == 0u) {
                    /* Quiet uplink tick: keep UART0 RX 100% raw paced PCM bytes */
                    *out_opcode = 0u;
                    *out_len = 0u;
                    return 0;
                }
            }
            memcpy(out_buf, &rsp, sizeof(rsp));
            *out_opcode = COPROC_RSP_VOICE_TICK;
            *out_len = (uint16_t)(sizeof(rsp) + rx_n);
            return 0;
        }

        default:
            return -1;
    }
}
