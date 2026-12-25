// SPDX-License-Identifier: Apache-2.0
#include "mp_assets.h"
#include "mp_hw_bridge.h"
#include "mp_shell.h"
#include "mp_storage_nand.h"
#include "mp_theme.h"
#include "mp_vibe_icons.h"
#include "mp_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static uint32_t now;
static int ticks, resets, saves;
static mp_vibe_reset_mode_t last_reset_mode = MP_RESET_SYSTEM_ONLY;
static void haptic(mp_ctx_t *ctx, mp_haptic_t type)
{
    if (type == MP_HAPTIC_TICK) {
        assert(ctx->store->haptics_on);
        ++ticks;
    }
}
static void save(mp_ctx_t *ctx) { (void)ctx; ++saves; }
static void reset(mp_ctx_t *ctx)
{
    (void)ctx;
    last_reset_mode = mp_vibe_get_reset_mode();
    ++resets;
}
static void drag(mp_shell_t *sh, bool down, int x, int y, uint32_t elapsed)
{
    now += elapsed;
    mp_shell_pointer(sh, down, x, y, now);
}
static void tap(mp_shell_t *sh, int x, int y)
{
    drag(sh, true, x, y, 60);
    drag(sh, false, x, y, 45);
}
static void advance(mp_shell_t *sh, uint32_t elapsed)
{
    now += elapsed;
    mp_settings_tick(&sh->ctx, &sh->settings_ui, elapsed);
}

static void feedback(mp_shell_t *sh)
{
    mp_shell_open_settings(sh, MP_SET_PAGE_ROOT);
    drag(sh, true, 210, 380, 100);
    assert(ticks == 1);
    drag(sh, true, 210, 330, 10);
    assert(ticks == 1);
    drag(sh, true, 210, 275, 35);
    assert(ticks == 2);
    drag(sh, true, 210, 274, 35);
    drag(sh, false, 210, 274, 20);
    assert(ticks == 2 && sh->settings_ui.scroll_y == 106);
    advance(sh, 40);
    assert(ticks == 2); /* No pulses during momentum. */
    mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
    drag(sh, true, 92, 164, 60);
    drag(sh, true, 152, 162, 40);
    assert(sh->store->brightness_pct == 40u);
    int start = ticks;
    drag(sh, true, 162, 168, 50);
    assert(ticks == start);
    drag(sh, true, 412, 168, 65);
    drag(sh, false, 412, 168, 40);
    assert(ticks == start + 1 && sh->store->brightness_pct == 100 && saves == 1);
    drag(sh, true, 88, 154, 40);
    drag(sh, true, 91, 102, 50);
    drag(sh, false, 91, 102, 40);
    assert(sh->store->brightness_pct == 100 && sh->settings_ui.scroll_y == 52);
    mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
    tap(sh, 250, 370);
    assert(!sh->store->haptics_on);
    int quiet = ticks;
    drag(sh, true, 84, 164, 120);
    drag(sh, true, 240, 164, 100);
    drag(sh, false, 240, 164, 60);
    assert(ticks == quiet && sh->store->brightness_pct == 60);
    tap(sh, 250, 370);
    assert(sh->store->haptics_on);
    sh->settings_ui.scroll_y = 400;
    tap(sh, 220, 358);
    assert(mp_eco_on(sh->store) && mp_display_output(sh->store, 60) == 30);
    assert(mp_display_output(sh->store, 18) == 18 && mp_display_output(sh->store, 0) == 0);
    mp_shell_set_cc(sh, true);
    start = ticks;
    drag(sh, true, 410, 410, 40);
    drag(sh, true, 410, 300, 80);
    drag(sh, false, 410, 300, 20);
    assert(sh->store->brightness_pct == 60 && ticks == start);
    drag(sh, true, 290, 445, 90);
    drag(sh, true, 290, 400, 50);
    drag(sh, true, 290, 320, 50);
    drag(sh, true, 290, 265, 50);
    drag(sh, false, 290, 265, 20);
    assert(ticks >= start + 3 && !sh->store->muted && sh->store->volume_pct >= 95);
    mp_shell_open_settings(sh, MP_SET_PAGE_DISPLAY);
    sh->settings_ui.scroll_y = 400;
    tap(sh, 220, 358);
    assert(!mp_eco_on(sh->store) && sh->store->brightness_pct == 60);

    mp_shell_set_cc(sh, true);
    int saved = saves;
    drag(sh, true, 410, 386, 80);
    drag(sh, true, 410, 283, 80);
    assert(sh->store->brightness_pct == 87);
    drag(sh, false, 410, 258, 40);
    assert(sh->store->brightness_pct == 100 && saves == saved + 1);
    drag(sh, true, 290, 280, 80);
    drag(sh, false, 290, 452, 40);
    assert(sh->store->muted && !sh->store->volume_pct && saves == saved + 2);
    mp_shell_set_cc(sh, false);
}

