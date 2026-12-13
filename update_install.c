#include "update_install.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define UI_WINDOWS 1
#else
#include <strings.h>
#endif

/* ---- the package and its hash: no system calls, tested on any machine ---- */

char const* update_install_asset(void)
{
#if defined(TARGET_EMSCRIPTEN) || defined(TARGET_RGB30) || defined(TARGET_PORTMASTER) || defined(__APPLE__) || defined(USE_SDL1)
	return NULL;
#elif defined(UI_WINDOWS)
#if defined(__x86_64__) || defined(_M_X64)
	return "CUEX-windows-x86_64.zip";
#else
	return NULL;
#endif
#elif defined(__linux__)
	char const* image = getenv("APPIMAGE");
	if ((image == NULL) || (image[0] == 0)){ return NULL; }	/* a tarball or a source build */
#if defined(__x86_64__)
	return "CUEX-linux-x86_64.AppImage";
#elif defined(__aarch64__)
	return "CUEX-linux-aarch64.AppImage";
#else
	return NULL;
#endif
#else
	return NULL;
#endif
}

char const* update_install_sums(void)
{
	static char sums[64];
	char const* asset = update_install_asset();
	char const* dot;
	if (asset == NULL){ return NULL; }
	dot = strrchr(asset, '.');
	snprintf(sums, sizeof(sums), "%.*s-SHA256SUMS.txt", (int)(dot - asset), asset);
	return sums;
}

boole update_sums_find(char const* text, char const* name, char hash[65])
{
	size_t name_len;
	if (hash != NULL){ hash[0] = 0; }
	if ((text == NULL) || (name == NULL) || (hash == NULL) || (name[0] == 0)){ return FALSE; }
	name_len = strlen(name);
	while (*text != 0){
		char const* line = text;
		char const* end = strchr(line, '\n');
		char const* p = line;
		int i;
		if (end == NULL){ end = line + strlen(line); }
		text = (*end != 0) ? (end + 1) : end;
		for (i = 0; i < 64; i++){
			if (!isxdigit((unsigned char)p[i])){ break; }
		}
		if (i != 64){ continue; }
		p += 64;
		if ((*p != ' ') && (*p != '\t')){ continue; }
		while ((*p == ' ') || (*p == '\t')){ p++; }
		if (*p == '*'){ p++; }	/* sha256sum's binary mode */
		if ((end > p) && (end[-1] == '\r')){ end--; }
		if (((size_t)(end - p) != name_len) || (memcmp(p, name, name_len) != 0)){ continue; }
		for (i = 0; i < 64; i++){ hash[i] = (char)tolower((unsigned char)line[i]); }
		hash[64] = 0;
		return TRUE;
	}
	return FALSE;
}

boole update_install_keep_existing(char const* rel)
{
	/* The player's settings and themes: a package carries only defaults. */
	if (rel == NULL){ return TRUE; }
#if defined(UI_WINDOWS)
	if (_stricmp(rel, "config.cfg") == 0){ return TRUE; }
	if (_strnicmp(rel, "themes/", 7U) == 0){ return TRUE; }
#else
	if (strcasecmp(rel, "config.cfg") == 0){ return TRUE; }
	if (strncasecmp(rel, "themes/", 7U) == 0){ return TRUE; }
#endif
	return FALSE;
}

#ifndef UPDATE_CHECK_NO_THREAD

/* ---- installing ---------------------------------------------------------- */

#include <SDL2/SDL.h>
#include "remote_roms.h"

#if defined(UI_WINDOWS)
#include <windows.h>
#else
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define UI_PATH 1024

static struct{
	SDL_Thread*	thread;
	SDL_atomic_t	state;
	SDL_mutex*	lock;
	char		tag[64];
	char		msg[192];
	boole		restart;
	int		argc;
	char**		argv;
} ui;

static void ui_say(char const* fmt, ...)
{
	va_list ap;
	char line[sizeof(ui.msg)];
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (ui.lock != NULL){ SDL_LockMutex(ui.lock); }
	memcpy(ui.msg, line, sizeof(ui.msg));
	if (ui.lock != NULL){ SDL_UnlockMutex(ui.lock); }
}

/* The whole of a small file, NUL-terminated; free() it. */
static char* ui_read_text(char const* path, size_t max)
{
	FILE* f = fopen(path, "rb");
	char* buf;
	size_t n;
	if (f == NULL){ return NULL; }
	buf = (char*)malloc(max + 1U);
	if (buf == NULL){ fclose(f); return NULL; }
	n = fread(buf, 1U, max, f);
	fclose(f);
	buf[n] = 0;
	return buf;
}

