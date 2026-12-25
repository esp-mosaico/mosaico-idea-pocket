// SPDX-License-Identifier: Apache-2.0
#if defined(ESP_PLATFORM) && !defined(LOG_LOCAL_LEVEL)
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "mp_camera_vision.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_xiaozhi_camera.h"
#include "esp_xiaozhi_chat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "mp_jpeg_enc.h"
#include "mp_mcp_tools.h"

/* Read the session ticket only on the UI thread. The network worker
 * obtains the endpoint later, after checking that this ticket is current. */
static void vision_worker(void *arg);

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK() portENTER_CRITICAL(&mux)
#define UNLOCK() portEXIT_CRITICAL(&mux)
#else
/* The host simulator and test driver run the two ends serially. */
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
#endif

static struct {
    mp_vision_frame_t *pending;
    uint32_t id, started;
    bool uploading;
    mp_vision_state_t state;
    char text[320];
} slot;

uint32_t mp_vision_session(void)
{
#ifdef ESP_PLATFORM
    return esp_xiaozhi_chat_get_vision_session(0, NULL, NULL, 0);
#else
    return 0;
#endif
}

const char *mp_vision_question(bool en)
{
    return en ? "Describe the main object and its details in English, under 25 words."
              : "请用简洁中文描述主要物体和细节，60字以内。";
}

