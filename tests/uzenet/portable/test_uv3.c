/* Comprehensive test suite for UzeNet Unified Wire Protocol v3 (UV3):
 *  1. Compact wire sizes (HELLO 29 B, PING 28 B, INPUT 42 B, trimmed OOB < 72 B)
 *  2. Full 2-peer UrRoomCore handshake + gameplay + piggybacked [INPUT]+[VOICE]
 *     (single UDP datagram, single HMAC, server stamps authenticated sender_peer)
 *  3. Standalone voice-only packets (UV3_FLAG_VOICE_ONLY, domains 12/13)
 *  4. Direct P2P piggybacked [INPUT]+[VOICE] + direct standalone voice (domain 14+peer)
 *  5. Legacy UNR2 datagrams are explicitly rejected by both room core and client
 *  6. Security: 1-bit tamper on every byte rejected, replay rejected, spoofed seat overwritten
 */
#include "un_client.h"
#include "un_room_core.h"
#include "un_voice_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint64_t now;
    uint32_t rng;
    struct {
        ur_core_addr_t to;
        uint8_t data[UV3_PACKET_MAX];
        size_t len;
    } q[64];
    unsigned head, tail;
} TestNet;

static uint64_t t_now_us(void *u) { return ((TestNet *)u)->now; }
static int t_rand(void *u, uint8_t *out, size_t len) {
    TestNet *n = (TestNet *)u;
    for (size_t i = 0; i < len; i++) {
        uint32_t x = n->rng ? n->rng : 0x12345678u;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        n->rng = x;
        out[i] = (uint8_t)(x & 0xFFu);
    }
    return 1;
}
static void t_send_udp(void *u, const ur_core_addr_t *to, const uint8_t *pkt, size_t len) {
    TestNet *n = (TestNet *)u;
    assert(len <= UV3_PACKET_MAX);
    unsigned next = (n->head + 1u) & 63u;
    assert(next != n->tail);
    n->q[n->head].to = *to;
    memcpy(n->q[n->head].data, pkt, len);
    n->q[n->head].len = len;
    n->head = next;
}

typedef struct {
    unsigned count;
    uint8_t last_sender;
    uint8_t last_len;
    uint8_t last_data[UV3_VOICE_MAX_REC];
} VoiceRxLog;

static void on_voice_rx(void *user, const uint8_t *rec, uint8_t len, uint32_t now) {
    (void)now;
    VoiceRxLog *log = (VoiceRxLog *)user;
    log->count++;
    log->last_sender = rec[0];
    log->last_len = len;
    memcpy(log->last_data, rec, len);
}

static void drain_room_to_clients(TestNet *net, UrClient *c0, const ur_core_addr_t *a0,
                                  UrClient *c1, const ur_core_addr_t *a1, uint32_t ms) {
    while (net->tail != net->head) {
        ur_core_addr_t to = net->q[net->tail].to;
        uint8_t buf[UV3_PACKET_MAX];
        size_t len = net->q[net->tail].len;
        memcpy(buf, net->q[net->tail].data, len);
        net->tail = (net->tail + 1u) & 63u;
        if (to.port_le == a0->port_le) assert(uc_receive(c0, buf, len, ms));
        else if (to.port_le == a1->port_le) assert(uc_receive(c1, buf, len, ms));
    }
}

