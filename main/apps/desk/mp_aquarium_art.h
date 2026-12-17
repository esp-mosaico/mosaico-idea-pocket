// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Private drawing primitives for app_aquarium.c. Positions are screen pixels. */
typedef struct {
    float x, y;
} aq_pt;

static aq_pt aq_offset(aq_pt p, float x, float y) { return (aq_pt){p.x + x, p.y + y}; }

static aq_pt aq_lerp(aq_pt a, aq_pt b, float t) { return aq_offset(a, (b.x - a.x) * t, (b.y - a.y) * t); }

static void aq_tri(mp_canvas_t *c, aq_pt a, aq_pt b, aq_pt d, uint16_t color, int alpha)
{
    mp_gfx_fill_tri(c, a.x, a.y, b.x, b.y, d.x, d.y, color, alpha);
}

static void aq_line(mp_canvas_t *c, aq_pt a, aq_pt b, float width, uint16_t color, int alpha)
{
    mp_gfx_line(c, a.x, a.y, b.x, b.y, width, color, alpha);
}

static void aq_dot(mp_canvas_t *c, aq_pt p, float r, uint16_t color, int alpha)
{
    mp_gfx_fill_circle(c, p.x, p.y, r, color, alpha);
}

static void aq_lantern(mp_canvas_t *c, aq_pt p, float radius, uint16_t color)
{
    for (int k = 6; k >= 1; --k)
        aq_dot(c, p, radius * k, color, 9 + (6 - k) * (6 - k) * 3);
    aq_dot(c, p, radius * 0.72f, MP_C_WHITE, 240);
}

static aq_pt aq_polar(aq_pt p, float angle, float radius)
{
    return aq_offset(p, mp_cosf(angle) * radius, mp_sinf(angle) * radius);
}

static void aq_lotus(mp_canvas_t *c, aq_pt p, float r, float start, bool flower)
{
    aq_dot(c, aq_offset(p, 4, 10), r, 0, 72);
    aq_pt prev = aq_polar(p, start, r);
    for (int i = 1; i <= 62; ++i) {
        float a = start + i * 0.095f;
        aq_pt cur = aq_polar(p, a, r * (1 + 0.045f * mp_sinf(7 * a)));
        int shade = (int)(90 + 58 * mp_sinf(a - 3) + 28 * mp_cosf(12 * a));
        aq_tri(c, p, prev, cur, mp_blend565(mp_rgb565(0x094441), mp_rgb565(0x7dbd81), shade), 250);
        aq_line(c, prev, cur, 1.2f, mp_rgb565(0xb7df8a), 95);
        if (i % 5 == 0) aq_line(c, p, cur, 1, mp_rgb565(0xc3ebaf), 72);
        prev = cur;
    }
    aq_dot(c, aq_offset(p, -r * .38f, r * .27f), r * .055f, MP_C_WHITE, 131);
    if (!flower) return;
    p = aq_offset(p, 24, -20);
    for (int i = 0; i < 22; ++i) {
        float a = i * 2.4f, len = 29 - i * .89f;
        aq_pt tip = aq_polar(p, a, len);
        aq_pt mid = aq_lerp(p, tip, .56f);
        for (int side = -1; side <= 1; side += 2) {
            aq_pt q = aq_polar(mid, a + side * 1.57f, len * .24f);
            aq_tri(c, p, tip, q, mp_blend565(mp_rgb565(0xd9678c), MP_C_WHITE, 90 + i * 6 + side * 27), 244);
        }
    }
    aq_dot(c, p, 4, mp_rgb565(0xffcc58), 255);
}

