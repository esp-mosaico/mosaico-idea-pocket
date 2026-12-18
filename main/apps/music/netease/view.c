// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

static void fmt_mmss(uint32_t ms, char *out, size_t cap)
{
    uint32_t sec = (ms + 500u) / 1000u;
    uint32_t m = sec / 60u;
    uint32_t s = sec % 60u;
    if (m > 99u) m = 99u;
    snprintf(out, cap, "%02lu:%02lu", (unsigned long)m, (unsigned long)s);
}

/* ---- Crisp Vector Glyphs (1:1 bt-speaker) ---- */

static void draw_speaker_icon(mp_canvas_t *fb, float cx, float cy, float scale,
                              uint8_t vol_pct, bool muted, uint16_t col)
{
    const float ox = cx - 24.0f * scale;
    const float oy = cy - 24.0f * scale;
    if (muted || vol_pct == 0u) {
        const float x0 = ox + 7.7f * scale;
        const float x1 = ox + 18.1f * scale;
        const float x2 = ox + 35.6f * scale;
        mp_gfx_fill_rect(fb, (int)ncm_iroundf(x0), (int)ncm_iroundf(oy + 15.0f * scale),
                         (int)ncm_iroundf(x1 - x0), (int)ncm_iroundf(18.0f * scale), col);
        mp_gfx_fill_tri(fb, x1 - 1.0f, oy + 15.0f * scale,
                        x2, oy + 4.5f * scale,
                        x2, oy + 43.0f * scale, col, 255u);
        mp_gfx_fill_tri(fb, x1 - 1.0f, oy + 15.0f * scale,
                        x1 - 1.0f, oy + 33.0f * scale,
                        x2, oy + 43.0f * scale, col, 255u);
        mp_gfx_line(fb, ox + 8.5f * scale, oy + 4.5f * scale,
                    ox + 41.5f * scale, oy + 43.5f * scale, 4.4f * scale, col, 255u);
        return;
    }

    const float bx0 = ox + 4.0f * scale;
    const float bx1 = ox + 12.0f * scale;
    const float cx2 = ox + 28.0f * scale;
    mp_gfx_fill_rect(fb, (int)ncm_iroundf(bx0), (int)ncm_iroundf(oy + 15.0f * scale),
                     (int)ncm_iroundf(bx1 - bx0), (int)ncm_iroundf(18.0f * scale), col);
    mp_gfx_fill_tri(fb, bx1 - 0.5f, oy + 15.0f * scale,
                    cx2, oy + 6.0f * scale,
                    cx2, oy + 42.0f * scale, col, 255u);
    mp_gfx_fill_tri(fb, bx1 - 0.5f, oy + 15.0f * scale,
                    bx1 - 0.5f, oy + 33.0f * scale,
                    cx2, oy + 42.0f * scale, col, 255u);

    const float wcx = ox + 28.0f * scale;
    const float lw = 2.7f * scale;
    if (vol_pct < 45u) {
        const float r1 = 10.5f * scale;
        mp_gfx_line(fb, wcx + r1 * 0.72f, cy - r1 * 0.65f, wcx + r1 * 0.96f, cy, lw, col, 255u);
        mp_gfx_line(fb, wcx + r1 * 0.96f, cy, wcx + r1 * 0.72f, cy + r1 * 0.65f, lw, col, 255u);
    } else {
        const float r1 = 7.5f * scale;
        const float r2 = 13.0f * scale;
        mp_gfx_line(fb, wcx + r1 * 0.65f, cy - r1 * 0.55f, wcx + r1 * 0.92f, cy, lw, col, 255u);
        mp_gfx_line(fb, wcx + r1 * 0.92f, cy, wcx + r1 * 0.65f, cy + r1 * 0.55f, lw, col, 255u);
        mp_gfx_line(fb, wcx + r2 * 0.66f, cy - r2 * 0.68f, wcx + r2 * 0.95f, cy - r2 * 0.24f, lw, col, 255u);
        mp_gfx_line(fb, wcx + r2 * 0.95f, cy - r2 * 0.24f, wcx + r2 * 0.95f, cy + r2 * 0.24f, lw, col, 255u);
        mp_gfx_line(fb, wcx + r2 * 0.95f, cy + r2 * 0.24f, wcx + r2 * 0.66f, cy + r2 * 0.68f, lw, col, 255u);
    }
}

static void draw_heart_icon(mp_canvas_t *fb, float cx, float cy, float size,
                            bool filled, uint16_t col)
{
    float r = size * 0.27f;
    if (filled) {
        mp_gfx_fill_circle(fb, cx - r * 0.85f, cy - r * 0.45f, r, col, 255u);
        mp_gfx_fill_circle(fb, cx + r * 0.85f, cy - r * 0.45f, r, col, 255u);
        mp_gfx_fill_tri(fb, cx - r * 1.72f, cy - r * 0.10f,
                        cx + r * 1.72f, cy - r * 0.10f,
                        cx, cy + r * 1.85f, col, 255u);
    } else {
        mp_gfx_line(fb, cx - r * 1.50f, cy - r * 0.20f, cx, cy + r * 1.60f, 2.8f, col, 255u);
        mp_gfx_line(fb, cx + r * 1.50f, cy - r * 0.20f, cx, cy + r * 1.60f, 2.8f, col, 255u);
        mp_gfx_line(fb, cx - r * 1.50f, cy - r * 0.20f, cx - r * 0.70f, cy - r * 1.00f, 2.8f, col, 255u);
        mp_gfx_line(fb, cx - r * 0.70f, cy - r * 1.00f, cx, cy - r * 0.30f, 2.8f, col, 255u);
        mp_gfx_line(fb, cx + r * 1.50f, cy - r * 0.20f, cx + r * 0.70f, cy - r * 1.00f, 2.8f, col, 255u);
        mp_gfx_line(fb, cx + r * 0.70f, cy - r * 1.00f, cx, cy - r * 0.30f, 2.8f, col, 255u);
    }
}

static void draw_prev_icon(mp_canvas_t *fb, float cx, float cy, float scale, uint16_t col)
{
    /* Standard track-previous icon: |◄ */
    const int bx = (int)ncm_iroundf(cx - 12.5f * scale);
    const int by = (int)ncm_iroundf(cy - 10.5f * scale);
    const int bw = (int)ncm_iroundf(3.2f * scale);
    const int bh = (int)ncm_iroundf(21.0f * scale);
    mp_gfx_fill_round_rect(fb, bx, by, bw < 2 ? 2 : bw, bh, 1, col);
    mp_gfx_fill_tri(fb, cx - 7.5f * scale, cy,
                    cx + 12.0f * scale, cy - 10.8f * scale,
                    cx + 12.0f * scale, cy + 10.8f * scale, col, 255u);
}

static void draw_next_icon(mp_canvas_t *fb, float cx, float cy, float scale, uint16_t col)
{
    /* Standard track-next icon: ►| */
    const int bx = (int)ncm_iroundf(cx + 9.2f * scale);
    const int by = (int)ncm_iroundf(cy - 10.5f * scale);
    const int bw = (int)ncm_iroundf(3.2f * scale);
    const int bh = (int)ncm_iroundf(21.0f * scale);
    mp_gfx_fill_tri(fb, cx + 7.5f * scale, cy,
                    cx - 12.0f * scale, cy - 10.8f * scale,
                    cx - 12.0f * scale, cy + 10.8f * scale, col, 255u);
    mp_gfx_fill_round_rect(fb, bx, by, bw < 2 ? 2 : bw, bh, 1, col);
}

static void draw_play_icon(mp_canvas_t *fb, float cx, float cy, float scale, uint16_t col)
{
    const float ox = cx - 24.0f * scale;
    const float oy = cy - 24.0f * scale;
    mp_gfx_fill_tri(fb, ox + 17.0f * scale, oy + 12.7f * scale,
                    ox + 17.0f * scale, oy + 35.3f * scale,
                    ox + 36.5f * scale, cy, col, 255u);
}

static void draw_pause_icon(mp_canvas_t *fb, float cx, float cy, float scale, uint16_t col)
{
    const int bw = (int)ncm_iroundf(6.0f * scale);
    const int bh = (int)ncm_iroundf(20.0f * scale);
    const int gap = (int)ncm_iroundf(4.0f * scale);
    const int y0 = (int)ncm_iroundf(cy) - bh / 2;
    const int cxi = (int)ncm_iroundf(cx);
    mp_gfx_fill_rect(fb, cxi - gap / 2 - bw, y0, bw, bh, col);
    mp_gfx_fill_rect(fb, cxi + gap / 2, y0, bw, bh, col);
}

static void draw_list_icon(mp_canvas_t *fb, float cx, float cy, uint16_t col)
{
    /* Sleek playlist-note glyph (≡♪) matching approved NetEase mockup */
    mp_gfx_line(fb, cx - 12.0f, cy - 8.0f, cx + 11.0f, cy - 8.0f, 2.2f, col, 245u);
    mp_gfx_line(fb, cx - 12.0f, cy - 1.0f, cx + 11.0f, cy - 1.0f, 2.2f, col, 245u);
    mp_gfx_line(fb, cx - 12.0f, cy + 6.0f, cx + 1.0f, cy + 6.0f, 2.2f, col, 245u);
    /* Crisp eighth-note at bottom-right */
    mp_gfx_fill_circle(fb, cx + 6.5f, cy + 8.0f, 3.3f, col, 255u);
    mp_gfx_line(fb, cx + 9.2f, cy + 7.5f, cx + 9.2f, cy - 2.0f, 2.1f, col, 255u);
    mp_gfx_line(fb, cx + 9.2f, cy - 2.0f, cx + 13.8f, cy + 0.5f, 2.1f, col, 255u);
}

static void draw_radio_trans_icon(mp_canvas_t *fb, float cx, float cy, uint16_t col)
{
    /* Minimalist retro transistor radio glyph matching approved NetEase mockup */
    int ix = (int)ncm_iroundf(cx);
    int iy = (int)ncm_iroundf(cy);
    mp_gfx_line(fb, cx - 8.0f, cy - 5.5f, cx + 8.0f, cy - 12.5f, 2.0f, col, 240u);
    mp_gfx_stroke_round_rect(fb, ix - 13, iy - 6, 26, 17, 4, 2, col, 255u);
    mp_gfx_stroke_circle(fb, cx - 5.0f, cy + 2.5f, 4.0f, 1.8f, col, 240u);
    mp_gfx_line(fb, cx + 3.0f, cy - 0.5f, cx + 8.5f, cy - 0.5f, 1.8f, col, 220u);
    mp_gfx_line(fb, cx + 3.0f, cy + 4.5f, cx + 8.5f, cy + 4.5f, 1.8f, col, 220u);
}

