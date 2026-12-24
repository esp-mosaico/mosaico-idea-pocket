// SPDX-License-Identifier: Apache-2.0
/**
 * Page 5 Slot 2: ADS-B Aviation Plane Radar (航班雷达)
 * 1:1 Military ATC OLED restoration from native ESP-GSP plane-radar (480x480 RGB565).
 *  - Tab 0 (RADAR):  Pure #000000 OLED black military ATC scope (cx=240, cy=214, r=146),
 *                    strict non-overlapping header (y=12..46), smooth 38-deg phosphor
 *                    sweep wedge (#00E676), clean white swept-wing aircraft silhouettes
 *                    with subtle 1-dot heading tick, single crisp red/orange selection
 *                    ring on locked contact, hairline-separated bottom telemetry strip
 *                    (y=380..433), and flat text bottom nav (y=434..470).
 *  - Tab 1 (NEARBY): Pure #000000 flat hairline-separated ATC flight table with plain-text
 *                    Distance/Altitude sort toggle and locked left crimson bar.
 *  - Tab 2 (DETAIL): Pure #000000 hairline-grid aviation telemetry view with hero callsign,
 *                    heading compass badge, route progress track, 2x2 hairline metric grid,
 *                    and flat #FF4C01 Track CTA dock.
 */
#include "../tools/mp_flick.h"
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_radar_net.h"
#include "mp_theme.h"
#include "mp_tz_net.h"
#include "mp_ui.h"

#include <math.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ── Geometry & radar constants (pure float, zero double) ─────────────────── */
#define RADAR_CX              240
#define RADAR_CY              214
#define RADAR_R               146
#define RADAR_R1              49
#define RADAR_R2              98
#define RADAR_R3              146
#define RADAR_MAX_FLIGHTS     MP_RADAR_MAX_FLIGHTS
#define RADAR_TRAIL_LEN       8u
#define RADAR_RANGE_MIN_NM    10.0f
#define RADAR_RANGE_MAX_NM    120.0f
#define RADAR_PAN_DEBOUNCE_MS 600u
#define RADAR_PRESET_COUNT    6u
#define RADAR_CENTER_COUNT    (1u + RADAR_PRESET_COUNT) /* 0 = IP geo, 1..6 = presets */
#define RADAR_SWEEP_PERIOD_MS 4200u
#define RADAR_LOCK_PULSE_MS   1400u

#define RADAR_PI_F            3.14159265f
#define RADAR_TWO_PI_F        6.28318531f
#define RADAR_DEG2RAD_F       (RADAR_PI_F / 180.0f)
#define RADAR_RAD2DEG_F       (180.0f / RADAR_PI_F)
#define RADAR_SWEEP_INIT_RAD  (42.0f * RADAR_DEG2RAD_F)
#define RADAR_SWEEP_TRAIL_RAD (38.0f * RADAR_DEG2RAD_F)
#define RADAR_DR_MAX_AGE_S    45.0f

/* Strict vertical bands (zero overlap across 480px height) */
#define R_HDR_LINE_Y          48
#define R_STRIP_LINE_Y        380
#define R_NAV_LINE_Y          MP_COMPACT_TAB_TOP

/* Nearby flat hairline table viewport (y = 50..433) */
#define R_NEARBY_Y0           50
#define R_NEARBY_ROW_H        68
#define R_NEARBY_VIEW_H       (R_NAV_LINE_Y - R_NEARBY_Y0)

/* ── Pure OLED Military ATC Palette ───────────────────────────────────────── */
#define COL_BG_BLACK          mp_rgb565(0x000000u)
#define COL_RING              mp_rgb565(0x14482Au)
#define COL_RING_OUTER        mp_rgb565(0x1D603Au)
#define COL_CROSSHAIR         mp_rgb565(0x0E321Du)
#define COL_RANGE_TEXT        mp_rgb565(0x2E744Bu)
#define COL_PHOSPHOR          mp_rgb565(0x00E676u)
#define COL_PHOSPHOR_SOFT     mp_rgb565(0x63C270u)
#define COL_LOCK_RED          mp_rgb565(0xE8362Du)
#define COL_ACCENT_ORANGE     mp_rgb565(0xFF4C01u)
#define COL_DESC_AMBER        mp_rgb565(0xFDA711u)
#define COL_WHITE             mp_rgb565(0xFAFAFAu)
#define COL_TEXT_SEC          mp_rgb565(0x9A9EA4u)
#define COL_TEXT_DIM          mp_rgb565(0x686E75u)
#define COL_COMPASS           mp_rgb565(0x8C9490u)
#define COL_HAIRLINE          mp_rgb565(0x24282Cu)
#define COL_HAIRLINE_SUB      mp_rgb565(0x1B1E22u)
#define COL_ROW_SEL           mp_rgb565(0x101215u)
#define COL_ORANGE_INK_SUB    mp_rgb565(0x240A00u)

typedef enum {
    RADAR_TAB_SCOPE  = 0,
    RADAR_TAB_NEARBY = 1,
    RADAR_TAB_DETAIL = 2,
} radar_tab_t;

typedef struct {
    const char *name_zh;
    const char *name_en;
    float lat;
    float lon;
} radar_center_t;

static const radar_center_t k_centers[RADAR_PRESET_COUNT] = {
    {"上海", "Shanghai", 31.2304f,  121.4737f},
    {"北京", "Beijing",  39.9042f,  116.4074f},
    {"深圳", "Shenzhen", 22.5431f,  114.0579f},
    {"东京", "Tokyo",    35.6762f,  139.6503f},
    {"纽约", "New York", 40.7128f,  -74.0060f},
    {"伦敦", "London",   51.5074f,   -0.1278f},
};

static const uint16_t k_ranges_nm[4] = {15u, 30u, 60u, 120u};

typedef enum {
    RADAR_ALT_ALL    = 0, /* 全部 */
    RADAR_ALT_CRUISE = 1, /* 巡航 >= 20000ft */
    RADAR_ALT_LOW    = 2, /* 起降 <  20000ft */
} radar_alt_filter_t;

typedef struct {
    char id[12];
    float east_nm[RADAR_TRAIL_LEN];
    float north_nm[RADAR_TRAIL_LEN];
    uint8_t head;
    uint8_t count;
    uint32_t last_sample_ms;
} radar_trail_t;

typedef struct {
    float east_nm;
    float north_nm;
    float heading_deg;
    float speed_kt;
    float alt_ft;
    int32_t vrate_fpm;
} radar_flight_dyn_t;

typedef struct {
    uint8_t tab;           /* 0=RADAR, 1=NEARBY, 2=DETAIL */
    uint8_t range_idx;     /* 0=15NM, 1=30NM (default), 2=60NM, 3=120NM */
    uint8_t center_idx;    /* 0=IP-located, 1..6=preset cities */
    uint8_t alt_filter;    /* radar_alt_filter_t: 0=ALL, 1=巡航, 2=起降 */
    float range_nm;        /* smooth pinchable range 10..120 NM */
    bool pinching;
    float pinch_base_nm;
    int16_t last_zoom_detent;
    /* Free single-finger pan & 600ms debounced network fetch */
    bool panned;
    float pan_lat;
    float pan_lon;
    bool scope_dragging;
    bool scope_drag_moved;
    int16_t drag_sx, drag_sy;
    int16_t drag_lx, drag_ly;
    bool pan_fetch_pending;
    uint32_t pan_fetch_due_ms;
    bool sort_by_alt;      /* false=distance, true=altitude */
    bool has_selection;
    bool tracking;
    bool user_picked_center;
    bool prev_online;
    uint8_t selected_idx;  /* 0..snap.count-1 when has_selection */
    uint8_t tracked_idx;
    char selected_id[12];
    uint32_t elapsed_ms;
    uint32_t lock_pulse_start_ms;
    uint32_t snap_local_ms;
    uint32_t last_geo_req_ms;
    uint32_t last_req_ms;
    mp_flick_t flick;
    int16_t nearby_scroll;
    bool list_dragging;
    mp_geo_t geo;
    mp_radar_snapshot_t snap;
    radar_flight_dyn_t flights[RADAR_MAX_FLIGHTS];
    radar_trail_t trails[RADAR_MAX_FLIGHTS];
} radar_state_t;

