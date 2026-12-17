// SPDX-License-Identifier: Apache-2.0
/**
 * Mosaico Pocket Embedded Computer Vision Engine
 *
 * Ported and extended from hello-mosaico/components/mosaico_vision:
 *   1. Adaptive 3-Gaussian RGB Mixture Background Subtraction (factory_motion_bg.c)
 *      with border-ring affine exposure/AWB fit, adaptive noise calibration,
 *      half-pixel camera-shake registration, local edge-interpolation tolerance,
 *      and IMU handheld motion gating (factory_imu.c).
 *   2. Morphological 3x3 clean mask, 8-connected BFS region extraction, proximity
 *      merging, and temporally smoothed multi-target tracking (factory_vision.c).
 *   3. Aperture-averaged RGB565 -> HSV/HSL colorimetry, 11x11 4x loupe capture,
 *      chroma/dominance color-block matching, and perceptual ZH/EN color naming.
 *   4. Multi-object salient foreground & geometric shape/pattern/sharpness/edge
 *      scene recognition pipeline (Vision Lab).
 * Strictly zero heap allocation, zero double-precision math, zero UBSan.
 */
#pragma once

#include "mp_gfx.h"
#include "mp_theme.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Grid dimensions tuned to fit cleanly inside MP_APP_STATE_ARENA_BYTES (64 KiB) */
#define MP_VIS_MOT_W          40u
#define MP_VIS_MOT_H          30u
#define MP_VIS_MOT_N          (MP_VIS_MOT_W * MP_VIS_MOT_H)

#define MP_VIS_OBJ_W          80u
#define MP_VIS_OBJ_H          60u
#define MP_VIS_OBJ_N          (MP_VIS_OBJ_W * MP_VIS_OBJ_H)

#define MP_VIS_MAX_BOXES      4u
#define MP_VIS_CANDIDATES     12u
#define MP_VIS_BG_WEIGHT      45875u /* 70% cumulative GMM weight threshold */
#define MP_VIS_LOUPE_N        11u    /* 11x11 sampled patch for 4x pixel loupe */

typedef enum {
    MP_VIS_STATUS_READY = 0,
    MP_VIS_STATUS_LEARNING,
    MP_VIS_STATUS_SCENE_CHANGED,
    MP_VIS_STATUS_UNAVAILABLE,
} mp_vis_status_t;

typedef enum {
    MP_VIS_SHAPE_OBJECT = 0,
    MP_VIS_SHAPE_SPHERE,
    MP_VIS_SHAPE_BLOCK,
    MP_VIS_SHAPE_BAR,
    MP_VIS_SHAPE_PATTERN,
} mp_vis_shape_t;

typedef enum {
    MP_VIS_TONE_NEUTRAL = 0,
    MP_VIS_TONE_WARM,
    MP_VIS_TONE_COOL,
} mp_vis_tone_t;

typedef struct {
    uint16_t x, y, w, h;
    uint8_t activity_pct;
} mp_vis_box_t;

typedef struct {
    mp_vis_status_t status;
    uint8_t box_count;
    mp_vis_box_t boxes[MP_VIS_MAX_BOXES];
    float motion_pct;
    uint8_t imu_motion_level; /* 0=still, 1=handheld, 2=rapid shake */
} mp_vis_motion_result_t;

typedef struct {
    uint16_t x, y, w, h;
    uint32_t rgb888;
    uint8_t r, g, b;
    uint16_t hue;
    uint8_t sat, val;
    mp_vis_shape_t shape;
    uint8_t confidence; /* 50..99 */
    uint8_t area_pct;   /* 1..100 */
    uint8_t edge_pct;
} mp_vis_obj_t;

typedef struct {
    bool valid;
    uint8_t obj_count;
    mp_vis_obj_t objs[MP_VIS_MAX_BOXES];
    uint8_t mean_luma;       /* 0..255 */
    uint8_t contrast_score;  /* 0..100 */
    uint8_t sharpness_score; /* 0..100 (Laplacian focus metric) */
    uint8_t edge_density;    /* 0..100 */
    int8_t ev_x10;           /* -20..+20 tenths EV */
    mp_vis_tone_t tone;
    uint32_t dom_rgb888;
    uint16_t dom_hue;
    uint8_t dom_sat, dom_val;
    uint8_t hist16[16];      /* Normalized 0..100 per luminance bin */
    uint8_t scene_kind;      /* 0=minimal, 1=multi-obj, 2=pattern/text, 3=low-light, 4=vivid-color */
} mp_vis_scene_report_t;

typedef struct {
    uint32_t rgb888;
    uint8_t r, g, b;
    uint16_t h; /* 0..359 */
    uint8_t s;  /* 0..100 HSV saturation */
    uint8_t v;  /* 0..100 HSV value */
    uint8_t l;  /* 0..100 HSL lightness */
    mp_vis_tone_t tone;
    uint16_t kelvin_est;
    uint16_t loupe[MP_VIS_LOUPE_N * MP_VIS_LOUPE_N];
    uint8_t match_count;
    mp_vis_box_t match_boxes[2];
} mp_vis_color_result_t;

/* Ported from hello-mosaico/components/mosaico_vision/include/factory_imu.h */
typedef struct {
    bool initialized;
    bool moving;
    bool settling;
    int16_t accel_mg[3];
    uint32_t moving_until_ms;
    uint32_t settling_until_ms;
} mp_vis_imu_motion_t;

/* Ported from hello-mosaico/components/mosaico_vision/factory_motion_bg.h */
typedef struct {
    uint16_t mean[3];   /* RGB means in Q8.8 */
    uint16_t variance;  /* Variance in Q8.8 */
    uint16_t weight;    /* Weights sum to 65535 */
} mp_vis_gaussian_t;

typedef struct {
    mp_vis_gaussian_t models[MP_VIS_MOT_N][3];
    union {
        uint8_t rg[MP_VIS_MOT_N * 2u];
        uint16_t queue[MP_VIS_MOT_N];
    } scratch;
    uint8_t previous[MP_VIS_MOT_N][3];
    uint8_t gray[MP_VIS_MOT_N];
    uint8_t prev_gray[MP_VIS_MOT_N];
    uint8_t flags[MP_VIS_MOT_N];
    uint8_t mask[MP_VIS_MOT_N];
    uint8_t current[MP_VIS_MOT_N];
    uint8_t activity[MP_VIS_MOT_N];
    bool initialized;
    bool camera_moving;
    int8_t remainder_x;
    int8_t remainder_y;
    uint16_t noise_variance;
    uint16_t activity_threshold;
    uint8_t observations;
} mp_vis_motion_bg_t;

typedef struct {
    uint8_t r[MP_VIS_OBJ_N];
    uint8_t g[MP_VIS_OBJ_N];
    uint8_t b[MP_VIS_OBJ_N];
    uint8_t luma[MP_VIS_OBJ_N];
    uint8_t flags[MP_VIS_OBJ_N];
    uint8_t mask[MP_VIS_OBJ_N];
    uint8_t work[MP_VIS_OBJ_N];
    uint16_t queue[MP_VIS_OBJ_N];
} mp_vis_obj_scratch_t;

typedef struct {
    int l, t, r, b;
    unsigned area, moving, support;
} mp_vis_region_t;

typedef struct {
    mp_vis_region_t box;
    uint8_t hits;
    uint8_t misses;
} mp_vis_track_t;

/* Shared caller-owned vision workspace (fits cleanly inside cam_state_t <= 64 KiB) */
typedef struct {
    union {
        mp_vis_motion_bg_t mot;
        mp_vis_obj_scratch_t obj;
    } u;
    mp_vis_track_t tracks[MP_VIS_MAX_BOXES];
    mp_vis_imu_motion_t imu_mot;
    uint32_t last_mot_ms;
    uint32_t last_obj_ms;
    unsigned last_w;
    unsigned last_h;
    uint8_t active_mode; /* 0=none, 1=motion, 2=color, 3=vision */
    bool mot_ready;
} mp_vis_engine_t;

static inline int mp_vis_abs(int v) { return v < 0 ? -v : v; }
static inline int mp_vis_min(int a, int b) { return a < b ? a : b; }
static inline int mp_vis_max(int a, int b) { return a > b ? a : b; }
static inline int mp_vis_clip(int v, int lo, int hi) { return mp_vis_min(hi, mp_vis_max(lo, v)); }

static inline void mp_vis_reset(mp_vis_engine_t *e)
{
    if (!e) return;
    e->active_mode = 0u;
    e->mot_ready = false;
    e->u.mot.initialized = false;
    memset(e->tracks, 0, sizeof(e->tracks));
    memset(&e->imu_mot, 0, sizeof(e->imu_mot));
}

static inline void mp_vis_reset_motion(mp_vis_engine_t *e)
{
    if (!e) return;
    if (e->active_mode == 1u) {
        memset(e->u.mot.flags, 0, sizeof(e->u.mot.flags));
        memset(e->u.mot.activity, 0, sizeof(e->u.mot.activity));
    }
    e->mot_ready = false;
    e->u.mot.initialized = false;
    memset(e->tracks, 0, sizeof(e->tracks));
}

/* ---------- 1. IMU Camera Motion Gating (from factory_imu.c) ---------- */

static unsigned mp_vis_imu_camera_motion(mp_vis_imu_motion_t *s, bool available,
                                         float ax_g, float ay_g, float az_g,
                                         float gx_dps, float gy_dps, float gz_dps,
                                         uint32_t now_ms)
{
    if (!s || !available) {
        if (s) s->initialized = s->moving = s->settling = false;
        return 0u;
    }
    int16_t accel[3] = {
        (int16_t)mp_vis_clip((int)(ax_g * 1000.0f), -32000, 32000),
        (int16_t)mp_vis_clip((int)(ay_g * 1000.0f), -32000, 32000),
        (int16_t)mp_vis_clip((int)(az_g * 1000.0f), -32000, 32000),
    };
    int16_t gyro[3] = {
        (int16_t)mp_vis_clip((int)(gx_dps * 10.0f), -32000, 32000),
        (int16_t)mp_vis_clip((int)(gy_dps * 10.0f), -32000, 32000),
        (int16_t)mp_vis_clip((int)(gz_dps * 10.0f), -32000, 32000),
    };
    int spin = 0;
    int change = 0;
    for (unsigned i = 0u; i < 3u; ++i) {
        int g = mp_vis_abs((int)gyro[i]);
        if (g > spin) spin = g;
        int d = mp_vis_abs((int)accel[i] - (int)s->accel_mg[i]);
        if (s->initialized && d > change) change = d;
        s->accel_mg[i] = accel[i];
    }
    s->initialized = true;
    if (spin >= 12 || change >= 35) {
        s->moving = true;
        s->moving_until_ms = now_ms + 220u;
    }
    if (spin >= 120 || change >= 180) {
        s->settling = true;
        s->settling_until_ms = now_ms + 180u;
    }
    if (s->moving && (int32_t)(now_ms - s->moving_until_ms) >= 0) s->moving = false;
    if (s->settling && (int32_t)(now_ms - s->settling_until_ms) >= 0) s->settling = false;
    return s->settling ? 2u : (s->moving ? 1u : 0u);
}

