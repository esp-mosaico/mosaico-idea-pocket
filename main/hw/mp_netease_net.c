// SPDX-License-Identifier: Apache-2.0
#include "mp_netease_net.h"
#include "mp_assets.h"
#include "mp_json_tiny.h"
#include "mp_netease_crypto.h"
#include "mp_radio_net.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ESP_PLATFORM
#include "decoder/impl/esp_mp3_dec.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "miniz.h"
#include "mosaico_board.h"
#include "nvs.h"
#endif

#define NCM_NVS_NS         "mp_ncm"
#define NCM_U_CAP          768u
#define NCM_CSRF_CAP       128u
#define NCM_POST_BUF       6144u
#define NCM_API_BUF        (256u * 1024u)
#define NCM_LRC_BUF        (24u * 1024u)
#define NCM_COVER_JPG_CAP  (64u * 1024u)
#define NCM_COVER_MAX_PIX  ((size_t)MP_NCM_COVER_MAX_DIM * MP_NCM_COVER_MAX_DIM)
#define NCM_MP3_IN_BUF     (16u * 1024u)
#define NCM_BYTE_RING_CAP  (256u * 1024u) /* ~16.4 s @ 128 kbps MP3 decoupled RX ring in PSRAM */
#define NCM_PCM_OUT_BUF    (8u * 1024u)
#define NCM_PCM_RING_SAMP  65536u /* ~4.1 s @ 16 kHz mono in PSRAM */
#define NCM_PCM_PREBUF     6400u  /* 400 ms snappy start & recovery */
#define NCM_LINK_TTL_MS    300000u
#define NCM_QR_POLL_MS     2500u
#define NCM_MAX_REDIRECTS  4
#define NCM_MAX_RECONNECTS 6u
#define NCM_MAX_SKIPS      4u
#define NCM_WEB_UA         "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36"
#define NCM_EAPI_UA        "NeteaseMusic/3.1.17.204416 (Mac OS X)"
#define NCM_REF            "https://music.163.com/"

typedef enum {
    CMD_NONE = 0,
    CMD_PLAY_TRACK,
    CMD_PLAY_FM,
    CMD_PLAY_QUERY,
    CMD_NEXT,
    CMD_PREV,
    CMD_STOP_PLAY,
    CMD_LOGOUT,
} ncm_cmd_t;

typedef struct {
    mp_ncm_snapshot_t st;
    mp_ncm_playlist_t playlists[MP_NCM_MAX_PLAYLISTS];
    uint8_t playlist_count;
    mp_ncm_track_t tracks[MP_NCM_MAX_TRACKS];
    uint8_t track_count;
    char device_id[48];
    char music_u[NCM_U_CAP];
    char csrf[NCM_CSRF_CAP];
    uint64_t uid;
    char qr_key[96];
    uint8_t qr_tier;
    int8_t qr_req; /* 1=start, -1=stop */
    bool qr_active;
    bool paused;
    bool like_req;
    bool browse_pl_req;
    bool browse_tr_req;
    int browse_tr_idx;
    uint32_t browse_tr_epoch;
    uint64_t current_track_id;
    ncm_cmd_t cmd;
    int cmd_arg;
    char cmd_query[64];
    uint32_t cmd_seq;
    mp_ncm_lyrics_t lrc;
    mp_ncm_lrc_entry_t *lrc_entries;
    char *lrc_pool;
    uint16_t *cover_px;
    int cover_w;
    int cover_h;
} ncm_ctx_t;

static mp_audio_t *s_audio = NULL;
static ncm_ctx_t *s_ctx = NULL;
static atomic_bool s_started;
static atomic_bool s_online;
static atomic_bool s_ncm_stream_owned;
static atomic_uint s_cmd_seq;
static atomic_uint s_qr_epoch;
static atomic_uint s_browse_epoch;

#ifdef ESP_PLATFORM
static const char *TAG = "mp_ncm";
static SemaphoreHandle_t s_mtx = NULL;
static atomic_bool s_worker_running;
static atomic_bool s_browse_running;

static void ncm_lock(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
    if (s_mtx) xSemaphoreTake(s_mtx, portMAX_DELAY);
}
static void ncm_unlock(void) { if (s_mtx) xSemaphoreGive(s_mtx); }
static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000LL); }
#else
static void ncm_lock(void) {}
static void ncm_unlock(void) {}
#endif

static void wipe_mem(void *p, size_t n)
{
    if (!p) return;
    volatile uint8_t *v = (volatile uint8_t *)p;
    for (size_t i = 0u; i < n; ++i) v[i] = 0u;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || !cap) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

/* Only close the shared PCM stream if NetEase actually owns it; prevents async
 * CMD_STOP_PLAY / CMD_LOGOUT from tearing down a stream just opened by Radio. */
static void ncm_close_owned_stream_locked(void)
{
    if (atomic_exchange(&s_ncm_stream_owned, false) && s_audio) {
        mp_audio_stream_close(s_audio);
    }
}

static void fill_default_charts_locked(ncm_ctx_t *c)
{
    unsigned n = mp_ncm_chart_count();
    if (n > MP_NCM_MAX_PLAYLISTS) n = MP_NCM_MAX_PLAYLISTS;
    for (unsigned i = 0u; i < n; ++i) mp_ncm_chart_get(i, &c->playlists[i]);
    c->playlist_count = (uint8_t)n;
    c->st.playlist_count = (uint8_t)n;
}

