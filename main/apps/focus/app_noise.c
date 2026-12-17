// SPDX-License-Identifier: Apache-2.0
/**
 * Page 2 Slot 4: TX-6 Studio Ambient Fader Mixer (白噪音)
 *  - Pure #000000 OLED chassis, slim flat header with tap-to-cycle sleep timer (30m / 60m / ∞)
 *  - Recessed top studio acoustic ribbon with animated dual-layer smooth waveforms (A silver-white, B #FF4C01)
 *  - Left 6-source hairline patchbay matrix (白噪 / 粉噪 / 雨声 / 篝火 / 海浪 / 风声)
 *    with left-half -> Layer A (white dot) and right-half -> Layer B (orange dot) routing
 *  - Right twin Teenage Engineering TX-6 machined vertical faders with 8px recessed slots,
 *    etched -∞ / -12 / -6 / 0 dB calibration ticks, 42x22px ridged anodized aluminum caps,
 *    direct smooth vertical drag with haptic detents, and centered percentage readouts
 *  - Slim flat bottom transport strip (Play / Stop + live mix summary) + BOOT play/stop
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_bg.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ── Geometry & Math Constants (Pure float, zero double) ─────────────────── */
#define NS_TWO_PI_F         6.28318531f
#define NS_SRC_COUNT        6

/* Vertical layout bands (480x480, R60 corner safe) */
#define NS_HDR_LINE_Y       48

#define NS_SCOPE_X          24
#define NS_SCOPE_Y          54
#define NS_SCOPE_W          432
#define NS_SCOPE_H          48
#define NS_SCOPE_CY         78

#define NS_BODY_Y0          118
#define NS_BODY_Y1          378

/* Left 6-source patchbay matrix (x=24..252, y=118..378) */
#define NS_MAT_X            24
#define NS_MAT_W            228
#define NS_MAT_MID_X        (NS_MAT_X + NS_MAT_W / 2)   /* 138 */
#define NS_MAT_ROW_Y0       142
#define NS_MAT_ROW_H        39
#define NS_MAT_DOT_A_X      42
#define NS_MAT_DOT_B_X      234

/* Right twin TX-6 machined faders (x=276..452, y=118..378) */
#define NS_FAD_DIV_X        264
#define NS_FAD_A_CX         318
#define NS_FAD_B_CX         410
#define NS_FAD_SPINE_X      364
#define NS_FAD_TRACK_TOP    152
#define NS_FAD_TRACK_BOT    348
#define NS_FAD_TRACK_SPAN   (NS_FAD_TRACK_BOT - NS_FAD_TRACK_TOP) /* 196 */
#define NS_FAD_SLOT_W       8
#define NS_FAD_CAP_W        42
#define NS_FAD_CAP_H        22

/* Slim flat bottom transport strip (y=396..464, R60 safe) */
#define NS_BAR_Y            396

/* Restrained Braun / Teenage Engineering OLED Palette */
#define NS_C_BG             MP_C_BG                 /* #000000 pure OLED */
#define NS_C_INK            MP_C_TEXT               /* #FCFCFF primary ink */
#define NS_C_SILVER         mp_rgb565(0xD8DCE4u)    /* Channel A cool silver-white */
#define NS_C_SILVER_DIM     mp_rgb565(0x525864u)    /* Channel A standby fill */
#define NS_C_SEC            MP_C_TEXT_SEC           /* #91919B muted text */
#define NS_C_DIM            mp_rgb565(0x626670u)    /* quiet dim label */
#define NS_C_HAIRLINE       mp_rgb565(0x22252Bu)    /* 1px OLED rule */
#define NS_C_HAIRLINE_SUB   mp_rgb565(0x181A20u)    /* subtle row divider */
#define NS_C_WELL           mp_rgb565(0x0B0C0Fu)    /* recessed display bay */
#define NS_C_SLOT           mp_rgb565(0x07080Au)    /* recessed fader slot */
#define NS_C_SLOT_BEVEL     mp_rgb565(0x1B1E26u)    /* slot machined lip */
#define NS_C_PRESS_BG       mp_rgb565(0x14171Eu)    /* tactile row flash */
#define NS_C_SOCKET         mp_rgb565(0x2E323Cu)    /* unlit routing ring */
#define NS_C_TICK_MIN       mp_rgb565(0x2C3039u)    /* minor dB tick */
#define NS_C_TICK_MAJ       mp_rgb565(0x686D78u)    /* major dB tick */
#define NS_C_ORANGE_DIM     mp_rgb565(0x7A2B0Au)    /* Channel B standby fill */
#define NS_C_CAP_BORDER     mp_rgb565(0x525866u)    /* anodized cap bevel */
#define NS_C_CAP_BORDER_HI  mp_rgb565(0x828B9Cu)    /* active drag bevel */
#define NS_C_CAP_HILITE     mp_rgb565(0x747B8Cu)    /* top specular chamfer */
#define NS_C_CAP_GROOVE     mp_rgb565(0x0C0D10u)    /* tactile ridge groove */
#define NS_C_CAP_RIDGE      mp_rgb565(0x404550u)    /* tactile ridge lip */