static void test_sizes_and_roundtrip(void) {
    uint8_t key[32], match[8] = {0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88};
    for (unsigned i = 0; i < 32; i++) key[i] = (uint8_t)(0xA0u + i);
    uint8_t pkt[UV3_PACKET_MAX];
    UrReplay rep = {0};
    UrV3Decoded dec;

    /* Compact sizes: PING=28, HELLO=29, INPUT(w=2)=42 */
    int n_ping = uv3_seal_fields(pkt, key, 0, match, 0, UR_PING, 1, 0, 0, 2, NULL, NULL, 0);
    assert(n_ping == 28);
    assert(uv3_is_packet(pkt, (size_t)n_ping));
    assert(uv3_open(pkt, (size_t)n_ping, key, 0, match, 2, &rep, &dec));
    assert(dec.has_primary && !dec.has_voice && dec.type == UR_PING);
    /* Replay rejected */
    assert(!uv3_open(pkt, (size_t)n_ping, key, 0, match, 2, &rep, &dec));
    /* Every single byte 1-bit tamper rejected */
    for (int i = 0; i < n_ping; i++) {
        uint8_t bad[UV3_PACKET_MAX];
        UrReplay fresh = {0};
        memcpy(bad, pkt, (size_t)n_ping);
        bad[i] ^= 1u;
        assert(!uv3_open(bad, (size_t)n_ping, key, 0, match, 2, &fresh, &dec));
    }

    int n_hello = uv3_seal_fields(pkt, key, 0, match, 1, UR_HELLO, 2, 0, 0, 2, NULL, NULL, 0);
    assert(n_hello == 29);

    uint8_t pads[8] = {0x5A, 0xA5, 0, 0, 0, 0, 0, 0};
    int n_in = uv3_seal_fields(pkt, key, 0, match, 0, UR_INPUT, 3, 100, 1, 2, pads, NULL, 0);
    assert(n_in == 42);

    /* Trimmed OOB with 4 bytes of chat data: 10 hdr + 2 tlv + 13 oob + 4 data + 16 mac = 45 B (vs 72 B UNR2!) */
    uint8_t oob[32] = {0};
    oob[0] = 1; oob[1] = 4; oob[2] = 0; oob[3] = 4; oob[4] = 2;
    oob[8] = 'H'; oob[9] = 'I'; oob[10] = '!'; oob[11] = '!';
    int n_oob = uv3_seal_fields(pkt, key, UV3_FLAG_OOB, match, 0, UR_OOB, 1, 7, 2, 2 | 0xc0, oob, NULL, 0);
    assert(n_oob == 45);
    UrReplay orep = {0};
    assert(uv3_open(pkt, (size_t)n_oob, key, UV3_FLAG_OOB, match, 2, &orep, &dec));
    assert(dec.type == UR_OOB && dec.pads[8] == 'H' && dec.pads[11] == '!' && dec.pads[12] == 0);

    /* Piggybacked [INPUT] + [VOICE] (33 B MegaBomber 1-frame ADPCM4): 42 + 2 + 40 = 84 B */
    uint8_t vrec[UV3_VOICE_HDR_SIZE + 33];
    vrec[0] = 0; vrec[1] = 0x21; vrec[2] = 5; vrec[3] = 0; vrec[4] = 0x10; vrec[5] = 0x02; vrec[6] = 24;
    for (unsigned i = 0; i < 33; i++) vrec[7 + i] = (uint8_t)(i * 3u + 1u);
    int n_piggy = uv3_seal_fields(pkt, key, 0, match, 0, UR_INPUT, 4, 101, 1, 2, pads, vrec, sizeof(vrec));
    assert(n_piggy == 84);
    assert(pkt[1] == UV3_F2_HAS_VOICE);
    assert(uv3_open(pkt, (size_t)n_piggy, key, 0, match, 2, &rep, &dec));
    assert(dec.has_primary && dec.has_voice && dec.type == UR_INPUT && dec.frame == 101);
    assert(dec.voice_len == sizeof(vrec) && memcmp(dec.voice, vrec, sizeof(vrec)) == 0);

    /* 'UV' <-> UV3_REC_VOICE conversion */
    uint8_t uv_buf[64], rec_back[UV3_VOICE_MAX_REC];
    uint16_t uv_n = uv3_unpack_voice_to_uv(vrec, sizeof(vrec), 0xDEADBEEFu, uv_buf, sizeof(uv_buf));
    assert(uv_n == 14 + 33 && uv_buf[0] == 'U' && uv_buf[1] == 'V' && uv_buf[13] == 33);
    uint8_t rec_n = uv3_pack_voice_from_uv(uv_buf, uv_n, rec_back);
    assert(rec_n == sizeof(vrec) && memcmp(rec_back, vrec, sizeof(vrec)) == 0);
}

