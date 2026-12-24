// SPDX-License-Identifier: Apache-2.0
#include "mp_storage_nand.h"
#include "mp_audio.h"
#include "mp_jpeg_enc.h"
#include "mp_photo_save.h"
#include "mosaico_jpeg.h"
#include <stdatomic.h>

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "mosaico_nand_storage.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "mp_nand";
#define NAND_MOUNT_BASE        "/nand"
#define NAND_RECLAIM_DEBOUNCE_MS 3000u
#else
#include <pthread.h>
#endif

#define PHOTO_IDX_MAGIC   0x4D505048u /* 'MPPH' */
#define PHOTO_IDX_V1_SLOTS 32u
#define PHOTO_IDX_VERSION  2u
#define WAV_HDR_BYTES     44u

typedef struct {
    char name[32];
    uint32_t epoch_s;
    uint32_t jpg_bytes;
    uint16_t width;
    uint16_t height;
    uint8_t is_sentry;
    uint8_t pad[3];
} photo_disk_entry_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t next_seq;
    uint32_t count;
    photo_disk_entry_t entries[MP_STORAGE_MAX_PHOTOS];
} photo_disk_index_t;

_Static_assert(offsetof(photo_disk_index_t, entries) == 16 && sizeof(photo_disk_entry_t) == 48,
               "Keep existing NAND photo indexes readable");
_Static_assert(MP_STORAGE_MAX_PHOTOS >= PHOTO_IDX_V1_SLOTS, "Must fit the legacy index");

/* Keep the original 32-slot layout until it fills. Larger albums append
 * only live records, so crossing 32 does not quadruple every index write. */
static size_t photo_index_bytes(uint32_t count)
{
    uint32_t slots = count <= PHOTO_IDX_V1_SLOTS ? PHOTO_IDX_V1_SLOTS : count;
    return offsetof(photo_disk_index_t, entries) + slots * sizeof(photo_disk_entry_t);
}

static struct {
    bool initialized;
    bool mounted;
    char base_root[128];
    char probe_note[64];
    uint32_t total_kb;
    uint32_t used_kb;
    photo_disk_index_t *index;
    bool echo_valid[MP_ECHO_SLOTS];
    uint32_t echo_bytes[MP_ECHO_SLOTS];
    uint32_t echo_samples[MP_ECHO_SLOTS];
    uint16_t echo_count;
    uint32_t open_streams;
#ifdef ESP_PLATFORM
    StaticSemaphore_t mtx_buf;
    SemaphoreHandle_t mtx;
#else
    pthread_mutex_t mtx;
    bool mtx_inited;
#endif
} s_st;

/* UI reads these together without waiting for the filesystem lock. */
static atomic_int s_committed_photo_count = -1;  /* -1 means unmounted */
/* 0 = idle, 1 = mounting in progress, 2 = mounted, -1 = mount failed */
static atomic_int s_mount_state = 0;

#ifdef ESP_PLATFORM
static atomic_bool s_reclaim_running = false;
static atomic_bool s_reclaim_stop = false;
static atomic_uint s_reclaim_deadline_ticks = 0u;
#endif

static void st_lock_init(void)
{
#ifdef ESP_PLATFORM
    if (!s_st.mtx) s_st.mtx = xSemaphoreCreateMutexStatic(&s_st.mtx_buf);
#else
    if (!s_st.mtx_inited) {
        pthread_mutex_init(&s_st.mtx, NULL);
        s_st.mtx_inited = true;
    }
#endif
}

static void st_lock(void)
{
    st_lock_init();
#ifdef ESP_PLATFORM
    if (s_st.mtx) xSemaphoreTake(s_st.mtx, portMAX_DELAY);
#else
    pthread_mutex_lock(&s_st.mtx);
#endif
}

static void st_unlock(void)
{
#ifdef ESP_PLATFORM
    if (s_st.mtx) xSemaphoreGive(s_st.mtx);
#else
    pthread_mutex_unlock(&s_st.mtx);
#endif
}

void mp_storage_prepare_lock(void)
{
    st_lock_init();
}

void mp_storage_begin_async_mount(void)
{
    int expected = 0;
    (void)atomic_compare_exchange_strong_explicit(
        &s_mount_state, &expected, 1, memory_order_acq_rel, memory_order_acquire);
}

bool mp_storage_is_mounting(void)
{
    return atomic_load_explicit(&s_mount_state, memory_order_acquire) == 1;
}

bool mp_storage_wait_ready(uint32_t timeout_ms)
{
#ifdef ESP_PLATFORM
    if (!mp_storage_is_mounting()) return true;
    const TickType_t start = xTaskGetTickCount();
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    while (mp_storage_is_mounting()) {
        if (timeout_ms == 0u || (TickType_t)(xTaskGetTickCount() - start) >= limit) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return true;
#else
    (void)timeout_ms;
    return !mp_storage_is_mounting();
#endif
}

static void *st_alloc(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(bytes);
#endif
}

static void st_free(void *p)
{
    if (!p) return;
#ifdef ESP_PLATFORM
    heap_caps_free(p);
#else
    free(p);
#endif
}

uint32_t mp_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    uint32_t c = ~crc;
    for (size_t i = 0u; i < len; ++i) {
        c ^= data[i];
        for (int b = 0; b < 8; ++b) {
            c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
        }
    }
    return ~c;
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ensure_dir(const char *path)
{
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        /* Best effort; nested dirs created step-by-step */
    }
}

static void make_path(char *dst, size_t cap, const char *sub, const char *file)
{
    if (file && file[0]) {
        snprintf(dst, cap, "%s/pocket/%s/%s", s_st.base_root, sub, file);
    } else if (sub && sub[0]) {
        snprintf(dst, cap, "%s/pocket/%s", s_st.base_root, sub);
    } else {
        snprintf(dst, cap, "%s/pocket", s_st.base_root);
    }
}

static void photo_rgb_name(const char *jpg_name, char *out, size_t cap)
{
    snprintf(out, cap, "%s", jpg_name);
    size_t n = strlen(out);
    if (n >= 4u && strcmp(out + n - 4u, ".jpg") == 0) {
        memcpy(out + n - 4u, ".rgb", 4u);
    } else if (n + 4u < cap) {
        strcat(out, ".rgb");
    }
}

static bool read_wav_header_locked(const char *path, uint32_t *out_bytes, uint32_t *out_samples);

static void recompute_echo_count_locked(void)
{
    uint16_t c = 0u;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        if (s_st.echo_valid[i]) c++;
    }
    s_st.echo_count = c;
}

