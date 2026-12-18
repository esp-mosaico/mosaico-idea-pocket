// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_espnow.h"
#include "mp_shell.h"
#include "mp_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_engine_rules(void)
{
    uc_game_t g;
    uc_game_reset(&g, 42u);
    assert(uc_game_add_player(&g, "A", NULL, true) == 0);
    assert(uc_game_add_player(&g, "B", NULL, true) == 1);
    assert(!uc_game_start(&g, 1u, false, 0u, 30u)); /* min 3 players */
    assert(uc_game_add_player(&g, "C", NULL, true) == 2);
    assert(uc_game_add_player(&g, "D", NULL, true) == 3);
    assert(uc_game_start(&g, 1u, false, 1u, 30u));
    assert(g.phase == UC_PH_REVEAL);
    int spy = -1;
    for (int i = 0; i < 4; ++i) if (g.p[i].role == UC_ROLE_SPY) spy = i;
    assert(spy >= 0);

    /* Force 2-way tie (A and B each get 2 votes) -> tiebreak */
    uc_game_begin_vote(&g);
    assert(!uc_game_cast_vote(&g, 0, 0)); /* cannot self-vote */
    assert(uc_game_cast_vote(&g, 0, 1));
    assert(!uc_game_cast_vote(&g, 0, 2)); /* no double vote */
    assert(uc_game_cast_vote(&g, 1, 0));
    assert(uc_game_cast_vote(&g, 2, 0));
    assert(uc_game_cast_vote(&g, 3, 1));
    assert(uc_game_all_voted(&g));
    assert(!uc_game_tally(&g, 30u));
    assert(g.phase == UC_PH_TIEBREAK && g.tie_mask == 0x03u);
    assert(!uc_game_cast_vote(&g, 2, 3)); /* cannot vote non-tied player */
    assert(uc_game_cast_vote(&g, 0, 1));
    assert(uc_game_cast_vote(&g, 1, 0));
    assert(uc_game_cast_vote(&g, 2, 1));
    assert(uc_game_cast_vote(&g, 3, 1));
    assert(uc_game_tally(&g, 30u));
    assert(!g.p[1].alive);

    /* Second scenario: eliminate spy immediately -> civilians win */
    uc_game_reset(&g, 99u);
    for (int i = 0; i < 3; ++i) {
        char n[4] = {(char)('A' + i), 0};
        assert(uc_game_add_player(&g, n, NULL, true) == i);
    }
    assert(uc_game_start(&g, 1u, false, 0u, 30u));
    spy = -1;
    for (int i = 0; i < 3; ++i) if (g.p[i].role == UC_ROLE_SPY) spy = i;
    int other = (spy + 1) % 3;
    uc_game_begin_vote(&g);
    assert(uc_game_cast_vote(&g, (uint8_t)spy, (uint8_t)other));
    assert(uc_game_cast_vote(&g, (uint8_t)((spy + 1) % 3), (uint8_t)spy));
    assert(uc_game_cast_vote(&g, (uint8_t)((spy + 2) % 3), (uint8_t)spy));
    assert(uc_game_tally(&g, 30u));
    assert(g.phase == UC_PH_RESULT && g.winner == UC_WIN_CIV);
}

typedef struct {
    uc_state_t *host;
    uc_state_t *client;
    uint8_t host_mac[6];
    uint8_t client_mac[6];
    bool host_sending;
} relay_t;

static void relay_tx(const uint8_t src[6], const uint8_t *raw, size_t len, void *ctx)
{
    (void)src;
    relay_t *r = (relay_t *)ctx;
    uc_state_t *dst = r->host_sending ? r->client : r->host;
    const uint8_t *dmac = r->host_sending ? r->client_mac : r->host_mac;
    const uint8_t *smac = r->host_sending ? r->host_mac : r->client_mac;
    /* Re-target simulated MAC briefly and decode payload through real mp_espnow framing. */
    mp_espnow_sim_set_mac(dmac);
    mp_espnow_rx_cb_t saved_cb = uc_espnow_on_rx;
    mp_espnow_release(MP_ESPNOW_APP_UNDERCOVER);
    mp_espnow_acquire(MP_ESPNOW_APP_UNDERCOVER, saved_cb, dst);
    if (mp_espnow_sim_inject(smac, -42, raw, len)) mp_espnow_poll();
    mp_espnow_sim_set_mac(smac);
    mp_espnow_release(MP_ESPNOW_APP_UNDERCOVER);
    mp_espnow_acquire(MP_ESPNOW_APP_UNDERCOVER, saved_cb, r->host_sending ? r->host : r->client);
}