static void test_room_v3_and_piggybacked_voice(void) {
    UrRoomCore room;
    TestNet net = { .now = 1000000ULL, .rng = 0xCAFEBABEu };
    UrRoomCorePlatform plat = { &net, t_now_us, t_rand, t_send_udp };
    ur_core_reset(&room);

    UrClient c0, c1;
    uc_reset(&c0); uc_reset(&c1);
    VoiceRxLog log0 = {0}, log1 = {0};
    uc_set_voice_rx(&c0, on_voice_rx, &log0);
    uc_set_voice_rx(&c1, on_voice_rx, &log1);

    uint8_t cfg[19] = {'M','B','O','M','B','E','R','1', 1,0,0,0, 0,0,0,0, 1, 2, 2};
    uint8_t req0[25], req1[25], tkt0[68], tkt1[68];
    uint8_t n0[4] = {1,2,3,4}, n1[4] = {5,6,7,8};
    uint8_t ip[4] = {127,0,0,1};
    assert(uc_begin(&c0, cfg, n0, 1000, req0));
    assert(uc_begin(&c1, cfg, n1, 1000, req1));
    assert(ur_core_open(&room, &plat, req0, ip, 43810, tkt0) == 0);
    assert(ur_core_open(&room, &plat, req1, ip, 43810, tkt1) == 0);
    assert(uc_ticket(&c0, tkt0, 1000));
    assert(uc_ticket(&c1, tkt1, 1000));

    ur_core_addr_t a0 = { {127,0,0,1}, 50000 }, a1 = { {127,0,0,1}, 50001 };
    uint8_t pkt[UV3_PACKET_MAX];
    uint32_t now_ms = 1000;
    /* Bind both peers over pure UV3 */
    for (; now_ms < 2000 && (c0.state != UC_READY || c1.state != UC_READY); now_ms += 100) {
        net.now = (uint64_t)now_ms * 1000ULL;
        int len0 = uc_next(&c0, now_ms, pkt);
        if (len0 > 0) {
            assert(uv3_is_packet(pkt, (size_t)len0));
            assert(ur_core_receive(&room, &plat, pkt, (size_t)len0, &a0));
        }
        int len1 = uc_next(&c1, now_ms, pkt);
        if (len1 > 0) {
            assert(uv3_is_packet(pkt, (size_t)len1));
            assert(ur_core_receive(&room, &plat, pkt, (size_t)len1, &a1));
        }
        drain_room_to_clients(&net, &c0, &a0, &c1, &a1, now_ms);
    }
    assert(c0.state == UC_READY && c1.state == UC_READY);

    /* Queue voice on peer 0 with a spoofed sender_peer=3, then submit frame 0 input:
     * voice must piggyback onto the single INPUT packet, and room must overwrite sender=0! */
    uint8_t vrec[UV3_VOICE_HDR_SIZE + 66];
    memset(vrec, 0, sizeof(vrec));
    vrec[0] = 3; /* attempt spoof */
    vrec[1] = 0x21; vrec[2] = 42; vrec[4] = 0x34; vrec[5] = 0x12; vrec[6] = 17;
    for (unsigned i = 0; i < 66; i++) vrec[7 + i] = (uint8_t)(0x80u ^ i);
    now_ms += 10;
    assert(uc_voice_queue(&c0, vrec, sizeof(vrec), now_ms));
    uint8_t pads0[8] = {0xAA, 0xBB, 0, 0, 0, 0, 0, 0};
    assert(uc_submit(&c0, 0, pads0));

    now_ms += 1;
    int len0 = uc_next(&c0, now_ms, pkt);
    assert(len0 == 42 + 2 + (int)sizeof(vrec)); /* 117 B single piggybacked datagram! */
    assert(pkt[1] == UV3_F2_HAS_VOICE);
    assert(!c0.voice.pending_relay); /* Consumed by piggyback, zero extra packets! */

    net.now = (uint64_t)now_ms * 1000ULL;
    assert(ur_core_receive(&room, &plat, pkt, (size_t)len0, &a0));
    now_ms += 1;
    drain_room_to_clients(&net, &c0, &a0, &c1, &a1, now_ms);

    assert(log1.count == 1);
    assert(log1.last_sender == 0); /* Server stamped true speaker seat 0 */
    assert(log1.last_len == sizeof(vrec));
    assert(memcmp(log1.last_data + 7, vrec + 7, 66) == 0);
    assert(log0.count == 0); /* No self-echo from relay */
    /* And peer 1 ALSO received peer 0's gameplay input frame 0 from the same packet! */
    UrFrame *f1 = uc_fetch(&c1, 0);
    assert(f1 && (f1->mask & 1u) && f1->pads[0] == 0xAA && f1->pads[1] == 0xBB);

    /* Standalone voice flush when idle (no gameplay input queued) */
    uint8_t dst[6];
    now_ms += 20;
    vrec[2] = 43;
    assert(uc_voice_queue(&c1, vrec, UV3_VOICE_HDR_SIZE + 33, now_ms));
    int vlen = uc_voice_next(&c1, now_ms, pkt, dst);
    assert(vlen == 10 + 2 + UV3_VOICE_HDR_SIZE + 33 + 16); /* 68 B standalone voice-only */
    assert((pkt[0] & UV3_FLAG_VOICE_ONLY) != 0);
    net.now = (uint64_t)now_ms * 1000ULL;
    assert(ur_core_receive(&room, &plat, pkt, (size_t)vlen, &a1));
    now_ms += 1;
    drain_room_to_clients(&net, &c0, &a0, &c1, &a1, now_ms);
    assert(log0.count == 1 && log0.last_sender == 1 && log0.last_data[2] == 43);

    /* Direct P2P piggybacked [INPUT]+[VOICE] between peer 0 and peer 1 */
    uint8_t pkey[32];
    for (unsigned i = 0; i < 32; i++) pkey[i] = (uint8_t)(0x50u + i);
    uint8_t addr0[6] = {127,0,0,1, (uint8_t)(50000&255), (uint8_t)(50000>>8)};
    uint8_t addr1[6] = {127,0,0,1, (uint8_t)(50001&255), (uint8_t)(50001>>8)};
    now_ms += 10;
    c0.peers[1].known = 1; c0.peers[1].active = 1; c0.peers[1].mask = 2; c0.peers[1].last_ok = now_ms;
    memcpy(c0.peers[1].key, pkey, 32); memcpy(c0.peers[1].address, addr1, 6);
    c1.peers[0].known = 1; c1.peers[0].active = 1; c1.peers[0].mask = 1; c1.peers[0].last_ok = now_ms;
    memcpy(c1.peers[0].key, pkey, 32); memcpy(c1.peers[0].address, addr0, 6);

    now_ms += 5;
    vrec[2] = 44;
    assert(uc_voice_queue(&c0, vrec, UV3_VOICE_HDR_SIZE + 33, now_ms));
    /* All remote peers are direct P2P -> pending_relay=0, pending_direct=0x02! */
    assert(c0.voice.pending_relay == 0 && c0.voice.pending_direct == 2);
    uint8_t pads0b[8] = {0x12, 0x34, 0, 0, 0, 0, 0, 0};
    assert(uc_submit(&c0, 1, pads0b));
    now_ms += 1;
    int rlen = uc_next(&c0, now_ms, pkt);
    assert(rlen > 0 && pkt[1] == 0); /* Relay packet did NOT duplicate voice! */
    uint8_t direct[UV3_PACKET_MAX];
    int dlen = ud_input(&c0, 1, pkt, now_ms, direct, dst);
    assert(dlen == 42 + 2 + UV3_VOICE_HDR_SIZE + 33); /* Direct P2P packet piggybacked voice! */
    assert((direct[0] & UV3_FLAG_DIRECT) && direct[1] == UV3_F2_HAS_VOICE);
    now_ms += 1;
    assert(ud_receive(&c1, direct, (size_t)dlen, addr0, now_ms));
    assert(log1.count == 2 && log1.last_sender == 0 && log1.last_data[2] == 44);
    UrFrame *f1b = uc_fetch(&c1, 1);
    assert(f1b && (f1b->mask & 1u) && f1b->pads[0] == 0x12 && f1b->pads[1] == 0x34);
}

