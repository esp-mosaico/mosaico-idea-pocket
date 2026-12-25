// SPDX-License-Identifier: Apache-2.0
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif
#include <assert.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "mp_shell.h"
#include "../../main/core/mp_bfans.c"
#include "../../main/apps/desk/fans/app.c"

static void tap(mp_ctx_t *ctx, bfans_state_t *st, int x, int y)
{
    bf_input(ctx, st, &(mp_input_evt_t){.type = MP_INP_TAP, .x = x, .y = y});
}

static void enter_uid(mp_ctx_t *ctx, bfans_state_t *st, const char *digits)
{
    tap(ctx, st, 350, 443);
    tap(ctx, st, 430, 356);
    assert(st->tab == BF_TAB_UID);
    for (const char *p = digits; *p; ++p) {
        int key = *p == '0' ? 10 : *p - '1';
        tap(ctx, st, 92 + 148 * (key % 3), 196 + 65 * (key / 3));
    }
    tap(ctx, st, 388, 391);
    assert(st->tab == BF_TAB_HOME);
}

static void test_responses(void)
{
    const char *uid = mp_fans_presets[0];
    const char *stats = "{\"code\":0,\"message\":\"OK\",\"data\":{\"mid\":538078399,"
                        "\"following\":25,\"follower\":62327,\"fans_effect\":null}}";
    uint64_t n = 0;
    assert(mp_fans_parse(stats, 200, uid, &n) == MP_FANS_LIVE && n == 62327);
    uint64_t nf = 0;
    const char *stats_float = "{\"code\":0,\"rate\":1.25,\"exp\":2e3,\"data\":{\"mid\":538078399,\"follower\":62328}}";
    assert(mp_fans_parse(stats_float, 200, uid, &nf) == MP_FANS_LIVE && nf == 62328);
    assert(mp_fans_parse(stats, 200, mp_fans_presets[1], &n) == MP_FANS_INVALID && n == 62327);
    assert(mp_fans_parse("{\"data\":{\"follower\":47852,\"mid\":3493296718482287},\"code\":0}",
                         200, mp_fans_presets[1], &n) == MP_FANS_LIVE && n == 47852);
    assert(mp_fans_parse(stats, 429, uid, &n) == MP_FANS_LIMITED);
    assert(mp_fans_parse("{\"code\":-352}", 200, uid, &n) == MP_FANS_LIMITED);
    assert(mp_fans_parse("{\"code\":-404}", 200, uid, &n) == MP_FANS_ACCOUNT);
    assert(mp_fans_parse(NULL, 0, uid, &n) == MP_FANS_OFFLINE);
    const char *invalid[] = {
        "{\"code\":0,\"data\":{\"mid\":538078399,\"other\":{\"follower\":100}}}",
        "{\"code\":0,\"data\":{\"mid\":538078399,\"follower\":10,\"follower\":11}}",
        "{\"code\":0,\"data\":{\"mid\":538078399,\"follower\":-1}}",
        "{\"code\":0,\"data\":{\"mid\":538078399,\"follower\":1.5}}",
        "{\"code\":0,\"data\":{\"mid\":538078399,\"follower\":10000000000}}",
        "{\"code\":0,\"data\":{\"mid\":538078399,\"follower\":1}",
    };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
        assert(mp_fans_parse(invalid[i], 200, uid, &n) == MP_FANS_INVALID && n == 47852);
    const char *large = "{\"code\":0,\"data\":{\"mid\":9007199254740993,\"follower\":0}}";
    assert(mp_fans_parse(large, 200, "9007199254740992", &n) == MP_FANS_INVALID);
    assert(mp_fans_parse(large, 200, "9007199254740993", &n) == MP_FANS_LIVE && !n);
    assert(!mp_fans_valid_uid("0") && !mp_fans_valid_uid("01") && !mp_fans_valid_uid("1&foo"));
}