static void step_ms(mp_shell_t *sh, uint32_t *now, uint32_t ms)
{
    *now += ms;
    mp_shell_tick(sh, *now, ms);
}

static void tap_at(mp_shell_t *sh, uint32_t *now, int16_t x, int16_t y)
{
    step_ms(sh, now, 400u);
    mp_shell_pointer(sh, true, x, y, *now);
    step_ms(sh, now, 30u);
    mp_shell_pointer(sh, false, x, y, *now);
}

static void assert_rendered(mp_shell_t *sh, mp_canvas_t *fb, const uint16_t *px)
{
    mp_shell_render(sh, fb);
    assert(fb->dirty_valid);
    bool any = false;
    for (size_t i = 0u; i < 480u * 480u; ++i) {
        if (px[i] != MP_C_BG) { any = true; break; }
    }
    assert(any);
}

static void test_assets_lifecycle(void)
{
    uc_assets_t a;
    memset(&a, 0, sizeof(a));
    assert(uc_assets_ensure(&a));
    assert(a.bg_rgb565 != NULL);
    assert(a.deck_raw != NULL && a.deck_rgb565 != NULL && a.deck_alpha != NULL);
    assert(a.card_raw != NULL && a.card_rgb565 != NULL && a.card_alpha != NULL);

    uint16_t *bg0 = a.bg_rgb565;
    uint8_t *dk0 = a.deck_raw;
    uint8_t *cd0 = a.card_raw;
    assert(uc_assets_ensure(&a));
    assert(a.bg_rgb565 == bg0 && a.deck_raw == dk0 && a.card_raw == cd0);

    uc_assets_release(&a);
    assert(a.bg_rgb565 == NULL && a.deck_raw == NULL && a.card_raw == NULL);
    assert(a.deck_rgb565 == NULL && a.deck_alpha == NULL);
    assert(a.card_rgb565 == NULL && a.card_alpha == NULL);
    uc_assets_release(&a);
}

