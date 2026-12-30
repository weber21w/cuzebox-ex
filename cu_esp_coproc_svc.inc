/* Coprocessor service hooks (flash, clock, perf, diagnostics, SYS_CTL,
 * NET_FETCH, VM sockets). Included by cu_esp_coproc.inc ahead of
 * ucp_host_ensure(). Each hook ports the ESP8266 firmware function named in
 * its comment (uzenet-main custom-firmware: un_coproc.inc, un_sys_ctl.inc,
 * un_diagnostics.inc, un_esp.inc); cu_uzenet_has(CU_UN_FEAT_*) stands in for
 * the firmware's CONFIG_UN_* build options. */
#include <time.h>
#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#define UCP_HAVE_TLS 1
#endif
#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
#include <netdb.h>
#endif
#include "cu_esp_rom.h"

static bool un_boot_owned(void); /* cu_esp_boot_stream.inc */

/* ------------------------------------------------------------------------ */
/* Shared emulated-ESP state                                                */
/* ------------------------------------------------------------------------ */

static uint32_t ucp_uptime_base; /* ESP uptime before the last un_ms reset */

/* Station has an IPv4 address (tcpip_adapter_get_ip_info(STA).ip != 0). */
static bool ucp_sta_has_ip(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    return es && !ucp_stopped_wifi && (es->state & ESP_AP_CONNECTED) != 0u;
}

/* esp_wifi_sta_get_ap_info() == ESP_OK: associated, address or not. */
static bool ucp_sta_associated(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    if (!es || ucp_stopped_wifi) return false;
    return (es->state & ESP_AP_CONNECTED) != 0u ||
           (es->ip_delay_timer != 0u && es->join_delay_timer == 0u);
}

/* esp_wifi_get_inactive_time/get_protocol(WIFI_IF_STA) == ESP_OK. */
static bool ucp_sta_if_running(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    return es && !ucp_stopped_wifi &&
           (es->wifi_mode == ESP_WIFI_MODE_STATION || es->wifi_mode == ESP_WIFI_MODE_SOFTAP_STATION);
}

static int8_t ucp_sta_rssi(const cu_state_esp_t *es) {
    return es->wifi_rssi ? (int8_t)es->wifi_rssi : (int8_t)-45;
}

static uint8_t ucp_sta_channel(const cu_state_esp_t *es) {
    return es->wifi_channel ? es->wifi_channel : (uint8_t)ESP_DEFAULT_CHANNEL;
}

/* un_ready: the UzeNet worker and PA7 sampler run whenever the UzeNet
 * firmware profile is active, which is the only time these hooks run. */
static bool ucp_un_ready(void) {
    return cu_uzenet_enabled() ? true : false;
}

/* esp_get_free_heap_size() / esp_get_minimum_free_heap_size(). */
static uint32_t ucp_heap_min_ever = 0xFFFFFFFFu;
static uint32_t ucp_heap_free_now(void) {
    size_t lim = ucp_heap_limit ? ucp_heap_limit : (size_t)CU_COPROC_ESP8266_HEAP_LIMIT;
    return (uint32_t)(lim > ucp_heap_used ? lim - ucp_heap_used : 0u);
}
static void ucp_note_heap(void) {
    uint32_t f = ucp_heap_free_now();
    if (f < ucp_heap_min_ever) ucp_heap_min_ever = f;
}
static uint32_t ucp_heap_min(void) {
    ucp_note_heap();
    return ucp_heap_min_ever;
}

/* Wall time a blocking service hook (NET_FETCH, LINK_TEST, ENROLL, VM
 * socket I/O) spent on the host. The firmware is equally blocked for that
 * long; the reply-timing model may add it as ESP busy time. */
static uint32_t ucp_svc_blocking_us;

