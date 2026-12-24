// SPDX-License-Identifier: Apache-2.0
/**
 * Page 2 Slot 6: Leica / Profoto Optical Continuous Light & Precision Beacon (随身灯)
 *  - Tab 0 (补光): Full-bleed continuous 2700K-6500K studio softbox diffuser with smooth
 *                  parabolic vignette, adaptive dark/light ink micro HUD (zero black pill boxes),
 *                  direct 2D touch pad (drag horizontally for Kelvin, vertically for 10%-100%
 *                  dimming), live Leica optical crosshair & precision bottom Kelvin ruler.
 *  - Tab 1 (SOS):  Full-screen tactical crimson/white Morse SOS beacon with crisp optical
 *                  reticle, live vector ··· --- ··· timing bar, haptic bursts & BOOT toggle.
 *  - Tab 2 (氛围): Slow-breathing Aurora / Sunset / Candlelight animated gradient diffuser
 *                  with minimal bottom hue/scene strip and synchronized 6-LED ambient glow.
 *  - Single ultra-slim translucent bottom mode line: 补光 | SOS | 氛围.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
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

/* ── Optical & Layout Constants (Pure float / int, zero double) ──────────── */
#define LT_TWO_PI_F         6.28318531f

#define LT_KELVIN_MIN       2700
#define LT_KELVIN_MAX       6500
#define LT_KELVIN_SPAN      (LT_KELVIN_MAX - LT_KELVIN_MIN) /* 3800 */
#define LT_DIM_MIN          10
#define LT_DIM_MAX          100

/* 2D Optical Pad Crosshair Bounds (R60 safe) */
#define LT_PAD_X0           56
#define LT_PAD_X1           424
#define LT_PAD_Y0           82
#define LT_PAD_Y1           356

/* Bottom Kelvin Ruler / Ambient Hue Strip (y=382..428) */
#define LT_RULER_X0         48
#define LT_RULER_X1         432
#define LT_RULER_W          (LT_RULER_X1 - LT_RULER_X0)     /* 384 */
#define LT_RULER_BAR_Y      392

/* Ultra-Slim Bottom Mode Line */
#define LT_NAV_Y            MP_COMPACT_TAB_Y

/* Adaptive Ink Palette */
#define LT_C_DARK_INK       mp_rgb565(0x14161Bu)
#define LT_C_DARK_SEC       mp_rgb565(0x4A4E58u)
#define LT_C_LIGHT_INK      MP_C_TEXT
#define LT_C_LIGHT_SEC      mp_rgb565(0xB4B8C4u)
#define LT_C_CRIMSON_HI     mp_rgb565(0xE82424u)
#define LT_C_CRIMSON_DIM    mp_rgb565(0x6E1212u)

/* Standard ITU SOS Morse timing (180ms/unit): ··· (gap) --- (gap) ··· (pause) */
static const uint8_t k_sos_seq[28] = {
    1u, 0u, 1u, 0u, 1u, 0u, 0u,
    1u, 1u, 1u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 1u, 0u, 0u,
    1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u
};

/* 9 discrete Morse symbols (start step, length in units) for live timing bar */
typedef struct {
    uint8_t start_step;
    uint8_t len_units;
    int16_t x;
    int16_t w;
} sos_sym_t;

static const sos_sym_t k_sos_syms[9] = {
    { 0u, 1u,  68, 14}, /* S . */
    { 2u, 1u,  94, 14}, /* S . */
    { 4u, 1u, 120, 14}, /* S . */
    { 7u, 3u, 158, 44}, /* O - */
    {11u, 3u, 218, 44}, /* O - */
    {15u, 3u, 278, 44}, /* O - */
    {20u, 1u, 346, 14}, /* S . */
    {22u, 1u, 372, 14}, /* S . */
    {24u, 1u, 398, 14}, /* S . */
};

/* 3 Ambient scenes: Aurora / Sunset / Candlelight */
typedef struct {
    const char *zh;
    const char *en;
    uint32_t top_a;
    uint32_t mid_a;
    uint32_t bot_a;
    uint32_t top_b;
    uint32_t mid_b;
    uint32_t bot_b;
} ambient_scene_t;

static const ambient_scene_t k_amb_scenes[3] = {
    {
        "极光", "Aurora",
        0x071832u, 0x109E8Cu, 0x3D2698u,
        0x0A2A48u, 0x26D09Au, 0x6234C8u
    },
    {
        "落日", "Sunset",
        0x360F38u, 0xD83A0Cu, 0xFFA93Au,
        0x541840u, 0xFF5608u, 0xFFD26Au
    },
    {
        "烛光", "Candle",
        0x220802u, 0xCC4408u, 0xFFC864u,
        0x340E04u, 0xF06612u, 0xFFE294u
    },
};

typedef struct {
    uint8_t mode;           /* 0=Fill Light, 1=SOS Beacon, 2=Ambient */
    bool light_on;
    bool hud_visible;
    bool red_safe;          /* MCP darkroom safe red override */
    uint16_t kelvin;        /* 2700..6500K continuous studio color temperature */
    uint8_t dim_pct;        /* 10..100% brightness */
    uint8_t ambient_scene;  /* 0=Aurora, 1=Sunset, 2=Candle */
    float hue_offset_deg;   /* optional subtle ambient hue glide [-45..45] */
    float amb_phase;        /* smooth breathing phase [0..2*PI) */
    uint8_t last_sos_bit;
    /* 2D Optical Touch Pad state */
    bool dragging;
    bool adjusted;
    bool drag_on_strip;
    int16_t drag_accum_y;
    int16_t last_k_detent;
    int8_t last_d_detent;
    uint16_t touch_glow_ms; /* reticle highlight timer after drag */
    bool leds_valid;
    uint32_t last_leds[6];
} light_state_t;