/* Generate once per change in style/light. Keep all cached pixels in PSRAM. */
static void aq_bake_scene(mp_canvas_t *c, const aq_state_t *s)
{
    static const uint32_t shade[AQ_STYLES] = {
        [AQ_KOI] = 0x031822, [AQ_INK] = 0x080e1c, [AQ_DEEP] = 0x010517, [AQ_PAPER] = 0x271b49,
        [AQ_REEF] = 0x032743, [AQ_MOON] = 0x506377, [AQ_PRISM] = 0x0d0635
    };
    static const uint32_t light[AQ_STYLES] = {
        [AQ_KOI] = 0x308e85, [AQ_INK] = 0x164c53, [AQ_DEEP] = 0x0d649b, [AQ_PAPER] = 0xff8679,
        [AQ_REEF] = 0x42d9df, [AQ_MOON] = 0xe4efed, [AQ_PRISM] = 0x4051ad
    };
    int style = s->style;
    uint16_t lo = mp_rgb565(shade[style]), hi = mp_rgb565(light[style]);
    if (s->theme == AQ_THEME_DUSK) hi = mp_blend565(hi, mp_rgb565(0xfe7958), 136);
    if (s->theme == AQ_THEME_NIGHT) hi = mp_blend565(hi, mp_rgb565(0x1b1869), 154);
    for (int y = 0; y < 480; ++y) {
        float v = y / 480.0f;
        float w = 13 * mp_sinf(y * .041f) + 7 * mp_sinf(y * .082f);
        for (int x = 0; x < 480; x += 2) {
            float u = (x - 185) * .003f;
            float b = 1.02f - v * .94f - u * u * .46f;
            if (style == AQ_KOI || style == AQ_DEEP || style == AQ_REEF) {
                float a = (x + y * .38f + w * .36f) * .046f;
                float ray = mp_sinf(a) + .56f * mp_sinf(a * 2.6f) + .34f * mp_sinf(a * 5.43f);
                b += ray * (1 - v) * .109f;
                if (style == AQ_KOI) b += .095f * mp_sinf(x * .038f + w * .09f + v * 14);
            }
            if (style == AQ_PAPER) b = .23f + v * .64f;
            if (style == AQ_MOON) b = .97f - .76f * v + .04f * mp_sinf(y * .28f + u * 2);
            if (style == AQ_PRISM) {
                float ray = (x + y * .63f + w) * .008f;
                b = .36f + .26f * mp_sinf(3 * ray) + .22f * mp_cosf(9 * ray) + .18f * (1 - v);
            }
            uint32_t noise = aq_hash_u32(y * 480u + x);
            int alpha = mp_clampi((int)(b * 212) + (int)(noise & 15u) - 7, 0, 255);
            uint16_t col = mp_blend565(lo, hi, alpha);
            c->pixels[y * 480 + x] = c->pixels[y * 480 + x + 1] = col;
        }
    }
    if (style == AQ_KOI) {
        aq_lotus(c, (aq_pt){28, 56}, 69, 1.58f, false);
        aq_lotus(c, (aq_pt){94, 24}, 44, 2.4f, false);
        aq_lotus(c, (aq_pt){443, 389}, 50, 3.47f, false);
        aq_lotus(c, (aq_pt){385, 453}, 66, 4.1f, true);
        aq_lotus(c, (aq_pt){47, 437}, 39, 5.83f, false);
    } else if (style == AQ_MOON) {
        aq_pt moon = {331, 88};
        uint16_t pearl = mp_rgb565(0xfff5ce), ink = mp_rgb565(0x112645);
        for (int j = 4; j >= 0; --j) aq_dot(c, moon, 50 + j * 13, pearl, j ? 24 : 245);
        /* Washes of distant hills dissolve into the water. */
        for (int j = 0; j < 3; ++j) {
            for (int x = 0; x < 480; x += 2) {
                float wave = 31 * mp_sinf(x * .022f + j * 4) + 7 * mp_sinf(x * .079f + j);
                int top = 117 + j * 27 + (int)wave + (int)(aq_hash_u32(x + j) & 3u);
                for (int k = 0; k < 12; ++k)
                    mp_gfx_fill_rect_a(c, x, top + k * 5, 2, 5, ink, (12 - k) * (4 + 2 * j));
            }
        }
        for (int i = 0; i < 75; ++i) {
            uint32_t h = aq_hash_u32(i * 53u);
            int x = 274 + (int)(h & 63u), y = 182 + i * 4;
            mp_gfx_fill_rect_a(c, x, y, 5 + h % 54, 1 + (h & 1u), pearl, 89 - i);
        }
    } else if (style == AQ_PRISM) {
        for (int i = 0; i < 29; ++i) {
            uint32_t h = aq_hash_u32(i * 17u + 1);
            aq_pt p = {(float)(h % 610), (float)((h >> 12) % 720) - 200};
            aq_pt q = aq_offset(p, -128, 212);
            uint16_t col = mp_rgb565(i % 2 ? 0x19e3fd : 0xff75e9);
            aq_tri(c, p, q, aq_offset(p, 23 + h % 46, 0), col, 28);
            aq_line(c, p, q, 1, MP_C_WHITE, 40);
        }
    } else if (style == AQ_INK) {
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 18; ++j) {
                float x = i == 1 ? 471 : -7, y = i == 0 ? 16 : (i == 1 ? 381 : 521);
                mp_gfx_arc(c, x, y, 64 + j * 8, 1, 0, 360, mp_rgb565(0x9fe6cb), 32 + j % 3 * 12);
            }
        }
    } else if (style == AQ_PAPER) {
        aq_dot(c, (aq_pt){349, 101}, 59, mp_rgb565(0xffcd91), 240);
        for (int i = 0; i < 8; ++i) {
            int y = 345 + i * 21;
            aq_tri(c, (aq_pt){0, y - 55}, (aq_pt){480, y + 28}, (aq_pt){0, 510}, mp_rgb565(0x132461), 98);
            aq_tri(c, (aq_pt){480, y - 74}, (aq_pt){0, y + 45}, (aq_pt){480, 510}, mp_rgb565(0x232044), 123);
        }
    } else {
        for (int layer = 0; layer < 3; ++layer) {
            for (int x = 0; x < 480; x += 4) {
                float dx = (x - 240) * .004f;
                int h = (int)(90 + layer * -22 + dx * dx * 65 + 17 * mp_sinf(x * .023f + layer * 8) +
                              9 * mp_sinf(x * .084f));
                h += (int)(aq_hash_u32(x * 11 + layer) & 15);
                mp_gfx_fill_rect_a(c, x, 480 - h, 4, h, mp_rgb565(0x010519), 90 + layer * 48);
            }
        }
        for (int i = 0; i < 64; ++i) {
            float x = (i & 1) ? 480 - (i * 23) % 120 : (i * 29) % 120;
            aq_pt p = {x, 488};
            float bend = i % 9 - 4;
            uint16_t col =
                mp_rgb565(style == AQ_DEEP ? (i % 3 ? 0x115485 : 0x602a91) : (i % 3 ? 0x26b99b : 0xff7657));
            for (int j = 0; j < 10; ++j) {
                aq_pt q = aq_offset(p, bend + 3 * mp_sinf(i + j * .6f), -6 - (i % 11));
                aq_line(c, p, q, 7 - j * .57f, col, 140);
                if (j > 3) aq_line(c, p, aq_offset(q, (j % 2 ? 10 : -10), -3), 2, col, 136);
                p = q;
            }
            aq_dot(c, p, 1.8f, col, 220);
        }
    }
}

