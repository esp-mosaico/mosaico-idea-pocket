// SPDX-License-Identifier: Apache-2.0
#include "mp_shell.h"
#include "mp_theme.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned saves, haptics, confirms, cancels;
static void save(mp_ctx_t *ctx) { (void)ctx; ++saves; }
static void haptic(mp_ctx_t *ctx, mp_haptic_t type) { (void)ctx; (void)type; ++haptics; }
static void tap(mp_shell_t *sh, int x, int y)
{
    mp_shell_pointer(sh, true, x, y, 100);
    mp_shell_pointer(sh, false, x, y, 114);
}

static void dialog_result(mp_ctx_t *ctx, void *state, uint16_t token, bool confirmed)
{
    assert(state == ctx->owner->app_arena && token == 52);
    assert(!ctx->owner->notices.dialog);
    if (confirmed) ++confirms;
    else ++cancels;
}

static void verify_dialog(mp_shell_t *sh)
{
    mp_shell_open_app(sh, MP_APP_CLOCK, 0);
    const mp_app_desc_t *clock = sh->active_desc;
    mp_app_desc_t sample = *clock;
    sample.on_dialog = dialog_result;
    sh->active_desc = &sample;
    assert(mp_dialog_confirm(&sh->ctx, 52, "Delete?", "Cannot undo", true));
    assert(!mp_dialog_confirm(&sh->ctx, 51, "Replace?", NULL, false));
    tap(sh, 26, 38);
    assert(!confirms && !cancels && sh->notices.dialog && sh->active_app == MP_APP_CLOCK);
    tap(sh, 100, 310);
    assert(!confirms && cancels == 1);
    assert(mp_dialog_confirm(&sh->ctx, 52, "Delete?", NULL, true));
    tap(sh, 320, 310);
    assert(confirms == 1 && cancels == 1);
    assert(mp_dialog_confirm(&sh->ctx, 52, "Delete?", NULL, true));
    assert(mp_notifications_back(sh) && confirms == 1 && cancels == 2);
    sh->active_desc = clock;
    mp_shell_go_home(sh);
}

static void verify_quiet_hours(mp_shell_t *sh)
{
    mp_notifications_t *n = &sh->bg.notifications;
    sh->store->dnd_enabled = 1;
    sh->store->dnd_start_hr = 23;
    sh->store->dnd_end_hr = 8;
    sh->sensors.hour = 1;
    assert(mp_notify_post(&sh->ctx, MP_APP_CALENDAR, 1, 0, "Event", NULL));
    assert(n->count == 1 && !n->banner);
    sh->sensors.hour = 8;
    assert(mp_notify_post(&sh->ctx, MP_APP_CALENDAR, 1, 0, "Updated event", NULL));
    assert(n->count == 1 && n->banner);
    assert(mp_notify_set_mode(&sh->ctx, MP_APP_CALENDAR, MP_NOTIFY_QUIET));
    assert(n->count == 1 && !n->banner);
    sh->store->dnd_enabled = 0;
    mp_notify_clear(n);
    mp_scroll_t scroll = {.sampled_ms = UINT32_MAX - 10};
    int16_t pos = 0;
    mp_ui_scroll_drag(&scroll, 40, 10);
    assert(mp_ui_scroll_coast(&scroll, &pos, 100, 40) && pos > 0);
    assert(mp_ui_scroll_coast(&scroll, &pos, 100, 140) && pos == 100 && !scroll.speed);
}

