// SPDX-License-Identifier: Apache-2.0
#include "mp_ui.h"
#include "mp_icons.h"
#include "mp_vibe_icons.h"
#include "mp_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef MP_UI_INSPECT
#include "mp_review.h"
#endif

bool mp_ui_scroll_row(mp_canvas_t *c, int y, int height, int dy, int fade)
{
    if (!c->preserved || c->clip.x0 != 0 || c->clip.x1 != c->width) return false;
    int top = y > c->clip.y0 ? y : c->clip.y0;
    int end = y + height < c->clip.y1 ? y + height : c->clip.y1;
    int src = top - dy;
    if (end <= top || src < c->clip.y0 || end - dy > c->clip.y1 - fade) return false;
    if (dy) {
        memmove(c->pixels + top * c->width, c->pixels + src * c->width,
                (size_t)(end - top) * c->width * sizeof(*c->pixels));
        mp_canvas_mark_dirty(c, 0, top, c->width, end - top);
    }
    return true;
}

void mp_ui_battery(mp_canvas_t *c, int x, int y, bool valid, bool charging, unsigned pct)
{
    mp_vibe_icon_t battery = !valid ? MP_VI_UNKNOWN :
        charging ? (pct >= 95 ? MP_VI_TOPPED : pct <= 20 ? MP_VI_CHARGE_LOW : MP_VI_CHARGING) :
        pct >= 95 ? MP_VI_FULL : pct <= 20 ? MP_VI_LOW : pct <= 60 ? MP_VI_MID : MP_VI_BATTERY;
    if (!mp_vibe_icon(c, battery, x, y) && valid)
        mp_icon_battery(c, x - 16, y - 8, (uint8_t)pct, charging, MP_C_TEXT);
}

void mp_ui_status_bar(mp_canvas_t *c, const mp_status_info_t *st)
{
    if (!c || !st) return;
    if (st->left_label && st->left_label[0]) {
        mp_font_draw(c, MP_TYPE_CAPTION, 38, 15, st->left_label, MP_C_TEXT_TER, 255);
    } else {
        char tbuf[12];
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u", (unsigned)st->hour, (unsigned)st->minute);
        mp_font_draw(c, MP_TYPE_LABEL, 38, 10, tbuf, MP_C_TEXT, 255);
    }

    /* Right icon cluster keeping comfortably inside 60px rounded corner safe margin */
    int rx = 442;
    mp_ui_battery(c, rx - 14, 24, st->battery_valid, st->charging, st->battery_pct);
    rx -= 38;
    mp_vibe_icon(c, st->usb_connected ? MP_VI_USB : MP_VI_USB_OFF, rx - 10, 24);
    rx -= 30;
    mp_vibe_icon_t wifi = !st->wifi_online ? MP_VI_OFFLINE :
        st->wifi_rssi < -75 ? MP_VI_WEAK : st->wifi_rssi < -60 ? MP_VI_FAIR : MP_VI_ONLINE;
    if (!mp_vibe_icon(c, wifi, rx - 10, 24))
        mp_icon_wifi(c, rx - 10, 22, 20, MP_C_TEXT, st->wifi_online);
    rx -= 30;

    if (st->muted) {
        mp_icon_mute(c, rx - 10, 24, 18, MP_C_TEXT_SEC, true);
        rx -= 26;
    }
    if (st->bg_timer_active) {
        mp_gfx_fill_circle(c, (float)(rx - 8), 24.0f, 5.0f, MP_C_ORANGE, 255);
    }
}

/* Keep short titles centered on the display, then shift left for the action. */
void mp_ui_header_title(mp_canvas_t *c, const char *title, int cy, bool has_action)
{
    if (!title || !*title) return;
    int end = has_action ? MP_NAV_ACTION_X - 4 : MP_LCD_W - MP_NAV_BACK_W;
    int room = end - MP_NAV_BACK_W;
    int w = mp_font_measure(MP_TYPE_LABEL, title);
    if (w > room) {
        mp_ui_label(c, (mp_box_t){MP_NAV_BACK_W, cy - 16, room, 32},
                    MP_TYPE_LABEL, MP_ALIGN_CENTER, title, MP_C_TEXT);
        return;
    }
    int x = mp_clampi((MP_LCD_W - w) / 2, MP_NAV_BACK_W, end - w);
    mp_font_draw(c, MP_TYPE_LABEL, x, cy - mp_font_line_height(MP_TYPE_LABEL) / 2,
                 title, MP_C_TEXT, 255);
}

