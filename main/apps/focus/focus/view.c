// SPDX-License-Identifier: Apache-2.0
#include "focus_private.h"
#include "mp_theme.h"

#include <stdio.h>
#include <string.h>

#define FC_C_BG            MP_C_BG                    /* #000000 pure OLED */
#define FC_C_INK           MP_C_TEXT                  /* #FCFCFF primary ink */
#define FC_C_SEC           MP_C_TEXT_SEC              /* #91919B muted steel */

#define FC_C_DIM          MP_C_TEXT_SEC
#define FC_C_BREAK        MP_C_OK
#define FC_C_TRACK         mp_rgb565(0x1D2027u)       /* recessed dial track */
#define FC_C_BEZEL         mp_rgb565(0x23262Eu)       /* machined outer rim */
#define FC_C_TICK_MIN      mp_rgb565(0x2E323Au)       /* minor tick unlit */
#define FC_C_TICK_MAJ      mp_rgb565(0x6D727Fu)       /* major tick unlit */

static const char *const k_preset_lbl[4] = {"15m", "25m", "45m", "60m"};

/* True fixed-pitch tabular MP_FONT_DISP_80 MM:SS renderer (zero jitter!) */
static void focus_draw_disp80_mmss(mp_canvas_t *fb, int cx, int cy,
                                   uint32_t mm, uint32_t ss,
                                   uint16_t ink, uint16_t colon_col, uint8_t colon_alpha)
{
    if (mm > 99u) mm = 99u;
    if (ss > 59u) ss = 59u;

    const int cell_w = 58;
    const int colon_w = 16;
    const int total_w = cell_w * 4 + colon_w;
    const int x0 = cx - total_w / 2;
    /* MP_FONT_DISP_80 ink spans draw_y+15..draw_y+72 (center draw_y+43.5) */
    const int draw_y = cy - 44;

    char d[4][2] = {
        {(char)('0' + (mm / 10u)), '\0'},
        {(char)('0' + (mm % 10u)), '\0'},
        {(char)('0' + (ss / 10u)), '\0'},
        {(char)('0' + (ss % 10u)), '\0'},
    };

    const int xs[4] = {
        x0,
        x0 + cell_w,
        x0 + cell_w * 2 + colon_w,
        x0 + cell_w * 3 + colon_w,
    };
    for (int i = 0; i < 4; ++i) {
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, xs[i] - 4, draw_y, cell_w + 8,
                             MP_ALIGN_CENTER, d[i], ink, 255u);
    }

    /* Crisp precision Braun geometric colon dots aligned optically to numeral center */
    const float col_x = (float)(x0 + cell_w * 2 + colon_w / 2);
    mp_gfx_fill_circle(fb, col_x, (float)(cy - 13), 4.0f, colon_col, colon_alpha);
    mp_gfx_fill_circle(fb, col_x, (float)(cy + 13), 4.0f, colon_col, colon_alpha);
}

