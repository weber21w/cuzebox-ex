#include "un_room_core.h"
#include <string.h>

static void core_zero(void *ptr, size_t n) {
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (n--) *p++ = 0u;
}

static int core_ct_eq(const uint8_t *a, const uint8_t *b, size_t n) {
    uint8_t diff = 0u;
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0u;
}

static unsigned core_popcount4(uint8_t m) {
    m &= 0x0Fu;
    return (unsigned)((m & 1u) + ((m >> 1) & 1u) + ((m >> 2) & 1u) + ((m >> 3) & 1u));
}

static int core_same_addr(const ur_core_addr_t *a, const ur_core_addr_t *b) {
    return a->port_le == b->port_le && memcmp(a->ip, b->ip, 4) == 0;
}

static int core_oob_rate_take(uint64_t *next, uint64_t now) {
    uint64_t period = 1000u;
    unsigned burst = 8u;
    if (*next > now && *next - now > (burst - 1u) * period) return 0;
    *next = (*next > now ? *next : now) + period;
    return 1;
}

static uint64_t core_now(const UrRoomCorePlatform *plat) {
    return (plat && plat->now_us) ? plat->now_us(plat->user) : 0u;
}

static int core_rand(const UrRoomCorePlatform *plat, uint8_t *out, size_t len) {
    return (plat && plat->random_bytes) ? plat->random_bytes(plat->user, out, len) : 0;
}

static void core_send(UrRoomCore *r, const UrRoomCorePlatform *plat,
                      unsigned peer, uint8_t type, uint32_t frame,
                      uint8_t mask, const uint8_t pads[8],
                      const ur_core_addr_t *to) {
    uint8_t packet[UR_PACKET_MAX], samples[32];
    uint8_t width = r->history.width;
    UrCorePeer *p = &r->peer[peer];
    if (!plat || !plat->send_udp) return;
    if (type == UR_FRAME && p->protocol == UR_PROFILE_REDUNDANT) {
        width = ur_samples(&r->history, frame, mask, samples, 1);
        pads = samples;
    }
    if (p->seq == UINT32_MAX) {
        r->ended = 1u;
        r->ended_at = core_now(plat);
        return;
    }
    if (p->wire_v3) {
        uint8_t outv3[UV3_PACKET_MAX];
        int out_n = uv3_seal_fields(outv3, p->key, UV3_FLAG_S2C, r->match, (uint8_t)peer, type,
                                    ++p->seq, frame, mask, width, pads, NULL, 0);
        if (out_n > 0) plat->send_udp(plat->user, to, outv3, (size_t)out_n);
        return;
    }
    if (ur_seal(packet, p->key, 1u, r->match, (uint8_t)peer, type,
                ++p->seq, frame, mask, width, pads)) {
        plat->send_udp(plat->user, to, packet, UR_SIZE(packet));
    }
}

void ur_core_reset(UrRoomCore *r) {
    if (r) core_zero(r, sizeof(*r));
}

void ur_core_end(UrRoomCore *r, const UrRoomCorePlatform *plat) {
    if (!r || !r->used) return;
    r->ended = 1u;
    r->ended_at = core_now(plat);
    for (unsigned i = 0; i < 4u; i++) {
        if (r->peer[i].used && r->peer[i].bound) {
            core_send(r, plat, i, UR_END, 0u, 0u, NULL, &r->peer[i].addr);
        }
    }
}

static uint8_t core_bound_mask(const UrRoomCore *r) {
    uint8_t mask = 0u;
    for (unsigned i = 0; i < 4u; i++) {
        if (r->peer[i].used && r->peer[i].bound) mask |= r->peer[i].mask;
    }
    return mask;
}

static void core_send_roster(UrRoomCore *r, const UrRoomCorePlatform *plat,
                             unsigned peer, uint32_t nonce, uint8_t error) {
    const UrCorePeer *p = &r->peer[peer];
    uint8_t data[8] = {
        r->active,
        (uint8_t)(core_bound_mask(r) & ~r->active),
        r->phase,
        r->ready,
        (uint8_t)(r->epoch & 0xFFu),
        (uint8_t)(r->epoch >> 8),
        error,
        UR_IS_LIVE(r->config[18]) ? r->host
            : (p->protocol == UR_PROFILE_DROPIN ? r->replaced : 0u)
    };
    core_send(r, plat, peer, UR_ROSTER,
              p->protocol == UR_PROFILE_DROPIN ? r->join_base : nonce,
              0u, data, &p->addr);
}

