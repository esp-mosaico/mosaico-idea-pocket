// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif
#include "mp_radio_net.h"
#include "mp_assets.h"
#include "mp_json_tiny.h"
#include "mp_netease_parse.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ESP_PLATFORM
#include "decoder/impl/esp_mp3_dec.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mosaico_board.h"

static const char *TAG = "mp_radio";
static StaticSemaphore_t s_mtx_buf;
static SemaphoreHandle_t s_mtx = NULL;
static void r_lock(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutexStatic(&s_mtx_buf);
    xSemaphoreTake(s_mtx, portMAX_DELAY);
}
static void r_unlock(void) { xSemaphoreGive(s_mtx); }
static void r_sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
#else
#include <pthread.h>
#include <time.h>
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static void r_lock(void) { pthread_mutex_lock(&s_mtx); }
static void r_unlock(void) { pthread_mutex_unlock(&s_mtx); }
static void r_sleep_ms(uint32_t ms)
{
    struct timespec ts = {
        .tv_sec = (time_t)(ms / 1000u),
        .tv_nsec = (long)((ms % 1000u) * 1000000u),
    };
    nanosleep(&ts, NULL);
}
#endif

#define RAD_CAT_BUF_CAP    (64u * 1024u)
#define RAD_IN_BUF_CAP     (16u * 1024u)
#define RAD_BYTE_RING_CAP  (128u * 1024u) /* ~8 s @ 128 kbps MP3 decoupled RX ring in PSRAM */
#define RAD_OUT_BUF_CAP    (8u * 1024u)
#define RAD_PCM_RING_SAMP  65536u /* ~4.1 s @ 16 kHz mono in PSRAM */
#define RAD_PCM_PREBUF     16000u /* 1.0 s jitter cushion for real-time 1x live radio streams */
#define RAD_TASK_STACK     16384u
#define RAD_MAX_CANDIDATES 3u     /* primary + up to 2 auto-skip fallbacks on initial dead URL */

typedef struct {
    const char *zh;
    const char *en;
    const char *tag;
} radio_cat_def_t;

static const radio_cat_def_t k_cats[MP_RADIO_CAT_COUNT] = {
    {"本地", "Local",     ""},
    {"华语", "Chinese",   "chinese"},
    {"热门", "Top",       ""},
    {"Lo-Fi","Lo-Fi",     "lofi"},
    {"爵士", "Jazz",      "jazz"},
    {"古典", "Classical", "classical"},
    {"流行", "Pop",       "pop"},
    {"新闻", "News",      "news"},
};

typedef struct {
    const char *zh;
    const char *en;
    const char *query;
} radio_city_def_t;

static const radio_city_def_t k_cities[] = {
    {"北京", "Beijing",   "Beijing"},
    {"上海", "Shanghai",  "Shanghai"},
    {"广州", "Guangzhou", "Guangzhou"},
    {"深圳", "Shenzhen",  "Shenzhen"},
    {"杭州", "Hangzhou",  "Hangzhou"},
    {"成都", "Chengdu",   "Chengdu"},
    {"香港", "Hong Kong", "Hong Kong"},
    {"台北", "Taipei",    "Taipei"},
};

const char *mp_radio_cat_name(uint8_t cat, bool en)
{
    if (cat >= MP_RADIO_CAT_COUNT) cat = 0u;
    return en ? k_cats[cat].en : k_cats[cat].zh;
}

unsigned mp_radio_preset_city_count(void)
{
    return (unsigned)(sizeof(k_cities) / sizeof(k_cities[0]));
}

const char *mp_radio_preset_city(unsigned idx, bool en, const char **out_query)
{
    if (idx >= mp_radio_preset_city_count()) return NULL;
    if (out_query) *out_query = k_cities[idx].query;
    return en ? k_cities[idx].en : k_cities[idx].zh;
}

static bool ci_has_suffix(const char *s, const char *suf)
{
    size_t sl = strlen(s), fl = strlen(suf);
    if (sl < fl) return false;
    for (size_t i = 0u; i < fl; ++i) {
        if (tolower((unsigned char)s[sl - fl + i]) != tolower((unsigned char)suf[i])) return false;
    }
    return true;
}

static bool is_private_ipv4(const char *host)
{
    unsigned a = 0, b = 0, c = 0, d = 0;
    char tail = 0;
    if (sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4) return false;
    if (a > 255u || b > 255u || c > 255u || d > 255u) return true;
    if (a == 0u || a == 10u || a == 127u) return true;
    if (a == 169u && b == 254u) return true;
    if (a == 172u && b >= 16u && b <= 31u) return true;
    if (a == 192u && b == 168u) return true;
    if (a == 100u && b >= 64u && b <= 127u) return true;
    return false;
}

bool mp_radio_url_allowed(const char *url)
{
    if (!url || !url[0]) return false;
    const char *p = NULL;
    if (strncmp(url, "https://", 8) == 0) p = url + 8;
    else if (strncmp(url, "http://", 7) == 0) p = url + 7;
    else return false;
    char host[128];
    size_t n = 0u;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#') {
        if (*p == '[' || *p == ']' || *p == '@' || isspace((unsigned char)*p)) return false;
        if (n + 1u >= sizeof(host)) return false;
        host[n++] = (char)tolower((unsigned char)*p++);
    }
    host[n] = '\0';
    if (n == 0u || strcmp(host, "localhost") == 0 || ci_has_suffix(host, ".local") ||
        ci_has_suffix(host, ".lan") || ci_has_suffix(host, ".internal")) {
        return false;
    }
    if (is_private_ipv4(host)) return false;
    return strchr(host, '.') != NULL;
}

size_t mp_radio_skip_id3v2(const uint8_t *buf, size_t len)
{
    if (!buf || len < 10u) return 0u;
    if (buf[0] != 'I' || buf[1] != 'D' || buf[2] != '3') return 0u;
    if ((buf[6] | buf[7] | buf[8] | buf[9]) & 0x80u) return 0u;
    size_t sz = ((size_t)buf[6] << 21) | ((size_t)buf[7] << 14) |
                ((size_t)buf[8] << 7) | (size_t)buf[9];
    size_t total = 10u + sz;
    return total > (256u * 1024u) ? 0u : total;
}

static bool is_mp3_codec(const char *codec)
{
    if (!codec || !codec[0]) return false;
    return tolower((unsigned char)codec[0]) == 'm' &&
           tolower((unsigned char)codec[1]) == 'p' &&
           codec[2] == '3' && codec[3] == '\0';
}

