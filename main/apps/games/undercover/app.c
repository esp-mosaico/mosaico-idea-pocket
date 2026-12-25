// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_audio.h"
#include "mp_hw_bridge.h"
#include "mp_json_tiny.h"
#include "mp_storage_nand.h"
#include "mp_store.h"

#include <stdio.h>
#include <string.h>

static void ensure_qr(uc_state_t *st, const char *text)
{
    const char *t = text ? text : "";
    if (st->qr_size == UC_QR_SIZE && strcmp(st->qr_text, t) == 0) return;
    st->qr_size = 0;
    st->qr_text[0] = '\0';
    if (t[0] && mp_hw_qr_render(t, UC_QR_SIZE, st->qr_bits, UC_QR_STRIDE)) {
        snprintf(st->qr_text, sizeof(st->qr_text), "%s", t);
        st->qr_size = UC_QR_SIZE;
    }
}

static void stop_transports(uc_state_t *st)
{
    if (st->espnow_on) {
        mp_espnow_release(MP_ESPNOW_APP_UNDERCOVER);
        st->espnow_on = false;
    }
    uc_web_stop(st);
}

static void clamp_spy_for_players(uc_prefs_t *p)
{
    if (p->player_count < UC_MIN_PLAYERS) p->player_count = UC_MIN_PLAYERS;
    if (p->player_count > UC_MAX_PLAYERS) p->player_count = UC_MAX_PLAYERS;
    uint8_t max_spy = (uint8_t)((p->player_count - 1u) / 2u);
    if (p->spy_count < 1u) p->spy_count = 1u;
    if (p->spy_count > max_spy) p->spy_count = max_spy;
}

static void load_my_nick(uc_state_t *st, bool en)
{
    char buf[512];
    size_t len = 0u;
    if (mp_storage_app_read("badge", "profile.json", buf, sizeof(buf) - 1u, &len) && len > 0u) {
        buf[len] = '\0';
        if (mp_json_get_str(buf, "nick", st->my_nick, sizeof(st->my_nick)) && st->my_nick[0]) return;
    }
    uint8_t mac[6];
    mp_espnow_get_mac(mac);
    snprintf(st->my_nick, sizeof(st->my_nick), "%s-%02X%02X", en ? "Pkt" : "玩家", mac[4], mac[5]);
}

