/*
** Match replays: see match_replay.h and documentation/match-replay-format.md.
*/
#include "match_replay.h"

static char const match_replay_magic[8] = { 'C', 'U', 'E', 'X', 'M', 'R', 'P', 0 };

#define MR_REC_FRAME   0x01U
#define MR_REC_REPEAT  0x02U
#define MR_REC_EVENT   0x03U
#define MR_REC_HASH    0x04U
#define MR_REC_REPAIR  0x05U
#define MR_REC_RESULT  0x06U
#define MR_REC_END     0xFEU

/* Header offsets */
#define MR_H_VERSION   8U
#define MR_H_SIZE      12U
#define MR_H_EMU       16U
#define MR_H_CRC       48U
#define MR_H_ROMSIZE   52U
#define MR_H_ROMNAME   56U
#define MR_H_PLAYERS   120U
#define MR_H_RECORDER  124U
#define MR_H_TIME      128U
#define MR_H_NAMES     136U
#define MR_H_BITS      264U
#define MR_H_START     288U
#define MR_H_REPLY     (MR_H_START + NETPLAY_START_STATE_SIZE)
#if (MR_H_REPLY + NETPLAY_START_REPLY_SIZE) != MATCH_REPLAY_HEADER_SIZE
#error "MATCH_REPLAY_HEADER_SIZE does not match the header layout"
#endif

static void mr_put32(uint8 *p, uint32 v)
{
	p[0] = (uint8)v; p[1] = (uint8)(v >> 8); p[2] = (uint8)(v >> 16); p[3] = (uint8)(v >> 24);
}

static uint32 mr_get32(uint8 const *p)
{
	return (uint32)p[0] | ((uint32)p[1] << 8) | ((uint32)p[2] << 16) | ((uint32)p[3] << 24);
}

static boole mr_reserve(void **mem, auint *cap, auint need, auint item)
{
	void *grown;
	auint cap2;
	if (need <= *cap){ return TRUE; }
	cap2 = (*cap < 64U) ? 64U : *cap;
	while (cap2 < need){
		if (cap2 > (0x7FFFFFFFU / 2U)){ return FALSE; }
		cap2 *= 2U;
	}
	if (cap2 > (0xFFFFFFFFU / item)){ return FALSE; }
	grown = realloc(*mem, (size_t)cap2 * item);
	if (grown == NULL){ return FALSE; }
	*mem = grown;
	*cap = cap2;
	return TRUE;
}

static void mr_buf_add(match_replay_buf_t *b, void const *data, auint size)
{
	void *mem = b->data;
	if (b->failed || (size == 0U)){ return; }
	if ((b->size + size) < b->size){ b->failed = TRUE; return; }
	if (!mr_reserve(&mem, &b->cap, b->size + size, 1U)){ b->failed = TRUE; return; }
	b->data = (uint8*)mem;
	memcpy(b->data + b->size, data, size);
	b->size += size;
}

static void mr_buf_byte(match_replay_buf_t *b, auint v)
{
	uint8 c = (uint8)v;
	mr_buf_add(b, &c, 1U);
}

static void mr_buf_u32(match_replay_buf_t *b, uint32 v)
{
	uint8 p[4];
	mr_put32(p, v);
	mr_buf_add(b, p, 4U);
}

void match_replay_buf_add(match_replay_buf_t *b, void const *data, auint size)
{
	mr_buf_add(b, data, size);
}

void match_replay_buf_free(match_replay_buf_t *b)
{
	free(b->data);
	memset(b, 0, sizeof(*b));
}

void match_replay_buf_clear(match_replay_buf_t *b)
{
	b->size = 0U;
	b->failed = FALSE;
}

static void mr_copy_str(char *dst, auint cap, char const *src)
{
	auint i = 0U;
	memset(dst, 0, cap);
	while ((src != NULL) && (src[i] != 0) && (i < (cap - 1U))){ dst[i] = src[i]; i++; }
}

