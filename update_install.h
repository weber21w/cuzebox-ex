#ifndef UPDATE_INSTALL_H
#define UPDATE_INSTALL_H

#include "types.h"

/*
** Installing a newer release in place, from the GitHub release the update
** check found: the package is downloaded over https, checked against the
** release's SHA256SUMS file, and swapped in.
**
** - Linux AppImage: the AppImage file ($APPIMAGE) is replaced.
** - Windows package (portable folder): the program files are replaced; the
**   player's config.cfg and theme files are kept, and so is everything the
**   package does not contain (ROMs, saves, screenshots). Replaced files are
**   left as *.old and removed at the next start.
** Other builds (macOS, a Linux tarball, the browser, handhelds) open the
** release page instead.
*/

/* The package this build would install ("CUEX-linux-x86_64.AppImage"), or NULL. */
char const*	update_install_asset(void);
/* The SHA256SUMS file listing it ("CUEX-linux-x86_64-SHA256SUMS.txt"), or NULL. */
char const*	update_install_sums(void);
/* The hash text lists for name ("<64 hex>  <name>" lines), in hash; FALSE if none. */
boole		update_sums_find(char const* text, char const* name, char hash[65]);
/* Whether a Windows package file at rel (forward slashes, from the package's
** top folder) is kept when the installed folder already has it. */
boole		update_install_keep_existing(char const* rel);

#ifndef UPDATE_CHECK_NO_THREAD
enum{
	UPDATE_INSTALL_IDLE,
	UPDATE_INSTALL_WORKING,
	UPDATE_INSTALL_DONE,	/* installed: restart to use it */
	UPDATE_INSTALL_FAILED
};
/* Whether this copy can update itself (a package it knows, a place it may write). */
boole		update_install_supported(void);
/* Starts installing release tag (from the update check) in the background. */
void		update_install_start(char const* tag);
/* UPDATE_INSTALL_*, and a line for the player in msg. */
int		update_install_status(char* msg, auint msg_size);
/* Remembered at start, to start the new version the same way. */
void		update_install_set_args(int argc, char** argv);
/* After an install: the next exit starts the new version. */
void		update_install_request_restart(void);
/* At the end of main: starts the new version if asked to. */
void		update_install_relaunch_if_requested(void);
/* At start: removes what an earlier Windows update left (*.old files). */
void		update_install_cleanup(void);
#endif

#endif
