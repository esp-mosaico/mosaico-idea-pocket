// SPDX-License-Identifier: Apache-2.0
/**
 * Persisted product state blob (<= 4096 bytes for mosaico_board_product_state_t).
 */
#pragma once

#define MP_SLEEP_2_MIN 6u /* New choice appended to preserve stored option numbers. */

#include "mp_app.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_STORE_MAGIC   0x4D504B31u /* "MPK1" */
#define MP_STORE_VERSION 5u
#define MP_LAYOUT_SLOTS (MP_APP_LIMIT + 3)
#define MP_EXTRA_SLOTS (MP_APP_LIMIT - MP_APP_COUNT)
#define MP_REMINDER_SLOTS 8
#define MP_APP_DATA_BYTES 16
#define MP_MAG_TAG_MAX 6u
#define MP_MAG_ICON_COUNT 8u

typedef struct {
    uint8_t valid;         /* 0=empty, 1=learned */
    uint8_t icon_id;       /* 0..7 preset label/icon */
    uint8_t mask;          /* 6-bit mask of valid baseline-referenced axes */
    uint8_t sat_mask;      /* 6-bit mask of newly-saturated axes */
    uint8_t unclip_mask;   /* 6-bit mask of chassis-clipped axes pulled into range */
    uint8_t reserved0;
    uint16_t tol_ut;       /* adaptive capture tolerance radius (µT) */
    int16_t vec[6];        /* 6-axis ΔB in µT: [Lx, Ly, Lz, Rx, Ry, Rz] */
    uint16_t hits;         /* total recognition count */
    uint16_t reserved1;
} mp_mag_tag_t;

_Static_assert(sizeof(mp_mag_tag_t) == 24u, "mp_mag_tag_t layout must stay 24 bytes");

typedef struct {
    uint32_t epoch;
    uint16_t key;
    uint8_t app, tab;
    char title[48];
} mp_reminder_t;

typedef struct {
    uint8_t hour;
    uint8_t minute;
    uint8_t enabled;
    uint8_t repeat_mask; /* bit 0=Sun..6=Sat, 0x7F=daily */
} mp_alarm_cfg_t;

typedef struct {
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t used;
    char label[20];
} mp_countdown_cfg_t;

typedef struct {
    char name[16];
    uint8_t count;
    uint16_t min_val;
    uint16_t max_val;
    uint8_t allow_dup;
    uint8_t sort_asc;
    uint8_t second_seg;
} mp_lucky_preset_t;

typedef struct {
    uint8_t sets;
    uint8_t reps;       /* reps or seconds for plank/wall-sit */
    uint8_t rest_sec;
    uint8_t done_today;
} mp_workout_ex_t;

typedef struct {
    uint8_t valid;
    uint8_t hour;
    uint8_t minute;
    uint8_t repeat_daily;
    uint16_t duration_ds; /* tenths of seconds */
    uint8_t pitch_mode;   /* 0=normal, 1=chipmunk, 2=radio */
    uint8_t reserved;
    char label[16];
} mp_echo_meta_t;

typedef struct {
    uint32_t rgb888;
    char name[16];
} mp_color_swatch_t;