/* 6 Ambient Sources mapped cleanly onto mp_audio's 5-engine synth (0..4) */
static const char *const k_src_zh[NS_SRC_COUNT] = {
    "白噪", "粉噪", "雨声", "篝火", "海浪", "风声"
};
static const char *const k_src_en[NS_SRC_COUNT] = {
    "White", "Pink", "Rain", "Fire", "Ocean", "Wind"
};
static const mp_noise_kind_t k_src_kind[NS_SRC_COUNT] = {
    MP_NOISE_WHITE, /* 0: 白噪 */
    MP_NOISE_PINK,  /* 1: 粉噪 */
    MP_NOISE_RAIN,  /* 2: 雨声 */
    MP_NOISE_BROWN, /* 3: 篝火 (warm deep hearth rumble) */
    MP_NOISE_OCEAN, /* 4: 海浪 */
    MP_NOISE_PINK,  /* 5: 风声 (airy wind wash) */
};

/* File-local UI cache preserves 6th source ("风声") across app re-entry while
 * staying automatically synced if Control Center changes cfg->noise_layer_a/b. */
static uint8_t s_last_src_a = 0xFFu;
static uint8_t s_last_src_b = 0xFFu;

typedef struct {
    int8_t drag_bar;        /* 0=none, 1=Channel A fader, 2=Channel B fader */
    int8_t last_detent;     /* 10% haptic detent tracker */
    uint8_t src_a;          /* 0..5 selected UI source for Layer A */
    uint8_t src_b;          /* 0..5 selected UI source for Layer B */
    uint8_t synced_kind_a;  /* last observed cfg->noise_layer_a */
    uint8_t synced_kind_b;  /* last observed cfg->noise_layer_b */
    bool synced;
    float wave_phase;       /* animated ribbon phase [0..2*PI) */
    float vis_energy;       /* smooth play/standby envelope [0.38..1.0] */
    uint8_t press_row;      /* 0..5 pressed row, 0xFF=none, 0xFE=transport */
    uint8_t press_side;     /* 0=A, 1=B */
    uint16_t press_ms;
} noise_state_t;

