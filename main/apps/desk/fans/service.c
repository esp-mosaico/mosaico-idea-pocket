// SPDX-License-Identifier: Apache-2.0
#include "mp_components.h"
#include "mp_bg.h"

static void start(mp_ctx_t *ctx) { mp_fans_init(&ctx->bg->fans); }
static void tick(mp_ctx_t *ctx, bool visible)
{
    mp_fans_tick(&ctx->bg->fans, ctx->now_ms, ctx->sensors->wifi_online, visible);
}
static void stop(mp_ctx_t *ctx) { (void)ctx; mp_fans_stop(); }
const mp_service_t mp_service_fans = { .start = start, .tick = tick, .stop = stop };
