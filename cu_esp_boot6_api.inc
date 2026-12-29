/*
 * Bootloader 6 internet access: the ROM list from GET /api/roms, "live.bin"
 * and ROM downloads. Included by cu_esp_boot6.inc in builds with libcurl.
 *
 * The first part is the firmware's own code (un_boot6.inc, uzenet-main
 * 918cb70f), so the console sees the same entries, in the same order, with the
 * same 8.3 names. The second part does with libcurl what the firmware does
 * with lwIP and mbedTLS: the list and live.bin load in the background without
 * stalling the console, and a ROM is one stream which resumes where it broke.
 */

/* An ESP8266 keeps 48 list entries with 26-character titles (__XTENSA__ sizes
 * in un_boot6_host.h); this build's arrays are larger. */
#define CU_B6_API_MAX_ONLINE 48u
#define CU_B6_API_TITLE      26u

static uint16_t un_boot6_api_ids[BL6_MAX_ONLINE];
static uint8_t un_boot6_api_count;

static bool cu_b6_strncaseeq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0u; i < n; ++i) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return false;
        if (x == '\0') return true;
    }
    return true;
}

/* ---- Firmware code ------------------------------------------------------ */

static unsigned char un_b6_83_char(unsigned char c)
{
    if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32u);
    return ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') ? c : 0u;
}

static bool un_boot6_is_valid_83_uze(const char *src, char out[13])
{
    const char *dot = strchr(src, '.');
    if (!dot || dot == src) return false;
    size_t slen = (size_t)(dot - src);
    if (slen == 0u || slen > 8u || strchr(dot + 1, '.') != NULL) return false;
    if (!cu_b6_strncaseeq(dot + 1, "UZE", 3u) || dot[4] != '\0') return false;
    for (size_t i = 0u; i < slen; ++i) {
        unsigned char c = un_b6_83_char((unsigned char)src[i]);
        if (!c) return false;
        out[i] = (char)c;
    }
    memcpy(out + slen, ".UZE", 5u);
    return true;
}

static void un_boot6_make_83_uze(const char *file_name, const char *room_id, uint16_t api_id,
                                 const UnBoot6OnlineEntry *existing, uint8_t count, char out[13])
{
    if (!un_boot6_is_valid_83_uze(file_name, out)) {
        size_t n = 0u;
        for (size_t i = 0u; room_id[i] != '\0' && n < 8u; ++i) {
            unsigned char c = un_b6_83_char((unsigned char)room_id[i]);
            if (c) out[n++] = (char)c;
        }
        if (n == 0u) {
            n = (size_t)snprintf(out, 9u, "ROM%u", (unsigned)api_id);
        }
        memcpy(out + n, ".UZE", 5u);
    }
    /* Ensure unique 8.3 name across catalog entries */
    for (uint8_t i = 0u; i < count; ++i) {
        if (strcmp(existing[i].filename, out) == 0) {
            size_t n = (size_t)snprintf(out, 9u, "R%u", (unsigned)api_id);
            memcpy(out + n, ".UZE", 5u);
            break;
        }
    }
}

typedef struct {
    uint8_t depth;
    uint8_t arr_depth;
    uint8_t in_roms;
    uint8_t in_str;
    uint8_t esc;
    uint8_t str_mode;      /* 0=key, 1=val, 2=skip */
    uint8_t expect_val;
    uint8_t key_id;
    uint8_t num_active;
    uint8_t str_len;
    char    str_buf[44];
    uint32_t num_val;
    /* Current ROM object accumulator */
    uint16_t id;
    uint32_t build;
    uint32_t file_size;
    uint32_t rom_crc;
    uint8_t  published;
    uint8_t  is_official;
    uint8_t  cat;          /* 0=games, 1=apps, 2=emulators */
    char     room_id[9];
    char     title[41];
    char     file_name[24];
} un_boot6_api_json_t;

static void un_boot6_jp_reset_obj(un_boot6_api_json_t *p)
{
    p->id = 0u;
    p->build = 0u;
    p->file_size = 0u;
    p->rom_crc = 0u;
    p->published = 1u;
    p->is_official = 0u;
    p->cat = 0u;
    p->room_id[0] = '\0';
    p->title[0] = '\0';
    p->file_name[0] = '\0';
}

