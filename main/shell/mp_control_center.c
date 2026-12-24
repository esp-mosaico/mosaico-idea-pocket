// SPDX-License-Identifier: Apache-2.0
/**
 * Official mosaico-ui 25-cc Control Center overlay:
 *  - Pure OLED #090A0B backdrop with interactive Wi-Fi & XiaoZhi top status pills
 *  - Top-left: 2x2 round toggles (Light, DND, Rotation, AOD)
 *  - Top-right: Mute & Vibrate tiles + unified System Settings & L/R Subboard card
 *  - Bottom-left: swipeable task transport
 *  - Bottom-right: two 102x194 vertical liquid sliders (Volume & Brightness)
 */
#include "mp_shell.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_vibe_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <stdlib.h>

static const int k_qcx[4] = {69, 173, 69, 173};
static const int k_qcy[4] = {104, 104, 192, 192};

#define CC_VBAR_Y 258

static const char *subboard_tag(mp_subboard_kind_t k, bool en)
{
    switch (k) {
    case MP_SUBBOARD_CAMERA:   return en ? "CAM" : "相机";
    case MP_SUBBOARD_INTERACT: return en ? "INT" : "交互";
    case MP_SUBBOARD_JOYSTICK: return en ? "JOY" : "摇杆";
    case MP_SUBBOARD_OTHER:    return en ? "MOD" : "模块";
    default:                   return "--";
    }
}

static bool task_active(const mp_bg_t *bg, mp_task_id_t id, bool paused)
{
    switch (id) {
    case MP_TASK_FOCUS: return bg->pomo_running || (paused && bg->pomo_phase != MP_POMO_IDLE);
    case MP_TASK_TIMER: return bg->timer_running || (paused && bg->timer_paused);
    case MP_TASK_SW: return bg->sw_running || (paused && bg->sw_elapsed_ms);
    case MP_TASK_NOISE: return bg->noise_playing || (paused && bg->noise_paused);
    case MP_TASK_RADIO: return bg->radio_playing || (paused && bg->radio_paused);
    case MP_TASK_NETEASE: return bg->ncm_playing || (paused && bg->ncm_paused);
    default: return false;
    }
}

mp_task_id_t mp_task_next(const mp_bg_t *bg, mp_task_id_t current, int step)
{
    for (int i = 1; i <= 6; ++i) {
        mp_task_id_t id = (mp_task_id_t)(1 + (current - 1 + 12 + i * step) % 6);
        if (task_active(bg, id, true)) return id;
    }
    return MP_TASK_NONE;
}

void mp_task_open(mp_shell_t *sh, mp_task_id_t id)
{
    mp_shell_set_cc(sh, false);
    if (id == MP_TASK_TIMER || id == MP_TASK_SW)
        sh->ctx.open_app(&sh->ctx, MP_APP_CLOCK, id == MP_TASK_TIMER ? 2 : 1);
    else if (id == MP_TASK_RADIO || id == MP_TASK_NETEASE) {
        mp_app_id_t rid = MP_APP_NOISE;
        (void)mp_app_resolve_alias(id == MP_TASK_NETEASE ? "netease" : "radio", &rid, NULL);
        sh->ctx.open_app(&sh->ctx, rid, 0);
    } else sh->ctx.open_app(&sh->ctx, id == MP_TASK_FOCUS ? MP_APP_FOCUS : MP_APP_NOISE, 0);
}