static void draw_fm_tile_icon(mp_canvas_t *fb, float cx, float cy, uint16_t col)
{
    mp_gfx_fill_circle(fb, cx, cy, 3.2f, col, 255u);
    mp_gfx_arc(fb, cx, cy, 8.2f, 2.1f, 45.0f, 90.0f, col, 235u);
    mp_gfx_arc(fb, cx, cy, 8.2f, 2.1f, 225.0f, 90.0f, col, 235u);
    mp_gfx_arc(fb, cx, cy, 13.5f, 2.1f, 45.0f, 90.0f, col, 175u);
    mp_gfx_arc(fb, cx, cy, 13.5f, 2.1f, 225.0f, 90.0f, col, 175u);
}

static void draw_disc_tile_icon(mp_canvas_t *fb, float cx, float cy, uint16_t col, uint16_t hole_col)
{
    mp_gfx_fill_circle(fb, cx, cy, 11.5f, col, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 8.0f, 1.0f, hole_col, 160u);
    mp_gfx_fill_circle(fb, cx, cy, 3.6f, hole_col, 255u);
}

static void draw_chart_tile_icon(mp_canvas_t *fb, float cx, float cy, uint16_t col)
{
    int ix = mp_ifloorf(cx + 0.5f);
    int iy = mp_ifloorf(cy + 0.5f);
    mp_gfx_fill_round_rect(fb, ix - 10, iy - 1, 5, 11, 2, col);
    mp_gfx_fill_round_rect(fb, ix - 2, iy - 9, 5, 19, 2, col);
    mp_gfx_fill_round_rect(fb, ix + 6, iy - 5, 5, 15, 2, col);
}

/* ---- Photorealistic Vinyl + Tonearm Bilinear Samplers (Zero double) ---- */