_Static_assert(sizeof(noise_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "noise_state_t must fit MP_APP_STATE_ARENA_BYTES");

static uint8_t kind_to_src(uint8_t kind, uint8_t cached)
{
    uint8_t k = kind % (uint8_t)MP_NOISE_COUNT;
    if (cached < (uint8_t)NS_SRC_COUNT && (uint8_t)k_src_kind[cached] == k) {
        return cached;
    }
    switch ((mp_noise_kind_t)k) {
    case MP_NOISE_WHITE: return 0u;
    case MP_NOISE_PINK:  return 1u;
    case MP_NOISE_RAIN:  return 2u;
    case MP_NOISE_BROWN: return 3u;
    case MP_NOISE_OCEAN: return 4u;
    default:             return 2u;
    }
}

static void ensure_sources_synced(noise_state_t *st, const mp_store_t *cfg)
{
    if (!st || !cfg) return;
    uint8_t ka = cfg->noise_layer_a % (uint8_t)MP_NOISE_COUNT;
    uint8_t kb = cfg->noise_layer_b % (uint8_t)MP_NOISE_COUNT;
    if (!st->synced || st->synced_kind_a != ka) {
        st->src_a = kind_to_src(ka, s_last_src_a);
        st->synced_kind_a = ka;
        s_last_src_a = st->src_a;
    }
    if (!st->synced || st->synced_kind_b != kb) {
        st->src_b = kind_to_src(kb, s_last_src_b);
        st->synced_kind_b = kb;
        s_last_src_b = st->src_b;
    }
    st->synced = true;
}

static void sync_noise(mp_ctx_t *ctx)
{
    if (!ctx || !ctx->store || !ctx->bg || !ctx->audio) return;
    const mp_store_t *cfg = ctx->store;
    if (ctx->bg->noise_playing) {
        float fade = 1.0f;
        if (ctx->bg->noise_total_ms > 0u && ctx->bg->noise_rem_ms < 60000u) {
            fade = (float)ctx->bg->noise_rem_ms / 60000.0f;
        }
        mp_audio_set_noise(ctx->audio, true,
                           (mp_noise_kind_t)(cfg->noise_layer_a % (uint8_t)MP_NOISE_COUNT),
                           cfg->noise_mix_a,
                           (mp_noise_kind_t)(cfg->noise_layer_b % (uint8_t)MP_NOISE_COUNT),
                           cfg->noise_mix_b, fade);
    } else {
        mp_audio_set_noise(ctx->audio, false, MP_NOISE_WHITE, 0u, MP_NOISE_WHITE, 0u, 0.0f);
    }
}

static void toggle_play(mp_ctx_t *ctx, noise_state_t *st)
{
    if (!ctx || !ctx->bg || !ctx->store) return;
    if (ctx->bg->noise_playing) {
        mp_bg_noise_stop(ctx->bg);
    } else if (ctx->bg->noise_paused) {
        mp_bg_noise_toggle(ctx->bg);
    } else {
        mp_bg_noise_start(ctx->bg, ctx->store->noise_timer_min);
        if (ctx->store->noise_mix_a == 0u && ctx->store->noise_mix_b == 0u && ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Faders at 0%" : "混音量为 0%");
        }
    }
    sync_noise(ctx);
    if (st) {
        st->press_row = 0xFEu;
        st->press_ms = 140u;
    }
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

static int fader_pct_at_y(int touch_y)
{
    int rel = mp_clampi(NS_FAD_TRACK_BOT - touch_y, 0, NS_FAD_TRACK_SPAN);
    return (rel * 100 + NS_FAD_TRACK_SPAN / 2) / NS_FAD_TRACK_SPAN;
}

static void apply_fader_drag(mp_ctx_t *ctx, noise_state_t *st, int touch_y, bool initial_down)
{
    if (!ctx || !ctx->store || !st) return;
    int pct = fader_pct_at_y(touch_y);
    uint8_t prev_val = (st->drag_bar == 1) ? ctx->store->noise_mix_a : ctx->store->noise_mix_b;
    if (!initial_down && pct == (int)prev_val) return;
    if (st->drag_bar == 1) ctx->store->noise_mix_a = (uint8_t)pct;
    else ctx->store->noise_mix_b = (uint8_t)pct;

    int8_t det = (int8_t)(pct / 10);
    if (initial_down) {
        st->last_detent = det;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    } else if (det != st->last_detent || ((pct == 0 || pct == 100) && pct != (int)prev_val)) {
        st->last_detent = det;
        if (ctx->haptic) {
            ctx->haptic(ctx, (pct == 0 || pct == 50 || pct == 100) ? MP_HAPTIC_TICK : MP_HAPTIC_SOFT);
        }
    }
    sync_noise(ctx);
}

static void noise_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)tab;
    noise_state_t *st = (noise_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->press_row = 0xFFu;
    st->vis_energy = (ctx && ctx->bg && ctx->bg->noise_playing) ? 1.0f : 0.42f;
    if (ctx && ctx->store) {
        ensure_sources_synced(st, ctx->store);
    }
}

static void noise_exit(mp_ctx_t *ctx, void *state)
{
    noise_state_t *st = (noise_state_t *)state;
    if (st && st->drag_bar != 0) {
        st->drag_bar = 0;
        if (ctx && ctx->request_save) ctx->request_save(ctx);
    }
    /* Keep background noise playing if bg->noise_playing is active; otherwise ensure silence */
    if (ctx && ctx->audio && (!ctx->bg || !ctx->bg->noise_playing)) {
        mp_audio_set_noise(ctx->audio, false, MP_NOISE_WHITE, 0u, MP_NOISE_WHITE, 0u, 0.0f);
    }
}

static void noise_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    noise_state_t *st = (noise_state_t *)state;
    if (!ctx || !st) return;

    if (st->press_ms > 0u) {
        st->press_ms = (dt_ms >= st->press_ms) ? 0u : (uint16_t)(st->press_ms - dt_ms);
        if (st->press_ms == 0u) st->press_row = 0xFFu;
    }

    if (ctx->store) {
        ensure_sources_synced(st, ctx->store);
    }

    bool playing = (ctx->bg != NULL) && ctx->bg->noise_playing;
    float dt = (float)dt_ms * 0.001f;
    if (dt > 0.05f) dt = 0.05f;

    float speed = playing ? 3.4f : 1.35f;
    st->wave_phase += dt * speed;
    if (st->wave_phase >= NS_TWO_PI_F) st->wave_phase -= NS_TWO_PI_F;

    float target_e = playing ? 1.0f : 0.42f;
    float alpha = mp_clampf(dt * 6.5f, 0.04f, 1.0f);
    st->vis_energy += (target_e - st->vis_energy) * alpha;
}

