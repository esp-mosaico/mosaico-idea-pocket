// SPDX-License-Identifier: Apache-2.0
#define _POSIX_C_SOURCE 200809L

#include "mp_hw_bridge.h"
#include "mp_json_tiny.h"
#include "mp_radar_net.h"
#include "mp_shell.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_transfer_ble.h"
#include "mp_tz.h"
#include "mp_tz_net.h"
#include "mp_weather_globe.h"
#include "mp_weather_net.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool near_f(float a, float b, float eps)
{
    return fabsf(a - b) <= eps;
}

static void tap(mp_shell_t *sh, int x, int y, uint32_t t)
{
    mp_shell_pointer(sh, true, x, y, t);
    mp_shell_pointer(sh, false, x, y, t + 40u);
    mp_shell_tick(sh, t + 60u, 20u);
}

static void test_geo_parsers(void)
{
    mp_geo_t g;

    /* ipwho.is */
    assert(mp_tz_parse_geo(
        "{\"success\":true,\"latitude\":31.2304,\"longitude\":121.4737,"
        "\"city\":\"Shanghai\",\"country_code\":\"CN\","
        "\"timezone\":{\"id\":\"Asia/Shanghai\",\"offset\":28800}}", &g));
    assert(g.valid && near_f(g.lat, 31.2304f, 1e-3f) && near_f(g.lon, 121.4737f, 1e-3f));
    assert(strcmp(g.city, "Shanghai") == 0);
    assert(strcmp(g.country, "CN") == 0);

    /* api.ip.sb */
    assert(mp_tz_parse_geo(
        "{\"ip\":\"198.51.100.1\",\"latitude\":35.6895,\"longitude\":139.6917,"
        "\"city\":\"Tokyo\",\"country_code\":\"JP\",\"timezone\":\"Asia/Tokyo\"}", &g));
    assert(g.valid && near_f(g.lat, 35.6895f, 1e-3f) && near_f(g.lon, 139.6917f, 1e-3f));
    assert(strcmp(g.city, "Tokyo") == 0);

    /* get.geojs.io (quoted float strings) */
    assert(mp_tz_parse_geo(
        "{\"latitude\":\"40.7128\",\"longitude\":\"-74.0060\","
        "\"city\":\"New York\",\"country_code\":\"US\",\"timezone\":\"America/New_York\"}", &g));
    assert(g.valid && near_f(g.lat, 40.7128f, 1e-3f) && near_f(g.lon, -74.0060f, 1e-3f));
    assert(strcmp(g.city, "New York") == 0);

    /* api.ipapi.is (nested location) */
    assert(mp_tz_parse_geo(
        "{\"ip\":\"203.0.113.9\",\"location\":{\"country\":\"China\",\"country_code\":\"CN\","
        "\"city\":\"Shanghai\",\"lat\":31.2222,\"lon\":121.4581,\"timezone\":\"Asia/Shanghai\"}}", &g));
    assert(g.valid && near_f(g.lat, 31.2222f, 1e-3f) && near_f(g.lon, 121.4581f, 1e-3f));
    assert(strcmp(g.city, "Shanghai") == 0);

    /* Reject Null Island, success:false, HTML, out-of-range, and malformed JSON */
    assert(!mp_tz_parse_geo("{\"latitude\":0,\"longitude\":0,\"city\":\"Nowhere\"}", &g));
    assert(!g.valid);
    assert(!mp_tz_parse_geo("{\"success\":false,\"latitude\":31.2,\"longitude\":121.5}", &g));
    assert(!mp_tz_parse_geo("{\"latitude\":95.0,\"longitude\":12.0}", &g));
    assert(!mp_tz_parse_geo("{\"latitude\":10.0,\"longitude\":-181.0}", &g));
    assert(!mp_tz_parse_geo("<html>error</html>", &g));
    assert(!mp_tz_parse_geo("", &g));
    assert(!mp_tz_parse_geo(NULL, &g));
    printf("[PASS] live_feeds_geo_parsers\n");
}

