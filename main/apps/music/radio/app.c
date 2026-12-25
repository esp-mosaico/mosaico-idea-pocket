// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_compact_ui.h"
#include "mp_shell.h"
#include "mp_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const mp_radio_station_t *current_list(const radio_state_t *st, uint8_t *out_cnt)
{
    if (st->list_sub == 1u) {
        if (out_cnt) *out_cnt = st->fav_count;
        return st->favs;
    }
    if (out_cnt) *out_cnt = st->snap.count;
    return st->snap.stations;
}

static void play_selected(mp_ctx_t *ctx, radio_state_t *st)
{
    uint8_t cnt = 0u;
    const mp_radio_station_t *list = current_list(st, &cnt);
    if (cnt == 0u) return;
    int idx = mp_clampi(st->selected_idx, 0, (int)cnt - 1);
    st->selected_idx = idx;
    radio_service_play(ctx, &list[idx]);
    mp_radio_net_snapshot(&st->snap);
}

static void toggle_play_or_fetch(mp_ctx_t *ctx, radio_state_t *st)
{
    uint8_t cnt = 0u;
    (void)current_list(st, &cnt);
    if (st->snap.play_state == MP_RADIO_STOPPED || st->snap.play_state == MP_RADIO_ERR) {
        if (cnt > 0u) {
            play_selected(ctx, st);
        } else if (st->list_sub == 0u) {
            bool online = ctx->sensors && ctx->sensors->wifi_online;
            if (!online) {
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Wi-Fi offline" : "请先连接 Wi-Fi");
            } else {
                radio_service_request_fetch(ctx, &st->prefs, true);
                mp_radio_net_snapshot(&st->snap);
            }
        }
    } else {
        radio_service_toggle_pause(ctx);
        mp_radio_net_snapshot(&st->snap);
    }
}

static void step_station(mp_ctx_t *ctx, radio_state_t *st, int delta)
{
    uint8_t cnt = 0u;
    (void)current_list(st, &cnt);
    if (cnt == 0u) return;
    st->selected_idx = (st->selected_idx + delta + (int)cnt) % (int)cnt;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    play_selected(ctx, st);
}

static void switch_tab(mp_ctx_t *ctx, radio_state_t *st, radio_tab_t next)
{
    if (st->tab == next) return;
    st->tab = next;
    st->dragging = false;
    st->dial_moved = false;
    st->drag_source = 0u;
    st->list_dragging = false;
    st->list_moved = false;
    st->list_did_drag = false;
    st->list_motion = (mp_scroll_t){0};
    st->pressed_id = RAD_HIT_NONE;
    if (next == RADIO_TAB_LIST) {
        uint8_t cnt = 0u;
        (void)current_list(st, &cnt);
        int max_s = rad_list_max_scroll(cnt);
        int target = st->selected_idx * RAD_LIST_ROW_PITCH - RAD_LIST_ROW_PITCH;
        st->list_scroll = (int16_t)mp_clampi(target, 0, max_s);
    }
    if (ctx) mp_shell_feedback(ctx);
}

static void sync_selected_to_playing(radio_state_t *st, bool snap_dial)
{
    if (!st->snap.playing_url[0]) return;
    for (uint8_t i = 0u; i < st->snap.count; ++i) {
        if (strcmp(st->snap.stations[i].url, st->snap.playing_url) == 0) {
            st->list_sub = 0u;
            st->selected_idx = (int)i;
            if (snap_dial) st->dial_pos = (float)i;
            return;
        }
    }
    for (uint8_t i = 0u; i < st->fav_count; ++i) {
        if (strcmp(st->favs[i].url, st->snap.playing_url) == 0) {
            st->list_sub = 1u;
            st->selected_idx = (int)i;
            if (snap_dial) st->dial_pos = (float)i;
            return;
        }
    }
}