static uint64_t ucp_host_mono_us(void) {
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1000000.0 / (double)f.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

/* Files beside the emulator config, like the BL6 prefs: an environment
 * override (empty = RAM only), else "<config>.<suffix>", else RAM only. */
static const char *ucp_svc_path(const char *env_name, const char *suffix, char *buf, size_t cap) {
    static const char k_profiles[] = ".uzenet-profiles.bin";
    const char *env = getenv(env_name);
    if (env) return env[0] ? env : NULL;
    size_t n = strlen(un_profiles_path), k = sizeof(k_profiles) - 1u;
    if (n <= k || strcmp(un_profiles_path + n - k, k_profiles) != 0) return NULL;
    if ((size_t)snprintf(buf, cap, "%.*s.%s", (int)(n - k), un_profiles_path, suffix) >= cap) return NULL;
    return buf;
}

/* ------------------------------------------------------------------------ */
/* Upper-flash asset region (un_coproc.inc UN_COPROC_FLASH_CACHE_ESP8266)    */
/* ------------------------------------------------------------------------ */

#define UCP_FLASH_BASE_ADDR   0x200000u
#define UCP_FLASH_TOP_MARGIN  0x10000u
#define UCP_FLASH_SECTOR_SZ   4096u
#define UCP_FCACHE_LINES      4u
#define UCP_FCACHE_BSIZE      256u

typedef struct {
    uint32_t tag[UCP_FCACHE_LINES];   /* abs_off >> 8, 0xFFFFFFFF = empty */
    uint8_t  data[UCP_FCACHE_LINES][UCP_FCACHE_BSIZE];
    uint8_t  next_rr;
} ucp_fcache_t;

static ucp_fcache_t *ucp_fcache;
static uint16_t      ucp_flash_hits, ucp_flash_misses;
static uint16_t      ucp_uart_rx_hwm, ucp_uart_rx_ovf;
static uint32_t      ucp_flash_chip_cfg;

/* spi_flash_get_chip_size(): CUZEBOX_ESP_FLASH_MB=1|2|4 (default 4 MiB,
 * the WROOM-02 module the emulator models). Read once per ESP boot. */
static uint32_t ucp_flash_chip_bytes(void) {
    if (!ucp_flash_chip_cfg) {
        const char *e = getenv("CUZEBOX_ESP_FLASH_MB");
        unsigned mb = 4u;
        if (e && e[0]) {
            long v = strtol(e, NULL, 10);
            if (v == 1 || v == 2 || v == 4) mb = (unsigned)v;
        }
        ucp_flash_chip_cfg = (uint32_t)mb << 20;
    }
    return ucp_flash_chip_cfg;
}

/* ucp_flash_region_bytes(): [0x200000, chip - 64 KiB), or 0 below 4 MiB. */
static uint32_t ucp_flash_region_bytes(void) {
    uint32_t eff = ucp_flash_chip_bytes();
    if (eff < UCP_FLASH_BASE_ADDR + UCP_FLASH_TOP_MARGIN + UCP_FLASH_SECTOR_SZ * 3u) return 0u;
    return (eff - UCP_FLASH_BASE_ADDR - UCP_FLASH_TOP_MARGIN) & ~(UCP_FLASH_SECTOR_SZ - 1u);
}

/* Backing store: the emulated module's persistent 4 MiB flash image
 * (cu_esp_rom.c, "<config>.esp-flash.bin"), so the region, the PKI
 * partitions and esptool see the same bytes. Builds without the flash model
 * keep an erased RAM copy of the region. */
#ifdef ENABLE_ESP_ROM
static const uint8_t *ucp_spi_ptr(uint32_t abs, uint32_t n) {
    return (const uint8_t *)cu_esp_rom_read(abs, n);
}
static bool ucp_spi_erase_sector(uint32_t abs) {
    return cu_esp_rom_erase(abs & ~(UCP_FLASH_SECTOR_SZ - 1u), UCP_FLASH_SECTOR_SZ) != 0;
}
static bool ucp_spi_program(uint32_t abs, const uint8_t *src, uint32_t n) {
    return cu_esp_rom_program(abs, src, n) != 0;
}
static bool ucp_spi_partition(uint8_t slot, uint32_t *addr, uint32_t *size) {
    static const char *const k_names[3] = { "client_ca", "client_cert", "client_key" };
    if (slot > 2u) return false;
    uint32 a = 0, s = 0;
    if (!cu_esp_rom_partition(k_names[slot], &a, &s)) return false;
    *addr = a; *size = s;
    return true;
}
#else
static uint8_t *ucp_spi_ram; /* region only: [UCP_FLASH_BASE_ADDR, +region) */
static uint8_t *ucp_spi_ram_get(void) {
    if (!ucp_spi_ram) {
        ucp_spi_ram = (uint8_t *)malloc(4u * 1024u * 1024u - UCP_FLASH_BASE_ADDR);
        if (ucp_spi_ram) memset(ucp_spi_ram, 0xFF, 4u * 1024u * 1024u - UCP_FLASH_BASE_ADDR);
    }
    return ucp_spi_ram;
}
static const uint8_t *ucp_spi_ptr(uint32_t abs, uint32_t n) {
    uint8_t *m = ucp_spi_ram_get();
    if (!m || abs < UCP_FLASH_BASE_ADDR || n > 4u * 1024u * 1024u - abs) return NULL;
    return m + (abs - UCP_FLASH_BASE_ADDR);
}
static bool ucp_spi_erase_sector(uint32_t abs) {
    uint8_t *p = (uint8_t *)ucp_spi_ptr(abs & ~(UCP_FLASH_SECTOR_SZ - 1u), UCP_FLASH_SECTOR_SZ);
    if (!p) return false;
    memset(p, 0xFF, UCP_FLASH_SECTOR_SZ);
    return true;
}
static bool ucp_spi_program(uint32_t abs, const uint8_t *src, uint32_t n) {
    uint8_t *p = (uint8_t *)ucp_spi_ptr(abs, n);
    if (!p) return false;
    for (uint32_t i = 0; i < n; i++) p[i] &= src[i];
    return true;
}
static bool ucp_spi_partition(uint8_t slot, uint32_t *addr, uint32_t *size) {
    (void)slot; (void)addr; (void)size;
    return false; /* no ESP-AT partition table without the flash model */
}
#endif

static bool ucp_spi_read(uint32_t abs, void *dst, uint32_t n) {
    const uint8_t *p = ucp_spi_ptr(abs, n);
    if (!p) return false;
    memcpy(dst, p, n);
    return true;
}

static bool ucp_spi_sector_is_erased(uint32_t sec_addr) {
    const uint8_t *p = ucp_spi_ptr(sec_addr, UCP_FLASH_SECTOR_SZ);
    if (!p) return false;
    for (uint32_t i = 0; i < UCP_FLASH_SECTOR_SZ; i++) if (p[i] != 0xFFu) return false;
    return true;
}

/* The read cache is malloc'd by the firmware (not from the coprocessor
 * arena) on the first FLASH_READ and freed by ucp_exit_locked. Its bytes
 * count against the simulated heap while the session that made it lives. */
static coproc_ctx_t *ucp_fcache_ctx;
static void ucp_fcache_free(void) {
    if (!ucp_fcache) return;
    /* coprocessor exit zeroes ucp_heap_used; only a live session's count
     * still holds the cache. */
    if (ucp_fcache_ctx && ucp_fcache_ctx == ucp_ctx && ucp_heap_used >= sizeof(*ucp_fcache))
        ucp_heap_used -= sizeof(*ucp_fcache);
    free(ucp_fcache);
    ucp_fcache = NULL;
    ucp_fcache_ctx = NULL;
}

/* cu_uzenet_reset(): un_ms is about to restart from 0. */
static void ucp_svc_reset(void) {
    ucp_uptime_base += un_ms;
    if (!ucp_ctx) ucp_fcache_free();
}

/* firmware ucp_exit_locked: free the flash read cache. Called once the
 * session is gone (cu_uzenet_tick); the exit path may call it directly. */
static void ucp_svc_on_exit(void) {
    ucp_fcache_free();
}

static ucp_fcache_t *ucp_fcache_get(void) {
    if (ucp_fcache && ucp_fcache_ctx != ucp_ctx) ucp_fcache_free(); /* a previous session's */
    if (!ucp_fcache) {
        if (ucp_heap_limit > 0u && ucp_heap_used + sizeof(*ucp_fcache) > ucp_heap_limit) return NULL;
        ucp_fcache = (ucp_fcache_t *)malloc(sizeof(*ucp_fcache));
        if (!ucp_fcache) return NULL;
        ucp_fcache_ctx = ucp_ctx;
        ucp_heap_used += sizeof(*ucp_fcache);
        ucp_note_heap();
        ucp_fcache->next_rr = 0u;
        for (uint8_t i = 0; i < UCP_FCACHE_LINES; i++) ucp_fcache->tag[i] = 0xFFFFFFFFu;
    }
    return ucp_fcache;
}

static void ucp_fcache_invalidate(void) {
    if (!ucp_fcache) return;
    for (uint8_t i = 0; i < UCP_FCACHE_LINES; i++) ucp_fcache->tag[i] = 0xFFFFFFFFu;
}

/* ucp_flash_info */
static int ucp_host_flash_info(void *user, coproc_rsp_flash_info_t *out) {
    (void)user;
    uint32_t sz = ucp_flash_region_bytes();
    /* Below 4 MiB the firmware registers no flash hooks at all: answer as the
     * missing hook would (FLASH_INFO -> ERR_UNSUPPORTED, NET_FETCH ->
     * ST_UNSUPPORTED through fslot_geom). */
    if (sz < UCP_FLASH_SECTOR_SZ * 3u) return -1;
    out->total_bytes = sz;
    out->page_size = UCP_FLASH_SECTOR_SZ;
    out->writable = (sz >= UCP_FLASH_SECTOR_SZ * 3u) ? 1u : 0u;
    out->reserved[0] = out->reserved[1] = out->reserved[2] = 0u;
    return 0;
}

/* ucp_flash_write: erase every 4 KiB sector whose boundary starts inside
 * the range (if not already erased), NOR-program, drop the read cache. */
static int ucp_host_flash_write(void *user, uint32_t off, const uint8_t *src, uint16_t len) {
    (void)user;
    uint32_t sz = ucp_flash_region_bytes();
    if (sz == 0u || off > sz || len > sz - off) return -1;
    if (len == 0u) return 0;
    uint32_t abs_off = UCP_FLASH_BASE_ADDR + off;
    uint32_t abs_end = abs_off + len;
    uint32_t first_sec = (abs_off + UCP_FLASH_SECTOR_SZ - 1u) & ~(UCP_FLASH_SECTOR_SZ - 1u);
    for (uint32_t sa = first_sec; sa < abs_end; sa += UCP_FLASH_SECTOR_SZ) {
        if (!ucp_spi_sector_is_erased(sa) && !ucp_spi_erase_sector(sa)) return -1;
    }
    if (!ucp_spi_program(abs_off, src, len)) return -1;
    ucp_fcache_invalidate();
    return 0;
}

/* ucp_flash_read: lazily allocated 4 x 256 B round-robin block cache; each
 * 256 B block touched counts one hit or one miss. */
static int ucp_host_flash_read(void *user, uint32_t off, uint8_t *dst, uint16_t len) {
    (void)user;
    uint32_t sz = ucp_flash_region_bytes();
    if (sz == 0u || off > sz || len > sz - off) return -1;
    if (len == 0u) return 0;
    uint32_t abs_off = UCP_FLASH_BASE_ADDR + off;
    if (ucp_fcache_get()) {
        while (len > 0u) {
            uint32_t blk = abs_off >> 8;
            uint32_t boff = abs_off & (UCP_FCACHE_BSIZE - 1u);
            uint32_t take = UCP_FCACHE_BSIZE - boff;
            if (take > len) take = len;
            int hit = -1;
            for (uint8_t i = 0; i < UCP_FCACHE_LINES; i++) {
                if (ucp_fcache->tag[i] == blk) { hit = (int)i; break; }
            }
            if (hit < 0) {
                uint8_t slot = ucp_fcache->next_rr;
                ucp_fcache->next_rr = (uint8_t)((slot + 1u) & (UCP_FCACHE_LINES - 1u));
                if (!ucp_spi_read(blk << 8, ucp_fcache->data[slot], UCP_FCACHE_BSIZE)) {
                    ucp_fcache->tag[slot] = 0xFFFFFFFFu;
                    return -1;
                }
                ucp_fcache->tag[slot] = blk;
                hit = (int)slot;
                ucp_flash_misses++;
            } else {
                ucp_flash_hits++;
            }
            memcpy(dst, ucp_fcache->data[hit] + boff, take);
            dst += take;
            abs_off += take;
            len = (uint16_t)(len - take);
        }
        return 0;
    }
    /* No heap for the cache: 256 B aligned chunks, each one a miss. */
    while (len > 0u) {
        uint32_t lead = abs_off & 3u;
        uint32_t take = 256u - lead;
        if (take > len) take = len;
        if (!ucp_spi_read(abs_off, dst, take)) return -1;
        dst += take;
        abs_off += take;
        len = (uint16_t)(len - take);
        ucp_flash_misses++;
    }
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Timing / performance                                                     */
/* ------------------------------------------------------------------------ */

/* ESP uptime in ms: the worker's xTaskGetTickCount(). un_ms advances with
 * emulated cycles but is also zeroed by UART BREAK / network resets, which
 * do not reboot the module; ucp_uptime_base carries the time before. */
static uint32_t ucp_tick_ms(void) {
    return ucp_uptime_base + un_ms;
}

/* ucp_us: esp_timer_get_time(), a monotonic emulated-time clock in us. The
 * library brackets each command with two reads; once that command's reply
 * has been queued the clock also covers its modelled ESP execution time, so
 * PERF last/max_cmd_us match the reply latency the AVR sees. */
static uint32_t ucp_us_seen_ready;
static uint8_t  ucp_us_seen_n;
static uint32_t ucp_host_us(void *user) {
    (void)user;
    uint64_t now = (uint64_t)ucp_tick_ms() * 1000u +
                   ((uint64_t)un_remainder * 1000u) / ESP_UZEBOX_CORE_FREQUENCY;
    uint32_t t = (uint32_t)now;
    if ((int32_t)(t - ucp_sim_us) < 0) t = ucp_sim_us;
    if (ucp_txq_n != ucp_us_seen_n || ucp_ready_at_cycle != ucp_us_seen_ready) {
        uint32_t busy = ucp_sim_us + ucp_last_esp_cycles / CU_COPROC_ESP_MHZ;
        if ((int32_t)(busy - t) > 0) t = busy;
        ucp_us_seen_n = ucp_txq_n;
        ucp_us_seen_ready = ucp_ready_at_cycle;
    }
    ucp_sim_us = t;
    return t;
}

/* firmware ucp_sample_uart_hw(): UART0_STATUS rxfifo_cnt into the high-water
 * mark, and a latched RXFIFO_OVF (cleared here) counted, from the modelled
 * hardware FIFO (cu_esp_uart_rx.h). Called from ucp_perf and the standalone
 * ucp_tick. */
static void ucp_sample_uart_hw(void) {
    cu_esp_uart_rx_advance(&un_esp_rx, un_avr_cycle());
    if (un_esp_rx.count > ucp_uart_rx_hwm) ucp_uart_rx_hwm = un_esp_rx.count;
    if (un_esp_rx.ovf_raw) {
        un_esp_rx.ovf_raw = 0u;
        if (ucp_uart_rx_ovf < 0xFFFFu) ucp_uart_rx_ovf++;
    }
}

static void ucp_host_perf(void *user, void *out_perf, uint8_t reset) {
    (void)user;
    coproc_rsp_perf_t *p = (coproc_rsp_perf_t *)out_perf;
    ucp_sample_uart_hw();
    p->heap_free_8bit  = (ucp_heap_limit > ucp_heap_used)
                       ? (uint32_t)(ucp_heap_limit - ucp_heap_used) : 262144u;
    p->heap_free_32bit = p->heap_free_8bit + 7800u; /* ~7.8 KiB free IRAM headroom */
    p->cpu_mhz         = CU_COPROC_ESP_MHZ;
    p->uart_rx_hwm     = ucp_uart_rx_hwm;
    p->uart_rx_ovf     = ucp_uart_rx_ovf;
    p->flash_hits      = ucp_flash_hits;
    p->flash_misses    = ucp_flash_misses;
    p->wifi_stopped    = ucp_stopped_wifi ? 1u : 0u;
    p->turbo_160       = (CU_COPROC_ESP_MHZ >= 160u) ? 1u : 0u;
    ucp_note_heap();
    if (reset) {
        ucp_uart_rx_hwm = 0u;
        ucp_uart_rx_ovf = 0u;
        ucp_flash_hits = 0u;
        ucp_flash_misses = 0u;
    }
}

/* ------------------------------------------------------------------------ */
/* NVS "uzenet" namespace: tz_min / ntp_utc (CONFIG_UN_RELAY builds)         */
/* ------------------------------------------------------------------------ */

#define UCP_NVS_MAGIC 0x31564E55u /* "UNV1" */
typedef struct {
    uint32_t magic;
    uint8_t  has_tz, has_utc, pad[2];
    int32_t  tz_min;
    uint32_t ntp_utc;
} ucp_nvs_t;
static ucp_nvs_t ucp_nvs_mem;
static bool      ucp_nvs_mem_valid;

static const char *ucp_nvs_path(void) {
    static char buf[sizeof(un_profiles_path) + 16];
    return ucp_svc_path("CUZEBOX_UZENET_NVS_PATH", "uzenet-nvs.bin", buf, sizeof(buf));
}

static void ucp_nvs_load(ucp_nvs_t *out) {
    memset(out, 0, sizeof(*out));
    const char *path = ucp_nvs_path();
    if (path) {
        FILE *f = fopen(path, "rb");
        if (f) {
            ucp_nvs_t t;
            if (fread(&t, 1u, sizeof(t), f) == sizeof(t) && t.magic == UCP_NVS_MAGIC) {
                ucp_nvs_mem = t;
                ucp_nvs_mem_valid = true;
            }
            fclose(f);
        }
    }
    if (ucp_nvs_mem_valid) *out = ucp_nvs_mem;
}

static bool ucp_nvs_store(const ucp_nvs_t *in) {
    ucp_nvs_mem = *in;
    ucp_nvs_mem.magic = UCP_NVS_MAGIC;
    ucp_nvs_mem_valid = true;
    const char *path = ucp_nvs_path();
    if (!path) return true;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(&ucp_nvs_mem, 1u, sizeof(ucp_nvs_mem), f) == sizeof(ucp_nvs_mem);
    if (fclose(f) != 0) ok = false;
    return ok;
}

/* ------------------------------------------------------------------------ */
/* SNTP clock (un_coproc.inc ucp_ntp_*)                                      */
/* ------------------------------------------------------------------------ */

/* Emulated round trip of the 48-byte SNTP exchange; the answer carries the
 * host's UTC at the moment it is read. */
#define UCP_NTP_RTT_MS 30u
static uint32_t ucp_ntp_utc, ucp_ntp_mono_s, ucp_ntp_last_try_ms, ucp_ntp_saved_utc;
static uint32_t ucp_ntp_sent_ms;
static int16_t  ucp_ntp_tz_min;
static uint8_t  ucp_ntp_tz_loaded, ucp_ntp_live, ucp_ntp_pending;

static uint32_t ucp_host_utc_now(void) {
    time_t now = time(NULL);
    return now > 0 ? (uint32_t)now : 0u;
}

/* ucp_ntp_load_tz: once per boot (un_start and every CLOCK request). */
static void ucp_ntp_load_tz(void) {
    if (ucp_ntp_tz_loaded) return;
    ucp_ntp_tz_loaded = 1u;
    if (!cu_uzenet_has(CU_UN_FEAT_RELAY)) return;
    ucp_nvs_t n;
    ucp_nvs_load(&n);
    if (n.has_tz && n.tz_min >= -720 && n.tz_min <= 840) ucp_ntp_tz_min = (int16_t)n.tz_min;
    if (n.has_utc && n.ntp_utc >= 1700000000u) {
        ucp_ntp_saved_utc = n.ntp_utc;
        if (!ucp_ntp_utc) {
            ucp_ntp_utc = n.ntp_utc;
            ucp_ntp_mono_s = ucp_tick_ms() / 1000u;
        }
    }
}

/* ucp_ntp_tick: runs from the UzeNet worker loop and from CLOCK. Polls as
 * soon as the station has an address, every 15 s until a live answer, then
 * every 6 h; caches UTC in NVS at most once per 6 h. */
static void ucp_ntp_tick(void) {
    if (!cu_uzenet_has(CU_UN_FEAT_RELAY)) return;
    uint32_t now_ms = ucp_tick_ms();
    uint32_t now_s = now_ms / 1000u;
    if (ucp_ntp_pending) {
        if ((uint32_t)(now_ms - ucp_ntp_sent_ms) >= UCP_NTP_RTT_MS && ucp_sta_has_ip()) {
            uint32_t utc = ucp_host_utc_now();
            ucp_ntp_pending = 0u;
            if (utc) {
                ucp_ntp_utc = utc;
                ucp_ntp_mono_s = now_s;
                ucp_ntp_live = 1u;
                if (!ucp_ntp_saved_utc || utc > ucp_ntp_saved_utc + 21600u ||
                    utc + 21600u < ucp_ntp_saved_utc) {
                    ucp_nvs_t n;
                    ucp_nvs_load(&n);
                    n.has_utc = 1u;
                    n.ntp_utc = utc;
                    if (ucp_nvs_store(&n)) ucp_ntp_saved_utc = utc;
                }
            }
            return;
        }
        if ((uint32_t)(now_ms - ucp_ntp_sent_ms) >= 2500u) ucp_ntp_pending = 0u; /* no answer */
        return;
    }
    uint32_t interval_ms = ucp_ntp_live ? 21600000u : 15000u;
    if (ucp_ntp_last_try_ms && (uint32_t)(now_ms - ucp_ntp_last_try_ms) < interval_ms) return;
    if (!ucp_sta_has_ip()) return;
    ucp_ntp_last_try_ms = now_ms ? now_ms : 1u;
    ucp_ntp_sent_ms = now_ms;
    ucp_ntp_pending = 1u;
}

/* ucp_clock_io */
static int ucp_host_clock_io(void *user, const coproc_cmd_clock_t *cmd,
                             coproc_rsp_clock_t *out) {
    (void)user;
    if (!out) return -1;
    ucp_ntp_load_tz();
    if (cmd && (cmd->flags & COPROC_CLK_FLAG_SET_TZ)) {
        int16_t tz = cmd->tz_min;
        if (tz < -720) tz = -720;
        if (tz > 840)  tz = 840;
        ucp_ntp_tz_min = tz;
        if (cu_uzenet_has(CU_UN_FEAT_RELAY)) {
            ucp_nvs_t n;
            ucp_nvs_load(&n);
            n.has_tz = 1u;
            n.tz_min = tz;
            (void)ucp_nvs_store(&n);
        }
    }
    if (cmd && (cmd->flags & COPROC_CLK_FLAG_RESYNC)) ucp_ntp_last_try_ms = 0u;
    ucp_ntp_tick();
    uint32_t mono_s = ucp_tick_ms() / 1000u;
    memset(out, 0, sizeof(*out));
    out->tz_min = ucp_ntp_tz_min;
    out->uptime_min = (uint16_t)(mono_s / 60u);
    if (ucp_ntp_utc) {
        uint32_t utc = ucp_ntp_utc + (uint32_t)(mono_s - ucp_ntp_mono_s);
        int32_t loc = (int32_t)(utc % 86400u) + (int32_t)ucp_ntp_tz_min * 60;
        while (loc < 0) loc += 86400;
        loc %= 86400;
        out->unix_utc = utc;
        out->hour   = (uint8_t)(loc / 3600);
        out->minute = (uint8_t)((loc % 3600) / 60);
        out->second = (uint8_t)(loc % 60);
        out->flags  = COPROC_CLK_FLAG_SYNCED;
    }
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Firmware identity                                                        */
/* ------------------------------------------------------------------------ */

static uint32_t ucp_fw_build_id = 2026122501u;

static uint32_t ucp_fw_current_build_id(void) {
    uint32 bld = 0u;
    return cu_esp_at_build_id(&bld) ? (uint32_t)bld : ucp_fw_build_id;
}

/* ucp_fw_info (ESP8266) */
static int ucp_host_fw_info(void *user, coproc_rsp_fw_info_t *out) {
    (void)user;
    memset(out, 0, sizeof(*out));
    out->build_id    = ucp_fw_current_build_id();
    out->flash_bytes = ucp_flash_chip_bytes();
    out->ota_capable = (out->flash_bytes >= 2u * 1024u * 1024u) ? 1u : 0u;
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Boot record, Wi-Fi/IP events, TLS stage timing (un_diagnostics.inc)       */
/* ------------------------------------------------------------------------ */

static uint8_t  ucp_boot_seen;
static uint8_t  ucp_reset_reason = CU_UN_BOOT_POWERON;
static uint32_t ucp_boots = 1u, ucp_prev_build, ucp_last_build;
static uint32_t ucp_crash[3]; /* RTC_NOINIT un_crash[]: tag, pc, excvaddr */
static struct { uint32_t disconnects, connections; uint16_t reason; } ucp_wifi_diag;

static struct {
    uint32_t owner;
    uint32_t ip, start, dns, tcp, done, attempts, failures;
    unsigned stage;
    int      result;
} ucp_ssl_timing;
#define UCP_SSL_FAILURE_SLOTS 4u
static struct {
    uint32_t attempt, elapsed, heap8, min_heap8;
    int result, esp_error, tls_error, cert_flags, connection_state, handshake_state, system_error;
} ucp_ssl_failures[UCP_SSL_FAILURE_SLOTS];
static uint8_t ucp_ssl_failure_next, ucp_ssl_failure_count;
static struct { int esp_error, tls_error, cert_flags, conn_state; } ucp_ssl_pending_err;

static void ucp_crash_save(uint32_t kind, uint32_t cause, uint32_t pc, uint32_t vaddr) {
    uint32_t x = pc ^ vaddr;
    x ^= x >> 16; x ^= x >> 8;
    ucp_crash[1] = pc; ucp_crash[2] = vaddr;
    ucp_crash[0] = 0xC5A00000u | (kind & 15u) << 16 | (cause & 255u) << 8 | (x & 0xFFu);
}

static bool ucp_crash_valid(void) {
    uint32_t tag = ucp_crash[0], x = ucp_crash[1] ^ ucp_crash[2];
    x ^= x >> 16; x ^= x >> 8;
    return (tag >> 20) == 0xC5Au && (tag & 0xFFu) == (x & 0xFFu);
}

/* un_esp.inc un_net_buf_*: lwIP receive window and AT+USEROTA timeout. RAM
 * only on the ESP, so a restart restores the defaults. */
#define CU_NET_BUF_WND_DEFAULT 4320u
static uint8_t  ucp_net_buf_profile = COPROC_NET_BUF_DEFAULT;
static uint16_t ucp_net_buf_tcp_wnd = CU_NET_BUF_WND_DEFAULT;
static uint16_t ucp_net_buf_ota_ms  = 20000u;
static bool ucp_net_buf_set(uint8_t profile, uint16_t wnd, uint16_t ota_ms) {
    if (profile > COPROC_NET_BUF_CUSTOM) return false;
    ucp_net_buf_profile = profile;
    if (profile == COPROC_NET_BUF_HEAP_SAVER) wnd = 2880u;
    else if (profile == COPROC_NET_BUF_FAST_DL) wnd = 7200u;
    else if (profile == COPROC_NET_BUF_DEFAULT || !wnd) wnd = CU_NET_BUF_WND_DEFAULT;
    ucp_net_buf_tcp_wnd = wnd < 1440u ? 1440u : (wnd > 8640u ? 8640u : wnd);
    if (ota_ms) ucp_net_buf_ota_ms = ota_ms < 5000u ? 5000u : (ota_ms > 60000u ? 60000u : ota_ms);
    return true;
}

/* un_diag_init + un_start at every ESP boot: RTC boot record, RAM-only
 * diagnostics reset, NVS clock/tz reload. */
void cu_uzenet_esp_boot(auint reason) {
    if (!ucp_boot_seen) { ucp_boot_seen = 1u; reason = CU_UN_BOOT_POWERON; }
    if (reason == CU_UN_BOOT_SW && cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) {
        /* un_crash.inc __wrap_esp_restart; the caller's return address is
         * hardware-specific and not modelled. */
        ucp_crash_save(3u, 0u, 0u, 0u);
    }
    if (reason == CU_UN_BOOT_POWERON) {
        ucp_boots = 0u; ucp_last_build = 0u;
        memset(ucp_crash, 0, sizeof(ucp_crash));
    }
    ucp_prev_build = ucp_last_build;
    ucp_boots++;
    ucp_last_build = ucp_fw_current_build_id();
    ucp_reset_reason = (uint8_t)reason;
    /* phy_wakeup_rf at boot holds vPortETSIntrLock: 234 us with the stock
     * blobs, 40.4 us with CONFIG_UN_UART0_FAST's UART0-preserving lock. */
    cu_uzenet_esp_rx_stall(un_uart0_fast() ? CU_ESP_RX_STALL_PHY_FAST_US : CU_ESP_RX_STALL_PHY_STOCK_US);
    { cu_state_esp_t *bes = cu_esp_get_state(); if (bes && bes->wifi_mode) cu_uzenet_esp_wifi_start(); }
    memset(&ucp_wifi_diag, 0, sizeof(ucp_wifi_diag));
    memset(&ucp_ssl_timing, 0, sizeof(ucp_ssl_timing));
    memset(ucp_ssl_failures, 0, sizeof(ucp_ssl_failures));
    ucp_ssl_failure_next = ucp_ssl_failure_count = 0u;
    ucp_heap_min_ever = 0xFFFFFFFFu;
    ucp_flash_chip_cfg = 0u;
    ucp_net_buf_ota_ms = 20000u;
    (void)ucp_net_buf_set(COPROC_NET_BUF_DEFAULT, 0u, 0u);
    ucp_uptime_base = 0u - un_ms; /* uptime restarts at 0 (AT+RST keeps un_ms) */
    ucp_sim_us = 0u;
    ucp_ntp_utc = ucp_ntp_mono_s = ucp_ntp_last_try_ms = ucp_ntp_saved_utc = 0u;
    ucp_ntp_tz_min = 0;
    ucp_ntp_tz_loaded = ucp_ntp_live = ucp_ntp_pending = 0u;
    ucp_uart_rx_hwm = ucp_uart_rx_ovf = ucp_flash_hits = ucp_flash_misses = 0u;
    ucp_ntp_load_tz();
}

void cu_uzenet_wifi_event(auint event, auint reason) {
    if (event == CU_UN_WIFI_EV_CONNECTED) {
        ucp_wifi_diag.connections++;
    } else if (event == CU_UN_WIFI_EV_DISCONNECTED) {
        ucp_wifi_diag.disconnects++;
        ucp_wifi_diag.reason = (uint16_t)reason;
    } else if (event == CU_UN_WIFI_EV_GOT_IP) {
        ucp_ssl_timing.ip = ucp_tick_ms();
    }
}

/* un_ssl_timing_mark + un_ssl_failure_mark (patched esp_tls_conn_new_sync):
 * stage 0 start, 1 resolved, 2 TCP connected, 3 done (result 1 = ok). */
void cu_uzenet_ssl_mark(auint owner, auint stage, sint32 result) {
    uint32_t ms = ucp_tick_ms();
    if (!stage) {
        ucp_ssl_timing.owner = (uint32_t)owner;
        ucp_ssl_timing.start = ms;
        ucp_ssl_timing.dns = ucp_ssl_timing.tcp = ucp_ssl_timing.done = 0u;
        ucp_ssl_timing.stage = 1u;
        ucp_ssl_timing.result = 0;
        ucp_ssl_timing.attempts++;
        memset(&ucp_ssl_pending_err, 0, sizeof(ucp_ssl_pending_err));
        return;
    }
    if (stage == 3u && result != 1 && (uint32_t)owner == ucp_ssl_timing.owner) {
        unsigned i = ucp_ssl_failure_next;
        memset(&ucp_ssl_failures[i], 0, sizeof(ucp_ssl_failures[i]));
        ucp_ssl_failures[i].attempt = ucp_ssl_timing.attempts;
        ucp_ssl_failures[i].elapsed = ms - ucp_ssl_timing.start;
        ucp_ssl_failures[i].heap8 = ucp_heap_free_now();
        ucp_ssl_failures[i].min_heap8 = ucp_heap_min();
        ucp_ssl_failures[i].result = result;
        ucp_ssl_failures[i].esp_error = ucp_ssl_pending_err.esp_error;
        ucp_ssl_failures[i].tls_error = ucp_ssl_pending_err.tls_error;
        ucp_ssl_failures[i].cert_flags = ucp_ssl_pending_err.cert_flags;
        ucp_ssl_failures[i].connection_state = ucp_ssl_pending_err.conn_state;
        ucp_ssl_failure_next = (uint8_t)((i + 1u) % UCP_SSL_FAILURE_SLOTS);
        if (ucp_ssl_failure_count < UCP_SSL_FAILURE_SLOTS) ucp_ssl_failure_count++;
    }
    if (stage == 3u && result != 1) ucp_ssl_timing.failures++;
    if ((uint32_t)owner == ucp_ssl_timing.owner) {
        if (stage == 1u) ucp_ssl_timing.dns = ms;
        if (stage == 2u) ucp_ssl_timing.tcp = ms;
        if (stage == 3u) {
            ucp_ssl_timing.done = ms;
            ucp_ssl_timing.result = result;
            ucp_ssl_timing.owner = 0u;
        }
        ucp_ssl_timing.stage = stage + 1u;
    }
}

/* ------------------------------------------------------------------------ */
/* Diagnostics pages (un_diagnostics.inc un_diag_page, ESP8266 build)        */
/* ------------------------------------------------------------------------ */

#define CU_UN_DIAG_TOTAL_PAGES 11u
#define UCP_WIFI_INACTIVE_S    6u   /* SDK default (CONFIG_UN_BEACON_INACTIVE_SECONDS=6) */
#define UCP_WIFI_PROTOCOLS     7u   /* WIFI_PROTOCOL_11B|11G|11N */
static bool cu_uzenet_diag_fill(uint8_t page, uint8_t out[24]) {
    uint32_t v[6] = {0};
    cu_state_esp_t *es = cu_esp_get_state();
    if (page >= CU_UN_DIAG_TOTAL_PAGES) return false;
    if (page == 0u) {
        v[0] = ucp_fw_current_build_id();
        v[1] = ucp_reset_reason;
        v[2] = ucp_boots;
        v[3] = 0u;               /* previous fault: no stream fault modelled */
        v[4] = ucp_prev_build;
        v[5] = ucp_tick_ms();
    } else if (page == 2u) {
        v[5] = es ? (uint32_t)es->baud_rate : 0u;
    } else if (page == 3u) {
        uint8_t flags = 4u | 2u; /* event handler registered, PS readable (WIFI_PS_NONE) */
        if (es && ucp_sta_associated()) {
            v[0] = (uint32_t)(uint8_t)ucp_sta_rssi(es) | ((uint32_t)ucp_sta_channel(es) << 8);
            flags |= 1u;
        }
        v[0] |= (uint32_t)flags << 24;
        v[1] = ucp_wifi_diag.disconnects;
        v[2] = ucp_wifi_diag.connections;
        v[3] = ucp_wifi_diag.reason;
        v[4] = ucp_heap_free_now();
        v[5] = ucp_heap_min();
    } else if (page == 7u) {
        v[0] = 0x314b5453u;      /* "STK1" */
        v[1] = cu_uzenet_has(CU_UN_FEAT_BOOT6) || cu_uzenet_has(CU_UN_FEAT_COPROC) ? 4096u : 3072u;
        v[2] = v[1] / 2u;        /* stack high-water mark: not modelled */
        if (ucp_sta_if_running()) {
            v[4] = 0x80000000u | UCP_WIFI_INACTIVE_S;
            v[5] = 0x80000000u | UCP_WIFI_PROTOCOLS;
        }
        if (cu_uzenet_has(CU_UN_FEAT_RELAY)) v[3] = 1u;
    }
    for (unsigned k = 0; k < 6u; k++) {
        out[4u * k + 0u] = (uint8_t)(v[k]);
        out[4u * k + 1u] = (uint8_t)(v[k] >> 8);
        out[4u * k + 2u] = (uint8_t)(v[k] >> 16);
        out[4u * k + 3u] = (uint8_t)(v[k] >> 24);
    }
    return true;
}

static int ucp_host_diag_page(void *user, uint8_t page, uint8_t out[24], uint8_t *total_pages) {
    (void)user;
    if (total_pages) *total_pages = (uint8_t)CU_UN_DIAG_TOTAL_PAGES;
    memset(out, 0, 24);
    return cu_uzenet_diag_fill(page, out) ? 0 : -1;
}

/* ------------------------------------------------------------------------ */
/* Host sockets + TLS shared by NET_FETCH, LINK_TEST and ENROLL              */
/* ------------------------------------------------------------------------ */

#if !defined(__EMSCRIPTEN__)
typedef struct {
    ucp_sock_t fd;
#ifdef UCP_HAVE_TLS
    SSL_CTX *ctx;
    SSL     *ssl;
#endif
} ucp_conn_t;

static void ucp_sock_timeouts(ucp_sock_t fd, uint32_t ms) {
#ifdef _WIN32
    DWORD w = (DWORD)ms;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&w, sizeof(w));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&w, sizeof(w));
#else
    struct timeval tv;
    tv.tv_sec = (time_t)(ms / 1000u);
    tv.tv_usec = (suseconds_t)((ms % 1000u) * 1000u);
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
#ifdef SO_NOSIGPIPE
    { int one = 1; (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)); }
#endif
}

/* Non-blocking connect bounded by timeout_ms; the socket is left blocking. */
static bool ucp_sock_connect(ucp_sock_t fd, const struct sockaddr *sa, socklen_t sl, uint32_t timeout_ms) {
    int ok = 0;
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(fd, FIONBIO, &nb);
    if (connect(fd, sa, (int)sl) == 0) ok = 1;
    else if (WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set wf; FD_ZERO(&wf); FD_SET(fd, &wf);
        struct timeval tv; tv.tv_sec = (long)(timeout_ms / 1000u); tv.tv_usec = (long)((timeout_ms % 1000u) * 1000u);
        int so_err = 0; int el = (int)sizeof(so_err);
        if (select(0, NULL, &wf, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&so_err, &el) == 0 && so_err == 0) ok = 1;
    }
    nb = 0;
    ioctlsocket(fd, FIONBIO, &nb);
#else
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    if (connect(fd, sa, sl) == 0) ok = 1;
    else if (errno == EINPROGRESS) {
        fd_set wf; FD_ZERO(&wf); FD_SET(fd, &wf);
        struct timeval tv; tv.tv_sec = (time_t)(timeout_ms / 1000u); tv.tv_usec = (suseconds_t)((timeout_ms % 1000u) * 1000u);
        int so_err = 0; socklen_t el = sizeof(so_err);
        if (select(fd + 1, NULL, &wf, NULL, &tv) > 0 &&
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &el) == 0 && so_err == 0) ok = 1;
    }
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl);
#endif
    return ok != 0;
}

