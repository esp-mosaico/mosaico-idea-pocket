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
    mp_vibe_kbd_clear_press(ui);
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

static void button(mp_canvas_t *fb, int x, int y, int w, int h, const char *label, bool on)
{
    mp_gfx_fill_round_rect(fb, x, y, w, h, 14, on ? MP_C_TEXT : MP_C_HERO);
    if (!on) mp_gfx_stroke_round_rect(fb, x, y, w, h, 14, 1, MP_C_GRAY5, 95);
    mp_ui_label(fb, (mp_box_t){x, y, w, h}, MP_TYPE_CAPTION, MP_ALIGN_CENTER,
                label, on ? MP_C_BG : MP_C_TEXT);
}

/* --- 1:1 Vibe Mode Keyboard (exact compile_vui.py / vibe_design.py / vui.c geometry) ---
 * Container: x=0, y=224, w=480, h=233 (rows at y=224, 283, 342, 401; key h=52, r=8).
 * Row 0 (10 keys): x0=12, step=46, w=42
 * Row 1 ( 9 keys): x0=35, step=46, w=42 (staggered centered)
 * Row 2 ( 7 keys): x0=81, step=46, w=42 + Shift(x=12,w=60) + Backspace(x=408,w=60)
 * Row 3          : Mode(x=12,w=76) + Space(x=96,w=288) + GO(x=392,w=76)
 */
#define VKB_Y0        224
#define VKB_ROW_STEP   59
#define VKB_KEY_H      52
#define VKB_KEY_W      42
#define VKB_KEY_STEP   46
#define VKB_KEY_R       8
#define VKB_FLASH_MS   90u

#define VKB_CODE_SHIFT   1u
#define VKB_CODE_MODE    2u
#define VKB_CODE_EYE     3u
#define VKB_CODE_BKSP    8u
#define VKB_CODE_SUBMIT 13u

/* Exact Vibe Mode colors: TILE #272A2D (MP_C_HERO), PRESSED #3D4145 (MP_C_GRAY5),
 * ORANGE #FF6439 (MP_C_ORANGE), TEXT #F3F4F2 (MP_C_TEXT), BG #090A0B (MP_C_BG). */