static void aq_water(mp_canvas_t *c, aq_state_t *s)
{
    int key = s->style * AQ_THEME_COUNT + s->theme;
    if (!s->bg_cache && !s->bg_cache_failed) {
        s->bg_cache = aq_psram_alloc(480u * 480u * sizeof(uint16_t));
        s->bg_cache_failed = !s->bg_cache;
    }
    if (s->bg_cache) {
        if (key != s->bg_cache_key) {
            mp_canvas_t layer;
            mp_canvas_init(&layer, s->bg_cache, 480, 480);
            aq_bake_scene(&layer, s);
            s->bg_cache_key = key;
        }
        for (int y = c->clip.y0; y < c->clip.y1; ++y) {
            int x = c->clip.x0;
            memcpy(c->pixels + y * c->width + x, s->bg_cache + y * 480 + x,
                   (c->clip.x1 - x) * sizeof(uint16_t));
        }
        mp_canvas_mark_dirty(c, 0, 0, 480, 480);
    } else
        mp_canvas_clear(c, mp_rgb565(0x052234));
    /* Wind rings drift over the pond, independent of touch waves. */
    if (s->style == AQ_KOI || s->style == AQ_MOON) {
        for (int i = 0; i < 3; ++i) {
            float age = s->sim_t * .28f + i * .3333f;
            int n = (int)age;
            age -= n;
            uint32_t seed = aq_hash_u32((uint32_t)(n * 3 + i));
            int x = 42 + seed % 396, y = 39 + (seed >> 12) % 406;
            int alpha = (int)(67 * mp_sinf(AQ_PI_F * age));
            for (int k = 0; k < 2; ++k)
                mp_gfx_stroke_circle(c, x, y, 3 + (44 + k * 11) * age, 1.2f, mp_rgb565(0xc3f8ed), alpha);
        }
    }
    for (int i = 0; i < 86; ++i) {
        uint32_t h = aq_hash_u32(i * 73u + 13);
        float a = s->sim_t * (.4f + (h & 15) * .07f) + i;
        aq_pt p = {(float)(h % 480) + 7 * mp_sinf(a) + s->slosh_pos * .18f,
                   (float)((h >> 12) % 480) + 5 * mp_cosf(a)};
        aq_dot(c, p, .72f + (i % 5) * .23f, MP_C_WHITE, (int)(72 + 51 * mp_sinf(a)));
    }
}