_Static_assert(sizeof(radar_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "radar_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* ── Pure-float math & integer formatting helpers (zero double, zero libm) ── */
static inline float rf_min(float a, float b)
{
    return a < b ? a : b;
}

static float rf_norm_rad(float a)
{
    if (!(a >= -1e6f && a <= 1e6f)) return 0.0f;
    while (a < 0.0f) a += RADAR_TWO_PI_F;
    while (a >= RADAR_TWO_PI_F) a -= RADAR_TWO_PI_F;
    return a;
}

static float rf_norm_deg(float d)
{
    if (!(d >= -1e6f && d <= 1e6f)) return 0.0f;
    while (d < 0.0f) d += 360.0f;
    while (d >= 360.0f) d -= 360.0f;
    return d;
}

static float rf_smoothstep(float v)
{
    float t = mp_clampf(v, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float flight_dist_nm(const radar_flight_dyn_t *f)
{
    return mp_sqrtf(f->east_nm * f->east_nm + f->north_nm * f->north_nm);
}

static void fmt_tenths_u(char *buf, size_t cap, float v)
{
    if (v < 0.0f) v = 0.0f;
    int32_t t10 = (int32_t)(v * 10.0f + 0.5f);
    snprintf(buf, cap, "%ld.%ld", (long)(t10 / 10), (long)(t10 % 10));
}

static void fmt_int_comma(char *buf, size_t cap, int32_t v)
{
    bool neg = v < 0;
    uint32_t av = neg ? (uint32_t)(-v) : (uint32_t)v;
    if (av >= 1000u) {
        snprintf(buf, cap, "%s%lu,%03lu", neg ? "-" : "",
                 (unsigned long)(av / 1000u), (unsigned long)(av % 1000u));
    } else {
        snprintf(buf, cap, "%s%lu", neg ? "-" : "", (unsigned long)av);
    }
}

static const char *heading_cardinal(float deg)
{
    static const char *const k_dirs[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    int idx = (int)((rf_norm_deg(deg) + 22.5f) / 45.0f) & 7;
    return k_dirs[idx];
}

static void radar_haptic(mp_ctx_t *ctx, mp_haptic_t pat)
{
    if (ctx && ctx->haptic) ctx->haptic(ctx, pat);
}

/* ── Center resolution, live snapshot sync & sorting ──────────────────────── */
static bool radar_is_online(const mp_ctx_t *ctx)
{
    return (ctx && ctx->sensors) ? ctx->sensors->wifi_online : false;
}

static const char *flight_key(const mp_radar_flight_t *m)
{
    if (m->id[0] != '\0') return m->id;
    return m->callsign;
}

static const char *flight_label(const mp_radar_flight_t *m)
{
    if (m->callsign[0] != '\0') return m->callsign;
    if (m->id[0] != '\0') return m->id;
    return "--";
}

static void radar_record_selection(radar_state_t *st, uint8_t idx)
{
    if (idx < st->snap.count && idx < RADAR_MAX_FLIGHTS) {
        st->selected_idx = idx;
        st->tracked_idx = idx;
        st->has_selection = true;
        snprintf(st->selected_id, sizeof(st->selected_id), "%s",
                 flight_key(&st->snap.flights[idx]));
    } else {
        st->selected_idx = 0u;
        st->tracked_idx = 0u;
        st->has_selection = false;
        st->selected_id[0] = '\0';
    }
}

static bool radar_home_center_info(const radar_state_t *st, bool en,
                                   const char **out_name, float *out_lat, float *out_lon)
{
    if (st->center_idx == 0u) {
        if (st->geo.valid) {
            if (out_name) {
                *out_name = (st->geo.city[0] != '\0') ? st->geo.city : (en ? "Local" : "本地");
            }
            if (out_lat) *out_lat = st->geo.lat;
            if (out_lon) *out_lon = st->geo.lon;
            return true;
        }
        if (out_name) *out_name = en ? "Local" : "本地";
        return false;
    }
    uint8_t pi = (st->center_idx <= RADAR_PRESET_COUNT) ? (uint8_t)(st->center_idx - 1u) : 0u;
    if (out_name) *out_name = en ? k_centers[pi].name_en : k_centers[pi].name_zh;
    if (out_lat) *out_lat = k_centers[pi].lat;
    if (out_lon) *out_lon = k_centers[pi].lon;
    return true;
}

static bool radar_center_info(const radar_state_t *st, bool en,
                              const char **out_name, float *out_lat, float *out_lon)
{
    if (st->panned) {
        if (out_name) *out_name = en ? "Panned" : "漫游";
        if (out_lat) *out_lat = st->pan_lat;
        if (out_lon) *out_lon = st->pan_lon;
        return true;
    }
    return radar_home_center_info(st, en, out_name, out_lat, out_lon);
}

static float radar_active_range_nm(const radar_state_t *st)
{
    if (st->range_nm >= RADAR_RANGE_MIN_NM && st->range_nm <= RADAR_RANGE_MAX_NM) {
        return st->range_nm;
    }
    return (float)k_ranges_nm[st->range_idx % 4u];
}

static void radar_trail_push(radar_trail_t *tr, float east_nm, float north_nm, uint32_t now_ms)
{
    if (!tr) return;
    if (tr->count > 0u) {
        uint8_t last = (uint8_t)((tr->head + RADAR_TRAIL_LEN - 1u) % RADAR_TRAIL_LEN);
        float dx = east_nm - tr->east_nm[last];
        float dy = north_nm - tr->north_nm[last];
        if (dx * dx + dy * dy < 0.0025f) return;
    }
    tr->east_nm[tr->head] = east_nm;
    tr->north_nm[tr->head] = north_nm;
    tr->head = (uint8_t)((tr->head + 1u) % RADAR_TRAIL_LEN);
    if (tr->count < RADAR_TRAIL_LEN) tr->count++;
    tr->last_sample_ms = now_ms;
}

static void radar_sync_trails(radar_state_t *st)
{
    radar_trail_t next[RADAR_MAX_FLIGHTS];
    memset(next, 0, sizeof(next));
    uint8_t n = (st->snap.count <= RADAR_MAX_FLIGHTS) ? st->snap.count : (uint8_t)RADAR_MAX_FLIGHTS;
    for (uint8_t i = 0u; i < n; ++i) {
        const char *key = flight_key(&st->snap.flights[i]);
        for (uint8_t j = 0u; j < RADAR_MAX_FLIGHTS; ++j) {
            if (st->trails[j].id[0] != '\0' && strcmp(st->trails[j].id, key) == 0) {
                next[i] = st->trails[j];
                break;
            }
        }
        snprintf(next[i].id, sizeof(next[i].id), "%s", key);
        radar_trail_push(&next[i], st->flights[i].east_nm, st->flights[i].north_nm, st->elapsed_ms);
    }
    memcpy(st->trails, next, sizeof(st->trails));
}

static bool radar_alt_pass(const radar_state_t *st, const radar_flight_dyn_t *f)
{
    if (st->alt_filter == RADAR_ALT_CRUISE) return f->alt_ft >= 20000.0f;
    if (st->alt_filter == RADAR_ALT_LOW) return f->alt_ft < 20000.0f;
    return true;
}

static void radar_copy_base_dyn(radar_state_t *st)
{
    uint8_t n = (st->snap.count <= RADAR_MAX_FLIGHTS) ? st->snap.count : (uint8_t)RADAR_MAX_FLIGHTS;
    for (uint8_t i = 0u; i < n; ++i) {
        const mp_radar_flight_t *src = &st->snap.flights[i];
        radar_flight_dyn_t *dst = &st->flights[i];
        dst->east_nm = src->east_nm;
        dst->north_nm = src->north_nm;
        dst->heading_deg = src->heading_deg;
        dst->speed_kt = src->speed_kt;
        dst->alt_ft = (float)src->alt_ft;
        dst->vrate_fpm = src->vrate_fpm;
    }
}

static size_t visible_flights_sorted(const radar_state_t *st, uint8_t out[RADAR_MAX_FLIGHTS])
{
    uint8_t n = (st->snap.count <= RADAR_MAX_FLIGHTS) ? st->snap.count : (uint8_t)RADAR_MAX_FLIGHTS;
    float max_nm = radar_active_range_nm(st);
    size_t count = 0u;
    for (uint8_t i = 0u; i < n; ++i) {
        if (flight_dist_nm(&st->flights[i]) <= max_nm && radar_alt_pass(st, &st->flights[i])) {
            out[count++] = i;
        }
    }

    if (st->sort_by_alt) {
        for (size_t i = 1; i < count; ++i) {
            uint8_t chosen = out[i];
            size_t j = i;
            while (j > 0u && st->flights[out[j - 1u]].alt_ft < st->flights[chosen].alt_ft) {
                out[j] = out[j - 1u];
                --j;
            }
            out[j] = chosen;
        }
    } else {
        for (size_t i = 1; i < count; ++i) {
            uint8_t chosen = out[i];
            float cd = flight_dist_nm(&st->flights[chosen]);
            size_t j = i;
            while (j > 0u && flight_dist_nm(&st->flights[out[j - 1u]]) > cd) {
                out[j] = out[j - 1u];
                --j;
            }
            out[j] = chosen;
        }
    }
    return count;
}

static void ensure_selected_visible(radar_state_t *st)
{
    uint8_t vis[RADAR_MAX_FLIGHTS];
    size_t count = visible_flights_sorted(st, vis);
    if (st->has_selection && st->selected_idx < st->snap.count) {
        for (size_t i = 0; i < count; ++i) {
            if (vis[i] == st->selected_idx) return;
        }
    }
    if (count > 0u) {
        radar_record_selection(st, vis[0]);
    } else {
        st->has_selection = false;
        st->selected_idx = 0u;
    }
}

static void radar_sync_from_net(radar_state_t *st)
{
    if (!mp_radar_net_sync(&st->snap)) return;
    if (st->snap.count > RADAR_MAX_FLIGHTS) st->snap.count = (uint8_t)RADAR_MAX_FLIGHTS;
    st->snap_local_ms = st->elapsed_ms;
    radar_copy_base_dyn(st);
    radar_sync_trails(st);

    bool matched = false;
    if (st->selected_id[0] != '\0') {
        for (uint8_t i = 0u; i < st->snap.count; ++i) {
            if (strcmp(flight_key(&st->snap.flights[i]), st->selected_id) == 0) {
                st->selected_idx = i;
                st->tracked_idx = i;
                st->has_selection = true;
                matched = true;
                break;
            }
        }
    }
    if (!matched) {
        st->has_selection = false;
    }
    ensure_selected_visible(st);
}

static void radar_request_active(const mp_ctx_t *ctx, radar_state_t *st, bool force)
{
    float lat = 0.0f, lon = 0.0f;
    if (!radar_center_info(st, false, NULL, &lat, &lon)) return;
    uint16_t req_nm = (uint16_t)mp_clampf(radar_active_range_nm(st) + 5.0f, 65.0f, 125.0f);
    mp_radar_net_request(lat, lon, req_nm, radar_is_online(ctx), force);
    radar_sync_from_net(st);
}

static void radar_cycle_center(mp_ctx_t *ctx, radar_state_t *st)
{
    st->center_idx = (uint8_t)((st->center_idx + 1u) % RADAR_CENTER_COUNT);
    if (st->center_idx == 0u && !st->geo.valid) st->center_idx = 1u;
    st->user_picked_center = true;
    st->panned = false;
    st->pan_fetch_pending = false;
    st->nearby_scroll = 0;
    memset(st->trails, 0, sizeof(st->trails));
    radar_record_selection(st, 0xFFu);
    st->last_req_ms = st->elapsed_ms;
    radar_request_active(ctx, st, true);
    radar_haptic(ctx, MP_HAPTIC_TICK);
}

static void radar_recenter_home(mp_ctx_t *ctx, radar_state_t *st)
{
    st->panned = false;
    st->pan_fetch_pending = false;
    st->scope_dragging = false;
    st->scope_drag_moved = false;
    memset(st->trails, 0, sizeof(st->trails));
    st->last_req_ms = st->elapsed_ms;
    radar_request_active(ctx, st, true);
    radar_haptic(ctx, MP_HAPTIC_CLICK);
}

static const char *radar_status_text(const radar_state_t *st, bool en, uint16_t *out_col)
{
    uint16_t col = COL_TEXT_SEC;
    const char *msg;
    if (!st->prev_online && st->snap.updated_ms == 0u) {
        msg = en ? "Offline · connect Wi-Fi" : "未联网 · 请连接 Wi-Fi";
        col = COL_TEXT_DIM;
    } else if (st->center_idx == 0u && !st->geo.valid) {
        msg = en ? "Locating · tap title" : "正在定位 · 点标题切换";
        col = COL_PHOSPHOR_SOFT;
    } else {
        switch (st->snap.state) {
        case MP_RADAR_NET_OFFLINE:
            msg = en ? "Offline" : "未联网";
            col = COL_TEXT_DIM;
            break;
        case MP_RADAR_NET_ERROR:
            msg = en ? "Feed error · tap retry" : "获取失败 · 点重试";
            col = COL_LOCK_RED;
            break;
        case MP_RADAR_NET_STALE:
            msg = en ? "Signal stale · tap retry" : "数据过期 · 点重试";
            col = COL_DESC_AMBER;
            break;
        case MP_RADAR_NET_EMPTY:
        case MP_RADAR_NET_LIVE:
            if (st->snap.count > 0u) {
                msg = en ? "None in range · tap NM" : "当前半径无航班";
            } else {
                msg = en ? "No aircraft in range" : "范围内无航班";
            }
            col = COL_TEXT_SEC;
            break;
        case MP_RADAR_NET_LOADING:
        case MP_RADAR_NET_IDLE:
        default:
            msg = en ? "Scanning live ADS-B..." : "正在扫描...";
            col = COL_PHOSPHOR_SOFT;
            break;
        }
    }
    if (out_col) *out_col = col;
    return msg;
}

static void flight_to_screen(const radar_state_t *st, const radar_flight_dyn_t *f,
                             float *out_x, float *out_y)
{
    float range_nm = radar_active_range_nm(st);
    float scale = (float)RADAR_R / range_nm;
    *out_x = (float)RADAR_CX + f->east_nm * scale;
    *out_y = (float)RADAR_CY - f->north_nm * scale;
}

/* ── Crisp Vector Aviation Primitives ─────────────────────────────────────── */
static void draw_dashed_line(mp_canvas_t *fb, float x0, float y0, float x1, float y1,
                             float dash, float gap, float thickness, uint16_t color, uint8_t alpha)
{
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = mp_sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    float ux = dx / len;
    float uy = dy / len;
    float step = dash + gap;
    for (float s = 0.0f; s < len; s += step) {
        float e = rf_min(s + dash, len);
        mp_gfx_line(fb, x0 + ux * s, y0 + uy * s, x0 + ux * e, y0 + uy * e,
                    thickness, color, alpha);
    }
}

/*
 * Oriented top-down swept-wing commercial jet silhouette (pure float vector).
 * heading_deg: 0=North(up), 90=East(right), 180=South(down), 270=West(left).
 */
static void draw_aircraft_silhouette(mp_canvas_t *fb, float cx, float cy, float heading_deg,
                                     float scale, bool widebody, uint16_t color, uint8_t alpha)
{
    float rad = heading_deg * RADAR_DEG2RAD_F;
    float fx = mp_sinf(rad);
    float fy = -mp_cosf(rad);
    float rx = mp_cosf(rad);
    float ry = mp_sinf(rad);

    float s = scale;
    float ws = widebody ? (1.06f * s) : (0.94f * s);

#define PX(u, v) (cx + fx * (u) + rx * (v))
#define PY(u, v) (cy + fy * (u) + ry * (v))

    /* Swept left main wing */
    float lr_u =  0.24f * s, lr_v = -0.09f * s;
    float tr_u = -0.14f * s, tr_v = -0.09f * s;
    float tl_u = -0.22f * s, tl_v = -ws;
    float tt_u = -0.36f * s, tt_v = -ws * 0.95f;
    mp_gfx_fill_tri(fb, PX(lr_u, lr_v), PY(lr_u, lr_v),
                        PX(tr_u, tr_v), PY(tr_u, tr_v),
                        PX(tl_u, tl_v), PY(tl_u, tl_v), color, alpha);
    mp_gfx_fill_tri(fb, PX(tr_u, tr_v), PY(tr_u, tr_v),
                        PX(tt_u, tt_v), PY(tt_u, tt_v),
                        PX(tl_u, tl_v), PY(tl_u, tl_v), color, alpha);

    /* Swept right main wing */
    mp_gfx_fill_tri(fb, PX(lr_u, -lr_v), PY(lr_u, -lr_v),
                        PX(tr_u, -tr_v), PY(tr_u, -tr_v),
                        PX(tl_u, -tl_v), PY(tl_u, -tl_v), color, alpha);
    mp_gfx_fill_tri(fb, PX(tr_u, -tr_v), PY(tr_u, -tr_v),
                        PX(tt_u, -tt_v), PY(tt_u, -tt_v),
                        PX(tl_u, -tl_v), PY(tl_u, -tl_v), color, alpha);

    /* Swept horizontal tailplane */
    float hlr_u = -0.58f * s, hlr_v = -0.06f * s;
    float htr_u = -0.82f * s, htr_v = -0.06f * s;
    float htp_u = -0.92f * s, htp_v = -0.43f * s;
    mp_gfx_fill_tri(fb, PX(hlr_u, hlr_v), PY(hlr_u, hlr_v),
                        PX(htr_u, htr_v), PY(htr_u, htr_v),
                        PX(htp_u, htp_v), PY(htp_u, htp_v), color, alpha);
    mp_gfx_fill_tri(fb, PX(hlr_u, -hlr_v), PY(hlr_u, -hlr_v),
                        PX(htr_u, -htr_v), PY(htr_u, -htr_v),
                        PX(htp_u, -htp_v), PY(htp_u, -htp_v), color, alpha);

    /* Fuselage spine + tapered nose cone */
    float body_w = (widebody ? 0.25f : 0.22f) * s;
    if (body_w < 1.8f) body_w = 1.8f;
    mp_gfx_line(fb, PX(0.76f * s, 0.0f), PY(0.76f * s, 0.0f),
                    PX(-0.88f * s, 0.0f), PY(-0.88f * s, 0.0f),
                    body_w, color, alpha);
    mp_gfx_fill_tri(fb, PX(1.04f * s, 0.0f), PY(1.04f * s, 0.0f),
                        PX(0.56f * s, -0.13f * s), PY(0.56f * s, -0.13f * s),
                        PX(0.56f * s,  0.13f * s), PY(0.56f * s,  0.13f * s),
                        color, alpha);

#undef PX
#undef PY
}

/*
 * Fast AABB-bounded military phosphor radar sweep wedge (zero per-pixel atan2f/sqrtf).
 * Smooth quadratic fading 38-deg sector in #00E676 + crisp leading ray.
 */
static void draw_radar_sweep(mp_canvas_t *fb, float head_rad)
{
    float tail_rad = head_rad - RADAR_SWEEP_TRAIL_RAD;
    float hx = mp_sinf(head_rad);
    float hy = -mp_cosf(head_rad);
    float tx = mp_sinf(tail_rad);
    float ty = -mp_cosf(tail_rad);

    float min_fx = (float)RADAR_CX;
    float max_fx = (float)RADAR_CX;
    float min_fy = (float)RADAR_CY;
    float max_fy = (float)RADAR_CY;
    for (int k = 0; k <= 4; ++k) {
        float a = tail_rad + RADAR_SWEEP_TRAIL_RAD * ((float)k * 0.25f);
        float px = (float)RADAR_CX + mp_sinf(a) * (float)(RADAR_R + 2);
        float py = (float)RADAR_CY - mp_cosf(a) * (float)(RADAR_R + 2);
        if (px < min_fx) min_fx = px;
        if (px > max_fx) max_fx = px;
        if (py < min_fy) min_fy = py;
        if (py > max_fy) max_fy = py;
    }

    int x0 = mp_clampi(mp_ifloorf(min_fx) - 2, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(mp_ifloorf(min_fy) - 2, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(mp_iceilf(max_fx) + 2, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(mp_iceilf(max_fy) + 2, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    const float r2_max = (float)(RADAR_R * RADAR_R);
    const uint16_t sweep_col = COL_PHOSPHOR;

    for (int py = y0; py < y1; ++py) {
        float dy = (float)(py - RADAR_CY);
        float dy2 = dy * dy;
        if (dy2 > r2_max) continue;
        uint16_t *row = &fb->pixels[py * fb->width];
        for (int px = x0; px < x1; ++px) {
            float dx = (float)(px - RADAR_CX);
            float r2 = dx * dx + dy2;
            if (r2 > r2_max) continue;

            float d_head = hy * dx - hx * dy;
            if (d_head < 0.0f) continue;
            float d_tail = tx * dy - ty * dx;
            if (d_tail < 0.0f) continue;

            float denom = d_head + d_tail;
            if (denom < 1e-4f) continue;
            float frac = d_tail / denom;
            float intensity = frac * frac * 0.72f + frac * 0.28f;
            uint8_t alpha = (uint8_t)(intensity * 108.0f);
            if (alpha >= 3u) {
                row[px] = mp_blend565(row[px], sweep_col, alpha);
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Soft phosphor glow + crisp leading sweep ray */
    float ex = (float)RADAR_CX + hx * (float)RADAR_R;
    float ey = (float)RADAR_CY + hy * (float)RADAR_R;
    mp_gfx_line(fb, (float)RADAR_CX, (float)RADAR_CY, ex, ey, 4.2f, COL_PHOSPHOR, 46u);
    mp_gfx_line(fb, (float)RADAR_CX, (float)RADAR_CY, ex, ey, 1.6f, COL_PHOSPHOR, 240u);
}

/* ── Shared Flat Minimal Header (y=12..46) & Bottom Nav (y=434..470) ──────── */
static void draw_flat_bottom_nav(mp_canvas_t *fb, uint8_t active_tab, bool en)
{
    const char *tabs[] = {en ? "Radar" : "雷达", en ? "Nearby" : "附近", en ? "Detail" : "详情"};
    mp_compact_tabs(fb, tabs, 3, active_tab);
}

/* ── Tab 0: Military ATC OLED Radar Scope (matching radar-live.png 1:1) ───── */
static void render_tab_radar(mp_canvas_t *fb, const radar_state_t *st, bool en)
{
    uint8_t vis[RADAR_MAX_FLIGHTS];
    size_t count = visible_flights_sorted(st, vis);
    uint16_t range_nm = (uint16_t)(radar_active_range_nm(st) + 0.5f);

    mp_canvas_clear(fb, COL_BG_BLACK);

    /* 1. Top Header Strip (y=12..46, completely above radar scope & N label) */
    const char *cname = NULL;
    radar_center_info(st, en, &cname, NULL, NULL);
    char hdr_title[48];
    snprintf(hdr_title, sizeof(hdr_title), en ? "Radar · %.12s" : "雷达 · %.12s", cname);
    mp_compact_header_left(fb, hdr_title, 288, COL_WHITE);

    char range_buf[32];
    snprintf(range_buf, sizeof(range_buf), "%uNM", (unsigned)range_nm);
    int range_w = mp_font_measure(MP_FONT_SM, range_buf);
    int range_x = 448 - range_w;
    mp_font_draw(fb, MP_FONT_SM, range_x, 17, range_buf, COL_PHOSPHOR, 255u);

    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), "%02u", (unsigned)count);
    const char *near_lbl = en ? "LIST " : "附近 ";
    int cnt_w = mp_font_measure(MP_FONT_SM, cnt_buf);
    int lbl_w = mp_font_measure(MP_FONT_SM, near_lbl);
    int cnt_x = range_x - 16 - cnt_w;
    int lbl_x = cnt_x - lbl_w;
    mp_font_draw(fb, MP_FONT_SM, lbl_x, 17, near_lbl, COL_TEXT_SEC, 255u);
    mp_font_draw(fb, MP_FONT_SM, cnt_x, 17, cnt_buf, COL_ACCENT_ORANGE, 255u);

    /* 2. Dedicated Unobstructed Radar Scope (cx=240, cy=214, r=146 -> y=68..360) */
    /* Thin dark crosshairs */
    mp_gfx_hline(fb, RADAR_CX - RADAR_R + 2, RADAR_CY, RADAR_R * 2 - 4, COL_CROSSHAIR, 255u);
    mp_gfx_vline(fb, RADAR_CX, RADAR_CY - RADAR_R + 2, RADAR_R * 2 - 4, COL_CROSSHAIR, 255u);

    /* Crisp thin #14482A concentric range rings (r=49, 98, 146) */
    mp_gfx_stroke_circle(fb, (float)RADAR_CX, (float)RADAR_CY, (float)RADAR_R1, 1.1f, COL_RING, 255u);
    mp_gfx_stroke_circle(fb, (float)RADAR_CX, (float)RADAR_CY, (float)RADAR_R2, 1.1f, COL_RING, 255u);
    mp_gfx_stroke_circle(fb, (float)RADAR_CX, (float)RADAR_CY, (float)RADAR_R3, 1.3f, COL_RING_OUTER, 255u);

    /* Perimeter azimuth ticks (every 15 deg, inward from outer ring) */
    for (int deg = 0; deg < 360; deg += 15) {
        float rad = (float)deg * RADAR_DEG2RAD_F;
        float ux = mp_sinf(rad);
        float uy = -mp_cosf(rad);
        bool major = (deg % 30 == 0);
        float tick_len = (deg % 90 == 0) ? 7.0f : (major ? 5.5f : 3.2f);
        float r_in = (float)RADAR_R - tick_len;
        mp_gfx_line(fb, (float)RADAR_CX + ux * r_in, (float)RADAR_CY + uy * r_in,
                    (float)RADAR_CX + ux * (float)RADAR_R, (float)RADAR_CY + uy * (float)RADAR_R,
                    major ? 1.2f : 1.0f, major ? COL_RING_OUTER : COL_RING, 235u);
    }

    /* Silky military phosphor green sweep wedge (4.2s/rev, starts at NE 42 deg) */
    float sweep_rad = rf_norm_rad(
        RADAR_SWEEP_INIT_RAD +
        ((float)(st->elapsed_ms % RADAR_SWEEP_PERIOD_MS) / (float)RADAR_SWEEP_PERIOD_MS) *
            RADAR_TWO_PI_F);
    draw_radar_sweep(fb, sweep_rad);

    /* Subtle range labels tucked along lower-left diagonal (225 deg, zero collisions) */
    char r_mid[32], r_out[32];
    snprintf(r_mid, sizeof(r_mid), "%u", (unsigned)((range_nm * 2u) / 3u));
    snprintf(r_out, sizeof(r_out), "%uNM", (unsigned)range_nm);
    mp_font_draw(fb, MP_FONT_SM, 146, 281, r_mid, COL_RANGE_TEXT, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 66, 318, 62, MP_ALIGN_RIGHT, r_out, COL_RANGE_TEXT, 235u);

    /* Minimal N / E / S / W labels 100% clear outside the scope */
    mp_font_draw_aligned(fb, MP_FONT_SM, RADAR_CX - 14, 46, 28, MP_ALIGN_CENTER, "N", COL_COMPASS, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, RADAR_CX - 14, 359, 28, MP_ALIGN_CENTER, "S", COL_COMPASS, 255u);
    mp_font_draw(fb, MP_FONT_SM, 68, 203, "W", COL_COMPASS, 255u);
    mp_font_draw(fb, MP_FONT_SM, 394, 203, "E", COL_COMPASS, 255u);

    /* Clean center radar hub dot */
    mp_gfx_fill_circle(fb, (float)RADAR_CX, (float)RADAR_CY, 6.0f, COL_PHOSPHOR, 46u);
    mp_gfx_fill_circle(fb, (float)RADAR_CX, (float)RADAR_CY, 2.5f, COL_PHOSPHOR, 250u);

    /* Compact Altitude Filter pill (top-left outside scope: ALL | 巡航 | 起降) */
    {
        const char *af_lbl = (st->alt_filter == RADAR_ALT_CRUISE) ? (en ? "CRZ" : "巡航")
                           : ((st->alt_filter == RADAR_ALT_LOW)   ? (en ? "T/L" : "起降")
                                                                  : (en ? "ALL" : "全部"));
        uint16_t af_col = (st->alt_filter == RADAR_ALT_CRUISE) ? COL_PHOSPHOR
                        : ((st->alt_filter == RADAR_ALT_LOW)   ? COL_DESC_AMBER : COL_TEXT_SEC);
        mp_gfx_fill_round_rect(fb, 14, 54, 82, 26, 13, COL_ROW_SEL);
        mp_gfx_stroke_round_rect(fb, 14, 54, 82, 26, 13, 1,
                                 (st->alt_filter != RADAR_ALT_ALL) ? af_col : COL_HAIRLINE, 220u);
        mp_gfx_fill_circle(fb, 28.0f, 67.0f, 3.2f, af_col, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 34, 58, 56, MP_ALIGN_CENTER, af_lbl, af_col, 255u);
    }

    /* Compact Recenter button when panned off home (bottom-right outside scope) */
    if (st->panned) {
        mp_gfx_fill_round_rect(fb, 376, 338, 86, 28, 14, COL_ROW_SEL);
        mp_gfx_stroke_round_rect(fb, 376, 338, 86, 28, 14, 1, COL_ACCENT_ORANGE, 235u);
        mp_gfx_stroke_circle(fb, 391.0f, 352.0f, 4.5f, 1.3f, COL_ACCENT_ORANGE, 255u);
        mp_gfx_fill_circle(fb, 391.0f, 352.0f, 1.5f, COL_ACCENT_ORANGE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 399, 343, 58, MP_ALIGN_CENTER,
                             en ? "Home" : "回原点", COL_ACCENT_ORANGE, 255u);
    }

    /* 8-Point Phosphor Breadcrumb Trails behind visible aircraft */
    {
        float scale = (float)RADAR_R / radar_active_range_nm(st);
        float r2_lim = (float)((RADAR_R - 4) * (RADAR_R - 4));
        for (size_t i = 0; i < count; ++i) {
            uint8_t idx = vis[i];
            const radar_trail_t *tr = &st->trails[idx];
            if (tr->count < 2u) continue;
            bool locked = st->has_selection && (idx == st->selected_idx);
            bool desc = (st->flights[idx].vrate_fpm < -80);
            uint16_t tcol = locked ? COL_ACCENT_ORANGE : (desc ? COL_DESC_AMBER : COL_PHOSPHOR);
            uint8_t npts = (tr->count <= RADAR_TRAIL_LEN) ? tr->count : (uint8_t)RADAR_TRAIL_LEN;
            uint8_t start = (uint8_t)((tr->head + RADAR_TRAIL_LEN - npts) % RADAR_TRAIL_LEN);
            /* Draw oldest..second-newest behind the plane icon */
            for (uint8_t k = 0u; k + 1u < npts; ++k) {
                uint8_t slot = (uint8_t)((start + k) % RADAR_TRAIL_LEN);
                float tx = (float)RADAR_CX + tr->east_nm[slot] * scale;
                float ty = (float)RADAR_CY - tr->north_nm[slot] * scale;
                float ddx = tx - (float)RADAR_CX;
                float ddy = ty - (float)RADAR_CY;
                if (ddx * ddx + ddy * ddy > r2_lim) continue;
                float frac = (float)(k + 1u) / (float)npts;
                uint8_t ta = (uint8_t)(28.0f + frac * (locked ? 150.0f : 115.0f));
                float tr_r = 1.1f + frac * (locked ? 1.3f : 0.9f);
                mp_gfx_fill_circle(fb, tx, ty, tr_r, tcol, ta);
            }
        }
    }

    /* Aircraft contacts: ordinary crisp white silhouettes first, locked contact on top */
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < count; ++i) {
            uint8_t idx = vis[i];
            bool locked = st->has_selection && (idx == st->selected_idx);
            if ((pass == 0 && locked) || (pass == 1 && !locked)) continue;

            const radar_flight_dyn_t *f = &st->flights[idx];
            const mp_radar_flight_t *m = &st->snap.flights[idx];
            float sx = 0.0f, sy = 0.0f;
            flight_to_screen(st, f, &sx, &sy);
            float dcx = sx - (float)RADAR_CX;
            float dcy = sy - (float)RADAR_CY;
            if (dcx * dcx + dcy * dcy > (float)((RADAR_R - 5) * (RADAR_R - 5))) continue;

            float hrad = f->heading_deg * RADAR_DEG2RAD_F;
            float fx = mp_sinf(hrad);
            float fy = -mp_cosf(hrad);

            /* Subtle 1-dot heading tick ahead of nose (zero comet-tail clutter) */
            float dot_dist = locked ? 20.0f : 14.5f;
            float dx_dot = sx + fx * dot_dist;
            float dy_dot = sy + fy * dot_dist;
            float ddx = dx_dot - (float)RADAR_CX;
            float ddy = dy_dot - (float)RADAR_CY;
            if (ddx * ddx + ddy * ddy <= (float)((RADAR_R - 3) * (RADAR_R - 3))) {
                mp_gfx_fill_circle(fb, dx_dot, dy_dot, locked ? 1.6f : 1.3f,
                                   locked ? COL_ACCENT_ORANGE : COL_PHOSPHOR_SOFT,
                                   locked ? 210u : 135u);
            }

            /* Crisp swept-wing aircraft silhouette */
            float ac_scale = m->widebody ? 11.4f : 10.2f;
            uint16_t ac_col = locked ? COL_LOCK_RED : COL_WHITE;
            draw_aircraft_silhouette(fb, sx, sy, f->heading_deg, ac_scale, m->widebody, ac_col, 255u);

            /* Iconic crisp red/orange selection ring + quick callsign tag on locked aircraft */
            if (locked) {
                mp_gfx_stroke_circle(fb, sx, sy, 16.0f, 2.0f, COL_LOCK_RED, 255u);
                if (st->tracking) {
                    uint32_t age = (st->elapsed_ms - st->lock_pulse_start_ms) % RADAR_LOCK_PULSE_MS;
                    float pe = rf_smoothstep((float)age / (float)RADAR_LOCK_PULSE_MS);
                    uint8_t pa = (uint8_t)((1.0f - pe) * 82.0f);
                    if (pa >= 6u) {
                        mp_gfx_stroke_circle(fb, sx, sy, 18.0f + pe * 7.0f, 1.2f,
                                             COL_ACCENT_ORANGE, pa);
                    }
                }
                char tag[28];
                int fl_t = ((int32_t)f->alt_ft + 50) / 100;
                snprintf(tag, sizeof(tag), "%.8s FL%03d", flight_label(m), fl_t);
                int tw = mp_font_measure(MP_FONT_SM, tag) + 12;
                int tx = (sx + 20.0f + (float)tw <= 462.0f)
                    ? (int)(sx + 19.0f) : (int)(sx - 19.0f - (float)tw);
                int ty = mp_clampi((int)(sy - 11.0f), 64, 344);
                tx = mp_clampi(tx, 16, 464 - tw);
                mp_gfx_fill_round_rect_a(fb, tx, ty, tw, 22, 6, COL_ROW_SEL, 228u);
                mp_gfx_stroke_round_rect(fb, tx, ty, tw, 22, 6, 1, COL_ACCENT_ORANGE, 200u);
                mp_font_draw_aligned(fb, MP_FONT_SM, tx, ty + 2, tw, MP_ALIGN_CENTER,
                                     tag, COL_WHITE, 255u);
            }
        }
    }

    /* 3. Bottom Pure-Black Hairline-Separated Telemetry Strip (y=380..433) */
    mp_gfx_hline(fb, 0, R_STRIP_LINE_Y, MP_LCD_W, COL_HAIRLINE, 255u);

    if (count == 0u || !st->has_selection || st->selected_idx >= st->snap.count) {
        uint16_t scol = COL_TEXT_SEC;
        const char *smsg = radar_status_text(st, en, &scol);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 398, 432, MP_ALIGN_CENTER, smsg, scol, 255u);
        draw_flat_bottom_nav(fb, st->tab, en);
        return;
    }

    uint8_t sel_idx = st->selected_idx;
    const radar_flight_dyn_t *sel = &st->flights[sel_idx];
    const mp_radar_flight_t *sm = &st->snap.flights[sel_idx];
    const char *cs = flight_label(sm);
    const char *ty = (sm->type[0] != '\0') ? sm->type : "--";

    /* Left: large white callsign + calm grey aircraft/route */
    mp_font_draw(fb, MP_TYPE_LABEL, 28, 384, cs, COL_WHITE, 255u);
    char route_sub[64];
    if (sm->origin[0] != '\0' && sm->dest[0] != '\0') {
        snprintf(route_sub, sizeof(route_sub), "%s · %s→%s", ty, sm->origin, sm->dest);
    } else if (st->snap.provider[0] != '\0') {
        snprintf(route_sub, sizeof(route_sub), "%s · %s", ty, st->snap.provider);
    } else {
        snprintf(route_sub, sizeof(route_sub), "%s", ty);
    }
    mp_font_draw(fb, MP_FONT_SM, 28, 408, route_sub, COL_TEXT_SEC, 255u);

    /* Right: crisp green/white FL340 · 462kt + muted distance/heading + quiet '>' */
    int fl = ((int32_t)sel->alt_ft + 50) / 100;
    int spd = (int)(sel->speed_kt + 0.5f);
    char fl_part[32], spd_part[32];
    snprintf(fl_part, sizeof(fl_part), "FL%03d", fl);
    snprintf(spd_part, sizeof(spd_part), " · %dkt", spd);
    int spd_w = mp_font_measure(MP_FONT_SM, spd_part);
    int fl_w = mp_font_measure(MP_FONT_SM, fl_part);
    int right_edge = 434;
    mp_font_draw(fb, MP_FONT_SM, right_edge - spd_w, 387, spd_part, COL_WHITE, 255u);
    mp_font_draw(fb, MP_FONT_SM, right_edge - spd_w - fl_w, 387, fl_part, COL_PHOSPHOR, 255u);

    char d_num[32], dist_hdg[48];
    fmt_tenths_u(d_num, sizeof(d_num), flight_dist_nm(sel));
    int hdg_i = (int)(rf_norm_deg(sel->heading_deg) + 0.5f) % 360;
    snprintf(dist_hdg, sizeof(dist_hdg), "%sNM · %03d°", d_num, hdg_i);
    mp_font_draw_aligned(fb, MP_FONT_SM, 260, 408, right_edge - 260, MP_ALIGN_RIGHT,
                         dist_hdg, COL_TEXT_SEC, 255u);
    mp_icon_chevron_right(fb, 447, 407, 14, COL_TEXT_DIM);

    /* 4. Flat Minimal Bottom Nav Line (y=434..470) */
    draw_flat_bottom_nav(fb, st->tab, en);
}

/* ── Tab 1: Flat Hairline-Separated Nearby ATC Table (matching nearby.png) ── */
static void render_tab_nearby(mp_canvas_t *fb, const radar_state_t *st, bool en)
{
    uint8_t vis[RADAR_MAX_FLIGHTS];
    size_t count = visible_flights_sorted(st, vis);
    uint16_t range_nm = (uint16_t)(radar_active_range_nm(st) + 0.5f);

    mp_canvas_clear(fb, COL_BG_BLACK);

    /* Top Header (y=12..48, zero pills) */
    int title_end = mp_compact_header_left(fb, en ? "Nearby" : "附近航班", 206, COL_WHITE);

    char cnt_str[32], rng_str[32];
    snprintf(cnt_str, sizeof(cnt_str), "%02u", (unsigned)count);
    snprintf(rng_str, sizeof(rng_str), "· %uNM", (unsigned)range_nm);
    mp_font_draw(fb, MP_FONT_SM, title_end + 10, 17, cnt_str, COL_ACCENT_ORANGE, 255u);
    int cnt_end = title_end + 10 + mp_font_measure(MP_FONT_SM, cnt_str);
    mp_font_draw(fb, MP_FONT_SM, cnt_end + 6, 17, rng_str, COL_TEXT_DIM, 255u);

    const char *sort_label = st->sort_by_alt
        ? (en ? "By Alt" : "按高度")
        : (en ? "By Dist" : "按距离");
    mp_font_draw_aligned(fb, MP_FONT_SM, 320, 17, 128, MP_ALIGN_RIGHT,
                         sort_label, COL_PHOSPHOR, 255u);
    mp_gfx_hline(fb, 0, R_HDR_LINE_Y, MP_LCD_W, COL_HAIRLINE, 255u);

    /* Clipped scrollable flat hairline-separated rows (y=50..433) */
    mp_rect_t saved_clip = fb->clip;
    mp_canvas_set_clip(fb, 0, R_NEARBY_Y0, MP_LCD_W, R_NEARBY_VIEW_H);

    int total_h = (int)count * R_NEARBY_ROW_H;
    int max_scroll = total_h > R_NEARBY_VIEW_H ? (total_h - R_NEARBY_VIEW_H) : 0;
    int scroll = mp_clampi((int)st->nearby_scroll, 0, max_scroll);

    if (count == 0u) {
        uint16_t scol = COL_TEXT_SEC;
        const char *smsg = radar_status_text(st, en, &scol);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 224, 432, MP_ALIGN_CENTER, smsg, scol, 255u);
        fb->clip = saved_clip;
        draw_flat_bottom_nav(fb, st->tab, en);
        return;
    }

    for (size_t i = 0; i < count; ++i) {
        int ry = R_NEARBY_Y0 + (int)i * R_NEARBY_ROW_H - scroll;
        if (ry + R_NEARBY_ROW_H < R_NEARBY_Y0 || ry > R_NEARBY_Y0 + R_NEARBY_VIEW_H) continue;

        uint8_t idx = vis[i];
        const radar_flight_dyn_t *f = &st->flights[idx];
        const mp_radar_flight_t *m = &st->snap.flights[idx];
        bool locked = st->has_selection && (idx == st->selected_idx);

        /* Subtle flat row tint + crimson left bar on locked flight (zero rounded cards) */
        if (locked) {
            mp_gfx_fill_rect(fb, 0, ry, MP_LCD_W, R_NEARBY_ROW_H - 1, COL_ROW_SEL);
            mp_gfx_fill_rect(fb, 20, ry + 12, 3, R_NEARBY_ROW_H - 24, COL_LOCK_RED);
        }

        /* Upright crisp aircraft silhouette (red when locked, white otherwise) */
        draw_aircraft_silhouette(fb, 42.0f, (float)(ry + 34), 0.0f, 8.6f, m->widebody,
                                 locked ? COL_LOCK_RED : COL_WHITE, 255u);

        /* Left column: bold white callsign + route/type */
        mp_font_draw(fb, MP_TYPE_LABEL, 66, ry + 9, flight_label(m), COL_WHITE, 255u);
        char sub_left[64];
        const char *ty = (m->type[0] != '\0') ? m->type : "--";
        if (m->origin[0] != '\0' && m->dest[0] != '\0') {
            snprintf(sub_left, sizeof(sub_left), "%s→%s · %s", m->origin, m->dest, ty);
        } else if (m->reg[0] != '\0') {
            snprintf(sub_left, sizeof(sub_left), "%s · %s", m->reg, ty);
        } else {
            snprintf(sub_left, sizeof(sub_left), "ICAO %s · %s", m->id[0] ? m->id : "--", ty);
        }
        mp_font_draw(fb, MP_FONT_SM, 66, ry + 40, sub_left, COL_TEXT_SEC, 255u);

        /* Right column: altitude + climb arrow & distance cleanly right-aligned */
        int fl = ((int32_t)f->alt_ft + 50) / 100;
        const char *arrow = (f->vrate_fpm > 80) ? "↑" : ((f->vrate_fpm < -80) ? "↓" : "—");
        uint16_t alt_col = (f->vrate_fpm > 80) ? COL_PHOSPHOR :
                           ((f->vrate_fpm < -80) ? COL_DESC_AMBER : COL_TEXT_SEC);

        char d_num[16], d_str[32], fl_str[32], sub_right[64];
        fmt_tenths_u(d_num, sizeof(d_num), flight_dist_nm(f));
        snprintf(d_str, sizeof(d_str), "%.15sNM", d_num);
        snprintf(fl_str, sizeof(fl_str), "FL%03d %s", fl, arrow);

        if (st->sort_by_alt) {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 280, ry + 8, 168, MP_ALIGN_RIGHT,
                                 fl_str, alt_col, 255u);
            snprintf(sub_right, sizeof(sub_right), "%s · %dkt", d_str, (int)(f->speed_kt + 0.5f));
            mp_font_draw_aligned(fb, MP_FONT_SM, 270, ry + 40, 178, MP_ALIGN_RIGHT,
                                 sub_right, COL_TEXT_SEC, 255u);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 290, ry + 8, 158, MP_ALIGN_RIGHT,
                                 d_str, COL_WHITE, 255u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 280, ry + 40, 168, MP_ALIGN_RIGHT,
                                 fl_str, alt_col, 255u);
        }

        /* Crisp 1px row hairline */
        mp_gfx_hline(fb, 24, ry + R_NEARBY_ROW_H - 1, 432, COL_HAIRLINE_SUB, 255u);
    }

    fb->clip = saved_clip;

    /* Ultra-slim scroll indicator matching nearby.png */
    if (max_scroll > 0) {
        int track_h = R_NEARBY_VIEW_H - 16;
        int thumb_h = mp_clampi((track_h * R_NEARBY_VIEW_H) / total_h, 36, track_h);
        int thumb_y = R_NEARBY_Y0 + 8 + ((track_h - thumb_h) * scroll) / max_scroll;
        mp_gfx_fill_rect(fb, 464, R_NEARBY_Y0 + 8, 2, track_h, COL_HAIRLINE_SUB);
        mp_gfx_fill_rect(fb, 464, thumb_y, 2, thumb_h, COL_TEXT_DIM);
    }

    draw_flat_bottom_nav(fb, st->tab, en);
}

/* ── Tab 2: Hairline-Grid Flight Detail (matching flight-detail.png 1:1) ──── */
static void render_tab_detail(mp_canvas_t *fb, const radar_state_t *st, bool en)
{
    mp_canvas_clear(fb, COL_BG_BLACK);
    mp_compact_header_left(fb, en ? "Detail" : "航班详情", MP_NAV_ACTION_X, COL_WHITE);
    mp_gfx_hline(fb, 0, R_HDR_LINE_Y, MP_LCD_W, COL_HAIRLINE, 255u);

    if (!st->has_selection || st->selected_idx >= st->snap.count) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 340, 17, 108, MP_ALIGN_RIGHT, "--NM", COL_TEXT_DIM, 255u);
        uint16_t scol = COL_TEXT_SEC;
        const char *smsg = radar_status_text(st, en, &scol);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 224, 432, MP_ALIGN_CENTER, smsg, scol, 255u);
        draw_flat_bottom_nav(fb, st->tab, en);
        return;
    }

    uint8_t sel_idx = st->selected_idx;
    const radar_flight_dyn_t *f = &st->flights[sel_idx];
    const mp_radar_flight_t *m = &st->snap.flights[sel_idx];
    const char *cs = flight_label(m);
    const char *ty = (m->type[0] != '\0') ? m->type : "--";
    const char *prov = (st->snap.provider[0] != '\0') ? st->snap.provider : "ADS-B";

    char d_num[16], d_hdr[32];
    fmt_tenths_u(d_num, sizeof(d_num), flight_dist_nm(f));
    snprintf(d_hdr, sizeof(d_hdr), "%.15sNM", d_num);
    mp_font_draw_aligned(fb, MP_FONT_SM, 340, 17, 108, MP_ALIGN_RIGHT, d_hdr, COL_PHOSPHOR, 255u);

    /* 1. Hero Callsign + Airframe/Provider + Minimal Heading Compass Badge (y=49..147) */
    char hero_top[96];
    snprintf(hero_top, sizeof(hero_top), "%s · %s",
             (m->type[0] != '\0') ? m->type : (en ? "Aircraft" : "机型未知"), prov);
    mp_font_draw_aligned(fb, MP_FONT_SM, 28, 54, 336, MP_ALIGN_LEFT, hero_top, COL_TEXT_SEC, 255u);

    mp_font_id_t cs_font = (mp_font_measure(MP_FONT_DISP_48, cs) <= 326)
        ? MP_FONT_DISP_48 : MP_TYPE_LABEL;
    mp_font_draw(fb, cs_font, 28, (cs_font == MP_FONT_DISP_48) ? 75 : 86,
                 cs, COL_WHITE, 255u);

    char reg_line[64];
    snprintf(reg_line, sizeof(reg_line), "%s · ICAO %s",
             (m->reg[0] != '\0') ? m->reg : "REG N/A",
             (m->id[0] != '\0') ? m->id : "--");
    mp_font_draw(fb, MP_FONT_SM, 28, 122, reg_line, COL_TEXT_DIM, 255u);

    /* Minimal thin circular heading badge + degree readout on right */
    int hdg_i = (int)(rf_norm_deg(f->heading_deg) + 0.5f) % 360;
    mp_gfx_stroke_circle(fb, 414.0f, 89.0f, 25.0f, 1.2f, COL_HAIRLINE, 255u);
    draw_aircraft_silhouette(fb, 414.0f, 89.0f, f->heading_deg, 11.8f, m->widebody, COL_WHITE, 255u);
    char hdg_badge[32];
    snprintf(hdg_badge, sizeof(hdg_badge), "%03d°", hdg_i);
    mp_font_draw_aligned(fb, MP_FONT_SM, 376, 121, 76, MP_ALIGN_CENTER, hdg_badge, COL_TEXT_SEC, 255u);

    /* 2. Route Band (no fabricated progress percentage, y=148..214) */
    mp_gfx_hline(fb, 0, 148, MP_LCD_W, COL_HAIRLINE, 255u);
    bool has_route = (m->origin[0] != '\0' && m->dest[0] != '\0');
    const char *orig = has_route ? m->origin : "---";
    const char *dest = has_route ? m->dest : "---";

    mp_font_draw(fb, MP_TYPE_LABEL, 28, 155, orig, has_route ? COL_WHITE : COL_TEXT_DIM, 255u);
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 360, 155, 92, MP_ALIGN_RIGHT,
                         dest, has_route ? COL_WHITE : COL_TEXT_DIM, 255u);

    float track_x0 = 114.0f;
    float track_x1 = 366.0f;
    float track_y = 169.0f;
    float plane_x = 0.5f * (track_x0 + track_x1);

    draw_dashed_line(fb, track_x0, track_y, track_x1, track_y, 5.0f, 5.0f, 1.4f, COL_HAIRLINE, 255u);
    mp_gfx_fill_circle(fb, track_x0, track_y, 3.0f, has_route ? COL_PHOSPHOR : COL_TEXT_DIM, 255u);
    mp_gfx_fill_circle(fb, track_x1, track_y, 3.0f, has_route ? COL_PHOSPHOR : COL_TEXT_DIM, 255u);
    draw_aircraft_silhouette(fb, plane_x, track_y, 90.0f, 10.0f, m->widebody, COL_ACCENT_ORANGE, 255u);

    char route_tag[48];
    const char *live_lbl = (st->snap.state == MP_RADAR_NET_STALE)
        ? (en ? "STALE" : "缓存") : (en ? "LIVE" : "实时");
    if (has_route) {
        snprintf(route_tag, sizeof(route_tag), "%s · %s", live_lbl, ty);
    } else {
        snprintf(route_tag, sizeof(route_tag), "%s · %s", en ? "Route N/A" : "航线未知", ty);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 114, 186, 252, MP_ALIGN_CENTER, route_tag, COL_TEXT_DIM, 255u);

    /* 3. Clean 2x2 Metric Grid separated strictly by 1px hairlines (y=214..362) */
    mp_gfx_hline(fb, 0, 214, MP_LCD_W, COL_HAIRLINE, 255u);
    mp_gfx_hline(fb, 0, 288, MP_LCD_W, COL_HAIRLINE, 255u);
    mp_gfx_hline(fb, 0, 362, MP_LCD_W, COL_HAIRLINE, 255u);
    mp_gfx_vline(fb, 240, 214, 220, COL_HAIRLINE, 255u);

    /* Cell (0,0): Altitude (高度) */
    int fl = ((int32_t)f->alt_ft + 50) / 100;
    int32_t alt_m = (int32_t)(f->alt_ft * 0.3048f + 0.5f);
    char alt_m_num[16], alt_m_str[32], fl_val[32], alt_ft_num[16], alt_ft_str[32];
    fmt_int_comma(alt_m_num, sizeof(alt_m_num), alt_m);
    snprintf(alt_m_str, sizeof(alt_m_str), "%.15sm", alt_m_num);
    snprintf(fl_val, sizeof(fl_val), "FL%03d", fl);
    fmt_int_comma(alt_ft_num, sizeof(alt_ft_num), (int32_t)(f->alt_ft + 0.5f));
    snprintf(alt_ft_str, sizeof(alt_ft_str), "%.15s ft", alt_ft_num);

    mp_font_draw(fb, MP_FONT_SM, 28, 221, en ? "ALT" : "高度", COL_TEXT_SEC, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 110, 221, 116, MP_ALIGN_RIGHT, alt_m_str, COL_TEXT_DIM, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, 28, 249, fl_val, COL_WHITE, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 122, 254, 104, MP_ALIGN_RIGHT, alt_ft_str, COL_TEXT_SEC, 255u);

    /* Cell (0,1): Ground Speed (地速) */
    int spd_kt = (int)(f->speed_kt + 0.5f);
    int spd_kmh = (int)(f->speed_kt * 1.852f + 0.5f);
    char spd_val[32], spd_kmh_s[32];
    snprintf(spd_val, sizeof(spd_val), "%d kt", spd_kt);
    snprintf(spd_kmh_s, sizeof(spd_kmh_s), "%d km/h", spd_kmh);

    mp_font_draw(fb, MP_FONT_SM, 254, 221, en ? "SPD" : "地速", COL_TEXT_SEC, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 340, 221, 112, MP_ALIGN_RIGHT, spd_kmh_s, COL_TEXT_DIM, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, 254, 249, spd_val, COL_WHITE, 255u);

    /* Cell (1,0): Heading (航向) */
    char hdg_val[32];
    snprintf(hdg_val, sizeof(hdg_val), "%03d°", hdg_i);
    mp_font_draw(fb, MP_FONT_SM, 28, 295, en ? "HDG" : "航向", COL_TEXT_SEC, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 140, 295, 86, MP_ALIGN_RIGHT,
                         heading_cardinal(f->heading_deg), COL_PHOSPHOR, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, 28, 323, hdg_val, COL_WHITE, 255u);

    /* Cell (1,1): Vertical Rate (爬升) */
    char vr_val[32];
    const char *vr_tag;
    uint16_t vr_col;
    if (f->vrate_fpm > 80) {
        snprintf(vr_val, sizeof(vr_val), "+%ld fpm", (long)f->vrate_fpm);
        vr_tag = en ? "CLB ↑" : "爬升 ↑";
        vr_col = COL_PHOSPHOR;
    } else if (f->vrate_fpm < -80) {
        snprintf(vr_val, sizeof(vr_val), "%ld fpm", (long)f->vrate_fpm);
        vr_tag = en ? "DES ↓" : "下降 ↓";
        vr_col = COL_DESC_AMBER;
    } else {
        snprintf(vr_val, sizeof(vr_val), "0 fpm");
        vr_tag = en ? "LVL —" : "平飞 —";
        vr_col = COL_WHITE;
    }
    mp_font_draw(fb, MP_FONT_SM, 254, 295, en ? "VERT" : "爬升", COL_TEXT_SEC, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 340, 295, 112, MP_ALIGN_RIGHT, vr_tag, vr_col, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, 254, 323, vr_val, vr_col, 255u);

    /* 4. Action dock stops before the compact tab hit area. */
    uint16_t dot_col = (st->snap.state == MP_RADAR_NET_STALE) ? COL_DESC_AMBER : COL_PHOSPHOR;
    mp_gfx_fill_circle(fb, 32.0f, 385.0f, 3.0f, dot_col, 255u);
    char prov_line[48];
    snprintf(prov_line, sizeof(prov_line), "%s · %s", prov, live_lbl);
    mp_font_draw(fb, MP_FONT_SM, 42, 374, prov_line, COL_TEXT_SEC, 255u);
    char foot_sub[64];
    snprintf(foot_sub, sizeof(foot_sub), "%s · %.24s", cs, d_hdr);
    mp_font_draw(fb, MP_FONT_SM, 28, 401, foot_sub, COL_TEXT_DIM, 255u);

    /* Right half: flat full-bleed #FF4C01 orange Track CTA + bullseye icon */
    mp_gfx_fill_rect(fb, 241, 363, 239, R_NAV_LINE_Y - 363, COL_ACCENT_ORANGE);
    mp_font_draw(fb, MP_FONT_SM, 260, 369, en ? "TARGET" : "目标", COL_ORANGE_INK_SUB, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, 260, 394, en ? "Track" : "雷达追踪", COL_BG_BLACK, 255u);
    mp_gfx_stroke_circle(fb, 442.0f, 398.0f, 11.0f, 1.8f, COL_BG_BLACK, 255u);
    mp_gfx_stroke_circle(fb, 442.0f, 398.0f, 5.5f, 1.4f, COL_BG_BLACK, 255u);
    mp_gfx_fill_circle(fb, 442.0f, 398.0f, 2.0f, COL_BG_BLACK, 255u);

    /* 5. Flat Minimal Bottom Nav Line (y=434..470) */
    draw_flat_bottom_nav(fb, st->tab, en);
}

