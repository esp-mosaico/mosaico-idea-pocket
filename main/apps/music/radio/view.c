// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

/* Braun T3 / Teenage Engineering Anodized Matte & Warm Ivory Acrylic Palette */
#define RAD_C_CHASSIS_TOP  0x17181Bu
#define RAD_C_CHASSIS_BOT  0x0E0F12u
#define RAD_C_CONTOUR      mp_rgb565(0x2E3138u)
#define RAD_C_CHAMFER      mp_rgb565(0x565B66u)

#define RAD_C_DIAL_TOP     0xF6E4C0u
#define RAD_C_DIAL_BOT     0xE4C68Eu
#define RAD_C_DIAL_INK     mp_rgb565(0x1C1814u)
#define RAD_C_DIAL_MID     mp_rgb565(0x63553Fu)
#define RAD_C_CRIMSON      mp_rgb565(0xC82612u)
#define RAD_C_NEEDLE       mp_rgb565(0xDF2812u)
#define RAD_C_NEEDLE_HI    mp_rgb565(0xFF6E4Eu)

#define RAD_C_TEXT_HI      MP_C_WHITE
#define RAD_C_TEXT_LIGHT   mp_rgb565(0xD8DCE4u)
#define RAD_C_TEXT_SUB     mp_rgb565(0x8E939Eu)
#define RAD_C_TEXT_DIM     mp_rgb565(0x5E636Eu)

#define RAD_C_CAPSULE_BG   mp_rgb565(0x202227u)
#define RAD_C_CAPSULE_PR   mp_rgb565(0x2C2F36u)
#define RAD_C_BTN_BG       mp_rgb565(0x1E2025u)
#define RAD_C_BTN_PR       mp_rgb565(0x2B2E36u)
#define RAD_C_BTN_BD       mp_rgb565(0x3A3E47u)
#define RAD_C_ORANGE       MP_C_ORANGE
#define RAD_C_ORANGE_PR    mp_rgb565(0xCC3B00u)

#define RAD_C_SURF         mp_rgb565(0x1A1C21u)
#define RAD_C_SURF_PRESS   mp_rgb565(0x262930u)
#define RAD_C_SURF_BD      mp_rgb565(0x2F333Cu)
#define RAD_C_ACTIVE_BG    mp_rgb565(0x271710u)
#define RAD_C_RULE         mp_rgb565(0x2E3138u)

/* Deterministic 4x4 ordered dither matrix centered around zero (-8..+7) */
static const int8_t s_bayer4[4][4] = {
    {-8,  0, -6,  2},
    { 4, -4,  6, -2},
    {-5,  3, -7,  1},
    { 7, -1,  5, -3},
};

static inline uint16_t dither_rgb565(float r, float g, float b, int px, int py, float amp)
{
    float d = (float)s_bayer4[py & 3][px & 3] * (amp * (1.0f / 8.0f));
    int ri = mp_clampi((int)(r + d + 0.5f), 0, 255);
    int gi = mp_clampi((int)(g + d + 0.5f), 0, 255);
    int bi = mp_clampi((int)(b + d + 0.5f), 0, 255);
    return mp_rgb565_rgb((uint8_t)ri, (uint8_t)gi, (uint8_t)bi);
}

static int micro_measure(const char *s, float scale)
{
    const mp_font_face_t *face = mp_font_get(MP_FONT_SM);
    float w = 0.0f;
    for (const char *p = s; *p; ++p) {
        const mp_glyph_t *g = mp_font_find_glyph(face, (uint8_t)*p);
        w += (g ? (float)g->adv : 6.0f) * scale;
    }
    return (int)(w + 0.5f);
}

static void draw_micro_text(mp_canvas_t *fb, int x, int y, int max_w, mp_align_t align,
                            const char *s, float scale, uint16_t color, uint8_t alpha)
{
    if (!fb || !s || !s[0] || alpha <= 3u) return;
    const mp_font_face_t *face = mp_font_get(MP_FONT_SM);
    int w = micro_measure(s, scale);
    float cx = (float)x;
    if (align == MP_ALIGN_CENTER && max_w > 0) cx += (float)(max_w - w) * 0.5f;
    else if (align == MP_ALIGN_RIGHT && max_w > 0) cx += (float)(max_w - w);

    for (const char *p = s; *p; ++p) {
        const mp_glyph_t *g = mp_font_find_glyph(face, (uint8_t)*p);
        if (!g) {
            cx += 6.0f * scale;
            continue;
        }
        if (g->w > 0u && g->h > 0u) {
            int gx = (int)(cx + (float)g->xoff * scale + 0.5f);
            int gy = y + (int)((float)g->yoff * scale + 0.5f);
            mp_font_blit_glyph(fb, face, g, gx, gy, scale, color, alpha);
        }
        cx += (float)g->adv * scale;
    }
}

static void draw_heart(mp_canvas_t *fb, float cx, float cy, bool filled, bool enabled)
{
    if (filled) {
        uint16_t col = mp_rgb565(0xEF4444u);
        mp_gfx_fill_circle(fb, cx - 3.6f, cy - 1.8f, 4.5f, col, 55);
        mp_gfx_fill_circle(fb, cx + 3.6f, cy - 1.8f, 4.5f, col, 55);
        mp_gfx_fill_circle(fb, cx - 3.6f, cy - 1.8f, 4.0f, col, 255);
        mp_gfx_fill_circle(fb, cx + 3.6f, cy - 1.8f, 4.0f, col, 255);
        mp_gfx_fill_tri(fb, cx - 6.6f, cy + 0.7f, cx + 6.6f, cy + 0.7f, cx, cy + 7.5f, col, 255);
        mp_gfx_fill_tri(fb, cx - 3.6f, cy - 1.8f, cx + 3.6f, cy - 1.8f, cx, cy + 2.8f, col, 255);
    } else {
        uint16_t col = enabled ? mp_rgb565(0xD6DAE0u) : mp_rgb565(0xC2C7D0u);
        uint8_t ha = enabled ? 245u : 235u;
        mp_gfx_arc(fb, cx - 3.6f, cy - 1.8f, 3.8f, 1.6f, -135.0f, 206.0f, col, ha);
        mp_gfx_arc(fb, cx + 3.6f, cy - 1.8f, 3.8f, 1.6f, -71.0f, 206.0f, col, ha);
        mp_gfx_line(fb, cx - 6.29f, cy + 0.89f, cx, cy + 7.17f, 1.6f, col, ha);
        mp_gfx_line(fb, cx + 6.29f, cy + 0.89f, cx, cy + 7.17f, 1.6f, col, ha);
    }
}

static void draw_skip_icon(mp_canvas_t *fb, float cx, float cy, bool next, uint16_t col)
{
    if (next) {
        mp_gfx_fill_tri(fb, cx - 5.5f, cy - 6.5f, cx - 5.5f, cy + 6.5f, cx + 6.5f, cy, col, 255);
    } else {
        mp_gfx_fill_tri(fb, cx + 5.5f, cy - 6.5f, cx + 5.5f, cy + 6.5f, cx - 6.5f, cy, col, 255);
    }
}

static void draw_radio_chassis(mp_canvas_t *fb, bool show_divider)
{
    /* Matte anodized aluminum-obsidian unibody chassis (x=0, y=0, w=480, h=480) */
    const float r_top = (float)((RAD_C_CHASSIS_TOP >> 16) & 0xFFu);
    const float g_top = (float)((RAD_C_CHASSIS_TOP >> 8) & 0xFFu);
    const float b_top = (float)(RAD_C_CHASSIS_TOP & 0xFFu);
    const float r_bot = (float)((RAD_C_CHASSIS_BOT >> 16) & 0xFFu);
    const float g_bot = (float)((RAD_C_CHASSIS_BOT >> 8) & 0xFFu);
    const float b_bot = (float)(RAD_C_CHASSIS_BOT & 0xFFu);
    const float inv_h = 1.0f / 479.0f;

    for (int py = 0; py < MP_LCD_H; ++py) {
        float t = (float)py * inv_h;
        float r = r_top + (r_bot - r_top) * t;
        float g = g_top + (g_bot - g_top) * t;
        float b = b_top + (b_bot - b_top) * t;
        uint16_t *row = &fb->pixels[py * fb->width];
        uint16_t lut[4];
        for (int bx = 0; bx < 4; ++bx) {
            lut[bx] = dither_rgb565(r, g, b, bx, py, 2.4f);
        }
        for (int px = 0; px < MP_LCD_W; px += 4) {
            row[px]     = lut[0];
            row[px + 1] = lut[1];
            row[px + 2] = lut[2];
            row[px + 3] = lut[3];
        }
    }
    mp_canvas_mark_dirty(fb, 0, 0, MP_LCD_W, MP_LCD_H);

    /* Whisper-thin 1px #2E3138 outer contour inside R54 (concentric with R60 display) */
    mp_gfx_stroke_round_rect(fb, 6, 6, 468, 468, 54, 1, RAD_C_CONTOUR, 185);
    mp_gfx_hline(fb, 62, 7, 356, mp_rgb565(0x464A54u), 80);

    if (show_divider) {
        mp_gfx_hline(fb, 24, 228, 432, mp_rgb565(0x525763u), 75);
    }
}

