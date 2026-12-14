/*
** Match replays (.cmr): a netplay match as its shared start state and every
** frame's final inputs. Playing it back runs the same frames again, the way
** both players' emulators ran them. The same records stream to spectators.
**
** The encoder turns frames into bytes and the decoder turns bytes, which can
** arrive a piece at a time, back into frames. Neither touches the emulator.
** Format: documentation/match-replay-format.md.
*/
#ifndef MATCH_REPLAY_H
#define MATCH_REPLAY_H

#include "types.h"
#include "rollback.h"
#include "netplay_host.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MATCH_REPLAY_EXT          ".cmr"
#define MATCH_REPLAY_VERSION      1U
#define MATCH_REPLAY_HEADER_SIZE  4544U
#define MATCH_REPLAY_PLAYERS      ROLLBACK_MAX_PLAYERS
#define MATCH_REPLAY_VERSION_LEN  32U
#define MATCH_REPLAY_ROM_LEN      64U
#define MATCH_REPLAY_NAME_LEN     16U
/* A guest's repair state is a save state: generous, but bounded. */
#define MATCH_REPLAY_REPAIR_MAX   (32UL * 1024UL * 1024UL)

/* Results a game reports at the end of a match (see hex-hints.md). */
#define MATCH_REPLAY_RESULT_NONE  0U
#define MATCH_REPLAY_RESULT_P1    1U
#define MATCH_REPLAY_RESULT_P2    2U
#define MATCH_REPLAY_RESULT_DRAW  3U

typedef struct{
	char	emu_version[MATCH_REPLAY_VERSION_LEN];	/* netplay version name: release+key */
	uint32	rom_crc;
	uint32	rom_size;
	char	rom_name[MATCH_REPLAY_ROM_LEN];		/* the game's file name */
	auint	players;				/* 1..8: inputs per frame */
	uint32	recorder_mask;				/* players who recorded it; 0 for a spectator */
	uint32	start_time;				/* Unix time, seconds */
	char	names[MATCH_REPLAY_PLAYERS][MATCH_REPLAY_NAME_LEN];
	uint8	packet_bits[MATCH_REPLAY_PLAYERS];	/* 16 or 32 */
	uint8	start_state[NETPLAY_START_STATE_SIZE];
	uint8	start_reply[NETPLAY_START_REPLY_SIZE];	/* the SD card files both players had */
} match_replay_header_t;

/* Growing byte buffer. */
typedef struct{
	uint8	*data;
	auint	size;
	auint	cap;
	boole	failed;		/* out of memory: the contents are incomplete */
} match_replay_buf_t;

void	match_replay_buf_free(match_replay_buf_t *b);
void	match_replay_buf_clear(match_replay_buf_t *b);
void	match_replay_buf_add(match_replay_buf_t *b, void const *data, auint size);

void	match_replay_header_encode(match_replay_header_t const *h, uint8 *out);
/* NULL, or why these bytes are no replay this version can play. */
char const* match_replay_header_decode(uint8 const *in, auint size, match_replay_header_t *h);

typedef struct{
	auint	players;
	uint32	prev[MATCH_REPLAY_PLAYERS];
	auint	repeat;		/* frames like the one before, not written yet */
	auint	frames;
} match_replay_encoder_t;

void	match_replay_encode_begin(match_replay_encoder_t *e, auint players);
/* One frame: each player's buttons and the frame's device events. */
void	match_replay_encode_frame(match_replay_encoder_t *e, match_replay_buf_t *out,
		uint32 const *buttons, rollback_device_event_t const *events, auint event_count);
/* The host's fingerprint of the machine at the start of a frame. */
void	match_replay_encode_hash(match_replay_encoder_t *e, match_replay_buf_t *out, auint frame, uint32 hash);
/* A guest took the host's state at the start of this frame. */
void	match_replay_encode_repair(match_replay_encoder_t *e, match_replay_buf_t *out, auint frame, uint8 const *data, auint size);
void	match_replay_encode_result(match_replay_encoder_t *e, match_replay_buf_t *out, auint frame, auint result);
/* Writes out repeated frames held back, so the bytes so far cover every frame. */
void	match_replay_encode_flush(match_replay_encoder_t *e, match_replay_buf_t *out);
void	match_replay_encode_end(match_replay_encoder_t *e, match_replay_buf_t *out);

typedef struct{
	auint	frame;
	rollback_device_event_t ev;
} match_replay_event_t;

typedef struct{
	auint	frame;
	uint32	hash;
} match_replay_hash_t;

typedef struct{
	auint	frame;
	auint	size;
	uint8	*data;
} match_replay_repair_t;

typedef struct{
	boole	have_header;
	match_replay_header_t header;
	char const *error;	/* set once: the rest is not decoded */
	boole	ended;
	auint	end_frames;
	/* Frames decoded so far: buttons[frame * players + player]. */
	auint	frames;
	uint32	*buttons;
	auint	buttons_cap;
	match_replay_event_t *events;	/* in frame order */
	auint	event_count, event_cap;
	match_replay_hash_t *hashes;
	auint	hash_count, hash_cap;
	match_replay_repair_t *repairs;
	auint	repair_count, repair_cap;
	auint	result;
	auint	result_frame;
	/* Bytes not decoded yet: an incomplete record. */
	match_replay_buf_t pending;
	auint	pending_events;	/* events read for the next frame */
} match_replay_decoder_t;

void	match_replay_decode_init(match_replay_decoder_t *d);
void	match_replay_decode_free(match_replay_decoder_t *d);
/* Decodes more bytes. FALSE once the stream is broken (see error). */
boole	match_replay_decode_feed(match_replay_decoder_t *d, uint8 const *data, auint size);
/* A frame's events: the first index and how many. */
auint	match_replay_decode_events(match_replay_decoder_t const *d, auint frame, auint *first);
/* The recorded fingerprint for a frame, if there is one. */
boole	match_replay_decode_hash(match_replay_decoder_t const *d, auint frame, uint32 *hash);
match_replay_repair_t const* match_replay_decode_repair(match_replay_decoder_t const *d, auint frame);

#ifdef __cplusplus
}
#endif

#endif