static void core_live_roster(UrRoomCore *r, const UrRoomCorePlatform *plat, uint64_t now) {
    uint8_t bound = core_bound_mask(r);
    if (bound == r->active) return;
    if (r->epoch == 65535u) {
        r->ended = 1u;
        r->ended_at = now;
        for (unsigned j = 0; j < 4u; j++) {
            if (r->peer[j].used && r->peer[j].bound)
                core_send(r, plat, j, UR_END, 0u, 0u, NULL, &r->peer[j].addr);
        }
        return;
    }
    r->active = bound;
    r->epoch++;
    if (bound && !(bound & (1u << r->host))) {
        r->host = 0u;
        while (!(bound & (1u << r->host))) r->host++;
    }
    for (unsigned j = 0; j < 4u; j++) {
        if (r->peer[j].used && r->peer[j].bound) core_send_roster(r, plat, j, 0u, 0u);
    }
}

static void core_free_seat(UrRoomCore *r, unsigned j) {
    uint8_t mask = r->peer[j].mask;
    r->claimed &= (uint8_t)~mask;
    r->active &= (uint8_t)~mask;
    r->ready &= (uint8_t)~mask;
    core_zero(&r->peer[j], sizeof(r->peer[j]));
}

static void core_live_leave(UrRoomCore *r, const UrRoomCorePlatform *plat,
                            unsigned seat, uint64_t now) {
    r->claimed &= (uint8_t)~r->peer[seat].mask;
    core_zero(&r->peer[seat], sizeof(r->peer[seat]));
    core_live_roster(r, plat, now);
    if (!r->claimed) ur_core_end(r, plat);
}

static void core_lobby(UrRoomCore *r, const UrRoomCorePlatform *plat,
                       unsigned seat, const uint8_t *packet) {
    UrCorePeer *p = &r->peer[seat];
    uint8_t action = packet[24], error = 0u;
    uint16_t epoch = (uint16_t)packet[25] | (uint16_t)((uint16_t)packet[26] << 8);
    uint32_t nonce = ur_get32(packet + 18);
    if (action > 3u || packet[22] || !r->active) return;
    for (unsigned i = 27; i < 32; i++) if (packet[i]) return;
    if (action) {
        if (!nonce || nonce < p->lobby_nonce) {
            error = 1u;
        } else if (nonce == p->lobby_nonce) {
            error = p->lobby_error;
            if (action != p->lobby_action || epoch != p->lobby_epoch) error = 1u;
        } else {
            p->lobby_nonce = nonce;
            p->lobby_action = action;
            p->lobby_epoch = epoch;
            if ((epoch != r->epoch && p->protocol != UR_PROFILE_LIVE) || !(r->active & p->mask)) {
                error = 1u;
            } else if (p->protocol == UR_PROFILE_LIVE) {
                if (action != 1u) error = 1u;
                else r->phase = 1u;
            } else if (p->protocol == UR_PROFILE_READYSTART) {
                if (action != 2u || r->phase || r->claimed != r->active) {
                    error = 1u;
                } else {
                    r->ready |= p->mask;
                    if (r->ready == r->active) {
                        r->phase = 2u;
                        r->history.all = r->active;
                    }
                }
            } else if (action == 1u) {
                if (seat != 0u || r->phase || r->epoch == 65535u) {
                    error = 1u;
                } else {
                    r->active = core_bound_mask(r);
                    r->phase = 1u;
                    r->ready = 0u;
                    r->epoch++;
                }
            } else if (action == 2u) {
                if (r->phase != 1u) {
                    error = 1u;
                } else {
                    r->ready |= p->mask;
                    if (r->ready == r->active) { r->phase = 2u; r->ready = 0u; }
                }
            } else {
                if (r->phase != 2u) {
                    error = 1u;
                } else {
                    r->ready |= p->mask;
                    if (r->ready == r->active) {
                        r->phase = 0u;
                        r->ready = 0u;
                        r->active = core_bound_mask(r);
                    }
                }
            }
            p->lobby_error = error;
        }
    }
    core_send_roster(r, plat, seat, nonce, error);
}

void ur_core_tick(UrRoomCore *r, const UrRoomCorePlatform *plat) {
    if (!r || !r->used) return;
    uint64_t now = core_now(plat);
    if (r->ended) {
        if (now - r->ended_at > UR_CORE_ENDED_LINGER_US) core_zero(r, sizeof(*r));
        return;
    }
    if ((!UR_IS_LIVE(r->config[18]) && now - r->born > UR_CORE_LIFETIME_US) ||
        (!r->started && now - r->born > UR_CORE_UNSTARTED_MAX_US)) {
        ur_core_end(r, plat);
        return;
    }
    if (!r->started) {
        for (unsigned j = 0; j < 4u; j++) {
            if (r->peer[j].used && now - r->peer[j].last_seen > UR_CORE_WAIT_TIMEOUT_US) {
                core_free_seat(r, j);
            }
        }
        if (!r->claimed) ur_core_end(r, plat);
        return;
    }
    for (unsigned j = 0; j < 4u; j++) {
        if (r->peer[j].used && now - r->peer[j].last_seen > UR_CORE_WAIT_TIMEOUT_US) {
            if (r->peer[j].protocol == UR_PROFILE_LIVE) {
                core_live_leave(r, plat, j, now);
                continue;
            }
            if (r->peer[j].protocol >= UR_PROFILE_LOBBY && !(r->active & r->peer[j].mask)) {
                r->claimed &= (uint8_t)~r->peer[j].mask;
                core_zero(&r->peer[j], sizeof(r->peer[j]));
            } else {
                ur_core_end(r, plat);
                break;
            }
        }
    }
}