/* ── App Lifecycle Callbacks ──────────────────────────────────────────────── */
static void radar_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    radar_state_t *st = (radar_state_t *)state;
    memset(st, 0, sizeof(*st));

    uint8_t init_tab = tab;
    if (ctx && init_tab == 0u && ctx->initial_tab <= 2u) {
        init_tab = ctx->initial_tab;
    }
    st->tab = (init_tab <= 2u) ? init_tab : (uint8_t)RADAR_TAB_SCOPE;
    st->range_idx = 1u; /* Default 30NM */
    st->range_nm = 30.0f;
    st->center_idx = 0u; /* IP-located local center by default */
    st->alt_filter = RADAR_ALT_ALL;
    st->sort_by_alt = false;
    st->has_selection = false;
    st->tracking = true;
    st->prev_online = radar_is_online(ctx);

    if (!mp_tz_net_get_geo(&st->geo) || !st->geo.valid) {
        if (st->prev_online) {
            st->last_geo_req_ms = 1u;
            mp_tz_net_request_geo();
        }
    }
    radar_sync_from_net(st);
    radar_request_active(ctx, st, false);
}

static void radar_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    (void)state;
    mp_radar_net_stop();
}

static void radar_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!state) return;
    radar_state_t *st = (radar_state_t *)state;
    if (dt_ms > 50u) dt_ms = 50u;
    if (st->tab == RADAR_TAB_NEARBY)
        mp_flick_tick(&st->flick, &st->nearby_scroll, dt_ms);
    else st->flick.running = false;
    st->elapsed_ms += dt_ms;

    bool online = radar_is_online(ctx);
    mp_geo_t g = {0};
    if (mp_tz_net_get_geo(&g) && g.valid) {
        bool changed = !st->geo.valid ||
                       fabsf(g.lat - st->geo.lat) > 0.05f ||
                       fabsf(g.lon - st->geo.lon) > 0.05f ||
                       strncmp(g.city, st->geo.city, sizeof(g.city)) != 0;
        if (changed) {
            st->geo = g;
            if (!st->user_picked_center || st->center_idx == 0u) {
                st->last_req_ms = st->elapsed_ms;
                radar_request_active(ctx, st, true);
            }
        }
    } else if (online && (st->last_geo_req_ms == 0u || (st->elapsed_ms - st->last_geo_req_ms) >= 60000u)) {
        st->last_geo_req_ms = st->elapsed_ms ? st->elapsed_ms : 1u;
        mp_tz_net_request_geo();
    }

    if (st->pan_fetch_pending && !st->scope_dragging &&
        (int32_t)(st->elapsed_ms - st->pan_fetch_due_ms) >= 0) {
        st->pan_fetch_pending = false;
        st->last_req_ms = st->elapsed_ms;
        radar_request_active(ctx, st, true);
    } else if (online != st->prev_online) {
        st->prev_online = online;
        st->last_req_ms = st->elapsed_ms;
        radar_request_active(ctx, st, false);
    } else if (!st->scope_dragging && (st->elapsed_ms - st->last_req_ms) >= 1000u) {
        st->last_req_ms = st->elapsed_ms;
        radar_request_active(ctx, st, false);
    } else {
        radar_sync_from_net(st);
    }

    /* Honest 1.0x straight-line dead-reckoning between live polls (clamped 45s). */
    uint8_t n = (st->snap.count <= RADAR_MAX_FLIGHTS) ? st->snap.count : (uint8_t)RADAR_MAX_FLIGHTS;
    if (st->snap.state == MP_RADAR_NET_LIVE && n > 0u) {
        float age_s = (float)(st->elapsed_ms - st->snap_local_ms) * 0.001f;
        if (age_s < 0.0f) age_s = 0.0f;
        if (age_s > RADAR_DR_MAX_AGE_S) age_s = RADAR_DR_MAX_AGE_S;
        for (uint8_t i = 0u; i < n; ++i) {
            const mp_radar_flight_t *src = &st->snap.flights[i];
            radar_flight_dyn_t *f = &st->flights[i];
            float hrad = src->heading_deg * RADAR_DEG2RAD_F;
            float step_nm = (src->speed_kt / 3600.0f) * age_s;
            f->east_nm = src->east_nm + mp_sinf(hrad) * step_nm;
            f->north_nm = src->north_nm + mp_cosf(hrad) * step_nm;
            f->heading_deg = src->heading_deg;
            f->speed_kt = src->speed_kt;
            f->alt_ft = (float)src->alt_ft + ((float)src->vrate_fpm / 60.0f) * age_s;
            if (f->alt_ft < 0.0f) f->alt_ft = 0.0f;
            f->vrate_fpm = src->vrate_fpm;
            if ((uint32_t)(st->elapsed_ms - st->trails[i].last_sample_ms) >= 1500u) {
                radar_trail_push(&st->trails[i], f->east_nm, f->north_nm, st->elapsed_ms);
            }
        }
    }
}