static inline uint16_t sample_vinyl_bilinear_q16(const ncm_vinyl_assets_t *a,
                                                 int32_t u_q16, int32_t v_q16, uint8_t *out_a)
{
    const int ix = u_q16 >> 16;
    const int iy = v_q16 >> 16;
    if (ix < 0 || ix >= NCM_ASSET_VINYL_DIM - 1 || iy < 0 || iy >= NCM_ASSET_VINYL_DIM - 1) {
        *out_a = 0u;
        return 0u;
    }
    const uint32_t fx = (uint32_t)(u_q16 & 0xFFFF) >> 8;
    const uint32_t fy = (uint32_t)(v_q16 & 0xFFFF) >> 8;
    const size_t idx = (size_t)iy * NCM_ASSET_VINYL_DIM + (size_t)ix;

    const uint32_t a00 = a->vinyl_alpha[idx];
    const uint32_t a10 = a->vinyl_alpha[idx + 1u];
    const uint32_t a01 = a->vinyl_alpha[idx + NCM_ASSET_VINYL_DIM];
    const uint32_t a11 = a->vinyl_alpha[idx + NCM_ASSET_VINYL_DIM + 1u];
    if ((a00 | a10 | a01 | a11) == 0u) {
        *out_a = 0u;
        return 0u;
    }

    const uint32_t invx = 256u - fx;
    const uint32_t invy = 256u - fy;
    const uint32_t w00 = invx * invy;
    const uint32_t w10 = fx * invy;
    const uint32_t w01 = invx * fy;
    const uint32_t w11 = fx * fy;

    if ((a00 & a10 & a01 & a11) == 255u) {
        *out_a = 255u;
    } else {
        const uint32_t av = (a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11 + 32768u) >> 16;
        *out_a = (uint8_t)(av > 255u ? 255u : av);
    }

    const uint16_t p00 = a->vinyl_rgb565[idx];
    const uint16_t p10 = a->vinyl_rgb565[idx + 1u];
    const uint16_t p01 = a->vinyl_rgb565[idx + NCM_ASSET_VINYL_DIM];
    const uint16_t p11 = a->vinyl_rgb565[idx + NCM_ASSET_VINYL_DIM + 1u];

    const uint32_t r = (((p00 >> 11) & 0x1Fu) * w00 + ((p10 >> 11) & 0x1Fu) * w10 +
                        ((p01 >> 11) & 0x1Fu) * w01 + ((p11 >> 11) & 0x1Fu) * w11 + 32768u) >> 16;
    const uint32_t g = (((p00 >> 5) & 0x3Fu) * w00 + ((p10 >> 5) & 0x3Fu) * w10 +
                        ((p01 >> 5) & 0x3Fu) * w01 + ((p11 >> 5) & 0x3Fu) * w11 + 32768u) >> 16;
    const uint32_t b = ((p00 & 0x1Fu) * w00 + (p10 & 0x1Fu) * w10 +
                        (p01 & 0x1Fu) * w01 + (p11 & 0x1Fu) * w11 + 32768u) >> 16;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t sample_cover_bilinear_q16(const uint16_t *cover, int w, int h,
                                                 int32_t u_q16, int32_t v_q16)
{
    if (w < 2 || h < 2) {
        int ix = mp_clampi((u_q16 + 0x8000) >> 16, 0, w - 1);
        int iy = mp_clampi((v_q16 + 0x8000) >> 16, 0, h - 1);
        return cover[(size_t)iy * (size_t)w + (size_t)ix];
    }
    const int32_t max_u = (w - 1) << 16;
    const int32_t max_v = (h - 1) << 16;
    if (u_q16 < 0) u_q16 = 0;
    else if (u_q16 > max_u) u_q16 = max_u;
    if (v_q16 < 0) v_q16 = 0;
    else if (v_q16 > max_v) v_q16 = max_v;

    int ix = u_q16 >> 16;
    int iy = v_q16 >> 16;
    uint32_t fx = (uint32_t)(u_q16 & 0xFFFF) >> 8;
    uint32_t fy = (uint32_t)(v_q16 & 0xFFFF) >> 8;
    if (ix >= w - 1) { ix = w - 2; fx = 255u; }
    if (iy >= h - 1) { iy = h - 2; fy = 255u; }

    const uint32_t invx = 256u - fx;
    const uint32_t invy = 256u - fy;
    const uint32_t w00 = invx * invy;
    const uint32_t w10 = fx * invy;
    const uint32_t w01 = invx * fy;
    const uint32_t w11 = fx * fy;

    const size_t idx = (size_t)iy * (size_t)w + (size_t)ix;
    const uint16_t p00 = cover[idx];
    const uint16_t p10 = cover[idx + 1u];
    const uint16_t p01 = cover[idx + (size_t)w];
    const uint16_t p11 = cover[idx + (size_t)w + 1u];

    const uint32_t r = (((p00 >> 11) & 0x1Fu) * w00 + ((p10 >> 11) & 0x1Fu) * w10 +
                        ((p01 >> 11) & 0x1Fu) * w01 + ((p11 >> 11) & 0x1Fu) * w11 + 32768u) >> 16;
    const uint32_t g = (((p00 >> 5) & 0x3Fu) * w00 + ((p10 >> 5) & 0x3Fu) * w10 +
                        ((p01 >> 5) & 0x3Fu) * w01 + ((p11 >> 5) & 0x3Fu) * w11 + 32768u) >> 16;
    const uint32_t b = ((p00 & 0x1Fu) * w00 + (p10 & 0x1Fu) * w10 +
                        (p01 & 0x1Fu) * w01 + (p11 & 0x1Fu) * w11 + 32768u) >> 16;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void draw_vinyl_disc(mp_canvas_t *fb, ncm_state_t *st)
{
    if (!fb || !fb->pixels) return;
    if (!ncm_vinyl_assets_ensure(&st->assets)) return;

    const float cx = (float)NCM_VINYL_CX + st->swipe_dx;
    const float cy = (float)NCM_VINYL_CY;

    const float ca_f = mp_cosf(-st->disc_rad);
    const float sa_f = mp_sinf(-st->disc_rad);
    const int32_t ca_q = ncm_iroundf(ca_f * 65536.0f);
    const int32_t sa_q = ncm_iroundf(sa_f * 65536.0f);

    const bool has_cover = (st->cover_px != NULL && st->cover_w > 0 && st->cover_h > 0);
    const float cov_su = has_cover ? ((float)st->cover_w / (2.0f * (float)NCM_COVER_R)) : 1.0f;
    const float cov_sv = has_cover ? ((float)st->cover_h / (2.0f * (float)NCM_COVER_R)) : 1.0f;
    const int32_t ccu_q = ncm_iroundf(ca_f * cov_su * 65536.0f);
    const int32_t scu_q = ncm_iroundf(sa_f * cov_su * 65536.0f);
    const int32_t ccv_q = ncm_iroundf(ca_f * cov_sv * 65536.0f);
    const int32_t scv_q = ncm_iroundf(sa_f * cov_sv * 65536.0f);
    const int32_t vc_q = (NCM_ASSET_VINYL_DIM / 2) << 16;
    const int32_t cov_cu_q = ncm_iroundf(((float)st->cover_w * 0.5f - 0.5f) * 65536.0f);
    const int32_t cov_cv_q = ncm_iroundf(((float)st->cover_h * 0.5f - 0.5f) * 65536.0f);

    const uint16_t *const vrgb = st->assets.vinyl_rgb565;
    const uint8_t *const valpha = st->assets.vinyl_alpha;
    const int32_t r_out2 = (NCM_VINYL_R + 1) * (NCM_VINYL_R + 1);
    const int32_t r_out_nn2 = (NCM_VINYL_R - 3) * (NCM_VINYL_R - 3);
    const int32_t r_lbl2 = (NCM_LABEL_R + 1) * (NCM_LABEL_R + 1);
    const int32_t r_lbl_in2 = (NCM_LABEL_R - 1) * (NCM_LABEL_R - 1);
    const int32_t r_lbl_aa2 = (NCM_LABEL_R - 3) * (NCM_LABEL_R - 3);
    const int32_t r_cov_seam2 = (NCM_COVER_R + 2) * (NCM_COVER_R + 2);
    const int32_t r_cov2 = NCM_COVER_R * NCM_COVER_R;
    const int32_t r_cov_aa2 = (NCM_COVER_R - 2) * (NCM_COVER_R - 2);
    const bool fast_spin = (ncm_fabsf(st->disc_omega) > 0.5f) && st->cover_w >= 64 && st->cover_h >= 64;
    const uint16_t lbl_groove = mp_rgb565_rgb(204u, 58u, 0u);

    int y0 = mp_ifloorf(cy - (float)NCM_VINYL_R - 1.0f);
    int y1 = mp_iceilf(cy + (float)NCM_VINYL_R + 1.0f);
    if (y0 < NCM_STAGE_Y0) y0 = NCM_STAGE_Y0;
    if (y1 >= NCM_STAGE_Y1) y1 = NCM_STAGE_Y1 - 1;
    if (y0 < fb->clip.y0) y0 = fb->clip.y0;
    if (y1 >= fb->clip.y1) y1 = fb->clip.y1 - 1;

    int min_x = fb->width, max_x = -1;
    const int32_t cx_i = ncm_iroundf(cx);

    for (int y = y0; y <= y1; ++y) {
        const float dy = (float)y - cy;
        const int32_t dy2 = ncm_iroundf(dy * dy);
        if (dy2 >= r_out2) continue;
        const float span = mp_sqrtf((float)(r_out2 - dy2));
        int x0 = mp_ifloorf(cx - span);
        int x1 = mp_iceilf(cx + span);
        if (x0 < fb->clip.x0) x0 = fb->clip.x0;
        if (x1 >= fb->clip.x1) x1 = fb->clip.x1 - 1;
        if (x0 > x1) continue;
        if (x0 < min_x) min_x = x0;
        if (x1 > max_x) max_x = x1;

        uint16_t *row = fb->pixels + (size_t)y * (size_t)fb->width;
        const float dx0 = (float)x0 - cx;
        int32_t u_q = vc_q + ncm_iroundf(dx0 * (float)ca_q - dy * (float)sa_q);
        int32_t v_q = vc_q + ncm_iroundf(dx0 * (float)sa_q + dy * (float)ca_q);
        int32_t cu_q = cov_cu_q + ncm_iroundf(dx0 * (float)ccu_q - dy * (float)scu_q);
        int32_t cv_q = cov_cv_q + ncm_iroundf(dx0 * (float)scv_q + dy * (float)ccv_q);

        for (int x = x0; x <= x1; ++x, u_q += ca_q, v_q += sa_q, cu_q += ccu_q, cv_q += scv_q) {
            const int32_t dxi = x - cx_i;
            const int32_t d2 = dxi * dxi + dy2;
            if (d2 >= r_out2) continue;

            if (has_cover && d2 <= r_cov_seam2) {
                if (d2 <= r_cov2) {
                    uint16_t cpx;
                    if (fast_spin && d2 <= r_cov_aa2) {
                        int ix = mp_clampi((cu_q + 0x8000) >> 16, 0, st->cover_w - 1);
                        int iy = mp_clampi((cv_q + 0x8000) >> 16, 0, st->cover_h - 1);
                        cpx = st->cover_px[(size_t)iy * (size_t)st->cover_w + (size_t)ix];
                    } else {
                        cpx = sample_cover_bilinear_q16(st->cover_px, st->cover_w, st->cover_h, cu_q, cv_q);
                    }
                    if (d2 > r_cov_aa2) {
                        float cov = mp_clampf((float)NCM_COVER_R - mp_sqrtf((float)d2), 0.0f, 1.0f);
                        cpx = mp_blend565(MP_C_BG, cpx, (uint8_t)ncm_iroundf(cov * 255.0f));
                    }
                    row[x] = cpx;
                } else {
                    /* Crisp 2px pure-black groove collar framing album cover */
                    row[x] = MP_C_BG;
                }
                continue;
            }

            if (!has_cover && d2 <= r_lbl2) {
                if (d2 <= r_lbl_in2) {
                    /* Mosaico #FF4C01 orange vinyl label with crisp concentric grooves + AA rim */
                    uint16_t lc = MP_C_ORANGE;
                    if ((d2 >= 1190 && d2 <= 1260) || (d2 >= 550 && d2 <= 600) || (d2 >= 160 && d2 <= 195)) {
                        lc = mp_blend565(MP_C_ORANGE, lbl_groove, 115u);
                    }
                    if (d2 > r_lbl_aa2) {
                        float cov = mp_clampf((float)(NCM_LABEL_R - 1) - mp_sqrtf((float)d2), 0.0f, 1.0f);
                        lc = mp_blend565(MP_C_BG, lc, (uint8_t)ncm_iroundf(cov * 255.0f));
                    }
                    row[x] = lc;
                } else {
                    row[x] = MP_C_BG;
                }
                continue;
            }

            if (d2 <= r_out_nn2) {
                const int ix = (u_q + 0x8000) >> 16;
                const int iy = (v_q + 0x8000) >> 16;
                if ((unsigned)ix < NCM_ASSET_VINYL_DIM && (unsigned)iy < NCM_ASSET_VINYL_DIM) {
                    const size_t idx = (size_t)iy * NCM_ASSET_VINYL_DIM + (size_t)ix;
                    const uint8_t a = valpha[idx];
                    if (a == 255u) row[x] = vrgb[idx];
                    else if (a > 0u) row[x] = mp_blend565(row[x], vrgb[idx], a);
                }
            } else {
                uint8_t a = 0u;
                uint16_t px = sample_vinyl_bilinear_q16(&st->assets, u_q, v_q, &a);
                if (a == 255u) row[x] = px;
                else if (a > 0u) row[x] = mp_blend565(row[x], px, a);
            }
        }
    }

    if (max_x >= min_x && y1 >= y0) {
        mp_canvas_mark_dirty(fb, min_x, y0, max_x - min_x + 1, y1 - y0 + 1);
    }

    if (!has_cover) {
        /* Subtle brushed concentric groove highlights + studio aluminum spindle boss */
        mp_gfx_stroke_circle(fb, cx, cy, (float)(NCM_LABEL_R - 4), 1.0f, mp_rgb565_rgb(255u, 140u, 72u), 75u);
        const float cue_x = cx + 31.0f * mp_cosf(st->disc_rad);
        const float cue_y = cy + 31.0f * mp_sinf(st->disc_rad);
        mp_gfx_fill_circle(fb, cue_x, cue_y, 2.4f, mp_rgb565_rgb(138u, 38u, 0u), 200u);

        mp_gfx_fill_circle(fb, cx, cy, 13.5f, mp_rgb565_rgb(28u, 28u, 32u), 245u);
        mp_gfx_stroke_circle(fb, cx, cy, 13.2f, 1.3f, mp_rgb565_rgb(176u, 182u, 192u), 210u);
        mp_gfx_fill_circle(fb, cx, cy, 9.2f, mp_rgb565_rgb(156u, 162u, 172u), 255u);
        mp_gfx_fill_circle(fb, cx - 1.5f, cy - 1.5f, 6.2f, mp_rgb565_rgb(220u, 224u, 232u), 160u);
        mp_gfx_fill_circle(fb, cx, cy, 3.2f, MP_C_BG, 255u);
    }
}

static inline void blend_premul_rgb565(uint16_t *dst, uint16_t rgb_pre, uint32_t a)
{
    if (a >= 254u) {
        *dst = rgb_pre;
        return;
    }
    const uint32_t inv_a = 256u - (a > 255u ? 256u : a);
    const uint16_t d = *dst;
    const uint32_t pr = (rgb_pre >> 11) & 0x1Fu;
    const uint32_t pg = (rgb_pre >> 5) & 0x3Fu;
    const uint32_t pb = rgb_pre & 0x1Fu;
    uint32_t out_r = pr + ((((d >> 11) & 0x1Fu) * inv_a + 128u) >> 8);
    uint32_t out_g = pg + ((((d >> 5) & 0x3Fu) * inv_a + 128u) >> 8);
    uint32_t out_b = pb + (((d & 0x1Fu) * inv_a + 128u) >> 8);
    if (out_r > 31u) out_r = 31u;
    if (out_g > 63u) out_g = 63u;
    if (out_b > 31u) out_b = 31u;
    *dst = (uint16_t)((out_r << 11) | (out_g << 5) | out_b);
}

static float compute_arm_angle_rad(const ncm_state_t *st)
{
    float prog = 0.0f;
    if (st->snap.duration_ms > 0u) {
        prog = mp_clampf((float)st->snap.pos_ms / (float)st->snap.duration_ms, 0.0f, 1.0f);
    }
    const float park_rad = 0.0873f;                  /* +5 deg: cartridge rests sleekly clear >=16px above Lyrics chip */
    const float play_rad = 0.2443f + 0.0873f * prog; /* +14 .. +19 deg */
    const float p = st->arm_t;
    const float e = p * p * (3.0f - 2.0f * p);
    return park_rad + (play_rad - park_rad) * e;
}

static void draw_tonearm_sprite(mp_canvas_t *fb, ncm_state_t *st)
{
    if (!fb || !fb->pixels) return;
    if (!ncm_vinyl_assets_ensure(&st->assets)) return;

    const float pivot_sx = NCM_ARM_PIVOT_X;
    const float pivot_sy = NCM_ARM_PIVOT_Y;
    const float scale = NCM_ARM_SCALE;
    const float inv_s = 1.0f / scale;
    const float angle_rad = compute_arm_angle_rad(st);
    const float ca = mp_cosf(angle_rad);
    const float sa = mp_sinf(angle_rad);

    const float corners_u[2] = {1.0f - NCM_ASSET_TONEARM_PIVOT_X, 110.0f - NCM_ASSET_TONEARM_PIVOT_X};
    const float corners_v[2] = {1.0f - NCM_ASSET_TONEARM_PIVOT_Y, 226.0f - NCM_ASSET_TONEARM_PIVOT_Y};
    float min_sx = (float)fb->width, max_sx = 0.0f;
    float min_sy = (float)fb->height, max_sy = 0.0f;
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            float u = corners_u[i] * scale;
            float v = corners_v[j] * scale;
            float sx = pivot_sx + u * ca - v * sa;
            float sy = pivot_sy + u * sa + v * ca;
            if (sx < min_sx) min_sx = sx;
            if (sx > max_sx) max_sx = sx;
            if (sy < min_sy) min_sy = sy;
            if (sy > max_sy) max_sy = sy;
        }
    }

    int x0 = mp_ifloorf(min_sx) - 1;
    int x1 = mp_iceilf(max_sx) + 1;
    int y0 = mp_ifloorf(min_sy) - 1;
    int y1 = mp_iceilf(max_sy) + 1;
    if (x0 < fb->clip.x0) x0 = fb->clip.x0;
    if (y0 < 52) y0 = 52;
    if (y0 < fb->clip.y0) y0 = fb->clip.y0;
    if (x1 >= fb->clip.x1) x1 = fb->clip.x1 - 1;
    if (y1 >= NCM_STAGE_Y1) y1 = NCM_STAGE_Y1 - 1;
    if (y1 >= fb->clip.y1) y1 = fb->clip.y1 - 1;
    if (x0 > x1 || y0 > y1) return;

    const int32_t du_dx = ncm_iroundf(ca * inv_s * 65536.0f);
    const int32_t dv_dx = ncm_iroundf(-sa * inv_s * 65536.0f);
    const int32_t piv_u_q = ncm_iroundf(NCM_ASSET_TONEARM_PIVOT_X * 65536.0f);
    const int32_t piv_v_q = ncm_iroundf(NCM_ASSET_TONEARM_PIVOT_Y * 65536.0f);
    const uint16_t *const trgb = st->assets.tonearm_rgb565;
    const uint8_t *const talpha = st->assets.tonearm_alpha;

    for (int y = y0; y <= y1; ++y) {
        const float dy = (float)y - pivot_sy;
        const float dx0 = (float)x0 - pivot_sx;
        int32_t u_q = piv_u_q + ncm_iroundf((dx0 * ca + dy * sa) * inv_s * 65536.0f);
        int32_t v_q = piv_v_q + ncm_iroundf((-dx0 * sa + dy * ca) * inv_s * 65536.0f);
        uint16_t *row = fb->pixels + (size_t)y * (size_t)fb->width;

        for (int x = x0; x <= x1; ++x, u_q += du_dx, v_q += dv_dx) {
            const int iu = u_q >> 16;
            const int iv = v_q >> 16;
            if (iu < 0 || iu >= NCM_ASSET_TONEARM_W - 1 || iv < 0 || iv >= NCM_ASSET_TONEARM_H - 1) {
                continue;
            }
            const size_t idx = (size_t)iv * NCM_ASSET_TONEARM_W + (size_t)iu;
            const uint32_t a00 = talpha[idx];
            const uint32_t a10 = talpha[idx + 1u];
            const uint32_t a01 = talpha[idx + NCM_ASSET_TONEARM_W];
            const uint32_t a11 = talpha[idx + NCM_ASSET_TONEARM_W + 1u];
            if ((a00 | a10 | a01 | a11) == 0u) continue;

            const uint32_t fx = (uint32_t)(u_q & 0xFFFF) >> 8;
            const uint32_t fy = (uint32_t)(v_q & 0xFFFF) >> 8;
            const uint32_t invx = 256u - fx;
            const uint32_t invy = 256u - fy;
            const uint32_t w00 = invx * invy;
            const uint32_t w10 = fx * invy;
            const uint32_t w01 = invx * fy;
            const uint32_t w11 = fx * fy;

            const uint32_t a = (a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11 + 32768u) >> 16;
            if (a < 2u) continue;

            const uint16_t p00 = trgb[idx];
            const uint16_t p10 = trgb[idx + 1u];
            const uint16_t p01 = trgb[idx + NCM_ASSET_TONEARM_W];
            const uint16_t p11 = trgb[idx + NCM_ASSET_TONEARM_W + 1u];

            uint32_t pr = (((p00 >> 11) & 0x1Fu) * w00 + ((p10 >> 11) & 0x1Fu) * w10 +
                           ((p01 >> 11) & 0x1Fu) * w01 + ((p11 >> 11) & 0x1Fu) * w11 + 32768u) >> 16;
            uint32_t pg = (((p00 >> 5) & 0x3Fu) * w00 + ((p10 >> 5) & 0x3Fu) * w10 +
                           ((p01 >> 5) & 0x3Fu) * w01 + ((p11 >> 5) & 0x3Fu) * w11 + 32768u) >> 16;
            uint32_t pb = ((p00 & 0x1Fu) * w00 + (p10 & 0x1Fu) * w10 +
                           (p01 & 0x1Fu) * w01 + (p11 & 0x1Fu) * w11 + 32768u) >> 16;

            /* Lift dark charcoal tonearm sprite to brushed satin chrome against #000000 OLED */
            const uint32_t lift5 = (a * 6u) >> 8;
            const uint32_t lift6 = (a * 12u) >> 8;
            pr = ((pr * 3u) >> 1) + lift5;
            pg = ((pg * 3u) >> 1) + lift6;
            pb = ((pb * 3u) >> 1) + lift5;
            if (pr > 31u) pr = 31u;
            if (pg > 63u) pg = 63u;
            if (pb > 31u) pb = 31u;

            blend_premul_rgb565(&row[x], (uint16_t)((pr << 11) | (pg << 5) | pb), a);
        }
    }
    /* Subtle machined pivot pin preserving natural unbroken sprite silhouette */
    mp_gfx_fill_circle(fb, pivot_sx, pivot_sy, 4.2f, mp_rgb565_rgb(196u, 202u, 212u), 235u);
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

/* ---- Player Screen (1:1 bt-speaker Layout) ---- */

static void draw_player_top_bar(mp_ctx_t *ctx, const ncm_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;

    if (st->pressed_id == NCM_HIT_BACK) {
        mp_gfx_fill_circle(fb, 42.0f, 38.0f, 18.0f, NCM_C_VIBE_HI, 220u);
    }
    mp_icon_chevron_left(fb, 40, 38, 19,
                         (st->pressed_id == NCM_HIT_BACK) ? MP_C_ORANGE : NCM_C_VIBE_SUB);

    char clk[16] = {0};
    if (ctx && ctx->sensors &&
        (ctx->sensors->time_synced || ctx->sensors->hour > 0u || ctx->sensors->minute > 0u)) {
        snprintf(clk, sizeof(clk), "%02u:%02u · ",
                 (unsigned)(ctx->sensors->hour % 24u),
                 (unsigned)(ctx->sensors->minute % 60u));
    }

    char center_txt[64];
    bool online = !ctx || !ctx->sensors || ctx->sensors->wifi_online;
    uint16_t dot_c = (online || sp->logged_in) ? MP_C_ORANGE : NCM_C_VIBE_SUB;
    if (sp->play_state == MP_NCM_BUFFERING || st->auto_play_on_load) {
        snprintf(center_txt, sizeof(center_txt), "%s%s", clk, en ? "Buffering" : "网易云 缓冲中");
        dot_c = NCM_C_VIBE_SUB;
    } else if (sp->source_name[0]) {
        snprintf(center_txt, sizeof(center_txt), "%s%s", clk, sp->source_name);
    } else {
        snprintf(center_txt, sizeof(center_txt), "%s%s", clk, en ? "NetEase" : "网易云");
    }

    const int right_edge = 330;
    const int bw = mp_font_measure(MP_FONT_SM, center_txt);
    const int dot_gap = 13;
    int total_w = bw + dot_gap;
    int start_x = 240 - total_w / 2;
    if (start_x + total_w > right_edge - 4) start_x = right_edge - 4 - total_w;
    if (start_x < 72) start_x = 72;
    int text_max_w = (right_edge - 4) - (start_x + dot_gap);
    if (text_max_w < 24) text_max_w = 24;

    mp_gfx_fill_circle(fb, (float)(start_x + 4), 37.0f, 3.6f, dot_c, 255u);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, start_x + dot_gap, 26, text_max_w, MP_ALIGN_LEFT,
                            center_txt, (st->pressed_id == NCM_HIT_HDR_PILL) ? MP_C_ORANGE : NCM_C_TEXT);

    mp_icon_wifi(fb, 344, 36, 20, online ? NCM_C_TEXT : NCM_C_VIBE_LINE, online);

    if (ctx && ctx->sensors && ctx->sensors->battery_valid && ctx->sensors->battery_pct <= 100u) {
        char bat[12];
        snprintf(bat, sizeof(bat), "%u%%", (unsigned)ctx->sensors->battery_pct);
        int btw = mp_font_measure(MP_FONT_SM, bat);
        uint16_t bcol = ctx->sensors->charging ? MP_C_OK
                                               : (ctx->sensors->battery_pct <= 20u ? MP_C_ERR : NCM_C_VIBE_SUB);
        mp_font_draw(fb, MP_FONT_SM, 412 - btw, 26, bat, bcol, 235u);
    }

    uint8_t vol = (ctx && ctx->store) ? ctx->store->volume_pct : 50u;
    bool muted = (ctx && ctx->store) ? (ctx->store->muted != 0u) : false;
    uint16_t spk_col = (st->vol_mode || st->pressed_id == NCM_HIT_VOL_BTN) ? MP_C_ORANGE : NCM_C_VIBE_SUB;
    float spk_scale = st->vol_mode ? ((25.0f / 48.0f) * 1.10f) : (24.0f / 48.0f);
    draw_speaker_icon(fb, 442.0f, 38.0f, spk_scale, vol, muted, spk_col);
}