typedef struct mp_store {
    uint32_t magic;
    uint16_t version;
    uint16_t size;

    /* System preferences */
    uint8_t lang_en;
    uint8_t watch_skin;         /* mp_watch_skin_t */
    uint8_t desktop_list_mode;  /* 0=3x2 medallions, 1=100px list */
    uint8_t brightness_pct;     /* 5..100 */
    uint8_t volume_pct;         /* 0..100 */
    uint8_t muted;
    uint8_t haptics_on;
    uint8_t flip_mute_on;
    uint8_t aod_enabled;
    uint8_t dnd_enabled;
    uint8_t dnd_start_hr;       /* default 23 */
    uint8_t dnd_end_hr;         /* default 8 */
    uint8_t auto_lux_bri;
    uint8_t home_quick[3];      /* 3 pinned circular apps on Home */
    uint32_t last_epoch_s;      /* offline clock checkpoint */

    /* Alarms & World Cities */
    mp_alarm_cfg_t alarms[2];
    uint8_t world_cities[3];    /* indices into city table */

    /* Countdown bookmarks */
    mp_countdown_cfg_t countdowns[MP_COUNTDOWN_MAX];

    /* Focus / Wellness / Habits */
    uint8_t pomo_focus_min;
    uint8_t pomo_short_min;
    uint8_t pomo_long_min;
    uint8_t eye_rest_on;
    uint8_t sit_remind_min;     /* 0=off, 30/45/60/90 */
    uint8_t water_remind_min;   /* 0=off, 30/45/60/90/120 */
    uint8_t water_cups_today;
    uint8_t water_goal_cups;
    uint32_t habit_bits[MP_HABIT_COUNT]; /* 28-day rolling bitmask */
    char habit_names[MP_HABIT_COUNT][16];

    /* Noise mixer */
    uint8_t noise_layer_a;      /* 0..4 */
    uint8_t noise_layer_b;      /* 0..4 */
    uint8_t noise_mix_a;        /* 0..100 */
    uint8_t noise_mix_b;        /* 0..100 */
    uint8_t noise_timer_min;    /* 15..90 */

    /* Scoreboard & Counters */
    int32_t counters[4];

    /* Workout */
    mp_workout_ex_t workout[10];
    uint16_t workout_7d[7];
    uint16_t interval_work_s;
    uint16_t interval_rest_s;
    uint8_t interval_rounds;

    /* Lucky 11 presets */
    mp_lucky_preset_t lucky_presets[11];

    /* Echo 8 voice reminder slots */
    mp_echo_meta_t echo_slots[MP_ECHO_SLOTS];

    /* Saved color swatches from Camera Color Picker */
    mp_color_swatch_t swatches[MP_SWATCH_MAX];
    uint8_t swatch_count;

    /* Plant */
    uint8_t plant_stage;        /* 0..3 */
    uint16_t plant_xp;
    uint32_t plant_last_water_s;
    uint32_t plant_last_sun_s;

    /* OCTAVE Music settings & records */
    uint16_t octave_a4_hz;      /* 415..446, default 440 */
    uint8_t octave_instr;       /* 0=guitar, 1=ukulele */
    uint8_t octave_left_hand;
    uint8_t octave_note_spell;  /* 0=auto, 1=sharp, 2=flat */
    uint8_t octave_hold_hist[12];
    uint8_t octave_hold_count;
    uint8_t octave_range_lo;    /* MIDI note */
    uint8_t octave_range_hi;    /* MIDI note */
    uint8_t octave_ear_level[5];
    uint16_t octave_beat_bpm;

    /* Morse */
    uint8_t morse_koch_level;   /* 2..40 */
    uint8_t morse_wpm;          /* 8..28 */

    /* Games high scores & progress */
    uint32_t best_neon_rain;
    uint32_t best_copycat;
    uint32_t best_hop;
    uint32_t best_stack;
    uint32_t best_blocks;
    uint32_t best_bricks;
    uint32_t best_runner;
    uint16_t best_react_vis_ms;
    uint16_t best_react_aud_ms;
    uint16_t best_react_hap_ms;
    uint16_t pointwork_cleared_mask; /* 12-bit mask for 12 levels */
    uint32_t cipher_daily_date;      /* YYYYMMDD */
    uint8_t cipher_daily_tries;

    /* Sentry log counter */
    uint32_t sentry_events_total;
    uint32_t sentry_last_epoch_s;

    /* Custom IR code (user programmable via portal) */
    uint16_t ir_custom_addr;
    uint16_t ir_custom_cmd;

    /* Daily rollover marker (YYYYMMDD) for habits/water/workout */
    uint32_t last_ymd;

    /* System Settings sync (aligned with mosaico-idea-sdk & Vibe Mode) */
    uint8_t ui_sounds_on;       /* 0/1: system UI audio cues */
    uint8_t idle_sleep_opt;     /* 0=Never, 1=1m, 2=5m, 3=10m, 4=15m, 5=30m, 6=2m */

    /* 4-way IMU screen orientation & right-slot Interaction key mapping */
    uint8_t auto_rotate_on;     /* 0/1: IMU 4-way auto-rotate (default 0) */
    uint8_t screen_rot_lock;    /* 0..3: 0=0°, 1=90° CCW, 2=180°, 3=270°/90° CW */
    uint8_t interact_swap_lr;   /* 0/1: manual L<->R key swap (default 0) */
    /* V2. Locations 0..35 are page slots, 36..38 are Dock slots. */
    uint8_t desktop[MP_APP_COUNT];
    uint8_t removed_from[MP_APP_COUNT];
    /* V3 garden. Align past the V2 tail padding. */
    uint32_t flower_album;
    uint8_t flower_seed; /* 1..10, zero until first care */
    uint16_t fish_meals[10]; /* Stable individual slots across all tank styles */
    /* V4. Keep the aligned V3 tail and its 36-slot arrays intact. */
    uint32_t app_keys[MP_EXTRA_SLOTS];
    uint8_t extra_desktop[MP_EXTRA_SLOTS], extra_removed[MP_EXTRA_SLOTS];
    uint8_t notify_mode[MP_APP_LIMIT];
    mp_reminder_t reminders[MP_REMINDER_SLOTS];
    uint8_t app_data[MP_APP_LIMIT][MP_APP_DATA_BYTES];
    /* V5: 6-axis dual-BMM150 learned magnetic object fingerprints (144 B). */
    mp_mag_tag_t mag_tags[MP_MAG_TAG_MAX];
} mp_store_t;

