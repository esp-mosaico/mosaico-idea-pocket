// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"

#include <stdio.h>
#include <string.h>

bool uc_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
            const char *p2, char *reply, size_t cap)
{
    (void)ctx; (void)p1; (void)p2;
    uc_state_t *st = (uc_state_t *)state;
    if (!st || !action || !reply || cap < 16u) return false;
    if (strcmp(action, "new_game") == 0) {
        st->mode = UC_MODE_PASS;
        uc_game_reset(&st->g, st->now_ms ^ 0x7777u);
    } else if (strcmp(action, "status") != 0) {
        return false;
    }
    int n = snprintf(reply, cap,
                     "{\"mode\":%u,\"phase\":%u,\"players\":%u,\"round\":%u,\"games\":%u}",
                     (unsigned)st->mode, (unsigned)st->g.phase, (unsigned)st->g.count,
                     (unsigned)st->g.round, (unsigned)st->prefs.games);
    return n > 0 && (size_t)n < cap;
}