size_t mp_radio_parse_catalog(const char *json, size_t len,
                              mp_radio_station_t *out, size_t cap)
{
    if (!json || !len || !out || !cap) return 0u;
    size_t count = 0u;
    size_t i = 0u;
    char *obj = mp_asset_alloc_psram(4096u);
    if (!obj) return 0u;
    while (i < len && count < cap) {
        while (i < len && json[i] != '{') ++i;
        if (i >= len) break;
        size_t start = i;
        int depth = 0;
        bool in_str = false;
        while (i < len) {
            char c = json[i++];
            if (c == '"' && !mp_json_quote_escaped(json, json + i - 1u)) in_str = !in_str;
            else if (!in_str) {
                if (c == '{') depth++;
                else if (c == '}' && --depth == 0) break;
            }
        }
        size_t olen = i - start;
        if (depth != 0 || olen < 8u || olen >= 4096u) continue;
        memcpy(obj, json + start, olen);
        obj[olen] = '\0';

        char name[48] = {0}, url[192] = {0}, codec[16] = {0}, city[24] = {0};
        int32_t bitrate = 0, hls = 0;
        (void)mp_json_get_int(obj, "hls", &hls);
        if (hls != 0) continue;
        if (!mp_json_get_str(obj, "codec", codec, sizeof(codec)) || !is_mp3_codec(codec)) continue;
        if (!mp_json_get_str(obj, "name", name, sizeof(name))) continue;
        if (!mp_json_get_str(obj, "url_resolved", url, sizeof(url))) {
            if (!mp_json_get_str(obj, "url", url, sizeof(url))) continue;
        }
        if (!mp_radio_url_allowed(url) || strstr(url, ".m3u8")) continue;
        (void)mp_json_get_str(obj, "state", city, sizeof(city));
        (void)mp_json_get_int(obj, "bitrate", &bitrate);

        /* Trim leading/trailing ASCII whitespace from station name. */
        const char *ns = name;
        while (*ns && isspace((unsigned char)*ns)) ++ns;
        size_t nl = strlen(ns);
        while (nl > 0u && isspace((unsigned char)ns[nl - 1u])) --nl;
        if (nl == 0u) continue;

        mp_radio_station_t *dst = &out[count];
        memset(dst, 0, sizeof(*dst));
        if (nl >= sizeof(dst->name)) nl = sizeof(dst->name) - 1u;
        memcpy(dst->name, ns, nl);
        snprintf(dst->url, sizeof(dst->url), "%s", url);
        snprintf(dst->city, sizeof(dst->city), "%s", city);
        dst->bitrate = (bitrate > 0 && bitrate < 65535) ? (uint16_t)bitrate : 0u;
        count++;
    }
    mp_asset_free(obj);
    return count;
}

static bool ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0u;
        while (i < nl && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nl) return true;
    }
    return false;
}

bool mp_radio_content_type_supported(const char *content_type)
{
    if (!content_type || !content_type[0]) return true;
    if (ci_contains(content_type, "audio/mpeg") ||
        ci_contains(content_type, "audio/mp3") ||
        ci_contains(content_type, "audio/x-mp3") ||
        ci_contains(content_type, "audio/mpeg3") ||
        ci_contains(content_type, "application/octet-stream")) {
        return true;
    }
    if (ci_contains(content_type, "text/") ||
        ci_contains(content_type, "application/json") ||
        ci_contains(content_type, "application/xml") ||
        ci_contains(content_type, "audio/aac") ||
        ci_contains(content_type, "audio/ogg") ||
        ci_contains(content_type, "application/ogg") ||
        ci_contains(content_type, "audio/flac") ||
        ci_contains(content_type, "mpegurl") ||
        ci_contains(content_type, "x-scpls")) {
        return false;
    }
    return true;
}

typedef struct {
    const char *name;
    const char *url;
    const char *city;
    uint16_t bitrate;
} radio_fb_def_t;

static size_t append_fb_list(const radio_fb_def_t *defs, size_t n_defs,
                             mp_radio_station_t *out, size_t cap)
{
    size_t n = n_defs < cap ? n_defs : cap;
    for (size_t i = 0u; i < n; ++i) {
        memset(&out[i], 0, sizeof(out[i]));
        snprintf(out[i].name, sizeof(out[i].name), "%s", defs[i].name);
        snprintf(out[i].url, sizeof(out[i].url), "%s", defs[i].url);
        snprintf(out[i].city, sizeof(out[i].city), "%s", defs[i].city);
        out[i].bitrate = defs[i].bitrate;
    }
    return n;
}

size_t mp_radio_fill_fallback(uint8_t cat, mp_radio_station_t *out, size_t cap)
{
    if (!out || !cap) return 0u;
    static const radio_fb_def_t k_zh[] = {
        {"上海流行音乐",     "http://lhttp.qingting.fm/live/273/64k.mp3",                  "Shanghai", 64},
        {"CRI 环球资讯",     "http://lhttp.qtfm.cn/live/20500172/64k.mp3",                 "Beijing",  64},
        {"A1中文电台",       "http://s2.voscast.com:9530/",                                "Chinese", 128},
        {"清晨音乐台",       "https://lhttp.qingting.fm/live/4915/64k.mp3",                "China",    64},
        {"上海动感101",      "https://lhttp.qingting.fm/live/274/64k.mp3",                 "Shanghai", 64},
        {"Replay News 中文", "https://replaynewszh.ice.infomaniak.ch/replaynewszh-128.mp3","News",    128},
    };
    static const radio_fb_def_t k_chill[] = {
        {"SomaFM Groove Salad", "http://ice1.somafm.com/groovesalad-128-mp3",  "Chill",   128},
        {"SomaFM Lush",         "http://ice1.somafm.com/lush-128-mp3",         "Vocal",   128},
        {"SomaFM Drone Zone",   "http://ice1.somafm.com/dronezone-128-mp3",    "Ambient", 128},
        {"SomaFM Beat Blender", "http://ice1.somafm.com/beatblender-128-mp3",  "Deep",    128},
        {"101 Smooth Jazz",     "http://jking.cdnstream1.com/b22139_128mp3",   "Jazz",    128},
    };
    static const radio_fb_def_t k_jazz[] = {
        {"101 Smooth Jazz",       "http://jking.cdnstream1.com/b22139_128mp3",      "Jazz",  128},
        {"SomaFM Sonic Universe", "http://ice1.somafm.com/sonicuniverse-128-mp3",   "Jazz",  128},
        {"SomaFM Beat Blender",   "http://ice1.somafm.com/beatblender-128-mp3",     "Deep",  128},
        {"SomaFM Groove Salad",   "http://ice1.somafm.com/groovesalad-128-mp3",     "Chill", 128},
    };
    static const radio_fb_def_t k_news[] = {
        {"CRI 环球资讯",     "http://lhttp.qtfm.cn/live/20500172/64k.mp3",                 "Beijing",  64},
        {"Replay News 中文", "https://replaynewszh.ice.infomaniak.ch/replaynewszh-128.mp3","News",    128},
        {"A1中文电台",       "http://s2.voscast.com:9530/",                                "Chinese", 128},
        {"SomaFM Groove Salad", "http://ice1.somafm.com/groovesalad-128-mp3",              "Chill",   128},
    };
    if (cat == MP_RADIO_CAT_LOCAL || cat == MP_RADIO_CAT_CHINESE) {
        return append_fb_list(k_zh, sizeof(k_zh) / sizeof(k_zh[0]), out, cap);
    }
    if (cat == MP_RADIO_CAT_JAZZ) {
        return append_fb_list(k_jazz, sizeof(k_jazz) / sizeof(k_jazz[0]), out, cap);
    }
    if (cat == MP_RADIO_CAT_NEWS) {
        return append_fb_list(k_news, sizeof(k_news) / sizeof(k_news[0]), out, cap);
    }
    return append_fb_list(k_chill, sizeof(k_chill) / sizeof(k_chill[0]), out, cap);
}