void mp_ui_header(mp_canvas_t *c, const char *title, bool show_back, const char *right_pill)
{
    if (!c) return;
    bool action = right_pill && *right_pill;
    int edge = MP_LCD_W - MP_NAV_RIGHT_INSET;
    if (show_back) {
        mp_icon_chevron_left(c, 44, MP_NAV_BAR_H / 2, 24, MP_C_WHITE);
        mp_ui_header_title(c, title, MP_NAV_BAR_H / 2, action);
    } else {
        mp_gfx_fill_rect(c, 36, 25, 14, 14, MP_C_ORANGE);
        int end = action ? MP_NAV_ACTION_X - 4 : edge;
        mp_ui_label(c, (mp_box_t){58, 0, end - 58, MP_NAV_BAR_H},
                    MP_TYPE_LABEL, MP_ALIGN_LEFT, title, MP_C_TEXT);
    }
    if (action) {
        int tw = mp_font_measure(MP_TYPE_CAPTION, right_pill);
        int pw = mp_clampi(tw + 24, 64, edge - MP_NAV_ACTION_X);
        int px = edge - pw;
        mp_gfx_fill_round_rect(c, px, 14, pw, 36, 18, MP_C_CARD);
        mp_gfx_stroke_round_rect(c, px, 14, pw, 36, 18, 1, MP_C_GRAY5, 220);
        mp_ui_label(c, (mp_box_t){px + 6, 14, pw - 12, 36}, MP_TYPE_CAPTION,
                    MP_ALIGN_CENTER, right_pill, MP_C_TEXT);
    }
}

bool mp_ui_hit_back(int x, int y)
{
    return mp_ui_hit_rect(x, y, 0, 0, MP_NAV_BACK_W, MP_NAV_BAR_H);
}

bool mp_ui_hit_header_right(int x, int y)
{
    return mp_ui_hit_rect(x, y, MP_NAV_ACTION_X, 0, MP_LCD_W - MP_NAV_ACTION_X, MP_NAV_BAR_H);
}

void mp_ui_bottom_tabs(mp_canvas_t *c, const char *const *labels, int count, int active_idx)
{
    if (!c || !labels || count <= 0) return;
    mp_gfx_fill_round_rect(c, MP_TAB_BAR_X, MP_TAB_BAR_Y, MP_TAB_BAR_W, MP_TAB_BAR_H, 33, MP_C_CARD);
    int inner_w = MP_TAB_BAR_W - 12;
    int tab_w = inner_w / count;
    for (int i = 0; i < count; ++i) {
        int tx = MP_TAB_BAR_X + 6 + i * tab_w;
        int ty = MP_TAB_BAR_Y + 6;
        bool active = (i == active_idx);
        if (active) {
            mp_gfx_fill_round_rect(c, tx, ty, tab_w, 54, 27, MP_C_GRAY5);
        }
        mp_ui_label(c, (mp_box_t){tx, ty, tab_w, 54}, MP_TYPE_CAPTION, MP_ALIGN_CENTER,
                    labels[i], active ? MP_C_ORANGE : MP_C_TEXT_TER);
    }
}

int mp_ui_hit_bottom_tabs(int x, int y, int count)
{
    if (count <= 0 || y < MP_TAB_BAR_Y - 8 || y > MP_TAB_BAR_Y + MP_TAB_BAR_H + 8) return -1;
    if (x < MP_TAB_BAR_X || x >= MP_TAB_BAR_X + MP_TAB_BAR_W) return -1;
    int rel = x - (MP_TAB_BAR_X + 6);
    int tab_w = (MP_TAB_BAR_W - 12) / count;
    if (tab_w <= 0) return -1;
    int idx = rel / tab_w;
    if (idx < 0) idx = 0;
    if (idx >= count) idx = count - 1;
    return idx;
}

void mp_ui_toggle(mp_canvas_t *c, int x, int y, bool on)
{
    /* Official Figma 1:1162: 110x48 capsule, 67x41 white rounded-rect thumb */
    mp_gfx_fill_round_rect(c, x, y, 110, 48, 24, on ? MP_C_ORANGE_ACT : MP_C_GRAY5);
    int kx = on ? (x + 39) : (x + 4);
    mp_gfx_fill_round_rect(c, kx, y + 4, 67, 40, 20, MP_C_WHITE);
}

