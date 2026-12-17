// SPDX-License-Identifier: Apache-2.0
/**
 * Page 4 Slot 2: OCTAVE Mechanical Pendulum Metronome & Tap Tempo (节拍器 / 手拍测速).
 *  - Tab 0 (PENDULUM): Wittner/Braun machined triangular scale plate, glowing beat-accent LED
 *                      strip, metallic swinging pendulum rod with physically sliding #FF4C01
 *                      trapezoidal tempo weight (drag vertically to slide BPM), direct -1/+1
 *                      BPM wings, flat transport & sound/haptic strip, 6-LED Interact sweep.
 *  - Tab 1 (TAP TEMPO): Giant circular tactile radar drum with expanding orange shockwave
 *                       ripples, zero-latency touch/BOOT/mic-clap BPM capture, and one-tap apply.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_dsp.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Wittner / Braun OLED Mechanical Instrument Palette
 * ========================================================================== */
#define BT_C_BG          MP_C_BG
#define BT_C_PLATE       mp_rgb565(0x0A0B0Eu)
#define BT_C_PLATE_IN    mp_rgb565(0x111318u)
#define BT_C_PLATE_EDGE  mp_rgb565(0x262B34u)
#define BT_C_ORANGE      MP_C_ORANGE
#define BT_C_ORANGE_HI   mp_rgb565(0xFF8347u)
#define BT_C_ORANGE_LO   mp_rgb565(0x9A2D00u)
#define BT_C_ORANGE_BG   mp_rgb565(0x220E06u)
#define BT_C_ROD_DARK    mp_rgb565(0x4C5460u)
#define BT_C_ROD_MAIN    mp_rgb565(0xD8DFE8u)
#define BT_C_TICK_MAJ    mp_rgb565(0xB8C0CCu)
#define BT_C_TICK_MIN    mp_rgb565(0x464D58u)
#define BT_C_SILVER      mp_rgb565(0x9BA3AEu)
#define BT_C_DIM         mp_rgb565(0x5E6570u)
#define BT_C_RULE        mp_rgb565(0x232730u)
#define BT_C_LED_OFF     mp_rgb565(0x20242Cu)
#define BT_C_PIVOT_OUT   mp_rgb565(0x303640u)
#define BT_C_PIVOT_IN    mp_rgb565(0x13161Cu)

#define BT_PI_F          3.14159265f
#define BT_TWO_PI_F      6.28318531f
#define BT_DEG2RAD_F     (BT_PI_F / 180.0f)

/* Layout geometry (480x480 with R60 corner safe zones) */
enum {
    BT_CX            = 240,
    BT_PIVOT_Y       = 286,
    BT_LED_Y         = 62,
    BT_ROD_LEN       = 190,
    BT_WEIGHT_R_LO   = 54,   /* high BPM (208+) -> weight low near pivot */
    BT_WEIGHT_R_HI   = 172,  /* low BPM (40-)  -> weight high near top */

    BT_BPM_Y         = 302,
    BT_TRANS_Y       = 380,
    BT_TRANS_H       = 48,   /* y=380..428 */

    BT_DRUM_CY       = 212,
    BT_DRUM_R        = 134,
};

static const uint8_t k_sigs_num[7] = {2, 3, 4, 5, 6, 7, 3};
static const uint8_t k_sigs_den[7] = {4, 4, 4, 4, 8, 8, 8};

typedef struct {
    uint8_t tab;            /* 0=PENDULUM, 1=TAP */
    bool running;
    bool silent_haptic;
    uint8_t sig_idx;        /* 0..6 (default 2 => 4/4) */
    uint8_t subdiv;         /* 1, 2, 3, 4 */
    float accum_ms;
    int step_idx;
    /* Mechanical pendulum visual dynamics */
    uint8_t beat_toggle;    /* flips on each main beat for smooth left<->right sweep */
    float rod_deg;
    float trail_deg[2];
    float idle_phase;
    float beat_flash;
    bool last_was_accent;
    /* Pendulum vertical BPM slide drag */
    bool dragging_bpm;
    bool drag_moved;
    bool suppress_next_tap;
    int16_t drag_start_y;
    uint16_t drag_last_detent;
    /* Tap tempo */
    uint32_t taps[8];
    int tap_n;
    uint16_t tap_bpm;
    uint32_t last_interval_ms;
    float tap_flash;
} beat_state_t;

