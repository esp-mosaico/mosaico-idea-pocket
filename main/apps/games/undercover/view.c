// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

#define UC_PI_F        3.14159265f
#define UC_DEG2RAD_F   (UC_PI_F / 180.0f)

/* Luxury Editorial Noir Card Palette (#000000 OLED + Titanium + #FF4C01) */
#define UC_C_OBSIDIAN_TOP   0x212329u
#define UC_C_OBSIDIAN_BOT   0x111216u

#define UC_COL_HAIRLINE     MP_COLOR565(0x343842u)
#define UC_COL_TRACK        MP_COLOR565(0x1D2027u)
#define UC_COL_TICK_MIN     MP_COLOR565(0x2E323Au)
#define UC_COL_TICK_MAJ     MP_COLOR565(0x6D727Fu)
#define UC_COL_GOLD         MP_COLOR565(0xF6D37Au)
#define UC_COL_CONF_CREAM   MP_COLOR565(0xFFF3CCu)

static float fract_f(float x)
{
    return x - (float)mp_ifloorf(x);
}

static void draw_micro_text(mp_canvas_t *fb, int x, int cy, int max_w, mp_align_t align,
                            const char *s, float scale, uint16_t color, uint8_t alpha)
{
    if (!fb || !fb->pixels || !s || !s[0] || alpha <= 3u || scale <= 0.05f) return;

    int raw_w = mp_font_measure(MP_FONT_SM, s);
    int scaled_w = mp_ifloorf((float)raw_w * scale + 0.5f);
    float cx = (float)x;
    if (align == MP_ALIGN_CENTER && max_w > 0) cx += (float)(max_w - scaled_w) * 0.5f;
    else if (align == MP_ALIGN_RIGHT && max_w > 0) cx += (float)(max_w - scaled_w);

    int y_origin = cy - mp_ifloorf(11.5f * scale + 0.5f);
    int inv_fp = mp_ifloorf(65536.0f / scale + 0.5f);

    uint16_t ch_px[32 * 24];
    mp_canvas_t ch_fb;
    mp_canvas_init(&ch_fb, ch_px, 32, 24);

    const char *p = s;
    while (*p) {
        const char *start = p;
        (void)mp_utf8_next(&p);
        size_t blen = (size_t)(p - start);
        if (blen == 0u || blen >= 8u) continue;
        char glyph_utf8[8];
        memcpy(glyph_utf8, start, blen);
        glyph_utf8[blen] = '\0';

        int adv = mp_font_measure(MP_FONT_SM, glyph_utf8);
        if (adv <= 0) continue;

        memset(ch_px, 0, sizeof(ch_px));
        mp_font_draw(&ch_fb, MP_FONT_SM, 2, 0, glyph_utf8, MP_C_WHITE, 255u);

        int px0 = mp_clampi(mp_ifloorf(cx - 2.0f * scale), fb->clip.x0, fb->clip.x1);
        int px1 = mp_clampi(mp_iceilf(cx + (float)(adv + 2) * scale), px0, fb->clip.x1);
        int py0 = mp_clampi(y_origin, fb->clip.y0, fb->clip.y1);
        int py1 = mp_clampi(y_origin + mp_iceilf(23.0f * scale), py0, fb->clip.y1);

        if (px0 < px1 && py0 < py1) {
            int sx_start_fp = mp_ifloorf((((float)px0 + 0.5f - cx) / scale + 2.5f) * 65536.0f);
            int sy_fp = mp_ifloorf((((float)py0 + 0.5f - (float)y_origin) / scale + 0.5f) * 65536.0f);
            for (int py = py0; py < py1; ++py, sy_fp += inv_fp) {
                if (sy_fp < 0) continue;
                unsigned usy = (unsigned)sy_fp;
                int iy = (int)(usy >> 16) - 1;
                if (iy < -1 || iy >= 23) continue;
                unsigned fy = (usy >> 8) & 255u;
                unsigned ify = 256u - fy;
                const uint16_t *r0 = (iy >= 0) ? &ch_px[iy * 32] : NULL;
                const uint16_t *r1 = (iy + 1 < 24) ? &ch_px[(iy + 1) * 32] : NULL;
                uint16_t *dst = &fb->pixels[py * fb->width];
                int sx_fp = sx_start_fp;
                for (int px = px0; px < px1; ++px, sx_fp += inv_fp) {
                    if (sx_fp < 0) continue;
                    unsigned usx = (unsigned)sx_fp;
                    int ix = (int)(usx >> 16) - 1;
                    if (ix < -1 || ix >= 31) continue;
                    unsigned fx = (usx >> 8) & 255u;
                    unsigned ifx = 256u - fx;
                    unsigned c00 = (r0 && ix >= 0) ? ((r0[ix] >> 5) & 0x3Fu) : 0u;
                    unsigned c10 = (r0 && ix + 1 >= 0 && ix + 1 < 32) ? ((r0[ix + 1] >> 5) & 0x3Fu) : 0u;
                    unsigned c01 = (r1 && ix >= 0) ? ((r1[ix] >> 5) & 0x3Fu) : 0u;
                    unsigned c11 = (r1 && ix + 1 >= 0 && ix + 1 < 32) ? ((r1[ix + 1] >> 5) & 0x3Fu) : 0u;
                    unsigned top = c00 * ifx + c10 * fx;
                    unsigned bot = c01 * ifx + c11 * fx;
                    unsigned cov6 = (top * ify + bot * fy + 32768u) >> 16;
                    if (cov6 == 0u) continue;
                    uint8_t eff_a = (uint8_t)((cov6 * (unsigned)alpha * 4u + 126u) / 252u);
                    if (eff_a > 3u) dst[px] = mp_blend565(dst[px], color, eff_a);
                }
            }
            mp_canvas_mark_dirty(fb, px0, py0, px1 - px0, py1 - py0);
        }
        cx += (float)adv * scale;
    }
}