/* ---------- 2. Colorimetry & Perceptual Naming ---------- */

/* Q24 ceiling reciprocal LUT for exact division-free /d and /hi (d, hi in 1..255; Flash .rodata). */
static const uint32_t k_vis_rcp24[256] = {
    0x0000000u, 0x1000000u, 0x0800000u, 0x0555556u, 0x0400000u, 0x0333334u, 0x02AAAABu, 0x024924Au,
    0x0200000u, 0x01C71C8u, 0x019999Au, 0x01745D2u, 0x0155556u, 0x013B13Cu, 0x0124925u, 0x0111112u,
    0x0100000u, 0x00F0F10u, 0x00E38E4u, 0x00D7944u, 0x00CCCCDu, 0x00C30C4u, 0x00BA2E9u, 0x00B2165u,
    0x00AAAABu, 0x00A3D71u, 0x009D89Eu, 0x0097B43u, 0x0092493u, 0x008D3DDu, 0x0088889u, 0x0084211u,
    0x0080000u, 0x007C1F1u, 0x0078788u, 0x0075076u, 0x0071C72u, 0x006EB3Fu, 0x006BCA2u, 0x006906Au,
    0x0066667u, 0x0063E71u, 0x0061862u, 0x005F418u, 0x005D175u, 0x005B05Cu, 0x00590B3u, 0x0057263u,
    0x0055556u, 0x0053979u, 0x0051EB9u, 0x0050506u, 0x004EC4Fu, 0x004D488u, 0x004BDA2u, 0x004A791u,
    0x004924Au, 0x0047DC2u, 0x00469EFu, 0x00456C8u, 0x0044445u, 0x004325Du, 0x0042109u, 0x0041042u,
    0x0040000u, 0x003F040u, 0x003E0F9u, 0x003D227u, 0x003C3C4u, 0x003B5CDu, 0x003A83Bu, 0x0039B0Bu,
    0x0038E39u, 0x00381C1u, 0x00375A0u, 0x00369D1u, 0x0035E51u, 0x003531Eu, 0x0034835u, 0x0033D92u,
    0x0033334u, 0x0032917u, 0x0031F39u, 0x0031598u, 0x0030C31u, 0x0030304u, 0x002FA0Cu, 0x002F14Au,
    0x002E8BBu, 0x002E05Du, 0x002D82Eu, 0x002D02Eu, 0x002C85Au, 0x002C0B1u, 0x002B932u, 0x002B1DBu,
    0x002AAABu, 0x002A3A1u, 0x0029CBDu, 0x00295FBu, 0x0028F5Du, 0x00288E0u, 0x0028283u, 0x0027C46u,
    0x0027628u, 0x0027028u, 0x0026A44u, 0x002647Du, 0x0025ED1u, 0x0025940u, 0x00253C9u, 0x0024E6Bu,
    0x0024925u, 0x00243F7u, 0x0023EE1u, 0x00239E1u, 0x00234F8u, 0x0023024u, 0x0022B64u, 0x00226BAu,
    0x0022223u, 0x0021D9Fu, 0x002192Fu, 0x00214D1u, 0x0021085u, 0x0020C4Au, 0x0020821u, 0x0020409u,
    0x0020000u, 0x001FC08u, 0x001F820u, 0x001F447u, 0x001F07Du, 0x001ECC1u, 0x001E914u, 0x001E574u,
    0x001E1E2u, 0x001DE5Eu, 0x001DAE7u, 0x001D77Cu, 0x001D41Eu, 0x001D0CCu, 0x001CD86u, 0x001CA4Cu,
    0x001C71Du, 0x001C3F9u, 0x001C0E1u, 0x001BDD3u, 0x001BAD0u, 0x001B7D7u, 0x001B4E9u, 0x001B204u,
    0x001AF29u, 0x001AC58u, 0x001A98Fu, 0x001A6D1u, 0x001A41Bu, 0x001A16Eu, 0x0019EC9u, 0x0019C2Eu,
    0x001999Au, 0x001970Fu, 0x001948Cu, 0x0019210u, 0x0018F9Du, 0x0018D31u, 0x0018ACCu, 0x001886Fu,
    0x0018619u, 0x00183CAu, 0x0018182u, 0x0017F41u, 0x0017D06u, 0x0017AD3u, 0x00178A5u, 0x001767Eu,
    0x001745Eu, 0x0017243u, 0x001702Fu, 0x0016E20u, 0x0016C17u, 0x0016A14u, 0x0016817u, 0x001661Fu,
    0x001642Du, 0x0016240u, 0x0016059u, 0x0015E76u, 0x0015C99u, 0x0015AC1u, 0x00158EEu, 0x001571Fu,
    0x0015556u, 0x0015391u, 0x00151D1u, 0x0015016u, 0x0014E5Fu, 0x0014CACu, 0x0014AFEu, 0x0014954u,
    0x00147AFu, 0x001460Du, 0x0014470u, 0x00142D7u, 0x0014142u, 0x0013FB1u, 0x0013E23u, 0x0013C9Au,
    0x0013B14u, 0x0013992u, 0x0013814u, 0x0013699u, 0x0013522u, 0x00133AFu, 0x001323Fu, 0x00130D2u,
    0x0012F69u, 0x0012E03u, 0x0012CA0u, 0x0012B41u, 0x00129E5u, 0x001288Cu, 0x0012736u, 0x00125E3u,
    0x0012493u, 0x0012346u, 0x00121FCu, 0x00120B5u, 0x0011F71u, 0x0011E2Fu, 0x0011CF1u, 0x0011BB5u,
    0x0011A7Cu, 0x0011946u, 0x0011812u, 0x00116E1u, 0x00115B2u, 0x0011486u, 0x001135Du, 0x0011236u,
    0x0011112u, 0x0010FF0u, 0x0010ED0u, 0x0010DB3u, 0x0010C98u, 0x0010B7Fu, 0x0010A69u, 0x0010954u,
    0x0010843u, 0x0010733u, 0x0010625u, 0x001051Au, 0x0010411u, 0x001030Au, 0x0010205u, 0x0010102u,
};

static inline void mp_vis_rgb_to_hsv_hsl(uint8_t r8, uint8_t g8, uint8_t b8,
                                         uint16_t *oh, uint8_t *os, uint8_t *ov, uint8_t *ol)
{
    int r = (int)r8;
    int g = (int)g8;
    int b = (int)b8;
    int hi = mp_vis_max(r, mp_vis_max(g, b));
    int lo = mp_vis_min(r, mp_vis_min(g, b));
    int d = hi - lo;

    if (oh) {
        int h = 0;
        if (d > 0) {
            int diff, base;
            if (hi == r) {
                diff = g - b;
                base = 0;
            } else if (hi == g) {
                diff = b - r;
                base = 120;
            } else {
                diff = r - g;
                base = 240;
            }
            uint32_t mag = (uint32_t)(diff < 0 ? -diff : diff) * 60u;
            int delta = (int)((mag * k_vis_rcp24[d]) >> 24u);
            h = base + (diff < 0 ? -delta : delta);
            if (h < 0) h += 360;
            if (h >= 360) h -= 360;
        }
        *oh = (uint16_t)h;
    }
    if (os) {
        int s_hsv = (hi > 0)
            ? (int)((((uint32_t)d * 100u + (uint32_t)(hi >> 1)) * k_vis_rcp24[hi]) >> 24u)
            : 0;
        *os = (uint8_t)mp_vis_clip(s_hsv, 0, 100);
    }
    if (ov) {
        int v_hsv = (int)(((uint32_t)hi * 25701u + 32768u) >> 16u);
        *ov = (uint8_t)mp_vis_clip(v_hsv, 0, 100);
    }
    if (ol) {
        int l_hsl = (int)(((uint32_t)(hi + lo) * 25701u + 65536u) >> 17u);
        *ol = (uint8_t)mp_vis_clip(l_hsl, 0, 100);
    }
}

static mp_vis_tone_t mp_vis_classify_tone(uint8_t r, uint8_t g, uint8_t b, uint16_t *kelvin_out)
{
    int rb_diff = (int)r - (int)b;
    int k = 5600 - rb_diff * 14;
    k = mp_vis_clip(k, 2700, 9200);
    if (kelvin_out) *kelvin_out = (uint16_t)k;
    if (rb_diff >= 18) return MP_VIS_TONE_WARM;
    if (rb_diff <= -18) return MP_VIS_TONE_COOL;
    (void)g;
    return MP_VIS_TONE_NEUTRAL;
}

/* Perceptual design color names using 100% verified baked CJK font glyphs */
static const char *mp_vis_color_name(uint8_t r, uint8_t g, uint8_t b,
                                     uint16_t h, uint8_t s, uint8_t v, bool en)
{
    (void)g;
    if (v <= 14u) return en ? "Obsidian" : "黑石";
    if (s <= 12u) {
        if (v >= 92u) {
            if ((int)r - (int)b >= 6) return en ? "Ivory" : "象牙白";
            return en ? "Pure White" : "纯白";
        }
        if (v >= 78u) {
            if ((int)r - (int)b >= 6) return en ? "Warm White" : "米白";
            return en ? "Titanium" : "钛银灰";
        }
        if (v >= 45u) return en ? "Ind. Gray" : "工业灰";
        return en ? "Charcoal" : "深灰";
    }
    if (s <= 24u && v >= 86u) {
        return ((int)r >= (int)b) ? (en ? "Ivory" : "象牙白") : (en ? "Pure White" : "纯白");
    }

    if (h < 12u || h >= 344u) {
        if (v < 45u) return en ? "Deep Red" : "深红";
        if (s < 48u && v >= 70u) return en ? "Rose Pink" : "粉红";
        if (h >= 4u && h < 12u && v >= 75u) return en ? "Flame Red" : "火红";
        return en ? "Crimson" : "正红";
    }
    if (h < 36u) {
        if (v < 46u) return en ? "Coffee Brown" : "咖啡棕";
        if (s < 52u && v < 68u) return en ? "Terracotta" : "砖红";
        if (h < 24u && s >= 70u) return en ? "Safety Orange" : "安全橙";
        return en ? "Amber Orange" : "琥珀橙";
    }
    if (h < 64u) {
        if (v < 48u) return en ? "Olive Brown" : "咖啡棕";
        if (h < 46u) return en ? "Amber Gold" : "琥珀黄";
        if (v >= 82u && s >= 60u) return en ? "Bright Yellow" : "明黄";
        return en ? "Golden" : "金黄";
    }
    if (h < 158u) {
        if (v < 46u) return en ? "Pine Green" : "松绿";
        if (h >= 135u) return en ? "Jade Green" : "青绿";
        return en ? "Emerald" : "翠绿";
    }
    if (h < 198u) {
        if (v < 58u) return en ? "Lake Teal" : "湖青";
        return en ? "Sky Cyan" : "天青蓝";
    }
    if (h < 254u) {
        if (v < 52u) return en ? "Deep Navy" : "深海蓝";
        return en ? "Cobalt Blue" : "宝石蓝";
    }
    if (h < 306u) {
        if (v < 46u) return en ? "Deep Violet" : "深紫";
        return en ? "Violet" : "紫罗兰";
    }
    if (s < 50u || v >= 80u) return en ? "Orchid Pink" : "粉紫";
    return en ? "Rose Pink" : "粉红";
}