static uint16_t echo_duration_ds(uint32_t samples)
{
    uint32_t ds = (samples * 10u) / MP_AUDIO_RATE;
    if (ds == 0u && samples > 0u) ds = 1u;
    if (ds > 100u) ds = 100u;
    return (uint16_t)ds;
}

static void scan_echo_cache_locked(void)
{
    memset(s_st.echo_valid, 0, sizeof(s_st.echo_valid));
    memset(s_st.echo_bytes, 0, sizeof(s_st.echo_bytes));
    memset(s_st.echo_samples, 0, sizeof(s_st.echo_samples));
    s_st.echo_count = 0u;
    if (!s_st.mounted) return;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        char ename[24], epath[200];
        snprintf(ename, sizeof(ename), "ECHO_%02d.wav", i + 1);
        make_path(epath, sizeof(epath), "echo", ename);
        uint32_t bytes = 0u, samples = 0u;
        if (read_wav_header_locked(epath, &bytes, &samples)) {
            s_st.echo_valid[i] = true;
            s_st.echo_bytes[i] = bytes;
            s_st.echo_samples[i] = samples;
            s_st.echo_count++;
        }
    }
}

static void refresh_capacity_locked(void)
{
    if (!s_st.mounted) return;
    if (s_st.total_kb == 0u) {
        s_st.total_kb = 128u * 1024u;
    }
    uint32_t bytes = 0u;
    for (uint32_t i = 0u; i < s_st.index->count && i < MP_STORAGE_MAX_PHOTOS; ++i) {
        bytes += s_st.index->entries[i].jpg_bytes +
                 (uint32_t)(MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H * 2);
    }
    for (int s = 0; s < MP_ECHO_SLOTS; ++s) {
        if (s_st.echo_valid[s]) bytes += s_st.echo_bytes[s];
    }
    s_st.used_kb = (bytes + 1023u) / 1024u;
    atomic_store(&s_committed_photo_count, (int)s_st.index->count);
}

#ifdef ESP_PLATFORM
static bool reclaim_cancel_cb(void *ctx)
{
    (void)ctx;
    return atomic_load_explicit(&s_reclaim_stop, memory_order_acquire);
}

static void reclaim_worker_task(void *arg)
{
    (void)arg;
    while (!atomic_load_explicit(&s_reclaim_stop, memory_order_acquire)) {
        uint32_t due = atomic_load_explicit(&s_reclaim_deadline_ticks, memory_order_acquire);
        TickType_t now = xTaskGetTickCount();
        if ((int32_t)(now - (TickType_t)due) < 0) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        st_lock();
        bool do_reclaim = s_st.mounted &&
                          !atomic_load_explicit(&s_reclaim_stop, memory_order_acquire) &&
                          (int32_t)(xTaskGetTickCount() -
                                    (TickType_t)atomic_load_explicit(&s_reclaim_deadline_ticks,
                                                                     memory_order_acquire)) >= 0;
        if (do_reclaim && s_st.open_streams > 0u) {
            uint32_t defer = (uint32_t)(xTaskGetTickCount() + pdMS_TO_TICKS(500));
            atomic_store_explicit(&s_reclaim_deadline_ticks, defer, memory_order_release);
            do_reclaim = false;
        }
        if (do_reclaim) {
            /* All mp_storage_* file/dir handles are closed before releasing st_lock(). */
            esp_err_t rerr = mosaico_nand_storage_reclaim();
            if (rerr != ESP_OK && rerr != ESP_ERR_NOT_SUPPORTED) {
                ESP_LOGW(TAG, "NAND post-commit reclaim: %s", esp_err_to_name(rerr));
            }
            uint64_t total_b = 0, used_b = 0;
            if (mosaico_nand_storage_info(&total_b, &used_b, reclaim_cancel_cb, NULL) == ESP_OK &&
                total_b > 0u) {
                s_st.total_kb = (uint32_t)(total_b / 1024u);
            }
        }
        bool another = (int32_t)(xTaskGetTickCount() -
                                 (TickType_t)atomic_load_explicit(&s_reclaim_deadline_ticks,
                                                                  memory_order_acquire)) < 0;
        if (!another || atomic_load_explicit(&s_reclaim_stop, memory_order_acquire)) {
            atomic_store_explicit(&s_reclaim_running, false, memory_order_release);
            st_unlock();
            break;
        }
        st_unlock();
    }
    atomic_store_explicit(&s_reclaim_running, false, memory_order_release);
    vTaskDeleteWithCaps(NULL);
}

