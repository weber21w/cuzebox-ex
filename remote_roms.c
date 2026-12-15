#include "remote_roms.h"

#include "mainui.h"
#include "update_check.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>

#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
#include <curl/curl.h>
#endif
#if defined(ENABLE_REMOTE_ROMS)
#include <dirent.h>
#endif

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
#include <direct.h>
#define REMOTE_MKDIR(path) _mkdir(path)
#define REMOTE_POPEN(cmd, mode) _popen((cmd), (mode))
#define REMOTE_PCLOSE(fp) _pclose((fp))
#else
#include <sys/stat.h>
#include <sys/types.h>
#define REMOTE_MKDIR(path) mkdir(path, 0777)
#define REMOTE_POPEN(cmd, mode) popen((cmd), (mode))
#define REMOTE_PCLOSE(fp) pclose((fp))
#endif

typedef struct{
	char*	data;
	size_t	size;
	size_t	cap;
} remote_mem_t;

typedef struct{
	remote_roms_game_t	games[REMOTE_ROMS_MAX_GAMES];
	auint			count;
	char			status[256];
	char			last_rom_path[REMOTE_ROMS_PATH_CAP];
	char			host[REMOTE_ROMS_STR_CAP];
} remote_roms_state_t;

static remote_roms_state_t remote_state;

static void remote_copy_str(char* dst, auint cap, char const* src)
{
	if ((dst == NULL) || (cap == 0U)){ return; }
	if (src == NULL){ src = ""; }
	strncpy(dst, src, cap - 1U);
	dst[cap - 1U] = 0;
}

/* s starts with prefix, any case. */
static boole remote_starts_with_ci(char const* s, char const* prefix)
{
	while (*prefix != 0){
		if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)){ return FALSE; }
		s++;
		prefix++;
	}
	return TRUE;
}

/* https://<host>..., or http:// to this computer (tests): a library must not be
** fetched in the clear, since a game from it runs in the emulator. */
static boole remote_library_https(char const* base_url)
{
	return ((base_url != NULL) && remote_starts_with_ci(base_url, "https://") && (base_url[8] != 0) && (base_url[8] != '/')) ? TRUE : FALSE;
}

boole remote_library_url_ok(char const* base_url)
{
	static char const* const local[] = { "localhost", "127.0.0.1", "[::1]" };
	auint i;
	if (remote_library_https(base_url)){ return TRUE; }
	if ((base_url == NULL) || !remote_starts_with_ci(base_url, "http://")){ return FALSE; }
	for (i = 0U; i < (auint)(sizeof(local) / sizeof(local[0])); i++){
		size_t n = strlen(local[i]);
		char after;
		if (!remote_starts_with_ci(base_url + 7, local[i])){ continue; }
		after = base_url[7U + n];
		if ((after == 0) || (after == ':') || (after == '/')){ return TRUE; }
	}
	return FALSE;
}

#if !defined(ENABLE_REMOTE_ROMS)

boole remote_latest_release(char* tag, auint tag_size)
{
	if ((tag != NULL) && (tag_size != 0U)){ tag[0] = 0; }
	return FALSE;
}

boole remote_download_https(char const* url, char const* path)
{
	(void)url; (void)path;
	return FALSE;
}

boole remote_sha256_file(char const* path, char hash[65])
{
	(void)path;
	if (hash != NULL){ hash[0] = 0; }
	return FALSE;
}

boole remote_replay_share(char const* base_url, char const* path, char* url, auint url_size, char* status, auint status_size)
{
	(void)base_url; (void)path;
	if ((url != NULL) && (url_size != 0U)){ url[0] = 0; }
	if ((status != NULL) && (status_size != 0U)){ snprintf(status, status_size, "THIS BUILD CANNOT SHARE REPLAYS"); }
	return FALSE;
}

void remote_roms_init(void)
{
	memset(&remote_state, 0, sizeof(remote_state));
	remote_copy_str(remote_state.host, sizeof(remote_state.host), "uzenet.us");
	remote_copy_str(remote_state.status, sizeof(remote_state.status), "Remote ROMs disabled in this build");
}

void remote_roms_shutdown(void)
{
}

void remote_roms_set_host(char const* host)
{
	(void)host;
}

char const* remote_roms_get_host(void)
{
	return remote_state.host;
}

boole remote_roms_refresh_list(void)
{
	remote_copy_str(remote_state.status, sizeof(remote_state.status), "Remote ROMs disabled in this build");
	return FALSE;
}

auint remote_roms_get_count(void)
{
	return 0u;
}

boole remote_roms_get_entry(auint idx, remote_roms_game_t* out)
{
	(void)idx;
	(void)out;
	return FALSE;
}

boole remote_roms_download_game(auint idx, boole run_after)
{
	(void)idx;
	(void)run_after;
	remote_copy_str(remote_state.status, sizeof(remote_state.status), "Remote ROMs disabled in this build");
	return FALSE;
}

boole remote_roms_download_all(void)
{
	remote_copy_str(remote_state.status, sizeof(remote_state.status), "Remote ROMs disabled in this build");
	return FALSE;
}

char const* remote_roms_get_status(void)
{
	return remote_state.status;
}

char const* remote_roms_get_last_rom_path(void)
{
	return remote_state.last_rom_path;
}

int remote_library_fetch(char const* base_url, remote_library_rom_t* out, auint max, char* status, auint status_size)
{
	(void)base_url;
	(void)out;
	(void)max;
	if ((status != NULL) && (status_size != 0U)){ snprintf(status, status_size, "THIS BUILD CANNOT DOWNLOAD GAMES"); }
	return -1;
}

int remote_library_find(remote_library_rom_t const* roms, auint count, char const* title)
{
	(void)roms;
	(void)count;
	(void)title;
	return -1;
}

int remote_library_find_game(remote_library_rom_t const* roms, auint count, uint32 crc, char const* title, boole* other_build)
{
	(void)roms;
	(void)count;
	(void)crc;
	(void)title;
	if (other_build != NULL){ *other_build = FALSE; }
	return -1;
}

boole remote_library_find_local(char const* rom_dir, uint32 crc, char* path, auint path_size)
{
	(void)rom_dir;
	(void)crc;
	if ((path != NULL) && (path_size != 0U)){ path[0] = 0; }
	return FALSE;
}

boole remote_library_download(char const* base_url, remote_library_rom_t const* rom, char const* rom_dir, char* path, auint path_size, char* status, auint status_size)
{
	(void)base_url;
	(void)rom;
	(void)rom_dir;
	if ((path != NULL) && (path_size != 0U)){ path[0] = 0; }
	if ((status != NULL) && (status_size != 0U)){ snprintf(status, status_size, "THIS BUILD CANNOT DOWNLOAD GAMES"); }
	return FALSE;
}

#else