static void noise_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    noise_state_t *st = (noise_state_t *)state;
    if (!ctx || !ctx->store || !st || !ev) return;
    mp_store_t *cfg = ctx->store;
    ensure_sources_synced(st, cfg);

    if (ev->type == MP_INP_BOOT_CLICK) {
        toggle_play(ctx, st);
        return;
    }

    /* Direct vertical drag capture on Twin TX-6 Faders */
    if (ev->type == MP_INP_DOWN) {
        if (mp_ui_hit_rect(ev->x, ev->y, 268, NS_BODY_Y0, 96, NS_BODY_Y1 - NS_BODY_Y0 + 8)) {
            st->drag_bar = 1;
            apply_fader_drag(ctx, st, ev->y, true);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 364, NS_BODY_Y0, 100, NS_BODY_Y1 - NS_BODY_Y0 + 8)) {
            st->drag_bar = 2;
            apply_fader_drag(ctx, st, ev->y, true);
            return;
        }
        st->drag_bar = 0;
    }

    if (ev->type == MP_INP_MOVE && st->drag_bar != 0) {
        apply_fader_drag(ctx, st, ev->y, false);
        return;
    }

    if (ev->type == MP_INP_UP && st->drag_bar != 0) {
        apply_fader_drag(ctx, st, ev->y, false);
        st->drag_bar = 0;
        if (ctx->request_save) ctx->request_save(ctx);
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Slim Top Row: Back & Sleep Timer (30m / 60m / ∞) */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (mp_compact_hit_right(ev->x, ev->y)) {
        if (cfg->noise_timer_min == 30u) cfg->noise_timer_min = 60u;
        else if (cfg->noise_timer_min == 60u) cfg->noise_timer_min = 0u; /* ∞ */
        else cfg->noise_timer_min = 30u;

        if (ctx->bg && ctx->bg->noise_playing) {
            mp_bg_noise_start(ctx->bg, cfg->noise_timer_min);
        }
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) {
            if (cfg->noise_timer_min == 0u) {
                ctx->toast(ctx, ctx->lang_en ? "Sleep Timer: ∞" : "定时: 持续播放 ∞");
            } else if (cfg->noise_timer_min == 60u) {
                ctx->toast(ctx, ctx->lang_en ? "Sleep Timer: 60m" : "定时: 60 分钟");
            } else {
                ctx->toast(ctx, ctx->lang_en ? "Sleep Timer: 30m" : "定时: 30 分钟");
            }
        }
        return;
    }

    /* Left 6-Source Patchbay: Left half -> Layer A, Right half -> Layer B */
    if (ev->x >= 16 && ev->x < NS_FAD_DIV_X &&
        ev->y >= NS_MAT_ROW_Y0 - 4 && ev->y < NS_MAT_ROW_Y0 + NS_SRC_COUNT * NS_MAT_ROW_H + 4) {
        int row = (ev->y - NS_MAT_ROW_Y0) / NS_MAT_ROW_H;
        row = mp_clampi(row, 0, NS_SRC_COUNT - 1);
        bool to_b = (ev->x >= NS_MAT_MID_X);
        if (!to_b) {
            st->src_a = (uint8_t)row;
            s_last_src_a = st->src_a;
            cfg->noise_layer_a = (uint8_t)k_src_kind[row];
            st->synced_kind_a = cfg->noise_layer_a;
            st->press_side = 0u;
        } else {
            st->src_b = (uint8_t)row;
            s_last_src_b = st->src_b;
            cfg->noise_layer_b = (uint8_t)k_src_kind[row];
            st->synced_kind_b = cfg->noise_layer_b;
            st->press_side = 1u;
        }
        st->press_row = (uint8_t)row;
        st->press_ms = 130u;
        sync_noise(ctx);
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Bottom Flat Transport Strip */
    if (ev->y >= NS_BAR_Y - 4) {
        toggle_play(ctx, st);
    }
}

/* ── Procedural Dual-Layer Acoustic Ribbon Evaluation (Pure Float) ───────── */
static float eval_source_wave(uint8_t src, float u, float phase)
{
    /* Smooth window tapering gently to zero at ribbon edges */
    float win = mp_sinf(u * 3.14159265f);
    float env = win * win;
    float w = 0.0f;

    switch (src % NS_SRC_COUNT) {
    case 0: /* 白噪: crisp high-frequency harmonic texture */
        w = 0.48f * mp_sinf(u * 26.0f + phase * 2.2f)
          + 0.34f * mp_sinf(u * 43.0f - phase * 3.1f)
          + 0.18f * mp_cosf(u * 61.0f + phase * 1.7f);
        break;
    case 1: /* 粉噪: silky balanced dual-harmonic ribbon */
        w = 0.62f * mp_sinf(u * 14.0f + phase * 1.5f)
          + 0.28f * mp_sinf(u * 25.0f - phase * 2.1f)
          + 0.10f * mp_cosf(u * 39.0f + phase * 1.1f);
        break;
    case 2: /* 雨声: rhythmic droplet peaks over smooth wash */
        w = 0.45f * mp_sinf(u * 18.0f + phase * 1.8f)
          + 0.35f * mp_sinf(u * 34.0f + phase * 2.9f)
          + 0.20f * mp_sinf(u * 52.0f - phase * 2.4f);
        break;
    case 3: /* 篝火: warm organic flickering hearth flames */
        w = 0.56f * mp_sinf(u * 11.0f - phase * 1.3f)
          + 0.30f * mp_cosf(u * 23.0f + phase * 2.6f)
          + 0.14f * mp_sinf(u * 41.0f + phase * 3.4f);
        break;
    case 4: /* 海浪: deep slow rolling ocean swell */
        w = 0.74f * mp_sinf(u * 7.5f + phase * 0.9f)
          + 0.26f * mp_sinf(u * 15.0f + phase * 1.4f);
        break;
    default: /* 风声: airy sweeping wind gust */
        w = 0.58f * mp_sinf(u * 9.5f - phase * 1.2f)
          + 0.30f * mp_sinf(u * 19.5f - phase * 1.9f)
          + 0.12f * mp_cosf(u * 31.0f + phase * 0.8f);
        break;
    }
    return w * env;
}