size_t mp_radio_build_candidates(const mp_radio_station_t *primary,
                                 const mp_radio_station_t *catalog, size_t cat_count,
                                 mp_radio_station_t *out, size_t max_cand)
{
    if (!primary || !out || !max_cand || !mp_radio_url_allowed(primary->url)) return 0u;
    out[0] = *primary;
    size_t n = 1u;
    if (!catalog || cat_count <= 1u || max_cand <= 1u) return n;

    size_t start_idx = cat_count;
    for (size_t i = 0u; i < cat_count; ++i) {
        if (strcmp(catalog[i].url, primary->url) == 0) {
            start_idx = i;
            break;
        }
    }
    /* Only auto-skip within the active catalog; never jump away from an explicit Favorite. */
    if (start_idx >= cat_count) return n;

    for (size_t step = 1u; step < cat_count && n < max_cand; ++step) {
        const mp_radio_station_t *cand = &catalog[(start_idx + step) % cat_count];
        if (!mp_radio_url_allowed(cand->url)) continue;
        bool dup = false;
        for (size_t j = 0u; j < n; ++j) {
            if (strcmp(out[j].url, cand->url) == 0) { dup = true; break; }
        }
        if (!dup) out[n++] = *cand;
    }
    return n;
}

static mp_audio_t *s_audio = NULL;
static mp_radio_snapshot_t *s_snap = NULL;
static atomic_uint s_stream_gen;
static atomic_bool s_stop_all;
static atomic_bool s_paused;
static atomic_bool s_rad_stream_owned;

static void rad_close_owned_stream_locked(void)
{
    if (atomic_exchange(&s_rad_stream_owned, false) && s_audio) {
        mp_audio_stream_close(s_audio);
    }
}

#ifdef ESP_PLATFORM
static atomic_bool s_cat_busy;
static atomic_uint s_cat_gen;
static atomic_int s_play_active;
static char s_req_url[384];
static char s_req_fallback[384];
static uint8_t s_req_cat;

typedef struct {
    unsigned gen;
    uint8_t cand_count;
    mp_radio_station_t cands[RAD_MAX_CANDIDATES];
} play_job_t;

typedef struct {
    char location[256];
    char content_type[64];
    bool got_location;
} radio_hdr_t;

static esp_err_t radio_hdr_evt(esp_http_client_event_t *evt)
{
    if (!evt || !evt->user_data || evt->event_id != HTTP_EVENT_ON_HEADER ||
        !evt->header_key || !evt->header_value) return ESP_OK;
    radio_hdr_t *rh = (radio_hdr_t *)evt->user_data;
    if (!strcasecmp(evt->header_key, "Location")) {
        snprintf(rh->location, sizeof(rh->location), "%s", evt->header_value);
        rh->got_location = true;
    } else if (!strcasecmp(evt->header_key, "Content-Type")) {
        snprintf(rh->content_type, sizeof(rh->content_type), "%s", evt->header_value);
    }
    return ESP_OK;
}

static void promote_plain_http_first(mp_radio_station_t *list, size_t count)
{
    if (!list || count < 2u || strncmp(list[0].url, "http://", 7u) == 0) return;
    for (size_t i = 1u; i < count; ++i) {
        if (strncmp(list[i].url, "http://", 7u) == 0) {
            mp_radio_station_t best = list[i];
            memmove(&list[1], &list[0], i * sizeof(list[0]));
            list[0] = best;
            return;
        }
    }
}

static void url_encode(const char *src, char *dst, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0u;
    for (const unsigned char *p = (const unsigned char *)(src ? src : ""); *p && o + 1u < cap; ++p) {
        unsigned char c = *p;
        if (isalnum(c) || c == '-' || c == '_' || c == '.') {
            dst[o++] = (char)c;
        } else if (o + 3u < cap) {
            dst[o++] = '%';
            dst[o++] = hex[c >> 4];
            dst[o++] = hex[c & 15u];
        } else break;
    }
    dst[o] = '\0';
}

static size_t fetch_catalog_query(const char *tail, char *buf, mp_radio_station_t *list,
                                  unsigned my_gen, bool *out_ok)
{
    static const char *const k_mirrors[] = {
        "https://de1.api.radio-browser.info",
        "https://fi1.api.radio-browser.info",
        "https://at1.api.radio-browser.info",
    };
    *out_ok = false;
    size_t count = 0u;
    for (size_t m = 0u; m < sizeof(k_mirrors) / sizeof(k_mirrors[0]) &&
                        !atomic_load(&s_stop_all) &&
                        atomic_load(&s_cat_gen) == my_gen; ++m) {
        char url[512];
        snprintf(url, sizeof(url), "%s%s", k_mirrors[m], tail);
        esp_http_client_config_t cfg = {
            .url = url,
            .timeout_ms = 5500,
            .user_agent = "MosaicoPocket/1.3",
            .crt_bundle_attach = esp_crt_bundle_attach,
            .buffer_size = 4096,
            .buffer_size_tx = 512,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) continue;
        (void)esp_http_client_set_header(c, "Accept-Encoding", "identity");
        esp_err_t oerr = esp_http_client_open(c, 0);
        int status = -1;
        size_t got = 0u;
        if (oerr == ESP_OK) {
            (void)esp_http_client_fetch_headers(c);
            status = esp_http_client_get_status_code(c);
            while (status >= 200 && status < 300 && got + 1u < RAD_CAT_BUF_CAP &&
                   !atomic_load(&s_stop_all) && atomic_load(&s_cat_gen) == my_gen) {
                int r = esp_http_client_read(c, buf + got, (int)(RAD_CAT_BUF_CAP - 1u - got));
                if (r <= 0) break;
                got += (size_t)r;
            }
            if (status >= 200 && status < 300 && got >= 2u) {
                buf[got] = '\0';
                count = mp_radio_parse_catalog(buf, got, list, MP_RADIO_MAX_STATIONS);
                *out_ok = true;
            }
        }
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        if (*out_ok) {
            ESP_LOGW(TAG, "catalog ok mirror=%u status=%d bytes=%u count=%u",
                     (unsigned)m, status, (unsigned)got, (unsigned)count);
            break;
        }
        ESP_LOGW(TAG, "catalog fail mirror=%u err=%d status=%d bytes=%u",
                 (unsigned)m, (int)oerr, status, (unsigned)got);
    }
    return count;
}

