// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif
#include "mp_nettest.h"
#include "mp_assets.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define NT_LOCK()   portENTER_CRITICAL(&s_mux)
#define NT_UNLOCK() portEXIT_CRITICAL(&s_mux)
#else
#include <pthread.h>
static pthread_mutex_t s_mux = PTHREAD_MUTEX_INITIALIZER;
#define NT_LOCK()   pthread_mutex_lock(&s_mux)
#define NT_UNLOCK() pthread_mutex_unlock(&s_mux)
#endif

typedef struct {
    const char *zh;
    const char *en;
    const char *down_url;
    const char *up_url;
} nt_preset_t;

static const nt_preset_t k_presets[] = {
    {"Cloudflare (全球)", "Cloudflare",
     "https://speed.cloudflare.com/__down?bytes=2097152",
     "https://speed.cloudflare.com/__up"},
    {"CacheFly (CDN)",    "CacheFly",
     "https://cachefly.cachefly.net/1mb.test",
     NULL},
};

typedef struct {
    const char *zh;
    const char *en;
    const char *url;
} nt_probe_def_t;

static const nt_probe_def_t k_probe_defs[MP_NT_PROBES] = {
    {"天气 Open-Meteo", "Open-Meteo", "https://api.open-meteo.com/v1/forecast?latitude=0&longitude=0"},
    {"电台目录",        "Radio API",  "https://de1.api.radio-browser.info/"},
    {"连通检测",        "Huawei Check","https://connectivitycheck.platform.hicloud.com/generate_204"},
};

static mp_nt_snapshot_t s_snap;
static atomic_uint s_gen;
#ifdef ESP_PLATFORM
static atomic_bool s_running;
#endif

unsigned mp_nettest_preset_count(void) { return (unsigned)(sizeof(k_presets) / sizeof(k_presets[0])); }

const char *mp_nettest_preset_name(uint8_t preset, bool en)
{
    if (preset >= mp_nettest_preset_count()) preset = 0u;
    return en ? k_presets[preset].en : k_presets[preset].zh;
}

uint32_t mp_nettest_calc_kbps(uint64_t bytes, uint64_t elapsed_us)
{
    if (bytes == 0u || elapsed_us < 1000u) return 0u;
    uint64_t bits_per_sec = (bytes * 8ULL * 1000000ULL) / elapsed_us;
    uint64_t kbps = bits_per_sec / 1000ULL;
    return (kbps > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t)kbps;
}

static void init_probe_labels(void)
{
    for (unsigned i = 0u; i < MP_NT_PROBES; ++i) {
        s_snap.probes[i].label_zh = k_probe_defs[i].zh;
        s_snap.probes[i].label_en = k_probe_defs[i].en;
        s_snap.probes[i].ok = false;
        s_snap.probes[i].rtt_ms = 0u;
    }
}

#ifdef ESP_PLATFORM
static bool probe_head(const char *url, uint16_t *out_ms)
{
    int64_t t0 = esp_timer_get_time();
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_HEAD,
        .timeout_ms = 3500,
        .user_agent = "MosaicoPocket/1.2",
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    bool ok = (esp_http_client_perform(c) == ESP_OK);
    int code = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);
    int64_t dt = (esp_timer_get_time() - t0) / 1000LL;
    if (out_ms) *out_ms = (dt > 0 && dt < 60000) ? (uint16_t)dt : 1u;
    return ok && code >= 200 && code < 500;
}