static void test_weather_parsers(void)
{
    const char *fc =
        "{\"latitude\":31.25,\"longitude\":121.5,\"timezone\":\"GMT\","
        "\"current\":{\"time\":\"2026-12-17T10:00\",\"temperature_2m\":4.3,"
        "\"apparent_temperature\":1.2,\"relative_humidity_2m\":73,\"is_day\":0,"
        "\"weather_code\":0,\"wind_speed_10m\":6.5,\"cloud_cover\":15},"
        "\"hourly\":{\"time\":[\"t0\",\"t1\",\"t2\",\"t3\",\"t4\",\"t5\",\"t6\","
        "\"t7\",\"t8\",\"t9\",\"t10\",\"t11\",\"t12\"],"
        "\"temperature_2m\":[4.0,3.5,3.0,2.2,2.0,1.8,1.5,1.2,1.9,3.8,6.1,7.5,8.4],"
        "\"weather_code\":[0,0,1,2,2,3,3,45,2,1,0,0,61],"
        "\"is_day\":[0,0,0,0,0,0,0,0,0,0,0,1,1],"
        "\"uv_index\":[0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,1.2,2.8]}}";

    mp_wx_sample_t s;
    assert(mp_weather_parse_forecast(fc, strlen(fc), &s));
    assert(s.valid && !s.is_day);
    assert(s.temp_c == 4 && s.feels_c == 1);
    assert(s.humidity == 73u);
    assert(s.wmo_code == 0u && s.kind == MP_WX_CLEAR_NIGHT);
    assert(s.wind_lvl == 2u); /* 6.5 km/h -> Beaufort 2 */
    assert(s.has_cloud && s.cloud_pct == 15u);
    assert(s.has_uv && s.uv_lvl == 0u);
    assert(!s.has_aqi);
    assert(s.has_forecast);
    assert(s.fc_temp[0] == 4 && s.fc_temp[1] == 2 && s.fc_temp[2] == 2 &&
           s.fc_temp[3] == 4 && s.fc_temp[4] == 8);
    assert(s.fc_wx[0] == (uint8_t)MP_WX_CLEAR_NIGHT);
    assert(s.fc_wx[2] == (uint8_t)MP_WX_CLOUDY);
    assert(s.fc_wx[4] == (uint8_t)MP_WX_RAIN);

    /* Optional AQI payload updates AQI/UV without discarding forecast */
    const char *aqi = "{\"current\":{\"us_aqi\":143,\"uv_index\":4.5}}";
    assert(mp_weather_parse_aqi(aqi, strlen(aqi), &s));
    assert(s.valid && s.has_aqi && s.aqi == 143u);
    assert(s.has_uv && s.uv_lvl == 2u);

    /* Malformed AQI leaves prior valid weather untouched */
    assert(!mp_weather_parse_aqi("<html>502</html>", 16u, &s));
    assert(s.valid && s.aqi == 143u);

    /* Helper sanity */
    assert(mp_wx_wind_kmh_to_beaufort(0.0f) == 0u);
    assert(mp_wx_wind_kmh_to_beaufort(120.0f) == 12u);
    assert(mp_wx_uv_to_level(0.0f) == 0u);
    assert(mp_wx_uv_to_level(2.5f) == 1u);
    assert(mp_wx_uv_to_level(5.0f) == 2u);
    assert(mp_wx_uv_to_level(8.0f) == 3u);
    assert(mp_wx_kind_for_wmo(0u, true) == MP_WX_SUNNY);
    assert(mp_wx_kind_for_wmo(80u, true) == MP_WX_SHOWER_SUN);
    assert(mp_wx_kind_for_wmo(80u, false) == MP_WX_RAIN);
    assert(mp_wx_cond_text(45u, true, true)[0] != '\0');
    assert(mp_wx_cond_text(45u, true, false)[0] != '\0');

    /* Reject malformed forecast */
    mp_wx_sample_t bad;
    assert(!mp_weather_parse_forecast("{}", 2u, &bad));
    assert(!mp_weather_parse_forecast("{\"current\":{}}", 14u, &bad));
    assert(!mp_weather_parse_forecast("<!DOCTYPE html>", 15u, &bad));
    assert(!mp_weather_parse_forecast(NULL, 0u, &bad));
    printf("[PASS] live_feeds_weather_parsers\n");
}