#ifdef ESP_PLATFORM
static uint32_t gzip_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static size_t ncm_gunzip(const uint8_t *src, size_t n, uint8_t *dst, size_t cap)
{
    if (!src || !dst || n < 19u || n > UINT32_MAX || cap < 2u ||
        src[0] != 31u || src[1] != 139u || src[2] != 8u || (src[3] & 0xe0u)) {
        return 0u;
    }
    size_t pos = 10u, end = n - 8u;
    const uint32_t size = gzip_le32(src + end + 4u);
    if (!size || size >= cap) return 0u;
    if (src[3] & 4u) {
        if (end - pos < 2u) return 0u;
        size_t extra = src[pos] | ((size_t)src[pos + 1u] << 8);
        pos += 2u;
        if (extra > end - pos) return 0u;
        pos += extra;
    }
    for (unsigned flag = 8u; flag <= 16u; flag <<= 1) {
        if (!(src[3] & flag)) continue;
        const uint8_t *z = memchr(src + pos, 0, end - pos);
        if (!z) return 0u;
        pos = (size_t)(z - src) + 1u;
    }
    if (src[3] & 2u) {
        if (end - pos < 2u ||
            (esp_rom_crc32_le(0, src, pos) & 0xffffu) != (src[pos] | ((unsigned)src[pos + 1u] << 8))) {
            return 0u;
        }
        pos += 2u;
    }
    if (pos >= end) return 0u;
    tinfl_decompressor *st = mp_asset_alloc_psram(sizeof(*st));
    if (!st) return 0u;
    memset(st, 0, sizeof(*st));
    tinfl_init(st);
    size_t in = end - pos, out = size;
    const tinfl_status rc = tinfl_decompress(st, src + pos, &in, dst, dst, &out,
                                             TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    mp_asset_free(st);
    if (rc != TINFL_STATUS_DONE || in != end - pos || out != size) return 0u;
    if (esp_rom_crc32_le(0, dst, size) != gzip_le32(src + end)) return 0u;
    dst[size] = '\0';
    return size;
}

static void init_device_id(char out[48])
{
    uint8_t mac[6] = {0};
    (void)esp_read_mac(mac, ESP_MAC_WIFI_STA);
    /* Match bt-speaker 34-char uppercase hex deviceId accepted by NetEase QR flow. */
    snprintf(out, 48, "%02X%02X%02X%02X%02X%02X53314D4F534149434F3330",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void nvs_load_locked(ncm_ctx_t *c)
{
    nvs_handle_t h;
    if (nvs_open(NCM_NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t ulen = sizeof(c->music_u);
    if (nvs_get_str(h, "music_u", c->music_u, &ulen) == ESP_OK && c->music_u[0]) {
        c->st.logged_in = true;
    }
    size_t clen = sizeof(c->csrf);
    if (nvs_get_str(h, "csrf", c->csrf, &clen) != ESP_OK) c->csrf[0] = '\0';
    size_t nlen = sizeof(c->st.nickname);
    if (nvs_get_str(h, "nick", c->st.nickname, &nlen) != ESP_OK) c->st.nickname[0] = '\0';
    uint64_t uid = 0u;
    if (nvs_get_u64(h, "uid", &uid) == ESP_OK) c->uid = uid;
    nvs_close(h);
}

static bool nvs_save_session(const char *music_u, const char *csrf, const char *nick, uint64_t uid)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NCM_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return false;
    }
    bool ok = true;
    if (music_u && *music_u) {
        ok = nvs_set_str(h, "music_u", music_u) == ESP_OK &&
             nvs_set_str(h, "csrf", csrf ? csrf : "") == ESP_OK &&
             nvs_set_str(h, "nick", nick ? nick : "") == ESP_OK &&
             nvs_set_u64(h, "uid", uid) == ESP_OK;
    } else {
        (void)nvs_erase_key(h, "music_u");
        (void)nvs_erase_key(h, "csrf");
        (void)nvs_erase_key(h, "nick");
        (void)nvs_erase_key(h, "uid");
    }
    if (ok) {
        err = nvs_commit(h);
        ok = (err == ESP_OK);
    }
    if (!ok) ESP_LOGW(TAG, "nvs_save_session failed (ulen=%u err=%s)",
                      (unsigned)(music_u ? strlen(music_u) : 0u), esp_err_to_name(err));
    nvs_close(h);
    return ok;
}

typedef struct {
    char music_u[NCM_U_CAP];
    char csrf[NCM_CSRF_CAP];
    char location[512];
    char content_range[96];
    size_t set_cookie_len;
    bool got_music_u;
    bool got_csrf;
    bool got_location;
    bool got_range;
    bool is_gzip;
} hdr_cap_t;

/* Exact bt-speaker cookie extractor: reads up to ';' without rejecting valid tokens. */
static bool extract_cookie_bt(const char *cookie_str, const char *key, char *out, size_t cap)
{
    if (!cookie_str || !key || !*key || !out || cap < 2u) return false;
    const size_t klen = strlen(key);
    const char *p = cookie_str;
    while ((p = strstr(p, key)) != NULL) {
        if ((p == cookie_str || p[-1] == ' ' || p[-1] == '\t' || p[-1] == ';' || p[-1] == ',') &&
            p[klen] == '=') {
            const char *v = p + klen + 1u;
            const char *end = strchr(v, ';');
            const size_t len = end ? (size_t)(end - v) : strlen(v);
            if (len > 0u && len < cap) {
                memcpy(out, v, len);
                out[len] = '\0';
                return true;
            }
        }
        p += klen;
    }
    return false;
}

static esp_err_t on_http_evt(esp_http_client_event_t *evt)
{
    if (!evt || !evt->user_data || evt->event_id != HTTP_EVENT_ON_HEADER ||
        !evt->header_key || !evt->header_value) return ESP_OK;
    hdr_cap_t *cap = (hdr_cap_t *)evt->user_data;
    if (!strcasecmp(evt->header_key, "Location")) {
        copy_str(cap->location, sizeof(cap->location), evt->header_value);
        cap->got_location = true;
    } else if (!strcasecmp(evt->header_key, "Content-Encoding")) {
        if (strcasestr(evt->header_value, "gzip")) cap->is_gzip = true;
    } else if (!strcasecmp(evt->header_key, "Content-Range")) {
        copy_str(cap->content_range, sizeof(cap->content_range), evt->header_value);
        cap->got_range = true;
    }
    return ESP_OK;
}

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool truncated;
    bool is_gzip;
    char *set_cookie;
    size_t set_cookie_cap;
    size_t set_cookie_len;
} ncm_fetch_acc_t;

static esp_err_t on_fetch_evt(esp_http_client_event_t *evt)
{
    if (!evt || !evt->user_data) return ESP_OK;
    ncm_fetch_acc_t *acc = (ncm_fetch_acc_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->header_key && evt->header_value) {
        if (!strcasecmp(evt->header_key, "Content-Encoding")) {
            if (strcasestr(evt->header_value, "gzip")) acc->is_gzip = true;
        } else if (acc->set_cookie && !strcasecmp(evt->header_key, "Set-Cookie")) {
            size_t vlen = strlen(evt->header_value);
            if (acc->set_cookie_len + vlen + 3u < acc->set_cookie_cap) {
                if (acc->set_cookie_len > 0u) {
                    acc->set_cookie[acc->set_cookie_len++] = ';';
                    acc->set_cookie[acc->set_cookie_len++] = ' ';
                }
                memcpy(acc->set_cookie + acc->set_cookie_len, evt->header_value, vlen);
                acc->set_cookie_len += vlen;
                acc->set_cookie[acc->set_cookie_len] = '\0';
            }
        }
    } else if (evt->event_id == HTTP_EVENT_ON_DATA && acc->buf && evt->data && evt->data_len > 0) {
        size_t avail = (acc->cap > 1u && acc->len < acc->cap - 1u) ? (acc->cap - 1u - acc->len) : 0u;
        size_t take = (size_t)evt->data_len < avail ? (size_t)evt->data_len : avail;
        if (take < (size_t)evt->data_len) acc->truncated = true;
        if (take > 0u) {
            memcpy(acc->buf + acc->len, evt->data, take);
            acc->len += take;
            acc->buf[acc->len] = '\0';
        }
    }
    return ESP_OK;
}

typedef struct {
    char device_id[48];
    char music_u[NCM_U_CAP];
    char csrf[NCM_CSRF_CAP];
} ncm_creds_t;

static ncm_creds_t *snapshot_creds(void)
{
    ncm_creds_t *cr = mp_asset_alloc_psram(sizeof(*cr));
    if (!cr) return NULL;
    memset(cr, 0, sizeof(*cr));
    ncm_lock();
    if (s_ctx) {
        copy_str(cr->device_id, sizeof(cr->device_id), s_ctx->device_id);
        copy_str(cr->music_u, sizeof(cr->music_u), s_ctx->music_u);
        copy_str(cr->csrf, sizeof(cr->csrf), s_ctx->csrf);
    }
    ncm_unlock();
    return cr;
}

static size_t http_fetch(const char *url, const char *form_body, size_t form_len,
                         const char *ua, const char *referer, const char *cookie,
                         bool allow_gzip, int timeout_ms, char *resp, size_t resp_cap,
                         hdr_cap_t *out_hcap)
{
    if (!url || !resp || resp_cap < 2u) return 0u;
    resp[0] = '\0';
    if (out_hcap) memset(out_hcap, 0, sizeof(*out_hcap));

    const size_t sc_cap = out_hcap ? 8192u : 0u;
    char *set_cookies = sc_cap ? mp_asset_alloc_psram(sc_cap) : NULL;
    if (set_cookies) set_cookies[0] = '\0';

    ncm_fetch_acc_t acc = {
        .buf = resp,
        .cap = resp_cap,
        .set_cookie = set_cookies,
        .set_cookie_cap = set_cookies ? sc_cap : 0u,
    };
    const esp_http_client_config_t cfg = {
        .url = url,
        .method = form_body ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = timeout_ms,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = on_fetch_evt,
        .user_data = &acc,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
    };
    esp_http_client_handle_t http = esp_http_client_init(&cfg);
    if (!http) {
        if (set_cookies) mp_asset_free(set_cookies);
        return 0u;
    }
    bool ok = esp_http_client_set_header(http, "User-Agent", ua ? ua : NCM_WEB_UA) == ESP_OK &&
              esp_http_client_set_header(http, "Accept-Encoding", allow_gzip ? "gzip" : "identity") == ESP_OK;
    if (ok && referer) ok = esp_http_client_set_header(http, "Referer", referer) == ESP_OK;
    if (ok && cookie && cookie[0]) ok = esp_http_client_set_header(http, "Cookie", cookie) == ESP_OK;
    if (ok && form_body && form_len > 0u) {
        ok = esp_http_client_set_header(http, "Content-Type", "application/x-www-form-urlencoded") == ESP_OK &&
             esp_http_client_set_post_field(http, form_body, (int)form_len) == ESP_OK;
    }
    esp_err_t err = ok ? esp_http_client_perform(http) : ESP_FAIL;
    int status = (err == ESP_OK) ? esp_http_client_get_status_code(http) : -1;
    esp_http_client_cleanup(http);

    if (out_hcap && set_cookies) {
        out_hcap->set_cookie_len = acc.set_cookie_len;
        if (acc.set_cookie_len > 0u) {
            if (extract_cookie_bt(set_cookies, "MUSIC_U", out_hcap->music_u, sizeof(out_hcap->music_u))) {
                out_hcap->got_music_u = true;
            }
            if (extract_cookie_bt(set_cookies, "__csrf", out_hcap->csrf, sizeof(out_hcap->csrf))) {
                out_hcap->got_csrf = true;
            }
        }
        out_hcap->is_gzip = acc.is_gzip;
    }
    if (set_cookies) {
        wipe_mem(set_cookies, sc_cap);
        mp_asset_free(set_cookies);
    }

    if (err != ESP_OK || status < 200 || status >= 300 || acc.truncated || !acc.len) {
        ESP_LOGW(TAG, "http_fetch fail url=%.72s err=%s status=%d len=%u trunc=%d",
                 url, esp_err_to_name(err), status, (unsigned)acc.len, (int)acc.truncated);
        resp[0] = '\0';
        return 0u;
    }
    size_t used = acc.len;
    if (acc.is_gzip && used >= 19u) {
        uint8_t *raw = mp_asset_alloc_psram(used);
        if (!raw) { resp[0] = '\0'; return 0u; }
        memcpy(raw, resp, used);
        size_t raw_len = used;
        used = ncm_gunzip(raw, raw_len, (uint8_t *)resp, resp_cap);
        mp_asset_free(raw);
        if (!used) {
            ESP_LOGW(TAG, "ncm_gunzip fail url=%.72s wire=%u cap=%u", url, (unsigned)raw_len, (unsigned)resp_cap);
            resp[0] = '\0';
        }
    }
    return used;
}

static size_t ncm_req_creds(const char *host, const char *path, const char *form, size_t flen,
                            const char *ua, const char *ref, bool allow_gzip, int timeout_ms,
                            char *resp, size_t rcap, hdr_cap_t *hcap, const ncm_creds_t *ov)
{
    ncm_creds_t *owned = ov ? NULL : snapshot_creds();
    const ncm_creds_t *c = ov ? ov : owned;
    const size_t ccap = NCM_U_CAP + NCM_CSRF_CAP + 160u;
    char *chdr = mp_asset_alloc_psram(ccap);
    if (!c || !chdr) {
        if (owned) { wipe_mem(owned, sizeof(*owned)); mp_asset_free(owned); }
        mp_asset_free(chdr);
        return 0u;
    }
    if (c->music_u[0]) {
        snprintf(chdr, ccap, "os=pc; appver=3.1.17.204416; deviceId=%s; MUSIC_U=%s; __csrf=%s",
                 c->device_id, c->music_u, c->csrf);
    } else {
        snprintf(chdr, ccap, "os=pc; appver=3.1.17.204416; deviceId=%s", c->device_id);
    }
    char url[256];
    snprintf(url, sizeof(url), "https://%s%s", host, path);
    size_t n = http_fetch(url, form, flen, ua, ref, chdr, allow_gzip, timeout_ms, resp, rcap, hcap);
    wipe_mem(chdr, ccap);
    mp_asset_free(chdr);
    if (owned) { wipe_mem(owned, sizeof(*owned)); mp_asset_free(owned); }
    return n;
}

static size_t ncm_weapi(const char *weapi_path, const char *json, char *resp, size_t rcap,
                        bool allow_gzip, int timeout_ms, hdr_cap_t *hcap, const ncm_creds_t *ov)
{
    char *post = mp_asset_alloc_psram(NCM_POST_BUF);
    if (!post) return 0u;
    size_t plen = mp_ncm_encrypt_weapi(json, NULL, post, NCM_POST_BUF);
    size_t n = 0u;
    if (plen) {
        char path[220], csrf[NCM_CSRF_CAP] = {0};
        if (ov) copy_str(csrf, sizeof(csrf), ov->csrf);
        else { ncm_lock(); if (s_ctx) copy_str(csrf, sizeof(csrf), s_ctx->csrf); ncm_unlock(); }
        if (csrf[0]) snprintf(path, sizeof(path), "%s?csrf_token=%s", weapi_path, csrf);
        else snprintf(path, sizeof(path), "%s", weapi_path);
        wipe_mem(csrf, sizeof(csrf));
        n = ncm_req_creds("music.163.com", path, post, plen, NCM_WEB_UA, NCM_REF,
                          allow_gzip, timeout_ms, resp, rcap, hcap, ov);
    }
    wipe_mem(post, NCM_POST_BUF);
    mp_asset_free(post);
    return n;
}

static size_t ncm_eapi(const char *eapi_path, const char *api_path, const char *json,
                       char *resp, size_t rcap, int timeout_ms, hdr_cap_t *hcap)
{
    char *post = mp_asset_alloc_psram(NCM_POST_BUF);
    if (!post) return 0u;
    size_t plen = mp_ncm_encrypt_eapi(api_path, json, post, NCM_POST_BUF);
    size_t n = 0u;
    if (plen) {
        n = ncm_req_creds("interfacepc.music.163.com", eapi_path, post, plen,
                          NCM_EAPI_UA, "https://music.163.com", false, timeout_ms,
                          resp, rcap, hcap, NULL);
    }
    wipe_mem(post, NCM_POST_BUF);
    mp_asset_free(post);
    return n;
}

static bool json_esc_twice(const char *src, char *dst, size_t cap)
{
    char *tmp = mp_asset_alloc_psram(cap);
    if (!tmp) return false;
    bool ok = mp_ncm_json_escape(src, tmp, cap) && mp_ncm_json_escape(tmp, dst, cap);
    wipe_mem(tmp, cap);
    mp_asset_free(tmp);
    return ok;
}

static bool build_eapi_payload(const char *qr_key, char *out, size_t cap)
{
    ncm_creds_t *c = snapshot_creds();
    char *did = mp_asset_alloc_psram(128u);
    char *eu = mp_asset_alloc_psram(1600u);
    char *ec = mp_asset_alloc_psram(320u);
    char *hdr = mp_asset_alloc_psram(2176u);
    bool ok = c && did && eu && ec && hdr &&
              json_esc_twice(c->device_id, did, 128u) &&
              json_esc_twice(c->music_u, eu, 1600u) &&
              json_esc_twice(c->csrf, ec, 320u);
    if (ok) {
        snprintf(hdr, 2176u,
                 "{\\\"os\\\":\\\"pc\\\",\\\"appver\\\":\\\"3.1.17.204416\\\","
                 "\\\"deviceId\\\":\\\"%s\\\",\\\"requestId\\\":\\\"%08" PRIu32 "\\\","
                 "\\\"MUSIC_U\\\":\\\"%s\\\",\\\"__csrf\\\":\\\"%s\\\",\\\"e_r\\\":false}",
                 did, now_ms(), eu, ec);
        int w = 0;
        if (qr_key) {
            char ek[160];
            ok = mp_ncm_json_escape(qr_key, ek, sizeof(ek));
            if (ok) w = snprintf(out, cap, "{\"key\":\"%s\",\"type\":3,\"header\":\"%s\"}", ek, hdr);
        } else {
            w = snprintf(out, cap, "{\"type\":3,\"header\":\"%s\"}", hdr);
        }
        ok = ok && w > 0 && (size_t)w < cap;
    }
    if (c) wipe_mem(c, sizeof(*c));
    if (eu) wipe_mem(eu, 1600u);
    if (ec) wipe_mem(ec, 320u);
    if (hdr) wipe_mem(hdr, 2176u);
    mp_asset_free(c); mp_asset_free(did); mp_asset_free(eu); mp_asset_free(ec); mp_asset_free(hdr);
    return ok;
}

static bool fetch_account(const char *music_u, const char *csrf, char *nick, size_t ncap, uint64_t *uid)
{
    const size_t acap = 32768u;
    char *buf = mp_asset_alloc_psram(acap);
    if (!buf) return false;
    ncm_creds_t *ov = NULL;
    if (music_u) {
        ov = mp_asset_alloc_psram(sizeof(*ov));
        if (!ov) { mp_asset_free(buf); return false; }
        memset(ov, 0, sizeof(*ov));
        ncm_lock();
        if (s_ctx) copy_str(ov->device_id, sizeof(ov->device_id), s_ctx->device_id);
        ncm_unlock();
        copy_str(ov->music_u, sizeof(ov->music_u), music_u);
        if (csrf) copy_str(ov->csrf, sizeof(ov->csrf), csrf);
    }
    size_t n = ncm_weapi("/weapi/nuser/account/get", "{}", buf, acap, false, 7000, NULL, ov);
    bool ok = n && mp_ncm_parse_account(buf, n, nick, ncap, uid);
    if (!ok) ESP_LOGW(TAG, "fetch_account fail bytes=%u", (unsigned)n);
    if (ov) { wipe_mem(ov, sizeof(*ov)); mp_asset_free(ov); }
    mp_asset_free(buf);
    return ok;
}

static void do_load_playlists(void)
{
    ncm_lock();
    if (!s_ctx) { ncm_unlock(); return; }
    s_ctx->st.loading_lists = true;
    bool logged = s_ctx->st.logged_in && s_ctx->music_u[0];
    uint64_t uid = s_ctx->uid;
    ncm_unlock();

    mp_ncm_playlist_t tmp[MP_NCM_MAX_PLAYLISTS];
    memset(tmp, 0, sizeof(tmp));
    size_t cnt = 0u;
    const size_t charts = mp_ncm_chart_count();

    if (atomic_load(&s_online) && logged) {
        if (!uid) {
            char nick[MP_NCM_NICK_CAP] = {0};
            if (fetch_account(NULL, NULL, nick, sizeof(nick), &uid) && uid) {
                ncm_lock();
                if (s_ctx && s_ctx->st.logged_in) {
                    s_ctx->uid = uid;
                    if (nick[0]) copy_str(s_ctx->st.nickname, sizeof(s_ctx->st.nickname), nick);
                }
                ncm_unlock();
            }
        }
        if (uid) {
            char *buf = mp_asset_alloc_psram(NCM_API_BUF);
            if (buf) {
                char payload[96];
                snprintf(payload, sizeof(payload),
                         "{\"uid\":%" PRIu64 ",\"limit\":%u,\"offset\":0,\"includeVideo\":false}",
                         uid, (unsigned)(MP_NCM_MAX_PLAYLISTS - charts));
                size_t n = ncm_weapi("/weapi/user/playlist", payload, buf, NCM_API_BUF, true, 7000, NULL, NULL);
                if (n) {
                    cnt = mp_ncm_parse_playlists(buf, n, tmp, MP_NCM_MAX_PLAYLISTS - charts);
                }
                mp_asset_free(buf);
            }
        }
    }
    if (logged && cnt == 0u) {
        ncm_lock();
        uint8_t prev = s_ctx ? s_ctx->playlist_count : 0u;
        if (s_ctx) s_ctx->st.loading_lists = false;
        ncm_unlock();
        if (prev > charts) {
            ESP_LOGW(TAG, "playlists refresh failed, preserving existing %u playlists", (unsigned)prev);
            return;
        }
    }
    for (size_t i = 0u; i < charts && cnt < MP_NCM_MAX_PLAYLISTS; ++i) {
        mp_ncm_chart_get((unsigned)i, &tmp[cnt++]);
    }
    ncm_lock();
    if (s_ctx) {
        memcpy(s_ctx->playlists, tmp, cnt * sizeof(tmp[0]));
        s_ctx->playlist_count = (uint8_t)cnt;
        s_ctx->st.playlist_count = (uint8_t)cnt;
        s_ctx->st.loading_lists = false;
    }
    ncm_unlock();
    ESP_LOGW(TAG, "playlists synced logged=%d uid=%" PRIu64 " count=%u",
             (int)logged, uid, (unsigned)cnt);
}

static bool do_load_playlist_tracks(int pl_idx, uint32_t epoch)
{
    uint64_t pid = 0u;
    char pname[48] = {0};
    ncm_lock();
    if (!s_ctx || pl_idx < 0 || (uint8_t)pl_idx >= s_ctx->playlist_count) {
        if (s_ctx && (!epoch || epoch == atomic_load(&s_browse_epoch))) {
            s_ctx->st.loading_tracks = false;
        }
        ncm_unlock();
        return false;
    }
    pid = s_ctx->playlists[pl_idx].id;
    copy_str(pname, sizeof(pname), s_ctx->playlists[pl_idx].name);
    s_ctx->st.loading_tracks = true;
    s_ctx->st.active_playlist = (int16_t)pl_idx;
    ncm_unlock();

    if (!atomic_load(&s_online)) {
        ncm_lock();
        if (s_ctx && (!epoch || epoch == atomic_load(&s_browse_epoch))) {
            s_ctx->st.loading_tracks = false;
            copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "请先连接 Wi-Fi");
        }
        ncm_unlock();
        return false;
    }
    char *buf = mp_asset_alloc_psram(NCM_API_BUF);
    mp_ncm_track_t *list = mp_asset_alloc_psram(sizeof(mp_ncm_track_t) * MP_NCM_MAX_TRACKS);
    size_t cnt = 0u;
    size_t n = 0u;
    if (buf && list) {
        char payload[96];
        snprintf(payload, sizeof(payload), "{\"id\":\"%" PRIu64 "\",\"n\":%u,\"s\":0}",
                 pid, (unsigned)MP_NCM_MAX_TRACKS);
        n = ncm_weapi("/weapi/v6/playlist/detail", payload, buf, NCM_API_BUF, true, 8000, NULL, NULL);
        if (!n && atomic_load(&s_online) && (!epoch || epoch == atomic_load(&s_browse_epoch))) {
            n = ncm_weapi("/weapi/v6/playlist/detail", payload, buf, NCM_API_BUF, false, 8000, NULL, NULL);
        }
        if (n) cnt = mp_ncm_parse_tracks(buf, n, list, MP_NCM_MAX_TRACKS);
        if (!cnt && atomic_load(&s_online) && (!epoch || epoch == atomic_load(&s_browse_epoch))) {
            char form[96];
            snprintf(form, sizeof(form), "id=%" PRIu64 "&n=%u&s=0", pid, (unsigned)MP_NCM_MAX_TRACKS);
            n = ncm_req_creds("music.163.com", "/api/v6/playlist/detail", form, strlen(form),
                              NCM_WEB_UA, NCM_REF, true, 8000, buf, NCM_API_BUF, NULL, NULL);
            if (n) cnt = mp_ncm_parse_tracks(buf, n, list, MP_NCM_MAX_TRACKS);
        }
        ESP_LOGW(TAG, "playlist/detail pid=%" PRIu64 " bytes=%u tracks=%u",
                 pid, (unsigned)n, (unsigned)cnt);
    }
    ncm_lock();
    if (s_ctx && (!epoch || epoch == atomic_load(&s_browse_epoch))) {
        if (cnt > 0u) {
            memcpy(s_ctx->tracks, list, cnt * sizeof(mp_ncm_track_t));
            s_ctx->track_count = (uint8_t)cnt;
            s_ctx->st.track_count = (uint8_t)cnt;
            if (!epoch) {
                s_ctx->st.is_fm = false;
                copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name), pname);
            }
            s_ctx->st.status_msg[0] = '\0';
        } else {
            s_ctx->track_count = 0u;
            s_ctx->st.track_count = 0u;
            copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "加载失败，点刷新重试");
        }
        s_ctx->st.loading_tracks = false;
    }
    ncm_unlock();
    mp_asset_free(list);
    mp_asset_free(buf);
    return cnt > 0u;
}