static uint8_t core_expected_profile(const uint8_t cfg[UR_CONFIG]) {
    if (UR_IS_LIVE(cfg[18]))       return UR_PROFILE_LIVE;
    if (UR_IS_READYSTART(cfg[18])) return UR_PROFILE_READYSTART;
    if (cfg[18] & UR_DROPIN)       return UR_PROFILE_DROPIN;
    if (cfg[18] & UR_LOBBY)        return UR_PROFILE_LOBBY;
    if (cfg[18] & UR_REDUNDANT)    return UR_PROFILE_REDUNDANT;
    return UR_PROFILE;
}

int ur_core_open(UrRoomCore *r, const UrRoomCorePlatform *plat,
                 const uint8_t request[UR_REQUEST],
                 const uint8_t advertise_ip[4], uint16_t advertise_port,
                 uint8_t reply[UR_TICKET]) {
    const uint8_t *cfg = request + 2;
    memset(reply, 0, UR_TICKET);
    memcpy(reply, "UNCT", 4);
    reply[4] = request[1];
    reply[5] = 1u; /* default generic error */
    memcpy(reply + 6, request + 21, 4);

    if (!r || !plat || !advertise_ip || !advertise_port) return -1;
    if (!(advertise_ip[0] | advertise_ip[1] | advertise_ip[2] | advertise_ip[3])) return -1;

    uint8_t width = (uint8_t)(cfg[18] & ~UR_WIDTH_FLAGS);
    if (request[0] != UR_OPEN ||
        request[1] < UR_PROFILE || request[1] > UR_PROFILE_LIVE ||
        !cfg[16] || cfg[16] > 4u || cfg[17] < 2u || cfg[17] > 4u || cfg[16] > cfg[17] ||
        width < 1u || width > ((cfg[18] & UR_REDUNDANT) ? 2u : 4u) ||
        request[1] != core_expected_profile(cfg)) {
        return -1;
    }
    if (UR_IS_READYSTART(cfg[18])) {
        if (cfg[16] != 1u || cfg[17] != 4u || (cfg[18] & UR_WIDTH_FLAGS) != UR_READYSTART) return -1;
    } else if (cfg[18] & UR_LOBBY) {
        if (cfg[16] != 1u || cfg[17] != 4u || (cfg[18] != (UR_LOBBY | 1u) && !UR_IS_LIVE(cfg[18]))) return -1;
    } else if ((cfg[18] & UR_DROPIN) && !UR_DROPIN_CONFIG(cfg)) {
        return -1;
    }

    uint64_t now = core_now(plat);
    ur_core_tick(r, plat);

    if (!r->used) {
        core_zero(r, sizeof(*r));
        if (!core_rand(plat, r->match, 8) || !core_rand(plat, r->seed, 4)) {
            core_zero(r, sizeof(*r));
            return -1;
        }
        r->used = 1u;
        r->born = now;
        memcpy(r->config, cfg, UR_CONFIG);
        (void)ur_history_init(&r->history, (uint8_t)((1u << cfg[17]) - 1u), 0u, width);
    } else {
        if (r->ended || memcmp(r->config, cfg, UR_CONFIG) != 0) {
            reply[5] = 4u; /* busy / config mismatch */
            return -1;
        }
        if (r->started && request[1] < UR_PROFILE_LOBBY) {
            reply[5] = 4u;
            return -1;
        }
        if (core_popcount4(r->claimed) + cfg[16] > cfg[17]) {
            reply[5] = 4u; /* room full */
            return -1;
        }
    }

    int pi = -1;
    for (unsigned i = 0; i < 4u; i++) {
        if (!r->peer[i].used) { pi = (int)i; break; }
    }
    if (pi < 0) { reply[5] = 4u; return -1; }

    uint8_t new_key[32];
    if (!core_rand(plat, new_key, sizeof(new_key))) return -1;

    uint8_t mask = 0u;
    for (unsigned i = 0, j = 0; i < cfg[17] && j < cfg[16]; i++) {
        if (!(r->claimed & (1u << i))) { mask |= (uint8_t)(1u << i); j++; }
    }

    UrCorePeer *peer = &r->peer[pi];
    core_zero(peer, sizeof(*peer));
    memcpy(peer->key, new_key, sizeof(new_key));
    core_zero(new_key, sizeof(new_key));
    peer->used = 1u;
    peer->mask = mask;
    peer->protocol = request[1];
    peer->last_seen = peer->bucket_time = now;
    peer->tokens = 32u;
    memcpy(peer->nonce, request + 21, 4);
    r->claimed |= mask;

    reply[5] = 0u;
    memcpy(reply + 10, r->match, 8);
    memcpy(reply + 18, r->seed, 4);
    reply[22] = (uint8_t)pi;
    reply[23] = peer->mask;
    reply[24] = (peer->protocol == UR_PROFILE_DROPIN) ? (uint8_t)((1u << r->config[17]) - 1u)
              : (peer->protocol == UR_PROFILE_READYSTART ? 15u : r->history.all);
    reply[25] = r->history.width;
    memcpy(reply + 26, advertise_ip, 4);
    reply[30] = (uint8_t)(advertise_port & 0xFFu);
    reply[31] = (uint8_t)(advertise_port >> 8);
    memcpy(reply + 32, peer->key, 32);
    uint32_t lease = UR_IS_LIVE(cfg[18]) ? 3600u
                   : (uint32_t)((UR_CORE_LIFETIME_US - (now - r->born)) / 1000000ULL);
    ur_put32(reply + 64, lease ? lease : 1u);
    return 0;
}

