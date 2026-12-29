/*
 * CUzeBox-EX host adapter for UzeNet Bootloader 6 Thin-Client (BL6-RPC v1).
 * Included inside cu_esp_uzenet.c; uses the identical portable un_boot6_host.c
 * synced into third_party/uzenet/.
 */
#include "third_party/uzenet/include/un_boot6_host.h"
#include <time.h>
#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
#include <curl/curl.h>
#endif

static UnBoot6Host *boot6_ctx;
static UnBoot6DeltaCache boot6_delta_cache;
static uint8_t boot6_probe_pos;
/* Firmware un_boot6_service(): release after 1.8 s with the AVR still in
 * INIT/WAIT_TICK (missed 1B 'U' 'N' <cfg>) or 15 s without any RX. */
#define CU_BOOT6_INIT_IDLE_MS 1800u
#define CU_BOOT6_IDLE_TIMEOUT_MS 15000u
static uint32_t boot6_last_rx_cyc;
/* RAM-only one-shot handoffs (un_boot6_ram_return / un_boot6_ram_boot):
 * survive AVR resets, consumed at the next BL6 init, never persisted. */
static char boot6_ram_return[13];
static char boot6_ram_boot[24];
/* Firmware Kconfig UN_BOOT6_UPDATER_URL default. */
#define CU_BOOT6_UPDATER_URL_DEFAULT "http://uzenet.us/api/roms/updater/"
static void cu_boot6_lan_close_all(void);
static bool cu_boot6_lan_ensure_listen(void);
static void cu_boot6_lan_finish(void *ctx, bool ok, uint16_t pages_written,
                                uint16_t pages_unchanged, const char *err_msg);
static void cu_boot6_lan_refresh_ip(UnBoot6Host *h);
static void cu_boot6_app_dbg_tick(void);

/* ---- Opt-in :6060 App Debug bridge (firmware un_boot6.inc un_app_dbg_*) ---- */
static bool     boot6_app_dbg_enabled;
static uint8_t  boot6_app_dbg_cols = 86u;
static uint8_t  boot6_app_dbg_rows = 24u;
static uint8_t  boot6_app_dbg_scr_req;
static uint8_t  boot6_app_dbg_scr_ready;
static uint16_t boot6_app_dbg_btn;
static uint8_t  boot6_app_dbg_key;
static uint8_t *boot6_app_dbg_scr;
static uint16_t boot6_app_dbg_scr_cap;
static uint32_t boot6_app_dbg_scr_ms;
static uint32_t boot6_app_dbg_poll_ms;
static char     boot6_app_dbg_msg[48];

static void cu_app_dbg_free_scr(void)
{
    if (boot6_app_dbg_scr) {
        free(boot6_app_dbg_scr);
        boot6_app_dbg_scr = NULL;
    }
    boot6_app_dbg_scr_cap = 0u;
    boot6_app_dbg_scr_ready = 0u;
}

static void cu_app_dbg_set(bool on, uint8_t cols, uint8_t rows)
{
    if (on) {
        boot6_app_dbg_enabled = true;
        if (cols != 0u && rows != 0u && (uint16_t)cols * (uint16_t)rows <= 2400u) {
            if (cols != boot6_app_dbg_cols || rows != boot6_app_dbg_rows) {
                cu_app_dbg_free_scr();
                boot6_app_dbg_cols = cols;
                boot6_app_dbg_rows = rows;
            }
        }
        (void)cu_boot6_lan_ensure_listen();
    } else {
        boot6_app_dbg_enabled = false;
        boot6_app_dbg_scr_req = 0u;
        boot6_app_dbg_btn = 0u;
        boot6_app_dbg_key = 0u;
        cu_app_dbg_free_scr();
        if (!boot6_ctx) {
            cu_boot6_lan_close_all();
        }
    }
}

static void cu_app_dbg_fill_info(coproc_sys_app_dbg_t *out, bool consume)
{
    memset(out, 0, sizeof(*out));
    out->enabled = boot6_app_dbg_enabled ? 1u : 0u;
    uint32_t ip_be = ucp_sta_ip_be();
    memcpy(out->ip, &ip_be, 4u);
    out->scr_req = boot6_app_dbg_scr_req;
    out->btn = boot6_app_dbg_btn;
    out->key = boot6_app_dbg_key;
    if (consume) {
        boot6_app_dbg_btn = 0u;
        boot6_app_dbg_key = 0u;
    }
}

static bool cu_app_dbg_scr_chunk(uint16_t off, const uint8_t *data, uint16_t len)
{
    uint16_t total = (uint16_t)boot6_app_dbg_cols * (uint16_t)boot6_app_dbg_rows;
    if (!total || total > 2400u || off >= total || !len) return false;
    if (!boot6_app_dbg_scr || boot6_app_dbg_scr_cap != total) {
        cu_app_dbg_free_scr();
        boot6_app_dbg_scr = (uint8_t *)malloc(total);
        if (!boot6_app_dbg_scr) return false;
        memset(boot6_app_dbg_scr, ' ', total);
        boot6_app_dbg_scr_cap = total;
    }
    uint16_t take = (uint16_t)(total - off);
    if (len < take) take = len;
    memcpy(boot6_app_dbg_scr + off, data, take);
    boot6_app_dbg_scr_ms = un_ms;
    if ((uint32_t)off + (uint32_t)take >= (uint32_t)total) {
        boot6_app_dbg_scr_ready = 1u;
        boot6_app_dbg_scr_req = 0u;
    }
    return true;
}

static void cu_app_dbg_set_msg(const char *s, size_t len)
{
    size_t mo = 0u;
    for (size_t i = 0u; i < len && s[i] && mo + 1u < sizeof(boot6_app_dbg_msg); ++i) {
        char ch = s[i];
        if (ch == '"' || ch == '\\') ch = '\'';
        else if ((unsigned char)ch < 0x20u || (unsigned char)ch > 0x7Eu) ch = ' ';
        boot6_app_dbg_msg[mo++] = ch;
    }
    boot6_app_dbg_msg[mo] = '\0';
}
static uint32_t boot6_pending_baud;
/* un_boot6_io_set_baud: after at_port_wait_write_complete() the firmware
 * waits un_boot6_delay_us(prev <= 19200 ? 3000 : 2000) before switching. */
static bool     boot6_baud_settling;
static uint32_t boot6_baud_settle_at;
static bool boot6_release_pending;
static UnBoot6Prefs boot6_mem_prefs;
static bool boot6_has_mem_prefs;
/* Realistic ESP8266 RX_TOUT=1 + RTOS wakeup turnaround (~160 us = ~4580 AVR cyc) */
#define CU_BOOT6_ESP8266_TURNAROUND_CYC 4580u
static uint8_t boot6_tx_q[2048];
static uint16_t boot6_tx_q_head;
static uint16_t boot6_tx_q_len;
static uint32_t boot6_tx_ready_cyc;
static bool boot6_esp8266_timing;
static bool boot6_pa7_gate;
static bool boot6_need_pace_gap;
static bool boot6_pace_armed;
static bool boot6_pa7_waiting;
static uint32_t boot6_pa7_wait_at;

#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
/* CUZEBOX_BL6_UPDATER_URL overrides the firmware's built-in updater base;
 * set it empty to disable BL6 HTTP entirely. */
static const char *cu_boot6_updater_url(void)
{
    const char *base = getenv("CUZEBOX_BL6_UPDATER_URL");
    return base ? base : CU_BOOT6_UPDATER_URL_DEFAULT;
}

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

/* "Content-Range: bytes a-b/TOTAL" gives the file size the firmware reports
 * (offset + Content-Length of its open-ended "Range: bytes=offset-"). */
static size_t cu_boot6_curl_header(char *buf, size_t size, size_t nitems, void *userdata)
{
    uint32_t *total = (uint32_t *)userdata;
    size_t n = size * nitems;
    static const char k[] = "content-range:";
    if (n > sizeof(k) - 1u) {
        size_t i = 0u;
        while (i < sizeof(k) - 1u && (char)(buf[i] | 0x20) == k[i]) i++;
        if (i == sizeof(k) - 1u) {
            const char *slash = memchr(buf, '/', n);
            if (slash && (size_t)(slash - buf) + 1u < n && slash[1] >= '0' && slash[1] <= '9') {
                *total = (uint32_t)strtoul(slash + 1, NULL, 10);
            }
        }
    }
    return n;
}

/* RUCAT3 / public ROM byte-range fetcher, mirroring un_boot6_esp_http_range()
 * plain-HTTP path: requires a station IP, never follows redirects, offset 0
 * accepts 200/206 and offset > 0 only 206, a 5 s socket timeout (4 s for
 * live.bin), and one retry when an opened stream yields no bytes. Reuses one
 * libcurl handle for keep-alive. The firmware's async HTTPS /api/roms JSON
 * catalog fallback is not modelled. */
