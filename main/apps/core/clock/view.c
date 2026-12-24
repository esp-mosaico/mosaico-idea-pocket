// SPDX-License-Identifier: Apache-2.0
#include "clock_private.h"
#include "mp_theme.h"
#include "mp_tz.h"

#include <stdio.h>
#include <string.h>

#define CLK_C_INK           MP_C_TEXT                    /* #FCFCFF */
#define CLK_C_SEC           MP_C_TEXT_SEC                /* #91919B */
#define CLK_C_QUIET         MP_C_TEXT_SEC
#define CLK_C_MUTED         mp_rgb565(0x4A4D56u)         /* inactive dial ticks */
#define CLK_C_RULE          mp_rgb565(0x222428u)         /* 1px crisp hairline */
#define CLK_C_RULE_SUB      mp_rgb565(0x1A1C21u)         /* subtle inner rule */
#define CLK_C_PLATE_TOP     mp_rgb565(0x16181Du)         /* upper split-flap leaf */
#define CLK_C_PLATE_BOT     mp_rgb565(0x111216u)         /* lower split-flap leaf */
#define CLK_C_PLATE_BD      mp_rgb565(0x262931u)         /* machined plate bezel */
#define CLK_C_PLATE_HL      mp_rgb565(0x2E313Au)         /* fold crease highlight */
#define CLK_C_DIAL_TRACK    mp_rgb565(0x191B21u)         /* rotary groove track */
#define CLK_C_NIGHT_DIAL    mp_rgb565(0x0C0D11u)         /* night mini-clock face */
#define CLK_C_DAY_DIAL      mp_rgb565(0x1A1C22u)         /* day mini-clock face */

/* ============================================================================
 * Split-Flap Mechanical Digit Plate Renderer (Braun AB30 / B-Fans Aesthetic)
 * ============================================================================ */
static void draw_split_flap_plate(mp_canvas_t *fb, int x, int y, int w, int h,
                                  uint8_t prev_val, uint8_t cur_val,
                                  uint16_t flip_ms, int8_t flash_dir,
                                  bool alarm_on, bool right_hinge_mark)
{
    const int hinge_y = y + h / 2;
    const int half_h = h / 2;

    /* Outer chamfered matte plate housing */
    mp_gfx_fill_round_rect(fb, x, y, w, h, 10, CLK_C_PLATE_BOT);
    /* Upper leaf slightly brighter to model overhead matte reflection */
    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, x, y, w, half_h);
    mp_gfx_fill_round_rect(fb, x, y, w, h, 10, CLK_C_PLATE_TOP);
    fb->clip = saved;

    mp_gfx_stroke_round_rect(fb, x, y, w, h, 10, 1, CLK_C_PLATE_BD, 255u);
    mp_gfx_hline(fb, x + 10, y + 1, w - 20, CLK_C_PLATE_HL, 130u);

    /* Subtle etched upward/downward micro arrows at top & bottom center */
    const float cx = (float)(x + w / 2);
    uint16_t up_col = (flip_ms > 0u && flash_dir > 0) ? MP_C_ORANGE : CLK_C_MUTED;
    uint16_t dn_col = (flip_ms > 0u && flash_dir < 0) ? MP_C_ORANGE : CLK_C_MUTED;
    mp_gfx_fill_tri(fb, cx, (float)(y + 10), cx - 6.0f, (float)(y + 17), cx + 6.0f, (float)(y + 17),
                    up_col, 230u);
    mp_gfx_fill_tri(fb, cx, (float)(y + h - 10), cx - 6.0f, (float)(y + h - 17), cx + 6.0f, (float)(y + h - 17),
                    dn_col, 230u);

    char cur_s[8];
    char prev_s[8];
    snprintf(cur_s, sizeof(cur_s), "%02u", (unsigned)cur_val);
    snprintf(prev_s, sizeof(prev_s), "%02u", (unsigned)prev_val);

    /* MP_FONT_DISP_80 visual ink spans dy+15..dy+72 (center dy+43.5); align to hinge_y */
    const int draw_y = hinge_y - 44;
    uint16_t ink_top = alarm_on ? CLK_C_INK : mp_rgb565(0xB8BCC6u);
    uint16_t ink_bot = alarm_on ? mp_rgb565(0xE8EAF0u) : mp_rgb565(0x9FA3AEu);

    if (flip_ms == 0u || flip_ms >= CLK_FLIP_DUR_MS) {
        /* Static upper + lower halves */
        mp_canvas_set_clip(fb, x + 4, y + 20, w - 8, hinge_y - (y + 20));
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_top, 255u);
        mp_canvas_set_clip(fb, x + 4, hinge_y, w - 8, (y + h - 20) - hinge_y);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_bot, 255u);
        fb->clip = saved;
    } else {
        float t = (float)flip_ms / (float)CLK_FLIP_DUR_MS;
        /* Underlying revealed new upper half + outgoing old lower half */
        mp_canvas_set_clip(fb, x + 4, y + 20, w - 8, hinge_y - (y + 20));
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_top, 215u);
        mp_canvas_set_clip(fb, x + 4, hinge_y, w - 8, (y + h - 20) - hinge_y);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, prev_s, ink_bot, 215u);
        fb->clip = saved;

        /* 3D mechanical cosine fold leaf sweeping across center hinge */
        if (t < 0.5f) {
            float u = t * 2.0f;
            int fh = mp_ifloorf((float)(half_h - 14) * mp_cosf(u * CLK_HALF_PI_F));
            if (fh > 2) {
                mp_gfx_fill_rect(fb, x + 2, hinge_y - fh, w - 4, fh, CLK_C_PLATE_TOP);
                mp_canvas_set_clip(fb, x + 4, hinge_y - fh, w - 8, fh);
                uint8_t a = (uint8_t)mp_clampi(255 - (int)(u * 110.0f), 100, 255);
                mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, prev_s, ink_top, a);
                fb->clip = saved;
                mp_gfx_hline(fb, x + 2, hinge_y - fh, w - 4, CLK_C_PLATE_HL, 160u);
            }
        } else {
            float u = (t - 0.5f) * 2.0f;
            int fh = mp_ifloorf((float)(half_h - 14) * mp_sinf(u * CLK_HALF_PI_F));
            if (fh > 2) {
                mp_gfx_fill_rect(fb, x + 2, hinge_y, w - 4, fh, CLK_C_PLATE_BOT);
                mp_canvas_set_clip(fb, x + 4, hinge_y, w - 8, fh);
                uint8_t a = (uint8_t)mp_clampi(145 + (int)(u * 110.0f), 120, 255);
                mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_bot, a);
                fb->clip = saved;
                mp_gfx_hline(fb, x + 2, hinge_y + fh - 1, w - 4, CLK_C_PLATE_HL, 150u);
            }
        }
    }

    /* Crisp 2px center fold crease + 1px bottom-leaf edge specular highlight */
    mp_gfx_fill_rect(fb, x + 1, hinge_y - 1, w - 2, 2, MP_C_BG);
    mp_gfx_hline(fb, x + 2, hinge_y + 1, w - 4, CLK_C_PLATE_HL, 145u);

    /* Machined left & right hinge axle cutouts */
    mp_gfx_fill_rect(fb, x + 2, hinge_y - 6, 4, 12, MP_C_BG);
    mp_gfx_fill_rect(fb, x + w - 6, hinge_y - 6, 4, 12, MP_C_BG);
    mp_gfx_fill_rect(fb, x + 3, hinge_y - 4, 2, 8, CLK_C_PLATE_BD);
    mp_gfx_fill_rect(fb, x + w - 5, hinge_y - 4, 2, 8, CLK_C_PLATE_BD);

    /* Signature #FF4C01 right hinge marker echoing B-Fans Braun split-flap */
    if (right_hinge_mark) {
        mp_gfx_fill_round_rect(fb, x + w + 4, hinge_y - 2, 10, 4, 1,
                               alarm_on ? MP_C_ORANGE : mp_rgb565(0x892C07u));
    }
}