static void draw_tuner_fallback_chrome(mp_canvas_t *fb)
{
    /* Clean dark fallback shells matching photorealistic coordinates if PSRAM decode fails */
    mp_gfx_fill_round_rect(fb, 50, 101, 300, 69, 10, mp_rgb565(0x090A0Cu));
    mp_gfx_stroke_round_rect(fb, 51, 102, 298, 67, 9, 1, RAD_C_CHAMFER, 200);
    mp_gfx_fill_round_rect(fb, 52, 103, 296, 65, 8, mp_rgb565(0xEED9B3u));

    mp_gfx_fill_round_rect(fb, 353, 104, 74, 64, 10, mp_rgb565(0x090A0Cu));
    mp_gfx_stroke_round_rect(fb, 354, 105, 72, 62, 9, 1, RAD_C_CHAMFER, 200);
    mp_gfx_fill_round_rect(fb, 355, 106, 70, 60, 8, mp_rgb565(0xEED9B3u));

    mp_gfx_fill_circle(fb, 134.0f, 316.0f, 64.0f, mp_rgb565(0x121316u), 255);
    mp_gfx_stroke_circle(fb, 134.0f, 316.0f, 64.0f, 1.2f, RAD_C_CONTOUR, 180);

    mp_gfx_fill_circle(fb, (float)RAD_ASSET_KNOB_CX, (float)RAD_ASSET_KNOB_CY, 68.0f,
                       mp_rgb565(0x060709u), 255);
    mp_gfx_fill_circle(fb, (float)RAD_ASSET_KNOB_CX, (float)RAD_ASSET_KNOB_CY, 57.0f,
                       mp_rgb565(0x4E535Du), 255);
    mp_gfx_stroke_circle(fb, (float)RAD_ASSET_KNOB_CX, (float)RAD_ASSET_KNOB_CY, 57.0f, 1.2f,
                         mp_rgb565(0x888E99u), 180);

    mp_gfx_fill_round_rect(fb, 31, 422, 78, 36, 18, RAD_C_BTN_BG);
    mp_gfx_stroke_round_rect(fb, 31, 422, 78, 36, 18, 1, RAD_C_BTN_BD, 175);
    mp_gfx_fill_round_rect(fb, 146, 422, 50, 36, 18, RAD_C_BTN_BG);
    mp_gfx_stroke_round_rect(fb, 146, 422, 50, 36, 18, 1, RAD_C_BTN_BD, 175);
    mp_gfx_fill_circle(fb, 240.0f, 440.0f, 24.0f, RAD_C_ORANGE, 255);
    mp_gfx_fill_round_rect(fb, 284, 422, 50, 36, 18, RAD_C_BTN_BG);
    mp_gfx_stroke_round_rect(fb, 284, 422, 50, 36, 18, 1, RAD_C_BTN_BD, 175);
    mp_gfx_fill_round_rect(fb, 371, 422, 78, 36, 18, RAD_C_BTN_BG);
    mp_gfx_stroke_round_rect(fb, 371, 422, 78, 36, 18, 1, RAD_C_BTN_BD, 175);
}

static void draw_dial_window(mp_canvas_t *fb, const radio_state_t *st,
                             const mp_radio_station_t *list, uint8_t cnt)
{
    bool playing = (st->snap.play_state == MP_RADIO_PLAYING);
    bool buffering = (st->snap.play_state == MP_RADIO_BUFFERING ||
                      st->snap.play_state == MP_RADIO_CONNECTING);
    float cur_mhz = rad_dial_mhz(st->dial_pos, cnt);

    /* Warm ivory backlit FM glass dial (x=52..347, y=103..167) */
    mp_canvas_set_clip(fb, 54, 105, 291, 60);

    /* Subtle FM badge at top-left (60, 110) and MHz unit at top-right (312, 110) */
    draw_micro_text(fb, 60, 110, 24, MP_ALIGN_LEFT, "FM", 0.62f, mp_rgb565(0x6A5E50u), 235);
    draw_micro_text(fb, 312, 110, 30, MP_ALIGN_LEFT, "MHz", 0.62f, mp_rgb565(0x5C5044u), 235);

    /* Crisp horizontal scale baseline at y=146 */
    mp_gfx_hline(fb, 58, 146, 283, mp_rgb565(0x3D342Bu), 175);

    /* 0.25 MHz increments (m20 = 1760..2160 step 5 -> 6px minor / 12px half / 24px major) */
    for (int m20 = 1760; m20 <= 2160; m20 += 5) {
        float tick_mhz = (float)m20 * 0.05f;
        float tx_f = 200.0f + (tick_mhz - cur_mhz) * RAD_PX_PER_MHZ;
        if (tx_f < 58.0f || tx_f > 341.0f) continue;

        int tx = (int)(tx_f + 0.5f);
        float edge_l = mp_clampf((tx_f - 58.0f) / 14.0f, 0.0f, 1.0f);
        float edge_r = mp_clampf((341.0f - tx_f) / 14.0f, 0.0f, 1.0f);
        float edge = edge_l < edge_r ? edge_l : edge_r;

        if ((m20 % 20) == 0) {
            bool even_mhz = (m20 % 40) == 0;
            uint8_t alpha = (uint8_t)mp_clampi((int)(edge * 238.0f + 0.5f), 25, 238);
            int th = even_mhz ? 16 : 11;
            mp_gfx_vline(fb, tx, 146 - th, th, mp_rgb565(0x2B251Eu), alpha);
            if (even_mhz) {
                mp_gfx_vline(fb, tx - 1, 146 - th, th, mp_rgb565(0x2B251Eu), (uint8_t)(alpha / 2u));
                char num[8];
                snprintf(num, sizeof(num), "%d", m20 / 20);
                int nw = micro_measure(num, 0.72f);
                int nx = tx - nw / 2;
                if (tx >= 96 && nx >= 92 && nx + nw <= 300) {
                    float nl = mp_clampf((float)(nx - 92) / 12.0f, 0.0f, 1.0f);
                    float nr = mp_clampf((float)(300 - (nx + nw)) / 12.0f, 0.0f, 1.0f);
                    float ne = nl < nr ? nl : nr;
                    uint8_t n_alpha = (uint8_t)mp_clampi((int)(ne * 238.0f + 0.5f), 25, 238);
                    draw_micro_text(fb, nx, 109, nw, MP_ALIGN_CENTER, num, 0.72f,
                                    mp_rgb565(0x3B3228u), n_alpha);
                }
            }
        } else if ((m20 % 10) == 0) {
            uint8_t alpha = (uint8_t)mp_clampi((int)(edge * 200.0f + 0.5f), 20, 200);
            mp_gfx_vline(fb, tx, 138, 8, mp_rgb565(0x473E34u), alpha);
        } else {
            uint8_t alpha = (uint8_t)mp_clampi((int)(edge * 165.0f + 0.5f), 18, 165);
            mp_gfx_vline(fb, tx, 141, 5, mp_rgb565(0x5C5145u), alpha);
        }
    }

    /* Bottom status band (y=149..163): emerald STEREO LED + station markers */
    if (playing) {
        mp_gfx_fill_circle(fb, 66.0f, 156.0f, 7.0f, mp_rgb565(0x22D866u), 85);
        mp_gfx_fill_circle(fb, 66.0f, 156.0f, 3.2f, mp_rgb565(0x22D866u), 255);
        mp_gfx_fill_circle(fb, 65.2f, 155.2f, 1.1f, mp_rgb565(0xD8FFE6u), 235);
        draw_micro_text(fb, 74, 152, 44, MP_ALIGN_LEFT, "STEREO", 0.48f, mp_rgb565(0x186E39u), 225);
    } else if (buffering) {
        mp_gfx_fill_circle(fb, 66.0f, 156.0f, 6.5f, mp_rgb565(0xFDA711u), 75);
        mp_gfx_fill_circle(fb, 66.0f, 156.0f, 3.2f, mp_rgb565(0xFDA711u), 255);
        draw_micro_text(fb, 74, 152, 44, MP_ALIGN_LEFT, "STEREO", 0.48f, mp_rgb565(0x8C5E14u), 210);
    } else {
        mp_gfx_fill_circle(fb, 66.0f, 156.0f, 2.8f, mp_rgb565(0x7D7568u), 175);
        mp_gfx_stroke_circle(fb, 66.0f, 156.0f, 3.2f, 0.9f, mp_rgb565(0x5E564Bu), 140);
        draw_micro_text(fb, 74, 152, 44, MP_ALIGN_LEFT, "STEREO", 0.48f, mp_rgb565(0x786D5Eu), 165);
    }

    for (int i = 0; i < (int)cnt; ++i) {
        float sx_f = 200.0f + (rad_station_mhz(i, cnt) - cur_mhz) * RAD_PX_PER_MHZ;
        if (sx_f < 124.0f || sx_f > 338.0f) continue;
        bool is_sel = (i == st->selected_idx);
        bool is_active = (st->snap.playing_url[0] && strcmp(st->snap.playing_url, list[i].url) == 0);
        if (is_sel || is_active) {
            mp_gfx_fill_circle(fb, sx_f, 156.0f, 4.2f, RAD_C_ORANGE, playing ? 80 : 50);
            mp_gfx_fill_circle(fb, sx_f, 156.0f, 2.4f, mp_rgb565(0xE83B12u), 255);
        } else {
            mp_gfx_fill_circle(fb, sx_f, 156.0f, 1.5f, mp_rgb565(0xA44C2Au), 150);
        }
    }

    /* Sleek tapered crimson tuning needle at x=200 (y=111..160) with circular pivot base */
    mp_gfx_fill_rect_a(fb, 202, 112, 2, 48, mp_rgb565(0x1C140Cu), 70);
    mp_gfx_fill_tri(fb, 200.0f, 111.0f, 198.5f, 160.0f, 201.5f, 160.0f, mp_rgb565(0xE83B12u), 255);
    mp_gfx_line(fb, 200.0f, 111.0f, 200.0f, 160.0f, 1.4f, mp_rgb565(0xE83B12u), 255);
    mp_gfx_fill_circle(fb, 200.0f, 160.0f, 3.8f, mp_rgb565(0x282522u), 255);
    mp_gfx_fill_circle(fb, 199.3f, 159.3f, 1.3f, mp_rgb565(0x766E64u), 200);

    mp_canvas_reset_clip(fb);
}