/* Downloads the release's SHA256SUMS and the package to dir, and checks it.
** part gets the package's path. */
static boole ui_fetch(char const* dir, char* part, size_t part_size)
{
	char url[512], sums_path[UI_PATH], want[65], got[65];
	char* text;
	boole found;
	char const* asset = update_install_asset();
	snprintf(sums_path, sizeof(sums_path), "%s/.cuex-update-SHA256SUMS.txt", dir);
	snprintf(url, sizeof(url), "%s/%s/%s", REMOTE_RELEASES_DOWNLOAD, ui.tag, update_install_sums());
	ui_say("CHECKING CUEX %s", ui.tag);
	if (!remote_download_https(url, sums_path)){ ui_say("COULD NOT GET CUEX %s'S CHECKSUMS FROM GITHUB", ui.tag); return FALSE; }
	text = ui_read_text(sums_path, 65536U);
	remove(sums_path);
	found = update_sums_find(text, asset, want);
	free(text);
	if (!found){ ui_say("CUEX %s HAS NO %s", ui.tag, asset); return FALSE; }
	snprintf(part, part_size, "%s/.cuex-update-%s.part", dir, ui.tag);
	snprintf(url, sizeof(url), "%s/%s/%s", REMOTE_RELEASES_DOWNLOAD, ui.tag, asset);
	ui_say("DOWNLOADING CUEX %s", ui.tag);
	if (!remote_download_https(url, part)){ ui_say("THE DOWNLOAD OF CUEX %s FAILED", ui.tag); return FALSE; }
	if (!remote_sha256_file(part, got) || (strcmp(got, want) != 0)){
		remove(part);
		ui_say("THE DOWNLOAD OF CUEX %s WAS DAMAGED; NOTHING CHANGED", ui.tag);
		return FALSE;
	}
	return TRUE;
}

#if !defined(UI_WINDOWS)

/* The AppImage this runs from, resolved, and its folder. */
static boole ui_appimage(char* image, size_t image_size, char* dir, size_t dir_size)
{
	char resolved[PATH_MAX];
	char const* env = getenv("APPIMAGE");
	char* slash;
	if ((env == NULL) || (realpath(env, resolved) == NULL)){ return FALSE; }
	snprintf(image, image_size, "%s", resolved);
	snprintf(dir, dir_size, "%s", resolved);
	slash = strrchr(dir, '/');
	if (slash == NULL){ return FALSE; }
	if (slash == dir){ slash[1] = 0; }else{ *slash = 0; }
	return TRUE;
}

boole update_install_supported(void)
{
	char image[UI_PATH], dir[UI_PATH];
	if (update_install_asset() == NULL){ return FALSE; }
	if (!ui_appimage(image, sizeof(image), dir, sizeof(dir))){ return FALSE; }
	return (access(dir, W_OK) == 0) && (access(image, W_OK) == 0);
}

static boole ui_install(void)
{
	char image[UI_PATH], dir[UI_PATH], part[UI_PATH];
	if (!ui_appimage(image, sizeof(image), dir, sizeof(dir))){ ui_say("CANNOT FIND THIS APPIMAGE"); return FALSE; }
	if (!ui_fetch(dir, part, sizeof(part))){ return FALSE; }
	/* rename() swaps it at once: this copy keeps running from the old file. */
	if ((chmod(part, 0755) != 0) || (rename(part, image) != 0)){
		ui_say("COULD NOT REPLACE %s: %s", image, strerror(errno));
		remove(part);
		return FALSE;
	}
	return TRUE;
}

void update_install_relaunch_if_requested(void)
{
	char image[UI_PATH], dir[UI_PATH];
	char* fallback[2];
	if (!ui.restart || !ui_appimage(image, sizeof(image), dir, sizeof(dir))){ return; }
	fallback[0] = image;
	fallback[1] = NULL;
	if (ui.argv != NULL){ ui.argv[0] = image; }
	execv(image, (ui.argv != NULL) ? ui.argv : fallback);
	fprintf(stderr, "Could not start %s: %s\n", image, strerror(errno));
}

void update_install_cleanup(void)
{
}

#else /* Windows */

