// SPDX-License-Identifier: Apache-2.0
/* Included only in mp_sim_headless. The template bodies also ship in new-app. */
#pragma once
#include "mp_compact_ui.h"
#include "mp_review.h"

static void gallery_save(mp_canvas_t *fb, const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    save_ppm(path, fb->pixels, MP_LCD_W, MP_LCD_H);
}

static void gallery(mp_shell_t *sh, mp_canvas_t *fb, const char *dir, bool en)
{
    const struct { unsigned value; } demo = {37}, *s = &demo;
    const char *value = "37";
    const char *names[] = {"tool", "dashboard", "control", "list", "immersive"};
    const char *zh[] = {"工具", "数据仪表", "控制", "列表", "全屏画布"};
    for (int i = 0; i < 5; ++i) {
        mp_canvas_clear(fb, MP_C_BG);
        switch (i) {
        case 0: {
#include "../tools/templates/tool.inc"
            break;
        }
        case 1: {
#include "../tools/templates/dashboard.inc"
            break;
        }
        case 2: {
#include "../tools/templates/control.inc"
            break;
        }
        case 3: {
#include "../tools/templates/list.inc"
            break;
        }
        case 4: {
#include "../tools/templates/immersive.inc"
            break;
        }
        }
        mp_ui_header(fb, en ? names[i] : zh[i], true, en ? "Reset" : "重置");
        mp_ui_action(fb, (mp_box_t){32,348,416,88}, en ? "Add one" : "增加一次", MP_ACTION_PRIMARY, false);
        gallery_save(fb, dir, names[i]);
    }
    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? "Actions" : "操作按钮", true, NULL);
    const char *buttons[][2] = {{"继续","Continue"},{"返回","Back"},{"删除","Delete"},{"已停用","Disabled"}};
    for (int i = 0; i < 4; ++i) {
        mp_ui_action(fb, (mp_box_t){24,78+i*94,210,84}, buttons[i][en], i, false);
        mp_ui_action(fb, (mp_box_t){246,78+i*94,210,84}, buttons[i][en], i, true);
    }
    gallery_save(fb, dir, "actions");
    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? "States" : "界面状态", true, NULL);
    for (int i = 0; i <= MP_STATE_DENIED; ++i)
        mp_ui_state(fb, (mp_box_t){24,66+i*64,432,58}, i, en);
    gallery_save(fb, dir, "states");
    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? "Controls" : "控制组件", true, NULL);
    mp_ui_toggle(fb, 52, 94, false);
    mp_ui_toggle(fb, 304, 94, true);
    mp_ui_slider_24(fb, 12, 180, en ? "Volume" : "音量", "65%", 65);
    const int32_t samples[] = {10, 11, 15, 14, 20, 23};
    mp_ui_trend(fb, (mp_box_t){36,270,408,90}, samples, 6, MP_C_OK);
    const char *tabs[] = {en ? "Day" : "日",en ? "Week" : "周",en ? "Month" : "月"};
    mp_ui_bottom_tabs(fb, tabs, 3, 1);
    gallery_save(fb, dir, "controls");
    mp_notify_post(&sh->ctx, MP_APP_PLANT, 1, 0, en ? "Your flower has bloomed" : "你的花开了", NULL);
    mp_notify_post(&sh->ctx, MP_APP_FOCUS, 1, 0, en ? "Focus complete" : "专注结束", en ? "Time to rest" : "休息一下吧");
    mp_notify_delivered(&sh->ctx, 0, mp_bg_timer_title(en));
    mp_shell_set_cc(sh, true);
    snap(sh, fb, dir, "control-center");
    mp_cc_tap(sh, 332, 30);
    snap(sh, fb, dir, "notifications");
    sh->notices.clear = true;
    snap(sh, fb, dir, "confirm");
    mp_shell_set_cc(sh, false);
    mp_shell_open_settings(sh, MP_SET_PAGE_NOTIFICATIONS);
    snap(sh, fb, dir, "permissions");
    mp_shell_close_settings(sh);
    sh->sensors.battery_valid = true;
    sh->sensors.battery_pct = 20;
    mp_shell_tick(sh, 100, 100);
    mp_shell_tick(sh, 3200, 100);
    snap(sh, fb, dir, "battery-banner");
    sh->sensors.battery_pct = 10;
    mp_shell_tick(sh, 3300, 100);
    mp_shell_tick(sh, 6400, 100);
    snap(sh, fb, dir, "battery-alert");
}
