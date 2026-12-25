// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_assets.h"
#include "mp_bg.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_shell.h"
#include "mp_ui.h"

#include <stdlib.h>
#include <string.h>

#define NCM_TWO_PI_F 6.28318531f

/* Suppress post-volume-drag synthetic swipe without expanding header state. */
static bool s_suppress_swipe;

static int list_max_scroll(const ncm_state_t *st)
{
    int content_h = st->list_tracks
                        ? ((int)st->track_count * NCM_TR_PITCH + 8)
                        : (NCM_PL_START_Y + (int)st->playlist_count * NCM_PL_PITCH + 8);
    int vp_h = NCM_LIST_VP_H - 8;
    int max_s = content_h - vp_h;
    return max_s > 0 ? max_s : 0;
}

static uint32_t effective_now_ms(const mp_ctx_t *ctx, uint32_t ev_now_ms)
{
    if (ctx && ctx->now_ms > ev_now_ms) return ctx->now_ms;
    return ev_now_ms ? ev_now_ms : (ctx ? ctx->now_ms : 0u);
}

static void refresh_local(ncm_state_t *st)
{
    mp_netease_net_snapshot(&st->snap);
    st->playlist_count = (uint8_t)mp_netease_net_get_playlists(st->playlists, MP_NCM_MAX_PLAYLISTS);
    st->track_count = (uint8_t)mp_netease_net_get_tracks(st->tracks, MP_NCM_MAX_TRACKS);
    if (st->snap.qr_seq != st->qr_seq_drawn) {
        st->qr_seq_drawn = st->snap.qr_seq;
        st->qr_size = 0;
        if (st->snap.qr_url[0] &&
            mp_hw_qr_render(st->snap.qr_url, NCM_QR_MAX_SIZE, st->qr_bits, NCM_QR_STRIDE)) {
            st->qr_size = NCM_QR_MAX_SIZE;
        }
    }
    if (st->snap.cover_gen != st->cover_gen_drawn) {
        const size_t max_pix = (size_t)MP_NCM_COVER_MAX_DIM * MP_NCM_COVER_MAX_DIM;
        if (!st->cover_px) st->cover_px = mp_asset_alloc_psram(max_pix * sizeof(uint16_t));
        uint32_t gen = st->snap.cover_gen;
        int w = 0, h = 0;
        bool ok = st->cover_px && mp_netease_net_copy_cover(st->cover_px, max_pix, &w, &h, &gen);
        st->cover_gen_drawn = gen;
        if (ok && w > 0 && h > 0) {
            st->cover_w = w;
            st->cover_h = h;
        } else {
            mp_asset_free(st->cover_px);
            st->cover_px = NULL;
            st->cover_w = st->cover_h = 0;
        }
    }
}

static void clear_press(ncm_state_t *st)
{
    st->pressed_id = NCM_HIT_NONE;
    st->press_start_id = NCM_HIT_NONE;
}

static void switch_tab(mp_ctx_t *ctx, ncm_state_t *st, ncm_tab_t next)
{
    if (st->tab == next) return;
    if (st->tab == NCM_TAB_LOGIN) mp_netease_net_qr_stop();
    st->tab = next;
    st->scroll_y = 0;
    st->scroll_motion = (mp_scroll_t){0};
    st->swipe_dx = 0.0f;
    st->vol_mode = false;
    st->vol_dragging = false;
    s_suppress_swipe = false;
    clear_press(st);
    if (next == NCM_TAB_LOGIN && !st->snap.logged_in) {
        mp_netease_net_qr_start();
    } else if (next == NCM_TAB_LIST && st->snap.logged_in && !st->lists_requested) {
        st->lists_requested = true;
        mp_netease_net_refresh_playlists();
    }
    if (ctx) mp_shell_feedback(ctx);
}

