// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif
#include "mp_radio_net.h"
#include "mp_assets.h"
#include "mp_json_tiny.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "decoder/impl/esp_mp3_dec.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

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

#define RAD_CAT_BUF_CAP    (48u * 1024u)
#define RAD_IN_BUF_CAP     (8u * 1024u)
#define RAD_OUT_BUF_CAP    (8u * 1024u)
#define RAD_PCM_RING_SAMP  32768u /* ~2.05 s @ 16 kHz mono */
#define RAD_PCM_PREBUF     6400u  /* ~400 ms */
#define RAD_TASK_STACK     16384u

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
    char *obj = mp_asset_alloc_psram(2048u);
    if (!obj) return 0u;
    while (i < len && count < cap) {
        while (i < len && json[i] != '{') ++i;
        if (i >= len) break;
        size_t start = i;
        int depth = 0;
        bool in_str = false;
        while (i < len) {
            char c = json[i++];
            if (c == '"' && (i < 2u || json[i - 2u] != '\\')) in_str = !in_str;
            else if (!in_str) {
                if (c == '{') depth++;
                else if (c == '}' && --depth == 0) break;
            }
        }
        size_t olen = i - start;
        if (depth != 0 || olen < 8u || olen >= 2048u) continue;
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

static mp_audio_t *s_audio = NULL;
static mp_radio_snapshot_t *s_snap = NULL;
static atomic_uint s_stream_gen;
static atomic_bool s_stop_all;
static atomic_bool s_paused;

#ifdef ESP_PLATFORM
static atomic_bool s_cat_busy;
static atomic_int s_play_active;
static char s_req_url[384];
static uint8_t s_req_cat;

typedef struct {
    unsigned gen;
    char url[192];
} play_job_t;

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

static void cat_worker(void *arg)
{
    (void)arg;
    static const char *const k_mirrors[] = {
        "https://de1.api.radio-browser.info",
        "https://fi1.api.radio-browser.info",
        "https://at1.api.radio-browser.info",
    };
    char tail[384];
    uint8_t cat = 0u;
    r_lock();
    snprintf(tail, sizeof(tail), "%s", s_req_url);
    cat = s_req_cat;
    r_unlock();

    char *buf = mp_asset_alloc_psram(RAD_CAT_BUF_CAP);
    mp_radio_station_t *list = mp_asset_alloc_psram(sizeof(mp_radio_station_t) * MP_RADIO_MAX_STATIONS);
    size_t count = 0u;
    bool fetched = false;

    if (buf && list) {
        for (size_t m = 0u; m < 3u && !atomic_load(&s_stop_all); ++m) {
            char url[512];
            snprintf(url, sizeof(url), "%s%s", k_mirrors[m], tail);
            esp_http_client_config_t cfg = {
                .url = url,
                .timeout_ms = 4500,
                .user_agent = "MosaicoPocket/1.2",
                .crt_bundle_attach = esp_crt_bundle_attach,
                .buffer_size = 2048,
                .buffer_size_tx = 512,
            };
            esp_http_client_handle_t c = esp_http_client_init(&cfg);
            if (!c) continue;
            if (esp_http_client_open(c, 0) == ESP_OK) {
                (void)esp_http_client_fetch_headers(c);
                int status = esp_http_client_get_status_code(c);
                size_t got = 0u;
                while (status >= 200 && status < 300 && got + 1u < RAD_CAT_BUF_CAP &&
                       !atomic_load(&s_stop_all)) {
                    int r = esp_http_client_read(c, buf + got, (int)(RAD_CAT_BUF_CAP - 1u - got));
                    if (r <= 0) break;
                    got += (size_t)r;
                }
                if (status >= 200 && status < 300 && got > 2u) {
                    buf[got] = '\0';
                    count = mp_radio_parse_catalog(buf, got, list, MP_RADIO_MAX_STATIONS);
                    fetched = true;
                }
            }
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
            if (fetched) break;
        }
    }

    r_lock();
    if (s_snap && s_snap->active_cat == cat) {
        if (fetched) {
            s_snap->count = (uint8_t)count;
            if (count) memcpy(s_snap->stations, list, count * sizeof(mp_radio_station_t));
            s_snap->cat_state = MP_RADIO_CAT_READY;
        } else {
            s_snap->cat_state = MP_RADIO_CAT_ERROR;
        }
    }
    r_unlock();
    mp_asset_free(buf);
    mp_asset_free(list);
    atomic_store(&s_cat_busy, false);
    vTaskDeleteWithCaps(NULL);
}

static bool write_all_pcm(const int16_t *pcm, size_t frames, uint32_t rate, uint8_t ch, unsigned gen)
{
    size_t off = 0u;
    while (off < frames && !atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == gen) {
        if (atomic_load(&s_paused)) { r_sleep_ms(20); continue; }
        size_t w = mp_audio_stream_write_resample(s_audio, pcm + off * ch, frames - off, rate, ch);
        if (w == 0u) r_sleep_ms(12);
        else off += w;
    }
    return off == frames;
}

static void play_worker(void *arg)
{
    play_job_t *job = (play_job_t *)arg;
    unsigned gen = job->gen;
    char url[192];
    snprintf(url, sizeof(url), "%s", job->url);
    mp_asset_free(job);

    uint8_t *in_buf = mp_asset_alloc_psram(RAD_IN_BUF_CAP);
    uint8_t *out_buf = mp_asset_alloc_psram(RAD_OUT_BUF_CAP);
    void *dec = NULL;
    if (!in_buf || !out_buf || !s_audio || atomic_load(&s_stream_gen) != gen ||
        !mp_audio_stream_open(s_audio, RAD_PCM_RING_SAMP, RAD_PCM_PREBUF) ||
        esp_mp3_dec_open(NULL, 0, &dec) != ESP_AUDIO_ERR_OK) {
        r_lock();
        if (s_snap && atomic_load(&s_stream_gen) == gen) {
            s_snap->play_state = MP_RADIO_ERR;
            snprintf(s_snap->err_msg, sizeof(s_snap->err_msg), "Init failed");
        }
        r_unlock();
        goto cleanup;
    }

    for (int attempt = 0; attempt < 3 && !atomic_load(&s_stop_all) &&
                          atomic_load(&s_stream_gen) == gen; ++attempt) {
        if (attempt > 0) r_sleep_ms((uint32_t)attempt * 800u);
        r_lock();
        if (s_snap && atomic_load(&s_stream_gen) == gen) s_snap->play_state = MP_RADIO_CONNECTING;
        r_unlock();

        esp_http_client_config_t cfg = {
            .url = url,
            .timeout_ms = 6000,
            .max_redirection_count = 3,
            .user_agent = "MosaicoPocket/1.2",
            .crt_bundle_attach = esp_crt_bundle_attach,
            .buffer_size = 4096,
            .buffer_size_tx = 512,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) continue;
        (void)esp_http_client_set_header(c, "Icy-MetaData", "0");
        int status = -1;
        bool opened = false;
        for (int redir = 0; redir < 4; ++redir) {
            if (esp_http_client_open(c, 0) != ESP_OK) break;
            (void)esp_http_client_fetch_headers(c);
            status = esp_http_client_get_status_code(c);
            if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                esp_http_client_close(c);
                char next_url[256] = {0};
                if (esp_http_client_set_redirection(c) != ESP_OK ||
                    esp_http_client_get_url(c, next_url, (int)sizeof(next_url)) != ESP_OK ||
                    !mp_radio_url_allowed(next_url)) {
                    status = -1;
                    break;
                }
                continue;
            }
            opened = true;
            break;
        }
        if (!opened || status < 200 || status >= 300) {
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
            continue;
        }

        size_t fill = 0u, skip_rem = 0u;
        bool checked_id3 = false;
        uint32_t cur_sr = 44100u;
        uint8_t cur_ch = 2u;
        (void)esp_mp3_dec_reset(dec);
        mp_audio_stream_flush(s_audio);
        r_lock();
        if (s_snap && atomic_load(&s_stream_gen) == gen) s_snap->play_state = MP_RADIO_BUFFERING;
        r_unlock();

        while (!atomic_load(&s_stop_all) && atomic_load(&s_stream_gen) == gen) {
            if (atomic_load(&s_paused)) { r_sleep_ms(25); continue; }
            if (fill < RAD_IN_BUF_CAP / 2u) {
                int r = esp_http_client_read(c, (char *)(in_buf + fill), (int)(RAD_IN_BUF_CAP - fill));
                if (r < 0) break;
                if (r == 0) {
                    if (esp_http_client_is_complete_data_received(c)) break;
                    r_sleep_ms(10);
                    continue;
                }
                fill += (size_t)r;
            }
            if (!checked_id3 && fill >= 10u) {
                checked_id3 = true;
                skip_rem = mp_radio_skip_id3v2(in_buf, fill);
            }
            if (skip_rem > 0u) {
                size_t drop = (skip_rem < fill) ? skip_rem : fill;
                memmove(in_buf, in_buf + drop, fill - drop);
                fill -= drop;
                skip_rem -= drop;
                continue;
            }
            if (fill < 512u) continue;
            esp_audio_dec_in_raw_t raw = { .buffer = in_buf, .len = (uint32_t)fill };
            esp_audio_dec_out_frame_t frame = { .buffer = out_buf, .len = RAD_OUT_BUF_CAP };
            esp_audio_dec_info_t info;
            memset(&info, 0, sizeof(info));
            esp_audio_err_t derr = esp_mp3_dec_decode(dec, &raw, &frame, &info);
            if (raw.consumed > 0u && raw.consumed <= fill) {
                memmove(in_buf, in_buf + raw.consumed, fill - raw.consumed);
                fill -= raw.consumed;
            } else if (derr != ESP_AUDIO_ERR_OK || (frame.decoded_size == 0u && fill == RAD_IN_BUF_CAP)) {
                /* Resync past one byte on corrupt/unaligned stream segment. */
                memmove(in_buf, in_buf + 1, --fill);
                continue;
            }
            if (derr == ESP_AUDIO_ERR_OK && frame.decoded_size > 0u) {
                if (info.sample_rate) cur_sr = info.sample_rate;
                if (info.channel) cur_ch = info.channel;
                uint32_t sr = cur_sr;
                uint8_t ch = cur_ch;
                size_t frames = frame.decoded_size / ((size_t)ch * sizeof(int16_t));
                if (!write_all_pcm((const int16_t *)out_buf, frames, sr, ch, gen)) break;
                bool playing = mp_audio_stream_is_playing(s_audio);
                r_lock();
                if (s_snap && atomic_load(&s_stream_gen) == gen && !atomic_load(&s_paused)) {
                    s_snap->sample_rate = sr;
                    s_snap->channels = ch;
                    s_snap->play_state = playing ? MP_RADIO_PLAYING : MP_RADIO_BUFFERING;
                }
                r_unlock();
            }
        }
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }

cleanup:
    if (dec) (void)esp_mp3_dec_close(dec);
    if (s_audio && atomic_load(&s_stream_gen) == gen) mp_audio_stream_close(s_audio);
    mp_asset_free(in_buf);
    mp_asset_free(out_buf);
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
    char q[64] = {0};
    if (city_override && city_override[0]) {
        url_encode(city_override, q, sizeof(q));
        snprintf(s_req_url, sizeof(s_req_url),
                 "/json/stations/search?limit=24&codec=MP3&hidebroken=true&order=clickcount&reverse=true&name=%s", q);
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
    s_snap->cat_state = MP_RADIO_CAT_LOADING;
    s_snap->count = 0u;
    r_unlock();
    if (!atomic_exchange(&s_cat_busy, true)) {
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
    r_lock();
    if (s_snap) {
        snprintf(s_snap->playing_name, sizeof(s_snap->playing_name), "%s", st->name);
        snprintf(s_snap->playing_url, sizeof(s_snap->playing_url), "%s", st->url);
        s_snap->playing_bitrate = st->bitrate;
        s_snap->err_msg[0] = '\0';
        s_snap->play_state = MP_RADIO_CONNECTING;
    }
    r_unlock();
#ifdef ESP_PLATFORM
    play_job_t *job = mp_asset_alloc_psram(sizeof(*job));
    if (!job) return false;
    job->gen = gen;
    snprintf(job->url, sizeof(job->url), "%s", st->url);
    atomic_fetch_add(&s_play_active, 1);
    if (xTaskCreatePinnedToCoreWithCaps(play_worker, "mp_rad_play", RAD_TASK_STACK,
                                        job, 4, NULL, 0,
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
    if (s_audio) mp_audio_stream_set_paused(s_audio, pause);
    r_lock();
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
    if (s_audio) mp_audio_stream_close(s_audio);
    r_lock();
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