static void nt_worker(void *arg)
{
    (void)arg;
    uint8_t *buf = mp_asset_alloc_psram(8192u);
    for (;;) {
        unsigned gen = atomic_load(&s_gen);
        uint8_t preset = 0u;
        NT_LOCK();
        preset = s_snap.preset;
        bool should_run = (s_snap.state == MP_NT_PROBING);
        NT_UNLOCK();
        if (!should_run) break;
        if (preset >= mp_nettest_preset_count()) preset = 0u;

        /* 1. Reachability & RTT probes */
        uint32_t rtt_sum = 0u, rtt_cnt = 0u;
        for (unsigned i = 0u; i < MP_NT_PROBES && atomic_load(&s_gen) == gen; ++i) {
            uint16_t ms = 0u;
            bool ok = probe_head(k_probe_defs[i].url, &ms);
            if (ok) { rtt_sum += ms; rtt_cnt++; }
            NT_LOCK();
            if (atomic_load(&s_gen) == gen) {
                s_snap.probes[i].ok = ok;
                s_snap.probes[i].rtt_ms = ok ? ms : 0u;
                if (rtt_cnt) s_snap.rtt_ms = (uint16_t)(rtt_sum / rtt_cnt);
                s_snap.progress_pct = (uint8_t)(10u + (i + 1u) * 10u);
            }
            NT_UNLOCK();
        }

        /* 2. HTTP download throughput (up to 2 MiB or 6 s) */
        if (buf && atomic_load(&s_gen) == gen) {
            NT_LOCK();
            if (atomic_load(&s_gen) == gen) {
                s_snap.state = MP_NT_DOWNLOAD;
                s_snap.sample_count = 0u;
            }
            NT_UNLOCK();
            esp_http_client_config_t cfg = {
                .url = k_presets[preset].down_url,
                .timeout_ms = 5000,
                .user_agent = "MosaicoPocket/1.2",
                .crt_bundle_attach = esp_crt_bundle_attach,
                .buffer_size = 8192,
                .buffer_size_tx = 512,
            };
            esp_http_client_handle_t c = esp_http_client_init(&cfg);
            if (c && esp_http_client_open(c, 0) == ESP_OK) {
                (void)esp_http_client_fetch_headers(c);
                int code = esp_http_client_get_status_code(c);
                if (code >= 200 && code < 300) {
                    int64_t t0 = esp_timer_get_time(), last_s = t0;
                    uint64_t total = 0u;
                    while (atomic_load(&s_gen) == gen) {
                        int r = esp_http_client_read(c, (char *)buf, 8192);
                        if (r <= 0) break;
                        total += (uint64_t)r;
                        int64_t now = esp_timer_get_time();
                        uint64_t dt = (uint64_t)(now - t0);
                        uint32_t kbps = mp_nettest_calc_kbps(total, dt);
                        if (now - last_s >= 250000LL) {
                            last_s = now;
                            NT_LOCK();
                            if (atomic_load(&s_gen) == gen) {
                                s_snap.live_kbps = kbps;
                                s_snap.down_kbps = kbps;
                                if (s_snap.sample_count < MP_NT_SAMPLES_MAX) {
                                    s_snap.samples[s_snap.sample_count++] = kbps;
                                }
                                uint32_t p = 40u + (uint32_t)((dt * 35ULL) / 6000000ULL);
                                if (p > 75u) p = 75u;
                                s_snap.progress_pct = (uint8_t)p;
                            }
                            NT_UNLOCK();
                        }
                        if (dt >= 6000000ULL || total >= 2097152ULL) break;
                    }
                    int64_t end = esp_timer_get_time();
                    uint32_t final_k = mp_nettest_calc_kbps(total, (uint64_t)(end - t0));
                    NT_LOCK();
                    if (atomic_load(&s_gen) == gen) {
                        s_snap.down_kbps = final_k;
                        s_snap.live_kbps = final_k;
                        s_snap.progress_pct = 75u;
                    }
                    NT_UNLOCK();
                }
                esp_http_client_close(c);
            }
            if (c) esp_http_client_cleanup(c);
        }

        /* 3. Optional HTTP upload throughput (up to 512 KiB or 5 s) */
        if (buf && k_presets[preset].up_url && atomic_load(&s_gen) == gen) {
            memset(buf, 0xA5, 8192u);
            NT_LOCK();
            if (atomic_load(&s_gen) == gen) {
                s_snap.state = MP_NT_UPLOAD;
                s_snap.up_supported = true;
            }
            NT_UNLOCK();
            const int total_up = 512 * 1024;
            esp_http_client_config_t cfg = {
                .url = k_presets[preset].up_url,
                .method = HTTP_METHOD_POST,
                .timeout_ms = 5000,
                .user_agent = "MosaicoPocket/1.2",
                .crt_bundle_attach = esp_crt_bundle_attach,
                .buffer_size = 2048,
                .buffer_size_tx = 4096,
            };
            esp_http_client_handle_t c = esp_http_client_init(&cfg);
            if (c && esp_http_client_open(c, total_up) == ESP_OK) {
                int64_t t0 = esp_timer_get_time();
                int sent = 0;
                while (sent < total_up && atomic_load(&s_gen) == gen) {
                    int chunk = total_up - sent;
                    if (chunk > 8192) chunk = 8192;
                    int w = esp_http_client_write(c, (const char *)buf, chunk);
                    if (w <= 0) break;
                    sent += w;
                    int64_t now = esp_timer_get_time();
                    uint64_t dt = (uint64_t)(now - t0);
                    NT_LOCK();
                    if (atomic_load(&s_gen) == gen) {
                        s_snap.up_kbps = mp_nettest_calc_kbps((uint64_t)sent, dt);
                        s_snap.live_kbps = s_snap.up_kbps;
                        s_snap.progress_pct = (uint8_t)(75u + (uint32_t)((sent * 25) / total_up));
                    }
                    NT_UNLOCK();
                    if (dt >= 5000000ULL) break;
                }
                if (sent == total_up && atomic_load(&s_gen) == gen) {
                    (void)esp_http_client_fetch_headers(c);
                }
                esp_http_client_close(c);
            }
            if (c) esp_http_client_cleanup(c);
        }

        NT_LOCK();
        if (atomic_load(&s_gen) != gen && s_snap.state == MP_NT_PROBING) {
            NT_UNLOCK();
            continue;
        }
        if (atomic_load(&s_gen) == gen) {
            s_snap.state = (s_snap.down_kbps > 0u || rtt_cnt > 0u) ? MP_NT_DONE : MP_NT_ERROR;
            s_snap.progress_pct = 100u;
        }
        atomic_store(&s_running, false);
        NT_UNLOCK();
        break;
    }
    mp_asset_free(buf);
    vTaskDeleteWithCaps(NULL);
}
#endif

