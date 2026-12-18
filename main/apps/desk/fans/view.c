// SPDX-License-Identifier: Apache-2.0
#include "fans_private.h"
#include "mp_assets.h"
#include "mp_theme.h"
#include "mp_bfans_masks.h"

#include <stdio.h>
#include <string.h>

#define BF_HALF_PI_F            1.57079633f
#define BF_TAU_F                6.28318531f

#define BF_C_RED                mp_rgb565(MP_RGB_BRAND_RED)
#define BF_C_ORANGE             MP_C_ORANGE
#define BF_C_GOLD               mp_rgb565(0xFFE060u)
#define BF_C_INK                MP_C_TEXT
#define BF_C_MUTED              MP_C_TEXT_SEC
#define BF_C_QUIET              MP_C_TEXT_SEC
#define BF_C_RULE               MP_C_HERO
#define BF_C_RULE_BAR           MP_C_GRAY5
#define BF_C_KEY_BG             MP_C_CARD
#define BF_C_KEY_BORDER         MP_C_GRAY5

/* Counter & Sparkline geometry */
#define BF_COUNTER_X            24
#define BF_COUNTER_Y            150
#define BF_COUNTER_W            432
#define BF_COUNTER_H            152

#define BF_SPARK_X              122
#define BF_SPARK_Y              354
#define BF_SPARK_W              216
#define BF_SPARK_H              40

/* ============================================================================
 * Original Coral/Amber Rounded Play-Spark Creator Badge (Pure Vector)
 * ============================================================================ */
static void bf_draw_creator_emblem(mp_canvas_t *fb, int x, int y)
{
    const int w = 46;
    const int h = 34;

    /* Warm coral-to-amber rounded badge body + crisp subtle highlight rim */
    mp_gfx_fill_vgrad_round_rect(fb, x, y, w, h, 10, 0xFF7A2Au, 0xE8362Du);
    mp_gfx_stroke_round_rect(fb, x, y, w, h, 10, 1, mp_rgb565(0xFFB36Bu), 125u);

    /* Crisp centered white play triangle */
    float px0 = (float)(x + 17);
    float px1 = (float)(x + 31);
    float py0 = (float)(y + 9);
    float py1 = (float)(y + 25);
    float pym = (float)(y + 17);
    mp_gfx_fill_tri(fb, px0, py0, px0, py1, px1, pym, MP_C_WHITE, 255u);

    /* Warm golden 4-point creator spark star perched at top-right corner */
    float sx = (float)(x + w - 5);
    float sy = (float)(y + 5);
    mp_gfx_line(fb, sx - 5.5f, sy, sx + 5.5f, sy, 1.8f, BF_C_GOLD, 255u);
    mp_gfx_line(fb, sx, sy - 5.5f, sx, sy + 5.5f, 1.8f, BF_C_GOLD, 255u);
    mp_gfx_fill_circle(fb, sx, sy, 1.8f, MP_C_WHITE, 255u);
}

/* ============================================================================
 * Pure-Integer Helpers, Date Math & Formatting (Zero double, Zero <math.h>)
 * ============================================================================ */
static inline uint16_t bf_grey(unsigned v)
{
    if (v > 255u) v = 255u;
    return (uint16_t)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
}