static const char *mp_vis_shape_name(mp_vis_shape_t shape, bool en)
{
    switch (shape) {
    case MP_VIS_SHAPE_SPHERE:  return en ? "Orb"     : "球体";
    case MP_VIS_SHAPE_BLOCK:   return en ? "Block"   : "方块";
    case MP_VIS_SHAPE_BAR:     return en ? "Bar"     : "条形";
    case MP_VIS_SHAPE_PATTERN: return en ? "Pattern" : "图文码";
    case MP_VIS_SHAPE_OBJECT:
    default:                   return en ? "Object"  : "物体";
    }
}

static const char *mp_vis_tone_name(mp_vis_tone_t tone, bool en)
{
    if (tone == MP_VIS_TONE_WARM) return en ? "Warm" : "暖调";
    if (tone == MP_VIS_TONE_COOL) return en ? "Cool" : "冷调";
    return en ? "Neutral" : "中性";
}

/* ---------- 3. Shared Morphology & Connected Components (factory_vision.c) ---------- */

static void mp_vis_clean_mask_grid(unsigned w, unsigned h, const uint8_t *flags,
                                   uint8_t *mask, uint8_t *out_work)
{
    const unsigned n = w * h;
    memset(mask, 0, n);
    for (int y = 1; y < (int)h - 1; ++y) {
        for (int x = 1; x < (int)w - 1; ++x) {
            const int i = y * (int)w + x;
            unsigned neighbors = 0u;
            for (int yy = -1; yy <= 1; ++yy) {
                for (int xx = -1; xx <= 1; ++xx) {
                    neighbors += flags[i + yy * (int)w + xx] & 1u;
                }
            }
            mask[i] = (uint8_t)(neighbors >= 5u || ((flags[i] & 1u) && neighbors >= 3u));
        }
    }
    memset(out_work, 0, n);
    for (int y = 1; y < (int)h - 1; ++y) {
        for (int x = 1; x < (int)w - 1; ++x) {
            const int i = y * (int)w + x;
            unsigned neighbors = 0u;
            for (int yy = -1; yy <= 1; ++yy) {
                for (int xx = -1; xx <= 1; ++xx) {
                    neighbors |= mask[i + yy * (int)w + xx];
                }
            }
            out_work[i] = (uint8_t)(neighbors != 0u);
        }
    }
}

static bool mp_vis_mergeable(const mp_vis_region_t *a, const mp_vis_region_t *b, int gap)
{
    const int gx = mp_vis_max(a->l, b->l) - mp_vis_min(a->r, b->r);
    const int gy = mp_vis_max(a->t, b->t) - mp_vis_min(a->b, b->b);
    return gx <= gap && gy <= gap;
}

static unsigned mp_vis_extract_regions(unsigned w, unsigned h, const uint8_t *flags,
                                       uint8_t *work, uint16_t *queue,
                                       bool is_motion, uint8_t sens,
                                       mp_vis_region_t out[MP_VIS_CANDIDATES])
{
    const unsigned n = w * h;
    unsigned count = 0u;
    const unsigned min_area = is_motion
        ? (sens >= 3u ? 5u : (sens == 2u ? 7u : 12u))
        : 16u;
    const int min_span = is_motion ? 2 : 4;
    const int merge_gap = is_motion ? 2 : 1;

    for (unsigned start = 0u; start < n; ++start) {
        if (!work[start]) continue;
        mp_vis_region_t box = {(int)w, (int)h, 0, 0, 0u, 0u, 0u};
        unsigned head = 0u;
        unsigned tail = 1u;
        queue[0] = (uint16_t)start;
        work[start] = 0u;
        while (head < tail) {
            const unsigned i = queue[head++];
            const int x = (int)(i % w);
            const int y = (int)(i / w);
            box.l = mp_vis_min(box.l, x);
            box.r = mp_vis_max(box.r, x + 1);
            box.t = mp_vis_min(box.t, y);
            box.b = mp_vis_max(box.b, y + 1);
            ++box.area;
            box.moving += (flags[i] & 2u) != 0u ? 1u : 0u;
            box.support += (flags[i] & 1u) != 0u ? 1u : 0u;
            for (int yy = -1; yy <= 1; ++yy) {
                for (int xx = -1; xx <= 1; ++xx) {
                    const int nx = x + xx;
                    const int ny = y + yy;
                    if (nx < 0 || ny < 0 || (unsigned)nx >= w || (unsigned)ny >= h) continue;
                    const unsigned nb = (unsigned)(ny * (int)w + nx);
                    if (work[nb]) {
                        work[nb] = 0u;
                        queue[tail++] = (uint16_t)nb;
                    }
                }
            }
        }
        if (box.area < min_area || box.r - box.l < min_span || box.b - box.t < min_span) continue;
        if (is_motion) {
            unsigned min_mov = (unsigned)mp_vis_max(2, (int)(box.support / 20u));
            if (box.support < 3u || box.support * 5u < box.area || box.moving < min_mov) continue;
        } else {
            if (box.support < 10u || box.support * 5u < box.area * 2u) continue;
        }

        unsigned target = count;
        for (unsigned i = 0u; i < count; ++i) {
            if (mp_vis_mergeable(&out[i], &box, merge_gap)) {
                target = i;
                break;
            }
        }
        if (target < count) {
            mp_vis_region_t *a = &out[target];
            a->l = mp_vis_min(a->l, box.l);
            a->t = mp_vis_min(a->t, box.t);
            a->r = mp_vis_max(a->r, box.r);
            a->b = mp_vis_max(a->b, box.b);
            a->area += box.area;
            a->moving += box.moving;
            a->support += box.support;
        } else if (count < MP_VIS_CANDIDATES) {
            out[count++] = box;
        } else {
            unsigned smallest = 0u;
            for (unsigned i = 1u; i < count; ++i) {
                if (out[i].area < out[smallest].area) smallest = i;
            }
            if (box.area > out[smallest].area) out[smallest] = box;
        }
    }
    return count;
}

/* ---------- 4. Adaptive 3-Gaussian RGB Motion Detector (factory_motion_bg.c) ---------- */

static inline void mp_vis_mot_rgb(const mp_vis_motion_bg_t *s, unsigned i, int rgb[3])
{
    rgb[0] = (int)s->scratch.rg[2u * i];
    rgb[1] = (int)s->scratch.rg[2u * i + 1u];
    rgb[2] = (int)s->current[i];
}

static void mp_vis_mot_sample(mp_vis_motion_bg_t *s, const uint16_t *pixels,
                              unsigned width, unsigned height)
{
    unsigned edges[MP_VIS_MOT_W + 1u];
    for (unsigned x = 0u; x <= MP_VIS_MOT_W; ++x) edges[x] = x * width / MP_VIS_MOT_W;
    for (unsigned y = 0u; y < MP_VIS_MOT_H; ++y) {
        const unsigned y0 = y * height / MP_VIS_MOT_H;
        const unsigned y1 = (unsigned)mp_vis_max((int)y0 + 1, (int)((y + 1u) * height / MP_VIS_MOT_H));
        for (unsigned x = 0u; x < MP_VIS_MOT_W; ++x) {
            const unsigned x0 = edges[x];
            const unsigned x1 = (unsigned)mp_vis_max((int)x0 + 1, (int)edges[x + 1u]);
            unsigned r = 0u, g = 0u, b = 0u;
            for (unsigned yy = y0; yy < y1; ++yy) {
                const uint16_t *row = pixels + yy * width;
                for (unsigned xx = x0; xx < x1; ++xx) {
                    const uint16_t p = row[xx];
                    r += (p >> 11u) & 31u;
                    g += (p >> 5u) & 63u;
                    b += p & 31u;
                }
            }
            const unsigned cnt = (x1 - x0) * (y1 - y0);
            const unsigned i = y * MP_VIS_MOT_W + x;
            r = (r * 255u + cnt * 31u / 2u) / (cnt * 31u);
            g = (g * 255u + cnt * 63u / 2u) / (cnt * 63u);
            b = (b * 255u + cnt * 31u / 2u) / (cnt * 31u);
            s->scratch.rg[2u * i] = (uint8_t)r;
            s->scratch.rg[2u * i + 1u] = (uint8_t)g;
            s->current[i] = (uint8_t)b;
            s->gray[i] = (uint8_t)((77u * r + 150u * g + 29u * b + 128u) >> 8u);
        }
    }
}

static void mp_vis_mot_seed_pixel(mp_vis_motion_bg_t *s, unsigned i)
{
    int rgb[3];
    mp_vis_mot_rgb(s, i, rgb);
    memset(s->models[i], 0, sizeof(s->models[i]));
    for (unsigned k = 0u; k < 3u; ++k) s->models[i][0].mean[k] = (uint16_t)((unsigned)rgb[k] * 256u);
    s->models[i][0].variance = (uint16_t)(25u * 256u);
    s->models[i][0].weight = 65535u;
}

static int mp_vis_mot_photo_delta(const mp_vis_motion_bg_t *s, unsigned i, int channel)
{
    if (channel < 0) return (int)s->gray[i] - (int)s->prev_gray[i];
    int rgb[3];
    mp_vis_mot_rgb(s, i, rgb);
    return rgb[channel] - (int)((s->models[i][0].mean[channel] + 128u) >> 8u);
}

