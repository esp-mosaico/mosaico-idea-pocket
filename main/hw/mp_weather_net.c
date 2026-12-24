// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif

#include "mp_weather_net.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#define WX_PSRAM_BSS EXT_RAM_BSS_ATTR
#else
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#define WX_PSRAM_BSS
#endif

#define WX_RX_CAP          8192u
#define WX_URL_CAP         384u
#define WX_TTL_MS          (15u * 60u * 1000u)
#define WX_RETRY_MS        (30u * 1000u)
#define WX_HTTP_TIMEOUT_MS 6000
#define WX_TASK_STACK      8192u

/* ── WMO / Beaufort / UV helpers ────────────────────────────────────────── */

uint8_t mp_wx_wind_kmh_to_beaufort(float kmh)
{
    static const float k_thresh[12] = {
        1.0f, 6.0f, 12.0f, 20.0f, 29.0f, 39.0f,
        50.0f, 62.0f, 75.0f, 89.0f, 103.0f, 118.0f,
    };
    if (!(kmh >= 0.0f)) return 0u;
    for (uint8_t i = 0u; i < 12u; ++i) {
        if (kmh < k_thresh[i]) return i;
    }
    return 12u;
}

uint8_t mp_wx_uv_to_level(float uv)
{
    if (!(uv >= 2.0f)) return 0u;
    if (uv < 4.0f) return 1u;
    if (uv < 6.0f) return 2u;
    return 3u;
}

mp_wx_kind_t mp_wx_kind_for_wmo(uint8_t wmo, bool is_day)
{
    if (wmo == 0u) return is_day ? MP_WX_SUNNY : MP_WX_CLEAR_NIGHT;
    if (wmo == 1u || wmo == 2u) return is_day ? MP_WX_PARTLY : MP_WX_CLEAR_NIGHT;
    if (wmo == 3u || wmo == 45u || wmo == 48u) return MP_WX_CLOUDY;
    if (wmo == 80u || wmo == 81u || wmo == 82u) return is_day ? MP_WX_SHOWER_SUN : MP_WX_RAIN;
    return MP_WX_RAIN;
}

const char *mp_wx_cond_text(uint8_t wmo, bool is_day, bool en)
{
    switch (wmo) {
    case 0u:  return is_day ? (en ? "Clear" : "晴朗") : (en ? "Clear Night" : "晴夜");
    case 1u:  return is_day ? (en ? "Mainly Clear" : "晴转多云") : (en ? "Clear Night" : "晴夜");
    case 2u:  return en ? "Partly Cloudy" : "多云";
    case 3u:  return en ? "Overcast" : "多云";
    case 45u:
    case 48u: return en ? "Fog" : "大雾";
    case 51u:
    case 53u:
    case 55u:
    case 56u:
    case 57u:
    case 61u:
    case 66u: return en ? "Light Rain" : "小雨";
    case 63u:
    case 65u:
    case 67u: return en ? "Rain" : "大雨";
    case 71u:
    case 73u:
    case 75u:
    case 77u:
    case 85u:
    case 86u: return en ? "Snow" : (wmo <= 71u ? "小雪" : "大雪");
    case 80u:
    case 81u:
    case 82u: return en ? "Showers" : "阵雨";
    case 95u:
    case 96u:
    case 99u: return en ? "Storm" : "阵雨";
    default:  return en ? "Cloudy" : "多云";
    }
}

/* ── Minimal bounded pure-C JSON scanner ────────────────────────────────── */

static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

static const char *skip_str(const char *p, const char *end)
{
    if (p >= end || *p != '"') return NULL;
    ++p;
    while (p < end && *p != '"') {
        if (*p == '\\') {
            ++p;
            if (p >= end) return NULL;
        }
        ++p;
    }
    return (p < end && *p == '"') ? (p + 1) : NULL;
}

