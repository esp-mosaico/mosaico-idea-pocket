// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_assets.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BADGE_DEG2RAD_F 0.017453292f

typedef struct {
    uint32_t bg_top;
    uint32_t bg_bot;
    uint32_t band_top;
    uint32_t band_bot;
    uint32_t accent;
    uint32_t ink;
    uint32_t sub;
    uint32_t pill_bg;
    uint32_t bezel;
    bool has_top_band;
    bool light_paper;
    const char *serial_tag;
} badge_theme_t;

static const badge_theme_t k_themes[BADGE_THEME_COUNT] = {
    {
        /* 0: Swiss Industrial Orange */
        .bg_top = 0x111214u, .bg_bot = 0x0B0C0Eu,
        .band_top = 0xFF550Cu, .band_bot = 0xE63E00u,
        .accent = 0xFF4C01u, .ink = 0xFCFCFFu, .sub = 0x9CA0ABu,
        .pill_bg = 0x1C1E24u, .bezel = 0x3D404Au,
        .has_top_band = true, .light_paper = false, .serial_tag = "MOSAICO // ID-01",
    },
    {
        /* 1: Warm Dieter Paper */
        .bg_top = 0xF3F0EAu, .bg_bot = 0xE8E3D9u,
        .band_top = 0xF3F0EAu, .band_bot = 0xEFECE6u,
        .accent = 0xFF4C01u, .ink = 0x16181Au, .sub = 0x62605Au,
        .pill_bg = 0xDFDAD0u, .bezel = 0xC6BFB2u,
        .has_top_band = false, .light_paper = true, .serial_tag = "MOSAICO // ID-02",
    },
    {
        /* 2: Obsidian Titanium */
        .bg_top = 0x1E2229u, .bg_bot = 0x0D0F12u,
        .band_top = 0x1E2229u, .band_bot = 0x0D0F12u,
        .accent = 0x38BDF8u, .ink = 0xF8FAFCu, .sub = 0x94A3B8u,
        .pill_bg = 0x252B35u, .bezel = 0x64748Bu,
        .has_top_band = false, .light_paper = false, .serial_tag = "MOSAICO // ID-03",
    },
    {
        /* 3: Tokyo Studio */
        .bg_top = 0x131726u, .bg_bot = 0x090B12u,
        .band_top = 0x131726u, .band_bot = 0x090B12u,
        .accent = 0xF59E0Bu, .ink = 0xF8FAFCu, .sub = 0x8F9BB3u,
        .pill_bg = 0x1D2338u, .bezel = 0x3D496Eu,
        .has_top_band = false, .light_paper = false, .serial_tag = "MOSAICO // ID-04",
    },
    {
        /* 4: Emerald Lab */
        .bg_top = 0x0B1A14u, .bg_bot = 0x070E0Bu,
        .band_top = 0x0B1A14u, .band_bot = 0x070E0Bu,
        .accent = 0x10B981u, .ink = 0xECFDF5u, .sub = 0x7EB8A2u,
        .pill_bg = 0x122B21u, .bezel = 0x215440u,
        .has_top_band = false, .light_paper = false, .serial_tag = "MOSAICO // ID-05",
    },
};

static const badge_theme_t *theme_get(uint8_t idx)
{
    return &k_themes[(unsigned)idx % BADGE_THEME_COUNT];
}