static void play_or_toggle(mp_ctx_t *ctx, ncm_state_t *st)
{
    bool online = ctx && ctx->sensors && ctx->sensors->wifi_online;
    if (!st->snap.logged_in) {
        switch_tab(ctx, st, NCM_TAB_LOGIN);
        return;
    }
    if (st->snap.play_state == MP_NCM_PLAYING || st->snap.play_state == MP_NCM_BUFFERING ||
        st->snap.play_state == MP_NCM_PAUSED) {
        st->auto_play_on_load = false;
        mp_netease_net_toggle_pause();
        ncm_service_sync_bg(ctx);
        if (ctx) mp_shell_feedback(ctx);
        return;
    }
    if (!online) {
        if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
        return;
    }
    st->auto_play_on_load = false;
    if (st->track_count > 0u) {
        mp_netease_net_play_track(st->snap.active_track >= 0 ? st->snap.active_track : 0);
    } else {
        mp_netease_net_play_fm();
    }
    ncm_service_sync_bg(ctx);
    if (ctx) mp_shell_feedback(ctx);
}

static void apply_volume_at_x(mp_ctx_t *ctx, ncm_state_t *st, int x, uint32_t now_ms, bool detent)
{
    float span = (float)(NCM_VRAIL_TRACK_X1 - NCM_VRAIL_TRACK_X0);
    float f = mp_clampf((float)(x - NCM_VRAIL_TRACK_X0) / span, 0.0f, 1.0f);
    uint8_t nv = (uint8_t)ncm_iroundf(f * 100.0f);
    st->vol_until_ms = now_ms + 4500u;
    if (ctx && ctx->store) {
        ctx->store->volume_pct = nv;
        if (nv > 0u && ctx->store->muted) {
            ctx->store->muted = 0u;
            if (ctx->set_muted) ctx->set_muted(ctx, false);
        }
    }
    if (ctx && ctx->set_volume) {
        ctx->set_volume(ctx, nv);
    }
    if (detent && ctx) {
        if ((nv / 10u != st->last_haptic_vol / 10u) ||
            ((nv == 0u || nv == 100u) && nv != st->last_haptic_vol)) {
            st->last_haptic_vol = nv;
            mp_shell_feedback(ctx);
        }
    } else {
        st->last_haptic_vol = nv;
    }
}

