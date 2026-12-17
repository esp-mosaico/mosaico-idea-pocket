// SPDX-License-Identifier: Apache-2.0
#include "mp_notify.h"
#include "mp_bg.h"
#include "mp_shell.h"
#include <string.h>

/* Keep copied UTF-8 valid even when a long external reminder is truncated. */
static void copy_text(char *dst, size_t cap, const char *src)
{
    size_t len = 0;
    if (src) {
        while (len + 1 < cap && src[len]) ++len;
        while (len && (src[len] & 0xc0) == 0x80) --len;
        memcpy(dst, src, len);
    }
    dst[len] = 0;
}

unsigned mp_notify_unread(const mp_notifications_t *n)
{
    unsigned count = 0;
    for (unsigned i = 0; i < n->count; ++i) count += n->entries[i].unread;
    return count;
}

void mp_notify_clear(mp_notifications_t *n)
{
    n->count = 0;
    n->banner = 0;
}

void mp_notify_delete(mp_notifications_t *n, unsigned i)
{
    if (i >= n->count) return;
    if (n->entries[i].serial == n->banner) n->banner = 0;
    --n->count;
    memmove(n->entries + i, n->entries + i + 1, (n->count - i) * sizeof(n->entries[0]));
}

static bool remove_key(mp_notifications_t *n, uint8_t app, uint32_t key)
{
    for (unsigned i = 0; i < n->count; ++i) {
        if (n->entries[i].app != app || n->entries[i].key != key) continue;
        mp_notify_delete(n, i);
        return true;
    }
    return false;
}

static void record(mp_notifications_t *n, const mp_sensors_t *s, mp_app_id_t app,
                   uint32_t key, uint8_t tab, const char *title, const char *detail,
                   bool system, bool banner)
{
    mp_notice_t item = {.key = key, .app = app, .tab = tab, .unread = true, .system = system};
    if (s) { item.hour = s->hour; item.minute = s->minute; }
    copy_text(item.title, sizeof(item.title), title);
    copy_text(item.detail, sizeof(item.detail), detail);
    if (!++n->serial) ++n->serial;
    item.serial = n->serial;
    remove_key(n, app, key);
    if (n->count == MP_NOTICE_LIMIT) mp_notify_delete(n, MP_NOTICE_LIMIT - 1);
    memmove(n->entries + 1, n->entries, n->count * sizeof(item));
    n->entries[0] = item;
    ++n->count;
    if (banner) {
        n->banner = item.serial;
        n->banner_waiting = true;
    }
}

static bool quiet(const mp_store_t *store, const mp_sensors_t *s, mp_app_id_t app)
{
    return store && (store->notify_mode[app] != MP_NOTIFY_NORMAL ||
                     (s && mp_bg_is_dnd_now(store, s->hour)));
}

static bool app_post(mp_ctx_t *ctx, mp_app_id_t app, uint32_t key, uint8_t tab,
                     const char *title, const char *detail, bool silent)
{
    if (!ctx || !ctx->bg || !ctx->store || !mp_app_get(app) || !title || !*title ||
        ctx->store->notify_mode[app] == MP_NOTIFY_OFF) return false;
    record(&ctx->bg->notifications, ctx->sensors, app, key, tab, title, detail, false,
           !silent && !quiet(ctx->store, ctx->sensors, app));
    if (ctx->owner) ctx->owner->dirty = true;
    return true;
}

bool mp_notify_post(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, uint8_t tab,
                    const char *title, const char *detail)
{
    return app_post(ctx, app, key, tab, title, detail, false);
}

bool mp_notify_remove(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key)
{
    if (!ctx || !ctx->bg || !mp_app_get(app)) return false;
    if (ctx->owner) ctx->owner->dirty = true;
    return remove_key(&ctx->bg->notifications, app, key);
}

void mp_notify_delivered(mp_ctx_t *ctx, uint32_t reminder_id, const char *text)
{
    if (!ctx || !ctx->bg) return;
    /* The runtime already played audio or showed its own offline fallback. */
    record(&ctx->bg->notifications, ctx->sensors, reminder_id ? MP_APP_XIAOZHI : MP_APP_CLOCK,
           0x80000000u | reminder_id, reminder_id ? 0 : 2, text, NULL, true, false);
    if (ctx->owner) ctx->owner->dirty = true;
}

static mp_app_id_t source(unsigned kind)
{
    if (kind == MP_ALERT_ALARM || kind == MP_ALERT_TIMER) return MP_APP_CLOCK;
    if (kind == MP_ALERT_ECHO) return MP_APP_ECHO;
    if (kind == MP_ALERT_BATTERY) return MP_APP_NONE;
    return MP_APP_FOCUS;
}

bool mp_notify_alert(mp_bg_t *bg, const mp_store_t *store, const mp_sensors_t *s,
                     unsigned kind, int slot, const char *title, const char *detail)
{
    mp_app_id_t app = source(kind);
    bool system = app == MP_APP_CLOCK || kind == MP_ALERT_BATTERY;
    if (!system && store && store->notify_mode[app] == MP_NOTIFY_OFF) return false;
    uint32_t key = kind == MP_ALERT_BATTERY ? MP_SYSTEM_POWER_KEY : 0x10000u + kind * 256u + (uint8_t)slot;
    uint8_t tab = kind == MP_ALERT_TIMER ? 2 : kind == MP_ALERT_ECHO ? slot : 0;
    record(&bg->notifications, s, app, key, tab, title, detail, system, false);
    return system || !quiet(store, s, app);
}

/* Policy can change while a game or a system announcement holds the queue.
 * Records were inserted when posted, so filtering delivery keeps the history. */
