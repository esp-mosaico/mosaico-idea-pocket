// SPDX-License-Identifier: Apache-2.0
/* Shared keys are listed without loading their values. Read a single value
 * only on explicit reveal/edit. Never put the value into a toast or log. */
#include "mp_settings_shared.h"
#include "mp_theme.h"
#include "mp_ui.h"
#include "mp_vibe_icons.h"
#include <stdio.h>
#include <string.h>

enum { NEW_KEY, NEW_VALUE, CHANGE_KEY, CHANGE_VALUE };
enum { TOP = 96, ROW = 76, SYSTEM_KEYS = 6 };
static const uint8_t destinations[] = {
    MP_SET_PAGE_DISPLAY, MP_SET_PAGE_DISPLAY, MP_SET_PAGE_LANGUAGE,
    MP_SET_PAGE_WIFI, MP_SET_PAGE_WIFI, MP_SET_PAGE_DISPLAY
};
static const char *const labels[][2] = {
    {"屏幕亮度","Brightness"}, {"触感反馈","Haptic Feedback"}, {"系统语言","Language"},
    {"无线网络","Wi-Fi network"}, {"无线网络密码","Wi-Fi password"}, {"自动熄屏","Screen off"}
};

static void clear_draft(mp_settings_ui_t *ui)
{
    memset(ui->draft, 0, sizeof(ui->draft));
    ui->keyboard = 0;
    ui->reveal = false;
}

static void move_to(mp_settings_ui_t *ui, uint8_t page)
{
    ui->motion = (mp_scroll_t){0};
    ui->page = page;
    ui->scroll_y = page == MP_SET_PAGE_SHARED ? ui->shared_scroll : 0;
    ui->reveal = false;
}

static void notify(mp_ctx_t *ctx, const char *zh, const char *en)
{
    if (ctx->toast) ctx->toast(ctx, ctx->store->lang_en ? en : zh);
}

bool mp_shared_submit(mp_ctx_t *ctx, mp_settings_ui_t *ui, mp_vibe_op_t op, const char *value)
{
    if (ui->waiting || !mp_vibe_begin(op, ui->key, value)) {
        notify(ctx, "系统忙，请重试", "Busy, please retry");
        return false;
    }
    ui->pending = op;
    ui->waiting = true;
    return true;
}

void mp_shared_open(mp_ctx_t *ctx, mp_settings_ui_t *ui, uint8_t page)
{
    ui->shared_scroll = 0;
    ui->info_loaded = false;
    move_to(ui, page);
    mp_shared_submit(ctx, ui, MP_VIBE_LIST, NULL);
}

int mp_shared_height(const mp_ctx_t *ctx)
{
    const mp_settings_ui_t *ui = ctx->owner ? &ctx->owner->settings_ui : NULL;
    return (SYSTEM_KEYS + (ui ? ui->info.count : 0)) * ROW + 170;
}

static void return_to_keys(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    clear_draft(ui);
    memset(ui->key, 0, sizeof(ui->key));
    int max = mp_shared_height(ctx) - 368;
    if (ui->shared_scroll > max) ui->shared_scroll = (int16_t)max;
    move_to(ui, MP_SET_PAGE_SHARED);
}

bool mp_shared_back(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    if (ui->waiting) {
        if (ui->pending != MP_VIBE_LIST && ui->pending != MP_VIBE_READ) return true;
        mp_vibe_discard();
        ui->waiting = false;
    }
    if (ui->page == MP_SET_PAGE_EDIT && ui->editor == NEW_VALUE) {
        clear_draft(ui);
        strcpy(ui->draft, ui->key);
        ui->editor = NEW_KEY;
        return true;
    }
    if (ui->page == MP_SET_PAGE_DELETE ||
        (ui->page == MP_SET_PAGE_EDIT && ui->editor != NEW_KEY)) {
        clear_draft(ui);
        move_to(ui, MP_SET_PAGE_DETAIL);
        return true;
    }
    if (ui->page == MP_SET_PAGE_DETAIL || ui->page == MP_SET_PAGE_EDIT ||
        ui->return_page == MP_SET_PAGE_SHARED) {
        ui->return_page = 0;
        return_to_keys(ctx, ui);
        return true;
    }
    if (ui->return_page) {
        move_to(ui, ui->return_page);
        ui->scroll_y = ui->return_scroll;
        ui->return_page = 0;
        return true;
    }
    return false;
}

