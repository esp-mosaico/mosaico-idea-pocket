// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 6: 信号雷达 (Signal Radar — Wi-Fi / BLE 频谱信标雷达).
 *
 * Tactical emerald-phosphor Signal Radar x 2.4GHz RF Spectrum Analyzer
 * for Mosaico Pocket (480x480 RGB565 AMOLED with R60 rounded corners):
 *  - Tab 0 (雷达):  Obsidian-emerald #020906 canvas, hero 360-deg polar Signal
 *                   Radar (cx=240, cy=188, R=126) with rotating BMM150 compass
 *                   grid & cardinal markers, sweeping #83EC9F phosphor cone +
 *                   target echo pings, 7 multi-star RF Signal Beacon targets
 *                   (Wi-Fi APs & BLE Beacons), BMI270 tilt walk + drag aim,
 *                   live Geiger haptic/sonar acceleration, hairline-framed
 *                   target telemetry strip (y=322..386), 7-star beacon progress
 *                   strip + 捕获 CTA (y=392..424), 2-stage capture burst, and
 *                   "七星信标齐聚 · 频谱共振" animated celebration overlay.
 *  - Tab 1 (频谱):  Full-width 2.4GHz CH 1-13 RF spectrum analyzer with
 *                   overlapping Gaussian channel domes, live noise floor,
 *                   peak-hold trace, CH 1/6/11 congestion inspector, and
 *                   cleanest-channel recommendation (推荐信道).
 *  - Tab 2 (档案):  Scrollable flat hairline Signal Dossier for all 7 Wi-Fi/BLE
 *                   nodes with star orb badges, channel, distance, and RSSI
 *                   bars; tapping any row locks it and jumps to the radar.
 */
#include "mp_flick.h"
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_transfer_ble.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Tactical Signal Radar Palette (Obsidian-Emerald x Beacon Amber Gold)       */
/* -------------------------------------------------------------------------- */
#define SH_C_BG             mp_rgb565(0x020906u) /* obsidian-emerald canvas */
#define SH_C_SCOPE_OUT      mp_rgb565(0x04180Du) /* outer radar scope tint */
#define SH_C_SCOPE_MID      mp_rgb565(0x062313u) /* mid radar phosphor glow */
#define SH_C_SCOPE_IN       mp_rgb565(0x082F19u) /* center phosphor halo */
#define SH_C_PANEL          mp_rgb565(0x05140Cu) /* telemetry strip fill */
#define SH_C_ROW_SEL        mp_rgb565(0x0A2215u) /* selected dossier row */
#define SH_C_GRID           mp_rgb565(0x0E2E1Cu) /* subtle tactical grid */
#define SH_C_RING_DIM       mp_rgb565(0x183424u) /* inner hairline / rings */
#define SH_C_RING_MID       mp_rgb565(0x284D37u) /* mid range ring */
#define SH_C_RING_OUT       mp_rgb565(0x31523Bu) /* outer radar bezel */
#define SH_C_RING_HI        mp_rgb565(0x4A7E5Eu) /* bright bezel rim */
#define SH_C_HAIRLINE       mp_rgb565(0x1E3A29u) /* crisp 1px separator */

#define SH_C_PHOSPHOR       mp_rgb565(0x83EC9Fu) /* primary phosphor green */
#define SH_C_PHOSPHOR_SOFT  mp_rgb565(0x52B870u) /* muted phosphor green */
#define SH_C_INK            mp_rgb565(0xDDF6CEu) /* primary phosphor ink */
#define SH_C_TEXT_SEC       mp_rgb565(0x8CAE8Bu) /* secondary tactical ink */
#define SH_C_TEXT_DIM       mp_rgb565(0x56745Au) /* quiet metadata ink */

#define SH_C_GOLD           mp_rgb565(0xFFE593u) /* beacon bright gold */
#define SH_C_GOLD_MID       mp_rgb565(0xF5CC62u) /* beacon amber-gold */
#define SH_C_ORB_CORE       mp_rgb565(0xFFDA60u) /* glossy orb upper body */
#define SH_C_ORB_BODY       mp_rgb565(0xF5A824u) /* glossy orb mid body */
#define SH_C_ORB_RIM        mp_rgb565(0xD86C0Au) /* glossy orb warm rim */
#define SH_C_ORB_SPEC       mp_rgb565(0xFFF7C8u) /* specular highlight */
#define SH_C_STAR_RED       mp_rgb565(0xB53413u) /* crimson beacon star */
#define SH_C_ARROW          mp_rgb565(0xF46A49u) /* center player arrowhead */
#define SH_C_DARK_INK       mp_rgb565(0x082212u) /* text on gold CTA */

#define SH_C_SPEC_TEAL      mp_rgb565(0x5EDAC8u) /* spectrum secondary dome */
#define SH_C_SPEC_CORAL     mp_rgb565(0xF2A365u) /* spectrum crowded dome */
#define SH_C_SPEC_FLOOR     mp_rgb565(0x0D2C1Bu) /* spectrum noise fill */

/* -------------------------------------------------------------------------- */
/* Constants & Strict Non-Overlapping Layout Geometry (480x480, R60-safe)     */
/* -------------------------------------------------------------------------- */
#define SH_NODE_MAX         16u
#define SH_ORB_SLOTS        7u
#define SH_SCAN_INTERVAL_MS 6000u
#define SH_MODE_WIFI        0u
#define SH_MODE_BLE         1u

#define SH_TAB_RADAR        0u
#define SH_TAB_SPECTRUM     1u
#define SH_TAB_DOSSIER      2u

#define SH_RADAR_CX         240
#define SH_RADAR_CY         188
#define SH_RADAR_R          126
#define SH_RADAR_R1         42
#define SH_RADAR_R2         84

#define SH_HDR_LINE_Y       48
#define SH_STRIP_Y          322
#define SH_STRIP_H          64  /* y = 322..386 */
#define SH_ORBS_Y           392
#define SH_ORBS_H           32  /* y = 392..424 */
#define SH_ORBS_CY          408
#define SH_NAV_Y            MP_COMPACT_TAB_TOP

/* Spectrum graph area (Tab 1) */
#define SH_SPEC_X0          48
#define SH_SPEC_Y0          66
#define SH_SPEC_W           408 /* x = 48..456 */
#define SH_SPEC_H           204 /* y = 66..270 */
#define SH_SPEC_BINS        102 /* 4px per bin across 408px */

/* Dossier list area (Tab 2) */
#define SH_LIST_Y0          50
#define SH_LIST_ROW_H       66
#define SH_LIST_VIEW_H      (SH_NAV_Y - SH_LIST_Y0)

#define SH_SWEEP_PERIOD_MS  3600u
#define SH_CAPTURE_DUR_MS   1100u

#define SH_PI_F             3.14159265f
#define SH_TWO_PI_F         6.28318531f
#define SH_DEG2RAD_F        (SH_PI_F / 180.0f)
#define SH_RAD2DEG_F        (180.0f / SH_PI_F)
#define SH_SWEEP_TRAIL_RAD  (42.0f * SH_DEG2RAD_F)

/* Zoom presets: 0=25m wide, 1=12m normal, 2=4m close-hunt (continuous pinch 4..25m) */
#define SH_RANGE_MIN_M      4.0f
#define SH_RANGE_MAX_M      25.0f
#define SH_RSSI_HIST_LEN    32u

static const float k_zoom_max_m[3] = {25.0f, 12.0f, 4.0f};

typedef struct {
    float rssi_ema;     /* EMA-smoothed measured RSSI (dBm) */
    float rssi_raw;     /* last measured RSSI (dBm) */
    float dist_m;       /* log-distance path-loss estimate (meters) */
    float bearing_deg;  /* deterministic hashed bearing (single antenna has no AoA) */
    float echo_t;       /* 1.0 -> 0.0 radar sweep echo afterglow */
    float prev_rel_rad; /* previous sweep delta for crossing detection */
} sh_node_dyn_t;

typedef struct {
    mp_wifi_ap_rich_t ap;
    bool is_ble;
    uint8_t addr_type;  /* 0 = public, 1 = random (BLE) */
    bool connectable;   /* ADV_IND / DIR_IND (BLE) */
    char key[20];       /* BSSID/MAC hex or truncated SSID for stable identity */
    char mac_suf[8];    /* ":AA:BB" when has_bssid, else empty */
    uint8_t stars;      /* 1..7 deterministic orb badge */
    float phase_seed;
    sh_node_dyn_t dyn;
} sh_real_node_t;

typedef struct {
    uint8_t tab;             /* 0=雷达, 1=频谱, 2=档案 */
    uint8_t mode;            /* 0=Wi-Fi, 1=BLE */
    uint8_t zoom_idx;        /* 0=25m, 1=12m, 2=4m */
    float range_m;           /* continuous pinch zoom range 4..25m */
    bool pinching;
    float pinch_base_m;
    int16_t last_zoom_detent;
    uint8_t count;           /* 0..SH_NODE_MAX real Wi-Fi APs */
    uint8_t selected_idx;    /* 0..count-1 when has_selection */
    bool has_selection;
    char selected_key[20];
    /* 32-sample RSSI approach sparkline ring for locked target */
    int8_t rssi_hist[SH_RSSI_HIST_LEN];
    uint8_t rssi_hist_head;
    uint8_t rssi_hist_count;
    uint32_t rssi_hist_ms;
    char rssi_hist_key[20];
    uint8_t collected_count; /* 0..SH_ORB_SLOTS captured unique APs */
    char collected_keys[SH_ORB_SLOTS][20];
    uint8_t inspect_ch;      /* 1..13 highlighted channel on spectrum tab */
    bool north_up;           /* false=Heading-Up (rotating), true=North-Up */
    bool scan_requested;
    bool has_scan_result;
    bool ble_active;
    uint32_t scan_seq;
    uint32_t last_scan_req_ms;
    uint32_t last_ble_poll_ms;

    /* Live compass heading & radar sweep */
    float heading_deg;       /* smoothed active heading */
    float drag_hdg_offset;   /* manual radar drag rotation offset */
    float sweep_rad;         /* current radar sweep angle [0, 2pi) */
    uint32_t elapsed_ms;
    uint32_t tab_switch_until;

    /* Geiger proximity feedback */
    uint32_t geiger_accum_ms;
    float geiger_flash;      /* 1.0 -> 0.0 visual pulse */
    uint32_t lock_pulse_ms;

    /* Touch gestures */
    bool radar_dragging;
    bool drag_moved;
    float drag_prev_ang;
    mp_flick_t flick;
    int16_t list_scroll;
    bool list_dragging;

    /* 2-stage Signal Beacon capture burst animation */
    bool cap_active;
    uint32_t cap_ms;
    uint8_t cap_star;        /* 1..7 target orb slot */
    uint8_t cap_node_idx;
    float cap_from_x;
    float cap_from_y;
    bool cap_landed;

    /* 7-Star Signal Resonance celebration overlay */
    bool resonance_active;
    uint32_t resonance_ms;

    /* Live scanned Wi-Fi AP nodes (sorted by RSSI desc) */
    sh_real_node_t nodes[SH_NODE_MAX];

    /* Spectrum analyzer peak-hold bins (dBm, -95..-28) */
    float spec_peak[SH_SPEC_BINS];
    bool spec_peak_init;
} signal_state_t;