static int mp_vis_mot_exposure(const mp_vis_motion_bg_t *s, int channel)
{
    uint16_t hist[128] = {0};
    unsigned count = 0u, sum = 0u, bin = 0u;
    for (unsigned y = 0u; y < MP_VIS_MOT_H; ++y) {
        for (unsigned x = 0u; x < MP_VIS_MOT_W; ++x) {
            if (x >= 2u && x < MP_VIS_MOT_W - 2u && y >= 2u && y < MP_VIS_MOT_H - 2u) continue;
            const unsigned i = y * MP_VIS_MOT_W + x;
            const int delta = mp_vis_mot_photo_delta(s, i, channel);
            int idx = mp_vis_clip((delta + 258) / 4, 0, 127);
            ++hist[idx];
            ++count;
        }
    }
    for (; bin < 127u; ++bin) {
        sum += hist[bin];
        if (sum > count / 2u) break;
    }
    const int coarse = (int)bin * 4 - 256;
    unsigned agreeing = 0u, selected = 0u;
    int sum_delta = 0;
    for (unsigned y = 0u; y < MP_VIS_MOT_H; ++y) {
        for (unsigned x = 0u; x < MP_VIS_MOT_W; ++x) {
            if (x >= 2u && x < MP_VIS_MOT_W - 2u && y >= 2u && y < MP_VIS_MOT_H - 2u) continue;
            const unsigned i = y * MP_VIS_MOT_W + x;
            const int delta = mp_vis_mot_photo_delta(s, i, channel);
            if (mp_vis_abs(delta - coarse) <= 8) ++agreeing;
            if ((unsigned)mp_vis_clip((delta + 258) / 4, 0, 127) == bin) {
                sum_delta += delta;
                ++selected;
            }
        }
    }
    return (agreeing * 4u >= count * 3u && selected > 0u) ? (sum_delta / (int)selected) : 0;
}

static void mp_vis_mot_exposure_fit(const mp_vis_motion_bg_t *s, unsigned channel,
                                    int *gain, int *offset)
{
    *gain = 256;
    *offset = mp_vis_mot_exposure(s, (int)channel);
    for (unsigned pass = 0u; pass < 3u; ++pass) {
        int64_t sx = 0, sy = 0, sxx = 0, sxy = 0, count = 0;
        for (unsigned y = 0u; y < MP_VIS_MOT_H; ++y) {
            for (unsigned x = 0u; x < MP_VIS_MOT_W; ++x) {
                if (x >= 2u && x < MP_VIS_MOT_W - 2u && y >= 2u && y < MP_VIS_MOT_H - 2u) continue;
                const unsigned i = y * MP_VIS_MOT_W + x;
                if ((s->flags[i] & 1u) || s->models[i][0].weight < MP_VIS_BG_WEIGHT) continue;
                int rgb[3];
                mp_vis_mot_rgb(s, i, rgb);
                const int old = (int)((s->models[i][0].mean[channel] + 128u) >> 8u);
                const int err = rgb[channel] - (old * (*gain) + 128) / 256 - (*offset);
                if ((unsigned)(err * err) > 9u * (unsigned)s->noise_variance + 256u) continue;
                sx += old;
                sy += rgb[channel];
                sxx += (int64_t)old * old;
                sxy += (int64_t)old * rgb[channel];
                ++count;
            }
        }
        if (count < (int64_t)((MP_VIS_MOT_W + MP_VIS_MOT_H) * 2u / 3u)) return;
        const int64_t denom = count * sxx - sx * sx;
        if (denom > count * count * 64) {
            const int64_t numer = count * sxy - sx * sy;
            *gain = mp_vis_clip((int)((numer * 256 + denom / 2) / denom), 160, 384);
        }
        *offset = (int)((sy * 256 - (int64_t)(*gain) * sx) / (count * 256));
    }
}

static void mp_vis_mot_calibrate_noise(mp_vis_motion_bg_t *s, int bias)
{
    uint16_t hist[128] = {0};
    unsigned count = 0u, prev_fg = 0u;
    for (unsigned i = 0u; i < MP_VIS_MOT_N; ++i) prev_fg += (s->flags[i] & 1u) != 0u ? 1u : 0u;
    if (s->observations >= 8u && prev_fg > MP_VIS_MOT_N / 3u) return;
    for (unsigned y = 0u; y < MP_VIS_MOT_H; ++y) {
        for (unsigned x = 0u; x < MP_VIS_MOT_W; ++x) {
            if (x >= 2u && x < MP_VIS_MOT_W - 2u && y >= 2u && y < MP_VIS_MOT_H - 2u) continue;
            const unsigned i = y * MP_VIS_MOT_W + x;
            int rgb[3];
            mp_vis_mot_rgb(s, i, rgb);
            unsigned residual = 0u;
            for (unsigned c = 0u; c < 3u; ++c) {
                residual += (unsigned)mp_vis_abs(rgb[c] - (int)s->previous[i][c] - bias);
            }
            ++hist[mp_vis_min(127, (int)residual)];
            ++count;
        }
    }
    unsigned sum = 0u, median = 128u, p95 = 0u;
    for (unsigned i = 0u; i < 128u; ++i) {
        sum += hist[i];
        if (median == 128u && sum > count / 2u) median = i;
        if (sum * 20u >= count * 19u) {
            p95 = i;
            break;
        }
    }
    const unsigned var = (unsigned)mp_vis_clip((int)(median * median / 4u), 16, 225);
    const unsigned thr = (unsigned)mp_vis_clip((int)p95 + 4, 12, 96);
    s->noise_variance = (uint16_t)((3u * (unsigned)s->noise_variance + var + 2u) / 4u);
    s->activity_threshold = (uint16_t)((3u * (unsigned)s->activity_threshold + thr + 2u) / 4u);
}

static int mp_vis_mot_shifted_gray(const mp_vis_motion_bg_t *s, int x, int y, int dx2, int dy2)
{
    const int xx = x + dx2 / 2;
    const int yy = y + dy2 / 2;
    const int sx = dx2 % 2;
    const int sy = dy2 % 2;
    const int a = (int)s->prev_gray[yy * (int)MP_VIS_MOT_W + xx];
    if (!sx && !sy) return a;
    if (!sy) return (a + (int)s->prev_gray[yy * (int)MP_VIS_MOT_W + xx + sx] + 1) / 2;
    if (!sx) return (a + (int)s->prev_gray[(yy + sy) * (int)MP_VIS_MOT_W + xx] + 1) / 2;
    return (a + (int)s->prev_gray[yy * (int)MP_VIS_MOT_W + xx + sx] +
            (int)s->prev_gray[(yy + sy) * (int)MP_VIS_MOT_W + xx] +
            (int)s->prev_gray[(yy + sy) * (int)MP_VIS_MOT_W + xx + sx] + 2) / 4;
}

static bool mp_vis_mot_translation(const mp_vis_motion_bg_t *s, int bias, int *dx, int *dy)
{
    unsigned textured = 0u, points = 0u, quadrants = 0u;
    for (int y = 3; y < (int)MP_VIS_MOT_H - 3; y += 3) {
        for (int x = 3; x < (int)MP_VIS_MOT_W - 3; x += 3) {
            ++points;
            if (mp_vis_abs((int)s->prev_gray[y * (int)MP_VIS_MOT_W + x - 1] -
                           (int)s->prev_gray[y * (int)MP_VIS_MOT_W + x + 1]) +
                mp_vis_abs((int)s->prev_gray[(y - 1) * (int)MP_VIS_MOT_W + x] -
                           (int)s->prev_gray[(y + 1) * (int)MP_VIS_MOT_W + x]) > 14) {
                ++textured;
                quadrants |= 1u << ((y >= (int)MP_VIS_MOT_H / 2 ? 2u : 0u) +
                                    (x >= (int)MP_VIS_MOT_W / 2 ? 1u : 0u));
            }
        }
    }
    *dx = 0;
    *dy = 0;
    if (s->camera_moving
        ? (textured == 0u)
        : (textured * 8u < points ||
           (quadrants != 15u && quadrants != 7u && quadrants != 11u &&
            quadrants != 13u && quadrants != 14u))) {
        return false;
    }
    unsigned best = UINT32_MAX, original = 0u;
    int bx = 0, by = 0;
    for (int yy = -2; yy <= 2; ++yy) {
        for (int xx = -2; xx <= 2; ++xx) {
            unsigned cost = 0u;
            for (int y = 3; y < (int)MP_VIS_MOT_H - 3; y += 3) {
                for (int x = 3; x < (int)MP_VIS_MOT_W - 3; x += 3) {
                    int diff = (int)s->gray[y * (int)MP_VIS_MOT_W + x] -
                               mp_vis_mot_shifted_gray(s, x, y, xx, yy) - bias;
                    cost += (unsigned)mp_vis_min(mp_vis_abs(diff), 64);
                }
            }
            cost += points * (unsigned)(mp_vis_abs(xx) + mp_vis_abs(yy)) / 8u;
            if (xx == 0 && yy == 0) original = cost;
            if (cost < best) {
                best = cost;
                bx = xx;
                by = yy;
            }
        }
    }
    if ((bx == 0 && by == 0) || best * 20u >= original * 17u) return false;
    *dx = bx;
    *dy = by;
    return true;
}

static void mp_vis_mot_shift_models(mp_vis_motion_bg_t *s, int dx, int dy)
{
    if (dx == 0 && dy == 0) return;
    const int w = (int)MP_VIS_MOT_W;
    const int h = (int)MP_VIS_MOT_H;
    const int step = dy < 0 ? -1 : 1;
    for (int y = dy < 0 ? h - 1 : 0; y >= 0 && y < h; y += step) {
        const int sy = y + dy;
        if (sy >= 0 && sy < h && mp_vis_abs(dx) < w) {
            const int start = mp_vis_max(0, -dx);
            const int source = mp_vis_max(0, dx);
            memmove(&s->models[y * w + start], &s->models[sy * w + source],
                    (size_t)(w - mp_vis_abs(dx)) * sizeof(s->models[0]));
        }
        for (int x = 0; x < w; ++x) {
            if (sy < 0 || sy >= h || x + dx < 0 || x + dx >= w) {
                mp_vis_mot_seed_pixel(s, (unsigned)(y * w + x));
            }
        }
    }
}

static unsigned mp_vis_mot_dist2(const mp_vis_gaussian_t *g, const int rgb[3])
{
    unsigned sum = 0u;
    for (unsigned k = 0u; k < 3u; ++k) {
        const int d = rgb[k] - (int)((g->mean[k] + 128u) >> 8u);
        sum += (unsigned)(d * d);
    }
    return sum;
}

