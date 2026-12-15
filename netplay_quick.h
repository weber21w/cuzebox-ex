#ifndef NETPLAY_QUICK_H
#define NETPLAY_QUICK_H

#include "types.h"

/*
** Quick match through the emulator lobby: joins the match that has waited
** longest on a compatible version, for any game. A match of the loaded game
** goes first; then one whose game the player has (same CRC); then one whose
** game the lobby site's library (remote_roms.h) has in the host's exact build.
** For a game neither has, a player with a game loaded hosts it for the next
** player; one with none joins the longest waiting match and plays the host's
** copy, which the host sends over the match connection (kept in memory only).
** With nobody waiting, it hosts the loaded game.
** Downloads run on a worker thread; netplay_quick_tick(), called every frame
** from the main loop, does the rest.
*/

#define NETPLAY_QUICK_IDLE	0
#define NETPLAY_QUICK_BUSY	1	/* finding a match or getting its game */
#define NETPLAY_QUICK_JOINED	2	/* joining netplay_quick_room() */
#define NETPLAY_QUICK_HOSTING	3	/* nobody was waiting: hosting the loaded game */
#define NETPLAY_QUICK_FAILED	4	/* see netplay_quick_status() */
#define NETPLAY_QUICK_REMATCH	5	/* waiting for the last opponent to come back */

/* Starts a quick match, or with room_code, joins that match, getting its game
** first when needed. FALSE when it cannot start (see netplay_quick_status()). */
boole		netplay_quick_start(char const *lobby_server, char const *room_code);
void		netplay_quick_tick(void);
int		netplay_quick_state(void);
char const*	netplay_quick_status(void);
char const*	netplay_quick_room(void);
/* Seconds since the state or status last changed. */
auint		netplay_quick_age_s(void);
/* Forgets a finished quick match's outcome (not one still running), e.g. once the list is newer. */
void		netplay_quick_clear(void);
/* The game file it loaded (the player's own copy or a download), or "". */
char const*	netplay_quick_rom_path(void);
/* Whether this build can get games from the library. */
boole		netplay_quick_has_library(void);
/* The library's site: https://<lobby host> unless set here ("" restores that).
** FALSE, changing nothing, for an address other than https:// or http:// to this computer. */
boole		netplay_quick_set_library(char const *base_url);
void		netplay_quick_library(char const *lobby_server, char *out, auint out_size);

/*
** Sharing a match replay: uploads a .cmr to the library's site
** (<site>/api/replays) on a worker thread, for a link that plays it in the
** browser emulator on the lobby page. netplay_quick_tick() finishes it and
** copies the link to the clipboard.
*/
#define NETPLAY_SHARE_IDLE	0
#define NETPLAY_SHARE_BUSY	1
#define NETPLAY_SHARE_DONE	2	/* netplay_share_url() is the link */
#define NETPLAY_SHARE_FAILED	3	/* see netplay_share_status() */
/* FALSE when it cannot start (busy, or a build without downloads; see the status). */
boole		netplay_share_replay(char const *lobby_server, char const *path);
int		netplay_share_state(void);
char const*	netplay_share_status(void);
char const*	netplay_share_url(void);

/*
** Rematch: after a match through a relay ends, both players can ask for
** another. The host reopens the same room code, unlisted, with the game it
** has loaded; the guest keeps trying to join that code for a minute. So it
** works whichever of them asks first. netplay_quick_tick() notices matches
** ending and runs the guest's retries.
*/
boole		netplay_quick_rematch(void);
/* Whether a match ended that can be replayed; peer gets the opponent's name
** and why the match ended (either may be NULL). */
boole		netplay_quick_rematch_available(char *peer, auint peer_size, char *why, auint why_size);
/* Forgets the ended match (the player closed the offer). */
void		netplay_quick_rematch_forget(void);

#endif
