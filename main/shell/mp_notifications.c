// SPDX-License-Identifier: Apache-2.0
#include "mp_shell.h"
#include "mp_vibe_icons.h"
#include "mp_theme.h"
#include "mp_mcp_tools.h"

#include <stdio.h>
#include <stdlib.h>

#define ROW_TOP 86
#define ROW_H 108
#define ROW_END 454
static const mp_box_t cancel = {44, 276, 188, 96};
static const mp_box_t accept = {248, 276, 188, 96};
static const mp_box_t ok = {44, 276, 392, 96};
static const mp_box_t banner_box = {20, 64, 440, 88};

static bool banner_visible(const mp_shell_t *sh)
{
    const mp_notifications_t *n = &sh->bg.notifications;
    return n->banner && !n->banner_waiting && !sh->notices.dialog && !sh->notices.open &&
           !sh->bg.system_notice && !sh->voice_overlay_open && !sh->cc_open && !sh->settings_open &&
           !sh->switcher_open && !sh->editing && !sh->bg.has_active_alert && !sh->toast_msg[0] &&
           sh->view != MP_SHELL_AOD;
}

static int find_item(const mp_notifications_t *n, uint32_t serial)
{
    for (int i = 0; i < n->count; ++i)
        if (n->entries[i].serial == serial) return i;
    return -1;
}

static int max_scroll(const mp_notifications_t *n)
{
    return mp_clampi(n->count * ROW_H - ROW_END + ROW_TOP, 0, MP_NOTICE_LIMIT * ROW_H);
}

void mp_notifications_tick(mp_shell_t *sh)
{
    mp_notifications_t *n = &sh->bg.notifications;
    if (sh->notices.open) {
        if (!sh->notices.down && !sh->notices.clear && !sh->bg.has_active_alert &&
            mp_ui_scroll_coast(&sh->notices.motion, &sh->notices.scroll, max_scroll(n), sh->ctx.now_ms))
            sh->dirty = true;
        if (sh->notices.scroll > max_scroll(n)) sh->notices.scroll = max_scroll(n);
        n->banner = 0;
        return;
    }
    if (!n->banner) return;
    int index = find_item(n, n->banner);
    if (index < 0 || (!n->entries[index].system && mp_bg_is_dnd_now(sh->store, sh->sensors.hour))) {
        n->banner = 0;
        sh->dirty = true;
        return;
    }
    if (!n->banner_waiting && (int32_t)(sh->ctx.now_ms - n->banner_until) >= 0) {
        n->banner = 0;
        sh->dirty = true;
    } else if (n->banner_waiting && !sh->touch.down && !sh->system_covered &&
               !(sh->active_desc && (sh->active_desc->flags & MP_APP_FLAG_DEFER_ALERT))) {
        n->banner_waiting = false;
        if (!banner_visible(sh)) { n->banner_waiting = true; return; }
        n->banner_until = sh->ctx.now_ms + 3000u;
        if (sh->store->haptics_on && sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_SOFT);
        sh->dirty = true;
    }
}

bool mp_dialog_confirm(mp_ctx_t *ctx, uint16_t token, const char *title, const char *text, bool danger)
{
    mp_shell_t *sh = ctx ? ctx->owner : NULL;
    if (!sh || !title || !sh->active_desc || !sh->active_desc->on_dialog || sh->notices.dialog ||
        sh->bg.has_active_alert || sh->cc_open || sh->settings_open || sh->switcher_open ||
        sh->bg.system_notice || sh->system_covered) return false;
    mp_shell_cancel_touch(sh);
    sh->notices.dialog = true;
    sh->notices.danger = danger;
    sh->notices.token = token;
    snprintf(sh->notices.title, sizeof(sh->notices.title), "%s", title);
    snprintf(sh->notices.detail, sizeof(sh->notices.detail), "%s", text ? text : "");
    mp_mcp_context_changed();
    sh->dirty = true;
    return true;
}

static void finish_dialog(mp_shell_t *sh, bool confirmed)
{
    if (sh->notices.clear) {
        if (confirmed) mp_notify_clear(&sh->bg.notifications);
        sh->notices.clear = false;
    } else if (sh->notices.dialog) {
        sh->notices.dialog = false;
        mp_mcp_context_changed();
        if (sh->active_desc && sh->active_desc->on_dialog)
            sh->active_desc->on_dialog(&sh->ctx, sh->app_arena, sh->notices.token, confirmed);
    }
    sh->dirty = true;
}

bool mp_notifications_back(mp_shell_t *sh)
{
    if (sh->notices.clear || sh->notices.dialog) finish_dialog(sh, false);
    else if (sh->notices.open) sh->notices.open = false;
    else return false;
    mp_shell_cancel_touch(sh);
    sh->dirty = true;
    return true;
}