static int16_t ncm_hit_test(const ncm_state_t *st, int x, int y)
{
    if (st->tab == NCM_TAB_PLAYER) {
        if (y < NCM_PLAYER_HDR_H) {
            if (x < 96) return NCM_HIT_BACK;
            if (x >= 388) return NCM_HIT_VOL_BTN;
            if (x >= 96 && x < 330) return NCM_HIT_HDR_PILL;
            return NCM_HIT_NONE;
        }
        if (y >= NCM_TRANS_Y0) {
            if (x < 92) return NCM_HIT_FM_BTN;
            if (x < 192) return NCM_HIT_PREV;
            if (x < 288) return NCM_HIT_PLAY;
            if (x < 388) return NCM_HIT_NEXT;
            return NCM_HIT_LIST_BTN;
        }
        if (y >= NCM_VRAIL_Y0 && y < NCM_VRAIL_Y1) {
            return NCM_HIT_RAIL;
        }
        if (mp_box_hit(k_ncm_chip_l, x, y)) return NCM_HIT_CHIP_L;
        if (mp_box_hit(k_ncm_chip_r, x, y)) return NCM_HIT_CHIP_R;
        if (st->snap.logged_in && st->snap.title[0] != '\0') {
            int max_tw = NCM_META_MAX_W - 36;
            int tw = mp_font_measure(MP_FONT_BODY, st->snap.title);
            int draw_w = (tw > max_tw) ? max_tw : tw;
            int sx = 240 - (draw_w + 10 + 22) / 2;
            int hx = sx + draw_w + 10 + 11;
            int hy = NCM_TITLE_Y + 14;
            if ((x >= hx - 22 && x <= hx + 26 && y >= hy - 22 && y <= hy + 22) ||
                mp_box_hit(k_ncm_like, x, y)) {
                return NCM_HIT_LIKE;
            }
        }
        if (st->full_lyrics) {
            if (mp_box_hit(k_ncm_stage, x, y)) return NCM_HIT_STAGE;
        } else {
            int dx = x - NCM_VINYL_CX;
            int dy = y - NCM_VINYL_CY;
            int r = NCM_VINYL_R + 6;
            if (dx * dx + dy * dy <= r * r) return NCM_HIT_STAGE;
        }
        if (st->snap.title[0] != '\0' && y >= NCM_META_Y0 && y < NCM_META_Y1 && x >= 56 && x < 416) {
            return NCM_HIT_STAGE;
        }
        return NCM_HIT_NONE;
    }

    if (st->tab == NCM_TAB_LIST) {
        if (mp_compact_hit_back(x, y) || (y < NCM_HDR_H && x < 96)) return NCM_HIT_BACK;
        if (mp_compact_hit_right(x, y) || (y < NCM_HDR_H && x >= 340)) return NCM_HIT_HDR_RIGHT;
        if (y < NCM_LIST_VP_Y || y >= NCM_LIST_VP_Y + NCM_LIST_VP_H || x < 16 || x >= 464) {
            return NCM_HIT_NONE;
        }
        int cy = y - NCM_LIST_CONTENT_Y + (int)st->scroll_y;
        if (!st->list_tracks) {
            if (cy >= 0 && cy < NCM_PL_FM_H) return NCM_HIT_FM_BANNER;
            if (cy >= NCM_PL_START_Y) {
                int rel = cy - NCM_PL_START_Y;
                int idx = rel / NCM_PL_PITCH;
                if ((rel % NCM_PL_PITCH) < NCM_PL_ROW_H && idx >= 0 && idx < (int)st->playlist_count) {
                    return (int16_t)(NCM_HIT_LIST_ROW_BASE + idx);
                }
            }
        } else if (cy >= 0 && !st->snap.loading_tracks) {
            int idx = cy / NCM_TR_PITCH;
            if ((cy % NCM_TR_PITCH) < NCM_TR_ROW_H && idx >= 0 && idx < (int)st->track_count) {
                return (int16_t)(NCM_HIT_LIST_ROW_BASE + idx);
            }
        }
        return NCM_HIT_NONE;
    }

    /* NCM_TAB_LOGIN */
    if (mp_compact_hit_back(x, y) || (y < NCM_HDR_H && x < 96)) return NCM_HIT_BACK;
    if (!st->snap.logged_in) {
        if (mp_compact_hit_right(x, y) || (y < NCM_HDR_H && x >= 340)) return NCM_HIT_HDR_RIGHT;
        if (mp_box_hit(k_ncm_login_refresh, x, y)) return NCM_HIT_LOGIN_REFRESH;
        bool expired = (st->snap.qr_state != MP_NCM_QR_WAIT_SCAN &&
                        st->snap.qr_state != MP_NCM_QR_WAIT_CONFIRM);
        if (expired && x >= 96 && x < 384 && y >= 66 && y < 350) return NCM_HIT_LOGIN_REFRESH;
        return NCM_HIT_NONE;
    }
    if (mp_box_hit(k_ncm_login_fm, x, y)) return NCM_HIT_LOGIN_FM;
    if (mp_box_hit(k_ncm_login_lists, x, y)) return NCM_HIT_LOGIN_LISTS;
    if (mp_box_hit(k_ncm_login_logout, x, y)) return NCM_HIT_LOGIN_LOGOUT;
    return NCM_HIT_NONE;
}

static void ncm_enter(mp_ctx_t *ctx, void *state, uint8_t initial_tab)
{
    ncm_state_t *st = (ncm_state_t *)state;
    memset(st, 0, sizeof(*st));
    s_suppress_swipe = false;
    clear_press(st);
    (void)ncm_vinyl_assets_ensure(&st->assets);
    mp_netease_net_init(ctx ? ctx->audio : NULL);
    bool online = ctx && ctx->sensors && ctx->sensors->wifi_online;
    mp_netease_net_set_online(online);
    refresh_local(st);

    if (!st->snap.logged_in) {
        /* Unauthenticated users go straight to QR login instead of an unplayable player. */
        st->tab = NCM_TAB_LOGIN;
        mp_netease_net_qr_start();
    } else {
        if (initial_tab <= (uint8_t)NCM_TAB_LOGIN) st->tab = (ncm_tab_t)initial_tab;
        if (st->snap.play_state == MP_NCM_PLAYING || st->snap.play_state == MP_NCM_BUFFERING) {
            st->arm_t = 1.0f;
            st->disc_omega = 3.25f;
        }
        if (online) {
            st->lists_requested = true;
            mp_netease_net_refresh_playlists();
        }
    }
}