/* Overlay transitions must consume a contact until its release. */
static void verify_overlay_transitions(mp_shell_t *sh)
{
    mp_notifications_t *n = &sh->bg.notifications;
    mp_shell_go_home(sh);
    sh->sensors.battery_valid = true;
    sh->sensors.battery_pct = 9;
    sh->sensors.charging = false;
    mp_shell_tick(sh, 24000, 10);
    mp_shell_tick(sh, 27100, 10);
    assert(sh->bg.has_active_alert && sh->bg.active_alert.kind == MP_ALERT_BATTERY);
    mp_shell_pointer(sh, true, 240, 338, 27110);
    sh->sensors.charging = true;
    mp_shell_tick(sh, 27120, 20);
    mp_shell_pointer(sh, false, 240, 338, 27130);
    bool stayed_home = sh->view == MP_SHELL_HOME && !sh->bg.has_active_alert;
    mp_shell_go_home(sh);
    assert(mp_notify_post(&sh->ctx, MP_APP_MORSE, 7, 0, "Test", NULL));
    mp_shell_set_cc(sh, true);
    tap(sh, 332, 30);
    tap(sh, 406, 34);
    assert(sh->notices.clear);
    mp_shell_pointer(sh, true, 320, 320, 28000);
    mp_shell_pointer(sh, true, 92, 300, 28020);
    mp_shell_pointer(sh, false, 320, 320, 28040);
    bool drag_cancelled = sh->notices.clear && n->count == 1;
    mp_shell_set_cc(sh, false);
    mp_notify_clear(n);

    /* Delay across the start of quiet hours. History remains, alarms still ring. */
    sh->store->dnd_enabled = 1;
    sh->store->dnd_start_hr = 23;
    sh->store->dnd_end_hr = 8;
    sh->sensors.hour = 22;
    bool pause = false;
    assert(mp_notify_post(&sh->ctx, MP_APP_MORSE, 8, 0, "Queued", NULL));
    mp_bg_push_alert(&sh->bg, sh->store, &sh->sensors, MP_ALERT_ECHO, 0, "Echo", NULL,
                     MP_APP_FLAG_DEFER_ALERT, &pause);
    mp_bg_push_alert(&sh->bg, sh->store, &sh->sensors, MP_ALERT_ALARM, 1, "Alarm", NULL,
                     MP_APP_FLAG_DEFER_ALERT, &pause);
    assert(sh->bg.pending_count == 2 && n->banner);
    sh->sensors.hour = 23;
    mp_shell_tick(sh, 29000, 10);
    bool quiet = !n->banner && !sh->bg.pending_count && sh->bg.has_active_alert &&
                 sh->bg.active_alert.kind == MP_ALERT_ALARM && n->count == 3;
    assert(stayed_home);
    assert(drag_cancelled);
    assert(quiet);
    mp_bg_dismiss_alert(&sh->bg);
    mp_notify_clear(n);
    sh->store->dnd_enabled = 0;
}

static void verify_last_page(mp_shell_t *sh)
{
    mp_store_t saved = *sh->store;
    memset(sh->store->extra_desktop, MP_APP_NONE, sizeof(sh->store->extra_desktop));
    assert(mp_layout_move(sh->store, 0, MP_APP_LIMIT - 1));
    mp_shell_open_desktop(sh, MP_PAGE_CAP - 1);
    mp_editor_begin(sh, 240, 240);
    assert(sh->editing && sh->edit_page == MP_PAGE_CAP - 1);
    tap(sh, 70, 45);
    tap(sh, 404, 45);
    assert(!sh->editing && sh->desktop_page < mp_layout_pages(sh->store));
    *sh->store = saved;
    mp_shell_go_home(sh);
}

static void verify_storage(void)
{
    mp_store_t old, fresh;
    mp_store_defaults(&old);
    old.flower_album = 123;
    old.fish_meals[9] = 41;
    old.alarms[1].hour = 14;
    old.version = 3;
    old.size = 1220;
    old.removed_from[old.home_quick[0]] = 36;
    old.home_quick[0] = MP_APP_NONE;
    assert(!mp_store_import_v3(&fresh, &old, 1219));
    assert(mp_store_import_v3(&fresh, &old, 1220));
    assert(fresh.flower_album == 123 && fresh.fish_meals[9] == 41 && fresh.alarms[1].hour == 14);
    assert(mp_layout_hidden(&fresh, MP_APP_XIAOZHI));
    assert(mp_layout_restore(&fresh, MP_APP_XIAOZHI));
    assert(fresh.home_quick[0] == MP_APP_XIAOZHI);
    assert(mp_layout_move(&fresh, 0, 47) && mp_layout_pages(&fresh) == 8);
    assert(mp_layout_at(&fresh, 47) == MP_APP_CLOCK);
    assert(mp_layout_remove(&fresh, MP_APP_CLOCK) && mp_layout_restore(&fresh, MP_APP_CLOCK));
    assert(mp_layout_move(&fresh, 47, 0) && fresh.fish_meals[9] == 41);
    for (unsigned i = 0; i < MP_APP_LIMIT; ++i) {
        const mp_app_desc_t *d = mp_app_get(i);
        if (!d) continue;
        assert(d->id == i && mp_layout_find(&fresh, i) >= 0);
        assert(d->state_size <= MP_APP_STATE_ARENA_BYTES && d->on_render);
        mp_app_id_t resolved;
        assert(mp_app_resolve_alias(d->slug, &resolved, NULL) && resolved == i);
        assert(mp_app_resolve_alias(d->name_zh, &resolved, NULL) && resolved == i);
        assert(mp_app_resolve_alias(d->name_en, &resolved, NULL) && resolved == i);
    }
}

