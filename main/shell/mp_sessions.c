// SPDX-License-Identifier: Apache-2.0
#include "mp_shell.h"
#include "mp_mcp_tools.h"
#include "mp_theme.h"
#include "mp_font.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define STATE_BUDGET (96u * 1024u)
#define CARD_STEP 312
#define CARD_SIDE 288
#define CARD_Y 112

static void *reserve(mp_shell_t *sh, size_t n, bool state)
{
    for (;;) {
        void *p = NULL;
        bool over_limit = state && sh->session_bytes + n > STATE_BUDGET;
        if (!over_limit) {
#ifdef ESP_PLATFORM
            p = heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
            p = calloc(1, n);
#endif
        }
        if (p) return p;
        int i;
        /* Evict previews first on allocation failure. They do not count
         * against the separate saved-session limit. */
        for (i = over_limit ? -1 : sh->recent_count - 1; i >= 0; --i) {
            mp_session_t *old = &sh->sessions[sh->recent_apps[i]];
            if (!old->preview || (!state && i == 0)) continue;
            free(old->preview);
            old->preview = NULL;
            break;
        }
        if (i >= 0) continue;
        if (!state) return NULL;
        for (i = sh->recent_count - 1; i >= 0; --i) {
            mp_app_id_t id = sh->recent_apps[i];
            mp_session_t *old = &sh->sessions[id];
            if (!old->state) continue;
            free(old->state);
            old->state = NULL;
            sh->session_bytes -= mp_app_get(id)->state_size;
            break;
        }
        if (i < 0) return NULL;
    }
}

void mp_session_forget(mp_shell_t *sh, mp_app_id_t id)
{
    if ((unsigned)id >= MP_APP_LIMIT) return;
    for (unsigned i = 0; i < sh->parent_count; ++i) {
        if (sh->parents[i] != id) continue;
        --sh->parent_count;
        memmove(sh->parents + i, sh->parents + i + 1, (sh->parent_count - i) * sizeof(id));
        break;
    }
    mp_session_t *s = &sh->sessions[id];
    if (s->state) sh->session_bytes -= mp_app_get(id)->state_size;
    free(s->state);
    free(s->preview);
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < sh->recent_count; ++i) {
        if (sh->recent_apps[i] != id) continue;
        --sh->recent_count;
        memmove(sh->recent_apps + i, sh->recent_apps + i + 1,
                (sh->recent_count - i) * sizeof(id));
        break;
    }
}

void mp_session_activate(mp_shell_t *sh, mp_app_id_t id)
{
    /* Called after restore. The live arena now owns this state. */
    mp_session_forget(sh, id);
    if (sh->recent_count == MP_RECENTS_MAX)
        mp_session_forget(sh, sh->recent_apps[MP_RECENTS_MAX - 1]);
    memmove(sh->recent_apps + 1, sh->recent_apps, sh->recent_count * sizeof(id));
    sh->recent_apps[0] = id;
    ++sh->recent_count;
    mp_mcp_context_changed();
}

void mp_session_suspend(mp_shell_t *sh)
{
    const mp_app_desc_t *d = sh->active_desc;
    if (!d) return;
    mp_mcp_context_changed();
    mp_session_t *s = &sh->sessions[d->id];
    s->tab = d->session_tab ? d->session_tab(sh->app_arena) : sh->ctx.initial_tab;
    if (!d->save_session || !d->restore_session || !d->state_size || s->state) return;
    s->state = reserve(sh, d->state_size, true);
    if (!s->state) return;
    d->save_session(s->state, sh->app_arena);
    sh->session_bytes += d->state_size;
}

static bool private_app(mp_app_id_t id)
{
    return id == MP_APP_CAMERA || id == MP_APP_VAULT || id == MP_APP_XIAOZHI ||
           id == MP_APP_ECHO || id == MP_APP_SETTINGS;
}