bool mp_ui_hit_rect(int x, int y, int rx, int ry, int rw, int rh)
{
    return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void mp_ui_slider_24(mp_canvas_t *c, int x, int y, const char *label, const char *val_str, int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (label) mp_font_draw(c, MP_TYPE_LABEL, x + 2, y, label, MP_C_WHITE, 255);
    if (val_str) mp_font_draw_aligned(c, MP_TYPE_LABEL, x, y, 454, MP_ALIGN_RIGHT, val_str, MP_C_ORANGE, 255);

    int ty = y + 32;
    mp_gfx_fill_round_rect(c, x, ty, 456, 46, 10, MP_C_CARD);
    int stripes = (pct * 24 + 50) / 100;
    for (int i = 0; i < 24; ++i) {
        int bx = x + 4 + i * 19;
        uint16_t col = (i < stripes) ? MP_C_ORANGE_ACT : MP_C_GRAY5;
        mp_gfx_fill_round_rect(c, bx, ty + 4, 11, 38, 3, col);
    }
}

int mp_ui_slider_24_value_at(int touch_x, int slider_x)
{
    int rel = mp_clampi(touch_x - slider_x, 0, 456);
    int step = (rel * 24 + 228) / 456;
    return (step * 100 + 12) / 24;
}

void mp_ui_vbar(mp_canvas_t *c, int x, int y, int pct, bool is_volume)
{
    /* Sleek 102x194 vertical liquid slider (softened OLED fill + live % + bottom icon) */
    pct = mp_clampi(pct, 0, 100);
    int h = 194;
    mp_gfx_fill_round_rect(c, x, y, 102, h, 36, mp_rgb565_rgb(0x1B, 0x1D, 0x20));
    /* Draw each part of a glyph against the surface directly below it. */
    char ptxt[12];
    snprintf(ptxt, sizeof(ptxt), "%d%%", pct);
    int top = y + h - (h * pct) / 100;
    mp_rect_t saved = c->clip;
    if (top > saved.y0) {
        if (top < saved.y1) c->clip.y1 = (int16_t)top;
        mp_font_draw_aligned(c, MP_TYPE_CAPTION, x, y + 14, 102, MP_ALIGN_CENTER, ptxt, MP_C_TEXT_TER, 255);
        c->clip = saved;
    }
    if (pct && top < saved.y1) {
        if (top > saved.y0) c->clip.y0 = (int16_t)top;
        mp_gfx_fill_round_rect(c, x, y, 102, h, 36, mp_rgb565_rgb(0xD4, 0xD8, 0xDE));
        if (top < y + 14 + mp_font_line_height(MP_TYPE_CAPTION))
            mp_font_draw_aligned(c, MP_TYPE_CAPTION, x, y + 14, 102, MP_ALIGN_CENTER, ptxt,
                                 mp_rgb565_rgb(0x16, 0x18, 0x1A), 255);
        c->clip = saved;
    }

    uint16_t ic_col = (pct >= 20) ? MP_C_ORANGE : MP_C_WHITE;
    if (is_volume) mp_icon_volume(c, x + 51, y + h - 38, 32, ic_col);
    else mp_icon_sun(c, x + 51, y + h - 38, 32, ic_col);
}

int mp_ui_vbar_value_at(int touch_y, int bar_y)
{
    int rel = mp_clampi((bar_y + 194) - touch_y, 0, 194);
    return (rel * 100 + 97) / 194;
}

void mp_ui_pill_btn(mp_canvas_t *c, int x, int y, int w, int h,
                    const char *label, uint16_t bg, uint16_t fg)
{
    mp_gfx_fill_round_rect(c, x, y, w, h, h / 2, bg);
    mp_ui_label(c, (mp_box_t){x, y, w, h}, MP_TYPE_LABEL, MP_ALIGN_CENTER, label, fg);
}

/* Native 169px artwork. The engraved lettering is below the smallest UI font. */
static void dial_text(mp_canvas_t *c, int x, int y, const char *s, int pitch, uint16_t ink)
{
    /* Three columns, low bit at the top. */
    static const uint8_t letters[26][3] = {
        ['A'-'A'] = {30,5,30}, ['C'-'A'] = {14,17,17}, ['E'-'A'] = {31,21,17},
        ['G'-'A'] = {14,17,29}, ['I'-'A'] = {17,31,17}, ['L'-'A'] = {31,16,16},
        ['M'-'A'] = {31,2,31}, ['O'-'A'] = {14,17,14}, ['R'-'A'] = {31,5,26},
        ['S'-'A'] = {18,21,9}, ['T'-'A'] = {1,31,1}, ['U'-'A'] = {15,16,15},
    };
    for (; *s; ++s, x += pitch) {
        const uint8_t *glyph = letters[*s - 'A'];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 5; ++j)
                if (glyph[i] & (1u << j)) mp_gfx_pixel(c, x+i, y+j, ink, 215);
    }
}

static void dial_line(mp_canvas_t *c, float x, float y, float angle, float from, float to,
                      float width, uint16_t ink)
{
    float dx = mp_sinf(angle), dy = -mp_cosf(angle);
    mp_gfx_line(c, x + dx*from, y + dy*from, x + dx*to, y + dy*to, width, ink, 255);
}

static void dial_pin(mp_canvas_t *c, float x, float y, float r, uint16_t ink)
{
    mp_gfx_fill_circle(c, x, y, r, ink, 255);
    mp_gfx_fill_circle(c, x, y, r-1, mp_rgb565(0x111214), 255);
    mp_gfx_fill_circle(c, x, y, 1.1f, MP_C_ORANGE, 255);
}

static void sport_blade(mp_canvas_t *c, float x, float y, float angle, float length, float width)
{
    float dx = mp_sinf(angle), dy = -mp_cosf(angle);
    float shoulder = length * 0.88f;
    float bx = x + dx*shoulder, by = y + dy*shoulder;
    uint16_t cream = mp_rgb565(MP_RGB_ORANGE_CREAM);
    float half = width * 0.36f;
    mp_gfx_line(c, x, y, bx, by, 2*half, cream, 255);
    mp_gfx_fill_tri(c, bx-dy*half, by+dx*half, bx+dy*half, by-dx*half,
                    x+dx*length, y+dy*length, cream, 255);
    dial_line(c, x, y, angle, 1, length-7, width*0.32f, mp_rgb565(0x222327));
}