void mp_notify_filter_pending(mp_bg_t *bg, const mp_store_t *store, const mp_sensors_t *s)
{
    if (!bg || !bg->pending_count) return;
    unsigned dst = 0;
    for (unsigned i = 0; i < bg->pending_count; ++i) {
        mp_app_id_t app = source(bg->pending[i].kind);
        if (app == MP_APP_NONE) {
            if (s && s->charging) continue;
        } else if (app != MP_APP_CLOCK && quiet(store, s, app)) {
            continue;
        }
        if (dst != i) bg->pending[dst] = bg->pending[i];
        ++dst;
    }
    bg->pending_count = dst;
    bg->has_deferred_alert = dst != 0;
}

static void drop_alerts(mp_ctx_t *ctx, mp_app_id_t app)
{
    mp_bg_t *bg = ctx->bg;
    if (bg->has_active_alert && source(bg->active_alert.kind) == app) mp_bg_dismiss_alert(bg);
    mp_notify_filter_pending(bg, ctx->store, ctx->sensors);
}

bool mp_notify_set_mode(mp_ctx_t *ctx, mp_app_id_t app, mp_notify_mode_t mode)
{
    if (!ctx || !ctx->store || !ctx->bg || !mp_app_get(app) || (unsigned)mode > MP_NOTIFY_OFF) return false;
    ctx->store->notify_mode[app] = mode;
    if (mode != MP_NOTIFY_NORMAL) {
        if (app != MP_APP_CLOCK) drop_alerts(ctx, app);
        mp_notifications_t *n = &ctx->bg->notifications;
        for (int i = n->count - 1; i >= 0; --i) {
            const mp_notice_t *item = &n->entries[i];
            if (item->app != app || item->system) continue;
            if (n->banner == item->serial) n->banner = 0;
            if (mode == MP_NOTIFY_OFF) mp_notify_delete(n, i);
        }
    }
    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->owner) ctx->owner->dirty = true;
    return true;
}

static mp_reminder_t *find_slot(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, bool create)
{
    if (!ctx || !ctx->store || !mp_app_get(app)) return NULL;
    mp_reminder_t *empty = NULL;
    for (int i = 0; i < MP_REMINDER_SLOTS; ++i) {
        mp_reminder_t *slot = &ctx->store->reminders[i];
        if (!slot->epoch) empty = slot;
        else if (slot->app == app && slot->key == key) return slot;
    }
    return create ? empty : NULL;
}

bool mp_reminder_at(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, uint8_t tab,
                    uint32_t epoch, const char *title)
{
    mp_reminder_t *slot = find_slot(ctx, app, key, true);
    if (!slot || !epoch || !title || !*title || !ctx->sensors ||
        (ctx->sensors->time_synced && epoch <= ctx->sensors->epoch_s)) return false;
    *slot = (mp_reminder_t){.epoch = epoch, .key = key, .app = app, .tab = tab};
    copy_text(slot->title, sizeof(slot->title), title);
    if (ctx->request_save) ctx->request_save(ctx);
    return true;
}

bool mp_reminder_after(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key, uint8_t tab,
                       uint32_t seconds, const char *title)
{
    if (!ctx || !ctx->sensors || !seconds || !ctx->sensors->time_synced ||
        UINT32_MAX - ctx->sensors->epoch_s < seconds) return false;
    return mp_reminder_at(ctx, app, key, tab, ctx->sensors->epoch_s + seconds, title);
}

bool mp_reminder_cancel(mp_ctx_t *ctx, mp_app_id_t app, uint16_t key)
{
    mp_reminder_t *slot = find_slot(ctx, app, key, false);
    if (!slot) return false;
    slot->epoch = 0;
    if (ctx->request_save) ctx->request_save(ctx);
    return true;
}

void mp_notify_tick(mp_ctx_t *ctx, uint16_t flags, bool *pause)
{
    const mp_sensors_t *s = ctx->sensors;
    mp_notifications_t *n = &ctx->bg->notifications;
    if (s->time_synced && s->epoch_s) {
        for (int i = 0; i < MP_REMINDER_SLOTS; ++i) {
            mp_reminder_t *slot = &ctx->store->reminders[i];
            if (!slot->epoch || slot->epoch > s->epoch_s) continue;
            bool missed = s->epoch_s - slot->epoch > 300;
            slot->epoch = 0;
            slot->title[sizeof(slot->title)-1] = 0;
            app_post(ctx, slot->app, 0x20000u + slot->key, slot->tab, slot->title,
                     missed ? (ctx->lang_en ? "Missed reminder" : "错过的提醒") : NULL, missed);
            ctx->bg->save_pending = true;
        }
    }
    if (s->charging) {
        if (n->power_level) {
            remove_key(n, MP_APP_NONE, MP_SYSTEM_POWER_KEY);
            drop_alerts(ctx, MP_APP_NONE);
            if (ctx->owner) ctx->owner->dirty = true;
        }
        n->power_level = n->candidate = 0;
        return;
    }
    uint8_t level = !s->battery_valid || s->battery_pct > 20 ? 0 : s->battery_pct <= 10 ? 2 : 1;
    if (n->candidate != level) {
        n->candidate = level;
        n->stable_since = ctx->now_ms;
    }
    if (level <= n->power_level || ctx->now_ms - n->stable_since < 3000u) return;
    n->power_level = level;
    const char *title = ctx->lang_en ? "Low battery" : "电量不足";
    if (level == 2) {
        mp_bg_push_alert(ctx->bg, ctx->store, s, MP_ALERT_BATTERY, 0, title,
                         ctx->lang_en ? "10% or less. Connect power." : "剩余电量不高于 10%，请接入电源",
                         flags, pause);
    } else {
        record(n, s, MP_APP_NONE, MP_SYSTEM_POWER_KEY, 0, title,
               ctx->lang_en ? "20% or less" : "剩余电量不高于 20%", true, true);
    }
}