static void test_radar_parsers(void)
{
    const int64_t now_utc = 1797502420LL;
    /* Real FR24 Shanghai shape + a-f leading hex key + ground/alt0/stale filters */
    const char *fr24_sh =
        "{\"full_count\":12000,\"version\":4,"
        "\"43048e8f\":[\"780576\",30.453,122.283,3,35100,456,\"\",\"T-F6M\","
        "\"B738\",\"B-5451\",1797502399,\"CAN\",\"YNT\",\"SC7622\",0,128,\"CSH\",0,\"CSC\"],"
        "\"a1b2c3d4\":[\"780999\",31.300,121.550,90,12500,310,\"\",\"T-F6M\","
        "\"A359\",\"B-304N\",1797502410,\"PVG\",\"NRT\",\"MU523\",0,-640,\"CES\",0,\"CES\"],"
        "\"deadbeef\":[\"780111\",31.230,121.470,0,0,5,\"\",\"T-F6M\","
        "\"A320\",\"B-1111\",1797502415,\"SHA\",\"PEK\",\"MU5101\",1,0,\"CES\",0,\"CES\"],"
        "\"feed1234\":[\"780222\",31.240,121.480,180,0,120,\"\",\"T-F6M\","
        "\"A320\",\"B-2222\",1797502415,\"SHA\",\"PEK\",\"MU5102\",0,0,\"CES\",0,\"CES\"],"
        "\"cafebabe\":[\"780333\",31.250,121.490,270,28000,440,\"\",\"T-F6M\","
        "\"B738\",\"B-3333\",1797500000,\"PEK\",\"SHA\",\"CA1501\",0,0,\"CCA\",0,\"CCA\"]"
        "}";

    mp_radar_snapshot_t snap;
    assert(mp_radar_parse_fr24(fr24_sh, strlen(fr24_sh), 31.2304, 121.4737, 80.0, now_utc, &snap));
    assert(snap.state == MP_RADAR_NET_LIVE);
    assert(strcmp(snap.provider, "FR24") == 0);
    assert(snap.count == 2u);
    /* Sorted by nearest dist_nm: a1b2c3d4 (~5.7 NM) before 43048e8f (~62.5 NM) */
    assert(snap.flights[0].dist_nm < snap.flights[1].dist_nm);
    assert(strcmp(snap.flights[0].id, "780999") == 0);
    assert(strcmp(snap.flights[0].origin, "PVG") == 0);
    assert(strcmp(snap.flights[0].dest, "NRT") == 0);
    assert(strcmp(snap.flights[0].reg, "B-304N") == 0);
    assert(strcmp(snap.flights[0].type, "A359") == 0);
    assert(snap.flights[0].alt_ft == 12500);
    assert(snap.flights[0].widebody);
    assert(strcmp(snap.flights[1].id, "780576") == 0);
    assert(strcmp(snap.flights[1].origin, "CAN") == 0);
    assert(strcmp(snap.flights[1].dest, "YNT") == 0);
    assert(snap.flights[1].alt_ft == 35100);

    /* FR24 empty payload */
    const char *fr24_empty = "{\"full_count\":0,\"version\":4}";
    assert(mp_radar_parse_fr24(fr24_empty, strlen(fr24_empty), 31.23, 121.47, 65.0, now_utc, &snap));
    assert(snap.state == MP_RADAR_NET_EMPTY && snap.count == 0u);

    /* FR24 rejects HTML / missing version+full_count */
    assert(!mp_radar_parse_fr24("<html><body>blocked</body></html>", 33u, 31.2, 121.5, 65.0, now_utc, &snap));
    assert(!mp_radar_parse_fr24("{\"stats\":{}}", 12u, 31.2, 121.5, 65.0, now_utc, &snap));

    /* adsb.fi empty */
    const char *adsb_empty = "{\"ac\":[ ],\"total\":0}";
    assert(mp_radar_parse_adsb(adsb_empty, strlen(adsb_empty), 31.23, 121.47, 65.0, &snap));
    assert(snap.state == MP_RADAR_NET_EMPTY && snap.count == 0u);
    assert(strcmp(snap.provider, "ADSB.FI") == 0);

    /* adsb.fi populated (sorted, filters ground/stale) */
    const char *adsb_ny =
        "{\"ac\":["
        "{\"hex\":\"a11111\",\"flight\":\"AA3185  \",\"r\":\"N123AA\",\"t\":\"B738\","
        "\"lat\":40.90,\"lon\":-73.80,\"alt_baro\":24000,\"gs\":410,\"track\":45,\"baro_rate\":800,\"seen_pos\":2.1},"
        "{\"hex\":\"a22222\",\"flight\":\"B61803\",\"r\":\"N456JB\",\"t\":\"A321\","
        "\"lat\":40.72,\"lon\":-74.00,\"alt_baro\":8500,\"gs\":260,\"track\":220,\"baro_rate\":-500,\"seen_pos\":1.0},"
        "{\"hex\":\"a33333\",\"flight\":\"GND01\",\"lat\":40.64,\"lon\":-73.78,\"alt_baro\":\"ground\",\"alt_geom\":450},"
        "{\"hex\":\"a44444\",\"flight\":\"OLD01\",\"lat\":40.73,\"lon\":-74.01,\"alt_baro\":10000,\"seen_pos\":999}"
        "],\"total\":4}";
    assert(mp_radar_parse_adsb(adsb_ny, strlen(adsb_ny), 40.7128, -74.0060, 65.0, &snap));
    assert(snap.state == MP_RADAR_NET_LIVE && snap.count == 2u);
    assert(strcmp(snap.flights[0].callsign, "B61803") == 0);
    assert(snap.flights[0].alt_ft == 8500);
    assert(snap.flights[1].alt_ft == 24000);
    assert(snap.flights[0].dist_nm < snap.flights[1].dist_nm);

    /* mp_json_tiny: escaped trailing backslash + \uXXXX UTF-8 decoding */
    const char *j_esc = "{\"path\":\"C:\\\\\",\"name\":\"\\u4e2d\\u6587FM\"}";
    char jout[32] = {0};
    assert(mp_json_get_str(j_esc, "name", jout, sizeof(jout)));
    assert(strcmp(jout, "中文FM") == 0);

    /* adsb.fi rejects malformed */
    assert(!mp_radar_parse_adsb("{\"msg\":\"err\"}", 13u, 40.7, -74.0, 65.0, &snap));
    assert(!mp_radar_parse_adsb(NULL, 0u, 40.7, -74.0, 65.0, &snap));
    printf("[PASS] live_feeds_radar_parsers\n");
}