static void remote_make_base_url(char* dst, auint cap)
{
	char host[REMOTE_ROMS_STR_CAP];
	size_t len;
	if ((dst == NULL) || (cap == 0U)){ return; }
	remote_copy_str(host, sizeof(host), remote_state.host);
	if (host[0] == 0){ remote_copy_str(host, sizeof(host), "uzenet.us"); }
	len = strlen(host);
	while ((len > 0U) && ((host[len - 1U] == '/') || (host[len - 1U] == '\\'))){
		host[len - 1U] = 0;
		len--;
	}
	if (strstr(host, "://") != NULL){
		remote_copy_str(dst, cap, host);
	}else{
		snprintf(dst, cap, "https://%s", host);
		dst[cap - 1U] = 0;
	}
}

static void remote_make_service_url(char* dst, auint cap, char const* rel)
{
	char base[256];
	remote_make_base_url(base, sizeof(base));
	if ((rel == NULL) || (rel[0] == 0)){
		remote_copy_str(dst, cap, base);
		return;
	}
	if (rel[0] == '/'){
		snprintf(dst, cap, "%s%s", base, rel);
	}else{
		snprintf(dst, cap, "%s/%s", base, rel);
	}
	dst[cap - 1U] = 0;
}

static void remote_set_status(char const* fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(remote_state.status, sizeof(remote_state.status), fmt, ap);
	va_end(ap);
	remote_state.status[sizeof(remote_state.status) - 1U] = 0;
	print_message("remote: %s\n", remote_state.status);
}

static void remote_mem_free(remote_mem_t* mem)
{
	if (mem == NULL){ return; }
	if (mem->data != NULL){ free(mem->data); }
	mem->data = NULL;
	mem->size = 0U;
	mem->cap = 0U;
}

#if defined(ENABLE_REMOTE_ROMS_LIBCURL)

static boole remote_mem_reserve(remote_mem_t* mem, size_t need)
{
	char* tmp;
	size_t cap;

	if(mem == NULL)
		return FALSE;
	if(need <= mem->cap)
		return TRUE;
	cap = (mem->cap != 0u) ? mem->cap : 1024u;
	while(cap < need){
		size_t next = cap * 2u;
		if(next <= cap){
			cap = need;
			break;
		}
		cap = next;
	}
	tmp = (char*)realloc(mem->data, cap);
	if(tmp == NULL)
		return FALSE;
	mem->data = tmp;
	mem->cap = cap;
	return TRUE;
}

static size_t remote_curl_write_mem(void* ptr, size_t size, size_t nmemb, void* userdata)
{
	remote_mem_t* mem = (remote_mem_t*)userdata;
	size_t got = size * nmemb;

	if((mem == NULL) || (got == 0u))
		return got;
	if(!remote_mem_reserve(mem, mem->size + got + 1u))
		return 0u;
	memcpy(mem->data + mem->size, ptr, got);
	mem->size += got;
	mem->data[mem->size] = 0;
	return got;
}

static size_t remote_curl_write_file(void* ptr, size_t size, size_t nmemb, void* userdata)
{
	FILE* f = (FILE*)userdata;
	if(f == NULL)
		return 0u;
	return fwrite(ptr, size, nmemb, f);
}

static boole remote_http_request(remote_mem_t* out, char const* url, char const* post_fields, char const* out_path, boole https_only)
{
	CURL* curl;
	CURLcode rc;
	FILE* f = NULL;
	boole ok = FALSE;
	char errbuf[CURL_ERROR_SIZE];

	if(url == NULL)
		return FALSE;
	if((out == NULL) && (out_path == NULL))
		return FALSE;

	if(out != NULL){
		out->data = NULL;
		out->size = 0u;
		out->cap = 0u;
	}

	curl = curl_easy_init();
	if(curl == NULL){
		remote_set_status("Unable to initialize libcurl");
		return FALSE;
	}

	errbuf[0] = 0;
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
	/* Files (a release package is tens of MB) get longer than API replies;
	** a stalled transfer still ends after 60 s below 1 KB/s. */
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, (out_path != NULL) ? 1800L : 60L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "CUzeboxEX-RemoteRoms/1.0");
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
	if (https_only){
		/* Redirects too: an https library must not hand off to http. */
#if LIBCURL_VERSION_NUM >= 0x075500
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
		curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
		curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
	}

	if(post_fields != NULL){
		curl_easy_setopt(curl, CURLOPT_POST, 1L);
		curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_fields);
	}

	if(out_path != NULL){
		f = fopen(out_path, "wb");
		if(f == NULL){
			remote_set_status("Unable to open output file: %s", out_path);
			curl_easy_cleanup(curl);
			return FALSE;
		}
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, remote_curl_write_file);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
	}else{
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, remote_curl_write_mem);
		curl_easy_setopt(curl, CURLOPT_WRITEDATA, out);
	}

	rc = curl_easy_perform(curl);
	if(rc == CURLE_OK){
		ok = TRUE;
	}else if(errbuf[0] != 0){
		remote_set_status("HTTP failed: %s", errbuf);
	}else{
		remote_set_status("HTTP failed: %s", curl_easy_strerror(rc));
	}

	if(f != NULL){
		fclose(f);
		if(!ok)
			remove(out_path);
	}
	curl_easy_cleanup(curl);
	if(!ok && (out != NULL))
		remote_mem_free(out);
	return ok;
}

static boole remote_http_get_ex(remote_mem_t* out, char const* url, boole https_only)
{
	return remote_http_request(out, url, NULL, NULL, https_only);
}

static boole remote_http_get(remote_mem_t* out, char const* url)
{
	return remote_http_get_ex(out, url, FALSE);
}

static boole remote_http_post(remote_mem_t* out, char const* url, char const* form)
{
	return remote_http_request(out, url, form, NULL, FALSE);
}

static boole remote_http_download_ex(char const* url, char const* out_path, boole https_only)
{
	return remote_http_request(NULL, url, NULL, out_path, https_only);
}

static boole remote_http_download(char const* url, char const* out_path)
{
	return remote_http_download_ex(url, out_path, FALSE);
}

static size_t remote_curl_read_file(char* buf, size_t size, size_t nmemb, void* userdata)
{
	return fread(buf, size, nmemb, (FILE*)userdata);
}

