// SPDX-License-Identifier: Apache-2.0
/**
 * Curated 6-page circular medallion desktop (38 apps total: 3 pinned on Home
 * Dock + 35 arranged across 6 semantic pages with automatic symmetric row
 * centering) + full-order 100px list view.
 */
#include "mp_shell.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <stdlib.h>

static const char *const k_page_zh[MP_PAGE_CAP] = {
    "核心与日常",
    "桌面生态",
    "测量与工具",
    "趣味与街机",
    "专注与身心",
    "OCTAVE 音乐", "更多应用", "更多应用",
};

static const char *const k_page_en[MP_PAGE_CAP] = {
    "CORE & DAILY",
    "LIVING DESK",
    "TOOLS & RF",
    "ARCADE & TOYS",
    "FOCUS & HEALTH",
    "OCTAVE MUSIC", "MORE APPS", "MORE APPS",
};

/* Official mosaico-ui apps3/4/5.png geometry: 118px medallions in 3x2 grid */
static const int k_col3_cx[3] = {88, 240, 392};
static const int k_col2_cx[2] = {164, 316};
static const int k_row_cy[2] = {156, 330};
#define DESK_ICON_DIA 118

static bool is_home_pinned(const mp_store_t *st, mp_app_id_t id)
{
    if (!st) return false;
    for (int i = 0; i < 3; i++) {
        if ((mp_app_id_t)st->home_quick[i] == id) return true;
    }
    return false;
}

static void build_desktop_grid(const mp_store_t *st,
                               const mp_app_desc_t *grid[MP_PAGE_CAP][MP_APPS_PER_PAGE],
                               int counts[MP_PAGE_CAP])
{
    for (int p = 0; p < MP_PAGE_CAP; ++p) {
        counts[p] = 0;
        for (int i = 0; i < MP_APPS_PER_PAGE; ++i) {
            const mp_app_desc_t *d = mp_app_get(mp_layout_at(st, p * MP_APPS_PER_PAGE + i));
            if (d) grid[p][counts[p]++] = d;
        }
    }
}

void mp_desktop_slot_pos(int count, int slot, int *out_cx, int *out_cy)
{
    int cx = 240;
    int cy = 240;
    if (count <= 1) {
        cx = 240;
        cy = 240;
    } else if (count == 2) {
        cx = k_col2_cx[slot & 1];
        cy = 240;
    } else if (count == 3) {
        cx = k_col3_cx[slot % 3];
        cy = 240;
    } else if (count == 4) {
        /* Pure centered 2x2 grid */
        cx = k_col2_cx[slot & 1];
        cy = k_row_cy[(slot >> 1) & 1];
    } else if (count == 5) {
        /* Honeycomb centered 3+2 grid */
        if (slot < 3) {
            cx = k_col3_cx[slot];
            cy = k_row_cy[0];
        } else {
            cx = k_col2_cx[(slot - 3) & 1];
            cy = k_row_cy[1];
        }
    } else {
        /* Full 3x2 grid */
        cx = k_col3_cx[slot % 3];
        cy = k_row_cy[(slot / 3) & 1];
    }
    if (out_cx) *out_cx = cx;
    if (out_cy) *out_cy = cy;
}

int mp_desktop_page_of_app(const mp_store_t *st, mp_app_id_t id)
{
    const mp_app_desc_t *grid[MP_PAGE_CAP][MP_APPS_PER_PAGE];
    int counts[MP_PAGE_CAP];
    build_desktop_grid(st, grid, counts);
    for (int p = 0; p < MP_PAGE_CAP; p++) {
        for (int s = 0; s < counts[p]; s++) {
            if (grid[p][s] && grid[p][s]->id == id) return p;
        }
    }
    return (int)mp_layout_category(id);
}