static void tapisserie(mp_canvas_t *c, int x, int y, float h, float m, float s)
{
    float cx = x+84.5f, cy = y+84.5f;
    uint16_t cream = mp_rgb565(MP_RGB_ORANGE_CREAM);
    mp_gfx_fill_round_rect(c, x, y, 169, 169, 20, mp_rgb565(0x1c1c20));
    for (int i = 8; i < 169; i += 8) {
        int pad = i == 168 ? 20 : (i == 8 || i == 160 ? 5 : 1);
        mp_gfx_vline(c, x+i, y+pad, 169-2*pad, MP_C_WHITE, 12);
        mp_gfx_hline(c, x+pad, y+i, 169-2*pad, MP_C_WHITE, 12);
    }
    mp_gfx_stroke_round_rect(c, x, y, 169, 169, 20, 1, cream, 96);
    mp_gfx_stroke_circle(c, cx, cy, 76, 1, 0, 225);
    mp_gfx_stroke_circle(c, cx, cy, 75, 1, cream, 72);
    mp_gfx_stroke_circle(c, cx, cy, 71, 1, mp_rgb565(0x050506), 235);
    for (int i = 1; i < 12; ++i)
        dial_line(c, cx, cy, i*0.52359878f, 61, 67, 2.25f, cream);
    mp_gfx_fill_rect(c, x+81, y+5, 7, 9, mp_rgb565(0x18191b));
    for (int i = -2; i <= 2; i += 4)
        mp_gfx_line(c, cx+i, y+6, cx+i, y+13, 2, MP_C_ORANGE, 255);
    dial_text(c, x+68, y+46, "MOSAICO", 5, mp_rgb565(0xd0cec8));
    dial_text(c, x+67, y+53, "AUTOMATIC", 4, mp_rgb565(0xcc480e));
    sport_blade(c, cx, cy, h, 31, 8);
    sport_blade(c, cx, cy, m, 47, 6);
    dial_line(c, cx, cy, s, -5, 61.25f, 1.5f, MP_C_ORANGE);
    dial_line(c, cx, cy, s, -5.25f, 0, 3.5f, MP_C_ORANGE);
    mp_gfx_fill_circle(c, cx, cy, 4.3f, 0, 215);
    dial_pin(c, cx, cy, 3.5f, cream);
}