/* POSTs a file as application/octet-stream; the reply, whatever its HTTP
** status, in out and *code. FALSE only when no reply came. */
static boole remote_http_upload(remote_mem_t* out, long* code, char const* url, char const* path, long size, boole https_only)
{
	CURL* curl;
	CURLcode rc;
	FILE* f;
	struct curl_slist* hdr = NULL;
	char errbuf[CURL_ERROR_SIZE];
	out->data = NULL;
	out->size = 0U;
	out->cap = 0U;
	*code = 0;
	f = fopen(path, "rb");
	if (f == NULL){ return FALSE; }
	curl = curl_easy_init();
	if (curl == NULL){ fclose(f); return FALSE; }
	errbuf[0] = 0;
	hdr = curl_slist_append(hdr, "Content-Type: application/octet-stream");
	hdr = curl_slist_append(hdr, "Expect:");
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdr);
	curl_easy_setopt(curl, CURLOPT_READFUNCTION, remote_curl_read_file);
	curl_easy_setopt(curl, CURLOPT_READDATA, f);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)size);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "CUzeboxEX-RemoteRoms/1.0");
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
	if (https_only){
#if LIBCURL_VERSION_NUM >= 0x075500
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
#else
		curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
	}
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, remote_curl_write_mem);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, out);
	rc = curl_easy_perform(curl);
	if (rc == CURLE_OK){
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, code);
	}else{
		remote_set_status("HTTP failed: %s", errbuf[0] ? errbuf : curl_easy_strerror(rc));
		remote_mem_free(out);
	}
	curl_easy_cleanup(curl);
	curl_slist_free_all(hdr);
	fclose(f);
	return (rc == CURLE_OK) ? TRUE : FALSE;
}

#else

static boole remote_shell_quote(char* dst, auint cap, char const* src)
{
	auint di = 0U;
	auint si = 0U;
	if ((dst == NULL) || (cap < 3U) || (src == NULL)){ return FALSE; }
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	dst[di++] = '"';
	while (src[si] != 0){
		if (src[si] == '"'){
			return FALSE;
		}
		if ((di + 1U) >= cap){ return FALSE; }
		dst[di++] = src[si++];
	}
	if ((di + 1U) >= cap){ return FALSE; }
	dst[di++] = '"';
#else
	dst[di++] = 39;
	while (src[si] != 0){
		if (src[si] == 39){
			if ((di + 4U) >= cap){ return FALSE; }
			dst[di++] = 39;
			dst[di++] = '\\';
			dst[di++] = 39;
			dst[di++] = 39;
		}else{
			if ((di + 1U) >= cap){ return FALSE; }
			dst[di++] = src[si];
		}
		si++;
	}
	if ((di + 1U) >= cap){ return FALSE; }
	dst[di++] = 39;
#endif
	dst[di] = 0;
	return TRUE;
}

static boole remote_http_command(remote_mem_t* out, char const* cmd)
{
	FILE* fp;
	char  buf[512];
	size_t got;
	char* tmp;

	if ((out == NULL) || (cmd == NULL)){ return FALSE; }
	out->data = NULL;
	out->size = 0U;
	out->cap = 0U;
	fp = REMOTE_POPEN(cmd, "r");
	if (fp == NULL){
		remote_set_status("Unable to run curl command");
		return FALSE;
	}
	for (;;){
		got = fread(buf, 1U, sizeof(buf), fp);
		if (got == 0U){ break; }
		tmp = (char*)realloc(out->data, out->size + got + 1U);
		if (tmp == NULL){
			REMOTE_PCLOSE(fp);
			remote_mem_free(out);
			remote_set_status("Out of memory while reading remote data");
			return FALSE;
		}
		out->data = tmp;
		memcpy(out->data + out->size, buf, got);
		out->size += got;
		out->data[out->size] = 0;
	}
	if (REMOTE_PCLOSE(fp) != 0){
		remote_mem_free(out);
		return FALSE;
	}
	return TRUE;
}

/* curl's options that keep a transfer, redirects included, on https. */
#define REMOTE_CURL_HTTPS_ONLY "--proto =https --proto-redir =https "

static boole remote_http_get_ex(remote_mem_t* out, char const* url, boole https_only)
{
	char qurl[2048];
	char cmd[2304];
	if (!remote_shell_quote(qurl, sizeof(qurl), url)){ return FALSE; }
	snprintf(cmd, sizeof(cmd), "curl -L %s--fail --silent --show-error %s 2>&1", https_only ? REMOTE_CURL_HTTPS_ONLY : "", qurl);
	return remote_http_command(out, cmd);
}

static boole remote_http_get(remote_mem_t* out, char const* url)
{
	return remote_http_get_ex(out, url, FALSE);
}

static boole remote_http_post(remote_mem_t* out, char const* url, char const* form)
{
	char qurl[2048];
	char qform[512];
	char cmd[3072];
	if (!remote_shell_quote(qurl, sizeof(qurl), url)){ return FALSE; }
	if (!remote_shell_quote(qform, sizeof(qform), form)){ return FALSE; }
	snprintf(cmd, sizeof(cmd), "curl -L --fail --silent --show-error -X POST -d %s %s 2>&1", qform, qurl);
	return remote_http_command(out, cmd);
}

static boole remote_http_download_ex(char const* url, char const* out_path, boole https_only)
{
	char qurl[2048];
	char qout[2048];
	char cmd[4608];
	int  rc;
	if (!remote_shell_quote(qurl, sizeof(qurl), url)){ return FALSE; }
	if (!remote_shell_quote(qout, sizeof(qout), out_path)){ return FALSE; }
	snprintf(cmd, sizeof(cmd), "curl -L %s--fail --silent --show-error -o %s %s", https_only ? REMOTE_CURL_HTTPS_ONLY : "", qout, qurl);
	rc = system(cmd);
	return (rc == 0);
}

static boole remote_http_download(char const* url, char const* out_path)
{
	return remote_http_download_ex(url, out_path, FALSE);
}

/* POSTs a file as application/octet-stream; the reply, whatever its HTTP
** status, in out and *code (curl prints the status after the body). FALSE
** only when no reply came. */
static boole remote_http_upload(remote_mem_t* out, long* code, char const* url, char const* path, long size, boole https_only)
{
	char qurl[2048];
	char at[2048];
	char qat[2112];
	char cmd[4608];
	char* nl;
	(void)size;
	*code = 0;
	snprintf(at, sizeof(at), "@%s", path);
	if (!remote_shell_quote(qurl, sizeof(qurl), url) || !remote_shell_quote(qat, sizeof(qat), at)){ return FALSE; }
	snprintf(cmd, sizeof(cmd), "curl %s--silent --show-error --max-time 120 -H \"Content-Type: application/octet-stream\" -H \"Expect:\" --data-binary %s -w \"\\n%%{http_code}\" %s 2>&1",
		https_only ? REMOTE_CURL_HTTPS_ONLY : "", qat, qurl);
	if (!remote_http_command(out, cmd) || (out->data == NULL)){ return FALSE; }
	nl = strrchr(out->data, '\n');
	if (nl == NULL){ remote_mem_free(out); return FALSE; }
	*code = strtol(nl + 1, NULL, 10);
	*nl = 0;
	out->size = (size_t)(nl - out->data);
	return TRUE;
}

#endif

