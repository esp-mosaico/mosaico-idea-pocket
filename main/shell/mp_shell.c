// SPDX-License-Identifier: Apache-2.0
/**
 * Watch-grade mosaico-ui shell controller:
 *  - Routes touch (tap, double-tap, long-press, edge back, top CC, bottom exit,
 *    page horizontal slide)
 *  - Routes real physical buttons (AI lock key & BOOT action key)
 *  - Runs the 64 KiB PSRAM app arena, elapsed-time services and 25 Hz DSP
 *  - Enforces "提醒不坑局" alert deferral & auto-pause for games
 */
#include "mp_shell.h"
#include "mp_components.h"
#include "mp_settings_shared.h"
#include "mp_mcp_tools.h"
#include "mp_camera_vision.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_icons.h"
#include "mp_photo_save.h"
#include "mp_theme.h"
#include "mp_tz.h"
#include "mp_ui.h"

#ifdef ESP_PLATFORM
#include "esp_random.h"
#else
#include <time.h>
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void shell_cb_toast(mp_ctx_t *ctx, const char *msg)
{
    mp_shell_t *sh = (mp_shell_t *)((char *)ctx - offsetof(mp_shell_t, ctx));
    mp_shell_toast(sh, msg);
}

static void open_app(mp_shell_t *sh, mp_app_id_t id, uint8_t tab, bool resume, bool linked);

static void shell_cb_open_app(mp_ctx_t *ctx, mp_app_id_t id, uint8_t tab)
{
    mp_shell_t *sh = (mp_shell_t *)((char *)ctx - offsetof(mp_shell_t, ctx));
    open_app(sh, id, tab, false, true);
}

static void shell_cb_go_home(mp_ctx_t *ctx)
{
    mp_shell_t *sh = (mp_shell_t *)((char *)ctx - offsetof(mp_shell_t, ctx));
    mp_shell_go_back(sh);
}

static void shell_cb_force_home(mp_ctx_t *ctx)
{
    mp_shell_t *sh = (mp_shell_t *)((char *)ctx - offsetof(mp_shell_t, ctx));
    mp_shell_go_home(sh);
}

static void shell_stop_continuous_hw(mp_shell_t *sh)
{
    if (!sh) return;
    if (sh->ctx.haptic_pwm) sh->ctx.haptic_pwm(&sh->ctx, 0);
    mp_audio_set_morse_key(&sh->audio, false);
}

static void shell_cb_pause_app(mp_ctx_t *ctx)
{
    mp_shell_t *sh = (mp_shell_t *)((char *)ctx - offsetof(mp_shell_t, ctx));
    if (sh->view == MP_SHELL_APP) {
        sh->app_paused = true;
        shell_stop_continuous_hw(sh);
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        sh->dirty = true;
    }
}

static bool shell_cb_dispatch_app_mcp(mp_ctx_t *ctx, const char *action, int32_t p1, const char *p2)
{
    mp_shell_t *sh = (mp_shell_t *)((char *)ctx - offsetof(mp_shell_t, ctx));
    if (sh->view == MP_SHELL_APP && sh->active_desc && sh->active_desc->on_mcp_cmd) {
        char tmp[64];
        bool ok = sh->active_desc->on_mcp_cmd(&sh->ctx, sh->app_arena, action, p1, p2, tmp, sizeof(tmp));
        sh->dirty = true;
        return ok;
    }
    return false;
}

void mp_shell_finish_recording(mp_shell_t *sh)
{
    if (sh->active_app == MP_APP_ECHO && sh->active_desc && sh->active_desc->on_back &&
        mp_audio_is_echo_recording(&sh->audio))
        (void)sh->active_desc->on_back(&sh->ctx, sh->app_arena);
}

uint32_t mp_shell_double_window(const mp_shell_t *sh)
{
    bool launcher = (sh->view == MP_SHELL_HOME || sh->view == MP_SHELL_DESKTOP) &&
        !sh->editing && !sh->cc_open && !sh->settings_open && !sh->switcher_open &&
        !sh->voice_overlay_open && !sh->bg.has_active_alert &&
        !sh->notices.dialog && !sh->notices.open && !sh->notices.clear;
    return launcher ? MP_KEY_DBL_WINDOW_MS : 0;
}

void mp_shell_feedback(mp_ctx_t *ctx)
{
    if (!ctx || !ctx->haptic || !ctx->store || !ctx->store->haptics_on) return;
    mp_shell_t *sh = ctx->owner;
    if (sh) {
        if (sh->feedback_count && sh->feedback_now_ms - sh->feedback_ms < 35u) return;
        sh->feedback_ms = sh->feedback_now_ms;
        sh->feedback_count++;
    }
    ctx->haptic(ctx, MP_HAPTIC_TICK);
}

void mp_shell_detent(mp_ctx_t *ctx, int previous, int next, int step, int min, int max)
{
    if (!ctx || !ctx->owner || next == previous) return;
    mp_shell_t *sh = ctx->owner;
    int travel = sh->feedback_travel + next - previous;
    bool edge = next == min || next == max;
    if (edge || abs(travel) >= step) {
        travel = edge ? 0 : travel % step;
        mp_shell_feedback(ctx);
    }
    sh->feedback_travel = (int16_t)travel;
}

void mp_shell_cancel_touch(mp_shell_t *sh)
{
    if ((sh->touch.down || sh->touch.pinching) && sh->active_desc &&
        (sh->active_desc->flags & MP_APP_FLAG_PINCH) && sh->active_desc->on_input) {
        mp_input_evt_t ev = {.type = MP_INP_CANCEL, .now_ms = sh->ctx.now_ms};
        sh->active_desc->on_input(&sh->ctx, sh->app_arena, &ev);
    }
    sh->ignore_contact |= sh->touch.down || sh->notices.down;
    sh->notices.down = false;
    sh->notices.motion = sh->settings_ui.motion = (mp_scroll_t){0};
    sh->settings_ui.reset_hold_ms = 0;
    sh->settings_ui.reveal = false;
    sh->feedback_travel = 0;
    memset(&sh->touch, 0, sizeof(sh->touch));
    sh->cc_drag_bar = 0;
    sh->pressed_slot = -1;
    sh->home_watch_pressed = sh->edit_drag = false;
    sh->settings_ui.reset_holding = sh->settings_ui.pointer_down = false;
    sh->settings_ui.drag_slider = 0;
    sh->card_dx = sh->card_dy = 0;
    sh->page_anim_offset = 0;
    sh->home_bar_alpha = 0;
    sh->dirty = true;
}

bool mp_shell_init(mp_shell_t *sh, mp_store_t *store, uint8_t *arena_64k)
{
    if (!sh || !store) return false;
    memset(sh, 0, sizeof(*sh));
    sh->store = store;
#ifdef ESP_PLATFORM
    sh->home_regulator = (esp_random() & 1u) != 0;
#else
    struct timespec ts = {0};
    timespec_get(&ts, TIME_UTC);
    sh->home_regulator = ((ts.tv_nsec >> 10) & 1) != 0;
#endif
    sh->view = MP_SHELL_HOME;
    sh->active_app = MP_APP_NONE;
    sh->pressed_slot = -1;
    sh->cc_slide_y = -480.0f;

    if (arena_64k) {
        sh->app_arena = arena_64k;
        sh->arena_owned = false;
    } else {
        sh->app_arena = (uint8_t *)calloc(1, MP_APP_STATE_ARENA_BYTES);
        if (!sh->app_arena) return false;
        sh->arena_owned = true;
    }

    mp_bg_init(&sh->bg);
    mp_dsp_init(&sh->dsp, store->octave_a4_hz);
    mp_audio_init(&sh->audio);

    /* Sensible default sensor snapshot until hardware/sim updates it */
    sh->sensors.year = 2026;
    sh->sensors.month = 10;
    sh->sensors.day = 18;
    sh->sensors.weekday = 0;
    sh->sensors.hour = 10;
    sh->sensors.minute = 9;
    sh->sensors.second = 36;
#ifndef ESP_PLATFORM
    sh->sensors.battery_pct = 86;
    sh->sensors.battery_mv = 4080;
    sh->sensors.battery_temp_c10 = 295;
#endif
    sh->sensors.raw_az_g = 1.0f;
    sh->sensors.az_g = 1.0f;
    sh->sensors.imu_valid = true;
    sh->sensors.screen_rot = store->auto_rotate_on ? 0u : (store->screen_rot_lock & 3u);
    sh->rot_cand = sh->sensors.screen_rot;

    sh->ctx.owner = sh;
    mp_mcp_context_changed();
    sh->ctx.store = sh->store;
    sh->ctx.bg = &sh->bg;
    sh->ctx.dsp = &sh->dsp;
    sh->ctx.audio = &sh->audio;
    sh->ctx.sensors = &sh->sensors;
    sh->ctx.lang_en = store->lang_en != 0;
    sh->ctx.toast = shell_cb_toast;
    sh->ctx.open_app = shell_cb_open_app;
    sh->ctx.go_home = shell_cb_go_home;
    sh->ctx.force_home = shell_cb_force_home;
    sh->lock_active = mp_privacy_lock_on_boot(store);
    sh->lock_pressed = -1;
    sh->ctx.pause_app = shell_cb_pause_app;
    sh->ctx.dispatch_app_mcp = shell_cb_dispatch_app_mcp;
    mp_services_start(&sh->ctx);
    sh->dirty = true;
    return true;
}

void mp_shell_deinit(mp_shell_t *sh)
{
    if (sh && sh->settings_open) mp_shell_close_settings(sh);
    if (!sh) return;
    if (sh->active_desc && sh->active_desc->on_exit) {
        sh->active_desc->on_exit(&sh->ctx, sh->app_arena);
    }
    sh->active_desc = NULL;
    sh->active_app = MP_APP_NONE;
    mp_mcp_context_changed();
    while (sh->recent_count) mp_session_forget(sh, sh->recent_apps[0]);
    mp_services_stop(&sh->ctx);
    mp_settings_deinit();
    mp_audio_deinit(&sh->audio);
    if (sh->arena_owned && sh->app_arena) {
        free(sh->app_arena);
        sh->app_arena = NULL;
    }
}

void mp_shell_set_platform_hooks(
    mp_shell_t *sh,
    void (*haptic)(mp_ctx_t *, mp_haptic_t),
    void (*haptic_pwm)(mp_ctx_t *, uint8_t),
    void (*set_brightness)(mp_ctx_t *, uint8_t),
    void (*set_volume)(mp_ctx_t *, uint8_t),
    void (*set_muted)(mp_ctx_t *, bool),
    void (*set_interact_leds)(mp_ctx_t *, const uint32_t[6]),
    void (*send_ir_nec)(mp_ctx_t *, uint16_t, uint16_t),
    void (*open_wifi_setup)(mp_ctx_t *),
    bool (*trigger_xiaozhi)(mp_ctx_t *, const char *),
    void (*request_save)(mp_ctx_t *))
{
    if (!sh) return;
    sh->ctx.haptic = haptic;
    sh->ctx.haptic_pwm = haptic_pwm;
    sh->ctx.set_brightness = set_brightness;
    sh->ctx.set_volume = set_volume;
    sh->ctx.set_muted = set_muted;
    sh->ctx.set_interact_leds = set_interact_leds;
    sh->ctx.send_ir_nec = send_ir_nec;
    sh->ctx.open_wifi_setup = open_wifi_setup;
    sh->ctx.trigger_xiaozhi = trigger_xiaozhi;
    sh->ctx.request_save = request_save;
}

void mp_shell_set_camera_hooks(
    mp_shell_t *sh,
    bool (*grab_frame)(mp_ctx_t *, const uint16_t **, int *, int *, uint32_t *),
    bool (*save_photo)(mp_ctx_t *, const uint16_t *, int, int, bool, char *, size_t),
    void (*set_flash)(mp_ctx_t *, bool))
{
    if (!sh) return;
    sh->ctx.camera_grab_frame = grab_frame;
    sh->ctx.camera_save_photo = save_photo;
    sh->ctx.camera_set_flash = set_flash;
}

void mp_shell_set_system_hooks(
    mp_shell_t *sh,
    void (*set_haptics)(mp_ctx_t *, bool),
    void (*set_ui_sounds)(mp_ctx_t *, bool),
    void (*set_idle_sleep)(mp_ctx_t *, uint8_t),
    void (*open_system_panel)(mp_ctx_t *),
    void (*wifi_scan_start)(mp_ctx_t *),
    size_t (*wifi_scan_copy)(mp_ctx_t *, char[][33], int8_t *, bool *, size_t))
{
    if (!sh) return;
    sh->ctx.set_haptics = set_haptics;
    sh->ctx.set_ui_sounds = set_ui_sounds;
    sh->ctx.set_idle_sleep = set_idle_sleep;
    sh->ctx.open_system_panel = open_system_panel;
    sh->ctx.wifi_scan_start = wifi_scan_start;
    sh->ctx.wifi_scan_copy = wifi_scan_copy;
}

void mp_shell_set_extended_hooks(
    mp_shell_t *sh,
    void (*open_voice_activation)(mp_ctx_t *),
    void (*set_language)(mp_ctx_t *, bool),
    void (*factory_reset)(mp_ctx_t *))
{
    if (!sh) return;
    sh->ctx.open_voice_activation = open_voice_activation;
    sh->ctx.set_language = set_language;
    sh->ctx.factory_reset = factory_reset;
}