_Static_assert(sizeof(light_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "light_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ── Color Science Helpers (Pure integer / single-precision float) ───────── */
static uint32_t lerp_rgb888(uint32_t a, uint32_t b, uint32_t num, uint32_t den)
{
    if (den == 0u) return a;
    if (num >= den) return b;
    uint32_t ar = (a >> 16) & 0xFFu, ag = (a >> 8) & 0xFFu, ab = a & 0xFFu;
    uint32_t br = (b >> 16) & 0xFFu, bg = (b >> 8) & 0xFFu, bb = b & 0xFFu;
    uint32_t inv = den - num;
    uint32_t r = (ar * inv + br * num + den / 2u) / den;
    uint32_t g = (ag * inv + bg * num + den / 2u) / den;
    uint32_t bl = (ab * inv + bb * num + den / 2u) / den;
    return (r << 16) | (g << 8) | bl;
}

static uint32_t scale_rgb888(uint32_t rgb, float k)
{
    k = mp_clampf(k, 0.0f, 1.0f);
    uint32_t r = (uint32_t)((float)((rgb >> 16) & 0xFFu) * k + 0.5f);
    uint32_t g = (uint32_t)((float)((rgb >> 8) & 0xFFu) * k + 0.5f);
    uint32_t b = (uint32_t)((float)(rgb & 0xFFu) * k + 0.5f);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    return (r << 16) | (g << 8) | b;
}

static uint32_t kelvin_to_rgb888(uint16_t kelvin)
{
    static const uint16_t k_stops[5] = {2700u, 3500u, 4500u, 5500u, 6500u};
    static const uint32_t k_cols[5] = {
        0xFFD296u, /* 2700K Warm Tungsten */
        0xFFE6C0u, /* 3500K Warm Softbox */
        0xFFF6E8u, /* 4500K Profoto Neutral Studio */
        0xFFFFFFu, /* 5500K Pure Daylight */
        0xD4E9FFu, /* 6500K Cool Studio Key */
    };
    if (kelvin <= k_stops[0]) return k_cols[0];
    if (kelvin >= k_stops[4]) return k_cols[4];
    for (int i = 0; i < 4; ++i) {
        if (kelvin <= k_stops[i + 1]) {
            return lerp_rgb888(k_cols[i], k_cols[i + 1],
                               (uint32_t)(kelvin - k_stops[i]),
                               (uint32_t)(k_stops[i + 1] - k_stops[i]));
        }
    }
    return k_cols[2];
}

static uint8_t rgb888_luma(uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFFu;
    uint32_t g = (rgb >> 8) & 0xFFu;
    uint32_t b = rgb & 0xFFu;
    return (uint8_t)((r * 77u + g * 150u + b * 29u) >> 8);
}

static uint32_t fill_base_rgb(const light_state_t *st)
{
    if (st->red_safe) return 0xFF3410u;
    return kelvin_to_rgb888(st->kelvin);
}

static void ambient_colors_now(const light_state_t *st, uint32_t *out_top,
                               uint32_t *out_mid, uint32_t *out_bot)
{
    const ambient_scene_t *sc = &k_amb_scenes[st->ambient_scene % 3u];
    float w1 = 0.5f + 0.5f * mp_sinf(st->amb_phase);
    float w2 = 0.5f + 0.5f * mp_sinf(st->amb_phase * 1.7f + 1.1f);
    if (st->ambient_scene == 2u) {
        /* Subtle organic candle breath */
        w1 = mp_clampf(0.55f + 0.28f * mp_sinf(st->amb_phase * 2.4f)
                       + 0.17f * mp_sinf(st->amb_phase * 5.3f + 0.7f), 0.0f, 1.0f);
    }
    uint32_t t1 = (uint32_t)(w1 * 255.0f + 0.5f);
    uint32_t t2 = (uint32_t)(w2 * 255.0f + 0.5f);

    uint32_t top = lerp_rgb888(sc->top_a, sc->top_b, t1, 255u);
    uint32_t mid = lerp_rgb888(sc->mid_a, sc->mid_b, t2, 255u);
    uint32_t bot = lerp_rgb888(sc->bot_a, sc->bot_b, t1, 255u);

    /* Optional subtle hue tint shift when gliding along the ambient strip */
    if (st->hue_offset_deg > 1.0f || st->hue_offset_deg < -1.0f) {
        float h = st->hue_offset_deg;
        if (h < 0.0f) h += 360.0f;
        uint32_t tint = mp_hsv_to_rgb888(h, 0.72f, 0.95f);
        mid = lerp_rgb888(mid, tint, 96u, 255u);
        bot = lerp_rgb888(bot, tint, 64u, 255u);
    }

    float dim = 0.20f + 0.80f * ((float)st->dim_pct * 0.01f);
    *out_top = scale_rgb888(top, dim);
    *out_mid = scale_rgb888(mid, dim);
    *out_bot = scale_rgb888(bot, dim);
}

static void sync_leds_uniform(mp_ctx_t *ctx, uint32_t rgb)
{
    if (ctx && ctx->set_interact_leds) {
        uint32_t leds[6] = {rgb, rgb, rgb, rgb, rgb, rgb};
        ctx->set_interact_leds(ctx, leds);
    }
}

static void sync_leds_for_state(mp_ctx_t *ctx, light_state_t *st)
{
    if (!ctx || !ctx->set_interact_leds || !st) return;
    uint32_t leds[6] = {0};
    if (st->light_on) {
        if (st->mode == 1u) {
            uint8_t bit = k_sos_seq[(ctx->now_ms / 180u) % 28u];
            uint32_t c = bit ? 0xFFFFFFu : 0u;
            for (int i = 0; i < 6; ++i) leds[i] = c;
        } else if (st->mode == 2u) {
            uint32_t c_top, c_mid, c_bot;
            ambient_colors_now(st, &c_top, &c_mid, &c_bot);
            leds[0] = c_top;
            leds[1] = lerp_rgb888(c_top, c_mid, 1u, 2u);
            leds[2] = c_mid;
            leds[3] = lerp_rgb888(c_mid, c_bot, 1u, 2u);
            leds[4] = c_bot;
            leds[5] = c_bot;
        } else {
            uint32_t c = scale_rgb888(fill_base_rgb(st), (float)st->dim_pct * 0.01f);
            for (int i = 0; i < 6; ++i) leds[i] = c;
        }
    }
    if (!st->leds_valid || memcmp(st->last_leds, leds, sizeof(leds)) != 0) {
        memcpy(st->last_leds, leds, sizeof(leds));
        st->leds_valid = true;
        ctx->set_interact_leds(ctx, leds);
    }
}

static void lt_sync_power_hw(mp_ctx_t *ctx, light_state_t *st)
{
    if (!ctx || !st) return;
    if (ctx->set_brightness) {
        if (st->light_on) {
            ctx->set_brightness(ctx, st->dim_pct);
        } else if (ctx->store) {
            ctx->set_brightness(ctx, ctx->store->brightness_pct);
        }
    }
    sync_leds_for_state(ctx, st);
}

/* ── App Lifecycle & Input ───────────────────────────────────────────────── */
static void lt_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    light_state_t *st = (light_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->mode = (tab <= 2u) ? tab : 0u;
    st->light_on = true;
    st->hud_visible = true;
    st->kelvin = 4500u;
    st->dim_pct = 90u;
    st->last_k_detent = (int16_t)(st->kelvin / 200u);
    st->last_d_detent = (int8_t)(st->dim_pct / 10u);
    lt_sync_power_hw(ctx, st);
}

static void lt_exit(mp_ctx_t *ctx, void *state)
{
    light_state_t *st = (light_state_t *)state;
    if (st) st->leds_valid = false;
    sync_leds_uniform(ctx, 0u);
    if (ctx && ctx->set_brightness && ctx->store) {
        ctx->set_brightness(ctx, ctx->store->brightness_pct);
    }
}

static void lt_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    light_state_t *st = (light_state_t *)state;
    if (!ctx || !st) return;

    if (st->touch_glow_ms > 0u) {
        st->touch_glow_ms = (dt_ms >= st->touch_glow_ms) ? 0u : (uint16_t)(st->touch_glow_ms - dt_ms);
    }

    float dt = (float)dt_ms * 0.001f;
    if (dt > 0.05f) dt = 0.05f;
    st->amb_phase += dt * 0.85f;
    if (st->amb_phase >= LT_TWO_PI_F) st->amb_phase -= LT_TWO_PI_F;

    if (!st->light_on) {
        sync_leds_for_state(ctx, st);
        return;
    }

    if (st->mode == 1u) {
        uint8_t bit = k_sos_seq[(ctx->now_ms / 180u) % 28u];
        if (bit && !st->last_sos_bit && ctx->haptic) {
            ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        st->last_sos_bit = bit;
    }
    sync_leds_for_state(ctx, st);
}

static void set_kelvin_with_haptic(mp_ctx_t *ctx, light_state_t *st, int new_k)
{
    if (!ctx || !st) return;
    new_k = mp_clampi(new_k, LT_KELVIN_MIN, LT_KELVIN_MAX);
    bool was_off = !st->light_on;
    st->kelvin = (uint16_t)new_k;
    st->red_safe = false;
    st->light_on = true;
    if (was_off && ctx->set_brightness) ctx->set_brightness(ctx, st->dim_pct);
    int16_t k_det = (int16_t)(new_k / 200);
    if (k_det != st->last_k_detent) {
        st->last_k_detent = k_det;
        if (ctx->haptic) {
            bool major = (new_k <= 2750 || new_k >= 6450 ||
                          (new_k >= 4450 && new_k <= 4550));
            ctx->haptic(ctx, major ? MP_HAPTIC_TICK : MP_HAPTIC_SOFT);
        }
    }
}

static void set_dim_with_haptic(mp_ctx_t *ctx, light_state_t *st, int new_dim)
{
    if (!ctx || !st) return;
    new_dim = mp_clampi(new_dim, LT_DIM_MIN, LT_DIM_MAX);
    st->dim_pct = (uint8_t)new_dim;
    st->light_on = true;
    if (ctx->set_brightness) ctx->set_brightness(ctx, st->dim_pct);
    int8_t d_det = (int8_t)(new_dim / 10);
    if (d_det != st->last_d_detent) {
        st->last_d_detent = d_det;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    }
}

static void lt_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    light_state_t *st = (light_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        st->light_on = !st->light_on;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        lt_sync_power_hw(ctx, st);
        return;
    }

    if (ev->type == MP_INP_DOWN) {
        st->adjusted = false;
        st->dragging = (ev->y >= 54 && ev->y < MP_COMPACT_TAB_TOP);
        st->drag_on_strip = (ev->y >= 374 && ev->y < MP_COMPACT_TAB_TOP);
        st->drag_accum_y = 0;
        if (st->dragging && st->mode == 0u && st->drag_on_strip && st->hud_visible) {
            int k = LT_KELVIN_MIN + (mp_clampi(ev->x - LT_RULER_X0, 0, LT_RULER_W) * LT_KELVIN_SPAN) / LT_RULER_W;
            set_kelvin_with_haptic(ctx, st, k);
            st->touch_glow_ms = 1200u;
        }
        return;
    }

    if (ev->type == MP_INP_MOVE && st->dragging) {
        if (ev->dx || ev->dy) st->adjusted = true;
        if (st->mode == 0u) {
            st->touch_glow_ms = 1400u;
            if (st->drag_on_strip && st->hud_visible) {
                int k = LT_KELVIN_MIN + (mp_clampi(ev->x - LT_RULER_X0, 0, LT_RULER_W) * LT_KELVIN_SPAN) / LT_RULER_W;
                set_kelvin_with_haptic(ctx, st, k);
                return;
            }
            if (ev->dx != 0) {
                int k = (int)st->kelvin + (int)ev->dx * 10;
                set_kelvin_with_haptic(ctx, st, k);
            }
            if (ev->dy != 0) {
                st->drag_accum_y = (int16_t)(st->drag_accum_y + ev->dy);
                int step = (int)st->drag_accum_y / 3;
                if (step != 0) {
                    st->drag_accum_y = (int16_t)(st->drag_accum_y - step * 3);
                    set_dim_with_haptic(ctx, st, (int)st->dim_pct - step);
                }
            }
            return;
        }
        if (st->mode == 2u) {
            if (ev->dx != 0) {
                st->hue_offset_deg += (float)ev->dx * 0.45f;
                if (st->hue_offset_deg > 180.0f) st->hue_offset_deg -= 360.0f;
                if (st->hue_offset_deg < -180.0f) st->hue_offset_deg += 360.0f;
            }
            if (ev->dy != 0) {
                st->drag_accum_y = (int16_t)(st->drag_accum_y + ev->dy);
                int step = (int)st->drag_accum_y / 3;
                if (step != 0) {
                    st->drag_accum_y = (int16_t)(st->drag_accum_y - step * 3);
                    set_dim_with_haptic(ctx, st, (int)st->dim_pct - step);
                }
            }
            return;
        }
    }

    if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
        st->dragging = false;
        st->drag_on_strip = false;
        st->drag_accum_y = 0;
        return;
    }

    /* The shell emits a final swipe even when MOVE already adjusted the light. */
    if (st->adjusted && (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN ||
        ((st->mode == 0u || st->mode == 2u) &&
         (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT)))) return;

    /* Fallback swipe handling for hardware touch drivers without intermediate MOVE */
    if (st->mode == 0u) {
        if (ev->type == MP_INP_SWIPE_RIGHT) {
            set_kelvin_with_haptic(ctx, st, (int)st->kelvin + 500);
            st->touch_glow_ms = 1200u;
            sync_leds_for_state(ctx, st);
            return;
        }
        if (ev->type == MP_INP_SWIPE_LEFT) {
            set_kelvin_with_haptic(ctx, st, (int)st->kelvin - 500);
            st->touch_glow_ms = 1200u;
            sync_leds_for_state(ctx, st);
            return;
        }
        if (ev->type == MP_INP_SWIPE_UP) {
            set_dim_with_haptic(ctx, st, (int)st->dim_pct + 15);
            st->touch_glow_ms = 1200u;
            sync_leds_for_state(ctx, st);
            return;
        }
        if (ev->type == MP_INP_SWIPE_DOWN) {
            set_dim_with_haptic(ctx, st, (int)st->dim_pct - 15);
            st->touch_glow_ms = 1200u;
            sync_leds_for_state(ctx, st);
            return;
        }
    } else if (st->mode == 2u) {
        if (ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_SWIPE_LEFT) {
            st->ambient_scene = (ev->type == MP_INP_SWIPE_RIGHT)
                ? (uint8_t)((st->ambient_scene + 1u) % 3u)
                : (uint8_t)((st->ambient_scene + 2u) % 3u);
            st->hue_offset_deg = 0.0f;
            st->light_on = true;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            lt_sync_power_hw(ctx, st);
            return;
        }
        if (ev->type == MP_INP_SWIPE_UP) {
            set_dim_with_haptic(ctx, st, (int)st->dim_pct + 15);
            sync_leds_for_state(ctx, st);
            return;
        }
        if (ev->type == MP_INP_SWIPE_DOWN) {
            set_dim_with_haptic(ctx, st, (int)st->dim_pct - 15);
            sync_leds_for_state(ctx, st);
            return;
        }
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* When HUD is hidden on Fill/Ambient, first tap cleanly restores HUD */
    if (!st->hud_visible && st->light_on && st->mode != 1u) {
        st->hud_visible = true;
        return;
    }

    /* Top Back Chevron */
    if (mp_ui_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Top-Right Power Toggle Dot */
    if (ev->y < 64 && ev->x >= 384) {
        st->light_on = !st->light_on;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        lt_sync_power_hw(ctx, st);
        return;
    }

    /* Single Ultra-Slim Bottom Mode Line: 补光 | SOS | 氛围 */
    int m = mp_compact_tab_at(ev->x, ev->y, 3);
    if (m >= 0) {
        st->mode = (uint8_t)m;
        st->light_on = true;
        st->hud_visible = true;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        lt_sync_power_hw(ctx, st);
        return;
    }

    /* Tab 0 Kelvin Ruler direct tap */
    if (st->mode == 0u && ev->y >= 374 && ev->y < MP_COMPACT_TAB_TOP) {
        int k = LT_KELVIN_MIN + (mp_clampi(ev->x - LT_RULER_X0, 0, LT_RULER_W) * LT_KELVIN_SPAN) / LT_RULER_W;
        set_kelvin_with_haptic(ctx, st, k);
        st->touch_glow_ms = 1200u;
        sync_leds_for_state(ctx, st);
        return;
    }

    /* Tab 2 Ambient Hue Strip direct scene tap (极光 / 落日 / 烛光) */
    if (st->mode == 2u && ev->y >= 374 && ev->y < MP_COMPACT_TAB_TOP) {
        int idx = mp_clampi((ev->x - LT_RULER_X0) * 3 / LT_RULER_W, 0, 2);
        st->ambient_scene = (uint8_t)idx;
        st->hue_offset_deg = 0.0f;
        st->light_on = true;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        lt_sync_power_hw(ctx, st);
        return;
    }

    /* Center area tap: SOS toggles transmit; Fill/Ambient toggles pure light HUD */
    if (st->mode == 1u) {
        st->light_on = !st->light_on;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        lt_sync_power_hw(ctx, st);
    } else if (!st->light_on) {
        st->light_on = true;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        lt_sync_power_hw(ctx, st);
    } else {
        st->hud_visible = !st->hud_visible;
    }
}

/* ── Fast Full-Bleed Optical Surface Renderers (Zero Float Inner Loop) ───── */
static void render_softbox_surface(mp_canvas_t *fb, uint32_t base_rgb, uint8_t dim_pct)
{
    if (!fb || !fb->pixels) return;
    int w = fb->width;
    int h = fb->height;
    float dim_scale = (float)dim_pct * 0.01f;

    /* 64-entry Profoto parabolic softbox vignette LUT (center 100% -> edge 76%) */
    uint16_t lut[65];
    for (int i = 0; i <= 64; ++i) {
        float t = (float)i / 64.0f;
        float vig = 1.0f - 0.24f * (t * t);
        uint32_t c = scale_rgb888(base_rgb, dim_scale * vig);
        lut[i] = mp_rgb565(c);
    }

    int cx = w / 2;
    int cy = h / 2;

    for (int y = 0; y < h; ++y) {
        int dy = y - cy;
        uint32_t dy2 = (uint32_t)(dy * dy);
        uint16_t *row = fb->pixels + y * w;
        for (int x = 0; x < w; ++x) {
            int dx = x - cx;
            uint32_t d2 = (uint32_t)(dx * dx) + dy2;
            uint32_t idx = (d2 * 145u) >> 18;
            if (idx > 64u) idx = 64u;
            row[x] = lut[idx];
        }
    }
    mp_canvas_mark_dirty(fb, 0, 0, w, h);
}

static void render_ambient_surface(mp_canvas_t *fb, const light_state_t *st)
{
    if (!fb || !fb->pixels) return;
    int w = fb->width;
    int h = fb->height;
    int lim_w = (w <= 480) ? w : 480;

    uint32_t c_top, c_mid, c_bot;
    ambient_colors_now(st, &c_top, &c_mid, &c_bot);

    /* 128-entry smooth 3-stop OLED aurora / sunset / candle palette */
    uint16_t pal[128];
    for (int i = 0; i < 64; ++i) {
        pal[i] = mp_rgb565(lerp_rgb888(c_top, c_mid, (uint32_t)i, 63u));
    }
    for (int i = 64; i < 128; ++i) {
        pal[i] = mp_rgb565(lerp_rgb888(c_mid, c_bot, (uint32_t)(i - 64), 63u));
    }

    /* Gentle organic horizontal curtain ripple (computed once per column) */
    int8_t wave_x[480];
    float amp = (st->ambient_scene == 0u) ? 14.0f : ((st->ambient_scene == 1u) ? 7.0f : 10.0f);
    for (int x = 0; x < lim_w; ++x) {
        float u = (float)x / (float)lim_w;
        float s = mp_sinf(u * 6.283185f + st->amb_phase)
                + 0.45f * mp_cosf(u * 11.5f - st->amb_phase * 1.4f);
        int off = (int)(s * amp);
        wave_x[x] = (int8_t)mp_clampi(off, -24, 24);
    }

    for (int y = 0; y < h; ++y) {
        int base_idx = (y * 127) / ((h > 1) ? (h - 1) : 1);
        uint16_t *row = fb->pixels + y * w;
        for (int x = 0; x < lim_w; ++x) {
            int idx = base_idx + (int)wave_x[x];
            if (idx < 0) idx = 0;
            else if (idx > 127) idx = 127;
            row[x] = pal[idx];
        }
    }
    mp_canvas_mark_dirty(fb, 0, 0, w, h);
}

static void render_sos_crimson_bg(mp_canvas_t *fb)
{
    if (!fb || !fb->pixels) return;
    render_softbox_surface(fb, 0x360606u, 100u);
}

/* ── Minimal High-Contrast Adaptive Micro HUD ────────────────────────────── */
static void render_top_hud(mp_canvas_t *fb, const light_state_t *st, bool en,
                           uint16_t ink_pri, uint16_t ink_sec, bool dark_ink)
{
    mp_icon_chevron_left(fb, 34, 28, 18, ink_pri);

    char hdr[48];
    if (st->mode == 0u) {
        if (!st->light_on) {
            snprintf(hdr, sizeof(hdr), "%s", en ? "LIGHT OFF" : "补光待机");
        } else if (st->red_safe) {
            snprintf(hdr, sizeof(hdr), en ? "RED · %u%%" : "夜视红光 · %u%%", (unsigned)st->dim_pct);
        } else {
            snprintf(hdr, sizeof(hdr), "%uK · %u%%", (unsigned)st->kelvin, (unsigned)st->dim_pct);
        }
    } else if (st->mode == 1u) {
        if (st->light_on) {
            snprintf(hdr, sizeof(hdr), "%s", en ? "SOS BEACON" : "SOS 信标");
        } else {
            snprintf(hdr, sizeof(hdr), "%s", en ? "SOS STANDBY" : "SOS 待机");
        }
    } else {
        const ambient_scene_t *sc = &k_amb_scenes[st->ambient_scene % 3u];
        if (!st->light_on) {
            snprintf(hdr, sizeof(hdr), "%s", en ? "AMBIENT OFF" : "氛围待机");
        } else {
            snprintf(hdr, sizeof(hdr), "%s · %u%%", en ? sc->en : sc->zh, (unsigned)st->dim_pct);
        }
    }

    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 72, 15, 336, MP_ALIGN_CENTER, hdr, ink_pri, 255u);

    /* Right tactile optical status indicator dot (tap to toggle light) */
    if (st->light_on) {
        mp_gfx_fill_circle(fb, 440.0f, 28.0f, 5.5f, MP_C_ORANGE, 255u);
        mp_gfx_stroke_circle(fb, 440.0f, 28.0f, 9.5f, 1.3f, ink_sec, dark_ink ? 95u : 130u);
    } else {
        mp_gfx_stroke_circle(fb, 440.0f, 28.0f, 6.0f, 1.6f, ink_sec, 200u);
    }
}

static void render_mode_line(mp_canvas_t *fb, const light_state_t *st, bool en,
                             uint16_t ink_sec, bool dark_ink)
{
    mp_gfx_fill_rect_a(fb, 0, LT_NAV_Y, MP_LCD_W, MP_LCD_H - LT_NAV_Y,
                       MP_C_BG, dark_ink ? 22u : 112u);
    const char *tabs[] = {en ? "Fill" : "补光", "SOS", en ? "Ambient" : "氛围"};
    mp_compact_tabs_ink(fb, tabs, 3, st->mode, dark_ink ? LT_C_DARK_INK : LT_C_LIGHT_INK,
                        ink_sec, MP_C_ORANGE);
}

static void render_tab0_hud(mp_canvas_t *fb, const light_state_t *st,
                            uint16_t ink_pri, uint16_t ink_sec, bool dark_ink)
{
    bool active_touch = st->dragging || st->touch_glow_ms > 0u;
    uint8_t guide_a = active_touch ? (dark_ink ? 72u : 95u) : (dark_ink ? 30u : 42u);

    /* Optical 2D Crosshair mapped directly to (kelvin, dim_pct) */
    int rx = LT_PAD_X0 + ((int)(st->kelvin - LT_KELVIN_MIN) * (LT_PAD_X1 - LT_PAD_X0)) / LT_KELVIN_SPAN;
    int ry = LT_PAD_Y1 - ((int)(st->dim_pct - LT_DIM_MIN) * (LT_PAD_Y1 - LT_PAD_Y0)) / (LT_DIM_MAX - LT_DIM_MIN);
    rx = mp_clampi(rx, LT_PAD_X0, LT_PAD_X1);
    ry = mp_clampi(ry, LT_PAD_Y0, LT_PAD_Y1);

    float rad = active_touch ? 20.0f : 13.0f;
    int gap = (int)rad + 6;

    /* Whisper-fine broken axis hairlines */
    if (rx - gap > LT_PAD_X0) {
        mp_gfx_hline(fb, LT_PAD_X0, ry, (rx - gap) - LT_PAD_X0, ink_sec, guide_a);
    }
    if (LT_PAD_X1 > rx + gap) {
        mp_gfx_hline(fb, rx + gap, ry, LT_PAD_X1 - (rx + gap), ink_sec, guide_a);
    }
    if (ry - gap > LT_PAD_Y0) {
        mp_gfx_vline(fb, rx, LT_PAD_Y0, (ry - gap) - LT_PAD_Y0, ink_sec, guide_a);
    }
    if (LT_PAD_Y1 > ry + gap) {
        mp_gfx_vline(fb, rx, ry + gap, LT_PAD_Y1 - (ry + gap), ink_sec, guide_a);
    }

    /* Leica rangefinder optical reticle */
    uint8_t ring_a = active_touch ? 225u : (dark_ink ? 115u : 135u);
    mp_gfx_stroke_circle(fb, (float)rx, (float)ry, rad, 1.6f, ink_pri, ring_a);
    mp_gfx_hline(fb, rx - (int)rad - 5, ry, 5, ink_pri, ring_a);
    mp_gfx_hline(fb, rx + (int)rad + 1, ry, 5, ink_pri, ring_a);
    mp_gfx_vline(fb, rx, ry - (int)rad - 5, 5, ink_pri, ring_a);
    mp_gfx_vline(fb, rx, ry + (int)rad + 1, 5, ink_pri, ring_a);
    mp_gfx_fill_circle(fb, (float)rx, (float)ry, active_touch ? 3.5f : 2.8f, MP_C_ORANGE, 255u);

    /* Live micro coordinate readout beside crosshair while dragging */
    if (active_touch) {
        char tip[32];
        snprintf(tip, sizeof(tip), "%uK · %u%%", (unsigned)st->kelvin, (unsigned)st->dim_pct);
        int tw = mp_font_measure(MP_FONT_SM, tip);
        int tx = (rx + 28 + tw <= 448) ? (rx + 26) : (rx - 26 - tw);
        int ty = (ry - 32 >= 62) ? (ry - 32) : (ry + 24);
        mp_font_draw(fb, MP_FONT_SM, tx, ty, tip, ink_pri, 235u);
    }

    /* Right-edge micro vertical dimmer scale ticks (x=456..464, y=104..334) */
    for (int t = 0; t <= 9; ++t) {
        int ty = 334 - (t * 230) / 9;
        bool maj = (t == 0 || t == 4 || t == 9);
        int tw = maj ? 8 : 4;
        mp_gfx_hline(fb, 464 - tw, ty, tw, ink_sec, maj ? 130u : 75u);
    }
    int dim_y = 334 - ((int)(st->dim_pct - LT_DIM_MIN) * 230) / (LT_DIM_MAX - LT_DIM_MIN);
    mp_gfx_fill_circle(fb, 452.0f, (float)dim_y, 3.0f, MP_C_ORANGE, 255u);

    /* Bottom Precision Optical Kelvin Ruler (x=48..432, y=382..428) */
    for (int i = 0; i < 48; ++i) {
        int sx = LT_RULER_X0 + (i * LT_RULER_W) / 48;
        int sw = ((i + 1) * LT_RULER_W) / 48 - (i * LT_RULER_W) / 48;
        uint16_t k_sample = (uint16_t)(LT_KELVIN_MIN + (i * LT_KELVIN_SPAN) / 47);
        uint16_t scol = mp_rgb565(kelvin_to_rgb888(k_sample));
        mp_gfx_fill_rect(fb, sx, LT_RULER_BAR_Y, sw, 3, scol);
    }
    mp_gfx_stroke_round_rect(fb, LT_RULER_X0 - 1, LT_RULER_BAR_Y - 1, LT_RULER_W + 2, 5, 2,
                             1, ink_sec, dark_ink ? 65u : 95u);

    /* Etched Kelvin tick marks (20 steps, 5 major stops) */
    for (int i = 0; i <= 19; ++i) {
        int tx = LT_RULER_X0 + (i * LT_RULER_W) / 19;
        bool major = (i == 0 || i == 4 || i == 9 || i == 14 || i == 19);
        int th = major ? 9 : 5;
        mp_gfx_vline(fb, tx, LT_RULER_BAR_Y + 5, th, ink_sec, major ? 165u : 90u);
    }

    /* Crisp #FF4C01 sliding Kelvin index pointer */
    int kx = LT_RULER_X0 + ((int)(st->kelvin - LT_KELVIN_MIN) * LT_RULER_W) / LT_KELVIN_SPAN;
    mp_gfx_fill_tri(fb, (float)kx, (float)(LT_RULER_BAR_Y - 1),
                    (float)(kx - 5), (float)(LT_RULER_BAR_Y - 9),
                    (float)(kx + 5), (float)(LT_RULER_BAR_Y - 9),
                    MP_C_ORANGE, 255u);
    mp_gfx_vline(fb, kx, LT_RULER_BAR_Y - 1, 14, MP_C_ORANGE, 240u);

    /* Clean lens-barrel Kelvin stop numerals */
    mp_font_draw(fb, MP_FONT_SM, LT_RULER_X0, LT_RULER_BAR_Y + 15, "2700K", ink_sec, 195u);
    mp_font_draw_aligned(fb, MP_FONT_SM, LT_RULER_X0, LT_RULER_BAR_Y + 15, LT_RULER_W, MP_ALIGN_CENTER,
                         "4500K", ink_sec, 195u);
    mp_font_draw_aligned(fb, MP_FONT_SM, LT_RULER_X0, LT_RULER_BAR_Y + 15, LT_RULER_W, MP_ALIGN_RIGHT,
                         "6500K", ink_sec, 195u);
}

static void render_tab1_sos(mp_canvas_t *fb, const light_state_t *st, uint32_t now_ms, bool en,
                            bool flash_on, uint16_t ink_pri, uint16_t ink_sec)
{
    uint32_t step = (now_ms / 180u) % 28u;
    uint16_t accent = flash_on ? LT_C_CRIMSON_HI : (st->light_on ? LT_C_CRIMSON_HI : LT_C_CRIMSON_DIM);
    uint16_t frame_col = flash_on ? LT_C_CRIMSON_HI : (st->light_on ? MP_C_ORANGE : ink_sec);

    /* Precision optical tactical beacon reticle (cx=240, cy=188) */
    mp_gfx_stroke_circle(fb, 240.0f, 188.0f, 82.0f, 1.5f, accent, st->light_on ? 165u : 80u);
    mp_gfx_stroke_circle(fb, 240.0f, 188.0f, 66.0f, 2.2f, frame_col, st->light_on ? 235u : 110u);

    /* Tactical corner alignment brackets */
    const int bx0 = 132, bx1 = 348, by0 = 96, by1 = 280, blen = 18;
    mp_gfx_hline(fb, bx0, by0, blen, accent, 210u);
    mp_gfx_vline(fb, bx0, by0, blen, accent, 210u);
    mp_gfx_hline(fb, bx1 - blen, by0, blen, accent, 210u);
    mp_gfx_vline(fb, bx1, by0, blen, accent, 210u);
    mp_gfx_hline(fb, bx0, by1, blen, accent, 210u);
    mp_gfx_vline(fb, bx0, by1 - blen, blen, accent, 210u);
    mp_gfx_hline(fb, bx1 - blen, by1, blen, accent, 210u);
    mp_gfx_vline(fb, bx1, by1 - blen, blen, accent, 210u);

    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 120, 162, 240, MP_ALIGN_CENTER,
                         "SOS", flash_on ? LT_C_DARK_INK : (st->light_on ? MP_C_WHITE : ink_sec), 255u);

    /* Live Vector Morse Timing Bar: ···  ───  ··· (y=310..356) */
    int cy_bar = 324;
    for (int i = 0; i < 9; ++i) {
        const sos_sym_t *sym = &k_sos_syms[i];
        bool lit = st->light_on &&
                   (step >= (uint32_t)sym->start_step) &&
                   (step < (uint32_t)sym->start_step + (uint32_t)sym->len_units);
        bool passed = st->light_on && (step >= (uint32_t)sym->start_step + (uint32_t)sym->len_units);

        uint16_t scol;
        uint8_t sa;
        if (lit) {
            scol = flash_on ? LT_C_CRIMSON_HI : MP_C_WHITE;
            sa = 255u;
        } else if (passed) {
            scol = accent;
            sa = 165u;
        } else {
            scol = ink_sec;
            sa = 85u;
        }

        if (sym->len_units == 1u) {
            float dcx = (float)sym->x + (float)sym->w * 0.5f;
            if (lit) mp_gfx_fill_circle(fb, dcx, (float)cy_bar, 10.5f, accent, 65u);
            mp_gfx_fill_circle(fb, dcx, (float)cy_bar, 6.5f, scol, sa);
        } else {
            if (lit) {
                mp_gfx_fill_round_rect_a(fb, sym->x - 3, cy_bar - 8, sym->w + 6, 16, 8, accent, 65u);
            }
            mp_gfx_fill_round_rect_a(fb, sym->x, cy_bar - 5, sym->w, 10, 5, scol, sa);
        }
    }

    /* 28-step live Morse sweep playhead ruler */
    const int px0 = 68, pw = 344, py = 352;
    mp_gfx_hline(fb, px0, py, pw, ink_sec, 70u);
    if (st->light_on) {
        int head_x = px0 + ((int)step * pw) / 27;
        mp_gfx_fill_rect(fb, px0, py - 1, head_x - px0 + 1, 3, accent);
        mp_gfx_fill_circle(fb, (float)head_x, (float)py, 3.5f, flash_on ? LT_C_CRIMSON_HI : MP_C_WHITE, 255u);
    }

    /* Minimal BOOT toggle cue */
    const char *cue = st->light_on
        ? (en ? "BOOT / TAP TO PAUSE" : "按 BOOT 或轻触暂停")
        : (en ? "BOOT / TAP TO TRANSMIT" : "按 BOOT 或轻触启动");
    mp_font_draw_aligned(fb, MP_FONT_SM, 60, 384, 360, MP_ALIGN_CENTER, cue,
                         flash_on ? ink_pri : ink_sec, 215u);
}