static void schedule_reclaim_locked(void)
{
    if (!s_st.mounted || atomic_load_explicit(&s_reclaim_stop, memory_order_acquire)) return;
    uint32_t due = (uint32_t)(xTaskGetTickCount() + pdMS_TO_TICKS(NAND_RECLAIM_DEBOUNCE_MS));
    atomic_store_explicit(&s_reclaim_deadline_ticks, due, memory_order_release);
    bool expected = false;
    if (atomic_compare_exchange_strong_explicit(
            &s_reclaim_running, &expected, true, memory_order_acq_rel, memory_order_acquire)) {
        if (xTaskCreatePinnedToCoreWithCaps(
                reclaim_worker_task, "mp_reclaim", 8192u, NULL, 1, NULL, 0,
                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            atomic_store_explicit(&s_reclaim_running, false, memory_order_release);
        }
    }
}
#else
static void schedule_reclaim_locked(void) {}
#endif

static bool write_photo_file(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    size_t written = fwrite(data, 1u, size, f);
    return fclose(f) == 0 && written == size;
}

static bool save_photo_index_locked(void)
{
    if (!s_st.mounted) return false;
    char tmp_path[200], dst_path[200];
    make_path(tmp_path, sizeof(tmp_path), "photos", "index.tmp");
    make_path(dst_path, sizeof(dst_path), "photos", "index.bin");

    photo_disk_index_t *idx = s_st.index;
    idx->magic = PHOTO_IDX_MAGIC;
    idx->version = idx->count <= PHOTO_IDX_V1_SLOTS ? 1u : PHOTO_IDX_VERSION;
    const size_t bytes = photo_index_bytes(idx->count);
    if (!write_photo_file(tmp_path, idx, bytes) ||
        rename(tmp_path, dst_path) != 0) {
        unlink(tmp_path);
        return false;
    }
    return true;
}

static bool read_photo_index_locked(photo_disk_index_t *idx)
{
    char path[200];
    make_path(path, sizeof(path), "photos", "index.bin");
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    const size_t rd = fread(idx, 1u, sizeof(*idx), f);
    bool ok = !ferror(f) && rd >= offsetof(photo_disk_index_t, entries) &&
              idx->magic == PHOTO_IDX_MAGIC && idx->count <= MP_STORAGE_MAX_PHOTOS &&
              idx->version == (idx->count <= PHOTO_IDX_V1_SLOTS ? 1u : PHOTO_IDX_VERSION) &&
              rd == photo_index_bytes(idx->count);
    fclose(f);
    return ok;
}

static void load_photo_index_locked(void)
{
    if (!s_st.mounted) return;
    /* Load and compact in the mount-owned PSRAM buffer, never on the UI stack. */
    photo_disk_index_t *idx = s_st.index;
    if (read_photo_index_locked(idx)) {
        for (uint32_t i = 0; i < idx->count; ++i) {
            idx->entries[i].name[sizeof(idx->entries[i].name) - 1u] = '\0';
            idx->entries[i].jpg_bytes = 0;
        }
        /* A partial directory scan cannot prove that a photo is missing. */
        bool repair_safe = true;
        uint32_t kept = 0;
        for (uint32_t i = 0; i < idx->count; ++i) {
            photo_disk_entry_t *entry = &idx->entries[i];
            if (!mp_storage_valid_filename(entry->name, ".jpg")) continue;
            char jpath[200];
            make_path(jpath, sizeof(jpath), "photos", entry->name);
            struct stat st;
            if (stat(jpath, &st) != 0) {
                if (errno != ENOENT) repair_safe = false;
                continue;
            }
            entry->jpg_bytes = st.st_size > 0 ? (uint32_t)st.st_size : 0;
            if (entry->jpg_bytes) idx->entries[kept++] = *entry;
        }
        if (kept != idx->count) {
            idx->count = kept;
            if (repair_safe) (void)save_photo_index_locked();
        }
        return;
    }

    memset(idx, 0, sizeof(*idx));
    /* Rebuild index from directory if index.bin was absent or invalid */
    char dir_path[200];
    make_path(dir_path, sizeof(dir_path), "photos", NULL);
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && idx->count < MP_STORAGE_MAX_PHOTOS) {
        if (!mp_storage_valid_filename(ent->d_name, ".jpg")) continue;
        char jpath[200];
        make_path(jpath, sizeof(jpath), "photos", ent->d_name);
        struct stat st;
        if (stat(jpath, &st) != 0 || st.st_size <= 0) continue;
        photo_disk_entry_t *e = &idx->entries[idx->count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%.31s", ent->d_name);
        e->jpg_bytes = (uint32_t)st.st_size;
        e->width = 240u;
        e->height = 180u;
        e->is_sentry = (strncmp(ent->d_name, "SENTRY_", 7) == 0) ? 1u : 0u;
        idx->next_seq++;
    }
    closedir(d);
    if (idx->count > 0u) {
        (void)save_photo_index_locked();
    }
}

#ifdef ESP_PLATFORM
static bool mount_esp_nand_locked(void)
{
    if (s_st.mounted) return true;
    atomic_store_explicit(&s_reclaim_stop, false, memory_order_release);
    /* Shared Vibe Mode /nand contract: mount via BSP mosaico_nand_storage
     * (QIO 80 MHz SPI2_HOST, 128 KiB PSRAM read cache, 8 KiB lookahead,
     * never auto-format). Keep UI & Recovery available on mount failure. */
    esp_err_t err = mosaico_nand_storage_mount(NULL);
    if (err != ESP_OK) {
        const mosaico_nand_storage_recoverability_t rec =
            mosaico_nand_storage_recoverability();
        const char *tag = (rec == MOSAICO_NAND_STORAGE_RECOVERABLE_FORMAT) ? "format"
                        : (rec == MOSAICO_NAND_STORAGE_RETRYABLE_IO)       ? "io"
                                                                           : "hw";
        snprintf(s_st.probe_note, sizeof(s_st.probe_note), "nand:%s:%s",
                 tag, esp_err_to_name(err));
        ESP_LOGW(TAG, "SPI NAND LittleFS mount failed (%s, rec=%d); keeping UI/Recovery available",
                 esp_err_to_name(err), (int)rec);
        return false;
    }

    snprintf(s_st.base_root, sizeof(s_st.base_root), "%s", NAND_MOUNT_BASE);
    snprintf(s_st.probe_note, sizeof(s_st.probe_note), "mounted");
    s_st.mounted = true;
    s_st.total_kb = 128u * 1024u;
    ESP_LOGW(TAG, "SPI NAND LittleFS mounted via mosaico_nand_storage at %s",
             NAND_MOUNT_BASE);
    return true;
}
#endif

#ifndef ESP_PLATFORM
void mp_storage_set_host_root(const char *root_dir)
{
    st_lock();
    if (root_dir && root_dir[0]) {
        snprintf(s_st.base_root, sizeof(s_st.base_root), "%s", root_dir);
    } else {
        s_st.base_root[0] = '\0';
    }
    st_unlock();
}
#endif

bool mp_storage_init(void)
{
    st_lock();
    if (s_st.initialized) {
        bool ok = s_st.mounted;
        atomic_store_explicit(&s_mount_state, ok ? 2 : -1, memory_order_release);
        st_unlock();
        return ok;
    }
    atomic_store_explicit(&s_mount_state, 1, memory_order_release);
    s_st.index = st_alloc(sizeof(*s_st.index));
    if (!s_st.index) {
        atomic_store_explicit(&s_mount_state, -1, memory_order_release);
        st_unlock();
        return false;
    }
#ifdef ESP_PLATFORM
    bool ok = mount_esp_nand_locked();
#else
    if (s_st.base_root[0] == '\0') {
        snprintf(s_st.base_root, sizeof(s_st.base_root), "/tmp/mosaico_pocket_nand");
    }
    ensure_dir(s_st.base_root);
    s_st.mounted = true;
    snprintf(s_st.probe_note, sizeof(s_st.probe_note), "host-fs");
    bool ok = true;
#endif
    if (ok) {
        char d0[200], d1[200], d2[200];
        make_path(d0, sizeof(d0), NULL, NULL);
        make_path(d1, sizeof(d1), "photos", NULL);
        make_path(d2, sizeof(d2), "echo", NULL);
        ensure_dir(d0);
        ensure_dir(d1);
        ensure_dir(d2);
        load_photo_index_locked();
        scan_echo_cache_locked();
        refresh_capacity_locked();
    } else {
        st_free(s_st.index);
        s_st.index = NULL;
    }
    s_st.initialized = true;
    atomic_store_explicit(&s_mount_state, ok ? 2 : -1, memory_order_release);
    st_unlock();
    return ok;
}

void mp_storage_deinit(void)
{
    mp_photo_save_drain();
#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_reclaim_stop, true, memory_order_release);
#endif
    st_lock();
#ifndef ESP_PLATFORM
    s_st.initialized = false;
    s_st.mounted = false;
    st_free(s_st.index);
    s_st.index = NULL;
    atomic_store(&s_committed_photo_count, -1);
    atomic_store_explicit(&s_mount_state, 0, memory_order_release);
    memset(s_st.echo_valid, 0, sizeof(s_st.echo_valid));
    memset(s_st.echo_bytes, 0, sizeof(s_st.echo_bytes));
    memset(s_st.echo_samples, 0, sizeof(s_st.echo_samples));
    s_st.echo_count = 0u;
#else
    if (!s_st.initialized) {
        atomic_store_explicit(&s_mount_state, 0, memory_order_release);
    }
#endif
    st_unlock();
}

bool mp_storage_is_mounted(void)
{
    return atomic_load(&s_committed_photo_count) >= 0;
}

bool mp_storage_valid_filename(const char *name, const char *required_ext)
{
    if (!name || !name[0]) return false;
    size_t len = strlen(name);
    if (len == 0u || len >= 32u) return false;
    if (strstr(name, "..") != NULL) return false;
    for (size_t i = 0u; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (!(isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    if (required_ext && required_ext[0]) {
        size_t elen = strlen(required_ext);
        if (len <= elen || strcmp(name + len - elen, required_ext) != 0) return false;
    }
    return true;
}

static bool read_wav_header_locked(const char *path, uint32_t *out_bytes, uint32_t *out_samples)
{
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < (off_t)WAV_HDR_BYTES) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t hdr[WAV_HDR_BYTES];
    size_t rd = fread(hdr, 1u, sizeof(hdr), f);
    fclose(f);
    if (rd != sizeof(hdr)) return false;
    if (memcmp(hdr + 0, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0 ||
        memcmp(hdr + 12, "fmt ", 4) != 0 || memcmp(hdr + 36, "data", 4) != 0) {
        return false;
    }
    uint16_t audio_fmt = get_le16(hdr + 20);
    uint16_t channels = get_le16(hdr + 22);
    uint32_t rate = get_le32(hdr + 24);
    uint16_t bits = get_le16(hdr + 34);
    uint32_t data_bytes = get_le32(hdr + 40);
    if (audio_fmt != 1u || channels != 1u || rate != MP_AUDIO_RATE || bits != 16u) {
        return false;
    }
    uint32_t avail = (uint32_t)st.st_size - WAV_HDR_BYTES;
    if (data_bytes > avail) data_bytes = avail;
    if (out_bytes) *out_bytes = (uint32_t)st.st_size;
    if (out_samples) *out_samples = data_bytes / 2u;
    return data_bytes > 0u;
}

void mp_storage_get_info(mp_storage_info_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (mp_storage_is_mounting()) {
        snprintf(out->probe_note, sizeof(out->probe_note), "mounting");
        return;
    }
    st_lock();
    out->mounted = s_st.mounted;
    out->total_kb = s_st.total_kb;
    out->used_kb = s_st.used_kb;
    out->photo_count = s_st.mounted ? (uint16_t)s_st.index->count : 0u;
    out->echo_count = s_st.mounted ? s_st.echo_count : 0u;
    snprintf(out->probe_note, sizeof(out->probe_note), "%s", s_st.probe_note);
    st_unlock();
}

int mp_storage_photo_count(void)
{
    int n = atomic_load(&s_committed_photo_count);
    return n < 0 ? 0 : n;
}

bool mp_storage_photo_info(int index, mp_storage_photo_info_t *out)
{
    if (!out || mp_storage_is_mounting()) return false;
    st_lock();
    if (!s_st.mounted || index < 0 || (uint32_t)index >= s_st.index->count) {
        st_unlock();
        return false;
    }
    const photo_disk_entry_t *e = &s_st.index->entries[index];
    memset(out, 0, sizeof(*out));
    snprintf(out->name, sizeof(out->name), "%s", e->name);
    out->is_sentry = e->is_sentry != 0u;
    out->epoch_s = e->epoch_s;
    out->jpg_bytes = e->jpg_bytes;
    out->width = e->width;
    out->height = e->height;
    st_unlock();
    return true;
}

static bool save_photo(const uint16_t *rgb565, int w, int h, bool replace_oldest,
                       bool mirror_x, bool is_sentry, uint32_t epoch_s,
                       char *out_name, size_t cap)
{
    if (!rgb565 || w <= 0 || h <= 0) return false;
    st_lock();
    if (!s_st.mounted || (!replace_oldest && s_st.index->count >= MP_STORAGE_MAX_PHOTOS)) {
        st_unlock();
        return false;
    }

    const size_t jpg_cap = 65536u;
    uint8_t *jpg_buf = (uint8_t *)st_alloc(jpg_cap);
    uint16_t *thumb_buf = (uint16_t *)st_alloc((size_t)MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H * sizeof(uint16_t));
    if (!jpg_buf || !thumb_buf) {
        st_free(jpg_buf);
        st_free(thumb_buf);
        st_unlock();
        return false;
    }

    size_t jpg_len = mp_jpeg_encode_rgb565(rgb565, w, h, mirror_x, 82, jpg_buf, jpg_cap);
    if (jpg_len == 0u) {
        st_free(jpg_buf);
        st_free(thumb_buf);
        st_unlock();
        return false;
    }

    for (int y = 0; y < MP_STORAGE_THUMB_H; ++y) {
        int sy = (y * h) / MP_STORAGE_THUMB_H;
        for (int x = 0; x < MP_STORAGE_THUMB_W; ++x) {
            int sx = (x * w) / MP_STORAGE_THUMB_W;
            if (mirror_x) sx = (w - 1) - sx;
            thumb_buf[y * MP_STORAGE_THUMB_W + x] = rgb565[sy * w + sx];
        }
    }

    /* Reserve a name outside the committed set, even after sequence wrap. */
    uint32_t previous_seq = s_st.index->next_seq;
    char name[32], rname[40], jpath[200], rpath[200];
    bool used;
    do {
        ++s_st.index->next_seq;
        snprintf(name, sizeof(name), "%s_%03u.jpg",
                 is_sentry ? "SENTRY" : "IMG", (unsigned)(s_st.index->next_seq % 1000u));
        used = false;
        for (uint32_t i = 0; i < s_st.index->count; ++i) {
            if (!strcmp(name, s_st.index->entries[i].name)) { used = true; break; }
        }
    } while (used);
    photo_rgb_name(name, rname, sizeof(rname));
    make_path(jpath, sizeof(jpath), "photos", name);
    make_path(rpath, sizeof(rpath), "photos", rname);

    bool ok = write_photo_file(jpath, jpg_buf, jpg_len) &&
              write_photo_file(rpath, thumb_buf, MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H * sizeof(*thumb_buf));
    st_free(jpg_buf);
    st_free(thumb_buf);
    if (!ok) goto rollback;

    /* Only retire the oldest pair after the new index is durable. */
    photo_disk_entry_t oldest;
    bool full = s_st.index->count == MP_STORAGE_MAX_PHOTOS;
    if (full) {
        oldest = s_st.index->entries[0];
        --s_st.index->count;
        memmove(s_st.index->entries, s_st.index->entries + 1, sizeof(oldest) * s_st.index->count);
    }
    photo_disk_entry_t *e = &s_st.index->entries[s_st.index->count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->is_sentry = is_sentry ? 1u : 0u;
    e->epoch_s = epoch_s;
    e->jpg_bytes = (uint32_t)jpg_len;
    e->width = (uint16_t)w;
    e->height = (uint16_t)h;
    if (!save_photo_index_locked()) {
        --s_st.index->count;
        if (full) {
            memmove(s_st.index->entries + 1, s_st.index->entries, sizeof(oldest) * s_st.index->count);
            s_st.index->entries[0] = oldest;
            ++s_st.index->count;
        }
        goto rollback;
    }
    if (full) {
        photo_rgb_name(oldest.name, rname, sizeof(rname));
        make_path(jpath, sizeof(jpath), "photos", oldest.name);
        make_path(rpath, sizeof(rpath), "photos", rname);
        unlink(jpath);
        unlink(rpath);
    }
    refresh_capacity_locked();
    schedule_reclaim_locked();
    if (out_name && cap > 0u) snprintf(out_name, cap, "%s", name);
    st_unlock();
    return true;

rollback:
    s_st.index->next_seq = previous_seq;
    unlink(jpath);
    unlink(rpath);
    st_unlock();
    return false;
}

bool mp_storage_photo_save(const uint16_t *rgb565, int w, int h,
                           bool mirror_x, bool is_sentry, uint32_t epoch_s,
                           char *out_name, size_t cap)
{
    return save_photo(rgb565, w, h, true, mirror_x, is_sentry, epoch_s, out_name, cap);
}

bool mp_storage_photo_import(const uint16_t *rgb565, int w, int h, uint32_t epoch_s,
                             char *out_name, size_t cap)
{
    return save_photo(rgb565, w, h, false, false, false, epoch_s, out_name, cap);
}

bool mp_storage_photo_read_rgb565(int index, uint16_t *dst, int dst_w, int dst_h)
{
    if (!dst || dst_w <= 0 || dst_h <= 0) return false;
    st_lock();
    if (!s_st.mounted || index < 0 || (uint32_t)index >= s_st.index->count) {
        st_unlock();
        return false;
    }
    char jname[32];
    snprintf(jname, sizeof(jname), "%s", s_st.index->entries[index].name);
    char rname[40], rpath[200];
    photo_rgb_name(jname, rname, sizeof(rname));
    make_path(rpath, sizeof(rpath), "photos", rname);

    const size_t expect = (size_t)MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H * sizeof(uint16_t);
    bool ok = false;
    FILE *f = fopen(rpath, "rb");
    if (f) {
        if (dst_w == MP_STORAGE_THUMB_W && dst_h == MP_STORAGE_THUMB_H) {
            ok = (fread(dst, 1u, expect, f) == expect);
        } else {
            uint16_t *tmp = (uint16_t *)st_alloc(expect);
            if (tmp && fread(tmp, 1u, expect, f) == expect) {
                for (int y = 0; y < dst_h; ++y) {
                    int sy = (y * MP_STORAGE_THUMB_H) / dst_h;
                    for (int x = 0; x < dst_w; ++x) {
                        int sx = (x * MP_STORAGE_THUMB_W) / dst_w;
                        dst[y * dst_w + x] = tmp[sy * MP_STORAGE_THUMB_W + sx];
                    }
                }
                ok = true;
            }
            st_free(tmp);
        }
        fclose(f);
    }

    if (!ok) {
        /* Fallback: decode persisted .jpg when .rgb thumbnail is missing or corrupted. */
        char jpath[200];
        make_path(jpath, sizeof(jpath), "photos", jname);
        struct stat st;
        if (stat(jpath, &st) == 0 && st.st_size > 4 && st.st_size <= (off_t)(256u * 1024u)) {
            size_t jlen = (size_t)st.st_size;
            uint8_t *jbuf = (uint8_t *)st_alloc(jlen);
            if (jbuf) {
                FILE *jf = fopen(jpath, "rb");
                size_t got = jf ? fread(jbuf, 1u, jlen, jf) : 0u;
                if (jf) fclose(jf);
                int jw = 0, jh = 0;
                if (got == jlen && mosaico_jpeg_get_info(jbuf, jlen, &jw, &jh) &&
                    jw > 0 && jh > 0 && (size_t)jw * (size_t)jh <= (size_t)(640u * 480u)) {
                    size_t dec_pix = (size_t)jw * (size_t)jh;
                    uint16_t *dec = (uint16_t *)st_alloc(dec_pix * sizeof(uint16_t));
                    int dw = 0, dh = 0;
                    if (dec && mosaico_jpeg_decode_rgb565(jbuf, jlen, dec, dec_pix, &dw, &dh) &&
                        dw > 0 && dh > 0) {
                        for (int y = 0; y < dst_h; ++y) {
                            int sy = (y * dh) / dst_h;
                            for (int x = 0; x < dst_w; ++x) {
                                int sx = (x * dw) / dst_w;
                                dst[y * dst_w + x] = dec[sy * dw + sx];
                            }
                        }
                        ok = true;
                    }
                    st_free(dec);
                }
                st_free(jbuf);
            }
        }
    }
    st_unlock();
    return ok;
}

static bool delete_photo_index_locked(int index)
{
    if (!s_st.mounted || index < 0 || (uint32_t)index >= s_st.index->count) return false;
    photo_disk_index_t *idx = s_st.index;
    photo_disk_entry_t removed = idx->entries[index];
    size_t tail = (idx->count - (uint32_t)index - 1u) * sizeof(removed);
    memmove(&idx->entries[index], &idx->entries[index + 1], tail);
    memset(&idx->entries[--idx->count], 0, sizeof(removed));
    if (!save_photo_index_locked()) {
        memmove(&idx->entries[index + 1], &idx->entries[index], tail);
        idx->entries[index] = removed;
        ++idx->count;
        return false;
    }
    char jpath[200], rpath[200], rname[40];
    photo_rgb_name(removed.name, rname, sizeof(rname));
    make_path(jpath, sizeof(jpath), "photos", removed.name);
    make_path(rpath, sizeof(rpath), "photos", rname);
    unlink(jpath);
    unlink(rpath);
    refresh_capacity_locked();
    schedule_reclaim_locked();
    return true;
}

bool mp_storage_photo_delete(int index)
{
    st_lock();
    bool ok = delete_photo_index_locked(index);
    st_unlock();
    return ok;
}

bool mp_storage_photo_delete_by_name(const char *name)
{
    if (!mp_storage_valid_filename(name, ".jpg")) return false;
    st_lock();
    bool ok = false;
    for (uint32_t i = 0u; s_st.mounted && i < s_st.index->count; ++i) {
        if (strcmp(s_st.index->entries[i].name, name) == 0) {
            ok = delete_photo_index_locked((int)i);
            break;
        }
    }
    st_unlock();
    return ok;
}

static bool resolve_media_path_locked(bool is_echo, const char *name, char *out, size_t cap)
{
    if (!s_st.mounted) return false;
    if (!mp_storage_valid_filename(name, is_echo ? ".wav" : ".jpg")) return false;
    make_path(out, cap, is_echo ? "echo" : "photos", name);
    return true;
}

bool mp_storage_file_stat(bool is_echo, const char *name, uint32_t *out_bytes)
{
    st_lock();
    char path[200];
    if (!resolve_media_path_locked(is_echo, name, path, sizeof(path))) {
        st_unlock();
        return false;
    }
    struct stat st;
    bool ok = (stat(path, &st) == 0 && st.st_size > 0);
    if (ok && out_bytes) *out_bytes = (uint32_t)st.st_size;
    st_unlock();
    return ok;
}

size_t mp_storage_file_read_at(bool is_echo, const char *name,
                               uint32_t offset, uint8_t *dst, size_t len)
{
    if (!dst || len == 0u) return 0u;
    st_lock();
    char path[200];
    if (!resolve_media_path_locked(is_echo, name, path, sizeof(path))) {
        st_unlock();
        return 0u;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        st_unlock();
        return 0u;
    }
    size_t got = 0u;
    if (fseek(f, (long)offset, SEEK_SET) == 0) {
        got = fread(dst, 1u, len, f);
    }
    fclose(f);
    st_unlock();
    return got;
}

bool mp_storage_file_open_read(bool is_echo, const char *name,
                               mp_storage_file_stream_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    st_lock();
    char path[200];
    if (!resolve_media_path_locked(is_echo, name, path, sizeof(path))) {
        st_unlock();
        return false;
    }
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0) {
        st_unlock();
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        st_unlock();
        return false;
    }
    out->fp = f;
    out->size = (uint32_t)st.st_size;
    out->pos = 0u;
    s_st.open_streams++;
    st_unlock();
    return true;
}

size_t mp_storage_file_read_stream(mp_storage_file_stream_t *stream,
                                   uint32_t offset, uint8_t *dst, size_t len)
{
    if (!stream || !stream->fp || !dst || len == 0u) return 0u;
    st_lock();
    FILE *f = (FILE *)stream->fp;
    size_t got = 0u;
    if (stream->pos == offset || fseek(f, (long)offset, SEEK_SET) == 0) {
        got = fread(dst, 1u, len, f);
        stream->pos = offset + (uint32_t)got;
    }
    st_unlock();
    return got;
}

void mp_storage_file_close(mp_storage_file_stream_t *stream)
{
    if (!stream || !stream->fp) return;
    st_lock();
    fclose((FILE *)stream->fp);
    stream->fp = NULL;
    stream->size = 0u;
    stream->pos = 0u;
    if (s_st.open_streams > 0u) s_st.open_streams--;
    st_unlock();
}

uint32_t mp_storage_file_crc32(bool is_echo, const char *name, uint32_t *out_bytes)
{
    if (out_bytes) *out_bytes = 0u;
    st_lock();
    char path[200];
    if (!resolve_media_path_locked(is_echo, name, path, sizeof(path))) {
        st_unlock();
        return 0u;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        st_unlock();
        return 0u;
    }
    size_t bcap = 4096u;
    uint8_t *heap_buf = (uint8_t *)st_alloc(bcap);
    uint8_t fallback[128];
    uint8_t *buf = heap_buf ? heap_buf : fallback;
    if (!heap_buf) bcap = sizeof(fallback);
    uint32_t crc = 0u;
    uint32_t total = 0u;
    size_t n;
    while ((n = fread(buf, 1u, bcap, f)) > 0u) {
        crc = mp_crc32_update(crc, buf, n);
        total += (uint32_t)n;
    }
    st_free(heap_buf);
    fclose(f);
    if (out_bytes) *out_bytes = total;
    st_unlock();
    return crc;
}

static bool save_echo(int slot, bool replace, const int16_t *pcm, uint32_t sample_count)
{
    if (slot < 0 || slot >= MP_ECHO_SLOTS || !pcm || sample_count == 0u) return false;
    st_lock();
    if (!s_st.mounted || (!replace && s_st.echo_valid[slot])) {
        st_unlock();
        return false;
    }
    char tname[24], fname[24], tpath[200], fpath[200];
    snprintf(tname, sizeof(tname), "ECHO_%02d.tmp", slot + 1);
    snprintf(fname, sizeof(fname), "ECHO_%02d.wav", slot + 1);
    make_path(tpath, sizeof(tpath), "echo", tname);
    make_path(fpath, sizeof(fpath), "echo", fname);

    uint32_t data_bytes = sample_count * 2u;
    uint8_t hdr[WAV_HDR_BYTES];
    memcpy(hdr + 0, "RIFF", 4);
    put_le32(hdr + 4, 36u + data_bytes);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    put_le32(hdr + 16, 16u);                  /* PCM fmt chunk size */
    put_le16(hdr + 20, 1u);                   /* PCM format */
    put_le16(hdr + 22, 1u);                   /* Mono */
    put_le32(hdr + 24, MP_AUDIO_RATE);        /* 16000 Hz */
    put_le32(hdr + 28, MP_AUDIO_RATE * 2u);   /* Byte rate */
    put_le16(hdr + 32, 2u);                   /* Block align */
    put_le16(hdr + 34, 16u);                  /* Bits per sample */
    memcpy(hdr + 36, "data", 4);
    put_le32(hdr + 40, data_bytes);

    struct stat existing;
    if (!replace && (stat(fpath, &existing) == 0 || errno != ENOENT)) {
        st_unlock();
        return false;
    }
    FILE *f = fopen(tpath, "wb");
    if (!f) {
        st_unlock();
        return false;
    }
    bool ok = (fwrite(hdr, 1u, sizeof(hdr), f) == sizeof(hdr)) &&
              (fwrite(pcm, 2u, sample_count, f) == sample_count);
    if (fflush(f) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) {
        unlink(tpath);
        st_unlock();
        return false;
    }
    if (replace) unlink(fpath);
    if (rename(tpath, fpath) != 0) {
        unlink(tpath);
        st_unlock();
        return false;
    }
    s_st.echo_valid[slot] = true;
    s_st.echo_bytes[slot] = WAV_HDR_BYTES + data_bytes;
    s_st.echo_samples[slot] = sample_count;
    recompute_echo_count_locked();
    refresh_capacity_locked();
    schedule_reclaim_locked();
    st_unlock();
    return true;
}

bool mp_storage_echo_save(int slot, const int16_t *pcm, uint32_t sample_count)
{
    return save_echo(slot, true, pcm, sample_count);
}

bool mp_storage_echo_import(int slot, const int16_t *pcm, uint32_t sample_count)
{
    return save_echo(slot, false, pcm, sample_count);
}

bool mp_storage_echo_load(int slot, int16_t *dst_pcm, uint32_t cap_samples,
                          uint32_t *out_samples)
{
    if (slot < 0 || slot >= MP_ECHO_SLOTS || !dst_pcm || cap_samples == 0u) return false;
    st_lock();
    if (!s_st.mounted) {
        st_unlock();
        return false;
    }
    char fname[24], fpath[200];
    snprintf(fname, sizeof(fname), "ECHO_%02d.wav", slot + 1);
    make_path(fpath, sizeof(fpath), "echo", fname);

    uint32_t wav_bytes = 0u, samples = 0u;
    if (!read_wav_header_locked(fpath, &wav_bytes, &samples)) {
        st_unlock();
        return false;
    }
    if (samples > cap_samples) samples = cap_samples;
    FILE *f = fopen(fpath, "rb");
    if (!f) {
        st_unlock();
        return false;
    }
    size_t got = 0u;
    if (fseek(f, WAV_HDR_BYTES, SEEK_SET) == 0) {
        got = fread(dst_pcm, 2u, samples, f);
    }
    fclose(f);
    if (out_samples) *out_samples = (uint32_t)got;
    st_unlock();
    return got > 0u;
}

bool mp_storage_echo_delete(int slot)
{
    if (slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    st_lock();
    if (!s_st.mounted) {
        st_unlock();
        return false;
    }
    char fname[24], fpath[200];
    snprintf(fname, sizeof(fname), "ECHO_%02d.wav", slot + 1);
    make_path(fpath, sizeof(fpath), "echo", fname);
    bool ok = (unlink(fpath) == 0 || errno == ENOENT);
    s_st.echo_valid[slot] = false;
    s_st.echo_bytes[slot] = 0u;
    s_st.echo_samples[slot] = 0u;
    recompute_echo_count_locked();
    refresh_capacity_locked();
    schedule_reclaim_locked();
    st_unlock();
    return ok;
}

bool mp_storage_echo_delete_by_name(const char *name, int *out_slot)
{
    if (!mp_storage_valid_filename(name, ".wav")) return false;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        char expect[24];
        snprintf(expect, sizeof(expect), "ECHO_%02d.wav", i + 1);
        if (strcmp(name, expect) == 0) {
            if (out_slot) *out_slot = i;
            return mp_storage_echo_delete(i);
        }
    }
    return false;
}

bool mp_storage_echo_info(int slot, mp_storage_echo_info_t *out)
{
    if (!out || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    memset(out, 0, sizeof(*out));
    out->slot = slot;
    snprintf(out->name, sizeof(out->name), "ECHO_%02d.wav", slot + 1);
    if (mp_storage_is_mounting()) return false;

    st_lock();
    if (!s_st.mounted) {
        st_unlock();
        return false;
    }
    if (s_st.echo_valid[slot]) {
        out->valid = true;
        out->wav_bytes = s_st.echo_bytes[slot];
        out->duration_ds = echo_duration_ds(s_st.echo_samples[slot]);
    }
    st_unlock();
    return out->valid;
}

void mp_storage_echo_sync_store(mp_store_t *store)
{
    if (!store) return;
    st_lock();
    if (!s_st.mounted) {
        st_unlock();
        return;
    }
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        char ename[24], epath[200];
        snprintf(ename, sizeof(ename), "ECHO_%02d.wav", i + 1);
        make_path(epath, sizeof(epath), "echo", ename);
        uint32_t bytes = 0u, samples = 0u;
        if (read_wav_header_locked(epath, &bytes, &samples)) {
            store->echo_slots[i].valid = 1u;
            store->echo_slots[i].duration_ds = echo_duration_ds(samples);
            s_st.echo_valid[i] = true;
            s_st.echo_bytes[i] = bytes;
            s_st.echo_samples[i] = samples;
        } else {
            store->echo_slots[i].valid = 0u;
            store->echo_slots[i].duration_ds = 0u;
            store->echo_slots[i].repeat_daily = 0u;
            s_st.echo_valid[i] = false;
            s_st.echo_bytes[i] = 0u;
            s_st.echo_samples[i] = 0u;
        }
    }
    recompute_echo_count_locked();
    refresh_capacity_locked();
    st_unlock();
}

bool mp_storage_echo_apply_cached(mp_store_t *store)
{
    if (!store || mp_storage_is_mounting()) return false;
    st_lock();
    if (!s_st.mounted) {
        st_unlock();
        return false;
    }
    bool changed = false;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        if (s_st.echo_valid[i]) {
            uint16_t ds = echo_duration_ds(s_st.echo_samples[i]);
            if (store->echo_slots[i].valid != 1u || store->echo_slots[i].duration_ds != ds) {
                store->echo_slots[i].valid = 1u;
                store->echo_slots[i].duration_ds = ds;
                changed = true;
            }
        } else {
            if (store->echo_slots[i].valid != 0u || store->echo_slots[i].duration_ds != 0u ||
                store->echo_slots[i].repeat_daily != 0u) {
                store->echo_slots[i].valid = 0u;
                store->echo_slots[i].duration_ds = 0u;
                store->echo_slots[i].repeat_daily = 0u;
                changed = true;
            }
        }
    }
    st_unlock();
    return changed;
}

static bool wipe_dir_files_locked(const char *sub)
{
    char dir_path[200];
    make_path(dir_path, sizeof(dir_path), sub, NULL);
    /* Re-open across passes because unlink() during readdir() can shift LittleFS
     * directory offsets and skip sibling entries. 128 photos * 2 + index = 257. */
    for (int pass = 0; pass < 512; ++pass) {
        DIR *d = opendir(dir_path);
        if (!d) return errno == ENOENT;
        bool saw_entry = false;
        bool removed = false;
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            saw_entry = true;
            char child[260];
            if (snprintf(child, sizeof(child), "%s/%s", dir_path, ent->d_name) < (int)sizeof(child)) {
                if (unlink(child) == 0) removed = true;
            }
        }
        closedir(d);
        if (!saw_entry) return true;
        if (!removed) return false;
    }
    return false;
}

bool mp_storage_wipe_photos(void)
{
    bool ok = false;
    mp_photo_save_drain();
    st_lock();
    if (s_st.mounted && s_st.index) {
        ok = wipe_dir_files_locked("photos");
        memset(s_st.index, 0, sizeof(*s_st.index));
        refresh_capacity_locked();
        schedule_reclaim_locked();
    }
    st_unlock();
    return ok;
}

static bool valid_app_seg(const char *s)
{
    if (!s || !s[0] || s[0] == '.') return false;
    size_t n = 0u;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p, ++n) {
        if (n >= 31u) return false;
        unsigned char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-' || c == '.')) {
            return false;
        }
        if (c == '.' && p[1] == '.') return false;
    }
    return true;
}