static void open_item(mp_shell_t *sh, int i)
{
    if (i < 0) return;
    mp_notice_t *item = &sh->bg.notifications.entries[i];
    item->unread = false;
    sh->bg.notifications.banner = 0;
    sh->dirty = true;
    if (!mp_app_get(item->app)) return;
    if (sh->cc_open) mp_shell_set_cc(sh, false);
    sh->ctx.open_app(&sh->ctx, item->app, item->tab);
}

bool mp_notifications_pointer(mp_shell_t *sh, bool down, int x, int y)
{
    mp_notifications_t *n = &sh->bg.notifications;
    bool dialog = sh->notices.clear || sh->notices.dialog;
    if (!sh->notices.down && !sh->notices.open && !dialog &&
        !(down && !sh->touch.down && banner_visible(sh) && mp_box_hit(banner_box, x, y))) return false;
    if (!sh->notices.down) {
        if (!down) return true;
        sh->notices.down = true;
        sh->notices.moved = false;
        sh->notices.sx = x;
        sh->notices.sy = y;
        sh->notices.start = sh->notices.scroll;
        sh->notices.motion = (mp_scroll_t){.sampled_ms = sh->ctx.now_ms};
        int row = (y - ROW_TOP + sh->notices.scroll) / ROW_H;
        sh->notices.item = !sh->notices.open ? n->banner :
            y >= ROW_TOP && y < ROW_END && row >= 0 && row < n->count ? n->entries[row].serial : 0;
        return true;
    }
    int dx = x - sh->notices.sx, dy = y - sh->notices.sy;
    if (abs(dx) >= 12 || abs(dy) >= 12) sh->notices.moved = true;
    bool tap = !sh->notices.moved;
    if (!dialog && sh->notices.open && sh->notices.sy >= ROW_TOP && abs(dy) > abs(dx)) {
        int next = mp_clampi(sh->notices.start - dy, 0, max_scroll(n));
        if (next != sh->notices.scroll)
            mp_ui_scroll_drag(&sh->notices.motion, next - sh->notices.scroll, sh->ctx.now_ms);
        if (down) mp_shell_detent(&sh->ctx, sh->notices.scroll, next, ROW_H / 2, 0, max_scroll(n));
        sh->notices.scroll = next;
        sh->dirty = true;
    }
    if (down) return true;
    sh->notices.down = false;
    sh->dirty = true;
    int row = find_item(n, sh->notices.item);
    if (dialog) {
        if (tap && mp_box_hit(cancel, sh->notices.sx, sh->notices.sy) && mp_box_hit(cancel, x, y))
            finish_dialog(sh, false);
        else if (tap && mp_box_hit(accept, sh->notices.sx, sh->notices.sy) && mp_box_hit(accept, x, y))
            finish_dialog(sh, true);
    } else if (!sh->notices.open) {
        if (tap && sh->notices.item == n->banner) open_item(sh, row);
        else if (dy < -24) n->banner = 0;
    } else if ((sh->notices.sx < 60 && dx >= 80 && dx > abs(dy)) || (tap && y < ROW_TOP && x < MP_NAV_BACK_W)) {
        mp_notifications_back(sh);
    } else if (sh->notices.sy >= 448 && dy < -60) {
        mp_shell_set_cc(sh, false);
    } else if (tap && y < ROW_TOP && x >= MP_NAV_ACTION_X && n->count) {
        sh->notices.clear = true;
    } else if (row >= 0 && dx < -72 && -dx > abs(dy)) {
        mp_notify_delete(n, row);
        sh->notices.scroll = mp_clampi(sh->notices.scroll, 0, max_scroll(n));
    } else if (tap) open_item(sh, row);
    return true;
}