void mp_task_label(const mp_shell_t *sh, mp_task_id_t id, char *title, size_t nt, char *value, size_t nv)
{
    bool en = sh->store->lang_en;
    const mp_bg_t *bg = &sh->bg;
    const char *name = id == MP_TASK_FOCUS ? (en ? "Focus" : "专注") :
                       id == MP_TASK_TIMER ? (en ? "Timer" : "倒计时") :
                       id == MP_TASK_SW ? (en ? "Stopwatch" : "秒表") :
                       id == MP_TASK_RADIO ? (en ? "Radio" : "电台") :
                       id == MP_TASK_NETEASE ? (en ? "NetEase" : "网易云") : (en ? "Noise" : "白噪音");
    bool paused = id != MP_TASK_NONE && !task_active(bg, id, false);
    snprintf(title, nt, "%s%s", name, paused ? (en ? " · Paused" : " · 已暂停") : "");
    if (id == MP_TASK_RADIO) {
        snprintf(value, nv, "%s", bg->radio_station[0] ? bg->radio_station : (en ? "Online" : "在线"));
        return;
    }
    if (id == MP_TASK_NETEASE) {
        snprintf(value, nv, "%s", bg->ncm_title[0] ? bg->ncm_title : (en ? "Music" : "云音乐"));
        return;
    }
    uint32_t ms = id == MP_TASK_FOCUS ? bg->pomo_rem_ms : id == MP_TASK_TIMER ? bg->timer_rem_ms :
                  id == MP_TASK_SW ? bg->sw_elapsed_ms : bg->noise_rem_ms;
    unsigned sec = id == MP_TASK_SW ? ms / 1000 : (ms + 999) / 1000;
    if (!id) snprintf(value, nv, "%s", en ? "Play" : "开始播放");
    else if (id == MP_TASK_NOISE && !bg->noise_total_ms) snprintf(value, nv, "%s", en ? "Continuous" : "持续播放");
    else if (sec >= 3600) snprintf(value, nv, "%u:%02u:%02u", sec / 3600, sec / 60 % 60, sec % 60);
    else snprintf(value, nv, "%02u:%02u", sec / 60, sec % 60);
}