static void remote_sanitize_name(char* dst, auint cap, char const* src)
{
	auint di = 0U;
	auint si = 0U;
	boole prev_us = FALSE;
	if ((dst == NULL) || (cap == 0U)){ return; }
	if (src == NULL){ src = ""; }
	while ((src[si] != 0) && (di + 1U < cap)){
		unsigned char c = (unsigned char)src[si++];
		if (isalnum(c)){
			dst[di++] = (char)c;
			prev_us = FALSE;
		}else if ((c == '_') || (c == '-') || (c == '.')){
			dst[di++] = (char)c;
			prev_us = FALSE;
		}else{
			if (!prev_us){
				dst[di++] = '_';
				prev_us = TRUE;
			}
		}
	}
	while ((di > 0U) && (dst[di - 1U] == '_')){ di--; }
	dst[di] = 0;
	if (dst[0] == 0){ remote_copy_str(dst, cap, "unnamed"); }
}

static void remote_join_path(char* dst, auint cap, char const* a, char const* b)
{
	if ((a == NULL) || (a[0] == 0)){
		remote_copy_str(dst, cap, (b == NULL) ? "" : b);
		return;
	}
	if ((b == NULL) || (b[0] == 0)){
		remote_copy_str(dst, cap, a);
		return;
	}
	if ((a[strlen(a) - 1U] == '/') || (a[strlen(a) - 1U] == '\\')){
		snprintf(dst, cap, "%s%s", a, b);
	}else{
		snprintf(dst, cap, "%s/%s", a, b);
	}
	dst[cap - 1U] = 0;
}

static boole remote_mkdirs(char const* path)
{
	char tmp[REMOTE_ROMS_PATH_CAP];
	auint i;
	auint len;
	int rc;

	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	remote_copy_str(tmp, sizeof(tmp), path);
	len = (auint)strlen(tmp);
	if ((len > 0U) && ((tmp[len - 1U] == '/') || (tmp[len - 1U] == '\\'))){
		tmp[len - 1U] = 0;
	}
	for (i = 1U; tmp[i] != 0; i++){
		if ((tmp[i] == '/') || (tmp[i] == '\\')){
			char hold = tmp[i];
			tmp[i] = 0;
			rc = REMOTE_MKDIR(tmp);
			if ((rc != 0) && (errno != EEXIST)){
				tmp[i] = hold;
				return FALSE;
			}
			tmp[i] = hold;
		}
	}
	rc = REMOTE_MKDIR(tmp);
	if ((rc != 0) && (errno != EEXIST)){ return FALSE; }
	return TRUE;
}

static boole remote_json_decode_string(char const* src, char* dst, auint cap, char const** out_end)
{
	auint di = 0U;
	auint si = 0U;
	if ((src == NULL) || (dst == NULL) || (cap == 0U)){ return FALSE; }
	if (src[0] != '"'){ return FALSE; }
	si++;
	while (src[si] != 0){
		char c = src[si++];
		if (c == '"'){
			dst[di] = 0;
			if (out_end != NULL){ *out_end = src + si; }
			return TRUE;
		}
		if (c == '\\'){
			char esc = src[si++];
			if (esc == 0){ return FALSE; }
			switch (esc){
				case '"': c = '"'; break;
				case '\\': c = '\\'; break;
				case '/': c = '/'; break;
				case 'b': c = '\b'; break;
				case 'f': c = '\f'; break;
				case 'n': c = '\n'; break;
				case 'r': c = '\r'; break;
				case 't': c = '\t'; break;
				case 'u':
					c = '?';
					if (src[si] != 0){ si++; }
					if (src[si] != 0){ si++; }
					if (src[si] != 0){ si++; }
					if (src[si] != 0){ si++; }
					break;
				default: break;
			}
		}
		if (di + 1U >= cap){ return FALSE; }
		dst[di++] = c;
	}
	return FALSE;
}

static boole remote_json_find_value(char const* src, char const* key, char* out, auint cap, char const** out_after)
{
	char needle[128];
	char const* p;
	snprintf(needle, sizeof(needle), "\"%s\":", key);
	p = strstr(src, needle);
	if (p == NULL){ return FALSE; }
	p += strlen(needle);
	while ((*p == ' ') || (*p == '\t') || (*p == '\r') || (*p == '\n')){ p++; }
	if (!remote_json_decode_string(p, out, cap, out_after)){ return FALSE; }
	return TRUE;
}

static char const* remote_basename(char const* path)
{
	char const* p;
	char const* base;
	if (path == NULL){ return ""; }
	base = path;
	for (p = path; *p != 0; ++p){
		if ((*p == '/') || (*p == '\\')){ base = p + 1; }
	}
	return base;
}

static boole remote_parse_gamelist(char const* json)
{
	char const* p;
	remote_roms_game_t* game;
	char idbuf[32];
	char const* endp;

	if (json == NULL){ return FALSE; }
	remote_state.count = 0U;
	p = json;
	while ((p = strstr(p, "\"id\":\"")) != NULL){
		if (remote_state.count >= REMOTE_ROMS_MAX_GAMES){ break; }
		game = &(remote_state.games[remote_state.count]);
		memset(game, 0, sizeof(*game));
		p += 6;
		if (!remote_json_decode_string(p, idbuf, sizeof(idbuf), &endp)){ break; }
		game->id = (auint)strtoul(idbuf, NULL, 10);
		if (!remote_json_find_value(endp, "title", game->title, sizeof(game->title), &endp)){ break; }
		if (!remote_json_find_value(endp, "status", game->status, sizeof(game->status), &endp)){ break; }
		if (!remote_json_find_value(endp, "authors", game->authors, sizeof(game->authors), &endp)){ break; }
		remote_state.count++;
		p = endp;
	}
	return (remote_state.count != 0U);
}

static void remote_make_absolute_url(char* dst, auint cap, char const* src)
{
	if ((src == NULL) || (src[0] == 0)){
		remote_copy_str(dst, cap, "");
		return;
	}
	if ((strstr(src, "://") != NULL) || (strncmp(src, "data:", 5) == 0)){
		remote_copy_str(dst, cap, src);
		return;
	}
	if (src[0] == '/') {
		remote_make_service_url(dst, cap, src);
	} else {
		char rel[REMOTE_ROMS_PATH_CAP];
		snprintf(rel, sizeof(rel), "/UAM/APP_emu/%s", src);
		rel[sizeof(rel) - 1U] = 0;
		remote_make_service_url(dst, cap, rel);
	}
	dst[cap - 1U] = 0;
}

static boole remote_fetch_manifest_fallback(auint game_id, remote_mem_t* mem)
{
	char url[512];
	char rel[128];
	if (mem == NULL){ return FALSE; }
	snprintf(rel, sizeof(rel), "/UAM/APP_emu/emu.php?gameid=%u", (unsigned)game_id);
	rel[sizeof(rel) - 1U] = 0;
	remote_make_service_url(url, sizeof(url), rel);
	return remote_http_get(mem, url);
}

