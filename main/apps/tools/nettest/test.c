// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_nettest.h"
#include "mp_shell.h"
#include "mp_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t fb_checksum(const uint16_t *px, size_t count, size_t *out_lit)
{
    uint32_t h = 2166136261u;
    size_t lit = 0u;
    for (size_t i = 0u; i < count; ++i) {
        if (px[i] != MP_C_BG) lit++;
        h ^= px[i];
        h *= 16777619u;
    }
    if (out_lit) *out_lit = lit;
    return h;
}

static void test_nettest_assets(void)
{
    nt_assets_t assets = {0};
    assert(nt_assets_ensure(&assets));
    assert(assets.bg_rgb565 != NULL);
    assert(assets.arc_raw != NULL);
    assert(assets.arc_rgb565 != NULL);
    assert(assets.arc_alpha != NULL);

    /* Calling ensure again must be idempotent and keep the same PSRAM buffers */
    const uint16_t *bg_ptr = assets.bg_rgb565;
    const uint8_t *arc_ptr = assets.arc_raw;
    assert(nt_assets_ensure(&assets));
    assert(assets.bg_rgb565 == bg_ptr);
    assert(assets.arc_raw == arc_ptr);

    /* Straight-alpha bloom ring check: transparent center, opaque ring at 12 o'clock (r~111) */
    assert(assets.arc_alpha[(NT_ASSET_ARC_H / 2) * NT_ASSET_ARC_W + (NT_ASSET_ARC_W / 2)] == 0u);
    assert(assets.arc_alpha[(NT_ASSET_ARC_H / 2 - 111) * NT_ASSET_ARC_W + (NT_ASSET_ARC_W / 2)] > 200u);

    nt_assets_release(&assets);
    assert(assets.bg_rgb565 == NULL);
    assert(assets.arc_raw == NULL);
    assert(assets.arc_rgb565 == NULL);
    assert(assets.arc_alpha == NULL);
}