/* A traveling curvature wave propagates from shoulder to caudal fin.
 * Each cross section has its own tangent. Turns do not mirror the fish. */
typedef struct {
    aq_pt p, normal;
    float r;
} aq_joint;

static aq_pt aq_side(aq_joint j, float f)
{
    return aq_offset(j.p, j.normal.x * j.r * f, j.normal.y * j.r * f);
}

static void aq_spine(aq_joint *b, const aq_swimmer_t *f, int style, int id, int form)
{
    static const float radius[] = {3, 8, 11, 12, 13, 13.4f, 13, 12, 11, 9, 7, 5, 4, 3, 3, 2};
    static const float scales[] = {1.12f, .91f, 1.35f, .72f, .79f};
    float scale = scales[id]*f->scale, h = f->heading;
    if (style == AQ_DEEP) h = mp_sinf(h) * .42f + (f->face < 0 ? AQ_PI_F - .84f * mp_sinf(h) : 0);
    float step = scale * (style == AQ_INK ? 7.4f : 6.7f);
    step *= form == 1 ? .88f : form == 2 ? 1.09f : 1;
    aq_pt p = {f->x + step * 5 * mp_cosf(h), f->y + step * 5 * mp_sinf(h)};
    for (int j = 0; j <= 15; ++j) {
        float u = j / 15.0f;
        float angle = h + (.055f + .54f * u * u) * mp_sinf(f->phase - u * 5.4f) - f->turn * u * 1.48f;
        float dx = mp_cosf(angle), dy = mp_sinf(angle);
        float r = radius[j] * scale * (1 + .72f * f->puff);
        if (style == AQ_DEEP) r *= id == 4 ? 1.88f : (id == 1 ? .65f : 1.2f);
        if (form == 1) r *= 1.28f - .35f * u;
        if (form == 2) r *= .8f;
        if (style == AQ_MOON) r *= .88f;
        b[j] = (aq_joint){p, {-dy, dx}, r};
        p = aq_offset(p, -step * dx, -step * dy);
    }
}

/* Articulated fin rays, curved trailing membranes and split tails. */
static void aq_fin(mp_canvas_t *c, aq_joint root, int side, float span, float length, float wave,
                   uint16_t color, bool ink, bool tail)
{
    aq_pt base = tail ? root.p : aq_side(root, side * .78f);
    aq_pt a = base, b = base;
    for (int k = 1; k <= 9; ++k) {
        float t = k / 9.0f;
        float spread = span * t * (1 + .18f * mp_sinf(wave - 2 * t));
        float l = length * t;
        float wid = span * mp_sinf(t * AQ_PI_F) * (tail ? .58f : .44f);
        float offset = side * spread + span * .34f * t * t * mp_sinf(wave - t * 3);
        float nx = root.normal.x, ny = root.normal.y;
        aq_pt mid = aq_offset(base, nx * offset - ny * l, ny * offset + nx * l);
        aq_pt u = aq_offset(mid, nx * wid, ny * wid), v = aq_offset(mid, -nx * wid, -ny * wid);
        if (!ink) {
            aq_tri(c, a, u, v, color, 115);
            aq_tri(c, a, v, b, color, 105);
        }
        aq_line(c, a, u, 1.15f, color, 203);
        aq_line(c, b, v, 1, color, 151);
        aq_line(c, aq_lerp(a, b, .45f), aq_lerp(u, v, .45f), 1, color, 130);
        a = u;
        b = v;
    }
}