static void test_ui_flow_and_render_smoke(mp_shell_t *sh)
{
    assert(UC_BOX_MENU_SCRUB(0).x == 78 && UC_BOX_MENU_SCRUB(0).y == 262);
    assert(UC_BOX_MENU_SCRUB(0).w == 54 && UC_BOX_MENU_SCRUB(0).h == 42);
    assert(UC_BOX_MENU_META.x == 44 && UC_BOX_MENU_META.y == 306 &&
           UC_BOX_MENU_META.w == 392 && UC_BOX_MENU_META.h == 28);
    assert(UC_BOX_MENU_PLAY.x == 88 && UC_BOX_MENU_PLAY.y == 342 &&
           UC_BOX_MENU_PLAY.w == 304 && UC_BOX_MENU_PLAY.h == 54);
    assert(UC_BOX_MENU_ESPNOW.x == 28 && UC_BOX_MENU_ESPNOW.y == 412 &&
           UC_BOX_MENU_ESPNOW.w == 206 && UC_BOX_MENU_ESPNOW.h == 46);
    assert(UC_BOX_MENU_WEB.x == 246 && UC_BOX_MENU_WEB.y == 412 &&
           UC_BOX_MENU_WEB.w == 206 && UC_BOX_MENU_WEB.h == 46);

    uint16_t *px = calloc(480u * 480u, sizeof(uint16_t));
    assert(px != NULL);
    mp_canvas_t fb;
    mp_canvas_init(&fb, px, 480, 480);

    uint32_t now = 1000u;
    mp_shell_tick(sh, now, 16u);
    mp_shell_open_app(sh, MP_ID_UNDERCOVER, 0u);
    assert(sh->active_app == MP_ID_UNDERCOVER);
    uc_state_t *uc = (uc_state_t *)sh->app_arena;
    assert(uc->mode == UC_MODE_MENU && uc->prefs.player_count == 4u && uc->pressed_id == UC_HIT_NONE);
    assert(uc->assets.bg_rgb565 != NULL && uc->assets.deck_rgb565 != NULL && uc->assets.card_rgb565 != NULL);
    assert_rendered(sh, &fb, px);

    /* Menu 1-tap player scrubber (3..8) + spring pop + meta link + multiplayer bar */
    uint8_t init_gleam = uc->spy_gleam_seat;
    for (int k = 0; k < 14; ++k) step_ms(sh, &now, 200u);
    assert(uc->anim_t > 0.0f && uc->spy_gleam_seat != init_gleam);
    assert_rendered(sh, &fb, px);

    mp_box_t p5_box = UC_BOX_MENU_SCRUB(2); /* 5 players */
    int16_t p5_x = (int16_t)(p5_box.x + p5_box.w / 2);
    int16_t p5_y = (int16_t)(p5_box.y + p5_box.h / 2);
    step_ms(sh, &now, 400u);
    mp_shell_pointer(sh, true, p5_x, p5_y, now);
    assert(uc->pressed_id == UC_HIT_MENU_P5);
    assert_rendered(sh, &fb, px);
    step_ms(sh, &now, 30u);
    mp_shell_pointer(sh, false, p5_x, p5_y, now);
    assert(uc->pressed_id == UC_HIT_NONE && uc->prefs.player_count == 5u && uc->seat_pop_ms > 0u);
    assert_rendered(sh, &fb, px);
    for (int k = 0; k < 2; ++k) step_ms(sh, &now, 150u);
    assert(uc->seat_pop_ms == 0u);

    /* Quick 1-tap scrub to 8P and back to 5P */
    mp_box_t p8_box = UC_BOX_MENU_SCRUB(5);
    tap_at(sh, &now, (int16_t)(p8_box.x + p8_box.w / 2), (int16_t)(p8_box.y + p8_box.h / 2));
    assert(uc->prefs.player_count == 8u);
    tap_at(sh, &now, p5_x, p5_y);
    assert(uc->prefs.player_count == 5u);

    /* Meta line opens Rules & back; top-right Rules capsule opens Rules & back */
    tap_at(sh, &now, (int16_t)(UC_BOX_MENU_META.x + UC_BOX_MENU_META.w / 2),
           (int16_t)(UC_BOX_MENU_META.y + UC_BOX_MENU_META.h / 2));
    assert(uc->mode == UC_MODE_PASS && uc->g.phase == UC_PH_SETUP);
    assert_rendered(sh, &fb, px);
    tap_at(sh, &now, 36, 28);
    assert(uc->mode == UC_MODE_MENU);

    tap_at(sh, &now, 420, 28);
    assert(uc->mode == UC_MODE_PASS && uc->g.phase == UC_PH_SETUP);
    tap_at(sh, &now, 36, 28);
    assert(uc->mode == UC_MODE_MENU);

    /* 1-tap instant deal -> Card arrival burst -> Hold-to-reveal -> Speak -> Vote -> Result */
    int16_t play_x = (int16_t)(UC_BOX_MENU_PLAY.x + UC_BOX_MENU_PLAY.w / 2);
    int16_t play_y = (int16_t)(UC_BOX_MENU_PLAY.y + UC_BOX_MENU_PLAY.h / 2);
    step_ms(sh, &now, 400u);
    mp_shell_pointer(sh, true, play_x, play_y, now);
    assert(uc->pressed_id == UC_HIT_MENU_PLAY);
    step_ms(sh, &now, 30u);
    mp_shell_pointer(sh, false, play_x, play_y, now);
    assert(uc->mode == UC_MODE_PASS && uc->g.phase == UC_PH_REVEAL && uc->g.count == 5u);
    assert(uc->deal_anim_ms > 0u);
    assert_rendered(sh, &fb, px);
    for (int k = 0; k < 2; ++k) step_ms(sh, &now, 150u);
    assert(uc->deal_anim_ms == 0u);

    step_ms(sh, &now, 400u);
    mp_shell_pointer(sh, true, 240, 220, now);
    assert(uc->holding_reveal && !uc->reveal_open);
    step_ms(sh, &now, 240u);
    assert(!uc->reveal_open);
    assert_rendered(sh, &fb, px);
    step_ms(sh, &now, 240u);
    assert(uc->reveal_open && uc->reveal_seen && uc->reveal_flash_ms > 0u);
    assert_rendered(sh, &fb, px);
    for (int k = 0; k < 2; ++k) step_ms(sh, &now, 150u);
    assert(uc->reveal_flash_ms == 0u);
    assert_rendered(sh, &fb, px);
    step_ms(sh, &now, 30u);
    mp_shell_pointer(sh, false, 240, 220, now);
    assert(!uc->holding_reveal && !uc->reveal_open);

    int16_t rnext_x = (int16_t)(UC_BOX_REVEAL_NEXT.x + UC_BOX_REVEAL_NEXT.w / 2);
    int16_t rnext_y = (int16_t)(UC_BOX_REVEAL_NEXT.y + UC_BOX_REVEAL_NEXT.h / 2);
    for (uint8_t i = 0u; i < 5u; ++i) tap_at(sh, &now, rnext_x, rnext_y);
    assert(uc->g.phase == UC_PH_SPEAK);
    for (int k = 0; k < 6; ++k) step_ms(sh, &now, 200u);
    assert(uc->g.speak_left_s == 44u);
    assert_rendered(sh, &fb, px);

    int16_t svote_x = (int16_t)(UC_BOX_SPEAK_VOTE.x + UC_BOX_SPEAK_VOTE.w / 2);
    int16_t svote_y = (int16_t)(UC_BOX_SPEAK_VOTE.y + UC_BOX_SPEAK_VOTE.h / 2);
    tap_at(sh, &now, svote_x, svote_y);
    assert(uc->g.phase == UC_PH_VOTE);
    assert_rendered(sh, &fb, px);

    uint8_t spy = 0u;
    for (uint8_t i = 0u; i < uc->g.count; ++i) {
        if (uc->g.p[i].role == UC_ROLE_SPY) { spy = i; break; }
    }
    for (uint8_t v = 0u; v < 5u && uc->g.phase == UC_PH_VOTE; ++v) {
        uint8_t target = (uc->cursor_idx == spy) ? (uint8_t)((spy + 1u) % 5u) : spy;
        mp_box_t sb = UC_BOX_SEAT(target);
        int16_t sx = (int16_t)(sb.x + sb.w / 2);
        int16_t sy = (int16_t)(sb.y + sb.h / 2);
        step_ms(sh, &now, 400u);
        mp_shell_pointer(sh, true, sx, sy, now);
        assert(uc->pressed_id == (int8_t)(UC_HIT_SEAT_0 + target));
        if (v == 0u) assert_rendered(sh, &fb, px);
        step_ms(sh, &now, 30u);
        mp_shell_pointer(sh, false, sx, sy, now);
    }
    assert(uc->g.phase == UC_PH_RESULT && uc->g.winner == UC_WIN_CIV);
    assert_rendered(sh, &fb, px);

    /* Play Again -> Back to Menu -> Unified ESP-NOW Scan -> Create Room */
    int16_t again_x = (int16_t)(UC_BOX_RES_AGAIN.x + UC_BOX_RES_AGAIN.w / 2);
    int16_t again_y = (int16_t)(UC_BOX_RES_AGAIN.y + UC_BOX_RES_AGAIN.h / 2);
    tap_at(sh, &now, again_x, again_y);
    assert(uc->g.phase == UC_PH_REVEAL && uc->g.count == 5u);
    tap_at(sh, &now, 36, 28);
    assert(uc->mode == UC_MODE_MENU);

    int16_t en_x = (int16_t)(UC_BOX_MENU_ESPNOW.x + UC_BOX_MENU_ESPNOW.w / 2);
    int16_t en_y = (int16_t)(UC_BOX_MENU_ESPNOW.y + UC_BOX_MENU_ESPNOW.h / 2);
    step_ms(sh, &now, 400u);
    mp_shell_pointer(sh, true, en_x, en_y, now);
    assert(uc->pressed_id == UC_HIT_MENU_ESPNOW);
    assert_rendered(sh, &fb, px);
    step_ms(sh, &now, 30u);
    mp_shell_pointer(sh, false, en_x, en_y, now);
    assert(uc->mode == UC_MODE_ESPNOW && !uc->en_is_host && uc->g.phase == UC_PH_SETUP);
    assert_rendered(sh, &fb, px);
    tap_at(sh, &now, 240, 405);
    assert(uc->mode == UC_MODE_ESPNOW && uc->en_is_host && uc->g.count == 1u);
    assert_rendered(sh, &fb, px);
    tap_at(sh, &now, 36, 28);
    assert(uc->mode == UC_MODE_MENU);

    /* Bottom split bar right half: Phone QR room */
    int16_t web_x = (int16_t)(UC_BOX_MENU_WEB.x + UC_BOX_MENU_WEB.w / 2);
    int16_t web_y = (int16_t)(UC_BOX_MENU_WEB.y + UC_BOX_MENU_WEB.h / 2);
    step_ms(sh, &now, 400u);
    mp_shell_pointer(sh, true, web_x, web_y, now);
    assert(uc->pressed_id == UC_HIT_MENU_WEB);
    assert_rendered(sh, &fb, px);
    step_ms(sh, &now, 30u);
    mp_shell_pointer(sh, false, web_x, web_y, now);
    assert(uc->mode == UC_MODE_WEB && uc->g.phase == UC_PH_SETUP);
    assert_rendered(sh, &fb, px);

    mp_shell_go_home(sh);
    assert(uc->assets.bg_rgb565 == NULL && uc->assets.deck_raw == NULL && uc->assets.card_raw == NULL);
    free(px);
}

