// SPDX-License-Identifier: Apache-2.0
#include "focus_private.h"
#include "mp_components.h"
#include "mp_audio.h"
#include "mp_theme.h"

#include <stdio.h>
#include <string.h>

/* Session-persistent daily tomato counter (resets on date rollover) */
static uint16_t s_today_pomos = 0u;
static uint32_t s_today_ymd = 0u;

static void focus_sync_daily_count(const mp_ctx_t *ctx, focus_state_t *st)
{
    if (!ctx) return;
    if (ctx->sensors && ctx->sensors->year >= 2024u &&
        ctx->sensors->month >= 1u && ctx->sensors->day >= 1u) {
        uint32_t ymd = (uint32_t)ctx->sensors->year * 10000u +
                       (uint32_t)ctx->sensors->month * 100u +
                       (uint32_t)ctx->sensors->day;
        if (s_today_ymd != 0u && ymd > s_today_ymd) {
            s_today_pomos = 0u;
        }
        s_today_ymd = ymd;
    }
    if (ctx->bg) {
        mp_pomo_phase_t ph = ctx->bg->pomo_phase;
        if (st->prev_phase == MP_POMO_FOCUS &&
            (ph == MP_POMO_SHORT_BREAK || ph == MP_POMO_LONG_BREAK)) {
            if (s_today_pomos < 99u) s_today_pomos++;
        }
        st->prev_phase = ph;

        /* Also infer completed rounds if background finished while away */
        uint16_t bg_done = 0u;
        if (ph == MP_POMO_SHORT_BREAK || ph == MP_POMO_LONG_BREAK) {
            bg_done = (uint16_t)ctx->bg->pomo_round;
        } else if (ph == MP_POMO_FOCUS && ctx->bg->pomo_round > 1u) {
            bg_done = (uint16_t)(ctx->bg->pomo_round - 1u);
        }
        if (bg_done > s_today_pomos) s_today_pomos = bg_done;
        st->today_pomos = (uint8_t)s_today_pomos;
    }
}

/* ── Rotary Dial Drag Handler (1..60 min with mechanical end-stops) ──────── */
static void focus_handle_dial_drag(mp_ctx_t *ctx, focus_state_t *st, int x, int y)
{
    mp_bg_t *bg = ctx->bg;
    mp_store_t *cfg = ctx->store;
    if (!bg || !cfg || bg->pomo_running) return;

    float dx = (float)x - FC_DIAL_CX;
    float dy = (float)y - FC_DIAL_CY;
    float r2 = dx * dx + dy * dy;
    if (r2 < 52.0f * 52.0f) return;

    float ang = mp_atan2f(dy, dx) * (180.0f / FC_PI_F) + 90.0f;
    if (ang < 0.0f) ang += 360.0f;

    int raw_min = (int)(ang / 6.0f + 0.5f);
    if (raw_min <= 0) raw_min = 60;
    if (raw_min > 60) raw_min = 60;

    /* Prevent accidental 60 <-> 1 wrap-around snap at 12 o'clock stop */
    int mins = raw_min;
    if (st->last_dial_min >= 52 && raw_min <= 8) {
        mins = 60;
    } else if (st->last_dial_min <= 8 && raw_min >= 52) {
        mins = 1;
    }

    if (mins != st->last_dial_min) {
        st->last_dial_min = mins;
        st->dial_moved = true;
        cfg->pomo_focus_min = (uint8_t)mins;
        if (bg->pomo_phase != MP_POMO_IDLE) {
            bg->pomo_phase = MP_POMO_IDLE;
            bg->pomo_rem_ms = 0u;
        }
        bool major = (mins % 5 == 0);
        if (ctx->haptic) ctx->haptic(ctx, major ? MP_HAPTIC_CLICK : MP_HAPTIC_TICK);
        mp_audio_note(ctx->audio, MP_WAVE_CLICK,
                      major ? 1240.0f : 960.0f, 360.0f, 12u, major ? 0.13f : 0.09f);
    }
}