/* Resolve host:port (IPv4) and connect. mark_owner != 0 records the patched
 * esp_tls stage marks 1 (resolved) and 2 (TCP connected). */
static bool ucp_tcp_open(ucp_conn_t *c, const char *host, const char *port,
                         uint32_t timeout_ms, auint mark_owner) {
    struct addrinfo hints, *res = NULL;
    memset(c, 0, sizeof(*c));
    c->fd = UCP_INVALID_SOCK;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) return false;
    if (mark_owner) cu_uzenet_ssl_mark(mark_owner, 1u, 0);
    ucp_sock_t fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd == UCP_INVALID_SOCK) { freeaddrinfo(res); return false; }
    bool ok = ucp_sock_connect(fd, res->ai_addr, (socklen_t)res->ai_addrlen, timeout_ms);
    freeaddrinfo(res);
    if (!ok) { ucp_sock_close(fd); return false; }
    ucp_sock_timeouts(fd, timeout_ms);
    c->fd = fd;
    if (mark_owner) cu_uzenet_ssl_mark(mark_owner, 2u, 0);
    return true;
}

static void ucp_conn_close(ucp_conn_t *c) {
#ifdef UCP_HAVE_TLS
    if (c->ssl) { SSL_free(c->ssl); c->ssl = NULL; }
    if (c->ctx) { SSL_CTX_free(c->ctx); c->ctx = NULL; }
#endif
    if (c->fd != UCP_INVALID_SOCK) { ucp_sock_close(c->fd); c->fd = UCP_INVALID_SOCK; }
}