static bool do_load_api_tracks(const char *path, const char *form, bool is_fm, const char *src_name)
{
    if (!atomic_load(&s_online)) return false;
    char *buf = mp_asset_alloc_psram(NCM_API_BUF);
    mp_ncm_track_t *list = mp_asset_alloc_psram(sizeof(mp_ncm_track_t) * MP_NCM_MAX_TRACKS);
    size_t cnt = 0u;
    if (buf && list) {
        size_t n = ncm_req_creds("music.163.com", path, form, form ? strlen(form) : 0u,
                                 NCM_WEB_UA, NCM_REF, true, 7000, buf, NCM_API_BUF, NULL, NULL);
        if (!n && atomic_load(&s_online)) {
            n = ncm_req_creds("music.163.com", path, form, form ? strlen(form) : 0u,
                              NCM_WEB_UA, NCM_REF, false, 7000, buf, NCM_API_BUF, NULL, NULL);
        }
        if (n) cnt = mp_ncm_parse_tracks(buf, n, list, MP_NCM_MAX_TRACKS);
    }
    ncm_lock();
    if (s_ctx && cnt > 0u) {
        memcpy(s_ctx->tracks, list, cnt * sizeof(mp_ncm_track_t));
        s_ctx->track_count = (uint8_t)cnt;
        s_ctx->st.track_count = (uint8_t)cnt;
        s_ctx->st.is_fm = is_fm;
        s_ctx->st.active_track = 0;
        copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name), src_name);
    }
    ncm_unlock();
    mp_asset_free(list);
    mp_asset_free(buf);
    return cnt > 0u;
}

static int search_track_score(const mp_ncm_track_t *tr, const char *query)
{
    int score = 0;
    bool want_inst = (strstr(query, "伴奏") != NULL || strstr(query, "纯音乐") != NULL ||
                      strcasestr(query, "instrumental") != NULL);
    bool want_dj = (strcasestr(query, "dj") != NULL || strcasestr(query, "remix") != NULL);
    bool want_live = (strcasestr(query, "live") != NULL || strstr(query, "现场") != NULL);
    bool is_inst = (strstr(tr->title, "伴奏") != NULL || strstr(tr->title, "卡拉OK") != NULL ||
                    strcasestr(tr->title, "instrumental") != NULL);
    bool is_dj = (strcasestr(tr->title, "DJ") != NULL || strcasestr(tr->title, "remix") != NULL ||
                  strstr(tr->title, "翻唱") != NULL);
    bool is_live = (strcasestr(tr->title, "live") != NULL || strstr(tr->title, "现场") != NULL);
    if (is_inst && !want_inst) score -= 100;
    if (is_dj && !want_dj) score -= 40;
    if (is_live && !want_live) score -= 15;
    if (tr->title[0] && strstr(query, tr->title) != NULL) score += 30;
    if (tr->artist[0] && strstr(query, tr->artist) != NULL) score += 20;
    if (tr->cover_url[0]) score += 5;
    return score;
}

static void rank_search_tracks(mp_ncm_track_t *list, size_t cnt, const char *query)
{
    if (!list || cnt < 2u || !query) return;
    /* Stable insertion sort descending by score so original vocal tracks beat karaoke/伴奏. */
    for (size_t i = 1u; i < cnt; ++i) {
        mp_ncm_track_t cur = list[i];
        int cs = search_track_score(&cur, query);
        size_t j = i;
        while (j > 0u && search_track_score(&list[j - 1u], query) < cs) {
            list[j] = list[j - 1u];
            --j;
        }
        list[j] = cur;
    }
}

static bool do_load_search_tracks(const char *query)
{
    if (!query || !query[0] || !atomic_load(&s_online)) return false;
    /* Prefer WEAPI cloudsearch first: returns official artist tracks + al.picUrl covers. */
    char *buf = mp_asset_alloc_psram(NCM_API_BUF);
    mp_ncm_track_t *list = mp_asset_alloc_psram(sizeof(mp_ncm_track_t) * MP_NCM_MAX_TRACKS);
    size_t cnt = 0u;
    char eq[128], payload[192];
    if (buf && list && mp_ncm_json_escape(query, eq, sizeof(eq))) {
        snprintf(payload, sizeof(payload), "{\"s\":\"%s\",\"type\":1,\"limit\":12,\"offset\":0}", eq);
        size_t n = ncm_weapi("/weapi/cloudsearch/get/web", payload, buf, NCM_API_BUF, true, 7000, NULL, NULL);
        if (!n && atomic_load(&s_online)) {
            n = ncm_weapi("/weapi/cloudsearch/get/web", payload, buf, NCM_API_BUF, false, 7000, NULL, NULL);
        }
        if (n) cnt = mp_ncm_parse_tracks(buf, n, list, MP_NCM_MAX_TRACKS);
    }
    if (cnt > 0u) {
        rank_search_tracks(list, cnt, query);
        ncm_lock();
        if (s_ctx) {
            memcpy(s_ctx->tracks, list, cnt * sizeof(mp_ncm_track_t));
            s_ctx->track_count = (uint8_t)cnt;
            s_ctx->st.track_count = (uint8_t)cnt;
            s_ctx->st.is_fm = false;
            s_ctx->st.active_track = 0;
            copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name), query);
        }
        ncm_unlock();
        ESP_LOGW(TAG, "search cloud ok q='%.32s' tracks=%u first='%.24s'",
                 query, (unsigned)cnt, list[0].title);
    }
    mp_asset_free(list);
    mp_asset_free(buf);
    if (cnt > 0u) return true;

    char enc[192], form[256];
    if (mp_ncm_url_encode(query, enc, sizeof(enc))) {
        snprintf(form, sizeof(form), "s=%s&type=1&offset=0&limit=12&total=true", enc);
        if (do_load_api_tracks("/api/search/get/web", form, false, query)) {
            ncm_lock();
            if (s_ctx && s_ctx->track_count > 1u) {
                rank_search_tracks(s_ctx->tracks, s_ctx->track_count, query);
            }
            ncm_unlock();
            ESP_LOGW(TAG, "search api ok q='%.32s'", query);
            return true;
        }
    }
    ESP_LOGW(TAG, "search failed q='%.32s'", query);
    return false;
}

static bool do_load_fm_tracks(bool allow_playlist_fallback)
{
    if (!atomic_load(&s_online)) return false;
    char *buf = mp_asset_alloc_psram(NCM_API_BUF);
    mp_ncm_track_t *list = mp_asset_alloc_psram(sizeof(mp_ncm_track_t) * MP_NCM_MAX_TRACKS);
    size_t cnt = 0u;
    if (buf && list) {
        size_t n = ncm_weapi("/weapi/v1/radio/get", "{}", buf, NCM_API_BUF, false, 7000, NULL, NULL);
        if (n) cnt = mp_ncm_parse_tracks(buf, n, list, MP_NCM_MAX_TRACKS);
        if (!cnt) {
            ESP_LOGW(TAG, "FM weapi/v1/radio/get bytes=%u tracks=0, trying api", (unsigned)n);
        }
    }
    if (cnt > 0u) {
        ncm_lock();
        if (s_ctx) {
            memcpy(s_ctx->tracks, list, cnt * sizeof(mp_ncm_track_t));
            s_ctx->track_count = (uint8_t)cnt;
            s_ctx->st.track_count = (uint8_t)cnt;
            s_ctx->st.is_fm = true;
            s_ctx->st.active_track = 0;
            copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name), "私人 FM");
        }
        ncm_unlock();
    }
    mp_asset_free(list);
    mp_asset_free(buf);
    if (cnt > 0u) return true;
    if (do_load_api_tracks("/api/v1/radio/get", NULL, true, "私人 FM")) return true;
    if (allow_playlist_fallback && do_load_playlist_tracks(0, 0u)) {
        ncm_lock();
        if (s_ctx) s_ctx->st.active_track = 0;
        ncm_unlock();
        return true;
    }
    return false;
}

static bool resolve_track_url(uint64_t song_id, char *url, size_t cap,
                              bool *is_trial, uint32_t *dur_ms)
{
    char *buf = mp_asset_alloc_psram(4096u);
    if (!buf) return false;
    char payload[96];
    snprintf(payload, sizeof(payload), "{\"ids\":[%" PRIu64 "],\"br\":128000}", song_id);
    size_t n = ncm_weapi("/weapi/song/enhance/player/url", payload, buf, 4096u, false, 5000, NULL, NULL);
    int code = n ? mp_ncm_parse_song_url(buf, n, url, cap, is_trial, dur_ms) : -1;
    if (!(code == 200 && url[0])) {
        snprintf(payload, sizeof(payload), "ids=[%" PRIu64 "]&level=standard&encodeType=mp3", song_id);
        n = ncm_req_creds("music.163.com", "/api/song/enhance/player/url/v1",
                          payload, strlen(payload), NCM_WEB_UA, NCM_REF, false, 5000, buf, 4096u, NULL, NULL);
        code = n ? mp_ncm_parse_song_url(buf, n, url, cap, is_trial, dur_ms) : -1;
    }
    mp_asset_free(buf);
    return code == 200 && url[0] && mp_ncm_validate_stream_url(url, true);
}

static void clear_cover_locked(ncm_ctx_t *c)
{
    if (!c) return;
    if (c->cover_px) {
        mp_asset_free(c->cover_px);
        c->cover_px = NULL;
    }
    if (c->cover_w || c->cover_h) {
        c->cover_w = c->cover_h = 0;
        c->st.cover_gen++;
    }
}

