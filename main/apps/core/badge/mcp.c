// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_json_tiny.h"
#include "mp_store.h"

#include <stdio.h>
#include <string.h>

bool badge_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
               const char *p2, char *reply, size_t cap)
{
    (void)p1; (void)p2;
    badge_state_t *st = (badge_state_t *)state;
    if (!ctx || !st || !action || !reply || cap < 16u) return false;
    if (strcmp(action, "card") == 0) {
        st->tab = BADGE_TAB_QR;
    } else if (strcmp(action, "nearby") == 0) {
        if (!st->espnow_on) st->espnow_on = mp_espnow_acquire(MP_ESPNOW_APP_BADGE, badge_espnow_on_rx, st);
        st->tab = BADGE_TAB_NEARBY;
    } else if (strcmp(action, "stop_edit") == 0) {
        badge_portal_stop(st);
    } else if (strcmp(action, "edit") == 0) {
        /* Never start hotspot/expose credentials remotely via MCP; only navigate. */
        st->tab = BADGE_TAB_EDIT;
    } else if (strcmp(action, "broadcast") == 0) {
        if (!st->espnow_on) st->espnow_on = mp_espnow_acquire(MP_ESPNOW_APP_BADGE, badge_espnow_on_rx, st);
        const char *city = ((st->prefs.flags & BADGE_F_SHOW_CITY) && !mp_privacy_hide_location(ctx->store))
                               ? st->city_cache : "";
        badge_espnow_send_card(st, city);
    } else if (strcmp(action, "status") != 0) {
        return false;
    }
    char enick[80];
    mp_json_escape(enick, sizeof(enick), st->prof.nick);
    int n = snprintf(reply, cap,
                     "{\"nick\":\"%s\",\"tab\":%u,\"nearby\":%u,\"saved\":%u,\"portal\":%s}",
                     enick, (unsigned)st->tab, (unsigned)st->nearby_count,
                     (unsigned)st->saved_count, st->portal_on ? "true" : "false");
    return n > 0 && (size_t)n < cap;
}