static void cat_worker(void *arg)
{
    (void)arg;
    char *buf = mp_asset_alloc_psram(RAD_CAT_BUF_CAP);
    mp_radio_station_t *list = mp_asset_alloc_psram(sizeof(mp_radio_station_t) * MP_RADIO_MAX_STATIONS);

    for (;;) {
        char tail[384], fb_tail[384];
        uint8_t cat = 0u;
        unsigned my_gen = 0u;
        r_lock();
        my_gen = atomic_load(&s_cat_gen);
        snprintf(tail, sizeof(tail), "%s", s_req_url);
        snprintf(fb_tail, sizeof(fb_tail), "%s", s_req_fallback);
        cat = s_req_cat;
        r_unlock();

        size_t count = 0u;
        bool fetched = false;
        if (buf && list && !atomic_load(&s_stop_all)) {
            count = fetch_catalog_query(tail, buf, list, my_gen, &fetched);
            if (count == 0u && fb_tail[0] && !atomic_load(&s_stop_all) &&
                atomic_load(&s_cat_gen) == my_gen) {
                bool fb_ok = false;
                count = fetch_catalog_query(fb_tail, buf, list, my_gen, &fb_ok);
                if (fb_ok) fetched = true;
            }
            if (count > 0u) {
                promote_plain_http_first(list, count);
            } else if (!atomic_load(&s_stop_all) && atomic_load(&s_cat_gen) == my_gen) {
                count = mp_radio_fill_fallback(cat, list, MP_RADIO_MAX_STATIONS);
                if (count > 0u) {
                    fetched = true;
                    ESP_LOGW(TAG, "catalog fallback cat=%u count=%u", (unsigned)cat, (unsigned)count);
                }
            }
        }

        r_lock();
        if (atomic_load(&s_cat_gen) != my_gen && !atomic_load(&s_stop_all)) {
            r_unlock();
            continue;
        }
        if (s_snap && s_snap->active_cat == cat) {
            if (fetched) {
                s_snap->count = (uint8_t)count;
                if (count) memcpy(s_snap->stations, list, count * sizeof(mp_radio_station_t));
                s_snap->cat_state = MP_RADIO_CAT_READY;
            } else {
                s_snap->cat_state = MP_RADIO_CAT_ERROR;
            }
        }
        atomic_store(&s_cat_busy, false);
        r_unlock();
        break;
    }
    mp_asset_free(buf);
    mp_asset_free(list);
    vTaskDeleteWithCaps(NULL);
}

static bool write_all_16k(const int16_t *pcm, size_t frames, unsigned gen)
{
    size_t off = 0u;
    while (off < frames && !atomic_load(&s_stop_all) &&
           atomic_load(&s_stream_gen) == gen && atomic_load(&s_rad_stream_owned)) {
        if (atomic_load(&s_paused)) {
            if (atomic_load(&s_rad_stream_owned) && s_audio) mp_audio_stream_set_paused(s_audio, true);
            r_sleep_ms(20);
            continue;
        }
        size_t w = mp_audio_stream_write_resample(s_audio, pcm + off, frames - off, 16000u, 1u);
        if (w == 0u) {
            if (mp_audio_stream_buffered(s_audio) == 0u) return false;
            r_sleep_ms(12);
        } else {
            off += w;
        }
    }
    return off == frames;
}

typedef struct {
    esp_http_client_handle_t client;
    uint8_t *ring;
    uint32_t cap;
    atomic_uint rd;
    atomic_uint wr;
    atomic_uint rx_bytes;
    atomic_int err_code;
    atomic_bool stop;
    atomic_bool eof;
    atomic_bool done;
    atomic_int refs;
    unsigned gen;
} rad_rx_job_t;

static void rad_rx_release(rad_rx_job_t *rx)
{
    if (!rx) return;
    if (atomic_fetch_sub(&rx->refs, 1) == 1) {
        if (rx->client) {
            esp_http_client_close(rx->client);
            esp_http_client_cleanup(rx->client);
        }
        mp_asset_free(rx->ring);
        mp_asset_free(rx);
    }
}

static uint32_t rad_ring_used(const rad_rx_job_t *rx)
{
    uint32_t rd = atomic_load_explicit(&rx->rd, memory_order_acquire);
    uint32_t wr = atomic_load_explicit(&rx->wr, memory_order_acquire);
    return (wr >= rd) ? (wr - rd) : (rx->cap - rd + wr);
}

static size_t rad_ring_pop(rad_rx_job_t *rx, uint8_t *dst, size_t max_bytes)
{
    uint32_t rd = atomic_load_explicit(&rx->rd, memory_order_relaxed);
    uint32_t wr = atomic_load_explicit(&rx->wr, memory_order_acquire);
    uint32_t avail = (wr >= rd) ? (wr - rd) : (rx->cap - rd + wr);
    if (!avail) return 0u;
    size_t take = (avail < max_bytes) ? (size_t)avail : max_bytes;
    uint32_t first = rx->cap - rd;
    if ((size_t)first > take) first = (uint32_t)take;
    memcpy(dst, rx->ring + rd, first);
    rd += first;
    if (rd >= rx->cap) rd = 0u;
    size_t rem = take - (size_t)first;
    if (rem > 0u) {
        memcpy(dst + first, rx->ring, rem);
        rd = (uint32_t)rem;
    }
    atomic_store_explicit(&rx->rd, rd, memory_order_release);
    return take;
}

