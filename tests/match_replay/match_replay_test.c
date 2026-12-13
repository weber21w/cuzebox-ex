/* make -f tests/preferences/Makefile match-replay-test: the match replay
** format round trip, fed whole and a byte at a time, and damaged files. */
#include "../../match_replay.c"

#include <stdio.h>

static int failures = 0;
#define CHECK(cond, what) do{ if (!(cond)){ printf("FAIL: %s\n", what); failures++; } }while(0)

#define TEST_FRAMES 70000U
#define TEST_PLAYERS 2U

static uint32 test_buttons(auint frame, auint player)
{
	/* Long runs, so REPEAT records (and one longer than 65535) show up. */
	if (frame < 66000U){ return (player == 0U) ? 0x0010U : 0U; }
	return (uint32)(((frame / 7U) + player) & 0xFFFU);
}

static void build(match_replay_buf_t *out, match_replay_header_t *h)
{
	match_replay_encoder_t e;
	uint8 header[MATCH_REPLAY_HEADER_SIZE];
	uint8 repair[3000];
	auint f, i;
	memset(h, 0, sizeof(*h));
	strcpy(h->emu_version, "v2026.12.13+1CC8F953");
	h->rom_crc = 0x12345678U;
	h->rom_size = 65536U;
	strcpy(h->rom_name, "MEGATRIS.UZE");
	h->players = TEST_PLAYERS;
	h->recorder_mask = 1U;
	h->start_time = 1797000000U;
	strcpy(h->names[0], "LEE");
	strcpy(h->names[1], "DAN");
	h->packet_bits[0] = 16U; h->packet_bits[1] = 32U;
	for (i = 0U; i < NETPLAY_START_STATE_SIZE; i++){ h->start_state[i] = (uint8)(i * 7U); }
	h->start_reply[0] = 0x05U;
	match_replay_header_encode(h, header);
	memset(out, 0, sizeof(*out));
	mr_buf_add(out, header, sizeof(header));
	for (i = 0U; i < sizeof(repair); i++){ repair[i] = (uint8)(i ^ 0x5AU); }
	match_replay_encode_begin(&e, TEST_PLAYERS);
	for (f = 0U; f < TEST_FRAMES; f++){
		uint32 b[TEST_PLAYERS];
		rollback_device_event_t ev[2];
		auint nev = 0U;
		b[0] = test_buttons(f, 0U);
		b[1] = test_buttons(f, 1U);
		if (f == 500U){
			memset(ev, 0, sizeof(ev));
			ev[0].type = ROLLBACK_DEV_EVT_KBD_BYTES; ev[0].port = 1U; ev[0].len = 3U;
			ev[0].data[0] = 0x1CU; ev[0].data[1] = 0xF0U; ev[0].data[2] = 0x1CU;
			ev[1].type = ROLLBACK_DEV_EVT_TAP_SELECT; ev[1].port = 0U; ev[1].slot = 2U; ev[1].len = 1U; ev[1].data[0] = 2U;
			nev = 2U;
		}
		match_replay_encode_frame(&e, out, b, ev, nev);
		if ((f != 0U) && ((f % 60U) == 0U)){ match_replay_encode_hash(&e, out, f, (uint32)(f * 2654435761U)); }
		if (f == 1234U){ match_replay_encode_repair(&e, out, 1200U, repair, sizeof(repair)); }
	}
	match_replay_encode_result(&e, out, TEST_FRAMES - 1U, MATCH_REPLAY_RESULT_P2);
	match_replay_encode_end(&e, out);
}

