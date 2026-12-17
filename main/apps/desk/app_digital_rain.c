// SPDX-License-Identifier: Apache-2.0
/**
 * Page 5 Slot 3: Digital Rain & Kinetic Poster Clock (数字雨 / 动态海报)
 *  - Style 0 (Default): Safety-Orange Digital Rain Clock
 *    with 22 pre-warmed cascading digital glyph columns, smooth 560ms FLAT <-> LENS
 *    optical magnification dome, MP_FONT_DISP_80 hero clock, animated 60s progress bar,
 *    cascading seconds read-line, date/weekday pill, and audio/IMU speed reactivity.
 *  - Style 1: Emerald phosphor digital rain variant (#22C55E / #86EFAC) with lens toggle.
 *  - Style 2: Bold industrial Swiss Kinetic typographic poster clock (3 audio/tilt scenes + Day/Night).
 */
#include "mp_apps_decl.h"
#include "mp_dsp.h"
#include "mp_font.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *kin_psram_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void kin_psram_free(void *ptr)
{
    if (ptr) heap_caps_free(ptr);
}
#else
static void *kin_psram_alloc(size_t bytes)
{
    return malloc(bytes);
}
static void kin_psram_free(void *ptr)
{
    free(ptr);
}
#endif

#define KIN_TWO_PI_F       6.28318531f
#define KIN_RAIN_COLS      22
#define KIN_RAIN_GLYPH_N   18u
#define KIN_MODE_MS        560.0f
#define KIN_SEC_ROLL_MS    760.0f
#define KIN_DOME_W         240
#define KIN_DOME_H         240
#define KIN_DOME_MIX_STEPS 16

typedef enum {
    KIN_STYLE_ORANGE_RAIN = 0,
    KIN_STYLE_EMERALD_RAIN,
    KIN_STYLE_SWISS_POSTER,
    KIN_STYLE_COUNT
} kin_style_t;

typedef struct {
    float flat_x;
    float longitude;
    float phase;
    float base_speed;
    uint8_t trail_len;
    uint8_t hue_var;
    uint8_t glyph_off;
    uint8_t font_tier; /* 0 = MP_FONT_SM (18px), 1 = MP_FONT_BODY (24px) */
} rain_col_t;

typedef struct {
    uint8_t style;       /* 0=Orange Rain, 1=Emerald Rain, 2=Swiss Kinetic */
    uint8_t swiss_sub;   /* 0..2 sub-scenes in Swiss Kinetic */
    bool lens_mode;      /* false=FLAT, true=LENS */
    bool light_mode;     /* Day/Night toggle in Swiss Kinetic */
    bool mic_reactive;   /* Audio + IMU reactive boost */
    float mode_mix;      /* 0.0f (FLAT) .. 1.0f (LENS) */
    float mode_from;
    float mode_to;
    float mode_t;        /* 0.0f .. 1.0f transition progress */
    float anim_time;     /* Continuous seconds for glyph cycling */
    float beat_phase;    /* 120 BPM kinetic phase */
    float wake_x, wake_y, wake_strength;
    float speed_boost;   /* Smoothed audio + IMU boost */
    float tilt_x;        /* Smoothed IMU horizontal parallax */
    float tilt_y;        /* Smoothed IMU vertical parallax */
    float sec_frac;      /* Intra-second progress [0..1) */
    float sec_roll_t;    /* 0..1 smooth seconds carousel roll */
    uint8_t last_sec;
    bool sec_synced;
    float tap_flash;     /* Brief optical ripple on toggle / clap */
    rain_col_t cols[KIN_RAIN_COLS];

    /* Half-res 240x240x2 = 115.2 KiB PSRAM LENS backdrop cache (freed in kin_exit) */
    uint16_t *dome_cache;
    uint8_t dome_cache_pal;
    uint8_t dome_cache_qmix;
    bool dome_cache_valid;
    bool dome_cache_failed;

    /* Use only the existing foreground arena. The masks are independent of
     * tint, opacity, clock position and tilt. A changed scale invalidates all. */
    float digit_scale;
    const mp_glyph_t *digit_keys[4];
    /* At 1.14x the largest current digit is 71x65. Larger fonts fall
     * back to direct rendering without allocating another buffer. */
    uint8_t digit_masks[4][72 * 65];
} kinetic_state_t;