#ifdef UCP_HAVE_TLS
static int ucp_pem_no_password(char *buf, int size, int rw, void *arg) {
    (void)buf; (void)size; (void)rw; (void)arg;
    return 0;
}

/* mbedTLS X.509 verify flags for the OpenSSL verify result. */
static int ucp_tls_cert_flags(long vr) {
    switch (vr) {
        case X509_V_OK: return 0;
        case X509_V_ERR_CERT_HAS_EXPIRED: return 0x01;            /* BADCERT_EXPIRED */
        case X509_V_ERR_CERT_REVOKED: return 0x02;                /* BADCERT_REVOKED */
#ifdef X509_V_ERR_HOSTNAME_MISMATCH
        case X509_V_ERR_HOSTNAME_MISMATCH: return 0x04;           /* BADCERT_CN_MISMATCH */
#endif
        case X509_V_ERR_CERT_NOT_YET_VALID: return 0x200;         /* BADCERT_FUTURE */
        default: return 0x08;                                     /* BADCERT_NOT_TRUSTED */
    }
}

/* esp_tls_conn_new_sync with an esp_tls_cfg_t: no CA -> VERIFY_NONE (as
 * esp_tls_mbedtls.c set_client_config); a CA -> VERIFY_REQUIRED against
 * that CA only, with the host as SNI and expected name. */
static bool ucp_tls_handshake(ucp_conn_t *c, const char *host,
                              const uint8_t *ca, size_t ca_len,
                              const uint8_t *cert, size_t cert_len,
                              const uint8_t *key, size_t key_len,
                              int *tls_err, int *cert_flags) {
    c->ctx = SSL_CTX_new(TLS_client_method());
    if (!c->ctx) return false;
    SSL_CTX_set_verify(c->ctx, SSL_VERIFY_NONE, NULL);
    if (ca && ca_len) {
        X509_STORE *st = X509_STORE_new();
        BIO *b = BIO_new_mem_buf(ca, (int)ca_len);
        X509 *x = NULL;
        int n = 0;
        while (b && (x = PEM_read_bio_X509(b, NULL, ucp_pem_no_password, NULL)) != NULL) {
            if (X509_STORE_add_cert(st, x) == 1) n++;
            X509_free(x);
        }
        BIO_free(b);
        ERR_clear_error();
        if (!n) { X509_STORE_free(st); return false; }
        SSL_CTX_set_cert_store(c->ctx, st);
        SSL_CTX_set_verify(c->ctx, SSL_VERIFY_PEER, NULL);
    }
    if (cert && key) {
        BIO *b = BIO_new_mem_buf(cert, (int)cert_len);
        X509 *x = b ? PEM_read_bio_X509(b, NULL, ucp_pem_no_password, NULL) : NULL;
        BIO_free(b);
        b = BIO_new_mem_buf(key, (int)key_len);
        EVP_PKEY *k = b ? PEM_read_bio_PrivateKey(b, NULL, ucp_pem_no_password, NULL) : NULL;
        BIO_free(b);
        bool ok = x && k && SSL_CTX_use_certificate(c->ctx, x) == 1 &&
                  SSL_CTX_use_PrivateKey(c->ctx, k) == 1;
        X509_free(x); EVP_PKEY_free(k);
        if (!ok) { ERR_clear_error(); return false; }
    }
    c->ssl = SSL_new(c->ctx);
    if (!c->ssl) return false;
    SSL_set_fd(c->ssl, (int)c->fd);
    SSL_set_tlsext_host_name(c->ssl, host);
    if (ca && ca_len) SSL_set1_host(c->ssl, host);
    int rc = SSL_connect(c->ssl);
    if (rc == 1) return true;
    long vr = SSL_get_verify_result(c->ssl);
    if (vr != X509_V_OK) {
        if (tls_err) *tls_err = -0x2700;   /* MBEDTLS_ERR_X509_CERT_VERIFY_FAILED */
        if (cert_flags) *cert_flags = ucp_tls_cert_flags(vr);
    } else if (tls_err) {
        *tls_err = -0x7780;                /* MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE */
    }
    ERR_clear_error();
    return false;
}
#endif

static int ucp_conn_read(ucp_conn_t *c, void *dst, size_t len) {
#ifdef UCP_HAVE_TLS
    if (c->ssl) {
        int r = SSL_read(c->ssl, dst, (int)len);
        if (r > 0) return r;
        int e = SSL_get_error(c->ssl, r);
        ERR_clear_error();
        return (e == SSL_ERROR_ZERO_RETURN) ? 0 : -1;
    }
#endif
    int r = (int)recv(c->fd, (char *)dst, (int)len, 0);
    return r < 0 ? -1 : r;
}

static bool ucp_conn_write_all(ucp_conn_t *c, const void *src, size_t len) {
    const uint8_t *p = (const uint8_t *)src;
    size_t sent = 0u;
    while (sent < len) {
        int w;
#ifdef UCP_HAVE_TLS
        if (c->ssl) {
            w = SSL_write(c->ssl, p + sent, (int)(len - sent));
            if (w <= 0) { ERR_clear_error(); return false; }
        } else
#endif
        {
#ifdef MSG_NOSIGNAL
            w = (int)send(c->fd, (const char *)p + sent, (int)(len - sent), MSG_NOSIGNAL);
#else
            w = (int)send(c->fd, (const char *)p + sent, (int)(len - sent), 0);
#endif
            if (w <= 0) return false;
        }
        sent += (size_t)w;
    }
    return true;
}
#endif /* !__EMSCRIPTEN__ */

/* ------------------------------------------------------------------------ */
/* PKI partitions (un_sys_ctl.inc ucp_pki_*)                                 */
/* ------------------------------------------------------------------------ */