static void test_days(void)
{
    const uint64_t midnight = UINT64_C(20000) * 86400 - 8 * 3600;
    mp_fans_account_t a = {0};
    b_fans_model_t m = {.data = &a};
    strcpy(a.log.uid, mp_fans_presets[0]);
    int64_t net;
    assert(!mp_fans_record(&a.log, 100, 0));
    assert(mp_fans_record(&a.log, 100, midnight - 1));
    assert(mp_fans_record(&a.log, 102, midnight));
    assert(!mp_fans_record(&a.log, 5, midnight - 1));
    assert(a.log.history_count == 2 && a.log.history[1].day == 20000);
    assert(b_fans_delta(&m, 1, &net) && net == 2);
    assert(mp_fans_record(&a.log, 90, midnight + 2 * 86400));
    assert(a.log.history_count == 3 && !a.log.history[2].baseline_known);
    assert(!b_fans_delta(&m, 1, &net) && !b_fans_delta(&m, 7, &net));
    assert(mp_fans_record(&a.log, 86, midnight + 2 * 86400 + 1));
    assert(b_fans_today_delta(&m, &net) && net == -4);
    b_fans_chart_range_t range;
    assert(b_fans_chart_range(&m, 7, &range) && range.last_day - range.first_day == 6);
    assert(mp_fans_log_valid(&a.log, mp_fans_presets[0]));
    assert(!mp_fans_log_valid(&a.log, mp_fans_presets[1]));
    memset(&a, 0, sizeof(a));
    strcpy(a.log.uid, mp_fans_presets[0]);
    for (unsigned i = 0; i <= 30; ++i)
        assert(mp_fans_record(&a.log, 200 - i, midnight + i * 86400));
    assert(a.log.history_count == 30 && mp_fans_log_valid(&a.log, mp_fans_presets[0]));
    assert(b_fans_delta(&m, 7, &net) && net == -7);
    assert(b_fans_delta(&m, 30, &net) && net == -30);
    a.log.history[3].day++;
    assert(!mp_fans_log_valid(&a.log, mp_fans_presets[0]));
}

static void deliver(mp_ctx_t *ctx, bfans_state_t *st, const mp_fans_result_t *r)
{
    complete(st->service, ctx->now_ms, r);
    bf_tick(ctx, st, 20);
}

static void test_display(mp_ctx_t *ctx, mp_canvas_t *fb)
{
    bfans_state_t st, session;
    ctx->bg->fans.foreground = true;
    bf_enter(ctx, &st, 0);
    b_fans_model_t *m = &st.accounts[0];
    assert(!m->baseline && !m->data->live_point_count);
    bf_render(ctx, &st, fb);
    mp_fans_result_t r = {.kind = MP_FANS_FETCH, .log = m->data->log, .status = MP_FANS_LIVE};
    assert(mp_fans_record(&r.log, 60000, 1800000000));
    deliver(ctx, &st, &r);
    assert(m->count == 60000 && !m->celebration_ms && m->data->live_point_count == 1);
    assert(!st.accounts[1].baseline);
    tap(ctx, &st, 150, 200);
    bf_input(ctx, &st, &(mp_input_evt_t){.type = MP_INP_IMU_SHAKE});
    bf_input(ctx, &st, &(mp_input_evt_t){.type = MP_INP_BOOT_CLICK});
    assert(m->count == 60000 && m->data->live_point_count == 1);
    r.status = MP_FANS_LIMITED;
    deliver(ctx, &st, &r);
    assert(m->count == 60000 && m->data->live_point_count == 1 && m->data->retry_ms >= 300000);
    r.status = MP_FANS_LIVE;
    for (unsigned i = 1; i <= 65; ++i) {
        assert(mp_fans_record(&r.log, 60000 - i, 1800000000 + i * 10));
        deliver(ctx, &st, &r);
    }
    assert(m->data->live_point_count == B_FANS_LIVE_POINTS && m->count == 59935);
    tap(ctx, &st, 120, 443);
    assert(st.tab == BF_TAB_TREND && m->trend_days == 0);
    bf_render(ctx, &st, fb);
    assert(mp_fans_record(&r.log, 61000, 1800000000 + 86400 * 2));
    deliver(ctx, &st, &r);
    assert(m->data->live_point_count == 1 && m->count == 61000 && !m->celebration_ms);
    tap(ctx, &st, 185, 443);
    assert(m->trend_days == 7);
    bf_render(ctx, &st, fb);
    tap(ctx, &st, 295, 443);
    assert(m->trend_days == 30);
    bf_render(ctx, &st, fb);
    tap(ctx, &st, 403, 443);
    assert(m->trend_comparing);
    bf_render(ctx, &st, fb);
    bf_save_session(&session, &st);
    r.kind = MP_FANS_FETCH_BACKGROUND;
    assert(mp_fans_record(&r.log, 61023, r.log.observed_at_s + 300));
    complete(st.service, 300000, &r);
    bf_enter(ctx, &st, 0);
    bf_restore_session(&st, &session);
    assert(m->count == 61023 && m->data->last_background_s == r.log.observed_at_s);
    assert(m->data->live_point_count == 2 && m->trend_days == 30);
    assert(!m->celebration_ms && !m->flipping);
    bf_load_custom_uid(&st, "123");
    r.slot = BF_CUSTOM_UID;
    deliver(ctx, &st, &r);
    assert(!st.accounts[BF_CUSTOM_UID].baseline);

}

