// SPDX-License-Identifier: Apache-2.0
/**
 * Headless 480x480 RGB565 simulator for deterministic screenshot journeys.
 * Usage: mp_sim_headless <output_dir> [home|m1|all]
 */
#include "mp_hw_bridge.h"
#include "mp_shell.h"
#include "mp_storage_nand.h"
#include "mp_transfer_http.h"
#include "mp_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void save_ppm(const char *path, const uint16_t *rgb565, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "Failed to open %s\n", path);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    uint8_t row[480 * 3];
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t c = mp_rgb888_from_565(rgb565[y * w + x]);
            row[x * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            row[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            row[x * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
        fwrite(row, 1, (size_t)w * 3u, f);
    }
    fclose(f);
}

static void snap(mp_shell_t *sh, mp_canvas_t *fb, const char *dir, const char *name)
{
    mp_shell_render(sh, fb);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    save_ppm(path, fb->pixels, MP_LCD_W, MP_LCD_H);
}

#include "mp_gallery.h"

int main(int argc, char **argv)
{
    const char *out_dir = (argc >= 2) ? argv[1] : ".";
    const char *mode = (argc >= 3) ? argv[2] : "m1";

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    uint16_t *fb_px = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    if (!sh || !fb_px) return 1;

    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, MP_LCD_W, MP_LCD_H);
    mp_shell_init(sh, &st, NULL);
    bool media_preview = !strcmp(mode, "inspect") && argc == 5 &&
                         (!strcmp(argv[3], "vault") || !strcmp(argv[3], "echo"));
    /* The preview driver creates and removes this private temporary directory. */
    if (media_preview) {
        char root[128];
        if (snprintf(root, sizeof(root), "%s/%s", out_dir, argv[4]) >= (int)sizeof(root)) return 1;
        mp_storage_set_host_root(root);
    }
    mp_hw_init(sh);
    if (media_preview) {
        const uint16_t *frame;
        int w, h;
        int16_t pcm[16000] = {0};
        if (!mp_hw_camera_grab(&sh->ctx, &frame, &w, &h, NULL) ||
            !mp_storage_photo_import(frame, w, h, 0, NULL, 0) ||
            !mp_storage_echo_import(0, pcm, 16000)) return 1;
        mp_storage_echo_sync_store(&st);
    }
    mp_shell_set_camera_hooks(sh, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);
    mp_shell_set_system_hooks(sh, NULL, NULL, NULL, NULL, mp_hw_wifi_scan_start, mp_hw_wifi_scan_copy);
    /* Deterministic clock for crisp, reproducible renders (10:09:36) */
    sh->sensors.year = 2026;
    sh->sensors.month = 10;
    sh->sensors.day = 18;
    sh->sensors.weekday = 0;
    sh->sensors.hour = 10;
    sh->sensors.minute = 9;
    sh->sensors.second = 36;
    sh->sensors.battery_valid = true;
    sh->sensors.battery_pct = 86;
    sh->sensors.battery_mv = 4082;
    sh->sensors.battery_ma = -145;
    sh->sensors.battery_temp_c10 = 294;
    sh->sensors.pitch_deg = 2.4f;
    sh->sensors.roll_deg = -1.1f;
    sh->sensors.mag_heading_deg = 42.0f;
    sh->sensors.mag_field_ut = 48.2f;
    sh->sensors.mag_hinge_dz_ut = 6.5f;

    if (!strcmp(mode, "settings")) {
        static const struct { uint8_t page; int16_t scroll; const char *name; } cases[] = {
            {MP_SET_PAGE_ROOT, 0, "root"}, {MP_SET_PAGE_ROOT, 456, "system"},
            {MP_SET_PAGE_ROOT, 912, "pocket"}, {MP_SET_PAGE_WIFI, 0, "wifi"},
            {MP_SET_PAGE_TIMEZONE, 0, "timezone"}, {MP_SET_PAGE_TIMEZONE, 2320, "timezone-asia"},
            {MP_SET_PAGE_DISPLAY, 0, "display"}, {MP_SET_PAGE_DISPLAY, 332, "dial"},
            {MP_SET_PAGE_DISPLAY, 716, "rotation"}, {MP_SET_PAGE_RESET, 0, "reset"},
            {MP_SET_PAGE_IDEAS, 0, "ideas"}, {MP_SET_PAGE_SHARED, 0, "shared"},
            {MP_SET_PAGE_EDIT, 0, "editor"}, {MP_SET_PAGE_HELP, 0, "help"},
            {MP_SET_PAGE_VIBE, 0, "restart"}, {MP_SET_PAGE_PREFS, 0, "prefs"},
            {MP_SET_PAGE_HARDWARE, 118, "hardware"}, {MP_SET_PAGE_ABOUT, 170, "about"}
        };
        for (int en = 0; en < 2; ++en) {
            st.lang_en = sh->ctx.lang_en = en;
            for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
                char name[40];
                snprintf(name, sizeof(name), "%s-%s", cases[i].name, en ? "en" : "zh");
                mp_shell_open_settings(sh, cases[i].page);
                sh->settings_ui.scroll_y = cases[i].scroll;
                mp_shell_tick(sh, 3200u + (en * 20 + i) * 100u, 33);
                snap(sh, &fb, out_dir, name);
            }
        }
        goto finish;
    }
    if (!strcmp(mode, "inspect") && argc == 5) {
        const char *filter = argv[3];
        st.lang_en = sh->ctx.lang_en = !strcmp(argv[4], "en");
        if (!strcmp(filter, "gallery")) gallery(sh, &fb, out_dir, st.lang_en);
        else for (int id = 0; id < MP_APP_LIMIT; ++id) {
            const mp_app_desc_t *d = mp_app_get(id);
            if (!d || (strcmp(filter, "all") && strcmp(filter, d->slug))) continue;
            mp_shell_open_app(sh, id, 0);
            mp_shell_tick(sh, 3000u + id * 100, 33);
            mp_review_begin(d->slug);
            snap(sh, &fb, out_dir, d->slug);
            if (id == MP_APP_XIAOZHI && !strcmp(filter, "xiaozhi")) {
                sh->sensors.wifi_online = true;
                sh->sensors.xiaozhi_ready = false;
                sh->sensors.xiaozhi_binding_state = MP_XZ_BIND_REQUIRED;
                snprintf(sh->sensors.xiaozhi_activation_code, sizeof(sh->sensors.xiaozhi_activation_code), "169355");
                sh->sensors.xiaozhi_status_msg[0] = '\0';
                mp_shell_tick(sh, 4100u, 33u);
                mp_review_begin("xiaozhi-bind");
                snap(sh, &fb, out_dir, "xiaozhi-bind");
                /* Tap inline QR plate to inspect full-screen zoomed QR */
                mp_shell_pointer(sh, true, 124, 170, 4200u);
                mp_shell_pointer(sh, false, 124, 170, 4250u);
                mp_shell_tick(sh, 4300u, 33u);
                mp_review_begin("xiaozhi-zoom");
                snap(sh, &fb, out_dir, "xiaozhi-zoom");
                /* Also inspect Settings -> AI XiaoZhi bind card */
                mp_shell_open_settings(sh, MP_SET_PAGE_XIAOZHI);
                mp_shell_tick(sh, 4400u, 33u);
                mp_review_begin("settings-xiaozhi-bind");
                snap(sh, &fb, out_dir, "settings-xiaozhi-bind");
                mp_shell_close_settings(sh);
            }
            if (id == MP_APP_VAULT && !strcmp(filter, "vault")) {
                const struct { int x, y; const char *name; } steps[] = {
                    {405, 26, "vault-send"}, {-1, 0, "vault-receive"}, {34, 25, NULL},
                    {375, 446, "vault-echo"}, {405, 26, "vault-send-audio"},
                    {34, 25, NULL}, {110, 446, NULL},
                    {334, 26, "vault-more"}, {320, 98, "vault-wifi"}, {240, 315, "vault-qr"},
                    {-1, 0, "vault-joined"}, {135, 368, "vault-lan"},
                    {375, 70, "vault-ble"}
                };
                for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
                    uint32_t ms = 5000u + (uint32_t)i * 500;
                    if (steps[i].x < 0) mp_transfer_http_sim_peer(true);
                    else {
                        mp_shell_pointer(sh, true, steps[i].x, steps[i].y, ms);
                        mp_shell_pointer(sh, false, steps[i].x, steps[i].y, ms + 50);
                    }
                    mp_shell_tick(sh, ms + 100, 33);
                    if (!steps[i].name) continue;
                    mp_review_begin(steps[i].name);
                    snap(sh, &fb, out_dir, steps[i].name);
                }
            }
            mp_review_begin(NULL);
            mp_shell_go_home(sh);
        }
        goto finish;
    }
    if (!strcmp(mode, "xmas")) {
        sh->sensors.year = 2026;
        sh->sensors.month = 12;
        sh->sensors.day = 25;
        sh->sensors.weekday = 5;
        st.lang_en = sh->ctx.lang_en = 0;
        sh->home_regulator = false;
        mp_shell_go_home(sh);
        mp_shell_tick(sh, 1000u, 33u);
        snap(sh, &fb, out_dir, "xmas_home_t0");
        /* Simulate a snow-globe shake burst */
        sh->sensors.imu_valid = true;
        sh->sensors.raw_ax_g = 2.6f;
        sh->sensors.raw_ay_g = 0.0f;
        sh->sensors.raw_az_g = 0.0f;
        mp_shell_tick(sh, 1033u, 33u);
        sh->sensors.raw_ax_g = 0.2f;
        sh->sensors.raw_az_g = 1.0f;
        mp_shell_tick(sh, 1280u, 80u);
        snap(sh, &fb, out_dir, "xmas_home_burst");
        st.lang_en = sh->ctx.lang_en = 1;
        sh->home_snow_burst_until_ms = 0u;
        mp_shell_tick(sh, 1320u, 40u);
        snap(sh, &fb, out_dir, "xmas_home_en");
        st.lang_en = sh->ctx.lang_en = 0;
        mp_shell_open_desktop(sh, 0);
        mp_shell_tick(sh, 2700u, 33u);
        snap(sh, &fb, out_dir, "xmas_desktop_p1");
        mp_shell_open_desktop(sh, 1);
        mp_shell_tick(sh, 2733u, 33u);
        snap(sh, &fb, out_dir, "xmas_desktop_p2");
        mp_shell_open_desktop(sh, 3);
        mp_shell_tick(sh, 2766u, 33u);
        snap(sh, &fb, out_dir, "xmas_desktop_p4");
        st.desktop_list_mode = 1;
        sh->last_fb_clean = false;
        mp_shell_tick(sh, 2800u, 33u);
        snap(sh, &fb, out_dir, "xmas_desktop_list");
        goto finish;
    }
    /* Exercise both live home faces without changing Clock preferences. */
    sh->home_regulator = false;
    snap(sh, &fb, out_dir, "02_home_orange");
    sh->home_regulator = true;
    snap(sh, &fb, out_dir, "03_home_minimal");
    if (!strcmp(mode, "home")) goto finish;

    /* 6 full 3x2 medallion desktop pages */
    for (int p = 0; p < MP_DESKTOP_PAGES; p++) {
        mp_shell_open_desktop(sh, p);
        char nm[32];
        snprintf(nm, sizeof(nm), "04_desktop_p%d", p + 1);
        snap(sh, &fb, out_dir, nm);
    }

    /* Control Center */
    mp_shell_go_home(sh);
    mp_shell_set_cc(sh, true);
    snap(sh, &fb, out_dir, "05_control_center");
    mp_shell_set_cc(sh, false);

    /* Voice Overlay */
    mp_shell_on_voice_event(sh, 4, "打开调音器", 500);
    mp_shell_on_voice_event(sh, 8, "好的，已为你打开 OCTAVE 调音器（参考音 A4=440Hz）。", 600);
    snap(sh, &fb, out_dir, "06_voice_overlay");
    mp_voice_end(sh);

    /* AOD */
    sh->view = MP_SHELL_AOD;
    snap(sh, &fb, out_dir, "07_aod");
    mp_shell_go_home(sh);

    /* Built-in M1 apps: XiaoZhi & Pure Vibe Mode 0.3 System Settings pages */
    mp_shell_open_app(sh, MP_APP_XIAOZHI, 0);
    snap(sh, &fb, out_dir, "08_app_xiaozhi");
    mp_shell_go_home(sh);
    mp_shell_open_settings(sh, MP_SET_PAGE_ROOT);
    snap(sh, &fb, out_dir, "09_set_root");
    mp_shell_open_settings(sh, MP_SET_PAGE_WIFI);
    snap(sh, &fb, out_dir, "10_set_wifi");
    mp_shell_open_settings(sh, MP_SET_PAGE_XIAOZHI);
    snap(sh, &fb, out_dir, "11_set_xiaozhi");
    mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
    snap(sh, &fb, out_dir, "12_set_display");
    mp_shell_open_settings(sh, MP_SET_PAGE_SOUND);
    snap(sh, &fb, out_dir, "13_set_sound");
    mp_shell_open_settings(sh, MP_SET_PAGE_LANGUAGE);
    snap(sh, &fb, out_dir, "14_set_language");
    mp_shell_open_settings(sh, MP_SET_PAGE_HARDWARE);
    snap(sh, &fb, out_dir, "15_set_hardware");
    mp_shell_open_settings(sh, MP_SET_PAGE_ABOUT);
    snap(sh, &fb, out_dir, "16_set_about");
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    snap(sh, &fb, out_dir, "17_set_reset");
    mp_shell_close_settings(sh);

    if (strcmp(mode, "all") == 0) {
        for (int i = 0; i < MP_APP_LIMIT; i++) {
            const mp_app_desc_t *d = mp_app_get((mp_app_id_t)i);
            if (!d) continue;
            mp_shell_open_app(sh, d->id, 0);
            mp_shell_tick(sh, 2000u + (uint32_t)i * 100u, 33u);
            char nm[64];
            snprintf(nm, sizeof(nm), "app_%02d_%s", i + 1, d->slug);
            snap(sh, &fb, out_dir, nm);
        }
        /* Extra flagship sub-tab captures (Decision Coin/Number, Toy Box Maze, Puzzles Sokoban, B-Fans Trend) */
        mp_shell_open_app(sh, MP_APP_LUCKY, 1);
        mp_shell_tick(sh, 6100u, 33u);
        snap(sh, &fb, out_dir, "extra_decision_coin");
        mp_shell_open_app(sh, MP_APP_LUCKY, 2);
        mp_shell_tick(sh, 6200u, 33u);
        snap(sh, &fb, out_dir, "extra_decision_number");
        mp_shell_open_app(sh, MP_APP_REFLEX, 1);
        mp_shell_tick(sh, 6300u, 33u);
        snap(sh, &fb, out_dir, "extra_toybox_maze");
        mp_shell_open_app(sh, MP_APP_STRATEGY, 1);
        mp_shell_tick(sh, 6400u, 33u);
        snap(sh, &fb, out_dir, "extra_puzzles_sokoban");
        mp_shell_open_app(sh, MP_APP_MORSE, 1);
        mp_shell_tick(sh, 6500u, 33u);
        snap(sh, &fb, out_dir, "extra_bfans_trend");
        /* Camera Tab 3 (Vision) -> 1-tap Ask AI auto-freeze + real VLM result card */
        mp_shell_open_app(sh, MP_APP_CAMERA, 3);
        mp_shell_tick(sh, 6600u, 33u);
        mp_shell_pointer(sh, true, 390, 398, 6650u);
        mp_shell_pointer(sh, false, 390, 398, 6670u);
        mp_shell_tick(sh, 6720u, 33u);
        snap(sh, &fb, out_dir, "extra_camera_vision_ai");
    } else if (strcmp(mode, "fortune") == 0) {
        uint32_t t = 5000u;
        mp_shell_open_app(sh, MP_APP_EAR, 0u);
        mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f01_daily_ready");

        /* Draw Daily Lot -> settle to vertical poem on bamboo slip */
        mp_shell_pointer(sh, true, 240, 240, t + 10u);
        mp_shell_pointer(sh, false, 240, 240, t + 30u);
        for (int f = 0; f < 66; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f02_daily_result");

        /* Reading Sheet (白话解签) */
        mp_shell_pointer(sh, true, 160, 426, t + 10u);
        mp_shell_pointer(sh, false, 160, 426, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f03_daily_reading");
        mp_shell_pointer(sh, true, 56, 40, t + 10u);
        mp_shell_pointer(sh, false, 56, 40, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u);

        /* Help Sheet (由来 / 怎么用) */
        mp_shell_pointer(sh, true, 416, 42, t + 10u);
        mp_shell_pointer(sh, false, 416, 42, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f04_daily_help");
        mp_shell_pointer(sh, true, 416, 42, t + 10u);
        mp_shell_pointer(sh, false, 416, 42, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u);

        /* 5-Mode Popup Menu */
        mp_shell_pointer(sh, true, 120, 42, t + 10u);
        mp_shell_pointer(sh, false, 120, 42, t + 30u);
        t += 50u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f05_mode_menu");

        /* Mode 1: Book of Answers (card col=1, row=0 -> 345, 146) */
        mp_shell_pointer(sh, true, 345, 146, t + 10u);
        mp_shell_pointer(sh, false, 345, 146, t + 30u);
        t += 60u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f06_answer_ready");
        mp_shell_pointer(sh, true, 240, 240, t + 10u);
        mp_shell_pointer(sh, false, 240, 240, t + 30u);
        for (int f = 0; f < 13; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f07_answer_curl");
        for (int f = 0; f < 55; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f08_answer_result");

        /* Mode 2: 1909 RWS Tarot (card col=0, row=1 -> 135, 242) */
        mp_shell_pointer(sh, true, 120, 42, t + 10u);
        mp_shell_pointer(sh, false, 120, 42, t + 30u);
        t += 40u;
        mp_shell_pointer(sh, true, 135, 242, t + 10u);
        mp_shell_pointer(sh, false, 135, 242, t + 30u);
        t += 60u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f09_tarot_ready");
        mp_shell_pointer(sh, true, 240, 240, t + 10u);
        mp_shell_pointer(sh, false, 240, 240, t + 30u);
        for (int f = 0; f < 66; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f10_tarot_result");

        /* Mode 3: Astrology 3-Card Interactive Spread (card col=1, row=1 -> 345, 242) */
        mp_shell_pointer(sh, true, 120, 42, t + 10u);
        mp_shell_pointer(sh, false, 120, 42, t + 30u);
        t += 40u;
        mp_shell_pointer(sh, true, 345, 242, t + 10u);
        mp_shell_pointer(sh, false, 345, 242, t + 30u);
        t += 60u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f11_astro_ready");
        mp_shell_pointer(sh, true, 240, 240, t + 10u);
        mp_shell_pointer(sh, false, 240, 240, t + 30u);
        for (int f = 0; f < 66; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f12_astro_result");

        /* Mode 4: JiaoBei Crescent Moon Blocks (card col=0, row=2 -> 135, 338) */
        mp_shell_pointer(sh, true, 120, 42, t + 10u);
        mp_shell_pointer(sh, false, 120, 42, t + 30u);
        t += 40u;
        mp_shell_pointer(sh, true, 135, 338, t + 10u);
        mp_shell_pointer(sh, false, 135, 338, t + 30u);
        t += 60u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f13_jiaobei_ready");
        mp_shell_pointer(sh, true, 240, 240, t + 10u);
        mp_shell_pointer(sh, false, 240, 240, t + 30u);
        for (int f = 0; f < 66; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f14_jiaobei_result");

        /* Display Settings (scrolled all the way down to show Auto-Rotate + Lock + Swap L/R) */
        mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
        sh->settings_ui.scroll_y = 750;
        t += 50u; mp_shell_tick(sh, t, 33u);
        snap(sh, &fb, out_dir, "f15_set_display_rot");
        mp_shell_close_settings(sh);

        /* Pinball with Right-slot Interact Subboard attached & L flipper active */
        sh->sensors.interact_ready = true;
        sh->sensors.raw_interact_key_l = true;
        mp_shell_open_app(sh, MP_APP_REFLEX, 0u);
        for (int f = 0; f < 6; ++f) { t += 33u; mp_shell_tick(sh, t, 33u); }
        snap(sh, &fb, out_dir, "f16_pinball_handheld");
    }

finish:
    mp_hw_deinit();
    mp_shell_deinit(sh);
    free(fb_px);
    free(sh);
    printf("Rendered %s journey to %s\n", mode, out_dir);
    return 0;
}