static void ncm_exit(mp_ctx_t *ctx, void *state)
{
    ncm_state_t *st = (ncm_state_t *)state;
    if (st) {
        if (st->cover_px) {
            mp_asset_free(st->cover_px);
            st->cover_px = NULL;
            st->cover_w = st->cover_h = 0;
        }
        ncm_vinyl_assets_release(&st->assets);
    }
    mp_netease_net_qr_stop();
    s_suppress_swipe = false;
    ncm_service_sync_bg(ctx);
}

static void ncm_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    ncm_state_t *st = (ncm_state_t *)state;
    uint32_t clamped_dt = dt_ms > 100u ? 100u : dt_ms;
    float dt = (float)clamped_dt * 0.001f;
    bool online = ctx && ctx->sensors && ctx->sensors->wifi_online;
    mp_netease_net_set_online(online);

    bool was_logged = st->snap.logged_in;
    refresh_local(st);

    if (st->auto_play_on_load && !st->snap.loading_tracks) {
        st->auto_play_on_load = false;
        if (st->track_count > 0u) {
            mp_netease_net_play_track(0);
            ncm_service_sync_bg(ctx);
        } else if (online && ctx && ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Chart load failed" : "榜单加载失败，请重试");
        }
    }

    if (st->vol_mode && !st->vol_dragging && ctx &&
        (int32_t)(ctx->now_ms - st->vol_until_ms) >= 0) {
        st->vol_mode = false;
    }

    bool active_arm = (st->snap.play_state == MP_NCM_PLAYING || st->snap.play_state == MP_NCM_BUFFERING);
    float arm_target = active_arm ? 1.0f : 0.0f;
    st->arm_t += (arm_target - st->arm_t) * mp_clampf(dt * 7.5f, 0.0f, 1.0f);
    if (ncm_fabsf(arm_target - st->arm_t) < 0.004f) st->arm_t = arm_target;

    bool spinning = (st->snap.play_state == MP_NCM_PLAYING ||
                     st->snap.play_state == MP_NCM_BUFFERING ||
                     st->auto_play_on_load);
    float target_omega = (spinning && st->arm_t > 0.45f)
                             ? ((st->snap.play_state == MP_NCM_PLAYING) ? 3.25f : 1.65f)
                             : 0.0f;
    st->disc_omega += (target_omega - st->disc_omega) * mp_clampf(dt * 6.0f, 0.0f, 1.0f);
    if (!spinning && ncm_fabsf(st->disc_omega) < 0.01f) st->disc_omega = 0.0f;
    st->disc_rad += st->disc_omega * dt;
    if (st->disc_rad >= NCM_TWO_PI_F) st->disc_rad -= NCM_TWO_PI_F;
    if (st->disc_rad < 0.0f) st->disc_rad += NCM_TWO_PI_F;

    if (!st->dragging && ncm_fabsf(st->swipe_dx) > 0.0f) {
        st->swipe_dx *= mp_clampf(1.0f - dt * 12.0f, 0.0f, 1.0f);
        if (ncm_fabsf(st->swipe_dx) < 0.35f) st->swipe_dx = 0.0f;
    }

    if (!st->dragging && st->tab == NCM_TAB_LIST && st->scroll_motion.speed != 0 && ctx) {
        int max_s = list_max_scroll(st);
        if (mp_ui_scroll_coast(&st->scroll_motion, &st->scroll_y, max_s, ctx->now_ms) && ctx->owner) {
            ctx->owner->dirty = true;
        }
    }

    if (online && !st->snap.logged_in && st->tab == NCM_TAB_LOGIN &&
        (st->snap.qr_state == MP_NCM_QR_NONE ||
         (st->snap.qr_state == MP_NCM_QR_ERROR && strstr(st->snap.status_msg, "Wi-Fi") != NULL))) {
        mp_netease_net_qr_start();
    }
    if (online && st->snap.logged_in && !st->lists_requested) {
        st->lists_requested = true;
        mp_netease_net_refresh_playlists();
    }
    if (!was_logged && st->snap.logged_in && st->tab == NCM_TAB_LOGIN) {
        /* Land directly on Player after QR login so the user can start playing immediately. */
        st->tab = NCM_TAB_PLAYER;
        st->list_tracks = false;
        st->scroll_y = 0;
        st->scroll_motion = (mp_scroll_t){0};
        clear_press(st);
        if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "NetEase signed in" : "网易云登录成功");
    }
}

