// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "mp_theme.h"

enum { TEA_STEP_S = 15, TEA_MAX_S = 600, TEA_KINDS = 3 };
typedef enum { TEA_IDLE, TEA_RUNNING, TEA_PAUSED, TEA_READY } tea_phase_t;
typedef enum {
    TEA_NONE, TEA_GREEN, TEA_OOLONG, TEA_BLACK, TEA_LESS, TEA_MORE, TEA_MAIN, TEA_RESET
} tea_button_t;

typedef struct {
    tea_phase_t phase;
    unsigned kind, seconds;
    uint32_t remaining_ms;
} tea_timer_t;

typedef struct { tea_button_t pressed; } tea_view_t;

static const mp_box_t tea_buttons[] = {
    [TEA_GREEN]  = {20, 76, 138, MP_TOUCH_MIN},
    [TEA_OOLONG] = {170, 76, 140, MP_TOUCH_MIN},
    [TEA_BLACK]  = {322, 76, 138, MP_TOUCH_MIN},
    [TEA_LESS]   = {20, 188, MP_TOUCH_MIN, MP_TOUCH_MIN},
    [TEA_MORE]   = {372, 188, MP_TOUCH_MIN, MP_TOUCH_MIN},
    [TEA_MAIN]   = {20, 352, 440, MP_TOUCH_MIN},
};

const tea_timer_t *tea_timer(void);
const char *tea_name(unsigned kind, bool en);
bool tea_enabled(tea_button_t key);
void tea_apply(mp_ctx_t *ctx, tea_button_t key, uint32_t now);
void tea_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool tea_mcp(mp_ctx_t *, void *, const char *, int32_t, const char *, char *, size_t);
