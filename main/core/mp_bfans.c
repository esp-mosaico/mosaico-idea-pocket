// SPDX-License-Identifier: Apache-2.0
#include "mp_bfans.h"

#include <string.h>

/* Keep decimal IDs exact even beyond the integer precision of a double. */
const char *const mp_fans_presets[BF_PRESET_COUNT] = {"538078399", "3493296718482287"};

static bool due(uint32_t now, uint32_t deadline)
{
    return !deadline || (int32_t)(now - deadline) >= 0;
}

void mp_fans_init(mp_fans_service_t *svc)
{
    memset(svc, 0, sizeof(*svc));
    for (unsigned i = 0; i < BF_PRESET_COUNT; ++i)
        strcpy(svc->accounts[i].log.uid, mp_fans_presets[i]);
}

static unsigned preset_slot(const char *uid)
{
    for (unsigned i = 0; i < BF_PRESET_COUNT; ++i)
        if (!strcmp(uid, mp_fans_presets[i])) return i;
    return BF_CUSTOM_UID;
}

unsigned mp_fans_set_custom(mp_fans_service_t *svc, const char *uid)
{
    if (!uid || (*uid && !mp_fans_valid_uid(uid))) return 0;
    unsigned slot = preset_slot(uid);
    if (slot != BF_CUSTOM_UID) return slot;
    mp_fans_account_t *a = &svc->accounts[slot];
    if (strcmp(a->log.uid, uid)) {
        memset(a, 0, sizeof(*a));
        strcpy(a->log.uid, uid);
        a->cache_checked = true;
        svc->custom_dirty = true;
        svc->save_retry_ms = 0;
        svc->cursor = slot;
    }
    return *uid ? slot : 0;
}

void mp_fans_refresh(mp_fans_service_t *svc, unsigned slot, uint32_t now)
{
    if (slot >= BF_SLOTS) return;
    mp_fans_account_t *a = &svc->accounts[slot];
    if (!a->retry_ms && now - a->received_ms >= 2500) a->next_ms = 0;
}

static void observe(mp_fans_account_t *a, const mp_fans_log_t *log, bool background)
{
    if (!log->history_count || log->observed_at_s <= a->log.observed_at_s) return;
    a->log = *log;
    const b_fans_day_t *day = &log->history[log->history_count - 1];
    if (a->live_day != day->day) {
        a->live_day = day->day;
        a->live_point_count = 0;
        a->last_background_s = 0;
    }
    if (a->live_point_count == B_FANS_LIVE_POINTS) {
        memmove(a->live_points, a->live_points + 1, (B_FANS_LIVE_POINTS - 1) * sizeof(a->live_points[0]));
        --a->live_point_count;
    }
    if (background) a->last_background_s = log->observed_at_s;
    a->live_points[a->live_point_count++] = (b_fans_live_point_t){log->observed_at_s, day->last, background};
}

static void complete(mp_fans_service_t *svc, uint32_t now, const mp_fans_result_t *r)
{
    svc->busy = false;
    if (r->slot >= BF_SLOTS) return;
    mp_fans_account_t *a = &svc->accounts[r->slot];
    if (r->kind == MP_FANS_LOAD) {
        if (a->cache_checked) return; /* Edited while the saved subscription was loading. */
        a->cache_checked = true;
        if (r->slot == BF_CUSTOM_UID && preset_slot(r->log.uid) == BF_CUSTOM_UID)
            memcpy(a->log.uid, r->log.uid, sizeof(a->log.uid));
        if (!strcmp(a->log.uid, r->log.uid)) observe(a, &r->log, false);
        return;
    }
    if (strcmp(a->log.uid, r->log.uid)) return;
    if (r->kind == MP_FANS_SAVE_CUSTOM) {
        svc->custom_dirty = r->status != MP_FANS_WAITING;
        svc->save_retry_ms = svc->custom_dirty ? now + 30000 : 0;
        return;
    }
    svc->earliest_ms = now + 400;
    a->status = r->status;
    if (a->status == MP_FANS_LIVE) {
        observe(a, &r->log, r->kind == MP_FANS_FETCH_BACKGROUND);
        a->received_ms = now;
        a->retry_ms = 0;
        a->next_ms = now + (svc->foreground ? MP_FANS_ACTIVE_MS : MP_FANS_BACKGROUND_MS);
    } else {
        uint32_t retry = a->retry_ms ? a->retry_ms * 2 : MP_FANS_ACTIVE_MS;
        if (retry > 900000) retry = 900000;
        if ((!svc->foreground || a->status == MP_FANS_LIMITED) && retry < MP_FANS_BACKGROUND_MS)
            retry = MP_FANS_BACKGROUND_MS;
        if (a->status == MP_FANS_ACCOUNT && retry < 60000) retry = 60000;
        a->retry_ms = retry;
        a->next_ms = now + retry;
    }
}

static void start(mp_fans_service_t *svc, unsigned slot, mp_fans_job_kind_t kind, uint32_t now)
{
    svc->busy = mp_fans_request(slot, &svc->accounts[slot].log, kind);
    if (!svc->busy) svc->earliest_ms = now + 1000;
}

/* Shared with deterministic scheduler tests. At most one TLS request is active.
 * Subscription changes and cache reads have priority over network work. */
static void schedule(mp_fans_service_t *svc, uint32_t now)
{
    if (svc->busy || !due(now, svc->earliest_ms)) return;
    if (svc->custom_dirty && due(now, svc->save_retry_ms)) {
        start(svc, BF_CUSTOM_UID, MP_FANS_SAVE_CUSTOM, now);
        return;
    }
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        if (!svc->accounts[i].cache_checked) {
            start(svc, i, MP_FANS_LOAD, now);
            return;
        }
    }
    if (!svc->online) return;
    for (unsigned step = 0; step < BF_SLOTS; ++step) {
        unsigned i = (svc->cursor + step) % BF_SLOTS;
        const mp_fans_account_t *a = &svc->accounts[i];
        if (!a->log.uid[0] || !due(now, a->next_ms)) continue;
        start(svc, i, svc->foreground ? MP_FANS_FETCH : MP_FANS_FETCH_BACKGROUND, now);
        if (svc->busy) svc->cursor = (i + 1) % BF_SLOTS;
        return;
    }
}

void mp_fans_tick(mp_fans_service_t *svc, uint32_t now, bool online, bool foreground)
{
    mp_fans_result_t *r = svc->busy ? mp_fans_poll() : NULL;
    if (r) {
        complete(svc, now, r);
        mp_fans_release(r);
    }
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        mp_fans_account_t *a = &svc->accounts[i];
        if (!a->cache_checked || !a->log.uid[0]) continue;
        bool entering = foreground && !svc->foreground;
        if (online && (!svc->online || entering) && a->status == MP_FANS_OFFLINE) {
            a->next_ms = a->retry_ms = 0;
            a->status = MP_FANS_WAITING;
        }
        if (!online && (a->status == MP_FANS_LIVE || a->status == MP_FANS_WAITING))
            a->status = MP_FANS_OFFLINE;
        if (a->status == MP_FANS_LIVE && svc->foreground != foreground) {
            uint32_t period = foreground ? MP_FANS_ACTIVE_MS : MP_FANS_BACKGROUND_MS;
            a->next_ms = a->received_ms + period;
        }
        uint32_t stale = foreground ? 30000 : MP_FANS_BACKGROUND_MS + 30000;
        if (a->status == MP_FANS_LIVE && now - a->received_ms > stale) a->status = MP_FANS_WAITING;
    }
    svc->online = online;
    svc->foreground = foreground;
    schedule(svc, now);
}