static void un_boot6_jp_commit_obj(un_boot6_api_json_t *p, UnBoot6OnlineEntry *arr, uint8_t cap, uint8_t *io_cnt)
{
    if (!p->published || p->id == 0u || p->file_size == 0u || !p->room_id[0] || cap == 0u) {
        return;
    }
    uint8_t slot = 0xFFu;
    if (*io_cnt < cap) {
        slot = (*io_cnt)++;
    } else if (p->is_official) {
        /* Guarantee all official ROMs fit by displacing the last experimental slot */
        for (int k = (int)cap - 1; k >= 0; --k) {
            if ((arr[k].meta & BL6_RUCAT_META_EXP) != 0u) {
                slot = (uint8_t)k;
                break;
            }
        }
    } else if (p->file_size <= 61952u) {
        /* Prefer standalone flashable experimental ROMs over multi-MB data ROMs */
        for (int k = (int)cap - 1; k >= 0; --k) {
            if ((arr[k].meta & BL6_RUCAT_META_EXP) != 0u && arr[k].size > 61952u) {
                slot = (uint8_t)k;
                break;
            }
        }
    }
    if (slot >= cap) return;

    char fn83[13];
    un_boot6_make_83_uze(p->file_name, p->room_id, p->id, arr, *io_cnt, fn83);
    UnBoot6OnlineEntry *oe = &arr[slot];
    memset(oe, 0, sizeof(*oe));
    size_t idl = strlen(p->room_id);
    if (idl >= sizeof(oe->id)) idl = sizeof(oe->id) - 1u;
    memcpy(oe->id, p->room_id, idl);
    oe->build = p->build;
    oe->crc32 = p->rom_crc; /* .UZE header CRC32 (@0x14E) when BL6_RUCAT_META_HDR_CRC is set */
    oe->size = p->file_size;
#ifndef __XTENSA__
    oe->flags = 0u;
#endif
    oe->meta = (uint8_t)(BL6_RUCAT_META_VALID |
                         (p->rom_crc != 0u ? BL6_RUCAT_META_HDR_CRC : 0u) |
                         (p->is_official ? 0u : BL6_RUCAT_META_EXP) |
                         ((p->cat & BL6_RUCAT_META_CAT_MSK) << BL6_RUCAT_META_CAT_SH));
    size_t fnl = strlen(fn83);
    if (fnl >= sizeof(oe->filename)) fnl = sizeof(oe->filename) - 1u;
    memcpy(oe->filename, fn83, fnl);
    size_t ttl = strlen(p->title);
    if (ttl > CU_B6_API_TITLE) ttl = CU_B6_API_TITLE;
    memcpy(oe->title, p->title, ttl);
#ifndef __XTENSA__
    oe->source = BL6_NET_SRC_RUCAT3;
#endif
    oe->local_idx = 0xFFu;
    un_boot6_api_ids[slot] = p->id;
}

static void un_boot6_jp_finish_scalar(un_boot6_api_json_t *p)
{
    if (!p->num_active) return;
    p->num_active = 0u;
    if (p->depth == 2u && p->in_roms) {
        if (p->key_id == 1u) p->id = (uint16_t)p->num_val;
        else if (p->key_id == 3u) p->build = p->num_val;
        else if (p->key_id == 6u) p->file_size = p->num_val;
    }
}