/* Paired glass facets refract along the turning spine. */
static void aq_prism(mp_canvas_t *c, const aq_joint *b, int form, int hue, float phase)
{
    static const uint32_t spectrum[] = {
        0xff5fb0, 0xff9860, 0xffeb88, 0x46ffcd, 0x32ceff, 0x946aff, 0xff77ff
    };
    for (int side = -1; side <= 1; side += 2) {
        aq_pt prev = b[0].p;
        for (int j = 0; j < 12; j += 2) {
            float height = form == 1 && j == 4 ? 2.1f : 1.35f;
            aq_pt tip = aq_side(b[j + 2], side * height);
            uint16_t color = mp_rgb565(spectrum[(hue + j / 2 + side + 1) % 7]);
            aq_tri(c, prev, b[j].p, tip, color, side > 0 ? 159 : 216);
            aq_tri(c, b[j].p, b[j + 2].p, tip, color, side > 0 ? 221 : 126);
            aq_line(c, prev, tip, 1.3f, MP_C_WHITE, 210);
            aq_line(c, b[j].p, tip, 1, MP_C_WHITE, 132);
            prev = tip;
        }
        uint16_t col = mp_rgb565(spectrum[hue + side + 1]);
        aq_pt wing = aq_side(b[form == 2 ? 11 : 8], side * (form == 2 ? 9 : 3.4f));
        aq_tri(c, b[4].p, b[8].p, wing, col, 164);
        aq_line(c, b[4].p, wing, 1.4f, MP_C_WHITE, 177);
        aq_pt tail = aq_side(b[15], side * (12 + 3 * mp_sinf(phase)));
        aq_tri(c, prev, b[14].p, tail, col, 216);
        aq_tri(c, prev, b[14].p, b[12].p, MP_C_WHITE, 192);
        aq_line(c, prev, tail, 1.4f, MP_C_WHITE, 226);
        aq_dot(c, aq_side(b[2], side * .67f), 2.2f, mp_rgb565(0x161040), 255);
    }
    aq_lantern(c, b[6].p, 2.6f + .7f * mp_sinf(phase), MP_C_WHITE);
}

