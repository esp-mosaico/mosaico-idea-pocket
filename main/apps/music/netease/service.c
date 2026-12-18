// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_bg.h"

#include <string.h>

static bool s_started = false;
static bool s_was_active = false;

void ncm_service_sync_bg(mp_ctx_t *ctx)
{
    if (!ctx || !ctx->bg) return;
    mp_ncm_snapshot_t sp;
    mp_netease_net_snapshot(&sp);
    bool active = (sp.play_state == MP_NCM_PLAYING || sp.play_state == MP_NCM_BUFFERING);
    bool paused = (sp.play_state == MP_NCM_PAUSED);
    if (active != ctx->bg->ncm_playing || paused != ctx->bg->ncm_paused ||
        (active && sp.title[0] && strncmp(ctx->bg->ncm_title, sp.title, sizeof(ctx->bg->ncm_title) - 1u) != 0)) {
        mp_bg_ncm_set(ctx->bg, active, paused, sp.title[0] ? sp.title : sp.source_name);
    }
    s_was_active = active || paused;
}

static void svc_start(mp_ctx_t *ctx)
{
    if (s_started || !ctx) return;
    mp_netease_net_init(ctx->audio);
    s_started = true;
}

static void svc_tick(mp_ctx_t *ctx, bool visible)
{
    (void)visible;
    if (!ctx || !s_started) return;
    bool online = ctx->sensors && ctx->sensors->wifi_online;
    mp_netease_net_set_online(online);

    if (ctx->bg && ctx->bg->ncm_cmd != 0u) {
        uint8_t cmd = ctx->bg->ncm_cmd;
        ctx->bg->ncm_cmd = 0u;
        if (cmd == 1u) mp_netease_net_set_paused(false);
        else if (cmd == 2u) mp_netease_net_set_paused(true);
        else if (cmd == 3u) mp_netease_net_stop_play();
    }
    if (ctx->bg && (ctx->bg->ncm_playing || ctx->bg->ncm_paused || s_was_active || visible)) {
        ncm_service_sync_bg(ctx);
    }
}

static void svc_stop(mp_ctx_t *ctx)
{
    if (!s_started) return;
    mp_netease_net_stop();
    if (ctx && ctx->bg) mp_bg_ncm_stop(ctx->bg);
    s_started = false;
    s_was_active = false;
}

const mp_service_t mp_service_netease = {
    .start = svc_start,
    .tick = svc_tick,
    .stop = svc_stop,
};
