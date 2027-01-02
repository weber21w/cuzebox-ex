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
#include "uzemic_protocol.h"
#include "uzenet_voice_client.h"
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

typedef struct {
    uint8_t pkts[32][UN_VOICE_UDP_MAX_PKT];
    uint16_t lens[32];
    unsigned count;
    const uint8_t *flash_data;
    uint32_t flash_len;
} BrrxVoiceHarness;

static void brrx_send_udp(void *u, const uint8_t *pkt, uint16_t len) {
    BrrxVoiceHarness *h = (BrrxVoiceHarness *)u;
    assert(h->count < 32u && len <= UN_VOICE_UDP_MAX_PKT);
    memcpy(h->pkts[h->count], pkt, len);
    h->lens[h->count] = len;
    h->count++;
}

static int brrx_flash_read(void *u, uint32_t off, uint8_t *dst, uint16_t len) {
    BrrxVoiceHarness *h = (BrrxVoiceHarness *)u;
    if (!h->flash_data || off + len > h->flash_len) return -1;
    memcpy(dst, h->flash_data + off, len);
    return 0;
}

static int32_t brrx_isin(uint32_t phase_q8) {
    static const int16_t qsin[17] = {
        0, 3212, 6393, 9512, 12539, 15446, 18204, 20787,
        23170, 25329, 27245, 28898, 30273, 31356, 32137, 32609, 32767
    };
    uint32_t idx = (phase_q8 >> 2) & 63u;
    uint32_t q = idx >> 4;
    uint32_t p = idx & 15u;
    if (q == 0u) return qsin[p];
    if (q == 1u) return qsin[16u - p];
    if (q == 2u) return -qsin[p];
    return -qsin[16u - p];
}

