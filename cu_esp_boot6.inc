/*
 * CUzeBox-EX host adapter for UzeNet Bootloader 6 Thin-Client (BL6-RPC v1).
 * Included inside cu_esp_uzenet.c; uses the identical portable un_boot6_host.c
 * synced into third_party/uzenet/.
 */
#include "third_party/uzenet/include/un_boot6_host.h"
#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
#include <curl/curl.h>
#endif

static UnBoot6Host *boot6_ctx;
static uint8_t boot6_probe_pos;
static uint32_t boot6_pending_baud;
static bool boot6_release_pending;

#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
static CURL *boot6_curl;

typedef struct {
    uint8_t *dst;
    size_t   cap;
    size_t   used;
} CuBoot6CurlBuf;

static size_t cu_boot6_curl_write(void *ptr, size_t size, size_t nmemb, void *userdata)
{
    CuBoot6CurlBuf *b = (CuBoot6CurlBuf *)userdata;
    size_t total = size * nmemb;
    size_t avail = (b->used < b->cap) ? (b->cap - b->used) : 0u;
    size_t take = total < avail ? total : avail;
    if (take > 0u) {
        memcpy(b->dst + b->used, ptr, take);
        b->used += take;
    }
    return total;
}

/* RUCAT3 HTTP/HTTPS byte-range fetcher for CUzeBox-EX (reuses persistent libcurl
 * handle for HTTP/1.1 Keep-Alive). Enabled when CUZEBOX_BL6_UPDATER_URL is set
 * (e.g., local test server or http://uzenet.us/api/roms/updater/). */
static int cu_boot6_io_http_get_range(void *ctx, const char *path, uint32_t offset,
                                      uint8_t *dst, size_t len, uint32_t *out_total)
{
    (void)ctx;
    const char *base = getenv("CUZEBOX_BL6_UPDATER_URL");
    if (!base || !base[0] || !path || !dst || len == 0u) {
        return -1;
    }
    char url[512];
    size_t blen = strlen(base);
    int ulen = snprintf(url, sizeof(url), "%s%s%s",
                        base, (blen > 0u && base[blen - 1u] == '/') ? "" : "/", path);
    if (ulen <= 0 || (size_t)ulen >= sizeof(url)) {
        return -1;
    }
    char range[64];
    snprintf(range, sizeof(range), "%lu-%lu",
             (unsigned long)offset, (unsigned long)(offset + (uint32_t)len - 1u));

    if (!boot6_curl) {
        boot6_curl = curl_easy_init();
        if (!boot6_curl) {
            return -1;
        }
    }
    CuBoot6CurlBuf buf = { dst, len, 0u };
    curl_easy_setopt(boot6_curl, CURLOPT_URL, url);
    curl_easy_setopt(boot6_curl, CURLOPT_RANGE, range);
    curl_easy_setopt(boot6_curl, CURLOPT_WRITEFUNCTION, cu_boot6_curl_write);
    curl_easy_setopt(boot6_curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(boot6_curl, CURLOPT_CONNECTTIMEOUT_MS, 2500L);
    curl_easy_setopt(boot6_curl, CURLOPT_TIMEOUT_MS, 5000L);
    curl_easy_setopt(boot6_curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(boot6_curl, CURLOPT_FOLLOWLOCATION, 1L);

    CURLcode res = curl_easy_perform(boot6_curl);
    long http_code = 0;
    curl_easy_getinfo(boot6_curl, CURLINFO_RESPONSE_CODE, &http_code);
    if (out_total) {
        curl_off_t cl = -1;
        if (curl_easy_getinfo(boot6_curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl) == CURLE_OK && cl > 0) {
            *out_total = (uint32_t)cl;
        }
    }
    if (res != CURLE_OK || (http_code != 200L && http_code != 206L)) {
        return -1;
    }
    return (int)buf.used;
}
#endif

static bool cu_uzenet_boot6_active(void)
{
    return boot6_ctx != NULL && boot6_ctx->state != BL6_STATE_RELEASED;
}

static void cu_boot6_io_tx(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    if (len > 0) {
        un_raw_write(data, (unsigned)len);
    }
}

static void cu_boot6_io_set_baud(void *ctx, uint32_t baud)
{
    (void)ctx;
    /* Defer baud switch until the AVR has drained the preceding ACK bytes. */
    boot6_pending_baud = baud;
}

static void cu_boot6_io_release(void *ctx, uint8_t reason)
{
    (void)ctx;
    (void)reason;
    boot6_release_pending = true;
}

static void cu_uzenet_boot6_reset(void)
{
#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
    if (boot6_curl) {
        curl_easy_cleanup(boot6_curl);
        boot6_curl = NULL;
    }
#endif
    if (boot6_ctx) {
        free(boot6_ctx);
        boot6_ctx = NULL;
    }
    boot6_probe_pos = 0u;
    boot6_pending_baud = 0u;
    boot6_release_pending = false;
}

static void cu_uzenet_boot6_tick(void)
{
    if (boot6_pending_baud && un_output_empty()) {
        uint32_t b = boot6_pending_baud;
        boot6_pending_baud = 0u;
        (void)cu_esp_set_baud_rate((auint)b);
    }
    if (boot6_release_pending && un_output_empty() && !boot6_pending_baud) {
        cu_uzenet_boot6_reset();
    }
}

static boole cu_uzenet_boot6_rx_byte(uint8_t byte)
{
    static const uint8_t k_probe[4] = { BL6_PROBE_ESC, 'B', 'L', '6' };

    cu_uzenet_boot6_tick();
    if (cu_uzenet_boot6_active()) {
        un_boot6_feed(boot6_ctx, &byte, 1u);
        cu_uzenet_boot6_tick();
        return TRUE;
    }

    if (un_session.active || ucp_active) {
        boot6_probe_pos = 0u;
        return FALSE;
    }

    cu_state_esp_t *es = cu_esp_get_state();
    if (!es || es->baud_rate != BL6_BAUD_PROBE) {
        boot6_probe_pos = 0u;
        return FALSE;
    }

    if (byte == k_probe[boot6_probe_pos]) {
        boot6_probe_pos++;
        if (boot6_probe_pos == 4u) {
            boot6_probe_pos = 0u;
            boot6_ctx = (UnBoot6Host *)calloc(1u, sizeof(UnBoot6Host));
            if (!boot6_ctx) {
                return TRUE;
            }
            UnBoot6Io io;
            memset(&io, 0, sizeof(io));
            io.tx = cu_boot6_io_tx;
            io.set_baud = cu_boot6_io_set_baud;
            io.on_release = cu_boot6_io_release;
#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
            if (getenv("CUZEBOX_BL6_UPDATER_URL") != NULL) {
                io.http_get_range = cu_boot6_io_http_get_range;
            }
#endif
            un_boot6_init(boot6_ctx, &io, BL6_BAUD_CFG_1790K);
            un_boot6_feed(boot6_ctx, k_probe, sizeof(k_probe));
        }
        return TRUE;
    }

    boot6_probe_pos = (byte == BL6_PROBE_ESC) ? 1u : 0u;
    return boot6_probe_pos != 0u;
}
