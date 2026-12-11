#include "netplay_quick.h"

#include "netplay.h"
#include "mainui.h"
#include "remote_roms.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#if defined(ENABLE_NETPLAY) && defined(ENABLE_REMOTE_ROMS)
#include <SDL2/SDL.h>
#define NQ_LIBRARY 1
#endif

static struct{
	int	state;
	char	status[192];
	time_t	changed;
	char	lobby[NETPLAY_RELAY_HOST_LEN + 1U];
	char	room[NETPLAY_RELAY_ROOM_CODE_LEN + 1U];
	char	rom_path[REMOTE_ROMS_PATH_CAP];
	char	library[256];		/* set for tests; else https://<lobby host> */
	netplay_relay_room_entry_t	cand[NETPLAY_LOBBY_LIST_MAX];	/* waiting matches, oldest first */
	auint	ncand;
	boole	can_host;		/* none of them can be had: host the loaded game */
#ifdef NQ_LIBRARY
	/* The worker's: set before it starts, read back once done is 1. */
	SDL_Thread*	thread;
	SDL_atomic_t	done;
	char	base[256];
	char	rom_dir[REMOTE_ROMS_PATH_CAP];
	int	pick;			/* the match whose game it got, or -1 */
	char	path[REMOTE_ROMS_PATH_CAP];
	char	wstatus[192];
	remote_library_rom_t	lib[REMOTE_LIBRARY_MAX];
#endif
} nq;

static void nq_set(int state, char const *fmt, ...)
{
	va_list ap;
	nq.state = state;
	nq.changed = time(NULL);
	va_start(ap, fmt);
	vsnprintf(nq.status, sizeof(nq.status), fmt, ap);
	va_end(ap);
}

int netplay_quick_state(void){ return nq.state; }
char const* netplay_quick_status(void){ return nq.status; }
char const* netplay_quick_room(void){ return nq.room; }
char const* netplay_quick_rom_path(void){ return nq.rom_path; }

void netplay_quick_clear(void)
{
	if (nq.state != NETPLAY_QUICK_BUSY){
		nq.state = NETPLAY_QUICK_IDLE;
		nq.status[0] = 0;
	}
}

auint netplay_quick_age_s(void)
{
	time_t now = time(NULL);
	return (now > nq.changed) ? (auint)(now - nq.changed) : 0U;
}

boole netplay_quick_has_library(void)
{
#ifdef NQ_LIBRARY
	return TRUE;
#else
	return FALSE;
#endif
}

boole netplay_quick_set_library(char const *base_url)
{
	size_t n;
	if ((base_url != NULL) && (base_url[0] != 0) && !remote_library_url_ok(base_url)){
		return FALSE;   /* https only, but for this computer */
	}
	snprintf(nq.library, sizeof(nq.library), "%s", (base_url != NULL) ? base_url : "");
	n = strlen(nq.library);
	while ((n > 0U) && (nq.library[n - 1U] == '/')){ nq.library[--n] = 0; }
	return TRUE;
}

void netplay_quick_library(char const *lobby_server, char *out, auint out_size)
{
	char host[NETPLAY_RELAY_HOST_LEN + 1U];
	if ((out == NULL) || (out_size == 0U)) return;
	if (nq.library[0] != 0){
		snprintf(out, out_size, "%s", nq.library);
		return;
	}
	if (!netplay_parse_server(((lobby_server != NULL) && (lobby_server[0] != 0)) ? lobby_server : NETPLAY_LOBBY_SERVER_DEFAULT,
	                          NETPLAY_LOBBY_PORT_DEFAULT, host, sizeof(host), NULL)){
		snprintf(host, sizeof(host), "%s", NETPLAY_LOBBY_SERVER_DEFAULT);
	}
	snprintf(out, out_size, (strchr(host, ':') != NULL) ? "https://[%s]" : "https://%s", host);
}

#ifdef ENABLE_NETPLAY

/* A game, not the built-in bootloader the emulator runs without one. */
static boole nq_has_rom(void)
{
	char const *name = mainui_get_current_rom_name();
	return ((name != NULL) && (strcmp(name, "(no ROM loaded)") != 0) && (strcmp(name, "Built-in Bootloader") != 0)) ? TRUE : FALSE;
}

static boole nq_join(auint i)
{
	netplay_relay_room_entry_t const *e = &nq.cand[i];
	snprintf(nq.room, sizeof(nq.room), "%s", e->room_code);
	if (!netplay_lobby_join_match(nq.lobby, nq.room, 0U)){
		nq_set(NETPLAY_QUICK_FAILED, "COULD NOT JOIN ROOM %s", nq.room);
		return FALSE;
	}
	nq_set(NETPLAY_QUICK_JOINED, "JOINING %s'S %s - ROOM %s", e->host_name[0] ? e->host_name : "PLAYER",
	       e->game_title[0] ? e->game_title : "MATCH", nq.room);
	return TRUE;
}