/* Mini live analog instrument dial for World Clock rows */
static void draw_mini_world_dial(mp_canvas_t *fb, int cx, int cy, int r, int hour, int minute, bool day)
{
    float fcx = (float)cx;
    float fcy = (float)cy;
    float fr = (float)r;
    mp_gfx_fill_circle(fb, fcx, fcy, fr, day ? CLK_C_DAY_DIAL : CLK_C_NIGHT_DIAL, 255u);
    mp_gfx_stroke_circle(fb, fcx, fcy, fr, 1.2f,
                         day ? mp_rgb565(0x464A54u) : mp_rgb565(0x282B34u), 255u);

    /* 4 cardinal index pips (12 o'clock pip orange during day, silver at night) */
    for (int i = 0; i < 4; ++i) {
        float ang = ((float)i * 90.0f - 90.0f) * (CLK_PI_F / 180.0f);
        float ca = mp_cosf(ang), sa = mp_sinf(ang);
        uint16_t ic = (i == 0) ? (day ? MP_C_ORANGE : CLK_C_SEC) : CLK_C_MUTED;
        mp_gfx_line(fb, fcx + ca * (fr - 4.0f), fcy + sa * (fr - 4.0f),
                    fcx + ca * (fr - 1.5f), fcy + sa * (fr - 1.5f),
                    1.5f, ic, 240u);
    }

    float hr_deg = (float)(hour % 12) * 30.0f + (float)minute * 0.5f;
    float min_deg = (float)minute * 6.0f;
    float hr_rad = (hr_deg - 90.0f) * (CLK_PI_F / 180.0f);
    float min_rad = (min_deg - 90.0f) * (CLK_PI_F / 180.0f);

    uint16_t hand_col = day ? CLK_C_INK : mp_rgb565(0x9A9EA8u);
    mp_gfx_line(fb, fcx, fcy, fcx + mp_cosf(hr_rad) * (fr * 0.50f),
                fcy + mp_sinf(hr_rad) * (fr * 0.50f), 2.2f, hand_col, 255u);
    mp_gfx_line(fb, fcx, fcy, fcx + mp_cosf(min_rad) * (fr * 0.72f),
                fcy + mp_sinf(min_rad) * (fr * 0.72f), 1.5f, day ? MP_C_ORANGE : hand_col, 255u);
    mp_gfx_fill_circle(fb, fcx, fcy, 2.0f, day ? MP_C_ORANGE : CLK_C_SEC, 255u);
}

/* ============================================================================
 * Tab Renderers
 * ============================================================================ */
static void draw_now(const mp_ctx_t *ctx, mp_canvas_t *fb)
{
    const mp_sensors_t *s = ctx->sensors;
    char now_buf[32];
    snprintf(now_buf, sizeof(now_buf), ctx->lang_en ? "NOW %02u:%02u:%02u" : "当前 %02u:%02u:%02u",
             s ? s->hour % 24u : 10u, s ? s->minute % 60u : 9u, s ? s->second % 60u : 0u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 290, 389, 162, MP_ALIGN_RIGHT, now_buf, CLK_C_SEC, 255u);
}

