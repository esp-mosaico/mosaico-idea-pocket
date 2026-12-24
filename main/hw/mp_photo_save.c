// SPDX-License-Identifier: Apache-2.0
#if defined(ESP_PLATFORM) && !defined(LOG_LOCAL_LEVEL)
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "mp_photo_save.h"
#include "mp_hw_bridge.h"
#include "mp_storage_nand.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#else
#include <pthread.h>
#endif

/* One immutable frame being written and at most one waiting. The UI owns
 * both allocations. Only the completion status is written by the worker. */
typedef struct {
    int w, h;
#ifdef ESP_PLATFORM
    int64_t shutter_us;
#endif
    uint32_t epoch;
    bool mirror, sentry;
    uint16_t pixels[];
} photo_frame_t;

enum { PHOTO_WRITING, PHOTO_SAVED, PHOTO_FAILED };
static struct {
    photo_frame_t *active, *next;
    atomic_int status;
#ifndef ESP_PLATFORM
    pthread_t thread;
#endif
} job;

bool mp_photo_save_pending(void)
{
    return job.active != NULL;
}

bool mp_photo_save_full(void)
{
    return job.next != NULL;
}

const uint16_t *mp_photo_save_preview(int *w, int *h, bool *mirror)
{
    const photo_frame_t *frame = job.next ? job.next : job.active;
    if (!frame || !w || !h || !mirror) return NULL;
    *w = frame->w;
    *h = frame->h;
    *mirror = frame->mirror;
    return frame->pixels;
}

#ifdef ESP_PLATFORM
static void write_photo(void *arg)
#else
static void *write_photo(void *arg)
#endif
{
    const photo_frame_t *frame = arg;
#ifdef ESP_PLATFORM
    int64_t start = esp_timer_get_time();
#endif
    bool ok = mp_storage_photo_save(frame->pixels, frame->w, frame->h, frame->mirror,
                                    frame->sentry, frame->epoch, NULL, 0);
#ifdef ESP_PLATFORM
    int64_t done = esp_timer_get_time();
    ESP_LOGI("mp_photo", "write ok=%d ms=%u total_ms=%u", ok,
             (unsigned)((done - start) / 1000), (unsigned)((done - frame->shutter_us) / 1000));
#endif
    atomic_store(&job.status, ok ? PHOTO_SAVED : PHOTO_FAILED);
#ifdef ESP_PLATFORM
    vTaskDelete(NULL);
#else
    return NULL;
#endif
}

static bool start_writer(photo_frame_t *frame)
{
    job.active = frame;
    atomic_store(&job.status, PHOTO_WRITING);
#ifdef ESP_PLATFORM
    bool started = xTaskCreate(write_photo, "mp_photo", 10240, frame, 3, NULL) == pdPASS;
#else
    bool started = pthread_create(&job.thread, NULL, write_photo, frame) == 0;
#endif
    if (!started) {
        free(frame);
        job.active = NULL;
    }
    return started;
}

static void report(mp_ctx_t *ctx, bool ok, bool sentry, uint32_t epoch, bool persistent)
{
    if (!ok) {
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Save failed" : "照片保存失败");
    } else if (sentry) {
        ctx->store->sentry_events_total++;
        ctx->store->sentry_last_epoch_s = epoch;
        if (ctx->request_save) ctx->request_save(ctx);
    } else if (ctx->toast) {
        char msg[48];
        snprintf(msg, sizeof(msg), persistent
            ? (ctx->lang_en ? "Saved #%02d" : "已保存照片 #%02d")
            : (ctx->lang_en ? "In memory #%02d" : "仅暂存照片 #%02d"), mp_hw_photo_count());
        ctx->toast(ctx, msg);
    }
}

bool mp_photo_save_start(mp_ctx_t *ctx, const uint16_t *pixels, int w, int h,
                         bool mirror, bool sentry)
{
    if (job.next || !ctx || !pixels || w < 1 || h < 1 || w > 240 || h > 180) return false;
    uint32_t epoch = (ctx->sensors && ctx->sensors->epoch_s) ? ctx->sensors->epoch_s : mp_hw_current_epoch_s();
    if (!mp_storage_is_mounted()) {
        /* The RAM-only gallery is UI-owned and performs no file I/O unless async NAND mount finishes. */
        if (!mp_hw_camera_save_ex(ctx, pixels, w, h, mirror, sentry, NULL, 0)) return false;
        report(ctx, true, sentry, epoch, mp_storage_is_mounted());
        return true;
    }
    size_t bytes = (size_t)w * h * sizeof(*pixels);
#ifdef ESP_PLATFORM
    int64_t start = esp_timer_get_time();
    photo_frame_t *frame = heap_caps_malloc(sizeof(*frame) + bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    photo_frame_t *frame = malloc(sizeof(*frame) + bytes);
#endif
    if (!frame) return false;
#ifdef ESP_PLATFORM
    frame->shutter_us = start;
#endif
    frame->w = w;
    frame->h = h;
    frame->mirror = mirror;
    frame->sentry = sentry;
    frame->epoch = epoch;
    memcpy(frame->pixels, pixels, bytes);
    if (job.active) job.next = frame;
    else if (!start_writer(frame)) return false;
#ifdef ESP_PLATFORM
    ESP_LOGI("mp_photo", "shutter queued=%d us=%u", job.next ? 2 : 1, (unsigned)(esp_timer_get_time() - start));
#endif
    return true;
}

static void finish_writer(mp_ctx_t *ctx)
{
#ifndef ESP_PLATFORM
    pthread_join(job.thread, NULL);
#endif
    if (ctx) report(ctx, atomic_load(&job.status) == PHOTO_SAVED, job.active->sentry, job.active->epoch,
                    mp_storage_is_mounted());
    free(job.active);
    job.active = NULL;
    if (job.next) {
        photo_frame_t *next = job.next;
        job.next = NULL;
        if (!start_writer(next) && ctx) report(ctx, false, false, 0, true);
    }
}

bool mp_photo_save_tick(mp_ctx_t *ctx)
{
    if (!job.active || atomic_load(&job.status) == PHOTO_WRITING) return false;
    finish_writer(ctx);
    return true;
}

/* Only teardown may wait for disk I/O. Leaving Camera does not call this. */
void mp_photo_save_drain(void)
{
    while (job.active) {
#ifdef ESP_PLATFORM
        while (atomic_load(&job.status) == PHOTO_WRITING) vTaskDelay(1);
#endif
        finish_writer(NULL);
    }
}