_Static_assert(sizeof(kinetic_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "kinetic_state_t exceeds MP_APP_STATE_ARENA_BYTES");

typedef struct {
    uint32_t bg_rgb;
    uint32_t dome_center;
    uint32_t dome_mid;
    uint32_t dome_edge;
    uint32_t grid_rgb;
    uint32_t lens_rim;
    uint32_t lens_spec;
    uint32_t head_white;
    uint32_t head_glow;
    uint32_t trail_hi[3];
    uint32_t trail_mid[3];
    uint32_t trail_tail;
    uint32_t clock_fg;
    uint32_t clock_shadow;
    uint32_t colon_core;
    uint32_t colon_glow;
    uint32_t bar_track;
    uint32_t bar_lo;
    uint32_t bar_hi;
    uint32_t sec_cur;
    uint32_t sec_dim;
    uint32_t guide_rgb;
    uint32_t pill_bg;
    uint32_t pill_border;
    uint32_t text_main;
    uint32_t text_dim;
} rain_palette_t;

/* Hex & telemetry glyph core for cascading digital rain */
static const char k_rain_glyphs[KIN_RAIN_GLYPH_N + 1u] = "01AF7>/_38E9C52B4D";

static const rain_palette_t k_rain_pal[2] = {
    /* Style 0: Safety-Orange Digital Rain (default) */
    {
        .bg_rgb       = 0x050201u,
        .dome_center  = 0x260E04u,
        .dome_mid     = 0x130602u,
        .dome_edge    = 0x050201u,
        .grid_rgb     = 0xFF6B24u,
        .lens_rim     = 0xFF6E2Bu,
        .lens_spec    = 0xFFF4E8u,
        .head_white   = 0xFFFDF8u,
        .head_glow    = 0xFF5500u,
        .trail_hi     = {0xFF5500u, 0xFF6A1Au, 0xFF7B29u},
        .trail_mid    = {0xD94E08u, 0xC2410Cu, 0xB45309u},
        .trail_tail   = 0x431407u,
        .clock_fg     = 0xFFFBF7u,
        .clock_shadow = 0x5A1C04u,
        .colon_core   = 0xFF5500u,
        .colon_glow   = 0xFF8C42u,
        .bar_track    = 0x241008u,
        .bar_lo       = 0xB83A04u,
        .bar_hi       = 0xFF6B1Au,
        .sec_cur      = 0xFF6A1Au,
        .sec_dim      = 0xA85832u,
        .guide_rgb    = 0xFF6B24u,
        .pill_bg      = 0x150A05u,
        .pill_border  = 0xFF5500u,
        .text_main    = 0xF5ECE6u,
        .text_dim     = 0x9C7866u,
    },
    /* Style 1: Emerald Rain (#22C55E / #86EFAC + #B8FF4F accents) */
    {
        .bg_rgb       = 0x010403u,
        .dome_center  = 0x102B1Du,
        .dome_mid     = 0x07170Fu,
        .dome_edge    = 0x021008u,
        .grid_rgb     = 0x5FE8AEu,
        .lens_rim     = 0x70F1B5u,
        .lens_spec    = 0xE2FFEFu,
        .head_white   = 0xEEFFE0u,
        .head_glow    = 0x22C55Eu,
        .trail_hi     = {0x86EFACu, 0x4ADE80u, 0x77EFB6u},
        .trail_mid    = {0x22C55Eu, 0x16A34Au, 0x28B86Au},
        .trail_tail   = 0x072E19u,
        .clock_fg     = 0xEDF8F0u,
        .clock_shadow = 0x17613Au,
        .colon_core   = 0xB8FF4Fu,
        .colon_glow   = 0x22C55Eu,
        .bar_track    = 0x081E13u,
        .bar_lo       = 0x16A34Au,
        .bar_hi       = 0x86EFACu,
        .sec_cur      = 0xB8FF4Fu,
        .sec_dim      = 0x58D997u,
        .guide_rgb    = 0x64E8B7u,
        .pill_bg      = 0x06150Du,
        .pill_border  = 0x22C55Eu,
        .text_main    = 0xDCEAE0u,
        .text_dim     = 0x689C82u,
    },
};

static inline float kin_absf(float x)
{
    return (x < 0.0f) ? -x : x;
}

static inline float kin_lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float kin_wrap01(float v)
{
    int k = mp_ifloorf(v);
    float r = v - (float)k;
    if (r < 0.0f) r += 1.0f;
    if (r >= 1.0f) r -= 1.0f;
    return r;
}

static inline float kin_ease_inout_cubic(float t)
{
    t = mp_clampf(t, 0.0f, 1.0f);
    if (t < 0.5f) {
        return 4.0f * t * t * t;
    }
    float u = -2.0f * t + 2.0f;
    return 1.0f - (u * u * u) * 0.5f;
}

static inline float kin_ease_out_cubic(float t)
{
    t = mp_clampf(t, 0.0f, 1.0f);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

/* Mulberry32 deterministic PRNG matching apps/digital-rain-clock/src/index.js */
static float prng_next(uint32_t *seed)
{
    *seed += 0x6D2B79F5u;
    uint32_t m = *seed;
    m = (m ^ (m >> 15)) * (m | 1u);
    m ^= m + (m ^ (m >> 7)) * (m | 61u);
    uint32_t out = m ^ (m >> 14);
    return (float)(out >> 8) * (1.0f / 16777216.0f);
}

static void draw_glyph_centered(mp_canvas_t *fb, const mp_font_face_t *face, uint32_t cp,
                                int cx, int cy, uint16_t color, uint8_t alpha)
{
    if (!alpha) return;
    const mp_glyph_t *g = mp_font_find_glyph(face, cp);
    if (g) mp_font_blit_glyph(fb, face, g, cx - g->w / 2, cy - g->h / 2, 1.0f, color, alpha);
}

/* Lightweight hairline ellipse clipped inside the spherical lens radius */
static void draw_clipped_ellipse(mp_canvas_t *fb, float cx, float cy, float rx, float ry,
                                 float clip_r, uint16_t color, uint8_t alpha)
{
    if (alpha == 0u || rx <= 1.0f || ry <= 1.0f) return;
    const float scx = (float)fb->width * 0.5f;
    const float scy = (float)fb->height * 0.5f;
    float clip_r2 = clip_r * clip_r;
    const int steps = 180;
    const float d_ang = KIN_TWO_PI_F / (float)steps;
    int prev_x = -9999;
    int prev_y = -9999;
    for (int i = 0; i < steps; ++i) {
        float ang = (float)i * d_ang;
        float fx = cx + mp_cosf(ang) * rx;
        float fy = cy + mp_sinf(ang) * ry;
        float dx = fx - scx;
        float dy = fy - scy;
        if (dx * dx + dy * dy > clip_r2) continue;
        int ix = (int)(fx + 0.5f);
        int iy = (int)(fy + 0.5f);
        if (ix == prev_x && iy == prev_y) continue;
        prev_x = ix;
        prev_y = iy;
        mp_gfx_pixel(fb, ix, iy, color, alpha);
    }
}

static void init_rain_columns(kinetic_state_t *st)
{
    uint32_t seed = 0x4D415452u; /* "MATR" — same seed as HTML digital-rain-clock */
    const float x_start = 12.0f;
    const float x_step = (468.0f - 12.0f) / (float)(KIN_RAIN_COLS - 1);

    for (int i = 0; i < KIN_RAIN_COLS; ++i) {
        float u = (float)i / (float)(KIN_RAIN_COLS - 1);
        float r_phase = prng_next(&seed);
        float r_speed = prng_next(&seed);
        float r_len = prng_next(&seed);
        float r_glyph = prng_next(&seed);

        /* Golden-ratio stratified initial phase + PRNG jitter ensures rich frame-1 coverage */
        float strat = kin_wrap01((float)i * 0.6180339f + r_phase * 0.35f);

        st->cols[i].flat_x = x_start + (float)i * x_step;
        st->cols[i].longitude = kin_lerpf(-1.18f, 1.18f, u);
        st->cols[i].phase = strat;
        st->cols[i].base_speed = 0.088f + r_speed * 0.078f;
        st->cols[i].trail_len = (uint8_t)(10u + (uint8_t)(r_len * 3.9f)); /* 10..13 */
        st->cols[i].hue_var = (uint8_t)(i % 3);
        st->cols[i].glyph_off = (uint8_t)((uint32_t)(r_glyph * (float)KIN_RAIN_GLYPH_N) % KIN_RAIN_GLYPH_N);
        st->cols[i].font_tier = ((i % 3) == 0) ? 1u : 0u;
    }

    /* Pre-warm rain simulation so frame 1 is immediately rich, staggered, and alive */
    st->anim_time = 12.8f;
    const float prewarm_s = 3.6f;
    for (int i = 0; i < KIN_RAIN_COLS; ++i) {
        st->cols[i].phase = kin_wrap01(st->cols[i].phase + prewarm_s * st->cols[i].base_speed);
    }
}

static void start_lens_transition(kinetic_state_t *st, bool target_lens)
{
    st->lens_mode = target_lens;
    st->mode_from = st->mode_mix;
    st->mode_to = target_lens ? 1.0f : 0.0f;
    st->mode_t = 0.0f;
    st->tap_flash = 0.72f;
}

static void kin_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    kinetic_state_t *st = (kinetic_state_t *)state;
    memset(st, 0, offsetof(kinetic_state_t, digit_masks));

    st->style = (uint8_t)(tab % (uint8_t)KIN_STYLE_COUNT);
    st->swiss_sub = 0u;
    st->lens_mode = false;
    st->light_mode = false;
    st->mic_reactive = true;
    st->mode_mix = 0.0f;
    st->mode_from = 0.0f;
    st->mode_to = 0.0f;
    st->mode_t = 1.0f;
    st->beat_phase = 0.8f;
    st->speed_boost = 0.0f;
    st->sec_frac = 0.35f;
    st->sec_roll_t = 1.0f;

    if (ctx && ctx->sensors) {
        st->last_sec = ctx->sensors->second;
        st->sec_synced = true;
    }

    init_rain_columns(st);
}

static void kin_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    kinetic_state_t *st = (kinetic_state_t *)state;
    if (!st) return;
    kin_psram_free(st->dome_cache);
    st->dome_cache = NULL;
    st->dome_cache_valid = false;
    st->dome_cache_failed = false;
}

