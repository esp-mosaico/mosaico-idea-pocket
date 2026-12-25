// SPDX-License-Identifier: Apache-2.0
/**
 * Comprehensive Host unit test suite for Mosaico Pocket (ASan + UBSan).
 */
#include <assert.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mp_app.h"
#include "mp_components.h"
#include "mp_assets.h"
#include "mp_audio.h"
#include "mp_bg.h"
#include "mp_compact_ui.h"
#include "mp_dsp.h"
#include "mp_hw_bridge.h"
#include "mp_photo_save.h"
#include "mp_jpeg_enc.h"
#include "mp_lunar.h"
#include "mp_market_net.h"
#include "mp_netease_net.h"
#include "mp_theme.h"
#include "mp_mcp_tools.h"
#include "mp_music_theory.h"
#include "mp_shell.h"
#include "mp_storage_nand.h"
#include "mp_store.h"
#include "mp_transfer_ble.h"
#include "mp_transfer_http.h"
#include "mosaico_runtime.h"
#include "../../main/apps/games/undercover/app_private.h"

/* Minimal runtime stubs for linking product_content_adapter if pulled */
static mosaico_state_t s_rt;
bool mosaico_board_product_state_save(void) { return true; }
const mosaico_state_t *mosaico_rt_state(void) { return &s_rt; }
uint32_t mosaico_rt_now_ms(void) { return 0u; }
bool mosaico_rt_pointer_sample(int16_t *x, int16_t *y) { (void)x; (void)y; return false; }
void mosaico_rt_toast(const char *t) { (void)t; }
void mosaico_rt_ui_cue(mosaico_ui_cue_t c) { (void)c; }
void mosaico_rt_set_product_managed_startup(bool e) { (void)e; }
void mosaico_rt_set_status_bar_visible(bool v) { (void)v; }
bool mosaico_rt_set_rounded_glass_layout(bool e) { (void)e; return true; }
void mosaico_rt_set_product_modal(bool v) { (void)v; }
bool mosaico_rt_set_brightness(uint8_t p) { (void)p; return true; }
bool mosaico_rt_set_volume(uint8_t p) { (void)p; return true; }
bool mosaico_rt_set_speaker_muted(bool m) { (void)m; return true; }
bool mosaico_rt_open_wifi_setup(void) { return true; }
bool mosaico_rt_product_voice_toggle(void) { return true; }

static void test_font_masks(void)
{
    const mp_font_face_t *body = mp_font_get(MP_TYPE_LABEL);
    const mp_font_face_t *legacy = mp_font_get(MP_FONT_DISP_24);
    assert(legacy->glyphs == body->glyphs && legacy->bitmap == body->bitmap);
    assert(legacy->line_height == body->line_height && legacy->ascent == body->ascent);
    for (int id = 0; id < MP_FONT_COUNT; ++id) {
        const mp_font_face_t *face = mp_font_get(id);
        for (unsigned i = 0; i < face->glyph_count; ++i) {
            const mp_glyph_t *g = &face->glyphs[i];
            assert(mp_font_find_glyph(face, g->codepoint) == g);
            size_t raw_size = ((g->w + 1u) / 2u) * g->h;
            if (g->rle_size) assert(g->rle_size < raw_size);
            if (i + 1 < face->glyph_count) {
                assert(g[1].codepoint > g->codepoint);
                assert(g[1].offset == g->offset + (g->rle_size ? g->rle_size : raw_size));
            }
        }
    }
    assert(!mp_font_find_glyph(mp_font_get(MP_TYPE_HERO), 'A'));
    assert(mp_font_measure(MP_TYPE_HERO, "A") == mp_font_measure(MP_TYPE_TITLE, "A"));
    assert(mp_font_measure(MP_TYPE_HERO, "\xF4\x8F\xBF\xBF") == mp_font_measure(MP_TYPE_TITLE, "?"));
    assert(mp_font_find_glyph(mp_font_get(MP_TYPE_VALUE), 0x266f));

    /* Odd width, two kinds of run, escaped 0x7x and literal A4 samples. */
    static const uint8_t raw[] = {
        0,0,0,0,0x7a,0xff,0xff,0xff,0xf0,
        0xff,0xff,0xff,0xff,0x70,0,0,0,0,
        0,0,0,0,0,0,0,0,0xa0,
    };
    static const uint8_t packed[] = {0x73,0x70,0x7a,0x7a,0xf0, 0x7b,0x70,0x70,0x73, 0x77,0xa0};
    const mp_font_face_t plain = {.bitmap = raw}, encoded = {.bitmap = packed};
    const mp_glyph_t glyph = {.w = 17, .h = 3};
    mp_glyph_t rle = glyph;
    rle.rle_size = sizeof(packed);
    uint16_t a[64 * 16], b[64 * 16];
    mp_canvas_t ca, cb;
    const float scales[] = {1, 0.72f, 1.56f, 2.6f};
    for (unsigned i = 0; i < sizeof(scales) / sizeof(scales[0]); ++i) {
        for (int clip = 0; clip < 2; ++clip) {
            mp_canvas_init(&ca, a, 64, 16);
            mp_canvas_init(&cb, b, 64, 16);
            memset(a, 0x5a, sizeof(a));
            memset(b, 0x5a, sizeof(b));
            if (clip) {
                mp_canvas_set_clip(&ca, 5, 1, 11, 8);
                mp_canvas_set_clip(&cb, 5, 1, 11, 8);
            }
            uint8_t alpha = clip ? 131 : 255;
            mp_font_blit_glyph(&ca, &plain, &glyph, 2, 0, scales[i], MP_C_ORANGE, alpha);
            mp_font_blit_glyph(&cb, &encoded, &rle, 2, 0, scales[i], MP_C_ORANGE, alpha);
            assert(ca.dirty_valid && cb.dirty_valid);
            assert(!memcmp(a, b, sizeof(a)));

            uint8_t mask[64 * 16];
            int w = (int)(glyph.w * scales[i] + 0.5f);
            int h = (int)(glyph.h * scales[i] + 0.5f);
            assert(!mp_font_scale_mask(&encoded, &rle, scales[i], mask, w * h - 1));
            assert(mp_font_scale_mask(&encoded, &rle, scales[i], mask, w * h));
            memset(b, 0x5a, sizeof(b));
            mp_gfx_blit_alpha8_scaled(&cb, 2, 0, w, h, mask, w, w, h, MP_C_ORANGE, alpha);
            assert(!memcmp(a, b, sizeof(a)));
        }
    }
    /* Compare the combined A4 rounding against both original rounding steps. */
    mp_canvas_init(&ca, a, 64, 16);
    const uint8_t ramp[] = {0x01,0x23,0x45,0x67,0x89,0xab,0xcd,0xef};
    for (unsigned alpha = 0; alpha <= 255; ++alpha) {
        memset(a, 0x5a, sizeof(a));
        mp_gfx_blit_alpha4(&ca, 0, 0, ramp, 16, 1, MP_C_ORANGE, alpha);
        for (unsigned i = 0; i < 16; ++i)
            assert(a[i] == mp_blend565(0x5a5a, MP_C_ORANGE, (i * 17 * alpha + 127) / 255));
    }
    /* A truncated escape may not read into the next glyph. */
    rle.rle_size = 2;
    mp_canvas_clear_dirty(&cb);
    mp_font_blit_glyph(&cb, &encoded, &rle, 2, 0, 1, MP_C_WHITE, 255);
    assert(!cb.dirty_valid);
}

static void test_shared_labels(void)
{
    const mp_font_id_t font = MP_TYPE_LABEL;
    int w = mp_font_measure(font, "时钟...");
    assert(mp_ui_label_font("时钟...", w) == font);
    assert(mp_ui_label_font("时钟...", w - 1) == MP_TYPE_CAPTION);
    int step = mp_font_line_height(font) + 4;
    assert(mp_font_measure_wrapped_h(font, w, "") == 0);
    assert(mp_font_measure_wrapped_h(font, w, "时钟\n12:00") == 2 * step);
    assert(mp_font_measure_wrapped_h(font, mp_font_measure(font, "word"), "时word") == 2 * step);

    uint16_t a[160 * 40] = {0}, b[160 * 40] = {0};
    mp_canvas_t ca, cb;
    mp_canvas_init(&ca, a, 160, 40);
    mp_canvas_init(&cb, b, 160, 40);
    mp_canvas_set_clip(&ca, 3, 1, 154, 38);
    mp_rect_t clip = ca.clip;
    mp_ui_label(&ca, (mp_box_t){8, 0, w, 40}, font, MP_ALIGN_RIGHT, "时钟设置 Clock", MP_C_TEXT);
    mp_font_draw(&cb, font, 8, (40 - mp_font_line_height(font)) / 2, "时钟...", MP_C_TEXT, 255);
    assert(!memcmp(a, b, sizeof(a)) && !memcmp(&ca.clip, &clip, sizeof(clip)));
    mp_canvas_clear_dirty(&ca);
    mp_ui_label(&ca, (mp_box_t){8, 0, 1, 40}, font, MP_ALIGN_RIGHT, "Clock", MP_C_TEXT);
    assert(!ca.dirty_valid);

    assert(mp_compact_hit_back(MP_NAV_BACK_W - 1, MP_COMPACT_HEADER_H - 1));
    assert(!mp_compact_hit_back(MP_NAV_BACK_W, 20));
    assert(!mp_compact_hit_right(MP_NAV_ACTION_X, MP_COMPACT_HEADER_H));
    assert(mp_ui_hit_header_right(MP_NAV_ACTION_X, MP_NAV_BAR_H - 1));
    assert(!mp_ui_hit_header_right(MP_NAV_ACTION_X - 1, 20));
    assert(mp_compact_header_left(&ca, "Long title", 126, MP_C_TEXT) <= 122);
    assert(ca.dirty_valid && ca.dirty.x1 <= 122);
    assert(mp_ui_hit_pause_sheet(84, 158) == 0);
    assert(mp_ui_hit_pause_sheet(84, 220) == -1);
    assert(mp_ui_hit_pause_sheet(395, 232) == 1);
    assert(mp_ui_hit_pause_sheet(395, 367) == 2);
    assert(mp_ui_hit_pause_sheet(396, 367) == -1);
}

static void test_store_roundtrip(void)
{
    mp_store_t s;
    mp_store_defaults(&s);
    assert(sizeof(mp_store_t) <= 4096u);
    assert(mp_store_validate(&s, sizeof(s), NULL));

    /* Corrupt magic must fail */
    s.magic = 0x12345678u;
    assert(!mp_store_validate(&s, sizeof(s), NULL));

    /* Out-of-range fields get clamped by sanitize */
    mp_store_defaults(&s);
    s.brightness_pct = 1;
    s.volume_pct = 250;
    s.octave_a4_hz = 500;
    s.watch_skin = 9;
    mp_store_sanitize(&s);
    assert(s.brightness_pct >= 10 && s.brightness_pct <= 100);
    assert(s.volume_pct <= 100);
    assert(s.octave_a4_hz >= 415 && s.octave_a4_hz <= 446);
    assert(s.watch_skin < MP_WATCH_SKIN_COUNT);
    /* Non-terminated strings must be forced NUL-terminated */
    memset(s.countdowns[0].label, 'A', sizeof(s.countdowns[0].label));
    mp_store_sanitize(&s);
    assert(s.countdowns[0].label[sizeof(s.countdowns[0].label) - 1u] == '\0');
    printf("[PASS] store_roundtrip (sizeof=%zu <= 4096)\n", sizeof(mp_store_t));
}

static void test_registry_and_aliases(void)
{
    /* Verify 36 apps cleanly occupy 6x6 grid with no duplicates */
    bool seen[MP_PAGE_CAP][MP_APPS_PER_PAGE];
    memset(seen, 0, sizeof(seen));
    for (int i = 0; i < MP_APP_LIMIT; i++) {
        if (i >= MP_APP_COUNT && !mp_app_get(i)) continue;
        const mp_app_desc_t *d = mp_app_get((mp_app_id_t)i);
        assert(d != NULL);
        assert(d->id == (mp_app_id_t)i);
        assert(d->page < MP_PAGE_CAP && d->slot < MP_APPS_PER_PAGE);
        assert(!seen[d->page][d->slot]);
        seen[d->page][d->slot] = true;
        assert(mp_app_at(d->page, d->slot) == d);

        /* Every slug, ZH name, EN name resolves to its exact app */
        mp_app_id_t out_app = MP_APP_NONE;
        uint8_t out_tab = 0;
        assert(mp_app_resolve_alias(d->slug, &out_app, &out_tab) && out_app == d->id);
        assert(mp_app_resolve_alias(d->name_zh, &out_app, &out_tab) && out_app == d->id);
        assert(mp_app_resolve_alias(d->name_en, &out_app, &out_tab) && out_app == d->id);
    }

    /* Key spoken ZH/EN synonyms & sub-tab jumps */
    struct { const char *q; mp_app_id_t app; uint8_t tab; } cases[] = {
        {"手电筒",     MP_APP_LIGHT,    0},
        {"番茄钟",     MP_APP_FOCUS,    0},
        {"指南针",     MP_APP_LEVEL,    1},
        {"取色器",     MP_APP_CAMERA,   2},
        {"哨兵监控",   MP_APP_CAMERA,   1},
        {"秒表",       MP_APP_CLOCK,    1},
        {"倒计时",     MP_APP_CLOCK,    2},
        {"方块堆叠",   MP_APP_ARCADE,   0},
        {"贪吃蛇",     MP_APP_ARCADE,   1},
        {"木鱼",       MP_APP_FIDGET,   4},
        {"分贝仪",     MP_APP_METERS,   0},
        {"光照计",     MP_APP_METERS,   1},
        {"调音器",     MP_APP_TUNER,    0},
        {"节拍器",     MP_APP_BEAT,     0},
        {"计算器",     MP_APP_REMOTE,   0},
        {"粉丝牌",     MP_APP_MORSE,    0},
        {"深矿寻宝",   MP_APP_COPYCAT,  0},
        {"推箱子",     MP_APP_STRATEGY, 1},
        {"合数方块",   MP_APP_STRATEGY, 0},
        {"航班雷达",   MP_APP_SILK,     0},
        {"滚珠迷宫",   MP_APP_REFLEX,   1},
        {"弹珠机",     MP_APP_REFLEX,   0},
        {"小决定",     MP_APP_LUCKY,    0},
        {"电子鱼缸",   MP_APP_LIQUID,   0},
        {"行情表情",   MP_APP_STREAK,   0},
        {"天气地球",   MP_APP_WELLNESS, 0},
        {"信号雷达",   MP_APP_SCORE,    0},
        {"每日灵签",   MP_APP_EAR,      0},
        {"塔罗",       MP_APP_EAR,      2},
        {"rain",       MP_APP_NOISE,    0},
        {"ai",         MP_APP_XIAOZHI,  0},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        mp_app_id_t app = MP_APP_NONE;
        uint8_t tab = 99;
        assert(mp_app_resolve_alias(cases[i].q, &app, &tab));
        assert(app == cases[i].app && tab == cases[i].tab);
    }
    printf("[PASS] registry_and_aliases (36/36 apps + 15 spoken sub-tab synonyms)\n");
}

static void test_mcp_catalog_and_dispatch(void)
{
    size_t bytes = mp_mcp_catalog_bytes();
    assert(bytes > 0u && bytes <= MP_MCP_CATALOG_BUDGET);

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    assert(sh != NULL);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);

    /* 1. list_apps */
    mp_mcp_cmd_t cmd;
    mp_mcp_reply_t rep;
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_LIST_APPS;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    char expected_count[32];
    snprintf(expected_count, sizeof(expected_count), "\"count\":%u", mp_layout_count(&st, false));
    assert(rep.ok && strstr(rep.json, expected_count) != NULL);

    /* 2. open_app with ZH synonym + sub-tab */
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_OPEN_APP;
    snprintf(cmd.arg_str, sizeof(cmd.arg_str), "指南针");
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && sh->active_app == MP_APP_LEVEL && sh->ctx.initial_tab == 1);

    /* 3. focus_control start pomodoro */
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_FOCUS_CONTROL;
    snprintf(cmd.action, sizeof(cmd.action), "start_pomodoro");
    cmd.arg_int = 25;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && sh->bg.pomo_running && sh->active_app == MP_APP_FOCUS);

    /* 4. lucky_draw dice */
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_LUCKY_DRAW;
    snprintf(cmd.action, sizeof(cmd.action), "dice");
    cmd.arg_int = 2;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && strstr(rep.json, "\"dice\"") != NULL);

    /* 5. go_home */
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_GO_HOME;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && sh->view == MP_SHELL_HOME);

    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(sh);
    printf("[PASS] mcp_catalog_and_dispatch (%zu / %u bytes <= budget)\n",
           bytes, (unsigned)MP_MCP_CATALOG_BUDGET);
}

static void test_dsp_yin_and_fft(void)
{
    mp_dsp_t d;
    mp_dsp_init(&d, 440u);

    const float freqs[3] = {82.41f, 440.0f, 1046.50f}; /* E2, A4, C6 */
    const int expected_midi[3] = {40, 69, 84};

    int16_t buf[1024];
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 1024; i++) {
            float s = sinf(2.0f * 3.14159265f * freqs[k] * (float)i / 16000.0f);
            buf[i] = (int16_t)(s * 20000.0f);
        }
        mp_dsp_feed(&d, buf, 1024);
        mp_dsp_analyze(&d);
        float err_cents = 1200.0f * log2f(d.pitch_hz / freqs[k]);
        assert(d.pitch_conf > 0.7f);
        assert(d.midi_note == expected_midi[k]);
        assert(fabsf(err_cents) < 1.5f);
    }
    assert(d.db_fast > 50.0f);
    printf("[PASS] dsp_yin_and_fft (E2/A4/C6 pitch error < +/-1.5c, dB(A)=%.1f)\n", (double)d.db_fast);
}

static void test_bg_alert_game_protection(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_bg_t bg;
    mp_bg_init(&bg);
    mp_sensors_t sen;
    memset(&sen, 0, sizeof(sen));
    sen.hour = 14;

    /* 1. During game with GAME_PAUSE_ON_ALERT -> alert pauses game */
    bool pause_req = false;
    mp_bg_push_alert(&bg, &st, &sen, MP_ALERT_TIMER, 0, "Timer", "Done",
                     MP_APP_FLAG_GAME_PAUSE_ON_ALERT, &pause_req);
    assert(bg.has_active_alert && pause_req);
    mp_bg_dismiss_alert(&bg);

    /* 2. During Copycat (DEFER_ALERT) -> alert is deferred until flush */
    pause_req = false;
    mp_bg_push_alert(&bg, &st, &sen, MP_ALERT_WATER, 0, "Water", "Drink",
                     MP_APP_FLAG_DEFER_ALERT, &pause_req);
    assert(!bg.has_active_alert && bg.has_deferred_alert);
    mp_bg_flush_deferred(&bg, 0, &pause_req);
    assert(bg.has_active_alert && !bg.has_deferred_alert);
    mp_bg_dismiss_alert(&bg);

    /* 3. During DND (23:00-08:00), wellness reminders suppressed, alarms still fire */
    st.dnd_enabled = 1;
    sen.hour = 23;
    mp_bg_push_alert(&bg, &st, &sen, MP_ALERT_SIT, 0, "Sit", "Stand up", 0, &pause_req);
    assert(!bg.has_active_alert);
    mp_bg_push_alert(&bg, &st, &sen, MP_ALERT_ALARM, 0, "Alarm", "Wake up", 0, &pause_req);
    assert(bg.has_active_alert);
    printf("[PASS] bg_alert_game_protection (pause, defer, DND rules)\n");
}