static void blit_rgba_sprite(mp_canvas_t *fb, int dst_x, int dst_y,
                             const uint16_t *rgb565, const uint8_t *alpha,
                             int w, int h, uint8_t mul_alpha)
{
    if (!fb || !fb->pixels || !rgb565 || !alpha || w <= 0 || h <= 0 || mul_alpha <= 3u) return;
    int x0 = mp_clampi(dst_x, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(dst_y, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(dst_x + w, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(dst_y + h, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    if (mul_alpha >= 252u) {
        for (int py = y0; py < y1; ++py) {
            int sy = py - dst_y;
            uint16_t *row = &fb->pixels[py * fb->width];
            int row_off = sy * w - dst_x;
            for (int x = x0; x < x1; ++x) {
                int si = row_off + x;
                uint8_t eff_a = alpha[si];
                if (eff_a <= 3u) continue;
                row[x] = mp_blend565(row[x], rgb565[si], eff_a);
            }
        }
    } else {
        for (int py = y0; py < y1; ++py) {
            int sy = py - dst_y;
            uint16_t *row = &fb->pixels[py * fb->width];
            int row_off = sy * w - dst_x;
            for (int x = x0; x < x1; ++x) {
                int si = row_off + x;
                uint8_t a = alpha[si];
                if (a <= 3u) continue;
                uint8_t eff_a = (uint8_t)(((uint32_t)a * (uint32_t)mul_alpha + 127u) / 255u);
                if (eff_a <= 3u) continue;
                row[x] = mp_blend565(row[x], rgb565[si], eff_a);
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void draw_uc_bg(mp_canvas_t *fb, uc_state_t *st)
{
    if (!fb || !fb->pixels) return;
    if (st && st->assets.bg_rgb565 &&
        fb->width == UC_ASSET_BG_W && fb->height == UC_ASSET_BG_H) {
        memcpy(fb->pixels, st->assets.bg_rgb565,
               (size_t)UC_ASSET_BG_W * (size_t)UC_ASSET_BG_H * sizeof(uint16_t));
        mp_canvas_mark_dirty(fb, 0, 0, fb->width, fb->height);
        return;
    }
    mp_canvas_clear(fb, mp_rgb565(0x0B0809u));
}

static void stroke_top_rim(mp_canvas_t *fb, int x, int y, int w, int h, int r,
                           int rim_h, uint16_t col, uint8_t alpha)
{
    if (!fb || w <= 0 || h <= 0 || rim_h <= 0 || alpha <= 3u) return;
    mp_rect_t saved = fb->clip;
    int cx0 = mp_clampi(x, saved.x0, saved.x1);
    int cy0 = mp_clampi(y, saved.y0, saved.y1);
    int cx1 = mp_clampi(x + w, saved.x0, saved.x1);
    int cy1 = mp_clampi(y + rim_h, saved.y0, saved.y1);
    if (cx0 < cx1 && cy0 < cy1) {
        fb->clip = (mp_rect_t){(int16_t)cx0, (int16_t)cy0, (int16_t)cx1, (int16_t)cy1};
        mp_gfx_stroke_round_rect(fb, x, y, w, h, r, 1, col, alpha);
        fb->clip = saved;
    }
}

static void draw_uc_velvet_card(mp_canvas_t *fb, int x, int y, int w, int h, int r,
                                uint16_t border_col, uint8_t border_a, bool pressed)
{
    uint16_t fill = pressed ? mp_rgb565(0x241B22u) : mp_rgb565(0x161218u);
    uint8_t fill_a = pressed ? 228u : 212u;
    mp_gfx_fill_round_rect_a(fb, x, y, w, h, r, fill, fill_a);
    stroke_top_rim(fb, x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : 0,
                   (h < 36) ? (h / 2) : 16,
                   pressed ? mp_rgb565(0xFFE0B4u) : mp_rgb565(0xD8C4AAu),
                   pressed ? 62u : 38u);
    mp_gfx_stroke_round_rect(fb, x, y, w, h, r, 1, border_col, border_a);
}

static void draw_uc_cta(mp_canvas_t *fb, mp_box_t box, const char *label,
                        bool primary, bool disabled, bool pressed)
{
    /* Unify oversized full-width secondary CTA bars to sculpted 54px proportions while keeping full hitboxes */
    if (box.w >= 380 && box.h >= 60) {
        int nw = 340;
        int nh = 54;
        box.x = (int16_t)(box.x + (box.w - nw) / 2);
        box.y = (int16_t)(box.y + (box.h - nh) / 2);
        box.w = (int16_t)nw;
        box.h = (int16_t)nh;
    } else if (box.h >= 64) {
        int nh = 54;
        box.y = (int16_t)(box.y + (box.h - nh) / 2);
        box.h = (int16_t)nh;
    }
    int r = box.h / 2;
    int rim_h = (box.h / 3 > 14) ? (box.h / 3) : 14;
    mp_font_id_t lf = mp_ui_label_font(label, box.w - 16);
    if (disabled) {
        mp_gfx_fill_round_rect_a(fb, box.x, box.y, box.w, box.h, r,
                                 mp_rgb565(0x161419u), 185u);
        mp_gfx_stroke_round_rect(fb, box.x, box.y, box.w, box.h, r, 1,
                                 mp_rgb565(0x4A444Eu), 90u);
        mp_ui_label(fb, (mp_box_t){(int16_t)(box.x + 8), box.y,
                                   (int16_t)(box.w - 16), box.h},
                    lf, MP_ALIGN_CENTER, label, mp_rgb565(0x7E7A84u));
        return;
    }
    if (primary) {
        mp_gfx_fill_round_rect_a(fb, box.x - 3, box.y + 2, box.w + 6, box.h + 4,
                                 r + 2, mp_rgb565(0xFF4C01u), pressed ? 20u : 34u);
        mp_gfx_fill_vgrad_round_rect(fb, box.x, box.y, box.w, box.h, r,
                                     pressed ? 0xD6460Cu : 0xFF5C14u,
                                     pressed ? 0xB82E00u : 0xE23B00u);
        stroke_top_rim(fb, box.x, box.y, box.w, box.h, r, rim_h,
                       mp_rgb565(0xFFB488u), pressed ? 90u : 150u);
        mp_ui_label(fb, (mp_box_t){(int16_t)(box.x + 8), box.y,
                                   (int16_t)(box.w - 16), box.h},
                    lf, MP_ALIGN_CENTER, label, MP_C_WHITE);
        return;
    }
    mp_gfx_fill_round_rect_a(fb, box.x, box.y, box.w, box.h, r,
                             pressed ? mp_rgb565(0x2B1D1Cu) : mp_rgb565(0x1D1820u),
                             pressed ? 235u : 225u);
    stroke_top_rim(fb, box.x + 1, box.y + 1, box.w - 2, box.h - 2,
                   r > 1 ? r - 1 : 0, rim_h,
                   mp_rgb565(0xD8C4AAu), pressed ? 70u : 42u);
    mp_gfx_stroke_round_rect(fb, box.x, box.y, box.w, box.h, r, 1,
                             pressed ? MP_C_ORANGE : mp_rgb565(0x6E5B42u),
                             pressed ? 235u : 175u);
    mp_ui_label(fb, (mp_box_t){(int16_t)(box.x + 8), box.y,
                               (int16_t)(box.w - 16), box.h},
                lf, MP_ALIGN_CENTER, label,
                pressed ? MP_C_WHITE : mp_rgb565(0xF6EFE6u));
}

static void draw_uc_header(mp_canvas_t *fb, const char *title, uint16_t title_col,
                           const char *right_pill, uint16_t right_col,
                           bool accent_pill, bool right_pressed)
{
    (void)accent_pill;
    uint16_t ivory = mp_rgb565(0xF6EFE6u);
    mp_icon_chevron_left(fb, 36, 30, 20, ivory);
    bool has_right = (right_pill && right_pill[0] != '\0');
    int end = has_right ? (MP_NAV_ACTION_X - 4) : (MP_LCD_W - MP_NAV_BACK_W);
    int room = end - MP_NAV_BACK_W;
    int tw_title = mp_font_measure(MP_FONT_BODY, title ? title : "");
    uint16_t tcol = (title_col == MP_C_TEXT) ? ivory : title_col;
    if (tw_title <= room) {
        int tx = mp_clampi((MP_LCD_W - tw_title) / 2, MP_NAV_BACK_W, end - tw_title);
        int ty = 30 - mp_font_line_height(MP_FONT_BODY) / 2;
        mp_font_draw(fb, MP_FONT_BODY, tx, ty, title, tcol, 255u);
    } else {
        mp_ui_label(fb, (mp_box_t){MP_NAV_BACK_W, 8, (int16_t)room, 44},
                    MP_FONT_BODY, MP_ALIGN_CENTER, title, tcol);
    }

    if (has_right) {
        int tw = mp_font_measure(MP_FONT_SM, right_pill);
        int pw = mp_clampi(tw + 26, 62, 112);
        int px = 456 - pw;
        mp_gfx_fill_round_rect_a(fb, px, 15, pw, 30, 15,
                                 right_pressed ? mp_rgb565(0x2E1D15u) : mp_rgb565(0x1C1B20u),
                                 right_pressed ? 235u : 220u);
        mp_gfx_stroke_round_rect(fb, px, 15, pw, 30, 15, 1,
                                 right_pressed ? mp_rgb565(0xFF8C42u) : mp_rgb565(0x6E5B42u),
                                 right_pressed ? 235u : 165u);
        uint16_t pill_ink = right_pressed ? MP_C_WHITE
                          : (right_col == MP_C_TEXT_TER ? mp_rgb565(0xD6B888u) : right_col);
        mp_ui_label(fb, (mp_box_t){(int16_t)(px + 4), 15, (int16_t)(pw - 8), 30}, MP_FONT_SM,
                    MP_ALIGN_CENTER, right_pill, pill_ink);
    }
}

static void draw_stepper_circle(mp_canvas_t *fb, mp_box_t box, bool is_plus,
                                bool enabled, bool pressed)
{
    float cx = (float)(box.x + box.w / 2);
    float cy = (float)(box.y + box.h / 2);
    float r = (box.h < 54) ? 20.0f : 22.0f;
    uint16_t fill = !enabled ? mp_rgb565(0x1D1A22u)
                  : (pressed ? MP_C_ORANGE : mp_rgb565(0x241E24u));
    uint16_t edge = !enabled ? mp_rgb565(0x5A5260u)
                  : (pressed ? mp_rgb565(0xFFA070u) : mp_rgb565(0x7A6448u));
    uint16_t ink = enabled ? MP_C_WHITE : mp_rgb565(0x7A7E88u);
    mp_gfx_fill_circle(fb, cx, cy, r, fill, enabled ? 245u : 205u);
    mp_gfx_stroke_circle(fb, cx, cy, r, 1.2f, edge, enabled ? 225u : 135u);
    mp_gfx_line(fb, cx - 7.0f, cy, cx + 7.0f, cy, 2.4f, ink, 255u);
    if (is_plus) {
        mp_gfx_line(fb, cx, cy - 7.0f, cx, cy + 7.0f, 2.4f, ink, 255u);
    }
}

static void draw_wifi_wave_icon_anim(mp_canvas_t *fb, int cx, int cy, float anim_t, bool pressed)
{
    float fx = (float)cx;
    float fy = (float)(cy + 6);
    uint16_t col = pressed ? MP_C_ORANGE : mp_rgb565(0xA6ACB8u);
    mp_gfx_fill_circle(fb, fx, fy, 2.2f, col, 255u);
    for (int k = 0; k < 3; ++k) {
        float w = 0.5f + 0.5f * mp_sinf(anim_t * 4.2f - (float)k * 0.9f);
        uint8_t a = (uint8_t)(125.0f + w * 130.0f);
        mp_gfx_arc(fb, fx, fy, 5.8f + (float)k * 4.4f, 1.9f, -46.0f, 92.0f, col, a);
    }
}

static void draw_mini_qr_icon(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    int x0 = cx - 8, y0 = cy - 8;
    mp_gfx_stroke_round_rect(fb, x0, y0, 6, 6, 1, 2, col, 235u);
    mp_gfx_stroke_round_rect(fb, x0 + 10, y0, 6, 6, 1, 2, col, 235u);
    mp_gfx_stroke_round_rect(fb, x0, y0 + 10, 6, 6, 1, 2, col, 235u);
    mp_gfx_fill_rect(fb, x0 + 10, y0 + 10, 3, 3, col);
    mp_gfx_fill_rect(fb, x0 + 14, y0 + 10, 2, 2, col);
    mp_gfx_fill_rect(fb, x0 + 10, y0 + 14, 2, 2, col);
    mp_gfx_fill_rect(fb, x0 + 13, y0 + 13, 3, 3, col);
}

static void draw_rssi_bars(mp_canvas_t *fb, int x, int y, int8_t rssi)
{
    int bars = (rssi > -58) ? 4 : (rssi > -68) ? 3 : (rssi > -80) ? 2 : 1;
    uint16_t col = (bars >= 3) ? MP_C_OK : (bars == 2 ? MP_C_WARN : MP_C_ORANGE);
    for (int i = 0; i < 4; ++i) {
        int bh = 5 + i * 4;
        mp_gfx_fill_round_rect(fb, x + i * 7, y + (18 - bh), 4, bh, 1,
                               (i < bars) ? col : MP_C_GRAY5);
    }
}

static void draw_target_reticle(mp_canvas_t *fb, int cx, int cy, float anim_t, uint16_t col)
{
    float fx = (float)cx, fy = (float)cy;
    float p = 0.5f + 0.5f * mp_sinf(anim_t * 8.0f);
    mp_gfx_stroke_circle(fb, fx, fy, 11.0f + p * 2.2f, 1.3f, col, (uint8_t)(120.0f + p * 100.0f));
    mp_gfx_stroke_circle(fb, fx, fy, 8.0f, 1.7f, col, 255u);
    mp_gfx_line(fb, fx - 12.0f, fy, fx - 5.0f, fy, 1.5f, col, 255u);
    mp_gfx_line(fb, fx + 5.0f, fy, fx + 12.0f, fy, 1.5f, col, 255u);
    mp_gfx_line(fb, fx, fy - 12.0f, fx, fy - 5.0f, 1.5f, col, 255u);
    mp_gfx_line(fb, fx, fy + 5.0f, fx, fy + 12.0f, 1.5f, col, 255u);
    mp_gfx_fill_circle(fb, fx, fy, 2.2f, col, 255u);
}

static void draw_victory_crest(mp_canvas_t *fb, int cx, int cy, bool spy_win, uint16_t col)
{
    float fx = (float)cx, fy = (float)cy;
    if (spy_win) {
        /* Geometric Split-Diamond Spy Emblem */
        mp_gfx_fill_tri(fb, fx, fy - 10.0f, fx - 10.0f, fy, fx, fy + 10.0f, col, 255u);
        mp_gfx_fill_tri(fb, fx, fy - 10.0f, fx + 10.0f, fy, fx, fy + 10.0f, MP_C_TEXT, 220u);
        mp_gfx_fill_circle(fb, fx, fy, 2.6f, MP_C_BG, 255u);
    } else {
        /* Crisp 3-Point Geometric Crown */
        mp_gfx_fill_tri(fb, fx - 10.0f, fy + 6.0f, fx - 12.0f, fy - 6.0f, fx - 3.5f, fy + 1.0f, col, 255u);
        mp_gfx_fill_tri(fb, fx - 5.5f, fy + 6.0f, fx, fy - 9.0f, fx + 5.5f, fy + 6.0f, col, 255u);
        mp_gfx_fill_tri(fb, fx + 3.5f, fy + 1.0f, fx + 12.0f, fy - 6.0f, fx + 10.0f, fy + 6.0f, col, 255u);
        mp_gfx_fill_round_rect(fb, cx - 10, cy + 6, 20, 3, 1, col);
    }
}

static void draw_qr(mp_canvas_t *fb, const uc_state_t *st, mp_box_t box)
{
    mp_gfx_fill_round_rect(fb, box.x, box.y, box.w, box.h, 20, MP_C_WHITE);
    if (!st->qr_size || !fb->pixels) return;
    int pad = (box.w - st->qr_size) / 2;
    int qx = box.x + pad, qy = box.y + pad;
    for (int y = 0; y < st->qr_size; ++y) {
        int py = qy + y;
        if (py < 0 || py >= fb->height) continue;
        const uint8_t *row = &st->qr_bits[y * UC_QR_STRIDE];
        uint16_t *dst = &fb->pixels[py * fb->width + qx];
        for (int x = 0; x < st->qr_size; ++x) {
            if (qx + x >= 0 && qx + x < fb->width && (row[x >> 3] & (uint8_t)(0x80u >> (x & 7)))) {
                dst[x] = MP_C_BG;
            }
        }
    }
}

static const char *role_label(uint8_t r, bool en)
{
    if (r == UC_ROLE_SPY) return en ? "Spy" : "卧底";
    if (r == UC_ROLE_BLANK) return en ? "Blank" : "白板";
    return en ? "Civ" : "平民";
}

static void render_menu(const uc_state_t *st, mp_canvas_t *fb, bool en)
{
    /* Header (y=8..54): left < chevron (36,30), warm-ivory title, always-visible frosted Rules pill */
    draw_uc_header(fb, en ? "Undercover" : "谁是卧底", MP_C_TEXT,
                   en ? "Rules" : "规则", MP_C_TEXT_TER, true,
                   st->pressed_id == UC_HIT_HDR_RIGHT);

    /* Levitating illustrated 3-card noir deck (324x192) */
    int dx = (MP_LCD_W - UC_ASSET_DECK_W) / 2;
    int dy = 62 + mp_ifloorf(mp_sinf(st->anim_t * 2.0f) * 3.0f);
    if (st->assets.deck_rgb565 && st->assets.deck_alpha) {
        blit_rgba_sprite(fb, dx, dy, st->assets.deck_rgb565, st->assets.deck_alpha,
                         UC_ASSET_DECK_W, UC_ASSET_DECK_H, 255u);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, dx + 88, dy + 10, 148, 172, 16,
                                     UC_C_OBSIDIAN_TOP, UC_C_OBSIDIAN_BOT);
        mp_gfx_stroke_round_rect(fb, dx + 88, dy + 10, 148, 172, 16, 1,
                                 mp_rgb565(0xC8A878u), 190u);
    }

    int ribbon_cy = dy + 134;
    draw_micro_text(fb, 180, ribbon_cy, 120, MP_ALIGN_CENTER,
                    en ? "SECRET" : "机密身份", 0.72f, mp_rgb565(0xEED08Au), 255u);

    float eye_pulse = 0.5f + 0.5f * mp_sinf(st->anim_t * 3.0f);
    uint8_t eye_a = (uint8_t)(20u + (unsigned)mp_ifloorf(eye_pulse * 45.0f + 0.5f));
    mp_gfx_fill_circle(fb, 240.0f, (float)(dy + 45), 4.0f, mp_rgb565(0xF6D37Au), eye_a);

    /* Compact 1-tap player count selector (3..8, x=78..402, y=262..304) */
    uint8_t n = st->prefs.player_count;
    if (n < UC_MIN_PLAYERS) n = UC_MIN_PLAYERS;
    if (n > UC_MAX_PLAYERS) n = UC_MAX_PLAYERS;
    float pop_pulse = (st->seat_pop_ms > 0u)
                          ? mp_sinf(((float)st->seat_pop_ms / 220.0f) * UC_PI_F)
                          : 0.0f;
    uint16_t silver_inactive = mp_rgb565(0x7E8490u);

    for (uint8_t i = 0u; i <= (uint8_t)(UC_MAX_PLAYERS - UC_MIN_PLAYERS); ++i) {
        uint8_t val = (uint8_t)(UC_MIN_PLAYERS + i);
        mp_box_t sb = UC_BOX_MENU_SCRUB(i);
        bool selected = (val == n);
        bool pressed = (st->pressed_id == (int8_t)(UC_HIT_MENU_P3 + i));
        if (pressed) {
            mp_gfx_fill_round_rect_a(fb, sb.x + 3, sb.y + 1, sb.w - 6, sb.h - 4,
                                     MP_RADIUS_BTN, MP_C_WHITE, 28u);
        }
        char lbl[8];
        snprintf(lbl, sizeof(lbl), en ? "%uP" : "%u人", (unsigned)val);
        if (selected) {
            int ty = sb.y + 4; /* 266 -> baseline 290 */
            mp_font_draw_aligned(fb, MP_FONT_BODY, sb.x, ty, sb.w, MP_ALIGN_CENTER,
                                 lbl, MP_C_WHITE, 255u);
            float dot_x = (float)(sb.x + sb.w / 2);
            float dot_y = 298.0f;
            mp_gfx_fill_circle(fb, dot_x, dot_y, 6.5f + pop_pulse * 1.5f,
                               MP_C_ORANGE, (uint8_t)(85.0f + pop_pulse * 40.0f));
            mp_gfx_fill_circle(fb, dot_x, dot_y, 3.2f + pop_pulse * 0.5f, MP_C_ORANGE, 255u);
        } else {
            int ty = sb.y + 10; /* 272 -> shared baseline 290 */
            mp_font_draw_aligned(fb, MP_FONT_SM, sb.x, ty, sb.w, MP_ALIGN_CENTER,
                                 lbl, pressed ? MP_C_WHITE : silver_inactive, 255u);
        }
    }

    /* Subtitle meta line (y=308..332) */
    const char *cat_str = (st->prefs.cat == 0u) ? (en ? "Mixed" : "综合")
                                                : uc_cat_name(st->prefs.cat, en);
    char meta[64];
    if (en) {
        if (st->prefs.blank_on) {
            snprintf(meta, sizeof(meta), "%u Spy · White · %s · Pass",
                     (unsigned)st->prefs.spy_count, cat_str);
        } else {
            snprintf(meta, sizeof(meta), "%u Spy · %s · Pass & Play",
                     (unsigned)st->prefs.spy_count, cat_str);
        }
    } else {
        if (st->prefs.blank_on) {
            snprintf(meta, sizeof(meta), "%u 卧底 · 含白板 · %s · 传机",
                     (unsigned)st->prefs.spy_count, cat_str);
        } else {
            snprintf(meta, sizeof(meta), "%u 卧底 · %s词库 · 传机即玩",
                     (unsigned)st->prefs.spy_count, cat_str);
        }
    }
    bool meta_pressed = (st->pressed_id == UC_HIT_MENU_META);
    mp_ui_label(fb, (mp_box_t){UC_BOX_MENU_META.x, 308, UC_BOX_MENU_META.w, 24},
                MP_FONT_SM, MP_ALIGN_CENTER, meta,
                meta_pressed ? mp_rgb565(0xE8C882u) : mp_rgb565(0x9A9CA4u));

    /* Sculpted Centered Orange CTA Capsule (x=88, y=342, w=304, h=54, r=27) */
    mp_box_t play_b = UC_BOX_MENU_PLAY;
    bool cta_pressed = (st->pressed_id == UC_HIT_MENU_PLAY);
    mp_gfx_fill_round_rect_a(fb, play_b.x - 3, play_b.y + 2, play_b.w + 6, play_b.h + 4,
                             29, mp_rgb565(0xFF4C01u), cta_pressed ? 22u : 38u);
    mp_gfx_fill_vgrad_round_rect(fb, play_b.x, play_b.y, play_b.w, play_b.h, 27,
                                 cta_pressed ? 0xD6460Cu : 0xFF5C14u,
                                 cta_pressed ? 0xB82E00u : 0xE23B00u);
    stroke_top_rim(fb, play_b.x, play_b.y, play_b.w, play_b.h, 27, 18,
                   mp_rgb565(0xFFB488u), cta_pressed ? 90u : 150u);
    mp_ui_label(fb, (mp_box_t){(int16_t)(play_b.x + 8), play_b.y,
                               (int16_t)(play_b.w - 16), play_b.h},
                MP_FONT_BODY, MP_ALIGN_CENTER, en ? "Deal Cards" : "开始发牌", MP_C_WHITE);

    /* Balanced Center-Hugging Bottom Mode Row (x=240 divider, y=424..446) */
    mp_gfx_vline(fb, 240, 424, 23, mp_rgb565(0xB8BCC6u), 75u);

    uint16_t mode_ink = mp_rgb565(0xD0D4DCu);
    uint16_t mode_icon = mp_rgb565(0xA6ACB8u);

    bool en_p = (st->pressed_id == UC_HIT_MENU_ESPNOW);
    const char *en_lbl = en ? "ESP-NOW" : "ESP-NOW 联机";
    int en_tw = mp_clampi(mp_font_measure(MP_FONT_SM, en_lbl), 24, 148);
    int en_sx = 222 - (20 + 8 + en_tw);
    if (en_p) {
        int pill_x = mp_clampi(en_sx - 12, UC_BOX_MENU_ESPNOW.x, 220);
        int pill_w = 232 - pill_x;
        mp_gfx_fill_round_rect_a(fb, pill_x, UC_BOX_MENU_ESPNOW.y + 2,
                                 pill_w, UC_BOX_MENU_ESPNOW.h - 4, 21, MP_C_WHITE, 28u);
        mp_gfx_stroke_round_rect(fb, pill_x, UC_BOX_MENU_ESPNOW.y + 2,
                                 pill_w, UC_BOX_MENU_ESPNOW.h - 4, 21, 1, MP_C_ORANGE, 140u);
    }
    draw_wifi_wave_icon_anim(fb, en_sx + 10, UC_BOX_MENU_ESPNOW.y + 21, st->anim_t, en_p);
    mp_ui_label(fb, (mp_box_t){(int16_t)(en_sx + 28), UC_BOX_MENU_ESPNOW.y,
                               (int16_t)(en_tw + 2), UC_BOX_MENU_ESPNOW.h},
                MP_FONT_SM, MP_ALIGN_LEFT, en_lbl, en_p ? MP_C_WHITE : mode_ink);

    bool web_p = (st->pressed_id == UC_HIT_MENU_WEB);
    const char *web_lbl = en ? "Web Room" : "手机扫码房";
    int web_tw = mp_clampi(mp_font_measure(MP_FONT_SM, web_lbl), 24, 148);
    int web_sx = 258;
    if (web_p) {
        int pill_w = mp_clampi(26 + web_tw + 24, 90, UC_BOX_MENU_WEB.w);
        mp_gfx_fill_round_rect_a(fb, 248, UC_BOX_MENU_WEB.y + 2,
                                 pill_w, UC_BOX_MENU_WEB.h - 4, 21, MP_C_WHITE, 28u);
        mp_gfx_stroke_round_rect(fb, 248, UC_BOX_MENU_WEB.y + 2,
                                 pill_w, UC_BOX_MENU_WEB.h - 4, 21, 1, MP_C_ORANGE, 140u);
    }
    draw_mini_qr_icon(fb, web_sx + 9, UC_BOX_MENU_WEB.y + 23,
                      web_p ? MP_C_ORANGE : mode_icon);
    mp_ui_label(fb, (mp_box_t){(int16_t)(web_sx + 26), UC_BOX_MENU_WEB.y,
                               (int16_t)(web_tw + 2), UC_BOX_MENU_WEB.h},
                MP_FONT_SM, MP_ALIGN_LEFT, web_lbl, web_p ? MP_C_WHITE : mode_ink);
}

static void render_pass_setup(const uc_state_t *st, mp_canvas_t *fb, bool en)
{
    draw_uc_header(fb, en ? "Table Rules" : "局规设置", MP_C_TEXT, NULL, 0u, false, false);

    uint8_t max_spy = (uint8_t)((st->prefs.player_count - 1u) / 2u);
    static const int16_t row_y[4] = {62, 134, 206, 278};
    uint16_t bronze = mp_rgb565(0x6E5B42u);
    uint16_t ivory = mp_rgb565(0xF6EFE6u);
    for (int i = 0; i < 4; ++i) {
        draw_uc_velvet_card(fb, 24, row_y[i], 432, 62, 18, bronze, 135u, false);
    }

    char v0[8], v1[8];
    snprintf(v0, sizeof(v0), "%u", (unsigned)st->prefs.player_count);
    snprintf(v1, sizeof(v1), "%u", (unsigned)st->prefs.spy_count);

    mp_ui_label(fb, (mp_box_t){42, 62, 190, 62}, MP_FONT_BODY, MP_ALIGN_LEFT,
                en ? "Players" : "玩家人数", ivory);
    draw_stepper_circle(fb, UC_BOX_PASS_PMINUS, false,
                        st->prefs.player_count > UC_MIN_PLAYERS,
                        st->pressed_id == UC_HIT_PASS_PMINUS);
    mp_ui_label(fb, (mp_box_t){320, 62, 60, 62}, MP_FONT_LG, MP_ALIGN_CENTER, v0, MP_C_ORANGE);
    draw_stepper_circle(fb, UC_BOX_PASS_PPLUS, true,
                        st->prefs.player_count < UC_MAX_PLAYERS,
                        st->pressed_id == UC_HIT_PASS_PPLUS);

    mp_ui_label(fb, (mp_box_t){42, 134, 190, 62}, MP_FONT_BODY, MP_ALIGN_LEFT,
                en ? "Spies" : "卧底人数", ivory);
    draw_stepper_circle(fb, UC_BOX_PASS_SMINUS, false,
                        st->prefs.spy_count > 1u,
                        st->pressed_id == UC_HIT_PASS_SMINUS);
    mp_ui_label(fb, (mp_box_t){320, 134, 60, 62}, MP_FONT_LG, MP_ALIGN_CENTER, v1, MP_C_ORANGE);
    draw_stepper_circle(fb, UC_BOX_PASS_SPLUS, true,
                        st->prefs.spy_count < max_spy,
                        st->pressed_id == UC_HIT_PASS_SPLUS);

    mp_ui_label(fb, (mp_box_t){42, 206, 190, 62}, MP_FONT_BODY, MP_ALIGN_LEFT,
                en ? "Mr. White" : "加入白板", ivory);
    draw_uc_cta(fb, (mp_box_t){284, 216, 156, 42},
                st->prefs.blank_on ? (en ? "ON" : "开启") : (en ? "OFF" : "关闭"),
                st->prefs.blank_on != 0u, false,
                st->pressed_id == UC_HIT_PASS_BLANK);

    mp_ui_label(fb, (mp_box_t){42, 278, 190, 62}, MP_FONT_BODY, MP_ALIGN_LEFT,
                en ? "Word Pack" : "词库分类", ivory);
    draw_uc_cta(fb, (mp_box_t){284, 288, 156, 42}, uc_cat_name(st->prefs.cat, en),
                false, false, st->pressed_id == UC_HIT_PASS_CAT);

    draw_uc_cta(fb, UC_BOX_PASS_START, en ? "Deal Cards" : "开始发牌",
                true, false, st->pressed_id == UC_HIT_PASS_START);
}

static void render_espnow_seats(const uc_state_t *st, mp_canvas_t *fb, bool en)
{
    uint16_t bronze = mp_rgb565(0x6E5B42u);
    uint16_t ivory = mp_rgb565(0xF6EFE6u);
    char sub[64];
    snprintf(sub, sizeof(sub), en ? "Room #%u · %u/%u" : "房间 #%u · %u/%u 人",
             (unsigned)st->g.room_code, (unsigned)st->g.count, (unsigned)UC_MAX_PLAYERS);
    draw_uc_velvet_card(fb, 24, 58, 432, 48, 16, bronze, 140u, false);
    mp_ui_label(fb, (mp_box_t){40, 58, 280, 48}, MP_FONT_BODY, MP_ALIGN_LEFT, sub, ivory);
    uint8_t pulse_a = (uint8_t)(135.0f + 120.0f * (0.5f + 0.5f * mp_sinf(st->pulse_phase)));
    mp_gfx_fill_circle(fb, 432.0f, 82.0f, 4.5f, st->en_is_host ? MP_C_OK : MP_C_ORANGE, pulse_a);

    for (uint8_t i = 0u; i < UC_MAX_PLAYERS; ++i) {
        int col = (int)(i % 2u), row = (int)(i / 2u);
        int x = 24 + col * 224;
        int y = 118 + row * 60;
        bool filled = (i < st->g.count);
        bool is_me = filled && ((st->en_is_host && i == 0u) ||
                                (!st->en_is_host && (int)i == st->en_my_idx));
        char num[4];
        snprintf(num, sizeof(num), "%u", (unsigned)(i + 1u));
        if (filled) {
            draw_uc_velvet_card(fb, x, y, 208, 52, 16,
                                is_me ? MP_C_ORANGE : bronze, is_me ? 225u : 135u, false);
            mp_gfx_fill_circle(fb, (float)(x + 24), (float)(y + 26), 13.0f,
                               is_me ? MP_C_ORANGE : mp_rgb565(0x2A2228u), 255u);
            mp_gfx_stroke_circle(fb, (float)(x + 24), (float)(y + 26), 13.0f, 1.0f,
                                 is_me ? mp_rgb565(0xFFB488u) : mp_rgb565(0x8C724Eu),
                                 is_me ? 165u : 185u);
            mp_ui_label(fb, (mp_box_t){(int16_t)(x + 11), (int16_t)(y + 13), 26, 26},
                        MP_FONT_SM, MP_ALIGN_CENTER, num, is_me ? MP_C_WHITE : ivory);
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, x + 46, y + 13, 148,
                                    MP_ALIGN_LEFT, st->g.p[i].nick, MP_C_WHITE);
        } else {
            mp_gfx_fill_round_rect_a(fb, x, y, 208, 52, 16, mp_rgb565(0x131015u), 135u);
            mp_gfx_stroke_round_rect(fb, x, y, 208, 52, 16, 1, mp_rgb565(0x4E4239u), 85u);
            mp_gfx_fill_circle(fb, (float)(x + 24), (float)(y + 26), 13.0f,
                               mp_rgb565(0x1B171Eu), 195u);
            mp_ui_label(fb, (mp_box_t){(int16_t)(x + 11), (int16_t)(y + 13), 26, 26},
                        MP_FONT_SM, MP_ALIGN_CENTER, num, mp_rgb565(0x6A6470u));
            mp_ui_label(fb, (mp_box_t){(int16_t)(x + 46), y, 148, 52}, MP_FONT_SM, MP_ALIGN_LEFT,
                        en ? "Open Seat" : "等待入座", mp_rgb565(0x706A76u));
        }
    }

    if (st->en_is_host) {
        draw_uc_cta(fb, UC_BOX_EN_CTA,
                    st->g.count >= UC_MIN_PLAYERS ? (en ? "Deal Cards" : "开始发牌")
                                                  : (en ? "Need 3+ Players" : "等待加入（至少 3 人）"),
                    true, st->g.count < UC_MIN_PLAYERS, st->pressed_id == UC_HIT_EN_START);
    } else {
        draw_uc_velvet_card(fb, 32, 370, 416, 70, 35, bronze, 130u, false);
        mp_ui_label(fb, UC_BOX_EN_CTA, MP_FONT_BODY, MP_ALIGN_CENTER,
                    en ? "Waiting for host to deal..." : "已入座，等待房主发牌...",
                    mp_rgb565(0xC8C4BCu));
    }
}

static void render_espnow_scan(const uc_state_t *st, mp_canvas_t *fb, bool en)
{
    uint16_t bronze = mp_rgb565(0x6E5B42u);
    if (st->room_count == 0u) {
        const float cx = 240.0f, cy = 180.0f;
        mp_gfx_fill_circle(fb, cx, cy, 102.0f, mp_rgb565(0x0B090Du), 145u);
        mp_gfx_stroke_circle(fb, cx, cy, 36.0f, 1.0f, bronze, 135u);
        mp_gfx_stroke_circle(fb, cx, cy, 68.0f, 1.0f, bronze, 135u);
        mp_gfx_stroke_circle(fb, cx, cy, 100.0f, 1.0f, bronze, 135u);
        mp_gfx_line(fb, cx - 104.0f, cy, cx + 104.0f, cy, 1.0f, bronze, 95u);
        mp_gfx_line(fb, cx, cy - 104.0f, cx, cy + 104.0f, 1.0f, bronze, 95u);

        float t0 = fract_f(st->anim_t * 0.50f);
        float t1 = fract_f(t0 + 0.5f);
        mp_gfx_stroke_circle(fb, cx, cy, 16.0f + t0 * 84.0f, 2.0f, MP_C_ORANGE, (uint8_t)((1.0f - t0) * 195.0f));
        mp_gfx_stroke_circle(fb, cx, cy, 16.0f + t1 * 84.0f, 1.4f, mp_rgb565(0xE8C882u), (uint8_t)((1.0f - t1) * 120.0f));

        float sweep_deg = st->anim_t * 135.0f;
        mp_gfx_arc(fb, cx, cy, 68.0f, 2.6f, sweep_deg + 90.0f - 54.0f, 54.0f, MP_C_ORANGE, 220u);
        mp_gfx_arc(fb, cx, cy, 100.0f, 2.0f, sweep_deg + 90.0f - 36.0f, 36.0f, MP_C_ORANGE, 145u);
        mp_gfx_fill_circle(fb, cx, cy, 7.5f, MP_C_ORANGE, 255u);
        mp_gfx_fill_circle(fb, cx, cy, 2.5f, MP_C_WHITE, 255u);

        mp_font_draw_aligned(fb, MP_FONT_BODY, 32, 296, 416, MP_ALIGN_CENTER,
                             en ? "Scanning nearby rooms..." : "正在搜索附近房间...",
                             mp_rgb565(0xF6EFE6u), 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 328, 416, MP_ALIGN_CENTER,
                             en ? "Or create your own table below" : "或点击下方创建自己的房间",
                             mp_rgb565(0xA6ACB8u), 255u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 56, 416, MP_ALIGN_CENTER,
                             en ? "Nearby Rooms · Tap to Join" : "发现附近房间 · 点按入座",
                             mp_rgb565(0xD6B888u), 255u);
        for (uint8_t i = 0u; i < st->room_count && i < 3u; ++i) {
            mp_box_t rb = UC_BOX_EN_ROOM(i);
            bool pressed = (st->pressed_id == (int8_t)(UC_HIT_EN_ROOM0 + i));
            draw_uc_velvet_card(fb, rb.x, rb.y, rb.w, rb.h, 18,
                                pressed ? MP_C_ORANGE : bronze, pressed ? 235u : 145u, pressed);

            char code[16], cnt[16];
            snprintf(code, sizeof(code), "#%u", (unsigned)st->rooms[i].room_code);
            snprintf(cnt, sizeof(cnt), "%u/8", (unsigned)st->rooms[i].count);
            mp_gfx_fill_round_rect_a(fb, rb.x + 14, rb.y + 18, 76, 38, 12,
                                     mp_rgb565(0x2F160Cu), 230u);
            mp_gfx_stroke_round_rect(fb, rb.x + 14, rb.y + 18, 76, 38, 12, 1,
                                     mp_rgb565(0x8C5834u), 165u);
            mp_ui_label(fb, (mp_box_t){(int16_t)(rb.x + 14), (int16_t)(rb.y + 18), 76, 38}, MP_FONT_BODY,
                        MP_ALIGN_CENTER, code, MP_C_ORANGE);
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, rb.x + 104, rb.y + 23, 210,
                                    MP_ALIGN_LEFT, st->rooms[i].host_nick, MP_C_WHITE);
            mp_ui_label(fb, (mp_box_t){(int16_t)(rb.x + 322), (int16_t)(rb.y + 24), 52, 26}, MP_FONT_SM,
                        MP_ALIGN_RIGHT, cnt, mp_rgb565(0xC8C4BCu));
            draw_rssi_bars(fb, rb.x + 386, rb.y + 28, st->rooms[i].rssi);
        }
    }

    draw_uc_cta(fb, UC_BOX_EN_CTA, en ? "Create Room" : "创建房间",
                true, false, st->pressed_id == UC_HIT_EN_CREATE);
}

static void render_web_setup(const uc_state_t *st, mp_canvas_t *fb, bool en)
{
    uint16_t bronze = mp_rgb565(0x6E5B42u);
    uint16_t gold_br = mp_rgb565(0xE8C882u);
    const char *mode_pill = st->web_hotspot ? (en ? "Hotspot" : "热点") : (en ? "Wi-Fi" : "同Wi-Fi");
    draw_uc_header(fb, en ? "Phone Room" : "手机扫码房", MP_C_TEXT,
                   mode_pill, MP_C_TEXT_TER, true, st->pressed_id == UC_HIT_HDR_RIGHT);

    /* Subtle Art-Deco metallic-gold L-brackets framing the QR box (4px outside) */
    float bx0 = (float)(UC_BOX_WEB_QR.x - 4);
    float by0 = (float)(UC_BOX_WEB_QR.y - 4);
    float bx1 = (float)(UC_BOX_WEB_QR.x + UC_BOX_WEB_QR.w + 4);
    float by1 = (float)(UC_BOX_WEB_QR.y + UC_BOX_WEB_QR.h + 4);
    const float arm = 16.0f;
    mp_gfx_line(fb, bx0, by0, bx0 + arm, by0, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx0, by0, bx0, by0 + arm, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx1 - arm, by0, bx1, by0, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx1, by0, bx1, by0 + arm, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx0, by1, bx0 + arm, by1, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx0, by1 - arm, bx0, by1, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx1 - arm, by1, bx1, by1, 2.0f, gold_br, 215u);
    mp_gfx_line(fb, bx1, by1 - arm, bx1, by1, 2.0f, gold_br, 215u);

    if (st->web_on && st->qr_size > 0) {
        draw_qr(fb, st, UC_BOX_WEB_QR);
    } else {
        draw_uc_velvet_card(fb, UC_BOX_WEB_QR.x, UC_BOX_WEB_QR.y,
                            UC_BOX_WEB_QR.w, UC_BOX_WEB_QR.h, 20, bronze, 145u, false);
        mp_ui_label(fb, UC_BOX_WEB_QR, MP_FONT_SM, MP_ALIGN_CENTER,
                    st->web_hotspot ? (en ? "Starting AP..." : "正在开启热点...")
                                    : (en ? "Connect Wi-Fi" : "请先连接 Wi-Fi"),
                    mp_rgb565(0xC8C4BCu));
    }

    char info[56];
    snprintf(info, sizeof(info), en ? "Room #%u · %u/8" : "房间 #%u · %u/8 人",
             (unsigned)st->g.room_code, (unsigned)st->g.count);
    if (st->http_st.ap_active) {
        mp_gfx_fill_round_rect_a(fb, 36, 266, 254, 34, 17, mp_rgb565(0x261410u), 220u);
        mp_gfx_stroke_round_rect(fb, 36, 266, 254, 34, 17, 1, mp_rgb565(0x8C5232u), 165u);
        mp_ui_label(fb, (mp_box_t){44, 266, 238, 34}, MP_FONT_SM, MP_ALIGN_CENTER, info, MP_C_ORANGE);

        bool qp = (st->pressed_id == UC_HIT_WEB_QRTAG || st->pressed_id == UC_HIT_WEB_QR);
        draw_uc_velvet_card(fb, UC_BOX_WEB_QRTAG.x, UC_BOX_WEB_QRTAG.y,
                            UC_BOX_WEB_QRTAG.w, UC_BOX_WEB_QRTAG.h, 17,
                            qp ? MP_C_ORANGE : bronze, qp ? 225u : 165u, qp);
        const char *qlbl = st->web_show_wifi_qr ? (en ? "Show URL QR" : "切换进房码")
                                                : (en ? "Show Wi-Fi QR" : "切换Wi-Fi码");
        mp_ui_label(fb, UC_BOX_WEB_QRTAG, MP_FONT_SM, MP_ALIGN_CENTER, qlbl, MP_C_WHITE);
    } else {
        mp_gfx_fill_round_rect_a(fb, 110, 266, 260, 34, 17, mp_rgb565(0x261410u), 220u);
        mp_gfx_stroke_round_rect(fb, 110, 266, 260, 34, 17, 1, mp_rgb565(0x8C5232u), 165u);
        mp_ui_label(fb, (mp_box_t){118, 266, 244, 34}, MP_FONT_SM, MP_ALIGN_CENTER, info, MP_C_ORANGE);
    }

    char net_line[72] = {0};
    if (st->http_st.ap_active && st->http_st.ap_ssid[0]) {
        snprintf(net_line, sizeof(net_line), "%s  %s", st->http_st.ap_ssid, st->http_st.ap_pass);
    } else if (st->http_st.wifi_url[0]) {
        snprintf(net_line, sizeof(net_line), "%s", st->http_st.wifi_url);
    } else {
        snprintf(net_line, sizeof(net_line), "%s",
                 st->web_hotspot ? "http://192.168.4.1/" : (en ? "Tap top-right for Hotspot" : "可点右上角切换热点"));
    }
    draw_uc_velvet_card(fb, 36, 308, 408, 36, 18, bronze, 130u, false);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 48, 316, 384, MP_ALIGN_CENTER, net_line,
                            mp_rgb565(0xD0D4DCu));

    draw_uc_cta(fb, UC_BOX_WEB_START,
                st->g.count >= UC_MIN_PLAYERS ? (en ? "Deal Cards" : "开始发牌")
                                              : (en ? "Need 3+ Players" : "等待扫码加入（至少 3 人）"),
                true, st->g.count < UC_MIN_PLAYERS, st->pressed_id == UC_HIT_WEB_START);
}

static void render_setup(const uc_state_t *st, mp_canvas_t *fb, bool en)
{
    if (st->mode == UC_MODE_PASS) {
        render_pass_setup(st, fb, en);
        return;
    }
    if (st->mode == UC_MODE_ESPNOW) {
        char chb[16];
        snprintf(chb, sizeof(chb), "CH %u%s", (unsigned)st->en_st.channel, st->en_st.sta_bound ? "*" : "");
        const char *title = st->en_is_host ? (en ? "Host Room" : "我的房间")
                          : (st->en_joined ? (en ? "Joined Room" : "已入座房间")
                                           : (en ? "ESP-NOW" : "ESP-NOW 联机"));
        draw_uc_header(fb, title, MP_C_TEXT, chb, MP_C_TEXT_TER, true,
                       st->pressed_id == UC_HIT_HDR_RIGHT);
        if (st->en_is_host || st->en_joined) render_espnow_seats(st, fb, en);
        else render_espnow_scan(st, fb, en);
        return;
    }
    render_web_setup(st, fb, en);
}

static void render_reveal(const uc_state_t *st, mp_canvas_t *fb, bool en,
                          bool is_host, const uc_word_pair_t *wp)
{
    char prog[16] = {0};
    if (st->mode == UC_MODE_PASS && st->g.count > 0u) {
        snprintf(prog, sizeof(prog), "%u/%u", (unsigned)(st->cursor_idx + 1u), (unsigned)st->g.count);
    }
    draw_uc_header(fb, en ? "Secret Card" : "独立查词", MP_C_TEXT,
                   prog[0] ? prog : NULL, MP_C_TEXT_TER, prog[0] != '\0', false);

    if (st->mode == UC_MODE_WEB) {
        mp_gfx_fill_vgrad_round_rect(fb, UC_BOX_DOSSIER.x, UC_BOX_DOSSIER.y,
                                     UC_BOX_DOSSIER.w, UC_BOX_DOSSIER.h, 26,
                                     0x14221Au, 0x0C1210u);
        stroke_top_rim(fb, UC_BOX_DOSSIER.x + 1, UC_BOX_DOSSIER.y + 1,
                       UC_BOX_DOSSIER.w - 2, UC_BOX_DOSSIER.h - 2, 25, 22,
                       mp_rgb565(0xB8F0C4u), 80u);
        mp_gfx_stroke_round_rect(fb, UC_BOX_DOSSIER.x, UC_BOX_DOSSIER.y,
                                 UC_BOX_DOSSIER.w, UC_BOX_DOSSIER.h, 26, 1, MP_C_OK, 185u);
        mp_gfx_fill_circle(fb, 240.0f, 184.0f, 32.0f, MP_C_OK_LOW, 255u);
        mp_gfx_stroke_circle(fb, 240.0f, 184.0f, 32.0f, 2.0f, MP_C_OK, 230u);
        mp_gfx_line(fb, 227.0f, 185.0f, 236.0f, 194.0f, 3.2f, MP_C_OK, 255u);
        mp_gfx_line(fb, 236.0f, 194.0f, 254.0f, 174.0f, 3.2f, MP_C_OK, 255u);
        mp_font_draw_wrapped(fb, MP_FONT_BODY, 68, 240, 344, 2,
                             en ? "Encrypted words sent to all phones!" : "暗词已加密发到每位玩家手机",
                             MP_C_WHITE, 255u);
        draw_uc_cta(fb, UC_BOX_REVEAL_NEXT, en ? "Start Speaking" : "进入发言阶段",
                    true, false, st->pressed_id == UC_HIT_REVEAL_NEXT);
        return;
    }

    /* Clean top player progress dots */
    float pulse = 0.5f + 0.5f * mp_sinf(st->anim_t * 4.2f);
    if (st->g.count > 0u) {
        int step = (st->g.count >= 7u) ? 28 : 32;
        int start_x = 240 - ((int)st->g.count - 1) * step / 2;
        uint8_t cur = (st->mode == UC_MODE_PASS) ? st->cursor_idx
                    : (st->en_my_idx >= 0 ? (uint8_t)st->en_my_idx : 0u);
        for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
            float dx = (float)(start_x + (int)i * step);
            float dy = 66.0f;
            bool checked = (st->mode == UC_MODE_PASS) ? (i < cur) : (i == cur && st->reveal_seen);
            if (checked) {
                mp_gfx_fill_circle(fb, dx, dy, 5.5f, MP_C_OK, 245u);
            } else if (i == cur) {
                mp_gfx_fill_circle(fb, dx, dy, 10.5f + pulse * 2.5f, MP_C_ORANGE, (uint8_t)(48.0f + pulse * 48.0f));
                mp_gfx_fill_circle(fb, dx, dy, 6.0f, MP_C_ORANGE, 255u);
                mp_gfx_fill_circle(fb, dx, dy, 2.0f, MP_C_WHITE, 255u);
            } else {
                mp_gfx_stroke_circle(fb, dx, dy, 4.5f, 1.4f, UC_COL_HAIRLINE, 210u);
            }
        }
    }

    /* Smooth card settle on entry */
    float deal_f = (st->deal_anim_ms > 0u) ? ((float)st->deal_anim_ms / 260.0f) : 0.0f;
    if (deal_f > 1.0f) deal_f = 1.0f;

    const char *who = (st->mode == UC_MODE_PASS && st->cursor_idx < st->g.count)
                          ? st->g.p[st->cursor_idx].nick
                          : st->my_nick;
    mp_box_t d = UC_BOX_DOSSIER;
    d.y = (int16_t)(d.y + (int)(deal_f * deal_f * 20.0f));

    if (!st->reveal_open) {
        char turn_hdr[44];
        snprintf(turn_hdr, sizeof(turn_hdr), en ? "%s · SECRET" : "%s · 机密身份", who);
        mp_ui_label(fb, (mp_box_t){44, 79, 392, 22}, MP_FONT_SM, MP_ALIGN_CENTER,
                    turn_hdr, st->holding_reveal ? mp_rgb565(0xE8C882u) : mp_rgb565(0xC8C4BCu));

        int cy_card = 198 + (int)(deal_f * deal_f * 10.0f) +
                      mp_ifloorf(mp_sinf(st->anim_t * 2.0f) * 2.5f);
        int card_x = 240 - UC_ASSET_CARD_W / 2;
        int card_y = cy_card - UC_ASSET_CARD_H / 2;

        uint32_t elapsed = st->holding_reveal ? (uint32_t)(st->now_ms - st->hold_start_ms) : 0u;
        float frac = st->holding_reveal ? mp_clampf((float)elapsed / 450.0f, 0.0f, 1.0f) : 0.0f;

        mp_gfx_fill_round_rect_a(fb, card_x - 3, card_y + 4,
                                 UC_ASSET_CARD_W + 6, UC_ASSET_CARD_H + 4,
                                 16, MP_C_BG, 145u);
        if (st->holding_reveal) {
            uint16_t crimson = mp_rgb565(0xD82418u);
            uint16_t gold_rim = mp_rgb565(0xE8C882u);
            mp_gfx_fill_round_rect_a(fb, card_x - 8, card_y - 8,
                                     UC_ASSET_CARD_W + 16, UC_ASSET_CARD_H + 16,
                                     20, crimson, (uint8_t)(40.0f + frac * 62.0f));
            mp_gfx_fill_round_rect_a(fb, card_x - 4, card_y - 4,
                                     UC_ASSET_CARD_W + 8, UC_ASSET_CARD_H + 8,
                                     17, MP_C_ORANGE, (uint8_t)(28.0f + frac * 55.0f));
            mp_gfx_stroke_round_rect(fb, card_x - 2, card_y - 2,
                                     UC_ASSET_CARD_W + 4, UC_ASSET_CARD_H + 4,
                                     15, 2, gold_rim, (uint8_t)(130.0f + frac * 120.0f));
        }

        if (st->assets.card_rgb565 && st->assets.card_alpha) {
            blit_rgba_sprite(fb, card_x, card_y,
                             st->assets.card_rgb565, st->assets.card_alpha,
                             UC_ASSET_CARD_W, UC_ASSET_CARD_H, 255u);
        } else {
            mp_gfx_fill_vgrad_round_rect(fb, card_x, card_y, UC_ASSET_CARD_W, UC_ASSET_CARD_H,
                                         14, UC_C_OBSIDIAN_TOP, UC_C_OBSIDIAN_BOT);
            mp_gfx_stroke_round_rect(fb, card_x, card_y, UC_ASSET_CARD_W, UC_ASSET_CARD_H,
                                     14, 1, mp_rgb565(0xE8C882u), 190u);
        }

        draw_micro_text(fb, card_x + 6, card_y + 130, UC_ASSET_CARD_W - 12, MP_ALIGN_CENTER,
                        en ? "SECRET" : "机密身份", 0.72f, mp_rgb565(0xEED08Au), 255u);

        /* Animated vertical crimson biometric laser scan line sweeping over the card */
        float scan_phase = st->holding_reveal ? ((float)elapsed * 0.012f) : (st->anim_t * 1.8f);
        float scan_u = 0.5f + 0.5f * mp_sinf(scan_phase);
        float scan_x = (float)(card_x + 12) + scan_u * (float)(UC_ASSET_CARD_W - 24);
        float scan_y0 = (float)(card_y + 12);
        float scan_y1 = (float)(card_y + UC_ASSET_CARD_H - 12);
        mp_gfx_line(fb, scan_x, scan_y0, scan_x, scan_y1,
                    st->holding_reveal ? 8.0f : 5.0f,
                    mp_rgb565(0xE02018u), st->holding_reveal ? 95u : 45u);
        mp_gfx_line(fb, scan_x, scan_y0, scan_x, scan_y1,
                    st->holding_reveal ? 2.2f : 1.5f,
                    st->holding_reveal ? mp_rgb565(0xFF9070u) : mp_rgb565(0xFF3B20u),
                    st->holding_reveal ? 235u : 140u);

        /* Hold-progress bar + instruction directly below the hero card */
        int bar_y = card_y + UC_ASSET_CARD_H + 8;
        mp_gfx_fill_round_rect_a(fb, card_x, bar_y, UC_ASSET_CARD_W, 6, 3,
                                 mp_rgb565(0x2A1818u), 190u);
        if (st->holding_reveal && frac > 0.01f) {
            int fill_w = mp_clampi((int)(frac * (float)UC_ASSET_CARD_W + 0.5f), 6, UC_ASSET_CARD_W);
            mp_gfx_fill_vgrad_round_rect(fb, card_x, bar_y, fill_w, 6, 3,
                                         0xFF6B2Bu, 0xD82418u);
            mp_gfx_fill_circle(fb, (float)(card_x + fill_w), (float)(bar_y + 3),
                               4.0f, mp_rgb565(0xFFE0A0u), 210u);
        }

        mp_ui_label(fb, (mp_box_t){44, (int16_t)(bar_y + 12), 392, 30}, MP_FONT_BODY, MP_ALIGN_CENTER,
                    st->holding_reveal
                        ? (en ? "Scanning..." : "正在验证...")
                        : (en ? "Hold to Reveal" : "长按查看身份词"),
                    st->holding_reveal ? MP_C_ORANGE : mp_rgb565(0xDDD7CEu));
    } else {
        bool is_blank = false;
        const char *wtxt = NULL;
        if (st->mode == UC_MODE_PASS && st->cursor_idx < st->g.count) {
            uint8_t r = st->g.p[st->cursor_idx].role;
            is_blank = (r == UC_ROLE_BLANK);
            wtxt = (r == UC_ROLE_CIV) ? (en ? wp->civ_en : wp->civ_zh)
                 : (r == UC_ROLE_SPY ? (en ? wp->spy_en : wp->spy_zh)
                                     : (en ? "Mr. White · Improvise" : "你是白板 · 随机应变"));
        } else {
            is_blank = (st->en_my_role == UC_ROLE_BLANK || !st->en_my_word[0]);
            wtxt = is_blank ? (en ? "Mr. White · Improvise" : "你是白板 · 随机应变") : st->en_my_word;
        }
        uint16_t edge_c = is_blank ? UC_COL_GOLD : MP_C_ORANGE;
        mp_gfx_fill_round_rect_a(fb, d.x - 3, d.y + 3, d.w + 6, d.h + 4, 28, edge_c, 32u);
        mp_gfx_fill_vgrad_round_rect(fb, d.x, d.y, d.w, d.h, 26,
                                     is_blank ? 0x2B200Bu : 0x2A1412u, 0x110D10u);
        stroke_top_rim(fb, d.x + 1, d.y + 1, d.w - 2, d.h - 2, 25, 20,
                       mp_rgb565(0xFFE0A8u), 85u);
        mp_gfx_stroke_round_rect(fb, d.x, d.y, d.w, d.h, 26, 2, edge_c, 225u);

        float flash_f = (st->reveal_flash_ms > 0u) ? ((float)st->reveal_flash_ms / 240.0f) : 0.0f;
        if (flash_f > 1.0f) flash_f = 1.0f;
        if (flash_f > 0.02f) {
            mp_gfx_stroke_round_rect(fb, d.x - 1, d.y - 1, d.w + 2, d.h + 2, 27, 2,
                                     mp_rgb565(0xFFE0A8u), (uint8_t)(flash_f * 165.0f));
        }

        mp_gfx_fill_round_rect(fb, d.x + 22, d.y + 24, 7, 7, 1, edge_c);
        mp_ui_label(fb, (mp_box_t){(int16_t)(d.x + 36), (int16_t)(d.y + 16), 130, 24},
                    MP_FONT_SM, MP_ALIGN_LEFT, who, mp_rgb565(0xF6EFE6u));
        mp_ui_label(fb, (mp_box_t){(int16_t)(d.x + d.w - 196), (int16_t)(d.y + 16), 172, 24},
                    MP_FONT_SM, MP_ALIGN_RIGHT, en ? "Release to Seal" : "松手立即封存", edge_c);

        mp_box_t band = {(int16_t)(d.x + 24), (int16_t)(d.y + 62), (int16_t)(d.w - 48), 124};
        mp_gfx_fill_round_rect_a(fb, band.x, band.y, band.w, band.h, 20, mp_rgb565(0x0B090Du), 240u);
        mp_gfx_stroke_round_rect(fb, band.x, band.y, band.w, band.h, 20, 1,
                                 is_blank ? UC_COL_GOLD : mp_rgb565(0x8C6B46u), 195u);
        mp_font_id_t wf = (mp_font_measure(MP_FONT_LG, wtxt) <= band.w - 24)
                              ? MP_FONT_LG
                              : mp_ui_label_font(wtxt, band.w - 24);
        mp_ui_label(fb, (mp_box_t){(int16_t)(band.x + 12), band.y, (int16_t)(band.w - 24), band.h},
                    wf, MP_ALIGN_CENTER, wtxt, is_blank ? UC_COL_GOLD : MP_C_WHITE);

        mp_font_draw_aligned(fb, MP_FONT_SM, d.x + 20, d.y + 208, d.w - 40, MP_ALIGN_CENTER,
                             en ? "Memorize your secret word" : "记住你的词语，防窥屏",
                             mp_rgb565(0xB8B4ACu), 255u);
    }

    if (st->mode == UC_MODE_PASS) {
        bool last = (st->cursor_idx + 1u >= st->g.count);
        draw_uc_cta(fb, UC_BOX_REVEAL_NEXT,
                    last ? (en ? "Start Speaking" : "开始发言")
                         : (en ? "Got It · Next" : "记住了 · 下一位"),
                    st->reveal_seen, false,
                    st->pressed_id == UC_HIT_REVEAL_NEXT);
    } else if (is_host) {
        draw_uc_cta(fb, UC_BOX_REVEAL_NEXT, en ? "Start Speaking" : "开始发言",
                    true, false, st->pressed_id == UC_HIT_REVEAL_NEXT);
    }
}

static void render_speak(const uc_state_t *st, mp_canvas_t *fb, bool en, bool is_host)
{
    uint16_t alive_cnt = (uint16_t)__builtin_popcount((unsigned)uc_game_alive_mask(&st->g));
    char hdr[32], alive_tag[20];
    snprintf(hdr, sizeof(hdr), en ? "Round %u" : "第 %u 轮", (unsigned)st->g.round);
    snprintf(alive_tag, sizeof(alive_tag), en ? "%u Alive" : "存活 %u 人", (unsigned)alive_cnt);
    draw_uc_header(fb, hdr, MP_C_TEXT, alive_tag, MP_C_TEXT_TER, true, false);

    /* Focus-grade 240px precision countdown watch dial (smoked well + bronze bezel) */
    const float cx = 240.0f, cy = 196.0f, r_dial = 108.0f;
    const float r_tick_out = 119.0f;

    uint8_t total_s = st->prefs.speak_sec ? st->prefs.speak_sec : 45u;
    float frac = mp_clampf((float)st->g.speak_left_s / (float)total_s, 0.0f, 1.0f);
    float sweep = frac * 360.0f;
    bool warn = (st->g.speak_left_s <= 10u);
    uint16_t accent = warn ? MP_C_ERR : MP_C_ORANGE;
    float pulse = 0.5f + 0.5f * mp_sinf(st->pulse_phase);

    mp_gfx_fill_circle(fb, cx, cy, 123.0f, mp_rgb565(0x0B090Du), 185u);
    mp_gfx_stroke_circle(fb, cx, cy, 123.0f, 1.2f, mp_rgb565(0x6E5B42u), 165u);

    /* 60 machined radial ticks around perimeter */
    int lit_ticks = (int)(sweep / 6.0f + 0.5f);
    for (int i = 0; i < 60; ++i) {
        float ang = ((float)i * 6.0f - 90.0f) * UC_DEG2RAD_F;
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool major = (i % 5 == 0);
        bool lit = (i > 0 && i <= lit_ticks) || (i == 0 && lit_ticks > 0);
        float r0 = major ? 113.0f : 115.5f;
        float tw = (i == 0) ? 2.4f : (major ? 1.8f : 1.1f);
        uint16_t tcol = (i == 0) ? accent
                      : (lit ? (major ? MP_C_TEXT : mp_lerp_rgb(0x464B58u, warn ? MP_RGB_ERR : MP_RGB_ORANGE, 120u))
                             : (major ? UC_COL_TICK_MAJ : UC_COL_TICK_MIN));
        uint8_t ta = (i == 0) ? 255u : (major ? 235u : 195u);
        mp_gfx_line(fb, cx + ca * r0, cy + sa * r0,
                    cx + ca * r_tick_out, cy + sa * r_tick_out, tw, tcol, ta);
    }

    mp_gfx_stroke_circle(fb, cx, cy, r_dial, 4.8f, UC_COL_TRACK, 255u);
    if (sweep > 0.8f) {
        uint8_t halo_a = (uint8_t)(28.0f + pulse * (warn ? 40.0f : 24.0f));
        mp_gfx_arc(fb, cx, cy, r_dial, 11.0f, 0.0f, sweep, accent, halo_a);
        mp_gfx_arc(fb, cx, cy, r_dial, 4.8f, 0.0f, sweep, accent, 255u);
        float tip_rad = (sweep - 90.0f) * UC_DEG2RAD_F;
        float kx = cx + mp_cosf(tip_rad) * r_dial;
        float ky = cy + mp_sinf(tip_rad) * r_dial;
        mp_gfx_fill_circle(fb, kx, ky, 10.5f + pulse * 2.0f, accent, (uint8_t)(42.0f + pulse * 28.0f));
        mp_gfx_fill_circle(fb, kx, ky, 7.2f, accent, 255u);
        mp_gfx_fill_circle(fb, kx, ky, 3.2f, MP_C_WHITE, 255u);
    }

    /* Active speaker pill inside upper dial */
    const char *spk = (st->g.speaker < st->g.count) ? st->g.p[st->g.speaker].nick : "";
    char spk_pill[48];
    snprintf(spk_pill, sizeof(spk_pill), en ? "%s Speaking" : "%s 发言中", spk);
    int spw = mp_clampi(mp_font_measure(MP_FONT_SM, spk_pill) + 28, 100, 144);
    int spx = (int)cx - spw / 2;
    mp_gfx_fill_round_rect_a(fb, spx, 122, spw, 26, 13,
                             warn ? mp_rgb565(0x2E1112u) : mp_rgb565(0x281510u), 215u);
    mp_gfx_stroke_round_rect(fb, spx, 122, spw, 26, 13, 1,
                             warn ? MP_C_ERR : mp_rgb565(0x8E5632u), 175u);
    mp_gfx_fill_circle(fb, (float)(spx + 13), 135.0f, 3.0f, accent, (uint8_t)(160.0f + pulse * 95.0f));
    mp_ui_label(fb, (mp_box_t){(int16_t)(spx + 20), 122, (int16_t)(spw - 26), 26},
                MP_FONT_SM, MP_ALIGN_CENTER, spk_pill, accent);

    /* Giant centered DISP_80 seconds */
    char sec[8];
    snprintf(sec, sizeof(sec), "%u", (unsigned)st->g.speak_left_s);
    mp_font_draw_aligned(fb, MP_FONT_DISP_80, 140, (int)cy - 44, 200, MP_ALIGN_CENTER,
                         sec, warn ? MP_C_ERR : MP_C_TEXT, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 160, (int)cy + 42, 160, MP_ALIGN_CENTER,
                         en ? "SEC" : "秒", mp_rgb565(0xA6ACB8u), 255u);

    /* Clean alive-seat dot indicator strip below dial (y=338) */
    if (st->g.count > 0u) {
        int step = (st->g.count >= 7u) ? 28 : 32;
        int start_x = 240 - ((int)st->g.count - 1) * step / 2;
        for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
            float dx = (float)(start_x + (int)i * step);
            float dy = 338.0f;
            bool alive = st->g.p[i].alive;
            bool cur = alive && (i == st->g.speaker);
            if (cur) {
                mp_gfx_fill_circle(fb, dx, dy, 10.5f + pulse * 2.0f, MP_C_ORANGE, (uint8_t)(45.0f + pulse * 45.0f));
                mp_gfx_fill_circle(fb, dx, dy, 6.2f, MP_C_ORANGE, 255u);
                mp_gfx_fill_circle(fb, dx, dy, 2.1f, MP_C_WHITE, 255u);
            } else if (alive) {
                mp_gfx_fill_circle(fb, dx, dy, 4.4f, mp_rgb565(0xA6ACB8u), 215u);
            } else {
                mp_gfx_stroke_circle(fb, dx, dy, 4.0f, 1.0f, MP_C_GRAY5, 70u);
            }
        }
    }

    if (st->mode == UC_MODE_ESPNOW && st->reveal_open) {
        const char *myw = st->en_my_word[0] ? st->en_my_word : (en ? "(Blank)" : "（白板）");
        draw_uc_velvet_card(fb, 110, 172, 260, 48, 24, MP_C_OK, 235u, false);
        mp_ui_label(fb, (mp_box_t){120, 172, 240, 48}, MP_FONT_BODY, MP_ALIGN_CENTER, myw, MP_C_OK);
    }

    if (is_host) {
        draw_uc_cta(fb, UC_BOX_SPEAK_NEXT, en ? "Next" : "下一位",
                    false, false, st->pressed_id == UC_HIT_SPEAK_NEXT);
        draw_uc_cta(fb, UC_BOX_SPEAK_VOTE, en ? "Start Vote" : "发起投票",
                    true, false, st->pressed_id == UC_HIT_SPEAK_VOTE);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 392, 416, MP_ALIGN_CENTER,
                             en ? "Hold center ring to peek word" : "长按中央圆环可复看暗词",
                             mp_rgb565(0xC8C4BCu), 255u);
    }
}

static void render_vote(const uc_state_t *st, mp_canvas_t *fb, bool en, bool is_host)
{
    bool tie = (st->g.phase == UC_PH_TIEBREAK);
    draw_uc_header(fb, tie ? (en ? "Tiebreak" : "平票重投")
                           : (en ? "Vote" : "投票指认"),
                   tie ? MP_C_ORANGE : MP_C_TEXT, NULL, 0u, false, false);

    uint16_t bronze = mp_rgb565(0x6E5B42u);
    char sub[64];
    if (st->mode == UC_MODE_PASS && st->cursor_idx < st->g.count) {
        snprintf(sub, sizeof(sub), en ? "%s: Secret Vote" : "请 %s 秘密指认",
                 st->g.p[st->cursor_idx].nick);
    } else {
        int voted = __builtin_popcount((unsigned)uc_game_voted_mask(&st->g));
        int alive = __builtin_popcount((unsigned)uc_game_alive_mask(&st->g));
        snprintf(sub, sizeof(sub), en ? "Voted %d/%d · Tap Suspect" : "已投 %d/%d · 点选嫌疑人",
                 voted, alive);
    }
    draw_uc_velvet_card(fb, 48, 52, 384, 32, 16, bronze, 155u, false);
    mp_ui_label(fb, (mp_box_t){56, 52, 368, 32}, MP_FONT_SM, MP_ALIGN_CENTER, sub, MP_C_ORANGE);

    for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
        mp_box_t sb = UC_BOX_SEAT(i);
        bool alive = st->g.p[i].alive;
        bool tie_ok = !tie || ((st->g.tie_mask & (1u << i)) != 0u);
        bool self = (st->mode == UC_MODE_PASS && i == st->cursor_idx) ||
                    (st->mode == UC_MODE_ESPNOW && (int)i == st->en_my_idx);
        bool eligible = alive && tie_ok && !self;
        bool pressed = eligible && (st->pressed_id == (int8_t)(UC_HIT_SEAT_0 + i));

        char nbuf[4];
        snprintf(nbuf, sizeof(nbuf), "%u", (unsigned)(i + 1u));
        const char *tag = !alive ? (en ? "OUT" : "出局")
                        : (!tie_ok ? (en ? "SAFE" : "安全")
                        : (self ? (en ? "YOU" : "自己")
                        : (st->mode != UC_MODE_PASS && st->g.p[i].vote_target >= 0
                               ? (en ? "OK" : "已投") : NULL)));
        int name_w = (tag || pressed) ? 94 : 144;

        if (!alive || !tie_ok) {
            mp_gfx_fill_round_rect_a(fb, sb.x, sb.y, sb.w, sb.h, 18, mp_rgb565(0x131116u), 120u);
            mp_gfx_stroke_round_rect(fb, sb.x, sb.y, sb.w, sb.h, 18, 1, mp_rgb565(0x3D3944u), 80u);
            mp_gfx_fill_round_rect_a(fb, sb.x + 12, sb.y + 13, 30, 30, 10,
                                     mp_rgb565(0x1D1B22u), 190u);
            mp_ui_label(fb, (mp_box_t){(int16_t)(sb.x + 12), (int16_t)(sb.y + 13), 30, 30},
                        MP_FONT_SM, MP_ALIGN_CENTER, nbuf, mp_rgb565(0x6A6872u));
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, sb.x + 50, sb.y + 14, name_w, MP_ALIGN_LEFT,
                                    st->g.p[i].nick, mp_rgb565(0x6A6872u));
            if (!alive) {
                mp_gfx_line(fb, (float)(sb.x + 50), (float)(sb.y + 28),
                            (float)(sb.x + 140), (float)(sb.y + 28), 1.4f,
                            mp_rgb565(0x6A6872u), 145u);
            }
        } else {
            uint16_t card_bd = pressed ? MP_C_ORANGE : (self ? mp_rgb565(0x8C7454u) : bronze);
            uint8_t card_ba = pressed ? 240u : (self ? 175u : 135u);
            draw_uc_velvet_card(fb, sb.x, sb.y, sb.w, sb.h, 18, card_bd, card_ba, pressed);

            if (pressed) {
                mp_gfx_fill_round_rect_a(fb, sb.x + 9, sb.y + 10, 36, 36, 12, MP_C_ORANGE, 75u);
                mp_gfx_fill_round_rect(fb, sb.x + 12, sb.y + 13, 30, 30, 10, MP_C_ORANGE);
            } else {
                mp_gfx_fill_round_rect_a(fb, sb.x + 12, sb.y + 13, 30, 30, 10,
                                         self ? mp_rgb565(0x2E2832u) : mp_rgb565(0x262026u), 235u);
                mp_gfx_stroke_round_rect(fb, sb.x + 12, sb.y + 13, 30, 30, 10, 1,
                                         self ? mp_rgb565(0x8C7454u) : mp_rgb565(0x7A6448u), 175u);
            }
            mp_ui_label(fb, (mp_box_t){(int16_t)(sb.x + 12), (int16_t)(sb.y + 13), 30, 30},
                        MP_FONT_SM, MP_ALIGN_CENTER, nbuf,
                        pressed ? MP_C_WHITE : mp_rgb565(0xF6EFE6u));
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, sb.x + 50, sb.y + 14, name_w, MP_ALIGN_LEFT,
                                    st->g.p[i].nick, MP_C_WHITE);
        }

        if (pressed) {
            draw_target_reticle(fb, sb.x + sb.w - 22, sb.y + 28, st->anim_t, MP_C_ORANGE);
        } else if (tag) {
            uint16_t tcol = (!alive || !tie_ok) ? MP_C_DANGER_TEXT
                          : (self ? mp_rgb565(0xC8B496u) : MP_C_OK);
            mp_ui_label(fb, (mp_box_t){(int16_t)(sb.x + sb.w - 60), (int16_t)(sb.y + 14), 50, 28},
                        MP_FONT_SM, MP_ALIGN_RIGHT, tag, tcol);
        }
    }

    if (is_host && st->mode != UC_MODE_PASS) {
        draw_uc_cta(fb, UC_BOX_VOTE_TALLY, en ? "Tally Now" : "立即计票",
                    true, false, st->pressed_id == UC_HIT_VOTE_TALLY);
    } else if (st->mode == UC_MODE_PASS && st->g.count > 0u) {
        int step = 22;
        int start_x = 240 - ((int)st->g.count - 1) * step / 2;
        float pulse = 0.5f + 0.5f * mp_sinf(st->anim_t * 4.5f);
        for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
            float dx = (float)(start_x + (int)i * step);
            if (!st->g.p[i].alive) {
                mp_gfx_stroke_circle(fb, dx, 392.0f, 3.6f, 1.0f, MP_C_GRAY5, 70u);
            } else if (st->g.p[i].vote_target >= 0) {
                mp_gfx_fill_circle(fb, dx, 392.0f, 4.8f, MP_C_OK, 255u);
            } else if (i == st->cursor_idx) {
                mp_gfx_fill_circle(fb, dx, 392.0f, 8.0f + pulse * 2.0f, MP_C_ORANGE, 70u);
                mp_gfx_fill_circle(fb, dx, 392.0f, 5.2f, MP_C_ORANGE, 255u);
            } else {
                mp_gfx_stroke_circle(fb, dx, 392.0f, 4.0f, 1.4f, mp_rgb565(0x7A6448u), 195u);
            }
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 410, 416, MP_ALIGN_CENTER,
                             en ? "Pass device after voting" : "选定后请将设备传给下一位",
                             mp_rgb565(0xC8C4BCu), 255u);
    }
}