static void kin_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!state) return;
    kinetic_state_t *st = (kinetic_state_t *)state;
    if (dt_ms > 50u) dt_ms = 50u;
    float dt = mp_clampf((float)dt_ms * 0.001f, 0.005f, 0.050f);

    /* Track smooth sub-second progress & trigger 760ms cascading second roll */
    if (ctx && ctx->sensors) {
        uint8_t cur_s = ctx->sensors->second;
        if (!st->sec_synced) {
            st->last_sec = cur_s;
            st->sec_synced = true;
            st->sec_frac = 0.0f;
            st->sec_roll_t = 1.0f;
        } else if (cur_s != st->last_sec) {
            st->last_sec = cur_s;
            st->sec_frac = 0.0f;
            st->sec_roll_t = 0.0f;
        } else {
            st->sec_frac = mp_clampf(st->sec_frac + dt, 0.0f, 0.995f);
        }
    } else {
        st->sec_frac = kin_wrap01(st->sec_frac + dt);
    }

    if (st->sec_roll_t < 1.0f) {
        st->sec_roll_t = mp_clampf(st->sec_roll_t + (float)dt_ms / KIN_SEC_ROLL_MS, 0.0f, 1.0f);
    }

    /* Subtle audio + IMU reactive speed boost & gentle tilt parallax */
    float audio_e = 0.0f;
    if (st->mic_reactive && ctx && ctx->dsp) {
        float db_norm = mp_clampf((ctx->dsp->db_fast - 44.0f) / 38.0f, 0.0f, 1.0f);
        float flux = mp_clampf(ctx->dsp->onset_flux * 0.32f, 0.0f, 0.55f);
        audio_e = mp_clampf(db_norm * 0.72f + flux, 0.0f, 1.0f);
        if (ctx->dsp->clap_edge) {
            st->speed_boost = 1.35f;
            st->tap_flash = 0.60f;
            if (st->style == KIN_STYLE_SWISS_POSTER) {
                st->swiss_sub = (uint8_t)((st->swiss_sub + 1u) % 3u);
            }
        }
    }

    float imu_e = 0.0f;
    float target_tx = 0.0f;
    float target_ty = 0.0f;
    if (ctx && ctx->sensors && ctx->sensors->imu_valid) {
        const mp_sensors_t *s = ctx->sensors;
        target_tx = mp_clampf(s->roll_deg * 0.42f, -15.0f, 15.0f);
        target_ty = mp_clampf(s->pitch_deg * 0.32f, -10.0f, 10.0f);
        float tilt_mag = mp_clampf((kin_absf(s->pitch_deg) + kin_absf(s->roll_deg) - 10.0f) / 55.0f, 0.0f, 0.70f);
        float gyro_mag = mp_clampf((kin_absf(s->gx_dps) + kin_absf(s->gy_dps)) / 240.0f, 0.0f, 0.65f);
        imu_e = mp_clampf(tilt_mag * 0.55f + gyro_mag * 0.65f, 0.0f, 0.90f);
    }

    float tilt_k = mp_clampf(dt * 6.0f, 0.0f, 1.0f);
    st->tilt_x += (target_tx - st->tilt_x) * tilt_k;
    st->tilt_y += (target_ty - st->tilt_y) * tilt_k;

    float target_boost = mp_clampf(audio_e * 1.15f + imu_e * 0.75f, 0.0f, 1.45f);
    float boost_rate = (target_boost > st->speed_boost) ? 9.0f : 3.2f;
    st->speed_boost += (target_boost - st->speed_boost) * mp_clampf(dt * boost_rate, 0.0f, 1.0f);

    st->wake_strength *= 1.0f - dt * 3.6f;
    /* Advance digital rain streams */
    float speed_mult = 1.0f + st->speed_boost * 1.35f;
    st->anim_time += dt * (1.0f + st->speed_boost * 0.45f);
    if (st->anim_time > 36000.0f) st->anim_time -= 36000.0f;

    for (int i = 0; i < KIN_RAIN_COLS; ++i) {
        st->cols[i].phase += dt * st->cols[i].base_speed * speed_mult;
        if (st->cols[i].phase >= 1.0f) {
            st->cols[i].phase -= 1.0f;
            st->cols[i].glyph_off = (uint8_t)((st->cols[i].glyph_off + 3u) % KIN_RAIN_GLYPH_N);
        }
    }

    /* Smooth FLAT <-> LENS 560ms transition */
    if (st->mode_t < 1.0f) {
        st->mode_t = mp_clampf(st->mode_t + (float)dt_ms / KIN_MODE_MS, 0.0f, 1.0f);
        st->mode_mix = kin_lerpf(st->mode_from, st->mode_to, kin_ease_inout_cubic(st->mode_t));
    }

    /* 120 BPM kinetic beat phase for Style 2 */
    st->beat_phase += dt * (2.0f + st->speed_boost * 0.75f) * KIN_TWO_PI_F;
    if (st->beat_phase > 628.31853f) st->beat_phase -= 628.31853f;

    /* Decay tap / clap flash */
    if (st->tap_flash > 0.0f) {
        st->tap_flash = mp_clampf(st->tap_flash - dt * 2.6f, 0.0f, 1.0f);
    }
}