static inline uint16_t bf_tint565(uint16_t col, unsigned bri)
{
    unsigned r = (((unsigned)col >> 11) & 31u) * bri / 255u;
    unsigned g = (((unsigned)col >> 5) & 63u) * bri / 255u;
    unsigned b = ((unsigned)col & 31u) * bri / 255u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline int bf_iroundf(float v)
{
    return (v >= 0.0f) ? mp_ifloorf(v + 0.5f) : mp_iceilf(v - 0.5f);
}

static void bf_civil_from_days(uint32_t day, int *out_m, int *out_d)
{
    int64_t z = (int64_t)day + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    *out_d = (int)(doy - (153u * mp + 2u) / 5u + 1u);
    *out_m = (int)(mp < 10u ? mp + 3u : mp - 9u);
}

static void bf_fmt_grouped(char *buf, size_t cap, uint64_t count)
{
    char raw[24];
    snprintf(raw, sizeof(raw), "%llu", (unsigned long long)count);
    size_t len = strlen(raw);
    size_t out = 0;
    for (size_t i = 0; i < len && out + 1u < cap; ++i) {
        if (i > 0u && ((len - i) % 3u) == 0u && out + 2u < cap) {
            buf[out++] = ',';
        }
        buf[out++] = raw[i];
    }
    buf[out] = '\0';
}

static void bf_fmt_signed_grouped(char *buf, size_t cap, int64_t delta)
{
    if (cap < 2u) return;
    uint64_t mag = (delta < 0) ? (uint64_t)(-(delta + 1)) + 1u : (uint64_t)delta;
    buf[0] = (delta < 0) ? '-' : '+';
    bf_fmt_grouped(buf + 1, cap - 1u, mag);
}

static const char *bf_status(const b_fans_model_t *m, bool en)
{
    switch (m->data->status) {
    case MP_FANS_LIVE: return en ? "Live" : "实时";
    case MP_FANS_OFFLINE: return en ? "Offline" : "离线";
    case MP_FANS_LIMITED: return en ? "Limited" : "限流";
    case MP_FANS_ACCOUNT: return en ? "Check UID" : "检查账号";
    case MP_FANS_INVALID: return en ? "No data" : "数据异常";
    case MP_FANS_CLOCK: return en ? "Time sync" : "校时中";
    default: return en ? "Syncing" : "同步中";
    }
}

static void bf_time(char *buf, size_t cap, uint64_t ts)
{
    unsigned sec = (unsigned)((ts + 28800u) % 86400u);
    snprintf(buf, cap, "%02u:%02u:%02u", sec / 3600u, sec / 60u % 60u, sec % 60u);
}

/* ============================================================================
 * Split-Flap Odometer & Pure-C Firework Band Renderer
 * ============================================================================ */
static uint8_t *s_bf_masks = NULL;
static bool s_bf_masks_failed = false;

void bf_view_acquire(void)
{
    if (s_bf_masks || s_bf_masks_failed) return;
    uint8_t *buf = (uint8_t *)mp_asset_alloc_psram(B_FANS_DIGIT_MASKS_RAW_LEN);
    if (!buf) return;
    if (!mp_zlib_inflate(b_fans_digit_masks_z, sizeof(b_fans_digit_masks_z),
                         buf, B_FANS_DIGIT_MASKS_RAW_LEN, B_FANS_DIGIT_MASKS_ADLER32)) {
        mp_asset_free(buf);
        s_bf_masks_failed = true;
        return;
    }
    s_bf_masks = buf;
}

void bf_view_release(void)
{
    mp_asset_free(s_bf_masks);
    s_bf_masks = NULL;
    s_bf_masks_failed = false;
}

static inline unsigned bf_mask_nibble(const uint8_t *masks, char ch, int sx, int sy)
{
    unsigned idx = (unsigned)(ch - '0') * 7200u + (unsigned)sy * 72u + (unsigned)sx;
    unsigned byte = masks[idx >> 1];
    return (idx & 1u) ? (byte & 15u) : (byte >> 4);
}

/* Pure-integer bilinear glyph half renderer from PSRAM-inflated digit masks.
 * Uses strictly unsigned fixed-point math (zero negative shifts, zero double). */
static void bf_draw_digit_half(mp_canvas_t *fb, char ch, int x, int w, int y, int h,
                               bool bottom, unsigned shade)
{
    if (ch < '0' || ch > '9' || w <= 0 || h <= 0) return;
    if (!s_bf_masks) bf_view_acquire();
    const uint8_t *masks = s_bf_masks;
    if (!masks) return;

    int x0 = mp_clampi(x, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(y, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(x + w, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(y + h, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    const unsigned sy_min = bottom ? 50u : 0u;
    const unsigned sy_max = bottom ? 99u : 49u;
    const uint32_t step_x_q16 = (w > 1) ? ((71u * 65536u) / (uint32_t)(w - 1)) : 0u;
    const uint32_t step_y_q16 = (h > 1) ? ((49u * 65536u) / (uint32_t)(h - 1)) : 0u;

    for (int py = y0; py < y1; ++py) {
        uint32_t dy = (uint32_t)(py - y);
        uint32_t sy_q16 = (h > 1) ? (sy_min * 65536u + dy * step_y_q16) : (sy_min * 65536u);
        unsigned iy0 = sy_q16 >> 16;
        if (iy0 > sy_max) iy0 = sy_max;
        unsigned iy1 = (iy0 < sy_max) ? (iy0 + 1u) : sy_max;
        uint32_t fy = (sy_q16 >> 8) & 255u;
        uint32_t inv_fy = 256u - fy;

        uint16_t *drow = fb->pixels + py * fb->width;
        uint32_t sx_q16 = (uint32_t)(x0 - x) * step_x_q16;
        for (int px = x0; px < x1; ++px) {
            unsigned ix0 = sx_q16 >> 16;
            if (ix0 > 71u) ix0 = 71u;
            unsigned ix1 = (ix0 < 71u) ? (ix0 + 1u) : 71u;
            uint32_t fx = (sx_q16 >> 8) & 255u;
            uint32_t inv_fx = 256u - fx;

            unsigned a00 = bf_mask_nibble(masks, ch, (int)ix0, (int)iy0);
            unsigned a10 = bf_mask_nibble(masks, ch, (int)ix1, (int)iy0);
            unsigned a01 = bf_mask_nibble(masks, ch, (int)ix0, (int)iy1);
            unsigned a11 = bf_mask_nibble(masks, ch, (int)ix1, (int)iy1);
            if ((a00 | a10 | a01 | a11) != 0u) {
                uint32_t top_a = a00 * inv_fx + a10 * fx;
                uint32_t bot_a = a01 * inv_fx + a11 * fx;
                uint32_t a4_q16 = top_a * inv_fy + bot_a * fy;
                unsigned a8 = (unsigned)((a4_q16 * 17u + 32768u) >> 16);
                if (a8 > 255u) a8 = 255u;
                unsigned v = (a8 * shade) / 255u;
                if (v > 0u) drow[px] = bf_grey(v);
            }
            sx_q16 += step_x_q16;
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

/* Pure-C growth_effect() fireworks strictly in top (y<=22) & bottom (y=130..151) bands */
static inline bool bf_effect_band(int ly)
{
    return ly >= 0 && (ly <= 22 || (ly >= 130 && ly < BF_COUNTER_H));
}

static inline void bf_effect_pixel(mp_canvas_t *fb, int lx, int ly, uint16_t col)
{
    if (lx < 0 || lx >= BF_COUNTER_W || !bf_effect_band(ly)) return;
    int px = BF_COUNTER_X + lx;
    int py = BF_COUNTER_Y + ly;
    if (px >= fb->clip.x0 && px < fb->clip.x1 && py >= fb->clip.y0 && py < fb->clip.y1) {
        fb->pixels[py * fb->width + px] = col;
    }
}

static void bf_effect_line(mp_canvas_t *fb, int x0, int y0, int x1, int y1, uint16_t col)
{
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        bf_effect_pixel(fb, x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void bf_effect_sparkle(mp_canvas_t *fb, int x, int y, int arm, uint16_t col)
{
    for (int off = -arm; off <= arm; ++off) {
        bf_effect_pixel(fb, x + off, y, col);
        bf_effect_pixel(fb, x, y + off, col);
    }
    if (arm > 1) {
        bf_effect_pixel(fb, x - 1, y - 1, col);
        bf_effect_pixel(fb, x + 1, y - 1, col);
        bf_effect_pixel(fb, x - 1, y + 1, col);
        bf_effect_pixel(fb, x + 1, y + 1, col);
    }
}

static void bf_firework_burst(mp_canvas_t *fb, int cx, int cy, float age, float max_rad,
                              unsigned spokes, float rot, const uint16_t *pal, bool dbl_ring)
{
    if (age < 0.0f || age >= 0.96f) return;
    float inv = 1.0f - age;
    float eased = 1.0f - inv * inv * inv;
    float radius = 8.0f + max_rad * (0.42f + 0.58f * eased);
    unsigned bri = 255u - (unsigned)(age * 170.0f);
    for (unsigned i = 0u; i < spokes; ++i) {
        float angle = BF_TAU_F * (float)i / (float)spokes + rot;
        float dx = mp_cosf(angle);
        float dy = mp_sinf(angle) * 0.34f;
        int lx0 = cx + bf_iroundf(dx * radius * 0.48f);
        int ly0 = cy + bf_iroundf(dy * radius * 0.48f);
        int lx1 = cx + bf_iroundf(dx * radius);
        int ly1 = cy + bf_iroundf(dy * radius);
        uint16_t col = bf_tint565(pal[i & 3u], bri);
        bf_effect_line(fb, lx0, ly0, lx1, ly1, col);
        int nx = bf_iroundf(-dy * 1.5f);
        int ny = bf_iroundf(dx * 1.5f);
        bf_effect_line(fb, lx0 + nx, ly0 + ny, lx1 + nx, ly1 + ny, bf_tint565(col, 190u));
        bf_effect_sparkle(fb, lx1, ly1, (age < 0.68f && (i & 1u) == 0u) ? 3 : 2, col);
    }
    if (dbl_ring) {
        float ring_r = radius * 0.66f;
        int prev_x = cx + bf_iroundf(ring_r);
        int prev_y = cy;
        for (unsigned i = 1u; i <= 24u; ++i) {
            float angle = BF_TAU_F * (float)i / 24.0f;
            int rx = cx + bf_iroundf(mp_cosf(angle) * ring_r);
            int ry = cy + bf_iroundf(mp_sinf(angle) * ring_r * 0.34f);
            bf_effect_line(fb, prev_x, prev_y, rx, ry, bf_tint565(pal[i & 3u], bri / 2u));
            prev_x = rx;
            prev_y = ry;
        }
    }
    bf_effect_sparkle(fb, cx, cy, (age < 0.45f) ? 3 : 2, bf_tint565(MP_C_WHITE, bri));
}

static void bf_draw_growth_effect(mp_canvas_t *fb, const b_fans_model_t *m)
{
    if (!m->celebration_ms || !m->celebration_duration_ms || m->reduced_motion) return;
    float progress = 1.0f - (float)m->celebration_ms / (float)m->celebration_duration_ms;
    progress = mp_clampf(progress, 0.0f, 1.0f);

    const uint16_t k_pal[4] = {BF_C_GOLD, BF_C_ORANGE, BF_C_RED, MP_C_WHITE};
    if (m->growth_tier == B_FANS_GROWTH_SINGLE) {
        int sx = 44 + bf_iroundf(progress * 352.0f);
        int sy = (progress < 0.5f) ? 10 : 142;
        int tail = sx - bf_iroundf(36.0f * (1.0f - progress));
        uint16_t col = bf_tint565(MP_C_WHITE, 255u - (unsigned)(progress * 130.0f));
        bf_effect_line(fb, tail, sy, sx, sy, BF_C_ORANGE);
        bf_effect_line(fb, tail + 4, sy - 2, sx, sy, col);
        bf_effect_line(fb, tail + 9, sy + 2, sx, sy, bf_tint565(BF_C_GOLD, 220u));
        bf_effect_sparkle(fb, tail + (sx - tail) / 2, sy, 1, MP_C_WHITE);
        bf_effect_sparkle(fb, sx, sy, 4, BF_C_ORANGE);
        bf_effect_sparkle(fb, sx, sy, 2, MP_C_WHITE);
    } else if (m->growth_tier == B_FANS_GROWTH_SMALL) {
        bf_firework_burst(fb, 132, 10, 0.12f + progress, 38.0f, 10u, progress * 0.32f, k_pal, false);
        bf_firework_burst(fb, 316, 142, 0.06f + progress, 38.0f, 10u, -progress * 0.28f, k_pal, false);
    } else if (m->growth_tier == B_FANS_GROWTH_BURST) {
        bf_firework_burst(fb, 72, 10, 0.12f + progress, 46.0f, 12u, progress * 0.24f, k_pal, true);
        bf_firework_burst(fb, 220, 142, 0.08f + progress, 52.0f, 14u, -progress * 0.36f, k_pal, true);
        bf_firework_burst(fb, 368, 10, 0.04f + progress, 46.0f, 12u, progress * 0.30f, k_pal, true);
    } else {
        bf_firework_burst(fb, 46, 142, 0.12f + progress, 52.0f, 14u, -progress * 0.42f, k_pal, true);
        bf_firework_burst(fb, 156, 10, 0.08f + progress, 56.0f, 14u, progress * 0.34f, k_pal, true);
        bf_firework_burst(fb, 294, 142, 0.04f + progress, 56.0f, 14u, -progress * 0.28f, k_pal, true);
        bf_firework_burst(fb, 398, 10, progress, 52.0f, 14u, progress * 0.40f, k_pal, true);
    }
    mp_canvas_mark_dirty(fb, BF_COUNTER_X, BF_COUNTER_Y, BF_COUNTER_W, BF_COUNTER_H);
}

static void bf_draw_split_flap_counter(mp_canvas_t *fb, const b_fans_model_t *m)
{
    /* Fireworks in upper/lower effect bands (behind/around digits) */
    bf_draw_growth_effect(fb, m);

    unsigned digits = b_fans_digit_count(m);
    if (digits > B_FANS_DIGITS) digits = B_FANS_DIGITS;
    int cell = BF_COUNTER_W / (int)digits;
    int pad = (cell >= 64) ? 14 : (cell >= 48 ? 10 : 6);
    int glyph_w = cell - pad;
    int glyph_h = (glyph_w * 100) / 72;
    if (glyph_h > 110) glyph_h = 110;
    int half_h = glyph_h / 2;
    int hinge_y = BF_COUNTER_Y + 76; /* y=226 */
    int origin_x = BF_COUNTER_X + (BF_COUNTER_W - cell * (int)digits) / 2;

    const uint16_t rule_h = bf_grey(68u);
    const uint16_t rule_v = bf_grey(48u);
    const uint16_t rule_hinge = bf_grey(76u);

    for (unsigned i = 0u; i < digits; ++i) {
        b_fans_digit_t d = b_fans_digit(m, digits - 1u - i);
        int cell_x = origin_x + (int)i * cell;
        int gx = cell_x + (cell - glyph_w) / 2;

        /* Hairline cell boundaries (open on far right) */
        mp_gfx_fill_rect(fb, cell_x + 1, BF_COUNTER_Y + 5, cell - 2, 1, rule_h);
        mp_gfx_fill_rect(fb, cell_x + 1, BF_COUNTER_Y + 146, cell - 2, 1, rule_h);
        mp_gfx_fill_rect(fb, cell_x + 1, BF_COUNTER_Y + 5, 1, 142, rule_v);

        if (!m->baseline) {
            mp_gfx_fill_rect(fb, gx + glyph_w / 4, hinge_y - 2, glyph_w / 2, 3, bf_grey(100u));
            mp_gfx_fill_rect(fb, cell_x + 1, hinge_y, cell - 2, 1, rule_hinge);
            continue;
        }

        float t = d.changing ? ((float)d.elapsed_ms / (float)B_FANS_FLIP_MS) : 1.0f;
        if (t <= 0.0f || t >= 1.0f) {
            char ch = (t <= 0.0f) ? d.before : d.after;
            bf_draw_digit_half(fb, ch, gx, glyph_w, hinge_y - half_h, half_h, false, 255u);
            bf_draw_digit_half(fb, ch, gx, glyph_w, hinge_y, half_h, true, 248u);
        } else {
            /* Revealed new upper half + outgoing lower half */
            bf_draw_digit_half(fb, d.after, gx, glyph_w, hinge_y - half_h, half_h, false, 230u);
            bf_draw_digit_half(fb, d.before, gx, glyph_w, hinge_y, half_h, true, 248u);
            /* Cosine/sine 3D hinge fold */
            if (t < 0.5f) {
                float u = t * 2.0f;
                int moving = mp_ifloorf((float)half_h * mp_cosf(u * BF_HALF_PI_F));
                if (moving > 0) {
                    mp_gfx_fill_rect(fb, gx, hinge_y - moving, glyph_w, moving, MP_C_BG);
                    bf_draw_digit_half(fb, d.before, gx, glyph_w, hinge_y - moving, moving,
                                       false, 255u - (unsigned)(105.0f * u));
                }
            } else {
                float u = (t - 0.5f) * 2.0f;
                int moving = mp_ifloorf((float)half_h * mp_sinf(u * BF_HALF_PI_F));
                if (moving > 0) {
                    mp_gfx_fill_rect(fb, gx, hinge_y, glyph_w, moving, MP_C_BG);
                    bf_draw_digit_half(fb, d.after, gx, glyph_w, hinge_y, moving,
                                       true, 150u + (unsigned)(105.0f * u));
                }
            }
        }
        mp_gfx_fill_rect(fb, cell_x + 1, hinge_y, cell - 2, 1, rule_hinge);
    }

    /* Iconic 10x4 vermilion red right hinge tick tucked cleanly inside right margin */
    mp_gfx_fill_round_rect(fb, 458, hinge_y - 1, 10, 4, 1, BF_C_RED);
}

/* ============================================================================
 * Monotone Cubic Hermite Curve & Endpoint Ring Helpers
 * ============================================================================ */
typedef struct {
    int x;
    int y;
} bf_pt_t;

static void bf_plot_cov(mp_canvas_t *fb, float x, float y, uint16_t col, unsigned strength)
{
    int xi = mp_ifloorf(x);
    int yi = mp_ifloorf(y);
    float fx = x - (float)xi;
    float fy = y - (float)yi;
    const float cov[4] = {
        (1.0f - fx) * (1.0f - fy),
        fx * (1.0f - fy),
        (1.0f - fx) * fy,
        fx * fy,
    };
    const int xs[4] = {xi, xi + 1, xi, xi + 1};
    const int ys[4] = {yi, yi, yi + 1, yi + 1};
    for (unsigned i = 0u; i < 4u; ++i) {
        unsigned a = (unsigned)(cov[i] * (float)strength + 0.5f);
        if (a > 0u) {
            mp_gfx_pixel(fb, xs[i], ys[i], col, (uint8_t)(a > 255u ? 255u : a));
        }
    }
}

static float bf_curve_tangent(const bf_pt_t *pts, unsigned n, unsigned idx)
{
    if (idx == 0u || idx + 1u == n) return 0.0f;
    const bf_pt_t *prev = &pts[idx - 1u];
    const bf_pt_t *cur = &pts[idx];
    const bf_pt_t *nxt = &pts[idx + 1u];
    int dx0 = cur->x - prev->x;
    int dx1 = nxt->x - cur->x;
    if (dx0 <= 0 || dx1 <= 0) return 0.0f;
    float s0 = (float)(cur->y - prev->y) / (float)dx0;
    float s1 = (float)(nxt->y - cur->y) / (float)dx1;
    if (s0 == 0.0f || s1 == 0.0f || ((s0 < 0.0f) != (s1 < 0.0f))) return 0.0f;
    float w0 = 2.0f * (float)dx1 + (float)dx0;
    float w1 = (float)dx1 + 2.0f * (float)dx0;
    return (w0 + w1) / (w0 / s0 + w1 / s1);
}

static void bf_draw_smooth_path(mp_canvas_t *fb, const bf_pt_t *pts, unsigned n,
                                uint16_t col, bool accent_last)
{
    if (n < 2u) return;
    for (unsigned i = 0u; i + 1u < n; ++i) {
        const bf_pt_t *a = &pts[i];
        const bf_pt_t *b = &pts[i + 1u];
        int span = b->x - a->x;
        if (span <= 0) continue;
        float h = (float)span;
        float m0 = bf_curve_tangent(pts, n, i);
        float m1 = bf_curve_tangent(pts, n, i + 1u);
        int steps = span * 2;
        uint16_t seg_col = (accent_last && i + 2u == n) ? BF_C_ORANGE : col;
        for (int s = 0; s <= steps; ++s) {
            if (i > 0u && s == 0) continue;
            float t = (float)s / (float)steps;
            float t2 = t * t;
            float t3 = t2 * t;
            float fy = (2.0f * t3 - 3.0f * t2 + 1.0f) * (float)a->y +
                       (t3 - 2.0f * t2 + t) * h * m0 +
                       (-2.0f * t3 + 3.0f * t2) * (float)b->y +
                       (t3 - t2) * h * m1;
            float lo = (float)(a->y < b->y ? a->y : b->y);
            float hi = (float)(a->y > b->y ? a->y : b->y);
            fy = mp_clampf(fy, lo, hi);
            float fx = (float)a->x + h * t;
            bf_plot_cov(fb, fx, fy - 0.35f, seg_col, 196u);
            bf_plot_cov(fb, fx, fy + 0.35f, seg_col, 196u);
        }
    }
}

static void bf_pad_range(uint64_t *low, uint64_t *high, uint64_t min_span)
{
    if (*high <= *low) return;
    uint64_t span = *high - *low;
    uint64_t pad = span / 8u;
    if (span < min_span) {
        uint64_t needed = (min_span - span + 1u) / 2u;
        if (pad < needed) pad = needed;
    }
    *low = (*low > pad) ? (*low - pad) : 0u;
    *high = (UINT64_MAX - *high < pad) ? UINT64_MAX : (*high + pad);
}

/* Hollow endpoint ring (r=5 outer, r=3 black core) */
static void bf_draw_endpoint_ring(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    for (int dy = -5; dy <= 5; ++dy) {
        for (int dx = -5; dx <= 5; ++dx) {
            int r2 = dx * dx + dy * dy;
            if (r2 <= 25) {
                mp_gfx_pixel(fb, cx + dx, cy + dy, (r2 >= 9) ? col : MP_C_BG, 255u);
            }
        }
    }
}

/* Draw observed intervals only. A gap in sampling is not a flat reading. */
static void bf_plot_recent(mp_canvas_t *fb, const b_fans_model_t *m, int x, int y, int width, int height)
{
    unsigned n = m->data->live_point_count;
    if (!n) return;
    const b_fans_live_point_t *p = m->data->live_points;
    uint64_t low = p[0].count, high = low;
    for (unsigned i = 1; i < n; ++i) {
        if (p[i].count < low) low = p[i].count;
        if (p[i].count > high) high = p[i].count;
    }
    bf_pad_range(&low, &high, 4);
    uint64_t span = p[n - 1].observed_at_s - p[0].observed_at_s;
    bf_pt_t prev = {0};
    for (unsigned i = 0; i < n; ++i) {
        bf_pt_t now = {
            x + (span ? (int)((p[i].observed_at_s - p[0].observed_at_s) * width / span) : width / 2),
            y + height - (high > low ? (int)((p[i].count - low) * height / (high - low)) : height / 2),
        };
        uint64_t max_gap = p[i].background ? MP_FANS_BACKGROUND_MS / 1000 + 30 : 30;
        if (i && p[i-1].background && !p[i].background) max_gap = MP_FANS_BACKGROUND_MS / 1000 + 30;
        if (i && p[i].observed_at_s - p[i-1].observed_at_s <= max_gap) {
            mp_gfx_line(fb, prev.x, prev.y, now.x, now.y, 2, BF_C_ORANGE, 255u);
        }
        if (i + 1 == n) bf_draw_endpoint_ring(fb, now.x, now.y, BF_C_ORANGE);
        else if (p[i].background) bf_draw_endpoint_ring(fb, now.x, now.y, BF_C_GOLD);
        else mp_gfx_fill_round_rect(fb, now.x - 2, now.y - 2, 4, 4, 2, BF_C_INK);
        prev = now;
    }
}

static void bf_draw_source(mp_canvas_t *fb, const b_fans_model_t *m, bool en)
{
    char when[16], text[80];
    bf_time(when, sizeof(when), m->data->log.observed_at_s);
    if (m->data->status == MP_FANS_LIVE) {
        snprintf(text, sizeof(text), en ? "Bilibili  ·  %s  ·  Every 10s" : "B站  ·  %s  ·  每10秒更新", when);
    } else if (m->baseline) {
        int mo, day;
        bf_civil_from_days(m->data->live_day, &mo, &day);
        snprintf(text, sizeof(text), en ? "%s · Cached %02d/%02d %s" : "%s · 缓存 %02d/%02d %s",
                 bf_status(m, en), mo, day, when);
    } else {
        snprintf(text, sizeof(text), "Bilibili  ·  %s", bf_status(m, en));
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 20, 396, 440, MP_ALIGN_CENTER, text, BF_C_MUTED, 255u);
}

/* Subtle radial celebration rosettes flanking the growth count */
static void bf_draw_rosette(mp_canvas_t *fb, int cx, int cy, float phase)
{
    const uint16_t k_dots[4] = {BF_C_RED, BF_C_ORANGE, BF_C_GOLD, BF_C_RED};
    for (unsigned i = 0u; i < 8u; ++i) {
        float ang = BF_TAU_F * (float)i / 8.0f + phase;
        int px = cx + bf_iroundf(mp_cosf(ang) * 9.0f);
        int py = cy + bf_iroundf(mp_sinf(ang) * 9.0f);
        mp_gfx_fill_rect(fb, px - 1, py - 1, 3, 3, k_dots[i & 3u]);
    }
}

/* ============================================================================
 * Screen 0: HOME (Creator Counter & Celebration Banner)
 * ============================================================================ */
static void bf_render_home(mp_ctx_t *ctx, const bfans_state_t *st, mp_canvas_t *fb)
{
    const b_fans_model_t *m = &st->accounts[st->preset_idx];
    bool en = ctx->lang_en;

    mp_ui_header(fb, en ? "Fans" : "粉丝牌", true, en ? "Refresh" : "刷新");

    /* 2. Channel Name OR Celebration Header (y=74..138) */
    if (m->celebration_ms > 0u) {
        char cel[48];
        char gnum[24];
        bf_fmt_grouped(gnum, sizeof(gnum), m->growth);
        snprintf(cel, sizeof(cel), en ? "New Fans +%s" : "新粉丝 +%s", gnum);
        mp_font_draw_aligned(fb, MP_FONT_LG, 96, 75, 288, MP_ALIGN_CENTER, cel, BF_C_RED, 255u);
        float rot = (float)st->anim_ms * 0.0025f;
        bf_draw_rosette(fb, 72, 94, rot);
        bf_draw_rosette(fb, 408, 94, -rot);
    } else {
        const char *acct = bf_account_label(st, en);
        const int block_x = (MP_LCD_W - mp_font_measure(MP_FONT_LG, acct) - 62) / 2;
        bf_draw_creator_emblem(fb, block_x, 77);
        mp_font_draw(fb, MP_FONT_LG, block_x + 62, 75, acct, BF_C_INK, 255u);
    }
    char uid_label[32];
    snprintf(uid_label, sizeof(uid_label), "UID %s", m->data->log.uid);
    mp_font_draw_aligned(fb, MP_FONT_SM, 28, 118, 424, MP_ALIGN_CENTER, uid_label, BF_C_MUTED, 255u);

    /* 3. Centerpiece: Split-Flap Counter (y=150..302) */
    bf_draw_split_flap_counter(fb, m);

    /* 4. Today Delta Row (y=312..350) — pure typography, zero pill/box */
    int64_t today_d = 0;
    bool has_today = b_fans_today_delta(m, &today_d);
    bool known = has_today && m->data->log.history[m->data->log.history_count - 1].baseline_known;
    const char *td_lbl = known ? (en ? "Daily" : "当日净增") : (en ? "Since start" : "记录以来");
    if (!known && m->data->live_point_count < 2 && !today_d) has_today = false;
    char td_val[24];
    if (has_today) {
        bf_fmt_signed_grouped(td_val, sizeof(td_val), today_d);
    } else {
        snprintf(td_val, sizeof(td_val), "—");
    }
    int lbl_w = mp_font_measure(MP_FONT_LG, td_lbl);
    int val_w = mp_font_measure(MP_FONT_LG, td_val);
    int gap = 18;
    int pair_x = (480 - (lbl_w + gap + val_w)) / 2;
    uint16_t td_col = (!has_today) ? BF_C_MUTED
                    : (today_d > 0) ? BF_C_RED
                    : (today_d < 0) ? BF_C_MUTED : BF_C_INK;
    mp_font_draw(fb, MP_FONT_LG, pair_x, 312, td_lbl, BF_C_INK, 255u);
    mp_font_draw(fb, MP_FONT_LG, pair_x + lbl_w + gap, 312, td_val, td_col, 255u);

    mp_font_draw(fb, MP_FONT_SM, 28, 364, en ? "Recent" : "近期", BF_C_MUTED, 255u);
    bf_plot_recent(fb, m, BF_SPARK_X, BF_SPARK_Y + 6, BF_SPARK_W - 6, BF_SPARK_H - 12);
    char samples[32];
    snprintf(samples, sizeof(samples), en ? (m->data->live_point_count == 1 ? "%u read" : "%u reads") : "%u 次采样", m->data->live_point_count);
    mp_font_draw_aligned(fb, MP_FONT_SM, 342, 364, 112, MP_ALIGN_RIGHT, samples, BF_C_MUTED, 255u);
    bf_draw_source(fb, m, en);

    mp_ui_action(fb, bf_trend_action, en ? "Trend" : "趋势", MP_ACTION_SECONDARY,
                 mp_box_hit(bf_trend_action, st->press_x, st->press_y));
    mp_ui_action(fb, bf_account_action, en ? "Accounts" : "账号", MP_ACTION_SECONDARY,
                 mp_box_hit(bf_account_action, st->press_x, st->press_y));
}

static void bf_trend_tabs(mp_canvas_t *fb, const b_fans_model_t *m, bool en)
{
    const char *labels[] = {en ? "Recent" : "近期", en ? "7D" : "7天",
                            en ? "30D" : "30天", en ? "Compare" : "对比"};
    int active = m->trend_comparing ? 3 : m->trend_days == 30 ? 2 : m->trend_days == 7 ? 1 : 0;
    mp_compact_tabs(fb, labels, 4, active);
}

static void bf_render_trend(mp_ctx_t *ctx, const bfans_state_t *st, mp_canvas_t *fb)
{
    const b_fans_model_t *m = &st->accounts[st->preset_idx];
    bool en = ctx->lang_en;

    const b_fans_day_t *sel = b_fans_inspected_day(m);
    const b_fans_day_t *earlier = NULL;
    const b_fans_day_t *later = NULL;
    bool comparing = b_fans_comparison(m, &earlier, &later);

    const char *reset = sel || m->trend_comparing ? (en ? "Reset" : "总览") : NULL;
    mp_ui_header(fb, en ? "Fan Trend" : "涨粉趋势", true, reset);

    const char *acct_hdr = bf_account_label(st, en);
    mp_font_draw_aligned(fb, MP_FONT_SM, 254, 60, 202, MP_ALIGN_RIGHT, acct_hdr, BF_C_MUTED, 255u);
    if (!m->trend_days || !m->baseline) {
        char label[48];
        snprintf(label, sizeof(label), en ? (m->data->live_point_count == 1 ? "Recent · %u read" : "Recent · %u reads") : "近期 · %u 次采样", m->data->live_point_count);
        mp_font_draw(fb, MP_FONT_SM, 24, 60, label, BF_C_MUTED, 255u);
        if (m->baseline) {
            const b_fans_live_point_t *first = &m->data->live_points[0];
            char amount[24], delta[24], start[16], end[16];
            bf_fmt_grouped(amount, sizeof(amount), m->count);
            bf_fmt_signed_grouped(delta, sizeof(delta), (int64_t)m->count - (int64_t)first->count);
            bf_time(start, sizeof(start), first->observed_at_s);
            bf_time(end, sizeof(end), m->data->log.observed_at_s);
            mp_font_id_t amount_font = mp_font_measure(MP_FONT_DISP_48, amount) <= 266
                                     ? MP_FONT_DISP_48 : MP_FONT_BODY;
            mp_font_draw_aligned(fb, amount_font, 24, amount_font == MP_FONT_DISP_48 ? 87 : 101,
                                 266, MP_ALIGN_LEFT, amount, BF_C_INK, 255u);
            if (m->data->live_point_count > 1)
                mp_font_draw_aligned(fb, mp_ui_label_font(delta, 156),
                                     298, 101, 156, MP_ALIGN_RIGHT, delta, BF_C_ORANGE, 255u);
            for (int y = BF_PLOT_T; y <= BF_PLOT_B; y += 49)
                mp_gfx_fill_rect(fb, BF_PLOT_L, y, BF_PLOT_R - BF_PLOT_L, 1, BF_C_RULE);
            bf_plot_recent(fb, m, 31, BF_PLOT_T + 8, 418, BF_PLOT_B - BF_PLOT_T - 16);
            if (m->data->live_point_count == 1) {
                mp_font_draw_aligned(fb, MP_FONT_SM, 24, 294, 432, MP_ALIGN_CENTER,
                                     en ? "First reading recorded" : "已记录第一次采样", BF_C_MUTED, 255u);
            } else {
                mp_font_draw(fb, MP_FONT_SM, 24, 366, start, BF_C_MUTED, 255u);
            }
            if (m->data->last_background_s) {
                char bg_time[16], bg_label[32];
                bf_time(bg_time, sizeof(bg_time), m->data->last_background_s);
                snprintf(bg_label, sizeof(bg_label), en ? "BG %s" : "后台 %s", bg_time);
                mp_font_draw_aligned(fb, MP_FONT_SM, 130, 366, 220, MP_ALIGN_CENTER, bg_label, BF_C_GOLD, 255u);
            }
            mp_font_draw_aligned(fb, MP_FONT_SM, 320, 366, 136, MP_ALIGN_RIGHT, end, BF_C_MUTED, 255u);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 20, 207, 440, MP_ALIGN_CENTER,
                                 en ? "Waiting for a verified reading" : "等待第一次有效采样", BF_C_MUTED, 255u);
        }
        bf_draw_source(fb, m, en);
        bf_trend_tabs(fb, m, en);
        return;
    }

    int64_t period_delta = 0;
    bool has_period = b_fans_delta(m, m->trend_days, &period_delta);
    /* 2. Summary metric */
    char top_lbl[48] = {0};
    char big_val[32] = {0};
    char sub_txt[64] = {0};
    uint16_t big_col = BF_C_INK;
    uint16_t sub_col = BF_C_MUTED;

    if (comparing && earlier && later) {
        int m1 = 0, d1 = 0, m2 = 0, d2 = 0;
        bf_civil_from_days(earlier->day, &m1, &d1);
        bf_civil_from_days(later->day, &m2, &d2);
        snprintf(top_lbl, sizeof(top_lbl), "%s %02d/%02d - %02d/%02d",
                 en ? "Compare" : "区间对比", m1, d1, m2, d2);
        int64_t diff = (int64_t)later->last - (int64_t)earlier->last;
        bf_fmt_signed_grouped(big_val, sizeof(big_val), diff);
        big_col = (diff >= 0) ? BF_C_ORANGE : BF_C_MUTED;
        snprintf(sub_txt, sizeof(sub_txt), "%s",
                 en ? "Range net · Drag to compare" : "区间净增 · 拖动查看");
    } else if (m->trend_comparing) {
        snprintf(top_lbl, sizeof(top_lbl), "%s", en ? "Compare" : "区间对比");
        snprintf(big_val, sizeof(big_val), "—");
        snprintf(sub_txt, sizeof(sub_txt), "%s",
                 en ? "Drag to pick second day" : "对比中 · 拖动选另一天");
        sub_col = BF_C_ORANGE;
    } else if (sel) {
        int sm = 0, sd = 0;
        bf_civil_from_days(sel->day, &sm, &sd);
        snprintf(top_lbl, sizeof(top_lbl), "%02d/%02d %s",
                 sm, sd, en ? "Followers" : "粉丝总数");
        bf_fmt_grouped(big_val, sizeof(big_val), sel->last);
        if (sel->baseline_known) {
            int64_t dd = (int64_t)sel->last - (int64_t)sel->first;
            char dd_s[24];
            bf_fmt_signed_grouped(dd_s, sizeof(dd_s), dd);
            snprintf(sub_txt, sizeof(sub_txt), "%s %s",
                     en ? "Day delta" : "当日净增", dd_s);
            sub_col = (dd > 0) ? BF_C_RED : BF_C_MUTED;
        } else {
            snprintf(sub_txt, sizeof(sub_txt), "%s —", en ? "Day delta" : "当日净增");
        }
    } else {
        snprintf(top_lbl, sizeof(top_lbl),
                 m->trend_days == 7u ? (en ? "7-Day Net Growth" : "近7天净增")
                                     : (en ? "30-Day Net Growth" : "近30天净增"));
        if (has_period) {
            bf_fmt_signed_grouped(big_val, sizeof(big_val), period_delta);
        } else {
            snprintf(big_val, sizeof(big_val), "—");
        }
        snprintf(sub_txt, sizeof(sub_txt),
                 m->trend_days == 30u
                     ? (en ? "Daily delta · Drag to inspect" : "每日净增 · 按住拖动查看")
                     : (en ? "Daily followers · Drag to inspect" : "每日粉丝总数 · 按住拖动查看"));
    }

    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 60, 228, MP_ALIGN_LEFT, top_lbl, BF_C_MUTED, 255u);

    /* Large crisp numeral (use DISP_48 when ASCII fits cleanly, else LG) */
    bool ascii_val = true;
    for (const char *p = big_val; *p; ++p) {
        if ((unsigned char)*p >= 0x80u) { ascii_val = false; break; }
    }
    if (ascii_val && mp_font_measure(MP_FONT_DISP_48, big_val) <= 432) {
        mp_font_draw(fb, MP_FONT_DISP_48, 24, 80, big_val, big_col, 255u);
    } else {
        mp_font_draw(fb, MP_FONT_LG, 24, 88, big_val, big_col, 255u);
    }
    if (!has_period && !sel && !m->trend_comparing) {
        snprintf(sub_txt, sizeof(sub_txt), en ? "Not enough history yet" : "积累足够的记录后显示净增");
    }
    mp_font_draw(fb, MP_FONT_SM, 24, 134, sub_txt, sub_col, 255u);

    /* 3. History chart */
    b_fans_chart_range_t bounds;
    if (!b_fans_chart_range(m, m->trend_days, &bounds)) return;

    const int plot_w = BF_PLOT_R - BF_PLOT_L;
    const int plot_h = BF_PLOT_B - BF_PLOT_T;
    const int plot_mid_y = (BF_PLOT_T + BF_PLOT_B) / 2;
    const int plot_mid_x = (BF_PLOT_L + BF_PLOT_R) / 2;

    /* Hairline grid: grey(43) horiz, grey(24) vert */
    const uint16_t grid_h = bf_grey(43u);
    const uint16_t grid_v = bf_grey(24u);
    mp_gfx_fill_rect(fb, BF_PLOT_L, BF_PLOT_T, plot_w + 1, 1, grid_h);
    mp_gfx_fill_rect(fb, BF_PLOT_L, plot_mid_y, plot_w + 1, 1, grid_h);
    mp_gfx_fill_rect(fb, BF_PLOT_L, BF_PLOT_B, plot_w + 1, 1, grid_h);
    mp_gfx_fill_rect(fb, BF_PLOT_L, BF_PLOT_T, 1, plot_h + 1, grid_v);
    mp_gfx_fill_rect(fb, plot_mid_x, BF_PLOT_T, 1, plot_h + 1, grid_v);
    mp_gfx_fill_rect(fb, BF_PLOT_R, BF_PLOT_T, 1, plot_h + 1, grid_v);

    unsigned span_days = bounds.last_day - bounds.first_day;

    if (m->trend_days == 30u) {
        /* 30-day neutral-grey / orange daily delta bars */
        const int zero_y = plot_mid_y;
        mp_gfx_fill_rect(fb, BF_PLOT_L, zero_y, plot_w + 1, 1, bf_grey(100u));

        int64_t max_abs = 1;
        for (unsigned i = bounds.first; i <= bounds.last; ++i) {
            if (!m->data->log.history[i].baseline_known) continue;
            int64_t dd = (int64_t)m->data->log.history[i].last - (int64_t)m->data->log.history[i].first;
            int64_t mag = (dd < 0) ? -dd : dd;
            if (mag > max_abs) max_abs = mag;
        }
        const int max_bar_h = (plot_h / 2) - 10;

        for (unsigned i = bounds.first; i <= bounds.last; ++i) {
            if (!m->data->log.history[i].baseline_known) continue;
            int64_t dd = (int64_t)m->data->log.history[i].last - (int64_t)m->data->log.history[i].first;
            int bx = span_days
                ? BF_PLOT_L + (int)(((uint64_t)(m->data->log.history[i].day - bounds.first_day) * (uint64_t)plot_w) / span_days)
                : BF_PLOT_R;
            int bh = (int)((uint64_t)(dd < 0 ? -dd : dd) * (uint64_t)max_bar_h / (uint64_t)max_abs);
            if (bh < 2) bh = 2;
            if (bh > max_bar_h) bh = max_bar_h;
            uint16_t bcol = (dd < 0) ? bf_grey(105u)
                          : (i == bounds.last) ? BF_C_ORANGE
                          : bf_grey(174u);
            mp_gfx_fill_rect(fb, bx - 3, (dd < 0) ? zero_y : (zero_y - bh), 7, bh, bcol);
            if (sel && sel->day == m->data->log.history[i].day) {
                bf_draw_endpoint_ring(fb, bx, (dd < 0) ? (zero_y + bh) : (zero_y - bh), BF_C_ORANGE);
            }
        }
        if (comparing && earlier && later) {
            const b_fans_day_t *anc = (earlier->day == m->comparison_anchor_day) ? earlier : later;
            int ax = span_days
                ? BF_PLOT_L + (int)(((uint64_t)(anc->day - bounds.first_day) * (uint64_t)plot_w) / span_days)
                : BF_PLOT_R;
            mp_gfx_fill_rect(fb, ax, BF_PLOT_T, 1, plot_h + 1, bf_grey(100u));
        }
        if (sel) {
            int sx = span_days
                ? BF_PLOT_L + (int)(((uint64_t)(sel->day - bounds.first_day) * (uint64_t)plot_w) / span_days)
                : BF_PLOT_R;
            mp_gfx_fill_rect(fb, sx, BF_PLOT_T, 1, plot_h + 1, BF_C_ORANGE);
        }
    } else {
        /* 7-day smooth monotone Hermite curve */
        uint64_t plo = bounds.low;
        uint64_t phi = bounds.high;
        uint64_t drng = phi - plo;
        if (drng > 0u) {
            uint64_t pad = drng / 8u;
            if (pad == 0u) pad = 1u;
            plo = (plo > pad) ? (plo - pad) : 0u;
            phi = (UINT64_MAX - phi < pad) ? UINT64_MAX : (phi + pad);
        }
        uint64_t rng = phi - plo;

        bf_pt_t pts[B_FANS_HISTORY];
        unsigned pt_n = 0u;
        int sel_x = 0, sel_y = 0;
        for (unsigned i = bounds.first; i <= bounds.last; ++i) {
            int px = span_days
                ? BF_PLOT_L + (int)(((uint64_t)(m->data->log.history[i].day - bounds.first_day) * (uint64_t)plot_w) / span_days)
                : BF_PLOT_R;
            int py = rng
                ? BF_PLOT_B - (int)(((m->data->log.history[i].last - plo) * (uint64_t)plot_h) / rng)
                : plot_mid_y;
            pts[pt_n++] = (bf_pt_t){px, py};
            if (sel && sel->day == m->data->log.history[i].day) {
                sel_x = px;
                sel_y = py;
            }
        }

        mp_rect_t saved = fb->clip;
        mp_canvas_set_clip(fb, BF_PLOT_L - 6, BF_PLOT_T - 6, plot_w + 12, plot_h + 12);
        unsigned start = 0;
        for (unsigned i = 1; i <= pt_n; ++i) {
            if (i < pt_n && m->data->log.history[bounds.first+i].day ==
                            m->data->log.history[bounds.first+i-1].day + 1) continue;
            if (i - start == 1) bf_draw_endpoint_ring(fb, pts[start].x, pts[start].y, BF_C_MUTED);
            else bf_draw_smooth_path(fb, pts + start, i - start, bf_grey(185u), !sel && i == pt_n);
            start = i;
        }
        if (pt_n > 0u && !sel) {
            bf_draw_endpoint_ring(fb, pts[pt_n - 1u].x, pts[pt_n - 1u].y, BF_C_ORANGE);
        }
        if (comparing && earlier && later) {
            const b_fans_day_t *anc = (earlier->day == m->comparison_anchor_day) ? earlier : later;
            int ax = span_days
                ? BF_PLOT_L + (int)(((uint64_t)(anc->day - bounds.first_day) * (uint64_t)plot_w) / span_days)
                : BF_PLOT_R;
            int ay = rng
                ? BF_PLOT_B - (int)(((anc->last - plo) * (uint64_t)plot_h) / rng)
                : plot_mid_y;
            mp_gfx_fill_rect(fb, ax, BF_PLOT_T, 1, plot_h + 1, bf_grey(100u));
            bf_draw_endpoint_ring(fb, ax, ay, bf_grey(185u));
        }
        if (sel) {
            mp_gfx_fill_rect(fb, sel_x, BF_PLOT_T, 1, plot_h + 1, BF_C_ORANGE);
            bf_draw_endpoint_ring(fb, sel_x, sel_y, BF_C_ORANGE);
        }
        fb->clip = saved;
    }

    /* 4. X-axis Date Row (y=368) & Minimal Status Footnote (y=396) */
    int fm = 0, fd = 0, lm = 0, ld = 0;
    bf_civil_from_days(bounds.first_day, &fm, &fd);
    bf_civil_from_days(bounds.last_day, &lm, &ld);
    char d_start[16], d_end[16];
    snprintf(d_start, sizeof(d_start), "%02d/%02d", fm, fd);
    snprintf(d_end, sizeof(d_end), "%02d/%02d", lm, ld);
    mp_font_draw(fb, MP_FONT_SM, BF_PLOT_L, 368, d_start, BF_C_MUTED, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, BF_PLOT_R - 84, 368, 84, MP_ALIGN_RIGHT, d_end, BF_C_MUTED, 255u);

    char foot[64];
    unsigned obs_days = bounds.last - bounds.first + 1u;
    snprintf(foot, sizeof(foot), en ? (obs_days == 1 ? "%s · %u day recorded" : "%s · %u days recorded") : "%s · 已记录 %u 天", bf_status(m, en), obs_days);
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 396, 432, MP_ALIGN_CENTER, foot, BF_C_MUTED, 255u);
    bf_trend_tabs(fb, m, en);
}

/* ============================================================================
 * Screen 2: Account list
 * ============================================================================ */
static void bf_render_account(mp_ctx_t *ctx, const bfans_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;

    mp_ui_header(fb, en ? "Accounts" : "账号与切换", true, en ? "Refresh" : "刷新");

    mp_gfx_fill_rect(fb, 24, BF_ACCOUNT_TOP, 432, 1, BF_C_RULE);

    /* Render and hit-test the same rows, with custom entry always last. */
    for (unsigned i = 0; i <= BF_PRESET_COUNT; ++i) {
        const int y = BF_ACCOUNT_TOP + (int)i * BF_ACCOUNT_ROW_H;
        bool custom = i == BF_CUSTOM_UID;
        bool active = st->preset_idx == i;
        const b_fans_model_t *row = &st->accounts[i];
        const char *uid = row->data->log.uid;
        const char *name = custom ? (en ? "Custom UID" : "自定义账号") :
                            (en ? k_presets[i].name_en : k_presets[i].name_zh);
        char subtitle[48];
        if (*uid) snprintf(subtitle, sizeof(subtitle), "UID %s", uid);
        else snprintf(subtitle, sizeof(subtitle), "%s", en ? "Enter any creator UID" : "输入任意创作者 UID");
        if (active) mp_gfx_fill_rect(fb, 24, y + 30, 3, 58, BF_C_ORANGE);
        mp_font_draw(fb, MP_FONT_BODY, 44, y + 26, name, active ? BF_C_INK : MP_C_TEXT_TER, 255u);
        mp_font_draw(fb, MP_FONT_SM, 44, y + 63, subtitle, BF_C_MUTED, 255u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 412, y + 43, 34, MP_ALIGN_RIGHT,
                             custom ? ">" : (active ? "✓" : ""), active ? BF_C_ORANGE : BF_C_MUTED, 255u);
        if (*uid) {
            char count[24];
            if (row->baseline) bf_fmt_grouped(count, sizeof(count), row->count);
            else snprintf(count, sizeof(count), "—");
            mp_font_draw_aligned(fb, mp_ui_label_font(count, 164),
                                 249, y + 26, 164, MP_ALIGN_RIGHT, count,
                                 active ? BF_C_INK : BF_C_MUTED, 255u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 260, y + 63, 153, MP_ALIGN_RIGHT,
                                 bf_status(row, en), row->data->status == MP_FANS_LIVE ? BF_C_ORANGE : BF_C_MUTED, 255u);
        }
        if (!custom) mp_gfx_fill_rect(fb, 24, y + BF_ACCOUNT_ROW_H, 432, 1, BF_C_RULE);
    }

    mp_gfx_fill_rect(fb, 24, BF_ACCOUNT_BOTTOM, 432, 1, BF_C_RULE_BAR);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 435, 432, MP_ALIGN_CENTER,
                         en ? "Background · Every 5 min" : "后台每 5 分钟更新", BF_C_INK, 255u);
}

/* ============================================================================
 * Screen 3: UID KEYPAD (Pure-Black 3x4 Minimalist Keypad)
 * ============================================================================ */
static void bf_render_uid_keypad(mp_ctx_t *ctx, const bfans_state_t *st, mp_canvas_t *fb)
{
    const b_fans_model_t *m = &st->accounts[st->preset_idx];
    bool en = ctx->lang_en;
    bool removing = !m->edit_uid[0] && st->accounts[BF_CUSTOM_UID].data->log.uid[0];
    bool uid_ok = removing || mp_fans_valid_uid(m->edit_uid);

    mp_ui_header(fb, en ? "Enter UID" : "输入 UID", true, en ? "Clear" : "清空");

    /* 2. UID Display Box (y=70..158) */
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 70, 432, MP_ALIGN_CENTER,
                         removing ? (en ? "Remove from background tracking?" : "移除自定义账号？") :
                         (en ? "Enter Creator Numeric UID" : "输入任意创作者 UID"),
                         BF_C_MUTED, 255u);

    mp_gfx_fill_round_rect(fb, bf_uid_field.x, bf_uid_field.y, bf_uid_field.w, bf_uid_field.h, MP_RADIUS_BTN, BF_C_KEY_BG);
    mp_gfx_stroke_round_rect(fb, bf_uid_field.x, bf_uid_field.y, bf_uid_field.w, bf_uid_field.h, MP_RADIUS_BTN, 1,
                             uid_ok ? BF_C_ORANGE : BF_C_KEY_BORDER, 255u);
    char disp[28];
    bool blink = ((st->anim_ms / 500u) & 1u) == 0u;
    if (m->edit_uid[0]) {
        snprintf(disp, sizeof(disp), "%s%s", m->edit_uid, blink ? "_" : "");
    } else {
        snprintf(disp, sizeof(disp), "—");
    }
    bool compact = strlen(m->edit_uid) > 16u;
    mp_font_draw_aligned(fb, compact ? MP_FONT_BODY : MP_FONT_LG, 36, compact ? 112 : 108, 408, MP_ALIGN_CENTER,
                         disp, m->edit_uid[0] ? BF_C_INK : BF_C_QUIET, 255u);

    const char *keys[12] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9",
        en ? "Del" : "删除", "0",
        removing ? (en ? "Remove" : "移除") : (en ? "Confirm" : "确认"),
    };
    for (int i = 0; i < 12; ++i) {
        mp_action_style_t style = MP_ACTION_SECONDARY;
        if (i == 11)
            style = !uid_ok ? MP_ACTION_DISABLED : removing ? MP_ACTION_DANGER : MP_ACTION_PRIMARY;
        mp_ui_action(fb, bf_key(i), keys[i], style,
                     mp_box_hit(bf_key(i), st->press_x, st->press_y));
    }
}

void bf_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const bfans_state_t *st = (const bfans_state_t *)state;

    mp_canvas_clear(fb, MP_C_BG);

    if (st->tab == BF_TAB_HOME) {
        bf_render_home(ctx, st, fb);
    } else if (st->tab == BF_TAB_TREND) {
        bf_render_trend(ctx, st, fb);
    } else if (st->tab == BF_TAB_ACCOUNT) {
        bf_render_account(ctx, st, fb);
    } else {
        bf_render_uid_keypad(ctx, st, fb);
    }
}