static boole remote_parse_manifest(char const* json, char urls[][REMOTE_ROMS_PATH_CAP], auint* url_count, char* gamefile, auint gamefile_cap)
{
	char const* p;
	char const* endp;
	char temp[REMOTE_ROMS_PATH_CAP];
	auint count = 0U;

	if ((json == NULL) || (urls == NULL) || (url_count == NULL) || (gamefile == NULL)){ return FALSE; }
	gamefile[0] = 0;
	if (!remote_json_find_value(json, "gamefile", gamefile, gamefile_cap, NULL)){
		return FALSE;
	}
	p = json;
	while ((p = strstr(p, "\"completefilepath\":")) != NULL){
		p += 19;
		if (count >= 64U){ break; }
		if (!remote_json_decode_string(p, temp, sizeof(temp), &endp)){ break; }
		remote_make_absolute_url(urls[count], REMOTE_ROMS_PATH_CAP, temp);
		count++;
		p = endp;
	}
	*url_count = count;
	return (count != 0U);
}

static boole remote_prepare_dest_dir(auint idx, char* out_dir, auint out_cap)
{
	char leaf[256];
	char safe_title[192];
	remote_roms_game_t const* game;
	if (idx >= remote_state.count){ return FALSE; }
	game = &(remote_state.games[idx]);
	remote_sanitize_name(safe_title, sizeof(safe_title), game->title);
	snprintf(leaf, sizeof(leaf), "%u_%s", (unsigned)game->id, safe_title);
	remote_join_path(out_dir, out_cap, mainui_get_rom_path(), leaf);
	return remote_mkdirs(out_dir);
}

void remote_roms_init(void)
{
	memset(&remote_state, 0, sizeof(remote_state));
	remote_copy_str(remote_state.host, sizeof(remote_state.host), "uzenet.us");
	#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
	(void)curl_global_init(CURL_GLOBAL_DEFAULT);
	#endif
	remote_set_status("Remote ROMs idle");
}

void remote_roms_shutdown(void)
{
	#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
	curl_global_cleanup();
	#endif
}

void remote_roms_set_host(char const* host)
{
	char cleaned[REMOTE_ROMS_STR_CAP];
	char* p;
	remote_copy_str(cleaned, sizeof(cleaned), (host == NULL) ? "" : host);
	for (p = cleaned; *p != 0; ++p){
		if ((*p == '\r') || (*p == '\n')){ *p = 0; break; }
	}
	if (cleaned[0] == 0){
		remote_copy_str(cleaned, sizeof(cleaned), "uzenet.us");
	}
	remote_copy_str(remote_state.host, sizeof(remote_state.host), cleaned);
}

char const* remote_roms_get_host(void)
{
	return remote_state.host;
}

boole remote_roms_refresh_list(void)
{
	char url[512];
	remote_mem_t mem;
	remote_make_service_url(url, sizeof(url), "/UAM/APP_emu/emu_p.php?o=emu_getBuiltInGamelist");
	mem.data = NULL;
	mem.size = 0U;
	mem.cap = 0U;
	if (!remote_http_get(&mem, url)){
		remote_set_status("Refresh failed: unable to fetch game list");
		return FALSE;
	}
	if (!remote_parse_gamelist(mem.data)){
		remote_mem_free(&mem);
		remote_set_status("Refresh failed: unable to parse game list");
		return FALSE;
	}
	remote_mem_free(&mem);
	remote_set_status("Loaded %u remote ROM entries", (unsigned)remote_state.count);
	return TRUE;
}

auint remote_roms_get_count(void)
{
	return remote_state.count;
}

boole remote_roms_get_entry(auint idx, remote_roms_game_t* out)
{
	if ((idx >= remote_state.count) || (out == NULL)){ return FALSE; }
	*out = remote_state.games[idx];
	return TRUE;
}

static boole remote_roms_download_idx(auint idx, boole run_after)
{
	char url[512];
	remote_mem_t mem;
	remote_make_service_url(url, sizeof(url), "/UAM/APP_emu/emu_p.php?o=emu_returnJSON_byGameId");
	char form[64];
	char urls[64][REMOTE_ROMS_PATH_CAP];
	auint url_count = 0U;
	char gamefile[256];
	char out_dir[REMOTE_ROMS_PATH_CAP];
	char out_path[REMOTE_ROMS_PATH_CAP];
	char run_path[REMOTE_ROMS_PATH_CAP];
	auint i;
	remote_roms_game_t const* game;

	if (idx >= remote_state.count){
		remote_set_status("Download failed: invalid selection");
		return FALSE;
	}
	game = &(remote_state.games[idx]);
	if (!remote_prepare_dest_dir(idx, out_dir, sizeof(out_dir))){
		remote_set_status("Download failed: unable to create ROM directory");
		return FALSE;
	}
	snprintf(form, sizeof(form), "gameId=%u", (unsigned)game->id);
	mem.data = NULL;
	mem.size = 0U;
	mem.cap = 0U;
	if (!remote_http_post(&mem, url, form)){
		mem.data = NULL;
		mem.size = 0U;
		mem.cap = 0U;
		if (!remote_fetch_manifest_fallback(game->id, &mem)){
			remote_set_status("Download failed for %s: manifest request failed", game->title);
			return FALSE;
		}
	}
	if (!remote_parse_manifest(mem.data, urls, &url_count, gamefile, sizeof(gamefile))){
		remote_mem_free(&mem);
		mem.data = NULL;
		mem.size = 0U;
		if (!remote_fetch_manifest_fallback(game->id, &mem) ||
		    !remote_parse_manifest(mem.data, urls, &url_count, gamefile, sizeof(gamefile))){
			remote_mem_free(&mem);
			remote_set_status("Download failed for %s: manifest parse failed", game->title);
			return FALSE;
		}
	}
	remote_mem_free(&mem);
	for (i = 0U; i < url_count; i++){
		remote_join_path(out_path, sizeof(out_path), out_dir, remote_basename(urls[i]));
		if (!remote_http_download(urls[i], out_path)){
			remote_set_status("Download failed for %s: %s", game->title, remote_basename(urls[i]));
			return FALSE;
		}
	}
	remote_join_path(run_path, sizeof(run_path), out_dir, gamefile);
	remote_copy_str(remote_state.last_rom_path, sizeof(remote_state.last_rom_path), run_path);
	if (run_after){
		if (!mainui_load_rom_file(run_path)){
			remote_set_status("Downloaded %s but failed to run it", game->title);
			return FALSE;
		}
		remote_set_status("Downloaded and loaded %s", game->title);
	}else{
		remote_set_status("Downloaded %s", game->title);
	}
	return TRUE;
}

boole remote_roms_download_game(auint idx, boole run_after)
{
	return remote_roms_download_idx(idx, run_after);
}