void focus_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const focus_state_t *st = (const focus_state_t *)state;
    if (!ctx || !st || !fb || !fb->pixels || !ctx->bg || !ctx->store) return;
    const mp_bg_t *bg = ctx->bg;
    const mp_store_t *cfg = ctx->store;
    bool en = ctx->lang_en;

    mp_canvas_clear(fb, FC_C_BG);

    const char *flip = st->flip_focus_on ? (en ? "Flip on" : "扣屏开")
                                         : (en ? "Flip off" : "扣屏关");
    mp_ui_header(fb, en ? "Focus" : "番茄专注", true, flip);

    /* 2. Compute Pomodoro time & 60-minute mechanical sweep geometry */
    uint8_t focus_min = focus_clamped_min(cfg);
    bool is_break = (bg->pomo_phase == MP_POMO_SHORT_BREAK ||
                     bg->pomo_phase == MP_POMO_LONG_BREAK);
    uint16_t accent = is_break ? FC_C_BREAK : MP_C_ORANGE;

    uint32_t rem_s;
    float sweep_deg;
    float target_sweep_deg = 0.0f;
    if (bg->pomo_phase == MP_POMO_IDLE) {
        rem_s = (uint32_t)focus_min * 60u;
        sweep_deg = ((float)focus_min / 60.0f) * 360.0f;
    } else {
        rem_s = (bg->pomo_rem_ms + 999u) / 1000u;
        if (is_break) {
            float frac = (bg->pomo_total_ms > 0u)
                ? mp_clampf((float)bg->pomo_rem_ms / (float)bg->pomo_total_ms, 0.0f, 1.0f)
                : 1.0f;
            sweep_deg = frac * 360.0f;
        } else {
            sweep_deg = mp_clampf(((float)bg->pomo_rem_ms / 3600000.0f) * 360.0f, 0.0f, 360.0f);
            target_sweep_deg = mp_clampf(((float)bg->pomo_total_ms / 3600000.0f) * 360.0f, 0.0f, 360.0f);
        }
    }

    float pulse = 0.5f + 0.5f * mp_sinf(st->pulse_phase);

    /* 3. Hero 60-Tick Precision Rotary Dial */
    mp_gfx_stroke_circle(fb, FC_DIAL_CX, FC_DIAL_CY, FC_BEZEL_R, 1.0f, FC_C_BEZEL, 220u);

    /* 60 machined radial ticks around perimeter (12 major every 5m, 48 minor every 1m) */
    int lit_ticks = (int)(sweep_deg / 6.0f + 0.5f);
    for (int i = 0; i < 60; ++i) {
        float ang = ((float)i * 6.0f - 90.0f) * FC_DEG2RAD_F;
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool major = (i % 5 == 0);
        bool lit = (i > 0 && i <= lit_ticks) || (i == 0 && lit_ticks > 0);
        float r0 = major ? FC_TICK_R_MAJ_IN : FC_TICK_R_MIN_IN;
        float r1 = FC_TICK_R_OUT;
        float tw = (i == 0) ? 2.6f : (major ? 2.0f : 1.2f);
        uint16_t tcol;
        uint8_t ta = major ? 245u : 200u;
        if (i == 0) {
            tcol = accent;
            ta = 255u;
        } else if (lit) {
            tcol = major ? FC_C_INK : mp_lerp_rgb(0x464B58u, is_break ? MP_RGB_OK : MP_RGB_ORANGE, 120u);
            ta = major ? 245u : 210u;
        } else {
            tcol = major ? FC_C_TICK_MAJ : FC_C_TICK_MIN;
        }
        mp_gfx_line(fb, FC_DIAL_CX + ca * r0, FC_DIAL_CY + sa * r0,
                    FC_DIAL_CX + ca * r1, FC_DIAL_CY + sa * r1, tw, tcol, ta);
    }

    /* Recessed dark circular track */
    mp_gfx_stroke_circle(fb, FC_DIAL_CX, FC_DIAL_CY, FC_DIAL_R, 4.6f, FC_C_TRACK, 255u);

    /* Faint ghost arc of original session length while counting down focus */
    if (!is_break && bg->pomo_phase == MP_POMO_FOCUS && target_sweep_deg > sweep_deg + 1.0f) {
        mp_gfx_arc(fb, FC_DIAL_CX, FC_DIAL_CY, FC_DIAL_R, 4.6f,
                   0.0f, target_sweep_deg, accent, 42u);
    }

    /* Vivid sweeping arc with layered OLED optical glow */
    if (sweep_deg > 0.8f) {
        uint8_t halo_a = (uint8_t)(28.0f + pulse * (bg->pomo_running ? 26.0f : 12.0f));
        mp_gfx_arc(fb, FC_DIAL_CX, FC_DIAL_CY, FC_DIAL_R, 11.0f, 0.0f, sweep_deg, accent, halo_a);
        mp_gfx_arc(fb, FC_DIAL_CX, FC_DIAL_CY, FC_DIAL_R, 4.8f, 0.0f, sweep_deg, accent, 255u);
    }

    /* Tactile glowing rotary drag handle bead at arc tip */
    {
        float tip_rad = (sweep_deg - 90.0f) * FC_DEG2RAD_F;
        float kx = FC_DIAL_CX + mp_cosf(tip_rad) * FC_DIAL_R;
        float ky = FC_DIAL_CY + mp_sinf(tip_rad) * FC_DIAL_R;
        float glow_r = st->dial_dragging ? 14.5f : (10.5f + pulse * 2.0f);
        uint8_t glow_a = st->dial_dragging ? 90u : (uint8_t)(42.0f + pulse * 28.0f);
        mp_gfx_fill_circle(fb, kx, ky, glow_r, accent, glow_a);
        mp_gfx_fill_circle(fb, kx, ky, st->dial_dragging ? 8.8f : 7.4f, accent, 255u);
        mp_gfx_fill_circle(fb, kx, ky, 3.4f, MP_C_WHITE, 255u);
    }

    /* 4. Interior Dial Readout: Status + Giant DISP_80 MM:SS + Session Dots */
    char top_lbl[48];
    if (st->dial_dragging) {
        snprintf(top_lbl, sizeof(top_lbl), en ? "DIAL %u MIN" : "设定 %u 分钟", (unsigned)focus_min);
    } else if (is_break && !bg->pomo_running) {
        snprintf(top_lbl, sizeof(top_lbl), "%s", en ? "BREAK PAUSED" : "休息已暂停");
    } else if (bg->pomo_phase == MP_POMO_SHORT_BREAK) {
        snprintf(top_lbl, sizeof(top_lbl), en ? "SHORT BREAK %02u:00" : "短休 %02u:00",
                 (unsigned)cfg->pomo_short_min);
    } else if (bg->pomo_phase == MP_POMO_LONG_BREAK) {
        snprintf(top_lbl, sizeof(top_lbl), en ? "LONG BREAK %02u:00" : "长休 %02u:00",
                 (unsigned)cfg->pomo_long_min);
    } else if (bg->pomo_phase == MP_POMO_FOCUS && !bg->pomo_running) {
        snprintf(top_lbl, sizeof(top_lbl), "%s", en ? "PAUSED" : "已暂停");
    } else if (bg->pomo_running) {
        snprintf(top_lbl, sizeof(top_lbl), "%s", en ? "FOCUSING" : "专注中");
    } else {
        snprintf(top_lbl, sizeof(top_lbl), "%s", en ? "FOCUS SESSION" : "深度专注");
    }

    int slw = mp_font_measure(MP_FONT_SM, top_lbl);
    int slx = (int)FC_DIAL_CX - slw / 2;
    if (bg->pomo_running) {
        uint8_t dot_a = (uint8_t)(140.0f + pulse * 115.0f);
        mp_gfx_fill_circle(fb, (float)(slx - 10), 149.0f, 3.6f, accent, dot_a);
    }
    mp_font_draw(fb, MP_FONT_SM, slx, 138, top_lbl,
                 (bg->pomo_running || st->dial_dragging || is_break) ? accent : FC_C_SEC, 255u);

    /* Giant centered MP_FONT_DISP_80 tabular MM:SS */
    uint8_t colon_a = bg->pomo_running ? (uint8_t)(165.0f + pulse * 90.0f) : 245u;
    uint16_t colon_c = (bg->pomo_running || st->dial_dragging) ? accent : FC_C_SEC;
    focus_draw_disp80_mmss(fb, (int)FC_DIAL_CX, (int)FC_DIAL_CY,
                           rem_s / 60u, rem_s % 60u,
                           FC_C_INK, colon_c, colon_a);

    /* 4 live session round dots (● ○ ○ ○) beneath timer */
    uint8_t cur_rnd = (bg->pomo_round >= 1u && bg->pomo_round <= 4u) ? bg->pomo_round : 1u;
    for (int i = 0; i < 4; ++i) {
        float dx = FC_DIAL_CX - 33.0f + (float)i * 22.0f;
        float dy = FC_DIAL_CY + 58.0f;
        int rnd_num = i + 1;
        bool done = (rnd_num < (int)cur_rnd) ||
                    (is_break && rnd_num <= (int)cur_rnd);
        bool active = (!is_break && rnd_num == (int)cur_rnd);
        if (done) {
            mp_gfx_fill_circle(fb, dx, dy, 4.6f, accent, 255u);
        } else if (active) {
            if (bg->pomo_running) {
                mp_gfx_fill_circle(fb, dx, dy, 8.2f, accent, (uint8_t)(42.0f + pulse * 38.0f));
            }
            mp_gfx_fill_circle(fb, dx, dy, 4.8f, accent, 255u);
            mp_gfx_fill_circle(fb, dx, dy, 1.8f, MP_C_WHITE, 255u);
        } else {
            mp_gfx_stroke_circle(fb, dx, dy, 4.4f, 1.5f, FC_C_DIM, 220u);
        }
    }

    char caption[48];
    snprintf(caption, sizeof(caption), en ? "Today %u  ·  %u/4" : "今日 %u 个  ·  第 %u 轮",
             (unsigned)st->today_pomos, (unsigned)cur_rnd);
    mp_font_draw_aligned(fb, MP_FONT_SM, 141, 280, 198, MP_ALIGN_CENTER, caption, FC_C_SEC, 255u);

    const int width = fc_presets.w / 4;
    for (int i = 0; i < 4; ++i) {
        int px = fc_presets.x + i * width;
        bool selected = focus_min == k_preset_mins[i];
        if (st->press_id == (uint8_t)(i + 1))
            mp_gfx_fill_round_rect(fb, px + 2, fc_presets.y, width - 4, fc_presets.h,
                                   MP_RADIUS_BTN, MP_C_CARD);
        mp_font_draw_aligned(fb, MP_FONT_BODY, px, fc_presets.y + 5, width, MP_ALIGN_CENTER,
                             k_preset_lbl[i], selected ? FC_C_INK : FC_C_DIM, 255u);
        if (selected)
            mp_gfx_fill_circle(fb, (float)(px + width / 2), (float)(fc_presets.y + 40), 3.0f,
                               MP_C_ORANGE, 255u);
    }

    const char *left = bg->pomo_running ? (en ? "Skip" : "跳过") : (en ? "Reset" : "重置");
    const char *right = bg->pomo_running
        ? (en ? "Pause" : "暂停")
        : (bg->pomo_phase == MP_POMO_IDLE ? (en ? "Start Focus" : "开始专注")
                                           : (en ? "Resume" : "继续专注"));
    mp_ui_action(fb, fc_reset, left, MP_ACTION_SECONDARY, st->press_id == 5u);
    mp_ui_action(fb, fc_start, right, MP_ACTION_PRIMARY, st->press_id == 6u);
}
