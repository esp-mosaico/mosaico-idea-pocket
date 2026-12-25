// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif

#include "mp_radar_net.h"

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
#define RD_PSRAM_BSS EXT_RAM_BSS_ATTR
#else
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#define RD_PSRAM_BSS
#endif

#define RD_PI_D            3.14159265358979323846
#define RD_RX_CAP          (256u * 1024u)
#define RD_URL_CAP         384u
#define RD_REFRESH_MS      15000u
#define RD_STALE_MS        60000u
#define RD_RETRY_MS        10000u
#define RD_HTTP_TIMEOUT_MS 8000
#define RD_TASK_STACK      8192u
#define RD_MIN_VALID_EPOCH INT64_C(1700000000)

/* ── Geometry & string helpers ──────────────────────────────────────────── */

static void uppercase_ascii(char *s)
{
    for (; *s; ++s) *s = (char)toupper((unsigned char)*s);
}

static bool is_widebody_type(const char *t)
{
    if (!t || t[0] == '\0') return false;
    static const char *const k_pfx[] = {
        "A33", "A34", "A35", "A38", "A30", "A310",
        "B74", "B76", "B77", "B78", "MD11", "DC10", "IL96", "C929",
    };
    for (size_t i = 0u; i < sizeof(k_pfx) / sizeof(k_pfx[0]); ++i) {
        size_t n = strlen(k_pfx[i]);
        if (strncmp(t, k_pfx[i], n) == 0) return true;
    }
    return false;
}

static bool valid_latlon(double lat, double lon)
{
    if (!isfinite(lat) || !isfinite(lon)) return false;
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) return false;
    if (fabs(lat) < 0.0005 && fabs(lon) < 0.0005) return false;
    return true;
}

static void offset_nm(double c_lat, double c_lon, double lat, double lon,
                      float *out_e, float *out_n, float *out_d)
{
    double dlat = lat - c_lat;
    double dlon = lon - c_lon;
    while (dlon > 180.0) dlon -= 360.0;
    while (dlon < -180.0) dlon += 360.0;
    double cos_lat = cos(c_lat * RD_PI_D / 180.0);
    double north = dlat * 60.0;
    double east = dlon * 60.0 * cos_lat;
    *out_e = (float)east;
    *out_n = (float)north;
    *out_d = (float)sqrt(east * east + north * north);
}

static void insert_nearest(mp_radar_snapshot_t *snap, const mp_radar_flight_t *f)
{
    /* Deduplicate by id if present. */
    if (f->id[0] != '\0') {
        for (uint8_t i = 0u; i < snap->count; ++i) {
            if (strcmp(snap->flights[i].id, f->id) == 0) return;
        }
    }
    uint8_t pos = snap->count;
    if (pos < MP_RADAR_MAX_FLIGHTS) {
        snap->count++;
    } else if (f->dist_nm >= snap->flights[pos - 1u].dist_nm) {
        return;
    } else {
        pos = MP_RADAR_MAX_FLIGHTS - 1u;
    }
    while (pos > 0u && snap->flights[pos - 1u].dist_nm > f->dist_nm) {
        snap->flights[pos] = snap->flights[pos - 1u];
        --pos;
    }
    snap->flights[pos] = *f;
}

/* ── Minimal JSON scanning (FR24 & adsb.fi) ─────────────────────────────── */

static const char *find_key(const char *begin, const char *end, const char *key)
{
    char needle[40];
    int nlen = snprintf(needle, sizeof(needle), "\"%s\"", key);
    if (nlen <= 0 || (size_t)nlen >= sizeof(needle)) return NULL;
    size_t ns = (size_t)nlen;
    for (const char *c = begin; c + ns <= end; ++c) {
        if (memcmp(c, needle, ns) != 0) continue;
        if (c > begin && c[-1] == '\\') continue;
        const char *p = c + ns;
        while (p < end && isspace((unsigned char)*p)) ++p;
        if (p >= end || *p != ':') continue;
        ++p;
        while (p < end && isspace((unsigned char)*p)) ++p;
        return (p < end) ? p : NULL;
    }
    return NULL;
}