static void render_tab_alarm(const mp_ctx_t *ctx, const clock_state_t *st, mp_canvas_t *fb)
{
    const mp_store_t *cfg = ctx->store;
    if (!cfg) return;
    const mp_sensors_t *s = ctx->sensors;
    uint8_t s_hr = s ? (s->hour % 24u) : 10u;
    uint8_t s_min = s ? (s->minute % 60u) : 9u;
    uint8_t sel_idx = (uint8_t)(st->sel_alarm & 1u);
    const mp_alarm_cfg_t *al = &cfg->alarms[sel_idx];
    bool en = ctx->lang_en;
    bool on = (al->enabled != 0u);

    char header[48];
    snprintf(header, sizeof(header), en ? "Alarm %u · %s" : "闹钟 %u · %s",
             (unsigned)(sel_idx + 1u), repeat_mask_label(al->repeat_mask, en));
    mp_font_draw_aligned(fb, MP_FONT_BODY, clk_repeat.x, clk_repeat.y + 17, clk_repeat.w,
                         MP_ALIGN_LEFT, header, on ? CLK_C_INK : CLK_C_SEC, 255u);
    mp_ui_toggle(fb, clk_alarm_switch.x + (clk_alarm_switch.w - 110) / 2,
                 clk_alarm_switch.y + (clk_alarm_switch.h - 48) / 2, on);

    draw_split_flap_plate(fb, FLAP_HR_X, FLAP_Y, FLAP_W, FLAP_H,
                          st->prev_hour % 24u, al->hour % 24u, st->flip_hr_ms, st->flash_hr_dir,
                          on, false);
    draw_split_flap_plate(fb, FLAP_MIN_X, FLAP_Y, FLAP_W, FLAP_H,
                          st->prev_min % 60u, al->minute % 60u, st->flip_min_ms, st->flash_min_dir,
                          on, true);

    /* Center twin colon pips (vivid #FF4C01 when ON, calm mechanical slate when OFF) */
    uint16_t colon_col = on ? MP_C_ORANGE : CLK_C_MUTED;
    mp_gfx_fill_round_rect(fb, 236, FLAP_HINGE_Y - 22, 8, 8, 2, colon_col);
    mp_gfx_fill_round_rect(fb, 236, FLAP_HINGE_Y + 14, 8, 8, 2, colon_col);

    mp_gfx_fill_rect(fb, 24, clk_alarm_row(0).y, 432, 1, CLK_C_RULE);
    for (int i = 0; i < 2; ++i) {
        mp_box_t row = clk_alarm_row(i);
        int ry = row.y;
        bool sel = (sel_idx == (uint8_t)i);
        bool row_on = (cfg->alarms[i].enabled != 0u);

        if (sel) {
            /* Signature 3px Braun #FF4C01 vertical left rail */
            mp_gfx_fill_rect(fb, 24, ry + 11, 3, 30, MP_C_ORANGE);
        }

        char row_lbl[32];
        snprintf(row_lbl, sizeof(row_lbl), en ? "Alarm %d" : "闹钟 %d", i + 1);
        mp_font_draw(fb, MP_FONT_BODY, 38, ry + 11, row_lbl,
                     sel ? CLK_C_INK : CLK_C_SEC, 255u);

        char row_tm[32];
        snprintf(row_tm, sizeof(row_tm), "%02u:%02u",
                 (unsigned)(cfg->alarms[i].hour % 24u), (unsigned)(cfg->alarms[i].minute % 60u));
        mp_font_draw(fb, MP_TYPE_LABEL, 146, ry + 12, row_tm,
                     row_on ? CLK_C_INK : (sel ? MP_C_TEXT_TER : CLK_C_QUIET), 255u);

        mp_font_draw(fb, MP_FONT_SM, 256, ry + 15,
                     repeat_mask_label(cfg->alarms[i].repeat_mask, en),
                     CLK_C_QUIET, 255u);

        /* Right compact Braun dot + ON/OFF indicator */
        int dx = en ? 376 : 390;
        int dcy = ry + 26;
        if (row_on) {
            mp_gfx_fill_circle(fb, (float)dx, (float)dcy, 5.0f, MP_C_ORANGE, 255u);
            mp_font_draw(fb, MP_FONT_SM, dx + 13, ry + 15, en ? "ON" : "开", CLK_C_INK, 255u);
        } else {
            mp_gfx_stroke_circle(fb, (float)dx, (float)dcy, 4.5f, 1.5f, CLK_C_QUIET, 255u);
            mp_font_draw(fb, MP_FONT_SM, dx + 13, ry + 15, en ? "OFF" : "关", CLK_C_QUIET, 255u);
        }

        mp_gfx_fill_rect(fb, 24, ry + row.h, row.w, 1, CLK_C_RULE);
    }

    /* 4. Next Alarm & Live Clock Industrial Status Line (y=382..420) */
    int soonest_idx = -1;
    int soonest_diff = 7 * 24 * 60 + 1;
    int now_min = (int)s_hr * 60 + (int)s_min;
    for (int i = 0; i < 2; ++i) {
        if (!cfg->alarms[i].enabled) continue;
        int am = (int)(cfg->alarms[i].hour % 24u) * 60 + (int)(cfg->alarms[i].minute % 60u);
        int diff = am - now_min;
        int offset = diff <= 0 ? 1 : 0;
        uint8_t repeat = cfg->alarms[i].repeat_mask & 0x7fu;
        if (s && repeat) {
            while (!(repeat & (1u << ((s->weekday + offset) % 7)))) ++offset;
        }
        diff += offset * 24 * 60;
        if (diff < soonest_diff) {
            soonest_diff = diff;
            soonest_idx = i;
        }
    }

    char next_buf[48];
    if (soonest_idx >= 0) {
        mp_gfx_fill_circle(fb, 33.0f, 400.0f, 4.0f, MP_C_ORANGE, 255u);
        snprintf(next_buf, sizeof(next_buf),
                 en ? "Next %02u:%02u · %s" : "下次提醒 %02u:%02u · %s",
                 (unsigned)(cfg->alarms[soonest_idx].hour % 24u),
                 (unsigned)(cfg->alarms[soonest_idx].minute % 60u),
                 repeat_mask_label(cfg->alarms[soonest_idx].repeat_mask, en));
        mp_font_draw_aligned(fb, MP_FONT_SM, 44, 389, 242, MP_ALIGN_LEFT, next_buf, CLK_C_SEC, 255u);
    } else {
        mp_gfx_stroke_circle(fb, 33.0f, 400.0f, 3.8f, 1.5f, CLK_C_QUIET, 255u);
        snprintf(next_buf, sizeof(next_buf), "%s",
                 en ? "All alarms off" : "闹钟已关闭");
        mp_font_draw_aligned(fb, MP_FONT_SM, 44, 389, 242, MP_ALIGN_LEFT, next_buf, CLK_C_QUIET, 255u);
    }

    draw_now(ctx, fb);
}