static void record_win_once(mp_ctx_t *ctx, uc_state_t *st)
{
    if (st->stats_recorded || st->g.phase != UC_PH_RESULT) return;
    st->stats_recorded = true;
    st->prefs.games++;
    if (st->g.winner == UC_WIN_CIV) st->prefs.civ_wins++;
    else if (st->g.winner == UC_WIN_SPY) st->prefs.spy_wins++;
    else if (st->g.winner == UC_WIN_BLANK) st->prefs.blank_wins++;
    if (ctx) (void)mp_app_save(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
}

static void enter_pass_mode(uc_state_t *st)
{
    stop_transports(st);
    st->mode = UC_MODE_PASS;
    uc_game_reset(&st->g, st->now_ms ^ 0x13579BDFu);
    st->stats_recorded = false;
    st->reveal_open = false;
    st->holding_reveal = false;
    st->reveal_seen = false;
    st->pressed_id = UC_HIT_NONE;
}

static void enter_espnow_mode(uc_state_t *st, bool as_host, bool en)
{
    stop_transports(st);
    load_my_nick(st, en);
    if (st->prefs.espnow_ch >= 1u && st->prefs.espnow_ch <= 13u) {
        mp_espnow_set_offline_channel(st->prefs.espnow_ch);
    }
    st->mode = UC_MODE_ESPNOW;
    st->en_is_host = as_host;
    st->en_joined = as_host;
    st->en_my_idx = as_host ? 0 : -1;
    st->en_have_word = false;
    st->en_my_voted = false;
    st->room_count = 0u;
    st->stats_recorded = false;
    st->reveal_open = false;
    st->holding_reveal = false;
    st->reveal_seen = false;
    st->pressed_id = UC_HIT_NONE;
    uc_game_reset(&st->g, st->now_ms ^ 0x2468ACE1u);
    st->espnow_on = mp_espnow_acquire(MP_ESPNOW_APP_UNDERCOVER, uc_espnow_on_rx, st);
    mp_espnow_get_status(&st->en_st);
    if (as_host) {
        uint8_t mac[6];
        mp_espnow_get_mac(mac);
        (void)uc_game_add_player(&st->g, st->my_nick, mac, true);
        st->last_beacon_ms = st->now_ms - 2000u;
    }
}

static void enter_web_mode(mp_ctx_t *ctx, uc_state_t *st, bool hotspot)
{
    stop_transports(st);
    st->mode = UC_MODE_WEB;
    st->web_hotspot = hotspot;
    st->qr_size = 0;
    st->qr_text[0] = '\0';
    st->stats_recorded = false;
    st->reveal_open = false;
    st->holding_reveal = false;
    st->reveal_seen = false;
    st->pressed_id = UC_HIT_NONE;
    uc_game_reset(&st->g, st->now_ms ^ 0xCAFEBABEu);
    if (!uc_web_start(st, hotspot, ctx && ctx->lang_en)) {
        if (ctx && ctx->toast) {
            ctx->toast(ctx, hotspot ? (ctx->lang_en ? "Hotspot unavailable" : "无法开启热点")
                                    : (ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi"));
        }
    }
}

static void start_match(mp_ctx_t *ctx, uc_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    clamp_spy_for_players(&st->prefs);
    if (st->mode == UC_MODE_PASS) {
        uc_game_reset(&st->g, st->now_ms ^ st->g.rng);
        for (uint8_t i = 0u; i < st->prefs.player_count; ++i) {
            char nm[16];
            snprintf(nm, sizeof(nm), en ? "P%u" : "%u号", (unsigned)(i + 1u));
            (void)uc_game_add_player(&st->g, nm, NULL, true);
        }
    }
    if (!uc_game_start(&st->g, st->prefs.spy_count, st->prefs.blank_on != 0u,
                       st->prefs.cat, st->prefs.speak_sec)) {
        if (ctx && ctx->toast) ctx->toast(ctx, en ? "Need 3-8 players" : "至少需要 3 人开局");
        return;
    }
    st->cursor_idx = 0u;
    st->reveal_open = false;
    st->holding_reveal = false;
    st->reveal_seen = false;
    st->deal_anim_ms = 260u;
    st->reveal_flash_ms = 0u;
    st->pressed_id = UC_HIT_NONE;
    st->stats_recorded = false;
    st->en_my_voted = false;
    st->sec_accum_ms = 0u;
    if (st->mode == UC_MODE_ESPNOW && st->en_is_host) {
        uc_espnow_host_send_words(st, en);
        uc_espnow_host_broadcast_state(st);
    } else if (st->mode == UC_MODE_WEB) {
        uc_web_sync(st, en);
    }
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
}

static void advance_after_vote_check(mp_ctx_t *ctx, uc_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    if (!uc_game_all_voted(&st->g)) return;
    bool resolved = uc_game_tally(&st->g, st->prefs.speak_sec);
    st->pressed_id = UC_HIT_NONE;
    if (!resolved) {
        /* Entered tiebreak round */
        st->en_my_voted = false;
        if (st->mode == UC_MODE_PASS) {
            for (uint8_t i = 0u; i < st->g.count; ++i) {
                if (st->g.p[i].alive) { st->cursor_idx = i; break; }
            }
        }
        if (ctx && ctx->toast) ctx->toast(ctx, en ? "Tie! Revote tied players" : "平票！加赛重投");
    } else if (st->g.phase == UC_PH_RESULT) {
        record_win_once(ctx, st);
        if (st->mode == UC_MODE_ESPNOW && st->en_is_host) uc_espnow_host_send_result(st, en);
    } else if (ctx && ctx->toast && st->g.last_elim >= 0) {
        char msg[48];
        snprintf(msg, sizeof(msg), en ? "%s eliminated!" : "%s 被投出局！",
                 st->g.p[st->g.last_elim].nick);
        ctx->toast(ctx, msg);
    }
    if (st->mode == UC_MODE_ESPNOW && st->en_is_host) uc_espnow_host_broadcast_state(st);
    else if (st->mode == UC_MODE_WEB) uc_web_sync(st, en);
}

static bool can_hold_word(const uc_state_t *st, mp_box_t *out_box)
{
    if (st->g.phase == UC_PH_REVEAL && st->mode != UC_MODE_WEB) {
        if (out_box) *out_box = UC_BOX_DOSSIER;
        return true;
    }
    if (st->mode == UC_MODE_ESPNOW && (st->en_is_host || st->en_have_word) &&
        st->g.phase == UC_PH_SPEAK) {
        if (out_box) *out_box = UC_BOX_SPEAK_RING;
        return true;
    }
    return false;
}

static int8_t uc_hit_test(const uc_state_t *st, int x, int y)
{
    if (mp_box_hit(UC_BOX_HDR_BACK, x, y)) return UC_HIT_BACK;

    if (st->mode == UC_MODE_MENU) {
        if (mp_box_hit(UC_BOX_HDR_RIGHT, x, y)) return UC_HIT_HDR_RIGHT;
        for (uint8_t i = 0u; i <= (uint8_t)(UC_MAX_PLAYERS - UC_MIN_PLAYERS); ++i) {
            if (mp_box_hit(UC_BOX_MENU_SCRUB(i), x, y)) return (int8_t)(UC_HIT_MENU_P3 + i);
        }
        if (mp_box_hit(UC_BOX_MENU_META, x, y)) return UC_HIT_MENU_META;
        if (mp_box_hit(UC_BOX_MENU_PLAY, x, y)) return UC_HIT_MENU_PLAY;
        if (mp_box_hit(UC_BOX_MENU_ESPNOW, x, y)) return UC_HIT_MENU_ESPNOW;
        if (mp_box_hit(UC_BOX_MENU_WEB, x, y)) return UC_HIT_MENU_WEB;
        return UC_HIT_NONE;
    }

    bool is_host = (st->mode == UC_MODE_PASS || st->mode == UC_MODE_WEB ||
                    (st->mode == UC_MODE_ESPNOW && st->en_is_host));

    if (st->g.phase == UC_PH_SETUP) {
        if (st->mode == UC_MODE_PASS) {
            uint8_t max_spy = (uint8_t)((st->prefs.player_count - 1u) / 2u);
            if (mp_box_hit(UC_BOX_PASS_PMINUS, x, y) && st->prefs.player_count > UC_MIN_PLAYERS) return UC_HIT_PASS_PMINUS;
            if (mp_box_hit(UC_BOX_PASS_PPLUS, x, y) && st->prefs.player_count < UC_MAX_PLAYERS) return UC_HIT_PASS_PPLUS;
            if (mp_box_hit(UC_BOX_PASS_SMINUS, x, y) && st->prefs.spy_count > 1u) return UC_HIT_PASS_SMINUS;
            if (mp_box_hit(UC_BOX_PASS_SPLUS, x, y) && st->prefs.spy_count < max_spy) return UC_HIT_PASS_SPLUS;
            if (mp_box_hit(UC_BOX_PASS_BLANK, x, y)) return UC_HIT_PASS_BLANK;
            if (mp_box_hit(UC_BOX_PASS_CAT, x, y)) return UC_HIT_PASS_CAT;
            if (mp_box_hit(UC_BOX_PASS_START, x, y)) return UC_HIT_PASS_START;
        } else if (st->mode == UC_MODE_ESPNOW) {
            if (mp_box_hit(UC_BOX_HDR_RIGHT, x, y) && !st->en_st.sta_bound) return UC_HIT_HDR_RIGHT;
            if (st->en_is_host) {
                if (mp_box_hit(UC_BOX_EN_CTA, x, y) && st->g.count >= UC_MIN_PLAYERS) return UC_HIT_EN_START;
            } else if (!st->en_joined) {
                for (uint8_t i = 0u; i < st->room_count && i < 3u; ++i) {
                    if (mp_box_hit(UC_BOX_EN_ROOM(i), x, y)) return (int8_t)(UC_HIT_EN_ROOM0 + i);
                }
                if (mp_box_hit(UC_BOX_EN_CTA, x, y)) return UC_HIT_EN_CREATE;
            }
        } else if (st->mode == UC_MODE_WEB) {
            if (mp_box_hit(UC_BOX_HDR_RIGHT, x, y)) return UC_HIT_HDR_RIGHT;
            if (st->http_st.ap_active && mp_box_hit(UC_BOX_WEB_QRTAG, x, y)) return UC_HIT_WEB_QRTAG;
            if (st->http_st.ap_active && mp_box_hit(UC_BOX_WEB_QR, x, y)) return UC_HIT_WEB_QR;
            if (mp_box_hit(UC_BOX_WEB_START, x, y) && st->g.count >= UC_MIN_PLAYERS) return UC_HIT_WEB_START;
        }
        return UC_HIT_NONE;
    }

    if (st->g.phase == UC_PH_REVEAL) {
        if ((st->mode == UC_MODE_PASS || st->mode == UC_MODE_WEB || is_host) &&
            mp_box_hit(UC_BOX_REVEAL_NEXT, x, y)) {
            return UC_HIT_REVEAL_NEXT;
        }
        return UC_HIT_NONE;
    }

    if (st->g.phase == UC_PH_SPEAK && is_host) {
        if (mp_box_hit(UC_BOX_SPEAK_NEXT, x, y)) return UC_HIT_SPEAK_NEXT;
        if (mp_box_hit(UC_BOX_SPEAK_VOTE, x, y)) return UC_HIT_SPEAK_VOTE;
        return UC_HIT_NONE;
    }

    if (st->g.phase == UC_PH_VOTE || st->g.phase == UC_PH_TIEBREAK) {
        if (st->mode != UC_MODE_WEB) {
            bool already_voted = (st->mode == UC_MODE_ESPNOW &&
                                  (st->en_my_voted ||
                                   (st->en_my_idx >= 0 && st->en_my_idx < (int8_t)st->g.count &&
                                    st->g.p[st->en_my_idx].vote_target >= 0)));
            for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
                if (!mp_box_hit(UC_BOX_SEAT(i), x, y)) continue;
                bool alive = st->g.p[i].alive;
                bool tie_ok = (st->g.phase != UC_PH_TIEBREAK) || ((st->g.tie_mask & (1u << i)) != 0u);
                bool self = (st->mode == UC_MODE_PASS && i == st->cursor_idx) ||
                            (st->mode == UC_MODE_ESPNOW && (int)i == st->en_my_idx);
                if (!already_voted && alive && tie_ok && !self) return (int8_t)(UC_HIT_SEAT_0 + i);
                return UC_HIT_NONE;
            }
        }
        if (is_host && st->mode != UC_MODE_PASS && mp_box_hit(UC_BOX_VOTE_TALLY, x, y)) {
            return UC_HIT_VOTE_TALLY;
        }
        return UC_HIT_NONE;
    }

    if (st->g.phase == UC_PH_RESULT) {
        if (is_host) {
            if (mp_box_hit(UC_BOX_RES_HOME, x, y)) return UC_HIT_RES_HOME;
            if (mp_box_hit(UC_BOX_RES_AGAIN, x, y)) return UC_HIT_RES_AGAIN;
        } else if (mp_box_hit(UC_BOX_RES_SINGLE, x, y)) {
            return UC_HIT_RES_HOME;
        }
    }
    return UC_HIT_NONE;
}

static void uc_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    uc_state_t *st = (uc_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->pressed_id = UC_HIT_NONE;
    st->now_ms = ctx ? ctx->now_ms : 0u;
    if (ctx) (void)mp_app_read(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
    if (st->prefs.version != UC_PREF_VERSION) {
        memset(&st->prefs, 0, sizeof(st->prefs));
        st->prefs.version = UC_PREF_VERSION;
        st->prefs.player_count = 4u;
        st->prefs.spy_count = 1u;
        st->prefs.speak_sec = 45u;
        st->prefs.espnow_ch = MP_ESPNOW_DEFAULT_CHANNEL;
    }
    clamp_spy_for_players(&st->prefs);
    st->mode = UC_MODE_MENU;
    st->en_my_idx = -1;
    st->spy_gleam_seat = (uint8_t)(1u % st->prefs.player_count);
    st->spy_gleam_ms = 0u;
    uc_game_reset(&st->g, st->now_ms);
    (void)uc_assets_ensure(&st->assets);
    if (tab == 1u) enter_pass_mode(st);
    else if (tab == 2u) enter_espnow_mode(st, false, ctx && ctx->lang_en);
    else if (tab == 3u) enter_web_mode(ctx, st, true);
}

static void uc_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    uc_state_t *st = (uc_state_t *)state;
    if (!st) return;
    stop_transports(st);
    uc_assets_release(&st->assets);
}

static void on_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    uc_state_t *st = (uc_state_t *)state;
    if (!ctx) return;
    st->now_ms = ctx->now_ms;
    bool en = ctx->lang_en;

    float dt_s = (float)dt_ms * 0.001f;
    if (dt_s > 0.05f) dt_s = 0.05f;
    st->pulse_phase += dt_s * 2.6f;
    if (st->pulse_phase >= 6.28318531f) st->pulse_phase -= 6.28318531f;
    st->anim_t += dt_s;
    if (st->anim_t >= 3600.0f) st->anim_t -= 3600.0f;

    uint16_t step_u16 = (dt_ms > 1000u) ? 1000u : (uint16_t)dt_ms;
    st->deal_anim_ms = (st->deal_anim_ms > step_u16) ? (uint16_t)(st->deal_anim_ms - step_u16) : 0u;
    st->seat_pop_ms = (st->seat_pop_ms > step_u16) ? (uint16_t)(st->seat_pop_ms - step_u16) : 0u;
    st->reveal_flash_ms = (st->reveal_flash_ms > step_u16) ? (uint16_t)(st->reveal_flash_ms - step_u16) : 0u;

    if (st->mode == UC_MODE_MENU) {
        uint16_t gleam_dt = (dt_ms > 2400u) ? 2400u : (uint16_t)dt_ms;
        st->spy_gleam_ms = (uint16_t)(st->spy_gleam_ms + gleam_dt);
        if (st->spy_gleam_ms >= 2400u) {
            st->spy_gleam_ms %= 2400u;
            uint8_t n = st->prefs.player_count ? st->prefs.player_count : 4u;
            uint8_t step = (n > 3u) ? (uint8_t)(1u + (st->spy_gleam_seat % (n - 1u))) : 1u;
            st->spy_gleam_seat = (uint8_t)((st->spy_gleam_seat + step) % n);
        }
    }

    if (st->holding_reveal && !st->reveal_open &&
        (uint32_t)(st->now_ms - st->hold_start_ms) >= 450u) {
        st->reveal_open = true;
        st->reveal_seen = true;
        st->reveal_flash_ms = 240u;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }

    if (st->espnow_on) {
        mp_espnow_poll();
        mp_espnow_get_status(&st->en_st);
        if (st->en_is_host) {
            if (st->g.phase == UC_PH_SETUP && (uint32_t)(st->now_ms - st->last_beacon_ms) >= 1500u) {
                st->last_beacon_ms = st->now_ms;
                uc_espnow_host_beacon(st);
            }
            if ((uint32_t)(st->now_ms - st->last_state_tx_ms) >= 3000u) {
                st->last_state_tx_ms = st->now_ms;
                uc_espnow_host_broadcast_state(st);
            }
            advance_after_vote_check(ctx, st);
        } else {
            uint8_t w = 0u;
            for (uint8_t i = 0u; i < st->room_count; ++i) {
                if ((uint32_t)(st->now_ms - st->rooms[i].seen_ms) <= 12000u) {
                    if (w != i) st->rooms[w] = st->rooms[i];
                    w++;
                }
            }
            st->room_count = w;
            if (st->g.phase == UC_PH_RESULT) record_win_once(ctx, st);
        }
    }

    if (st->web_on) {
        mp_transfer_http_poll();
        mp_transfer_http_get_status(&st->http_st);
        if (st->http_st.running) {
            if (st->http_st.ap_active && !st->http_st.ap_ssid[0]) {
                st->qr_size = 0;
            } else if (st->http_st.ap_active && st->web_show_wifi_qr && st->http_st.ap_ssid[0]) {
                char wqr[128];
                snprintf(wqr, sizeof(wqr), "WIFI:T:WPA;S:%s;P:%s;;",
                         st->http_st.ap_ssid, st->http_st.ap_pass);
                ensure_qr(st, wqr);
            } else {
                ensure_qr(st, st->http_st.ap_active ? "http://192.168.4.1/" : st->http_st.qr_url);
            }
        } else {
            st->qr_size = 0;
        }
        if (uc_web_consume(st, en)) {
            advance_after_vote_check(ctx, st);
        }
    }

    bool is_host = (st->mode == UC_MODE_PASS || st->mode == UC_MODE_WEB ||
                    (st->mode == UC_MODE_ESPNOW && st->en_is_host));
    if (is_host && st->g.phase == UC_PH_SPEAK && st->g.speak_left_s > 0u) {
        st->sec_accum_ms += dt_ms;
        if (st->sec_accum_ms >= 1000u) {
            st->sec_accum_ms -= 1000u;
            st->g.speak_left_s--;
            if (st->g.speak_left_s == 0u && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_ALERT);
        }
    }
}

static bool on_back(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    uc_state_t *st = (uc_state_t *)state;
    if (st->mode == UC_MODE_MENU) return false;
    stop_transports(st);
    st->mode = UC_MODE_MENU;
    st->reveal_open = false;
    st->holding_reveal = false;
    st->reveal_seen = false;
    st->pressed_id = UC_HIT_NONE;
    return true;
}

static void on_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    uc_state_t *st = (uc_state_t *)state;
    if (!ctx || !ev) return;
    bool en = ctx->lang_en;
    mp_box_t hold_box = {0, 0, 0, 0};
    bool can_hold = can_hold_word(st, &hold_box);

    if (ev->type == MP_INP_DOWN) {
        st->pressed_id = uc_hit_test(st, ev->x, ev->y);
        if (can_hold && mp_box_hit(hold_box, ev->x, ev->y)) {
            st->holding_reveal = true;
            st->hold_start_ms = st->now_ms;
        }
        return;
    }
    if (ev->type == MP_INP_MOVE) {
        if (st->pressed_id != UC_HIT_NONE && uc_hit_test(st, ev->x, ev->y) != st->pressed_id) {
            st->pressed_id = UC_HIT_NONE;
        }
        if (st->holding_reveal && (!can_hold || !mp_box_hit(hold_box, ev->x, ev->y))) {
            st->holding_reveal = false;
            st->reveal_open = false;
            st->reveal_flash_ms = 0u;
        }
        return;
    }
    if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
        st->pressed_id = UC_HIT_NONE;
        st->holding_reveal = false;
        st->reveal_open = false;
        st->reveal_flash_ms = 0u;
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK && st->mode == UC_MODE_ESPNOW && !st->en_is_host &&
        st->room_count > 0u && !st->en_joined) {
        uc_espnow_client_join(st, 0u);
        return;
    }
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    int x = ev->x, y = ev->y;
    int8_t hit = uc_hit_test(st, x, y);
    st->pressed_id = UC_HIT_NONE;

    if (hit == UC_HIT_BACK) {
        if (!on_back(ctx, st)) ctx->go_home(ctx);
        return;
    }

    if (st->mode == UC_MODE_MENU) {
        if (hit == UC_HIT_HDR_RIGHT || hit == UC_HIT_MENU_META) {
            enter_pass_mode(st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (hit >= UC_HIT_MENU_P3 && hit <= UC_HIT_MENU_P8) {
            uint8_t next_cnt = (uint8_t)(UC_MIN_PLAYERS + (uint8_t)(hit - UC_HIT_MENU_P3));
            st->prefs.player_count = next_cnt;
            clamp_spy_for_players(&st->prefs);
            st->seat_pop_ms = 220u;
            if (st->prefs.player_count > 0u) st->spy_gleam_seat %= st->prefs.player_count;
            (void)mp_app_save(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (hit == UC_HIT_MENU_PLAY) {
            clamp_spy_for_players(&st->prefs);
            (void)mp_app_save(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
            st->mode = UC_MODE_PASS;
            start_match(ctx, st);
        } else if (hit == UC_HIT_MENU_ESPNOW) {
            enter_espnow_mode(st, false, en);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (hit == UC_HIT_MENU_WEB) {
            bool online = ctx->sensors && ctx->sensors->wifi_online;
            enter_web_mode(ctx, st, !online);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    bool is_host = (st->mode == UC_MODE_PASS || st->mode == UC_MODE_WEB ||
                    (st->mode == UC_MODE_ESPNOW && st->en_is_host));

    if (st->g.phase == UC_PH_SETUP) {
        if (st->mode == UC_MODE_PASS) {
            if (hit == UC_HIT_PASS_PMINUS) {
                st->prefs.player_count--;
                clamp_spy_for_players(&st->prefs);
            } else if (hit == UC_HIT_PASS_PPLUS) {
                st->prefs.player_count++;
                clamp_spy_for_players(&st->prefs);
            } else if (hit == UC_HIT_PASS_SMINUS) {
                st->prefs.spy_count--;
            } else if (hit == UC_HIT_PASS_SPLUS) {
                st->prefs.spy_count++;
            } else if (hit == UC_HIT_PASS_BLANK) {
                st->prefs.blank_on = st->prefs.blank_on ? 0u : 1u;
            } else if (hit == UC_HIT_PASS_CAT) {
                st->prefs.cat = (uint8_t)((st->prefs.cat + 1u) % UC_CAT_COUNT);
            } else if (hit == UC_HIT_PASS_START) {
                clamp_spy_for_players(&st->prefs);
                (void)mp_app_save(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
                start_match(ctx, st);
                return;
            } else {
                return;
            }
            (void)mp_app_save(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->mode == UC_MODE_ESPNOW) {
            if (hit == UC_HIT_HDR_RIGHT) {
                uint8_t ch = (st->prefs.espnow_ch == 1u) ? 6u : (st->prefs.espnow_ch == 6u ? 11u : 1u);
                st->prefs.espnow_ch = ch;
                mp_espnow_set_offline_channel(ch);
                mp_espnow_get_status(&st->en_st);
                (void)mp_app_save(ctx, MP_ID_UNDERCOVER, &st->prefs, sizeof(st->prefs));
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (st->en_is_host) {
                if (mp_box_hit(UC_BOX_EN_CTA, x, y)) start_match(ctx, st);
            } else if (!st->en_joined) {
                if (hit >= UC_HIT_EN_ROOM0 && hit <= UC_HIT_EN_ROOM2) {
                    uc_espnow_client_join(st, (uint8_t)(hit - UC_HIT_EN_ROOM0));
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                } else if (hit == UC_HIT_EN_CREATE) {
                    enter_espnow_mode(st, true, en);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            }
        } else if (st->mode == UC_MODE_WEB) {
            if (hit == UC_HIT_HDR_RIGHT) {
                enter_web_mode(ctx, st, !st->web_hotspot);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else if (hit == UC_HIT_WEB_QR || hit == UC_HIT_WEB_QRTAG) {
                st->web_show_wifi_qr = !st->web_show_wifi_qr;
                st->qr_size = 0;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else if (mp_box_hit(UC_BOX_WEB_START, x, y)) {
                (void)uc_web_consume(st, en);
                start_match(ctx, st);
            }
        }
        return;
    }

    if (st->g.phase == UC_PH_REVEAL) {
        if (hit == UC_HIT_REVEAL_NEXT) {
            if (st->mode == UC_MODE_PASS) {
                st->reveal_open = false;
                st->holding_reveal = false;
                st->reveal_seen = false;
                st->reveal_flash_ms = 0u;
                if (st->cursor_idx + 1u < st->g.count) {
                    st->cursor_idx++;
                    st->deal_anim_ms = 180u;
                } else {
                    uc_game_begin_speak(&st->g, st->prefs.speak_sec);
                }
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else if (is_host) {
                uc_game_begin_speak(&st->g, st->prefs.speak_sec);
                if (st->mode == UC_MODE_ESPNOW) uc_espnow_host_broadcast_state(st);
                else uc_web_sync(st, en);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
        }
        return;
    }

    if (st->g.phase == UC_PH_SPEAK && is_host) {
        if (hit == UC_HIT_SPEAK_NEXT) {
            uc_game_next_speaker(&st->g, st->prefs.speak_sec);
            if (st->mode == UC_MODE_ESPNOW) uc_espnow_host_broadcast_state(st);
            else uc_web_sync(st, en);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (hit == UC_HIT_SPEAK_VOTE) {
            uc_game_begin_vote(&st->g);
            st->en_my_voted = false;
            for (uint8_t i = 0u; i < st->g.count; ++i) {
                if (st->g.p[i].alive) { st->cursor_idx = i; break; }
            }
            if (st->mode == UC_MODE_ESPNOW) uc_espnow_host_broadcast_state(st);
            else uc_web_sync(st, en);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        return;
    }

    if (st->g.phase == UC_PH_VOTE || st->g.phase == UC_PH_TIEBREAK) {
        if (hit >= UC_HIT_SEAT_0 && hit <= UC_HIT_SEAT_7) {
            uint8_t target = (uint8_t)(hit - UC_HIT_SEAT_0);
            if (st->mode == UC_MODE_PASS) {
                if (uc_game_cast_vote(&st->g, st->cursor_idx, target)) {
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    if (uc_game_all_voted(&st->g)) {
                        advance_after_vote_check(ctx, st);
                    } else {
                        for (uint8_t k = 1u; k <= st->g.count; ++k) {
                            uint8_t nx = (uint8_t)((st->cursor_idx + k) % st->g.count);
                            if (st->g.p[nx].alive && st->g.p[nx].vote_target < 0) {
                                st->cursor_idx = nx;
                                break;
                            }
                        }
                    }
                }
            } else if (st->mode == UC_MODE_ESPNOW) {
                if (st->en_is_host && st->en_my_idx >= 0) {
                    if (uc_game_cast_vote(&st->g, (uint8_t)st->en_my_idx, target)) {
                        st->en_my_voted = true;
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                        uc_espnow_host_broadcast_state(st);
                        advance_after_vote_check(ctx, st);
                    }
                } else if (!st->en_is_host && st->en_joined && st->en_my_idx >= 0) {
                    uc_espnow_client_vote(st, target);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        }
        if (hit == UC_HIT_VOTE_TALLY && is_host && st->mode != UC_MODE_PASS) {
            if (st->mode == UC_MODE_WEB) (void)uc_web_consume(st, en);
            if (uc_game_tally(&st->g, st->prefs.speak_sec)) {
                if (st->g.phase == UC_PH_RESULT) {
                    record_win_once(ctx, st);
                    if (st->mode == UC_MODE_ESPNOW) uc_espnow_host_send_result(st, en);
                }
            } else {
                st->en_my_voted = false;
            }
            if (st->mode == UC_MODE_ESPNOW) uc_espnow_host_broadcast_state(st);
            else uc_web_sync(st, en);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        if (st->mode == UC_MODE_WEB) {
            for (uint8_t i = 0u; i < st->g.count && i < UC_MAX_PLAYERS; ++i) {
                if (mp_box_hit(UC_BOX_SEAT(i), x, y)) {
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
                    if (ctx->toast) ctx->toast(ctx, en ? "Vote on phone webpage" : "请在手机网页端投票");
                    break;
                }
            }
        }
        return;
    }

    if (st->g.phase == UC_PH_RESULT) {
        if (hit == UC_HIT_RES_AGAIN && is_host) {
            start_match(ctx, st);
        } else if (hit == UC_HIT_RES_HOME) {
            (void)on_back(ctx, st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }
}

const mp_app_desc_t mp_app_undercover = {
    MP_INFO_UNDERCOVER,
    .flags = MP_APP_FLAG_GAME_PAUSE_ON_ALERT,
    .state_size = sizeof(uc_state_t),
    .on_enter = uc_enter,
    .on_exit = uc_exit,
    .on_tick = on_tick,
    .on_render = uc_render,
    .on_input = on_input,
    .on_back = on_back,
    .on_mcp_cmd = uc_mcp,
};