void mp_shared_tick(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    if (!ui->waiting) return;
    mp_vibe_result_t r = mp_vibe_take(&ui->info, ui->draft);
    if (r == MP_VIBE_WAIT) return;
    ui->waiting = false;
    if (ctx->owner) ctx->owner->dirty = true;
    if (r != MP_VIBE_OK) {
        if (r == MP_VIBE_FULL) notify(ctx, "共享信息已满", "Shared Info is full");
        else if (r == MP_VIBE_CONFLICT) notify(ctx, "字段已存在", "Key already exists");
        else if (r == MP_VIBE_INVALID) notify(ctx, "请检查字段和值", "Check key and value");
        else if (r == MP_VIBE_SIMULATED) notify(ctx, "模拟器不会重启", "Simulator stays open");
        else notify(ctx, "操作失败，请重试", "Failed, please retry");
        return;
    }
    ui->info_loaded = true;
    if (ui->pending == MP_VIBE_READ) {
        if (ui->page == MP_SET_PAGE_EDIT) ui->reveal = !mp_vibe_secret(ui->key);
        else ui->reveal = true;
    } else if (ui->pending != MP_VIBE_LIST) {
        if (ui->pending != MP_VIBE_PROMPT) return_to_keys(ctx, ui);
        notify(ctx, "已保存", "Saved");
    }
}

static void button_styled(mp_canvas_t *fb, int x, int y, int w, int h,
                          const char *label, bool on, bool dim)
{
    mp_gfx_fill_round_rect(fb, x, y, w, h, 14, on ? MP_C_TEXT : MP_C_HERO);
    if (!on) mp_gfx_stroke_round_rect(fb, x, y, w, h, 14, 1, MP_C_GRAY5, dim ? 55 : 95);
    mp_ui_label(fb, (mp_box_t){x, y, w, h}, MP_TYPE_CAPTION, MP_ALIGN_CENTER,
                label, on ? MP_C_BG : (dim ? MP_C_TEXT_SEC : MP_C_TEXT));
}

static void button(mp_canvas_t *fb, int x, int y, int w, int h, const char *label, bool on)
{
    button_styled(fb, x, y, w, h, label, on, false);
}

/* The same layout maps touches, labels and symbols on both language pages. */
static const char *const keypad[3][3] = {
    {"qwertyuiop", "asdfghjkl_", "zxcvbnm.-@"},
    {"QWERTYUIOP", "ASDFGHJKL_", "ZXCVBNM.-@"},
    {"1234567890", "!@#$%^&*()", "-_=/+?:,.;"}
};
static const char *const extra[3] = {"[]{}<>|~", "\\'\"'!\x60^:", " #$%&?@."};

static char key_at(int layout, int col, int row)
{
    if (layout == 3) return col < 8 ? extra[row][col] : ' ';
    return keypad[layout][row][col];
}