static void kin_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    kinetic_state_t *st = (kinetic_state_t *)state;

    if ((ev->type == MP_INP_DOWN || ev->type == MP_INP_MOVE) &&
        ev->y >= 60 && st->style != KIN_STYLE_SWISS_POSTER) {
        st->wake_x = (float)ev->x;
        st->wake_y = (float)ev->y;
        st->wake_strength = 1.0f;
        return;
    }
    if (ev->type == MP_INP_IMU_SHAKE) {
        st->speed_boost = 1.45f;
        st->tap_flash = 0.85f;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        return;
    }

    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        st->style = (uint8_t)((st->style + 1u) % (uint8_t)KIN_STYLE_COUNT);
        st->tap_flash = 0.55f;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_INTERACT_LEFT) {
        st->style = (uint8_t)((st->style + (uint8_t)KIN_STYLE_COUNT - 1u) % (uint8_t)KIN_STYLE_COUNT);
        st->tap_flash = 0.55f;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->style == KIN_STYLE_SWISS_POSTER) {
            st->swiss_sub = (uint8_t)((st->swiss_sub + 1u) % 3u);
            st->tap_flash = 0.55f;
        } else {
            start_lens_transition(st, !st->lens_mode);
        }
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }

    if (ev->type == MP_INP_LONG_PRESS) {
        st->mic_reactive = !st->mic_reactive;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) {
            bool en = ctx->lang_en;
            ctx->toast(ctx, st->mic_reactive
                                ? (en ? "Audio & IMU Boost ON" : "声控与姿态联动 · 开")
                                : (en ? "Audio Boost OFF" : "声控联动 · 关"));
        }
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Top-left R60-safe circular back button (36, 36, r=20) with generous touch halo */
    int dx_b = ev->x - 36;
    int dy_b = ev->y - 36;
    if (mp_ui_hit_back(ev->x, ev->y) || (dx_b * dx_b + dy_b * dy_b <= 34 * 34)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Top-right R60-safe style/lens badge pill (x=320..448, y=18..54) -> cycle style */
    if (mp_ui_hit_header_right(ev->x, ev->y) || mp_ui_hit_rect(ev->x, ev->y, 316, 12, 138, 48)) {
        st->style = (uint8_t)((st->style + 1u) % (uint8_t)KIN_STYLE_COUNT);
        st->tap_flash = 0.55f;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }

    /* Main canvas tap */
    if (st->style == KIN_STYLE_SWISS_POSTER) {
        if (ev->y >= 364 && ev->y <= 412 && ev->x >= 108 && ev->x <= 372) {
            st->light_mode = !st->light_mode;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            st->swiss_sub = (uint8_t)((st->swiss_sub + 1u) % 3u);
            st->tap_flash = 0.55f;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    } else {
        /* Tap screen toggles smooth FLAT <-> LENS optical magnification */
        start_lens_transition(st, !st->lens_mode);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

/* Format date + weekday cleanly (using only pre-baked CJK/ASCII glyphs) */
static void format_date_pill(const mp_sensors_t *s, bool en, char *out, size_t cap)
{
    static const char *const k_wd_en[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char *const k_mo_en[12] = {
        "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
        "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
    };
    static const char *const k_wd_zh[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};

    uint8_t mo = (s && s->month >= 1u && s->month <= 12u) ? s->month : 10u;
    uint8_t dy = (s && s->day >= 1u && s->day <= 31u) ? s->day : 18u;
    uint8_t wd = (s) ? (uint8_t)(s->weekday % 7u) : 0u;

    if (en) {
        snprintf(out, cap, "%s · %02u %s", k_wd_en[wd], (unsigned)dy, k_mo_en[mo - 1u]);
    } else {
        snprintf(out, cap, "%u月%u日 · %s", (unsigned)mo, (unsigned)dy, k_wd_zh[wd]);
    }
}

/* Render optical glass dome circles + meridian wireframes at given resolution scale */
static void draw_lens_dome_primitives(mp_canvas_t *fb, const rain_palette_t *pal,
                                      float mix, float scale)
{
    if (mix <= 0.005f) return;

    /* Concentric layered radial dome glow matching HTML drawSphere() */
    static const float k_rad[5] = {222.0f, 198.0f, 166.0f, 128.0f, 84.0f};
    static const uint8_t k_t[5] = {0u, 70u, 140u, 205u, 255u};
    for (int i = 0; i < 5; ++i) {
        uint16_t c = (i < 2)
                         ? mp_lerp_rgb(pal->dome_edge, pal->dome_mid, (uint8_t)(i * 180))
                         : mp_lerp_rgb(pal->dome_mid, pal->dome_center, k_t[i]);
        float cx = kin_lerpf(240.0f, 212.0f, (float)i * 0.22f) * scale;
        float cy = kin_lerpf(240.0f, 188.0f, (float)i * 0.22f) * scale;
        uint8_t a = (uint8_t)mp_clampi((int)((220.0f - (float)i * 22.0f) * mix), 0, 240);
        mp_gfx_fill_circle(fb, cx, cy, k_rad[i] * scale, c, a);
    }

    /* Subtle latitude & longitude glass sphere wireframes (from HTML index.js) */
    uint16_t grid_c = mp_rgb565(pal->grid_rgb);
    uint8_t lat_a = (uint8_t)mp_clampi((int)(42.0f * mix), 0, 255);
    const float clip_r = 219.0f * scale;
    const float c240 = 240.0f * scale;
    draw_clipped_ellipse(fb, c240, 158.0f * scale, 194.0f * scale, 46.0f * scale, clip_r, grid_c, lat_a);
    draw_clipped_ellipse(fb, c240, c240,           215.0f * scale, 34.0f * scale, clip_r, grid_c, lat_a);
    draw_clipped_ellipse(fb, c240, 322.0f * scale, 194.0f * scale, 46.0f * scale, clip_r, grid_c, lat_a);

    static const float k_lon_rx[3] = {54.0f, 112.0f, 174.0f};
    static const float k_lon_a[3]  = {48.0f, 34.0f, 20.0f};
    for (int i = 0; i < 3; ++i) {
        uint8_t la = (uint8_t)mp_clampi((int)(k_lon_a[i] * mix), 0, 255);
        draw_clipped_ellipse(fb, c240, c240, k_lon_rx[i] * scale, 218.0f * scale, clip_r, grid_c, la);
    }
}

/* Fast write-only 2x blit of 240x240 PSRAM dome cache straight to 480x480 fb->pixels */
static void kin_blit_dome_2x(mp_canvas_t *fb, const uint16_t *src)
{
    const int cx0 = fb->clip.x0;
    const int cy0 = fb->clip.y0;
    const int cx1 = fb->clip.x1;
    const int cy1 = fb->clip.y1;
    if (cx0 >= cx1 || cy0 >= cy1) return;

    /* Each packed store covers two RGB565 pixels. The usual full canvas
     * also shares a single source read between both destination rows. */
    if (cx0 == 0 && cy0 == 0 && cx1 == KIN_DOME_W * 2 && cy1 == KIN_DOME_H * 2 && fb->width == cx1 &&
        !((uintptr_t)fb->pixels & 3u)) {
        typedef uint32_t __attribute__((may_alias)) pixel_pair_t;
        pixel_pair_t *out = (pixel_pair_t *)fb->pixels;
        for (int y = 0; y < KIN_DOME_H; ++y, out += KIN_DOME_W * 2) {
            for (int x = 0; x < KIN_DOME_W; ++x) {
                uint32_t c = *src++;
                out[x] = out[x + KIN_DOME_W] = c | (c << 16);
            }
        }
    } else {
        for (int y = cy0; y < cy1; ++y) {
            const uint16_t *row = src + (y >> 1) * KIN_DOME_W;
            uint16_t *out = fb->pixels + y * fb->width;
            for (int x = cx0; x < cx1; ++x) out[x] = row[x >> 1];
        }
    }
    mp_canvas_mark_dirty(fb, cx0, cy0, cx1 - cx0, cy1 - cy0);
}

/* Draw background + cached optical glass dome backing (PSRAM 240x240x2 -> 2x blit) */
static void draw_lens_dome_back(mp_canvas_t *fb, kinetic_state_t *st,
                                const rain_palette_t *pal, uint8_t pal_idx)
{
    const uint16_t bg_c = mp_rgb565(pal->bg_rgb);
    if (st->mode_mix <= 0.005f) {
        mp_canvas_clear(fb, bg_c);
        return;
    }

    uint8_t q_mix = (uint8_t)mp_clampi((int)(st->mode_mix * (float)KIN_DOME_MIX_STEPS + 0.5f),
                                       1, KIN_DOME_MIX_STEPS);

    if (!st->dome_cache && !st->dome_cache_failed &&
        fb->width == KIN_DOME_W * 2 && fb->height == KIN_DOME_H * 2) {
        st->dome_cache = (uint16_t *)kin_psram_alloc(
            (size_t)KIN_DOME_W * (size_t)KIN_DOME_H * sizeof(uint16_t));
        if (!st->dome_cache) {
            st->dome_cache_failed = true;
        }
    }

    if (st->dome_cache && fb->width == KIN_DOME_W * 2 && fb->height == KIN_DOME_H * 2) {
        if (!st->dome_cache_valid || st->dome_cache_pal != pal_idx || st->dome_cache_qmix != q_mix) {
            mp_canvas_t dome_fb;
            mp_canvas_init(&dome_fb, st->dome_cache, KIN_DOME_W, KIN_DOME_H);
            mp_canvas_clear(&dome_fb, bg_c);
            draw_lens_dome_primitives(&dome_fb, pal,
                                      (float)q_mix * (1.0f / (float)KIN_DOME_MIX_STEPS), 0.5f);
            st->dome_cache_pal = pal_idx;
            st->dome_cache_qmix = q_mix;
            st->dome_cache_valid = true;
        }
        kin_blit_dome_2x(fb, st->dome_cache);
        return;
    }

    /* Safe fallback when PSRAM allocation fails */
    mp_canvas_clear(fb, bg_c);
    draw_lens_dome_primitives(fb, pal, st->mode_mix, 1.0f);
}

/* Draw glass-lens outer rim, specular highlight arc & lower caustic glint */
static void draw_lens_specular_front(mp_canvas_t *fb, const rain_palette_t *pal, float mix, float tap_flash)
{
    if (mix > 0.005f) {
        uint16_t rim_c = mp_rgb565(pal->lens_rim);
        uint16_t spec_c = mp_rgb565(pal->lens_spec);
        uint16_t hi_c = mp_rgb565(pal->trail_hi[0]);

        /* Subtle outer optical rim + chromatic inner bevel */
        mp_gfx_stroke_circle(fb, 240.0f, 240.0f, 222.0f, 1.8f, rim_c,
                             (uint8_t)mp_clampi((int)(180.0f * mix), 0, 255));
        mp_gfx_stroke_circle(fb, 240.0f, 240.0f, 218.5f, 1.0f, hi_c,
                             (uint8_t)mp_clampi((int)(64.0f * mix), 0, 255));

        /* Upper-left glass lens specular highlight arc (matches HTML arc -2.72..-1.5) */
        mp_gfx_arc(fb, 240.0f, 240.0f, 212.0f, 6.5f, 296.0f, 60.0f, spec_c,
                   (uint8_t)mp_clampi((int)(38.0f * mix), 0, 255));
        mp_gfx_arc(fb, 240.0f, 240.0f, 213.0f, 2.6f, 292.0f, 68.0f, spec_c,
                   (uint8_t)mp_clampi((int)(168.0f * mix), 0, 255));

        /* Lower-right subtle caustic rim reflection */
        mp_gfx_arc(fb, 240.0f, 240.0f, 214.0f, 2.0f, 118.0f, 46.0f, rim_c,
                   (uint8_t)mp_clampi((int)(90.0f * mix), 0, 255));
    }

    /* Subtle expanding optical ripple on tap/clap */
    if (tap_flash > 0.02f) {
        float r = 108.0f + (1.0f - tap_flash) * 116.0f;
        uint8_t ra = (uint8_t)mp_clampi((int)(tap_flash * 95.0f), 0, 255);
        mp_gfx_stroke_circle(fb, 240.0f, 240.0f, r, 1.8f, mp_rgb565(pal->lens_rim), ra);
    }
}

/* Full-screen 22-column cascading digital rain (morphs FLAT <-> LENS) */
static void draw_digital_rain(mp_canvas_t *fb, const kinetic_state_t *st, const rain_palette_t *pal)
{
    const mp_font_face_t *face_sm = mp_font_get(MP_FONT_SM);
    const mp_font_face_t *face_md = mp_font_get(MP_FONT_BODY);
    const float mix = st->mode_mix;
    const float sphere_r = 206.0f;
    const uint32_t anim_step = (uint32_t)(st->anim_time * 2.1f);
    const uint16_t head_c = mp_rgb565(pal->head_white);
    const uint16_t glow_c = mp_rgb565(pal->head_glow);

    for (int i = 0; i < KIN_RAIN_COLS; ++i) {
        const rain_col_t *col = &st->cols[i];
        int tlen = (int)col->trail_len;
        float fx = col->flat_x + st->tilt_x * (col->font_tier ? 0.60f : 0.32f);
        float sin_lon = mix ? mp_sinf(col->longitude) : 0.0f;
        float cos_lon = mix ? mp_cosf(col->longitude) : 0.0f;
        uint32_t col_hi = pal->trail_hi[col->hue_var];
        uint32_t col_mid = pal->trail_mid[col->hue_var];

        for (int trail = tlen - 1; trail >= 0; --trail) {
            float p = kin_wrap01(col->phase - (float)trail * 0.056f);

            /* Flat rain has no projection. Keep the interpolation in the
             * lens path even at 1.0 to preserve subpixel rounding. */
            float x = fx, y = -24.0f + p * 528.0f, depth = 0.0f;
            if (mix != 0.0f) {
                float lat = -1.18f + p * 2.36f;
                float cos_lat = mp_cosf(lat);
                float lx = 240.0f + sphere_r * sin_lon * cos_lat + st->tilt_x * 0.35f;
                float ly = 240.0f + sphere_r * mp_sinf(lat) + st->tilt_y * 0.35f;
                depth = mp_clampf(cos_lon * cos_lat, 0.0f, 1.0f);
                x = kin_lerpf(x, lx, mix);
                y = kin_lerpf(y, ly, mix);
            }
            /* Displace glyphs around the fingertip and let the stream settle back. */
            if (st->wake_strength > 0.01f) {
                float dx = x - st->wake_x, dy = y - st->wake_y;
                float k = 1.0f - (dx * dx + dy * dy) / (108.0f * 108.0f);
                if (k > 0.0f) {
                    k *= k * st->wake_strength;
                    x += dx * k * 1.65f;
                    y += dy * k * 1.15f;
                }
            }
            if (x < 6.0f || x > 474.0f || y < 6.0f || y > 474.0f) continue;
            /* Keep falling glyphs strictly inside R60 rounded cover-glass mask */
            float cx_c = (x < 60.0f) ? (60.0f - x) : ((x > 420.0f) ? (x - 420.0f) : 0.0f);
            float cy_c = (y < 60.0f) ? (60.0f - y) : ((y > 420.0f) ? (y - 420.0f) : 0.0f);
            if (cx_c > 0.0f && cy_c > 0.0f && (cx_c * cx_c + cy_c * cy_c) > 48.0f * 48.0f) continue;

            bool is_head = (trail == 0);
            float frac = (tlen > 1) ? ((float)trail / (float)(tlen - 1)) : 0.0f;

            float flat_a = is_head ? 0.98f : (0.86f * (1.0f - frac) * (1.0f - frac * 0.30f) + 0.09f);
            float lens_a = is_head ? (0.72f + 0.28f * depth)
                                   : ((0.18f + 0.62f * depth) * (1.0f - frac * 0.88f));

            /* Subtle center curtain attenuation right behind HH:MM for razor clock legibility */
            float dx_c = kin_absf(x - 240.0f);
            float dy_c = kin_absf(y - 200.0f);
            float curtain = 1.0f;
            if (dx_c < 166.0f && dy_c < 58.0f) {
                curtain = kin_lerpf(0.56f, 0.28f, mix);
            } else if (dx_c < 196.0f && dy_c < 80.0f) {
                curtain = kin_lerpf(0.78f, 0.56f, mix);
            }

            float alpha_f = kin_lerpf(flat_a, lens_a, mix) * curtain;
            uint8_t alpha = (uint8_t)mp_clampi((int)(alpha_f * 255.0f), 0, 255);
            if (alpha < 12u) continue;

            uint32_t g_idx = ((uint32_t)col->glyph_off + (uint32_t)trail +
                              (is_head ? (anim_step * 2u) : anim_step)) % KIN_RAIN_GLYPH_N;
            uint32_t cp = (uint32_t)(uint8_t)k_rain_glyphs[g_idx];

            /* Select font size tier for layered parallax & lens magnification */
            const mp_font_face_t *face = (col->font_tier || (mix > 0.45f && depth > 0.68f))
                                             ? face_md
                                             : face_sm;

            int ix = (int)(x + 0.5f);
            int iy = (int)(y + 0.5f);

            if (is_head) {
                /* Soft glowing aura behind pure-white leading rain glyph */
                uint8_t ga = (uint8_t)mp_clampi((int)(alpha_f * (56.0f + st->speed_boost * 24.0f)), 0, 115);
                if (ga > 8u) {
                    mp_gfx_fill_circle(fb, x, y, col->font_tier ? 11.5f : 9.5f, glow_c, ga);
                }
                draw_glyph_centered(fb, face, cp, ix, iy, head_c, alpha);
            } else {
                uint16_t gc;
                if (trail <= 2) {
                    uint8_t t = (uint8_t)((trail - 1) * 110);
                    gc = mp_lerp_rgb(col_hi, col_mid, t);
                } else {
                    float tail_t = mp_clampf(((float)trail - 2.0f) / (float)(tlen - 2), 0.0f, 1.0f);
                    gc = mp_lerp_rgb(col_mid, pal->trail_tail, (uint8_t)(tail_t * 255.0f));
                }
                draw_glyph_centered(fb, face, cp, ix, iy, gc, alpha);
            }
        }
    }
}

/* Giant ultra-crisp HH:MM clock with FLAT <-> LENS optical magnification */
static void draw_rain_clock_hero(mp_canvas_t *fb, kinetic_state_t *st,
                                 const mp_sensors_t *s, const rain_palette_t *pal)
{
    const float mix = st->mode_mix;
    const mp_font_face_t *face80 = mp_font_get(MP_FONT_DISP_80);

    /* Center contrast silence veil (boosted in LENS mode for high optical contrast) */
    uint16_t mask_c = mp_rgb565(pal->bg_rgb);
    uint8_t m_outer = (uint8_t)mp_clampi((int)kin_lerpf(115.0f, 168.0f, mix), 0, 235);
    uint8_t m_inner = (uint8_t)mp_clampi((int)kin_lerpf(155.0f, 215.0f, mix), 0, 245);
    mp_gfx_fill_round_rect_a(fb, 46, 134, 388, 128, 64, mask_c, m_outer);
    mp_gfx_fill_round_rect_a(fb, 76, 150, 328, 96, 48, mask_c, m_inner);

    /* Subtle FLAT architectural guide hairlines (inspired by HTML drawFlatGuides) */
    if (mix < 0.98f) {
        uint16_t gcol = mp_rgb565(pal->guide_rgb);
        uint8_t ga = (uint8_t)mp_clampi((int)((1.0f - mix) * 90.0f), 0, 255);
        mp_gfx_hline(fb, 74, 138, 42, gcol, ga);
        mp_gfx_hline(fb, 364, 138, 42, gcol, ga);
        mp_gfx_hline(fb, 74, 258, 42, gcol, ga);
        mp_gfx_hline(fb, 364, 258, 42, gcol, ga);
    }

    uint8_t hh = s ? (uint8_t)(s->hour % 24u) : 10u;
    uint8_t mm = s ? (uint8_t)(s->minute % 60u) : 9u;
    uint32_t d[4] = {
        (uint32_t)('0' + (hh / 10u)),
        (uint32_t)('0' + (hh % 10u)),
        (uint32_t)('0' + (mm / 10u)),
        (uint32_t)('0' + (mm % 10u)),
    };

    /* Optical magnification: center clock expands cleanly in LENS mode (1.00x -> 1.14x) */
    float scale = 1.0f + 0.14f * mix;
    float base_y = 198.0f + st->tilt_y * 0.18f;
    float cx_off[4] = {-114.0f, -48.0f, 48.0f, 114.0f};
    float cy_bow[4] = {4.0f, -2.0f, -2.0f, 4.0f};

    uint16_t fg_c = mp_rgb565(pal->clock_fg);
    uint16_t sh_c = mp_rgb565(pal->clock_shadow);
    uint8_t sh_a = (uint8_t)mp_clampi((int)(145.0f * mix), 0, 220);

    /* The shadow has the same coverage as the foreground. During the morph
     * compute it once per digit, then keep it for subsequent steady frames. */
    float zoom = kin_absf(scale - 1.0f) < 0.008f ? 1.0f : scale;
    if (zoom != st->digit_scale) {
        st->digit_scale = zoom;
        memset(st->digit_keys, 0, sizeof(st->digit_keys));
    }
    for (int i = 0; i < 4; ++i) {
        const mp_glyph_t *g = mp_font_find_glyph(face80, d[i]);
        if (!g) continue;
        float dx = 240.0f + cx_off[i] * scale + st->tilt_x * 0.22f;
        float dy = base_y + cy_bow[i] * mix;
        int w = (int)(g->w * zoom + 0.5f), h = (int)(g->h * zoom + 0.5f);
        int x = (int)(dx - w * 0.5f + 0.5f);
        if (zoom != 1.0f && st->digit_keys[i] != g) {
            st->digit_keys[i] = mp_font_scale_mask(face80, g, zoom, st->digit_masks[i],
                                                   sizeof(st->digit_masks[i])) ? g : NULL;
        }
        for (int shadow = sh_a > 6u; shadow >= 0; --shadow) {
            float cy = shadow ? dy + 4.5f * mix : dy;
            int y = (int)(cy - h * 0.5f + 0.5f);
            uint16_t ink = shadow ? sh_c : fg_c;
            uint8_t alpha = shadow ? sh_a : 255u;
            if (st->digit_keys[i]) {
                mp_gfx_blit_alpha8_scaled(fb, x, y, w, h, st->digit_masks[i], w, w, h, ink, alpha);
            } else {
                mp_font_blit_glyph(fb, face80, g, x, y, zoom, ink, alpha);
            }
        }
    }

    /* Glowing twin colon dots (square-rounded in FLAT, spherical in LENS, smooth pulse) */
    float pulse = 0.62f + 0.38f * mp_cosf(st->sec_frac * KIN_TWO_PI_F);
    float col_x = 240.0f + st->tilt_x * 0.22f;
    float col_top = base_y - (18.0f + 2.5f * mix);
    float col_bot = base_y + (18.0f + 2.5f * mix);
    uint16_t cc = mp_rgb565(pal->colon_core);
    uint16_t cg = mp_rgb565(pal->colon_glow);
    uint8_t glow_a = (uint8_t)mp_clampi((int)(pulse * (78.0f + 35.0f * mix)), 0, 140);
    uint8_t core_a = (uint8_t)mp_clampi((int)((0.78f + 0.22f * pulse) * 255.0f), 0, 255);

    for (int k = 0; k < 2; ++k) {
        float cy = (k == 0) ? col_top : col_bot;
        mp_gfx_fill_circle(fb, col_x, cy, 10.5f + 2.0f * mix, cg, glow_a);
        if (mix > 0.5f) {
            mp_gfx_fill_circle(fb, col_x, cy, 5.2f + 0.8f * mix, cc, core_a);
        } else {
            int sz = 10;
            mp_gfx_fill_round_rect_a(fb, (int)(col_x - 5.0f), (int)(cy - 5.0f), sz, sz, 2, cc, core_a);
        }
    }
}

/* Animated 60s progress bar + HTML-inspired cascading seconds read-line */
static void draw_seconds_module(mp_canvas_t *fb, const kinetic_state_t *st,
                                const mp_sensors_t *s, const rain_palette_t *pal)
{
    uint8_t sec = s ? (uint8_t)(s->second % 60u) : 36u;
    float prog = mp_clampf(((float)sec + st->sec_frac) / 60.0f, 0.0f, 1.0f);

    /* 1. Animated 60-second progress bar (y = 278, x = 104..376, w = 272) */
    const int bx = 104;
    const int by = 278;
    const int bw = 272;
    const int bh = 6;
    mp_gfx_fill_round_rect_a(fb, bx, by, bw, bh, 3, mp_rgb565(pal->bar_track), 220u);

    /* Subtle 12-division 5-second ticks underneath bar */
    uint16_t tick_c = mp_rgb565(pal->guide_rgb);
    for (int i = 0; i <= 12; ++i) {
        int tx = bx + (i * bw) / 12;
        int th = (i % 3 == 0) ? 5 : 3;
        mp_gfx_vline(fb, tx, by + bh + 3, th, tick_c, (i % 3 == 0) ? 95u : 45u);
    }

    int fill_w = mp_clampi((int)(prog * (float)bw + 0.5f), 4, bw);
    uint16_t fill_c = mp_lerp_rgb(pal->bar_lo, pal->bar_hi, (uint8_t)(prog * 255.0f));
    mp_gfx_fill_round_rect(fb, bx, by, fill_w, bh, 3, fill_c);

    /* Bright glowing leading spark at progress tip */
    float tip_x = (float)(bx + fill_w);
    float tip_y = (float)by + 3.0f;
    mp_gfx_fill_circle(fb, tip_x, tip_y, 7.0f, mp_rgb565(pal->head_glow), 95u);
    mp_gfx_fill_circle(fb, tip_x, tip_y, 3.0f, mp_rgb565(pal->head_white), 255u);

    /* 2. Cascading Seconds Read-Line (y = 304..338, HTML drawSecondReadLine + rolling tape) */
    uint8_t prev_s = (uint8_t)((sec + 59u) % 60u);
    uint8_t next_s = (uint8_t)((sec + 1u) % 60u);
    char b_prev[8], b_cur[8], b_next[8];
    snprintf(b_prev, sizeof(b_prev), "%02u", (unsigned)prev_s);
    snprintf(b_cur, sizeof(b_cur), "%02u", (unsigned)sec);
    snprintf(b_next, sizeof(b_next), "%02u", (unsigned)next_s);

    float roll_e = kin_ease_out_cubic(st->sec_roll_t);
    int roll_dy = (int)((1.0f - roll_e) * 8.0f + 0.5f);

    /* Flanking read-line hairlines (cleanly clear of capsule & flanking digits) */
    int line_w = (int)kin_lerpf(28.0f, 34.0f, st->mode_mix);
    uint16_t rl_c = mp_rgb565(pal->guide_rgb);
    uint8_t rl_a = (uint8_t)mp_clampi((int)kin_lerpf(145.0f, 195.0f, st->mode_mix), 0, 255);
    mp_gfx_hline(fb, 202 - line_w, 321, line_w, rl_c, rl_a);
    mp_gfx_hline(fb, 278, 321, line_w, rl_c, rl_a);

    /* Solid dark backing capsule for active second so rain never pierces digit */
    mp_gfx_fill_round_rect_a(fb, 208, 303, 64, 36, 18, mp_rgb565(0x090A0Cu), 246u);
    mp_gfx_stroke_round_rect(fb, 208, 303, 64, 36, 18, 1, mp_rgb565(pal->pill_border),
                             (uint8_t)(110u + (uint8_t)(st->mode_mix * 60.0f)));

    /* Previous & next seconds softly flanking with subtle vertical roll */
    mp_font_draw_aligned(fb, MP_FONT_SM, 112, 311 - roll_dy, 44, MP_ALIGN_CENTER,
                         b_prev, mp_rgb565(pal->sec_dim), 120u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 324, 311 - roll_dy, 44, MP_ALIGN_CENTER,
                         b_next, mp_rgb565(pal->sec_dim), 120u);

    /* Active live second in crisp MP_TYPE_LABEL */
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 210, 308 - (roll_dy >> 1), 60, MP_ALIGN_CENTER,
                         b_cur, mp_rgb565(pal->sec_cur), 255u);
}

/* Date / Weekday frosted pill + live audio/IMU micro-pulse bars */
static void draw_date_weekday_pill(mp_canvas_t *fb, const kinetic_state_t *st,
                                   const mp_sensors_t *s, bool en,
                                   uint32_t pill_bg, uint32_t pill_border,
                                   uint32_t text_rgb, uint32_t accent_rgb, uint8_t bg_alpha)
{
    char date_buf[40];
    format_date_pill(s, en, date_buf, sizeof(date_buf));

    const int pw = 256;
    const int ph = 38;
    const int px = (MP_LCD_W - pw) / 2;
    const int py = 368;

    mp_gfx_fill_round_rect_a(fb, px, py, pw, ph, 19, mp_rgb565(pill_bg), bg_alpha);
    mp_gfx_stroke_round_rect(fb, px, py, pw, ph, 19, 1, mp_rgb565(pill_border), 115u);

    /* Left subtle accent square (Mosaico industrial mark) */
    mp_gfx_fill_round_rect(fb, px + 16, py + 15, 8, 8, 2, mp_rgb565(accent_rgb));

    /* Centered date & weekday string */
    mp_font_draw_aligned(fb, MP_FONT_SM, px + 26, py + 9, pw - 64, MP_ALIGN_CENTER,
                         date_buf, mp_rgb565(text_rgb), 245u);

    /* Right 3 micro equalizer bars reacting subtly to audio/IMU speed_boost */
    uint16_t eq_c = mp_rgb565(accent_rgb);
    float base_e = 0.25f + mp_clampf(st->speed_boost * 0.65f, 0.0f, 0.75f);
    for (int b = 0; b < 3; ++b) {
        float w = 0.5f + 0.5f * mp_sinf(st->anim_time * 5.2f + (float)b * 1.9f);
        int bh = 4 + (int)(base_e * (4.0f + w * 10.0f));
        if (bh > 16) bh = 16;
        int bx = px + pw - 28 + b * 6;
        int by = py + 19 - bh / 2;
        mp_gfx_fill_round_rect(fb, bx, by, 3, bh, 1, eq_c);
    }
}

/* R60-safe clean overlay controls: top-left < back circle (36,36,r=20) & top-right badge (340..448, 18..54) */
static void draw_overlay_chrome(mp_canvas_t *fb, const kinetic_state_t *st, bool en,
                                uint32_t pill_bg, uint32_t border_rgb,
                                uint32_t text_rgb, uint32_t dot_rgb)
{
    uint16_t bg_c = mp_rgb565(pill_bg);
    uint16_t bd_c = mp_rgb565(border_rgb);
    uint16_t tx_c = mp_rgb565(text_rgb);
    uint16_t dt_c = mp_rgb565(dot_rgb);

    /* Top-left opaque-frosted circular back button (36, 36, r=20) cleanly masks rain underneath */
    mp_gfx_fill_circle(fb, 36.0f, 36.0f, 20.0f, mp_rgb565(0x0A0B0Du), 244u);
    mp_gfx_stroke_circle(fb, 36.0f, 36.0f, 20.0f, 1.4f, bd_c, 165u);
    mp_icon_chevron_left(fb, 35, 36, 18, tx_c);

    /* Top-right style/lens badge pill widened leftward inside R60 safe bounds (x=320..448, y=18..54) */
    const int px = 320;
    const int py = 18;
    const int pw = 128;
    const int ph = 36;
    mp_gfx_fill_round_rect_a(fb, px, py, pw, ph, 18, mp_rgb565(0x0A0B0Du), 244u);
    mp_gfx_stroke_round_rect(fb, px, py, pw, ph, 18, 1, bd_c, 165u);

    /* Glowing style accent indicator dot */
    mp_gfx_fill_circle(fb, (float)(px + 14), (float)(py + 18), 3.6f, dt_c, 255u);

    const char *badge = "";
    if (st->style == KIN_STYLE_ORANGE_RAIN) {
        badge = en ? (st->lens_mode ? "01 LENS" : "01 FLAT")
                   : (st->lens_mode ? "数字雨·镜" : "数字雨·平");
    } else if (st->style == KIN_STYLE_EMERALD_RAIN) {
        badge = en ? (st->lens_mode ? "02 LENS" : "02 FLAT")
                   : (st->lens_mode ? "翠绿·镜" : "翠绿·平");
    } else {
        badge = en ? (st->light_mode ? "SWISS·D" : "SWISS·N")
                   : (st->light_mode ? "海报·日" : "海报·夜");
    }
    (void)bg_c;
    mp_font_draw_aligned(fb, MP_FONT_SM, px + 20, py + 8, pw - 26, MP_ALIGN_CENTER, badge, tx_c, 255u);
}

/* Style 2: Bold Industrial Swiss Kinetic Typographic Poster Clock (3 audio/tilt scenes) */
static void render_swiss_poster(mp_canvas_t *fb, mp_ctx_t *ctx, const kinetic_state_t *st)
{
    const mp_sensors_t *s = ctx->sensors;
    bool en = ctx->lang_en;

    uint32_t bg_rgb = st->light_mode ? MP_RGB_GRAY1 : 0x050506u;
    uint32_t fg_rgb = st->light_mode ? 0x121315u : MP_RGB_WHITE;
    uint32_t dim_rgb = st->light_mode ? 0x7A7E85u : 0x62666Eu;
    uint32_t grid_rgb = st->light_mode ? 0xD2D6DCu : 0x1A1B1Eu;
    uint32_t pill_bg = st->light_mode ? 0xE0E3E8u : 0x161719u;
    uint32_t pill_bd = st->light_mode ? 0xB8BDC6u : 0x3B3C3Du;

    uint16_t bg_c = mp_rgb565(bg_rgb);
    uint16_t fg_c = mp_rgb565(fg_rgb);
    uint16_t dim_c = mp_rgb565(dim_rgb);
    uint16_t grid_c = mp_rgb565(grid_rgb);

    mp_canvas_clear(fb, bg_c);

    /* Subtle Swiss architectural grid hairlines */
    for (int i = 1; i < 4; ++i) {
        mp_gfx_vline(fb, i * 120, 64, 352, grid_c, 120u);
    }
    mp_gfx_hline(fb, 36, 120, 408, grid_c, 120u);
    mp_gfx_hline(fb, 36, 356, 408, grid_c, 120u);

    float ph = st->beat_phase;
    float idle_e = 0.14f + 0.16f * (0.5f + 0.5f * mp_sinf(ph));
    float energy = (st->mic_reactive && ctx->dsp)
                       ? mp_clampf((ctx->dsp->db_fast - 40.0f) / 40.0f, 0.12f, 1.0f)
                       : (0.5f + 0.5f * mp_sinf(ph));
    if (energy < idle_e) energy = idle_e;

    uint8_t hh = s ? (uint8_t)(s->hour % 24u) : 10u;
    uint8_t mm = s ? (uint8_t)(s->minute % 60u) : 9u;
    uint8_t sec = s ? (uint8_t)(s->second % 60u) : 36u;
    char tm[16];
    snprintf(tm, sizeof(tm), "%02u:%02u", (unsigned)hh, (unsigned)mm);

    if (st->swiss_sub == 0u) {
        /* Scene 0: Giant Swiss Orbital Clock Poster + Kinetic MOSAICO Strip */
        int drift = (int)(mp_sinf(ph * 0.5f) * 34.0f + st->tilt_x * 1.4f);
        mp_font_draw(fb, MP_FONT_DISP_48, 34 + drift, 76, "MOSAICO", grid_c, 220u);
        mp_font_draw(fb, MP_FONT_DISP_48, 52 - drift, 266, "KINETIC", grid_c, 180u);

        float cx = 240.0f + st->tilt_x * 0.9f;
        float cy = 204.0f + st->tilt_y * 0.8f;
        float orb_r = 122.0f + energy * 14.0f;
        mp_gfx_fill_circle(fb, cx, cy, orb_r, MP_C_ORANGE, 255u);
        mp_gfx_fill_circle(fb, cx + mp_cosf(ph * 0.45f) * 38.0f,
                           cy + mp_sinf(ph * 0.45f) * 28.0f, 68.0f, bg_c, 255u);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, 0, 162, MP_LCD_W, MP_ALIGN_CENTER, tm, fg_c, 255u);
    } else if (st->swiss_sub == 1u) {
        /* Scene 1: Concentric Bauhaus Radar Pulse Clock */
        float cx = 240.0f + st->tilt_x * 0.8f;
        float cy = 206.0f + st->tilt_y * 0.7f;
        for (int i = 0; i < 6; ++i) {
            float rad = 32.0f + (float)i * 29.0f + energy * 16.0f;
            mp_gfx_stroke_circle(fb, cx, cy, rad, (i % 2 == 0) ? 5.0f : 2.0f,
                                 (i == 2) ? MP_C_ORANGE : fg_c, (i == 2) ? 255u : 175u);
        }
        mp_gfx_fill_round_rect_a(fb, 76, 158, 328, 92, 46, bg_c, 215u);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, 0, 162, MP_LCD_W, MP_ALIGN_CENTER, tm, MP_C_ORANGE, 255u);
    } else {
        /* Scene 2: Modular Industrial Audio Spectrum Poster + Time Plaque */
        for (int i = 0; i < 20; ++i) {
            float b = (st->mic_reactive && ctx->dsp)
                          ? mp_clampf(ctx->dsp->bands32[i], 0.08f, 1.0f)
                          : (0.45f + 0.45f * mp_sinf(ph + (float)i * 0.42f));
            if (b < 0.14f) b = 0.20f + 0.25f * (0.5f + 0.5f * mp_sinf(ph + (float)i * 0.45f));
            int h = 30 + (int)(b * 210.0f);
            int bx = 34 + i * 21;
            mp_gfx_fill_round_rect(fb, bx, 208 - h / 2, 13, h, 6,
                                   (i % 5 == 0) ? MP_C_ORANGE : fg_c);
        }
        mp_gfx_fill_round_rect_a(fb, 72, 158, 336, 94, 24, bg_c, 228u);
        mp_gfx_stroke_round_rect(fb, 72, 158, 336, 94, 24, 2, MP_C_ORANGE, 200u);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, 0, 162, MP_LCD_W, MP_ALIGN_CENTER, tm, fg_c, 255u);
    }

    /* Seconds progress bar + numeric SS */
    float prog = mp_clampf(((float)sec + st->sec_frac) / 60.0f, 0.0f, 1.0f);
    mp_gfx_fill_round_rect(fb, 104, 330, 272, 6, 3, grid_c);
    int fw = mp_clampi((int)(prog * 272.0f + 0.5f), 4, 272);
    mp_gfx_fill_round_rect(fb, 104, 330, fw, 6, 3, MP_C_ORANGE);
    char sbuf[8];
    snprintf(sbuf, sizeof(sbuf), "%02u", (unsigned)sec);
    mp_font_draw_aligned(fb, MP_FONT_SM, 384, 322, 36, MP_ALIGN_LEFT, sbuf, MP_C_ORANGE, 255u);

    /* Date/Weekday pill (tap to toggle Day/Night) */
    draw_date_weekday_pill(fb, st, s, en, pill_bg, pill_bd, fg_rgb, MP_RGB_ORANGE, 225u);

    /* Subtle bottom caption (strictly inside R60 safe center width) */
    mp_font_draw_aligned(fb, MP_FONT_SM, 84, 422, 312, MP_ALIGN_CENTER,
                         en ? "TAP SCENE · PILL DAY/NIGHT" : "点屏换版式 · 点日期切日夜",
                         dim_c, 210u);

    /* R60-safe overlay chrome */
    draw_overlay_chrome(fb, st, en, pill_bg, pill_bd, fg_rgb, MP_RGB_ORANGE);
}

