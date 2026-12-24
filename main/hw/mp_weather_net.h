// SPDX-License-Identifier: Apache-2.0
/**
 * Asynchronous HTTPS live weather & air-quality fetcher (Open-Meteo).
 *
 * Uses PSRAM-allocated buffers and PSRAM worker stack on ESP32-S31 so
 * persistent internal SRAM overhead stays near zero. Never fabricates sample
 * temperatures or forecasts when offline or on transport failure.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_WX_SLOT_LOCAL 0u /* IP-located current city (optional) */
#define MP_WX_SLOT_PICK  7u /* User-picked arbitrary point on 3D globe */
#define MP_WX_MAX_SLOTS  8u /* 0 = local, 1..6 = presets, 7 = globe pick (fits uint8_t mask) */

typedef enum {
    MP_WX_NET_IDLE = 0,
    MP_WX_NET_LOADING,
    MP_WX_NET_LIVE,
    MP_WX_NET_STALE,
    MP_WX_NET_OFFLINE,
    MP_WX_NET_ERROR,
} mp_wx_net_state_t;

typedef enum {
    MP_WX_SUNNY = 0,
    MP_WX_PARTLY,
    MP_WX_CLOUDY,
    MP_WX_SHOWER_SUN,
    MP_WX_RAIN,
    MP_WX_CLEAR_NIGHT,
} mp_wx_kind_t;

typedef struct {
    bool valid;
    bool has_aqi;
    bool has_uv;
    bool has_forecast;
    bool has_cloud;
    bool has_elevation;
    bool has_utc_offset;
    bool is_day;
    int8_t temp_c;
    int8_t feels_c;
    uint8_t humidity;
    uint8_t wind_lvl;  /* Beaufort scale 0..12 */
    uint8_t wind_kmh;  /* Wind speed at 10m in km/h (0..255) */
    uint8_t uv_lvl;    /* 0=Low, 1=Weak, 2=Mod, 3=High */
    uint8_t cloud_pct; /* 0..100 */
    uint8_t wmo_code;
    uint16_t aqi;      /* US AQI 0..500 */
    int16_t elevation_m;
    int32_t utc_offset_s;
    mp_wx_kind_t kind;
    int8_t fc_temp[5]; /* Now, +3h, +6h, +9h, +12h */
    uint8_t fc_wx[5];
    uint32_t updated_ms;
    float lat;
    float lon;
} mp_wx_sample_t;

typedef struct {
    uint32_t seq;
    mp_wx_net_state_t state[MP_WX_MAX_SLOTS];
    mp_wx_sample_t slots[MP_WX_MAX_SLOTS];
} mp_wx_snapshot_t;

void mp_weather_net_init(void);
void mp_weather_net_stop(void);
bool mp_weather_net_request(uint8_t slot, float lat, float lon, bool wifi_online, bool force);
bool mp_weather_net_sync(mp_wx_snapshot_t *out);

/* Pure-C parsers & helpers (exposed for host unit tests). */
uint8_t mp_wx_wind_kmh_to_beaufort(float kmh);
uint8_t mp_wx_uv_to_level(float uv);
mp_wx_kind_t mp_wx_kind_for_wmo(uint8_t wmo, bool is_day);
const char *mp_wx_cond_text(uint8_t wmo, bool is_day, bool en);
bool mp_weather_format_forecast_url(float lat, float lon, char *out, size_t cap);
bool mp_weather_format_aqi_url(float lat, float lon, char *out, size_t cap);
bool mp_weather_parse_forecast(const char *json, size_t len, mp_wx_sample_t *out);
bool mp_weather_parse_aqi(const char *json, size_t len, mp_wx_sample_t *io);

#ifdef __cplusplus
}
#endif