static void render_tab_stopwatch(const mp_ctx_t *ctx, const clock_state_t *st, mp_canvas_t *fb, bool dial_only)
{
    const mp_bg_t *bg = ctx->bg;
    if (!bg) return;
    bool en = ctx->lang_en;

    uint32_t ms = bg->sw_elapsed_ms;
    uint32_t cs = (ms / 10u) % 100u;
    uint32_t sec = (ms / 1000u) % 60u;
    uint32_t min = (ms / 60000u) % 100u;

    /* 1. Sweeping 60-Tick Chronograph Outer Bezel Ring (cx=240, cy=164, r=103) */
    const float cx = 240.0f;
    const float cy = 164.0f;
    const float r_out = 103.0f;
    float sec_frac = (float)(ms % 60000u) / 60000.0f;
    int active_ticks = (int)(sec_frac * 60.0f);

    mp_gfx_stroke_circle(fb, cx, cy, 89.5f, 1.0f, CLK_C_RULE_SUB, 255u);
    for (int i = 0; i < 60; ++i) {
        float ang = ((float)i * 6.0f - 90.0f) * (CLK_PI_F / 180.0f);
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool major = (i % 5 == 0);
        float r0 = major ? (r_out - 10.0f) : (r_out - 5.5f);
        float thick = major ? 2.2f : 1.3f;
        bool lit = (ms > 0u) && (i <= active_ticks);
        uint16_t col = lit ? MP_C_ORANGE : (i == 0 ? MP_C_ORANGE : (major ? CLK_C_SEC : CLK_C_MUTED));
        mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r_out, cy + sa * r_out,
                    thick, col, lit ? 255u : 210u);
    }

    if (ms > 0u) {
        mp_gfx_arc(fb, cx, cy, 90.5f, 2.5f, 0.0f, sec_frac * 360.0f, MP_C_ORANGE, 220u);
        float tip_rad = (sec_frac * 360.0f - 90.0f) * (CLK_PI_F / 180.0f);
        mp_gfx_fill_circle(fb, cx + mp_cosf(tip_rad) * 90.5f,
                           cy + mp_sinf(tip_rad) * 90.5f, 3.8f, MP_C_ORANGE, 255u);
    }

    /* Giant centered precision tabular readout cleanly inside r=89.5 bezel */
    mp_font_draw_aligned(fb, MP_FONT_SM, 160, 98, 160, MP_ALIGN_CENTER,
                         bg->sw_running ? (en ? "RUNNING" : "计时中") : "1/100s",
                         bg->sw_running ? MP_C_ORANGE : CLK_C_QUIET, 255u);

    char mmss[32];
    char cs_s[16];
    snprintf(mmss, sizeof(mmss), "%02u:%02u", (unsigned)min, (unsigned)sec);
    snprintf(cs_s, sizeof(cs_s), ".%02u", (unsigned)cs);
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 140, 132, 200, MP_ALIGN_CENTER, mmss, CLK_C_INK, 255u);
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 160, 180, 160, MP_ALIGN_CENTER, cs_s,
                         (ms > 0u || bg->sw_running) ? MP_C_ORANGE : CLK_C_SEC, 255u);

    /* 2. Clean Flat Hairline-Separated Lap List (y=276..358) */
    if (dial_only) return;
    mp_gfx_fill_rect(fb, 28, 276, 424, 1, CLK_C_RULE);
    int lap_n = (bg->sw_lap_count <= MP_SW_LAP_MAX) ? (int)bg->sw_lap_count : MP_SW_LAP_MAX;
    if (lap_n == 0) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 28, 306, 424, MP_ALIGN_CENTER,
                             en ? "Press BOOT to mark a lap" : "计时中按 BOOT 键记圈",
                             CLK_C_QUIET, 255u);
    } else {
        int start = (lap_n > 3) ? (lap_n - 3) : 0;
        for (int i = start; i < lap_n; ++i) {
            int ry = 280 + (i - start) * 26;
            bool latest = (i == lap_n - 1);
            uint32_t lm = bg->sw_laps[i];
            char l_idx[32];
            char l_val[32];
            snprintf(l_idx, sizeof(l_idx), "LAP %02d", i + 1);
            snprintf(l_val, sizeof(l_val), "%02u:%02u.%02u",
                     (unsigned)(lm / 60000u), (unsigned)((lm / 1000u) % 60u),
                     (unsigned)((lm / 10u) % 100u));
            mp_font_draw(fb, MP_FONT_SM, 34, ry, l_idx, latest ? MP_C_ORANGE : CLK_C_SEC, 255u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 220, ry, 226, MP_ALIGN_RIGHT, l_val,
                                 latest ? CLK_C_INK : MP_C_TEXT_TER, 255u);
        }
    }
    mp_gfx_fill_rect(fb, 28, 358, 424, 1, CLK_C_RULE);

    mp_ui_action(fb, clk_sw_reset, en ? "Reset" : "复位",
                 ms ? MP_ACTION_SECONDARY : MP_ACTION_DISABLED,
                 mp_box_hit(clk_sw_reset, st->press_x, st->press_y));
    mp_ui_action(fb, clk_sw_lap, en ? "Lap" : "记圈",
                 bg->sw_running ? MP_ACTION_SECONDARY : MP_ACTION_DISABLED,
                 mp_box_hit(clk_sw_lap, st->press_x, st->press_y));
    mp_ui_action(fb, clk_sw_toggle,
                 bg->sw_running ? (en ? "Pause" : "暂停") : (en ? "Start" : "开始"),
                 MP_ACTION_PRIMARY, mp_box_hit(clk_sw_toggle, st->press_x, st->press_y));
}