static void kin_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    kinetic_state_t *st = (kinetic_state_t *)state;
    const mp_sensors_t *s = ctx->sensors;
    bool en = ctx->lang_en;

    if (st->style == KIN_STYLE_SWISS_POSTER) {
        render_swiss_poster(fb, ctx, st);
        return;
    }

    /* Styles 0 (Safety-Orange Digital Rain) & 1 (Emerald Rain) */
    const uint8_t pal_idx = (st->style == KIN_STYLE_EMERALD_RAIN) ? 1u : 0u;
    const rain_palette_t *pal = &k_rain_pal[pal_idx];

    /* 1. Background + cached optical glass lens sphere backdrop (240x240 PSRAM -> 2x blit) */
    draw_lens_dome_back(fb, st, pal, pal_idx);

    /* 2. Full-screen 22-column cascading digital rain (warps onto sphere in LENS) */
    draw_digital_rain(fb, st, pal);

    /* 3. Giant centered HH:MM hero clock (expands smoothly with optical magnification in LENS) */
    draw_rain_clock_hero(fb, st, s, pal);

    /* 4. Animated 60s progress bar + HTML-inspired cascading seconds read-line */
    draw_seconds_module(fb, st, s, pal);

    /* 5. Date / Weekday pill + subtle audio/IMU reactive pulse bars (high-alpha dark plate blocks rain) */
    draw_date_weekday_pill(fb, st, s, en, 0x0A0B0Du, pal->pill_border,
                           pal->text_main, pal->head_glow, 244u);

    /* 6. Clean dark-backed bottom micro-caption inside R60 flat margin (rain cannot pierce) */
    const char *hint = st->lens_mode
                           ? (en ? "LENS · TAP FLAT · SWIPE STYLE" : "球镜 · 点屏切平面 · 滑动切换")
                           : (en ? "FLAT · TAP LENS · SWIPE STYLE" : "平面 · 点屏切球镜 · 滑动切换");
    mp_gfx_fill_round_rect_a(fb, 78, 417, 324, 30, 15, mp_rgb565(0x0A0B0Du), 240u);
    mp_gfx_stroke_round_rect(fb, 78, 417, 324, 30, 15, 1, mp_rgb565(pal->pill_border), 90u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 82, 422, 316, MP_ALIGN_CENTER,
                         hint, mp_rgb565(pal->text_main), 225u);

    /* 7. Glass-lens specular ring & optical glare highlights on top */
    draw_lens_specular_front(fb, pal, st->mode_mix, st->tap_flash);

    /* 8. R60-safe clean overlay controls: top-left < back circle & top-right style/lens badge */
    draw_overlay_chrome(fb, st, en, pal->pill_bg, pal->pill_border,
                        pal->text_main, pal->head_glow);
}

const mp_app_desc_t mp_app_kinetic = {
    .id = MP_APP_KINETIC,
    .slug = "kinetic",
    .name_zh = "数字雨",
    .name_en = "Digital Rain",
    .icon = MP_ICO_KINETIC,
    .page = 4,
    .slot = 2,
    .flags = MP_APP_FLAG_NEEDS_MIC | MP_APP_FLAG_NEEDS_IMU | MP_APP_FLAG_KEEP_AWAKE,
    .state_size = sizeof(kinetic_state_t),
    .on_enter = kin_enter,
    .on_exit = kin_exit,
    .on_input = kin_input,
    .on_tick = kin_tick,
    .on_render = kin_render,
};
