// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include <stdio.h>
#include <string.h>

bool tea_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t number,
             const char *text, char *reply, size_t cap)
{
    (void)ctx; (void)state; (void)number; (void)text;
    if (!action || strcmp(action, "status") || !reply || !cap) return false;
    static const char *const phases[] = {"idle", "running", "paused", "ready"};
    const tea_timer_t *t = tea_timer();
    int n = snprintf(reply, cap, "{\"tea\":\"%s\",\"state\":\"%s\",\"total_s\":%u,\"left_s\":%u}",
                     tea_name(t->kind, true), phases[t->phase], t->seconds,
                     (unsigned)((t->remaining_ms + 999u) / 1000u));
    return n > 0 && (size_t)n < cap;
}