static void verify_center(mp_shell_t *sh)
{
    mp_notifications_t *n = &sh->bg.notifications;
    mp_ctx_t *ctx = &sh->ctx;
    uint32_t data = 57, got = 0;
    assert(mp_app_save(ctx, MP_APP_CLOCK, &data, sizeof(data)));
    assert(mp_app_read(ctx, MP_APP_CLOCK, &got, sizeof(got)) && data == got);
    assert(!mp_app_save(ctx, MP_APP_CLOCK, &data, MP_APP_DATA_BYTES + 1));
    assert(!mp_notify_post(ctx, MP_APP_NONE, 0, 0, "test", NULL));
    assert(mp_notify_post(ctx, MP_APP_CLOCK, 1, 2, "timer", NULL));
    assert(mp_notify_post(ctx, MP_APP_CLOCK, 1, 2, "timer 2", "updated"));
    assert(n->count == 1 && !strcmp(n->entries[0].detail, "updated"));
    assert(mp_notify_remove(ctx, MP_APP_CLOCK, 1));
    assert(n->count == 0 && !n->banner);
    for (int i = 0; i < 25; ++i)
        assert(mp_notify_post(ctx, MP_APP_CLOCK, i, 2, "test", NULL));
    assert(mp_notify_unread(n) == 20 && n->entries[19].key == 5);
    assert(mp_layout_remove(sh->store, MP_APP_CLOCK));
    mp_shell_open_desktop(sh, 1);
    mp_shell_open_app(sh, MP_APP_REMOTE, 0);
    mp_shell_set_cc(sh, true);
    tap(sh, 332, 30);
    assert(sh->notices.open && sh->cc_open && !n->banner);
    mp_shell_pointer(sh, true, 250, 100, 310);
    mp_shell_pointer(sh, false, 135, 100, 380);
    assert(n->count == 19);
    tap(sh, 170, 138);
    assert(sh->active_app == MP_APP_CLOCK && sh->ctx.initial_tab == 2);
    assert(!sh->cc_open && !sh->notices.open && mp_layout_hidden(sh->store, MP_APP_CLOCK));
    assert(mp_notify_unread(n) == 18);
    mp_shell_go_back(sh);
    assert(sh->active_app == MP_APP_REMOTE);
    mp_shell_go_back(sh);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 1);
    mp_shell_set_cc(sh, true);
    tap(sh, 332, 30);
    tap(sh, 406, 34);
    assert(sh->notices.clear);
    tap(sh, 110, 322);
    assert(n->count == 19);
    tap(sh, 406, 34);
    tap(sh, 353, 322);
    assert(!n->count && !sh->notices.clear);
    tap(sh, 54, 34);
    assert(!sh->notices.open && sh->cc_open);
    mp_shell_set_cc(sh, false);
    assert(mp_layout_restore(sh->store, MP_APP_CLOCK));
    mp_shell_go_home(sh);
    mp_shell_open_settings(sh, MP_SET_PAGE_NOTIFICATIONS);
    tap(sh, 240, 132);
    assert(sh->store->notify_mode[0] == MP_NOTIFY_QUIET);
    mp_shell_close_settings(sh);
    assert(mp_notify_set_mode(ctx, MP_APP_FOCUS, MP_NOTIFY_QUIET));
    bool pause = false;
    mp_bg_push_alert(&sh->bg, sh->store, ctx->sensors, MP_ALERT_POMO, 1, "ready", NULL, 0, &pause);
    assert(n->count == 1 && !n->banner && !sh->bg.has_active_alert);
    assert(mp_notify_set_mode(ctx, MP_APP_FOCUS, MP_NOTIFY_OFF));
    assert(!mp_notify_post(ctx, MP_APP_FOCUS, 0, 0, "skip", NULL) && !n->count);
    assert(mp_notify_set_mode(ctx, MP_APP_CLOCK, MP_NOTIFY_OFF));
    mp_bg_push_alert(&sh->bg, sh->store, ctx->sensors, MP_ALERT_ALARM, 0, "Alarm", "Stop", 0, &pause);
    assert(sh->bg.has_active_alert && n->count == 1);
    mp_bg_dismiss_alert(&sh->bg);
    mp_notify_delivered(ctx, 0, "timer done");
    mp_notify_delivered(ctx, 1, "voice done");
    assert(n->count == 3 && !sh->bg.has_active_alert && !n->banner);
    mp_notify_clear(n);
}

