// SPDX-License-Identifier: Apache-2.0
/* Vibe shared metadata. The foreground renderer never waits for NVS or reboot. */
#include "mp_vibe.h"
#include <stdatomic.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "esp_app_desc.h"
#include "esp_core_dump.h"
#include "esp_mac.h"
#include <stdio.h>
#include "esp_iris.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mosaico_boot.h"
#include "mp_bfans_net.h"
#include "mp_storage_nand.h"
#include "nvs.h"
#include "nvs_flash.h"
#else
#define EXT_RAM_BSS_ATTR
#endif

typedef struct {
    mp_vibe_op_t op;
    char key[MP_SHARED_KEY], value[MP_SHARED_VALUE];
    mp_vibe_info_t info;
    mp_vibe_result_t result;
} job_t;

enum { IDLE, WORKING, READY, DISCARD };
static atomic_int state;
static atomic_int reset_mode;
static EXT_RAM_BSS_ATTR job_t job;

void mp_vibe_set_reset_mode(mp_vibe_reset_mode_t mode)
{
    int v = (int)mode;
    if (v < (int)MP_RESET_SYSTEM_ONLY || v > (int)MP_RESET_ALL) {
        v = (int)MP_RESET_SYSTEM_ONLY;
    }
    atomic_store_explicit(&reset_mode, v, memory_order_release);
}

mp_vibe_reset_mode_t mp_vibe_get_reset_mode(void)
{
    int v = atomic_load_explicit(&reset_mode, memory_order_acquire);
    if (v < (int)MP_RESET_SYSTEM_ONLY || v > (int)MP_RESET_ALL) {
        return MP_RESET_SYSTEM_ONLY;
    }
    return (mp_vibe_reset_mode_t)v;
}

void mp_vibe_identity(char sha[13], char mac[18])
{
#ifdef ESP_PLATFORM
    const uint8_t *id = esp_app_get_description()->app_elf_sha256;
    uint8_t addr[6];
    snprintf(sha, 13, "%02x%02x%02x%02x%02x%02x", id[0], id[1], id[2], id[3], id[4], id[5]);
    if (esp_read_mac(addr, ESP_MAC_WIFI_STA) == ESP_OK)
        snprintf(mac, 18, "%02X:%02X:%02X:%02X:%02X:%02X", addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
    else strcpy(mac, "--");
#else
    strcpy(sha, "Simulator");
    strcpy(mac, "--");
#endif
}

bool mp_vibe_user_key(const char *key)
{
    static const char *const reserved[] = {
        "brightness", "haptics", "system_language", "wifi_ssid", "wifi_password", "screen_off"
    };
    if (!key || !*key || strlen(key) >= MP_SHARED_KEY ||
        strspn(key, "abcdefghijklmnopqrstuvwxyz0123456789_") != strlen(key)) return false;
    for (unsigned i = 0; i < sizeof(reserved) / sizeof(*reserved); i++)
        if (!strcmp(key, reserved[i])) return false;
    return true;
}

bool mp_vibe_secret(const char *key)
{
    return key && (strstr(key, "key") || strstr(key, "token") || strstr(key, "secret") ||
                   strstr(key, "pass") || strstr(key, "pwd"));
}

static int find_key(const char *key)
{
    for (int i = 0; i < job.info.count; i++)
        if (!strcmp(job.info.keys[i], key)) return i;
    return -1;
}

#ifdef ESP_PLATFORM
static esp_err_t select_vibe(void)
{
    esp_err_t err = esp_iris_mark_planned_restart();
    if (err == ESP_OK) err = mosaico_boot_request_recovery();
    return err;
}

typedef struct {
    TaskHandle_t waiter;
    bool wipe_all;
    atomic_bool done;
    atomic_bool ok;
} media_wipe_req_t;

static bool run_media_wipe(bool wipe_all)
{
    if (mp_storage_is_mounting()) (void)mp_storage_wait_ready(2000u);
    if (!mp_storage_is_mounted()) {
        ESP_LOGW("mp_vibe", "Factory reset: NAND not mounted, skip media wipe");
        return false;
    }
    if (wipe_all) {
        ESP_LOGW("mp_vibe", "Factory reset: wiping /nand/pocket photos and echo");
        return mp_storage_wipe_pocket();
    }
    ESP_LOGW("mp_vibe", "Factory reset: wiping /nand/pocket photos");
    return mp_storage_wipe_photos();
}

static void media_wipe_task(void *arg)
{
    media_wipe_req_t *req = (media_wipe_req_t *)arg;
    bool ok = run_media_wipe(req->wipe_all);
    atomic_store_explicit(&req->ok, ok, memory_order_release);
    atomic_store_explicit(&req->done, true, memory_order_release);
    xTaskNotifyGive(req->waiter);
    vTaskDelete(NULL);
}

/* Run LittleFS unlinks on an 8 KiB stack so factory_reset_task stays well within 6 KiB. */
static bool wipe_pocket_media(bool wipe_all)
{
    static media_wipe_req_t req;
    req.waiter = xTaskGetCurrentTaskHandle();
    req.wipe_all = wipe_all;
    atomic_store_explicit(&req.ok, false, memory_order_release);
    atomic_store_explicit(&req.done, false, memory_order_release);
    if (xTaskCreate(media_wipe_task, "mp_wipe", 8192, &req, 5, NULL) == pdPASS) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30000));
        if (!atomic_load_explicit(&req.done, memory_order_acquire)) {
            ESP_LOGE("mp_vibe", "Factory reset: media wipe timed out");
            return false;
        }
        return atomic_load_explicit(&req.ok, memory_order_acquire);
    }
    return run_media_wipe(wipe_all);
}