/* Puts the loaded game up, listed, for the next player; why says why. */
static boole nq_host(char const *why)
{
	if (!netplay_lobby_host_match(nq.lobby, 0U, TRUE, mainui_get_current_rom_name())){
		nq_set(NETPLAY_QUICK_FAILED, "COULD NOT OPEN A MATCH ON %s", nq.lobby);
		return FALSE;
	}
	nq_set(NETPLAY_QUICK_HOSTING, "%s: HOSTING %s", why, mainui_get_current_rom_name());
	return TRUE;
}

#ifdef NQ_LIBRARY
/* Picks a waiting match this player can get the game of, and gets it:
**  1. the player's own copy of any waiting game (same CRC) in the ROM folder
**     or its uzenet-library folder: nothing to download;
**  2. else the library, oldest match first. A game it does not have, has only
**     in another build, or that fails to download moves on to the next match. */
static int SDLCALL nq_worker(void *arg)
{
	int n;
	int other = -1;		/* a match whose game the library has in another build */
	boole listed = FALSE;
	auint i;
	(void)arg;
	nq.pick = -1;
	for (i = 0U; i < nq.ncand; ++i){
		if (remote_library_find_local(nq.rom_dir, nq.cand[i].rom_crc, nq.path, sizeof(nq.path))){
			nq.pick = (int)i;
			SDL_AtomicSet(&nq.done, 1);
			return 0;
		}
	}
	n = remote_library_fetch(nq.base, nq.lib, REMOTE_LIBRARY_MAX, nq.wstatus, sizeof(nq.wstatus));
	for (i = 0U; (n >= 0) && (i < nq.ncand); ++i){
		boole other_build = FALSE;
		int k = remote_library_find_game(nq.lib, (auint)n, nq.cand[i].rom_crc, nq.cand[i].game_title, &other_build);
		if (other_build && (other < 0)) other = (int)i;
		if (k < 0) continue;
		listed = TRUE;
		if (remote_library_download(nq.base, &nq.lib[k], nq.rom_dir, nq.path, sizeof(nq.path), nq.wstatus, sizeof(nq.wstatus))){
			nq.pick = (int)i;
			break;
		}
		/* wstatus says why; the next match may still work */
	}
	if ((n >= 0) && !listed){
		netplay_relay_room_entry_t const *e = &nq.cand[(other >= 0) ? other : 0];
		if (other >= 0){
			snprintf(nq.wstatus, sizeof(nq.wstatus), "THE LIBRARY HAS ANOTHER BUILD OF %s THAN %s: LOAD THEIR VERSION TO PLAY",
			         e->game_title[0] ? e->game_title : "THE GAME", e->host_name[0] ? e->host_name : "THE HOST");
		}else{
			snprintf(nq.wstatus, sizeof(nq.wstatus), "NOT IN THE GAME LIBRARY: LOAD YOUR COPY OF %s TO PLAY %s",
			         e->game_title[0] ? e->game_title : "THE HOST'S GAME", e->host_name[0] ? e->host_name : "THE HOST");
		}
	}
	SDL_AtomicSet(&nq.done, 1);
	return 0;
}
#endif