static void test_sim_wifi_empty(void)
{
    char ssids[4][33];
    int8_t rssis[4];
    bool sec[4];
    assert(mp_hw_wifi_scan_copy(NULL, ssids, rssis, sec, 4u) == 0u);
    mp_wifi_ap_rich_t rich[4];
    uint32_t seq = 99u;
    assert(mp_hw_wifi_scan_copy_rich(NULL, rich, 4u, &seq) == 0u);
    assert(seq == 0u);
    printf("[PASS] live_feeds_sim_wifi_empty\n");
}

static void test_offline_apps_smoke(void)
{
    mp_weather_net_init();
    mp_radar_net_init();
    mp_tz_net_init();

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1u, sizeof(*sh));
    uint16_t *px = (uint16_t *)calloc((size_t)MP_LCD_W * MP_LCD_H, sizeof(uint16_t));
    assert(sh && px && mp_shell_init(sh, &st, NULL));
    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);

    sh->sensors.epoch_s = 1797472800u;
    sh->sensors.time_synced = true;
    sh->sensors.wifi_online = false;

    const mp_app_id_t apps[] = {
        MP_APP_WELLNESS, MP_APP_SILK, MP_APP_SCORE,
        MP_APP_METERS, MP_APP_SCOPE, MP_APP_TUNER,
    };
    uint32_t t = 1000u;
    for (int lang = 0; lang < 2; ++lang) {
        st.lang_en = (uint8_t)lang;
        sh->ctx.lang_en = (lang != 0);
        for (size_t i = 0u; i < sizeof(apps) / sizeof(apps[0]); ++i) {
            mp_shell_open_app(sh, apps[i], 0u);
            mp_shell_tick(sh, t, 33u);
            mp_shell_render(sh, &fb);
            t += 100u;
            /* Flip online flag while MP_NET_OFFLINE_TEST=1 stays offline safely */
            sh->sensors.wifi_online = true;
            mp_shell_tick(sh, t, 33u);
            mp_shell_render(sh, &fb);
            if (apps[i] == MP_APP_WELLNESS) {
                tap(sh, 190, 452, t); /* toggle forecast strip */
                t += 100u;
                mp_shell_render(sh, &fb);
            } else if (apps[i] == MP_APP_SILK) {
                tap(sh, 140, 26, t);  /* cycle center city */
                t += 100u;
                tap(sh, 240, 455, t); /* Nearby tab (empty) */
                t += 100u;
                mp_shell_render(sh, &fb);
                tap(sh, 400, 455, t); /* Detail tab (empty) */
                t += 100u;
                mp_shell_render(sh, &fb);
            } else if (apps[i] == MP_APP_SCORE) {
                tap(sh, 295, 26, t);  /* BLE tab (unavailable) */
                t += 100u;
                mp_shell_render(sh, &fb);
                tap(sh, 240, 455, t); /* Spectrum tab */
                t += 100u;
                mp_shell_render(sh, &fb);
                tap(sh, 400, 455, t); /* List tab */
                t += 100u;
                mp_shell_render(sh, &fb);
            }
            sh->sensors.wifi_online = false;
            mp_shell_go_home(sh);
            t += 100u;
        }
    }

    mp_weather_net_stop();
    mp_radar_net_stop();
    mp_tz_net_wait_idle(100u);
    mp_shell_deinit(sh);
    free(px);
    free(sh);
    printf("[PASS] live_feeds_offline_apps_smoke\n");
}

static void test_ble_scan_helpers(void)
{
    char name[33];
    const uint8_t ad_full[] = {
        2, 0x01, 0x06,
        5, 0x08, 'M', 'o', 's', 'a',
        8, 0x09, ' ', 'P', 'o', 'c', 'k', 'e', 't',
    };
    mp_ble_parse_ad_name(ad_full, sizeof(ad_full), name, sizeof(name));
    assert(strcmp(name, "Pocket") == 0);

    const uint8_t ad_short[] = {5, 0x08, 'B', 'e', '\n', 'a'};
    mp_ble_parse_ad_name(ad_short, sizeof(ad_short), name, sizeof(name));
    assert(strcmp(name, "Be a") == 0);

    const uint8_t ad_bad[] = {99, 0x09, 'X'};
    mp_ble_parse_ad_name(ad_bad, sizeof(ad_bad), name, sizeof(name));
    assert(name[0] == '\0');

    mp_ble_parse_ad_name(NULL, 0u, name, sizeof(name));
    assert(name[0] == '\0');

    assert(mp_ble_scan_supported());
    assert(mp_ble_scan_start());
    mp_ble_peer_t peers[4];
    uint32_t seq = 99u;
    bool active = false;
    assert(mp_ble_scan_copy(peers, 4u, &seq, &active) == 0u);
    assert(seq == 0u && active);
    mp_ble_scan_stop();
    assert(mp_ble_scan_copy(peers, 4u, &seq, &active) == 0u);
    assert(!active);
    printf("[PASS] live_feeds_ble_scan_helpers\n");
}