static void fetch_track_cover(uint64_t song_id, const char *cover_url, uint32_t seq)
{
    ncm_lock();
    clear_cover_locked(s_ctx);
    ncm_unlock();
    if (!song_id || !cover_url || !cover_url[0] || !atomic_load(&s_online)) return;
    if (!mp_ncm_validate_stream_url(cover_url, false)) return;

    uint8_t *jpg = mp_asset_alloc_psram(NCM_COVER_JPG_CAP);
    if (!jpg) return;
    size_t got = http_fetch(cover_url, NULL, 0u, "MosaicoPocket/1.2", NULL, NULL,
                            false, 3000, (char *)jpg, NCM_COVER_JPG_CAP, NULL);
    uint16_t *px = NULL;
    int w = 0, h = 0;
    if (got > 64u && got < NCM_COVER_JPG_CAP && jpg[0] == 0xFFu && jpg[1] == 0xD8u &&
        atomic_load(&s_started) && atomic_load(&s_cmd_seq) == seq) {
        px = mp_asset_alloc_psram(NCM_COVER_MAX_PIX * sizeof(uint16_t));
        if (px && !mp_jpeg_decode_rgb565(jpg, got, px, NCM_COVER_MAX_PIX, &w, &h)) {
            mp_asset_free(px);
            px = NULL;
            w = h = 0;
        }
    }
    mp_asset_free(jpg);
    if (px && w > 0 && h > 0) {
        ncm_lock();
        if (s_ctx && s_ctx->current_track_id == song_id && atomic_load(&s_cmd_seq) == seq) {
            clear_cover_locked(s_ctx);
            s_ctx->cover_px = px;
            s_ctx->cover_w = w;
            s_ctx->cover_h = h;
            s_ctx->st.cover_gen++;
            px = NULL;
        }
        ncm_unlock();
    }
    mp_asset_free(px);
}

static void fetch_track_lyrics(uint64_t song_id, const char *title, const char *artist)
{
    ncm_lock();
    if (s_ctx) {
        mp_ncm_lyrics_clear(&s_ctx->lrc);
        s_ctx->st.lyric_prev[0] = s_ctx->st.lyric_cur[0] = s_ctx->st.lyric_next[0] = '\0';
    }
    ncm_unlock();
    if (!song_id || !atomic_load(&s_online)) return;
    char *resp = mp_asset_alloc_psram(NCM_LRC_BUF);
    char *txt = mp_asset_alloc_psram(NCM_LRC_BUF);
    if (!resp || !txt) { mp_asset_free(resp); mp_asset_free(txt); return; }
    char payload[96];
    snprintf(payload, sizeof(payload), "{\"id\":\"%" PRIu64 "\",\"lv\":1,\"kv\":-1,\"tv\":-1}", song_id);
    size_t n = ncm_weapi("/weapi/song/lyric", payload, resp, NCM_LRC_BUF, true, 3000, NULL, NULL);
    bool inst = false;
    bool got = n && mp_ncm_parse_lyric(resp, n, txt, NCM_LRC_BUF, &inst);
    /* Fallback to LRCLIB for overseas / un-timed tracks when not marked instrumental. */
    if (!got && !inst && title && title[0] && atomic_load(&s_started)) {
        char et[196], ea[148], lurl[448];
        if (mp_ncm_url_encode(title, et, sizeof(et)) &&
            mp_ncm_url_encode(artist ? artist : "", ea, sizeof(ea))) {
            int w = snprintf(lurl, sizeof(lurl),
                             "https://lrclib.net/api/get?track_name=%s&artist_name=%s", et, ea);
            if (w > 0 && (size_t)w < sizeof(lurl)) {
                n = http_fetch(lurl, NULL, 0u, "MosaicoPocket/1.2", NULL, NULL,
                               true, 2500, resp, NCM_LRC_BUF, NULL);
                got = n && mp_ncm_parse_lrclib(resp, n, txt, NCM_LRC_BUF, &inst);
            }
        }
    }
    if (got || inst) {
        ncm_lock();
        if (s_ctx && s_ctx->current_track_id == song_id) {
            if (!s_ctx->lrc_entries) {
                s_ctx->lrc_entries = mp_asset_alloc_psram(sizeof(mp_ncm_lrc_entry_t) * MP_NCM_LRC_MAX_LINES);
            }
            if (!s_ctx->lrc_pool) {
                s_ctx->lrc_pool = mp_asset_alloc_psram(MP_NCM_LRC_POOL_CAP);
            }
            if (s_ctx->lrc_entries && s_ctx->lrc_pool) {
                mp_ncm_lyrics_init(&s_ctx->lrc, s_ctx->lrc_entries, MP_NCM_LRC_MAX_LINES,
                                   s_ctx->lrc_pool, MP_NCM_LRC_POOL_CAP);
                if (inst) s_ctx->lrc.kind = MP_NCM_LRC_INSTRUMENTAL;
                else (void)mp_ncm_lyrics_load(&s_ctx->lrc, txt, strlen(txt));
            }
        }
        ncm_unlock();
    }
    mp_asset_free(txt);
    mp_asset_free(resp);
}

static bool qr_code_is_terminal_or_pending(int code)
{
    return code == 800 || code == 801 || code == 802 || code == 803 || code == 8821 || code == -462;
}

static size_t qr_poll_try_tier(uint8_t tier, const char *key, char *payload, size_t payload_cap,
                               char *buf, size_t buf_cap, hdr_cap_t *hcap)
{
    memset(hcap, 0, sizeof(*hcap));
    if (tier == 0u) {
        if (!build_eapi_payload(key, payload, payload_cap)) return 0u;
        return ncm_eapi("/eapi/login/qrcode/client/login", "/api/login/qrcode/client/login",
                        payload, buf, buf_cap, 4000, hcap);
    }
    if (tier == 1u) {
        char ek[160];
        if (!mp_ncm_json_escape(key, ek, sizeof(ek))) return 0u;
        int w = snprintf(payload, payload_cap, "{\"key\":\"%s\",\"type\":3}", ek);
        if (w <= 0 || (size_t)w >= payload_cap) return 0u;
        return ncm_weapi("/weapi/login/qrcode/client/login", payload, buf, buf_cap,
                         false, 4000, hcap, NULL);
    }
    char path[160];
    snprintf(path, sizeof(path), "/api/login/qrcode/client/login?key=%s&type=3", key);
    return ncm_req_creds("interfacepc.music.163.com", path, NULL, 0u,
                         NCM_EAPI_UA, "https://music.163.com", false, 4000,
                         buf, buf_cap, hcap, NULL);
}

static void qr_start_flow(void)
{
    const uint32_t epoch = atomic_load(&s_qr_epoch);
    if (!atomic_load(&s_online)) {
        ncm_lock();
        if (s_ctx && epoch == atomic_load(&s_qr_epoch)) {
            s_ctx->st.qr_state = MP_NCM_QR_ERROR;
            copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "请先连接 Wi-Fi");
        }
        ncm_unlock();
        return;
    }
    mosaico_board_network_realtime_lease_t lease = mosaico_board_network_realtime_lease_acquire();
    char *buf = mp_asset_alloc_psram(4096u);
    char *payload = mp_asset_alloc_psram(2560u);
    char key[96] = {0};
    uint8_t used_tier = 0u;
    bool ok = false;
    if (buf && payload) {
        if (build_eapi_payload(NULL, payload, 2560u)) {
            size_t n = ncm_eapi("/eapi/login/qrcode/unikey", "/api/login/qrcode/unikey",
                                payload, buf, 4096u, 8000, NULL);
            ok = n && mp_ncm_parse_qr_unikey(buf, n, key, sizeof(key));
            if (ok) used_tier = 0u;
            else ESP_LOGW(TAG, "QR unikey EAPI failed (n=%u), trying WEAPI", (unsigned)n);
        }
        if (!ok && epoch == atomic_load(&s_qr_epoch)) {
            size_t n = ncm_weapi("/weapi/login/qrcode/unikey", "{\"type\":3}",
                                 buf, 4096u, false, 7000, NULL, NULL);
            ok = n && mp_ncm_parse_qr_unikey(buf, n, key, sizeof(key));
            if (ok) used_tier = 1u;
            else ESP_LOGW(TAG, "QR unikey WEAPI failed (n=%u), trying direct", (unsigned)n);
        }
        if (!ok && epoch == atomic_load(&s_qr_epoch)) {
            size_t n = ncm_req_creds("interfacepc.music.163.com", "/api/login/qrcode/unikey?type=3",
                                     NULL, 0u, NCM_EAPI_UA, "https://music.163.com", false, 8000,
                                     buf, 4096u, NULL, NULL);
            ok = n && mp_ncm_parse_qr_unikey(buf, n, key, sizeof(key));
            if (ok) used_tier = 2u;
            else ESP_LOGW(TAG, "QR unikey direct failed (n=%u)", (unsigned)n);
        }
    }
    if (payload) wipe_mem(payload, 2560u);
    mp_asset_free(payload);
    mp_asset_free(buf);
    if (lease != MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        (void)mosaico_board_network_realtime_lease_release(lease);
    }
    ncm_lock();
    if (s_ctx && epoch == atomic_load(&s_qr_epoch) && s_ctx->qr_active) {
        if (ok) {
            copy_str(s_ctx->qr_key, sizeof(s_ctx->qr_key), key);
            s_ctx->qr_tier = used_tier;
            snprintf(s_ctx->st.qr_url, sizeof(s_ctx->st.qr_url),
                     "https://music.163.com/login?codekey=%s", key);
            s_ctx->st.qr_state = MP_NCM_QR_WAIT_SCAN;
            s_ctx->st.qr_hint[0] = '\0';
            s_ctx->st.qr_seq++;
            ESP_LOGW(TAG, "NetEase QR ready (tier=%u)", (unsigned)used_tier);
        } else {
            s_ctx->st.qr_state = MP_NCM_QR_ERROR;
            copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "获取二维码失败，请刷新");
        }
    }
    ncm_unlock();
}

static void qr_poll_once(void)
{
    const uint32_t epoch = atomic_load(&s_qr_epoch);
    char key[96] = {0};
    uint8_t pref_tier = 0u;
    ncm_lock();
    if (s_ctx && s_ctx->qr_active &&
        (s_ctx->st.qr_state == MP_NCM_QR_WAIT_SCAN || s_ctx->st.qr_state == MP_NCM_QR_WAIT_CONFIRM)) {
        copy_str(key, sizeof(key), s_ctx->qr_key);
        pref_tier = s_ctx->qr_tier;
    }
    ncm_unlock();
    if (!key[0] || !atomic_load(&s_online)) return;

    const size_t poll_cap = 16384u;
    char *buf = mp_asset_alloc_psram(poll_cap);
    char *payload = mp_asset_alloc_psram(2560u);
    hdr_cap_t *hcap = mp_asset_alloc_psram(sizeof(*hcap));
    char nick[MP_NCM_NICK_CAP] = {0};
    int code = -1;
    uint8_t ok_tier = pref_tier;
    size_t resp_len = 0u;
    if (buf && payload && hcap) {
        const uint8_t order[3] = {
            (uint8_t)(pref_tier % 3u),
            (uint8_t)((pref_tier + 1u) % 3u),
            (uint8_t)((pref_tier + 2u) % 3u),
        };
        for (int ti = 0; ti < 3 && epoch == atomic_load(&s_qr_epoch); ++ti) {
            uint8_t tier = order[ti];
            size_t n = qr_poll_try_tier(tier, key, payload, 2560u, buf, poll_cap, hcap);
            int c = n ? mp_ncm_parse_qr_poll(buf, n, nick, sizeof(nick)) : -1;
            if (qr_code_is_terminal_or_pending(c)) {
                code = c;
                ok_tier = tier;
                resp_len = n;
                break;
            }
            ESP_LOGW(TAG, "QR poll tier=%u fail n=%u code=%d", (unsigned)tier, (unsigned)n, c);
            if (n == 0u && ti >= 1) break;
        }
    }
    if (code == 803 && hcap && !hcap->got_music_u && buf && buf[0]) {
        /* Backup: if a proxy or API revision puts cookies inside JSON body. */
        char *ck_val = mp_asset_alloc_psram(4096u);
        if (ck_val) {
            if (mp_json_get_str(buf, "cookie", ck_val, 4096u)) {
                if (extract_cookie_bt(ck_val, "MUSIC_U", hcap->music_u, sizeof(hcap->music_u))) {
                    hcap->got_music_u = true;
                }
                if (!hcap->got_csrf &&
                    extract_cookie_bt(ck_val, "__csrf", hcap->csrf, sizeof(hcap->csrf))) {
                    hcap->got_csrf = true;
                }
            }
            wipe_mem(ck_val, 4096u);
            mp_asset_free(ck_val);
        }
    }
    if (code == 803 && (!hcap || !hcap->got_music_u)) {
        ESP_LOGW(TAG, "QR 803 missing MUSIC_U (tier=%u resp=%u sc=%u)",
                 (unsigned)ok_tier, (unsigned)resp_len,
                 (unsigned)(hcap ? hcap->set_cookie_len : 0u));
    } else if (code != 801 && code != -1) {
        ESP_LOGW(TAG, "QR poll state code=%d tier=%u got_u=%d sc=%u resp=%u",
                 code, (unsigned)ok_tier, (int)(hcap && hcap->got_music_u),
                 (unsigned)(hcap ? hcap->set_cookie_len : 0u), (unsigned)resp_len);
    }
    bool load_pl = false;
    if (epoch == atomic_load(&s_qr_epoch) && code == 803 && hcap && hcap->got_music_u) {
        const char *csrf_val = hcap->got_csrf ? hcap->csrf : "";
        uint64_t uid = 0u;
        char anick[MP_NCM_NICK_CAP] = {0};
        if (fetch_account(hcap->music_u, csrf_val, anick, sizeof(anick), &uid) && anick[0]) {
            copy_str(nick, sizeof(nick), anick);
        }
        if (!nick[0]) copy_str(nick, sizeof(nick), "网易云用户");
        bool saved = nvs_save_session(hcap->music_u, csrf_val, nick, uid);
        ncm_lock();
        if (s_ctx && epoch == atomic_load(&s_qr_epoch)) {
            copy_str(s_ctx->music_u, sizeof(s_ctx->music_u), hcap->music_u);
            copy_str(s_ctx->csrf, sizeof(s_ctx->csrf), csrf_val);
            s_ctx->uid = uid;
            s_ctx->st.logged_in = true;
            copy_str(s_ctx->st.nickname, sizeof(s_ctx->st.nickname), nick);
            s_ctx->qr_active = false;
            s_ctx->st.qr_state = MP_NCM_QR_SUCCESS;
            s_ctx->st.qr_url[0] = '\0';
            s_ctx->qr_key[0] = '\0';
            copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg),
                     saved ? "网易云登录成功" : "已登录，重启后需重扫");
            load_pl = true;
        }
        ncm_unlock();
        ESP_LOGW(TAG, "NetEase bound saved=%d", (int)saved);
    } else if (epoch == atomic_load(&s_qr_epoch) &&
               (code == 802 || code == 800 || code == 8821 || code == -462 ||
                (code == 803 && (!hcap || !hcap->got_music_u)))) {
        ncm_lock();
        if (s_ctx && epoch == atomic_load(&s_qr_epoch) && s_ctx->qr_active) {
            s_ctx->qr_tier = ok_tier;
            if (code == 802) {
                s_ctx->st.qr_state = MP_NCM_QR_WAIT_CONFIRM;
                if (nick[0]) copy_str(s_ctx->st.qr_hint, sizeof(s_ctx->st.qr_hint), nick);
            } else if (code == 800) {
                s_ctx->st.qr_state = MP_NCM_QR_EXPIRED;
            } else if (code == 8821 || code == -462) {
                s_ctx->st.qr_state = MP_NCM_QR_VERIFY;
                s_ctx->qr_key[0] = '\0';
            } else {
                s_ctx->st.qr_state = MP_NCM_QR_ERROR;
                copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "未收到登录凭据，请刷新");
            }
        }
        ncm_unlock();
    } else if (epoch == atomic_load(&s_qr_epoch) && code == 801) {
        ncm_lock();
        if (s_ctx && epoch == atomic_load(&s_qr_epoch) && s_ctx->qr_active) {
            s_ctx->qr_tier = ok_tier;
        }
        ncm_unlock();
    }
    if (hcap) wipe_mem(hcap, sizeof(*hcap));
    if (payload) wipe_mem(payload, 2560u);
    mp_asset_free(hcap);
    mp_asset_free(payload);
    mp_asset_free(buf);
    if (load_pl) do_load_playlists();
}

