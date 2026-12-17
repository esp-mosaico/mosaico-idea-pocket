// SPDX-License-Identifier: Apache-2.0
/**
 * Official mosaico-ui 22-home screen:
 *  - Top status bar (48px)
 *  - Hero card 454x209 r40 #242425 @(13, 64):
 *      Left info block (tap to cycle Date / Countdown / Bg Timer / Battery)
 *      Right live two-face 169x169 analog watch dial @(282, 82) (tap -> Clock, hold -> cycle skin)
 *  - Bottom 3 pinned 118x118 white circular medallion apps (cy=356, cx=88/240/392)
 *  - Page dots indicator (page 0 of 7: Home + 6 Desktop pages)
 */
#include "mp_shell.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"
#include "mosaico_product_manifest.h"

#include <stdio.h>

static const char *const k_wday_zh[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
static const char *const k_wday_en[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

static const int k_quick_cx[3] = {88, 240, 392};
#define HOME_QUICK_CY  350
#define HOME_QUICK_DIA 118

static void build_hero_subline(const mp_shell_t *sh, char *line1, size_t c1, char *line2, size_t c2)
{
    const mp_sensors_t *s = &sh->sensors;
    const mp_store_t *st = sh->store;
    const mp_bg_t *bg = &sh->bg;
    bool en = st->lang_en != 0;

    if (sh->home_hero_mode == 2 || (sh->home_hero_mode == 0 && mp_bg_any_active(bg))) {
        mp_task_id_t id = mp_task_next(bg, MP_TASK_NONE, 1);
        if (id) {
            mp_task_label(sh, id, line1, c1, line2, c2);
            return;
        }
    }

    if (sh->home_hero_mode == 1) {
        for (int i = 0; i < MP_COUNTDOWN_MAX; i++) {
            if (st->countdowns[i].used) {
                snprintf(line1, c1, "%s", st->countdowns[i].label[0] ? st->countdowns[i].label : (en ? "Countdown" : "倒数日"));
                snprintf(line2, c2, "%04u.%02u.%02u",
                         (unsigned)st->countdowns[i].year,
                         (unsigned)st->countdowns[i].month,
                         (unsigned)st->countdowns[i].day);
                return;
            }
        }
        snprintf(line1, c1, en ? "COUNTDOWN" : "倒数日");
        snprintf(line2, c2, en ? "Tap Calendar" : "在日历中添加");
        return;
    }

    if (sh->home_hero_mode == 3) {
        snprintf(line1, c1, en ? "POWER · AI" : "电量 · 小智");
        snprintf(line2, c2, "%u%% · %s",
                 (unsigned)s->battery_pct,
                 s->wifi_online ? (en ? "Online" : "在线") : (en ? "Offline" : "离线"));
        return;
    }

    /* Default mode 0: Date + Weekday + Actionable Alarm/Battery/Online summary */
    uint8_t wd = s->weekday % 7u;
    if (en) {
        snprintf(line1, c1, "%s · %02u/%02u", k_wday_en[wd], (unsigned)s->month, (unsigned)s->day);
    } else {
        snprintf(line1, c1, "%u月%u日 · %s", (unsigned)s->month, (unsigned)s->day, k_wday_zh[wd]);
    }
    int active_al = -1;
    for (int i = 0; i < 2; i++) {
        if (st->alarms[i].enabled) { active_al = i; break; }
    }
    if (active_al >= 0) {
        snprintf(line2, c2, en ? "Alarm %02u:%02u" : "闹钟 %02u:%02u",
                 (unsigned)st->alarms[active_al].hour, (unsigned)st->alarms[active_al].minute);
    } else if (s->camera_wrong_slot) {
        snprintf(line2, c2, en ? "Move Cam to Left" : "相机请插左侧插槽");
    } else if (s->xiaozhi_binding_state == (uint8_t)MP_XZ_BIND_REQUIRED) {
        snprintf(line2, c2, en ? "Link XiaoZhi" : "待绑定小智 · 点小智");
    } else if (s->camera_ready && s->xiaozhi_ready) {
        snprintf(line2, c2, en ? "Cam · AI Ready" : "相机 · 小智就绪");
    } else if (s->camera_ready) {
        snprintf(line2, c2, en ? "Bat %u%% · Cam Ready" : "电量 %u%% · 相机就绪", (unsigned)s->battery_pct);
    } else if (s->xiaozhi_ready) {
        snprintf(line2, c2, en ? "Bat %u%% · AI Ready" : "电量 %u%% · 小智就绪", (unsigned)s->battery_pct);
    } else {
        snprintf(line2, c2, en ? "Bat %u%% · Tap Info" : "电量 %u%% · 点按切换", (unsigned)s->battery_pct);
    }
}

void mp_home_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    const mp_sensors_t *s = &sh->sensors;
    const mp_store_t *st = sh->store;
    bool en = st->lang_en != 0;

    mp_canvas_clear(fb, MP_C_BG);

    /* Top official status bar: show current firmware version (e.g. v1.1.1). */
    char top_lbl[32];
    snprintf(top_lbl, sizeof(top_lbl), "v%s", mosaico_product_manifest_contract.product_version);
    mp_status_info_t st_info = {
        .hour = s->hour,
        .minute = s->minute,
        .second = s->second,
        .battery_pct = s->battery_pct,
        .charging = s->charging,
        .wifi_online = s->wifi_online,
        .battery_valid = s->battery_valid,
        .usb_connected = s->usb_connected,
        .wifi_rssi = s->wifi_rssi,
        .xiaozhi_ready = s->xiaozhi_ready,
        .muted = st->muted != 0,
        .haptics_on = st->haptics_on != 0,
        .bg_timer_active = mp_bg_any_active(&sh->bg),
        .left_label = top_lbl,
    };
    mp_ui_status_bar(fb, &st_info);

    /* Official 22-home Hero card: 454x206 r40 #191B1D @(13, 62) */
    mp_gfx_fill_round_rect(fb, 13, 62, 454, 206, 40, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 13, 62, 454, 206, 40, 1, MP_C_GRAY5, 190);

    /* Left column inside Hero card: orange brand dot + 4-mode cycle dots + digital time */
    mp_gfx_fill_round_rect(fb, 36, 84, 12, 12, 3, MP_C_ORANGE);
    mp_font_draw(fb, MP_FONT_SM, 56, 80, "Mosaico Pocket", MP_C_TEXT_TER, 255);
    for (int d = 0; d < 4; d++) {
        mp_gfx_fill_circle(fb, 218.0f + (float)d * 10.0f, 90.0f,
                           (sh->home_hero_mode == (uint8_t)d) ? 3.2f : 2.2f,
                           (sh->home_hero_mode == (uint8_t)d) ? MP_C_ORANGE : MP_C_GRAY5, 255);
    }

    char hm[16];
    snprintf(hm, sizeof(hm), "%02u:%02u", (unsigned)s->hour, (unsigned)s->minute);
    mp_font_draw(fb, MP_FONT_DISP_48, 34, 112, hm, MP_C_WHITE, 255);

    char line1[40], line2[40];
    build_hero_subline(sh, line1, sizeof(line1), line2, sizeof(line2));
    mp_font_draw(fb, MP_FONT_BODY, 36, 176, line1, MP_C_TEXT_TER, 255);

    /* High-contrast status pill */
    bool showing_bg = mp_bg_any_active(&sh->bg) && (sh->home_hero_mode == 0 || sh->home_hero_mode == 2);
    mp_gfx_fill_round_rect(fb, 34, 214, 226, 36, 18, showing_bg ? MP_C_ORANGE : mp_rgb565_rgb(0x27, 0x2A, 0x2D));
    mp_font_draw_aligned(fb, MP_FONT_SM, 46, 223, 202, MP_ALIGN_LEFT,
                         line2, showing_bg ? MP_C_WHITE : MP_C_TEXT, 255);

    /* Right column inside Hero card: live two-face 169x169 analog watch dial @(282, 82) */
    int dial_x = 282, dial_y = 82, dial_sz = 169;
    if (sh->home_watch_pressed) {
        mp_gfx_stroke_round_rect(fb, dial_x - 3, dial_y - 3, dial_sz + 6, dial_sz + 6, 28, 2, MP_C_ORANGE, 220);
    }
    mp_ui_watch_dial(fb, dial_x, dial_y, dial_sz,
                     sh->home_regulator ? MP_WATCH_MINIMAL : MP_WATCH_ORANGE,
                     s->hour, s->minute, s->second);

    /* Bottom 3 exclusive circular medallion apps (zero duplication with Desktop Page 1!) */
    for (int i = 0; i < 3; i++) {
        mp_app_id_t aid = (mp_app_id_t)st->home_quick[i];
        const mp_app_desc_t *desc = mp_app_get(aid);
        if (!desc) {
            mp_gfx_stroke_circle(fb, k_quick_cx[i], HOME_QUICK_CY, 51, 2, MP_C_GRAY5, 255);
            mp_font_draw_aligned(fb, MP_FONT_LG, k_quick_cx[i]-42, HOME_QUICK_CY-18, 84, MP_ALIGN_CENTER, "+", MP_C_GRAY4, 255);
            continue;
        }
        bool pressed = (sh->pressed_slot == i);
        mp_icon_draw_medallion(fb, desc->icon, k_quick_cx[i], HOME_QUICK_CY, HOME_QUICK_DIA, pressed);
        const char *lbl = en ? desc->name_en : desc->name_zh;
        if (!en && aid == MP_APP_SETTINGS) lbl = "设置";
        mp_font_draw_aligned(fb, MP_FONT_SM, k_quick_cx[i] - 68, HOME_QUICK_CY + 65, 136,
                             MP_ALIGN_CENTER, lbl, MP_C_WHITE, 255);
    }

    /* Bottom page dots (slot 0 = Home, slots 1..6 = 6 app pages) */
    mp_ui_page_dots(fb, 0, mp_layout_pages(sh->store) + 1);
}

void mp_home_tap(mp_shell_t *sh, int x, int y)
{
    /* Watch dial -> open Clock app */
    if (mp_ui_hit_rect(x, y, 276, 76, 184, 184)) {
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        if (!mp_layout_hidden(sh->store, MP_APP_CLOCK)) mp_shell_open_app(sh, MP_APP_CLOCK, 0);
        else {
            mp_switcher_show(sh);
            sh->removed_view = true;
            while (sh->card_index < MP_APP_LIMIT &&
                   mp_layout_nth(sh->store, sh->card_index, true) != MP_APP_CLOCK) ++sh->card_index;
        }
        return;
    }
    /* Hero left area -> cycle info view (or jump to active background app if tapped pill) */
    if (mp_ui_hit_rect(x, y, 13, 64, 260, 209)) {
        if ((sh->home_hero_mode == 0 || sh->home_hero_mode == 2) &&
            mp_ui_hit_rect(x, y, 34, 212, 224, 44) && mp_bg_any_active(&sh->bg)) {
            mp_task_open(sh, mp_task_next(&sh->bg, MP_TASK_NONE, 1));
            return;
        }
        sh->home_hero_mode = (uint8_t)((sh->home_hero_mode + 1u) % 4u);
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        sh->dirty = true;
        return;
    }
    /* Bottom 3 circular quick apps */
    for (int i = 0; i < 3; i++) {
        int dx = x - k_quick_cx[i];
        int dy = y - HOME_QUICK_CY;
        if (dx * dx + dy * dy <= 70 * 70) {
            mp_app_id_t aid = (mp_app_id_t)sh->store->home_quick[i];
            if (aid >= MP_APP_LIMIT) { mp_editor_begin(sh, x, y); return; }
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
            mp_shell_resume_app(sh, aid);
            return;
        }
    }
    /* Tap bottom dots -> jump to Desktop Page 1 */
    if (y >= 440) {
        mp_shell_open_desktop(sh, 0);
    }
}

void mp_home_toggle_face(mp_shell_t *sh)
{
    if (!sh) return;
    sh->home_regulator = !sh->home_regulator;
    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_DOUBLE);
    mp_shell_toast(sh, sh->home_regulator ? "Orbital Regulator" : "Mosaico Tapisserie");
    sh->dirty = true;
}

void mp_home_long_press(mp_shell_t *sh, int x, int y)
{
    if (mp_ui_hit_rect(x, y, 276, 76, 184, 184)) {
        mp_home_toggle_face(sh);
        return;
    }
    mp_editor_begin(sh, x, y);
}
