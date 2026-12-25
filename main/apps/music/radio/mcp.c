// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_json_tiny.h"
#include "mp_store.h"

#include <stdio.h>
#include <string.h>

bool radio_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
               const char *p2, char *reply, size_t cap)
{
    (void)p2;
    radio_state_t *st = (radio_state_t *)state;
    if (!ctx || !action || !reply || cap < 16u) return false;
    if (!st) {
        if (strcmp(action, "stop") == 0) {
            radio_service_stop(ctx);
        } else if (strcmp(action, "status") != 0) {
            return false;
        }
        mp_radio_snapshot_t sp;
        mp_radio_net_snapshot(&sp);
        char ename[96];
        mp_json_escape(ename, sizeof(ename), sp.playing_name);
        int n = snprintf(reply, cap,
                         "{\"state\":%u,\"count\":%u,\"station\":\"%s\"}",
                         (unsigned)sp.play_state, (unsigned)sp.count, ename);
        return n > 0 && (size_t)n < cap;
    }
    mp_radio_net_snapshot(&st->snap);
    if (strcmp(action, "play") == 0) {
        if (st->snap.count > 0u) {
            st->pending_autoplay = false;
            radio_service_play(ctx, &st->snap.stations[st->selected_idx % st->snap.count]);
        } else {
            st->pending_autoplay = true;
            radio_service_request_fetch(ctx, &st->prefs, true);
        }
    } else if (strcmp(action, "stop") == 0) {
        st->pending_autoplay = false;
        radio_service_stop(ctx);
    } else if (strcmp(action, "next") == 0 && st->snap.count > 0u) {
        st->selected_idx = (st->selected_idx + 1) % (int)st->snap.count;
        radio_service_play(ctx, &st->snap.stations[st->selected_idx]);
    } else if (strcmp(action, "prev") == 0 && st->snap.count > 0u) {
        st->selected_idx = (st->selected_idx + (int)st->snap.count - 1) % (int)st->snap.count;
        radio_service_play(ctx, &st->snap.stations[st->selected_idx]);
    } else if (strcmp(action, "category") == 0 && p1 >= 0 && p1 < (int32_t)MP_RADIO_CAT_COUNT) {
        st->prefs.cat = (uint8_t)p1;
        st->prefs.city_idx = 0u;
        (void)mp_app_save(ctx, MP_ID_RADIO, &st->prefs, sizeof(st->prefs));
        radio_service_request_fetch(ctx, &st->prefs, true);
    } else if (strcmp(action, "status") != 0) {
        return false;
    }
    mp_radio_net_snapshot(&st->snap);
    char ename[96];
    mp_json_escape(ename, sizeof(ename), st->snap.playing_name);
    int n = snprintf(reply, cap,
                     "{\"state\":%u,\"cat\":\"%s\",\"count\":%u,\"station\":\"%s\"}",
                     (unsigned)st->snap.play_state, mp_radio_cat_name(st->prefs.cat, true),
                     (unsigned)st->snap.count, ename);
    return n > 0 && (size_t)n < cap;
}