static void draw_lyrics_stage(mp_ctx_t *ctx, mp_canvas_t *fb, const ncm_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;
    const bool pressed = (st->pressed_id == NCM_HIT_STAGE);

    mp_gfx_fill_vgrad_round_rect(fb, 26, 76, 428, 168, 22,
                                 pressed ? 0x26292Eu : 0x1A1C21u,
                                 pressed ? 0x17191Du : 0x0E1013u);
    mp_gfx_hline(fb, 46, 77, 388, mp_rgb565(0x4A4F59u), 115u);
    mp_gfx_stroke_round_rect(fb, 26, 76, 428, 168, 22, 1,
                             pressed ? MP_C_ORANGE : NCM_C_VIBE_LINE,
                             pressed ? 210u : 155u);

    if (sp->lyric_cur[0] || sp->lyric_next[0]) {
        const char *cur = sp->lyric_cur[0] ? sp->lyric_cur : sp->lyric_next;
        if (sp->lyric_prev[0]) {
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 42, 94, 396, MP_ALIGN_CENTER,
                                    sp->lyric_prev, NCM_C_VIBE_DIM);
        }
        mp_gfx_fill_round_rect_a(fb, 42, 130, 396, 38, 14, mp_rgb565(0x2A140Au), 135u);
        mp_font_draw_ellipsized(fb, MP_FONT_BODY, 38, 136, 404, MP_ALIGN_CENTER,
                                cur, MP_C_ORANGE);
        if (sp->lyric_cur[0] && sp->lyric_next[0]) {
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 42, 190, 396, MP_ALIGN_CENTER,
                                    sp->lyric_next, NCM_C_VIBE_SUB);
        }
    } else {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 40, 126, 400, MP_ALIGN_CENTER,
                             en ? "No Synced Lyrics" : "暂无同步歌词", NCM_C_VIBE_SUB, 230u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 40, 174, 400, MP_ALIGN_CENTER,
                             en ? "Tap here or Lyrics to return" : "轻点此处或“歌词”返回唱盘",
                             NCM_C_VIBE_DIM, 200u);
    }
}