static uint32_t ucp_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len) {
    crc = ~crc;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (unsigned k = 0; k < 8u; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint16_t ucp_get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t ucp_get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* mbedtls_x509_crt_parse / mbedtls_pk_parse_key over a NUL-terminated item. */
static bool ucp_pki_item_parses(uint8_t slot, const uint8_t *p, size_t n) {
#ifdef UCP_HAVE_TLS
    bool ok;
    if (slot == 2u) {
        BIO *b = BIO_new_mem_buf(p, (int)n);
        EVP_PKEY *k = b ? PEM_read_bio_PrivateKey(b, NULL, ucp_pem_no_password, NULL) : NULL;
        BIO_free(b);
        if (!k) { const unsigned char *q = p; k = d2i_AutoPrivateKey(NULL, &q, (long)n); }
        ok = k != NULL;
        EVP_PKEY_free(k);
    } else {
        /* mbedTLS parses a PEM chain and fails if any certificate fails. */
        BIO *b = BIO_new_mem_buf(p, (int)n);
        X509 *x;
        unsigned good = 0;
        while (b && (x = PEM_read_bio_X509(b, NULL, ucp_pem_no_password, NULL)) != NULL) {
            good++; X509_free(x);
        }
        BIO_free(b);
        if (!good) { const unsigned char *q = p; x = d2i_X509(NULL, &q, (long)n); good = x ? 1u : 0u; X509_free(x); }
        ok = good != 0u;
    }
    ERR_clear_error();
    return ok;
#else
    /* No TLS library in this build: accept a complete PEM block. */
    (void)slot;
    const char *s = (const char *)p;
    return n > 0u && strstr(s, "-----BEGIN ") && strstr(s, "-----END ");
#endif
}

/* ucp_pki_inspect: 0xF1F1 header, crc32_le(0, image), per-item type and PEM
 * check, optional copy of item extract_id. false = partition unreadable. */
static bool ucp_pki_inspect(uint8_t slot, coproc_sys_pki_info_t *info,
                            int extract_id, uint8_t **pem_out, size_t *pem_len_out) {
    if (info) { memset(info, 0, sizeof(*info)); info->slot = slot; }
    if (pem_out) *pem_out = NULL;
    if (pem_len_out) *pem_len_out = 0u;
    uint32_t addr = 0u, psize = 0u;
    if (!ucp_spi_partition(slot, &addr, &psize) || psize < 16u || psize > 16384u) return false;
    if (info) info->present = 1u;
    uint8_t hdr[8];
    if (!ucp_spi_read(addr, hdr, sizeof(hdr))) return false;
    if (hdr[0] != 0xF1u || hdr[1] != 0xF1u) return true;
    uint16_t count = ucp_get16(hdr + 2);
    uint32_t body_len = ucp_get32(hdr + 4);
    if (!count || count > 8u || !body_len || (body_len & 3u) || body_len + 8u > psize) return true;
    uint16_t total = (uint16_t)(body_len + 8u);
    uint8_t *img = (uint8_t *)malloc((size_t)total + 1u);
    if (!img) return false;
    if (!ucp_spi_read(addr, img, total)) { free(img); return false; }
    uint32_t crc = ucp_crc32_le(0u, img, total);
    uint8_t expect_type = (uint8_t)(slot + 1u);
    uint32_t off = 8u;
    bool hdr_ok = true, pem_ok = true;
    for (uint16_t i = 0; i < count; i++) {
        if (off + 4u > total) { hdr_ok = false; break; }
        uint8_t itype = img[off], iid = img[off + 1u];
        uint16_t plen = ucp_get16(img + off + 2u);
        uint32_t pad = ((uint32_t)plen + 3u) & ~3u;
        off += 4u;
        if (itype != expect_type || plen < 16u || off + pad > total) { hdr_ok = false; break; }
        uint8_t saved = img[off + plen];
        img[off + plen] = '\0';
        if (!ucp_pki_item_parses(slot, img + off, (size_t)plen + 1u)) pem_ok = false;
        if (extract_id >= 0 && (int)iid == extract_id && pem_out && !*pem_out) {
            uint8_t *copy = (uint8_t *)malloc((size_t)plen + 1u);
            if (copy) {
                memcpy(copy, img + off, (size_t)plen + 1u);
                *pem_out = copy;
                if (pem_len_out) *pem_len_out = (size_t)plen + 1u;
            }
        }
        img[off + plen] = saved;
        off += pad;
    }
    if (off != total) hdr_ok = false;
    if (info && hdr_ok) {
        info->valid_hdr = 1u;
        info->valid_pem = pem_ok ? 1u : 0u;
        info->image_bytes = total;
        info->item_count = count;
        info->crc32 = crc;
    }
    memset(img, 0, total);
    free(img);
    return true;
}

static bool ucp_pki_erase(uint32_t addr, uint32_t len) {
    uint32_t sectors = (len + 4095u) / 4096u;
    for (uint32_t s = 0; s < sectors; s++) {
        if (!ucp_spi_erase_sector(addr + s * 4096u)) return false;
    }
    return true;
}

/* ucp_flash_write_aligned: spi_flash_write without an erase. */
static bool ucp_pki_write_aligned(uint32_t addr, const uint8_t *src, uint16_t len) {
    return ucp_spi_program(addr, src, len);
}

static bool ucp_pki_flash_verify(uint8_t slot, const uint8_t *src, uint16_t len) {
    uint32_t addr = 0u, psize = 0u;
    if (!ucp_spi_partition(slot, &addr, &psize) || !len || (len & 3u) || len > psize) return false;
    uint32_t expect = ucp_crc32_le(0u, src, len);
    coproc_sys_pki_info_t pi;
    return ucp_pki_erase(addr, len) && ucp_pki_write_aligned(addr, src, len) &&
           ucp_pki_inspect(slot, &pi, -1, NULL, NULL) &&
           pi.valid_hdr && pi.valid_pem && pi.crc32 == expect;
}

static struct {
    uint8_t  active, slot;
    uint16_t total, written;
    uint32_t base_addr;
} ucp_pki_wr;

/* ------------------------------------------------------------------------ */
/* LINK_TEST / ENROLL jobs (un_sys_ctl.inc ucp_link_test_task/enroll_task)   */
/* ------------------------------------------------------------------------ */

#define UCP_TLS_OWNER_JOB 0x100u

#if !defined(__EMSCRIPTEN__)
/* ucp_tls_open: esp_tls_conn_new_sync with cfg.timeout_ms = 12000. */
static bool ucp_tls_open(ucp_conn_t *c, const char *host, uint16_t port,
                         const uint8_t *ca, size_t ca_len,
                         const uint8_t *cert, size_t cert_len,
                         const uint8_t *key, size_t key_len,
                         int16_t *te_out, int16_t *cf_out) {
    char ps[8];
    snprintf(ps, sizeof(ps), "%u", (unsigned)port);
    cu_uzenet_ssl_mark(UCP_TLS_OWNER_JOB, 0u, 0);
    int te = 0, cf = 0;
    bool ok = ucp_sta_has_ip() && ucp_tcp_open(c, host, ps, 12000u, UCP_TLS_OWNER_JOB);
#ifdef UCP_HAVE_TLS
    if (ok) ok = ucp_tls_handshake(c, host, ca, ca_len, cert, cert_len, key, key_len, &te, &cf);
#else
    (void)ca; (void)ca_len; (void)cert; (void)cert_len; (void)key; (void)key_len;
    ok = false;
#endif
    if (!ok) {
        ucp_ssl_pending_err.tls_error = te;
        ucp_ssl_pending_err.cert_flags = cf;
        if (te_out) { *te_out = (int16_t)te; if (cf_out) *cf_out = (int16_t)cf; }
        ucp_conn_close(c);
    }
    cu_uzenet_ssl_mark(UCP_TLS_OWNER_JOB, 3u, ok ? 1 : -1);
    return ok;
}

/* ucp_tls_io: wr=1 writes all (0 / -1); wr=0 reads some (n, 0 EOF, -1). */
static int ucp_tls_io(ucp_conn_t *c, uint8_t *buf, size_t len, uint8_t wr) {
    if (wr) return ucp_conn_write_all(c, buf, len) ? 0 : -1;
    return ucp_conn_read(c, buf, len);
}

static uint32_t ucp_wall_ms(void) {
    return (uint32_t)(ucp_host_mono_us() / 1000u);
}

static void cu_boot6_log_append(const char *msg);

static void ucp_link_test_job(const char *host, uint16_t port, coproc_sys_link_test_t *out) {
    uint32_t t0 = ucp_wall_ms();
    uint8_t *ca = NULL, *cert = NULL, *key = NULL;
    size_t ca_len = 0u, cert_len = 0u, key_len = 0u;
    coproc_sys_pki_info_t pi;
    ucp_conn_t c;
    memset(&c, 0, sizeof(c));
    c.fd = UCP_INVALID_SOCK;
    memset(out, 0, sizeof(*out));
    if (!ucp_sta_has_ip()) { out->stage = COPROC_LINK_TEST_NO_WIFI; goto finish; }
    (void)ucp_pki_inspect(0u, &pi, 1, &ca, &ca_len);
    (void)ucp_pki_inspect(1u, &pi, 0, &cert, &cert_len);
    bool cert_ok = cert && pi.valid_pem;
    (void)ucp_pki_inspect(2u, &pi, 0, &key, &key_len);
    if (!ca || !cert_ok || !key || !pi.valid_pem) { out->stage = COPROC_LINK_TEST_BAD_PKI; goto cleanup; }
    {
        int16_t te = 0, cf = 0;
        if (!ucp_tls_open(&c, host, port, ca, ca_len, cert, cert_len, key, key_len, &te, &cf)) {
            out->tls_err = te;
            out->cert_flags = cf;
            out->stage = COPROC_LINK_TEST_TLS_FAIL; goto cleanup;
        }
    }
    {
        /* 1. Raw link ping 0x37 -> expect 0x38 */
        uint8_t ping = 0x37u, b = 0u;
        out->stage = COPROC_LINK_TEST_PING_FAIL;
        if (ucp_tls_io(&c, &ping, 1u, 1u) != 0) goto cleanup;
        uint32_t tw = ucp_wall_ms();
        bool got = false;
        while (ucp_wall_ms() - tw < 4000u) {
            int n = ucp_tls_io(&c, &b, 1u, 0u);
            if (n < 0) break;
            if (n == 1 && b == 0x38u) { got = true; break; }
            if (n == 0) break; /* closed: the next read cannot succeed */
        }
        if (!got) goto cleanup;
        /* 2. Cert-only Room probe UNTOOL00 -> expect a 10-byte 0x36 RSVP */
        static const uint8_t k_probe[14] = {
            0x20u, 'U', 'N', 'T', 'O', 'O', 'L', '0', '0', 0x26u, 0x00u, 0x00u, 0x35u, 0x00u
        };
        out->stage = COPROC_LINK_TEST_RSVP_FAIL;
        if (ucp_tls_io(&c, (uint8_t *)k_probe, sizeof(k_probe), 1u) != 0) goto cleanup;
        uint8_t left = 10u, tmp[16];
        tw = ucp_wall_ms();
        while (left && ucp_wall_ms() - tw < 5000u) {
            int n = ucp_tls_io(&c, tmp, sizeof(tmp), 0u);
            if (n <= 0) break;
            for (int i = 0; i < n && left; i++) {
                if (left == 10u && tmp[i] != 0x36u) continue;
                left--;
            }
        }
        if (!left) out->stage = COPROC_LINK_TEST_OK;
    }
cleanup:
    ucp_conn_close(&c);
    if (key) { memset(key, 0, key_len); free(key); }
    if (cert) { memset(cert, 0, cert_len); free(cert); }
    free(ca);
finish:
    {
        uint32_t dt = ucp_wall_ms() - t0;
        out->elapsed_ms = (uint16_t)(dt > 65535u ? 65535u : dt);
        out->min_heap = ucp_heap_free_now();
        if (out->stage != COPROC_LINK_TEST_OK && cu_uzenet_has(CU_UN_FEAT_BOOT6)) {
            char lmsg[64];
            int16_t t = out->tls_err;
            snprintf(lmsg, sizeof(lmsg), "LT fail st=%u t=%s%04X cf=%04X h=%luK",
                     (unsigned)out->stage, t < 0 ? "-" : "", (unsigned)(uint16_t)(t < 0 ? -t : t),
                     (unsigned)(uint16_t)out->cert_flags, (unsigned long)(out->min_heap / 1024u));
            cu_boot6_log_append(lmsg);
        }
    }
}

/* ucp_enroll_err: the reason goes to the caller as the name, and to /log. */
static void ucp_enroll_err(uint8_t rsp[120], coproc_sys_enroll_rsp_t *hdr, uint8_t st, const char *msg) {
    hdr->server_status = st;
    size_t n = strlen(msg);
    if (n == 0u) return;
    if (n > 64u) n = 64u;
    hdr->name_len = (uint8_t)n;
    memcpy(rsp + sizeof(*hdr), msg, n);
    if (cu_uzenet_has(CU_UN_FEAT_BOOT6)) cu_boot6_log_append(msg);
}

static uint16_t ucp_enroll_job(const char *host, const char *req, uint8_t flags, uint8_t rsp[120]) {
    coproc_sys_enroll_rsp_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.server_status = 0xFEu;
    uint8_t *ca = NULL, *buf = NULL;
    size_t ca_len = 0u, got = 0u, expected = 0u;
    ucp_conn_t c;
    memset(&c, 0, sizeof(c));
    c.fd = UCP_INVALID_SOCK;
    bool open = false;
    char diag[68];
    int16_t te = 0, cf = 0;
    uint16_t p0 = (flags & 1u) ? 34569u : 34568u;
    (void)ucp_pki_inspect(0u, NULL, 0, &ca, &ca_len);
    if (!ca) { ucp_enroll_err(rsp, &hdr, 0xFFu, "CA missing in client_ca"); goto done; }
    {
        open = ucp_tls_open(&c, host, p0, ca, ca_len, NULL, 0u, NULL, 0u, &te, &cf);
        if (!open && !(flags & 1u)) {
            int16_t te2 = 0, cf2 = 0;
            open = ucp_tls_open(&c, host, 34569u, ca, ca_len, NULL, 0u, NULL, 0u, &te2, &cf2);
            if (!open && !te && te2) { te = te2; cf = cf2; }
        }
    }
    free(ca);
    if (!open) {
        /* E is esp_tls's own code, which has no host equivalent: ESP_FAIL. */
        snprintf(diag, sizeof(diag), "TLS :%u E=%04X T=%s%04X CF=%04X NTP=%u H=%luK",
                 (unsigned)p0, 0xFFFFu, te < 0 ? "-" : "", (unsigned)(uint16_t)(te < 0 ? -te : te),
                 (unsigned)(uint16_t)cf, ucp_ntp_utc ? 1u : 0u,
                 (unsigned long)(ucp_heap_free_now() / 1024u));
        ucp_enroll_err(rsp, &hdr, 0xFEu, diag);
        goto done;
    }
    {
        uint8_t nl = '\n';
        if (ucp_tls_io(&c, (uint8_t *)req, strlen(req), 1u) != 0 ||
            ucp_tls_io(&c, &nl, 1u, 1u) != 0) {
            ucp_enroll_err(rsp, &hdr, 0xFEu, "Enroll request send failed");
            goto done;
        }
    }
    buf = (uint8_t *)malloc(4608u);
    if (!buf) goto done;
    {
        uint32_t t0 = ucp_wall_ms();
        while (got < 4608u && ucp_wall_ms() - t0 < 12000u) {
            size_t want = expected ? (expected - got) : (4608u - got);
            if (!want) break;
            int n = ucp_tls_io(&c, buf + got, want, 0u);
            if (n <= 0) break;
            got += (size_t)n;
            if (!expected && got >= 10u) {
                if (memcmp(buf, "UZE2", 4u) != 0 || buf[4] != 2u) { got = 0u; break; }
                expected = 10u + (size_t)buf[6] + (size_t)buf[7] + (size_t)ucp_get16(buf + 8);
                if (expected > 4608u) { got = 0u; break; }
            }
            if (expected && got >= expected) break;
        }
    }
    ucp_conn_close(&c);
    if (!expected || got < expected) {
        snprintf(diag, sizeof(diag), "Enroll reply %u/%u", (unsigned)got, (unsigned)expected);
        ucp_enroll_err(rsp, &hdr, 0xFEu, diag);
        goto done;
    }
    {
        uint8_t st = buf[5], nlen = buf[6], reclen = buf[7];
        uint16_t clen = ucp_get16(buf + 8);
        hdr.server_status = st;
        if (st != 0u) {
            hdr.name_len = nlen > 80u ? 80u : nlen;
            memcpy(rsp + sizeof(hdr), buf + 10u, hdr.name_len);
            goto done;
        }
        const uint8_t *uzp = buf + 10u + nlen + reclen;
        bool cert_ok = false, key_ok = false;
        if (clen >= 32u && memcmp(uzp, "UZP2", 4u) == 0) {
            uint16_t csz = ucp_get16(uzp + 4), ksz = ucp_get16(uzp + 6);
            if (csz && ksz && (uint32_t)8u + csz + ksz == clen) {
                for (unsigned a = 0; a < 2u && !(cert_ok && key_ok); a++) {
                    cert_ok = ucp_pki_flash_verify(1u, uzp + 8u, csz);
                    key_ok = cert_ok && ucp_pki_flash_verify(2u, uzp + 8u + csz, ksz);
                }
            } else {
                snprintf(diag, sizeof(diag), "Bad UZP2 len=%u", (unsigned)clen);
                ucp_enroll_err(rsp, &hdr, 0xFFu, diag);
                goto done;
            }
        } else {
            snprintf(diag, sizeof(diag), "Bad UZP2 hdr=%u", (unsigned)clen);
            ucp_enroll_err(rsp, &hdr, 0xFFu, diag);
            goto done;
        }
        if (!cert_ok || !key_ok) {
            ucp_enroll_err(rsp, &hdr, 0xFFu, cert_ok ? "PKI flash/verify fail: key" : "PKI flash/verify fail: cert");
            goto done;
        }
        hdr.pki_verified = 1u;
        hdr.name_len = nlen > 24u ? 24u : nlen;
        hdr.recovery_len = reclen > 40u ? 40u : reclen;
        memcpy(rsp + sizeof(hdr), buf + 10u, hdr.name_len);
        memcpy(rsp + sizeof(hdr) + hdr.name_len, buf + 10u + nlen, hdr.recovery_len);
    }
done:
    ucp_conn_close(&c);
    if (buf) { memset(buf, 0, 4608u); free(buf); }
    memcpy(rsp, &hdr, sizeof(hdr));
    return (uint16_t)(sizeof(hdr) + hdr.name_len + hdr.recovery_len);
}
#endif /* !__EMSCRIPTEN__ */

/* ------------------------------------------------------------------------ */
/* SYS_CTL (un_sys_ctl.inc ucp_sys_ctl)                                     */
/* ------------------------------------------------------------------------ */

/* BL6 SYS_CTL ops (un_sys_ctl.inc CONFIG_UN_BOOT6_HOST block) live with the
 * BL6 host adapter in cu_esp_boot6.inc: prefs persistence + RAM handoffs. */
static boole cu_boot6_sys_ctl(uint8_t op, uint8_t flags, const uint8_t *data, uint16_t data_len,
                              uint8_t *out_status, uint8_t *out_buf, uint16_t out_cap,
                              uint16_t *out_len);

static void ucp_parse_mac_str(const char *s, uint8_t out[6]) {
    memset(out, 0, 6);
    if (!s || !s[0]) return;
    unsigned v[6] = {0, 0, 0, 0, 0, 0};
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
        for (int i = 0; i < 6; i++) out[i] = (uint8_t)(v[i] & 0xFFu);
    }
}

static uint32_t ucp_parse_ipv4_be(const char *s, uint32_t fallback_be) {
    if (!s || !s[0]) return fallback_be;
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 &&
        a <= 255u && b <= 255u && c <= 255u && d <= 255u) {
        return htonl((a << 24) | (b << 16) | (c << 8) | d);
    }
    return fallback_be;
}