void mp_session_capture(mp_shell_t *sh, const mp_canvas_t *fb)
{
    if (!sh->active_desc || private_app(sh->active_app) || fb->width != 480 || fb->height != 480) return;
    mp_session_t *s = &sh->sessions[sh->active_app];
    if (s->preview) {
        bool exit_fresh = sh->touch.down && sh->touch.sys_gesture == 3 &&
                          s->sampled_ms < sh->touch.down_ms;
        if (!exit_fresh && (fb->no_change || sh->touch.down || sh->touch.pinching ||
                            (sh->ctx.now_ms - s->sampled_ms < 2000u))) return;
    }
    if (!s->preview) s->preview = reserve(sh, MP_PREVIEW_SIDE * MP_PREVIEW_SIDE * 2u, false);
    if (!s->preview) return;
    s->sampled_ms = sh->ctx.now_ms;
    for (int y = 0; y < MP_PREVIEW_SIDE; ++y) {
        const uint16_t *r0 = fb->pixels + 3 * y * 480;
        const uint16_t *r1 = r0 + 480;
        const uint16_t *r2 = r1 + 480;
        uint16_t *dst = s->preview + y * MP_PREVIEW_SIDE;
        /* Filter each 3x3 footprint so thin glyphs survive reduction. The
         * separate RB and G lanes have four free carry bits per channel.
         * ((v + 4) * 7282u) >> 16 is exact for (v + 4) / 9 on v in [0, 567]. */
        for (int x = 0; x < MP_PREVIEW_SIDE; ++x, r0 += 3, r1 += 3, r2 += 3) {
            uint32_t p00 = r0[0], p01 = r0[1], p02 = r0[2];
            uint32_t p10 = r1[0], p11 = r1[1], p12 = r1[2];
            uint32_t p20 = r2[0], p21 = r2[1], p22 = r2[2];
            uint32_t rb = (p00 & 0xf81fu) + (p01 & 0xf81fu) + (p02 & 0xf81fu) +
                          (p10 & 0xf81fu) + (p11 & 0xf81fu) + (p12 & 0xf81fu) +
                          (p20 & 0xf81fu) + (p21 & 0xf81fu) + (p22 & 0xf81fu);
            uint32_t g  = (p00 & 0x07e0u) + (p01 & 0x07e0u) + (p02 & 0x07e0u) +
                          (p10 & 0x07e0u) + (p11 & 0x07e0u) + (p12 & 0x07e0u) +
                          (p20 & 0x07e0u) + (p21 & 0x07e0u) + (p22 & 0x07e0u);
            uint32_t cr = (((rb >> 11) + 4u) * 7282u) >> 16;
            uint32_t cg = (((g  >>  5) + 4u) * 7282u) >> 16;
            uint32_t cb = (((rb & 511u) + 4u) * 7282u) >> 16;
            dst[x] = (uint16_t)((cr << 11) | (cg << 5) | cb);
        }
    }
}

static void draw_preview(mp_shell_t *sh, mp_canvas_t *fb, mp_app_id_t id, int cx, int y, int n)
{
    const mp_app_desc_t *d = mp_app_get(id);
    if (!d || n < 16) return;
    int x = cx - n / 2, r = n / 10;
    uint16_t *p = sh->sessions[id].preview;
    if (!p || private_app(id)) {
        mp_gfx_fill_vgrad_round_rect(fb, x, y, n, n, r, 0x292C34, 0x14151A);
        mp_icon_draw_medallion(fb, d->icon, cx, y + n / 2, n / 3, false);
    } else {
        /* Rounded clipped nearest-neighbour blit. Avoid another full-screen buffer. */
        int step = (MP_PREVIEW_SIDE << 16) / n;
        for (int j = 0; j < n; ++j) {
            if (y + j < 0 || y + j >= fb->height) continue;
            int edge = j < n / 2 ? j : n - j - 1;
            int pad = edge < r ? r - (int)mp_sqrtf((float)(edge * (2 * r - edge))) : 0;
            int lo = x + pad < 0 ? -x : pad;
            int hi = x + n - pad > fb->width ? fb->width - x : n - pad;
            uint16_t *dst = fb->pixels + (y + j) * fb->width;
            const uint16_t *src = p + ((j * step) >> 16) * MP_PREVIEW_SIDE;
            for (int i = lo; i < hi; ++i) dst[x + i] = src[(i * step) >> 16];
        }
    }
    mp_gfx_stroke_round_rect(fb, x, y, n, n, r, 2, MP_C_GRAY4, 110);
}

void mp_switcher_show(mp_shell_t *sh)
{
    mp_shell_finish_recording(sh);
    if (sh->active_desc && (sh->active_desc->flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT))
        sh->app_paused = true;
    sh->settings_open = sh->cc_open = sh->editing = false;
    sh->switcher_open = true;
    mp_mcp_context_changed();
    sh->removed_view = false;
    sh->card_index = sh->card_dx = sh->card_dy = 0;
    sh->motion = 0;
    sh->dirty = true;
    if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_TICK);
}