static void test_cache_worker(void)
{
    char dir[] = "/tmp/pocket-fans-XXXXXX";
    assert(mkdtemp(dir));
    assert(setenv("MP_BFANS_CACHE_DIR", dir, 1) == 0);
    assert(setenv("MP_BFANS_OFFLINE_TEST", "1", 1) == 0);
    mp_fans_service_t svc;
    mp_fans_init(&svc);
    char path[BF_SLOTS][128];
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        mp_fans_log_t log = svc.accounts[i].log;
        if (i == BF_CUSTOM_UID) strcpy(log.uid, "123");
        assert(mp_fans_record(&log, 400 + i, 1800000000));
        log.saved_at_s = log.observed_at_s;
        snprintf(path[i], sizeof(path[i]), "%s/fans_v1_%u.bin", dir, i);
        FILE *file = fopen(path[i], "wb");
        assert(file && fwrite(&log, sizeof(log), 1, file) == 1);
        assert(fclose(file) == 0);
    }
    mp_fans_tick(&svc, 1, false, false);
    assert(svc.busy);
    mp_fans_stop();
    mp_fans_init(&svc);
    uint32_t now = 100;
    const struct timespec delay = {.tv_nsec = 1000000};
    for (unsigned i = 0; i < 1000 && !svc.accounts[2].cache_checked; ++i) {
        mp_fans_tick(&svc, now += 20, false, false);
        nanosleep(&delay, NULL);
    }
    assert(!strcmp(svc.accounts[2].log.uid, "123"));
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        assert(svc.accounts[i].status == MP_FANS_OFFLINE && svc.accounts[i].live_point_count == 1);
        assert(svc.accounts[i].live_points[0].count == 400 + i);
    }
    for (unsigned i = 0; i < 1000 && !svc.accounts[2].retry_ms; ++i) {
        mp_fans_tick(&svc, now += 20, true, false);
        nanosleep(&delay, NULL);
    }
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        assert(svc.accounts[i].retry_ms >= MP_FANS_BACKGROUND_MS);
        assert(svc.accounts[i].live_point_count == 1);
    }
    /* Offline edit, restore the pending UID after reboot, then unsubscribe. */
    for (int pass = 0; pass < 2; ++pass) {
        const char *uid = pass ? "" : "9007199254740993";
        mp_fans_set_custom(&svc, uid);
        for (unsigned i = 0; i < 1000 && svc.custom_dirty; ++i) {
            mp_fans_tick(&svc, now += 20, false, false);
            nanosleep(&delay, NULL);
        }
        assert(!svc.custom_dirty && !svc.busy);
        mp_fans_init(&svc);
        for (unsigned i = 0; i < 1000 && !svc.accounts[2].cache_checked; ++i) {
            mp_fans_tick(&svc, now += 20, false, false);
            nanosleep(&delay, NULL);
        }
        assert(svc.accounts[2].cache_checked && !strcmp(svc.accounts[2].log.uid, uid));
        assert(svc.accounts[2].live_point_count == 0);
    }
    mp_fans_stop();
    for (unsigned i = 0; i < BF_SLOTS; ++i) assert(unlink(path[i]) == 0);
    assert(rmdir(dir) == 0);
    assert(unsetenv("MP_BFANS_CACHE_DIR") == 0);
}