boole remote_roms_download_all(void)
{
	auint i;
	auint ok = 0U;
	if (remote_state.count == 0U){
		if (!remote_roms_refresh_list()){
			return FALSE;
		}
	}
	for (i = 0U; i < remote_state.count; i++){
		if (remote_roms_download_idx(i, FALSE)){
			ok++;
		}
	}
	remote_set_status("Download all finished: %u / %u succeeded", (unsigned)ok, (unsigned)remote_state.count);
	return (ok != 0U);
}

char const* remote_roms_get_status(void)
{
	return remote_state.status;
}

char const* remote_roms_get_last_rom_path(void)
{
	return remote_state.last_rom_path;
}

/* ---- The site's game library (/api/roms) ---------------------------------- */

/* SHA-256 (FIPS 180-4), to check downloads against the library's hashes. */
typedef struct{
	uint32		h[8];
	unsigned char	buf[64];
	auint		used;
	unsigned long long	bytes;
} remote_sha256_t;

static uint32 const remote_sha256_k[64] = {
	0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
	0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
	0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
	0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
	0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
	0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
	0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
	0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

#define REMOTE_ROTR(x, n) (((x) >> (n)) | ((x) << (32U - (n))))

static void remote_sha256_block(remote_sha256_t* s, unsigned char const* p)
{
	uint32 w[64];
	uint32 a, b, c, d, e, f, g, h;
	auint i;
	for (i = 0U; i < 16U; i++){
		w[i] = ((uint32)p[i * 4U] << 24) | ((uint32)p[i * 4U + 1U] << 16) | ((uint32)p[i * 4U + 2U] << 8) | (uint32)p[i * 4U + 3U];
	}
	for (i = 16U; i < 64U; i++){
		uint32 s0 = REMOTE_ROTR(w[i - 15U], 7U) ^ REMOTE_ROTR(w[i - 15U], 18U) ^ (w[i - 15U] >> 3);
		uint32 s1 = REMOTE_ROTR(w[i - 2U], 17U) ^ REMOTE_ROTR(w[i - 2U], 19U) ^ (w[i - 2U] >> 10);
		w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
	}
	a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
	e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
	for (i = 0U; i < 64U; i++){
		uint32 t1 = h + (REMOTE_ROTR(e, 6U) ^ REMOTE_ROTR(e, 11U) ^ REMOTE_ROTR(e, 25U)) + ((e & f) ^ (~e & g)) + remote_sha256_k[i] + w[i];
		uint32 t2 = (REMOTE_ROTR(a, 2U) ^ REMOTE_ROTR(a, 13U) ^ REMOTE_ROTR(a, 22U)) + ((a & b) ^ (a & c) ^ (b & c));
		h = g; g = f; f = e; e = d + t1;
		d = c; c = b; b = a; a = t1 + t2;
	}
	s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
	s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void remote_sha256_init(remote_sha256_t* s)
{
	static uint32 const iv[8] = { 0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU, 0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U };
	memcpy(s->h, iv, sizeof(iv));
	s->used = 0U;
	s->bytes = 0U;
}

static void remote_sha256_update(remote_sha256_t* s, unsigned char const* p, size_t n)
{
	s->bytes += n;
	while (n > 0U){
		size_t take = 64U - s->used;
		if (take > n){ take = n; }
		memcpy(s->buf + s->used, p, take);
		s->used += (auint)take;
		p += take;
		n -= take;
		if (s->used == 64U){
			remote_sha256_block(s, s->buf);
			s->used = 0U;
		}
	}
}

static void remote_sha256_hex(remote_sha256_t* s, char out[65])
{
	unsigned long long bits = s->bytes * 8U;
	unsigned char pad = 0x80U;
	unsigned char zero = 0U;
	unsigned char len[8];
	auint i;
	remote_sha256_update(s, &pad, 1U);
	while (s->used != 56U){ remote_sha256_update(s, &zero, 1U); }
	for (i = 0U; i < 8U; i++){ len[i] = (unsigned char)(bits >> (56U - i * 8U)); }
	remote_sha256_update(s, len, 8U);
	for (i = 0U; i < 8U; i++){ snprintf(out + i * 8U, 9U, "%08x", (unsigned)s->h[i]); }
	out[64] = 0;
}

/* The SHA-256 and size of a file, or FALSE if it cannot be read. */
static boole remote_file_sha256(char const* path, char out[65], unsigned long long* size)
{
	remote_sha256_t s;
	unsigned char buf[16384];
	size_t got;
	FILE* f = fopen(path, "rb");
	if (f == NULL){ return FALSE; }
	remote_sha256_init(&s);
	while ((got = fread(buf, 1U, sizeof(buf), f)) > 0U){ remote_sha256_update(&s, buf, got); }
	fclose(f);
	if (size != NULL){ *size = s.bytes; }
	remote_sha256_hex(&s, out);
	return TRUE;
}

static void remote_copy_status(char* status, auint status_size, char const* fmt, ...)
{
	va_list ap;
	if ((status == NULL) || (status_size == 0U)){ return; }
	va_start(ap, fmt);
	vsnprintf(status, status_size, fmt, ap);
	va_end(ap);
	status[status_size - 1U] = 0;
}

/* A string or number field of the library entry between p and end ("key":"text" or "key":123). */
static boole remote_library_field(char const* p, char const* end, char const* key, char* out, auint cap)
{
	char needle[48];
	char const* v;
	snprintf(needle, sizeof(needle), "\"%s\":", key);
	v = strstr(p, needle);
	if ((v == NULL) || ((end != NULL) && (v >= end))){ return FALSE; }
	v += strlen(needle);
	while ((*v == ' ') || (*v == '\t') || (*v == '\r') || (*v == '\n')){ v++; }
	if (*v == '"'){
		return remote_json_decode_string(v, out, cap, NULL);
	}
	{
		auint n = 0U;
		while ((v[n] >= '0') && (v[n] <= '9') && (n + 1U < cap)){ out[n] = v[n]; n++; }
		out[n] = 0;
		return (n != 0U) ? TRUE : FALSE;
	}
}

boole remote_latest_release(char* tag, auint tag_size)
{
	remote_mem_t mem;
	boole ok;
	if ((tag != NULL) && (tag_size != 0U)){ tag[0] = 0; }
	mem.data = NULL;
	mem.size = 0U;
	mem.cap = 0U;
	if (!remote_http_get_ex(&mem, REMOTE_RELEASES_API, TRUE) || (mem.data == NULL)){
		remote_mem_free(&mem);
		return FALSE;
	}
	ok = remote_release_tag_from_json(mem.data, tag, tag_size);
	remote_mem_free(&mem);
	return ok;
}

boole remote_sha256_file(char const* path, char hash[65])
{
	if (hash != NULL){ hash[0] = 0; }
	return ((path != NULL) && (hash != NULL)) ? remote_file_sha256(path, hash, NULL) : FALSE;
}

boole remote_download_https(char const* url, char const* path)
{
	if ((url == NULL) || (path == NULL)){ return FALSE; }
	remove(path);
	if (remote_http_download_ex(url, path, TRUE)){ return TRUE; }
	remove(path);
	return FALSE;
}

boole remote_replay_share(char const* base_url, char const* path, char* url, auint url_size, char* status, auint status_size)
{
	char post[600];
	char link[256];
	char err[160];
	unsigned char magic[8];
	remote_mem_t mem;
	long size;
	long code = 0;
	size_t n;
	FILE* f;
	if ((url != NULL) && (url_size != 0U)){ url[0] = 0; }
	if (base_url == NULL){ base_url = "https://uzenet.us"; }
	if (!remote_library_url_ok(base_url)){
		remote_copy_status(status, status_size, "REPLAYS ARE SHARED OVER HTTPS, NOT %s", base_url);
		return FALSE;
	}
	f = (path != NULL) ? fopen(path, "rb") : NULL;
	if (f == NULL){
		remote_copy_status(status, status_size, "COULD NOT OPEN %s", (path != NULL) ? path : "THE REPLAY");
		return FALSE;
	}
	n = fread(magic, 1U, sizeof(magic), f);
	fseek(f, 0L, SEEK_END);
	size = ftell(f);
	fclose(f);
	if ((n != sizeof(magic)) || (memcmp(magic, "CUEXMRP", 8U) != 0)){
		remote_copy_status(status, status_size, "NOT A MATCH REPLAY (.CMR)");
		return FALSE;
	}
	if ((size <= 0L) || ((unsigned long)size > REMOTE_REPLAY_MAX_BYTES)){
		remote_copy_status(status, status_size, "THE REPLAY IS TOO LONG TO SHARE (%lu KB AT MOST)", REMOTE_REPLAY_MAX_BYTES / 1024UL);
		return FALSE;
	}
	n = strlen(base_url);
	while ((n > 0U) && (base_url[n - 1U] == '/')){ n--; }
	snprintf(post, sizeof(post), "%.*s/api/replays", (int)n, base_url);
	remote_state.status[0] = 0;
	if (!remote_http_upload(&mem, &code, post, path, size, remote_library_https(base_url))){
		remote_copy_status(status, status_size, "COULD NOT REACH %.*s%s%s", (int)n, base_url,
			remote_state.status[0] ? ": " : "", remote_state.status);
		return FALSE;
	}
	if ((code == 201) && (mem.data != NULL) && remote_json_find_value(mem.data, "url", link, sizeof(link), NULL) && (link[0] == '/')){
		if ((url != NULL) && (url_size != 0U)){ snprintf(url, url_size, "%.*s%s", (int)n, base_url, link); }
		remote_copy_status(status, status_size, "SHARED");
		remote_mem_free(&mem);
		return TRUE;
	}
	if ((mem.data != NULL) && remote_json_find_value(mem.data, "error", err, sizeof(err), NULL)){
		remote_copy_status(status, status_size, "%s", err);
	}else{
		remote_copy_status(status, status_size, "THE SITE REFUSED THE REPLAY (HTTP %ld)", code);
	}
	remote_mem_free(&mem);
	return FALSE;
}

int remote_library_fetch(char const* base_url, remote_library_rom_t* out, auint max, char* status, auint status_size)
{
	char url[512];
	remote_mem_t mem;
	char const* p;
	auint count = 0U;
	if (base_url == NULL){ base_url = "https://uzenet.us"; }
	if (!remote_library_url_ok(base_url)){
		remote_copy_status(status, status_size, "THE GAME LIBRARY MUST USE HTTPS, NOT %s", base_url);
		return -1;
	}
	snprintf(url, sizeof(url), "%s/api/roms", base_url);
	url[sizeof(url) - 1U] = 0;
	mem.data = NULL;
	mem.size = 0U;
	mem.cap = 0U;
	if (!remote_http_get_ex(&mem, url, remote_library_https(base_url)) || (mem.data == NULL)){
		remote_mem_free(&mem);
		remote_copy_status(status, status_size, "COULD NOT GET THE GAME LIBRARY FROM %s (IT MAY NEED SIGNING IN THERE)", (base_url != NULL) ? base_url : "");
		return -1;
	}
	if (strstr(mem.data, "\"UZENET-OFFICIAL-ROM-SET\"") == NULL){
		remote_mem_free(&mem);
		remote_copy_status(status, status_size, "%s DID NOT SEND A GAME LIBRARY", (base_url != NULL) ? base_url : "THE SITE");
		return -1;
	}
	/* Each entry starts {"id":N, ... and ends where the next one starts. Text
	** inside the descriptions has its quotes escaped, so it never looks like a key. */
	p = strstr(mem.data, "{\"id\":");
	while ((p != NULL) && (count < max)){
		char const* next = strstr(p + 6, "{\"id\":");
		remote_library_rom_t* r = &out[count];
		char num[24];
		memset(r, 0, sizeof(*r));
		if (remote_library_field(p, next, "id", num, sizeof(num))){ r->id = (auint)strtoul(num, NULL, 10); }
		if (remote_library_field(p, next, "title", r->title, sizeof(r->title)) &&
		    remote_library_field(p, next, "file_name", r->file_name, sizeof(r->file_name)) &&
		    remote_library_field(p, next, "file_size", num, sizeof(num)) &&
		    remote_library_field(p, next, "sha256", r->sha256, sizeof(r->sha256)) &&
		    (r->id != 0U) && (strlen(r->sha256) == 64U)){
			char crc[16];
			r->file_size = (uint32)strtoul(num, NULL, 10);
			/* Sites since 2026-12 list "rom_crc":"69B24B1D" ("" when unknown). */
			if (remote_library_field(p, next, "rom_crc", crc, sizeof(crc)) && (strlen(crc) == 8U) &&
			    (strspn(crc, "0123456789abcdefABCDEF") == 8U)){
				r->rom_crc = (uint32)strtoul(crc, NULL, 16);
			}
			count++;
		}
		p = next;
	}
	remote_mem_free(&mem);
	remote_copy_status(status, status_size, "%u GAMES IN THE LIBRARY", (unsigned)count);
	return (int)count;
}

/* a and b alike, ignoring case and anything but letters and digits ("Mega-Tris" = "MEGATRIS"). */
static boole remote_library_same_name(char const* a, char const* b, size_t b_len)
{
	size_t i = 0U;
	size_t j = 0U;
	boole any = FALSE;
	for (;;){
		while ((a[i] != 0) && !isalnum((unsigned char)a[i])){ i++; }
		while ((j < b_len) && !isalnum((unsigned char)b[j])){ j++; }
		if ((a[i] == 0) || (j >= b_len)){ return ((a[i] == 0) && (j >= b_len) && any) ? TRUE : FALSE; }
		if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[j])){ return FALSE; }
		any = TRUE;
		i++;
		j++;
	}
}