static void exit_active_app(mp_shell_t *sh)
{
    sh->motion = 0;
    sh->editing = false;
    if (sh->touch.down || sh->touch.pinching || sh->notices.down) mp_shell_cancel_touch(sh);
    sh->touch.has_last_tap = false;
    mp_session_suspend(sh);
    if (sh->active_desc) {
        if (sh->active_desc->on_exit) {
            sh->active_desc->on_exit(&sh->ctx, sh->app_arena);
        }
        /* Always silence continuous haptics / Morse / Bowl rub on app exit */
        if (sh->ctx.haptic_pwm) sh->ctx.haptic_pwm(&sh->ctx, 0);
        mp_audio_set_morse_key(&sh->audio, false);
        mp_audio_set_bowl_rub(&sh->audio, 0.0f);
    }
    sh->active_desc = NULL;
    sh->active_app = MP_APP_NONE;
    sh->app_paused = false;
    sh->last_fb_clean = false;

    /* Flush any alert deferred by Copycat or other rhythm tracks */
    bool pause_req = false;
    mp_notify_filter_pending(&sh->bg, sh->store, &sh->sensors);
    mp_bg_flush_deferred(&sh->bg, 0, &pause_req);
}

static void remember_origin(mp_shell_t *sh, mp_app_id_t id, bool linked)
{
    /* Only a launcher can replace the launcher origin. Recents, internal
     * links and restarts must not infer a page from the destination icon. */
    if (sh->view != MP_SHELL_APP || !sh->active_desc) {
        sh->launched_from_home = sh->view != MP_SHELL_DESKTOP;
        sh->parent_count = 0;
    } else if (id != sh->active_app && !linked) {
        sh->parent_count = 0;
    } else if (id != sh->active_app) {
        /* Camera and Vault link both ways. Revisit an ancestor by popping,
         * never by putting another copy of it on the return path. */
        for (unsigned i = 0; i < sh->parent_count; ++i) {
            if (sh->parents[i] == id) {
                sh->parent_count = i;
                return;
            }
        }
        if (sh->parent_count == MP_RECENTS_MAX - 1) {
            --sh->parent_count;
            memmove(sh->parents, sh->parents + 1, sh->parent_count * sizeof(*sh->parents));
        }
        sh->parents[sh->parent_count++] = sh->active_app;
    }
}

static void open_app(mp_shell_t *sh, mp_app_id_t id, uint8_t tab, bool resume, bool linked)
{
    if (!sh) return;
    /* Unify ALL Settings entry points (Home dock, Desktop, BOOT hold, CC, MCP)
     * onto the single non-destructive settings overlay so Settings can never
     * stack on itself or wipe the active app arena. */
    if (id == MP_APP_SETTINGS) {
        uint8_t page = (tab == 1u) ? (uint8_t)MP_SET_PAGE_HARDWARE
                     : (tab == 2u) ? (uint8_t)MP_SET_PAGE_ABOUT
                     : (tab == 3u) ? (uint8_t)MP_SET_PAGE_XIAOZHI
                     : (tab == 4u) ? (uint8_t)MP_SET_PAGE_WIFI
                     : (uint8_t)MP_SET_PAGE_ROOT;
        mp_shell_open_settings(sh, page);
        return;
    }
    const mp_app_desc_t *desc = mp_app_get(id);
    if (!desc) return;
    if (desc->state_size > MP_APP_STATE_ARENA_BYTES) return;

    remember_origin(sh, id, linked);
    exit_active_app(sh);
    if (resume && desc->session_tab) tab = sh->sessions[id].tab;
    memset(sh->app_arena, 0, MP_APP_STATE_ARENA_BYTES);
    sh->active_app = id;
    sh->active_desc = desc;
    sh->view = MP_SHELL_APP;
    sh->cc_open = false;
    sh->notices.open = sh->notices.clear = sh->notices.dialog = false;
    if (sh->settings_open) mp_shell_close_settings(sh);
    sh->switcher_open = false;
    sh->app_paused = false;
    sh->ctx.initial_tab = tab;
    sh->ctx.foreground_ms = 0;
    sh->ctx.lang_en = sh->store->lang_en != 0;

    if (desc->on_enter) desc->on_enter(&sh->ctx, sh->app_arena, tab);
    if (resume && sh->sessions[id].state && desc->restore_session) {
        desc->restore_session(sh->app_arena, sh->sessions[id].state);
        sh->app_paused = (desc->flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT) != 0;
    }
    mp_session_activate(sh, id);
    sh->dirty = true;
}

void mp_shell_open_app(mp_shell_t *sh, mp_app_id_t id, uint8_t tab)
{
    open_app(sh, id, tab, false, false);
}

void mp_shell_resume_app(mp_shell_t *sh, mp_app_id_t id)
{
    if (!sh || (unsigned)id >= MP_APP_LIMIT) return;
    if (id == sh->active_app && sh->active_desc && sh->active_desc->session_tab &&
        !sh->switcher_open && !sh->cc_open && !sh->settings_open) return;
    open_app(sh, id, sh->sessions[id].tab, true, false);
}

void mp_shell_go_home(mp_shell_t *sh)
{
    if (!sh) return;
    exit_active_app(sh);
    sh->view = MP_SHELL_HOME;
    sh->launched_from_home = false;
    sh->parent_count = 0;
    sh->cc_open = false;
    sh->notices.open = sh->notices.clear = sh->notices.dialog = false;
    if (sh->settings_open) mp_shell_close_settings(sh);
    sh->switcher_open = false;
    sh->voice_expanded = false;
    sh->page_anim_offset = 0.0f;
    sh->dirty = true;
}

void mp_shell_return_to_launcher(mp_shell_t *sh)
{
    if (!sh) return;
    if (sh->view == MP_SHELL_APP && !sh->launched_from_home)
        mp_shell_open_desktop(sh, sh->desktop_page);
    else
        mp_shell_go_home(sh);
}

void mp_shell_go_back(mp_shell_t *sh)
{
    if (!sh) return;
    if (!sh->bg.has_active_alert && mp_notifications_back(sh)) return;
    if (sh->settings_open) {
        if (!mp_settings_back(&sh->ctx, &sh->settings_ui)) {
            mp_shell_close_settings(sh);
        }
        sh->dirty = true;
        return;
    }
    if (sh->cc_open) {
        mp_shell_set_cc(sh, false);
        return;
    }
    if (sh->view == MP_SHELL_APP && sh->parent_count) {
        mp_app_id_t parent = sh->parents[sh->parent_count - 1];
        open_app(sh, parent, sh->sessions[parent].tab, true, true);
        return;
    }
    mp_shell_return_to_launcher(sh);
}

void mp_shell_open_desktop(mp_shell_t *sh, int page)
{
    if (!sh) return;
    exit_active_app(sh);
    sh->desktop_page = mp_clampi(page, 0, mp_layout_pages(sh->store) - 1);
    sh->view = MP_SHELL_DESKTOP;
    sh->parent_count = 0;
    sh->launched_from_home = false;
    if (sh->store->desktop_list_mode) mp_desktop_scroll(sh, 0);
    sh->cc_open = false;
    sh->notices.open = sh->notices.clear = sh->notices.dialog = false;
    if (sh->settings_open) mp_shell_close_settings(sh);
    sh->switcher_open = false;
    sh->page_anim_offset = 0.0f;
    sh->dirty = true;
}

void mp_shell_set_cc(mp_shell_t *sh, bool open)
{
    if (!sh) return;
    if (open != sh->cc_open) {
        if (sh->touch.down || sh->touch.pinching) mp_shell_cancel_touch(sh);
        mp_mcp_context_changed();
        sh->motion = 0;
    }
    if (sh->notices.down) mp_shell_cancel_touch(sh);
    sh->cc_open = open;
    sh->notices.open = sh->notices.clear = false;
    if (open) {
        mp_shell_finish_recording(sh);
        sh->cc_task = mp_task_next(&sh->bg, MP_TASK_NONE, 1);
        sh->editing = false;
        if (sh->settings_open) mp_shell_close_settings(sh);
        sh->switcher_open = false;
    }
    sh->cc_slide_y = open ? 0.0f : -480.0f;
    sh->cc_drag_bar = 0;
    sh->dirty = true;
}

void mp_shell_open_settings(mp_shell_t *sh, uint8_t page)
{
    if (!sh) return;
    if (sh->touch.down || sh->touch.pinching || sh->notices.down) mp_shell_cancel_touch(sh);
    sh->motion = 0;
    shell_stop_continuous_hw(sh);
    sh->cc_open = false;
    sh->notices.open = sh->notices.clear = sh->notices.dialog = false;
    sh->switcher_open = false;
    sh->voice_expanded = false;
    sh->editing = false;
    mp_shell_finish_recording(sh);
    if (sh->settings_open) mp_shell_close_settings(sh);
    sh->last_fb_clean = false;
    mp_settings_init_ui(&sh->settings_ui, page);
    if (page == MP_SET_PAGE_SHARED || page == MP_SET_PAGE_IDEAS)
        mp_shared_open(&sh->ctx, &sh->settings_ui, page);
    if (page == MP_SET_PAGE_WIFI) {
        sh->settings_ui.wifi_scanning = true;
        sh->settings_ui.wifi_scan_ms = 0u;
        sh->settings_ui.wifi_scan_gen = mp_hw_wifi_scan_generation();
        if (sh->ctx.wifi_scan_start) sh->ctx.wifi_scan_start(&sh->ctx);
    }
    sh->settings_open = true;
    mp_mcp_context_changed();
    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
    sh->dirty = true;
}

void mp_shell_close_settings(mp_shell_t *sh)
{
    if (!sh || !sh->settings_open) return;
    mp_mcp_context_changed();
    sh->settings_open = false;
    if (sh->settings_ui.waiting) mp_vibe_discard();
    memset(&sh->settings_ui, 0, sizeof(sh->settings_ui));
    sh->dirty = true;
}

void mp_shell_toast(mp_shell_t *sh, const char *msg)
{
    if (!sh || !msg || !msg[0]) return;
    snprintf(sh->toast_msg, sizeof(sh->toast_msg), "%s", msg);
    sh->toast_until_ms = sh->ctx.now_ms + MP_TOAST_MS;
    sh->dirty = true;
}

bool mp_shell_is_modal(const mp_shell_t *sh)
{
    /* Own all touch gestures & AI/BOOT keys on Home as well, preventing the
     * framework from stealing Home swipes or left/right edge HUD gestures.
     * Explicit handoffs to native Wi-Fi / Control Center temporarily release
     * product_modal in product_content_adapter.c. */
    return sh != NULL;
}

bool mp_shell_needs_mic(const mp_shell_t *sh)
{
    if (!sh) return false;
    if (mp_audio_is_echo_recording(&sh->audio)) return true;
    if (sh->voice_overlay_open && sh->sensors.voice_status == 4) return true;
    if (sh->cc_open || sh->switcher_open || sh->settings_open || sh->system_covered || sh->voice_expanded) return false;
    if (sh->view == MP_SHELL_APP && sh->active_desc) {
        return (sh->active_desc->flags & MP_APP_FLAG_NEEDS_MIC) != 0;
    }
    return false;
}

static bool accepts_app_input(const mp_shell_t *sh)
{
    return sh->view == MP_SHELL_APP && sh->active_desc &&
           !sh->cc_open && !sh->settings_open && !sh->switcher_open &&
           !sh->app_paused && !sh->notices.dialog && !sh->notices.open &&
           !sh->notices.clear && !sh->bg.has_active_alert && !sh->voice_expanded && !sh->system_covered;
}

/* A DOWN or UP handler can change screens before the recognizer emits TAP.
 * Do not deliver the remainder of the contact to the next screen. */
static bool dispatch_app_input(mp_shell_t *sh, const mp_input_evt_t *ev)
{
    const mp_app_desc_t *target = sh->active_desc;
    if (!accepts_app_input(sh) || !target->on_input) return false;
    target->on_input(&sh->ctx, sh->app_arena, ev);
    sh->dirty = true;
    return sh->active_desc == target && accepts_app_input(sh);
}

static void shell_wake_aod(mp_shell_t *sh)
{
    sh->view = sh->prev_view;
    if (mp_privacy_pin_on(sh->store)) {
        sh->lock_active = true;
        sh->lock_len = 0u;
        sh->lock_pressed = -1;
    }
    sh->dirty = true;
}

static int lock_key_at(int x, int y)
{
    for (int r = 0; r < 4; ++r) {
        int cy = 182 + r * 70;
        if (y < cy - 34 || y > cy + 34) continue;
        for (int c = 0; c < 3; ++c) {
            int cx = 126 + c * 114;
            int dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= 36 * 36) {
                if (r < 3) return r * 3 + c + 1;
                if (c == 0) return -2;
                if (c == 1) return 0;
                return -3;
            }
        }
    }
    return -1;
}