static void render_tab_timer(const mp_ctx_t *ctx, const clock_state_t *st, mp_canvas_t *fb, bool dial_only)
{
    const mp_bg_t *bg = ctx->bg;
    if (!bg) return;
    bool en = ctx->lang_en;

    uint32_t rem_s = (bg->timer_rem_ms > 0u)
                   ? ((bg->timer_rem_ms + 999u) / 1000u)
                   : ((uint32_t)st->timer_set_min * 60u);
    float frac = (bg->timer_total_ms > 0u && bg->timer_rem_ms > 0u)
               ? ((float)bg->timer_rem_ms / (float)bg->timer_total_ms)
               : ((float)st->timer_set_min / 60.0f);
    if (!bg->timer_running && bg->timer_rem_ms == bg->timer_total_ms) {
        frac = (float)st->timer_set_min / 60.0f;
    }
    frac = mp_clampf(frac, 0.0f, 1.0f);

    /* 1. Giant Braun Kitchen/Studio Rotary Dial Ring (cx=240, cy=172) */
    const float cx = (float)TIMER_CX;
    const float cy = (float)TIMER_CY;
    for (int i = 0; i < 60; ++i) {
        float ang = ((float)i * 6.0f - 90.0f) * (CLK_PI_F / 180.0f);
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool major = (i % 5 == 0);
        float r0 = major ? 105.0f : 108.0f;
        float r1 = 113.0f;
        uint16_t col = (i == 0) ? MP_C_ORANGE : (major ? CLK_C_SEC : CLK_C_MUTED);
        mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                    major ? 2.0f : 1.2f, col, 220u);
    }

    mp_gfx_stroke_circle(fb, cx, cy, 97.0f, 6.0f, CLK_C_DIAL_TRACK, 255u);
    if (frac > 0.002f) {
        mp_gfx_arc(fb, cx, cy, 97.0f, 6.0f, 0.0f, frac * 360.0f, MP_C_ORANGE, 255u);
    }

    /* Tactile rotary knob handle pip at arc tip */
    float tip_rad = (frac * 360.0f - 90.0f) * (CLK_PI_F / 180.0f);
    float kx = cx + mp_cosf(tip_rad) * 97.0f;
    float ky = cy + mp_sinf(tip_rad) * 97.0f;
    mp_gfx_fill_circle(fb, kx, ky, 7.5f, CLK_C_INK, 255u);
    mp_gfx_fill_circle(fb, kx, ky, 3.0f, MP_C_ORANGE, 255u);

    /* Centered MM:SS readout inside ring */
    mp_font_draw_aligned(fb, MP_FONT_SM, 160, 112, 160, MP_ALIGN_CENTER,
                         bg->timer_running ? (en ? "RUNNING" : "计时中") : (en ? "TIMER" : "倒计时"),
                         bg->timer_running ? MP_C_ORANGE : CLK_C_QUIET, 255u);

    char tm[32];
    if (rem_s >= 3600u) {
        snprintf(tm, sizeof(tm), "%u:%02u:%02u", (unsigned)(rem_s / 3600u),
                 (unsigned)(rem_s / 60u % 60u), (unsigned)(rem_s % 60u));
    } else {
        snprintf(tm, sizeof(tm), "%02u:%02u", (unsigned)(rem_s / 60u), (unsigned)(rem_s % 60u));
    }
    mp_font_draw_aligned(fb, rem_s >= 3600u ? MP_FONT_LG : MP_FONT_DISP_48, 140,
                         rem_s >= 3600u ? 154 : 144, 200, MP_ALIGN_CENTER, tm, CLK_C_INK, 255u);

    mp_font_draw_aligned(fb, MP_FONT_SM, 140, 206, 200, MP_ALIGN_CENTER,
                         bg->timer_running ? (en ? "BOOT to pause" : "按 BOOT 暂停")
                                           : bg->timer_paused ? (en ? "Paused" : "已暂停") : (en ? "Drag ring to dial" : "旋转橙环设定"),
                         CLK_C_QUIET, 255u);

    /* 2. Sleek Flat Preset Row (1m / 3m / 5m / 10m / 15m, plain text + orange dot) */
    if (dial_only) return;
    mp_gfx_fill_rect(fb, 24, 298, 432, 1, CLK_C_RULE);
    mp_gfx_fill_rect(fb, 24, 348, 432, 1, CLK_C_RULE);
    static const char *const k_pl[5] = {"1m", "3m", "5m", "10m", "15m"};
    for (int i = 0; i < 5; ++i) {
        int px = clk_presets.x + (i * clk_presets.w + 4) / 5;
        if (i > 0) {
            mp_gfx_fill_rect(fb, px, 314, 1, 18, CLK_C_RULE_SUB);
        }
        bool act = (st->timer_set_min == k_timer_presets[i]);
        mp_font_draw_aligned(fb, MP_FONT_BODY, px, 305, 86, MP_ALIGN_CENTER,
                             k_pl[i], act ? CLK_C_INK : CLK_C_SEC, 255u);
        if (act) {
            mp_gfx_fill_circle(fb, (float)(px + 43), 339.0f, 3.0f, MP_C_ORANGE, 255u);
        }
    }

    mp_ui_action(fb, clk_timer_reset, en ? "Reset" : "复位", MP_ACTION_SECONDARY,
                 mp_box_hit(clk_timer_reset, st->press_x, st->press_y));
    mp_ui_action(fb, clk_timer_toggle,
                 bg->timer_running ? (en ? "Pause" : "暂停") : (en ? "Start" : "开始"),
                 MP_ACTION_PRIMARY, mp_box_hit(clk_timer_toggle, st->press_x, st->press_y));
}

static int clk_world_work_overlap_at(const mp_store_t *cfg, const clock_state_t *st,
                                     int local_now_min, int local_off, int offset_min)
{
    int base_min = local_now_min + offset_min;
    int work_cnt = 0;
    for (int row = 0; row < 5; ++row) {
        int raw = base_min;
        if (row > 0) {
            const world_city_t *c = (row <= 3)
                ? (cfg ? &k_cities[cfg->world_cities[row - 1] % 12u] : &k_cities[row])
                : &k_cities[st->extra_city % 12u];
            raw += (int)c->utc_off_h * 60 - local_off;
        }
        int m = raw % 1440;
        if (m < 0) m += 1440;
        int h = m / 60;
        if (h >= 9 && h < 18) ++work_cnt;
    }
    return work_cnt;
}