/* Settings owns byte 0 (eco_on), bytes 1..5 (timezone, mp_tz.h), and bytes 6..15 (privacy).
 * Privacy layout: byte 6 = flags (bit0 pin_on, bit1 hide_loc, bit2 lock_on_boot),
 * bytes 7..10 = salt, bytes 11..14 = salted PIN hash, byte 15 = reserved. */
#define MP_PRIV_FLAG_PIN_ON       (1u << 0)
#define MP_PRIV_FLAG_HIDE_LOC     (1u << 1)
#define MP_PRIV_FLAG_LOCK_ON_BOOT (1u << 2)

static inline bool mp_privacy_pin_on(const mp_store_t *s)
{
    return s && (s->app_data[MP_APP_SETTINGS][6] & MP_PRIV_FLAG_PIN_ON) != 0u;
}

static inline bool mp_privacy_hide_location(const mp_store_t *s)
{
    return s && (s->app_data[MP_APP_SETTINGS][6] & MP_PRIV_FLAG_HIDE_LOC) != 0u;
}

static inline bool mp_privacy_lock_on_boot(const mp_store_t *s)
{
    return s && (s->app_data[MP_APP_SETTINGS][6] & (MP_PRIV_FLAG_PIN_ON | MP_PRIV_FLAG_LOCK_ON_BOOT)) ==
                    (MP_PRIV_FLAG_PIN_ON | MP_PRIV_FLAG_LOCK_ON_BOOT);
}

static inline void mp_privacy_set_hide_location(mp_store_t *s, bool on)
{
    if (!s) return;
    if (on) s->app_data[MP_APP_SETTINGS][6] |= MP_PRIV_FLAG_HIDE_LOC;
    else s->app_data[MP_APP_SETTINGS][6] &= (uint8_t)~MP_PRIV_FLAG_HIDE_LOC;
}

static inline void mp_privacy_set_lock_on_boot(mp_store_t *s, bool on)
{
    if (!s) return;
    if (on) s->app_data[MP_APP_SETTINGS][6] |= MP_PRIV_FLAG_LOCK_ON_BOOT;
    else s->app_data[MP_APP_SETTINGS][6] &= (uint8_t)~MP_PRIV_FLAG_LOCK_ON_BOOT;
}

void mp_privacy_set_pin(mp_store_t *s, const char pin[4], uint32_t salt);
void mp_privacy_clear_pin(mp_store_t *s);
bool mp_privacy_verify_pin(const mp_store_t *s, const char pin[4]);

/* Settings owns byte 0 (eco_on) and bytes 1..5 (timezone, see mp_tz.h) of V4 app preferences. */
static inline bool mp_eco_on(const mp_store_t *s)
{
    return s && s->app_data[MP_APP_SETTINGS][0] == 1u;
}

static inline uint8_t mp_display_output(const mp_store_t *s, uint8_t pct)
{
    return mp_eco_on(s) && pct > 30u ? 30u : pct;
}

bool mp_store_import_v4(mp_store_t *dst, const void *data, size_t bytes);
bool mp_store_import_v3(mp_store_t *dst, const void *data, size_t bytes);
int mp_layout_pages(const mp_store_t *s);
bool mp_app_read(const mp_ctx_t *ctx, mp_app_id_t id, void *value, size_t size);
bool mp_app_save(mp_ctx_t *ctx, mp_app_id_t id, const void *value, size_t size);

int mp_layout_category(mp_app_id_t id);
void mp_layout_repair(mp_store_t *s);
void mp_layout_init(mp_store_t *s);
bool mp_layout_move(mp_store_t *s, unsigned from, unsigned to);
bool mp_layout_remove(mp_store_t *s, unsigned id);
bool mp_layout_restore(mp_store_t *s, unsigned id);
int mp_layout_find(const mp_store_t *s, unsigned id);
uint8_t mp_layout_at(const mp_store_t *s, unsigned pos);
uint8_t mp_layout_nth(const mp_store_t *s, unsigned n, bool removed);
unsigned mp_layout_count(const mp_store_t *s, bool removed);
bool mp_store_import_v2(mp_store_t *dst, const void *data, size_t bytes);
bool mp_store_import_v1(mp_store_t *dst, const void *data, size_t bytes);
static inline bool mp_layout_hidden(const mp_store_t *s, unsigned id)
{
    return id < MP_APP_LIMIT && mp_app_get(id) &&
           (id < MP_APP_COUNT ? s->removed_from[id] : s->extra_removed[id - MP_APP_COUNT]) < MP_LAYOUT_SLOTS;
}

_Static_assert(sizeof(mp_store_t) <= 4096u, "mp_store_t must fit MOSAICO_BOARD_PRODUCT_STATE_MAX_BYTES");

void mp_store_defaults(mp_store_t *s);
bool mp_store_validate(const void *data, size_t size, void *user_ctx);
void mp_store_sanitize(mp_store_t *s);

#ifdef __cplusplus
}
#endif
