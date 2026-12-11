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
** fetched. These make no GUI calls and keep no shared state: they may run on
** a worker thread.
*/
#define REMOTE_LIBRARY_MAX		256U
#define REMOTE_LIBRARY_DIR		"uzenet-library"

typedef struct{
	auint	id;
	char	title[96];
	char	file_name[64];
	uint32	file_size;
	char	sha256[65];
} remote_library_rom_t;

/* Lists the library at base_url ("https://uzenet.us"): the number of games, or -1 (see status). */
int		remote_library_fetch(char const* base_url, remote_library_rom_t* out, auint max, char* status, auint status_size);
/* The entry for a game as the lobby names it (the ROM's title): by title or by file name without its extension, any case; -1 if none. */
int		remote_library_find(remote_library_rom_t const* roms, auint count, char const* title);
/* Puts the game in <rom_dir>/uzenet-library/<file name>, downloading it unless an identical copy is there, and checks its size and SHA-256. */
boole		remote_library_download(char const* base_url, remote_library_rom_t const* rom, char const* rom_dir, char* path, auint path_size, char* status, auint status_size);

#endif