static void regulator(mp_canvas_t *c, int x, int y, float h, float m, float s)
{
    uint16_t cream = mp_rgb565(0xf2ece0), dark = mp_rgb565(0x111214);
    /* Dither the shallow radial gradient to avoid visible rings in RGB565. */
    static const uint8_t bayer[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}
    };
    static const uint16_t k_r2[11] = {
        144u, 576u, 1296u, 2304u, 3600u, 5184u, 7056u, 9216u, 11664u, 14400u, 17424u
    };
    mp_gfx_fill_round_rect(c, x, y, 169, 169, 20, dark);
    int r0 = mp_clampi(c->clip.y0 - y, 2, 167);
    int r1 = mp_clampi(c->clip.y1 - y, 2, 167);
    for (int row = r0; row < r1; ++row) {
        int dy = row - 71;
        int dy2 = dy * dy;
        int edge = 82 - abs(row - 84);
        int inset = edge < 18 ? 20 - (int)mp_sqrtf(edge * (36 - edge)) : 2;
        int c0 = mp_clampi(c->clip.x0 - x, inset, 169 - inset);
        int c1 = mp_clampi(c->clip.x1 - x, inset, 169 - inset);
        if (c0 >= c1) continue;
        uint16_t *dst = &c->pixels[(y + row) * c->width + x];
        const uint8_t *brow = bayer[row & 3];
        int dx0 = c0 - 83;
        int d2_0 = dx0 * dx0 + dy2;
        int k = 0;
        while (k < 11 && d2_0 >= k_r2[k]) ++k;
        int mid = c1 < 84 ? c1 : 84;
        int col = c0;
        for (; col < mid; ++col) {
            int dx = col - 83;
            int d2 = dx * dx + dy2;
            while (k > 0 && d2 < k_r2[k - 1]) --k;
            int light = 11 - k;
            int noise = brow[col & 3];
            int r = (16 + light + (noise >> 1)) >> 3;
            int g = (17 + light + (noise >> 2)) >> 2;
            int b = (19 + light + (noise >> 1)) >> 3;
            dst[col] = (uint16_t)((r << 11) | (g << 5) | b);
        }
        for (; col < c1; ++col) {
            int dx = col - 83;
            int d2 = dx * dx + dy2;
            while (k < 11 && d2 >= k_r2[k]) ++k;
            int light = 11 - k;
            int noise = brow[col & 3];
            int r = (16 + light + (noise >> 1)) >> 3;
            int g = (17 + light + (noise >> 2)) >> 2;
            int b = (19 + light + (noise >> 1)) >> 3;
            dst[col] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
    mp_gfx_stroke_round_rect(c, x+1, y+1, 167, 167, 19, 1, cream, 72);
    mp_gfx_stroke_circle(c, x+84.5f, y+79.5f, 67, 1, cream, 77);
    dial_text(c, x+16, y+147, "MOSAICO", 5, cream);
    dial_text(c, x+16, y+154, "REGULATOR", 4, MP_C_ORANGE);

    float hx = x+66, hy = y+66, mx = x+107, my = y+111;
    mp_gfx_fill_circle(c, hx, hy, 25, 0, 18);
    mp_gfx_fill_circle(c, mx, my, 19, 0, 18);
    mp_gfx_stroke_circle(c, hx, hy, 25.5f, 1, cream, 107);
    mp_gfx_stroke_circle(c, mx, my, 19.5f, 1, cream, 92);
    for (int i = 0; i < 4; ++i) {
        float a = i*1.57079633f;
        dial_line(c, hx, hy, a, 18.25f, 19.75f, 1.5f, cream);
        dial_line(c, mx, my, a, 14.25f, 14.25f, 1.5f, cream);
    }
    for (int i = 0; i < 6; ++i)
        dial_line(c, hx, hy, h, i*3, i*3+2, 4-i*0.45f, cream);
    dial_line(c, mx, my, m, -3, 15, 2, MP_C_ORANGE);
    dial_pin(c, hx, hy, 3, cream);
    mp_gfx_fill_circle(c, mx, my, 2, MP_C_ORANGE, 255);

    /* The second marker rides tangentially along the orbit. */
    float sx = x+84.5f + 67*mp_sinf(s), sy = y+79.5f - 67*mp_cosf(s);
    dial_line(c, sx, sy, s+1.57079633f, -2.5f, 2.5f, 3, cream);
    dial_line(c, sx, sy, s+1.57079633f, 2.5f, 2.5f, 3, MP_C_ORANGE);
    mp_gfx_fill_rect(c, x+79, y+9, 11, 7, dark);
    for (int i = 83; i <= 86; i += 3)
        mp_gfx_line(c, x+i, y+10.5f, x+i, y+14.5f, 1.5f, MP_C_ORANGE, 255);
}

void mp_ui_watch_dial(mp_canvas_t *c, int x, int y, int size,
                      mp_watch_skin_t skin, uint8_t hour, uint8_t minute, uint8_t second)
{
    if (size == 169 && (skin == MP_WATCH_ORANGE || skin == MP_WATCH_MINIMAL)) {
        const float turn = 6.28318531f;
        float minutes = minute + second / 60.0f;
        float h = (hour % 12 + minutes / 60.0f) * (turn / 12);
        float m = minutes * (turn / 60), s = second * (turn / 60);
        if (skin == MP_WATCH_ORANGE) tapisserie(c, x, y, h, m, s);
        else regulator(c, x, y, h, m, s);
        return;
    }

    int rad = (size * 22) / 169;
    float cx = (float)x + (float)size * 0.5f;
    float cy = (float)y + (float)size * 0.5f;
    float sc = (float)size / 169.0f;

    uint16_t bg = MP_C_BG;
    uint16_t border = MP_C_GRAY5;
    uint16_t tick_col = MP_C_GRAY4;
    uint16_t hand_hr = MP_C_WHITE;
    uint16_t hand_min = MP_C_WHITE;
    uint16_t hand_sec = MP_C_ORANGE;

    if (skin == MP_WATCH_CLASSIC) {
        bg = mp_rgb565(MP_RGB_CLASSIC_DIAL);
        border = mp_rgb565(0xC5C5C0u);
        tick_col = mp_rgb565(MP_RGB_CLASSIC_INK);
        hand_hr = mp_rgb565(MP_RGB_CLASSIC_INK);
        hand_min = mp_rgb565(MP_RGB_CLASSIC_INK);
        hand_sec = MP_C_ORANGE;
    } else if (skin == MP_WATCH_ORANGE) {
        bg = mp_rgb565(MP_RGB_ORANGE_DIAL);
        border = MP_C_GRAY5;
        tick_col = mp_rgb565(MP_RGB_ORANGE_CREAM);
        hand_hr = MP_C_ORANGE;
        hand_min = mp_rgb565(MP_RGB_ORANGE_CREAM);
        hand_sec = MP_C_WHITE;
    } else {
        bg = MP_C_BG;
        border = MP_C_GRAY5;
        tick_col = MP_C_GRAY4;
        hand_hr = MP_C_WHITE;
        hand_min = MP_C_TEXT_TER;
        hand_sec = MP_C_ORANGE;
    }

    mp_gfx_fill_round_rect(c, x, y, size, size, rad, bg);
    mp_gfx_stroke_round_rect(c, x, y, size, size, rad, 1, border, 200);

    /* Subtle dark grid texture for Orange skin (watch-faces.css) */
    if (skin == MP_WATCH_ORANGE && size >= 120) {
        int step = (int)(12.0f * sc);
        if (step < 8) step = 8;
        for (int gx = x + 12; gx < x + size - 12; gx += step) {
            mp_gfx_vline(c, gx, y + 12, size - 24, MP_C_WHITE, 14);
        }
        for (int gy = y + 12; gy < y + size - 12; gy += step) {
            mp_gfx_hline(c, x + 12, gy, size - 24, MP_C_WHITE, 14);
        }
    }

    /* Inner chapter ring */
    int cr_in = (int)(10.0f * sc);
    mp_gfx_stroke_round_rect(c, x + cr_in, y + cr_in, size - 2 * cr_in, size - 2 * cr_in,
                             rad > 8 ? rad - 6 : 4, 1, tick_col, skin == MP_WATCH_CLASSIC ? 90 : 55);

    /* 12 hour indexes (12 o'clock double orange index on Classic) */
    float r_outer = 68.0f * sc;
    for (int i = 0; i < 12; ++i) {
        float ang = ((float)i * 30.0f - 90.0f) * (3.14159265f / 180.0f);
        float ca = mp_cosf(ang), sa = mp_sinf(ang);
        bool quarter = (i % 3 == 0);
        float len = quarter ? (10.0f * sc) : (6.0f * sc);
        float w = quarter ? (2.4f * sc) : (1.5f * sc);
        uint16_t ic = (i == 0) ? MP_C_ORANGE : tick_col;
        mp_gfx_line(c, cx + ca * (r_outer - len), cy + sa * (r_outer - len),
                    cx + ca * r_outer, cy + sa * r_outer, w, ic, 240);
    }

    /* Hands: 0 deg = 12 o'clock, clockwise positive */
    float sec_deg = (float)second * 6.0f;
    float min_deg = (float)minute * 6.0f + (float)second * 0.1f;
    float hr_deg  = (float)(hour % 12u) * 30.0f + (float)minute * 0.5f;

    float h_rad = (hr_deg - 90.0f) * (3.14159265f / 180.0f);
    float m_rad = (min_deg - 90.0f) * (3.14159265f / 180.0f);
    float s_rad = (sec_deg - 90.0f) * (3.14159265f / 180.0f);

    mp_gfx_line(c, cx, cy, cx + mp_cosf(h_rad) * 38.0f * sc, cy + mp_sinf(h_rad) * 38.0f * sc,
                5.0f * sc, hand_hr, 255);
    mp_gfx_line(c, cx, cy, cx + mp_cosf(m_rad) * 54.0f * sc, cy + mp_sinf(m_rad) * 54.0f * sc,
                3.4f * sc, hand_min, 255);
    mp_gfx_line(c, cx - mp_cosf(s_rad) * 14.0f * sc, cy - mp_sinf(s_rad) * 14.0f * sc,
                cx + mp_cosf(s_rad) * 60.0f * sc, cy + mp_sinf(s_rad) * 60.0f * sc,
                1.8f * sc, hand_sec, 255);

    mp_gfx_fill_circle(c, cx, cy, 4.2f * sc, hand_hr, 255);
    mp_gfx_fill_circle(c, cx, cy, 1.8f * sc, MP_C_ORANGE, 255);
}

void mp_ui_page_dots(mp_canvas_t *c, int page_idx, int page_count)
{
    if (!c || page_count <= 1) return;
    /* Crisp active orange capsule (18x6) + 6x6 subtle dots for instant page awareness */
    int dot_w = 6, act_w = 18, gap = 10;
    int total_w = (page_count - 1) * (dot_w + gap) + act_w;
    int x = (MP_LCD_W - total_w) / 2;
    int y = 458;
    for (int i = 0; i < page_count; ++i) {
        bool active = (i == page_idx);
        int w = active ? act_w : dot_w;
        mp_gfx_fill_round_rect(c, x, y, w, 6, 3, active ? MP_C_ORANGE : mp_rgb565_rgb(0x3A, 0x3E, 0x42));
        x += w + gap;
    }
}

void mp_ui_alert_banner(mp_canvas_t *c, const char *title, const char *detail, bool is_echo, bool lang_en)
{
    int x = 16, y = 376, w = 448, h = 84;
    mp_gfx_fill_round_rect_a(c, x, y, w, h, 24, MP_C_CARD, 245);
    mp_gfx_stroke_round_rect(c, x, y, w, h, 24, 2, MP_C_ORANGE, 255);
    mp_gfx_fill_circle(c, (float)(x + 34), (float)(y + 42), 18.0f, MP_C_ORANGE, 255);
    if (is_echo) mp_icon_mic(c, x + 34, y + 42, 20, MP_C_WHITE);
    else mp_gfx_fill_circle(c, (float)(x + 34), (float)(y + 42), 6.0f, MP_C_WHITE, 255);
    const int close_x = x + w - 92;
    const int room = close_x - MP_TOUCH_GAP - (x + 64);
    mp_ui_label(c, (mp_box_t){x + 64, y + 14, room, 30}, MP_TYPE_LABEL,
                MP_ALIGN_LEFT, title, MP_C_TEXT);
    mp_ui_label(c, (mp_box_t){x + 64, y + 46, room, 24}, MP_TYPE_CAPTION,
                MP_ALIGN_LEFT, detail, MP_C_TEXT_SEC);
    mp_ui_pill_btn(c, close_x, y + 22, 78, 40, lang_en ? "Close" : "关闭", MP_C_ORANGE, MP_C_WHITE);
}

static mp_box_t pause_button(int index)
{
    return (mp_box_t){84, 158 + index * (62 + MP_TOUCH_GAP), 312, 62};
}

void mp_ui_pause_sheet(mp_canvas_t *c, const char *title, bool lang_en)
{
    static const char *const labels[][2] = {
        {"继续", "Resume"}, {"重新开始", "Restart"}, {"返回桌面", "Back to Apps"}
    };
    static const uint16_t bg[] = {MP_C_ORANGE, MP_C_GRAY5, MP_C_HERO};
    static const uint16_t fg[] = {MP_C_WHITE, MP_C_TEXT, MP_C_TEXT_SEC};
    mp_gfx_dim_rect(c, 0, 0, MP_LCD_W, MP_LCD_H, 185);
    mp_gfx_fill_round_rect(c, 52, 84, 376, 312, 32, MP_C_CARD);
    mp_gfx_stroke_round_rect(c, 52, 84, 376, 312, 32, 1, MP_C_GRAY5, 255);
    mp_ui_label(c, (mp_box_t){68, 108, 344, 30}, MP_TYPE_LABEL, MP_ALIGN_CENTER,
                title ? title : (lang_en ? "PAUSED" : "已暂停"), MP_C_TEXT);
    for (int i = 0; i < 3; ++i) {
        mp_box_t b = pause_button(i);
        mp_ui_pill_btn(c, b.x, b.y, b.w, b.h, labels[i][lang_en], bg[i], fg[i]);
    }
}

int mp_ui_hit_pause_sheet(int x, int y)
{
    for (int i = 0; i < 3; ++i) {
        if (mp_box_hit(pause_button(i), x, y)) return i;
    }
    return -1;
}

void mp_ui_home_indicator(mp_canvas_t *c, uint8_t alpha)
{
    if (alpha == 0u) return;
    mp_gfx_fill_round_rect_a(c, 170, 466, 140, 5, 3, MP_C_WHITE, alpha);
}

void mp_ui_toast(mp_canvas_t *c, const char *msg, bool at_top)
{
    if (!c || !msg || !msg[0]) return;
    int tw = mp_font_measure(MP_TYPE_CAPTION, msg);
    int pw = mp_clampi(tw + 44, 140, 420);
    int px = (MP_LCD_W - pw) / 2;
    int py = at_top ? 22 : 408;
    mp_gfx_fill_round_rect_a(c, px, py, pw, 44, 22, MP_C_HERO, 235);
    mp_gfx_stroke_round_rect(c, px, py, pw, 44, 22, 1, MP_C_GRAY5, 220);
    mp_ui_label(c, (mp_box_t){px + 16, py, pw - 32, 44}, MP_TYPE_CAPTION, MP_ALIGN_CENTER, msg, MP_C_TEXT);
}

mp_font_id_t mp_ui_label_font(const char *text, int width)
{
    return mp_font_measure(MP_TYPE_LABEL, text) <= width ? MP_TYPE_LABEL : MP_TYPE_CAPTION;
}

void mp_ui_label(mp_canvas_t *c, mp_box_t b, mp_font_id_t font, mp_align_t align,
                 const char *text, uint16_t ink)
{
    if (!text || b.w <= 0 || b.h <= 0) return;
    int y = b.y + (b.h - mp_font_line_height(font)) / 2;
    mp_font_draw_ellipsized(c, font, b.x, y, b.w, align, text, ink);
}

void mp_ui_action(mp_canvas_t *c, mp_box_t b, const char *label, mp_action_style_t style, bool pressed)
{
#ifdef MP_UI_INSPECT
    mp_review_action(b, label, style);
    mp_review_text(b.h >= MP_TOUCH_MIN ? MP_TYPE_TITLE : MP_TYPE_LABEL, b.w - 16, label);
#endif
    uint16_t bg = style == MP_ACTION_PRIMARY ? (pressed ? MP_C_ORANGE_ACT : MP_C_ORANGE) :
                  style == MP_ACTION_DANGER ? (pressed ? MP_C_ERR : MP_C_STOP) :
                  style == MP_ACTION_DISABLED ? MP_C_CARD : pressed ? MP_C_GRAY5 : MP_C_HERO;
    mp_gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, b.h / 2, bg);
    b.x += 8; b.w -= 16;
    mp_ui_label(c, b, b.h >= MP_TOUCH_MIN ? MP_TYPE_TITLE : MP_TYPE_LABEL,
                MP_ALIGN_CENTER, label, style == MP_ACTION_DISABLED ? MP_C_TEXT_SEC : MP_C_TEXT);
}