static void lock_render(const mp_shell_t *sh, mp_canvas_t *fb)
{
    bool en = sh->store && sh->store->lang_en != 0u;
    mp_canvas_clear(fb, MP_C_BG);

    /* Top machined time & subtle status */
    char hm[16];
    snprintf(hm, sizeof(hm), "%02u:%02u", (unsigned)sh->sensors.hour, (unsigned)sh->sensors.minute);
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 24, 18, 432, MP_ALIGN_CENTER, hm, MP_C_WHITE, 255);

    bool cooled = sh->lock_until_ms != 0u && (int32_t)(sh->lock_until_ms - sh->ctx.now_ms) > 0;
    char hint[48];
    uint16_t hint_col = MP_C_TEXT_SEC;
    if (cooled) {
        unsigned rem = ((uint32_t)(sh->lock_until_ms - sh->ctx.now_ms) + 999u) / 1000u;
        snprintf(hint, sizeof(hint), en ? "Try again in %us" : "请 %u 秒后重试", rem);
        hint_col = MP_C_WARN;
    } else if (sh->lock_fails > 0u && sh->lock_len == 0u) {
        snprintf(hint, sizeof(hint), "%s", en ? "Incorrect PIN" : "密码错误，请重试");
        hint_col = MP_C_DANGER_TEXT;
    } else {
        snprintf(hint, sizeof(hint), "%s", en ? "Enter Passcode" : "输入锁屏密码");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 74, 432, MP_ALIGN_CENTER, hint, hint_col, 255);

    /* 4 tactile PIN indicator pips with subtle glow */
    for (int i = 0; i < 4; ++i) {
        float dx = (float)(186 + i * 36);
        if (i < (int)sh->lock_len) {
            mp_gfx_fill_circle(fb, dx, 118.0f, 13.0f, MP_C_ORANGE, 55);
            mp_gfx_fill_circle(fb, dx, 118.0f, 8.0f, MP_C_ORANGE, 255);
        } else {
            uint16_t ring = (sh->lock_fails > 0u && sh->lock_len == 0u) ? MP_C_ERR : MP_C_GRAY4;
            mp_gfx_stroke_circle(fb, dx, 118.0f, 8.0f, 1.8f, ring, 220);
        }
    }

    /* Circular glass OLED keypad */
    int lh_lg = mp_font_line_height(MP_FONT_LG);
    int lh_sm = mp_font_line_height(MP_FONT_SM);
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 3; ++c) {
            int cx = 126 + c * 114;
            int cy = 182 + r * 70;
            int k = (r < 3) ? (r * 3 + c + 1) : (c == 0 ? -2 : (c == 1 ? 0 : -3));
            bool pr = (sh->lock_pressed == (int8_t)k);
            if (k >= 0) {
                if (pr) {
                    mp_gfx_fill_circle(fb, (float)cx, (float)cy, 33.0f, MP_C_ORANGE, 65);
                    mp_gfx_fill_circle(fb, (float)cx, (float)cy, 29.0f, MP_C_ORANGE, 255);
                } else {
                    mp_gfx_fill_circle(fb, (float)cx, (float)cy, 29.0f, mp_rgb565(0x16181Cu), 255);
                    mp_gfx_stroke_circle(fb, (float)cx, (float)cy, 29.0f, 1.2f, MP_C_GRAY5, 130);
                }
                char lbl[4];
                snprintf(lbl, sizeof(lbl), "%d", k);
                mp_font_draw_aligned(fb, MP_FONT_LG, cx - 28, cy - lh_lg / 2, 56,
                                     MP_ALIGN_CENTER, lbl, MP_C_WHITE, 255);
            } else if (k == -2) {
                uint16_t ink = (sh->lock_len > 0u) ? MP_C_TEXT : MP_C_TEXT_TER;
                if (pr) mp_gfx_fill_circle(fb, (float)cx, (float)cy, 28.0f, MP_C_GRAY5, 180);
                mp_font_draw_aligned(fb, MP_FONT_SM, cx - 32, cy - lh_sm / 2, 64,
                                     MP_ALIGN_CENTER, en ? "CLR" : "清空", ink, 255);
            } else {
                uint16_t ink = (sh->lock_len > 0u) ? MP_C_TEXT : MP_C_TEXT_TER;
                if (pr) mp_gfx_fill_circle(fb, (float)cx, (float)cy, 28.0f, MP_C_GRAY5, 180);
                /* Crisp vector backspace glyph */
                mp_gfx_line(fb, (float)(cx - 12), (float)cy, (float)(cx - 4), (float)(cy - 8), 2.2f, ink, 255);
                mp_gfx_line(fb, (float)(cx - 12), (float)cy, (float)(cx - 4), (float)(cy + 8), 2.2f, ink, 255);
                mp_gfx_line(fb, (float)(cx - 4), (float)(cy - 8), (float)(cx + 12), (float)(cy - 8), 2.2f, ink, 255);
                mp_gfx_line(fb, (float)(cx - 4), (float)(cy + 8), (float)(cx + 12), (float)(cy + 8), 2.2f, ink, 255);
                mp_gfx_line(fb, (float)(cx + 12), (float)(cy - 8), (float)(cx + 12), (float)(cy + 8), 2.2f, ink, 255);
                mp_gfx_line(fb, (float)(cx + 1), (float)(cy - 4), (float)(cx + 7), (float)(cy + 4), 2.0f, ink, 255);
                mp_gfx_line(fb, (float)(cx + 7), (float)(cy - 4), (float)(cx + 1), (float)(cy + 4), 2.0f, ink, 255);
            }
        }
    }
}

static void lock_pointer(mp_shell_t *sh, bool down, int x, int y, uint32_t now_ms)
{
    int k = lock_key_at(x, y);
    if (down) {
        sh->lock_pressed = (int8_t)k;
        sh->dirty = true;
        return;
    }
    int prev = sh->lock_pressed;
    sh->lock_pressed = -1;
    sh->dirty = true;
    if (prev == -1 || prev != k) return;
    if (sh->lock_until_ms != 0u && (int32_t)(sh->lock_until_ms - now_ms) > 0) return;
    if (k == -2) { sh->lock_len = 0u; return; }
    if (k == -3) { if (sh->lock_len > 0u) sh->lock_len--; return; }
    if (k >= 0 && k <= 9 && sh->lock_len < 4u) {
        sh->lock_buf[sh->lock_len++] = (char)('0' + k);
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        if (sh->lock_len == 4u) {
            if (mp_privacy_verify_pin(sh->store, sh->lock_buf)) {
                sh->lock_active = false;
                sh->lock_len = 0u;
                sh->lock_fails = 0u;
                sh->lock_until_ms = 0u;
                memset(sh->lock_buf, 0, sizeof(sh->lock_buf));
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_DOUBLE);
            } else {
                sh->lock_len = 0u;
                sh->lock_fails++;
                memset(sh->lock_buf, 0, sizeof(sh->lock_buf));
                if (sh->lock_fails >= 5u) {
                    uint32_t cd = (sh->lock_fails >= 7u) ? 300000u : (sh->lock_fails == 6u ? 60000u : 30000u);
                    sh->lock_until_ms = now_ms + cd;
                }
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_ALERT);
            }
        }
    }
}

void mp_shell_on_ai_click(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    if (!sh->bg.has_active_alert && mp_notifications_back(sh)) return;
    sh->last_activity_ms = now_ms;

    if (sh->view == MP_SHELL_AOD) {
        shell_wake_aod(sh);
        return;
    }
    if (sh->lock_active) {
        if (sh->store->aod_enabled) { sh->view = MP_SHELL_AOD; sh->dirty = true; }
        return;
    }
    if (sh->bg.has_active_alert) {
        mp_bg_dismiss_alert(&sh->bg);
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        sh->dirty = true;
        return;
    }
    if (sh->editing) {
        sh->editing = false;
        sh->dirty = true;
        return;
    }
    if (sh->voice_overlay_open) {
        mp_voice_end(sh);
        sh->dirty = true;
        return;
    }
    if (sh->switcher_open) {
        sh->switcher_open = false;
        sh->dirty = true;
        return;
    }
    if (sh->settings_open) {
        if (!mp_settings_back(&sh->ctx, &sh->settings_ui)) {
            mp_shell_close_settings(sh);
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        }
        sh->dirty = true;
        return;
    }
    if (sh->cc_open) {
        mp_shell_set_cc(sh, false);
        return;
    }
    if (sh->view == MP_SHELL_APP) {
        if (sh->app_paused) {
            sh->app_paused = false;
            sh->dirty = true;
            return;
        }
        if (sh->active_desc && sh->active_desc->on_back) {
            if (sh->active_desc->on_back(&sh->ctx, sh->app_arena)) {
                sh->dirty = true;
                return;
            }
        }
        /* Games pause first on AI click instead of abruptly losing progress */
        if (sh->active_desc && (sh->active_desc->flags & (MP_APP_FLAG_GAME_PAUSE_ON_ALERT | MP_APP_FLAG_DEFER_ALERT))) {
            sh->app_paused = true;
            shell_stop_continuous_hw(sh);
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            sh->dirty = true;
            return;
        }
        mp_shell_go_back(sh);
        return;
    }
    if (sh->view == MP_SHELL_DESKTOP) {
        mp_shell_go_home(sh);
        return;
    }
    /* At Home: enter AOD if enabled */
    if (sh->store->aod_enabled) {
        sh->prev_view = MP_SHELL_HOME;
        sh->view = MP_SHELL_AOD;
        sh->dirty = true;
    }
}

void mp_shell_on_ai_double_click(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    if (sh->bg.has_active_alert) return;
    if (sh->lock_active) return;
    if (sh->view == MP_SHELL_AOD && mp_privacy_pin_on(sh->store)) {
        shell_wake_aod(sh);
        return;
    }
    if (!sh->bg.has_active_alert && mp_notifications_back(sh)) return;
    sh->last_activity_ms = now_ms;
    if (sh->view == MP_SHELL_HOME && !sh->cc_open && !sh->settings_open && !sh->voice_overlay_open) {
        if (sh->switcher_open) sh->switcher_open = false;
        else mp_switcher_show(sh);
        sh->dirty = true;
        return;
    }
    mp_shell_go_home(sh);
}

void mp_shell_on_boot_edge(mp_shell_t *sh, bool pressed, uint32_t now_ms)
{
    if (!sh) return;
    sh->boot_down = pressed;
    if (sh->notices.dialog || sh->notices.open || sh->bg.has_active_alert) return;
    if (sh->lock_active) return;
    sh->last_activity_ms = now_ms;
    if (sh->view == MP_SHELL_APP && !sh->cc_open && !sh->settings_open && !sh->app_paused) {
        mp_input_evt_t ev = {
            .type = pressed ? MP_INP_BOOT_DOWN : MP_INP_BOOT_UP,
            .now_ms = now_ms,
        };
        dispatch_app_input(sh, &ev);
    }
}

void mp_shell_on_boot_click(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    if (!sh->bg.has_active_alert && mp_notifications_back(sh)) return;
    sh->last_activity_ms = now_ms;
    if (sh->view == MP_SHELL_AOD) {
        shell_wake_aod(sh);
        return;
    }
    if (sh->lock_active) return;
    if (sh->bg.has_active_alert) {
        mp_bg_dismiss_alert(&sh->bg);
        sh->dirty = true;
        return;
    }
    if (sh->editing) {
        sh->editing = false;
        sh->dirty = true;
        return;
    }
    if (sh->voice_overlay_open) {
        mp_voice_end(sh);
        sh->dirty = true;
        return;
    }
    if (sh->switcher_open) {
        sh->switcher_open = false;
        sh->dirty = true;
        return;
    }
    if (sh->settings_open) {
        if (!mp_settings_back(&sh->ctx, &sh->settings_ui)) {
            mp_shell_close_settings(sh);
        }
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        sh->dirty = true;
        return;
    }
    if (sh->cc_open) {
        mp_shell_set_cc(sh, false);
        return;
    }
    /* Watch-grade BOOT single-click:
     * - Home -> enter App Launcher (Control Center is strictly top-edge pull down!)
     * - Desktop -> advance page smoothly (one-handed browse of all 6 pages)
     * - App -> instant physical action key (shutter / lap / focus / Morse) */
    if (sh->view == MP_SHELL_HOME) {
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        mp_shell_open_desktop(sh, sh->desktop_page);
        return;
    }
    if (sh->view == MP_SHELL_DESKTOP) {
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        if (sh->store->desktop_list_mode) {
            int max_s = (int)mp_layout_count(sh->store, false) * 96 - (MP_LCD_H - 92);
            sh->desktop_list_scroll = (sh->desktop_list_scroll + 280 <= max_s) ? (sh->desktop_list_scroll + 280) : 0;
        } else {
            sh->desktop_page = (sh->desktop_page + 1) % mp_layout_pages(sh->store);
        }
        sh->dirty = true;
        return;
    }
    if (sh->view == MP_SHELL_APP) {
        if (sh->app_paused) {
            sh->app_paused = false;
            sh->dirty = true;
            return;
        }
        mp_input_evt_t ev = {.type = MP_INP_BOOT_CLICK, .now_ms = now_ms};
        dispatch_app_input(sh, &ev);
    }
}

void mp_shell_on_boot_double_click(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    if (sh->bg.has_active_alert) return;
    if (!sh->bg.has_active_alert && mp_notifications_back(sh)) return;
    sh->last_activity_ms = now_ms;
    if (sh->view == MP_SHELL_AOD) {
        shell_wake_aod(sh);
        return;
    }
    if (sh->lock_active) return;
    if (sh->settings_open) return;
    if (sh->view == MP_SHELL_HOME || sh->view == MP_SHELL_DESKTOP || sh->cc_open) {
        if (sh->switcher_open) sh->switcher_open = false;
        else mp_switcher_show(sh);
        sh->dirty = true;
        return;
    }
    mp_shell_on_boot_click(sh, now_ms);
}

void mp_shell_on_boot_hold(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    if (!sh->bg.has_active_alert && mp_notifications_back(sh)) return;
    sh->last_activity_ms = now_ms;
    if (sh->view == MP_SHELL_AOD) {
        shell_wake_aod(sh);
        return;
    }
    if (sh->lock_active) return;
    if (sh->bg.has_active_alert) {
        mp_bg_dismiss_alert(&sh->bg);
        sh->dirty = true;
        return;
    }
    /* Toggle off if Vibe Mode System Settings overlay is already open */
    if (sh->settings_open) {
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        mp_shell_close_settings(sh);
        return;
    }
    /* Apps that explicitly own continuous BOOT hold (Morse keyer / Reflex hop charge) */
    if (sh->view == MP_SHELL_APP && !sh->app_paused && sh->active_desc &&
        (sh->active_desc->flags & MP_APP_FLAG_BOOT_HOLD_OWNED)) {
        mp_input_evt_t ev = {.type = MP_INP_BOOT_HOLD, .now_ms = now_ms};
        dispatch_app_input(sh, &ev);
        return;
    }
    /* Everywhere else (Home, Desktop, CC, normal Apps): open Vibe Mode System Settings! */
    mp_shell_open_settings(sh, MP_SET_PAGE_ROOT);
}

static void copy_transcript(char *dst, size_t size, const char *text)
{
    size_t n = 0;
    while (text[n] && n < size - 1) {
        unsigned char c = text[n];
        size_t seq = c < 128 ? 1 : c < 224 ? 2 : c < 240 ? 3 : 4;
        if (n + seq >= size) break;
        size_t i = 1;
        while (i < seq && (text[n+i] & 0xc0) == 0x80) ++i;
        if (i != seq) break;
        n += seq;
    }
    memcpy(dst, text, n);
    dst[n] = 0;
}