static void aq_swim(mp_canvas_t *c, const aq_swimmer_t *f, int id, int style, int variant)
{
    static const uint32_t koi[] = {0xff6932, 0xffc456, 0xf6411f, 0xec9a47, 0xff7141};
    static const uint32_t neon[] = {0x54ffef, 0x45caff, 0xcd80ff, 0xb6ecff, 0xff739f};
    static const uint32_t paper[] = {0xff6146, 0x16d4cd, 0xffbc41, 0xe399ff, 0x87eeac};
    aq_joint b[16];
    int form = (id + variant) % 3;
    int hue = (id + variant * 2) % 5;
    aq_spine(b, f, style, id, form);
    if (style == AQ_PRISM) {
        aq_prism(c, b, form, hue, f->phase);
        return;
    }
    bool ink = style == AQ_INK, deep = style == AQ_DEEP;
    uint16_t milk = mp_rgb565(0xfff4d8), dark = mp_rgb565(0x142537);
    uint16_t color = mp_rgb565(deep ? neon[hue] : ink ? (form == 2 ? 0xf5b4e6 : form ? 0x98e9e4 : 0xffd08a) : koi[hue]);
    if (style == AQ_PAPER) {
        uint16_t col = mp_rgb565(paper[hue]);
        aq_pt tip = b[0].p, upper = aq_side(b[6], -1.8f), lower = aq_side(b[6], 1.8f);
        aq_pt mid = aq_side(b[7], .26f), root = b[12].p;
        for (int side = -1; side <= 1; side += 2) {
            aq_tri(c, root, aq_side(b[15], side * (form == 1 ? 7 : 12)), b[14].p, side == 1 ? col : mp_blend565(col, milk, 130),
                   255);
            aq_tri(c, root, aq_side(b[form == 2 ? 11 : 9], side * (form == 1 ? 4.4f : 3.1f)), mid, mp_blend565(col, dark, 109), 255);
        }
        aq_tri(c, tip, upper, mid, mp_blend565(col, milk, 92), 255);
        aq_tri(c, tip, lower, mid, col, 255);
        aq_tri(c, mid, upper, root, mp_blend565(col, dark, 67), 255);
        aq_tri(c, mid, lower, root, mp_blend565(col, dark, 124), 255);
        if (form == 1) aq_tri(c, upper, lower, b[4].p, milk, 126);
        if (form == 2) {
            aq_tri(c, upper, b[10].p, mid, milk, 160);
            aq_tri(c, lower, b[10].p, mid, dark, 109);
        }
        aq_line(c, mid, tip, 1.3f, milk, 222);
        aq_dot(c, b[2].p, 2.3f, dark, 255);
        return;
    }
    bool moon = style == AQ_MOON;
    if (style == AQ_KOI) {
        for (int j = 1; j < 14; ++j)
            aq_dot(c, aq_offset(b[j].p, 7, 13), b[j].r + 5, 0, 17);
    }
    uint16_t fin = deep || ink ? color : (hue % 2 ? mp_rgb565(0xffc467) : milk);
    if (moon) fin = form == 2 ? milk : dark;
    float tail = moon ? 70 : ink ? 52 : 33;
    tail *= form == 1 ? .78f : form == 2 ? 1.34f : 1;
    float span = b[5].r * (form == 1 ? 1.55f : 1.27f);
    for (int side = -1; side <= 1; side += 2) {
        aq_fin(c, b[14], side, span, tail*f->scale, f->phase, fin, ink, true);
        aq_fin(c, b[4], side, span, (ink || moon ? 40 : 18)*f->scale, f->phase * .78f, fin, ink, false);
        if (!deep) aq_fin(c, b[9], side, b[5].r * .62f, 17*f->scale, f->phase, fin, ink, false);
    }
    for (int j = 0; j < 15; ++j) {
        aq_joint a = b[j], d = b[j + 1];
        if (ink) {
            for (int k = -3; k <= 3; k++) {
                float t = k / 3.0f;
                aq_line(c, aq_side(a, t), aq_side(d, t), k % 3 == 0 ? 1.4f : 1, color,
                        abs(k) == 3 ? 248 : 122);
            }
            if (j > 3 && j < 12) {
                if (form == 1) aq_dot(c, a.p, 2.4f, color, 222);
                else aq_line(c, aq_side(a, -.9f), aq_side(d, .9f), 1, color, 122);
                if (form == 2) aq_line(c, aq_side(a, .9f), aq_side(d, -.9f), 1, color, 170);
            }
            continue;
        }
        if (moon) {
            uint16_t wash = form == 2 ? milk : dark;
            if (j >= 1 && j <= 3 && form != 1) wash = mp_rgb565(0xcd4438);
            for (int side = -1; side <= 1; side += 2) {
                aq_pt l = aq_side(a, side), r = aq_side(d, side);
                aq_tri(c, a.p, d.p, l, wash, 239);
                aq_tri(c, d.p, r, l, wash, 218);
                aq_line(c, l, r, 1, dark, 163);
            }
            if (j > 3 && j < 11) aq_line(c, a.p, d.p, 1.4f, mp_rgb565(0xffc46a), 190);
            continue;
        }
        /* Irregular saddles of pigment over a shaded cross section. */
        for (int k = -4; k < 4; ++k) {
            float t = k * .25f, u = t + .25f;
            float mark = mp_sinf(j * 1.12f + hue * 5 + t * 1.8f) + .46f * mp_cosf(j * .72f - t * 4 + hue);
            float edge = mp_clampf((mark + .26f) * 1.55f, 0, 1);
            uint16_t paint = hue == 1 ? color : mp_blend565(milk, color, (int)(255 * edge));
            if ((hue == 0 || hue == 4) && mark < -.64f) paint = dark;
            if (deep) paint = mp_blend565(mp_rgb565(0x080a29), color, 32 + abs(k) * 15);
            int shadow = (int)(t * t * 73 + (k + 4) * 6);
            uint16_t col = mp_blend565(paint, dark, shadow);
            if (k == -1) col = mp_blend565(col, milk, deep ? 9 : 44);
            aq_pt l = aq_side(a, t), r = aq_side(a, u), x = aq_side(d, t), y = aq_side(d, u);
            aq_tri(c, l, r, x, col, 255);
            aq_tri(c, r, x, y, col, 255);
        }
        if (deep) {
            int top = f->face > 0 ? -1 : 1;
            aq_line(c, aq_side(a, top), aq_side(d, top), 1.5f, color, 208);
            if (j > 2 && (form == 0 || j % 2))
                aq_lantern(c, aq_side(a, top * -.5f), form ? 1.76f : 1.22f, color);
            if (form == 2 && j >= 4 && j <= 10)
                aq_tri(c, aq_side(a, top), aq_side(d, top), aq_side(d, top * 1.9f), color, 154);
            if (form == 1 && j >= 4 && j <= 9)
                aq_line(c, aq_side(a, top), aq_side(d, -top * .3f), 1.5f, color, 159);
        } else if (j >= 4 && j < 12) {
            for (int k = -2; k <= 2; ++k)
                aq_dot(c, aq_side(a, k * .32f), 1.18f, milk, 102);
            aq_line(c, aq_side(a, -.29f), aq_side(d, -.29f), 1.4f, milk, 106);
        }
    }
    if (deep && id == 4) {
        aq_pt prev = aq_side(b[4], f->face > 0 ? -1 : 1);
        for (int i = 1; i <= 12; ++i) {
            float u = i / 12.0f;
            aq_pt p = {f->x + (f->face > 0 ? 1 : -1) * (4 + u * 43)*f->scale, f->y - b[4].r - 27*f->scale * mp_sinf(u * 2.55f)};
            aq_line(c, prev, p, 1.4f, color, 224);
            prev = p;
        }
        aq_lantern(c, prev, 4.2f, mp_rgb565(0xffce7b));
    }
    for (int side = -1; side <= 1; side += 2) {
        if (deep && side != (f->face > 0 ? -1 : 1)) continue;
        aq_pt eye = aq_side(b[2], side * (deep ? .42f : .81f));
        aq_dot(c, eye, deep ? 4 : 2.6f, deep ? color : milk, 255);
        aq_dot(c, eye, deep ? 2.9f : 1.95f, dark, 255);
        aq_dot(c, aq_offset(eye, -.5f, -.8f), .8f, MP_C_WHITE, 255);
    }
    if (!deep) {
        aq_line(c, aq_side(b[3], -.94f), b[4].p, 1, ink ? color : dark, 155);
        aq_line(c, aq_side(b[3], .94f), b[4].p, 1, ink ? color : dark, 155);
    }
}