static bool ncm_back(mp_ctx_t *ctx, void *state)
{
    ncm_state_t *st = (ncm_state_t *)state;
    if (st->tab == NCM_TAB_LOGIN && !st->snap.logged_in) {
        /* Exit cleanly when logged out instead of bouncing back to an unplayable player. */
        return false;
    }
    if (st->tab == NCM_TAB_LIST && st->list_tracks) {
        st->list_tracks = false;
        st->scroll_y = 0;
        st->scroll_motion = (mp_scroll_t){0};
        clear_press(st);
        if (ctx) mp_shell_feedback(ctx);
        return true;
    }
    if (st->tab != NCM_TAB_PLAYER) {
        switch_tab(ctx, st, NCM_TAB_PLAYER);
        return true;
    }
    return false;
}

static bool handle_tap(mp_ctx_t *ctx, ncm_state_t *st, int x, int y, uint32_t now_ms)
{
    int16_t hit = ncm_hit_test(st, x, y);
    int16_t start = st->press_start_id;
    st->press_start_id = NCM_HIT_NONE;
    if (hit == NCM_HIT_NONE) return false;
    if (start != NCM_HIT_NONE && hit != start) return false;

    bool online = ctx && ctx->sensors && ctx->sensors->wifi_online;

    if (hit == NCM_HIT_BACK) {
        if (!ncm_back(ctx, st) && ctx && ctx->go_home) ctx->go_home(ctx);
        return true;
    }

    if (st->tab == NCM_TAB_PLAYER) {
        switch (hit) {
        case NCM_HIT_HDR_PILL:
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
                return true;
            }
            st->list_tracks = false;
            switch_tab(ctx, st, NCM_TAB_LIST);
            return true;
        case NCM_HIT_VOL_BTN:
            st->vol_mode = !st->vol_mode;
            st->vol_until_ms = st->vol_mode ? (now_ms + 4500u) : 0u;
            if (ctx) mp_shell_feedback(ctx);
            return true;
        case NCM_HIT_RAIL:
            if (st->vol_mode) {
                apply_volume_at_x(ctx, st, x, now_ms, false);
                if (ctx && ctx->request_save) ctx->request_save(ctx);
                if (ctx) mp_shell_feedback(ctx);
                return true;
            }
            return false;
        case NCM_HIT_LIKE:
            mp_netease_net_like_current();
            if (ctx) {
                mp_shell_feedback(ctx);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Liked" : "已红心收藏");
            }
            return true;
        case NCM_HIT_STAGE:
            if (st->full_lyrics || st->snap.title[0] != '\0') {
                st->full_lyrics = !st->full_lyrics;
                if (ctx) mp_shell_feedback(ctx);
                return true;
            }
            return false;
        case NCM_HIT_CHIP_L:
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
            } else if (!online) {
                if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
            } else {
                st->auto_play_on_load = false;
                mp_netease_net_play_fm();
                ncm_service_sync_bg(ctx);
                if (ctx) mp_shell_feedback(ctx);
            }
            return true;
        case NCM_HIT_CHIP_R:
            st->full_lyrics = !st->full_lyrics;
            if (ctx) mp_shell_feedback(ctx);
            return true;
        case NCM_HIT_FM_BTN:
            switch_tab(ctx, st, NCM_TAB_LOGIN);
            return true;
        case NCM_HIT_PREV:
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
                return true;
            }
            st->auto_play_on_load = false;
            st->swipe_dx = 16.0f;
            mp_netease_net_prev();
            ncm_service_sync_bg(ctx);
            if (ctx) mp_shell_feedback(ctx);
            return true;
        case NCM_HIT_PLAY:
            play_or_toggle(ctx, st);
            return true;
        case NCM_HIT_NEXT:
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
                return true;
            }
            st->auto_play_on_load = false;
            st->swipe_dx = -16.0f;
            mp_netease_net_next();
            ncm_service_sync_bg(ctx);
            if (ctx) mp_shell_feedback(ctx);
            return true;
        case NCM_HIT_LIST_BTN:
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
                return true;
            }
            st->list_tracks = false;
            switch_tab(ctx, st, NCM_TAB_LIST);
            return true;
        default:
            return false;
        }
    }

    if (st->tab == NCM_TAB_LIST) {
        if (hit == NCM_HIT_HDR_RIGHT) {
            if (st->list_tracks) {
                st->list_tracks = false;
                st->scroll_y = 0;
                st->scroll_motion = (mp_scroll_t){0};
            } else {
                mp_netease_net_refresh_playlists();
            }
            if (ctx) mp_shell_feedback(ctx);
            return true;
        }
        if (hit == NCM_HIT_FM_BANNER) {
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
            } else if (!online) {
                if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
            } else {
                st->auto_play_on_load = false;
                mp_netease_net_play_fm();
                ncm_service_sync_bg(ctx);
                switch_tab(ctx, st, NCM_TAB_PLAYER);
            }
            return true;
        }
        if (hit >= NCM_HIT_LIST_ROW_BASE) {
            int idx = hit - NCM_HIT_LIST_ROW_BASE;
            if (!st->list_tracks && idx >= 0 && idx < (int)st->playlist_count) {
                st->auto_play_on_load = false;
                st->list_tracks = true;
                st->scroll_y = 0;
                st->scroll_motion = (mp_scroll_t){0};
                mp_netease_net_select_playlist(idx);
                if (ctx) mp_shell_feedback(ctx);
                return true;
            }
            if (st->list_tracks && idx >= 0 && idx < (int)st->track_count) {
                st->auto_play_on_load = false;
                mp_netease_net_play_track(idx);
                ncm_service_sync_bg(ctx);
                switch_tab(ctx, st, NCM_TAB_PLAYER);
                return true;
            }
        }
        return false;
    }

    /* NCM_TAB_LOGIN */
    if (!st->snap.logged_in) {
        if (hit == NCM_HIT_HDR_RIGHT || hit == NCM_HIT_LOGIN_REFRESH) {
            mp_netease_net_qr_start();
            if (ctx) mp_shell_feedback(ctx);
            return true;
        }
        return false;
    }

    if (hit == NCM_HIT_LOGIN_FM) {
        if (!online) {
            if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
        } else {
            st->auto_play_on_load = false;
            mp_netease_net_play_fm();
            ncm_service_sync_bg(ctx);
            switch_tab(ctx, st, NCM_TAB_PLAYER);
        }
        return true;
    }
    if (hit == NCM_HIT_LOGIN_LISTS) {
        mp_netease_net_refresh_playlists();
        st->list_tracks = false;
        switch_tab(ctx, st, NCM_TAB_LIST);
        return true;
    }
    if (hit == NCM_HIT_LOGIN_LOGOUT) {
        st->auto_play_on_load = false;
        mp_netease_net_logout();
        if (ctx && ctx->bg) mp_bg_ncm_stop(ctx->bg);
        mp_netease_net_qr_start();
        if (ctx) {
            mp_shell_feedback(ctx);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Signed out" : "已退出网易云账号");
        }
        return true;
    }
    return false;
}

