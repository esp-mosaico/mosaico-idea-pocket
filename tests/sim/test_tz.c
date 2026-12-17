// SPDX-License-Identifier: Apache-2.0
#define _POSIX_C_SOURCE 200809L

#include "mp_shell.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_tz.h"
#include "mp_tz_net.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_saves = 0;

static void on_save(mp_ctx_t *ctx)
{
    (void)ctx;
    ++s_saves;
}

static void tap(mp_shell_t *sh, int x, int y, uint32_t t)
{
    mp_shell_pointer(sh, true, x, y, t);
    mp_shell_pointer(sh, false, x, y, t + 40u);
    mp_shell_tick(sh, t + 60u, 20u);
}

static uint8_t find_zone(const char *iana)
{
    for (unsigned i = 0u; i < mp_tz_count(); ++i) {
        const mp_tz_entry_t *e = mp_tz_get((uint8_t)i);
        if (e && strcmp(e->iana, iana) == 0) return (uint8_t)i;
    }
    assert(0 && "zone missing");
    return 0u;
}

static void test_store_and_sanitize(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    assert(mp_tz_is_auto(&st));
    assert(!mp_tz_is_detected(&st));
    assert(mp_tz_get_index(&st) == 0u);
    assert(mp_tz_std_offset_min(&st) == 480);

    char posix[48];
    mp_tz_posix(&st, posix, sizeof(posix));
    assert(strcmp(posix, "CST-8") == 0);

    /* Eco mode byte 0 must stay untouched when editing timezone bytes 1..5. */
    st.app_data[MP_APP_SETTINGS][0] = 1u;
    mp_tz_set_manual(&st, find_zone("America/New_York"));
    assert(mp_eco_on(&st));
    assert(!mp_tz_is_auto(&st));
    assert(!mp_tz_is_detected(&st));

    /* Custom detected offset persists and survives sanitize. */
    mp_tz_set_auto(&st, true);
    mp_tz_set_detected(&st, MP_TZ_CUSTOM, -210);
    mp_store_sanitize(&st);
    assert(mp_tz_is_auto(&st) && mp_tz_is_detected(&st));
    assert(mp_tz_get_index(&st) == MP_TZ_CUSTOM);
    assert(mp_tz_get_custom_min(&st) == -210);
    assert(mp_eco_on(&st));

    /* Corrupt fields reset safely. */
    st.app_data[MP_APP_SETTINGS][1] = 9u;
    st.app_data[MP_APP_SETTINGS][2] = 200u;
    st.app_data[MP_APP_SETTINGS][3] = 0xFFu;
    mp_store_sanitize(&st);
    assert(mp_tz_is_auto(&st) && mp_tz_get_index(&st) == 0u && !mp_tz_is_detected(&st));

    /* Out-of-range custom offset resets safely. */
    st.app_data[MP_APP_SETTINGS][2] = MP_TZ_CUSTOM;
    st.app_data[MP_APP_SETTINGS][4] = 0xFFu;
    st.app_data[MP_APP_SETTINGS][5] = 0x0Fu; /* +4095 */
    mp_store_sanitize(&st);
    assert(mp_tz_get_index(&st) == 0u);

    /* Display order is a bijection sorted west-to-east. */
    unsigned n = mp_tz_count();
    assert(n >= 36u && n < 200u);
    uint8_t seen[256] = {0};
    int prev_off = -9999;
    for (unsigned p = 0u; p < n; ++p) {
        uint8_t idx = mp_tz_display_index(p);
        assert(idx < n && !seen[idx]);
        seen[idx] = 1u;
        const mp_tz_entry_t *e = mp_tz_get(idx);
        assert(e && e->iana && e->zh && e->en && e->posix);
        assert(e->std_off_min >= prev_off);
        prev_off = e->std_off_min;
    }
    printf("[PASS] tz_store_and_sanitize (%u zones)\n", n);
}

