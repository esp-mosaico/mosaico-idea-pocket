// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: system scheduler runtime contract. */
#pragma once

#include "mosaico_countdown.h"
#include "mosaico_reminders.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    mosaico_reminders_t reminders;
    mosaico_countdown_t timer;
    uint32_t deadline_ids[MOSAICO_REMINDER_COUNT];
    uint32_t deadlines[MOSAICO_REMINDER_COUNT];
    uint32_t now_ms;
    uint32_t created_id;
    uint32_t created_ms;
    uint32_t submitted_id;
    uint32_t submitted_ms;
    uint32_t mcp_completed;
    uint32_t notification_count;
    uint32_t last_notice_ms;
    bool ready;
    bool notice_active;
    bool mcp_applied;
} mosaico_scheduler_snapshot_t;

bool mosaico_rt_scheduler_snapshot(mosaico_scheduler_snapshot_t *snapshot);
typedef void (*mosaico_scheduler_delivery_fn)(uint32_t id, const char *text, void *user_context);
void mosaico_rt_scheduler_set_delivery_cb(mosaico_scheduler_delivery_fn cb, void *user_context);
const char *mosaico_rt_reminder_add(const mosaico_reminder_spec_t *spec, uint32_t *id);
bool mosaico_rt_reminder_cancel(uint32_t id);
bool mosaico_rt_reminder_import(const mosaico_reminders_t *legacy);
bool mosaico_rt_reminder_announce(const char *text, bool execute);
bool mosaico_rt_timer_start(uint32_t duration_ms, const char *text);
void mosaico_rt_timer_pause(void);
void mosaico_rt_timer_resume(void);
void mosaico_rt_timer_stop(void);

#ifdef __cplusplus
}
#endif