static int cu_boot6_io_http_get_range(void *ctx, const char *path, uint32_t offset,
                                      uint8_t *dst, size_t len, uint32_t *out_total)
{
    (void)ctx;
    const char *base = cu_boot6_updater_url();
    if (!base[0] || !path || !dst || len == 0u) {
        return -1;
    }
    /* un_b6_sta_ip4() == 0 -> no request. */
    if (!(cu_esp_get_state()->state & ESP_AP_CONNECTED)) {
        return -1;
    }
    /* Keep cold boot instant: catalog fetch only once the UI is up. */
    if (strcmp(path, "catalog.rum") == 0 && offset == 0u &&
        (!boot6_ctx || boot6_ctx->phase != BL6_PHASE_UI)) {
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
    long timeout_s = (strcmp(path, "live.bin") == 0) ? 4L : 5L;

    for (unsigned attempt = 0u; attempt < 2u; ++attempt) {
        if (!boot6_curl) {
            boot6_curl = curl_easy_init();
            if (!boot6_curl) {
                return -1;
            }
        }
        CuBoot6CurlBuf buf = { dst, len, 0u };
        uint32_t range_total = 0u;
        curl_easy_setopt(boot6_curl, CURLOPT_URL, url);
        curl_easy_setopt(boot6_curl, CURLOPT_RANGE, range);
        curl_easy_setopt(boot6_curl, CURLOPT_WRITEFUNCTION, cu_boot6_curl_write);
        curl_easy_setopt(boot6_curl, CURLOPT_WRITEDATA, &buf);
        curl_easy_setopt(boot6_curl, CURLOPT_HEADERFUNCTION, cu_boot6_curl_header);
        curl_easy_setopt(boot6_curl, CURLOPT_HEADERDATA, &range_total);
        curl_easy_setopt(boot6_curl, CURLOPT_CONNECTTIMEOUT, timeout_s);
        /* SO_RCVTIMEO equivalent: abort after timeout_s without progress. */
        curl_easy_setopt(boot6_curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(boot6_curl, CURLOPT_LOW_SPEED_TIME, timeout_s);
        curl_easy_setopt(boot6_curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(boot6_curl, CURLOPT_FOLLOWLOCATION, 0L);

        CURLcode res = curl_easy_perform(boot6_curl);
        long http_code = 0;
        curl_easy_getinfo(boot6_curl, CURLINFO_RESPONSE_CODE, &http_code);
        bool ok_st = (offset == 0u && (http_code == 200L || http_code == 206L)) ||
                     (offset > 0u && http_code == 206L);
        if (res != CURLE_OK && buf.used == 0u && http_code == 0L) {
            return -1; /* open failed: the firmware does not retry */
        }
        if (!ok_st) {
            return -1;
        }
        if (out_total) {
            if (http_code == 206L && range_total > 0u) {
                *out_total = range_total;
            } else {
                curl_off_t cl = -1;
                if (curl_easy_getinfo(boot6_curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl) == CURLE_OK && cl > 0) {
                    *out_total = (uint32_t)cl;
                }
            }
        }
        if (buf.used > 0u) {
            return (int)buf.used;
        }
        /* Opened but empty: close the stream and retry once. */
        curl_easy_cleanup(boot6_curl);
        boot6_curl = NULL;
    }
    return -1;
}
#endif

/* Prefs persist like NVS: CUZEBOX_BL6_PREFS_PATH, else a file next to the
 * emulator config (derived from cu_uzenet_set_config_path), else RAM only.
 * An empty CUZEBOX_BL6_PREFS_PATH forces RAM only. */
static const char *cu_boot6_prefs_path(void)
{
    static char derived[sizeof(un_profiles_path) + 16];
    static const char k_suffix[] = ".uzenet-profiles.bin";
    const char *env = getenv("CUZEBOX_BL6_PREFS_PATH");
    if (env) {
        return env[0] ? env : NULL;
    }
    size_t n = strlen(un_profiles_path), k = sizeof(k_suffix) - 1u;
    if (n <= k || strcmp(un_profiles_path + n - k, k_suffix) != 0) {
        return NULL; /* no emulator config path was set */
    }
    snprintf(derived, sizeof(derived), "%.*s.uzenet-bl6-prefs.bin", (int)(n - k), un_profiles_path);
    return derived;
}

static bool cu_boot6_io_load_prefs(void *ctx, UnBoot6Prefs *out)
{
    (void)ctx;
    if (!out) {
        return false;
    }
    const char *path = cu_boot6_prefs_path();
    if (path) {
        FILE *f = fopen(path, "rb");
        if (f) {
            memset(out, 0, sizeof(*out));
            size_t got = fread(out, 1u, sizeof(*out), f);
            fclose(f);
            if (got >= offsetof(UnBoot6Prefs, lan_push)) {
                boot6_mem_prefs = *out;
                boot6_has_mem_prefs = true;
                return true;
            }
            return false;
        }
    }
    if (boot6_has_mem_prefs) {
        *out = boot6_mem_prefs;
        return true;
    }
    return false;
}

static bool cu_boot6_io_save_prefs(void *ctx, const UnBoot6Prefs *in)
{
    (void)ctx;
    if (!in) {
        return false;
    }
    boot6_mem_prefs = *in;
    boot6_has_mem_prefs = true;
    const char *path = cu_boot6_prefs_path();
    if (!path) {
        return true;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        return false;
    }
    size_t wrote = fwrite(in, 1u, sizeof(*in), f);
    fclose(f);
    return wrote == sizeof(*in);
}

static void cu_boot6_default_prefs(UnBoot6Prefs *p)
{
    memset(p, 0, sizeof(*p));
    p->magic = BL6_PREFS_MAGIC;
    p->version = BL6_PREFS_VERSION;
    p->theme_preset = BL6_THEME_DEFAULT;
    p->sfx_mode = BL6_SFX_MODE_SFX;
    p->custom_fg = 0xFFu;
    p->custom_bg = 0x00u;
    p->custom_accent = 0xF8u;
}

void cu_uzenet_unreturn_query(char *out_rom, auint out_cap, auint *out_sticky)
{
    UnBoot6Prefs p;
    if (!cu_boot6_io_load_prefs(NULL, &p) || p.magic != BL6_PREFS_MAGIC || p.version < 2u) {
        cu_boot6_default_prefs(&p);
    }
    p.return_rom[12] = '\0';
    if (out_rom && out_cap > 0u) {
        snprintf(out_rom, out_cap, "%s", p.return_rom);
    }
    if (out_sticky) {
        *out_sticky = p.return_sticky ? 1u : 0u;
    }
}

int cu_uzenet_unreturn_set(const char *rom, auint sticky)
{
    if (!rom || sticky > 1u) {
        return -1;
    }
    char clean[13];
    size_t n = 0u;
    while (rom[n] != '\0') {
        unsigned char c = (unsigned char)rom[n];
        if (n >= 12u) {
            return -1;
        }
        if (c >= 'a' && c <= 'z') {
            c = (unsigned char)(c - 32u);
        }
        bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '.' || c == '_' || c == '-';
        if (!ok) {
            return -1;
        }
        clean[n++] = (char)c;
    }
    clean[n] = '\0';

    UnBoot6Prefs p;
    if (!cu_boot6_io_load_prefs(NULL, &p) || p.magic != BL6_PREFS_MAGIC ||
        (p.version != 1u && p.version != BL6_PREFS_VERSION)) {
        cu_boot6_default_prefs(&p);
    }
    p.magic = BL6_PREFS_MAGIC;
    p.version = BL6_PREFS_VERSION;
    memcpy(p.return_rom, clean, sizeof(p.return_rom));
    p.return_sticky = (clean[0] != '\0' && sticky != 0u) ? 1u : 0u;
    return cu_boot6_io_save_prefs(NULL, &p) ? 0 : -1;
}

static bool cu_uzenet_boot6_active(void)
{
    return boot6_ctx != NULL && boot6_ctx->state != BL6_STATE_RELEASED;
}

/* ---- un_boot6.inc prefs helpers used by SYS_CTL ---- */
static unsigned char cu_boot6_83_char(unsigned char c)
{
    if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32u);
    return ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') ? c : 0u;
}

static bool cu_boot6_sanitize_83(const char *src, char dst[13])
{
    size_t n = 0u;
    while (src[n] != '\0') {
        if (n >= 12u) return false;
        unsigned char c = (unsigned char)src[n];
        unsigned char u = (c == '.') ? '.' : cu_boot6_83_char(c);
        if (!u) return false;
        dst[n++] = (char)u;
    }
    dst[n] = '\0';
    return true;
}

static bool cu_boot6_sanitize_target(const char *src, char dst[24])
{
    size_t n = 0u;
    while (src[n] != '\0') {
        if (n >= 23u) return false;
        unsigned char c = (unsigned char)src[n];
        unsigned char u = cu_boot6_83_char(c);
        if (!u && c != '.' && c != '@' && c != ':' && c != '/') return false;
        dst[n++] = (char)(u ? u : c);
    }
    dst[n] = '\0';
    return true;
}

static void cu_boot6_load_or_default(UnBoot6Prefs *p)
{
    if (!cu_boot6_io_load_prefs(NULL, p) || p->magic != BL6_PREFS_MAGIC ||
        p->version < 1u || p->version > BL6_PREFS_VERSION) {
        cu_boot6_default_prefs(p);
    }
    p->magic = BL6_PREFS_MAGIC;
    p->version = BL6_PREFS_VERSION;
    p->return_rom[12] = '\0';
}

/* COPROC_SYS_BL6_* (firmware un_sys_ctl.inc, CONFIG_UN_BOOT6_HOST block). */
static boole cu_boot6_sys_ctl(uint8_t op, uint8_t flags, const uint8_t *data, uint16_t data_len,
                              uint8_t *out_status, uint8_t *out_buf, uint16_t out_cap,
                              uint16_t *out_len)
{
    uint8_t st = COPROC_SYS_ST_OK;
    *out_len = 0u;
    switch (op) {
    case COPROC_SYS_BL6_GET: {
        coproc_sys_bl6_info_t bi;
        memset(&bi, 0, sizeof(bi));
        UnBoot6Prefs p;
        cu_boot6_load_or_default(&p);
        bi.presence = p.hide_presence ? 0u : 1u;
        bi.lan_push = p.lan_push ? 1u : 0u;
        bi.theme_preset = p.theme_preset;
        bi.custom_fg = p.custom_fg; bi.custom_bg = p.custom_bg; bi.custom_accent = p.custom_accent;
        if (boot6_ram_return[0]) {
            memcpy(bi.return_rom, boot6_ram_return, sizeof(boot6_ram_return));
        } else {
            bi.return_sticky = p.return_sticky ? 1u : 0u;
            memcpy(bi.return_rom, p.return_rom, sizeof(p.return_rom));
        }
        memcpy(bi.boot_target, boot6_ram_boot, sizeof(bi.boot_target) - 1u);
        if (out_cap < sizeof(bi)) { *out_status = COPROC_SYS_ST_FAILED; return FALSE; }
        memcpy(out_buf, &bi, sizeof(bi));
        *out_len = (uint16_t)sizeof(bi);
        *out_status = COPROC_SYS_ST_OK;
        return TRUE;
    }
    case COPROC_SYS_BL6_SET_RETURN:
    case COPROC_SYS_BL6_SET_BOOT: {
        char raw[24], clean[24];
        size_t n = data_len < sizeof(raw) - 1u ? data_len : sizeof(raw) - 1u;
        if (n) memcpy(raw, data, n);
        raw[n] = '\0';
        if (op == COPROC_SYS_BL6_SET_BOOT) {
            /* RAM boot: un_boot6_set_pending_boot() at the next BL6 init. */
            if (!cu_boot6_sanitize_target(raw, clean)) { st = COPROC_SYS_ST_BAD_ARG; break; }
            memcpy(boot6_ram_boot, clean, sizeof(boot6_ram_boot));
            break;
        }
        if (!cu_boot6_sanitize_83(raw, clean)) { st = COPROC_SYS_ST_BAD_ARG; break; }
        if (clean[0] && !flags) {
            /* flags=0: RAM-only one-shot return (no prefs write). */
            memcpy(boot6_ram_return, clean, sizeof(boot6_ram_return));
            break;
        }
        /* flags=1 (or empty name): sticky return saved in the BL6 prefs. */
        boot6_ram_return[0] = '\0';
        UnBoot6Prefs p;
        cu_boot6_load_or_default(&p);
        if (clean[0] || p.return_rom[0] || p.return_sticky) {
            memcpy(p.return_rom, clean, sizeof(p.return_rom));
            p.return_sticky = (clean[0] && flags) ? 1u : 0u;
            if (!cu_boot6_io_save_prefs(NULL, &p)) st = COPROC_SYS_ST_FAILED;
        }
        break;
    }
    case COPROC_SYS_BL6_SET_PRESENCE:
    case COPROC_SYS_BL6_SET_THEME:
    case COPROC_SYS_BL6_SET_PUSH: {
        if (op == COPROC_SYS_BL6_SET_THEME && data_len < 3u) { st = COPROC_SYS_ST_BAD_ARG; break; }
        UnBoot6Prefs p;
        cu_boot6_load_or_default(&p);
        if (op == COPROC_SYS_BL6_SET_PRESENCE) p.hide_presence = flags ? 0u : 1u;
        else if (op == COPROC_SYS_BL6_SET_PUSH) p.lan_push = flags ? 1u : 0u;
        else { p.theme_preset = BL6_THEME_CUSTOM; p.custom_fg = data[0]; p.custom_bg = data[1]; p.custom_accent = data[2]; }
        if (!cu_boot6_io_save_prefs(NULL, &p)) st = COPROC_SYS_ST_FAILED;
        break;
    }
    case COPROC_SYS_APP_DBG: {
        uint8_t sub = flags;
        if (sub == COPROC_APP_DBG_ENABLE) {
            uint8_t cols = data_len >= 1u ? data[0] : 0u;
            uint8_t rows = data_len >= 2u ? data[1] : 0u;
            cu_app_dbg_set(true, cols, rows);
            coproc_sys_app_dbg_t info;
            cu_app_dbg_fill_info(&info, false);
            if (out_cap < sizeof(info)) { *out_status = COPROC_SYS_ST_FAILED; return FALSE; }
            memcpy(out_buf, &info, sizeof(info));
            *out_len = (uint16_t)sizeof(info);
            *out_status = COPROC_SYS_ST_OK;
            return TRUE;
        } else if (sub == COPROC_APP_DBG_POLL) {
            coproc_sys_app_dbg_t info;
            cu_app_dbg_fill_info(&info, true);
            if (out_cap < sizeof(info)) { *out_status = COPROC_SYS_ST_FAILED; return FALSE; }
            memcpy(out_buf, &info, sizeof(info));
            *out_len = (uint16_t)sizeof(info);
            *out_status = COPROC_SYS_ST_OK;
            return TRUE;
        } else if (sub == COPROC_APP_DBG_DISABLE) {
            cu_app_dbg_set(false, 0u, 0u);
        } else if (sub == COPROC_APP_DBG_SCR) {
            if (data_len < 3u) { st = COPROC_SYS_ST_BAD_ARG; break; }
            uint16_t off = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
            if (!cu_app_dbg_scr_chunk(off, data + 2u, (uint16_t)(data_len - 2u))) {
                st = COPROC_SYS_ST_FAILED;
            }
        } else if (sub == COPROC_APP_DBG_MSG) {
            cu_app_dbg_set_msg((const char *)data, data_len);
        } else {
            st = COPROC_SYS_ST_BAD_ARG;
        }
        break;
    }
    default:
        st = COPROC_SYS_ST_UNSUPPORTED;
        break;
    }
    *out_status = st;
    return st == COPROC_SYS_ST_OK;
}

/* ---- /log ring (un_boot6_log_append, 512 B, only while LAN Push is on) ---- */
#define CU_BOOT6_LOG_CAP 512u
static char boot6_log_buf[CU_BOOT6_LOG_CAP];
static uint16_t boot6_log_len;

static void cu_boot6_log_append(const char *msg)
{
    if (!msg || !msg[0] || !boot6_ctx || !boot6_ctx->lan_push) return;
    char line[76];
    uint32_t ms = (uint32_t)(((uint64_t)cu_avr_get_state()->cycle * 1000u /
                              ESP_UZEBOX_CORE_FREQUENCY) % 100000u);
    int n = snprintf(line, sizeof(line), "[%05lu] %.64s\n", (unsigned long)ms, msg);
    if (n <= 0) return;
    size_t ln = ((size_t)n >= sizeof(line)) ? (sizeof(line) - 1u) : (size_t)n;
    if ((size_t)boot6_log_len + ln >= CU_BOOT6_LOG_CAP) {
        size_t cut = (size_t)boot6_log_len / 2u;
        while (cut < (size_t)boot6_log_len && boot6_log_buf[cut] != '\n') cut++;
        if (cut < (size_t)boot6_log_len) cut++;
        size_t rem = (cut < (size_t)boot6_log_len) ? ((size_t)boot6_log_len - cut) : 0u;
        if (rem) memmove(boot6_log_buf, boot6_log_buf + cut, rem);
        boot6_log_len = (uint16_t)rem;
    }
    memcpy(boot6_log_buf + boot6_log_len, line, ln);
    boot6_log_len = (uint16_t)(boot6_log_len + ln);
    boot6_log_buf[boot6_log_len] = '\0';
}

static void cu_boot6_log_cb(void *ctx, const char *msg)
{
    (void)ctx;
    cu_boot6_log_append(msg);
}

/* ---- LAN Dev Push listener (firmware un_boot6.inc lan_poll/lan_read/lan_finish) ----
 * Active only while BL6 is open and prefs lan_push=1. Host sockets bind
 * CUZEBOX_BL6_LAN_BIND (default 127.0.0.1) : CUZEBOX_BL6_LAN_PORT (default
 * 6060, the firmware's BL6_LAN_PUSH_PORT). Endpoints, 511-byte header cap,
 * replies and timeouts follow the firmware. */
#if !defined(__EMSCRIPTEN__)
#define CU_BOOT6_LAN 1
static ucp_sock_t boot6_lan_srv = UCP_INVALID_SOCK;
static ucp_sock_t boot6_lan_cli = UCP_INVALID_SOCK;
static uint8_t boot6_lan_pre[512];
static uint16_t boot6_lan_pre_pos, boot6_lan_pre_len;
static bool boot6_lan_lz4;
static uint8_t boot6_lan_lz4_buf[544];
static bool boot6_lan_listen_failed;

static const char *cu_boot6_lan_bind(void)
{
    const char *b = getenv("CUZEBOX_BL6_LAN_BIND");
    return (b && b[0]) ? b : "127.0.0.1";
}

static uint16_t cu_boot6_lan_port(void)
{
    const char *p = getenv("CUZEBOX_BL6_LAN_PORT");
    if (p && p[0]) {
        long v = strtol(p, NULL, 10);
        if (v > 0 && v < 65536) return (uint16_t)v;
    }
    return (uint16_t)BL6_LAN_PUSH_PORT;
}

static void cu_boot6_lan_set_nonblock(ucp_sock_t fd, bool on)
{
#ifdef _WIN32
    u_long mode = on ? 1u : 0u;
    (void)ioctlsocket(fd, FIONBIO, &mode);
#else
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
#endif
}

static void cu_boot6_lan_timeouts(ucp_sock_t fd, unsigned rcv_ms, unsigned snd_ms)
{
#ifdef _WIN32
    DWORD r = rcv_ms, s = snd_ms;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&r, sizeof(r));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&s, sizeof(s));
#else
    struct timeval r = { (time_t)(rcv_ms / 1000u), (suseconds_t)((rcv_ms % 1000u) * 1000u) };
    struct timeval s = { (time_t)(snd_ms / 1000u), (suseconds_t)((snd_ms % 1000u) * 1000u) };
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &r, sizeof(r));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &s, sizeof(s));
#endif
}