static void un_boot6_jp_feed(un_boot6_api_json_t *p, const uint8_t *buf, size_t n,
                             UnBoot6OnlineEntry *arr, uint8_t cap, uint8_t *io_cnt)
{
    for (size_t i = 0u; i < n; ++i) {
        char c = (char)buf[i];
        if (p->in_str) {
            if (p->esc) {
                p->esc = 0u;
                if (p->str_mode != 2u && p->str_len + 1u < sizeof(p->str_buf)) {
                    p->str_buf[p->str_len++] = (c == 'n' || c == 'r' || c == 't') ? ' ' : c;
                }
                continue;
            }
            if (c == '\\') {
                p->esc = 1u;
                continue;
            }
            if (c == '"') {
                p->in_str = 0u;
                p->str_buf[p->str_len] = '\0';
                if (p->str_mode == 0u) {
                    static const char *const k_keys[10] = {
                        "id", "room_rom_id", "build", "title", "file_name",
                        "file_size", "channel", "category", "published", "rom_crc"
                    };
                    p->key_id = 0u;
                    if (p->depth == 1u) {
                        if (strcmp(p->str_buf, "roms") == 0) p->key_id = 99u;
                    } else if (p->depth == 2u && p->in_roms) {
                        for (uint8_t k = 0u; k < 10u; ++k) {
                            if (strcmp(p->str_buf, k_keys[k]) == 0) {
                                p->key_id = (uint8_t)(k + 1u);
                                break;
                            }
                        }
                    }
                } else if (p->str_mode == 1u && p->depth == 2u && p->in_roms) {
                    if (p->key_id == 2u) {
                        strncpy(p->room_id, p->str_buf, sizeof(p->room_id) - 1u);
                        p->room_id[sizeof(p->room_id) - 1u] = '\0';
                    } else if (p->key_id == 4u) {
                        strncpy(p->title, p->str_buf, sizeof(p->title) - 1u);
                        p->title[sizeof(p->title) - 1u] = '\0';
                    } else if (p->key_id == 5u) {
                        strncpy(p->file_name, p->str_buf, sizeof(p->file_name) - 1u);
                        p->file_name[sizeof(p->file_name) - 1u] = '\0';
                    } else if (p->key_id == 7u) {
                        p->is_official = (strcmp(p->str_buf, "official") == 0) ? 1u : 0u;
                    } else if (p->key_id == 8u) {
                        if (strcmp(p->str_buf, "apps") == 0) p->cat = 1u;
                        else if (strcmp(p->str_buf, "emulators") == 0) p->cat = 2u;
                        else p->cat = 0u;
                    } else if (p->key_id == 10u) {
                        uint32_t v = 0u;
                        uint8_t digs = 0u;
                        for (const char *s = p->str_buf; *s; ++s) {
                            uint8_t nib;
                            if (*s >= '0' && *s <= '9') nib = (uint8_t)(*s - '0');
                            else if (*s >= 'A' && *s <= 'F') nib = (uint8_t)(*s - 'A' + 10);
                            else if (*s >= 'a' && *s <= 'f') nib = (uint8_t)(*s - 'a' + 10);
                            else { digs = 0u; break; }
                            v = (v << 4) | nib;
                            digs++;
                        }
                        if (digs >= 1u && digs <= 8u) {
                            p->rom_crc = v;
                        }
                    }
                }
                continue;
            }
            if (p->str_mode != 2u && p->str_len + 1u < sizeof(p->str_buf)) {
                p->str_buf[p->str_len++] = c;
            }
            continue;
        }

        if (c >= '0' && c <= '9') {
            if (p->expect_val && p->depth == 2u && p->in_roms &&
                (p->key_id == 1u || p->key_id == 3u || p->key_id == 6u)) {
                if (!p->num_active) { p->num_active = 1u; p->num_val = 0u; }
                p->num_val = p->num_val * 10u + (uint32_t)(c - '0');
            }
            continue;
        }
        if (p->num_active) {
            un_boot6_jp_finish_scalar(p);
        }
        if (c == 'f' && p->expect_val && p->depth == 2u && p->in_roms && p->key_id == 9u) {
            p->published = 0u;
            continue;
        }
        if (c == '"') {
            p->in_str = 1u;
            p->esc = 0u;
            p->str_len = 0u;
            if (!p->expect_val && (p->depth == 1u || (p->depth == 2u && p->in_roms))) {
                p->str_mode = 0u;
            } else if (p->expect_val && p->depth == 2u && p->in_roms &&
                       (p->key_id == 2u || p->key_id == 4u || p->key_id == 5u ||
                        p->key_id == 7u || p->key_id == 8u || p->key_id == 10u)) {
                p->str_mode = 1u;
            } else {
                p->str_mode = 2u; /* Stream-discard long description / release_notes */
            }
            continue;
        }
        if (c == '{') {
            p->depth++;
            p->expect_val = 0u;
            if (p->depth == 2u && p->in_roms) {
                un_boot6_jp_reset_obj(p);
            }
        } else if (c == '}') {
            if (p->depth == 2u && p->in_roms) {
                un_boot6_jp_commit_obj(p, arr, cap, io_cnt);
            }
            if (p->depth > 0u) p->depth--;
            p->expect_val = 0u;
            p->key_id = 0u;
        } else if (c == '[') {
            p->arr_depth++;
            if (p->depth == 1u && p->key_id == 99u && p->arr_depth == 1u) {
                p->in_roms = 1u;
            }
            p->expect_val = 0u;
        } else if (c == ']') {
            if (p->in_roms && p->arr_depth == 1u) {
                p->in_roms = 0u;
            }
            if (p->arr_depth > 0u) p->arr_depth--;
            p->expect_val = 0u;
        } else if (c == ':') {
            p->expect_val = 1u;
        } else if (c == ',') {
            p->expect_val = 0u;
            p->key_id = 0u;
        }
    }
}

static void un_boot6_api_pack_rucat3(const UnBoot6OnlineEntry *oe, uint8_t rec[BL6_RUCAT3_RECORD_LEN])
{
    memset(rec, 0, BL6_RUCAT3_RECORD_LEN);
    strncpy((char *)rec, oe->id, 8u);
    memcpy(rec + 8u, &oe->build, 4u);
    memcpy(rec + 12u, &oe->crc32, 4u);
    memcpy(rec + 16u, &oe->size, 4u);
#ifndef __XTENSA__
    rec[20] = oe->flags;
#endif
    rec[21] = oe->meta;
    strncpy((char *)rec + 22u, oe->filename, 12u);
    {
        size_t tl = strlen(oe->title);
        if (tl > 28u) tl = 28u;
        memcpy(rec + 35u, oe->title, tl);
    }
}

static uint16_t un_boot6_api_find_id(const char *filename)
{
    if (!boot6_ctx || !boot6_ctx->online || un_boot6_api_count == 0u || !filename) {
        return 0u;
    }
    uint8_t lim = boot6_ctx->online_count;
    if (lim > un_boot6_api_count) lim = un_boot6_api_count;
    for (uint8_t i = 0u; i < lim; ++i) {
        if (strcmp(boot6_ctx->online[i].filename, filename) == 0) {
            return un_boot6_api_ids[i];
        }
    }
    return 0u;
}

/* ---- Transport ---------------------------------------------------------- */

