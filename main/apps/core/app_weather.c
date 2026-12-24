// SPDX-License-Identifier: Apache-2.0
/**
 * Page 2 Slot 2: 3D Weather Earth Globe (天气地球)
 *  - Hero 3D orthographic rotating Earth sphere on pure #000000 OLED space
 *    with deep-space starfield, NASA Blue Marble 320x160 bilinear surface
 *    with sub-texel coastline sharpening at high zoom, dynamic solar day/night
 *    terminator with twilight blush & de-blocked warm amber metropolitan
 *    city-light constellations, adaptive frustum-culled lat/lon graticule,
 *    procedural 2-layer drifting cloud wisps, cyan-blue Fresnel atmospheric
 *    limb scatter & soft outer halo, and glowing city/pick beacons.
 *  - Continuous 1.0x..3.5x smooth zoom via two-finger pinch (with haptic
 *    detents), right-edge floating zoom rail, double-tap zoom+slew, or bottom
 *    bar zoom cycle; silky latitude-compensated 2-axis touch drag with inertia.
 *  - Tap ANY point on the 3D Earth (320ms deferred single-tap) to resolve an
 *    offline place label immediately and query live Open-Meteo weather/AQI.
 *  - Expandable 12h Forecast Card HUD with coordinates, elevation, UTC offset,
 *    4-column metrics (humidity, wind km/h, AQI, UV), and taller 12h curve.
 */
#include "mp_apps_decl.h"
#include "mp_assets.h"
#include "mp_audio.h"
#include "mp_compact_ui.h"
#include "mp_earth_tex.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_shell.h"
#include "mp_theme.h"
#include "mp_tz_net.h"
#include "mp_ui.h"
#include "mp_weather_globe.h"
#include "mp_weather_net.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* ── Pure Single-Precision Math Constants (Zero double) ─────────────────── */
#define WE_PI_F             3.14159265f
#define WE_HALF_PI_F        1.57079633f
#define WE_TWO_PI_F         6.28318531f
#define WE_INV_PI_F         0.31830989f
#define WE_INV_TWO_PI_F     0.15915494f
#define WE_DEG2RAD_F        (WE_PI_F / 180.0f)
#define WE_RAD2DEG_F        (180.0f / WE_PI_F)
#define WE_TILT_LIMIT_F     (72.0f * WE_DEG2RAD_F)

/* ── Layout Geometry (480x480 Pure OLED, R60 Corner Safe) ───────────────── */
#define WE_HDR_LINE_Y       48
#define WE_VIEW_Y0          49
#define WE_VIEW_Y1          366     /* exclusive: globe rows 49..365 */
#define WE_STRIP_LINE_Y     366
#define WE_BAR_LINE_Y       434

#define WE_GLOBE_CX         240.0f
#define WE_GLOBE_CY         208.0f  /* 208 +- 148 = 60..356: full halo in 49..365 */
#define WE_GLOBE_R_BASE     148.0f
#define WE_ZOOM_MIN         1.0f
#define WE_ZOOM_MAX         3.5f
#define WE_HI_ZOOM_THRESH   1.35f
#define WE_HALO_PAD         12.0f

/* Right-edge floating zoom rail (R60 corner safe: y=148..268) */
#define WE_RAIL_X0          428
#define WE_RAIL_X1          474
#define WE_RAIL_Y0          148
#define WE_RAIL_Y1          268
#define WE_RAIL_W           (WE_RAIL_X1 - WE_RAIL_X0)
#define WE_RAIL_H           (WE_RAIL_Y1 - WE_RAIL_Y0)

/* Expandable 12h Forecast Card HUD */
#define WE_CARD_X0          12
#define WE_CARD_Y0          148
#define WE_CARD_W           456
#define WE_CARD_H           285     /* 148..433 inclusive */

#define WE_CLOUD_W          64u
#define WE_CLOUD_H          32u
#define WE_PRESET_COUNT     6u
#define WE_CITY_COUNT       MP_WX_MAX_SLOTS /* 0=local, 1..6=presets, 7=pick */
#define WE_STAR_COUNT       48u

/* ── Restrained Pure-OLED Palette ───────────────────────────────────────── */
#define WE_C_BG             MP_C_BG                  /* #000000 pure OLED */
#define WE_C_INK            MP_C_TEXT                /* #FCFCFF primary ink */
#define WE_C_SEC            MP_C_TEXT_SEC            /* #91919B muted steel */
#define WE_C_DIM            mp_rgb565(0x646872u)     /* quiet dim label */
#define WE_C_HAIRLINE       mp_rgb565(0x22252Bu)     /* 1px OLED rule */
#define WE_C_HAIRLINE_SUB   mp_rgb565(0x1B1E23u)     /* subtle divider */
#define WE_C_PRESS_BG       mp_rgb565(0x13151Au)     /* flat press flash */
#define WE_C_CARD_BG        mp_rgb565(0x0B0D12u)     /* elevated dark OLED panel */
#define WE_C_RAIL_BORDER    mp_rgb565(0x2C313Cu)     /* zoom rail border */
#define WE_C_GRAT           mp_rgb565(0x5A8AB0u)     /* subtle graticule cyan-slate */
#define WE_C_SKY            mp_rgb565(0x42C4FFu)     /* crisp sky cyan / pick target */
#define WE_C_AMBER          mp_rgb565(0xFFB84Du)     /* warm sun/city amber */
#define WE_C_CLOUD_LT       mp_rgb565(0xDCE4F0u)     /* vector cloud body */
#define WE_C_CLOUD_DK       mp_rgb565(0x7C8799u)     /* vector cloud back */
#define WE_C_RETICLE        mp_rgb565(0x2A303Cu)     /* orbital corner tick */

typedef mp_wx_kind_t we_wx_kind_t;
#define WE_WX_SUNNY       MP_WX_SUNNY
#define WE_WX_PARTLY      MP_WX_PARTLY
#define WE_WX_CLOUDY      MP_WX_CLOUDY
#define WE_WX_SHOWER_SUN  MP_WX_SHOWER_SUN
#define WE_WX_RAIN        MP_WX_RAIN
#define WE_WX_CLEAR_NIGHT MP_WX_CLEAR_NIGHT

typedef struct {
    const char *name_zh;
    const char *name_en;
    float lat_deg;
    float lon_deg;
    int16_t lat_disp;
    int16_t lon_disp;
} we_city_meta_t;

static const we_city_meta_t k_presets[WE_PRESET_COUNT] = {
    {"上海", "Shanghai", 31.2304f,  121.4737f, 31,  121},
    {"北京", "Beijing",  39.9042f,  116.4074f, 40,  116},
    {"深圳", "Shenzhen", 22.5431f,  114.0579f, 23,  114},
    {"东京", "Tokyo",    35.6762f,  139.6503f, 36,  140},
    {"纽约", "New York", 40.7128f,  -74.0060f, 41,  -74},
    {"伦敦", "London",   51.5074f,   -0.1278f, 52,    0},
};

/* 56 global major cities for instant zero-network place resolution */
typedef struct {
    const char *zh;
    const char *en;
    float lat;
    float lon;
} we_world_city_t;

static const we_world_city_t k_world_cities[] = {
    /* East Asia (12) */
    {"上海",       "Shanghai",      31.2304f,  121.4737f},
    {"北京",       "Beijing",       39.9042f,  116.4074f},
    {"深圳",       "Shenzhen",      22.5431f,  114.0579f},
    {"广州",       "Guangzhou",     23.1291f,  113.2644f},
    {"香港",       "Hong Kong",     22.3193f,  114.1694f},
    {"台北",       "Taipei",        25.0330f,  121.5654f},
    {"成都",       "Chengdu",       30.5728f,  104.0668f},
    {"西安",       "Xi'an",         34.3416f,  108.9398f},
    {"武汉",       "Wuhan",         30.5928f,  114.3055f},
    {"东京",       "Tokyo",         35.6762f,  139.6503f},
    {"大阪",       "Osaka",         34.6937f,  135.5023f},
    {"首尔",       "Seoul",         37.5665f,  126.9780f},
    /* Southeast & South Asia (9) */
    {"新加坡",     "Singapore",      1.3521f,  103.8198f},
    {"曼谷",       "Bangkok",       13.7563f,  100.5018f},
    {"雅加达",     "Jakarta",       -6.2088f,  106.8456f},
    {"马尼拉",     "Manila",        14.5995f,  120.9842f},
    {"河内",       "Hanoi",         21.0278f,  105.8342f},
    {"新德里",     "New Delhi",     28.6139f,   77.2090f},
    {"孟买",       "Mumbai",        19.0760f,   72.8777f},
    {"班加罗尔",   "Bengaluru",     12.9716f,   77.5946f},
    {"加尔各答",   "Kolkata",       22.5726f,   88.3639f},
    /* Middle East & Central Asia (5) */
    {"迪拜",       "Dubai",         25.2048f,   55.2708f},
    {"利雅得",     "Riyadh",        24.7136f,   46.6753f},
    {"伊斯坦布尔", "Istanbul",      41.0082f,   28.9784f},
    {"德黑兰",     "Tehran",        35.6892f,   51.3890f},
    {"阿拉木图",   "Almaty",        43.2220f,   76.8512f},
    /* Europe (10) */
    {"伦敦",       "London",        51.5074f,   -0.1278f},
    {"巴黎",       "Paris",         48.8566f,    2.3522f},
    {"柏林",       "Berlin",        52.5200f,   13.4050f},
    {"马德里",     "Madrid",        40.4168f,   -3.7038f},
    {"罗马",       "Rome",          41.9028f,   12.4964f},
    {"阿姆斯特丹", "Amsterdam",     52.3676f,    4.9041f},
    {"莫斯科",     "Moscow",        55.7558f,   37.6173f},
    {"斯德哥尔摩", "Stockholm",     59.3293f,   18.0686f},
    {"雅典",       "Athens",        37.9838f,   23.7275f},
    {"雷克雅未克", "Reykjavik",     64.1466f,  -21.9426f},
    /* Africa (6) */
    {"开罗",       "Cairo",         30.0444f,   31.2357f},
    {"拉各斯",     "Lagos",          6.5244f,    3.3792f},
    {"内罗毕",     "Nairobi",       -1.2921f,   36.8219f},
    {"约翰内斯堡", "Johannesburg", -26.2041f,   28.0473f},
    {"开普敦",     "Cape Town",    -33.9249f,   18.4241f},
    {"卡萨布兰卡", "Casablanca",    33.5731f,   -7.5898f},
    /* North America (8) */
    {"纽约",       "New York",      40.7128f,  -74.0060f},
    {"洛杉矶",     "Los Angeles",   34.0522f, -118.2437f},
    {"旧金山",     "San Francisco", 37.7749f, -122.4194f},
    {"芝加哥",     "Chicago",       41.8781f,  -87.6298f},
    {"迈阿密",     "Miami",         25.7617f,  -80.1918f},
    {"多伦多",     "Toronto",       43.6532f,  -79.3832f},
    {"温哥华",     "Vancouver",     49.2827f, -123.1207f},
    {"墨西哥城",   "Mexico City",   19.4326f,  -99.1332f},
    /* South America (4) */
    {"圣保罗",     "Sao Paulo",    -23.5505f,  -46.6333f},
    {"布宜诺斯",   "Buenos Aires", -34.6037f,  -58.3816f},
    {"利马",       "Lima",         -12.0464f,  -77.0428f},
    {"波哥大",     "Bogota",         4.7110f,  -74.0721f},
    /* Oceania (2) */
    {"悉尼",       "Sydney",       -33.8688f,  151.2093f},
    {"奥克兰",     "Auckland",     -36.8485f,  174.7633f},
};

_Static_assert(sizeof(k_world_cities) / sizeof(k_world_cities[0]) == 56u,
               "k_world_cities must contain 56 global major cities");

/* Exact Q12 reciprocals 4096 / n for n = 0..64 (zero-division coastline blend) */
static const uint16_t k_recip64_q12[65] = {
       0u, 4096u, 2048u, 1365u, 1024u,  819u,  683u,  585u,
     512u,  455u,  410u,  372u,  341u,  315u,  293u,  273u,
     256u,  241u,  228u,  216u,  205u,  195u,  186u,  178u,
     171u,  164u,  158u,  152u,  146u,  141u,  137u,  132u,
     128u,  124u,  120u,  117u,  114u,  111u,  108u,  105u,
     102u,  100u,   98u,   95u,   93u,   91u,   89u,   87u,
      85u,   84u,   82u,   80u,   79u,   77u,   76u,   74u,
      73u,   72u,   71u,   69u,   68u,   67u,   66u,   65u,
      64u,
};

/* Precomputed real-world metropolitan hubs for night-side amber city lights */
typedef struct {
    float lat_deg;
    float lon_deg;
    float radius_u;     /* in 64x32 map units */
    uint8_t intensity;
} we_urban_hub_t;

static const we_urban_hub_t k_urban_hubs[] = {
    /* East China / Yangtze / Bohai / Pearl River */
    {31.2f, 121.5f, 3.8f, 255u}, {39.9f, 116.4f, 3.6f, 245u},
    {23.0f, 113.8f, 3.4f, 240u}, {34.3f, 108.9f, 2.6f, 185u},
    {30.6f, 104.1f, 2.6f, 195u}, {30.6f, 114.3f, 2.8f, 210u},
    {25.0f, 121.5f, 2.2f, 215u}, {41.8f, 123.4f, 2.4f, 175u},
    /* Japan & Korea */
    {35.7f, 139.7f, 3.4f, 255u}, {34.7f, 135.5f, 2.6f, 230u},
    {37.5f, 127.0f, 2.6f, 235u},
    /* Europe */
    {51.5f,  -0.1f, 3.6f, 250u}, {48.9f,   2.4f, 3.4f, 240u},
    {51.2f,   6.8f, 3.6f, 245u}, {45.5f,   9.2f, 3.0f, 225u},
    {40.4f,  -3.7f, 2.8f, 205u}, {52.5f,  13.4f, 2.8f, 210u},
    {55.8f,  37.6f, 3.0f, 220u}, {41.0f,  29.0f, 2.4f, 200u},
    /* North America */
    {40.7f, -74.0f, 4.0f, 255u}, {41.9f, -87.6f, 3.4f, 230u},
    {34.0f,-118.2f, 3.2f, 235u}, {37.8f,-122.4f, 2.6f, 215u},
    {29.8f, -95.4f, 3.0f, 210u}, {33.7f, -84.4f, 2.8f, 195u},
    {25.8f, -80.2f, 2.4f, 200u}, {19.4f, -99.1f, 2.8f, 215u},
    /* India / Middle East / SE Asia / Nile / S. America / Australia */
    {28.6f,  77.2f, 3.8f, 235u}, {19.1f,  72.9f, 3.2f, 220u},
    {22.6f,  88.4f, 3.0f, 205u}, {13.1f,  80.3f, 2.6f, 185u},
    {30.0f,  31.2f, 2.6f, 230u}, {25.2f,  55.3f, 2.4f, 215u},
    {13.7f, 100.5f, 2.6f, 195u}, { 1.3f, 103.8f, 2.4f, 215u},
    {-6.2f, 106.8f, 2.6f, 190u}, {-23.5f,-46.6f, 3.0f, 220u},
    {-34.6f,-58.4f, 2.6f, 195u}, {-33.9f,151.2f, 2.4f, 195u},
};

typedef struct {
    int16_t x;
    int16_t y;
    uint8_t bright;
    uint8_t tint;            /* 0=cool white, 1=ice blue, 2=warm ivory */
    uint8_t phase;
} we_star_t;

typedef struct {
    /* Runtime SRAM LUTs (unpacked once on enter -> L1-cache resident, zero static BSS) */
    uint32_t pal_rb[MP_EARTH_PAL_SIZE];     /* (r << 16) | b for SWAR bilinear */
    uint8_t pal_g[MP_EARTH_PAL_SIZE];
    uint8_t pal_kind[MP_EARTH_PAL_SIZE];
    uint8_t cloud_map[WE_CLOUD_H * WE_CLOUD_W];
    uint8_t city_map[WE_CLOUD_H * WE_CLOUD_W];
    we_star_t stars[WE_STAR_COUNT];

    /* City & view modes */
    uint8_t city_idx;
    bool forecast_mode;      /* false=实况, true=预报 12h curve */
    bool card_expanded;      /* true=expanded 12h rich forecast HUD */
    uint8_t light_mode;      /* 0=orbital terminator, 1=night city lights, 2=full day */

    /* Continuous smooth zoom (1.0x..3.5x) & pinch */
    float zoom;
    float tgt_zoom;
    float pinch_zoom0;
    bool pinching;

    /* 3D Globe orientation & motion (radians) */
    float cam_lon;
    float cam_lat;
    float vel_lon;
    float vel_lat;
    float tgt_lon;
    float tgt_lat;
    bool slewing;

    /* Derived sphere geometry & solar vector */
    float cur_radius;
    float cur_cy;
    float sun_x;
    float sun_y;
    float sun_z;
    float cloud_phase;
    float pulse_phase;

    /* Touch drag & 320ms deferred single-tap tracking */
    bool dragging;
    bool drag_moved;
    int16_t drag_start_x;
    int16_t drag_start_y;
    int16_t last_x;
    int16_t last_y;
    uint32_t last_move_ms;

    bool pending_tap;
    int16_t pending_tap_x;
    int16_t pending_tap_y;
    uint32_t pending_tap_ms;

    /* Arbitrary globe point pick state (MP_WX_SLOT_PICK) */
    bool pick_active;
    uint8_t pick_surface_kind;
    float pick_lat;
    float pick_lon;
    uint32_t pick_seq;
    char pick_label_zh[32];
    char pick_label_en[32];

    /* Bottom bar & zoom rail flat press highlight */
    uint8_t press_id;        /* 1..4 */
    uint16_t press_ms;
    uint8_t rail_press;      /* 1=+, 2=reset, 3=- */

    /* Live Open-Meteo telemetry & shared IP geolocation */
    mp_geo_t geo;
    mp_wx_snapshot_t wx;
    uint32_t geo_seq;
    uint32_t elapsed_ms;
    uint32_t last_geo_req_ms;
    uint32_t last_wx_poll_ms;
    uint16_t cloud_scale_q8; /* procedural cloud opacity scaled by live cloud_cover */
    bool user_picked;
    bool prev_online;
    uint8_t *earth_idx;      /* PSRAM-inflated 320x160 palette index, freed in we_exit */

#ifndef MP_UI_INSPECT
    /* On-demand PSRAM globe backdrop cache (no stars/active beacon/rail, freed in we_exit). */
    uint16_t *globe_cache;
    bool chrome_valid;
    uint8_t c_city;
    bool c_fc;
    bool c_card;
    int16_t c_zoom_q100;
    uint8_t c_light;
    uint8_t c_press;
    uint8_t c_rail;
    bool c_en;
    uint32_t c_wx_seq;
    uint32_t c_geo_seq;
    uint32_t c_pick_seq;
    bool globe_valid;
    float g_lon, g_lat, g_r, g_cy, g_sx, g_sy, g_sz;
    uint32_t g_cq;
    uint8_t g_light;
    uint8_t g_city;
    uint16_t g_cloud_q8;
    uint32_t g_geo_seq;
    uint32_t g_pick_seq;
    uint32_t g_star_tick;
    int16_t pbx0, pby0, pbx1, pby1;
#endif
} weather_state_t;