static void drag(mp_shell_t *sh, int x0, int y0, int x1, int y1, uint32_t t0)
{
    mp_shell_pointer(sh, true, (int16_t)x0, (int16_t)y0, t0);
    for (int i = 1; i <= 4; ++i) {
        int x = x0 + ((x1 - x0) * i) / 4;
        int y = y0 + ((y1 - y0) * i) / 4;
        mp_shell_pointer(sh, true, (int16_t)x, (int16_t)y, t0 + (uint32_t)(i * 15));
    }
    mp_shell_pointer(sh, false, (int16_t)x1, (int16_t)y1, t0 + 75u);
    mp_shell_tick(sh, t0 + 95u, 20u);
}

static size_t count_nonblack(const mp_canvas_t *fb, int x0, int y0, int x1, int y1)
{
    size_t n = 0u;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (fb->pixels[y * fb->width + x] != MP_C_BG) ++n;
        }
    }
    return n;
}

static size_t count_exact_color(const mp_canvas_t *fb, int x0, int y0, int x1, int y1, uint16_t col)
{
    size_t n = 0u;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (fb->pixels[y * fb->width + x] == col) ++n;
        }
    }
    return n;
}

static void test_weather_globe_projection(void)
{
    const float deg2rad = 3.14159265f / 180.0f;
    const float cx = 240.0f, cy = 208.0f, r = 148.0f;
    struct { float cam_lat, cam_lon, pt_lat, pt_lon; } cases[] = {
        { 31.23f,  121.47f,  31.23f,  121.47f},
        { 31.23f,  121.47f,  35.68f,  139.65f},
        { 51.51f,   -0.13f,  40.71f,  -74.01f},
        {-20.00f,  150.00f, -33.87f,  151.21f},
        { 10.00f,  175.00f,  15.00f, -179.50f},
        { 50.00f,  -20.00f,  64.15f,  -21.94f},
        {  0.00f,    0.00f, -12.05f,   30.00f},
    };
    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        float vx = 0.0f, vy = 0.0f, vz = 0.0f;
        mp_we_project_latlon(cases[i].pt_lat, cases[i].pt_lon,
                             cases[i].cam_lon * deg2rad, cases[i].cam_lat * deg2rad,
                             &vx, &vy, &vz);
        assert(vz > 0.05f);
        float sx = cx + vx * r;
        float sy = cy - vy * r;
        float out_lat = 0.0f, out_lon = 0.0f;
        assert(mp_we_unproject_screen(sx, sy, cx, cy, r,
                                      cases[i].cam_lon * deg2rad, cases[i].cam_lat * deg2rad,
                                      &out_lat, &out_lon));
        assert(near_f(out_lat, cases[i].pt_lat, 0.02f));
        float dlon = fabsf(out_lon - cases[i].pt_lon);
        if (dlon > 180.0f) dlon = 360.0f - dlon;
        assert(dlon <= 0.02f);
    }

    /* Outside globe (r^2 > 1) and invalid radius (<= 1.0f) must reject */
    float ulat = 0.0f, ulon = 0.0f;
    assert(!mp_we_unproject_screen(cx + r + 5.0f, cy, cx, cy, r, 0.0f, 0.0f, &ulat, &ulon));
    assert(!mp_we_unproject_screen(cx + r, cy + r, cx, cy, r, 0.0f, 0.0f, &ulat, &ulon));
    assert(!mp_we_unproject_screen(cx, cy, cx, cy, 1.0f, 0.0f, 0.0f, &ulat, &ulon));
    assert(!mp_we_unproject_screen(cx, cy, cx, cy, 0.0f, 0.0f, 0.0f, &ulat, &ulon));
    assert(!mp_we_unproject_screen(cx, cy, cx, cy, -10.0f, 0.0f, 0.0f, &ulat, &ulon));

    /* Offline place resolver: direct (<120km), near (<450km), ocean/polar/continent fallbacks */
    char lbl[48];
    mp_we_resolve_place_label(31.23f, 121.47f, 1u, false, lbl, sizeof(lbl));
    assert(strcmp(lbl, "上海") == 0);
    mp_we_resolve_place_label(31.23f, 121.47f, 1u, true, lbl, sizeof(lbl));
    assert(strcmp(lbl, "Shanghai") == 0);

    /* ~260km west of Shanghai (Nanjing area) -> "近上海" / "Near Shanghai" */
    mp_we_resolve_place_label(31.23f, 118.70f, 1u, false, lbl, sizeof(lbl));
    assert(strncmp(lbl, "近", strlen("近")) == 0);
    mp_we_resolve_place_label(31.23f, 118.70f, 1u, true, lbl, sizeof(lbl));
    assert(strncmp(lbl, "Near ", 5u) == 0);

    /* Ocean fallbacks */
    mp_we_resolve_place_label(0.0f, -150.0f, 0u, true, lbl, sizeof(lbl));
    assert(strstr(lbl, "Pacific") != NULL);
    mp_we_resolve_place_label(30.0f, -40.0f, 0u, true, lbl, sizeof(lbl));
    assert(strstr(lbl, "Atlantic") != NULL);
    mp_we_resolve_place_label(-15.0f, 75.0f, 0u, true, lbl, sizeof(lbl));
    assert(strcmp(lbl, "Indian Ocean") == 0);
    mp_we_resolve_place_label(80.0f, 0.0f, 0u, false, lbl, sizeof(lbl));
    assert(strcmp(lbl, "北冰洋") == 0);

    /* Polar & continent fallbacks */
    mp_we_resolve_place_label(-80.0f, 45.0f, 2u, true, lbl, sizeof(lbl));
    assert(strcmp(lbl, "Antarctica") == 0);
    mp_we_resolve_place_label(72.0f, -40.0f, 2u, true, lbl, sizeof(lbl));
    assert(strcmp(lbl, "Greenland") == 0);
    mp_we_resolve_place_label(23.0f, 15.0f, 1u, true, lbl, sizeof(lbl));
    assert(strcmp(lbl, "Africa") == 0);
    mp_we_resolve_place_label(-25.0f, 134.0f, 1u, false, lbl, sizeof(lbl));
    assert(strcmp(lbl, "大洋洲") == 0);

    /* Coordinate formatter */
    mp_we_format_coords(31.2304f, 121.4737f, lbl, sizeof(lbl));
    assert(strcmp(lbl, "31.2°N 121.5°E") == 0);
    mp_we_format_coords(-33.8688f, -74.0060f, lbl, sizeof(lbl));
    assert(strcmp(lbl, "33.9°S 74.0°W") == 0);
    mp_we_format_coords(0.0f, 0.0f, lbl, sizeof(lbl));
    assert(strcmp(lbl, "0.0°N 0.0°E") == 0);
    printf("[PASS] live_feeds_weather_globe_projection\n");
}

