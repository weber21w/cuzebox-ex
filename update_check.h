#ifndef UPDATE_CHECK_H
#define UPDATE_CHECK_H

#include "types.h"

/*
** Is a newer CUzeboxEX out? Once per run, a release build (VER_NAME such as
** "v2026.12.12") asks GitHub for the newest published release on a worker
** thread (CheckForUpdates=1, the default). Players can only play lobby matches
** with compatible versions, so an old build is told when there is a new one.
** Development builds ("v2026.12.12-3-gabc1234"), the browser build, headless
** runs and runs started with --no-update-check do not ask.
*/

/* Starts the check if enabled and this build is a release. */
void		update_check_start(boole enabled);
/* Turns the check off for the rest of this run: a check still waiting for
** GitHub is ignored, and a newer release already found is forgotten (no
** message, no INSTALL IT NOW). */
void		update_check_stop(void);
/* Call every frame: says once, as a system message, that a newer release is out. */
void		update_check_tick(void);
/* The newer release's tag, or "" (none, not known yet, not checked, or stopped). */
char const*	update_check_newer(void);
/* This run's check: "off" (not started), "checking", "done" or "stopped". */
char const*	update_check_state(void);

/* For tests and the check itself, no network: */
/* A release name: "v" then dot-separated numbers ("v2026.12.12", "v2026.12.09.3"). */
boole		update_is_release_name(char const* name);
/* Release names compared by their numbers: <0, 0 or >0. Missing parts count as 0. */
int		update_compare_releases(char const* a, char const* b);
/* The tag from a GitHub release JSON ("tag_name"), if it is a sane name. */
boole		remote_release_tag_from_json(char const* json, char* tag, auint tag_size);

#endif