static void reset_safety(mp_shell_t *sh)
{
    mp_store_t before = *sh->store;
    sh->ctx.factory_reset = reset;
    mp_vibe_set_reset_mode(MP_RESET_SYSTEM_ONLY);

    /* Opening Factory Reset pops up the media-wipe choice before 3s hold. */
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    assert(sh->settings_ui.reset_prompt && sh->settings_ui.reset_prompt_from_root);
    assert(sh->settings_ui.reset_mode == MP_RESET_SYSTEM_ONLY);

    /* Holding the 3s zone (also Cancel) while popup is open never arms reset. */
    drag(sh, true, 240, 396, 90);
    advance(sh, 3500);
    assert(!resets && !sh->settings_ui.reset_holding && sh->settings_ui.reset_hold_ms == 0);
    drag(sh, false, 240, 396, 0);
    assert(sh->settings_ui.page == MP_SET_PAGE_ROOT && !sh->settings_ui.reset_prompt);

    /* Tapping outside the modal cancels back to Settings root. */
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 10, 240);
    assert(sh->settings_ui.page == MP_SET_PAGE_ROOT && !sh->settings_ui.reset_prompt);

    /* Header back area behind the modal title is swallowed by the modal. */
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 48, 60);
    assert(sh->settings_ui.page == MP_SET_PAGE_RESET && sh->settings_ui.reset_prompt);

    /* Pick option 0 (system settings only), then verify 3s hold guards. */
    tap(sh, 240, 154);
    assert(!sh->settings_ui.reset_prompt && sh->settings_ui.reset_mode == MP_RESET_SYSTEM_ONLY);
    tap(sh, 244, 390);
    drag(sh, true, 240, 396, 90);
    advance(sh, 2999);
    drag(sh, false, 240, 396, 0);
    advance(sh, 5);
    assert(!resets);
    drag(sh, true, 240, 396, 90);
    advance(sh, 1999);
    drag(sh, true, 240, 337, 15);
    drag(sh, true, 240, 396, 90);
    advance(sh, 3300);
    drag(sh, false, 240, 396, 0);
    assert(!resets);
    drag(sh, true, 240, 396, 90);
    advance(sh, 2000);
    mp_shell_cancel_touch(sh);
    advance(sh, 3000);
    drag(sh, false, 240, 396, 0);
    assert(!resets);
    drag(sh, true, 240, 396, 90);
    advance(sh, 2999);
    assert(!resets);
    advance(sh, 1);
    advance(sh, 4000);
    drag(sh, false, 240, 396, 0);
    assert(resets == 1 && sh->settings_ui.reset_armed);
    assert(last_reset_mode == MP_RESET_SYSTEM_ONLY);
    assert(!memcmp(sh->store, &before, sizeof(before)));

    /* Re-opening prompt via Change pill preserves selection on Cancel, and back resets it. */
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 240, 236); /* Also erase photos */
    assert(sh->settings_ui.reset_mode == MP_RESET_WITH_PHOTOS);
    tap(sh, 240, 126); /* Change */
    assert(sh->settings_ui.reset_prompt && !sh->settings_ui.reset_prompt_from_root);
    tap(sh, 240, 396); /* Cancel */
    assert(!sh->settings_ui.reset_prompt && sh->settings_ui.page == MP_SET_PAGE_RESET);
    assert(sh->settings_ui.reset_mode == MP_RESET_WITH_PHOTOS);
    tap(sh, 240, 126);
    tap(sh, 240, 318); /* Erase all data */
    assert(sh->settings_ui.reset_mode == MP_RESET_ALL);
    assert(mp_vibe_get_reset_mode() == MP_RESET_SYSTEM_ONLY); /* Only published on commit. */
    assert(mp_settings_back(&sh->ctx, &sh->settings_ui));
    assert(sh->settings_ui.page == MP_SET_PAGE_ROOT);
    assert(sh->settings_ui.reset_mode == MP_RESET_SYSTEM_ONLY);

    /* Media-wiping modes must be blocked when NAND storage is not mounted. */
    mp_storage_deinit();
    assert(!mp_storage_is_mounted());
    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 240, 236);
    drag(sh, true, 240, 396, 90);
    advance(sh, 3000);
    drag(sh, false, 240, 396, 0);
    assert(resets == 1 && !sh->settings_ui.reset_armed && last_reset_mode == MP_RESET_SYSTEM_ONLY);

    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 240, 318);
    drag(sh, true, 240, 396, 90);
    advance(sh, 3000);
    drag(sh, false, 240, 396, 0);
    assert(resets == 1 && !sh->settings_ui.reset_armed && last_reset_mode == MP_RESET_SYSTEM_ONLY);

    /* Confirm photos-only and erase-all modes propagate cleanly on 3s hold once mounted. */
    char rroot[] = "/tmp/mp_vibe_rst_XXXXXX";
    assert(mkdtemp(rroot) != NULL);
    mp_storage_set_host_root(rroot);
    assert(mp_storage_init());

    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 240, 236);
    drag(sh, true, 240, 396, 90);
    advance(sh, 3000);
    drag(sh, false, 240, 396, 0);
    assert(resets == 2 && sh->settings_ui.reset_armed && last_reset_mode == MP_RESET_WITH_PHOTOS);

    mp_shell_open_settings(sh, MP_SET_PAGE_RESET);
    tap(sh, 240, 318);
    drag(sh, true, 240, 396, 90);
    advance(sh, 3000);
    drag(sh, false, 240, 396, 0);
    assert(resets == 3 && sh->settings_ui.reset_armed && last_reset_mode == MP_RESET_ALL);

    mp_storage_deinit();
    mp_storage_set_host_root(NULL);
    char rpdir[128], redir[128], rpodir[128];
    snprintf(rpdir, sizeof(rpdir), "%s/pocket/photos", rroot);
    snprintf(redir, sizeof(redir), "%s/pocket/echo", rroot);
    snprintf(rpodir, sizeof(rpodir), "%s/pocket", rroot);
    rmdir(rpdir);
    rmdir(redir);
    rmdir(rpodir);
    rmdir(rroot);

    mp_vibe_set_reset_mode((mp_vibe_reset_mode_t)99);
    assert(mp_vibe_get_reset_mode() == MP_RESET_SYSTEM_ONLY);
    assert(strcmp(MP_NVS_NS, "mosaico") == 0);
    mp_shell_close_settings(sh);
}