static void test_brrx_voice_codecs(void) {
    /* 1. Bit-exact ATtiny85 uzemic_brr2_encode_block_f01 <-> un_voice_brrx_dec_block
     *    and uzemic_brr2_decode_block across sine, square, impulse, silence, noise. */
    uzemic_brr_state_t enc_st, dec_u;
    int8_t dec_s1 = 0, dec_s2 = 0;
    uint32_t prng = 0x13579BDFu;
    uzemic_brr_reset(&enc_st);
    uzemic_brr_reset(&dec_u);

    for (unsigned blk = 0; blk < 24u; ++blk) {
        int8_t in8[16];
        uint8_t wire5[5];
        int8_t out_u[16];
        int16_t out_c[16];
        for (unsigned k = 0; k < 16u; ++k) {
            unsigned idx = blk * 16u + k;
            if (blk < 6u) {
                in8[k] = (int8_t)((brrx_isin((idx * 440u * 256u) / 7867u) * 100) >> 15);
            } else if (blk < 10u) {
                in8[k] = ((idx & 7u) < 4u) ? 120 : -120;
            } else if (blk < 14u) {
                in8[k] = (k == 0u) ? (int8_t)((blk & 1u) ? -128 : 127) : 0;
            } else if (blk < 18u) {
                in8[k] = 0;
            } else {
                prng ^= prng << 13; prng ^= prng >> 17; prng ^= prng << 5;
                in8[k] = (int8_t)(prng & 0xFFu);
            }
        }
        uzemic_brr2_encode_block_f01(&enc_st, in8, wire5);
        assert((wire5[0] & 3u) <= 1u);
        uzemic_brr2_decode_block(&dec_u, wire5, out_u);
        un_voice_brrx_dec_block(wire5, &dec_s1, &dec_s2, out_c, 0u);
        assert(dec_u.s1 == dec_s1 && dec_u.s2 == dec_s2);
        assert(enc_st.s1 == dec_s1);
        for (unsigned k = 0; k < 16u; ++k) {
            assert(out_c[k] == (int16_t)((uint16_t)(uint8_t)out_u[k] << 8));
        }
    }

    /* 2. UN_VOICE_CODEC_BRR2_F01 zero-overflow invariant + bit-exact fast decode */
    int8_t e1 = 0, e2 = 0, d1 = 0, d2 = 0;
    uzemic_brr_state_t f01_st;
    uzemic_brr_reset(&f01_st);
    for (unsigned blk = 0; blk < 20u; ++blk) {
        int16_t in16[16];
        uint8_t wire5[5];
        int8_t out_fast[16];
        int16_t out_ref[16];
        for (unsigned k = 0; k < 16u; ++k) {
            if (blk < 6u) in16[k] = ((k & 3u) < 2u) ? 32767 : -32768;
            else if (blk < 12u) {
                unsigned idx = blk * 16u + k;
                in16[k] = (int16_t)((brrx_isin((idx * 520u * 256u) / 7867u) * 32000) >> 15);
            } else {
                prng ^= prng << 13; prng ^= prng >> 17; prng ^= prng << 5;
                in16[k] = (int16_t)prng;
            }
        }
        un_voice_brrx_enc_block(in16, &e1, &e2, wire5, UN_VOICE_CODEC_BRR2_F01);
        assert((wire5[0] & 3u) <= 1u); /* Strictly f0 or f1 */
        /* Verify zero-overflow invariant explicitly */
        {
            uint8_t step = (uint8_t)(wire5[0] >> 2);
            uint8_t filt = (uint8_t)(wire5[0] & 1u);
            int16_t dd1 = (int16_t)((step + 1u) >> 1);
            int16_t dd3 = (int16_t)(step + dd1);
            int16_t dl[4] = { (int16_t)(-dd3), (int16_t)(-dd1), dd1, dd3 };
            int8_t cs1 = f01_st.s1;
            for (unsigned k = 0; k < 16u; ++k) {
                uint8_t c = (uint8_t)((wire5[1u + (k >> 2)] >> ((k & 3u) << 1)) & 3u);
                int16_t pr = filt ? uzemic_brr_pred_f1(cs1) : 0;
                int16_t v = pr + dl[c];
                assert(v >= -128 && v <= 127);
                cs1 = (int8_t)v;
            }
        }
        uzemic_brr2_decode_block_f01(&f01_st, wire5, out_fast);
        un_voice_brrx_dec_block(wire5, &d1, &d2, out_ref, 0u);
        assert(f01_st.s1 == d1 && f01_st.s2 == d2);
        for (unsigned k = 0; k < 16u; ++k) {
            assert(out_ref[k] == (int16_t)((uint16_t)(uint8_t)out_fast[k] << 8));
        }
    }

    /* 3. UN_VOICE_CODEC_BRR3 2+1 bitplane roundtrip + SNR verification (>= 24 dB) */
    {
        int8_t b3e1 = 0, b3e2 = 0, b3d1 = 0, b3d2 = 0;
        uzemic_brr_state_t b3u;
        uint64_t sig_p = 0u, err_p = 0u;
        uzemic_brr_reset(&b3u);
        for (unsigned blk = 0; blk < 40u; ++blk) {
            int16_t in16[16], out_c[16];
            int8_t out_u[16];
            uint8_t wire7[7];
            for (unsigned k = 0; k < 16u; ++k) {
                unsigned idx = blk * 16u + k;
                int32_t s = ((brrx_isin((idx * 220u * 256u) / 7867u) * 16000) >> 15) +
                            ((brrx_isin((idx * 690u * 256u) / 7867u) * 8000) >> 15);
                in16[k] = (int16_t)s;
            }
            un_voice_brrx_enc_block(in16, &b3e1, &b3e2, wire7, UN_VOICE_CODEC_BRR3);
            uzemic_brr3_decode_block(&b3u, wire7, out_u);
            un_voice_brrx_dec_block(wire7, &b3d1, &b3d2, out_c, 1u);
            assert(b3u.s1 == b3d1 && b3u.s2 == b3d2);
            for (unsigned k = 0; k < 16u; ++k) {
                assert(out_c[k] == (int16_t)((uint16_t)(uint8_t)out_u[k] << 8));
                int64_t ref = (int64_t)in16[k];
                int64_t d = ref - (int64_t)out_c[k];
                sig_p += (uint64_t)(ref * ref);
                err_p += (uint64_t)(d * d);
            }
        }
        assert(sig_p > 250ULL * (err_p + 1ULL)); /* > 24.0 dB SNR */
    }

    /* 4. Full 2-peer un_voice_tick + UV3 pack/unpack across asymmetric codec pairs
     *    + non-aligned uplink fragment buffering + uvc_rx_byte_brr client decode */
    {
        const struct { uint8_t ul, net, dl; } modes[3] = {
            { UN_VOICE_CODEC_ADPCM4, UN_VOICE_CODEC_BRR2, UN_VOICE_CODEC_PCM8 },
            { UN_VOICE_CODEC_BRR2,   UN_VOICE_CODEC_BRR2, UN_VOICE_CODEC_BRR2_F01 },
            { UN_VOICE_CODEC_BRR2,   UN_VOICE_CODEC_BRR3, UN_VOICE_CODEC_BRR3 }
        };
        for (unsigned m = 0; m < 3u; ++m) {
            un_voice_ctx_t tx_v, rx_v;
            BrrxVoiceHarness h_tx = {0}, h_rx = {0};
            un_voice_plat_t p_tx = { &h_tx, brrx_send_udp, NULL };
            un_voice_plat_t p_rx = { &h_rx, brrx_send_udp, NULL };
            uzemic_adpcm_state_t mic_ima;
            uzemic_brr_state_t mic_brr;
            uvc_state_t uvc;
            uvc_brr_rx_t uvc_brr;
            uint8_t ul_pending[64];
            unsigned ul_pend_n = 0u;
            int max_dl_peak = 0;
            unsigned total_rx_samples = 0u;

            un_voice_init(&tx_v, &p_tx);
            un_voice_init(&rx_v, &p_rx);
            un_voice_open(&tx_v, UN_VOICE_MODE_ROOM_UDP,
                          UN_VOICE_UART_CODEC(modes[m].ul, modes[m].dl),
                          modes[m].net, 2u, UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI,
                          0x11223344u, 0u, 4000u, 4001u);
            un_voice_open(&rx_v, UN_VOICE_MODE_ROOM_UDP,
                          UN_VOICE_UART_CODEC(modes[m].ul, modes[m].dl),
                          modes[m].net, 2u, UN_VOICE_CFG_FULL_DUPLEX | UN_VOICE_CFG_MIX_MULTI,
                          0x11223344u, 1u, 4001u, 4000u);
            uzemic_adpcm_reset(&mic_ima);
            uzemic_brr_reset(&mic_brr);
            uvc_init(&uvc);
            uvc_brr_rx_init(&uvc_brr, modes[m].dl);

            for (unsigned fr = 0; fr < 24u; ++fr) {
                uint32_t now_ms = 1000u + fr * 17u;
                uint8_t tx_buf[128];
                uint8_t tx_n = 0u;
                uint8_t st = 0u, talk = 0u, rx_buf[144];

                /* Produce ~131 samples/frame encoded as UL codec */
                if (modes[m].ul == UN_VOICE_CODEC_ADPCM4) {
                    for (unsigned k = 0; k < 132u; k += 2u) {
                        unsigned i0 = fr * 132u + k;
                        int16_t s0 = (int16_t)((brrx_isin((i0 * 440u * 256u) / 7867u) * 24000) >> 15);
                        int16_t s1 = (int16_t)((brrx_isin(((i0 + 1u) * 440u * 256u) / 7867u) * 24000) >> 15);
                        uint8_t n0 = uzemic_adpcm_encode_nibble(&mic_ima, s0);
                        uint8_t n1 = uzemic_adpcm_encode_nibble(&mic_ima, s1);
                        tx_buf[tx_n++] = (uint8_t)((n0 & 0x0Fu) | ((n1 & 0x0Fu) << 4));
                    }
                } else {
                    /* Encode 8 BRR2 blocks (40 B) and intentionally split across non-5B boundary */
                    uint8_t blk_bytes[40];
                    for (unsigned b = 0; b < 8u; ++b) {
                        int8_t s8[16];
                        for (unsigned k = 0; k < 16u; ++k) {
                            unsigned idx = fr * 128u + b * 16u + k;
                            s8[k] = (int8_t)((brrx_isin((idx * 440u * 256u) / 7867u) * 95) >> 15);
                        }
                        uzemic_brr2_encode_block_f01(&mic_brr, s8, blk_bytes + b * 5u);
                    }
                    memcpy(tx_buf, ul_pending, ul_pend_n);
                    tx_n = (uint8_t)ul_pend_n;
                    memcpy(tx_buf + tx_n, blk_bytes, 37u); /* Split 3 bytes early! */
                    tx_n = (uint8_t)(tx_n + 37u);
                    memcpy(ul_pending, blk_bytes + 37u, 3u);
                    ul_pend_n = 3u;
                }

                (void)un_voice_tick(&tx_v, (fr == 0u) ? UN_VOICE_TX_RESET : 0u,
                                    0u, tx_buf, tx_n, &st, &talk, NULL, 0u, now_ms);

                /* Relay every emitted UDP packet through UV3 pack/unpack into rx_v */
                for (unsigned p = 0; p < h_tx.count; ++p) {
                    uint8_t uv3_rec[UV3_VOICE_MAX_REC];
                    uint8_t uv_back[UN_VOICE_UDP_MAX_PKT];
                    assert((h_tx.pkts[p][7] & 0x07u) == modes[m].net);
                    uint8_t rn = uv3_pack_voice_from_uv(h_tx.pkts[p], h_tx.lens[p], uv3_rec);
                    assert(rn > UV3_VOICE_HDR_SIZE);
                    uint16_t un = uv3_unpack_voice_to_uv(uv3_rec, rn, 0x11223344u, uv_back, sizeof(uv_back));
                    assert(un == h_tx.lens[p] && memcmp(uv_back, h_tx.pkts[p], un) == 0);
                    un_voice_rx_udp(&rx_v, uv_back, un, now_ms);
                }
                h_tx.count = 0u;

                /* Tick receiver with UN_VOICE_RX_AUTO */
                uint8_t rx_n = un_voice_tick(&rx_v, 0u, UN_VOICE_RX_AUTO,
                                             NULL, 0u, &st, &talk, rx_buf, sizeof(rx_buf), now_ms);
                if (rx_n > 0u) {
                    assert((st & UN_VOICE_ST_RX_ACTIVE) != 0u);
                    if (modes[m].dl == UN_VOICE_CODEC_PCM8) {
                        for (unsigned i = 0; i < rx_n; ++i) {
                            int v = (int)(int8_t)rx_buf[i];
                            if (v < 0) v = -v;
                            if (v > max_dl_peak) max_dl_peak = v;
                            total_rx_samples++;
                        }
                    } else {
                        uint8_t blk_b = (modes[m].dl == UN_VOICE_CODEC_BRR3) ? 7u : 5u;
                        assert((rx_n % blk_b) == 0u);
                        /* Feed through real 0xA6 short-frame parser uvc_rx_byte_brr() */
                        uint8_t hdr[5] = { COPROC_SYNC_SHORT, COPROC_RSP_VOICE_TICK,
                                           (uint8_t)(rx_n + 2u), st, talk };
                        for (unsigned i = 0; i < 5u; ++i) assert(uvc_rx_byte_brr(&uvc, &uvc_brr, hdr[i]) == 1u);
                        for (unsigned i = 0; i < rx_n; ++i) {
                            assert(uvc_rx_byte_brr(&uvc, &uvc_brr, rx_buf[i]) == 1u);
                            while (uvc_ring_used(&uvc) > 0u) {
                                int v = (int)uvc_step_sample(&uvc);
                                if (v < 0) v = -v;
                                if (v > max_dl_peak) max_dl_peak = v;
                                total_rx_samples++;
                            }
                        }
                    }
                }
            }
            assert(max_dl_peak >= 55);
            assert(total_rx_samples >= 1500u);
        }
    }

    /* 5. UN_VOICE_RX_AUTO 60-frame exact fractional cadence check (zero drift) */
    {
        un_voice_ctx_t v;
        uint8_t st, talk, out[144];
        unsigned total_blks = 0u;
        un_voice_init(&v, NULL);
        un_voice_open(&v, UN_VOICE_MODE_LOOPBACK,
                      UN_VOICE_UART_CODEC(UN_VOICE_CODEC_BRR2, UN_VOICE_CODEC_BRR2),
                      UN_VOICE_CODEC_BRR2, 2u, UN_VOICE_CFG_FULL_DUPLEX, 1u, 0u, 0u, 0u);
        /* Seed continuous loopback clip via flash mock so RX is active every frame */
        uint8_t clip_brr[5u * 8u];
        int8_t cs1 = 0, cs2 = 0;
        for (unsigned b = 0; b < 8u; ++b) {
            int16_t pcm[16];
            for (unsigned k = 0; k < 16u; ++k) {
                unsigned idx = b * 16u + k;
                pcm[k] = (int16_t)((brrx_isin((idx * 500u * 256u) / 7867u) * 20000) >> 15);
            }
            un_voice_brrx_enc_block(pcm, &cs1, &cs2, clip_brr + b * 5u, UN_VOICE_CODEC_BRR2);
        }
        BrrxVoiceHarness fh = { .flash_data = clip_brr, .flash_len = sizeof(clip_brr) };
        v.plat.user = &fh;
        v.plat.flash_read = brrx_flash_read;
        un_voice_clip(&v, 0u, sizeof(clip_brr), UN_VOICE_CODEC_BRR2, 128u, UN_VOICE_CLIP_LOOP);

        for (unsigned fr = 0; fr < 60u; ++fr) {
            uint8_t n = un_voice_tick(&v, 0u, UN_VOICE_RX_AUTO, NULL, 0u, &st, &talk, out, sizeof(out), 2000u + fr * 17u);
            assert(n == 40u || n == 45u); /* 8 or 9 BRR2 blocks (128 or 144 sm) for 131 sm/fr */
            total_blks += (unsigned)(n / 5u);
        }
        /* 60 * 131 = 7860 samples -> 491 full blocks (7856 samples, frac=4) */
        assert(total_blks == 491u);
        assert(v.dl_brr_frac == 4u);
    }

    /* 6. UN_VOICE_TX_HAS_STATE + BRR3 flash clip loop verification */
    {
        un_voice_ctx_t v;
        uint8_t clip_brr3[7u * 4u];
        int8_t cs1 = 0, cs2 = 0;
        for (unsigned b = 0; b < 4u; ++b) {
            int16_t pcm[16];
            for (unsigned k = 0; k < 16u; ++k) pcm[k] = (int16_t)(((k & 3u) < 2u) ? 18000 : -18000);
            un_voice_brrx_enc_block(pcm, &cs1, &cs2, clip_brr3 + b * 7u, UN_VOICE_CODEC_BRR3);
        }
        BrrxVoiceHarness fh = { .flash_data = clip_brr3, .flash_len = sizeof(clip_brr3) };
        un_voice_plat_t plat = { &fh, brrx_send_udp, brrx_flash_read };
        un_voice_init(&v, &plat);
        un_voice_open(&v, UN_VOICE_MODE_ROOM_UDP,
                      UN_VOICE_UART_CODEC(UN_VOICE_CODEC_BRR2, UN_VOICE_CODEC_PCM8),
                      UN_VOICE_CODEC_BRR3, 2u, UN_VOICE_CFG_FULL_DUPLEX, 7u, 0u, 0u, 1u);
        un_voice_clip(&v, 0u, sizeof(clip_brr3), UN_VOICE_CODEC_BRR3, 128u, UN_VOICE_CLIP_LOOP);

        /* Send 3-byte BRR state header + 1 BRR2 block with TX_HAS_STATE */
        uint8_t tx_with_st[8];
        tx_with_st[0] = (uint8_t)(int8_t)40;
        tx_with_st[1] = (uint8_t)(int8_t)35;
        tx_with_st[2] = 0u;
        tx_with_st[3] = 0x01u; /* step=0, f1 decay from s1=40 */
        memset(tx_with_st + 4, 0, 4);
        uint8_t st, talk, out[144];
        uint8_t rx_n = un_voice_tick(&v, UN_VOICE_TX_HAS_STATE, 128u,
                                     tx_with_st, sizeof(tx_with_st), &st, &talk, out, sizeof(out), 3000u);
        assert(rx_n == 128u && (st & UN_VOICE_ST_RX_ACTIVE));
        /* f1 decay from 40 for 16 steps stays positive (> 0), proving TX_HAS_STATE seeded s1 */
        assert(v.ul_brr_s1 > 0 && v.ul_brr_s1 < 40);
        int clip_peak = 0;
        for (unsigned i = 0; i < rx_n; ++i) {
            int val = (int)(int8_t)out[i];
            if (val < 0) val = -val;
            if (val > clip_peak) clip_peak = val;
        }
        assert(clip_peak >= 40);
    }
}

int main(void) {
    test_sizes_and_roundtrip();
    test_room_v3_and_piggybacked_voice();
    test_legacy_unr2_rejected();
    test_brrx_voice_codecs();
    puts("PASS: UV3 compact sizes, tamper/replay rejection, piggybacked [INPUT]+[VOICE], direct P2P voice, standalone voice, legacy UNR2 rejection, and BRR2/BRR2_F01/BRR3 voice codecs");
    return 0;
}
