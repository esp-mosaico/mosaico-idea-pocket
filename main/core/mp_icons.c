// SPDX-License-Identifier: Apache-2.0
/**
 * Studio-grade Mosaico Pocket launcher icons (36 baked 16-color RGB565 4-bit
 * RLE sprites derived 1:1 from official mosaico-ui 236x236 app-icons +
 * matching Braun/TE studio-generated icons) + crisp system chrome icons.
 */
#include "mp_icons.h"
#include "mp_assets.h"
#include "mp_theme.h"

#include <stddef.h>

#include "mp_icons_data.inc"

static uint8_t *s_icon_rle = NULL;
static bool s_icon_rle_failed = false;

static bool icon_rle_ensure(void)
{
    if (s_icon_rle) return true;
    if (s_icon_rle_failed) return false;
    uint8_t *buf = (uint8_t *)mp_asset_alloc_psram(MP_ICON_RLE_RAW_LEN);
    if (!buf) return false;
    if (!mp_zlib_inflate(k_mp_icon_rle_z, sizeof(k_mp_icon_rle_z),
                         buf, MP_ICON_RLE_RAW_LEN, MP_ICON_RLE_ADLER32)) {
        mp_asset_free(buf);
        s_icon_rle_failed = true;
        return false;
    }
    s_icon_rle = buf;
    return true;
}

void mp_icons_deinit(void)
{
    mp_asset_free(s_icon_rle);
    s_icon_rle = NULL;
    s_icon_rle_failed = false;
}

/* Zero-BSS, 86-byte-stack streaming 4-bit RLE icon decoder & blitter.
 * Decodes one source scanline (86 B) at a time directly into the framebuffer,
 * keeping FreeRTOS task stack (<256 B) and static SRAM (0 B) rock-solid. */
typedef struct {
    uint32_t idx;
    uint32_t end;
    uint8_t mode;       /* 0 = fetch next tag, 1 = zero run, 2 = solid run, 3 = literal run */
    uint8_t rem;        /* remaining pixels in current run */
    uint8_t col;        /* color index for mode 2 */
    uint8_t lit_pos;    /* nibble offset inside literal run */
    uint32_t lit_base;  /* byte offset where current literal run starts */
} icon_rle_stream_t;

static void icon_stream_init(icon_rle_stream_t *st, int id)
{
    st->idx = k_mp_icon_off[id];
    st->end = k_mp_icon_off[id + 1];
    st->mode = 0u;
    st->rem = 0u;
    st->col = 0u;
    st->lit_pos = 0u;
    st->lit_base = 0u;
}

static void icon_stream_row(icon_rle_stream_t *st, uint8_t row[MP_ICON_SPR_W])
{
    const uint8_t *rle = s_icon_rle;
    int x = 0;
    if (!rle) {
        while (x < MP_ICON_SPR_W) row[x++] = 0u;
        return;
    }
    while (x < MP_ICON_SPR_W) {
        if (st->rem == 0u) {
            if (st->idx >= st->end) {
                while (x < MP_ICON_SPR_W) row[x++] = 0u;
                return;
            }
            uint8_t tag = rle[st->idx++];
            if (tag & 0x80u) {
                st->mode = 1u;
                st->rem = (uint8_t)((tag & 0x7Fu) + 1u);
            } else if (tag & 0x40u) {
                if (st->idx >= st->end) { while (x < MP_ICON_SPR_W) row[x++] = 0u; return; }
                st->mode = 2u;
                st->rem = (uint8_t)((tag & 0x3Fu) + 3u);
                st->col = (uint8_t)(rle[st->idx++] & 0x0Fu);
            } else {
                uint8_t cnt = (uint8_t)((tag & 0x3Fu) + 1u);
                uint32_t bytes = ((uint32_t)cnt + 1u) >> 1;
                if (st->idx + bytes > st->end) { while (x < MP_ICON_SPR_W) row[x++] = 0u; return; }
                st->mode = 3u;
                st->rem = cnt;
                st->lit_base = st->idx;
                st->lit_pos = 0u;
                st->idx += bytes;
            }
        }
        int take = MP_ICON_SPR_W - x;
        if (take > (int)st->rem) take = (int)st->rem;
        if (st->mode == 1u) {
            for (int k = 0; k < take; ++k) row[x++] = 0u;
        } else if (st->mode == 2u) {
            uint8_t col = st->col;
            for (int k = 0; k < take; ++k) row[x++] = col;
        } else {
            for (int k = 0; k < take; ++k) {
                uint8_t lp = st->lit_pos++;
                uint8_t b = rle[st->lit_base + (lp >> 1)];
                row[x++] = (uint8_t)((lp & 1u) ? (b & 0x0Fu) : (b >> 4));
            }
        }
        st->rem = (uint8_t)(st->rem - (uint8_t)take);
    }
}