static void test_nettest_ui(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    uint16_t *px = calloc((size_t)MP_LCD_W * MP_LCD_H, sizeof(uint16_t));
    assert(sh && px && mp_shell_init(sh, &st, NULL));

    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);

    sh->sensors.wifi_online = true;
    sh->sensors.wifi_rssi = -46;
    snprintf(sh->sensors.wifi_ssid, sizeof(sh->sensors.wifi_ssid), "Lab-5G");
    snprintf(sh->sensors.wifi_ipv4, sizeof(sh->sensors.wifi_ipv4), "192.168.1.42");

    assert(NT_DIAL_CENTER_X == NT_ASSET_GAUGE_CX && NT_DIAL_CENTER_Y == NT_ASSET_GAUGE_CY);
    assert(k_nt_start.x + k_nt_start.w / 2 == 240);

    mp_shell_open_app(sh, MP_ID_NETTEST, 0);
    assert(sh->active_desc != NULL);
    nt_state_t *ns = (nt_state_t *)sh->app_arena;
    assert(ns && !ns->show_probes);
    assert(ns->assets.bg_rgb565 != NULL && ns->assets.arc_rgb565 != NULL && ns->assets.arc_alpha != NULL);

    /* 1. Idle speedometer render + breathing arc/wave animation delta check */
    mp_shell_tick(sh, 1000u, 33u);
    mp_shell_render(sh, &fb);
    size_t lit_idle = 0u;
    uint32_t hash_idle = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, &lit_idle);
    assert(lit_idle > 2000u);

    mp_shell_tick(sh, 1200u, 33u);
    mp_shell_render(sh, &fb);
    uint32_t hash_idle2 = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, NULL);
    assert(hash_idle2 != hash_idle);

    /* 2. Dial core press at NT_DIAL_CENTER_Y, drag-out cancel, and tap trigger */
    mp_input_evt_t ev = {.type = MP_INP_DOWN, .x = NT_DIAL_CENTER_X, .y = NT_DIAL_CENTER_Y, .now_ms = 1240u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_GO);
    sh->active_desc->on_render(&sh->ctx, ns, &fb);
    uint32_t hash_go_press = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, NULL);
    assert(hash_go_press != hash_idle2);

    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = NT_DIAL_CENTER_X, .y = 330, .now_ms = 1250u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .now_ms = 1260u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    /* Tap dial core (MP_NET_OFFLINE_TEST=1 sets MP_NT_OFFLINE) */
    mp_shell_pointer(sh, true, NT_DIAL_CENTER_X, NT_DIAL_CENTER_Y, 1280u);
    mp_shell_pointer(sh, false, NT_DIAL_CENTER_X, NT_DIAL_CENTER_Y, 1310u);
    assert(ns->snap.state == MP_NT_OFFLINE);
    ns->snap.state = MP_NT_IDLE;

    /* Idle bottom CTA press + tap (k_nt_start = {144, 416, 192, 46}) */
    const int start_cx = k_nt_start.x + k_nt_start.w / 2;
    const int start_cy = k_nt_start.y + k_nt_start.h / 2;
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = start_cx, .y = start_cy, .now_ms = 1312u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_ACTION);
    ev.type = MP_INP_UP;
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    mp_shell_pointer(sh, true, start_cx, start_cy, 1314u);
    mp_shell_pointer(sh, false, start_cx, start_cy, 1318u);
    assert(ns->snap.state == MP_NT_OFFLINE);
    ns->snap.state = MP_NT_IDLE;

    /* Idle bottom Diag button press + tap (k_nt_diag_btn = {346, 416, 110, 46}) */
    const int diag_cx = k_nt_diag_btn.x + k_nt_diag_btn.w / 2;
    const int diag_cy = k_nt_diag_btn.y + k_nt_diag_btn.h / 2;
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = diag_cx, .y = diag_cy, .now_ms = 1320u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_DIAG_BTN);
    ev.type = MP_INP_UP;
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    mp_shell_pointer(sh, true, diag_cx, diag_cy, 1325u);
    mp_shell_pointer(sh, false, diag_cx, diag_cy, 1330u);
    assert(ns->show_probes == true);

    /* Diagnostics Sheet bottom action bar hitbox check (k_nt_diag_bar = {48, 412, 384, 44}) */
    ev = (mp_input_evt_t){
        .type = MP_INP_DOWN,
        .x = k_nt_diag_bar.x + k_nt_diag_bar.w / 2,
        .y = k_nt_diag_bar.y + k_nt_diag_bar.h / 2,
        .now_ms = 1332u
    };
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_ACTION);
    ev.type = MP_INP_UP;
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    mp_shell_on_ai_click(sh, 1335u);
    assert(!ns->show_probes);

    /* 3. Preset pill pressed feedback + preset cycling */
    assert(ns->prefs.preset == 0u);
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 390, .y = 24, .now_ms = 1340u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_PRESET);
    ev.type = MP_INP_UP;
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    mp_shell_pointer(sh, true, 390, 24, 1380u);
    mp_shell_pointer(sh, false, 390, 24, 1410u);
    assert(ns->prefs.preset == 1u);
    mp_shell_pointer(sh, true, 390, 24, 1460u);
    mp_shell_pointer(sh, false, 390, 24, 1490u);
    assert(ns->prefs.preset == 0u);

    /* 4. Probing radar sweep + radiation wave pulse render smoke */
    ns->snap.state = MP_NT_PROBING;
    ns->snap.progress_pct = 24u;
    sh->active_desc->on_render(&sh->ctx, ns, &fb);
    size_t lit_probe = 0u;
    uint32_t hash_probe = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, &lit_probe);
    assert(lit_probe > 2000u && hash_probe != hash_idle);

    /* 5. Active download render smoke (gradient sparkline + bloom arc + needle + bottom Stop CTA) */
    ns->snap.state = MP_NT_DOWNLOAD;
    ns->snap.rtt_ms = 34u;
    ns->snap.live_kbps = 14200u;
    ns->snap.down_kbps = 14200u;
    ns->snap.progress_pct = 62u;
    ns->snap.sample_count = 6u;
    const uint32_t samp[6] = {3800u, 7600u, 11400u, 12800u, 13900u, 14200u};
    memcpy(ns->snap.samples, samp, sizeof(samp));
    for (unsigned i = 0u; i < MP_NT_PROBES; ++i) {
        ns->snap.probes[i].ok = true;
        ns->snap.probes[i].rtt_ms = (uint16_t)(30u + i * 11u);
    }
    ns->disp_kbps = 14200.0f;

    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = start_cx, .y = start_cy, .now_ms = 1520u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_ACTION);
    sh->active_desc->on_render(&sh->ctx, ns, &fb);
    size_t lit_dl = 0u;
    uint32_t hash_dl = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, &lit_dl);
    assert(lit_dl > 2000u && hash_dl != hash_idle && hash_dl != hash_probe);

    ev.type = MP_INP_UP;
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    /* 6. Active upload render smoke */
    ns->snap.state = MP_NT_UPLOAD;
    ns->snap.up_kbps = 8600u;
    ns->snap.live_kbps = 8600u;
    ns->disp_kbps = 8600.0f;
    sh->active_desc->on_render(&sh->ctx, ns, &fb);
    size_t lit_ul = 0u;
    uint32_t hash_ul = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, &lit_ul);
    assert(lit_ul > 2000u && hash_ul != hash_dl);

    /* 7. Done state: dial center tap triggers restart; bottom-right Diag button opens Diagnostics */
    ns->snap.state = MP_NT_DONE;
    mp_shell_pointer(sh, true, NT_DIAL_CENTER_X, NT_DIAL_CENTER_Y, 1560u);
    mp_shell_pointer(sh, false, NT_DIAL_CENTER_X, NT_DIAL_CENTER_Y, 1590u);
    assert(ns->snap.state == MP_NT_OFFLINE);
    ns->snap.state = MP_NT_DONE;

    mp_shell_pointer(sh, true, diag_cx, diag_cy, 1620u);
    mp_shell_pointer(sh, false, diag_cx, diag_cy, 1650u);
    assert(ns->show_probes == true);

    mp_shell_on_ai_click(sh, 1680u);
    assert(!ns->show_probes);

    /* 8. Frosted telemetry card press + tap opens Diagnostics Sheet (k_nt_cards = {28, 354, 424, 54}) */
    const int card_cx = k_nt_cards.x + k_nt_cards.w / 2;
    const int card_cy = k_nt_cards.y + k_nt_cards.h / 2;
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = card_cx, .y = card_cy, .now_ms = 1690u};
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_STRIP);
    ev.type = MP_INP_UP;
    sh->active_desc->on_input(&sh->ctx, ns, &ev);
    assert(ns->pressed_id == NT_PRESS_NONE);

    mp_shell_pointer(sh, true, card_cx, card_cy, 1700u);
    mp_shell_pointer(sh, false, card_cx, card_cy, 1740u);
    assert(ns->show_probes == true);

    mp_shell_render(sh, &fb);
    size_t lit_diag = 0u;
    uint32_t hash_diag = fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, &lit_diag);
    assert(lit_diag > 2000u && hash_diag != hash_dl);

    sh->ctx.lang_en = true;
    ns->snap.probes[0].ok = true;
    ns->snap.probes[0].rtt_ms = 38u;
    sh->active_desc->on_render(&sh->ctx, ns, &fb);
    size_t lit_diag_en = 0u;
    (void)fb_checksum(px, (size_t)MP_LCD_W * MP_LCD_H, &lit_diag_en);
    assert(lit_diag_en > 2000u);
    sh->ctx.lang_en = false;

    mp_shell_on_ai_click(sh, 1800u);
    assert(sh->view == MP_SHELL_APP && !ns->show_probes);
    mp_shell_on_ai_click(sh, 1840u);
    assert(sh->view != MP_SHELL_APP);
    assert(ns->assets.bg_rgb565 == NULL && ns->assets.arc_raw == NULL);

    mp_shell_deinit(sh);
    free(px);
    free(sh);
}