static int list_row_at(const radio_state_t *st, int x, int y)
{
    if (x < 20 || x >= 458 || y < RAD_LIST_VIEW_TOP || y >= RAD_LIST_VIEW_BOT) return -1;
    int rel = y - RAD_LIST_TOP + st->list_scroll;
    if (rel < 0) return -1;
    int row = rel / RAD_LIST_ROW_PITCH;
    int in_row = rel % RAD_LIST_ROW_PITCH;
    if (in_row >= RAD_LIST_ROW_H) return -1;
    uint8_t cnt = 0u;
    (void)current_list(st, &cnt);
    return (row >= 0 && row < (int)cnt) ? row : -1;
}

static int8_t hit_id_at(const radio_state_t *st, int x, int y)
{
    if (st->tab == RADIO_TAB_TUNER) {
        if (mp_box_hit(rad_box_back(), x, y)) return RAD_HIT_BACK;
        if (mp_box_hit(rad_box_capsule(), x, y)) return RAD_HIT_CAPSULE;
        if (mp_box_hit(rad_box_fav(), x, y)) return RAD_HIT_FAV;
        if (mp_box_hit(rad_box_dial(), x, y)) return RAD_HIT_DIAL;
        if (mp_box_hit(rad_box_knob(), x, y)) return RAD_HIT_KNOB;
        if (mp_box_hit(rad_box_list_btn(), x, y)) return RAD_HIT_LIST_BTN;
        if (mp_box_hit(rad_box_prev(), x, y)) return RAD_HIT_PREV;
        if (mp_box_hit(rad_box_play(), x, y)) return RAD_HIT_PLAY;
        if (mp_box_hit(rad_box_next(), x, y)) return RAD_HIT_NEXT;
        if (mp_box_hit(rad_box_city_btn(), x, y)) return RAD_HIT_CITY_BTN;
        return RAD_HIT_NONE;
    }
    if (st->tab == RADIO_TAB_LIST) {
        if (mp_compact_hit_back(x, y)) return RAD_HIT_BACK;
        if (mp_compact_hit_right(x, y)) return RAD_HIT_REFRESH;
        int lt = mp_compact_tab_at(x, y, 2);
        if (lt == 0) return RAD_HIT_LTAB_0;
        if (lt == 1) return RAD_HIT_LTAB_1;
        int row = list_row_at(st, x, y);
        if (row >= 0 && row < (int)MP_RADIO_MAX_STATIONS) return (int8_t)(RAD_HIT_ROW_BASE + row);
        return RAD_HIT_NONE;
    }
    /* RADIO_TAB_CITY */
    if (mp_compact_hit_back(x, y)) return RAD_HIT_BACK;
    if (mp_compact_hit_right(x, y)) return RAD_HIT_AUTO_CITY;
    for (int i = 0; i < (int)MP_RADIO_CAT_COUNT; ++i) {
        if (mp_box_hit(rad_box_cat_chip(i), x, y)) return (int8_t)(RAD_HIT_CAT_BASE + i);
    }
    unsigned ccnt = mp_radio_preset_city_count();
    for (unsigned i = 0u; i < ccnt && i < 8u; ++i) {
        if (mp_box_hit(rad_box_city_chip((int)i), x, y)) return (int8_t)(RAD_HIT_CITY_BASE + (int)i);
    }
    return RAD_HIT_NONE;
}

static void apply_filter_and_fetch(mp_ctx_t *ctx, radio_state_t *st,
                                   uint8_t cat, uint8_t city_idx, bool auto_city)
{
    st->prefs.cat = cat;
    st->prefs.city_idx = city_idx;
    if (auto_city) st->prefs.flags |= RADIO_F_AUTO_CITY;
    else st->prefs.flags &= (uint8_t)~RADIO_F_AUTO_CITY;
    st->list_sub = 0u;
    st->selected_idx = 0;
    st->dial_pos = 0.0f;
    st->list_scroll = 0;
    (void)mp_app_save(ctx, MP_ID_RADIO, &st->prefs, sizeof(st->prefs));
    radio_service_request_fetch(ctx, &st->prefs, true);
    mp_radio_net_snapshot(&st->snap);
    switch_tab(ctx, st, RADIO_TAB_TUNER);
}