enum { CU_B6_CAT_IDLE = 0, CU_B6_CAT_BUSY = 1 };
enum { CU_B6_LIVE_IDLE = 0, CU_B6_LIVE_WAIT_CAT = 1, CU_B6_LIVE_BUSY = 2, CU_B6_LIVE_DONE = 3 };

static CURLM *b6_multi;
static uint8_t b6_tls_step; /* /s "ts": 1 connecting, 6 response received */

static struct {
    CURL    *e;
    uint8_t  stage;
    uint8_t  cnt;
    uint8_t  cap;
    uint8_t  legacy;     /* CUZEBOX_BL6_UPDATER_URL points at a plain file server */
    uint32_t read;
    uint32_t prog_mark;
    uint32_t last_rx;
    un_boot6_api_json_t jp;
} b6_cat;

static struct {
    CURL    *e;
    uint8_t  stage;
    uint16_t len;
    uint8_t  body[BL6_RULIV1_HEADER_LEN + BL6_MAX_LIVE * BL6_RULIV1_RECORD_LEN];
} b6_live;

static struct {
    CURL    *e;
    bool     hdr_done;
    bool     paused;
    bool     done;
    bool     open;
    char     path[24];
    uint32_t pos;        /* file offset of the next byte handed out */
    uint32_t end;        /* file size, 0xFFFFFFFF when unknown */
    uint32_t last_rx;
    size_t   rd, wr;
    uint8_t  buf[65536];
} b6_dl;

/* The update base: firmware Kconfig UN_BOOT6_UPDATER_URL, or this override.
 * An empty override turns Bootloader 6 internet access off. */
static const char *cu_boot6_updater_url(void)
{
    const char *base = getenv("CUZEBOX_BL6_UPDATER_URL");
    return base ? base : CU_BOOT6_UPDATER_URL_DEFAULT;
}

static bool cu_b6_url_overridden(void)
{
    const char *base = getenv("CUZEBOX_BL6_UPDATER_URL");
    return base && base[0];
}

/* The firmware takes only the host of its update base and always speaks HTTPS
 * to it. An override keeps its scheme and port, for a local test server. */
static bool cu_b6_api_url(char *out, size_t cap, const char *path)
{
    const char *base = cu_boot6_updater_url();
    const char *host = strstr(base, "://");
    if (!host) return false;
    host += 3;
    size_t hl = strcspn(host, "/");
    if (hl == 0u) return false;
    int n = cu_b6_url_overridden()
                ? snprintf(out, cap, "%.*s%s", (int)((host - base) + (ptrdiff_t)hl), base, path)
                : snprintf(out, cap, "https://%.*s%s", (int)hl, host, path);
    return n > 0 && (size_t)n < cap;
}

static bool cu_b6_file_url(char *out, size_t cap, const char *path)
{
    const char *base = cu_boot6_updater_url();
    size_t bl = strlen(base);
    if (bl == 0u) return false;
    int n = snprintf(out, cap, "%s%s%s", base, (base[bl - 1u] == '/') ? "" : "/", path);
    return n > 0 && (size_t)n < cap;
}

static bool cu_b6_has_ip(void)
{
    return (cu_esp_get_state()->state & ESP_AP_CONNECTED) != 0;
}

static uint32_t cu_b6_now(void) { return (uint32_t)SDL_GetTicks(); }

static void cu_b6_set_status(const char *s)
{
    if (!boot6_ctx) return;
    strncpy(boot6_ctx->status_msg, s, sizeof(boot6_ctx->status_msg) - 1u);
    boot6_ctx->status_msg[sizeof(boot6_ctx->status_msg) - 1u] = '\0';
}

/* un_boot6_dl_err: the status line and /log both get the reason. */
static void cu_b6_dl_err(const char *tag, int code)
{
    char m[40];
    unsigned long heap = (unsigned long)ucp_heap_free_now();
    snprintf(m, sizeof(m), "DL %s %X H=%lu L=%lu", tag, (unsigned)(code < 0 ? -code : code), heap, heap);
    cu_boot6_log_append(m);
    cu_b6_set_status(m);
}

static CURL *cu_b6_start(const char *url, long connect_s, curl_write_callback wr, curl_write_callback hd)
{
    if (!b6_multi) b6_multi = curl_multi_init();
    CURL *e = b6_multi ? curl_easy_init() : NULL;
    if (!e) return NULL;
    curl_easy_setopt(e, CURLOPT_URL, url);
    curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(e, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(e, CURLOPT_FORBID_REUSE, 1L);
    curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT, connect_s);
    curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, wr);
    if (hd) curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, hd);
    return e;
}

static bool cu_b6_add(CURL *e)
{
    if (curl_multi_add_handle(b6_multi, e) == CURLM_OK) return true;
    curl_easy_cleanup(e);
    return false;
}

static void cu_b6_drop(CURL **e)
{
    if (!*e) return;
    (void)curl_multi_remove_handle(b6_multi, *e);
    curl_easy_cleanup(*e);
    *e = NULL;
}