void mp_cc_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    const mp_store_t *st = sh->store;
    const mp_sensors_t *s = &sh->sensors;
    bool en = st->lang_en != 0;

    /* Pure OLED black backdrop (zero non-black bleed into R60 rounded corners!) */
    int oy = (int)sh->cc_slide_y;
    mp_gfx_fill_rect(fb, 0, 0, 480, 480 + oy, MP_C_BG);
    uint16_t c_card   = MP_C_CARD;
    uint16_t c_tile   = MP_C_HERO;
    uint16_t c_bdr    = MP_C_GRAY5;
    uint16_t c_acc    = MP_C_ORANGE;
    uint16_t c_acc_lo = MP_C_ACCENT_LOW;
    uint16_t c_ok_lo  = MP_C_OK_LOW;

    /* Top grab handle */
    mp_gfx_fill_round_rect(fb, 212, oy + 6, 56, 4, 2, MP_C_GRAY4);

    /* Interactive Top Status Pills (R60-safe: x=44..436, y=16..50) */
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int pill_ty = oy + 16 + (34 - sm_lh) / 2;

    /* Left Pill: Wi-Fi status (tapping opens Wi-Fi setup) */
    mp_gfx_fill_round_rect(fb, 36, oy + 16, 134, 34, 17, s->wifi_online ? c_ok_lo : c_card);
    mp_gfx_stroke_round_rect(fb, 36, oy + 16, 134, 34, 17, 1, s->wifi_online ? MP_C_OK : c_bdr, MP_BORDER_FLOAT_A);
    mp_vibe_icon(fb, s->wifi_online ? MP_VI_ONLINE : MP_VI_OFFLINE, 54, oy + 33);
    mp_font_draw_aligned(fb, MP_FONT_SM, 68, pill_ty, 96, MP_ALIGN_LEFT,
                         s->wifi_online ? (en ? "Wi-Fi On" : "已连 Wi-Fi")
                                        : (en ? "No Wi-Fi" : "未连 Wi-Fi"),
                         s->wifi_online ? MP_C_OK : MP_C_TEXT_SEC, 255);

    /* Right Pill: XiaoZhi status (tapping opens Wi-Fi / QR Binding / Voice) */
    uint8_t bind = s->xiaozhi_binding_state;
    bool xz_need_bind = s->wifi_online &&
                        (bind == MP_XZ_BIND_REQUIRED || s->xiaozhi_activation_code[0] != '\0');
    bool xz_ready = s->wifi_online && !xz_need_bind &&
                    (s->xiaozhi_ready || bind == MP_XZ_BIND_READY);
    uint16_t xz_bg  = xz_need_bind ? c_acc_lo : (xz_ready ? c_ok_lo : c_card);
    uint16_t xz_bdr = xz_need_bind ? c_acc    : (xz_ready ? MP_C_OK : c_bdr);
    uint16_t xz_dot = xz_need_bind ? c_acc    : (xz_ready ? MP_C_OK : MP_C_GRAY4);
    uint16_t xz_fg  = xz_need_bind ? c_acc    : (xz_ready ? MP_C_OK : MP_C_TEXT_SEC);
    const char *xz_lbl = xz_need_bind ? (en ? "Bind AI" : "待绑定小智")
                       : (xz_ready    ? (en ? "AI Ready" : "小智就绪")
                                      : (en ? "AI Offline" : "小智离线"));
    mp_gfx_fill_round_rect(fb, 176, oy + 16, 124, 34, 17, xz_bg);
    mp_gfx_stroke_round_rect(fb, 176, oy + 16, 124, 34, 17, 1, xz_bdr, 200);
    mp_gfx_fill_circle(fb, 191.0f, oy + 33.0f, 4.5f, xz_dot, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 202, pill_ty, 94, MP_ALIGN_LEFT, xz_lbl, xz_fg, 255);

    mp_ui_bell(fb, 332, oy + 33, mp_notify_unread(&sh->bg.notifications));

    /* Rightmost Battery readout */
    char bat[16];
    if (s->battery_valid) snprintf(bat, sizeof(bat), "%u%%", (unsigned)s->battery_pct);
    else snprintf(bat, sizeof(bat), "--");
    mp_font_draw_aligned(fb, MP_FONT_SM, 365, pill_ty, 48, MP_ALIGN_RIGHT, bat, MP_C_TEXT_TER, 255);
    mp_ui_battery(fb, 432, oy + 33, s->battery_valid, s->charging, s->battery_pct);

    /* Top-Left plate: 212x188 r28 @(16, 58) -> y=58..246 (flush with right column!) */
    mp_gfx_fill_round_rect(fb, 16, oy + 58, 212, 188, 28, c_card);
    mp_gfx_stroke_round_rect(fb, 16, oy + 58, 212, 188, 28, 1, c_bdr, MP_BORDER_CARD_A);
    bool states[4] = {
        sh->active_app == MP_APP_LIGHT,
        st->dnd_enabled != 0,
        !st->auto_rotate_on,
        st->aod_enabled != 0,
    };
    const char *qlbl[4] = {
        en ? "Light" : "补光", en ? "DND" : "勿扰",
        en ? "Lock" : "锁定",  en ? "AOD" : "息屏"
    };
    for (int i = 0; i < 4; i++) {
        uint16_t bg = states[i] ? c_acc : c_tile;
        uint16_t fg = MP_C_WHITE;
        mp_gfx_fill_circle(fb, (float)k_qcx[i], (float)(oy + k_qcy[i] - 8), 29.0f, bg, 255);
        if (i == 0) mp_icon_draw_glyph(fb, MP_ICO_LIGHT, k_qcx[i], oy + k_qcy[i] - 8, 34, fg, fg);
        else if (i == 1) mp_icon_moon(fb, k_qcx[i], oy + k_qcy[i] - 8, 26, fg);
        else if (i == 2) mp_icon_flip(fb, k_qcx[i], oy + k_qcy[i] - 8, 26, fg);
        else mp_icon_aod(fb, k_qcx[i], oy + k_qcy[i] - 8, 26, fg);
        mp_font_draw_aligned(fb, MP_FONT_SM, k_qcx[i] - 38, oy + k_qcy[i] + 24, 76, MP_ALIGN_CENTER,
                             qlbl[i], states[i] ? MP_C_WHITE : MP_C_TEXT_SEC, 255);
    }

    /* Top-Right: Mute & Vibrate rounded tiles @(246..460, y=58..148) */
    bool muted = st->muted != 0;
    bool haptics = st->haptics_on != 0;
    mp_gfx_fill_round_rect(fb, 246, oy + 58, 101, 90, MP_RADIUS_CARD_L, muted ? c_acc : c_card);
    if (!muted) mp_gfx_stroke_round_rect(fb, 246, oy + 58, 101, 90, MP_RADIUS_CARD_L, 1, c_bdr, MP_BORDER_CARD_A);
    mp_icon_mute(fb, 296, oy + 92, 32, MP_C_WHITE, muted);
    mp_font_draw_aligned(fb, MP_FONT_SM, 246, oy + 118, 101, MP_ALIGN_CENTER,
                         muted ? (en ? "Muted" : "已静音") : (en ? "Sound" : "有声"),
                         muted ? MP_C_WHITE : MP_C_TEXT_SEC, 255);

    mp_gfx_fill_round_rect(fb, 359, oy + 58, 101, 90, MP_RADIUS_CARD_L, haptics ? c_acc : c_card);
    if (!haptics) mp_gfx_stroke_round_rect(fb, 359, oy + 58, 101, 90, MP_RADIUS_CARD_L, 1, c_bdr, MP_BORDER_CARD_A);
    if (!mp_vibe_icon(fb, MP_VI_HAPTIC, 409, oy + 92)) mp_icon_vibrate(fb, 409, oy + 92, 32, MP_C_WHITE);
    mp_font_draw_aligned(fb, MP_FONT_SM, 359, oy + 118, 101, MP_ALIGN_CENTER,
                         en ? "Haptic" : "震动", haptics ? MP_C_WHITE : MP_C_TEXT_SEC, 255);

    /* Subboard & Unified Settings card: 214x90 r24 @(246, 156) -> y=156..246 */
    mp_gfx_fill_round_rect(fb, 246, oy + 156, 214, 90, MP_RADIUS_CARD_L, c_card);
    mp_gfx_stroke_round_rect(fb, 246, oy + 156, 214, 90, MP_RADIUS_CARD_L, 1, c_bdr, MP_BORDER_CARD_A);
    char set_hdr[32];
    snprintf(set_hdr, sizeof(set_hdr), en ? "SETTINGS · %u°%s" : "设置 · %u°%s",
             (unsigned)((s->screen_rot & 3u) * 90u),
             st->auto_rotate_on ? "" : (en ? " LCK" : " 锁"));
    mp_font_draw(fb, MP_FONT_SM, 264, oy + 169, set_hdr, MP_C_TEXT_SEC, 255);
    char slot_line[40];
    snprintf(slot_line, sizeof(slot_line), "L:%s  R:%s",
             subboard_tag(s->slot_left, en), subboard_tag(s->slot_right, en));
    mp_ui_label(fb, (mp_box_t){264, oy + 196, 156, 34}, MP_FONT_BODY, MP_ALIGN_LEFT, slot_line, MP_C_WHITE);
    mp_icon_chevron_right(fb, 436, oy + 202, 16, MP_C_GRAY4);

    /* Bottom-Left plate: 212x194 r28 @(16, 258) -> y=258..452 (flush with vertical sliders!) */
    mp_gfx_fill_round_rect(fb, 16, oy + CC_VBAR_Y, 212, 194, 28, c_card);
    mp_gfx_stroke_round_rect(fb, 16, oy + CC_VBAR_Y, 212, 194, 28, 1, c_bdr, MP_BORDER_CARD_A);
    if (!task_active(&sh->bg, sh->cc_task, true)) sh->cc_task = mp_task_next(&sh->bg, MP_TASK_NONE, 1);
    bool playing = task_active(&sh->bg, sh->cc_task, false);
    char title[48], value[32];
    mp_task_label(sh, sh->cc_task, title, sizeof(title), value, sizeof(value));
    mp_font_draw_aligned(fb, MP_FONT_SM, 22, oy + 275, 200, MP_ALIGN_CENTER, title, MP_C_TEXT_TER, 255);
    mp_font_draw_aligned(fb, MP_FONT_LG, 20, oy + 307, 204, MP_ALIGN_CENTER, value, MP_C_WHITE, 255);
    int count = 0, selected = 0;
    for (int i = 1; i <= 6; ++i) {
        if (!task_active(&sh->bg, (mp_task_id_t)i, true)) continue;
        if (sh->cc_task == (mp_task_id_t)i) selected = count;
        ++count;
    }
    if (count > 1) {
        for (int i = 0; i < count; ++i)
            mp_gfx_fill_circle(fb, 122 + (i * 2 - count + 1) * 8, oy + 359, 3, i == selected ? c_acc : MP_C_GRAY4, 255);
    }
    mp_gfx_fill_round_rect(fb, 48, oy + 376, 148, 62, 31, playing ? c_acc : c_tile);
    mp_icon_play_pause(fb, 122, oy + 407, 27, MP_C_WHITE, playing);

    /* Bottom-Right: Two 102x194 vertical liquid sliders @(y=258..452) flush with Vinyl card */
    mp_ui_vbar(fb, 246, oy + CC_VBAR_Y, st->muted ? 0 : (int)st->volume_pct, true);
    mp_ui_vbar(fb, 358, oy + CC_VBAR_Y, mp_display_output(st, st->brightness_pct), false);
    if (mp_eco_on(st)) mp_font_draw_aligned(fb, MP_FONT_SM, 358, oy + CC_VBAR_Y + 42,
                                          102, MP_ALIGN_CENTER, "ECO", MP_C_WHITE, 255);
}