static void draw_vu_meter(mp_canvas_t *fb, const radio_state_t *st)
{
    /* Right analog VU meter (x=355..424, y=106..165) */
    const float cx = 390.0f;
    const float cy = 176.0f;
    const float r = 52.0f;

    mp_canvas_set_clip(fb, 356, 107, 67, 58);

    mp_gfx_arc(fb, cx, cy, r, 1.5f, -28.0f, 36.0f, mp_rgb565(0x2B251Eu), 235);
    mp_gfx_arc(fb, cx, cy, r, 1.8f, 8.0f, 20.0f, mp_rgb565(0xD93025u), 245);

    for (int i = 0; i < 7; ++i) {
        float deg = -27.0f + (float)i * 9.0f;
        float rad = (deg - 90.0f) * (3.14159265f / 180.0f);
        float cs = mp_cosf(rad), sn = mp_sinf(rad);
        uint16_t tcol = (deg >= 8.0f) ? mp_rgb565(0xD93025u) : mp_rgb565(0x2B251Eu);
        float r1 = (i % 2 == 0) ? 57.0f : 55.5f;
        mp_gfx_line(fb, cx + 52.0f * cs, cy + 52.0f * sn, cx + r1 * cs, cy + r1 * sn,
                    1.1f, tcol, 225);
    }

    draw_micro_text(fb, 370, 134, 40, MP_ALIGN_CENTER, "VU", 0.68f, mp_rgb565(0x3C342Bu), 220);

    float vu = mp_clampf(st->vu_smooth, 0.0f, 1.0f);
    if (st->snap.play_state == MP_RADIO_PLAYING && vu <= 0.01f) {
        vu = mp_clampf((float)st->snap.vu_level / 12000.0f, 0.36f, 0.90f);
    }
    float needle_deg = -26.0f + vu * 52.0f;
    float n_rad = (needle_deg - 90.0f) * (3.14159265f / 180.0f);
    float ncs = mp_cosf(n_rad), nsn = mp_sinf(n_rad);

    mp_gfx_line(fb, cx + 1.2f + 13.0f * ncs, cy + 1.2f + 13.0f * nsn,
                cx + 1.2f + 55.0f * ncs, cy + 1.2f + 55.0f * nsn,
                1.4f, mp_rgb565(0x6E5D46u), 80);
    mp_gfx_line(fb, cx + 13.0f * ncs, cy + 13.0f * nsn,
                cx + 55.0f * ncs, cy + 55.0f * nsn,
                1.5f, mp_rgb565(0x181512u), 255);
    mp_gfx_fill_circle(fb, 390.0f, 161.5f, 2.5f, mp_rgb565(0x22201Du), 255);
    mp_gfx_fill_circle(fb, 389.4f, 160.9f, 0.9f, mp_rgb565(0x706A60u), 205);

    mp_canvas_reset_clip(fb);
}