static void test_shell_navigation_and_render(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);

    /* Render Home, swipe left -> Desktop Page 0, open Settings, AI back -> Desktop -> Home */
    mp_shell_render(sh, &fb);
    mp_shell_pointer(sh, true, 400, 240, 100);
    mp_shell_pointer(sh, true, 120, 240, 150);
    mp_shell_pointer(sh, false, 120, 240, 180);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 0);
    mp_shell_render(sh, &fb);

    mp_shell_open_app(sh, MP_APP_SETTINGS, 1); /* Unified Settings Overlay -> Hardware sub-page */
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_HARDWARE);
    mp_shell_render(sh, &fb);

    mp_shell_on_ai_click(sh, 300); /* Hardware sub-page -> Settings Root */
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_ROOT);
    mp_shell_on_ai_click(sh, 350); /* Settings Root -> closes back to Desktop */
    assert(!sh->settings_open && sh->view == MP_SHELL_DESKTOP);
    mp_shell_on_ai_click(sh, 400); /* Desktop -> Home */
    assert(sh->view == MP_SHELL_HOME);

    /* Home owns a boot-local face. Holding beyond the threshold must toggle only once. */
    bool initial = sh->home_regulator;
    st.watch_skin = MP_WATCH_MINIMAL;
    for (int i = 0; i < 2; ++i) {
        uint32_t t = 1000 + i * 2000;
        mp_shell_pointer(sh, true, 366, 166, t);
        mp_shell_tick(sh, t+519, 33);
        assert(sh->home_regulator == (i ? !initial : initial));
        mp_shell_tick(sh, t+520, 1);
        mp_shell_tick(sh, t+900, 33);
        mp_shell_pointer(sh, false, 366, 166, t+910);
        assert(sh->view == MP_SHELL_HOME && !sh->editing);
        assert(sh->home_regulator == (i ? initial : !initial));
        assert(st.watch_skin == MP_WATCH_MINIMAL);
        sh->sensors.second = 15;
        mp_shell_tick(sh, t+1000, 33);
        mp_shell_render(sh, &fb);
        int px = sh->home_regulator ? 433 : 420;
        int py = sh->home_regulator ? 161 : 166;
        uint16_t marker = fb_px[py * 480 + px];
        sh->sensors.second = 30;
        mp_shell_tick(sh, t+1500, 33);
        assert(sh->dirty);
        mp_shell_render(sh, &fb);
        assert(marker != fb_px[py * 480 + px]);
    }
    mp_shell_pointer(sh, true, 366, 166, 6000);
    mp_shell_pointer(sh, false, 366, 166, 6060);
    assert(sh->active_app == MP_APP_CLOCK);
    mp_shell_go_home(sh);
    assert(sh->home_regulator == initial && st.watch_skin == MP_WATCH_MINIMAL);
    mp_shell_open_app(sh, MP_APP_CLOCK, 0);
    mp_shell_pointer(sh, true, 429, 31, 7000);
    mp_shell_pointer(sh, false, 429, 31, 7060);
    assert(st.watch_skin == MP_WATCH_MINIMAL && sh->home_regulator != initial);
    mp_settings_ui_t display;
    mp_settings_init_ui(&display, MP_SET_PAGE_DISPLAY);
    display.scroll_y = 220;
    for (int side = 0; side < 2; ++side) {
        bool close = false, cc = false;
        int x = side ? 348 : 130;
        mp_settings_pointer(&sh->ctx, &display, true, false, x, 264, 0, &close, &cc);
        mp_settings_pointer(&sh->ctx, &display, false, false, x, 264, 0, &close, &cc);
        assert(!close && !cc && sh->home_regulator == (side != 0));
        assert(st.watch_skin == MP_WATCH_MINIMAL);
    }
    mp_shell_go_home(sh);

    /* Audio synth produces non-zero samples on note trigger */
    int16_t pcm[MP_AUDIO_FRAME_SAMPLES];
    mp_audio_note(&sh->audio, MP_WAVE_PLUCK, 440.0f, 0.0f, 300, 0.5f);
    assert(mp_audio_render_frame(&sh->audio, pcm, 0.8f));

    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] shell_navigation_and_render (480x480 clean under ASan+UBSan)\n");
}

static void test_lunar_calendar_1901_2099(void)
{
    mp_lunar_t lu;
    /* 2026-02-17 = Lunar 2026-01-01 (Spring Festival, Bing-Wu Horse Year) */
    assert(mp_lunar_from_gregorian(2026, 2, 17, &lu));
    assert(lu.lunar_year == 2026 && lu.lunar_month == 1 && lu.lunar_day == 1 && !lu.is_leap);
    assert(lu.fest_zh != NULL && strcmp(lu.fest_zh, "春节") == 0);

    /* 2026-09-25 = Lunar 2026-08-15 (Mid-Autumn Festival) */
    assert(mp_lunar_from_gregorian(2026, 9, 25, &lu));
    assert(lu.lunar_month == 8 && lu.lunar_day == 15);
    assert(lu.fest_zh != NULL && strcmp(lu.fest_zh, "中秋") == 0);

    /* 2025-07-25 = Lunar 2025 leap 6th month day 1; post-leap months must NOT stall! */
    assert(mp_lunar_from_gregorian(2025, 7, 25, &lu));
    assert(lu.lunar_year == 2025 && lu.lunar_month == 6 && lu.lunar_day == 1 && lu.is_leap);
    assert(mp_lunar_from_gregorian(2025, 8, 23, &lu));
    assert(lu.lunar_year == 2025 && lu.lunar_month == 7 && lu.lunar_day == 1 && !lu.is_leap);
    assert(mp_lunar_from_gregorian(2025, 10, 6, &lu));
    assert(lu.lunar_year == 2025 && lu.lunar_month == 8 && lu.lunar_day == 15 && !lu.is_leap);
    assert(lu.fest_zh != NULL && strcmp(lu.fest_zh, "中秋") == 0);

    /* 1901 & 2099 boundary checks + 24 solar terms existence */
    assert(mp_lunar_from_gregorian(1901, 2, 19, &lu) && lu.lunar_month == 1 && lu.lunar_day == 1);
    assert(mp_lunar_from_gregorian(2099, 12, 31, &lu) && lu.lunar_year == 2099);

    int term_count = 0;
    for (int m = 1; m <= 12; m++) {
        int dim = mp_days_in_month(2026, m);
        for (int d = 1; d <= dim; d++) {
            assert(mp_lunar_from_gregorian(2026, m, d, &lu));
            if (lu.solar_term >= 0) term_count++;
        }
    }
    assert(term_count == 24);
    assert(mp_days_between(2026, 1, 1, 2026, 12, 31) == 364);
    printf("[PASS] lunar_calendar_1901_2099 (2026 Spring/MidAutumn, 2025 leap-6, 24/24 solar terms)\n");
}

/* Compare the preserved canvas against a fresh render with unrelated pixels. */
static void test_preserved_frames(void)
{
    mp_store_t store;
    mp_store_defaults(&store);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    size_t bytes = MP_LCD_W * MP_LCD_H * sizeof(uint16_t);
    uint16_t *pixels = calloc(1, bytes), *ref = malloc(bytes + sizeof(*ref));
    assert(sh && pixels && ref && mp_shell_init(sh, &store, NULL));
    mp_canvas_t fb, full;
    mp_canvas_init(&fb, pixels, MP_LCD_W, MP_LCD_H);
    mp_canvas_init(&full, ref, MP_LCD_W, MP_LCD_H);
    mp_shell_open_settings(sh, MP_SET_PAGE_ROOT);
    for (int i = 0; i < 160; ++i) {
        int offset = i * 17 % 1664;
        sh->settings_ui.scroll_y = offset <= 832 ? offset : 1664 - offset;
        sh->settings_ui.pressed_idx = i % 21 == 3 ? (i / 21) : -1;
        sh->sensors.wifi_state = i % 2;
        store.brightness_pct = i % 101;
        store.muted = i % 2;
        store.lang_en = sh->ctx.lang_en = (i / 57) % 2;
        mp_canvas_clear_dirty(&fb);
        mp_shell_render(sh, &fb);
        memset(ref, 0xa5, bytes);
        mp_settings_render(&sh->ctx, &sh->settings_ui, &full);
        assert(!memcmp(pixels, ref, bytes));
        assert(fb.dirty_valid && !fb.no_change);
        if (i == 1) assert(fb.dirty.y0 > 0 && fb.dirty.y1 < MP_LCD_H);
    }
    /* Change a visible row while keeping the same framebuffer and language. */
    sh->settings_ui.page = MP_SET_PAGE_NOTIFICATIONS;
    for (int list = 0; list < 2; ++list) {
        if (list) {
            mp_shell_close_settings(sh);
            sh->view = MP_SHELL_DESKTOP;
            store.desktop_list_mode = 1;
        }
        for (int i = 0; i < 48; ++i) {
            int y = i < 24 ? i * 29 : (47 - i) * 29;
            sh->desktop_list_scroll = sh->settings_ui.scroll_y = y;
            if (i == 2) {
                store.notify_mode[2] = (store.notify_mode[2] + 1) % 3;
                uint8_t first = store.desktop[0];
                store.desktop[0] = store.desktop[1];
                store.desktop[1] = first;
            }
            if (i == 17) store.lang_en = sh->ctx.lang_en = !store.lang_en;
            mp_canvas_clear_dirty(&fb);
            mp_shell_render(sh, &fb);
            memset(ref, 0x5a, bytes);
            if (list) mp_desktop_render(sh, &full, 0);
            else mp_settings_render(&sh->ctx, &sh->settings_ui, &full);
            assert(!memcmp(pixels, ref, bytes));
            if (list && i == 24) {
                /* Same desktop offset for two frames at the reversal. */
                assert(fb.no_change && !fb.dirty_valid);
            } else {
                assert(fb.dirty_valid && (i == 0 || i == 17 || fb.dirty.y0 > 0));
            }
        }
    }
    for (int tab = 0; tab < 4; ++tab) {
        mp_shell_open_app(sh, MP_APP_CLOCK, tab);
        for (int i = 0; i < 24; ++i) {
            sh->sensors.second = (58 + i / 2) % 60;
            sh->sensors.minute = (58 + i / 2) / 60;
            sh->bg.sw_running = sh->bg.timer_running = i < 18;
            sh->bg.sw_elapsed_ms = 59920u + i * 33u;
            sh->bg.sw_lap_count = i == 11;
            sh->bg.timer_total_ms = 300000u;
            sh->bg.timer_rem_ms = 60040u - i * 33u;
            sh->bg.timer_paused = !sh->bg.timer_running;
            if (i == 9) {
                store.alarms[1].hour = (store.alarms[1].hour + 1) % 24;
                store.world_cities[1] = (store.world_cities[1] + 1) % 12;
            }
            if (i == 15) store.lang_en = sh->ctx.lang_en = !store.lang_en;
            mp_canvas_clear_dirty(&fb);
            mp_shell_render(sh, &fb);
            if (i == 1 && (tab == 0 || tab == 3)) assert(fb.no_change && !fb.dirty_valid);
            if (i == 2 && tab != 3) assert(fb.dirty_valid && fb.dirty.y0 > 0 && fb.dirty.y1 < MP_LCD_H);
            if (i == 5 && tab == 2) {
                assert(fb.dirty.x1 - fb.dirty.x0 <= 44 && fb.dirty.y1 - fb.dirty.y0 <= 44);
            }
            if (i == 9 || i == 15) assert(fb.dirty_valid);
            memset(ref, 0x5a, bytes);
            sh->active_desc->on_render(&sh->ctx, sh->app_arena, &full);
            assert(!memcmp(pixels, ref, bytes));
        }
    }
    /* Warm the lens at 23:59, then compare midnight with a cold renderer.
     * The halfword offset also exercises the unaligned dome blit. */
    mp_canvas_init(&full, ref + 1, MP_LCD_W, MP_LCD_H);
    for (int cold = 0; cold < 2; ++cold) {
        mp_shell_open_app(sh, MP_APP_KINETIC, 0);
        const mp_app_desc_t *rain = sh->active_desc;
        mp_input_evt_t click = {.type = MP_INP_BOOT_CLICK};
        rain->on_input(&sh->ctx, sh->app_arena, &click);
        for (int i = 0; i < 16; ++i) rain->on_tick(&sh->ctx, sh->app_arena, 50);
        if (!cold) {
            sh->sensors.hour = 23;
            sh->sensors.minute = 59;
            mp_shell_render(sh, &fb);
        }
        sh->sensors.hour = sh->sensors.minute = 0;
        mp_shell_render(sh, cold ? &full : &fb);
    }
    assert(!memcmp(pixels, full.pixels, bytes));
    mp_shell_deinit(sh);
    free(ref);
    free(pixels);
    free(sh);
    puts("[PASS] preserved list, rain and clock frames match full redraws");
}

static void test_app_gesture_sweep(void)
{
    mp_store_t store;
    mp_store_defaults(&store);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    uint16_t *pixels = calloc(480u * 480u, sizeof(*pixels));
    mp_canvas_t fb;
    assert(sh && pixels && mp_shell_init(sh, &store, NULL));
    mp_canvas_init(&fb, pixels, 480, 480);
    mp_hw_init(sh);
    uint32_t t = 5000;
    for (int i = 0; i < MP_APP_LIMIT; ++i) {
        if (!mp_app_get(i)) continue;
        mp_shell_open_app(sh, (mp_app_id_t)i, 0);
        assert(i == MP_APP_SETTINGS ? sh->settings_open : (int)sh->active_app == i);
        for (int axis = 0; axis < 2; ++axis) {
            for (int step = 0; step <= 8; ++step) {
                int v = 360 - 30 * step;
                mp_shell_pointer(sh, true, axis ? 211 : v, axis ? v : 223, t += 25);
                mp_shell_tick(sh, t, 25);
            }
            mp_shell_pointer(sh, false, axis ? 211 : 120, axis ? 120 : 223, t += 25);
            mp_shell_tick(sh, t, 25);
            mp_shell_render(sh, &fb);
            assert(!sh->touch.down && !sh->cc_open && !sh->switcher_open);
        }
        mp_shell_go_home(sh);
    }
    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(pixels);
    free(sh);
    puts("[PASS] horizontal and vertical gestures across the app registry");
}

static void test_m2_apps_smoke(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);
    mp_shell_set_camera_hooks(sh, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);

    const mp_app_id_t m2_apps[] = {
        MP_APP_CAMERA, MP_APP_VAULT, MP_APP_CLOCK, MP_APP_CALENDAR, MP_APP_ECHO,
        MP_APP_FOCUS, MP_APP_WELLNESS, MP_APP_BREATHE, MP_APP_NOISE, MP_APP_STREAK, MP_APP_LIGHT
    };
    for (size_t i = 0; i < sizeof(m2_apps) / sizeof(m2_apps[0]); i++) {
        mp_shell_open_app(sh, m2_apps[i], 0);
        mp_shell_tick(sh, 1000u + (uint32_t)i * 50u, 33u);
        mp_shell_on_boot_click(sh, 1020u + (uint32_t)i * 50u);
        mp_shell_render(sh, &fb);
    }
    /* Camera can close before the queued photo reaches Vault. */
    for (int i = 0; i < 2000 && mp_photo_save_pending(); ++i) {
        usleep(1000);
        mp_photo_save_tick(&sh->ctx);
    }
    assert(!mp_photo_save_pending());
    assert(mp_hw_photo_count() >= 1);

    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] m2_apps_smoke (all 11 Page 1-2 apps open, tick, BOOT action & render clean)\n");
}

static void test_m3_apps_smoke(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);

    const mp_app_id_t m3_apps[] = {
        MP_APP_LEVEL, MP_APP_METERS, MP_APP_REMOTE, MP_APP_WORKOUT, MP_APP_LUCKY, MP_APP_SCORE
    };
    for (size_t i = 0; i < sizeof(m3_apps) / sizeof(m3_apps[0]); i++) {
        mp_shell_open_app(sh, m3_apps[i], 0);
        mp_shell_tick(sh, 2000u + (uint32_t)i * 50u, 33u);
        mp_shell_on_boot_click(sh, 2020u + (uint32_t)i * 50u);
        mp_shell_render(sh, &fb);
        mp_shell_open_app(sh, m3_apps[i], 1);
        mp_shell_tick(sh, 2040u + (uint32_t)i * 50u, 33u);
        mp_shell_render(sh, &fb);
    }
    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] m3_apps_smoke (all 6 Page 3 sensor/IR/tool apps open, tick & render clean)\n");
}

static void test_m4_octave_theory_and_apps(void)
{
    /* Verify all 12 roots x 15 chords generate valid fingerings for Guitar & Ukulele */
    for (int uku = 0; uku < 2; uku++) {
        for (int r = 0; r < 12; r++) {
            for (int c = 0; c < MP_CHORD_COUNT; c++) {
                mp_voicing_t v;
                mp_chord_voicing(r, c, uku != 0, &v);
                assert(v.string_count == (uku ? 4u : 6u));
                int sounding = 0;
                for (int s = 0; s < (int)v.string_count; s++) {
                    if (v.frets[s] >= 0) {
                        sounding++;
                        if (v.frets[s] > 0) {
                            assert(v.frets[s] >= (int)v.base_fret && v.frets[s] <= (int)v.base_fret + 3);
                        }
                    }
                }
                assert(sounding >= 3);
            }
        }
    }
    assert(strcmp(mp_note_name(0, false), "C") == 0);
    assert(strcmp(mp_note_name(1, true), "Db") == 0);

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);

    const mp_app_id_t m4_apps[] = {
        MP_APP_TUNER, MP_APP_BEAT, MP_APP_CHORDS, MP_APP_FRET, MP_APP_SCOPE, MP_APP_EAR
    };
    for (size_t i = 0; i < sizeof(m4_apps) / sizeof(m4_apps[0]); i++) {
        mp_shell_open_app(sh, m4_apps[i], 0);
        mp_shell_tick(sh, 3000u + (uint32_t)i * 50u, 33u);
        mp_shell_on_boot_click(sh, 3020u + (uint32_t)i * 50u);
        mp_shell_render(sh, &fb);
        mp_shell_open_app(sh, m4_apps[i], 1);
        mp_shell_tick(sh, 3040u + (uint32_t)i * 50u, 33u);
        mp_shell_render(sh, &fb);
    }
    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] m4_octave_theory_and_apps (360 voicings + 6 OCTAVE apps x 2 tabs clean)\n");
}

/* External game logic verifiers from app_puzzles.c & app_pinball_maze.c */
extern bool mp_pointwork_level_is_solvable(int level_idx);
typedef struct { uint8_t guess[4]; uint8_t exact; uint8_t partial; } test_cipher_row_t;
extern void mp_cipher_score(const uint8_t secret[4], const uint8_t guess[4], uint8_t *out_exact, uint8_t *out_partial);
extern int mp_cipher_count_remaining(const test_cipher_row_t *rows, int row_count);

static void test_m5_games_and_all_36_apps(void)
{
    /* 1. Prove ALL 12 Pointwork rail-switch puzzles are solvable */
    for (int lv = 0; lv < 12; lv++) {
        assert(mp_pointwork_level_is_solvable(lv));
    }

    /* 2. Verify Cipher exact remaining-possibilities solver */
    assert(mp_cipher_count_remaining(NULL, 0) == 1296);
    uint8_t secret[4] = {1, 2, 3, 4};
    test_cipher_row_t row = {{1, 2, 3, 4}, 0, 0};
    mp_cipher_score(secret, row.guess, &row.exact, &row.partial);
    assert(row.exact == 4 && row.partial == 0);
    assert(mp_cipher_count_remaining(&row, 1) == 1);

    /* 3. Run ALL 36 real apps (zero stubs!) through enter, 10x physics/game ticks, BOOT, tap & render */
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);
    mp_shell_set_camera_hooks(sh, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);

    for (int i = 0; i < MP_APP_LIMIT; i++) {
        if (i >= MP_APP_COUNT && !mp_app_get(i)) continue;
        mp_shell_open_app(sh, (mp_app_id_t)i, 0);
        for (int f = 0; f < 6; f++) {
            mp_shell_tick(sh, 5000u + (uint32_t)(i * 200 + f * 33), 33u);
        }
        mp_shell_on_boot_click(sh, 5000u + (uint32_t)(i * 200 + 210));
        mp_shell_render(sh, &fb);
    }

    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] m5_games_and_all_36_apps (12/12 Pointwork solvable, Cipher exact=1296->1, 36/36 real apps clean)\n");
}

