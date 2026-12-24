// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mp_bg.h"
#include "mp_ui.h"

#include "mp_compact_ui.h"

#define CLK_PI_F            3.14159265f
#define CLK_HALF_PI_F       1.57079633f
#define CLK_FLIP_DUR_MS     180u

/* Split-Flap Hero Plate Geometry (Tab 0) */
#define FLAP_Y              112
#define FLAP_H              140
#define FLAP_W              186
#define FLAP_HR_X           28
#define FLAP_MIN_X          266
#define FLAP_HINGE_Y        (FLAP_Y + FLAP_H / 2)

/* Rotary Timer Dial Geometry (Tab 2) */
#define TIMER_CX            240
#define TIMER_CY            172

/* Only a clean, preserved frame can reuse these exact inputs. The three
 * views sharing storage are distinguished by painted_tab. */
typedef struct {
    mp_alarm_cfg_t alarms[2];
    uint8_t hour, minute, weekday, selected;
} clock_alarm_key_t;

typedef struct {
    int16_t tz_off_min;
    int16_t scrub_offset_min;
    uint8_t hour, minute, cities[3], extra, tz_idx, scrub_active;
} clock_world_key_t;

_Static_assert(sizeof(clock_world_key_t) == 12u, "clock_world_key_t has no hidden padding");

typedef struct {
    int16_t press_x, press_y, drag_last_y, drag_accum;
    int16_t scrub_offset_min; /* World clock ±12h time-travel offset (-720..+720, 30m steps) */
    int16_t scrub_start_off;
    int16_t scrub_start_x;
    uint8_t tab;            /* 0=Alarm, 1=Stopwatch, 2=Timer, 3=World */
    uint8_t sel_alarm;      /* 0 or 1 (maps to cfg->alarms[0..1]) */
    uint8_t timer_set_min;  /* 1..60, also the previous rotary dial step */
    uint8_t prev_hour, prev_min;
    uint8_t flip_hr_ms, flip_min_ms; /* Zero when idle. */
    int8_t flash_hr_dir, flash_min_dir;
    int8_t drag_plate;      /* -1=none, 0=hour, 1=minute */
    bool drag_moved, dial_dragging;
    bool world_scrubbing, world_scrub_moved, world_scrub_direct;
    uint8_t extra_city;
    uint8_t painted_tab, painted_sec;
    bool painted_en;
    union {
        clock_alarm_key_t alarm;
        clock_world_key_t world;
        struct {
            uint32_t ms, total;
            uint8_t minutes;
            bool running, paused;
        } dial;
    } painted;
} clock_state_t;

_Static_assert(CLK_FLIP_DUR_MS <= UINT8_MAX, "Flip duration must fit a byte");
_Static_assert(sizeof(clock_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "clock_state_t must fit MP_APP_STATE_ARENA_BYTES");

typedef struct {
    const char *zh;
    const char *en;
    int8_t utc_off_h;
} world_city_t;

/* Preserves original 0..11 indices so mp_store_defaults (1=Tokyo,5=London,8=NY) matches */
static const world_city_t k_cities[12] = {
    {"北京",   "Beijing",    8},
    {"东京",   "Tokyo",      9},
    {"首尔",   "Seoul",      9},
    {"新加坡", "Singapore",  8},
    {"悉尼",   "Sydney",    10},
    {"伦敦",   "London",     0},
    {"巴黎",   "Paris",      1},
    {"柏林",   "Berlin",     1},
    {"纽约",   "New York",  -5},
    {"旧金山", "San Fran",  -8},
    {"香港",   "Hong Kong",  8},
    {"台北",   "Taipei",     8},
};

static const uint16_t k_timer_presets[5] = {1u, 3u, 5u, 10u, 15u};

/* The same boxes drive rendering and hit tests. */
static const mp_box_t clk_alarm_switch = {332, MP_COMPACT_HEADER_H, 130, 64};
static const mp_box_t clk_repeat = {24, MP_COMPACT_HEADER_H, 296, 64};
static const mp_box_t clk_sw_reset = {24, 364, 136, 60};
static const mp_box_t clk_sw_lap = {172, 364, 136, 60};
static const mp_box_t clk_sw_toggle = {320, 364, 136, 60};
static const mp_box_t clk_timer_reset = {24, 360, 152, 64};
static const mp_box_t clk_timer_toggle = {188, 360, 268, 64};
static const mp_box_t clk_presets = {24, 296, 432, 54};

/* World Clock 5-row table + Braun 24h Time-Travel Scrubber geometry */
#define WORLD_ROW_Y0        54
#define WORLD_ROW_H         60
#define WORLD_SCRUB_Y0      358
#define WORLD_RULER_X0      32
#define WORLD_RULER_X1      448
#define WORLD_RULER_W       (WORLD_RULER_X1 - WORLD_RULER_X0)
#define WORLD_RULER_Y       404

static const mp_box_t clk_world_reset = {264, 357, 192, 30};

static inline mp_box_t clk_alarm_row(int index)
{
    return (mp_box_t){24, 260 + index * 56, 432, 56};
}

static inline const char *repeat_mask_label(uint8_t mask, bool en)
{
    if (mask == 0x7Fu) return en ? "Daily" : "每日";
    if (mask == 0x3Eu) return en ? "Weekdays" : "工作日";
    if (mask == 0x41u) return en ? "Weekends" : "周末";
    if (mask == 0x00u) return en ? "Once" : "单次";
    return en ? "Custom" : "自定义";
}

void clk_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