static void core_voice_fanout(UrRoomCore *r, const UrRoomCorePlatform *plat,
                              unsigned source, const uint8_t *vrec, uint8_t vlen,
                              uint8_t skip_routes, uint64_t now) {
    UrCorePeer *p = &r->peer[source];
    if (!plat || !plat->send_udp || !r->started || r->ended ||
        !vrec || vlen < UV3_VOICE_HDR_SIZE || vlen > UV3_VOICE_MAX_REC) return;
    uint64_t period = 8000u;
    if (p->voice_at > now && p->voice_at - now > 7u * period) return;
    p->voice_at = (p->voice_at > now ? p->voice_at : now) + period;
    uint8_t stamped[UV3_VOICE_MAX_REC];
    memcpy(stamped, vrec, vlen);
    stamped[0] = (uint8_t)source;
    for (unsigned j = 0; j < 4u; j++) {
        if (j == source || (skip_routes & (1u << j))) continue;
        UrCorePeer *to = &r->peer[j];
        if (!to->used || !to->bound || !to->wire_v3) continue;
        if ((p->protocol == UR_PROFILE_LOBBY || p->protocol == UR_PROFILE_DROPIN) &&
            !(r->active & to->mask)) continue;
        if (to->voice_seq == UINT32_MAX) continue;
        uint8_t out[UV3_PACKET_MAX];
        int out_n = uv3_seal_voice_only(out, to->key, UV3_FLAG_S2C, r->match, (uint8_t)j,
                                        ++to->voice_seq, stamped, vlen);
        if (out_n > 0) plat->send_udp(plat->user, &to->addr, out, (size_t)out_n);
    }
}

static void core_handle_oob(UrRoomCore *r, const UrRoomCorePlatform *plat,
                            unsigned source, const uint8_t *packet, size_t n, uint64_t now, int verified) {
    UrCorePeer *p = &r->peer[source];
    uint8_t target = packet[22], type = packet[4];
    if (!r->started || r->ended || (type != UR_OOB && type != UR_OOB_ACK) ||
        (packet[23] & 63u) != r->history.width || !target || target > 8u ||
        (target & (target - 1u)) || (target & (1u << source)) ||
        !ur_get32(packet + 18) ||
        (!verified && !ur_open(packet, n, p->key, 6u, r->match, &p->oob_replay))) {
        return;
    }
    if ((p->protocol == UR_PROFILE_LOBBY || p->protocol == UR_PROFILE_DROPIN) &&
        !(r->active & p->mask)) {
        return;
    }
    for (unsigned i = 0; i < 4u; i++) {
        if (target != (1u << i) || !r->peer[i].used || !r->peer[i].bound) continue;
        if ((p->protocol == UR_PROFILE_LOBBY || p->protocol == UR_PROFILE_DROPIN) &&
            !(r->active & r->peer[i].mask)) {
            return;
        }
        UrCorePeer *to = &r->peer[i];
        uint8_t seats = (type == UR_OOB) ? to->mask : p->mask;
        if (!packet[28] || (packet[28] & ~seats)) return;
        if (!core_oob_rate_take(&p->oob_at, now)) return;
        if (to->oob_seq == UINT32_MAX) { ur_core_end(r, plat); return; }
        p->last_seen = now;
        if (plat->send_udp && to->wire_v3) {
            uint8_t outv3[UV3_PACKET_MAX];
            int out_n = uv3_seal_fields(outv3, to->key, UV3_FLAG_S2C | UV3_FLAG_OOB, r->match, (uint8_t)i,
                                        (type == UR_OOB) ? UR_OOB_FROM : UR_OOB_ACK_FROM,
                                        ++to->oob_seq, ur_get32(packet + 18),
                                        (uint8_t)((source << 4) | p->mask), packet[23], packet + 24, NULL, 0);
            if (out_n > 0) plat->send_udp(plat->user, &to->addr, outv3, (size_t)out_n);
            return;
        }
        uint8_t out[UR_PACKET_MAX];
        if (plat->send_udp &&
            ur_seal(out, to->key, 7u, r->match, (uint8_t)i,
                    (type == UR_OOB) ? UR_OOB_FROM : UR_OOB_ACK_FROM,
                    ++to->oob_seq, ur_get32(packet + 18),
                    (uint8_t)((source << 4) | p->mask), packet[23], packet + 24)) {
            plat->send_udp(plat->user, &to->addr, out, UR_SIZE(out));
        }
        return;
    }
}

