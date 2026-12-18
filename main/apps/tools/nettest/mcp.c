// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"

#include <stdio.h>
#include <string.h>

bool nettest_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
                 const char *p2, char *reply, size_t cap)
{
    (void)p1; (void)p2;
    nt_state_t *st = (nt_state_t *)state;
    if (!ctx || !st || !action || !reply || cap < 16u) return false;
    if (strcmp(action, "start") == 0) {
        st->saved_this_run = false;
        mp_nettest_start(st->prefs.preset, ctx->sensors && ctx->sensors->wifi_online);
    } else if (strcmp(action, "stop") == 0) {
        mp_nettest_cancel();
    } else if (strcmp(action, "status") != 0) {
        return false;
    }
    mp_nettest_snapshot(&st->snap);
    int n = snprintf(reply, cap,
                     "{\"state\":%u,\"rtt_ms\":%u,\"down_kbps\":%u,\"up_kbps\":%u}",
                     (unsigned)st->snap.state, (unsigned)st->snap.rtt_ms,
                     (unsigned)st->snap.down_kbps, (unsigned)st->snap.up_kbps);
    return n > 0 && (size_t)n < cap;
}