static void render_acoustic_ribbon(mp_canvas_t *fb, const noise_state_t *st,
                                   uint8_t mix_a, uint8_t mix_b, bool playing)
{
    /* Recessed dark studio oscilloscope bay */
    mp_gfx_fill_round_rect(fb, NS_SCOPE_X, NS_SCOPE_Y, NS_SCOPE_W, NS_SCOPE_H, 10, NS_C_WELL);
    mp_gfx_stroke_round_rect(fb, NS_SCOPE_X, NS_SCOPE_Y, NS_SCOPE_W, NS_SCOPE_H, 10, 1, NS_C_HAIRLINE, 255u);

    /* Subtle interior calibration grid */
    mp_gfx_hline(fb, NS_SCOPE_X + 10, NS_SCOPE_CY, NS_SCOPE_W - 20, NS_C_HAIRLINE_SUB, 230u);
    for (int gx = NS_SCOPE_X + 54; gx < NS_SCOPE_X + NS_SCOPE_W - 10; gx += 54) {
        mp_gfx_vline(fb, gx, NS_SCOPE_Y + 6, NS_SCOPE_H - 12, NS_C_HAIRLINE_SUB, 160u);
    }

    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, NS_SCOPE_X + 2, NS_SCOPE_Y + 2, NS_SCOPE_W - 4, NS_SCOPE_H - 4);

    float vis_e = (st->vis_energy > 0.05f) ? st->vis_energy : (playing ? 1.0f : 0.42f);
    float amp_a = (0.14f + 0.86f * ((float)mix_a * 0.01f)) * vis_e * 18.0f;
    float amp_b = (0.14f + 0.86f * ((float)mix_b * 0.01f)) * vis_e * 18.0f;

    uint8_t fill_a = playing ? 34u : 18u;
    uint8_t fill_b = playing ? 44u : 22u;
    uint8_t line_a = playing ? 235u : 155u;
    uint8_t line_b = playing ? 245u : 165u;

    const int segs = 68;
    const float x_start = (float)(NS_SCOPE_X + 8);
    const float span_w = (float)(NS_SCOPE_W - 16);

    float prev_ax = 0.0f, prev_ay = 0.0f;
    float prev_bx = 0.0f, prev_by = 0.0f;

    /* Pass 1: Subtle vertical translucent ribbon sheen + Channel B (#FF4C01) & Channel A (silver-white) */
    for (int i = 0; i <= segs; ++i) {
        float u = (float)i / (float)segs;
        float px = x_start + u * span_w;

        float val_b = eval_source_wave(st->src_b, u, st->wave_phase + 1.35f) * amp_b;
        float val_a = eval_source_wave(st->src_a, u, st->wave_phase) * amp_a;

        float py_b = (float)NS_SCOPE_CY - val_b;
        float py_a = (float)NS_SCOPE_CY - val_a;

        int ix = (int)(px + 0.5f);
        int iyb = (int)(py_b + 0.5f);
        int iya = (int)(py_a + 0.5f);

        if (iyb < NS_SCOPE_CY) {
            mp_gfx_vline(fb, ix, iyb, NS_SCOPE_CY - iyb, MP_C_ORANGE, fill_b);
        } else if (iyb > NS_SCOPE_CY) {
            mp_gfx_vline(fb, ix, NS_SCOPE_CY, iyb - NS_SCOPE_CY, MP_C_ORANGE, fill_b);
        }

        if (iya < NS_SCOPE_CY) {
            mp_gfx_vline(fb, ix, iya, NS_SCOPE_CY - iya, NS_C_SILVER, fill_a);
        } else if (iya > NS_SCOPE_CY) {
            mp_gfx_vline(fb, ix, NS_SCOPE_CY, iya - NS_SCOPE_CY, NS_C_SILVER, fill_a);
        }

        if (i > 0) {
            mp_gfx_line(fb, prev_bx, prev_by, px, py_b, 2.0f, MP_C_ORANGE, line_b);
            mp_gfx_line(fb, prev_ax, prev_ay, px, py_a, 2.0f, NS_C_SILVER, line_a);
        }
        prev_bx = px;
        prev_by = py_b;
        prev_ax = px;
        prev_ay = py_a;
    }

    fb->clip = saved;
}