static void test_schedule(void)
{
    mp_fans_service_t svc;
    mp_fans_init(&svc);
    svc.online = svc.foreground = true;
    assert(mp_fans_set_custom(&svc, "234") == BF_CUSTOM_UID);
    svc.custom_dirty = false;
    const uint32_t start = UINT32_MAX - 30000;
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        mp_fans_account_t *a = &svc.accounts[i];
        a->cache_checked = true;
        mp_fans_result_t r = {.kind = MP_FANS_FETCH, .slot = i, .log = a->log, .status = MP_FANS_LIVE};
        assert(mp_fans_record(&r.log, 100 + i, 1800000000));
        complete(&svc, start, &r);
        assert(a->next_ms == start + MP_FANS_ACTIVE_MS);
    }
    mp_fans_tick(&svc, start + 1, true, false);
    mp_fans_tick(&svc, start + MP_FANS_BACKGROUND_MS - 1, true, false);
    assert(!svc.busy);
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        mp_fans_account_t *a = &svc.accounts[i];
        assert(a->next_ms == start + MP_FANS_BACKGROUND_MS);
        mp_fans_result_t r = {.kind = MP_FANS_FETCH_BACKGROUND, .slot = i, .log = a->log, .status = MP_FANS_LIVE};
        assert(mp_fans_record(&r.log, 200 + i, 1800000300));
        complete(&svc, start + MP_FANS_BACKGROUND_MS, &r);
        assert(a->live_point_count == 2 && a->live_points[1].background);
        assert(a->last_background_s == 1800000300 && a->live_points[1].count == 200 + i);
    }
    mp_fans_tick(&svc, start + MP_FANS_BACKGROUND_MS + 2000, true, true);
    for (unsigned i = 0; i < BF_SLOTS; ++i)
        assert(svc.accounts[i].next_ms == start + MP_FANS_BACKGROUND_MS + MP_FANS_ACTIVE_MS);
    assert(mp_fans_set_custom(&svc, mp_fans_presets[0]) == 0);
    assert(!strcmp(svc.accounts[2].log.uid, "234"));
    mp_fans_result_t stale = {.slot = 2, .kind = MP_FANS_FETCH_BACKGROUND,
                              .status = MP_FANS_LIVE, .log = svc.accounts[2].log};
    mp_fans_set_custom(&svc, "345");
    complete(&svc, start + 310000, &stale);
    assert(!svc.accounts[2].live_point_count && !strcmp(svc.accounts[2].log.uid, "345"));
}