/* STA IPv4 (network order) while the station has an address, else 0. */
static uint32_t ucp_sta_ip_be(void) {
    cu_state_esp_t *es = cu_esp_get_state();
    if (!ucp_sta_has_ip()) return 0u;
    return ucp_parse_ipv4_be((const char *)es->station_ip, htonl(0x7F000001u));
}

static int ucp_reply(uint8_t *out_status, uint8_t *out_buf, uint16_t out_cap,
                     uint16_t *out_len, const void *src, uint16_t len) {
    if (out_cap < len) { *out_status = COPROC_SYS_ST_FAILED; return -1; }
    memcpy(out_buf, src, len);
    *out_len = len;
    *out_status = COPROC_SYS_ST_OK;
    return 0;
}

/* esp_wifi_set_config + esp_wifi_disconnect + esp_wifi_connect: drop the
 * association, then associate again on the emulator's measured Wi-Fi
 * timing (WIFI CONNECTED, then WIFI GOT IP). */
void cu_esp_wifi_join_cycles(uint8 boot, auint *connect_cycles, auint *gotip_cycles);
static void ucp_wifi_rejoin(cu_state_esp_t *es) {
    char ssid[33], pass[65];
    size_t n = strnlen((const char *)es->wifi_name, sizeof(ssid) - 1u);
    memcpy(ssid, es->wifi_name, n); ssid[n] = '\0';
    n = strnlen((const char *)es->wifi_pass, sizeof(pass) - 1u);
    memcpy(pass, es->wifi_pass, n); pass[n] = '\0';
    cu_esp_ap_disconnect(es, 0u);
    if (cu_esp_ap_start_join(es, ssid, pass, NULL) != 0) {
        /* Build without the SoftAP/LAN overlay: association timers only. */
        es->state &= ~(uint32)(ESP_AP_CONNECTED | ESP_INTERNET_ACCESS);
        cu_esp_wifi_join_cycles(0u, &es->join_delay_timer, &es->ip_delay_timer);
    }
    /* Not an AT+CWJAP: no OK/ERROR completion on the AT port. */
    es->wifi_join_pending = 0u;
}

