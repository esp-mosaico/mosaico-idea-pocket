// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif

#include "mp_bfans_net.h"
#include "mp_vibe.h"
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
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs.h"
#include <strings.h>
#else
#include <pthread.h>
#endif

#define STATS_URL "https://api.bilibili.com/x/relation/stat?vmid="
#define RESPONSE_CAP 4096u
#define CLOCK_FLOOR UINT64_C(1577836800)
#define CLOCK_CEILING UINT64_C(4102444800)
#define CHECKPOINT_SECONDS 900u

bool mp_fans_valid_uid(const char *uid)
{
    if (!uid || uid[0] < '1' || uid[0] > '9') return false;
    for (size_t i = 0; uid[i]; ++i) {
        if (i >= B_FANS_UID_DIGITS || uid[i] < '0' || uid[i] > '9') return false;
    }
    return true;
}

/* Read a bounded JSON object without passing large decimal UIDs through double.
 * Capture only direct fields of the root and data, rejecting duplicates. */
typedef struct {
    const char *start;
    size_t len;
} token_t;

typedef struct {
    token_t code, mid, follower, data;
} fields_t;

static const char *skip_space(const char *p)
{
    return p + strspn(p, " \n\r\t");
}

static const char *skip_string(const char *p)
{
    if (*p != '"') return NULL;
    for (++p; *p; ++p) {
        if (*p == '"') return p + 1;
        if ((unsigned char)*p < 32) return NULL;
        if (*p == '\\') {
            ++p;
            if (!*p) return NULL;
            if (*p == 'u') {
                for (int n = 0; n < 4; ++n) {
                    ++p;
                    if (!*p || !strchr("0123456789abcdefABCDEF", *p)) return NULL;
                }
            } else if (!strchr("\"\\/bfnrt", *p)) return NULL;
        }
    }
    return NULL;
}

static bool equal(token_t t, const char *s)
{
    return t.start && t.len == strlen(s) && memcmp(t.start, s, t.len) == 0;
}

static const char *skip_value(const char *p, unsigned depth, fields_t *fields, bool data)
{
    if (depth > 8) return NULL;
    if (*p == '"') return skip_string(p);
    if (*p != '{' && *p != '[') {
        if (!strncmp(p, "null", 4) || !strncmp(p, "true", 4)) return p + 4;
        if (!strncmp(p, "false", 5)) return p + 5;
        if (*p == '-') ++p;
        if (*p < '0' || *p > '9') return NULL;
        p = (*p == '0') ? (p + 1) : (p + strspn(p, "0123456789"));
        if (*p == '.') {
            ++p;
            if (*p < '0' || *p > '9') return NULL;
            p += strspn(p, "0123456789");
        }
        if (*p == 'e' || *p == 'E') {
            ++p;
            if (*p == '+' || *p == '-') ++p;
            if (*p < '0' || *p > '9') return NULL;
            p += strspn(p, "0123456789");
        }
        return p;
    }
    char end = *p == '{' ? '}' : ']';
    p = skip_space(p + 1);
    if (*p == end) return p + 1;
    for (;;) {
        token_t *field = NULL;
        if (end == '}') {
            const char *after = skip_string(p);
            if (!after) return NULL;
            token_t key = {p + 1, (size_t)(after - p - 2)};
            if (depth == 0 && equal(key, "code")) field = &fields->code;
            if (depth == 0 && equal(key, "data")) field = &fields->data;
            if (data && equal(key, "mid")) field = &fields->mid;
            if (data && equal(key, "follower")) field = &fields->follower;
            p = skip_space(after);
            if (*p != ':') return NULL;
            p = skip_space(p + 1);
        }
        const char *start = p;
        p = skip_value(p, depth + 1, fields, field == &fields->data);
        if (!p) return NULL;
        if (field) {
            if (field->start) return NULL;
            *field = (token_t){start, (size_t)(p - start)};
        }
        p = skip_space(p);
        if (*p == end) return p + 1;
        if (*p != ',') return NULL;
        p = skip_space(p + 1);
    }
}

