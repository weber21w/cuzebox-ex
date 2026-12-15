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

/* Sharing a match replay. */
static struct{
	int	state;
	char	status[192];
	char	url[256];
#ifdef NQ_LIBRARY
	SDL_Thread*	thread;
	SDL_atomic_t	done;
	boole	ok;
	char	base[256];
	char	path[REMOTE_ROMS_PATH_CAP];
	char	wurl[256];
	char	wstatus[192];
#endif
} ns;

int netplay_share_state(void){ return ns.state; }
char const* netplay_share_status(void){ return ns.status; }
char const* netplay_share_url(void){ return ns.url; }

#ifdef NQ_LIBRARY
static int SDLCALL ns_worker(void *arg)
{
	(void)arg;
	ns.ok = remote_replay_share(ns.base, ns.path, ns.wurl, sizeof(ns.wurl), ns.wstatus, sizeof(ns.wstatus));
	SDL_AtomicSet(&ns.done, 1);
	return 0;
}
#endif

boole netplay_share_replay(char const *lobby_server, char const *path)
{
	if (ns.state == NETPLAY_SHARE_BUSY){ return FALSE; }
	ns.url[0] = 0;
	if ((path == NULL) || (path[0] == 0)){
		ns.state = NETPLAY_SHARE_FAILED;
		snprintf(ns.status, sizeof(ns.status), "PICK A MATCH REPLAY TO SHARE");
		return FALSE;
	}
#ifdef NQ_LIBRARY
	netplay_quick_library(lobby_server, ns.base, sizeof(ns.base));
	snprintf(ns.path, sizeof(ns.path), "%s", path);
	ns.wurl[0] = 0;
	ns.wstatus[0] = 0;
	SDL_AtomicSet(&ns.done, 0);
	ns.thread = SDL_CreateThread(ns_worker, "CUzeboxEX share", NULL);
	if (ns.thread == NULL){
		ns.state = NETPLAY_SHARE_FAILED;
		snprintf(ns.status, sizeof(ns.status), "COULD NOT START THE UPLOAD");
		return FALSE;
	}
	ns.state = NETPLAY_SHARE_BUSY;
	snprintf(ns.status, sizeof(ns.status), "SHARING THE REPLAY ON %s", ns.base);
	return TRUE;
#else
	(void)lobby_server;
	ns.state = NETPLAY_SHARE_FAILED;
	snprintf(ns.status, sizeof(ns.status), "THIS BUILD CANNOT SHARE REPLAYS");
	return FALSE;
#endif
}

static void ns_tick(void)
{
#ifdef NQ_LIBRARY
	if ((ns.state != NETPLAY_SHARE_BUSY) || (ns.thread == NULL) || (SDL_AtomicGet(&ns.done) == 0)){ return; }
	SDL_WaitThread(ns.thread, NULL);
	ns.thread = NULL;
	if (!ns.ok){
		ns.state = NETPLAY_SHARE_FAILED;
		snprintf(ns.status, sizeof(ns.status), "COULD NOT SHARE THE REPLAY: %s", ns.wstatus);
		return;
	}
	snprintf(ns.url, sizeof(ns.url), "%s", ns.wurl);
	ns.state = NETPLAY_SHARE_DONE;
	if (SDL_SetClipboardText(ns.url) == 0){
		snprintf(ns.status, sizeof(ns.status), "LINK COPIED: %s", ns.url);
	}else{
		snprintf(ns.status, sizeof(ns.status), "SHARED: %s", ns.url);
	}
	print_message("Netplay: shared the match replay %s: %s\n", ns.path, ns.url);
#endif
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
	netplay_join_any_game(FALSE);
	if (!netplay_lobby_join_match(nq.lobby, nq.room, 0U)){
		nq_set(NETPLAY_QUICK_FAILED, "COULD NOT JOIN ROOM %s", nq.room);
		return FALSE;
	}
	nq_set(NETPLAY_QUICK_JOINED, "JOINING %s'S %s - ROOM %s", e->host_name[0] ? e->host_name : "PLAYER",
	       e->game_title[0] ? e->game_title : "MATCH", nq.room);
	return TRUE;
}