void mp_motion_begin(mp_shell_t *sh, int kind, int from, int to)
{
    sh->motion = kind;
    sh->motion_start = sh->ctx.now_ms;
    sh->motion_from = from;
    sh->motion_to = to;
    sh->dirty = true;
}

static int motion_value(mp_shell_t *sh)
{
    float t = mp_clampf((sh->ctx.now_ms - sh->motion_start) / (float)MP_MOTION_MS, 0, 1);
    float u = 1.0f - t;
    return sh->motion_to + (int)((sh->motion_from - sh->motion_to) * u * u * u);
}

void mp_motion_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    if (fb->width != 480 || fb->height != 480) return;
    int kind = sh->motion;
    int v = motion_value(sh);
    if (sh->touch.down && sh->touch.sys_gesture == 3 && sh->active_desc) {
        v = mp_clampi(480 + (int)sh->touch.drag_dy * 2, CARD_SIDE, 480);
        kind = 1;
        sh->motion_app = sh->active_app;
        mp_canvas_clear(fb, MP_C_BG);
    }
    if (sh->cc_open || kind == 3 || sh->touch.sys_gesture == 2) {
        int height = kind == 3 ? v : 480;
        if (sh->touch.sys_gesture == 2) height = (int)sh->touch.drag_dy;
        else if (sh->touch.down && sh->cc_open) height += (int)sh->touch.drag_dy;
        height = mp_clampi(height, 0, 480);
        sh->cc_slide_y = height - 480;
        /* Keep the launcher or the last safe preview visible below the sheet.
         * Draw at the final offset, avoiding any framebuffer-sized copy. */
        if (height < 480) {
            if (sh->view == MP_SHELL_HOME) mp_home_render(sh, fb);
            else if (sh->view == MP_SHELL_DESKTOP) mp_desktop_render(sh, fb, 0);
            else {
                mp_canvas_clear(fb, MP_C_BG);
                if (sh->active_desc) draw_preview(sh, fb, sh->active_app, 240, 0, 480);
            }
        }
        if (height > 0) mp_cc_render(sh, fb);
        if (height > 10 && height < 480)
            mp_gfx_fill_round_rect(fb, 205, height - 11, 70, 5, 2, MP_C_GRAY3);
        return;
    }
    if (kind == 1) draw_preview(sh, fb, sh->motion_app, 240, (480 - v) / 2, v);
}

void mp_switcher_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    bool en = sh->ctx.lang_en;
    bool hidden = sh->removed_view;
    int count = hidden ? (int)mp_layout_count(sh->store, true) : sh->recent_count;
    mp_canvas_clear(fb, MP_C_BG);
    mp_gfx_fill_round_rect(fb, 48, 14, 384, 54, 27, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 48, 14, 384, 54, 27, 1, MP_C_GRAY5, 130);
    mp_gfx_fill_round_rect(fb, hidden ? 240 : 52, 18, 188, 46, 23, MP_C_GRAY5);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 48, 28, 192, MP_ALIGN_CENTER,
                         en ? "Recent" : "最近使用", hidden ? MP_C_TEXT_TER : MP_C_ORANGE, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 240, 28, 192, MP_ALIGN_CENTER,
                         en ? "Removed" : "已移除", hidden ? MP_C_ORANGE : MP_C_TEXT_TER, 255);
    if (!count) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 0, 230, 480, MP_ALIGN_CENTER,
            hidden ? (en ? "No removed apps" : "暂无已移除应用") : (en ? "No recent apps" : "暂无最近应用"),
            MP_C_GRAY3, 255);
        return;
    }
    int offset = sh->motion == 2 ? motion_value(sh) : sh->card_dx;
    for (int i = 0; i < count; ++i) {
        int cx = 240 + (i - sh->card_index) * CARD_STEP + offset;
        if (cx <= -144 || cx >= 624) continue;
        mp_app_id_t id = hidden ? (mp_app_id_t)mp_layout_nth(sh->store, i, true) : sh->recent_apps[i];
        const mp_app_desc_t *d = mp_app_get(id);
        if (!d) continue;
        int y = CARD_Y + ((i == sh->card_index && !hidden) ? sh->card_dy : 0);
        mp_font_draw_aligned(fb, MP_FONT_BODY, cx - 144, y - 37, 288, MP_ALIGN_CENTER,
                             en ? d->name_en : d->name_zh, MP_C_WHITE, 255);
        if (hidden) {
            mp_gfx_fill_round_rect(fb, cx - 144, y, CARD_SIDE, 260, 32, MP_C_CARD);
            mp_gfx_stroke_round_rect(fb, cx - 144, y, CARD_SIDE, 260, 32, 1, MP_C_GRAY5, MP_BORDER_CARD_A);
            mp_icon_draw_medallion(fb, d->icon, cx, y + 104, 132, false);
            mp_font_draw_aligned(fb, MP_FONT_BODY, cx - 144, y + 197, 288, MP_ALIGN_CENTER,
                                 en ? "Open once" : "打开一次", MP_C_TEXT_TER, 255);
        } else {
            draw_preview(sh, fb, id, cx, y, CARD_SIDE);
            if (id != sh->active_app && !sh->sessions[id].state && !d->session_tab) {
                mp_gfx_fill_round_rect(fb, cx - 76, y + 235, 152, 42, 21, MP_C_CARD);
                mp_gfx_stroke_round_rect(fb, cx - 76, y + 235, 152, 42, 21, 1, MP_C_GRAY5, MP_BORDER_FLOAT_A);
                mp_font_draw_aligned(fb, MP_FONT_SM, cx - 76, y + 247, 152, MP_ALIGN_CENTER,
                                     en ? "Reopen" : "重新打开", MP_C_GRAY2, 255);
            }
        }
    }
    if (hidden) {
        mp_gfx_fill_round_rect(fb, 116, 386, 248, 64, 32, MP_C_ORANGE);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 116, 404, 248, MP_ALIGN_CENTER,
                             en ? "Restore" : "恢复到桌面", MP_C_WHITE, 255);
    } else {
        char info[64];
        snprintf(info, sizeof(info), en ? "%d / %d   ·   Swipe up to close" : "%d / %d   ·   上划关闭",
                 sh->card_index + 1, count);
        mp_font_draw_aligned(fb, MP_FONT_SM, 0, 421, 480, MP_ALIGN_CENTER, info, MP_C_GRAY3, 255);
    }
}

