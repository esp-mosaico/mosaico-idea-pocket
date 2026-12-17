// SPDX-License-Identifier: Apache-2.0
/**
 * Page 4 Slot 5: OCTAVE Acoustic Lab — Tektronix CRT Vector Oscilloscope & Pitch-Range Plotter.
 *  - Tab 0 (SCOPE): Full-width 8x6 Tektronix precision graticule CRT with dual-pass phosphor
 *                   bloom, 4 vector modes (WAVE / FFT / X-Y Lissajous / RADIAL), alive CAL/LIVE
 *                   trace, etched corner telemetry HUD, and BOOT freeze/hold
 *  - Tab 1 (RANGE): C2..C6 horizontal DAW piano-roll frequency ladder + live phosphor pitch
 *                   cursor needle + vocal span caliper bar + voice-type classification
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_dsp.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_music_theory.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Tektronix P31 Phosphor CRT & Braun OLED Palette
 * ========================================================================== */
#define SC_C_BG          MP_C_BG
#define SC_C_CRT_GLASS   mp_rgb565(0x060D09u)
#define SC_C_CRT_BEZEL   mp_rgb565(0x1C3528u)
#define SC_C_GRID        mp_rgb565(0x132B1Eu)
#define SC_C_AXIS        mp_rgb565(0x214D36u)
#define SC_C_HUD         mp_rgb565(0x61AA83u)
#define SC_C_PHOS_GLOW   mp_rgb565(0x00B85Cu)
#define SC_C_PHOS_MID    mp_rgb565(0x00E676u)
#define SC_C_PHOS_CORE   mp_rgb565(0x6BFFB8u)
#define SC_C_PHOS_HOT    mp_rgb565(0xD8FFEEu)
#define SC_C_AMBER       mp_rgb565(0xFF5500u)
#define SC_C_AMBER_BG    mp_rgb565(0x241209u)
#define SC_C_CTRL_BG     mp_rgb565(0x101312u)
#define SC_C_CTRL_EDGE   mp_rgb565(0x232E28u)
#define SC_C_DIM         mp_rgb565(0x6E7674u)
#define SC_C_SILVER      mp_rgb565(0x9BA6A1u)
#define SC_C_SLOT_DARK   mp_rgb565(0x0B1912u)

/* Layout geometry (480x480 with R60 corner safe zones) */
enum {
    SC_CRT_X     = 16,
    SC_CRT_Y     = 50,
    SC_CRT_W     = 448,
    SC_CRT_H     = 338, /* y=50..388 */

    SC_GRID_X    = 24,
    SC_GRID_Y    = 58,
    SC_GRID_W    = 432, /* 8 cols * 54px */
    SC_GRID_H    = 322, /* 6 rows (~53.7px) */
    SC_GRID_CX   = 240,
    SC_GRID_CY   = 219,

    SC_CTRL_Y    = 396,
    SC_CTRL_H    = 32,  /* y=396..428 */
};

typedef struct {
    uint8_t tab;            /* 0=SCOPE, 1=RANGE */
    uint8_t view;           /* 0=WAVE, 1=FFT, 2=X-Y, 3=RADIAL */
    bool frozen;
    int16_t frozen_wave[128];
    float frozen_bands[32];
    float frozen_peaks[32];
    float frozen_chroma[12];
    float frozen_rms;
    float frozen_db;
    float frozen_pitch_hz;
    float frozen_pitch_conf;
    int8_t frozen_midi;
    uint32_t frozen_ms;
    uint32_t ref_tone_ms;
    float smooth_midi;
    bool smooth_valid;
} scope_state_t;

_Static_assert(sizeof(scope_state_t) <= MP_APP_STATE_ARENA_BYTES, "scope_state_t exceeds arena");

static bool sc_has_live_signal(const scope_state_t *st)
{
    if (st->frozen_rms > -56.0f) return true;
    int peak = 0;
    for (int i = 0; i < 128; i += 2) {
        int a = st->frozen_wave[i] < 0 ? -(int)st->frozen_wave[i] : (int)st->frozen_wave[i];
        if (a > peak) peak = a;
    }
    if (peak > 180) return true;
    for (int i = 0; i < 32; i++) {
        if (st->frozen_bands[i] > 0.08f) return true;
    }
    return false;
}

/* Build display vectors strictly from captured mic DSP state (zero synthetic signal). */
static void sc_build_display_signal(const scope_state_t *st, bool live,
                                    float out_wave[128], float out_bands[32],
                                    float out_peaks[32], float out_chroma[12],
                                    int *out_peak_hz)
{
    if (live) {
        for (int i = 0; i < 128; i++) {
            out_wave[i] = mp_clampf((float)st->frozen_wave[i] * (1.0f / 26000.0f), -1.0f, 1.0f);
        }
        int best_b = 4;
        float best_v = 0.0f;
        for (int i = 0; i < 32; i++) {
            out_bands[i] = mp_clampf(st->frozen_bands[i], 0.0f, 1.0f);
            out_peaks[i] = mp_clampf(st->frozen_peaks[i], out_bands[i], 1.0f);
            if (out_bands[i] > best_v) { best_v = out_bands[i]; best_b = i; }
        }
        for (int i = 0; i < 12; i++) out_chroma[i] = mp_clampf(st->frozen_chroma[i], 0.0f, 1.0f);

        if (st->frozen_pitch_conf > 0.55f && st->frozen_pitch_hz > 40.0f &&
            st->frozen_pitch_hz < 20000.0f) {
            *out_peak_hz = (int)(st->frozen_pitch_hz + 0.5f);
        } else {
            int bin_hz = (best_b < 16) ? ((best_b + 1) * 63) : (1000 + (best_b - 15) * 420);
            *out_peak_hz = bin_hz;
        }
        return;
    }

    memset(out_wave, 0, sizeof(float) * 128u);
    memset(out_bands, 0, sizeof(float) * 32u);
    memset(out_peaks, 0, sizeof(float) * 32u);
    memset(out_chroma, 0, sizeof(float) * 12u);
    *out_peak_hz = 0;
}