static const char *skip_val(const char *p, const char *end, int depth)
{
    if (depth > 8) return NULL;
    p = skip_ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return skip_str(p, end);
    if (*p == '{' || *p == '[') {
        char close = (*p == '{') ? '}' : ']';
        bool is_obj = (*p == '{');
        p = skip_ws(p + 1, end);
        if (p < end && *p == close) return p + 1;
        while (p < end) {
            if (is_obj) {
                p = skip_str(skip_ws(p, end), end);
                if (!p) return NULL;
                p = skip_ws(p, end);
                if (p >= end || *p != ':') return NULL;
                ++p;
            }
            p = skip_val(p, end, depth + 1);
            if (!p) return NULL;
            p = skip_ws(p, end);
            if (p >= end) return NULL;
            if (*p == close) return p + 1;
            if (*p != ',') return NULL;
            ++p;
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        ++p;
    }
    return p;
}

/* Find exact direct child key inside a JSON object [obj, obj_end). */
static const char *obj_find_value(const char *obj, const char *obj_end, const char *key,
                                  const char **val_end_out)
{
    size_t klen = strlen(key);
    const char *p = skip_ws(obj, obj_end);
    if (p >= obj_end || *p != '{') return NULL;
    p = skip_ws(p + 1, obj_end);
    if (p >= obj_end || *p == '}') return NULL;
    while (p < obj_end) {
        if (*p != '"') return NULL;
        const char *kb = p + 1;
        const char *ke_q = skip_str(p, obj_end);
        if (!ke_q) return NULL;
        size_t len = (size_t)((ke_q - 1) - kb);
        p = skip_ws(ke_q, obj_end);
        if (p >= obj_end || *p != ':') return NULL;
        const char *vb = skip_ws(p + 1, obj_end);
        const char *ve = skip_val(vb, obj_end, 1);
        if (!ve) return NULL;
        if (len == klen && memcmp(kb, key, klen) == 0) {
            if (val_end_out) *val_end_out = ve;
            return vb;
        }
        p = skip_ws(ve, obj_end);
        if (p >= obj_end) return NULL;
        if (*p == '}') return NULL;
        if (*p != ',') return NULL;
        p = skip_ws(p + 1, obj_end);
    }
    return NULL;
}

static bool parse_num_slice(const char *b, const char *e, double *out)
{
    b = skip_ws(b, e);
    if (b >= e || (*b != '-' && !isdigit((unsigned char)*b))) return false;
    char buf[40];
    size_t n = (size_t)(e - b);
    if (n >= sizeof(buf)) n = sizeof(buf) - 1u;
    memcpy(buf, b, n);
    buf[n] = '\0';
    char *tail = NULL;
    double v = strtod(buf, &tail);
    if (!tail || tail == buf || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool obj_get_num(const char *obj, const char *obj_end, const char *key, double *out)
{
    const char *ve = NULL;
    const char *vb = obj_find_value(obj, obj_end, key, &ve);
    return vb ? parse_num_slice(vb, ve, out) : false;
}

static size_t obj_get_num_array(const char *obj, const char *obj_end, const char *key,
                                float *out, bool *valid_mask, size_t cap)
{
    const char *ve = NULL;
    const char *vb = obj_find_value(obj, obj_end, key, &ve);
    if (!vb || *vb != '[') return 0u;
    const char *p = skip_ws(vb + 1, ve);
    size_t count = 0u;
    while (p < ve && *p != ']' && count < cap) {
        const char *ie = p;
        while (ie < ve && *ie != ',' && *ie != ']') ++ie;
        double v = 0.0;
        bool ok = parse_num_slice(p, ie, &v);
        out[count] = ok ? (float)v : 0.0f;
        if (valid_mask) valid_mask[count] = ok;
        ++count;
        if (ie >= ve || *ie == ']') break;
        p = skip_ws(ie + 1, ve);
    }
    return count;
}

static bool wx_coords_valid(float lat, float lon)
{
    return isfinite(lat) && isfinite(lon) &&
           lat >= -90.0f && lat <= 90.0f &&
           lon >= -180.0f && lon <= 180.0f;
}

static bool wx_coords_differ(float lat_a, float lon_a, float lat_b, float lon_b)
{
    if (fabsf(lat_a - lat_b) > 0.05f) return true;
    float dlon = fabsf(lon_a - lon_b);
    if (dlon > 180.0f) dlon = 360.0f - dlon;
    return dlon > 0.05f;
}

bool mp_weather_format_forecast_url(float lat, float lon, char *out, size_t cap)
{
    if (!out || cap == 0u) return false;
    out[0] = '\0';
    if (!wx_coords_valid(lat, lon)) return false;
    int n = snprintf(out, cap,
        "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
        "&current=temperature_2m,apparent_temperature,relative_humidity_2m,"
        "is_day,weather_code,wind_speed_10m,cloud_cover"
        "&hourly=temperature_2m,weather_code,is_day,uv_index&forecast_hours=13&timezone=auto",
        (double)lat, (double)lon);
    if (n <= 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return false;
    }
    return true;
}

bool mp_weather_format_aqi_url(float lat, float lon, char *out, size_t cap)
{
    if (!out || cap == 0u) return false;
    out[0] = '\0';
    if (!wx_coords_valid(lat, lon)) return false;
    int n = snprintf(out, cap,
        "https://air-quality-api.open-meteo.com/v1/air-quality"
        "?latitude=%.4f&longitude=%.4f&current=us_aqi,uv_index",
        (double)lat, (double)lon);
    if (n <= 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return false;
    }
    return true;
}

static int8_t clamp_temp_i8(double v)
{
    long r = lround(v);
    if (r < -90) r = -90;
    if (r > 70) r = 70;
    return (int8_t)r;
}

bool mp_weather_parse_forecast(const char *json, size_t len, mp_wx_sample_t *out)
{
    if (!json || len < 16u || !out) return false;
    const char *end = json + len;
    const char *cur_end = NULL;
    const char *cur = obj_find_value(json, end, "current", &cur_end);
    if (!cur || *cur != '{') return false;

    double temp = 0.0;
    if (!obj_get_num(cur, cur_end, "temperature_2m", &temp)) return false;

    mp_wx_sample_t s;
    memset(&s, 0, sizeof(s));
    s.valid = true;
    s.temp_c = clamp_temp_i8(temp);

    double v = 0.0;
    if (obj_get_num(json, end, "elevation", &v) && v >= -12000.0 && v <= 12000.0) {
        long el = lround(v);
        if (el < -32768) el = -32768;
        if (el > 32767) el = 32767;
        s.elevation_m = (int16_t)el;
        s.has_elevation = true;
    }
    if (obj_get_num(json, end, "utc_offset_seconds", &v) && v >= -60000.0 && v <= 60000.0) {
        s.utc_offset_s = (int32_t)lround(v);
        s.has_utc_offset = true;
    }
    s.feels_c = obj_get_num(cur, cur_end, "apparent_temperature", &v) ? clamp_temp_i8(v) : s.temp_c;
    if (obj_get_num(cur, cur_end, "relative_humidity_2m", &v)) {
        long h = lround(v);
        s.humidity = (uint8_t)(h < 0 ? 0 : (h > 100 ? 100 : h));
    }
    s.is_day = obj_get_num(cur, cur_end, "is_day", &v) ? (v >= 0.5) : true;
    if (obj_get_num(cur, cur_end, "weather_code", &v) && v >= 0.0 && v <= 99.0) {
        s.wmo_code = (uint8_t)lround(v);
    }
    if (obj_get_num(cur, cur_end, "wind_speed_10m", &v)) {
        s.wind_lvl = mp_wx_wind_kmh_to_beaufort((float)v);
        if (v >= 0.0) {
            long wk = lround(v);
            if (wk > 255) wk = 255;
            s.wind_kmh = (uint8_t)wk;
        }
    }
    if (obj_get_num(cur, cur_end, "cloud_cover", &v) && v >= 0.0 && v <= 100.0) {
        s.cloud_pct = (uint8_t)lround(v);
        s.has_cloud = true;
    }
    s.kind = mp_wx_kind_for_wmo(s.wmo_code, s.is_day);

    const char *hr_end = NULL;
    const char *hr = obj_find_value(json, end, "hourly", &hr_end);
    if (hr && *hr == '{') {
        float h_temp[16], h_wmo[16], h_day[16], h_uv[16];
        bool ok_t[16] = {0}, ok_w[16] = {0}, ok_d[16] = {0}, ok_u[16] = {0};
        size_t nt = obj_get_num_array(hr, hr_end, "temperature_2m", h_temp, ok_t, 16u);
        size_t nw = obj_get_num_array(hr, hr_end, "weather_code", h_wmo, ok_w, 16u);
        size_t nd = obj_get_num_array(hr, hr_end, "is_day", h_day, ok_d, 16u);
        size_t nu = obj_get_num_array(hr, hr_end, "uv_index", h_uv, ok_u, 16u);
        if (nu > 0u && ok_u[0]) {
            s.uv_lvl = mp_wx_uv_to_level(h_uv[0]);
            s.has_uv = true;
        }
        if (nt >= 5u) {
            bool all_ok = true;
            for (size_t i = 0u; i < 5u; ++i) {
                size_t idx = i * 3u;
                if (idx >= nt) idx = nt - 1u;
                if (!ok_t[idx]) { all_ok = false; break; }
                s.fc_temp[i] = clamp_temp_i8(h_temp[idx]);
                uint8_t wc = (idx < nw && ok_w[idx] && h_wmo[idx] >= 0.0f && h_wmo[idx] <= 99.0f)
                    ? (uint8_t)lroundf(h_wmo[idx]) : s.wmo_code;
                bool id = (idx < nd && ok_d[idx]) ? (h_day[idx] >= 0.5f) : s.is_day;
                s.fc_wx[i] = (uint8_t)mp_wx_kind_for_wmo(wc, id);
            }
            if (all_ok) {
                s.fc_temp[0] = s.temp_c;
                s.fc_wx[0] = (uint8_t)s.kind;
                s.has_forecast = true;
            }
        }
    }

    *out = s;
    return true;
}

bool mp_weather_parse_aqi(const char *json, size_t len, mp_wx_sample_t *io)
{
    if (!json || len < 16u || !io) return false;
    const char *end = json + len;
    const char *cur_end = NULL;
    const char *cur = obj_find_value(json, end, "current", &cur_end);
    if (!cur || *cur != '{') return false;
    bool got = false;
    double v = 0.0;
    if (obj_get_num(cur, cur_end, "us_aqi", &v) && v >= 0.0) {
        long a = lround(v);
        if (a > 500) a = 500;
        io->aqi = (uint16_t)a;
        io->has_aqi = true;
        got = true;
    }
    if (obj_get_num(cur, cur_end, "uv_index", &v) && v >= 0.0) {
        io->uv_lvl = mp_wx_uv_to_level((float)v);
        io->has_uv = true;
        got = true;
    }
    return got;
}

/* ── Thread-safe cache & async worker ───────────────────────────────────── */

#ifdef ESP_PLATFORM
static mp_wx_snapshot_t *s_snap_ptr;
static bool wx_has_snap(void) { return s_snap_ptr != NULL; }
static bool wx_ensure_snap(void)
{
    if (!s_snap_ptr) {
        s_snap_ptr = (mp_wx_snapshot_t *)heap_caps_calloc(
            1u, sizeof(*s_snap_ptr), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    return s_snap_ptr != NULL;
}
#define s_snap (*s_snap_ptr)
#else
static mp_wx_snapshot_t s_snap;
static bool wx_has_snap(void) { return true; }
static bool wx_ensure_snap(void) { return true; }
#endif
static uint32_t s_last_try_ms[MP_WX_MAX_SLOTS];
static uint32_t s_req_seq[MP_WX_MAX_SLOTS];
static uint8_t s_pending_mask = 0u;
static bool s_req_has_coords[MP_WX_MAX_SLOTS];
static float s_req_lat[MP_WX_MAX_SLOTS];
static float s_req_lon[MP_WX_MAX_SLOTS];
static bool s_worker_running = false;
static _Atomic uint32_t s_gen = 0u;
static uint32_t s_worker_gen = 0u;

#ifdef ESP_PLATFORM
static StaticSemaphore_t s_mtx_buf;
static SemaphoreHandle_t s_mtx = NULL;
static void wx_lock(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutexStatic(&s_mtx_buf);
    if (s_mtx) (void)xSemaphoreTake(s_mtx, portMAX_DELAY);
}
static void wx_unlock(void)
{
    if (s_mtx) (void)xSemaphoreGive(s_mtx);
}
#else
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static void wx_lock(void) { (void)pthread_mutex_lock(&s_mtx); }
static void wx_unlock(void) { (void)pthread_mutex_unlock(&s_mtx); }
#endif

static uint32_t wx_now_ms(void)
{
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint32_t ms = (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
    return ms ? ms : 1u;
}

static bool wx_cancelled(void)
{
    return s_worker_gen != atomic_load_explicit(&s_gen, memory_order_acquire);
}

#ifdef ESP_PLATFORM
static bool wx_wifi_ready(void)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!netif) return false;
    esp_netif_ip_info_t ip;
    memset(&ip, 0, sizeof(ip));
    return esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr != 0u;
}

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
} wx_rx_t;

static esp_err_t wx_http_evt(esp_http_client_event_t *evt)
{
    if (!evt || !evt->user_data) return ESP_OK;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        if (wx_cancelled()) return ESP_FAIL;
        wx_rx_t *rx = (wx_rx_t *)evt->user_data;
        if ((size_t)evt->data_len >= rx->cap - rx->len) {
            rx->overflow = true;
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(rx->buf + rx->len, evt->data, (size_t)evt->data_len);
        rx->len += (size_t)evt->data_len;
        rx->buf[rx->len] = '\0';
    }
    return ESP_OK;
}

static size_t wx_fetch(const char *url, char *buf, size_t cap)
{
    buf[0] = '\0';
    wx_rx_t rx = { .buf = buf, .cap = cap };
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = WX_HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "ESP-Mosaico-Pocket/1.1",
        .event_handler = wx_http_evt,
        .user_data = &rx,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return 0u;
    (void)esp_http_client_set_header(client, "Accept", "application/json");
    (void)esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_err_t err = esp_http_client_perform(client);
    int code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK || code != 200 || rx.overflow) {
        ESP_LOGW("mp_wx", "GET failed err=%d code=%d len=%u", (int)err, code, (unsigned)rx.len);
        return 0u;
    }
    return rx.len;
}
#else
static bool wx_host_offline(void)
{
    const char *vars[4] = {
        getenv("MP_WX_OFFLINE_TEST"),
        getenv("MP_NET_OFFLINE_TEST"),
        getenv("MP_BFANS_OFFLINE_TEST"),
        getenv("MP_MARKET_OFFLINE_TEST"),
    };
    for (int i = 0; i < 4; ++i) {
        if (vars[i] && vars[i][0] != '\0' && strcmp(vars[i], "0") != 0) return true;
    }
    return false;
}

static size_t wx_fetch(const char *url, char *buf, size_t cap)
{
    if (wx_host_offline() || wx_cancelled()) return 0u;
    buf[0] = '\0';
    int pfd[2] = {-1, -1};
    if (pipe(pfd) != 0) return 0u;
    int fl = fcntl(pfd[0], F_GETFL, 0);
    if (fl >= 0) (void)fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);
    (void)fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(pfd[1], F_SETFD, FD_CLOEXEC);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, pfd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, pfd[0]);
    posix_spawn_file_actions_addclose(&fa, pfd[1]);
    posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    char url_m[WX_URL_CAP];
    snprintf(url_m, sizeof(url_m), "%s", url);
    char a0[] = "curl", a1[] = "-fsS", a2[] = "--connect-timeout", a3[] = "3";
    char a4[] = "--max-time", a5[] = "6", a6[] = "-A", a7[] = "ESP-Mosaico-Pocket/1.1";
    char a8[] = "-H", a9[] = "Accept-Encoding: identity";
    char *argv[] = {a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, url_m, NULL};

    pid_t pid = -1;
    int rc = posix_spawnp(&pid, "curl", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(pfd[1]);
    if (rc != 0 || pid <= 0) { close(pfd[0]); return 0u; }

    size_t total = 0u;
    int waited = 0;
    bool cancelled = false;
    while (total + 1u < cap && waited < WX_HTTP_TIMEOUT_MS + 500) {
        if (wx_cancelled()) { cancelled = true; break; }
        struct pollfd fds = { .fd = pfd[0], .events = POLLIN };
        int pr = poll(&fds, 1, 25);
        if (pr > 0) {
            ssize_t r = read(pfd[0], buf + total, cap - 1u - total);
            if (r > 0) total += (size_t)r;
            else if (r == 0) break;
            else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        } else if (pr < 0 && errno != EINTR) {
            break;
        } else {
            waited += 25;
        }
    }
    close(pfd[0]);
    if (cancelled || waited >= WX_HTTP_TIMEOUT_MS + 500) (void)kill(pid, SIGTERM);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (cancelled || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        buf[0] = '\0';
        return 0u;
    }
    buf[total] = '\0';
    return total;
}
#endif

static void wx_run_worker(void)
{
#ifdef ESP_PLATFORM
    char *rx = (char *)heap_caps_malloc(WX_RX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    char *rx = (char *)malloc(WX_RX_CAP);
#endif
    char url[WX_URL_CAP];

    for (;;) {
        wx_lock();
        s_worker_gen = atomic_load_explicit(&s_gen, memory_order_acquire);
        int pick = -1;
        /* Prioritize user-picked globe coordinate over background preset refreshes. */
        if ((s_pending_mask & (uint8_t)(1u << MP_WX_SLOT_PICK)) != 0u) {
            pick = (int)MP_WX_SLOT_PICK;
            s_pending_mask &= (uint8_t)~(1u << MP_WX_SLOT_PICK);
        } else {
            for (int i = 0; i < (int)MP_WX_MAX_SLOTS; ++i) {
                if ((s_pending_mask & (uint8_t)(1u << i)) != 0u) {
                    pick = i;
                    s_pending_mask &= (uint8_t)~(1u << i);
                    break;
                }
            }
        }
        if (pick < 0 || !rx) {
            if (!rx) {
                for (int i = 0; i < (int)MP_WX_MAX_SLOTS; ++i) {
                    if (s_snap.state[i] == MP_WX_NET_LOADING) {
                        s_snap.state[i] = s_snap.slots[i].valid ? MP_WX_NET_STALE : MP_WX_NET_ERROR;
                    }
                }
                s_pending_mask = 0u;
                s_snap.seq++;
            }
            s_worker_running = false;
            wx_unlock();
            break;
        }
        float lat = s_req_lat[pick];
        float lon = s_req_lon[pick];
        uint32_t my_seq = s_req_seq[pick];
        wx_unlock();

        mp_wx_sample_t sample;
        memset(&sample, 0, sizeof(sample));
        bool ok = false;
        if (mp_weather_format_forecast_url(lat, lon, url, sizeof(url)) && !wx_cancelled()) {
            size_t n = wx_fetch(url, rx, WX_RX_CAP);
            if (n > 0u && !wx_cancelled()) {
                ok = mp_weather_parse_forecast(rx, n, &sample);
            }
        }
        if (ok) {
            sample.lat = lat;
            sample.lon = lon;
            sample.updated_ms = wx_now_ms();
        }

        /* Stage 1 commit: immediately publish forecast/error if request seq still matches. */
        bool fetch_aqi = false;
        wx_lock();
        if (!wx_cancelled() && s_req_seq[pick] == my_seq) {
            if (ok) {
                s_snap.slots[pick] = sample;
                s_snap.state[pick] = MP_WX_NET_LIVE;
                s_last_try_ms[pick] = sample.updated_ms;
                fetch_aqi = true;
            } else {
                s_snap.state[pick] = s_snap.slots[pick].valid ? MP_WX_NET_STALE : MP_WX_NET_ERROR;
                s_last_try_ms[pick] = wx_now_ms();
            }
            s_snap.seq++;
        }
        wx_unlock();

        /* Stage 2 commit: fetch AQI/UV only while request seq remains current. */
        if (fetch_aqi && !wx_cancelled() &&
            mp_weather_format_aqi_url(lat, lon, url, sizeof(url))) {
            size_t n = wx_fetch(url, rx, WX_RX_CAP);
            if (n > 0u && !wx_cancelled() && mp_weather_parse_aqi(rx, n, &sample)) {
                wx_lock();
                if (!wx_cancelled() && s_req_seq[pick] == my_seq) {
                    s_snap.slots[pick] = sample;
                    s_snap.seq++;
                }
                wx_unlock();
            }
        }
    }

    free(rx);
}

#ifdef ESP_PLATFORM
static void wx_task(void *arg)
{
    (void)arg;
    wx_run_worker();
    vTaskDeleteWithCaps(NULL);
}
#else
static void *wx_thread(void *arg)
{
    (void)arg;
    wx_run_worker();
    return NULL;
}
#endif

void mp_weather_net_init(void)
{
    wx_lock();
    if (wx_has_snap()) memset(&s_snap, 0, sizeof(s_snap));
    memset(s_last_try_ms, 0, sizeof(s_last_try_ms));
    memset(s_req_seq, 0, sizeof(s_req_seq));
    memset(s_req_has_coords, 0, sizeof(s_req_has_coords));
    memset(s_req_lat, 0, sizeof(s_req_lat));
    memset(s_req_lon, 0, sizeof(s_req_lon));
    s_pending_mask = 0u;
    wx_unlock();
}

void mp_weather_net_stop(void)
{
    atomic_fetch_add_explicit(&s_gen, 1u, memory_order_acq_rel);
    wx_lock();
    s_pending_mask = 0u;
    if (wx_has_snap()) {
        for (uint8_t i = 0u; i < MP_WX_MAX_SLOTS; ++i) {
            if (s_snap.state[i] == MP_WX_NET_LOADING) {
                s_req_seq[i]++;
                s_snap.state[i] = s_snap.slots[i].valid ? MP_WX_NET_STALE : MP_WX_NET_IDLE;
                s_last_try_ms[i] = 0u;
            }
        }
        s_snap.seq++;
    }
    wx_unlock();
}

bool mp_weather_net_request(uint8_t slot, float lat, float lon, bool wifi_online, bool force)
{
    if (slot >= MP_WX_MAX_SLOTS || !wx_coords_valid(lat, lon)) return false;

    uint32_t now = wx_now_ms();
#ifdef ESP_PLATFORM
    bool online = wifi_online || wx_wifi_ready();
#else
    bool online = wifi_online && !wx_host_offline();
#endif

    wx_lock();
    if (!wx_ensure_snap()) {
        wx_unlock();
        return false;
    }
    mp_wx_sample_t *cur = &s_snap.slots[slot];
    bool cached_moved = cur->valid && wx_coords_differ(cur->lat, cur->lon, lat, lon);
    bool req_moved = s_req_has_coords[slot] && wx_coords_differ(s_req_lat[slot], s_req_lon[slot], lat, lon);
    if (cached_moved || req_moved) {
        memset(cur, 0, sizeof(*cur));
        s_last_try_ms[slot] = 0u;
        s_pending_mask &= (uint8_t)~(1u << slot);
        s_req_seq[slot]++;
        s_req_has_coords[slot] = false;
        s_snap.state[slot] = MP_WX_NET_IDLE;
        s_snap.seq++;
    }

    if (!online) {
        s_req_lat[slot] = lat;
        s_req_lon[slot] = lon;
        s_req_has_coords[slot] = true;
        mp_wx_net_state_t ns = cur->valid ? MP_WX_NET_STALE : MP_WX_NET_OFFLINE;
        if (s_snap.state[slot] != ns) {
            s_snap.state[slot] = ns;
            s_snap.seq++;
        }
        wx_unlock();
        return false;
    }

    if (!force && cur->valid && (uint32_t)(now - cur->updated_ms) < WX_TTL_MS) {
        if (s_snap.state[slot] != MP_WX_NET_LIVE) {
            s_snap.state[slot] = MP_WX_NET_LIVE;
            s_snap.seq++;
        }
        wx_unlock();
        return true;
    }

    if (!force && (s_snap.state[slot] == MP_WX_NET_LOADING ||
                   ((s_pending_mask & (uint8_t)(1u << slot)) != 0u))) {
        wx_unlock();
        return true;
    }

    if (!force && s_last_try_ms[slot] != 0u && (uint32_t)(now - s_last_try_ms[slot]) < WX_RETRY_MS) {
        wx_unlock();
        return false;
    }

    s_req_lat[slot] = lat;
    s_req_lon[slot] = lon;
    s_req_has_coords[slot] = true;
    uint32_t queued_seq = ++s_req_seq[slot];
    s_pending_mask |= (uint8_t)(1u << slot);
    s_snap.state[slot] = MP_WX_NET_LOADING;
    s_last_try_ms[slot] = now;
    s_snap.seq++;

    bool spawned = true;
    if (!s_worker_running) {
        s_worker_running = true;
        wx_unlock();
#ifdef ESP_PLATFORM
        BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(
            wx_task, "mp_wx", WX_TASK_STACK, NULL, 2, NULL, 0,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (ok != pdPASS) spawned = false;
#else
        pthread_t tid;
        if (pthread_create(&tid, NULL, wx_thread, NULL) == 0) {
            pthread_detach(tid);
        } else {
            spawned = false;
        }
#endif
        if (!spawned) {
            wx_lock();
            s_worker_running = false;
            if (s_req_seq[slot] == queued_seq) {
                s_pending_mask &= (uint8_t)~(1u << slot);
                s_snap.state[slot] = s_snap.slots[slot].valid ? MP_WX_NET_STALE : MP_WX_NET_ERROR;
                s_snap.seq++;
            }
            wx_unlock();
        }
        return spawned;
    }
    wx_unlock();
    return true;
}

bool mp_weather_net_sync(mp_wx_snapshot_t *out)
{
    if (!out) return false;
    uint32_t now = wx_now_ms();
    wx_lock();
    if (!wx_has_snap()) {
        wx_unlock();
        return false;
    }
    for (uint8_t i = 0u; i < MP_WX_MAX_SLOTS; ++i) {
        if (s_snap.state[i] == MP_WX_NET_LIVE && s_snap.slots[i].valid &&
            (uint32_t)(now - s_snap.slots[i].updated_ms) >= WX_TTL_MS) {
            s_snap.state[i] = MP_WX_NET_STALE;
            s_snap.seq++;
        }
    }
    bool changed = (out->seq != s_snap.seq);
    if (changed) *out = s_snap;
    wx_unlock();
    return changed;
}