/* The folder of cuzebox.exe, with backslashes, no trailing one. */
static boole ui_exe_dir(char* dir, size_t dir_size)
{
	char path[MAX_PATH];
	char* slash;
	DWORD n = GetModuleFileNameA(NULL, path, (DWORD)sizeof(path));
	if ((n == 0U) || (n >= sizeof(path))){ return FALSE; }
	slash = strrchr(path, '\\');
	if (slash == NULL){ return FALSE; }
	*slash = 0;
	snprintf(dir, dir_size, "%s", path);
	return TRUE;
}

boole update_install_supported(void)
{
	char dir[UI_PATH], probe[UI_PATH];
	HANDLE h;
	if ((update_install_asset() == NULL) || !ui_exe_dir(dir, sizeof(dir))){ return FALSE; }
	/* A package unpacked where this user may write (not Program Files). */
	snprintf(probe, sizeof(probe), "%s\\cuex-portable", dir);
	if (GetFileAttributesA(probe) == INVALID_FILE_ATTRIBUTES){ return FALSE; }
	snprintf(probe, sizeof(probe), "%s\\.cuex-update-probe", dir);
	h = CreateFileA(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
	if (h == INVALID_HANDLE_VALUE){ return FALSE; }
	CloseHandle(h);
	return TRUE;
}

static boole ui_mkdirs(char const* path)
{
	char tmp[UI_PATH];
	size_t i;
	snprintf(tmp, sizeof(tmp), "%s", path);
	for (i = 3U; tmp[i] != 0; i++){
		if ((tmp[i] == '\\') || (tmp[i] == '/')){
			char c = tmp[i];
			tmp[i] = 0;
			CreateDirectoryA(tmp, NULL);
			tmp[i] = c;
		}
	}
	return (CreateDirectoryA(tmp, NULL) || (GetLastError() == ERROR_ALREADY_EXISTS)) ? TRUE : FALSE;
}

static void ui_rmtree(char const* path)
{
	char pat[UI_PATH], sub[UI_PATH];
	WIN32_FIND_DATAA fd;
	HANDLE h;
	snprintf(pat, sizeof(pat), "%s\\*", path);
	h = FindFirstFileA(pat, &fd);
	if (h != INVALID_HANDLE_VALUE){
		do{
			if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")){ continue; }
			snprintf(sub, sizeof(sub), "%s\\%s", path, fd.cFileName);
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY){ ui_rmtree(sub); }
			else{ SetFileAttributesA(sub, FILE_ATTRIBUTE_NORMAL); DeleteFileA(sub); }
		}while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryA(path);
}

/* Runs a command line with no window and waits; TRUE on exit status 0. */
static boole ui_run(char* cmdline)
{
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	DWORD code = 1U;
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	memset(&pi, 0, sizeof(pi));
	if (!CreateProcessA(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)){ return FALSE; }
	WaitForSingleObject(pi.hProcess, INFINITE);
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	return (code == 0U) ? TRUE : FALSE;
}

typedef struct{
	char	rel[UI_PATH];
	boole	had_old;
} ui_moved_t;

static ui_moved_t* ui_files;
static size_t ui_file_count, ui_file_cap;

/* The package's files under root, relative to it, forward slashes. */
static boole ui_list(char const* root, char const* rel)
{
	char pat[UI_PATH];
	WIN32_FIND_DATAA fd;
	HANDLE h;
	snprintf(pat, sizeof(pat), "%s%s%s\\*", root, rel[0] ? "\\" : "", rel);
	h = FindFirstFileA(pat, &fd);
	if (h == INVALID_HANDLE_VALUE){ return FALSE; }
	do{
		char sub[UI_PATH];
		if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")){ continue; }
		snprintf(sub, sizeof(sub), "%s%s%s", rel, rel[0] ? "/" : "", fd.cFileName);
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY){
			if (!ui_list(root, sub)){ FindClose(h); return FALSE; }
			continue;
		}
		if (ui_file_count == ui_file_cap){
			size_t cap = ui_file_cap ? (ui_file_cap * 2U) : 256U;
			ui_moved_t* grown = (ui_moved_t*)realloc(ui_files, cap * sizeof(*grown));
			if (grown == NULL){ FindClose(h); return FALSE; }
			ui_files = grown;
			ui_file_cap = cap;
		}
		snprintf(ui_files[ui_file_count].rel, sizeof(ui_files[0].rel), "%s", sub);
		ui_files[ui_file_count].had_old = FALSE;
		ui_file_count++;
	}while (FindNextFileA(h, &fd));
	FindClose(h);
	return TRUE;
}