static bool cu_boot6_lan_write_all(ucp_sock_t fd, const void *p, size_t n)
{
    const char *c = (const char *)p;
    while (n > 0u) {
        int w = (int)send(fd, c, (int)n, 0);
        if (w <= 0) return false;
        c += w;
        n -= (size_t)w;
    }
    return true;
}

static bool cu_boot6_strncaseeq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0u; i < n; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return false;
        if (!x) return true;
    }
    return true;
}

static void cu_boot6_lan_refresh_ip(UnBoot6Host *h)
{
    if (!h) return;
    const char *ip = cu_boot6_lan_bind();
    if (strcmp(ip, "0.0.0.0") == 0) {
        ip = "127.0.0.1";
    }
    un_boot6_set_lan_ip(h, ip);
}

static void cu_boot6_lan_close_client(void)
{
    if (boot6_lan_cli != UCP_INVALID_SOCK) {
        ucp_sock_close(boot6_lan_cli);
        boot6_lan_cli = UCP_INVALID_SOCK;
    }
    boot6_lan_lz4 = false;
    boot6_lan_pre_pos = boot6_lan_pre_len = 0u;
}

static void cu_boot6_lan_close_all(void)
{
    cu_boot6_lan_close_client();
    if (boot6_lan_srv != UCP_INVALID_SOCK) {
        ucp_sock_close(boot6_lan_srv);
        boot6_lan_srv = UCP_INVALID_SOCK;
    }
    boot6_lan_listen_failed = false;
}