static void test_posix_and_apply(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    char buf[48];

    /* Inverted POSIX sign checks for custom offsets. */
    const struct { int16_t off; const char *posix; const char *iso; } cases[] = {
        {0, "UTC0", "UTC+0"},
        {480, "UTC-8", "UTC+8"},
        {-300, "UTC+5", "UTC-5"},
        {330, "UTC-5:30", "UTC+5:30"},
        {-210, "UTC+3:30", "UTC-3:30"},
        {345, "UTC-5:45", "UTC+5:45"},
        {765, "UTC-12:45", "UTC+12:45"},
        {-720, "UTC+12", "UTC-12"},
        {840, "UTC-14", "UTC+14"},
    };
    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        mp_tz_set_detected(&st, MP_TZ_CUSTOM, cases[i].off);
        mp_tz_posix(&st, buf, sizeof(buf));
        assert(strcmp(buf, cases[i].posix) == 0);
        mp_tz_format_offset(cases[i].off, buf, sizeof(buf));
        assert(strcmp(buf, cases[i].iso) == 0);
    }

    /* 2026-12-17T02:00:00Z = 1797472800 (northern winter, southern summer). */
    const uint32_t dec_utc = 1797472800u;
    /* 2026-07-01T12:00:00Z = 1782907200 (northern summer, southern winter). */
    const uint32_t jul_utc = 1782907200u;

    const struct {
        const char *iana;
        uint32_t epoch;
        int exp_off;
        uint8_t exp_day;
        uint8_t exp_hr;
        uint8_t exp_min;
    } wall[] = {
        {"Asia/Shanghai",      dec_utc,  480, 17, 10,  0},
        {"America/New_York",   dec_utc, -300, 16, 21,  0},
        {"America/New_York",   jul_utc, -240,  1,  8,  0},
        {"Europe/London",      dec_utc,    0, 17,  2,  0},
        {"Europe/London",      jul_utc,   60,  1, 13,  0},
        {"Asia/Kolkata",       dec_utc,  330, 17,  7, 30},
        {"Asia/Kathmandu",     dec_utc,  345, 17,  7, 45},
        {"Australia/Sydney",   dec_utc,  660, 17, 13,  0},
        {"Australia/Sydney",   jul_utc,  600,  1, 22,  0},
        {"Pacific/Auckland",   dec_utc,  780, 17, 15,  0},
        {"Pacific/Honolulu",   dec_utc, -600, 16, 16,  0},
    };
    for (size_t i = 0u; i < sizeof(wall) / sizeof(wall[0]); ++i) {
        mp_tz_set_manual(&st, find_zone(wall[i].iana));
        (void)mp_tz_apply(&st);
        uint32_t gen0 = mp_tz_generation();
        assert(!mp_tz_apply(&st)); /* idempotent */
        assert(mp_tz_generation() == gen0);
        assert(mp_tz_current_offset_min(&st, wall[i].epoch) == wall[i].exp_off);
        mp_sensors_t s;
        memset(&s, 0, sizeof(s));
        s.epoch_s = wall[i].epoch;
        mp_tz_sync_sensors(&s);
        assert(s.day == wall[i].exp_day && s.hour == wall[i].exp_hr && s.minute == wall[i].exp_min);
    }

    /* Custom +5:30 and -3:30 apply cleanly. */
    mp_tz_set_detected(&st, MP_TZ_CUSTOM, -210);
    assert(mp_tz_apply(&st));
    assert(mp_tz_offset_min_at((time_t)dec_utc) == -210);
    mp_tz_set_detected(&st, MP_TZ_CUSTOM, 330);
    assert(mp_tz_apply(&st));
    assert(mp_tz_offset_min_at((time_t)dec_utc) == 330);
    /* mp_tz_local_day_sec at 2026-12-17T02:00:00Z + 5:30 => 07:30 = 27000s */
    assert(mp_tz_local_day_sec(&st, dec_utc) == 27000u);

    /* Reset to default CST-8. */
    mp_store_defaults(&st);
    (void)mp_tz_apply(&st);
    printf("[PASS] tz_posix_and_apply\n");
}