void match_replay_header_encode(match_replay_header_t const *h, uint8 *out)
{
	auint i;
	memset(out, 0, MATCH_REPLAY_HEADER_SIZE);
	memcpy(out, match_replay_magic, 8U);
	mr_put32(out + MR_H_VERSION, MATCH_REPLAY_VERSION);
	mr_put32(out + MR_H_SIZE, MATCH_REPLAY_HEADER_SIZE);
	mr_copy_str((char*)(out + MR_H_EMU), MATCH_REPLAY_VERSION_LEN, h->emu_version);
	mr_put32(out + MR_H_CRC, h->rom_crc);
	mr_put32(out + MR_H_ROMSIZE, h->rom_size);
	mr_copy_str((char*)(out + MR_H_ROMNAME), MATCH_REPLAY_ROM_LEN, h->rom_name);
	mr_put32(out + MR_H_PLAYERS, (uint32)h->players);
	mr_put32(out + MR_H_RECORDER, h->recorder_mask);
	mr_put32(out + MR_H_TIME, h->start_time);
	for (i = 0U; i < MATCH_REPLAY_PLAYERS; i++){
		mr_copy_str((char*)(out + MR_H_NAMES + (i * MATCH_REPLAY_NAME_LEN)), MATCH_REPLAY_NAME_LEN, h->names[i]);
		out[MR_H_BITS + i] = h->packet_bits[i];
	}
	memcpy(out + MR_H_START, h->start_state, NETPLAY_START_STATE_SIZE);
	memcpy(out + MR_H_REPLY, h->start_reply, NETPLAY_START_REPLY_SIZE);
}

char const* match_replay_header_decode(uint8 const *in, auint size, match_replay_header_t *h)
{
	auint i;
	if ((size < 16U) || (memcmp(in, match_replay_magic, 8U) != 0)){ return "not a CUEX match replay"; }
	if (mr_get32(in + MR_H_VERSION) != MATCH_REPLAY_VERSION){ return "replay from a newer CUEX"; }
	if ((mr_get32(in + MR_H_SIZE) != MATCH_REPLAY_HEADER_SIZE) || (size < MATCH_REPLAY_HEADER_SIZE)){ return "damaged replay"; }
	memset(h, 0, sizeof(*h));
	mr_copy_str(h->emu_version, MATCH_REPLAY_VERSION_LEN, (char const*)(in + MR_H_EMU));
	h->rom_crc = mr_get32(in + MR_H_CRC);
	h->rom_size = mr_get32(in + MR_H_ROMSIZE);
	/* Copied with the length limit: the file's string may lack its end. */
	memcpy(h->rom_name, in + MR_H_ROMNAME, MATCH_REPLAY_ROM_LEN);
	h->rom_name[MATCH_REPLAY_ROM_LEN - 1U] = 0;
	h->players = (auint)mr_get32(in + MR_H_PLAYERS);
	h->recorder_mask = mr_get32(in + MR_H_RECORDER);
	h->start_time = mr_get32(in + MR_H_TIME);
	if ((h->players == 0U) || (h->players > MATCH_REPLAY_PLAYERS)){ return "damaged replay"; }
	for (i = 0U; i < MATCH_REPLAY_PLAYERS; i++){
		memcpy(h->names[i], in + MR_H_NAMES + (i * MATCH_REPLAY_NAME_LEN), MATCH_REPLAY_NAME_LEN);
		h->names[i][MATCH_REPLAY_NAME_LEN - 1U] = 0;
		h->packet_bits[i] = in[MR_H_BITS + i];
		if ((h->packet_bits[i] != 16U) && (h->packet_bits[i] != 32U)){ h->packet_bits[i] = 16U; }
	}
	memcpy(h->start_state, in + MR_H_START, NETPLAY_START_STATE_SIZE);
	memcpy(h->start_reply, in + MR_H_REPLY, NETPLAY_START_REPLY_SIZE);
	return NULL;
}

void match_replay_encode_begin(match_replay_encoder_t *e, auint players)
{
	memset(e, 0, sizeof(*e));
	e->players = ((players == 0U) || (players > MATCH_REPLAY_PLAYERS)) ? MATCH_REPLAY_PLAYERS : players;
}

void match_replay_encode_flush(match_replay_encoder_t *e, match_replay_buf_t *out)
{
	while (e->repeat != 0U){
		auint n = (e->repeat > 0xFFFFU) ? 0xFFFFU : e->repeat;
		mr_buf_byte(out, MR_REC_REPEAT);
		mr_buf_byte(out, n & 0xFFU);
		mr_buf_byte(out, n >> 8);
		e->repeat -= n;
	}
}