mp_fans_status_t mp_fans_parse(const char *json, int http, const char *uid, uint64_t *count)
{
    if (http == 403 || http == 412 || http == 429) return MP_FANS_LIMITED;
    if (http == 404) return MP_FANS_ACCOUNT;
    if (http != 200) return MP_FANS_OFFLINE;
    if (!json || !count || !mp_fans_valid_uid(uid)) return MP_FANS_INVALID;
    fields_t f = {0};
    const char *p = skip_space(json);
    if (*p != '{') return MP_FANS_INVALID;
    p = skip_value(p, 0, &f, false);
    if (!p || *skip_space(p)) return MP_FANS_INVALID;
    if (equal(f.code, "-412") || equal(f.code, "-352") || equal(f.code, "-509")) return MP_FANS_LIMITED;
    if (equal(f.code, "-404") || equal(f.code, "-400")) return MP_FANS_ACCOUNT;
    if (!equal(f.code, "0") || !equal(f.mid, uid) || !f.follower.len || f.follower.len > 10)
        return MP_FANS_INVALID;
    uint64_t n = 0;
    for (size_t i = 0; i < f.follower.len; ++i) {
        char ch = f.follower.start[i];
        if (ch < '0' || ch > '9') return MP_FANS_INVALID;
        n = n * 10 + (unsigned)(ch - '0');
    }
    if (n > B_FANS_MAX_COUNT) return MP_FANS_INVALID;
    *count = n;
    return MP_FANS_LIVE;
}

static uint32_t china_day(uint64_t seconds)
{
    return (uint32_t)((seconds + 8u * 3600u) / 86400u);
}

bool mp_fans_log_valid(const mp_fans_log_t *log, const char *uid)
{
    if (!log || !mp_fans_valid_uid(uid) || !memchr(log->uid, 0, sizeof(log->uid)) ||
        strcmp(uid, log->uid) || !log->history_count || log->history_count > B_FANS_HISTORY ||
        log->observed_at_s < CLOCK_FLOOR || log->observed_at_s >= CLOCK_CEILING ||
        log->saved_at_s > log->observed_at_s) return false;
    for (unsigned i = 0; i < log->history_count; ++i) {
        const b_fans_day_t *d = &log->history[i];
        if (d->first > B_FANS_MAX_COUNT || d->last > B_FANS_MAX_COUNT || d->baseline_known > 1 ||
            d->day < china_day(CLOCK_FLOOR)) return false;
        if (i && (d->day <= d[-1].day || (d->baseline_known &&
            (d->day != d[-1].day + 1 || d->first != d[-1].last)))) return false;
    }
    return log->history[log->history_count - 1].day == china_day(log->observed_at_s);
}

bool mp_fans_record(mp_fans_log_t *log, uint64_t count, uint64_t seconds)
{
    if (!log || seconds < CLOCK_FLOOR || seconds >= CLOCK_CEILING || seconds <= log->observed_at_s ||
        count > B_FANS_MAX_COUNT || log->history_count > B_FANS_HISTORY) return false;
    uint32_t day = china_day(seconds);
    b_fans_day_t *last = log->history_count ? &log->history[log->history_count - 1] : NULL;
    if (last && last->day == day) {
        last->last = count;
    } else {
        bool known = last && last->day + 1 == day;
        uint64_t first = known ? last->last : count;
        if (log->history_count == B_FANS_HISTORY) {
            memmove(log->history, log->history + 1, (B_FANS_HISTORY - 1) * sizeof(*last));
            --log->history_count;
        }
        log->history[log->history_count++] = (b_fans_day_t){first, count, day, known};
    }
    log->observed_at_s = seconds;
    return true;
}

/* One bounded, self-terminating worker. A switch can invalidate a result, but
 * the worker never reads memory owned by the next foreground application. */
enum { IDLE, RUNNING, READY, CANCELLED };
static atomic_int s_phase;
static mp_fans_result_t *s_result;

typedef struct {
    mp_fans_result_t result;
    bool overflow;
    uint64_t server_time;
    size_t used;
    union {
        mp_fans_log_t cached;
        char body[RESPONSE_CAP + 1];
    };
} fans_job_t;