static bool json_number(const char *begin, const char *end, const char *key, double *out)
{
    const char *p = find_key(begin, end, key);
    if (!p || p >= end || *p == '"' || *p == 'n') return false;
    char *tail = NULL;
    double v = strtod(p, &tail);
    if (!tail || tail == p || tail > end || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool json_string(const char *begin, const char *end, const char *key,
                        char *out, size_t cap)
{
    const char *p = find_key(begin, end, key);
    if (!p || p >= end || *p != '"' || cap == 0u) return false;
    ++p;
    size_t used = 0u;
    while (p < end && *p != '"') {
        char ch = *p++;
        if (ch == '\\' && p < end) {
            char esc = *p++;
            ch = (esc == 'n' || esc == 'r' || esc == 't') ? ' ' : esc;
        }
        if (used + 1u < cap && (unsigned char)ch >= 32u) out[used++] = ch;
    }
    out[used] = '\0';
    while (used > 0u && isspace((unsigned char)out[used - 1u])) out[--used] = '\0';
    return p < end;
}

static bool fr24_array_item(const char *arr, const char *end, unsigned wanted,
                            const char **ib, const char **ie)
{
    if (!arr || arr >= end || *arr != '[') return false;
    const char *c = arr + 1;
    const char *b = c;
    bool quoted = false, escaped = false;
    unsigned idx = 0u;
    for (; c < end; ++c) {
        char ch = *c;
        if (quoted) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') quoted = false;
            continue;
        }
        if (ch == '"') {
            quoted = true;
        } else if (ch == ',' || ch == ']') {
            if (idx == wanted) {
                while (b < c && isspace((unsigned char)*b)) ++b;
                const char *f = c;
                while (f > b && isspace((unsigned char)f[-1])) --f;
                *ib = b;
                *ie = f;
                return true;
            }
            if (ch == ']') break;
            ++idx;
            b = c + 1;
        }
    }
    return false;
}

static bool fr24_num(const char *arr, const char *end, unsigned idx, double *out)
{
    const char *b = NULL, *f = NULL;
    if (!fr24_array_item(arr, end, idx, &b, &f) || b >= f || *b == '"' || *b == 'n') return false;
    char *tail = NULL;
    double v = strtod(b, &tail);
    if (!tail || tail == b || tail > f || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool fr24_str(const char *arr, const char *end, unsigned idx, char *out, size_t cap)
{
    const char *b = NULL, *f = NULL;
    if (!out || cap == 0u || !fr24_array_item(arr, end, idx, &b, &f) || b >= f || *b != '"') {
        return false;
    }
    ++b;
    if (f > b && f[-1] == '"') --f;
    size_t used = 0u;
    while (b < f) {
        char ch = *b++;
        if (ch == '\\' && b < f) ch = *b++;
        if (used + 1u < cap && (unsigned char)ch >= 32u) out[used++] = ch;
    }
    out[used] = '\0';
    while (used > 0u && isspace((unsigned char)out[used - 1u])) out[--used] = '\0';
    return true;
}

static bool parse_fr24_entry(const char *rec_key, const char *arr, const char *end,
                             double c_lat, double c_lon, double max_nm,
                             int64_t now_utc, mp_radar_flight_t *out)
{
    double lat = 0.0, lon = 0.0, val = 0.0;
    if (!fr24_num(arr, end, 1u, &lat) || !fr24_num(arr, end, 2u, &lon)) return false;
    if (!valid_latlon(lat, lon)) return false;
    if (fr24_num(arr, end, 14u, &val) && val != 0.0) return false; /* on ground */
    double alt = 0.0;
    if (!fr24_num(arr, end, 4u, &alt) || alt <= 0.0) return false;

    float e_nm = 0.0f, n_nm = 0.0f, d_nm = 0.0f;
    offset_nm(c_lat, c_lon, lat, lon, &e_nm, &n_nm, &d_nm);
    if (max_nm > 0.0 && (double)d_nm > max_nm) return false;

    float seen = 0.0f;
    if (now_utc >= RD_MIN_VALID_EPOCH && fr24_num(arr, end, 10u, &val)) {
        int64_t ts = (int64_t)llround(val);
        if (now_utc > ts) seen = (float)(now_utc - ts);
        if (seen > 300.0f) return false;
    }

    mp_radar_flight_t f;
    memset(&f, 0, sizeof(f));
    if (!fr24_str(arr, end, 0u, f.id, sizeof(f.id)) || f.id[0] == '\0') {
        snprintf(f.id, sizeof(f.id), "%.10s", rec_key);
    }
    (void)fr24_str(arr, end, 8u, f.type, sizeof(f.type));
    (void)fr24_str(arr, end, 9u, f.reg, sizeof(f.reg));
    (void)fr24_str(arr, end, 11u, f.origin, sizeof(f.origin));
    (void)fr24_str(arr, end, 12u, f.dest, sizeof(f.dest));
    (void)fr24_str(arr, end, 13u, f.callsign, sizeof(f.callsign));
    if (f.callsign[0] == '\0') (void)fr24_str(arr, end, 16u, f.callsign, sizeof(f.callsign));
    if (f.callsign[0] == '\0') snprintf(f.callsign, sizeof(f.callsign), "%.11s", f.id);
    uppercase_ascii(f.id);
    uppercase_ascii(f.callsign);
    uppercase_ascii(f.reg);
    uppercase_ascii(f.type);
    uppercase_ascii(f.origin);
    uppercase_ascii(f.dest);

    f.east_nm = e_nm;
    f.north_nm = n_nm;
    f.dist_nm = d_nm;
    f.alt_ft = (int32_t)lround(alt);
    if (fr24_num(arr, end, 3u, &val)) {
        double h = fmod(val, 360.0);
        if (h < 0.0) h += 360.0;
        f.heading_deg = (float)h;
    }
    if (fr24_num(arr, end, 5u, &val) && val >= 0.0 && val < 2000.0) f.speed_kt = (float)val;
    if (fr24_num(arr, end, 15u, &val) && fabs(val) < 20000.0) f.vrate_fpm = (int32_t)lround(val);
    f.seen_s = seen;
    f.widebody = is_widebody_type(f.type);
    *out = f;
    return true;
}

static bool is_hex_key(const char *b, size_t n)
{
    if (n < 6u || n > 12u) return false;
    for (size_t i = 0u; i < n; ++i) {
        if (!isxdigit((unsigned char)b[i])) return false;
    }
    return true;
}

bool mp_radar_parse_fr24(const char *json, size_t len, double center_lat, double center_lon,
                         double max_nm, int64_t now_utc, mp_radar_snapshot_t *out)
{
    if (!json || len < 12u || !out) return false;
    const char *end = json + len;
    const char *p = json;
    while (p < end && isspace((unsigned char)*p)) ++p;
    if (p >= end || *p != '{') return false;

    double total = 0.0;
    bool has_ver = (find_key(json, end, "version") != NULL);
    bool has_fc = json_number(json, end, "full_count", &total);
    if (!has_ver && !has_fc) return false;

    mp_radar_snapshot_t s;
    memset(&s, 0, sizeof(s));
    snprintf(s.provider, sizeof(s.provider), "FR24");
    s.center_lat = (float)center_lat;
    s.center_lon = (float)center_lon;
    if (has_fc && total > 0.0) {
        s.total_reported = (uint16_t)(total > 65535.0 ? 65535.0 : total);
    }

    const char *c = p + 1;
    while (c < end) {
        if (*c != '"') { ++c; continue; }
        const char *kb = ++c;
        while (c < end && *c != '"') {
            if (*c == '\\' && c + 1 < end) c += 2;
            else ++c;
        }
        if (c >= end) break;
        size_t kn = (size_t)(c - kb);
        ++c;
        while (c < end && isspace((unsigned char)*c)) ++c;
        if (c >= end || *c != ':') continue;
        ++c;
        while (c < end && isspace((unsigned char)*c)) ++c;
        if (c >= end) break;

        if (*c == '[') {
            const char *ab = c;
            bool quoted = false, escaped = false;
            int depth = 0;
            for (; c < end; ++c) {
                char ch = *c;
                if (quoted) {
                    if (escaped) escaped = false;
                    else if (ch == '\\') escaped = true;
                    else if (ch == '"') quoted = false;
                } else if (ch == '"') {
                    quoted = true;
                } else if (ch == '[') {
                    ++depth;
                } else if (ch == ']' && --depth == 0) {
                    if (is_hex_key(kb, kn)) {
                        char key[16];
                        memcpy(key, kb, kn);
                        key[kn] = '\0';
                        mp_radar_flight_t f;
                        if (parse_fr24_entry(key, ab, c + 1, center_lat, center_lon,
                                             max_nm, now_utc, &f)) {
                            insert_nearest(&s, &f);
                        }
                    }
                    ++c;
                    break;
                }
            }
        } else if (*c == '{') {
            bool quoted = false, escaped = false;
            int depth = 0;
            for (; c < end; ++c) {
                char ch = *c;
                if (quoted) {
                    if (escaped) escaped = false;
                    else if (ch == '\\') escaped = true;
                    else if (ch == '"') quoted = false;
                } else if (ch == '"') {
                    quoted = true;
                } else if (ch == '{') {
                    ++depth;
                } else if (ch == '}' && --depth == 0) {
                    ++c;
                    break;
                }
            }
        }
    }

    s.state = (s.count > 0u) ? MP_RADAR_NET_LIVE : MP_RADAR_NET_EMPTY;
    *out = s;
    return true;
}

static bool parse_adsb_entry(const char *b, const char *e, double c_lat, double c_lon,
                             double max_nm, mp_radar_flight_t *out)
{
    double lat = 0.0, lon = 0.0, val = 0.0;
    if (!json_number(b, e, "lat", &lat) || !json_number(b, e, "lon", &lon)) return false;
    if (!valid_latlon(lat, lon)) return false;
    char baro_str[12] = {0};
    if (json_string(b, e, "alt_baro", baro_str, sizeof(baro_str)) &&
        !strcmp(baro_str, "ground")) {
        return false;
    }
    double alt = 0.0;
    if (!json_number(b, e, "alt_baro", &alt) && !json_number(b, e, "alt_geom", &alt)) return false;
    if (alt <= 0.0) return false;

    float e_nm = 0.0f, n_nm = 0.0f, d_nm = 0.0f;
    offset_nm(c_lat, c_lon, lat, lon, &e_nm, &n_nm, &d_nm);
    if (max_nm > 0.0 && (double)d_nm > max_nm) return false;

    float seen = 0.0f;
    if (json_number(b, e, "seen_pos", &val)) seen = (float)val;
    else if (json_number(b, e, "seen", &val)) seen = (float)val;
    if (seen > 300.0f) return false;

    mp_radar_flight_t f;
    memset(&f, 0, sizeof(f));
    (void)json_string(b, e, "hex", f.id, sizeof(f.id));
    (void)json_string(b, e, "flight", f.callsign, sizeof(f.callsign));
    (void)json_string(b, e, "r", f.reg, sizeof(f.reg));
    (void)json_string(b, e, "t", f.type, sizeof(f.type));
    uppercase_ascii(f.id);
    uppercase_ascii(f.callsign);
    uppercase_ascii(f.reg);
    uppercase_ascii(f.type);
    if (f.callsign[0] == '\0') snprintf(f.callsign, sizeof(f.callsign), "%.11s", f.id);
    if (f.callsign[0] == '\0') return false;

    f.east_nm = e_nm;
    f.north_nm = n_nm;
    f.dist_nm = d_nm;
    f.alt_ft = (int32_t)lround(alt);
    if (json_number(b, e, "gs", &val) && val >= 0.0 && val < 2000.0) f.speed_kt = (float)val;
    if (json_number(b, e, "track", &val)) {
        double h = fmod(val, 360.0);
        if (h < 0.0) h += 360.0;
        f.heading_deg = (float)h;
    }
    if (json_number(b, e, "baro_rate", &val) && fabs(val) < 20000.0) f.vrate_fpm = (int32_t)lround(val);
    f.seen_s = seen;
    f.widebody = is_widebody_type(f.type);
    *out = f;
    return true;
}

bool mp_radar_parse_adsb(const char *json, size_t len, double center_lat, double center_lon,
                         double max_nm, mp_radar_snapshot_t *out)
{
    if (!json || len < 8u || !out) return false;
    const char *end = json + len;
    const char *arr = find_key(json, end, "ac");
    if (!arr || arr >= end || *arr != '[') return false;

    mp_radar_snapshot_t s;
    memset(&s, 0, sizeof(s));
    snprintf(s.provider, sizeof(s.provider), "ADSB.FI");
    s.center_lat = (float)center_lat;
    s.center_lon = (float)center_lon;
    double total = 0.0;
    if (json_number(json, end, "total", &total) && total > 0.0) {
        s.total_reported = (uint16_t)(total > 65535.0 ? 65535.0 : total);
    }

    const char *c = arr + 1;
    while (c < end) {
        while (c < end && *c != '{' && *c != ']') ++c;
        if (c >= end || *c == ']') break;
        const char *ob = c;
        int depth = 0;
        bool quoted = false, escaped = false;
        for (; c < end; ++c) {
            char ch = *c;
            if (quoted) {
                if (escaped) escaped = false;
                else if (ch == '\\') escaped = true;
                else if (ch == '"') quoted = false;
            } else if (ch == '"') {
                quoted = true;
            } else if (ch == '{') {
                ++depth;
            } else if (ch == '}' && --depth == 0) {
                mp_radar_flight_t f;
                if (parse_adsb_entry(ob, c + 1, center_lat, center_lon, max_nm, &f)) {
                    insert_nearest(&s, &f);
                }
                ++c;
                break;
            }
        }
    }
    if (s.total_reported == 0u) s.total_reported = s.count;
    s.state = (s.count > 0u) ? MP_RADAR_NET_LIVE : MP_RADAR_NET_EMPTY;
    *out = s;
    return true;
}

/* ── Thread-safe cache & async worker ───────────────────────────────────── */

#ifdef ESP_PLATFORM
static mp_radar_snapshot_t *s_snap_ptr;
static bool rd_has_snap(void) { return s_snap_ptr != NULL; }
static bool rd_ensure_snap(void)
{
    if (!s_snap_ptr) {
        s_snap_ptr = (mp_radar_snapshot_t *)heap_caps_calloc(
            1u, sizeof(*s_snap_ptr), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    return s_snap_ptr != NULL;
}
#define s_snap (*s_snap_ptr)
#else
static mp_radar_snapshot_t s_snap;
static bool rd_has_snap(void) { return true; }
static bool rd_ensure_snap(void) { return true; }
#endif
static bool s_pending = false;
static float s_req_lat = 0.0f;
static float s_req_lon = 0.0f;
static uint16_t s_req_radius = 65u;
static uint32_t s_last_try_ms = 0u;
static bool s_worker_running = false;
static uint32_t s_fr24_skip_until_ms = 0u;
static _Atomic uint32_t s_gen = 0u;
static uint32_t s_worker_gen = 0u;

#ifdef ESP_PLATFORM
static StaticSemaphore_t s_mtx_buf;
static SemaphoreHandle_t s_mtx = NULL;
static void rd_lock(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutexStatic(&s_mtx_buf);
    if (s_mtx) (void)xSemaphoreTake(s_mtx, portMAX_DELAY);
}
static void rd_unlock(void)
{
    if (s_mtx) (void)xSemaphoreGive(s_mtx);
}
#else
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static void rd_lock(void) { (void)pthread_mutex_lock(&s_mtx); }
static void rd_unlock(void) { (void)pthread_mutex_unlock(&s_mtx); }
#endif

static uint32_t rd_now_ms(void)
{
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint32_t ms = (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
    return ms ? ms : 1u;
}

static bool rd_cancelled(void)
{
    return s_worker_gen != atomic_load_explicit(&s_gen, memory_order_acquire);
}

#ifdef ESP_PLATFORM
static bool rd_wifi_ready(void)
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
} rd_rx_t;

static esp_err_t rd_http_evt(esp_http_client_event_t *evt)
{
    if (!evt || !evt->user_data) return ESP_OK;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        if (rd_cancelled()) return ESP_FAIL;
        rd_rx_t *rx = (rd_rx_t *)evt->user_data;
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

static size_t rd_fetch(const char *url, bool fr24_headers, char *buf, size_t cap, int *out_status)
{
    buf[0] = '\0';
    if (out_status) *out_status = 0;
    rd_rx_t rx = { .buf = buf, .cap = cap };
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = RD_HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "ESP-Mosaico-Pocket/1.1",
        .event_handler = rd_http_evt,
        .user_data = &rx,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return 0u;
    (void)esp_http_client_set_header(client, "Accept", "application/json");
    (void)esp_http_client_set_header(client, "Accept-Encoding", "identity");
    if (fr24_headers) {
        (void)esp_http_client_set_header(client, "Origin", "https://www.flightradar24.com");
        (void)esp_http_client_set_header(client, "Referer", "https://www.flightradar24.com/");
    }
    esp_err_t err = esp_http_client_perform(client);
    int code = esp_http_client_get_status_code(client);
    if (out_status) *out_status = code;
    esp_http_client_cleanup(client);
    if (err != ESP_OK || code != 200 || rx.overflow) {
        ESP_LOGW("mp_radar", "GET failed url=%.48s err=%d code=%d len=%u",
                 url, (int)err, code, (unsigned)rx.len);
        return 0u;
    }
    return rx.len;
}

static void rd_sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
#else
static bool rd_host_offline(void)
{
    const char *vars[4] = {
        getenv("MP_RADAR_OFFLINE_TEST"),
        getenv("MP_NET_OFFLINE_TEST"),
        getenv("MP_BFANS_OFFLINE_TEST"),
        getenv("MP_MARKET_OFFLINE_TEST"),
    };
    for (int i = 0; i < 4; ++i) {
        if (vars[i] && vars[i][0] != '\0' && strcmp(vars[i], "0") != 0) return true;
    }
    return false;
}

static size_t rd_fetch(const char *url, bool fr24_headers, char *buf, size_t cap, int *out_status)
{
    if (out_status) *out_status = 0;
    if (rd_host_offline() || rd_cancelled()) return 0u;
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

    char url_m[RD_URL_CAP];
    snprintf(url_m, sizeof(url_m), "%s", url);
    char a0[] = "curl", a1[] = "-fsS", a2[] = "--connect-timeout", a3[] = "3";
    char a4[] = "--max-time", a5[] = "8", a6[] = "-A", a7[] = "ESP-Mosaico-Pocket/1.1";
    char a8[] = "-H", a9[] = "Accept-Encoding: identity";
    char h_o[] = "-H", v_o[] = "Origin: https://www.flightradar24.com";
    char h_r[] = "-H", v_r[] = "Referer: https://www.flightradar24.com/";
    char *argv[18];
    int k = 0;
    argv[k++] = a0; argv[k++] = a1; argv[k++] = a2; argv[k++] = a3;
    argv[k++] = a4; argv[k++] = a5; argv[k++] = a6; argv[k++] = a7;
    argv[k++] = a8; argv[k++] = a9;
    if (fr24_headers) {
        argv[k++] = h_o; argv[k++] = v_o;
        argv[k++] = h_r; argv[k++] = v_r;
    }
    argv[k++] = url_m;
    argv[k] = NULL;

    pid_t pid = -1;
    int rc = posix_spawnp(&pid, "curl", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(pfd[1]);
    if (rc != 0 || pid <= 0) { close(pfd[0]); return 0u; }

    size_t total = 0u;
    int waited = 0;
    bool cancelled = false;
    while (total + 1u < cap && waited < RD_HTTP_TIMEOUT_MS + 500) {
        if (rd_cancelled()) { cancelled = true; break; }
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
    if (cancelled || waited >= RD_HTTP_TIMEOUT_MS + 500) (void)kill(pid, SIGTERM);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    if (cancelled || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        buf[0] = '\0';
        return 0u;
    }
    buf[total] = '\0';
    return total;
}

static void rd_sleep_ms(uint32_t ms)
{
    struct timespec ts = { (time_t)(ms / 1000u), (long)((ms % 1000u) * 1000000u) };
    (void)nanosleep(&ts, NULL);
}
#endif

static double clamp_d(double v, double lo, double hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void rd_run_worker(void)
{
#ifdef ESP_PLATFORM
    char *rx = (char *)heap_caps_malloc(RD_RX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    mp_radar_snapshot_t *next = (mp_radar_snapshot_t *)heap_caps_malloc(
        sizeof(*next), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    char *rx = (char *)malloc(RD_RX_CAP);
    mp_radar_snapshot_t *next = (mp_radar_snapshot_t *)malloc(sizeof(*next));
#endif
    char url[RD_URL_CAP];

    for (;;) {
        rd_lock();
        s_worker_gen = atomic_load_explicit(&s_gen, memory_order_acquire);
        if (!s_pending || !rx || !next) {
            if (!rx || !next) {
                s_pending = false;
                s_snap.state = (s_snap.updated_ms != 0u) ? MP_RADAR_NET_STALE : MP_RADAR_NET_ERROR;
                s_snap.seq++;
            }
            s_worker_running = false;
            rd_unlock();
            break;
        }
        double lat = (double)s_req_lat;
        double lon = (double)s_req_lon;
        uint16_t radius = s_req_radius;
        s_pending = false;
        rd_unlock();

        if (radius < 15u) radius = 15u;
        if (radius > 125u) radius = 125u;
        double lat_span = (double)radius / 60.0;
        double cos_lat = cos(clamp_d(lat, -78.0, 78.0) * RD_PI_D / 180.0);
        if (cos_lat < 0.2) cos_lat = 0.2;
        double lon_span = lat_span / cos_lat;
        double north = clamp_d(lat + lat_span, -89.9, 89.9);
        double south = clamp_d(lat - lat_span, -89.9, 89.9);
        double west = clamp_d(lon - lon_span, -179.9, 179.9);
        double east = clamp_d(lon + lon_span, -179.9, 179.9);

        memset(next, 0, sizeof(*next));
        bool ok = false;
        int64_t now_utc = (int64_t)time(NULL);

        /* Primary: Flightradar24 public feed (skip futile retries on WAF 403). */
        uint32_t t_now = rd_now_ms();
        bool skip_fr24 = (s_fr24_skip_until_ms != 0u && (int32_t)(t_now - s_fr24_skip_until_ms) < 0);
        int un = snprintf(url, sizeof(url),
            "https://data-cloud.flightradar24.com/zones/fcgi/feed.js"
            "?bounds=%.4f,%.4f,%.4f,%.4f&faa=1&satellite=1&mlat=1&flarm=1"
            "&adsb=1&gnd=0&air=1&vehicles=0&estimated=0&maxage=300&limit=64",
            north, south, west, east);
        if (!skip_fr24 && un > 0 && (size_t)un < sizeof(url)) {
            for (int attempt = 0; attempt < 2 && !ok && !rd_cancelled(); ++attempt) {
                if (attempt > 0) rd_sleep_ms(250u);
                int status = 0;
                size_t n = rd_fetch(url, true, rx, RD_RX_CAP, &status);
                if (n > 0u && !rd_cancelled()) {
                    ok = mp_radar_parse_fr24(rx, n, lat, lon, (double)radius, now_utc, next);
                } else if (status == 403 || status == 429) {
                    s_fr24_skip_until_ms = rd_now_ms() + 300000u;
                    break;
                }
            }
        }

        /* Fallback 1: adsb.fi public opendata v3 API. */
        if (!ok && !rd_cancelled()) {
            un = snprintf(url, sizeof(url),
                "https://opendata.adsb.fi/api/v3/lat/%.4f/lon/%.4f/dist/%u",
                lat, lon, (unsigned)radius);
            if (un > 0 && (size_t)un < sizeof(url)) {
                size_t n = rd_fetch(url, false, rx, RD_RX_CAP, NULL);
                if (n > 0u && !rd_cancelled()) {
                    ok = mp_radar_parse_adsb(rx, n, lat, lon, (double)radius, next);
                }
            }
        }

        /* Fallback 2: adsb.lol public v2 point API (same "ac" schema, no rate-limit/WAF block). */
        if (!ok && !rd_cancelled()) {
            un = snprintf(url, sizeof(url),
                "https://api.adsb.lol/v2/point/%.4f/%.4f/%u",
                lat, lon, (unsigned)radius);
            if (un > 0 && (size_t)un < sizeof(url)) {
                size_t n = rd_fetch(url, false, rx, RD_RX_CAP, NULL);
                if (n > 0u && !rd_cancelled()) {
                    ok = mp_radar_parse_adsb(rx, n, lat, lon, (double)radius, next);
                    if (ok) snprintf(next->provider, sizeof(next->provider), "ADSB.LOL");
                }
            }
        }

        rd_lock();
        if (!rd_cancelled()) {
            uint32_t now = rd_now_ms();
            if (ok) {
                uint32_t next_seq = s_snap.seq + 1u;
                next->seq = next_seq;
                next->updated_ms = now;
                s_snap = *next;
            } else {
                bool same_center = s_snap.updated_ms != 0u &&
                    fabsf(s_snap.center_lat - (float)lat) < 0.05f &&
                    fabsf(s_snap.center_lon - (float)lon) < 0.05f;
                s_snap.state = same_center ? MP_RADAR_NET_STALE : MP_RADAR_NET_ERROR;
                if (!same_center) {
                    s_snap.count = 0u;
                    s_snap.total_reported = 0u;
                    s_snap.provider[0] = '\0';
                }
                s_snap.center_lat = (float)lat;
                s_snap.center_lon = (float)lon;
                s_snap.seq++;
            }
            s_last_try_ms = now;
        }
        rd_unlock();
    }

    free(rx);
    free(next);
}

#ifdef ESP_PLATFORM
static void rd_task(void *arg)
{
    (void)arg;
    rd_run_worker();
    vTaskDeleteWithCaps(NULL);
}
#else
static void *rd_thread(void *arg)
{
    (void)arg;
    rd_run_worker();
    return NULL;
}
#endif

void mp_radar_net_init(void)
{
    rd_lock();
    if (rd_has_snap()) memset(&s_snap, 0, sizeof(s_snap));
    s_pending = false;
    s_last_try_ms = 0u;
    rd_unlock();
}

void mp_radar_net_stop(void)
{
    atomic_fetch_add_explicit(&s_gen, 1u, memory_order_acq_rel);
    rd_lock();
    s_pending = false;
    if (rd_has_snap() && s_snap.state == MP_RADAR_NET_LOADING) {
        s_snap.state = (s_snap.updated_ms != 0u) ? MP_RADAR_NET_STALE : MP_RADAR_NET_IDLE;
        s_last_try_ms = 0u;
        s_snap.seq++;
    }
    rd_unlock();
}

bool mp_radar_net_request(float lat, float lon, uint16_t radius_nm, bool wifi_online, bool force)
{
    if (!valid_latlon((double)lat, (double)lon)) return false;
    uint32_t now = rd_now_ms();
#ifdef ESP_PLATFORM
    bool online = wifi_online || rd_wifi_ready();
#else
    bool online = wifi_online && !rd_host_offline();
#endif

    rd_lock();
    if (!rd_ensure_snap()) {
        rd_unlock();
        return false;
    }
    bool moved = (s_snap.updated_ms != 0u || s_snap.state == MP_RADAR_NET_ERROR ||
                  s_snap.state == MP_RADAR_NET_LOADING) &&
                 (fabsf(s_snap.center_lat - lat) > 0.05f || fabsf(s_snap.center_lon - lon) > 0.05f);
    if (moved) {
        atomic_fetch_add_explicit(&s_gen, 1u, memory_order_release);
        uint32_t seq = s_snap.seq + 1u;
        memset(&s_snap, 0, sizeof(s_snap));
        s_snap.seq = seq;
        s_snap.center_lat = lat;
        s_snap.center_lon = lon;
        s_last_try_ms = 0u;
        force = true;
    }

    if (!online) {
        mp_radar_net_state_t ns = (s_snap.updated_ms != 0u) ? MP_RADAR_NET_STALE : MP_RADAR_NET_OFFLINE;
        if (s_snap.state != ns) {
            s_snap.state = ns;
            s_snap.seq++;
        }
        rd_unlock();
        return false;
    }

    if (!force && s_snap.state == MP_RADAR_NET_LOADING) {
        rd_unlock();
        return true;
    }

    uint32_t min_gap = (s_snap.state == MP_RADAR_NET_LIVE || s_snap.state == MP_RADAR_NET_EMPTY)
        ? RD_REFRESH_MS : RD_RETRY_MS;
    if (!force && s_last_try_ms != 0u && (uint32_t)(now - s_last_try_ms) < min_gap) {
        rd_unlock();
        return false;
    }

    s_req_lat = lat;
    s_req_lon = lon;
    s_req_radius = radius_nm;
    s_pending = true;
    s_last_try_ms = now;
    if (s_snap.updated_ms == 0u || moved) {
        s_snap.state = MP_RADAR_NET_LOADING;
        s_snap.center_lat = lat;
        s_snap.center_lon = lon;
        s_snap.seq++;
    }

    if (!s_worker_running) {
        s_worker_running = true;
        rd_unlock();
        bool spawned = true;
#ifdef ESP_PLATFORM
        if (xTaskCreatePinnedToCoreWithCaps(
                rd_task, "mp_radar", RD_TASK_STACK, NULL, 2, NULL, 0,
                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            spawned = false;
        }
#else
        pthread_t tid;
        if (pthread_create(&tid, NULL, rd_thread, NULL) == 0) {
            pthread_detach(tid);
        } else {
            spawned = false;
        }
#endif
        if (!spawned) {
            rd_lock();
            s_worker_running = false;
            s_pending = false;
            s_snap.state = (s_snap.updated_ms != 0u) ? MP_RADAR_NET_STALE : MP_RADAR_NET_ERROR;
            s_snap.seq++;
            rd_unlock();
        }
        return spawned;
    }
    rd_unlock();
    return true;
}

bool mp_radar_net_sync(mp_radar_snapshot_t *out)
{
    if (!out) return false;
    uint32_t now = rd_now_ms();
    rd_lock();
    if (!rd_has_snap()) {
        rd_unlock();
        return false;
    }
    if ((s_snap.state == MP_RADAR_NET_LIVE || s_snap.state == MP_RADAR_NET_EMPTY) &&
        s_snap.updated_ms != 0u && (uint32_t)(now - s_snap.updated_ms) >= RD_STALE_MS) {
        s_snap.state = MP_RADAR_NET_STALE;
        s_snap.seq++;
    }
    bool changed = (out->seq != s_snap.seq);
    if (changed) *out = s_snap;
    rd_unlock();
    return changed;
}