int main(void)
{
    test_nettest_assets();

    /* Throughput math: 1 MB in 1 s = 8000 kbps */
    assert(mp_nettest_calc_kbps(1000000ULL, 1000000ULL) == 8000u);
    assert(mp_nettest_calc_kbps(0ULL, 1000000ULL) == 0u);
    assert(mp_nettest_calc_kbps(1000ULL, 500ULL) == 0u);

    /* Alias must NOT hijack beat's "测速" or settings' "wifi" */
    mp_app_id_t id = MP_APP_NONE;
    assert(mp_app_resolve_alias("测速", &id, NULL) && id == MP_APP_BEAT);
    assert(mp_app_resolve_alias("wifi", &id, NULL) && id == MP_APP_SETTINGS);
    assert(mp_app_resolve_alias("网络测速", &id, NULL) && id == MP_ID_NETTEST);

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    mp_shell_open_app(sh, MP_ID_NETTEST, 0);

    /* Offline test guard */
    mp_nettest_start(0u, false);
    mp_nt_snapshot_t snap;
    mp_nettest_snapshot(&snap);
    assert(snap.state == MP_NT_OFFLINE);
    mp_nettest_start(0u, true); /* MP_NET_OFFLINE_TEST=1 */
    mp_nettest_snapshot(&snap);
    assert(snap.state == MP_NT_OFFLINE);

    /* Privacy PIN + location helpers (verified on real mp_store_t V4) */
    assert(!mp_privacy_pin_on(&st));
    assert(!mp_privacy_hide_location(&st));
    mp_privacy_set_pin(&st, "2580", 0x12345678u);
    assert(mp_privacy_pin_on(&st));
    assert(mp_privacy_verify_pin(&st, "2580"));
    assert(!mp_privacy_verify_pin(&st, "0000"));
    mp_privacy_set_lock_on_boot(&st, true);
    assert(mp_privacy_lock_on_boot(&st));
    mp_privacy_clear_pin(&st);
    assert(!mp_privacy_pin_on(&st) && !mp_privacy_lock_on_boot(&st));

    /* AOD wake triggers lock screen when PIN is enabled */
    mp_privacy_set_pin(&st, "1357", 0x87654321u);
    st.aod_enabled = 1u;
    mp_shell_go_home(sh);
    mp_shell_on_ai_click(sh, 1000u);
    assert(sh->view == MP_SHELL_AOD);
    mp_shell_on_boot_click(sh, 1200u);
    assert(sh->lock_active);

    mp_shell_deinit(sh);
    free(sh);

    test_nettest_ui();
    printf("test_nettest PASS\n");
    return 0;
}