int remote_library_find(remote_library_rom_t const* roms, auint count, char const* title)
{
	auint i;
	if ((roms == NULL) || (title == NULL) || (title[0] == 0)){ return -1; }
	for (i = 0U; i < count; i++){
		if (remote_library_same_name(title, roms[i].title, strlen(roms[i].title))){ return (int)i; }
	}
	for (i = 0U; i < count; i++){
		char const* dot = strrchr(roms[i].file_name, '.');
		size_t stem = (dot != NULL) ? (size_t)(dot - roms[i].file_name) : strlen(roms[i].file_name);
		if (remote_library_same_name(title, roms[i].file_name, stem)){ return (int)i; }
	}
	return -1;
}

int remote_library_find_game(remote_library_rom_t const* roms, auint count, uint32 crc, char const* title, boole* other_build)
{
	auint i;
	int k;
	if (other_build != NULL){ *other_build = FALSE; }
	if (roms == NULL){ return -1; }
	if (crc != 0U){
		for (i = 0U; i < count; i++){
			if (roms[i].rom_crc == crc){ return (int)i; }
		}
	}
	k = remote_library_find(roms, count, title);
	if ((k >= 0) && (crc != 0U) && (roms[k].rom_crc != 0U)){
		/* Listed with its CRC, and it is another one: no use downloading it. */
		if (other_build != NULL){ *other_build = TRUE; }
		return -1;
	}
	return k;   /* an older site lists no CRC: checked once loaded */
}