static void aq_medusa(mp_canvas_t *c, const aq_swimmer_t *f, int variant)
{
    aq_pt p = {f->x, f->y};
    float beat = mp_sinf(f->phase), w = 32 + 5 * beat, h = 30 - 4 * beat;
    uint16_t rim = mp_rgb565(variant == 1 ? 0xffb47d : variant == 2 ? 0x99ffbe : 0xa9faff);
    uint16_t rose = mp_rgb565(variant == 1 ? 0xff5289 : variant == 2 ? 0x83bbff : 0xff9cf8);
    w += variant == 1 ? 7 : variant == 2 ? -6 : 0;
    h += variant == 1 ? -6 : variant == 2 ? 9 : 0;
    w *= f->scale;
    h *= f->scale;
    for (int j = -5; j <= 5; ++j) {
        aq_pt prev = aq_offset(p, j * 4*f->scale, 0);
        for (int i = 1; i <= 18; ++i) {
            float t = i / 18.0f;
            float x = j * (4 - t) + t * 11 * mp_sinf(7 * t - 1.6f * f->phase + j * .35f);
            aq_pt q = aq_offset(p, x*f->scale, t*f->scale * (84 - abs(j) * 9 + (j % 3) * 6));
            aq_line(c, prev, q, j % 3 ? 1 : 2, j % 2 ? rim : rose, 182 - i * 8);
            prev = q;
        }
    }
    for (int j = 0; j < 4; ++j) {
        aq_pt prev = {0};
        for (int i = 0; i <= 32; ++i) {
            float a = i * AQ_PI_F / 32;
            aq_pt q = aq_offset(p, w * mp_cosf(a), -h * mp_sinf(a) + 4 + j * 2 + mp_sinf(12 * a) * j);
            if (i) {
                aq_tri(c, p, prev, q, rim, 17);
                aq_line(c, prev, q, j ? 1 : 1.8f, rim, j ? 103 : 243);
            }
            prev = q;
        }
    }
    for (int j = -3; j <= 3; ++j) {
        aq_pt q = aq_offset(p, j * w * .29f, 5 + 3 * mp_cosf(j + f->phase));
        aq_line(c, aq_offset(p, 0, -h + 7), q, 1.5f, rim, 98);
        aq_lantern(c, q, 1.75f, rose);
    }
}

