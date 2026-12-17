// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif

#include "mp_tz_net.h"
#include "mp_tz.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
#include <pthread.h>
#include <time.h>
#endif

#define TZ_RESPONSE_CAP    4096u
#define TZ_HTTP_TIMEOUT_MS 4000
#define TZ_ONLINE_DELAY_MS 2000u
#define TZ_SSID_COOLDOWN_MS 30000u
#define TZ_MAX_RETRIES     3u

enum {
    PH_IDLE = 0,
    PH_RUNNING,
    PH_READY,
    PH_CANCELLED,
};

typedef struct {
    bool ok;
    bool geo_ok;
    bool overflow;
    uint8_t idx;
    int16_t custom_min;
    mp_geo_t geo;
    size_t used;
    char body[TZ_RESPONSE_CAP + 1u];
} tz_job_t;

/* Keyless HTTPS endpoints sorted by payload compactness and reliability.
 * ipwho.is & api.ip.sb return both IANA ID and exact UTC offset in seconds;
 * api.ipapi.is works directly from mainland China egress IPs as fallback. */
static const char *const k_endpoints[] = {
    "https://ipwho.is/?fields=success,latitude,longitude,city,country_code,timezone",
    "https://api.ip.sb/geoip",
    "https://get.geojs.io/v1/ip/geo.json",
    "https://api.ipapi.is/",
};

static _Atomic int s_phase = PH_IDLE;
static _Atomic int s_state = MP_TZ_NET_IDLE;
static tz_job_t *s_result = NULL;
static mp_geo_t s_geo;
#ifdef ESP_PLATFORM
static StaticSemaphore_t s_geo_mtx_buf;
static SemaphoreHandle_t s_geo_mtx = NULL;
static void geo_lock(void)
{
    if (!s_geo_mtx) s_geo_mtx = xSemaphoreCreateMutexStatic(&s_geo_mtx_buf);
    if (s_geo_mtx) (void)xSemaphoreTake(s_geo_mtx, portMAX_DELAY);
}
static void geo_unlock(void)
{
    if (s_geo_mtx) (void)xSemaphoreGive(s_geo_mtx);
}
#else
static pthread_mutex_t s_geo_mtx = PTHREAD_MUTEX_INITIALIZER;
static void geo_lock(void) { (void)pthread_mutex_lock(&s_geo_mtx); }
static void geo_unlock(void) { (void)pthread_mutex_unlock(&s_geo_mtx); }
#endif

static bool s_auto_done = false;
static bool s_ever_succeeded = false;
static bool s_was_online = false;
static uint8_t s_retries = 0u;
static uint32_t s_next_try_ms = 0u;
static uint32_t s_last_attempt_ms = 0u;
static char s_last_ssid[33];

static bool due(uint32_t now, uint32_t target)
{
    return target == 0u || (int32_t)(now - target) >= 0;
}

static uint32_t deadline_after(uint32_t now, uint32_t delay_ms)
{
    uint32_t t = now + delay_ms;
    return (t == 0u) ? 1u : t;
}

#ifdef ESP_PLATFORM
static esp_err_t on_http_event(esp_http_client_event_t *ev)
{
    tz_job_t *job = (tz_job_t *)ev->user_data;
    if (atomic_load_explicit(&s_phase, memory_order_acquire) == PH_CANCELLED) return ESP_FAIL;
    if (ev->event_id == HTTP_EVENT_ON_DATA) {
        if (ev->data_len < 0 || (size_t)ev->data_len > TZ_RESPONSE_CAP - job->used) {
            job->overflow = true;
            return ESP_ERR_INVALID_SIZE;
        }
        if (ev->data_len > 0) {
            memcpy(job->body + job->used, ev->data, (size_t)ev->data_len);
            job->used += (size_t)ev->data_len;
        }
    }
    return ESP_OK;
}