static void radio_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    radio_state_t *st = (radio_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->pressed_id = RAD_HIT_NONE;
    if (ctx) (void)mp_app_read(ctx, MP_ID_RADIO, &st->prefs, sizeof(st->prefs));
    if (st->prefs.version != RADIO_PREF_VERSION) {
        memset(&st->prefs, 0, sizeof(st->prefs));
        st->prefs.version = RADIO_PREF_VERSION;
        st->prefs.cat = MP_RADIO_CAT_LOCAL;
        st->prefs.flags = RADIO_F_AUTO_CITY;
    }
    if (st->prefs.cat >= MP_RADIO_CAT_COUNT) st->prefs.cat = MP_RADIO_CAT_CHINESE;
    if (tab <= (uint8_t)RADIO_TAB_CITY) st->tab = (radio_tab_t)tab;
    radio_favs_load(st->favs, &st->fav_count);
    mp_radio_net_snapshot(&st->snap);
    if (st->snap.cat_state == MP_RADIO_CAT_IDLE || st->snap.active_cat != st->prefs.cat) {
        radio_service_request_fetch(ctx, &st->prefs, false);
        mp_radio_net_snapshot(&st->snap);
    }
    sync_selected_to_playing(st, true);
    (void)radio_assets_ensure(&st->assets);
}

static void radio_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    radio_state_t *st = (radio_state_t *)state;
    if (!st) return;
    radio_assets_release(&st->assets);
}

static void on_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    radio_state_t *st = (radio_state_t *)state;
    uint32_t dt = dt_ms ? dt_ms : 16u;
    if (dt > 100u) dt = 100u;
    st->anim_ms += dt;
    st->anim_phase += (float)dt * 0.004f;
    if (st->anim_phase >= 62.83185f) st->anim_phase -= 62.83185f;

    char prev_url[192];
    snprintf(prev_url, sizeof(prev_url), "%s", st->snap.playing_url);
    mp_radio_net_snapshot(&st->snap);
    if (!st->dragging && st->snap.playing_url[0] &&
        strcmp(prev_url, st->snap.playing_url) != 0) {
        sync_selected_to_playing(st, false);
    }
    uint8_t cnt = 0u;
    (void)current_list(st, &cnt);
    if (cnt > 0u && st->selected_idx >= (int)cnt) st->selected_idx = 0;
    if (cnt == 0u) st->selected_idx = 0;
    if (st->pending_autoplay && cnt > 0u) {
        st->pending_autoplay = false;
        play_selected(ctx, st);
    }

    if (!st->dragging) {
        float target = (cnt > 0u) ? (float)mp_clampi(st->selected_idx, 0, (int)cnt - 1) : 0.0f;
        float diff = target - st->dial_pos;
        if (rad_fabsf(diff) < 0.003f) {
            st->dial_pos = target;
        } else {
            float k = mp_clampf((float)dt * 0.016f, 0.08f, 0.45f);
            st->dial_pos += diff * k;
        }
    }

    float vu_target = 0.0f;
    if (st->snap.play_state == MP_RADIO_PLAYING) {
        float base = mp_clampf((float)st->snap.vu_level / 12000.0f, 0.36f, 0.96f);
        float mod = 0.72f + 0.28f * mp_sinf(st->anim_phase * 4.3f) * mp_cosf(st->anim_phase * 1.9f);
        vu_target = mp_clampf(base * mod, 0.18f, 0.98f);
    } else if (st->snap.play_state == MP_RADIO_BUFFERING ||
               st->snap.play_state == MP_RADIO_CONNECTING) {
        vu_target = 0.20f + 0.14f * (0.5f + 0.5f * mp_sinf(st->anim_phase * 3.5f));
    }
    float k_vu = (vu_target > st->vu_smooth)
                     ? mp_clampf((float)dt * 0.020f, 0.12f, 0.45f)
                     : mp_clampf((float)dt * 0.008f, 0.05f, 0.22f);
    st->vu_smooth += (vu_target - st->vu_smooth) * k_vu;
    if (st->vu_smooth < 0.005f && vu_target == 0.0f) st->vu_smooth = 0.0f;

    if (st->tab == RADIO_TAB_LIST && !st->list_dragging) {
        int max_s = rad_list_max_scroll(cnt);
        if (st->list_scroll > max_s) st->list_scroll = (int16_t)max_s;
        uint32_t now = (ctx && ctx->now_ms) ? ctx->now_ms : st->anim_ms;
        (void)mp_ui_scroll_coast(&st->list_motion, &st->list_scroll, max_s, now);
    }
}