/* Moves every transfer on without waiting. TRUE once "e" has finished. */
static bool cu_b6_run(CURL *e, CURLcode *res)
{
    int running = 0, left = 0;
    bool fin = false;
    CURLMsg *m;
    (void)curl_multi_perform(b6_multi, &running);
    while ((m = curl_multi_info_read(b6_multi, &left)) != NULL) {
        if (m->msg != CURLMSG_DONE) continue;
        curl_easy_setopt(m->easy_handle, CURLOPT_PRIVATE, (char *)(uintptr_t)(1u + (unsigned)m->data.result));
    }
    char *p = NULL;
    if (e && curl_easy_getinfo(e, CURLINFO_PRIVATE, &p) == CURLE_OK && p) {
        fin = true;
        if (res) *res = (CURLcode)((unsigned)(uintptr_t)p - 1u);
    }
    return fin;
}

static long cu_b6_http_status(CURL *e)
{
    long st = 0;
    (void)curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &st);
    return st;
}

/* ---- live.bin (un_boot6_live_pump) ---- */

static void cu_b6_live_abort(bool pause_for_cat)
{
    cu_b6_drop(&b6_live.e);
    b6_live.len = 0u;
    b6_live.stage = (pause_for_cat && b6_live.stage != CU_B6_LIVE_IDLE && b6_live.stage != CU_B6_LIVE_DONE)
                        ? CU_B6_LIVE_WAIT_CAT : CU_B6_LIVE_IDLE;
}

static size_t cu_b6_live_write(char *p, size_t sz, size_t n, void *u)
{
    (void)u;
    size_t t = sz * n, room = sizeof(b6_live.body) - b6_live.len;
    if (room > t) room = t;
    memcpy(b6_live.body + b6_live.len, p, room);
    b6_live.len = (uint16_t)(b6_live.len + room);
    return t;
}

static int cu_b6_live_pump(uint32_t offset, uint8_t *dst, size_t len, uint32_t *out_total)
{
    if (offset > 0u) {
        if (b6_live.stage == CU_B6_LIVE_DONE && offset < b6_live.len) {
            size_t cp = (size_t)(b6_live.len - offset);
            if (cp > len) cp = len;
            memcpy(dst, b6_live.body + offset, cp);
            if (offset + cp >= b6_live.len) cu_b6_live_abort(false);
            return (int)cp;
        }
        cu_b6_live_abort(false);
        return -1;
    }
    if (b6_live.stage == CU_B6_LIVE_IDLE) {
        if (!cu_b6_has_ip()) return -1;
        b6_live.stage = CU_B6_LIVE_WAIT_CAT;
    }
    if (b6_live.stage == CU_B6_LIVE_WAIT_CAT) {
        char url[512];
        if (b6_cat.stage != CU_B6_CAT_IDLE) return 0;
        b6_live.len = 0u;
        if (cu_b6_file_url(url, sizeof(url), "live.bin")) {
            b6_live.e = cu_b6_start(url, 4L, cu_b6_live_write, NULL);
        }
        if (b6_live.e) {
            curl_easy_setopt(b6_live.e, CURLOPT_LOW_SPEED_LIMIT, 1L);
            curl_easy_setopt(b6_live.e, CURLOPT_LOW_SPEED_TIME, 4L);
            if (!cu_b6_add(b6_live.e)) b6_live.e = NULL;
        }
        if (!b6_live.e) { b6_live.stage = CU_B6_LIVE_IDLE; return -1; }
        b6_live.stage = CU_B6_LIVE_BUSY;
        return 0;
    }
    if (b6_live.stage == CU_B6_LIVE_BUSY) {
        if (!cu_b6_run(b6_live.e, NULL)) return 0;
        bool ok = cu_b6_http_status(b6_live.e) == 200 && b6_live.len >= BL6_RULIV1_HEADER_LEN;
        cu_b6_drop(&b6_live.e);
        if (!ok) { cu_b6_live_abort(false); return -1; }
        b6_live.stage = CU_B6_LIVE_DONE;
        return 0;
    }
    if (len < BL6_RULIV1_HEADER_LEN) { cu_b6_live_abort(false); return -1; }
    if (out_total) *out_total = b6_live.len;
    memcpy(dst, b6_live.body, BL6_RULIV1_HEADER_LEN);
    if (b6_live.len <= BL6_RULIV1_HEADER_LEN) cu_b6_live_abort(false);
    return (int)BL6_RULIV1_HEADER_LEN;
}

/* ---- The ROM list (un_boot6_cat_start / un_boot6_cat_pump) ---- */

static void cu_b6_cat_abort(void)
{
    cu_b6_drop(&b6_cat.e);
    b6_cat.stage = CU_B6_CAT_IDLE;
}