_Static_assert(sizeof(beat_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "beat_state_t exceeds MP_APP_STATE_ARENA_BYTES");

static int bt_get_bpm(const mp_ctx_t *ctx)
{
    if (!ctx || !ctx->store) return 120;
    int bpm = (int)ctx->store->octave_beat_bpm;
    return mp_clampi(bpm > 0 ? bpm : 120, 20, 300);
}

static const char *bt_tempo_marking(int bpm)
{
    if (bpm < 60)  return "LARGO";
    if (bpm < 76)  return "ADAGIO";
    if (bpm < 108) return "ANDANTE";
    if (bpm < 120) return "MODERATO";
    if (bpm < 156) return "ALLEGRO";
    if (bpm < 176) return "VIVACE";
    return "PRESTO";
}

/* Authentic mechanical physics: lower BPM => higher weight along rod */
static float bt_weight_radius_for_bpm(int bpm)
{
    float norm = mp_clampf(((float)bpm - 40.0f) / (208.0f - 40.0f), -0.05f, 1.05f);
    float r = (float)BT_WEIGHT_R_HI - norm * (float)(BT_WEIGHT_R_HI - BT_WEIGHT_R_LO);
    return mp_clampf(r, 46.0f, 178.0f);
}

static int bt_bpm_for_touch_y(int ty)
{
    float r = (float)(BT_PIVOT_Y - ty);
    float norm = ((float)BT_WEIGHT_R_HI - r) / (float)(BT_WEIGHT_R_HI - BT_WEIGHT_R_LO);
    int bpm = (int)(40.0f + norm * (208.0f - 40.0f) + 0.5f);
    return mp_clampi(bpm, 20, 300);
}

static void clear_beat_leds(mp_ctx_t *ctx)
{
    if (ctx && ctx->set_interact_leds) {
        uint32_t off[6] = {0};
        ctx->set_interact_leds(ctx, off);
    }
}

static void bt_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)ctx;
    beat_state_t *st = (beat_state_t *)state;
    if (!st) return;
    st->tab = (tab <= 1u) ? tab : 0u;
    st->running = false;
    st->silent_haptic = false;
    st->sig_idx = 2u; /* 4/4 */
    st->subdiv = 1u;
    st->step_idx = -1;
    st->accum_ms = 0.0f;
    st->beat_toggle = 0u;
    st->idle_phase = 0.65f; /* Alive Frame 1 angled preview oscillation */
    st->rod_deg = mp_sinf(st->idle_phase) * 14.0f;
    st->trail_deg[0] = st->rod_deg;
    st->trail_deg[1] = st->rod_deg;
    st->beat_flash = 0.0f;
    st->dragging_bpm = false;
    st->drag_moved = false;
    st->suppress_next_tap = false;
    st->tap_flash = 0.0f;
}