static void storage_wipe_scope(void)
{
    char root[] = "/tmp/mp_vibe_wipe_XXXXXX";
    assert(mkdtemp(root) != NULL);
    char sentinel[128], pdir[128], edir[128], podir[128];
    snprintf(sentinel, sizeof(sentinel), "%s/idea_keep.bin", root);
    FILE *f = fopen(sentinel, "wb");
    assert(f && fwrite("ok", 1, 2, f) == 2 && fclose(f) == 0);

    mp_storage_deinit();
    mp_storage_set_host_root(root);
    assert(mp_storage_init());

    uint16_t *rgb = calloc(160u * 120u, sizeof(uint16_t));
    int16_t pcm[160] = {100, -100, 200, -200};
    assert(rgb);
    char name[32];
    for (int i = 0; i < 6; ++i) {
        rgb[0] = (uint16_t)(i * 100);
        assert(mp_storage_photo_save(rgb, 160, 120, false, false, 1700000000u + (uint32_t)i,
                                     name, sizeof(name)));
    }
    assert(mp_storage_echo_save(0, pcm, 160));
    assert(mp_storage_echo_save(2, pcm, 160));

    mp_storage_info_t info;
    mp_storage_get_info(&info);
    assert(info.photo_count == 6 && info.echo_count == 2);

    /* Photos-only wipe deletes all photos while preserving Echo recordings and sibling files. */
    mp_storage_wipe_photos();
    mp_storage_get_info(&info);
    assert(mp_storage_photo_count() == 0 && info.photo_count == 0 && info.echo_count == 2);
    struct stat st;
    assert(stat(sentinel, &st) == 0);

    /* Save one photo back, then full pocket wipe deletes both photos and audio, keeping sentinel. */
    assert(mp_storage_photo_save(rgb, 160, 120, false, false, 1700000010u, name, sizeof(name)));
    assert(mp_storage_photo_count() == 1);
    mp_storage_wipe_pocket();
    mp_storage_get_info(&info);
    assert(mp_storage_photo_count() == 0 && info.photo_count == 0 && info.echo_count == 0);
    assert(stat(sentinel, &st) == 0);

    free(rgb);
    mp_storage_deinit();
    mp_storage_set_host_root(NULL);
    snprintf(pdir, sizeof(pdir), "%s/pocket/photos", root);
    snprintf(edir, sizeof(edir), "%s/pocket/echo", root);
    snprintf(podir, sizeof(podir), "%s/pocket", root);
    unlink(sentinel);
    rmdir(pdir);
    rmdir(edir);
    rmdir(podir);
    rmdir(root);
}