static bool app_file_path(char *dir, size_t dir_cap, char *path, size_t path_cap,
                          const char *slug, const char *name)
{
    if (!valid_app_seg(slug) || !valid_app_seg(name)) return false;
    int dn = snprintf(dir, dir_cap, "%s/pocket/apps/%s", s_st.base_root, slug);
    if (dn <= 0 || (size_t)dn >= dir_cap) return false;
    if (path && path_cap) {
        int pn = snprintf(path, path_cap, "%s/%s", dir, name);
        if (pn <= 0 || (size_t)pn >= path_cap) return false;
    }
    return true;
}

bool mp_storage_app_exists(const char *slug, const char *name)
{
    bool ok = false;
    st_lock();
    if (s_st.mounted) {
        char dir[200], path[240];
        struct stat st;
        if (app_file_path(dir, sizeof(dir), path, sizeof(path), slug, name) &&
            stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
            ok = true;
        }
    }
    st_unlock();
    return ok;
}

bool mp_storage_app_read(const char *slug, const char *name,
                         void *dst, size_t cap, size_t *out_len)
{
    if (out_len) *out_len = 0u;
    if (!dst || cap == 0u) return false;
    bool ok = false;
    st_lock();
    if (s_st.mounted) {
        char dir[200], path[240];
        if (app_file_path(dir, sizeof(dir), path, sizeof(path), slug, name)) {
            FILE *f = fopen(path, "rb");
            if (f) {
                size_t got = fread(dst, 1u, cap, f);
                bool at_eof = feof(f) != 0 || got < cap;
                if (got == cap) {
                    int extra = fgetc(f);
                    at_eof = (extra == EOF);
                }
                int err = ferror(f);
                fclose(f);
                if (!err && at_eof) {
                    if (out_len) *out_len = got;
                    ok = true;
                }
            }
        }
    }
    st_unlock();
    return ok;
}

