// SPDX-License-Identifier: Apache-2.0
/**
 * Watch-grade mosaico-ui shell state machine, touch/gesture router,
 * dual physical key (AI + BOOT) controller, and 64 KiB active-app arena.
 */
#pragma once

#include "mp_app.h"
#include "mp_audio.h"
#include "mp_bg.h"
#include "mp_dsp.h"
#include "mp_store.h"
#include "mp_vibe.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_SHELL_HOME = 0,
    MP_SHELL_DESKTOP,
    MP_SHELL_APP,
    MP_SHELL_AOD,
} mp_shell_view_t;

typedef struct {
    bool active;
    bool down;
    int16_t sx, sy;
    int16_t lx, ly;
    uint32_t down_ms;
    uint32_t last_tap_ms;
    int16_t last_tap_x, last_tap_y;
    bool has_last_tap;
    bool moved;
    bool long_fired;
    /* System edge gesture lock: 0=none, 1=back_left, 2=cc_top, 3=exit_bottom, 4=page_h, 5=quick_switch */
    uint8_t sys_gesture;
    bool deferred_down, hold_ready, voice_hit, alert_hit;
    bool pinching;
    uint32_t stable_ms;
    int16_t stable_y;
    float drag_dx;
    float drag_dy;
} mp_touch_track_t;

typedef enum {
    MP_SET_PAGE_ROOT = 0,
    MP_SET_PAGE_WIFI,
    MP_SET_PAGE_WIFI_PWD,
    MP_SET_PAGE_XIAOZHI,
    MP_SET_PAGE_DISPLAY,
    MP_SET_PAGE_SOUND,
    MP_SET_PAGE_LANGUAGE,
    MP_SET_PAGE_TIMEZONE,
    MP_SET_PAGE_HARDWARE,
    MP_SET_PAGE_ABOUT,
    MP_SET_PAGE_RESET,
    MP_SET_PAGE_NOTIFICATIONS,
    MP_SET_PAGE_SHARED,
    MP_SET_PAGE_IDEAS,
    MP_SET_PAGE_HELP,
    MP_SET_PAGE_VIBE,
    MP_SET_PAGE_PREFS,
    MP_SET_PAGE_EDIT,
    MP_SET_PAGE_DETAIL,
    MP_SET_PAGE_DELETE,
    MP_SET_PAGE_GUIDE,
    MP_SET_PAGE_LICENSES,
    MP_SET_PAGE_PRIVACY,
    MP_SET_PAGE_COUNT
} mp_settings_page_t;

typedef struct {
    uint8_t  page;          /* mp_settings_page_t */
    uint8_t frame_page;
    mp_scroll_t motion;
    int16_t  scroll_y;
    int16_t  pressed_idx;   /* -1 = none */
    uint8_t  drag_slider;   /* 1 brightness, 2 volume; horizontal capture only */
    int16_t  start_x, start_y, root_scroll, shared_scroll;
    uint8_t  return_page, editor, keyboard, topic;
    int16_t  return_scroll;
    bool     reveal, waiting, info_loaded;
    int16_t  kbd_key_x, kbd_key_y, kbd_key_w, kbd_key_h;
    uint8_t  kbd_key_code;  /* 0=none, 32..126=char, 1=shift, 2=mode, 3=eye, 8=bksp, 13=submit */
    bool     kbd_down;
    uint16_t kbd_flash_ms;  /* brief pop-release hold so quick taps visibly zoom */
    mp_vibe_op_t pending;
    mp_vibe_info_t info;
    char key[MP_SHARED_KEY], draft[MP_SHARED_VALUE];
    bool     reset_armed;   /* Prevent repeated submissions during restart. */
    bool     reset_holding; /* true while holding 3s factory reset button */
    uint8_t  reset_mode;    /* mp_vibe_reset_mode_t */
    bool     reset_prompt;  /* true while reset-scope modal dialog is open */
    bool     reset_prompt_from_root; /* cancel returns to Settings root when true */
    uint32_t reset_hold_ms; /* 0..3000 ms progress */
    bool     wifi_scanning;
    uint32_t wifi_scan_ms;
    uint32_t wifi_scan_gen;
    bool     wifi_joining;
    bool     wifi_failed;
    uint8_t  wifi_sort_mode;     /* 0=A-Z (Vibe default), 1=Signal (RSSI desc) */
    bool     wifi_forget_prompt; /* Vibe Mode forget confirmation dialog open */
    char     wifi_forget_ssid[33];
    uint32_t wifi_rem_sig;       /* detects async promote/forget pool updates */
    uint32_t wifi_join_seq;
    char     wifi_target_ssid[33];
    uint8_t  tz_last_state;
    bool     tz_manual_pending;
    bool     scrolled;
    bool     pointer_down;
    uint8_t  pin_step; /* 0=menu, 1=verify current, 2=enter new, 3=confirm new, 4=verify disable */
    uint8_t  pin_len;
    char     pin_buf[4];
    char     pin_first[4];
} mp_settings_ui_t;