void mp_vibe_kbd_render(mp_canvas_t *fb, const mp_settings_ui_t *ui, bool en,
                        const char *hint_left, const char *hint_right, uint16_t hint_right_col,
                        const char *submit_label, bool submit_ready,
                        bool secret_mask, bool key_only)
{
    bool hide = secret_mask && !ui->reveal;
    if (hint_left && hint_left[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 97, 290, MP_ALIGN_LEFT,
                             hint_left, MP_C_TEXT_SEC, 255);
    }
    if (hint_right && hint_right[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 314, 97, 142, MP_ALIGN_RIGHT,
                             hint_right, hint_right_col, 255);
    }
    mp_gfx_fill_round_rect(fb, 22, 120, 436, 52, 14, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 22, 120, 436, 52, 14, 1, MP_C_GRAY5, MP_BORDER_CARD_A);

    char masked[68];
    const char *tail = ui->draft;
    if (hide) {
        size_t len = strlen(ui->draft);
        if (len > 32u) len = 32u;
        memset(masked, '*', len);
        masked[len] = '\0';
        tail = masked;
    }
    while (*tail && mp_font_measure(MP_FONT_BODY, tail) > 342) {
        do tail++; while (((unsigned char)*tail & 0xc0) == 0x80);
    }
    mp_font_draw_aligned(fb, MP_FONT_BODY, 34, 130, 348, MP_ALIGN_LEFT,
                         ui->waiting ? "..." : *tail ? tail : "_", MP_C_TEXT, 255);
    if (secret_mask) mp_vibe_icon(fb, hide ? MP_VI_EYE : MP_VI_HIDE, 425, 146);

    for (int row = 0; row < 3; ++row) for (int col = 0; col < 10; ++col) {
        char text[2] = {key_at(ui->keyboard, col, row), 0};
        bool allowed = !key_only || strchr("abcdefghijklmnopqrstuvwxyz0123456789_", text[0]);
        if (allowed && *text != ' ') button(fb, 12 + col * 46, 184 + row * 64, 42, 58, text, false);
    }
    button(fb, 20, 380, 86, 68, ui->keyboard == 0 ? (key_only ? "123" : "ABC") :
           ui->keyboard == 1 ? "123" : !key_only && ui->keyboard == 2 ? "#+=" : "abc", false);
    button(fb, 112, 380, 112, 68, key_only ? "_" : en ? "Space" : "空格", false);
    button(fb, 230, 380, 82, 68, "", false);
    mp_vibe_icon(fb, MP_VI_BACKSPACE, 271, 414);
    bool can_submit = submit_ready && !ui->waiting;
    button_styled(fb, 318, 380, 142, 68, submit_label, can_submit, !can_submit);
}

int mp_vibe_kbd_tap(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y,
                    size_t max_len, bool secret_mask, bool key_only, bool submit_ready)
{
    size_t n = strlen(ui->draft);
    char c = 0;
    if (y >= 120 && y < 172 && x >= 390 && secret_mask) {
        ui->reveal = !ui->reveal;
    } else if (y >= 184 && y < 376 && x >= 10 && x < 470) {
        c = key_at(ui->keyboard, (x - 10) / 46, (y - 184) / 64);
        if (c == ' ' || (key_only && !strchr("abcdefghijklmnopqrstuvwxyz0123456789_", c))) return 0;
    } else if (y >= 380 && y < 448 && x >= 20 && x < 460) {
        if (x < 110) ui->keyboard = key_only ? (ui->keyboard == 0 ? 2 : 0) : (ui->keyboard + 1) % 4;
        else if (x < 227) c = key_only ? '_' : ' ';
        else if (x < 315) {
            if (n) {
                do --n; while (n && ((unsigned char)ui->draft[n] & 0xc0) == 0x80);
                memset(ui->draft + n, 0, sizeof(ui->draft) - n);
            }
        } else {
            mp_shell_feedback(ctx);
            return submit_ready ? 1 : -1;
        }
    } else {
        return 0;
    }
    if (c && n < max_len && n + 1u < sizeof(ui->draft)) {
        ui->draft[n] = c;
        ui->draft[n + 1] = 0;
    }
    mp_shell_feedback(ctx);
    return 0;
}

static void draw_editor(mp_canvas_t *fb, const mp_settings_ui_t *ui, bool en)
{
    bool key = ui->editor == NEW_KEY || ui->editor == CHANGE_KEY;
    char hint[62];
    snprintf(hint, sizeof(hint), "%s   %u/%u", key ? "a-z   0-9   _" : ui->key,
             (unsigned)strlen(ui->draft), key ? 15u : 256u);
    mp_vibe_kbd_render(fb, ui, en, hint,
                       key ? NULL : (en ? "All IDEAs can read" : "所有 IDEA 可读"),
                       MP_C_ORANGE,
                       ui->editor == NEW_KEY ? (en ? "Next" : "下一步") : (en ? "Save" : "保存"),
                       *ui->draft != '\0',
                       !key && mp_vibe_secret(ui->key), key);
}