static void draw_station_readout(mp_canvas_t *fb, const radio_state_t *st,
                                 const mp_radio_station_t *cur, uint8_t cnt, bool en)
{
    /* Middle station info strip (y=188..238) */
    float cur_mhz = rad_dial_mhz(st->dial_pos, cnt);
    int mhz10 = mp_clampi((int)(cur_mhz * 10.0f + 0.5f), 880, 1080);
    char fq_num[12];
    snprintf(fq_num, sizeof(fq_num), "%d.%d", mhz10 / 10, mhz10 % 10);
    const char *fq_unit = " MHz";

    mp_font_id_t fq_font = MP_TYPE_TITLE;
    int num_w = mp_font_measure(fq_font, fq_num);
    int unit_w = mp_font_measure(MP_FONT_SM, fq_unit);
    int fq_y = 188;
    int unit_y = 198;
    if (num_w + unit_w > 132) {
        fq_font = MP_FONT_BODY;
        num_w = mp_font_measure(fq_font, fq_num);
        fq_y = 191;
        unit_y = 196;
    }
    int unit_gap = 3;
    int fq_x = 444 - (num_w + unit_gap + unit_w);
    int left_max_w = mp_clampi(fq_x - 6 - 36, 120, 270);

    const char *st_text = NULL;
    uint16_t st_col = mp_rgb565(0xF5F3EEu);
    if (cur) {
        st_text = cur->name;
    } else if (st->snap.cat_state == MP_RADIO_CAT_LOADING) {
        st_text = en ? "Scanning stations..." : "正在搜索电台...";
        st_col = mp_rgb565(0xFFB380u);
    } else if (st->snap.cat_state == MP_RADIO_CAT_OFFLINE) {
        st_text = en ? "Connect Wi-Fi for radio" : "连接 Wi-Fi 收听广播";
        st_col = mp_rgb565(0xD8DCE4u);
    } else {
        st_text = en ? "Turn knob · Tune FM" : "拧动旋钮 · 调频收听";
    }

    mp_font_draw_ellipsized(fb, MP_FONT_BODY, 36, 190, left_max_w, MP_ALIGN_LEFT, st_text, st_col);
    mp_font_draw(fb, fq_font, fq_x, fq_y, fq_num, RAD_C_ORANGE, 255);
    mp_font_draw(fb, MP_FONT_SM, fq_x + num_w + unit_gap, unit_y, fq_unit, mp_rgb565(0xE85A1Eu), 255);

    const char *src_lbl = NULL;
    if (st->list_sub == 1u) {
        src_lbl = en ? "Saved" : "我的收藏";
    } else if (st->prefs.city_idx > 0u) {
        src_lbl = mp_radio_preset_city((unsigned)(st->prefs.city_idx - 1u), en, NULL);
    } else if (st->prefs.cat == MP_RADIO_CAT_LOCAL) {
        src_lbl = en ? "Local" : "本地";
    } else {
        src_lbl = mp_radio_cat_name(st->prefs.cat, en);
    }
    if (!src_lbl) src_lbl = "FM";

    char sub_s[64];
    uint16_t sub_col = mp_rgb565(0xA4AAB2u);
    if (st->snap.play_state == MP_RADIO_PLAYING) {
        if (cur && cur->bitrate > 0u) {
            snprintf(sub_s, sizeof(sub_s), en ? "%uk · Live" : "%uk · 正在播放", (unsigned)cur->bitrate);
        } else {
            snprintf(sub_s, sizeof(sub_s), en ? "MP3 · Live" : "MP3 · 正在播放");
        }
    } else if (st->snap.play_state == MP_RADIO_BUFFERING || st->snap.play_state == MP_RADIO_CONNECTING) {
        snprintf(sub_s, sizeof(sub_s), en ? "%s · Buffering" : "%s · 正在缓冲", src_lbl);
    } else if (st->snap.play_state == MP_RADIO_PAUSED) {
        snprintf(sub_s, sizeof(sub_s), en ? "%s · Paused" : "%s · 已暂停", src_lbl);
    } else if (st->snap.play_state == MP_RADIO_ERR) {
        snprintf(sub_s, sizeof(sub_s), en ? "%s · Stream error" : "%s · 播放异常", src_lbl);
        sub_col = MP_C_DANGER_TEXT;
    } else if (st->snap.cat_state == MP_RADIO_CAT_OFFLINE) {
        snprintf(sub_s, sizeof(sub_s), en ? "%s · Offline" : "%s · 未联网", src_lbl);
    } else {
        snprintf(sub_s, sizeof(sub_s), en ? "%s · Standby" : "%s · 待机", src_lbl);
    }

    mp_font_draw_ellipsized(fb, MP_FONT_SM, 36, 220, left_max_w, MP_ALIGN_LEFT, sub_s, sub_col);
}