static const char *const k_vkb_rows[4][3] = {
    {"qwertyuiop", "asdfghjkl", "zxcvbnm"},
    {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"},
    {"1234567890", "@#$%&*-+=", "!?.,:/;"},
    {"1234567890", "_\\|~^[]{}", "<>*!+=-"},
};
static const int k_vkb_x0[3] = {12, 35, 81};

static bool vkb_char_allowed(char ch, bool key_only)
{
    if (!key_only) return ch >= 32 && ch <= 126;
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
}

typedef struct {
    int x, y, w, h;
    uint8_t code;
} vkb_hit_t;

static vkb_hit_t vkb_hit_test(const mp_settings_ui_t *ui, int x, int y,
                              bool secret_mask, bool key_only)
{
    vkb_hit_t none = {0, 0, 0, 0, 0};
    int mode = ui->keyboard & 3;
    if (key_only && (mode == 1 || mode == 3)) mode = 0;

    if (secret_mask && x >= 392 && x < 464 && y >= 96 && y < 160) {
        return (vkb_hit_t){392, 96, 72, 64, VKB_CODE_EYE};
    }
    if (y < VKB_Y0 - 4 || y >= VKB_Y0 + 3 * VKB_ROW_STEP + VKB_KEY_H + 8) return none;

    /* Rows 0..2 character keys (generous +/-2px horizontal touch margin in the 4px gutter) */
    for (int r = 0; r < 3; ++r) {
        int ry = VKB_Y0 + r * VKB_ROW_STEP;
        if (y < ry - 3 || y >= ry + VKB_KEY_H + 4) continue;
        const char *row = k_vkb_rows[mode][r];
        int len = (int)strlen(row);
        int x0 = k_vkb_x0[r];
        if (r == 2) {
            if (x >= 8 && x < 76) {
                if (key_only) return none;
                return (vkb_hit_t){12, ry, 60, VKB_KEY_H, VKB_CODE_SHIFT};
            }
            if (x >= 404 && x < 472) {
                return (vkb_hit_t){408, ry, 60, VKB_KEY_H, VKB_CODE_BKSP};
            }
        }
        if (x >= x0 - 2 && x < x0 + len * VKB_KEY_STEP) {
            int col = (x - (x0 - 2)) / VKB_KEY_STEP;
            if (col >= 0 && col < len) {
                char ch = row[col];
                if (vkb_char_allowed(ch, key_only)) {
                    return (vkb_hit_t){x0 + col * VKB_KEY_STEP, ry, VKB_KEY_W, VKB_KEY_H, (uint8_t)ch};
                }
            }
        }
        return none;
    }

    /* Row 3 action bar (y = 401..453) */
    int r3y = VKB_Y0 + 3 * VKB_ROW_STEP;
    if (y >= r3y - 3 && y < r3y + VKB_KEY_H + 6) {
        if (x >= 8 && x < 92) return (vkb_hit_t){12, r3y, 76, VKB_KEY_H, VKB_CODE_MODE};
        if (x >= 92 && x < 388) {
            return (vkb_hit_t){96, r3y, 288, VKB_KEY_H, (uint8_t)(key_only ? '_' : ' ')};
        }
        if (x >= 388 && x < 472) return (vkb_hit_t){392, r3y, 76, VKB_KEY_H, VKB_CODE_SUBMIT};
    }
    return none;
}

static void draw_shift_icon(mp_canvas_t *fb, int cx, int cy, uint16_t color, bool filled)
{
    /* Crisp upward Shift arrow centered at (cx, cy), matching Vibe Mode 32px icon weight. */
    if (filled) {
        mp_gfx_fill_tri(fb, (float)cx, (float)(cy - 11),
                        (float)(cx - 11), (float)cy,
                        (float)(cx + 11), (float)cy, color, 255);
        mp_gfx_fill_rect(fb, cx - 5, cy, 11, 10, color);
    } else {
        mp_gfx_line(fb, (float)cx, (float)(cy - 11), (float)(cx - 11), (float)cy, 2.2f, color, 255);
        mp_gfx_line(fb, (float)cx, (float)(cy - 11), (float)(cx + 11), (float)cy, 2.2f, color, 255);
        mp_gfx_line(fb, (float)(cx - 11), (float)cy, (float)(cx - 5), (float)cy, 2.2f, color, 255);
        mp_gfx_line(fb, (float)(cx + 5), (float)cy, (float)(cx + 11), (float)cy, 2.2f, color, 255);
        mp_gfx_line(fb, (float)(cx - 5), (float)cy, (float)(cx - 5), (float)(cy + 10), 2.2f, color, 255);
        mp_gfx_line(fb, (float)(cx + 5), (float)cy, (float)(cx + 5), (float)(cy + 10), 2.2f, color, 255);
        mp_gfx_line(fb, (float)(cx - 5), (float)(cy + 10), (float)(cx + 5), (float)(cy + 10), 2.2f, color, 255);
    }
}

static void draw_vkb_key(mp_canvas_t *fb, int x, int y, int w, int h,
                         const char *label, mp_font_id_t font,
                         uint16_t bg, uint16_t fg)
{
    mp_gfx_fill_round_rect(fb, x, y, w, h, VKB_KEY_R, bg);
    if (label && label[0]) {
        int lh = mp_font_line_height(font);
        int ty = y + (h - lh) / 2;
        mp_font_draw_aligned(fb, font, x, ty, w, MP_ALIGN_CENTER, label, fg, 255);
    }
}

void mp_vibe_kbd_clear_press(mp_settings_ui_t *ui)
{
    if (!ui) return;
    ui->kbd_down = false;
    ui->kbd_flash_ms = 0;
    ui->kbd_key_code = 0;
    ui->kbd_key_x = ui->kbd_key_y = ui->kbd_key_w = ui->kbd_key_h = 0;
}

void mp_vibe_kbd_tick(mp_ctx_t *ctx, mp_settings_ui_t *ui, uint32_t dt_ms)
{
    if (!ui || ui->kbd_down || ui->kbd_flash_ms == 0) return;
    if (dt_ms >= ui->kbd_flash_ms) {
        ui->kbd_flash_ms = 0;
        ui->kbd_key_code = 0;
        if (ctx && ctx->owner) ctx->owner->dirty = true;
    } else {
        ui->kbd_flash_ms = (uint16_t)(ui->kbd_flash_ms - dt_ms);
    }
}

void mp_vibe_kbd_render(mp_canvas_t *fb, const mp_settings_ui_t *ui,
                        const char *placeholder,
                        const char *hint_left, const char *hint_right, uint16_t hint_right_col,
                        const char *submit_label, bool submit_ready,
                        bool secret_mask, bool key_only)
{
    int mode = ui->keyboard & 3;
    if (key_only && (mode == 1 || mode == 3)) mode = 0;
    bool hide = secret_mask && !ui->reveal;
    bool press_vis = (ui->kbd_down || ui->kbd_flash_ms > 0) && ui->kbd_key_code != 0;

    /* Input card matching Vibe Mode vibe_design.py: rect(16, 96, 448, 64) */
    mp_gfx_fill_round_rect(fb, 16, 96, 448, 64, 18, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 16, 96, 448, 64, 18, 1, MP_C_GRAY5, MP_BORDER_CARD_A);

    if (ui->waiting) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 36, 114, 340, MP_ALIGN_LEFT, "...", MP_C_TEXT_SEC, 255);
    } else if (ui->draft[0] == '\0') {
        const char *ph = (placeholder && placeholder[0]) ? placeholder : "_";
        mp_font_draw_aligned(fb, MP_FONT_BODY, 36, 114, 340, MP_ALIGN_LEFT, ph, MP_C_TEXT_SEC, 255);
    } else if (hide) {
        /* Crisp centered mask dots matching Vibe Mode center_mask_glyphs=True */
        size_t len = strlen(ui->draft);
        size_t dots = len > 22u ? 22u : len;
        for (size_t i = 0; i < dots; ++i) {
            mp_gfx_fill_circle(fb, 44.0f + (float)i * 15.0f, 128.0f, 4.5f, MP_C_TEXT, 255);
        }
    } else {
        const char *tail = ui->draft;
        while (*tail && mp_font_measure(MP_FONT_BODY, tail) > 340) {
            do tail++; while (((unsigned char)*tail & 0xc0) == 0x80);
        }
        mp_font_draw_aligned(fb, MP_FONT_BODY, 36, 114, 340, MP_ALIGN_LEFT, tail, MP_C_TEXT, 255);
    }
    if (secret_mask) {
        if (press_vis && ui->kbd_key_code == VKB_CODE_EYE) {
            mp_gfx_fill_round_rect(fb, 400, 104, 56, 48, 12, MP_C_HERO);
        }
        mp_vibe_icon(fb, hide ? MP_VI_HIDE : MP_VI_EYE, 428, 128);
    }

    /* Hint / length bar below input card (y=172..216, matching Vibe password_error slot) */
    if (hint_left && hint_left[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 28, 178, 296, MP_ALIGN_LEFT,
                             hint_left, MP_C_TEXT_SEC, 255);
    }
    if (hint_right && hint_right[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 324, 178, 128, MP_ALIGN_RIGHT,
                             hint_right, hint_right_col, 255);
    }

    /* Rows 0..2 staggered character keys */
    for (int r = 0; r < 3; ++r) {
        int ry = VKB_Y0 + r * VKB_ROW_STEP;
        const char *row = k_vkb_rows[mode][r];
        int len = (int)strlen(row);
        int x0 = k_vkb_x0[r];
        for (int c = 0; c < len; ++c) {
            char ch = row[c];
            if (!vkb_char_allowed(ch, key_only)) continue;
            int kx = x0 + c * VKB_KEY_STEP;
            bool is_p = press_vis && ui->kbd_key_code == (uint8_t)ch &&
                        ui->kbd_key_x == kx && ui->kbd_key_y == ry;
            char lbl[2] = {ch, 0};
            draw_vkb_key(fb, kx, ry, VKB_KEY_W, VKB_KEY_H, lbl, MP_FONT_BODY,
                         is_p ? MP_C_GRAY5 : MP_C_HERO, MP_C_TEXT);
        }
    }

    /* Row 2 left: Shift / #+= / 123 (x=12, y=342, w=60, h=52) */
    int r2y = VKB_Y0 + 2 * VKB_ROW_STEP;
    if (!key_only) {
        bool shift_p = press_vis && ui->kbd_key_code == VKB_CODE_SHIFT;
        if (mode < 2) {
            bool caps = (mode == 1);
            uint16_t sbg = caps ? MP_C_TEXT : (shift_p ? MP_C_GRAY5 : MP_C_HERO);
            uint16_t sfg = caps ? MP_C_BG : MP_C_TEXT;
            draw_vkb_key(fb, 12, r2y, 60, VKB_KEY_H, NULL, MP_FONT_SM, sbg, sfg);
            draw_shift_icon(fb, 42, r2y + VKB_KEY_H / 2, sfg, caps);
        } else {
            draw_vkb_key(fb, 12, r2y, 60, VKB_KEY_H, mode == 2 ? "#+=" : "123", MP_FONT_SM,
                         shift_p ? MP_C_GRAY5 : MP_C_HERO, MP_C_TEXT);
        }
    }

    /* Row 2 right: Backspace (x=408, y=342, w=60, h=52) */
    bool bksp_p = press_vis && ui->kbd_key_code == VKB_CODE_BKSP;
    draw_vkb_key(fb, 408, r2y, 60, VKB_KEY_H, NULL, MP_FONT_SM,
                 bksp_p ? MP_C_GRAY5 : MP_C_HERO, MP_C_TEXT);
    mp_vibe_icon(fb, MP_VI_BACKSPACE, 438, r2y + VKB_KEY_H / 2);

    /* Row 3: 123/ABC (x=12,w=76) + space/_ (x=96,w=288) + GO (x=392,w=76) */
    int r3y = VKB_Y0 + 3 * VKB_ROW_STEP;
    bool mode_p = press_vis && ui->kbd_key_code == VKB_CODE_MODE;
    draw_vkb_key(fb, 12, r3y, 76, VKB_KEY_H, mode >= 2 ? "ABC" : "123", MP_FONT_SM,
                 mode_p ? MP_C_GRAY5 : MP_C_HERO, MP_C_TEXT);

    uint8_t sp_code = (uint8_t)(key_only ? '_' : ' ');
    bool sp_p = press_vis && ui->kbd_key_code == sp_code && ui->kbd_key_y == r3y;
    draw_vkb_key(fb, 96, r3y, 288, VKB_KEY_H, key_only ? "_" : "space", MP_FONT_SM,
                 sp_p ? MP_C_GRAY5 : MP_C_HERO, MP_C_TEXT);

    bool can_submit = submit_ready && !ui->waiting;
    bool go_p = press_vis && ui->kbd_key_code == VKB_CODE_SUBMIT;
    uint16_t go_bg = can_submit ? (go_p ? MP_C_TEXT : MP_C_ORANGE) : (go_p ? MP_C_GRAY5 : MP_C_HERO);
    uint16_t go_fg = can_submit ? (go_p ? MP_C_BG : MP_C_TEXT) : MP_C_TEXT_SEC;
    draw_vkb_key(fb, 392, r3y, 76, VKB_KEY_H,
                 (submit_label && submit_label[0]) ? submit_label : "GO",
                 MP_FONT_SM, go_bg, go_fg);

    /* Vibe Mode key_preview() magnified 62x72 bubble floating directly above pressed char key! */
    if (press_vis && ui->kbd_key_code >= 33 && ui->kbd_key_code <= 126 && ui->kbd_key_w > 0) {
        int bx = mp_clampi(ui->kbd_key_x + ui->kbd_key_w / 2 - 31, 4, 414);
        int by = ui->kbd_key_y - 78;
        int bw = 62, bh = 72;
        mp_gfx_fill_round_rect_a(fb, bx - 2, by - 2, bw + 4, bh + 4, 12, MP_C_BG, 210);
        mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 10, MP_C_TEXT);

        const mp_font_face_t *face = mp_font_get(MP_FONT_LG);
        const mp_glyph_t *g = face ? mp_font_find_glyph(face, (uint32_t)ui->kbd_key_code) : NULL;
        if (face && g && g->w > 0 && g->h > 0) {
            const float scale = 1.35f;
            int gw = (int)(g->w * scale + 0.5f);
            int gh = (int)(g->h * scale + 0.5f);
            int gx = bx + (bw - gw) / 2;
            int gy = by + (bh - gh) / 2;
            mp_font_blit_glyph(fb, face, g, gx, gy, scale, MP_C_BG, 255);
        } else {
            char ch_s[2] = {(char)ui->kbd_key_code, 0};
            int lh = mp_font_line_height(MP_FONT_LG);
            mp_font_draw_aligned(fb, MP_FONT_LG, bx, by + (bh - lh) / 2, bw,
                                 MP_ALIGN_CENTER, ch_s, MP_C_BG, 255);
        }
    }
}

