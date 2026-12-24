// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MP_MEDIA_WIDTH 320
#define MP_MEDIA_HEIGHT 240
#define MP_MEDIA_AUDIO_BYTES 320000u

/* HTTP imports never replace existing photos or recordings. */
typedef enum {
    MP_IMPORT_OK, MP_IMPORT_INVALID, MP_IMPORT_INTERRUPTED, MP_IMPORT_FULL, MP_IMPORT_STORAGE
} mp_import_result_t;

mp_import_result_t mp_media_import(bool photo, size_t n, void *ctx,
                                   bool (*read_all)(void *, void *, size_t), char name[32]);
/* JPEG produced by the Photos share action on the private hotspot. */
mp_import_result_t mp_media_import_jpeg(size_t n, void *ctx,
                                       bool (*read_all)(void *, void *, size_t), char name[32]);
bool mp_media_take_echo_change(void);
uint8_t mp_media_take_echo_import_mask(void);
/* An outbound session pins one persisted filename, never a mutable gallery index. */
bool mp_media_select(bool echo, int index, char file[32]);
size_t mp_media_offer_json(const char *file, char *buf, size_t cap);
