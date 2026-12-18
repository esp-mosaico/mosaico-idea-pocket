// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: system reminder storage contract. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_REMINDER_COUNT       6u
#define MOSAICO_REMINDER_TEXT_BYTES  120u
#define MOSAICO_REMINDER_REPLY_BYTES 2048u

typedef enum {
    MOSAICO_REMINDER_WAITING = 0,
    MOSAICO_REMINDER_SUBMITTED,
    MOSAICO_REMINDER_MISSED,
    MOSAICO_REMINDER_SHOWN_LOCALLY,
} mosaico_reminder_status_t;

typedef struct {
    int32_t delay_seconds;
    char at[17];
    bool daily;
    bool execute;
    char text[MOSAICO_REMINDER_TEXT_BYTES + 1u];
} mosaico_reminder_spec_t;

typedef struct {
    int64_t due_at;
    uint32_t id;
    uint32_t delay_seconds;
    uint8_t daily;
    uint8_t execute;
    uint8_t status;
    uint8_t reserved;
    char text[MOSAICO_REMINDER_TEXT_BYTES + 1u];
} mosaico_reminder_t;

typedef struct {
    uint32_t next_id;
    mosaico_reminder_t entries[MOSAICO_REMINDER_COUNT];
} mosaico_reminders_t;

#ifdef __cplusplus
}
#endif
