// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mp_bfans_net.h"

#define B_FANS_LIVE_POINTS 60u
#define MP_FANS_ACTIVE_MS 10000u
#define MP_FANS_BACKGROUND_MS 300000u

typedef struct {
    uint64_t observed_at_s;
    uint64_t count;
    bool background;
} b_fans_live_point_t;

typedef struct {
    mp_fans_log_t log;
    mp_fans_status_t status;
    uint32_t next_ms;
    uint32_t retry_ms;
    uint32_t received_ms;
    uint32_t live_day;
    unsigned live_point_count;
    b_fans_live_point_t live_points[B_FANS_LIVE_POINTS];
    uint64_t last_background_s;
    bool cache_checked;
} mp_fans_account_t;

/* Owned by the shell in PSRAM. Only the main loop mutates this state. */
typedef struct {
    mp_fans_account_t accounts[BF_SLOTS];
    uint32_t earliest_ms;
    uint32_t save_retry_ms;
    unsigned cursor;
    bool online;
    bool busy;
    bool foreground;
    bool custom_dirty;
} mp_fans_service_t;

extern const char *const mp_fans_presets[BF_PRESET_COUNT];

void mp_fans_init(mp_fans_service_t *svc);
void mp_fans_tick(mp_fans_service_t *svc, uint32_t now, bool online, bool foreground);
void mp_fans_refresh(mp_fans_service_t *svc, unsigned slot, uint32_t now);
unsigned mp_fans_set_custom(mp_fans_service_t *svc, const char *uid);
