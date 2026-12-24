// SPDX-License-Identifier: Apache-2.0
/**
 * Persistent onboard SPI NAND Flash (LittleFS `/nand/pocket`) media storage
 * for Mosaico Pocket photos (.jpg + 160x120 .rgb preview) and Echo voice
 * recordings (standard 16 kHz 16-bit mono .wav).
 *
 * Strictly shares Vibe Mode's LittleFS NAND volume discipline via the BSP
 * `mosaico_nand_storage` component (`CONFIG_MOSAICO_NAND_STORAGE_ENABLE=y`):
 *  - Never formats NAND automatically; preserves on-disk geometry & Vibe Mode
 *    bad-block reserve, keeping UI/Recovery available on mount failure.
 *  - Runs post-commit debounced `mosaico_nand_storage_reclaim()` with all file
 *    handles closed so Dhara stays fast over long-term photo/audio churn.
 *  - Keeps all Pocket files exclusively under `/nand/pocket/`.
 *  - Compiles identically on Host (using a local temp directory) for ASan/UBSan tests.
 */
#pragma once

#include "mp_hw_bridge.h"
#include "mp_store.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_STORAGE_MAX_PHOTOS   128
#define MP_STORAGE_THUMB_W      160
#define MP_STORAGE_THUMB_H      120

typedef struct {
    bool mounted;
    uint32_t total_kb;
    uint32_t used_kb;
    uint16_t photo_count;
    uint16_t echo_count;
    char probe_note[64];
} mp_storage_info_t;

typedef struct {
    char name[32];       /* e.g. "IMG_001.jpg" */
    bool is_sentry;
    uint32_t epoch_s;
    uint32_t jpg_bytes;
    uint16_t width;
    uint16_t height;
} mp_storage_photo_info_t;

typedef struct {
    int slot;            /* 0..MP_ECHO_SLOTS-1 */
    char name[24];       /* e.g. "ECHO_01.wav" */
    bool valid;
    uint32_t wav_bytes;
    uint16_t duration_ds;
} mp_storage_echo_info_t;

#ifndef ESP_PLATFORM
/* Override root directory on Host tests (must be called before mp_storage_init). */
void mp_storage_set_host_root(const char *root_dir);
#endif

/* Prepare storage mutex before spawning a background mount worker. */
void mp_storage_prepare_lock(void);
void mp_storage_begin_async_mount(void);
bool mp_storage_is_mounting(void);
bool mp_storage_wait_ready(uint32_t timeout_ms);

/* Mount onboard SPI NAND LittleFS (once) and load photo/echo indices. */
bool mp_storage_init(void);
void mp_storage_deinit(void);
bool mp_storage_is_mounted(void);
void mp_storage_get_info(mp_storage_info_t *out);

/* Photo persistence (/nand/pocket/photos/IMG_xxx.jpg + .rgb + index.bin) */
int mp_storage_photo_count(void);
bool mp_storage_photo_info(int index, mp_storage_photo_info_t *out);
bool mp_storage_photo_save(const uint16_t *rgb565, int w, int h,
                           bool mirror_x, bool is_sentry, uint32_t epoch_s,
                           char *out_name, size_t cap);
bool mp_storage_photo_read_rgb565(int index, uint16_t *dst, int dst_w, int dst_h);
bool mp_storage_photo_delete(int index);
bool mp_storage_photo_delete_by_name(const char *name);

/* Phone imports never evict a photo or replace an occupied recording. */
bool mp_storage_photo_import(const uint16_t *rgb565, int w, int h, uint32_t epoch_s,
                             char *out_name, size_t cap);
bool mp_storage_echo_import(int slot, const int16_t *pcm, uint32_t sample_count);

/* Streaming read of persisted .jpg/.wav files (strict filename check) */
typedef struct {
    void *fp;
    uint32_t size;
    uint32_t pos;
} mp_storage_file_stream_t;

bool mp_storage_valid_filename(const char *name, const char *required_ext);
bool mp_storage_file_stat(bool is_echo, const char *name, uint32_t *out_bytes);
size_t mp_storage_file_read_at(bool is_echo, const char *name,
                               uint32_t offset, uint8_t *dst, size_t len);
bool mp_storage_file_open_read(bool is_echo, const char *name,
                               mp_storage_file_stream_t *out);
size_t mp_storage_file_read_stream(mp_storage_file_stream_t *stream,
                                   uint32_t offset, uint8_t *dst, size_t len);
void mp_storage_file_close(mp_storage_file_stream_t *stream);
uint32_t mp_storage_file_crc32(bool is_echo, const char *name, uint32_t *out_bytes);

/* Echo WAV persistence (/nand/pocket/echo/ECHO_01..08.wav, 16kHz 16-bit mono) */
bool mp_storage_echo_save(int slot, const int16_t *pcm, uint32_t sample_count);
bool mp_storage_echo_load(int slot, int16_t *dst_pcm, uint32_t cap_samples,
                          uint32_t *out_samples);
bool mp_storage_echo_delete(int slot);
bool mp_storage_echo_delete_by_name(const char *name, int *out_slot);
bool mp_storage_echo_info(int slot, mp_storage_echo_info_t *out);
void mp_storage_echo_sync_store(mp_store_t *store);
/* Apply cached echo slot headers without re-reading WAV files; returns true if store changed. */
bool mp_storage_echo_apply_cached(mp_store_t *store);

/* Generic per-app blob storage under /nand/pocket/apps/<slug>/<name>.
 * Safe-segment validation blocks traversal; writes atomically via temp+rename. */
bool mp_storage_app_read(const char *slug, const char *name,
                         void *dst, size_t cap, size_t *out_len);
bool mp_storage_app_write(const char *slug, const char *name,
                          const void *src, size_t len);
bool mp_storage_app_delete(const char *slug, const char *name);
bool mp_storage_app_exists(const char *slug, const char *name);

/* Factory wipe: removes ONLY files under /nand/pocket/ (never touches Recovery data).
 * Returns true only when mounted and every entry was removed with no unlink failures. */
bool mp_storage_wipe_photos(void);
bool mp_storage_wipe_pocket(void);

/* Standard IEEE 802.3 CRC-32 helper shared by storage & BLE transfer. */
uint32_t mp_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