static void cc_apply_bar(mp_shell_t *sh, bool moved, int y)
{
    if (sh->cc_drag_bar == 1) {
        int v = mp_ui_vbar_value_at(y, CC_VBAR_Y);
        int cur = sh->store->muted ? 0 : (int)sh->store->volume_pct;
        /* Dead-band 1% capacitive jitter during drag while snapping endpoints cleanly */
        if (!moved || v == 0 || v == 100 || abs(v - cur) >= 2) {
            uint8_t new_muted = (v == 0) ? 1u : 0u;
            bool mute_changed = (new_muted != sh->store->muted);
            bool vol_changed = ((uint8_t)v != sh->store->volume_pct);
            sh->store->volume_pct = (uint8_t)v;
            sh->store->muted = new_muted;
            if (mute_changed && sh->ctx.set_muted) {
                sh->ctx.set_muted(&sh->ctx, new_muted != 0u);
            }
            if ((vol_changed || mute_changed) && sh->ctx.set_volume) {
                sh->ctx.set_volume(&sh->ctx, (uint8_t)v);
            }
            if (vol_changed || mute_changed) {
                mp_shell_detent(&sh->ctx, cur, v, 5, 0, 100);
                sh->dirty = true;
            }
        }
        return;
    }
    if (sh->cc_drag_bar == 2) {
        if (mp_eco_on(sh->store)) {
            if (!moved) mp_shell_toast(sh, sh->store->lang_en ? "Turn off Eco first" : "先关闭省电模式");
            return;
        }
        int b = mp_ui_vbar_value_at(y, CC_VBAR_Y);
        if (b < 10) b = 10;
        int cur = (int)sh->store->brightness_pct;
        if (!moved || b == 10 || b == 100 || abs(b - cur) >= 2) {
            if ((uint8_t)b != sh->store->brightness_pct) {
                mp_shell_detent(&sh->ctx, cur, b, 5, 10, 100);
                sh->store->brightness_pct = (uint8_t)b;
                if (sh->ctx.set_brightness) {
                    sh->ctx.set_brightness(&sh->ctx, (uint8_t)b);
                }
                sh->dirty = true;
            }
        }
    }
}