static bool mp_vis_mot_interp_match(const mp_vis_gaussian_t *a, const mp_vis_gaussian_t *b,
                                    const int rgb[3], unsigned gate_mult)
{
    int origin[3], delta[3];
    int dot = 0, norm = 0;
    for (unsigned c = 0u; c < 3u; ++c) {
        origin[c] = (int)((a->mean[c] + 128u) >> 8u);
        delta[c] = (int)((b->mean[c] + 128u) >> 8u) - origin[c];
        dot += (rgb[c] - origin[c]) * delta[c];
        norm += delta[c] * delta[c];
    }
    const int t = norm ? mp_vis_clip(dot * 256 / norm, 0, 256) : 0;
    unsigned err = 0u;
    for (unsigned c = 0u; c < 3u; ++c) {
        const int d = rgb[c] - origin[c] - (delta[c] * t) / 256;
        err += (unsigned)(d * d);
    }
    unsigned vmax = (unsigned)mp_vis_max((int)a->variance, (int)b->variance);
    return err <= ((gate_mult * vmax) >> 8u);
}

static bool mp_vis_mot_classify(mp_vis_gaussian_t models[3], const int rgb[3],
                                unsigned noise_var, unsigned gate_mult)
{
    int matched = -1;
    unsigned d2 = 0u, cumulative = 0u;
    bool background = false;
    for (unsigned k = 0u; k < 3u; ++k) {
        mp_vis_gaussian_t *g = &models[k];
        if (g->variance < noise_var * 256u) g->variance = (uint16_t)(noise_var * 256u);
        if (g->weight && (d2 = mp_vis_mot_dist2(g, rgb)) <= ((gate_mult * (unsigned)g->variance) >> 8u)) {
            matched = (int)k;
            background = cumulative < MP_VIS_BG_WEIGHT;
            break;
        }
        cumulative += g->weight;
    }
    for (unsigned k = 0u; k < 3u; ++k) {
        models[k].weight = (uint16_t)(models[k].weight - (models[k].weight + 63u) / 64u);
    }
    if (matched >= 0) {
        mp_vis_gaussian_t *g = &models[matched];
        g->weight = (uint16_t)mp_vis_min(65535, (int)g->weight + 1024);
        const int rho = mp_vis_clip(262144 / mp_vis_max((int)g->weight, 1), 4, 128);
        for (unsigned k = 0u; k < 3u; ++k) {
            int64_t dm = (int64_t)rho * ((int64_t)rgb[k] * 256 - (int64_t)g->mean[k]);
            int next_m = (int)((int64_t)g->mean[k] + dm / 256);
            g->mean[k] = (uint16_t)mp_vis_clip(next_m, 0, 255 * 256);
        }
        int64_t dv = (int64_t)rho * ((int64_t)(d2 / 3u) * 256 - (int64_t)g->variance);
        int next_v = (int)((int64_t)g->variance + dv / 256);
        g->variance = (uint16_t)mp_vis_clip(next_v, (int)noise_var * 256, 225 * 256);
    } else {
        mp_vis_gaussian_t *g = &models[2];
        for (unsigned k = 0u; k < 3u; ++k) g->mean[k] = (uint16_t)((unsigned)rgb[k] * 256u);
        g->variance = (uint16_t)((unsigned)mp_vis_max(25, (int)noise_var) * 256u);
        g->weight = 4096u;
    }
    unsigned total = 0u;
    for (unsigned k = 0u; k < 3u; ++k) total += models[k].weight;
    if (total == 0u) total = 1u;
    for (unsigned k = 0u; k < 3u; ++k) {
        models[k].weight = (uint16_t)(((uint32_t)models[k].weight * 65535u + total / 2u) / total);
    }
    for (unsigned k = 1u; k < 3u; ++k) {
        for (unsigned j = k; j > 0u && models[j].weight > models[j - 1u].weight; --j) {
            const mp_vis_gaussian_t tmp = models[j];
            models[j] = models[j - 1u];
            models[j - 1u] = tmp;
        }
    }
    return background;
}

static bool mp_vis_mot_bg_update(mp_vis_motion_bg_t *s, const uint16_t *pixels,
                                 unsigned width, unsigned height, uint8_t sens)
{
    mp_vis_mot_sample(s, pixels, width, height);
    if (!s->initialized) {
        for (unsigned i = 0u; i < MP_VIS_MOT_N; ++i) mp_vis_mot_seed_pixel(s, i);
        memset(s->flags, 0, MP_VIS_MOT_N);
        memset(s->activity, 0, MP_VIS_MOT_N);
        s->initialized = true;
        s->remainder_x = 0;
        s->remainder_y = 0;
        for (unsigned i = 0u; i < MP_VIS_MOT_N; ++i) {
            int rgb[3];
            mp_vis_mot_rgb(s, i, rgb);
            for (unsigned c = 0u; c < 3u; ++c) s->previous[i][c] = (uint8_t)rgb[c];
        }
        s->noise_variance = 16u;
        s->activity_threshold = 12u;
        s->observations = 0u;
        memcpy(s->prev_gray, s->gray, MP_VIS_MOT_N);
        return false;
    }

    const int bias = mp_vis_mot_exposure(s, -1);
    int dx2 = 0, dy2 = 0;
    const bool shaking = mp_vis_mot_translation(s, bias, &dx2, &dy2);
    s->remainder_x = (int8_t)(s->remainder_x + (int8_t)dx2);
    s->remainder_y = (int8_t)(s->remainder_y + (int8_t)dy2);
    const int dx = s->remainder_x / 2;
    const int dy = s->remainder_y / 2;
    s->remainder_x = (int8_t)(s->remainder_x - 2 * dx);
    s->remainder_y = (int8_t)(s->remainder_y - 2 * dy);
    mp_vis_mot_shift_models(s, dx, dy);

    int gain[3], corr[3];
    for (unsigned c = 0u; c < 3u; ++c) mp_vis_mot_exposure_fit(s, c, &gain[c], &corr[c]);
    if (corr[0] || corr[1] || corr[2] || gain[0] != 256 || gain[1] != 256 || gain[2] != 256) {
        const unsigned vscale = (unsigned)(gain[0] * gain[0] + gain[1] * gain[1] + gain[2] * gain[2] + 384) / 768u;
        for (unsigned i = 0u; i < MP_VIS_MOT_N; ++i) {
            for (unsigned k = 0u; k < 3u; ++k) {
                if (!s->models[i][k].weight) continue;
                for (unsigned c = 0u; c < 3u; ++c) {
                    int m = ((int)s->models[i][k].mean[c] * gain[c] + 128) / 256 + corr[c] * 256;
                    s->models[i][k].mean[c] = (uint16_t)mp_vis_clip(m, 0, 255 * 256);
                }
                int v = (int)(((unsigned)s->models[i][k].variance * vscale + 128u) / 256u);
                s->models[i][k].variance = (uint16_t)mp_vis_clip(v, 16 * 256, 225 * 256);
            }
            for (unsigned c = 0u; c < 3u; ++c) {
                int p = ((int)s->previous[i][c] * gain[c] + 128) / 256 + corr[c];
                s->previous[i][c] = (uint8_t)mp_vis_clip(p, 0, 255);
            }
        }
    }

    mp_vis_mot_calibrate_noise(s, 0);
    if (s->observations < 255u) ++s->observations;

    const unsigned gate_mult = (sens >= 3u) ? 6u : ((sens == 2u) ? 9u : 14u);
    const unsigned act_thr = (sens >= 3u)
        ? (unsigned)mp_vis_max(8, (int)((unsigned)s->activity_threshold * 3u / 4u))
        : ((sens == 2u) ? (unsigned)s->activity_threshold
                        : (unsigned)mp_vis_min(110, (int)((unsigned)s->activity_threshold * 5u / 4u)));

    const int w = (int)MP_VIS_MOT_W;
    const int h = (int)MP_VIS_MOT_H;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const unsigned i = (unsigned)(y * w + x);
            int rgb[3];
            mp_vis_mot_rgb(s, i, rgb);
            const int px = mp_vis_clip(x + dx2 / 2, 0, w - 1);
            const int py = mp_vis_clip(y + dy2 / 2, 0, h - 1);
            unsigned delta = 0u;
            for (unsigned c = 0u; c < 3u; ++c) {
                delta += (unsigned)mp_vis_abs(rgb[c] - (int)s->previous[py * w + px][c]);
            }
            if (delta > act_thr) s->activity[i] = 4u;
            else if (s->activity[i] > 0u) --s->activity[i];

            bool tolerated = false;
            const mp_vis_gaussian_t *center = &s->models[i][0];
            if (center->weight >= MP_VIS_BG_WEIGHT &&
                mp_vis_mot_dist2(center, rgb) > ((gate_mult * (unsigned)center->variance) >> 8u)) {
                for (int yy = mp_vis_max(0, y - 1); yy <= mp_vis_min(h - 1, y + 1) && !tolerated; ++yy) {
                    for (int xx = mp_vis_max(0, x - 1); xx <= mp_vis_min(w - 1, x + 1); ++xx) {
                        if (xx == x && yy == y) continue;
                        const mp_vis_gaussian_t *g = &s->models[yy * w + xx][0];
                        if (g->weight >= MP_VIS_BG_WEIGHT &&
                            mp_vis_mot_interp_match(center, g, rgb, gate_mult)) {
                            tolerated = true;
                            break;
                        }
                    }
                }
            }
            if (tolerated) {
                if (shaking || s->camera_moving) {
                    mp_vis_gaussian_t *g = &s->models[i][0];
                    for (unsigned c = 0u; c < 3u; ++c) {
                        if (s->camera_moving) {
                            g->mean[c] = (uint16_t)((unsigned)rgb[c] * 256u);
                        } else {
                            int nm = (int)g->mean[c] + (rgb[c] * 256 - (int)g->mean[c]) / 16;
                            g->mean[c] = (uint16_t)mp_vis_clip(nm, 0, 255 * 256);
                        }
                    }
                }
                s->flags[i] = 0u;
            } else {
                bool is_bg = mp_vis_mot_classify(s->models[i], rgb, s->noise_variance, gate_mult);
                s->flags[i] = is_bg ? 0u : (s->activity[i] ? 3u : 1u);
            }
        }
    }
    for (unsigned i = 0u; i < MP_VIS_MOT_N; ++i) {
        int rgb[3];
        mp_vis_mot_rgb(s, i, rgb);
        for (unsigned c = 0u; c < 3u; ++c) {
            s->previous[i][c] = (uint8_t)((2u * (unsigned)s->previous[i][c] + (unsigned)rgb[c] + 1u) / 3u);
        }
    }
    memcpy(s->prev_gray, s->gray, MP_VIS_MOT_N);
    return true;
}

