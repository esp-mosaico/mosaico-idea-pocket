// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define B_FANS_HISTORY 30u
#define B_FANS_UID_DIGITS 20u
#define B_FANS_MAX_COUNT UINT64_C(9999999999)

typedef struct {
    uint64_t first;
    uint64_t last;
    uint32_t day;
    uint8_t baseline_known;
} b_fans_day_t;

typedef struct {
    char uid[B_FANS_UID_DIGITS + 1];
    uint8_t history_count;
    uint64_t observed_at_s;
    uint64_t saved_at_s;
    b_fans_day_t history[B_FANS_HISTORY];
} mp_fans_log_t;

typedef enum {
    MP_FANS_WAITING,
    MP_FANS_LIVE,
    MP_FANS_OFFLINE,
    MP_FANS_LIMITED,
    MP_FANS_ACCOUNT,
    MP_FANS_INVALID,
    MP_FANS_CLOCK,
} mp_fans_status_t;

enum {
    BF_PRESET_COUNT = 2,
    BF_CUSTOM_UID = BF_PRESET_COUNT,
    BF_SLOTS = BF_PRESET_COUNT + 1,
};

typedef enum {
    MP_FANS_LOAD,
    MP_FANS_SAVE_CUSTOM,
    MP_FANS_FETCH,
    MP_FANS_FETCH_BACKGROUND,
} mp_fans_job_kind_t;

typedef struct {
    unsigned slot;
    mp_fans_job_kind_t kind;
    mp_fans_status_t status;
    mp_fans_log_t log;
} mp_fans_result_t;

bool mp_fans_valid_uid(const char *uid);
mp_fans_status_t mp_fans_parse(const char *json, int http, const char *uid, uint64_t *count);
bool mp_fans_record(mp_fans_log_t *log, uint64_t count, uint64_t seconds);
bool mp_fans_log_valid(const mp_fans_log_t *log, const char *uid);

/* Render task only. A job owns its copy of the log, never the shared app arena. */
bool mp_fans_request(unsigned slot, const mp_fans_log_t *log, mp_fans_job_kind_t kind);
mp_fans_result_t *mp_fans_poll(void);
void mp_fans_release(mp_fans_result_t *result);
void mp_fans_stop(void);
void mp_fans_wait_idle(uint32_t timeout_ms);