static void sc_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    scope_state_t *st = (scope_state_t *)state;
    if (!st) return;
    st->tab = (tab <= 1u) ? tab : 0u;
    st->view = (st->view < 4u) ? st->view : 0u;
    st->frozen = false;
    memset(st->frozen_wave, 0, sizeof(st->frozen_wave));
    memset(st->frozen_bands, 0, sizeof(st->frozen_bands));
    memset(st->frozen_peaks, 0, sizeof(st->frozen_peaks));
    memset(st->frozen_chroma, 0, sizeof(st->frozen_chroma));
    st->frozen_rms = -68.0f;
    st->frozen_db = 32.0f;
    st->frozen_pitch_hz = 0.0f;
    st->frozen_pitch_conf = 0.0f;
    st->frozen_midi = -1;
    st->frozen_ms = ctx ? ctx->now_ms : 0u;
    st->ref_tone_ms = 0u;
    st->smooth_midi = 0.0f;
    st->smooth_valid = false;
}

static void sc_exit(mp_ctx_t *ctx, void *state)
{
    scope_state_t *st = (scope_state_t *)state;
    if (st) {
        st->ref_tone_ms = 0u;
    }
    if (ctx && ctx->audio) {
        mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void sc_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    scope_state_t *st = (scope_state_t *)state;
    if (!st) return;
    if (st->ref_tone_ms > dt_ms) st->ref_tone_ms -= dt_ms;
    else st->ref_tone_ms = 0u;
    if (!ctx || !ctx->dsp) return;
    const mp_dsp_t *d = ctx->dsp;

    if (!st->frozen) {
        for (int i = 0; i < 128; i++) st->frozen_wave[i] = d->scope_wave[i];
        for (int i = 0; i < 32; i++) {
            st->frozen_bands[i] = d->bands32[i];
            st->frozen_peaks[i] = d->peaks32[i];
        }
        for (int i = 0; i < 12; i++) st->frozen_chroma[i] = d->chroma12[i];
        st->frozen_rms = d->rms_dbfs;
        st->frozen_db = d->db_fast;
        st->frozen_pitch_hz = d->pitch_hz;
        st->frozen_pitch_conf = d->pitch_conf;
        st->frozen_midi = d->midi_note;
        st->frozen_ms = ctx->now_ms;
    }

    if (d->midi_note >= 36 && d->midi_note <= 84 && d->pitch_conf > 0.55f) {
        float exact = (float)d->midi_note + mp_clampf(d->cents, -50.0f, 50.0f) * 0.01f;
        if (!st->smooth_valid) {
            st->smooth_midi = exact;
            st->smooth_valid = true;
        } else {
            st->smooth_midi = st->smooth_midi * 0.65f + exact * 0.35f;
        }
    } else {
        st->smooth_valid = false;
    }

    if (st->tab == 1u && !st->ref_tone_ms && ctx->store &&
        d->midi_note >= 36 && d->midi_note <= 88 && d->pitch_conf > 0.72f) {
        bool changed = false;
        if (ctx->store->octave_range_lo == 0u || (uint8_t)d->midi_note < ctx->store->octave_range_lo) {
            ctx->store->octave_range_lo = (uint8_t)d->midi_note;
            changed = true;
        }
        if ((uint8_t)d->midi_note > ctx->store->octave_range_hi) {
            ctx->store->octave_range_hi = (uint8_t)d->midi_note;
            changed = true;
        }
        if (changed && ctx->request_save) ctx->request_save(ctx);
    }
}

static void sc_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    scope_state_t *st = (scope_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            st->frozen = !st->frozen;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (ctx->store) {
            ctx->store->octave_range_lo = 0u;
            ctx->store->octave_range_hi = 0u;
            if (ctx->request_save) ctx->request_save(ctx);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        return;
    }

    if (st->tab == 0u && ev->type == MP_INP_LONG_PRESS &&
        mp_ui_hit_rect(ev->x, ev->y, SC_CRT_X, SC_CRT_Y, SC_CRT_W, SC_CRT_H)) {
        st->frozen = !st->frozen;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }

    /* Swipe left/right cycles oscilloscope visual modes on Tab 0 */
    if (st->tab == 0u && (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT)) {
        if (ev->type == MP_INP_SWIPE_LEFT) st->view = (uint8_t)((st->view + 1u) % 4u);
        else st->view = (uint8_t)((st->view + 3u) % 4u);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Slim top header: back (<) left, mode/reset right */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (ev->x >= 310 && ev->y < 50) {
        if (st->tab == 0u) {
            st->view = (uint8_t)((st->view + 1u) % 4u);
        } else if (ctx->store) {
            ctx->store->octave_range_lo = 0u;
            ctx->store->octave_range_hi = 0u;
            if (ctx->request_save) ctx->request_save(ctx);
        }
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Slim flat bottom tab line */
    int nt = mp_compact_tab_at(ev->x, ev->y, 2);
    if (nt >= 0) {
        st->tab = (uint8_t)nt;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (st->tab == 0u) {
        /* Tap CRT viewport -> cycle visual mode */
        if (mp_ui_hit_rect(ev->x, ev->y, SC_CRT_X, SC_CRT_Y, SC_CRT_W, SC_CRT_H)) {
            st->view = (uint8_t)((st->view + 1u) % 4u);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Slim flat controls (y=396..428): Left=Freeze, Right=Mode */
        if (mp_ui_hit_rect(ev->x, ev->y, 16, SC_CTRL_Y - 4, 218, SC_CTRL_H + 8)) {
            st->frozen = !st->frozen;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 246, SC_CTRL_Y - 4, 218, SC_CTRL_H + 8)) {
            st->view = (uint8_t)((st->view + 1u) % 4u);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    } else {
        /* Tab 1 slim flat controls (y=396..428): Left=Reset, Right=Ref Tone A4 */
        if (mp_ui_hit_rect(ev->x, ev->y, 16, SC_CTRL_Y - 4, 218, SC_CTRL_H + 8)) {
            if (ctx->store) {
                ctx->store->octave_range_lo = 0u;
                ctx->store->octave_range_hi = 0u;
                if (ctx->request_save) ctx->request_save(ctx);
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 246, SC_CTRL_Y - 4, 218, SC_CTRL_H + 8)) {
            uint16_t a4 = (ctx->store && ctx->store->octave_a4_hz >= 415u && ctx->store->octave_a4_hz <= 446u)
                        ? ctx->store->octave_a4_hz : 440u;
            if (ctx->audio) {
                mp_audio_note(ctx->audio, MP_WAVE_SINE, (float)a4, 0.0f, 1000u, 0.42f);
            }
            st->ref_tone_ms = 1000u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    }
}

static void sc_draw_graticule(mp_canvas_t *fb)
{
    /* Recessed CRT glass & subtle perimeter bezel */
    mp_gfx_fill_round_rect(fb, SC_CRT_X, SC_CRT_Y, SC_CRT_W, SC_CRT_H, 10, SC_C_CRT_GLASS);
    mp_gfx_stroke_round_rect(fb, SC_CRT_X, SC_CRT_Y, SC_CRT_W, SC_CRT_H, 10, 1, SC_C_CRT_BEZEL, 255u);

    /* 8x6 Precision Tektronix Graticule Grid */
    for (int col = 0; col <= 8; col++) {
        int gx = SC_GRID_X + col * 54;
        bool center = (col == 4);
        mp_gfx_vline(fb, gx, SC_GRID_Y, SC_GRID_H,
                     center ? SC_C_AXIS : SC_C_GRID, center ? 235u : 205u);
    }
    for (int row = 0; row <= 6; row++) {
        int gy = SC_GRID_Y + (row * SC_GRID_H) / 6;
        bool center = (row == 3);
        mp_gfx_hline(fb, SC_GRID_X, gy, SC_GRID_W,
                     center ? SC_C_AXIS : SC_C_GRID, center ? 235u : 205u);
    }

    /* 20% Micro-Ticks along BOTH Center Axes (5 subdivisions per major div!) */
    for (int i = 0; i <= 40; i++) {
        if (i % 5 == 0) continue;
        int tx = SC_GRID_X + (i * SC_GRID_W) / 40;
        mp_gfx_vline(fb, tx, SC_GRID_CY - 4, 9, SC_C_AXIS, 225u);
    }
    for (int i = 0; i <= 30; i++) {
        if (i % 5 == 0) continue;
        int ty = SC_GRID_Y + (i * SC_GRID_H) / 30;
        mp_gfx_hline(fb, SC_GRID_CX - 4, ty, 9, SC_C_AXIS, 225u);
    }

    /* Right-edge trigger reference carat at center axis */
    mp_gfx_fill_tri(fb, 456.0f, (float)(SC_GRID_CY - 5),
                    456.0f, (float)(SC_GRID_CY + 5),
                    449.0f, (float)SC_GRID_CY,
                    SC_C_AMBER, 215u);
}

static void sc_render_tab0(mp_ctx_t *ctx, const scope_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    bool live = sc_has_live_signal(st);

    float wave[128], bands[32], peaks[32], chroma[12];
    int peak_hz = 0;
    sc_build_display_signal(st, live, wave, bands, peaks, chroma, &peak_hz);

    sc_draw_graticule(fb);

    /* Clip all CRT traces strictly inside graticule glass */
    mp_rect_t saved_clip = fb->clip;
    mp_canvas_set_clip(fb, SC_GRID_X, SC_GRID_Y, SC_GRID_W, SC_GRID_H);

    uint16_t glow_col = st->frozen ? SC_C_AMBER : SC_C_PHOS_GLOW;
    uint16_t core_col = st->frozen ? mp_rgb565(0xFF9C54u) : SC_C_PHOS_CORE;
    uint16_t mid_col  = st->frozen ? SC_C_AMBER : SC_C_PHOS_MID;

    if (st->view == 0u) {
        /* Mode 0: WAVE — Dual-Pass Phosphor Bloom Oscilloscope Trace */
        float step_x = (float)SC_GRID_W / 127.0f;
        /* Pass 1: Wide translucent phosphor bloom (64 segments for crisp 60fps perf) */
        float bx0 = (float)SC_GRID_X;
        float by0 = (float)SC_GRID_CY - wave[0] * 108.0f;
        for (int i = 2; i < 128; i += 2) {
            float bx1 = (float)SC_GRID_X + (float)i * step_x;
            float by1 = (float)SC_GRID_CY - wave[i] * 108.0f;
            mp_gfx_line(fb, bx0, by0, bx1, by1, 6.4f, glow_col, 54u);
            bx0 = bx1;
            by0 = by1;
        }
        /* Pass 2: Razor-bright phosphor core trace */
        float px0 = (float)SC_GRID_X;
        float py0 = (float)SC_GRID_CY - wave[0] * 108.0f;
        for (int i = 1; i < 128; i++) {
            float px1 = (float)SC_GRID_X + (float)i * step_x;
            float py1 = (float)SC_GRID_CY - wave[i] * 108.0f;
            mp_gfx_line(fb, px0, py0, px1, py1, 2.0f, core_col, 255u);
            px0 = px1;
            py0 = py1;
        }
        /* Luminous CRT electron beam spot at right end */
        mp_gfx_fill_circle(fb, px0, py0, 7.5f, mid_col, 75u);
        mp_gfx_fill_circle(fb, px0, py0, 3.0f, SC_C_PHOS_HOT, 255u);

    } else if (st->view == 1u) {
        /* Mode 1: FFT — 32-Band Precision Phosphor Spectrum Analyzer + Peak Hold */
        const int base_y = 336;
        const int max_h = 236;
        for (int i = 0; i < 32; i++) {
            int bx = 32 + i * 13;
            mp_gfx_fill_rect(fb, bx, base_y - max_h, 9, max_h, SC_C_SLOT_DARK);
            if (!live && bands[i] <= 0.001f && peaks[i] <= 0.001f) continue;
            int bh = mp_clampi((int)(bands[i] * (float)max_h), 3, max_h);
            int top_y = base_y - bh;
            /* Outer glow bloom + phosphor body + hot crest */
            mp_gfx_fill_rect_a(fb, bx - 1, top_y - 1, 11, bh + 2, glow_col, 55u);
            mp_gfx_fill_rect(fb, bx, top_y, 9, bh, (bh > 155) ? core_col : mid_col);
            mp_gfx_fill_rect(fb, bx, top_y, 9, 3, SC_C_PHOS_HOT);
            /* Floating amber peak-hold cap */
            int ph = mp_clampi((int)(peaks[i] * (float)max_h), bh, max_h);
            mp_gfx_fill_rect(fb, bx, base_y - ph, 9, 2, SC_C_AMBER);
        }
        /* Frequency axis ticks */
        static const int k_fx[5] = {34, 126, 224, 326, 412};
        static const char *const k_fl[5] = {"100", "500", "1k", "4k", "8k"};
        for (int i = 0; i < 5; i++) {
            mp_font_draw(fb, MP_FONT_SM, k_fx[i], 338, k_fl[i], SC_C_HUD, 200u);
        }

    } else if (st->view == 2u) {
        /* Mode 2: X-Y Lissajous Vector Phase CRT */
        mp_gfx_stroke_circle(fb, (float)SC_GRID_CX, (float)SC_GRID_CY, 114.0f, 1.0f, SC_C_AXIS, 150u);
        if (live) {
            const int pts = 96;
            float prev_x = 0.0f, prev_y = 0.0f;
            for (int i = 0; i <= pts; i++) {
                int idx = (i * 127) / pts;
                int lag = (idx + 24) & 127;
                float px = (float)SC_GRID_CX + wave[idx] * 116.0f;
                float py = (float)SC_GRID_CY - wave[lag] * 106.0f;
                if (i > 0) {
                    if ((i & 1) == 0) {
                        mp_gfx_line(fb, prev_x, prev_y, px, py, 6.0f, glow_col, 55u);
                    }
                    mp_gfx_line(fb, prev_x, prev_y, px, py, 2.0f, core_col, 245u);
                }
                prev_x = px;
                prev_y = py;
            }
            mp_gfx_fill_circle(fb, prev_x, prev_y, 6.5f, mid_col, 85u);
            mp_gfx_fill_circle(fb, prev_x, prev_y, 2.6f, SC_C_PHOS_HOT, 255u);
        } else {
            mp_gfx_fill_circle(fb, (float)SC_GRID_CX, (float)SC_GRID_CY, 5.5f, mid_col, 70u);
            mp_gfx_fill_circle(fb, (float)SC_GRID_CX, (float)SC_GRID_CY, 2.2f, SC_C_PHOS_HOT, 190u);
        }

    } else {
        /* Mode 3: RADIAL — Polar Vector Acoustic Oscilloscope + 12-Chroma Spokes */
        const float rcx = (float)SC_GRID_CX;
        const float rcy = (float)SC_GRID_CY;
        mp_gfx_stroke_circle(fb, rcx, rcy, 48.0f, 1.0f, SC_C_AXIS, 175u);
        mp_gfx_stroke_circle(fb, rcx, rcy, 96.0f, 1.0f, SC_C_AXIS, 195u);
        for (int i = 0; i < 12; i++) {
            float ang = (float)i * (6.28318531f / 12.0f) - 1.57079633f;
            float ca = mp_cosf(ang), sa = mp_sinf(ang);
            float clen = 96.0f + chroma[i] * 22.0f;
            mp_gfx_line(fb, rcx + ca * 96.0f, rcy + sa * 96.0f,
                        rcx + ca * clen, rcy + sa * clen,
                        3.0f, chroma[i] > 0.55f ? SC_C_AMBER : SC_C_HUD, 220u);
        }
        const int segs = 96;
        float first_x = 0.0f, first_y = 0.0f, prev_x = 0.0f, prev_y = 0.0f;
        for (int i = 0; i < segs; i++) {
            float ang = (float)i * (6.28318531f / (float)segs) - 1.57079633f;
            int wi = (i * 128) / segs;
            float r = 70.0f + wave[wi] * 28.0f;
            float px = rcx + mp_cosf(ang) * r;
            float py = rcy + mp_sinf(ang) * r;
            if (i == 0) {
                first_x = px;
                first_y = py;
            } else {
                if ((i & 1) == 0) mp_gfx_line(fb, prev_x, prev_y, px, py, 5.8f, glow_col, 55u);
                mp_gfx_line(fb, prev_x, prev_y, px, py, 2.0f, core_col, 250u);
            }
            prev_x = px;
            prev_y = py;
        }
        mp_gfx_line(fb, prev_x, prev_y, first_x, first_y, 2.0f, core_col, 250u);
        mp_gfx_fill_circle(fb, rcx, rcy, 3.0f, SC_C_HUD, 220u);
    }

    fb->clip = saved_clip;

    /* Corner Crisp Lab HUD Etched Inside CRT Bezel */
    static const char *const k_tl[4] = {
        "10ms/DIV · 16kHz",
        "250Hz/DIV · 8kHz",
        "X-Y CH1/2 · 90°",
        "360° POLAR · 16kHz",
    };
    mp_font_draw(fb, MP_FONT_SM, 32, 62, k_tl[st->view & 3u], SC_C_HUD, 235u);

    char tr[48];
    const char *src_tag = st->frozen ? "HOLD" : (live ? "LIVE" : "IDLE");
    if (peak_hz > 0) {
        snprintf(tr, sizeof(tr), "PEAK %dHz · %s", peak_hz, src_tag);
    } else {
        snprintf(tr, sizeof(tr), "PEAK -- · %s", src_tag);
    }
    uint16_t tr_col = st->frozen ? SC_C_AMBER : (live ? SC_C_PHOS_CORE : SC_C_DIM);
    int tr_w = mp_font_measure(MP_FONT_SM, tr);
    mp_gfx_fill_circle(fb, (float)(446 - tr_w - 9), 71.0f, 3.5f, tr_col, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 224, 62, 224, MP_ALIGN_RIGHT, tr, tr_col, 255u);

    /* Bottom-left & bottom-right etched telemetry (kept clear of FFT axis labels) */
    if (st->view != 1u) {
        char bl[48];
        if (live) {
            snprintf(bl, sizeof(bl), "%d dBFS · %d dB(A)",
                     (int)st->frozen_rms, (int)(st->frozen_db + 0.5f));
        } else {
            snprintf(bl, sizeof(bl), "%s", en ? "-- dBFS · NO MIC" : "-- dBFS · 无音频");
        }
        mp_font_draw(fb, MP_FONT_SM, 32, 358, bl, SC_C_HUD, 215u);

        static const char *const k_br_zh[4] = {"1/4 波形", "2/4 频谱", "3/4 李萨如", "4/4 极坐标"};
        static const char *const k_br_en[4] = {"1/4 WAVE", "2/4 FFT", "3/4 X-Y", "4/4 RADIAL"};
        mp_font_draw_aligned(fb, MP_FONT_SM, 300, 358, 148, MP_ALIGN_RIGHT,
                             en ? k_br_en[st->view & 3u] : k_br_zh[st->view & 3u],
                             SC_C_HUD, 215u);
    }

    /* Slim Flat Controls Row (y=396..428): Freeze (left) & Mode Cycle (right) */
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int cy_txt = SC_CTRL_Y + (SC_CTRL_H - sm_lh) / 2;

    mp_gfx_fill_round_rect(fb, 16, SC_CTRL_Y, 218, SC_CTRL_H, 5,
                           st->frozen ? SC_C_AMBER_BG : SC_C_CTRL_BG);
    mp_gfx_stroke_round_rect(fb, 16, SC_CTRL_Y, 218, SC_CTRL_H, 5, 1,
                             st->frozen ? SC_C_AMBER : SC_C_CTRL_EDGE, 255u);
    mp_gfx_fill_circle(fb, 34.0f, (float)(SC_CTRL_Y + SC_CTRL_H / 2), 3.5f,
                       st->frozen ? SC_C_AMBER : SC_C_PHOS_MID, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 40, cy_txt, 184, MP_ALIGN_CENTER,
                         st->frozen ? (en ? "HOLD · RESUME" : "已冻结 · 恢复")
                                    : (en ? "FREEZE (BOOT)" : "冻结波形"),
                         st->frozen ? SC_C_AMBER : MP_C_TEXT, 255u);

    static const char *const k_m_zh[4] = {"模式 · 波形", "模式 · 频谱", "模式 · 李萨如", "模式 · 极坐标"};
    static const char *const k_m_en[4] = {"MODE · WAVE", "MODE · FFT", "MODE · X-Y", "MODE · RADIAL"};
    mp_gfx_fill_round_rect(fb, 246, SC_CTRL_Y, 218, SC_CTRL_H, 5, SC_C_CTRL_BG);
    mp_gfx_stroke_round_rect(fb, 246, SC_CTRL_Y, 218, SC_CTRL_H, 5, 1, SC_C_CTRL_EDGE, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 254, cy_txt, 202, MP_ALIGN_CENTER,
                         en ? k_m_en[st->view & 3u] : k_m_zh[st->view & 3u],
                         MP_C_TEXT, 255u);
}

static void sc_render_tab1(mp_ctx_t *ctx, const scope_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    const mp_dsp_t *d = ctx->dsp;
    int lo = ctx->store ? (int)ctx->store->octave_range_lo : 0;
    int hi = ctx->store ? (int)ctx->store->octave_range_hi : 0;
    bool has_span = (lo >= 36 && hi >= lo);
    bool has_live = (d && d->midi_note >= 36 && d->midi_note <= 84 && d->pitch_conf > 0.55f);

    /* 1. Top Vocal Span & Live Pitch Telemetry Readout Frame (x=16..464, y=52..176) */
    mp_gfx_fill_round_rect(fb, 16, 52, 448, 124, 10, SC_C_CRT_GLASS);
    mp_gfx_stroke_round_rect(fb, 16, 52, 448, 124, 10, 1, SC_C_CRT_BEZEL, 255u);
    mp_gfx_vline(fb, 330, 66, 96, SC_C_GRID, 220u);

    /* Left: Voice type classification + bold detected vocal span (e.g. E3—C5) */
    mp_font_draw(fb, MP_FONT_SM, 28, 62,
                 mp_classify_voice_type(lo, hi, en),
                 has_span ? SC_C_PHOS_MID : SC_C_HUD, 255u);

    char lo_s[16] = "--", hi_s[16] = "--", span_s[48];
    if (lo > 0 && lo <= 127) mp_dsp_midi_name(lo, false, lo_s, sizeof(lo_s));
    if (hi > 0 && hi <= 127) mp_dsp_midi_name(hi, false, hi_s, sizeof(hi_s));
    snprintf(span_s, sizeof(span_s), "%s—%s", lo_s, hi_s);
    mp_font_id_t sfont = (mp_font_measure(MP_FONT_DISP_48, span_s) <= 294)
                       ? MP_FONT_DISP_48 : MP_FONT_LG;
    int sy_span = 88 + (mp_font_line_height(MP_FONT_DISP_48) - mp_font_line_height(sfont)) / 2;
    mp_font_draw_aligned(fb, sfont, 28, sy_span, 294, MP_ALIGN_LEFT, span_s,
                         has_span ? MP_C_TEXT : SC_C_DIM, 255u);

    char sub_s[64];
    if (has_span) {
        int semi = hi - lo;
        int oct10 = (semi * 10 + 6) / 12;
        snprintf(sub_s, sizeof(sub_s), en ? "SPAN %d SEMI · %d.%d OCT" : "音域区间 %d 半音 · %d.%d 八度",
                 semi, oct10 / 10, oct10 % 10);
    } else {
        snprintf(sub_s, sizeof(sub_s), "%s",
                 en ? "Sing or play to plot range" : "哼唱或演奏以自动测绘音域");
    }
    mp_font_draw(fb, MP_FONT_SM, 28, 146, sub_s, SC_C_SILVER, 255u);

    /* Right: Live current pitch readout */
    mp_font_draw_aligned(fb, MP_FONT_SM, 334, 62, 122, MP_ALIGN_CENTER,
                         en ? "LIVE PITCH" : "实时音高", SC_C_HUD, 255u);
    char cur_note[16] = "--";
    char cur_hz[32] = "-- Hz";
    if (has_live) {
        mp_dsp_midi_name(d->midi_note, false, cur_note, sizeof(cur_note));
        float phz = mp_clampf(d->pitch_hz, 0.0f, 9999.0f);
        snprintf(cur_hz, sizeof(cur_hz), "%d Hz", (int)(phz + 0.5f));
    }
    mp_font_id_t nfont = (mp_font_measure(MP_FONT_DISP_48, cur_note) <= 122)
                       ? MP_FONT_DISP_48 : MP_FONT_LG;
    int ny_note = 88 + (mp_font_line_height(MP_FONT_DISP_48) - mp_font_line_height(nfont)) / 2;
    mp_font_draw_aligned(fb, nfont, 334, ny_note, 122, MP_ALIGN_CENTER,
                         cur_note, has_live ? SC_C_PHOS_CORE : SC_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 334, 146, 122, MP_ALIGN_CENTER,
                         cur_hz, has_live ? SC_C_PHOS_MID : SC_C_DIM, 255u);

    /* 2. Full-Width Horizontal Piano-Roll / Frequency Ladder C2..C6 (x=16..464, y=188..384) */
    mp_gfx_fill_round_rect(fb, 16, 188, 448, 196, 10, SC_C_CRT_GLASS);
    mp_gfx_stroke_round_rect(fb, 16, 188, 448, 196, 10, 1, SC_C_CRT_BEZEL, 255u);

    const int roll_x = 28;
    const int roll_w = 424; /* 48 semitones (MIDI 36..84) */
    const int roll_y = 222;
    const int roll_h = 74;

    /* Octave frequency top labels & vertical gridlines (C2..C6) */
    static const char *const k_oct_hz[5]  = {"65Hz", "131Hz", "262Hz", "523Hz", "1047Hz"};
    static const char *const k_oct_lbl[5] = {"C2", "C3", "C4", "C5", "C6"};
    for (int oc = 0; oc < 5; oc++) {
        int ox = roll_x + (oc * roll_w) / 4;
        mp_gfx_vline(fb, ox, 214, 134, (oc == 2) ? SC_C_AXIS : SC_C_GRID, 220u);
        mp_align_t al = (oc == 0) ? MP_ALIGN_LEFT : ((oc == 4) ? MP_ALIGN_RIGHT : MP_ALIGN_CENTER);
        const int label_w = 68;
        int lx = (oc == 0) ? ox : ((oc == 4) ? ox - label_w : ox - label_w / 2);
        mp_font_draw_aligned(fb, MP_FONT_SM, lx, 196, label_w, al, k_oct_hz[oc], SC_C_HUD, 210u);
        mp_font_draw_aligned(fb, MP_FONT_SM, lx, 354, label_w, al, k_oct_lbl[oc],
                             (oc == 2) ? MP_C_TEXT : SC_C_SILVER, 240u);
    }

    /* 4-Octave Horizontal Piano Roll Strip (C2..C6, 29 white keys + 20 black keys) */
    static const uint8_t k_w_off[7] = {0u, 2u, 4u, 5u, 7u, 9u, 11u};
    static const uint8_t k_b_off[5] = {1u, 3u, 6u, 8u, 10u};
    for (int oc = 0; oc < 4; oc++) {
        int ox0 = roll_x + (oc * roll_w) / 4;
        int ow = ((oc + 1) * roll_w) / 4 - (oc * roll_w) / 4;
        for (int k = 0; k < 7; k++) {
            int kx0 = ox0 + (k * ow) / 7;
            int kx1 = ox0 + ((k + 1) * ow) / 7;
            int kw = (kx1 - kx0) - 1;
            if (kw < 2) kw = 2;
            int midi = 36 + oc * 12 + (int)k_w_off[k];
            bool in_span = has_span && (midi >= lo && midi <= hi);
            uint16_t kcol = in_span ? mp_rgb565(0x163A28u) : mp_rgb565(0x111E17u);
            mp_gfx_fill_rect(fb, kx0, roll_y, kw, roll_h, kcol);
            if (in_span) {
                mp_gfx_fill_rect(fb, kx0, roll_y + roll_h - 4, kw, 4, SC_C_PHOS_MID);
            }
        }
    }
    /* C6 final marker key */
    mp_gfx_fill_rect(fb, roll_x + roll_w - 4, roll_y, 4, roll_h,
                     (has_span && hi >= 84) ? SC_C_PHOS_MID : mp_rgb565(0x111E17u));

    /* Black keys across 4 octaves */
    static const uint8_t k_b_seam[5] = {1u, 2u, 4u, 5u, 6u};
    for (int oc = 0; oc < 4; oc++) {
        int ox0 = roll_x + (oc * roll_w) / 4;
        int ow = ((oc + 1) * roll_w) / 4 - (oc * roll_w) / 4;
        for (int b = 0; b < 5; b++) {
            int sx = ox0 + ((int)k_b_seam[b] * ow) / 7;
            int bw = 8;
            int midi = 36 + oc * 12 + (int)k_b_off[b];
            bool in_span = has_span && (midi >= lo && midi <= hi);
            mp_gfx_fill_rect(fb, sx - bw / 2, roll_y, bw, 44,
                             in_span ? mp_rgb565(0x0D281Cu) : SC_C_CRT_GLASS);
            mp_gfx_stroke_round_rect(fb, sx - bw / 2, roll_y, bw, 44, 1, 1,
                                     in_span ? SC_C_PHOS_MID : SC_C_GRID, 220u);
        }
    }

    /* Highlighted Detected Vocal Span Caliper Bar (y=306..340) */
    const int bar_y = 308;
    const int bar_h = 30;
    mp_gfx_fill_round_rect(fb, roll_x, bar_y, roll_w, bar_h, 5, SC_C_SLOT_DARK);
    mp_gfx_stroke_round_rect(fb, roll_x, bar_y, roll_w, bar_h, 5, 1, SC_C_GRID, 220u);

    /* Subtle calibrated vocal register ticks (Bass/Tenor/Alto/Soprano reference) */
    static const int k_ref_midi[4] = {45, 55, 64, 74}; /* A2, G3, E4, D5 */
    for (int i = 0; i < 4; i++) {
        int rx = roll_x + ((k_ref_midi[i] - 36) * roll_w) / 48;
        mp_gfx_vline(fb, rx, bar_y + 4, bar_h - 8, SC_C_AXIS, 150u);
    }

    if (has_span) {
        int x0 = roll_x + mp_clampi(((lo - 36) * roll_w) / 48, 0, roll_w - 10);
        int x1 = roll_x + mp_clampi(((hi - 36) * roll_w) / 48, 10, roll_w);
        if (x1 < x0 + 12) x1 = mp_clampi(x0 + 12, 12, roll_x + roll_w);
        int sw = x1 - x0;
        mp_gfx_fill_round_rect_a(fb, x0, bar_y + 2, sw, bar_h - 4, 4, SC_C_AMBER, 95u);
        mp_gfx_fill_round_rect(fb, x0, bar_y + 6, sw, bar_h - 12, 3, SC_C_AMBER);
        /* End caliper ticks */
        mp_gfx_vline(fb, x0, bar_y - 2, bar_h + 4, MP_C_TEXT, 240u);
        mp_gfx_vline(fb, x1 - 1, bar_y - 2, bar_h + 4, MP_C_TEXT, 240u);
    } else {
        /* Standby subtle breathing reference indicator along middle C3..C5 */
        int sx0 = roll_x + roll_w / 4;
        int sw = roll_w / 2;
        mp_gfx_hline(fb, sx0, bar_y + bar_h / 2, sw, SC_C_AXIS, 220u);
        mp_font_draw_aligned(fb, MP_FONT_SM, roll_x, bar_y + 5, roll_w, MP_ALIGN_CENTER,
                             en ? "C2 — C6 CALIBRATED LADDER" : "C2 — C6 音域标线待命",
                             SC_C_HUD, 180u);
    }

    /* Live Phosphor Pitch Cursor Needle spanning piano roll + span track */
    if (st->smooth_valid) {
        float norm = mp_clampf((st->smooth_midi - 36.0f) / 48.0f, 0.0f, 1.0f);
        float nx = (float)roll_x + norm * (float)roll_w;
        mp_gfx_line(fb, nx, (float)(roll_y - 4), nx, (float)(bar_y + bar_h + 4),
                    5.0f, SC_C_PHOS_GLOW, 80u);
        mp_gfx_line(fb, nx, (float)(roll_y - 4), nx, (float)(bar_y + bar_h + 4),
                    2.0f, SC_C_PHOS_HOT, 255u);
        mp_gfx_fill_tri(fb, nx - 6.0f, (float)(roll_y - 8),
                        nx + 6.0f, (float)(roll_y - 8),
                        nx, (float)(roll_y - 1),
                        SC_C_PHOS_CORE, 255u);
    }

    /* 3. Slim Flat Controls Row (y=396..428): Reset (left) & Ref Tone A4 (right) */
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int cy_txt = SC_CTRL_Y + (SC_CTRL_H - sm_lh) / 2;

    mp_gfx_fill_round_rect(fb, 16, SC_CTRL_Y, 218, SC_CTRL_H, 5, SC_C_CTRL_BG);
    mp_gfx_stroke_round_rect(fb, 16, SC_CTRL_Y, 218, SC_CTRL_H, 5, 1, SC_C_CTRL_EDGE, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, cy_txt, 202, MP_ALIGN_CENTER,
                         en ? "RESET (BOOT)" : "重置音域", MP_C_TEXT, 255u);

    char ref_s[48];
    uint16_t a4 = (ctx->store && ctx->store->octave_a4_hz >= 415u && ctx->store->octave_a4_hz <= 446u)
                ? ctx->store->octave_a4_hz : 440u;
    bool ref_act = (st->ref_tone_ms > 0u);
    snprintf(ref_s, sizeof(ref_s), en ? "REF A4 · %uHz" : "参考音 A4 · %uHz", (unsigned)a4);
    mp_gfx_fill_round_rect(fb, 246, SC_CTRL_Y, 218, SC_CTRL_H, 5,
                           ref_act ? SC_C_SLOT_DARK : SC_C_CTRL_BG);
    mp_gfx_stroke_round_rect(fb, 246, SC_CTRL_Y, 218, SC_CTRL_H, 5, 1,
                             ref_act ? SC_C_PHOS_MID : SC_C_CTRL_EDGE, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 254, cy_txt, 202, MP_ALIGN_CENTER,
                         ref_s, ref_act ? SC_C_PHOS_CORE : SC_C_PHOS_MID, 255u);
}

static void sc_draw_slim_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab)
{
    const char *tabs[] = {en ? "Scope" : "示波频谱", en ? "Range" : "音域测绘"};
    mp_compact_tabs(fb, tabs, 2, active_tab);
}

static void sc_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const scope_state_t *st = (const scope_state_t *)state;
    bool en = ctx->lang_en;

    mp_canvas_clear(fb, SC_C_BG);

    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    const char *title = st->tab == 0u ? (en ? "OCTAVE SCOPE" : "声波示波")
                                      : (en ? "PITCH RANGE" : "音域测绘");
    mp_compact_header_left(fb, title, 250, MP_C_TEXT);

    if (st->tab == 0u) {
        static const char *const k_hz[4] = {"波形 WAVE", "频谱 FFT", "李萨如 X-Y", "极坐标 RAD"};
        static const char *const k_he[4] = {"WAVE", "FFT", "X-Y", "RADIAL"};
        mp_font_draw_aligned(fb, MP_FONT_SM, 250, 28 - sm_lh / 2, 200, MP_ALIGN_RIGHT,
                             en ? k_he[st->view & 3u] : k_hz[st->view & 3u],
                             st->frozen ? SC_C_AMBER : SC_C_PHOS_MID, 255u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 290, 28 - sm_lh / 2, 160, MP_ALIGN_RIGHT,
                             en ? "RESET" : "重置", SC_C_SILVER, 255u);
    }

    if (st->tab == 0u) {
        sc_render_tab0(ctx, st, fb);
    } else {
        sc_render_tab1(ctx, st, fb);
    }

    sc_draw_slim_tabs(fb, en, st->tab);
}

const mp_app_desc_t mp_app_scope = {
    .id = MP_APP_SCOPE,
    .slug = "scope",
    .name_zh = "声波",
    .name_en = "Scope",
    .icon = MP_ICO_SCOPE,
    .page = 3,
    .slot = 4,
    .flags = MP_APP_FLAG_NEEDS_MIC | MP_APP_FLAG_KEEP_AWAKE,
    .state_size = sizeof(scope_state_t),
    .on_enter = sc_enter,
    .on_exit = sc_exit,
    .on_input = sc_input,
    .on_tick = sc_tick,
    .on_render = sc_render,
};