int mp_desktop_hit_slot(const mp_shell_t *sh, int x, int y)
{
    if (!sh || !sh->store) return -1;
    const mp_app_desc_t *grid[MP_PAGE_CAP][MP_APPS_PER_PAGE];
    int counts[MP_PAGE_CAP];
    build_desktop_grid(sh->store, grid, counts);
    int p = sh->desktop_page;
    if (p < 0 || p >= MP_PAGE_CAP) return -1;
    int count = counts[p];
    for (int slot = 0; slot < count; slot++) {
        int cx, cy;
        mp_desktop_slot_pos(count, slot, &cx, &cy);
        int dx = x - cx;
        int dy = y - cy;
        if (dx * dx + dy * dy <= 70 * 70) return slot;
    }
    return -1;
}

static void render_medallion_page(mp_shell_t *sh, mp_canvas_t *fb, int page, int ox)
{
    if (page < 0 || page >= MP_PAGE_CAP) return;
    bool en = sh->store->lang_en != 0;

    /* Centered category eyebrow + symmetrical top-right "列表/LIST" view toggle */
    if (ox > -240 && ox < 240) {
        const char *title = en ? k_page_en[page] : k_page_zh[page];
        int tw = mp_font_measure(MP_FONT_SM, title);
        int total_w = 18 + tw;
        int sx = (MP_LCD_W - total_w) / 2 + ox;
        mp_gfx_fill_round_rect(fb, sx, 60, 10, 10, 2, MP_C_ORANGE);
        mp_font_draw(fb, MP_FONT_SM, sx + 18, 56, title, MP_C_TEXT_TER, 255);

        mp_gfx_fill_round_rect(fb, 390 + ox, 50, 62, 28, 14, MP_C_CARD);
        mp_gfx_stroke_round_rect(fb, 390 + ox, 50, 62, 28, 14, 1, MP_C_GRAY5, MP_BORDER_FLOAT_A);
        mp_ui_label(fb, (mp_box_t){390 + ox, 50, 62, 28}, MP_FONT_SM, MP_ALIGN_CENTER,
                    en ? "LIST" : "列表", MP_C_TEXT_TER);
    }

    const mp_app_desc_t *grid[MP_PAGE_CAP][MP_APPS_PER_PAGE];
    int counts[MP_PAGE_CAP];
    build_desktop_grid(sh->store, grid, counts);
    int count = counts[page];
    for (int slot = 0; slot < count; slot++) {
        const mp_app_desc_t *d = grid[page][slot];
        if (!d) continue;
        int cx, cy;
        mp_desktop_slot_pos(count, slot, &cx, &cy);
        cx += ox;
        if (cx < -80 || cx > MP_LCD_W + 80) continue;

        bool pressed = (page == sh->desktop_page && sh->pressed_slot == slot);
        mp_icon_draw_medallion(fb, d->icon, cx, cy, DESK_ICON_DIA, pressed);

        const char *lbl = en ? d->name_en : d->name_zh;
        mp_font_draw_aligned(fb, MP_FONT_SM, cx - 68, cy + 65, 136,
                             MP_ALIGN_CENTER, lbl, MP_C_WHITE, 255);
    }
}