static bool cu_boot6_lan_ensure_listen(void)
{
    if (boot6_lan_srv != UCP_INVALID_SOCK) return true;
    if (boot6_lan_listen_failed) return false; /* do not retry bind every frame */
    ucp_sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == UCP_INVALID_SOCK) return false;
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    cu_boot6_lan_set_nonblock(fd, true);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(cu_boot6_lan_port());
    addr.sin_addr.s_addr = inet_addr(cu_boot6_lan_bind());
    if (addr.sin_addr.s_addr == INADDR_NONE ||
        bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 1) != 0) {
        ucp_sock_close(fd);
        boot6_lan_listen_failed = true;
        return false;
    }
    boot6_lan_srv = fd;
    return true;
}

static void cu_boot6_lan_send_hdr(ucp_sock_t cli, const char *code, size_t len)
{
    char hbuf[80];
    int hlen = snprintf(hbuf, sizeof(hbuf),
                        "HTTP/1.1 %s\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
                        code, (unsigned)len);
    if (hlen > 0) (void)cu_boot6_lan_write_all(cli, hbuf, (size_t)hlen);
}

static void cu_boot6_lan_send_http(ucp_sock_t cli, const char *code, const char *body)
{
    const char *b = body ? body : "";
    size_t blen = strlen(b);
    cu_boot6_lan_send_hdr(cli, code, blen);
    if (blen > 0u) (void)cu_boot6_lan_write_all(cli, b, blen);
}

static void cu_boot6_lan_finish_cli(ucp_sock_t cli)
{
    /* Let the client send FIN first (100 ms drain), as the firmware does. */
    cu_boot6_lan_timeouts(cli, 100u, 100u);
    char drain[16];
    while (recv(cli, drain, sizeof(drain), 0) > 0) {}
    if (cli == boot6_lan_cli) boot6_lan_cli = UCP_INVALID_SOCK;
    ucp_sock_close(cli);
    cu_boot6_lan_close_client();
}

static void cu_boot6_lan_reply_close(ucp_sock_t cli, const char *code, const char *err)
{
    char body[64];
    body[0] = '\0';
    if (err) snprintf(body, sizeof(body), "{\"ok\":0,\"e\":\"%.40s\"}\n", err);
    cu_boot6_lan_send_http(cli, code, body);
    cu_boot6_lan_finish_cli(cli);
}