static int vkb_commit_hit(mp_ctx_t *ctx, mp_settings_ui_t *ui, uint8_t code,
                          size_t max_len, bool secret_mask, bool key_only, bool submit_ready)
{
    if (code == 0) return 0;
    int mode = ui->keyboard & 3;
    if (key_only && (mode == 1 || mode == 3)) mode = 0;

    if (code == VKB_CODE_EYE) {
        if (secret_mask) ui->reveal = !ui->reveal;
        mp_shell_feedback(ctx);
        return 0;
    }
    if (code == VKB_CODE_SHIFT) {
        if (!key_only) {
            if (mode == 0) ui->keyboard = 1;
            else if (mode == 1) ui->keyboard = 0;
            else if (mode == 2) ui->keyboard = 3;
            else ui->keyboard = 2;
            mp_shell_feedback(ctx);
        }
        return 0;
    }
    if (code == VKB_CODE_MODE) {
        ui->keyboard = (mode >= 2) ? 0 : 2;
        mp_shell_feedback(ctx);
        return 0;
    }
    if (code == VKB_CODE_BKSP) {
        size_t n = strlen(ui->draft);
        if (n) {
            do --n; while (n && ((unsigned char)ui->draft[n] & 0xc0) == 0x80);
            memset(ui->draft + n, 0, sizeof(ui->draft) - n);
        }
        mp_shell_feedback(ctx);
        return 0;
    }
    if (code == VKB_CODE_SUBMIT) {
        mp_shell_feedback(ctx);
        return submit_ready ? 1 : -1;
    }
    if (code >= 32 && code <= 126 && vkb_char_allowed((char)code, key_only)) {
        size_t n = strlen(ui->draft);
        if (n < max_len && n + 1u < sizeof(ui->draft)) {
            ui->draft[n] = (char)code;
            ui->draft[n + 1] = '\0';
        }
        mp_shell_feedback(ctx);
    }
    return 0;
}

