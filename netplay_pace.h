#ifndef NETPLAY_PACE_H
#define NETPLAY_PACE_H

#include "types.h"

/*
** Keeps netplay peers on the same frame: the one ahead is slowed a little, so
** it does not have to guess the other's inputs and rewind.
**
** Each peer measures its lead from the frame numbers it receives. Delays make
** both measurements wrong by about the same amount, so half of the difference
** of the two leads is used, which cancels that.
*/

typedef struct{
	boole	valid;
	uint32	frame;       /* Local frame */
	uint32	peer_frame;  /* Newest frame known of the peer (24 bits) */
	uint32	peer_ms;     /* When that arrived */
	int	peer_lead;   /* The peer's own measurement, in 1/4 frames */
	int	lead;        /* Averaged local lead, in 1/256 frames */
	int	carry;       /* Delay not yet returned, in 1/64 ms */
} netplay_pace_t;

#define NETPLAY_PACE_SLACK	128	/* Lead left alone, in 1/256 frames */
#define NETPLAY_PACE_LIMIT	512	/* Most delay per frame, in 1/64 ms */

/* Frame and lead, as sent along with inputs */
static inline uint32 netplay_pace_word(netplay_pace_t const *p)
{
	int lead = p->lead / 64;
	if (lead > 127){ lead = 127; }
	if (lead < -127){ lead = -127; }
	return ((uint32)(p->frame & 0xFFFFFFU) << 8) | ((uint32)lead & 0xFFU);
}

static inline void netplay_pace_receive(netplay_pace_t *p, uint32 word, uint32 now_ms)
{
	uint32 frame = word >> 8;
	uint32 ahead = (frame - p->peer_frame) & 0xFFFFFFU;
	if (p->valid && ((ahead == 0U) || (ahead >= 0x800000U))){ return; }
	p->valid = TRUE;
	p->peer_frame = frame;
	p->peer_ms = now_ms;
	p->peer_lead = (int)(word & 0xFFU);
	if (p->peer_lead >= 128){ p->peer_lead -= 256; }
}

/* Call once for each frame. Returns the milliseconds to slow it by. */
static inline auint netplay_pace_step(netplay_pace_t *p, auint frame, uint32 now_ms, uint32 ping_ms)
{
	uint32 age;
	int raw;
	int over;
	auint ms;

	p->frame = (uint32)frame;
	if (!p->valid){ return 0U; }
	age = now_ms - p->peer_ms;
	if (age > 200U){ age = 200U; }
	if (ping_ms > 400U){ ping_ms = 400U; }
	raw = (int)(((uint32)frame - p->peer_frame) & 0xFFFFFFU);
	if (raw >= 0x800000){ raw -= 0x1000000; }
	if (raw > 60){ raw = 60; }
	if (raw < -60){ raw = -60; }
	/* The peer went on at 60 frames a second since it sent that frame. */
	raw = (raw * 256) - (int)(((age + (ping_ms / 2U)) * 256U * 60U) / 1000U);
	p->lead += (raw - p->lead) / 8;

	over = ((p->lead - (p->peer_lead * 64)) / 2) - NETPLAY_PACE_SLACK;
	if (over <= 0){ p->carry = 0; return 0U; }
	if (over > NETPLAY_PACE_LIMIT){ over = NETPLAY_PACE_LIMIT; }
	p->carry += over;
	ms = (auint)(p->carry / 64);
	p->carry %= 64;
	return ms;
}

#endif