static size_t cu_b6_cat_write(char *p, size_t sz, size_t n, void *u)
{
    (void)u;
    size_t t = sz * n;
    b6_cat.last_rx = cu_b6_now();
    if (cu_b6_http_status(b6_cat.e) == 200 && boot6_ctx) {
        b6_cat.read += (uint32_t)t;
        b6_tls_step = 6u;
        un_boot6_jp_feed(&b6_cat.jp, (const uint8_t *)p, t, boot6_ctx->online, b6_cat.cap, &b6_cat.cnt);
    }
    return t;
}

/* UN_B6_CAT_*: 0 idle, 1 connecting, 3 streaming. */
static unsigned cu_b6_cat_stage_num(void)
{
    return (b6_cat.stage == CU_B6_CAT_IDLE) ? 0u : (b6_cat.read ? 3u : 1u);
}

static void cu_b6_dl_close(void);

static int cu_b6_cat_start(void)
{
    char url[512];
    if (!boot6_ctx || boot6_ctx->max_online == 0u) return -1;
    if (!cu_b6_has_ip()) {
        cu_b6_set_status("WIFI NOT CONNECTED");
        return -1;
    }
    if (!cu_b6_api_url(url, sizeof(url), "/api/roms")) return -1;
    cu_b6_dl_close();
    cu_b6_cat_abort();
    cu_b6_live_abort(true);
    un_boot6_api_count = 0u;
    memset(&b6_cat, 0, sizeof(b6_cat));
    b6_cat.cap = (boot6_ctx->max_online > CU_B6_API_MAX_ONLINE) ? CU_B6_API_MAX_ONLINE : boot6_ctx->max_online;
    b6_cat.e = cu_b6_start(url, 12L, cu_b6_cat_write, NULL);
    if (b6_cat.e && !cu_b6_add(b6_cat.e)) b6_cat.e = NULL;
    if (!b6_cat.e) return -1;
    b6_cat.last_rx = cu_b6_now();
    b6_cat.stage = CU_B6_CAT_BUSY;
    b6_tls_step = 1u;
    cu_b6_set_status("CONNECTING UZENET.US...");
    return 0;
}

/* A failed list. Only an override server may still have the older catalog.rum. */
static int cu_b6_cat_fail(const char *msg)
{
    cu_b6_cat_abort();
    if (cu_b6_url_overridden()) {
        b6_cat.legacy = 1u;
        return 0;
    }
    cu_boot6_log_append(msg);
    cu_b6_set_status(msg);
    return -1;
}

static int cu_b6_cat_pump(uint8_t *dst, size_t len, uint32_t *out_total)
{
    char m[40];
    CURLcode res = CURLE_OK;
    bool fin = cu_b6_run(b6_cat.e, &res);
    long st = cu_b6_http_status(b6_cat.e);
    unsigned long heap = (unsigned long)ucp_heap_free_now();

    if (st != 0 && st != 200) {
        snprintf(m, sizeof(m), "API %d E=2 H=%lu L=%lu", (int)st, heap, heap);
        return cu_b6_cat_fail(m);
    }
    if (!fin) {
        if (st == 200 && (uint32_t)(cu_b6_now() - b6_cat.last_rx) >= 10000u) {
            snprintf(m, sizeof(m), "API %d E=9 H=%lu L=%lu", (int)st, heap, heap);
            return cu_b6_cat_fail(m);
        }
        if (b6_cat.read > 0u && (b6_cat.read - b6_cat.prog_mark >= 24576u || b6_cat.prog_mark == 0u)) {
            b6_cat.prog_mark = b6_cat.read;
            snprintf(m, sizeof(m), "SYNCING... %u ROMS (%luK)", (unsigned)b6_cat.cnt,
                     (unsigned long)(b6_cat.read / 1024u));
            cu_b6_set_status(m);
        }
        return 0;
    }
    if (st == 0) {
        snprintf(m, sizeof(m), "TLS E=1 H=%lu", heap);
        return cu_b6_cat_fail(m);
    }
    if (res != CURLE_OK || b6_cat.cnt == 0u) {
        snprintf(m, sizeof(m), "API %d E=2 H=%lu L=%lu", (int)st, heap, heap);
        return cu_b6_cat_fail(m);
    }
    cu_b6_cat_abort();
    un_boot6_api_count = b6_cat.cnt;
    snprintf(m, sizeof(m), "CAT OK %u %luB", (unsigned)un_boot6_api_count, (unsigned long)b6_cat.read);
    cu_boot6_log_append(m);
    if (out_total) {
        *out_total = (uint32_t)BL6_RUCAT3_HEADER_LEN + (uint32_t)un_boot6_api_count * (uint32_t)BL6_RUCAT3_RECORD_LEN;
    }
    if (len < BL6_RUCAT3_HEADER_LEN) return -1;
    memcpy(dst, BL6_RUCAT3_MAGIC, 8u);
    dst[8] = un_boot6_api_count;
    dst[9] = 0u;
    return (int)BL6_RUCAT3_HEADER_LEN;
}

/* ---- ROM downloads (un_boot6_esp_http_open_at / un_boot6_esp_http_range) ---- */