static bool cu_boot6_lan_poll(void *ctx, UnBoot6LanReq *out_req)
{
    (void)ctx;
    if (boot6_ctx) {
        if (!out_req || (!boot6_ctx->lan_push && !boot6_app_dbg_enabled)) return false;
        if (!boot6_ctx->lan_ip[0]) cu_boot6_lan_refresh_ip(boot6_ctx);
    } else if (!boot6_app_dbg_enabled) {
        return false;
    }
    if (!cu_boot6_lan_ensure_listen()) return false;
    struct sockaddr_in peer;
    socklen_t plen = sizeof(peer);
    ucp_sock_t cli = accept(boot6_lan_srv, (struct sockaddr *)&peer, &plen);
    if (cli == UCP_INVALID_SOCK) return false;
    cu_boot6_lan_set_nonblock(cli, false);
    cu_boot6_lan_timeouts(cli, 3000u, 3000u);
    cu_boot6_lan_close_client();

    size_t got = 0u, hdr_end = 0u;
    while (got < 511u) {
        int r = (int)recv(cli, (char *)boot6_lan_pre + got, (int)(511u - got), 0);
        if (r <= 0) break;
        got += (size_t)r;
        boot6_lan_pre[got] = '\0';
        char *sep = strstr((char *)boot6_lan_pre, "\r\n\r\n");
        if (sep) {
            hdr_end = (size_t)(sep - (char *)boot6_lan_pre) + 4u;
            break;
        }
    }
    if (hdr_end == 0u) {
        cu_boot6_lan_reply_close(cli, "400 Bad Request", NULL);
        return false;
    }

    char *hdr = (char *)boot6_lan_pre;
    /* Opt-in sticky :6060 App Debug toggle: GET /dbg[?on=0|1&c=86&r=24] */
    if (strncmp(hdr, "GET /dbg", 8u) == 0 && (hdr[8] == ' ' || hdr[8] == '?')) {
        if (hdr[8] == '?') {
            bool on = boot6_app_dbg_enabled;
            uint8_t cols = 0u, rows = 0u;
            char *sp = strchr(hdr + 9u, ' ');
            char *q = hdr + 9u;
            while (sp && q < sp) {
                char *amp = q;
                while (amp < sp && *amp != '&') amp++;
                if ((size_t)(amp - q) > 3u && q[0] == 'o' && q[1] == 'n' && q[2] == '=') {
                    on = (q[3] != '0');
                } else if ((size_t)(amp - q) > 2u && q[1] == '=') {
                    unsigned long v = strtoul(q + 2u, NULL, 10);
                    if (q[0] == 'c' && v > 0u && v <= 100u) cols = (uint8_t)v;
                    else if (q[0] == 'r' && v > 0u && v <= 40u) rows = (uint8_t)v;
                }
                q = (amp < sp) ? (amp + 1u) : sp;
            }
            cu_app_dbg_set(on, cols, rows);
        }
        char body[96];
        snprintf(body, sizeof(body),
                 "{\"ok\":1,\"dbg\":%u,\"cols\":%u,\"rows\":%u}\n",
                 boot6_app_dbg_enabled ? 1u : 0u,
                 (unsigned)boot6_app_dbg_cols, (unsigned)boot6_app_dbg_rows);
        cu_boot6_lan_send_http(cli, "200 OK", body);
        cu_boot6_lan_finish_cli(cli);
        return false;
    }

    if (strncmp(hdr, "GET /s", 6u) == 0 && (hdr[6] == ' ' || hdr[6] == '?')) {
        if (!boot6_ctx) {
            uint8_t ipb[4];
            uint32_t ip_be = ucp_sta_ip_be();
            memcpy(ipb, &ip_be, 4u);
            char ipbuf[16];
            snprintf(ipbuf, sizeof(ipbuf), "%u.%u.%u.%u",
                     (unsigned)ipb[0], (unsigned)ipb[1], (unsigned)ipb[2], (unsigned)ipb[3]);
            char body[280];
            snprintf(body, sizeof(body),
                     "{\"ok\":1,\"mode\":\"app\",\"dbg\":1,\"ip\":\"%s\",\"fw\":\"%08lX\",\"h\":0,\"l\":0"
                     ",\"wnd\":%u,\"nbp\":%u,\"otams\":%u,\"cols\":%u,\"rows\":%u,\"scr\":%u,\"sreq\":%u,\"msg\":\"%s\"}\n",
                     ipbuf, (unsigned long)ucp_fw_current_build_id(),
                     (unsigned)ucp_net_buf_tcp_wnd, (unsigned)ucp_net_buf_profile,
                     (unsigned)ucp_net_buf_ota_ms,
                     (unsigned)boot6_app_dbg_cols, (unsigned)boot6_app_dbg_rows,
                     (boot6_app_dbg_scr_ready && boot6_app_dbg_scr) ? 1u : 0u,
                     (unsigned)boot6_app_dbg_scr_req, boot6_app_dbg_msg);
            cu_boot6_lan_send_http(cli, "200 OK", body);
            cu_boot6_lan_finish_cli(cli);
            return false;
        }
        UnBoot6Host *bh = boot6_ctx;
        uint8_t cur_sel = (bh->view_mode == BL6_VIEW_ONLINE) ? bh->online_sel_idx
                          : (bh->view_mode == BL6_VIEW_SETTINGS ? bh->settings_sel
                             : (bh->view_mode == BL6_VIEW_LIVE ? bh->live_sel_idx : bh->sel_idx));
        uint8_t cur_top = (bh->view_mode == BL6_VIEW_ONLINE) ? bh->online_scroll_top
                          : (bh->view_mode == BL6_VIEW_LIVE ? bh->live_scroll_top : bh->scroll_top);
        char smsg[48];
        size_t mo = 0u;
        for (size_t i = 0u; bh->status_msg[i] && mo + 1u < sizeof(smsg); ++i) {
            char ch = bh->status_msg[i];
            if (ch == '"' || ch == '\\') ch = '\'';
            else if ((unsigned char)ch < 0x20u || (unsigned char)ch > 0x7Eu) ch = ' ';
            smsg[mo++] = ch;
        }
        smsg[mo] = '\0';
        char body[296];
        /* Heap figures (h/l) and UART nudge count (ndg) are ESP-only; the emulator reports 0. */
        snprintf(body, sizeof(body),
                 "{\"ok\":1,\"sd\":%u,\"ip\":\"%s\",\"lz4\":%u,\"fw\":\"%08lX\",\"h\":%lu,\"l\":%lu"
                 ",\"v\":%u,\"ph\":%u,\"st\":%u,\"sel\":%u,\"top\":%u,\"roms\":%u,\"net\":%u,"
                 "\"mx\":%d,\"my\":%d,\"cat\":%u,\"ndg\":0,\"dbg\":%u,\"msg\":\"%s\"}\n",
                 bh->sd_ok ? 1u : 0u, bh->lan_ip,
                 cu_uzenet_has(CU_UN_FEAT_COPROC) ? 1u : 0u,
                 (unsigned long)ucp_fw_current_build_id(), 0ul, 0ul,
                 (unsigned)bh->view_mode, (unsigned)bh->phase, (unsigned)bh->state,
                 (unsigned)cur_sel, (unsigned)cur_top,
                 (unsigned)bh->rom_count, (unsigned)bh->online_count,
                 (int)bh->mouse_x, (int)bh->mouse_y, 0u,
                 boot6_app_dbg_enabled ? 1u : 0u, smsg);
        cu_boot6_lan_send_http(cli, "200 OK", body);
        cu_boot6_lan_finish_cli(cli);
        return false;
    }

    if (strncmp(hdr, "GET /scr", 8u) == 0 && (hdr[8] == ' ' || hdr[8] == '?')) {
        if (!boot6_ctx) {
            bool want_fresh = (hdr[8] == '?' && strstr(hdr + 9, "fresh=1") != NULL);
            if (want_fresh || !boot6_app_dbg_scr_ready || !boot6_app_dbg_scr) {
                boot6_app_dbg_scr_req = 1u;
                boot6_app_dbg_scr_ready = 0u;
                boot6_app_dbg_scr_ms = un_ms;
                cu_boot6_lan_send_http(cli, "202 Accepted", "{\"ok\":0,\"pending\":1}\n");
                cu_boot6_lan_finish_cli(cli);
                return false;
            }
            uint16_t total = (uint16_t)boot6_app_dbg_cols * (uint16_t)boot6_app_dbg_rows;
            uint8_t ahdr[8] = { 'B', 'L', '6', 'A', boot6_app_dbg_cols, boot6_app_dbg_rows, 0u, 0u };
            cu_boot6_lan_send_hdr(cli, "200 OK", sizeof(ahdr) + total);
            (void)cu_boot6_lan_write_all(cli, ahdr, sizeof(ahdr));
            (void)cu_boot6_lan_write_all(cli, boot6_app_dbg_scr, total);
            boot6_app_dbg_scr_ms = un_ms;
            if (!(hdr[8] == '?' && strstr(hdr + 9, "cached=1") != NULL)) {
                boot6_app_dbg_scr_ready = 0u;
            }
            cu_boot6_lan_finish_cli(cli);
            return false;
        }
        UnBoot6Host *bh = boot6_ctx;
        const uint8_t *cfont = bh->font_is_custom ? bh->ram_font : NULL;
        uint8_t shdr[16] = {
            'B', 'L', '6', 'S', BL6_COLS, BL6_VISIBLE_ROWS, cfont ? 1u : 0u, bh->view_mode,
            (uint8_t)((uint16_t)bh->mouse_x & 0xFFu), (uint8_t)(((uint16_t)bh->mouse_x >> 8) & 0xFFu),
            (uint8_t)((uint16_t)bh->mouse_y & 0xFFu), (uint8_t)(((uint16_t)bh->mouse_y >> 8) & 0xFFu),
            (bh->view_mode == BL6_VIEW_ONLINE) ? bh->online_sel_idx : bh->sel_idx,
            bh->rom_count, bh->online_count, bh->phase
        };
        const struct { const void *p; uint16_t n; } parts[9] = {
            { shdr, sizeof(shdr) },
            { bh->vram, BL6_COLS * BL6_VISIBLE_ROWS },
            { bh->pal_fg, 16u },
            { bh->pal_bg, 16u },
            { bh->linecol, BL6_VISIBLE_LINES },
            { bh->ui_ctrl, sizeof(bh->ui_ctrl) },
            { bh->icon_u.icons.icon_buf, 256u },
            { bh->cur_buf, sizeof(bh->cur_buf) },
            { cfont, cfont ? BL6_RAM_FONT_SIZE : 0u }
        };
        size_t pay_len = 0u;
        for (unsigned i = 0u; i < 9u; ++i) pay_len += parts[i].n;
        cu_boot6_lan_send_hdr(cli, "200 OK", pay_len);
        for (unsigned i = 0u; i < 9u; ++i) {
            if (parts[i].n) (void)cu_boot6_lan_write_all(cli, parts[i].p, parts[i].n);
        }
        cu_boot6_lan_finish_cli(cli);
        return false;
    }

    if (strncmp(hdr, "GET /log", 8u) == 0 && (hdr[8] == ' ' || hdr[8] == '?')) {
        bool do_clr = (hdr[8] == '?' && strstr(hdr + 9, "clr=1") != NULL);
        size_t llen = boot6_log_len;
        cu_boot6_lan_send_hdr(cli, "200 OK", llen);
        if (llen > 0u) (void)cu_boot6_lan_write_all(cli, boot6_log_buf, llen);
        if (do_clr) boot6_log_len = 0u;
        cu_boot6_lan_finish_cli(cli);
        return false;
    }

    if (strncmp(hdr, "GET /in", 7u) == 0 && (hdr[7] == ' ' || hdr[7] == '?')) {
        uint16_t mask = 0u;
        bool is_mouse = false;
        UnBoot6Host *bh = boot6_ctx;
        uint8_t mx = bh ? (uint8_t)(bh->mouse_x < 0 ? 0 : (bh->mouse_x > 227 ? 227 : bh->mouse_x)) : 0u;
        uint8_t my = bh ? (uint8_t)(bh->mouse_y < 0 ? 0 : (bh->mouse_y >= (int16_t)BL6_VISIBLE_LINES ? (int)(BL6_VISIBLE_LINES - 1u) : (int)bh->mouse_y)) : 0u;
        uint8_t kb = 0u;
        uint8_t hold = 2u;
        if (hdr[7] == '?') {
            char *sp = strchr(hdr + 8u, ' ');
            char *q = hdr + 8u;
            while (sp && q < sp) {
                char *amp = q;
                while (amp < sp && *amp != '&') amp++;
                if ((size_t)(amp - q) > 2u && q[1] == '=') {
                    unsigned long v = strtoul(q + 2u, NULL, (q[0] == 'm' || q[0] == 'k') ? 16 : 10);
                    if (q[0] == 'm') mask |= (uint16_t)v;
                    else if (q[0] == 'k') kb = (uint8_t)v;
                    else if (q[0] == 'x') { mx = (uint8_t)(v > 227u ? 227u : v); is_mouse = true; }
                    else if (q[0] == 'y') { my = (uint8_t)(v >= BL6_VISIBLE_LINES ? (BL6_VISIBLE_LINES - 1u) : v); is_mouse = true; }
                    else if (q[0] == 'c') {
                        is_mouse = true;
                        if (q[2] == 'L' || q[2] == 'l') mask |= BL6_MOUSE_BTN_L;
                        if (q[2] == 'R' || q[2] == 'r') mask |= BL6_MOUSE_BTN_R;
                    } else if (q[0] == 'n') {
                        hold = (uint8_t)(v == 0u ? 1u : (v > 60u ? 60u : v));
                    }
                }
                q = (amp < sp) ? (amp + 1u) : sp;
            }
        }
        if (bh) {
            un_boot6_inject_input(bh, mask, is_mouse, mx, my, kb, hold);
        } else {
            boot6_app_dbg_btn |= mask;
            if (kb) boot6_app_dbg_key = kb;
        }
        cu_boot6_lan_send_http(cli, "200 OK", "{\"ok\":1}\n");
        cu_boot6_lan_finish_cli(cli);
        return false;
    }

    bool is_sd_ep = (strncmp(hdr, "POST /sd", 8u) == 0 && (hdr[8] == ' ' || hdr[8] == '?'));
    bool is_w_ep  = (strncmp(hdr, "POST /w", 7u) == 0 && (hdr[7] == ' ' || hdr[7] == '?'));
    bool is_p_ep  = (strncmp(hdr, "POST /p", 7u) == 0 && (hdr[7] == ' ' || hdr[7] == '?'));
    if (!is_p_ep && !is_sd_ep && !is_w_ep) {
        cu_boot6_lan_reply_close(cli, "404 Not Found", NULL);
        return false;
    }
    if (!boot6_ctx || !out_req) {
        cu_boot6_lan_reply_close(cli, "503 Service Unavailable", "app_mode");
        return false;
    }

    memset(out_req, 0, sizeof(*out_req));
    if (is_sd_ep || is_w_ep) out_req->no_boot = 1u;
    size_t ep_end = is_sd_ep ? 8u : 7u;
    if (hdr[ep_end] == '?') {
        char *sp = strchr(hdr + ep_end + 1u, ' ');
        char *q = hdr + ep_end + 1u;
        while (sp && q < sp) {
            char *amp = q;
            while (amp < sp && *amp != '&') amp++;
            size_t qlen = (size_t)(amp - q);
            if (qlen >= 2u && q[0] == 'f' && q[1] == '=') {
                char raw[16];
                size_t rn = qlen - 2u;
                if (rn == 0u || rn >= sizeof(raw)) {
                    cu_boot6_lan_reply_close(cli, "400 Bad Request", "bad name");
                    return false;
                }
                memcpy(raw, q + 2u, rn);
                raw[rn] = '\0';
                if (!cu_boot6_sanitize_83(raw, out_req->save_name)) {
                    cu_boot6_lan_reply_close(cli, "400 Bad Request", "bad name");
                    return false;
                }
            } else if (qlen == 6u && strncmp(q, "boot=", 5u) == 0 &&
                       (q[5] == '0' || q[5] == '1')) {
                out_req->no_boot = (q[5] == '0') ? 1u : 0u;
            }
            q = (amp < sp) ? (amp + 1u) : sp;
        }
    }
    if ((is_sd_ep || is_w_ep) && out_req->save_name[0] == '\0') {
        cu_boot6_lan_reply_close(cli, "400 Bad Request", "need ?f=NAME");
        return false;
    }

    /* Content-Length, optional C:<hex crc32>, T:<title>, Z:1 (chunked LZ4), U:<raw_len> */
    uint32_t clen = 0u, ulen = 0u;
    bool use_lz4 = false;
    char *line = strstr(hdr, "\r\n");
    while (line && (size_t)(line - hdr) + 2u < hdr_end) {
        line += 2u;
        char *eol = strstr(line, "\r\n");
        if (!eol || eol == line) break;
        size_t llen = (size_t)(eol - line);
        if (llen > 15u && cu_boot6_strncaseeq(line, "Content-Length:", 15u)) {
            clen = (uint32_t)strtoul(line + 15u, NULL, 10);
        } else if (llen > 2u && line[1] == ':') {
            const char *v = line + 2u;
            while (v < eol && *v == ' ') v++;
            char k = (char)(line[0] | 0x20);
            if (k == 'c') out_req->crc32 = (uint32_t)strtoul(v, NULL, 16);
            else if (k == 'z') use_lz4 = (v < eol && *v == '1');
            else if (k == 'u') ulen = (uint32_t)strtoul(v, NULL, 10);
            else if (k == 't') {
                size_t tn = (size_t)(eol - v);
                if (tn > 28u) tn = 28u;
                memcpy(out_req->title, v, tn);
                out_req->title[tn] = '\0';
            }
        } else if (llen >= 7u && cu_boot6_strncaseeq(line, "Expect:", 7u)) {
            (void)cu_boot6_lan_write_all(cli, "HTTP/1.1 100 Continue\r\n\r\n", 25u);
        }
        line = eol;
    }
    if (clen == 0u || (use_lz4 && ulen == 0u)) {
        cu_boot6_lan_reply_close(cli, "400 Bad Request", "no len");
        return false;
    }
    if (use_lz4) {
        /* Chunked LZ4 needs the coprocessor's decoder (CONFIG_UN_COPROC). */
        if (!cu_uzenet_has(CU_UN_FEAT_COPROC)) {
            cu_boot6_lan_reply_close(cli, "400 Bad Request", "no lz4");
            return false;
        }
        boot6_lan_lz4 = true;
    }
    cu_boot6_lan_timeouts(cli, 15000u, 5000u);
    out_req->size = use_lz4 ? ulen : clen;
    boot6_lan_cli = cli;
    boot6_lan_pre_pos = (uint16_t)hdr_end;
    boot6_lan_pre_len = (uint16_t)got;
    return true;
}

