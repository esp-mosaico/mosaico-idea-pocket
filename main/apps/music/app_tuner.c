// SPDX-License-Identifier: Apache-2.0
/**
 * Page 4 Slot 1: OCTAVE Precision Strobe Tuner & Pitch Hold (调音器 / 稳音轨).
 *  - Tab 0 (TUNER): Pure OLED Braun/Peterson semicircular analog cent gauge (-50c..+50c,
 *                   51 precision ticks, +/-3c emerald gate), outer rotating optical strobe
 *                   dots ring, spring-damped tapered needle, giant crisp note readout, alive
 *                   A4 standby calibration, and flat inline A4 reference tone strip.
 *  - Tab 1 (HOLD):  Live scrolling +/-25c cent-stability oscilloscope trace with +/-3c emerald
 *                   corridor, Hold Score / Dev / Jit telemetry, and 12-run history histogram.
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
 * Braun / Peterson OLED Instrument Palette
 * ========================================================================== */
#define TN_C_BG           MP_C_BG
#define TN_C_DIAL_RING    mp_rgb565(0x1C2129u)
#define TN_C_DIAL_INNER   mp_rgb565(0x13171Du)
#define TN_C_EMERALD      mp_rgb565(0x00E676u)
#define TN_C_EMERALD_GLOW mp_rgb565(0x009E4Fu)
#define TN_C_EMERALD_DIM  mp_rgb565(0x0B2D1Cu)
#define TN_C_ORANGE       MP_C_ORANGE
#define TN_C_ORANGE_HI    mp_rgb565(0xFF8347u)
#define TN_C_TICK_MAJ     mp_rgb565(0xC8CFD9u)
#define TN_C_TICK_MIN     mp_rgb565(0x474E59u)
#define TN_C_SILVER       mp_rgb565(0x9AA3AFu)
#define TN_C_DIM          mp_rgb565(0x5E6570u)
#define TN_C_RULE         mp_rgb565(0x232730u)
#define TN_C_PIVOT_OUT    mp_rgb565(0x2E343Eu)
#define TN_C_PIVOT_IN     mp_rgb565(0x12151Au)
#define TN_C_STRIP_ACT    mp_rgb565(0x111E17u)
#define TN_C_SCOPE_BG     mp_rgb565(0x06090Bu)
#define TN_C_SCOPE_GRID   mp_rgb565(0x161D24u)

#define TN_PI_F           3.14159265f
#define TN_TWO_PI_F       6.28318531f
#define TN_DEG2RAD_F      (TN_PI_F / 180.0f)

/* Layout geometry (480x480 with R60 corner safe zones) */
enum {
    TN_CX          = 240,
    TN_CY          = 268,
    TN_R_TICK_OUT  = 174,
    TN_R_STROBE    = 186,

    TN_STRIP_Y     = 386,
    TN_STRIP_H     = 42, /* y=386..428 */

    TN_SCOPE_X     = 20,
    TN_SCOPE_Y     = 54,
    TN_SCOPE_W     = 440,
    TN_SCOPE_H     = 198, /* y=54..252 */
};

typedef struct {
    uint8_t tab;           /* 0=TUNER, 1=HOLD */
    float smooth_cents;
    float needle_cents;
    float needle_vel;
    float strobe_phase;
    float idle_phase;
    uint32_t lock_ms;
    bool locked_haptic;
    uint32_t ref_tone_ms;
    int8_t last_midi;
    float last_hz;
    uint32_t signal_hold_ms;
    /* HOLD ribbon */
    int8_t ribbon[100];
    int ribbon_n;
    float sum_abs_c;
    float sum_jit;
    float prev_c;
    int samples_n;
    uint8_t last_score;
} tuner_state_t;