static void render_list_view(mp_shell_t *sh, mp_canvas_t *fb)
{
    bool en = sh->store->lang_en != 0;
    if (!fb->preserved) {
        mp_canvas_clear(fb, MP_C_BG);
        mp_ui_header(fb, en ? "All Apps" : "全部应用", true, en ? "GRID" : "网格");
    }

    int start_y = 72 - sh->desktop_list_scroll;
    int dy = sh->list_scroll - sh->desktop_list_scroll;
    mp_canvas_set_clip(fb, 0, 64, MP_LCD_W, MP_LCD_H - 64);
    int visible = (int)mp_layout_count(sh->store, false);
    for (int j = 0; j < visible; j++) {
        int i = dy > 0 ? visible - 1 - j : j;
        int y = start_y + i * 96;
        if (y + 96 <= 64 || y >= MP_LCD_H) continue;
        const mp_app_desc_t *d = mp_app_get(mp_layout_nth(sh->store, i, false));
        bool pinned = d && is_home_pinned(sh->store, d->id);
        uint8_t key = d ? (uint8_t)d->id | (pinned ? 0x80 : 0) : MP_APP_NONE;
        uint8_t *last = &sh->list_keys[i % sizeof(sh->list_keys)];
        if (*last == key && mp_ui_scroll_row(fb, y, 96, dy, 0)) continue;
        *last = key;
        if (fb->preserved) mp_gfx_fill_rect(fb, 0, y, MP_LCD_W, 96, MP_C_BG);
        if (!d) continue;
        /* A full category page can place an app on a neighbouring page. */
        int cat = mp_layout_category(d->id);
        mp_gfx_fill_round_rect(fb, 12, y, 456, 86, 24, MP_C_CARD);
        mp_gfx_stroke_round_rect(fb, 12, y, 456, 86, 24, 1, MP_C_GRAY5, MP_BORDER_CARD_A);
        mp_icon_draw_medallion(fb, d->icon, 58, y + 43, 62, false);
        mp_font_draw(fb, MP_FONT_LG, 104, y + 16, en ? d->name_en : d->name_zh, MP_C_TEXT, 255);
        const char *sub = pinned
            ? (en ? "HOME DOCK" : "主屏快捷")
            : (en ? k_page_en[cat] : k_page_zh[cat]);
        mp_font_draw(fb, MP_FONT_SM, 104, y + 52, sub,
                     pinned ? MP_C_ORANGE : MP_C_TEXT_SEC, 255);
        mp_icon_chevron_right(fb, 438, y + 43, 24, MP_C_GRAY4);
    }
    if (fb->preserved) {
        mp_gfx_fill_rect(fb, 0, 64, MP_LCD_W, start_y - 64, MP_C_BG);
        mp_gfx_fill_rect(fb, 0, start_y + visible * 96, MP_LCD_W, MP_LCD_H, MP_C_BG);
        if (!fb->dirty_valid) fb->no_change = true;
    }
    mp_canvas_reset_clip(fb);
}

void mp_desktop_render(mp_shell_t *sh, mp_canvas_t *fb, float offset_x)
{
    const mp_sensors_t *s = &sh->sensors;
    const mp_store_t *st = sh->store;

    if (st->desktop_list_mode) {
        render_list_view(sh, fb);
        return;
    }
    mp_canvas_clear(fb, MP_C_BG);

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
    };
    mp_ui_status_bar(fb, &st_info);

    int ox = (int)offset_x;
    render_medallion_page(sh, fb, sh->desktop_page, ox);
    if (ox > 4 && sh->desktop_page > 0) {
        render_medallion_page(sh, fb, sh->desktop_page - 1, ox - MP_LCD_W);
    } else if (ox < -4 && sh->desktop_page + 1 < mp_layout_pages(sh->store)) {
        render_medallion_page(sh, fb, sh->desktop_page + 1, ox + MP_LCD_W);
    }

    mp_ui_page_dots(fb, sh->desktop_page + 1, mp_layout_pages(sh->store) + 1);
}

void mp_desktop_scroll(mp_shell_t *sh, int dy)
{
    if (!sh->store->desktop_list_mode) return;
    int max_scroll = (int)mp_layout_count(sh->store, false) * 96 - (MP_LCD_H - 92);
    if (max_scroll < 0) max_scroll = 0;
    int next = mp_clampi(sh->desktop_list_scroll - dy, 0, max_scroll);
    if (dy) mp_shell_detent(&sh->ctx, sh->desktop_list_scroll, next, 48, 0, max_scroll);
    sh->desktop_list_scroll = next;
    sh->dirty = true;
}