static mp_vibe_result_t run(mp_vibe_op_t op, const char *key, const char *value)
{
    assert(mp_vibe_begin(op, key, value));
    assert(!mp_vibe_begin(op, key, value));
    return mp_vibe_take(NULL, NULL);
}

static void metadata(mp_shell_t *sh)
{
    assert(!mp_vibe_user_key("wifi_password") && !mp_vibe_user_key("system_language"));
    assert(!mp_vibe_user_key("ABC") && !mp_vibe_user_key("abcdefghijklmnop"));
    assert(mp_vibe_secret("api_token") && mp_vibe_secret("secret_key"));
    assert(run(MP_VIBE_ADD, "wifi_ssid", "ignored") == MP_VIBE_INVALID);
    assert(run(MP_VIBE_ADD, "key", "test") == MP_VIBE_OK);
    assert(run(MP_VIBE_ADD, "key", "test2") == MP_VIBE_CONFLICT);
    assert(run(MP_VIBE_RENAME, "key", "token") == MP_VIBE_OK);
    assert(run(MP_VIBE_EDIT, "token", "sample") == MP_VIBE_OK);
    assert(mp_vibe_begin(MP_VIBE_READ, "token", NULL));
    mp_vibe_discard();
    assert(!mp_vibe_busy());
    mp_shell_open_settings(sh, MP_SET_PAGE_SHARED);
    advance(sh, 20);
    mp_settings_ui_t *ui = &sh->settings_ui;
    assert(ui->info.count == 1 && !ui->draft[0]);
    tap(sh, 250, 241);
    assert(ui->page == MP_SET_PAGE_DETAIL && !ui->draft[0]);
    tap(sh, 230, 186);
    advance(sh, 20);
    assert(ui->reveal && !strcmp(ui->draft, "sample"));
    mp_shell_go_home(sh);
    assert(!ui->draft[0] && !ui->reveal && !ui->key[0]);
    assert(run(MP_VIBE_REMOVE, "token", NULL) == MP_VIBE_OK);
    mp_shell_open_settings(sh, MP_SET_PAGE_SHARED);
    advance(sh, 20);
    tap(sh, 240, 165);
    assert(ui->page == MP_SET_PAGE_EDIT);
    /* Vibe keyboard: 'q' at (33, 250), 'w' at (79, 250), GO at (430, 427) */
    tap(sh, 33, 250);
    tap(sh, 430, 427);
    assert(!strcmp(ui->key, "q"));
    tap(sh, 79, 250);
    tap(sh, 430, 427);
    advance(sh, 20);
    assert(ui->page == MP_SET_PAGE_SHARED && ui->info.count == 1);
    for (int i = 1; i < MP_SHARED_MAX; ++i) {
        char key[12];
        snprintf(key, sizeof(key), "key%d", i);
        assert(run(MP_VIBE_ADD, key, "test") == MP_VIBE_OK);
    }
    assert(run(MP_VIBE_ADD, "overflow", "test") == MP_VIBE_FULL);
    assert(run(MP_VIBE_RENAME, "q", "key2") == MP_VIBE_CONFLICT);
    assert(run(MP_VIBE_EDIT, "q", "other") == MP_VIBE_OK);
    mp_shell_open_settings(sh, MP_SET_PAGE_IDEAS);
    advance(sh, 20);
    assert(ui->info.prompt);
    tap(sh, 415, 263);
    advance(sh, 20);
    assert(!ui->info.prompt);
    tap(sh, 232, 362);
    assert(ui->page == MP_SET_PAGE_VIBE);
    tap(sh, 113, 393);
    assert(ui->page == MP_SET_PAGE_IDEAS && !mp_vibe_busy());
    assert(run(MP_VIBE_ENTER, NULL, NULL) == MP_VIBE_SIMULATED);
}

