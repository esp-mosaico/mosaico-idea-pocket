// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mp_bg.h"
#include "mp_ui.h"

#define FC_PI_F            3.14159265f
#define FC_TWO_PI_F        6.28318531f
#define FC_DEG2RAD_F       (FC_PI_F / 180.0f)

#define FC_DIAL_CX       240.0f
#define FC_DIAL_CY       207.0f
#define FC_DIAL_R        132.0f
#define FC_TICK_R_MAJ_IN 136.5f
#define FC_TICK_R_MIN_IN 140.0f
#define FC_TICK_R_OUT    145.5f
#define FC_BEZEL_R       147.0f

static const mp_box_t fc_reset = {28, 408, 144, 56};
static const mp_box_t fc_start = {184, 408, 268, 56};
static const mp_box_t fc_presets = {24, 356, 432, 48};
static const uint8_t k_preset_mins[4] = {15u, 25u, 45u, 60u};

typedef struct {
    uint8_t today_pomos;
    bool flip_focus_on;
    bool dial_dragging;
    bool dial_moved;
    int last_dial_min;
    mp_pomo_phase_t prev_phase;
    float pulse_phase;
    uint8_t press_id;      /* 1..4=preset, 5=left action, 6=right action */
    uint16_t press_ms;
    bool leds_valid;
    uint32_t last_leds[6];
} focus_state_t;

_Static_assert(sizeof(focus_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "focus_state_t must fit MP_APP_STATE_ARENA_BYTES");

static inline uint8_t focus_clamped_min(const mp_store_t *cfg)
{
    uint8_t m = cfg ? cfg->pomo_focus_min : 25u;
    if (m < 1u) m = 25u;
    if (m > 60u) m = 60u;
    return m;
}

void focus_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