static void render_list(mp_shell_t *sh, mp_canvas_t *fb, bool en)
{
    const mp_notifications_t *n = &sh->bg.notifications;
    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? "Notifications" : "通知中心", true, n->count ? (en ? "Clear" : "清除全部") : NULL);
    if (!n->count) {
        mp_ui_bell(fb, 240, 204, 0);
        mp_ui_label(fb, (mp_box_t){28,232,424,52}, MP_TYPE_LABEL, MP_ALIGN_CENTER,
                    en ? "No notifications" : "暂无通知", MP_C_TEXT_SEC);
    }
    mp_rect_t old = fb->clip;
    mp_canvas_set_clip(fb, 0, ROW_TOP, 480, ROW_END - ROW_TOP);
    for (int i = 0; i < n->count; ++i) {
        int y = ROW_TOP + i * ROW_H - sh->notices.scroll;
        if (y + ROW_H < ROW_TOP || y >= ROW_END) continue;
        const mp_notice_t *item = &n->entries[i];
        const mp_app_desc_t *app = mp_app_get(item->app);
        mp_gfx_fill_round_rect(fb, 20, y, 440, 98, MP_RADIUS_CARD_L, MP_C_CARD);
        mp_gfx_stroke_round_rect(fb, 20, y, 440, 98, MP_RADIUS_CARD_L, 1, MP_C_GRAY5, MP_BORDER_CARD_A);
        if (app) mp_icon_draw_medallion(fb, app->icon, 59, y+49, 48, false);
        else mp_vibe_icon(fb, MP_VI_LOW, 58, y + 48);
        if (item->unread) mp_gfx_fill_circle(fb, 78, y+26, 6, MP_C_ORANGE, 255);
        const char *name = app ? (en ? app->name_en : app->name_zh) : (en ? "System" : "系统");
        mp_ui_label(fb, (mp_box_t){98,y+6,262,26}, MP_TYPE_CAPTION, MP_ALIGN_LEFT, name, MP_C_TEXT_TER);
        char when[12];
        snprintf(when, sizeof(when), "%02u:%02u", item->hour, item->minute);
        mp_ui_label(fb, (mp_box_t){362,y+6,76,26}, MP_TYPE_CAPTION, MP_ALIGN_RIGHT, when, MP_C_TEXT_SEC);
        mp_ui_label(fb, (mp_box_t){98,y+32,340,36}, MP_TYPE_LABEL, MP_ALIGN_LEFT, item->title, MP_C_TEXT);
        mp_ui_label(fb, (mp_box_t){98,y+65,340,26}, MP_TYPE_CAPTION, MP_ALIGN_LEFT, item->detail, MP_C_TEXT_SEC);
    }
    fb->clip = old;
    int max = max_scroll(n);
    if (max) mp_gfx_fill_round_rect(fb, 466, ROW_TOP + 300 * sh->notices.scroll / max, 4, 60, 2, MP_C_GRAY4);
}

void mp_notifications_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    bool en = sh->ctx.lang_en;
    if (sh->notices.open) render_list(sh, fb, en);
    bool low = sh->bg.has_active_alert && sh->bg.active_alert.kind == MP_ALERT_BATTERY;
    if (sh->bg.system_notice || (sh->bg.has_active_alert && !low)) return;
    if (low || sh->notices.dialog || sh->notices.clear) {
        const char *title = low ? sh->bg.active_alert.title :
            sh->notices.clear ? (en ? "Clear notifications?" : "清除全部通知？") : sh->notices.title;
        const char *detail = low ? sh->bg.active_alert.detail :
            sh->notices.clear ? (en ? "Scheduled reminders stay active." : "已设定的闹钟和提醒会继续运行") : sh->notices.detail;
        mp_gfx_fill_rect_a(fb, 0, 0, 480, 480, MP_C_BG, 185);
        mp_gfx_fill_round_rect(fb, 20, 96, 440, 304, MP_RADIUS_PAGE, MP_C_CARD);
        mp_gfx_stroke_round_rect(fb, 20, 96, 440, 304, MP_RADIUS_PAGE, 1, MP_C_GRAY5, MP_BORDER_FLOAT_A);
        mp_ui_label(fb, (mp_box_t){40,116,400,64}, MP_TYPE_TITLE, MP_ALIGN_CENTER, title, low ? MP_C_DANGER_TEXT : MP_C_TEXT);
        mp_font_draw_wrapped(fb, MP_TYPE_LABEL, 52, 184, 376, 2, detail, MP_C_TEXT_TER, 255);
        if (low) mp_ui_action(fb, ok, en ? "OK" : "知道了", MP_ACTION_PRIMARY, false);
        else {
            mp_ui_action(fb, cancel, en ? "Cancel" : "取消", MP_ACTION_SECONDARY, false);
            mp_ui_action(fb, accept, sh->notices.clear ? (en ? "Clear" : "清除") : (en ? "Confirm" : "确认"),
                         sh->notices.clear || sh->notices.danger ? MP_ACTION_DANGER : MP_ACTION_PRIMARY, false);
        }
    } else if (banner_visible(sh)) {
        int i = find_item(&sh->bg.notifications, sh->bg.notifications.banner);
        if (i < 0) return;
        const mp_notice_t *item = &sh->bg.notifications.entries[i];
        mp_gfx_fill_round_rect(fb, 20, 64, 440, 88, MP_RADIUS_CARD_L, MP_C_HERO);
        mp_gfx_stroke_round_rect(fb, 20, 64, 440, 88, MP_RADIUS_CARD_L, 1, MP_C_GRAY5, MP_BORDER_FLOAT_A);
        if (item->app == MP_APP_NONE) mp_vibe_icon(fb, MP_VI_LOW, 60, 108);
        else mp_icon_draw_medallion(fb, mp_app_get(item->app)->icon, 60, 108, 48, false);
        mp_ui_label(fb, (mp_box_t){100,74,336,36}, MP_TYPE_LABEL, MP_ALIGN_LEFT, item->title, MP_C_TEXT);
        mp_ui_label(fb, (mp_box_t){100,110,336,32}, MP_TYPE_CAPTION, MP_ALIGN_LEFT, item->detail, MP_C_TEXT_TER);
    }
}