#define MP_RECENTS_MAX 6
#define MP_PREVIEW_SIDE 160
typedef struct {
    uint16_t *preview;
    void *state;
    uint8_t tab;
    uint32_t sampled_ms;
} mp_session_t;

typedef enum {
    MP_TASK_NONE, MP_TASK_FOCUS, MP_TASK_TIMER, MP_TASK_SW, MP_TASK_NOISE, MP_TASK_RADIO, MP_TASK_NETEASE
} mp_task_id_t;

typedef struct mp_shell {
    mp_shell_view_t view;
    mp_shell_view_t prev_view; /* for AOD wake */

    int desktop_page;          /* Current page in the visible layout. */
    float page_anim_offset;    /* smooth spring offset in px */
    int desktop_list_scroll;
    int pressed_slot;          /* -1 or 0..5 */

    /* Home hero cycle index: 0=Lunar/Date, 1=Countdown, 2=Active Timer, 3=Battery */
    uint8_t home_hero_mode;
    bool home_watch_pressed;
    bool home_regulator; /* Boot-local selection, independent of the Clock preference. */

    /* Control Center overlay (top-edge pull down only) */
    bool cc_open;
    float cc_slide_y;          /* 0=open, -480=closed */
    int cc_drag_bar;           /* 0=none, 1=volume, 2=brightness */

    struct {
        bool open, down, moved, clear, dialog, danger;
        int16_t scroll, sx, sy, start;
        mp_scroll_t motion;
        uint16_t token;
        uint32_t item;
        char title[64], detail[96];
    } notices;

    /* Vibe Mode hierarchical System Settings overlay (BOOT long-press from anywhere) */
    uint32_t feedback_now_ms, feedback_ms, feedback_count;
    int16_t feedback_travel;
    bool settings_open;
    mp_settings_ui_t settings_ui;

    /* Recent and removed apps, animations and launcher editor */
    bool switcher_open;
    mp_app_id_t recent_apps[MP_RECENTS_MAX];
    mp_session_t sessions[MP_APP_LIMIT];
    size_t session_bytes;
#ifdef ESP_PLATFORM
    /* Render start interval histogram. The final bucket also includes stalls. */
    uint16_t render_intervals[256];
    uint32_t last_render_ms;
#endif
    int card_index, card_dx, card_dy;
    bool removed_view;
    uint32_t motion_start;
    int motion_from, motion_to;
    uint8_t motion;
    mp_app_id_t motion_app;
    bool editing, edit_drag;
    int edit_pos, edit_page;
    uint32_t edit_edge_ms;
    mp_task_id_t cc_task, cc_pressed_task;
    bool voice_expanded, voice_cancelled, system_covered;
    int16_t voice_y; /* User-positioned compact captions. Zero selects the view default. */
    bool (*interrupt_voice)(void);
    uint8_t recent_count;

    /* Active application */
    mp_app_id_t active_app;
    const mp_app_desc_t *active_desc;
    bool app_paused;
    bool launched_from_home;   /* Preserve the launcher surface across app switches. */
    mp_app_id_t parents[MP_RECENTS_MAX - 1];
    uint8_t parent_count;
    uint8_t *app_arena;        /* 64 KiB PSRAM-backed active app state */
    bool arena_owned;

    /* Voice overlay (owned by product via owns_voice_ui=1) */
    bool voice_overlay_open;
    bool voice_calibrating; /* Optional foreground hint for this render only. */
    uint32_t voice_overlay_ms;
    uint32_t voice_anim_ms;

    /* Toast & Home indicator */
    char toast_msg[64];
    uint32_t toast_until_ms;
    uint8_t home_bar_alpha;

    /* Physical key state & IMU edge detection */
    bool boot_down;
    bool prev_facedown;
    uint32_t last_shake_ms;
    uint32_t last_activity_ms;

    /* Touch tracker */
    mp_touch_track_t touch;

    /* Core subsystems owned by shell */
    mp_ctx_t ctx;
    mp_store_t *store;
    mp_bg_t bg;
    uint32_t service_ms, shown_alert;
    bool service_started, ignore_contact;
    mp_dsp_t dsp;
    mp_audio_t audio;
    mp_sensors_t sensors;
    uint8_t prev_render_sec;
    uint8_t prev_render_min;
    uint8_t prev_render_hour;
    uint8_t prev_render_batt;
    bool prev_render_wifi;
    bool prev_render_xmas;
    float home_snow_drift;
    uint32_t home_snow_boost_ms;
    uint32_t home_snow_burst_until_ms;
    int8_t home_snow_burst_dir;
    uint32_t prev_render_tz_gen;
    uint8_t prev_power_flags;
    bool usb_host_seen, usb_waiting, usb_power_only;
    uint32_t usb_power_since;
    bool subboard_state_inited;
    bool prev_cam_ready;
    bool prev_cam_wrong_slot;
    bool prev_interact_ready;
    bool prev_interact_key_l;
    bool prev_interact_key_r;

    /* 4-way IMU screen orientation state machine */
    float rot_filt_ax;
    float rot_filt_ay;
    float rot_filt_az;
    bool rot_filt_inited;
    uint8_t rot_cand;
    uint16_t rot_cand_ms;

    const uint16_t *last_fb_pixels;
    int16_t list_scroll;
    uint8_t list_keys[6]; /* At most six 96px rows intersect the screen. */
    bool last_fb_clean;
    bool dirty;
    /* 4-digit PIN lock overlay (never blocks USB ESP-Iris or Recovery) */
    bool lock_active;
    uint8_t lock_len;
    uint8_t lock_fails;
    int8_t lock_pressed;
    char lock_buf[4];
    uint32_t lock_until_ms;
    uint8_t last_fb_app;  /* MP_APP_NONE identifies the desktop list. */
    bool last_fb_en;
    bool last_fb_xmas;
} mp_shell_t;

