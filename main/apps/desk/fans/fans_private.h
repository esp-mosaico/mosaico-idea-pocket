// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mp_bg.h"
#include "mp_ui.h"

#include "mp_compact_ui.h"

#define B_FANS_DIGITS           10u
#define B_FANS_FLIP_MS          440u
#define B_FANS_CARRY_MS         44u

/* Trend chart geometry */
#define BF_PLOT_L               24
#define BF_PLOT_R               456
#define BF_PLOT_T               164
#define BF_PLOT_B               360

typedef enum {
    BF_TAB_HOME = 0,
    BF_TAB_TREND,
    BF_TAB_ACCOUNT,
    BF_TAB_UID,
} bf_tab_t;

typedef enum {
    B_FANS_GROWTH_SINGLE = 0,
    B_FANS_GROWTH_SMALL,
    B_FANS_GROWTH_BURST,
    B_FANS_GROWTH_SURGE,
} b_fans_growth_tier_t;

typedef struct {
    char before;
    char after;
    uint32_t elapsed_ms;
    bool changing;
} b_fans_digit_t;

typedef struct {
    unsigned first;
    unsigned last;
    uint32_t first_day;
    uint32_t last_day;
    uint64_t low;
    uint64_t high;
} b_fans_chart_range_t;

typedef struct {
    const mp_fans_account_t *data;
    uint64_t seen_at_s;
    char edit_uid[B_FANS_UID_DIGITS + 1];
    uint64_t count;
    uint64_t displayed;
    uint64_t flip_from;
    uint64_t flip_to;
    uint64_t queued_target;
    uint64_t growth;
    uint32_t flip_ms;
    uint32_t celebration_ms;
    uint32_t celebration_duration_ms;
    b_fans_growth_tier_t growth_tier;
    unsigned trend_days;
    uint32_t inspected_day;
    uint32_t comparison_anchor_day;
    bool trend_inspecting;
    bool trend_comparing;
    bool baseline;
    bool flipping;
    bool queued;
    bool reduced_motion;
} b_fans_model_t;

typedef struct {
    const char *name_zh;
    const char *name_en;
} bf_preset_t;

static const bf_preset_t k_presets[BF_PRESET_COUNT] = {
    {"乐鑫信息科技", "Espressif"},
    {"ESP_Friends", "ESP_Friends"},
};

enum {
    BF_ACCOUNT_TOP = 64,
    BF_ACCOUNT_BOTTOM = 420,
    BF_ACCOUNT_ROW_H = (BF_ACCOUNT_BOTTOM - BF_ACCOUNT_TOP) / (BF_PRESET_COUNT + 1),
    BF_CUSTOM_Y = BF_ACCOUNT_TOP + BF_PRESET_COUNT * BF_ACCOUNT_ROW_H,
};

typedef struct {
    uint8_t tab;
    int16_t press_x, press_y;
    uint8_t preset_idx;
    bool uid_replace_on_type;
    bool chart_drag;
    bool chart_drag_block_swipe;
    mp_fans_service_t *service;
    uint32_t anim_ms;
    uint16_t flap_click_mask;
    b_fans_model_t accounts[BF_SLOTS];
} bfans_state_t;

_Static_assert(sizeof(bfans_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "bfans_state_t must fit MP_APP_STATE_ARENA_BYTES");

static inline const char *bf_account_label(const bfans_state_t *st, bool en)
{
    if (st->preset_idx == BF_CUSTOM_UID) return en ? "Custom UID" : "自定义账号";
    const bf_preset_t *preset = &k_presets[st->preset_idx];
    return en ? preset->name_en : preset->name_zh;
}

static const mp_box_t bf_trend_action = {24, 422, 210, 48};
static const mp_box_t bf_account_action = {246, 422, 210, 48};
static const mp_box_t bf_uid_field = {24, 100, 432, 54};

static inline mp_box_t bf_key(int index)
{
    return (mp_box_t){24 + index % 3 * 148, 170 + index / 3 * 68, 136, 60};
}

/* Only the controller writes the animation and selection state. */
unsigned b_fans_digit_count(const b_fans_model_t *m);
b_fans_digit_t b_fans_digit(const b_fans_model_t *m, unsigned from_right);
bool b_fans_delta(const b_fans_model_t *m, unsigned days, int64_t *delta);
bool b_fans_today_delta(const b_fans_model_t *m, int64_t *delta);
bool b_fans_chart_range(const b_fans_model_t *m, unsigned days, b_fans_chart_range_t *range);
const b_fans_day_t *b_fans_inspected_day(const b_fans_model_t *m);
bool b_fans_comparison(const b_fans_model_t *m,
                       const b_fans_day_t **earlier, const b_fans_day_t **later);
void bf_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
void bf_view_acquire(void);
void bf_view_release(void);