static void render_tab_world(const mp_ctx_t *ctx, const clock_state_t *st, mp_canvas_t *fb)
{
    const mp_store_t *cfg = ctx->store;
    const mp_sensors_t *s = ctx->sensors;
    uint8_t s_hr = s ? (s->hour % 24u) : 10u;
    uint8_t s_min = s ? (s->minute % 60u) : 9u;
    bool en = ctx->lang_en;

    uint32_t epoch_s = s ? s->epoch_s : 0u;
    int local_off = mp_tz_current_offset_min(cfg, epoch_s);
    int local_now_min = (int)s_hr * 60 + (int)s_min;
    int base_local_min = local_now_min + (int)st->scrub_offset_min;
    char local_city[36];
    char local_off_str[16];
    mp_tz_city_label(cfg, en, local_city, sizeof(local_city));
    mp_tz_format_offset(local_off, local_off_str, sizeof(local_off_str));

    int work_cnt = 0;
    for (int row = 0; row < 5; ++row) {
        const world_city_t *c = NULL;
        int diff_min = 0;
        int raw_min = base_local_min;
        if (row > 0) {
            if (row <= 3) c = cfg ? &k_cities[cfg->world_cities[row - 1] % 12u] : &k_cities[row];
            else c = &k_cities[st->extra_city % 12u];
            diff_min = (int)c->utc_off_h * 60 - local_off;
            raw_min = base_local_min + diff_min;
        }
        int rel_day = 0;
        while (raw_min < 0) { raw_min += 1440; --rel_day; }
        while (raw_min >= 1440) { raw_min -= 1440; ++rel_day; }
        int ch = raw_min / 60;
        int cm = raw_min % 60;

        bool daytime = (ch >= 6 && ch < 18);
        bool work_hr = (ch >= 9 && ch < 18);
        if (work_hr) ++work_cnt;
        int ry = WORLD_ROW_Y0 + row * WORLD_ROW_H;

        /* Subtle day/night row atmosphere tint */
        if (daytime) {
            mp_gfx_fill_rect_a(fb, 24, ry + 2, 432, WORLD_ROW_H - 4,
                               mp_rgb565(0x1C2029u), work_hr ? 44u : 24u);
        }

        if (row == 0) {
            /* Quiet #FF4C01 vertical anchor bar on local city row */
            mp_gfx_fill_rect(fb, 24, ry + 12, 3, 36, MP_C_ORANGE);
        } else if (work_hr) {
            /* Subtle emerald business-hours rail */
            mp_gfx_fill_rect(fb, 24, ry + 16, 2, 28, MP_C_OK);
        }

        /* Mini live analog instrument dial (cx=52, cy=ry+30, r=17) */
        draw_mini_world_dial(fb, 52, ry + 30, 17, ch, cm, daytime);

        /* City name + optional compact 昨日/明日 day-shift badge */
        const char *cname = (row == 0) ? local_city : (en ? c->en : c->zh);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 82, ry + 5, 178, MP_ALIGN_LEFT,
                             cname, (row == 0 || daytime) ? CLK_C_INK : MP_C_TEXT_TER, 255u);
        if (rel_day != 0) {
            int cw = mp_font_measure(MP_FONT_BODY, cname);
            int bx = 82 + (cw > 132 ? 132 : cw) + 8;
            const char *day_s = rel_day > 0 ? (en ? "+1d" : "明日") : (en ? "-1d" : "昨日");
            int bw = mp_font_measure(MP_FONT_SM, day_s) + 10;
            if (bx + bw <= 278) {
                mp_gfx_fill_round_rect(fb, bx, ry + 8, bw, 20, 6, mp_rgb565(0x2D160Bu));
                mp_gfx_stroke_round_rect(fb, bx, ry + 8, bw, 20, 6, 1, MP_C_ORANGE, 180u);
                mp_font_draw_aligned(fb, MP_FONT_SM, bx, ry + 7, bw, MP_ALIGN_CENTER,
                                     day_s, MP_C_ORANGE, 255u);
            }
        }

        /* Subline: UTC offset + day/night + work-hours pip */
        int sub_x = 82;
        if (work_hr) {
            mp_gfx_fill_circle(fb, 86.0f, (float)(ry + 43), 3.0f, MP_C_OK, 240u);
            sub_x = 95;
        }
        char sub[48];
        if (row == 0) {
            snprintf(sub, sizeof(sub), en ? "%s · Local" : "%s · 本地", local_off_str);
        } else {
            char diff_str[16];
            if (diff_min == 0) {
                snprintf(diff_str, sizeof(diff_str), "+0h");
            } else if (diff_min % 60 == 0) {
                snprintf(diff_str, sizeof(diff_str), "%+dh", diff_min / 60);
            } else {
                int mag = diff_min < 0 ? -diff_min : diff_min;
                snprintf(diff_str, sizeof(diff_str), "%c%d:%02d",
                         diff_min < 0 ? '-' : '+', mag / 60, mag % 60);
            }
            snprintf(sub, sizeof(sub), "UTC%+d · %s · %s",
                     (int)c->utc_off_h, diff_str,
                     work_hr ? (en ? "Work" : "办公")
                             : (daytime ? (en ? "Day" : "白天") : (en ? "Night" : "夜晚")));
        }
        mp_font_draw(fb, MP_FONT_SM, sub_x, ry + 34, sub,
                     (row == 0) ? MP_C_ORANGE : (work_hr ? mp_rgb565(0x7CE6A2u) : CLK_C_QUIET), 255u);

        /* Bold tabular HH:MM right-aligned */
        char tm[32];
        snprintf(tm, sizeof(tm), "%02d:%02d", ch, cm);
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, 282, ry + 4, 170, MP_ALIGN_RIGHT, tm,
                             (row == 0 || daytime) ? CLK_C_INK : mp_rgb565(0xB2B6C0u), 255u);

        mp_gfx_fill_rect(fb, 24, ry + WORLD_ROW_H - 1, 432, 1, CLK_C_RULE);
    }

    /* Braun 24h Time-Travel Scrubber Dock (y=356..424) */
    char ov_buf[40];
    if (work_cnt >= 2) {
        mp_gfx_fill_circle(fb, 30.0f, 372.0f, 3.8f, MP_C_OK, 255u);
        snprintf(ov_buf, sizeof(ov_buf), en ? "Work Overlap %d/5" : "办公重叠 %d/5", work_cnt);
        mp_font_draw(fb, MP_FONT_SM, 40, 362, ov_buf, MP_C_OK, 255u);
    } else {
        mp_gfx_stroke_circle(fb, 30.0f, 372.0f, 3.5f, 1.4f, CLK_C_QUIET, 220u);
        snprintf(ov_buf, sizeof(ov_buf), "%s",
                 en ? "Drag ±12h Timeline" : "拖动 ±12h 预览时差");
        mp_font_draw(fb, MP_FONT_SM, 40, 362, ov_buf, CLK_C_QUIET, 255u);
    }

    /* Orange +4.5h · 回此刻 reset pill when offset != 0 */
    if (st->scrub_offset_min != 0) {
        int abs_m = st->scrub_offset_min < 0 ? -st->scrub_offset_min : st->scrub_offset_min;
        char sign = st->scrub_offset_min < 0 ? '-' : '+';
        char pill_s[36];
        if ((abs_m % 60) != 0) {
            snprintf(pill_s, sizeof(pill_s), "%c%d.5h · %s", sign, abs_m / 60,
                     en ? "Now" : "回此刻");
        } else {
            snprintf(pill_s, sizeof(pill_s), "%c%dh · %s", sign, abs_m / 60,
                     en ? "Now" : "回此刻");
        }
        int pw = mp_clampi(mp_font_measure(MP_FONT_SM, pill_s) + 22, 128, clk_world_reset.w);
        int px = clk_world_reset.x + clk_world_reset.w - pw;
        mp_gfx_fill_round_rect(fb, px, clk_world_reset.y, pw, clk_world_reset.h, 15, MP_C_ORANGE);
        mp_font_draw_aligned(fb, MP_FONT_SM, px, clk_world_reset.y + 5, pw, MP_ALIGN_CENTER,
                             pill_s, MP_C_BG, 255u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 320, 362, 132, MP_ALIGN_RIGHT,
                             en ? "LIVE NOW" : "当前时刻", CLK_C_SEC, 255u);
    }

    /* Tactile Braun 24h Graduated Ruler Track (x=32..448, y=404) */
    mp_gfx_fill_round_rect(fb, WORLD_RULER_X0, WORLD_RULER_Y - 1, WORLD_RULER_W, 3, 1, CLK_C_RULE);

    int center_x = WORLD_RULER_X0 + WORLD_RULER_W / 2;
    int sx = WORLD_RULER_X0 + ((int)(st->scrub_offset_min + 720) * WORLD_RULER_W) / 1440;
    sx = mp_clampi(sx, WORLD_RULER_X0, WORLD_RULER_X1);

    /* Work-hours overlap emerald tick accents + 25 graduated hour notches */
    for (int h = -12; h <= 12; ++h) {
        int tx = WORLD_RULER_X0 + ((h + 12) * WORLD_RULER_W) / 24;
        bool major = (h == -12 || h == -6 || h == 0 || h == 6 || h == 12);
        int ov = clk_world_work_overlap_at(cfg, st, local_now_min, local_off, h * 60);
        int th = major ? 12 : 7;
        uint16_t tc = (h == 0) ? CLK_C_INK
            : ((ov >= 3) ? MP_C_OK : (major ? CLK_C_SEC : CLK_C_MUTED));
        mp_gfx_vline(fb, tx, WORLD_RULER_Y - th / 2, th, tc, (ov >= 3 || major) ? 235u : 150u);
    }

    /* Orange active displacement bar from 0 to current scrub position */
    if (sx != center_x) {
        int bx0 = (sx < center_x) ? sx : center_x;
        int bw = (sx < center_x) ? (center_x - sx) : (sx - center_x);
        mp_gfx_fill_rect(fb, bx0, WORLD_RULER_Y - 1, bw, 3, MP_C_ORANGE);
    }

    /* Crisp #FF4C01 Braun sliding scrub cursor needle + tactile thumb pip */
    mp_gfx_fill_tri(fb, (float)sx, (float)(WORLD_RULER_Y - 5),
                    (float)(sx - 5), (float)(WORLD_RULER_Y - 12),
                    (float)(sx + 5), (float)(WORLD_RULER_Y - 12),
                    MP_C_ORANGE, 255u);
    mp_gfx_fill_circle(fb, (float)sx, (float)WORLD_RULER_Y,
                       st->world_scrubbing ? 7.0f : 5.5f, MP_C_ORANGE, 255u);
    mp_gfx_fill_circle(fb, (float)sx, (float)WORLD_RULER_Y, 2.2f, MP_C_WHITE, 255u);

    /* Micro scale endpoints */
    mp_font_draw(fb, MP_FONT_SM, WORLD_RULER_X0, WORLD_RULER_Y + 7, "-12h", CLK_C_QUIET, 175u);
    mp_font_draw_aligned(fb, MP_FONT_SM, WORLD_RULER_X0, WORLD_RULER_Y + 7, WORLD_RULER_W,
                         MP_ALIGN_CENTER, "0", CLK_C_QUIET, 175u);
    mp_font_draw_aligned(fb, MP_FONT_SM, WORLD_RULER_X0, WORLD_RULER_Y + 7, WORLD_RULER_W,
                         MP_ALIGN_RIGHT, "+12h", CLK_C_QUIET, 175u);
}