static void render_tab2_hud(mp_canvas_t *fb, const light_state_t *st, bool en,
                            bool bot_dark_ink)
{
    uint16_t lbl_pri = bot_dark_ink ? LT_C_DARK_INK : LT_C_LIGHT_INK;
    uint16_t lbl_sec = bot_dark_ink ? LT_C_DARK_SEC : LT_C_LIGHT_SEC;

    /* Minimal bottom ambient hue ribbon (x=48..432, y=392) */
    for (int i = 0; i < 48; ++i) {
        int sx = LT_RULER_X0 + (i * LT_RULER_W) / 48;
        int sw = ((i + 1) * LT_RULER_W) / 48 - (i * LT_RULER_W) / 48;
        uint32_t c;
        if (i < 16) c = lerp_rgb888(0x16B89Au, 0x6234C8u, (uint32_t)i, 15u);
        else if (i < 32) c = lerp_rgb888(0x6234C8u, 0xFF4C01u, (uint32_t)(i - 16), 15u);
        else c = lerp_rgb888(0xFF4C01u, 0xFFD26Au, (uint32_t)(i - 32), 15u);
        mp_gfx_fill_rect(fb, sx, LT_RULER_BAR_Y, sw, 4, mp_rgb565(c));
    }

    /* 3 clean scene markers directly under hue ribbon (极光 · 落日 · 烛光) */
    int seg_w = LT_RULER_W / 3;
    for (int i = 0; i < 3; ++i) {
        int sx = LT_RULER_X0 + i * seg_w;
        bool sel = ((int)st->ambient_scene == i);
        if (sel) {
            int cx = sx + seg_w / 2;
            mp_gfx_fill_circle(fb, (float)cx, (float)(LT_RULER_BAR_Y + 2), 5.0f, MP_C_WHITE, 255u);
            mp_gfx_stroke_circle(fb, (float)cx, (float)(LT_RULER_BAR_Y + 2), 6.5f, 1.5f, MP_C_ORANGE, 255u);
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, sx, LT_RULER_BAR_Y + 12, seg_w, MP_ALIGN_CENTER,
                             en ? k_amb_scenes[i].en : k_amb_scenes[i].zh,
                             sel ? lbl_pri : lbl_sec, sel ? 255u : 205u);
    }
}