static void draw_hardware_chips(mp_ctx_t *ctx, mp_canvas_t *fb, const ncm_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;
    const int lh = mp_font_line_height(MP_FONT_SM);
    const int chip_ty = NCM_CHIP_Y + (NCM_CHIP_H - lh) / 2;

    const char *l_lbl = sp->logged_in ? (en ? "FM" : "私人 FM") : (en ? "QR Login" : "扫码登录");
    const bool l_act = (sp->logged_in && sp->is_fm);
    const uint16_t l_fill = (st->pressed_id == NCM_HIT_CHIP_L) ? NCM_C_VIBE_HI : NCM_C_VIBE_CARD;
    const uint16_t l_bdr = l_act ? MP_C_ORANGE : NCM_C_VIBE_LINE;
    mp_gfx_fill_round_rect(fb, NCM_CHIP_LX, NCM_CHIP_Y, NCM_CHIP_W, NCM_CHIP_H, NCM_CHIP_R, l_fill);
    mp_gfx_stroke_round_rect(fb, NCM_CHIP_LX, NCM_CHIP_Y, NCM_CHIP_W, NCM_CHIP_H, NCM_CHIP_R, 1,
                             l_bdr, l_act ? 255u : 105u);
    int lw = mp_font_measure(MP_FONT_SM, l_lbl);
    int lsx = NCM_CHIP_LX + (NCM_CHIP_W - (12 + lw)) / 2;
    if (lsx < NCM_CHIP_LX + 8) lsx = NCM_CHIP_LX + 8;
    mp_gfx_fill_circle(fb, (float)(lsx + 3), (float)(NCM_CHIP_Y + NCM_CHIP_H / 2), 3.0f, MP_C_ORANGE, 255u);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, lsx + 12, chip_ty,
                            NCM_CHIP_LX + NCM_CHIP_W - 6 - (lsx + 12),
                            MP_ALIGN_LEFT, l_lbl, NCM_C_TEXT);

    const char *r_lbl = en ? "Lyrics" : "歌词";
    const bool r_hi = (st->pressed_id == NCM_HIT_CHIP_R || st->full_lyrics);
    const uint16_t r_fill = r_hi ? NCM_C_VIBE_HI : NCM_C_VIBE_CARD;
    const uint16_t r_bdr = st->full_lyrics ? MP_C_ORANGE : NCM_C_VIBE_LINE;
    const uint16_t r_dot = st->full_lyrics ? MP_C_ORANGE : (sp->lyric_cur[0] ? NCM_C_TEXT : NCM_C_VIBE_SUB);
    mp_gfx_fill_round_rect(fb, NCM_CHIP_RX, NCM_CHIP_Y, NCM_CHIP_W, NCM_CHIP_H, NCM_CHIP_R, r_fill);
    mp_gfx_stroke_round_rect(fb, NCM_CHIP_RX, NCM_CHIP_Y, NCM_CHIP_W, NCM_CHIP_H, NCM_CHIP_R, 1,
                             r_bdr, st->full_lyrics ? 255u : 105u);
    int rw = mp_font_measure(MP_FONT_SM, r_lbl);
    int rsx = NCM_CHIP_RX + (NCM_CHIP_W - (12 + rw)) / 2;
    if (rsx < NCM_CHIP_RX + 8) rsx = NCM_CHIP_RX + 8;
    mp_gfx_fill_circle(fb, (float)(rsx + 3), (float)(NCM_CHIP_Y + NCM_CHIP_H / 2), 3.0f, r_dot, 255u);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, rsx + 12, chip_ty,
                            NCM_CHIP_RX + NCM_CHIP_W - 6 - (rsx + 12),
                            MP_ALIGN_LEFT, r_lbl, NCM_C_TEXT);
}

static void draw_track_meta(mp_ctx_t *ctx, mp_canvas_t *fb, const ncm_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;
    const bool has_track = (sp->title[0] != '\0');
    const bool show_heart = (sp->logged_in && has_track);

    const char *title = has_track ? sp->title : (en ? "NetEase Music" : "网易云音乐");
    if (show_heart) {
        const int max_tw = NCM_META_MAX_W - 36;
        int tw = mp_font_measure(MP_FONT_BODY, title);
        int draw_w = (tw > max_tw) ? max_tw : tw;
        const int gap = 10;
        const int heart_w = 22;
        int total_w = draw_w + gap + heart_w;
        int sx = 240 - total_w / 2;
        mp_font_draw_ellipsized(fb, MP_FONT_BODY, sx, NCM_TITLE_Y, draw_w + 2,
                                MP_ALIGN_LEFT, title, NCM_C_TEXT);
        float hx = (float)(sx + draw_w + gap + heart_w / 2);
        float hy = (float)(NCM_TITLE_Y + 14);
        if (st->pressed_id == NCM_HIT_LIKE) {
            mp_gfx_fill_circle(fb, hx, hy, 16.0f, NCM_C_VIBE_HI, 220u);
        }
        draw_heart_icon(fb, hx, hy, 20.0f, sp->liked,
                        sp->liked ? NCM_C_RED : NCM_C_VIBE_SUB);
    } else {
        const int title_x = 240 - NCM_META_MAX_W / 2;
        mp_font_draw_ellipsized(fb, MP_FONT_BODY, title_x, NCM_TITLE_Y, NCM_META_MAX_W,
                                MP_ALIGN_CENTER, title, NCM_C_TEXT);
    }

    if (has_track && !st->full_lyrics && sp->lyric_cur[0]) {
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 240 - NCM_META_MAX_W / 2, NCM_SUB_Y, NCM_META_MAX_W,
                                MP_ALIGN_CENTER, sp->lyric_cur, MP_C_ORANGE);
        return;
    }

    if (has_track && sp->play_state == MP_NCM_ERR && sp->status_msg[0]) {
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 240 - NCM_META_MAX_W / 2, NCM_SUB_Y, NCM_META_MAX_W,
                                MP_ALIGN_CENTER, sp->status_msg, MP_C_WARN);
        return;
    }

    char sub[128];
    uint16_t sub_col = NCM_C_VIBE_SUB;
    if (has_track) {
        const char *art = sp->artist[0] ? sp->artist : "NetEase";
        if (sp->source_name[0]) {
            snprintf(sub, sizeof(sub), "%s - %s%s", art, sp->source_name,
                     sp->is_trial ? (en ? " · Preview" : " · 试听") : "");
        } else {
            snprintf(sub, sizeof(sub), "%s%s", art,
                     sp->is_trial ? (en ? " · Preview" : " · 试听") : "");
        }
    } else {
        bool online = !ctx || !ctx->sensors || ctx->sensors->wifi_online;
        if (!online) {
            snprintf(sub, sizeof(sub), "%s", en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
            sub_col = MP_C_WARN;
        } else if (st->auto_play_on_load || sp->loading_tracks) {
            snprintf(sub, sizeof(sub), "%s", en ? "Loading Top Chart..." : "正在加载热歌榜...");
            sub_col = MP_C_ORANGE;
        } else if (sp->status_msg[0]) {
            snprintf(sub, sizeof(sub), "%s", sp->status_msg);
        } else if (!sp->logged_in) {
            snprintf(sub, sizeof(sub), "%s",
                     en ? "Tap Play for Charts or QR" : "未登录 · 点播放听热歌榜或左下扫码");
        } else {
            snprintf(sub, sizeof(sub), "%s",
                     en ? "Tap Play or Personal FM" : "点播放听歌 · 左下开启私人 FM");
        }
    }
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 240 - NCM_META_MAX_W / 2, NCM_SUB_Y, NCM_META_MAX_W,
                            MP_ALIGN_CENTER, sub, sub_col);
}