void mp_desktop_tap(mp_shell_t *sh, int x, int y)
{
    if (sh->store->desktop_list_mode) {
        if ((x >= 0 && x < 88 && y >= 0 && y < 68) || mp_ui_hit_back(x, y)) {
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            mp_shell_go_home(sh);
            return;
        }
        if (mp_ui_hit_header_right(x, y)) {
            sh->store->desktop_list_mode = 0;
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
            if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
            sh->dirty = true;
            return;
        }
        if (y >= 72) {
            int idx = (y - 72 + sh->desktop_list_scroll) / 96;
            if (idx >= 0 && idx < (int)mp_layout_count(sh->store, false)) {
                if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
                mp_shell_resume_app(sh, mp_layout_nth(sh->store, idx, false));
            }
        }
        return;
    }

    /* Symmetrical top-right "列表/LIST" pill switches to compact list view */
    if (mp_ui_hit_rect(x, y, 376, 44, 88, 42)) {
        sh->store->desktop_list_mode = 1;
        sh->desktop_list_scroll = 0;
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
        sh->dirty = true;
        return;
    }

    const mp_app_desc_t *grid[MP_PAGE_CAP][MP_APPS_PER_PAGE];
    int counts[MP_PAGE_CAP];
    build_desktop_grid(sh->store, grid, counts);
    int p = sh->desktop_page;
    if (p < 0 || p >= MP_PAGE_CAP) return;
    int slot = mp_desktop_hit_slot(sh, x, y);
    if (slot >= 0 && slot < counts[p] && grid[p][slot]) {
        if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
        mp_shell_resume_app(sh, grid[p][slot]->id);
    }
}

/* The editor has fixed slots, including gaps. Normal pages stay centered. */
static int edit_slot(int page, int x, int y)
{
    if (y < 80 || y >= 444 || x < 12 || x >= 468) return -1;
    int row = (y - 80) / 122;
    int col = (x - 12) / 152;
    return (row == 2 ? MP_APP_LIMIT : page * 6 + row * 3) + col;
}

void mp_editor_begin(mp_shell_t *sh, int x, int y)
{
    int pos = -1;
    if (sh->view == MP_SHELL_HOME) {
        if (y >= 278 && y <= 432) pos = MP_APP_LIMIT + mp_clampi((x - 12) / 152, 0, 2);
    } else if (sh->store->desktop_list_mode) {
        if (y >= 72) pos = mp_layout_find(sh->store,
            mp_layout_nth(sh->store, (y - 72 + sh->desktop_list_scroll) / 96, false));
    } else {
        int slot = mp_desktop_hit_slot(sh, x, y);
        if (slot >= 0) {
            for (int i = sh->desktop_page * 6; i < sh->desktop_page * 6 + 6; ++i) {
                if (mp_layout_at(sh->store, i) != MP_APP_NONE && !slot--) { pos = i; break; }
            }
        }
    }
    if (pos < 0) return;
    sh->edit_pos = pos;
    sh->edit_page = pos < MP_APP_LIMIT ? pos / 6 : sh->desktop_page;
    sh->editing = true;
    sh->edit_drag = false;
    sh->edit_edge_ms = 0;
    sh->dirty = true;
    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_DOUBLE);
}

static void editor_save(mp_shell_t *sh)
{
    /* Hiding or moving the last icon can remove one or more trailing pages. */
    int last = mp_layout_pages(sh->store) - 1;
    sh->edit_page = mp_clampi(sh->edit_page, 0, last);
    sh->desktop_page = mp_clampi(sh->desktop_page, 0, last);
    if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
    mp_desktop_scroll(sh, 0);
}