/* Session, navigation and layout helpers */
void mp_session_activate(mp_shell_t *sh, mp_app_id_t id);
void mp_session_suspend(mp_shell_t *sh);
void mp_session_forget(mp_shell_t *sh, mp_app_id_t id);
void mp_session_capture(mp_shell_t *sh, const mp_canvas_t *fb);
void mp_shell_resume_app(mp_shell_t *sh, mp_app_id_t id);
void mp_switcher_show(mp_shell_t *sh);
void mp_switcher_render(mp_shell_t *sh, mp_canvas_t *fb);
void mp_switcher_release(mp_shell_t *sh, int x, int y, int dx, int dy, bool moved);
void mp_motion_begin(mp_shell_t *sh, int kind, int from, int to);
void mp_motion_render(mp_shell_t *sh, mp_canvas_t *fb);
void mp_editor_begin(mp_shell_t *sh, int x, int y);
void mp_editor_render(mp_shell_t *sh, mp_canvas_t *fb);
void mp_editor_pointer(mp_shell_t *sh, bool down, int x, int y, uint32_t now);
uint32_t mp_shell_double_window(const mp_shell_t *sh);
void mp_shell_cancel_touch(mp_shell_t *sh);
bool mp_shell_pinch(mp_shell_t *sh, mp_input_type_t type, uint32_t scale_q16, uint32_t now_ms);
void mp_notifications_render(mp_shell_t *sh, mp_canvas_t *fb);
void mp_notifications_tick(mp_shell_t *sh);
bool mp_notifications_pointer(mp_shell_t *sh, bool down, int x, int y);
bool mp_notifications_back(mp_shell_t *sh);
void mp_shell_finish_recording(mp_shell_t *sh);
void mp_voice_end(mp_shell_t *sh);
mp_task_id_t mp_task_next(const mp_bg_t *bg, mp_task_id_t current, int step);
void mp_task_open(mp_shell_t *sh, mp_task_id_t id);
void mp_task_label(const mp_shell_t *sh, mp_task_id_t id, char *title, size_t nt, char *value, size_t nv);

