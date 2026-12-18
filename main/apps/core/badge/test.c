// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_espnow.h"
#include "mp_shell.h"
#include "mp_storage_nand.h"
#include "mp_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    uint8_t last_raw[256];
    size_t last_len;
    unsigned count;
} tx_cap_t;

static void on_tx(const uint8_t src[6], const uint8_t *raw, size_t len, void *ctx)
{
    (void)src;
    tx_cap_t *c = (tx_cap_t *)ctx;
    if (len <= sizeof(c->last_raw)) {
        memcpy(c->last_raw, raw, len);
        c->last_len = len;
    }
    c->count++;
}

int main(void)
{
    char tmpl[] = "/tmp/mp_badge_test_XXXXXX";
    char *root = mkdtemp(tmpl);
    assert(root != NULL);
    mp_storage_set_host_root(root);
    assert(mp_storage_init());

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));

    /* Alias resolution */
    mp_app_id_t id = MP_APP_NONE;
    assert(mp_app_resolve_alias("个人工牌", &id, NULL) && id == MP_ID_BADGE);
    assert(mp_app_resolve_alias("交换名片", &id, NULL) && id == MP_ID_BADGE);

    mp_shell_open_app(sh, MP_ID_BADGE, 0);
    badge_state_t *bs = (badge_state_t *)sh->app_arena;
    assert(bs->prof.nick[0] != '\0');
    assert(bs->assets.theme0_rgb565 != NULL);

    /* Direct PSRAM asset lifecycle (ensure + idempotent re-ensure + release) */
    badge_assets_t probe_assets = {0};
    assert(badge_assets_ensure(&probe_assets) && probe_assets.theme0_rgb565 != NULL);
    uint16_t *probe_ptr = probe_assets.theme0_rgb565;
    assert(badge_assets_ensure(&probe_assets) && probe_assets.theme0_rgb565 == probe_ptr);
    badge_assets_release(&probe_assets);
    assert(probe_assets.theme0_rgb565 == NULL);

    /* Apply profile JSON + NAND persistence */
    assert(badge_apply_profile_json(
        "{\"nick\":\"Alice\",\"role\":\"FW;Eng\",\"bio\":\"Hello,World\",\"theme\":3,\"corner\":1,\"show_city\":1}",
        &bs->prof, &bs->prefs));
    assert(strcmp(bs->prof.nick, "Alice") == 0 && bs->prefs.theme == 3u && bs->prefs.corner == 1u);
    assert(badge_profile_save(&bs->prof));
    badge_profile_t loaded;
    memset(&loaded, 0, sizeof(loaded));
    assert(badge_profile_load(&loaded) && strcmp(loaded.nick, "Alice") == 0);

    /* Privacy hides city in MECARD QR */
    char qr[256];
    snprintf(bs->city_cache, sizeof(bs->city_cache), "Shanghai");
    badge_format_qr_payload(bs, bs->city_cache, qr, sizeof(qr));
    assert(strstr(qr, "ADR:Shanghai;") != NULL);
    assert(strstr(qr, "TITLE:FW\\;Eng;") != NULL);
    mp_privacy_set_hide_location(&st, true);
    badge_format_qr_payload(bs, mp_privacy_hide_location(&st) ? "" : bs->city_cache, qr, sizeof(qr));
    assert(strstr(qr, "Shanghai") == NULL);

    /* Desktop layout move via JSON */
    uint8_t a0 = mp_layout_at(&st, 0), a1 = mp_layout_at(&st, 1);
    assert(badge_apply_layout_json("{\"op\":\"move\",\"from\":0,\"to\":1}", &st));
    assert(mp_layout_at(&st, 0) == a1 && mp_layout_at(&st, 1) == a0);
    assert(badge_apply_layout_json("{\"op\":\"reset\"}", &st));

    /* ESP-NOW broadcast & receive from another Pocket + dedup + wallet save */
    tx_cap_t cap = {0};
    mp_espnow_sim_set_tx_hook(on_tx, &cap);
    mp_shell_go_home(sh);
    mp_shell_open_app(sh, MP_ID_BADGE, BADGE_TAB_NEARBY);
    bs = (badge_state_t *)sh->app_arena;
    assert(bs->espnow_on);
    badge_espnow_send_card(bs, "");
    assert(cap.count == 3u && cap.last_len > 18u);

    const uint8_t peer_mac[6] = {0x02, 0x4D, 0x50, 0x00, 0x00, 0x99};
    assert(mp_espnow_sim_inject(peer_mac, -48, cap.last_raw, cap.last_len));
    assert(!mp_espnow_sim_inject(peer_mac, -48, cap.last_raw, cap.last_len)); /* dedup */
    mp_espnow_poll();
    assert(bs->nearby_count == 1u && strcmp(bs->nearby[0].nick, "Alice") == 0);
    assert(badge_save_nearby_card(bs, 0u) && bs->saved_count == 1u);
    badge_card_t saved_re[BADGE_SAVED_MAX];
    uint8_t sc = 0u;
    assert(badge_cards_load(saved_re, &sc) && sc == 1u);
    badge_delete_saved_card(bs, 0u);
    assert(bs->saved_count == 0u);

    /* Factory wipe removes /nand/pocket/apps/badge */
    assert(mp_storage_app_exists("badge", "profile.json"));
    assert(mp_storage_wipe_pocket());
    assert(!mp_storage_app_exists("badge", "profile.json"));

    /* MCP status + path traversal rejected */
    char reply[160];
    assert(badge_mcp(&sh->ctx, bs, "status", 0, NULL, reply, sizeof(reply)));
    assert(strstr(reply, "\"nick\":\"Alice\"") != NULL);
    assert(!mp_storage_app_write("..", "evil", "x", 1u));

    mp_shell_go_home(sh);
    mp_espnow_status_t es;
    mp_espnow_get_status(&es);
    assert(!es.active);

    /* Tactile pressed-state, swipe/flip navigation, theme cycling & render checks */
    mp_shell_open_app(sh, MP_ID_BADGE, 0);
    bs = (badge_state_t *)sh->app_arena;
    assert(sh->active_desc && sh->active_desc->on_input && sh->active_desc->on_tick);

    /* Press down on updated Card hitboxes -> move out clears pressed_id; UP does not switch tab */
    mp_input_evt_t ev = {.type = MP_INP_DOWN, .x = 50, .y = 54, .now_ms = 940u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_CARD_BACK && bs->tab == BADGE_TAB_CARD);
    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .x = 50, .y = 54, .now_ms = 950u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_NONE);

    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 108, .y = 416, .now_ms = 960u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_CARD_ACT_QR);
    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .x = 108, .y = 416, .now_ms = 970u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);

    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 372, .y = 416, .now_ms = 980u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_CARD_ACT_EDIT);
    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .x = 372, .y = 416, .now_ms = 990u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);

    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 240, .y = 416, .now_ms = 1000u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_CARD_ACT_NEARBY && bs->tab == BADGE_TAB_CARD);
    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = 240, .y = 200, .now_ms = 1020u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_NONE);
    ev = (mp_input_evt_t){.type = MP_INP_UP, .x = 240, .y = 416, .now_ms = 1040u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_CARD);

    /* Tap top-right QR pill flips to QR; tap Flip pill returns to Card */
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 424, .y = 56, .now_ms = 1060u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->pressed_id == BADGE_BTN_CARD_QR_PILL);
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 424, .y = 56, .now_ms = 1080u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_QR && bs->qr_size > 0);
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 120, .y = 408, .now_ms = 1090u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_CARD);

    /* Tap card body flips to QR; tap Flip pill returns to Card */
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 240, .y = 200, .now_ms = 1100u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_QR && bs->qr_size > 0);
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 120, .y = 408, .now_ms = 1600u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_CARD);

    /* Long-press and double-tap cycle designer themes */
    uint8_t th0 = bs->prefs.theme;
    ev = (mp_input_evt_t){.type = MP_INP_LONG_PRESS, .x = 240, .y = 200, .now_ms = 2000u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->prefs.theme == (uint8_t)((th0 + 1u) % BADGE_THEME_COUNT));
    ev = (mp_input_evt_t){.type = MP_INP_DOUBLE_TAP, .x = 240, .y = 200, .now_ms = 2300u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->prefs.theme == (uint8_t)((th0 + 2u) % BADGE_THEME_COUNT));

    /* Swipe navigation respects left-edge guard (ev->x - ev->dx <= 36) */
    ev = (mp_input_evt_t){.type = MP_INP_SWIPE_RIGHT, .x = 140, .y = 240, .dx = 120, .now_ms = 2500u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_CARD);
    ev = (mp_input_evt_t){.type = MP_INP_SWIPE_LEFT, .x = 100, .y = 240, .dx = -220, .now_ms = 2600u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_NEARBY && bs->nearby_sub == 0u);
    ev = (mp_input_evt_t){.type = MP_INP_SWIPE_LEFT, .x = 100, .y = 240, .dx = -200, .now_ms = 2700u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_EDIT);
    ev = (mp_input_evt_t){.type = MP_INP_SWIPE_RIGHT, .x = 300, .y = 240, .dx = 180, .now_ms = 2800u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_NEARBY);
    ev = (mp_input_evt_t){.type = MP_INP_SWIPE_RIGHT, .x = 300, .y = 240, .dx = 180, .now_ms = 2900u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_CARD);
    ev = (mp_input_evt_t){.type = MP_INP_SWIPE_RIGHT, .x = 320, .y = 240, .dx = 180, .now_ms = 3000u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->tab == BADGE_TAB_NEARBY && bs->nearby_sub == 1u);

    /* Wallet kinetic scroll with 6 saved cards + full render sweep across all themes/tabs */
    for (uint8_t i = 0u; i < 6u; ++i) {
        memset(&bs->saved[i], 0, sizeof(bs->saved[i]));
        bs->saved[i].mac[5] = (uint8_t)(0x10u + i);
        bs->saved[i].theme = (uint8_t)(i % BADGE_THEME_COUNT);
        snprintf(bs->saved[i].nick, sizeof(bs->saved[i].nick), "Peer %u", (unsigned)i);
        snprintf(bs->saved[i].role, sizeof(bs->saved[i].role), "Builder");
        snprintf(bs->saved[i].contact, sizeof(bs->saved[i].contact), "peer%u@mosaico.ai", (unsigned)i);
    }
    bs->saved_count = 6u;
    assert(badge_wallet_max_scroll(bs) > 0);
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 240, .y = 280, .now_ms = 3100u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = 240, .y = 200, .dy = -80, .now_ms = 3120u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    ev = (mp_input_evt_t){.type = MP_INP_UP, .x = 240, .y = 200, .dy = -80, .now_ms = 3140u};
    sh->active_desc->on_input(&sh->ctx, bs, &ev);
    assert(bs->wallet_scroll > 0);

    uint16_t *pixels = calloc(MP_LCD_W * MP_LCD_H, sizeof(uint16_t));
    assert(pixels != NULL);
    mp_canvas_t fb;
    mp_canvas_init(&fb, pixels, MP_LCD_W, MP_LCD_H);

    /* Lazy asset load in render_card + default 'M' sculpted emblem + full render sweep */
    badge_assets_release(&bs->assets);
    assert(bs->assets.theme0_rgb565 == NULL);
    badge_profile_defaults(&bs->prof, false);
    bs->prefs.theme = 0u;
    bs->prefs.flags |= BADGE_F_SHOW_CITY;
    snprintf(bs->city_cache, sizeof(bs->city_cache), "Shanghai");
    bs->tab = BADGE_TAB_CARD;
    badge_render(&sh->ctx, bs, &fb);
    assert(bs->assets.theme0_rgb565 != NULL);
    assert(pixels[44 * MP_LCD_W + 240] == bs->assets.theme0_rgb565[44 * MP_LCD_W + 240]);
    assert(pixels[210 * MP_LCD_W + 107] != bs->assets.theme0_rgb565[210 * MP_LCD_W + 107]);

    snprintf(bs->prof.nick, sizeof(bs->prof.nick), "Alice");
    for (uint8_t t = 0u; t < BADGE_THEME_COUNT; ++t) {
        bs->prefs.theme = t;
        bs->prefs.corner = (uint8_t)(t % BADGE_CORNER_COUNT);
        badge_render(&sh->ctx, bs, &fb);
        assert(pixels[240 * MP_LCD_W + 240] != MP_C_BG || pixels[60 * MP_LCD_W + 240] != MP_C_BG);
    }
    bs->tab = BADGE_TAB_QR;
    badge_render(&sh->ctx, bs, &fb);
    bs->tab = BADGE_TAB_NEARBY;
    bs->nearby_sub = 0u;
    badge_render(&sh->ctx, bs, &fb);
    bs->nearby_sub = 1u;
    badge_render(&sh->ctx, bs, &fb);
    bs->view_saved_idx = 0;
    badge_render(&sh->ctx, bs, &fb);
    bs->view_saved_idx = -1;
    bs->tab = BADGE_TAB_EDIT;
    badge_render(&sh->ctx, bs, &fb);
    free(pixels);

    mp_shell_go_home(sh);
    assert(bs->assets.theme0_rgb565 == NULL);
    mp_shell_deinit(sh);
    free(sh);
    mp_storage_deinit();
    mp_espnow_sim_set_tx_hook(NULL, NULL);
    printf("test_badge PASS\n");
    return 0;
}