_Static_assert(sizeof(signal_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "signal_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* -------------------------------------------------------------------------- */
/* Pure Single-Precision Float Math & Formatting Helpers (Zero Double/libm)   */
/* -------------------------------------------------------------------------- */
static inline float sh_absf(float v) { return (v < 0.0f) ? -v : v; }
static inline float sh_minf(float a, float b) { return (a < b) ? a : b; }
static inline float sh_maxf(float a, float b) { return (a > b) ? a : b; }

static inline bool sh_is_finite(float x)
{
    uint32_t bits = 0u;
    memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static float sh_norm_deg(float d)
{
    if (!sh_is_finite(d)) return 0.0f;
    float r = fmodf(d, 360.0f);
    if (r < 0.0f) r += 360.0f;
    if (r >= 360.0f) r -= 360.0f;
    return r;
}

static float sh_wrap_signed_180(float d)
{
    if (!sh_is_finite(d)) return 0.0f;
    float r = fmodf(d + 180.0f, 360.0f);
    if (r < 0.0f) r += 360.0f;
    return r - 180.0f;
}

static float sh_norm_rad(float a)
{
    if (!sh_is_finite(a)) return 0.0f;
    float r = fmodf(a, SH_TWO_PI_F);
    if (r < 0.0f) r += SH_TWO_PI_F;
    if (r >= SH_TWO_PI_F) r -= SH_TWO_PI_F;
    return r;
}

static float sh_smoothstep(float v)
{
    float t = mp_clampf(v, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* Pure float Gaussian bell exp(-u^2) rational approximation (zero libm expf). */
static float sh_gaussf(float u)
{
    float u2 = u * u;
    if (u2 >= 9.0f) return 0.0f;
    float d = 1.0f + u2 * (1.0f + u2 * (0.5f + u2 * 0.166667f));
    return 1.0f / d;
}

/* Fast integer tenths distance formatter ("2.1m", zero %f, VRP-proven range). */
static void sh_fmt_dist_m(char *buf, size_t cap, float dist_m)
{
    float clamped = mp_clampf(dist_m, 0.4f, 99.9f);
    int32_t dm10 = (int32_t)(clamped * 10.0f + 0.5f);
    if (dm10 < 4) dm10 = 4;
    if (dm10 > 999) dm10 = 999;
    snprintf(buf, cap, "%u.%um", (unsigned)(dm10 / 10), (unsigned)(dm10 % 10));
}

static uint32_t sh_fnv1a(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (size_t i = 0u; i < len; ++i) {
        h ^= (uint32_t)p[i];
        h *= 16777619u;
    }
    return h;
}

static uint8_t sh_active_count(const signal_state_t *st)
{
    return (st->count <= SH_NODE_MAX) ? st->count : (uint8_t)SH_NODE_MAX;
}

static const char *sh_node_name(const sh_real_node_t *rn, bool en)
{
    if (rn->ap.ssid[0] != '\0') return rn->ap.ssid;
    if (rn->is_ble) return en ? "BLE Device" : "未命名 BLE";
    return en ? "<Hidden>" : "<隐藏网络>";
}

static uint8_t sh_collected_count(const signal_state_t *st)
{
    return (st->collected_count <= SH_ORB_SLOTS) ? st->collected_count : (uint8_t)SH_ORB_SLOTS;
}

static int sh_collected_slot(const signal_state_t *st, const char *key)
{
    if (!key || !key[0]) return -1;
    uint8_t n = sh_collected_count(st);
    for (uint8_t i = 0u; i < n; ++i) {
        if (strcmp(st->collected_keys[i], key) == 0) return (int)i;
    }
    return -1;
}

static bool sh_is_collected(const signal_state_t *st, uint8_t idx)
{
    if (idx >= sh_active_count(st)) return false;
    return sh_collected_slot(st, st->nodes[idx].key) >= 0;
}

static float sh_active_range_m(const signal_state_t *st)
{
    if (st->range_m >= SH_RANGE_MIN_M && st->range_m <= SH_RANGE_MAX_M) {
        return st->range_m;
    }
    return k_zoom_max_m[st->zoom_idx % 3u];
}

static void sh_rssi_hist_push(signal_state_t *st, float rssi_dbm)
{
    int8_t sample = (int8_t)mp_clampi((int)(rssi_dbm + (rssi_dbm >= 0.0f ? 0.5f : -0.5f)), -100, -20);
    st->rssi_hist[st->rssi_hist_head] = sample;
    st->rssi_hist_head = (uint8_t)((st->rssi_hist_head + 1u) % SH_RSSI_HIST_LEN);
    if (st->rssi_hist_count < SH_RSSI_HIST_LEN) st->rssi_hist_count++;
    st->rssi_hist_ms = st->elapsed_ms;
}

static int sh_rssi_trend_dir(const signal_state_t *st)
{
    if (st->rssi_hist_count < 4u) return 0;
    uint8_t n = (st->rssi_hist_count <= SH_RSSI_HIST_LEN) ? st->rssi_hist_count : (uint8_t)SH_RSSI_HIST_LEN;
    uint8_t start = (uint8_t)((st->rssi_hist_head + SH_RSSI_HIST_LEN - n) % SH_RSSI_HIST_LEN);
    uint8_t win = (n >= 8u) ? 4u : (uint8_t)(n / 2u);
    int sum_old = 0, sum_new = 0;
    for (uint8_t i = 0u; i < win; ++i) {
        sum_old += (int)st->rssi_hist[(start + i) % SH_RSSI_HIST_LEN];
        sum_new += (int)st->rssi_hist[(start + n - win + i) % SH_RSSI_HIST_LEN];
    }
    float diff = (float)(sum_new - sum_old) / (float)win;
    if (diff >= 2.0f) return 1;   /* ↑ 靠近 */
    if (diff <= -2.0f) return -1; /* ↓ 远离 */
    return 0;
}

static int sh_strongest_ap_on_ch(const signal_state_t *st, uint8_t ch)
{
    uint8_t cnt = sh_active_count(st);
    int best_exact = -1;
    float best_exact_rssi = -999.0f;
    int best_ov = -1;
    float best_ov_rssi = -999.0f;
    for (uint8_t i = 0u; i < cnt; ++i) {
        uint8_t ach = st->nodes[i].ap.channel;
        if (ach < 1u || ach > 13u) continue;
        float r = st->nodes[i].dyn.rssi_ema;
        if (ach == ch) {
            if (best_exact < 0 || r > best_exact_rssi) {
                best_exact = (int)i;
                best_exact_rssi = r;
            }
        } else {
            int diff = (int)ach - (int)ch;
            if (diff < 0) diff = -diff;
            if (diff <= 2 && (best_ov < 0 || r > best_ov_rssi)) {
                best_ov = (int)i;
                best_ov_rssi = r;
            }
        }
    }
    return (best_exact >= 0) ? best_exact : best_ov;
}

static void sh_select_node(signal_state_t *st, uint8_t idx)
{
    uint8_t cnt = sh_active_count(st);
    if (idx < cnt) {
        bool changed = (strcmp(st->rssi_hist_key, st->nodes[idx].key) != 0);
        st->selected_idx = idx;
        st->has_selection = true;
        memcpy(st->selected_key, st->nodes[idx].key, sizeof(st->selected_key) - 1u);
        st->selected_key[sizeof(st->selected_key) - 1u] = '\0';
        if (changed) {
            st->rssi_hist_count = 0u;
            st->rssi_hist_head = 0u;
            memcpy(st->rssi_hist_key, st->selected_key, sizeof(st->rssi_hist_key));
            sh_rssi_hist_push(st, st->nodes[idx].dyn.rssi_ema);
        }
    } else {
        st->selected_idx = 0u;
        st->has_selection = false;
        st->selected_key[0] = '\0';
        st->rssi_hist_count = 0u;
        st->rssi_hist_head = 0u;
        st->rssi_hist_key[0] = '\0';
    }
}

static float sh_rssi_to_dist_m(float rssi_dbm)
{
    float d = powf(10.0f, (-40.0f - rssi_dbm) * (1.0f / 28.0f));
    return mp_clampf(d, 0.5f, 50.0f);
}

static void sh_request_scan(mp_ctx_t *ctx, signal_state_t *st)
{
    st->last_scan_req_ms = st->elapsed_ms ? st->elapsed_ms : 1u;
    st->scan_requested = true;
    if (st->mode == SH_MODE_BLE) {
        st->last_ble_poll_ms = 0u;
        st->ble_active = mp_ble_scan_start();
    } else if (ctx && ctx->wifi_scan_start) {
        ctx->wifi_scan_start(ctx);
    }
}

static void sh_poll_ble_scan(signal_state_t *st)
{
    mp_ble_peer_t peers[SH_NODE_MAX];
    uint32_t seq = st->scan_seq;
    bool active = false;
    size_t n = mp_ble_scan_copy(peers, SH_NODE_MAX, &seq, &active);
    st->ble_active = active;
    if (n > SH_NODE_MAX) n = SH_NODE_MAX;
    bool periodic = (st->last_ble_poll_ms == 0u) ||
                    ((st->elapsed_ms - st->last_ble_poll_ms) >= 2000u);
    if (seq == st->scan_seq && !(n > 0u && !st->has_scan_result) && !periodic) return;
    st->last_ble_poll_ms = st->elapsed_ms ? st->elapsed_ms : 1u;
    if (seq == st->scan_seq && n == 0u && st->count == 0u) return;

    char old_keys[SH_NODE_MAX][20];
    float old_ema[SH_NODE_MAX];
    float old_echo[SH_NODE_MAX];
    float old_rel[SH_NODE_MAX];
    uint8_t old_n = (st->count <= SH_NODE_MAX) ? st->count : (uint8_t)SH_NODE_MAX;
    for (uint8_t i = 0u; i < old_n; ++i) {
        memcpy(old_keys[i], st->nodes[i].key, sizeof(old_keys[i]));
        old_ema[i] = st->nodes[i].dyn.rssi_ema;
        old_echo[i] = st->nodes[i].dyn.echo_t;
        old_rel[i] = st->nodes[i].dyn.prev_rel_rad;
    }

    st->scan_seq = seq;
    if (n > 0u || seq != 0u) st->has_scan_result = true;
    st->count = (uint8_t)n;
    for (size_t i = 0u; i < n; ++i) {
        sh_real_node_t *rn = &st->nodes[i];
        memset(rn, 0, sizeof(*rn));
        rn->is_ble = true;
        rn->addr_type = peers[i].addr_type;
        rn->connectable = peers[i].connectable;
        memcpy(rn->ap.ssid, peers[i].name, sizeof(rn->ap.ssid));
        rn->ap.ssid[32] = '\0';
        memcpy(rn->ap.bssid, peers[i].addr, 6u);
        rn->ap.has_bssid = true;
        rn->ap.rssi = peers[i].rssi;
        snprintf(rn->key, sizeof(rn->key), "B%u:%02X%02X%02X%02X%02X%02X",
                 (unsigned)(peers[i].addr_type & 1u),
                 peers[i].addr[0], peers[i].addr[1], peers[i].addr[2],
                 peers[i].addr[3], peers[i].addr[4], peers[i].addr[5]);
        snprintf(rn->mac_suf, sizeof(rn->mac_suf), ":%02X:%02X",
                 peers[i].addr[4], peers[i].addr[5]);
        uint32_t h = sh_fnv1a(peers[i].addr, 6u) ^ ((uint32_t)(peers[i].addr_type & 1u) * 0x9E3779B9u);
        rn->stars = (uint8_t)(1u + (h % SH_ORB_SLOTS));
        rn->phase_seed = (float)(h & 0x3FFu) * 0.0061f;
        float raw = mp_clampf((float)peers[i].rssi, -100.0f, -20.0f);
        rn->dyn.rssi_raw = raw;
        rn->dyn.rssi_ema = raw;
        rn->dyn.bearing_deg = (float)(h % 3600u) * 0.1f;
        rn->dyn.dist_m = sh_rssi_to_dist_m(raw);
        for (uint8_t j = 0u; j < old_n; ++j) {
            if (strcmp(old_keys[j], rn->key) == 0) {
                rn->dyn.rssi_ema = old_ema[j];
                rn->dyn.echo_t = old_echo[j];
                rn->dyn.prev_rel_rad = old_rel[j];
                break;
            }
        }
    }

    if (n == 0u) {
        sh_select_node(st, 0xFFu);
    } else if (st->selected_key[0] != '\0') {
        bool found = false;
        for (uint8_t i = 0u; i < (uint8_t)n; ++i) {
            if (strcmp(st->nodes[i].key, st->selected_key) == 0) {
                sh_select_node(st, i);
                found = true;
                break;
            }
        }
        if (!found) sh_select_node(st, 0u);
    } else {
        sh_select_node(st, 0u);
    }
}

static void sh_poll_wifi_scan(mp_ctx_t *ctx, signal_state_t *st);
static void sh_haptic(mp_ctx_t *ctx, mp_haptic_t pat);
static void sh_sfx(mp_ctx_t *ctx, mp_sfx_t sfx);

static void sh_set_mode(mp_ctx_t *ctx, signal_state_t *st, uint8_t new_mode)
{
    if (st->mode == new_mode) return;
    if (st->mode == SH_MODE_BLE) {
        mp_ble_scan_stop();
        st->ble_active = false;
    }
    st->mode = new_mode;
    st->count = 0u;
    st->scan_seq = 0u;
    st->has_scan_result = false;
    st->scan_requested = false;
    st->last_ble_poll_ms = 0u;
    st->list_scroll = 0;
    st->spec_peak_init = false;
    sh_select_node(st, 0xFFu);
    sh_request_scan(ctx, st);
    if (new_mode == SH_MODE_BLE) sh_poll_ble_scan(st);
    else sh_poll_wifi_scan(ctx, st);
    sh_sfx(ctx, MP_SFX_SWITCH);
    sh_haptic(ctx, MP_HAPTIC_CLICK);
}

static void sh_poll_wifi_scan(mp_ctx_t *ctx, signal_state_t *st)
{
    mp_wifi_ap_rich_t tmp[SH_NODE_MAX];
    uint32_t seq = st->scan_seq;
    size_t n = mp_hw_wifi_scan_copy_rich(ctx, tmp, SH_NODE_MAX, &seq);
    if (n > SH_NODE_MAX) n = SH_NODE_MAX;
    if (seq == st->scan_seq && !(n > 0u && !st->has_scan_result)) return;

    char old_keys[SH_NODE_MAX][20];
    float old_ema[SH_NODE_MAX];
    float old_echo[SH_NODE_MAX];
    float old_rel[SH_NODE_MAX];
    uint8_t old_n = (st->count <= SH_NODE_MAX) ? st->count : (uint8_t)SH_NODE_MAX;
    for (uint8_t i = 0u; i < old_n; ++i) {
        memcpy(old_keys[i], st->nodes[i].key, sizeof(old_keys[i]));
        old_ema[i] = st->nodes[i].dyn.rssi_ema;
        old_echo[i] = st->nodes[i].dyn.echo_t;
        old_rel[i] = st->nodes[i].dyn.prev_rel_rad;
    }

    st->scan_seq = seq;
    st->has_scan_result = true;
    st->count = (uint8_t)n;
    for (size_t i = 0u; i < n; ++i) {
        sh_real_node_t *rn = &st->nodes[i];
        memset(rn, 0, sizeof(*rn));
        rn->ap = tmp[i];
        rn->ap.ssid[32] = '\0';
        uint32_t h;
        if (rn->ap.has_bssid) {
            snprintf(rn->key, sizeof(rn->key), "%02X%02X%02X%02X%02X%02X",
                     rn->ap.bssid[0], rn->ap.bssid[1], rn->ap.bssid[2],
                     rn->ap.bssid[3], rn->ap.bssid[4], rn->ap.bssid[5]);
            snprintf(rn->mac_suf, sizeof(rn->mac_suf), ":%02X:%02X",
                     rn->ap.bssid[4], rn->ap.bssid[5]);
            h = sh_fnv1a(rn->ap.bssid, 6u);
        } else {
            snprintf(rn->key, sizeof(rn->key), "S:%.17s", rn->ap.ssid);
            rn->mac_suf[0] = '\0';
            h = sh_fnv1a(rn->ap.ssid, strlen(rn->ap.ssid));
        }
        rn->stars = (uint8_t)(1u + (h % SH_ORB_SLOTS));
        rn->phase_seed = (float)(h & 0x3FFu) * 0.0061f;
        float raw = mp_clampf((float)rn->ap.rssi, -100.0f, -20.0f);
        rn->dyn.rssi_raw = raw;
        rn->dyn.rssi_ema = raw;
        rn->dyn.bearing_deg = (float)(h % 3600u) * 0.1f;
        rn->dyn.dist_m = sh_rssi_to_dist_m(raw);
        for (uint8_t j = 0u; j < old_n; ++j) {
            if (strcmp(old_keys[j], rn->key) == 0) {
                rn->dyn.rssi_ema = old_ema[j];
                rn->dyn.echo_t = old_echo[j];
                rn->dyn.prev_rel_rad = old_rel[j];
                break;
            }
        }
    }

    if (n == 0u) {
        sh_select_node(st, 0xFFu);
    } else if (st->selected_key[0] != '\0') {
        bool found = false;
        for (uint8_t i = 0u; i < (uint8_t)n; ++i) {
            if (strcmp(st->nodes[i].key, st->selected_key) == 0) {
                sh_select_node(st, i);
                found = true;
                break;
            }
        }
        if (!found) sh_select_node(st, 0u);
    } else {
        sh_select_node(st, 0u);
    }
}

static void sh_haptic(mp_ctx_t *ctx, mp_haptic_t pat)
{
    if (ctx && ctx->haptic) ctx->haptic(ctx, pat);
}

static void sh_sfx(mp_ctx_t *ctx, mp_sfx_t sfx)
{
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, sfx);
}

static void sh_tone(mp_ctx_t *ctx, mp_wave_t wave, float hz, float end_hz,
                    uint16_t dur_ms, float gain)
{
    if (ctx && ctx->audio) mp_audio_note(ctx->audio, wave, hz, end_hz, dur_ms, gain);
}

/* -------------------------------------------------------------------------- */
/* RF Physics, EMA RSSI Update & Coordinate Projection                        */
/* -------------------------------------------------------------------------- */
static float sh_disp_heading(const signal_state_t *st)
{
    return st->north_up ? 0.0f : st->heading_deg;
}

static void sh_update_nodes(signal_state_t *st, float dt, bool init_ema)
{
    float alpha = init_ema ? 1.0f : mp_clampf(dt * 4.2f, 0.08f, 0.45f);
    uint8_t n = (st->count <= SH_NODE_MAX) ? st->count : (uint8_t)SH_NODE_MAX;
    for (uint8_t i = 0u; i < n; ++i) {
        sh_node_dyn_t *nd = &st->nodes[i].dyn;
        if (init_ema) {
            nd->rssi_ema = nd->rssi_raw;
            nd->echo_t = (st->has_selection && i == st->selected_idx) ? 0.65f : 0.0f;
            nd->prev_rel_rad = 0.0f;
        } else {
            nd->rssi_ema += (nd->rssi_raw - nd->rssi_ema) * alpha;
        }
        nd->dist_m = sh_rssi_to_dist_m(nd->rssi_ema);
        if (nd->echo_t > 0.0f) {
            nd->echo_t -= dt * 0.72f;
            if (nd->echo_t < 0.0f) nd->echo_t = 0.0f;
        }
    }

    if (!init_ema) {
        float disp_h = sh_disp_heading(st);
        for (uint8_t i = 0u; i < n; ++i) {
            sh_node_dyn_t *nd = &st->nodes[i].dyn;
            float tgt_rad = sh_norm_rad((nd->bearing_deg - disp_h) * SH_DEG2RAD_F);
            float delta = sh_norm_rad(st->sweep_rad - tgt_rad);
            if (delta < 0.24f && nd->prev_rel_rad > 5.2f) {
                nd->echo_t = 1.0f;
            }
            nd->prev_rel_rad = delta;
        }
    }
}

static bool sh_node_to_radar(const signal_state_t *st, uint8_t idx,
                             float *out_x, float *out_y)
{
    uint8_t cnt = sh_active_count(st);
    if (cnt == 0u || idx >= cnt) {
        *out_x = (float)SH_RADAR_CX;
        *out_y = (float)SH_RADAR_CY;
        return false;
    }
    const sh_node_dyn_t *nd = &st->nodes[idx].dyn;
    float max_m = sh_active_range_m(st);
    float rel_deg = nd->bearing_deg - sh_disp_heading(st);
    float rad = rel_deg * SH_DEG2RAD_F;
    float frac = nd->dist_m / max_m;
    bool in_scope = (frac <= 1.0f);
    float r_px = 22.0f + sh_minf(frac, 1.0f) * 86.0f;
    *out_x = (float)SH_RADAR_CX + mp_sinf(rad) * r_px;
    *out_y = (float)SH_RADAR_CY - mp_cosf(rad) * r_px;
    return in_scope;
}

static uint8_t sh_next_uncaptured(const signal_state_t *st, uint8_t prefer_after)
{
    uint8_t cnt = sh_active_count(st);
    if (cnt == 0u) return 0u;
    uint8_t best = st->has_selection ? (uint8_t)(st->selected_idx % cnt) : 0u;
    float best_d = 1e9f;
    bool found = false;

    for (uint8_t k = 0u; k < cnt; ++k) {
        uint8_t idx = (uint8_t)((prefer_after + 1u + k) % cnt);
        if (!sh_is_collected(st, idx)) {
            float d = st->nodes[idx].dyn.dist_m;
            if (!found || d < best_d) {
                best_d = d;
                best = idx;
                found = true;
            }
        }
    }
    return best;
}

static float sh_slot_cx(uint8_t star_idx_0_to_6)
{
    return 40.0f + (float)star_idx_0_to_6 * 36.0f;
}

/* -------------------------------------------------------------------------- */
/* Spectrum Analyzer Computation (2.4GHz CH 1-13 Gaussian Domes & Recommender)*/
/* -------------------------------------------------------------------------- */
static float sh_noise_floor_at(uint32_t ms, float ch_pos)
{
    (void)ms;
    (void)ch_pos;
    return -95.0f;
}

static uint8_t sh_channel_ap_count(const signal_state_t *st)
{
    uint8_t n = sh_active_count(st);
    uint8_t c = 0u;
    for (uint8_t i = 0u; i < n; ++i) {
        uint8_t ch = st->nodes[i].ap.channel;
        if (ch >= 1u && ch <= 13u) c++;
    }
    return c;
}

static float sh_ap_dome_dbm(float ap_rssi, float ap_ch, float query_ch)
{
    /* Standard 20MHz 802.11g/n OFDM mask spans roughly +/-2.2 channels */
    float u = (query_ch - ap_ch) / 1.55f;
    float g = sh_gaussf(u);
    if (g < 0.008f) return -96.0f;
    float height = ap_rssi - (-95.0f);
    if (height < 0.0f) height = 0.0f;
    return -95.0f + height * g;
}

static void sh_update_spectrum_peaks(signal_state_t *st, float dt)
{
    float decay = dt * 0.55f;
    for (int b = 0; b < SH_SPEC_BINS; ++b) {
        float ch_pos = 0.5f + ((float)b / (float)(SH_SPEC_BINS - 1)) * 13.0f;
        float top_dbm = sh_noise_floor_at(st->elapsed_ms, ch_pos);

        uint8_t cnt = sh_active_count(st);
        for (uint8_t i = 0u; i < cnt; ++i) {
            uint8_t ch = st->nodes[i].ap.channel;
            if (ch < 1u || ch > 13u) continue;
            float d = sh_ap_dome_dbm(st->nodes[i].dyn.rssi_ema, (float)ch, ch_pos);
            if (d > top_dbm) top_dbm = d;
        }

        if (!st->spec_peak_init) {
            st->spec_peak[b] = top_dbm;
        } else {
            float decayed = st->spec_peak[b] - decay;
            st->spec_peak[b] = (top_dbm > decayed) ? top_dbm : decayed;
            if (st->spec_peak[b] < -95.0f) st->spec_peak[b] = -95.0f;
        }
    }
    st->spec_peak_init = true;
}

/* Compute interference load (0..100), overlapping AP count, and peak dBm for a channel. */
static void sh_eval_channel(const signal_state_t *st, uint8_t ch,
                            int *out_overlap, int *out_peak_dbm, int *out_load_pct)
{
    int ov = 0;
    float peak = -95.0f;
    float load_sum = 0.0f;
    uint8_t cnt = sh_active_count(st);

    for (uint8_t i = 0u; i < cnt; ++i) {
        uint8_t ich = st->nodes[i].ap.channel;
        if (ich < 1u || ich > 13u) continue;
        float ap_ch = (float)ich;
        float ap_rssi = st->nodes[i].dyn.rssi_ema;
        float diff = sh_absf(ap_ch - (float)ch);
        if (diff <= 2.5f) {
            ov++;
            float w = 1.0f - diff * 0.34f;
            float strength = mp_clampf((ap_rssi + 92.0f) / 54.0f, 0.05f, 1.0f);
            load_sum += strength * w * 48.0f;
        }
        float d = sh_ap_dome_dbm(ap_rssi, ap_ch, (float)ch);
        if (d > peak) peak = d;
    }

    if (out_overlap) *out_overlap = ov;
    if (out_peak_dbm) *out_peak_dbm = (int)(peak - 0.5f);
    if (out_load_pct) *out_load_pct = mp_clampi((int)(load_sum + 0.5f), 0, 100);
}

static uint8_t sh_recommend_channel(const signal_state_t *st)
{
    if (sh_channel_ap_count(st) == 0u) return 0u;
    static const uint8_t k_cand[3] = {1u, 6u, 11u};
    uint8_t best_ch = 11u;
    int best_load = 999;
    int best_peak = 0;

    for (int i = 0; i < 3; ++i) {
        int ov = 0, pk = -92, load = 100;
        sh_eval_channel(st, k_cand[i], &ov, &pk, &load);
        if (load < best_load || (load == best_load && pk < best_peak)) {
            best_load = load;
            best_peak = pk;
            best_ch = k_cand[i];
        }
    }
    return best_ch;
}

/* -------------------------------------------------------------------------- */
/* Crisp Vector Primitives: Dashed Rings, Beacon Star Orbs, Star Pips, Sweep  */
/* -------------------------------------------------------------------------- */
static void sh_draw_dashed_line(mp_canvas_t *fb, float x0, float y0, float x1, float y1,
                                float dash, float gap, float thick, uint16_t col, uint8_t alpha)
{
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = mp_sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    float ux = dx / len;
    float uy = dy / len;
    float step = dash + gap;
    for (float s = 0.0f; s < len; s += step) {
        float e = sh_minf(s + dash, len);
        mp_gfx_line(fb, x0 + ux * s, y0 + uy * s, x0 + ux * e, y0 + uy * e,
                    thick, col, alpha);
    }
}

static void sh_draw_dashed_circle(mp_canvas_t *fb, float cx, float cy, float r,
                                  int segs, float duty, float thick,
                                  uint16_t col, uint8_t alpha)
{
    float step_deg = 360.0f / (float)segs;
    float sweep_deg = step_deg * duty;
    for (int i = 0; i < segs; ++i) {
        mp_gfx_arc(fb, cx, cy, r, thick, (float)i * step_deg, sweep_deg, col, alpha);
    }
}

/* Geometric star pip layouts (1..7 stars) in normalized [-0.45, +0.45] orb coords */
static void sh_draw_orb_stars(mp_canvas_t *fb, float cx, float cy, float r,
                              uint8_t stars, uint8_t alpha)
{
    static const int8_t k_star_xy[8][7][2] = {
        {{0, 0}},
        {{0, 0}},                                                             /* 1★ */
        {{-28, -15}, {28, 15}},                                               /* 2★ */
        {{0, -29}, {-29, 22}, {29, 22}},                                      /* 3★ */
        {{-26, -25}, {26, -25}, {-26, 25}, {26, 25}},                         /* 4★ */
        {{-31, -28}, {31, -28}, {0, 0}, {-31, 28}, {31, 28}},                 /* 5★ */
        {{-30, -30}, {30, -30}, {-30, 0}, {30, 0}, {-30, 30}, {30, 30}},      /* 6★ */
        {{0, 0}, {0, -44}, {38, -22}, {38, 22}, {0, 44}, {-38, 22}, {-38, -22}} /* 7★ */
    };

    if (stars == 0u || stars > 7u) return;
    float pip_r = (stars == 1u) ? (r * 0.28f) : ((stars <= 4u) ? (r * 0.19f) : (r * 0.15f));
    if (pip_r < 1.35f) pip_r = 1.35f;

    for (uint8_t s = 0u; s < stars; ++s) {
        float sx = cx + ((float)k_star_xy[stars][s][0] * 0.01f) * r * 1.28f;
        float sy = cy + ((float)k_star_xy[stars][s][1] * 0.01f) * r * 1.28f;
        if (pip_r >= 2.2f) {
            /* Sharp 4-point star diamond for large orbs */
            mp_gfx_fill_tri(fb, sx, sy - pip_r * 1.15f,
                                sx - pip_r * 0.78f, sy + pip_r * 0.55f,
                                sx + pip_r * 0.78f, sy + pip_r * 0.55f,
                                SH_C_STAR_RED, alpha);
            mp_gfx_fill_tri(fb, sx, sy + pip_r * 1.15f,
                                sx - pip_r * 0.78f, sy - pip_r * 0.55f,
                                sx + pip_r * 0.78f, sy - pip_r * 0.55f,
                                SH_C_STAR_RED, alpha);
        } else {
            mp_gfx_fill_circle(fb, sx, sy, pip_r, SH_C_STAR_RED, alpha);
        }
    }
}

/* Glossy 3D multi-layered amber Signal Beacon orb with optional ambient glow */
static void sh_draw_beacon_orb(mp_canvas_t *fb, float cx, float cy, float r,
                               uint8_t stars, uint8_t alpha, uint8_t glow_alpha)
{
    if (alpha < 6u) return;
    if (glow_alpha >= 6u) {
        mp_gfx_fill_circle(fb, cx, cy, r * 1.85f, SH_C_GOLD_MID, (uint8_t)(glow_alpha / 3u));
        mp_gfx_fill_circle(fb, cx, cy, r * 1.35f, SH_C_GOLD, glow_alpha);
    }
    mp_gfx_fill_circle(fb, cx, cy, r, SH_C_ORB_RIM, alpha);
    mp_gfx_fill_circle(fb, cx - r * 0.04f, cy - r * 0.04f, r * 0.88f, SH_C_ORB_BODY, alpha);
    mp_gfx_fill_circle(fb, cx - r * 0.14f, cy - r * 0.16f, r * 0.62f, SH_C_ORB_CORE,
                       (uint8_t)(((uint32_t)alpha * 225u) >> 8));
    sh_draw_orb_stars(fb, cx, cy, r, stars, alpha);

    /* Crisp upper-left glass specular dot + thin warm rim */
    mp_gfx_fill_circle(fb, cx - r * 0.30f, cy - r * 0.32f, sh_maxf(1.4f, r * 0.21f),
                       SH_C_ORB_SPEC, (uint8_t)(((uint32_t)alpha * 215u) >> 8));
    mp_gfx_stroke_circle(fb, cx, cy, r, 1.0f, SH_C_GOLD,
                         (uint8_t)(((uint32_t)alpha * 210u) >> 8));
}

/* Tactical 4-corner reticle brackets around the locked radar target */
static void sh_draw_reticle(mp_canvas_t *fb, float cx, float cy, float half_sz,
                            float arm, uint16_t col, uint8_t alpha)
{
    static const float k_sgn[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}};
    for (int i = 0; i < 4; ++i) {
        float sx = k_sgn[i][0];
        float sy = k_sgn[i][1];
        float kx = cx + sx * half_sz;
        float ky = cy + sy * half_sz;
        mp_gfx_line(fb, kx, ky, kx - sx * arm, ky, 1.8f, col, alpha);
        mp_gfx_line(fb, kx, ky, kx, ky - sy * arm, 1.8f, col, alpha);
    }
}

/* Fast AABB-bounded emerald phosphor radar sweep cone (zero per-pixel atan2f/sqrtf) */
static void sh_draw_radar_sweep(mp_canvas_t *fb, float head_rad)
{
    float tail_rad = head_rad - SH_SWEEP_TRAIL_RAD;
    float hx = mp_sinf(head_rad);
    float hy = -mp_cosf(head_rad);
    float tx = mp_sinf(tail_rad);
    float ty = -mp_cosf(tail_rad);

    float min_fx = (float)SH_RADAR_CX;
    float max_fx = (float)SH_RADAR_CX;
    float min_fy = (float)SH_RADAR_CY;
    float max_fy = (float)SH_RADAR_CY;
    for (int k = 0; k <= 4; ++k) {
        float a = tail_rad + SH_SWEEP_TRAIL_RAD * ((float)k * 0.25f);
        float px = (float)SH_RADAR_CX + mp_sinf(a) * (float)(SH_RADAR_R + 2);
        float py = (float)SH_RADAR_CY - mp_cosf(a) * (float)(SH_RADAR_R + 2);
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

    const float r2_max = (float)((SH_RADAR_R - 1) * (SH_RADAR_R - 1));
    const uint16_t sweep_col = SH_C_PHOSPHOR;

    for (int py = y0; py < y1; ++py) {
        float dy = (float)(py - SH_RADAR_CY);
        float dy2 = dy * dy;
        if (dy2 > r2_max) continue;
        uint16_t *row = &fb->pixels[py * fb->width];
        for (int px = x0; px < x1; ++px) {
            float dx = (float)(px - SH_RADAR_CX);
            if (dx * dx + dy2 > r2_max) continue;

            float d_head = hy * dx - hx * dy;
            if (d_head < 0.0f) continue;
            float d_tail = tx * dy - ty * dx;
            if (d_tail < 0.0f) continue;

            float denom = d_head + d_tail;
            if (denom < 1e-4f) continue;
            float frac = d_tail / denom;
            float intensity = frac * frac * 0.72f + frac * 0.28f;
            uint8_t alpha = (uint8_t)(intensity * 102.0f);
            if (alpha >= 3u) {
                row[px] = mp_blend565(row[px], sweep_col, alpha);
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Phosphor soft beam + sharp leading ray */
    float ex = (float)SH_RADAR_CX + hx * (float)(SH_RADAR_R - 1);
    float ey = (float)SH_RADAR_CY + hy * (float)(SH_RADAR_R - 1);
    mp_gfx_line(fb, (float)SH_RADAR_CX, (float)SH_RADAR_CY, ex, ey, 4.0f, SH_C_PHOSPHOR, 46u);
    mp_gfx_line(fb, (float)SH_RADAR_CX, (float)SH_RADAR_CY, ex, ey, 1.5f, SH_C_PHOSPHOR, 240u);
}

/* Crisp center directional player arrowhead (pointing 0 deg up in Heading-Up mode) */
static void sh_draw_player_arrow(mp_canvas_t *fb, float cx, float cy, float rot_deg,
                                 bool aligned, float pulse)
{
    float rad = rot_deg * SH_DEG2RAD_F;
    float fx = mp_sinf(rad);
    float fy = -mp_cosf(rad);
    float rx = mp_cosf(rad);
    float ry = mp_sinf(rad);

    if (pulse > 0.04f) {
        float pr = 11.0f + (1.0f - pulse) * 11.0f;
        uint8_t pa = (uint8_t)(pulse * (aligned ? 140.0f : 80.0f));
        mp_gfx_stroke_circle(fb, cx, cy, pr, 1.4f, aligned ? SH_C_GOLD : SH_C_PHOSPHOR, pa);
    }

    float tip_x = cx + fx * 10.5f;
    float tip_y = cy + fy * 10.5f;
    float left_x = cx - fx * 6.5f - rx * 7.2f;
    float left_y = cy - fy * 6.5f - ry * 7.2f;
    float right_x = cx - fx * 6.5f + rx * 7.2f;
    float right_y = cy - fy * 6.5f + ry * 7.2f;
    float notch_x = cx - fx * 2.8f;
    float notch_y = cy - fy * 2.8f;

    uint16_t fill = aligned ? SH_C_GOLD : SH_C_ARROW;
    mp_gfx_fill_tri(fb, tip_x, tip_y, left_x, left_y, notch_x, notch_y, fill, 255u);
    mp_gfx_fill_tri(fb, tip_x, tip_y, right_x, right_y, notch_x, notch_y, fill, 255u);
    mp_gfx_line(fb, tip_x, tip_y, left_x, left_y, 1.2f, SH_C_GOLD, 220u);
    mp_gfx_line(fb, tip_x, tip_y, right_x, right_y, 1.2f, SH_C_GOLD, 220u);
}

/* -------------------------------------------------------------------------- */
/* Shared Slim Header & Flat Bottom 3-Tab Nav (y=432..470, 1px hairline)      */
/* -------------------------------------------------------------------------- */
static void sh_draw_bottom_nav(mp_canvas_t *fb, uint8_t active_tab, bool en)
{
    const char *tabs[] = {en ? "Radar" : "雷达", en ? "Spectrum" : "频谱", en ? "List" : "档案"};
    mp_compact_tabs(fb, tabs, 3, active_tab);
}

/* -------------------------------------------------------------------------- */
/* Capture & 7-Star Signal Resonance Celebration Helpers                      */
/* -------------------------------------------------------------------------- */
static void sh_reset_hunt(mp_ctx_t *ctx, signal_state_t *st)
{
    st->collected_count = 0u;
    memset(st->collected_keys, 0, sizeof(st->collected_keys));
    st->resonance_active = false;
    st->resonance_ms = 0u;
    st->cap_active = false;
    st->cap_ms = 0u;
    sh_select_node(st, 0u);
    st->lock_pulse_ms = st->elapsed_ms;
    sh_request_scan(ctx, st);
    sh_sfx(ctx, MP_SFX_SWITCH);
    sh_haptic(ctx, MP_HAPTIC_CLICK);
}

static void sh_trigger_capture(mp_ctx_t *ctx, signal_state_t *st)
{
    if (st->cap_active) return;

    if (st->resonance_active) {
        if (st->resonance_ms >= 600u) sh_reset_hunt(ctx, st);
        return;
    }

    uint8_t cnt = sh_active_count(st);
    if (cnt == 0u || !st->has_selection || st->selected_idx >= cnt) {
        sh_request_scan(ctx, st);
        sh_sfx(ctx, MP_SFX_TAP);
        sh_haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    uint8_t total = sh_collected_count(st);
    if (total >= SH_ORB_SLOTS) {
        st->resonance_active = true;
        st->resonance_ms = 0u;
        sh_haptic(ctx, MP_HAPTIC_HEAVY);
        sh_sfx(ctx, MP_SFX_SUCCESS);
        return;
    }

    uint8_t idx = st->selected_idx;
    if (sh_is_collected(st, idx)) {
        sh_select_node(st, sh_next_uncaptured(st, idx));
        st->lock_pulse_ms = st->elapsed_ms;
        sh_haptic(ctx, MP_HAPTIC_TICK);
        sh_tone(ctx, MP_WAVE_SINE, 880.0f, 1180.0f, 45u, 0.16f);
        return;
    }

    float sx = (float)SH_RADAR_CX;
    float sy = (float)SH_RADAR_CY;
    (void)sh_node_to_radar(st, idx, &sx, &sy);

    memcpy(st->collected_keys[total], st->nodes[idx].key, sizeof(st->collected_keys[total]) - 1u);
    st->collected_keys[total][sizeof(st->collected_keys[total]) - 1u] = '\0';
    st->collected_count = (uint8_t)(total + 1u);
    st->cap_active = true;
    st->cap_ms = 0u;
    st->cap_node_idx = idx;
    st->cap_star = st->collected_count;
    st->cap_from_x = sx;
    st->cap_from_y = sy;
    st->cap_landed = false;

    sh_haptic(ctx, MP_HAPTIC_DOUBLE);
    sh_sfx(ctx, MP_SFX_SUCCESS);
    float base_hz = 523.25f + (float)st->cap_star * 62.0f;
    sh_tone(ctx, MP_WAVE_TRI, base_hz, base_hz * 1.5f, 170u, 0.25f);
}

/* -------------------------------------------------------------------------- */
/* Tab 0 Renderer: Hero 360-deg Signal Radar + Readout + 7-Star Beacon Strip  */
/* -------------------------------------------------------------------------- */
static void sh_render_capture_fx(mp_canvas_t *fb, const signal_state_t *st, bool en)
{
    float p = mp_clampf((float)st->cap_ms / (float)SH_CAPTURE_DUR_MS, 0.0f, 1.0f);
    uint8_t slot_idx = (st->cap_star > 0u && st->cap_star <= 7u) ? (uint8_t)(st->cap_star - 1u) : 0u;
    float dest_x = sh_slot_cx(slot_idx);
    float dest_y = (float)SH_ORBS_CY;

    /* Stage 1 (0..42%): Rapid 2-stage lock flash + radial golden burst */
    if (p < 0.44f) {
        float bp = p / 0.44f;
        float inv = 1.0f - bp;
        uint8_t ring_a = (uint8_t)(inv * 235.0f);

        /* Rapid double lock-on reticle squeeze */
        if (bp < 0.45f) {
            float sq = 22.0f - bp * 20.0f;
            bool flash_hi = (((st->cap_ms / 55u) & 1u) == 0u);
            sh_draw_reticle(fb, st->cap_from_x, st->cap_from_y, sq, 7.0f,
                            flash_hi ? MP_C_WHITE : SH_C_GOLD, 255u);
        }

        /* Expanding golden shockwave rings */
        mp_gfx_stroke_circle(fb, st->cap_from_x, st->cap_from_y,
                             12.0f + bp * 54.0f, 2.2f, SH_C_GOLD, ring_a);
        mp_gfx_stroke_circle(fb, st->cap_from_x, st->cap_from_y,
                             8.0f + bp * 32.0f, 1.4f, SH_C_PHOSPHOR,
                             (uint8_t)(inv * 170.0f));

        /* 12 golden starlight rays */
        for (int j = 0; j < 12; ++j) {
            float a = (float)j * (SH_TWO_PI_F / 12.0f) + bp * 0.25f;
            float r0 = 10.0f + bp * 26.0f;
            float r1 = r0 + 8.0f + (float)(j & 1) * 7.0f;
            mp_gfx_line(fb,
                        st->cap_from_x + mp_cosf(a) * r0,
                        st->cap_from_y + mp_sinf(a) * r0,
                        st->cap_from_x + mp_cosf(a) * r1,
                        st->cap_from_y + mp_sinf(a) * r1,
                        1.6f, SH_C_GOLD, ring_a);
        }
    }

    /* Stage 2 (28..96%): Parabolic orb flight into 7-star strip with trail */
    float fly = sh_smoothstep((p - 0.28f) / 0.64f);
    float arc_y = mp_sinf(fly * SH_PI_F) * 58.0f;
    float cur_x = st->cap_from_x + (dest_x - st->cap_from_x) * fly;
    float cur_y = st->cap_from_y + (dest_y - st->cap_from_y) * fly - arc_y;

    if (fly > 0.02f && fly < 0.99f) {
        for (int tr = 5; tr >= 1; --tr) {
            float q = mp_clampf(fly - (float)tr * 0.045f, 0.0f, 1.0f);
            float tx = st->cap_from_x + (dest_x - st->cap_from_x) * q;
            float ty = st->cap_from_y + (dest_y - st->cap_from_y) * q - mp_sinf(q * SH_PI_F) * 58.0f;
            uint8_t ta = (uint8_t)(28 + (5 - tr) * 26);
            mp_gfx_fill_circle(fb, tx, ty, 9.0f - (float)tr * 1.1f, SH_C_GOLD, ta);
        }
    }

    float orb_r = 12.5f + mp_sinf(p * SH_PI_F) * 7.5f;
    sh_draw_beacon_orb(fb, cur_x, cur_y, orb_r, st->cap_star, 255u, 130u);

    /* Arrival ring flash on target star slot */
    if (p > 0.80f) {
        float lp = (p - 0.80f) / 0.20f;
        mp_gfx_stroke_circle(fb, dest_x, dest_y, 13.0f + lp * 24.0f, 2.0f,
                             SH_C_GOLD, (uint8_t)((1.0f - lp) * 230.0f));
    }

    /* Crisp floating banner right over upper scope */
    uint8_t ba = (p > 0.72f) ? (uint8_t)(((1.0f - p) / 0.28f) * 255.0f) : 255u;
    if (ba > 12u) {
        char cap_msg[48];
        if (en) {
            snprintf(cap_msg, sizeof(cap_msg), "%u-STAR CAPTURED!", (unsigned)st->cap_star);
        } else {
            snprintf(cap_msg, sizeof(cap_msg), "已捕获 %u★ 信号信标", (unsigned)st->cap_star);
        }
        mp_gfx_fill_round_rect_a(fb, 114, 72, 252, 34, 8, SH_C_BG, (uint8_t)((ba * 210u) >> 8));
        mp_gfx_stroke_round_rect(fb, 114, 72, 252, 34, 8, 1, SH_C_GOLD, ba);
        mp_font_draw_aligned(fb, MP_FONT_SM, 114, 79, 252, MP_ALIGN_CENTER,
                             cap_msg, SH_C_GOLD, ba);
    }
}

static void sh_render_resonance_overlay(mp_canvas_t *fb, const signal_state_t *st, bool en)
{
    float t = (float)st->resonance_ms * 0.001f;
    float gather = sh_smoothstep(t / 1.15f);
    float emerge = sh_smoothstep((t - 0.55f) / 1.45f);
    float ready_ui = sh_smoothstep((t - 0.90f) / 0.60f);

    /* Deep obsidian-emerald resonance backdrop */
    mp_canvas_clear(fb, mp_rgb565(0x010704u));

    /* Central glowing emerald-gold harmonic aura */
    float pulse = 0.88f + 0.12f * mp_sinf(t * 3.2f);
    mp_gfx_fill_circle(fb, 240.0f, 198.0f, 196.0f * pulse, mp_rgb565(0x072613u),
                       (uint8_t)(110.0f + emerge * 65.0f));
    mp_gfx_fill_circle(fb, 240.0f, 194.0f, 128.0f * pulse, mp_rgb565(0x164B22u),
                       (uint8_t)(85.0f + emerge * 75.0f));
    mp_gfx_fill_circle(fb, 240.0f, 186.0f, 68.0f * pulse, SH_C_GOLD_MID,
                       (uint8_t)(48.0f + emerge * 68.0f));

    /* Ascending golden radiance pillar */
    float beam_w = 24.0f + emerge * 46.0f;
    uint8_t beam_a = (uint8_t)(emerge * 72.0f);
    if (beam_a >= 4u) {
        mp_gfx_fill_tri(fb, 240.0f - beam_w * 0.55f, 304.0f,
                            240.0f + beam_w * 0.55f, 304.0f,
                            240.0f - beam_w * 1.65f, 24.0f, SH_C_GOLD, beam_a);
        mp_gfx_fill_tri(fb, 240.0f + beam_w * 0.55f, 304.0f,
                            240.0f + beam_w * 1.65f, 24.0f,
                            240.0f - beam_w * 1.65f, 24.0f, SH_C_GOLD, beam_a);
        mp_gfx_fill_rect_a(fb, 240 - (int)(beam_w * 0.35f), 28,
                           (int)(beam_w * 0.70f), 274, SH_C_ORB_SPEC,
                           (uint8_t)(emerge * 55.0f));
    }

    /* Concentric harmonic frequency rings on base plane */
    for (int k = 0; k < 3; ++k) {
        float rr = 68.0f + (float)k * 32.0f + mp_sinf(t * 2.0f + (float)k) * 3.0f;
        mp_gfx_stroke_circle(fb, 240.0f, 198.0f, rr, 1.1f,
                             (k == 0) ? SH_C_GOLD : SH_C_PHOSPHOR_SOFT,
                             (uint8_t)((60.0f + emerge * 75.0f) / (float)(k + 1)));
    }

    /* 20 rising golden spectral motes */
    for (int m = 0; m < 20; ++m) {
        float seed = (float)m * 1.37f;
        float prog = (t * (0.28f + (float)(m % 4) * 0.08f) + (float)m * 0.05f);
        prog = prog - (float)mp_ifloorf(prog);
        float mx = 240.0f + mp_sinf(seed * 3.1f + t * 0.9f) * (36.0f + prog * 115.0f);
        float my = 326.0f - prog * 286.0f;
        uint8_t ma = (uint8_t)(mp_sinf(prog * SH_PI_F) * (120.0f + emerge * 120.0f));
        if (ma >= 8u) {
            mp_gfx_fill_circle(fb, mx, my, 1.5f + (float)(m & 1) * 1.1f, SH_C_GOLD, ma);
        }
    }

    /* Procedural ascending twin-helix RF harmonic wave & central resonance prism */
    if (emerge > 0.02f) {
        const int segs = 26;
        uint8_t da = (uint8_t)(emerge * 245.0f);
        float prev_ax = 0.0f, prev_ay = 0.0f;
        float prev_bx = 0.0f, prev_by = 0.0f;
        for (int s = 0; s < segs; ++s) {
            float u = (float)s / (float)(segs - 1);
            float env = 58.0f * (0.28f + 0.72f * mp_sinf(u * SH_PI_F));
            float ang = u * 6.2f - t * 3.0f;
            float sy = 286.0f - u * (194.0f * emerge);
            float ax = 240.0f + mp_sinf(ang) * env;
            float bx = 240.0f - mp_sinf(ang) * env;

            if (s > 0) {
                mp_gfx_line(fb, prev_ax, prev_ay, ax, sy, 4.6f, mp_rgb565(0x1B6B38u), da);
                mp_gfx_line(fb, prev_ax, prev_ay, ax, sy, 2.2f, SH_C_PHOSPHOR, da);
                mp_gfx_line(fb, prev_bx, prev_by, bx, sy, 4.0f, SH_C_GOLD_MID,
                            (uint8_t)((da * 210u) >> 8));
                mp_gfx_line(fb, prev_bx, prev_by, bx, sy, 1.8f, SH_C_GOLD, da);
            }
            if ((s % 3) == 0 && s > 1 && s < segs - 1) {
                mp_gfx_line(fb, ax, sy, bx, sy, 1.2f, SH_C_PHOSPHOR_SOFT,
                            (uint8_t)((da * 155u) >> 8));
                mp_gfx_fill_circle(fb, ax, sy, 2.4f, SH_C_GOLD, da);
                mp_gfx_fill_circle(fb, bx, sy, 2.2f, SH_C_PHOSPHOR, da);
            }
            prev_ax = ax;
            prev_ay = sy;
            prev_bx = bx;
            prev_by = sy;
        }

        /* Central glowing harmonic prism beacon at apex */
        float hx = 240.0f;
        float hy = 286.0f - 194.0f * emerge;
        float pr = 22.0f + mp_sinf(t * 4.2f) * 2.5f;
        mp_gfx_fill_circle(fb, hx, hy, pr * 1.45f, SH_C_GOLD, (uint8_t)((da * 72u) >> 8));
        mp_gfx_fill_tri(fb, hx, hy - pr, hx - pr * 0.72f, hy, hx + pr * 0.72f, hy,
                        SH_C_PHOSPHOR, da);
        mp_gfx_fill_tri(fb, hx, hy + pr, hx - pr * 0.72f, hy, hx + pr * 0.72f, hy,
                        mp_rgb565(0x288848u), da);
        mp_gfx_fill_tri(fb, hx, hy - pr * 0.65f, hx - pr * 0.42f, hy, hx + pr * 0.42f, hy,
                        SH_C_GOLD, da);
        mp_gfx_fill_tri(fb, hx, hy + pr * 0.65f, hx - pr * 0.42f, hy, hx + pr * 0.42f, hy,
                        SH_C_GOLD_MID, da);
        mp_gfx_stroke_circle(fb, hx, hy, pr * 1.25f, 1.4f, SH_C_GOLD,
                             (uint8_t)((da * 195u) >> 8));
        mp_gfx_fill_circle(fb, hx, hy, 4.2f, SH_C_ORB_SPEC, da);
    }

    /* 7 Orbiting Multi-Star Signal Beacons with depth-scaled energy links */
    float orbit_rot = t * 0.65f;
    float orbit_rx = 165.0f - gather * 42.0f;
    float orbit_ry = 86.0f - gather * 44.0f;

    for (int pass = 0; pass < 2; ++pass) {
        for (uint8_t i = 0u; i < SH_ORB_SLOTS; ++i) {
            float a = -SH_PI_F * 0.5f + (float)i * (SH_TWO_PI_F / 7.0f) + orbit_rot;
            float sz = mp_sinf(a);
            if ((pass == 0 && sz >= 0.0f) || (pass == 1 && sz < 0.0f)) continue;

            float bx = 240.0f + mp_cosf(a) * orbit_rx;
            float by = 278.0f + sz * orbit_ry;
            float br = 12.5f + (sz + 1.0f) * 2.2f;
            uint8_t ba = (uint8_t)(185.0f + (sz + 1.0f) * 35.0f);

            /* Energy beam from beacon up to central prism */
            mp_gfx_line(fb, bx, by, 240.0f, 152.0f, 1.2f, SH_C_GOLD,
                        (uint8_t)(emerge * 78.0f));
            sh_draw_beacon_orb(fb, bx, by, br, (uint8_t)(i + 1u), ba, 95u);
        }
    }

    /* Crisp top-left back chevron */
    mp_icon_chevron_left(fb, 34, 28, 18, SH_C_INK);

    /* Bottom celebration typography + 1-tap reset CTA (R60-safe) */
    mp_gfx_fill_rect_a(fb, 0, 326, MP_LCD_W, 154, SH_C_BG, 210u);
    mp_gfx_hline(fb, 48, 326, 384, SH_C_GOLD_MID, (uint8_t)(ready_ui * 150.0f));

    uint8_t ua = (uint8_t)(ready_ui * 255.0f);
    if (ua > 8u) {
        mp_font_draw_aligned(fb, MP_TYPE_LABEL, 20, 336, 440, MP_ALIGN_CENTER,
                             en ? "SIGNAL RESONANCE" : "七星信标齐聚 · 频谱共振",
                             SH_C_GOLD, ua);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 370, 432, MP_ALIGN_CENTER,
                             en ? "All 7 Signal Beacons Collected"
                                : "7/7 信号信标已全部收集",
                             SH_C_TEXT_SEC, ua);

        /* 1-tap Golden Reset CTA button (x=120..360, y=402..446) */
        mp_gfx_fill_round_rect_a(fb, 120, 402, 240, 44, 10, SH_C_GOLD, ua);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 120, 412, 240, MP_ALIGN_CENTER,
                             en ? "SCAN AGAIN" : "再来一局",
                             SH_C_DARK_INK, ua);
    }
}

static void sh_render_tab_radar(mp_ctx_t *ctx, const signal_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx ? ctx->lang_en : false;
    uint8_t m = st->mode & 1u;
    uint8_t cnt = sh_active_count(st);
    bool has_sel = (cnt > 0u && st->has_selection && st->selected_idx < cnt);
    uint8_t sel_idx = has_sel ? st->selected_idx : 0u;

    mp_canvas_clear(fb, SH_C_BG);

    /* 1. Slim Top Bar (y=12..42, zero pill clutter, crisp hairlines) */
    mp_compact_header_left(fb, en ? "Signal" : "信号雷达", 210, SH_C_INK);

    /* Flat Wi-Fi | BLE mode toggle */
    bool is_wifi = (m == SH_MODE_WIFI);
    mp_font_draw_aligned(fb, MP_FONT_SM, 210, 17, 56, MP_ALIGN_CENTER, "Wi-Fi",
                         is_wifi ? SH_C_PHOSPHOR : SH_C_TEXT_DIM, 255u);
    if (is_wifi) mp_gfx_fill_rect(fb, 224, 39, 28, 2, SH_C_PHOSPHOR);

    mp_gfx_vline(fb, 269, 20, 14, SH_C_RING_DIM, 220u);

    mp_font_draw_aligned(fb, MP_FONT_SM, 272, 17, 46, MP_ALIGN_CENTER, "BLE",
                         !is_wifi ? SH_C_PHOSPHOR : SH_C_TEXT_DIM, 255u);
    if (!is_wifi) mp_gfx_fill_rect(fb, 283, 39, 24, 2, SH_C_PHOSPHOR);

    mp_gfx_vline(fb, 321, 20, 14, SH_C_RING_DIM, 220u);

    /* Flat Zoom readout (4m..25m continuous pinchable / tap preset) */
    char zoom_s[16];
    snprintf(zoom_s, sizeof(zoom_s), "%dm", (int)(sh_active_range_m(st) + 0.5f));
    mp_font_draw_aligned(fb, MP_FONT_SM, 325, 17, 52, MP_ALIGN_CENTER,
                         zoom_s, SH_C_GOLD, 255u);

    mp_gfx_vline(fb, 381, 20, 14, SH_C_RING_DIM, 220u);

    /* Live Compass Heading Readout (000..359 deg) */
    int hdg_raw = (int)(sh_norm_deg(st->heading_deg) + 0.5f);
    if (hdg_raw < 0) hdg_raw = 0;
    unsigned hdg_u = (unsigned)hdg_raw % 360u;
    char hdg_s[32];
    snprintf(hdg_s, sizeof(hdg_s), "%03u°", hdg_u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 385, 17, 64, MP_ALIGN_RIGHT, hdg_s,
                         st->north_up ? SH_C_TEXT_SEC : SH_C_PHOSPHOR, 255u);

    /* 2. Hero 360-deg Polar Signal Radar Scope (cx=240, cy=188, R=126) */
    const float cx = (float)SH_RADAR_CX;
    const float cy = (float)SH_RADAR_CY;
    const float rr = (float)SH_RADAR_R;

    /* Velvety layered emerald phosphor scope face */
    mp_gfx_fill_circle(fb, cx, cy, rr, SH_C_SCOPE_OUT, 255u);
    mp_gfx_fill_circle(fb, cx, cy, 88.0f, SH_C_SCOPE_MID, 255u);
    mp_gfx_fill_circle(fb, cx, cy, 46.0f, SH_C_SCOPE_IN, 255u);

    /* Rotating Signal Radar tactical square grid analytically clipped to circle */
    float disp_h = sh_disp_heading(st);
    float g_rad = -disp_h * SH_DEG2RAD_F;
    float ux = mp_cosf(g_rad);
    float uy = mp_sinf(g_rad);
    float vx = -uy;
    float vy = ux;
    float r_in = rr - 3.0f;
    float g_step = 30.0f;

    for (int k = -4; k <= 4; ++k) {
        float off = (float)k * g_step;
        if (sh_absf(off) >= r_in - 2.0f) continue;
        float half = mp_sqrtf(r_in * r_in - off * off);
        /* Vertical-family grid line */
        mp_gfx_line(fb,
                    cx + ux * off - vx * half, cy + uy * off - vy * half,
                    cx + ux * off + vx * half, cy + uy * off + vy * half,
                    1.0f, SH_C_GRID, 185u);
        /* Horizontal-family grid line */
        mp_gfx_line(fb,
                    cx + vx * off - ux * half, cy + vy * off - uy * half,
                    cx + vx * off + ux * half, cy + vy * off + uy * half,
                    1.0f, SH_C_GRID, 185u);
    }

    /* Fixed tactical crosshair + axis graduation pips */
    mp_gfx_hline(fb, SH_RADAR_CX - SH_RADAR_R + 3, SH_RADAR_CY,
                 SH_RADAR_R * 2 - 6, SH_C_RING_DIM, 235u);
    mp_gfx_vline(fb, SH_RADAR_CX, SH_RADAR_CY - SH_RADAR_R + 3,
                 SH_RADAR_R * 2 - 6, SH_C_RING_DIM, 235u);
    for (int g = -5; g <= 5; ++g) {
        if (g == 0) continue;
        int d = g * 21;
        mp_gfx_vline(fb, SH_RADAR_CX + d, SH_RADAR_CY - 2, 5, SH_C_RING_MID, 190u);
        mp_gfx_hline(fb, SH_RADAR_CX - 2, SH_RADAR_CY + d, 5, SH_C_RING_MID, 190u);
    }

    /* 3 Concentric range rings: 2 dashed inner rings + solid armored outer ring */
    sh_draw_dashed_circle(fb, cx, cy, (float)SH_RADAR_R1, 20, 0.56f, 1.1f, SH_C_RING_MID, 225u);
    sh_draw_dashed_circle(fb, cx, cy, (float)SH_RADAR_R2, 32, 0.58f, 1.1f, SH_C_RING_MID, 235u);
    mp_gfx_stroke_circle(fb, cx, cy, rr, 1.6f, SH_C_RING_OUT, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, rr + 1.5f, 1.0f, SH_C_RING_HI, 110u);

    /* Rotating compass azimuth ticks around perimeter (every 15 deg) */
    for (int deg = 0; deg < 360; deg += 15) {
        float a = ((float)deg - disp_h) * SH_DEG2RAD_F;
        float tx = mp_sinf(a);
        float ty = -mp_cosf(a);
        bool card = (deg % 90 == 0);
        bool major = (deg % 30 == 0);
        float len = card ? 8.0f : (major ? 5.5f : 3.2f);
        float r0 = rr - len;
        uint16_t tcol = (deg == 0) ? SH_C_GOLD : (card ? SH_C_PHOSPHOR : SH_C_RING_HI);
        mp_gfx_line(fb, cx + tx * r0, cy + ty * r0, cx + tx * rr, cy + ty * rr,
                    card ? 1.6f : 1.0f, tcol, card ? 245u : 185u);
    }

    /* Sweeping translucent green phosphor radar cone + leading ray */
    sh_draw_radar_sweep(fb, st->sweep_rad);

    /* Rotating N / E / S / W cardinal letters cleanly tucked inside perimeter */
    static const char *const k_cards[4] = {"N", "E", "S", "W"};
    for (int c = 0; c < 4; ++c) {
        float a = ((float)(c * 90) - disp_h) * SH_DEG2RAD_F;
        float lx = cx + mp_sinf(a) * (rr - 17.5f);
        float ly = cy - mp_cosf(a) * (rr - 17.5f);
        mp_gfx_fill_circle(fb, lx, ly, 8.5f, SH_C_BG, 185u);
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)(lx - 11.0f), (int)(ly - 9.0f), 22,
                             MP_ALIGN_CENTER, k_cards[c],
                             (c == 0) ? SH_C_GOLD : SH_C_PHOSPHOR, 245u);
    }

    /* Dashed vector from center to currently locked target (hashed bearing; no AoA) */
    if (has_sel) {
        float sel_x = cx;
        float sel_y = cy;
        (void)sh_node_to_radar(st, sel_idx, &sel_x, &sel_y);
        if (!sh_is_collected(st, sel_idx)) {
            sh_draw_dashed_line(fb, cx, cy, sel_x, sel_y, 4.0f, 5.0f, 1.2f, SH_C_GOLD, 95u);
        }
    }

    /* Live Wi-Fi AP blips (ordinary first, locked target on top) */
    float t_sec = (float)st->elapsed_ms * 0.001f;
    for (int pass = 0; pass < 2; ++pass) {
        for (uint8_t i = 0u; i < cnt; ++i) {
            bool locked = (has_sel && i == sel_idx);
            if ((pass == 0 && locked) || (pass == 1 && !locked)) continue;

            const sh_real_node_t *rn = &st->nodes[i];
            const sh_node_dyn_t *nd = &rn->dyn;
            bool done = sh_is_collected(st, i);
            float bx = cx;
            float by = cy;
            bool in_scope = sh_node_to_radar(st, i, &bx, &by);

            if (nd->echo_t > 0.03f && !done) {
                float er = 10.0f + (1.0f - nd->echo_t) * 14.0f;
                uint8_t ea = (uint8_t)(nd->echo_t * 165.0f);
                mp_gfx_stroke_circle(fb, bx, by, er, 1.3f,
                                     locked ? SH_C_GOLD : SH_C_PHOSPHOR, ea);
            }

            if (done) {
                mp_gfx_fill_circle(fb, bx, by, 5.5f, SH_C_RING_DIM, 180u);
                mp_gfx_stroke_circle(fb, bx, by, 5.5f, 1.2f, SH_C_PHOSPHOR_SOFT, 200u);
            } else {
                float strength = mp_clampf((nd->rssi_ema + 86.0f) / 48.0f, 0.0f, 1.0f);
                float pulse_s = mp_sinf(t_sec * 4.4f + rn->phase_seed) * 1.1f;
                float br = (locked ? 10.2f : (7.0f + strength * 2.2f)) + pulse_s * 0.45f;
                uint8_t orb_a = in_scope ? 255u : 175u;
                uint8_t glow_a = (uint8_t)(locked ? (92.0f + pulse_s * 24.0f)
                                                  : (46.0f + strength * 38.0f));
                if (!in_scope) glow_a = (uint8_t)(glow_a / 2u);
                sh_draw_beacon_orb(fb, bx, by, br, rn->stars, orb_a, glow_a);
            }

            if (locked) {
                float b_sz = 16.5f + mp_sinf(t_sec * 5.0f) * 1.2f;
                sh_draw_reticle(fb, bx, by, b_sz, 5.5f,
                                done ? SH_C_PHOSPHOR_SOFT : SH_C_GOLD, 250u);
                if (nd->rssi_ema >= -54.0f) {
                    float pr = 19.0f + mp_sinf(t_sec * 6.0f) * 2.5f;
                    mp_gfx_stroke_circle(fb, bx, by, pr, 1.1f, SH_C_GOLD, 110u);
                }
                uint32_t lock_age = st->elapsed_ms - st->lock_pulse_ms;
                if (lock_age < 480u) {
                    float lp = sh_smoothstep((float)lock_age / 480.0f);
                    uint8_t la = (uint8_t)((1.0f - lp) * 200.0f);
                    if (la >= 6u) {
                        mp_gfx_stroke_circle(fb, bx, by, 12.0f + lp * 18.0f, 1.6f, SH_C_GOLD, la);
                    }
                }
            }
        }
    }

    if (cnt == 0u) {
        bool ble_timed_out = !is_wifi && st->scan_requested &&
                             (st->elapsed_ms - st->last_scan_req_ms) >= 4000u;
        const char *scope_msg = !is_wifi
            ? (!mp_ble_scan_supported()
                   ? (en ? "BLE scan off" : "BLE 扫描不可用")
                   : ((st->has_scan_result || ble_timed_out)
                          ? (en ? "No BLE found" : "未发现 BLE 设备")
                          : (en ? "Scanning BLE..." : "正在扫描 BLE...")))
            : (st->has_scan_result ? (en ? "No AP found" : "未发现热点")
                                   : (en ? "Scanning..." : "正在扫描..."));
        mp_font_draw_aligned(fb, MP_FONT_SM, SH_RADAR_CX - 90, SH_RADAR_CY + 24, 180,
                             MP_ALIGN_CENTER, scope_msg, SH_C_TEXT_SEC, 230u);
    }

    /* Directional center compass arrowhead */
    sh_draw_player_arrow(fb, cx, cy, st->north_up ? st->heading_deg : 0.0f,
                         false, st->geiger_flash);

    /* Minimal Flank Tactical Cues (100% clear of R=126 circle x=114..366) */
    char flank_l[32];
    snprintf(flank_l, sizeof(flank_l), "%02u %s", (unsigned)cnt, is_wifi ? "AP" : "BLE");
    mp_font_draw(fb, MP_FONT_SM, 22, 68, flank_l, SH_C_TEXT_SEC, 235u);

    char rng_s[32];
    snprintf(rng_s, sizeof(rng_s), "%dm", (int)(sh_active_range_m(st) + 0.5f));
    mp_font_draw_aligned(fb, MP_FONT_SM, 384, 68, 72, MP_ALIGN_RIGHT, rng_s, SH_C_TEXT_DIM, 235u);

    if (ctx && ctx->sensors && ctx->sensors->mag_valid) {
        mp_gfx_fill_circle(fb, 27.0f, 272.0f, 3.0f, SH_C_PHOSPHOR, 220u);
        mp_font_draw(fb, MP_FONT_SM, 36, 262, "MAG", SH_C_TEXT_DIM, 220u);
    } else {
        mp_gfx_fill_circle(fb, 27.0f, 272.0f, 2.5f, SH_C_TEXT_DIM, 180u);
        mp_font_draw(fb, MP_FONT_SM, 36, 262, en ? "MAN" : "手动", SH_C_TEXT_DIM, 200u);
    }
    mp_font_draw(fb, MP_FONT_SM, 22, 286, en ? "RSSI EST" : "RSSI 估算", SH_C_TEXT_DIM, 220u);

    const char *dir_mode = st->north_up ? (en ? "N-UP" : "正北") : (en ? "HDG" : "方向");
    mp_font_draw_aligned(fb, MP_FONT_SM, 376, 283, 80, MP_ALIGN_RIGHT, dir_mode,
                         SH_C_TEXT_DIM, 220u);

    /* 3. Target Readout Strip (y=322..386, hairline-framed, zero overlapping!) */
    mp_gfx_fill_round_rect(fb, 20, SH_STRIP_Y, 440, SH_STRIP_H, 10, SH_C_PANEL);
    mp_gfx_stroke_round_rect(fb, 20, SH_STRIP_Y, 440, SH_STRIP_H, 10, 1, SH_C_HAIRLINE, 255u);

    if (!has_sel) {
        bool ble_timed_out = !is_wifi && st->scan_requested &&
                             (st->elapsed_ms - st->last_scan_req_ms) >= 4000u;
        const char *st_title = !is_wifi
            ? (en ? "BLE Scanner" : "BLE 扫描")
            : (en ? "Wi-Fi Scanner" : "Wi-Fi 扫描");
        const char *st_sub = !is_wifi
            ? (!mp_ble_scan_supported()
                   ? (en ? "BLE observer disabled" : "BLE 扫描不可用")
                   : ((st->has_scan_result || ble_timed_out)
                          ? (en ? "Tap SCAN to refresh" : "点击下方重新扫描")
                          : (en ? "Scanning nearby beacons..." : "正在扫描附近蓝牙设备...")))
            : (st->has_scan_result ? (en ? "Tap SCAN to refresh" : "点击下方重新扫描")
                                   : (en ? "Waiting for real scan..." : "等待实时扫描结果..."));
        mp_font_draw_aligned(fb, MP_FONT_BODY, 34, SH_STRIP_Y + 6, 412, MP_ALIGN_LEFT,
                             st_title, SH_C_INK, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 34, SH_STRIP_Y + 36, 412, MP_ALIGN_LEFT,
                             st_sub, SH_C_TEXT_SEC, 255u);
    } else {
        const sh_real_node_t *sm = &st->nodes[sel_idx];
        const sh_node_dyn_t *sd = &sm->dyn;
        sh_draw_beacon_orb(fb, 38.0f, (float)(SH_STRIP_Y + 19), 8.2f, sm->stars, 255u, 36u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 52, SH_STRIP_Y + 6, 194, MP_ALIGN_LEFT,
                             sh_node_name(sm, en), SH_C_INK, 255u);

        int trend = sh_rssi_trend_dir(st);
        const char *trend_s = (trend > 0) ? (en ? "↑ CLOSER" : "↑ 靠近")
                            : ((trend < 0) ? (en ? "↓ FARTHER" : "↓ 远离")
                                           : (en ? "— STEADY" : "— 稳定"));
        uint16_t trend_c = (trend > 0) ? SH_C_GOLD
                         : ((trend < 0) ? SH_C_SPEC_CORAL : SH_C_TEXT_DIM);
        mp_font_draw_aligned(fb, MP_FONT_SM, 248, SH_STRIP_Y + 10, 96, MP_ALIGN_RIGHT,
                             trend_s, trend_c, 255u);

        char dist_s[24];
        char ch_s[16];
        char meta_s[96];
        sh_fmt_dist_m(dist_s, sizeof(dist_s), sd->dist_m);
        if (sm->is_ble) {
            snprintf(ch_s, sizeof(ch_s), "%s", sm->addr_type ? "RND" : "PUB");
        } else if (sm->ap.channel > 0u) {
            snprintf(ch_s, sizeof(ch_s), "CH %u", (unsigned)sm->ap.channel);
        } else {
            snprintf(ch_s, sizeof(ch_s), "CH --");
        }
        const char *id_part = sm->mac_suf[0] ? sm->mac_suf : (sm->ap.secured ? "SEC" : "OPEN");
        if (en) {
            snprintf(meta_s, sizeof(meta_s), "%s · %.8s · ~%.10s", ch_s, id_part, dist_s);
        } else {
            snprintf(meta_s, sizeof(meta_s), "%s · %.8s · 约 %.10s", ch_s, id_part, dist_s);
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, SH_STRIP_Y + 36, 266, MP_ALIGN_LEFT,
                             meta_s, SH_C_TEXT_SEC, 255u);

        int rssi_i = (int)(sd->rssi_ema - 0.5f);
        char rssi_num[32];
        snprintf(rssi_num, sizeof(rssi_num), "%d", rssi_i);
        const char *unit = " dBm";
        int unit_w = mp_font_measure(MP_FONT_SM, unit);
        int num_w = mp_font_measure(MP_TYPE_LABEL, rssi_num);
        int right_x = 448;
        mp_font_draw(fb, MP_FONT_SM, right_x - unit_w, SH_STRIP_Y + 11, unit, SH_C_TEXT_SEC, 255u);
        mp_font_draw(fb, MP_TYPE_LABEL, right_x - unit_w - num_w, SH_STRIP_Y + 6,
                     rssi_num, SH_C_GOLD, 255u);

        /* 32-sample live RSSI approach sparkline (x=304..448, y=356..382) */
        int sp_x = 304;
        int sp_y = SH_STRIP_Y + 34;
        int sp_w = 144;
        int sp_h = 24;
        mp_gfx_fill_round_rect(fb, sp_x, sp_y, sp_w, sp_h, 4, SH_C_BG);
        mp_gfx_stroke_round_rect(fb, sp_x, sp_y, sp_w, sp_h, 4, 1, SH_C_RING_DIM, 220u);
        mp_gfx_hline(fb, sp_x + 2, sp_y + sp_h / 2, sp_w - 4, SH_C_GRID, 180u);

        uint8_t hn = (st->rssi_hist_count <= SH_RSSI_HIST_LEN) ? st->rssi_hist_count : (uint8_t)SH_RSSI_HIST_LEN;
        uint16_t sp_col = (trend > 0) ? SH_C_GOLD : ((trend < 0) ? SH_C_SPEC_CORAL : SH_C_PHOSPHOR);
        if (hn >= 2u) {
            uint8_t start = (uint8_t)((st->rssi_hist_head + SH_RSSI_HIST_LEN - hn) % SH_RSSI_HIST_LEN);
            float prev_x = 0.0f, prev_y = 0.0f;
            for (uint8_t k = 0u; k < hn; ++k) {
                int8_t v = st->rssi_hist[(start + k) % SH_RSSI_HIST_LEN];
                float frac = mp_clampf(((float)v + 95.0f) / 60.0f, 0.05f, 0.95f);
                float px = (float)(sp_x + 4) + ((float)k / (float)(SH_RSSI_HIST_LEN - 1u)) * (float)(sp_w - 8);
                float py = (float)(sp_y + sp_h - 3) - frac * (float)(sp_h - 6);
                if (k > 0u) {
                    mp_gfx_line(fb, prev_x, prev_y, px, py, 1.6f, sp_col, 240u);
                }
                prev_x = px;
                prev_y = py;
            }
            mp_gfx_fill_circle(fb, prev_x, prev_y, 2.6f, sp_col, 255u);
            mp_gfx_fill_circle(fb, prev_x, prev_y, 1.2f, MP_C_WHITE, 255u);
        } else {
            float frac = mp_clampf((sd->rssi_ema + 95.0f) / 60.0f, 0.05f, 0.95f);
            float py = (float)(sp_y + sp_h - 3) - frac * (float)(sp_h - 6);
            mp_gfx_fill_circle(fb, (float)(sp_x + 6), py, 2.4f, sp_col, 240u);
        }
    }

    /* 4. 7-Star Orb Progress Strip (y=392..424) + Inline CTA */
    uint8_t got_cnt = sh_collected_count(st);
    for (uint8_t i = 0u; i < SH_ORB_SLOTS; ++i) {
        float ox = sh_slot_cx(i);
        float oy = (float)SH_ORBS_CY;
        bool flying_here = (st->cap_active && st->cap_star == (uint8_t)(i + 1u));
        if (i < got_cnt && !flying_here) {
            sh_draw_beacon_orb(fb, ox, oy, 12.2f, (uint8_t)(i + 1u), 255u, 44u);
        } else {
            mp_gfx_fill_circle(fb, ox, oy, 11.8f, SH_C_PANEL, 255u);
            sh_draw_dashed_circle(fb, ox, oy, 11.8f, 10, 0.55f, 1.1f, SH_C_RING_OUT, 220u);
            char sn[24];
            snprintf(sn, sizeof(sn), "%u", (unsigned)(i + 1u));
            mp_font_draw_aligned(fb, MP_FONT_SM, (int)(ox - 10.0f), (int)(oy - 9.0f), 20,
                                 MP_ALIGN_CENTER, sn, SH_C_TEXT_DIM, 235u);
        }
    }

    char prog_s[24];
    snprintf(prog_s, sizeof(prog_s), "%u/7", (unsigned)got_cnt);
    mp_font_draw_aligned(fb, MP_FONT_SM, 274, SH_ORBS_Y + 6, 48, MP_ALIGN_CENTER,
                         prog_s, (got_cnt == SH_ORB_SLOTS) ? SH_C_GOLD : SH_C_TEXT_SEC, 255u);

    /* Tactile CTA button (x=328..456, y=392..424) */
    const char *cta_lbl;
    uint16_t cta_bg;
    uint16_t cta_fg;
    uint16_t cta_bd;

    if (!has_sel) {
        cta_lbl = en ? "SCAN" : "扫描";
        cta_bg = mp_rgb565(0x143321u);
        cta_fg = SH_C_INK;
        cta_bd = SH_C_PHOSPHOR_SOFT;
    } else if (got_cnt >= SH_ORB_SLOTS) {
        cta_lbl = en ? "RESONATE" : "频谱共振";
        cta_bg = SH_C_GOLD;
        cta_fg = SH_C_DARK_INK;
        cta_bd = SH_C_GOLD;
    } else if (sh_is_collected(st, sel_idx)) {
        cta_lbl = en ? "NEXT ★" : "下一目标";
        cta_bg = SH_C_PANEL;
        cta_fg = SH_C_PHOSPHOR;
        cta_bd = SH_C_RING_OUT;
    } else if (st->nodes[sel_idx].dyn.rssi_ema >= -60.0f) {
        cta_lbl = en ? "CATCH ★" : "捕获 ★";
        cta_bg = SH_C_GOLD;
        cta_fg = SH_C_DARK_INK;
        cta_bd = SH_C_GOLD;
    } else {
        cta_lbl = en ? "CAPTURE" : "捕获";
        cta_bg = mp_rgb565(0x143321u);
        cta_fg = SH_C_INK;
        cta_bd = SH_C_PHOSPHOR_SOFT;
    }

    mp_gfx_fill_round_rect(fb, 328, SH_ORBS_Y, 128, SH_ORBS_H, 8, cta_bg);
    mp_gfx_stroke_round_rect(fb, 328, SH_ORBS_Y, 128, SH_ORBS_H, 8, 1, cta_bd, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 328, SH_ORBS_Y + 6, 128, MP_ALIGN_CENTER,
                         cta_lbl, cta_fg, 255u);

    /* 5. Capture FX layer on top of Radar & Orb strip */
    if (st->cap_active) {
        sh_render_capture_fx(fb, st, en);
    }

    /* 6. Flat Bottom Nav (y=432..470) */
    sh_draw_bottom_nav(fb, st->tab, en);
}

/* -------------------------------------------------------------------------- */
/* Tab 1 Renderer: 2.4GHz CH 1-13 Channel Spectrum Analyzer                   */
/* -------------------------------------------------------------------------- */
static int sh_spec_dbm_to_y(float dbm)
{
    float frac = mp_clampf((-dbm - 30.0f) / 65.0f, 0.0f, 1.0f);
    return SH_SPEC_Y0 + 6 + (int)(frac * (float)(SH_SPEC_H - 10) + 0.5f);
}

static float sh_spec_ch_to_x(float ch_pos)
{
    /* Maps ch_pos in [0.5 .. 13.5] across [SH_SPEC_X0 .. SH_SPEC_X0 + SH_SPEC_W] */
    float frac = (ch_pos - 0.5f) / 13.0f;
    return (float)SH_SPEC_X0 + frac * (float)SH_SPEC_W;
}

static void sh_render_tab_spectrum(mp_ctx_t *ctx, const signal_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx ? ctx->lang_en : false;
    uint8_t cnt = sh_active_count(st);
    uint8_t ch_cnt = sh_channel_ap_count(st);
    uint8_t best_ch = sh_recommend_channel(st);

    mp_canvas_clear(fb, SH_C_BG);

    /* 1. Slim Top Bar (y=0..48) */
    mp_compact_header_left(fb, en ? "Spectrum" : "频谱分析", 276, SH_C_INK);
    mp_font_draw_aligned(fb, MP_FONT_SM, 276, 17, 78, MP_ALIGN_RIGHT, "2.4GHz",
                         SH_C_PHOSPHOR, 255u);
    mp_gfx_vline(fb, 362, 20, 14, SH_C_RING_DIM, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 368, 17, 84, MP_ALIGN_RIGHT,
                         en ? "CLR PK" : "清峰值", SH_C_GOLD, 255u);
    mp_gfx_hline(fb, 0, SH_HDR_LINE_Y, MP_LCD_W, SH_C_HAIRLINE, 255u);

    /* 2. Full-Width 2.4GHz CH 1-13 Spectrum Graph (x=48..456, y=66..270) */
    int gx0 = SH_SPEC_X0;
    int gy0 = SH_SPEC_Y0;
    int gw = SH_SPEC_W;
    int gh = SH_SPEC_H;
    int gy_bot = gy0 + gh;

    mp_gfx_fill_rect(fb, gx0, gy0, gw, gh, SH_C_PANEL);

    /* Horizontal dBm grid lines & axis ticks (-30, -50, -70, -90 dBm) */
    static const int k_dbm_ticks[4] = {-30, -50, -70, -90};
    for (int t = 0; t < 4; ++t) {
        int ty = sh_spec_dbm_to_y((float)k_dbm_ticks[t]);
        mp_gfx_hline(fb, gx0, ty, gw, SH_C_GRID, 235u);
        char lbl[24];
        snprintf(lbl, sizeof(lbl), "%d", k_dbm_ticks[t]);
        mp_font_draw_aligned(fb, MP_FONT_SM, 4, ty - 9, 40, MP_ALIGN_RIGHT,
                             lbl, SH_C_TEXT_DIM, 235u);
    }

    /* Inspected channel caret indicator tucked cleanly above top graph border */
    {
        float icx = sh_spec_ch_to_x((float)st->inspect_ch);
        mp_gfx_fill_tri(fb, icx, (float)(gy0 - 2), icx - 4.5f, (float)(gy0 - 9),
                        icx + 4.5f, (float)(gy0 - 9), SH_C_GOLD, 240u);
    }

    /* Vertical channel grid lines for CH 1..13 */
    for (uint8_t c = 1u; c <= 13u; ++c) {
        int cx = (int)(sh_spec_ch_to_x((float)c) + 0.5f);
        bool canon = (c == 1u || c == 6u || c == 11u);
        bool is_insp = (c == st->inspect_ch);
        mp_gfx_vline(fb, cx, gy0, gh,
                     is_insp ? SH_C_GOLD_MID : (canon ? SH_C_RING_DIM : SH_C_GRID),
                     is_insp ? 140u : (canon ? 210u : 120u));
    }

    /* Live Noise Floor shaded base */
    int prev_nx = gx0;
    int prev_ny = gy_bot;
    for (int b = 0; b < SH_SPEC_BINS; ++b) {
        float ch_pos = 0.5f + ((float)b / (float)(SH_SPEC_BINS - 1)) * 13.0f;
        int sx = gx0 + b * 4;
        float nf = sh_noise_floor_at(st->elapsed_ms, ch_pos);
        int ny = sh_spec_dbm_to_y(nf);
        if (ny < gy_bot) {
            mp_gfx_fill_rect_a(fb, sx, ny, 4, gy_bot - ny, SH_C_SPEC_FLOOR, 210u);
        }
        if (b > 0) {
            mp_gfx_line(fb, (float)prev_nx, (float)prev_ny, (float)sx, (float)ny,
                        1.2f, SH_C_RING_HI, 200u);
        }
        prev_nx = sx;
        prev_ny = ny;
    }

    /* Overlapping Gaussian RF Channel Domes for real 2.4GHz Wi-Fi APs */
    static const uint32_t k_dome_rgb[7] = {
        0x83EC9Fu, 0x5EDAC8u, 0xB4EA82u, 0xF2A365u, 0x72DFB8u, 0x9BE888u, 0x76D8E4u
    };

    for (int pass = 0; pass < 2; ++pass) {
        for (uint8_t i = 0u; i < cnt; ++i) {
            uint8_t ich = st->nodes[i].ap.channel;
            if (ich < 1u || ich > 13u) continue;
            bool is_sel = (st->has_selection && i == st->selected_idx);
            if ((pass == 0 && is_sel) || (pass == 1 && !is_sel)) continue;

            float ap_ch = (float)ich;
            float ap_rssi = st->nodes[i].dyn.rssi_ema;
            uint16_t dcol = is_sel ? SH_C_GOLD : mp_rgb565(k_dome_rgb[i % 7u]);
            uint8_t fill_a = is_sel ? 52u : 28u;
            uint8_t line_a = is_sel ? 250u : 210u;

            float prev_dx = 0.0f;
            float prev_dy = (float)gy_bot;
            bool started = false;

            for (int b = 0; b < SH_SPEC_BINS; ++b) {
                float ch_pos = 0.5f + ((float)b / (float)(SH_SPEC_BINS - 1)) * 13.0f;
                if (sh_absf(ch_pos - ap_ch) > 3.6f) {
                    started = false;
                    continue;
                }
                float dbm = sh_ap_dome_dbm(ap_rssi, ap_ch, ch_pos);
                int sx = gx0 + b * 4;
                int sy = sh_spec_dbm_to_y(dbm);
                if (sy < gy_bot - 1) {
                    mp_gfx_fill_rect_a(fb, sx, sy, 4, gy_bot - sy, dcol, fill_a);
                }
                if (started) {
                    mp_gfx_line(fb, prev_dx, prev_dy, (float)sx, (float)sy,
                                is_sel ? 2.0f : 1.5f, dcol, line_a);
                }
                prev_dx = (float)sx;
                prev_dy = (float)sy;
                started = true;
            }

            /* Apex marker pip on each AP dome */
            float apex_x = sh_spec_ch_to_x(ap_ch);
            float apex_y = (float)sh_spec_dbm_to_y(ap_rssi);
            mp_gfx_fill_circle(fb, apex_x, apex_y, is_sel ? 4.0f : 2.6f, dcol, 255u);
            if (is_sel) {
                mp_gfx_stroke_circle(fb, apex_x, apex_y, 7.0f, 1.2f, SH_C_GOLD, 210u);
            }
        }
    }

    /* Peak-Hold Envelope Trace (golden crisp stepped curve) */
    if (st->spec_peak_init) {
        float px0 = (float)gx0;
        float py0 = (float)sh_spec_dbm_to_y(st->spec_peak[0]);
        for (int b = 1; b < SH_SPEC_BINS; ++b) {
            float px1 = (float)(gx0 + b * 4);
            float py1 = (float)sh_spec_dbm_to_y(st->spec_peak[b]);
            if ((b & 1) == 0) {
                mp_gfx_line(fb, px0, py0, px1, py1, 1.3f, SH_C_GOLD, 185u);
            }
            px0 = px1;
            py0 = py1;
        }
    }

    if (st->mode == SH_MODE_BLE) {
        mp_font_draw_aligned(fb, MP_FONT_SM, gx0, gy0 + 82, gw, MP_ALIGN_CENTER,
                             en ? "BLE hops CH 37/38/39" : "BLE 跳频广播 (37/38/39)",
                             SH_C_TEXT_SEC, 240u);
        mp_font_draw_aligned(fb, MP_FONT_SM, gx0, gy0 + 108, gw, MP_ALIGN_CENTER,
                             en ? "View RSSI in Radar / List" : "无单信道数据 · 请看雷达/档案",
                             SH_C_TEXT_DIM, 230u);
    } else if (ch_cnt == 0u) {
        mp_font_draw_aligned(fb, MP_FONT_SM, gx0, gy0 + 92, gw, MP_ALIGN_CENTER,
                             en ? "No 2.4GHz channel data" : "等待信道扫描...",
                             SH_C_TEXT_SEC, 235u);
    }

    /* Crisp graph border frame */
    mp_gfx_stroke_round_rect(fb, gx0, gy0, gw, gh, 4, 1, SH_C_HAIRLINE, 255u);

    /* X-axis full CH 1..13 channel labels (31.4px pitch, zero collisions) */
    for (uint8_t ch = 1u; ch <= 13u; ++ch) {
        int cx = (int)(sh_spec_ch_to_x((float)ch) + 0.5f);
        char ch_s[16];
        snprintf(ch_s, sizeof(ch_s), "%u", (unsigned)ch);
        uint16_t lc = (ch == best_ch) ? SH_C_GOLD
            : ((ch == 1u || ch == 6u || ch == 11u) ? SH_C_PHOSPHOR
               : ((ch == st->inspect_ch) ? SH_C_INK : SH_C_TEXT_DIM));
        mp_font_draw_aligned(fb, MP_FONT_SM, cx - 14, 275, 28, MP_ALIGN_CENTER, ch_s, lc, 255u);
    }

    /* 3. Cleanest-Channel Recommendation Strip (y=302..354) */
    mp_gfx_fill_round_rect(fb, 20, 302, 440, 52, 10, SH_C_PANEL);
    mp_gfx_stroke_round_rect(fb, 20, 302, 440, 52, 10, 1, SH_C_RING_OUT, 255u);

    char rec_title[48];
    char rec_sub[80];
    if (best_ch == 0u) {
        snprintf(rec_title, sizeof(rec_title), "%s", en ? "Best CH: --" : "推荐信道: --");
        snprintf(rec_sub, sizeof(rec_sub), "%s",
                 en ? "Awaiting channel scan" : "暂无 2.4GHz 信道数据");
    } else {
        int ov_best = 0, pk_best = -95, load_best = 0;
        sh_eval_channel(st, best_ch, &ov_best, &pk_best, &load_best);
        snprintf(rec_title, sizeof(rec_title),
                 en ? "Best CH: CH %u" : "推荐信道: CH %u", (unsigned)best_ch);
        snprintf(rec_sub, sizeof(rec_sub),
                 en ? "Cleanest · %d AP · %d dBm" : "干扰最低 · %d AP · %d dBm",
                 ov_best, pk_best);
    }
    mp_font_draw(fb, MP_FONT_BODY, 32, 305, rec_title,
                 (best_ch > 0u) ? SH_C_GOLD : SH_C_TEXT_DIM, 255u);
    mp_font_draw(fb, MP_FONT_SM, 32, 331, rec_sub, SH_C_TEXT_SEC, 255u);

    /* Right miniature 3-bar load visualizer for CH1 / CH6 / CH11 (tap to inspect) */
    static const uint8_t k_canon[3] = {1u, 6u, 11u};
    for (int i = 0; i < 3; ++i) {
        int bx = 358 + i * 32;
        int max_h = 30;
        mp_gfx_fill_round_rect(fb, bx, 310, 18, max_h, 3, SH_C_RING_DIM);
        if (best_ch > 0u) {
            int ov = 0, pk = -95, load = 0;
            sh_eval_channel(st, k_canon[i], &ov, &pk, &load);
            int bh = mp_clampi((load * max_h) / 100, 4, max_h);
            uint16_t bcol = (k_canon[i] == best_ch) ? SH_C_PHOSPHOR
                : ((load > 65) ? SH_C_SPEC_CORAL : SH_C_GOLD_MID);
            mp_gfx_fill_round_rect(fb, bx, 310 + (max_h - bh), 18, bh, 3, bcol);
        }
        if (k_canon[i] == st->inspect_ch) {
            mp_gfx_stroke_round_rect(fb, bx - 1, 309, 20, max_h + 2, 3, 1, SH_C_GOLD, 235u);
        }
    }

    /* 4. Inspected Channel Strongest AP Bar (y=362..424, tap -> lock & track on Radar) */
    int top_idx = sh_strongest_ap_on_ch(st, st->inspect_ch);
    mp_gfx_fill_round_rect(fb, 20, 362, 440, 62, 10, SH_C_PANEL);
    mp_gfx_stroke_round_rect(fb, 20, 362, 440, 62, 10, 1,
                             (top_idx >= 0) ? SH_C_GOLD_MID : SH_C_HAIRLINE, 235u);

    if (top_idx >= 0) {
        const sh_real_node_t *rn = &st->nodes[top_idx];
        sh_draw_beacon_orb(fb, 42.0f, 393.0f, 11.0f, rn->stars, 255u, 48u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 64, 368, 266, MP_ALIGN_LEFT,
                             sh_node_name(rn, en), SH_C_INK, 255u);
        char dist_s[20], sub_s[72];
        sh_fmt_dist_m(dist_s, sizeof(dist_s), rn->dyn.dist_m);
        int rssi_i = (int)(rn->dyn.rssi_ema - 0.5f);
        snprintf(sub_s, sizeof(sub_s),
                 en ? "CH %u Strongest · %d dBm · ~%s" : "CH %u 最强 · %d dBm · 约%s",
                 (unsigned)st->inspect_ch, rssi_i, dist_s);
        mp_font_draw_aligned(fb, MP_FONT_SM, 64, 398, 286, MP_ALIGN_LEFT,
                             sub_s, SH_C_TEXT_SEC, 255u);
        mp_gfx_fill_round_rect(fb, 362, 376, 86, 34, 8, SH_C_GOLD);
        mp_font_draw_aligned(fb, MP_FONT_SM, 362, 383, 86, MP_ALIGN_CENTER,
                             en ? "Track >" : "追踪 >", SH_C_DARK_INK, 255u);
    } else {
        char clr_t[48];
        snprintf(clr_t, sizeof(clr_t), en ? "CH %u · No AP detected" : "CH %u · 当前信道畅通无热点",
                 (unsigned)st->inspect_ch);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 32, 370, 416, MP_ALIGN_LEFT,
                             clr_t, SH_C_PHOSPHOR, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 399, 416, MP_ALIGN_LEFT,
                             en ? "Tap any channel dome above to inspect"
                                : "点按上方信道频谱检查最强热点",
                             SH_C_TEXT_DIM, 255u);
    }

    /* 5. Flat Bottom Nav (y=432..470) */
    sh_draw_bottom_nav(fb, st->tab, en);
}

/* -------------------------------------------------------------------------- */
/* Tab 2 Renderer: Scrollable 7-Node Signal Dossier                           */
/* -------------------------------------------------------------------------- */
static void sh_render_tab_dossier(mp_ctx_t *ctx, const signal_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx ? ctx->lang_en : false;
    uint8_t m = st->mode & 1u;
    bool is_wifi = (m == SH_MODE_WIFI);
    uint8_t got_cnt = sh_collected_count(st);

    mp_canvas_clear(fb, SH_C_BG);

    /* 1. Slim Top Bar (y=0..48) */
    mp_compact_header_left(fb, en ? "List" : "信号档案", 256, SH_C_INK);

    mp_font_draw_aligned(fb, MP_FONT_SM, 256, 17, 56, MP_ALIGN_CENTER, "Wi-Fi",
                         is_wifi ? SH_C_PHOSPHOR : SH_C_TEXT_DIM, 255u);
    if (is_wifi) mp_gfx_fill_rect(fb, 270, 39, 28, 2, SH_C_PHOSPHOR);
    mp_gfx_vline(fb, 315, 20, 14, SH_C_RING_DIM, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 318, 17, 46, MP_ALIGN_CENTER, "BLE",
                         !is_wifi ? SH_C_PHOSPHOR : SH_C_TEXT_DIM, 255u);
    if (!is_wifi) mp_gfx_fill_rect(fb, 329, 39, 24, 2, SH_C_PHOSPHOR);

    mp_gfx_vline(fb, 370, 20, 14, SH_C_RING_DIM, 220u);

    char star_hdr[32];
    snprintf(star_hdr, sizeof(star_hdr), "%u/7★", (unsigned)got_cnt);
    mp_font_draw_aligned(fb, MP_FONT_SM, 376, 17, 74, MP_ALIGN_RIGHT,
                         star_hdr, SH_C_GOLD, 255u);
    mp_gfx_hline(fb, 0, SH_HDR_LINE_Y, MP_LCD_W, SH_C_HAIRLINE, 255u);

    /* 2. Clipped Scrollable Flat Hairline List (y=50..431) */
    mp_rect_t saved_clip = fb->clip;
    mp_canvas_set_clip(fb, 0, SH_LIST_Y0, MP_LCD_W, SH_LIST_VIEW_H);

    uint8_t cnt = sh_active_count(st);
    int total_h = (int)cnt * SH_LIST_ROW_H;
    int max_scroll = (total_h > SH_LIST_VIEW_H) ? (total_h - SH_LIST_VIEW_H) : 0;
    int scroll = mp_clampi((int)st->list_scroll, 0, max_scroll);

    if (cnt == 0u) {
        bool ble_timed_out = !is_wifi && st->scan_requested &&
                             (st->elapsed_ms - st->last_scan_req_ms) >= 4000u;
        const char *msg = !is_wifi
            ? (!mp_ble_scan_supported()
                   ? (en ? "BLE scan unavailable" : "BLE 扫描不可用")
                   : ((st->has_scan_result || ble_timed_out)
                          ? (en ? "No BLE device found" : "未发现 BLE 设备")
                          : (en ? "Scanning BLE..." : "正在扫描 BLE...")))
            : (st->has_scan_result ? (en ? "No Wi-Fi AP found" : "未发现 Wi-Fi 热点")
                                   : (en ? "Scanning Wi-Fi..." : "正在扫描 Wi-Fi..."));
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 218, 432, MP_ALIGN_CENTER, msg, SH_C_TEXT_SEC, 255u);
        fb->clip = saved_clip;
        sh_draw_bottom_nav(fb, st->tab, en);
        return;
    }

    for (uint8_t i = 0u; i < cnt; ++i) {
        int ry = SH_LIST_Y0 + (int)i * SH_LIST_ROW_H - scroll;
        if (ry + SH_LIST_ROW_H < SH_LIST_Y0 || ry > SH_LIST_Y0 + SH_LIST_VIEW_H) continue;

        const sh_real_node_t *rn = &st->nodes[i];
        const sh_node_dyn_t *nd = &rn->dyn;
        bool locked = (st->has_selection && i == st->selected_idx);
        bool done = sh_is_collected(st, i);

        if (locked) {
            mp_gfx_fill_rect(fb, 0, ry, MP_LCD_W, SH_LIST_ROW_H - 1, SH_C_ROW_SEL);
            mp_gfx_fill_rect(fb, 18, ry + 11, 3, SH_LIST_ROW_H - 22, SH_C_GOLD);
        }

        if (done) {
            sh_draw_beacon_orb(fb, 44.0f, (float)(ry + 33), 13.0f, rn->stars, 255u, 45u);
        } else {
            sh_draw_beacon_orb(fb, 44.0f, (float)(ry + 33), 11.5f, rn->stars,
                               locked ? 245u : 170u, locked ? 65u : 0u);
        }

        mp_font_draw_aligned(fb, MP_FONT_BODY, 68, ry + 8, 254, MP_ALIGN_LEFT,
                             sh_node_name(rn, en), locked ? SH_C_GOLD : SH_C_INK, 255u);

        char dist_s[24];
        char ch_s[12];
        char sub_s[96];
        sh_fmt_dist_m(dist_s, sizeof(dist_s), nd->dist_m);
        if (rn->is_ble) {
            snprintf(ch_s, sizeof(ch_s), "%s", rn->addr_type ? "RND" : "PUB");
        } else if (rn->ap.channel > 0u) {
            snprintf(ch_s, sizeof(ch_s), "CH%u", (unsigned)rn->ap.channel);
        } else {
            snprintf(ch_s, sizeof(ch_s), "CH--");
        }
        const char *id_part = rn->mac_suf[0] ? rn->mac_suf : (rn->ap.secured ? "SEC" : "OPEN");
        const char *st_tag = done ? (en ? "GOT" : "已获") : (en ? "EST" : "估算");
        snprintf(sub_s, sizeof(sub_s), "%s · %.8s · %.10s · %.8s",
                 ch_s, id_part, dist_s, st_tag);
        mp_font_draw_aligned(fb, MP_FONT_SM, 68, ry + 38, 278, MP_ALIGN_LEFT,
                             sub_s, done ? SH_C_PHOSPHOR : SH_C_TEXT_SEC, 255u);

        /* Right: Tabular RSSI readout + 5-segment horizontal signal bar */
        int rssi_i = (int)(nd->rssi_ema - 0.5f);
        char rssi_s[32];
        snprintf(rssi_s, sizeof(rssi_s), "%d dBm", rssi_i);
        uint16_t rcol = (rssi_i >= -56) ? SH_C_GOLD
            : ((rssi_i >= -70) ? SH_C_PHOSPHOR : SH_C_TEXT_SEC);
        mp_font_draw_aligned(fb, MP_FONT_SM, 336, ry + 11, 114, MP_ALIGN_RIGHT,
                             rssi_s, rcol, 255u);

        int segs = mp_clampi((rssi_i + 90) / 10, 1, 5);
        for (int s = 0; s < 5; ++s) {
            int sx = 356 + s * 19;
            bool lit = (s < segs);
            mp_gfx_fill_round_rect(fb, sx, ry + 41, 15, 6, 2,
                                   lit ? rcol : SH_C_RING_DIM);
        }

        /* Crisp 1px row hairline */
        mp_gfx_hline(fb, 24, ry + SH_LIST_ROW_H - 1, 432, SH_C_RING_DIM, 220u);
    }

    fb->clip = saved_clip;

    /* Ultra-slim scroll indicator */
    if (max_scroll > 0) {
        int track_h = SH_LIST_VIEW_H - 16;
        int thumb_h = mp_clampi((track_h * SH_LIST_VIEW_H) / total_h, 42, track_h);
        int thumb_y = SH_LIST_Y0 + 8 + ((track_h - thumb_h) * scroll) / max_scroll;
        mp_gfx_fill_rect(fb, 464, SH_LIST_Y0 + 8, 2, track_h, SH_C_RING_DIM);
        mp_gfx_fill_rect(fb, 464, thumb_y, 2, thumb_h, SH_C_PHOSPHOR_SOFT);
    }

    /* 3. Flat Bottom Nav (y=432..470) */
    sh_draw_bottom_nav(fb, st->tab, en);
}

/* -------------------------------------------------------------------------- */
/* App Lifecycle Callbacks                                                    */
/* -------------------------------------------------------------------------- */
static void sh_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    signal_state_t *st = (signal_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));

    uint8_t init_tab = tab;
    if (ctx && init_tab == 0u && ctx->initial_tab <= 2u) {
        init_tab = ctx->initial_tab;
    }
    st->tab = (init_tab <= 2u) ? init_tab : SH_TAB_RADAR;
    st->mode = SH_MODE_WIFI;
    st->zoom_idx = 1u; /* 12m balanced scope */
    st->range_m = k_zoom_max_m[1];
    st->selected_idx = 0u;
    st->inspect_ch = 11u;
    st->heading_deg = (ctx && ctx->sensors && ctx->sensors->mag_valid)
        ? sh_norm_deg(ctx->sensors->mag_heading_deg) : 0.0f;
    st->sweep_rad = 0.72f;

    sh_request_scan(ctx, st);
    sh_poll_wifi_scan(ctx, st);
    sh_update_nodes(st, 0.0f, true);
    sh_update_spectrum_peaks(st, 0.0f);
}