static void draw_dual_rail(mp_ctx_t *ctx, mp_canvas_t *fb, const ncm_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;

    if (st->vol_mode) {
        uint8_t vol = (ctx && ctx->store) ? ctx->store->volume_pct : 50u;
        bool muted = (ctx && ctx->store) ? (ctx->store->muted != 0u) : false;
        uint8_t eff_vol = muted ? 0u : (vol > 100u ? 100u : vol);

        draw_speaker_icon(fb, (float)(NCM_VRAIL_LEFT_X + 12), 354.0f,
                          20.0f / 48.0f, eff_vol, muted, MP_C_ORANGE);
        mp_font_draw(fb, MP_FONT_SM, NCM_VRAIL_LEFT_X + 28, 344,
                     en ? "Volume" : "音量", NCM_C_TEXT, 235u);

        char vtxt[12];
        snprintf(vtxt, sizeof(vtxt), "%u%%", (unsigned)eff_vol);
        int vw = mp_font_measure(MP_FONT_SM, vtxt);
        mp_font_draw(fb, MP_FONT_SM, NCM_VRAIL_RIGHT_X - vw, 344,
                     vtxt, MP_C_ORANGE, 255u);

        const int vcy = 382;
        mp_gfx_line(fb, (float)NCM_VRAIL_TRACK_X0, (float)vcy,
                    (float)NCM_VRAIL_TRACK_X1, (float)vcy,
                    5.0f, MP_C_GRAY5, 255u);
        float frac = (float)eff_vol / 100.0f;
        float kx = (float)NCM_VRAIL_TRACK_X0 + frac * (float)(NCM_VRAIL_TRACK_X1 - NCM_VRAIL_TRACK_X0);
        if (eff_vol > 0u) {
            mp_gfx_line(fb, (float)NCM_VRAIL_TRACK_X0, (float)vcy,
                        kx, (float)vcy, 5.0f, MP_C_ORANGE, 255u);
        }
        mp_gfx_fill_circle(fb, kx, (float)vcy, 8.0f, MP_C_ORANGE, 255u);
        return;
    }

    /* Full-width sleek OLED progress rail with tabular mm:ss cleanly underneath */
    mp_gfx_line(fb, (float)NCM_VRAIL_TRACK_X0, (float)NCM_VRAIL_TRACK_CY,
                (float)NCM_VRAIL_TRACK_X1, (float)NCM_VRAIL_TRACK_CY,
                4.0f, MP_C_GRAY5, 255u);
    if (sp->duration_ms > 0u) {
        float frac = mp_clampf((float)sp->pos_ms / (float)sp->duration_ms, 0.0f, 1.0f);
        float kx = (float)NCM_VRAIL_TRACK_X0 + frac * (float)(NCM_VRAIL_TRACK_X1 - NCM_VRAIL_TRACK_X0);
        if (frac > 0.002f) {
            mp_gfx_line(fb, (float)NCM_VRAIL_TRACK_X0, (float)NCM_VRAIL_TRACK_CY,
                        kx, (float)NCM_VRAIL_TRACK_CY, 4.0f, MP_C_ORANGE, 255u);
        }
        mp_gfx_fill_circle(fb, kx, (float)NCM_VRAIL_TRACK_CY, 8.0f, MP_C_ORANGE, 55u);
        mp_gfx_fill_circle(fb, kx, (float)NCM_VRAIL_TRACK_CY, 5.5f, MP_C_ORANGE, 255u);
    } else if (sp->play_state == MP_NCM_BUFFERING || st->auto_play_on_load) {
        int span = (NCM_VRAIL_TRACK_X1 - NCM_VRAIL_TRACK_X0) - 64;
        int sweep = ctx ? (int)((ctx->now_ms / 8u) % (uint32_t)(span > 1 ? span : 1)) : 60;
        mp_gfx_line(fb, (float)(NCM_VRAIL_TRACK_X0 + sweep), (float)NCM_VRAIL_TRACK_CY,
                    (float)(NCM_VRAIL_TRACK_X0 + sweep + 64), (float)NCM_VRAIL_TRACK_CY,
                    4.0f, MP_C_ORANGE_ACT, 255u);
    } else {
        mp_gfx_fill_circle(fb, (float)NCM_VRAIL_TRACK_X0, (float)NCM_VRAIL_TRACK_CY, 5.0f, MP_C_ORANGE, 255u);
    }

    char t_cur[12], t_dur[12];
    if (sp->duration_ms > 0u) {
        fmt_mmss(sp->pos_ms, t_cur, sizeof(t_cur));
        fmt_mmss(sp->duration_ms, t_dur, sizeof(t_dur));
    } else {
        snprintf(t_cur, sizeof(t_cur), "--:--");
        snprintf(t_dur, sizeof(t_dur), "--:--");
    }
    mp_font_draw(fb, MP_FONT_SM, NCM_VRAIL_LEFT_X, NCM_VRAIL_TRACK_CY + 10,
                 t_cur, NCM_C_VIBE_SUB, 235u);
    int dw = mp_font_measure(MP_FONT_SM, t_dur);
    mp_font_draw(fb, MP_FONT_SM, NCM_VRAIL_RIGHT_X - dw, NCM_VRAIL_TRACK_CY + 10,
                 t_dur, NCM_C_VIBE_SUB, 235u);
}

static void draw_transport_row(mp_canvas_t *fb, const ncm_state_t *st)
{
    const mp_ncm_snapshot_t *sp = &st->snap;
    const bool playing = (sp->play_state == MP_NCM_PLAYING || sp->play_state == MP_NCM_BUFFERING);

    uint16_t fm_col = (st->pressed_id == NCM_HIT_FM_BTN)
                          ? MP_C_ORANGE_ACT
                          : (sp->is_fm ? MP_C_ORANGE : NCM_C_TEXT);
    draw_radio_trans_icon(fb, 44.0f, (float)NCM_TRANS_CY, fm_col);

    draw_prev_icon(fb, 158.0f, (float)NCM_TRANS_CY, 0.88f,
                   (st->pressed_id == NCM_HIT_PREV) ? NCM_C_VIBE_SUB : NCM_C_TEXT);

    const bool play_p = (st->pressed_id == NCM_HIT_PLAY);
    const uint16_t play_fill = play_p ? MP_C_ORANGE : MP_C_BG;
    const uint16_t play_ink = play_p ? MP_C_WHITE : NCM_C_TEXT;
    mp_gfx_fill_circle(fb, 240.0f, (float)NCM_TRANS_CY, 23.5f, play_fill, 255u);
    mp_gfx_stroke_circle(fb, 240.0f, (float)NCM_TRANS_CY, 23.5f, 2.0f, MP_C_ORANGE, 255u);
    if (playing) {
        draw_pause_icon(fb, 240.0f, (float)NCM_TRANS_CY, 0.84f, play_ink);
    } else {
        draw_play_icon(fb, 240.0f, (float)NCM_TRANS_CY, 0.84f, play_ink);
    }

    draw_next_icon(fb, 322.0f, (float)NCM_TRANS_CY, 0.88f,
                   (st->pressed_id == NCM_HIT_NEXT) ? NCM_C_VIBE_SUB : NCM_C_TEXT);

    draw_list_icon(fb, 436.0f, (float)NCM_TRANS_CY,
                   (st->pressed_id == NCM_HIT_LIST_BTN) ? MP_C_ORANGE : NCM_C_TEXT);
}

static void render_player(mp_ctx_t *ctx, ncm_state_t *st, mp_canvas_t *fb)
{
    draw_player_top_bar(ctx, st, fb);

    if (st->full_lyrics) {
        draw_lyrics_stage(ctx, fb, st);
    } else {
        draw_vinyl_disc(fb, st);
        draw_tonearm_sprite(fb, st);
    }

    draw_hardware_chips(ctx, fb, st);
    draw_track_meta(ctx, fb, st);
    draw_dual_rail(ctx, fb, st);
    draw_transport_row(fb, st);
}

/* ---- Vibe Push Pages: Playlists & Tracks ---- */

static void draw_vibe_scrollbar(mp_canvas_t *fb, int content_h, int scroll_y)
{
    int vp_h = NCM_LIST_VP_H - 8;
    if (content_h <= vp_h) return;
    int y0 = NCM_LIST_CONTENT_Y;
    int track = 372;
    int max_s = content_h - vp_h;
    int th_h = mp_clampi((track * vp_h) / content_h, 32, track);
    int ty = y0 + (max_s > 0 ? ((track - th_h) * scroll_y) / max_s : 0);
    mp_gfx_fill_round_rect(fb, 464, y0, 4, track, 2, NCM_C_VIBE_CARD);
    mp_gfx_fill_round_rect(fb, 464, ty, 4, th_h, 2, NCM_C_VIBE_DIM);
}

static void draw_vibe_header_chrome(mp_canvas_t *fb, const ncm_state_t *st,
                                    const char *title, const char *right_lbl,
                                    uint16_t right_col)
{
    mp_gfx_fill_rect(fb, 0, 0, MP_LCD_W, NCM_HDR_H, NCM_C_VIBE_BG);
    if (st->pressed_id == NCM_HIT_BACK) {
        mp_gfx_fill_circle(fb, 36.0f, 28.0f, 18.0f, NCM_C_VIBE_HI, 220u);
    }
    if (st->pressed_id == NCM_HIT_HDR_RIGHT && right_lbl && right_lbl[0]) {
        mp_gfx_fill_round_rect(fb, 368, 12, 88, 32, 16, NCM_C_VIBE_HI);
    }
    mp_compact_header(fb, title, right_lbl, right_col);
}

static void draw_playing_eq_bars(mp_ctx_t *ctx, mp_canvas_t *fb, int cx, int cy, bool animated)
{
    uint32_t t = ctx ? ctx->now_ms : 0u;
    for (int b = 0; b < 3; ++b) {
        int bh = 8 + b * 3;
        if (animated) {
            float phase = (float)t * 0.011f + (float)b * 2.1f;
            float s = 0.5f + 0.5f * mp_sinf(phase);
            bh = 6 + mp_ifloorf(s * 14.0f);
        }
        int bx = cx - 9 + b * 7;
        mp_gfx_fill_round_rect(fb, bx, cy + 10 - bh, 4, bh, 2, NCM_C_RED);
    }
}