static void blit_knob_rotated(mp_canvas_t *fb, const radio_assets_t *a, float angle)
{
    if (!fb || !a || !a->knob_rgb565 || !a->knob_alpha) return;
    const int dim = RAD_ASSET_KNOB_DIM;
    const float half = (float)(dim - 1) * 0.5f;
    const float dst_cx = (float)RAD_ASSET_KNOB_CX;
    const float dst_cy = (float)RAD_ASSET_KNOB_CY;

    int x0 = mp_clampi(mp_ifloorf(dst_cx - 69.0f), fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(mp_ifloorf(dst_cy - 69.0f), fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(mp_iceilf(dst_cx + 69.0f), fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(mp_iceilf(dst_cy + 69.0f), fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    const float cs = mp_cosf(angle);
    const float sn = mp_sinf(angle);
    const int32_t dux_dx = (int32_t)mp_ifloorf(cs * 65536.0f + 0.5f);
    const int32_t duy_dx = (int32_t)mp_ifloorf(-sn * 65536.0f + 0.5f);
    const float dx0 = (float)x0 + 0.5f - dst_cx;

    const uint16_t *src_rgb = a->knob_rgb565;
    const uint8_t *src_a = a->knob_alpha;

    for (int py = y0; py < y1; ++py) {
        float dy = (float)py + 0.5f - dst_cy;
        int32_t u_q16 = (int32_t)mp_ifloorf((half + dx0 * cs + dy * sn) * 65536.0f + 0.5f);
        int32_t v_q16 = (int32_t)mp_ifloorf((half - dx0 * sn + dy * cs) * 65536.0f + 0.5f);
        uint16_t *row = &fb->pixels[py * fb->width];

        for (int px = x0; px < x1; ++px) {
            if (u_q16 >= 0 && v_q16 >= 0) {
                int ix = (int)((uint32_t)u_q16 >> 16);
                int iy = (int)((uint32_t)v_q16 >> 16);
                if (ix < dim && iy < dim) {
                    int ix1 = (ix + 1 < dim) ? (ix + 1) : ix;
                    int iy1 = (iy + 1 < dim) ? (iy + 1) : iy;
                    int32_t fx = (u_q16 >> 8) & 0xFF;
                    int32_t fy = (v_q16 >> 8) & 0xFF;
                    int32_t w00 = (256 - fx) * (256 - fy);
                    int32_t w10 = fx * (256 - fy);
                    int32_t w01 = (256 - fx) * fy;
                    int32_t w11 = fx * fy;

                    int row0 = iy * dim;
                    int row1 = iy1 * dim;
                    uint8_t a00 = src_a[row0 + ix];
                    uint8_t a10 = src_a[row0 + ix1];
                    uint8_t a01 = src_a[row1 + ix];
                    uint8_t a11 = src_a[row1 + ix1];
                    if ((a00 | a10 | a01 | a11) > 3u) {
                        uint32_t a_out = (uint32_t)((w00 * a00 + w10 * a10 + w01 * a01 + w11 * a11 + 32768) >> 16);
                        if (a_out > 3u) {
                            uint16_t c00 = src_rgb[row0 + ix];
                            uint16_t c10 = src_rgb[row0 + ix1];
                            uint16_t c01 = src_rgb[row1 + ix];
                            uint16_t c11 = src_rgb[row1 + ix1];
                            if (a00 >= 252u && a10 >= 252u && a01 >= 252u && a11 >= 252u) {
                                uint32_t r = ((uint32_t)w00 * (c00 >> 11) + (uint32_t)w10 * (c10 >> 11) +
                                              (uint32_t)w01 * (c01 >> 11) + (uint32_t)w11 * (c11 >> 11) + 32768u) >> 16;
                                uint32_t g = ((uint32_t)w00 * ((c00 >> 5) & 0x3Fu) + (uint32_t)w10 * ((c10 >> 5) & 0x3Fu) +
                                              (uint32_t)w01 * ((c01 >> 5) & 0x3Fu) + (uint32_t)w11 * ((c11 >> 5) & 0x3Fu) + 32768u) >> 16;
                                uint32_t b = ((uint32_t)w00 * (c00 & 0x1Fu) + (uint32_t)w10 * (c10 & 0x1Fu) +
                                              (uint32_t)w01 * (c01 & 0x1Fu) + (uint32_t)w11 * (c11 & 0x1Fu) + 32768u) >> 16;
                                row[px] = (uint16_t)((r << 11) | (g << 5) | b);
                            } else {
                                uint32_t wa00 = (uint32_t)w00 * a00;
                                uint32_t wa10 = (uint32_t)w10 * a10;
                                uint32_t wa01 = (uint32_t)w01 * a01;
                                uint32_t wa11 = (uint32_t)w11 * a11;
                                uint32_t wa_sum = wa00 + wa10 + wa01 + wa11;
                                if (wa_sum > 0u) {
                                    uint32_t r = (wa00 * (c00 >> 11) + wa10 * (c10 >> 11) +
                                                  wa01 * (c01 >> 11) + wa11 * (c11 >> 11) + (wa_sum >> 1)) / wa_sum;
                                    uint32_t g = (wa00 * ((c00 >> 5) & 0x3Fu) + wa10 * ((c10 >> 5) & 0x3Fu) +
                                                  wa01 * ((c01 >> 5) & 0x3Fu) + wa11 * ((c11 >> 5) & 0x3Fu) + (wa_sum >> 1)) / wa_sum;
                                    uint32_t b = (wa00 * (c00 & 0x1Fu) + wa10 * (c10 & 0x1Fu) +
                                                  wa01 * (c01 & 0x1Fu) + wa11 * (c11 & 0x1Fu) + (wa_sum >> 1)) / wa_sum;
                                    uint16_t src_px = (uint16_t)((r << 11) | (g << 5) | b);
                                    row[px] = mp_blend565(row[px], src_px, (uint8_t)a_out);
                                }
                            }
                        }
                    }
                }
            }
            u_q16 += dux_dx;
            v_q16 += duy_dx;
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void draw_control_strip(mp_canvas_t *fb, const radio_state_t *st, bool en)
{
    int sm_h = mp_font_line_height(MP_FONT_SM);
    bool is_playing = (st->snap.play_state == MP_RADIO_PLAYING ||
                       st->snap.play_state == MP_RADIO_BUFFERING ||
                       st->snap.play_state == MP_RADIO_CONNECTING);
    uint16_t btn_fg = mp_rgb565(0xEAE8E4u);

    /* Far-left pill (70, 440): 电台 / List */
    {
        bool p = (st->pressed_id == RAD_HIT_LIST_BTN);
        if (p) mp_gfx_fill_round_rect_a(fb, 32, 424, 76, 32, 16, RAD_C_ORANGE, 36);
        mp_font_draw_aligned(fb, MP_FONT_SM, 28, 440 - sm_h / 2, 84, MP_ALIGN_CENTER,
                             en ? "List" : "电台", p ? RAD_C_ORANGE : btn_fg, 255);
    }

    /* Prev button (171, 440) */
    {
        bool p = (st->pressed_id == RAD_HIT_PREV);
        if (p) mp_gfx_fill_round_rect_a(fb, 146, 424, 50, 32, 16, RAD_C_ORANGE, 36);
        draw_skip_icon(fb, 171.0f, 440.0f, false, p ? RAD_C_ORANGE : btn_fg);
    }

    /* Center round orange Play/Pause button (240, 440) */
    {
        bool p = (st->pressed_id == RAD_HIT_PLAY);
        if (p) mp_gfx_fill_circle(fb, 240.0f, 440.0f, 22.0f, mp_rgb565(0x140700u), 55);
        mp_icon_play_pause(fb, 240, 440, 24, MP_C_WHITE, is_playing);
    }

    /* Next button (309, 440) */
    {
        bool p = (st->pressed_id == RAD_HIT_NEXT);
        if (p) mp_gfx_fill_round_rect_a(fb, 284, 424, 50, 32, 16, RAD_C_ORANGE, 36);
        draw_skip_icon(fb, 309.0f, 440.0f, true, p ? RAD_C_ORANGE : btn_fg);
    }

    /* Far-right pill (410, 440): 波段 / Band */
    {
        bool p = (st->pressed_id == RAD_HIT_CITY_BTN);
        if (p) mp_gfx_fill_round_rect_a(fb, 372, 424, 76, 32, 16, RAD_C_ORANGE, 36);
        mp_font_draw_aligned(fb, MP_FONT_SM, 368, 440 - sm_h / 2, 84, MP_ALIGN_CENTER,
                             en ? "Band" : "波段", p ? RAD_C_ORANGE : btn_fg, 255);
    }
}

static void render_tuner(mp_ctx_t *ctx, radio_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_radio_station_t *list = (st->list_sub == 1u) ? st->favs : st->snap.stations;
    uint8_t cnt = (st->list_sub == 1u) ? st->fav_count : st->snap.count;
    const mp_radio_station_t *cur = (cnt > 0u) ? &list[mp_clampi(st->selected_idx, 0, (int)cnt - 1)] : NULL;
    bool is_fav = cur && radio_fav_find(st->favs, st->fav_count, cur->url) >= 0;
    int sm_h = mp_font_line_height(MP_FONT_SM);

    /* 1. Photorealistic PSRAM Chassis Blit (or clean dark fallback) */
    bool has_assets = (fb->width == RAD_ASSET_BG_W && fb->height == RAD_ASSET_BG_H &&
                       radio_assets_ensure(&st->assets));
    if (has_assets) {
        memcpy(fb->pixels, st->assets.bg_rgb565,
               (size_t)RAD_ASSET_BG_W * RAD_ASSET_BG_H * sizeof(uint16_t));
        mp_canvas_mark_dirty(fb, 0, 0, MP_LCD_W, MP_LCD_H);
    } else {
        draw_radio_chassis(fb, false);
        draw_tuner_fallback_chrome(fb);
    }

    /* 2. Top Bar (y=12..56) */
    bool back_p = (st->pressed_id == RAD_HIT_BACK);
    if (back_p) mp_gfx_fill_circle(fb, 44.0f, 34.0f, 17.0f, mp_rgb565(0x2A2D33u), 205);
    mp_icon_chevron_left(fb, 44, 34, 20, back_p ? RAD_C_ORANGE : mp_rgb565(0xE4E6EAu));

    char cap_lbl[48];
    if (st->list_sub == 1u) {
        snprintf(cap_lbl, sizeof(cap_lbl), "%s", en ? "Saved · Favs" : "收藏 · 频道");
    } else if (st->prefs.city_idx > 0u) {
        const char *cn = mp_radio_preset_city((unsigned)(st->prefs.city_idx - 1u), en, NULL);
        snprintf(cap_lbl, sizeof(cap_lbl), "%s · %s", cn ? cn : (en ? "City" : "城市"),
                 en ? "Local" : "推荐");
    } else if (st->prefs.cat == MP_RADIO_CAT_LOCAL) {
        snprintf(cap_lbl, sizeof(cap_lbl), "%s", en ? "Local · Top" : "本地 · 推荐");
    } else {
        snprintf(cap_lbl, sizeof(cap_lbl), "%s · %s", en ? "FM" : "电台",
                 mp_radio_cat_name(st->prefs.cat, en));
    }

    int tw = mp_font_measure(MP_FONT_SM, cap_lbl);
    int pw = mp_clampi(tw + 44, 140, 238);
    int px = 240 - pw / 2;
    int py = 16;
    bool cap_p = (st->pressed_id == RAD_HIT_CAPSULE);
    mp_gfx_fill_round_rect_a(fb, px, py, pw, 36, 18,
                             cap_p ? mp_rgb565(0x2C2F35u) : mp_rgb565(0x1F2125u), 228);
    mp_gfx_stroke_round_rect(fb, px, py, pw, 36, 18, 1,
                             cap_p ? RAD_C_ORANGE : mp_rgb565(0x4E525Au), cap_p ? 235 : 215);
    mp_gfx_hline(fb, px + 18, py, pw - 36,
                 cap_p ? mp_rgb565(0xFF8348u) : mp_rgb565(0x747A86u), 150);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, px + 13, py + (36 - sm_h) / 2, pw - 40,
                            MP_ALIGN_CENTER, cap_lbl, cap_p ? MP_C_WHITE : mp_rgb565(0xE8EAEFu));
    mp_gfx_fill_tri(fb, (float)(px + pw - 21), 32.0f, (float)(px + pw - 13), 32.0f,
                    (float)(px + pw - 17), 37.0f,
                    cap_p ? RAD_C_ORANGE : mp_rgb565(0xB8BEC8u), 235);

    bool fav_p = (st->pressed_id == RAD_HIT_FAV);
    if (fav_p) mp_gfx_fill_circle(fb, 434.0f, 34.0f, 17.0f, mp_rgb565(0x2A2D33u), 205);
    draw_heart(fb, 434.0f, 34.0f, is_fav, cur != NULL);

    /* 3. Warm-Ivory Backlit FM Glass Dial + Right Analog VU Meter */
    draw_dial_window(fb, st, list, cnt);
    draw_vu_meter(fb, st);

    /* 4. Middle Station Info Strip (y=188..238) */
    draw_station_readout(fb, st, cur, cnt, en);

    /* 5. Rotating 3D Knurled Aluminum Knob */
    if (has_assets) blit_knob_rotated(fb, &st->assets, st->dial_pos * 0.58f);
    if (st->pressed_id == RAD_HIT_KNOB || (st->dragging && st->drag_source == 2u)) {
        mp_gfx_stroke_circle(fb, (float)RAD_ASSET_KNOB_CX, (float)RAD_ASSET_KNOB_CY,
                             57.0f, 1.5f, RAD_C_ORANGE, 120);
    }

    /* 6. Bottom 5 Hardware Buttons (y=424..456, cy=440) */
    draw_control_strip(fb, st, en);
}

static void draw_radio_sub_chassis(mp_canvas_t *fb)
{
    /* Vintage brushed dark-charcoal metallic chassis + warm walnut side trim rails */
    mp_gfx_fill_vgrad_round_rect(fb, 0, 0, MP_LCD_W, MP_LCD_H, 0, 0x1E2024u, 0x121316u);
    for (int py = 0; py < MP_LCD_H; py += 3) {
        mp_gfx_hline(fb, 7, py, MP_LCD_W - 14,
                     (py & 1) ? mp_rgb565(0x2D3038u) : mp_rgb565(0x0B0C0Eu), 14u);
    }

    /* Left & right 6px warm walnut wood cabinet trim rails with dark inner groove */
    mp_gfx_fill_vgrad_round_rect(fb, 0, 0, 6, MP_LCD_H, 0, 0x54341Eu, 0x3E2514u);
    mp_gfx_vline(fb, 2, 0, MP_LCD_H, mp_rgb565(0x664228u), 145u);
    mp_gfx_vline(fb, 4, 0, MP_LCD_H, mp_rgb565(0x362012u), 115u);
    mp_gfx_vline(fb, 6, 0, MP_LCD_H, mp_rgb565(0x0E0A08u), 240u);
    mp_gfx_vline(fb, 7, 0, MP_LCD_H, mp_rgb565(0x2E3138u), 90u);

    mp_gfx_fill_vgrad_round_rect(fb, 474, 0, 6, MP_LCD_H, 0, 0x54341Eu, 0x3E2514u);
    mp_gfx_vline(fb, 477, 0, MP_LCD_H, mp_rgb565(0x664228u), 145u);
    mp_gfx_vline(fb, 475, 0, MP_LCD_H, mp_rgb565(0x362012u), 115u);
    mp_gfx_vline(fb, 473, 0, MP_LCD_H, mp_rgb565(0x0E0A08u), 240u);
    mp_gfx_vline(fb, 472, 0, MP_LCD_H, mp_rgb565(0x2E3138u), 90u);

    /* Recessed header divider hairline at y=52..53 */
    mp_gfx_hline(fb, 7, 52, MP_LCD_W - 14, mp_rgb565(0x3A3D44u), 210u);
    mp_gfx_hline(fb, 7, 53, MP_LCD_W - 14, mp_rgb565(0x0B0C0Eu), 230u);
    mp_canvas_mark_dirty(fb, 0, 0, MP_LCD_W, MP_LCD_H);
}

static void draw_keycap_chip(mp_canvas_t *fb, mp_box_t b, const char *label,
                             bool sel, bool pressed, int sm_h)
{
    mp_gfx_fill_round_rect_a(fb, b.x, b.y + 2, b.w, b.h, 14, mp_rgb565(0x07080Au), 110u);
    if (sel) {
        mp_gfx_fill_vgrad_round_rect(fb, b.x, b.y, b.w, b.h, 14,
                                     pressed ? 0xDF4808u : 0xFF5A12u,
                                     pressed ? 0xB83000u : 0xD83A00u);
        mp_gfx_hline(fb, b.x + 14, b.y + 1, b.w - 28, mp_rgb565(0xFF9B68u), 185u);
        mp_gfx_stroke_round_rect(fb, b.x, b.y, b.w, b.h, 14, 1, mp_rgb565(0xFF8348u), 230u);
        mp_gfx_fill_circle(fb, (float)(b.x + b.w - 11), (float)(b.y + 11), 4.2f,
                           mp_rgb565(0xFFE6D0u), 65u);
        mp_gfx_fill_circle(fb, (float)(b.x + b.w - 11), (float)(b.y + 11), 2.5f,
                           mp_rgb565(0xFFF6ECu), 255u);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, b.x, b.y, b.w, b.h, 14,
                                     pressed ? 0x333741u : 0x282B32u,
                                     pressed ? 0x24272Eu : 0x1B1D22u);
        mp_gfx_hline(fb, b.x + 14, b.y + 1, b.w - 28,
                     pressed ? mp_rgb565(0x747A88u) : mp_rgb565(0x4E535Fu), 175u);
        mp_gfx_stroke_round_rect(fb, b.x, b.y, b.w, b.h, 14, 1,
                                 pressed ? RAD_C_ORANGE : mp_rgb565(0x383C46u), 220u);
    }
    mp_font_draw_ellipsized(fb, MP_FONT_SM, b.x + 6, b.y + (b.h - sm_h) / 2, b.w - 12,
                            MP_ALIGN_CENTER, label, sel ? MP_C_WHITE : mp_rgb565(0xE6E4DFu));
}

static void render_list(mp_ctx_t *ctx, const radio_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    int sm_h = mp_font_line_height(MP_FONT_SM);
    int body_h = mp_font_line_height(MP_FONT_BODY);

    draw_radio_sub_chassis(fb);

    /* Top Bar (y=0..52, aligned with mp_compact_hit_back & mp_compact_hit_right) */
    mp_icon_chevron_left(fb, 36, 26, 20, mp_rgb565(0xF0ECE3u));
    const char *title = en ? "Stations" : "电台列表";
    int tw = mp_font_measure(MP_FONT_BODY, title);
    int tx = mp_clampi(240 - tw / 2, 72, 356 - tw);
    mp_font_draw_ellipsized(fb, MP_FONT_BODY, tx, 26 - body_h / 2,
                            mp_clampi(356 - tx, 80, 260), MP_ALIGN_LEFT,
                            title, mp_rgb565(0xF2EDE2u));

    bool ref_p = (st->pressed_id == RAD_HIT_REFRESH);
    if (ref_p) {
        mp_gfx_fill_vgrad_round_rect(fb, 366, 11, 88, 30, 15, 0xFF5A12u, 0xD83A00u);
        mp_gfx_stroke_round_rect(fb, 366, 11, 88, 30, 15, 1, mp_rgb565(0xFF8C5Au), 230u);
    } else {
        mp_gfx_fill_round_rect(fb, 366, 11, 88, 30, 15, mp_rgb565(0x22252Bu));
        mp_gfx_stroke_round_rect(fb, 366, 11, 88, 30, 15, 1, mp_rgb565(0x4A4E58u), 215u);
        mp_gfx_hline(fb, 381, 11, 58, mp_rgb565(0x6C717Eu), 140u);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 368, 11 + (30 - sm_h) / 2, 84, MP_ALIGN_CENTER,
                         en ? "Refresh" : "刷新", ref_p ? MP_C_WHITE : RAD_C_ORANGE, 255);

    const mp_radio_station_t *list = (st->list_sub == 1u) ? st->favs : st->snap.stations;
    uint8_t cnt = (st->list_sub == 1u) ? st->fav_count : st->snap.count;

    mp_canvas_set_clip(fb, 12, RAD_LIST_VIEW_TOP, 456, RAD_LIST_VIEW_H);
    if (cnt == 0u) {
        mp_gfx_fill_round_rect_a(fb, 28, 132, 424, 180, 18, mp_rgb565(0x090A0Cu), 120u);
        mp_gfx_fill_vgrad_round_rect(fb, 28, 132, 424, 180, 18, 0x24272Eu, 0x181A1Fu);
        mp_gfx_hline(fb, 46, 133, 388, mp_rgb565(0x4E535Fu), 150u);
        mp_gfx_stroke_round_rect(fb, 28, 132, 424, 180, 18, 1, mp_rgb565(0x383C46u), 220u);

        /* Warm-ivory mini FM dial motif */
        mp_gfx_fill_vgrad_round_rect(fb, 212, 152, 56, 28, 8, 0xEDE4D3u, 0xD8CCB6u);
        mp_gfx_stroke_round_rect(fb, 212, 152, 56, 28, 8, 1, mp_rgb565(0x584E40u), 220u);
        mp_gfx_hline(fb, 218, 169, 44, mp_rgb565(0x473E34u), 180u);
        for (int tx_m = 222; tx_m <= 258; tx_m += 6) {
            mp_gfx_vline(fb, tx_m, (tx_m % 12 == 0) ? 161 : 164, (tx_m % 12 == 0) ? 8 : 5,
                         mp_rgb565(0x3B3228u), 205u);
        }
        mp_gfx_line(fb, 240.0f, 155.0f, 240.0f, 177.0f, 2.0f, mp_rgb565(0xE83B12u), 255);

        const char *e_title = (st->list_sub == 1u)
                                  ? (en ? "No Saved Stations" : "尚未收藏任何电台")
                                  : (st->snap.cat_state == MP_RADIO_CAT_LOADING
                                         ? (en ? "Fetching Directory..." : "正在加载电台目录...")
                                         : (st->snap.cat_state == MP_RADIO_CAT_OFFLINE
                                                ? (en ? "Wi-Fi Disconnected" : "网络未连接")
                                                : (en ? "No Stations Found" : "当前波段暂无电台")));
        const char *e_sub = (st->list_sub == 1u)
                                ? (en ? "Tap heart in Tuner to save" : "在收听页面点右上角爱心即可收藏")
                                : (en ? "Tap Refresh or switch band" : "可点右上角刷新或返回切换波段");
        mp_font_draw_ellipsized(fb, MP_FONT_BODY, 44, 198, 392, MP_ALIGN_CENTER,
                                e_title, mp_rgb565(0xF4F2EEu));
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 44, 238, 392, MP_ALIGN_CENTER,
                                e_sub, mp_rgb565(0x9AA0AAu));
    } else {
        for (int i = 0; i < (int)cnt; ++i) {
            int ry = RAD_LIST_TOP + i * RAD_LIST_ROW_PITCH - st->list_scroll;
            if (ry + RAD_LIST_ROW_H < RAD_LIST_VIEW_TOP || ry > RAD_LIST_VIEW_BOT) continue;

            bool active = (st->snap.playing_url[0] && strcmp(st->snap.playing_url, list[i].url) == 0);
            bool pressed = (st->pressed_id == (int8_t)(RAD_HIT_ROW_BASE + i));
            bool fav = radio_fav_find(st->favs, st->fav_count, list[i].url) >= 0;

            mp_gfx_fill_round_rect_a(fb, 20, ry + 2, 438, RAD_LIST_ROW_H, 16,
                                     mp_rgb565(0x08090Bu), 115u);
            if (pressed) {
                mp_gfx_fill_vgrad_round_rect(fb, 20, ry, 438, RAD_LIST_ROW_H, 16, 0x2D3139u, 0x22252Cu);
            } else if (active) {
                mp_gfx_fill_vgrad_round_rect(fb, 20, ry, 438, RAD_LIST_ROW_H, 16, 0x2C1910u, 0x1C110Cu);
            } else {
                mp_gfx_fill_vgrad_round_rect(fb, 20, ry, 438, RAD_LIST_ROW_H, 16, 0x22252Bu, 0x181A1Eu);
            }
            mp_gfx_hline(fb, 36, ry + 1, 406,
                         active ? mp_rgb565(0x783C1Eu)
                                : (pressed ? mp_rgb565(0x5A606Du) : mp_rgb565(0x3E434Eu)),
                         160u);
            uint16_t row_bd = active ? RAD_C_ORANGE
                                     : (pressed ? mp_rgb565(0x6C7280u) : mp_rgb565(0x363A42u));
            mp_gfx_stroke_round_rect(fb, 20, ry, 438, RAD_LIST_ROW_H, 16, 1,
                                     row_bd, active ? 250u : 205u);

            /* Left signature warm-ivory backlit frequency tile / glowing orange equalizer */
            if (active) {
                mp_gfx_fill_vgrad_round_rect(fb, 30, ry + 12, 58, 48, 11, 0xFF5A12u, 0xD83A00u);
                mp_gfx_hline(fb, 41, ry + 13, 36, mp_rgb565(0xFF9C6Eu), 175u);
                mp_gfx_stroke_round_rect(fb, 30, ry + 12, 58, 48, 11, 1,
                                         mp_rgb565(0xFF8348u), 210u);
            } else {
                mp_gfx_fill_vgrad_round_rect(fb, 30, ry + 12, 58, 48, 11, 0xEDE4D3u, 0xD8CCB6u);
                mp_gfx_hline(fb, 41, ry + 13, 36, mp_rgb565(0xFAF4E8u), 130u);
                mp_gfx_stroke_round_rect(fb, 30, ry + 12, 58, 48, 11, 1,
                                         mp_rgb565(0x584E40u), 220u);
            }

            bool eq_live = active && (st->snap.play_state == MP_RADIO_PLAYING ||
                                      st->snap.play_state == MP_RADIO_BUFFERING);
            if (eq_live) {
                for (int b = 0; b < 3; ++b) {
                    float wv = 0.45f + 0.55f * mp_sinf(st->anim_phase * 5.8f + (float)b * 1.45f);
                    int bh = mp_clampi((int)(10.0f + wv * 16.0f), 8, 26);
                    mp_gfx_fill_round_rect(fb, 44 + b * 11, ry + 48 - bh, 6, bh, 2, MP_C_WHITE);
                }
            } else {
                int mhz10 = (int)(rad_station_mhz(i, cnt) * 10.0f + 0.5f);
                char fq[10];
                snprintf(fq, sizeof(fq), "%d.%d", mhz10 / 10, mhz10 % 10);
                mp_font_draw_aligned(fb, MP_FONT_SM, 32, ry + 12 + (48 - sm_h) / 2, 54,
                                     MP_ALIGN_CENTER, fq,
                                     active ? MP_C_WHITE : mp_rgb565(0x2B241Cu), 255);
            }

            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 100, ry + 12 + (28 - body_h) / 2, 264,
                                    MP_ALIGN_LEFT, list[i].name,
                                    active ? MP_C_WHITE : mp_rgb565(0xF4F2EEu));
            const char *sub_loc = list[i].city[0] ? list[i].city
                                                  : (st->list_sub == 1u ? (en ? "Favorite" : "已收藏")
                                                                        : mp_radio_cat_name(st->prefs.cat, en));
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 100, ry + 42, 264, MP_ALIGN_LEFT,
                                    sub_loc, mp_rgb565(0x9AA0AAu));

            char br[12];
            if (list[i].bitrate > 0u) snprintf(br, sizeof(br), "%uk", (unsigned)list[i].bitrate);
            else snprintf(br, sizeof(br), "MP3");
            int bw = mp_clampi(mp_font_measure(MP_FONT_SM, br) + 14, 44, 66);
            int bx = 446 - bw;
            mp_gfx_fill_round_rect(fb, bx, ry + 12, bw, 22, 11,
                                   active ? mp_rgb565(0x3D1E10u) : mp_rgb565(0x16181Cu));
            mp_gfx_stroke_round_rect(fb, bx, ry + 12, bw, 22, 11, 1,
                                     active ? mp_rgb565(0x9E4218u) : mp_rgb565(0x32363Eu), 195u);
            mp_font_draw_aligned(fb, MP_FONT_SM, bx, ry + 12 + (22 - sm_h) / 2, bw, MP_ALIGN_CENTER,
                                 br, active ? RAD_C_ORANGE : mp_rgb565(0xA8AEB8u), 255);

            if (active) {
                const char *tag = (st->snap.play_state == MP_RADIO_PAUSED) ? (en ? "PAUSED" : "暂停")
                                                                           : (en ? "LIVE" : "播放中");
                int tag_w = mp_font_measure(MP_FONT_SM, tag);
                if (st->snap.play_state != MP_RADIO_PAUSED) {
                    float dx = (float)(446 - tag_w - 8);
                    mp_gfx_fill_circle(fb, dx, (float)(ry + 50), 4.2f, RAD_C_ORANGE, 75u);
                    mp_gfx_fill_circle(fb, dx, (float)(ry + 50), 2.5f, RAD_C_ORANGE, 255u);
                }
                mp_font_draw_aligned(fb, MP_FONT_SM, 372, ry + 42, 74, MP_ALIGN_RIGHT,
                                     tag, RAD_C_ORANGE, 255);
            } else if (fav) {
                draw_heart(fb, 437.0f, (float)(ry + 50), true, true);
            }
        }
    }
    mp_canvas_reset_clip(fb);

    /* Smooth 22px bottom fade scrim above dock so scrolling items never hard-slice text */
    for (int fy = 0; fy < 22; ++fy) {
        uint8_t fa = (uint8_t)((fy * 238) / 21);
        mp_gfx_hline(fb, 12, 404 + fy, 448, mp_rgb565(0x131417u), fa);
    }

    /* 4px right scrollbar (x=461, clear of right walnut wood trim rail) */
    int max_s = rad_list_max_scroll(cnt);
    if (max_s > 0) {
        int track_y = 62;
        int track_h = 354;
        int ch = RAD_LIST_VIEW_H + max_s;
        int thumb_h = mp_clampi((track_h * RAD_LIST_VIEW_H) / ch, 36, track_h);
        int thumb_y = track_y + ((track_h - thumb_h) * st->list_scroll) / max_s;
        mp_gfx_fill_round_rect(fb, 461, track_y, 4, track_h, 2, mp_rgb565(0x1E2026u));
        mp_gfx_fill_round_rect(fb, 461, thumb_y, 4, thumb_h, 2,
                               st->list_dragging ? RAD_C_ORANGE : mp_rgb565(0x636875u));
    }

    /* Recessed bottom sub-tab dock (y=426..464, safely inside R60 bezel curve) */
    mp_gfx_fill_round_rect(fb, 32, 426, 416, 38, 19, mp_rgb565(0x121316u));
    mp_gfx_hline(fb, 51, 427, 378, mp_rgb565(0x090A0Cu), 160u);
    mp_gfx_stroke_round_rect(fb, 32, 426, 416, 38, 19, 1, mp_rgb565(0x32363Eu), 215u);

    int pill_x = (st->list_sub == 0u) ? 36 : 242;
    mp_gfx_fill_vgrad_round_rect(fb, pill_x, 429, 202, 32, 16, 0xFF5610u, 0xDC3A00u);
    mp_gfx_hline(fb, pill_x + 16, 430, 170, mp_rgb565(0xFF9868u), 160u);
    mp_gfx_stroke_round_rect(fb, pill_x, 429, 202, 32, 16, 1, mp_rgb565(0xFF7D45u), 195u);

    char t0[24], t1[24];
    snprintf(t0, sizeof(t0), "%s (%u)", en ? "Channels" : "当前频道", (unsigned)st->snap.count);
    snprintf(t1, sizeof(t1), "%s (%u)", en ? "Saved" : "我的收藏", (unsigned)st->fav_count);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 42, 429 + (32 - sm_h) / 2, 190, MP_ALIGN_CENTER,
                            t0, (st->list_sub == 0u) ? MP_C_WHITE : mp_rgb565(0x9BA1ABu));
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 248, 429 + (32 - sm_h) / 2, 190, MP_ALIGN_CENTER,
                            t1, (st->list_sub == 1u) ? MP_C_WHITE : mp_rgb565(0x9BA1ABu));
}