static void test_json_and_resolve(void)
{
    char iana[48];
    int off = 0;
    bool has_off = false;
    uint8_t idx = 0u;
    int16_t custom = 0;

    /* ipwho.is */
    assert(mp_tz_parse_json(
        "{ \"success\": true, \"timezone\": { \"id\": \"Asia/Singapore\", "
        "\"abbr\": \"+08\", \"is_dst\": false, \"offset\": 28800, \"utc\": \"+08:00\" } }",
        iana, sizeof(iana), &off, &has_off));
    assert(strcmp(iana, "Asia/Singapore") == 0 && has_off && off == 480);
    assert(mp_tz_resolve(iana, has_off, off, &idx, &custom) && idx == find_zone("Asia/Singapore"));

    /* ipwho.is failure */
    assert(!mp_tz_parse_json("{\"success\":false,\"message\":\"limit\"}",
                             iana, sizeof(iana), &off, &has_off));

    /* api.ip.sb/geoip with escaped slash and offset */
    assert(mp_tz_parse_json(
        "{\"continent_code\":\"AS\",\"offset\":28800,\"timezone\":\"Asia\\/Hong_Kong\"}",
        iana, sizeof(iana), &off, &has_off));
    assert(strcmp(iana, "Asia/Hong_Kong") == 0 && has_off && off == 480);

    /* get.geojs.io without offset */
    assert(mp_tz_parse_json(
        "{\"accuracy\":1000,\"tags\":[\"a\",{\"b\":2}],\"timezone\":\"America\\/Los_Angeles\"}",
        iana, sizeof(iana), &off, &has_off));
    assert(strcmp(iana, "America/Los_Angeles") == 0 && !has_off);
    assert(mp_tz_resolve(iana, has_off, off, &idx, &custom) && idx == find_zone("America/Los_Angeles"));

    /* api.ipapi.is (flat & nested location.timezone variants) */
    assert(mp_tz_parse_json(
        "{\"ip\":\"1.2.3.4\",\"hostname\":null,\"is_bogon\":false,\"timezone\":\"Asia/Shanghai\"}",
        iana, sizeof(iana), &off, &has_off));
    assert(strcmp(iana, "Asia/Shanghai") == 0 && !has_off);
    assert(mp_tz_parse_json(
        "{\"ip\":\"1.2.3.4\",\"location\":{\"country\":\"France\",\"timezone\":\"Europe/Paris\"}}",
        iana, sizeof(iana), &off, &has_off));
    assert(strcmp(iana, "Europe/Paris") == 0 && !has_off);

    /* Negative offset */
    assert(mp_tz_parse_json(
        "{\"offset\":-18000,\"timezone\":\"America/Toronto\"}",
        iana, sizeof(iana), &off, &has_off));
    assert(has_off && off == -300);
    assert(mp_tz_resolve(iana, has_off, off, &idx, &custom) && idx == find_zone("America/New_York"));

    /* Aliases */
    assert(mp_tz_resolve("Asia/Chongqing", false, 0, &idx, &custom) && idx == 0u);
    assert(mp_tz_resolve("Europe/Rome", false, 0, &idx, &custom) && idx == find_zone("Europe/Berlin"));
    assert(mp_tz_resolve("Australia/Melbourne", false, 0, &idx, &custom) && idx == find_zone("Australia/Sydney"));
    assert(mp_tz_resolve("UTC", false, 0, &idx, &custom) && idx == find_zone("Etc/UTC"));

    /* Unlisted IANA falls back to custom offset */
    assert(mp_tz_parse_json("{\"timezone\":{\"id\":\"Pacific/Chatham\",\"offset\":49500}}",
                            iana, sizeof(iana), &off, &has_off));
    assert(has_off && off == 825);
    assert(mp_tz_resolve(iana, has_off, off, &idx, &custom) && idx == MP_TZ_CUSTOM && custom == 825);
    assert(!mp_tz_resolve("Mars/Olympus", false, 0, &idx, &custom));

    /* Malformed / HTML / invalid offsets */
    assert(!mp_tz_parse_json(NULL, iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("", iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("{}", iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("<!DOCTYPE html><title>Just a moment...</title>",
                             iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("{\"timezone\":null}", iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("{\"timezone\":\"\"}", iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("{\"timezone\":\"Asia/Shanghai\"", iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("{\"offset\":99999}", iana, sizeof(iana), &off, &has_off));
    assert(!mp_tz_parse_json("{\"offset\":123}", iana, sizeof(iana), &off, &has_off));
    printf("[PASS] tz_json_and_resolve\n");
}

static void test_settings_and_world_clock(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1u, sizeof(*sh));
    uint16_t *px = (uint16_t *)calloc((size_t)MP_LCD_W * MP_LCD_H, sizeof(uint16_t));
    assert(sh && px && mp_shell_init(sh, &st, NULL));
    sh->ctx.request_save = on_save;
    sh->sensors.epoch_s = 1797472800u; /* 2026-12-17T02:00:00Z */
    sh->sensors.wifi_online = false;
    (void)mp_tz_apply(&st);
    mp_tz_sync_sensors(&sh->sensors);
    assert(sh->sensors.hour == 10u);

    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);

    /* Open Settings Root -> tap Time Zone (i=3, y = 96 + 264 + 40 = 400). */
    mp_shell_open_settings(sh, MP_SET_PAGE_ROOT);
    mp_shell_render(sh, &fb);
    tap(sh, 240, 400, 1000u);
    assert(sh->settings_ui.page == MP_SET_PAGE_TIMEZONE);
    mp_shell_render(sh, &fb);

    /* Tap first picker row (Pacific/Honolulu, pos=0, y = 96 + 190 + 34 = 320). */
    s_saves = 0;
    tap(sh, 240, 320, 1200u);
    assert(!mp_tz_is_auto(&st));
    assert(mp_tz_get_index(&st) == find_zone("Pacific/Honolulu"));
    assert(sh->sensors.hour == 16u && sh->sensors.day == 16u);
    assert(s_saves == 1);

    /* Toggle Auto back ON while offline -> switches mode, stays offline cleanly. */
    tap(sh, 240, 140, 1400u);
    assert(mp_tz_is_auto(&st));
    assert(strstr(sh->toast_msg, "Wi-Fi") != NULL);

    /* Detect now while online in offline test mode -> fails cleanly without leaking. */
    sh->sensors.wifi_online = true;
    tap(sh, 240, 216, 1600u);
    assert(mp_tz_net_state() == MP_TZ_NET_ERR);
    mp_shell_render(sh, &fb);

    /* World Clock tab reflects updated local offset (Asia/Kolkata UTC+5:30). */
    mp_tz_set_manual(&st, find_zone("Asia/Kolkata"));
    (void)mp_tz_apply(&st);
    mp_tz_sync_sensors(&sh->sensors);
    assert(sh->sensors.hour == 7u && sh->sensors.minute == 30u);
    st.lang_en = 1u;
    sh->ctx.lang_en = true;
    mp_shell_close_settings(sh);
    mp_shell_open_app(sh, MP_APP_CLOCK, 3u);
    mp_shell_tick(sh, 1800u, 33u);
    mp_shell_render(sh, &fb);
    tap(sh, 240, 96, 1900u);
    assert(strstr(sh->toast_msg, "UTC+5:30") != NULL);

    mp_tz_net_wait_idle(100u);
    mp_store_defaults(&st);
    (void)mp_tz_apply(&st);
    mp_shell_deinit(sh);
    free(px);
    free(sh);
    printf("[PASS] tz_settings_and_world_clock\n");
}

int main(void)
{
    setenv("MP_TZ_OFFLINE_TEST", "1", 0);
    test_store_and_sanitize();
    test_posix_and_apply();
    test_json_and_resolve();
    test_settings_and_world_clock();
    return 0;
}