static void render_tx6_fader(mp_canvas_t *fb, int cx, int pct, bool is_ch_b,
                             bool dragging, bool playing)
{
    pct = mp_clampi(pct, 0, 100);
    uint16_t accent = is_ch_b ? MP_C_ORANGE : NS_C_SILVER;
    uint16_t slot_fill = playing ? accent : (is_ch_b ? NS_C_ORANGE_DIM : NS_C_SILVER_DIM);

    /* Percentage readout cleanly centered above track */
    char pbuf[32];
    snprintf(pbuf, sizeof(pbuf), "%d%%", pct);
    mp_font_draw_aligned(fb, MP_FONT_SM, cx - 40, NS_BODY_Y0, 80, MP_ALIGN_CENTER,
                         pbuf, dragging ? MP_C_WHITE : accent, 255u);

    /* Etched horizontal calibration ticks along both flanks of the slot */
    for (int t = 0; t <= 10; ++t) {
        int ty = NS_FAD_TRACK_BOT - (t * NS_FAD_TRACK_SPAN) / 10;
        bool major = (t == 0 || t == 4 || t == 7 || t == 10);
        int tick_w = major ? 14 : 8;
        uint16_t tcol = major ? NS_C_TICK_MAJ : NS_C_TICK_MIN;
        mp_gfx_hline(fb, cx - 11 - tick_w, ty, tick_w, tcol, 235u);
        mp_gfx_hline(fb, cx + 11, ty, tick_w, tcol, 235u);
    }

    /* Recessed 8px vertical machined slot */
    int slot_top = NS_FAD_TRACK_TOP - 4;
    int slot_h = NS_FAD_TRACK_SPAN + 8;
    mp_gfx_fill_round_rect(fb, cx - (NS_FAD_SLOT_W / 2) - 1, slot_top - 1,
                           NS_FAD_SLOT_W + 2, slot_h + 2, 5, NS_C_SLOT_BEVEL);
    mp_gfx_fill_round_rect(fb, cx - (NS_FAD_SLOT_W / 2), slot_top,
                           NS_FAD_SLOT_W, slot_h, 4, NS_C_SLOT);

    /* Illuminated signal stem inside slot below fader cap */
    int cap_cy = NS_FAD_TRACK_BOT - (pct * NS_FAD_TRACK_SPAN) / 100;
    int stem_h = (NS_FAD_TRACK_BOT + 2) - cap_cy;
    if (stem_h > 2) {
        mp_gfx_fill_round_rect(fb, cx - 2, cap_cy, 4, stem_h, 2, slot_fill);
    }

    /* Tactile 42x22px dark-anodized machined aluminum fader cap */
    int cap_x = cx - NS_FAD_CAP_W / 2;
    int cap_y = cap_cy - NS_FAD_CAP_H / 2;

    /* Soft under-shadow */
    mp_gfx_fill_round_rect_a(fb, cap_x, cap_y + 3, NS_FAD_CAP_W, NS_FAD_CAP_H, 4, MP_C_BG, 195u);

    /* Metallic vertical brushed gradient body */
    uint32_t top_rgb = dragging ? 0x4A4F5Cu : 0x3A3E48u;
    uint32_t bot_rgb = dragging ? 0x242830u : 0x1A1C22u;
    mp_gfx_fill_vgrad_round_rect(fb, cap_x, cap_y, NS_FAD_CAP_W, NS_FAD_CAP_H, 4, top_rgb, bot_rgb);
    mp_gfx_stroke_round_rect(fb, cap_x, cap_y, NS_FAD_CAP_W, NS_FAD_CAP_H, 4, 1,
                             dragging ? NS_C_CAP_BORDER_HI : NS_C_CAP_BORDER, 255u);
    mp_gfx_hline(fb, cap_x + 3, cap_y + 1, NS_FAD_CAP_W - 6, NS_C_CAP_HILITE, 175u);

    /* Machined tactile grip ridges (2 above center, 2 below center) */
    static const int8_t k_ridge_dy[4] = {-6, -3, 3, 6};
    for (int r = 0; r < 4; ++r) {
        int ry = cap_cy + (int)k_ridge_dy[r];
        mp_gfx_hline(fb, cap_x + 5, ry, NS_FAD_CAP_W - 10, NS_C_CAP_GROOVE, 220u);
        mp_gfx_hline(fb, cap_x + 5, ry + 1, NS_FAD_CAP_W - 10, NS_C_CAP_RIDGE, 140u);
    }

    /* Crisp center hairline index line (#FFFFFF for A, #FF4C01 for B) */
    uint16_t idx_col = is_ch_b ? MP_C_ORANGE : MP_C_WHITE;
    mp_gfx_fill_rect(fb, cap_x + 4, cap_cy - 1, NS_FAD_CAP_W - 8, 2, idx_col);

    /* Clean studio channel badge below slot */
    mp_gfx_fill_circle(fb, (float)(cx - 8), 370.0f, 3.0f, accent, 255u);
    mp_font_draw(fb, MP_FONT_SM, cx, 360, is_ch_b ? "B" : "A",
                 dragging ? MP_C_WHITE : NS_C_SEC, 255u);
}