boole netplay_quick_start(char const *lobby_server, char const *room_code)
{
	netplay_relay_room_entry_t entries[NETPLAY_LOBBY_LIST_MAX];
	netplay_status_t st;
	auint count = 0U;
	auint total = 0U;
	uint32 crc = 0U;
	char status[128];
	if (nq.state == NETPLAY_QUICK_BUSY){
		return FALSE;   /* the status says what it is doing */
	}
	snprintf(nq.lobby, sizeof(nq.lobby), "%s", ((lobby_server != NULL) && (lobby_server[0] != 0)) ? lobby_server : NETPLAY_LOBBY_SERVER_DEFAULT);
	nq.room[0] = 0;
	nq.rom_path[0] = 0;
	nq.ncand = 0U;
	netplay_get_status(&st);
	if (st.enabled || st.connected || st.session_started){
		nq_set(NETPLAY_QUICK_FAILED, "LEAVE THE CURRENT MATCH FIRST");
		return FALSE;
	}
	status[0] = 0;
	if (!netplay_lobby_fetch_matches(nq.lobby, 0U, entries, NETPLAY_LOBBY_LIST_MAX, &count, &total, status, sizeof(status))){
		nq_set(NETPLAY_QUICK_FAILED, "%s", status[0] ? status : "COULD NOT REACH THE LOBBY");
		return FALSE;
	}
	for (auint i = 0U; i < count; ++i){
		if (entries[i].in_progress) continue;
		if ((room_code != NULL) && (room_code[0] != 0) && (strcasecmp(entries[i].room_code, room_code) != 0)) continue;
		nq.cand[nq.ncand++] = entries[i];
	}
	if (nq.ncand == 0U){
		if ((room_code != NULL) && (room_code[0] != 0)){
			nq_set(NETPLAY_QUICK_FAILED, "ROOM %s IS NOT WAITING FOR A PLAYER ON CUEX %s", room_code, VER_NAME);
			return FALSE;
		}
		if (!nq_has_rom()){
			nq_set(NETPLAY_QUICK_FAILED, "NOBODY IS WAITING. LOAD A GAME, THEN QUICK MATCH HOSTS IT.");
			return FALSE;
		}
		return nq_host("NOBODY WAS WAITING");
	}
	/* A match of the loaded game needs no download. */
	if (nq_has_rom()) netplay_get_local_identity(&crc, NULL, NULL, NULL, NULL);
	for (auint i = 0U; i < nq.ncand; ++i){
		if ((crc != 0U) && (nq.cand[i].rom_crc == crc)) return nq_join(i);
	}
	/* If no waiting game can be had, the loaded one goes up instead (not for a room code given). */
	nq.can_host = (((room_code == NULL) || (room_code[0] == 0)) && nq_has_rom()) ? TRUE : FALSE;
#ifdef NQ_LIBRARY
	netplay_quick_library(nq.lobby, nq.base, sizeof(nq.base));
	snprintf(nq.rom_dir, sizeof(nq.rom_dir), "%s", mainui_get_rom_path() ? mainui_get_rom_path() : "");
	nq.path[0] = 0;
	nq.wstatus[0] = 0;
	SDL_AtomicSet(&nq.done, 0);
	nq.thread = SDL_CreateThread(nq_worker, "CUzeboxEX library", NULL);
	if (nq.thread == NULL){
		nq_set(NETPLAY_QUICK_FAILED, "COULD NOT START THE DOWNLOAD");
		return FALSE;
	}
	if (nq.ncand == 1U){
		nq_set(NETPLAY_QUICK_BUSY, "GETTING %s", nq.cand[0].game_title);
	}else{
		nq_set(NETPLAY_QUICK_BUSY, "LOOKING FOR A WAITING GAME YOU CAN GET");
	}
	return TRUE;
#else
	if (nq.can_host) return nq_host("NO WAITING GAME IS LOADED HERE");
	nq_set(NETPLAY_QUICK_FAILED, "LOAD %s TO PLAY %s", nq.cand[0].game_title[0] ? nq.cand[0].game_title : "THE HOST'S GAME",
	       nq.cand[0].host_name[0] ? nq.cand[0].host_name : "THE HOST");
	return FALSE;
#endif
}

void netplay_quick_tick(void)
{
#ifdef NQ_LIBRARY
	netplay_relay_room_entry_t const *e;
	uint32 crc = 0U;
	if ((nq.state != NETPLAY_QUICK_BUSY) || (nq.thread == NULL) || (SDL_AtomicGet(&nq.done) == 0)) return;
	SDL_WaitThread(nq.thread, NULL);
	nq.thread = NULL;
	if (nq.pick < 0){
		if (nq.can_host){
			(void)nq_host("NO WAITING GAME YOU CAN GET");
		}else{
			nq_set(NETPLAY_QUICK_FAILED, "%s", nq.wstatus);
		}
		return;
	}
	e = &nq.cand[nq.pick];
	if (!mainui_load_rom_file(nq.path)){
		nq_set(NETPLAY_QUICK_FAILED, "COULD NOT LOAD %s", nq.path);
		return;
	}
	snprintf(nq.rom_path, sizeof(nq.rom_path), "%s", nq.path);
	netplay_get_local_identity(&crc, NULL, NULL, NULL, NULL);
	if (crc != e->rom_crc){
		nq_set(NETPLAY_QUICK_FAILED, "THE LIBRARY HAS ANOTHER BUILD OF %s THAN %s (CRC %08X, NOT %08X)",
		       e->game_title, e->host_name[0] ? e->host_name : "THE HOST", (unsigned)crc, (unsigned)e->rom_crc);
		return;
	}
	(void)nq_join((auint)nq.pick);
#endif
}

#else

boole netplay_quick_start(char const *lobby_server, char const *room_code)
{
	(void)lobby_server;
	(void)room_code;
	nq_set(NETPLAY_QUICK_FAILED, "NETPLAY DISABLED AT BUILD TIME");
	return FALSE;
}

void netplay_quick_tick(void)
{
}

#endif