static void sh_exit(mp_ctx_t *ctx, void *state)
{
    signal_state_t *st = (signal_state_t *)state;
    mp_ble_scan_stop();
    if (st) {
        st->ble_active = false;
        st->cap_active = false;
        st->radar_dragging = false;
        st->list_dragging = false;
        st->drag_moved = false;
        st->geiger_flash = 0.0f;
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void sh_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    signal_state_t *st = (signal_state_t *)state;
    if (!st) return;
    if (dt_ms > 100u) dt_ms = 100u;
    if (st->tab == SH_TAB_DOSSIER)
        mp_flick_tick(&st->flick, &st->list_scroll, dt_ms);
    else st->flick.running = false;
    st->elapsed_ms += dt_ms;
    float dt = (float)dt_ms * 0.001f;

    /* 1. Continuous phosphor sweep rotation */
    st->sweep_rad = sh_norm_rad(
        st->sweep_rad + (SH_TWO_PI_F / ((float)SH_SWEEP_PERIOD_MS * 0.001f)) * dt);

    /* 2. BMM150 Live Compass Heading + Manual Radar Drag */
    if (ctx && ctx->sensors && ctx->sensors->mag_valid) {
        float target_h = sh_norm_deg(ctx->sensors->mag_heading_deg + st->drag_hdg_offset);
        float err = sh_wrap_signed_180(target_h - st->heading_deg);
        st->heading_deg = sh_norm_deg(st->heading_deg + err * mp_clampf(dt * 9.0f, 0.0f, 1.0f));
    } else {
        float target_h = sh_norm_deg(st->drag_hdg_offset);
        float err = sh_wrap_signed_180(target_h - st->heading_deg);
        st->heading_deg = sh_norm_deg(st->heading_deg + err * mp_clampf(dt * 12.0f, 0.0f, 1.0f));
    }

    /* 3. Periodic real Wi-Fi / BLE scan refresh */
    if (st->mode == SH_MODE_WIFI) {
        if (!st->scan_requested || (st->elapsed_ms - st->last_scan_req_ms) >= SH_SCAN_INTERVAL_MS) {
            sh_request_scan(ctx, st);
        }
        sh_poll_wifi_scan(ctx, st);
    } else {
        if (!st->scan_requested) {
            sh_request_scan(ctx, st);
        }
        sh_poll_ble_scan(st);
    }

    /* 4. Update EMA-smoothed RSSI, 32-sample sparkline ring, sweep echoes & peak hold */
    sh_update_nodes(st, dt, false);
    sh_update_spectrum_peaks(st, dt);
    {
        uint8_t cnt_h = sh_active_count(st);
        if (cnt_h > 0u && st->has_selection && st->selected_idx < cnt_h &&
            (uint32_t)(st->elapsed_ms - st->rssi_hist_ms) >= 250u) {
            sh_rssi_hist_push(st, st->nodes[st->selected_idx].dyn.rssi_ema);
        }
    }

    /* 5. Decay Geiger visual flash */
    if (st->geiger_flash > 0.0f) {
        st->geiger_flash -= dt * 3.6f;
        if (st->geiger_flash < 0.0f) st->geiger_flash = 0.0f;
    }

    /* 6. Advance Capture FX or Signal Resonance Celebration */
    if (st->cap_active) {
        st->cap_ms += dt_ms;
        if (!st->cap_landed && st->cap_ms >= (SH_CAPTURE_DUR_MS * 82u) / 100u) {
            st->cap_landed = true;
            sh_haptic(ctx, MP_HAPTIC_CLICK);
            sh_tone(ctx, MP_WAVE_SINE, 1174.66f, 1567.98f, 90u, 0.22f);
        }
        if (st->cap_ms >= SH_CAPTURE_DUR_MS) {
            st->cap_active = false;
            if (sh_collected_count(st) >= SH_ORB_SLOTS) {
                st->resonance_active = true;
                st->resonance_ms = 0u;
                sh_haptic(ctx, MP_HAPTIC_HEAVY);
                sh_sfx(ctx, MP_SFX_SUCCESS);
                sh_tone(ctx, MP_WAVE_STRINGS, 392.0f, 784.0f, 420u, 0.28f);
            } else {
                sh_select_node(st, sh_next_uncaptured(st, st->cap_node_idx));
                st->lock_pulse_ms = st->elapsed_ms;
            }
        }
        return;
    }

    if (st->resonance_active) {
        st->resonance_ms += dt_ms;
        return;
    }

    /* 7. RSSI Proximity Geiger pulse (Tab 0 only, strictly from measured RSSI) */
    uint8_t cnt = sh_active_count(st);
    if (st->tab == SH_TAB_RADAR && cnt > 0u && st->has_selection && st->selected_idx < cnt) {
        uint8_t idx = st->selected_idx;
        if (!sh_is_collected(st, idx)) {
            const sh_node_dyn_t *nd = &st->nodes[idx].dyn;
            float prox = mp_clampf((nd->rssi_ema + 84.0f) / 44.0f, 0.0f, 1.0f);
            float period = 1350.0f - prox * 1050.0f;
            uint32_t period_ms = (uint32_t)mp_clampf(period, 260.0f, 1400.0f);

            st->geiger_accum_ms += dt_ms;
            if (st->geiger_accum_ms >= period_ms) {
                st->geiger_accum_ms = 0u;
                st->geiger_flash = 1.0f;
                if (nd->rssi_ema >= -54.0f) {
                    sh_haptic(ctx, MP_HAPTIC_TICK);
                    float hz = 960.0f + prox * 540.0f;
                    sh_tone(ctx, MP_WAVE_SINE, hz, hz * 1.06f, 34u, 0.11f);
                }
            }
        }
    }
}

static void sh_switch_tab(mp_ctx_t *ctx, signal_state_t *st, uint8_t next_tab)
{
    if (!st || next_tab > 2u || next_tab == st->tab) return;
    st->tab = next_tab;
    st->radar_dragging = false;
    st->list_dragging = false;
    st->tab_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    sh_sfx(ctx, MP_SFX_SWITCH);
    sh_haptic(ctx, MP_HAPTIC_TICK);
}

static void sh_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    signal_state_t *st = (signal_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_DOWN) mp_flick_begin(&st->flick, ev->now_ms);

    /* Two-finger pinch zoom (4m close-hunt <-> 25m wide) */
    if (ev->type == MP_INP_PINCH_BEGIN) {
        st->pinching = true;
        st->radar_dragging = false;
        st->list_dragging = false;
        st->drag_moved = false;
        st->pinch_base_m = sh_active_range_m(st);
        st->last_zoom_detent = (int16_t)(st->pinch_base_m * 0.5f + 0.5f);
        return;
    }
    if (ev->type == MP_INP_PINCH_UPDATE && st->pinching) {
        float scale = (ev->scale_q16 > 0u) ? ((float)ev->scale_q16 / 65536.0f) : 1.0f;
        scale = mp_clampf(scale, 0.25f, 4.0f);
        st->range_m = mp_clampf(st->pinch_base_m / scale, SH_RANGE_MIN_M, SH_RANGE_MAX_M);
        st->zoom_idx = (st->range_m <= 7.0f) ? 2u : ((st->range_m <= 16.0f) ? 1u : 0u);
        int16_t det = (int16_t)(st->range_m * 0.5f + 0.5f);
        if (det != st->last_zoom_detent) {
            st->last_zoom_detent = det;
            sh_haptic(ctx, MP_HAPTIC_SOFT);
        }
        return;
    }
    if (ev->type == MP_INP_PINCH_END || ev->type == MP_INP_CANCEL) {
        st->pinching = false;
        st->radar_dragging = false;
        st->list_dragging = false;
        if (ev->type == MP_INP_CANCEL) st->drag_moved = false;
        return;
    }

    /* Resonance Celebration Overlay owns input until dismissed or reset */
    if (st->resonance_active) {
        if (ev->type == MP_INP_BOOT_CLICK) {
            if (st->resonance_ms >= 500u) sh_reset_hunt(ctx, st);
            return;
        }
        if (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) {
            if (mp_compact_hit_back(ev->x, ev->y)) {
                if (ctx->go_home) ctx->go_home(ctx);
                return;
            }
            if (st->resonance_ms >= 500u) {
                sh_reset_hunt(ctx, st);
            }
        }
        return;
    }

    /* Physical BOOT key: Capture locked Signal Beacon (or jump to radar & capture) */
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab != SH_TAB_RADAR) {
            st->tab = SH_TAB_RADAR;
        }
        sh_trigger_capture(ctx, st);
        return;
    }

    /* Hardware interaction keys cycle locked target or switch tabs */
    if (ev->type == MP_INP_INTERACT_LEFT) {
        uint8_t cnt = sh_active_count(st);
        if (st->tab == SH_TAB_RADAR && cnt > 0u) {
            sh_select_node(st, (uint8_t)((st->selected_idx + cnt - 1u) % cnt));
            sh_haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab > 0u) {
            sh_switch_tab(ctx, st, (uint8_t)(st->tab - 1u));
        }
        return;
    }
    if (ev->type == MP_INP_INTERACT_RIGHT) {
        uint8_t cnt = sh_active_count(st);
        if (st->tab == SH_TAB_RADAR && cnt > 0u) {
            sh_select_node(st, (uint8_t)((st->selected_idx + 1u) % cnt));
            sh_haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab < 2u) {
            sh_switch_tab(ctx, st, (uint8_t)(st->tab + 1u));
        }
        return;
    }

    /* Reset drag_moved flag on every fresh touch-down so swipes never stall */
    if (ev->type == MP_INP_DOWN) {
        st->drag_moved = false;
    }

    /* Tab 0 Radar Ring Touch Drag (rotates compass heading smoothly) */
    if (st->tab == SH_TAB_RADAR && !st->cap_active) {
        if (ev->type == MP_INP_DOWN && ev->y >= 54 && ev->y < SH_STRIP_Y) {
            int dx = (int)ev->x - SH_RADAR_CX;
            int dy = (int)ev->y - SH_RADAR_CY;
            if (dx * dx + dy * dy <= (SH_RADAR_R + 18) * (SH_RADAR_R + 18)) {
                st->radar_dragging = true;
                st->drag_prev_ang = mp_atan2f((float)dy, (float)dx);
                return;
            }
        }
        if (ev->type == MP_INP_MOVE && st->radar_dragging) {
            float dx = (float)((int)ev->x - SH_RADAR_CX);
            float dy = (float)((int)ev->y - SH_RADAR_CY);
            if (dx * dx + dy * dy > 144.0f) {
                float cur_ang = mp_atan2f(dy, dx);
                float da_deg = sh_wrap_signed_180((cur_ang - st->drag_prev_ang) * SH_RAD2DEG_F);
                if (sh_absf(da_deg) > 0.6f) {
                    st->drag_moved = true;
                    st->drag_hdg_offset = sh_norm_deg(st->drag_hdg_offset - da_deg);
                    st->drag_prev_ang = cur_ang;
                }
            }
            return;
        }
        if (ev->type == MP_INP_UP && st->radar_dragging) {
            st->radar_dragging = false;
            return;
        }
    }

    /* Tab 2 Dossier Smooth Vertical Scroll */
    if (st->tab == SH_TAB_DOSSIER) {
        int total_h = (int)sh_active_count(st) * SH_LIST_ROW_H;
        int max_scroll = (total_h > SH_LIST_VIEW_H) ? (total_h - SH_LIST_VIEW_H) : 0;

        if (ev->type == MP_INP_DOWN && ev->y >= SH_LIST_Y0 && ev->y < SH_NAV_Y) {
            st->list_dragging = true;
            return;
        }
        if (ev->type == MP_INP_MOVE && st->list_dragging) {
            mp_flick_move(&st->flick, &st->list_scroll, st->list_scroll - ev->dy, max_scroll, ev->now_ms);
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

    /* Horizontal swipe between tabs (when not dragging radar ring) */
    if (ev->type == MP_INP_SWIPE_LEFT && !st->drag_moved) {
        if (st->tab < 2u) sh_switch_tab(ctx, st, (uint8_t)(st->tab + 1u));
        return;
    }
    if (ev->type == MP_INP_SWIPE_RIGHT && !st->drag_moved) {
        if (st->tab > 0u) sh_switch_tab(ctx, st, (uint8_t)(st->tab - 1u));
        return;
    }

    if (ev->type != MP_INP_TAP &&
        !(ev->type == MP_INP_DOUBLE_TAP && ctx->now_ms >= st->tab_switch_until)) {
        return;
    }

    bool was_drag = st->drag_moved;
    st->drag_moved = false;

    /* Shared Top-Left Back Chevron -> Return Home */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Shared Flat Bottom 3-Tab Bar (y=432..480) */
    int hit_tab = mp_compact_tab_at(ev->x, ev->y, 3);
    if (hit_tab >= 0) {
        sh_switch_tab(ctx, st, (uint8_t)hit_tab);
        return;
    }

    /* ---- Tab 0 (雷达) Tap Interactions ---- */
    if (st->tab == SH_TAB_RADAR) {
        /* Slim Top Bar: Wi-Fi | BLE | Zoom | Heading mode */
        if (ev->y < 54) {
            if (ev->x >= 204 && ev->x < 270) {
                sh_set_mode(ctx, st, SH_MODE_WIFI);
                return;
            }
            if (ev->x >= 270 && ev->x < 322) {
                sh_set_mode(ctx, st, SH_MODE_BLE);
                return;
            }
            if (ev->x >= 322 && ev->x < 382) {
                st->zoom_idx = (uint8_t)((st->zoom_idx + 1u) % 3u);
                st->range_m = k_zoom_max_m[st->zoom_idx];
                sh_sfx(ctx, MP_SFX_TAP);
                sh_haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (ev->x >= 382) {
                st->north_up = !st->north_up;
                sh_sfx(ctx, MP_SFX_TAP);
                sh_haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            return;
        }

        /* Bottom-right scope flank N-UP/HDG label also toggles north_up */
        if (ev->x >= 370 && ev->y >= 274 && ev->y < SH_STRIP_Y) {
            st->north_up = !st->north_up;
            sh_sfx(ctx, MP_SFX_TAP);
            sh_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* 捕获 CTA button (x=324..462, y=388..430) */
        if (mp_ui_hit_rect(ev->x, ev->y, 324, 388, 138, 42)) {
            sh_trigger_capture(ctx, st);
            return;
        }

        /* Tapping a slot in the 7-Star Orb Strip locks that AP when scanned */
        if (ev->y >= 388 && ev->y < SH_NAV_Y && ev->x >= 22 && ev->x < 280) {
            uint8_t cnt = sh_active_count(st);
            int slot = mp_clampi((ev->x - 22) / 36, 0, (int)SH_ORB_SLOTS - 1);
            if ((uint8_t)slot < cnt) {
                sh_select_node(st, (uint8_t)slot);
                st->lock_pulse_ms = st->elapsed_ms;
                sh_sfx(ctx, MP_SFX_TAP);
                sh_haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }

        /* Tapping Target Readout Strip (y=322..386) jumps to Dossier */
        if (ev->y >= SH_STRIP_Y && ev->y < SH_STRIP_Y + SH_STRIP_H) {
            sh_switch_tab(ctx, st, SH_TAB_DOSSIER);
            return;
        }

        /* Tap on Radar Scope: Lock nearest blip, or tap center to rescan */
        if (ev->y >= 54 && ev->y < SH_STRIP_Y) {
            uint8_t cnt = sh_active_count(st);
            int best_idx = -1;
            float best_d2 = 36.0f * 36.0f;
            for (uint8_t i = 0u; i < cnt; ++i) {
                float bx = 0.0f, by = 0.0f;
                (void)sh_node_to_radar(st, i, &bx, &by);
                float dx = (float)ev->x - bx;
                float dy = (float)ev->y - by;
                float d2 = dx * dx + dy * dy;
                if (d2 <= best_d2) {
                    best_d2 = d2;
                    best_idx = (int)i;
                }
            }
            if (best_idx >= 0) {
                if (st->has_selection && (uint8_t)best_idx == st->selected_idx && ev->type == MP_INP_DOUBLE_TAP) {
                    sh_trigger_capture(ctx, st);
                } else {
                    sh_select_node(st, (uint8_t)best_idx);
                    st->lock_pulse_ms = st->elapsed_ms;
                    sh_haptic(ctx, MP_HAPTIC_TICK);
                    sh_tone(ctx, MP_WAVE_SINE, 1046.5f, 1244.5f, 40u, 0.14f);
                }
                return;
            }

            /* Tap near center arrowhead -> trigger fresh Wi-Fi scan */
            int cdx = (int)ev->x - SH_RADAR_CX;
            int cdy = (int)ev->y - SH_RADAR_CY;
            if (cdx * cdx + cdy * cdy <= 32 * 32) {
                sh_request_scan(ctx, st);
                st->geiger_flash = 0.9f;
                sh_haptic(ctx, MP_HAPTIC_SOFT);
            }
        }
    } else if (st->tab == SH_TAB_SPECTRUM) {
        /* Top-right 清峰值 resets peak-hold trace */
        if (ev->y < 54 && ev->x >= 352) {
            st->spec_peak_init = false;
            sh_update_spectrum_peaks(st, 0.0f);
            sh_sfx(ctx, MP_SFX_TAP);
            sh_haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        /* Tap on Spectrum Graph inspects closest channel 1..13 */
        if (ev->y >= SH_SPEC_Y0 && ev->y <= 296 && ev->x >= SH_SPEC_X0 && ev->x <= SH_SPEC_X0 + SH_SPEC_W) {
            float frac = (float)(ev->x - SH_SPEC_X0) / (float)SH_SPEC_W;
            int ch = mp_clampi((int)(0.5f + frac * 13.0f + 0.5f), 1, 13);
            st->inspect_ch = (uint8_t)ch;
            sh_sfx(ctx, MP_SFX_TAP);
            sh_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Tap Best CH card (left) or CH1/CH6/CH11 load bars (right, x>=350) */
        if (ev->y >= 302 && ev->y <= 356 && ev->x >= 20 && ev->x <= 460) {
            if (ev->x >= 350) {
                static const uint8_t k_c3[3] = {1u, 6u, 11u};
                int col = mp_clampi((ev->x - 350) / 34, 0, 2);
                st->inspect_ch = k_c3[col];
                sh_sfx(ctx, MP_SFX_TAP);
                sh_haptic(ctx, MP_HAPTIC_TICK);
            } else {
                uint8_t rec = sh_recommend_channel(st);
                if (rec > 0u) {
                    st->inspect_ch = rec;
                    sh_sfx(ctx, MP_SFX_TAP);
                    sh_haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        }
        /* Tap bottom Strongest AP Bar (y=362..424) -> lock AP and jump straight to Radar! */
        if (ev->y >= 362 && ev->y < SH_NAV_Y) {
            int top_idx = sh_strongest_ap_on_ch(st, st->inspect_ch);
            if (top_idx >= 0) {
                sh_select_node(st, (uint8_t)top_idx);
                st->lock_pulse_ms = st->elapsed_ms;
                st->tab = SH_TAB_RADAR;
                st->tab_switch_until = ctx->now_ms + 360u;
                sh_haptic(ctx, MP_HAPTIC_CLICK);
                sh_tone(ctx, MP_WAVE_SINE, 1046.5f, 1318.5f, 45u, 0.16f);
            } else {
                sh_haptic(ctx, MP_HAPTIC_SOFT);
                if (ctx->toast) {
                    ctx->toast(ctx, ctx->lang_en ? "No AP on this channel" : "该信道暂无热点");
                }
            }
        }
    } else {
        /* Tab 2 Dossier: Top-bar Wi-Fi | BLE switch */
        if (ev->y < 54) {
            if (ev->x >= 250 && ev->x < 316) {
                sh_set_mode(ctx, st, SH_MODE_WIFI);
                return;
            }
            if (ev->x >= 316 && ev->x < 372) {
                sh_set_mode(ctx, st, SH_MODE_BLE);
                return;
            }
            return;
        }

        /* Tap any Dossier row -> lock target on radar and jump straight to Tab 0! */
        if (!was_drag && ev->y >= SH_LIST_Y0 && ev->y < SH_NAV_Y) {
            int rel_y = ev->y - SH_LIST_Y0 + (int)st->list_scroll;
            if (rel_y >= 0) {
                int row = rel_y / SH_LIST_ROW_H;
                if (row >= 0 && row < (int)sh_active_count(st)) {
                    sh_select_node(st, (uint8_t)row);
                    st->lock_pulse_ms = st->elapsed_ms;
                    st->tab = SH_TAB_RADAR;
                    st->tab_switch_until = ctx->now_ms + 360u;
                    sh_haptic(ctx, MP_HAPTIC_CLICK);
                    sh_tone(ctx, MP_WAVE_SINE, 1046.5f, 1318.5f, 45u, 0.16f);
                }
            }
        }
    }
}

static bool sh_back(mp_ctx_t *ctx, void *state)
{
    signal_state_t *st = (signal_state_t *)state;
    if (!st) return false;
    if (st->resonance_active) {
        sh_reset_hunt(ctx, st);
        return true;
    }
    return false;
}

static void sh_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const signal_state_t *st = (const signal_state_t *)state;
    if (!st || !fb) return;

    if (st->resonance_active) {
        sh_render_resonance_overlay(fb, st, ctx ? ctx->lang_en : false);
        return;
    }

    if (st->tab == SH_TAB_SPECTRUM) {
        sh_render_tab_spectrum(ctx, st, fb);
    } else if (st->tab == SH_TAB_DOSSIER) {
        sh_render_tab_dossier(ctx, st, fb);
    } else {
        sh_render_tab_radar(ctx, st, fb);
    }
}

static void save_session(void *dst, const void *state)
{
    signal_state_t *v = dst;
    memcpy(dst, state, sizeof(signal_state_t));
    v->flick = (mp_flick_t){0};
    v->radar_dragging = v->list_dragging = v->drag_moved = false;
    v->scan_requested = false;
    v->ble_active = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(signal_state_t));
}

const mp_app_desc_t mp_app_score = {
    .id = MP_APP_SCORE,
    .slug = "signal",
    .name_zh = "信号雷达",
    .name_en = "Signal",
    .icon = MP_ICO_SCORE,
    .page = 2,
    .slot = 5,
    .flags = MP_APP_FLAG_PINCH,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(signal_state_t),
    .on_enter = sh_enter,
    .on_exit = sh_exit,
    .on_input = sh_input,
    .on_tick = sh_tick,
    .on_render = sh_render,
    .on_back = sh_back,
};