static void verify_timer_text(mp_shell_t *sh)
{
    mp_notifications_t *n = &sh->bg.notifications;
    bool pause = false;
    for (int en = 0; en <= 1; ++en) {
        sh->store->lang_en = en;
        mp_bg_timer_start(&sh->bg, 1);
        mp_bg_tick(&sh->bg, sh->store, &sh->sensors, 1000, 0, &pause);
        assert(sh->bg.has_active_alert && n->count == 1);
        assert(!strcmp(n->entries[0].title, en ? "Timer finished" : "倒计时结束"));
        assert(!strcmp(n->entries[0].title, sh->bg.active_alert.title));
        mp_bg_dismiss_alert(&sh->bg);
        mp_notify_clear(n);
    }
    /* Runtime reminders may contain user-provided text in either language. */
    mp_notify_delivered(&sh->ctx, 0, "取快递");
    assert(n->count == 1 && !strcmp(n->entries[0].title, "取快递"));
    sh->store->lang_en = 0;
    mp_notify_clear(n);
}

static void verify_battery(mp_shell_t *sh)
{
    mp_notifications_t *n = &sh->bg.notifications;
    sh->sensors.battery_pct = 0;
    mp_shell_tick(sh, 5000, 10);
    assert(!n->count);
    sh->sensors.battery_valid = true;
    sh->sensors.battery_pct = 20;
    mp_shell_tick(sh, 6000, 10);
    mp_shell_tick(sh, 9100, 10);
    assert(n->count == 1 && n->banner && !sh->bg.has_active_alert);
    sh->sensors.battery_pct = 10;
    mp_shell_tick(sh, 9200, 10);
    mp_shell_tick(sh, 12300, 10);
    assert(n->count == 1 && !n->banner && sh->bg.active_alert.kind == MP_ALERT_BATTERY);
    tap(sh, 100, 58);
    assert(sh->bg.has_active_alert);
    tap(sh, 240, 324);
    assert(!sh->bg.has_active_alert);
    unsigned seen = haptics;
    mp_shell_tick(sh, 16000, 10);
    assert(!sh->bg.has_active_alert && haptics == seen);
    sh->sensors.charging = true;
    mp_shell_tick(sh, 16100, 10);
    assert(!n->count && !n->power_level);
    sh->sensors.charging = false;
    bool pause = false;
    sh->ctx.now_ms = 17000;
    mp_notify_tick(&sh->ctx, MP_APP_FLAG_DEFER_ALERT, &pause);
    sh->ctx.now_ms = 20100;
    mp_notify_tick(&sh->ctx, MP_APP_FLAG_DEFER_ALERT, &pause);
    assert(sh->bg.pending_count == 1 && n->count == 1);
    sh->sensors.charging = true;
    mp_notify_tick(&sh->ctx, 0, &pause);
    assert(!sh->bg.pending_count && !n->count);
}

int main(void)
{
    verify_storage();
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    sh->ctx.request_save = save;
    sh->ctx.haptic = haptic;
    verify_dialog(sh);
    verify_quiet_hours(sh);
    verify_center(sh);
    verify_timer_text(sh);
    verify_battery(sh);
    verify_last_page(sh);
    verify_overlay_transitions(sh);
    sh->sensors.epoch_s = 1800000000;
    sh->sensors.time_synced = true;
    assert(mp_reminder_after(&sh->ctx, MP_APP_MORSE, 1, 0, 60, "owner"));
    assert(mp_reminder_after(&sh->ctx, MP_APP_MORSE, 1, 0, 90, "updated"));
    assert(mp_reminder_at(&sh->ctx, MP_APP_MORSE, 2, 0, 1800000060, "cancel"));
    assert(mp_reminder_cancel(&sh->ctx, MP_APP_MORSE, 2));
    assert(saves && mp_notify_post(&sh->ctx, MP_APP_MORSE, 0, 0, "test", NULL));
    mp_shell_deinit(sh);
    assert(mp_shell_init(sh, &st, NULL));
    mp_notifications_t *n = &sh->bg.notifications;
    assert(!n->count && st.notify_mode[MP_APP_FOCUS] == MP_NOTIFY_OFF);
    sh->sensors.epoch_s = 1800000090;
    mp_shell_tick(sh, 10, 10);
    assert(!n->count);
    sh->sensors.time_synced = true;
    mp_shell_tick(sh, 20, 10);
    mp_shell_tick(sh, 30, 10);
    assert(n->count == 1 && !strcmp(n->entries[0].title, "updated"));
    mp_shell_deinit(sh);
    free(sh);
    puts("PASS: schema, notifications, power, permissions, reminder recovery");
}