static int mp_vis_match_cost(const mp_vis_region_t *a, const mp_vis_region_t *b)
{
    const int dx = mp_vis_abs(a->l + a->r - b->l - b->r);
    const int dy = mp_vis_abs(a->t + a->b - b->t - b->b);
    const int limit = 24 + mp_vis_min(a->r - a->l, b->r - b->l) + mp_vis_min(a->b - a->t, b->b - b->t);
    return (dx + dy < limit) ? (dx + dy) : 10000;
}

static void mp_vis_process_motion(mp_vis_engine_t *e, const uint16_t *pixels,
                                  unsigned width, unsigned height,
                                  uint8_t sens, unsigned imu_level, uint32_t now_ms,
                                  mp_vis_motion_result_t *out)
{
    if (!e || !pixels || !width || !height || width > 480u || height > 480u || !out) {
        if (out) out->status = MP_VIS_STATUS_UNAVAILABLE;
        return;
    }
    out->imu_motion_level = (uint8_t)(imu_level > 2u ? 2u : imu_level);
    if (e->active_mode != 1u || e->last_w != width || e->last_h != height ||
        (e->last_mot_ms != 0u && (now_ms - e->last_mot_ms) > 1500u)) {
        mp_vis_reset_motion(e);
        e->active_mode = 1u;
        e->last_w = width;
        e->last_h = height;
        e->last_mot_ms = 0u;
    }
    if (e->mot_ready && e->u.mot.initialized && e->last_mot_ms != 0u &&
        (now_ms - e->last_mot_ms) < 55u && imu_level < 2u) {
        return;
    }
    e->last_mot_ms = now_ms;

    if (imu_level >= 2u) {
        mp_vis_reset_motion(e);
        out->status = MP_VIS_STATUS_SCENE_CHANGED;
        out->box_count = 0u;
        out->motion_pct = 0.0f;
        return;
    }

    e->u.mot.camera_moving = (imu_level != 0u);
    const bool ready = mp_vis_mot_bg_update(&e->u.mot, pixels, width, height, sens);
    if (!ready) {
        out->status = MP_VIS_STATUS_LEARNING;
        out->box_count = 0u;
        out->motion_pct = 0.0f;
        return;
    }

    /* Count active moving cells before mask cleaning overwrites current[] */
    unsigned moving_cells = 0u;
    for (unsigned i = 0u; i < MP_VIS_MOT_N; ++i) {
        if ((e->u.mot.flags[i] & 2u) != 0u) ++moving_cells;
    }
    out->motion_pct = (float)moving_cells * 100.0f / (float)MP_VIS_MOT_N;

    mp_vis_clean_mask_grid(MP_VIS_MOT_W, MP_VIS_MOT_H,
                           e->u.mot.flags, e->u.mot.mask, e->u.mot.current);
    mp_vis_region_t cands[MP_VIS_CANDIDATES];
    unsigned cnt = mp_vis_extract_regions(MP_VIS_MOT_W, MP_VIS_MOT_H,
                                          e->u.mot.flags, e->u.mot.current,
                                          e->u.mot.scratch.queue, true, sens, cands);

    bool used[MP_VIS_CANDIDATES];
    memset(used, 0, sizeof(used));
    for (unsigned i = 0u; i < MP_VIS_MAX_BOXES; ++i) {
        mp_vis_track_t *t = &e->tracks[i];
        if (!t->hits) continue;
        int best = -1, best_c = 10000;
        for (unsigned j = 0u; j < cnt; ++j) {
            if (used[j]) continue;
            int c = mp_vis_match_cost(&t->box, &cands[j]);
            if (c < best_c) { best_c = c; best = (int)j; }
        }
        if (best < 0) {
            if (++t->misses > 2u) t->hits = 0u;
            continue;
        }
        used[best] = true;
        t->misses = 0u;
        if (t->hits < 255u) ++t->hits;
        t->box.l = (t->box.l * 2 + cands[best].l * 3 + 2) / 5;
        t->box.t = (t->box.t * 2 + cands[best].t * 3 + 2) / 5;
        t->box.r = (t->box.r * 2 + cands[best].r * 3 + 2) / 5;
        t->box.b = (t->box.b * 2 + cands[best].b * 3 + 2) / 5;
        t->box.area = cands[best].area;
        t->box.support = cands[best].support;
        t->box.moving = cands[best].moving;
    }
    for (unsigned i = 0u; i < MP_VIS_MAX_BOXES; ++i) {
        if (e->tracks[i].hits) continue;
        int largest = -1;
        for (unsigned j = 0u; j < cnt; ++j) {
            if (!used[j] && (largest < 0 || cands[j].area > cands[largest].area)) largest = (int)j;
        }
        if (largest >= 0) {
            e->tracks[i].box = cands[largest];
            e->tracks[i].hits = 1u;
            e->tracks[i].misses = 0u;
            used[largest] = true;
        }
    }

    out->status = MP_VIS_STATUS_READY;
    out->box_count = 0u;
    for (unsigned i = 0u; i < MP_VIS_MAX_BOXES; ++i) {
        const mp_vis_track_t *t = &e->tracks[i];
        bool emit = (t->hits >= 2u) ||
                    (t->hits >= 1u && t->box.support >= 6u && t->box.moving * 3u >= t->box.support);
        if (!emit) continue;
        unsigned l = (unsigned)t->box.l * width / MP_VIS_MOT_W;
        unsigned top = (unsigned)t->box.t * height / MP_VIS_MOT_H;
        unsigned r = ((unsigned)t->box.r * width + MP_VIS_MOT_W - 1u) / MP_VIS_MOT_W;
        unsigned bot = ((unsigned)t->box.b * height + MP_VIS_MOT_H - 1u) / MP_VIS_MOT_H;
        if (r > width) r = width;
        if (bot > height) bot = height;
        if (r <= l || bot <= top) continue;
        unsigned act = (t->box.area > 0u) ? ((t->box.moving * 100u) / t->box.area) : 0u;
        mp_vis_box_t *dst = &out->boxes[out->box_count++];
        dst->x = (uint16_t)l;
        dst->y = (uint16_t)top;
        dst->w = (uint16_t)(r - l);
        dst->h = (uint16_t)(bot - top);
        dst->activity_pct = (uint8_t)mp_vis_clip((int)act, 1, 99);
    }
    e->mot_ready = true;
}

/* ---------- 5. Aperture Colorimetry, 4x Loupe & Color-Block Matching ---------- */

/* Fast 5x5 crosshair aperture RGB swatch + 11x11 loupe capture (preserves match_boxes). */
static inline void mp_vis_sample_color_patch(const uint16_t *pixels,
                                             unsigned width, unsigned height,
                                             float nx, float ny, bool mirror_x,
                                             mp_vis_color_result_t *out)
{
    if (!pixels || !width || !height || !out) return;
    float sx_f = mirror_x ? (1.0f - nx) : nx;
    int cx = mp_vis_clip((int)(sx_f * (float)(width - 1u) + 0.5f), 0, (int)width - 1);
    int cy = mp_vis_clip((int)(ny * (float)(height - 1u) + 0.5f), 0, (int)height - 1);

    /* 5x5 center-aperture RGB averaging */
    unsigned sr = 0u, sg = 0u, sb = 0u, cnt = 0u;
    for (int dy = -2; dy <= 2; ++dy) {
        int py = mp_vis_clip(cy + dy, 0, (int)height - 1);
        const uint16_t *row = pixels + (unsigned)py * width;
        for (int dx = -2; dx <= 2; ++dx) {
            int px = mp_vis_clip(cx + dx, 0, (int)width - 1);
            uint32_t c = mp_rgb888_from_565(row[(unsigned)px]);
            sr += (c >> 16u) & 0xFFu;
            sg += (c >> 8u) & 0xFFu;
            sb += c & 0xFFu;
            ++cnt;
        }
    }
    uint8_t r8 = (uint8_t)(sr / cnt);
    uint8_t g8 = (uint8_t)(sg / cnt);
    uint8_t b8 = (uint8_t)(sb / cnt);
    out->r = r8;
    out->g = g8;
    out->b = b8;
    out->rgb888 = ((uint32_t)r8 << 16u) | ((uint32_t)g8 << 8u) | (uint32_t)b8;
    mp_vis_rgb_to_hsv_hsl(r8, g8, b8, &out->h, &out->s, &out->v, &out->l);
    out->tone = mp_vis_classify_tone(r8, g8, b8, &out->kelvin_est);

    /* Capture 11x11 local pixel patch for 4x magnified circular loupe (respecting mirror_x) */
    const int half = (int)(MP_VIS_LOUPE_N / 2u);
    for (int ly = 0; ly < (int)MP_VIS_LOUPE_N; ++ly) {
        int py = mp_vis_clip(cy + (ly - half), 0, (int)height - 1);
        const uint16_t *row = pixels + (unsigned)py * width;
        uint16_t *dst = out->loupe + (unsigned)ly * MP_VIS_LOUPE_N;
        for (int lx = 0; lx < (int)MP_VIS_LOUPE_N; ++lx) {
            int step_x = mirror_x ? (half - lx) : (lx - half);
            int px = mp_vis_clip(cx + step_x, 0, (int)width - 1);
            dst[(unsigned)lx] = row[(unsigned)px];
        }
    }
}