static void cu_b6_dl_close(void)
{
    cu_b6_drop(&b6_dl.e);
    b6_dl.open = b6_dl.hdr_done = b6_dl.paused = b6_dl.done = false;
    b6_dl.path[0] = '\0';
    b6_dl.rd = b6_dl.wr = 0u;
    b6_dl.pos = b6_dl.end = 0u;
}

static size_t cu_b6_dl_write(char *p, size_t sz, size_t n, void *u)
{
    (void)u;
    size_t t = sz * n;
    if (b6_dl.rd != 0u) {
        memmove(b6_dl.buf, b6_dl.buf + b6_dl.rd, b6_dl.wr - b6_dl.rd);
        b6_dl.wr -= b6_dl.rd;
        b6_dl.rd = 0u;
    }
    if (t > sizeof(b6_dl.buf) - b6_dl.wr) {
        b6_dl.paused = true; /* as a full TCP window: the server waits */
        return CURL_WRITEFUNC_PAUSE;
    }
    memcpy(b6_dl.buf + b6_dl.wr, p, t);
    b6_dl.wr += t;
    b6_dl.last_rx = cu_b6_now();
    return t;
}

static size_t cu_b6_dl_header(char *p, size_t sz, size_t n, void *u)
{
    (void)u;
    size_t t = sz * n;
    if (t <= 2u && p[0] <= '\r' && cu_b6_http_status(b6_dl.e) >= 200) b6_dl.hdr_done = true;
    b6_dl.last_rx = cu_b6_now();
    return t;
}

/* Copies up to len bytes; waits for some until "limit" ms pass without any.
 * 0 at the end of the stream, -1 on an error or a stall. */
static int cu_b6_dl_read(uint8_t *dst, size_t len, uint32_t limit)
{
    b6_dl.last_rx = cu_b6_now();
    for (;;) {
        size_t have = b6_dl.wr - b6_dl.rd;
        if (have > 0u) {
            if (have > len) have = len;
            memcpy(dst, b6_dl.buf + b6_dl.rd, have);
            b6_dl.rd += have;
            return (int)have;
        }
        if (b6_dl.paused) {
            b6_dl.paused = false;
            (void)curl_easy_pause(b6_dl.e, CURLPAUSE_CONT);
        }
        if (b6_dl.wr != b6_dl.rd) continue;
        CURLcode res = CURLE_OK;
        if (cu_b6_run(b6_dl.e, &res) && b6_dl.wr == b6_dl.rd && !b6_dl.paused) {
            return (res == CURLE_OK) ? 0 : -1;
        }
        if (b6_dl.wr != b6_dl.rd || b6_dl.paused) continue;
        if ((uint32_t)(cu_b6_now() - b6_dl.last_rx) >= limit) return -1;
        (void)curl_multi_wait(b6_multi, NULL, 0u, 10, NULL);
    }
}

static bool cu_b6_dl_open_at(const char *path, uint32_t offset, uint32_t *out_total)
{
    char url[512], rng[24];
    uint16_t api_id = un_boot6_api_find_id(path);
    if (!cu_b6_has_ip()) return false;
    if (api_id > 0u) {
        char p[40];
        snprintf(p, sizeof(p), "/api/roms/%u/download", (unsigned)api_id);
        if (!cu_b6_api_url(url, sizeof(url), p)) return false;
        cu_b6_cat_abort();
        cu_b6_live_abort(true);
    } else if (!cu_b6_file_url(url, sizeof(url), path)) {
        return false;
    }
    const long connect_s = (api_id > 0u) ? 10L : 5L;
    long st = 0;
    for (unsigned tries = (api_id > 0u) ? 2u : 1u; tries > 0u && st == 0; --tries) {
        cu_b6_dl_close();
        b6_dl.e = cu_b6_start(url, connect_s, cu_b6_dl_write, cu_b6_dl_header);
        if (!b6_dl.e) return false;
        if (offset > 0u) {
            snprintf(rng, sizeof(rng), "%lu-", (unsigned long)offset);
            curl_easy_setopt(b6_dl.e, CURLOPT_RANGE, rng);
        }
        if (!cu_b6_add(b6_dl.e)) { b6_dl.e = NULL; return false; }
        uint32_t t0 = cu_b6_now(), lim = (uint32_t)connect_s * 1000u + ((api_id > 0u) ? 12000u : 5000u);
        while (!b6_dl.hdr_done && !cu_b6_run(b6_dl.e, NULL) && (uint32_t)(cu_b6_now() - t0) < lim) {
            (void)curl_multi_wait(b6_multi, NULL, 0u, 10, NULL);
        }
        st = b6_dl.hdr_done ? cu_b6_http_status(b6_dl.e) : 0;
    }
    bool ok = (api_id > 0u) ? (st == 200 || (offset > 0u && st == 206))
                            : ((offset == 0u && (st == 200 || st == 206)) || (offset > 0u && st == 206));
    if (!ok) {
        if (api_id > 0u) cu_b6_dl_err(st ? "HTTP" : "TLS", st ? (int)st : 1);
        cu_b6_dl_close();
        return false;
    }
    curl_off_t cl = -1;
    (void)curl_easy_getinfo(b6_dl.e, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl);
    /* A server without Range support sends the file from the start: skip to
     * the offset. A 206 starts there. */
    bool full_200 = (api_id > 0u && st != 206);
    uint32_t pos = full_200 ? 0u : offset;
    while (pos < offset) {
        uint8_t skip[512];
        size_t want = (offset - pos > sizeof(skip)) ? sizeof(skip) : (size_t)(offset - pos);
        int r = cu_b6_dl_read(skip, want, 12000u);
        if (r <= 0) { cu_b6_dl_close(); return false; }
        pos += (uint32_t)r;
    }
    b6_dl.pos = offset;
    b6_dl.end = (cl > 0) ? (full_200 ? (uint32_t)cl : offset + (uint32_t)cl) : 0xFFFFFFFFu;
    if (out_total && b6_dl.end != 0xFFFFFFFFu) *out_total = b6_dl.end;
    snprintf(b6_dl.path, sizeof(b6_dl.path), "%s", path);
    b6_dl.open = true;
    return true;
}