static void cycle_locked_flight(mp_ctx_t *ctx, radar_state_t *st)
{
    uint8_t vis[RADAR_MAX_FLIGHTS];
    size_t count = visible_flights_sorted(st, vis);
    if (count == 0u) return;
    size_t cur = 0u;
    for (size_t i = 0; i < count; ++i) {
        if (st->has_selection && vis[i] == st->selected_idx) { cur = i; break; }
    }
    radar_record_selection(st, vis[(cur + 1u) % count]);
    st->tracking = true;
    st->lock_pulse_start_ms = st->elapsed_ms;
    radar_haptic(ctx, MP_HAPTIC_TICK);
}

static void switch_tab(mp_ctx_t *ctx, radar_state_t *st, uint8_t next_tab)
{
    if (next_tab > 2u || next_tab == st->tab) return;
    st->tab = next_tab;
    st->list_dragging = false;
    st->scope_dragging = false;
    st->scope_drag_moved = false;
    radar_haptic(ctx, MP_HAPTIC_TICK);
}

static bool radar_back(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    radar_state_t *st = (radar_state_t *)state;
    if (!st) return false;
    if (st->tab != RADAR_TAB_SCOPE) {
        st->tab = RADAR_TAB_SCOPE;
        st->list_dragging = false;
        st->scope_dragging = false;
        st->scope_drag_moved = false;
        return true;
    }
    return false;
}