/* The program CRC in a .uze file's header, 0 if it is not one or has none. */
static uint32 remote_uze_header_crc(char const* path)
{
	unsigned char head[512];
	FILE* f = fopen(path, "rb");
	size_t got;
	if (f == NULL){ return 0U; }
	got = fread(head, 1U, sizeof(head), f);
	fclose(f);
	if ((got != sizeof(head)) || (memcmp(head, "UZEBOX", 6U) != 0)){ return 0U; }
	return (uint32)head[334] | ((uint32)head[335] << 8) | ((uint32)head[336] << 16) | ((uint32)head[337] << 24);
}

static boole remote_find_local_in(char const* dir, uint32 crc, char* path, auint path_size)
{
	DIR* d = opendir(dir);
	struct dirent* ent;
	boole found = FALSE;
	if (d == NULL){ return FALSE; }
	while (!found && ((ent = readdir(d)) != NULL)){
		size_t n = strlen(ent->d_name);
		char full[REMOTE_ROMS_PATH_CAP];
		if ((n < 5U) || !remote_starts_with_ci(ent->d_name + n - 4U, ".uze")){ continue; }
		remote_join_path(full, sizeof(full), dir, ent->d_name);
		if (remote_uze_header_crc(full) == crc){
			remote_copy_str(path, path_size, full);
			found = TRUE;
		}
	}
	closedir(d);
	return found;
}

boole remote_library_find_local(char const* rom_dir, uint32 crc, char* path, auint path_size)
{
	char lib[REMOTE_ROMS_PATH_CAP];
	if ((path == NULL) || (path_size == 0U)){ return FALSE; }
	path[0] = 0;
	if (crc == 0U){ return FALSE; }
	if ((rom_dir == NULL) || (rom_dir[0] == 0)){ rom_dir = "."; }
	if (remote_find_local_in(rom_dir, crc, path, path_size)){ return TRUE; }
	remote_join_path(lib, sizeof(lib), rom_dir, REMOTE_LIBRARY_DIR);
	return remote_find_local_in(lib, crc, path, path_size);
}

/* A file name from the library that is safe to use as one here. */
static boole remote_library_file_name_ok(char const* name)
{
	size_t i;
	size_t n = strlen(name);
	if ((n == 0U) || (n > 60U) || (name[0] == '.')){ return FALSE; }
	for (i = 0U; i < n; i++){
		unsigned char c = (unsigned char)name[i];
		if (!isalnum(c) && (c != '.') && (c != '_') && (c != '-')){ return FALSE; }
	}
	return TRUE;
}

boole remote_library_download(char const* base_url, remote_library_rom_t const* rom, char const* rom_dir, char* path, auint path_size, char* status, auint status_size)
{
	char dir[REMOTE_ROMS_PATH_CAP];
	char part[REMOTE_ROMS_PATH_CAP + 8U];
	char url[512];
	char hash[65];
	unsigned long long size = 0U;
	if ((rom == NULL) || (path == NULL) || (path_size == 0U)){ return FALSE; }
	path[0] = 0;
	if (base_url == NULL){ base_url = "https://uzenet.us"; }
	if (!remote_library_url_ok(base_url)){
		remote_copy_status(status, status_size, "THE GAME LIBRARY MUST USE HTTPS, NOT %s", base_url);
		return FALSE;
	}
	if (!remote_library_file_name_ok(rom->file_name)){
		remote_copy_status(status, status_size, "THE LIBRARY'S FILE NAME FOR %s IS NOT USABLE", rom->title);
		return FALSE;
	}
	remote_join_path(dir, sizeof(dir), ((rom_dir != NULL) && (rom_dir[0] != 0)) ? rom_dir : ".", REMOTE_LIBRARY_DIR);
	if (!remote_mkdirs(dir)){
		remote_copy_status(status, status_size, "COULD NOT CREATE %s", dir);
		return FALSE;
	}
	remote_join_path(path, path_size, dir, rom->file_name);
	/* Already here from an earlier match. */
	if (remote_file_sha256(path, hash, &size) && (size == rom->file_size) && (strcmp(hash, rom->sha256) == 0)){
		remote_copy_status(status, status_size, "%s IS ALREADY DOWNLOADED", rom->title);
		return TRUE;
	}
	snprintf(part, sizeof(part), "%s.part", path);
	snprintf(url, sizeof(url), "%s/api/roms/%u/download", base_url, (unsigned)rom->id);
	url[sizeof(url) - 1U] = 0;
	remove(part);
	if (!remote_http_download_ex(url, part, remote_library_https(base_url))){
		remove(part);
		remote_copy_status(status, status_size, "COULD NOT DOWNLOAD %s", rom->title);
		return FALSE;
	}
	if (!remote_file_sha256(part, hash, &size) || (size != rom->file_size) || (strcmp(hash, rom->sha256) != 0)){
		remove(part);
		remote_copy_status(status, status_size, "THE DOWNLOAD OF %s FAILED ITS CHECK", rom->title);
		return FALSE;
	}
	remove(path);
	if (rename(part, path) != 0){
		remove(part);
		remote_copy_status(status, status_size, "COULD NOT SAVE %s", path);
		return FALSE;
	}
	remote_copy_status(status, status_size, "DOWNLOADED %s", rom->title);
	return TRUE;
}

#endif