static void render_list(mp_ctx_t *ctx, const ncm_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;

    mp_canvas_clear(fb, NCM_C_VIBE_BG);

    if (!st->list_tracks) {
        int content_h = NCM_PL_START_Y + (int)st->playlist_count * NCM_PL_PITCH + 8;
        mp_canvas_set_clip(fb, 0, NCM_LIST_VP_Y, MP_LCD_W, NCM_LIST_VP_H);

        /* Featured Personal FM Hero Banner Row */
        int fm_y = NCM_LIST_CONTENT_Y - st->scroll_y;
        if (fm_y + NCM_PL_FM_H >= NCM_LIST_VP_Y && fm_y <= NCM_LIST_VP_Y + NCM_LIST_VP_H) {
            bool fm_p = (st->pressed_id == NCM_HIT_FM_BANNER);
            mp_gfx_fill_vgrad_round_rect(fb, 16, fm_y, 448, NCM_PL_FM_H, 18,
                                         fm_p ? 0x4A181Cu : 0x3A1115u,
                                         fm_p ? 0x2A0E10u : 0x1C090Bu);
            mp_gfx_hline(fb, 34, fm_y + 1, 412, mp_rgb565(0xEF6464u), 105u);
            mp_gfx_stroke_round_rect(fb, 16, fm_y, 448, NCM_PL_FM_H, 18, 1, NCM_C_RED, 195u);
            mp_gfx_fill_vgrad_round_rect(fb, 30, fm_y + 17, 50, 50, 13, 0xEF3838u, 0xB91C1Cu);
            mp_gfx_stroke_round_rect(fb, 30, fm_y + 17, 50, 50, 13, 1, mp_rgb565(0xFCA5A5u), 90u);
            draw_fm_tile_icon(fb, 55.0f, (float)(fm_y + 42), MP_C_WHITE);

            const char *fm_title = en ? "Personal FM · Radio" : "私人 FM · 懂你的漫游电台";
            const char *fm_sub = sp->logged_in
                                     ? (en ? "Tailored stream · tap to play" : "专属推荐电台 · 即点即听")
                                     : (en ? "Sign in to unlock Personal FM" : "扫码登录解锁专属私人电台");
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 94, fm_y + 16, 330, MP_ALIGN_LEFT,
                                    fm_title, MP_C_WHITE);
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 94, fm_y + 46, 330, MP_ALIGN_LEFT,
                                    fm_sub, mp_rgb565(0xE8A0A0u));
            mp_icon_chevron_right(fb, 440, fm_y + 42, 14, mp_rgb565(0xE8A0A0u));
        }

        for (int i = 0; i < (int)st->playlist_count; ++i) {
            int ry = NCM_LIST_CONTENT_Y + NCM_PL_START_Y + i * NCM_PL_PITCH - st->scroll_y;
            if (ry + NCM_PL_ROW_H < NCM_LIST_VP_Y || ry > NCM_LIST_VP_Y + NCM_LIST_VP_H) continue;

            bool act = (sp->active_playlist == i);
            bool pr = (st->pressed_id == NCM_HIT_LIST_ROW_BASE + i);
            mp_gfx_fill_vgrad_round_rect(fb, 16, ry, 448, NCM_PL_ROW_H, 18,
                                         pr ? 0x30353Cu : (act ? 0x331114u : 0x1E2126u),
                                         pr ? 0x22262Bu : (act ? 0x1E0A0Cu : 0x15171Bu));
            mp_gfx_stroke_round_rect(fb, 16, ry, 448, NCM_PL_ROW_H, 18, 1,
                                     act ? NCM_C_RED : NCM_C_VIBE_LINE,
                                     act ? 210u : 105u);

            /* 48x48 R12 leading icon tile: crimson for user playlists, amber for charts */
            bool is_chart = st->playlists[i].is_chart;
            uint16_t tile_bg = is_chart ? NCM_C_AMBER_LO : NCM_C_RED_LO_HI;
            mp_gfx_fill_round_rect(fb, 30, ry + 13, 48, 48, 12, tile_bg);
            if (is_chart) {
                draw_chart_tile_icon(fb, 54.0f, (float)(ry + 37), NCM_C_AMBER);
            } else if (i == 0 && sp->logged_in) {
                draw_heart_icon(fb, 54.0f, (float)(ry + 37), 20.0f, true, NCM_C_RED_ACT);
            } else {
                draw_disc_tile_icon(fb, 54.0f, (float)(ry + 37), NCM_C_RED_ACT, tile_bg);
            }

            char sub[48];
            if (is_chart) {
                snprintf(sub, sizeof(sub), "%s",
                         en ? "Official Top Chart · 32 tracks" : "官方榜单 · 32 首热门单曲");
            } else {
                snprintf(sub, sizeof(sub), en ? "%u tracks" : "共 %u 首歌曲",
                         (unsigned)st->playlists[i].track_count);
            }
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 92, ry + 13, 332, MP_ALIGN_LEFT,
                                    st->playlists[i].name, act ? NCM_C_WARM_LYRIC : MP_C_WHITE);
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 92, ry + 43, 332, MP_ALIGN_LEFT,
                                    sub, NCM_C_VIBE_SUB);
            mp_icon_chevron_right(fb, 440, ry + 37, 14, NCM_C_VIBE_DIM);
        }
        mp_canvas_reset_clip(fb);

        if (st->scroll_y > 2) {
            mp_gfx_fill_rect_a(fb, 0, NCM_LIST_VP_Y, 460, 10, NCM_C_VIBE_BG, 170u);
        }
        /* Smooth 24px bottom viewport fade so lower cards never hard-slice text */
        for (int fy = 0; fy < 24; ++fy) {
            uint8_t fa = (uint8_t)((fy * 240) / 23);
            mp_gfx_hline(fb, 0, NCM_LIST_VP_Y + NCM_LIST_VP_H - 24 + fy, 460, NCM_C_VIBE_BG, fa);
        }
        draw_vibe_scrollbar(fb, content_h, st->scroll_y);
        draw_vibe_header_chrome(fb, st, en ? "Playlists" : "歌单与榜单",
                                en ? "Sync" : "刷新",
                                sp->loading_lists ? NCM_C_VIBE_DIM : NCM_C_RED_ACT);
        return;
    }

    /* Tracks inside selected playlist */
    const char *hdr = sp->source_name[0] ? sp->source_name : (en ? "Tracks" : "歌曲列表");
    if (sp->loading_tracks) {
        draw_vibe_header_chrome(fb, st, hdr, en ? "Lists" : "歌单", NCM_C_RED_ACT);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 32, 224, 416, MP_ALIGN_CENTER,
                             en ? "Loading tracks..." : "正在加载歌单...", NCM_C_VIBE_SUB, 255u);
        return;
    }
    if (st->track_count == 0u) {
        draw_vibe_header_chrome(fb, st, hdr, en ? "Lists" : "歌单", NCM_C_RED_ACT);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 32, 224, 416, MP_ALIGN_CENTER,
                             sp->status_msg[0] ? sp->status_msg : (en ? "No tracks loaded" : "暂无歌曲"),
                             NCM_C_VIBE_SUB, 255u);
        return;
    }

    int content_h = (int)st->track_count * NCM_TR_PITCH + 8;
    mp_canvas_set_clip(fb, 0, NCM_LIST_VP_Y, MP_LCD_W, NCM_LIST_VP_H);
    for (int i = 0; i < (int)st->track_count; ++i) {
        int ry = NCM_LIST_CONTENT_Y + i * NCM_TR_PITCH - st->scroll_y;
        if (ry + NCM_TR_ROW_H < NCM_LIST_VP_Y || ry > NCM_LIST_VP_Y + NCM_LIST_VP_H) continue;

        bool act = (sp->active_track == i && sp->play_state != MP_NCM_IDLE);
        bool pr = (st->pressed_id == NCM_HIT_LIST_ROW_BASE + i);
        mp_gfx_fill_vgrad_round_rect(fb, 16, ry, 448, NCM_TR_ROW_H, 18,
                                     pr ? 0x30353Cu : (act ? 0x331114u : 0x1E2126u),
                                     pr ? 0x22262Bu : (act ? 0x1E0A0Cu : 0x15171Bu));
        mp_gfx_stroke_round_rect(fb, 16, ry, 448, NCM_TR_ROW_H, 18, 1,
                                 act ? NCM_C_RED : NCM_C_VIBE_LINE,
                                 act ? 210u : 100u);

        if (act) {
            bool anim = (sp->play_state == MP_NCM_PLAYING || sp->play_state == MP_NCM_BUFFERING);
            draw_playing_eq_bars(ctx, fb, 46, ry + 36, anim);
        } else {
            char num[8];
            snprintf(num, sizeof(num), "%02d", i + 1);
            mp_font_draw_aligned(fb, MP_FONT_BODY, 24, ry + 24, 44, MP_ALIGN_CENTER,
                                 num, NCM_C_VIBE_DIM, 255u);
        }

        mp_font_draw_ellipsized(fb, MP_FONT_BODY, 76, ry + 12, 368, MP_ALIGN_LEFT,
                                st->tracks[i].title, act ? NCM_C_WARM_LYRIC : MP_C_WHITE);
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 76, ry + 42, 368, MP_ALIGN_LEFT,
                                st->tracks[i].artist[0] ? st->tracks[i].artist : "NetEase",
                                NCM_C_VIBE_SUB);
    }
    mp_canvas_reset_clip(fb);

    if (st->scroll_y > 2) {
        mp_gfx_fill_rect_a(fb, 0, NCM_LIST_VP_Y, 460, 10, NCM_C_VIBE_BG, 170u);
    }
    for (int fy = 0; fy < 24; ++fy) {
        uint8_t fa = (uint8_t)((fy * 240) / 23);
        mp_gfx_hline(fb, 0, NCM_LIST_VP_Y + NCM_LIST_VP_H - 24 + fy, 460, NCM_C_VIBE_BG, fa);
    }
    draw_vibe_scrollbar(fb, content_h, st->scroll_y);
    draw_vibe_header_chrome(fb, st, hdr, en ? "Lists" : "歌单", NCM_C_RED_ACT);
}

/* ---- Full-Screen QR Login & Account Page ---- */

static void draw_qr_card(mp_canvas_t *fb, const ncm_state_t *st, int top_y)
{
    const int card = 224;
    const int x0 = (MP_LCD_W - card) / 2;

    /* NetEase crimson accent corner pips framing the outer perimeter */
    int ox0 = x0 - 6, oy0 = top_y - 6, ox1 = x0 + card + 6, oy1 = top_y + card + 6;
    mp_gfx_line(fb, (float)ox0, (float)oy0, (float)(ox0 + 18), (float)oy0, 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox0, (float)oy0, (float)ox0, (float)(oy0 + 18), 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox1, (float)oy0, (float)(ox1 - 18), (float)oy0, 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox1, (float)oy0, (float)ox1, (float)(oy0 + 18), 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox0, (float)oy1, (float)(ox0 + 18), (float)oy1, 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox0, (float)oy1, (float)ox0, (float)(oy1 - 18), 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox1, (float)oy1, (float)(ox1 - 18), (float)oy1, 2.5f, NCM_C_RED, 255u);
    mp_gfx_line(fb, (float)ox1, (float)oy1, (float)ox1, (float)(oy1 - 18), 2.5f, NCM_C_RED, 255u);

    mp_gfx_fill_round_rect(fb, x0, top_y, card, card, 22, MP_C_WHITE);
    if (!st->qr_size || !fb->pixels) return;

    int qx = x0 + (card - st->qr_size) / 2;
    int qy = top_y + (card - st->qr_size) / 2;
    for (int y = 0; y < st->qr_size; ++y) {
        int py = qy + y;
        if (py < 0 || py >= fb->height) continue;
        const uint8_t *row = &st->qr_bits[y * NCM_QR_STRIDE];
        uint16_t *dst = &fb->pixels[py * fb->width + qx];
        for (int x = 0; x < st->qr_size; ++x) {
            if (qx + x >= 0 && qx + x < fb->width && (row[x >> 3] & (uint8_t)(0x80u >> (x & 7)))) {
                dst[x] = MP_C_BG;
            }
        }
    }
    mp_canvas_mark_dirty(fb, qx, qy, st->qr_size, st->qr_size);
}