/* Fill the rounded upper header band clipped cleanly to card corners (cx, cy, cw, cr). */
static void draw_card_top_band(mp_canvas_t *fb, int cx, int cy, int cw, int cr, int band_h,
                               uint32_t top_rgb, uint32_t bot_rgb)
{
    if (!fb || !fb->pixels || band_h <= 0 || cw <= 0) return;
    int y0 = mp_clampi(cy, fb->clip.y0, fb->clip.y1);
    int y1 = mp_clampi(cy + band_h, fb->clip.y0, fb->clip.y1);
    int x0 = mp_clampi(cx, fb->clip.x0, fb->clip.x1);
    int x1 = mp_clampi(cx + cw, fb->clip.x0, fb->clip.x1);
    if (x0 >= x1 || y0 >= y1) return;

    float rf = (float)cr;
    float r_out = rf + 0.5f;
    float r_in = rf - 0.5f;
    float r_out2 = r_out * r_out;
    float r_in2 = (r_in > 0.0f) ? (r_in * r_in) : -1.0f;
    float lcx = (float)(cx + cr);
    float rcx = (float)(cx + cw - cr);
    float ccy = (float)(cy + cr);
    int denom = (band_h > 1) ? (band_h - 1) : 1;

    for (int py = y0; py < y1; ++py) {
        uint8_t t = (uint8_t)mp_clampi(((py - cy) * 255) / denom, 0, 255);
        uint16_t col = mp_lerp_rgb(top_rgb, bot_rgb, t);
        uint16_t *row = &fb->pixels[py * fb->width];
        if (py >= cy + cr) {
            for (int px = x0; px < x1; ++px) row[px] = col;
            continue;
        }
        float dy = (float)py + 0.5f - ccy;
        float dy2 = dy * dy;
        for (int px = x0; px < x1; ++px) {
            if (px >= cx + cr && px < cx + cw - cr) {
                row[px] = col;
                continue;
            }
            float dx = (px < cx + cr) ? ((float)px + 0.5f - lcx) : ((float)px + 0.5f - rcx);
            float d2 = dx * dx + dy2;
            if (d2 <= r_in2) {
                row[px] = col;
            } else if (d2 < r_out2) {
                float cov = mp_clampf(r_out - mp_sqrtf(d2), 0.0f, 1.0f);
                row[px] = mp_blend565(row[px], col, (uint8_t)(cov * 255.0f));
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

/* Aspect-cover RGB565 photo clipped to rounded card with vertical readability scrim. */
static void draw_card_bg_photo_clipped(mp_canvas_t *fb, const badge_state_t *st,
                                       int cx, int cy, int cw, int ch, int cr)
{
    if (!fb || !fb->pixels || !st || !st->bg_px || st->bg_w <= 0 || st->bg_h <= 0) return;
    int x0 = mp_clampi(cx, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(cy, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(cx + cw, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(cy + ch, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    int sw = st->bg_w, sh = st->bg_h;
    int crop_x = 0, crop_y = 0, crop_w = sw, crop_h = sh;
    if (sw * ch > cw * sh) {
        crop_w = (sh * cw) / ch;
        if (crop_w < 1) crop_w = 1;
        crop_x = (sw - crop_w) / 2;
    } else if (sw * ch < cw * sh) {
        crop_h = (sw * ch) / cw;
        if (crop_h < 1) crop_h = 1;
        crop_y = (sh - crop_h) / 2;
    }

    float rf = (float)cr;
    float r_out = rf + 0.5f;
    float r_in = rf - 0.5f;
    float r_out2 = r_out * r_out;
    float r_in2 = (r_in > 0.0f) ? (r_in * r_in) : -1.0f;
    float ihx = (float)cw * 0.5f - rf;
    float ihy = (float)ch * 0.5f - rf;
    float rcx = (float)cx + (float)cw * 0.5f;
    float rcy = (float)cy + (float)ch * 0.5f;

    for (int py = y0; py < y1; ++py) {
        int sy = crop_y + ((py - cy) * crop_h) / ch;
        if (sy >= sh) sy = sh - 1;
        const uint16_t *srow = &st->bg_px[sy * sw];
        uint16_t *drow = &fb->pixels[py * fb->width];
        uint8_t scrim_a = (uint8_t)(72 + ((py - cy) * 138) / (ch > 1 ? ch - 1 : 1));
        bool mid_y = (py >= cy + cr && py < cy + ch - cr);
        float qy = fabsf((float)py + 0.5f - rcy) - ihy;
        float qy2 = qy * qy;

        for (int px = x0; px < x1; ++px) {
            int sx = crop_x + ((px - cx) * crop_w) / cw;
            if (sx >= sw) sx = sw - 1;
            uint16_t sample = mp_blend565(srow[sx], MP_C_BG, scrim_a);
            if (mid_y || (px >= cx + cr && px < cx + cw - cr)) {
                drow[px] = sample;
                continue;
            }
            float qx = fabsf((float)px + 0.5f - rcx) - ihx;
            float d2 = qx * qx + qy2;
            if (d2 <= r_in2) {
                drow[px] = sample;
            } else if (d2 < r_out2) {
                float cov = mp_clampf(r_out - mp_sqrtf(d2), 0.0f, 1.0f);
                drow[px] = mp_blend565(drow[px], sample, (uint8_t)(cov * 255.0f));
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void draw_lanyard_slot(mp_canvas_t *fb, int cx, int slot_y,
                              uint16_t rim_hi, uint16_t rim_lo)
{
    const int w = 76, h = 14, r = 7;
    int x = cx - w / 2;
    mp_gfx_fill_round_rect_a(fb, x - 2, slot_y - 2, w + 4, h + 4, r + 2, rim_lo, 200);
    mp_gfx_stroke_round_rect(fb, x - 1, slot_y - 1, w + 2, h + 2, r + 1, 1, rim_hi, 155);
    mp_gfx_fill_round_rect(fb, x, slot_y, w, h, r, MP_C_BG);
    mp_gfx_hline(fb, x + r, slot_y + h - 1, w - 2 * r, rim_hi, 110);
    /* Precision side rivets */
    for (int side = -1; side <= 1; side += 2) {
        float rx = (float)(cx + side * 52);
        float ry = (float)slot_y + (float)h * 0.5f;
        mp_gfx_fill_circle(fb, rx, ry, 3.0f, rim_hi, 130);
        mp_gfx_fill_circle(fb, rx, ry, 1.3f, MP_C_BG, 230);
    }
}

static void draw_mini_qr_icon(mp_canvas_t *fb, int cx, int cy, uint16_t ink, uint16_t bg)
{
    int x0 = cx - 8, y0 = cy - 8;
    /* 3 corner finder squares */
    mp_gfx_fill_rect(fb, x0, y0, 6, 6, ink);
    mp_gfx_fill_rect(fb, x0 + 2, y0 + 2, 2, 2, bg);
    mp_gfx_fill_rect(fb, x0 + 10, y0, 6, 6, ink);
    mp_gfx_fill_rect(fb, x0 + 12, y0 + 2, 2, 2, bg);
    mp_gfx_fill_rect(fb, x0, y0 + 10, 6, 6, ink);
    mp_gfx_fill_rect(fb, x0 + 2, y0 + 12, 2, 2, bg);
    /* Data dots */
    mp_gfx_fill_rect(fb, x0 + 8, y0 + 8, 3, 3, ink);
    mp_gfx_fill_rect(fb, x0 + 13, y0 + 9, 3, 3, ink);
    mp_gfx_fill_rect(fb, x0 + 9, y0 + 13, 3, 3, ink);
    mp_gfx_fill_rect(fb, x0 + 14, y0 + 14, 2, 2, ink);
}

static void draw_mini_radar_icon(mp_canvas_t *fb, int cx, int cy, uint16_t ink, uint16_t acc)
{
    mp_gfx_fill_circle(fb, (float)(cx - 4), (float)cy, 2.4f, acc, 255);
    mp_gfx_arc(fb, (float)(cx - 4), (float)cy, 6.5f, 1.8f, 45.0f, 90.0f, ink, 235);
    mp_gfx_arc(fb, (float)(cx - 4), (float)cy, 11.0f, 1.8f, 45.0f, 90.0f, acc, 210);
}

static void draw_mini_edit_icon(mp_canvas_t *fb, int cx, int cy, uint16_t ink, uint16_t acc)
{
    mp_gfx_line(fb, (float)(cx - 5), (float)(cy + 5), (float)(cx + 5), (float)(cy - 5), 2.4f, ink, 255);
    mp_gfx_fill_circle(fb, (float)(cx + 5), (float)(cy - 5), 2.0f, acc, 255);
    mp_gfx_line(fb, (float)(cx - 6), (float)(cy + 6), (float)(cx - 3), (float)(cy + 5), 2.0f, acc, 255);
}

static void draw_mini_qr_hollow(mp_canvas_t *fb, int cx, int cy, bool large, uint16_t ink)
{
    int half = large ? 9 : 8;
    int fsz = large ? 7 : 6;
    int off = large ? 11 : 10;
    int x0 = cx - half, y0 = cy - half;
    const int fx[3] = {x0, x0 + off, x0};
    const int fy[3] = {y0, y0, y0 + off};
    for (int i = 0; i < 3; ++i) {
        mp_gfx_fill_rect(fb, fx[i], fy[i], fsz, 2, ink);
        mp_gfx_fill_rect(fb, fx[i], fy[i] + fsz - 2, fsz, 2, ink);
        mp_gfx_fill_rect(fb, fx[i], fy[i] + 2, 2, fsz - 4, ink);
        mp_gfx_fill_rect(fb, fx[i] + fsz - 2, fy[i] + 2, 2, fsz - 4, ink);
    }
    if (large) {
        mp_gfx_fill_rect(fb, x0 + 9, y0 + 9, 3, 3, ink);
        mp_gfx_fill_rect(fb, x0 + 15, y0 + 9, 3, 3, ink);
        mp_gfx_fill_rect(fb, x0 + 9, y0 + 15, 3, 3, ink);
        mp_gfx_fill_rect(fb, x0 + 12, y0 + 12, 3, 3, ink);
        mp_gfx_fill_rect(fb, x0 + 15, y0 + 15, 3, 3, ink);
    } else {
        mp_gfx_fill_rect(fb, x0 + 8, y0 + 8, 2, 2, ink);
        mp_gfx_fill_rect(fb, x0 + 14, y0 + 8, 2, 2, ink);
        mp_gfx_fill_rect(fb, x0 + 8, y0 + 14, 2, 2, ink);
        mp_gfx_fill_rect(fb, x0 + 11, y0 + 11, 2, 2, ink);
        mp_gfx_fill_rect(fb, x0 + 14, y0 + 14, 2, 2, ink);
    }
}

static void draw_mini_nfc_icon(mp_canvas_t *fb, int cx, int cy, uint16_t ink)
{
    float ox = (float)(cx - 6);
    float oy = (float)cy;
    mp_gfx_fill_circle(fb, ox, oy, 1.6f, ink, 255u);
    mp_gfx_arc(fb, ox, oy, 4.5f, 1.6f, 45.0f, 90.0f, ink, 240u);
    mp_gfx_arc(fb, ox, oy, 8.5f, 1.6f, 45.0f, 90.0f, ink, 240u);
    mp_gfx_arc(fb, ox, oy, 12.5f, 1.6f, 45.0f, 90.0f, ink, 240u);
}

static inline float seg_dist2(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay;
    float wx = px - ax, wy = py - ay;
    float len2 = vx * vx + vy * vy;
    float t = (len2 > 0.0f) ? mp_clampf((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
    float dx = wx - t * vx;
    float dy = wy - t * vy;
    return dx * dx + dy * dy;
}

static float m_emblem_dist(float px, float py, float cx, float cy)
{
    float xl = cx - 23.0f;
    float xr = cx + 23.0f;
    float yt = cy - 18.0f;
    float yb = cy + 18.0f;
    float ym = cy + 6.0f;
    float d2 = seg_dist2(px, py, xl, yb, xl, yt);
    float d_l = seg_dist2(px, py, xl, yt, cx, ym);
    if (d_l < d2) d2 = d_l;
    float d_r = seg_dist2(px, py, cx, ym, xr, yt);
    if (d_r < d2) d2 = d_r;
    float d_leg = seg_dist2(px, py, xr, yt, xr, yb);
    if (d_leg < d2) d2 = d_leg;
    return mp_sqrtf(d2);
}

static void draw_m_titanium_emblem(mp_canvas_t *fb, int cx, int cy)
{
    if (!fb || !fb->pixels) return;
    int x0 = mp_clampi(cx - 30, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(cy - 25, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(cx + 31, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(cy + 27, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    const float cxf = (float)cx, cyf = (float)cy;
    const float body_r_in = 3.25f, body_r_out = 4.25f;
    const float hi_r_in = 0.70f, hi_r_out = 1.70f;
    const uint16_t shd_col = mp_rgb565(0x0C0E12u);
    const uint16_t hi_col = mp_rgb565(0xF0F4FAu);

    for (int py = y0; py < y1; ++py) {
        float fy = (float)py + 0.5f;
        uint8_t grad_t = (uint8_t)mp_clampi(((py - (cy - 22)) * 255) / 44, 0, 255);
        uint16_t body_col = mp_lerp_rgb(0xCFD6E2u, 0xA8B1BEu, grad_t);
        uint16_t *row = &fb->pixels[py * fb->width];
        for (int px = x0; px < x1; ++px) {
            float fx = (float)px + 0.5f;
            float ds = m_emblem_dist(fx - 1.5f, fy - 2.0f, cxf, cyf);
            if (ds < body_r_out) {
                float cov = mp_clampf(body_r_out - ds, 0.0f, 1.0f);
                row[px] = mp_blend565(row[px], shd_col, (uint8_t)(cov * 165.0f));
            }
            float db = m_emblem_dist(fx, fy, cxf, cyf);
            if (db < body_r_out) {
                if (db <= body_r_in) {
                    row[px] = body_col;
                } else {
                    float cov = mp_clampf(body_r_out - db, 0.0f, 1.0f);
                    row[px] = mp_blend565(row[px], body_col, (uint8_t)(cov * 255.0f));
                }
            }
            float dh = m_emblem_dist(fx + 1.0f, fy + 1.0f, cxf, cyf);
            if (dh < hi_r_out) {
                float cov = (dh <= hi_r_in) ? 1.0f : mp_clampf(hi_r_out - dh, 0.0f, 1.0f);
                row[px] = mp_blend565(row[px], hi_col, (uint8_t)(cov * 210.0f));
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void draw_avatar_circle_blit(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                                    int cx, int cy, float rf)
{
    if (!fb || !fb->pixels || !src || sw <= 0 || sh <= 0 || !(rf > 0.0f)) return;
    float r_out = rf + 0.5f;
    float r_in = rf - 0.5f;
    float r_out2 = r_out * r_out;
    float r_in2 = (r_in > 0.0f) ? (r_in * r_in) : -1.0f;
    int r_box = mp_iceilf(r_out) + 1;
    int x0 = mp_clampi(cx - r_box, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(cy - r_box, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(cx + r_box, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(cy + r_box, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    int side = (sw < sh) ? sw : sh;
    int crop_x = (sw - side) / 2;
    int crop_y = (sh - side) / 2;
    float inv_d = 1.0f / (2.0f * rf);
    float left_f = (float)cx - rf;
    float top_f = (float)cy - rf;

    for (int py = y0; py < y1; ++py) {
        float dy = (float)py + 0.5f - (float)cy;
        float dy2 = dy * dy;
        if (dy2 >= r_out2) continue;
        float v = ((float)py + 0.5f - top_f) * inv_d;
        int sy = crop_y + mp_clampi((int)(v * (float)side), 0, side - 1);
        const uint16_t *srow = &src[sy * sw];
        uint16_t *drow = &fb->pixels[py * fb->width];
        for (int px = x0; px < x1; ++px) {
            float dx = (float)px + 0.5f - (float)cx;
            float d2 = dx * dx + dy2;
            if (d2 >= r_out2) continue;
            float u = ((float)px + 0.5f - left_f) * inv_d;
            int sx = crop_x + mp_clampi((int)(u * (float)side), 0, side - 1);
            uint16_t sample = srow[sx];
            if (d2 <= r_in2) {
                drow[px] = sample;
            } else {
                float cov = mp_clampf(r_out - mp_sqrtf(d2), 0.0f, 1.0f);
                drow[px] = mp_blend565(drow[px], sample, (uint8_t)(cov * 255.0f));
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void extract_first_utf8_upper(const char *nick, char out[5])
{
    memset(out, 0, 5u);
    if (nick && nick[0]) {
        const char *p = nick;
        (void)mp_utf8_next(&p);
        size_t n = (size_t)(p - nick);
        if (n > 4u) n = 4u;
        memcpy(out, nick, n);
        if (n == 1u && out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 32);
    } else {
        out[0] = 'M';
    }
}

static void draw_avatar_medallion(mp_canvas_t *fb, const badge_state_t *st,
                                  int cx, int cy, int r, uint16_t acc,
                                  uint16_t crest_bg, uint16_t ink, const char *nick)
{
    /* Dual concentric orbital ring */
    mp_gfx_arc(fb, (float)cx, (float)cy, (float)(r + 6), 2.5f, -50.0f, 255.0f, acc, 225);
    mp_gfx_stroke_circle(fb, (float)cx, (float)cy, (float)(r + 2), 1.2f, ink, 75);
    float pip_rad = 38.0f * BADGE_DEG2RAD_F;
    mp_gfx_fill_circle(fb, (float)cx + mp_cosf(pip_rad) * (float)(r + 6),
                       (float)cy + mp_sinf(pip_rad) * (float)(r + 6), 2.8f, acc, 255);

    mp_gfx_fill_circle(fb, (float)cx, (float)cy, (float)r, crest_bg, 255);

    if (st && st->avatar_px && st->avatar_w > 0 && st->avatar_h > 0 && fb->pixels) {
        draw_avatar_circle_blit(fb, st->avatar_px, st->avatar_w, st->avatar_h, cx, cy, (float)r);
        return;
    }

    /* Bespoke geometric monogram crest */
    mp_gfx_stroke_circle(fb, (float)cx, (float)cy, (float)r * 0.72f, 1.0f, ink, 42);
    int tick = r / 4;
    mp_gfx_line(fb, (float)cx, (float)(cy - r + 4), (float)cx, (float)(cy - r + 4 + tick), 1.4f, acc, 140);
    mp_gfx_line(fb, (float)cx, (float)(cy + r - 4), (float)cx, (float)(cy + r - 4 - tick), 1.4f, acc, 140);

    char init[5];
    extract_first_utf8_upper(nick, init);
    mp_font_id_t fid = (r >= 34) ? MP_FONT_DISP_48 : MP_FONT_LG;
    int lh = mp_font_line_height(fid);
    mp_font_draw_aligned(fb, fid, cx - r, cy - lh / 2, r * 2, MP_ALIGN_CENTER, init, ink, 255);
}

static void draw_role_pill(mp_canvas_t *fb, int x, int y, int max_w, mp_align_t align,
                           const char *role, uint32_t card_rgb, uint32_t acc_rgb,
                           uint16_t acc, uint16_t ink, bool light_paper)
{
    if (!role || !role[0] || max_w < 40) return;
    int tw = mp_font_measure(MP_FONT_SM, role);
    int pw = mp_clampi(tw + 24, 56, max_w);
    int px = x;
    if (align == MP_ALIGN_CENTER) px = x + (max_w - pw) / 2;
    else if (align == MP_ALIGN_RIGHT) px = x + max_w - pw;

    uint16_t fill = mp_lerp_rgb(card_rgb, acc_rgb, light_paper ? 36u : 46u);
    uint16_t fg = light_paper ? ink : acc;
    mp_gfx_fill_round_rect(fb, px, y, pw, 28, 12, fill);
    mp_gfx_stroke_round_rect(fb, px, y, pw, 28, 12, 1, acc, light_paper ? 170 : 120);
    mp_ui_label(fb, (mp_box_t){px + 10, y, pw - 20, 28}, MP_FONT_SM, MP_ALIGN_CENTER, role, fg);
}

static void draw_top_specular_rim(mp_canvas_t *fb, int x, int y, int w, int h, int r,
                                  uint16_t color, uint8_t alpha)
{
    if (!fb || w <= 0 || h <= 0 || alpha <= 3u) return;
    mp_rect_t saved = fb->clip;
    int cx0 = mp_clampi(x, saved.x0, saved.x1);
    int cy0 = mp_clampi(y, saved.y0, saved.y1);
    int cx1 = mp_clampi(x + w, saved.x0, saved.x1);
    int cy1 = mp_clampi(y + 4, saved.y0, saved.y1);
    if (cx0 < cx1 && cy0 < cy1) {
        fb->clip = (mp_rect_t){(int16_t)cx0, (int16_t)cy0, (int16_t)cx1, (int16_t)cy1};
        mp_gfx_stroke_round_rect(fb, x, y, w, h, r, 1, color, alpha);
    }
    fb->clip = saved;
}

static void draw_badge_microdots(mp_canvas_t *fb, int x, int y, int w, int h,
                                 uint16_t dot_col, uint8_t alpha)
{
    if (!fb || !fb->pixels || w <= 0 || h <= 0 || alpha <= 3u) return;
    int x0 = mp_clampi(x, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(y, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(x + w, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(y + h, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    int start_x = x + 6;
    while (start_x < x0) start_x += 12;
    int start_y = y + 6;
    while (start_y < y0) start_y += 12;
    for (int py = start_y; py < y1; py += 12) {
        uint16_t *row = &fb->pixels[py * fb->width];
        for (int px = start_x; px < x1; px += 12) {
            row[px] = mp_blend565(row[px], dot_col, alpha);
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void draw_badge_studio_bg(mp_canvas_t *fb)
{
    mp_gfx_fill_vgrad_round_rect(fb, 0, 0, MP_LCD_W, MP_LCD_H, 0, 0x111215u, 0x090A0Cu);
}

static void draw_badge_gloss_pill(mp_canvas_t *fb, mp_box_t b, const char *label,
                                  bool is_primary, bool is_danger, bool pressed)
{
    int r = b.h / 2;
    if (is_primary) {
        if (!pressed) {
            mp_gfx_fill_round_rect_a(fb, b.x - 2, b.y - 2, b.w + 4, b.h + 4, r + 2,
                                     MP_C_ORANGE, 34u);
        }
        mp_gfx_fill_vgrad_round_rect(fb, b.x, b.y, b.w, b.h, r,
                                     pressed ? 0xD83800u : 0xFF5A12u,
                                     pressed ? 0xB82E00u : 0xDE3B00u);
        draw_top_specular_rim(fb, b.x, b.y, b.w, b.h, r, mp_rgb565(0xFF9B68u),
                              pressed ? 70u : 115u);
        mp_ui_label(fb, (mp_box_t){b.x + 12, b.y, b.w - 24, b.h},
                    MP_FONT_BODY, MP_ALIGN_CENTER, label, MP_C_WHITE);
    } else if (is_danger) {
        mp_gfx_fill_vgrad_round_rect(fb, b.x, b.y, b.w, b.h, r,
                                     pressed ? 0xB91C1Cu : 0xDC2626u,
                                     pressed ? 0x7F1D1Du : 0x991B1Bu);
        draw_top_specular_rim(fb, b.x, b.y, b.w, b.h, r, mp_rgb565(0xFCA5A5u),
                              pressed ? 70u : 110u);
        mp_ui_label(fb, (mp_box_t){b.x + 12, b.y, b.w - 24, b.h},
                    MP_FONT_BODY, MP_ALIGN_CENTER, label, MP_C_WHITE);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, b.x, b.y, b.w, b.h, r,
                                     pressed ? 0x3A3E46u : 0x2E3137u,
                                     pressed ? 0x25282Eu : 0x1C1E22u);
        mp_gfx_stroke_round_rect(fb, b.x, b.y, b.w, b.h, r, 1,
                                 mp_rgb565(0x4A4F58u), pressed ? 210u : 155u);
        draw_top_specular_rim(fb, b.x, b.y, b.w, b.h, r, mp_rgb565(0xC8CFD9u),
                              pressed ? 110u : 85u);
        mp_ui_label(fb, (mp_box_t){b.x + 12, b.y, b.w - 24, b.h},
                    MP_FONT_BODY, MP_ALIGN_CENTER, label, mp_rgb565(0xE6EAF0u));
    }
}

static void draw_qr_matrix(mp_canvas_t *fb, const badge_state_t *st, int box_x, int box_y,
                           int box_w, int r, uint16_t acc, int bracket_pad)
{
    mp_gfx_fill_round_rect(fb, box_x, box_y, box_w, box_w, r, MP_C_WHITE);
    if (!st->qr_size || !fb->pixels) return;
    int pad = (box_w - st->qr_size) / 2;
    int qx = box_x + pad, qy = box_y + pad;
    int x0 = mp_clampi(qx, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(qy, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(qx + st->qr_size, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(qy + st->qr_size, fb->clip.y0, fb->clip.y1);
    for (int py = y0; py < y1; ++py) {
        const uint8_t *row = &st->qr_bits[(py - qy) * BADGE_QR_STRIDE];
        uint16_t *dst = &fb->pixels[py * fb->width];
        for (int px = x0; px < x1; ++px) {
            int x = px - qx;
            if (row[x >> 3] & (uint8_t)(0x80u >> (x & 7))) dst[px] = MP_C_BG;
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Subtle corner L-reticles framing the white QR plate */
    int bx0 = box_x - bracket_pad, by0 = box_y - bracket_pad;
    int bx1 = box_x + box_w + bracket_pad, by1 = box_y + box_w + bracket_pad;
    const int arm = 14;
    mp_gfx_line(fb, (float)bx0, (float)by0, (float)(bx0 + arm), (float)by0, 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx0, (float)by0, (float)bx0, (float)(by0 + arm), 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx1, (float)by0, (float)(bx1 - arm), (float)by0, 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx1, (float)by0, (float)bx1, (float)(by0 + arm), 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx0, (float)by1, (float)(bx0 + arm), (float)by1, 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx0, (float)by1, (float)bx0, (float)(by1 - arm), 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx1, (float)by1, (float)(bx1 - arm), (float)by1, 2.0f, acc, 200u);
    mp_gfx_line(fb, (float)bx1, (float)by1, (float)bx1, (float)(by1 - arm), 2.0f, acc, 200u);
}

static void draw_header_right_pill(mp_canvas_t *fb, const char *label, uint16_t ink,
                                   uint16_t dot_col, uint16_t border, bool pressed)
{
    if (!label || !label[0]) return;
    int dot_extra = (dot_col != 0u) ? 12 : 0;
    int tw = mp_font_measure(MP_FONT_SM, label);
    int pw = mp_clampi(tw + 24 + dot_extra, 64, 128);
    int px = MP_LCD_W - MP_NAV_RIGHT_INSET - pw;
    int py = 11;
    mp_gfx_fill_vgrad_round_rect(fb, px, py, pw, 34, 17,
                                 pressed ? 0x3A3E46u : 0x2A2D33u,
                                 pressed ? 0x24272Cu : 0x1A1C20u);
    mp_gfx_stroke_round_rect(fb, px, py, pw, 34, 17, 1, border, pressed ? 220u : 155u);
    draw_top_specular_rim(fb, px, py, pw, 34, 17, mp_rgb565(0xC8CFD9u), 75u);
    if (dot_col != 0u) {
        mp_gfx_fill_circle(fb, (float)(px + 13), (float)(py + 17), 3.0f, dot_col, 255u);
        mp_ui_label(fb, (mp_box_t){px + 20, py, pw - 28, 34}, MP_FONT_SM, MP_ALIGN_CENTER, label, ink);
    } else {
        mp_ui_label(fb, (mp_box_t){px + 8, py, pw - 16, 34}, MP_FONT_SM, MP_ALIGN_CENTER, label, ink);
    }
}

static void draw_text_2lines_ellipsized(mp_canvas_t *fb, mp_font_id_t id,
                                        int x, int y1, int y2, int max_w,
                                        const char *text, uint16_t color)
{
    if (!fb || !text || max_w <= 0) return;
    while (*text == ' ') text++;
    if (!text[0]) return;
    if (!strchr(text, '\n') && mp_font_measure(id, text) <= max_w) {
        mp_font_draw(fb, id, x, y1, text, color, 255u);
        return;
    }
    char line1[80];
    size_t len1 = 0u;
    size_t break_len = 0u;
    const char *break_next = NULL;
    const char *p = text;
    const char *rest = NULL;

    while (*p) {
        const char *cur = p;
        uint32_t cp = mp_utf8_next(&p);
        size_t clen = (size_t)(p - cur);
        if (cp == '\n') {
            rest = p;
            break;
        }
        if (len1 + clen >= sizeof(line1)) {
            rest = cur;
            break;
        }
        memcpy(line1 + len1, cur, clen);
        line1[len1 + clen] = '\0';
        if (mp_font_measure(id, line1) > max_w) {
            if (break_len > 0u) {
                len1 = break_len;
                rest = break_next;
            } else if (len1 > 0u) {
                rest = cur;
            } else {
                len1 += clen;
                rest = p;
            }
            break;
        }
        len1 += clen;
        if (cp == ' ' || cp == '-' || cp == '/' || cp >= 0x80u) {
            break_len = len1;
            break_next = p;
        }
    }
    line1[len1] = '\0';
    while (len1 > 0u && line1[len1 - 1u] == ' ') line1[--len1] = '\0';
    mp_font_draw_ellipsized(fb, id, x, y1, max_w, MP_ALIGN_LEFT, line1, color);

    if (rest) {
        while (*rest == ' ') rest++;
        if (*rest) {
            char line2[80];
            size_t o = 0u;
            while (*rest && o + 1u < sizeof(line2)) {
                line2[o++] = (*rest == '\n') ? ' ' : *rest;
                rest++;
            }
            line2[o] = '\0';
            mp_font_draw_ellipsized(fb, id, x, y2, max_w, MP_ALIGN_LEFT, line2, color);
        }
    }
}

static void render_card_theme0(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    if (!fb || !fb->pixels || !st || !st->assets.theme0_rgb565) return;
    bool en = ctx && ctx->lang_en;

    /* 1. Full-screen baked photorealistic Swiss Industrial CNC pass */
    if (fb->width == BADGE_ASSET_BG_W && fb->height == BADGE_ASSET_BG_H) {
        memcpy(fb->pixels, st->assets.theme0_rgb565,
               (size_t)BADGE_ASSET_BG_W * (size_t)BADGE_ASSET_BG_H * sizeof(uint16_t));
        mp_canvas_mark_dirty(fb, 0, 0, MP_LCD_W, MP_LCD_H);
    } else {
        mp_gfx_blit_rgb565_fit(fb, 0, 0, fb->width, fb->height,
                               st->assets.theme0_rgb565, BADGE_ASSET_BG_W, BADGE_ASSET_BG_H);
    }

    /* 2. Top #FF4C01 header overlays (y=22..100) */
    if (st->pressed_id == BADGE_BTN_CARD_BACK) {
        mp_gfx_fill_circle(fb, 50.0f, 56.0f, 18.0f, MP_C_WHITE, 55u);
    }
    mp_icon_chevron_left(fb, 50, 56, 20, MP_C_WHITE);
    mp_font_draw_aligned(fb, MP_FONT_SM, 136, 76, 208, MP_ALIGN_CENTER,
                         "MOSAICO // PASS 01", mp_rgb565(0xFFF4EEu), 235u);

    if (st->pressed_id == BADGE_BTN_CARD_QR_PILL) {
        mp_gfx_fill_round_rect_a(fb, 405, 39, 38, 38, 10, MP_C_WHITE, 60u);
    }
    draw_mini_qr_hollow(fb, 424, 58, true, MP_C_WHITE);

    /* 3. Circular brushed-titanium avatar medallion (preserves baked ring + status dot) */
    if (st->avatar_px && st->avatar_w > 0 && st->avatar_h > 0) {
        draw_avatar_circle_blit(fb, st->avatar_px, st->avatar_w, st->avatar_h,
                                BADGE_ASSET_AV_CX, BADGE_ASSET_AV_CY, 45.5f);
    } else {
        char init[2] = {'M', '\0'};
        for (const char *p = st->prof.nick; *p; ++p) {
            unsigned char ch = (unsigned char)*p;
            if (ch >= 'a' && ch <= 'z') { init[0] = (char)(ch - 32u); break; }
            if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) { init[0] = (char)ch; break; }
        }
        if (init[0] == 'M') {
            draw_m_titanium_emblem(fb, BADGE_ASSET_AV_CX, BADGE_ASSET_AV_CY);
        } else {
            int lh = mp_font_line_height(MP_FONT_DISP_48);
            int tx = BADGE_ASSET_AV_CX - 44;
            int ty = BADGE_ASSET_AV_CY - lh / 2;
            mp_font_draw_aligned(fb, MP_FONT_DISP_48, tx + 1, ty + 2, 88,
                                 MP_ALIGN_CENTER, init, mp_rgb565(0x0C0E12u), 165u);
            mp_font_draw_aligned(fb, MP_FONT_DISP_48, tx, ty, 88,
                                 MP_ALIGN_CENTER, init, mp_rgb565(0xE4E9F0u), 255u);
        }
    }

    /* 4. Right-side identity stack (x=186..438, y=136..300) */
    mp_font_draw_ellipsized(fb, MP_TYPE_TITLE, 186, 144, 250, MP_ALIGN_LEFT,
                            st->prof.nick, MP_C_WHITE);
    if (st->prof.role[0] != '\0') {
        int tw = mp_font_measure(MP_FONT_SM, st->prof.role);
        int pw = mp_clampi(tw + 24, 64, 248);
        mp_gfx_fill_round_rect_a(fb, 186, 194, pw, 30, 15, mp_rgb565(0x2B221Bu), 225u);
        mp_gfx_stroke_round_rect(fb, 186, 194, pw, 30, 15, 1, mp_rgb565(0x624D3Du), 155u);
        mp_ui_label(fb, (mp_box_t){186 + 10, 194, pw - 20, 30},
                    MP_FONT_SM, MP_ALIGN_CENTER, st->prof.role, mp_rgb565(0xDECBB6u));
    }
    draw_text_2lines_ellipsized(fb, MP_FONT_SM, 186, 236, 262, 250,
                                st->prof.bio, mp_rgb565(0xB8BEC8u));

    /* 5. Swiss hairline card footer (y=316..350, beneath baked y=309 hairline) */
    bool show_city = ((st->prefs.flags & BADGE_F_SHOW_CITY) != 0u) &&
                     !(ctx && mp_privacy_hide_location(ctx->store)) &&
                     (st->city_cache[0] != '\0');
    int contact_max_w = 380;
    if (show_city) {
        int city_w = mp_font_measure(MP_FONT_SM, st->city_cache);
        if (city_w > 176) city_w = 176;
        if (city_w < 1) city_w = 1;
        int pin_cx = 438 - city_w - 14;
        uint16_t pin_col = mp_rgb565(0xB4BCC8u);
        mp_gfx_fill_circle(fb, (float)pin_cx, 331.5f, 3.8f, pin_col, 220u);
        mp_gfx_fill_tri(fb, (float)pin_cx - 3.2f, 333.0f,
                        (float)pin_cx + 3.2f, 333.0f,
                        (float)pin_cx, 339.0f, pin_col, 220u);
        mp_gfx_fill_circle(fb, (float)pin_cx, 331.5f, 1.4f, mp_rgb565(0x1E2024u), 240u);
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 438 - city_w, 322, city_w,
                                MP_ALIGN_RIGHT, st->city_cache, mp_rgb565(0xD4DAE2u));
        contact_max_w = (438 - city_w - 28) - 58;
    }
    mp_gfx_fill_circle(fb, 46.0f, 333.0f, 6.0f, mp_rgb565(0xFF4C01u), 55u);
    mp_gfx_fill_circle(fb, 46.0f, 333.0f, 3.5f, mp_rgb565(0xFF4C01u), 255u);
    if (st->prof.contact[0] != '\0' && contact_max_w > 0) {
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 58, 322, contact_max_w,
                                MP_ALIGN_LEFT, st->prof.contact, mp_rgb565(0xB4BAC4u));
    }

    /* 6. Bottom 3 floating glass dock pills (y=395..437, centers 107/239/371,416) */
    static const int k_pill_x[3] = {47, 179, 311};
    const char *lbls[3] = {
        en ? "QR" : "亮码",
        en ? "Nearby" : "碰一碰",
        en ? "Edit" : "编辑",
    };
    const uint16_t silver = mp_rgb565(0xE6EAF0u);
    const int text_y = 415 - mp_font_line_height(MP_FONT_SM) / 2;
    for (int i = 0; i < 3; ++i) {
        if (st->pressed_id == (int8_t)(BADGE_BTN_CARD_ACT_QR + i)) {
            mp_gfx_fill_round_rect_a(fb, k_pill_x[i], 396, 120, 40, 20, MP_C_WHITE, 55u);
        }
        uint16_t fg = (i == 0) ? MP_C_WHITE : silver;
        int tw = mp_font_measure(MP_FONT_SM, lbls[i]);
        int ico_w = 16, gap = 6;
        int gx = k_pill_x[i] + (120 - (ico_w + gap + tw)) / 2;
        int icx = gx + ico_w / 2;
        if (i == 0) draw_mini_qr_hollow(fb, icx, 416, false, fg);
        else if (i == 1) draw_mini_nfc_icon(fb, icx, 416, fg);
        else draw_mini_edit_icon(fb, icx, 416, fg, fg);
        mp_font_draw(fb, MP_FONT_SM, gx + ico_w + gap, text_y, lbls[i], fg, 255u);
    }
}

static void render_card(mp_ctx_t *ctx, badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    uint8_t tid = (uint8_t)(st->prefs.theme % BADGE_THEME_COUNT);
    const badge_theme_t *th = theme_get(tid);
    bool has_bg = ((st->prefs.flags & BADGE_F_HAS_BG) != 0u &&
                   st->bg_px != NULL && st->bg_w > 0 && st->bg_h > 0);
    if (tid == 0u && !has_bg && badge_assets_ensure(&st->assets)) {
        render_card_theme0(ctx, st, fb);
        return;
    }

    uint16_t acc = mp_rgb565(th->accent);
    uint16_t ink = has_bg ? MP_C_WHITE : mp_rgb565(th->ink);
    uint16_t sub = has_bg ? MP_C_GRAY2 : mp_rgb565(th->sub);
    uint16_t pbg = has_bg ? mp_rgb565(0x181A20u) : mp_rgb565(th->pill_bg);
    uint16_t bezel = mp_rgb565(th->bezel);
    uint32_t card_rgb = has_bg ? 0x111216u : th->bg_top;

    mp_canvas_clear(fb, MP_C_BG);

    /* 1. Physical Anodized / Stock Badge Base (x=18, y=14, w=444, h=452, r=42) */
    if (has_bg) {
        draw_card_bg_photo_clipped(fb, st, BADGE_CARD_X, BADGE_CARD_Y,
                                   BADGE_CARD_W, BADGE_CARD_H, BADGE_CARD_R);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, BADGE_CARD_X, BADGE_CARD_Y,
                                     BADGE_CARD_W, BADGE_CARD_H, BADGE_CARD_R,
                                     th->bg_top, th->bg_bot);
        if (th->has_top_band) {
            draw_card_top_band(fb, BADGE_CARD_X, BADGE_CARD_Y, BADGE_CARD_W,
                               BADGE_CARD_R, 88, th->band_top, th->band_bot);
            /* Swiss white micro-grid lines framed cleanly above bio area */
            mp_gfx_hline(fb, BADGE_CARD_X + 18, 102, BADGE_CARD_W - 36, MP_C_WHITE, 46);
            mp_gfx_vline(fb, 146, 104, 114, MP_C_WHITE, 14);
            mp_gfx_vline(fb, 336, 104, 114, MP_C_WHITE, 14);
            mp_gfx_hline(fb, BADGE_CARD_X + 20, 218, BADGE_CARD_W - 40, MP_C_WHITE, 14);
        } else if (tid == 1u) {
            /* Warm Dieter Paper: vermilion accent stripe & Braun dot matrix */
            mp_gfx_fill_rect(fb, 40, 96, 28, 4, acc);
            mp_gfx_hline(fb, 40, 102, 400, bezel, 140);
            for (int gy = 0; gy < 3; ++gy) {
                for (int gx = 0; gx < 5; ++gx) {
                    mp_gfx_fill_circle(fb, (float)(396 + gx * 8), (float)(110 + gy * 8), 1.4f, ink, 55);
                }
            }
        } else if (tid == 2u) {
            /* Obsidian Titanium: brushed sheen & silver inner hairline */
            mp_gfx_stroke_round_rect(fb, BADGE_CARD_X + 6, BADGE_CARD_Y + 6,
                                     BADGE_CARD_W - 12, BADGE_CARD_H - 12,
                                     BADGE_CARD_R - 6, 1, bezel, 65);
            mp_gfx_hline(fb, 40, 100, 400, MP_C_WHITE, 28);
        } else if (tid == 3u) {
            /* Tokyo Studio: architectural grid + corner amber ticks */
            for (int gx = 64; gx <= 416; gx += 88) {
                mp_gfx_vline(fb, gx, 102, 250, bezel, 40);
            }
            mp_gfx_fill_rect(fb, 26, 118, 4, 176, acc);
            mp_gfx_hline(fb, 38, 102, 16, acc, 190);
            mp_gfx_vline(fb, 38, 102, 16, acc, 190);
            mp_gfx_hline(fb, 426, 102, 16, acc, 190);
            mp_gfx_vline(fb, 442, 102, 16, acc, 190);
        } else {
            /* Emerald Lab: technical grid & rule scale */
            mp_gfx_hline(fb, 40, 102, 400, acc, 80);
            for (int tx = 40; tx <= 440; tx += 40) {
                mp_gfx_vline(fb, tx, 98, 5, acc, 105);
            }
        }
    }

    /* Card outer CNC bevel + subtle top sheen */
    mp_gfx_stroke_round_rect(fb, BADGE_CARD_X, BADGE_CARD_Y, BADGE_CARD_W, BADGE_CARD_H,
                             BADGE_CARD_R, 1, bezel, has_bg ? 170 : 145);

    /* Specular sweep / pulse during card flip or theme switch */
    if (st->flip_ms > 0u) {
        float t = 1.0f - (float)st->flip_ms / 160.0f;
        int sx = BADGE_CARD_X + 24 + (int)(t * (float)(BADGE_CARD_W - 48));
        mp_gfx_vline(fb, sx, BADGE_CARD_Y + 42, BADGE_CARD_H - 84, MP_C_WHITE, 55);
        mp_gfx_stroke_round_rect(fb, BADGE_CARD_X, BADGE_CARD_Y, BADGE_CARD_W, BADGE_CARD_H,
                                 BADGE_CARD_R, 2, acc, (uint8_t)((1.0f - t) * 190.0f));
    } else if (st->theme_flash_ms > 0u) {
        uint8_t fa = (uint8_t)mp_clampi((int)st->theme_flash_ms, 0, 220);
        mp_gfx_stroke_round_rect(fb, BADGE_CARD_X, BADGE_CARD_Y, BADGE_CARD_W, BADGE_CARD_H,
                                 BADGE_CARD_R, 2, acc, fa);
    }

    /* 2. Machined Lanyard Slot Cutout */
    draw_lanyard_slot(fb, 240, 26, th->light_paper ? ink : MP_C_GRAY3,
                      th->light_paper ? mp_rgb565(0xB8B1A3u) : MP_C_BG);

    /* 3. Top Header Inside Pass: quiet '<', serial tag, mini QR icon pill */
    bool band_dark_ink = (!has_bg && th->light_paper);
    uint16_t hdr_ink = (!has_bg && th->has_top_band) ? MP_C_WHITE : (band_dark_ink ? ink : sub);
    if (st->pressed_id == BADGE_BTN_CARD_BACK) {
        mp_gfx_fill_circle(fb, 50.0f, 54.0f, 18.0f,
                           (!has_bg && th->has_top_band) ? MP_C_BG : pbg, 120);
    }
    mp_icon_chevron_left(fb, 50, 54, 18, hdr_ink);
    mp_font_draw(fb, MP_FONT_SM, 68, 44, th->serial_tag,
                 (!has_bg && th->has_top_band) ? MP_C_WHITE : (band_dark_ink ? sub : acc), 235);

    bool qr_p = (st->pressed_id == BADGE_BTN_CARD_QR_PILL);
    uint16_t qpill_bg = (!has_bg && th->has_top_band)
                            ? (qr_p ? MP_C_BG : mp_rgb565(0xCC3A00u))
                            : (qr_p ? acc : pbg);
    uint16_t qpill_fg = (!has_bg && th->has_top_band) ? MP_C_WHITE : (qr_p ? MP_C_WHITE : ink);
    mp_gfx_fill_round_rect_a(fb, 396, 38, 50, 36, 14, qpill_bg, 235);
    mp_gfx_stroke_round_rect(fb, 396, 38, 50, 36, 14, 1,
                             (!has_bg && th->has_top_band) ? MP_C_WHITE : bezel, 140);
    draw_mini_qr_icon(fb, 421, 56, qpill_fg, qpill_bg);

    /* 4. Asymmetric Editorial Content Layout (respects portal corner 0..4) */
    uint8_t corner = st->prefs.corner % BADGE_CORNER_COUNT;
    uint16_t crest_bg = has_bg ? mp_rgb565(0x16181Eu)
                               : (th->light_paper ? mp_rgb565(0xE6E0D4u) : pbg);
    int bio_x = 40, bio_y = 226, bio_w = 400, bio_lines = 2;
    mp_font_id_t bio_font = MP_FONT_BODY;

    if (corner == 0u || corner == 1u) {
        bool right_av = (corner == 1u);
        int acx = right_av ? 390 : 90;
        int tx = right_av ? 40 : 154;
        int tw = 286;
        mp_align_t al = right_av ? MP_ALIGN_RIGHT : MP_ALIGN_LEFT;
        draw_avatar_medallion(fb, st, acx, 160, 44, acc, crest_bg, ink, st->prof.nick);
        mp_font_id_t nf = (mp_font_measure(MP_FONT_LG, st->prof.nick) <= tw) ? MP_FONT_LG : MP_FONT_BODY;
        mp_font_draw_ellipsized(fb, nf, tx, 120, tw, al, st->prof.nick, ink);
        draw_role_pill(fb, tx, 164, tw, al, st->prof.role, card_rgb, th->accent, acc, ink,
                       !has_bg && th->light_paper);
    } else if (corner == 2u) {
        draw_avatar_medallion(fb, st, 240, 134, 38, acc, crest_bg, ink, st->prof.nick);
        mp_font_draw_ellipsized(fb, MP_FONT_LG, 40, 184, 400, MP_ALIGN_CENTER, st->prof.nick, ink);
        draw_role_pill(fb, 40, 224, 400, MP_ALIGN_CENTER, st->prof.role, card_rgb, th->accent, acc, ink,
                       !has_bg && th->light_paper);
        bio_y = 260;
        bio_font = MP_FONT_SM;
    } else {
        bool right_av = (corner == 4u);
        int acx = right_av ? 392 : 88;
        mp_align_t al = right_av ? MP_ALIGN_RIGHT : MP_ALIGN_LEFT;
        mp_font_draw_ellipsized(fb, MP_FONT_LG, 40, 108, 400, al, st->prof.nick, ink);
        draw_role_pill(fb, 40, 148, 400, al, st->prof.role, card_rgb, th->accent, acc, ink,
                       !has_bg && th->light_paper);
        draw_avatar_medallion(fb, st, acx, 244, 40, acc, crest_bg, ink, st->prof.nick);
        bio_x = right_av ? 40 : 148;
        bio_y = 198;
        bio_w = 292;
        bio_lines = 3;
        bio_font = MP_FONT_SM;
    }

    if (bio_font == MP_FONT_BODY &&
        mp_font_measure_wrapped_h(MP_FONT_BODY, bio_w, st->prof.bio) >
            2 * (mp_font_line_height(MP_FONT_BODY) + 4)) {
        bio_font = MP_FONT_SM;
    }
    if (corner == 2u && mp_font_measure(bio_font, st->prof.bio) <= bio_w) {
        mp_font_draw_aligned(fb, bio_font, bio_x, bio_y, bio_w, MP_ALIGN_CENTER, st->prof.bio, sub, 245);
    } else {
        mp_font_draw_wrapped(fb, bio_font, bio_x, bio_y, bio_w, bio_lines, st->prof.bio, sub, 245);
    }

    /* 5. Swiss-Style Bottom Metadata Hairline Strip */
    mp_gfx_hline(fb, 40, 310, 400, bezel, 120);
    bool show_city = (st->prefs.flags & BADGE_F_SHOW_CITY) &&
                     !(ctx && mp_privacy_hide_location(ctx->store)) && st->city_cache[0];
    mp_gfx_fill_circle(fb, 46.0f, 333.0f, 4.0f, acc, 255);
    int cw = 0;
    if (show_city) {
        cw = mp_clampi(mp_font_measure(MP_FONT_SM, st->city_cache) + 20, 56, 184);
    }
    if (st->prof.contact[0]) {
        int contact_w = show_city ? mp_clampi(380 - cw - 8, 140, 320) : 380;
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 58, 322, contact_w,
                                MP_ALIGN_LEFT, st->prof.contact, ink);
    }
    if (show_city) {
        int cxp = 440 - cw;
        mp_gfx_fill_round_rect(fb, cxp, 320, cw, 26, 13, pbg);
        mp_ui_label(fb, (mp_box_t){cxp + 6, 320, cw - 12, 26}, MP_FONT_SM, MP_ALIGN_CENTER,
                    st->city_cache, sub);
    }

    /* 6. Sleek Frosted Glass Floating Micro-Action Bar */
    const char *lbls[3] = {
        en ? "QR" : "亮码",
        en ? "Nearby" : "碰一碰",
        en ? "Edit" : "编辑",
    };
    for (int i = 0; i < 3; ++i) {
        mp_box_t b = k_badge_card_btns[i];
        bool pressed = (st->pressed_id == (int8_t)(BADGE_BTN_CARD_ACT_QR + i));
        uint16_t pill_fill, pill_fg, pill_bdr;
        if (i == 0) {
            pill_fill = pressed ? mp_lerp_rgb(th->accent, 0x000000u, 45u) : acc;
            pill_fg = MP_C_WHITE;
            pill_bdr = MP_C_WHITE;
        } else if (!has_bg && th->light_paper) {
            pill_fill = pressed ? mp_rgb565(0xCEC8BCu) : pbg;
            pill_fg = ink;
            pill_bdr = bezel;
        } else {
            pill_fill = pressed ? mp_lerp_rgb(card_rgb, 0xFFFFFFu, 52u)
                                : mp_lerp_rgb(card_rgb, 0xFFFFFFu, 22u);
            pill_fg = ink;
            pill_bdr = pressed ? acc : bezel;
        }
        mp_gfx_fill_round_rect_a(fb, b.x, b.y, b.w, b.h, 26, pill_fill, i == 0 ? 255 : 225);
        if (i == 0) {
            mp_gfx_stroke_round_rect(fb, b.x, b.y, b.w, b.h, 26, 1, MP_C_WHITE, 45);
        } else {
            mp_gfx_stroke_round_rect(fb, b.x, b.y, b.w, b.h, 26, 1, pill_bdr, pressed ? 185 : 62);
        }

        int tw = mp_font_measure(MP_FONT_SM, lbls[i]);
        int ico_w = 18, gap = 6;
        int gx = b.x + (b.w - (ico_w + gap + tw)) / 2;
        int gcy = b.y + b.h / 2;
        if (i == 0) draw_mini_qr_icon(fb, gx + 9, gcy, pill_fg, pill_fill);
        else if (i == 1) draw_mini_radar_icon(fb, gx + 9, gcy, pill_fg, acc);
        else draw_mini_edit_icon(fb, gx + 9, gcy, pill_fg, acc);
        mp_font_draw(fb, MP_FONT_SM, gx + ico_w + gap,
                     b.y + (b.h - mp_font_line_height(MP_FONT_SM)) / 2, lbls[i], pill_fg, 255);
    }

    /* 7. Subtle Swipe Page Indicator Dots (Card · Nearby · Edit) */
    int dx = 240 - (18 + 8 + 5 + 8 + 5) / 2;
    mp_gfx_fill_round_rect(fb, dx, 449, 18, 5, 2, acc);
    mp_gfx_fill_round_rect_a(fb, dx + 26, 449, 5, 5, 2, sub, 125);
    mp_gfx_fill_round_rect_a(fb, dx + 39, 449, 5, 5, 2, sub, 125);
}

static void render_qr(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    bool is_url = (st->prefs.flags & BADGE_F_QR_URL) && st->prof.url[0];

    draw_badge_studio_bg(fb);
    mp_compact_header(fb, en ? "Pass Back" : "名片背面", NULL, MP_C_ORANGE);
    draw_header_right_pill(fb, is_url ? "URL" : "MECARD", mp_rgb565(0xE6EAF0u),
                           MP_C_ORANGE, mp_rgb565(0x4A4F58u),
                           st->pressed_id == BADGE_BTN_HDR_RIGHT);

    /* Physical anodized back face of the CNC pass (24, 52, 432, 318, r=30) */
    mp_gfx_fill_round_rect_a(fb, 26, 56, 428, 318, 30, MP_C_BG, 115u);
    mp_gfx_fill_vgrad_round_rect(fb, 24, 52, 432, 318, 30, 0x25272Cu, 0x17191Du);
    draw_badge_microdots(fb, 36, 64, 408, 294, mp_rgb565(0x88909Cu), 35u);
    mp_gfx_stroke_round_rect(fb, 24, 52, 432, 318, 30, 1, mp_rgb565(0x4C5058u), 165u);
    draw_top_specular_rim(fb, 24, 52, 432, 318, 30, mp_rgb565(0xB8C0CCu), 70u);

    if (st->flip_ms > 0u) {
        float t = 1.0f - (float)st->flip_ms / 160.0f;
        mp_gfx_stroke_round_rect(fb, 24, 52, 432, 318, 30, 2, MP_C_ORANGE,
                                 (uint8_t)((1.0f - t) * 200.0f));
    }

    /* Sleek CNC orange accent notch bar centered at top of back face */
    mp_gfx_fill_round_rect(fb, 196, 54, 88, 4, 2, MP_C_ORANGE);

    draw_qr_matrix(fb, st, k_badge_qr_card.x, k_badge_qr_card.y, k_badge_qr_card.w,
                   22, MP_C_ORANGE, 6);

    mp_font_draw_ellipsized(fb, MP_FONT_BODY, 44, 310, 392, MP_ALIGN_CENTER,
                            st->prof.nick, MP_C_WHITE);
    const char *sub_line = is_url
        ? st->prof.url
        : (st->prof.contact[0] ? st->prof.contact
                               : (en ? "Scan with phone camera" : "手机相机扫码存入通讯录"));
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 44, 340, 392, MP_ALIGN_CENTER,
                            sub_line, mp_rgb565(0xB4BCC8u));

    draw_badge_gloss_pill(fb, k_badge_qr_flip, en ? "Front" : "返回正面",
                          false, false, st->pressed_id == BADGE_BTN_QR_FLIP);
    draw_badge_gloss_pill(fb, k_badge_qr_edit, en ? "Edit" : "手机编辑",
                          true, false, st->pressed_id == BADGE_BTN_QR_EDIT);
}

static void draw_rssi_bars(mp_canvas_t *fb, int x, int base_y, int8_t rssi)
{
    int bars = (rssi >= -54) ? 4 : (rssi >= -66) ? 3 : (rssi >= -78) ? 2 : 1;
    uint16_t lit_col = (bars >= 3) ? MP_C_OK : (bars == 2 ? MP_C_WARN : MP_C_TEXT_SEC);
    for (int i = 0; i < 4; ++i) {
        int bh = 6 + i * 4;
        mp_gfx_fill_round_rect(fb, x + i * 7, base_y - bh, 4, bh, 2,
                               (i < bars) ? lit_col : MP_C_GRAY5);
    }
}

static void render_nearby_detail(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const badge_card_t *c = &st->saved[st->view_saved_idx];
    const badge_theme_t *th = theme_get(c->theme);
    uint16_t acc = mp_rgb565(th->accent);
    uint16_t ink = mp_rgb565(th->ink);
    uint16_t sub = mp_rgb565(th->sub);
    uint16_t pbg = mp_rgb565(th->pill_bg);
    uint16_t bezel = mp_rgb565(th->bezel);

    mp_compact_header(fb, en ? "Saved Pass" : "名片详情", NULL, acc);
    char mac_tag[16];
    snprintf(mac_tag, sizeof(mac_tag), "%02X:%02X", (unsigned)c->mac[4], (unsigned)c->mac[5]);
    draw_header_right_pill(fb, mac_tag, mp_rgb565(0xB4BCC8u), 0u,
                           mp_rgb565(0x4A4F58u), false);

    mp_gfx_fill_vgrad_round_rect(fb, 24, 56, 432, 302, 32, th->bg_top, th->bg_bot);
    if (th->has_top_band) {
        draw_card_top_band(fb, 24, 56, 432, 32, 64, th->band_top, th->band_bot);
    }
    mp_gfx_stroke_round_rect(fb, 24, 56, 432, 302, 32, 1, bezel, 160);
    draw_lanyard_slot(fb, 240, 66, th->light_paper ? ink : MP_C_GRAY3,
                      th->light_paper ? mp_rgb565(0xB8B1A3u) : MP_C_BG);

    uint16_t crest_bg = th->light_paper ? mp_rgb565(0xE6E0D4u) : pbg;
    draw_avatar_medallion(fb, NULL, 86, 154, 36, acc, crest_bg, ink, c->nick);
    mp_font_draw_ellipsized(fb, MP_FONT_LG, 140, 120, 292, MP_ALIGN_LEFT, c->nick, ink);
    draw_role_pill(fb, 140, 162, 292, MP_ALIGN_LEFT, c->role, th->bg_top, th->accent, acc, ink,
                   th->light_paper);

    mp_font_draw_wrapped(fb, MP_FONT_SM, 44, 214, 392, 2, c->bio, sub, 245);
    mp_gfx_hline(fb, 44, 294, 392, bezel, 115);
    mp_gfx_fill_circle(fb, 50.0f, 322.0f, 4.0f, acc, 255);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 62, 312, c->city[0] ? 236 : 370,
                            MP_ALIGN_LEFT, c->contact, ink);
    if (c->city[0]) {
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 304, 312, 128, MP_ALIGN_RIGHT, c->city, sub);
    }

    draw_badge_gloss_pill(fb, k_badge_saved_back, en ? "Back" : "返回列表",
                          false, false, st->pressed_id == BADGE_BTN_NB_SAVED_BACK);
    draw_badge_gloss_pill(fb, k_badge_saved_del, en ? "Delete" : "删除名片",
                          false, true, st->pressed_id == BADGE_BTN_NB_SAVED_DEL);
}

static void render_nearby_radar(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;

    /* Anodized Sonar Panel (24, 56, 432, 126, r=24) */
    mp_gfx_fill_vgrad_round_rect(fb, 24, 56, 432, 126, 24, 0x22252Au, 0x16181Cu);
    draw_badge_microdots(fb, 36, 68, 408, 102, mp_rgb565(0x88909Cu), 30u);
    mp_gfx_stroke_round_rect(fb, 24, 56, 432, 126, 24, 1, mp_rgb565(0x444852u), 160u);
    draw_top_specular_rim(fb, 24, 56, 432, 126, 24, mp_rgb565(0xB8C0CCu), 75u);

    float rcx = 92.0f, rcy = 119.0f;
    uint16_t grid_col = mp_rgb565(0x444852u);
    mp_gfx_hline(fb, 46, 119, 92, grid_col, 90u);
    mp_gfx_vline(fb, 92, 73, 92, grid_col, 90u);
    mp_gfx_stroke_circle(fb, rcx, rcy, 46.0f, 1.0f, grid_col, 130u);
    mp_gfx_stroke_circle(fb, rcx, rcy, 24.0f, 1.0f, grid_col, 95u);

    float p0 = (float)(st->now_ms % 1800u) / 1800.0f;
    float p1 = (float)((st->now_ms + 900u) % 1800u) / 1800.0f;
    mp_gfx_stroke_circle(fb, rcx, rcy, 8.0f + p0 * 38.0f, 1.8f, MP_C_ORANGE,
                         (uint8_t)(210.0f * (1.0f - p0)));
    mp_gfx_stroke_circle(fb, rcx, rcy, 8.0f + p1 * 38.0f, 1.8f, MP_C_OK,
                         (uint8_t)(170.0f * (1.0f - p1)));

    float sweep = (float)(st->now_ms % 2400u) * (360.0f / 2400.0f);
    mp_gfx_arc(fb, rcx, rcy, 36.0f, 2.2f, sweep, 54.0f, MP_C_ORANGE, 165u);

    bool tx_flash = st->last_tx_ms && ((uint32_t)(st->now_ms - st->last_tx_ms) < 1600u);
    uint16_t beacon_col = tx_flash ? MP_C_ORANGE : MP_C_OK;
    mp_gfx_fill_circle(fb, rcx, rcy, tx_flash ? 10.0f : 8.0f, beacon_col, 50u);
    mp_gfx_fill_circle(fb, rcx, rcy, tx_flash ? 6.5f : 4.8f, beacon_col, 255u);

    /* Plot nearby discoveries as blips inside sonar ring */
    for (uint8_t i = 0u; i < st->nearby_count && i < BADGE_NEARBY_MAX; ++i) {
        float ang = (float)(st->nearby[i].mac[5] * 37u + i * 53u) * BADGE_DEG2RAD_F;
        float dist = (float)mp_clampi((-st->nearby[i].rssi - 35) / 2, 12, 41);
        float bx = rcx + mp_cosf(ang) * dist;
        float by = rcy + mp_sinf(ang) * dist;
        uint16_t bcol = mp_rgb565(theme_get(st->nearby[i].theme)->accent);
        mp_gfx_fill_circle(fb, bx, by, 3.8f, bcol, 255u);
    }

    /* Sonar Telemetry Readout */
    mp_gfx_fill_circle(fb, 162.0f, 80.0f, 4.5f, st->espnow_on ? MP_C_OK : MP_C_WARN, 255u);
    char hdr[48];
    if (st->nearby_count > 0u) {
        snprintf(hdr, sizeof(hdr), en ? "%u Nearby Found" : "发现 %u 位附近工牌",
                 (unsigned)st->nearby_count);
    } else {
        snprintf(hdr, sizeof(hdr), "%s", en ? "ESP-NOW Scanning" : "正在监听附近广播");
    }
    mp_font_draw_ellipsized(fb, MP_FONT_BODY, 174, 67, 266, MP_ALIGN_LEFT, hdr, MP_C_TEXT);
    const char *sub_msg = tx_flash
        ? (en ? "Beacon transmitted just now" : "刚刚已广播你的工牌")
        : (en ? "Tap Broadcast or press BOOT" : "点下方按钮或按 BOOT 广播");
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 160, 104, 280, MP_ALIGN_LEFT,
                            sub_msg, mp_rgb565(0x9EA5B0u));

    char ch_line[48];
    snprintf(ch_line, sizeof(ch_line), "CH %u  •  RX %u",
             (unsigned)st->en_st.channel, (unsigned)st->nearby_count);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 160, 136, 280, MP_ALIGN_LEFT, ch_line, MP_C_ORANGE);

    /* Peer Cards (up to 3 rows) or Anodized Empty State */
    if (st->nearby_count == 0u) {
        mp_gfx_fill_vgrad_round_rect(fb, 24, 198, 432, 152, 18, 0x1F2227u, 0x15171Bu);
        draw_badge_microdots(fb, 36, 210, 408, 128, mp_rgb565(0x88909Cu), 26u);
        mp_gfx_stroke_round_rect(fb, 24, 198, 432, 152, 18, 1, mp_rgb565(0x3E434Du), 145u);
        draw_top_specular_rim(fb, 24, 198, 432, 152, 18, mp_rgb565(0xB8C0CCu), 60u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 40, 242, 400, MP_ALIGN_CENTER,
                             en ? "No Pockets in range yet" : "附近暂无设备信号", MP_C_TEXT, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 40, 280, 400, MP_ALIGN_CENTER,
                             en ? "Bring another Pocket close to swap" : "靠近另一台 Pocket 即可自动发现",
                             mp_rgb565(0x9EA5B0u), 255u);
    } else {
        for (int i = 0; i < (int)st->nearby_count && i < 3; ++i) {
            const badge_card_t *p = &st->nearby[i];
            int ry = 190 + i * 57;
            bool row_p = (st->pressed_id == (int8_t)(BADGE_BTN_NB_SAVE0 + i));
            uint16_t p_acc = mp_rgb565(theme_get(p->theme)->accent);

            mp_gfx_fill_vgrad_round_rect(fb, 24, ry, 432, 55, 14,
                                         row_p ? 0x2E3239u : 0x22252Au,
                                         row_p ? 0x202328u : 0x16181Cu);
            mp_gfx_stroke_round_rect(fb, 24, ry, 432, 55, 14, 1,
                                     mp_rgb565(0x444852u), row_p ? 200u : 140u);
            draw_top_specular_rim(fb, 24, ry, 432, 55, 14, mp_rgb565(0xC0C7D2u), 70u);

            mp_gfx_fill_round_rect(fb, 32, ry + 11, 4, 33, 2, p_acc);

            /* Metallic mini initial badge */
            mp_gfx_fill_circle(fb, 56.0f, (float)(ry + 27), 15.0f, mp_rgb565(0x2B2E34u), 255u);
            mp_gfx_stroke_circle(fb, 56.0f, (float)(ry + 27), 15.0f, 1.0f, p_acc, 180u);
            char p_init[5];
            extract_first_utf8_upper(p->nick, p_init);
            mp_font_draw_aligned(fb, MP_FONT_SM, 41,
                                 ry + 27 - mp_font_line_height(MP_FONT_SM) / 2,
                                 30, MP_ALIGN_CENTER, p_init, mp_rgb565(0xE6EAF0u), 255u);

            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 78, ry + 3, 226, MP_ALIGN_LEFT,
                                    p->nick, MP_C_TEXT);
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 78, ry + 31, 226, MP_ALIGN_LEFT,
                                    p->role, mp_rgb565(0x9EA5B0u));
            draw_rssi_bars(fb, 312, ry + 36, p->rssi);

            bool saved = badge_is_mac_saved(st, p->mac);
            if (saved) {
                mp_gfx_fill_vgrad_round_rect(fb, 354, ry + 10, 90, 34, 17, 0x1A3A28u, 0x11281Bu);
                mp_gfx_stroke_round_rect(fb, 354, ry + 10, 90, 34, 17, 1, MP_C_OK, 145u);
                mp_ui_label(fb, (mp_box_t){358, ry + 10, 82, 34}, MP_FONT_SM, MP_ALIGN_CENTER,
                            en ? "Saved" : "已存", MP_C_OK);
            } else {
                mp_gfx_fill_vgrad_round_rect(fb, 354, ry + 10, 90, 34, 17,
                                             row_p ? 0xD83800u : 0xFF5610u,
                                             row_p ? 0xB82E00u : 0xDC3A00u);
                draw_top_specular_rim(fb, 354, ry + 10, 90, 34, 17, mp_rgb565(0xFF9B68u), 105u);
                mp_ui_label(fb, (mp_box_t){358, ry + 10, 82, 34}, MP_FONT_SM, MP_ALIGN_CENTER,
                            en ? "Save" : "收藏", MP_C_WHITE);
            }
        }
    }

    draw_badge_gloss_pill(fb, k_badge_nb_bcast,
                          en ? "Broadcast My Card (BOOT)" : "广播我的名片 (BOOT)",
                          true, false, st->pressed_id == BADGE_BTN_NB_BCAST);
}

static void render_nearby_wallet(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    if (st->saved_count == 0u) {
        mp_gfx_fill_vgrad_round_rect(fb, 32, 136, 416, 172, 24, 0x22252Au, 0x16181Cu);
        draw_badge_microdots(fb, 44, 148, 392, 148, mp_rgb565(0x88909Cu), 30u);
        mp_gfx_stroke_round_rect(fb, 32, 136, 416, 172, 24, 1, mp_rgb565(0x444852u), 160u);
        draw_top_specular_rim(fb, 32, 136, 416, 172, 24, mp_rgb565(0xB8C0CCu), 70u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 48, 188, 384, MP_ALIGN_CENTER,
                             en ? "Wallet is empty" : "名片夹为空", MP_C_TEXT, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 48, 228, 384, MP_ALIGN_CENTER,
                             en ? "Save nearby cards to collect them here" : "在附近雷达点击名片即可收藏",
                             mp_rgb565(0x9EA5B0u), 255u);
        return;
    }

    int max_s = badge_wallet_max_scroll(st);
    int scroll = mp_clampi(st->wallet_scroll, 0, max_s);
    mp_rect_t saved_clip = fb->clip;
    mp_canvas_set_clip(fb, 0, BADGE_WALLET_TOP, MP_LCD_W, BADGE_WALLET_VIEW_H);

    for (uint8_t i = 0u; i < st->saved_count; ++i) {
        int ry = BADGE_WALLET_Y0 + (int)i * BADGE_WALLET_STRIDE - scroll;
        if (ry + BADGE_WALLET_CARD_H < BADGE_WALLET_TOP || ry >= BADGE_WALLET_BOT) continue;

        const badge_card_t *c = &st->saved[i];
        const badge_theme_t *th = theme_get(c->theme);
        uint16_t acc = mp_rgb565(th->accent);
        uint16_t ink = mp_rgb565(th->ink);
        uint16_t sub = mp_rgb565(th->sub);
        uint16_t pbg = mp_rgb565(th->pill_bg);
        uint16_t bezel = mp_rgb565(th->bezel);

        mp_gfx_fill_vgrad_round_rect(fb, BADGE_WALLET_CARD_X, ry, BADGE_WALLET_CARD_W,
                                     BADGE_WALLET_CARD_H, 18, th->bg_top, th->bg_bot);
        mp_gfx_stroke_round_rect(fb, BADGE_WALLET_CARD_X, ry, BADGE_WALLET_CARD_W,
                                 BADGE_WALLET_CARD_H, 18, 1, bezel, 145);
        mp_gfx_fill_round_rect(fb, BADGE_WALLET_CARD_X + 10, ry + 16, 4, 60, 2, acc);

        draw_avatar_medallion(fb, NULL, BADGE_WALLET_CARD_X + 46, ry + 46, 24, acc,
                              th->light_paper ? mp_rgb565(0xE6E0D4u) : pbg, ink, c->nick);
        mp_font_draw_ellipsized(fb, MP_FONT_BODY, BADGE_WALLET_CARD_X + 82, ry + 10, 296,
                                MP_ALIGN_LEFT, c->nick, ink);
        mp_font_draw_ellipsized(fb, MP_FONT_SM, BADGE_WALLET_CARD_X + 82, ry + 39, 296,
                                MP_ALIGN_LEFT, c->role, th->light_paper ? ink : acc);
        mp_font_draw_ellipsized(fb, MP_FONT_SM, BADGE_WALLET_CARD_X + 82, ry + 62, 296,
                                MP_ALIGN_LEFT, c->contact[0] ? c->contact : c->city, sub);
        mp_icon_chevron_right(fb, BADGE_WALLET_CARD_X + BADGE_WALLET_CARD_W - 22, ry + 46, 16, sub);
    }

    fb->clip = saved_clip;

    /* 4px kinetic scrollbar */
    if (max_s > 0) {
        int track_y = BADGE_WALLET_TOP + 8;
        int track_h = BADGE_WALLET_VIEW_H - 16;
        int total_h = (BADGE_WALLET_Y0 - BADGE_WALLET_TOP) + (int)st->saved_count * BADGE_WALLET_STRIDE;
        int thumb_h = mp_clampi((track_h * BADGE_WALLET_VIEW_H) / total_h, 38, track_h);
        int thumb_y = track_y + ((track_h - thumb_h) * scroll) / max_s;
        mp_gfx_fill_round_rect_a(fb, 464, track_y, 4, track_h, 2, MP_C_GRAY5, 110);
        mp_gfx_fill_round_rect(fb, 464, thumb_y, 4, thumb_h, 2, MP_C_ORANGE);
    }
}

static void render_nearby(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    draw_badge_studio_bg(fb);

    if (st->view_saved_idx >= 0 && st->view_saved_idx < (int)st->saved_count) {
        render_nearby_detail(ctx, st, fb);
        return;
    }

    char chb[16];
    snprintf(chb, sizeof(chb), "CH %u%s", (unsigned)st->en_st.channel, st->en_st.sta_bound ? "*" : "");
    mp_compact_header(fb, en ? "Nearby" : "附近工牌", NULL, MP_C_ORANGE);
    draw_header_right_pill(fb, chb,
                           st->en_st.sta_bound ? MP_C_TEXT_SEC : mp_rgb565(0xE6EAF0u),
                           st->en_st.sta_bound ? MP_C_TEXT_SEC : MP_C_ORANGE,
                           mp_rgb565(0x4A4F58u),
                           st->pressed_id == BADGE_BTN_HDR_RIGHT);

    if (st->nearby_sub == 0u) render_nearby_radar(ctx, st, fb);
    else render_nearby_wallet(ctx, st, fb);

    /* Recessed brushed-metal segmented dock cradle (y=426..464, safely inside R60 bezel) */
    mp_gfx_fill_vgrad_round_rect(fb, 32, 426, 416, 38, 19, 0x16181Cu, 0x1F2227u);
    mp_gfx_stroke_round_rect(fb, 32, 426, 416, 38, 19, 1, mp_rgb565(0x3E434Du), 165u);

    char t0[24], t1[32];
    snprintf(t0, sizeof(t0), "%s", en ? "Radar" : "附近雷达");
    snprintf(t1, sizeof(t1), "%s (%u)", en ? "Wallet" : "名片夹", (unsigned)st->saved_count);
    const char *seg_labels[2] = {t0, t1};
    const int seg_x[2] = {36, 242};
    const int seg_w = 202;
    for (int i = 0; i < 2; ++i) {
        bool active = (i == (int)st->nearby_sub);
        if (active) {
            mp_gfx_fill_vgrad_round_rect(fb, seg_x[i], 429, seg_w, 32, 16, 0xFF5610u, 0xDC3A00u);
            draw_top_specular_rim(fb, seg_x[i], 429, seg_w, 32, 16, mp_rgb565(0xFF9B68u), 110u);
        }
        mp_ui_label(fb, (mp_box_t){seg_x[i] + 8, 429, seg_w - 16, 32},
                    MP_FONT_SM, MP_ALIGN_CENTER, seg_labels[i],
                    active ? MP_C_WHITE : mp_rgb565(0x9EA5B0u));
    }
}

static void render_edit(mp_ctx_t *ctx, const badge_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;

    draw_badge_studio_bg(fb);
    mp_compact_header(fb, en ? "Phone Editor" : "手机编辑", NULL, MP_C_ORANGE);
    if (st->portal_on) {
        draw_header_right_pill(fb, en ? "Stop" : "停止", MP_C_DANGER_TEXT,
                               MP_C_STOP, MP_C_STOP, st->pressed_id == BADGE_BTN_HDR_RIGHT);
    }

    bool lan_on = st->portal_on && !st->portal_hotspot;
    bool ap_on = st->portal_on && st->portal_hotspot;
    draw_badge_gloss_pill(fb, k_badge_ed_lan, en ? "Same Wi-Fi" : "同 Wi-Fi",
                          lan_on, false, st->pressed_id == BADGE_BTN_ED_LAN);
    draw_badge_gloss_pill(fb, k_badge_ed_ap, en ? "Hotspot" : "开热点",
                          ap_on, false, st->pressed_id == BADGE_BTN_ED_AP);

    bool show_portal_qr = (st->portal_on && st->qr_size > 0);
    int card_y = show_portal_qr ? 108 : 110;
    int card_h = show_portal_qr ? 224 : 214;
    mp_gfx_fill_vgrad_round_rect(fb, 24, card_y, 432, card_h, 22, 0x22252Au, 0x16181Cu);
    draw_badge_microdots(fb, 36, card_y + 12, 408, card_h - 24, mp_rgb565(0x88909Cu), 35u);
    mp_gfx_stroke_round_rect(fb, 24, card_y, 432, card_h, 22, 1, mp_rgb565(0x464B55u), 160u);
    draw_top_specular_rim(fb, 24, card_y, 432, card_h, 22, mp_rgb565(0xB8C0CCu), 75u);

    if (show_portal_qr) {
        draw_qr_matrix(fb, st, 140, 113, 200, 18, MP_C_ORANGE, 4);
        if (st->http_st.ap_active && !st->http_st.ap_connected && st->http_st.ap_ssid[0]) {
            char line[72];
            snprintf(line, sizeof(line), "%s / %s", st->http_st.ap_ssid, st->http_st.ap_pass);
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 28, 314, 424, MP_ALIGN_CENTER,
                                    line, mp_rgb565(0xB4BCC8u));
        } else if (st->http_st.wifi_url[0]) {
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 28, 314, 424, MP_ALIGN_CENTER,
                                    st->http_st.wifi_url, mp_rgb565(0xB4BCC8u));
        }
    } else {
        mp_gfx_fill_circle(fb, 240.0f, 152.0f, 28.0f, MP_C_ORANGE, 50u);
        mp_gfx_stroke_circle(fb, 240.0f, 152.0f, 27.5f, 1.0f, MP_C_ORANGE, 90u);
        mp_gfx_fill_circle(fb, 240.0f, 152.0f, 22.0f, mp_rgb565(0x2B1912u), 255u);
        mp_gfx_stroke_circle(fb, 240.0f, 152.0f, 22.0f, 1.0f, MP_C_ORANGE, 140u);
        draw_mini_qr_hollow(fb, 240, 152, true, MP_C_ORANGE);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 40, 186, 400, MP_ALIGN_CENTER,
                             en ? "Edit Badge From Phone" : "手机扫码编辑工牌", MP_C_TEXT, 255u);
        mp_font_draw_wrapped(fb, MP_FONT_SM, 44, 222, 392, 2,
                             en ? "Customize profile, upload photos or reorder desktop icons."
                                : "修改名片资料、上传头像背景，或拖拽排序桌面图标。",
                             mp_rgb565(0x9EA5B0u), 240u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 40, 286, 400, MP_ALIGN_CENTER,
                             en ? "Pick Wi-Fi or Hotspot above to start" : "选择上方连接方式即可开始",
                             MP_C_ORANGE, 220u);
    }

    bool sc = (st->prefs.flags & BADGE_F_SHOW_CITY) != 0u;
    bool ka = (st->prefs.flags & BADGE_F_KEEP_AWAKE) != 0u;
    mp_box_t rows[2] = {k_badge_ed_city, k_badge_ed_awake};
    const char *r_lbls[2] = {
        en ? "Show City" : "显示城市",
        en ? "Keep Awake" : "常亮展示",
    };
    bool r_vals[2] = {sc, ka};
    for (int i = 0; i < 2; ++i) {
        mp_box_t r = rows[i];
        bool rp = (st->pressed_id == (int8_t)(BADGE_BTN_ED_CITY + i));
        mp_gfx_fill_vgrad_round_rect(fb, r.x, r.y, r.w, r.h, 26,
                                     rp ? 0x2C3038u : 0x202328u,
                                     rp ? 0x202328u : 0x17191Du);
        mp_gfx_stroke_round_rect(fb, r.x, r.y, r.w, r.h, 26, 1,
                                 mp_rgb565(0x3E434Du), rp ? 210u : 155u);
        draw_top_specular_rim(fb, r.x, r.y, r.w, r.h, 26, mp_rgb565(0xB8C0CCu), 65u);
        mp_ui_label(fb, (mp_box_t){r.x + 22, r.y, r.w - 150, r.h}, MP_FONT_BODY,
                    MP_ALIGN_LEFT, r_lbls[i], MP_C_TEXT);
        mp_ui_toggle(fb, r.x + r.w - 114, r.y + (r.h - 48) / 2, r_vals[i]);
    }
}

void badge_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    badge_state_t *st = (badge_state_t *)state;
    if (!st || !fb) return;
    switch (st->tab) {
    case BADGE_TAB_CARD:   render_card(ctx, st, fb); return;
    case BADGE_TAB_QR:     render_qr(ctx, st, fb); return;
    case BADGE_TAB_NEARBY: render_nearby(ctx, st, fb); return;
    case BADGE_TAB_EDIT:   render_edit(ctx, st, fb); return;
    }
}