enum clock_damage { CLOCK_FULL, CLOCK_UNCHANGED, CLOCK_SECONDS, CLOCK_DIAL, CLOCK_TIP };

static enum clock_damage clock_damage(const mp_ctx_t *ctx, clock_state_t *st, bool preserved)
{
    const mp_sensors_t *s = ctx->sensors;
    const mp_store_t *cfg = ctx->store;
    const mp_bg_t *bg = ctx->bg;
    bool same = preserved && st->painted_tab == st->tab && st->painted_en == ctx->lang_en;
    st->painted_tab = UINT8_MAX;
    /* Redraw the first settled frame too. A release, completed flip, or
     * newly cleared lap list must remove all transient content. */
    if (st->press_x || st->press_y || !cfg || !s || !bg ||
        (st->tab == 0 && (st->flip_hr_ms || st->flip_min_ms)) ||
        (st->tab == 1 && bg->sw_lap_count)) return CLOCK_FULL;

    st->painted_tab = st->tab;
    st->painted_en = ctx->lang_en;
    if (st->tab == 0) {
        const clock_alarm_key_t key = {
            {cfg->alarms[0], cfg->alarms[1]}, s->hour, s->minute, s->weekday, st->sel_alarm
        };
        same = same && !memcmp(&st->painted.alarm, &key, sizeof(key));
        st->painted.alarm = key;
        bool changed = s->second != st->painted_sec;
        st->painted_sec = s->second;
        return !same ? CLOCK_FULL : changed ? CLOCK_SECONDS : CLOCK_UNCHANGED;
    }
    if (st->tab == 3) {
        const clock_world_key_t key = {
            (int16_t)mp_tz_current_offset_min(cfg, s->epoch_s),
            st->scrub_offset_min,
            s->hour, s->minute,
            {cfg->world_cities[0], cfg->world_cities[1], cfg->world_cities[2]},
            st->extra_city, mp_tz_get_index(cfg),
            st->world_scrubbing ? 1u : 0u
        };
        same = same && !memcmp(&st->painted.world, &key, sizeof(key));
        st->painted.world = key;
        return same ? CLOCK_UNCHANGED : CLOCK_FULL;
    }

