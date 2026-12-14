#include "update_check.h"

#include "remote_roms.h"

#ifndef VER_NAME	/* given by the Makefile */
#define VER_NAME "unknown"
#endif

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef UPDATE_CHECK_NO_THREAD
#include <SDL2/SDL.h>
#include "mainui.h"
#endif

boole update_is_release_name(char const* name)
{
	boole digit = FALSE;
	if ((name == NULL) || (name[0] != 'v')){ return FALSE; }
	for (name++; *name != 0; name++){
		if (isdigit((unsigned char)*name)){ digit = TRUE; continue; }
		if ((*name == '.') && digit){ digit = FALSE; continue; }
		return FALSE;
	}
	return digit;
}

int update_compare_releases(char const* a, char const* b)
{
	if ((a == NULL) || (b == NULL)){ return 0; }
	if (*a == 'v'){ a++; }
	if (*b == 'v'){ b++; }
	while ((*a != 0) || (*b != 0)){
		unsigned long x = 0UL, y = 0UL;
		while (isdigit((unsigned char)*a)){ x = (x * 10UL) + (unsigned long)(*a++ - '0'); }
		while (isdigit((unsigned char)*b)){ y = (y * 10UL) + (unsigned long)(*b++ - '0'); }
		if (x != y){ return (x < y) ? -1 : 1; }
		if (*a == '.'){ a++; }
		if (*b == '.'){ b++; }
	}
	return 0;
}

boole remote_release_tag_from_json(char const* json, char* tag, auint tag_size)
{
	char const* p;
	auint n = 0U;
	if ((tag == NULL) || (tag_size == 0U)){ return FALSE; }
	tag[0] = 0;
	if (json == NULL){ return FALSE; }
	p = strstr(json, "\"tag_name\"");
	if (p == NULL){ return FALSE; }
	p += 10;
	while ((*p == ' ') || (*p == '\t') || (*p == '\r') || (*p == '\n')){ p++; }
	if (*p++ != ':'){ return FALSE; }
	while ((*p == ' ') || (*p == '\t') || (*p == '\r') || (*p == '\n')){ p++; }
	if (*p++ != '"'){ return FALSE; }
	while ((*p != '"') && (*p != 0)){
		char c = *p++;
		if (!(isalnum((unsigned char)c) || (c == '.') || (c == '-') || (c == '_'))){ tag[0] = 0; return FALSE; }
		if (n + 1U >= tag_size){ tag[0] = 0; return FALSE; }
		tag[n++] = c;
	}
	tag[n] = 0;
	if ((*p != '"') || (n == 0U)){ tag[0] = 0; return FALSE; }
	return TRUE;
}

#ifndef UPDATE_CHECK_NO_THREAD

static struct{
	SDL_Thread*	thread;
	SDL_atomic_t	done;
	boole		told;
	boole		stopped;
	char		tag[64];	/* written by the worker before done is set */
	char		newer[64];
} uc;

static int uc_worker(void* arg)
{
	(void)arg;
	if (!remote_latest_release(uc.tag, sizeof(uc.tag))){ uc.tag[0] = 0; }
	SDL_AtomicSet(&uc.done, 1);
	return 0;
}

void update_check_start(boole enabled)
{
#if defined(TARGET_EMSCRIPTEN)
	(void)enabled;	/* the lobby site installs the current browser build */
#else
	if (!enabled || uc.stopped || (uc.thread != NULL) || !update_is_release_name(VER_NAME)){ return; }
	SDL_AtomicSet(&uc.done, 0);
	uc.thread = SDL_CreateThread(uc_worker, "CUzeboxEX update check", NULL);
#endif
}

void update_check_tick(void)
{
	if ((uc.thread == NULL) || uc.told || (SDL_AtomicGet(&uc.done) == 0)){ return; }
	uc.told = TRUE;
	SDL_WaitThread(uc.thread, NULL);
	if (!uc.stopped && update_is_release_name(uc.tag) && (update_compare_releases(uc.tag, VER_NAME) > 0)){
		strncpy(uc.newer, uc.tag, sizeof(uc.newer) - 1U);
		uc.newer[sizeof(uc.newer) - 1U] = 0;
		mainui_system_message("CUEX %s IS OUT (THIS IS %s): GET IT IN CONFIG > GUI", uc.newer, VER_NAME);
		printf("CUzeboxEX %s is out (this is %s): %s\n", uc.newer, VER_NAME, REMOTE_RELEASES_PAGE);
		fflush(stdout);
	}
}

void update_check_stop(void)
{
	uc.stopped = TRUE;
	uc.newer[0] = 0;
}

char const* update_check_newer(void)
{
	return uc.newer;
}

char const* update_check_state(void)
{
	if (uc.stopped){ return "stopped"; }
	if (uc.thread == NULL){ return "off"; }
	return uc.told ? "done" : "checking";
}

#endif