static void edit_key(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y)
{
    bool key = ui->editor == NEW_KEY || ui->editor == CHANGE_KEY;
    int action = mp_vibe_kbd_tap(ctx, ui, x, y,
                                 (key ? MP_SHARED_KEY : MP_SHARED_VALUE) - 1u,
                                 !key && mp_vibe_secret(ui->key), key,
                                 ui->draft[0] != '\0');
    if (action != 1) return;
    if (key && !mp_vibe_user_key(ui->draft)) {
        notify(ctx, "请使用其他字段名", "Reserved or invalid key");
        return;
    }
    if (ui->editor == NEW_KEY) {
        for (unsigned i = 0; i < ui->info.count; ++i)
            if (!strcmp(ui->info.keys[i], ui->draft)) {
                notify(ctx, "字段已存在", "Key already exists");
                return;
            }
        strcpy(ui->key, ui->draft);
        clear_draft(ui);
        ui->editor = NEW_VALUE;
    } else {
        mp_shared_submit(ctx, ui, ui->editor == CHANGE_KEY ? MP_VIBE_RENAME :
                         ui->editor == NEW_VALUE ? MP_VIBE_ADD : MP_VIBE_EDIT, ui->draft);
    }
}

void mp_shared_render(mp_ctx_t *ctx, const mp_settings_ui_t *ui, mp_canvas_t *fb)
{
    bool en = ctx->store->lang_en != 0;
    int y = TOP - ui->scroll_y;
    if (ui->page == MP_SET_PAGE_EDIT) { draw_editor(fb, ui, en); return; }
    if (ui->page == MP_SET_PAGE_DELETE) {
        mp_font_draw_aligned(fb, MP_FONT_LG, 24, 130, 432, MP_ALIGN_CENTER, ui->key, MP_C_TEXT, 255);
        mp_font_draw_wrapped(fb, MP_FONT_BODY, 32, 194, 416, 3,
            en ? "Removing this value affects every IDEA that uses it." : "删除后，使用这个字段的所有 IDEA 都将无法读取它。", MP_C_TEXT_SEC, 255);
        button(fb, 24, 344, 204, 94, en ? "Cancel" : "取消", true);
        button(fb, 244, 344, 212, 94, en ? "Delete" : "删除", false);
        return;
    }
    if (ui->page == MP_SET_PAGE_DETAIL) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 103, 432, MP_ALIGN_LEFT, ui->key, MP_C_TEXT, 255);
        button(fb, 24, 146, 432, 82, "", false);
        mp_font_draw_aligned(fb, MP_FONT_SM, 42, 175, 338, MP_ALIGN_LEFT, ui->waiting ? "..." :
             ui->reveal ? ui->draft : (en ? "Tap to reveal value" : "点按查看字段值"), MP_C_TEXT, 255);
        mp_vibe_icon(fb, ui->reveal ? MP_VI_HIDE : MP_VI_EYE, 418, 186);
        button(fb, 24, 252, 206, 80, en ? "Rename" : "重命名", false);
        button(fb, 248, 252, 208, 80, en ? "Edit value" : "编辑内容", true);
        button(fb, 24, 350, 432, 80, en ? "Delete key" : "删除字段", false);
        mp_vibe_icon(fb, MP_VI_TRASH, 62, 390);
        return;
    }
    if (!ui->info_loaded) {
        button(fb, 24, 130, 432, 80, ui->waiting ? "..." : en ? "Retry" : "重试", false);
        return;
    }
    char title[64];
    snprintf(title, sizeof(title), en ? "Custom keys    %u/16" : "自定义字段    %u/16", (unsigned)ui->info.count);
    mp_font_draw(fb, MP_FONT_SM, 26, y, title, MP_C_TEXT_SEC, 255);
    button(fb, 20, y + 34, 440, 70, en ? "New key" : "新建字段", false);
    mp_vibe_icon(fb, MP_VI_ADD, 56, y + 69);
    y += 114;
    for (int i = 0; i < ui->info.count + SYSTEM_KEYS; i++) {
        int sys = i - ui->info.count;
        if (sys == 0) {
            mp_font_draw(fb, MP_FONT_SM, 26, y + 7, en ? "System" : "系统", MP_C_TEXT_SEC, 255);
            y += 42;
        }
        if (y >= TOP - ROW && y < 464) {
            mp_gfx_fill_round_rect(fb, 16, y, 448, 68, 18, MP_C_CARD);
            mp_gfx_stroke_round_rect(fb, 16, y, 448, 68, 18, 1, MP_C_GRAY5, MP_BORDER_CARD_A);
            mp_vibe_icon(fb, sys < 0 ? MP_VI_KEY : sys == 1 ? MP_VI_HAPTIC : sys == 2 ?
                         MP_VI_LANGUAGE : sys == 3 || sys == 4 ? MP_VI_WIFI : MP_VI_DISPLAY, 52, y + 34);
            mp_font_draw_aligned(fb, MP_FONT_BODY, 92, y + 18, 310, MP_ALIGN_LEFT,
                                 sys < 0 ? ui->info.keys[i] : labels[sys][en], MP_C_TEXT, 255);
            mp_vibe_icon(fb, MP_VI_NEXT, 432, y + 34);
        }
        y += ROW;
    }
}