void match_replay_encode_frame(match_replay_encoder_t *e, match_replay_buf_t *out,
		uint32 const *buttons, rollback_device_event_t const *events, auint event_count)
{
	auint i;
	auint mask = 0U;
	for (i = 0U; i < e->players; i++){
		if (buttons[i] != e->prev[i]){ mask |= (1U << i); }
	}
	e->frames++;
	if ((mask == 0U) && (event_count == 0U)){
		e->repeat++;
		return;
	}
	match_replay_encode_flush(e, out);
	for (i = 0U; i < event_count; i++){
		auint len = events[i].len;
		if (len > ROLLBACK_DEVICE_EVENT_DATA_MAX){ len = ROLLBACK_DEVICE_EVENT_DATA_MAX; }
		mr_buf_byte(out, MR_REC_EVENT);
		mr_buf_byte(out, events[i].type);
		mr_buf_byte(out, events[i].port);
		mr_buf_byte(out, events[i].slot);
		mr_buf_byte(out, len);
		mr_buf_add(out, events[i].data, len);
	}
	mr_buf_byte(out, MR_REC_FRAME);
	mr_buf_byte(out, mask);
	for (i = 0U; i < e->players; i++){
		if ((mask & (1U << i)) != 0U){
			mr_buf_u32(out, buttons[i]);
			e->prev[i] = buttons[i];
		}
	}
}

void match_replay_encode_hash(match_replay_encoder_t *e, match_replay_buf_t *out, auint frame, uint32 hash)
{
	(void)e;
	mr_buf_byte(out, MR_REC_HASH);
	mr_buf_u32(out, (uint32)frame);
	mr_buf_u32(out, hash);
}

void match_replay_encode_repair(match_replay_encoder_t *e, match_replay_buf_t *out, auint frame, uint8 const *data, auint size)
{
	(void)e;
	if ((size == 0U) || (size > MATCH_REPLAY_REPAIR_MAX)){ return; }
	mr_buf_byte(out, MR_REC_REPAIR);
	mr_buf_u32(out, (uint32)frame);
	mr_buf_u32(out, (uint32)size);
	mr_buf_add(out, data, size);
}

void match_replay_encode_result(match_replay_encoder_t *e, match_replay_buf_t *out, auint frame, auint result)
{
	(void)e;
	mr_buf_byte(out, MR_REC_RESULT);
	mr_buf_u32(out, (uint32)frame);
	mr_buf_byte(out, result);
}

void match_replay_encode_end(match_replay_encoder_t *e, match_replay_buf_t *out)
{
	match_replay_encode_flush(e, out);
	mr_buf_byte(out, MR_REC_END);
	mr_buf_u32(out, (uint32)e->frames);
}

void match_replay_decode_init(match_replay_decoder_t *d)
{
	memset(d, 0, sizeof(*d));
}

void match_replay_decode_free(match_replay_decoder_t *d)
{
	auint i;
	for (i = 0U; i < d->repair_count; i++){ free(d->repairs[i].data); }
	free(d->buttons);
	free(d->events);
	free(d->hashes);
	free(d->repairs);
	match_replay_buf_free(&d->pending);
	memset(d, 0, sizeof(*d));
}

static boole mr_dec_fail(match_replay_decoder_t *d, char const *why)
{
	if (d->error == NULL){ d->error = why; }
	return FALSE;
}

/* Adds frames like the last one (or all zero at first). */
static boole mr_dec_frames(match_replay_decoder_t *d, auint count, uint32 const *changed, auint mask)
{
	auint n = d->header.players;
	auint f, i;
	void *mem = d->buttons;
	if ((d->frames + count) < d->frames){ return mr_dec_fail(d, "damaged replay"); }
	if (!mr_reserve(&mem, &d->buttons_cap, (d->frames + count) * n, sizeof(uint32))){ return mr_dec_fail(d, "replay too long"); }
	d->buttons = (uint32*)mem;
	for (f = 0U; f < count; f++){
		uint32 *row = &d->buttons[(d->frames + f) * n];
		for (i = 0U; i < n; i++){
			row[i] = (d->frames + f == 0U) ? 0U : row[(int)i - (int)n];
		}
		if (changed != NULL){
			auint k = 0U;
			for (i = 0U; i < n; i++){
				if ((mask & (1U << i)) != 0U){ row[i] = changed[k++]; }
			}
		}
	}
	d->frames += count;
	d->pending_events = 0U;
	return TRUE;
}