bool mp_vibe_kbd_pointer(mp_ctx_t *ctx, mp_settings_ui_t *ui, bool down, bool moved,
                         int x, int y, size_t max_len, bool secret_mask, bool key_only,
                         bool submit_ready, int *out_submit_action)
{
    if (out_submit_action) *out_submit_action = 0;
    if (!ui || ui->waiting) return false;

    if (down && !moved) {
        vkb_hit_t h = vkb_hit_test(ui, x, y, secret_mask, key_only);
        if (h.code == 0) {
            mp_vibe_kbd_clear_press(ui);
            return false;
        }
        ui->kbd_down = true;
        ui->kbd_flash_ms = 0;
        ui->kbd_key_x = (int16_t)h.x;
        ui->kbd_key_y = (int16_t)h.y;
        ui->kbd_key_w = (int16_t)h.w;
        ui->kbd_key_h = (int16_t)h.h;
        ui->kbd_key_code = h.code;
        if (ctx && ctx->owner) ctx->owner->dirty = true;
        return true;
    }

    if (!ui->kbd_down) return false;

    if (down) {
        /* Slide-to-correct: update live magnified preview if finger slides onto another key. */
        vkb_hit_t h = vkb_hit_test(ui, x, y, secret_mask, key_only);
        if (h.code != ui->kbd_key_code || h.x != ui->kbd_key_x || h.y != ui->kbd_key_y) {
            ui->kbd_key_x = (int16_t)h.x;
            ui->kbd_key_y = (int16_t)h.y;
            ui->kbd_key_w = (int16_t)h.w;
            ui->kbd_key_h = (int16_t)h.h;
            ui->kbd_key_code = h.code;
            if (ctx && ctx->owner) ctx->owner->dirty = true;
        }
        return true;
    }

    /* Pointer UP: commit the key currently under the finger (off-keyboard release cancels). */
    vkb_hit_t h = vkb_hit_test(ui, x, y, secret_mask, key_only);
    uint8_t code = h.code;
    ui->kbd_down = false;
    int act = vkb_commit_hit(ctx, ui, code, max_len, secret_mask, key_only, submit_ready);
    if (act == 1 || code == VKB_CODE_EYE || code == VKB_CODE_SHIFT || code == VKB_CODE_MODE) {
        mp_vibe_kbd_clear_press(ui);
    } else if (code >= 33 && code <= 126) {
        ui->kbd_key_x = (int16_t)h.x;
        ui->kbd_key_y = (int16_t)h.y;
        ui->kbd_key_w = (int16_t)h.w;
        ui->kbd_key_h = (int16_t)h.h;
        ui->kbd_key_code = code;
        ui->kbd_flash_ms = VKB_FLASH_MS;
    } else {
        mp_vibe_kbd_clear_press(ui);
    }
    if (ctx && ctx->owner) ctx->owner->dirty = true;
    if (out_submit_action) *out_submit_action = act;
    return true;
}