/* Lifecycle */
bool mp_shell_init(mp_shell_t *sh, mp_store_t *store, uint8_t *arena_64k);
void mp_shell_deinit(mp_shell_t *sh);

/* Platform hook binding (optional; defaults are safe no-ops for tests/sim) */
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
    void (*request_save)(mp_ctx_t *));

void mp_shell_set_camera_hooks(
    mp_shell_t *sh,
    bool (*grab_frame)(mp_ctx_t *, const uint16_t **, int *, int *, uint32_t *),
    bool (*save_photo)(mp_ctx_t *, const uint16_t *, int, int, bool, char *, size_t),
    void (*set_flash)(mp_ctx_t *, bool));

void mp_shell_set_system_hooks(
    mp_shell_t *sh,
    void (*set_haptics)(mp_ctx_t *, bool),
    void (*set_ui_sounds)(mp_ctx_t *, bool),
    void (*set_idle_sleep)(mp_ctx_t *, uint8_t),
    void (*open_system_panel)(mp_ctx_t *),
    void (*wifi_scan_start)(mp_ctx_t *),
    size_t (*wifi_scan_copy)(mp_ctx_t *, char[][33], int8_t *, bool *, size_t));

void mp_shell_set_extended_hooks(
    mp_shell_t *sh,
    void (*open_voice_activation)(mp_ctx_t *),
    void (*set_language)(mp_ctx_t *, bool),
    void (*factory_reset)(mp_ctx_t *));

/* Navigation */
void mp_shell_open_app(mp_shell_t *sh, mp_app_id_t id, uint8_t tab);
void mp_shell_go_home(mp_shell_t *sh);
void mp_shell_return_to_launcher(mp_shell_t *sh);
void mp_shell_go_back(mp_shell_t *sh);
void mp_shell_open_desktop(mp_shell_t *sh, int page);
void mp_shell_set_cc(mp_shell_t *sh, bool open);
void mp_shell_open_settings(mp_shell_t *sh, uint8_t page);
void mp_shell_close_settings(mp_shell_t *sh);
void mp_shell_toast(mp_shell_t *sh, const char *msg);

/* True whenever shell is deeper than bare Home (sets framework product_modal). */
bool mp_shell_is_modal(const mp_shell_t *sh);
/* True if active app wants microphone PCM tap (Tuner/Beat/Meters/Scope/Kinetic/Echo). */
bool mp_shell_needs_mic(const mp_shell_t *sh);

/* True on local Christmas Day (Dec 25) for the seasonal hat & Home snow Easter egg. */
static inline bool mp_is_christmas(const mp_sensors_t *s)
{
    return s && s->month == 12u && s->day == 25u;
}
static inline bool mp_shell_is_christmas(const mp_shell_t *sh)
{
    return sh && mp_is_christmas(&sh->sensors);
}