int main(void)
{
    test_engine_rules();
    test_assets_lifecycle();
    assert(uc_words_count() >= 90u);

    /* Alias + shell smoke */
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    mp_app_id_t id = MP_APP_NONE;
    assert(mp_app_resolve_alias("谁是卧底", &id, NULL) && id == MP_ID_UNDERCOVER);
    assert(mp_app_resolve_alias("卧底", &id, NULL) && id == MP_ID_UNDERCOVER);

    /* ESP-NOW virtual 2-Pocket handshake (beacon -> join -> word deal) */
    uc_state_t *host = calloc(1, sizeof(*host));
    uc_state_t *cli = calloc(1, sizeof(*cli));
    assert(host && cli);
    host->mode = cli->mode = UC_MODE_ESPNOW;
    host->espnow_on = cli->espnow_on = true;
    host->en_is_host = true;
    snprintf(host->my_nick, sizeof(host->my_nick), "Host");
    snprintf(cli->my_nick, sizeof(cli->my_nick), "Guest");
    uc_game_reset(&host->g, 77u);
    uc_game_reset(&cli->g, 88u);
    relay_t rel = {
        .host = host, .client = cli,
        .host_mac = {0x02, 0, 0, 0, 0, 1},
        .client_mac = {0x02, 0, 0, 0, 0, 2},
        .host_sending = true,
    };
    const uint8_t bot_mac[6] = {0x02, 0, 0, 0, 0, 3};
    assert(uc_game_add_player(&host->g, "Host", rel.host_mac, true) == 0);
    assert(uc_game_add_player(&host->g, "Bot", bot_mac, false) == 1);

    mp_espnow_sim_set_mac(rel.host_mac);
    mp_espnow_sim_set_tx_hook(relay_tx, &rel);
    assert(mp_espnow_acquire(MP_ESPNOW_APP_UNDERCOVER, uc_espnow_on_rx, host));
    uc_espnow_host_beacon(host);
    assert(cli->room_count == 1u && cli->rooms[0].room_code == host->g.room_code);

    rel.host_sending = false;
    mp_espnow_sim_set_mac(rel.client_mac);
    uc_espnow_client_join(cli, 0u);
    assert(host->g.count == 3u);

    rel.host_sending = true;
    mp_espnow_sim_set_mac(rel.host_mac);
    assert(uc_game_start(&host->g, 1u, false, 0u, 30u));
    uc_espnow_host_send_words(host, false);
    assert(cli->en_have_word && cli->en_my_idx == 2);

    mp_espnow_stop_all();
    mp_espnow_sim_set_tx_hook(NULL, NULL);
    free(host);
    free(cli);
    test_ui_flow_and_render_smoke(sh);
    mp_shell_deinit(sh);
    free(sh);
    printf("test_undercover PASS\n");
    return 0;
}