/* Joins match i without its game: the host sends its copy over the match
** connection once connected (netplay.c), kept in memory only. For a game
** that is neither here nor in the library in the host's build. */
static boole nq_join_host_copy(auint i, char const *why)
{
	netplay_relay_room_entry_t const *e = &nq.cand[i];
	snprintf(nq.room, sizeof(nq.room), "%s", e->room_code);
	netplay_join_any_game(TRUE);
	if (!netplay_lobby_join_match(nq.lobby, nq.room, 0U)){
		nq_set(NETPLAY_QUICK_FAILED, "COULD NOT JOIN ROOM %s", nq.room);
		return FALSE;
	}
	nq_set(NETPLAY_QUICK_JOINED, "%s: PLAYING %s'S COPY OF %s - ROOM %s", why,
	       e->host_name[0] ? e->host_name : "THE HOST", e->game_title[0] ? e->game_title : "THE GAME", nq.room);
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

/* The last match played through a relay, for a rematch. */
#define NQ_RM_NONE	0
#define NQ_RM_HOSTING	1	/* reopened the room, waiting for the guest */
#define NQ_RM_JOINING	2	/* trying the host's room every 2 s */
#define NQ_RM_JOIN_S	60	/* for this long */
static struct{
	boole	live;		/* a match is being played */
	boole	avail;		/* one ended and can be replayed */
	boole	host;
	char	server[NETPLAY_RELAY_HOST_LEN + 1U];
	auint	port;
	char	room[NETPLAY_RELAY_ROOM_CODE_LEN + 1U];
	char	peer[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	why[128];
	int	phase;
	time_t	until;
	time_t	next;
} rm;

static char const *nq_rm_peer(void){ return rm.peer[0] ? rm.peer : "THE OTHER PLAYER"; }

/* Notices a relay match starting and ending, and runs a rematch. */
static void nq_rematch_tick(void)
{
	netplay_status_t st;
	time_t now = time(NULL);
	netplay_get_status(&st);
	if (st.session_started && st.relay_mode){
		if (!rm.live){
			rm.live = TRUE;
			rm.avail = FALSE;
			rm.host = (st.mode == NETPLAY_MODE_SERVER) ? TRUE : FALSE;
			snprintf(rm.server, sizeof(rm.server), "%s", st.relay_server_host);
			rm.port = st.relay_server_port;
			snprintf(rm.room, sizeof(rm.room), "%s", st.relay_room_code);
			rm.peer[0] = 0;
		}
		if (st.peer_name[0] != 0) snprintf(rm.peer, sizeof(rm.peer), "%s", st.peer_name);
		if (rm.phase != NQ_RM_NONE){
			rm.phase = NQ_RM_NONE;
			nq_set(NETPLAY_QUICK_JOINED, "REMATCH WITH %s STARTED", nq_rm_peer());
		}
		return;
	}
	if (rm.live && !st.session_started){
		rm.live = FALSE;
		rm.avail = (rm.server[0] != 0) && (rm.room[0] != 0);
		snprintf(rm.why, sizeof(rm.why), "%s", st.notice[0] ? st.notice : (st.compat_reason[0] ? st.compat_reason : "the match ended"));
	}
	if (rm.phase == NQ_RM_HOSTING){
		if (st.connected){
			rm.phase = NQ_RM_NONE;
			nq_set(NETPLAY_QUICK_JOINED, "%s IS BACK - ROOM %s", nq_rm_peer(), rm.room);
		}else if (!st.enabled){
			rm.phase = NQ_RM_NONE;
			nq_set(NETPLAY_QUICK_FAILED, "COULD NOT REOPEN ROOM %s: %s", rm.room, st.notice[0] ? st.notice : "the relay refused it");
		}
	}else if (rm.phase == NQ_RM_JOINING){
		if (st.connected){
			rm.phase = NQ_RM_NONE;
			nq_set(NETPLAY_QUICK_JOINED, "BACK IN %s'S ROOM %s", nq_rm_peer(), rm.room);
		}else if (!st.enabled){
			/* Not open yet (or the last try failed): try again shortly. */
			if (now >= rm.until){
				rm.phase = NQ_RM_NONE;
				nq_set(NETPLAY_QUICK_FAILED, "%s DID NOT REOPEN THE MATCH", nq_rm_peer());
			}else if (now >= rm.next){
				rm.next = now + 2;
				(void)netplay_open_relay_join(rm.server, rm.port, rm.room, 0U);
			}
		}
	}
}

boole netplay_quick_rematch_available(char *peer, auint peer_size, char *why, auint why_size)
{
	if ((peer != NULL) && (peer_size != 0U)) snprintf(peer, peer_size, "%s", nq_rm_peer());
	if ((why != NULL) && (why_size != 0U)) snprintf(why, why_size, "%s", rm.why);
	return rm.avail;
}

void netplay_quick_rematch_forget(void)
{
	rm.avail = FALSE;
}

boole netplay_quick_rematch(void)
{
	netplay_status_t st;
	if (nq.state == NETPLAY_QUICK_BUSY) return FALSE;
	if (!rm.avail){
		nq_set(NETPLAY_QUICK_FAILED, "NO FINISHED MATCH TO PLAY AGAIN");
		return FALSE;
	}
	netplay_get_status(&st);
	if (st.enabled || st.connected){
		nq_set(NETPLAY_QUICK_FAILED, "LEAVE THE CURRENT MATCH FIRST");
		return FALSE;
	}
	snprintf(nq.room, sizeof(nq.room), "%s", rm.room);
	if (rm.host){
		if (!nq_has_rom()){
			nq_set(NETPLAY_QUICK_FAILED, "LOAD THE GAME AGAIN TO HOST THE REMATCH");
			return FALSE;
		}
		/* Unlisted: the room is for the same opponent, not the lobby. */
		if (!netplay_open_relay_host(rm.server, rm.port, 0U, rm.room, FALSE, mainui_get_current_rom_name())){
			nq_set(NETPLAY_QUICK_FAILED, "COULD NOT REOPEN ROOM %s", rm.room);
			return FALSE;
		}
		rm.phase = NQ_RM_HOSTING;
		nq_set(NETPLAY_QUICK_REMATCH, "WAITING FOR %s TO COME BACK - ROOM %s", nq_rm_peer(), rm.room);
	}else{
		rm.phase = NQ_RM_JOINING;
		rm.until = time(NULL) + NQ_RM_JOIN_S;
		rm.next = 0;
		nq_set(NETPLAY_QUICK_REMATCH, "WAITING FOR %s TO REOPEN ROOM %s", nq_rm_peer(), rm.room);
	}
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
	rm.phase = NQ_RM_NONE;   /* a quick match replaces a rematch being set up */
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
	return nq_join_host_copy(0U, "NO COPY HERE");
#endif
}

void netplay_quick_tick(void)
{
#ifdef NQ_LIBRARY
	netplay_relay_room_entry_t const *e;
	uint32 crc = 0U;
#endif
	ns_tick();
	nq_rematch_tick();
#ifdef NQ_LIBRARY
	if ((nq.state != NETPLAY_QUICK_BUSY) || (nq.thread == NULL) || (SDL_AtomicGet(&nq.done) == 0)) return;
	SDL_WaitThread(nq.thread, NULL);
	nq.thread = NULL;
	if (nq.pick < 0){
		/* Neither here nor in the library in the host's build: a player
		 * with a game loaded hosts it; one without plays the host's copy
		 * (the longest waiting match). */
		if (nq.can_host){
			(void)nq_host("NO WAITING GAME YOU CAN GET");
		}else{
			(void)nq_join_host_copy(0U, "NO MATCHING COPY HERE OR IN THE LIBRARY");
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
		/* The library listed it by title only and has another build. */
		(void)nq_join_host_copy((auint)nq.pick, "THE LIBRARY HAS ANOTHER BUILD");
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
	ns_tick();
}

boole netplay_quick_rematch(void)
{
	nq_set(NETPLAY_QUICK_FAILED, "NETPLAY DISABLED AT BUILD TIME");
	return FALSE;
}

boole netplay_quick_rematch_available(char *peer, auint peer_size, char *why, auint why_size)
{
	if ((peer != NULL) && (peer_size != 0U)) peer[0] = 0;
	if ((why != NULL) && (why_size != 0U)) why[0] = 0;
	return FALSE;
}

void netplay_quick_rematch_forget(void)
{
}

#endif