static void log_nvs_namespaces(const char *part, const char *phase)
{
    static struct {
        char ns[16];
        uint16_t count;
    } seen[16];
    static char line[280];
    size_t n = 0;
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find(part, NULL, NVS_TYPE_ANY, &it);
    while (err == ESP_OK) {
        nvs_entry_info_t e;
        if (nvs_entry_info(it, &e) == ESP_OK) {
            size_t i = 0;
            for (; i < n; ++i) {
                if (strcmp(seen[i].ns, e.namespace_name) == 0) {
                    seen[i].count++;
                    break;
                }
            }
            if (i == n && n < sizeof(seen) / sizeof(seen[0])) {
                snprintf(seen[n].ns, sizeof(seen[n].ns), "%s", e.namespace_name);
                seen[n].count = 1u;
                n++;
            }
        }
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    int pos = 0;
    for (size_t i = 0; i < n && pos < (int)sizeof(line) - 1; ++i) {
        int w = snprintf(line + pos, sizeof(line) - (size_t)pos, "%s%s=%u",
                         i ? " " : "", seen[i].ns, (unsigned)seen[i].count);
        if (w <= 0) break;
        pos += (w < (int)sizeof(line) - pos) ? w : (int)sizeof(line) - 1 - pos;
    }
    if (n == 0) snprintf(line, sizeof(line), "(empty)");
    ESP_LOGI("mp_vibe", "reset %s[%s]: %s", part, phase, line);
}

static bool drain_bg_nvs_writers(void)
{
    mp_vibe_discard();
    for (int i = 0; i < 200 && atomic_load(&state) != IDLE; ++i) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    mp_fans_wait_idle(2000u);
    return atomic_load(&state) == IDLE;
}

/* Called only by the framework's reset worker after shutdown of all writers.
 * Recovery recognizes this marker and repeats the allowlisted clear on boot.
 * Preserves IDEAs on /nand, Recovery, and sysmeta Iris identity/pairing. */
esp_err_t mp_vibe_prepare_reset(void);
esp_err_t mp_vibe_prepare_reset(void)
{
    mp_vibe_reset_mode_t mode = (mp_vibe_reset_mode_t)atomic_exchange_explicit(
        &reset_mode, (int)MP_RESET_SYSTEM_ONLY, memory_order_acq_rel);
    if (!drain_bg_nvs_writers()) {
        ESP_LOGE("mp_vibe", "Factory reset aborted: background NVS writer busy");
        return ESP_ERR_TIMEOUT;
    }
    if (mode == MP_RESET_WITH_PHOTOS || mode == MP_RESET_ALL) {
        if (mp_storage_is_mounting()) (void)mp_storage_wait_ready(2000u);
        if (!mp_storage_is_mounted()) {
            ESP_LOGE("mp_vibe", "Factory reset aborted: NAND not mounted for media wipe");
            return ESP_ERR_INVALID_STATE;
        }
    }
    esp_err_t err = select_vibe();
    if (err != ESP_OK) return err;
    nvs_handle_t h;
    err = nvs_open_from_partition("sysmeta", "vibe_reset", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(h, "pending", 1);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;
    if (mode == MP_RESET_WITH_PHOTOS || mode == MP_RESET_ALL) {
        if (!wipe_pocket_media(mode == MP_RESET_ALL)) {
            ESP_LOGE("mp_vibe", "Factory reset aborted: incomplete media wipe");
            return ESP_FAIL;
        }
    }
    log_nvs_namespaces("nvs", "before");
    log_nvs_namespaces("sysmeta", "before_clear");
    if (mode == MP_RESET_ALL) {
        /* Erase the entire default `nvs` partition (0x200000) so the unified
         * `mosaico` namespace, any legacy/other-IDEA namespaces, ESP-IDF
         * Wi-Fi/NimBLE caches, and XiaoZhi state are all cleared at once.
         * `phy_init` (RF calibration) and `sysmeta` (0xc000, Iris identity/pairing
         * + Recovery) are separate and stay untouched except the 4 shared namespaces. */
        err = nvs_flash_deinit();
        if (err == ESP_ERR_NVS_NOT_INITIALIZED) err = ESP_OK;
        if (err == ESP_OK) err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
        (void)esp_core_dump_image_erase();
        if (err == ESP_OK) {
            err = nvs_open(MP_NVS_NS, NVS_READWRITE, &h);
            if (err == ESP_OK) {
                err = nvs_set_u8(h, "vibe_wifi", 1);
                if (err == ESP_OK) err = nvs_commit(h);
                nvs_close(h);
            }
        }
        log_nvs_namespaces("nvs", "after");
        return err;
    }
    err = nvs_open(MP_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_erase_key(h, "state");
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    /* The board reconciler drops stale station credentials when shared Wi-Fi
     * has been cleared, instead of importing them back into sysmeta. */
    if (err == ESP_OK) err = nvs_set_u8(h, "vibe_wifi", 1);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static bool read_info(void)
{
    job.info = (mp_vibe_info_t){.prompt = true};
    nvs_handle_t h;
    esp_err_t err = nvs_open_from_partition("sysmeta", "vibe_prefs", NVS_READONLY, &h);
    if (err == ESP_OK) {
        uint32_t prompt = 1, count = 0;
        (void)nvs_get_u32(h, "run_prompt", &prompt);
        (void)nvs_get_u32(h, "run_count", &count);
        job.info.prompt = prompt && count < 3;
        nvs_close(h);
    } else if (err != ESP_ERR_NVS_NOT_FOUND) return false;
    nvs_iterator_t it = NULL;
    err = nvs_entry_find("sysmeta", "shared", NVS_TYPE_STR, &it);
    while (err == ESP_OK) {
        nvs_entry_info_t e;
        err = nvs_entry_info(it, &e);
        if (err != ESP_OK) break;
        if (mp_vibe_user_key(e.key) && job.info.count < MP_SHARED_MAX)
            strcpy(job.info.keys[job.info.count++], e.key);
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    return err == ESP_ERR_NVS_NOT_FOUND;
}

static bool apply_change(void)
{
    nvs_handle_t h;
    bool prompt = job.op == MP_VIBE_PROMPT;
    esp_err_t err = nvs_open_from_partition("sysmeta", prompt ? "vibe_prefs" : "shared",
        job.op == MP_VIBE_READ ? NVS_READONLY : NVS_READWRITE, &h);
    if (err != ESP_OK) return false;
    if (prompt) {
        err = nvs_set_u32(h, "run_prompt", job.value[0] == '1');
        if (err == ESP_OK) err = nvs_set_u32(h, "run_count", 0);
    } else if (job.op == MP_VIBE_READ) {
        size_t len = sizeof(job.value);
        err = nvs_get_str(h, job.key, job.value, &len);
    } else if (job.op == MP_VIBE_REMOVE) {
        err = nvs_erase_key(h, job.key);
    } else if (job.op == MP_VIBE_RENAME) {
        char target[MP_SHARED_KEY];
        strcpy(target, job.value);
        size_t len = sizeof(job.value);
        err = nvs_get_str(h, job.key, job.value, &len);
        if (err == ESP_OK) err = nvs_set_str(h, target, job.value);
        if (err == ESP_OK) err = nvs_erase_key(h, job.key);
    } else {
        err = nvs_set_str(h, job.key, job.value);
    }
    if (err == ESP_OK && job.op != MP_VIBE_READ) err = nvs_commit(h);
    nvs_close(h);
    return err == ESP_OK;
}
#else
/* Host simulator never opens the device store or reboots the host. */
static mp_vibe_info_t simulated = {.prompt = true};
static char values[MP_SHARED_MAX][MP_SHARED_VALUE];
static bool read_info(void) { job.info = simulated; return true; }
static bool apply_change(void)
{
    int i = find_key(job.key);
    switch (job.op) {
    case MP_VIBE_PROMPT: simulated.prompt = job.value[0] == '1'; break;
    case MP_VIBE_ADD:
        i = simulated.count++;
        strcpy(simulated.keys[i], job.key);
        strcpy(values[i], job.value);
        break;
    case MP_VIBE_EDIT: strcpy(values[i], job.value); break;
    case MP_VIBE_READ: strcpy(job.value, values[i]); break;
    case MP_VIBE_RENAME: strcpy(simulated.keys[i], job.value); break;
    case MP_VIBE_REMOVE:
        --simulated.count;
        if (i != simulated.count) {
            strcpy(simulated.keys[i], simulated.keys[simulated.count]);
            strcpy(values[i], values[simulated.count]);
        }
        memset(values[simulated.count], 0, sizeof(values[0]));
        break;
    default: return false;
    }
    return true;
}
#endif

static mp_vibe_result_t perform(void)
{
    if (job.op == MP_VIBE_ENTER) {
#ifdef ESP_PLATFORM
        if (select_vibe() != ESP_OK) return MP_VIBE_FAILED;
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
#else
        return MP_VIBE_SIMULATED;
#endif
    }
    if (!read_info()) return MP_VIBE_FAILED;
    if (job.op == MP_VIBE_LIST) return MP_VIBE_OK;
    if (job.op == MP_VIBE_PROMPT) {
        if (strcmp(job.value,"0") && strcmp(job.value,"1")) return MP_VIBE_INVALID;
    } else {
        if (!mp_vibe_user_key(job.key)) return MP_VIBE_INVALID;
        if (job.op == MP_VIBE_ADD) {
            if (find_key(job.key) >= 0) return MP_VIBE_CONFLICT;
            if (job.info.count >= MP_SHARED_MAX) return MP_VIBE_FULL;
        } else if (find_key(job.key) < 0) return MP_VIBE_INVALID;
        if (job.op == MP_VIBE_RENAME) {
            if (!mp_vibe_user_key(job.value)) return MP_VIBE_INVALID;
            if (!strcmp(job.key, job.value)) return MP_VIBE_OK;
            if (find_key(job.value) >= 0) return MP_VIBE_CONFLICT;
        }
        if ((job.op == MP_VIBE_ADD || job.op == MP_VIBE_EDIT) && !job.value[0])
            return MP_VIBE_INVALID;
    }
    if (!apply_change()) return MP_VIBE_FAILED;
    return job.op == MP_VIBE_READ || read_info() ? MP_VIBE_OK : MP_VIBE_FAILED;
}

static void release_job(void)
{
    memset(&job, 0, sizeof(job));
    atomic_store(&state, IDLE);
}

static void worker(void *unused)
{
    (void)unused;
    job.result = perform();
    int expect = WORKING;
    if (!atomic_compare_exchange_strong(&state, &expect, READY)) release_job();
#ifdef ESP_PLATFORM
    vTaskDelete(NULL);
#endif
}

bool mp_vibe_begin(mp_vibe_op_t op, const char *key, const char *value)
{
    int expect = IDLE;
    if ((unsigned)op > MP_VIBE_ENTER || (key && strlen(key) >= MP_SHARED_KEY) ||
        (value && strlen(value) >= MP_SHARED_VALUE) ||
        !atomic_compare_exchange_strong(&state, &expect, WORKING)) return false;
    job.op = op;
    if (key) strcpy(job.key, key);
    if (value) strcpy(job.value, value);
#ifdef ESP_PLATFORM
    if (xTaskCreate(worker, "mp_vibe", 6144, NULL, 4, NULL) != pdPASS) {
        release_job();
        return false;
    }
#else
    worker(NULL);
#endif
    return true;
}

mp_vibe_result_t mp_vibe_take(mp_vibe_info_t *info, char value[MP_SHARED_VALUE])
{
    if (atomic_load(&state) != READY) return MP_VIBE_WAIT;
    mp_vibe_result_t result = job.result;
    if (result == MP_VIBE_OK) {
        if (info) *info = job.info;
        if (value && job.op == MP_VIBE_READ) strcpy(value, job.value);
    }
    release_job();
    return result;
}

bool mp_vibe_busy(void) { return atomic_load(&state) != IDLE; }

void mp_vibe_discard(void)
{
    int expect = WORKING;
    if (!atomic_compare_exchange_strong(&state, &expect, DISCARD) && expect == READY) release_job();
}