static void test_post_review_regressions(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    mp_hw_init(sh);
    mp_shell_set_camera_hooks(sh, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);

    /* 1. A full album retains exactly the newest photos after three evictions. */
    mp_hw_storage_wipe_pocket(&sh->audio);
    uint16_t *dummy_img = (uint16_t *)calloc(160u * 120u, sizeof(uint16_t));
    uint16_t *read_img = (uint16_t *)calloc(160u * 120u, sizeof(uint16_t));
    assert(dummy_img && read_img);
    for (int i = 0; i < MP_STORAGE_MAX_PHOTOS + 3; i++) {
        dummy_img[0] = (uint16_t)(0x1000u + (uint16_t)i);
        char nm[32] = {0};
        assert(mp_hw_camera_save(&sh->ctx, dummy_img, 160, 120, false, nm, sizeof(nm)));
    }
    assert(mp_hw_photo_count() == MP_STORAGE_MAX_PHOTOS);
    assert(mp_hw_photo_read_rgb565(0, read_img, 160, 120));
    assert(read_img[0] == 0x1003u);
    assert(mp_hw_photo_read_rgb565(MP_STORAGE_MAX_PHOTOS - 1, read_img, 160, 120));
    assert(read_img[0] == 0x1000u + MP_STORAGE_MAX_PHOTOS + 2u);
    free(dummy_img);
    free(read_img);

    /* 2. Echo auto-stop after 10s must return 100 (10.0s, not 0) + Bowl UBSan clean */
    assert(mp_audio_echo_rec_start(&sh->audio, 0));
    int16_t chunk[320];
    for (int i = 0; i < 320; i++) chunk[i] = (int16_t)(i * 30);
    for (int k = 0; k < 510; k++) mp_audio_echo_feed_mic(&sh->audio, chunk, 320);
    uint32_t dur_ds = mp_audio_echo_rec_stop(&sh->audio);
    assert(dur_ds == 100u);
    mp_audio_note(&sh->audio, MP_WAVE_BOWL, 220.0f, 0.0f, 1200, 0.7f);
    for (int f = 0; f < 40; f++) {
        (void)mp_audio_render_frame(&sh->audio, chunk, 0.8f);
    }

    /* 3. MCP beat_stop, focus pause, JSON escaping on quotes */
    mp_mcp_cmd_t cmd;
    mp_mcp_reply_t rep;
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_FOCUS_CONTROL;
    snprintf(cmd.action, sizeof(cmd.action), "start_pomodoro");
    cmd.arg_int = 25;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && sh->bg.pomo_running);
    snprintf(cmd.action, sizeof(cmd.action), "pause");
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && !sh->bg.pomo_running && sh->bg.pomo_rem_ms > 0);

    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_MUSIC_CONTROL;
    snprintf(cmd.action, sizeof(cmd.action), "beat_start");
    cmd.arg_int = 120;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && sh->active_app == MP_APP_BEAT);
    snprintf(cmd.action, sizeof(cmd.action), "beat_stop");
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok);

    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_OPEN_APP;
    snprintf(cmd.arg_str, sizeof(cmd.arg_str), "bad\"app\\name");
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(!rep.ok && strstr(rep.json, "\\\"app\\\\name") != NULL);

    /* 4. Alert banner tap dismisses alert cleanly */
    bool pause_req = false;
    mp_bg_push_alert(&sh->bg, &st, &sh->sensors, MP_ALERT_TIMER, 0, "Timer", "Done", 0, &pause_req);
    assert(sh->bg.has_active_alert);
    mp_shell_pointer(sh, true, 390, 412, 9000);
    mp_shell_pointer(sh, false, 390, 412, 9040);
    assert(!sh->bg.has_active_alert);

    /* The alarm label says tap to stop, including the left-hand title. */
    mp_bg_push_alert(&sh->bg, &st, &sh->sensors, MP_ALERT_ALARM, 1, "Alarm", "Tap", 0, &pause_req);
    mp_shell_pointer(sh, true, 110, 405, 9050);
    mp_shell_pointer(sh, false, 110, 405, 9090);
    assert(!sh->bg.has_active_alert && !sh->bg.alarm_snooze_ms[1]);

    /* 5. Midnight rollover resets daily counters and shifts habit bitmask */
    st.water_cups_today = 5;
    st.habit_bits[0] = 0x01u;
    st.last_ymd = 20260410u;
    sh->sensors.time_synced = true;
    sh->sensors.year = 2026; sh->sensors.month = 4; sh->sensors.day = 11;
    sh->sensors.hour = 0; sh->sensors.minute = 1;
    mp_bg_tick(&sh->bg, &st, &sh->sensors, 1000u, 0u, &pause_req);
    assert(st.water_cups_today == 0 && st.habit_bits[0] == 0x02u && st.last_ymd == 20260411u);

    /* 6. B-Fans Trend tab renders cleanly; BOOT hold stays owned by Toy Box spring plunger */
    mp_shell_open_app(sh, MP_APP_MORSE, 1);
    for (int f = 0; f < 30; f++) {
        mp_shell_tick(sh, 10800u + (uint32_t)f * 33u, 33u);
    }
    mp_shell_render(sh, &fb);
    mp_shell_open_app(sh, MP_APP_REFLEX, 0);
    mp_shell_on_boot_hold(sh, 11900u);
    assert(!sh->settings_open);
    for (int f = 0; f < 60; f++) {
        mp_shell_tick(sh, 12000u + (uint32_t)f * 33u, 33u);
    }
    mp_shell_render(sh, &fb);
    mp_shell_go_home(sh);

    /* 7. Redesigned Watch + Vibe Mode Dual-Key & System Settings Overlay Contract */
    /* BOOT click on Home opens Desktop (NOT pull-down Control Center!) */
    mp_shell_on_boot_click(sh, 15000u);
    assert(sh->view == MP_SHELL_DESKTOP && !sh->cc_open);
    int p0 = sh->desktop_page;
    /* BOOT click on Desktop advances page */
    mp_shell_on_boot_click(sh, 15200u);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == (p0 + 1) % MP_DESKTOP_PAGES);
    /* Top-edge pull down opens Control Center */
    mp_shell_pointer(sh, true, 240, 14, 15400u);
    mp_shell_pointer(sh, true, 240, 200, 15450u);
    mp_shell_pointer(sh, false, 240, 220, 15490u);
    assert(sh->cc_open);
    mp_shell_on_ai_click(sh, 15600u);
    assert(!sh->cc_open);

    /* BOOT hold inside a normal app (Clock) opens non-destructive Vibe Mode System Settings */
    mp_shell_open_app(sh, MP_APP_CLOCK, 0);
    mp_shell_on_boot_hold(sh, 16000u);
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_ROOT);
    assert(sh->view == MP_SHELL_APP && sh->active_app == MP_APP_CLOCK);
    mp_shell_render(sh, &fb);
    /* Tap Display & Haptics in the Vibe settings order */
    mp_shell_pointer(sh, true, 240, 220, 16100u);
    mp_shell_pointer(sh, false, 240, 220, 16140u);
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_DISPLAY);
    mp_shell_render(sh, &fb);
    /* Tap 100% brightness tile (i=4: x=376..456, y=96+34..106 -> 130..202) */
    mp_shell_pointer(sh, true, 415, 165, 16200u);
    mp_shell_pointer(sh, false, 415, 165, 16240u);
    assert(st.brightness_pct == 100u);
    /* Vibe supports two minutes without renumbering legacy 10 and 30. */
    mp_shell_pointer(sh, true, 154, 276, 16245u);
    mp_shell_pointer(sh, false, 154, 276, 16250u);
    mp_store_sanitize(&st);
    assert(st.idle_sleep_opt == MP_SLEEP_2_MIN);
    mp_shell_pointer(sh, true, 328, 276, 16260u);
    mp_shell_pointer(sh, false, 328, 276, 16280u);
    assert(st.idle_sleep_opt == 3u);
    sh->settings_ui.scroll_y = 500;
    mp_shell_pointer(sh, true, 388, 342, 16285u);
    mp_shell_pointer(sh, false, 388, 342, 16290u);
    assert(st.idle_sleep_opt == 5u);
    mp_shell_on_ai_click(sh, 16300u);
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_ROOT);
    sh->settings_ui.scroll_y = 768;
    mp_shell_pointer(sh, true, 240, 215, 16320u);
    mp_shell_pointer(sh, false, 240, 215, 16340u);
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_XIAOZHI);
    mp_shell_render(sh, &fb);
    /* A simulator with no reset callback must not claim success or touch data. */
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    mp_shell_pointer(sh, true, 240, 318, 16360u);
    mp_shell_pointer(sh, false, 240, 318, 16380u); /* pick Erase all data */
    assert(!sh->settings_ui.reset_prompt && sh->settings_ui.reset_mode == MP_RESET_ALL);
    mp_shell_pointer(sh, true, 240, 400, 16400u);
    for (int f = 0; f < 32; f++) mp_shell_tick(sh, 16400u + (uint32_t)(f + 1) * 100u, 100u);
    mp_shell_pointer(sh, false, 240, 400, 19700u);
    assert(st.brightness_pct == 100u && st.idle_sleep_opt == 5u);
    assert(!sh->settings_ui.reset_armed && mp_vibe_get_reset_mode() == MP_RESET_SYSTEM_ONLY);
    /* AI click pops Reset -> Root; second AI click closes overlay back to Clock untouched */
    mp_shell_on_ai_click(sh, 19800u);
    assert(sh->settings_open && sh->settings_ui.page == MP_SET_PAGE_ROOT);
    mp_shell_on_ai_click(sh, 19900u);
    assert(!sh->settings_open && sh->view == MP_SHELL_APP && sh->active_app == MP_APP_CLOCK);

    /* 8. ZERO Home/Desktop duplication + Curated 6-page layout (Home: Xiaozhi/Camera/Settings + 6,6,6,6,4,5 = 36) */
    assert(st.home_quick[0] == MP_APP_XIAOZHI);
    assert(st.home_quick[1] == MP_APP_CAMERA);
    assert(st.home_quick[2] == MP_APP_SETTINGS);
    bool seen[MP_APP_LIMIT];
    memset(seen, 0, sizeof(seen));
    for (int i = 0; i < 3; i++) {
        assert(st.home_quick[i] < MP_APP_LIMIT);
        assert(!seen[st.home_quick[i]]);
        seen[st.home_quick[i]] = true;
    }
    static const int k_expected_per_page[MP_DESKTOP_PAGES] = {6, 6, 6, 6, 4, 5};
    int desktop_total = 0;
    for (int p = 0; p < mp_layout_pages(&st); p++) {
        int slots = 0;
        for (int index = 0; index < 6; ++index)
            slots += mp_layout_at(&st, p * 6 + index) != MP_APP_NONE;
        if (mp_layout_count(&st, false) == MP_APP_COUNT) assert(slots == k_expected_per_page[p]);
        for (int s = 0; s < slots; s++) {
            mp_shell_open_desktop(sh, p);
            int cx = 0, cy = 0;
            mp_desktop_slot_pos(slots, s, &cx, &cy);
            mp_shell_pointer(sh, true, (int16_t)cx, (int16_t)cy, 20000u + (uint32_t)(desktop_total * 40));
            mp_shell_pointer(sh, false, (int16_t)cx, (int16_t)cy, 20010u + (uint32_t)(desktop_total * 40));
            assert(sh->view == MP_SHELL_APP && sh->active_app < MP_APP_LIMIT);
            assert(mp_desktop_page_of_app(&st, sh->active_app) == p);
            assert(!seen[sh->active_app]);
            seen[sh->active_app] = true;
            /* A short upward swipe exits to the exact page of every grid entry. */
            uint32_t start = 20016u + (uint32_t)(desktop_total * 40);
            mp_shell_pointer(sh, true, 240, 470, start);
            mp_shell_pointer(sh, false, 240, 320, start + 20);
            assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == p);
            desktop_total++;
        }
    }
    assert(desktop_total == (int)mp_layout_count(&st, false) - 3);
    for (int i = 0; i < MP_APP_LIMIT; i++) assert(seen[i] == !!mp_app_get(i));

    /* Symmetrical Desktop Grid -> List toggle & Home Dock long-press customization */
    mp_shell_open_desktop(sh, 0);
    mp_shell_pointer(sh, true, 420, 64, 23000u);
    mp_shell_pointer(sh, false, 420, 64, 23020u);
    assert(st.desktop_list_mode == 1u);
    st.desktop_list_mode = 0u;
    mp_shell_go_home(sh);
    uint8_t prev_q2 = st.home_quick[2];
    mp_home_long_press(sh, 392, 350);
    assert(sh->editing && st.home_quick[2] == prev_q2);
    mp_shell_pointer(sh, true, 392, 370, 23100);
    mp_shell_pointer(sh, true, 88, 126, 23200);
    mp_shell_pointer(sh, false, 88, 126, 23250);
    assert(st.home_quick[2] != prev_q2 && st.desktop[0] == prev_q2);
    mp_shell_pointer(sh, true, 391, 46, 23300);
    mp_shell_pointer(sh, false, 391, 46, 23320);
    assert(!sh->editing);

    /* 9. Baseline JPEG encoder + Camera uniform-frame guard + mirror save + Vision MCP */
    uint16_t *test_img = (uint16_t *)calloc(240u * 180u, sizeof(uint16_t));
    uint8_t *jpeg_out = (uint8_t *)malloc(32768u);
    assert(test_img && jpeg_out);
    /* Uniform black image MUST be flagged as uniform */
    assert(mp_hw_camera_is_uniform(test_img, 240, 180));
    /* Left half red, right half blue gradient -> non-uniform */
    for (int y = 0; y < 180; ++y) {
        for (int x = 0; x < 240; ++x) {
            uint8_t r = (x < 120) ? 240u : 20u;
            uint8_t g = (uint8_t)((y * 255) / 180);
            uint8_t b = (x < 120) ? 20u : 240u;
            test_img[y * 240 + x] = mp_rgb565_rgb(r, g, b);
        }
    }
    assert(!mp_hw_camera_is_uniform(test_img, 240, 180));
    size_t jlen = mp_jpeg_encode_rgb565(test_img, 240, 180, false, 72, jpeg_out, 32768u);
    assert(jlen > 1024u && jlen < 24000u);
    assert(jpeg_out[0] == 0xFFu && jpeg_out[1] == 0xD8u);
    assert(jpeg_out[jlen - 2u] == 0xFFu && jpeg_out[jlen - 1u] == 0xD9u);
    /* Overflow guard must return 0 cleanly */
    assert(mp_jpeg_encode_rgb565(test_img, 240, 180, true, 72, jpeg_out, 512u) == 0u);
    /* Mirror-aware photo save flips left/right pixels */
    char mname[32] = {0};
    assert(mp_hw_camera_save_ex(&sh->ctx, test_img, 240, 180, true, false, mname, sizeof(mname)));
    uint16_t *mir_read = (uint16_t *)calloc(240u * 180u, sizeof(uint16_t));
    assert(mir_read && mp_hw_photo_read_rgb565(mp_hw_photo_count() - 1, mir_read, 240, 180));
    /* Original (x=10) was red; mirrored (x=10) must now be blue! */
    uint32_t left_rgb = mp_rgb888_from_565(mir_read[90 * 240 + 10]);
    assert((left_rgb & 0xFFu) > ((left_rgb >> 16u) & 0xFFu));
    free(mir_read);
    free(jpeg_out);
    free(test_img);

    /* Camera Vision MCP + Camera Tab 3 1-tap Ask AI auto-freeze & back-unfreeze */
    assert(mp_mcp_catalog_bytes() <= MP_MCP_CATALOG_BUDGET);
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = MP_MCP_TOOL_CAMERA_CONTROL;
    snprintf(cmd.action, sizeof(cmd.action), "vision");
    snprintf(cmd.arg_str2, sizeof(cmd.arg_str2), "这是什么？");
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &rep);
    assert(rep.ok && strstr(rep.json, "\"vision\"") != NULL);

    mp_shell_go_home(sh);
    mp_shell_open_app(sh, MP_APP_CAMERA, 3);
    mp_shell_tick(sh, 24000u, 33u);
    /* A successful simulated reply presents the captured frame. */
    mp_shell_pointer(sh, true, 390, 398, 24050u);
    mp_shell_pointer(sh, false, 390, 398, 24070u);
    mp_shell_tick(sh, 24120u, 33u);
    mp_shell_render(sh, &fb);
    /* Top-left '<' touch tap (36, 28) MUST unfreeze Vision first without leaving Camera */
    mp_shell_pointer(sh, true, 36, 28, 24180u);
    mp_shell_pointer(sh, false, 36, 28, 24200u);
    assert(sh->view == MP_SHELL_APP && sh->active_app == MP_APP_CAMERA);
    /* Second '<' touch tap exits Camera cleanly to Home */
    mp_shell_pointer(sh, true, 36, 28, 24250u);
    mp_shell_pointer(sh, false, 36, 28, 24270u);
    assert(sh->view == MP_SHELL_HOME);

    /* 10. Zero-copy GSPB/GFB1 CJK fallback font parser + scaled A8 blitter (ASan/UBSan) */
    {
        /* Reject malformed/truncated inputs cleanly (detach any auto-loaded OTF/GFB first) */
        assert(mp_font_attach_ttf(NULL, 0));
        assert(mp_font_attach_gfb_bundle(NULL, 0));
        uint8_t bad[32] = {0};
        assert(!mp_font_attach_gfb_bundle(bad, sizeof(bad)));
        assert(!mp_font_attach_gfb_bundle("GSPB", 4u));

        /* Build a minimal valid GSPB wrapping a 24px GFB1 pack with U+5F20 ('张') */
        static uint8_t pack[1024];
        memset(pack, 0, sizeof(pack));
        /* GSPB header (0x20) + 1 member (24 B) -> member payload aligned at 0x40 */
        memcpy(pack + 0, "GSPB", 4);
        pack[4] = 1; pack[6] = 1;
        uint32_t gfb_off = 0x40u;
        uint32_t gfb_len = 0x380u;
        uint32_t gspb_sz = gfb_off + gfb_len;
        pack[8] = (uint8_t)(gspb_sz & 0xFFu); pack[9] = (uint8_t)((gspb_sz >> 8) & 0xFFu);
        pack[16] = 1u; /* 1 member */
        /* Member 0 at 0x20: kind=3 (GFB), offset=0x40, length=0x380 */
        pack[0x20] = 3u;
        pack[0x24] = (uint8_t)(gfb_off & 0xFFu);
        pack[0x28] = (uint8_t)(gfb_len & 0xFFu); pack[0x29] = (uint8_t)((gfb_len >> 8) & 0xFFu);

        uint8_t *g = pack + gfb_off;
        memcpy(g + 0, "GFB1", 4);
        g[4] = 1; g[6] = 2;
        g[8] = (uint8_t)(gfb_len & 0xFFu); g[9] = (uint8_t)((gfb_len >> 8) & 0xFFu);
        g[16] = 4u; /* 4 sections */
        /* Section offsets inside GFB1: metrics=0x60 (24B), glyphs=0x80 (32B, 2 glyphs),
         * cmap=0xA0 (190+6=196B), atlas=0x180 (64 + 16*17 = 336B) */
        const uint16_t sk[4] = {0x0201u, 0x0202u, 0x0203u, 0x0204u};
        const uint32_t so[4] = {0x60u, 0x80u, 0xA0u, 0x180u};
        const uint32_t sl[4] = {24u, 32u, 196u, 336u};
        const uint32_t si[4] = {0u, 2u, 0u, 1u};
        for (int s = 0; s < 4; ++s) {
            uint8_t *se = g + 0x20u + s * 16;
            se[0] = (uint8_t)(sk[s] & 0xFFu); se[1] = (uint8_t)(sk[s] >> 8);
            se[4] = (uint8_t)(so[s] & 0xFFu); se[5] = (uint8_t)(so[s] >> 8);
            se[8] = (uint8_t)(sl[s] & 0xFFu); se[9] = (uint8_t)(sl[s] >> 8);
            se[12] = (uint8_t)(si[s] & 0xFFu);
        }
        /* Metrics at 0x60: px=24, ascent=23, descent=-7, lh=30, base=23, glyphs=2, repl=1 */
        uint8_t *mt = g + 0x60u;
        mt[0] = 24; mt[2] = 23; mt[4] = 0xF9u; mt[5] = 0xFFu; mt[6] = 30; mt[8] = 23;
        mt[14] = 2; mt[16] = 1;
        /* Glyph 0 at 0x80: page=0, ax=1, ay=1, w=12, h=12, bx=1, top=20, adv=24 */
        uint8_t *gr = g + 0x80u;
        gr[2] = 1; gr[4] = 1; gr[6] = 12; gr[7] = 12; gr[8] = 1; gr[9] = 20; gr[10] = 24;
        /* Extended cmap at 0xA0 + 190: codepoint=0x00005F20 ('张'), glyph=0 */
        uint8_t *ce = g + 0xA0u + 190u;
        ce[0] = 0x20u; ce[1] = 0x5Fu; ce[2] = 0x00u; ce[3] = 0x00u; ce[4] = 0u; ce[5] = 0u;
        /* Atlas page 0 at 0x180: data_off=64, w=16, h=16, filled with alpha 0xE0 */
        uint8_t *ap = g + 0x180u;
        ap[0] = 64; ap[4] = 16; ap[6] = 16;
        memset(ap + 64, 0xE0, 16u * 16u);

        memset(ap, 0xff, 4);
        assert(!mp_font_attach_gfb_bundle(pack, gspb_sz));
        memset(ap, 0, 4);
        ap[0] = 64;
        assert(mp_font_attach_gfb_bundle(pack, gspb_sz));
        assert(mp_font_measure(MP_FONT_SM, "\xE5\xBC\xA0") == 18);
        assert(mp_font_measure(MP_FONT_BODY, "\xE5\xBC\xA0") == 24);
        assert(mp_font_measure(MP_FONT_LG, "\xE5\xBC\xA0") == 30);
        mp_canvas_clear(&fb, 0x0000u);
        mp_font_draw_wrapped(&fb, MP_FONT_SM, 20, 20, 200, 2, "\xE5\xBC\xA0", MP_C_WHITE, 255u);
        int lit_px = 0;
        for (int y = 16; y < 44; ++y) {
            for (int x = 16; x < 44; ++x) {
                if (fb.pixels[y * MP_LCD_W + x] != 0x0000u) lit_px++;
            }
        }
        assert(lit_px >= 64);
        assert(mp_font_attach_gfb_bundle(NULL, 0));
        assert(mp_font_measure(MP_TYPE_LABEL, "张") == mp_font_measure(MP_TYPE_LABEL, "?"));
        assert(mp_font_attach_gfb_bundle(g, gfb_len));
        assert(mp_font_measure(MP_TYPE_LABEL, "张") == 24);
        assert(mp_font_attach_gfb_bundle(NULL, 0));
#ifdef MP_TEST_SYSTEM_FONT_OTF
        {
            FILE *tf = fopen(MP_TEST_SYSTEM_FONT_OTF, "rb");
            assert(tf != NULL);
            assert(fseek(tf, 0, SEEK_END) == 0);
            long tsz = ftell(tf);
            assert(tsz > 100000);
            rewind(tf);
            uint8_t *tb = (uint8_t *)malloc((size_t)tsz);
            assert(tb && fread(tb, 1u, (size_t)tsz, tf) == (size_t)tsz);
            fclose(tf);
            assert(!mp_font_attach_ttf(bad, sizeof(bad)));
            assert(mp_font_attach_ttf(tb, (size_t)tsz));
            assert(mp_font_measure(MP_FONT_SM, "\xE5\xBC\xA0") > 0);
            assert(mp_font_measure(MP_FONT_BODY, "\xE5\xBC\xA0") != mp_font_measure(MP_FONT_BODY, "?"));
            mp_canvas_clear(&fb, 0x0000u);
            mp_font_draw(&fb, MP_FONT_LG, 20, 20, "\xE9\xA3\x8E\xE9\x9B\xA8\xE9\x9B\xB7\xE7\x94\xB5", MP_C_WHITE, 255u);
            int ft_lit = 0;
            for (int y = 16; y < 56; ++y)
                for (int x = 16; x < 160; ++x)
                    if (fb.pixels[y * MP_LCD_W + x] != 0x0000u) ft_lit++;
            assert(ft_lit >= 100);
            assert(mp_font_attach_ttf(NULL, 0));
            free(tb);
        }
#endif
    }

    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] post_review_regressions (photo ring, echo 10s, bowl UBSan, MCP, alert tap, midnight rollover, morse, Vibe Settings overlay)\n");
}