_Static_assert(sizeof(tuner_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "tuner_state_t exceeds MP_APP_STATE_ARENA_BYTES");

static float tn_absf(float v)
{
    return (v < 0.0f) ? -v : v;
}

static float tn_wrap_pos(float v, float period)
{
    if (period <= 0.0f) return 0.0f;
    while (v >= period) v -= period;
    while (v < 0.0f) v += period;
    return v;
}

static uint16_t tn_valid_a4(const mp_ctx_t *ctx)
{
    if (!ctx || !ctx->store) return 440u;
    uint16_t a4 = ctx->store->octave_a4_hz;
    return (a4 >= 415u && a4 <= 446u) ? a4 : 440u;
}

static uint16_t tn_next_a4(uint16_t cur)
{
    if (cur == 432u) return 440u;
    if (cur == 440u) return 442u;
    if (cur == 442u) return 444u;
    return 432u;
}

/* Render giant centered chromatic note (e.g. "A4", "F#3", "Bb4") at ~54px cap height */
static void tn_draw_giant_note(mp_canvas_t *fb, int center_x, int top_y,
                               const char *note, uint16_t color, uint8_t alpha)
{
    if (!fb || !note || note[0] == '\0') return;
    const mp_font_face_t *f48 = mp_font_get(MP_FONT_DISP_48);
    if (!f48) return;

    uint32_t letter_cp = (uint32_t)(uint8_t)note[0];
    uint32_t acc_cp = 0u;
    uint32_t oct_cp = 0u;
    const char *p = note + 1;
    if (*p == '#') { acc_cp = 0x266Fu; p++; }       /* ♯ */
    else if (*p == 'b') { acc_cp = 0x266Du; p++; }  /* ♭ */
    if (*p >= '0' && *p <= '9') { oct_cp = (uint32_t)(uint8_t)(*p); }

    const mp_glyph_t *gl_let = mp_font_find_glyph(f48, letter_cp);
    const mp_glyph_t *gl_acc = acc_cp ? mp_font_find_glyph(f48, acc_cp) : NULL;
    const mp_glyph_t *gl_oct = oct_cp ? mp_font_find_glyph(f48, oct_cp) : NULL;
    if (!gl_let) {
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, center_x - 70, top_y + 4, 140,
                             MP_ALIGN_CENTER, note, color, alpha);
        return;
    }

    const float s_let = 1.56f; /* ~53px cap height matching DISP_80 stature */
    int let_w = (int)((float)gl_let->w * s_let + 0.5f);
    int let_h = (int)((float)gl_let->h * s_let + 0.5f);
    int gap = 5;

    if (gl_acc && gl_oct) {
        /* Stacked accidental (upper-right) + octave digit (lower-right) */
        const float s_acc = 0.72f;
        const float s_oct = 0.86f;
        int acc_w = (int)((float)gl_acc->w * s_acc + 0.5f);
        int oct_w = (int)((float)gl_oct->w * s_oct + 0.5f);
        int oct_h = (int)((float)gl_oct->h * s_oct + 0.5f);
        int right_w = (acc_w > oct_w) ? acc_w : oct_w;
        int total_w = let_w + gap + right_w;
        int x_let = center_x - total_w / 2;
        int x_r = x_let + let_w + gap;

        mp_font_blit_glyph(fb, f48, gl_let, x_let, top_y, s_let, color, alpha);
        mp_font_blit_glyph(fb, f48, gl_acc, x_r, top_y - 2, s_acc, color, (uint8_t)((alpha * 235u) / 255u));
        mp_font_blit_glyph(fb, f48, gl_oct, x_r, top_y + let_h - oct_h, s_oct, color, (uint8_t)((alpha * 225u) / 255u));
    } else if (gl_oct) {
        /* Clean natural note e.g. A4 */
        const float s_oct = 1.24f;
        int oct_w = (int)((float)gl_oct->w * s_oct + 0.5f);
        int oct_h = (int)((float)gl_oct->h * s_oct + 0.5f);
        int total_w = let_w + gap + oct_w;
        int x_let = center_x - total_w / 2;
        int x_oct = x_let + let_w + gap;

        mp_font_blit_glyph(fb, f48, gl_let, x_let, top_y, s_let, color, alpha);
        mp_font_blit_glyph(fb, f48, gl_oct, x_oct, top_y + let_h - oct_h, s_oct, color, (uint8_t)((alpha * 235u) / 255u));
    } else {
        int x_let = center_x - let_w / 2;
        mp_font_blit_glyph(fb, f48, gl_let, x_let, top_y, s_let, color, alpha);
    }
}

/* ============================================================================
 * Lifecycle, DSP Tracking & Spring-Damped Needle Physics
 * ========================================================================== */
static void tn_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    tuner_state_t *st = (tuner_state_t *)state;
    if (!st) return;
    st->tab = (tab <= 1u) ? tab : 0u;
    st->smooth_cents = 0.0f;
    st->needle_cents = 0.0f;
    st->needle_vel = 0.0f;
    st->strobe_phase = 0.0f;
    st->idle_phase = 0.45f;
    st->lock_ms = 0u;
    st->locked_haptic = false;
    st->ref_tone_ms = 0u;
    st->last_midi = -1;
    st->last_hz = (float)tn_valid_a4(ctx);
    st->signal_hold_ms = 0u;
    st->ribbon_n = 0;
    st->samples_n = 0;
    st->sum_abs_c = 0.0f;
    st->sum_jit = 0.0f;
    st->prev_c = 0.0f;
    st->last_score = 0u;
    if (ctx && ctx->dsp) {
        ctx->dsp->a4_hz = tn_valid_a4(ctx);
    }
}