/* Inputs */
void mp_shell_pointer(mp_shell_t *sh, bool down, int16_t x, int16_t y, uint32_t now_ms);
void mp_shell_on_ai_click(mp_shell_t *sh, uint32_t now_ms);
void mp_shell_on_ai_double_click(mp_shell_t *sh, uint32_t now_ms);
void mp_shell_on_boot_edge(mp_shell_t *sh, bool pressed, uint32_t now_ms);
void mp_shell_on_boot_click(mp_shell_t *sh, uint32_t now_ms);
void mp_shell_on_boot_double_click(mp_shell_t *sh, uint32_t now_ms);
void mp_shell_on_boot_hold(mp_shell_t *sh, uint32_t now_ms);
/* A text prompt has no LISTENING edge. Re-arm only when the owner accepted it. */
static inline void mp_shell_prompt_accepted(mp_shell_t *sh)
{
    if (sh) sh->voice_cancelled = false;
}

void mp_shell_on_voice_event(mp_shell_t *sh, uint8_t status, const char *text, uint32_t now_ms);
void mp_shell_on_interact_key(mp_shell_t *sh, bool is_right, uint32_t now_ms);

/* Frame loop */
void mp_shell_tick(mp_shell_t *sh, uint32_t now_ms, uint32_t dt_ms);
void mp_shell_render(mp_shell_t *sh, mp_canvas_t *fb);

/* Internal view renderers & handlers */
void mp_home_render(mp_shell_t *sh, mp_canvas_t *fb);
void mp_home_tap(mp_shell_t *sh, int x, int y);
void mp_home_long_press(mp_shell_t *sh, int x, int y);
void mp_home_toggle_face(mp_shell_t *sh);

void mp_desktop_render(mp_shell_t *sh, mp_canvas_t *fb, float offset_x);
void mp_desktop_tap(mp_shell_t *sh, int x, int y);
void mp_desktop_scroll(mp_shell_t *sh, int dy);
void mp_desktop_slot_pos(int count, int slot, int *out_cx, int *out_cy);
int mp_desktop_hit_slot(const mp_shell_t *sh, int x, int y);
int mp_desktop_page_of_app(const mp_store_t *st, mp_app_id_t id);

void mp_cc_render(mp_shell_t *sh, mp_canvas_t *fb);
bool mp_cc_pointer(mp_shell_t *sh, bool down, bool moved, int x, int y);
bool mp_cc_tap(mp_shell_t *sh, int x, int y);

int mp_voice_caption_y(const mp_shell_t *sh);
void mp_voice_overlay_render(mp_shell_t *sh, mp_canvas_t *fb);
bool mp_voice_overlay_tap(mp_shell_t *sh, int x, int y);

/* Vibe Mode hierarchical System Settings engine (shared by overlay & MP_APP_SETTINGS) */
/* Fire at most one pulse per milestone, with Vibe's 35 ms cooldown. */
void mp_shell_feedback(mp_ctx_t *ctx);
void mp_shell_detent(mp_ctx_t *ctx, int previous, int next, int step, int min, int max);
void mp_settings_init_ui(mp_settings_ui_t *ui, uint8_t initial_page);
void mp_settings_deinit(void);
bool mp_settings_back(mp_ctx_t *ctx, mp_settings_ui_t *ui);
void mp_settings_tick(mp_ctx_t *ctx, mp_settings_ui_t *ui, uint32_t dt_ms);
void mp_settings_render(mp_ctx_t *ctx, const mp_settings_ui_t *ui, mp_canvas_t *fb);
void mp_settings_pointer(mp_ctx_t *ctx, mp_settings_ui_t *ui, bool down, bool moved,
                         int x, int y, int step_dy, bool *out_close, bool *out_open_cc);

#ifdef __cplusplus
}
#endif