uint32_t mp_vision_stage(const uint16_t *pixels, int w, int h, bool mirror, bool en,
                         uint32_t now, uint32_t session)
{
    if (!pixels || w <= 0 || h <= 0 || w > 240 || h > 180) return 0;
    size_t bytes = (size_t)w * h * sizeof(*pixels);
#ifdef ESP_PLATFORM
    mp_vision_frame_t *f = heap_caps_malloc(sizeof(*f) + bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    now = (uint32_t)(esp_timer_get_time() / 1000);
#else
    mp_vision_frame_t *f = malloc(sizeof(*f) + bytes);
#endif
    if (!f) return 0;
    memcpy(f->pixels, pixels, bytes);
    f->w = w;
    f->h = h;
    f->mirror = mirror;
    f->en = en;
    f->session = session;
    LOCK();
    if (slot.uploading) {
        UNLOCK();
        free(f);
        return 0;
    }
    mp_vision_frame_t *previous = slot.pending;
    uint32_t id = slot.id % 604800u + 1u;
    f->id = slot.id = id;
    slot.started = now;
    slot.pending = f;
    slot.state = MP_VISION_BUSY;
    slot.text[0] = 0;
    UNLOCK();
    free(previous);
#ifdef ESP_PLATFORM
    if (session) {
        mp_vision_frame_t *frame = mp_vision_bind_local(id, session);
        if (!frame) return 0;
        if (xTaskCreateWithCaps(vision_worker, "mp_vision", 12288, frame, 4, NULL,
                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            mp_vision_finish(frame, MP_VISION_ERR, NULL);
            return 0;
        }
    }
#endif
    return id;
}

mp_vision_frame_t *mp_vision_bind_local(uint32_t id, uint32_t session)
{
    LOCK();
    mp_vision_frame_t *frame = NULL;
    if (session && slot.pending && slot.pending->session == session &&
        slot.state == MP_VISION_BUSY && slot.id == id) {
        frame = slot.pending;
        slot.pending = NULL;
        slot.uploading = true;
    }
    UNLOCK();
    return frame;
}

void mp_vision_cancel(void)
{
    LOCK();
    mp_vision_frame_t *previous = slot.pending;
    slot.pending = NULL;
    slot.state = MP_VISION_IDLE;
    slot.text[0] = 0;
    UNLOCK();
    free(previous);
}

void mp_vision_voice_failed(void)
{
    /* Only retire a request that never reached the tool callback. */
    LOCK();
    mp_vision_frame_t *previous = slot.pending;
    if (previous && !previous->session) {
        slot.pending = NULL;
        slot.state = MP_VISION_TIMEOUT;
    } else previous = NULL;
    UNLOCK();
    free(previous);
}

mp_vision_state_t mp_vision_poll(uint32_t id, char *text, size_t cap)
{
    LOCK();
    mp_vision_state_t state = slot.id == id ? slot.state : MP_VISION_IDLE;
    if (text && cap) {
        size_t n = state == MP_VISION_DONE ? strnlen(slot.text, cap - 1) : 0;
        memcpy(text, slot.text, n);
        text[n] = 0;
    }
    UNLOCK();
    return state;
}

mp_vision_frame_t *mp_vision_claim(uint32_t id, uint32_t now, bool *blocked)
{
    LOCK();
    bool current = slot.id && (uint32_t)(now - slot.started) < MP_VISION_TIMEOUT_MS;
    mp_vision_frame_t *f = NULL;
    if (current && (!id || id == slot.id) && slot.state == MP_VISION_BUSY &&
        slot.pending && !slot.pending->session) {
        f = slot.pending;
        slot.pending = NULL;
    }
    /* A retry must never silently turn into a new live capture. */
    *blocked = !f && (id || current || slot.state == MP_VISION_BUSY);
    UNLOCK();
    return f;
}

bool mp_vision_finish(mp_vision_frame_t *frame, mp_vision_state_t status, const char *reply)
{
    if (!frame) return false;
    LOCK();
    if (frame->session) slot.uploading = false;
    bool current = slot.id == frame->id && slot.state == MP_VISION_BUSY;
    if (current) {
        if (status == MP_VISION_DONE && (!reply || !*reply)) status = MP_VISION_ERR;
        if (status == MP_VISION_DONE) {
            size_t n = strnlen(reply, sizeof(slot.text) - 1);
            while (n && ((unsigned char)reply[n] & 0xc0) == 0x80) --n;
            memcpy(slot.text, reply, n);
            slot.text[n] = 0;
        }
        slot.state = status;
    }
    UNLOCK();
    free(frame);
    return current;
}

static bool is_private_or_local_host(const char *host, size_t n)
{
    if (!n || host[0] == '[') return true; /* reject literal IPv6 */
    size_t hlen = 0u;
    while (hlen < n && host[hlen] != ':') ++hlen;
    if (!hlen) return true;
    if ((hlen == 9u && strncasecmp(host, "localhost", 9u) == 0) ||
        (hlen > 6u && strncasecmp(host + hlen - 6u, ".local", 6u) == 0)) {
        return true;
    }
    unsigned oct[4] = {0};
    size_t idx = 0u, digits = 0u;
    bool all_ipv4 = true;
    for (size_t i = 0u; i <= hlen; ++i) {
        if (i < hlen && host[i] >= '0' && host[i] <= '9') {
            oct[idx] = oct[idx] * 10u + (unsigned)(host[i] - '0');
            if (++digits > 3u || oct[idx] > 255u) { all_ipv4 = false; break; }
        } else if ((i < hlen && host[i] == '.' && idx < 3u && digits > 0u) ||
                   (i == hlen && idx == 3u && digits > 0u)) {
            ++idx;
            digits = 0u;
        } else {
            all_ipv4 = false;
            break;
        }
    }
    if (!all_ipv4) return false;
    return oct[0] == 0u || oct[0] == 10u || oct[0] == 127u ||
           (oct[0] == 100u && oct[1] >= 64u && oct[1] <= 127u) ||
           (oct[0] == 169u && oct[1] == 254u) ||
           (oct[0] == 172u && oct[1] >= 16u && oct[1] <= 31u) ||
           (oct[0] == 192u && oct[1] == 168u);
}

/* Match the board transport policy. Legacy plain-host URLs can only be
 * upgraded in place. There is no cleartext upload, redirect, or LAN/loopback fallback. */
bool mp_vision_https(char *url, size_t cap)
{
    if (!url || strnlen(url, cap) == cap || strpbrk(url, " \r\n\t\\")) return false;
    bool legacy = strncmp(url, "http://", 7) == 0;
    if (!legacy && strncmp(url, "https://", 8)) return false;
    char *host = url + (legacy ? 7 : 8);
    size_t n = strcspn(host, "/?#");
    if (!n || n > 253 || memchr(host, '@', n) || is_private_or_local_host(host, n)) return false;
    if (legacy) {
        size_t len = strlen(url);
        if (memchr(host, ':', n) || len + 2 > cap) return false;
        memmove(url + 5, url + 4, len - 3);
        url[4] = 's';
    }
    return true;
}

#ifdef ESP_PLATFORM
#include "cJSON.h"

static bool extract_reply(const char *raw, char *text, size_t cap)
{
    while (*raw && strchr(" \r\n\t", *raw)) ++raw;
    const char *value = raw;
    cJSON *json = NULL;
    if (*raw == '{' || *raw == '[' || *raw == '"') {
        json = cJSON_Parse(raw);
        value = cJSON_GetStringValue(json);
        static const char *const fields[] = {
            "text", "result", "answer", "content", "description", "response", "data", "message"
        };
        for (size_t i = 0; !value && i < sizeof(fields) / sizeof(fields[0]); ++i)
            value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, fields[i]));
        const cJSON *error = cJSON_GetObjectItemCaseSensitive(json, "error");
        if ((error && !cJSON_IsNull(error) && !cJSON_IsFalse(error)) ||
            cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(json, "success"))) value = NULL;
    }
    size_t n = value ? strnlen(value, cap - 1) : 0;
    while (n && ((unsigned char)value[n] & 0xc0) == 0x80) --n;
    if (n) memcpy(text, value, n);
    text[n] = 0;
    cJSON_Delete(json);
    return n != 0;
}