static void noise_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    noise_state_t *st = (noise_state_t *)state;
    if (!ctx || !ctx->store || !ctx->bg || !st || !fb || !fb->pixels) return;

    const mp_store_t *cfg = ctx->store;
    const mp_bg_t *bg = ctx->bg;
    bool en = ctx->lang_en;
    bool playing = bg->noise_playing;

    ensure_sources_synced(st, cfg);

    mp_canvas_clear(fb, NS_C_BG);

    /* 1. Slim Flat Top Row (y=12..44, hairline at y=48, zero gray pills) */
    mp_compact_header_left(fb, en ? "Noise" : "白噪音", MP_NAV_ACTION_X, NS_C_INK);

    char tm_str[32];
    if (cfg->noise_timer_min == 0u) {
        snprintf(tm_str, sizeof(tm_str), "∞");
    } else if (playing && bg->noise_rem_ms > 0u) {
        uint32_t rem_m = (bg->noise_rem_ms + 59999u) / 60000u;
        snprintf(tm_str, sizeof(tm_str), "%um", (unsigned)rem_m);
    } else {
        snprintf(tm_str, sizeof(tm_str), "%um", (unsigned)cfg->noise_timer_min);
    }
    int tm_w = mp_font_measure(MP_FONT_BODY, tm_str);
    int tm_x = 446 - tm_w;
    if (playing) {
        mp_gfx_fill_circle(fb, (float)(tm_x - 11), 28.0f, 3.5f, MP_C_ORANGE, 255u);
    } else {
        mp_gfx_stroke_circle(fb, (float)(tm_x - 11), 28.0f, 3.5f, 1.3f, NS_C_DIM, 255u);
    }
    mp_font_draw(fb, MP_FONT_BODY, tm_x, 15, tm_str, playing ? NS_C_INK : NS_C_SEC, 255u);
    mp_gfx_hline(fb, 20, NS_HDR_LINE_Y, 440, NS_C_HAIRLINE, 255u);

    /* 2. Top Live Dual-Layer Acoustic Ribbon (x=24..456, y=54..102) */
    render_acoustic_ribbon(fb, st, cfg->noise_mix_a, cfg->noise_mix_b, playing);

    /* 3. Left 6-Source Patchbay Matrix (x=24..252, y=118..378) */
    mp_font_draw_aligned(fb, MP_FONT_SM, NS_MAT_X, NS_BODY_Y0, 36, MP_ALIGN_CENTER,
                         "A", NS_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, NS_MAT_X + 36, NS_BODY_Y0, NS_MAT_W - 72, MP_ALIGN_CENTER,
                         en ? "SOURCE" : "声源", NS_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, NS_MAT_X + NS_MAT_W - 36, NS_BODY_Y0, 36, MP_ALIGN_CENTER,
                         "B", MP_C_ORANGE, 255u);
    mp_gfx_hline(fb, NS_MAT_X, 140, NS_MAT_W, NS_C_HAIRLINE, 255u);

    for (int i = 0; i < NS_SRC_COUNT; ++i) {
        int ry = NS_MAT_ROW_Y0 + i * NS_MAT_ROW_H;
        int rcy = ry + NS_MAT_ROW_H / 2;
        bool on_a = ((int)st->src_a == i);
        bool on_b = ((int)st->src_b == i);

        if (st->press_row == (uint8_t)i) {
            int fx = st->press_side ? NS_MAT_MID_X : NS_MAT_X;
            mp_gfx_fill_rect(fb, fx, ry + 1, NS_MAT_W / 2, NS_MAT_ROW_H - 2, NS_C_PRESS_BG);
        }

        /* Subtle side index ticks on active routing edges */
        if (on_a) {
            mp_gfx_fill_rect(fb, NS_MAT_X, ry + 9, 2, NS_MAT_ROW_H - 18, NS_C_SILVER);
        }
        if (on_b) {
            mp_gfx_fill_rect(fb, NS_MAT_X + NS_MAT_W - 2, ry + 9, 2, NS_MAT_ROW_H - 18, MP_C_ORANGE);
        }

        /* Channel A routing dot (cool white) */
        if (on_a) {
            mp_gfx_fill_circle(fb, (float)NS_MAT_DOT_A_X, (float)rcy, 9.5f, NS_C_SILVER, 36u);
            mp_gfx_fill_circle(fb, (float)NS_MAT_DOT_A_X, (float)rcy, 5.5f, MP_C_WHITE, 255u);
        } else {
            mp_gfx_stroke_circle(fb, (float)NS_MAT_DOT_A_X, (float)rcy, 4.8f, 1.2f, NS_C_SOCKET, 255u);
        }

        /* Source name cleanly centered between A & B routing indicators */
        uint16_t name_col = (on_a || on_b) ? NS_C_INK : NS_C_SEC;
        mp_font_draw_aligned(fb, MP_FONT_BODY, NS_MAT_X + 38, ry + 7, NS_MAT_W - 76, MP_ALIGN_CENTER,
                             en ? k_src_en[i] : k_src_zh[i], name_col, 255u);

        /* Channel B routing dot (#FF4C01 orange) */
        if (on_b) {
            mp_gfx_fill_circle(fb, (float)NS_MAT_DOT_B_X, (float)rcy, 9.5f, MP_C_ORANGE, 48u);
            mp_gfx_fill_circle(fb, (float)NS_MAT_DOT_B_X, (float)rcy, 5.5f, MP_C_ORANGE, 255u);
        } else {
            mp_gfx_stroke_circle(fb, (float)NS_MAT_DOT_B_X, (float)rcy, 4.8f, 1.2f, NS_C_SOCKET, 255u);
        }

        if (i < NS_SRC_COUNT - 1) {
            mp_gfx_hline(fb, NS_MAT_X, ry + NS_MAT_ROW_H, NS_MAT_W, NS_C_HAIRLINE_SUB, 255u);
        }
    }

    /* Hairline console vertical divider */
    mp_gfx_vline(fb, NS_FAD_DIV_X, NS_BODY_Y0, NS_BODY_Y1 - NS_BODY_Y0, NS_C_HAIRLINE, 255u);

    /* 4. Right Twin TX-6 Machined Studio Faders + Center dB Calibration Spine */
    mp_font_draw_aligned(fb, MP_FONT_SM, NS_FAD_SPINE_X - 20, NS_BODY_Y0, 40, MP_ALIGN_CENTER,
                         "dB", NS_C_DIM, 220u);

    static const int k_db_pct[4] = {100, 70, 40, 0};
    static const char *const k_db_lbl[4] = {"0", "-6", "-12", "-∞"};
    for (int d = 0; d < 4; ++d) {
        int dy = NS_FAD_TRACK_BOT - (k_db_pct[d] * NS_FAD_TRACK_SPAN) / 100;
        mp_font_draw_aligned(fb, MP_FONT_SM, NS_FAD_SPINE_X - 22, dy - 9, 44, MP_ALIGN_CENTER,
                             k_db_lbl[d], NS_C_DIM, 220u);
    }

    render_tx6_fader(fb, NS_FAD_A_CX, (int)cfg->noise_mix_a, false, st->drag_bar == 1, playing);
    render_tx6_fader(fb, NS_FAD_B_CX, (int)cfg->noise_mix_b, true, st->drag_bar == 2, playing);

    /* 5. Slim Flat Bottom Transport Strip (y=396..464, 1px top hairline, R60 safe) */
    mp_gfx_hline(fb, 28, NS_BAR_Y, 424, NS_C_HAIRLINE, 255u);
    if (st->press_row == 0xFEu) {
        mp_gfx_fill_rect(fb, 36, NS_BAR_Y + 1, 408, 60, NS_C_PRESS_BG);
    }

    /* Left primary transport action: vector Play/Stop icon + crisp label */
    if (playing) {
        mp_gfx_fill_round_rect(fb, 54, 422, 14, 14, 2, MP_C_ORANGE);
        mp_font_draw(fb, MP_FONT_BODY, 80, 417, en ? "STOP" : "停止播放", MP_C_ORANGE, 255u);
    } else {
        mp_gfx_fill_tri(fb, 55.0f, 420.0f, 55.0f, 438.0f, 70.0f, 429.0f, MP_C_ORANGE, 255u);
        mp_font_draw(fb, MP_FONT_BODY, 80, 417, en ? "PLAY" : "开始播放", NS_C_INK, 255u);
    }

    mp_gfx_vline(fb, 232, 412, 36, NS_C_HAIRLINE, 230u);

    /* Right live mix summary (e.g. "雨声 + 篝火") + sleep countdown/status */
    char mix_str[48];
    snprintf(mix_str, sizeof(mix_str), "%s + %s",
             en ? k_src_en[st->src_a % NS_SRC_COUNT] : k_src_zh[st->src_a % NS_SRC_COUNT],
             en ? k_src_en[st->src_b % NS_SRC_COUNT] : k_src_zh[st->src_b % NS_SRC_COUNT]);
    mp_font_id_t mix_font = mp_ui_label_font(mix_str, 194);
    int mix_y = (mix_font == MP_FONT_BODY) ? 407 : 410;
    mp_font_draw_aligned(fb, mix_font, 244, mix_y, 194, MP_ALIGN_RIGHT, mix_str, NS_C_INK, 255u);

    char sub_str[48];
    if (playing) {
        if (cfg->noise_timer_min == 0u) {
            snprintf(sub_str, sizeof(sub_str), "%s", en ? "CONTINUOUS · ∞" : "持续播放 · ∞");
        } else {
            uint32_t rem_m = (bg->noise_rem_ms + 59999u) / 60000u;
            snprintf(sub_str, sizeof(sub_str), en ? "%u min left" : "剩余 %u 分钟", (unsigned)rem_m);
        }
    } else {
        if (cfg->noise_timer_min == 0u) {
            snprintf(sub_str, sizeof(sub_str), "%s", en ? "TIMER ∞ · BOOT" : "定时 ∞ · BOOT");
        } else {
            snprintf(sub_str, sizeof(sub_str), en ? "TIMER %um · BOOT" : "定时 %um · BOOT",
                     (unsigned)cfg->noise_timer_min);
        }
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 244, 437, 194, MP_ALIGN_RIGHT,
                         sub_str, playing ? MP_C_ORANGE : NS_C_SEC, 255u);
}

const mp_app_desc_t mp_app_noise = {
    .id = MP_APP_NOISE,
    .slug = "noise",
    .name_zh = "白噪音",
    .name_en = "Noise",
    .icon = MP_ICO_NOISE,
    .page = 1,
    .slot = 3,
    .flags = MP_APP_FLAG_NONE,
    .state_size = sizeof(noise_state_t),
    .on_enter = noise_enter,
    .on_exit = noise_exit,
    .on_input = noise_input,
    .on_tick = noise_tick,
    .on_render = noise_render,
};