static void test_nand_persistence_and_transfer(void)
{
    mp_store_t st1;
    mp_store_defaults(&st1);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);

    assert(mp_shell_init(sh, &st1, NULL));
    mp_hw_init(sh);
    mp_hw_storage_wipe_pocket(&sh->audio);
    assert(mp_hw_photo_count() == 0);

    /* 1. Save a non-uniform photo as JPEG + RGB565 thumb to NAND */
    uint16_t *img = (uint16_t *)calloc(240u * 180u, sizeof(uint16_t));
    assert(img);
    for (int y = 0; y < 180; ++y) {
        for (int x = 0; x < 240; ++x) {
            img[y * 240 + x] = mp_rgb565_rgb((uint8_t)(x), (uint8_t)(y), (uint8_t)((x + y) & 0xFF));
        }
    }
    char saved_jpg[32] = {0};
    assert(mp_hw_camera_save_ex(&sh->ctx, img, 240, 180, false, false, saved_jpg, sizeof(saved_jpg)));
    assert(strstr(saved_jpg, ".jpg") != NULL);
    free(img);

    /* 2. Save a 1600-sample (0.1s) distinctive Echo recording on slot 1 (ECHO_02.wav) */
    int16_t src_pcm[1600];
    for (int i = 0; i < 1600; ++i) {
        src_pcm[i] = (int16_t)((i * 37) - 20000);
    }
    assert(mp_audio_echo_load_pcm(&sh->audio, 1, src_pcm, 1600u));
    assert(mp_hw_echo_save(&sh->audio, 1));

    /* 3. Simulate FULL REBOOT (tear down shell + audio + storage, then fresh boot) */
    mp_hw_deinit();
    mp_shell_deinit(sh);
    memset(sh, 0, sizeof(*sh));
    mp_store_t st2;
    mp_store_defaults(&st2);
    assert(mp_shell_init(sh, &st2, NULL));
    mp_hw_init(sh);

    /* Photo must survive reboot with valid JPEG SOI/EOI markers */
    assert(mp_hw_photo_count() == 1);
    mp_photo_meta_t pm;
    assert(mp_hw_photo_meta(0, &pm) && strcmp(pm.name, saved_jpg) == 0);
    uint32_t jpg_bytes = 0u;
    assert(mp_storage_file_stat(false, saved_jpg, &jpg_bytes) && jpg_bytes > 512u);
    uint8_t hdr[2] = {0}, tail[2] = {0};
    assert(mp_storage_file_read_at(false, saved_jpg, 0u, hdr, 2u) == 2u);
    assert(mp_storage_file_read_at(false, saved_jpg, jpg_bytes - 2u, tail, 2u) == 2u);
    assert(hdr[0] == 0xFFu && hdr[1] == 0xD8u && tail[0] == 0xFFu && tail[1] == 0xD9u);
    uint32_t crc_len = 0u;
    assert(mp_storage_file_crc32(false, saved_jpg, &crc_len) != 0u && crc_len == jpg_bytes);

    /* Echo slot 1 must auto-sync on boot and reload bit-exact PCM from ECHO_02.wav */
    assert(st2.echo_slots[1].valid == 1u);
    assert(mp_audio_echo_samples(&sh->audio, 1) == 0u); /* Not yet in RAM before play */
    assert(mp_hw_echo_ensure_loaded(&sh->audio, 1));
    int16_t got_pcm[1600] = {0};
    assert(mp_audio_echo_copy_pcm(&sh->audio, 1, got_pcm, 1600u) == 1600u);
    assert(memcmp(src_pcm, got_pcm, sizeof(src_pcm)) == 0);

    /* 4. Filename security sanitizer + JSON manifest + BLE protocol parser */
    assert(mp_storage_valid_filename("IMG_001.jpg", ".jpg"));
    assert(mp_storage_valid_filename("ECHO_02.wav", ".wav"));
    assert(!mp_storage_valid_filename("../etc/passwd.jpg", ".jpg"));
    assert(!mp_storage_valid_filename("sub/IMG_001.jpg", ".jpg"));
    assert(!mp_storage_valid_filename("IMG_001.png", ".jpg"));
    assert(!mp_storage_valid_filename("", ".jpg"));

    char manifest[1024];
    size_t mlen = mp_transfer_build_list_json(manifest, sizeof(manifest));
    assert(mlen > 20u && strstr(manifest, saved_jpg) != NULL && strstr(manifest, "ECHO_02.wav") != NULL);

    mp_ble_cmd_t bcmd;
    assert(mp_ble_proto_parse_cmd("LIST", 4u, &bcmd) && bcmd.kind == MP_BLE_CMD_LIST);
    assert(mp_ble_proto_parse_cmd("STATUS\r\n", 8u, &bcmd) && bcmd.kind == MP_BLE_CMD_STATUS);
    assert(mp_ble_proto_parse_cmd("STOP", 4u, &bcmd) && bcmd.kind == MP_BLE_CMD_STOP);
    assert(mp_ble_proto_parse_cmd("GET P:IMG_001.jpg", 17u, &bcmd) &&
           bcmd.kind == MP_BLE_CMD_GET_PHOTO && strcmp(bcmd.filename, "IMG_001.jpg") == 0);
    assert(mp_ble_proto_parse_cmd("GET E:ECHO_02.wav", 17u, &bcmd) &&
           bcmd.kind == MP_BLE_CMD_GET_ECHO && strcmp(bcmd.filename, "ECHO_02.wav") == 0);
    assert(mp_ble_proto_parse_cmd("DEL P:IMG_001.jpg", 17u, &bcmd) && bcmd.kind == MP_BLE_CMD_DEL_PHOTO);
    assert(mp_ble_proto_parse_cmd("DEL E:ECHO_02.wav", 17u, &bcmd) && bcmd.kind == MP_BLE_CMD_DEL_ECHO);
    assert(!mp_ble_proto_parse_cmd("GET P:../secret.jpg", 19u, &bcmd));
    assert(!mp_ble_proto_parse_cmd("GET E:bad.jpg", 13u, &bcmd));

    /* 5. Real scannable QR code rendering + Vault Tab 2 (Wi-Fi & BLE) + MCP share */
    uint8_t qr_bits[19 * 152] = {0};
    assert(mp_hw_qr_render("http://192.0.2.42:8088", 152, qr_bits, 19));
    int dark_bits = 0;
    for (size_t i = 0; i < sizeof(qr_bits); ++i) {
        dark_bits += __builtin_popcount((unsigned)qr_bits[i]);
    }
    assert(dark_bits > 2000 && dark_bits < (152 * 152 - 2000));

    mp_shell_open_app(sh, MP_APP_VAULT, 2u);
    mp_shell_tick(sh, 100u, 33u);
    mp_shell_render(sh, &fb);
    /* Tap BLE segment (x=340, y=70) and render BLE Direct UI */
    mp_shell_pointer(sh, true, 340, 70, 200u);
    mp_shell_pointer(sh, false, 340, 70, 220u);
    mp_shell_tick(sh, 260u, 33u);
    mp_shell_render(sh, &fb);

    /* MCP share + catalog budget check */
    assert(mp_mcp_catalog_bytes() <= MP_MCP_CATALOG_BUDGET);
    mp_mcp_cmd_t mcmd;
    mp_mcp_reply_t mrep;
    memset(&mcmd, 0, sizeof(mcmd));
    mcmd.tool = MP_MCP_TOOL_CAMERA_CONTROL;
    snprintf(mcmd.action, sizeof(mcmd.action), "share");
    snprintf(mcmd.arg_str, sizeof(mcmd.arg_str), "wifi");
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "\"share_opened\":true") != NULL &&
           strstr(mrep.json, "\"confirm_on_device\":true") != NULL &&
           strstr(mrep.json, "\"url\"") == NULL);

    /* Wipe clean */
    mp_hw_storage_wipe_pocket(&sh->audio);
    assert(mp_hw_photo_count() == 0);

    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] nand_persistence_and_transfer (reboot JPEG+WAV exact reload, HTTP manifest, BLE proto, QR, Vault Share UI, MCP)\n");
}