/* The assistant can send a progress marker before its natural-language reply.
 * Keep technical tool names out of both the overlay and the conversation page. */
static const char *voice_caption(const char *text, bool en)
{
    const char *p = text;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != '%') return text;
    do { ++p; } while (*p == ' ' || *p == '\t');
    if (!strncmp(p, "self.reminder.get_due", 21))
        return en ? "Checking reminders..." : "正在查看提醒...";
    if (!strncmp(p, "query_stock", 11))
        return en ? "Checking quotes..." : "正在查询行情...";
    if (!strncmp(p, "self.music.", 11))
        return en ? "Playing music..." : "正在为你点歌...";
    if (!strncmp(p, "self.", 5) || !strncmp(p, "pocket.", 7))
        return en ? "Working on it..." : "正在处理...";
    return text;
}

/* XiaoZhi may treat a decimal point as a sentence boundary. Preserve the
 * integer part when the next caption supplies the fractional digits. */
static void copy_assistant_caption(mp_shell_t *sh, const char *text)
{
    char *dst = sh->sensors.last_ai_text;
    size_t cap = sizeof(sh->sensors.last_ai_text);
    size_t n = strlen(dst);
    if (sh->view == MP_SHELL_APP && sh->active_app == MP_APP_STREAK &&
        n >= 2 && dst[n - 1] == '.' && dst[n - 2] >= '0' && dst[n - 2] <= '9') {
        const char *frac = text + strspn(text, " \t");
        size_t digits = strspn(frac, "0123456789");
        if (digits && digits <= 3 && frac[digits] != '.' && n + strlen(frac) < cap) {
            copy_transcript(dst + n, cap - n, frac);
            return;
        }
    }
    copy_transcript(dst, cap, voice_caption(text, sh->ctx.lang_en));
}

static bool voice_eq_any(const char *s, const char *const *list, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (strcmp(s, list[i]) == 0) return true;
    }
    return false;
}

static size_t voice_strip_punct(const char *src, char *dst, size_t cap)
{
    if (!src || !dst || cap < 2u) return 0u;
    static const char *const skip[] = {" ", "\t", "，", "。", "！", "·", "「", "」", ",", "."};
    size_t n = 0u;
    while (*src) {
        size_t i = 0u;
        for (; i < sizeof(skip) / sizeof(skip[0]); ++i) {
            size_t sl = strlen(skip[i]);
            if (!strncmp(src, skip[i], sl)) { src += sl; break; }
        }
        if (i < sizeof(skip) / sizeof(skip[0])) continue;
        if (n + 1u >= cap) break;
        dst[n++] = *src++;
    }
    dst[n] = '\0';
    return n;
}

/* Direct voice-transcript music fast-path (modeled on bt-speaker's strict
 * imperative parser): handles unambiguous song/FM/transport/radio commands
 * locally right on ASR transcript so XiaoZhi's cloud search_music never
 * hijacks NetEase playback or stalls 10s on follow-up listening. Leaves
 * questions, negations, recommendations, and compound dialogs to the LLM. */