static void lt_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const light_state_t *st = (const light_state_t *)state;
    if (!ctx || !st || !fb || !fb->pixels) return;
    bool en = ctx->lang_en;

    bool flash_on = false;
    bool dark_ink = false;
    bool amb_bot_dark = false;

    if (!st->light_on) {
        mp_canvas_clear(fb, MP_C_BG);
    } else if (st->mode == 0u) {
        uint32_t base_rgb = fill_base_rgb(st);
        render_softbox_surface(fb, base_rgb, st->dim_pct);
        uint32_t center_rgb = scale_rgb888(base_rgb, (float)st->dim_pct * 0.01f);
        dark_ink = (rgb888_luma(center_rgb) >= 120u);
    } else if (st->mode == 1u) {
        flash_on = (k_sos_seq[(ctx->now_ms / 180u) % 28u] != 0u);
        if (flash_on) {
            mp_canvas_clear(fb, MP_C_WHITE);
            dark_ink = true;
        } else {
            render_sos_crimson_bg(fb);
            dark_ink = false;
        }
    } else {
        uint32_t c_top, c_mid, c_bot;
        ambient_colors_now(st, &c_top, &c_mid, &c_bot);
        render_ambient_surface(fb, st);
        dark_ink = (rgb888_luma(c_top) >= 145u);
        amb_bot_dark = (rgb888_luma(c_bot) >= 145u);
    }

    /* Fullscreen pure emitter mode when user hides HUD on Fill / Ambient */
    if (!st->hud_visible && st->light_on && st->mode != 1u) {
        return;
    }

    uint16_t ink_pri = dark_ink ? LT_C_DARK_INK : LT_C_LIGHT_INK;
    uint16_t ink_sec = dark_ink ? LT_C_DARK_SEC : LT_C_LIGHT_SEC;

    render_top_hud(fb, st, en, ink_pri, ink_sec, dark_ink);

    if (st->mode == 0u) {
        render_tab0_hud(fb, st, ink_pri, ink_sec, dark_ink);
    } else if (st->mode == 1u) {
        render_tab1_sos(fb, st, ctx->now_ms, en, flash_on, ink_pri, ink_sec);
    } else {
        render_tab2_hud(fb, st, en, amb_bot_dark);
    }

    bool nav_dark_ink = (st->mode == 2u) ? amb_bot_dark : dark_ink;
    uint16_t nav_ink_sec = nav_dark_ink ? LT_C_DARK_SEC : LT_C_LIGHT_SEC;
    render_mode_line(fb, st, en, nav_ink_sec, nav_dark_ink);
}