/* Decodes one record at p; returns its length, 0 when incomplete, or sets error. */
static auint mr_dec_record(match_replay_decoder_t *d, uint8 const *p, auint avail)
{
	auint n = d->header.players;
	switch (p[0]){
		case MR_REC_FRAME:{
			uint32 changed[MATCH_REPLAY_PLAYERS];
			auint mask, i, k = 0U, len;
			if (avail < 2U){ return 0U; }
			mask = p[1];
			if ((mask >> n) != 0U){ (void)mr_dec_fail(d, "damaged replay"); return 0U; }
			for (i = 0U; i < n; i++){ if ((mask & (1U << i)) != 0U){ k++; } }
			len = 2U + (k * 4U);
			if (avail < len){ return 0U; }
			for (i = 0U; i < k; i++){ changed[i] = mr_get32(p + 2U + (i * 4U)); }
			return mr_dec_frames(d, 1U, changed, mask) ? len : 0U;
		}
		case MR_REC_REPEAT:{
			auint count;
			if (avail < 3U){ return 0U; }
			count = (auint)p[1] | ((auint)p[2] << 8);
			if ((count == 0U) || (d->pending_events != 0U)){ (void)mr_dec_fail(d, "damaged replay"); return 0U; }
			return mr_dec_frames(d, count, NULL, 0U) ? 3U : 0U;
		}
		case MR_REC_EVENT:{
			match_replay_event_t *ev;
			void *mem = d->events;
			auint len;
			if (avail < 5U){ return 0U; }
			len = p[4];
			if (len > ROLLBACK_DEVICE_EVENT_DATA_MAX){ (void)mr_dec_fail(d, "damaged replay"); return 0U; }
			if (avail < (5U + len)){ return 0U; }
			if (d->pending_events >= ROLLBACK_DEVICE_EVENTS_PER_FRAME){ (void)mr_dec_fail(d, "damaged replay"); return 0U; }
			if (!mr_reserve(&mem, &d->event_cap, d->event_count + 1U, sizeof(*ev))){ (void)mr_dec_fail(d, "replay too long"); return 0U; }
			d->events = (match_replay_event_t*)mem;
			ev = &d->events[d->event_count++];
			memset(ev, 0, sizeof(*ev));
			ev->frame = d->frames;
			ev->ev.type = p[1];
			ev->ev.port = p[2];
			ev->ev.slot = p[3];
			ev->ev.len = (uint8)len;
			ev->ev.seq = (uint16)d->pending_events;
			memcpy(ev->ev.data, p + 5U, len);
			d->pending_events++;
			return 5U + len;
		}
		case MR_REC_HASH:{
			void *mem = d->hashes;
			auint frame, at;
			if (avail < 9U){ return 0U; }
			if (!mr_reserve(&mem, &d->hash_cap, d->hash_count + 1U, sizeof(match_replay_hash_t))){ (void)mr_dec_fail(d, "replay too long"); return 0U; }
			d->hashes = (match_replay_hash_t*)mem;
			frame = (auint)mr_get32(p + 1U);
			/* Kept in frame order; they come in order but for a rare late one. */
			at = d->hash_count;
			while ((at > 0U) && (d->hashes[at - 1U].frame > frame)){ d->hashes[at] = d->hashes[at - 1U]; at--; }
			d->hashes[at].frame = frame;
			d->hashes[at].hash = mr_get32(p + 5U);
			d->hash_count++;
			return 9U;
		}
		case MR_REC_REPAIR:{
			void *mem = d->repairs;
			match_replay_repair_t *r;
			uint32 size;
			if (avail < 9U){ return 0U; }
			size = mr_get32(p + 5U);
			if ((size == 0U) || (size > MATCH_REPLAY_REPAIR_MAX)){ (void)mr_dec_fail(d, "damaged replay"); return 0U; }
			if (avail < (9U + size)){ return 0U; }
			if (!mr_reserve(&mem, &d->repair_cap, d->repair_count + 1U, sizeof(*r))){ (void)mr_dec_fail(d, "replay too long"); return 0U; }
			d->repairs = (match_replay_repair_t*)mem;
			r = &d->repairs[d->repair_count];
			r->data = (uint8*)malloc(size);
			if (r->data == NULL){ (void)mr_dec_fail(d, "replay too long"); return 0U; }
			memcpy(r->data, p + 9U, size);
			r->frame = (auint)mr_get32(p + 1U);
			r->size = (auint)size;
			d->repair_count++;
			return 9U + (auint)size;
		}
		case MR_REC_RESULT:
			if (avail < 6U){ return 0U; }
			d->result_frame = (auint)mr_get32(p + 1U);
			d->result = p[5];
			return 6U;
		case MR_REC_END:
			if (avail < 5U){ return 0U; }
			d->end_frames = (auint)mr_get32(p + 1U);
			if (d->end_frames != d->frames){ (void)mr_dec_fail(d, "damaged replay"); return 0U; }
			d->ended = TRUE;
			return 5U;
		default:
			(void)mr_dec_fail(d, "damaged replay");
			return 0U;
	}
}

