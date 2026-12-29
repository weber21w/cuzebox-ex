/* Host emulator adapter for the UzeNet Voice Coprocessor (COPROC_CMD_VOICE_*).
 * Shares third_party/uzenet/src/un_voice_core.c identically with ESP8266.
 * Lazily allocates un_voice_ctx_t only while a voice session is open (0 B idle).
 * Mirrors firmware un_coproc.inc (CONFIG_UN_VOICE): in relay builds a
 * non-blocking UDP socket carries P2P / Room / SIP-gateway audio and
 * UZENET_SESSION audio rides the v3 match socket; LOOPBACK needs neither. */
#include "third_party/uzenet/include/un_voice_core.h"

static un_voice_ctx_t    *uv_h_ctx;
static ESP_SOCKET         uv_h_fd = ESP_INVALID_SOCKET;
static struct sockaddr_in uv_h_peer;
static bool               uv_h_peer_valid;

/* firmware CONFIG_UN_RELAY: P2P/SIP sockets, UZENET_SESSION routing and the
 * relay endpoint's auto-voice hooks exist only in relay builds. */
static bool uv_h_relay(void) {
    return cu_uzenet_has(CU_UN_FEAT_RELAY) ? true : false;
}

static uint32_t uv_h_fnv1a(const uint8_t *data, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < n; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h ? h : 1u;
}

/* firmware ucp_voice_reset */
static void cu_uzenet_voice_reset(void) {
    uc_set_voice_rx(&un_client, NULL, NULL);
    ulr_close_sock(&uv_h_fd);
    uv_h_peer_valid = false;
    memset(&uv_h_peer, 0, sizeof(uv_h_peer));
    if (uv_h_ctx) {
        un_voice_close(uv_h_ctx);
        free(uv_h_ctx);
        uv_h_ctx = NULL;
    }
}