static int ucp_host_sys_ctl(void *user, const coproc_cmd_sys_ctl_t *cmd,
                            const uint8_t *data, uint16_t data_len,
                            uint8_t *out_status, uint8_t *out_buf,
                            uint16_t out_cap, uint16_t *out_len) {
    (void)user;
    if (!cmd || !out_status || !out_len) return -1;
    *out_len = 0u;
    uint8_t st = COPROC_SYS_ST_OK;
    cu_state_esp_t *es = cu_esp_get_state();
    if (!es) { *out_status = COPROC_SYS_ST_FAILED; return -1; }
    switch (cmd->op) {
        /* Saved-link and crash-record ops exist only in CONFIG_UN_DEFERRED_LINK
         * builds; otherwise they fall through to UNSUPPORTED. */
        case COPROC_SYS_LINK_STATUS: {
            if (!cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            coproc_sys_link_status_t s;
            memset(&s, 0, sizeof(s));
            s.saved = es->uzenet_link_enabled ? 1u : 0u;
            s.state = es->translink_state;
            if (es->uzenet_link_enabled) {
                s.kind  = es->uzenet_link_kind;
                s.port  = es->uzenet_link_port;
                s.keepalive = es->uzenet_link_keepalive;
                size_t hl = strlen((const char *)es->uzenet_link_host);
                if (hl >= sizeof(s.host)) hl = sizeof(s.host) - 1u;
                memcpy(s.host, es->uzenet_link_host, hl);
            }
            return ucp_reply(out_status, out_buf, out_cap, out_len, &s, sizeof(s));
        }
        case COPROC_SYS_LINK_START:
            /* BUSY unless ready, idle, enough heap for the start task
             * (UN_LINK_START_STACK 3584 + 1024) and the HELD link is claimed;
             * the start itself runs after coprocessor exit. */
            if (!cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            if (!ucp_un_ready() || un_session.active ||
                ucp_heap_free_now() < 3584u + 1024u || !un_link_claim()) {
                st = COPROC_SYS_ST_BUSY;
            } else {
                ucp_post_action = UCP_POST_LINK_START;
            }
            break;
        case COPROC_SYS_LINK_SAVE: {
            if (!cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            if (data_len <= sizeof(coproc_sys_link_save_t)) { st = COPROC_SYS_ST_BAD_ARG; break; }
            coproc_sys_link_save_t ls;
            memcpy(&ls, data, sizeof(ls));
            size_t hl = (size_t)(data_len - sizeof(ls));
            while (hl > 0u && data[sizeof(ls) + hl - 1u] == 0u) hl--;
            uint16_t reconn = ls.reconnect ? ls.reconnect : 10u;
            if (!hl || hl >= sizeof(es->uzenet_link_host) ||
                (ls.kind != UN_LINK_KIND_SSL && ls.kind != UN_LINK_KIND_SSLV6) ||
                !ls.port || ls.keepalive > 7200u || ls.auth > 3u ||
                ls.pki > 15u || ls.ca > 15u || reconn > 6000u) {
                st = COPROC_SYS_ST_BAD_ARG; break;
            }
            es->uzenet_link_enabled = 1u;
            es->uzenet_link_kind = ls.kind;
            es->uzenet_link_port = ls.port;
            es->uzenet_link_keepalive = ls.keepalive;
            es->uzenet_link_reconnect = reconn;
            es->uzenet_link_auth = ls.auth;
            es->uzenet_link_pki = ls.pki;
            es->uzenet_link_ca = ls.ca;
            memcpy(es->uzenet_link_host, data + sizeof(ls), hl);
            es->uzenet_link_host[hl] = '\0';
            cu_esp_save_config();
            cu_esp_tls_session_clear(); /* un_tls_session_clear() */
            if (es->translink_state == UNSL_NONE || es->translink_state == UNSL_FAILED)
                es->translink_state = UNSL_HELD;
            break;
        }
        case COPROC_SYS_LINK_DEL:
            if (!cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            es->uzenet_link_enabled = 0u;
            es->uzenet_link_kind = 0u;
            es->uzenet_link_port = 0u;
            es->uzenet_link_keepalive = 0u;
            es->uzenet_link_reconnect = 0u;
            es->uzenet_link_auth = 0u;
            es->uzenet_link_pki = 0u;
            es->uzenet_link_ca = 0u;
            es->uzenet_link_host[0] = '\0';
            cu_esp_save_config();
            es->uzenet_link_active = 0u; /* un_link_tls_active = 0 */
            cu_esp_tls_session_clear();
            if (es->translink_state == UNSL_HELD || es->translink_state == UNSL_FAILED)
                es->translink_state = UNSL_NONE;
            break;
        case COPROC_SYS_CRASH_GET: {
            if (!cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            coproc_sys_crash_t cr;
            memset(&cr, 0, sizeof(cr));
            cr.reset_reason = ucp_reset_reason;
            if (ucp_crash_valid()) {
                cr.valid = 1u;
                cr.kind = (uint8_t)((ucp_crash[0] >> 16) & 15u);
                cr.exccause = (uint8_t)((ucp_crash[0] >> 8) & 255u);
                cr.pc = ucp_crash[1];
                cr.excvaddr = ucp_crash[2];
            }
            return ucp_reply(out_status, out_buf, out_cap, out_len, &cr, sizeof(cr));
        }
        case COPROC_SYS_CRASH_CLEAR:
            if (!cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            ucp_crash[0] = 0u;
            break;
        case COPROC_SYS_SSL_INFO: {
            coproc_sys_ssl_info_t si;
            memset(&si, 0, sizeof(si));
            si.ip_ms = ucp_ssl_timing.ip; si.start_ms = ucp_ssl_timing.start;
            si.dns_ms = ucp_ssl_timing.dns; si.tcp_ms = ucp_ssl_timing.tcp;
            si.done_ms = ucp_ssl_timing.done;
            si.attempts = (uint16_t)(ucp_ssl_timing.attempts > 65535u ? 65535u : ucp_ssl_timing.attempts);
            si.failures = (uint16_t)(ucp_ssl_timing.failures > 65535u ? 65535u : ucp_ssl_timing.failures);
            si.stage = (uint8_t)ucp_ssl_timing.stage;
            si.result = (int8_t)(ucp_ssl_timing.result < -128 ? -128
                               : (ucp_ssl_timing.result > 127 ? 127 : ucp_ssl_timing.result));
            si.err_count = ucp_ssl_failure_count;
            if (ucp_ssl_failure_count > 0u) {
                unsigned li = (ucp_ssl_failure_next + UCP_SSL_FAILURE_SLOTS - 1u) % UCP_SSL_FAILURE_SLOTS;
                si.last_conn_state = (uint8_t)ucp_ssl_failures[li].connection_state;
                si.last_hs_state = (uint8_t)ucp_ssl_failures[li].handshake_state;
                si.last_esp_err = (int16_t)ucp_ssl_failures[li].esp_error;
                si.last_tls_err = (int16_t)ucp_ssl_failures[li].tls_error;
                si.last_cert_flags = (int16_t)ucp_ssl_failures[li].cert_flags;
                si.last_sys_err = (int16_t)ucp_ssl_failures[li].system_error;
                si.last_min_heap8 = ucp_ssl_failures[li].min_heap8;
            }
            return ucp_reply(out_status, out_buf, out_cap, out_len, &si, sizeof(si));
        }
        case COPROC_SYS_BL6_GET:
        case COPROC_SYS_BL6_SET_RETURN:
        case COPROC_SYS_BL6_SET_BOOT:
        case COPROC_SYS_BL6_SET_PRESENCE:
        case COPROC_SYS_BL6_SET_THEME:
        case COPROC_SYS_BL6_SET_PUSH:
        case COPROC_SYS_APP_DBG:
            /* CONFIG_UN_BOOT6_HOST only. */
            if (!cu_uzenet_has(CU_UN_FEAT_BOOT6)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            (void)cu_boot6_sys_ctl(cmd->op, cmd->flags, data, data_len,
                                   out_status, out_buf, out_cap, out_len);
            return *out_status == COPROC_SYS_ST_OK ? 0 : -1;
        case COPROC_SYS_ROOM_CTL: {
            if (!cu_uzenet_has(CU_UN_FEAT_LAN_ROOM)) { st = COPROC_SYS_ST_UNSUPPORTED; break; }
            if (cmd->flags != 0xFFu) {
                uint8_t mode = cmd->flags, slot = data_len >= 1u ? data[0] : 0u;
                if (!ucp_un_ready() || mode > UNROOM_MODE_AUTO || slot > UNROOM_MAX_SLOT ||
                    cu_uzenet_unroom_set(mode, slot) != 0) {
                    st = COPROC_SYS_ST_BAD_ARG; break;
                }
            }
            coproc_sys_room_info_t ri;
            auint m = 0u, sl = 0u, seats = 0u, port = 0u;
            memset(&ri, 0, sizeof(ri));
            cu_uzenet_unroom_query(&m, &sl, &seats, &port);
            ri.mode = (uint8_t)m; ri.slot = (uint8_t)sl; ri.seats = (uint8_t)seats;
            ri.port = (uint16_t)port;
            if (out_cap >= sizeof(ri)) return ucp_reply(out_status, out_buf, out_cap, out_len, &ri, sizeof(ri));
            break;
        }
        case COPROC_SYS_PKI_INFO: {
            coproc_sys_pki_info_t pi;
            if (cmd->flags > 2u) { st = COPROC_SYS_ST_BAD_ARG; break; }
            if (!ucp_pki_inspect(cmd->flags, &pi, -1, NULL, NULL)) { st = COPROC_SYS_ST_FAILED; break; }
            return ucp_reply(out_status, out_buf, out_cap, out_len, &pi, sizeof(pi));
        }
        case COPROC_SYS_PKI_WRITE: {
            uint8_t slot = (uint8_t)(cmd->flags & 3u), sub = (uint8_t)((cmd->flags >> 4) & 3u);
            uint32_t paddr = 0u, psize = 0u;
            if (!ucp_spi_partition(slot, &paddr, &psize)) { st = COPROC_SYS_ST_BAD_ARG; break; }
            if (sub == 0u) {
                uint16_t total = data_len >= 2u ? ucp_get16(data) : 0u;
                if (!total || (total & 3u) || total > psize) { st = COPROC_SYS_ST_BAD_ARG; break; }
                ucp_pki_wr.active = 0u;
                if (!ucp_pki_erase(paddr, total)) { st = COPROC_SYS_ST_FAILED; break; }
                ucp_pki_wr.active = 1u; ucp_pki_wr.slot = slot; ucp_pki_wr.total = total;
                ucp_pki_wr.written = 0u; ucp_pki_wr.base_addr = paddr;
            } else if (sub == 1u) {
                if (!ucp_pki_wr.active || ucp_pki_wr.slot != slot || data_len <= 2u) { st = COPROC_SYS_ST_BAD_ARG; break; }
                uint16_t off = ucp_get16(data), clen = (uint16_t)(data_len - 2u);
                if ((off & 3u) || (clen & 3u) || (uint32_t)off + clen > ucp_pki_wr.total || clen > 256u) {
                    st = COPROC_SYS_ST_BAD_ARG; break;
                }
                if (!ucp_pki_write_aligned(ucp_pki_wr.base_addr + off, data + 2u, clen)) {
                    st = COPROC_SYS_ST_FAILED; break;
                }
                if ((uint16_t)(off + clen) > ucp_pki_wr.written) ucp_pki_wr.written = (uint16_t)(off + clen);
            } else if (sub == 2u) {
                ucp_pki_wr.active = 0u;
                coproc_sys_pki_info_t pi;
                if (!ucp_pki_inspect(slot, &pi, -1, NULL, NULL)) { st = COPROC_SYS_ST_FAILED; break; }
                uint32_t expect = data_len >= 4u ? ucp_get32(data) : 0u;
                if (out_cap >= sizeof(pi)) { memcpy(out_buf, &pi, sizeof(pi)); *out_len = sizeof(pi); }
                if (!pi.valid_hdr || !pi.valid_pem || (expect && pi.crc32 != expect)) st = COPROC_SYS_ST_FAILED;
            } else {
                st = COPROC_SYS_ST_BAD_ARG;
            }
            break;
        }
        case COPROC_SYS_LINK_TEST: {
            if (un_session.active) { st = COPROC_SYS_ST_BUSY; break; }
#if defined(__EMSCRIPTEN__)
            st = COPROC_SYS_ST_FAILED; /* no host sockets: the job cannot run */
            break;
#else
            char host[64];
            uint16_t port = 34567u;
            memset(host, 0, sizeof(host));
            if (data_len > 0u) {
                size_t n = data_len < sizeof(host) - 1u ? data_len : sizeof(host) - 1u;
                memcpy(host, data, n);
            }
            if (cu_uzenet_has(CU_UN_FEAT_DEFERRED_LINK) && !host[0] &&
                es->uzenet_link_enabled && es->uzenet_link_host[0]) {
                size_t hl = strnlen((const char *)es->uzenet_link_host, sizeof(host) - 1u);
                memcpy(host, es->uzenet_link_host, hl);
                host[hl] = '\0';
                port = es->uzenet_link_port;
            }
            if (!host[0]) strcpy(host, "uzenet.us");
            coproc_sys_link_test_t lt;
            uint64_t t0 = ucp_host_mono_us();
            ucp_link_test_job(host, port, &lt);
            ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t0);
            return ucp_reply(out_status, out_buf, out_cap, out_len, &lt, sizeof(lt));
#endif
        }
        case COPROC_SYS_ENROLL: {
            if (un_session.active || data_len < 4u) { st = COPROC_SYS_ST_BAD_ARG; break; }
            uint8_t hlen = data[0], rlen = data[1];
            if (!hlen || hlen >= 64u || !rlen || rlen >= 160u || (uint16_t)(2u + hlen + rlen) > data_len) {
                st = COPROC_SYS_ST_BAD_ARG; break;
            }
#if defined(__EMSCRIPTEN__)
            st = COPROC_SYS_ST_FAILED;
            break;
#else
            char host[64], req[160];
            uint8_t rsp[120];
            memset(host, 0, sizeof(host)); memset(req, 0, sizeof(req)); memset(rsp, 0, sizeof(rsp));
            memcpy(host, data + 2u, hlen);
            memcpy(req, data + 2u + hlen, rlen);
            uint64_t t0 = ucp_host_mono_us();
            uint16_t n = ucp_enroll_job(host, req, cmd->flags, rsp);
            ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t0);
            uint16_t copy = n < out_cap ? n : out_cap;
            return ucp_reply(out_status, out_buf, out_cap, out_len, rsp, copy);
#endif
        }
        case COPROC_SYS_WIFI_INFO: {
            coproc_sys_wifi_info_t wi;
            memset(&wi, 0, sizeof(wi));
            if (ucp_sta_has_ip()) {
                wi.connected = 1u;
                wi.ip4 = ucp_sta_ip_be();
                wi.gw4 = ucp_parse_ipv4_be((const char *)es->station_gateway, 0u);
            }
            wi.ntp_synced = ucp_ntp_utc ? 1u : 0u;
            ucp_parse_mac_str((const char *)es->station_mac, wi.mac);
            /* Associated: the AP record's RSSI/channel/SSID; otherwise the
             * configured SSID (esp_wifi_get_config) and zeros. */
            if (ucp_sta_associated()) {
                wi.rssi = ucp_sta_rssi(es);
                wi.channel = ucp_sta_channel(es);
            }
            size_t sl = strnlen((const char *)es->wifi_name, 32u);
            wi.ssid_len = (uint8_t)sl;
            if (sl) memcpy(wi.ssid, es->wifi_name, sl);
            return ucp_reply(out_status, out_buf, out_cap, out_len, &wi, sizeof(wi));
        }
        case COPROC_SYS_WIFI_JOIN: {
            if (data_len < 2u) { st = COPROC_SYS_ST_BAD_ARG; break; }
            uint8_t sl = data[0], pl = data[1];
            if (!sl || sl > 32u || pl > 64u || (uint16_t)(2u + sl + pl) > data_len) {
                st = COPROC_SYS_ST_BAD_ARG; break;
            }
            /* esp_wifi_set_storage + set_mode(STA) + set_config. */
            memset(es->wifi_name, 0, sizeof(es->wifi_name));
            memcpy(es->wifi_name, data + 2u, sl);
            memset(es->wifi_pass, 0, sizeof(es->wifi_pass));
            if (pl) memcpy(es->wifi_pass, data + 2u + sl, pl);
            if (es->wifi_mode != ESP_WIFI_MODE_STATION) {
                es->wifi_mode = ESP_WIFI_MODE_STATION;
                cu_esp_lan_on_cwmode_change(es);
            }
            if (cmd->flags & 1u) cu_esp_save_config();
            /* esp_wifi_connect() fails with the radio stopped. */
            if (ucp_stopped_wifi) { st = COPROC_SYS_ST_FAILED; break; }
            ucp_wifi_rejoin(es);
            break;
        }
        case COPROC_SYS_NET_BUF_CTL: {
            if (cmd->flags != 0xFFu) {
                uint16_t cw = (data_len >= 2u) ? (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8)) : 0u;
                uint16_t om = (data_len >= 4u) ? (uint16_t)((uint16_t)data[2] | ((uint16_t)data[3] << 8)) : 0u;
                if (!ucp_net_buf_set(cmd->flags, cw, om)) { st = COPROC_SYS_ST_BAD_ARG; break; }
            }
            coproc_sys_net_buf_t nb;
            memset(&nb, 0, sizeof(nb));
            nb.profile         = ucp_net_buf_profile;
            nb.wifi_rx_pkt_cap = 6u; /* CONFIG_ESP8266_WIFI_RX_PKT_NUM */
            nb.tcp_wnd         = ucp_net_buf_tcp_wnd;
            nb.ota_timeout_ms  = ucp_net_buf_ota_ms;
            nb.tcp_wnd_default = CU_NET_BUF_WND_DEFAULT;
            nb.free_heap       = ucp_heap_free_now();
            nb.largest_free_block = nb.free_heap; /* host heap: no fragmentation model */
            return ucp_reply(out_status, out_buf, out_cap, out_len, &nb, sizeof(nb));
        }
        default:
            st = COPROC_SYS_ST_UNSUPPORTED;
            break;
    }
    *out_status = st;
    return st == COPROC_SYS_ST_OK ? 0 : -1;
}

/* ------------------------------------------------------------------------ */
/* NET_FETCH (un_coproc.inc ucp_net_fetch + un_esp.inc un_http_*)            */
/* ------------------------------------------------------------------------ */

/* un_http_parse_url: optional http:// or https:// (none = http:80), host
 * 1..63 chars, optional :port 1..7 chars, path from the first '/'. */
static bool ucp_http_parse_url(const char *url, bool *is_https, char host[64], char port[8],
                               const char **out_path) {
    if (!url || !is_https || !host || !port || !out_path) return false;
    *is_https = false;
    if (strncmp(url, "https://", 8u) == 0) { *is_https = true; url += 8u; strcpy(port, "443"); }
    else if (strncmp(url, "http://", 7u) == 0) { url += 7u; strcpy(port, "80"); }
    else { strcpy(port, "80"); }
    const char *slash = strchr(url, '/');
    const char *host_end = slash ? slash : (url + strlen(url));
    const char *colon = strchr(url, ':');
    size_t hlen;
    if (colon && colon < host_end) {
        hlen = (size_t)(colon - url);
        size_t plen = (size_t)(host_end - (colon + 1));
        if (!hlen || hlen >= 64u || !plen || plen >= 8u) return false;
        memcpy(port, colon + 1, plen);
        port[plen] = '\0';
    } else {
        hlen = (size_t)(host_end - url);
        if (!hlen || hlen >= 64u) return false;
    }
    memcpy(host, url, hlen);
    host[hlen] = '\0';
    *out_path = slash ? slash : "/";
    return true;
}

#if !defined(__EMSCRIPTEN__)
/* un_http_read_line: up to '\n', CR stripped, excess bytes dropped. */
static bool ucp_http_read_line(ucp_conn_t *c, char *buf, size_t cap) {
    size_t n = 0u;
    for (;;) {
        char ch = 0;
        if (ucp_conn_read(c, &ch, 1u) <= 0) return false;
        if (ch == '\n') {
            if (n > 0u && buf[n - 1u] == '\r') --n;
            buf[n] = '\0';
            return true;
        }
        if (n + 1u < cap) buf[n++] = ch;
    }
}

static bool ucp_http_prefix(const char *line, const char *name) {
    size_t n = strlen(name);
    for (size_t i = 0; i < n; i++) {
        char a = line[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != name[i]) return false;
    }
    return true;
}

/* un_http_read_resp_hdrs, plus Transfer-Encoding: chunked so a chunked
 * body is stored decoded (the firmware would store the chunk framing). */
static bool ucp_http_read_resp_hdrs(ucp_conn_t *c, int *status_out, uint32_t *clen_out,
                                    bool *have_clen_out, bool *chunked_out) {
    char line[128];
    if (!ucp_http_read_line(c, line, sizeof(line))) return false;
    const char *sp = strchr(line, ' ');
    *status_out = sp ? atoi(sp + 1) : 0;
    *clen_out = 0u;
    *have_clen_out = false;
    *chunked_out = false;
    while (ucp_http_read_line(c, line, sizeof(line))) {
        if (line[0] == '\0') return true;
        if (ucp_http_prefix(line, "content-length:")) {
            const char *v = line + 15;
            while (*v == ' ' || *v == '\t') ++v;
            *clen_out = (uint32_t)strtoul(v, NULL, 10);
            *have_clen_out = true;
        } else if (ucp_http_prefix(line, "transfer-encoding:")) {
            for (const char *v = line + 18; *v; v++) {
                if (ucp_http_prefix(v, "chunked")) { *chunked_out = true; break; }
            }
        }
    }
    return false;
}

/* Body reader: plain bytes, or the payload of a chunked body. */
typedef struct { ucp_conn_t *c; bool chunked, eof; uint32_t chunk_left; } ucp_http_body_t;

static int ucp_http_body_read(ucp_http_body_t *b, uint8_t *dst, size_t want) {
    if (!b->chunked) return ucp_conn_read(b->c, dst, want);
    if (b->eof) return 0;
    if (b->chunk_left == 0u) {
        char line[128];
        if (!ucp_http_read_line(b->c, line, sizeof(line))) return -1;
        char *end = NULL;
        unsigned long n = strtoul(line, &end, 16);
        if (end == line) return -1;
        if (n == 0u) {
            /* Trailer section up to the empty line. */
            while (ucp_http_read_line(b->c, line, sizeof(line))) {
                if (!line[0]) { b->eof = true; return 0; }
            }
            return -1;
        }
        b->chunk_left = (uint32_t)n;
    }
    if (want > b->chunk_left) want = b->chunk_left;
    int r = ucp_conn_read(b->c, dst, want);
    if (r <= 0) return -1; /* the connection closed inside a chunk */
    b->chunk_left -= (uint32_t)r;
    if (b->chunk_left == 0u) {
        char crlf[4];
        if (!ucp_http_read_line(b->c, crlf, sizeof(crlf)) || crlf[0]) return -1;
    }
    return r;
}
#endif

/* ucp_net_fetch: one HTTP/1.1 GET, no redirects, 6 s connect and per-read
 * timeouts, no certificate verification for https (an all-zero
 * esp_tls_cfg_t selects MBEDTLS_SSL_VERIFY_NONE), body streamed into flash
 * at flash_off. The firmware blocks for the whole transfer; so does this
 * hook (see ucp_svc_blocking_us). */
static int ucp_host_net_fetch(void *user, const void *cmd_fetch, const char *url,
                              uint32_t flash_off, uint32_t max_bytes, void *out_fetch) {
    (void)user;
    const coproc_cmd_net_fetch_t *cmd = (const coproc_cmd_net_fetch_t *)cmd_fetch;
    coproc_rsp_net_fetch_t *rsp = (coproc_rsp_net_fetch_t *)out_fetch;
    if (cmd->op == COPROC_NFETCH_OP_STATUS || cmd->op == COPROC_NFETCH_OP_ABORT) {
        rsp->state = COPROC_NFETCH_ST_IDLE;
        return 0;
    }
    if (ucp_stopped_wifi || !url || !url[0] || max_bytes == 0u) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 2u;
        return -1;
    }
    bool is_https = false;
    char host[64], port[8];
    const char *path = NULL;
    if (!ucp_http_parse_url(url, &is_https, host, port, &path)) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 1u;
        return -1;
    }
#if defined(__EMSCRIPTEN__)
    (void)flash_off; (void)path;
    rsp->state = COPROC_NFETCH_ST_ERR;
    rsp->err_code = 2u; /* no host sockets in the browser build */
    return -1;
#else
    uint64_t t_start = ucp_host_mono_us();
    ucp_conn_t c;
    memset(&c, 0, sizeof(c));
    c.fd = UCP_INVALID_SOCK;
    bool open = ucp_sta_has_ip() && ucp_tcp_open(&c, host, port, 6000u, 0u);
#ifdef UCP_HAVE_TLS
    if (open && is_https) open = ucp_tls_handshake(&c, host, NULL, 0u, NULL, 0u, NULL, 0u, NULL, NULL);
#else
    if (open && is_https) open = false;
#endif
    if (!open) {
        ucp_conn_close(&c);
        ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t_start);
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 2u;
        return -1;
    }
    char req[256];
    int rlen = snprintf(req, sizeof(req),
                        "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
                        path, host);
    int st = 0;
    uint32_t clen = 0u;
    bool have_clen = false, chunked = false;
    if (rlen <= 0 || (size_t)rlen >= sizeof(req) ||
        !ucp_conn_write_all(&c, req, (size_t)rlen) ||
        !ucp_http_read_resp_hdrs(&c, &st, &clen, &have_clen, &chunked)) {
        ucp_conn_close(&c);
        ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t_start);
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 2u;
        return -1;
    }
    if (chunked) have_clen = false; /* RFC 9112: chunked overrides Content-Length */
    rsp->http_status = (uint16_t)(st > 0 ? st : 0);
    if (st != 200) {
        ucp_conn_close(&c);
        ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t_start);
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 3u;
        return -1;
    }
    if (have_clen && clen > max_bytes) {
        ucp_conn_close(&c);
        ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t_start);
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = 4u;
        rsp->bytes_total = clen;
        return -1;
    }
    rsp->bytes_total = have_clen ? clen : cmd->expected_len;
    ucp_http_body_t body = { &c, chunked, false, 0u };
    uint8_t buf[512];
    uint32_t done = 0u;
    int err = 0;
    while (!have_clen || done < clen) {
        size_t want = sizeof(buf);
        if (have_clen && clen - done < want) want = (size_t)(clen - done);
        int r = ucp_http_body_read(&body, buf, want);
        if (r < 0) { err = 2; break; }
        if (r == 0) break;
        if (done + (uint32_t)r > max_bytes) { err = 4; break; }
        if (ucp_host_flash_write(NULL, flash_off + done, buf, (uint16_t)r) != 0) { err = 6; break; }
        done += (uint32_t)r;
    }
    /* A body shorter than its Content-Length is a failed transfer. */
    if (!err && have_clen && done < clen) err = 2;
    ucp_conn_close(&c);
    ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t_start);
    rsp->bytes_done = done;
    if (err != 0 || done == 0u) {
        rsp->state = COPROC_NFETCH_ST_ERR;
        rsp->err_code = (uint8_t)(err ? err : 2);
        return -1;
    }
    if (rsp->bytes_total == 0u) rsp->bytes_total = done;
    rsp->state = COPROC_NFETCH_ST_DONE;
    return 0;
