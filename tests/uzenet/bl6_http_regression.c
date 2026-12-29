/* Bootloader 6 internet access (cu_esp_boot6_api.inc) against the local server
 * tools/test_bl6_http.py runs. Usage: bl6_http_regression MODE */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <SDL2/SDL.h>
#include "../../third_party/uzenet/include/un_boot6_host.h"
#define ESP_AP_CONNECTED 1
#define CU_BOOT6_UPDATER_URL_DEFAULT "http://uzenet.us/api/roms/updater/"
static struct { unsigned state; } es = { ESP_AP_CONNECTED };
#define cu_esp_get_state() (&es)
static UnBoot6Host host, *boot6_ctx = &host;
static char last_log[80];
static uint32_t ucp_heap_free_now(void) { return 30000u; }
static void cu_boot6_log_append(const char *m) { snprintf(last_log, sizeof last_log, "%s", m); }
#include "../../cu_esp_boot6_api.inc"

static int get(const char *p, uint32_t off, void *d, size_t n, uint32_t *tot)
{ return cu_boot6_io_http_get_range(NULL, p, off, d, n, tot); }
/* As the UI does: ask again each frame while the answer is 0 (still loading). */
static int wait_for(const char *p, void *d, size_t n, uint32_t *tot, unsigned *polls)
{
    int r; uint32_t t0 = SDL_GetTicks(); *polls = 0;
    while ((r = get(p, 0, d, n, tot)) == 0) { ++*polls; assert(SDL_GetTicks() - t0 < 20000u); SDL_Delay(2); }
    return r;
}
static uint8_t want_byte(uint32_t i) { return (uint8_t)(i * 7u + (i >> 8)); }
static void download(const char *name, uint32_t size, uint32_t start)
{
    uint8_t b[512]; uint32_t tot = 0, off = start;
    while (off < size) {
        size_t n = size - off < 512u ? size - off : 512u;
        int r = get(name, off, b, n, &tot);
        assert(r == (int)n && tot == size);
        for (size_t i = 0; i < n; i++) assert(b[i] == want_byte(off + (uint32_t)i));
        off += (uint32_t)n;
    }
}
int main(int argc, char **argv)
{
    uint8_t h[512]; uint32_t tot = 0; unsigned polls; const char *mode = argc > 1 ? argv[1] : "";
    curl_global_init(CURL_GLOBAL_DEFAULT);
    host.max_online = 48;
    if (!strcmp(mode, "urls")) {
        char u[200];
        unsetenv("CUZEBOX_BL6_UPDATER_URL");
        assert(cu_b6_api_url(u, sizeof u, "/api/roms") && !strcmp(u, "https://uzenet.us/api/roms"));
        assert(cu_b6_file_url(u, sizeof u, "live.bin") && !strcmp(u, "http://uzenet.us/api/roms/updater/live.bin"));
        setenv("CUZEBOX_BL6_UPDATER_URL", "", 1); host.phase = BL6_PHASE_UI;
        assert(get("catalog.rum", 0, h, 10, &tot) == -1 && !b6_multi);
        return 0;
    }
    assert(get("catalog.rum", 0, h, 10, &tot) == -1);              /* before the UI is up */
    host.phase = BL6_PHASE_UI;
    if (!strcmp(mode, "legacy")) {                                  /* a static catalog.rum server */
        assert(wait_for("catalog.rum", h, 10, &tot, &polls) == 10 && !memcmp(h, "RUCAT3\0\0", 8) && h[8] == 1);
        assert(get("catalog.rum", 10, h, 64, NULL) == 64 && !memcmp(h, "OLDROM", 6));
        download("OLD.UZE", 3000, 0);
        cu_boot6_http_shutdown(); return 0;
    }
    if (!strcmp(mode, "down")) {
        es.state = 0; assert(get("catalog.rum", 0, h, 10, &tot) == -1 && !strcmp(host.status_msg, "WIFI NOT CONNECTED"));
        assert(get("live.bin", 0, h, 12, &tot) == -1); cu_boot6_http_shutdown(); return 0;
    }
    /* live.bin waits for the list, and neither call blocks */
    assert(get("catalog.rum", 0, h, 10, &tot) == 0 && get("live.bin", 0, h, 12, NULL) == 0 && !b6_live.e);
    assert(wait_for("catalog.rum", h, 10, &tot, &polls) == 10 && polls >= 2);
    assert(!memcmp(h, "RUCAT3\0\0", 8) && h[8] == 48 && tot == 10u + 48u * 64u && !strncmp(last_log, "CAT OK 48 ", 10));
    assert(get("catalog.rum", 11, h, 64, NULL) == -1);
    assert(get("catalog.rum", 10, h, 512, NULL) == 512);
    assert(!memcmp(h, "FIRST\0\0\0", 8) && h[8] == 7 && h[12] == 0x5D && h[15] == 0xEE);
    assert(h[21] == (BL6_RUCAT_META_VALID | BL6_RUCAT_META_HDR_CRC) && !strcmp((char *)h + 22, "FIRST.UZE"));
    assert(!strcmp((char *)h + 35, "A \"quoted\" title that is l"));   /* 26 characters, as on the ESP8266 */
    assert(!strcmp((char *)h + 64 + 22, "R2.UZE"));                    /* a name already taken */
    assert(!strcmp((char *)h + 128 + 22, "THIRD.UZE") && (h[128 + 21] & 7) == (1 | 2 << 1)); /* long name -> ID */
    host.online_count = 48;
    { int seen = 0; for (int i = 0; i < 48; i++) { assert(strcmp(host.online[i].id, "HIDDEN")); seen += !strcmp(host.online[i].id, "LATEOFF"); }
      assert(seen == 1); }                                             /* an official ROM displaces a test one */
    assert(wait_for("live.bin", h, 12, &tot, &polls) == 12 && tot == 40 && !memcmp(h, "RULIV1", 6));
    assert(get("live.bin", 12, h, 28, NULL) == 28 && !memcmp(h, "DOOM", 4));
    download("FIRST.UZE", 200000, 0);
    download("FIRST.UZE", 200000, 150000);                            /* resume */
    if (!strcmp(mode, "cut")) assert(b6_dl.e == NULL);
    assert(get("R2.UZE", 0, h, 512, NULL) == -1 && !strncmp(host.status_msg, "DL RX 1 ", 8)); /* 404 */
    assert(get("NONE.UZE", 0, h, 512, NULL) == -1);
    cu_boot6_http_shutdown(); assert(!b6_multi && !un_boot6_api_find_id("FIRST.UZE"));
    return 0;
}