int ur_core_receive(UrRoomCore *r, const UrRoomCorePlatform *plat,
                    const uint8_t *packet, size_t len,
                    const ur_core_addr_t *src) {
    uint8_t view[UR_PACKET_MAX];
    if (!r || !plat || !packet || !src) return 0;
    int is_v3 = uv3_is_packet(packet, len);
    if (!is_v3) {
        if (len < 4u || memcmp(packet, "UNR2", 4) != 0) return 0;
        if (len < UR_PACKET || len > UR_PACKET_MAX || packet[5] >= 4u) return 1;
    }

    uint64_t now = core_now(plat);
    ur_core_tick(r, plat);
    if (!r->used) return 1;
    if (is_v3) {
        if (memcmp(r->match, packet + 2, 4) != 0) return 1;
    } else {
        if (memcmp(r->match, packet + 6, 8) != 0) return 1;
    }

    unsigned seat = is_v3 ? uv3_peer(packet[0]) : packet[5];
    UrCorePeer *p = &r->peer[seat];
    if (!p->used) return 1;

    uint32_t old_high = p->replay.high;
    if (is_v3) {
        uint8_t flags = (uint8_t)(packet[0] & 0x0Fu);
        if (flags & (UV3_FLAG_S2C | UV3_FLAG_DIRECT)) return 1;
        UrV3Decoded dec;
        if (flags & UV3_FLAG_VOICE_ONLY) {
            if (!p->bound || !core_same_addr(src, &p->addr)) return 1;
            if (!uv3_open(packet, len, p->key, UV3_FLAG_VOICE_ONLY, r->match, r->history.width, &p->voice_replay, &dec)) return 1;
            p->wire_v3 = 1u;
            p->last_seen = now;
            if (dec.has_voice) core_voice_fanout(r, plat, seat, dec.voice, dec.voice_len, 0u, now);
            return 1;
        }
        if (flags & UV3_FLAG_OOB) {
            if (!p->bound || !core_same_addr(src, &p->addr)) return 1;
            if (!uv3_open(packet, len, p->key, UV3_FLAG_OOB, r->match, r->history.width, &p->oob_replay, &dec)) return 1;
            p->wire_v3 = 1u;
            size_t vlen = uv3_to_legacy_view(&dec, r->match, view);
            if (vlen) core_handle_oob(r, plat, seat, view, vlen, now, 1);
            return 1;
        }
        uint8_t rec0 = packet[UV3_HEADER_SIZE];
        if (rec0 != UV3_REC_HELLO && rec0 != UV3_REC_CONFIRM &&
            (!p->bound || !core_same_addr(src, &p->addr))) return 1;
        if (rec0 == UV3_REC_CONFIRM && (!p->challenge_until || !core_same_addr(src, &p->candidate))) return 1;
        if (!uv3_open(packet, len, p->key, 0u, r->match, r->history.width, &p->replay, &dec)) return 1;
        p->wire_v3 = 1u;
        if (dec.has_voice && p->bound && core_same_addr(src, &p->addr)) {
            uint8_t skip = (dec.type == UR_INPUT_DIRECT) ? (uint8_t)(dec.mask >> 4) : 0u;
            core_voice_fanout(r, plat, seat, dec.voice, dec.voice_len, skip, now);
        }
        size_t vlen = uv3_to_legacy_view(&dec, r->match, view);
        if (!vlen) return 1;
        packet = view;
        len = vlen;
    } else {
        if (packet[4] != UR_HELLO && packet[4] != UR_CONFIRM &&
            (!p->bound || !core_same_addr(src, &p->addr))) {
            return 1;
        }
        if (UR_IS_OOB(packet[4])) {
            core_handle_oob(r, plat, seat, packet, len, now, 0);
            return 1;
        }
        if (packet[4] == UR_CONFIRM && (!p->challenge_until || !core_same_addr(src, &p->candidate))) {
            return 1;
        }
        int allow_wide = (p->protocol == UR_PROFILE_REDUNDANT) ||
                         ((p->protocol == UR_PROFILE || p->protocol == UR_PROFILE_READYSTART ||
                           p->protocol == UR_PROFILE_DROPIN) &&
                          UR_IS_INPUT(packet[4]) && r->history.width > 2u && !(packet[23] >> 6));
        if ((len > UR_PACKET && !allow_wide) ||
            !ur_open(packet, len, p->key, 0u, r->match, &p->replay)) {
            return 1;
        }
    }
    uint32_t frame = ur_get32(packet + 18);

    uint64_t add = (now - p->bucket_time) / 4000u;
    if (add) {
        uint64_t nt = add + p->tokens;
        p->tokens = (unsigned)(nt > 32u ? 32u : nt);
        p->bucket_time = now;
    }
    if (!p->tokens) return 1;
    p->tokens--;

    if ((packet[23] & 63u) != r->history.width) return 1;
    if (r->ended) {
        if (p->bound && core_same_addr(src, &p->addr))
            core_send(r, plat, seat, UR_END, 0u, 0u, NULL, src);
        return 1;
    }

    if (packet[4] == UR_HELLO) {
        if (ur_get32(packet + 14) <= old_high || packet[22] || frame) return 1;
        if (!core_rand(plat, p->challenge, 8)) return 1;
        p->candidate = *src;
        p->challenge_until = now + UR_CORE_CHALLENGE_US;
        p->last_seen = now;
        core_send(r, plat, seat, UR_CHALLENGE, 0u, 0u, p->challenge, src);
        return 1;
    }
    if (packet[4] == UR_CONFIRM) {
        if (!p->challenge_until || now > p->challenge_until ||
            !core_same_addr(src, &p->candidate) || packet[22] || frame ||
            !core_ct_eq(packet + 24, p->challenge, 8)) {
            return 1;
        }
        if (!p->bound || !core_same_addr(src, &p->addr)) p->generation++;
        p->addr = *src;
        p->bound = 1u;
        p->last_seen = now;
        core_send(r, plat, seat, UR_BOUND, 0u, 0u, NULL, src);
    } else if (!p->bound || !core_same_addr(src, &p->addr)) {
        return 1;
    }
    p->last_seen = now;

    if (p->protocol == UR_PROFILE_LIVE) {
        r->started = 1u;
        core_live_roster(r, plat, now);
        if (packet[4] == UR_CONFIRM || packet[4] == UR_PING) {
            core_send(r, plat, seat, UR_READY, 0u, 0u, NULL, src);
            core_send_roster(r, plat, seat, 0u, 0u);
            return 1;
        }
        if (packet[4] == UR_LOBBY_REQUEST) {
            core_lobby(r, plat, seat, packet);
            for (unsigned j = 0; j < 4u; j++) {
                if (r->peer[j].used && r->peer[j].bound) core_send_roster(r, plat, j, 0u, 0u);
            }
            return 1;
        }
        if (packet[4] == UR_LEAVE && !packet[22] && !frame) {
            core_live_leave(r, plat, seat, now);
            return 1;
        }
        if (packet[4] == UR_INPUT && r->phase && packet[22] == p->mask && frame &&
            packet[26] < 16u && !packet[31] &&
            ((uint16_t)packet[24] | (uint16_t)((uint16_t)packet[25] << 8)) == r->epoch) {
            for (unsigned j = 0; j < 4u; j++) {
                if (j != seat && r->peer[j].used && r->peer[j].bound) {
                    core_send(r, plat, j, UR_FRAME, frame, p->mask, packet + 24, &r->peer[j].addr);
                }
            }
        }
        core_send_roster(r, plat, seat, 0u, 0u);
        return 1;
    }

    if (p->protocol == UR_PROFILE_READYSTART) {
        uint8_t bound = core_bound_mask(r);
        if (!r->phase && bound != r->active) {
            if (r->epoch == 65535u) { ur_core_end(r, plat); return 1; }
            r->active = bound;
            r->ready = 0u;
            r->epoch++;
            r->history.all = bound;
        }
        r->started = 1u;
        if (packet[4] == UR_CONFIRM || packet[4] == UR_PING) {
            core_send(r, plat, seat, UR_READY, 0u, 0u, NULL, src);
            core_send_roster(r, plat, seat, 0u, 0u);
            return 1;
        }
        if (packet[4] == UR_LOBBY_REQUEST) { core_lobby(r, plat, seat, packet); return 1; }
        if (r->phase != 2u && packet[4] != UR_LEAVE) return 1;
    }

    if (p->protocol == UR_PROFILE_DROPIN) {
        if (!r->started && (core_bound_mask(r) & 1u)) {
            r->started = 1u;
            r->active = 1u;
            r->history.all = 1u;
        }
        if (packet[4] == UR_CONFIRM || packet[4] == UR_PING) {
            core_send(r, plat, seat, UR_READY, 0u, 0u, NULL, src);
            core_send_roster(r, plat, seat, 0u, 0u);
            return 1;
        }
        if (packet[4] == UR_ADMIT) {
            uint8_t bound = core_bound_mask(r);
            if ((!r->phase || (r->config[17] == 4u && r->phase == 2u)) &&
                p->mask == 1u && (bound & ~r->active) && !packet[22] &&
                frame > r->join_base && frame >= r->history.floor &&
                frame - r->history.floor >= 64u && frame - r->history.floor <= 128u) {
                if (r->epoch == 65535u) { ur_core_end(r, plat); return 1; }
                r->join_base = frame;
                r->active = bound;
                r->phase = 1u;
                r->ready = 0u;
                r->epoch++;
                r->replaced = r->next_replaced;
                r->next_replaced = 0u;
                (void)ur_history_init(&r->history, bound, 0u, r->config[18] & ~UR_WIDTH_FLAGS);
                r->history.floor = frame;
                for (unsigned j = 0; j < 4u; j++) {
                    if (r->peer[j].used) r->peer[j].released = frame;
                }
            }
            if (r->phase && frame == r->join_base && packet[22] == p->mask && (r->active & p->mask)) {
                r->ready |= p->mask;
                if (r->ready == r->active) r->phase = 2u;
            }
            for (unsigned j = 0; j < 4u; j++) {
                if (r->peer[j].used && r->peer[j].bound) core_send_roster(r, plat, j, 0u, 0u);
            }
            return 1;
        }
        if (!(r->active & p->mask) || (r->phase == 1u && packet[4] != UR_LEAVE)) return 1;
    }

    if (p->protocol == UR_PROFILE_LOBBY) {
        if (!r->phase) r->active = core_bound_mask(r);
        if (!(r->active & 1u)) return 1;
        r->started = 1u;
        if (packet[4] == UR_CONFIRM || packet[4] == UR_PING) {
            core_send(r, plat, seat, UR_READY, 0u, 0u, NULL, src);
            core_send_roster(r, plat, seat, 0u, 0u);
            return 1;
        }
        if (packet[4] == UR_LOBBY_REQUEST) { core_lobby(r, plat, seat, packet); return 1; }
        if (packet[4] != UR_LEAVE) return 1;
    }

    if (!r->started && r->claimed == r->history.all) {
        int all_bound = 1;
        for (unsigned j = 0; j < 4u; j++) {
            if (r->peer[j].used && !r->peer[j].bound) all_bound = 0;
        }
        if (all_bound) {
            r->started = 1u;
            for (unsigned j = 0; j < 4u; j++) {
                if (r->peer[j].used) core_send(r, plat, j, UR_READY, 0u, 0u, NULL, &r->peer[j].addr);
            }
        }
    }

    if (packet[4] == UR_PING) {
        core_send(r, plat, seat, r->started ? UR_READY : UR_BOUND, 0u, 0u, NULL, src);
        return 1;
    }
    if (packet[4] == UR_LEAVE && !packet[22] && !frame) {
        ur_core_end(r, plat);
        return 1;
    }
    if (packet[4] == UR_CONFIRM || !r->started) return 1;

    uint8_t error[8] = { 1u };
    if (packet[4] == UR_PACE || packet[4] == UR_PACE_REPLY) {
        uint8_t target = packet[22];
        if (!target || target > 8u || (target & (target - 1u)) || (target & (1u << seat)) ||
            frame >= 0xffffffc0UL || !ur_get32(packet + 24) ||
            (packet[4] == UR_PACE && ur_get32(packet + 28))) {
            return 1;
        }
        for (unsigned j = 0; j < 4u; j++) {
            if (target == (1u << j) && r->peer[j].used && r->peer[j].bound) {
                core_send(r, plat, j,
                          (packet[4] == UR_PACE) ? UR_PACE_FROM : UR_PACE_REPLY_FROM,
                          frame, (uint8_t)((seat << 4) | p->mask), packet + 24, &r->peer[j].addr);
            }
        }
    } else if (packet[4] == UR_INPUT || packet[4] == UR_INPUT_DIRECT) {
        uint8_t routes = (packet[4] == UR_INPUT_DIRECT) ? (uint8_t)(packet[22] >> 4) : 0u;
        if ((packet[22] & 15u) != p->mask || (packet[4] == UR_INPUT && packet[22] != p->mask)) return 1;
        if (frame < r->history.floor) return 1;
        if (frame - r->history.floor >= UR_WINDOW) goto failed;
        if (!ur_merge_packet(&r->history, packet)) { error[0] = 2u; goto failed; }
        UrFrame *f = ur_frame(&r->history, frame, 0);
        for (unsigned j = 0; j < 4u; j++) {
            if (r->peer[j].used && r->peer[j].bound &&
                (p->protocol != UR_PROFILE_DROPIN || (r->active & r->peer[j].mask)) &&
                (j == seat || !(routes & (1u << j)))) {
                core_send(r, plat, j, UR_FRAME, frame,
                          (p->protocol == UR_PROFILE_REDUNDANT) ? p->mask : f->mask,
                          f->pads, &r->peer[j].addr);
            }
        }
    } else if (packet[4] == UR_FETCH && !packet[22]) {
        UrFrame *f = ur_frame(&r->history, frame, 1);
        if (!f) goto failed;
        core_send(r, plat, seat, UR_FRAME, frame, f->mask, f->pads, src);
    } else if (packet[4] == UR_RELEASE && !packet[22]) {
        if (frame < p->released) {
            core_send(r, plat, seat, UR_RELEASED, p->released, 0u, NULL, src);
            return 1;
        }
        if (frame - r->history.floor > UR_WINDOW) goto failed;
        for (uint32_t f = p->released; f < frame; f++) {
            UrFrame *v = ur_frame(&r->history, f, 0);
            if (!v || v->mask != r->history.all) goto failed;
        }
        p->released = frame;
        uint32_t floor = frame;
        for (unsigned j = 0; j < 4u; j++) {
            if (r->peer[j].used &&
                (p->protocol != UR_PROFILE_DROPIN || (r->peer[j].bound && (r->active & r->peer[j].mask))) &&
                r->peer[j].released < floor) {
                floor = r->peer[j].released;
            }
        }
        if (!ur_release(&r->history, floor)) goto failed;
        core_send(r, plat, seat, UR_RELEASED, frame, 0u, NULL, src);
    }
    return 1;
failed:
    core_send(r, plat, seat, UR_ERROR, frame, 0u, error, src);
    return 1;
}