static void tn_exit(mp_ctx_t *ctx, void *state)
{
    tuner_state_t *st = (tuner_state_t *)state;
    if (st) {
        st->ref_tone_ms = 0u;
        st->lock_ms = 0u;
        st->locked_haptic = false;
    }
    if (ctx && ctx->audio) {
        mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void tn_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    tuner_state_t *st = (tuner_state_t *)state;
    if (!ctx || !st) return;
    const mp_dsp_t *d = ctx->dsp;

    float dt = mp_clampf((float)dt_ms * 0.001f, 0.001f, 0.050f);

    if (st->ref_tone_ms > dt_ms) st->ref_tone_ms -= dt_ms;
    else st->ref_tone_ms = 0u;

    bool live = (d != NULL && d->midi_note >= 0 && d->pitch_conf > 0.65f);
    float target_c = 0.0f;

    if (live) {
        if (st->last_midi != d->midi_note || st->signal_hold_ms == 0u) {
            st->smooth_cents = d->cents;
            st->lock_ms = 0u;
            st->locked_haptic = false;
        } else {
            st->smooth_cents = st->smooth_cents * 0.72f + d->cents * 0.28f;
        }
        st->last_midi = d->midi_note;
        st->last_hz = d->pitch_hz;
        st->signal_hold_ms = 450u;
        target_c = mp_clampf(st->smooth_cents, -50.0f, 50.0f);

        if (tn_absf(st->smooth_cents) <= 3.0f) {
            st->lock_ms += dt_ms;
            if (st->lock_ms >= 300u && !st->locked_haptic) {
                st->locked_haptic = true;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
            /* Lock optical strobe stationary once in-tune gate settles */
            if (st->lock_ms < 220u) {
                st->strobe_phase = tn_wrap_pos(
                    st->strobe_phase + st->smooth_cents * (float)dt_ms * 0.004f, 360.0f);
            }
        } else {
            st->lock_ms = 0u;
            st->locked_haptic = false;
            /* Drift strobe left when flat (<0) and right when sharp (>0) */
            st->strobe_phase = tn_wrap_pos(
                st->strobe_phase + st->smooth_cents * (float)dt_ms * 0.011f, 360.0f);
        }

        if (st->tab == 1u) {
            int8_t qc = (int8_t)mp_clampi((int)(st->smooth_cents + (st->smooth_cents >= 0.0f ? 0.5f : -0.5f)),
                                          -50, 50);
            if (st->ribbon_n < 100) {
                st->ribbon[st->ribbon_n++] = qc;
            } else {
                memmove(&st->ribbon[0], &st->ribbon[1], 99u);
                st->ribbon[99] = qc;
            }
            st->sum_abs_c += tn_absf(st->smooth_cents);
            if (st->samples_n > 0) st->sum_jit += tn_absf(st->smooth_cents - st->prev_c);
            st->prev_c = st->smooth_cents;
            st->samples_n++;
            float mean_dev = st->sum_abs_c / (float)st->samples_n;
            float mean_jit = st->sum_jit / (float)(st->samples_n > 1 ? st->samples_n - 1 : 1);
            int sc = 100 - (int)(mean_dev * 1.9f + mean_jit * 2.5f);
            st->last_score = (uint8_t)mp_clampi(sc, 0, 100);
        }
    } else {
        st->lock_ms = 0u;
        st->locked_haptic = false;
        if (st->signal_hold_ms > dt_ms) {
            st->signal_hold_ms -= dt_ms;
            target_c = mp_clampf(st->smooth_cents, -50.0f, 50.0f);
        } else {
            st->signal_hold_ms = 0u;
            st->last_midi = -1;
            st->smooth_cents *= 0.90f;
            /* Hold needle steadily at 0c while awaiting a pitched input. */
            st->idle_phase = tn_wrap_pos(st->idle_phase + dt * 1.55f, TN_TWO_PI_F);
            target_c = 0.0f;
        }
    }

    /* Damped 2nd-order spring physics for precision analog needle */
    const float omega = 15.5f;
    const float zeta = 0.84f;
    float acc = (target_c - st->needle_cents) * (omega * omega)
              - st->needle_vel * (2.0f * zeta * omega);
    st->needle_vel += acc * dt;
    st->needle_cents = mp_clampf(st->needle_cents + st->needle_vel * dt, -52.0f, 52.0f);
}

static void tn_play_ref_tone(mp_ctx_t *ctx, tuner_state_t *st)
{
    uint16_t a4 = tn_valid_a4(ctx);
    if (ctx && ctx->audio) {
        mp_audio_note(ctx->audio, MP_WAVE_SINE, (float)a4, 0.0f, 1200u, 0.45f);
    }
    st->ref_tone_ms = 1200u;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void save_hold_score(mp_ctx_t *ctx, tuner_state_t *st)
{
    if (!ctx || !st) return;
    if (st->samples_n > 5 && ctx->store) {
        if (ctx->store->octave_hold_count < 12u) {
            ctx->store->octave_hold_hist[ctx->store->octave_hold_count++] = st->last_score;
        } else {
            memmove(&ctx->store->octave_hold_hist[0], &ctx->store->octave_hold_hist[1], 11u);
            ctx->store->octave_hold_hist[11] = st->last_score;
        }
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Hold Score Saved" : "稳音成绩已记录");
        st->ribbon_n = 0;
        st->samples_n = 0;
        st->sum_abs_c = 0.0f;
        st->sum_jit = 0.0f;
        st->prev_c = 0.0f;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    } else {
        if (ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Hold note longer to save" : "请持续发声后再记录");
        }
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void tn_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    tuner_state_t *st = (tuner_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            tn_play_ref_tone(ctx, st);
        } else {
            save_hold_score(ctx, st);
        }
        return;
    }

    bool tap = ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP;
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
        ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        st->tab ^= 1u;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (tap && mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if ((tap || ev->type == MP_INP_LONG_PRESS) && ev->x >= 280 && ev->y < 52) {
        if (ctx->store) {
            uint16_t hz = tap ? tn_next_a4(ctx->store->octave_a4_hz) : 440u;
            ctx->store->octave_a4_hz = hz;
            if (ctx->dsp) ctx->dsp->a4_hz = hz;
            if (ctx->request_save) ctx->request_save(ctx);
        }
        if (st->ref_tone_ms > 0u) tn_play_ref_tone(ctx, st);
        else if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (!tap) return;

    /* Slim flat bottom tab line */
    int nt = mp_compact_tab_at(ev->x, ev->y, 2);
    if (nt >= 0) {
        st->tab = (uint8_t)nt;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Flat inline strip (y=386..428) */
    if (st->tab == 0u) {
        if (ev->y >= TN_STRIP_Y - 6 && ev->y <= TN_STRIP_Y + TN_STRIP_H + 4) {
            tn_play_ref_tone(ctx, st);
            return;
        }
    } else {
        if (ev->y >= TN_STRIP_Y - 6 && ev->y <= TN_STRIP_Y + TN_STRIP_H + 4) {
            if (ev->x < 240) {
                save_hold_score(ctx, st);
            } else {
                tn_play_ref_tone(ctx, st);
            }
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 16, 260, 220, 118)) {
            save_hold_score(ctx, st);
            return;
        }
    }
}

/* ============================================================================
 * Tab 0 Renderer: Semicircular Precision Analog Cent Gauge + Strobe Ring
 * ========================================================================== */
static void tn_render_tab0(const mp_ctx_t *ctx, const tuner_state_t *st, mp_canvas_t *fb)
{
    const mp_dsp_t *d = ctx->dsp;
    bool en = ctx->lang_en;
    uint16_t a4_hz = tn_valid_a4(ctx);

    bool live = (d && d->midi_note >= 0 && d->pitch_conf > 0.65f);
    bool tracking = live || (st->signal_hold_ms > 0u && st->last_midi >= 0);
    bool in_tune = tracking && (tn_absf(st->smooth_cents) <= 3.0f);
    bool locked = live && (st->lock_ms >= 300u);

    char note[16] = "A4";
    float disp_hz = (float)a4_hz;
    float disp_cents = 0.0f;

    if (tracking) {
        int midi_show = live ? (int)d->midi_note : (int)st->last_midi;
        bool use_flat = (ctx->store && ctx->store->octave_note_spell == 2u);
        mp_dsp_midi_name(midi_show, use_flat, note, sizeof(note));
        disp_hz = live ? d->pitch_hz : st->last_hz;
        disp_cents = st->smooth_cents;
    }

    float cx = (float)TN_CX;
    float cy = (float)TN_CY;
    float breath = 0.5f + 0.5f * mp_sinf(st->idle_phase);

    /* 1. Subtle dark anodized semicircular meter cavity & concentric hairlines */
    /* mp_gfx_arc uses 0 deg = 12 o'clock, clockwise positive */
    mp_gfx_arc(fb, cx, cy, 174.0f, 1.5f, -76.0f, 152.0f, TN_C_DIAL_RING, 200u);
    mp_gfx_arc(fb, cx, cy, 174.0f, 2.0f, -75.0f, 36.0f, TN_C_ORANGE, 115u);
    mp_gfx_arc(fb, cx, cy, 174.0f, 2.0f, 39.0f, 36.0f, TN_C_ORANGE, 115u);
    mp_gfx_arc(fb, cx, cy, 134.0f, 1.0f, -72.0f, 144.0f, TN_C_DIAL_INNER, 180u);
    mp_gfx_arc(fb, cx, cy, 88.0f, 1.0f, -68.0f, 136.0f, TN_C_DIAL_INNER, 150u);
    /* Architectural horizon baseline left & right of pivot */
    mp_gfx_hline(fb, 54, TN_CY, 168, TN_C_DIAL_RING, 210u);
    mp_gfx_hline(fb, 258, TN_CY, 168, TN_C_DIAL_RING, 210u);

    /* 2. Outer Rotating Optical Strobe Dots Ring (R=186, -78..+78 deg) */
    const float strobe_span = 156.0f;
    const float strobe_step = 6.5f;
    const int strobe_slots = 24;
    float phase_off = tracking ? tn_wrap_pos(st->strobe_phase, strobe_step) : 0.0f;
    uint16_t strobe_col = (!tracking || in_tune || locked) ? TN_C_EMERALD : TN_C_ORANGE;
    uint8_t strobe_base_a = tracking
        ? (locked ? 255u : (in_tune ? 235u : 220u))
        : (uint8_t)(120 + (int)(breath * 95.0f));

    for (int i = 0; i < strobe_slots; i++) {
        float deg = -78.0f + (float)i * strobe_step + phase_off;
        if (deg > 78.0f) deg -= strobe_span;
        float rad = (deg - 90.0f) * TN_DEG2RAD_F;
        float sx = cx + mp_cosf(rad) * (float)TN_R_STROBE;
        float sy = cy + mp_sinf(rad) * (float)TN_R_STROBE;

        /* Fade outer edges gracefully; highlight center gate when locked/standby */
        float edge_t = 1.0f - mp_clampf((tn_absf(deg) - 56.0f) / 24.0f, 0.0f, 1.0f);
        bool near_zero = (tn_absf(deg) < 9.0f);
        uint8_t da = (uint8_t)((float)strobe_base_a * edge_t);
        if (da < 18u) continue;

        float dot_r = near_zero ? 3.2f : 2.4f;
        uint16_t dcol = (near_zero && (!tracking || in_tune)) ? TN_C_EMERALD : strobe_col;
        if (locked || (!tracking && near_zero)) {
            mp_gfx_fill_circle(fb, sx, sy, dot_r + 2.8f, TN_C_EMERALD_GLOW, (uint8_t)(da / 3u));
        }
        mp_gfx_fill_circle(fb, sx, sy, dot_r, dcol, da);
    }

    /* 3. Center +/-3c Emerald Target Gate Arc & Index Diamond (0 deg = 12 o'clock) */
    mp_gfx_arc(fb, cx, cy, (float)TN_R_TICK_OUT, 6.0f, -4.8f, 9.6f,
               TN_C_EMERALD_GLOW, (locked || !tracking) ? 140u : 85u);
    mp_gfx_arc(fb, cx, cy, (float)TN_R_TICK_OUT, 2.5f, -4.5f, 9.0f,
               TN_C_EMERALD, 255u);

    /* 4. 51 Precision Radial Ticks along R=174 (-75..+75 deg, 2 cents/tick) */
    for (int idx = -25; idx <= 25; idx++) {
        int cents_i = idx * 2;
        float deg = (float)cents_i * 1.5f; /* -75..+75 deg */
        float rad = (deg - 90.0f) * TN_DEG2RAD_F;
        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);

        bool is_zero = (idx == 0);
        bool is_major = (idx % 5 == 0); /* every 10c: -50,-40,-30,-20,-10,0,+10,+20,+30,+40,+50 */
        bool is_gate = (abs(cents_i) <= 4);
        bool is_outer = (abs(cents_i) >= 26);

        float r_in = is_zero ? 152.0f : (is_major ? 156.0f : 164.0f);
        float r_out = (float)TN_R_TICK_OUT;
        float thick = is_zero ? 3.2f : (is_major ? 2.2f : 1.3f);

        uint16_t tcol = TN_C_TICK_MIN;
        if (is_gate) {
            tcol = TN_C_EMERALD;
        } else if (is_outer) {
            tcol = is_major ? TN_C_ORANGE : mp_rgb565(0x9E360Au);
        } else if (is_major) {
            tcol = TN_C_TICK_MAJ;
        }

        mp_gfx_line(fb, cx + ca * r_in, cy + sa * r_in,
                    cx + ca * r_out, cy + sa * r_out, thick, tcol, 255u);
    }

    /* Crisp emerald zero target apex triangle above 0c tick */
    mp_gfx_fill_tri(fb, cx - 5.5f, cy - 180.0f, cx + 5.5f, cy - 180.0f,
                    cx, cy - 171.0f, TN_C_EMERALD, 255u);

    /* Etched scale markers (-50, -20, +20, +50) & Flat/Sharp symbols */
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, 52, 242, 48, MP_ALIGN_CENTER, "-50", TN_C_ORANGE, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 380, 242, 48, MP_ALIGN_CENTER, "+50", TN_C_ORANGE, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 20, 212, 28, MP_ALIGN_CENTER, "♭", TN_C_ORANGE, 235u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 432, 212, 28, MP_ALIGN_CENTER, "♯", TN_C_ORANGE, 235u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 152, 148, 42, MP_ALIGN_CENTER, "-20", TN_C_DIM, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 286, 148, 42, MP_ALIGN_CENTER, "+20", TN_C_DIM, 220u);

    /* 5. Precision Tapered Needle sweeping from (240, 268) */
    float n_deg = mp_clampf(st->needle_cents, -51.0f, 51.0f) * 1.5f;
    float n_rad = (n_deg - 90.0f) * TN_DEG2RAD_F;
    float dx = mp_cosf(n_rad);
    float dy = mp_sinf(n_rad);
    float px = -dy;
    float py = dx;

    float tip_r = 166.0f;
    float tail_r = 13.0f;
    float tip_x = cx + dx * tip_r;
    float tip_y = cy + dy * tip_r;
    float tail_x = cx - dx * tail_r;
    float tail_y = cy - dy * tail_r;

    bool needle_green = (!tracking || in_tune || locked);
    uint16_t n_col = needle_green ? TN_C_EMERALD : TN_C_ORANGE;
    uint16_t n_glow = needle_green ? TN_C_EMERALD_GLOW : TN_C_ORANGE_HI;

    /* Soft phosphor halo behind needle */
    mp_gfx_line(fb, cx, cy, tip_x, tip_y, 7.0f, n_glow, locked ? 75u : 42u);
    /* Tapered metallic counterweight tail */
    mp_gfx_line(fb, cx, cy, tail_x, tail_y, 4.2f, TN_C_PIVOT_OUT, 245u);
    /* Sculpted tapered needle blade (base half-width 3.6px -> crisp 0.8px tip) */
    float bx0 = cx + px * 3.6f;
    float by0 = cy + py * 3.6f;
    float bx1 = cx - px * 3.6f;
    float by1 = cy - py * 3.6f;
    float tx0 = tip_x + px * 0.8f;
    float ty0 = tip_y + py * 0.8f;
    float tx1 = tip_x - px * 0.8f;
    float ty1 = tip_y - py * 0.8f;
    mp_gfx_fill_tri(fb, bx0, by0, bx1, by1, tx0, ty0, n_col, 255u);
    mp_gfx_fill_tri(fb, bx1, by1, tx1, ty1, tx0, ty0, n_col, 255u);
    /* Bright central spine highlight */
    mp_gfx_line(fb, cx + dx * 12.0f, cy + dy * 12.0f, tip_x, tip_y, 1.2f, MP_C_WHITE, 140u);

    /* Machined multi-ring pivot cap at (240, 268) */
    mp_gfx_fill_circle(fb, cx, cy, 12.0f, TN_C_PIVOT_OUT, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 12.0f, 1.2f, TN_C_SILVER, 160u);
    mp_gfx_fill_circle(fb, cx, cy, 7.5f, TN_C_PIVOT_IN, 255u);
    mp_gfx_fill_circle(fb, cx, cy, 4.0f, n_col, 255u);

    /* Recessed matte status plaque above pivot (masks needle stem cleanly) */
    const char *dial_status;
    uint16_t st_col;
    if (locked) {
        dial_status = en ? "IN TUNE" : "锁准";
        st_col = TN_C_EMERALD;
    } else if (tracking) {
        if (in_tune) {
            dial_status = en ? "CENTER" : "音准";
            st_col = TN_C_EMERALD;
        } else if (disp_cents < 0.0f) {
            dial_status = en ? "◀ FLAT" : "◀ 偏低";
            st_col = TN_C_ORANGE;
        } else {
            dial_status = en ? "SHARP ▶" : "偏高 ▶";
            st_col = TN_C_ORANGE;
        }
    } else {
        dial_status = en ? "STANDBY · CAL" : "校准待命";
        st_col = TN_C_EMERALD;
    }
    uint8_t st_alpha = tracking ? 245u : (uint8_t)(165 + (int)(breath * 80.0f));
    mp_gfx_fill_round_rect_a(fb, 170, 211, 140, 24, 6, TN_C_BG, 240u);
    mp_gfx_stroke_round_rect(fb, 170, 211, 140, 24, 6, 1, TN_C_DIAL_RING, 180u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 150, 214, 180, MP_ALIGN_CENTER, dial_status, st_col, st_alpha);

    /* Subtle haptic-lock dwell bar right above pivot (y=240, masked over needle) */
    mp_gfx_fill_round_rect(fb, 199, 238, 82, 8, 3, TN_C_BG);
    mp_gfx_fill_round_rect(fb, 202, 240, 76, 4, 2, TN_C_DIAL_RING);
    if (tracking && st->lock_ms > 0u) {
        int lw = mp_clampi((int)((st->lock_ms * 76u) / 300u), 6, 76);
        mp_gfx_fill_round_rect(fb, 240 - lw / 2, 240, lw, 4, 2, TN_C_EMERALD);
    } else if (!tracking) {
        int lw = 18 + (int)(breath * 14.0f);
        mp_gfx_fill_round_rect_a(fb, 240 - lw / 2, 240, lw, 4, 2, TN_C_EMERALD, 165u);
    }

    /* 6. Hero Lower Instrument Cluster (y=282..376): Freq | GIANT NOTE | Cents */
    uint16_t note_col = locked ? TN_C_EMERALD : (tracking ? MP_C_WHITE : mp_rgb565(0xE8F6EEu));
    uint8_t note_a = tracking ? 255u : (uint8_t)(215 + (int)(breath * 40.0f));
    tn_draw_giant_note(fb, TN_CX, 286, note, note_col, note_a);

    /* Left telemetry column: Frequency (Hz) */
    disp_hz = mp_clampf(disp_hz, 0.0f, 9999.0f);
    int hz10 = (int)(disp_hz * 10.0f + 0.5f);
    if (hz10 < 0) hz10 = 0;
    char hz_buf[32];
    snprintf(hz_buf, sizeof(hz_buf), "%d.%d Hz", hz10 / 10, hz10 % 10);
    mp_font_draw_aligned(fb, MP_FONT_SM, 20, 290, 144, MP_ALIGN_CENTER,
                         en ? "FREQ" : "频率", TN_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 20, 314, 144, MP_ALIGN_CENTER,
                         hz_buf, tracking ? MP_C_TEXT : TN_C_SILVER, 255u);

    /* Right telemetry column: Signed Cent Offset */
    float clamped_c = mp_clampf(disp_cents, -99.0f, 99.0f);
    int c10 = (int)(clamped_c * 10.0f + (clamped_c >= 0.0f ? 0.5f : -0.5f));
    char c_buf[32];
    if (!tracking) {
        snprintf(c_buf, sizeof(c_buf), "+0 c");
    } else {
        snprintf(c_buf, sizeof(c_buf), "%c%d.%d c",
                 c10 < 0 ? '-' : '+', abs(c10) / 10, abs(c10) % 10);
    }
    uint16_t cent_col = (!tracking || in_tune) ? TN_C_EMERALD : TN_C_ORANGE;
    mp_font_draw_aligned(fb, MP_FONT_SM, 316, 290, 144, MP_ALIGN_CENTER,
                         en ? "CENTS" : "音分", TN_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 316, 314, 144, MP_ALIGN_CENTER,
                         c_buf, cent_col, 255u);

    /* Crisp micro-status footer line (y=354..376) */
    char sub_buf[64];
    if (locked) {
        snprintf(sub_buf, sizeof(sub_buf), "%s",
                 en ? "LOCKED WITHIN ±3c" : "已锁准 ±3c · 音准极佳");
    } else if (tracking) {
        snprintf(sub_buf, sizeof(sub_buf),
                 en ? "LIVE YIN TRACKING · A4=%uHz" : "实时音高追踪 · A4=%uHz",
                 (unsigned)a4_hz);
    } else {
        snprintf(sub_buf, sizeof(sub_buf),
                 en ? "A4=%u.0Hz STANDBY · PLAY A NOTE" : "A4=%u.0Hz 待命校准 · 演奏单音",
                 (unsigned)a4_hz);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 354, 432, MP_ALIGN_CENTER,
                         sub_buf, locked ? TN_C_EMERALD : TN_C_DIM, 255u);

    /* 7. Flat Inline Reference Tone Strip (y=386..428, 1px top hairline) */
    mp_gfx_hline(fb, 20, TN_STRIP_Y, 440, TN_C_RULE, 255u);
    bool playing_ref = (st->ref_tone_ms > 0u);
    if (playing_ref) {
        mp_gfx_fill_rect(fb, 20, TN_STRIP_Y + 1, 440, TN_STRIP_H - 1, TN_C_STRIP_ACT);
        int prog_w = (int)((st->ref_tone_ms * 440u) / 1200u);
        mp_gfx_hline(fb, 20, TN_STRIP_Y, prog_w, TN_C_EMERALD, 255u);
    }

    /* Crisp play triangle icon + label + BOOT hint */
    int mid_y = TN_STRIP_Y + TN_STRIP_H / 2;
    mp_gfx_fill_tri(fb, 34.0f, (float)(mid_y - 7), 34.0f, (float)(mid_y + 7),
                    46.0f, (float)mid_y, playing_ref ? TN_C_EMERALD : TN_C_ORANGE, 255u);

    char ref_lbl[48];
    if (playing_ref) {
        snprintf(ref_lbl, sizeof(ref_lbl),
                 en ? "PLAYING A4 · %uHz" : "参考音 A4 发声中 · %uHz",
                 (unsigned)a4_hz);
    } else {
        snprintf(ref_lbl, sizeof(ref_lbl),
                 en ? "REF TONE A4 · %uHz" : "参考音 A4 · %uHz",
                 (unsigned)a4_hz);
    }
    mp_font_draw(fb, MP_FONT_BODY, 58, mid_y - mp_font_line_height(MP_FONT_BODY) / 2,
                 ref_lbl, playing_ref ? TN_C_EMERALD : MP_C_TEXT, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 350, mid_y - sm_lh / 2, 102, MP_ALIGN_RIGHT,
                         "BOOT", playing_ref ? TN_C_EMERALD : TN_C_DIM, 255u);
}

/* ============================================================================
 * Tab 1 Renderer: Scrolling +/-25c Cent-Stability Oscilloscope + 12-Run History
 * ========================================================================== */
static void tn_render_tab1(const mp_ctx_t *ctx, const tuner_state_t *st, mp_canvas_t *fb)
{
    const mp_dsp_t *d = ctx->dsp;
    bool en = ctx->lang_en;
    uint16_t a4_hz = tn_valid_a4(ctx);
    bool live = (d && d->midi_note >= 0 && d->pitch_conf > 0.65f);

    char note[16] = "A4";
    float disp_hz = (float)a4_hz;
    if (live) {
        bool use_flat = (ctx->store && ctx->store->octave_note_spell == 2u);
        mp_dsp_midi_name(d->midi_note, use_flat, note, sizeof(note));
        disp_hz = d->pitch_hz;
    } else if (st->last_midi >= 0) {
        bool use_flat = (ctx->store && ctx->store->octave_note_spell == 2u);
        mp_dsp_midi_name(st->last_midi, use_flat, note, sizeof(note));
        disp_hz = st->last_hz;
    }

    /* 1. Recessed +/-25c Stability Oscilloscope Viewport (y=54..252) */
    const int sx = TN_SCOPE_X;
    const int sy = TN_SCOPE_Y;
    const int sw = TN_SCOPE_W;
    const int sh = TN_SCOPE_H;
    const int mid_y = sy + sh / 2; /* y=153 = 0c */
    const float px_per_cent = 3.2f; /* +/-25c -> +/-80px (y=73..233 inside y=54..252) */

    mp_gfx_fill_round_rect(fb, sx, sy, sw, sh, 8, TN_C_SCOPE_BG);
    mp_gfx_stroke_round_rect(fb, sx, sy, sw, sh, 8, 1, TN_C_RULE, 255u);

    /* +/-3c Emerald in-tune target corridor band */
    int band_half = (int)(3.0f * px_per_cent + 0.5f); /* 10px */
    mp_gfx_fill_rect_a(fb, sx + 1, mid_y - band_half, sw - 2, band_half * 2, TN_C_EMERALD_DIM, 200u);

    /* Horizontal +/-25c, +/-10c, 0c graticule lines */
    int gy_p25 = mid_y - (int)(25.0f * px_per_cent);
    int gy_p10 = mid_y - (int)(10.0f * px_per_cent);
    int gy_m10 = mid_y + (int)(10.0f * px_per_cent);
    int gy_m25 = mid_y + (int)(25.0f * px_per_cent);

    mp_gfx_hline(fb, sx + 42, gy_p25, sw - 50, TN_C_SCOPE_GRID, 220u);
    mp_gfx_hline(fb, sx + 42, gy_p10, sw - 50, TN_C_SCOPE_GRID, 220u);
    mp_gfx_hline(fb, sx + 42, mid_y,  sw - 50, TN_C_EMERALD,    175u);
    mp_gfx_hline(fb, sx + 42, gy_m10, sw - 50, TN_C_SCOPE_GRID, 220u);
    mp_gfx_hline(fb, sx + 42, gy_m25, sw - 50, TN_C_SCOPE_GRID, 220u);

    /* Vertical time graticule lines */
    for (int col = 1; col < 8; col++) {
        int gx = sx + 42 + ((sw - 50) * col) / 8;
        mp_gfx_vline(fb, gx, sy + 14, sh - 28, TN_C_SCOPE_GRID, 150u);
    }

    /* Left-edge cent calibration scale labels */
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 2, gy_p25 - sm_lh / 2, 36, MP_ALIGN_RIGHT, "+25", TN_C_ORANGE, 185u);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 2, gy_p10 - sm_lh / 2, 36, MP_ALIGN_RIGHT, "+10", TN_C_DIM, 200u);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 2, mid_y  - sm_lh / 2, 36, MP_ALIGN_RIGHT, "0",   TN_C_EMERALD, 235u);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 2, gy_m10 - sm_lh / 2, 36, MP_ALIGN_RIGHT, "-10", TN_C_DIM, 200u);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 2, gy_m25 - sm_lh / 2, 36, MP_ALIGN_RIGHT, "-25", TN_C_ORANGE, 185u);

    /* Etched top HUD inside scope */
    disp_hz = mp_clampf(disp_hz, 0.0f, 9999.0f);
    int hz10 = (int)(disp_hz * 10.0f + 0.5f);
    if (hz10 < 0) hz10 = 0;
    char hud_l[40];
    snprintf(hud_l, sizeof(hud_l), "%s · %d.%dHz", note, hz10 / 10, hz10 % 10);
    mp_font_draw(fb, MP_FONT_SM, sx + 48, sy + 6, hud_l, live ? TN_C_EMERALD : TN_C_SILVER, 235u);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 220, sy + 6, sw - 232, MP_ALIGN_RIGHT,
                         st->ribbon_n > 0 ? "±25c BAND" : (en ? "STANDBY · ±25c" : "待命 · ±25c"),
                         TN_C_DIM, 220u);

    /* Plot live scrolling trace or subtle breathing calibration baseline */
    const float trace_x0 = (float)(sx + 46);
    const float trace_step = (float)(sw - 58) / 99.0f;

    if (st->ribbon_n > 1) {
        float last_px = trace_x0;
        float last_py = (float)mid_y;
        uint16_t last_col = TN_C_EMERALD;
        for (int i = 1; i < st->ribbon_n; i++) {
            float c0 = mp_clampf((float)st->ribbon[i - 1], -26.0f, 26.0f);
            float c1 = mp_clampf((float)st->ribbon[i], -26.0f, 26.0f);
            float px0 = trace_x0 + (float)(i - 1) * trace_step;
            float py0 = (float)mid_y - c0 * px_per_cent;
            float px1 = trace_x0 + (float)i * trace_step;
            float py1 = (float)mid_y - c1 * px_per_cent;
            bool ok_seg = (abs((int)st->ribbon[i]) <= 5);
            uint16_t scol = ok_seg ? TN_C_EMERALD : TN_C_ORANGE;
            uint16_t gcol = ok_seg ? TN_C_EMERALD_GLOW : TN_C_ORANGE_HI;
            mp_gfx_line(fb, px0, py0, px1, py1, 5.0f, gcol, 72u);
            mp_gfx_line(fb, px0, py0, px1, py1, 2.2f, scol, 255u);
            last_px = px1;
            last_py = py1;
            last_col = scol;
        }
        mp_gfx_fill_circle(fb, last_px, last_py, 6.0f, last_col, 85u);
        mp_gfx_fill_circle(fb, last_px, last_py, 3.0f, MP_C_WHITE, 255u);
    } else {
        /* Flat zero-cent baseline while waiting for a sustained tone. */
        mp_gfx_line(fb, trace_x0, (float)mid_y, trace_x0 + (float)(sw - 58), (float)mid_y,
                    1.4f, TN_C_EMERALD, 90u);
    }

    /* 2. Flat Hairline-Divided Telemetry & 12-Run History (y=262..376) */
    mp_gfx_vline(fb, 240, 266, 108, TN_C_RULE, 255u);

    /* Left half: Hold Score + Dev/Jit telemetry */
    mp_font_draw(fb, MP_FONT_SM, 24, 264, en ? "HOLD SCORE" : "稳音评分", TN_C_DIM, 255u);
    char sc_buf[32];
    snprintf(sc_buf, sizeof(sc_buf), "%u", (unsigned)st->last_score);
    uint16_t sc_col = (st->last_score >= 80u) ? TN_C_EMERALD : ((st->last_score > 0u) ? TN_C_ORANGE : TN_C_SILVER);
    mp_font_draw(fb, MP_FONT_DISP_48, 22, 290, sc_buf, sc_col, 255u);

    int dev10 = 0;
    int jit10 = 0;
    if (st->samples_n > 0) {
        dev10 = (int)((st->sum_abs_c / (float)st->samples_n) * 10.0f + 0.5f);
        if (st->samples_n > 1) {
            jit10 = (int)((st->sum_jit / (float)(st->samples_n - 1)) * 10.0f + 0.5f);
        }
    }
    char stat_buf[48];
    snprintf(stat_buf, sizeof(stat_buf),
             en ? "DEV %d.%dc · JIT %d.%dc" : "偏差 %d.%dc · 抖动 %d.%dc",
             dev10 / 10, dev10 % 10, jit10 / 10, jit10 % 10);
    mp_font_draw(fb, MP_FONT_SM, 24, 352, stat_buf, TN_C_SILVER, 235u);

    /* Right half: 12-Run History Histogram */
    mp_font_draw(fb, MP_FONT_SM, 256, 264, en ? "12-RUN HISTORY" : "历史 12 次记录", TN_C_DIM, 255u);
    /* 80-pt emerald target hairline across histogram */
    int hist_base = 368;
    int hist_h = 74;
    int line80_y = hist_base - (hist_h * 80) / 100;
    mp_gfx_hline(fb, 256, line80_y, 200, TN_C_EMERALD_DIM, 220u);
    mp_gfx_hline(fb, 256, hist_base, 200, TN_C_RULE, 220u);

    for (int i = 0; i < 12; i++) {
        uint8_t hs = ctx->store ? ctx->store->octave_hold_hist[i] : 0u;
        int bh = (hs > 0u) ? mp_clampi(((int)hs * hist_h) / 100, 5, hist_h) : 3;
        uint16_t bcol = (hs >= 80u) ? TN_C_EMERALD : ((hs > 0u) ? TN_C_ORANGE : TN_C_DIAL_RING);
        mp_gfx_fill_round_rect(fb, 258 + i * 16, hist_base - bh, 11, bh, 2, bcol);
    }

    /* 3. Flat Inline Action Strip (y=386..428, 1px top hairline): Save | Ref Tone */
    mp_gfx_hline(fb, 20, TN_STRIP_Y, 440, TN_C_RULE, 255u);
    mp_gfx_vline(fb, 240, TN_STRIP_Y + 9, TN_STRIP_H - 18, TN_C_RULE, 220u);
    int strip_mid_y = TN_STRIP_Y + TN_STRIP_H / 2;
    int body_lh = mp_font_line_height(MP_FONT_BODY);

    mp_font_draw_aligned(fb, MP_FONT_BODY, 22, strip_mid_y - body_lh / 2, 212, MP_ALIGN_CENTER,
                         en ? "SAVE (BOOT)" : "记录成绩 (BOOT)",
                         (st->samples_n > 5) ? TN_C_EMERALD : TN_C_SILVER, 255u);

    char ref_s[32];
    snprintf(ref_s, sizeof(ref_s), en ? "▶ REF %uHz" : "▶ 参考音 A4", (unsigned)a4_hz);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 246, strip_mid_y - body_lh / 2, 212, MP_ALIGN_CENTER,
                         ref_s, (st->ref_tone_ms > 0u) ? TN_C_EMERALD : TN_C_ORANGE, 255u);
}