static void test_imu_rotation_and_handheld_games(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    assert(sizeof(mp_store_t) <= 4096u);
    assert(st.auto_rotate_on == 0u && st.screen_rot_lock == 0u && st.interact_swap_lr == 0u);

    /* Sanitize out-of-range rotation/swap fields */
    st.auto_rotate_on = 9u;
    st.screen_rot_lock = 7u;
    st.interact_swap_lr = 5u;
    mp_store_sanitize(&st);
    assert(st.auto_rotate_on == 1u && st.screen_rot_lock == 0u && st.interact_swap_lr == 1u);
    st.interact_swap_lr = 0u;

    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));

    uint32_t t = 1000u;
    sh->sensors.imu_valid = true;
    sh->sensors.interact_ready = true;
    sh->sensors.joystick_ready = true;

    /* 1. Flat on table (+Z = 1g) stays at rot=0 */
    sh->sensors.raw_ax_g = 0.0f; sh->sensors.raw_ay_g = 0.0f; sh->sensors.raw_az_g = 1.0f;
    for (int i = 0; i < 40; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 0u);

    /* 2. Shake immunity: norm = 1.85g (> 1.35g) must NOT flip rotation */
    sh->sensors.raw_ax_g = -1.85f; sh->sensors.raw_ay_g = 0.0f; sh->sensors.raw_az_g = 0.0f;
    for (int i = 0; i < 30; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 0u);

    /* 3. Non-dominant diagonal (|ax| < 1.35 * |ay|) must NOT flip rotation */
    sh->sensors.raw_ax_g = -0.72f; sh->sensors.raw_ay_g = 0.68f; sh->sensors.raw_az_g = 0.14f;
    for (int i = 0; i < 30; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 0u);

    /* 4. Handheld grip (-X dominant -> rot=3, 270 deg) commits after LPF + 420ms dwell */
    sh->sensors.raw_ax_g = -1.0f; sh->sensors.raw_ay_g = 0.0f; sh->sensors.raw_az_g = 0.0f;
    for (int i = 0; i < 8; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 0u); /* Must not prematurely flip at 200ms */
    for (int i = 0; i < 35; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 3u);
    assert(sh->sensors.ay_g > 0.9f && sh->sensors.pitch_deg > 70.0f);

    /* Logical gravity & joystick rotation at rot=3 */
    sh->sensors.raw_ax_g = -0.866f; sh->sensors.raw_ay_g = 0.5f; sh->sensors.raw_az_g = 0.0f;
    sh->sensors.raw_joy_x = 0; sh->sensors.raw_joy_y = -80;
    sh->sensors.raw_interact_key_l = true; sh->sensors.raw_interact_key_r = false;
    t += 25u; mp_shell_tick(sh, t, 25u);
    assert(sh->sensors.ax_g > 0.45f && sh->sensors.roll_deg > 20.0f);
    assert(sh->sensors.joy_x == 80 && sh->sensors.joy_y == 0);
    assert(sh->sensors.interact_key_l && !sh->sensors.interact_key_r); /* rot=3: no swap */

    /* 5. 90 deg CCW (+X dominant -> rot=1) auto-swaps L<->R and XORs with manual pref */
    sh->sensors.raw_ax_g = 1.0f; sh->sensors.raw_ay_g = 0.0f; sh->sensors.raw_az_g = 0.0f;
    for (int i = 0; i < 45; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 1u);
    assert(!sh->sensors.interact_key_l && sh->sensors.interact_key_r); /* rot=1: auto-swapped */
    st.interact_swap_lr = 1u;
    t += 25u; mp_shell_tick(sh, t, 25u);
    assert(sh->sensors.interact_key_l && !sh->sensors.interact_key_r); /* XOR manual swap */
    st.interact_swap_lr = 0u;

    /* 6. 180 deg (-Y dominant -> rot=2) auto-swaps L<->R */
    sh->sensors.raw_ax_g = 0.0f; sh->sensors.raw_ay_g = -1.0f; sh->sensors.raw_az_g = 0.0f;
    for (int i = 0; i < 45; ++i) { t += 25u; mp_shell_tick(sh, t, 25u); }
    assert(sh->sensors.screen_rot == 2u);
    assert(sh->sensors.ay_g > 0.9f);
    assert(!sh->sensors.interact_key_l && sh->sensors.interact_key_r);

    /* 7. Manual lock + in-flight touch drag cancellation */
    sh->sensors.raw_ax_g = 0.0f; sh->sensors.raw_ay_g = 1.0f; sh->sensors.raw_az_g = 0.0f;
    sh->sensors.raw_interact_key_l = false; sh->sensors.raw_interact_key_r = false;
    mp_shell_pointer(sh, true, 240, 240, t + 10u);
    assert(sh->touch.down);
    st.auto_rotate_on = 0u;
    st.screen_rot_lock = 3u;
    t += 25u; mp_shell_tick(sh, t, 25u);
    assert(sh->sensors.screen_rot == 3u);
    assert(!sh->touch.down); /* Rotation must cancel active drag cleanly */
    mp_shell_pointer(sh, true, 380, 365, t + 1);
    assert(!sh->touch.down);
    mp_shell_pointer(sh, false, 380, 365, t + 2);

    /* 8. Display & Hardware Settings UI + Control Center render */
    mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
    sh->settings_ui.scroll_y = 600;
    mp_shell_render(sh, &fb);
    /* Tap 90 deg tile at sy + 906 -> screen y = 96 - 600 + 932 = 428, tile i=1 x=136..234 */
    mp_shell_pointer(sh, true, 180, 428, t + 20u);
    mp_shell_pointer(sh, false, 180, 428, t + 40u);
    assert(st.auto_rotate_on == 0u && st.screen_rot_lock == 1u);
    t += 60u; mp_shell_tick(sh, t, 25u);
    assert(sh->sensors.screen_rot == 1u);
    /* Tap Auto-Rotate toggle at sy + 782 -> screen y = 96 - 600 + 820 = 316 */
    mp_shell_pointer(sh, true, 240, 316, t + 20u);
    mp_shell_pointer(sh, false, 240, 316, t + 40u);
    assert(st.auto_rotate_on == 1u);
    /* Tap Swap L/R toggle at sy + 984 -> scroll down to 680 -> screen y = 96 - 680 + 1020 = 436 */
    sh->settings_ui.scroll_y = 680;
    mp_shell_pointer(sh, true, 240, 436, t + 60u);
    mp_shell_pointer(sh, false, 240, 436, t + 80u);
    assert(st.interact_swap_lr == 1u);
    st.interact_swap_lr = 0u;
    mp_shell_open_settings(sh, MP_SET_PAGE_HARDWARE);
    mp_shell_render(sh, &fb);
    mp_shell_close_settings(sh);
    mp_shell_set_cc(sh, true);
    mp_shell_render(sh, &fb);
    mp_shell_set_cc(sh, false);

    /* Lock to rot=3 (handheld grip) to exercise all 5 games with L/R & L+R controls */
    st.auto_rotate_on = 0u;
    st.screen_rot_lock = 3u;
    sh->sensors.raw_ax_g = -1.0f; sh->sensors.raw_ay_g = 0.0f; sh->sensors.raw_az_g = 0.0f;
    t += 100u; mp_shell_tick(sh, t, 25u);
    assert(sh->sensors.screen_rot == 3u);

    /* 9A. Arcade (Blocks DAS + L+R rotate, Snake L/R turn, Bricks L/R + L+R serve, Bird L/R flap) */
    for (uint8_t tab = 0u; tab < 4u; ++tab) {
        mp_shell_open_app(sh, MP_APP_ARCADE, tab);
        sh->sensors.raw_interact_key_l = true; sh->sensors.raw_interact_key_r = false;
        for (int f = 0; f < 14; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
        sh->sensors.raw_interact_key_r = true; /* L+R chord */
        for (int f = 0; f < 4; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
        mp_shell_render(sh, &fb);
        sh->sensors.raw_interact_key_l = false; sh->sensors.raw_interact_key_r = false;
        t += 25u; mp_shell_tick(sh, t, 25u);
    }

    /* 9B. Miner / Copycat (L drop/hold-turbo, R TNT/turbo) */
    mp_shell_open_app(sh, MP_APP_COPYCAT, 0u);
    sh->sensors.raw_interact_key_l = true;
    for (int f = 0; f < 16; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    mp_shell_render(sh, &fb);
    sh->sensors.raw_interact_key_l = false;
    sh->sensors.raw_interact_key_r = true;
    for (int f = 0; f < 8; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    sh->sensors.raw_interact_key_r = false;
    t += 25u; mp_shell_tick(sh, t, 25u);

    /* 9C. Neon Rain (smooth L/R strafe + L+R Smart Bomb EMP with debounce) */
    mp_shell_open_app(sh, MP_APP_NEON_RAIN, 0u);
    sh->sensors.raw_interact_key_l = true;
    for (int f = 0; f < 10; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    sh->sensors.raw_interact_key_r = true; /* L+R Smart Bomb */
    for (int f = 0; f < 6; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    mp_shell_render(sh, &fb);
    sh->sensors.raw_interact_key_l = false; sh->sensors.raw_interact_key_r = false;
    t += 25u; mp_shell_tick(sh, t, 25u);

    /* 9D. Reflex (Tab 0: L/R pinball flippers + L+R launch; Tab 1: rotated IMU + L/R micro-nudge) */
    mp_shell_open_app(sh, MP_APP_REFLEX, 0u);
    sh->sensors.raw_interact_key_l = true;
    for (int f = 0; f < 6; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    sh->sensors.raw_interact_key_r = true; /* L+R launches ball */
    for (int f = 0; f < 6; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    mp_shell_render(sh, &fb);
    sh->sensors.raw_interact_key_l = false; sh->sensors.raw_interact_key_r = false;
    for (int f = 0; f < 8; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }

    mp_shell_open_app(sh, MP_APP_REFLEX, 1u);
    sh->sensors.raw_ax_g = -0.866f; sh->sensors.raw_ay_g = 0.5f; sh->sensors.raw_az_g = 0.0f;
    sh->sensors.raw_interact_key_r = true;
    for (int f = 0; f < 12; ++f) { t += 25u; mp_shell_tick(sh, t, 25u); }
    mp_shell_render(sh, &fb);
    sh->sensors.raw_interact_key_r = false;

    /* 9E. Strategy (2048 & Sokoban: L/R move, L+R undo, portrait edge swipe without shell back!) */
    mp_shell_open_app(sh, MP_APP_STRATEGY, 0u);
    /* Right swipe starting near left edge x=14 must stay inside Strategy (MP_APP_FLAG_NO_EDGE_BACK) */
    mp_shell_pointer(sh, true, 14, 240, t + 10u);
    mp_shell_pointer(sh, true, 120, 240, t + 35u);
    mp_shell_pointer(sh, false, 120, 240, t + 50u);
    assert(sh->view == MP_SHELL_APP && sh->active_app == MP_APP_STRATEGY);
    t += 70u;
    sh->sensors.raw_interact_key_l = true;
    t += 25u; mp_shell_tick(sh, t, 25u);
    sh->sensors.raw_interact_key_r = true; /* L+R Undo */
    t += 25u; mp_shell_tick(sh, t, 25u);
    mp_shell_render(sh, &fb);
    sh->sensors.raw_interact_key_l = false; sh->sensors.raw_interact_key_r = false;
    t += 25u; mp_shell_tick(sh, t, 25u);

    mp_shell_open_app(sh, MP_APP_STRATEGY, 1u);
    sh->sensors.raw_interact_key_r = true;
    t += 25u; mp_shell_tick(sh, t, 25u);
    sh->sensors.raw_interact_key_l = true; /* L+R Sokoban Undo */
    t += 25u; mp_shell_tick(sh, t, 25u);
    mp_shell_render(sh, &fb);
    sh->sensors.raw_interact_key_l = false; sh->sensors.raw_interact_key_r = false;

    mp_shell_go_home(sh);
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] imu_rotation_and_handheld_games (4-way IMU, shake/flat/hysteresis, smart L/R swap, settings UI, all 5 handheld games)\n");
}

static void test_fortune_pack_and_all_5_modes(void)
{
    mp_fortune_pack_t pk;
    assert(mp_assets_get_fortune_pack(&pk));
    mp_assets_release_fortune_pack();
    assert(mp_assets_get_fortune_pack(&pk));
    assert(pk.hdr != NULL && pk.hdr->magic == MPFP_MAGIC && pk.hdr->version == MPFP_VERSION);
    assert(pk.hdr->image_count == MP_FP_IMG_TOTAL);
    assert(pk.hdr->glyph_count == 24u);
    assert(pk.hdr->extra_cjk_count >= 90u);
    assert(pk.hdr->lot_count == 100u);
    assert(pk.hdr->answer_count == 100u);
    assert(pk.hdr->tarot_count == 78u);
    assert(pk.hdr->astro_body_count == 12u);
    assert(pk.hdr->astro_sign_count == 12u);
    assert(pk.hdr->astro_house_count == 12u);
    assert(pk.hdr->help_count == 5u);

    /* Decode representative JPEG assets (core cylinder, slimmed 1909 RWS tarot;
     * astro faces are synthesized procedurally and omitted from JPEG payload). */
    uint16_t *dec = (uint16_t *)calloc(360u * 360u, sizeof(uint16_t));
    assert(dec != NULL);
    int w = 0, h = 0;
    assert(mp_fp_decode_image(&pk, MP_FP_IMG_CYLINDER, dec, 360u * 360u, &w, &h) && w > 100 && h > 100);
    assert(mp_fp_decode_image(&pk, MP_FP_IMG_TAROT_BASE + 0, dec, 360u * 360u, &w, &h) && w == 136 && h == 224);
    uint32_t nonzero = 0u;
    for (int i = 0; i < w * h; ++i) {
        if (dec[i] != 0u) nonzero++;
    }
    assert(nonzero > (uint32_t)(w * h / 4));
    assert(!mp_fp_decode_image(&pk, MP_FP_IMG_ASTRO_FACE_BASE + 0, dec, 360u * 360u, &w, &h));
    assert(mp_fp_image_dims(&pk, MP_FP_IMG_ASTRO_FACE_BASE + 0, &w, &h) && w == 176 && h == 168);
    free(dec);

    /* Verify authentic classical corpora strings & glyphs */
    const mp_fp_lot_t *lot0 = mp_fp_lot(&pk, 0);
    assert(lot0 && lot0->number == 1u && mp_fp_str(&pk, lot0->poem_off[0])[0] != '\0');
    assert(mp_fp_tarot(&pk, 77) != NULL && mp_fp_answer(&pk, 99) != NULL);
    int gw = 0, gh = 0;
    assert(mp_fp_glyph(&pk, 0, &gw, &gh) != NULL && gw == 40 && gh == 40);

    /* Exercise all 5 Fortune modes end-to-end inside shell (ASan+UBSan leak check) */
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));

    uint32_t t = 5000u;
    mp_shell_open_app(sh, MP_APP_EAR, 0u);
    for (int mode = 0; mode < 5; ++mode) {
        if (mode > 0) {
            /* Open 5-mode popup menu (tap title at x=120, y=42) & pick 2x3 mode card */
            mp_shell_pointer(sh, true, 120, 42, t + 10u);
            mp_shell_pointer(sh, false, 120, 42, t + 30u);
            mp_shell_render(sh, &fb);
            int mx = 135 + (mode & 1) * 210;
            int my = 146 + (mode >> 1) * 96;
            mp_shell_pointer(sh, true, mx, my, t + 50u);
            mp_shell_pointer(sh, false, mx, my, t + 70u);
            t += 100u;
        }
        mp_shell_tick(sh, t, 33u);
        mp_shell_render(sh, &fb);

        /* Tap stage center to trigger draw, tick 2.2s through shake + settle -> RESULT */
        mp_shell_pointer(sh, true, 240, 240, t + 10u);
        mp_shell_pointer(sh, false, 240, 240, t + 30u);
        for (int f = 0; f < 68; ++f) {
            t += 33u;
            mp_shell_tick(sh, t, 33u);
            if (f == 18 || f == 42 || f == 67) mp_shell_render(sh, &fb);
        }

        /* On Astrology (mode 3), tap left card to swap focus to center */
        if (mode == 3) {
            mp_shell_pointer(sh, true, 90, 220, t + 10u);
            mp_shell_pointer(sh, false, 90, 220, t + 30u);
            for (int f = 0; f < 10; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
            mp_shell_render(sh, &fb);
        }

        /* Open full Reading Sheet (tap center on RESULT), scroll, then close (<) */
        mp_shell_pointer(sh, true, 160, 426, t + 10u);
        mp_shell_pointer(sh, false, 160, 426, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u); mp_shell_render(sh, &fb);
        mp_shell_pointer(sh, true, 240, 360, t + 10u);
        mp_shell_pointer(sh, true, 240, 140, t + 40u);
        mp_shell_pointer(sh, false, 240, 140, t + 60u);
        t += 80u; mp_shell_tick(sh, t, 33u); mp_shell_render(sh, &fb);
        mp_shell_pointer(sh, true, 56, 40, t + 10u);
        mp_shell_pointer(sh, false, 56, 40, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u);
    }

    /* Open Help sheet (! at x=416, y=42), toggle tab 1, then close (X at x=416, y=42) */
    mp_shell_pointer(sh, true, 416, 42, t + 10u);
    mp_shell_pointer(sh, false, 416, 42, t + 30u);
    t += 50u; mp_shell_tick(sh, t, 33u); mp_shell_render(sh, &fb);
    mp_shell_pointer(sh, true, 320, 108, t + 10u);
    mp_shell_pointer(sh, false, 320, 108, t + 30u);
    t += 50u; mp_shell_tick(sh, t, 33u); mp_shell_render(sh, &fb);
    mp_shell_pointer(sh, true, 416, 42, t + 10u);
    mp_shell_pointer(sh, false, 416, 42, t + 30u);
    t += 50u; mp_shell_tick(sh, t, 33u);

    /* Exit Fortune (must free PSRAM decoded sprite cache cleanly) + deinit assets */
    mp_shell_go_home(sh);
    mp_shell_deinit(sh);
    mp_assets_deinit();
    free(fb_px);
    free(sh);
    printf("[PASS] fortune_pack_and_all_5_modes (MPFZ 81 JPEGs + 45 procedural, 24 glyphs, 100 extra CJK, 5 modes, 0 leaks)\n");
}

static unsigned stock_fetches;
static const char *stock_names;
static const char *stock_price;
static size_t stock_fixture(const char *url, char *buf, size_t cap)
{
    ++stock_fetches;
    const char *src = stock_price;
    if (strstr(url, "smartbox.gtimg.cn/")) {
        assert(strstr(url, "%E8%8C%85") && !strstr(url, "茅"));
        src = stock_names;
    } else {
        assert(strstr(url, "qt.gtimg.cn/q="));
        if (stock_names) assert(strstr(url, "q=sh600519"));
    }
    if (!src) return 0;
    assert(strlen(src) < cap);
    return (size_t)snprintf(buf, cap, "%s", src);
}

static void test_stock_voice(void)
{
    assert(!strcmp(mp_mcp_tool_name(MP_MCP_TOOL_QUERY_STOCK), "query_stock"));
    char buf[768];
    assert(mp_mcp_write_tool_entry(buf, sizeof(buf), MP_MCP_TOOL_QUERY_STOCK) > 0);
    assert(strstr(buf, "\"code\"") && strstr(buf, "\"default\":\"current\"") && strstr(buf, "股价"));
    mp_stock_request_t req = mp_stock_prepare("current", 0, NULL, buf, sizeof(buf));
    assert(!req.pending && !req.mask && strstr(buf, "请询问"));

    mp_mkt_snapshot_t snap = {.net_state=MP_MKT_NET_LIVE, .fresh_mask=1};
    snap.quotes[0] = (mp_mkt_quote_t){.valid=true, .price=123.45f, .prev_close=125,
        .has_delta=true, .change=-1.55f, .pct=-1.24f, .time_str="12-11 15:00"};
    req = mp_stock_prepare("", 1, &snap, buf, sizeof(buf));
    mp_stock_finish(req, "", stock_fixture, buf, sizeof(buf));
    assert(!stock_fetches && !req.pending && strstr(buf, "123.45元") && strstr(buf, "-1.24%") &&
           strstr(buf, "12-11 15:00") && !strstr(buf, "开0"));
    req = mp_stock_prepare("  current\t", 1, &snap, buf, sizeof(buf));
    assert(!req.pending && req.mask == 1 && strstr(buf, "123.45元"));
    req = mp_stock_prepare(" 60051 ", 1, &snap, buf, sizeof(buf));
    assert(!req.pending && !req.mask && strstr(buf, "六位"));
    req = mp_stock_prepare("A股|大盘", 1, &snap, buf, sizeof(buf));
    assert(!req.pending && !req.mask && strstr(buf, "单个"));
    snap.fresh_mask = 0;
    req = mp_stock_prepare("688018", 64, &snap, buf, sizeof(buf));
    mp_stock_finish(req, "688018", stock_fixture, buf, sizeof(buf));
    assert(req.pending && stock_fetches == 1 && strstr(buf, "缓存") && strstr(buf, "乐鑫科技"));
    req = mp_stock_prepare("纳指", 1, &snap, buf, sizeof(buf));
    assert(req.mask == 64 && strstr(buf, "纳斯达克") && !strstr(buf, "乐鑫"));
    stock_price = "v_us.IXIC=\"200~NDX~.IXIC~17500.50~17000.00\";";
    mp_stock_finish(req, "纳指", stock_fixture, buf, sizeof(buf));
    assert(strstr(buf, "17500.50点") && !strstr(buf, "缓存") && !strstr(buf, "元"));

    stock_fetches = 0;
    stock_names = "v_hint=\"sh~600519~\\u8d35\\u5dde\\u8305\\u53f0~gzmt~GP-A^sz~000001~测试~test~GP-A\";";
    stock_price = "v_sh600519=\"1~test~600519~1700.50~1700.00~1690.00\";";
    req = mp_stock_prepare("贵州茅台", 1, &snap, buf, sizeof(buf));
    mp_stock_finish(req, "贵州茅台", stock_fixture, buf, sizeof(buf));
    assert(stock_fetches == 2 && strstr(buf, "贵州茅台") && strstr(buf, "1700.50元"));
    req = mp_stock_prepare("茅", 1, &snap, buf, sizeof(buf));
    mp_stock_finish(req, "茅", stock_fixture, buf, sizeof(buf));
    assert(stock_fetches == 3 && strstr(buf, "确认代码") && !strstr(buf, "1700"));
    req = mp_stock_prepare(" 600519.SH ", 1, &snap, buf, sizeof(buf));
    mp_stock_finish(req, " 600519.SH ", stock_fixture, buf, sizeof(buf));
    assert(stock_fetches == 4 && strstr(buf, "1700.50元"));
    stock_names = NULL;
    req = mp_stock_prepare("000001", 1, &snap, buf, sizeof(buf));
    mp_stock_finish(req, "000001", stock_fixture, buf, sizeof(buf));
    assert(strstr(buf, "sz000001") && !strstr(buf, "1700.50") && !strstr(buf, "上证"));
    req = mp_stock_prepare("000001.SH", 1, &snap, buf, sizeof(buf));
    assert(req.mask == 2 && strstr(buf, "上证"));
    stock_price = NULL;

    mp_store_t store;
    mp_store_defaults(&store);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &store, NULL));
    mp_shell_open_app(sh, MP_APP_STREAK, 0);
    mp_mcp_reply_t reply;
    mp_mcp_cmd_t cmd = {.tool=MP_MCP_TOOL_QUERY_STOCK};
    mp_shell_on_voice_event(sh, 4, "", 10);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && reply.stock.mask == 1 && strstr(reply.json, "688018.SH"));
    const mp_app_desc_t *markets = mp_app_get(MP_APP_STREAK);
    mp_input_evt_t ev = {.type=MP_INP_TAP, .x=240, .y=34};
    markets->on_input(&sh->ctx, sh->app_arena, &ev);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 224 && strstr(reply.json, "标普") && strstr(reply.json, "道琼斯"));
    ev.y = 252;
    markets->on_input(&sh->ctx, sh->app_arena, &ev);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 64 && !strstr(reply.json, "乐鑫"));
    mp_shell_on_voice_event(sh, 8, "23587.", 12);
    mp_shell_on_voice_event(sh, 8, " 96点，", 13);
    assert(!strcmp(sh->sensors.last_ai_text, "23587.96点，"));
    mp_shell_on_voice_event(sh, 8, "涨幅1.", 14);
    mp_shell_on_voice_event(sh, 8, "09%，", 15);
    assert(!strcmp(sh->sensors.last_ai_text, "涨幅1.09%，"));
    mp_shell_on_voice_event(sh, 8, "1.", 16);
    mp_shell_on_voice_event(sh, 7, "下一只", 17);
    assert(!sh->sensors.last_ai_text[0]);
    mp_shell_on_voice_event(sh, 8, "25元", 18);
    assert(!strcmp(sh->sensors.last_ai_text, "25元"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_GET_STATUS};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "query_stock") && strstr(reply.json, ".IXIC") &&
           reply.json[strlen(reply.json)-1] == '}');
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_LIST_APPS,.app="current"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && reply.context_id && strstr(reply.json, "query_stock") && strstr(reply.json, "纳斯达克"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION,.app="stocks",.action="status",
                         .context_id=reply.context_id};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "纳斯达克") && !strstr(reply.json, "乐鑫"));
    mp_shell_go_home(sh);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(!reply.ok && strstr(reply.json, "stale_context"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_QUERY_STOCK,.arg_str="current"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && !reply.stock.pending && !strstr(reply.json, "纳斯达克"));

    /* A suspended screen keeps the symbol, never the network worker or a quote snapshot. */
    mp_shell_resume_app(sh, MP_APP_STREAK);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && reply.stock.mask == 64 && !strstr(reply.json, "乐鑫"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_OPEN_APP,.arg_str="stocks"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "\"tab\":3") && strstr(reply.json, "纳斯达克"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION,.app="stocks",.action="select",
                         .arg_int=1,.context_id=reply.context_id};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "上证"));
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(!reply.ok && strstr(reply.json, "stale_context"));
    assert(markets->on_back(&sh->ctx, sh->app_arena));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_QUERY_STOCK};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 30);
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_OPEN_APP,.arg_str="行情",.arg_str2="美股大盘"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "\"tab\":2") && strstr(reply.json, "道琼斯"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_OPEN_APP,.arg_str="纳指"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "\"tab\":3") && strstr(reply.json, "纳斯达克"));
    mp_shell_go_home(sh);
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_OPEN_APP,.arg_str="股票"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "\"tab\":3") && strstr(reply.json, "纳斯达克"));
    assert(markets->on_back(&sh->ctx, sh->app_arena));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_QUERY_STOCK};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 224);
    ev = (mp_input_evt_t){.type=MP_INP_TAP,.x=160,.y=242};
    markets->on_input(&sh->ctx, sh->app_arena, &ev);
    ev.type = MP_INP_SWIPE_UP;
    markets->on_input(&sh->ctx, sh->app_arena, &ev);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 128);
    ev.type = MP_INP_SWIPE_DOWN;
    markets->on_input(&sh->ctx, sh->app_arena, &ev);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 64);
    mp_shell_go_home(sh);
    mp_session_forget(sh, MP_APP_STREAK);
    mp_shell_resume_app(sh, MP_APP_STREAK);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.stock.mask == 1);
    mp_shell_deinit(sh);
    free(sh);
    printf("[PASS] stock_voice (current screen, indices, name lookup, partial data, stale and ambiguous matches)\n");
}