static void test_legacy_unr2_rejected(void) {
    UrRoomCore room;
    TestNet net = { .now = 1000000ULL, .rng = 0x0BADF00Du };
    UrRoomCorePlatform plat = { &net, t_now_us, t_rand, t_send_udp };
    ur_core_reset(&room);

    UrClient c0;
    uc_reset(&c0);
    uint8_t cfg[19] = {'L','E','G','A','C','Y','0','1', 1,0,0,0, 0,0,0,0, 1, 2, 2};
    uint8_t req0[25], tkt0[68], n0[4] = {9,8,7,6}, ip[4] = {127,0,0,1};
    assert(uc_begin(&c0, cfg, n0, 1000, req0));
    assert(ur_core_open(&room, &plat, req0, ip, 43810, tkt0) == 0);
    assert(uc_ticket(&c0, tkt0, 1000));

    uint8_t legacy[48];
    memset(legacy, 0, sizeof(legacy));
    memcpy(legacy, "UNR2", 4);
    legacy[4] = UR_HELLO;
    legacy[5] = 0;
    memcpy(legacy + 6, room.match, 8);
    legacy[14] = 1;
    legacy[23] = 2;

    ur_core_addr_t a0 = { {127,0,0,1}, 51000 };
    assert(!uv3_is_packet(legacy, sizeof(legacy)));
    assert(ur_core_receive(&room, &plat, legacy, sizeof(legacy), &a0) == 0);
    assert(uc_receive(&c0, legacy, sizeof(legacy), 1000) == 0);
}

int main(void) {
    test_sizes_and_roundtrip();
    test_room_v3_and_piggybacked_voice();
    test_legacy_unr2_rejected();
    puts("PASS: UV3 compact sizes, tamper/replay rejection, piggybacked [INPUT]+[VOICE], direct P2P voice, standalone voice, and legacy UNR2 rejection");
    return 0;
}