bool mp_storage_app_write(const char *slug, const char *name,
                          const void *src, size_t len)
{
    if (len > 0u && !src) return false;
    if (len > 128u * 1024u) return false;
    bool ok = false;
    st_lock();
    if (s_st.mounted) {
        char root[180], dir[200], path[240], tmp[252];
        make_path(root, sizeof(root), "apps", NULL);
        if (app_file_path(dir, sizeof(dir), path, sizeof(path), slug, name) &&
            snprintf(tmp, sizeof(tmp), "%s.tmp", path) < (int)sizeof(tmp)) {
            ensure_dir(root);
            ensure_dir(dir);
            FILE *f = fopen(tmp, "wb");
            if (f) {
                size_t wr = len ? fwrite(src, 1u, len, f) : 0u;
                int ferr = ferror(f);
                int cerr = fclose(f);
                if (wr == len && !ferr && cerr == 0) {
                    (void)unlink(path);
                    if (rename(tmp, path) == 0) {
                        ok = true;
                        refresh_capacity_locked();
                        schedule_reclaim_locked();
                    } else {
                        (void)unlink(tmp);
                    }
                } else {
                    (void)unlink(tmp);
                }
            }
        }
    }
    st_unlock();
    return ok;
}

bool mp_storage_app_delete(const char *slug, const char *name)
{
    bool ok = false;
    st_lock();
    if (s_st.mounted) {
        char dir[200], path[240];
        if (app_file_path(dir, sizeof(dir), path, sizeof(path), slug, name)) {
            if (unlink(path) == 0 || errno == ENOENT) {
                ok = true;
                refresh_capacity_locked();
                schedule_reclaim_locked();
            }
        }
    }
    st_unlock();
    return ok;
}