/* ── Lifecycle ───────────────────────────────────────────────────────────── */
static void focus_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)tab;
    focus_state_t *st = (focus_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->flip_focus_on = true;
    st->last_dial_min = (int)focus_clamped_min(ctx ? ctx->store : NULL);
    st->prev_phase = (ctx && ctx->bg) ? ctx->bg->pomo_phase : MP_POMO_IDLE;
    st->pulse_phase = 0.4f;
    focus_sync_daily_count(ctx, st);
}

static void focus_exit(mp_ctx_t *ctx, void *state)
{
    focus_state_t *st = (focus_state_t *)state;
    if (st) st->leds_valid = false;
    if (ctx && ctx->set_interact_leds) {
        uint32_t off[6] = {0};
        ctx->set_interact_leds(ctx, off);
    }
}

static void focus_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    focus_state_t *st = (focus_state_t *)state;
    if (!ctx || !st) return;
    if (st->press_ms > 0u) {
        st->press_ms = (dt_ms >= st->press_ms) ? 0u : (uint16_t)(st->press_ms - dt_ms);
        if (st->press_ms == 0u) st->press_id = 0u;
    }

    float dt_s = (float)dt_ms * 0.001f;
    if (dt_s > 0.05f) dt_s = 0.05f;
    float rate = (ctx->bg && ctx->bg->pomo_running) ? 3.14f : 1.45f;
    st->pulse_phase += dt_s * rate;
    if (st->pulse_phase >= FC_TWO_PI_F) st->pulse_phase -= FC_TWO_PI_F;

    focus_sync_daily_count(ctx, st);

    /* Mirror Pomodoro progress across Right-slot Interaction 6 WS2812 LEDs */
    if (ctx->set_interact_leds && ctx->sensors && ctx->sensors->interact_ready) {
        uint32_t leds[6] = {0};
        if (ctx->bg && ctx->bg->pomo_running && ctx->bg->pomo_total_ms > 0u) {
            float done = 1.0f - (float)ctx->bg->pomo_rem_ms / (float)ctx->bg->pomo_total_ms;
            int lit = mp_clampi((int)(done * 6.0f + 0.5f), 1, 6);
            uint32_t col = (ctx->bg->pomo_phase == MP_POMO_FOCUS) ? MP_RGB_ORANGE : MP_RGB_OK;
            for (int i = 0; i < lit; ++i) leds[i] = col;
        }
        if (!st->leds_valid || memcmp(st->last_leds, leds, sizeof(leds)) != 0) {
            memcpy(st->last_leds, leds, sizeof(leds));
            st->leds_valid = true;
            ctx->set_interact_leds(ctx, leds);
        }
    }
}