_Static_assert(sizeof(weather_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "weather_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ── Exact 3D Projection, Unprojection & Offline Place Resolver ─────────── */
void mp_we_project_latlon(float lat_deg, float lon_deg,
                          float cam_lon_rad, float cam_lat_rad,
                          float *vx, float *vy, float *vz)
{
    float lat = lat_deg * WE_DEG2RAD_F;
    float lon = lon_deg * WE_DEG2RAD_F;
    float cl = cosf(lat);
    float wx = cl * sinf(lon);
    float wy = sinf(lat);
    float wz = cl * cosf(lon);

    float cy = cosf(cam_lon_rad), sy = sinf(cam_lon_rad);
    float cp = cosf(cam_lat_rad), sp = sinf(cam_lat_rad);
    if (vx) *vx = cy * wx - sy * wz;
    if (vy) *vy = -sy * sp * wx + cp * wy - cy * sp * wz;
    if (vz) *vz = sy * cp * wx + sp * wy + cy * cp * wz;
}

bool mp_we_unproject_screen(float sx, float sy,
                            float cx, float cy, float radius,
                            float cam_lon_rad, float cam_lat_rad,
                            float *out_lat_deg, float *out_lon_deg)
{
    if (!isfinite(sx) || !isfinite(sy) || !isfinite(cx) || !isfinite(cy) ||
        !isfinite(radius) || !isfinite(cam_lon_rad) || !isfinite(cam_lat_rad) ||
        radius <= 1.0f) {
        return false;
    }
    float inv_r = 1.0f / radius;
    float vx = (sx - cx) * inv_r;
    float vy = (cy - sy) * inv_r;
    float r2 = vx * vx + vy * vy;
    if (r2 > 1.0f) return false;

    float vz = sqrtf((r2 < 1.0f) ? (1.0f - r2) : 0.0f);
    float c_lon = cosf(cam_lon_rad), s_lon = sinf(cam_lon_rad);
    float c_lat = cosf(cam_lat_rad), s_lat = sinf(cam_lat_rad);

    /* Exact inverse M (orthonormal transpose of M^T) */
    float wx =  c_lon * vx - s_lon * s_lat * vy + s_lon * c_lat * vz;
    float wy =               c_lat * vy         + s_lat * vz;
    float wz = -s_lon * vx - c_lon * s_lat * vy + c_lon * c_lat * vz;
    if (wy > 1.0f) wy = 1.0f;
    if (wy < -1.0f) wy = -1.0f;

    float lat = asinf(wy) * WE_RAD2DEG_F;
    float lon = atan2f(wx, wz) * WE_RAD2DEG_F;
    if (out_lat_deg) *out_lat_deg = lat;
    if (out_lon_deg) *out_lon_deg = lon;
    return true;
}

static float we_great_circle_km(float lat1_deg, float lon1_deg,
                                float lat2_deg, float lon2_deg)
{
    float dlat = (lat2_deg - lat1_deg) * WE_DEG2RAD_F;
    float dlon = (lon2_deg - lon1_deg) * WE_DEG2RAD_F;
    float la1 = lat1_deg * WE_DEG2RAD_F;
    float la2 = lat2_deg * WE_DEG2RAD_F;
    float s1 = sinf(dlat * 0.5f);
    float s2 = sinf(dlon * 0.5f);
    float a = s1 * s1 + cosf(la1) * cosf(la2) * s2 * s2;
    if (a < 0.0f) a = 0.0f;
    if (a > 1.0f) a = 1.0f;
    return 2.0f * 6371.0f * asinf(sqrtf(a));
}

void mp_we_resolve_place_label(float lat_deg, float lon_deg,
                               uint8_t surface_kind, bool en,
                               char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    if (!isfinite(lat_deg)) lat_deg = 0.0f;
    if (!isfinite(lon_deg)) lon_deg = 0.0f;
    if (lat_deg < -90.0f) lat_deg = -90.0f;
    if (lat_deg > 90.0f) lat_deg = 90.0f;
    while (lon_deg > 180.0f) lon_deg -= 360.0f;
    while (lon_deg < -180.0f) lon_deg += 360.0f;

    const size_t n = sizeof(k_world_cities) / sizeof(k_world_cities[0]);
    size_t best_i = 0u;
    float best_km = 1e9f;
    for (size_t i = 0u; i < n; ++i) {
        float d = we_great_circle_km(lat_deg, lon_deg,
                                     k_world_cities[i].lat, k_world_cities[i].lon);
        if (d < best_km) {
            best_km = d;
            best_i = i;
        }
    }

    if (best_km < 120.0f) {
        snprintf(out, cap, "%s", en ? k_world_cities[best_i].en : k_world_cities[best_i].zh);
        return;
    }
    if (best_km < 450.0f) {
        if (en) {
            snprintf(out, cap, "Near %s", k_world_cities[best_i].en);
        } else {
            snprintf(out, cap, "近%s", k_world_cities[best_i].zh);
        }
        return;
    }

    /* Polar regions */
    if (lat_deg <= -65.0f) {
        const char *lbl = (surface_kind == MP_EARTH_KIND_OCEAN)
            ? (en ? "Southern Ocean" : "南大洋")
            : (en ? "Antarctica" : "南极洲");
        snprintf(out, cap, "%s", lbl);
        return;
    }
    if (lat_deg >= 66.5f) {
        const char *lbl;
        if (surface_kind == MP_EARTH_KIND_OCEAN) {
            lbl = en ? "Arctic Ocean" : "北冰洋";
        } else if (lon_deg >= -75.0f && lon_deg <= -10.0f) {
            lbl = en ? "Greenland" : "格陵兰";
        } else {
            lbl = en ? "Arctic" : "北极地区";
        }
        snprintf(out, cap, "%s", lbl);
        return;
    }

    /* Ocean basins */
    if (surface_kind == MP_EARTH_KIND_OCEAN) {
        const char *lbl;
        if (lat_deg < -55.0f) {
            lbl = en ? "Southern Ocean" : "南大洋";
        } else if (lat_deg >= 30.0f && lat_deg <= 46.0f && lon_deg >= -6.0f && lon_deg <= 37.0f) {
            lbl = en ? "Mediterranean" : "地中海";
        } else if (lon_deg >= 20.0f && lon_deg <= 146.0f && lat_deg < 30.0f &&
                   (lon_deg < 105.0f || lat_deg < -8.0f)) {
            lbl = en ? "Indian Ocean" : "印度洋";
        } else if ((lon_deg >= -70.0f && lon_deg <= 20.0f) ||
                   (lon_deg >= -98.0f && lon_deg < -70.0f && lat_deg > 10.0f && lat_deg < 32.0f)) {
            lbl = (lat_deg >= 0.0f)
                ? (en ? "N. Atlantic" : "北大西洋")
                : (en ? "S. Atlantic" : "南大西洋");
        } else {
            lbl = (lat_deg >= 0.0f)
                ? (en ? "N. Pacific" : "北太平洋")
                : (en ? "S. Pacific" : "南太平洋");
        }
        snprintf(out, cap, "%s", lbl);
        return;
    }

    /* Continental & land fallbacks */
    const char *lbl;
    if (lat_deg <= -60.0f) {
        lbl = en ? "Antarctica" : "南极洲";
    } else if (lon_deg >= -75.0f && lon_deg <= -10.0f && lat_deg >= 59.0f) {
        lbl = en ? "Greenland" : "格陵兰";
    } else if (lon_deg <= -30.0f) {
        lbl = (lat_deg >= 12.0f)
            ? (en ? "North America" : "北美洲")
            : (en ? "South America" : "南美洲");
    } else if (lon_deg <= 60.0f) {
        if (lat_deg >= 36.0f && lon_deg >= -25.0f && lon_deg <= 50.0f) {
            lbl = en ? "Europe" : "欧洲";
        } else if (lat_deg >= 36.0f && lon_deg > 50.0f) {
            lbl = en ? "Asia" : "亚洲";
        } else if (lat_deg >= 12.0f && lon_deg >= 34.0f) {
            lbl = en ? "Middle East" : "中东";
        } else {
            lbl = en ? "Africa" : "非洲";
        }
    } else {
        if (lat_deg <= -10.0f && lon_deg >= 110.0f) {
            lbl = en ? "Oceania" : "大洋洲";
        } else {
            lbl = en ? "Asia" : "亚洲";
        }
    }
    snprintf(out, cap, "%s", lbl);
}

void mp_we_format_coords(float lat_deg, float lon_deg, char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    if (!isfinite(lat_deg)) lat_deg = 0.0f;
    if (!isfinite(lon_deg)) lon_deg = 0.0f;
    if (lat_deg < -90.0f) lat_deg = -90.0f;
    if (lat_deg > 90.0f) lat_deg = 90.0f;
    while (lon_deg > 180.0f) lon_deg -= 360.0f;
    while (lon_deg < -180.0f) lon_deg += 360.0f;

    char ns = (lat_deg >= 0.0f) ? 'N' : 'S';
    char ew = (lon_deg >= 0.0f) ? 'E' : 'W';
    float alat = fabsf(lat_deg);
    float alon = fabsf(lon_deg);
    if (alat < 0.05f) { alat = 0.0f; ns = 'N'; }
    if (alon < 0.05f) { alon = 0.0f; ew = 'E'; }
    int lat10 = mp_clampi((int)(alat * 10.0f + 0.5f), 0, 900);
    int lon10 = mp_clampi((int)(alon * 10.0f + 0.5f), 0, 1800);
    snprintf(out, cap, "%d.%d°%c %d.%d°%c", lat10 / 10, lat10 % 10, ns, lon10 / 10, lon10 % 10, ew);
}

/* ── Fast Pure-Float Math Helpers (Zero double) ─────────────────────────── */
static float we_wrap_angle(float a)
{
    while (a > WE_PI_F) a -= WE_TWO_PI_F;
    while (a < -WE_PI_F) a += WE_TWO_PI_F;
    return a;
}

/* Abramowitz & Stegun single-precision asinf: max error 0.004 deg across [-1, 1] */
static inline float we_fast_asinf(float x)
{
    float ax = (x < 0.0f) ? -x : x;
    if (ax >= 1.0f) return (x < 0.0f) ? -WE_HALF_PI_F : WE_HALF_PI_F;
    float poly = 1.5707288f + ax * (-0.2121144f + ax * (0.0742610f - ax * 0.0187293f));
    float r = WE_HALF_PI_F - mp_sqrtf(1.0f - ax) * poly;
    return (x < 0.0f) ? -r : r;
}

/* Fast minimax atan2f returning equirectangular u in [0, 1) directly */
static inline float we_fast_atan2_u(float y, float x)
{
    float ax = (x < 0.0f) ? -x : x;
    float ay = (y < 0.0f) ? -y : y;
    if (ax + ay < 1e-6f) return 0.5f;
    float mn = (ax < ay) ? ax : ay;
    float mx = (ax > ay) ? ax : ay;
    float a = mn / mx;
    float s = a * a;
    float r = ((-0.04649647f * s + 0.15931422f) * s - 0.32762276f) * s * a + a;
    if (ay > ax) r = WE_HALF_PI_F - r;
    if (x < 0.0f) r = WE_PI_F - r;
    if (y < 0.0f) r = -r;
    float u = r * WE_INV_TWO_PI_F + 0.5f;
    if (u >= 1.0f) u -= 1.0f;
    if (u < 0.0f) u += 1.0f;
    return u;
}

static inline uint32_t we_hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static inline float we_val_noise2d(int ix, int iy, int pw, int ph, uint32_t seed)
{
    uint32_t wx = (uint32_t)(((ix % pw) + pw) % pw);
    uint32_t wy = (uint32_t)(((iy % ph) + ph) % ph);
    uint32_t h = we_hash_u32((wx * 374761393u) ^ (wy * 668265263u) ^ seed);
    return (float)(h & 0xFFFFu) * (1.0f / 65535.0f);
}

static float we_smooth_tile_noise(float x, float y, int pw, int ph, uint32_t seed)
{
    int ix = mp_ifloorf(x);
    int iy = mp_ifloorf(y);
    float fx = x - (float)ix;
    float fy = y - (float)iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float n00 = we_val_noise2d(ix,     iy,     pw, ph, seed);
    float n10 = we_val_noise2d(ix + 1, iy,     pw, ph, seed);
    float n01 = we_val_noise2d(ix,     iy + 1, pw, ph, seed);
    float n11 = we_val_noise2d(ix + 1, iy + 1, pw, ph, seed);
    float top = n00 + (n10 - n00) * fx;
    float bot = n01 + (n11 - n01) * fx;
    return top + (bot - top) * fy;
}

/* ── Procedural Asset Precomputation (Once on App Enter, < 1ms) ─────────── */
static void we_build_cloud_and_city_maps(weather_state_t *st)
{
    /* 1. Unpack Blue Marble palette into SRAM SWAR tables for fast bilinear */
    for (uint32_t i = 0u; i < MP_EARTH_PAL_SIZE; ++i) {
        uint32_t p = mp_earth_tex_pal[i];
        uint32_t r = (p >> 16) & 0xFFu;
        uint32_t g = (p >> 8) & 0xFFu;
        uint32_t b = p & 0xFFu;
        st->pal_rb[i] = (r << 16) | b;
        st->pal_g[i] = (uint8_t)g;
        st->pal_kind[i] = (uint8_t)((p >> 24) & 0x3u);
    }

    /* 2. Seamless 64x32 jet-stream wispy fBm cloud density map */
    for (uint32_t y = 0u; y < WE_CLOUD_H; ++y) {
        float v = ((float)y + 0.5f) / (float)WE_CLOUD_H;
        float lat_abs = fabsf(v - 0.5f) * 2.0f; /* 0=equator, 1=pole */
        /* Realistic ITCZ & mid-latitude storm bands */
        float band = 0.72f + 0.28f * mp_cosf((lat_abs - 0.48f) * 6.5f);
        float shear = mp_sinf(v * WE_TWO_PI_F * 2.0f) * 0.55f;
        for (uint32_t x = 0u; x < WE_CLOUD_W; ++x) {
            float u = ((float)x + 0.5f) / (float)WE_CLOUD_W;
            /* Domain warp for swirling synoptic cloud fronts */
            float wx = we_smooth_tile_noise(u * 4.0f, v * 4.0f, 4, 4, 0x11A3u);
            float wy = we_smooth_tile_noise(u * 4.0f + 1.7f, v * 4.0f + 0.9f, 4, 4, 0x55C7u);
            float uu = u + (wx - 0.5f) * 0.14f + shear * 0.08f;
            float vv = v + (wy - 0.5f) * 0.11f;
            float n1 = we_smooth_tile_noise(uu * 6.0f,  vv * 4.0f,  6,  4,  0x2B41u);
            float n2 = we_smooth_tile_noise(uu * 12.0f, vv * 8.0f,  12, 8,  0x7E19u);
            float n3 = we_smooth_tile_noise(uu * 24.0f, vv * 16.0f, 24, 16, 0x9C35u);
            float fbm = (n1 * 0.54f + n2 * 0.30f + n3 * 0.16f) * band;
            int iv = mp_clampi((int)(fbm * 255.0f + 0.5f), 0, 255);
            st->cloud_map[y * WE_CLOUD_W + x] = (uint8_t)iv;
        }
    }

    /* 3. 64x32 real-world metropolitan density map for night amber city lights */
    memset(st->city_map, 0, sizeof(st->city_map));
    const size_t hub_cnt = sizeof(k_urban_hubs) / sizeof(k_urban_hubs[0]);
    for (uint32_t y = 0u; y < WE_CLOUD_H; ++y) {
        float py = (float)y + 0.5f;
        for (uint32_t x = 0u; x < WE_CLOUD_W; ++x) {
            float px = (float)x + 0.5f;
            float acc = 0.0f;
            for (size_t h = 0u; h < hub_cnt; ++h) {
                float hu = (k_urban_hubs[h].lon_deg / 360.0f + 0.5f) * (float)WE_CLOUD_W;
                float hv = (0.5f - k_urban_hubs[h].lat_deg / 180.0f) * (float)WE_CLOUD_H;
                float dx = fabsf(px - hu);
                if (dx > (float)WE_CLOUD_W * 0.5f) dx = (float)WE_CLOUD_W - dx;
                float dy = py - hv;
                float rad = k_urban_hubs[h].radius_u;
                float d2 = (dx * dx + dy * dy) / (rad * rad);
                if (d2 < 1.0f) {
                    float w = 1.0f - d2;
                    acc += w * w * (float)k_urban_hubs[h].intensity;
                }
            }
            /* Subtle background temperate population scatter (15..55 deg N) */
            float lat_deg = (0.5f - py / (float)WE_CLOUD_H) * 180.0f;
            if (lat_deg > 10.0f && lat_deg < 56.0f) {
                acc += 14.0f;
            }
            int iv = mp_clampi((int)(acc + 0.5f), 0, 255);
            st->city_map[y * WE_CLOUD_W + x] = (uint8_t)iv;
        }
    }

    /* 4. Deterministic deep-space starfield inside globe viewport */
    for (uint32_t i = 0u; i < WE_STAR_COUNT; ++i) {
        uint32_t h1 = we_hash_u32(i * 1973u + 0x4A1Cu);
        uint32_t h2 = we_hash_u32(i * 9277u + 0x8F2Du);
        st->stars[i].x = (int16_t)(16u + (h1 % 448u));
        st->stars[i].y = (int16_t)(54u + ((h1 >> 12) % 306u));
        st->stars[i].bright = (uint8_t)(75u + (h2 % 165u));
        st->stars[i].tint = (uint8_t)((h2 >> 10) % 3u);
        st->stars[i].phase = (uint8_t)((h2 >> 16) & 0xFFu);
    }
}

static bool we_is_online(const mp_ctx_t *ctx)
{
    return (ctx && ctx->sensors) ? ctx->sensors->wifi_online : false;
}

static bool we_slot_available(const weather_state_t *st, uint8_t slot)
{
    if (slot == MP_WX_SLOT_LOCAL) return st->geo.valid;
    if (slot == MP_WX_SLOT_PICK) return st->pick_active;
    return slot >= 1u && slot <= WE_PRESET_COUNT;
}

static void we_slot_coords(const weather_state_t *st, uint8_t slot,
                           float *lat, float *lon, int16_t *lat_disp, int16_t *lon_disp)
{
    if (slot == MP_WX_SLOT_PICK && st->pick_active) {
        if (lat) *lat = st->pick_lat;
        if (lon) *lon = st->pick_lon;
        if (lat_disp) *lat_disp = (int16_t)(st->pick_lat + (st->pick_lat >= 0.0f ? 0.5f : -0.5f));
        if (lon_disp) *lon_disp = (int16_t)(st->pick_lon + (st->pick_lon >= 0.0f ? 0.5f : -0.5f));
        return;
    }
    if (slot == MP_WX_SLOT_LOCAL && st->geo.valid) {
        if (lat) *lat = st->geo.lat;
        if (lon) *lon = st->geo.lon;
        if (lat_disp) *lat_disp = (int16_t)(st->geo.lat + (st->geo.lat >= 0.0f ? 0.5f : -0.5f));
        if (lon_disp) *lon_disp = (int16_t)(st->geo.lon + (st->geo.lon >= 0.0f ? 0.5f : -0.5f));
        return;
    }
    uint8_t pi = (slot >= 1u && slot <= WE_PRESET_COUNT) ? (uint8_t)(slot - 1u) : 0u;
    if (lat) *lat = k_presets[pi].lat_deg;
    if (lon) *lon = k_presets[pi].lon_deg;
    if (lat_disp) *lat_disp = k_presets[pi].lat_disp;
    if (lon_disp) *lon_disp = k_presets[pi].lon_disp;
}

static const char *we_slot_name(const weather_state_t *st, uint8_t slot, bool en)
{
    if (slot == MP_WX_SLOT_PICK && st->pick_active) {
        const char *lbl = en ? st->pick_label_en : st->pick_label_zh;
        if (lbl[0] != '\0') return lbl;
        return en ? "Pin" : "选点";
    }
    if (slot == MP_WX_SLOT_LOCAL && st->geo.valid) {
        if (st->geo.city[0] != '\0') return st->geo.city;
        return en ? "Local" : "本地";
    }
    uint8_t pi = (slot >= 1u && slot <= WE_PRESET_COUNT) ? (uint8_t)(slot - 1u) : 0u;
    return en ? k_presets[pi].name_en : k_presets[pi].name_zh;
}

/* Cycle through local + 6 preset cities (slots 0..6); from PICK jump to first/last */
static uint8_t we_step_slot(const weather_state_t *st, int dir)
{
    const uint8_t preset_slots = WE_PRESET_COUNT + 1u; /* 0..6 */
    if (st->city_idx == MP_WX_SLOT_PICK) {
        if (dir >= 0) return st->geo.valid ? MP_WX_SLOT_LOCAL : 1u;
        return (uint8_t)WE_PRESET_COUNT;
    }
    uint8_t idx = (st->city_idx < preset_slots) ? st->city_idx : 1u;
    for (uint8_t n = 0u; n < preset_slots; ++n) {
        idx = (dir >= 0) ? (uint8_t)((idx + 1u) % preset_slots)
                         : (uint8_t)((idx + preset_slots - 1u) % preset_slots);
        if (we_slot_available(st, idx)) return idx;
    }
    return 1u;
}

static uint8_t we_sample_surface_kind(const weather_state_t *st, float lat_deg, float lon_deg)
{
    if (!st || !st->earth_idx) return 0xFFu;
    float u = lon_deg * (1.0f / 360.0f) + 0.5f;
    while (u < 0.0f) u += 1.0f;
    while (u >= 1.0f) u -= 1.0f;
    float v = 0.5f - lat_deg * (1.0f / 180.0f);
    int tx = mp_clampi((int)(u * (float)MP_EARTH_TEX_W), 0, (int)MP_EARTH_TEX_W - 1);
    int ty = mp_clampi((int)(v * (float)(MP_EARTH_TEX_H - 1u) + 0.5f), 0, (int)MP_EARTH_TEX_H - 1);
    uint8_t idx = st->earth_idx[(uint32_t)ty * MP_EARTH_TEX_W + (uint32_t)tx];
    return st->pal_kind[idx];
}

static void we_update_cloud_scale(weather_state_t *st)
{
    uint8_t slot = (st->city_idx < WE_CITY_COUNT) ? st->city_idx : 1u;
    const mp_wx_sample_t *s = &st->wx.slots[slot];
    if (s->valid && s->has_cloud) {
        uint32_t pct = (s->cloud_pct <= 100u) ? s->cloud_pct : 100u;
        st->cloud_scale_q8 = (uint16_t)((pct * 320u + 50u) / 100u);
    } else {
        st->cloud_scale_q8 = 160u;
    }
}

static void we_request_active(const mp_ctx_t *ctx, weather_state_t *st, bool force)
{
    if (!we_slot_available(st, st->city_idx)) st->city_idx = 1u;
    float lat = 0.0f, lon = 0.0f;
    we_slot_coords(st, st->city_idx, &lat, &lon, NULL, NULL);
    mp_weather_net_request(st->city_idx, lat, lon, we_is_online(ctx), force);
    mp_weather_net_sync(&st->wx);
    we_update_cloud_scale(st);
}

static void we_set_target_zoom(weather_state_t *st, float z)
{
    st->tgt_zoom = mp_clampf(z, WE_ZOOM_MIN, WE_ZOOM_MAX);
}

static void we_cycle_zoom(weather_state_t *st)
{
    if (st->tgt_zoom < 1.75f) st->tgt_zoom = 2.1f;
    else if (st->tgt_zoom < 2.85f) st->tgt_zoom = 3.2f;
    else st->tgt_zoom = 1.0f;
}

/* Compute target world-space unit solar vector for active lighting mode */
static void we_target_sun_vec(const mp_ctx_t *ctx, const weather_state_t *st,
                              float *sx, float *sy, float *sz)
{
    if (st->light_mode == 1u) {
        /* Night City-Lights mode: place sun behind camera so front face is deep night */
        float cy = mp_cosf(st->cam_lon), sy_a = mp_sinf(st->cam_lon);
        float cp = mp_cosf(st->cam_lat), sp = mp_sinf(st->cam_lat);
        float vx = -0.34f, vy = -0.14f, vz = -0.93f;
        float ty = cp * vy + sp * vz;
        float tz = -sp * vy + cp * vz;
        *sx = cy * vx + sy_a * tz;
        *sy = ty;
        *sz = -sy_a * vx + cy * tz;
        return;
    }
    if (st->light_mode == 2u) {
        /* Full Daylight mode: sun slightly upper-left behind camera */
        float cy = mp_cosf(st->cam_lon), sy_a = mp_sinf(st->cam_lon);
        float cp = mp_cosf(st->cam_lat), sp = mp_sinf(st->cam_lat);
        float vx = -0.26f, vy = 0.24f, vz = 0.935f;
        float ty = cp * vy + sp * vz;
        float tz = -sp * vy + cp * vz;
        *sx = cy * vx + sy_a * tz;
        *sy = ty;
        *sz = -sy_a * vx + cy * tz;
        return;
    }
    /* Mode 0: Real UTC subsolar point when SNTP-synced; fixed neutral angle otherwise. */
    float slon_deg = -45.0f;
    float slat_deg = 17.5f;
    if (ctx && ctx->sensors && ctx->sensors->time_synced && ctx->sensors->epoch_s > 1700000000u) {
        uint32_t ep = ctx->sensors->epoch_s;
        float utc_hr = (float)(ep % 86400u) * (1.0f / 3600.0f);
        slon_deg = 180.0f - utc_hr * 15.0f;
        float doy = (float)((ep / 86400u) % 365u);
        slat_deg = -23.44f * mp_cosf(WE_TWO_PI_F * (doy + 10.0f) * (1.0f / 365.0f));
    }
    float slon = we_wrap_angle(slon_deg * WE_DEG2RAD_F);
    float slat = slat_deg * WE_DEG2RAD_F;
    float csl = mp_cosf(slat);
    *sx = csl * mp_sinf(slon);
    *sy = mp_sinf(slat);
    *sz = csl * mp_cosf(slon);
}

static void we_select_city(mp_ctx_t *ctx, weather_state_t *st, uint8_t idx, bool haptic)
{
    idx = (uint8_t)(idx % WE_CITY_COUNT);
    if (!we_slot_available(st, idx)) idx = 1u;
    if (idx != MP_WX_SLOT_PICK) {
        st->pick_active = false;
    }
    st->city_idx = idx;
    if (haptic) st->user_picked = true;
    float lat = 0.0f, lon = 0.0f;
    we_slot_coords(st, idx, &lat, &lon, NULL, NULL);
    st->tgt_lon = we_wrap_angle(lon * WE_DEG2RAD_F);
    st->tgt_lat = mp_clampf(lat * WE_DEG2RAD_F, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);
    st->slewing = true;
    st->vel_lon = 0.0f;
    st->vel_lat = 0.0f;
    we_request_active(ctx, st, false);
    if (haptic) {
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
    }
}

/* Project city/pick slot lat/lon to view space (vx, vy, vz) */
static void we_project_city(const weather_state_t *st, uint8_t idx,
                            float *vx, float *vy, float *vz)
{
    float lat_deg = 0.0f, lon_deg = 0.0f;
    we_slot_coords(st, idx, &lat_deg, &lon_deg, NULL, NULL);
    mp_we_project_latlon(lat_deg, lon_deg, st->cam_lon, st->cam_lat, vx, vy, vz);
}

static void we_commit_globe_tap(mp_ctx_t *ctx, weather_state_t *st,
                                int16_t tap_x, int16_t tap_y)
{
    /* 1. If close (< 22px) to a visible preset or local city pin, snap to that city */
    int best = -1;
    float best_d2 = 22.0f * 22.0f;
    for (uint8_t i = 0u; i <= WE_PRESET_COUNT; ++i) {
        if (!we_slot_available(st, i)) continue;
        float vx, vy, vz;
        we_project_city(st, i, &vx, &vy, &vz);
        if (vz <= 0.08f) continue;
        float sx = WE_GLOBE_CX + vx * st->cur_radius;
        float sy = st->cur_cy - vy * st->cur_radius;
        float dx = (float)tap_x - sx;
        float dy = (float)tap_y - sy;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = (int)i;
        }
    }
    if (best >= 0) {
        we_select_city(ctx, st, (uint8_t)best, true);
        return;
    }

    /* 2. Otherwise unproject exact (tap_x, tap_y) -> (lat, lon) on the 3D globe */
    float lat_deg = 0.0f, lon_deg = 0.0f;
    if (!mp_we_unproject_screen((float)tap_x, (float)tap_y,
                                WE_GLOBE_CX, st->cur_cy, st->cur_radius,
                                st->cam_lon, st->cam_lat, &lat_deg, &lon_deg)) {
        return; /* tapped deep space outside globe */
    }

    st->pick_active = true;
    st->pick_lat = lat_deg;
    st->pick_lon = lon_deg;
    st->pick_surface_kind = we_sample_surface_kind(st, lat_deg, lon_deg);
    mp_we_resolve_place_label(lat_deg, lon_deg, st->pick_surface_kind, false,
                              st->pick_label_zh, sizeof(st->pick_label_zh));
    mp_we_resolve_place_label(lat_deg, lon_deg, st->pick_surface_kind, true,
                              st->pick_label_en, sizeof(st->pick_label_en));
    st->city_idx = MP_WX_SLOT_PICK;
    st->user_picked = true;
    st->pick_seq++;
    st->tgt_lon = we_wrap_angle(lon_deg * WE_DEG2RAD_F);
    st->tgt_lat = mp_clampf(lat_deg * WE_DEG2RAD_F, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);
    st->slewing = true;
    st->vel_lon = 0.0f;
    st->vel_lat = 0.0f;

    mp_weather_net_request(MP_WX_SLOT_PICK, lat_deg, lon_deg, we_is_online(ctx), true);
    mp_weather_net_sync(&st->wx);
    we_update_cloud_scale(st);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
}

/* ── App Lifecycle ──────────────────────────────────────────────────────── */
static uint8_t we_session_tab(const void *state)
{
    const weather_state_t *st = (const weather_state_t *)state;
    return (st->city_idx <= WE_PRESET_COUNT) ? st->city_idx : 0u;
}

static bool we_on_back(mp_ctx_t *ctx, void *state)
{
    weather_state_t *st = (weather_state_t *)state;
    if (!st) return false;
    if (st->card_expanded) {
        st->card_expanded = false;
        st->pending_tap = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

static void we_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    weather_state_t *st = (weather_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->earth_idx = (uint8_t *)mp_asset_alloc_psram(MP_EARTH_TEX_PIXELS);
    if (st->earth_idx &&
        !mp_zlib_inflate(mp_earth_tex_idx_z, sizeof(mp_earth_tex_idx_z),
                         st->earth_idx, MP_EARTH_TEX_PIXELS, MP_EARTH_TEX_IDX_ADLER32)) {
        mp_asset_free(st->earth_idx);
        st->earth_idx = NULL;
    }
    we_build_cloud_and_city_maps(st);

    bool online = we_is_online(ctx);
    st->prev_online = online;
    if (mp_tz_net_get_geo(&st->geo) && st->geo.valid) {
        st->geo_seq = 1u;
    } else if (online) {
        st->last_geo_req_ms = 1u;
        mp_tz_net_request_geo();
    }

    if (tab >= 1u && tab <= WE_PRESET_COUNT) {
        st->city_idx = tab;
        st->user_picked = true;
    } else {
        st->city_idx = st->geo.valid ? MP_WX_SLOT_LOCAL : 1u;
        st->user_picked = false;
    }
    float lat = 0.0f, lon = 0.0f;
    we_slot_coords(st, st->city_idx, &lat, &lon, NULL, NULL);
    st->cam_lon = we_wrap_angle(lon * WE_DEG2RAD_F);
    st->cam_lat = mp_clampf(lat * WE_DEG2RAD_F, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);
    st->tgt_lon = st->cam_lon;
    st->tgt_lat = st->cam_lat;
    st->zoom = WE_ZOOM_MIN;
    st->tgt_zoom = WE_ZOOM_MIN;
    st->cur_radius = WE_GLOBE_R_BASE;
    st->cur_cy = WE_GLOBE_CY;
    st->light_mode = 0u;
    we_target_sun_vec(ctx, st, &st->sun_x, &st->sun_y, &st->sun_z);
    mp_weather_net_sync(&st->wx);
    we_request_active(ctx, st, false);
}

static void we_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    weather_state_t *st = (weather_state_t *)state;
    if (st) {
        mp_asset_free(st->earth_idx);
        st->earth_idx = NULL;
#ifndef MP_UI_INSPECT
        if (st->globe_cache) {
            mp_asset_free(st->globe_cache);
            st->globe_cache = NULL;
        }
#endif
    }
    mp_weather_net_stop();
}

static void we_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    weather_state_t *st = (weather_state_t *)state;
    if (!st) return;
    uint32_t raw_dt = (dt_ms > 200u) ? 200u : dt_ms;
    st->elapsed_ms += raw_dt;
    float dt = (float)dt_ms * 0.001f;
    if (dt > 0.05f) dt = 0.05f;

    /* Commit deferred single-tap after 320ms double-tap disambiguation window */
    if (st->pending_tap && !st->dragging && !st->pinching && ctx) {
        int32_t age = (int32_t)(ctx->now_ms - st->pending_tap_ms);
        if (age < 0) {
            st->pending_tap = false;
        } else if (age >= (int32_t)MP_KEY_DBL_WINDOW_MS) {
            int16_t tx = st->pending_tap_x;
            int16_t ty = st->pending_tap_y;
            st->pending_tap = false;
            we_commit_globe_tap(ctx, st, tx, ty);
        }
    }

    bool online = we_is_online(ctx);
    mp_geo_t g = {0};
    if (mp_tz_net_get_geo(&g) && g.valid) {
        bool geo_changed = !st->geo.valid ||
                           fabsf(g.lat - st->geo.lat) > 0.05f ||
                           fabsf(g.lon - st->geo.lon) > 0.05f ||
                           strncmp(g.city, st->geo.city, sizeof(g.city)) != 0;
        if (geo_changed) {
            st->geo = g;
            st->geo_seq++;
            if (!st->user_picked) {
                we_select_city(ctx, st, MP_WX_SLOT_LOCAL, false);
            } else if (st->city_idx == MP_WX_SLOT_LOCAL) {
                we_request_active(ctx, st, false);
            }
        }
    } else if (online && (st->last_geo_req_ms == 0u || (st->elapsed_ms - st->last_geo_req_ms) >= 60000u)) {
        st->last_geo_req_ms = st->elapsed_ms ? st->elapsed_ms : 1u;
        mp_tz_net_request_geo();
    }

    if (online != st->prev_online) {
        st->prev_online = online;
        st->last_wx_poll_ms = st->elapsed_ms;
        we_request_active(ctx, st, false);
    } else if ((st->elapsed_ms - st->last_wx_poll_ms) >= 1000u) {
        st->last_wx_poll_ms = st->elapsed_ms;
        we_request_active(ctx, st, false);
    } else if (mp_weather_net_sync(&st->wx)) {
        we_update_cloud_scale(st);
    }

    if (st->press_ms > 0u) {
        st->press_ms = (dt_ms >= st->press_ms) ? 0u : (uint16_t)(st->press_ms - dt_ms);
        if (st->press_ms == 0u) st->press_id = 0u;
    }

    /* Smooth drifting clouds & radar beacon pulse */
    st->cloud_phase += dt * 0.55f;
    if (st->cloud_phase >= (float)WE_CLOUD_W) st->cloud_phase -= (float)WE_CLOUD_W;

    st->pulse_phase += dt * 0.92f;
    if (st->pulse_phase >= 1.0f) st->pulse_phase -= 1.0f;

    /* Smooth continuous zoom animation (1.0x..3.5x -> R=148..518) */
    if (!st->pinching) {
        float zk = mp_clampf(dt * 10.5f, 0.04f, 0.45f);
        st->zoom += (st->tgt_zoom - st->zoom) * zk;
        if (fabsf(st->tgt_zoom - st->zoom) < 0.004f) {
            st->zoom = st->tgt_zoom;
        }
        st->cur_radius = WE_GLOBE_R_BASE * st->zoom;
    }
    st->cur_cy = WE_GLOBE_CY;

    /* Smooth auto-slew to selected city/pick OR silky inertial spin */
    if (!st->dragging && !st->pinching) {
        if (st->slewing) {
            float dlon = we_wrap_angle(st->tgt_lon - st->cam_lon);
            float dlat = st->tgt_lat - st->cam_lat;
            float sk = mp_clampf(dt * 7.8f, 0.03f, 0.36f);
            st->cam_lon = we_wrap_angle(st->cam_lon + dlon * sk);
            st->cam_lat = mp_clampf(st->cam_lat + dlat * sk, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);
            if (fabsf(dlon) < 0.0025f && fabsf(dlat) < 0.0025f) {
                st->cam_lon = st->tgt_lon;
                st->cam_lat = st->tgt_lat;
                st->slewing = false;
            }
        } else {
            float speed = fabsf(st->vel_lon) + fabsf(st->vel_lat);
            if (speed > 0.004f) {
                st->cam_lon = we_wrap_angle(st->cam_lon + st->vel_lon * dt);
                float next_lat = st->cam_lat + st->vel_lat * dt;
                st->cam_lat = mp_clampf(next_lat, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);
                if (st->cam_lat != next_lat) st->vel_lat = 0.0f;
                float damp = mp_clampf(1.0f - dt * 3.2f, 0.65f, 0.985f);
                st->vel_lon *= damp;
                st->vel_lat *= damp;
            } else {
                st->vel_lon = 0.0f;
                st->vel_lat = 0.0f;
            }
        }
    }

    /* Smooth solar vector transition */
    float tsx, tsy, tsz;
    we_target_sun_vec(ctx, st, &tsx, &tsy, &tsz);
    float lk = mp_clampf(dt * 6.5f, 0.03f, 0.35f);
    st->sun_x += (tsx - st->sun_x) * lk;
    st->sun_y += (tsy - st->sun_y) * lk;
    st->sun_z += (tsz - st->sun_z) * lk;
    float slen = mp_sqrtf(st->sun_x * st->sun_x + st->sun_y * st->sun_y + st->sun_z * st->sun_z);
    if (slen > 0.001f) {
        float inv = 1.0f / slen;
        st->sun_x *= inv;
        st->sun_y *= inv;
        st->sun_z *= inv;
    }
}

static bool we_in_zoom_rail(int x, int y)
{
    return x >= WE_RAIL_X0 && x <= WE_RAIL_X1 && y >= WE_RAIL_Y0 && y <= WE_RAIL_Y1;
}

static uint8_t we_rail_cell(int y)
{
    if (y < WE_RAIL_Y0 + 40) return 1u; /* + */
    if (y < WE_RAIL_Y0 + 80) return 2u; /* reset */
    return 3u;                          /* - */
}

/* ── Input Handling ─────────────────────────────────────────────────────── */
static void we_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    weather_state_t *st = (weather_state_t *)state;
    if (!ctx || !st || !ev) return;

    /* Two-finger pinch & contact cancellation */
    if (ev->type == MP_INP_CANCEL) {
        st->dragging = false;
        st->pinching = false;
        st->pending_tap = false;
        st->rail_press = 0u;
        st->vel_lon = 0.0f;
        st->vel_lat = 0.0f;
        return;
    }
    if (ev->type == MP_INP_PINCH_BEGIN) {
        st->pinching = true;
        st->dragging = false;
        st->pending_tap = false;
        st->slewing = false;
        st->rail_press = 0u;
        st->card_expanded = false;
        st->vel_lon = 0.0f;
        st->vel_lat = 0.0f;
        st->pinch_zoom0 = st->zoom;
        st->tgt_zoom = st->zoom;
        return;
    }
    if (ev->type == MP_INP_PINCH_UPDATE) {
        if (st->pinching) {
            float prev_z = st->zoom;
            float scale = (float)ev->scale_q16 * (1.0f / 65536.0f);
            float next_z = mp_clampf(st->pinch_zoom0 * scale, WE_ZOOM_MIN, WE_ZOOM_MAX);
            st->zoom = next_z;
            st->tgt_zoom = next_z;
            st->cur_radius = WE_GLOBE_R_BASE * st->zoom;
            int prev_d = (int)(prev_z * 100.0f + 0.5f);
            int next_d = (int)(next_z * 100.0f + 0.5f);
            mp_shell_detent(ctx, prev_d, next_d, 25, 100, 350);
        }
        return;
    }
    if (ev->type == MP_INP_PINCH_END) {
        st->pinching = false;
        st->tgt_zoom = st->zoom;
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK || ev->type == MP_INP_INTERACT_RIGHT) {
        st->pending_tap = false;
        we_select_city(ctx, st, we_step_slot(st, 1), true);
        return;
    }
    if (ev->type == MP_INP_INTERACT_LEFT) {
        st->pending_tap = false;
        we_select_city(ctx, st, we_step_slot(st, -1), true);
        return;
    }

    /* Silky 2-axis globe touch drag (blocked on zoom rail and expanded card) */
    if (ev->type == MP_INP_DOWN) {
        if (!st->card_expanded && we_in_zoom_rail(ev->x, ev->y)) {
            st->rail_press = we_rail_cell(ev->y);
            st->pending_tap = false;
            return;
        }
        if (!st->card_expanded && ev->y >= WE_VIEW_Y0 && ev->y < WE_VIEW_Y1) {
            st->dragging = true;
            st->drag_moved = false;
            st->drag_start_x = ev->x;
            st->drag_start_y = ev->y;
            st->slewing = false;
            st->vel_lon = 0.0f;
            st->vel_lat = 0.0f;
            st->last_x = ev->x;
            st->last_y = ev->y;
            st->last_move_ms = ev->now_ms;
        } else {
            st->pending_tap = false;
        }
        return;
    }

    if (ev->type == MP_INP_MOVE) {
        if (st->rail_press != 0u) {
            if (!we_in_zoom_rail(ev->x, ev->y)) st->rail_press = 0u;
            return;
        }
        if (!st->dragging) return;

        int tdx = (int)ev->x - (int)st->drag_start_x;
        int tdy = (int)ev->y - (int)st->drag_start_y;
        if (tdx * tdx + tdy * tdy >= 49) {
            st->drag_moved = true;
            st->pending_tap = false;
        }

        int dx = (int)ev->x - (int)st->last_x;
        int dy = (int)ev->y - (int)st->last_y;
        if (!dx && !dy) return;

        /* Latitude-compensated drag sensitivity scaled by current zoom radius */
        float rad_per_px = 1.15f / (st->cur_radius > 40.0f ? st->cur_radius : WE_GLOBE_R_BASE);
        float cos_lat = mp_cosf(st->cam_lat);
        if (cos_lat < 0.30f) cos_lat = 0.30f;
        float dlon = -(float)dx * (rad_per_px / cos_lat);
        float dlat = (float)dy * rad_per_px;

        st->cam_lon = we_wrap_angle(st->cam_lon + dlon);
        st->cam_lat = mp_clampf(st->cam_lat + dlat, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);

        uint32_t dt_ms = ev->now_ms - st->last_move_ms;
        if (dt_ms < 8u) dt_ms = 8u;
        if (dt_ms > 80u) dt_ms = 80u;
        float dt = (float)dt_ms * 0.001f;
        float inst_vlon = mp_clampf(dlon / dt, -5.5f, 5.5f);
        float inst_vlat = mp_clampf(dlat / dt, -4.0f, 4.0f);
        st->vel_lon = st->vel_lon * 0.45f + inst_vlon * 0.55f;
        st->vel_lat = st->vel_lat * 0.45f + inst_vlat * 0.55f;

        st->last_x = ev->x;
        st->last_y = ev->y;
        st->last_move_ms = ev->now_ms;
        return;
    }

    if (ev->type == MP_INP_UP) {
        st->rail_press = 0u;
        if (st->dragging) {
            if (!st->drag_moved || ev->now_ms - st->last_move_ms > 90u) {
                st->vel_lon = 0.0f;
                st->vel_lat = 0.0f;
            }
            st->dragging = false;
        }
        return;
    }

    /* Swipe-up on telemetry strip expands 12h card; swipe-down on card collapses it */
    if (ev->type == MP_INP_SWIPE_UP) {
        st->pending_tap = false;
        int y0 = (int)ev->y - (int)ev->dy;
        if (!st->card_expanded && y0 >= WE_STRIP_LINE_Y - 8 && y0 < WE_BAR_LINE_Y) {
            st->card_expanded = true;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (ev->type == MP_INP_SWIPE_DOWN) {
        st->pending_tap = false;
        int y0 = (int)ev->y - (int)ev->dy;
        if (st->card_expanded && y0 >= WE_CARD_Y0 && y0 < WE_BAR_LINE_Y) {
            st->card_expanded = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Horizontal swipe on telemetry strip or expanded card cycles cities */
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        st->pending_tap = false;
        int y0 = (int)ev->y - (int)ev->dy;
        if ((st->card_expanded && y0 >= WE_CARD_Y0 && y0 < WE_BAR_LINE_Y) ||
            (!st->card_expanded && y0 >= WE_STRIP_LINE_Y && y0 < WE_BAR_LINE_Y)) {
            uint8_t next = we_step_slot(st, (ev->type == MP_INP_SWIPE_LEFT) ? 1 : -1);
            we_select_city(ctx, st, next, true);
        }
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (ev->type == MP_INP_DOUBLE_TAP) st->pending_tap = false;

    /* Top back chevron */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        st->pending_tap = false;
        if (we_on_back(ctx, st)) return;
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Bottom flat hardware bar (y=434..480, 4 existing hitboxes preserved intact) */
    if (ev->y >= WE_BAR_LINE_Y - 4) {
        st->pending_tap = false;
        if (ev->x < 136) {
            st->press_id = 1u;
            st->press_ms = 130u;
            we_select_city(ctx, st, we_step_slot(st, 1), true);
        } else if (ev->x < 240) {
            st->press_id = 2u;
            st->press_ms = 130u;
            st->forecast_mode = !st->forecast_mode;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (ev->x < 344) {
            st->press_id = 3u;
            st->press_ms = 130u;
            st->card_expanded = false;
            we_cycle_zoom(st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            st->press_id = 4u;
            st->press_ms = 130u;
            st->light_mode = (uint8_t)((st->light_mode + 1u) % 3u);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) {
                static const char *const k_lm_zh[3] = {"昼夜光影", "夜景城市灯", "全昼光照"};
                static const char *const k_lm_en[3] = {"Orbital Terminator", "Night City Lights", "Full Daylight"};
                ctx->toast(ctx, ctx->lang_en ? k_lm_en[st->light_mode] : k_lm_zh[st->light_mode]);
            }
        }
        return;
    }

    /* Expanded 12h Forecast Card modal hit handling */
    if (st->card_expanded) {
        st->pending_tap = false;
        /* Tap above card OR tap collapse chevron (top-right of card) -> collapse */
        if (ev->y < WE_CARD_Y0 ||
            (ev->x >= 400 && ev->y >= WE_CARD_Y0 && ev->y <= WE_CARD_Y0 + 52)) {
            st->card_expanded = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Tap card body on error/offline -> retry fetch */
        uint8_t slot = st->city_idx % WE_CITY_COUNT;
        if (!st->wx.slots[slot].valid &&
            (st->wx.state[slot] == MP_WX_NET_ERROR || st->wx.state[slot] == MP_WX_NET_OFFLINE)) {
            we_request_active(ctx, st, true);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Top header city/temp tap -> next city / retry on error */
    if (ev->y < WE_HDR_LINE_Y + 4 && ev->x >= 72) {
        st->pending_tap = false;
        if (ev->x >= 336) {
            mp_wx_net_state_t ns = st->wx.state[st->city_idx % WE_CITY_COUNT];
            if (ns == MP_WX_NET_ERROR || ns == MP_WX_NET_OFFLINE || ns == MP_WX_NET_STALE) {
                if (!st->geo.valid && we_is_online(ctx)) {
                    st->last_geo_req_ms = st->elapsed_ms ? st->elapsed_ms : 1u;
                    mp_tz_net_request_geo();
                }
                we_request_active(ctx, st, true);
            } else {
                st->forecast_mode = !st->forecast_mode;
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            we_select_city(ctx, st, we_step_slot(st, 1), true);
        }
        return;
    }

    /* Tap lower telemetry strip -> expand rich 12h Forecast Card HUD */
    if (ev->y >= WE_STRIP_LINE_Y && ev->y < WE_BAR_LINE_Y) {
        st->pending_tap = false;
        uint8_t slot = st->city_idx % WE_CITY_COUNT;
        if (!st->wx.slots[slot].valid && st->wx.state[slot] == MP_WX_NET_ERROR) {
            we_request_active(ctx, st, true);
        }
        st->card_expanded = true;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Right-edge floating zoom rail (+ / reset / -) */
    if (we_in_zoom_rail(ev->x, ev->y)) {
        st->pending_tap = false;
        uint8_t cell = we_rail_cell(ev->y);
        if (cell == 1u) {
            we_set_target_zoom(st, st->tgt_zoom + 0.5f);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (cell == 2u) {
            we_set_target_zoom(st, WE_ZOOM_MIN);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            we_set_target_zoom(st, st->tgt_zoom - 0.5f);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Globe viewport: double-tap zooms + slews; single-tap defers 320ms to pick */
    if (ev->y >= WE_VIEW_Y0 && ev->y < WE_VIEW_Y1) {
        if (ev->type == MP_INP_DOUBLE_TAP) {
            st->pending_tap = false;
            we_cycle_zoom(st);
            float ulat = 0.0f, ulon = 0.0f;
            if (mp_we_unproject_screen((float)ev->x, (float)ev->y,
                                       WE_GLOBE_CX, st->cur_cy, st->cur_radius,
                                       st->cam_lon, st->cam_lat, &ulat, &ulon)) {
                st->tgt_lon = we_wrap_angle(ulon * WE_DEG2RAD_F);
                st->tgt_lat = mp_clampf(ulat * WE_DEG2RAD_F, -WE_TILT_LIMIT_F, WE_TILT_LIMIT_F);
                st->slewing = true;
                st->vel_lon = 0.0f;
                st->vel_lat = 0.0f;
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        st->pending_tap = true;
        st->pending_tap_x = ev->x;
        st->pending_tap_y = ev->y;
        st->pending_tap_ms = ev->now_ms;
    }
}

/* ── Procedural Anti-Aliased Vector Weather Icons ───────────────────────── */
static void we_draw_cloud_shape(mp_canvas_t *fb, float cx, float cy, float s, uint16_t col)
{
    mp_gfx_fill_circle(fb, cx - 5.2f * s, cy + 2.0f * s, 4.4f * s, col, 255u);
    mp_gfx_fill_circle(fb, cx + 5.0f * s, cy + 2.2f * s, 4.0f * s, col, 255u);
    mp_gfx_fill_circle(fb, cx - 0.8f * s, cy - 1.2f * s, 5.4f * s, col, 255u);
    mp_gfx_fill_rect(fb, (int)(cx - 5.2f * s), (int)(cy + 1.5f * s),
                     (int)(10.4f * s + 0.5f), (int)(4.8f * s + 0.5f), col);
}

static void we_draw_wx_icon(mp_canvas_t *fb, float cx, float cy, float s, we_wx_kind_t kind)
{
    if (kind == WE_WX_SUNNY) {
        mp_gfx_fill_circle(fb, cx, cy, 4.8f * s, WE_C_AMBER, 255u);
        for (int i = 0; i < 8; ++i) {
            float a = (float)i * (WE_PI_F * 0.25f);
            float ca = mp_cosf(a), sa = mp_sinf(a);
            mp_gfx_line(fb, cx + ca * 7.0f * s, cy + sa * 7.0f * s,
                        cx + ca * 9.8f * s, cy + sa * 9.8f * s,
                        1.6f * s, MP_C_ORANGE, 240u);
        }
        return;
    }
    if (kind == WE_WX_PARTLY) {
        float scx = cx + 4.0f * s;
        float scy = cy - 4.0f * s;
        mp_gfx_fill_circle(fb, scx, scy, 4.2f * s, WE_C_AMBER, 255u);
        for (int i = 0; i < 5; ++i) {
            float a = -2.35f + (float)i * 0.78f;
            float ca = mp_cosf(a), sa = mp_sinf(a);
            mp_gfx_line(fb, scx + ca * 6.0f * s, scy + sa * 6.0f * s,
                        scx + ca * 8.2f * s, scy + sa * 8.2f * s,
                        1.4f * s, MP_C_ORANGE, 225u);
        }
        we_draw_cloud_shape(fb, cx - 1.2f * s, cy + 1.8f * s, s * 0.92f, WE_C_CLOUD_LT);
        return;
    }
    if (kind == WE_WX_CLOUDY) {
        we_draw_cloud_shape(fb, cx + 2.8f * s, cy - 2.0f * s, s * 0.76f, WE_C_CLOUD_DK);
        we_draw_cloud_shape(fb, cx - 1.2f * s, cy + 1.6f * s, s * 0.94f, WE_C_CLOUD_LT);
        return;
    }
    if (kind == WE_WX_SHOWER_SUN) {
        mp_gfx_fill_circle(fb, cx + 4.4f * s, cy - 4.4f * s, 3.8f * s, WE_C_AMBER, 255u);
        we_draw_cloud_shape(fb, cx - 1.0f * s, cy - 0.2f * s, s * 0.88f, WE_C_CLOUD_LT);
        mp_gfx_line(fb, cx - 3.6f * s, cy + 6.4f * s, cx - 5.2f * s, cy + 10.2f * s,
                    1.6f * s, WE_C_SKY, 245u);
        mp_gfx_line(fb, cx + 1.8f * s, cy + 6.4f * s, cx + 0.2f * s, cy + 10.2f * s,
                    1.6f * s, WE_C_SKY, 245u);
        return;
    }
    if (kind == WE_WX_RAIN) {
        we_draw_cloud_shape(fb, cx, cy - 1.4f * s, s * 0.92f, WE_C_CLOUD_LT);
        for (int i = -1; i <= 1; ++i) {
            float rx = cx + (float)i * 4.2f * s;
            mp_gfx_line(fb, rx, cy + 5.8f * s, rx - 1.8f * s, cy + 10.2f * s,
                        1.6f * s, WE_C_SKY, 245u);
        }
        return;
    }
    /* WE_WX_CLEAR_NIGHT: crisp crescent moon + star glint */
    mp_gfx_fill_circle(fb, cx - 1.0f * s, cy, 6.4f * s, WE_C_AMBER, 255u);
    mp_gfx_fill_circle(fb, cx + 2.4f * s, cy - 2.2f * s, 5.6f * s, WE_C_BG, 255u);
    mp_gfx_fill_circle(fb, cx + 6.4f * s, cy - 5.2f * s, 1.3f * s, WE_C_INK, 235u);
    mp_gfx_fill_circle(fb, cx + 7.2f * s, cy + 3.0f * s, 1.0f * s, WE_C_SKY, 210u);
}

/* ── Fast Bilinear Cloud/City Map Sampler (Integer, Zero sinf) ──────────── */
static inline __attribute__((always_inline)) uint32_t we_sample_cloud_q8(const uint8_t *cmap, uint32_t u_q8, uint32_t v_q8)
{
    uint32_t x0 = (u_q8 >> 8) & (WE_CLOUD_W - 1u);
    uint32_t x1 = (x0 + 1u) & (WE_CLOUD_W - 1u);
    uint32_t y0 = (v_q8 >> 8) & (WE_CLOUD_H - 1u);
    uint32_t y1 = (y0 + 1u) & (WE_CLOUD_H - 1u);
    uint32_t fx = u_q8 & 255u;
    uint32_t fy = v_q8 & 255u;
    uint32_t r0 = y0 << 6;
    uint32_t r1 = y1 << 6;
    uint32_t c00 = cmap[r0 + x0];
    uint32_t c10 = cmap[r0 + x1];
    uint32_t c01 = cmap[r1 + x0];
    uint32_t c11 = cmap[r1 + x1];
    uint32_t top = c00 * (256u - fx) + c10 * fx;
    uint32_t bot = c01 * (256u - fx) + c11 * fx;
    return (top * (256u - fy) + bot * fy) >> 16;
}

/* Exact 32-bit unsigned division by 5 for all x in [0, 81919]:
 * 5 * 52429 = 262145 = 2^18 + 1; max product 81919 * 52429 = 4,294,931,251 < 2^32. */
static inline uint32_t we_div5_u32(uint32_t x)
{
    return (x * 52429u) >> 18;
}

/* ── Fast Single-Pixel 3D Earth Shader (SWAR Bilinear + Coastline Sharpen) ─
 * day_mode: 1 = sunlit span (sun_cos >= 0.34), -1 = night span (<= -0.16), 0 = mixed.
 * no_rim:   true when nz >= 0.85 across the span (zero Fresnel scatter contribution).
 * hi_zoom:  true when zoom > 1.35x -> sub-texel coastline sharpening + de-blocked city lights. */
static inline __attribute__((always_inline)) uint16_t we_shade_earth_q8(
    const weather_state_t *st, uint32_t u_q8, uint32_t v_q8,
    float nz, float sun_cos, uint32_t c_off1, uint32_t c_off2,
    int day_mode, bool no_rim, bool hi_zoom, uint32_t edge_aa)
{
    uint32_t tx0 = u_q8 >> 8;
    uint32_t tx1 = (tx0 + 1u == MP_EARTH_TEX_W) ? 0u : (tx0 + 1u);
    uint32_t ty0 = v_q8 >> 8;
    uint32_t ty1 = (ty0 + 1u < MP_EARTH_TEX_H) ? (ty0 + 1u) : ty0;

    uint32_t row0 = (ty0 << 8) + (ty0 << 6); /* ty0 * 320 */
    uint32_t row1 = (ty1 << 8) + (ty1 << 6);
    const uint8_t *eidx = st->earth_idx;
    uint8_t i00 = eidx[row0 + tx0];
    uint8_t i10 = eidx[row0 + tx1];
    uint8_t i01 = eidx[row1 + tx0];
    uint8_t i11 = eidx[row1 + tx1];

    uint32_t sr, sg, sb;
    uint8_t kind = st->pal_kind[i00];
    if (i00 == i10 && i00 == i01 && i00 == i11) {
        uint32_t rb = st->pal_rb[i00];
        sr = (rb >> 16) & 0xFFu;
        sg = st->pal_g[i00];
        sb = rb & 0xFFu;
    } else {
        uint32_t fx = (u_q8 & 255u) >> 2;  /* 0..63 */
        uint32_t fy = (v_q8 & 255u) >> 2;  /* 0..63 */
        uint32_t ifx = 64u - fx;
        uint32_t ify = 64u - fy;
        uint32_t w00 = (ifx * ify) >> 6;
        uint32_t w10 = (fx  * ify) >> 6;
        uint32_t w01 = (ifx * fy)  >> 6;
        uint32_t w11 = 64u - w00 - w10 - w01;

        uint8_t k00 = st->pal_kind[i00];
        uint8_t k10 = st->pal_kind[i10];
        uint8_t k01 = st->pal_kind[i01];
        uint8_t k11 = st->pal_kind[i11];
        uint32_t l_cov = (k00 ? w00 : 0u) + (k10 ? w10 : 0u) +
                         (k01 ? w01 : 0u) + (k11 ? w11 : 0u);

        if (hi_zoom && l_cov > 0u && l_cov < 64u) {
            /* Sub-texel coastline sharpening: separate pure ocean & pure land/ice,
             * apply steep 1-2px ramp around l_cov=32 + subtle littoral highlight. */
            uint32_t o_rb = 0u, o_g = 0u, l_rb = 0u, l_g = 0u;
            uint32_t ice_w = 0u;
            if (k00) { l_rb += st->pal_rb[i00] * w00; l_g += st->pal_g[i00] * w00; if (k00 == MP_EARTH_KIND_ICE) ice_w += w00; }
            else     { o_rb += st->pal_rb[i00] * w00; o_g += st->pal_g[i00] * w00; }
            if (k10) { l_rb += st->pal_rb[i10] * w10; l_g += st->pal_g[i10] * w10; if (k10 == MP_EARTH_KIND_ICE) ice_w += w10; }
            else     { o_rb += st->pal_rb[i10] * w10; o_g += st->pal_g[i10] * w10; }
            if (k01) { l_rb += st->pal_rb[i01] * w01; l_g += st->pal_g[i01] * w01; if (k01 == MP_EARTH_KIND_ICE) ice_w += w01; }
            else     { o_rb += st->pal_rb[i01] * w01; o_g += st->pal_g[i01] * w01; }
            if (k11) { l_rb += st->pal_rb[i11] * w11; l_g += st->pal_g[i11] * w11; if (k11 == MP_EARTH_KIND_ICE) ice_w += w11; }
            else     { o_rb += st->pal_rb[i11] * w11; o_g += st->pal_g[i11] * w11; }

            uint32_t inv_l = k_recip64_q12[l_cov];
            uint32_t inv_o = k_recip64_q12[64u - l_cov];
            uint32_t lr = ((l_rb >> 16) * inv_l) >> 12;
            uint32_t lg = (l_g * inv_l) >> 12;
            uint32_t lb = ((l_rb & 0xFFFFu) * inv_l) >> 12;
            uint32_t or_ = ((o_rb >> 16) * inv_o) >> 12;
            uint32_t og = (o_g * inv_o) >> 12;
            uint32_t ob = ((o_rb & 0xFFFFu) * inv_o) >> 12;

            uint32_t sharp;
            if (l_cov <= 26u) sharp = 0u;
            else if (l_cov >= 38u) sharp = 64u;
            else sharp = ((l_cov - 26u) * 342u) >> 6; /* [0..64] crisp 1-2px ramp */
            uint32_t isharp = 64u - sharp;

            sr = (or_ * isharp + lr * sharp) >> 6;
            sg = (og  * isharp + lg * sharp) >> 6;
            sb = (ob  * isharp + lb * sharp) >> 6;

            /* Subtle shoreline highlight right along the sub-texel boundary */
            if (l_cov >= 24u && l_cov <= 40u) {
                uint32_t cd = (l_cov >= 32u) ? (l_cov - 32u) : (32u - l_cov);
                uint32_t shore = (8u - cd) * 4u; /* 0..32 */
                sr += shore >> 2;
                sg += (shore * 3u) >> 2;
                sb += shore;
                if (sr > 255u) sr = 255u;
                if (sg > 255u) sg = 255u;
                if (sb > 255u) sb = 255u;
            }
            kind = (l_cov >= 32u) ? ((ice_w * 2u >= l_cov) ? MP_EARTH_KIND_ICE : MP_EARTH_KIND_LAND)
                                  : MP_EARTH_KIND_OCEAN;
        } else {
            /* 4-tap SWAR bilinear blend (overflow-proof: max channel sum = 255 * 64 = 16320) */
            uint32_t rb = (st->pal_rb[i00] * w00 + st->pal_rb[i10] * w10 +
                           st->pal_rb[i01] * w01 + st->pal_rb[i11] * w11) >> 6;
            sg = (st->pal_g[i00] * w00 + st->pal_g[i10] * w10 +
                  st->pal_g[i01] * w01 + st->pal_g[i11] * w11) >> 6;
            sr = (rb >> 16) & 0xFFu;
            sb = rb & 0xFFu;
            if (hi_zoom) {
                kind = (l_cov >= 32u) ? (k00 ? k00 : MP_EARTH_KIND_LAND) : MP_EARTH_KIND_OCEAN;
            }
        }
    }

    /* Dynamic solar day/night terminator (1 / (0.34 - (-0.16)) == 2.0 exact) */
    uint32_t day_q8;
    uint32_t lit_r, lit_g, lit_b;
    if (day_mode > 0 || (day_mode == 0 && sun_cos >= 0.34f)) {
        day_q8 = 256u;
        uint32_t zen_boost = (uint32_t)((sun_cos - 0.25f) * 44.0f);
        lit_r = 256u + zen_boost;
        lit_g = 256u + zen_boost;
        lit_b = 256u + (zen_boost >> 1);
    } else if (day_mode < 0 || sun_cos <= -0.16f) {
        day_q8 = 0u;
        lit_r = 24u;
        lit_g = 34u;
        lit_b = 62u;
    } else {
        float t = (sun_cos + 0.16f) * 2.0f;
        float day_f = t * t * (3.0f - 2.0f * t);
        day_q8 = (uint32_t)(day_f * 256.0f + 0.5f);
        uint32_t zen_boost = (sun_cos > 0.25f) ? (uint32_t)((sun_cos - 0.25f) * 44.0f) : 0u;
        lit_r = 24u + ((day_q8 * (232u + zen_boost)) >> 8);
        lit_g = 34u + ((day_q8 * (222u + zen_boost)) >> 8);
        lit_b = 62u + ((day_q8 * (194u + (zen_boost >> 1))) >> 8);
    }

    uint32_t r = (sr * lit_r) >> 8;
    uint32_t g = (sg * lit_g) >> 8;
    uint32_t b = (sb * lit_b) >> 8;

    /* Subtle ocean solar specular glint on sunlit oceans */
    if (day_mode >= 0 && kind == MP_EARTH_KIND_OCEAN && sun_cos > 0.35f) {
        float sp_f = sun_cos * nz;
        if (sp_f > 0.68f) {
            float g2 = (sp_f - 0.68f) * (1.0f / 0.32f);
            uint32_t gl = (uint32_t)(g2 * g2 * 52.0f);
            r += gl >> 1;
            g += (gl * 3u) >> 2;
            b += gl;
        }
    }

    /* Fast reciprocal /5 for both 64x32 cloud LUT & night city grid (zero hardware DIV) */
    uint32_t cu_base = we_div5_u32(u_q8); /* [0, 320*256) -> [0, 64*256) exact */
    uint32_t cv_base = we_div5_u32(v_q8); /* [0, 160*256) -> [0, 32*256) exact */

    /* Warm amber metropolitan city lights on night-side land (de-blocked at high zoom) */
    if (day_mode <= 0 && kind == MP_EARTH_KIND_LAND && day_q8 < 116u) {
        uint32_t urban;
        if (hi_zoom) {
            urban = we_sample_cloud_q8(st->city_map, cu_base & 0x3FFFu, cv_base & 0x1FFFu);
        } else {
            uint32_t cx = cu_base >> 8;
            uint32_t cy = cv_base >> 8;
            if (cx >= WE_CLOUD_W) cx = WE_CLOUD_W - 1u;
            if (cy >= WE_CLOUD_H) cy = WE_CLOUD_H - 1u;
            urban = st->city_map[(cy << 6) + cx];
        }
        if (urban > 10u) {
            uint32_t hx = hi_zoom ? (u_q8 >> 6) : tx0;
            uint32_t hy = hi_zoom ? (v_q8 >> 6) : ty0;
            uint32_t h = (hx * 374761393u + hy * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            uint32_t spk = (h >> 24) & 0xFFu;
            uint32_t night_w = (116u - day_q8) * 2u; /* 0..232 */
            uint32_t base_glow = (urban * night_w) >> 10;
            uint32_t pin = (spk > 152u) ? (((spk - 152u) * urban * night_w) >> 15) : 0u;
            uint32_t glint = base_glow + pin;
            if (glint > 220u) glint = 220u;
            r += glint;
            g += (glint * 184u) >> 8;
            b += (glint * 70u) >> 8;
        }
    }

    /* Procedural 2-layer drifting cloud wisps scaled by live cloud_cover */
    uint32_t c1 = (st->cloud_scale_q8 > 0u)
        ? we_sample_cloud_q8(st->cloud_map, (cu_base + c_off1) & 0x3FFFu, cv_base)
        : 0u;
    if (c1 > 35u) {
        uint32_t c2 = we_sample_cloud_q8(st->cloud_map,
                                         (cu_base + (cv_base >> 1) + c_off2) & 0x3FFFu,
                                         (cv_base + 1280u) & 0x1FFFu);
        uint32_t c_mix = (c1 * 154u + c2 * 102u) >> 8;
        if (c_mix > 122u) {
            uint32_t ca = (((c_mix - 122u) * 215u) >> 7);
            ca = (ca * st->cloud_scale_q8) >> 8;
            if (ca > 210u) ca = 210u;
            /* Sunset/sunrise coral blush right along the solar terminator */
            uint32_t tw_q = 0u;
            if (day_mode <= 0 && sun_cos > -0.213f && sun_cos < 0.173f) {
                float tw = 1.0f - fabsf(sun_cos + 0.02f) * 5.2f;
                if (tw > 0.0f) tw_q = (uint32_t)(tw * tw * 78.0f);
            }
            uint32_t cr = 34u + ((day_q8 * 214u) >> 8) + tw_q;
            uint32_t cg = 46u + ((day_q8 * 204u) >> 8) + (tw_q >> 1);
            uint32_t cb = 74u + ((day_q8 * 180u) >> 8);
            if (cr > 255u) cr = 255u;
            if (cg > 255u) cg = 255u;
            if (cb > 255u) cb = 255u;
            uint32_t inv_ca = 256u - ca;
            r = (r * inv_ca + cr * ca) >> 8;
            g = (g * inv_ca + cg * ca) >> 8;
            b = (b * inv_ca + cb * ca) >> 8;
        }
    }

    /* Crisp cyan-blue atmospheric Fresnel limb scatter (zero contribution for nz >= 0.85) */
    if (!no_rim && (nz < 0.85f || edge_aa < 256u)) {
        float rim = 1.0f - nz;
        float rim3 = rim * rim * rim;
        float rim_lit = 0.28f + 0.72f * mp_clampf(sun_cos + 0.36f, 0.0f, 1.0f);
        float ra = rim3 * rim_lit;
        r += (uint32_t)(42.0f * ra);
        g += (uint32_t)(178.0f * ra);
        b += (uint32_t)(255.0f * ra);
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
        /* Smooth 1px anti-aliased sphere perimeter blending into atmospheric halo */
        if (edge_aa < 256u) {
            uint32_t inv = 256u - edge_aa;
            uint32_t hr = (uint32_t)(22.0f * rim_lit);
            uint32_t hg = (uint32_t)(106.0f * rim_lit);
            uint32_t hb = (uint32_t)(204.0f * rim_lit);
            r = (r * edge_aa + hr * inv) >> 8;
            g = (g * edge_aa + hg * inv) >> 8;
            b = (b * edge_aa + hb * inv) >> 8;
        }
    } else {
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
    }

    return mp_rgb565_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static inline uint16_t we_shade_earth_px(const weather_state_t *st,
                                         float u, float v, float nz,
                                         float sun_cos, uint32_t c_off1,
                                         uint32_t c_off2, bool hi_zoom,
                                         uint32_t edge_aa)
{
    /* Equirectangular Q8 coordinates into 320x160 NASA Blue Marble */
    float u_tex = u * (float)MP_EARTH_TEX_W;
    float v_tex = (1.0f - v) * (float)(MP_EARTH_TEX_H - 1u);
    if (u_tex < 0.0f) u_tex += (float)MP_EARTH_TEX_W;
    if (u_tex >= (float)MP_EARTH_TEX_W) u_tex -= (float)MP_EARTH_TEX_W;
    if (v_tex < 0.0f) v_tex = 0.0f;
    if (v_tex > (float)(MP_EARTH_TEX_H - 1u)) v_tex = (float)(MP_EARTH_TEX_H - 1u);

    uint32_t u_q8 = (uint32_t)(u_tex * 256.0f);
    if (u_q8 >= (MP_EARTH_TEX_W << 8)) u_q8 -= (MP_EARTH_TEX_W << 8);
    uint32_t v_q8 = (uint32_t)(v_tex * 256.0f);
    if (v_q8 >= (MP_EARTH_TEX_H << 8)) v_q8 = (MP_EARTH_TEX_H << 8) - 1u;

    return we_shade_earth_q8(st, u_q8, v_q8, nz, sun_cos, c_off1, c_off2, 0, false, hi_zoom, edge_aa);
}

/* ── Deep-space starfield outside sphere + halo ─────────────────────────── */
static void we_render_stars(const weather_state_t *st, mp_canvas_t *fb, uint32_t now_ms)
{
    const float gcx = WE_GLOBE_CX;
    const float gcy = st->cur_cy;
    const float r_skip = st->cur_radius + WE_HALO_PAD + 2.0f;
    const float r_skip2 = r_skip * r_skip;
    const float t_base = (float)(now_ms >> 5) * 0.07f;

    for (uint32_t i = 0u; i < WE_STAR_COUNT; ++i) {
        int sx = st->stars[i].x;
        int sy = st->stars[i].y;
        float dx = (float)sx - gcx;
        float dy = (float)sy - gcy;
        if (dx * dx + dy * dy <= r_skip2) continue;
        float tw = 0.65f + 0.35f * mp_sinf(t_base + (float)st->stars[i].phase * 0.025f);
        uint32_t br = (uint32_t)((float)st->stars[i].bright * tw);
        uint32_t sr = br, sg = br, sb = br;
        if (st->stars[i].tint == 1u) {
            sr = (br * 195u) >> 8;
            sg = (br * 225u) >> 8;
        } else if (st->stars[i].tint == 2u) {
            sb = (br * 200u) >> 8;
        }
        uint16_t scol = mp_rgb565_rgb((uint8_t)sr, (uint8_t)sg, (uint8_t)sb);
        fb->pixels[sy * fb->width + sx] = scol;
        if (st->stars[i].bright > 205u && sx > 1 && sx < fb->width - 2 &&
            sy > WE_VIEW_Y0 + 1 && sy < WE_VIEW_Y1 - 2) {
            uint16_t dim = mp_rgb565_rgb((uint8_t)(sr >> 2), (uint8_t)(sg >> 2), (uint8_t)(sb >> 2));
            fb->pixels[sy * fb->width + (sx - 1)] = dim;
            fb->pixels[sy * fb->width + (sx + 1)] = dim;
            fb->pixels[(sy - 1) * fb->width + sx] = dim;
            fb->pixels[(sy + 1) * fb->width + sx] = dim;
        }
    }
}

/* ── Hero 3D Orthographic Weather Globe Renderer (sphere + halo only) ───── */
static void we_render_globe_sphere(const weather_state_t *st, mp_canvas_t *fb,
                                   uint32_t c_off1, uint32_t c_off2)
{
    if (!fb || !fb->pixels || !st->earth_idx) return;

    const float R = st->cur_radius;
    const float inv_r = 1.0f / R;
    const float gcx = WE_GLOBE_CX;
    const float gcy = st->cur_cy;
    const float r_out = R + WE_HALO_PAD;
    const float r_out2 = r_out * r_out;
    const float r_aa_in = R - 1.15f;
    const bool hi_zoom = (R > WE_GLOBE_R_BASE * WE_HI_ZOOM_THRESH);

    /* Per-frame orthonormal rotation matrix M (view -> world) & view-space Sun */
    const float cy = mp_cosf(st->cam_lon);
    const float sy = mp_sinf(st->cam_lon);
    const float cp = mp_cosf(st->cam_lat);
    const float sp = mp_sinf(st->cam_lat);

    const float m00 = cy,       m01 = -sy * sp,  m02 = sy * cp;
    const float m11 = cp,       m12 = sp;
    const float m20 = -sy,      m21 = -cy * sp,  m22 = cy * cp;

    const float svx = m00 * st->sun_x + m20 * st->sun_z;
    const float svy = m01 * st->sun_x + m11 * st->sun_y + m21 * st->sun_z;
    const float svz = m02 * st->sun_x + m12 * st->sun_y + m22 * st->sun_z;

    int y_min = mp_ifloorf(gcy - r_out);
    int y_max = mp_iceilf(gcy + r_out);
    if (y_min < WE_VIEW_Y0) y_min = WE_VIEW_Y0;
    if (y_max >= WE_VIEW_Y1) y_max = WE_VIEW_Y1 - 1;

    const int cx_i = (int)gcx;
    const int w_lim = fb->width - 1;

    /* Fast scanline renderer: adaptive 16/8/4-px spans with endpoint reuse */
    for (int y = y_min; y <= y_max; ++y) {
        const float dy = ((float)y + 0.5f) - gcy;
        const float dy2 = dy * dy;
        const float rem_out = r_out2 - dy2;
        if (rem_out <= 0.0f) continue;

        const float py = -dy * inv_r;
        const float py2 = py * py;
        const float row_wx = m01 * py;
        const float row_wy = m11 * py;
        const float row_wz = m21 * py;
        const float row_sun = svy * py;

        const int half_out = (int)mp_sqrtf(rem_out) + 1;
        int x_start = cx_i - half_out;
        int x_end = cx_i + half_out;
        if (x_start < 0) x_start = 0;
        if (x_end > w_lim) x_end = w_lim;

        uint16_t *row = fb->pixels + y * fb->width;
        int x = x_start;
        bool have_ep = false;
        float ep_nz = 0.0f, ep_wy = 0.0f, ep_u = 0.0f, ep_v = 0.0f;

        while (x <= x_end) {
            const float dx = ((float)x + 0.5f) - gcx;
            const float px = dx * inv_r;
            const float rr = px * px + py2;

            if (rr <= 1.0f) {
                /* Adaptive span step: 16-px at high zoom (R>=260, rr<0.50), 8-px interior, 4-px limb */
                int step = 0;
                float px_end = 0.0f;
                float rr_end = 2.0f;
                if (rr <= 0.86f) {
                    if (R >= 260.0f && rr < 0.50f && x + 16 <= x_end) {
                        const float px16 = (((float)(x + 16) + 0.5f) - gcx) * inv_r;
                        const float rr16 = px16 * px16 + py2;
                        if (rr16 < 0.50f) {
                            step = 16;
                            px_end = px16;
                            rr_end = rr16;
                        }
                    }
                    if (step == 0 && rr < 0.72f && x + 8 <= x_end) {
                        const float px8 = (((float)(x + 8) + 0.5f) - gcx) * inv_r;
                        const float rr8 = px8 * px8 + py2;
                        if (rr8 < 0.72f) {
                            step = 8;
                            px_end = px8;
                            rr_end = rr8;
                        }
                    }
                    if (step == 0 && x + 4 <= x_end) {
                        const float px4 = (((float)(x + 4) + 0.5f) - gcx) * inv_r;
                        const float rr4 = px4 * px4 + py2;
                        if (rr4 <= 0.86f) {
                            step = 4;
                            px_end = px4;
                            rr_end = rr4;
                        }
                    }
                }

                if (step > 0) {
                    /* Reuse previous span's right endpoint as left endpoint (50% fewer trig calls) */
                    float nz0, wy0, u0, v0;
                    if (have_ep) {
                        nz0 = ep_nz;
                        wy0 = ep_wy;
                        u0 = ep_u;
                        v0 = ep_v;
                    } else {
                        nz0 = mp_sqrtf(1.0f - rr);
                        const float wx0 = m00 * px + row_wx + m02 * nz0;
                        wy0 = row_wy + m12 * nz0;
                        const float wz0 = m20 * px + row_wz + m22 * nz0;
                        u0 = we_fast_atan2_u(wx0, wz0);
                        v0 = we_fast_asinf(wy0) * WE_INV_PI_F + 0.5f;
                    }

                    const float nz1 = mp_sqrtf(1.0f - rr_end);
                    const float wx1 = m00 * px_end + row_wx + m02 * nz1;
                    const float wy1 = row_wy + m12 * nz1;
                    const float wz1 = m20 * px_end + row_wz + m22 * nz1;
                    const float u1 = we_fast_atan2_u(wx1, wz1);
                    const float v1 = we_fast_asinf(wy1) * WE_INV_PI_F + 0.5f;

                    /* Use fast linear UV interpolation unless crossing dateline or near poles */
                    const float u_lim = (step == 16) ? 0.24f : ((step == 8) ? 0.22f : 0.14f);
                    if (fabsf(u1 - u0) < u_lim && fabsf(wy0) < 0.92f && fabsf(wy1) < 0.92f) {
                        const float inv_s = (step == 16) ? 0.0625f : ((step == 8) ? 0.125f : 0.25f);
                        const float dnz = (nz1 - nz0) * inv_s;
                        float nzz = nz0;
                        float sc = svx * px + row_sun + svz * nz0;
                        const float dsc = svx * inv_r + svz * dnz;
                        const float sc_end = sc + dsc * (float)(step - 1);
                        const bool uv_in = (u0 >= 0.0f && u0 < 1.0f && u1 >= 0.0f && u1 < 1.0f &&
                                            v0 >= 0.0f && v0 <= 1.0f && v1 >= 0.0f && v1 <= 1.0f);
                        const bool all_day = (sc >= 0.34f && sc_end >= 0.34f);
                        const bool all_night = (sc <= -0.16f && sc_end <= -0.16f);
                        const bool no_rim = (nz0 >= 0.85f && nz1 >= 0.85f);
                        if (uv_in) {
                            const int shift = (step == 16) ? 4 : ((step == 8) ? 3 : 2);
                            int32_t u_q16 = (int32_t)(u0 * (float)(MP_EARTH_TEX_W << 16));
                            int32_t u1_q16 = (int32_t)(u1 * (float)(MP_EARTH_TEX_W << 16));
                            int32_t v_q16 = (int32_t)((1.0f - v0) * (float)((MP_EARTH_TEX_H - 1u) << 16));
                            int32_t v1_q16 = (int32_t)((1.0f - v1) * (float)((MP_EARTH_TEX_H - 1u) << 16));
                            const int32_t u_max = (int32_t)((MP_EARTH_TEX_W << 16) - 1u);
                            const int32_t v_max = (int32_t)((MP_EARTH_TEX_H - 1u) << 16);
                            if (u_q16 < 0) u_q16 = 0; else if (u_q16 > u_max) u_q16 = u_max;
                            if (u1_q16 < 0) u1_q16 = 0; else if (u1_q16 > u_max) u1_q16 = u_max;
                            if (v_q16 < 0) v_q16 = 0; else if (v_q16 > v_max) v_q16 = v_max;
                            if (v1_q16 < 0) v1_q16 = 0; else if (v1_q16 > v_max) v1_q16 = v_max;
                            int32_t du_q16 = (u1_q16 - u_q16) / (1 << shift);
                            int32_t dv_q16 = (v1_q16 - v_q16) / (1 << shift);
                            if (all_day && no_rim) {
                                for (int k = 0; k < step; ++k, u_q16 += du_q16, v_q16 += dv_q16, nzz += dnz, sc += dsc) {
                                    row[x + k] = we_shade_earth_q8(st, (uint32_t)u_q16 >> 8, (uint32_t)v_q16 >> 8,
                                                                   nzz, sc, c_off1, c_off2, 1, true, hi_zoom, 256u);
                                }
                            } else if (all_day) {
                                for (int k = 0; k < step; ++k, u_q16 += du_q16, v_q16 += dv_q16, nzz += dnz, sc += dsc) {
                                    row[x + k] = we_shade_earth_q8(st, (uint32_t)u_q16 >> 8, (uint32_t)v_q16 >> 8,
                                                                   nzz, sc, c_off1, c_off2, 1, false, hi_zoom, 256u);
                                }
                            } else if (all_night) {
                                for (int k = 0; k < step; ++k, u_q16 += du_q16, v_q16 += dv_q16, nzz += dnz, sc += dsc) {
                                    row[x + k] = we_shade_earth_q8(st, (uint32_t)u_q16 >> 8, (uint32_t)v_q16 >> 8,
                                                                   nzz, sc, c_off1, c_off2, -1, false, hi_zoom, 256u);
                                }
                            } else {
                                for (int k = 0; k < step; ++k, u_q16 += du_q16, v_q16 += dv_q16, nzz += dnz, sc += dsc) {
                                    row[x + k] = we_shade_earth_q8(st, (uint32_t)u_q16 >> 8, (uint32_t)v_q16 >> 8,
                                                                   nzz, sc, c_off1, c_off2, 0, false, hi_zoom, 256u);
                                }
                            }
                        } else {
                            const float du = (u1 - u0) * inv_s;
                            const float dv = (v1 - v0) * inv_s;
                            float uu = u0, vv = v0;
                            for (int k = 0; k < step; ++k) {
                                row[x + k] = we_shade_earth_px(st, uu, vv, nzz, sc,
                                                               c_off1, c_off2, hi_zoom, 256u);
                                uu += du;
                                vv += dv;
                                nzz += dnz;
                                sc += dsc;
                            }
                        }
                        ep_nz = nz1;
                        ep_wy = wy1;
                        ep_u = u1;
                        ep_v = v1;
                        have_ep = true;
                        x += step;
                        continue;
                    }

                    /* Dateline/pole guard triggered: shade current pixel x with already-computed left endpoint */
                    const float sc0 = svx * px + row_sun + svz * nz0;
                    row[x] = we_shade_earth_px(st, u0, v0, nz0, sc0, c_off1, c_off2, hi_zoom, 256u);
                    have_ep = false;
                    ++x;
                    continue;
                }

                /* Exact per-pixel path (sphere rim & 1px anti-aliased silhouette) */
                float nz, u, v;
                if (have_ep) {
                    nz = ep_nz;
                    u = ep_u;
                    v = ep_v;
                    have_ep = false;
                } else {
                    nz = mp_sqrtf(1.0f - rr);
                    const float wx = m00 * px + row_wx + m02 * nz;
                    const float wy = row_wy + m12 * nz;
                    const float wz = m20 * px + row_wz + m22 * nz;
                    u = we_fast_atan2_u(wx, wz);
                    v = we_fast_asinf(wy) * WE_INV_PI_F + 0.5f;
                }
                const float sc = svx * px + row_sun + svz * nz;

                uint32_t edge_aa = 256u;
                const float d2_px = dx * dx + dy2;
                if (d2_px > r_aa_in * r_aa_in) {
                    const float r_px = mp_sqrtf(d2_px);
                    float f = (R - r_px) * (1.0f / 1.15f);
                    edge_aa = (f <= 0.0f) ? 0u : (uint32_t)(f * 256.0f);
                    if (edge_aa > 256u) edge_aa = 256u;
                }
                row[x] = we_shade_earth_px(st, u, v, nz, sc, c_off1, c_off2, hi_zoom, edge_aa);
            } else {
                have_ep = false;
                const float d2_px = dx * dx + dy2;
                if (d2_px < r_out2) {
                    const float r_px = mp_sqrtf(d2_px);
                    const float t = (r_out - r_px) * (1.0f / WE_HALO_PAD);
                    const float limb_sc = svx * px + row_sun;
                    const float lit = 0.36f + 0.64f * mp_clampf(limb_sc + 0.42f, 0.0f, 1.0f);
                    const float halo = t * t * t * lit;
                    uint32_t hr = (uint32_t)(28.0f * halo);
                    uint32_t hg = (uint32_t)(124.0f * halo);
                    uint32_t hb = (uint32_t)(232.0f * halo);
                    if (hr > 255u) hr = 255u;
                    if (hg > 255u) hg = 255u;
                    if (hb > 255u) hb = 255u;
                    row[x] = mp_rgb565_rgb((uint8_t)hr, (uint8_t)hg, (uint8_t)hb);
                }
            }
            ++x;
        }
    }

    mp_canvas_mark_dirty(fb, 0, WE_VIEW_Y0, fb->width, WE_VIEW_Y1 - WE_VIEW_Y0);
}

/* ── Adaptive Frustum-Culled Lat/Lon Graticule (cached in globe_cache) ──── */
static void we_render_graticule(const weather_state_t *st, mp_canvas_t *fb)
{
    const float R = st->cur_radius;
    const float gcx = WE_GLOBE_CX;
    const float gcy = st->cur_cy;
    const int step_deg = (st->zoom < 1.55f) ? 30 : ((st->zoom < 2.50f) ? 15 : 10);

    /* Visible angular half-angle around camera for cheap frustum culling */
    float vis_r = 255.0f / R;
    if (vis_r > 1.0f) vis_r = 1.0f;
    const float vis_ang = we_fast_asinf(vis_r) + 0.14f;
    const float lat_abs_max = fabsf(st->cam_lat) + vis_ang;
    const bool cull_lon = (lat_abs_max < 1.44f);
    const float dlon_max = cull_lon ? (vis_ang / fmaxf(0.18f, mp_cosf(lat_abs_max)) + 0.16f) : WE_PI_F;

    const float cy = mp_cosf(st->cam_lon), sy = mp_sinf(st->cam_lon);
    const float cp = mp_cosf(st->cam_lat), sp = mp_sinf(st->cam_lat);

    mp_canvas_set_clip(fb, 0, WE_VIEW_Y0, fb->width, WE_VIEW_Y1 - WE_VIEW_Y0);

    /* 1. Parallels (latitude circles aligned to step_deg) */
    const int lat_lim = (80 / step_deg) * step_deg;
    for (int lat_d = -lat_lim; lat_d <= lat_lim; lat_d += step_deg) {
        float lat_r = (float)lat_d * WE_DEG2RAD_F;
        if (fabsf(lat_r - st->cam_lat) > vis_ang) continue;

        uint8_t base_a = (lat_d == 0) ? 56u : 34u;
        float cl = mp_cosf(lat_r), sl = mp_sinf(lat_r);
        bool have = false;
        float px0 = 0.0f, py0 = 0.0f;
        for (int lon_d = -180; lon_d <= 180; lon_d += 6) {
            float lon_r = (float)lon_d * WE_DEG2RAD_F;
            if (cull_lon && fabsf(we_wrap_angle(lon_r - st->cam_lon)) > dlon_max) {
                have = false;
                continue;
            }
            float wx = cl * mp_sinf(lon_r);
            float wy = sl;
            float wz = cl * mp_cosf(lon_r);
            float vx = cy * wx - sy * wz;
            float vy = -sy * sp * wx + cp * wy - cy * sp * wz;
            float vz = sy * cp * wx + sp * wy + cy * cp * wz;
            if (vz > 0.04f) {
                float sx = gcx + vx * R;
                float sy_p = gcy - vy * R;
                if (have) {
                    if (!((px0 < -6.0f && sx < -6.0f) || (px0 > 486.0f && sx > 486.0f) ||
                          (py0 < (float)(WE_VIEW_Y0 - 6) && sy_p < (float)(WE_VIEW_Y0 - 6)) ||
                          (py0 > (float)(WE_VIEW_Y1 + 6) && sy_p > (float)(WE_VIEW_Y1 + 6)))) {
                        float dx = sx - px0, dy = sy_p - py0;
                        if (dx * dx + dy * dy < 120.0f * 120.0f) {
                            uint8_t a = (uint8_t)((float)base_a * mp_clampf(vz * 1.4f, 0.35f, 1.0f));
                            mp_gfx_line(fb, px0, py0, sx, sy_p, 1.0f, WE_C_GRAT, a);
                        }
                    }
                }
                px0 = sx;
                py0 = sy_p;
                have = true;
            } else {
                have = false;
            }
        }
    }

    /* 2. Meridians (longitude arcs) */
    for (int lon_d = -180; lon_d < 180; lon_d += step_deg) {
        float lon_r = (float)lon_d * WE_DEG2RAD_F;
        if (cull_lon && fabsf(we_wrap_angle(lon_r - st->cam_lon)) > dlon_max) continue;

        uint8_t base_a = (lon_d == 0) ? 56u : 34u;
        float slo = mp_sinf(lon_r), clo = mp_cosf(lon_r);
        bool have = false;
        float px0 = 0.0f, py0 = 0.0f;
        for (int lat_d = -80; lat_d <= 80; lat_d += 6) {
            float lat_r = (float)lat_d * WE_DEG2RAD_F;
            if (fabsf(lat_r - st->cam_lat) > vis_ang + 0.12f) {
                have = false;
                continue;
            }
            float cl = mp_cosf(lat_r);
            float wx = cl * slo;
            float wy = mp_sinf(lat_r);
            float wz = cl * clo;
            float vx = cy * wx - sy * wz;
            float vy = -sy * sp * wx + cp * wy - cy * sp * wz;
            float vz = sy * cp * wx + sp * wy + cy * cp * wz;
            if (vz > 0.04f) {
                float sx = gcx + vx * R;
                float sy_p = gcy - vy * R;
                if (have) {
                    if (!((px0 < -6.0f && sx < -6.0f) || (px0 > 486.0f && sx > 486.0f) ||
                          (py0 < (float)(WE_VIEW_Y0 - 6) && sy_p < (float)(WE_VIEW_Y0 - 6)) ||
                          (py0 > (float)(WE_VIEW_Y1 + 6) && sy_p > (float)(WE_VIEW_Y1 + 6)))) {
                        float dx = sx - px0, dy = sy_p - py0;
                        if (dx * dx + dy * dy < 120.0f * 120.0f) {
                            uint8_t a = (uint8_t)((float)base_a * mp_clampf(vz * 1.4f, 0.35f, 1.0f));
                            mp_gfx_line(fb, px0, py0, sx, sy_p, 1.0f, WE_C_GRAT, a);
                        }
                    }
                }
                px0 = sx;
                py0 = sy_p;
                have = true;
            } else {
                have = false;
            }
        }
    }

    mp_canvas_reset_clip(fb);
}

/* ── Static E/W horizon ticks + secondary city waypoints (cached in globe_cache) ─ */
static void we_render_beacons_static(const weather_state_t *st, mp_canvas_t *fb)
{
    const float R = st->cur_radius;
    const float gcx = WE_GLOBE_CX;
    const float gcy = st->cur_cy;

    mp_canvas_set_clip(fb, 0, WE_VIEW_Y0, fb->width, WE_VIEW_Y1 - WE_VIEW_Y0);

    /* Minimal orbital E/W horizon reference ticks in 1x view (strictly inside viewport) */
    if (st->zoom < 1.10f && R < 162.0f) {
        int r_tk = (int)(R + 15.0f);
        mp_gfx_hline(fb, (int)gcx - r_tk - 7, (int)gcy, 7, WE_C_RETICLE, 195u);
        mp_gfx_hline(fb, (int)gcx + r_tk, (int)gcy, 7, WE_C_RETICLE, 195u);
    }

    /* Secondary visible global cities as crisp minimal orbital waypoints */
    for (uint8_t i = 0u; i <= WE_PRESET_COUNT; ++i) {
        if (i == st->city_idx || !we_slot_available(st, i)) continue;
        if (i > 0u && st->geo.valid) {
            float plat = 0.0f, plon = 0.0f;
            we_slot_coords(st, i, &plat, &plon, NULL, NULL);
            if (fabsf(plat - st->geo.lat) < 0.25f && fabsf(plon - st->geo.lon) < 0.25f) continue;
        }
        float vx, vy, vz;
        we_project_city(st, i, &vx, &vy, &vz);
        if (vz <= 0.10f) continue;
        float sx = gcx + vx * R;
        float sy = gcy - vy * R;
        if (sy < (float)(WE_VIEW_Y0 + 6) || sy > (float)(WE_VIEW_Y1 - 6)) continue;
        uint8_t a = (uint8_t)mp_clampi((int)(vz * 235.0f), 70, 225);
        mp_gfx_stroke_circle(fb, sx, sy, 4.4f, 1.1f, (i == MP_WX_SLOT_LOCAL) ? WE_C_SKY : WE_C_AMBER, (uint8_t)(a >> 1));
        mp_gfx_fill_circle(fb, sx, sy, 2.1f, WE_C_INK, a);
    }

    mp_canvas_reset_clip(fb);
}

/* ── Active City Orange Beacon OR Pick Cyan Crosshair + Auto-Flipping Label ─ */
static void we_render_beacon_active(const weather_state_t *st, mp_canvas_t *fb, bool en)
{
    const float R = st->cur_radius;
    const float gcx = WE_GLOBE_CX;
    const float gcy = st->cur_cy;
    const bool is_pick = (st->city_idx == MP_WX_SLOT_PICK && st->pick_active);
    const uint16_t bcol = is_pick ? WE_C_SKY : MP_C_ORANGE;

    mp_canvas_set_clip(fb, 0, WE_VIEW_Y0, fb->width, WE_VIEW_Y1 - WE_VIEW_Y0);

    float avx, avy, avz;
    we_project_city(st, st->city_idx, &avx, &avy, &avz);
    if (avz > 0.02f) {
        float sx = gcx + avx * R;
        float sy = gcy - avy * R;
        if (sy >= (float)(WE_VIEW_Y0 - 4) && sy <= (float)(WE_VIEW_Y1 + 4) &&
            sx >= -12.0f && sx <= 492.0f) {
            /* Dual staggered concentric radar pulse rings */
            for (int ring = 0; ring < 2; ++ring) {
                float p = st->pulse_phase + (ring == 1 ? 0.5f : 0.0f);
                if (p >= 1.0f) p -= 1.0f;
                float pr = (is_pick ? 7.0f : 5.5f) + p * 19.5f;
                float fade = (1.0f - p);
                uint8_t pa = (uint8_t)(fade * fade * 225.0f * mp_clampf(avz * 2.2f, 0.25f, 1.0f));
                if (pa > 6u) {
                    mp_gfx_stroke_circle(fb, sx, sy, pr, 1.5f, bcol, pa);
                }
            }

            if (is_pick) {
                /* Cyan #42C4FF target ring + precision crosshair reticle */
                mp_gfx_stroke_circle(fb, sx, sy, 8.5f, 1.5f, WE_C_SKY, 240u);
                mp_gfx_line(fb, sx - 13.0f, sy, sx - 5.5f, sy, 1.5f, WE_C_SKY, 240u);
                mp_gfx_line(fb, sx + 5.5f, sy, sx + 13.0f, sy, 1.5f, WE_C_SKY, 240u);
                mp_gfx_line(fb, sx, sy - 13.0f, sx, sy - 5.5f, 1.5f, WE_C_SKY, 240u);
                mp_gfx_line(fb, sx, sy + 5.5f, sx, sy + 13.0f, 1.5f, WE_C_SKY, 240u);
                mp_gfx_fill_circle(fb, sx, sy, 2.6f, WE_C_SKY, 255u);
                mp_gfx_fill_circle(fb, sx, sy, 1.2f, MP_C_WHITE, 255u);
            } else {
                /* Soft orange beacon halo + crisp pinpoint center */
                mp_gfx_fill_circle(fb, sx, sy, 6.8f, MP_C_ORANGE, 75u);
                mp_gfx_fill_circle(fb, sx, sy, 4.0f, MP_C_ORANGE, 255u);
                mp_gfx_fill_circle(fb, sx, sy, 1.6f, MP_C_WHITE, 255u);
            }

            /* Auto-flipping leader label (flips left when sx > 270 to clear zoom rail) */
            if (avz > 0.20f && sx > 36.0f && sx < 418.0f &&
                sy > (float)(WE_VIEW_Y0 + 26) && sy < (float)(WE_VIEW_Y1 - 24)) {
                char tag[48];
                const char *cname = we_slot_name(st, st->city_idx, en);
                const mp_wx_sample_t *s = &st->wx.slots[st->city_idx % WE_CITY_COUNT];
                if (s->valid) {
                    snprintf(tag, sizeof(tag), "%.18s %d°", cname, (int)s->temp_c);
                } else {
                    snprintf(tag, sizeof(tag), "%.18s", cname);
                }
                int tag_w = mp_font_measure(MP_FONT_SM, tag);
                float ly = sy - 10.0f;
                int tx;
                if (sx > 270.0f) {
                    tx = (int)(sx - 12.0f) - tag_w;
                    if (tx < 12) tx = 12;
                    mp_gfx_line(fb, sx - 6.0f, sy - 3.0f, sx - 11.0f, ly + 2.0f, 1.2f, bcol, 225u);
                } else {
                    tx = (int)(sx + 12.0f);
                    if (tx + tag_w > WE_RAIL_X0 - 6) tx = WE_RAIL_X0 - 6 - tag_w;
                    mp_gfx_line(fb, sx + 6.0f, sy - 3.0f, (float)tx - 2.0f, ly + 2.0f, 1.2f, bcol, 225u);
                }
                mp_font_draw(fb, MP_FONT_SM, tx + 1, (int)ly - 8 + 1, tag, WE_C_BG, 215u);
                mp_font_draw(fb, MP_FONT_SM, tx, (int)ly - 8, tag, WE_C_INK, 250u);
            }
        }
    } else {
        /* Active target on far hemisphere -> directional rim marker */
        float plen = mp_sqrtf(avx * avx + avy * avy);
        if (plen > 0.01f) {
            float rx = gcx + (avx / plen) * (R + 6.0f);
            float ry = gcy - (avy / plen) * (R + 6.0f);
            if (rx >= 6.0f && rx <= 474.0f &&
                ry >= (float)(WE_VIEW_Y0 + 6) && ry <= (float)(WE_VIEW_Y1 - 6)) {
                mp_gfx_fill_circle(fb, rx, ry, 3.6f, bcol, 230u);
                mp_gfx_stroke_circle(fb, rx, ry, 6.2f, 1.2f, bcol, 120u);
            }
        }
    }

    mp_canvas_reset_clip(fb);
}

/* ── Right-Edge Floating Zoom Rail (x=428..474, y=148..268, R60 safe) ───── */
static void we_render_zoom_rail(const weather_state_t *st, mp_canvas_t *fb)
{
    if (st->card_expanded) return;

    const int rx = WE_RAIL_X0;
    const int ry = WE_RAIL_Y0;
    const int rw = WE_RAIL_W;
    const int rh = WE_RAIL_H;
    const int cx = rx + rw / 2;

    mp_gfx_fill_round_rect_a(fb, rx, ry, rw, rh, 14, WE_C_CARD_BG, 224u);
    mp_gfx_stroke_round_rect(fb, rx, ry, rw, rh, 14, 1, WE_C_RAIL_BORDER, 220u);

    if (st->rail_press == 1u) {
        mp_gfx_fill_round_rect(fb, rx + 2, ry + 2, rw - 4, 37, 11, WE_C_PRESS_BG);
    } else if (st->rail_press == 2u) {
        mp_gfx_fill_rect(fb, rx + 2, ry + 41, rw - 4, 38, WE_C_PRESS_BG);
    } else if (st->rail_press == 3u) {
        mp_gfx_fill_round_rect(fb, rx + 2, ry + 81, rw - 4, 37, 11, WE_C_PRESS_BG);
    }

    mp_gfx_hline(fb, rx + 8, ry + 40, rw - 16, WE_C_HAIRLINE, 220u);
    mp_gfx_hline(fb, rx + 8, ry + 80, rw - 16, WE_C_HAIRLINE, 220u);

    /* Top cell: crisp vector '+' */
    bool at_max = (st->zoom >= WE_ZOOM_MAX - 0.02f);
    uint16_t plus_col = at_max ? WE_C_DIM : ((st->rail_press == 1u) ? MP_C_ORANGE : WE_C_INK);
    mp_gfx_line(fb, (float)(cx - 6), (float)(ry + 20), (float)(cx + 6), (float)(ry + 20), 2.0f, plus_col, 255u);
    mp_gfx_line(fb, (float)cx, (float)(ry + 14), (float)cx, (float)(ry + 26), 2.0f, plus_col, 255u);

    /* Middle cell: current zoom readout (tap resets to 1.0x) */
    char zbuf[16];
    int z10 = mp_clampi((int)(st->zoom * 10.0f + 0.5f), 10, 99);
    snprintf(zbuf, sizeof(zbuf), "%d.%d×", z10 / 10, z10 % 10);
    uint16_t zcol = (st->zoom > 1.05f) ? MP_C_ORANGE : WE_C_SEC;
    mp_font_draw_aligned(fb, MP_FONT_SM, rx + 1, ry + 51, rw - 2, MP_ALIGN_CENTER, zbuf, zcol, 255u);

    /* Bottom cell: crisp vector '-' */
    bool at_min = (st->zoom <= WE_ZOOM_MIN + 0.02f);
    uint16_t minus_col = at_min ? WE_C_DIM : ((st->rail_press == 3u) ? MP_C_ORANGE : WE_C_INK);
    mp_gfx_line(fb, (float)(cx - 6), (float)(ry + 100), (float)(cx + 6), (float)(ry + 100), 2.0f, minus_col, 255u);
}

/* ── Lower Telemetry Strip: Live Readout vs 5-Step Temperature Curve ────── */
static void we_render_telemetry_live(const weather_state_t *st, mp_canvas_t *fb, bool en)
{
    uint8_t slot = st->city_idx % WE_CITY_COUNT;
    const mp_wx_sample_t *s = &st->wx.slots[slot];
    mp_wx_net_state_t ns = st->wx.state[slot];
    char buf[48];

    /* Left Hero Block: Giant MP_FONT_DISP_48 temperature + side Feels + condition */
    if (s->valid) {
        snprintf(buf, sizeof(buf), "%d°", (int)s->temp_c);
    } else {
        snprintf(buf, sizeof(buf), "--°");
    }
    mp_font_draw(fb, MP_FONT_DISP_48, 24, 363, buf, s->valid ? WE_C_INK : WE_C_DIM, 255u);
    int temp_w = mp_font_measure(MP_FONT_DISP_48, buf);
    int fx = 24 + temp_w + 8;
    if (fx + 44 <= 218) {
        if (s->valid) {
            snprintf(buf, sizeof(buf), en ? "Feels %d°" : "体感 %d°", (int)s->feels_c);
        } else {
            snprintf(buf, sizeof(buf), "%s", en ? "Feels --" : "体感 --");
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, fx, 389, 218 - fx, MP_ALIGN_LEFT,
                             buf, s->valid ? WE_C_SEC : WE_C_DIM, 255u);
    }

    const char *cond;
    uint16_t cond_col = WE_C_SEC;
    if (s->valid) {
        cond = mp_wx_cond_text(s->wmo_code, s->is_day, en);
    } else if (ns == MP_WX_NET_OFFLINE) {
        cond = en ? "Offline" : "未联网";
        cond_col = WE_C_DIM;
    } else if (ns == MP_WX_NET_ERROR) {
        cond = en ? "Fetch failed · tap" : "获取失败 · 点重试";
        cond_col = MP_C_ERR;
    } else {
        cond = en ? "Syncing..." : "同步中...";
        cond_col = WE_C_SKY;
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 410, 194, MP_ALIGN_LEFT, cond, cond_col, 255u);

    /* Subtle hairline divider between hero temp and 2x2 tabular telemetry */
    mp_gfx_vline(fb, 224, 375, 50, WE_C_HAIRLINE_SUB, 240u);

    /* Right 2x2 Tabular Readout (x=236..456) */
    const char *uv_zh[4] = {"低", "弱", "中", "强"};
    const char *uv_en[4] = {"Low", "Low", "Mod", "High"};
    const uint16_t uv_col[4] = {MP_C_OK, MP_C_OK, MP_C_WARN, MP_C_ORANGE};

    /* Row 1: 湿度 | 风力 */
    mp_font_draw(fb, MP_FONT_SM, 238, 375, en ? "HUM" : "湿度", WE_C_DIM, 255u);
    if (s->valid) snprintf(buf, sizeof(buf), "%u%%", (unsigned)s->humidity);
    else snprintf(buf, sizeof(buf), "--");
    mp_font_draw_aligned(fb, MP_FONT_SM, 276, 375, 64, MP_ALIGN_RIGHT,
                         buf, s->valid ? WE_C_INK : WE_C_DIM, 255u);

    mp_font_draw(fb, MP_FONT_SM, 354, 375, en ? "WIND" : "风力", WE_C_DIM, 255u);
    if (s->valid) snprintf(buf, sizeof(buf), en ? "L%u" : "%u级", (unsigned)s->wind_lvl);
    else snprintf(buf, sizeof(buf), "--");
    mp_font_draw_aligned(fb, MP_FONT_SM, 396, 375, 58, MP_ALIGN_RIGHT,
                         buf, s->valid ? WE_C_INK : WE_C_DIM, 255u);

    /* Row 2: AQI | 紫外 */
    mp_font_draw(fb, MP_FONT_SM, 238, 405, "AQI", WE_C_DIM, 255u);
    uint16_t aqi_col = WE_C_DIM;
    if (s->valid && s->has_aqi) {
        const char *albl;
        if (s->aqi <= 50u)       { albl = en ? "OK" : "优";   aqi_col = MP_C_OK; }
        else if (s->aqi <= 100u) { albl = en ? "Mod" : "良";  aqi_col = MP_C_WARN; }
        else if (s->aqi <= 150u) { albl = en ? "USG" : "轻";  aqi_col = MP_C_ORANGE; }
        else                     { albl = en ? "Poor" : "差"; aqi_col = MP_C_ERR; }
        snprintf(buf, sizeof(buf), "%u %s", (unsigned)s->aqi, albl);
    } else {
        snprintf(buf, sizeof(buf), "--");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 272, 405, 68, MP_ALIGN_RIGHT, buf, aqi_col, 255u);

    mp_font_draw(fb, MP_FONT_SM, 354, 405, en ? "UV" : "紫外", WE_C_DIM, 255u);
    if (s->valid && s->has_uv) {
        uint8_t uvi = (s->uv_lvl < 4u) ? s->uv_lvl : 3u;
        mp_font_draw_aligned(fb, MP_FONT_SM, 396, 405, 58, MP_ALIGN_RIGHT,
                             en ? uv_en[uvi] : uv_zh[uvi], uv_col[uvi], 255u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 396, 405, 58, MP_ALIGN_RIGHT, "--", WE_C_DIM, 255u);
    }
}

static void we_render_telemetry_forecast(const weather_state_t *st, mp_canvas_t *fb, bool en)
{
    uint8_t slot = st->city_idx % WE_CITY_COUNT;
    const mp_wx_sample_t *s = &st->wx.slots[slot];
    mp_wx_net_state_t ns = st->wx.state[slot];
    if (!s->valid || !s->has_forecast) {
        const char *msg;
        uint16_t col = WE_C_SEC;
        if (ns == MP_WX_NET_OFFLINE) {
            msg = en ? "Offline · no forecast" : "未联网 · 暂无预报";
            col = WE_C_DIM;
        } else if (ns == MP_WX_NET_ERROR) {
            msg = en ? "Fetch failed · tap retry" : "获取失败 · 点重试";
            col = MP_C_ERR;
        } else {
            msg = en ? "Awaiting live forecast" : "等待实时预报";
            col = WE_C_SKY;
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 390, 432, MP_ALIGN_CENTER, msg, col, 255u);
        return;
    }

    const char *lbl_zh[5] = {"现在", "+3h", "+6h", "+9h", "+12h"};
    const char *lbl_en[5] = {"Now", "+3h", "+6h", "+9h", "+12h"};

    int t_min = s->fc_temp[0], t_max = s->fc_temp[0];
    for (int i = 1; i < 5; ++i) {
        if (s->fc_temp[i] < t_min) t_min = s->fc_temp[i];
        if (s->fc_temp[i] > t_max) t_max = s->fc_temp[i];
    }
    int span = t_max - t_min;
    if (span < 3) span = 3;

    float xs[5];
    float ys[5];
    for (int i = 0; i < 5; ++i) {
        xs[i] = 56.0f + (float)i * 92.0f;
        float norm = (float)(s->fc_temp[i] - t_min) / (float)span;
        ys[i] = 407.0f - norm * 16.0f;
    }

    for (int i = 0; i < 4; ++i) {
        mp_gfx_line(fb, xs[i], ys[i], xs[i + 1], ys[i + 1], 2.0f, MP_C_ORANGE, 230u);
    }

    char buf[48];
    for (int i = 0; i < 5; ++i) {
        int cx = (int)xs[i];
        we_draw_wx_icon(fb, xs[i] - 18.0f, 377.0f, 0.56f, (we_wx_kind_t)s->fc_wx[i]);
        snprintf(buf, sizeof(buf), "%d°", (int)s->fc_temp[i]);
        mp_font_draw(fb, MP_FONT_SM, cx - 4, 368, buf, (i == 0) ? WE_C_INK : WE_C_SEC, 255u);

        if (i == 0) {
            mp_gfx_fill_circle(fb, xs[i], ys[i], 4.2f, MP_C_ORANGE, 255u);
            mp_gfx_fill_circle(fb, xs[i], ys[i], 1.8f, MP_C_WHITE, 255u);
        } else {
            mp_gfx_fill_circle(fb, xs[i], ys[i], 3.0f, WE_C_BG, 255u);
            mp_gfx_stroke_circle(fb, xs[i], ys[i], 3.0f, 1.5f, MP_C_ORANGE, 235u);
        }

        mp_font_draw_aligned(fb, MP_FONT_SM, cx - 36, 412, 72, MP_ALIGN_CENTER,
                             en ? lbl_en[i] : lbl_zh[i],
                             (i == 0) ? MP_C_ORANGE : WE_C_DIM, 255u);
    }
}

/* ── Expandable 12h Rich Forecast Card HUD (y=148..433) ─────────────────── */
static void we_render_expanded_card(const weather_state_t *st, mp_canvas_t *fb, bool en)
{
    uint8_t slot = st->city_idx % WE_CITY_COUNT;
    const mp_wx_sample_t *s = &st->wx.slots[slot];
    mp_wx_net_state_t ns = st->wx.state[slot];
    const bool is_pick = (slot == MP_WX_SLOT_PICK && st->pick_active);

    /* Subtle dim across globe viewport so card & rounded corners sit seamlessly */
    mp_gfx_dim_rect(fb, 0, WE_VIEW_Y0, fb->width, WE_VIEW_Y1 - WE_VIEW_Y0, 104u);

    /* Elevated OLED dark card shell */
    mp_gfx_fill_round_rect(fb, WE_CARD_X0, WE_CARD_Y0, WE_CARD_W, WE_CARD_H, 16, WE_C_CARD_BG);
    mp_gfx_stroke_round_rect(fb, WE_CARD_X0, WE_CARD_Y0, WE_CARD_W, WE_CARD_H, 16, 1,
                             is_pick ? WE_C_SKY : WE_C_RAIL_BORDER, is_pick ? 140u : 220u);

    /* Top grab pill */
    mp_gfx_fill_round_rect(fb, 220, WE_CARD_Y0 + 6, 40, 3, 1, WE_C_RAIL_BORDER);

    /* Row 1: Place name + collapse chevron + coords / elevation / UTC offset */
    const char *cname = we_slot_name(st, slot, en);
    mp_font_draw_ellipsized(fb, MP_FONT_BODY, 28, WE_CARD_Y0 + 13, 368, MP_ALIGN_LEFT,
                            cname, WE_C_INK);

    /* Crisp vector downward chevron collapse affordance (x=442, y=174) */
    mp_gfx_line(fb, 434.0f, (float)(WE_CARD_Y0 + 23), 442.0f, (float)(WE_CARD_Y0 + 30), 2.0f, WE_C_SEC, 235u);
    mp_gfx_line(fb, 442.0f, (float)(WE_CARD_Y0 + 30), 450.0f, (float)(WE_CARD_Y0 + 23), 2.0f, WE_C_SEC, 235u);

    float lat = 0.0f, lon = 0.0f;
    we_slot_coords(st, slot, &lat, &lon, NULL, NULL);
    char coord_str[32];
    mp_we_format_coords(lat, lon, coord_str, sizeof(coord_str));

    char elev_str[24] = "";
    if (s->valid && s->has_elevation) {
        snprintf(elev_str, sizeof(elev_str), en ? " · %dm" : " · 海拔%dm", (int)s->elevation_m);
    }
    char utc_str[24] = "";
    if (s->valid && s->has_utc_offset) {
        int32_t off = s->utc_offset_s;
        char sign = (off >= 0) ? '+' : '-';
        int32_t aoff = (off >= 0) ? off : -off;
        int hrs = (int)(aoff / 3600);
        int mins = (int)((aoff % 3600) / 60);
        if (mins > 0) snprintf(utc_str, sizeof(utc_str), " · UTC%c%d:%02d", sign, hrs, mins);
        else          snprintf(utc_str, sizeof(utc_str), " · UTC%c%d", sign, hrs);
    }
    char meta[88];
    snprintf(meta, sizeof(meta), "%s%s%s", coord_str, elev_str, utc_str);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 28, WE_CARD_Y0 + 42, 424, MP_ALIGN_LEFT,
                            meta, WE_C_SEC);

    mp_gfx_hline(fb, 24, WE_CARD_Y0 + 66, 432, WE_C_HAIRLINE_SUB, 240u);

    /* Row 2: Hero MP_FONT_DISP_48 temp + weather icon + condition/feels/cloud% */
    char tbuf[24];
    if (s->valid) snprintf(tbuf, sizeof(tbuf), "%d°", (int)s->temp_c);
    else snprintf(tbuf, sizeof(tbuf), "--°");
    mp_font_draw(fb, MP_FONT_DISP_48, 28, WE_CARD_Y0 + 69, tbuf,
                 s->valid ? WE_C_INK : WE_C_DIM, 255u);
    int tw = mp_font_measure(MP_FONT_DISP_48, tbuf);
    int ix = 28 + tw + 24;
    if (ix < 130) ix = 130;
    if (ix > 176) ix = 176;
    if (s->valid) {
        we_draw_wx_icon(fb, (float)ix, (float)(WE_CARD_Y0 + 96), 1.15f, s->kind);
    }

    int rx = ix + 24;
    int rw = 454 - rx;
    char l1[56], l2[56];
    uint16_t l1_col = WE_C_INK;
    if (s->valid) {
        const char *cond = mp_wx_cond_text(s->wmo_code, s->is_day, en);
        snprintf(l1, sizeof(l1), en ? "%s · Feels %d°" : "%s · 体感 %d°",
                 cond, (int)s->feels_c);
    } else if (ns == MP_WX_NET_OFFLINE) {
        snprintf(l1, sizeof(l1), "%s", en ? "Offline" : "未联网");
        l1_col = WE_C_DIM;
    } else if (ns == MP_WX_NET_ERROR) {
        snprintf(l1, sizeof(l1), "%s", en ? "Fetch failed · tap retry" : "获取失败 · 点重试");
        l1_col = MP_C_ERR;
    } else {
        snprintf(l1, sizeof(l1), "%s", en ? "Syncing live weather..." : "正在获取实时天气...");
        l1_col = WE_C_SKY;
    }
    mp_font_draw_ellipsized(fb, MP_FONT_SM, rx, WE_CARD_Y0 + 75, rw, MP_ALIGN_RIGHT, l1, l1_col);

    if (s->valid && s->has_cloud) {
        snprintf(l2, sizeof(l2), en ? "Cloud %u%%" : "云量 %u%%", (unsigned)s->cloud_pct);
    } else {
        snprintf(l2, sizeof(l2), "%s", en ? "Cloud --" : "云量 --");
    }
    mp_font_draw_ellipsized(fb, MP_FONT_SM, rx, WE_CARD_Y0 + 99, rw, MP_ALIGN_RIGHT, l2, WE_C_SEC);

    mp_gfx_hline(fb, 24, WE_CARD_Y0 + 127, 432, WE_C_HAIRLINE_SUB, 240u);

    /* Row 3: 4-column metrics (Humidity | Wind km/h | AQI | UV) */
    const int my_lbl = WE_CARD_Y0 + 133;
    const int my_val = WE_CARD_Y0 + 153;
    mp_gfx_vline(fb, 132, my_lbl + 2, 36, WE_C_HAIRLINE_SUB, 220u);
    mp_gfx_vline(fb, 240, my_lbl + 2, 36, WE_C_HAIRLINE_SUB, 220u);
    mp_gfx_vline(fb, 348, my_lbl + 2, 36, WE_C_HAIRLINE_SUB, 220u);

    char vbuf[24];
    /* Col 0: Humidity */
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, my_lbl, 104, MP_ALIGN_CENTER,
                         en ? "HUMID" : "湿度", WE_C_DIM, 255u);
    if (s->valid) snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)s->humidity);
    else snprintf(vbuf, sizeof(vbuf), "--");
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, my_val, 104, MP_ALIGN_CENTER,
                         vbuf, s->valid ? WE_C_INK : WE_C_DIM, 255u);

    /* Col 1: Wind km/h */
    mp_font_draw_aligned(fb, MP_FONT_SM, 134, my_lbl, 104, MP_ALIGN_CENTER,
                         en ? "WIND" : "风速", WE_C_DIM, 255u);
    if (s->valid) snprintf(vbuf, sizeof(vbuf), "%u km/h", (unsigned)s->wind_kmh);
    else snprintf(vbuf, sizeof(vbuf), "--");
    mp_font_draw_aligned(fb, MP_FONT_SM, 134, my_val, 104, MP_ALIGN_CENTER,
                         vbuf, s->valid ? WE_C_INK : WE_C_DIM, 255u);

    /* Col 2: AQI */
    mp_font_draw_aligned(fb, MP_FONT_SM, 242, my_lbl, 104, MP_ALIGN_CENTER,
                         "AQI", WE_C_DIM, 255u);
    uint16_t aqi_col = WE_C_DIM;
    if (s->valid && s->has_aqi) {
        const char *albl;
        if (s->aqi <= 50u)       { albl = en ? "OK" : "优";   aqi_col = MP_C_OK; }
        else if (s->aqi <= 100u) { albl = en ? "Mod" : "良";  aqi_col = MP_C_WARN; }
        else if (s->aqi <= 150u) { albl = en ? "USG" : "轻";  aqi_col = MP_C_ORANGE; }
        else                     { albl = en ? "Poor" : "差"; aqi_col = MP_C_ERR; }
        snprintf(vbuf, sizeof(vbuf), "%u %s", (unsigned)s->aqi, albl);
    } else {
        snprintf(vbuf, sizeof(vbuf), "--");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 242, my_val, 104, MP_ALIGN_CENTER, vbuf, aqi_col, 255u);

    /* Col 3: UV */
    const char *uv_zh[4] = {"低", "弱", "中", "强"};
    const char *uv_en[4] = {"Low", "Low", "Mod", "High"};
    const uint16_t uv_col[4] = {MP_C_OK, MP_C_OK, MP_C_WARN, MP_C_ORANGE};
    mp_font_draw_aligned(fb, MP_FONT_SM, 350, my_lbl, 104, MP_ALIGN_CENTER,
                         en ? "UV" : "紫外", WE_C_DIM, 255u);
    if (s->valid && s->has_uv) {
        uint8_t uvi = (s->uv_lvl < 4u) ? s->uv_lvl : 3u;
        mp_font_draw_aligned(fb, MP_FONT_SM, 350, my_val, 104, MP_ALIGN_CENTER,
                             en ? uv_en[uvi] : uv_zh[uvi], uv_col[uvi], 255u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 350, my_val, 104, MP_ALIGN_CENTER,
                             "--", WE_C_DIM, 255u);
    }

    mp_gfx_hline(fb, 24, WE_CARD_Y0 + 180, 432, WE_C_HAIRLINE_SUB, 240u);

    /* Row 4: Taller 12h Forecast Chart (y = 334..428) */
    if (!s->valid || !s->has_forecast) {
        const char *msg;
        uint16_t col = WE_C_SEC;
        if (ns == MP_WX_NET_OFFLINE) {
            msg = en ? "Offline · no 12h forecast" : "未联网 · 暂无 12 小时预报";
            col = WE_C_DIM;
        } else if (ns == MP_WX_NET_ERROR) {
            msg = en ? "Forecast unavailable · tap retry" : "预报获取失败 · 点重试";
            col = MP_C_ERR;
        } else {
            msg = en ? "Loading 12h forecast..." : "正在加载 12 小时预报...";
            col = WE_C_SKY;
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, WE_CARD_Y0 + 224, 432, MP_ALIGN_CENTER,
                             msg, col, 255u);
        return;
    }

    const char *lbl_zh[5] = {"现在", "+3h", "+6h", "+9h", "+12h"};
    const char *lbl_en[5] = {"Now", "+3h", "+6h", "+9h", "+12h"};
    int t_min = s->fc_temp[0], t_max = s->fc_temp[0];
    for (int i = 1; i < 5; ++i) {
        if (s->fc_temp[i] < t_min) t_min = s->fc_temp[i];
        if (s->fc_temp[i] > t_max) t_max = s->fc_temp[i];
    }
    int span = t_max - t_min;
    if (span < 3) span = 3;

    const float base_y = (float)(WE_CARD_Y0 + 250); /* y=398 */
    mp_gfx_hline(fb, 36, (int)base_y, 408, WE_C_HAIRLINE_SUB, 200u);

    float xs[5], ys[5];
    for (int i = 0; i < 5; ++i) {
        xs[i] = 60.0f + (float)i * 90.0f;
        float norm = (float)(s->fc_temp[i] - t_min) / (float)span;
        ys[i] = base_y - 4.0f - norm * 30.0f; /* 30px vertical curve amplitude */
    }

    const uint16_t line_col = is_pick ? WE_C_SKY : MP_C_ORANGE;
    for (int i = 0; i < 4; ++i) {
        mp_gfx_line(fb, xs[i], ys[i], xs[i + 1], ys[i + 1], 2.2f, line_col, 235u);
    }

    for (int i = 0; i < 5; ++i) {
        int cx = (int)xs[i];
        /* Vertical tick to baseline */
        mp_gfx_vline(fb, cx, (int)ys[i] + 4, (int)(base_y - ys[i]) - 4, WE_C_HAIRLINE, 160u);
        /* Mini icon + temperature */
        we_draw_wx_icon(fb, xs[i] - 18.0f, (float)(WE_CARD_Y0 + 198), 0.60f, (we_wx_kind_t)s->fc_wx[i]);
        snprintf(vbuf, sizeof(vbuf), "%d°", (int)s->fc_temp[i]);
        mp_font_draw(fb, MP_FONT_SM, cx - 3, WE_CARD_Y0 + 189, vbuf,
                     (i == 0) ? WE_C_INK : WE_C_SEC, 255u);
        /* Curve node */
        if (i == 0) {
            mp_gfx_fill_circle(fb, xs[i], ys[i], 4.5f, line_col, 255u);
            mp_gfx_fill_circle(fb, xs[i], ys[i], 1.8f, MP_C_WHITE, 255u);
        } else {
            mp_gfx_fill_circle(fb, xs[i], ys[i], 3.2f, WE_C_CARD_BG, 255u);
            mp_gfx_stroke_circle(fb, xs[i], ys[i], 3.2f, 1.5f, line_col, 235u);
        }
        /* Time label */
        mp_font_draw_aligned(fb, MP_FONT_SM, cx - 36, WE_CARD_Y0 + 258, 72, MP_ALIGN_CENTER,
                             en ? lbl_en[i] : lbl_zh[i],
                             (i == 0) ? line_col : WE_C_DIM, 255u);
    }
}

/* ── Main App Render ────────────────────────────────────────────────────── */
static void we_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    weather_state_t *st = (weather_state_t *)state;
    if (!ctx || !st || !fb || !fb->pixels) return;
    if (!we_slot_available(st, st->city_idx)) st->city_idx = 1u;
    const bool en = ctx->lang_en;
    const uint32_t raw_c1 = ((uint32_t)(st->cloud_phase * 256.0f)) & 0x3FFFu;
    const uint32_t raw_c2 = ((uint32_t)(st->cloud_phase * 172.0f)) & 0x3FFFu;

#ifdef MP_UI_INSPECT
    mp_canvas_clear(fb, WE_C_BG);
    we_render_stars(st, fb, ctx->now_ms);
    we_render_globe_sphere(st, fb, raw_c1, raw_c2);
    we_render_graticule(st, fb);
    we_render_beacons_static(st, fb);
    we_render_beacon_active(st, fb, en);
    we_render_zoom_rail(st, fb);
#else
    const int vw = fb->width;
    const int vh = WE_VIEW_Y1 - WE_VIEW_Y0;
    const int16_t zoom_q100 = (int16_t)(st->zoom * 100.0f + 0.5f);
    const bool chrome_same = fb->preserved && st->chrome_valid &&
        st->c_city == st->city_idx && st->c_fc == st->forecast_mode &&
        st->c_card == st->card_expanded && st->c_zoom_q100 == zoom_q100 &&
        st->c_light == st->light_mode && st->c_press == st->press_id &&
        st->c_rail == st->rail_press && st->c_en == en &&
        st->c_wx_seq == st->wx.seq && st->c_geo_seq == st->geo_seq &&
        st->c_pick_seq == st->pick_seq;
    const bool still = !st->dragging && !st->slewing && !st->pinching &&
                       st->vel_lon == 0.0f && st->vel_lat == 0.0f &&
                       fabsf(st->zoom - st->tgt_zoom) < 0.002f;
    /* 1/16 cloud texel (~0.55 px on screen, ~8.8 Hz) keeps drift sub-pixel smooth while caching. */
    const uint32_t cq = raw_c1 >> 4;
    const uint32_t c_off1 = still ? (cq << 4) : raw_c1;
    const uint32_t c_off2 = still ? (((uint32_t)((float)(cq << 4) * (172.0f / 256.0f))) & 0x3FFFu) : raw_c2;
    const uint32_t star_tick = ctx->now_ms >> 5;
    const bool globe_hit = still && st->globe_cache && st->globe_valid && vw == 480 &&
        st->g_lon == st->cam_lon && st->g_lat == st->cam_lat &&
        st->g_r == st->cur_radius && st->g_cy == st->cur_cy &&
        st->g_sx == st->sun_x && st->g_sy == st->sun_y && st->g_sz == st->sun_z &&
        st->g_cq == cq && st->g_light == st->light_mode &&
        st->g_city == st->city_idx && st->g_cloud_q8 == st->cloud_scale_q8 &&
        st->g_geo_seq == st->geo_seq && st->g_pick_seq == st->pick_seq;

    /* When expanded card is stationary and chrome is unchanged, skip globe redraw over card. */
    if (st->card_expanded && chrome_same && globe_hit) {
        return;
    }

    if (!chrome_same) {
        mp_canvas_clear(fb, WE_C_BG);
    }

    if (globe_hit) {
        if (chrome_same && !st->card_expanded && st->pbx0 < st->pbx1 && st->pby0 < st->pby1) {
            int rw = st->pbx1 - st->pbx0;
            for (int y = st->pby0; y < st->pby1; ++y) {
                memcpy(fb->pixels + y * vw + st->pbx0,
                       st->globe_cache + (y - WE_VIEW_Y0) * vw + st->pbx0,
                       (size_t)rw * sizeof(uint16_t));
            }
            mp_canvas_mark_dirty(fb, st->pbx0, st->pby0, rw, st->pby1 - st->pby0);
            we_render_stars(st, fb, ctx->now_ms);
            if (star_tick != st->g_star_tick) {
                st->g_star_tick = star_tick;
                mp_canvas_mark_dirty(fb, 0, WE_VIEW_Y0, vw, vh);
            }
        } else {
            memcpy(fb->pixels + WE_VIEW_Y0 * vw, st->globe_cache,
                   (size_t)vw * (size_t)vh * sizeof(uint16_t));
            we_render_stars(st, fb, ctx->now_ms);
            st->g_star_tick = star_tick;
            mp_canvas_mark_dirty(fb, 0, WE_VIEW_Y0, vw, vh);
        }
    } else {
        if (chrome_same) {
            mp_gfx_fill_rect(fb, 0, WE_VIEW_Y0, vw, vh, WE_C_BG);
        }
        we_render_globe_sphere(st, fb, c_off1, c_off2);
        we_render_graticule(st, fb);
        we_render_beacons_static(st, fb);
        if (still && vw == 480) {
            if (!st->globe_cache) {
                size_t bytes = (size_t)vw * (size_t)vh * sizeof(uint16_t);
#ifdef ESP_PLATFORM
                st->globe_cache = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
                st->globe_cache = (uint16_t *)malloc(bytes);
#endif
            }
            if (st->globe_cache) {
                memcpy(st->globe_cache, fb->pixels + WE_VIEW_Y0 * vw,
                       (size_t)vw * (size_t)vh * sizeof(uint16_t));
                st->globe_valid = true;
                st->g_lon = st->cam_lon; st->g_lat = st->cam_lat;
                st->g_r = st->cur_radius; st->g_cy = st->cur_cy;
                st->g_sx = st->sun_x; st->g_sy = st->sun_y; st->g_sz = st->sun_z;
                st->g_cq = cq; st->g_light = st->light_mode;
                st->g_city = st->city_idx; st->g_cloud_q8 = st->cloud_scale_q8;
                st->g_geo_seq = st->geo_seq; st->g_pick_seq = st->pick_seq;
            }
        } else {
            st->globe_valid = false;
        }
        we_render_stars(st, fb, ctx->now_ms);
        st->g_star_tick = star_tick;
    }

    /* Record active beacon bbox (pulsing rings + auto-flipped leader label). */
    {
        float avx, avy, avz;
        we_project_city(st, st->city_idx, &avx, &avy, &avz);
        if (avz > 0.02f) {
            int bsx = (int)(WE_GLOBE_CX + avx * st->cur_radius);
            int bsy = (int)(st->cur_cy - avy * st->cur_radius);
            st->pbx0 = (int16_t)mp_clampi(bsx - 216, 0, vw);
            st->pbx1 = (int16_t)mp_clampi(bsx + 216, 0, vw);
            st->pby0 = (int16_t)mp_clampi(bsy - 34, WE_VIEW_Y0, WE_VIEW_Y1);
            st->pby1 = (int16_t)mp_clampi(bsy + 34, WE_VIEW_Y0, WE_VIEW_Y1);
        } else {
            float plen = mp_sqrtf(avx * avx + avy * avy);
            if (plen > 0.01f) {
                int rx = (int)(WE_GLOBE_CX + (avx / plen) * (st->cur_radius + 6.0f));
                int ry = (int)(st->cur_cy - (avy / plen) * (st->cur_radius + 6.0f));
                st->pbx0 = (int16_t)mp_clampi(rx - 12, 0, vw);
                st->pbx1 = (int16_t)mp_clampi(rx + 12, 0, vw);
                st->pby0 = (int16_t)mp_clampi(ry - 12, WE_VIEW_Y0, WE_VIEW_Y1);
                st->pby1 = (int16_t)mp_clampi(ry + 12, WE_VIEW_Y0, WE_VIEW_Y1);
            } else {
                st->pbx0 = st->pbx1 = st->pby0 = st->pby1 = 0;
            }
        }
    }
    we_render_beacon_active(st, fb, en);
    we_render_zoom_rail(st, fb);

    if (chrome_same) {
        if (st->card_expanded) {
            we_render_expanded_card(st, fb, en);
        }
        return;
    }
    st->chrome_valid = true;
    st->c_city = st->city_idx;
    st->c_fc = st->forecast_mode;
    st->c_card = st->card_expanded;
    st->c_zoom_q100 = zoom_q100;
    st->c_light = st->light_mode;
    st->c_press = st->press_id;
    st->c_rail = st->rail_press;
    st->c_en = en;
    st->c_wx_seq = st->wx.seq;
    st->c_geo_seq = st->geo_seq;
    st->c_pick_seq = st->pick_seq;
#endif

    /* 2. Slim Flat Top Bar (y=12..44, hairline at y=48, R60 safe) */
    float lat_f = 0.0f, lon_f = 0.0f;
    we_slot_coords(st, st->city_idx, &lat_f, &lon_f, NULL, NULL);
    char coord_fmt[32];
    mp_we_format_coords(lat_f, lon_f, coord_fmt, sizeof(coord_fmt));
    char hdr_coord[48];
    snprintf(hdr_coord, sizeof(hdr_coord), "· %s", coord_fmt);
    const char *cname = we_slot_name(st, st->city_idx, en);

    /* Top-right status badge + crisp weather glyph + temperature */
    const mp_wx_sample_t *s = &st->wx.slots[st->city_idx];
    mp_wx_net_state_t st_net = st->wx.state[st->city_idx];
    char hdr_temp[32];
    if (s->valid) snprintf(hdr_temp, sizeof(hdr_temp), "%d°", (int)s->temp_c);
    else snprintf(hdr_temp, sizeof(hdr_temp), "--°");
    int tw = mp_font_measure(MP_TYPE_LABEL, hdr_temp);

    const char *tag_txt = "";
    uint16_t tag_col = WE_C_DIM;
    switch (st_net) {
    case MP_WX_NET_LIVE:    tag_txt = en ? "LIVE" : "实时";  tag_col = MP_C_OK; break;
    case MP_WX_NET_STALE:   tag_txt = en ? "CACHE" : "缓存"; tag_col = MP_C_WARN; break;
    case MP_WX_NET_OFFLINE: tag_txt = en ? "OFF" : "离线";   tag_col = WE_C_DIM; break;
    case MP_WX_NET_ERROR:   tag_txt = en ? "ERR" : "失败";   tag_col = MP_C_ERR; break;
    case MP_WX_NET_LOADING:
    default:                tag_txt = en ? "SYNC" : "同步";  tag_col = WE_C_SKY; break;
    }
    int icon_pad = s->valid ? 36 : 12;
    int tag_w = mp_font_measure(MP_FONT_SM, tag_txt);
    int tag_x = 448 - tw - icon_pad - tag_w;
    int details_x = mp_compact_header_left(fb, cname, tag_x - 6, WE_C_INK) + 8;
    if (details_x + mp_font_measure(MP_FONT_SM, hdr_coord) + 8 <= tag_x) {
        mp_font_draw(fb, MP_FONT_SM, details_x, 18, hdr_coord, WE_C_SEC, 255u);
    }
    mp_font_draw(fb, MP_FONT_SM, tag_x, 18, tag_txt, tag_col, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, 448 - tw, 14, hdr_temp, s->valid ? WE_C_INK : WE_C_DIM, 255u);
    if (s->valid) {
        we_draw_wx_icon(fb, (float)(448 - tw - 18), 27.0f, 0.92f, s->kind);
    }

    mp_gfx_hline(fb, 20, WE_HDR_LINE_Y, 440, WE_C_HAIRLINE, 255u);

    /* 3. Expanded 12h Forecast Card OR Compact Telemetry Strip (y=366..432) */
    if (st->card_expanded) {
        we_render_expanded_card(st, fb, en);
    } else {
        mp_gfx_hline(fb, 20, WE_STRIP_LINE_Y, 440, WE_C_HAIRLINE, 255u);
        if (st->forecast_mode) {
            we_render_telemetry_forecast(st, fb, en);
        } else {
            we_render_telemetry_live(st, fb, en);
        }
    }

    /* 4. Slim Flat Bottom Action Bar (y=434..470, 4 existing hitboxes preserved) */
    mp_gfx_hline(fb, 28, WE_BAR_LINE_Y, 424, WE_C_HAIRLINE, 255u);
    mp_gfx_vline(fb, 136, WE_BAR_LINE_Y + 10, 14, WE_C_HAIRLINE_SUB, 220u);
    mp_gfx_vline(fb, 240, WE_BAR_LINE_Y + 10, 14, WE_C_HAIRLINE_SUB, 220u);
    mp_gfx_vline(fb, 344, WE_BAR_LINE_Y + 10, 14, WE_C_HAIRLINE_SUB, 220u);

    char zoom_lbl[16];
    int bz10 = mp_clampi((int)(st->zoom * 10.0f + 0.5f), 10, 99);
    snprintf(zoom_lbl, sizeof(zoom_lbl), "%d.%d×", bz10 / 10, bz10 % 10);
    const char *btn_lbl[4] = {
        en ? "City" : "切换城市",
        st->forecast_mode ? (en ? "Live" : "实况") : (en ? "Forecast" : "预报"),
        zoom_lbl,
        en ? "Day/Night" : "昼夜切换",
    };
    const bool btn_active[4] = {
        false,
        st->forecast_mode,
        st->zoom > 1.05f,
        st->light_mode != 0u,
    };

    for (int i = 0; i < 4; ++i) {
        int bx = 32 + i * 104;
        if (st->press_id == (uint8_t)(i + 1)) {
            mp_gfx_fill_rect(fb, bx + 4, WE_BAR_LINE_Y + 2, 96, 30, WE_C_PRESS_BG);
        }
        uint16_t col = btn_active[i] ? MP_C_ORANGE : WE_C_SEC;
        if (i == 0 && st->press_id == 1u) col = WE_C_INK;
        if (i == 3 && st->light_mode == 1u) col = WE_C_SKY;
        if (i == 3 && st->light_mode == 2u) col = WE_C_AMBER;
        mp_font_draw_aligned(fb, MP_FONT_SM, bx, WE_BAR_LINE_Y + 7, 104,
                             MP_ALIGN_CENTER, btn_lbl[i], col, 255u);
        if (btn_active[i]) {
            mp_gfx_fill_rect(fb, bx + 38, WE_BAR_LINE_Y + 30, 28, 2, col);
        }
    }
}

const mp_app_desc_t mp_app_wellness = {
    .id = MP_APP_WELLNESS,
    .slug = "weather",
    .name_zh = "天气地球",
    .name_en = "Weather",
    .icon = MP_ICO_WELLNESS,
    .page = 1,
    .slot = 1,
    .flags = MP_APP_FLAG_PINCH,
    .state_size = sizeof(weather_state_t),
    .session_tab = we_session_tab,
    .on_enter = we_enter,
    .on_exit = we_exit,
    .on_input = we_input,
    .on_tick = we_tick,
    .on_render = we_render,
    .on_back = we_on_back,
};