static void test_realtime_stock_market(void)
{
    /* 1. Verify fixed 8-symbol real market universe (Espressif + 4 CN + 3 US) */
    const mp_mkt_meta_t *m0 = mp_market_get_meta(MP_MKT_SYM_ESP);
    const mp_mkt_meta_t *m1 = mp_market_get_meta(MP_MKT_SYM_SH);
    const mp_mkt_meta_t *m6 = mp_market_get_meta(MP_MKT_SYM_NDX);
    assert(m0 && strcmp(m0->qt_code, "sh688018") == 0);
    assert(m1 && strcmp(m1->qt_code, "sh000001") == 0);
    assert(m6 && strcmp(m6->qt_code, "us.IXIC") == 0);
    assert(mp_market_get_meta(MP_MKT_SYMBOL_COUNT) == NULL);

    /* 2. Deterministic offline Tencent quote parser (real captured format) */
    static const char k_sample_qt[] =
        "v_sh688018=\"1~Espressif~688018~152.50~150.95~144.60~6978251~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~20261211161500~1.55~1.03~153.89~144.60~x~6978251~104406~2.98~53.03~~153.89~144.60~6.15~357.44~357.44\";\n"
        "v_sh000001=\"1~SH~000001~3629.10~3652.71~3616.70~558403534~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~20261211161427~-23.61~-0.65~3634.02~3604.43~x~558403534~85187848~1.15~16.54~~3634.02~3604.43~0.81\";\n"
        "v_us.IXIC=\"200~NDX~.IXIC~23587.96~23334.34~23358.51~9732739402~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~0~2026-12-11 17:15:59~253.62~1.09~23717.38~23278.07~USD~9732739402~0~~~~~~1.88~~~Nasdaq~~27722.75~20690.25\";\n";
    mp_mkt_quote_t q[MP_MKT_SYMBOL_COUNT];
    memset(q, 0, sizeof(q));
    int parsed = mp_market_parse_qt_body(k_sample_qt, strlen(k_sample_qt), q);
    assert(parsed == 3);
    assert(q[MP_MKT_SYM_ESP].valid && fabsf(q[MP_MKT_SYM_ESP].price - 152.50f) < 0.01f);
    assert(fabsf(q[MP_MKT_SYM_ESP].pct - 1.03f) < 0.01f && fabsf(q[MP_MKT_SYM_ESP].mcap_yi - 357.44f) < 0.1f);
    assert(q[MP_MKT_SYM_SH].valid && fabsf(q[MP_MKT_SYM_SH].price - 3629.10f) < 0.01f);
    assert(q[MP_MKT_SYM_NDX].valid && fabsf(q[MP_MKT_SYM_NDX].price - 23587.96f) < 0.01f);

    /* 3. Deterministic offline intraday minute & US daily K-line curve parser */
    static const char k_sample_min[] =
        "{\"code\":0,\"data\":{\"sh688018\":{\"data\":{\"date\":\"20261211\",\"data\":[\"0930 144.60 69952 10115059\",\"1130 149.20 100 100\",\"1500 152.50 6982198 1044664837\"]}}}}";
    mp_mkt_curve_t cv;
    memset(&cv, 0, sizeof(cv));
    assert(mp_market_parse_curve_body(k_sample_min, strlen(k_sample_min), &cv));
    assert(cv.kind == MP_MKT_CURVE_INTRADAY && cv.count == 3u);
    assert(fabsf(cv.pts[0] - 144.60f) < 0.01f && fabsf(cv.pts[2] - 152.50f) < 0.01f);

    mp_mkt_snapshot_t prior = {0};
    mp_market_net_init();
    assert(mp_market_net_sync(&prior));
    assert(!mp_market_net_sync(&prior));
    mp_market_net_stop();

    /* 4. Aliases & offline render across all 3 market tabs with clean thread stop */
    mp_app_id_t aid = MP_APP_NONE;
    uint8_t tab = 0u;
    assert(mp_app_resolve_alias("乐鑫", &aid, &tab) && aid == MP_APP_STREAK && tab == 0u);
    assert(mp_app_resolve_alias("A股", &aid, &tab) && aid == MP_APP_STREAK && tab == 1u);
    assert(mp_app_resolve_alias("美股", &aid, &tab) && aid == MP_APP_STREAK && tab == 2u);

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    assert(sh && fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    assert(mp_shell_init(sh, &st, NULL));
    for (uint8_t tb = 0u; tb < 3u; ++tb) {
        mp_shell_open_app(sh, MP_APP_STREAK, tb);
        mp_shell_tick(sh, 1000u + tb * 50u, 33u);
        mp_shell_render(sh, &fb);
    }
    mp_shell_go_home(sh);
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("[PASS] realtime_stock_market (Espressif 688018 + 4 CN + 3 US parsers, curve, aliases, clean thread teardown)\n");
}

static void test_service_deadlines(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    mp_bg_t *bg = &sh->bg;
    mp_bg_timer_start(bg, 60);
    mp_shell_tick(sh, 1000, 1000);
    assert(bg->timer_rem_ms == 59000);
    mp_shell_tick(sh, 4000, 33);
    assert(bg->timer_rem_ms == 56000);
    mp_bg_timer_start(bg, 1);
    st.alarms[0] = (mp_alarm_cfg_t){.hour = 7, .minute = 30, .enabled = 1};
    sh->sensors.time_synced = true;
    sh->sensors.hour = 7;
    sh->sensors.minute = 30;
    sh->sensors.second = 6;
    mp_shell_tick(sh, 5000, 33);
    assert(bg->has_active_alert && bg->active_alert.kind == MP_ALERT_TIMER);
    mp_bg_dismiss_alert(bg);
    mp_shell_tick(sh, 5033, 33);
    assert(bg->has_active_alert && bg->active_alert.kind == MP_ALERT_ALARM);
    mp_bg_snooze_alarm(bg);
    mp_shell_tick(sh, 5066, 33);
    assert(bg->alarm_snooze_ms[0] == 300000 - 33);
    mp_shell_tick(sh, 305033, 33);
    assert(bg->has_active_alert && bg->active_alert.kind == MP_ALERT_ALARM);
    mp_bg_dismiss_alert(bg);
    mp_bg_noise_start(bg, 0);
    mp_bg_tick(bg, &st, NULL, 86400001u, 0, NULL);
    assert(bg->noise_playing && bg->noise_total_ms == 0);
    mp_bg_init(bg);
    mp_bg_pomo_start(bg, &st, 1);
    uint32_t passed = (1u + st.pomo_short_min) * 60000u + 7200u;
    mp_bg_tick(bg, &st, NULL, passed, 0, NULL);
    assert(bg->pomo_phase == MP_POMO_FOCUS && bg->pomo_round == 2);
    assert(bg->pomo_rem_ms == st.pomo_focus_min * 60000u - 7200u);
    assert(bg->has_active_alert && bg->active_alert.kind == MP_ALERT_POMO && !bg->pending_count);
    mp_shell_deinit(sh);
    free(sh);
}

static void tap_at(mp_shell_t *sh, int x, int y, uint32_t when)
{
    mp_shell_pointer(sh, true, x, y, when);
    mp_shell_pointer(sh, false, x, y, when + 20);
}

static void back_on_release(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    (void)state;
    if (ev->type == MP_INP_UP) ctx->go_home(ctx);
}

static void test_return_paths(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    sh->notices.dialog = true;
    assert(!mp_shell_double_window(sh));
    mp_shell_on_ai_click(sh, 20);
    assert(!sh->notices.dialog && sh->view == MP_SHELL_HOME);

    /* Navigate from the dial through two pages using actual touch events. */
    for (int i = 0; i <= 1; ++i) {
        mp_shell_pointer(sh, true, 390, 228, 100 + i * 100);
        mp_shell_pointer(sh, false, 70, 228, 180 + i * 100);
        assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == i);
    }
    int x, y;
    mp_desktop_slot_pos(6, 0, &x, &y);
    mp_shell_pointer(sh, true, x, y, 300);
    mp_shell_pointer(sh, false, x + 30, y, 330);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 1);
    tap_at(sh, x, y, 400);
    assert(sh->view == MP_SHELL_APP);
    mp_app_id_t first = sh->active_app;
    mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
    mp_shell_pointer(sh, true, 244, 470, 510);
    mp_shell_pointer(sh, false, 244, 306, 590);
    assert(!sh->settings_open && sh->active_app == first);
    mp_shell_on_ai_click(sh, 640);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 1);

    /* A list entry may live on a different grid page. Preserve both positions. */
    tap_at(sh, 420, 64, 700);
    assert(st.desktop_list_mode);
    mp_desktop_scroll(sh, -(16 * 96 + 17));
    int scroll = sh->desktop_list_scroll;
    tap_at(sh, 220, 120, 780);
    assert(sh->view == MP_SHELL_APP && mp_desktop_page_of_app(&st, sh->active_app) != 1);
    sh->ctx.go_home(&sh->ctx);
    assert(sh->view == MP_SHELL_DESKTOP && st.desktop_list_mode &&
           sh->desktop_list_scroll == scroll && sh->desktop_page == 1);
    st.desktop_list_mode = 0;

    /* Back unwinds links. Recents swaps apps without adding back entries. */
    mp_shell_open_app(sh, MP_APP_CLOCK, 0);
    sh->ctx.open_app(&sh->ctx, MP_APP_CAMERA, 0);
    mp_shell_pointer(sh, true, 48, 200, 900);
    mp_shell_pointer(sh, true, 91, 200, 946);
    mp_shell_pointer(sh, false, 232, 200, 1000);
    assert(sh->active_app == MP_APP_CLOCK);
    sh->ctx.open_app(&sh->ctx, MP_APP_CAMERA, 0);
    mp_shell_pointer(sh, true, 48, 200, 1100);
    mp_shell_pointer(sh, false, 232, 200, 1170);
    assert(sh->active_app == MP_APP_CLOCK);
    mp_switcher_show(sh);
    tap_at(sh, 240, 440, 1200);
    assert(!sh->switcher_open && sh->active_app == MP_APP_CLOCK);
    mp_shell_pointer(sh, true, 230, 470, 1300);
    mp_shell_pointer(sh, false, 340, 470, 1370);
    assert(sh->active_app == MP_APP_CAMERA && !sh->parent_count);
    mp_switcher_show(sh);
    mp_shell_pointer(sh, true, 240, 260, 1400);
    mp_shell_pointer(sh, false, 240, 100, 1480);
    assert(sh->switcher_open && sh->active_app == MP_APP_NONE);
    mp_shell_on_ai_click(sh, 1500);
    assert(!sh->switcher_open && sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 1);

    /* The tap synthesized after UP must never reach an icon underneath. */
    mp_shell_open_app(sh, MP_APP_CLOCK, 0);
    mp_app_desc_t test_app = *sh->active_desc;
    test_app.on_input = back_on_release;
    sh->active_desc = &test_app;
    tap_at(sh, x, y, 1600);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 1);

    /* Control Center shortcuts return to the app they interrupted. */
    mp_shell_open_app(sh, MP_APP_REMOTE, 0);
    mp_shell_set_cc(sh, true);
    tap_at(sh, 69, 104, 1700);
    assert(!sh->cc_open && sh->active_app == MP_APP_LIGHT);
    mp_shell_set_cc(sh, true);
    tap_at(sh, 69, 104, 1800);
    assert(!sh->cc_open && sh->active_app == MP_APP_REMOTE);
    mp_shell_set_cc(sh, true);
    mp_task_open(sh, MP_TASK_TIMER);
    assert(!sh->cc_open && sh->active_app == MP_APP_CLOCK && sh->ctx.initial_tab == 2);
    mp_shell_go_back(sh);
    assert(sh->active_app == MP_APP_REMOTE);
    mp_shell_go_back(sh);
    assert(sh->view == MP_SHELL_DESKTOP && sh->desktop_page == 1);
    mp_shell_deinit(sh);
    free(sh);
}

static void test_layout_upgrade(void)
{
    mp_store_t old, fresh;
    mp_store_defaults(&old);
    old.version = 1;
    old.size = 1120;
    old.alarms[0].minute = 37;
    old.home_quick[1] = MP_APP_LEVEL;
    old.interact_swap_lr = 1;
    memset(old.desktop, 0x99, 3);
    assert(!mp_store_import_v1(&fresh, &old, 1119));
    assert(mp_store_import_v1(&fresh, &old, 1120));
    assert(mp_store_validate(&fresh, sizeof(fresh), NULL));
    assert(fresh.home_quick[1] == MP_APP_LEVEL && fresh.interact_swap_lr == 1);
    assert(fresh.alarms[0].minute == 37);
    for (int i = 0; i < MP_APP_COUNT; ++i) assert(mp_layout_find(&fresh, i) >= 0);
    assert(mp_layout_remove(&fresh, MP_APP_LEVEL));
    assert(mp_layout_move(&fresh, 0, MP_APP_LIMIT + 1));
    mp_store_sanitize(&fresh);
    assert(mp_layout_hidden(&fresh, MP_APP_LEVEL));
    assert(mp_layout_restore(&fresh, MP_APP_LEVEL));
    assert(mp_layout_find(&fresh, MP_APP_LEVEL) < MP_APP_COUNT);
    unsigned total = mp_layout_count(&fresh, false);
    for (int i = 0; i < MP_APP_LIMIT; ++i) if (mp_app_get(i)) assert(mp_layout_remove(&fresh, i));
    mp_store_sanitize(&fresh);
    assert(mp_layout_count(&fresh, true) == total);
    assert(mp_layout_nth(&fresh, 0, false) == MP_APP_NONE);
    for (int i = MP_APP_LIMIT - 1; i >= 0; --i) if (mp_app_get(i)) assert(mp_layout_restore(&fresh, i));
    for (int i = 0; i < MP_APP_COUNT; ++i) assert(mp_layout_find(&fresh, i) >= 0);
}

static void test_multitasking(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    uint16_t *px = calloc(480 * 480, sizeof(*px));
    mp_canvas_t fb;
    assert(px && sh && mp_shell_init(sh, &st, NULL));
    mp_canvas_init(&fb, px, 480, 480);
    mp_hw_init(sh);
    mp_bg_pomo_start(&sh->bg, &st, 25);
    mp_bg_noise_start(&sh->bg, 0);
    mp_shell_set_cc(sh, true);
    tap_at(sh, 122, 419, 100);
    assert(!sh->bg.pomo_running && sh->bg.noise_playing);
    mp_shell_pointer(sh, true, 200, 318, 145);
    mp_shell_pointer(sh, true, 62, 324, 177);
    mp_shell_pointer(sh, false, 62, 324, 200);
    assert(sh->cc_task == MP_TASK_NOISE);
    tap_at(sh, 122, 419, 222);
    assert(sh->bg.noise_paused && !sh->bg.pomo_running);
    tap_at(sh, 122, 419, 260);
    assert(sh->bg.noise_playing);
    mp_shell_set_cc(sh, false);

    /* Check clipped rendering across both the pull and the dismissal. */
    mp_shell_pointer(sh, true, 190, 0, 282);
    for (int h = 10; h < 480; h += 17) {
        mp_shell_pointer(sh, true, 190, h, 285);
        mp_shell_render(sh, &fb);
        assert((int)sh->cc_slide_y == h - 480);
    }
    mp_shell_pointer(sh, false, 190, 479, 289);
    assert(sh->cc_open);
    mp_shell_pointer(sh, true, 36, 412, 290);
    mp_shell_pointer(sh, true, 36, 241, 297);
    mp_shell_render(sh, &fb);
    assert(sh->cc_slide_y == -171);
    mp_shell_pointer(sh, false, 36, 241, 311);
    assert(!sh->cc_open);

    assert(MP_MCP_TOOL_COUNT == 8);
    assert(!strcmp(mp_mcp_tool_name(MP_MCP_TOOL_CAMERA_VISION), "self.camera.take_photo"));
    assert(!strcmp(mp_mcp_tool_name(MP_MCP_TOOL_PLAY_MUSIC), "self.music.play_song"));
    assert(!strcmp(mp_mcp_tool_name(MP_MCP_TOOL_APP_ACTION), "pocket.app_action"));
    mp_mcp_cmd_t cmd = {.tool=MP_MCP_TOOL_OPEN_APP, .arg_str="calc"};
    mp_mcp_reply_t r;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && strstr(r.json, "eval") && r.context_id);
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION, .app="calc", .action="eval",
                         .arg_str2="6*7", .context_id=r.context_id};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && strstr(r.json, "42"));
    mp_shell_tick(sh, 333, 33);
    mp_shell_render(sh, &fb);
    assert(sh->sessions[MP_APP_REMOTE].preview);
    mp_shell_pointer(sh, true, 240, 470, 350);
    mp_shell_pointer(sh, true, 240, 407, 495);
    mp_shell_pointer(sh, false, 240, 420, 515);
    assert(sh->active_app == MP_APP_REMOTE && !sh->sessions[MP_APP_REMOTE].state);
    mp_shell_pointer(sh, true, 240, 470, 600);
    mp_shell_pointer(sh, true, 240, 320, 640);
    mp_shell_tick(sh, 824, 33);
    assert(sh->touch.hold_ready && !sh->sessions[MP_APP_REMOTE].state);
    mp_shell_render(sh, &fb);
    mp_shell_pointer(sh, false, 240, 320, 830);
    assert(sh->switcher_open && sh->recent_count == 1);
    tap_at(sh, 240, 224, 865);
    assert(!sh->switcher_open && sh->active_app == MP_APP_REMOTE);
    mp_shell_pointer(sh, true, 210, 470, 898);
    mp_shell_pointer(sh, false, 215, 325, 965);
    assert(sh->view == MP_SHELL_HOME && sh->sessions[MP_APP_REMOTE].state);
    mp_shell_resume_app(sh, MP_APP_REMOTE);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(!r.ok && strstr(r.json, "stale_context"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_LIST_APPS, .app="current"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && strstr(r.json, "eval") && !strstr(r.json,"delete"));
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION,.app="camera",.action="prepare_cam"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(!r.ok && sh->active_app == MP_APP_REMOTE);
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION,.app="focus",.action="bad"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(!r.ok && sh->bg.noise_playing && sh->bg.pomo_phase == MP_POMO_FOCUS);
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION,.app="light",.action="light_on",.arg_int=80};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && sh->active_app == MP_APP_LIGHT);
    mp_shell_pointer(sh, true, 194, 471, 1000);
    mp_shell_pointer(sh, false, 310, 470, 1100);
    assert(sh->active_app == MP_APP_REMOTE);
    cmd = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_APP_ACTION,.app="light",.action="light_off"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && sh->active_app == MP_APP_REMOTE);
    mp_shell_on_voice_event(sh, 4, "", 1130);
    mp_shell_on_voice_event(sh, 7, "测试", 1134);
    assert(sh->voice_overlay_open && sh->sensors.voice_status == 4);
    mp_shell_tick(sh, 1150, 33);
    assert(!mp_audio_is_noise_on(&sh->audio) && sh->bg.noise_playing);
    mp_shell_go_home(sh);
    assert(sh->voice_overlay_open);
    mp_shell_on_voice_event(sh, 8, "% self.reminder.get_due...", 1152);
    assert(!strstr(sh->sensors.last_ai_text, "self.") && sh->sensors.last_ai_text[0]);
    mp_shell_on_voice_event(sh, 8, " % pocket.app_action...", 1154);
    assert(!strstr(sh->sensors.last_ai_text, "pocket.") && sh->sensors.last_ai_text[0]);
    mp_shell_on_voice_event(sh, 8, "% query_stock...", 1155);
    assert(sh->sensors.last_ai_text[0] && !strstr(sh->sensors.last_ai_text, "query_stock"));
    mp_shell_on_voice_event(sh, 8, "Battery 65%", 1156);
    assert(!strcmp(sh->sensors.last_ai_text, "Battery 65%"));
    mp_shell_on_voice_event(sh, 6, "", 1160);
    mp_shell_on_voice_event(sh, 8, "好的", 1161);
    assert(sh->sensors.voice_status == 6 && !strcmp(sh->sensors.last_ai_text, "好的"));
    assert(mp_voice_caption_y(sh) == 70);
    mp_shell_pointer(sh, true, 232, 110, 1163);
    mp_shell_pointer(sh, true, 232, 350, 1165);
    mp_shell_pointer(sh, false, 232, 350, 1167);
    assert(mp_voice_caption_y(sh) == 310 && !sh->voice_expanded);
    tap_at(sh, 402, 355, 1170);
    mp_shell_on_voice_event(sh, 8, "late", 1200);
    mp_shell_tick(sh, 1220, 33);
    assert(!sh->voice_overlay_open && mp_audio_is_noise_on(&sh->audio));
    assert(sh->voice_cancelled);
    mp_shell_prompt_accepted(sh);
    mp_shell_on_voice_event(sh, 7, "查当前股价", 1230);
    mp_shell_on_voice_event(sh, 8, "新回答", 1240);
    assert(sh->voice_overlay_open && !strcmp(sh->sensors.last_ai_text,"新回答"));
    mp_voice_end(sh);
    mp_shell_on_voice_event(sh, 8, "late", 1250);
    assert(!sh->voice_overlay_open);

    mp_shell_open_app(sh, MP_APP_ARCADE, 2);
    mp_shell_tick(sh, 1310, 33);
    mp_shell_go_home(sh);
    assert(sh->sessions[MP_APP_ARCADE].state && sh->session_bytes <= 96 * 1024);
    mp_shell_resume_app(sh, MP_APP_ARCADE);
    assert(sh->app_paused && sh->ctx.initial_tab == 2);
    mp_switcher_show(sh);
    mp_shell_pointer(sh, true, 200, 216, 1370);
    mp_shell_pointer(sh, false, 205, 87, 1410);
    assert(sh->switcher_open && !sh->sessions[MP_APP_ARCADE].state && sh->bg.noise_playing);
    while (sh->recent_count) mp_session_forget(sh, sh->recent_apps[0]);
    assert(mp_layout_remove(&st, MP_APP_CAMERA));
    tap_at(sh, 330, 40, 1430);
    assert(sh->removed_view && !sh->recent_count);
    tap_at(sh, 230, 209, 1480);
    assert(sh->active_app == MP_APP_CAMERA && mp_layout_hidden(&st, MP_APP_CAMERA));
    mp_shell_render(sh, &fb);
    assert(!sh->sessions[MP_APP_CAMERA].preview);
    mp_shell_go_home(sh);
    mp_switcher_show(sh);
    tap_at(sh, 320, 40, 1550);
    tap_at(sh, 232, 415, 1590);
    assert(!mp_layout_hidden(&st, MP_APP_CAMERA) && st.home_quick[1] == MP_APP_CAMERA);

    for (int i = 0; i < 3 * MP_APP_LIMIT; ++i) {
        mp_app_id_t id = (mp_app_id_t)(i % MP_APP_LIMIT);
        if (!mp_app_get(id)) continue;
        mp_shell_open_app(sh, id, 0);
        mp_shell_tick(sh, 1700 + i * 100, 33);
        mp_shell_render(sh, &fb);
        mp_shell_go_home(sh);
        mp_shell_resume_app(sh, id);
        mp_shell_tick(sh, 1750 + i * 100, 33);
        mp_shell_render(sh, &fb);
        mp_shell_go_home(sh);
        assert(sh->recent_count <= 6 && sh->session_bytes <= 96 * 1024);
    }
    mp_shell_deinit(sh);
    mp_hw_deinit();
    free(sh);
    free(px);
    printf("[PASS] multitasking: 36 apps x 3 cycles, cards, tasks, restore, voice, MCP\n");
}