static void ui_win_path(char* out, size_t out_size, char const* base, char const* rel, char const* suffix)
{
	char* p;
	snprintf(out, out_size, "%s\\%s%s", base, rel, suffix);
	for (p = out; *p != 0; p++){ if (*p == '/'){ *p = '\\'; } }
}

static boole ui_install(void)
{
	char dir[UI_PATH], work[UI_PATH], part[UI_PATH], unpacked[UI_PATH], root[UI_PATH], sys[MAX_PATH], cmd[4 * UI_PATH], probe[UI_PATH];
	size_t i, done = 0U;
	FILE* list;
	if (!ui_exe_dir(dir, sizeof(dir))){ ui_say("CANNOT FIND CUEX'S FOLDER"); return FALSE; }
	snprintf(work, sizeof(work), "%s\\update", dir);
	ui_rmtree(work);
	if (!ui_mkdirs(work)){ ui_say("CANNOT WRITE IN %s", dir); return FALSE; }
	if (!ui_fetch(work, part, sizeof(part))){ return FALSE; }

	/* Windows 10 and later have tar, which reads zip files. */
	ui_say("UNPACKING CUEX %s", ui.tag);
	snprintf(unpacked, sizeof(unpacked), "%s\\new", work);
	ui_mkdirs(unpacked);
	if (GetSystemDirectoryA(sys, (UINT)sizeof(sys)) == 0U){ ui_say("CANNOT FIND WINDOWS' TAR"); return FALSE; }
	snprintf(cmd, sizeof(cmd), "\"%s\\tar.exe\" -xf \"%s\" -C \"%s\"", sys, part, unpacked);
	if (!ui_run(cmd)){ ui_say("COULD NOT UNPACK CUEX %s (NEEDS WINDOWS 10 OR LATER)", ui.tag); return FALSE; }
	snprintf(root, sizeof(root), "%s\\CUEX", unpacked);
	snprintf(probe, sizeof(probe), "%s\\cuzebox.exe", root);
	if (GetFileAttributesA(probe) == INVALID_FILE_ATTRIBUTES){ ui_say("CUEX %s'S PACKAGE HAS NO CUZEBOX.EXE", ui.tag); return FALSE; }

	ui_file_count = 0U;
	if (!ui_list(root, "")){ ui_say("COULD NOT READ CUEX %s'S PACKAGE", ui.tag); return FALSE; }

	/* Each file: the installed one becomes *.old (a running program may be
	** renamed, not overwritten), the new one moves in. On any failure every
	** move is undone. */
	ui_say("INSTALLING CUEX %s", ui.tag);
	for (i = 0U; i < ui_file_count; i++){
		char src[UI_PATH], dst[UI_PATH], old[UI_PATH], parent[UI_PATH];
		char* slash;
		ui_moved_t* f = &ui_files[i];
		ui_win_path(src, sizeof(src), root, f->rel, "");
		ui_win_path(dst, sizeof(dst), dir, f->rel, "");
		ui_win_path(old, sizeof(old), dir, f->rel, ".old");
		f->had_old = FALSE;
		if (GetFileAttributesA(dst) != INVALID_FILE_ATTRIBUTES){
			if (update_install_keep_existing(f->rel)){ f->rel[0] = 0; done++; continue; }
			if (!MoveFileExA(dst, old, MOVEFILE_REPLACE_EXISTING)){ break; }
			f->had_old = TRUE;
		}else{
			snprintf(parent, sizeof(parent), "%s", dst);
			slash = strrchr(parent, '\\');
			if (slash != NULL){ *slash = 0; ui_mkdirs(parent); }
		}
		if (!MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)){
			if (f->had_old){ MoveFileExA(old, dst, MOVEFILE_REPLACE_EXISTING); }
			break;
		}
		done++;
	}
	if (done != ui_file_count){
		DWORD err = GetLastError();
		while (i-- > 0U){
			char src[UI_PATH], dst[UI_PATH], old[UI_PATH];
			ui_moved_t* f = &ui_files[i];
			if (f->rel[0] == 0){ continue; }
			ui_win_path(src, sizeof(src), root, f->rel, "");
			ui_win_path(dst, sizeof(dst), dir, f->rel, "");
			ui_win_path(old, sizeof(old), dir, f->rel, ".old");
			MoveFileExA(dst, src, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
			if (f->had_old){ MoveFileExA(old, dst, MOVEFILE_REPLACE_EXISTING); }
		}
		ui_say("COULD NOT INSTALL CUEX %s (WINDOWS ERROR %lu); NOTHING CHANGED", ui.tag, (unsigned long)err);
		return FALSE;
	}

	/* The *.old files go at the next start, when nothing uses them. */
	snprintf(probe, sizeof(probe), "%s\\update\\old-files.txt", dir);
	list = fopen(probe, "w");
	if (list != NULL){
		for (i = 0U; i < ui_file_count; i++){
			if ((ui_files[i].rel[0] != 0) && ui_files[i].had_old){ fprintf(list, "%s.old\n", ui_files[i].rel); }
		}
		fclose(list);
	}
	remove(part);
	return TRUE;
}