static void tn_draw_slim_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab)
{
    const char *tabs[] = {en ? "Tuner" : "调音表", en ? "Pitch hold" : "稳音轨"};
    mp_compact_tabs(fb, tabs, 2, active_tab);
}

static void tn_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const tuner_state_t *st = (const tuner_state_t *)state;
    bool en = ctx->lang_en;
    uint16_t a4_hz = tn_valid_a4(ctx);

    mp_canvas_clear(fb, TN_C_BG);

    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    mp_compact_header_left(fb, en ? "OCTAVE TUNER" : "OCTAVE 调音", 280, MP_C_TEXT);

    char a4_buf[32];
    snprintf(a4_buf, sizeof(a4_buf), "A4=%uHz", (unsigned)a4_hz);
    mp_font_draw_aligned(fb, MP_FONT_SM, 280, 28 - sm_lh / 2, 170, MP_ALIGN_RIGHT,
                         a4_buf, (a4_hz == 440u) ? TN_C_SILVER : TN_C_ORANGE, 255u);

    if (st->tab == 0u) {
        tn_render_tab0(ctx, st, fb);
    } else {
        tn_render_tab1(ctx, st, fb);
    }

    tn_draw_slim_tabs(fb, en, st->tab);
}

static bool tn_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action, int32_t p1, const char *p2, char *reply, size_t cap)
{
    (void)p1;
    (void)p2;
    tuner_state_t *st = (tuner_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "tuner_ref") == 0) {
        tn_play_ref_tone(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "ref A4=%uHz", (unsigned)tn_valid_a4(ctx));
        return true;
    }
    if (strcmp(action, "drone_stop") == 0) {
        if (ctx->audio) {
            mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
        }
        if (reply && cap > 0u) snprintf(reply, cap, "drone stopped");
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_tuner = {
    .id = MP_APP_TUNER,
    .slug = "tuner",
    .name_zh = "调音",
    .name_en = "Tuner",
    .icon = MP_ICO_TUNER,
    .page = 3,
    .slot = 0,
    .flags = MP_APP_FLAG_NEEDS_MIC | MP_APP_FLAG_KEEP_AWAKE,
    .state_size = sizeof(tuner_state_t),
    .on_enter = tn_enter,
    .on_exit = tn_exit,
    .on_input = tn_input,
    .on_tick = tn_tick,
    .on_render = tn_render,
    .on_mcp_cmd = tn_mcp_cmd,
};
