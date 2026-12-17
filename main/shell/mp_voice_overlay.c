// SPDX-License-Identifier: Apache-2.0
/**
 * Official mosaico-ui AI XiaoZhi voice overlay (owns_voice_ui=1).
 */
#include "mp_shell.h"
#include "mp_mcp_tools.h"
#include "mp_camera_vision.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>

static const char *voice_state_label(uint8_t status, bool en)
{
    switch (status) {
    case 10:
    case 4:  return en ? "Listening..." : "正在聆听...";
    case 5:  return en ? "Thinking..."  : "正在思考...";
    case 6:  return en ? "Speaking..."  : "正在回复...";
    case 7:  return en ? "Recognized"   : "已识别语音";
    case 8:  return en ? "Replied"      : "小智已回复";
    case 1:  return en ? "Connecting"   : "正在连接";
    case 2:  return en ? "Bind Code"    : "待绑定激活";
    case 9:  return en ? "Voice Error"  : "连接异常";
    case 3:  return en ? "Ready"        : "小智已就绪";
    default: return en ? "Offline"      : "离线 · 需连网";
    }
}

int mp_voice_caption_y(const mp_shell_t *sh)
{
    if (sh->voice_y) return sh->voice_y;
    /* Leave all three Home shortcuts and the task controls unobstructed. */
    return sh->cc_open || sh->view == MP_SHELL_HOME || sh->active_app == MP_APP_CAMERA ? 70 : 310;
}