void mp_ui_row(mp_canvas_t *c, mp_box_t b, const char *label, const char *value, bool selected)
{
    mp_gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, MP_RADIUS_CARD_S, selected ? MP_C_HERO : MP_C_CARD);
    int right = value ? mp_clampi(mp_font_measure(MP_TYPE_CAPTION, value), 0, b.w / 2) : 0;
    mp_ui_label(c, (mp_box_t){b.x+16,b.y,b.w-44-right,b.h}, MP_TYPE_LABEL, MP_ALIGN_LEFT, label, MP_C_TEXT);
    if (value) mp_ui_label(c, (mp_box_t){b.x+b.w-16-right,b.y,right,b.h}, MP_TYPE_CAPTION,
                           MP_ALIGN_RIGHT, value, selected ? MP_C_ORANGE : MP_C_TEXT_TER);
}

void mp_ui_progress(mp_canvas_t *c, mp_box_t b, unsigned percent, uint16_t accent)
{
    mp_gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, b.h / 2, MP_C_GRAY5);
    int w = b.w * (percent < 100 ? percent : 100) / 100;
    if (w) mp_gfx_fill_round_rect(c, b.x, b.y, w, b.h, (w < b.h ? w : b.h) / 2, accent);
}

void mp_ui_state(mp_canvas_t *c, mp_box_t b, mp_ui_state_t state, bool en)
{
    static const char *const labels[][2] = {
        {"加载中", "Loading"}, {"暂无数据", "No data yet"}, {"网络未连接", "Offline"},
        {"缓存数据", "Cached data"}, {"重试", "Retry"}, {"权限不足", "Access denied"}
    };
    if ((unsigned)state >= sizeof(labels)/sizeof(labels[0])) return;
    if (state == MP_STATE_RETRY) mp_ui_action(c, b, labels[state][en], MP_ACTION_SECONDARY, false);
    else mp_ui_label(c, b, MP_TYPE_LABEL, MP_ALIGN_CENTER, labels[state][en],
                     state == MP_STATE_DENIED || state == MP_STATE_OFFLINE ? MP_C_WARN : MP_C_TEXT_TER);
}