void mp_nettest_start(uint8_t preset, bool wifi_online)
{
    unsigned gen = atomic_fetch_add(&s_gen, 1u) + 1u;
    NT_LOCK();
    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.preset = preset % (uint8_t)mp_nettest_preset_count();
    s_snap.up_supported = (k_presets[s_snap.preset].up_url != NULL);
    init_probe_labels();
    if (!wifi_online) {
        s_snap.state = MP_NT_OFFLINE;
        NT_UNLOCK();
        return;
    }
    s_snap.state = MP_NT_PROBING;
    s_snap.progress_pct = 5u;
#ifdef ESP_PLATFORM
    bool need_spawn = !atomic_exchange(&s_running, true);
    NT_UNLOCK();
    if (need_spawn) {
        if (xTaskCreatePinnedToCoreWithCaps(nt_worker, "mp_nettest", 8192u,
                                            (void *)(uintptr_t)gen, 3, NULL, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            NT_LOCK();
            atomic_store(&s_running, false);
            s_snap.state = MP_NT_ERROR;
            NT_UNLOCK();
        }
    }
#else
    NT_UNLOCK();
    (void)gen;
    if (getenv("MP_NET_OFFLINE_TEST")) {
        NT_LOCK(); s_snap.state = MP_NT_OFFLINE; NT_UNLOCK();
        return;
    }
    NT_LOCK();
    s_snap.state = MP_NT_DONE;
    s_snap.progress_pct = 100u;
    NT_UNLOCK();
#endif
}

void mp_nettest_cancel(void)
{
    atomic_fetch_add(&s_gen, 1u);
    NT_LOCK();
    if (s_snap.state == MP_NT_PROBING || s_snap.state == MP_NT_DOWNLOAD || s_snap.state == MP_NT_UPLOAD) {
        s_snap.state = MP_NT_IDLE;
    }
    NT_UNLOCK();
}

void mp_nettest_snapshot(mp_nt_snapshot_t *out)
{
    if (!out) return;
    NT_LOCK();
    if (!s_snap.probes[0].label_zh) init_probe_labels();
    *out = s_snap;
    NT_UNLOCK();
}