/* Two reef morphs keep their original species silhouettes and touch targets. */
static void aq_reef_fish(mp_canvas_t *c, const aq_state_t *s, const aq_swimmer_t *f)
{
    bool veil = s->variant == 1;
    float sc = f->scale * (veil ? 1.42f : s->variant ? 1.78f : 1.6f);
    float dx = (f->face * .76f + (f->face >= 0 ? .24f : -.24f)) * sc;
    uint16_t accent = mp_rgb565(veil ? 0xffedaf : 0x65fff2);
    aq_pt center = {f->x, f->y};
    if (f->species == AQ_SP_JELLY && s->variant) {
        aq_medusa(c, f, s->variant);
        return;
    }
    if (veil && f->species != AQ_SP_PUFFER) {
        for (int side = -1; side <= 1; side += 2) {
            aq_pt prev = center;
            for (int j = 1; j <= 8; ++j) {
                float t = j / 8.0f;
                aq_pt q = aq_offset(center, -dx * 36 * t, sc * t * (side * 16 + 5 * mp_sinf(f->phase - 4 * t)));
                aq_tri(c, prev, q, aq_offset(center, -dx * 19, 0), accent, 108);
                aq_line(c, prev, q, 2, accent, 215);
                prev = q;
            }
        }
    }
    aq_draw_species(c, f->species, f->x, f->y, f->face, sc, f->phase, f->puff, s->theme);
    if (!s->variant) return;
    if (f->species == AQ_SP_KOI) center.y += mp_sinf(f->phase - 1.1f) * sc * 2;
    for (int j = 0; j < 3; ++j) {
        aq_pt p = aq_offset(center, -dx * (1 + j * 3), 0);
        if (veil) {
            aq_line(c, aq_offset(p, dx, -sc * 5), aq_offset(p, -dx, sc * 4), 2.2f, accent, 195);
        } else {
            for (int k = -1; k <= 1; ++k)
                aq_dot(c, aq_offset(p, 0, k * sc * 3), 1.8f, accent, 234);
        }
    }
}

static void aq_scene(mp_canvas_t *c, aq_state_t *s)
{
    aq_water(c, s);
    for (int i = 0; i+5 < s->population; ++i) {
        float size = .30f + aq_size(s,i+5);
        const aq_tetra_t *t = &s->tetras[i];
        if (s->style == AQ_REEF) {
            draw_neon_tetra(c, t->x, t->y, t->face, size, t->phase, s->theme);
            continue;
        }
        float a = mp_atan2f(t->vy, t->vx);
        aq_pt p = {t->x, t->y}, tail = aq_polar(p, a, -12*size);
        uint16_t col = mp_rgb565(s->style == AQ_DEEP ? 0x64f8ff : s->style == AQ_MOON ? 0x142537 :
                                 s->variant == 1 ? 0xffaddd : s->variant == 2 ? 0x96fff5 : 0xffde9b);
        for (int side = -1; side <= 1; side += 2) {
            aq_tri(c, aq_polar(p, a, 8*size), aq_polar(p, a + side * 1.57f, 3*size), tail, col, side > 0 ? 122 : 229);
            aq_tri(c, tail, aq_polar(tail, a, -5*size),
                   aq_polar(tail, a + side * .65f + .24f * mp_sinf(t->phase), -7*size), col, 188);
        }
        if (s->style == AQ_DEEP) aq_lantern(c, p, 1.5f, col);
    }
    static const int order[] = {3, 4, 1, 0, 2};
    for (int k = 0; k < 5; ++k) {
        int i = order[k];
        if (i >= s->population) continue;
        const aq_swimmer_t *f = &s->heroes[i];
        if (s->style == AQ_DEEP && i == 3)
            aq_medusa(c, f, s->variant);
        else if (s->style == AQ_REEF)
            aq_reef_fish(c, s, f);
        else
            aq_swim(c, f, i, s->style, s->variant);
    }
}
