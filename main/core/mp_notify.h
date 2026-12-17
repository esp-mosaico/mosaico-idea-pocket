// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_store.h"

#define MP_NOTICE_LIMIT 20
#define MP_SYSTEM_POWER_KEY 1
typedef enum { MP_NOTIFY_NORMAL, MP_NOTIFY_QUIET, MP_NOTIFY_OFF } mp_notify_mode_t;

typedef struct {
    uint32_t serial, key;
    uint8_t app, tab, hour, minute;
    bool unread, system;
    char title[64], detail[80];
} mp_notice_t;

typedef struct {
    mp_notice_t entries[MP_NOTICE_LIMIT];
    uint32_t serial, banner, banner_until;
    uint32_t stable_since;
    uint8_t count, power_level, candidate;
    bool banner_waiting;
} mp_notifications_t;

/* Called on the product thread. All text is copied. Reuse an app-local key to update. */
bool mp_notify_post(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, uint8_t tab,
                    const char *title, const char *detail);
bool mp_notify_remove(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key);
void mp_notify_clear(mp_notifications_t *n);
void mp_notify_delete(mp_notifications_t *n, unsigned index);
unsigned mp_notify_unread(const mp_notifications_t *n);
bool mp_notify_set_mode(mp_ctx_t *ctx, mp_app_id_t app, mp_notify_mode_t mode);
void mp_notify_delivered(mp_ctx_t *ctx, uint32_t reminder_id, const char *text);
void mp_notify_filter_pending(struct mp_bg *bg, const mp_store_t *store, const mp_sensors_t *sensors);
bool mp_notify_alert(struct mp_bg *bg, const mp_store_t *store, const mp_sensors_t *sensors,
                     unsigned kind, int slot, const char *title, const char *detail);
void mp_notify_tick(mp_ctx_t *ctx, uint16_t flags, bool *pause);
bool mp_reminder_at(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, uint8_t tab,
                    uint32_t epoch, const char *title);
bool mp_reminder_after(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, uint8_t tab,
                       uint32_t seconds, const char *title);
bool mp_reminder_cancel(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key);
bool mp_dialog_confirm(mp_ctx_t *ctx, uint16_t token, const char *title, const char *text, bool danger);