int mp_vibe_kbd_tap(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y,
                    size_t max_len, bool secret_mask, bool key_only, bool submit_ready)
{
    int act = 0;
    if (mp_vibe_kbd_pointer(ctx, ui, true, false, x, y, max_len, secret_mask, key_only, submit_ready, NULL)) {
        (void)mp_vibe_kbd_pointer(ctx, ui, false, false, x, y, max_len, secret_mask, key_only, submit_ready, &act);
    }
    return act;
}

static void draw_editor(mp_canvas_t *fb, const mp_settings_ui_t *ui, bool en)
{
    bool key = ui->editor == NEW_KEY || ui->editor == CHANGE_KEY;
    char hint[62];
    snprintf(hint, sizeof(hint), "%s   %u/%u", key ? "a-z   0-9   _" : ui->key,
             (unsigned)strlen(ui->draft), key ? 15u : 256u);
    mp_vibe_kbd_render(fb, ui,
                       key ? (en ? "Key name" : "输入字段名") : (en ? "Enter value" : "输入字段值"),
                       hint,
                       key ? NULL : (en ? "All IDEAs can read" : "所有 IDEA 可读"),
                       MP_C_ORANGE,
                       "GO",
                       *ui->draft != '\0',
                       !key && mp_vibe_secret(ui->key), key);
}