bool mp_cc_pointer(mp_shell_t *sh, bool down, bool moved, int x, int y)
{
    if (down && !moved) {
        sh->feedback_travel = 0;
        sh->cc_pressed_task = sh->cc_task;
        if (mp_ui_hit_rect(x, y, 242, CC_VBAR_Y - 6, 108, 208)) sh->cc_drag_bar = 1;
        else if (mp_ui_hit_rect(x, y, 354, CC_VBAR_Y - 6, 108, 208)) sh->cc_drag_bar = 2;
        else sh->cc_drag_bar = 0;
    }
    if (!sh->cc_drag_bar) return false;
    /* Coalesced touch samples can put the final change on release. */
    cc_apply_bar(sh, moved || !down, y);
    if (!down) {
        sh->cc_drag_bar = 0;
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
    }
    return true;
}

bool mp_cc_tap(mp_shell_t *sh, int x, int y)
{
    mp_store_t *st = sh->store;
    bool en = st->lang_en != 0;

    if (mp_ui_hit_rect(x, y, 302, 0, 64, 56)) {
        sh->notices.open = true;
        sh->notices.scroll = 0;
        sh->notices.motion = (mp_scroll_t){0};
        sh->bg.notifications.banner = 0;
        sh->motion = 0;
        sh->dirty = true;
        return true;
    }

    /* Interactive Top Left Wi-Fi Pill -> close CC & launch Wi-Fi setup */
    if (mp_ui_hit_rect(x, y, 28, 6, 144, 48)) {
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
        mp_shell_set_cc(sh, false);
        if (sh->ctx.open_wifi_setup) {
            sh->ctx.open_wifi_setup(&sh->ctx);
        } else {
            mp_shell_toast(sh, en ? "Wi-Fi Setup" : "打开 Wi-Fi 设置");
        }
        return true;
    }

    /* Interactive Top Right XiaoZhi Pill -> Wi-Fi / QR Binding / Voice */
    if (mp_ui_hit_rect(x, y, 172, 6, 130, 48)) {
        const mp_sensors_t *s = &sh->sensors;
        uint8_t bind = s->xiaozhi_binding_state;
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
        mp_shell_set_cc(sh, false);
        if (!s->wifi_online || bind == MP_XZ_BIND_WAITING_WIFI) {
            if (sh->ctx.open_wifi_setup) sh->ctx.open_wifi_setup(&sh->ctx);
            else mp_shell_toast(sh, en ? "Connect Wi-Fi first" : "先连接无线网络");
        } else if (bind == MP_XZ_BIND_REQUIRED || s->xiaozhi_activation_code[0] != '\0') {
            if (sh->ctx.open_app) sh->ctx.open_app(&sh->ctx, MP_APP_XIAOZHI, 0);
            else if (sh->ctx.open_voice_activation) sh->ctx.open_voice_activation(&sh->ctx);
        } else {
            if (sh->ctx.trigger_xiaozhi) sh->ctx.trigger_xiaozhi(&sh->ctx, NULL);
            else mp_shell_toast(sh, en ? "Hold AI key for XiaoZhi" : "长按 AI 键随时唤醒");
        }
        return true;
    }

    /* 4 quick toggles */
    for (int i = 0; i < 4; i++) {
        int dx = x - k_qcx[i], dy = y - k_qcy[i];
        if (dx * dx + dy * dy <= 44 * 44) {
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
            if (i == 0) {
                mp_shell_set_cc(sh, false);
                if (sh->active_app == MP_APP_LIGHT) mp_shell_go_back(sh);
                else sh->ctx.open_app(&sh->ctx, MP_APP_LIGHT, 0);
            } else if (i == 1) {
                st->dnd_enabled = st->dnd_enabled ? 0u : 1u;
                mp_shell_toast(sh, st->dnd_enabled ? (en ? "DND On" : "勿扰已开启") : (en ? "DND Off" : "勿扰已关闭"));
                if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
            } else if (i == 2) {
                st->auto_rotate_on = !st->auto_rotate_on;
                st->screen_rot_lock = sh->sensors.screen_rot & 3u;
                mp_shell_toast(sh, st->auto_rotate_on ? (en ? "Auto rotate" : "自动旋转") : (en ? "Locked" : "旋转已锁定"));
                if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
            } else {
                st->aod_enabled = st->aod_enabled ? 0u : 1u;
                mp_shell_toast(sh, st->aod_enabled ? (en ? "AOD On" : "息屏表盘已开") : (en ? "AOD Off" : "息屏表盘已关"));
                if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
            }
            sh->dirty = true;
            return true;
        }
    }

    /* Mute tile */
    if (mp_ui_hit_rect(x, y, 246, 58, 101, 90)) {
        st->muted = st->muted ? 0u : 1u;
        if (sh->ctx.set_muted) sh->ctx.set_muted(&sh->ctx, st->muted != 0);
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
        sh->dirty = true;
        return true;
    }

    /* Vibrate tile */
    if (mp_ui_hit_rect(x, y, 359, 58, 101, 90)) {
        st->haptics_on = st->haptics_on ? 0u : 1u;
        if (sh->ctx.set_haptics) sh->ctx.set_haptics(&sh->ctx, st->haptics_on != 0u);
        if (st->haptics_on && sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_DOUBLE);
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
        sh->dirty = true;
        return true;
    }

    /* Subboard/Settings card -> close CC first, then open unified System Settings */
    if (mp_ui_hit_rect(x, y, 246, 156, 214, 90)) {
        mp_shell_set_cc(sh, false);
        mp_shell_open_settings(sh, MP_SET_PAGE_ROOT);
        return true;
    }

    /* Bind the action to the task that was visible at touch-down. */
    if (mp_ui_hit_rect(x, y, 16, CC_VBAR_Y, 212, 196)) {
        mp_task_id_t id = sh->cc_task;
        if (id != sh->cc_pressed_task || (id && !task_active(&sh->bg, id, true))) return true;
        if (y < 368) mp_task_open(sh, id);
        else {
            switch (id) {
            case MP_TASK_FOCUS: mp_bg_pomo_toggle(&sh->bg); break;
            case MP_TASK_TIMER: mp_bg_timer_toggle(&sh->bg); break;
            case MP_TASK_SW: mp_bg_sw_toggle(&sh->bg); break;
            case MP_TASK_NOISE: mp_bg_noise_toggle(&sh->bg); break;
            case MP_TASK_RADIO: mp_bg_radio_toggle(&sh->bg); break;
            case MP_TASK_NETEASE: mp_bg_ncm_toggle(&sh->bg); break;
            default:
                mp_bg_noise_start(&sh->bg, st->noise_timer_min);
                sh->cc_task = MP_TASK_NOISE;
                break;
            }
        }
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        sh->dirty = true;
        return true;
    }
    /* Tap remaining top header area closes CC */
    if (y < 54) {
        mp_shell_set_cc(sh, false);
        return true;
    }
    return false;
}