static void render_city(mp_ctx_t *ctx, const radio_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    int sm_h = mp_font_line_height(MP_FONT_SM);
    int body_h = mp_font_line_height(MP_FONT_BODY);

    draw_radio_sub_chassis(fb);

    /* Top Bar (y=0..52, aligned with mp_compact_hit_back & mp_compact_hit_right) */
    mp_icon_chevron_left(fb, 36, 26, 20, mp_rgb565(0xF0ECE3u));
    const char *title = en ? "City & Genre" : "选择城市与流派";
    int tw = mp_font_measure(MP_FONT_BODY, title);
    int tx = mp_clampi(240 - tw / 2, 68, 344 - tw);
    mp_font_draw_ellipsized(fb, MP_FONT_BODY, tx, 26 - body_h / 2,
                            mp_clampi(344 - tx, 80, 276), MP_ALIGN_LEFT,
                            title, mp_rgb565(0xF2EDE2u));

    bool auto_active = (st->prefs.city_idx == 0u && st->prefs.cat == MP_RADIO_CAT_LOCAL);
    bool auto_p = (st->pressed_id == RAD_HIT_AUTO_CITY);
    if (auto_active) {
        mp_gfx_fill_vgrad_round_rect(fb, 352, 13, 96, 30, 15,
                                     auto_p ? 0xE04808u : 0xFF5810u,
                                     auto_p ? 0xB83200u : 0xD83A00u);
        mp_gfx_hline(fb, 367, 14, 66, mp_rgb565(0xFF9868u), 165u);
        mp_gfx_stroke_round_rect(fb, 352, 13, 96, 30, 15, 1, mp_rgb565(0xFF8348u), 225u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 356, 13 + (30 - sm_h) / 2, 88, MP_ALIGN_CENTER,
                             en ? "Auto Geo" : "自动定位", MP_C_WHITE, 255);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, 352, 13, 96, 30, 15,
                                     auto_p ? 0x2C3038u : 0x22252Bu,
                                     auto_p ? 0x202329u : 0x181A1Eu);
        mp_gfx_stroke_round_rect(fb, 352, 13, 96, 30, 15, 1,
                                 auto_p ? RAD_C_ORANGE : mp_rgb565(0x484C56u), 215u);
        mp_gfx_fill_circle(fb, 364.0f, 28.0f, 2.6f, RAD_C_ORANGE, 225u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 370, 13 + (30 - sm_h) / 2, 74, MP_ALIGN_CENTER,
                             en ? "Auto Geo" : "自动定位",
                             auto_p ? RAD_C_ORANGE : mp_rgb565(0xE8EAEFu), 255);
    }

    /* Section 1: Genres (2x4 3D beveled hardware keycap chips) */
    const char *sec_g = en ? "GENRES" : "风格流派";
    int gw = mp_font_measure(MP_FONT_SM, sec_g);
    mp_font_draw(fb, MP_FONT_SM, 22, 64, sec_g, mp_rgb565(0xC8B89Eu), 255);
    int gx = 22 + gw + 12;
    if (gx < 456) {
        mp_gfx_hline(fb, gx, 73, 456 - gx, mp_rgb565(0x0B0C0Eu), 215u);
        mp_gfx_hline(fb, gx, 74, 456 - gx, mp_rgb565(0x3A3D44u), 185u);
    }
    for (int i = 0; i < (int)MP_RADIO_CAT_COUNT; ++i) {
        bool sel = (st->prefs.city_idx == 0u && st->prefs.cat == (uint8_t)i);
        bool pressed = (st->pressed_id == (int8_t)(RAD_HIT_CAT_BASE + i));
        draw_keycap_chip(fb, rad_box_cat_chip(i), mp_radio_cat_name((uint8_t)i, en),
                         sel, pressed, sm_h);
    }

    /* Section 2: Preset Cities (2x4 3D beveled hardware keycap chips) */
    const char *sec_c = en ? "POPULAR CITIES" : "热门城市";
    int cw = mp_font_measure(MP_FONT_SM, sec_c);
    mp_font_draw(fb, MP_FONT_SM, 22, 244, sec_c, mp_rgb565(0xC8B89Eu), 255);
    int cx = 22 + cw + 12;
    if (cx < 456) {
        mp_gfx_hline(fb, cx, 253, 456 - cx, mp_rgb565(0x0B0C0Eu), 215u);
        mp_gfx_hline(fb, cx, 254, 456 - cx, mp_rgb565(0x3A3D44u), 185u);
    }
    unsigned ccnt = mp_radio_preset_city_count();
    for (unsigned i = 0u; i < ccnt && i < 8u; ++i) {
        bool sel = (st->prefs.city_idx == (uint8_t)(i + 1u));
        bool pressed = (st->pressed_id == (int8_t)(RAD_HIT_CITY_BASE + (int)i));
        draw_keycap_chip(fb, rad_box_city_chip((int)i), mp_radio_preset_city(i, en, NULL),
                         sel, pressed, sm_h);
    }

    mp_font_draw_ellipsized(fb, MP_FONT_SM, 48, 424, 384, MP_ALIGN_CENTER,
                            en ? "Tap a chip to tune · Auto Geo tracks city" : "点选流派或城市立即同步电台列表",
                            mp_rgb565(0x7E848Eu));
}

void radio_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    radio_state_t *st = (radio_state_t *)state;
    if (!st || !fb) return;
    if (st->tab == RADIO_TAB_TUNER) render_tuner(ctx, st, fb);
    else if (st->tab == RADIO_TAB_LIST) render_list(ctx, st, fb);
    else render_city(ctx, st, fb);
}