static void render_login(mp_ctx_t *ctx, const ncm_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_ncm_snapshot_t *sp = &st->snap;

    mp_canvas_clear(fb, NCM_C_VIBE_BG);

    if (!sp->logged_in) {
        draw_vibe_header_chrome(fb, st, en ? "Sign In" : "网易云登录",
                                en ? "Refresh" : "刷新码", NCM_C_RED_ACT);

        bool qr_ready = (sp->qr_state == MP_NCM_QR_WAIT_SCAN || sp->qr_state == MP_NCM_QR_WAIT_CONFIRM);
        if (qr_ready) {
            draw_qr_card(fb, st, 66);
        } else {
            mp_gfx_fill_round_rect(fb, 128, 66, 224, 224, 22, NCM_C_VIBE_CARD);
            mp_gfx_stroke_round_rect(fb, 128, 66, 224, 224, 22, 1, NCM_C_VIBE_LINE, 180u);
            mp_gfx_fill_circle(fb, 240.0f, 150.0f, 30.0f, NCM_C_RED_LO_HI, 255u);
            draw_disc_tile_icon(fb, 240.0f, 150.0f, NCM_C_RED, NCM_C_RED_LO_HI);
            const char *ph = (sp->qr_state == MP_NCM_QR_LOADING) ? (en ? "Loading QR..." : "正在获取二维码...") :
                             (sp->qr_state == MP_NCM_QR_EXPIRED) ? (en ? "QR Expired" : "二维码已过期") :
                             (sp->qr_state == MP_NCM_QR_VERIFY) ? (en ? "Security Check" : "请在手机验证") :
                             (en ? "Tap Refresh" : "点击下方刷新");
            mp_font_draw_aligned(fb, MP_FONT_BODY, 140, 200, 200, MP_ALIGN_CENTER, ph,
                                 NCM_C_VIBE_SUB, 255u);
        }

        char badge[96];
        uint16_t dot_c = NCM_C_RED;
        uint16_t txt_c = MP_C_TEXT_TER;
        uint16_t bd_c = NCM_C_VIBE_LINE;
        if (sp->qr_state == MP_NCM_QR_WAIT_CONFIRM) {
            dot_c = MP_C_OK;
            txt_c = MP_C_OK;
            bd_c = MP_C_OK;
            if (sp->qr_hint[0]) {
                snprintf(badge, sizeof(badge), en ? "Confirm on phone (%s)" : "已扫码 · 请在手机确认 (%s)",
                         sp->qr_hint);
            } else {
                snprintf(badge, sizeof(badge), "%s", en ? "Scanned · confirm on phone" : "已扫码，请在手机确认");
            }
        } else if (sp->qr_state == MP_NCM_QR_WAIT_SCAN) {
            snprintf(badge, sizeof(badge), "%s",
                     en ? "Open NetEase Music App to scan" : "打开网易云音乐 App 扫码");
        } else if (sp->qr_state == MP_NCM_QR_EXPIRED) {
            dot_c = MP_C_WARN;
            txt_c = MP_C_WARN;
            snprintf(badge, sizeof(badge), "%s",
                     en ? "QR expired · tap to refresh" : "二维码已过期 · 点此刷新");
        } else if (sp->qr_state == MP_NCM_QR_VERIFY) {
            dot_c = MP_C_WARN;
            txt_c = MP_C_WARN;
            snprintf(badge, sizeof(badge), "%s",
                     en ? "Complete security check on phone" : "请在手机完成安全验证");
        } else if (sp->status_msg[0]) {
            snprintf(badge, sizeof(badge), "%s", sp->status_msg);
        } else {
            snprintf(badge, sizeof(badge), "%s",
                     en ? "Wi-Fi required for QR sign in" : "联网后扫码绑定个人歌单");
        }

        int btw = mp_font_measure(MP_FONT_SM, badge);
        int bpw = mp_clampi(btw + 42, 200, 420);
        int bpx = (MP_LCD_W - bpw) / 2;
        mp_gfx_fill_round_rect(fb, bpx, 308, bpw, 36, 18, NCM_C_VIBE_CARD);
        mp_gfx_stroke_round_rect(fb, bpx, 308, bpw, 36, 18, 1, bd_c, 150u);
        mp_gfx_fill_circle(fb, (float)(bpx + 16), 326.0f, 3.5f, dot_c, 255u);
        mp_font_draw_ellipsized(fb, MP_FONT_SM, bpx + 26, 317, bpw - 36, MP_ALIGN_LEFT,
                                badge, txt_c);

        bool rp = (st->pressed_id == NCM_HIT_LOGIN_REFRESH);
        bool urge = !qr_ready;
        if (urge) {
            mp_gfx_fill_vgrad_round_rect(fb, k_ncm_login_refresh.x, k_ncm_login_refresh.y,
                                         k_ncm_login_refresh.w, k_ncm_login_refresh.h, 30,
                                         rp ? 0xF05252u : 0xE53935u,
                                         rp ? 0xC82828u : 0xB71C1Cu);
            mp_gfx_stroke_round_rect(fb, k_ncm_login_refresh.x, k_ncm_login_refresh.y,
                                     k_ncm_login_refresh.w, k_ncm_login_refresh.h, 30,
                                     1, mp_rgb565(0xFCA5A5u), 105u);
        } else {
            mp_gfx_fill_vgrad_round_rect(fb, k_ncm_login_refresh.x, k_ncm_login_refresh.y,
                                         k_ncm_login_refresh.w, k_ncm_login_refresh.h, 30,
                                         rp ? 0x333840u : 0x22262Cu,
                                         rp ? 0x24282Eu : 0x16181Cu);
            mp_gfx_stroke_round_rect(fb, k_ncm_login_refresh.x, k_ncm_login_refresh.y,
                                     k_ncm_login_refresh.w, k_ncm_login_refresh.h, 30,
                                     1, NCM_C_VIBE_LINE, 185u);
        }
        mp_ui_label(fb, k_ncm_login_refresh, MP_FONT_BODY, MP_ALIGN_CENTER,
                    en ? "Refresh QR Code" : "刷新二维码", MP_C_WHITE);
        return;
    }

    /* Logged-in Account Profile Medallion Card */
    draw_vibe_header_chrome(fb, st, en ? "Account" : "我的账号", NULL, 0u);
    mp_gfx_fill_vgrad_round_rect(fb, 24, 70, 432, 132, 24, 0x22252Bu, 0x15171Bu);
    mp_gfx_hline(fb, 48, 71, 384, mp_rgb565(0x4E5460u), 120u);
    mp_gfx_stroke_round_rect(fb, 24, 70, 432, 132, 24, 1, NCM_C_VIBE_LINE, 165u);

    mp_gfx_fill_circle(fb, 86.0f, 136.0f, 40.0f, NCM_C_RED_LO_HI, 255u);
    mp_gfx_fill_circle(fb, 86.0f, 136.0f, 34.0f, NCM_C_RED, 255u);
    char c0 = sp->nickname[0];
    if ((c0 >= 'A' && c0 <= 'Z') || (c0 >= 'a' && c0 <= 'z') || (c0 >= '0' && c0 <= '9')) {
        if (c0 >= 'a' && c0 <= 'z') c0 = (char)(c0 - 'a' + 'A');
        char mono[2] = {c0, '\0'};
        int lh = mp_font_line_height(MP_FONT_LG);
        mp_font_draw_aligned(fb, MP_FONT_LG, 52, 136 - lh / 2, 68, MP_ALIGN_CENTER,
                             mono, MP_C_WHITE, 255u);
    } else {
        draw_disc_tile_icon(fb, 86.0f, 136.0f, MP_C_WHITE, NCM_C_RED);
    }

    mp_font_draw_ellipsized(fb, MP_FONT_LG, 140, 92, 298, MP_ALIGN_LEFT,
                            sp->nickname[0] ? sp->nickname : "NetEase", MP_C_WHITE);
    mp_gfx_fill_circle(fb, 146.0f, 144.0f, 4.2f, MP_C_OK, 255u);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 158, 135, 280, MP_ALIGN_LEFT,
                            en ? "Wi-Fi 128k stream ready" : "Wi-Fi 128k 直连已就绪", MP_C_OK);

    char sub[56];
    snprintf(sub, sizeof(sub), en ? "%u playlists & charts synced" : "已同步 %u 个歌单与榜单",
             (unsigned)st->playlist_count);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 140, 166, 298, MP_ALIGN_LEFT, sub, NCM_C_VIBE_SUB);

    bool fm_p = (st->pressed_id == NCM_HIT_LOGIN_FM);
    bool ls_p = (st->pressed_id == NCM_HIT_LOGIN_LISTS);
    bool out_p = (st->pressed_id == NCM_HIT_LOGIN_LOGOUT);

    mp_gfx_fill_round_rect(fb, k_ncm_login_fm.x, k_ncm_login_fm.y,
                           k_ncm_login_fm.w, k_ncm_login_fm.h, 20,
                           fm_p ? NCM_C_RED_ACT : NCM_C_RED);
    mp_ui_label(fb, k_ncm_login_fm, MP_FONT_BODY, MP_ALIGN_CENTER,
                en ? "Personal FM" : "开启私人 FM", MP_C_WHITE);

    mp_gfx_fill_round_rect(fb, k_ncm_login_lists.x, k_ncm_login_lists.y,
                           k_ncm_login_lists.w, k_ncm_login_lists.h, 20,
                           ls_p ? NCM_C_VIBE_HI : NCM_C_VIBE_CARD);
    mp_gfx_stroke_round_rect(fb, k_ncm_login_lists.x, k_ncm_login_lists.y,
                             k_ncm_login_lists.w, k_ncm_login_lists.h, 20,
                             1, NCM_C_VIBE_LINE, 180u);
    mp_ui_label(fb, k_ncm_login_lists, MP_FONT_BODY, MP_ALIGN_CENTER,
                en ? "My Playlists" : "我的歌单", MP_C_WHITE);

    mp_gfx_fill_round_rect(fb, k_ncm_login_logout.x, k_ncm_login_logout.y,
                           k_ncm_login_logout.w, k_ncm_login_logout.h, 20,
                           out_p ? mp_rgb565(0x45191Cu) : mp_rgb565(0x281214u));
    mp_gfx_stroke_round_rect(fb, k_ncm_login_logout.x, k_ncm_login_logout.y,
                             k_ncm_login_logout.w, k_ncm_login_logout.h, 20,
                             1, mp_rgb565(0x7F1D1Du), 210u);
    mp_ui_label(fb, k_ncm_login_logout, MP_FONT_BODY, MP_ALIGN_CENTER,
                en ? "Sign Out" : "退出登录", MP_C_DANGER_TEXT);

    mp_font_draw_aligned(fb, MP_FONT_SM, 32, 396, 416, MP_ALIGN_CENTER,
                         en ? "Credentials stored locally on device" : "登录凭据仅保存在本地设备",
                         NCM_C_VIBE_DIM, 255u);
}

void ncm_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    ncm_state_t *st = (ncm_state_t *)state;
    if (!st || !fb) return;
    mp_canvas_clear(fb, MP_C_BG);
    if (st->tab == NCM_TAB_PLAYER) render_player(ctx, st, fb);
    else if (st->tab == NCM_TAB_LIST) render_list(ctx, st, fb);
    else render_login(ctx, st, fb);
}