static bool wipe_apps_tree_locked(void)
{
    char apps_dir[200];
    make_path(apps_dir, sizeof(apps_dir), "apps", NULL);
    for (int pass = 0; pass < 64; ++pass) {
        DIR *d = opendir(apps_dir);
        if (!d) return errno == ENOENT;
        bool saw = false, removed = false;
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
            saw = true;
            char sub[260], child[300];
            if (snprintf(sub, sizeof(sub), "%s/%s", apps_dir, ent->d_name) >= (int)sizeof(sub)) continue;
            DIR *sd = opendir(sub);
            if (sd) {
                struct dirent *se;
                while ((se = readdir(sd)) != NULL) {
                    if (strcmp(se->d_name, ".") == 0 || strcmp(se->d_name, "..") == 0) continue;
                    if (snprintf(child, sizeof(child), "%s/%s", sub, se->d_name) < (int)sizeof(child)) {
                        if (unlink(child) == 0) removed = true;
                    }
                }
                closedir(sd);
                if (rmdir(sub) == 0) removed = true;
            } else if (unlink(sub) == 0) {
                removed = true;
            }
        }
        closedir(d);
        if (!saw) return true;
        if (!removed) return false;
    }
    return false;
}

bool mp_storage_wipe_pocket(void)
{
    bool ok = false;
    mp_photo_save_drain();
    st_lock();
    if (s_st.mounted && s_st.index) {
        bool ok_p = wipe_dir_files_locked("photos");
        bool ok_e = wipe_dir_files_locked("echo");
        bool ok_a = wipe_apps_tree_locked();
        ok = ok_p && ok_e && ok_a;
        memset(s_st.index, 0, sizeof(*s_st.index));
        memset(s_st.echo_valid, 0, sizeof(s_st.echo_valid));
        memset(s_st.echo_bytes, 0, sizeof(s_st.echo_bytes));
        memset(s_st.echo_samples, 0, sizeof(s_st.echo_samples));
        s_st.echo_count = 0u;
        refresh_capacity_locked();
        schedule_reclaim_locked();
    }
    st_unlock();
    return ok;
}