/* firmware ucp_voice_send_udp */
static void uv_h_send_udp(void *user, const uint8_t *pkt, uint16_t len) {
    (void)user;
    if (!uv_h_ctx || !uv_h_ctx->active || !pkt || !len) return;
    if (!uv_h_relay()) return;
    if (uv_h_ctx->mode == UN_VOICE_MODE_UZENET_SESSION) {
        if (un_client.state >= UC_WAITING && un_client.state <= UC_READY) {
            uint8_t rec[UV3_VOICE_MAX_REC];
            uint8_t rlen = uv3_pack_voice_from_uv(pkt, len, rec);
            if (rlen) (void)uc_voice_queue(&un_client, rec, rlen, un_now());
        }
        return;
    }
    if (uv_h_fd != ESP_INVALID_SOCKET && uv_h_peer_valid) {
        (void)sendto(uv_h_fd, (const char *)pkt, (int)len, 0,
                     (struct sockaddr *)&uv_h_peer, sizeof(uv_h_peer));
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

/* firmware ucp_voice_poll_udp: only VOICE_STATUS / VOICE_TICK drain the
 * socket, at most 8 datagrams per command. */
static void uv_h_poll_udp(uint32_t now_ms) {
    uint8_t pkt[UN_VOICE_UDP_MAX_PKT];
    if (!uv_h_ctx || !uv_h_ctx->active || uv_h_fd == ESP_INVALID_SOCKET) return;
    for (unsigned budget = 0u; budget < 8u; ++budget) {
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
        un_voice_rx_udp(uv_h_ctx, pkt, (uint16_t)n, now_ms);
    }
}

/* firmware ucp_voice_on_rx */
static void uv_h_session_voice_rx(void *user, const uint8_t *rec, uint8_t len, uint32_t now) {
    (void)user;
    if (!uv_h_ctx || !uv_h_ctx->active) return;
    uint8_t uv_pkt[UN_VOICE_UDP_MAX_PKT];
    uint16_t uv_len = uv3_unpack_voice_to_uv(rec, len, uv_h_ctx->room_id, uv_pkt, (uint16_t)sizeof(uv_pkt));
    if (uv_len) un_voice_rx_udp(uv_h_ctx, uv_pkt, uv_len, now);
}

/* Relay endpoint auto-voice hooks. The firmware defines these only with
 * CONFIG_UN_COPROC + CONFIG_UN_VOICE + CONFIG_UN_RELAY; any other build links
 * the weak no-op stubs in src/un_endpoint.c. */
static bool uv_h_endpoint_voice(void) {
    return cu_uzenet_has(CU_UN_FEAT_COPROC | CU_UN_FEAT_VOICE | CU_UN_FEAT_RELAY) ? true : false;
}

uint8_t ue_voice_open_auto(UrClient *c, uint32_t now) {
    (void)now;
    if (!uv_h_endpoint_voice()) return 0u;
    if (!c) return 0u;
    cu_uzenet_voice_reset();
    uv_h_ctx = (un_voice_ctx_t *)calloc(1, sizeof(*uv_h_ctx));
    if (!uv_h_ctx) return 0u;
    {
        un_voice_plat_t pl = { NULL, uv_h_send_udp, ucp_host_flash_read };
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
    if (!uv_h_endpoint_voice()) return;
    if (!uv_h_ctx || !uv_h_ctx->active || !p || !n) return;
    (void)un_voice_tick(uv_h_ctx, p[0], 0u, p + 1u, (uint8_t)(n - 1u), NULL, NULL, NULL, 0u, now);
}

uint8_t ue_voice_poll_push(UrClient *c, uint8_t out[24], uint32_t now) {
    (void)c;
    if (!uv_h_endpoint_voice()) return 0u;
    if (!uv_h_ctx || !uv_h_ctx->active) return 0u;
    uint8_t st = 0u, talkers = 0u;
    uint8_t rx_n = un_voice_tick(uv_h_ctx, 0u, 22u, NULL, 0u, &st, &talkers, out + 2u, 22u, now);
    out[0] = st;
    out[1] = talkers;
    return (uint8_t)(2u + rx_n);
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

static int uv_h_status_reply(uint8_t err, uint8_t *out_opcode, uint8_t *out_buf, uint16_t *out_len) {
    coproc_rsp_voice_status_t st;
    uv_h_fill_status(&st, err);
    memcpy(out_buf, &st, sizeof(st));
    *out_opcode = COPROC_RSP_VOICE_STATUS;
    *out_len = (uint16_t)sizeof(st);
    return 0;
}

/* firmware un_coproc.inc ucp_voice_io */
static int cu_uzenet_voice_bridge_io(uint8_t opcode,
                                     const uint8_t *payload, uint16_t len,
                                     uint8_t *out_opcode,
                                     uint8_t *out_buf, uint16_t out_cap,
                                     uint16_t *out_len) {
    const bool relay = uv_h_relay();
    if (!out_opcode || !out_buf || !out_len) return -1;
    *out_len = 0u;

    switch (opcode) {
        case COPROC_CMD_VOICE_OPEN: {
            coproc_cmd_voice_open_t cmd;
            uint16_t bound_port = 0u;

            if (len < sizeof(cmd) || out_cap < sizeof(coproc_rsp_voice_status_t)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if ((uint16_t)(sizeof(cmd) + cmd.host_len) > len) return -1;

            cu_uzenet_voice_reset();
            uv_h_ctx = (un_voice_ctx_t *)calloc(1, sizeof(*uv_h_ctx));
            if (!uv_h_ctx) return uv_h_status_reply(1u, out_opcode, out_buf, out_len);
            {
                un_voice_plat_t pl = { NULL, uv_h_send_udp, ucp_host_flash_read };
                un_voice_init(uv_h_ctx, &pl);
            }

            if (cmd.mode == UN_VOICE_MODE_UZENET_SESSION) {
                if (relay) {
                    if (cmd.room_id == 0u) {
                        cmd.room_id = (un_client.state >= UC_BINDING)
                                          ? uv_h_fnv1a(un_client.match, sizeof(un_client.match))
                                          : 0x554E5631u;
                    }
                    if (cmd.peer_id == 0u && un_client.state >= UC_BINDING) {
                        cmd.peer_id = un_client.peer;
                    }
                    uc_set_voice_rx(&un_client, uv_h_session_voice_rx, NULL);
                }
            } else if (cmd.mode != UN_VOICE_MODE_LOOPBACK) {
                struct sockaddr_in sa;
                socklen_t salen = (socklen_t)sizeof(sa);
                if (!relay || ucp_stopped_wifi) {
                    cu_uzenet_voice_reset();
                    return uv_h_status_reply(2u, out_opcode, out_buf, out_len);
                }
                uv_h_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
                if (uv_h_fd == ESP_INVALID_SOCKET) {
                    cu_uzenet_voice_reset();
                    return uv_h_status_reply(2u, out_opcode, out_buf, out_len);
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
                    return uv_h_status_reply(3u, out_opcode, out_buf, out_len);
                }
                if (getsockname(uv_h_fd, (struct sockaddr *)&sa, &salen) == 0) {
                    bound_port = ntohs(sa.sin_port);
                } else {
                    bound_port = cmd.local_port;
                }
                if (cmd.host_len > 0u) {
                    char host[128];
                    uint8_t copy_n = cmd.host_len < (sizeof(host) - 1u) ? cmd.host_len : (uint8_t)(sizeof(host) - 1u);
                    memcpy(host, payload + sizeof(cmd), copy_n);
                    host[copy_n] = '\0';
                    uv_h_peer_valid = uv_h_resolve_peer(host, cmd.remote_port);
                }
            } else {
                bound_port = cmd.local_port;
            }

            un_voice_open(uv_h_ctx, cmd.mode, cmd.uart_codec, cmd.net_codec,
                          cmd.sample_div, cmd.cfg_flags, cmd.room_id, cmd.peer_id,
                          bound_port, cmd.remote_port);
            return uv_h_status_reply(0u, out_opcode, out_buf, out_len);
        }

        case COPROC_CMD_VOICE_CLOSE: {
            if (out_cap < sizeof(coproc_rsp_voice_status_t)) return -1;
            cu_uzenet_voice_reset();
            return uv_h_status_reply(0u, out_opcode, out_buf, out_len);
        }

        case COPROC_CMD_VOICE_CTRL: {
            coproc_cmd_voice_ctrl_t cmd;
            if (len < sizeof(cmd) || out_cap < sizeof(coproc_rsp_voice_status_t)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if (!uv_h_ctx || !uv_h_ctx->active) return uv_h_status_reply(4u, out_opcode, out_buf, out_len);
            un_voice_ctrl(uv_h_ctx, cmd.tx_gain, cmd.rx_gain,
                          cmd.ctrl_flags, cmd.mute_peer_mask);
            if (len >= sizeof(cmd) + 1u) {
                un_voice_set_fx(uv_h_ctx, payload[sizeof(cmd)]);
            }
            if (len >= sizeof(cmd) + 1u + UN_VOICE_MAX_PEERS) {
                un_voice_set_peer_gains(uv_h_ctx, payload + sizeof(cmd) + 1u);
            }
            return uv_h_status_reply(0u, out_opcode, out_buf, out_len);
        }

        case COPROC_CMD_VOICE_CLIP: {
            coproc_cmd_voice_clip_t cmd;
            if (len < sizeof(cmd) || out_cap < sizeof(coproc_rsp_voice_status_t)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if (!uv_h_ctx || !uv_h_ctx->active) return uv_h_status_reply(4u, out_opcode, out_buf, out_len);
            un_voice_clip(uv_h_ctx, cmd.flash_off, cmd.byte_len,
                          cmd.codec, cmd.gain, cmd.flags);
            return uv_h_status_reply(0u, out_opcode, out_buf, out_len);
        }

        case COPROC_CMD_VOICE_DTMF: {
            coproc_cmd_voice_dtmf_t cmd;
            if (len < sizeof(cmd) || out_cap < sizeof(coproc_rsp_voice_status_t)) return -1;
            memcpy(&cmd, payload, sizeof(cmd));
            if (!uv_h_ctx || !uv_h_ctx->active) return uv_h_status_reply(4u, out_opcode, out_buf, out_len);
            un_voice_dtmf(uv_h_ctx, cmd.tone_id, cmd.duration_ms, cmd.flags);
            return uv_h_status_reply(0u, out_opcode, out_buf, out_len);
        }

        case COPROC_CMD_VOICE_STATUS: {
            if (out_cap < sizeof(coproc_rsp_voice_status_t)) return -1;
            if (relay) uv_h_poll_udp(un_ms);
            return uv_h_status_reply((uv_h_ctx && uv_h_ctx->active) ? 0u : 4u,
                                     out_opcode, out_buf, out_len);
        }

        case COPROC_CMD_VOICE_DIAL: {
            /* The firmware has no PSTN/SIP dial service: a fixed "unavailable"
             * reply, whatever the request holds. */
            coproc_rsp_voice_dial_t rsp;
            if (out_cap < sizeof(rsp)) return -1;
            memset(&rsp, 0, sizeof(rsp));
            rsp.err_code = 1u;
            rsp.call_state = 5u;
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
            if (relay) uv_h_poll_udp(un_ms);
            tx_len = (uint16_t)(len - sizeof(cmd));
            if (tx_len > UN_VOICE_MAX_UART_DATA) tx_len = UN_VOICE_MAX_UART_DATA;
            memset(&rsp, 0, sizeof(rsp));
            max_rx = (out_cap - sizeof(rsp) > UN_VOICE_MAX_UART_DATA)
                         ? (uint8_t)UN_VOICE_MAX_UART_DATA
                         : (uint8_t)(out_cap - sizeof(rsp));
            if (uv_h_ctx && uv_h_ctx->active) {
                rx_n = un_voice_tick(uv_h_ctx, cmd.flags, cmd.rx_want,
                                     payload + sizeof(cmd), (uint8_t)tx_len,
                                     &rsp.status, &rsp.talkers,
                                     out_buf + sizeof(rsp), max_rx, un_ms);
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