static bool service_qr(uint32_t *last_poll)
{
    int8_t req = 0;
    bool active = false;
    ncm_lock();
    if (s_ctx) {
        req = s_ctx->qr_req;
        s_ctx->qr_req = 0;
        active = s_ctx->qr_active;
    }
    ncm_unlock();
    if (req < 0) return false;
    if (req > 0) {
        qr_start_flow();
        *last_poll = now_ms();
        return true;
    }
    if (active && (uint32_t)(now_ms() - *last_poll) >= NCM_QR_POLL_MS) {
        qr_poll_once();
        *last_poll = now_ms();
        return true;
    }
    return false;
}

typedef struct {
    esp_http_client_handle_t http;
    char final_url[512];
    uint64_t byte_pos;
    uint64_t total_size;
    uint64_t skip_bytes;
    uint32_t resolved_ms;
} audio_http_t;

static void close_audio_http(audio_http_t *ah)
{
    if (ah->http) { esp_http_client_cleanup(ah->http); ah->http = NULL; }
}

static bool open_audio_http(audio_http_t *ah, const char *init_url, uint64_t resume_pos)
{
    close_audio_http(ah);
    char cur[512];
    copy_str(cur, sizeof(cur), init_url);
    for (int hop = 0; hop < NCM_MAX_REDIRECTS; ++hop) {
        if (!mp_ncm_validate_stream_url(cur, true)) return false;
        hdr_cap_t *hcap = mp_asset_alloc_psram(sizeof(*hcap));
        if (!hcap) return false;
        memset(hcap, 0, sizeof(*hcap));
        const bool is_https = !strncmp(cur, "https://", 8u);
        const esp_http_client_config_t cfg = {
            .url = cur,
            .method = HTTP_METHOD_GET,
            .timeout_ms = 3000,
            .user_agent = NCM_WEB_UA,
            .disable_auto_redirect = true,
            .crt_bundle_attach = is_https ? esp_crt_bundle_attach : NULL,
            .event_handler = on_http_evt,
            .user_data = hcap,
            .buffer_size = 8192,
            .buffer_size_tx = 2048,
        };
        esp_http_client_handle_t http = esp_http_client_init(&cfg);
        if (!http) { mp_asset_free(hcap); return false; }
        (void)esp_http_client_set_header(http, "Referer", NCM_REF);
        (void)esp_http_client_set_header(http, "Accept-Encoding", "identity");
        if (resume_pos > 0u) {
            char rhdr[48];
            snprintf(rhdr, sizeof(rhdr), "bytes=%" PRIu64 "-", resume_pos);
            (void)esp_http_client_set_header(http, "Range", rhdr);
        }
        esp_err_t err = esp_http_client_open(http, 0);
        int64_t clen = (err == ESP_OK) ? esp_http_client_fetch_headers(http) : -1;
        int code = (err == ESP_OK) ? esp_http_client_get_status_code(http) : -1;
        if (err == ESP_OK && clen >= 0 && (code == 200 || code == 206)) {
            uint64_t skip = 0u, total = ah->total_size;
            bool ok_range = true;
            if (resume_pos > 0u) {
                if (code == 206) {
                    mp_ncm_range_t r;
                    ok_range = hcap->got_range && mp_ncm_parse_content_range(hcap->content_range, &r) &&
                               mp_ncm_range_matches(r, resume_pos, total, clen);
                    if (ok_range) total = r.size;
                } else {
                    skip = resume_pos;
                    if (clen > 0) total = (uint64_t)clen;
                }
            } else if (clen > 0) {
                total = (uint64_t)clen;
            }
            if (ok_range) {
                esp_http_client_set_user_data(http, NULL);
                ah->http = http;
                copy_str(ah->final_url, sizeof(ah->final_url), cur);
                ah->byte_pos = resume_pos;
                ah->total_size = total;
                ah->skip_bytes = skip;
                mp_asset_free(hcap);
                return true;
            }
        }
        bool redir = (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) &&
                     hcap->got_location;
        if (redir) copy_str(cur, sizeof(cur), hcap->location);
        esp_http_client_cleanup(http);
        mp_asset_free(hcap);
        if (!redir) {
            ESP_LOGW(TAG, "open_audio_http fail code=%d clen=%lld hop=%d url=%.72s",
                     code, (long long)clen, hop, cur);
            return false;
        }
    }
    return false;
}

static int read_audio_bytes(audio_http_t *ah, uint8_t *dst, size_t max_bytes)
{
    if (!ah->http || !max_bytes) return -1;
    while (ah->skip_bytes > 0u) {
        char sink[512];
        size_t w = ah->skip_bytes < sizeof(sink) ? (size_t)ah->skip_bytes : sizeof(sink);
        int n = esp_http_client_read(ah->http, sink, (int)w);
        if (n <= 0) return n;
        ah->skip_bytes -= (size_t)n;
    }
    int n = esp_http_client_read(ah->http, (char *)dst, (int)max_bytes);
    if (n > 0) ah->byte_pos += (size_t)n;
    return n;
}

static bool write_all_16k(const int16_t *pcm, size_t frames, uint32_t seq, uint32_t *last_qr_poll)
{
    size_t off = 0u;
    while (off < frames && atomic_load(&s_started) &&
           atomic_load(&s_cmd_seq) == seq && atomic_load(&s_ncm_stream_owned)) {
        bool paused = false;
        ncm_lock();
        if (s_ctx) paused = s_ctx->paused;
        ncm_unlock();
        if (paused) {
            if (atomic_load(&s_ncm_stream_owned) && s_audio) mp_audio_stream_set_paused(s_audio, true);
            (void)service_qr(last_qr_poll);
            vTaskDelay(pdMS_TO_TICKS(25));
            continue;
        }
        size_t w = mp_audio_stream_write_resample(s_audio, pcm + off, frames - off, 16000u, 1u);
        if (w == 0u) {
            if (mp_audio_stream_buffered(s_audio) == 0u) return false;
            vTaskDelay(pdMS_TO_TICKS(12));
        } else {
            off += w;
        }
    }
    return off == frames;
}

typedef enum { STRM_EOF = 0, STRM_ABORTED, STRM_ERR } strm_rc_t;

/* Lock-free SPSC PSRAM MP3 byte ring shared between mp_ncm_rx (network producer)
 * and mp_ncm (local MP3 decoder consumer). Refcounted so track switches abort in
 * 0 ms without risking UAF if the old socket read is mid-timeout. */
typedef struct {
    audio_http_t ah;
    uint8_t *ring;
    uint32_t cap;
    atomic_uint rd;
    atomic_uint wr;
    atomic_bool stop;
    atomic_bool eof;
    atomic_bool err;
    atomic_bool done;
    atomic_int refs;
    atomic_uint rx_bytes;
    atomic_uint reconnects;
    uint64_t track_id;
    uint32_t seq;
} ncm_rx_job_t;

static void ncm_rx_job_release(ncm_rx_job_t *job)
{
    if (!job) return;
    if (atomic_fetch_sub(&job->refs, 1) == 1) {
        close_audio_http(&job->ah);
        mp_asset_free(job->ring);
        mp_asset_free(job);
    }
}

static uint32_t ncm_ring_used(const ncm_rx_job_t *job)
{
    uint32_t rd = atomic_load_explicit(&job->rd, memory_order_acquire);
    uint32_t wr = atomic_load_explicit(&job->wr, memory_order_acquire);
    return (wr >= rd) ? (wr - rd) : (job->cap - rd + wr);
}

static size_t ncm_ring_pop(ncm_rx_job_t *job, uint8_t *dst, size_t max_bytes)
{
    if (!job || !dst || !max_bytes) return 0u;
    uint32_t rd = atomic_load_explicit(&job->rd, memory_order_relaxed);
    uint32_t wr = atomic_load_explicit(&job->wr, memory_order_acquire);
    uint32_t avail = (wr >= rd) ? (wr - rd) : (job->cap - rd + wr);
    if (!avail) return 0u;
    size_t take = (avail < max_bytes) ? (size_t)avail : max_bytes;
    uint32_t first = job->cap - rd;
    if ((size_t)first > take) first = (uint32_t)take;
    memcpy(dst, job->ring + rd, first);
    rd += first;
    if (rd >= job->cap) rd = 0u;
    size_t rem = take - (size_t)first;
    if (rem > 0u) {
        memcpy(dst + first, job->ring, rem);
        rd = (uint32_t)rem;
    }
    atomic_store_explicit(&job->rd, rd, memory_order_release);
    return take;
}

static void ncm_rx_task(void *arg)
{
    ncm_rx_job_t *job = (ncm_rx_job_t *)arg;
    unsigned retries = 0u;
    bool refreshed = false;

    while (!atomic_load_explicit(&job->stop, memory_order_acquire) &&
           atomic_load(&s_started) && atomic_load(&s_cmd_seq) == job->seq) {
        uint32_t rd = atomic_load_explicit(&job->rd, memory_order_acquire);
        uint32_t wr = atomic_load_explicit(&job->wr, memory_order_relaxed);
        uint32_t used = (wr >= rd) ? (wr - rd) : (job->cap - rd + wr);
        uint32_t free_sp = (job->cap - 1u) - used;
        if (free_sp < 4096u) {
            vTaskDelay(pdMS_TO_TICKS(15));
            continue;
        }
        uint32_t contig = job->cap - wr;
        size_t want = free_sp < contig ? (size_t)free_sp : (size_t)contig;
        if (want > 4096u) want = 4096u;
        int n = read_audio_bytes(&job->ah, job->ring + wr, want);
        if (n > 0) {
            wr += (uint32_t)n;
            if (wr >= job->cap) wr -= job->cap;
            atomic_store_explicit(&job->wr, wr, memory_order_release);
            atomic_fetch_add_explicit(&job->rx_bytes, (uint32_t)n, memory_order_relaxed);
            retries = 0u;
            continue;
        }
        if (atomic_load_explicit(&job->stop, memory_order_acquire) ||
            !atomic_load(&s_started) || atomic_load(&s_cmd_seq) != job->seq) {
            break;
        }
        bool complete = (job->ah.total_size > 0u && job->ah.byte_pos >= job->ah.total_size) ||
                        (n == 0 && job->ah.total_size == 0u && job->ah.byte_pos > 0u);
        if (complete) {
            atomic_store_explicit(&job->eof, true, memory_order_release);
            break;
        }
        if (retries < NCM_MAX_RECONNECTS && atomic_load(&s_online)) {
            retries++;
            atomic_fetch_add_explicit(&job->reconnects, 1u, memory_order_relaxed);
            ESP_LOGW(TAG, "stream reconnect #%u pos=%" PRIu64 "/%" PRIu64 " ring=%luB",
                     retries, job->ah.byte_pos, job->ah.total_size,
                     (unsigned long)ncm_ring_used(job));
            close_audio_http(&job->ah);
            for (unsigned w = 0u; w < 8u * retries; ++w) {
                if (atomic_load_explicit(&job->stop, memory_order_acquire) ||
                    atomic_load(&s_cmd_seq) != job->seq) {
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(25));
            }
            if (atomic_load_explicit(&job->stop, memory_order_acquire) ||
                atomic_load(&s_cmd_seq) != job->seq) {
                break;
            }
            if ((!refreshed && (uint32_t)(now_ms() - job->ah.resolved_ms) >= NCM_LINK_TTL_MS) ||
                retries >= 3u) {
                char *fresh = mp_asset_alloc_psram(512u);
                if (fresh && resolve_track_url(job->track_id, fresh, 512u, NULL, NULL)) {
                    copy_str(job->ah.final_url, sizeof(job->ah.final_url), fresh);
                    job->ah.resolved_ms = now_ms();
                    refreshed = true;
                }
                mp_asset_free(fresh);
            }
            if (open_audio_http(&job->ah, job->ah.final_url, job->ah.byte_pos)) continue;
        }
        atomic_store_explicit(&job->err, true, memory_order_release);
        atomic_store_explicit(&job->eof, true, memory_order_release);
        break;
    }

    close_audio_http(&job->ah);
    atomic_store_explicit(&job->done, true, memory_order_release);
    ncm_rx_job_release(job);
    vTaskDeleteWithCaps(NULL);
}