static bool lt_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action, int32_t p1, const char *p2, char *reply, size_t cap)
{
    light_state_t *st = (light_state_t *)state;
    if (!st || !action) return false;
    if (strcmp(action, "light_off") == 0) {
        st->light_on = false;
        lt_sync_power_hw(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "%s", "Light off");
        return true;
    }
    if (strcmp(action, "light_set") != 0) return false;

    st->light_on = true;
    st->hud_visible = true;
    if (p1 > 0) {
        st->dim_pct = (uint8_t)mp_clampi((int)p1, LT_DIM_MIN, LT_DIM_MAX);
    }
    if (p2) {
        if (strcmp(p2, "white") == 0) {
            st->mode = 0u;
            st->red_safe = false;
            st->kelvin = 5000u;
        } else if (strcmp(p2, "cool") == 0) {
            st->mode = 0u;
            st->red_safe = false;
            st->kelvin = 6500u;
        } else if (strcmp(p2, "red") == 0) {
            st->mode = 0u;
            st->red_safe = true;
        } else if (strcmp(p2, "sos") == 0) {
            st->mode = 1u;
        } else if (strcmp(p2, "ambient") == 0) {
            st->mode = 2u;
        } else {
            st->mode = 0u;
            st->red_safe = false;
            st->kelvin = 3000u;
        }
    }
    lt_sync_power_hw(ctx, st);
    if (reply && cap > 0u) {
        snprintf(reply, cap, "mode=%u dim=%u", (unsigned)st->mode, (unsigned)st->dim_pct);
    }
    return true;
}

const mp_app_desc_t mp_app_light = {
    .id = MP_APP_LIGHT,
    .slug = "light",
    .name_zh = "补光灯",
    .name_en = "Light",
    .icon = MP_ICO_LIGHT,
    .page = 1,
    .slot = 5,
    .flags = MP_APP_FLAG_KEEP_AWAKE,
    .state_size = sizeof(light_state_t),
    .on_enter = lt_enter,
    .on_exit = lt_exit,
    .on_input = lt_input,
    .on_tick = lt_tick,
    .on_render = lt_render,
    .on_mcp_cmd = lt_mcp_cmd,
};