void mp_switcher_release(mp_shell_t *sh, int x, int y, int dx, int dy, bool moved)
{
    bool hidden = sh->removed_view;
    int n = hidden ? (int)mp_layout_count(sh->store, true) : sh->recent_count;
    int i = sh->card_index;
    sh->dirty = true;
    sh->card_dx = sh->card_dy = 0;
    if (!moved && y < 74 && x >= 40 && x < 440) {
        sh->removed_view = x >= 240;
        sh->card_index = 0;
        return;
    }
    if (i < 0 || i >= n) {
        sh->switcher_open = false;
        return;
    }
    mp_app_id_t id = hidden ? (mp_app_id_t)mp_layout_nth(sh->store, i, true) : sh->recent_apps[i];
    if ((moved && abs(dx) > abs(dy)) || (!moved && y > 90 && y < 400 && (x < 72 || x >= 408))) {
        int dir = moved ? (dx < -54 ? 1 : dx > 54 ? -1 : 0) : (x < 72 ? -1 : 1);
        sh->card_index = mp_clampi(i + dir, 0, n - 1);
        mp_motion_begin(sh, 2, (moved ? mp_clampi(dx, -312, 312) : 0) + (sh->card_index - i) * CARD_STEP, 0);
    } else if (moved) {
        if (!hidden && dy < -80 && sh->touch.sy >= CARD_Y && sh->touch.sy <= 400 &&
            abs(sh->touch.sx - 240) <= 144) {
            if (id == sh->active_app) {
                mp_shell_return_to_launcher(sh);
                sh->switcher_open = true;
            }
            mp_session_forget(sh, id);
            sh->card_index = i > 0 && i >= sh->recent_count ? i - 1 : i;
            if (sh->ctx.haptic) sh->ctx.haptic(&sh->ctx, MP_HAPTIC_CLICK);
        }
    } else if (hidden && y >= 378 && abs(x - 240) <= 132) {
        if (mp_layout_restore(sh->store, id)) {
            if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
            sh->card_index = i > 0 && i >= n - 1 ? i - 1 : i;
            mp_shell_toast(sh, sh->ctx.lang_en ? "Restored" : "已恢复");
        }
    } else if (y >= 80 && y < (hidden ? 375 : 405) && abs(x - 240) <= 144) {
        sh->switcher_open = false;
        if (id != sh->active_app) mp_shell_resume_app(sh, id);
    } else {
        sh->switcher_open = false;
    }
}