static void test_weather_pick_net_slot(void)
{
    assert(MP_WX_SLOT_LOCAL == 0u);
    assert(MP_WX_SLOT_PICK == 7u);
    assert(MP_WX_MAX_SLOTS == 8u);

    /* URL formatters */
    char url[384];
    assert(mp_weather_format_forecast_url(31.2304f, 121.4737f, url, sizeof(url)));
    assert(strstr(url, "latitude=31.2304") != NULL);
    assert(strstr(url, "longitude=121.4737") != NULL);
    assert(strstr(url, "&timezone=auto") != NULL);
    assert(mp_weather_format_aqi_url(31.2304f, 121.4737f, url, sizeof(url)));
    assert(strstr(url, "air-quality-api.open-meteo.com") != NULL);
    assert(!mp_weather_format_forecast_url(95.0f, 0.0f, url, sizeof(url)));
    assert(!mp_weather_format_forecast_url(0.0f, -181.0f, url, sizeof(url)));
    assert(!mp_weather_format_forecast_url(NAN, 0.0f, url, sizeof(url)));
    assert(!mp_weather_format_aqi_url(31.2f, 121.5f, url, 16u));
    assert(url[0] == '\0');

    /* Extended forecast fields: elevation, utc_offset_seconds, wind_kmh */
    const char *fc_ext =
        "{\"latitude\":35.68,\"longitude\":139.65,\"elevation\":42.6,"
        "\"utc_offset_seconds\":32400,\"timezone\":\"Asia/Tokyo\","
        "\"current\":{\"temperature_2m\":18.2,\"apparent_temperature\":17.4,"
        "\"relative_humidity_2m\":58,\"is_day\":1,\"weather_code\":2,"
        "\"wind_speed_10m\":24.4,\"cloud_cover\":40}}";
    mp_wx_sample_t s;
    assert(mp_weather_parse_forecast(fc_ext, strlen(fc_ext), &s));
    assert(s.valid && s.has_elevation && s.elevation_m == 43);
    assert(s.has_utc_offset && s.utc_offset_s == 32400);
    assert(s.wind_kmh == 24u && s.wind_lvl == 4u);

    /* Negative elevation & negative UTC offset */
    const char *fc_neg =
        "{\"elevation\":-12.3,\"utc_offset_seconds\":-18000,"
        "\"current\":{\"temperature_2m\":-5.2,\"wind_speed_10m\":0.0}}";
    assert(mp_weather_parse_forecast(fc_neg, strlen(fc_neg), &s));
    assert(s.has_elevation && s.elevation_m == -12);
    assert(s.has_utc_offset && s.utc_offset_s == -18000);
    assert(s.wind_kmh == 0u);

    /* Pick slot validation & coordinate-move invalidation */
    mp_weather_net_init();
    assert(!mp_weather_net_request(MP_WX_MAX_SLOTS, 31.2f, 121.5f, true, true));
    assert(!mp_weather_net_request(MP_WX_SLOT_PICK, 91.0f, 0.0f, true, true));
    assert(!mp_weather_net_request(MP_WX_SLOT_PICK, 0.0f, 181.0f, true, true));
    assert(!mp_weather_net_request(MP_WX_SLOT_PICK, NAN, 10.0f, true, true));

    mp_wx_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    /* Offline test mode: request transitions PICK slot cleanly and bumps seq on moved coords */
    assert(!mp_weather_net_request(MP_WX_SLOT_PICK, 10.0f, 179.98f, true, true));
    assert(mp_weather_net_sync(&snap));
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_OFFLINE);
    uint32_t seq1 = snap.seq;

    /* Dateline-equivalent coordinate (<0.05 deg delta across +-180) does NOT spuriously reset */
    assert(!mp_weather_net_request(MP_WX_SLOT_PICK, 10.0f, -179.98f, true, true));
    assert(!mp_weather_net_sync(&snap));
    assert(snap.seq == seq1);

    /* Distinct coordinate move resets slot and bumps snapshot seq */
    assert(!mp_weather_net_request(MP_WX_SLOT_PICK, 48.8566f, 2.3522f, true, true));
    assert(mp_weather_net_sync(&snap));
    assert(snap.seq > seq1);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_OFFLINE);

    mp_weather_net_stop();
    printf("[PASS] live_feeds_weather_pick_net_slot\n");
}

