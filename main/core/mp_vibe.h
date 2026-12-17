// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MP_SHARED_MAX 16
#define MP_SHARED_KEY 16
#define MP_SHARED_VALUE 257

typedef enum {
    MP_VIBE_LIST, MP_VIBE_READ, MP_VIBE_ADD, MP_VIBE_EDIT, MP_VIBE_RENAME,
    MP_VIBE_REMOVE, MP_VIBE_PROMPT, MP_VIBE_ENTER
} mp_vibe_op_t;
typedef enum {
    MP_VIBE_WAIT, MP_VIBE_OK, MP_VIBE_FAILED, MP_VIBE_FULL, MP_VIBE_CONFLICT,
    MP_VIBE_INVALID, MP_VIBE_SIMULATED
} mp_vibe_result_t;
typedef struct {
    char keys[MP_SHARED_MAX][MP_SHARED_KEY];
    uint8_t count;
    bool prompt;
} mp_vibe_info_t;

/* Single unified NVS namespace on the default `nvs` partition for all
 * Pocket & framework app configuration (state, product blob, schedule, rules,
 * provisioning flags, and Bilibili fan cache). */
#define MP_NVS_NS "mosaico"

typedef enum {
    MP_RESET_SYSTEM_ONLY = 0, /* Keep photos, audio, and local Pocket data. */
    MP_RESET_WITH_PHOTOS,     /* Also delete stored photos; keep audio and local data. */
    MP_RESET_ALL,             /* Also delete photos, audio, and erase entire default `nvs`. */
} mp_vibe_reset_mode_t;

void mp_vibe_identity(char sha[13], char mac[18]);
void mp_vibe_set_reset_mode(mp_vibe_reset_mode_t mode);
mp_vibe_reset_mode_t mp_vibe_get_reset_mode(void);
bool mp_vibe_user_key(const char *key);
bool mp_vibe_secret(const char *key);
/* One UI producer. Jobs own their argument copies and never reference a page. */
bool mp_vibe_begin(mp_vibe_op_t op, const char *key, const char *value);
mp_vibe_result_t mp_vibe_take(mp_vibe_info_t *info, char value[MP_SHARED_VALUE]);
void mp_vibe_discard(void);
bool mp_vibe_busy(void);