static void test_christmas_easter_egg(void)
{
    mp_sensors_t probe = {0};
    assert(!mp_is_christmas(NULL));
    assert(!mp_is_christmas(&probe));
    probe.month = 11; probe.day = 25; assert(!mp_is_christmas(&probe));
    probe.month = 12; probe.day = 17; assert(!mp_is_christmas(&probe));
    probe.month = 12; probe.day = 24; assert(!mp_is_christmas(&probe));
    probe.month = 12; probe.day = 26; assert(!mp_is_christmas(&probe));
    probe.month = 12; probe.day = 25; assert(mp_is_christmas(&probe));

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    size_t npx = (size_t)MP_LCD_W * (size_t)MP_LCD_H;
    uint16_t *px = (uint16_t *)calloc(npx, sizeof(uint16_t));
    uint16_t *ref = (uint16_t *)calloc(npx, sizeof(uint16_t));
    assert(sh && px && ref);
    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);
    mp_shell_init(sh, &st, NULL);
    sh->sensors.year = 2026;
    sh->sensors.month = 12;
    sh->sensors.day = 24;
    sh->sensors.hour = 10;
    sh->sensors.minute = 9;
    sh->sensors.second = 36;
    mp_shell_go_home(sh);
    mp_shell_tick(sh, 1000u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    /* Non-Christmas idle tick within same second must stay clean (0 extra redraws). */
    sh->dirty = false;
    mp_shell_tick(sh, 1033u, 33u);
    assert(!sh->dirty);

    /* Switch to Dec 25: Santa hats + animated falling snow on Home. */
    sh->sensors.day = 25;
    mp_shell_tick(sh, 1066u, 33u);
    assert(sh->dirty);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Sample upper-right crown region of center Home dock medallion (cx=240, cy=350, r=59). */
    int red_px = 0;
    for (int y = 276; y <= 298; ++y) {
        for (int x = 246; x <= 298; ++x) {
            uint16_t c = px[(size_t)y * MP_LCD_W + (size_t)x];
            uint32_t r = (c >> 11) & 0x1Fu, g = (c >> 5) & 0x3Fu, b = c & 0x1Fu;
            if (r >= 20u && g <= 18u && b <= 10u) red_px++;
        }
    }
    assert(red_px > 40);

    memcpy(ref, px, npx * sizeof(uint16_t));
    /* Hero card top-edge snow cap (y=61..65 along x=100..380) renders bright white pixels. */
    int snow_px = 0;
    for (int x = 100; x <= 380; x += 2) {
        uint16_t c = px[63u * MP_LCD_W + (size_t)x];
        if (((c >> 11) & 0x1Fu) >= 24u && ((c >> 5) & 0x3Fu) >= 48u && (c & 0x1Fu) >= 24u) snow_px++;
    }
    assert(snow_px > 100);

    /* Shake on Home triggers 2.2s snow-globe burst and accelerates snow boost counter. */
    sh->sensors.imu_valid = true;
    sh->sensors.raw_ax_g = 2.6f;
    sh->sensors.raw_ay_g = 0.0f;
    sh->sensors.raw_az_g = 0.0f;
    sh->dirty = false;
    mp_shell_tick(sh, 1866u, 50u);
    assert(sh->dirty && sh->home_snow_burst_until_ms == 1866u + 2200u);
    uint32_t boost_after = sh->home_snow_boost_ms;
    assert(boost_after > 0u);
    sh->sensors.raw_ax_g = 0.0f;
    sh->sensors.raw_az_g = 1.0f;
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* After burst expires, boost_ms stops growing. */
    mp_shell_tick(sh, 4200u, 33u);
    uint32_t settled = sh->home_snow_boost_ms;
    mp_shell_tick(sh, 4233u, 33u);
    assert(sh->home_snow_boost_ms == settled);

    /* Tapping Hero card toggles away from the Christmas greeting to default status (mode 2). */
    memcpy(ref, px, npx * sizeof(uint16_t));
    sh->home_hero_mode = 2;
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    sh->home_hero_mode = 0;

    /* Desktop pages (incl. cube & supercar) and list view cache invalidation across Dec 24 -> 25. */
    for (int p = 0; p < mp_layout_pages(&st); ++p) {
        mp_shell_open_desktop(sh, p);
        mp_shell_render(sh, &fb);
    }
    st.desktop_list_mode = 1;
    sh->sensors.day = 24;
    mp_shell_tick(sh, 2000u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    sh->sensors.day = 25;
    mp_shell_tick(sh, 2033u, 33u);
    assert(!sh->last_fb_clean && sh->dirty);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);

    mp_shell_deinit(sh);
    free(ref);
    free(px);
    free(sh);
    printf("[PASS] christmas_easter_egg\n");
}

static unsigned s_xz_wifi_opens = 0u;
static void xz_test_open_wifi(mp_ctx_t *ctx)
{
    (void)ctx;
    ++s_xz_wifi_opens;
}

static void test_xiaozhi_binding_qr_and_no_wifi_clutter(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    size_t npx = (size_t)MP_LCD_W * (size_t)MP_LCD_H;
    uint16_t *px = (uint16_t *)calloc(npx, sizeof(uint16_t));
    uint16_t *ref = (uint16_t *)calloc(npx, sizeof(uint16_t));
    assert(sh && px && ref);
    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);
    mp_shell_init(sh, &st, NULL);
    s_xz_wifi_opens = 0u;
    sh->ctx.open_wifi_setup = xz_test_open_wifi;

    /* 1. URL resolution: default official console URL + custom https:// override */
    char url[96];
    mp_ui_xiaozhi_bind_url(NULL, url, sizeof(url));
    assert(strcmp(url, "https://xiaozhi.me/console/agents") == 0);
    mp_ui_xiaozhi_bind_url("xiaozhi.me\n169355", url, sizeof(url));
    assert(strcmp(url, "https://xiaozhi.me/console/agents") == 0);
    mp_ui_xiaozhi_bind_url("Visit https://custom.example/bind now", url, sizeof(url));
    assert(strcmp(url, "https://custom.example/bind") == 0);
    mp_ui_xiaozhi_bind_url("请访问https://xiaozhi.me/console，输入验证码", url, sizeof(url));
    assert(strcmp(url, "https://xiaozhi.me/console") == 0);
    mp_ui_xiaozhi_bind_url("Open (https://xiaozhi.me/bind).", url, sizeof(url));
    assert(strcmp(url, "https://xiaozhi.me/bind") == 0);

    /* 2. Online + BIND_REQUIRED renders real high-contrast QR inline (both white + dark modules) */
    sh->sensors.wifi_online = true;
    sh->sensors.xiaozhi_ready = false;
    sh->sensors.xiaozhi_binding_state = MP_XZ_BIND_REQUIRED;
    snprintf(sh->sensors.xiaozhi_activation_code, sizeof(sh->sensors.xiaozhi_activation_code), "169355");
    sh->sensors.xiaozhi_status_msg[0] = '\0';
    mp_shell_open_app(sh, MP_APP_XIAOZHI, 0);
    mp_shell_render(sh, &fb);
    int qr_white = 0, qr_dark = 0;
    for (int y = 94; y < 246; ++y) {
        for (int x = 48; x < 200; ++x) {
            uint16_t c = px[(size_t)y * MP_LCD_W + (size_t)x];
            if (c == MP_C_WHITE) ++qr_white;
            else if (c == MP_C_BG) ++qr_dark;
        }
    }
    assert(qr_white > 2000 && qr_dark > 2000);

    /* 3. Tapping top-right header or bottom area must NOT invoke open_wifi_setup */
    mp_shell_pointer(sh, true, 410, 30, 1000u);
    mp_shell_pointer(sh, false, 410, 30, 1050u);
    mp_shell_pointer(sh, true, 240, 360, 1100u);
    mp_shell_pointer(sh, false, 240, 360, 1150u);
    assert(s_xz_wifi_opens == 0u);

    /* 4. Tapping QR plate zooms to full-screen 264x264 QR; tapping again exits zoom */
    memcpy(ref, px, npx * sizeof(uint16_t));
    mp_shell_pointer(sh, true, 124, 170, 1200u);
    mp_shell_pointer(sh, false, 124, 170, 1250u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    int zoom_white = 0, zoom_dark = 0;
    for (int y = 90; y < 320; ++y) {
        for (int x = 124; x < 354; ++x) {
            uint16_t c = px[(size_t)y * MP_LCD_W + (size_t)x];
            if (c == MP_C_WHITE) ++zoom_white;
            else if (c == MP_C_BG) ++zoom_dark;
        }
    }
    assert(zoom_white > 8000 && zoom_dark > 8000);
    mp_shell_pointer(sh, true, 240, 240, 1300u);
    mp_shell_pointer(sh, false, 240, 240, 1350u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) == 0);

    /* 5. Settings -> AI XiaoZhi renders inline QR and tapping opens zoomed QR cleanly */
    mp_shell_open_settings(sh, MP_SET_PAGE_XIAOZHI);
    mp_shell_render(sh, &fb);
    int set_white = 0, set_dark = 0;
    for (int y = 124; y < 252; ++y) {
        for (int x = 40; x < 168; ++x) {
            uint16_t c = px[(size_t)y * MP_LCD_W + (size_t)x];
            if (c == MP_C_WHITE) ++set_white;
            else if (c == MP_C_BG) ++set_dark;
        }
    }
    assert(set_white > 1200 && set_dark > 1200);
    mp_shell_pointer(sh, true, 240, 410, 1400u);
    mp_shell_pointer(sh, false, 240, 410, 1450u);
    assert(!sh->settings_open && sh->active_app == MP_APP_XIAOZHI);

    /* 6. Control Center XiaoZhi bind pill opens XiaoZhi app directly */
    mp_shell_go_home(sh);
    mp_shell_set_cc(sh, true);
    mp_cc_tap(sh, 230, 32);
    assert(!sh->cc_open && sh->active_app == MP_APP_XIAOZHI);

    /* 7. Offline state still allows Connect Wi-Fi when genuinely disconnected */
    sh->sensors.wifi_online = false;
    sh->sensors.xiaozhi_binding_state = MP_XZ_BIND_WAITING_WIFI;
    sh->sensors.xiaozhi_activation_code[0] = '\0';
    mp_shell_open_app(sh, MP_APP_XIAOZHI, 0);
    mp_shell_pointer(sh, true, 240, 340, 1500u);
    mp_shell_pointer(sh, false, 240, 340, 1550u);
    assert(s_xz_wifi_opens == 1u);

    mp_shell_deinit(sh);
    free(ref);
    free(px);
    free(sh);
    printf("[PASS] xiaozhi_binding_qr_and_no_wifi_clutter\n");
}

static char s_w4_last_toast[96];
static unsigned s_w4_haptics;
static unsigned s_w4_vol_calls;

static void w4_toast_hook(mp_ctx_t *ctx, const char *msg)
{
    (void)ctx;
    snprintf(s_w4_last_toast, sizeof(s_w4_last_toast), "%s", msg ? msg : "");
}

static void w4_haptic_hook(mp_ctx_t *ctx, mp_haptic_t pat)
{
    (void)ctx;
    (void)pat;
    ++s_w4_haptics;
}

static void w4_vol_hook(mp_ctx_t *ctx, uint8_t pct)
{
    (void)ctx;
    (void)pct;
    ++s_w4_vol_calls;
}