static void focus_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    focus_state_t *st = (focus_state_t *)state;
    if (!ctx || !st || !ev) return;
    mp_bg_t *bg = ctx->bg;
    mp_store_t *cfg = ctx->store;
    if (!bg || !cfg) return;

    /* IMU Flip-to-Focus */
    if (ev->type == MP_INP_IMU_FLIP_DOWN && st->flip_focus_on && !bg->pomo_running) {
        if (bg->pomo_phase == MP_POMO_IDLE) mp_bg_pomo_start(bg, cfg, 0u);
        else mp_bg_pomo_toggle(bg);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        return;
    }

    /* Physical BOOT key toggles Start / Pause */
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (bg->pomo_phase == MP_POMO_IDLE) mp_bg_pomo_start(bg, cfg, 0u);
        else mp_bg_pomo_toggle(bg);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        return;
    }

    /* Direct-manipulation rotary dial drag around R=144 ring (strictly inside dial zone) */
    if (ev->type == MP_INP_DOWN) {
        /* A drag has no trailing TAP. Never swallow the next button press. */
        st->dial_moved = false;
        st->dial_dragging = false;
        if (!bg->pomo_running && ev->y >= MP_NAV_BAR_H && ev->y < fc_presets.y) {
            float dx = (float)ev->x - FC_DIAL_CX;
            float dy = (float)ev->y - FC_DIAL_CY;
            float r2 = dx * dx + dy * dy;
            if (r2 >= 84.0f * 84.0f && r2 <= (FC_BEZEL_R + 8.0f) * (FC_BEZEL_R + 8.0f)) {
                st->dial_dragging = true;
                st->dial_moved = false;
                st->last_dial_min = (int)focus_clamped_min(cfg);
                focus_handle_dial_drag(ctx, st, ev->x, ev->y);
                return;
            }
        }
        return;
    }
    if (ev->type == MP_INP_MOVE && st->dial_dragging) {
        focus_handle_dial_drag(ctx, st, ev->x, ev->y);
        return;
    }
    if (ev->type == MP_INP_UP) {
        if (st->dial_dragging) {
            st->dial_dragging = false;
            if (st->dial_moved && ctx->request_save) {
                ctx->request_save(ctx);
            }
        }
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (st->dial_moved) {
        st->dial_moved = false;
        return;
    }

    /* Back button */
    if (mp_ui_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Top-right plain status toggles Flip-to-Focus quietly with toast feedback */
    if (mp_ui_hit_header_right(ev->x, ev->y)) {
        st->flip_focus_on = !st->flip_focus_on;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) {
            ctx->toast(ctx, st->flip_focus_on
                ? (ctx->lang_en ? "Flip-to-Focus ON" : "扣屏专注: 开")
                : (ctx->lang_en ? "Flip-to-Focus OFF" : "扣屏专注: 关"));
        }
        return;
    }

    if (mp_box_hit(fc_presets, ev->x, ev->y)) {
        int idx = (ev->x - fc_presets.x) / (fc_presets.w / 4);
        cfg->pomo_focus_min = k_preset_mins[idx];
        st->last_dial_min = (int)k_preset_mins[idx];
        if (!bg->pomo_running) {
            bg->pomo_phase = MP_POMO_IDLE;
            bg->pomo_rem_ms = 0u;
        } else if (ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Next session updated" : "下轮专注时长已更新");
        }
        st->press_id = (uint8_t)(1 + idx);
        st->press_ms = 140u;
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        mp_audio_note(ctx->audio, MP_WAVE_CLICK, 1140.0f, 380.0f, 14u, 0.11f);
        return;
    }

    if (mp_box_hit(fc_reset, ev->x, ev->y)) {
        if (bg->pomo_running) mp_bg_pomo_skip(bg, cfg);
        else mp_bg_pomo_reset(bg);
        st->press_id = 5u;
        st->press_ms = 140u;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        return;
    }

    /* Center dial tap also toggles Start/Pause ergonomically */
    {
        float dx = (float)ev->x - FC_DIAL_CX;
        float dy = (float)ev->y - FC_DIAL_CY;
        if (mp_box_hit(fc_start, ev->x, ev->y) || dx * dx + dy * dy <= 82.0f * 82.0f) {
            st->press_id = 6u;
            st->press_ms = 140u;
            if (bg->pomo_phase == MP_POMO_IDLE) mp_bg_pomo_start(bg, cfg, 0u);
            else mp_bg_pomo_toggle(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        }
    }
}

/* The background owns the current phase. Restore only the local preference. */
static void focus_save_session(void *dst, const void *state)
{
    focus_state_t *saved = dst;
    memset(saved, 0, sizeof(*saved));
    saved->flip_focus_on = ((const focus_state_t *)state)->flip_focus_on;
}

static void focus_restore_session(void *state, const void *src)
{
    ((focus_state_t *)state)->flip_focus_on = ((const focus_state_t *)src)->flip_focus_on;
}

const mp_app_desc_t mp_app_focus = {
    MP_INFO_FOCUS,
    .flags = MP_APP_FLAG_NEEDS_IMU,
    .state_size = sizeof(focus_state_t),
    .save_session = focus_save_session,
    .restore_session = focus_restore_session,
    .on_enter = focus_enter,
    .on_exit = focus_exit,
    .on_input = focus_input,
    .on_tick = focus_tick,
    .on_render = focus_render,
};
