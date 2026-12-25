// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_bg.h"
#include "mp_json_tiny.h"

#include <stdio.h>
#include <string.h>

bool ncm_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
             const char *p2, char *reply, size_t cap)
{
    (void)p1;
    ncm_state_t *st = (ncm_state_t *)state;
    if (!ctx || !action || !reply || !cap) return false;
    bool online = ctx->sensors && ctx->sensors->wifi_online;
    mp_netease_net_set_online(online);

    if (strcmp(action, "status") == 0) {
        mp_ncm_snapshot_t sp;
        mp_netease_net_snapshot(&sp);
        char et[80], ea[64], enick[48];
        mp_json_escape(et, sizeof(et), sp.title);
        mp_json_escape(ea, sizeof(ea), sp.artist);
        mp_json_escape(enick, sizeof(enick), sp.nickname);
        snprintf(reply, cap,
                 "{\"state\":%d,\"logged_in\":%s,\"nick\":\"%s\",\"title\":\"%s\",\"artist\":\"%s\"}",
                 (int)sp.play_state, sp.logged_in ? "true" : "false", enick, et, ea);
        return true;
    }
    if (strcmp(action, "play") == 0) {
        if (!online) {
            snprintf(reply, cap, "{\"ok\":false,\"error\":\"offline\"}");
            return true;
        }
        mp_ncm_snapshot_t sp;
        mp_netease_net_snapshot(&sp);
        if (!sp.logged_in) {
            if (st) st->tab = NCM_TAB_LOGIN;
            mp_netease_net_qr_start();
            snprintf(reply, cap, "{\"ok\":false,\"error\":\"login_required\",\"hint\":\"请先在屏幕扫码登录网易云账号\"}");
            return true;
        }
        if (p2 && p2[0]) {
            mp_netease_net_play_query(p2);
            if (st) st->tab = NCM_TAB_PLAYER;
            ncm_service_sync_bg(ctx);
            char eq[64];
            mp_json_escape(eq, sizeof(eq), p2);
            snprintf(reply, cap, "{\"ok\":true,\"action\":\"play\",\"query\":\"%s\"}", eq);
            return true;
        } else {
            if (sp.play_state == MP_NCM_PAUSED) mp_netease_net_set_paused(false);
            else if (sp.track_count > 0u) mp_netease_net_play_track(sp.active_track >= 0 ? sp.active_track : 0);
            else mp_netease_net_play_fm();
            if (st) st->tab = NCM_TAB_PLAYER;
        }
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true,\"action\":\"play\"}");
        return true;
    }
    if (strcmp(action, "fm") == 0) {
        if (!online) {
            snprintf(reply, cap, "{\"ok\":false,\"error\":\"offline\"}");
            return true;
        }
        mp_ncm_snapshot_t sp;
        mp_netease_net_snapshot(&sp);
        if (!sp.logged_in) {
            if (st) st->tab = NCM_TAB_LOGIN;
            mp_netease_net_qr_start();
            snprintf(reply, cap, "{\"ok\":false,\"error\":\"login_required\",\"hint\":\"请先在屏幕扫码登录网易云账号\"}");
            return true;
        }
        mp_netease_net_play_fm();
        if (st) st->tab = NCM_TAB_PLAYER;
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true,\"action\":\"fm\"}");
        return true;
    }
    if (strcmp(action, "next") == 0) {
        mp_netease_net_next();
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true}");
        return true;
    }
    if (strcmp(action, "prev") == 0) {
        mp_netease_net_prev();
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true}");
        return true;
    }
    if (strcmp(action, "pause") == 0) {
        mp_netease_net_set_paused(true);
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true,\"paused\":true}");
        return true;
    }
    if (strcmp(action, "toggle") == 0) {
        mp_ncm_snapshot_t sp;
        mp_netease_net_snapshot(&sp);
        bool resume = (sp.play_state == MP_NCM_PAUSED);
        mp_netease_net_set_paused(!resume);
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true,\"paused\":%s}", resume ? "false" : "true");
        return true;
    }
    if (strcmp(action, "resume") == 0) {
        mp_netease_net_set_paused(false);
        ncm_service_sync_bg(ctx);
        snprintf(reply, cap, "{\"ok\":true,\"paused\":false}");
        return true;
    }
    if (strcmp(action, "stop") == 0) {
        mp_netease_net_stop_play();
        if (ctx->bg) mp_bg_ncm_stop(ctx->bg);
        snprintf(reply, cap, "{\"ok\":true}");
        return true;
    }
    if (strcmp(action, "like") == 0) {
        mp_netease_net_like_current();
        snprintf(reply, cap, "{\"ok\":true}");
        return true;
    }
    if (strcmp(action, "qr") == 0) {
        if (st) st->tab = NCM_TAB_LOGIN;
        mp_netease_net_qr_start();
        snprintf(reply, cap, "{\"ok\":true}");
        return true;
    }
    return false;
}