static void ncm_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    ncm_state_t *st = (ncm_state_t *)state;
    if (!ctx || !st || !ev) return;

    uint32_t now_ms = effective_now_ms(ctx, ev->now_ms);

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == NCM_TAB_LOGIN && !st->snap.logged_in) {
            mp_netease_net_qr_start();
            mp_shell_feedback(ctx);
        } else {
            play_or_toggle(ctx, st);
        }
        return;
    }
    if (ev->type == MP_INP_DOWN) {
        st->dragging = true;
        st->moved = false;
        st->drag_scrolled = false;
        st->vol_dragging = false;
        s_suppress_swipe = false;
        st->drag_sx = ev->x;
        st->drag_sy = ev->y;
        st->drag_base = st->scroll_y;
        st->scroll_motion = (mp_scroll_t){.sampled_ms = now_ms};
        st->pressed_id = ncm_hit_test(st, ev->x, ev->y);
        st->press_start_id = st->pressed_id;
        if (st->tab == NCM_TAB_PLAYER && st->vol_mode && st->pressed_id == NCM_HIT_RAIL) {
            st->vol_dragging = true;
            apply_volume_at_x(ctx, st, ev->x, now_ms, false);
            mp_shell_feedback(ctx);
        }
        return;
    }
    if (ev->type == MP_INP_MOVE && st->dragging) {
        if (st->vol_dragging) {
            st->moved = true;
            apply_volume_at_x(ctx, st, ev->x, now_ms, true);
            return;
        }
        int dy = ev->y - st->drag_sy;
        int dx = ev->x - st->drag_sx;
        if (abs(dy) > 10 || abs(dx) > 12) {
            st->moved = true;
            st->pressed_id = NCM_HIT_NONE;
        } else if (st->pressed_id != NCM_HIT_NONE &&
                   ncm_hit_test(st, ev->x, ev->y) != st->pressed_id) {
            st->pressed_id = NCM_HIT_NONE;
        }
        if (st->tab == NCM_TAB_LIST && st->moved && st->drag_sy >= NCM_LIST_VP_Y) {
            int max_s = list_max_scroll(st);
            int next_s = mp_clampi(st->drag_base - dy, 0, max_s);
            int delta = next_s - (int)st->scroll_y;
            st->drag_scrolled = true;
            if (delta != 0) {
                mp_shell_detent(ctx, st->scroll_y, next_s, 44, 0, max_s);
                mp_ui_scroll_drag(&st->scroll_motion, delta, now_ms);
                st->scroll_y = (int16_t)next_s;
            } else {
                st->scroll_motion.speed = 0;
            }
        } else if (st->tab == NCM_TAB_PLAYER &&
                   st->drag_sy >= NCM_STAGE_Y0 && st->drag_sy < NCM_STAGE_Y1 &&
                   abs(dx) > abs(dy)) {
            st->swipe_dx = mp_clampf((float)dx * 0.45f, -52.0f, 52.0f);
        }
        return;
    }
    if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
        bool was_vol = st->vol_dragging;
        if (st->vol_dragging) {
            st->vol_dragging = false;
            if (ev->type == MP_INP_UP) {
                apply_volume_at_x(ctx, st, ev->x, now_ms, false);
                if (ctx->request_save) ctx->request_save(ctx);
            }
        }
        st->dragging = false;
        st->pressed_id = NCM_HIT_NONE;
        if (was_vol) {
            s_suppress_swipe = true;
        }
        if (ev->type == MP_INP_CANCEL || was_vol) {
            st->drag_scrolled = false;
            st->scroll_motion.speed = 0;
        }
        if (ev->type == MP_INP_CANCEL || was_vol || st->moved) {
            st->moved = false;
            st->press_start_id = NCM_HIT_NONE;
        }
        return;
    }
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        if (s_suppress_swipe) {
            s_suppress_swipe = false;
            return;
        }
        if (st->tab == NCM_TAB_PLAYER && st->drag_sy < NCM_VRAIL_Y0) {
            if (!st->snap.logged_in) {
                switch_tab(ctx, st, NCM_TAB_LOGIN);
                return;
            }
            bool is_left = (ev->type == MP_INP_SWIPE_LEFT);
            st->auto_play_on_load = false;
            st->swipe_dx = is_left ? -30.0f : 30.0f;
            if (is_left) mp_netease_net_next();
            else mp_netease_net_prev();
            ncm_service_sync_bg(ctx);
            mp_shell_feedback(ctx);
        }
        return;
    }
    if (ev->type == MP_INP_SWIPE_UP && st->tab == NCM_TAB_LIST) {
        if (!st->drag_scrolled) {
            st->scroll_y = (int16_t)mp_clampi(st->scroll_y + 180, 0, list_max_scroll(st));
        }
        st->drag_scrolled = false;
        return;
    }
    if (ev->type == MP_INP_SWIPE_DOWN && st->tab == NCM_TAB_LIST) {
        if (!st->drag_scrolled) {
            st->scroll_y = (int16_t)mp_clampi(st->scroll_y - 180, 0, list_max_scroll(st));
        }
        st->drag_scrolled = false;
        return;
    }
    if (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) {
        st->drag_scrolled = false;
        s_suppress_swipe = false;
        (void)handle_tap(ctx, st, ev->x, ev->y, now_ms);
    }
}

const mp_app_desc_t mp_app_netease = {
    MP_INFO_NETEASE,
    .state_size = sizeof(ncm_state_t),
    .on_enter = ncm_enter,
    .on_exit = ncm_exit,
    .on_tick = ncm_tick,
    .on_render = ncm_render,
    .on_input = ncm_input,
    .on_back = ncm_back,
    .on_mcp_cmd = ncm_mcp,
};
