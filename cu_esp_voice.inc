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

static uint32_t uv_h_fnv1a(const uint8_t *data, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < n; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static void uv_h_send_udp(void *user, const uint8_t *pkt, uint16_t len) {
    (void)user;
    if (uv_h_fd == ESP_INVALID_SOCKET || !pkt || !len) return;
    if (uv_h_peer_valid) {
        (void)sendto(uv_h_fd, (const char *)pkt, (int)len, 0,
                     (struct sockaddr *)&uv_h_peer, sizeof(uv_h_peer));
        return;
    }
    /* In UZENET_SESSION mode without an explicit remote host, fan out to known direct match peers */
    if (uv_h_ctx && uv_h_ctx->mode == UN_VOICE_MODE_UZENET_SESSION && un_client.state >= UC_BINDING) {
        for (unsigned i = 0u; i < 4u; ++i) {
            if (!un_client.peers[i].known) continue;
            struct sockaddr_in sa;
            uint16_t pport = (uint16_t)(((uint16_t)un_client.peers[i].address[4] << 8) |
                                        (uint16_t)un_client.peers[i].address[5]);
            uint16_t vport = uv_h_ctx->remote_port ? uv_h_ctx->remote_port : (uint16_t)(pport + 1u);
            if (!vport) continue;
            memset(&sa, 0, sizeof(sa));
            sa.sin_family = AF_INET;
            memcpy(&sa.sin_addr.s_addr, un_client.peers[i].address, 4);
            sa.sin_port = htons(vport);
            (void)sendto(uv_h_fd, (const char *)pkt, (int)len, 0,
                         (struct sockaddr *)&sa, sizeof(sa));
        }
    }
}

static void cu_uzenet_voice_reset(void) {
    ulr_close_sock(&uv_h_fd);
    uv_h_peer_valid = false;
    uv_h_pace_valid = false;
    uv_h_pace_next_cyc = 0u;
    memset(&uv_h_peer, 0, sizeof(uv_h_peer));
    if (uv_h_ctx) {
        un_voice_close(uv_h_ctx);
        free(uv_h_ctx);
        uv_h_ctx = NULL;
    }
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

            cu_uzenet_voice_reset();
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
            }

            if (cmd.mode != UN_VOICE_MODE_LOOPBACK) {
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