static strm_rc_t stream_track_mp3(const char *url, uint64_t track_id, uint32_t dur_ms,
                                  uint32_t resolved_ms, uint32_t seq, uint32_t *last_qr_poll)
{
    mosaico_board_network_realtime_lease_t lease = mosaico_board_network_realtime_lease_acquire();
    ncm_rx_job_t *job = mp_asset_alloc_psram(sizeof(*job));
    uint8_t *in_buf = mp_asset_alloc_psram(NCM_MP3_IN_BUF);
    uint8_t *pcm_buf = mp_asset_alloc_psram(NCM_PCM_OUT_BUF);
    int16_t *mono_buf = mp_asset_alloc_psram(2048u * sizeof(int16_t));
    void *dec = NULL;
    strm_rc_t rc = STRM_ERR;
    bool stream_owned = false;
    bool rx_spawned = false;

    if (!job || !in_buf || !pcm_buf || !mono_buf || !s_audio) goto cleanup;
    memset(job, 0, sizeof(*job));
    job->ring = mp_asset_alloc_psram(NCM_BYTE_RING_CAP);
    if (!job->ring) goto cleanup;
    job->cap = NCM_BYTE_RING_CAP;
    job->track_id = track_id;
    job->seq = seq;
    atomic_init(&job->rd, 0u);
    atomic_init(&job->wr, 0u);
    atomic_init(&job->stop, false);
    atomic_init(&job->eof, false);
    atomic_init(&job->err, false);
    atomic_init(&job->done, false);
    atomic_init(&job->refs, 1);
    atomic_init(&job->rx_bytes, 0u);
    atomic_init(&job->reconnects, 0u);

    if (atomic_load(&s_cmd_seq) != seq || !atomic_load(&s_started)) {
        rc = STRM_ABORTED;
        goto cleanup;
    }
    mp_radio_net_stop_play();
    if (!open_audio_http(&job->ah, url, 0u)) {
        goto cleanup;
    }
    ncm_lock();
    if (s_audio && atomic_load(&s_started) && atomic_load(&s_cmd_seq) == seq) {
        stream_owned = mp_audio_stream_open(s_audio, NCM_PCM_RING_SAMP, NCM_PCM_PREBUF);
        if (stream_owned) atomic_store(&s_ncm_stream_owned, true);
    }
    ncm_unlock();
    if (!stream_owned) {
        rc = (atomic_load(&s_cmd_seq) != seq) ? STRM_ABORTED : STRM_ERR;
        goto cleanup;
    }
    if (esp_mp3_dec_open(NULL, 0, &dec) != ESP_AUDIO_ERR_OK) {
        goto cleanup;
    }
    job->ah.resolved_ms = resolved_ms;

    /* Spawn decoupled network reader on Core 0 Prio 5 so socket stalls / reconnects
     * NEVER pause local MP3 decoding while up to 256 KiB (~16 s) sits in PSRAM. */
    atomic_store(&job->refs, 2);
    if (xTaskCreatePinnedToCoreWithCaps(ncm_rx_task, "mp_ncm_rx", 10240u, job, 5, NULL, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&job->refs, 1);
        goto cleanup;
    }
    rx_spawned = true;

    size_t in_head = 0u, in_tail = 0u, skip_left = 0u;
    bool id3_done = false;
    unsigned bad_frames = 0u;
    uint32_t cur_sr = 44100u, last_lrc_ms = 0u;
    uint8_t cur_ch = 2u;
    uint64_t played_16k = 0u;
    int64_t stat_t0 = esp_timer_get_time();
    uint32_t stat_dec_us = 0u, stat_rs_us = 0u, stat_wr_us = 0u, stat_f = 0u, stat_rx_prev = 0u;
    mp_ncm_resampler_t rs;
    memset(&rs, 0, sizeof(rs));

    while (atomic_load(&s_started) && atomic_load(&s_cmd_seq) == seq) {
        bool paused = false, do_like = false;
        ncm_lock();
        if (s_ctx) {
            paused = s_ctx->paused;
            do_like = s_ctx->like_req;
            s_ctx->like_req = false;
        }
        ncm_unlock();
        if (do_like && track_id) {
            char *lbuf = mp_asset_alloc_psram(512u);
            if (lbuf) {
                char lp[80];
                snprintf(lp, sizeof(lp), "{\"trackId\":%" PRIu64 ",\"like\":true,\"time\":3}", track_id);
                (void)ncm_weapi("/weapi/radio/like", lp, lbuf, 512u, false, 3000, NULL, NULL);
                mp_asset_free(lbuf);
            }
        }
        (void)service_qr(last_qr_poll);
        if (atomic_load(&s_cmd_seq) != seq || !atomic_load(&s_ncm_stream_owned)) { rc = STRM_ABORTED; break; }
        if (paused) {
            if (atomic_load(&s_ncm_stream_owned)) mp_audio_stream_set_paused(s_audio, true);
            vTaskDelay(pdMS_TO_TICKS(35));
            continue;
        }
        if (atomic_load(&s_ncm_stream_owned)) mp_audio_stream_set_paused(s_audio, false);

        /* Top up linear decode scratch buffer purely from the local PSRAM RX ring. */
        if (in_head == in_tail) {
            in_head = in_tail = 0u;
        } else if (NCM_MP3_IN_BUF - in_tail < 4096u && in_head > 0u) {
            size_t rem = in_tail - in_head;
            memmove(in_buf, in_buf + in_head, rem);
            in_head = 0u;
            in_tail = rem;
        }
        if (in_tail < NCM_MP3_IN_BUF) {
            size_t got = ncm_ring_pop(job, in_buf + in_tail, NCM_MP3_IN_BUF - in_tail);
            if (got > 0u) in_tail += got;
        }
        if (!id3_done && (in_tail - in_head) >= 10u) {
            id3_done = true;
            skip_left = mp_ncm_id3v2_size(in_buf + in_head, in_tail - in_head);
        }
        if (skip_left > 0u && in_tail > in_head) {
            size_t av = in_tail - in_head;
            size_t dr = skip_left < av ? skip_left : av;
            in_head += dr;
            skip_left -= dr;
            if (in_head == in_tail) in_head = in_tail = 0u;
            continue;
        }

        size_t in_len = in_tail - in_head;
        bool rx_eof = atomic_load_explicit(&job->eof, memory_order_acquire);
        if (in_len == 0u) {
            if (rx_eof && ncm_ring_used(job) == 0u) {
                rc = atomic_load_explicit(&job->err, memory_order_acquire) ? STRM_ERR : STRM_EOF;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (in_len < 2048u && !rx_eof && ncm_ring_used(job) == 0u) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        esp_audio_dec_in_raw_t raw = {.buffer = in_buf + in_head, .len = (uint32_t)in_len};
        esp_audio_dec_out_frame_t out = {.buffer = pcm_buf, .len = NCM_PCM_OUT_BUF};
        esp_audio_dec_info_t info;
        memset(&info, 0, sizeof(info));
        int64_t td0 = esp_timer_get_time();
        esp_audio_err_t derr = esp_mp3_dec_decode(dec, &raw, &out, &info);
        stat_dec_us += (uint32_t)(esp_timer_get_time() - td0);
        if (raw.consumed > in_len) raw.consumed = (uint32_t)in_len;
        if (raw.consumed) {
            in_head += raw.consumed;
            if (in_head == in_tail) in_head = in_tail = 0u;
        }
        if (derr != ESP_AUDIO_ERR_OK) {
            if (!raw.consumed) {
                size_t av = in_tail - in_head;
                if (derr == ESP_AUDIO_ERR_DATA_LACK && !rx_eof && av < NCM_MP3_IN_BUF) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                if (av > 0u) {
                    in_head = mp_ncm_find_mp3_sync(in_buf, in_tail, in_head + 1u);
                    if (in_head == in_tail) in_head = in_tail = 0u;
                }
            }
            if (++bad_frames > 128u) { rc = STRM_ERR; break; }
            continue;
        }
        if (!out.decoded_size && !raw.consumed) {
            if (rx_eof && ncm_ring_used(job) == 0u) {
                rc = atomic_load_explicit(&job->err, memory_order_acquire) ? STRM_ERR : STRM_EOF;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        bad_frames = 0u;
        if (info.sample_rate) cur_sr = info.sample_rate;
        if (info.channel == 1u || info.channel == 2u) cur_ch = (uint8_t)info.channel;
        if (!out.decoded_size) continue;

        const int16_t *samples = (const int16_t *)pcm_buf;
        size_t total_frames = out.decoded_size / ((size_t)cur_ch * sizeof(int16_t));
        size_t foff = 0u;
        while (foff < total_frames && atomic_load(&s_started) && atomic_load(&s_cmd_seq) == seq) {
            size_t consumed = 0u;
            int64_t trs0 = esp_timer_get_time();
            size_t wrote = mp_ncm_resample_16k(&rs, samples + foff * cur_ch, total_frames - foff,
                                               cur_ch, cur_sr, mono_buf, 2048u, &consumed);
            stat_rs_us += (uint32_t)(esp_timer_get_time() - trs0);
            foff += consumed;
            if (!wrote && !consumed) break;
            if (wrote > 0u) {
                int64_t twr0 = esp_timer_get_time();
                if (!write_all_16k(mono_buf, wrote, seq, last_qr_poll)) { rc = STRM_ABORTED; break; }
                stat_wr_us += (uint32_t)(esp_timer_get_time() - twr0);
                played_16k += wrote;
            }
        }
        stat_f++;
        uint32_t pos_ms = (uint32_t)(played_16k / 16u);
        uint32_t buf_s = mp_audio_stream_buffered(s_audio);
        uint32_t audible_ms = (pos_ms > buf_s / 16u) ? (pos_ms - buf_s / 16u) : 0u;
        int64_t tnow = esp_timer_get_time();
        if (tnow - stat_t0 >= 2000000LL) {
            uint32_t rx_now = atomic_load_explicit(&job->rx_bytes, memory_order_relaxed);
            uint32_t rx_delta = rx_now - stat_rx_prev;
            stat_rx_prev = rx_now;
            ESP_LOGD(TAG, "ncm2s pos=%lums pcm=%lu mp3=%luB sr=%lu f=%lu rx=%luB dec=%lums rs=%lums wr=%lums",
                     (unsigned long)audible_ms, (unsigned long)buf_s,
                     (unsigned long)ncm_ring_used(job), (unsigned long)cur_sr,
                     (unsigned long)stat_f, (unsigned long)rx_delta,
                     (unsigned long)(stat_dec_us / 1000u), (unsigned long)(stat_rs_us / 1000u),
                     (unsigned long)(stat_wr_us / 1000u));
            stat_t0 = tnow;
            stat_dec_us = stat_rs_us = stat_wr_us = stat_f = 0u;
        }
        bool playing = mp_audio_stream_is_playing(s_audio);
        uint16_t vu = mp_audio_stream_level(s_audio);
        ncm_lock();
        if (s_ctx && atomic_load(&s_cmd_seq) == seq && !s_ctx->paused) {
            s_ctx->st.play_state = playing ? MP_NCM_PLAYING : MP_NCM_BUFFERING;
            s_ctx->st.pos_ms = audible_ms;
            if (dur_ms) s_ctx->st.duration_ms = dur_ms;
            s_ctx->st.vu_level = vu;
            if ((uint32_t)(audible_ms - last_lrc_ms) >= 180u || last_lrc_ms == 0u) {
                last_lrc_ms = audible_ms + 1u;
                (void)mp_ncm_lyrics_window(&s_ctx->lrc, audible_ms,
                                           s_ctx->st.lyric_prev, sizeof(s_ctx->st.lyric_prev),
                                           s_ctx->st.lyric_cur, sizeof(s_ctx->st.lyric_cur),
                                           s_ctx->st.lyric_next, sizeof(s_ctx->st.lyric_next));
            }
        }
        ncm_unlock();
    }
    if (rc == STRM_EOF) {
        /* Let buffered tail drain smoothly before next track. */
        for (int i = 0; i < 120 && atomic_load(&s_cmd_seq) == seq && mp_audio_stream_buffered(s_audio) > 320u; ++i) {
            vTaskDelay(pdMS_TO_TICKS(35));
        }
    }
cleanup:
    if (dec) (void)esp_mp3_dec_close(dec);
    if (stream_owned) {
        ncm_lock();
        if (atomic_load(&s_cmd_seq) == seq) ncm_close_owned_stream_locked();
        ncm_unlock();
    }
    if (job) {
        atomic_store_explicit(&job->stop, true, memory_order_release);
        if (rx_spawned) {
            /* Wait briefly so normal exits reclaim the 256 KiB ring before the next track. */
            for (int w = 0; w < 20 && !atomic_load_explicit(&job->done, memory_order_acquire); ++w) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
        }
        ncm_rx_job_release(job);
    }
    mp_asset_free(in_buf);
    mp_asset_free(pcm_buf);
    mp_asset_free(mono_buf);
    if (lease != MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        (void)mosaico_board_network_realtime_lease_release(lease);
    }
    return rc;
}

static void worker_task(void *arg)
{
    (void)arg;
    uint32_t last_qr_poll = 0u;
    bool want_play = false;
    uint32_t play_seq = 0u;
    unsigned skips = 0u;

    while (atomic_load(&s_started)) {
        (void)service_qr(&last_qr_poll);

        ncm_cmd_t cmd = CMD_NONE;
        int carg = 0;
        uint32_t cseq = 0u;
        char cquery[64] = {0};
        ncm_lock();
        if (s_ctx && s_ctx->cmd != CMD_NONE) {
            cmd = s_ctx->cmd;
            s_ctx->cmd = CMD_NONE;
            carg = s_ctx->cmd_arg;
            cseq = s_ctx->cmd_seq;
            copy_str(cquery, sizeof(cquery), s_ctx->cmd_query);
        }
        ncm_unlock();

        if (cmd != CMD_NONE) {
            skips = 0u;
            if (cmd == CMD_LOGOUT) {
                want_play = false;
                (void)nvs_save_session(NULL, NULL, NULL, 0u);
                ncm_lock();
                ncm_close_owned_stream_locked();
                if (s_ctx) {
                    wipe_mem(s_ctx->music_u, sizeof(s_ctx->music_u));
                    wipe_mem(s_ctx->csrf, sizeof(s_ctx->csrf));
                    s_ctx->uid = 0u;
                    s_ctx->st.logged_in = false;
                    s_ctx->st.nickname[0] = '\0';
                    s_ctx->st.play_state = MP_NCM_IDLE;
                    if (!s_ctx->qr_active) s_ctx->st.qr_state = MP_NCM_QR_NONE;
                    s_ctx->st.is_fm = false;
                    s_ctx->st.is_trial = false;
                    s_ctx->st.liked = false;
                    s_ctx->st.pos_ms = 0u;
                    s_ctx->st.duration_ms = 0u;
                    s_ctx->st.vu_level = 0u;
                    s_ctx->st.active_playlist = -1;
                    s_ctx->st.active_track = -1;
                    s_ctx->st.title[0] = '\0';
                    s_ctx->st.artist[0] = '\0';
                    s_ctx->st.source_name[0] = '\0';
                    s_ctx->st.lyric_prev[0] = '\0';
                    s_ctx->st.lyric_cur[0] = '\0';
                    s_ctx->st.lyric_next[0] = '\0';
                    s_ctx->st.status_msg[0] = '\0';
                    s_ctx->track_count = 0u;
                    s_ctx->st.track_count = 0u;
                    clear_cover_locked(s_ctx);
                    fill_default_charts_locked(s_ctx);
                }
                ncm_unlock();
            } else if (cmd == CMD_STOP_PLAY) {
                want_play = false;
                ncm_lock();
                ncm_close_owned_stream_locked();
                if (s_ctx) {
                    s_ctx->paused = false;
                    s_ctx->st.play_state = MP_NCM_IDLE;
                    s_ctx->st.vu_level = 0u;
                }
                ncm_unlock();
            } else if (cmd == CMD_PLAY_TRACK) {
                play_seq = cseq;
                ncm_lock();
                if (s_ctx && carg >= 0 && (uint8_t)carg < s_ctx->track_count) {
                    s_ctx->st.active_track = (int16_t)carg;
                    s_ctx->paused = false;
                    want_play = true;
                }
                ncm_unlock();
            } else if (cmd == CMD_PLAY_FM) {
                play_seq = cseq;
                want_play = do_load_fm_tracks(true);
                if (!want_play) {
                    ncm_lock();
                    if (s_ctx) {
                        s_ctx->st.play_state = MP_NCM_ERR;
                        copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "获取私人 FM 失败");
                    }
                    ncm_unlock();
                }
            } else if (cmd == CMD_PLAY_QUERY) {
                play_seq = cseq;
                want_play = do_load_search_tracks(cquery);
                if (!want_play) {
                    ncm_lock();
                    if (s_ctx) {
                        s_ctx->st.play_state = MP_NCM_ERR;
                        copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "未找到匹配歌曲");
                    }
                    ncm_unlock();
                }
            } else if (cmd == CMD_NEXT || cmd == CMD_PREV) {
                play_seq = cseq;
                bool refetch_fm = false;
                ncm_lock();
                if (s_ctx && s_ctx->track_count > 0u) {
                    s_ctx->paused = false;
                    if (cmd == CMD_NEXT) {
                        if (s_ctx->st.active_track + 1 < (int)s_ctx->track_count) {
                            s_ctx->st.active_track++;
                            want_play = true;
                        } else if (s_ctx->st.is_fm) {
                            refetch_fm = true;
                        } else {
                            s_ctx->st.active_track = 0;
                            want_play = true;
                        }
                    } else {
                        s_ctx->st.active_track = (s_ctx->st.active_track > 0)
                                                     ? (int16_t)(s_ctx->st.active_track - 1)
                                                     : (int16_t)(s_ctx->track_count - 1);
                        want_play = true;
                    }
                }
                ncm_unlock();
                if (refetch_fm) {
                    want_play = do_load_fm_tracks(false);
                }
            }
            continue;
        }

        if (want_play && atomic_load(&s_cmd_seq) == play_seq) {
            mp_ncm_track_t tr;
            memset(&tr, 0, sizeof(tr));
            ncm_lock();
            if (s_ctx && s_ctx->track_count > 0u) {
                int idx = s_ctx->st.active_track;
                if (idx < 0 || idx >= (int)s_ctx->track_count) idx = 0;
                tr = s_ctx->tracks[idx];
                s_ctx->current_track_id = tr.id;
                copy_str(s_ctx->st.title, sizeof(s_ctx->st.title), tr.title);
                copy_str(s_ctx->st.artist, sizeof(s_ctx->st.artist), tr.artist);
                s_ctx->st.play_state = MP_NCM_BUFFERING;
                s_ctx->st.pos_ms = 0u;
                s_ctx->st.duration_ms = tr.duration_ms;
                s_ctx->st.is_trial = false;
                s_ctx->st.liked = false;
                s_ctx->st.status_msg[0] = '\0';
            }
            ncm_unlock();

            char *url = mp_asset_alloc_psram(512u);
            bool trial = false, ok = false;
            uint32_t dur = tr.duration_ms;
            uint32_t res_ms = now_ms();
            if (url && tr.id && atomic_load(&s_online)) {
                ok = resolve_track_url(tr.id, url, 512u, &trial, &dur);
                res_ms = now_ms();
            }
            if (!ok) {
                mp_asset_free(url);
                if (++skips >= NCM_MAX_SKIPS || !atomic_load(&s_online)) {
                    want_play = false;
                    ncm_lock();
                    if (s_ctx) {
                        s_ctx->st.play_state = MP_NCM_ERR;
                        copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg),
                                 atomic_load(&s_online) ? "无版权或需扫码 VIP" : "请先连接 Wi-Fi");
                    }
                    ncm_unlock();
                } else {
                    ncm_lock();
                    if (s_ctx && atomic_load(&s_cmd_seq) == play_seq) {
                        s_ctx->cmd = CMD_NEXT;
                        s_ctx->cmd_seq = play_seq;
                    }
                    ncm_unlock();
                }
                continue;
            }
            if (!dur) dur = tr.duration_ms;
            ncm_lock();
            if (s_ctx) {
                s_ctx->st.is_trial = trial;
                s_ctx->st.duration_ms = dur;
                if (trial) copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "试听片段");
            }
            ncm_unlock();
            if (atomic_load(&s_cmd_seq) == play_seq) fetch_track_lyrics(tr.id, tr.title, tr.artist);
            if (atomic_load(&s_cmd_seq) == play_seq) fetch_track_cover(tr.id, tr.cover_url, play_seq);
            strm_rc_t rc = (atomic_load(&s_cmd_seq) == play_seq)
                               ? stream_track_mp3(url, tr.id, dur, res_ms, play_seq, &last_qr_poll)
                               : STRM_ABORTED;
            mp_asset_free(url);
            if (rc == STRM_ABORTED) continue;
            if (rc == STRM_EOF) {
                skips = 0u;
                ncm_lock();
                if (s_ctx && atomic_load(&s_cmd_seq) == play_seq) {
                    s_ctx->cmd = CMD_NEXT;
                    s_ctx->cmd_seq = play_seq;
                }
                ncm_unlock();
            } else if (++skips >= NCM_MAX_SKIPS) {
                want_play = false;
                ncm_lock();
                if (s_ctx) {
                    s_ctx->st.play_state = MP_NCM_ERR;
                    copy_str(s_ctx->st.status_msg, sizeof(s_ctx->st.status_msg), "播放中断，请重试");
                }
                ncm_unlock();
            } else {
                ncm_lock();
                if (s_ctx && atomic_load(&s_cmd_seq) == play_seq) {
                    s_ctx->cmd = CMD_NEXT;
                    s_ctx->cmd_seq = play_seq;
                }
                ncm_unlock();
            }
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    atomic_store(&s_worker_running, false);
    vTaskDeleteWithCaps(NULL);
}

static void browse_worker(void *arg)
{
    (void)arg;
    unsigned idle = 0u;
    while (atomic_load(&s_started)) {
        bool do_pl = false, do_tr = false;
        int tr_idx = -1;
        uint32_t tr_ep = 0u;
        ncm_lock();
        if (s_ctx) {
            if (s_ctx->browse_pl_req) {
                do_pl = true;
                s_ctx->browse_pl_req = false;
            }
            if (s_ctx->browse_tr_req) {
                do_tr = true;
                tr_idx = s_ctx->browse_tr_idx;
                tr_ep = s_ctx->browse_tr_epoch;
                s_ctx->browse_tr_req = false;
            }
        }
        ncm_unlock();
        if (do_pl) {
            do_load_playlists();
            idle = 0u;
        }
        if (do_tr) {
            (void)do_load_playlist_tracks(tr_idx, tr_ep);
            idle = 0u;
        }
        if (!do_pl && !do_tr) {
            if (++idle >= 300u) {
                ncm_lock();
                if (!s_ctx || (!s_ctx->browse_pl_req && !s_ctx->browse_tr_req)) {
                    atomic_store(&s_browse_running, false);
                    ncm_unlock();
                    vTaskDeleteWithCaps(NULL);
                    return;
                }
                ncm_unlock();
                idle = 0u;
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
    atomic_store(&s_browse_running, false);
    vTaskDeleteWithCaps(NULL);
}

static void ensure_browse_worker(void)
{
    if (!atomic_load(&s_started)) return;
    if (!atomic_exchange(&s_browse_running, true)) {
        /* Concurrent playlist/track loader on Core 0 Prio 4: never blocks or starves
         * active MP3 playback (mp_ncm Prio 5, mosaico_paudio Prio 6). */
        if (xTaskCreatePinnedToCoreWithCaps(browse_worker, "mp_ncm_br", 16384, NULL, 4, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            atomic_store(&s_browse_running, false);
        }
    }
}

static void ensure_worker(void)
{
    if (!atomic_load(&s_started)) return;
    if (!atomic_exchange(&s_worker_running, true)) {
        /* Pin to Core 0 at Prio 5: off Core 1 (no contention with GSP vinyl render),
         * below mosaico_paudio (Prio 6, Core 0) & Wi-Fi/LWIP (Prio 18-23). */
        if (xTaskCreatePinnedToCoreWithCaps(worker_task, "mp_ncm", 20480, NULL, 5, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            atomic_store(&s_worker_running, false);
        }
    }
}
#endif

void mp_netease_net_init(mp_audio_t *audio)
{
    s_audio = audio;
    atomic_store(&s_started, true);
    atomic_store(&s_ncm_stream_owned, false);
    ncm_lock();
    if (!s_ctx) {
        s_ctx = mp_asset_alloc_psram(sizeof(*s_ctx));
        if (s_ctx) {
            memset(s_ctx, 0, sizeof(*s_ctx));
            s_ctx->st.active_playlist = -1;
            s_ctx->st.active_track = -1;
            fill_default_charts_locked(s_ctx);
#ifdef ESP_PLATFORM
            init_device_id(s_ctx->device_id);
            nvs_load_locked(s_ctx);
#endif
        }
    }
    ncm_unlock();
}

void mp_netease_net_stop(void)
{
    atomic_store(&s_started, false);
    atomic_fetch_add(&s_cmd_seq, 1u);
    atomic_fetch_add(&s_qr_epoch, 1u);
#ifdef ESP_PLATFORM
    for (int i = 0; i < 60 && (atomic_load(&s_worker_running) || atomic_load(&s_browse_running)); ++i) {
        vTaskDelay(pdMS_TO_TICKS(25));
    }
#endif
    ncm_lock();
    ncm_close_owned_stream_locked();
    if (s_ctx) {
        mp_asset_free(s_ctx->lrc_entries);
        mp_asset_free(s_ctx->lrc_pool);
        mp_asset_free(s_ctx->cover_px);
        wipe_mem(s_ctx->music_u, sizeof(s_ctx->music_u));
        wipe_mem(s_ctx->csrf, sizeof(s_ctx->csrf));
        mp_asset_free(s_ctx);
        s_ctx = NULL;
    }
    ncm_unlock();
}

void mp_netease_net_set_online(bool online) { atomic_store(&s_online, online); }

void mp_netease_net_snapshot(mp_ncm_snapshot_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    ncm_lock();
    if (s_ctx) *out = s_ctx->st;
    ncm_unlock();
}

bool mp_netease_net_copy_cover(uint16_t *dst_px, size_t max_pix, int *out_w, int *out_h, uint32_t *out_gen)
{
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    bool ok = false;
    ncm_lock();
    if (s_ctx) {
        if (out_gen) *out_gen = s_ctx->st.cover_gen;
        if (s_ctx->cover_px && s_ctx->cover_w > 0 && s_ctx->cover_h > 0) {
            size_t npix = (size_t)s_ctx->cover_w * (size_t)s_ctx->cover_h;
            if (dst_px && npix <= max_pix) {
                memcpy(dst_px, s_ctx->cover_px, npix * sizeof(uint16_t));
                if (out_w) *out_w = s_ctx->cover_w;
                if (out_h) *out_h = s_ctx->cover_h;
                ok = true;
            }
        }
    }
    ncm_unlock();
    return ok;
}

size_t mp_netease_net_get_playlists(mp_ncm_playlist_t *out, size_t max_out)
{
    if (!out || !max_out) return 0u;
    size_t n = 0u;
    ncm_lock();
    if (s_ctx) {
        n = s_ctx->playlist_count < max_out ? s_ctx->playlist_count : max_out;
        if (n) memcpy(out, s_ctx->playlists, n * sizeof(mp_ncm_playlist_t));
    }
    ncm_unlock();
    return n;
}

size_t mp_netease_net_get_tracks(mp_ncm_track_t *out, size_t max_out)
{
    if (!out || !max_out) return 0u;
    size_t n = 0u;
    ncm_lock();
    if (s_ctx) {
        n = s_ctx->track_count < max_out ? s_ctx->track_count : max_out;
        if (n) memcpy(out, s_ctx->tracks, n * sizeof(mp_ncm_track_t));
    }
    ncm_unlock();
    return n;
}

void mp_netease_net_qr_start(void)
{
    atomic_fetch_add(&s_qr_epoch, 1u);
    ncm_lock();
    if (s_ctx) {
        s_ctx->qr_active = true;
        s_ctx->qr_req = 1;
        s_ctx->qr_key[0] = '\0';
        s_ctx->st.qr_url[0] = '\0';
        s_ctx->st.qr_hint[0] = '\0';
        s_ctx->st.qr_state = MP_NCM_QR_LOADING;
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_qr_stop(void)
{
    atomic_fetch_add(&s_qr_epoch, 1u);
    ncm_lock();
    if (s_ctx) {
        s_ctx->qr_active = false;
        s_ctx->qr_req = -1;
        s_ctx->qr_key[0] = '\0';
        if (s_ctx->st.qr_state != MP_NCM_QR_SUCCESS) s_ctx->st.qr_state = MP_NCM_QR_NONE;
    }
    ncm_unlock();
}

void mp_netease_net_logout(void)
{
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    atomic_fetch_add(&s_qr_epoch, 1u);
    ncm_lock();
    if (s_ctx) {
        s_ctx->qr_active = false;
        s_ctx->qr_req = -1;
#ifdef ESP_PLATFORM
        s_ctx->st.logged_in = false;
        s_ctx->st.nickname[0] = '\0';
        s_ctx->cmd = CMD_LOGOUT;
        s_ctx->cmd_seq = seq;
#else
        (void)seq;
        s_ctx->st.logged_in = false;
        s_ctx->st.nickname[0] = '\0';
        s_ctx->st.play_state = MP_NCM_IDLE;
        s_ctx->st.qr_state = MP_NCM_QR_NONE;
        s_ctx->st.is_fm = false;
        s_ctx->st.is_trial = false;
        s_ctx->st.liked = false;
        s_ctx->st.pos_ms = 0u;
        s_ctx->st.duration_ms = 0u;
        s_ctx->st.vu_level = 0u;
        s_ctx->st.active_playlist = -1;
        s_ctx->st.active_track = -1;
        s_ctx->st.title[0] = '\0';
        s_ctx->st.artist[0] = '\0';
        s_ctx->st.source_name[0] = '\0';
        s_ctx->st.lyric_prev[0] = '\0';
        s_ctx->st.lyric_cur[0] = '\0';
        s_ctx->st.lyric_next[0] = '\0';
        s_ctx->st.status_msg[0] = '\0';
        s_ctx->track_count = 0u;
        s_ctx->st.track_count = 0u;
        mp_asset_free(s_ctx->cover_px);
        s_ctx->cover_px = NULL;
        s_ctx->cover_w = s_ctx->cover_h = 0;
        s_ctx->st.cover_gen++;
        fill_default_charts_locked(s_ctx);
#endif
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_refresh_playlists(void)
{
    ncm_lock();
    if (s_ctx) {
#ifdef ESP_PLATFORM
        s_ctx->browse_pl_req = true;
        s_ctx->st.loading_lists = true;
#else
        s_ctx->st.loading_lists = false;
#endif
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_browse_worker();
#endif
}

void mp_netease_net_select_playlist(int playlist_idx)
{
    uint32_t ep = atomic_fetch_add(&s_browse_epoch, 1u) + 1u;
    ncm_lock();
    if (s_ctx && playlist_idx >= 0 && (uint8_t)playlist_idx < s_ctx->playlist_count) {
        s_ctx->st.active_playlist = (int16_t)playlist_idx;
#ifdef ESP_PLATFORM
        s_ctx->browse_tr_req = true;
        s_ctx->browse_tr_idx = playlist_idx;
        s_ctx->browse_tr_epoch = ep;
        s_ctx->st.loading_tracks = true;
#else
        (void)ep;
#endif
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_browse_worker();
#endif
}

void mp_netease_net_play_track(int track_idx)
{
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    mp_radio_net_stop_play();
    ncm_lock();
    if (s_ctx && track_idx >= 0 && (uint8_t)track_idx < s_ctx->track_count) {
        s_ctx->st.active_track = (int16_t)track_idx;
        s_ctx->paused = false;
        if (s_ctx->st.active_playlist >= 0 &&
            (uint8_t)s_ctx->st.active_playlist < s_ctx->playlist_count) {
            s_ctx->st.is_fm = false;
            copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name),
                     s_ctx->playlists[s_ctx->st.active_playlist].name);
        }
        copy_str(s_ctx->st.title, sizeof(s_ctx->st.title), s_ctx->tracks[track_idx].title);
        copy_str(s_ctx->st.artist, sizeof(s_ctx->st.artist), s_ctx->tracks[track_idx].artist);
        s_ctx->st.duration_ms = s_ctx->tracks[track_idx].duration_ms;
        s_ctx->st.play_state = MP_NCM_BUFFERING;
        s_ctx->cmd = CMD_PLAY_TRACK;
        s_ctx->cmd_arg = track_idx;
        s_ctx->cmd_seq = seq;
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_play_fm(void)
{
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    mp_radio_net_stop_play();
    ncm_lock();
    if (s_ctx) {
        s_ctx->paused = false;
        s_ctx->st.is_fm = true;
        s_ctx->st.play_state = MP_NCM_BUFFERING;
        copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name), "私人 FM");
        s_ctx->cmd = CMD_PLAY_FM;
        s_ctx->cmd_seq = seq;
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_play_query(const char *query)
{
    if (!query || !query[0]) return;
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    mp_radio_net_stop_play();
    ncm_lock();
    if (s_ctx) {
        s_ctx->paused = false;
        s_ctx->st.play_state = MP_NCM_BUFFERING;
        copy_str(s_ctx->cmd_query, sizeof(s_ctx->cmd_query), query);
        s_ctx->cmd = CMD_PLAY_QUERY;
        s_ctx->cmd_seq = seq;
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_next(void)
{
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    ncm_lock();
    if (s_ctx && s_ctx->track_count > 0u) {
        s_ctx->paused = false;
        s_ctx->cmd = CMD_NEXT;
        s_ctx->cmd_seq = seq;
#ifndef ESP_PLATFORM
        s_ctx->st.active_track = (int16_t)((s_ctx->st.active_track + 1) % s_ctx->track_count);
        copy_str(s_ctx->st.title, sizeof(s_ctx->st.title), s_ctx->tracks[s_ctx->st.active_track].title);
        copy_str(s_ctx->st.artist, sizeof(s_ctx->st.artist), s_ctx->tracks[s_ctx->st.active_track].artist);
#endif
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_prev(void)
{
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    ncm_lock();
    if (s_ctx && s_ctx->track_count > 0u) {
        s_ctx->paused = false;
        s_ctx->cmd = CMD_PREV;
        s_ctx->cmd_seq = seq;
#ifndef ESP_PLATFORM
        s_ctx->st.active_track = s_ctx->st.active_track > 0 ? (int16_t)(s_ctx->st.active_track - 1)
                                                            : (int16_t)(s_ctx->track_count - 1);
        copy_str(s_ctx->st.title, sizeof(s_ctx->st.title), s_ctx->tracks[s_ctx->st.active_track].title);
        copy_str(s_ctx->st.artist, sizeof(s_ctx->st.artist), s_ctx->tracks[s_ctx->st.active_track].artist);
#endif
    }
    ncm_unlock();
#ifdef ESP_PLATFORM
    ensure_worker();
#endif
}

void mp_netease_net_set_paused(bool paused)
{
    ncm_lock();
    if (s_ctx) {
        s_ctx->paused = paused;
        if (paused && (s_ctx->st.play_state == MP_NCM_PLAYING || s_ctx->st.play_state == MP_NCM_BUFFERING)) {
            s_ctx->st.play_state = MP_NCM_PAUSED;
        } else if (!paused && s_ctx->st.play_state == MP_NCM_PAUSED) {
            s_ctx->st.play_state = MP_NCM_PLAYING;
        }
    }
    if (atomic_load(&s_ncm_stream_owned) && s_audio) mp_audio_stream_set_paused(s_audio, paused);
    ncm_unlock();
}

void mp_netease_net_toggle_pause(void)
{
    bool p = false;
    ncm_lock();
    if (s_ctx) p = !s_ctx->paused;
    ncm_unlock();
    mp_netease_net_set_paused(p);
}

void mp_netease_net_stop_play(void)
{
    uint32_t seq = atomic_fetch_add(&s_cmd_seq, 1u) + 1u;
    ncm_lock();
    ncm_close_owned_stream_locked();
    if (s_ctx) {
        s_ctx->paused = false;
        s_ctx->st.play_state = MP_NCM_IDLE;
        s_ctx->st.vu_level = 0u;
        s_ctx->cmd = CMD_STOP_PLAY;
        s_ctx->cmd_seq = seq;
    }
    ncm_unlock();
}

void mp_netease_net_like_current(void)
{
    ncm_lock();
    if (s_ctx && s_ctx->st.logged_in && s_ctx->current_track_id) {
        s_ctx->like_req = true;
        s_ctx->st.liked = true;
    }
    ncm_unlock();
}

#ifndef ESP_PLATFORM
void mp_netease_net_sim_set_login(bool logged_in, const char *nick)
{
    ncm_lock();
    if (s_ctx) {
        s_ctx->st.logged_in = logged_in;
        copy_str(s_ctx->st.nickname, sizeof(s_ctx->st.nickname), nick ? nick : "");
        if (logged_in) s_ctx->st.qr_state = MP_NCM_QR_SUCCESS;
    }
    ncm_unlock();
}

void mp_netease_net_sim_set_qr(mp_ncm_qr_state_t st, const char *url, const char *hint)
{
    ncm_lock();
    if (s_ctx) {
        s_ctx->st.qr_state = st;
        copy_str(s_ctx->st.qr_url, sizeof(s_ctx->st.qr_url), url ? url : "");
        copy_str(s_ctx->st.qr_hint, sizeof(s_ctx->st.qr_hint), hint ? hint : "");
        s_ctx->st.qr_seq++;
    }
    ncm_unlock();
}

void mp_netease_net_sim_set_tracks(const mp_ncm_track_t *tracks, size_t count, const char *src)
{
    ncm_lock();
    if (s_ctx) {
        if (count > MP_NCM_MAX_TRACKS) count = MP_NCM_MAX_TRACKS;
        if (count && tracks) memcpy(s_ctx->tracks, tracks, count * sizeof(mp_ncm_track_t));
        s_ctx->track_count = (uint8_t)count;
        s_ctx->st.track_count = (uint8_t)count;
        copy_str(s_ctx->st.source_name, sizeof(s_ctx->st.source_name), src ? src : "");
    }
    ncm_unlock();
}

void mp_netease_net_sim_set_playing(const char *title, const char *artist, const char *lyric,
                                    uint32_t pos_ms, uint32_t dur_ms, bool paused)
{
    ncm_lock();
    if (s_ctx) {
        s_ctx->paused = paused;
        s_ctx->st.play_state = paused ? MP_NCM_PAUSED : MP_NCM_PLAYING;
        copy_str(s_ctx->st.title, sizeof(s_ctx->st.title), title ? title : "");
        copy_str(s_ctx->st.artist, sizeof(s_ctx->st.artist), artist ? artist : "");
        copy_str(s_ctx->st.lyric_cur, sizeof(s_ctx->st.lyric_cur), lyric ? lyric : "");
        s_ctx->st.pos_ms = pos_ms;
        s_ctx->st.duration_ms = dur_ms;
    }
    ncm_unlock();
}

void mp_netease_net_sim_set_cover(const uint16_t *px, int w, int h)
{
    ncm_lock();
    if (s_ctx) {
        mp_asset_free(s_ctx->cover_px);
        s_ctx->cover_px = NULL;
        s_ctx->cover_w = s_ctx->cover_h = 0;
        if (px && w > 0 && h > 0 && (size_t)w * (size_t)h <= NCM_COVER_MAX_PIX) {
            size_t bytes = (size_t)w * (size_t)h * sizeof(uint16_t);
            s_ctx->cover_px = mp_asset_alloc_psram(bytes);
            if (s_ctx->cover_px) {
                memcpy(s_ctx->cover_px, px, bytes);
                s_ctx->cover_w = w;
                s_ctx->cover_h = h;
            }
        }
        s_ctx->st.cover_gen++;
    }
    ncm_unlock();
}
#endif