void mp_voice_overlay_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    const mp_sensors_t *s = &sh->sensors;
    bool en = sh->store->lang_en != 0;
    const char *state = s->voice_status == 4 && sh->voice_calibrating ?
        (en ? "Getting ready..." : "准备聆听...") : voice_state_label(s->voice_status, en);

    float phase = (float)(sh->ctx.now_ms % 6000u) * 0.003141593f;
    float level = s->voice_status == 4 ? mp_clampf((sh->dsp.rms_dbfs + 62) / 46, 0, 1) : 0.36f;
    float pulse = 0.5f + mp_sinf(phase * 2) * 0.5f;
    float glow = 0.48f + 0.32f * level + 0.20f * pulse;
    if (s->voice_status == 3) glow *= mp_clampf((2000.0f - (sh->ctx.now_ms - sh->voice_overlay_ms)) / 480, 0, 1);
    for (int i = 0; i < 4; ++i) {
        int inset = i * 3;
        uint16_t col = mp_lerp_rgb(0x4BDFFF, 0xB250FF, (uint8_t)(128 + 127 * mp_sinf(phase + i * 0.6f)));
        mp_gfx_stroke_round_rect(fb, inset, inset, 480 - 2 * inset, 480 - 2 * inset,
                                 60 - inset, 3, col, (uint8_t)(glow * (244 >> i)));
    }
    if (!sh->voice_expanded) {
        int y = mp_voice_caption_y(sh);
        const char *msg = s->last_ai_text[0] ? s->last_ai_text : s->last_user_text;
        mp_gfx_fill_round_rect(fb, 36, y, 408, 80, 34, mp_rgb565(0x171827));
        mp_gfx_stroke_round_rect(fb, 36, y, 408, 80, 34, 1, mp_rgb565(0x9876FF), 215);
        for (int i = 0; i < 5; ++i) {
            int h = 8 + (int)((16 + level * 22) * (0.5f + 0.5f * mp_sinf(phase * 4 + i)));
            mp_gfx_fill_round_rect(fb, 57 + i * 8, y + 40 - h / 2, 5, h, 2,
                mp_lerp_rgb(0x55DAFF, 0xD384FF, i * 60));
        }
        if (*msg) mp_font_draw_wrapped(fb, MP_FONT_SM, 110, y + 17, 252, 2, msg, MP_C_WHITE, 255);
        else mp_font_draw(fb, MP_FONT_BODY, 110, y + 26, state, MP_C_WHITE, 255);
        mp_gfx_fill_circle(fb, 404, y + 40, 23, MP_C_GRAY5, 255);
        mp_gfx_fill_round_rect(fb, 395, y + 31, 18, 18, 4, MP_C_WHITE);
        return;
    }

    mp_gfx_dim_rect(fb, 0, 0, MP_LCD_W, MP_LCD_H, 205);
    uint16_t c_card = mp_rgb565_rgb(0x19, 0x1B, 0x1D);
    uint16_t c_tile = mp_rgb565_rgb(0x27, 0x2A, 0x2D);
    uint16_t c_bdr  = mp_rgb565_rgb(0x3D, 0x41, 0x45);
    uint16_t c_acc  = mp_rgb565_rgb(0xFF, 0x64, 0x39);
    mp_gfx_fill_round_rect(fb, 20, 74, 440, 332, 24, c_card);
    mp_gfx_stroke_round_rect(fb, 20, 74, 440, 332, 24, 1, c_bdr, 255);

    /* Top header + clean status badge */
    mp_gfx_fill_round_rect(fb, 44, 100, 12, 12, 3, c_acc);
    mp_font_draw(fb, MP_TYPE_LABEL, 66, 94, en ? "XIAOZHI AI" : "AI 小智", MP_C_WHITE, 255);
    const char *st_lbl = state;
    int sw = mp_font_measure(MP_FONT_SM, st_lbl) + 26;
    if (sw > 220) sw = 220;
    mp_gfx_fill_round_rect(fb, 440 - sw, 92, sw, 30, 15, c_tile);
    mp_font_draw_aligned(fb, MP_FONT_SM, 440 - sw, 97, sw, MP_ALIGN_CENTER, st_lbl, c_acc, 255);

    /* Compact animated 9-bar voice spectrum */
    bool live = (s->voice_status == 4 || s->voice_status == 5 || s->voice_status == 6);
    float t = (float)(sh->ctx.now_ms % 10000u) * 0.008f;
    for (int i = 0; i < 9; i++) {
        float wave = live ? (0.35f + 0.65f * (0.5f + 0.5f * mp_sinf(t + (float)i * 0.72f)))
                          : 0.22f;
        int bh = (int)(12.0f + wave * 44.0f);
        int bx = 132 + i * 26;
        int by = 172 - bh / 2;
        uint16_t col = (i == 4 || live) ? c_acc : MP_C_GRAY5;
        mp_gfx_fill_round_rect(fb, bx, by, 14, bh, 7, col);
    }

    /* Transcript box */
    mp_gfx_fill_round_rect(fb, 40, 214, 400, 104, 18, mp_rgb565_rgb(0x12, 0x14, 0x16));
    const char *msg = s->last_ai_text[0] ? s->last_ai_text
                    : (s->last_user_text[0] ? s->last_user_text
                       : (en ? "Say: Open Tuner / Start 25m Pomodoro / Roll 2 dice"
                             : "试试说：“打开调音器”“番茄钟25分钟”“掷两颗骰子”"));
    mp_font_draw_wrapped(fb, MP_FONT_SM, 56, 230, 368, 3, msg, MP_C_TEXT, 255);

    /* Bottom action buttons */
    mp_ui_pill_btn(fb, 40, 336, 192, 50, en ? "Minimize" : "收起", c_tile, MP_C_WHITE);
    mp_ui_pill_btn(fb, 248, 336, 192, 50, en ? "End" : "结束", c_acc, MP_C_WHITE);
}

void mp_voice_end(mp_shell_t *sh)
{
    if (sh->interrupt_voice && sh->sensors.voice_status != 3) (void)sh->interrupt_voice();
    if (sh->active_app == MP_APP_CAMERA) mp_vision_cancel();
    mp_mcp_context_changed();
    sh->voice_cancelled = true;
    sh->voice_expanded = sh->voice_overlay_open = false;
    sh->sensors.voice_status = sh->sensors.xiaozhi_ready ? 3 : 0;
    sh->dirty = true;
}

bool mp_voice_overlay_tap(mp_shell_t *sh, int x, int y)
{
    if (!sh->voice_expanded) {
        if (x >= 366) mp_voice_end(sh);
        else sh->voice_expanded = true;
    } else if (mp_ui_hit_rect(x, y, 240, 320, 210, 84)) {
        mp_voice_end(sh);
    } else {
        sh->voice_expanded = false;
    }
    sh->dirty = true;
    return true;
}