static int fetch_url(tz_job_t *job, const char *url)
{
    job->used = 0u;
    job->overflow = false;
    job->body[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = TZ_HTTP_TIMEOUT_MS,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "ESP-Mosaico-Pocket/1.1",
        .event_handler = on_http_event,
        .user_data = job,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return 0;
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_err_t err = esp_http_client_perform(client);
    int code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    job->body[job->used] = '\0';
    return (err == ESP_OK) ? code : 0;
}
#else
static bool host_offline(void)
{
    const char *a = getenv("MP_TZ_OFFLINE_TEST");
    const char *b = getenv("MP_BFANS_OFFLINE_TEST");
    const char *c = getenv("MP_NET_OFFLINE_TEST");
    return (a && a[0]) || (b && b[0]) || (c && c[0]);
}

static int fetch_url(tz_job_t *job, const char *url)
{
    if (host_offline()) return 0;
    job->used = 0u;
    job->overflow = false;
    job->body[0] = '\0';
    /* URLs come strictly from static constant k_endpoints[]. */
    char cmd[256];
    int cn = snprintf(cmd, sizeof(cmd),
                      "curl -q -s --max-time 4 -H 'Accept: application/json' "
                      "-A 'ESP-Mosaico-Pocket-Sim/1.1' -w '%%{http_code}' '%s'",
                      url);
    if (cn < 0 || (size_t)cn >= sizeof(cmd)) return 0;
    FILE *fp = popen(cmd, "r");
    if (!fp) return 0;
    size_t n = fread(job->body, 1u, sizeof(job->body), fp);
    int rc = pclose(fp);
    if (rc != 0 || n < 3u || n == sizeof(job->body)) return 0;
    job->body[n] = '\0';
    job->used = n - 3u;
    int code = atoi(job->body + job->used);
    job->body[job->used] = '\0';
    return code;
}
#endif

static void run_job(tz_job_t *job)
{
    for (size_t i = 0u; i < sizeof(k_endpoints) / sizeof(k_endpoints[0]); ++i) {
        if (atomic_load_explicit(&s_phase, memory_order_acquire) != PH_RUNNING) break;
        int code = fetch_url(job, k_endpoints[i]);
        if (code != 200 || job->overflow || job->used == 0u || memchr(job->body, 0, job->used)) {
            continue;
        }
        char iana[48];
        int off_min = 0;
        bool has_off = false;
        if (!mp_tz_parse_json(job->body, iana, sizeof(iana), &off_min, &has_off)) {
            continue;
        }
        if (mp_tz_resolve(iana, has_off, off_min, &job->idx, &job->custom_min)) {
            job->ok = true;
            if (!job->geo_ok) {
                job->geo_ok = mp_tz_parse_geo(job->body, &job->geo);
            }
#ifdef ESP_PLATFORM
            ESP_LOGI("mp_tz", "detected iana=%s off=%dmin idx=%u geo=%d via ep=%u",
                     iana[0] ? iana : "-", off_min, (unsigned)job->idx,
                     (int)job->geo_ok, (unsigned)i);
#endif
            break;
        }
        if (!job->geo_ok) {
            job->geo_ok = mp_tz_parse_geo(job->body, &job->geo);
        }
    }
    s_result = job;
    int running = PH_RUNNING;
    if (!atomic_compare_exchange_strong_explicit(&s_phase, &running, PH_READY,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        s_result = NULL;
        free(job);
        atomic_store_explicit(&s_phase, PH_IDLE, memory_order_release);
    }
}

#ifdef ESP_PLATFORM
static void worker(void *arg)
{
    run_job((tz_job_t *)arg);
    vTaskDeleteWithCaps(NULL);
}
#else
static void *worker(void *arg)
{
    run_job((tz_job_t *)arg);
    return NULL;
}
#endif

static bool start_job(void)
{
#ifndef ESP_PLATFORM
    if (host_offline()) {
        atomic_store_explicit(&s_state, MP_TZ_NET_ERR, memory_order_release);
        return false;
    }
#endif
    int idle = PH_IDLE;
    if (!atomic_compare_exchange_strong_explicit(&s_phase, &idle, PH_RUNNING,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        return false;
    }
#ifdef ESP_PLATFORM
    tz_job_t *job = (tz_job_t *)heap_caps_calloc(1u, sizeof(*job),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    tz_job_t *job = (tz_job_t *)calloc(1u, sizeof(*job));
#endif
    if (job) {
        atomic_store_explicit(&s_state, MP_TZ_NET_BUSY, memory_order_release);
#ifdef ESP_PLATFORM
        if (xTaskCreatePinnedToCoreWithCaps(worker, "mp_tz", 8192u, job, 2, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
            return true;
        }
#else
        pthread_t tid;
        if (pthread_create(&tid, NULL, worker, job) == 0) {
            pthread_detach(tid);
            return true;
        }
#endif
        free(job);
    }
    atomic_store_explicit(&s_state, MP_TZ_NET_ERR, memory_order_release);
    atomic_store_explicit(&s_phase, PH_IDLE, memory_order_release);
    return false;
}

static tz_job_t *take_ready(void)
{
    if (atomic_load_explicit(&s_phase, memory_order_acquire) != PH_READY) return NULL;
    tz_job_t *job = s_result;
    s_result = NULL;
    atomic_store_explicit(&s_phase, PH_IDLE, memory_order_release);
    return job;
}

void mp_tz_net_init(void)
{
    s_auto_done = false;
    s_ever_succeeded = false;
    s_was_online = false;
    s_retries = 0u;
    s_next_try_ms = 0u;
    s_last_attempt_ms = 0u;
    s_last_ssid[0] = '\0';
    geo_lock();
    memset(&s_geo, 0, sizeof(s_geo));
    geo_unlock();
    if (atomic_load_explicit(&s_phase, memory_order_acquire) == PH_IDLE) {
        atomic_store_explicit(&s_state, MP_TZ_NET_IDLE, memory_order_release);
    }
}

void mp_tz_net_reset_auto(void)
{
    s_auto_done = false;
    s_retries = 0u;
    s_next_try_ms = 0u;
    if (atomic_load_explicit(&s_phase, memory_order_acquire) == PH_IDLE) {
        atomic_store_explicit(&s_state, MP_TZ_NET_IDLE, memory_order_release);
    }
}

void mp_tz_net_stop(void)
{
    int running = PH_RUNNING;
    if (!atomic_compare_exchange_strong_explicit(&s_phase, &running, PH_CANCELLED,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        free(take_ready());
    }
    atomic_store_explicit(&s_state, MP_TZ_NET_IDLE, memory_order_release);
}

void mp_tz_net_wait_idle(uint32_t timeout_ms)
{
    mp_tz_net_stop();
#ifdef ESP_PLATFORM
    const TickType_t start = xTaskGetTickCount();
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        int ph = atomic_load_explicit(&s_phase, memory_order_acquire);
        if (ph == PH_IDLE) return;
        if (ph == PH_READY) {
            free(take_ready());
            return;
        }
        if ((TickType_t)(xTaskGetTickCount() - start) >= limit) return;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
#else
    uint32_t waited = 0u;
    struct timespec ts = {0, 5000000L};
    while (waited < timeout_ms) {
        int ph = atomic_load_explicit(&s_phase, memory_order_acquire);
        if (ph == PH_IDLE) return;
        if (ph == PH_READY) {
            free(take_ready());
            return;
        }
        nanosleep(&ts, NULL);
        waited += 5u;
    }
    free(take_ready());
#endif
}

bool mp_tz_net_request_now(void)
{
    if (atomic_load_explicit(&s_phase, memory_order_acquire) == PH_RUNNING) return true;
    free(take_ready());
    s_retries = 0u;
    s_next_try_ms = 0u;
    return start_job();
}

bool mp_tz_net_request_geo(void)
{
    geo_lock();
    bool have = s_geo.valid;
    geo_unlock();
    if (have) return true;
    if (atomic_load_explicit(&s_phase, memory_order_acquire) == PH_RUNNING) return true;
    return start_job();
}

bool mp_tz_net_get_geo(mp_geo_t *out)
{
    if (!out) return false;
    geo_lock();
    *out = s_geo;
    geo_unlock();
    return out->valid;
}

mp_tz_net_state_t mp_tz_net_state(void)
{
    return (mp_tz_net_state_t)atomic_load_explicit(&s_state, memory_order_acquire);
}

bool mp_tz_net_tick(mp_shell_t *sh, uint32_t now_ms)
{
    bool applied = false;
    tz_job_t *job = take_ready();
    if (job) {
        if (job->geo_ok) {
            geo_lock();
            s_geo = job->geo;
            geo_unlock();
        }
        if (job->ok && sh && sh->store && mp_tz_is_auto(sh->store)) {
            uint8_t prev_idx = mp_tz_get_index(sh->store);
            int16_t prev_off = mp_tz_get_custom_min(sh->store);
            bool prev_det = mp_tz_is_detected(sh->store);
            mp_tz_set_detected(sh->store, job->idx, job->custom_min);
            bool tz_changed = mp_tz_apply(sh->store);
            if (tz_changed || !prev_det || prev_idx != job->idx || prev_off != job->custom_min) {
                applied = true;
            }
            s_auto_done = true;
            s_ever_succeeded = true;
            s_retries = 0u;
            atomic_store_explicit(&s_state, MP_TZ_NET_OK, memory_order_release);
        } else if (!job->ok) {
            atomic_store_explicit(&s_state, MP_TZ_NET_ERR, memory_order_release);
            if (sh && sh->store && mp_tz_is_auto(sh->store) && s_retries < TZ_MAX_RETRIES) {
                uint32_t backoff = 30000u << s_retries; /* 30s, 60s, 120s */
                s_next_try_ms = deadline_after(now_ms, backoff);
                ++s_retries;
            } else {
                s_auto_done = true;
            }
        } else {
            /* User switched to Manual mid-flight: discard stale IP result. */
            atomic_store_explicit(&s_state, MP_TZ_NET_IDLE, memory_order_release);
        }
        free(job);
    }

    if (!sh || !sh->store) return applied;
    bool online = sh->sensors.wifi_online;
    if (!online) {
        s_was_online = false;
        return applied;
    }

    bool fresh_online = !s_was_online;
    s_was_online = true;
    bool ssid_changed = false;
    bool have_ssid = sh->sensors.wifi_ssid[0] != '\0';
    bool ssid_diff = have_ssid &&
        strncmp(s_last_ssid, sh->sensors.wifi_ssid, sizeof(s_last_ssid) - 1u) != 0;
    if (ssid_diff) {
        if (s_last_ssid[0] == '\0') {
            snprintf(s_last_ssid, sizeof(s_last_ssid), "%.32s", sh->sensors.wifi_ssid);
        } else if (!s_auto_done || (uint32_t)(now_ms - s_last_attempt_ms) >= TZ_SSID_COOLDOWN_MS) {
            ssid_changed = true;
            snprintf(s_last_ssid, sizeof(s_last_ssid), "%.32s", sh->sensors.wifi_ssid);
            geo_lock();
            memset(&s_geo, 0, sizeof(s_geo));
            geo_unlock();
        }
    }

    if (!mp_tz_is_auto(sh->store)) return applied;

#ifndef ESP_PLATFORM
    /* Keep host tests and headless renders strictly offline unless opted in. */
    const char *sim_auto = getenv("MP_TZ_AUTO_SIM");
    if (!sim_auto || !sim_auto[0]) return applied;
#endif

    if (ssid_changed && s_auto_done) {
        s_auto_done = false;
        s_retries = 0u;
        s_next_try_ms = deadline_after(now_ms, TZ_ONLINE_DELAY_MS);
    } else if (fresh_online && s_auto_done && !s_ever_succeeded &&
               (uint32_t)(now_ms - s_last_attempt_ms) >= TZ_SSID_COOLDOWN_MS) {
        /* Allow retrying after reconnect (e.g. after passing a captive portal). */
        s_auto_done = false;
        s_retries = 0u;
        s_next_try_ms = deadline_after(now_ms, TZ_ONLINE_DELAY_MS);
    } else if (fresh_online && !s_auto_done && s_next_try_ms == 0u) {
        /* Delay slightly after Wi-Fi link-up to avoid TLS peak alongside XiaoZhi. */
        s_next_try_ms = deadline_after(now_ms, TZ_ONLINE_DELAY_MS);
    }

    if (!s_auto_done && atomic_load_explicit(&s_phase, memory_order_acquire) == PH_IDLE &&
        due(now_ms, s_next_try_ms)) {
        s_last_attempt_ms = now_ms;
        if (!start_job()) {
            s_next_try_ms = deadline_after(now_ms, 30000u);
        }
    }
    return applied;
}