boole match_replay_decode_feed(match_replay_decoder_t *d, uint8 const *data, auint size)
{
	auint pos = 0U;
	if (d->error != NULL){ return FALSE; }
	if (d->ended){ return (size == 0U) ? TRUE : mr_dec_fail(d, "data after the replay's end"); }
	mr_buf_add(&d->pending, data, size);
	if (d->pending.failed){ return mr_dec_fail(d, "replay too long"); }
	if (!d->have_header){
		char const *why;
		if (d->pending.size < 16U){ return TRUE; }
		/* The magic and version first: a wrong file fails without waiting for more. */
		why = match_replay_header_decode(d->pending.data, d->pending.size, &d->header);
		if ((why != NULL) && (d->pending.size < MATCH_REPLAY_HEADER_SIZE) && (strcmp(why, "damaged replay") == 0)){ return TRUE; }
		if (why != NULL){ return mr_dec_fail(d, why); }
		d->have_header = TRUE;
		pos = MATCH_REPLAY_HEADER_SIZE;
	}
	while ((pos < d->pending.size) && (!d->ended)){
		auint used = mr_dec_record(d, d->pending.data + pos, d->pending.size - pos);
		if (d->error != NULL){ return FALSE; }
		if (used == 0U){ break; }
		pos += used;
	}
	if (d->ended && (pos != d->pending.size)){ return mr_dec_fail(d, "data after the replay's end"); }
	if (pos != 0U){
		memmove(d->pending.data, d->pending.data + pos, d->pending.size - pos);
		d->pending.size -= pos;
	}
	return TRUE;
}

auint match_replay_decode_events(match_replay_decoder_t const *d, auint frame, auint *first)
{
	auint lo = 0U, hi = d->event_count, n = 0U;
	while (lo < hi){
		auint mid = lo + ((hi - lo) / 2U);
		if (d->events[mid].frame < frame){ lo = mid + 1U; }else{ hi = mid; }
	}
	*first = lo;
	while (((lo + n) < d->event_count) && (d->events[lo + n].frame == frame)){ n++; }
	return n;
}

boole match_replay_decode_hash(match_replay_decoder_t const *d, auint frame, uint32 *hash)
{
	auint lo = 0U, hi = d->hash_count;
	while (lo < hi){
		auint mid = lo + ((hi - lo) / 2U);
		if (d->hashes[mid].frame < frame){ lo = mid + 1U; }else{ hi = mid; }
	}
	if ((lo < d->hash_count) && (d->hashes[lo].frame == frame)){
		*hash = d->hashes[lo].hash;
		return TRUE;
	}
	return FALSE;
}

match_replay_repair_t const* match_replay_decode_repair(match_replay_decoder_t const *d, auint frame)
{
	auint i;
	for (i = 0U; i < d->repair_count; i++){
		if (d->repairs[i].frame == frame){ return &d->repairs[i]; }
	}
	return NULL;
}