static bool try_direct_voice_music(mp_shell_t *sh, const char *text)
{
    if (!sh || !text || !text[0]) return false;
    if (sh->notices.dialog || sh->bg.has_active_alert || sh->settings_open ||
        sh->cc_open || sh->switcher_open || sh->system_covered) return false;
    if (strpbrk(text, "?!:;\n\r") || strstr(text, "？") || strstr(text, "、")) return false;

    const char *q = text;
    while (*q == ' ' || *q == '\t') ++q;
    static const char *const wake_pfx[] = {"你好小智，", "你好小智,", "你好小智 ", "小智，", "小智,", "小智 "};
    for (size_t i = 0; i < sizeof(wake_pfx) / sizeof(wake_pfx[0]); ++i) {
        size_t l = strlen(wake_pfx[i]);
        if (!strncmp(q, wake_pfx[i], l)) { q += l; break; }
    }
    while (*q == ' ' || *q == '\t') ++q;
    static const char *const polite[] = {"请", "麻烦", "你", "帮我", "给我", "用网易云音乐", "用网易云", "在网易云"};
    for (size_t i = 0; i < sizeof(polite) / sizeof(polite[0]); ++i) {
        size_t l = strlen(polite[i]);
        if (!strncmp(q, polite[i], l)) q += l;
    }
    while (*q == ' ' || *q == '\t') ++q;

    char compact[96];
    if (!voice_strip_punct(q, compact, sizeof(compact))) return false;

    mp_mcp_cmd_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    bool matched = false;
    bool ncm_active = sh->bg.ncm_playing || sh->bg.ncm_paused ||
                      (sh->view == MP_SHELL_APP && sh->active_app == MP_ID_NETEASE);

    static const char *const k_next[] = {"下一首", "下一曲", "换一首", "切歌", "下一首歌", "下一审"};
    static const char *const k_prev[] = {"上一首", "上一曲", "上一首歌"};
    static const char *const k_pause[] = {"暂停音乐", "暂停播放", "暂停歌", "音乐暂停"};
    static const char *const k_stop[] = {"停止播放", "停止音乐", "关闭音乐", "关掉音乐"};
    static const char *const k_resume[] = {"继续播放", "继续听歌", "恢复播放", "继续放歌"};
    static const char *const k_gen_play[] = {"播放音乐", "放首歌", "放一首歌", "来首歌", "来一首歌", "听歌", "放首音乐", "播放网易云", "播放网易云音乐"};
    static const char *const k_fm[] = {"播放私人FM", "播放私人fm", "私人FM", "私人fm", "打开私人FM", "打开私人fm", "听私人FM", "听私人fm"};
    static const char *const k_radio[] = {"播放电台", "播放城市电台", "听电台", "放个电台", "听广播", "打开收音机", "播放收音机"};

    if (ncm_active && voice_eq_any(compact, k_next, sizeof(k_next) / sizeof(k_next[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "next");
        matched = true;
    } else if (ncm_active && voice_eq_any(compact, k_prev, sizeof(k_prev) / sizeof(k_prev[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "prev");
        matched = true;
    } else if (ncm_active && voice_eq_any(compact, k_pause, sizeof(k_pause) / sizeof(k_pause[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "pause");
        matched = true;
    } else if (ncm_active && voice_eq_any(compact, k_stop, sizeof(k_stop) / sizeof(k_stop[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "stop");
        matched = true;
    } else if (ncm_active && voice_eq_any(compact, k_resume, sizeof(k_resume) / sizeof(k_resume[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "resume");
        matched = true;
    } else if (voice_eq_any(compact, k_gen_play, sizeof(k_gen_play) / sizeof(k_gen_play[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "play");
        matched = true;
    } else if (voice_eq_any(compact, k_fm, sizeof(k_fm) / sizeof(k_fm[0]))) {
        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
        snprintf(cmd.action, sizeof(cmd.action), "fm");
        matched = true;
    } else if (voice_eq_any(compact, k_radio, sizeof(k_radio) / sizeof(k_radio[0]))) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        snprintf(cmd.app, sizeof(cmd.app), "radio");
        snprintf(cmd.action, sizeof(cmd.action), "play");
        matched = true;
    } else {
        static const char *const verbs[] = {"播放", "放一首", "放首", "来一首", "点一首", "我想听"};
        size_t v = 0u;
        for (; v < sizeof(verbs) / sizeof(verbs[0]); ++v) {
            size_t vl = strlen(verbs[v]);
            if (!strncmp(q, verbs[v], vl)) { q += vl; break; }
        }
        if (v < sizeof(verbs) / sizeof(verbs[0])) {
            if (!strncmp(q, "一下", strlen("一下"))) q += strlen("一下");
            if (!strncmp(q, "一首", 6u)) q += 6u;
            if (!strncmp(q, "歌曲", 6u)) q += 6u;
            else if (!strncmp(q, "歌，", strlen("歌，")) || !strncmp(q, "歌,", strlen("歌,"))) q += strlen("歌");
            if (!strncmp(q, "，", 3u)) q += 3u;
            else if (*q == ',') ++q;
            while (*q == ' ') ++q;
            if (!strchr(q, ',') && !strstr(q, "，")) {
                size_t n = strlen(q);
                while (n && (q[n - 1u] == ' ' || q[n - 1u] == '.')) --n;
                if (n >= 3u && (!memcmp(q + n - 3u, "。", 3u) || !memcmp(q + n - 3u, "！", 3u))) n -= 3u;
                if (n >= 6u && !memcmp(q, "《", 3u) && !memcmp(q + n - 3u, "》", 3u)) {
                    q += 3u;
                    n -= 6u;
                }
                bool single_cjk = (n == 3u && ((unsigned char)q[0] & 0xf0u) == 0xe0u);
                if (n > 0u && n < sizeof(cmd.arg_str2) && !single_cjk) {
                    char song[48];
                    memcpy(song, q, n);
                    song[n] = '\0';
                    static const char *const deny[] = {
                        "不要", "别放", "别播", "停止", "暂停", "继续", "一下", "什么", "怎么",
                        "为什么", "能否", "可以", "吗", "呢", "然后", "再放", "。", "歌单", "列表",
                        "电台", "音乐", "下一", "上一", "随机", "推荐", "类似", "适合", "一首",
                        "几首", "的歌", "好听", "收藏", "喜欢", "蓝牙", "本地", "新闻", "视频",
                        "故事", "专辑", "模式", "音量", "闹钟", "榜单", "相声", "广播", "评书",
                        "播客", "有声书", "白噪音", "雨声", "海浪", "番茄", "录音", "留声",
                        "之前", "刚才", "那首", "这首", "还是", "或者", "；", "：", "是谁", "的吗", "能不能", "://"
                    };
                    bool blocked = (!strcmp(song, "歌") || !strcmp(song, "歌曲") ||
                                    !strcmp(song, "一曲") || !strcmp(song, "首歌") ||
                                    !strcmp(song, "这首歌"));
                    for (size_t i = 0; !blocked && i < sizeof(deny) / sizeof(deny[0]); ++i) {
                        if (strstr(song, deny[i])) blocked = true;
                    }
                    if (!blocked) {
                        cmd.tool = MP_MCP_TOOL_PLAY_MUSIC;
                        snprintf(cmd.action, sizeof(cmd.action), "play");
                        snprintf(cmd.arg_str2, sizeof(cmd.arg_str2), "%s", song);
                        matched = true;
                    }
                }
            }
        }
    }
    if (!matched) return false;

    mp_mcp_reply_t rep;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    /* Force immediate voice turn cancel so XiaoZhi cloud search_music / TTS
     * cannot override or hold audio focus while NetEase/Radio plays. */
    sh->sensors.voice_status = 5;
    mp_voice_end(sh);
    bool en = sh->ctx.lang_en;
    if (strstr(rep.json, "login_required") != NULL) {
        mp_shell_toast(sh, en ? "Scan QR to sign in NetEase" : "请先扫码登录网易云");
    } else if (strstr(rep.json, "offline") != NULL) {
        mp_shell_toast(sh, en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
    } else if (cmd.tool == MP_MCP_TOOL_PLAY_MUSIC && cmd.arg_str2[0]) {
        char tip[64];
        snprintf(tip, sizeof(tip), en ? "Playing · %.36s" : "正在播放 · %.36s", cmd.arg_str2);
        mp_shell_toast(sh, tip);
    }
    return true;
}

void mp_shell_on_voice_event(mp_shell_t *sh, uint8_t status, const char *text, uint32_t now_ms)
{
    if (!sh) return;
    bool begin = status == 4 || status == 10;
    if (begin) sh->voice_cancelled = false;
    if (sh->voice_cancelled && status >= 5 && status <= 8) return;
    uint8_t prev = sh->sensors.voice_status;
    bool was_active = (prev == 4 || prev == 5 || prev == 6 || prev == 10);
    /* ERROR (9) is diagnostic in board_voice_status.c (except terminal mic loss);
     * READY, CONNECTING, or OFFLINE close the overlay if the session actually ends. */
    bool transient_err = (status == 9) && sh->voice_overlay_open && was_active &&
                         !(text && strstr(text, "Microphone") != NULL);
    if (status != 7 && status != 8 && !transient_err) sh->sensors.voice_status = status;
    /* Authoritative binding status is polled from mosaico_voice_get_binding_snapshot();
     * incremental events only update transient conversation text & ready edges
     * without clobbering ready state on WAKE (10) or transient ERROR (9). */
    if (status == 0) {
        sh->sensors.xiaozhi_ready = false;
        sh->sensors.xiaozhi_activation_code[0] = '\0';
        if (sh->sensors.xiaozhi_binding_state == (uint8_t)MP_XZ_BIND_READY) {
            sh->sensors.xiaozhi_binding_state = sh->sensors.wifi_online
                ? (uint8_t)MP_XZ_BIND_CHECKING : (uint8_t)MP_XZ_BIND_WAITING_WIFI;
        }
    } else if (status == 2) {
        sh->sensors.xiaozhi_ready = false;
        sh->sensors.xiaozhi_binding_state = (uint8_t)MP_XZ_BIND_REQUIRED;
        if (text && strlen(text) == 6u) {
            bool all_digits = true;
            for (size_t i = 0; i < 6u; ++i) {
                if (text[i] < '0' || text[i] > '9') { all_digits = false; break; }
            }
            if (all_digits) {
                snprintf(sh->sensors.xiaozhi_activation_code, sizeof(sh->sensors.xiaozhi_activation_code), "%s", text);
            }
        }
    } else if (status >= 3 && status <= 8) {
        sh->sensors.xiaozhi_ready = true;
        sh->sensors.xiaozhi_binding_state = (uint8_t)MP_XZ_BIND_READY;
        sh->sensors.xiaozhi_activation_code[0] = '\0';
    }
    /* Clear previous turn text at the start of a new listening/wake turn so stale
     * replies never obscure live transcription. */
    if (begin || (!sh->voice_overlay_open && status >= 5 && status <= 8)) {
        sh->sensors.last_user_text[0] = '\0';
        sh->sensors.last_ai_text[0] = '\0';
    }
    if (status == 7 && text && text[0]) {
        sh->sensors.last_ai_text[0] = '\0';
        copy_transcript(sh->sensors.last_user_text, sizeof(sh->sensors.last_user_text), text);
        if (try_direct_voice_music(sh, text)) return;
    } else if (status == 8 && text && text[0]) {
        copy_assistant_caption(sh, text);
    }
    if (begin || (status >= 5 && status <= 8)) {
        if (!sh->voice_overlay_open) {
            mp_shell_finish_recording(sh);
            sh->voice_y = 0;
            if (sh->touch.pinching) mp_shell_cancel_touch(sh);
            if (sh->active_desc && (sh->active_desc->flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT)) {
                if (sh->touch.down) mp_shell_cancel_touch(sh);
                sh->app_paused = true;
            }
            if (sh->view == MP_SHELL_AOD) sh->view = sh->prev_view;
            if (sh->ctx.haptic && begin) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        }
        sh->voice_overlay_open = true;
        sh->voice_overlay_ms = now_ms;
    } else if (status == 3) {
        sh->voice_overlay_ms = now_ms;
    } else {
        if (status == 9 && sh->active_app == MP_APP_CAMERA) mp_vision_voice_failed();
        if (status == 9) {
            mp_shell_toast(sh, (text && text[0]) ? text :
                           (sh->ctx.lang_en ? "Voice error" : "语音连接异常"));
        }
        if (!transient_err) {
            sh->voice_expanded = sh->voice_overlay_open = false;
        }
    }
    sh->dirty = true;
}

void mp_shell_on_interact_key(mp_shell_t *sh, bool is_right, uint32_t now_ms)
{
    if (!sh || sh->switcher_open || sh->editing || sh->settings_open || sh->cc_open ||
        sh->notices.dialog || sh->voice_expanded || sh->system_covered || sh->bg.has_active_alert || sh->bg.system_notice) return;
    sh->last_activity_ms = now_ms;
    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
    if (sh->view == MP_SHELL_APP && !sh->app_paused) {
        mp_input_evt_t ev = {
            .type = is_right ? MP_INP_INTERACT_RIGHT : MP_INP_INTERACT_LEFT,
            .now_ms = now_ms,
        };
        dispatch_app_input(sh, &ev);
    } else if (sh->view == MP_SHELL_DESKTOP) {
        int next = sh->desktop_page + (is_right ? 1 : -1);
        if (next < 0) mp_shell_go_home(sh);
        else if (next < mp_layout_pages(sh->store)) mp_shell_open_desktop(sh, next);
    } else if (sh->view == MP_SHELL_HOME && !sh->settings_open && !sh->cc_open) {
        if (is_right) mp_shell_open_desktop(sh, 0);
        else if (!mp_layout_hidden(sh->store, MP_APP_METERS)) mp_shell_open_app(sh, MP_APP_METERS, 0);
    }
}

static bool deferred_press(mp_shell_t *sh)
{
    mp_touch_track_t *t = &sh->touch;
    if (!t->deferred_down) return true;
    t->deferred_down = false;
    mp_input_evt_t e = {.type=MP_INP_DOWN, .x=t->sx, .y=t->sy, .now_ms=t->down_ms};
    return dispatch_app_input(sh, &e);
}

static bool bottom_origin(const mp_touch_track_t *t)
{
    return t->sy >= 460 && t->sx >= 116 && t->sx < 364;
}

static bool app_back_edge(const mp_shell_t *sh, int x)
{
    if (sh->view != MP_SHELL_APP || !sh->active_desc) return false;
    uint16_t flags = sh->active_desc->flags;
    if (flags & MP_APP_FLAG_NO_EDGE_BACK) return false;
    /* Zoomable scenes need immediate picking close to the screen edge. */
    return x < ((flags & MP_APP_FLAG_PINCH) ? 32 : MP_GESTURE_EDGE_LEFT);
}

/* Use the same gesture ownership for continuous drags and DOWN + UP reports. */
static uint8_t system_gesture(const mp_shell_t *sh, int dx, int dy)
{
    const mp_touch_track_t *t = &sh->touch;
    if (sh->settings_open) {
        if (sh->settings_ui.drag_slider) return 0;
        if (t->sx < MP_GESTURE_EDGE_LEFT && dx > abs(dy)) return 1;
        if (t->sy >= MP_LCD_H - MP_GESTURE_EDGE_BOTTOM && -dy > abs(dx)) return 3;
        return 0;
    }
    if (sh->cc_open) return 0;
    if (t->sy < MP_GESTURE_EDGE_TOP && dy > abs(dx)) return 2;
    if (t->sy >= MP_LCD_H - MP_GESTURE_EDGE_BOTTOM && -dy > abs(dx)) return 3;
    if (bottom_origin(t) && abs(dx) > abs(dy)) return 5;
    if (app_back_edge(sh, t->sx) && dx > abs(dy)) return 1;
    if ((sh->view == MP_SHELL_HOME ||
         (sh->view == MP_SHELL_DESKTOP && !sh->store->desktop_list_mode)) &&
        abs(dx) > abs(dy)) return 4;
    return 0;
}

static void hold_preview(mp_shell_t *sh, uint32_t now)
{
    mp_touch_track_t *t = &sh->touch;
    if (!t->down || t->sys_gesture != 3 || sh->settings_open) return;
    if (t->sy - t->ly < 80) {
        t->stable_ms = 0;
        t->hold_ready = false;
    } else if (!t->stable_ms || abs(t->ly - t->stable_y) > 12) {
        t->stable_ms = now;
        t->stable_y = t->ly;
    } else if (!t->hold_ready && now - t->stable_ms >= 180) {
        t->hold_ready = true;
        sh->removed_view = false;
        sh->card_index = sh->card_dx = sh->card_dy = 0;
        sh->dirty = true;
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
    }
}

bool mp_shell_pinch(mp_shell_t *sh, mp_input_type_t type, uint32_t scale_q16, uint32_t now_ms)
{
    if (!sh || (type != MP_INP_PINCH_BEGIN && !sh->touch.pinching)) return false;
    if (type == MP_INP_CANCEL || sh->ignore_contact || sh->touch.sys_gesture ||
        sh->view != MP_SHELL_APP || !sh->active_desc || !(sh->active_desc->flags & MP_APP_FLAG_PINCH) ||
        sh->app_paused || sh->bg.has_active_alert || sh->system_covered || sh->cc_open ||
        sh->switcher_open || sh->settings_open || sh->notices.open || sh->notices.dialog ||
        sh->editing || sh->voice_expanded || sh->touch.voice_hit) {
        if (sh->touch.pinching) mp_shell_cancel_touch(sh);
        return false;
    }
    if (type == MP_INP_PINCH_BEGIN) {
        /* GSP takes the entire contact stream, including the single-pointer release. */
        mp_shell_cancel_touch(sh);
        sh->ignore_contact = false;
        sh->touch.pinching = true;
    } else if (type == MP_INP_PINCH_END) {
        sh->touch.pinching = false;
    } else if (type != MP_INP_PINCH_UPDATE) return false;
    sh->last_activity_ms = now_ms;
    mp_input_evt_t ev = {.type = type, .scale_q16 = scale_q16, .now_ms = now_ms};
    dispatch_app_input(sh, &ev);
    return true;
}

void mp_shell_pointer(mp_shell_t *sh, bool down, int16_t x, int16_t y, uint32_t now_ms)
{
    if (!sh || sh->touch.pinching) return;
    /* Input timestamps must not advance the frame clock used by apps. */
    sh->feedback_now_ms = now_ms;
    if (down && !sh->touch.down && !sh->notices.down) sh->feedback_travel = 0;
    if (sh->ignore_contact) {
        if (!down) sh->ignore_contact = false;
        return;
    }
    x = (int16_t)mp_clampi(x, 0, MP_LCD_W - 1);
    y = (int16_t)mp_clampi(y, 0, MP_LCD_H - 1);
    sh->last_activity_ms = now_ms;

    mp_touch_track_t *t = &sh->touch;

    if (sh->view == MP_SHELL_AOD) {
        if (down) {
            t->down = true;
        } else if (t->down) {
            t->down = false;
            shell_wake_aod(sh);
        }
        return;
    }
    if (sh->lock_active && !sh->bg.has_active_alert) {
        lock_pointer(sh, down, x, y, now_ms);
        return;
    }

    /* A charger, a hardware key or a flip can dismiss an alert mid-contact. */
    if (t->down && t->alert_hit && !sh->bg.has_active_alert) {
        mp_shell_cancel_touch(sh);
        sh->ignore_contact = down;
        return;
    }
    if (!sh->bg.has_active_alert && mp_notifications_pointer(sh, down, x, y)) return;
    if (down && !t->down) {
        sh->motion = 0;
        t->alert_hit = sh->bg.has_active_alert;
        t->voice_hit = !t->alert_hit && sh->voice_overlay_open && (sh->voice_expanded ||
            mp_ui_hit_rect(x, y, 36, mp_voice_caption_y(sh), 408, 80));
    }
    if (sh->editing && !sh->bg.has_active_alert && !t->voice_hit) {
        mp_editor_pointer(sh, down, x, y, now_ms);
        return;
    }
    bool top_overlay = sh->bg.has_active_alert || t->voice_hit || sh->switcher_open;

    /* Pointer DOWN edge */
    if (down && !t->down) {
        t->down = true;
        t->sx = t->lx = x;
        t->sy = t->ly = y;
        t->down_ms = now_ms;
        t->moved = false;
        t->long_fired = false;
        t->stable_ms = 0;
        t->deferred_down = t->hold_ready = false;
        t->sys_gesture = 0;
        t->drag_dx = 0.0f;
        t->drag_dy = 0.0f;
        sh->pressed_slot = -1;
        sh->home_watch_pressed = false;

        if (y >= MP_LCD_H - MP_GESTURE_EDGE_BOTTOM) {
            sh->home_bar_alpha = 230;
            sh->dirty = true;
        }

        /* Reverse render Z-order: Alert -> Voice -> Switcher -> Settings -> CC -> Pause -> Content */
        if (top_overlay) return;
        if (sh->settings_open) {
            bool cl = false, occ = false;
            mp_settings_pointer(&sh->ctx, &sh->settings_ui, true, false, x, y, 0, &cl, &occ);
            sh->dirty = true;
            return;
        }
        if (sh->cc_open) {
            (void)mp_cc_pointer(sh, true, false, x, y);
            return;
        }
        if (sh->view == MP_SHELL_HOME) {
            if (mp_ui_hit_rect(x, y, 276, 76, 184, 184)) sh->home_watch_pressed = true;
            for (int i = 0; i < 3; i++) {
                int dx = x - (i == 0 ? 88 : (i == 1 ? 240 : 392));
                int dy = y - 350;
                if (dx * dx + dy * dy <= 62 * 62) sh->pressed_slot = i;
            }
            sh->dirty = true;
        } else if (sh->view == MP_SHELL_DESKTOP && !sh->store->desktop_list_mode) {
            sh->pressed_slot = mp_desktop_hit_slot(sh, x, y);
            sh->dirty = true;
        } else if (sh->view == MP_SHELL_APP && !sh->app_paused) {
            t->deferred_down = true;
            if (y >= MP_GESTURE_EDGE_TOP && y < MP_LCD_H - MP_GESTURE_EDGE_BOTTOM &&
                !app_back_edge(sh, x)) deferred_press(sh);
        }
        return;
    }

    /* Pointer MOVE */
    if (down && t->down) {
        int dx = x - t->sx;
        int dy = y - t->sy;
        int step_dx = x - t->lx;
        int step_dy = y - t->ly;
        t->lx = x;
        t->ly = y;

        if (top_overlay) {
            if (abs(dx) >= MP_GESTURE_AXIS_LOCK || abs(dy) >= MP_GESTURE_AXIS_LOCK) t->moved = true;
            if (t->voice_hit && sh->voice_overlay_open && !sh->voice_expanded &&
                !sh->bg.has_active_alert && t->moved) {
                if (!sh->voice_y) sh->voice_y = mp_voice_caption_y(sh) + dy - step_dy;
                sh->voice_y = mp_clampi(sh->voice_y + step_dy, 56, 368);
                sh->dirty = true;
            } else if (sh->switcher_open && t->moved && !t->voice_hit && !t->alert_hit) {
                if (abs(dx) > abs(dy) && abs(dx) > 54 && abs(sh->card_dx) <= 54) {
                    int count = sh->removed_view ? (int)mp_layout_count(sh->store, true) : sh->recent_count;
                    if (dx > 0 ? sh->card_index > 0 : sh->card_index + 1 < count)
                        mp_shell_feedback(&sh->ctx);
                }
                sh->card_dx = abs(dx) > abs(dy) ? mp_clampi(dx, -312, 312) : 0;
                sh->card_dy = abs(dx) <= abs(dy) ? mp_clampi(dy, -355, 0) : 0;
                sh->dirty = true;
            }
            return;
        }
        if (sh->settings_open) {
            if (!t->moved && (abs(dx) >= MP_GESTURE_AXIS_LOCK || abs(dy) >= MP_GESTURE_AXIS_LOCK)) {
                t->moved = true;
                t->sys_gesture = sh->settings_ui.kbd_down ? 0 : system_gesture(sh, dx, dy);
            }
            if (t->sys_gesture && sh->settings_ui.reset_holding) {
                sh->settings_ui.reset_holding = false;
                sh->settings_ui.reset_hold_ms = 0;
                sh->dirty = true;
            }
            if (t->sys_gesture == 0) {
                bool cl = false, occ = false;
                mp_settings_pointer(&sh->ctx, &sh->settings_ui, true, true, x, y, step_dy, &cl, &occ);
                sh->dirty = true;
            }
            return;
        }
        if (sh->cc_open) {
            if (mp_cc_pointer(sh, true, true, x, y)) return;
            if (abs(dx) > 12 || abs(dy) > 12) t->moved = true;
            if (t->moved) {
                t->drag_dy = -dy > abs(dx) ? (float)dy : 0;
                sh->dirty = true;
            }
            return;
        }

        if (!t->moved && (abs(dx) >= MP_GESTURE_AXIS_LOCK || abs(dy) >= MP_GESTURE_AXIS_LOCK)) {
            t->moved = true;
            sh->pressed_slot = -1;
            sh->home_watch_pressed = false;
            t->sys_gesture = system_gesture(sh, dx, dy);
        }

        if ((t->sys_gesture == 2 || t->sys_gesture == 3) &&
            abs(dy) >= MP_GESTURE_COMMIT_PX && fabsf(t->drag_dy) < MP_GESTURE_COMMIT_PX)
            mp_shell_feedback(&sh->ctx);
        t->drag_dx = (float)dx;
        t->drag_dy = (float)dy;

        if (t->sys_gesture == 2 || t->sys_gesture == 3) {
            hold_preview(sh, now_ms);
            sh->dirty = true;
            return;
        }
        if (t->sys_gesture == 4) {
            bool can_turn = dx < 0 ? (sh->view == MP_SHELL_HOME ||
                sh->desktop_page + 1 < mp_layout_pages(sh->store)) : sh->view == MP_SHELL_DESKTOP;
            if (can_turn && abs(dx) >= MP_GESTURE_SWIPE_MIN &&
                fabsf(sh->page_anim_offset) < MP_GESTURE_SWIPE_MIN)
                mp_shell_feedback(&sh->ctx);
            sh->page_anim_offset = (float)dx;
            sh->dirty = true;
            return;
        }
        if (sh->view == MP_SHELL_DESKTOP && sh->store->desktop_list_mode && t->sys_gesture == 0) {
            mp_desktop_scroll(sh, step_dy);
            return;
        }
        if (sh->view == MP_SHELL_APP && t->sys_gesture == 0 && !sh->app_paused) {
            if (t->deferred_down && !t->moved) return;
            if (!deferred_press(sh)) return;
            mp_input_evt_t ev = {
                .type = MP_INP_MOVE, .x = x, .y = y,
                .dx = (int16_t)step_dx, .dy = (int16_t)step_dy, .now_ms = now_ms
            };
            dispatch_app_input(sh, &ev);
        }
        return;
    }

    /* Pointer UP edge */
    if (!down && t->down) {
        int dx = x - t->sx;
        int dy = y - t->sy;
        bool was_moved = t->moved;
        bool was_long = t->long_fired;
        uint8_t sg = t->sys_gesture;
        /* Hardware ACTIVITY_TOUCH may send DOWN+UP without intermediate MOVE; classify swipe here */
        if (!was_moved && (abs(dx) >= MP_GESTURE_AXIS_LOCK || abs(dy) >= MP_GESTURE_AXIS_LOCK)) {
            was_moved = true;
            if (!top_overlay) sg = system_gesture(sh, dx, dy);
        }
        hold_preview(sh, now_ms);
        bool held = t->hold_ready;
        t->hold_ready = false;
        t->down = false;
        t->sys_gesture = 0;
        sh->pressed_slot = -1;
        sh->home_watch_pressed = false;
        sh->home_bar_alpha = 0;

        /* 1. Active alert overlay (highest Z-order, matches mp_ui_alert_banner at y=376..460) */
        if (sh->bg.has_active_alert) {
            if (!was_moved) {
                if (sh->bg.active_alert.kind == MP_ALERT_BATTERY &&
                    (!mp_box_hit((mp_box_t){44,276,392,96}, t->sx, t->sy) ||
                     !mp_box_hit((mp_box_t){44,276,392,96}, x, y))) return;
                /* Tapping an alarm stops it. Only shaking requests a snooze.
                 * Voice reminders play on the body and dismiss on the button. */
                int slot = sh->bg.active_alert.slot;
                if (sh->bg.active_alert.kind == MP_ALERT_ECHO &&
                    mp_ui_hit_rect(x, y, 16, 376, 344, 84) && slot >= 0 && slot < MP_ECHO_SLOTS) {
                    (void)mp_audio_echo_play(&sh->audio, slot, sh->store->echo_slots[slot].pitch_mode);
                }
                mp_bg_dismiss_alert(&sh->bg);
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
                sh->dirty = true;
            }
            return;
        }

        /* 2. Voice overlay */
        if (t->voice_hit) {
            t->voice_hit = false;
            if (sh->voice_overlay_open && !was_moved) (void)mp_voice_overlay_tap(sh, x, y);
            return;
        }

        /* 3. Recent App Switcher */
        if (sh->switcher_open) {
            mp_switcher_release(sh, x, y, dx, dy, was_moved);
            return;
        }

        /* 3b. Vibe Mode System Settings Overlay */
        if (sh->settings_open) {
            if (sg == 1 && dx >= MP_GESTURE_COMMIT_PX) {
                sh->settings_ui.pointer_down = false;
                sh->settings_ui.pressed_idx = -1;
                if (!mp_settings_back(&sh->ctx, &sh->settings_ui)) {
                    mp_shell_close_settings(sh);
                    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
                }
                sh->dirty = true;
                return;
            }
            if (sg == 3 && -dy >= 80) {
                mp_shell_close_settings(sh);
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
                return;
            }
            bool cl = false, occ = false;
            mp_settings_pointer(&sh->ctx, &sh->settings_ui, false, was_moved, x, y, 0, &cl, &occ);
            if (cl) mp_shell_close_settings(sh);
            if (occ) mp_shell_set_cc(sh, true);
            sh->dirty = true;
            return;
        }

        /* 4. Control Center */
        if (sh->cc_open) {
            if (mp_cc_pointer(sh, false, false, x, y)) return;
            if (was_moved && t->sx < 235 && t->sy >= 250 && abs(dx) > abs(dy) && abs(dx) > 40) {
                sh->cc_task = mp_task_next(&sh->bg, sh->cc_task, dx < 0 ? 1 : -1);
                sh->dirty = true;
                return;
            }
            if (dy < -55 && -dy > abs(dx)) {
                mp_shell_set_cc(sh, false);
                mp_motion_begin(sh, 3, mp_clampi(480 + dy, 0, 480), 0);
                return;
            }
            if (t->drag_dy < 0) mp_motion_begin(sh, 3, 480 + (int)t->drag_dy, 480);
            if (!was_moved) (void)mp_cc_tap(sh, x, y);
            return;
        }

        /* 5. Game Pause Sheet */
        if (sh->view == MP_SHELL_APP && sh->app_paused && !sg) {
            if (!was_moved) {
                int hit = mp_ui_hit_pause_sheet(x, y);
                if (hit == 0) {
                    sh->app_paused = false;
                    sh->dirty = true;
                } else if (hit == 1) {
                    mp_app_id_t cur = sh->active_app;
                    uint8_t tab = sh->ctx.initial_tab;
                    mp_shell_open_app(sh, cur, tab);
                } else if (hit == 2) {
                    mp_shell_return_to_launcher(sh);
                }
            }
            return;
        }

        /* Commit system edge gestures */
        int travel = abs(dy);
        bool commit = travel >= 80 || (travel >= 56 &&
            (float)travel > MP_GESTURE_COMMIT_VEL * (now_ms - t->down_ms));
        if (sg == 2) {
            if (dy > 0 && commit) {
                shell_stop_continuous_hw(sh);
                mp_shell_set_cc(sh, true);
                mp_motion_begin(sh, 3, mp_clampi(dy, 0, 480), 480);
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            } else mp_motion_begin(sh, 3, mp_clampi(dy, 0, 480), 0);
            return;
        }
        if (sg == 3) {
            mp_app_id_t id = sh->active_app;
            int size = mp_clampi(480 + dy * 2, 288, 480);
            if (dy < 0 && commit) {
                shell_stop_continuous_hw(sh);
                if (held && -dy >= 80) mp_switcher_show(sh);
                else {
                    mp_shell_return_to_launcher(sh);
                    sh->motion_app = id;
                    if (id < MP_APP_LIMIT) mp_motion_begin(sh, 1, size, 0);
                    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
                }
            } else if (id < MP_APP_LIMIT) {
                sh->motion_app = id;
                mp_motion_begin(sh, 1, size, 480);
            }
            sh->dirty = true;
            return;
        }
        if (sg == 5) {
            unsigned i = sh->active_desc ? 1 : 0;
            if (abs(dx) > 60 && sh->recent_count > i) mp_shell_resume_app(sh, sh->recent_apps[i]);
            return;
        }
        if (sg == 1 && dx >= MP_GESTURE_COMMIT_PX) {
            shell_stop_continuous_hw(sh);
            mp_shell_on_ai_click(sh, now_ms);
            return;
        }
        if (sg == 4) {
            sh->page_anim_offset = 0.0f;
            if (dx <= -MP_GESTURE_SWIPE_MIN) {
                if (sh->view == MP_SHELL_HOME) {
                    mp_shell_open_desktop(sh, 0);
                } else if (sh->desktop_page + 1 < mp_layout_pages(sh->store)) {
                    sh->desktop_page++;
                }
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            } else if (dx >= MP_GESTURE_SWIPE_MIN) {
                if (sh->view == MP_SHELL_DESKTOP) {
                    if (sh->desktop_page == 0) mp_shell_go_home(sh);
                    else sh->desktop_page--;
                    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
                }
            }
            sh->dirty = true;
            return;
        }

        if (sg) return;
        if (sh->view == MP_SHELL_APP) {
            if (!deferred_press(sh)) return;
            mp_input_evt_t up_ev = {.type = MP_INP_UP, .x = x, .y = y, .dx = (int16_t)dx, .dy = (int16_t)dy, .now_ms = now_ms};
            if (!dispatch_app_input(sh, &up_ev)) return;
        }

        if (was_long) return;

        if (!was_moved) {
            if (sh->view == MP_SHELL_HOME) {
                mp_home_tap(sh, x, y);
            } else if (sh->view == MP_SHELL_DESKTOP) {
                mp_desktop_tap(sh, x, y);
            } else if (sh->view == MP_SHELL_APP) {
                bool is_dbl = t->has_last_tap &&
                              (now_ms - t->last_tap_ms <= MP_KEY_DBL_WINDOW_MS) &&
                              abs(x - t->last_tap_x) < 40 && abs(y - t->last_tap_y) < 40;
                if (is_dbl) {
                    t->has_last_tap = false;
                } else {
                    t->has_last_tap = true;
                    t->last_tap_ms = now_ms;
                    t->last_tap_x = x;
                    t->last_tap_y = y;
                }
                mp_input_evt_t ev = {
                    .type = is_dbl ? MP_INP_DOUBLE_TAP : MP_INP_TAP,
                    .x = x, .y = y, .now_ms = now_ms
                };
                dispatch_app_input(sh, &ev);
            }
        } else if (sh->view == MP_SHELL_APP && sg == 0) {
            if (abs(dx) >= MP_GESTURE_SWIPE_MIN || abs(dy) >= MP_GESTURE_SWIPE_MIN) {
                mp_input_type_t stype = (abs(dx) >= abs(dy))
                    ? (dx > 0 ? MP_INP_SWIPE_RIGHT : MP_INP_SWIPE_LEFT)
                    : (dy > 0 ? MP_INP_SWIPE_DOWN : MP_INP_SWIPE_UP);
                mp_input_evt_t ev = {
                    .type = stype, .x = x, .y = y,
                    .dx = (int16_t)dx, .dy = (int16_t)dy, .now_ms = now_ms
                };
                dispatch_app_input(sh, &ev);
            }
        }
    }
}

static void shell_update_orientation(mp_shell_t *sh, uint32_t dt_ms)
{
    mp_sensors_t *s = &sh->sensors;
    float rax = s->raw_ax_g;
    float ray = s->raw_ay_g;
    float raz = s->raw_az_g;
    if (rax == 0.0f && ray == 0.0f && raz == 0.0f &&
        (s->ax_g != 0.0f || s->ay_g != 0.0f || s->az_g != 0.0f)) {
        rax = s->ax_g;
        ray = s->ay_g;
        raz = s->az_g;
        s->raw_ax_g = rax;
        s->raw_ay_g = ray;
        s->raw_az_g = raz;
    }

    uint8_t cur_rot = s->screen_rot & 3u;
    uint8_t new_rot = cur_rot;

    if (sh->store->auto_rotate_on == 0u) {
        new_rot = sh->store->screen_rot_lock & 3u;
        sh->rot_cand = new_rot;
        sh->rot_cand_ms = 0u;
    } else if (s->imu_valid) {
        float raw_norm = mp_sqrtf(rax * rax + ray * ray + raz * raz);
        bool shaking = (fabsf(raw_norm - 1.0f) > 0.35f);
        if (!sh->rot_filt_inited) {
            if (!shaking && raw_norm > 0.2f) {
                sh->rot_filt_ax = rax;
                sh->rot_filt_ay = ray;
                sh->rot_filt_az = raz;
                sh->rot_filt_inited = true;
            }
        } else if (!shaking) {
            float alpha = (float)dt_ms / (180.0f + (float)dt_ms);
            sh->rot_filt_ax += alpha * (rax - sh->rot_filt_ax);
            sh->rot_filt_ay += alpha * (ray - sh->rot_filt_ay);
            sh->rot_filt_az += alpha * (raz - sh->rot_filt_az);
        }

        if (shaking || !sh->rot_filt_inited) {
            sh->rot_cand_ms = 0u;
        } else {
            float fax = sh->rot_filt_ax;
            float fay = sh->rot_filt_ay;
            float faz = sh->rot_filt_az;
            float planar = mp_sqrtf(fax * fax + fay * fay);
            if (fabsf(faz) > 0.78f || planar < 0.52f) {
                sh->rot_cand = cur_rot;
                sh->rot_cand_ms = 0u;
            } else {
                float abs_x = fabsf(fax);
                float abs_y = fabsf(fay);
                int cand = -1;
                if (abs_y >= 1.35f * abs_x) {
                    cand = (fay >= 0.0f) ? 0 : 2;
                } else if (abs_x >= 1.35f * abs_y) {
                    cand = (fax >= 0.0f) ? 1 : 3;
                }
                if (cand < 0 || (uint8_t)cand == cur_rot) {
                    sh->rot_cand = cur_rot;
                    sh->rot_cand_ms = 0u;
                } else {
                    if ((uint8_t)cand != sh->rot_cand) {
                        sh->rot_cand = (uint8_t)cand;
                        sh->rot_cand_ms = (uint16_t)dt_ms;
                    } else {
                        uint32_t acc = (uint32_t)sh->rot_cand_ms + dt_ms;
                        sh->rot_cand_ms = (acc > 60000u) ? 60000u : (uint16_t)acc;
                    }
                    if (sh->rot_cand_ms >= 420u) {
                        new_rot = sh->rot_cand;
                        sh->rot_cand_ms = 0u;
                    }
                }
            }
        }
    }

    if (new_rot != cur_rot) {
        s->screen_rot = new_rot;
        sh->rot_cand = new_rot;
        sh->rot_cand_ms = 0u;
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        /* Rotation cancels the old contact without committing a tap or drag. */
        mp_shell_cancel_touch(sh);
        sh->dirty = true;
        bool en = sh->store->lang_en != 0u;
        static const char *const k_rot_zh[4] = {
            "屏幕正立 0°", "屏幕 90°", "屏幕 180°", "掌机立握 270°"
        };
        static const char *const k_rot_en[4] = {
            "Portrait 0°", "Rotate 90°", "Invert 180°", "Handheld 270°"
        };
        mp_shell_toast(sh, en ? k_rot_en[new_rot & 3u] : k_rot_zh[new_rot & 3u]);
    }

    /* Rotate logical gravity vector & pitch/roll into current screen coordinates */
    uint8_t rot = s->screen_rot & 3u;
    if (s->imu_valid) {
        float lx = rax, ly = ray;
        if (rot == 1u)      { lx = -ray; ly =  rax; }
        else if (rot == 2u) { lx = -rax; ly = -ray; }
        else if (rot == 3u) { lx =  ray; ly = -rax; }
        s->ax_g = lx;
        s->ay_g = ly;
        s->az_g = raz;
        s->pitch_deg = mp_atan2f(ly, mp_sqrtf(lx * lx + raz * raz)) * (180.0f / 3.14159265f);
        s->roll_deg  = mp_atan2f(lx, mp_sqrtf(ly * ly + raz * raz)) * (180.0f / 3.14159265f);
    }

    /* Rotate optional Joystick axes (screen-space +X right, +Y down) */
    int rjx = (int)s->raw_joy_x;
    int rjy = (int)s->raw_joy_y;
    int ljx = rjx, ljy = rjy;
    if (rot == 1u)      { ljx =  rjy; ljy = -rjx; }
    else if (rot == 2u) { ljx = -rjx; ljy = -rjy; }
    else if (rot == 3u) { ljx = -rjy; ljy =  rjx; }
    s->joy_x = (int8_t)mp_clampi(ljx, -100, 100);
    s->joy_y = (int8_t)mp_clampi(ljy, -100, 100);

    /* Smart Right-slot Interaction L/R key mapping:
     * Right slot has rotated_180=true; at rot=3 (handheld bottom grip) raw L is
     * left thumb & raw R is right thumb; at rot=1 (top shoulder) or rot=2 (180°)
     * auto-swap L<->R so visual left is always interact_key_l, XOR manual pref. */
    bool swap_lr = ((rot == 1u || rot == 2u) ? true : false) ^ (sh->store->interact_swap_lr != 0u);
    s->interact_key_l = swap_lr ? s->raw_interact_key_r : s->raw_interact_key_l;
    s->interact_key_r = swap_lr ? s->raw_interact_key_l : s->raw_interact_key_r;
    if (new_rot != cur_rot) {
        sh->prev_interact_key_l = s->interact_key_l;
        sh->prev_interact_key_r = s->interact_key_r;
    }
}

/* Adapted from Hello Mosaico factory_usb_update. Allow enumeration to
 * finish and keep host suspend distinct from a charge-only connection. */
static void update_usb_status(mp_shell_t *sh, uint32_t now)
{
    const mp_sensors_t *s = &sh->sensors;
    bool battery = s->battery_valid && !s->charging;
    if (s->usb_connected || battery) sh->usb_host_seen = s->usb_connected;
    else if (s->usb_suspended) sh->usb_host_seen = true;
    bool waiting = s->battery_valid && s->charging && !sh->usb_host_seen;
    if (waiting && !sh->usb_waiting) sh->usb_power_since = now;
    sh->usb_waiting = waiting;
    sh->usb_power_only = waiting && now - sh->usb_power_since >= 500u;
    uint8_t flags = s->usb_connected | (s->usb_suspended << 1) | (sh->usb_power_only << 2) |
                    (s->charging << 3) | (s->battery_valid << 4);
    if (flags != sh->prev_power_flags) sh->dirty = true;
    sh->prev_power_flags = flags;
}

void mp_shell_tick(mp_shell_t *sh, uint32_t now_ms, uint32_t dt_ms)
{
    if (!sh) return;
    uint32_t elapsed = sh->service_started ? now_ms - sh->service_ms : dt_ms;
    sh->service_started = true;
    sh->service_ms = now_ms;
    if (dt_ms > 200u) dt_ms = 200u;
    sh->ctx.now_ms = now_ms;
    sh->feedback_now_ms = now_ms;
    sh->ctx.lang_en = sh->store->lang_en != 0;

    if (mp_photo_save_tick(&sh->ctx)) sh->dirty = true;
    update_usb_status(sh, now_ms);

    /* 4-way IMU orientation state machine & logical sensor/key remapping */
    shell_update_orientation(sh, dt_ms);

    hold_preview(sh, now_ms);
    if (sh->motion) {
        if (now_ms - sh->motion_start >= MP_MOTION_MS) sh->motion = 0;
        sh->dirty = true;
    }
    if (sh->editing && sh->edit_drag && sh->touch.down)
        mp_editor_pointer(sh, true, sh->touch.lx, sh->touch.ly, now_ms);

    /* Long-press detection while finger is held stationary (blocked under overlays) */
    bool any_overlay = sh->notices.dialog || sh->editing || sh->bg.has_active_alert || sh->voice_expanded || sh->system_covered ||
                       sh->switcher_open || sh->settings_open || sh->cc_open;
    if (sh->touch.down && !sh->touch.moved && !sh->touch.long_fired && !sh->touch.voice_hit && !any_overlay &&
        (now_ms - sh->touch.down_ms >= 520u)) {
        sh->touch.long_fired = true;
        if (sh->view == MP_SHELL_HOME) {
            mp_home_long_press(sh, sh->touch.sx, sh->touch.sy);
        } else if (sh->view == MP_SHELL_DESKTOP) {
            mp_editor_begin(sh, sh->touch.sx, sh->touch.sy);
        } else if (sh->view == MP_SHELL_APP && !sh->app_paused && deferred_press(sh)) {
            mp_input_evt_t ev = {
                .type = MP_INP_LONG_PRESS,
                .x = sh->touch.sx, .y = sh->touch.sy, .now_ms = now_ms
            };
            dispatch_app_input(sh, &ev);
        }
    }

    /* IMU Shake & Facedown detection */
    if (sh->sensors.imu_valid) {
        float ax = sh->sensors.ax_g, ay = sh->sensors.ay_g, az = sh->sensors.az_g;
        float mag2 = ax * ax + ay * ay + az * az;
        if (mag2 > 4.84f && (now_ms - sh->last_shake_ms >= 650u)) { /* > 2.2g */
            sh->last_shake_ms = now_ms;
            if (sh->bg.has_active_alert && sh->bg.active_alert.kind == MP_ALERT_ALARM) {
                mp_bg_snooze_alarm(&sh->bg);
                mp_shell_toast(sh, sh->store->lang_en ? "Snoozed 5m" : "摇一摇贪睡 5 分钟");
                sh->dirty = true;
            } else if (!any_overlay && sh->view == MP_SHELL_APP && !sh->app_paused) {
                mp_input_evt_t ev = {.type = MP_INP_IMU_SHAKE, .now_ms = now_ms};
                dispatch_app_input(sh, &ev);
            } else if (mp_is_christmas(&sh->sensors) && !any_overlay &&
                       sh->view == MP_SHELL_HOME && !sh->notices.open && !sh->bg.has_active_alert) {
                sh->home_snow_burst_until_ms = now_ms + 2200u;
                sh->home_snow_burst_dir = (sh->sensors.roll_deg >= 0.0f) ? 1 : -1;
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_SOFT);
                sh->dirty = true;
            }
        }
        bool fd = (az < -0.78f && fabsf(ax) < 0.45f && fabsf(ay) < 0.45f);
        sh->sensors.facedown = fd;
        if (fd != sh->prev_facedown) {
            sh->prev_facedown = fd;
            if (fd && sh->store->flip_mute_on && sh->bg.has_active_alert) {
                mp_bg_dismiss_alert(&sh->bg);
            }
            if (!any_overlay && sh->view == MP_SHELL_APP && !sh->app_paused) {
                mp_input_evt_t ev = {
                    .type = fd ? MP_INP_IMU_FLIP_DOWN : MP_INP_IMU_FLIP_UP,
                    .now_ms = now_ms
                };
                dispatch_app_input(sh, &ev);
            }
        }
    }

    /* Background timers & "提醒不坑局" alert delivery */
    uint16_t active_flags = (sh->view == MP_SHELL_APP && sh->active_desc) ? sh->active_desc->flags : 0u;
    bool had_notice = sh->bg.system_notice;
    bool req_pause = false;
    mp_bg_tick(&sh->bg, sh->store, &sh->sensors, elapsed, active_flags, &req_pause);
    mp_notify_tick(&sh->ctx, active_flags, &req_pause);
    mp_notifications_tick(sh);
    mp_services_tick(&sh->ctx, !any_overlay && !sh->app_paused && sh->view == MP_SHELL_APP ?
                     sh->active_app : MP_APP_NONE);
    if (!had_notice && sh->bg.system_notice) {
        mp_shell_cancel_touch(sh);
        if (sh->view == MP_SHELL_AOD) sh->view = sh->prev_view;
        if (sh->active_desc && (sh->active_desc->flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT))
            sh->app_paused = true;
    }
    if (sh->bg.save_pending && sh->ctx.request_save) {
        sh->bg.save_pending = false;
        sh->ctx.request_save(&sh->ctx);
    }
    if (sh->bg.timer_error) {
        mp_shell_toast(sh, sh->ctx.lang_en ? "Timer unavailable" : "倒计时暂不可用");
        sh->bg.timer_error = false;
    }
    if (sh->bg.has_active_alert && sh->shown_alert != sh->bg.alert_serial) {
        sh->shown_alert = sh->bg.alert_serial;
        mp_shell_cancel_touch(sh);
        if (sh->view == MP_SHELL_AOD) sh->view = sh->prev_view;
        if (sh->bg.active_alert.kind == MP_ALERT_ECHO) {
            int slot = sh->bg.active_alert.slot;
            if (slot < 0 || slot >= MP_ECHO_SLOTS || !mp_hw_echo_ensure_loaded(&sh->audio, slot)) {
                snprintf(sh->bg.active_alert.detail, sizeof(sh->bg.active_alert.detail), "%s",
                         sh->ctx.lang_en ? "Recording unavailable" : "录音暂不可用");
            }
        }
        if (req_pause || (sh->active_desc && (sh->active_desc->flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT)))
            sh->app_paused = true;
        shell_stop_continuous_hw(sh);
        if (sh->ctx.haptic && sh->store->haptics_on) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_ALERT);
        if (!sh->store->muted && sh->bg.active_alert.kind != MP_ALERT_BATTERY)
            mp_audio_sfx(&sh->audio, MP_SFX_ALERT);
        sh->dirty = true;
    }

    /* Dynamic expansion module hot-plug notifications, hinge flip auto-launch,
     * and Interaction subboard mechanical side key rising edges. */
    if (!sh->subboard_state_inited) {
        sh->subboard_state_inited = true;
        sh->prev_cam_ready = sh->sensors.camera_ready;
        sh->prev_cam_wrong_slot = sh->sensors.camera_wrong_slot;
        sh->prev_interact_ready = sh->sensors.interact_ready;
        sh->prev_interact_key_l = sh->sensors.interact_key_l;
        sh->prev_interact_key_r = sh->sensors.interact_key_r;
    } else {
        bool en = sh->store->lang_en != 0;
        if (sh->sensors.camera_ready != sh->prev_cam_ready) {
            sh->prev_cam_ready = sh->sensors.camera_ready;
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            mp_shell_toast(sh, sh->sensors.camera_ready
                ? (en ? "Camera attached" : "相机模块已接入")
                : (en ? "Camera detached" : "相机模块已拔出"));
            sh->dirty = true;
        }
        if (sh->sensors.camera_wrong_slot != sh->prev_cam_wrong_slot) {
            sh->prev_cam_wrong_slot = sh->sensors.camera_wrong_slot;
            if (sh->sensors.camera_wrong_slot) {
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_ALERT);
                mp_shell_toast(sh, en ? "Move camera to LEFT slot" : "相机请插左侧插槽");
            }
            sh->dirty = true;
        }
        if (sh->sensors.interact_ready != sh->prev_interact_ready) {
            sh->prev_interact_ready = sh->sensors.interact_ready;
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            mp_shell_toast(sh, sh->sensors.interact_ready
                ? (en ? "Interact attached" : "交互模块已接入")
                : (en ? "Interact detached" : "交互模块已拔出"));
            sh->dirty = true;
        }
        if (sh->sensors.interact_key_l && !sh->prev_interact_key_l) {
            mp_shell_on_interact_key(sh, false, now_ms);
        }
        if (sh->sensors.interact_key_r && !sh->prev_interact_key_r) {
            mp_shell_on_interact_key(sh, true, now_ms);
        }
        sh->prev_interact_key_l = sh->sensors.interact_key_l;
        sh->prev_interact_key_r = sh->sensors.interact_key_r;
    }

    if (sh->sensors.camera_hinge_flip_event) {
        bool en = sh->store->lang_en != 0;
        sh->sensors.camera_hinge_flip_event = false;
        if (!any_overlay && !mp_layout_hidden(sh->store, MP_APP_CAMERA) && sh->sensors.camera_ready) {
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            if (sh->view == MP_SHELL_HOME || sh->view == MP_SHELL_DESKTOP) {
                mp_shell_open_app(sh, MP_APP_CAMERA, 0);
                mp_shell_toast(sh, en ? "Lens flipped · Camera" : "镜头翻转 · 打开相机");
            } else if (sh->view == MP_SHELL_APP && sh->active_app == MP_APP_CAMERA) {
                mp_shell_toast(sh, sh->sensors.camera_front_facing
                    ? (en ? "Selfie lens" : "前置自拍镜头")
                    : (en ? "Rear lens" : "后置主镜头"));
            }
            sh->dirty = true;
        }
    }

    /* Global ambient Lux auto-brightness (when Interaction subboard attached & enabled) */
    if (!mp_eco_on(sh->store) && sh->store->auto_lux_bri && sh->sensors.interact_ready && sh->ctx.set_brightness &&
        sh->active_app != MP_APP_LIGHT) {
        int tgt = mp_clampi(15 + (int)sh->sensors.interact_lux / 10, 15, 100);
        if (abs(tgt - (int)sh->store->brightness_pct) >= 5) {
            sh->store->brightness_pct = (uint8_t)tgt;
            sh->ctx.set_brightness(&sh->ctx, (uint8_t)tgt);
        }
    }

    /* Sync background white noise sleep fade to audio synth */
    if (sh->bg.noise_playing && !sh->bg.has_active_alert && !sh->bg.system_notice &&
        (!sh->voice_overlay_open || sh->sensors.voice_status == 3)) {
        float fade = 1.0f;
        if (sh->bg.noise_total_ms && sh->bg.noise_rem_ms < 60000u) fade = (float)sh->bg.noise_rem_ms / 60000.0f;
        mp_audio_set_noise(&sh->audio, true,
                           (mp_noise_kind_t)sh->store->noise_layer_a, sh->store->noise_mix_a,
                           (mp_noise_kind_t)sh->store->noise_layer_b, sh->store->noise_mix_b, fade);
    } else if (mp_audio_is_noise_on(&sh->audio)) {
        mp_audio_set_noise(&sh->audio, false, 0, 0, 0, 0, 0.0f);
    }

    /* Run DSP analysis when active app requests microphone (YIN only for pitch apps) */
    if (mp_shell_needs_mic(sh)) {
        sh->dsp.a4_hz = sh->store->octave_a4_hz;
        bool need_yin = (sh->active_app == MP_APP_TUNER || sh->active_app == MP_APP_SCOPE);
        mp_dsp_analyze_ex(&sh->dsp, need_yin);
    }

    /* Tick active Settings overlay (3s hold-to-reset & Wi-Fi scan animation) */
    if (sh->settings_open) {
        mp_settings_tick(&sh->ctx, &sh->settings_ui, dt_ms);
        if (sh->settings_ui.reset_holding || sh->settings_ui.wifi_scanning) sh->dirty = true;
    }

    /* Tick active application */
    if (!any_overlay && !sh->bg.has_active_alert && !sh->touch.sys_gesture && sh->view == MP_SHELL_APP && sh->active_desc && sh->active_desc->on_tick && !sh->app_paused) {
        sh->ctx.foreground_ms += elapsed;
        sh->active_desc->on_tick(&sh->ctx, sh->app_arena, dt_ms);
        sh->dirty = true;
    }

    /* Dismiss a completed turn after a short reading interval. */
    if (sh->voice_overlay_open && sh->sensors.voice_status == 3 &&
        !sh->voice_expanded && !(sh->touch.down && sh->touch.voice_hit) &&
        (now_ms - sh->voice_overlay_ms >= 2000u)) {
        sh->voice_overlay_open = false;
        sh->dirty = true;
    }

    /* Toast expiry */
    if (sh->toast_msg[0] && (int32_t)(now_ms - sh->toast_until_ms) >= 0) {
        sh->toast_msg[0] = '\0';
        sh->dirty = true;
    }

    /* Mark dirty on visible clock/battery/network/animation ticks so static screens avoid 30fps redraws */
    uint32_t tz_gen = mp_tz_generation();
    if (sh->sensors.second != sh->prev_render_sec ||
        sh->sensors.minute != sh->prev_render_min ||
        sh->sensors.hour != sh->prev_render_hour ||
        sh->sensors.battery_pct != sh->prev_render_batt ||
        sh->sensors.wifi_online != sh->prev_render_wifi ||
        tz_gen != sh->prev_render_tz_gen) {
        sh->prev_render_sec = sh->sensors.second;
        sh->prev_render_min = sh->sensors.minute;
        sh->prev_render_hour = sh->sensors.hour;
        sh->prev_render_batt = sh->sensors.battery_pct;
        sh->prev_render_wifi = sh->sensors.wifi_online;
        sh->prev_render_tz_gen = tz_gen;
        sh->dirty = true;
    }
    bool xmas = mp_is_christmas(&sh->sensors);
    if (xmas != sh->prev_render_xmas) {
        sh->prev_render_xmas = xmas;
        sh->last_fb_clean = false;
        sh->dirty = true;
    }
    if (xmas && sh->view == MP_SHELL_HOME && !sh->cc_open && !sh->settings_open &&
        !sh->switcher_open && !sh->editing && !sh->notices.open && !sh->system_covered) {
        float burst = 0.0f;
        int32_t rem = (int32_t)(sh->home_snow_burst_until_ms - now_ms);
        if (sh->home_snow_burst_until_ms != 0u && rem > 0) {
            burst = mp_clampf((float)rem * (1.0f / 2200.0f), 0.0f, 1.0f);
            burst = burst * (2.0f - burst);
            sh->home_snow_boost_ms += (uint32_t)((float)dt_ms * burst * 3.8f);
        }
        float wind_px_s = 10.0f;
        if (sh->sensors.imu_valid) {
            float roll = mp_clampf(sh->sensors.roll_deg, -35.0f, 35.0f);
            wind_px_s = 10.0f + roll * 1.4f;
        }
        if (burst > 0.0f) {
            float dir = (sh->home_snow_burst_dir < 0) ? -1.0f : 1.0f;
            wind_px_s += dir * burst * 68.0f;
        }
        sh->home_snow_drift += wind_px_s * ((float)dt_ms * 0.001f);
        while (sh->home_snow_drift >= 992.0f) sh->home_snow_drift -= 992.0f;
        while (sh->home_snow_drift < 0.0f) sh->home_snow_drift += 992.0f;
        sh->dirty = true;
    }
    if (sh->voice_overlay_open || sh->bg.has_active_alert || fabsf(sh->page_anim_offset) > 0.1f) {
        sh->dirty = true;
    }
}

static void render_aod(mp_shell_t *sh, mp_canvas_t *fb)
{
    const mp_sensors_t *s = &sh->sensors;
    mp_canvas_clear(fb, MP_C_BG);
    /* Subtle pixel-shift anti-burn-in offset */
    int ox = (int)(s->minute % 5u) * 3 - 6;
    int oy = (int)((s->minute / 5u) % 3u) * 3 - 3;
    char hm[16];
    snprintf(hm, sizeof(hm), "%02u:%02u", (unsigned)s->hour, (unsigned)s->minute);
    mp_font_draw_aligned(fb, MP_FONT_DISP_80, ox, 184 + oy, MP_LCD_W, MP_ALIGN_CENTER,
                         hm, MP_C_GRAY4, 210);
    mp_gfx_fill_circle(fb, 240.0f + (float)ox, 286.0f + (float)oy, 4.0f, MP_C_ORANGE, 200);
    char dt[32];
    snprintf(dt, sizeof(dt), "%02u/%02u  %u%%", (unsigned)s->month, (unsigned)s->day, (unsigned)s->battery_pct);
    mp_font_draw_aligned(fb, MP_FONT_SM, ox, 304 + oy, MP_LCD_W, MP_ALIGN_CENTER, dt, MP_C_GRAY5, 255);
}

void mp_shell_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    if (!sh || !fb) return;
    sh->voice_calibrating = false;

    if (sh->view == MP_SHELL_AOD) {
        render_aod(sh, fb);
        sh->last_fb_clean = false;
        sh->dirty = false;
        return;
    }
    if (sh->lock_active && !sh->bg.has_active_alert) {
        lock_render(sh, fb);
        sh->last_fb_clean = false;
        sh->dirty = false;
        return;
    }

    bool xmas = mp_is_christmas(&sh->sensors);
    bool clean_app_frame = false;
    bool full_size = fb->width == MP_LCD_W && fb->height == MP_LCD_H;
    bool same_buffer = full_size && sh->last_fb_clean && sh->last_fb_pixels == fb->pixels;
    bool same_list = same_buffer && sh->last_fb_en == (sh->store->lang_en != 0) &&
                     sh->last_fb_xmas == xmas;
    mp_icons_set_christmas(xmas);
    uint8_t frame_app = sh->active_app;
    if (sh->switcher_open || (sh->touch.down && sh->touch.hold_ready)) {
        mp_switcher_render(sh, fb);
    } else if (sh->editing) {
        mp_editor_render(sh, fb);
    } else if (sh->settings_open) {
        mp_settings_ui_t *ui = &sh->settings_ui;
        frame_app = MP_APP_SETTINGS;
        clean_app_frame = (ui->page == MP_SET_PAGE_ROOT && ui->pressed_idx < 0) ||
                          ui->page == MP_SET_PAGE_NOTIFICATIONS;
        fb->preserved = clean_app_frame && same_list && sh->last_fb_app == frame_app &&
                        ui->frame_page == ui->page;
        mp_settings_render(&sh->ctx, ui, fb);
        fb->preserved = false;
        ui->frame_page = ui->page;
        sh->list_scroll = ui->scroll_y;
    } else if (sh->cc_open || sh->motion == 3 || sh->touch.sys_gesture == 2) {
        mp_motion_render(sh, fb);
    } else if (sh->view == MP_SHELL_HOME) {
        mp_home_render(sh, fb);
    } else if (sh->view == MP_SHELL_DESKTOP) {
        frame_app = MP_APP_NONE;
        clean_app_frame = sh->store->desktop_list_mode != 0;
        fb->preserved = clean_app_frame && same_list && sh->last_fb_app == frame_app;
        mp_desktop_render(sh, fb, sh->page_anim_offset);
        fb->preserved = false;
        sh->list_scroll = sh->desktop_list_scroll;
    } else if (sh->view == MP_SHELL_APP && sh->active_desc && sh->active_desc->on_render) {
        fb->preserved = same_buffer && sh->last_fb_app == sh->active_app;
        sh->active_desc->on_render(&sh->ctx, sh->app_arena, fb);
        fb->preserved = false;
        mp_session_capture(sh, fb);
        if (sh->app_paused) {
            mp_ui_pause_sheet(fb, sh->store->lang_en ? sh->active_desc->name_en : sh->active_desc->name_zh,
                              sh->store->lang_en != 0);
        } else {
            clean_app_frame = true;
        }
    } else {
        mp_canvas_clear(fb, MP_C_BG);
    }

    bool overlay_drawn = false;
    if (!sh->cc_open && !sh->switcher_open && !sh->touch.hold_ready && !sh->settings_open &&
        (sh->motion == 1 || sh->touch.sys_gesture == 3)) {
        mp_motion_render(sh, fb);
        overlay_drawn = true;
    }
    if (sh->voice_overlay_open && !sh->bg.has_active_alert && !sh->notices.open && !sh->notices.dialog) {
        mp_voice_overlay_render(sh, fb);
        overlay_drawn = true;
    }
    mp_notifications_render(sh, fb);
    if (sh->notices.open || sh->notices.dialog || sh->notices.clear ||
        sh->bg.notifications.banner != 0u || sh->bg.has_active_alert) {
        overlay_drawn = true;
    }
    if (!sh->bg.system_notice && sh->bg.has_active_alert && sh->bg.active_alert.kind != MP_ALERT_BATTERY) {
        mp_ui_alert_banner(fb, sh->bg.active_alert.title, sh->bg.active_alert.detail,
                           sh->bg.active_alert.kind == MP_ALERT_ECHO, sh->ctx.lang_en);
        overlay_drawn = true;
    }
    if (sh->home_bar_alpha > 0) {
        mp_ui_home_indicator(fb, sh->home_bar_alpha);
        overlay_drawn = true;
    }
    if (sh->toast_msg[0] && !sh->bg.has_active_alert && !sh->notices.open && !sh->notices.dialog && !sh->bg.system_notice) {
        mp_ui_toast(fb, sh->toast_msg, sh->view == MP_SHELL_APP);
        overlay_drawn = true;
    }
    mp_icons_set_christmas(false);
    sh->last_fb_clean = full_size && clean_app_frame && !overlay_drawn;
    if (sh->last_fb_clean) {
        sh->last_fb_pixels = fb->pixels;
        sh->last_fb_app = frame_app;
        sh->last_fb_en = sh->store->lang_en != 0;
        sh->last_fb_xmas = xmas;
    }
    sh->dirty = false;
}