void update_install_relaunch_if_requested(void)
{
	char exe[MAX_PATH], cmd[8192];
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	size_t n;
	int i;
	if (!ui.restart || (GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe)) == 0U)){ return; }
	n = (size_t)snprintf(cmd, sizeof(cmd), "\"%s\"", exe);
	for (i = 1; (ui.argv != NULL) && (i < ui.argc) && (n < sizeof(cmd)); i++){
		n += (size_t)snprintf(cmd + n, sizeof(cmd) - n, " \"%s\"", ui.argv[i]);
	}
	if (n >= sizeof(cmd)){ snprintf(cmd, sizeof(cmd), "\"%s\"", exe); }
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	if (CreateProcessA(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)){
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
	}
}

void update_install_cleanup(void)
{
	char dir[UI_PATH], path[UI_PATH], line[UI_PATH];
	FILE* list;
	if (!ui_exe_dir(dir, sizeof(dir))){ return; }
	snprintf(path, sizeof(path), "%s\\update\\old-files.txt", dir);
	list = fopen(path, "r");
	if (list == NULL){ return; }
	while (fgets(line, sizeof(line), list) != NULL){
		char old[UI_PATH];
		line[strcspn(line, "\r\n")] = 0;
		if ((line[0] == 0) || strstr(line, "..") || (strlen(line) < 5U) || strcmp(line + strlen(line) - 4U, ".old")){ continue; }
		ui_win_path(old, sizeof(old), dir, line, "");
		SetFileAttributesA(old, FILE_ATTRIBUTE_NORMAL);
		DeleteFileA(old);
	}
	fclose(list);
	snprintf(path, sizeof(path), "%s\\update", dir);
	ui_rmtree(path);
}

#endif

static int ui_worker(void* arg)
{
	(void)arg;
	SDL_AtomicSet(&ui.state, ui_install() ? UPDATE_INSTALL_DONE : UPDATE_INSTALL_FAILED);
	if (SDL_AtomicGet(&ui.state) == UPDATE_INSTALL_DONE){ ui_say("CUEX %s IS INSTALLED: RESTART TO USE IT", ui.tag); }
	return 0;
}

void update_install_start(char const* tag)
{
	int state = SDL_AtomicGet(&ui.state);
	if ((tag == NULL) || (tag[0] == 0) || (state == UPDATE_INSTALL_WORKING) || (state == UPDATE_INSTALL_DONE)){ return; }
	if (!update_install_supported()){ ui_say("THIS COPY OF CUEX CANNOT UPDATE ITSELF"); SDL_AtomicSet(&ui.state, UPDATE_INSTALL_FAILED); return; }
	if (ui.thread != NULL){ SDL_WaitThread(ui.thread, NULL); ui.thread = NULL; }
	if (ui.lock == NULL){ ui.lock = SDL_CreateMutex(); }
	snprintf(ui.tag, sizeof(ui.tag), "%s", tag);
	ui_say("STARTING");
	SDL_AtomicSet(&ui.state, UPDATE_INSTALL_WORKING);
	ui.thread = SDL_CreateThread(ui_worker, "CUzeboxEX update", NULL);
	if (ui.thread == NULL){ ui_say("COULD NOT START THE UPDATE"); SDL_AtomicSet(&ui.state, UPDATE_INSTALL_FAILED); }
}

int update_install_status(char* msg, auint msg_size)
{
	if ((msg != NULL) && (msg_size != 0U)){
		if (ui.lock != NULL){ SDL_LockMutex(ui.lock); }
		snprintf(msg, msg_size, "%s", ui.msg);
		if (ui.lock != NULL){ SDL_UnlockMutex(ui.lock); }
	}
	return SDL_AtomicGet(&ui.state);
}

void update_install_set_args(int argc, char** argv)
{
	ui.argc = argc;
	ui.argv = argv;
}

void update_install_request_restart(void)
{
	if (SDL_AtomicGet(&ui.state) == UPDATE_INSTALL_DONE){ ui.restart = TRUE; }
}

#endif