static int cu_boot6_lan_read_raw(uint8_t *dst, size_t len)
{
    size_t have = 0u;
    if (boot6_lan_pre_pos < boot6_lan_pre_len) {
        size_t avail = (size_t)(boot6_lan_pre_len - boot6_lan_pre_pos);
        size_t take = avail < len ? avail : len;
        memcpy(dst, boot6_lan_pre + boot6_lan_pre_pos, take);
        boot6_lan_pre_pos = (uint16_t)(boot6_lan_pre_pos + (uint16_t)take);
        have += take;
    }
    while (have < len) {
        int r = (int)recv(boot6_lan_cli, (char *)dst + have, (int)(len - have), 0);
#ifndef _WIN32
        if (r < 0 && errno == EINTR) continue;
#endif
        if (r <= 0) return -1;
        have += (size_t)r;
    }
    return (int)have;
}

static int cu_boot6_lan_read(void *ctx, uint32_t offset, uint8_t *dst, size_t len)
{
    (void)ctx;
    (void)offset;
    if (boot6_lan_cli == UCP_INVALID_SOCK || !dst || len == 0u) return -1;
    if (boot6_lan_lz4) {
        uint8_t hdr2[2];
        if (cu_boot6_lan_read_raw(hdr2, 2u) != 2) return -1;
        uint16_t flen = (uint16_t)hdr2[0] | ((uint16_t)hdr2[1] << 8);
        if (flen == 0u || flen > sizeof(boot6_lan_lz4_buf)) return -1;
        if (cu_boot6_lan_read_raw(boot6_lan_lz4_buf, flen) != (int)flen) return -1;
        int dec = coproc_lz4_decompress_block(boot6_lan_lz4_buf, flen, dst, (uint32_t)len);
        return (dec == (int)len) ? dec : -1;
    }
    return cu_boot6_lan_read_raw(dst, len);
}

static void cu_boot6_lan_finish(void *ctx, bool ok, uint16_t pages_written,
                                uint16_t pages_unchanged, const char *err_msg)
{
    (void)ctx;
    if (boot6_lan_cli != UCP_INVALID_SOCK) {
        char body[96];
        if (ok && boot6_ctx && boot6_ctx->net_dl_to_sd) {
            snprintf(body, sizeof(body),
                     "{\"ok\":1,\"sd\":\"%.12s\",\"bytes\":%lu,\"boot\":%u}\n",
                     boot6_ctx->lan_filename,
                     (unsigned long)boot6_ctx->net_dl_total,
                     (unsigned)boot6_ctx->net_dl_auto_boot);
        } else if (ok) {
            snprintf(body, sizeof(body), "{\"ok\":1,\"w\":%u,\"u\":%u}\n",
                     (unsigned)pages_written, (unsigned)pages_unchanged);
        } else {
            snprintf(body, sizeof(body), "{\"ok\":0,\"e\":\"%.40s\"}\n",
                     (err_msg && err_msg[0]) ? err_msg : "fail");
        }
        cu_boot6_lan_send_http(boot6_lan_cli, ok ? "200 OK" : "400 Bad Request", body);
        if (!ok) {
            /* Half-close and drain unread POST bytes so the 400 arrives before close. */
#ifdef _WIN32
            (void)shutdown(boot6_lan_cli, SD_SEND);
#else
            (void)shutdown(boot6_lan_cli, SHUT_WR);
#endif
            cu_boot6_lan_set_nonblock(boot6_lan_cli, true);
            char sink[64];
            for (uint8_t i = 0u; i < 4u; ++i) {
                while (recv(boot6_lan_cli, sink, sizeof(sink), 0) > 0) {}
            }
        }
    }
    cu_boot6_lan_close_client();
}
#else
static void cu_boot6_lan_refresh_ip(UnBoot6Host *h) { (void)h; }
static void cu_boot6_lan_close_all(void) {}
static bool cu_boot6_lan_ensure_listen(void) { return false; }
static bool cu_boot6_lan_poll(void *ctx, UnBoot6LanReq *out_req) { (void)ctx; (void)out_req; return false; }
static int cu_boot6_lan_read(void *ctx, uint32_t offset, uint8_t *dst, size_t len)
{ (void)ctx; (void)offset; (void)dst; (void)len; return -1; }
static void cu_boot6_lan_finish(void *ctx, bool ok, uint16_t pages_written,
                                uint16_t pages_unchanged, const char *err_msg)
{ (void)ctx; (void)ok; (void)pages_written; (void)pages_unchanged; (void)err_msg; }
#endif

static uint32_t cu_boot6_pace_cyc(void)
{
    bool blank_prog = (boot6_ctx != NULL &&
                       (boot6_ctx->ui_ctrl[BL6_CTRL_VIDEO_FLAGS] & BL6_VFLAG_BLANK_PROG) != 0u);
    uint32_t pace_us;
    if (boot6_ctx != NULL && (boot6_ctx->avr_flags & BL6_FLAG_FAST_SD)) {
        pace_us = blank_prog ? 11u : 16u;
    } else if (blank_prog) {
        pace_us = (boot6_ctx != NULL && (boot6_ctx->avr_flags & BL6_FLAG_FAST_PROG)) ? 52u : 80u;
    } else {
        pace_us = 110u;
    }
    return (pace_us * 28636u) / 1000u;
}

static void cu_boot6_io_set_pa7_gate(void *ctx, bool enabled)
{
    (void)ctx;
    boot6_pa7_gate = enabled;
}

static void cu_boot6_tx_q_push(const uint8_t *data, size_t len)
{
    for (size_t i = 0u; i < len; ++i) {
        uint16_t idx = (uint16_t)((boot6_tx_q_head + boot6_tx_q_len) % sizeof(boot6_tx_q));
        boot6_tx_q[idx] = data[i];
        boot6_tx_q_len++;
    }
}

static void cu_boot6_tx_q_flush_all(void)
{
    while (boot6_tx_q_len > 0u) {
        uint16_t contig = (uint16_t)(sizeof(boot6_tx_q) - boot6_tx_q_head);
        if (contig > boot6_tx_q_len) {
            contig = boot6_tx_q_len;
        }
        un_raw_write(boot6_tx_q + boot6_tx_q_head, contig);
        boot6_tx_q_head = (uint16_t)((boot6_tx_q_head + contig) % sizeof(boot6_tx_q));
        boot6_tx_q_len = (uint16_t)(boot6_tx_q_len - contig);
    }
    boot6_tx_q_head = 0u;
}