/* A local tap uses only its initialized connection. A voice tool always
 * resolves the live callback's own metadata and cannot use a tap ticket. */
mp_vision_state_t mp_vision_query(const esp_mcp_request_context_t *request,
                                uint32_t context, const mp_vision_frame_t *staged,
                                const uint16_t *pixels, int w, int h, bool mirror,
                                const char *question, char *text, size_t cap)
{
    char url[512] = {0}, token[512] = {0};
    esp_xiaozhi_camera_handle_t *camera = NULL;
    const int64_t t0 = esp_timer_get_time();
    uint32_t session = staged ? staged->session : 0;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (request && !session)
        err = esp_xiaozhi_chat_get_tool_vision(request, url, sizeof url, token, sizeof token);
    else if (!request && session && esp_xiaozhi_chat_get_vision_session(session, url, token, sizeof url) == session)
        err = ESP_OK;
    if (err == ESP_OK && !mp_vision_https(url, sizeof url)) err = ESP_ERR_NOT_SUPPORTED;
    const bool configured = err == ESP_OK;
    const esp_xiaozhi_camera_config_t cfg = {.explain_url = url, .explain_token = token};
    if (configured) err = esp_xiaozhi_camera_create(&cfg, &camera);
    for (size_t i = 0; i < sizeof token; ++i) ((volatile char *)token)[i] = 0;
    for (size_t i = 0; i < sizeof url; ++i) ((volatile char *)url)[i] = 0;

    const size_t jpeg_cap = 65536u, response_cap = 8192u;
    uint8_t *jpeg = NULL;
    char *raw = NULL;
    size_t len = 0;
    if (err == ESP_OK) {
        jpeg = heap_caps_malloc(jpeg_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        raw = heap_caps_malloc(response_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!jpeg || !raw) err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        len = mp_jpeg_encode_rgb565(pixels, w, h, mirror, 72, jpeg, jpeg_cap);
        if (!len) err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK && (staged ? mp_vision_poll(staged->id, NULL, 0) != MP_VISION_BUSY
                                 : context != mp_mcp_context_id())) err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK && session && mp_vision_session() != session) err = ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) {
        ESP_LOGI("mp_mcp", "Vision upload starting bytes=%u local=%d", (unsigned)len, session != 0);
        const esp_xiaozhi_camera_frame_t frame = {.data = jpeg, .len = len};
        err = esp_xiaozhi_camera_explain(camera, &frame, question, raw, response_cap, NULL);
        if (err == ESP_OK && !extract_reply(raw, text, cap)) err = ESP_ERR_INVALID_RESPONSE;
    }
    if (camera) esp_xiaozhi_camera_destroy(camera);
    free(raw);
    free(jpeg);
    ESP_LOGI("mp_mcp", "Vision configured=%d result=%s jpeg=%u ms=%u", configured,
             esp_err_to_name(err), (unsigned)len, (unsigned)((esp_timer_get_time() - t0) / 1000));
    if (!configured) return MP_VISION_NO_SERVICE;
    if (err == ESP_ERR_TIMEOUT) return MP_VISION_TIMEOUT;
    return err == ESP_OK ? MP_VISION_DONE : MP_VISION_ERR;
}

static void vision_worker(void *arg)
{
    mp_vision_frame_t *f = arg;
    char text[320] = {0};
    mp_vision_state_t status = MP_VISION_ERR;
    if (mp_vision_poll(f->id, NULL, 0) == MP_VISION_BUSY) {
        status = mp_vision_query(NULL, 0, f, f->pixels, f->w, f->h, f->mirror,
                                 mp_vision_question(f->en), text, sizeof text);
    }
    if (mp_vision_session() != f->session) status = MP_VISION_NO_SERVICE;
    bool delivered = mp_vision_finish(f, status, text);
    ESP_LOGI("mp_mcp", "Vision local done=%d delivered=%d reply_bytes=%u",
             status == MP_VISION_DONE, delivered, (unsigned)strlen(text));
    vTaskDeleteWithCaps(NULL);
}
#endif