static uint32_t core_fnv1a32(const uint8_t *data, size_t len, uint32_t seed) {
    uint32_t h = seed;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static char core_hex(uint8_t v) {
    v &= 0x0Fu;
    return (v < 10u) ? (char)('0' + v) : (char)('A' + (v - 10u));
}

void ur_core_derive_ssid(const uint8_t cfg[UR_CONFIG], uint8_t slot, char out[16]) {
    uint32_t h = core_fnv1a32(cfg, UR_CONFIG, 2166136261u);
    if (slot > UNROOM_MAX_SLOT) slot = 0u;
    out[0] = 'U'; out[1] = 'Z'; out[2] = 'N'; out[3] = '-';
    for (unsigned i = 0; i < 8u; i++) {
        out[4u + i] = core_hex((uint8_t)(h >> ((7u - i) * 4u)));
    }
    out[12] = '-';
    out[13] = (char)('0' + slot);
    out[14] = '\0';
    out[15] = '\0';
}

void ur_core_derive_psk(const uint8_t cfg[UR_CONFIG], uint8_t slot, char out[17]) {
    static const uint8_t tag[6] = { 'U', 'N', 'R', 'M', 'P', '2' };
    if (slot > UNROOM_MAX_SLOT) slot = 0u;
    uint32_t h1 = core_fnv1a32(tag, sizeof(tag), 2166136261u);
    h1 = core_fnv1a32(cfg, UR_CONFIG, h1);
    h1 = core_fnv1a32(&slot, 1u, h1);
    uint32_t h2 = core_fnv1a32(cfg, UR_CONFIG, 0x811C9DC5u ^ h1);
    h2 = core_fnv1a32(tag, sizeof(tag), h2 ^ 0x5A5AA5A5u);
    for (unsigned i = 0; i < 8u; i++) {
        out[i]      = core_hex((uint8_t)(h1 >> ((7u - i) * 4u)));
        out[8u + i] = core_hex((uint8_t)(h2 >> ((7u - i) * 4u)));
    }
    out[16] = '\0';
}

size_t ur_core_format_scan_line(uint8_t slot, int8_t rssi, char out[24]) {
    size_t pos = 0;
    static const char pfx[] = "+UNROOM:";
    for (size_t i = 0; i < sizeof(pfx) - 1u; i++) out[pos++] = pfx[i];
    if (slot > UNROOM_MAX_SLOT) slot = 0u;
    out[pos++] = (char)('0' + slot);
    out[pos++] = ',';
    int v = (int)rssi;
    if (v < 0) { out[pos++] = '-'; v = -v; }
    if (v >= 100) out[pos++] = (char)('0' + (v / 100) % 10);
    if (v >= 10)  out[pos++] = (char)('0' + (v / 10) % 10);
    out[pos++] = (char)('0' + (v % 10));
    out[pos++] = '\r';
    out[pos++] = '\n';
    out[pos] = '\0';
    return pos;
}