static void draw_confetti_sparkles(const uc_state_t *st, mp_canvas_t *fb)
{
    static const uint16_t cols[4] = {
        UC_COL_GOLD, MP_C_ORANGE, MP_C_OK, UC_COL_CONF_CREAM
    };
    for (int i = 0; i < 18; ++i) {
        float speed = 0.13f + (float)((i * 7) % 11) * 0.014f;
        float life = fract_f(st->anim_t * speed + (float)i * 0.137f);
        float base_x = 44.0f + (float)((i * 73) % 392);
        float x = base_x + mp_sinf(st->anim_t * 1.9f + (float)i * 0.9f) * 12.0f;
        float y = 360.0f - life * 308.0f;
        float alpha_env = mp_sinf(life * UC_PI_F);
        uint8_t a = (uint8_t)(mp_clampf(alpha_env, 0.0f, 1.0f) * 165.0f);
        if (a <= 6u) continue;
        mp_gfx_fill_circle(fb, x, y, (i & 1) ? 2.6f : 1.9f, cols[i & 3], a);
    }
}

static void render_result(const uc_state_t *st, mp_canvas_t *fb, bool en,
                          bool is_host, const uc_word_pair_t *wp)
{
    draw_confetti_sparkles(st, fb);

    char gcnt[16];
    snprintf(gcnt, sizeof(gcnt), en ? "#%u" : "第 %u 局", (unsigned)st->prefs.games);
    draw_uc_header(fb, en ? "Unmasked" : "真相揭晓", MP_C_TEXT, gcnt, MP_C_TEXT_TER, true, false);

    bool spy_win = (st->g.winner == UC_WIN_SPY);
    uint16_t win_col = MP_C_OK;
    uint32_t top_rgb = 0x152E1Eu, bot_rgb = 0x0C1710u;
    const char *win = en ? "Civilians Win" : "平民胜利";
    if (spy_win) {
        win_col = MP_C_ORANGE;
        top_rgb = 0x33160Au;
        bot_rgb = 0x180B07u;
        win = en ? "Spies Win" : "卧底胜利";
    } else if (st->g.winner == UC_WIN_BLANK) {
        win_col = MP_C_WARN;
        top_rgb = 0x30210Au;
        bot_rgb = 0x171106u;
        win = en ? "Mr. White Wins" : "白板逆袭";
    }

    mp_gfx_fill_vgrad_round_rect(fb, 32, 52, 416, 52, 20, top_rgb, bot_rgb);
    stroke_top_rim(fb, 33, 53, 414, 50, 19, 18, mp_rgb565(0xFFE0A8u), 95u);
    mp_gfx_stroke_round_rect(fb, 32, 52, 416, 52, 20, 1, win_col, 210u);
    int tw = mp_font_measure(MP_FONT_LG, win);
    int sx = 240 - (34 + tw) / 2;
    draw_victory_crest(fb, sx + 12, 78, spy_win, win_col);
    mp_ui_label(fb, (mp_box_t){(int16_t)(sx + 34), 52, (int16_t)(tw + 8), 52},
                MP_FONT_LG, MP_ALIGN_LEFT, win, win_col);

    /* Two clean side-by-side revealed word cards */
    const char *cw = (st->mode == UC_MODE_ESPNOW && !st->en_is_host && st->en_civ_word[0])
                         ? st->en_civ_word : (en ? wp->civ_en : wp->civ_zh);
    const char *sw = (st->mode == UC_MODE_ESPNOW && !st->en_is_host && st->en_spy_word[0])
                         ? st->en_spy_word : (en ? wp->spy_en : wp->spy_zh);

    mp_gfx_fill_vgrad_round_rect(fb, 24, 110, 208, 66, 18, 0x15241Cu, 0x0B0F0Du);
    mp_gfx_fill_round_rect_a(fb, 32, 137, 192, 33, 12, mp_rgb565(0x090A0Cu), 150u);
    mp_gfx_fill_round_rect(fb, 104, 110, 48, 2, 1, MP_C_OK);
    mp_gfx_stroke_round_rect(fb, 24, 110, 208, 66, 18, 1, MP_C_OK, 170u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 34, 116, 188, MP_ALIGN_CENTER,
                         en ? "CIVILIAN" : "平民词", MP_C_OK, 255u);
    mp_ui_label(fb, (mp_box_t){32, 138, 192, 32}, mp_ui_label_font(cw, 192),
                MP_ALIGN_CENTER, cw, MP_C_WHITE);

    mp_gfx_fill_vgrad_round_rect(fb, 248, 110, 208, 66, 18, 0x291512u, 0x110B0Du);
    mp_gfx_fill_round_rect_a(fb, 256, 137, 192, 33, 12, mp_rgb565(0x090A0Cu), 150u);
    mp_gfx_fill_round_rect(fb, 328, 110, 48, 2, 1, MP_C_ORANGE);
    mp_gfx_stroke_round_rect(fb, 248, 110, 208, 66, 18, 1, MP_C_ORANGE, 185u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 258, 116, 188, MP_ALIGN_CENTER,
                         en ? "SPY" : "卧底词", MP_C_ORANGE, 255u);
    mp_ui_label(fb, (mp_box_t){256, 138, 192, 32}, mp_ui_label_font(sw, 192),
                MP_ALIGN_CENTER, sw, MP_C_WHITE);

    /* Concise spy reveal line */
    char spy_line[64];
    size_t pos = (size_t)snprintf(spy_line, sizeof(spy_line), "%s", en ? "Spy: " : "卧底: ");
    bool any_spy = false;
    for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS && pos + 14u < sizeof(spy_line); ++i) {
        if (st->g.p[i].role == UC_ROLE_SPY) {
            pos += (size_t)snprintf(spy_line + pos, sizeof(spy_line) - pos, "%s%s",
                                    any_spy ? ", " : "", st->g.p[i].nick);
            any_spy = true;
        }
    }
    if (!any_spy) snprintf(spy_line, sizeof(spy_line), "%s", en ? "Roles Revealed" : "全员身份揭晓");
    mp_ui_label(fb, (mp_box_t){32, 184, 416, 24}, MP_FONT_SM, MP_ALIGN_CENTER, spy_line, MP_C_ORANGE);

    /* Clean 2-column velvet identity badges */
    int row_h = (st->g.count <= 4u) ? 40 : 32;
    int row_step = (st->g.count <= 4u) ? 48 : 36;
    int base_y = (st->g.count <= 4u) ? 222 : 214;
    uint16_t bronze = mp_rgb565(0x6E5B42u);
    for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
        int col = (int)(i % 2u), row = (int)(i / 2u);
        int x = 24 + col * 224;
        int y = base_y + row * row_step;
        uint8_t r = st->g.p[i].role;
        bool spy = (r == UC_ROLE_SPY);
        bool blank = (r == UC_ROLE_BLANK);
        uint16_t bd = spy ? MP_C_ORANGE : (blank ? UC_COL_GOLD : bronze);
        uint8_t ba = spy ? 220u : (blank ? 210u : 130u);
        uint16_t rcol = spy ? MP_C_ORANGE : (blank ? UC_COL_GOLD : MP_C_OK);

        if (spy) {
            mp_gfx_fill_round_rect_a(fb, x - 1, y - 1, 210, row_h + 2, 13, MP_C_ORANGE, 32u);
        }
        draw_uc_velvet_card(fb, x, y, 208, row_h, 12, bd, ba, false);
        mp_gfx_fill_round_rect(fb, x + 10, y + (row_h - 20) / 2, 20, 20, 6,
                               spy ? MP_C_ORANGE : (blank ? MP_C_WARN : mp_rgb565(0x282228u)));
        char idx_s[4];
        snprintf(idx_s, sizeof(idx_s), "%u", (unsigned)(i + 1u));
        mp_ui_label(fb, (mp_box_t){(int16_t)(x + 10), (int16_t)(y + (row_h - 20) / 2), 20, 20}, MP_FONT_SM,
                    MP_ALIGN_CENTER, idx_s, spy ? MP_C_WHITE : mp_rgb565(0xD6C4AAu));
        mp_font_draw_ellipsized(fb, MP_FONT_SM, x + 36, y + (row_h - 20) / 2, 104, MP_ALIGN_LEFT,
                                st->g.p[i].nick, MP_C_WHITE);
        mp_ui_label(fb, (mp_box_t){(int16_t)(x + 144), y, 54, (int16_t)row_h}, MP_FONT_SM, MP_ALIGN_RIGHT,
                    role_label(r, en), rcol);
    }

    if (is_host) {
        draw_uc_cta(fb, UC_BOX_RES_HOME, en ? "Back" : "返回",
                    false, false, st->pressed_id == UC_HIT_RES_HOME);
        draw_uc_cta(fb, UC_BOX_RES_AGAIN, en ? "Play Again" : "再来一局",
                    true, false, st->pressed_id == UC_HIT_RES_AGAIN);
    } else {
        draw_uc_cta(fb, UC_BOX_RES_SINGLE, en ? "Back" : "返回",
                    true, false, st->pressed_id == UC_HIT_RES_HOME);
    }
}

void uc_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    uc_state_t *st = (uc_state_t *)state;
    if (!st || !fb) return;
    bool en = ctx && ctx->lang_en;
    (void)uc_assets_ensure(&st->assets);
    draw_uc_bg(fb, st);

    if (st->mode == UC_MODE_MENU) {
        render_menu(st, fb, en);
        return;
    }
    if (st->g.phase == UC_PH_SETUP) {
        render_setup(st, fb, en);
        return;
    }

    bool is_host = (st->mode == UC_MODE_PASS || st->mode == UC_MODE_WEB ||
                    (st->mode == UC_MODE_ESPNOW && st->en_is_host));
    const uc_word_pair_t *wp = uc_words_get(st->g.word_idx);

    if (st->g.phase == UC_PH_REVEAL) {
        render_reveal(st, fb, en, is_host, wp);
    } else if (st->g.phase == UC_PH_SPEAK) {
        render_speak(st, fb, en, is_host);
    } else if (st->g.phase == UC_PH_VOTE || st->g.phase == UC_PH_TIEBREAK) {
        render_vote(st, fb, en, is_host);
    } else if (st->g.phase == UC_PH_RESULT) {
        render_result(st, fb, en, is_host, wp);
    }
}