void mp_ui_trend(mp_canvas_t *c, mp_box_t b, const int32_t *values, size_t n, uint16_t ink)
{
    if (!values || !n || b.w < 6 || b.h < 6) return;
    int32_t lo = values[0], hi = lo;
    for (size_t i = 1; i < n; ++i) {
        if (values[i] < lo) lo = values[i];
        if (values[i] > hi) hi = values[i];
    }
    int px = 0, py = 0;
    for (size_t i = 0; i < n; ++i) {
        int x = b.x + (n == 1 ? b.w / 2 : 3 + i * (b.w - 6) / (n - 1));
        int y = b.y + (hi == lo ? b.h / 2 : 3 + ((int64_t)hi - values[i]) * (b.h - 6) / ((int64_t)hi - lo));
        if (i) mp_gfx_line(c, px, py, x, y, 3, ink, 255);
        if (i + 1 == n) mp_gfx_fill_circle(c, x, y, 3, ink, 255);
        px = x; py = y;
    }
}

void mp_ui_badge(mp_canvas_t *c, int x, int y, unsigned count)
{
    if (!count) return;
    char label[4];
    snprintf(label, sizeof(label), "%u", count > 99 ? 99 : count);
    int w = count > 9 ? 32 : 23;
    mp_gfx_fill_round_rect(c, x-w/2, y-12, w, 24, 11, MP_C_ORANGE);
    mp_ui_label(c, (mp_box_t){x-w/2,y-12,w,24}, MP_TYPE_CAPTION, MP_ALIGN_CENTER, label, MP_C_WHITE);
}