static int cu_boot6_io_http_get_range(void *ctx, const char *path, uint32_t offset,
                                      uint8_t *dst, size_t len, uint32_t *out_total)
{
    (void)ctx;
    if (!path || !dst || len == 0u || !cu_boot6_updater_url()[0]) return -1;
    if (strcmp(path, "live.bin") == 0) return cu_b6_live_pump(offset, dst, len, out_total);
    if (strcmp(path, "catalog.rum") == 0) {
        if (offset == 0u) {
            /* Keep cold boot instant: the list loads only once the UI is up. */
            if (!boot6_ctx || boot6_ctx->phase != BL6_PHASE_UI) return -1;
            if (!b6_cat.legacy) {
                return (b6_cat.stage != CU_B6_CAT_IDLE) ? cu_b6_cat_pump(dst, len, out_total) : cu_b6_cat_start();
            }
            b6_cat.legacy = 0u; /* a refresh asks for /api/roms again */
        } else if (un_boot6_api_count > 0u && boot6_ctx) {
            if (offset < BL6_RUCAT3_HEADER_LEN || ((offset - BL6_RUCAT3_HEADER_LEN) % BL6_RUCAT3_RECORD_LEN) != 0u) {
                return -1;
            }
            uint32_t start = (offset - BL6_RUCAT3_HEADER_LEN) / BL6_RUCAT3_RECORD_LEN;
            size_t out_n = 0u;
            while (out_n + BL6_RUCAT3_RECORD_LEN <= len && start < (uint32_t)un_boot6_api_count) {
                un_boot6_api_pack_rucat3(&boot6_ctx->online[start], dst + out_n);
                out_n += BL6_RUCAT3_RECORD_LEN;
                start++;
            }
            return (out_n > 0u) ? (int)out_n : -1;
        }
    }

    size_t have = 0u;
    int last_r = 0;
    for (unsigned attempt = 0u; attempt < 3u; ++attempt) {
        uint32_t cur = offset + (uint32_t)have;
        if (!(b6_dl.open && strcmp(b6_dl.path, path) == 0 && b6_dl.pos == cur)) {
            if (attempt > 0u) SDL_Delay(300);
            if (!cu_b6_dl_open_at(path, cur, out_total)) continue;
        } else if (out_total && b6_dl.end != 0xFFFFFFFFu) {
            *out_total = b6_dl.end;
        }
        last_r = 0;
        while (have < len && b6_dl.pos < b6_dl.end) {
            size_t want = len - have;
            if (b6_dl.end != 0xFFFFFFFFu && want > (size_t)(b6_dl.end - b6_dl.pos)) want = (size_t)(b6_dl.end - b6_dl.pos);
            int r = cu_b6_dl_read(dst + have, want, 12000u);
            if (r <= 0) { last_r = r; break; }
            have += (size_t)r;
            b6_dl.pos += (uint32_t)r;
        }
        if (have == len || (have > 0u && (b6_dl.pos >= b6_dl.end || (b6_dl.end == 0xFFFFFFFFu && last_r == 0)))) {
            if (b6_dl.end != 0xFFFFFFFFu && b6_dl.pos >= b6_dl.end) cu_b6_dl_close();
            return (int)have;
        }
        cu_b6_dl_close();
    }
    cu_b6_dl_err("RX", last_r ? last_r : 1);
    return -1;
}

static void cu_boot6_http_shutdown(void)
{
    cu_b6_dl_close();
    cu_b6_cat_abort();
    cu_b6_live_abort(false);
    b6_cat.legacy = 0u;
    un_boot6_api_count = 0u;
    if (b6_multi) {
        (void)curl_multi_cleanup(b6_multi);
        b6_multi = NULL;
    }
}