static bool on_back(mp_ctx_t *ctx, void *state)
{
    radio_state_t *st = (radio_state_t *)state;
    if (st->tab != RADIO_TAB_TUNER) {
        switch_tab(ctx, st, RADIO_TAB_TUNER);
        return true;
    }
    return false;
}

static void on_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    radio_state_t *st = (radio_state_t *)state;
    if (!ctx || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        toggle_play_or_fetch(ctx, st);
        return;
    }

    uint32_t ev_now = ev->now_ms ? ev->now_ms : (ctx->now_ms ? ctx->now_ms : st->anim_ms);

    if (ev->type == MP_INP_DOWN) {
        st->pressed_id = hit_id_at(st, ev->x, ev->y);
        st->drag_start_x = ev->x;
        st->drag_start_y = ev->y;
        if (st->tab == RADIO_TAB_TUNER && mp_box_hit(rad_box_dial(), ev->x, ev->y)) {
            st->dragging = true;
            st->drag_source = 1u;
            st->dial_moved = false;
            st->dial_anchor_idx = st->selected_idx;
            return;
        }
        if (st->tab == RADIO_TAB_TUNER && mp_box_hit(rad_box_knob(), ev->x, ev->y)) {
            st->dragging = true;
            st->drag_source = 2u;
            st->dial_moved = false;
            st->dial_anchor_idx = st->selected_idx;
            st->knob_last_x = ev->x;
            st->knob_last_y = ev->y;
            mp_shell_feedback(ctx);
            return;
        }
        if (st->tab == RADIO_TAB_LIST && ev->y >= RAD_LIST_VIEW_TOP && ev->y < RAD_LIST_VIEW_BOT) {
            st->list_dragging = true;
            st->list_moved = false;
            st->list_did_drag = false;
            st->drag_base_scroll = st->list_scroll;
            st->list_motion = (mp_scroll_t){.sampled_ms = ev_now};
        }
        if (st->pressed_id != RAD_HIT_NONE) mp_shell_feedback(ctx);
        return;
    }

    if (ev->type == MP_INP_MOVE) {
        int dx = ev->x - st->drag_start_x;
        int dy = ev->y - st->drag_start_y;
        if (st->dragging) {
            if (!st->dial_moved && (abs(dx) >= 6 || abs(dy) >= 8)) {
                st->dial_moved = true;
                st->pressed_id = RAD_HIT_NONE;
            }
            uint8_t cnt = 0u;
            (void)current_list(st, &cnt);
            float lo = (cnt > 0u) ? 0.0f : -8.0f;
            float hi = (cnt > 0u) ? (float)(cnt - 1u) : 8.0f;
            if (st->drag_source == 2u) {
                float prx = (float)(st->knob_last_x - RAD_KNOB_CX);
                float pry = (float)(st->knob_last_y - RAD_KNOB_CY);
                float crx = (float)(ev->x - RAD_KNOB_CX);
                float cry = (float)(ev->y - RAD_KNOB_CY);
                int sdy = ev->y - st->knob_last_y;
                st->knob_last_x = ev->x;
                st->knob_last_y = ev->y;
                float pr2 = prx * prx + pry * pry;
                float cr2 = crx * crx + cry * cry;
                float d_pos = 0.0f;
                if (pr2 >= 256.0f && cr2 >= 256.0f) {
                    float cross = prx * cry - pry * crx;
                    float dot = prx * crx + pry * cry;
                    d_pos = mp_atan2f(cross, dot) / 0.78f;
                } else {
                    d_pos = (float)(-sdy) / 36.0f;
                }
                st->dial_pos = mp_clampf(st->dial_pos + d_pos, lo, hi);
            } else {
                float pps = rad_px_per_station(cnt > 0u ? cnt : 10u);
                st->dial_pos = mp_clampf((float)st->dial_anchor_idx + (float)(st->drag_start_x - ev->x) / pps,
                                          lo, hi);
            }
            if (cnt > 0u) {
                int next = mp_clampi((int)(st->dial_pos + 0.5f), 0, (int)cnt - 1);
                if (next != st->selected_idx) {
                    mp_shell_detent(ctx, st->selected_idx, next, 1, 0, (int)cnt - 1);
                    st->selected_idx = next;
                }
            }
            return;
        }
        if (st->list_dragging) {
            if (!st->list_moved && (abs(dy) >= 8 || abs(dx) >= 8)) {
                st->list_moved = true;
                st->pressed_id = RAD_HIT_NONE;
            }
            if (st->list_moved) {
                uint8_t cnt = 0u;
                (void)current_list(st, &cnt);
                int max_s = rad_list_max_scroll(cnt);
                int next = mp_clampi(st->drag_base_scroll - dy, 0, max_s);
                st->list_did_drag = true;
                if (next != st->list_scroll) {
                    mp_shell_detent(ctx, st->list_scroll, next, 40, 0, max_s);
                    mp_ui_scroll_drag(&st->list_motion, next - st->list_scroll, ev_now);
                    st->list_scroll = (int16_t)next;
                } else {
                    st->list_motion.speed = 0;
                }
            }
            return;
        }
        if (st->pressed_id != RAD_HIT_NONE && hit_id_at(st, ev->x, ev->y) != st->pressed_id) {
            st->pressed_id = RAD_HIT_NONE;
        }
        return;
    }

    if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
        st->pressed_id = RAD_HIT_NONE;
        if (st->dragging) {
            bool moved = st->dial_moved;
            st->dragging = false;
            st->dial_moved = false;
            st->drag_source = 0u;
            if (ev->type == MP_INP_UP && moved && st->selected_idx != st->dial_anchor_idx) {
                play_selected(ctx, st);
            }
        }
        if (st->list_dragging) {
            st->list_dragging = false;
            st->list_moved = false;
        }
        return;
    }

    if (ev->type == MP_INP_SWIPE_UP && st->tab == RADIO_TAB_LIST) {
        if (!st->list_did_drag) {
            uint8_t cnt = 0u;
            (void)current_list(st, &cnt);
            st->list_scroll = (int16_t)mp_clampi(st->list_scroll + 180, 0, rad_list_max_scroll(cnt));
        }
        st->list_did_drag = false;
        return;
    }
    if (ev->type == MP_INP_SWIPE_DOWN && st->tab == RADIO_TAB_LIST) {
        if (!st->list_did_drag) {
            st->list_scroll = (int16_t)mp_clampi(st->list_scroll - 180, 0, 4096);
        }
        st->list_did_drag = false;
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    int x = ev->x, y = ev->y;
    st->pressed_id = RAD_HIT_NONE;

    if (st->tab == RADIO_TAB_TUNER) {
        if (mp_box_hit(rad_box_back(), x, y)) {
            if (!on_back(ctx, st) && ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (mp_box_hit(rad_box_capsule(), x, y) || mp_box_hit(rad_box_city_btn(), x, y)) {
            switch_tab(ctx, st, RADIO_TAB_CITY);
            return;
        }
        if (mp_box_hit(rad_box_fav(), x, y)) {
            uint8_t cnt = 0u;
            const mp_radio_station_t *list = current_list(st, &cnt);
            if (cnt > 0u) {
                bool added = radio_fav_toggle(st->favs, &st->fav_count,
                                              &list[mp_clampi(st->selected_idx, 0, (int)cnt - 1)]);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) ctx->toast(ctx, added ? (ctx->lang_en ? "Favorited" : "已收藏")
                                                      : (ctx->lang_en ? "Unfavorited" : "已取消收藏"));
            }
            return;
        }
        if (mp_box_hit(rad_box_dial(), x, y)) {
            step_station(ctx, st, x < 200 ? -1 : 1);
            return;
        }
        if (mp_box_hit(rad_box_knob(), x, y)) {
            step_station(ctx, st, y < RAD_KNOB_CY ? -1 : 1);
            return;
        }
        if (mp_box_hit(rad_box_list_btn(), x, y)) {
            switch_tab(ctx, st, RADIO_TAB_LIST);
            return;
        }
        if (mp_box_hit(rad_box_prev(), x, y)) {
            step_station(ctx, st, -1);
            return;
        }
        if (mp_box_hit(rad_box_next(), x, y)) {
            step_station(ctx, st, 1);
            return;
        }
        if (mp_box_hit(rad_box_play(), x, y)) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            toggle_play_or_fetch(ctx, st);
            return;
        }
        return;
    }

    if (st->tab == RADIO_TAB_LIST) {
        if (mp_compact_hit_back(x, y)) {
            switch_tab(ctx, st, RADIO_TAB_TUNER);
            return;
        }
        if (mp_compact_hit_right(x, y)) {
            radio_service_request_fetch(ctx, &st->prefs, true);
            mp_radio_net_snapshot(&st->snap);
            mp_shell_feedback(ctx);
            return;
        }
        int lt = mp_compact_tab_at(x, y, 2);
        if (lt >= 0) {
            if (st->list_sub != (uint8_t)lt) {
                st->list_sub = (uint8_t)lt;
                st->list_scroll = 0;
                st->list_motion = (mp_scroll_t){0};
                st->selected_idx = 0;
                st->dial_pos = 0.0f;
                uint8_t cnt = 0u;
                const mp_radio_station_t *list = current_list(st, &cnt);
                if (st->snap.playing_url[0]) {
                    for (uint8_t i = 0u; i < cnt; ++i) {
                        if (strcmp(list[i].url, st->snap.playing_url) == 0) {
                            st->selected_idx = (int)i;
                            st->dial_pos = (float)i;
                            break;
                        }
                    }
                }
                mp_shell_feedback(ctx);
            }
            return;
        }
        int row = list_row_at(st, x, y);
        if (row >= 0) {
            st->selected_idx = row;
            st->dial_pos = (float)row;
            switch_tab(ctx, st, RADIO_TAB_TUNER);
            play_selected(ctx, st);
        }
        return;
    }

    /* RADIO_TAB_CITY */
    if (mp_compact_hit_back(x, y)) {
        switch_tab(ctx, st, RADIO_TAB_TUNER);
        return;
    }
    if (mp_compact_hit_right(x, y)) {
        apply_filter_and_fetch(ctx, st, MP_RADIO_CAT_LOCAL, 0u, true);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Auto local city" : "已切换为自动本地定位");
        return;
    }
    for (int i = 0; i < (int)MP_RADIO_CAT_COUNT; ++i) {
        if (mp_box_hit(rad_box_cat_chip(i), x, y)) {
            apply_filter_and_fetch(ctx, st, (uint8_t)i, 0u, i == MP_RADIO_CAT_LOCAL);
            return;
        }
    }
    unsigned ccnt = mp_radio_preset_city_count();
    for (unsigned i = 0u; i < ccnt && i < 8u; ++i) {
        if (mp_box_hit(rad_box_city_chip((int)i), x, y)) {
            apply_filter_and_fetch(ctx, st, MP_RADIO_CAT_LOCAL, (uint8_t)(i + 1u), false);
            return;
        }
    }
}

const mp_app_desc_t mp_app_radio = {
    MP_INFO_RADIO,
    .state_size = sizeof(radio_state_t),
    .on_enter = radio_enter,
    .on_exit = radio_exit,
    .on_tick = on_tick,
    .on_render = radio_render,
    .on_input = on_input,
    .on_back = on_back,
    .on_mcp_cmd = radio_mcp,
};