static void test_weather_zoom_and_tap_e2e(void)
{
    mp_weather_net_init();
    mp_tz_net_init();

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = (mp_shell_t *)calloc(1u, sizeof(*sh));
    uint16_t *px = (uint16_t *)calloc((size_t)MP_LCD_W * MP_LCD_H, sizeof(uint16_t));
    assert(sh && px && mp_shell_init(sh, &st, NULL));
    mp_canvas_t fb;
    mp_canvas_init(&fb, px, MP_LCD_W, MP_LCD_H);

    sh->sensors.epoch_s = 1797472800u;
    sh->sensors.time_synced = true;
    sh->sensors.wifi_online = false;

    uint32_t t = 1000u;
    mp_shell_open_app(sh, MP_APP_WELLNESS, 1u);
    mp_shell_tick(sh, t, 33u);
    mp_shell_render(sh, &fb);
    size_t base_cov = count_nonblack(&fb, 0, 49, 420, 366);
    assert(base_cov > 40000u);

    /* 1. Two-finger pinch clamping (1.0x .. 3.5x) */
    assert(mp_shell_pinch(sh, MP_INP_PINCH_BEGIN, 65536u, t += 40u));
    assert(mp_shell_pinch(sh, MP_INP_PINCH_UPDATE, 8u * 65536u, t += 30u)); /* clamp -> 3.5x */
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    size_t max_cov = count_nonblack(&fb, 0, 49, 420, 366);
    assert(max_cov > base_cov + 35000u);

    assert(mp_shell_pinch(sh, MP_INP_PINCH_UPDATE, 8192u, t += 30u)); /* clamp -> 1.0x */
    mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    size_t min_cov = count_nonblack(&fb, 0, 49, 420, 366);
    assert(min_cov < max_cov - 35000u);
    assert(mp_shell_pinch(sh, MP_INP_PINCH_END, 65536u, t += 30u));

    /* 2. Pinch cancels pending deferred single-tap */
    mp_wx_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    (void)mp_weather_net_sync(&snap);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_IDLE);

    tap(sh, 180, 208, t += 60u);
    assert(mp_shell_pinch(sh, MP_INP_PINCH_BEGIN, 65536u, t += 90u));
    assert(mp_shell_pinch(sh, MP_INP_PINCH_END, 65536u, t += 30u));
    for (int i = 0; i < 14; ++i) mp_shell_tick(sh, t += 33u, 33u);
    (void)mp_weather_net_sync(&snap);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_IDLE);

    /* 3. Double-tap zooms globe cleanly without triggering arbitrary point pick */
    tap(sh, 210, 200, t += 400u);
    tap(sh, 210, 200, t += 120u); /* within 320ms -> MP_INP_DOUBLE_TAP -> 2.1x */
    for (int i = 0; i < 20; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    size_t dbl_cov = count_nonblack(&fb, 0, 49, 420, 366);
    assert(dbl_cov > base_cov + 25000u);
    (void)mp_weather_net_sync(&snap);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_IDLE);

    /* 4. Right-edge zoom rail (+, -, reset) works and never triggers pick */
    drag(sh, 451, 168, 451, 248, t += 400u); /* drag on rail must not trigger pick */
    tap(sh, 451, 208, t += 400u);            /* middle reset -> 1.0x */
    for (int i = 0; i < 22; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    size_t rst_cov = count_nonblack(&fb, 0, 49, 420, 366);
    assert(rst_cov < dbl_cov - 25000u);

    tap(sh, 451, 168, t += 400u);            /* + -> 1.5x */
    tap(sh, 451, 168, t += 100u);            /* + -> 2.0x (rapid tap works) */
    for (int i = 0; i < 22; ++i) mp_shell_tick(sh, t += 33u, 33u);
    mp_shell_render(sh, &fb);
    size_t rail_plus_cov = count_nonblack(&fb, 0, 49, 420, 366);
    assert(rail_plus_cov > rst_cov + 20000u);

    tap(sh, 451, 248, t += 400u);            /* - -> 1.5x */
    tap(sh, 451, 208, t += 400u);            /* reset -> 1.0x */
    for (int i = 0; i < 22; ++i) mp_shell_tick(sh, t += 33u, 33u);
    (void)mp_weather_net_sync(&snap);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_IDLE);

    /* 5. Single-tap arbitrary point on globe picks after >320ms and draws cyan crosshair */
    tap(sh, 180, 208, t += 400u);
    mp_shell_tick(sh, t += 100u, 100u);
    (void)mp_weather_net_sync(&snap);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_IDLE); /* not yet committed at 100ms */

    for (int i = 0; i < 12; ++i) mp_shell_tick(sh, t += 33u, 33u); /* > 320ms */
    (void)mp_weather_net_sync(&snap);
    assert(snap.state[MP_WX_SLOT_PICK] == MP_WX_NET_OFFLINE);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 50, 420, 364, mp_rgb565(0x42C4FFu)) > 0u);

    /* 6. Expandable 12h Forecast Card + on_back / chevron / tap-above / swipe-down collapse */
    const uint16_t card_bg = mp_rgb565(0x0B0D12u);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) < 2000u);

    tap(sh, 120, 395, t += 400u); /* tap telemetry strip -> expand */
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) > 30000u);

    /* on_back collapses card without leaving app */
    mp_shell_on_ai_click(sh, t += 100u);
    assert(sh->view == MP_SHELL_APP);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) < 2000u);

    /* Swipe-up on strip expands; chevron tap collapses */
    drag(sh, 240, 415, 240, 320, t += 400u);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) > 30000u);
    tap(sh, 442, 174, t += 400u);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) < 2000u);

    /* Tap strip expands; tap above card collapses */
    tap(sh, 240, 395, t += 400u);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) > 30000u);
    tap(sh, 240, 100, t += 400u);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) < 2000u);

    /* Tap strip expands; swipe-down on card collapses */
    tap(sh, 240, 395, t += 400u);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) > 30000u);
    drag(sh, 240, 190, 240, 310, t += 400u);
    mp_shell_render(sh, &fb);
    assert(count_exact_color(&fb, 20, 160, 450, 360, card_bg) < 2000u);

    /* Collapsed on_back exits app cleanly */
    mp_shell_on_ai_click(sh, t += 100u);
    assert(sh->view != MP_SHELL_APP);

    mp_weather_net_stop();
    mp_tz_net_wait_idle(100u);
    mp_shell_deinit(sh);
    free(px);
    free(sh);
    printf("[PASS] live_feeds_weather_zoom_and_tap_e2e\n");
}

int main(void)
{
    setenv("MP_NET_OFFLINE_TEST", "1", 0);
    setenv("MP_TZ_OFFLINE_TEST", "1", 0);
    setenv("MP_BFANS_OFFLINE_TEST", "1", 0);
    setenv("MP_MARKET_OFFLINE_TEST", "1", 0);
    test_geo_parsers();
    test_weather_parsers();
    test_radar_parsers();
    test_sim_wifi_empty();
    test_ble_scan_helpers();
    test_offline_apps_smoke();
    test_weather_globe_projection();
    test_weather_pick_net_slot();
    test_weather_zoom_and_tap_e2e();
    return 0;
}