#ifdef ESP_PLATFORM
static bool leap(int y) { return y%4==0 && (y%100!=0 || y%400==0); }
static uint64_t calendar_seconds(int y, int mo, int d, int h, int mi, int s)
{
    static const int md[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(y<2020 || y>2200 || mo<1 || mo>12 || d<1 ||
       d>md[mo-1]+(mo==2 && leap(y)) || h<0 || h>23 || mi<0 || mi>59 ||
       s<0 || s>59) return 0;
    uint64_t days=0;
    for(int year=1970;year<y;++year) days+=365+leap(year);
    for(int month=1;month<mo;++month) days+=md[month-1]+(month==2 && leap(y));
    return (days+(unsigned)d-1U)*86400U+(unsigned)h*3600U+
        (unsigned)mi*60U+(unsigned)s;
}
static uint64_t http_date_seconds(const char *value)
{
    static const char *months="JanFebMarAprMayJunJulAugSepOctNovDec";
    char month[4]={0};
    int y,d,h,mi,s;
    if(!value || sscanf(value,"%*3s, %2d %3s %4d %2d:%2d:%2d GMT",
                        &d,month,&y,&h,&mi,&s)!=6) return 0;
    const char *found=strstr(months,month);
    if(!found || ((found-months)%3)!=0) return 0;
    return calendar_seconds(y,(int)((found-months)/3)+1,d,h,mi,s);
}

static esp_err_t receive(esp_http_client_event_t *event)
{
    fans_job_t *job = event->user_data;
    if (atomic_load(&s_phase) == CANCELLED) return ESP_FAIL;
    if (event->event_id == HTTP_EVENT_ON_DATA) {
        if (event->data_len < 0 || (size_t)event->data_len > RESPONSE_CAP - job->used) {
            job->overflow = true;
            return ESP_ERR_INVALID_SIZE;
        }
        if (event->data_len) {
            memcpy(job->body + job->used, event->data, (size_t)event->data_len);
            job->used += (size_t)event->data_len;
        }
    } else if (event->event_id == HTTP_EVENT_ON_HEADER && event->header_key &&
               !strcasecmp(event->header_key, "Date")) {
        job->server_time = http_date_seconds(event->header_value);
    }
    return ESP_OK;
}

static int fetch(fans_job_t *job)
{
    char url[96];
    snprintf(url, sizeof(url), STATS_URL "%s", job->result.log.uid);
    esp_http_client_config_t cfg = {
        .url = url, .timeout_ms = 6000, .buffer_size = 1024, .buffer_size_tx = 512,
        .disable_auto_redirect = true, .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "ESP-Mosaico-BFans/1.0", .event_handler = receive, .user_data = job,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return 0;
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_err_t err = esp_http_client_perform(client);
    int http = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    return err == ESP_OK ? http : 0;
}

static bool cache_io(unsigned slot, mp_fans_log_t *log, bool write)
{
    char key[16];
    snprintf(key, sizeof(key), "pf_v1_%u", slot);
    nvs_handle_t nvs;
    if (nvs_open(MP_NVS_NS, write ? NVS_READWRITE : NVS_READONLY, &nvs) == ESP_OK) {
        size_t size = sizeof(*log);
        bool ok = write ? nvs_set_blob(nvs, key, log, size) == ESP_OK && nvs_commit(nvs) == ESP_OK
                        : nvs_get_blob(nvs, key, log, &size) == ESP_OK && size == sizeof(*log);
        nvs_close(nvs);
        if (ok || write) return ok;
    } else if (write) {
        return false;
    }
    /* One-time lossless migration from legacy `pocket_fans` namespace. */
    char old_key[16];
    snprintf(old_key, sizeof(old_key), "v1_%u", slot);
    if (nvs_open("pocket_fans", NVS_READONLY, &nvs) != ESP_OK) return false;
    size_t size = sizeof(*log);
    bool ok = nvs_get_blob(nvs, old_key, log, &size) == ESP_OK && size == sizeof(*log);
    nvs_close(nvs);
    if (ok && nvs_open(MP_NVS_NS, NVS_READWRITE, &nvs) == ESP_OK) {
        bool copied = nvs_set_blob(nvs, key, log, sizeof(*log)) == ESP_OK && nvs_commit(nvs) == ESP_OK;
        nvs_close(nvs);
        if (copied && nvs_open("pocket_fans", NVS_READWRITE, &nvs) == ESP_OK) {
            (void)nvs_erase_key(nvs, old_key);
            (void)nvs_commit(nvs);
            nvs_close(nvs);
        }
    }
    return ok;
}
#else
static int fetch(fans_job_t *job)
{
    /* The only variable part of the URL has already passed strict decimal validation. */
    if (getenv("MP_BFANS_OFFLINE_TEST")) return 0;
    char command[336];
    snprintf(command, sizeof(command),
             "curl -q -s --max-time 6 -H 'Accept: application/json' -A 'ESP-Mosaico-BFans-Sim/1.0' "
             "-w '%%{http_code}' '" STATS_URL "%s'", job->result.log.uid);
    FILE *stream = popen(command, "r");
    if (!stream) return 0;
    size_t n = fread(job->body, 1, sizeof(job->body), stream);
    if (pclose(stream) != 0 || n < 3 || n == sizeof(job->body)) return 0;
    job->used = n - 3;
    int http = atoi(job->body + job->used);
    job->body[job->used] = 0;
    return http;
}

static bool cache_io(unsigned slot, mp_fans_log_t *log, bool write)
{
    const char *dir = getenv("MP_BFANS_CACHE_DIR");
#ifdef MP_BFANS_CACHE_DIR
    if (!dir) dir = MP_BFANS_CACHE_DIR;
#endif
    if (!dir || !*dir) return false;
    char path[1024];
    int n = snprintf(path, sizeof(path), "%s/fans_v1_%u.bin", dir, slot);
    if (n < 0 || (size_t)n >= sizeof(path)) return false;
    FILE *f = fopen(path, write ? "wb" : "rb");
    if (!f) return false;
    bool ok = write ? fwrite(log, sizeof(*log), 1, f) == 1
                    : fread(log, sizeof(*log), 1, f) == 1 && fgetc(f) == EOF;
    return fclose(f) == 0 && ok;
}
#endif

static void run_job(fans_job_t *job)
{
    mp_fans_result_t *result = &job->result;
    mp_fans_log_t *log = &result->log;
    if (result->kind == MP_FANS_LOAD) {
        result->status = MP_FANS_WAITING;
        if (cache_io(result->slot, &job->cached, false)) {
            const mp_fans_log_t *saved = &job->cached;
            /* The custom slot doubles as the saved subscription, even before
             * its first successful read. Never trust an unterminated UID. */
            if (result->slot == BF_CUSTOM_UID && memchr(saved->uid, 0, sizeof(saved->uid)) &&
                mp_fans_valid_uid(saved->uid)) {
                memcpy(log->uid, saved->uid, sizeof(log->uid));
            }
            if (mp_fans_log_valid(saved, log->uid)) *log = *saved;
        }
    } else if (result->kind == MP_FANS_SAVE_CUSTOM) {
        /* A zeroed record explicitly unsubscribes the previous custom UID. */
        result->status = (atomic_load(&s_phase) == RUNNING && cache_io(result->slot, log, true))
                         ? MP_FANS_WAITING : MP_FANS_INVALID;
    } else if (atomic_load(&s_phase) == RUNNING) {
        int http = fetch(job);
        uint64_t count = 0;
        if (http == 412 || http == 429 || http == 403) {
            result->status = MP_FANS_LIMITED;
        } else {
            result->status = job->overflow || memchr(job->body, 0, job->used) ? MP_FANS_INVALID
                           : mp_fans_parse(job->body, http, log->uid, &count);
        }
        if (result->status == MP_FANS_LIVE) {
            time_t now = time(NULL);
            uint64_t seconds = now >= (time_t)CLOCK_FLOOR ? (uint64_t)now : job->server_time;
            if (seconds == log->observed_at_s && log->history_count) {
                /* A rapid return to the app can issue a second read in the same second. */
                if (count != log->history[log->history_count - 1].last) result->status = MP_FANS_CLOCK;
            } else if (!mp_fans_record(log, count, seconds)) {
                result->status = MP_FANS_CLOCK;
            } else if (atomic_load(&s_phase) == RUNNING &&
                       (china_day(log->saved_at_s) != china_day(seconds) ||
                        seconds - log->saved_at_s >= CHECKPOINT_SECONDS)) {
                uint64_t prev = log->saved_at_s;
                log->saved_at_s = seconds;
                if (!cache_io(result->slot, log, true)) {
                    log->saved_at_s = prev;
#ifdef ESP_PLATFORM
                    ESP_LOGW("mp_bfans", "Could not save history for slot %u", result->slot);
#endif
                }
            }
        }
#ifdef ESP_PLATFORM
        ESP_LOGI("mp_bfans", "slot=%u bg=%d http=%d state=%d followers=%llu days=%u", result->slot,
                 result->kind == MP_FANS_FETCH_BACKGROUND, http,
                 result->status, (unsigned long long)count, (unsigned)log->history_count);
#endif
    }

    s_result = result;
    int running = RUNNING;
    if (!atomic_compare_exchange_strong(&s_phase, &running, READY)) {
        s_result = NULL;
        free(job);
        atomic_store(&s_phase, IDLE);
    }
}

#ifdef ESP_PLATFORM
static void worker(void *job)
{
    run_job(job);
    vTaskDeleteWithCaps(NULL);
}
#else
static void *worker(void *job)
{
    run_job(job);
    return NULL;
}
#endif

bool mp_fans_request(unsigned slot, const mp_fans_log_t *log, mp_fans_job_kind_t kind)
{
    if (!log || slot >= BF_SLOTS || (kind == MP_FANS_SAVE_CUSTOM && slot != BF_CUSTOM_UID)) return false;
    bool empty_custom = slot == BF_CUSTOM_UID && !log->uid[0] &&
                        (kind == MP_FANS_LOAD || kind == MP_FANS_SAVE_CUSTOM);
    if (!empty_custom && !mp_fans_valid_uid(log->uid)) return false;
    int idle = IDLE;
    if (!atomic_compare_exchange_strong(&s_phase, &idle, RUNNING)) return false;
#ifdef ESP_PLATFORM
    fans_job_t *job = heap_caps_calloc(1, sizeof(*job), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    fans_job_t *job = calloc(1, sizeof(*job));
#endif
    if (job) {
        job->result.slot = slot;
        job->result.log = *log;
        job->result.kind = kind;
#ifdef ESP_PLATFORM
        if (xTaskCreatePinnedToCoreWithCaps(worker, "mp_fans", 8192, job, 3, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return true;
#else
        pthread_t tid;
        if (pthread_create(&tid, NULL, worker, job) == 0) {
            pthread_detach(tid);
            return true;
        }
#endif
        free(job);
    }
    atomic_store(&s_phase, IDLE);
    return false;
}

mp_fans_result_t *mp_fans_poll(void)
{
    if (atomic_load(&s_phase) != READY) return NULL;
    mp_fans_result_t *result = s_result;
    s_result = NULL;
    atomic_store(&s_phase, IDLE);
    return result;
}

void mp_fans_release(mp_fans_result_t *result)
{
    free(result);
}

void mp_fans_stop(void)
{
    int running = RUNNING;
    if (!atomic_compare_exchange_strong(&s_phase, &running, CANCELLED)) mp_fans_release(mp_fans_poll());
}

void mp_fans_wait_idle(uint32_t timeout_ms)
{
    mp_fans_stop();
#ifdef ESP_PLATFORM
    const TickType_t start = xTaskGetTickCount();
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        int ph = atomic_load(&s_phase);
        if (ph == IDLE) return;
        if (ph == READY) {
            mp_fans_release(mp_fans_poll());
            return;
        }
        if ((TickType_t)(xTaskGetTickCount() - start) >= limit) return;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
#else
    (void)timeout_ms;
    mp_fans_release(mp_fans_poll());
#endif
}