static void rad_rx_task(void *arg)
{
    rad_rx_job_t *rx = (rad_rx_job_t *)arg;
    unsigned eagain_streak = 0u;
    while (!atomic_load_explicit(&rx->stop, memory_order_acquire) &&
           !atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == rx->gen) {
        uint32_t rd = atomic_load_explicit(&rx->rd, memory_order_acquire);
        uint32_t wr = atomic_load_explicit(&rx->wr, memory_order_relaxed);
        uint32_t used = (wr >= rd) ? (wr - rd) : (rx->cap - rd + wr);
        uint32_t free_sp = (rx->cap - 1u) - used;
        if (free_sp < 2048u) {
            r_sleep_ms(15);
            continue;
        }
        uint32_t contig = rx->cap - wr;
        size_t want = free_sp < contig ? (size_t)free_sp : (size_t)contig;
        /* Pull smaller chunks while prebuffering so 48-64 kbps streams start in ~200 ms. */
        size_t cap_chunk = (used < 2048u) ? 1024u : ((used < 8192u) ? 2048u : 4096u);
        if (want > cap_chunk) want = cap_chunk;
        int r = esp_http_client_read(rx->client, (char *)(rx->ring + wr), (int)want);
        if (r == -ESP_ERR_HTTP_EAGAIN) {
            if (++eagain_streak <= 2u) continue;
            atomic_store_explicit(&rx->err_code, r, memory_order_release);
            break;
        }
        if (r < 0) {
            atomic_store_explicit(&rx->err_code, r, memory_order_release);
            break;
        }
        if (r == 0) {
            if (esp_http_client_is_complete_data_received(rx->client)) break;
            if (++eagain_streak > 8u) break;
            r_sleep_ms(15);
            continue;
        }
        eagain_streak = 0u;
        wr += (uint32_t)r;
        if (wr >= rx->cap) wr -= rx->cap;
        atomic_store_explicit(&rx->wr, wr, memory_order_release);
        atomic_fetch_add_explicit(&rx->rx_bytes, (uint32_t)r, memory_order_relaxed);
    }
    atomic_store_explicit(&rx->eof, true, memory_order_release);
    atomic_store_explicit(&rx->done, true, memory_order_release);
    rad_rx_release(rx);
    vTaskDeleteWithCaps(NULL);
}