/* Full 80x60 chroma/hue color-region matcher (throttled independently from 5x5 swatch). */
static inline void mp_vis_match_color_regions(mp_vis_engine_t *e, const uint16_t *pixels,
                                              unsigned width, unsigned height,
                                              mp_vis_color_result_t *out)
{
    if (!pixels || !width || !height || !out) return;
    out->match_count = 0u;
    if (!e || out->s < 26u || out->v < 20u) return;

    e->active_mode = 2u;
    mp_vis_obj_scratch_t *sc = &e->u.obj;
    unsigned xmid[MP_VIS_OBJ_W];
    unsigned xs_prev = 0u;
    for (unsigned x = 0u; x < MP_VIS_OBJ_W; ++x) {
        unsigned xs_next = (x + 1u) * width / MP_VIS_OBJ_W;
        unsigned x1 = (xs_next > xs_prev) ? xs_next : (xs_prev + 1u);
        xmid[x] = (xs_prev + x1) >> 1u;
        xs_prev = xs_next;
    }

    const int tgt_h = (int)out->h;
    const int tgt_v = (int)out->v;
    for (unsigned y = 0u; y < MP_VIS_OBJ_H; ++y) {
        const unsigned y0 = y * height / MP_VIS_OBJ_H;
        const unsigned y1 = (unsigned)mp_vis_max((int)y0 + 1, (int)((y + 1u) * height / MP_VIS_OBJ_H));
        const uint16_t *row = pixels + ((y0 + y1) >> 1u) * width;
        uint8_t *frow = sc->flags + y * MP_VIS_OBJ_W;
        for (unsigned x = 0u; x < MP_VIS_OBJ_W; ++x) {
            const uint16_t p = row[xmid[x]];
            uint32_t c = mp_rgb888_from_565(p);
            int pr = (int)((c >> 16u) & 0xFFu);
            int pg = (int)((c >> 8u) & 0xFFu);
            int pb = (int)(c & 0xFFu);
            int hi = mp_vis_max(pr, mp_vis_max(pg, pb));
            int pv = (int)(((uint32_t)hi * 25701u + 32768u) >> 16u);
            if (pv < 18 || mp_vis_abs(pv - tgt_v) > 45) {
                frow[x] = 0u;
                continue;
            }
            int lo = mp_vis_min(pr, mp_vis_min(pg, pb));
            int d = hi - lo;
            int ps = (hi > 0)
                ? (int)((((uint32_t)d * 100u + (uint32_t)(hi >> 1)) * k_vis_rcp24[hi]) >> 24u)
                : 0;
            if (ps < 26) {
                frow[x] = 0u;
                continue;
            }
            uint16_t ph = 0u;
            mp_vis_rgb_to_hsv_hsl((uint8_t)pr, (uint8_t)pg, (uint8_t)pb, &ph, NULL, NULL, NULL);
            int dh = mp_vis_abs((int)ph - tgt_h);
            if (dh > 180) dh = 360 - dh;
            frow[x] = (dh <= 18) ? 1u : 0u;
        }
    }
    mp_vis_clean_mask_grid(MP_VIS_OBJ_W, MP_VIS_OBJ_H, sc->flags, sc->mask, sc->work);
    mp_vis_region_t cands[MP_VIS_CANDIDATES];
    unsigned reg_cnt = mp_vis_extract_regions(MP_VIS_OBJ_W, MP_VIS_OBJ_H, sc->flags,
                                              sc->work, sc->queue, false, 2u, cands);
    /* Emit up to 2 largest matching color regions */
    for (unsigned k = 0u; k < 2u && k < reg_cnt; ++k) {
        unsigned best = k;
        for (unsigned j = k + 1u; j < reg_cnt; ++j) {
            if (cands[j].area > cands[best].area) best = j;
        }
        if (best != k) {
            mp_vis_region_t tmp = cands[k];
            cands[k] = cands[best];
            cands[best] = tmp;
        }
        const mp_vis_region_t *b = &cands[k];
        unsigned l = (unsigned)b->l * width / MP_VIS_OBJ_W;
        unsigned top = (unsigned)b->t * height / MP_VIS_OBJ_H;
        unsigned r = ((unsigned)b->r * width + MP_VIS_OBJ_W - 1u) / MP_VIS_OBJ_W;
        unsigned bot = ((unsigned)b->b * height + MP_VIS_OBJ_H - 1u) / MP_VIS_OBJ_H;
        if (r > width) r = width;
        if (bot > height) bot = height;
        if (r > l && bot > top) {
            out->match_boxes[out->match_count++] = (mp_vis_box_t){
                (uint16_t)l, (uint16_t)top, (uint16_t)(r - l), (uint16_t)(bot - top), 90u
            };
        }
    }
}

static inline void mp_vis_sample_color_and_regions(mp_vis_engine_t *e, const uint16_t *pixels,
                                                   unsigned width, unsigned height,
                                                   float nx, float ny, bool mirror_x,
                                                   mp_vis_color_result_t *out)
{
    mp_vis_sample_color_patch(pixels, width, height, nx, ny, mirror_x, out);
    mp_vis_match_color_regions(e, pixels, width, height, out);
}

/* ---------- 6. Full Vision Pipeline: Histogram, Focus, Salient Objects & Shapes ---------- */

static void mp_vis_analyze_photometry(const uint16_t *pixels, unsigned width, unsigned height,
                                      uint8_t hist16[16], uint8_t *out_luma,
                                      uint8_t *out_sharp, int8_t *out_ev_x10)
{
    if (!pixels || !width || !height) return;
    unsigned bins[16] = {0};
    unsigned luma_sum = 0u, samples = 0u;
    unsigned lap_sum = 0u, lap_cnt = 0u;

    const int gw = 24;
    const int gh = 18;
    uint8_t grid[24 * 18];
    for (int gy = 0; gy < gh; ++gy) {
        unsigned sy = ((unsigned)gy * height + height / (2u * (unsigned)gh)) / (unsigned)gh;
        if (sy >= height) sy = height - 1u;
        const uint16_t *row = pixels + sy * width;
        for (int gx = 0; gx < gw; ++gx) {
            unsigned sx = ((unsigned)gx * width + width / (2u * (unsigned)gw)) / (unsigned)gw;
            if (sx >= width) sx = width - 1u;
            uint32_t c = mp_rgb888_from_565(row[sx]);
            unsigned y8 = (((c >> 16u) & 0xFFu) * 77u +
                           ((c >> 8u) & 0xFFu) * 150u +
                           (c & 0xFFu) * 29u) >> 8u;
            grid[gy * gw + gx] = (uint8_t)y8;
            ++bins[y8 >> 4u];
            luma_sum += y8;
            ++samples;
        }
    }
    for (int gy = 1; gy < gh - 1; ++gy) {
        for (int gx = 1; gx < gw - 1; ++gx) {
            int c = (int)grid[gy * gw + gx];
            int lap = mp_vis_abs(4 * c - (int)grid[gy * gw + gx - 1] -
                                 (int)grid[gy * gw + gx + 1] -
                                 (int)grid[(gy - 1) * gw + gx] -
                                 (int)grid[(gy + 1) * gw + gx]);
            lap_sum += (unsigned)lap;
            ++lap_cnt;
        }
    }
    unsigned max_bin = 1u;
    for (int i = 0; i < 16; ++i) if (bins[i] > max_bin) max_bin = bins[i];
    if (hist16) {
        for (int i = 0; i < 16; ++i) {
            hist16[i] = (uint8_t)((bins[i] * 100u + max_bin / 2u) / max_bin);
        }
    }
    int avg = samples ? (int)(luma_sum / samples) : 118;
    int sharp = lap_cnt ? mp_vis_clip((int)((lap_sum * 3u) / (lap_cnt * 2u)), 0, 100) : 0;
    if (out_luma) *out_luma = (uint8_t)mp_vis_clip(avg, 0, 255);
    if (out_sharp) *out_sharp = (uint8_t)sharp;
    if (out_ev_x10) *out_ev_x10 = (int8_t)mp_vis_clip((avg - 118) / 5, -20, 20);
}