void mp_editor_pointer(mp_shell_t *sh, bool down, int x, int y, uint32_t now)
{
    mp_touch_track_t *t = &sh->touch;
    int slot = edit_slot(sh->edit_page, x, y);
    sh->dirty = true;
    if (down && !t->down) {
        *t = (mp_touch_track_t){.down=true, .sx=x, .sy=y, .down_ms=now, .lx=x, .ly=y};
        sh->edit_edge_ms = 0;
        return;
    }
    if (!t->down) return;
    t->lx = x;
    t->ly = y;
    int dx = x - t->sx, dy = y - t->sy;
    if (abs(dx) > 12 || abs(dy) > 12) t->moved = true;
    int start = edit_slot(sh->edit_page, t->sx, t->sy);
    if (!sh->edit_drag && t->moved && (t->long_fired || start == sh->edit_pos ||
        (start >= 0 && now - t->down_ms >= 200 && mp_layout_at(sh->store, start) != MP_APP_NONE))) {
        if (!t->long_fired) sh->edit_pos = start;
        sh->edit_drag = true;
    }
    if (down) {
        if (sh->edit_drag && (x < 27 || x > 452)) {
            if (!sh->edit_edge_ms) sh->edit_edge_ms = now;
            if (now - sh->edit_edge_ms >= 420) {
                sh->edit_page = mp_clampi(sh->edit_page + (x < 27 ? -1 : 1), 0, mp_layout_pages(sh->store) - 1);
                sh->edit_edge_ms = now;
            }
        } else sh->edit_edge_ms = 0;
        return;
    }
    t->down = false;
    uint8_t id = mp_layout_at(sh->store, sh->edit_pos);
    if (sh->edit_drag) {
        if (slot >= 0 && mp_layout_move(sh->store, sh->edit_pos, slot)) {
            sh->edit_pos = slot;
            editor_save(sh);
        }
    } else if (t->moved && abs(dx) > 54 && abs(dx) > abs(dy)) {
        sh->edit_page = mp_clampi(sh->edit_page + (dx > 0 ? -1 : 1), 0, mp_layout_pages(sh->store) - 1);
    } else if (!t->long_fired && !t->moved) {
        if (y < 80 && x >= 340) {
            sh->editing = false;
            sh->desktop_page = sh->edit_page;
        } else if (y < 80 && x < 140 && mp_layout_remove(sh->store, id)) {
            /* Removing a launcher icon keeps its recent card and volatile state. */
            sh->edit_pos = -1;
            editor_save(sh);
        } else if (slot >= 0) {
            if (mp_layout_at(sh->store, slot) == MP_APP_NONE &&
                mp_layout_move(sh->store, sh->edit_pos, slot)) editor_save(sh);
            sh->edit_pos = slot;
        }
    }
    sh->edit_drag = false;
}

void mp_editor_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    bool en = sh->ctx.lang_en;
    mp_canvas_clear(fb, MP_C_BG);
    mp_gfx_fill_round_rect(fb, 28, 18, 112, 52, 26, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 28, 18, 112, 52, 26, 1, MP_C_GRAY5, MP_BORDER_FLOAT_A);
    mp_ui_label(fb, (mp_box_t){28, 18, 112, 52}, MP_FONT_BODY, MP_ALIGN_CENTER,
                en ? "Remove" : "移除", MP_C_ORANGE);
    mp_gfx_fill_round_rect(fb, 340, 18, 112, 52, 26, MP_C_ORANGE);
    mp_ui_label(fb, (mp_box_t){340, 18, 112, 52}, MP_FONT_BODY, MP_ALIGN_CENTER,
                en ? "Done" : "完成", MP_C_WHITE);
    mp_font_draw_aligned(fb, MP_FONT_SM, 140, 35, 200, MP_ALIGN_CENTER,
                         en ? "Drag to move" : "拖动调整位置", MP_C_GRAY3, 255);
    mp_gfx_fill_round_rect(fb, 14, 329, 452, 114, 38, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 14, 329, 452, 114, 38, 1, MP_C_GRAY5, 130);
    for (int i = 0; i < 9; ++i) {
        int cx = 88 + (i % 3) * 152, cy = 126 + (i / 3) * 122;
        int pos = i < 6 ? sh->edit_page * 6 + i : MP_APP_LIMIT + i - 6;
        const mp_app_desc_t *d = mp_app_get(mp_layout_at(sh->store, pos));
        bool selected = pos == sh->edit_pos;
        if (selected || !d) mp_gfx_stroke_circle(fb, cx, cy, 46, selected ? 3 : 1,
                                                  selected ? MP_C_ORANGE : MP_C_GRAY5, 255);
        if (!d || (selected && sh->edit_drag)) continue;
        mp_icon_draw_medallion(fb, d->icon, cx, cy, 78, false);
        mp_font_draw_aligned(fb, MP_FONT_SM, cx - 72, cy + 47, 144, MP_ALIGN_CENTER,
                             en ? d->name_en : d->name_zh, MP_C_TEXT, 255);
    }
    if (sh->edit_drag) {
        const mp_app_desc_t *d = mp_app_get(mp_layout_at(sh->store, sh->edit_pos));
        if (d) mp_icon_draw_medallion(fb, d->icon, sh->touch.lx, sh->touch.ly, 106, false);
    }
    mp_ui_page_dots(fb, sh->edit_page, mp_layout_pages(sh->store));
}
