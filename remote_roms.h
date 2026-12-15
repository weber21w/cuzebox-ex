#ifndef REMOTE_ROMS_H
#define REMOTE_ROMS_H

#include "types.h"

#define REMOTE_ROMS_MAX_GAMES 384U
#define REMOTE_ROMS_STR_CAP   128U
#define REMOTE_ROMS_PATH_CAP  1024U

typedef struct{
	auint	id;
	char	title[REMOTE_ROMS_STR_CAP];
	char	authors[REMOTE_ROMS_STR_CAP];
	char	status[16];
} remote_roms_game_t;

void		remote_roms_init(void);
void		remote_roms_shutdown(void);
void		remote_roms_set_host(char const* host);
char const*	remote_roms_get_host(void);
boole		remote_roms_refresh_list(void);
auint		remote_roms_get_count(void);
boole		remote_roms_get_entry(auint idx, remote_roms_game_t* out);
boole		remote_roms_download_game(auint idx, boole run_after);
boole		remote_roms_download_all(void);
char const*	remote_roms_get_status(void);
char const*	remote_roms_get_last_rom_path(void);

/*
** The game library of a UzeNet site (/api/roms on https://uzenet.us, the
** official ROM set the lobby page also uses), so a lobby match's game can be
** fetched. These make no GUI calls: they may run on a worker thread.
**
** A library is used over https only (redirects included), except on this
** computer (http://localhost, 127.0.0.1 or [::1]), for tests.
*/
#define REMOTE_LIBRARY_MAX		256U
#define REMOTE_LIBRARY_DIR		"uzenet-library"

typedef struct{
	auint	id;
	char	title[96];
	char	file_name[64];
	uint32	file_size;
	char	sha256[65];
	uint32	rom_crc;	/* the .uze header's program CRC, as the lobby names a game; 0 if the site does not list it */
} remote_library_rom_t;

/* TRUE for a library address these may use: https://..., or http:// on this computer. In every build. */
boole		remote_library_url_ok(char const* base_url);
/* Lists the library at base_url ("https://uzenet.us"): the number of games, or -1 (see status). */
int		remote_library_fetch(char const* base_url, remote_library_rom_t* out, auint max, char* status, auint status_size);
/* The entry for a game as the lobby names it (the ROM's title): by title or by file name without its extension, any case; -1 if none. */
int		remote_library_find(remote_library_rom_t const* roms, auint count, char const* title);
/* The entry for a lobby match's game: the one with its CRC; else, when the
** site lists no CRCs, the one with its title. -1 if none; *other_build is set
** when the library has the title only in another build (another CRC). */
int		remote_library_find_game(remote_library_rom_t const* roms, auint count, uint32 crc, char const* title, boole* other_build);
/* A .uze in rom_dir or its uzenet-library folder whose header has this
** program CRC (not 0): the player's own copy of a match's game. */
boole		remote_library_find_local(char const* rom_dir, uint32 crc, char* path, auint path_size);
/* Puts the game in <rom_dir>/uzenet-library/<file name>, downloading it unless an identical copy is there, and checks its size and SHA-256. */
boole		remote_library_download(char const* base_url, remote_library_rom_t const* rom, char const* rom_dir, char* path, auint path_size, char* status, auint status_size);

/* The newest published CUzeboxEX release's tag ("v2026.12.12"), from GitHub
** over https. FALSE when it cannot be found out (no network, a build without
** downloads). No GUI calls: may run on a worker thread. */
#define REMOTE_RELEASES_API	"https://api.github.com/repos/weber21w/cuzebox-ex/releases/latest"
#define REMOTE_RELEASES_PAGE	"https://github.com/weber21w/cuzebox-ex/releases/latest"
boole		remote_latest_release(char* tag, auint tag_size);
/* A release file: downloads url (https only, redirects included) to path.
** FALSE without downloads. No GUI calls. */
#define REMOTE_RELEASES_DOWNLOAD	"https://github.com/weber21w/cuzebox-ex/releases/download"
boole		remote_download_https(char const* url, char const* path);
/* The SHA-256 of a file as 64 lower-case hex digits; FALSE if unreadable or in a build without downloads. */
boole		remote_sha256_file(char const* path, char hash[65]);

/* Shares a match replay (.cmr) on a UzeNet site: uploads it to
** <base_url>/api/replays (an address remote_library_url_ok() takes) and puts
** the address to watch it at in url ("https://uzenet.us/emu_lobby/?replay=...").
** FALSE with the reason in status, also in a build without downloads.
** No GUI calls: may run on a worker thread. */
#define REMOTE_REPLAY_MAX_BYTES	(4UL * 1024UL * 1024UL)
boole		remote_replay_share(char const* base_url, char const* path, char* url, auint url_size, char* status, auint status_size);

#endif
