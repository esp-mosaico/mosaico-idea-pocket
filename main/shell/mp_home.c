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
#include <string.h>

static const char *const k_wday_zh[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
static const char *const k_wday_en[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

static const int k_quick_cx[3] = {88, 240, 392};
#define HOME_QUICK_CY  350
#define HOME_QUICK_DIA 118

static bool build_hero_subline(const mp_shell_t *sh, char *line1, size_t c1, char *line2, size_t c2)
{
    const mp_sensors_t *s = &sh->sensors;
    const mp_store_t *st = sh->store;
    const mp_bg_t *bg = &sh->bg;
    bool en = st->lang_en != 0;

    if (sh->home_hero_mode == 2 || (sh->home_hero_mode == 0 && mp_bg_any_active(bg))) {
        mp_task_id_t id = mp_task_next(bg, MP_TASK_NONE, 1);
        if (id) {
            mp_task_label(sh, id, line1, c1, line2, c2);
            return false;
        }
    }

    if (sh->home_hero_mode == 1) {
        for (int i = 0; i < MP_COUNTDOWN_MAX; i++) {
            if (st->countdowns[i].used) {
                const char *lbl = st->countdowns[i].label;
                if (!lbl[0]) lbl = en ? "Countdown" : "倒数日";
                else if (en && strcmp(lbl, "元旦") == 0) lbl = "New Year";
                else if (en && strcmp(lbl, "春节") == 0) lbl = "Spring Fest";
                snprintf(line1, c1, "%s", lbl);
                snprintf(line2, c2, "%04u.%02u.%02u",
                         (unsigned)st->countdowns[i].year,
                         (unsigned)st->countdowns[i].month,
                         (unsigned)st->countdowns[i].day);
                return false;
            }
        }
        snprintf(line1, c1, en ? "COUNTDOWN" : "倒数日");
        snprintf(line2, c2, en ? "Tap Calendar" : "在日历中添加");
        return false;
    }

    if (sh->home_hero_mode == 3) {
        snprintf(line1, c1, en ? "POWER · AI" : "电量 · 小智");
        snprintf(line2, c2, "%u%% · %s",
                 (unsigned)s->battery_pct,
                 s->wifi_online ? (en ? "Online" : "在线") : (en ? "Offline" : "离线"));
        return false;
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
    } else if (mp_shell_is_christmas(sh) && sh->home_hero_mode == 0) {
        snprintf(line2, c2, en ? "Merry Christmas!" : "圣诞快乐！");
        return true;
    } else if (s->camera_ready && s->xiaozhi_ready) {
        snprintf(line2, c2, en ? "Cam · AI Ready" : "相机 · 小智就绪");
    } else if (s->camera_ready) {
        snprintf(line2, c2, en ? "Bat %u%% · Cam Ready" : "电量 %u%% · 相机就绪", (unsigned)s->battery_pct);
    } else if (s->xiaozhi_ready) {
        snprintf(line2, c2, en ? "Bat %u%% · AI Ready" : "电量 %u%% · 小智就绪", (unsigned)s->battery_pct);
    } else {
        snprintf(line2, c2, en ? "Bat %u%% · Tap Info" : "电量 %u%% · 点按切换", (unsigned)s->battery_pct);
    }
    return false;
}

static inline uint32_t snow_hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static float home_snow_burst(const mp_shell_t *sh)
{
    if (!sh || sh->home_snow_burst_until_ms == 0u) return 0.0f;
    int32_t rem = (int32_t)(sh->home_snow_burst_until_ms - sh->ctx.now_ms);
    if (rem <= 0) return 0.0f;
    float b = mp_clampf((float)rem * (1.0f / 2200.0f), 0.0f, 1.0f);
    return b * (2.0f - b);
}

static void draw_tiny_snowflake(mp_canvas_t *fb, float fx, float fy, float arm,
                                float base_rad, float thick, uint16_t col, uint8_t alpha)
{
    for (int k = 0; k < 3; ++k) {
        float a = base_rad + (float)k * 1.0471976f;
        float dx = mp_cosf(a) * arm;
        float dy = mp_sinf(a) * arm;
        mp_gfx_line(fb, fx - dx, fy - dy, fx + dx, fy + dy, thick, col, alpha);
    }
    mp_gfx_fill_circle(fb, fx, fy, 1.05f, MP_C_WHITE, alpha);
}

/* Delicate thin snow drift hugging the Hero card's r40 top edge (stays <= y=71, clear of y=80 text). */
static void hero_snow_sample(float t, float *ox, float *oy, float *orad, float *oenv)
{
    float x = 40.0f + t * 400.0f;
    float top_y = 62.0f;
    if (x < 53.0f) {
        float dx = 53.0f - x;
        top_y = 102.0f - mp_sqrtf(1600.0f - dx * dx);
    } else if (x > 427.0f) {
        float dx = x - 427.0f;
        top_y = 102.0f - mp_sqrtf(1600.0f - dx * dx);
    }
    float env = 1.0f;
    if (t < 0.08f) {
        float e = t / 0.08f;
        env = e * e * (3.0f - 2.0f * e);
    } else if (t > 0.92f) {
        float e = (1.0f - t) / 0.08f;
        env = e * e * (3.0f - 2.0f * e);
    }
    float wave = 0.52f + 0.24f * mp_sinf(t * 17.5f + 0.4f)
               + 0.14f * mp_sinf(t * 31.0f - 1.1f)
               + 0.10f * mp_cosf(t * 9.2f + 0.7f);
    float drip1 = (t - 0.37f) * 28.0f;
    float drip2 = (t - 0.73f) * 32.0f;
    float drip = 2.6f / (1.0f + drip1 * drip1) + 2.2f / (1.0f + drip2 * drip2);
    float thick = (3.4f + wave * 3.0f + drip) * env;
    *ox = x;
    *oy = top_y + thick * 0.44f - 0.45f * env;
    *orad = thick * 0.58f;
    *oenv = env;
}

static void render_hero_snow_cap(mp_canvas_t *fb)
{
    const int steps = 200;
    const uint16_t sh_col = mp_rgb565_rgb(0x0B, 0x10, 0x18);
    const uint16_t rim_col = mp_rgb565_rgb(0xC6, 0xDA, 0xEE);
    const uint16_t top_col = mp_rgb565_rgb(0xF6, 0xFA, 0xFF);
    static const float k_dy[3] = {1.7f, 0.8f, 0.0f};
    static const float k_rs[3] = {1.00f, 0.95f, 0.88f};
    static const uint8_t k_al[3] = {86u, 232u, 248u};
    const uint16_t cols[3] = {sh_col, rim_col, top_col};

    for (int pass = 0; pass < 3; ++pass) {
        for (int i = 0; i <= steps; ++i) {
            float x, y, r, env;
            hero_snow_sample((float)i * (1.0f / (float)steps), &x, &y, &r, &env);
            if (env < 0.05f) continue;
            float pr = r * k_rs[pass];
            uint8_t a = k_al[pass];
            if (pr < 1.15f) {
                a = (uint8_t)((float)a * (pr / 1.15f));
                pr = 1.15f;
            }
            if (a >= 6u) mp_gfx_fill_circle(fb, x, y + k_dy[pass], pr, cols[pass], a);
        }
    }
}

static void render_home_snow(const mp_shell_t *sh, mp_canvas_t *fb, bool foreground)
{
    const float burst = home_snow_burst(sh);
    const uint32_t ms = sh->ctx.now_ms + sh->home_snow_boost_ms;
    const float span = 496.0f;
    const int lo = foreground ? 18 : 0;
    const int hi = foreground ? ((burst > 0.01f) ? 58 : 40) : 18;
    for (int i = lo; i < hi; ++i) {
        bool extra = (i >= 40);
        uint32_t h0 = snow_hash((uint32_t)(i + 1) * 2654435761u);
        uint32_t h1 = snow_hash(h0 ^ 0x9E3779B9u);
        uint32_t h2 = snow_hash(h1 ^ 0x85EBCA6Bu);
        float u0 = (float)(h0 & 0xFFFFu) * (1.0f / 65536.0f);
        float u1 = (float)((h0 >> 16) & 0xFFFFu) * (1.0f / 65536.0f);
        float u2 = (float)(h1 & 0xFFFFu) * (1.0f / 65536.0f);

        int layer = extra ? ((i & 1) ? 2 : 1) : ((i < 10) ? 0 : ((i < 34) ? 1 : 2));
        uint32_t fall_ms = (layer == 0) ? (17500u + (h2 % 9000u))
                         : (layer == 1) ? (11500u + (h2 % 5500u))
                                        : (8200u + (h2 % 3800u));
        uint32_t sway_ms = (layer == 0) ? (5200u + ((h1 >> 16) % 2800u))
                         : (layer == 1) ? (3800u + ((h1 >> 16) % 2200u))
                                        : (2900u + ((h1 >> 16) % 1800u));
        float parallax = (layer == 0) ? 0.5f : ((layer == 1) ? 1.0f : 1.5f);
        float amp = ((layer == 0) ? (5.0f + u2 * 5.0f)
                   : (layer == 1) ? (8.0f + u2 * 8.0f)
                                  : (10.0f + u2 * 9.0f)) * (1.0f + burst * 1.4f);
        float rad = extra ? (1.5f + u1 * 1.3f)
                  : (i < 10) ? (1.1f + u1 * 0.6f)
                  : (i < 18) ? (1.6f + u1 * 0.8f)
                  : (i < 34) ? (1.2f + u1 * 0.9f)
                             : (2.0f + u1 * 0.7f);
        uint8_t alpha = extra ? (uint8_t)((120.0f + u2 * 85.0f) * burst)
                      : (i < 10) ? (uint8_t)(78u + (h2 % 48u))
                      : (i < 18) ? (uint8_t)(132u + (h2 % 56u))
                      : (i < 34) ? (uint8_t)(98u + (h2 % 68u))
                                 : (uint8_t)(156u + (h2 % 48u));
        uint16_t col = (layer == 0) ? mp_rgb565_rgb(0xC8, 0xE0, 0xF8)
                     : (layer == 1) ? mp_rgb565_rgb(0xEE, 0xF6, 0xFF)
                                    : ((i & 1) ? mp_rgb565_rgb(0xFC, 0xFC, 0xFF)
                                               : mp_rgb565_rgb(0xE4, 0xF2, 0xFF));

        float fy = ((float)((ms + (h1 % fall_ms)) % fall_ms) / (float)fall_ms) * span - 8.0f;
        if (foreground && fy < 42.0f) alpha = (uint8_t)((alpha * 2u) / 5u);
        if (alpha < 6u) continue;
        float sway_ang = ((float)((ms + (h2 % sway_ms)) % sway_ms) / (float)sway_ms) * 6.2831853f;
        float fx = u0 * span + sh->home_snow_drift * parallax + mp_sinf(sway_ang) * amp;
        while (fx >= span) fx -= span;
        while (fx < 0.0f) fx += span;
        fx -= 8.0f;

        if ((i >= 34 && i < 40) || i >= 52) {
            uint32_t spin_ms = 6400u + (h0 % 3200u);
            float base = ((float)(ms % spin_ms) / (float)spin_ms) * 6.2831853f;
            draw_tiny_snowflake(fb, fx, fy, rad * 1.45f, base, 1.15f, col, alpha);
        } else {
            mp_gfx_fill_circle(fb, fx, fy, rad, col, alpha);
        }
    }
}

void mp_home_render(mp_shell_t *sh, mp_canvas_t *fb)
{
    const mp_sensors_t *s = &sh->sensors;
    const mp_store_t *st = sh->store;
    bool en = st->lang_en != 0;
    bool xmas = mp_shell_is_christmas(sh);

    mp_canvas_clear(fb, MP_C_BG);
    if (xmas) render_home_snow(sh, fb, false);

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

    /* Official 22-home Hero card: 454x206 r40 #181819 @(13, 62) */
    mp_gfx_fill_round_rect(fb, 13, 62, 454, 206, 40, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 13, 62, 454, 206, 40, 1, MP_C_GRAY5, MP_BORDER_FLOAT_A);
    if (xmas) render_hero_snow_cap(fb);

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
    bool xmas_greet = build_hero_subline(sh, line1, sizeof(line1), line2, sizeof(line2));
    mp_font_draw(fb, MP_FONT_BODY, 36, 176, line1, MP_C_TEXT_TER, 255);

    /* High-contrast status pill */
    bool showing_bg = mp_bg_any_active(&sh->bg) && (sh->home_hero_mode == 0 || sh->home_hero_mode == 2);
    uint16_t pill_bg = showing_bg ? MP_C_ORANGE
                     : (xmas_greet ? mp_rgb565_rgb(0x2D, 0x1D, 0x20)
                                   : MP_C_HERO);
    mp_gfx_fill_round_rect(fb, 34, 214, 226, 36, 18, pill_bg);
    if (!showing_bg && !xmas_greet) {
        mp_gfx_stroke_round_rect(fb, 34, 214, 226, 36, 18, 1, MP_C_GRAY5, 95);
    }
    if (xmas_greet) {
        mp_gfx_stroke_round_rect(fb, 34, 214, 226, 36, 18, 1, mp_rgb565_rgb(0xC8, 0x36, 0x38), 130);
        float spin = ((float)((sh->ctx.now_ms + sh->home_snow_boost_ms) % 9000u) / 9000.0f) * 6.2831853f;
        draw_tiny_snowflake(fb, 51.0f, 232.0f, 4.6f, spin, 1.25f, mp_rgb565_rgb(0xFC, 0xE8, 0xEA), 235u);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, xmas_greet ? 64 : 46, 223, xmas_greet ? 184 : 202, MP_ALIGN_LEFT,
                         line2, (showing_bg || xmas_greet) ? MP_C_WHITE : MP_C_TEXT, 255);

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
    if (xmas) render_home_snow(sh, fb, true);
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