static void check_bar_contrast(void)
{
    /* At 87% the fill boundary crosses the label at scanline 26. */
    uint16_t pixels[102 * 40] = {0};
    mp_canvas_t fb;
    mp_canvas_init(&fb, pixels, 102, 40);
    mp_ui_vbar(&fb, 0, 0, 87, false);
    int light = 0, dark = 0;
    for (int y = 14; y < 36; ++y) {
        for (int x = 27; x < 75; ++x) {
            int green = (pixels[y * 102 + x] >> 5) & 63;
            if (y < 26 && green >= 42) light++;
            if (y >= 26 && green <= 20) dark++;
        }
    }
    assert(light > 10 && dark > 10 && fb.clip.y0 == 0 && fb.clip.y1 == 40);
}

static void usb_status(mp_shell_t *sh)
{
    mp_sensors_t *s = &sh->sensors;
    s->battery_valid = true;
    s->charging = true;
    s->usb_connected = false;
    mp_shell_tick(sh, 10, 10);
    mp_shell_tick(sh, 509, 10);
    assert(!sh->usb_power_only);
    mp_shell_tick(sh, 510, 1);
    assert(sh->usb_power_only);
    s->usb_connected = true;
    mp_shell_tick(sh, 520, 10);
    assert(!sh->usb_power_only);
    s->usb_connected = false;
    s->usb_suspended = true;
    mp_shell_tick(sh, 530, 10);
    mp_shell_tick(sh, 1150, 10);
    assert(!sh->usb_power_only);
    s->usb_suspended = false;
    s->battery_valid = false;
    mp_shell_tick(sh, 1160, 10);
    assert(sh->usb_host_seen && !sh->usb_power_only);
    s->battery_valid = true;
    s->charging = false;
    mp_shell_tick(sh, 1170, 10);
    assert(!sh->usb_host_seen);
}