void mp_shared_tap(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y)
{
    if (ui->waiting) return;
    if (ui->page == MP_SET_PAGE_EDIT) { edit_key(ctx, ui, x, y); return; }
    if (x < 16 || x >= 464) return;
    if (ui->page == MP_SET_PAGE_DELETE) {
        if (y < 344 || y >= 438) return;
        if (x >= 244 && x < 456 && ui->start_x >= 244 && ui->start_y >= 344) mp_shared_submit(ctx, ui, MP_VIBE_REMOVE, NULL);
        else if (x >= 24 && x < 228) mp_shared_back(ctx, ui);
        return;
    }
    if (ui->page == MP_SET_PAGE_DETAIL) {
        if (y >= 146 && y < 228) {
            if (ui->reveal) clear_draft(ui);
            else mp_shared_submit(ctx, ui, MP_VIBE_READ, NULL);
        } else if (y >= 252 && y < 332 && (x < 230 || x >= 248)) {
            clear_draft(ui);
            ui->editor = x < 230 ? CHANGE_KEY : CHANGE_VALUE;
            if (ui->editor == CHANGE_KEY) strcpy(ui->draft, ui->key);
            else if (!mp_shared_submit(ctx, ui, MP_VIBE_READ, NULL)) return;
            move_to(ui, MP_SET_PAGE_EDIT);
        } else if (y >= 350 && y < 430) {
            clear_draft(ui);
            move_to(ui, MP_SET_PAGE_DELETE);
        } else return;
        mp_shell_feedback(ctx);
        return;
    }
    if (!ui->info_loaded) {
        if (y >= 130 && y < 210) mp_shared_submit(ctx, ui, MP_VIBE_LIST, NULL);
        return;
    }
    int cy = y - TOP + ui->scroll_y;
    ui->shared_scroll = ui->scroll_y;
    if (cy >= 34 && cy < 104) {
        if (ui->info.count >= MP_SHARED_MAX) {
            notify(ctx, "共享信息已满", "Shared Info is full");
            return;
        }
        clear_draft(ui);
        ui->editor = NEW_KEY;
        move_to(ui, MP_SET_PAGE_EDIT);
    } else if (cy >= 114 && cy < 114 + ui->info.count * ROW) {
        if ((cy - 114) % ROW >= 68) return;
        strcpy(ui->key, ui->info.keys[(cy - 114) / ROW]);
        move_to(ui, MP_SET_PAGE_DETAIL);
    } else {
        int offset = cy - 156 - ui->info.count * ROW;
        if (offset < 0 || offset / ROW >= SYSTEM_KEYS || offset % ROW >= 68) return;
        ui->return_page = MP_SET_PAGE_SHARED;
        move_to(ui, destinations[offset / ROW]);
        if (ui->page == MP_SET_PAGE_WIFI && ctx->wifi_scan_start) ctx->wifi_scan_start(ctx);
    }
    mp_shell_feedback(ctx);
}