static void play_worker(void *arg)
{
    play_job_t *job = (play_job_t *)arg;
    unsigned gen = job->gen;
    mosaico_board_network_realtime_lease_t lease = mosaico_board_network_realtime_lease_acquire();
    uint8_t *in_buf = mp_asset_alloc_psram(RAD_IN_BUF_CAP);
    uint8_t *out_buf = mp_asset_alloc_psram(RAD_OUT_BUF_CAP);
    int16_t *mono_buf = mp_asset_alloc_psram(2048u * sizeof(int16_t));
    void *dec = NULL;
    bool stream_opened = false;
    bool decoded_ever = false;
    unsigned cand_idx = 0u;
    unsigned fail_streak = 0u;
    int64_t t_start_us = esp_timer_get_time();

    if (!job->cand_count || !in_buf || !out_buf || !mono_buf || !s_audio ||
        atomic_load(&s_stream_gen) != gen ||
        esp_mp3_dec_open(NULL, 0, &dec) != ESP_AUDIO_ERR_OK) {
        ESP_LOGW(TAG, "init fail gen=%u url=%.72s", gen,
                 job->cand_count ? job->cands[0].url : "");
        r_lock();
        if (s_snap && atomic_load(&s_stream_gen) == gen) {
            s_snap->play_state = MP_RADIO_ERR;
            snprintf(s_snap->err_msg, sizeof(s_snap->err_msg), "Init failed");
        }
        r_unlock();
        goto cleanup;
    }

    while (!atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == gen) {
        bool has_next_cand = (!decoded_ever && (cand_idx + 1u) < (unsigned)job->cand_count);
        unsigned max_fails = decoded_ever ? 4u : (has_next_cand ? 1u : 2u);
        if (fail_streak >= max_fails) {
            if (has_next_cand) {
                cand_idx++;
                fail_streak = 0u;
                const mp_radio_station_t *nx = &job->cands[cand_idx];
                ESP_LOGW(TAG, "auto-skip dead station %u/%u -> '%s' (%.64s)",
                         cand_idx, (unsigned)(job->cand_count - 1u), nx->name, nx->url);
                r_lock();
                if (s_snap && atomic_load(&s_stream_gen) == gen) {
                    snprintf(s_snap->playing_name, sizeof(s_snap->playing_name), "%s", nx->name);
                    snprintf(s_snap->playing_url, sizeof(s_snap->playing_url), "%s", nx->url);
                    s_snap->playing_bitrate = nx->bitrate;
                    s_snap->err_msg[0] = '\0';
                    s_snap->play_state = MP_RADIO_CONNECTING;
                }
                r_unlock();
                continue;
            }
            break;
        }
        if (fail_streak > 0u) r_sleep_ms(fail_streak * 500u);
        t_start_us = esp_timer_get_time();
        r_lock();
        if (s_snap && atomic_load(&s_stream_gen) == gen) s_snap->play_state = MP_RADIO_CONNECTING;
        r_unlock();

        char cur_url[256];
        snprintf(cur_url, sizeof(cur_url), "%s", job->cands[cand_idx].url);
        esp_http_client_handle_t c = NULL;
        int status = -1;
        esp_err_t open_err = ESP_OK;
        bool opened = false;
        radio_hdr_t rh = {0};
        for (int redir = 0; redir < 5 && !atomic_load(&s_stop_all) &&
                            atomic_load(&s_stream_gen) == gen; ++redir) {
            if (!mp_radio_url_allowed(cur_url)) {
                open_err = ESP_ERR_INVALID_ARG;
                break;
            }
            memset(&rh, 0, sizeof(rh));
            esp_http_client_config_t cfg = {
                .url = cur_url,
                .timeout_ms = has_next_cand ? 4000 : 5500,
                .disable_auto_redirect = true,
                .user_agent = "MosaicoPocket/1.3",
                .crt_bundle_attach = !strncmp(cur_url, "https://", 8u) ? esp_crt_bundle_attach : NULL,
                .event_handler = radio_hdr_evt,
                .user_data = &rh,
                .buffer_size = 8192,
                .buffer_size_tx = 2048,
            };
            c = esp_http_client_init(&cfg);
            if (!c) { open_err = ESP_ERR_NO_MEM; break; }
            (void)esp_http_client_set_header(c, "Icy-MetaData", "0");
            (void)esp_http_client_set_header(c, "Accept-Encoding", "identity");
            (void)esp_http_client_set_header(c, "Connection", "keep-alive");
            open_err = esp_http_client_open(c, 0);
            if (open_err != ESP_OK) {
                esp_http_client_cleanup(c);
                c = NULL;
                break;
            }
            (void)esp_http_client_fetch_headers(c);
            status = esp_http_client_get_status_code(c);
            if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) &&
                rh.got_location && rh.location[0]) {
                esp_http_client_close(c);
                esp_http_client_cleanup(c);
                c = NULL;
                if (!strncmp(rh.location, "http://", 7u) || !strncmp(rh.location, "https://", 8u)) {
                    snprintf(cur_url, sizeof(cur_url), "%s", rh.location);
                    continue;
                }
                if (rh.location[0] == '/') {
                    const char *scheme = strstr(cur_url, "://");
                    if (scheme) {
                        const char *slash = strchr(scheme + 3, '/');
                        size_t base_len = slash ? (size_t)(slash - cur_url) : strlen(cur_url);
                        size_t loc_len = strlen(rh.location);
                        if (base_len + loc_len < sizeof(cur_url)) {
                            memcpy(cur_url + base_len, rh.location, loc_len + 1u);
                            continue;
                        }
                    }
                }
                status = -1;
                break;
            }
            /* Detach stack-local header callback before handing client to rad_rx_task. */
            (void)esp_http_client_set_event_handler(c, NULL);
            (void)esp_http_client_set_user_data(c, NULL);
            opened = true;
            break;
        }
        if (atomic_load(&s_stop_all) || atomic_load(&s_stream_gen) != gen) {
            if (c) {
                esp_http_client_close(c);
                esp_http_client_cleanup(c);
            }
            break;
        }
        if (!opened || !c || status < 200 || status >= 300 ||
            !mp_radio_content_type_supported(rh.content_type)) {
            ESP_LOGW(TAG, "open fail try=%u err=%d status=%d ct=%.32s url=%.72s",
                     fail_streak + 1u, (int)open_err, status, rh.content_type, cur_url);
            if (c) {
                esp_http_client_close(c);
                esp_http_client_cleanup(c);
            }
            fail_streak++;
            continue;
        }

        if (!stream_opened) {
            r_lock();
            if (s_audio && !atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == gen) {
                stream_opened = mp_audio_stream_open(s_audio, RAD_PCM_RING_SAMP, RAD_PCM_PREBUF);
                if (stream_opened) atomic_store(&s_rad_stream_owned, true);
            }
            r_unlock();
            if (!stream_opened) {
                esp_http_client_close(c);
                esp_http_client_cleanup(c);
                break;
            }
        } else {
            mp_audio_stream_flush(s_audio);
        }

        rad_rx_job_t *rx = mp_asset_alloc_psram(sizeof(*rx));
        uint8_t *ring = rx ? mp_asset_alloc_psram(RAD_BYTE_RING_CAP) : NULL;
        if (!rx || !ring) {
            mp_asset_free(ring);
            mp_asset_free(rx);
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
            fail_streak++;
            continue;
        }
        memset(rx, 0, sizeof(*rx));
        rx->client = c;
        rx->ring = ring;
        rx->cap = RAD_BYTE_RING_CAP;
        rx->gen = gen;
        atomic_init(&rx->rd, 0u);
        atomic_init(&rx->wr, 0u);
        atomic_init(&rx->rx_bytes, 0u);
        atomic_init(&rx->err_code, 0);
        atomic_init(&rx->stop, false);
        atomic_init(&rx->eof, false);
        atomic_init(&rx->done, false);
        atomic_init(&rx->refs, 2);
        if (xTaskCreatePinnedToCoreWithCaps(rad_rx_task, "mp_rad_rx", 8192u, rx, 5, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            atomic_store(&rx->refs, 1);
            rad_rx_release(rx);
            fail_streak++;
            continue;
        }

        size_t in_head = 0u, in_tail = 0u, skip_rem = 0u;
        bool checked_id3 = false;
        bool synced_first = false;
        bool logged_play = false;
        unsigned bad_frames = 0u;
        uint32_t decoded_frames = 0u;
        uint32_t played_16k = 0u;
        uint32_t cur_sr = 44100u;
        uint8_t cur_ch = 2u;
        mp_ncm_resampler_t rs = {0};
        (void)esp_mp3_dec_reset(dec);
        r_lock();
        if (s_snap && atomic_load(&s_stream_gen) == gen) s_snap->play_state = MP_RADIO_BUFFERING;
        r_unlock();

        while (!atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == gen &&
               atomic_load(&s_rad_stream_owned)) {
            if (atomic_load(&s_paused)) {
                if (atomic_load(&s_rad_stream_owned) && s_audio) mp_audio_stream_set_paused(s_audio, true);
                r_sleep_ms(25);
                continue;
            }
            if (atomic_load(&s_rad_stream_owned) && s_audio) mp_audio_stream_set_paused(s_audio, false);

            if (in_head == in_tail) {
                in_head = in_tail = 0u;
            } else if (RAD_IN_BUF_CAP - in_tail < 4096u && in_head > 0u) {
                size_t rem = in_tail - in_head;
                memmove(in_buf, in_buf + in_head, rem);
                in_head = 0u;
                in_tail = rem;
            }
            if (in_tail < RAD_IN_BUF_CAP) {
                in_tail += rad_ring_pop(rx, in_buf + in_tail, RAD_IN_BUF_CAP - in_tail);
            }
            size_t in_len = in_tail - in_head;
            if (!checked_id3 && in_len >= 10u) {
                checked_id3 = true;
                skip_rem = mp_radio_skip_id3v2(in_buf + in_head, in_len);
            }
            if (skip_rem > 0u) {
                size_t drop = (skip_rem < in_len) ? skip_rem : in_len;
                in_head += drop;
                skip_rem -= drop;
                if (in_head == in_tail) in_head = in_tail = 0u;
                continue;
            }
            bool rx_eof = atomic_load_explicit(&rx->eof, memory_order_acquire);
            if (in_len < 512u) {
                if (rx_eof && rad_ring_used(rx) == 0u) break;
                r_sleep_ms(10);
                continue;
            }
            /* Live Icecast/Shoutcast streams typically start mid-frame; snap to first sync word. */
            if (!synced_first) {
                size_t sync = mp_ncm_find_mp3_sync(in_buf, in_tail, in_head);
                if (sync > in_head) {
                    in_head = sync;
                    if (in_head == in_tail) {
                        in_head = in_tail = 0u;
                        if (++bad_frames > 64u) break;
                        continue;
                    }
                    in_len = in_tail - in_head;
                    if (in_len < 512u && !rx_eof) { r_sleep_ms(10); continue; }
                }
                synced_first = true;
            }

            esp_audio_dec_in_raw_t raw = { .buffer = in_buf + in_head, .len = (uint32_t)in_len };
            esp_audio_dec_out_frame_t frame = { .buffer = out_buf, .len = RAD_OUT_BUF_CAP };
            esp_audio_dec_info_t info;
            memset(&info, 0, sizeof(info));
            esp_audio_err_t derr = esp_mp3_dec_decode(dec, &raw, &frame, &info);
            if (raw.consumed > in_len) raw.consumed = (uint32_t)in_len;
            if (raw.consumed > 0u) {
                in_head += raw.consumed;
                if (in_head == in_tail) in_head = in_tail = 0u;
            }
            if (derr != ESP_AUDIO_ERR_OK) {
                if (!raw.consumed) {
                    size_t av = in_tail - in_head;
                    if (derr == ESP_AUDIO_ERR_DATA_LACK && !rx_eof && av < RAD_IN_BUF_CAP) {
                        r_sleep_ms(10);
                        continue;
                    }
                    if (av > 0u) {
                        in_head = mp_ncm_find_mp3_sync(in_buf, in_tail, in_head + 1u);
                        if (in_head == in_tail) in_head = in_tail = 0u;
                    }
                }
                if (++bad_frames > 128u) {
                    ESP_LOGW(TAG, "decode abort bad_frames=%u derr=%d url=%.72s",
                             bad_frames, (int)derr, cur_url);
                    break;
                }
                continue;
            }
            if (!frame.decoded_size && !raw.consumed) {
                if (rx_eof && rad_ring_used(rx) == 0u) break;
                r_sleep_ms(10);
                continue;
            }
            bad_frames = 0u;
            if (info.sample_rate) cur_sr = info.sample_rate;
            if (info.channel == 1u || info.channel == 2u) cur_ch = (uint8_t)info.channel;
            if (!frame.decoded_size) continue;

            decoded_ever = true;
            decoded_frames++;
            if (!logged_play) {
                logged_play = true;
                ESP_LOGW(TAG, "stream active sr=%lu ch=%u ct=%.24s startup=%lums url=%.64s",
                         (unsigned long)cur_sr, (unsigned)cur_ch, rh.content_type,
                         (unsigned long)((esp_timer_get_time() - t_start_us) / 1000LL), cur_url);
            }
            const int16_t *samples = (const int16_t *)out_buf;
            size_t total_frames = frame.decoded_size / ((size_t)cur_ch * sizeof(int16_t));
            size_t foff = 0u;
            bool write_ok = true;
            while (foff < total_frames && !atomic_load(&s_stop_all) &&
                   atomic_load(&s_stream_gen) == gen && atomic_load(&s_rad_stream_owned)) {
                size_t consumed = 0u;
                size_t wrote = mp_ncm_resample_16k(&rs, samples + foff * cur_ch, total_frames - foff,
                                                   cur_ch, cur_sr, mono_buf, 2048u, &consumed);
                foff += consumed;
                if (!wrote && !consumed) break;
                if (wrote > 0u) {
                    if (!write_all_16k(mono_buf, wrote, gen)) { write_ok = false; break; }
                    played_16k += (uint32_t)wrote;
                }
            }
            if (!write_ok) break;
            if (played_16k >= 80000u) fail_streak = 0u; /* >=5 s healthy audio resets reconnect cap */

            bool playing = mp_audio_stream_is_playing(s_audio);
            r_lock();
            if (s_snap && atomic_load(&s_stream_gen) == gen && !atomic_load(&s_paused)) {
                s_snap->sample_rate = cur_sr;
                s_snap->channels = cur_ch;
                s_snap->play_state = playing ? MP_RADIO_PLAYING : MP_RADIO_BUFFERING;
            }
            r_unlock();
        }
        uint32_t rxb = atomic_load_explicit(&rx->rx_bytes, memory_order_relaxed);
        int rxe = atomic_load_explicit(&rx->err_code, memory_order_acquire);
        atomic_store_explicit(&rx->stop, true, memory_order_release);
        for (int w = 0; w < 20 && !atomic_load_explicit(&rx->done, memory_order_acquire); ++w) {
            r_sleep_ms(20);
        }
        rad_rx_release(rx);
        if (!atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == gen) {
            ESP_LOGW(TAG, "stream ended frames=%lu rx=%luB err=%d url=%.64s",
                     (unsigned long)decoded_frames, (unsigned long)rxb, rxe, cur_url);
            fail_streak++;
        }
    }