    bool timer = st->tab == 2;
    uint32_t ms = timer ? bg->timer_rem_ms : bg->sw_elapsed_ms;
    uint32_t total = timer ? bg->timer_total_ms : 0u;
    bool running = timer ? bg->timer_running : bg->sw_running;
    bool paused = timer && bg->timer_paused;
    /* The stopwatch reset button also depends on whether elapsed is zero. */
    same = same && st->painted.dial.running == running && st->painted.dial.paused == paused &&
           st->painted.dial.minutes == st->timer_set_min && st->painted.dial.total == total &&
           (timer || (ms == 0) == (st->painted.dial.ms == 0));
    uint32_t prev = same ? st->painted.dial.ms : 0;
    st->painted.dial.ms = ms;
    st->painted.dial.total = total;
    st->painted.dial.minutes = st->timer_set_min;
    st->painted.dial.running = running;
    st->painted.dial.paused = paused;
    if (!same) return CLOCK_FULL;
    if (prev == ms) return CLOCK_UNCHANGED;
    /* Countdown rounds up to seconds, stopwatch rounds down. Refresh the
     * entire dial across a second boundary, at reset and on short timers. */
    if (running && prev && ms) {
        if (timer && total >= 60000u && prev <= total && ms <= total &&
            (prev - 1) / 1000 == (ms - 1) / 1000) return CLOCK_TIP;
        if (!timer && prev / 1000 == ms / 1000) return CLOCK_TIP;
    }
    return CLOCK_DIAL;
}

static void clip_dial_tip(mp_canvas_t *fb, const mp_bg_t *bg, bool timer)
{
    float frac = timer ? (float)bg->timer_rem_ms / (float)bg->timer_total_ms
                       : (float)(bg->sw_elapsed_ms % 60000u) / 60000.0f;
    float angle = (frac * 360.0f - 90.0f) * (CLK_PI_F / 180.0f);
    float r = timer ? 97.0f : 90.5f;
    int x = (int)(240.0f + r * mp_cosf(angle));
    int y = (int)((timer ? TIMER_CY : 164) + r * mp_sinf(angle));
    /* In one second the endpoint travels at most 10.2 px. Include the
     * previous 7.5px handle, anti-aliasing and integer rounding. */
    int x0 = x - 20, y0 = y - 20, x1 = x + 20, y1 = y + 20;
    if (!timer) {
        /* The hundredths also change within a second. */
        if (x0 > 160) x0 = 160;
        if (x1 < 320) x1 = 320;
        if (y0 > 180) y0 = 180;
        if (y1 < 240) y1 = 240;
    }
    mp_canvas_set_clip(fb, x0, y0, x1 - x0, y1 - y0);
}

void clk_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb) return;
    clock_state_t *st = state;
    bool en = ctx->lang_en;
    enum clock_damage damage = clock_damage(ctx, st, fb->preserved);
    if (damage == CLOCK_UNCHANGED) {
        fb->no_change = true;
        return;
    }
    if (damage == CLOCK_SECONDS) {
        mp_gfx_fill_rect(fb, 290, 384, 162, 40, MP_C_BG);
        draw_now(ctx, fb);
        return;
    }
    bool dial_only = damage == CLOCK_DIAL || damage == CLOCK_TIP;
    mp_rect_t clip = fb->clip;
    if (dial_only) {
        if (damage == CLOCK_TIP) clip_dial_tip(fb, ctx->bg, st->tab == 2);
        /* Keep the pre-rendered navigation, lap rows and buttons intact. */
        mp_gfx_fill_rect(fb, 124, 56, 232, st->tab == 1 ? 216 : 232, MP_C_BG);
    } else {
        mp_canvas_clear(fb, MP_C_BG);
        mp_compact_header(fb, en ? "Clock" : "时钟", en ? "Face" : "表盘", MP_C_TEXT_SEC);
    }
    if (st->tab == 0u) {
        render_tab_alarm(ctx, st, fb);
    } else if (st->tab == 1u) {
        render_tab_stopwatch(ctx, st, fb, dial_only);
    } else if (st->tab == 2u) {
        render_tab_timer(ctx, st, fb, dial_only);
    } else {
        render_tab_world(ctx, st, fb);
    }
    if (dial_only) {
        fb->clip = clip;
        return;
    }

    const char *tabs[4] = {
        en ? "Alarm" : "闹钟",
        en ? "Stopwatch" : "秒表",
        en ? "Timer" : "倒计时",
        en ? "World" : "世界",
    };
    mp_compact_tabs(fb, tabs, 4, (int)st->tab);
}