void mp_ui_bell(mp_canvas_t *c, int x, int y, unsigned unread)
{
    mp_gfx_fill_circle(c, x, y - 3, 10, MP_C_TEXT, 255);
    mp_gfx_fill_rect(c, x - 10, y - 3, 21, 10, MP_C_TEXT);
    mp_gfx_fill_round_rect(c, x - 13, y + 5, 27, 4, 2, MP_C_TEXT);
    mp_gfx_fill_circle(c, x, y + 12, 3, MP_C_TEXT, 255);
    mp_ui_badge(c, x + 13, y - 10, unread);
}

void mp_ui_scroll_drag(mp_scroll_t *motion, int delta, uint32_t now)
{
    uint32_t dt = now - motion->sampled_ms;
    if (!dt) dt = 16;
    motion->speed = dt > 160 ? 0 : mp_clampi(delta * 1000 / (int)dt, -1650, 1650);
    motion->sampled_ms = now;
    motion->fraction = 0;
}

bool mp_ui_scroll_coast(mp_scroll_t *motion, int16_t *position, int limit, uint32_t now)
{
    uint32_t dt = now - motion->sampled_ms;
    if (!motion->speed || !dt) return false;
    if (dt > 160 || limit <= 0) { motion->speed = 0; return false; }
    motion->sampled_ms = now;
    int travel = motion->fraction + motion->speed * (int)dt;
    int next = mp_clampi(*position + travel / 1000, 0, limit);
    motion->fraction = travel % 1000;
    int speed = motion->speed * 115 / (115 + (int)dt);
    if ((speed < 30 && speed > -30) || !next || next == limit) speed = 0;
    motion->speed = speed;
    bool changed = next != *position;
    *position = next;
    return changed;
}

void mp_ui_icon_button(mp_canvas_t *c, mp_box_t b, mp_icon_id_t icon, bool active, bool pressed)
{
    int size = b.w < b.h ? b.w : b.h;
    uint16_t bg = active ? (pressed ? MP_C_ORANGE_ACT : MP_C_ORANGE) :
                           (pressed ? MP_C_GRAY5 : MP_C_CARD);
    mp_gfx_fill_round_rect(c, b.x, b.y, b.w, b.h, size/2, bg);
    mp_icon_draw_glyph(c, icon, b.x + b.w/2, b.y + b.h/2, size*2/3, MP_C_WHITE,
                       active ? MP_C_WHITE : MP_C_ORANGE);
}