cleanup:
    if (dec) (void)esp_mp3_dec_close(dec);
    if (stream_opened) {
        r_lock();
        if (atomic_load(&s_stream_gen) == gen) rad_close_owned_stream_locked();
        r_unlock();
    }
    mp_asset_free(job);
    mp_asset_free(in_buf);
    mp_asset_free(out_buf);
    mp_asset_free(mono_buf);
    if (lease != MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        (void)mosaico_board_network_realtime_lease_release(lease);
    }
    r_lock();
    if (s_snap && atomic_load(&s_stream_gen) == gen && !atomic_load(&s_stop_all)) {
        if (s_snap->play_state != MP_RADIO_ERR) {
            s_snap->play_state = MP_RADIO_ERR;
            snprintf(s_snap->err_msg, sizeof(s_snap->err_msg), "Disconnected");
        }
    }
    r_unlock();
    atomic_fetch_sub(&s_play_active, 1);
    vTaskDeleteWithCaps(NULL);
}
#endif

void mp_radio_net_init(mp_audio_t *audio)
{
    s_audio = audio;
    atomic_store(&s_stop_all, false);
    atomic_store(&s_paused, false);
    atomic_store(&s_rad_stream_owned, false);
    r_lock();
    if (!s_snap) {
        s_snap = mp_asset_alloc_psram(sizeof(*s_snap));
        if (s_snap) memset(s_snap, 0, sizeof(*s_snap));
    }
    r_unlock();
}

void mp_radio_net_stop(void)
{
    atomic_store(&s_stop_all, true);
    atomic_fetch_add(&s_stream_gen, 1u);
    mp_radio_net_stop_play();
#ifdef ESP_PLATFORM
    for (int i = 0; i < 60 && (atomic_load(&s_cat_busy) || atomic_load(&s_play_active) > 0); ++i) {
        r_sleep_ms(20);
    }
#else
    (void)r_sleep_ms;
#endif
    r_lock();
    mp_radio_snapshot_t *old = s_snap;
    s_snap = NULL;
    r_unlock();
    mp_asset_free(old);
    s_audio = NULL;
}

