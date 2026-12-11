#ifndef NETPLAY_QUICK_H
#define NETPLAY_QUICK_H

#include "types.h"

/*
** Quick match through the emulator lobby: joins the match that has waited
** longest on this version, for any game. A match of the loaded game goes
** first; for another game the emulator gets it from the lobby site's game
** library (remote_roms.h), loads it and checks it is the host's build before
** joining. With nobody waiting, it hosts the loaded game for the next player.
** Downloads run on a worker thread; netplay_quick_tick(), called every frame
** from the main loop, does the rest.
*/

#define NETPLAY_QUICK_IDLE	0
#define NETPLAY_QUICK_BUSY	1	/* finding a match or getting its game */
#define NETPLAY_QUICK_JOINED	2	/* joining netplay_quick_room() */
#define NETPLAY_QUICK_HOSTING	3	/* nobody was waiting: hosting the loaded game */
#define NETPLAY_QUICK_FAILED	4	/* see netplay_quick_status() */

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

#endif