static inline uint16_t darken_pressed_565(uint16_t c)
{
    uint32_t r = ((c >> 11) & 0x1Fu);
    uint32_t g = ((c >> 5) & 0x3Fu);
    uint32_t b = (c & 0x1Fu);
    r = (r * 226u) >> 8;
    g = (g * 226u) >> 8;
    b = (b * 226u) >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void model_icon(mp_canvas_t *c, mp_icon_id_t id, int x, int y, float s, uint16_t disc)
{
    uint16_t ink = MP_C_CARD;
    if (id == MP_ICO_CUBE) {
        /* Subdivide the three visible parallelograms in their own bases. */
        const int basis[][4] = {{-33,-16,33,-16}, {-33,-16,0,36}, {33,-16,0,36}};
        const uint16_t color[] = {MP_C_ORANGE, ink, MP_COLOR565(0x307ae5)};
        for (int f = 0; f < 3; ++f) {
            for (int i = 0; i < 9; ++i) {
                float px[4], py[4];
                for (int k = 0; k < 4; ++k) {
                    float a = (i % 3 + (k == 1 || k == 2 ? .92f : .08f)) / 3.f;
                    float b = (i / 3 + (k >= 2 ? .92f : .08f)) / 3.f;
                    px[k] = x + s * (a * basis[f][0] + b * basis[f][2]);
                    py[k] = y + s * (a * basis[f][1] + b * basis[f][3] - 2);
                }
                mp_gfx_fill_tri(c, px[0], py[0], px[1], py[1], px[2], py[2], color[f], 255);
                mp_gfx_fill_tri(c, px[0], py[0], px[3], py[3], px[2], py[2], color[f], 255);
            }
        }
        return;
    }
    /* Low coupe silhouette, split glazing, rear wing and two machined hubs. */
    mp_gfx_line(c, x-36*s, y-13*s, x-22*s, y-12*s, 4*s, ink, 255);
    mp_gfx_line(c, x-31*s, y-12*s, x-28*s, y-4*s, 4*s, ink, 255);
    mp_gfx_fill_tri(c, x-30*s, y, x-10*s, y-18*s, x+7*s, y-18*s, ink, 255);
    mp_gfx_fill_tri(c, x-30*s, y, x+7*s, y-18*s, x+31*s, y, ink, 255);
    mp_gfx_line(c, x-6*s, y-17*s, x-8*s, y-5*s, 2.8f*s, disc, 255);
    mp_gfx_fill_round_rect(c, x-37*s, y-6*s, 76*s, 20*s, 7*s, MP_C_ORANGE);
    mp_gfx_line(c, x-29*s, y+13*s, x+32*s, y+13*s, 3*s, ink, 255);
    mp_gfx_line(c, x+29*s, y-1*s, x+36*s, y+1*s, 3*s, disc, 255);
    for (int i = -1; i <= 1; i += 2) {
        int cx = x + i * 23*s;
        mp_gfx_fill_circle(c, cx, y+12*s, 11*s, disc, 255);
        mp_gfx_fill_circle(c, cx, y+12*s, 9.5f*s, ink, 255);
        mp_gfx_fill_circle(c, cx, y+12*s, 4*s, disc, 255);
    }
}

static void extra_icon(mp_canvas_t *c, mp_icon_id_t id, int x, int y, float s, uint16_t disc, bool pressed)
{
    uint16_t ink = mp_rgb565_rgb(0x19, 0x18, 0x17);
    uint16_t acc = pressed ? darken_pressed_565(MP_C_ORANGE) : MP_C_ORANGE;
    if (id == MP_ICO_BADGE) {
        /* ID badge card with orange lanyard clip, avatar dot and tiny QR corner. */
        mp_gfx_fill_round_rect(c, (int)(x - 10*s), (int)(y - 35*s), (int)(20*s), (int)(12*s), (int)(4*s), acc);
        mp_gfx_fill_round_rect(c, (int)(x - 27*s), (int)(y - 26*s), (int)(54*s), (int)(60*s), (int)(9*s), ink);
        mp_gfx_fill_round_rect(c, (int)(x - 21*s), (int)(y - 16*s), (int)(42*s), (int)(44*s), (int)(5*s), disc);
        mp_gfx_fill_round_rect(c, (int)(x - 6*s), (int)(y - 31*s), (int)(12*s), (int)(4*s), (int)(2*s), disc);
        mp_gfx_fill_circle(c, x - 9*s, y - 4*s, 6.5f*s, acc, 255);
        mp_gfx_fill_round_rect(c, (int)(x - 16*s), (int)(y + 4*s), (int)(14*s), (int)(6*s), (int)(3*s), acc);
        mp_gfx_fill_round_rect(c, (int)(x + 2*s), (int)(y - 8*s), (int)(15*s), (int)(4*s), (int)(2*s), ink);
        mp_gfx_fill_round_rect(c, (int)(x + 2*s), (int)(y), (int)(12*s), (int)(4*s), (int)(2*s), ink);
        mp_gfx_fill_round_rect(c, (int)(x - 16*s), (int)(y + 15*s), (int)(19*s), (int)(4*s), (int)(2*s), ink);
        mp_gfx_fill_round_rect(c, (int)(x + 7*s), (int)(y + 12*s), (int)(10*s), (int)(10*s), (int)(2*s), ink);
        mp_gfx_fill_rect(c, (int)(x + 10*s), (int)(y + 15*s), (int)(4*s), (int)(4*s), acc);
    } else if (id == MP_ICO_RADIO) {
        /* Braun-style portable radio with orange antenna, speaker grille and dial. */
        mp_gfx_line(c, x - 20*s, y - 16*s, x + 22*s, y - 34*s, 4.2f*s, acc, 255);
        mp_gfx_fill_circle(c, x + 22*s, y - 34*s, 3.6f*s, acc, 255);
        mp_gfx_fill_round_rect(c, (int)(x - 32*s), (int)(y - 17*s), (int)(64*s), (int)(44*s), (int)(10*s), ink);
        mp_gfx_fill_circle(c, x - 12*s, y + 6*s, 14*s, disc, 255);
        mp_gfx_fill_circle(c, x - 12*s, y + 6*s, 9*s, acc, 255);
        mp_gfx_fill_circle(c, x - 12*s, y + 6*s, 3.5f*s, ink, 255);
        mp_gfx_fill_round_rect(c, (int)(x + 7*s), (int)(y - 9*s), (int)(19*s), (int)(10*s), (int)(3*s), disc);
        mp_gfx_fill_rect(c, (int)(x + 17*s), (int)(y - 9*s), (int)(3*s), (int)(10*s), acc);
        mp_gfx_fill_circle(c, x + 12*s, y + 12*s, 4.5f*s, disc, 255);
        mp_gfx_fill_circle(c, x + 23*s, y + 12*s, 4.5f*s, disc, 255);
    } else if (id == MP_ICO_UNDERCOVER) {
        /* Detective fedora with orange band and dark mystery sunglasses. */
        mp_gfx_fill_round_rect(c, (int)(x - 19*s), (int)(y - 31*s), (int)(38*s), (int)(22*s), (int)(8*s), ink);
        mp_gfx_fill_rect(c, (int)(x - 19*s), (int)(y - 15*s), (int)(38*s), (int)(6*s), acc);
        mp_gfx_fill_round_rect(c, (int)(x - 35*s), (int)(y - 10*s), (int)(70*s), (int)(9*s), (int)(4*s), ink);
        mp_gfx_fill_circle(c, x - 15*s, y + 14*s, 11.5f*s, ink, 255);
        mp_gfx_fill_circle(c, x + 15*s, y + 14*s, 11.5f*s, ink, 255);
        mp_gfx_fill_round_rect(c, (int)(x - 6*s), (int)(y + 10*s), (int)(12*s), (int)(5*s), (int)(2*s), ink);
        mp_gfx_line(c, x - 20*s, y + 10*s, x - 11*s, y + 10*s, 2.5f*s, disc, 220);
        mp_gfx_line(c, x + 10*s, y + 10*s, x + 19*s, y + 10*s, 2.5f*s, acc, 255);
    } else if (id == MP_ICO_NETTEST) {
        /* Speedometer gauge arc with orange active sweep and needle (0 deg = up). */
        mp_gfx_arc(c, (float)x, (float)y + 4*s, 28*s, 6.5f*s, -125.f, 250.f, ink, 255);
        mp_gfx_arc(c, (float)x, (float)y + 4*s, 28*s, 6.5f*s, -10.f, 135.f, acc, 255);
        mp_gfx_line(c, (float)x, (float)y + 4*s, x + 17*s, y - 13*s, 5.f*s, acc, 255);
        mp_gfx_fill_circle(c, (float)x, (float)y + 4*s, 6.5f*s, ink, 255);
        mp_gfx_fill_circle(c, (float)x, (float)y + 4*s, 2.6f*s, disc, 255);
        mp_gfx_fill_round_rect(c, (int)(x - 14*s), (int)(y + 21*s), (int)(28*s), (int)(5*s), (int)(2*s), ink);
    } else if (id == MP_ICO_NETEASE) {
        /* NetEase crimson vinyl disc with dark center label and white eighth-note. */
        uint16_t red = pressed ? darken_pressed_565(mp_rgb565(0xDC2626u)) : mp_rgb565(0xDC2626u);
        mp_gfx_fill_circle(c, (float)x, (float)y, 34*s, red, 255);
        mp_gfx_arc(c, (float)x, (float)y, 26*s, 2.2f*s, -135.f, 270.f, disc, 120);
        mp_gfx_fill_circle(c, (float)x, (float)y, 13*s, ink, 255);
        mp_gfx_fill_circle(c, (float)x - 4*s, (float)y + 12*s, 8.5f*s, disc, 255);
        mp_gfx_line(c, (float)x + 3*s, (float)y + 11*s, (float)x + 3*s, (float)y - 18*s, 5.f*s, disc, 255);
        mp_gfx_line(c, (float)x + 2*s, (float)y - 17*s, (float)x + 17*s, (float)y - 11*s, 5.f*s, disc, 255);
    }
}

/* Vibe's eight teeth and orange hub, scaled to the Pocket launcher.
 * Fold each octant onto the nearest tooth to keep the bevels symmetric. */
static void settings_mark(mp_canvas_t *c, int cx, int cy, float scale,
                          uint16_t ink, uint16_t paper, uint16_t accent)
{
    const float outer = 36.f * scale, corner = 3.2f * scale;
    int radius = mp_iceilf(outer + 1);
    mp_gfx_fill_circle(c, cx, cy, 28.f * scale, ink, 255);
    for (int y = -radius; y < radius; ++y) {
        for (int x = -radius; x < radius; ++x) {
            float a = __builtin_fabsf(x + .5f), b = __builtin_fabsf(y + .5f);
            float u = a > b ? a : b, v = a > b ? b : a;
            if (v > u * .414214f) {
                u = (a + b) * .707107f;
                v = __builtin_fabsf(a - b) * .707107f;
            }
            if (u < 24.f * scale || v > 9.f * scale + 1.f) continue;
            float dx = u - outer + corner;
            float dy = v - (7.4f * scale + .13f * (outer - u)) + corner;
            float edge = (dx > 0 && dy > 0 ? mp_sqrtf(dx * dx + dy * dy) :
                          dx > dy ? dx : dy) - corner;
            if (edge < .5f)
                mp_gfx_pixel(c, cx + x, cy + y, ink, edge <= -.5f ? 255 : (uint8_t)((.5f - edge) * 255));
        }
    }
    mp_gfx_fill_circle(c, cx, cy, 18.f * scale, paper, 255);
    mp_gfx_fill_circle(c, cx, cy, 13.f * scale, accent, 255);
    mp_gfx_fill_circle(c, cx, cy, 6.8f * scale, paper, 255);
}

static bool s_icons_christmas = false;

void mp_icons_set_christmas(bool enabled)
{
    s_icons_christmas = enabled;
}

static void cubic_bez(float x0, float y0, float x1, float y1,
                      float x2, float y2, float x3, float y3,
                      float t, float *ox, float *oy)
{
    float u = 1.0f - t;
    float u2 = u * u;
    float t2 = t * t;
    float b0 = u2 * u;
    float b1 = 3.0f * u2 * t;
    float b2 = 3.0f * u * t2;
    float b3 = t2 * t;
    *ox = b0 * x0 + b1 * x1 + b2 * x2 + b3 * x3;
    *oy = b0 * y0 + b1 * y1 + b2 * y2 + b3 * y3;
}

static void draw_santa_hat(mp_canvas_t *c, int cx, int cy, int diameter, bool pressed)
{
    if (!c || !c->pixels || diameter < 28) return;
    const float r = (float)diameter * 0.5f;
    const float fx = (float)cx;
    const float fy = (float)cy;
    float rim_pad = 0.020f * r;
    if (rim_pad < 1.0f) rim_pad = 1.0f;

    uint16_t red_hi = mp_rgb565_rgb(0xF4, 0x4A, 0x3E);
    uint16_t red_mid = mp_rgb565_rgb(0xDA, 0x22, 0x24);
    uint16_t red_dark = mp_rgb565_rgb(0xA4, 0x15, 0x19);
    uint16_t fur_rim = mp_rgb565_rgb(0xBC, 0xC4, 0xD0);
    uint16_t fur_fill = mp_rgb565_rgb(0xFC, 0xFC, 0xFF);
    const uint16_t shadow = mp_rgb565_rgb(0x16, 0x18, 0x1E);
    if (pressed) {
        red_hi = darken_pressed_565(red_hi);
        red_mid = darken_pressed_565(red_mid);
        red_dark = darken_pressed_565(red_dark);
        fur_rim = darken_pressed_565(fur_rim);
        fur_fill = darken_pressed_565(fur_fill);
    }

    /* Soft contact shadow on the white medallion disc so the white fur brim reads cleanly. */
    float puff_x[7], puff_y[7], puff_r[7];
    for (int i = 0; i < 7; ++i) {
        float t = (float)i / 6.0f;
        float s = t * 2.0f - 1.0f;
        float arch = (1.0f - s * s) * 0.044f;
        puff_x[i] = fx + (-0.07f + t * 0.86f + arch * 0.50f) * r;
        puff_y[i] = fy + (-1.02f + t * 0.50f - arch * 0.86f) * r;
        puff_r[i] = r * (0.095f + (1.0f - s * s) * 0.018f);
        mp_gfx_fill_circle(c, puff_x[i] - 0.048f * r, puff_y[i] + 0.075f * r, puff_r[i] * 0.96f, shadow, 52u);
        mp_gfx_fill_circle(c, puff_x[i] - 0.075f * r, puff_y[i] + 0.115f * r, puff_r[i] * 0.92f, shadow, 22u);
    }
    const float pom_x = fx + 0.96f * r;
    const float pom_y = fy - 0.72f * r;
    const float pom_r = 0.124f * r;
    mp_gfx_fill_circle(c, pom_x - 0.025f * r, pom_y + 0.045f * r, pom_r * 1.02f, shadow, 52u);

    /* Smooth cubic-Bezier arch staying <= 1.25*r above cy so Hero card, headers & list rows stay clear. */
    float ax[11], ay[11];
    for (int i = 0; i <= 10; ++i) {
        cubic_bez(fx - 0.01f * r, fy - 1.01f * r,
                  fx + 0.34f * r, fy - 1.42f * r,
                  fx + 0.86f * r, fy - 1.28f * r,
                  fx + 0.98f * r, fy - 0.75f * r,
                  (float)i * 0.1f, &ax[i], &ay[i]);
    }
    const float an_x = fx + 0.37f * r, an_y = fy - 0.81f * r;
    const float in_x = fx + 0.63f * r, in_y = fy - 0.84f * r;
    const float br_x = fx + 0.72f * r, br_y = fy - 0.58f * r;
    for (int i = 0; i < 6; ++i) {
        mp_gfx_fill_tri(c, an_x, an_y, ax[i], ay[i], ax[i + 1], ay[i + 1], red_mid, 255u);
    }
    mp_gfx_fill_tri(c, an_x, an_y, ax[6], ay[6], in_x, in_y, red_mid, 255u);
    mp_gfx_fill_tri(c, an_x, an_y, in_x, in_y, br_x, br_y, red_mid, 255u);
    mp_gfx_fill_tri(c, fx + 0.49f * r, fy - 0.74f * r, in_x, in_y, br_x, br_y, red_dark, 255u);

    /* Subtle lit highlight ribbon tucked along the upper-left curve. */
    float hx_prev = ax[1] + (an_x - ax[1]) * 0.28f;
    float hy_prev = ay[1] + (an_y - ay[1]) * 0.28f;
    float ix_prev = ax[1] + (an_x - ax[1]) * 0.50f;
    float iy_prev = ay[1] + (an_y - ay[1]) * 0.50f;
    for (int i = 2; i <= 5; ++i) {
        float w_out = (i == 3 || i == 4) ? 0.16f : 0.26f;
        float w_in = (i == 3 || i == 4) ? 0.46f : 0.50f;
        float hx = ax[i] + (an_x - ax[i]) * w_out;
        float hy = ay[i] + (an_y - ay[i]) * w_out;
        float ix = ax[i] + (an_x - ax[i]) * w_in;
        float iy = ay[i] + (an_y - ay[i]) * w_in;
        mp_gfx_fill_tri(c, hx_prev, hy_prev, hx, hy, ix, iy, red_hi, 150u);
        mp_gfx_fill_tri(c, hx_prev, hy_prev, ix, iy, ix_prev, iy_prev, red_hi, 150u);
        hx_prev = hx; hy_prev = hy;
        ix_prev = ix; iy_prev = iy;
    }

    /* Smooth folded drooping tail in deeper crimson. */
    float qx[6], qy[6];
    const float q0x = fx + 0.61f * r, q0y = fy - 0.84f * r;
    const float q1x = fx + 0.77f * r, q1y = fy - 0.93f * r;
    const float q2x = fx + 0.86f * r, q2y = fy - 0.74f * r;
    for (int i = 0; i <= 5; ++i) {
        float t = (float)i * 0.2f;
        float u = 1.0f - t;
        qx[i] = u * u * q0x + 2.0f * u * t * q1x + t * t * q2x;
        qy[i] = u * u * q0y + 2.0f * u * t * q1y + t * t * q2y;
    }
    for (int i = 0; i < 5; ++i) {
        mp_gfx_fill_tri(c, ax[5 + i], ay[5 + i], ax[6 + i], ay[6 + i], qx[i + 1], qy[i + 1], red_dark, 255u);
        mp_gfx_fill_tri(c, ax[5 + i], ay[5 + i], qx[i + 1], qy[i + 1], qx[i], qy[i], red_dark, 255u);
    }

    /* Fluffy white fur brim with cool-gray contour. */
    for (int i = 0; i < 7; ++i) {
        mp_gfx_fill_circle(c, puff_x[i], puff_y[i], puff_r[i] + rim_pad, fur_rim, 255u);
    }
    for (int i = 0; i < 7; ++i) {
        mp_gfx_fill_circle(c, puff_x[i], puff_y[i], puff_r[i], fur_fill, 255u);
    }

    /* Drooping white pom-pom. */
    mp_gfx_fill_circle(c, pom_x + 0.01f * r, pom_y + 0.015f * r, pom_r + rim_pad, fur_rim, 255u);
    mp_gfx_fill_circle(c, pom_x, pom_y, pom_r, fur_fill, 255u);
}

void mp_icon_draw_santa_hat(mp_canvas_t *c, int cx, int cy, int diameter)
{
    draw_santa_hat(c, cx, cy, diameter, false);
}

static void draw_medallion_base(mp_canvas_t *c, mp_icon_id_t id, int cx, int cy, int diameter, bool pressed)
{
    if (!c || !c->pixels || diameter <= 0) return;
    int idx = ((int)id >= 0 && (int)id < MP_ICO_COUNT) ? (int)id : (int)MP_ICO_SETTINGS;

    int d = pressed ? (diameter * 93) / 100 : diameter;
    float r = (float)d * 0.5f;
    /* Official mosaico-ui off-white #FCFCFF circular disc (softly dimmed when pressed) */
    uint16_t disc = pressed ? mp_rgb565_rgb(0xDD, 0xDF, 0xE4) : mp_rgb565_rgb(0xFC, 0xFC, 0xFF);
    mp_gfx_fill_circle(c, (float)cx, (float)cy, r, disc, 255u);
    if (id == MP_ICO_SETTINGS) {
        const uint16_t ink = mp_rgb565_rgb(0x19, 0x18, 0x17);
        settings_mark(c, cx, cy, d / 118.f, ink, disc, pressed ? darken_pressed_565(MP_C_ORANGE) : MP_C_ORANGE);
        return;
    }
    if (id == MP_ICO_CUBE || id == MP_ICO_SUPERCAR) {
        model_icon(c, id, cx, cy, d / 118.f, disc);
        return;
    }
    if (id >= MP_ICO_BADGE && id < MP_ICO_COUNT) {
        extra_icon(c, id, cx, cy, d / 118.f, disc, pressed);
        return;
    }

    if (!icon_rle_ensure()) return;

    uint16_t pal[16];
    for (int i = 0; i < 16; ++i) {
        pal[i] = pressed ? darken_pressed_565(k_mp_icon_pal[idx][i]) : k_mp_icon_pal[idx][i];
    }

    int clip_x0 = c->clip.x0;
    int clip_y0 = c->clip.y0;
    int clip_x1 = c->clip.x1;
    int clip_y1 = c->clip.y1;
    if (clip_x0 < 0) clip_x0 = 0;
    if (clip_y0 < 0) clip_y0 = 0;
    if (clip_x1 > c->width) clip_x1 = c->width;
    if (clip_y1 > c->height) clip_y1 = c->height;

    icon_rle_stream_t st;
    icon_stream_init(&st, idx);
    uint8_t src_row[MP_ICON_SPR_W];

    if (d == 118) {
        /* Fast exact 1:1 native scanline blit centered at (cx, cy) */
        int ox = cx - (MP_ICON_SPR_W / 2);
        int oy = cy - (MP_ICON_SPR_H / 2);
        int sy0 = (clip_y0 > oy) ? (clip_y0 - oy) : 0;
        int sy1 = (clip_y1 < oy + MP_ICON_SPR_H) ? (clip_y1 - oy) : MP_ICON_SPR_H;
        int sx0 = (clip_x0 > ox) ? (clip_x0 - ox) : 0;
        int sx1 = (clip_x1 < ox + MP_ICON_SPR_W) ? (clip_x1 - ox) : MP_ICON_SPR_W;
        if (sy0 >= sy1 || sx0 >= sx1) return;
        for (int sy = 0; sy < sy1; ++sy) {
            icon_stream_row(&st, src_row);
            if (sy < sy0) continue;
            uint16_t *dst_line = c->pixels + (size_t)(oy + sy) * (size_t)c->width;
            for (int sx = sx0; sx < sx1; ++sx) {
                uint8_t pi = src_row[sx];
                if (pi != 0u) dst_line[ox + sx] = pal[pi];
            }
        }
        return;
    }

    /* Clean proportional scanline blit for pressed (109px), Quick Switcher (76px), List View (62px) */
    int dst_w = (MP_ICON_SPR_W * d + 59) / 118;
    int dst_h = (MP_ICON_SPR_H * d + 59) / 118;
    if (dst_w < 8) dst_w = 8;
    if (dst_h < 8) dst_h = 8;
    int ox = cx - (dst_w / 2);
    int oy = cy - (dst_h / 2);

    int dy0 = (clip_y0 > oy) ? (clip_y0 - oy) : 0;
    int dy1 = (clip_y1 < oy + dst_h) ? (clip_y1 - oy) : dst_h;
    int dx0 = (clip_x0 > ox) ? (clip_x0 - ox) : 0;
    int dx1 = (clip_x1 < ox + dst_w) ? (clip_x1 - ox) : dst_w;
    if (dy0 >= dy1 || dx0 >= dx1) return;

    uint32_t step_x = (dst_w <= 2048)
        ? ((((uint32_t)MP_ICON_SPR_W << 16) + (uint32_t)dst_w - 1u) / (uint32_t)dst_w)
        : (((uint32_t)MP_ICON_SPR_W << 16) / (uint32_t)dst_w);
    uint32_t sx_start = (uint32_t)dx0 * step_x;

    int cur_sy = -1;
    for (int dy = dy0; dy < dy1; ++dy) {
        int want_sy = (dy * MP_ICON_SPR_H) / dst_h;
        while (cur_sy < want_sy) {
            icon_stream_row(&st, src_row);
            cur_sy++;
        }
        uint16_t *dst_line = c->pixels + (size_t)(oy + dy) * (size_t)c->width + ox;
        uint32_t sx_q16 = sx_start;
        for (int dx = dx0; dx < dx1; ++dx) {
            uint8_t pi = src_row[sx_q16 >> 16];
            if (pi != 0u) dst_line[dx] = pal[pi];
            sx_q16 += step_x;
        }
    }
}

void mp_icon_draw_medallion(mp_canvas_t *c, mp_icon_id_t id, int cx, int cy, int diameter, bool pressed)
{
    if (!c || !c->pixels || diameter <= 0) return;
    draw_medallion_base(c, id, cx, cy, diameter, pressed);
    if (s_icons_christmas) {
        int d = pressed ? (diameter * 93) / 100 : diameter;
        draw_santa_hat(c, cx, cy, d, pressed);
    }
}

/* Monochrome/duotone inline glyphs used inside Settings rows & Control Center circles. */
void mp_icon_draw_glyph(mp_canvas_t *c, mp_icon_id_t id, int cx, int cy, int size,
                        uint16_t ink, uint16_t accent)
{
    float s = (float)size / 56.0f;
    float fcx = (float)cx;
    float fcy = (float)cy;

    switch (id) {
    case MP_ICO_XIAOZHI:
        /* Clean 5-bar symmetrical voice-wave + floating top-right AI spark dot (no bloated disc) */
        mp_gfx_fill_round_rect(c, (int)(fcx - 18.0f * s), (int)(fcy - 6.0f * s),  (int)(5.0f * s), (int)(12.0f * s), (int)(2.5f * s), ink);
        mp_gfx_fill_round_rect(c, (int)(fcx - 10.2f * s), (int)(fcy - 12.5f * s), (int)(5.0f * s), (int)(25.0f * s), (int)(2.5f * s), ink);
        mp_gfx_fill_round_rect(c, (int)(fcx - 2.5f * s),  (int)(fcy - 18.5f * s), (int)(5.0f * s), (int)(37.0f * s), (int)(2.5f * s), accent);
        mp_gfx_fill_round_rect(c, (int)(fcx + 5.2f * s),  (int)(fcy - 12.5f * s), (int)(5.0f * s), (int)(25.0f * s), (int)(2.5f * s), ink);
        mp_gfx_fill_round_rect(c, (int)(fcx + 13.0f * s), (int)(fcy - 6.0f * s),  (int)(5.0f * s), (int)(12.0f * s), (int)(2.5f * s), ink);
        mp_gfx_fill_circle(c, fcx + 15.5f * s, fcy - 16.0f * s, 3.2f * s, accent, 255u);
        break;

    case MP_ICO_LIGHT:
        /* Compact crisp studio sun ring + 8 short tapered rays */
        mp_gfx_stroke_circle(c, fcx, fcy, 8.2f * s, 2.8f * s, ink, 255u);
        mp_gfx_fill_circle(c, fcx, fcy, 3.0f * s, accent, 255u);
        for (int i = 0; i < 8; ++i) {
            float a = (float)i * (6.283185f / 8.0f);
            float ca = mp_cosf(a), sa = mp_sinf(a);
            uint16_t rcol = (i == 0 || i == 6) ? accent : ink;
            mp_gfx_line(c, fcx + ca * 12.8f * s, fcy + sa * 12.8f * s,
                        fcx + ca * 17.8f * s, fcy + sa * 17.8f * s, 2.8f * s, rcol, 255u);
        }
        break;

    default:
        draw_medallion_base(c, id, cx, cy, size, false);
        break;
    }
}

void mp_icon_wifi(mp_canvas_t *c, int cx, int cy, int size, uint16_t col, bool connected)
{
    float s = (float)size / 24.0f;
    uint8_t a = connected ? 255u : 90u;
    mp_gfx_arc(c, (float)cx, (float)cy + 7 * s, 14.0f * s, 2.6f * s, -45.0f, 90.0f, col, a);
    mp_gfx_arc(c, (float)cx, (float)cy + 7 * s, 9.0f * s, 2.6f * s, -45.0f, 90.0f, col, a);
    mp_gfx_fill_circle(c, (float)cx, (float)cy + 6 * s, 2.4f * s, col, a);
}

void mp_icon_battery(mp_canvas_t *c, int x, int y, uint8_t pct, bool charging, uint16_t col)
{
    if (pct > 100u) pct = 100u;
    mp_gfx_stroke_round_rect(c, x, y, 30, 16, 4, 2, col, 220);
    mp_gfx_fill_rect(c, x + 31, y + 5, 3, 6, col);
    int fw = (int)((22u * pct + 50u) / 100u);
    if (fw < 2 && pct > 0u) fw = 2;
    uint16_t fill = charging ? MP_C_OK : (pct <= 15u ? MP_C_ORANGE : col);
    if (fw > 0) mp_gfx_fill_round_rect(c, x + 4, y + 4, fw, 8, 2, fill);
}

void mp_icon_mute(mp_canvas_t *c, int cx, int cy, int size, uint16_t col, bool muted)
{
    float s = (float)size / 32.0f;
    mp_gfx_fill_circle(c, (float)cx, (float)cy - 3 * s, 7.5f * s, col, 255);
    mp_gfx_fill_round_rect(c, (int)(cx - 10 * s), (int)(cy + 3 * s), (int)(20 * s), (int)(4 * s), 2, col);
    mp_gfx_fill_circle(c, (float)cx, (float)cy + 9 * s, 3.2f * s, col, 255);
    if (muted) {
        mp_gfx_line(c, cx - 12 * s, cy - 11 * s, cx + 12 * s, cy + 11 * s, 3.4f * s, MP_C_WHITE, 255);
    }
}

void mp_icon_vibrate(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_fill_round_rect(c, (int)(cx - 6 * s), (int)(cy - 10 * s), (int)(12 * s), (int)(20 * s), (int)(3 * s), col);
    mp_gfx_line(c, cx - 11 * s, cy - 6 * s, cx - 11 * s, cy + 6 * s, 2.6f * s, col, 255);
    mp_gfx_line(c, cx + 11 * s, cy - 6 * s, cx + 11 * s, cy + 6 * s, 2.6f * s, col, 255);
    mp_gfx_line(c, cx - 15 * s, cy - 3 * s, cx - 15 * s, cy + 3 * s, 2.2f * s, col, 185);
    mp_gfx_line(c, cx + 15 * s, cy - 3 * s, cx + 15 * s, cy + 3 * s, 2.2f * s, col, 185);
}

void mp_icon_sun(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_fill_circle(c, (float)cx, (float)cy, 6.2f * s, col, 255);
    for (int i = 0; i < 8; ++i) {
        float a = (float)i * (6.283185f / 8.0f);
        float ca = mp_cosf(a), sa = mp_sinf(a);
        mp_gfx_line(c, cx + ca * 9.5f * s, cy + sa * 9.5f * s,
                    cx + ca * 13.5f * s, cy + sa * 13.5f * s, 2.8f * s, col, 255);
    }
}

void mp_icon_volume(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_fill_round_rect(c, (int)(cx - 12 * s), (int)(cy - 5 * s), (int)(7 * s), (int)(10 * s), 2, col);
    mp_gfx_fill_tri(c, cx - 6 * s, cy - 5 * s, cx + 2 * s, cy - 11 * s, cx + 2 * s, cy + 11 * s, col, 255);
    mp_gfx_fill_tri(c, cx - 6 * s, cy - 5 * s, cx - 6 * s, cy + 5 * s, cx + 2 * s, cy + 11 * s, col, 255);
    mp_gfx_arc(c, (float)cx + 2 * s, (float)cy, 7.0f * s, 2.6f * s, 45.0f, 90.0f, col, 255);
    mp_gfx_arc(c, (float)cx + 2 * s, (float)cy, 12.0f * s, 2.6f * s, 45.0f, 90.0f, col, 205);
}

void mp_icon_moon(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_arc(c, (float)cx, (float)cy, 9.5f * s, 5.5f * s, 110.0f, 220.0f, col, 255);
}

void mp_icon_chevron_left(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 24.0f;
    mp_gfx_line(c, cx + 4 * s, cy - 8 * s, cx - 4 * s, (float)cy, 3.0f * s, col, 255);
    mp_gfx_line(c, cx - 4 * s, (float)cy, cx + 4 * s, cy + 8 * s, 3.0f * s, col, 255);
}

void mp_icon_chevron_right(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 24.0f;
    mp_gfx_line(c, cx - 4 * s, cy - 8 * s, cx + 4 * s, (float)cy, 3.0f * s, col, 255);
    mp_gfx_line(c, cx + 4 * s, (float)cy, cx - 4 * s, cy + 8 * s, 3.0f * s, col, 255);
}

void mp_icon_play_pause(mp_canvas_t *c, int cx, int cy, int size, uint16_t col, bool playing)
{
    float s = (float)size / 32.0f;
    if (playing) {
        mp_gfx_fill_round_rect(c, (int)(cx - 7 * s), (int)(cy - 9 * s), (int)(5 * s), (int)(18 * s), 2, col);
        mp_gfx_fill_round_rect(c, (int)(cx + 2 * s), (int)(cy - 9 * s), (int)(5 * s), (int)(18 * s), 2, col);
    } else {
        mp_gfx_fill_tri(c, cx - 6 * s, cy - 10 * s, cx - 6 * s, cy + 10 * s, cx + 10 * s, (float)cy, col, 255);
    }
}

void mp_icon_flip(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_stroke_round_rect(c, (int)(cx - 10 * s), (int)(cy - 6 * s), (int)(20 * s), (int)(12 * s), (int)(4 * s), 2, col, 255);
    mp_gfx_arc(c, (float)cx, (float)cy, 13.0f * s, 2.5f * s, -40.0f, 120.0f, col, 225);
}

void mp_icon_aod(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_stroke_circle(c, (float)cx, (float)cy, 11.0f * s, 2.8f * s, col, 255);
    mp_gfx_line(c, (float)cx, (float)cy, (float)cx, cy - 6.0f * s, 2.6f * s, col, 255);
    mp_gfx_line(c, (float)cx, (float)cy, cx + 5.0f * s, (float)cy, 2.6f * s, col, 255);
}

void mp_icon_mic(mp_canvas_t *c, int cx, int cy, int size, uint16_t col)
{
    float s = (float)size / 32.0f;
    mp_gfx_fill_round_rect(c, (int)(cx - 5 * s), (int)(cy - 12 * s), (int)(10 * s), (int)(16 * s), (int)(5 * s), col);
    mp_gfx_arc(c, (float)cx, (float)cy + 1 * s, 9.0f * s, 2.5f * s, 90.0f, 180.0f, col, 255);
    mp_gfx_line(c, (float)cx, cy + 10 * s, (float)cx, cy + 14 * s, 2.5f * s, col, 255);
    mp_gfx_line(c, cx - 5 * s, cy + 14 * s, cx + 5 * s, cy + 14 * s, 2.5f * s, col, 255);
}