bool mp_radio_net_fetch(uint8_t cat, const char *city_override, const char *country_code,
                        bool wifi_online, bool hide_location, bool force)
{
    (void)city_override; (void)country_code; (void)force;
    if (cat >= MP_RADIO_CAT_COUNT) cat = MP_RADIO_CAT_CHINESE;
    r_lock();
    if (!s_snap) { r_unlock(); return false; }
    s_snap->active_cat = cat;
    if (!wifi_online) {
        s_snap->cat_state = MP_RADIO_CAT_OFFLINE;
        r_unlock();
        return false;
    }
    if (cat == MP_RADIO_CAT_LOCAL && hide_location && (!city_override || !city_override[0])) {
        cat = MP_RADIO_CAT_CHINESE;
        s_snap->active_cat = cat;
    }
#ifdef ESP_PLATFORM
    if (atomic_load(&s_cat_busy) && !force) { r_unlock(); return false; }
    s_req_cat = cat;
    s_req_fallback[0] = '\0';
    char q[64] = {0};
    if (city_override && city_override[0]) {
        url_encode(city_override, q, sizeof(q));
        snprintf(s_req_url, sizeof(s_req_url),
                 "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true&name=%s", q);
        if (country_code && country_code[0]) {
            char cc[16] = {0};
            url_encode(country_code, cc, sizeof(cc));
            snprintf(s_req_fallback, sizeof(s_req_fallback),
                     "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true&countrycode=%s", cc);
        } else {
            snprintf(s_req_fallback, sizeof(s_req_fallback),
                     "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true&tag=chinese");
        }
    } else if (cat == MP_RADIO_CAT_LOCAL && country_code && country_code[0]) {
        url_encode(country_code, q, sizeof(q));
        snprintf(s_req_url, sizeof(s_req_url),
                 "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true&countrycode=%s", q);
    } else if (k_cats[cat].tag[0]) {
        snprintf(s_req_url, sizeof(s_req_url),
                 "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true&tag=%s",
                 k_cats[cat].tag);
    } else {
        snprintf(s_req_url, sizeof(s_req_url),
                 "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true");
    }
    atomic_fetch_add(&s_cat_gen, 1u);
    s_snap->cat_state = MP_RADIO_CAT_LOADING;
    s_snap->count = 0u;
    bool need_spawn = !atomic_exchange(&s_cat_busy, true);
    r_unlock();
    if (need_spawn) {
        if (xTaskCreatePinnedToCoreWithCaps(cat_worker, "mp_rad_cat", 8192u, NULL, 3, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            atomic_store(&s_cat_busy, false);
            return false;
        }
    }
    return true;
#else
    if (getenv("MP_NET_OFFLINE_TEST")) {
        s_snap->cat_state = MP_RADIO_CAT_OFFLINE;
        r_unlock();
        return false;
    }
    s_snap->cat_state = MP_RADIO_CAT_READY;
    r_unlock();
    return true;
#endif
}

bool mp_radio_net_play(const mp_radio_station_t *st, bool wifi_online)
{
    if (!st || !wifi_online || !mp_radio_url_allowed(st->url)) return false;
    unsigned gen = atomic_fetch_add(&s_stream_gen, 1u) + 1u;
    atomic_store(&s_paused, false);
#ifdef ESP_PLATFORM
    play_job_t *job = mp_asset_alloc_psram(sizeof(*job));
    if (!job) return false;
    memset(job, 0, sizeof(*job));
    job->gen = gen;
#endif
    r_lock();
    if (s_snap) {
        snprintf(s_snap->playing_name, sizeof(s_snap->playing_name), "%s", st->name);
        snprintf(s_snap->playing_url, sizeof(s_snap->playing_url), "%s", st->url);
        s_snap->playing_bitrate = st->bitrate;
        s_snap->err_msg[0] = '\0';
        s_snap->play_state = MP_RADIO_CONNECTING;
#ifdef ESP_PLATFORM
        job->cand_count = (uint8_t)mp_radio_build_candidates(
            st, s_snap->stations, s_snap->count, job->cands, RAD_MAX_CANDIDATES);
#endif
    }
#ifdef ESP_PLATFORM
    else {
        job->cand_count = (uint8_t)mp_radio_build_candidates(
            st, NULL, 0u, job->cands, RAD_MAX_CANDIDATES);
    }
#endif
    r_unlock();
#ifdef ESP_PLATFORM
    atomic_fetch_add(&s_play_active, 1);
    if (xTaskCreatePinnedToCoreWithCaps(play_worker, "mp_rad_play", RAD_TASK_STACK,
                                        job, 5, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_fetch_sub(&s_play_active, 1);
        mp_asset_free(job);
        ESP_LOGW(TAG, "Failed to start radio worker");
        return false;
    }
#else
    (void)gen;
    if (getenv("MP_NET_OFFLINE_TEST")) return false;
    r_lock();
    if (s_snap) s_snap->play_state = MP_RADIO_PLAYING;
    r_unlock();
#endif
    return true;
}

void mp_radio_net_pause(bool pause)
{
    atomic_store(&s_paused, pause);
    r_lock();
    if (atomic_load(&s_rad_stream_owned) && s_audio) mp_audio_stream_set_paused(s_audio, pause);
    if (s_snap) {
        if (pause && (s_snap->play_state == MP_RADIO_PLAYING || s_snap->play_state == MP_RADIO_BUFFERING)) {
            s_snap->play_state = MP_RADIO_PAUSED;
        } else if (!pause && s_snap->play_state == MP_RADIO_PAUSED) {
            s_snap->play_state = MP_RADIO_BUFFERING;
        }
    }
    r_unlock();
}

void mp_radio_net_stop_play(void)
{
    atomic_fetch_add(&s_stream_gen, 1u);
    atomic_store(&s_paused, false);
    r_lock();
    rad_close_owned_stream_locked();
    if (s_snap) {
        s_snap->play_state = MP_RADIO_STOPPED;
        s_snap->playing_name[0] = '\0';
        s_snap->playing_url[0] = '\0';
        s_snap->err_msg[0] = '\0';
    }
    r_unlock();
}

void mp_radio_net_snapshot(mp_radio_snapshot_t *out)
{
    if (!out) return;
    r_lock();
    if (s_snap) *out = *s_snap;
    else memset(out, 0, sizeof(*out));
    r_unlock();
    if (s_audio && out->play_state == MP_RADIO_PLAYING) {
        out->vu_level = mp_audio_stream_level(s_audio);
    } else {
        out->vu_level = 0u;
    }
}