#endif
}

/* ------------------------------------------------------------------------ */
/* VM raw socket syscall (un_coproc.inc ucp_vm_net)                          */
/* ------------------------------------------------------------------------ */

#if !defined(__EMSCRIPTEN__)
static ucp_sock_t ucp_host_vm_sock = UCP_INVALID_SOCK;
static bool       ucp_host_vm_noroute; /* UDP "connected" with no station address */

static void ucp_host_vm_net_close(void) {
    if (ucp_host_vm_sock != UCP_INVALID_SOCK) {
        ucp_sock_close(ucp_host_vm_sock);
        ucp_host_vm_sock = UCP_INVALID_SOCK;
    }
    ucp_host_vm_noroute = false;
}

static bool ucp_vm_would_block(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAETIMEDOUT; /* lwIP: EAGAIN on timeout */
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

static int32_t ucp_host_vm_net(void *user, uint8_t op, uint32_t a, uint32_t b, uint32_t c,
                               uint8_t *buf, uint32_t buf_len) {
    (void)user;
    /* Without CONFIG_UN_RELAY the firmware hook answers ENOSYS to every op. */
    if (!cu_uzenet_has(CU_UN_FEAT_RELAY)) return -38;
    if (op == COPROC_VM_NET_CLOSE) { ucp_host_vm_net_close(); return 0; }
    if (ucp_stopped_wifi) return -1;
    if (op == COPROC_VM_NET_MY_IP) return (int32_t)ucp_sta_ip_be();
    if (op == COPROC_VM_NET_OPEN_TCP || op == COPROC_VM_NET_OPEN_UDP) {
        ucp_host_vm_net_close();
        if (!a || !b || b > 65535u) return -22;
        uint32_t ms = (c >= 200u && c <= 5000u) ? c : 2000u;
        bool route = ucp_sta_has_ip();
        /* lwIP: a TCP connect without an address fails at once; a UDP
         * connect only records the peer and later sends fail. */
        if (!route && op == COPROC_VM_NET_OPEN_TCP) return -110;
        ucp_sock_t fd = socket(AF_INET, op == COPROC_VM_NET_OPEN_UDP ? SOCK_DGRAM : SOCK_STREAM, 0);
        if (fd == UCP_INVALID_SOCK) return -1;
        struct sockaddr_in dst;
        memset(&dst, 0, sizeof(dst));
        dst.sin_family = AF_INET;
        dst.sin_port = htons((uint16_t)b);
        dst.sin_addr.s_addr = a;
        uint64_t t0 = ucp_host_mono_us();
        bool ok;
        if (!route) ok = true;
        else if (op == COPROC_VM_NET_OPEN_TCP) ok = ucp_sock_connect(fd, (struct sockaddr *)&dst, sizeof(dst), ms);
        else ok = (connect(fd, (struct sockaddr *)&dst, sizeof(dst)) == 0);
        ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t0);
        if (!ok) { ucp_sock_close(fd); return -110; }
        ucp_sock_timeouts(fd, ms);
        ucp_host_vm_sock = fd;
        ucp_host_vm_noroute = !route;
        return 0;
    }
    if (ucp_host_vm_sock == UCP_INVALID_SOCK) return -9;
    if (op == COPROC_VM_NET_SEND) {
        if (ucp_host_vm_noroute || !ucp_sta_has_ip()) return -5;
#ifdef MSG_NOSIGNAL
        int r = (int)send(ucp_host_vm_sock, (const char *)buf, (int)buf_len, MSG_NOSIGNAL);
#else
        int r = (int)send(ucp_host_vm_sock, (const char *)buf, (int)buf_len, 0);
#endif
        return (r >= 0) ? (int32_t)r : -5;
    }
    if (op == COPROC_VM_NET_RECV) {
        if (ucp_host_vm_noroute) return -11;
        uint64_t t0 = ucp_host_mono_us();
#ifdef _WIN32
        if (c & 1u) { u_long nb = 1; ioctlsocket(ucp_host_vm_sock, FIONBIO, &nb); }
        int r = (int)recv(ucp_host_vm_sock, (char *)buf, (int)buf_len, 0);
        bool wb = (r < 0) && ucp_vm_would_block();
        if (c & 1u) { u_long nb = 0; ioctlsocket(ucp_host_vm_sock, FIONBIO, &nb); }
#else
        int r = (int)recv(ucp_host_vm_sock, buf, buf_len, (c & 1u) ? MSG_DONTWAIT : 0);
        bool wb = (r < 0) && ucp_vm_would_block();
#endif
        ucp_svc_blocking_us = (uint32_t)(ucp_host_mono_us() - t0);
        return (r >= 0) ? (int32_t)r : (wb ? -11 : -5);
    }
    return -38;
}
#endif