static void edit_submit(mp_ctx_t *ctx, mp_settings_ui_t *ui, int action)
{
    bool key = ui->editor == NEW_KEY || ui->editor == CHANGE_KEY;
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

bool mp_shared_pointer(mp_ctx_t *ctx, mp_settings_ui_t *ui, bool down, bool moved, int x, int y)
{
    if (!ui || ui->page != MP_SET_PAGE_EDIT || ui->waiting) return false;
    bool key = ui->editor == NEW_KEY || ui->editor == CHANGE_KEY;
    int act = 0;
    if (!mp_vibe_kbd_pointer(ctx, ui, down, moved, x, y,
                             (key ? MP_SHARED_KEY : MP_SHARED_VALUE) - 1u,
                             !key && mp_vibe_secret(ui->key), key,
                             ui->draft[0] != '\0', &act)) {
        return false;
    }
    if (!down) edit_submit(ctx, ui, act);
    return true;
}

static void edit_key(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y)
{
    bool key = ui->editor == NEW_KEY || ui->editor == CHANGE_KEY;
    int action = mp_vibe_kbd_tap(ctx, ui, x, y,
                                 (key ? MP_SHARED_KEY : MP_SHARED_VALUE) - 1u,
                                 !key && mp_vibe_secret(ui->key), key,
                                 ui->draft[0] != '\0');
    edit_submit(ctx, ui, action);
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
