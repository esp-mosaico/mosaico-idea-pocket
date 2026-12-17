// SPDX-License-Identifier: Apache-2.0
#define _POSIX_C_SOURCE 200809L

#include "mp_hw_bridge.h"
#include "mp_radar_net.h"
#include "mp_shell.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_transfer_ble.h"
#include "mp_tz.h"
#include "mp_tz_net.h"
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
        "{\"hex\":\"a33333\",\"flight\":\"GND01\",\"lat\":40.64,\"lon\":-73.78,\"alt_baro\":\"ground\"},"
        "{\"hex\":\"a44444\",\"flight\":\"OLD01\",\"lat\":40.73,\"lon\":-74.01,\"alt_baro\":10000,\"seen_pos\":999}"
        "],\"total\":4}";
    assert(mp_radar_parse_adsb(adsb_ny, strlen(adsb_ny), 40.7128, -74.0060, 65.0, &snap));
    assert(snap.state == MP_RADAR_NET_LIVE && snap.count == 2u);
    assert(strcmp(snap.flights[0].callsign, "B61803") == 0);
    assert(snap.flights[0].alt_ft == 8500);
    assert(snap.flights[1].alt_ft == 24000);
    assert(snap.flights[0].dist_nm < snap.flights[1].dist_nm);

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
    return 0;
}