static void radar_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    radar_state_t *st = (radar_state_t *)state;

    if (ev->type == MP_INP_DOWN) mp_flick_begin(&st->flick, ev->now_ms);

    /* Two-finger pinch zoom (10..120 NM with 10 NM haptic detent) */
    if (ev->type == MP_INP_PINCH_BEGIN) {
        st->pinching = true;
        st->scope_dragging = false;
        st->scope_drag_moved = false;
        st->list_dragging = false;
        st->pinch_base_nm = radar_active_range_nm(st);
        st->last_zoom_detent = (int16_t)(st->pinch_base_nm / 10.0f + 0.5f);
        return;
    }
    if (ev->type == MP_INP_PINCH_UPDATE && st->pinching) {
        float scale = (ev->scale_q16 > 0u) ? ((float)ev->scale_q16 / 65536.0f) : 1.0f;
        scale = mp_clampf(scale, 0.25f, 4.0f);
        float next_nm = mp_clampf(st->pinch_base_nm / scale, RADAR_RANGE_MIN_NM, RADAR_RANGE_MAX_NM);
        st->range_nm = next_nm;
        st->range_idx = (next_nm <= 22.0f) ? 0u : ((next_nm <= 45.0f) ? 1u : ((next_nm <= 90.0f) ? 2u : 3u));
        int16_t det = (int16_t)(next_nm / 10.0f + 0.5f);
        if (det != st->last_zoom_detent) {
            st->last_zoom_detent = det;
            radar_haptic(ctx, MP_HAPTIC_SOFT);
        }
        return;
    }
    if (ev->type == MP_INP_PINCH_END) {
        st->pinching = false;
        ensure_selected_visible(st);
        if (st->range_nm > 62.0f) {
            st->pan_fetch_pending = true;
            st->pan_fetch_due_ms = st->elapsed_ms + 250u;
        }
        return;
    }
    if (ev->type == MP_INP_CANCEL) {
        st->pinching = false;
        st->scope_dragging = false;
        st->scope_drag_moved = false;
        st->list_dragging = false;
        return;
    }

    if (ev->type == MP_INP_IMU_SHAKE) {
        st->tracking = true;
        st->lock_pulse_start_ms = st->elapsed_ms;
        radar_haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK) {
        cycle_locked_flight(ctx, st);
        return;
    }

    /* Single-finger scope pan on Tab 0 */
    if (st->tab == RADAR_TAB_SCOPE) {
        if (ev->type == MP_INP_DOWN) {
            st->scope_dragging = false;
            st->scope_drag_moved = false;
            bool on_alt = (ev->x < 104 && ev->y >= 50 && ev->y < 86);
            bool on_recenter = (st->panned && ev->x >= 370 && ev->y >= 332 && ev->y < R_STRIP_LINE_Y);
            if (ev->y >= 54 && ev->y < R_STRIP_LINE_Y && !on_alt && !on_recenter) {
                st->scope_dragging = true;
                st->drag_sx = st->drag_lx = ev->x;
                st->drag_sy = st->drag_ly = ev->y;
            }
            return;
        }
        if (ev->type == MP_INP_MOVE && st->scope_dragging) {
            int step_dx = (int)ev->x - (int)st->drag_lx;
            int step_dy = (int)ev->y - (int)st->drag_ly;
            st->drag_lx = ev->x;
            st->drag_ly = ev->y;
            int tot_dx = (int)ev->x - (int)st->drag_sx;
            int tot_dy = (int)ev->y - (int)st->drag_sy;
            if (!st->scope_drag_moved && (tot_dx * tot_dx + tot_dy * tot_dy > 64)) {
                if (!st->panned) {
                    float hlat = k_centers[0].lat, hlon = k_centers[0].lon;
                    (void)radar_home_center_info(st, false, NULL, &hlat, &hlon);
                    st->pan_lat = hlat;
                    st->pan_lon = hlon;
                }
                st->panned = true;
                st->scope_drag_moved = true;
            }
            if (st->scope_drag_moved && (step_dx != 0 || step_dy != 0)) {
                float nm_per_px = radar_active_range_nm(st) / (float)RADAR_R;
                float d_east_nm = -(float)step_dx * nm_per_px;
                float d_north_nm = (float)step_dy * nm_per_px;
                st->pan_lat = mp_clampf(st->pan_lat + d_north_nm / 60.0f, -80.0f, 80.0f);
                float cos_lat = mp_cosf(st->pan_lat * RADAR_DEG2RAD_F);
                if (cos_lat < 0.15f) cos_lat = 0.15f;
                st->pan_lon += d_east_nm / (60.0f * cos_lat);
                if (st->pan_lon > 180.0f) st->pan_lon -= 360.0f;
                if (st->pan_lon < -180.0f) st->pan_lon += 360.0f;

                /* Shift active flights & breadcrumbs immediately under finger */
                uint8_t n = (st->snap.count <= RADAR_MAX_FLIGHTS) ? st->snap.count : (uint8_t)RADAR_MAX_FLIGHTS;
                for (uint8_t i = 0u; i < n; ++i) {
                    st->flights[i].east_nm -= d_east_nm;
                    st->flights[i].north_nm -= d_north_nm;
                    st->snap.flights[i].east_nm -= d_east_nm;
                    st->snap.flights[i].north_nm -= d_north_nm;
                    uint8_t tc = (st->trails[i].count <= RADAR_TRAIL_LEN) ? st->trails[i].count : (uint8_t)RADAR_TRAIL_LEN;
                    for (uint8_t k = 0u; k < tc; ++k) {
                        uint8_t slot = (uint8_t)((st->trails[i].head + RADAR_TRAIL_LEN - tc + k) % RADAR_TRAIL_LEN);
                        st->trails[i].east_nm[slot] -= d_east_nm;
                        st->trails[i].north_nm[slot] -= d_north_nm;
                    }
                }
            }
            return;
        }
        if (ev->type == MP_INP_UP && st->scope_dragging) {
            st->scope_dragging = false;
            if (st->scope_drag_moved) {
                st->pan_fetch_pending = true;
                st->pan_fetch_due_ms = st->elapsed_ms + RADAR_PAN_DEBOUNCE_MS;
            }
            return;
        }
    }

    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        if (ev->type == MP_INP_SWIPE_LEFT && st->scope_drag_moved) {
            st->scope_drag_moved = false;
            return;
        }
        if (st->tab < 2u) switch_tab(ctx, st, (uint8_t)(st->tab + 1u));
        return;
    }
    if (ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_INTERACT_LEFT) {
        if (ev->type == MP_INP_SWIPE_RIGHT && st->scope_drag_moved) {
            st->scope_drag_moved = false;
            return;
        }
        if (st->tab > 0u) switch_tab(ctx, st, (uint8_t)(st->tab - 1u));
        return;
    }
    if ((ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN) &&
        st->tab == RADAR_TAB_SCOPE && st->scope_drag_moved) {
        st->scope_drag_moved = false;
        return;
    }

    /* Smooth vertical scroll in NEARBY table */
    if (st->tab == RADAR_TAB_NEARBY) {
        uint8_t vis[RADAR_MAX_FLIGHTS];
        size_t count = visible_flights_sorted(st, vis);
        int total_h = (int)count * R_NEARBY_ROW_H;
        int max_scroll = total_h > R_NEARBY_VIEW_H ? (total_h - R_NEARBY_VIEW_H) : 0;

        if (ev->type == MP_INP_DOWN && ev->y >= R_NEARBY_Y0 && ev->y < R_NAV_LINE_Y) {
            st->list_dragging = true;
            return;
        }
        if (ev->type == MP_INP_MOVE && st->list_dragging) {
            mp_flick_move(&st->flick, &st->nearby_scroll, st->nearby_scroll - ev->dy, max_scroll, ev->now_ms);
            return;
        }
        if (ev->type == MP_INP_UP) {
            st->list_dragging = false;
            return;
        }
        if (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN) {
            mp_flick_release(&st->flick, ev->now_ms);
            return;
        }
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (st->scope_drag_moved) {
        st->scope_drag_moved = false;
        return;
    }

    /* Top-left Back chevron -> return to Scope or Home */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (st->tab != RADAR_TAB_SCOPE) {
            switch_tab(ctx, st, RADAR_TAB_SCOPE);
        } else if (ctx->go_home) {
            ctx->go_home(ctx);
        }
        return;
    }

    /* Flat bottom 3-tab nav line */
    int hit_tab = mp_compact_tab_at(ev->x, ev->y, 3);
    if (hit_tab >= 0) {
        switch_tab(ctx, st, (uint8_t)hit_tab);
        return;
    }

    if (st->tab == RADAR_TAB_SCOPE) {
        /* Top-left title -> cycle radar center (Local / presets) */
        if (ev->x >= 72 && ev->x < 288 && ev->y < 54) {
            radar_cycle_center(ctx, st);
            return;
        }

        /* Top-right range text (30NM) -> cycle 15NM / 30NM / 60NM / 120NM */
        if (ev->x >= 388 && ev->y < 54) {
            st->range_idx = (uint8_t)((st->range_idx + 1u) % 4u);
            st->range_nm = (float)k_ranges_nm[st->range_idx];
            st->nearby_scroll = 0;
            ensure_selected_visible(st);
            if (st->range_nm > 62.0f) {
                radar_request_active(ctx, st, true);
            }
            radar_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* Top-right nearby count indicator (附近 09) -> jump to NEARBY */
        if (ev->x >= 292 && ev->x < 388 && ev->y < 54) {
            switch_tab(ctx, st, RADAR_TAB_NEARBY);
            return;
        }

        /* Compact Altitude Filter pill (top-left flank: ALL | 巡航 | 起降) */
        if (ev->x < 104 && ev->y >= 50 && ev->y < 86) {
            st->alt_filter = (uint8_t)((st->alt_filter + 1u) % 3u);
            st->nearby_scroll = 0;
            ensure_selected_visible(st);
            radar_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* Compact Recenter button when panned off home */
        if (st->panned && ev->x >= 370 && ev->y >= 332 && ev->y < R_STRIP_LINE_Y) {
            radar_recenter_home(ctx, st);
            return;
        }

        /* Bottom telemetry strip (y=380..433) -> open DETAIL or retry when empty */
        if (ev->y >= R_STRIP_LINE_Y && ev->y < R_NAV_LINE_Y) {
            if (st->has_selection && st->selected_idx < st->snap.count) {
                switch_tab(ctx, st, RADAR_TAB_DETAIL);
            } else {
                if (st->center_idx == 0u && !st->geo.valid && radar_is_online(ctx)) {
                    st->last_geo_req_ms = st->elapsed_ms ? st->elapsed_ms : 1u;
                    mp_tz_net_request_geo();
                }
                st->last_req_ms = st->elapsed_ms;
                radar_request_active(ctx, st, true);
                radar_haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }

        /* Tap aircraft on radar scope to lock; tap selected aircraft again -> Detail jump */
        if (ev->y >= 54 && ev->y < R_STRIP_LINE_Y) {
            uint8_t vis[RADAR_MAX_FLIGHTS];
            size_t count = visible_flights_sorted(st, vis);
            int best_idx = -1;
            float best_d2 = 42.0f * 42.0f;
            for (size_t i = 0; i < count; ++i) {
                float sx = 0.0f, sy = 0.0f;
                flight_to_screen(st, &st->flights[vis[i]], &sx, &sy);
                float dx = (float)ev->x - sx;
                float dy = (float)ev->y - sy;
                float d2 = dx * dx + dy * dy;
                if (d2 <= best_d2) {
                    best_d2 = d2;
                    best_idx = (int)vis[i];
                }
            }
            if (best_idx >= 0) {
                if (st->has_selection && (uint8_t)best_idx == st->selected_idx) {
                    st->tab = RADAR_TAB_DETAIL;
                    radar_haptic(ctx, MP_HAPTIC_CLICK);
                } else {
                    radar_record_selection(st, (uint8_t)best_idx);
                    st->tracking = true;
                    st->lock_pulse_start_ms = st->elapsed_ms;
                    radar_haptic(ctx, MP_HAPTIC_TICK);
                }
            }
        }
    } else if (st->tab == RADAR_TAB_NEARBY) {
        /* Top-right plain-text Sort toggle (按距离 / 按高度) */
        if (ev->x >= 320 && ev->y < 54) {
            st->sort_by_alt = !st->sort_by_alt;
            st->nearby_scroll = 0;
            radar_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* Tap any flight row -> lock and open DETAIL */
        if (ev->y >= R_NEARBY_Y0 && ev->y < R_NAV_LINE_Y) {
            uint8_t vis[RADAR_MAX_FLIGHTS];
            size_t count = visible_flights_sorted(st, vis);
            int total_h = (int)count * R_NEARBY_ROW_H;
            int max_scroll = total_h > R_NEARBY_VIEW_H ? (total_h - R_NEARBY_VIEW_H) : 0;
            int scroll = mp_clampi((int)st->nearby_scroll, 0, max_scroll);
            st->nearby_scroll = (int16_t)scroll;
            int rel_y = ev->y - R_NEARBY_Y0 + scroll;
            if (rel_y >= 0) {
                size_t row = (size_t)(rel_y / R_NEARBY_ROW_H);
                if (row < count) {
                    radar_record_selection(st, vis[row]);
                    st->tracking = true;
                    st->lock_pulse_start_ms = st->elapsed_ms;
                    st->tab = RADAR_TAB_DETAIL;
                    radar_haptic(ctx, MP_HAPTIC_TICK);
                }
            }
        }
    } else {
        /* Tab 2 DETAIL: Flat bottom Track CTA -> return to RADAR locked on flight */
        if (ev->y >= 362 && ev->y < R_NAV_LINE_Y &&
            st->has_selection && st->selected_idx < st->snap.count) {
            uint8_t sel_idx = st->selected_idx;
            radar_record_selection(st, sel_idx);
            st->tracking = true;
            st->lock_pulse_start_ms = st->elapsed_ms;
            float d = flight_dist_nm(&st->flights[sel_idx]);
            if (d > radar_active_range_nm(st)) {
                st->range_nm = mp_clampf(d + 5.0f, RADAR_RANGE_MIN_NM, RADAR_RANGE_MAX_NM);
                st->range_idx = (st->range_nm <= 30.0f) ? 1u : ((st->range_nm <= 60.0f) ? 2u : 3u);
            }
            st->tab = RADAR_TAB_SCOPE;
            radar_haptic(ctx, MP_HAPTIC_CLICK);
        }
    }
}

static void radar_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!state || !fb || !fb->pixels) return;
    const radar_state_t *st = (const radar_state_t *)state;
    bool en = ctx ? ctx->lang_en : false;

    if (st->tab == RADAR_TAB_NEARBY) {
        render_tab_nearby(fb, st, en);
    } else if (st->tab == RADAR_TAB_DETAIL) {
        render_tab_detail(fb, st, en);
    } else {
        render_tab_radar(fb, st, en);
    }
}

const mp_app_desc_t mp_app_silk = {
    .id = MP_APP_SILK,
    .slug = "radar",
    .name_zh = "航班雷达",
    .name_en = "Radar",
    .icon = MP_ICO_SILK,
    .page = 4,
    .slot = 1,
    .flags = MP_APP_FLAG_PINCH,
    .state_size = sizeof(radar_state_t),
    .on_enter = radar_enter,
    .on_exit = radar_exit,
    .on_input = radar_input,
    .on_tick = radar_tick,
    .on_render = radar_render,
    .on_back = radar_back,
};