static void mp_vis_analyze_scene(mp_vis_engine_t *e, const uint16_t *pixels,
                                 unsigned width, unsigned height, uint32_t now_ms,
                                 bool force_now, mp_vis_scene_report_t *out)
{
    if (!e || !pixels || !width || !height || width > 480u || height > 480u || !out) return;
    if (!force_now && e->active_mode == 3u && out->valid &&
        e->last_obj_ms != 0u && (now_ms - e->last_obj_ms) < 85u) {
        return;
    }
    e->active_mode = 3u;
    e->last_obj_ms = now_ms;
    e->last_w = width;
    e->last_h = height;

    mp_vis_obj_scratch_t *sc = &e->u.obj;
    unsigned xs[MP_VIS_OBJ_W + 1u];
    for (unsigned x = 0u; x <= MP_VIS_OBJ_W; ++x) xs[x] = x * width / MP_VIS_OBJ_W;

    unsigned bins[16] = {0};
    unsigned luma_sum = 0u, r_sum = 0u, g_sum = 0u, b_sum = 0u;
    unsigned border_r = 0u, border_g = 0u, border_b = 0u, border_n = 0u;

    /* 1. Area-average downsample to 80x60 RGB + BT.601 luma */
    for (unsigned y = 0u; y < MP_VIS_OBJ_H; ++y) {
        const unsigned y0 = y * height / MP_VIS_OBJ_H;
        const unsigned y1 = (unsigned)mp_vis_max((int)y0 + 1, (int)((y + 1u) * height / MP_VIS_OBJ_H));
        for (unsigned x = 0u; x < MP_VIS_OBJ_W; ++x) {
            const unsigned x0 = xs[x];
            const unsigned x1 = (unsigned)mp_vis_max((int)x0 + 1, (int)xs[x + 1u]);
            unsigned r = 0u, g = 0u, b = 0u;
            for (unsigned yy = y0; yy < y1; ++yy) {
                const uint16_t *row = pixels + yy * width;
                for (unsigned xx = x0; xx < x1; ++xx) {
                    const uint16_t p = row[xx];
                    r += (p >> 11u) & 31u;
                    g += (p >> 5u) & 63u;
                    b += p & 31u;
                }
            }
            const unsigned cnt = (x1 - x0) * (y1 - y0);
            r = (r * 255u + cnt * 31u / 2u) / (cnt * 31u);
            g = (g * 255u + cnt * 63u / 2u) / (cnt * 63u);
            b = (b * 255u + cnt * 31u / 2u) / (cnt * 31u);
            const unsigned i = y * MP_VIS_OBJ_W + x;
            sc->r[i] = (uint8_t)r;
            sc->g[i] = (uint8_t)g;
            sc->b[i] = (uint8_t)b;
            const uint8_t y8 = (uint8_t)((77u * r + 150u * g + 29u * b + 128u) >> 8u);
            sc->luma[i] = y8;
            ++bins[y8 >> 4u];
            luma_sum += y8;
            r_sum += r;
            g_sum += g;
            b_sum += b;

            if (x < 3u || x >= MP_VIS_OBJ_W - 3u || y < 3u || y >= MP_VIS_OBJ_H - 3u) {
                border_r += r;
                border_g += g;
                border_b += b;
                ++border_n;
            }
        }
    }

    const int bg_r = border_n ? (int)(border_r / border_n) : 40;
    const int bg_g = border_n ? (int)(border_g / border_n) : 40;
    const int bg_b = border_n ? (int)(border_b / border_n) : 44;

    /* 2. Histogram, dynamic range contrast (p95 - p05), Laplacian sharpness & Sobel edge density */
    unsigned max_bin = 1u;
    for (int i = 0; i < 16; ++i) if (bins[i] > max_bin) max_bin = bins[i];
    unsigned acc = 0u, p05 = 0u, p95 = 15u;
    bool got_p05 = false;
    for (int i = 0; i < 16; ++i) {
        out->hist16[i] = (uint8_t)((bins[i] * 100u + max_bin / 2u) / max_bin);
        acc += bins[i];
        if (!got_p05 && acc * 20u >= MP_VIS_OBJ_N) { p05 = (unsigned)i; got_p05 = true; }
        if (acc * 20u >= MP_VIS_OBJ_N * 19u) { p95 = (unsigned)i; break; }
    }
    out->mean_luma = (uint8_t)(luma_sum / MP_VIS_OBJ_N);
    out->ev_x10 = (int8_t)mp_vis_clip(((int)out->mean_luma - 118) / 5, -20, 20);
    out->contrast_score = (uint8_t)mp_vis_clip((int)((p95 > p05 ? (p95 - p05) : 0u) * 100u / 13u), 0, 100);

    uint8_t avg_r = (uint8_t)(r_sum / MP_VIS_OBJ_N);
    uint8_t avg_g = (uint8_t)(g_sum / MP_VIS_OBJ_N);
    uint8_t avg_b = (uint8_t)(b_sum / MP_VIS_OBJ_N);
    out->dom_rgb888 = ((uint32_t)avg_r << 16u) | ((uint32_t)avg_g << 8u) | (uint32_t)avg_b;
    mp_vis_rgb_to_hsv_hsl(avg_r, avg_g, avg_b, &out->dom_hue, &out->dom_sat, &out->dom_val, NULL);
    out->tone = mp_vis_classify_tone(avg_r, avg_g, avg_b, NULL);

    /* 3. Per-cell Sobel edge + Laplacian focus + salient foreground mask */
    memset(sc->flags, 0, MP_VIS_OBJ_N);
    unsigned lap_sum = 0u, edge_cells = 0u, chroma_cells = 0u;
    const int gw = (int)MP_VIS_OBJ_W;
    const int gh = (int)MP_VIS_OBJ_H;

    for (int y = 1; y < gh - 1; ++y) {
        for (int x = 1; x < gw - 1; ++x) {
            const int i = y * gw + x;
            const int c = (int)sc->luma[i];
            const int gx = mp_vis_abs((int)sc->luma[i + 1] - (int)sc->luma[i - 1]);
            const int gy = mp_vis_abs((int)sc->luma[i + gw] - (int)sc->luma[i - gw]);
            const int grad = gx + gy;
            const int lap = mp_vis_abs(4 * c - (int)sc->luma[i - 1] - (int)sc->luma[i + 1] -
                                       (int)sc->luma[i - gw] - (int)sc->luma[i + gw]);
            lap_sum += (unsigned)lap;
            bool is_edge = (grad >= 36);
            if (is_edge) ++edge_cells;

            int r = (int)sc->r[i], g = (int)sc->g[i], b = (int)sc->b[i];
            int hi = mp_vis_max(r, mp_vis_max(g, b));
            int lo = mp_vis_min(r, mp_vis_min(g, b));
            int chroma = hi - lo;
            if (chroma >= 48) ++chroma_cells;

            int bg_diff = mp_vis_abs(r - bg_r) + mp_vis_abs(g - bg_g) + mp_vis_abs(b - bg_b);
            /* Salient foreground: chromatic subject, distinct albedo vs backdrop, or crisp high-contrast card */
            bool salient = (chroma >= 46 && hi >= 48) || (bg_diff >= 96) || (grad >= 56 && bg_diff >= 42);
            if (salient) {
                sc->flags[i] = (uint8_t)(1u | (is_edge ? 2u : 0u));
            }
        }
    }

    const unsigned inner_n = (unsigned)((gw - 2) * (gh - 2));
    out->sharpness_score = (uint8_t)mp_vis_clip((int)((lap_sum * 4u) / (inner_n * 3u)), 0, 100);
    out->edge_density = (uint8_t)mp_vis_clip((int)((edge_cells * 100u) / inner_n), 0, 100);

    /* 4. Morphological mask cleanup & BFS multi-object segmentation */
    mp_vis_clean_mask_grid(MP_VIS_OBJ_W, MP_VIS_OBJ_H, sc->flags, sc->mask, sc->work);
    mp_vis_region_t cands[MP_VIS_CANDIDATES];
    unsigned reg_cnt = mp_vis_extract_regions(MP_VIS_OBJ_W, MP_VIS_OBJ_H, sc->flags,
                                              sc->work, sc->queue, false, 2u, cands);

    /* Sort candidates descending by foreground support */
    for (unsigned i = 0u; i < reg_cnt; ++i) {
        unsigned best = i;
        for (unsigned j = i + 1u; j < reg_cnt; ++j) {
            if (cands[j].support > cands[best].support) best = j;
        }
        if (best != i) {
            mp_vis_region_t tmp = cands[i];
            cands[i] = cands[best];
            cands[best] = tmp;
        }
    }

    /* 5. Classify shape, dominant color & confidence for top 4 targets */
    out->obj_count = 0u;
    for (unsigned k = 0u; k < reg_cnt && out->obj_count < MP_VIS_MAX_BOXES; ++k) {
        const mp_vis_region_t *reg = &cands[k];
        int rw = reg->r - reg->l;
        int rh = reg->b - reg->t;
        if (rw < 4 || rh < 4) continue;
        /* Ignore full-frame backdrop wash covering >72% of view */
        if (reg->area * 100u > MP_VIS_OBJ_N * 72u) continue;

        unsigned tr = 0u, tg = 0u, tb = 0u, tcnt = 0u, tedges = 0u, tcorners = 0u, tcorner_tot = 0u;
        int cx_r = (reg->l + reg->r) / 2;
        int cy_r = (reg->t + reg->b) / 2;
        int cw = mp_vis_max(1, rw / 4);
        int ch = mp_vis_max(1, rh / 4);

        for (int y = reg->t; y < reg->b; ++y) {
            for (int x = reg->l; x < reg->r; ++x) {
                unsigned i = (unsigned)(y * gw + x);
                bool in_corner = ((x < reg->l + cw || x >= reg->r - cw) &&
                                  (y < reg->t + ch || y >= reg->b - ch));
                if (in_corner) ++tcorner_tot;
                if (sc->flags[i] & 1u) {
                    tr += sc->r[i];
                    tg += sc->g[i];
                    tb += sc->b[i];
                    ++tcnt;
                    if (sc->flags[i] & 2u) ++tedges;
                    if (in_corner) ++tcorners;
                }
            }
        }
        if (tcnt < 8u) continue;
        uint8_t or8 = (uint8_t)(tr / tcnt);
        uint8_t og8 = (uint8_t)(tg / tcnt);
        uint8_t ob8 = (uint8_t)(tb / tcnt);
        uint16_t oh = 0u;
        uint8_t os = 0u, ov = 0u;
        mp_vis_rgb_to_hsv_hsl(or8, og8, ob8, &oh, &os, &ov, NULL);

        unsigned box_area = (unsigned)(rw * rh);
        unsigned fill_pct = (tcnt * 100u) / (box_area > 0u ? box_area : 1u);
        unsigned edge_pct = (tedges * 100u) / tcnt;
        unsigned corner_pct = tcorner_tot ? ((tcorners * 100u) / tcorner_tot) : 50u;
        float aspect = (float)rw / (float)rh;

        /* Shape geometry decision tree */
        mp_vis_shape_t shape = MP_VIS_SHAPE_OBJECT;
        if (edge_pct >= 30u && os < 35u) {
            shape = MP_VIS_SHAPE_PATTERN;
        } else if (aspect >= 1.80f || aspect <= 0.56f) {
            shape = MP_VIS_SHAPE_BAR;
        } else if (aspect >= 0.72f && aspect <= 1.38f &&
                   fill_pct >= 54u && fill_pct <= 86u && corner_pct <= 52u) {
            shape = MP_VIS_SHAPE_SPHERE;
        } else if (fill_pct >= 74u && corner_pct >= 58u) {
            shape = MP_VIS_SHAPE_BLOCK;
        } else if (edge_pct >= 24u) {
            shape = MP_VIS_SHAPE_PATTERN;
        } else {
            shape = (corner_pct < 50u) ? MP_VIS_SHAPE_SPHERE : MP_VIS_SHAPE_BLOCK;
        }

        /* Confidence based on support solidity, chromatic/luma contrast & sharpness */
        int bg_d = mp_vis_abs((int)or8 - bg_r) + mp_vis_abs((int)og8 - bg_g) + mp_vis_abs((int)ob8 - bg_b);
        int conf = 62 + mp_vis_min(18, bg_d / 12) + mp_vis_min(10, (int)(fill_pct / 9u)) +
                   mp_vis_min(8, (int)(out->sharpness_score / 12u));
        if (shape == MP_VIS_SHAPE_PATTERN && edge_pct >= 30u) conf += 4;
        conf = mp_vis_clip(conf, 58, 98);

        unsigned l = (unsigned)reg->l * width / MP_VIS_OBJ_W;
        unsigned top = (unsigned)reg->t * height / MP_VIS_OBJ_H;
        unsigned r = ((unsigned)reg->r * width + MP_VIS_OBJ_W - 1u) / MP_VIS_OBJ_W;
        unsigned bot = ((unsigned)reg->b * height + MP_VIS_OBJ_H - 1u) / MP_VIS_OBJ_H;
        if (r > width) r = width;
        if (bot > height) bot = height;
        (void)cx_r;
        (void)cy_r;

        mp_vis_obj_t *dst = &out->objs[out->obj_count++];
        dst->x = (uint16_t)l;
        dst->y = (uint16_t)top;
        dst->w = (uint16_t)(r - l);
        dst->h = (uint16_t)(bot - top);
        dst->r = or8;
        dst->g = og8;
        dst->b = ob8;
        dst->rgb888 = ((uint32_t)or8 << 16u) | ((uint32_t)og8 << 8u) | (uint32_t)ob8;
        dst->hue = oh;
        dst->sat = os;
        dst->val = ov;
        dst->shape = shape;
        dst->confidence = (uint8_t)conf;
        dst->area_pct = (uint8_t)mp_vis_clip((int)((tcnt * 100u) / MP_VIS_OBJ_N), 1, 99);
        dst->edge_pct = (uint8_t)mp_vis_clip((int)edge_pct, 0, 100);
    }

    /* 6. Scene kind classification */
    if (out->mean_luma < 42u) {
        out->scene_kind = 3u; /* Low-light */
    } else if (out->edge_density >= 22u &&
               (out->obj_count > 0u && out->objs[0].shape == MP_VIS_SHAPE_PATTERN)) {
        out->scene_kind = 2u; /* High-contrast pattern / card */
    } else if (chroma_cells * 100u >= inner_n * 38u) {
        out->scene_kind = 4u; /* Vivid color chart */
    } else if (out->obj_count >= 2u) {
        out->scene_kind = 1u; /* Multi-object studio */
    } else {
        out->scene_kind = 0u; /* Minimal / single subject */
    }
    out->valid = true;
}

#ifdef __cplusplus
}
#endif