static void cu_boot6_io_tx(void *ctx, const uint8_t *data, size_t len)
{
    (void)ctx;
    if (len == 0u) {
        return;
    }
    if ((boot6_esp8266_timing || boot6_pa7_gate) && len <= (size_t)(sizeof(boot6_tx_q) - boot6_tx_q_len)) {
        if (boot6_tx_q_len == 0u) {
            uint32_t now_cyc = (uint32_t)cu_avr_get_state()->cycle;
            boot6_tx_ready_cyc = boot6_esp8266_timing
                ? (now_cyc + CU_BOOT6_ESP8266_TURNAROUND_CYC)
                : now_cyc;
        }
        cu_boot6_tx_q_push(data, len);
        return;
    }
    cu_boot6_tx_q_flush_all();
    un_raw_write(data, (unsigned)len);
}

static void cu_boot6_io_set_baud(void *ctx, uint32_t baud)
{
    (void)ctx;
    /* Defer baud switch until the AVR has drained the preceding ACK bytes. */
    boot6_pending_baud = baud;
}

static bool cu_boot6_io_get_sys_info(void *ctx, bool check_pki, UnBoot6SysInfo *out)
{
    (void)ctx;
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->wifi_connected = 1u;
    out->rssi = -45;
    out->fw_build = ucp_fw_current_build_id();
    time_t now = time(NULL);
    struct tm *lt = localtime(&now);
    if (lt) {
        out->time_valid = 1u;
        out->hour = (uint8_t)lt->tm_hour;
        out->minute = (uint8_t)lt->tm_min;
    }
    snprintf(out->ssid, sizeof(out->ssid), "CUzeBox-EX");
    if (check_pki) {
        out->pki_checked = 1u;
        out->pki_mask = 0x07u;
    }
    return true;
}

static bool cu_boot6_sys_call(uint8_t op, uint8_t flags, const void *in, uint16_t ilen,
                              void *out, uint16_t olen)
{
    coproc_cmd_sys_ctl_t cmd;
    uint8_t st = COPROC_SYS_ST_FAILED;
    uint8_t buf[COPROC_MAX_PAYLOAD];
    uint16_t len = 0u;
    memset(&cmd, 0, sizeof(cmd));
    cmd.op = op;
    cmd.flags = flags;
    if (ucp_host_sys_ctl(NULL, &cmd, (const uint8_t *)in, ilen, &st, buf, sizeof(buf), &len) != 0 ||
        st != COPROC_SYS_ST_OK) {
        return false;
    }
    if (out) {
        if (len < olen) return false;
        memcpy(out, buf, olen);
    }
    return true;
}

/* firmware un_boot6_sys_action(): BL6 Settings actions run the same SYS_CTL
 * operations a coprocessor client would. */
static bool cu_boot6_io_run_sys_action(void *ctx, uint8_t action, const char *arg1,
                                       const char *arg2, char *out_msg, size_t cap)
{
    (void)ctx;
    if (action == BL6_SYS_ACT_LINK_TEST) {
        coproc_sys_link_test_t lt;
        if (cu_boot6_sys_call(COPROC_SYS_LINK_TEST, 0u, NULL, 0u, &lt, sizeof(lt))) {
            if (lt.stage == COPROC_LINK_TEST_OK) {
                snprintf(out_msg, cap, "LINK OK (%ums)", (unsigned)lt.elapsed_ms);
                return true;
            }
            snprintf(out_msg, cap, "LINK FAIL ST=%u E=%d", (unsigned)lt.stage, (int)lt.tls_err);
            return false;
        }
        snprintf(out_msg, cap, "LINK TEST BUSY/FAIL");
        return false;
    }
    if (action == BL6_SYS_ACT_CRASH_CLEAR) {
        (void)cu_boot6_sys_call(COPROC_SYS_CRASH_CLEAR, 0u, NULL, 0u, NULL, 0u);
        snprintf(out_msg, cap, "CRASH RECORD CLEARED");
        return true;
    }
    if (action == BL6_SYS_ACT_ROOM_TOGGLE) {
        coproc_sys_room_info_t ri;
        memset(&ri, 0, sizeof(ri));
        (void)cu_boot6_sys_call(COPROC_SYS_ROOM_CTL, 0xFFu, NULL, 0u, &ri, sizeof(ri));
        /* Cycle: OFF (0) -> AUTO (3) -> HOST (1) -> JOIN (2) -> OFF (0). */
        uint8_t next = (ri.mode == 0u) ? 3u : (ri.mode == 3u) ? 1u : (ri.mode == 1u) ? 2u : 0u;
        uint8_t slot0 = 0u;
        if (cu_boot6_sys_call(COPROC_SYS_ROOM_CTL, next, &slot0, 1u, &ri, sizeof(ri))) {
            snprintf(out_msg, cap, "LAN ROOM: %s",
                     next == 0u ? "OFF" : (next == 1u ? "HOST" : (next == 2u ? "JOIN" : "AUTO")));
            return true;
        }
        snprintf(out_msg, cap, "LAN ROOM UNSUPPORTED");
        return false;
    }
    if (action == BL6_SYS_ACT_WIFI_JOIN) {
        if (!arg1 || !arg1[0]) {
            snprintf(out_msg, cap, "SSID REQUIRED");
            return false;
        }
        size_t slen = strnlen(arg1, 32u);
        size_t plen = arg2 ? strnlen(arg2, 64u) : 0u;
        uint8_t buf[98];
        buf[0] = (uint8_t)slen;
        buf[1] = (uint8_t)plen;
        memcpy(buf + 2u, arg1, slen);
        if (plen) memcpy(buf + 2u + slen, arg2, plen);
        bool ok = cu_boot6_sys_call(COPROC_SYS_WIFI_JOIN, 1u, buf, (uint16_t)(2u + slen + plen), NULL, 0u);
        if (ok) snprintf(out_msg, cap, "JOINING %.20s...", arg1);
        else snprintf(out_msg, cap, "WIFI JOIN FAILED");
        return ok;
    }
    return false;
}

static void cu_boot6_io_release(void *ctx, uint8_t reason)
{
    (void)ctx;
    if (reason == BL6_RELEASE_BOOT_SD) {
        memset(&boot6_delta_cache, 0, sizeof(boot6_delta_cache));
    }
    boot6_pa7_gate = false;
    boot6_release_pending = true;
}

/* firmware un_boot6_free_delta_cache(): the coprocessor reclaims the LAN
 * delta-push cache; BL6 re-attaches an empty one lazily while LAN Push is on. */
static void cu_uzenet_boot6_free_delta_cache(void)
{
    memset(&boot6_delta_cache, 0, sizeof(boot6_delta_cache));
    if (boot6_ctx) boot6_ctx->io.delta_cache = NULL;
}

static void cu_boot6_app_dbg_tick(void)
{
    if (!boot6_app_dbg_enabled || boot6_ctx) return;
    if (boot6_app_dbg_scr && (uint32_t)(un_ms - boot6_app_dbg_scr_ms) >= 15000u) {
        cu_app_dbg_free_scr();
    }
    if ((uint32_t)(un_ms - boot6_app_dbg_poll_ms) < 25u) return;
    boot6_app_dbg_poll_ms = un_ms;
    (void)cu_boot6_lan_poll(NULL, NULL);
}

static void cu_uzenet_boot6_release_inner(bool full_reset)
{
#if defined(ENABLE_REMOTE_ROMS_LIBCURL)
    if (boot6_curl) {
        curl_easy_cleanup(boot6_curl);
        boot6_curl = NULL;
    }
#endif
    if (full_reset || !boot6_app_dbg_enabled) {
        cu_boot6_lan_close_all();
        boot6_log_len = 0u;
    } else {
        boot6_app_dbg_scr_ready = 0u;
        boot6_app_dbg_scr_req = 0u;
        boot6_app_dbg_btn = 0u;
        boot6_app_dbg_key = 0u;
    }
    if (full_reset) {
        boot6_app_dbg_enabled = false;
        boot6_app_dbg_cols = 86u;
        boot6_app_dbg_rows = 24u;
        boot6_app_dbg_scr_req = 0u;
        boot6_app_dbg_btn = 0u;
        boot6_app_dbg_key = 0u;
        boot6_app_dbg_msg[0] = '\0';
        cu_app_dbg_free_scr();
    }
    if (boot6_ctx) {
        free(boot6_ctx);
        boot6_ctx = NULL;
    }
    boot6_probe_pos = 0u;
    boot6_pending_baud = 0u;
    boot6_baud_settling = false;
    boot6_release_pending = false;
    boot6_tx_q_head = 0u;
    boot6_tx_q_len = 0u;
    boot6_tx_ready_cyc = 0u;
    boot6_esp8266_timing = false;
    boot6_pa7_gate = false;
    boot6_need_pace_gap = false;
    boot6_pace_armed = false;
    boot6_pa7_waiting = false;
}

static void cu_uzenet_boot6_reset(void)
{
    cu_uzenet_boot6_release_inner(true);
}

/* firmware un_boot6_io_tx() with the PA7 gate on: each byte waits for PA7 LOW
 * (at most 40 ms), an empty TX FIFO and the per-byte pace gap. The gap is
 * dropped when PA7 rises and falls again, or when the AVR sends something. */