static void bt_exit(mp_ctx_t *ctx, void *state)
{
    beat_state_t *st = (beat_state_t *)state;
    if (st) {
        st->running = false;
        st->dragging_bpm = false;
        st->drag_moved = false;
        st->suppress_next_tap = false;
        st->beat_flash = 0.0f;
    }
    clear_beat_leds(ctx);
    if (ctx && ctx->audio) {
        mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void bt_start_or_stop(mp_ctx_t *ctx, beat_state_t *st, bool start)
{
    st->running = start;
    st->accum_ms = 0.0f;
    st->step_idx = -1;
    st->beat_toggle = 0u;
    if (!start) {
        clear_beat_leds(ctx);
        st->beat_flash = 0.0f;
    } else {
        /* Fire beat 1 immediately on start for zero-latency musical cue */
        int bpm = bt_get_bpm(ctx);
        float sub_ms = 60000.0f / ((float)bpm * (float)(st->subdiv ? st->subdiv : 1u));
        st->accum_ms = sub_ms;
    }
}

static void record_tap(mp_ctx_t *ctx, beat_state_t *st, uint32_t now_ms)
{
    if (st->tap_n > 0 &&
        (now_ms < st->taps[st->tap_n - 1] || now_ms - st->taps[st->tap_n - 1] > 2500u)) {
        st->tap_n = 0;
        st->last_interval_ms = 0u;
    }
    if (st->tap_n > 0 && now_ms > st->taps[st->tap_n - 1]) {
        st->last_interval_ms = now_ms - st->taps[st->tap_n - 1];
    }
    if (st->tap_n < 8) {
        st->taps[st->tap_n++] = now_ms;
    } else {
        for (int i = 1; i < 8; i++) st->taps[i - 1] = st->taps[i];
        st->taps[7] = now_ms;
    }
    if (st->tap_n >= 2) {
        uint32_t span = st->taps[st->tap_n - 1] - st->taps[0];
        if (span > 100u) {
            int bpm = (int)((60000u * (uint32_t)(st->tap_n - 1)) / span);
            st->tap_bpm = (uint16_t)mp_clampi(bpm, 20, 300);
        }
    }
    st->tap_flash = 1.0f;
    if (ctx && ctx->audio && !st->silent_haptic) {
        mp_audio_sfx(ctx->audio, MP_SFX_BEAT_NORMAL);
    }
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void bt_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    beat_state_t *st = (beat_state_t *)state;
    if (!ctx || !st) return;

    float dt = mp_clampf((float)dt_ms * 0.001f, 0.001f, 0.050f);

    if (st->tab == 1u && ctx->dsp && ctx->dsp->clap_edge) {
        record_tap(ctx, st, ctx->now_ms);
    }

    /* Smooth decay of flash impulses */
    if (st->beat_flash > 0.0f) {
        st->beat_flash = mp_clampf(st->beat_flash - dt * 4.5f, 0.0f, 1.0f);
    }
    if (st->tap_flash > 0.0f) {
        st->tap_flash = mp_clampf(st->tap_flash - dt * 2.9f, 0.0f, 1.0f);
    }

    st->trail_deg[1] = st->trail_deg[0];
    st->trail_deg[0] = st->rod_deg;

    int bpm = bt_get_bpm(ctx);
    uint8_t subdiv = st->subdiv ? st->subdiv : 1u;

    if (!st->running) {
        st->idle_phase += dt * 2.15f;
        if (st->idle_phase >= BT_TWO_PI_F) st->idle_phase -= BT_TWO_PI_F;
        float target_deg = st->dragging_bpm ? 0.0f : (mp_sinf(st->idle_phase) * 14.0f);
        st->rod_deg += (target_deg - st->rod_deg) * mp_clampf(dt * 12.0f, 0.0f, 1.0f);
        return;
    }

    float sub_ms = 60000.0f / ((float)bpm * (float)subdiv);
    st->accum_ms += (float)dt_ms;
    if (st->accum_ms >= sub_ms) {
        st->accum_ms -= sub_ms;
        if (st->accum_ms >= sub_ms) st->accum_ms = 0.0f;
        int total_steps = (int)k_sigs_num[st->sig_idx] * (int)subdiv;
        st->step_idx = (st->step_idx + 1) % total_steps;
        bool is_beat = (st->step_idx % (int)subdiv) == 0;
        bool is_accent = (st->step_idx == 0);
        if (is_beat) {
            st->beat_toggle ^= 1u;
            st->beat_flash = 1.0f;
            st->last_was_accent = is_accent;
        } else {
            st->beat_flash = 0.45f;
            st->last_was_accent = false;
        }

        if (!st->silent_haptic && ctx->audio) {
            mp_audio_sfx(ctx->audio,
                         is_accent ? MP_SFX_BEAT_ACCENT
                                   : (is_beat ? MP_SFX_BEAT_NORMAL : MP_SFX_BEAT_SUB));
        }
        if (ctx->haptic) {
            ctx->haptic(ctx,
                        is_accent ? MP_HAPTIC_HEAVY
                                  : (is_beat ? MP_HAPTIC_TICK : MP_HAPTIC_SOFT));
        }
        if (ctx->set_interact_leds && ctx->sensors && ctx->sensors->interact_ready) {
            uint32_t leds[6] = {0};
            int pos = (st->step_idx * 6) / total_steps;
            leds[pos % 6] = is_accent ? MP_RGB_ORANGE : 0xEDEFF2u;
            ctx->set_interact_leds(ctx, leds);
        }
    }

    /* Continuous physical pendulum angle synchronized to exact beat phase */
    float sub_frac = mp_clampf(st->accum_ms / sub_ms, 0.0f, 1.0f);
    int sub_in_beat = (st->step_idx >= 0) ? (st->step_idx % (int)subdiv) : 0;
    float beat_frac = ((float)sub_in_beat + sub_frac) / (float)subdiv;
    float cycle_phase = (float)(st->beat_toggle & 1u) + beat_frac; /* 0..2 over 2 beats */
    float max_swing = mp_clampf(36.0f - ((float)bpm - 60.0f) * 0.055f, 24.0f, 36.0f);
    st->rod_deg = mp_sinf(cycle_phase * BT_PI_F) * max_swing;
}

static void bt_step_bpm(mp_ctx_t *ctx, int delta)
{
    if (!ctx || !ctx->store) return;
    int next = mp_clampi(bt_get_bpm(ctx) + delta, 20, 300);
    ctx->store->octave_beat_bpm = (uint16_t)next;
    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void bt_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    beat_state_t *st = (beat_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            bt_start_or_stop(ctx, st, !st->running);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            record_tap(ctx, st, ev->now_ms);
        }
        return;
    }

    if (ev->type == MP_INP_DOWN) {
        st->suppress_next_tap = false;
        st->dragging_bpm = false;
    }
    if (st->tab == 0u && (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT)) {
        bt_step_bpm(ctx, ev->type == MP_INP_INTERACT_RIGHT ? 1 : -1);
        return;
    }

    /* Tab 1 zero-latency radar drum hit on finger DOWN */
    if (st->tab == 1u && ev->type == MP_INP_DOWN) {
        int ddx = (int)ev->x - BT_CX;
        int ddy = (int)ev->y - BT_DRUM_CY;
        if (ddx * ddx + ddy * ddy <= (BT_DRUM_R + 14) * (BT_DRUM_R + 14)) {
            record_tap(ctx, st, ev->now_ms);
            return;
        }
    }

    /* Tab 0 vertical drag on pendulum stage slides tempo weight & BPM */
    if (st->tab == 0u) {
        if (ev->type == MP_INP_DOWN) {
            if (ev->x >= 68 && ev->x <= 412 && ev->y >= 64 && ev->y <= 294) {
                st->dragging_bpm = true;
                st->drag_moved = false;
                st->drag_start_y = ev->y;
                st->drag_last_detent = (uint16_t)(bt_get_bpm(ctx) / 5);
                return;
            }
        } else if (ev->type == MP_INP_MOVE && st->dragging_bpm) {
            if (abs((int)ev->y - (int)st->drag_start_y) >= 6) {
                st->drag_moved = true;
            }
            if (st->drag_moved && ctx->store) {
                int new_bpm = bt_bpm_for_touch_y(ev->y);
                ctx->store->octave_beat_bpm = (uint16_t)new_bpm;
                uint16_t det = (uint16_t)(new_bpm / 5);
                if (det != st->drag_last_detent) {
                    st->drag_last_detent = det;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        } else if (ev->type == MP_INP_UP && st->dragging_bpm) {
            bool was_drag = st->drag_moved;
            st->dragging_bpm = false;
            st->drag_moved = false;
            st->suppress_next_tap = was_drag;
            if (was_drag && ctx->request_save) {
                ctx->request_save(ctx);
            }
            return;
        }

        /* Long-press on -1 / +1 wings steps -10 / +10 BPM */
        if (ev->type == MP_INP_LONG_PRESS) {
            if (mp_ui_hit_rect(ev->x, ev->y, 16, 296, 114, 80)) {
                bt_step_bpm(ctx, -10);
                return;
            }
            if (mp_ui_hit_rect(ev->x, ev->y, 350, 296, 114, 80)) {
                bt_step_bpm(ctx, +10);
                return;
            }
        }

        /* Horizontal swipe across BPM bar steps -5 / +5 BPM */
        if ((ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) &&
            !st->suppress_next_tap && ev->y >= 294 && ev->y <= 378) {
            bt_step_bpm(ctx, (ev->type == MP_INP_SWIPE_RIGHT) ? +5 : -5);
            return;
        }
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (st->suppress_next_tap) {
        st->suppress_next_tap = false;
        return;
    }

    /* Slim top header: back (<) left, time-sig & subdiv right */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (st->tab == 0u && ev->y < 52) {
        if (ev->x >= 292 && ev->x < 382) {
            st->sig_idx = (uint8_t)((st->sig_idx + 1u) % 7u);
            st->step_idx = -1;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (ev->x >= 382) {
            st->subdiv = (uint8_t)((st->subdiv % 4u) + 1u);
            st->step_idx = -1;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    }

    /* Slim flat bottom tab line */
    int nt = mp_compact_tab_at(ev->x, ev->y, 2);
    if (nt >= 0) {
        st->tab = (uint8_t)nt;
        if (st->tab == 1u && st->running) {
            bt_start_or_stop(ctx, st, false);
        }
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (st->tab == 0u) {
        /* Direct tap on pendulum stage toggles Start/Stop */
        if (ev->x >= 68 && ev->x <= 412 && ev->y >= 72 && ev->y <= 294) {
            bt_start_or_stop(ctx, st, !st->running);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        /* Flanking direct -1 / +1 touch zones beside BPM readout */
        if (mp_ui_hit_rect(ev->x, ev->y, 16, 296, 114, 80)) {
            bt_step_bpm(ctx, -1);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 350, 296, 114, 80)) {
            bt_step_bpm(ctx, +1);
            return;
        }

        /* Slim flat transport strip (y=380..428): Start/Stop left, Sound/Haptic right */
        if (ev->y >= BT_TRANS_Y - 4 && ev->y <= BT_TRANS_Y + BT_TRANS_H + 4) {
            if (ev->x < 316) {
                bt_start_or_stop(ctx, st, !st->running);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            } else {
                st->silent_haptic = !st->silent_haptic;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
    } else {
        /* Tab 1 flat action strip (y=380..428): Apply left, Reset right */
        if (ev->y >= BT_TRANS_Y - 4 && ev->y <= BT_TRANS_Y + BT_TRANS_H + 4) {
            if (ev->x < 330) {
                if (st->tap_bpm >= 20u && ctx->store) {
                    ctx->store->octave_beat_bpm = st->tap_bpm;
                    if (ctx->request_save) ctx->request_save(ctx);
                    st->tab = 0u;
                    if (ctx->toast) {
                        ctx->toast(ctx, ctx->lang_en ? "Tempo Applied" : "已应用节拍速度");
                    }
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                } else {
                    if (ctx->toast) {
                        ctx->toast(ctx, ctx->lang_en ? "Tap drum 2+ times first" : "请先连敲 2 次以上测速");
                    }
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            } else {
                st->tap_n = 0;
                st->tap_bpm = 0u;
                st->last_interval_ms = 0u;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
    }
}

/* ============================================================================
 * Tab 0 Renderer: Wittner / Braun Physical Swinging Pendulum Stage
 * ========================================================================== */
static void bt_render_tab0(const mp_ctx_t *ctx, const beat_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    int bpm = bt_get_bpm(ctx);
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int body_lh = mp_font_line_height(MP_FONT_BODY);

    /* 1. Beat Accent LED Strip across top of stage (y=62) */
    int beats = (int)k_sigs_num[st->sig_idx];
    uint8_t subdiv = st->subdiv ? st->subdiv : 1u;
    int cur_beat = (st->step_idx >= 0) ? (st->step_idx / (int)subdiv) : -1;
    int led_step = (beats <= 4) ? 44 : 34;
    int led_x0 = BT_CX - ((beats - 1) * led_step) / 2;
    float idle_breath = 0.5f + 0.5f * mp_sinf(st->idle_phase * 2.0f);

    for (int i = 0; i < beats; i++) {
        float lx = (float)(led_x0 + i * led_step);
        float ly = (float)BT_LED_Y;
        bool active = st->running && (i == cur_beat);
        bool preview_accent = (!st->running && i == 0);
        uint16_t lit_col = (i == 0) ? BT_C_ORANGE : MP_C_WHITE;

        mp_gfx_fill_circle(fb, lx, ly, 9.5f, BT_C_PLATE_IN, 255u);
        mp_gfx_stroke_circle(fb, lx, ly, 9.5f, 1.0f, BT_C_PLATE_EDGE, 220u);

        if (active) {
            uint8_t ga = (uint8_t)(55 + (int)(st->beat_flash * 75.0f));
            mp_gfx_fill_circle(fb, lx, ly, 15.0f, lit_col, ga);
            mp_gfx_fill_circle(fb, lx, ly, 6.8f, lit_col, 255u);
            mp_gfx_fill_circle(fb, lx - 1.5f, ly - 1.5f, 2.2f, MP_C_WHITE, 180u);
        } else if (preview_accent) {
            uint8_t ga = (uint8_t)(30 + (int)(idle_breath * 38.0f));
            mp_gfx_fill_circle(fb, lx, ly, 13.0f, BT_C_ORANGE, ga);
            mp_gfx_fill_circle(fb, lx, ly, 6.0f, BT_C_ORANGE, (uint8_t)(165 + (int)(idle_breath * 75.0f)));
        } else {
            mp_gfx_fill_circle(fb, lx, ly, 5.5f, BT_C_LED_OFF, 255u);
        }
    }

    /* 2. Machined Triangular Wittner Metronome Scale Plate (y=80..288) */
    const float top_half = 34.0f;
    const float bot_half = 90.0f;
    const float py_top = 82.0f;
    const float py_bot = 288.0f;
    mp_gfx_fill_tri(fb, (float)BT_CX - top_half, py_top, (float)BT_CX + top_half, py_top,
                    (float)BT_CX - bot_half, py_bot, BT_C_PLATE, 255u);
    mp_gfx_fill_tri(fb, (float)BT_CX + top_half, py_top, (float)BT_CX + bot_half, py_bot,
                    (float)BT_CX - bot_half, py_bot, BT_C_PLATE, 255u);
    /* Crisp machined chamfer edge lines */
    mp_gfx_line(fb, (float)BT_CX - top_half, py_top, (float)BT_CX + top_half, py_top,
                1.2f, BT_C_PLATE_EDGE, 235u);
    mp_gfx_line(fb, (float)BT_CX - top_half, py_top, (float)BT_CX - bot_half, py_bot,
                1.2f, BT_C_PLATE_EDGE, 225u);
    mp_gfx_line(fb, (float)BT_CX + top_half, py_top, (float)BT_CX + bot_half, py_bot,
                1.2f, BT_C_PLATE_EDGE, 225u);
    mp_gfx_hline(fb, BT_CX - (int)bot_half, (int)py_bot, (int)(bot_half * 2.0f), BT_C_PLATE_EDGE, 235u);

    /* Recessed center calibration slot & horizontal Wittner BPM graduations */
    mp_gfx_fill_rect(fb, BT_CX - 2, 98, 4, 178, BT_C_PLATE_IN);
    static const int k_scale_bpms[8] = {40, 60, 80, 100, 120, 144, 176, 208};
    for (int i = 0; i < 8; i++) {
        int gy = BT_PIVOT_Y - (int)(bt_weight_radius_for_bpm(k_scale_bpms[i]) + 0.5f);
        bool major = (k_scale_bpms[i] == 40 || k_scale_bpms[i] == 120 || k_scale_bpms[i] == 208);
        int hw = major ? 26 : 14;
        mp_gfx_hline(fb, BT_CX - hw, gy, hw * 2, major ? BT_C_TICK_MAJ : BT_C_TICK_MIN, major ? 175u : 135u);
    }

    /* Etched 40 / 120 / 208 BPM reference numerals along right flank of scale plate */
    int y_40  = BT_PIVOT_Y - (int)(bt_weight_radius_for_bpm(40) + 0.5f);
    int y_120 = BT_PIVOT_Y - (int)(bt_weight_radius_for_bpm(120) + 0.5f);
    int y_208 = BT_PIVOT_Y - (int)(bt_weight_radius_for_bpm(208) + 0.5f);
    mp_font_draw(fb, MP_FONT_SM, BT_CX + 60, y_40  - sm_lh / 2, "40",  BT_C_DIM, 210u);
    mp_font_draw(fb, MP_FONT_SM, BT_CX + 68, y_120 - sm_lh / 2, "120", BT_C_SILVER, 225u);
    mp_font_draw(fb, MP_FONT_SM, BT_CX + 84, y_208 - sm_lh / 2, "208", BT_C_DIM, 210u);

    /* 3. Curved Tempo Swing Arc Ticks (pivot=(240,286), R=194, -36..+36 deg; 0 deg = 12 o'clock) */
    const float cx = (float)BT_CX;
    const float cy = (float)BT_PIVOT_Y;
    mp_gfx_arc(fb, cx, cy, 194.0f, 1.0f, -36.0f, 72.0f, BT_C_PLATE_EDGE, 200u);
    for (int t = -8; t <= 8; t++) {
        float deg = (float)t * 4.5f; /* -36..+36 deg */
        float rad = (deg - 90.0f) * BT_DEG2RAD_F;
        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);
        bool maj = (t == 0 || t == -4 || t == 4 || t == -8 || t == 8);
        float r0 = maj ? 184.0f : 189.0f;
        float r1 = 196.0f;
        uint16_t tcol = (t == 0) ? BT_C_ORANGE : (maj ? BT_C_TICK_MAJ : BT_C_TICK_MIN);
        mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                    (t == 0) ? 2.4f : (maj ? 1.8f : 1.1f), tcol, 235u);
    }

    /* Subtle kinetic ghost trail behind swinging rod when running */
    if (st->running) {
        for (int tr = 1; tr >= 0; tr--) {
            float trad = (st->trail_deg[tr] - 90.0f) * BT_DEG2RAD_F;
            float tdx = mp_cosf(trad);
            float tdy = mp_sinf(trad);
            mp_gfx_line(fb, cx, cy, cx + tdx * (float)BT_ROD_LEN, cy + tdy * (float)BT_ROD_LEN,
                        2.5f, st->last_was_accent ? BT_C_ORANGE : BT_C_SILVER,
                        tr == 0 ? 48u : 22u);
        }
    }

    /* 4. Sculpted Metallic Pendulum Rod & Sliding #FF4C01 Trapezoidal Weight */
    float rad = (st->rod_deg - 90.0f) * BT_DEG2RAD_F;
    float dx = mp_cosf(rad);
    float dy = mp_sinf(rad);
    float px = -dy;
    float py = dx;

    float tip_x = cx + dx * (float)BT_ROD_LEN;
    float tip_y = cy + dy * (float)BT_ROD_LEN;
    float tail_x = cx - dx * 12.0f;
    float tail_y = cy - dy * 12.0f;

    /* Two-tone brushed stainless steel shaft + finial cap */
    mp_gfx_line(fb, tail_x, tail_y, tip_x, tip_y, 5.2f, BT_C_ROD_DARK, 255u);
    mp_gfx_line(fb, tail_x, tail_y, tip_x, tip_y, 3.0f, BT_C_ROD_MAIN, 255u);
    mp_gfx_line(fb, cx + px * 0.7f, cy + py * 0.7f,
                tip_x + px * 0.7f, tip_y + py * 0.7f, 1.0f, MP_C_WHITE, 190u);
    mp_gfx_fill_circle(fb, tip_x, tip_y, 3.6f, BT_C_ROD_MAIN, 255u);

    /* Sliding #FF4C01 Trapezoidal Tempo Weight positioned strictly by BPM physics */
    float rw = bt_weight_radius_for_bpm(bpm);
    float wx = cx + dx * rw;
    float wy = cy + dy * rw;
    const float half_h = 12.0f;
    const float half_top = 17.5f;
    const float half_bot = 11.5f;

    /* Soft active glow halo when dragging or on beat accent flash */
    if (st->dragging_bpm || (st->running && st->beat_flash > 0.25f)) {
        uint8_t halo_a = st->dragging_bpm ? 70u : (uint8_t)(st->beat_flash * 55.0f);
        mp_gfx_fill_circle(fb, wx, wy, 24.0f, BT_C_ORANGE, halo_a);
    }

    float tl_x = wx + dx * half_h - px * half_top;
    float tl_y = wy + dy * half_h - py * half_top;
    float tr_x = wx + dx * half_h + px * half_top;
    float tr_y = wy + dy * half_h + py * half_top;
    float bl_x = wx - dx * half_h - px * half_bot;
    float bl_y = wy - dy * half_h - py * half_bot;
    float br_x = wx - dx * half_h + px * half_bot;
    float br_y = wy - dy * half_h + py * half_bot;

    mp_gfx_fill_tri(fb, tl_x, tl_y, tr_x, tr_y, bl_x, bl_y, BT_C_ORANGE, 255u);
    mp_gfx_fill_tri(fb, tr_x, tr_y, br_x, br_y, bl_x, bl_y, BT_C_ORANGE, 255u);
    /* Machined top specular bevel & dark bottom lip + crisp center index notch */
    mp_gfx_line(fb, tl_x, tl_y, tr_x, tr_y, 1.8f, BT_C_ORANGE_HI, 240u);
    mp_gfx_line(fb, bl_x, bl_y, br_x, br_y, 1.8f, BT_C_ORANGE_LO, 240u);
    mp_gfx_line(fb, wx - px * 11.0f, wy - py * 11.0f,
                wx + px * 11.0f, wy + py * 11.0f, 1.6f, MP_C_WHITE, 235u);

    /* Machined Pivot Hub at (240, 286) */
    mp_gfx_fill_circle(fb, cx, cy, 13.0f, BT_C_PIVOT_OUT, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 13.0f, 1.2f, BT_C_SILVER, 175u);
    mp_gfx_fill_circle(fb, cx, cy, 7.0f, BT_C_PIVOT_IN, 255u);
    mp_gfx_fill_circle(fb, cx, cy, 3.2f, st->running ? BT_C_ORANGE : BT_C_ROD_MAIN, 255u);

    /* 5. Bold Tabular BPM Readout (y=302..354) + Direct -1 / +1 Flanking Wings */
    char bpm_buf[32];
    snprintf(bpm_buf, sizeof(bpm_buf), "%d", bpm);
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 128, BT_BPM_Y, 224, MP_ALIGN_CENTER,
                         bpm_buf, MP_C_WHITE, 255u);

    char mark_buf[48];
    snprintf(mark_buf, sizeof(mark_buf), "BPM · %s", bt_tempo_marking(bpm));
    mp_font_draw_aligned(fb, MP_FONT_SM, 118, 353, 244, MP_ALIGN_CENTER,
                         mark_buf, BT_C_ORANGE, 245u);

    /* Left -1 & Right +1 flat etched hairline stepper wings (ZERO gray pills!) */
    mp_gfx_vline(fb, 126, 314, 42, BT_C_RULE, 200u);
    mp_gfx_vline(fb, 354, 314, 42, BT_C_RULE, 200u);
    mp_font_draw_aligned(fb, MP_FONT_LG, 24, 315, 96, MP_ALIGN_CENTER, "-1", BT_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_LG, 360, 315, 96, MP_ALIGN_CENTER, "+1", BT_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 352, 96, MP_ALIGN_CENTER,
                         en ? "HOLD -10" : "长按 -10", BT_C_DIM, 165u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 360, 352, 96, MP_ALIGN_CENTER,
                         en ? "HOLD +10" : "长按 +10", BT_C_DIM, 165u);

    /* 6. Slim Flat Transport Strip (y=380..428, 1px top hairline) */
    mp_gfx_hline(fb, 20, BT_TRANS_Y, 440, BT_C_RULE, 255u);
    mp_gfx_vline(fb, 316, BT_TRANS_Y + 10, BT_TRANS_H - 20, BT_C_RULE, 220u);

    int tmid_y = BT_TRANS_Y + BT_TRANS_H / 2;
    if (st->running) {
        mp_gfx_fill_rect(fb, 20, BT_TRANS_Y + 1, 294, BT_TRANS_H - 1, BT_C_ORANGE_BG);
        mp_gfx_hline(fb, 20, BT_TRANS_Y, 294, BT_C_ORANGE, 255u);
        /* Vector stop square (crisp geometric icon, zero missing Unicode boxes) */
        mp_gfx_fill_rect(fb, 38, tmid_y - 6, 12, 12, BT_C_ORANGE);
    } else {
        /* Vector play triangle */
        mp_gfx_fill_tri(fb, 39.0f, (float)(tmid_y - 7), 39.0f, (float)(tmid_y + 7),
                        51.0f, (float)tmid_y, BT_C_ORANGE, 255u);
    }

    mp_font_draw(fb, MP_FONT_BODY, 62, tmid_y - body_lh / 2,
                 st->running ? (en ? "STOP" : "停止节拍") : (en ? "START" : "开始节拍"),
                 MP_C_TEXT, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 222, tmid_y - sm_lh / 2, 82, MP_ALIGN_RIGHT,
                         "BOOT", st->running ? BT_C_ORANGE_HI : BT_C_DIM, 235u);

    /* Right transport zone: Sound+Haptic vs Haptic-Only toggle */
    if (st->silent_haptic) {
        mp_icon_vibrate(fb, 342, tmid_y, 20, BT_C_ORANGE);
        mp_font_draw(fb, MP_FONT_SM, 360, tmid_y - sm_lh / 2,
                     en ? "HAPTIC" : "纯震动", BT_C_ORANGE, 255u);
    } else {
        mp_icon_volume(fb, 342, tmid_y, 20, BT_C_SILVER);
        mp_font_draw(fb, MP_FONT_SM, 360, tmid_y - sm_lh / 2,
                     en ? "SOUND" : "声音震动", MP_C_TEXT, 255u);
    }
}

/* ============================================================================
 * Tab 1 Renderer: Giant Responsive Circular Tactile TAP Radar Drum
 * ========================================================================== */
static void bt_render_tab1(const mp_ctx_t *ctx, const beat_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    int disp_bpm = st->tap_bpm ? (int)st->tap_bpm : bt_get_bpm(ctx);
    float cx = (float)BT_CX;
    float cy = (float)BT_DRUM_CY;
    float f = st->tap_flash;
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int body_lh = mp_font_line_height(MP_FONT_BODY);

    /* 1. Outer Radar Ring & Concentric Tactile Drum Skin */
    if (f > 0.01f) {
        /* Expanding shockwave ripple on each tap / clap / BOOT strike */
        float wave_r = (float)BT_DRUM_R * (0.72f + (1.0f - f) * 0.42f);
        mp_gfx_stroke_circle(fb, cx, cy, wave_r, 3.0f, BT_C_ORANGE, (uint8_t)(f * 185.0f));
        mp_gfx_fill_circle(fb, cx, cy, (float)BT_DRUM_R, BT_C_ORANGE_BG, (uint8_t)(f * 235.0f));
    }

    mp_gfx_fill_circle(fb, cx, cy, (float)(BT_DRUM_R - 2), BT_C_PLATE, 240u);
    if (f > 0.01f) {
        mp_gfx_fill_circle(fb, cx, cy, (float)(BT_DRUM_R - 2), BT_C_ORANGE, (uint8_t)(f * 46.0f));
    }
    mp_gfx_stroke_circle(fb, cx, cy, (float)BT_DRUM_R, f > 0.1f ? 2.6f : 1.5f,
                         f > 0.1f ? BT_C_ORANGE : BT_C_PLATE_EDGE, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 106.0f, 1.0f, BT_C_PLATE_EDGE, 165u);
    mp_gfx_stroke_circle(fb, cx, cy, 74.0f,  1.0f, BT_C_PLATE_EDGE, 120u);

    /* 24 precision perimeter radar ticks around the drum */
    for (int i = 0; i < 24; i++) {
        float ang = (float)i * (BT_TWO_PI_F / 24.0f) - (BT_PI_F * 0.5f);
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool card = (i % 6 == 0);
        float r0 = (float)BT_DRUM_R - (card ? 10.0f : 6.0f);
        float r1 = (float)BT_DRUM_R - 1.0f;
        uint16_t tcol = (f > 0.2f && card) ? BT_C_ORANGE : (card ? BT_C_TICK_MAJ : BT_C_TICK_MIN);
        mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                    card ? 2.0f : 1.2f, tcol, 235u);
    }

    /* Top cue label inside drum */
    mp_font_draw_aligned(fb, MP_FONT_SM, 110, 112, 260, MP_ALIGN_CENTER,
                         en ? "TAP DRUM · BOOT · CLAP" : "轻敲测速 · BOOT · 拍手",
                         f > 0.15f ? BT_C_ORANGE_HI : BT_C_ORANGE, 245u);

    /* Giant crisp instantaneous BPM numeral (MP_FONT_DISP_80 has all digits 0-9!) */
    char bpm_buf[32];
    snprintf(bpm_buf, sizeof(bpm_buf), "%d", disp_bpm);
    mp_font_draw_aligned(fb, MP_FONT_DISP_80, 60, 148, 360, MP_ALIGN_CENTER,
                         bpm_buf, MP_C_WHITE, 255u);

    /* Interval & Italian tempo readout below numeral */
    char info_buf[48];
    if (st->last_interval_ms > 0u) {
        snprintf(info_buf, sizeof(info_buf), "BPM · %u ms · %s",
                 (unsigned)st->last_interval_ms, bt_tempo_marking(disp_bpm));
    } else {
        snprintf(info_buf, sizeof(info_buf), "BPM · %s", bt_tempo_marking(disp_bpm));
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 70, 244, 340, MP_ALIGN_CENTER,
                         info_buf, BT_C_SILVER, 240u);

    /* 8-sample averaging LED pip strip inside lower drum */
    int pip_x0 = BT_CX - (7 * 16) / 2;
    for (int i = 0; i < 8; i++) {
        bool filled = (i < st->tap_n);
        mp_gfx_fill_circle(fb, (float)(pip_x0 + i * 16), 282.0f, filled ? 4.2f : 3.0f,
                           filled ? BT_C_ORANGE : BT_C_LED_OFF, 255u);
    }

    /* 2. Slim Flat Action Strip (y=380..428, 1px top hairline): Apply | Reset */
    mp_gfx_hline(fb, 20, BT_TRANS_Y, 440, BT_C_RULE, 255u);
    mp_gfx_vline(fb, 330, BT_TRANS_Y + 10, BT_TRANS_H - 20, BT_C_RULE, 220u);

    int tmid_y = BT_TRANS_Y + BT_TRANS_H / 2;
    bool can_apply = (st->tap_bpm >= 20u);
    if (can_apply) {
        mp_gfx_fill_rect(fb, 20, BT_TRANS_Y + 1, 308, BT_TRANS_H - 1, BT_C_ORANGE_BG);
        mp_gfx_hline(fb, 20, BT_TRANS_Y, 308, BT_C_ORANGE, 255u);
    }
    char app_buf[48];
    snprintf(app_buf, sizeof(app_buf),
             en ? "APPLY %d BPM" : "应用 %d BPM 到节拍器", disp_bpm);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, tmid_y - body_lh / 2, 300, MP_ALIGN_CENTER,
                         app_buf, can_apply ? BT_C_ORANGE_HI : BT_C_DIM, 255u);

    mp_font_draw_aligned(fb, MP_FONT_SM, 336, tmid_y - sm_lh / 2, 122, MP_ALIGN_CENTER,
                         en ? "RESET" : "重置", (st->tap_n > 0) ? MP_C_TEXT : BT_C_DIM, 255u);
}

static void bt_draw_slim_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab)
{
    const char *tabs[] = {en ? "Pendulum" : "机械节拍", en ? "Tap tempo" : "手拍测速"};
    mp_compact_tabs(fb, tabs, 2, active_tab);
}

static void bt_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const beat_state_t *st = (const beat_state_t *)state;
    bool en = ctx->lang_en;

    mp_canvas_clear(fb, BT_C_BG);

    int body_lh = mp_font_line_height(MP_TYPE_LABEL);
    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    mp_compact_header_left(fb, en ? "OCTAVE BEAT" : "OCTAVE 节拍", 290, MP_C_TEXT);

    if (st->tab == 0u) {
        /* Plain-text right time signature 4/4 & subdivision x1 tap-to-cycle */
        char sig_buf[32];
        char sub_buf[32];
        snprintf(sig_buf, sizeof(sig_buf), "%u/%u",
                 (unsigned)k_sigs_num[st->sig_idx], (unsigned)k_sigs_den[st->sig_idx]);
        snprintf(sub_buf, sizeof(sub_buf), "×%u", (unsigned)(st->subdiv ? st->subdiv : 1u));

        mp_font_draw_aligned(fb, MP_FONT_BODY, 300, 28 - body_lh / 2, 74, MP_ALIGN_RIGHT,
                             sig_buf, (st->sig_idx == 2u) ? MP_C_TEXT : BT_C_ORANGE, 255u);
        mp_gfx_vline(fb, 384, 20, 16, BT_C_RULE, 240u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 392, 28 - body_lh / 2, 58, MP_ALIGN_LEFT,
                             sub_buf, (st->subdiv > 1u) ? BT_C_ORANGE : BT_C_SILVER, 255u);
    } else {
        char tap_cnt[32];
        snprintf(tap_cnt, sizeof(tap_cnt), en ? "TAPS %d/8" : "采样 %d/8", st->tap_n);
        mp_font_draw_aligned(fb, MP_FONT_SM, 290, 28 - sm_lh / 2, 160, MP_ALIGN_RIGHT,
                             tap_cnt, st->tap_n > 0 ? BT_C_ORANGE : BT_C_DIM, 255u);
    }

    if (st->tab == 0u) {
        bt_render_tab0(ctx, st, fb);
    } else {
        bt_render_tab1(ctx, st, fb);
    }

    bt_draw_slim_tabs(fb, en, st->tab);
}

static bool bt_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action, int32_t p1, const char *p2, char *reply, size_t cap)
{
    beat_state_t *st = (beat_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "beat_start") == 0) {
        if (p1 >= 20 && p1 <= 300 && ctx && ctx->store) {
            ctx->store->octave_beat_bpm = (uint16_t)p1;
            if (ctx->request_save) ctx->request_save(ctx);
        }
        if (p2 && strstr(p2, "vibe") != NULL) {
            st->silent_haptic = true;
        } else if (p2 && p2[0] != '\0') {
            st->silent_haptic = false;
        }
        bt_start_or_stop(ctx, st, true);
        if (reply && cap > 0u) snprintf(reply, cap, "beat started %d", bt_get_bpm(ctx));
        return true;
    }
    if (strcmp(action, "beat_stop") == 0) {
        bt_start_or_stop(ctx, st, false);
        if (reply && cap > 0u) snprintf(reply, cap, "beat stopped");
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_beat = {
    .id = MP_APP_BEAT,
    .slug = "beat",
    .name_zh = "节拍",
    .name_en = "Beat",
    .icon = MP_ICO_BEAT,
    .page = 3,
    .slot = 1,
    .flags = MP_APP_FLAG_NEEDS_MIC | MP_APP_FLAG_KEEP_AWAKE,
    .state_size = sizeof(beat_state_t),
    .on_enter = bt_enter,
    .on_exit = bt_exit,
    .on_input = bt_input,
    .on_tick = bt_tick,
    .on_render = bt_render,
    .on_mcp_cmd = bt_mcp_cmd,
};