static void wifi_vibe_flow(mp_shell_t *sh)
{
    mp_sim_wifi_reset();
    sh->ctx.wifi_scan_start = mp_hw_wifi_scan_start;
    sh->ctx.wifi_scan_copy = mp_hw_wifi_scan_copy;
    sh->sensors.wifi_online = false;
    sh->sensors.wifi_state = 0;
    sh->sensors.wifi_ssid[0] = '\0';

    /* Unsaved ZebraStrong (-30 dBm) vs AlphaOpen (-55 dBm) tests A-Z vs Signal sort! */
    const char aps[3][33] = {"ZebraStrong", "AlphaOpen", "VibeSaved"};
    const int8_t rssis[3] = {-30, -55, -62};
    const bool sec[3] = {true, false, true};
    mp_sim_wifi_set_scan(aps, rssis, sec, 3u);
    mp_sim_wifi_set_remembered("VibeSaved");

    mp_shell_open_settings(sh, MP_SET_PAGE_WIFI);
    assert(sh->settings_ui.page == MP_SET_PAGE_WIFI);
    assert(sh->settings_ui.wifi_scanning);
    assert(sh->settings_ui.wifi_sort_mode == 0u); /* Vibe default: Saved + A-Z */
    advance(sh, 350);
    mp_sim_wifi_set_scan(aps, rssis, sec, 3u);
    advance(sh, 50);
    assert(!sh->settings_ui.wifi_scanning);

    /* Offline with 1 saved network -> Saved section shown:
     * saved_list_top = 134 (row 0 at screen y = 96+134..290),
     * nearby_section_y = 134 + 68 + 10 = 212 (screen y = 308),
     * nearby_list_top = 242 (screen y = 338 + idx*72). */
    /* 1. Tap Saved row 0 "VibeSaved" (screen y=260) -> joins immediately with 0 extra screens! */
    char got_ssid[33] = {0}, got_pass[65] = {0};
    unsigned cnt = 0u;
    tap(sh, 200, 260);
    assert(sh->settings_ui.page == MP_SET_PAGE_WIFI);
    assert(sh->settings_ui.wifi_joining && strcmp(sh->settings_ui.wifi_target_ssid, "VibeSaved") == 0);
    mp_sim_wifi_last_connect(got_ssid, got_pass, &cnt);
    assert(cnt == 1u && strcmp(got_ssid, "VibeSaved") == 0 && got_pass[0] == '\0');
    mp_sim_wifi_complete_connect(1u); /* CONNECTED */
    advance(sh, 30);
    assert(!sh->settings_ui.wifi_joining && !sh->settings_ui.wifi_failed);

    /* 2. Now connected to the ONLY saved network "VibeSaved" -> Saved section collapses,
     * nearby_section_y = 104 (screen y = 200), nearby_list_top = 134 (screen y = 230 + idx*72).
     * In Mode 0 (A-Z): row 0 = AlphaOpen (-55), row 1 = ZebraStrong (-30)! */
    sh->sensors.wifi_online = true;
    snprintf(sh->sensors.wifi_ssid, sizeof(sh->sensors.wifi_ssid), "VibeSaved");

    /* Tap row 0 (screen y=260) in A-Z mode -> AlphaOpen (open AP) joins immediately! */
    tap(sh, 240, 260);
    assert(sh->settings_ui.page == MP_SET_PAGE_WIFI);
    assert(sh->settings_ui.wifi_joining && strcmp(sh->settings_ui.wifi_target_ssid, "AlphaOpen") == 0);
    /* While actively joining AlphaOpen, top status card Trash must NOT open Forget modal for VibeSaved! */
    tap(sh, 426, 138);
    assert(!sh->settings_ui.wifi_forget_prompt);
    mp_sim_wifi_last_connect(got_ssid, got_pass, &cnt);
    assert(cnt == 2u && strcmp(got_ssid, "AlphaOpen") == 0 && got_pass[0] == '\0');
    mp_sim_wifi_complete_connect(3u); /* FAILED */
    advance(sh, 30);
    assert(!sh->settings_ui.wifi_joining && sh->settings_ui.wifi_failed);

    /* 2b. Tap Sort pill (x=390, screen y=206) -> switches to Mode 1 (Signal)!
     * Now row 0 = ZebraStrong (-30 dBm, secured) ahead of AlphaOpen (-55 dBm)! */
    tap(sh, 390, 206);
    assert(sh->settings_ui.wifi_sort_mode == 1u);

    /* 3. Tap row 0 (ZebraStrong, secured, screen y=260) -> opens inline Vibe password page! */
    tap(sh, 240, 260);
    assert(sh->settings_ui.page == MP_SET_PAGE_WIFI_PWD);
    assert(strcmp(sh->settings_ui.wifi_target_ssid, "ZebraStrong") == 0);
    assert(sh->settings_ui.draft[0] == '\0');

    /* 3a. Press-hold on 'q' (33, 250) -> magnified 62x72 cream-white bubble renders above Row 0! */
    drag(sh, true, 33, 250, 0);
    assert(sh->settings_ui.kbd_down && sh->settings_ui.kbd_key_code == 'q');
    uint16_t *fb_px = calloc(480u * 480u, sizeof(uint16_t));
    assert(fb_px);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    mp_settings_render(&sh->ctx, &sh->settings_ui, &fb);
    int bubble_white = 0, bubble_ink = 0;
    for (int py = 152; py < 212; ++py) {
        for (int px = 10; px < 60; ++px) {
            uint16_t c = fb_px[py * 480 + px];
            if (c == MP_C_TEXT) bubble_white++;
            if (c == MP_C_BG) bubble_ink++;
        }
    }
    assert(bubble_white > 1000 && bubble_ink > 40);
    free(fb_px);

    /* Slide-to-correct from 'q' to 'w' (79, 250) and release -> commits 'w' + 90ms pop flash! */
    drag(sh, true, 79, 250, 0);
    assert(sh->settings_ui.kbd_down && sh->settings_ui.kbd_key_code == 'w');
    drag(sh, false, 79, 250, 0);
    assert(!sh->settings_ui.kbd_down && sh->settings_ui.kbd_flash_ms > 0);
    assert(strcmp(sh->settings_ui.draft, "w") == 0);
    advance(sh, 100);
    assert(sh->settings_ui.kbd_flash_ms == 0 && sh->settings_ui.kbd_key_code == 0);

    /* Drag off keyboard cancels cleanly without typing */
    drag(sh, true, 33, 250, 0);
    drag(sh, true, 33, 175, 0);
    drag(sh, false, 33, 175, 0);
    assert(strcmp(sh->settings_ui.draft, "w") == 0);

    /* Shift toggle (42, 368) -> UPPER, staggered Row 1 'A' (56, 309), Shift back -> lower */
    tap(sh, 42, 368);
    assert(sh->settings_ui.keyboard == 1);
    tap(sh, 56, 309);
    assert(strcmp(sh->settings_ui.draft, "wA") == 0);
    tap(sh, 42, 368);
    assert(sh->settings_ui.keyboard == 0);

    /* Mode '123' (50, 427) -> sym, '#+=' (42, 368) -> sym2, Row 1 '_' (56, 309), 'ABC' -> lower */
    tap(sh, 50, 427);
    assert(sh->settings_ui.keyboard == 2);
    tap(sh, 42, 368);
    assert(sh->settings_ui.keyboard == 3);
    tap(sh, 56, 309);
    assert(strcmp(sh->settings_ui.draft, "wA_") == 0);
    tap(sh, 50, 427);
    assert(sh->settings_ui.keyboard == 0);

    /* Backspace (438, 368) deletes last 3 chars cleanly */
    tap(sh, 438, 368);
    tap(sh, 438, 368);
    tap(sh, 438, 368);
    assert(sh->settings_ui.draft[0] == '\0');

    /* Type "qwertyui" (8 chars) -> Eye reveal -> Orange GO submit -> promotes ZebraStrong to #1! */
    for (int col = 0; col < 8; ++col) {
        tap(sh, 33 + col * 46, 250);
    }
    assert(strcmp(sh->settings_ui.draft, "qwertyui") == 0);
    assert(!sh->settings_ui.reveal);
    tap(sh, 428, 128);
    assert(sh->settings_ui.reveal);
    tap(sh, 430, 427);
    assert(sh->settings_ui.page == MP_SET_PAGE_WIFI);
    assert(sh->settings_ui.draft[0] == '\0');
    assert(!sh->settings_ui.kbd_down && sh->settings_ui.kbd_flash_ms == 0);
    assert(sh->settings_ui.wifi_joining && strcmp(sh->settings_ui.wifi_target_ssid, "ZebraStrong") == 0);
    mp_sim_wifi_last_connect(got_ssid, got_pass, &cnt);
    assert(cnt == 3u && strcmp(got_ssid, "ZebraStrong") == 0 && strcmp(got_pass, "qwertyui") == 0);
    mp_sim_wifi_complete_connect(1u);
    advance(sh, 30);
    assert(!sh->settings_ui.wifi_joining && !sh->settings_ui.wifi_failed);

    /* 4. Multi-Wi-Fi pool now has 2 saved ("ZebraStrong", "VibeSaved"); add a 3rd ("HomeAP")!
     * Connected "ZebraStrong" is ONLY in the top status card (zero duplication below!).
     * "Other Saved" shows ONLY row 0 (#2 VibeSaved, screen y=260) and row 1 (#3 HomeAP, screen y=328). */
    snprintf(sh->sensors.wifi_ssid, sizeof(sh->sensors.wifi_ssid), "ZebraStrong");
    mp_sim_wifi_add_remembered("HomeAP");
    char rem[MP_WIFI_REMEMBERED_MAX][33] = {{0}};
    assert(mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX) == 3u);
    assert(!strcmp(rem[0], "ZebraStrong") && !strcmp(rem[1], "VibeSaved") && !strcmp(rem[2], "HomeAP"));

    /* Promote #3 "HomeAP" (row 1: screen y = 96 + 134 + 68 + 30 = 328, ↑ button x = 371) */
    tap(sh, 371, 328);
    assert(mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX) == 3u);
    assert(!strcmp(rem[0], "HomeAP") && !strcmp(rem[1], "ZebraStrong") && !strcmp(rem[2], "VibeSaved"));

    /* Tap Trash on inactive #3 "VibeSaved" (now row 1 at screen y=328, x=427) -> Vibe Forget modal! */
    tap(sh, 427, 328);
    assert(sh->settings_ui.wifi_forget_prompt && strcmp(sh->settings_ui.wifi_forget_ssid, "VibeSaved") == 0);
    /* Tap Cancel (140, 314) -> modal closes without forgetting */
    tap(sh, 140, 314);
    assert(!sh->settings_ui.wifi_forget_prompt);
    assert(mp_sim_wifi_forget_count() == 0u);
    assert(mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX) == 3u);

    /* Tap Trash on inactive "VibeSaved" again -> tap Forget (338, 314) -> removes ONLY "VibeSaved"! */
    tap(sh, 427, 328);
    assert(sh->settings_ui.wifi_forget_prompt);
    tap(sh, 338, 314);
    assert(!sh->settings_ui.wifi_forget_prompt);
    assert(mp_sim_wifi_forget_count() == 1u);
    assert(mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX) == 2u);
    assert(!strcmp(rem[0], "HomeAP") && !strcmp(rem[1], "ZebraStrong"));

    /* 4b. Active "ZebraStrong" is currently #2 -> tap inline ↑ on top status card (370, 138) to promote it back to #1! */
    tap(sh, 370, 138);
    assert(mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX) == 2u);
    assert(!strcmp(rem[0], "ZebraStrong") && !strcmp(rem[1], "HomeAP"));

    /* 5. Tap inline Trash on top connected status card (x=426, screen y=138) -> Forget modal -> Forget active! */
    tap(sh, 426, 138);
    assert(sh->settings_ui.wifi_forget_prompt && strcmp(sh->settings_ui.wifi_forget_ssid, "ZebraStrong") == 0);
    tap(sh, 338, 314);
    assert(!sh->settings_ui.wifi_forget_prompt);
    assert(mp_sim_wifi_forget_count() == 2u);
    /* "HomeAP" stays preserved in the multi-Wi-Fi pool! */
    assert(mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX) == 1u);
    assert(!strcmp(rem[0], "HomeAP"));

    mp_shell_close_settings(sh);
    mp_sim_wifi_reset();
}

int main(void)
{
    mp_store_t store;
    mp_store_defaults(&store);
    assert(!store.idle_sleep_opt && store.haptics_on && !store.auto_rotate_on);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &store, NULL));
    sh->ctx.haptic = haptic;
    sh->ctx.request_save = save;
    check_bar_contrast();
    usb_status(sh);
    now = 1200;
    feedback(sh);
    reset_safety(sh);
    storage_wipe_scope();
    metadata(sh);
    wifi_vibe_flow(sh);
    uint16_t pixels[64 * 64] = {0};
    mp_canvas_t fb;
    mp_canvas_init(&fb, pixels, 64, 64);
    for (int i = 0; i < MP_VI_COUNT; i++) assert(mp_vibe_icon(&fb, i, 32, 32));
    assert(!mp_vibe_icon(&fb, MP_VI_COUNT, 32, 32));
    mp_shell_deinit(sh);
    mp_assets_deinit();
    free(sh);
    puts("PASS Vibe settings, gestures, shared metadata and reset guards");
}