static void cu_boot6_gate_service(uint32_t now_cyc)
{
    if (un_line_high()) {
        if (!boot6_pa7_waiting) {
            boot6_pa7_waiting = true;
            boot6_pa7_wait_at = now_cyc;
        }
        if ((uint32_t)(now_cyc - boot6_pa7_wait_at) < cu_uzenet_us_to_cycles(40000u)) return;
    } else if (boot6_pa7_waiting) {
        boot6_pa7_waiting = false;
        boot6_need_pace_gap = false;
        boot6_pace_armed = false;
    }
    if (!un_output_empty()) return;
    if (boot6_need_pace_gap && !boot6_pace_armed) {
        boot6_tx_ready_cyc = now_cyc + cu_boot6_pace_cyc();
        boot6_pace_armed = true;
    }
    if ((int32_t)(now_cyc - boot6_tx_ready_cyc) < 0) return;
    uint8_t b = boot6_tx_q[boot6_tx_q_head];
    boot6_tx_q_head = (uint16_t)((boot6_tx_q_head + 1u) % sizeof(boot6_tx_q));
    if (--boot6_tx_q_len == 0u) boot6_tx_q_head = 0u;
    un_raw_write(&b, 1u);
    boot6_need_pace_gap = true;
    boot6_pace_armed = false;
    boot6_pa7_waiting = un_line_high(); /* the 40 ms cap is per byte */
    boot6_pa7_wait_at = now_cyc;
}

static void cu_uzenet_boot6_tick(void)
{
    if (boot6_tx_q_len > 0u) {
        uint32_t now_cyc = (uint32_t)cu_avr_get_state()->cycle;
        if (boot6_pa7_gate) {
            cu_boot6_gate_service(now_cyc);
        } else if ((int32_t)(now_cyc - boot6_tx_ready_cyc) >= 0) {
            cu_boot6_tx_q_flush_all();
        }
    }
    if (cu_uzenet_boot6_active() && !boot6_release_pending) {
        /* un_boot6_service(): idle release (cold-boot miss / AVR stopped ticking). */
        uint32_t idle_ms = (boot6_ctx->phase == BL6_PHASE_INIT &&
                            boot6_ctx->state == BL6_STATE_WAIT_TICK &&
                            !boot6_ctx->pa7_flow_active)
                           ? CU_BOOT6_INIT_IDLE_MS : CU_BOOT6_IDLE_TIMEOUT_MS;
        uint32_t idle_cyc = (uint32_t)((uint64_t)idle_ms * ESP_UZEBOX_CORE_FREQUENCY / 1000u);
        uint32_t now_cyc = (uint32_t)cu_avr_get_state()->cycle;
        if ((uint32_t)(now_cyc - boot6_last_rx_cyc) >= idle_cyc) {
            if (boot6_ctx->lan_dl_active) {
                cu_boot6_lan_finish(NULL, false, 0u, 0u, "avr timeout");
            }
            /* Restore 9600 for the next probe, then release. */
            boot6_ctx->state = BL6_STATE_RELEASED;
            boot6_pending_baud = (cu_esp_get_state()->baud_rate != BL6_BAUD_PROBE) ? BL6_BAUD_PROBE : 0u;
            boot6_release_pending = true;
        } else {
            /* Lazily attach the delta-push cache only while LAN Push is on. */
            if (boot6_ctx->lan_push && !boot6_ctx->io.delta_cache) {
                boot6_ctx->io.delta_cache = &boot6_delta_cache;
            } else if (!boot6_ctx->lan_push) {
                if (!boot6_app_dbg_enabled) cu_boot6_lan_close_all();
                if (boot6_ctx->io.delta_cache) {
                    memset(&boot6_delta_cache, 0, sizeof(boot6_delta_cache));
                    boot6_ctx->io.delta_cache = NULL;
                }
            }
        }
    }
    if (boot6_pending_baud && boot6_tx_q_len == 0u && un_output_empty()) {
        uint32_t now_cyc = (uint32_t)cu_avr_get_state()->cycle;
        if (!boot6_baud_settling) {
            uint32_t prev = (uint32_t)cu_esp_get_state()->baud_rate;
            boot6_baud_settling = true;
            boot6_baud_settle_at = now_cyc + cu_uzenet_us_to_cycles(prev <= 19200u ? 3000u : 2000u);
        }
        if ((int32_t)(now_cyc - boot6_baud_settle_at) >= 0) {
            uint32_t b = boot6_pending_baud;
            boot6_pending_baud = 0u;
            boot6_baud_settling = false;
            (void)cu_esp_set_baud_rate((auint)b);
        }
    }
    if (boot6_release_pending && boot6_tx_q_len == 0u && un_output_empty() && !boot6_pending_baud) {
        cu_uzenet_boot6_release_inner(false);
    }
    cu_boot6_app_dbg_tick();
}

/* un_boot6_eligible(): 9600-ish baud, no PA7 session, no ticket capture and
 * no boot-stream ownership. */
static bool cu_uzenet_boot6_eligible(void)
{
    cu_state_esp_t *es = cu_esp_get_state();
    return !un_capture && !un_session.active && !ucp_active &&
           !(cu_boot_stream_enabled() && un_boot_owned()) &&
           es && es->baud_rate >= 9200u && es->baud_rate <= 10000u;
}

static boole cu_uzenet_boot6_rx_byte(uint8_t byte)
{
    static const uint8_t k_probe[4] = { BL6_PROBE_ESC, 'B', 'L', '6' };

    cu_uzenet_boot6_tick();
    if (cu_uzenet_boot6_active()) {
        boot6_last_rx_cyc = (uint32_t)cu_avr_get_state()->cycle;
        boot6_need_pace_gap = false;
        boot6_pace_armed = false;
        un_boot6_feed(boot6_ctx, &byte, 1u);
        cu_uzenet_boot6_tick();
        return TRUE;
    }

    if (!cu_uzenet_has(CU_UN_FEAT_BOOT6)) {
        boot6_probe_pos = 0u;
        return FALSE;
    }
    /* Not eligible: the firmware's probe does not read the byte at all, so a
     * partial prefix simply stays pending. */
    if (!cu_uzenet_boot6_eligible()) {
        return FALSE;
    }

    cu_state_esp_t *es = cu_esp_get_state();
    if (byte == k_probe[boot6_probe_pos]) {
        boot6_probe_pos++;
        if (boot6_probe_pos == 4u) {
            boot6_probe_pos = 0u;
            if (umx_h_ctx) {
                DIAGNOSTIC(DIAG_ESP_LEAK, 1U);
                cu_uzenet_unmux_reset();
            }
            if (ucp_ctx) {
                DIAGNOSTIC(DIAG_ESP_LEAK, 2U);
                cu_uzenet_coproc_exit();
            }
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
            io.http_get_range = cu_boot6_io_http_get_range;
#endif
            io.load_prefs = cu_boot6_io_load_prefs;
            io.save_prefs = cu_boot6_io_save_prefs;
            io.lan_poll = cu_boot6_lan_poll;
            io.lan_read = cu_boot6_lan_read;
            io.lan_finish = cu_boot6_lan_finish;
            io.log_event = cu_boot6_log_cb;
            /* Firmware wires get_sys_info only in coprocessor builds. */
            if (cu_uzenet_has(CU_UN_FEAT_COPROC)) {
                io.get_sys_info = cu_boot6_io_get_sys_info;
                io.run_sys_action = cu_boot6_io_run_sys_action;
            }
            io.set_pa7_gate = cu_boot6_io_set_pa7_gate;
            io.delta_cache = &boot6_delta_cache;
            bool is_esp8266 = (es->emulation_model == 1u);
            boot6_esp8266_timing = is_esp8266;
            uint8_t bcfg = is_esp8266 ? BL6_BAUD_CFG_99K : BL6_BAUD_CFG_1790K;
            const char *benv = getenv("CUZEBOX_BL6_BAUD_CFG");
            if (benv && benv[0]) {
                int v = atoi(benv);
                if (v >= 0 && v <= (int)BL6_BAUD_CFG_MAX) {
                    bcfg = (uint8_t)v;
                }
            }
            un_boot6_init(boot6_ctx, &io, bcfg);
            if (!boot6_ctx->lan_push) {
                boot6_ctx->io.delta_cache = NULL; /* allocated lazily with LAN Push */
            }
            if (is_esp8266) {
                /* un_boot6_set_storage() on Xtensa: BL6_MAX_ROMS 32 / BL6_MAX_ONLINE 48
                 * (heap fallbacks 16/8 ROMs, 32/16 online never trigger on the host). */
                boot6_ctx->max_roms = 32u;
                boot6_ctx->max_online = 48u;
            }
            if (boot6_ram_boot[0] != '\0') {
                un_boot6_set_pending_boot(boot6_ctx, boot6_ram_boot);
                boot6_ram_boot[0] = '\0';
            } else if (boot6_ram_return[0] != '\0') {
                un_boot6_set_ram_return(boot6_ctx, boot6_ram_return);
                boot6_ram_return[0] = '\0';
            }
            cu_boot6_lan_refresh_ip(boot6_ctx);
            boot6_last_rx_cyc = (uint32_t)cu_avr_get_state()->cycle;
            un_boot6_feed(boot6_ctx, k_probe, sizeof(k_probe));
        }
        return TRUE;
    }

    /* Non-matching byte: give the consumed prefix back to the boot-stream
     * filter / AT path in order (un_boot6_probe_byte), then this byte. */
    uint8_t held = boot6_probe_pos;
    boot6_probe_pos = 0u;
    for (uint8_t i = 0u; i < held; ++i) {
        cu_boot_stream_passthrough(k_probe[i]);
    }
    if (byte == BL6_PROBE_ESC) {
        boot6_probe_pos = 1u;
        return TRUE;
    }
    return FALSE;
}