static void test_w4_bugfixes_and_upgrades(void)
{
    /* Arena & capability flag checks */
    for (int i = 0; i < MP_APP_LIMIT; ++i) {
        const mp_app_desc_t *d = mp_app_get((mp_app_id_t)i);
        if (!d) continue;
        assert(d->state_size <= MP_APP_STATE_ARENA_BYTES);
    }
    assert((mp_app_get(MP_APP_SILK)->flags & MP_APP_FLAG_PINCH) != 0u);
    assert((mp_app_get(MP_APP_SCORE)->flags & MP_APP_FLAG_PINCH) != 0u);
    assert(mp_app_get(MP_APP_PLANT)->on_back != NULL);
    assert(mp_app_get(MP_APP_XIAOZHI)->on_back != NULL);

    mp_store_t store;
    mp_store_defaults(&store);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(*sh));
    size_t npx = (size_t)MP_LCD_W * (size_t)MP_LCD_H;
    uint16_t *px = (uint16_t *)calloc(npx, sizeof(uint16_t));
    uint16_t *ref = (uint16_t *)calloc(npx, sizeof(uint16_t));
    assert(sh && px && ref && mp_shell_init(sh, &store, NULL));
    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);

    s_w4_last_toast[0] = '\0';
    s_w4_haptics = 0u;
    s_w4_vol_calls = 0u;
    sh->ctx.toast = w4_toast_hook;
    sh->ctx.haptic = w4_haptic_hook;
    sh->ctx.set_volume = w4_vol_hook;

    uint32_t t = 10000u;

    /* A1 + A2: NetEase volume drag must NOT trigger track-skip swipe, and list drag coasts without ±180 jump */
    mp_netease_net_init(&sh->audio);
    mp_netease_net_sim_set_login(true, "Tester");
    mp_shell_open_app(sh, MP_ID_NETEASE, 0u);
    mp_shell_render(sh, &fb);
    /* Tap top-right speaker icon (436, 38) to open volume rail */
    mp_shell_pointer(sh, true, 436, 38, t += 400u);
    mp_shell_pointer(sh, false, 436, 38, t += 30u);
    /* Horizontal drag across volume rail (y=376) that emits UP + SWIPE_RIGHT */
    s_w4_vol_calls = 0u;
    mp_shell_pointer(sh, true, 80, 376, t += 400u);
    for (int x = 100; x <= 380; x += 28) {
        mp_shell_pointer(sh, true, (int16_t)x, 376, t += 20u);
    }
    mp_shell_pointer(sh, false, 380, 376, t += 20u);
    assert(s_w4_vol_calls > 0u && store.volume_pct >= 80u);
    mp_shell_render(sh, &fb);

    /* Open list tab (bottom-right list icon 436, 432) and drag vertically */
    mp_shell_pointer(sh, true, 436, 432, t += 400u);
    mp_shell_pointer(sh, false, 436, 432, t += 30u);
    mp_shell_pointer(sh, true, 240, 340, t += 400u);
    mp_shell_pointer(sh, true, 240, 280, t += 20u);
    mp_shell_pointer(sh, true, 240, 220, t += 20u);
    mp_shell_pointer(sh, false, 240, 220, t += 20u);
    mp_shell_tick(sh, t += 20u, 20u);
    mp_shell_render(sh, &fb);
    mp_netease_net_logout();

    /* A3: Light mode 2 (Ambient) horizontal hue drag must NOT switch scene & reset hue on release */
    mp_shell_open_app(sh, MP_APP_LIGHT, 2u);
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    mp_shell_pointer(sh, true, 120, 220, t += 400u);
    for (int x = 140; x <= 340; x += 25) {
        mp_shell_pointer(sh, true, (int16_t)x, 220, t += 20u);
    }
    mp_shell_pointer(sh, false, 340, 220, t += 20u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);

    /* A5: XiaoZhi on_back closes qr_zoom instead of exiting to Home */
    sh->sensors.wifi_online = true;
    sh->sensors.xiaozhi_ready = false;
    sh->sensors.xiaozhi_binding_state = MP_XZ_BIND_REQUIRED;
    snprintf(sh->sensors.xiaozhi_activation_code, sizeof(sh->sensors.xiaozhi_activation_code), "654321");
    mp_shell_open_app(sh, MP_APP_XIAOZHI, MP_XZ_TAB_BIND_QR);
    assert(sh->active_desc->on_back(&sh->ctx, sh->app_arena));
    assert(!sh->active_desc->on_back(&sh->ctx, sh->app_arena));

    /* A6: Undercover Web mode voting shows helpful toast on seat tap and no dead press highlight */
    mp_shell_open_app(sh, MP_ID_UNDERCOVER, 0u);
    {
        uc_state_t *uc = (uc_state_t *)sh->app_arena;
        uc->mode = UC_MODE_WEB;
        uc_game_reset(&uc->g, 123u);
        uc_game_add_player(&uc->g, "A", NULL, false);
        uc_game_add_player(&uc->g, "B", NULL, false);
        uc_game_add_player(&uc->g, "C", NULL, false);
        assert(uc_game_start(&uc->g, 1u, false, 0u, 30u));
        uc_game_begin_vote(&uc->g);
        mp_box_t s0 = UC_BOX_SEAT(0);
        int16_t sx = (int16_t)(s0.x + s0.w / 2);
        int16_t sy = (int16_t)(s0.y + s0.h / 2);
        s_w4_last_toast[0] = '\0';
        mp_shell_pointer(sh, true, sx, sy, t += 400u);
        assert(uc->pressed_id == UC_HIT_NONE);
        mp_shell_pointer(sh, false, sx, sy, t += 30u);
        assert(strcmp(s_w4_last_toast, "请在手机网页端投票") == 0);
        sh->ctx.lang_en = true;
        s_w4_last_toast[0] = '\0';
        mp_shell_pointer(sh, true, sx, sy, t += 400u);
        assert(uc->pressed_id == UC_HIT_NONE);
        mp_shell_pointer(sh, false, sx, sy, t += 30u);
        assert(strcmp(s_w4_last_toast, "Vote on phone webpage") == 0);
        sh->ctx.lang_en = false;
        mp_shell_render(sh, &fb);
    }

    /* B1: Market parser populates pt_labels for both intraday and 30D daily K-line, plus chart scrub & 1D/30D toggle */
    static const char k_min_json[] =
        "{\"code\":0,\"data\":{\"sh688018\":{\"data\":{\"date\":\"20261211\","
        "\"data\":[\"0930 144.60 100 100\",\"1030 147.20 100 100\",\"1330 150.10 100 100\",\"1500 152.50 100 100\"]}}}}";
    static const char k_day_json[] =
        "{\"code\":0,\"data\":{\"sh688018\":{\"day\":["
        "[\"2026-11-20\",\"140.0\",\"142.5\",\"144.0\",\"139.0\",\"1000\"],"
        "[\"2026-11-21\",\"142.5\",\"146.0\",\"147.0\",\"141.0\",\"1000\"],"
        "[\"2026-11-24\",\"146.0\",\"152.5\",\"153.5\",\"145.0\",\"1000\"]]}}}";
    mp_mkt_curve_t c_min, c_day;
    memset(&c_min, 0, sizeof(c_min));
    memset(&c_day, 0, sizeof(c_day));
    assert(mp_market_parse_curve_body(k_min_json, strlen(k_min_json), &c_min));
    assert(c_min.kind == MP_MKT_CURVE_INTRADAY && c_min.count == 4u);
    assert(strcmp(c_min.pt_labels[0], "09:30") == 0 && strcmp(c_min.pt_labels[3], "15:00") == 0);
    assert(mp_market_parse_curve_body(k_day_json, strlen(k_day_json), &c_day));
    assert(c_day.kind == MP_MKT_CURVE_DAILY && c_day.count == 3u);
    assert(strcmp(c_day.pt_labels[0], "11-20") == 0 && strcmp(c_day.pt_labels[2], "11-24") == 0);

    mp_shell_open_app(sh, MP_APP_STREAK, 0u);
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    /* Tap 30D segment on chart header pill (x=420, y=178) */
    mp_shell_pointer(sh, true, 420, 178, t += 400u);
    mp_shell_pointer(sh, false, 420, 178, t += 30u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Tap 1D segment to switch back */
    mp_shell_pointer(sh, true, 345, 178, t += 400u);
    mp_shell_pointer(sh, false, 345, 178, t += 30u);
    mp_shell_render(sh, &fb);

    /* B2: Flight Radar pinch zoom, single-finger pan + recenter + altitude filter */
    mp_shell_open_app(sh, MP_APP_SILK, 0u);
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    assert(mp_shell_pinch(sh, MP_INP_PINCH_BEGIN, 65536u, t += 50u));
    assert(mp_shell_pinch(sh, MP_INP_PINCH_UPDATE, 32768u, t += 50u)); /* 0.5x scale -> ~60NM */
    assert(mp_shell_pinch(sh, MP_INP_PINCH_END, 32768u, t += 50u));
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);

    /* Single-finger pan on radar scope -> shows Recenter button, debounced fetch after 600ms */
    memcpy(ref, px, npx * sizeof(uint16_t));
    mp_shell_pointer(sh, true, 240, 214, t += 400u);
    mp_shell_pointer(sh, true, 290, 244, t += 30u);
    mp_shell_pointer(sh, true, 320, 260, t += 30u);
    mp_shell_pointer(sh, false, 320, 260, t += 30u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    for (int k = 0; k < 15; ++k) mp_shell_tick(sh, t += 50u, 50u);
    /* Tap Recenter button (420, 352) */
    mp_shell_pointer(sh, true, 420, 352, t += 400u);
    mp_shell_pointer(sh, false, 420, 352, t += 30u);
    /* Cycle altitude filter pill (55, 67) */
    mp_shell_pointer(sh, true, 55, 67, t += 400u);
    mp_shell_pointer(sh, false, 55, 67, t += 30u);
    mp_shell_render(sh, &fb);

    /* B3: World Clock 24h Braun Time-Travel Scrubber + preserved-frame dirty diff + reset pill */
    sh->sensors.time_synced = true;
    sh->sensors.hour = 10u;
    sh->sensors.minute = 9u;
    sh->sensors.second = 0u;
    mp_shell_open_app(sh, MP_APP_CLOCK, 3u);
    mp_canvas_clear_dirty(&fb);
    mp_shell_render(sh, &fb);
    assert(fb.dirty_valid && !fb.no_change);
    memcpy(ref, px, npx * sizeof(uint16_t));
    /* Idle second frame must stay no_change */
    mp_canvas_clear_dirty(&fb);
    mp_shell_render(sh, &fb);
    assert(fb.no_change && !fb.dirty_valid);
    /* Scrub horizontally along ruler to +4.5h -> must dirty & redraw with orange reset pill */
    unsigned h_before = s_w4_haptics;
    mp_shell_pointer(sh, true, 240, 404, t += 400u);
    mp_shell_pointer(sh, true, 318, 404, t += 30u);
    mp_shell_pointer(sh, false, 318, 404, t += 30u);
    assert(s_w4_haptics > h_before);
    mp_canvas_clear_dirty(&fb);
    mp_shell_render(sh, &fb);
    assert(fb.dirty_valid && !fb.no_change && memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Tap orange reset pill (380, 372) -> returns exactly to live frame */
    mp_shell_pointer(sh, true, 380, 372, t += 400u);
    mp_shell_pointer(sh, false, 380, 372, t += 30u);
    mp_canvas_clear_dirty(&fb);
    mp_shell_render(sh, &fb);
    assert(fb.dirty_valid && memcmp(ref, px, npx * sizeof(uint16_t)) == 0);

    /* B4: Level reference Hold/Compare + Dual-BMM150 Magnetic Probe (tare, vector, N/S, Geiger, 3-axis scope) */
    sh->sensors.imu_valid = true;
    sh->sensors.pitch_deg = 4.0f;
    sh->sensors.roll_deg = -3.0f;
    sh->sensors.mag_valid = true;
    sh->sensors.mag0_valid = true;
    sh->sensors.mag1_valid = true;
    sh->sensors.mag_valid_axes = 0x3Fu;
    sh->sensors.mag_overflow_axes = 0x00u;
    sh->sensors.mag0_x_ut = 312.0f;
    sh->sensors.mag0_y_ut = -184.0f;
    sh->sensors.mag0_z_ut = 420.0f;
    sh->sensors.mag1_x_ut = -295.0f;
    sh->sensors.mag1_y_ut = 176.0f;
    sh->sensors.mag1_z_ut = 395.0f;
    mp_shell_open_app(sh, MP_APP_LEVEL, 0u);
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    /* Tap dial center (240, 216) -> freeze ghost reference bubble */
    mp_shell_pointer(sh, true, 240, 216, t += 400u);
    mp_shell_pointer(sh, false, 240, 216, t += 30u);
    sh->sensors.pitch_deg = 9.0f;
    sh->sensors.roll_deg = 2.0f;
    mp_shell_tick(sh, t += 50u, 50u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Tap center again -> release reference */
    mp_shell_pointer(sh, true, 240, 216, t += 400u);
    mp_shell_pointer(sh, false, 240, 216, t += 30u);

    /* Switch to Dual-BMM150 Magnetic Probe tab: simulate 1 axis permanently clipped by
     * chassis magnet at baseline (m1 Z overflow = 0x20), verify auto-tare masks it cleanly
     * without false Geiger ticks, then verify external magnet near Right sensor triggers ticks! */
    sh->sensors.mag_valid_axes = 0x1Fu;
    sh->sensors.mag_overflow_axes = 0x20u;
    mp_shell_open_app(sh, MP_APP_LEVEL, 1u);
    h_before = s_w4_haptics;
    for (int i = 0; i < 12; ++i) mp_shell_tick(sh, t += 40u, 40u);
    assert(s_w4_haptics == h_before); /* ZERO false Geiger ticks on static chassis overflow! */
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    /* Bring external N-pole magnet near Right sensor (m1) -> vector + right arc + Geiger tick */
    sh->sensors.mag0_x_ut = 352.0f;
    sh->sensors.mag0_y_ut = -164.0f;
    sh->sensors.mag0_z_ut = 460.0f;
    sh->sensors.mag1_x_ut = -115.0f;
    sh->sensors.mag1_y_ut = 256.0f;
    for (int i = 0; i < 6; ++i) mp_shell_tick(sh, t += 80u, 80u);
    assert(s_w4_haptics > h_before);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Tap bottom telemetry strip -> toggle 6-axis dual oscilloscope */
    memcpy(ref, px, npx * sizeof(uint16_t));
    mp_shell_pointer(sh, true, 160, 404, t += 400u);
    mp_shell_pointer(sh, false, 160, 404, t += 30u);
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Tap Geiger pill (y=338) -> mute clicker, then top-right Tare -> re-zero */
    mp_shell_pointer(sh, true, 405, 338, t += 400u);
    mp_shell_pointer(sh, false, 405, 338, t += 30u);
    mp_shell_pointer(sh, true, 420, 28, t += 400u);
    mp_shell_pointer(sh, false, 420, 28, t += 30u);
    for (int i = 0; i < 8; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);

    /* V4 -> V5 store migration check (preserves V4 data & initializes 6 Mag ID slots) */
    {
        mp_store_t v4_src, v5_dst;
        mp_store_defaults(&v4_src);
        v4_src.version = 4u;
        v4_src.size = (uint16_t)offsetof(mp_store_t, mag_tags);
        v4_src.lang_en = 1u;
        v4_src.home_quick[1] = MP_APP_LEVEL;
        assert(!mp_store_import_v4(&v5_dst, &v4_src, offsetof(mp_store_t, mag_tags) - 1u));
        assert(mp_store_import_v4(&v5_dst, &v4_src, offsetof(mp_store_t, mag_tags)));
        assert(v5_dst.version == MP_STORE_VERSION && v5_dst.lang_en == 1u);
        assert(v5_dst.home_quick[1] == MP_APP_LEVEL && v5_dst.mag_tags[0].valid == 0u);
        assert(v5_dst.mag_tags[2].icon_id == 2u);
    }

    /* Tab 2: 6-Axis Magnetic Fingerprint Calibration & Real-Time Recognition (Mag ID) */
    sh->sensors.mag_valid_axes = 0x1Fu;
    sh->sensors.mag_overflow_axes = 0x20u;
    sh->sensors.mag0_x_ut = 312.0f;
    sh->sensors.mag0_y_ut = -184.0f;
    sh->sensors.mag0_z_ut = 420.0f;
    sh->sensors.mag1_x_ut = -295.0f;
    sh->sensors.mag1_y_ut = 176.0f;
    sh->sensors.mag1_z_ut = 395.0f;
    mp_shell_open_app(sh, MP_APP_LEVEL, 2u);
    for (int i = 0; i < 10; ++i) mp_shell_tick(sh, t += 33u, 33u);
    /* Tap Learn at quiet baseline (0 uT) -> must refuse */
    mp_shell_pointer(sh, true, 110, 398, t += 400u);
    mp_shell_pointer(sh, false, 110, 398, t += 30u);
    for (int i = 0; i < 4; ++i) mp_shell_tick(sh, t += 33u, 33u);
    assert(sh->store->mag_tags[0].valid == 0u);
    /* Hold Object A near Left sensor -> Learn into Slot 0 (Dock) */
    sh->sensors.mag0_x_ut = 312.0f + 180.0f;
    sh->sensors.mag0_y_ut = -184.0f - 40.0f;
    sh->sensors.mag0_z_ut = 420.0f + 120.0f;
    sh->sensors.mag1_x_ut = -295.0f + 20.0f;
    sh->sensors.mag1_y_ut = 176.0f + 15.0f;
    for (int i = 0; i < 6; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_pointer(sh, true, 110, 398, t += 400u);
    mp_shell_pointer(sh, false, 110, 398, t += 30u);
    for (int i = 0; i < 12; ++i) mp_shell_tick(sh, t += 33u, 33u);
    assert(sh->store->mag_tags[0].valid == 1u && sh->store->mag_tags[0].mask == 0x1Fu);
    /* Select Slot 1 -> hold Object B near Right sensor -> Learn into Slot 1 (Phone) */
    mp_shell_pointer(sh, true, 350, 215, t += 400u);
    mp_shell_pointer(sh, false, 350, 215, t += 30u);
    sh->sensors.mag0_x_ut = 312.0f - 15.0f;
    sh->sensors.mag0_y_ut = -184.0f + 10.0f;
    sh->sensors.mag0_z_ut = 420.0f - 20.0f;
    sh->sensors.mag1_x_ut = -295.0f - 220.0f;
    sh->sensors.mag1_y_ut = 176.0f + 165.0f;
    for (int i = 0; i < 6; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_pointer(sh, true, 110, 398, t += 400u);
    mp_shell_pointer(sh, false, 110, 398, t += 30u);
    for (int i = 0; i < 12; ++i) mp_shell_tick(sh, t += 33u, 33u);
    assert(sh->store->mag_tags[1].valid == 1u && sh->store->mag_tags[1].mask == 0x1Fu);
    /* Return to empty air -> zero match */
    sh->sensors.mag0_x_ut = 312.0f;
    sh->sensors.mag0_y_ut = -184.0f;
    sh->sensors.mag0_z_ut = 420.0f;
    sh->sensors.mag1_x_ut = -295.0f;
    sh->sensors.mag1_y_ut = 176.0f;
    for (int i = 0; i < 10; ++i) mp_shell_tick(sh, t += 33u, 33u);
    {
        char mcp_buf[192] = {0};
        assert(sh->active_desc->on_mcp_cmd(&sh->ctx, sh->app_arena, "status", 0, NULL, mcp_buf, sizeof(mcp_buf)));
        assert(strstr(mcp_buf, "\"match\":-1") != NULL);
    }
    /* Re-approach Object A at 85% distance -> recognizes Slot 0 automatically! */
    sh->sensors.mag0_x_ut = 312.0f + 153.0f;
    sh->sensors.mag0_y_ut = -184.0f - 34.0f;
    sh->sensors.mag0_z_ut = 420.0f + 102.0f;
    sh->sensors.mag1_x_ut = -295.0f + 17.0f;
    sh->sensors.mag1_y_ut = 176.0f + 13.0f;
    for (int i = 0; i < 12; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    {
        char mcp_buf[192] = {0};
        assert(sh->active_desc->on_mcp_cmd(&sh->ctx, sh->app_arena, "status", 0, NULL, mcp_buf, sizeof(mcp_buf)));
        assert(strstr(mcp_buf, "\"match\":0") != NULL);
        assert(sh->store->mag_tags[0].hits >= 1u);
    }
    /* Re-approach Object B at 90% distance -> switches recognition to Slot 1! */
    sh->sensors.mag0_x_ut = 312.0f - 14.0f;
    sh->sensors.mag0_y_ut = -184.0f + 9.0f;
    sh->sensors.mag0_z_ut = 420.0f - 18.0f;
    sh->sensors.mag1_x_ut = -295.0f - 198.0f;
    sh->sensors.mag1_y_ut = 176.0f + 148.0f;
    for (int i = 0; i < 12; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    {
        char mcp_buf[192] = {0};
        assert(sh->active_desc->on_mcp_cmd(&sh->ctx, sh->app_arena, "status", 0, NULL, mcp_buf, sizeof(mcp_buf)));
        assert(strstr(mcp_buf, "\"match\":1") != NULL);
        assert(sh->store->mag_tags[1].hits >= 1u);
    }
    /* Cycle Label + Clear Slot 1 */
    {
        uint8_t prev_icon = sh->store->mag_tags[1].icon_id;
        mp_shell_pointer(sh, true, 282, 398, t += 400u);
        mp_shell_pointer(sh, false, 282, 398, t += 30u);
        assert(sh->store->mag_tags[1].icon_id == (uint8_t)((prev_icon + 1u) % MP_MAG_ICON_COUNT));
        mp_shell_pointer(sh, true, 405, 398, t += 400u);
        mp_shell_pointer(sh, false, 405, 398, t += 30u);
        assert(sh->store->mag_tags[1].valid == 0u);
    }
    mp_shell_render(sh, &fb);

    /* B6: Signal Radar pinch zoom (4m <-> 25m) + RSSI sparkline + Spectrum strongest-AP bottom bar */
    mp_shell_open_app(sh, MP_APP_SCORE, 0u);
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    memcpy(ref, px, npx * sizeof(uint16_t));
    assert(mp_shell_pinch(sh, MP_INP_PINCH_BEGIN, 65536u, t += 50u));
    assert(mp_shell_pinch(sh, MP_INP_PINCH_UPDATE, 131072u, t += 50u)); /* 2x zoom -> 6m */
    assert(mp_shell_pinch(sh, MP_INP_PINCH_END, 131072u, t += 50u));
    mp_shell_render(sh, &fb);
    assert(memcmp(ref, px, npx * sizeof(uint16_t)) != 0);
    /* Switch to Spectrum tab & tap bottom strongest-AP bar */
    mp_shell_open_app(sh, MP_APP_SCORE, 1u);
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    mp_shell_pointer(sh, true, 240, 392, t += 400u);
    mp_shell_pointer(sh, false, 240, 392, t += 30u);
    mp_shell_render(sh, &fb);

    /* Vault <-> Echo Send-to-phone back-stack regression (no infinite ping-pong loop) */
    assert(mp_app_get(MP_APP_VAULT)->session_tab != NULL);
    {
        int16_t pcm[400];
        memset(pcm, 0, sizeof(pcm));
        assert(mp_storage_init());
        assert(mp_storage_echo_save(0, pcm, 400u));
    }
    sh->store->echo_slots[0].valid = 1u;
    sh->store->echo_slots[0].duration_ds = 25u;
    mp_shell_open_app(sh, MP_APP_VAULT, 0u);
    assert(sh->active_app == MP_APP_VAULT);
    sh->ctx.open_app(&sh->ctx, MP_APP_ECHO, 0u);
    assert(sh->active_app == MP_APP_ECHO);
    /* Open Send-to-phone for Echo slot 0 via Vault action tab (MP_VAULT_SEND_ECHO_BASE = 3) */
    sh->ctx.open_app(&sh->ctx, MP_APP_VAULT, 3u);
    assert(sh->active_app == MP_APP_VAULT);
    assert(mp_app_get(MP_APP_VAULT)->session_tab(sh->app_arena) == 1u);
    /* Done / back out of Send-to-phone -> returns to Echo, and Vault session tab is 1 (not 3!) */
    assert(sh->active_desc->on_back(&sh->ctx, sh->app_arena));
    assert(sh->active_app == MP_APP_ECHO);
    assert(sh->sessions[MP_APP_VAULT].tab == 1u);
    /* Now Back from Echo -> returns cleanly to Vault Echo tab (NOT back into Send-to-phone!) */
    mp_shell_go_back(sh);
    assert(sh->active_app == MP_APP_VAULT);
    assert(sh->ctx.initial_tab == 1u);
    /* One more Back -> leaves Vault cleanly (no loop!) */
    mp_shell_go_back(sh);
    assert(sh->view != MP_SHELL_APP);

    mp_shell_go_home(sh);
    mp_shell_deinit(sh);
    free(ref);
    free(px);
    free(sh);
    puts("[PASS] w4_bugfixes_and_upgrades (A1-A6 + B1-B6 regressions, pinch, scrub, on_back)");
}

int main(void)
{
    setenv("MP_MARKET_OFFLINE_TEST", "1", 0);
    /* Each run owns a fresh storage tree, including concurrent CTest jobs. */
    char nand_root[] = "/tmp/mp_ctest_nand_XXXXXX";
    assert(mkdtemp(nand_root));
    mp_storage_set_host_root(nand_root);
    test_font_masks();
    test_shared_labels();
    test_preserved_frames();
    test_store_roundtrip();
    test_registry_and_aliases();
    test_mcp_catalog_and_dispatch();
    test_dsp_yin_and_fft();
    test_bg_alert_game_protection();
    test_service_deadlines();
    test_layout_upgrade();
    test_return_paths();
    test_multitasking();
    test_shell_navigation_and_render();
    test_lunar_calendar_1901_2099();
    test_m2_apps_smoke();
    test_m3_apps_smoke();
    test_m4_octave_theory_and_apps();
    test_m5_games_and_all_36_apps();
    test_post_review_regressions();
    test_nand_persistence_and_transfer();
    test_imu_rotation_and_handheld_games();
    test_fortune_pack_and_all_5_modes();
    test_realtime_stock_market();
    test_stock_voice();
    test_app_gesture_sweep();
    test_christmas_easter_egg();
    test_xiaozhi_binding_qr_and_no_wifi_clutter();
    test_w4_bugfixes_and_upgrades();
    assert(mp_storage_init());
    mp_storage_wipe_pocket();
    mp_storage_deinit();
    const char *const dirs[] = {"/pocket/photos", "/pocket/echo", "/pocket", ""};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); ++i) {
        char dir[128];
        snprintf(dir, sizeof(dir), "%s%s", nand_root, dirs[i]);
        assert(rmdir(dir) == 0);
    }
    puts("ALL 36 APPS MOSAICO POCKET M1-M5 + NAND/TRANSFER + 4-WAY ROTATION + FORTUNE + REALTIME STOCKS PASSED!");
    return 0;
}