static void check_decoded(match_replay_decoder_t const *d, match_replay_header_t const *h, char const *how)
{
	char what[128];
	auint f, first, n;
	uint32 hash;
	match_replay_repair_t const *r;
	boole same = TRUE;
	snprintf(what, sizeof(what), "%s: header", how);
	CHECK(d->have_header && (strcmp(d->header.emu_version, h->emu_version) == 0) && (d->header.rom_crc == h->rom_crc) &&
	      (strcmp(d->header.rom_name, h->rom_name) == 0) && (d->header.players == TEST_PLAYERS) &&
	      (strcmp(d->header.names[1], "DAN") == 0) && (d->header.packet_bits[1] == 32U) &&
	      (memcmp(d->header.start_state, h->start_state, NETPLAY_START_STATE_SIZE) == 0) && (d->header.start_reply[0] == 0x05U), what);
	snprintf(what, sizeof(what), "%s: every frame", how);
	CHECK(d->ended && (d->frames == TEST_FRAMES) && (d->end_frames == TEST_FRAMES), what);
	for (f = 0U; (f < d->frames) && same; f++){
		if ((d->buttons[f * 2U] != test_buttons(f, 0U)) || (d->buttons[(f * 2U) + 1U] != test_buttons(f, 1U))){ same = FALSE; }
	}
	snprintf(what, sizeof(what), "%s: buttons", how);
	CHECK(same, what);
	n = match_replay_decode_events(d, 500U, &first);
	snprintf(what, sizeof(what), "%s: events at their frame", how);
	CHECK((n == 2U) && (d->events[first].ev.type == ROLLBACK_DEV_EVT_KBD_BYTES) && (d->events[first].ev.len == 3U) &&
	      (d->events[first].ev.data[1] == 0xF0U) && (d->events[first + 1U].ev.slot == 2U), what);
	CHECK(match_replay_decode_events(d, 499U, &first) == 0U, "no events on other frames");
	snprintf(what, sizeof(what), "%s: hashes", how);
	CHECK(match_replay_decode_hash(d, 6000U, &hash) && (hash == (uint32)(6000U * 2654435761U)) && !match_replay_decode_hash(d, 6001U, &hash), what);
	r = match_replay_decode_repair(d, 1200U);
	snprintf(what, sizeof(what), "%s: repair", how);
	CHECK((r != NULL) && (r->size == 3000U) && (r->data[2999] == (uint8)(2999U ^ 0x5AU)) && (match_replay_decode_repair(d, 1201U) == NULL), what);
	snprintf(what, sizeof(what), "%s: result", how);
	CHECK((d->result == MATCH_REPLAY_RESULT_P2) && (d->result_frame == TEST_FRAMES - 1U), what);
}

int main(void)
{
	match_replay_buf_t file;
	match_replay_header_t h;
	match_replay_decoder_t d;
	auint i;

	build(&file, &h);
	CHECK(!file.failed, "encoded");
	/* Mostly unchanged buttons: far less than 4 bytes a frame. */
	CHECK(file.size < (MATCH_REPLAY_HEADER_SIZE + 3000U + 30000U), "repeated frames are compact");
	printf("replay of %u frames: %u bytes\n", (unsigned)TEST_FRAMES, (unsigned)file.size);

	match_replay_decode_init(&d);
	CHECK(match_replay_decode_feed(&d, file.data, file.size), "whole file decodes");
	check_decoded(&d, &h, "whole");
	match_replay_decode_free(&d);

	/* A spectator gets it in pieces. */
	match_replay_decode_init(&d);
	for (i = 0U; i < file.size; i++){
		if (!match_replay_decode_feed(&d, file.data + i, 1U)){ break; }
		if (i == (MATCH_REPLAY_HEADER_SIZE - 2U)){ CHECK(!d.have_header, "header waits for all its bytes"); }
	}
	CHECK(d.error == NULL, "byte at a time decodes");
	check_decoded(&d, &h, "bytes");
	match_replay_decode_free(&d);

	/* Cut short (a crash): the frames so far still play. */
	match_replay_decode_init(&d);
	CHECK(match_replay_decode_feed(&d, file.data, file.size - 40U), "cut file decodes");
	CHECK((!d.ended) && (d.error == NULL) && (d.frames > 60000U), "cut file keeps its frames");
	match_replay_decode_free(&d);

	/* Damaged */
	match_replay_decode_init(&d);
	CHECK(!match_replay_decode_feed(&d, (uint8 const*)"CZINPUT\0\1\0\0\0\20\0\0\0", 16U) && (strcmp(d.error, "not a CUEX match replay") == 0), "other files are refused");
	match_replay_decode_free(&d);
	{
		uint8 *bad = (uint8*)malloc(file.size);
		memcpy(bad, file.data, file.size);
		bad[8] = 2U;
		match_replay_decode_init(&d);
		CHECK(!match_replay_decode_feed(&d, bad, file.size) && (strcmp(d.error, "replay from a newer CUEX") == 0), "newer version is refused");
		match_replay_decode_free(&d);
		memcpy(bad, file.data, file.size);
		bad[MATCH_REPLAY_HEADER_SIZE] = 0x77U;
		match_replay_decode_init(&d);
		CHECK(!match_replay_decode_feed(&d, bad, file.size) && (strcmp(d.error, "damaged replay") == 0), "unknown record is refused");
		match_replay_decode_free(&d);
		memcpy(bad, file.data, file.size);
		bad[MR_H_PLAYERS] = 9U;
		match_replay_decode_init(&d);
		CHECK(!match_replay_decode_feed(&d, bad, file.size), "too many players is refused");
		match_replay_decode_free(&d);
		/* END must count the frames. */
		memcpy(bad, file.data, file.size);
		bad[file.size - 4U] ^= 1U;
		match_replay_decode_init(&d);
		CHECK(!match_replay_decode_feed(&d, bad, file.size), "wrong frame count is refused");
		match_replay_decode_free(&d);
		free(bad);
	}
	match_replay_buf_free(&file);

	if (failures == 0){ printf("match replay test: PASS\n"); }
	return (failures == 0) ? 0 : 1;
}