static void test_shell_residency(void)
{
    mp_store_t store;
    mp_store_defaults(&store);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &store, NULL));
    mp_fans_service_t *svc = &sh->bg.fans;
    sh->sensors.wifi_online = true;
    mp_shell_open_app(sh, MP_APP_MORSE, 0);
    assert(mp_fans_set_custom(svc, "234") == BF_CUSTOM_UID);
    svc->custom_dirty = false;
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        svc->accounts[i].cache_checked = true;
        mp_fans_result_t r = {.kind = MP_FANS_FETCH, .slot = i,
                              .log = svc->accounts[i].log, .status = MP_FANS_LIVE};
        assert(mp_fans_record(&r.log, 100 + i, 1800000000));
        complete(svc, 1000, &r);
    }
    mp_shell_tick(sh, 1001, 20);
    assert(svc->foreground);
    mp_shell_open_app(sh, MP_APP_REMOTE, 0);
    mp_session_forget(sh, MP_APP_MORSE);
    mp_shell_tick(sh, 1100, 20);
    assert(!svc->foreground && !svc->busy);
    uint32_t now = 1000 + MP_FANS_BACKGROUND_MS;
    mp_shell_tick(sh, now - 1, 20);
    assert(!svc->busy);

    /* Use the actual scheduler and worker. Replace only the transport failure
     * with a known observation to verify delivery to all three views. */
    for (unsigned j = 0; j < BF_SLOTS; ++j) {
        mp_shell_tick(sh, now, 20);
        assert(sh->active_app == MP_APP_REMOTE && svc->busy);
        mp_fans_result_t *r = NULL;
        for (unsigned tries = 0; !r && tries < 1000; ++tries) {
            nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
            r = mp_fans_poll();
        }
        assert(r && r->kind == MP_FANS_FETCH_BACKGROUND && r->status == MP_FANS_OFFLINE);
        assert(mp_fans_record(&r->log, 200 + r->slot, 1800000300 + j));
        r->status = MP_FANS_LIVE;
        complete(svc, now, r);
        mp_fans_release(r);
        now += 500;
    }
    mp_shell_open_app(sh, MP_APP_MORSE, 0);
    mp_shell_tick(sh, now, 20);
    const bfans_state_t *st = (const bfans_state_t *)sh->app_arena;
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        assert(st->accounts[i].count == 200 + i);
        assert(st->accounts[i].data->live_point_count == 2);
        assert(!st->accounts[i].celebration_ms);
        assert(svc->accounts[i].next_ms == svc->accounts[i].received_ms + MP_FANS_ACTIVE_MS);
    }
    mp_shell_deinit(sh);
    free(sh);
}

int main(void)
{
    static uint16_t pixels[480 * 480];
    mp_canvas_t fb;
    mp_canvas_init(&fb, pixels, 480, 480);
    mp_bg_t bg = {0};
    mp_ctx_t ctx = {.bg = &bg};
    mp_fans_init(&bg.fans);
    test_schedule();
    test_responses();
    test_days();
    test_cache_worker();
    test_shell_residency();
    test_display(&ctx, &fb);
    mp_fans_init(&bg.fans);
    bfans_state_t st;
    bf_enter(&ctx, &st, 0);
    assert(BF_PRESET_COUNT == 2 && st.preset_idx == 0);
    assert(strcmp(st.accounts[st.preset_idx].data->log.uid, "538078399") == 0);
    assert(strcmp(bf_account_label(&st, false), "乐鑫信息科技") == 0);
    tap(&ctx, &st, 350, 443);
    assert(st.tab == BF_TAB_ACCOUNT);
    bf_render(&ctx, &st, &fb);
    tap(&ctx, &st, 160, 239);
    assert(st.tab == BF_TAB_HOME && st.preset_idx == 1);
    assert(strcmp(st.accounts[st.preset_idx].data->log.uid, "3493296718482287") == 0);
    assert(strcmp(bf_account_label(&st, true), "ESP_Friends") == 0);
    bf_render(&ctx, &st, &fb);

    enter_uid(&ctx, &st, "123456789012345678901");
    assert(st.preset_idx == BF_CUSTOM_UID);
    assert(strcmp(st.accounts[st.preset_idx].data->log.uid, "12345678901234567890") == 0);
    enter_uid(&ctx, &st, "3493296718482287");
    assert(st.preset_idx == 1 && strcmp(st.accounts[st.preset_idx].data->log.uid, "3493296718482287") == 0);
    tap(&ctx, &st, 350, 443);
    tap(&ctx, &st, 160, 114);
    assert(st.preset_idx == 0 && strcmp(st.accounts[st.preset_idx].data->log.uid, "538078399") == 0);
    enter_uid(&ctx, &st, "3493296718482287");
    bf_enter(&ctx, &st, 0);
    assert(st.preset_idx == 0 && strcmp(st.accounts[st.preset_idx].data->log.uid, "538078399") == 0);
    return 0;
}
