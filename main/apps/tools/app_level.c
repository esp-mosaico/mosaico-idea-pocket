// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 1: Precision Spirit Level, Dual-BMM150 6-Axis Magnetic Probe,
 * and 6-Axis Magnetic Fingerprint Recognizer (水平磁探) — Starrett / Leica OLED.
 *  - Tab 0 (水平仪 / Level): Machined brushed-steel bezel, emerald-obsidian liquid
 *                    vial dome (#0A1912), ±1.5° dead-level haptic lock, one-tap
 *                    REF HOLD delta compare, and flat tabular pitch/roll readout.
 *  - Tab 1 (6轴磁探 / 6-Axis): Dual BMM150 (0x11 L + 0x12 R) auto-taring probe
 *                    (ΔB = B - B0) with per-axis chassis-magnet overflow masking,
 *                    360° vector arrow & N/S polarity, L/R edge proximity arcs,
 *                    full 6-axis live matrix (LX/LY/LZ + RX/RY/RZ with bipolar
 *                    bars & CLIP/SAT markers), toggleable dual-lane 6-axis rolling
 *                    oscilloscope, Geiger clicker, and live Mag ID center badge.
 *  - Tab 2 (磁印识别 / Mag ID): 6-slot NVS-persisted magnetic object calibrator &
 *                    real-time recognizer. Hold any magnetic accessory/object near
 *                    Mosaico, tap Learn (10-frame 6D capture), and recognize it
 *                    automatically with confidence % + chime/haptic on approach.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Starrett / Leica Precision OLED Palette & Geometry (Pure #000000, R60 Safe)
 * ========================================================================== */
#define LV_PI_F               3.14159265f
#define LV_DEG2RAD_F          0.0174532925f

/* Tab 0 Level Dial */
#define LV_DIAL_CX            240.0f
#define LV_DIAL_CY            216.0f
#define LV_DIAL_R             144.0f
#define LV_GLASS_R            117.0f
#define LV_BUBBLE_R           26.0f
#define LV_LOCK_ENTER_DEG     1.5f
#define LV_LOCK_EXIT_DEG      1.8f

/* Tab 1 Compact Radar Dial (leaves generous 110px 6-axis HUD below) */
#define LV_MAG_CX             240.0f
#define LV_MAG_CY             186.0f
#define LV_MAG_R              122.0f

#define LV_MAG_TARE_SAMPLES   6u
#define LV_MAG_LEARN_SAMPLES  10u
#define LV_MAG_HIST_LEN       48u
#define LV_MAG_HIST_STEP_MS   65u

#define LV_C_BG               MP_C_BG                   /* #000000 OLED */
#define LV_C_RULE             mp_rgb565(0x222528u)      /* 1px crisp hairline */
#define LV_C_DIM              mp_rgb565(0x6C7178u)      /* quiet label */
#define LV_C_SILVER           mp_rgb565(0xB8BDC6u)      /* brushed silver */

/* Starrett Brushed-Steel & Brass Bezel */
#define LV_C_STEEL_OUTER      mp_rgb565(0x191D20u)
#define LV_C_STEEL_RIM_HI     mp_rgb565(0x5E666Eu)
#define LV_C_STEEL_RIM_LO     mp_rgb565(0x0B0D0Fu)
#define LV_C_STEEL_TICK_MAJ   mp_rgb565(0xDCE2E8u)
#define LV_C_STEEL_TICK_MID   mp_rgb565(0x969EA6u)
#define LV_C_STEEL_TICK_MIN   mp_rgb565(0x525960u)
#define LV_C_BRASS            mp_rgb565(0xBFA05Au)

/* Emerald-Obsidian Liquid Vial Dome (#0A1912 base) */
#define LV_C_VIAL_BASE        mp_rgb565(0x0A1912u)
#define LV_C_VIAL_MID         mp_rgb565(0x0F251Bu)
#define LV_C_VIAL_CORE        mp_rgb565(0x143325u)
#define LV_C_VIAL_VIGNETTE    mp_rgb565(0x040B08u)
#define LV_C_VIAL_SHEEN       mp_rgb565(0x5D8F76u)
#define LV_C_ETCH_OUTER       mp_rgb565(0x274D3Bu)
#define LV_C_ETCH_MID         mp_rgb565(0x31624Au)
#define LV_C_ETCH_INNER       mp_rgb565(0x4A8C6Cu)
#define LV_C_ETCH_LBL         mp_rgb565(0x5B9377u)

/* Floating Air Bubble Optics */
#define LV_C_EMERALD          mp_rgb565(0x00E676u)
#define LV_C_EMERALD_CORE     mp_rgb565(0x70FFB8u)
#define LV_C_EMERALD_RIM      mp_rgb565(0xB4FFD8u)
#define LV_C_BUB_BODY         mp_rgb565(0x22B86Cu)
#define LV_C_BUB_CORE         mp_rgb565(0x63E6A4u)
#define LV_C_BUB_RIM          mp_rgb565(0x6CF2B0u)
#define LV_C_BUB_SHADOW       mp_rgb565(0x020805u)
#define LV_C_BUB_REFRACT      mp_rgb565(0x0B2E1Du)

/* Magnetic Probe & Mag ID Palette */
#define LV_C_POLE_N           mp_rgb565(0xE8362Du)      /* Leica red — North / SAT */
#define LV_C_POLE_S           mp_rgb565(0x38BDF8u)      /* crisp cyan — South */
#define LV_C_MAG_PLATE        mp_rgb565(0x090B0Du)
#define LV_C_MAG_WELL         mp_rgb565(0x050608u)
#define LV_C_MAG_RING         mp_rgb565(0x343941u)
#define LV_C_MAG_GRID         mp_rgb565(0x1C2128u)
#define LV_C_SEG_OFF          mp_rgb565(0x16191Du)
#define LV_C_PILL_BG          mp_rgb565(0x12151Au)
#define LV_C_CARD_BG          mp_rgb565(0x0C0F13u)
#define LV_C_CARD_SEL         mp_rgb565(0x16191Fu)
#define LV_C_CARD_MATCH       mp_rgb565(0x0A1F16u)

typedef struct {
    const char *zh;
    const char *en;
    uint32_t hex;
} lv_tag_preset_t;

static const lv_tag_preset_t k_tag_presets[MP_MAG_ICON_COUNT] = {
    {"底座", "Dock",    0x38BDF8u},
    {"手机", "Phone",   0xFF6A1Au},
    {"耳机", "Buds",    0x00E676u},
    {"磁铁", "Magnet",  0xE8362Du},
    {"友机", "Mosaico", 0xF5B731u},
    {"钥匙", "Keys",    0x94A3B8u},
    {"模块", "Module",  0xA78BFAu},
    {"物件", "Object",  0x2DD4BFu},
};

typedef struct {
    uint8_t tab;                 /* 0=Level, 1=6-Axis Probe, 2=Mag ID Recognizer */
    bool init_done;
    float zero_pitch;
    float zero_roll;
    float disp_pitch;
    float disp_roll;
    bool was_locked;
    /* Tab 0 Reference Hold / Compare */
    bool ref_held;
    float ref_pitch;
    float ref_roll;
    uint32_t cal_flash_ms;

    /* Dual-BMM150 6-Axis Probe State */
    bool mag_tare_ready;
    bool mag_taring;
    uint8_t mag_tare_n;
    uint8_t mag_base_valid_axes;    /* 6-bit mask: axes valid at static baseline */
    uint8_t mag_base_overflow_axes; /* 6-bit mask: axes permanently clipped by chassis */
    uint8_t mag_acc_n[6];
    float mag_base[6];
    float mag_acc[6];
    bool mag_has0;
    bool mag_has1;
    uint8_t cur_ok_mask;            /* 6-bit mask: currently valid & baseline-referenced */
    uint8_t cur_new_sat;            /* 6-bit mask: baseline-valid axes now overflowing */
    uint8_t cur_unclip;             /* 6-bit mask: baseline-clipped axes pulled into range */
    bool mag_sat0;
    bool mag_sat1;
    float raw_d6[6];                /* instant 6-axis ΔB: [Lx, Ly, Lz, Rx, Ry, Rz] */
    float disp_d6[6];               /* smoothed 6-axis ΔB */
    float disp_d0;                  /* smoothed |ΔB_L| (µT) */
    float disp_d1;                  /* smoothed |ΔB_R| (µT) */
    float disp_delta;               /* smoothed combined |ΔB| (µT) */
    float disp_dx;                  /* combined X for radar arrow */
    float disp_dy;                  /* combined Y for radar arrow */
    float disp_dz;                  /* combined Z for N/S polarity */
    float disp_vec_rad;
    bool vec_active;
    int8_t polarity;                /* +1=N, -1=S, 0=neutral */
    float peak_ut;
    bool geiger_on;
    bool scope_mode;                /* Tab 1: false=6-Axis Matrix, true=Dual 6-Axis Scope */
    uint32_t last_geiger_ms;
    uint32_t mag_tare_flash_ms;
    uint32_t hist_accum_ms;
    uint8_t hist_head;
    uint8_t hist_count;
    int16_t hist_6[6][LV_MAG_HIST_LEN];

    /* Tab 2: 6-Axis Magnetic Fingerprint Calibration & Recognizer */
    uint8_t sel_slot;               /* 0..MP_MAG_TAG_MAX-1 */
    bool learn_active;
    uint8_t learn_slot;
    uint8_t learn_frames;
    uint8_t learn_n[6];
    uint8_t learn_sat_mask;
    uint8_t learn_unclip_mask;
    float learn_acc[6];
    float learn_sq[6];
    uint32_t learn_flash_ms;
    uint32_t warn_flash_ms;

    uint8_t slot_score[MP_MAG_TAG_MAX]; /* live 0..100 match confidence per slot */
    int8_t cand_slot;
    uint8_t cand_streak;
    uint8_t drop_streak;
    int8_t matched_slot;            /* -1=none, 0..5=locked recognized object */
    uint8_t matched_conf;           /* 0..100 */
    uint32_t match_flash_ms;
    uint32_t last_match_sfx_ms;
    int8_t last_sfx_slot;
} level_state_t;

_Static_assert(sizeof(level_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "level_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ============================================================================
 * Pure-Float & Integer Formatting Helpers (ZERO double, ZERO %f)
 * ========================================================================== */
static bool lv_is_finite_f(float x)
{
    uint32_t bits = 0u;
    memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static float lv_safe_f(float x)
{
    return lv_is_finite_f(x) ? x : 0.0f;
}

static int lv_round_i(float v)
{
    return (v >= 0.0f) ? (int)(v + 0.5f) : (int)(v - 0.5f);
}

static int lv_round_tenths(float v)
{
    float clamped = mp_clampf(v, -999.9f, 999.9f);
    return mp_clampi(lv_round_i(clamped * 10.0f), -9999, 9999);
}

static void lv_fmt_signed_deg(char *buf, size_t cap, float deg)
{
    int t = lv_round_tenths(deg);
    int at = (t < 0) ? -t : t;
    char sign = (t < 0) ? '-' : '+';
    snprintf(buf, cap, "%c%d.%d°", sign, at / 10, at % 10);
}

static float lv_log_norm(float ut, float full_ut)
{
    if (ut <= 0.0f || full_ut <= 0.0f) return 0.0f;
    float n = logf(1.0f + ut * 0.06f) / logf(1.0f + full_ut * 0.06f);
    return mp_clampf(n, 0.0f, 1.0f);
}

static uint16_t lv_flux_color(float ut, bool sat)
{
    if (sat || ut >= 450.0f) return LV_C_POLE_N;
    if (ut >= 180.0f) return MP_C_ORANGE;
    if (ut >= 60.0f) return MP_C_WARN;
    if (ut >= 18.0f) return LV_C_EMERALD;
    return LV_C_DIM;
}

static const lv_tag_preset_t *lv_tag_preset(const mp_store_t *store, uint8_t slot)
{
    uint8_t idx = (slot < MP_MAG_TAG_MAX) ? (uint8_t)(slot % MP_MAG_ICON_COUNT) : 0u;
    if (store && slot < MP_MAG_TAG_MAX) {
        idx = (uint8_t)(store->mag_tags[slot].icon_id % MP_MAG_ICON_COUNT);
    }
    return &k_tag_presets[idx];
}

static uint8_t lv_popcount6(uint8_t m)
{
    uint8_t c = 0u;
    for (int i = 0; i < 6; ++i) {
        if (m & (1u << i)) c++;
    }
    return c;
}

static float lv_tag_mag_ut(const mp_mag_tag_t *t)
{
    if (!t || !t->valid) return 0.0f;
    float s2 = 0.0f;
    for (int a = 0; a < 6; ++a) {
        if (t->mask & (1u << a)) {
            float v = (float)t->vec[a];
            s2 += v * v;
        }
    }
    float m = mp_sqrtf(s2);
    if (t->sat_mask && m < 1200.0f) m = 1200.0f;
    if (t->unclip_mask && m < 400.0f) m = 400.0f;
    return m;
}

static void lv_bubble_pos(float pitch, float roll, float *out_x, float *out_y)
{
    float tilt = mp_sqrtf(roll * roll + pitch * pitch);
    float bx = 0.0f, by = 0.0f;
    if (tilt > 0.001f) {
        float rad_px = 86.0f * (tilt / (tilt + 8.0f));
        bx = (roll / tilt) * rad_px;
        by = (pitch / tilt) * rad_px;
    }
    *out_x = LV_DIAL_CX + bx;
    *out_y = LV_DIAL_CY - by;
}

/* Extract dual BMM150 6-axis vectors + per-axis valid/overflow bitmasks */
static bool lv_read_dual_mag(const mp_sensors_t *s,
                             bool *has0, bool *has1, float v6[6],
                             uint8_t *valid_axes, uint8_t *ovf_axes)
{
    *has0 = false;
    *has1 = false;
    *valid_axes = 0u;
    *ovf_axes = 0u;
    for (int a = 0; a < 6; ++a) v6[a] = 0.0f;
    if (!s || !s->mag_valid) return false;

    if (s->mag0_valid || s->mag1_valid) {
        if (s->mag0_valid) {
            *has0 = true;
            v6[0] = lv_safe_f(s->mag0_x_ut);
            v6[1] = lv_safe_f(s->mag0_y_ut);
            v6[2] = lv_safe_f(s->mag0_z_ut);
        }
        if (s->mag1_valid) {
            *has1 = true;
            v6[3] = lv_safe_f(s->mag1_x_ut);
            v6[4] = lv_safe_f(s->mag1_y_ut);
            v6[5] = lv_safe_f(s->mag1_z_ut);
        }
        *valid_axes = s->mag_valid_axes;
        *ovf_axes = s->mag_overflow_axes;
        if (*valid_axes == 0u && *ovf_axes == 0u) {
            if (*has0) *valid_axes |= 0x07u;
            if (*has1) *valid_axes |= 0x38u;
        }
        return true;
    }

    /* Legacy fallback: only mag_x/y/z_ut or mag_field_ut/heading populated */
    *has0 = true;
    if (fabsf(lv_safe_f(s->mag_x_ut)) > 0.01f ||
        fabsf(lv_safe_f(s->mag_y_ut)) > 0.01f ||
        fabsf(lv_safe_f(s->mag_z_ut)) > 0.01f) {
        v6[0] = lv_safe_f(s->mag_x_ut);
        v6[1] = lv_safe_f(s->mag_y_ut);
        v6[2] = lv_safe_f(s->mag_z_ut);
    } else {
        float fld = lv_safe_f(s->mag_field_ut);
        float rad = lv_safe_f(s->mag_heading_deg) * LV_DEG2RAD_F;
        v6[0] = mp_sinf(rad) * fld;
        v6[1] = mp_cosf(rad) * fld;
        v6[2] = fld * 0.4f;
    }
    *ovf_axes = s->mag_overflow_axes & 0x07u;
    *valid_axes = (uint8_t)(0x07u & ~(*ovf_axes));
    return true;
}

static void lv_start_mag_tare(mp_ctx_t *ctx, level_state_t *st, bool user_triggered)
{
    if (!st) return;
    if (user_triggered && (!ctx || !ctx->sensors || !ctx->sensors->mag_valid)) {
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        }
        return;
    }
    st->mag_taring = true;
    st->mag_tare_ready = false;
    st->mag_tare_n = 0u;
    st->mag_base_valid_axes = 0u;
    st->mag_base_overflow_axes = 0u;
    memset(st->mag_acc_n, 0, sizeof(st->mag_acc_n));
    memset(st->mag_acc, 0, sizeof(st->mag_acc));
    st->cur_ok_mask = 0u;
    st->cur_new_sat = 0u;
    st->cur_unclip = 0u;
    st->mag_sat0 = false;
    st->mag_sat1 = false;
    memset(st->raw_d6, 0, sizeof(st->raw_d6));
    memset(st->disp_d6, 0, sizeof(st->disp_d6));
    st->disp_d0 = st->disp_d1 = st->disp_delta = 0.0f;
    st->disp_dx = st->disp_dy = st->disp_dz = 0.0f;
    st->vec_active = false;
    st->polarity = 0;
    st->peak_ut = 0.0f;
    st->hist_head = 0u;
    st->hist_count = 0u;
    st->hist_accum_ms = 0u;
    memset(st->hist_6, 0, sizeof(st->hist_6));
    st->learn_active = false;
    st->matched_slot = -1;
    st->matched_conf = 0u;
    st->cand_slot = -1;
    st->cand_streak = 0u;
    st->drop_streak = 0u;
    memset(st->slot_score, 0, sizeof(st->slot_score));
    if (user_triggered && ctx) {
        st->mag_tare_flash_ms = 550u;
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

static bool lv_start_learn(mp_ctx_t *ctx, level_state_t *st, uint8_t slot)
{
    if (!ctx || !st || !ctx->store || slot >= MP_MAG_TAG_MAX) return false;
    bool en = ctx->lang_en;
    if (!ctx->sensors || !ctx->sensors->mag_valid) {
        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
        if (ctx->toast) ctx->toast(ctx, en ? "Mag unavailable" : "磁力计未就绪");
        return false;
    }
    if (!st->mag_tare_ready) {
        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
        if (ctx->toast) ctx->toast(ctx, en ? "Wait for Tare" : "正在去本底，请稍候");
        return false;
    }
    bool has_signal = (st->disp_delta >= 25.0f) || (st->cur_new_sat != 0u) || (st->cur_unclip != 0u);
    if (!has_signal) {
        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        st->warn_flash_ms = 1600u;
        return false;
    }
    st->warn_flash_ms = 0u;
    st->sel_slot = slot;
    st->learn_active = true;
    st->learn_slot = slot;
    st->learn_frames = 0u;
    st->learn_sat_mask = 0u;
    st->learn_unclip_mask = 0u;
    memset(st->learn_n, 0, sizeof(st->learn_n));
    memset(st->learn_acc, 0, sizeof(st->learn_acc));
    memset(st->learn_sq, 0, sizeof(st->learn_sq));
    mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    return true;
}

static void lv_clear_slot(mp_ctx_t *ctx, level_state_t *st, uint8_t slot)
{
    if (!ctx || !st || !ctx->store || slot >= MP_MAG_TAG_MAX) return;
    mp_mag_tag_t *t = &ctx->store->mag_tags[slot];
    if (!t->valid) return;
    uint8_t keep_icon = t->icon_id;
    memset(t, 0, sizeof(*t));
    t->icon_id = keep_icon;
    if (st->matched_slot == (int8_t)slot) {
        st->matched_slot = -1;
        st->matched_conf = 0u;
    }
    st->slot_score[slot] = 0u;
    if (ctx->request_save) ctx->request_save(ctx);
    mp_audio_sfx(ctx->audio, MP_SFX_TAP);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Fingerprint cleared" : "已清除磁印");
}

static void lv_cycle_slot_label(mp_ctx_t *ctx, level_state_t *st, uint8_t slot)
{
    if (!ctx || !st || !ctx->store || slot >= MP_MAG_TAG_MAX) return;
    mp_mag_tag_t *t = &ctx->store->mag_tags[slot];
    t->icon_id = (uint8_t)((t->icon_id + 1u) % MP_MAG_ICON_COUNT);
    if (ctx->request_save) ctx->request_save(ctx);
    mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void lv_do_zero_cal(mp_ctx_t *ctx, level_state_t *st)
{
    if (!ctx || !st || !ctx->sensors) return;
    const mp_sensors_t *s = ctx->sensors;
    if (!s->imu_valid) {
        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "IMU Unavailable" : "姿态传感器未就绪");
        return;
    }
    float cur_p = s->pitch_deg - st->zero_pitch;
    float cur_r = s->roll_deg - st->zero_roll;
    bool has_offset = (fabsf(st->zero_pitch) > 0.35f || fabsf(st->zero_roll) > 0.35f);

    if (has_offset && fabsf(cur_p) < 0.35f && fabsf(cur_r) < 0.35f) {
        st->zero_pitch = 0.0f;
        st->zero_roll = 0.0f;
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Zero Reset" : "已恢复零点");
    } else {
        st->zero_pitch = lv_safe_f(s->pitch_deg);
        st->zero_roll = lv_safe_f(s->roll_deg);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Zero Calibrated" : "已归零校准");
    }
    st->ref_held = false;
    st->cal_flash_ms = 550u;
    mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

static void lv_toggle_ref_hold(mp_ctx_t *ctx, level_state_t *st)
{
    if (!ctx || !st || !ctx->sensors || !ctx->sensors->imu_valid) return;
    if (st->ref_held) {
        st->ref_held = false;
        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    } else {
        float raw_p = lv_safe_f(ctx->sensors->pitch_deg) - st->zero_pitch;
        float raw_r = lv_safe_f(ctx->sensors->roll_deg) - st->zero_roll;
        st->ref_held = true;
        st->ref_pitch = raw_p;
        st->ref_roll = raw_r;
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

/* ============================================================================
 * 6-Axis Magnetic Fingerprint Matcher (Cosine + Euclidean + Saturation Masks)
 * ========================================================================== */
static uint8_t lv_score_tag(const level_state_t *st, const mp_mag_tag_t *tag)
{
    if (!st || !tag || !tag->valid) return 0u;
    uint8_t common = (uint8_t)(st->cur_ok_mask & tag->mask);
    float dot = 0.0f, norm_c2 = 0.0f, norm_t2 = 0.0f, dist2 = 0.0f;
    int compared = 0;

    for (int a = 0; a < 6; ++a) {
        uint8_t bit = (uint8_t)(1u << a);
        if (common & bit) {
            float cv = st->disp_d6[a];
            float tv = (float)tag->vec[a];
            dot += cv * tv;
            norm_c2 += cv * cv;
            norm_t2 += tv * tv;
            float diff = cv - tv;
            dist2 += diff * diff;
            compared++;
        } else if ((st->cur_new_sat & bit) && (tag->sat_mask & bit)) {
            /* Both saturated on the same sensor axis: strong positive agreement */
            dot += 1500.0f * 1500.0f;
            norm_c2 += 1500.0f * 1500.0f;
            norm_t2 += 1500.0f * 1500.0f;
            compared++;
        }
    }

    float score = 0.0f;
    if (compared > 0 && norm_c2 > 16.0f && norm_t2 > 16.0f) {
        float nc = mp_sqrtf(norm_c2);
        float nt = mp_sqrtf(norm_t2);
        float cos_sim = dot / (nc * nt);
        float mag_ratio = (nc < nt) ? (nc / nt) : (nt / nc);
        float dist6 = mp_sqrtf(dist2);
        float tol = (float)((tag->tol_ut >= 24u) ? tag->tol_ut : 48u);

        if (mag_ratio >= 0.40f && (cos_sim >= 0.72f || dist6 <= tol * 1.15f)) {
            float dir_s = mp_clampf((cos_sim - 0.68f) / 0.30f, 0.0f, 1.0f);
            float dist_s = mp_clampf(1.0f - dist6 / (tol * 1.60f), 0.0f, 1.0f);
            float mag_s = mp_clampf((mag_ratio - 0.35f) / 0.60f, 0.0f, 1.0f);
            score = (dir_s * 0.48f + dist_s * 0.37f + mag_s * 0.15f) * 100.0f;
        }
    } else if (tag->sat_mask && st->cur_new_sat == tag->sat_mask) {
        score = 88.0f;
    } else if (tag->unclip_mask && st->cur_unclip == tag->unclip_mask) {
        score = 84.0f;
    }

    /* Saturation & unclip state consistency adjustments */
    if (tag->sat_mask != 0u || st->cur_new_sat != 0u) {
        if (st->cur_new_sat == tag->sat_mask) score += 8.0f;
        else score -= 18.0f;
    }
    if (tag->unclip_mask != 0u || st->cur_unclip != 0u) {
        if (st->cur_unclip == tag->unclip_mask) score += 8.0f;
        else score -= 14.0f;
    }

    return (uint8_t)mp_clampi(lv_round_i(score), 0, 99);
}

static void lv_update_mag_matcher(mp_ctx_t *ctx, level_state_t *st)
{
    if (!ctx || !st || !ctx->store) return;
    bool active_field = (st->disp_delta >= 20.0f) || (st->cur_new_sat != 0u) || (st->cur_unclip != 0u);
    if (!active_field) {
        memset(st->slot_score, 0, sizeof(st->slot_score));
        st->cand_slot = -1;
        st->cand_streak = 0u;
        if (st->matched_slot >= 0) {
            if (++st->drop_streak >= 3u) {
                st->matched_slot = -1;
                st->matched_conf = 0u;
                st->drop_streak = 0u;
            }
        }
        return;
    }

    int8_t best_slot = -1;
    uint8_t best_score = 0u;
    for (uint8_t i = 0u; i < MP_MAG_TAG_MAX; ++i) {
        uint8_t sc = lv_score_tag(st, &ctx->store->mag_tags[i]);
        st->slot_score[i] = sc;
        if (sc > best_score) {
            best_score = sc;
            best_slot = (int8_t)i;
        }
    }

    if (st->matched_slot >= 0) {
        uint8_t cur_sc = st->slot_score[(uint8_t)st->matched_slot];
        if (cur_sc >= 50u && (best_slot == st->matched_slot || best_score < cur_sc + 10u)) {
            st->matched_conf = cur_sc;
            st->drop_streak = 0u;
            st->cand_slot = -1;
            st->cand_streak = 0u;
            return;
        }
        if (cur_sc < 50u && best_score < 66u) {
            if (++st->drop_streak >= 3u) {
                st->matched_slot = -1;
                st->matched_conf = 0u;
                st->drop_streak = 0u;
            }
            return;
        }
    }

    if (best_slot >= 0 && best_score >= 66u) {
        if (st->cand_slot == best_slot) {
            if (st->cand_streak < 10u) st->cand_streak++;
        } else {
            st->cand_slot = best_slot;
            st->cand_streak = 1u;
        }
        if (st->cand_streak >= 3u) {
            bool is_new_lock = (st->matched_slot != best_slot);
            st->matched_slot = best_slot;
            st->matched_conf = best_score;
            st->drop_streak = 0u;
            if (is_new_lock) {
                mp_mag_tag_t *mt = &ctx->store->mag_tags[(uint8_t)best_slot];
                if (mt->hits < 9999u) mt->hits++;
                st->match_flash_ms = 650u;
                bool sfx_ready = (st->last_sfx_slot != best_slot) ||
                                 (ctx->now_ms - st->last_match_sfx_ms >= 1400u);
                if (sfx_ready && (st->tab == 1u || st->tab == 2u)) {
                    st->last_match_sfx_ms = ctx->now_ms;
                    st->last_sfx_slot = best_slot;
                    mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            }
        }
    } else {
        st->cand_slot = -1;
        st->cand_streak = 0u;
    }
}

/* ============================================================================
 * Lifecycle & Input
 * ========================================================================== */
static void lv_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    level_state_t *st = (level_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->matched_slot = -1;
    st->cand_slot = -1;
    st->last_sfx_slot = -1;

    uint8_t init_tab = tab;
    if (ctx && init_tab == 0u && ctx->initial_tab <= 2u) {
        init_tab = ctx->initial_tab;
    }
    st->tab = (init_tab <= 2u) ? init_tab : 0u;
    st->geiger_on = true;
    if (ctx && ctx->sensors) {
        if (ctx->sensors->imu_valid) {
            st->disp_pitch = lv_safe_f(ctx->sensors->pitch_deg);
            st->disp_roll = lv_safe_f(ctx->sensors->roll_deg);
            st->init_done = true;
        }
        if (ctx->sensors->mag_valid) {
            lv_start_mag_tare(ctx, st, false);
        }
    }
}

static void lv_exit(mp_ctx_t *ctx, void *state)
{
    level_state_t *st = (level_state_t *)state;
    if (st) {
        st->cal_flash_ms = 0u;
        st->mag_tare_flash_ms = 0u;
        st->learn_active = false;
        st->was_locked = false;
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void lv_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    level_state_t *st = (level_state_t *)state;
    if (!ctx || !st || !ctx->sensors) return;
    const mp_sensors_t *s = ctx->sensors;
    if (dt_ms > 200u) dt_ms = 200u;

    if (st->cal_flash_ms > 0u)
        st->cal_flash_ms = (dt_ms >= st->cal_flash_ms) ? 0u : (st->cal_flash_ms - dt_ms);
    if (st->mag_tare_flash_ms > 0u)
        st->mag_tare_flash_ms = (dt_ms >= st->mag_tare_flash_ms) ? 0u : (st->mag_tare_flash_ms - dt_ms);
    if (st->learn_flash_ms > 0u)
        st->learn_flash_ms = (dt_ms >= st->learn_flash_ms) ? 0u : (st->learn_flash_ms - dt_ms);
    if (st->warn_flash_ms > 0u)
        st->warn_flash_ms = (dt_ms >= st->warn_flash_ms) ? 0u : (st->warn_flash_ms - dt_ms);
    if (st->match_flash_ms > 0u)
        st->match_flash_ms = (dt_ms >= st->match_flash_ms) ? 0u : (st->match_flash_ms - dt_ms);

    float damp = mp_clampf((float)dt_ms * 0.015f, 0.10f, 0.48f);

    /* Tab 0 IMU tracking */
    if (s->imu_valid) {
        float tgt_p = lv_safe_f(s->pitch_deg);
        float tgt_r = lv_safe_f(s->roll_deg);
        if (!st->init_done) {
            st->disp_pitch = tgt_p;
            st->disp_roll = tgt_r;
            st->init_done = true;
        } else {
            st->disp_pitch += (tgt_p - st->disp_pitch) * damp;
            st->disp_roll += (tgt_r - st->disp_roll) * damp;
        }
    } else {
        st->init_done = false;
        st->was_locked = false;
    }

    if (st->tab == 0u && s->imu_valid) {
        float p = lv_safe_f(s->pitch_deg) - st->zero_pitch;
        float r = lv_safe_f(s->roll_deg) - st->zero_roll;
        bool locked = st->was_locked
                    ? (fabsf(p) <= LV_LOCK_EXIT_DEG && fabsf(r) <= LV_LOCK_EXIT_DEG)
                    : (fabsf(p) <= LV_LOCK_ENTER_DEG && fabsf(r) <= LV_LOCK_ENTER_DEG);
        if (locked && !st->was_locked && ctx->haptic) {
            ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        st->was_locked = locked;
    }

    /* Dual-BMM150 6-Axis Magnetic Probe & Recognizer tracking */
    bool has0 = false, has1 = false;
    uint8_t valid_axes = 0u, ovf_axes = 0u;
    float v6[6];
    bool mag_ok = lv_read_dual_mag(s, &has0, &has1, v6, &valid_axes, &ovf_axes);
    st->mag_has0 = has0;
    st->mag_has1 = has1;

    if (!mag_ok) {
        st->mag_taring = false;
        st->learn_active = false;
        st->mag_sat0 = false;
        st->mag_sat1 = false;
        st->matched_slot = -1;
        return;
    }

    if (!st->mag_tare_ready && !st->mag_taring) {
        lv_start_mag_tare(ctx, st, false);
    }

    if (st->mag_taring) {
        for (int a = 0; a < 6; ++a) {
            bool chip_present = (a < 3) ? has0 : has1;
            if (chip_present && (valid_axes & (1u << a))) {
                st->mag_acc[a] += v6[a];
                st->mag_acc_n[a]++;
            }
        }
        st->mag_base_overflow_axes |= (uint8_t)(ovf_axes & 0x3Fu);
        st->mag_tare_n++;
        if (st->mag_tare_n >= LV_MAG_TARE_SAMPLES) {
            uint8_t bv = 0u;
            for (int a = 0; a < 6; ++a) {
                if (st->mag_acc_n[a] > 0u) {
                    st->mag_base[a] = st->mag_acc[a] / (float)st->mag_acc_n[a];
                    bv |= (uint8_t)(1u << a);
                } else {
                    st->mag_base[a] = 0.0f;
                }
            }
            st->mag_base_valid_axes = bv;
            st->mag_base_overflow_axes = (uint8_t)(st->mag_base_overflow_axes & ~bv);
            st->mag_taring = false;
            st->mag_tare_ready = true;
            st->mag_tare_flash_ms = 420u;
        }
        return;
    }

    /* Per-axis baseline subtraction across all 6 axes */
    uint8_t new_sat = (uint8_t)(ovf_axes & st->mag_base_valid_axes & 0x3Fu);
    uint8_t unclipped = (uint8_t)(valid_axes & st->mag_base_overflow_axes & 0x3Fu);
    uint8_t ok_mask = (uint8_t)(valid_axes & st->mag_base_valid_axes & 0x3Fu);
    st->cur_ok_mask = ok_mask;
    st->cur_new_sat = new_sat;
    st->cur_unclip = unclipped;

    bool sat0 = (new_sat & 0x07u) != 0u;
    bool sat1 = (new_sat & 0x38u) != 0u;
    st->mag_sat0 = sat0;
    st->mag_sat1 = sat1;

    float d6[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    for (int a = 0; a < 6; ++a) {
        bool chip_present = (a < 3) ? has0 : has1;
        uint8_t bit = (uint8_t)(1u << a);
        if (chip_present && (ok_mask & bit)) {
            d6[a] = v6[a] - st->mag_base[a];
        } else if (chip_present && (new_sat & bit)) {
            d6[a] = (st->disp_d6[a] < 0.0f) ? -1500.0f : 1500.0f;
        }
        st->raw_d6[a] = d6[a];
    }

    float m0 = 0.0f, m1 = 0.0f;
    if (has0) {
        m0 = sat0 ? 1500.0f : mp_sqrtf(d6[0] * d6[0] + d6[1] * d6[1] + d6[2] * d6[2]);
        if ((unclipped & 0x07u) != 0u && m0 < 400.0f) m0 = 400.0f;
    }
    if (has1) {
        m1 = sat1 ? 1500.0f : mp_sqrtf(d6[3] * d6[3] + d6[4] * d6[4] + d6[5] * d6[5]);
        if ((unclipped & 0x38u) != 0u && m1 < 400.0f) m1 = 400.0f;
    }

    /* Weighted combined 3D vector for radar arrow & N/S polarity */
    float d_comb[3] = {0.0f, 0.0f, 0.0f};
    for (int a = 0; a < 3; ++a) {
        bool a0 = has0 && ((ok_mask & (1u << a)) != 0u);
        bool a1 = has1 && ((ok_mask & (1u << (3 + a))) != 0u);
        if (a0 && a1) {
            float w0 = m0 + 10.0f;
            float w1 = m1 + 10.0f;
            d_comb[a] = (d6[a] * w0 + d6[3 + a] * w1) / (w0 + w1);
        } else if (a0) {
            d_comb[a] = d6[a];
        } else if (a1) {
            d_comb[a] = d6[3 + a];
        }
    }

    float comb_m = mp_sqrtf(d_comb[0] * d_comb[0] + d_comb[1] * d_comb[1] + d_comb[2] * d_comb[2]);
    float max_side = (m0 > m1) ? m0 : m1;
    float total_ut = (max_side > comb_m) ? max_side : comb_m;

    float mdamp = mp_clampf((float)dt_ms * 0.022f, 0.16f, 0.58f);
    for (int a = 0; a < 6; ++a) {
        st->disp_d6[a] += (d6[a] - st->disp_d6[a]) * mdamp;
    }
    st->disp_d0 += (m0 - st->disp_d0) * mdamp;
    st->disp_d1 += (m1 - st->disp_d1) * mdamp;
    st->disp_delta += (total_ut - st->disp_delta) * mdamp;
    st->disp_dx += (d_comb[0] - st->disp_dx) * mdamp;
    st->disp_dy += (d_comb[1] - st->disp_dy) * mdamp;
    st->disp_dz += (d_comb[2] - st->disp_dz) * mdamp;

    if (total_ut > st->peak_ut) {
        st->peak_ut = mp_clampf(total_ut, 0.0f, 9999.0f);
    }

    /* Planar XY vector arrow */
    float xy_m = mp_sqrtf(st->disp_dx * st->disp_dx + st->disp_dy * st->disp_dy);
    if (xy_m >= 12.0f) {
        float tgt_ang = mp_atan2f(-st->disp_dy, st->disp_dx);
        if (!st->vec_active) {
            st->disp_vec_rad = tgt_ang;
            st->vec_active = true;
        } else {
            float da = tgt_ang - st->disp_vec_rad;
            while (da > LV_PI_F) da -= 2.0f * LV_PI_F;
            while (da < -LV_PI_F) da += 2.0f * LV_PI_F;
            st->disp_vec_rad += da * mdamp;
        }
    } else if (xy_m < 8.0f) {
        st->vec_active = false;
    }

    /* Out-of-plane N/S polarity with hysteresis */
    if (st->disp_dz >= 20.0f) st->polarity = 1;
    else if (st->disp_dz <= -20.0f) st->polarity = -1;
    else if (fabsf(st->disp_dz) < 12.0f) st->polarity = 0;

    /* Push 6-axis dual oscilloscope ring buffer */
    st->hist_accum_ms += dt_ms;
    if (st->hist_accum_ms >= LV_MAG_HIST_STEP_MS) {
        st->hist_accum_ms = 0u;
        uint8_t idx = st->hist_head;
        for (int a = 0; a < 6; ++a) {
            st->hist_6[a][idx] = (int16_t)mp_clampf(st->disp_d6[a], -2500.0f, 2500.0f);
        }
        st->hist_head = (uint8_t)((idx + 1u) % LV_MAG_HIST_LEN);
        if (st->hist_count < LV_MAG_HIST_LEN) st->hist_count++;
    }

    /* 6-Axis Object Calibration Capture */
    if (st->learn_active && ctx->store) {
        for (int a = 0; a < 6; ++a) {
            if (ok_mask & (1u << a)) {
                float val = d6[a];
                st->learn_acc[a] += val;
                st->learn_sq[a] += val * val;
                st->learn_n[a]++;
            }
        }
        st->learn_sat_mask |= new_sat;
        st->learn_unclip_mask |= unclipped;
        st->learn_frames++;

        if (st->learn_frames >= LV_MAG_LEARN_SAMPLES) {
            mp_mag_tag_t *tag = &ctx->store->mag_tags[st->learn_slot];
            uint8_t keep_icon = tag->icon_id;
            uint8_t mask = 0u;
            float norm2 = 0.0f;
            float var_sum = 0.0f;
            int16_t captured[6] = {0, 0, 0, 0, 0, 0};

            for (int a = 0; a < 6; ++a) {
                if (st->learn_n[a] > 0u) {
                    float mean = st->learn_acc[a] / (float)st->learn_n[a];
                    float mean_sq = st->learn_sq[a] / (float)st->learn_n[a];
                    float var = mean_sq - mean * mean;
                    if (var > 0.0f) var_sum += var;
                    captured[a] = (int16_t)mp_clampi(lv_round_i(mean), -3000, 3000);
                    mask |= (uint8_t)(1u << a);
                    norm2 += mean * mean;
                }
            }
            float norm6 = mp_sqrtf(norm2);
            float jitter = mp_sqrtf(var_sum);
            bool valid_cap = (norm6 >= 20.0f) || (st->learn_sat_mask != 0u) || (st->learn_unclip_mask != 0u);
            st->learn_active = false;

            if (valid_cap) {
                memset(tag, 0, sizeof(*tag));
                tag->valid = 1u;
                tag->icon_id = keep_icon % MP_MAG_ICON_COUNT;
                tag->mask = mask;
                tag->sat_mask = st->learn_sat_mask;
                tag->unclip_mask = st->learn_unclip_mask;
                float tol = norm6 * 0.34f;
                if (jitter * 2.5f > tol) tol = jitter * 2.5f;
                if (tol < 36.0f) tol = 36.0f;
                if (tol > 450.0f) tol = 450.0f;
                tag->tol_ut = (uint16_t)lv_round_i(tol);
                memcpy(tag->vec, captured, sizeof(captured));
                tag->hits = 0u;
                if (ctx->request_save) ctx->request_save(ctx);
                st->learn_flash_ms = 650u;
                mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                if (ctx->toast) {
                    const lv_tag_preset_t *pr = lv_tag_preset(ctx->store, st->learn_slot);
                    char msg[40];
                    snprintf(msg, sizeof(msg), ctx->lang_en ? "Learned: %s" : "已标定：%s",
                             ctx->lang_en ? pr->en : pr->zh);
                    ctx->toast(ctx, msg);
                }
            } else {
                mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                if (ctx->toast) {
                    ctx->toast(ctx, ctx->lang_en ? "Signal too weak" : "磁场信号过弱，请靠近再标定");
                }
            }
        }
        return;
    }

    /* Live 6-Axis Object Matching (runs on Tab 1 & Tab 2!) */
    lv_update_mag_matcher(ctx, st);

    /* Geiger haptic + audio proximity clicks on Tab 1 (muted while locked to a recognized object) */
    if (st->tab == 1u && st->geiger_on && st->matched_slot < 0) {
        float g_ut = (sat0 || sat1) ? 1200.0f : st->disp_delta;
        if (g_ut >= 30.0f) {
            float u = lv_log_norm(g_ut - 25.0f, 600.0f);
            uint32_t interval = (uint32_t)(420.0f - u * 365.0f);
            if (interval < 55u) interval = 55u;
            if (ctx->now_ms - st->last_geiger_ms >= interval) {
                st->last_geiger_ms = ctx->now_ms;
                if (ctx->haptic) ctx->haptic(ctx, (g_ut >= 260.0f) ? MP_HAPTIC_CLICK : MP_HAPTIC_TICK);
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            }
        }
    }
}

static void lv_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    level_state_t *st = (level_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            lv_do_zero_cal(ctx, st);
        } else if (st->tab == 2u) {
            bool has_sig = (st->disp_delta >= 25.0f) || (st->cur_new_sat != 0u) || (st->cur_unclip != 0u);
            if (has_sig && st->mag_tare_ready) lv_start_learn(ctx, st, st->sel_slot);
            else lv_start_mag_tare(ctx, st, true);
        } else {
            lv_start_mag_tare(ctx, st, true);
        }
        return;
    }

    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
        ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        int dir = (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) ? 1 : -1;
        int next = mp_clampi((int)st->tab + dir, 0, 2);
        if ((uint8_t)next != st->tab) {
            st->tab = (uint8_t)next;
            if (st->tab >= 1u && !st->mag_tare_ready && !st->mag_taring) {
                lv_start_mag_tare(ctx, st, false);
            }
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (ev->type == MP_INP_DOUBLE_TAP && ev->y >= 56 && ev->y < 320 && st->tab <= 1u) {
        if (st->tab == 0u) lv_do_zero_cal(ctx, st);
        else lv_start_mag_tare(ctx, st, true);
        return;
    }

    if (ev->type != MP_INP_TAP) return;

    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    if (mp_compact_hit_right(ev->x, ev->y)) {
        if (st->tab == 0u) lv_do_zero_cal(ctx, st);
        else lv_start_mag_tare(ctx, st, true);
        return;
    }

    int tab_hit = mp_compact_tab_at(ev->x, ev->y, 3);
    if (tab_hit >= 0) {
        if ((uint8_t)tab_hit != st->tab) {
            st->tab = (uint8_t)tab_hit;
            if (st->tab >= 1u && !st->mag_tare_ready && !st->mag_taring) {
                lv_start_mag_tare(ctx, st, false);
            }
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Tab 0: Tap dial center or live bubble -> Reference Hold / Compare */
    if (st->tab == 0u && ctx->sensors && ctx->sensors->imu_valid) {
        float disp_p = st->disp_pitch - st->zero_pitch;
        float disp_r = st->disp_roll - st->zero_roll;
        float bcx = LV_DIAL_CX, bcy = LV_DIAL_CY;
        lv_bubble_pos(disp_p, disp_r, &bcx, &bcy);
        float cdx = (float)ev->x - LV_DIAL_CX;
        float cdy = (float)ev->y - LV_DIAL_CY;
        float bdx = (float)ev->x - bcx;
        float bdy = (float)ev->y - bcy;
        if (cdx * cdx + cdy * cdy <= 56.0f * 56.0f || bdx * bdx + bdy * bdy <= 40.0f * 40.0f) {
            lv_toggle_ref_hold(ctx, st);
        }
        return;
    }

    /* Tab 1: 6-Axis Probe interactive zones */
    if (st->tab == 1u) {
        /* Far-right Geiger pill (x=354..460, y=322..354) */
        if (ev->x >= 354 && ev->y >= 322 && ev->y <= 356) {
            st->geiger_on = !st->geiger_on;
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Mode pill or 6-axis panel body or dial center well -> toggle 6-Axis Matrix <-> Dual Scope */
        float cdx = (float)ev->x - LV_MAG_CX;
        float cdy = (float)ev->y - LV_MAG_CY;
        if ((ev->y >= 322 && ev->y < 434) || (cdx * cdx + cdy * cdy <= 58.0f * 58.0f)) {
            st->scope_mode = !st->scope_mode;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        return;
    }

    /* Tab 2: Mag ID Calibration & Object Recognition zones */
    if (st->tab == 2u) {
        /* 6-slot grid: 2 cols x 3 rows (y=188..366) */
        if (ev->y >= 184 && ev->y <= 370 && ev->x >= 20 && ev->x <= 460) {
            int col = (ev->x >= 240) ? 1 : 0;
            int row = (ev->y < 246) ? 0 : ((ev->y < 308) ? 1 : 2);
            uint8_t slot = (uint8_t)(row * 2 + col);
            if (slot < MP_MAG_TAG_MAX) {
                bool was_sel = (st->sel_slot == slot);
                st->sel_slot = slot;
                if (was_sel && ctx->store && !ctx->store->mag_tags[slot].valid &&
                    ((st->disp_delta >= 25.0f) || st->cur_new_sat || st->cur_unclip)) {
                    lv_start_learn(ctx, st, slot);
                } else {
                    mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        }
        /* Bottom Action Bar (y=374..430) */
        if (ev->y >= 374 && ev->y < 432) {
            if (ev->x < 216) {
                lv_start_learn(ctx, st, st->sel_slot);
            } else if (ev->x < 350) {
                lv_cycle_slot_label(ctx, st, st->sel_slot);
            } else {
                lv_clear_slot(ctx, st, st->sel_slot);
            }
            return;
        }
    }
}

static bool lv_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                       int32_t p1, const char *p2, char *reply, size_t cap)
{
    level_state_t *st = (level_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "tab") == 0) {
        uint8_t next = 0u;
        if (p1 == 2 || (p2 && (strcmp(p2, "id") == 0 || strcmp(p2, "mag_id") == 0 ||
                               strcmp(p2, "recognize") == 0 || strcmp(p2, "learn") == 0))) {
            next = 2u;
        } else if (p1 == 1 || (p2 && (strcmp(p2, "mag") == 0 || strcmp(p2, "probe") == 0 ||
                                      strcmp(p2, "6axis") == 0 || strcmp(p2, "compass") == 0))) {
            next = 1u;
        }
        st->tab = next;
        if (st->tab >= 1u && !st->mag_tare_ready && !st->mag_taring) {
            lv_start_mag_tare(ctx, st, false);
        }
        if (reply && cap > 0u) snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "tare") == 0) {
        lv_start_mag_tare(ctx, st, true);
        if (reply && cap > 0u) snprintf(reply, cap, "Magnetic probe baseline tared.");
        return true;
    }
    if (strcmp(action, "geiger") == 0) {
        st->geiger_on = (p1 != 0);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"geiger\":%s}", st->geiger_on ? "true" : "false");
        return true;
    }
    if (strcmp(action, "scope") == 0) {
        st->scope_mode = (p1 != 0);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"scope\":%s}", st->scope_mode ? "true" : "false");
        return true;
    }
    if (strcmp(action, "learn") == 0) {
        uint8_t slot = (p1 >= 0 && p1 < (int32_t)MP_MAG_TAG_MAX) ? (uint8_t)p1 : st->sel_slot;
        st->tab = 2u;
        bool ok = lv_start_learn(ctx, st, slot);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"learning\":%s,\"slot\":%u}", ok ? "true" : "false", (unsigned)slot);
        return ok;
    }
    if (strcmp(action, "clear") == 0) {
        uint8_t slot = (p1 >= 0 && p1 < (int32_t)MP_MAG_TAG_MAX) ? (uint8_t)p1 : st->sel_slot;
        lv_clear_slot(ctx, st, slot);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"cleared\":%u}", (unsigned)slot);
        return true;
    }
    if (strcmp(action, "label") == 0) {
        uint8_t slot = st->sel_slot;
        if (ctx->store && slot < MP_MAG_TAG_MAX) {
            if (p1 >= 0 && p1 < (int32_t)MP_MAG_ICON_COUNT) {
                ctx->store->mag_tags[slot].icon_id = (uint8_t)p1;
                if (ctx->request_save) ctx->request_save(ctx);
            } else {
                lv_cycle_slot_label(ctx, st, slot);
            }
            const lv_tag_preset_t *pr = lv_tag_preset(ctx->store, slot);
            if (reply && cap > 0u) snprintf(reply, cap, "{\"slot\":%u,\"label\":\"%s\"}", (unsigned)slot, pr->en);
            return true;
        }
        return false;
    }
    if (strcmp(action, "status") == 0) {
        int learned = 0;
        if (ctx->store) {
            for (unsigned i = 0u; i < MP_MAG_TAG_MAX; ++i) {
                if (ctx->store->mag_tags[i].valid) learned++;
            }
        }
        const char *m_name = (st->matched_slot >= 0) ? lv_tag_preset(ctx->store, (uint8_t)st->matched_slot)->en : "";
        if (reply && cap > 0u) {
            snprintf(reply, cap,
                     "{\"l\":[%d,%d,%d],\"r\":[%d,%d,%d],\"mask\":%u,\"sat\":%u,\"match\":%d,\"name\":\"%s\",\"conf\":%u,\"learned\":%d}",
                     lv_round_i(st->disp_d6[0]), lv_round_i(st->disp_d6[1]), lv_round_i(st->disp_d6[2]),
                     lv_round_i(st->disp_d6[3]), lv_round_i(st->disp_d6[4]), lv_round_i(st->disp_d6[5]),
                     (unsigned)st->cur_ok_mask, (unsigned)st->cur_new_sat,
                     (int)st->matched_slot, m_name, (unsigned)st->matched_conf, learned);
        }
        return true;
    }
    if (strcmp(action, "zero") == 0 || strcmp(action, "calibrate") == 0) {
        if (st->tab >= 1u) {
            lv_start_mag_tare(ctx, st, true);
            if (reply && cap > 0u) snprintf(reply, cap, "Magnetic probe baseline tared.");
            return true;
        }
        if (!ctx->sensors || !ctx->sensors->imu_valid) {
            if (reply && cap > 0u) snprintf(reply, cap, "IMU unavailable.");
            return false;
        }
        st->zero_pitch = lv_safe_f(ctx->sensors->pitch_deg);
        st->zero_roll = lv_safe_f(ctx->sensors->roll_deg);
        st->cal_flash_ms = 550u;
        if (reply && cap > 0u) snprintf(reply, cap, "Level relative zero calibrated.");
        return true;
    }
    if (strcmp(action, "reset_zero") == 0) {
        st->zero_pitch = 0.0f;
        st->zero_roll = 0.0f;
        if (reply && cap > 0u) snprintf(reply, cap, "Level factory zero restored.");
        return true;
    }
    return false;
}

/* ============================================================================
 * Tab 0 Renderer: Machined Starrett Spirit Level (cx=240, cy=216, R=144)
 * ========================================================================== */
static void lv_render_spirit_level(mp_ctx_t *ctx, const level_state_t *st, mp_canvas_t *fb)
{
    const mp_sensors_t *s = ctx->sensors;
    bool en = ctx->lang_en;
    bool imu_ok = (s && s->imu_valid);

    float raw_p = imu_ok ? (lv_safe_f(s->pitch_deg) - st->zero_pitch) : 0.0f;
    float raw_r = imu_ok ? (lv_safe_f(s->roll_deg) - st->zero_roll) : 0.0f;
    float disp_p = imu_ok ? (st->disp_pitch - st->zero_pitch) : 0.0f;
    float disp_r = imu_ok ? (st->disp_roll - st->zero_roll) : 0.0f;
    bool locked = imu_ok && (fabsf(raw_p) <= LV_LOCK_ENTER_DEG && fabsf(raw_r) <= LV_LOCK_ENTER_DEG);

    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R + 1.0f, LV_C_STEEL_RIM_LO, 255u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R, LV_C_STEEL_OUTER, 255u);
    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R - 0.8f, 2.0f, 225.0f, 175.0f, LV_C_STEEL_RIM_HI, 175u);
    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R - 0.8f, 2.0f, 45.0f, 165.0f, LV_C_STEEL_RIM_LO, 210u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 124.0f, 1.4f,
                         locked ? LV_C_EMERALD : LV_C_BRASS, locked ? 200u : 195u);

    if (st->cal_flash_ms > 0u) {
        uint8_t a = (uint8_t)mp_clampi((int)(st->cal_flash_ms * 220u / 550u), 0, 220);
        mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R + 0.5f, 3.0f, LV_C_EMERALD, a);
    }

    for (int i = 0; i < 36; ++i) {
        float rad = ((float)i * 10.0f - 90.0f) * LV_DEG2RAD_F;
        float ca = mp_cosf(rad), sa = mp_sinf(rad);
        bool is_card = (i % 9 == 0);
        bool is_30 = (i % 3 == 0);
        float r_in = is_card ? 127.0f : (is_30 ? 130.0f : 133.5f);
        uint16_t tc = is_card ? (locked ? LV_C_EMERALD : LV_C_STEEL_TICK_MAJ)
                              : (is_30 ? LV_C_STEEL_TICK_MID : LV_C_STEEL_TICK_MIN);
        mp_gfx_line(fb,
                    LV_DIAL_CX + ca * r_in, LV_DIAL_CY + sa * r_in,
                    LV_DIAL_CX + ca * 140.5f, LV_DIAL_CY + sa * 140.5f,
                    is_card ? 2.4f : (is_30 ? 1.6f : 1.0f), tc, 255u);
    }

    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R + 3.0f, LV_C_VIAL_VIGNETTE, 255u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R, LV_C_VIAL_BASE, 255u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX - 10.0f, LV_DIAL_CY - 12.0f, 88.0f, LV_C_VIAL_MID, 175u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX - 18.0f, LV_DIAL_CY - 22.0f, 52.0f, LV_C_VIAL_CORE, 130u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R - 1.5f, 3.0f, LV_C_VIAL_VIGNETTE, 165u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R, 1.2f,
                         locked ? LV_C_EMERALD : LV_C_ETCH_INNER, locked ? 190u : 150u);

    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 92.0f, 1.1f, LV_C_ETCH_OUTER, 225u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 60.0f, 1.2f, LV_C_ETCH_MID, 235u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 30.0f, locked ? 2.2f : 1.5f,
                         locked ? LV_C_EMERALD : LV_C_ETCH_INNER, locked ? 245u : 235u);

    mp_gfx_hline(fb, (int)LV_DIAL_CX - 110, (int)LV_DIAL_CY, 100, LV_C_ETCH_OUTER, 185u);
    mp_gfx_hline(fb, (int)LV_DIAL_CX + 10,  (int)LV_DIAL_CY, 100, LV_C_ETCH_OUTER, 185u);
    mp_gfx_vline(fb, (int)LV_DIAL_CX, (int)LV_DIAL_CY - 110, 100, LV_C_ETCH_OUTER, 185u);
    mp_gfx_vline(fb, (int)LV_DIAL_CX, (int)LV_DIAL_CY + 10,  100, LV_C_ETCH_OUTER, 185u);

    mp_font_draw(fb, MP_FONT_SM, (int)LV_DIAL_CX + 5, (int)LV_DIAL_CY - 107, "15°", LV_C_ETCH_LBL, 200u);
    mp_font_draw(fb, MP_FONT_SM, (int)LV_DIAL_CX + 5, (int)LV_DIAL_CY - 77,  "5°",  LV_C_ETCH_LBL, 210u);

    if (imu_ok) {
        float bub_x = LV_DIAL_CX, bub_y = LV_DIAL_CY;
        lv_bubble_pos(disp_p, disp_r, &bub_x, &bub_y);

        if (st->ref_held) {
            float ref_x = LV_DIAL_CX, ref_y = LV_DIAL_CY;
            lv_bubble_pos(st->ref_pitch, st->ref_roll, &ref_x, &ref_y);
            mp_gfx_line(fb, ref_x, ref_y, bub_x, bub_y, 1.8f, LV_C_POLE_S, 195u);
            mp_gfx_fill_circle(fb, ref_x, ref_y, LV_BUBBLE_R - 4.0f, LV_C_POLE_S, 42u);
            mp_gfx_stroke_circle(fb, ref_x, ref_y, LV_BUBBLE_R - 3.0f, 1.8f, LV_C_POLE_S, 225u);
            mp_gfx_fill_circle(fb, ref_x, ref_y, 3.0f, LV_C_POLE_S, 240u);
        }

        mp_gfx_fill_circle(fb, bub_x + 3.5f, bub_y + 5.5f, LV_BUBBLE_R + 1.5f, LV_C_BUB_SHADOW, 130u);
        if (locked) {
            mp_gfx_fill_circle(fb, bub_x, bub_y, LV_BUBBLE_R + 7.0f, LV_C_EMERALD, 36u);
            mp_gfx_fill_circle(fb, bub_x, bub_y, LV_BUBBLE_R + 3.0f, LV_C_EMERALD, 62u);
        }

        uint16_t body_c = locked ? LV_C_EMERALD      : LV_C_BUB_BODY;
        uint16_t core_c = locked ? LV_C_EMERALD_CORE : LV_C_BUB_CORE;
        uint16_t rim_c  = locked ? LV_C_EMERALD_RIM  : LV_C_BUB_RIM;

        mp_gfx_fill_circle(fb, bub_x, bub_y, LV_BUBBLE_R, body_c, 215u);
        mp_gfx_stroke_circle(fb, bub_x, bub_y, LV_BUBBLE_R - 2.0f, 2.0f, LV_C_BUB_REFRACT, 110u);
        mp_gfx_fill_circle(fb, bub_x - 3.5f, bub_y - 4.5f, LV_BUBBLE_R * 0.72f, core_c, 180u);
        mp_gfx_stroke_circle(fb, bub_x, bub_y, LV_BUBBLE_R, 1.5f, rim_c, 240u);
        mp_gfx_fill_circle(fb, bub_x - 8.5f, bub_y - 9.5f, 5.8f, MP_C_WHITE, 235u);
        mp_gfx_fill_circle(fb, bub_x - 3.5f, bub_y - 13.5f, 2.2f, MP_C_WHITE, 185u);
        mp_gfx_arc(fb, bub_x, bub_y, LV_BUBBLE_R - 3.5f, 1.6f, 110.0f, 65.0f, rim_c, 150u);

        mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 3.0f,
                           locked ? MP_C_WHITE : MP_C_ORANGE, 245u);
        if (locked) {
            mp_font_draw_aligned(fb, MP_FONT_SM, 160, 310, 160, MP_ALIGN_CENTER,
                                 en ? "LEVEL" : "已水平", LV_C_EMERALD, 255u);
        } else if (st->ref_held) {
            mp_font_draw_aligned(fb, MP_FONT_SM, 150, 310, 180, MP_ALIGN_CENTER,
                                 en ? "REF HOLD" : "参考对比中", LV_C_POLE_S, 245u);
        }
    } else {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 140, 200, 200, MP_ALIGN_CENTER,
                             en ? "NO IMU" : "传感器未就绪", MP_C_WARN, 255u);
    }

    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R - 7.0f, 2.6f, 290.0f, 62.0f, LV_C_VIAL_SHEEN, 85u);

    mp_gfx_hline(fb, 24, 376, 432, LV_C_RULE, 255u);
    mp_gfx_vline(fb, 240, 384, 36, LV_C_RULE, 255u);

    char p_str[20], r_str[20];
    if (imu_ok) {
        if (st->ref_held) {
            lv_fmt_signed_deg(p_str, sizeof(p_str), raw_p - st->ref_pitch);
            lv_fmt_signed_deg(r_str, sizeof(r_str), raw_r - st->ref_roll);
        } else {
            lv_fmt_signed_deg(p_str, sizeof(p_str), raw_p);
            lv_fmt_signed_deg(r_str, sizeof(r_str), raw_r);
        }
    } else {
        snprintf(p_str, sizeof(p_str), "---°");
        snprintf(r_str, sizeof(r_str), "---°");
    }

    uint16_t val_col = !imu_ok ? LV_C_DIM
                     : (st->ref_held ? LV_C_POLE_S : (locked ? LV_C_EMERALD : MP_C_TEXT));
    uint16_t lbl_col = st->ref_held ? LV_C_POLE_S : LV_C_DIM;
    const char *p_lbl = st->ref_held ? (en ? "ΔP" : "Δ俯仰") : (en ? "PITCH" : "俯仰");
    const char *r_lbl = st->ref_held ? (en ? "ΔR" : "Δ横滚") : (en ? "ROLL"  : "横滚");

    int body_lh = mp_font_line_height(MP_FONT_BODY);
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int row_cy = 402;

    int pw_lbl = mp_font_measure(MP_FONT_SM, p_lbl);
    int pw_val = mp_font_measure(MP_FONT_BODY, p_str);
    int px0 = 132 - (pw_lbl + 10 + pw_val) / 2;
    mp_font_draw(fb, MP_FONT_SM,   px0,               row_cy - sm_lh / 2 + 1, p_lbl, lbl_col, 255u);
    mp_font_draw(fb, MP_FONT_BODY, px0 + pw_lbl + 10, row_cy - body_lh / 2,   p_str, val_col, 255u);

    int rw_lbl = mp_font_measure(MP_FONT_SM, r_lbl);
    int rw_val = mp_font_measure(MP_FONT_BODY, r_str);
    int rx0 = 348 - (rw_lbl + 10 + rw_val) / 2;
    mp_font_draw(fb, MP_FONT_SM,   rx0,               row_cy - sm_lh / 2 + 1, r_lbl, lbl_col, 255u);
    mp_font_draw(fb, MP_FONT_BODY, rx0 + rw_lbl + 10, row_cy - body_lh / 2,   r_str, val_col, 255u);
}

/* Draw one bipolar center-zero micro bar for an individual magnetic axis */
static void lv_draw_bipolar_bar(mp_canvas_t *fb, int x, int y, int w, int h,
                                float val_ut, uint16_t col, bool clipped_base, bool sat_ext)
{
    mp_gfx_fill_rect(fb, x, y, w, h, LV_C_SEG_OFF);
    int mid = x + w / 2;
    mp_gfx_vline(fb, mid, y, h, LV_C_RULE, 220u);
    if (clipped_base) {
        mp_gfx_fill_rect(fb, x + 2, y + 1, w - 4, h - 2, mp_rgb565(0x33240Au));
        return;
    }
    if (sat_ext) {
        mp_gfx_fill_rect(fb, x, y, w, h, LV_C_POLE_N);
        return;
    }
    float av = fabsf(val_ut);
    if (av < 2.0f) return;
    int half_w = w / 2 - 1;
    int px = (int)(lv_log_norm(av, 600.0f) * (float)half_w + 0.5f);
    if (px < 2) px = 2;
    if (px > half_w) px = half_w;
    if (val_ut >= 0.0f) {
        mp_gfx_fill_rect(fb, mid + 1, y, px, h, col);
    } else {
        mp_gfx_fill_rect(fb, mid - px, y, px, h, col);
    }
}

/* ============================================================================
 * Tab 1 Renderer: Dual-BMM150 6-Axis Probe + Full 6-Axis Matrix / Dual Scope
 * ========================================================================== */
static void lv_render_mag_probe(mp_ctx_t *ctx, const level_state_t *st, mp_canvas_t *fb)
{
    const mp_sensors_t *s = ctx->sensors;
    bool en = ctx->lang_en;
    bool mag_ok = (s && s->mag_valid);
    bool any_sat = mag_ok && (st->mag_sat0 || st->mag_sat1);
    float delta = mag_ok ? st->disp_delta : 0.0f;
    float d0 = mag_ok ? st->disp_d0 : 0.0f;
    float d1 = mag_ok ? st->disp_d1 : 0.0f;
    bool has_match = mag_ok && st->mag_tare_ready && (st->matched_slot >= 0);
    const lv_tag_preset_t *m_pr = has_match ? lv_tag_preset(ctx->store, (uint8_t)st->matched_slot) : NULL;
    uint16_t m_col = m_pr ? mp_rgb565(m_pr->hex) : LV_C_EMERALD;

    /* 1. Compact Radar Dial (cx=240, cy=186, R=122) */
    mp_gfx_fill_circle(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R, LV_C_MAG_PLATE, 255u);
    mp_gfx_stroke_circle(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R, 2.0f,
                         has_match ? m_col : (any_sat ? LV_C_POLE_N : LV_C_MAG_RING), 255u);

    if (st->mag_tare_flash_ms > 0u || st->match_flash_ms > 0u) {
        uint32_t fm = (st->match_flash_ms > st->mag_tare_flash_ms) ? st->match_flash_ms : st->mag_tare_flash_ms;
        uint8_t fa = (uint8_t)mp_clampi((int)(fm * 225u / 650u), 0, 225);
        mp_gfx_stroke_circle(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R + 1.5f, 3.0f,
                             (st->match_flash_ms > 0u) ? m_col : LV_C_EMERALD, fa);
    }

    mp_gfx_stroke_circle(fb, LV_MAG_CX, LV_MAG_CY, 104.0f, 1.0f, LV_C_MAG_GRID, 220u);
    mp_gfx_stroke_circle(fb, LV_MAG_CX, LV_MAG_CY, 80.0f,  1.0f, LV_C_MAG_GRID, 220u);
    mp_gfx_hline(fb, (int)LV_MAG_CX - 114, (int)LV_MAG_CY, 228, LV_C_MAG_GRID, 150u);
    mp_gfx_vline(fb, (int)LV_MAG_CX, (int)LV_MAG_CY - 114, 228, LV_C_MAG_GRID, 150u);

    for (int i = 0; i < 24; ++i) {
        float rad = ((float)i * 15.0f - 90.0f) * LV_DEG2RAD_F;
        float ca = mp_cosf(rad), sa = mp_sinf(rad);
        bool is_quad = (i % 6 == 0);
        float r_in = is_quad ? 110.0f : 114.0f;
        mp_gfx_line(fb,
                    LV_MAG_CX + ca * r_in, LV_MAG_CY + sa * r_in,
                    LV_MAG_CX + ca * 119.0f, LV_MAG_CY + sa * 119.0f,
                    is_quad ? 1.8f : 1.0f,
                    is_quad ? LV_C_SILVER : mp_rgb565(0x464B52u), 215u);
    }

    /* 2. Dual-BMM150 Left (S0 @ 270°) & Right (S1 @ 90°) Edge Proximity Arcs */
    mp_gfx_arc(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R - 1.0f, 4.2f, 218.0f, 104.0f, LV_C_SEG_OFF, 210u);
    mp_gfx_arc(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R - 1.0f, 4.2f,  38.0f, 104.0f, LV_C_SEG_OFF, 210u);

    if (mag_ok && st->mag_tare_ready) {
        if (st->mag_has0) {
            float n0 = st->mag_sat0 ? 1.0f : lv_log_norm(d0, 500.0f);
            float sw0 = n0 * 104.0f;
            if (sw0 >= 4.0f) {
                mp_gfx_arc(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R - 1.0f, 4.8f,
                           270.0f - sw0 * 0.5f, sw0, lv_flux_color(d0, st->mag_sat0), 245u);
            }
        }
        if (st->mag_has1) {
            float n1 = st->mag_sat1 ? 1.0f : lv_log_norm(d1, 500.0f);
            float sw1 = n1 * 104.0f;
            if (sw1 >= 4.0f) {
                mp_gfx_arc(fb, LV_MAG_CX, LV_MAG_CY, LV_MAG_R - 1.0f, 4.8f,
                           90.0f - sw1 * 0.5f, sw1, lv_flux_color(d1, st->mag_sat1), 245u);
            }
        }
    }

    /* Left & Right flanking chip readouts (x=24..108 and x=372..456) */
    bool l_hot = mag_ok && st->mag_tare_ready && (st->mag_sat0 || d0 >= 30.0f);
    bool r_hot = mag_ok && st->mag_tare_ready && (st->mag_sat1 || d1 >= 30.0f);
    uint16_t l_col = !st->mag_has0 ? LV_C_SEG_OFF : (l_hot ? lv_flux_color(d0, st->mag_sat0) : LV_C_SILVER);
    uint16_t r_col = !st->mag_has1 ? LV_C_SEG_OFF : (r_hot ? lv_flux_color(d1, st->mag_sat1) : LV_C_SILVER);
    char l_mag_s[16], r_mag_s[16];
    if (!mag_ok || !st->mag_has0) snprintf(l_mag_s, sizeof(l_mag_s), "--");
    else if (st->mag_sat0) snprintf(l_mag_s, sizeof(l_mag_s), "SAT");
    else snprintf(l_mag_s, sizeof(l_mag_s), "%d", lv_round_i(d0));
    if (!mag_ok || !st->mag_has1) snprintf(r_mag_s, sizeof(r_mag_s), "--");
    else if (st->mag_sat1) snprintf(r_mag_s, sizeof(r_mag_s), "SAT");
    else snprintf(r_mag_s, sizeof(r_mag_s), "%d", lv_round_i(d1));

    mp_font_draw_aligned(fb, MP_FONT_SM, 24, (int)LV_MAG_CY - 22, 82, MP_ALIGN_RIGHT,
                         en ? "L · 0x11" : "左 0x11", l_hot ? l_col : LV_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, (int)LV_MAG_CY - 2, 82, MP_ALIGN_RIGHT,
                         l_mag_s, l_col, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 374, (int)LV_MAG_CY - 22, 82, MP_ALIGN_LEFT,
                         en ? "R · 0x12" : "右 0x12", r_hot ? r_col : LV_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 374, (int)LV_MAG_CY - 2, 82, MP_ALIGN_LEFT,
                         r_mag_s, r_col, 255u);

    /* 3. Live 360° External Magnetic Vector Arrow */
    if (mag_ok && st->mag_tare_ready && st->vec_active) {
        float ca = mp_cosf(st->disp_vec_rad), sa = mp_sinf(st->disp_vec_rad);
        float px = -sa, py = ca;
        float n_vec = any_sat ? 1.0f : lv_log_norm(delta, 500.0f);
        float r_tip = 68.0f + n_vec * 44.0f;
        uint16_t vcol = has_match ? m_col
                      : ((st->polarity > 0) ? LV_C_POLE_N : ((st->polarity < 0) ? LV_C_POLE_S : MP_C_ORANGE));
        mp_gfx_line(fb,
                    LV_MAG_CX + ca * 58.0f, LV_MAG_CY + sa * 58.0f,
                    LV_MAG_CX + ca * (r_tip - 7.0f), LV_MAG_CY + sa * (r_tip - 7.0f),
                    3.6f, vcol, 255u);
        mp_gfx_fill_tri(fb,
                        LV_MAG_CX + ca * (r_tip + 3.0f), LV_MAG_CY + sa * (r_tip + 3.0f),
                        LV_MAG_CX + ca * (r_tip - 10.0f) + px * 6.5f, LV_MAG_CY + sa * (r_tip - 10.0f) + py * 6.5f,
                        LV_MAG_CX + ca * (r_tip - 10.0f) - px * 6.5f, LV_MAG_CY + sa * (r_tip - 10.0f) - py * 6.5f,
                        vcol, 255u);
        mp_gfx_fill_circle(fb, LV_MAG_CX + ca * r_tip, LV_MAG_CY + sa * r_tip, 9.5f, vcol, 48u);
    }

    /* 4. Central Readout Well (r=56) — Live Mag ID badge OR ΔB Hero */
    uint16_t well_ring = !mag_ok ? LV_C_DIM
                       : st->mag_taring ? LV_C_EMERALD
                       : has_match ? m_col
                       : any_sat ? LV_C_POLE_N
                       : (st->polarity > 0) ? LV_C_POLE_N
                       : (st->polarity < 0) ? LV_C_POLE_S
                       : (delta >= 35.0f ? MP_C_ORANGE : LV_C_MAG_RING);
    mp_gfx_fill_circle(fb, LV_MAG_CX, LV_MAG_CY, 56.0f, LV_C_MAG_WELL, 255u);
    mp_gfx_stroke_circle(fb, LV_MAG_CX, LV_MAG_CY, 56.0f, has_match ? 2.2f : 1.6f, well_ring, 240u);

    if (!mag_ok) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 184, 166, 112, MP_ALIGN_CENTER, "---", LV_C_DIM, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM,   184, 196, 112, MP_ALIGN_CENTER, en ? "NO MAG" : "未就绪", MP_C_WARN, 255u);
    } else if (st->mag_taring) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 184, 168, 112, MP_ALIGN_CENTER, en ? "TARING" : "去本底", LV_C_EMERALD, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM,   184, 198, 112, MP_ALIGN_CENTER, en ? "Hold still" : "保持静止", LV_C_DIM, 255u);
    } else if (has_match && m_pr) {
        char cf_s[20], dt_s[20];
        snprintf(cf_s, sizeof(cf_s), "%u%%", (unsigned)st->matched_conf);
        snprintf(dt_s, sizeof(dt_s), "%d ΔµT", lv_round_i(delta));
        mp_font_draw_aligned(fb, MP_FONT_SM,   186, 142, 108, MP_ALIGN_CENTER, en ? "MATCH" : "已识别", m_col, 255u);
        mp_font_draw_aligned(fb, MP_FONT_LG,   184, 163, 112, MP_ALIGN_CENTER, en ? m_pr->en : m_pr->zh, MP_C_WHITE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM,   186, 198, 108, MP_ALIGN_CENTER, cf_s, m_col, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM,   186, 217, 108, MP_ALIGN_CENTER, dt_s, LV_C_SILVER, 220u);
    } else {
        const char *top_lbl;
        uint16_t top_col;
        if (any_sat) { top_lbl = en ? "SAT" : "超量程"; top_col = LV_C_POLE_N; }
        else if (st->polarity > 0) { top_lbl = en ? "N POLE" : "N 极"; top_col = LV_C_POLE_N; }
        else if (st->polarity < 0) { top_lbl = en ? "S POLE" : "S 极"; top_col = LV_C_POLE_S; }
        else if (delta >= 22.0f) { top_lbl = en ? "FLUX" : "磁源"; top_col = MP_C_ORANGE; }
        else { top_lbl = en ? "ZEROED" : "已归零"; top_col = LV_C_EMERALD; }
        mp_font_draw_aligned(fb, MP_FONT_SM, 186, 140, 108, MP_ALIGN_CENTER, top_lbl, top_col, 255u);

        char val_s[16];
        if (any_sat) snprintf(val_s, sizeof(val_s), "SAT");
        else snprintf(val_s, sizeof(val_s), "%d", mp_clampi(lv_round_i(delta), 0, 9999));
        uint16_t num_col = any_sat ? LV_C_POLE_N : (delta >= 180.0f ? MP_C_ORANGE : MP_C_WHITE);
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, 184, 159, 112, MP_ALIGN_CENTER, val_s, num_col, 255u);

        const char *side_s = "Δ µT";
        if (st->mag_has0 && st->mag_has1) {
            bool left_dom = (d0 > d1 * 1.55f) && (d0 >= 35.0f || st->mag_sat0);
            bool right_dom = (d1 > d0 * 1.55f) && (d1 >= 35.0f || st->mag_sat1);
            if (left_dom && !st->mag_sat1) side_s = en ? "µT · L" : "µT · 左侧";
            else if (right_dom && !st->mag_sat0) side_s = en ? "µT · R" : "µT · 右侧";
            else if ((d0 >= 120.0f && d1 >= 120.0f) || (st->mag_sat0 && st->mag_sat1))
                side_s = en ? "µT · L+R" : "µT · 双侧";
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 184, 213, 112, MP_ALIGN_CENTER, side_s, LV_C_SILVER, 230u);
    }

    /* 5. Bottom 6-Axis Telemetry Strip (y=322..432) */
    mp_gfx_hline(fb, 24, 322, 432, LV_C_RULE, 255u);

    char hdr_s[48];
    int pk = mp_clampi(lv_round_i(st->peak_ut), 0, 9999);
    if (!st->scope_mode) {
        snprintf(hdr_s, sizeof(hdr_s), en ? "6-Axis ΔµT · PK %d" : "6轴 ΔµT · 峰 %d", pk);
    } else {
        snprintf(hdr_s, sizeof(hdr_s), en ? "6-Axis Scope · L / R" : "6轴示波 · 左上右下");
    }
    mp_font_draw(fb, MP_FONT_SM, 26, 330, hdr_s, LV_C_SILVER, 255u);

    /* Mode pill (x=270..350, y=327, w=80, h=24) */
    const int mp_x = 270, mp_y = 327, mp_w = 80, mp_h = 24;
    mp_gfx_fill_round_rect(fb, mp_x, mp_y, mp_w, mp_h, 12, LV_C_PILL_BG);
    mp_gfx_stroke_round_rect(fb, mp_x, mp_y, mp_w, mp_h, 12, 1,
                             st->scope_mode ? LV_C_POLE_S : LV_C_RULE, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, mp_x, mp_y + 1, mp_w, MP_ALIGN_CENTER,
                         st->scope_mode ? (en ? "Matrix" : "数值") : (en ? "Scope" : "波形"),
                         st->scope_mode ? LV_C_POLE_S : LV_C_SILVER, 255u);

    /* Geiger toggle pill (x=358..454, y=327, w=96, h=24) */
    const int gp_x = 358, gp_y = 327, gp_w = 96, gp_h = 24;
    mp_gfx_fill_round_rect(fb, gp_x, gp_y, gp_w, gp_h, 12, LV_C_PILL_BG);
    mp_gfx_stroke_round_rect(fb, gp_x, gp_y, gp_w, gp_h, 12, 1,
                             st->geiger_on ? MP_C_ORANGE : LV_C_RULE, st->geiger_on ? 210u : 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, gp_x, gp_y + 1, gp_w, MP_ALIGN_CENTER,
                         st->geiger_on ? (en ? "Tick ON" : "滴答 开") : (en ? "Tick OFF" : "滴答 关"),
                         st->geiger_on ? MP_C_ORANGE : LV_C_DIM, 255u);

    const uint16_t k_ax_col[3] = {MP_C_ORANGE, LV_C_EMERALD, LV_C_POLE_S};
    const char k_ax_ch[3] = {'X', 'Y', 'Z'};

    if (!st->scope_mode) {
        /* Full 6-Axis Live Dual-Chip Matrix: Row 0 = Left 0x11, Row 1 = Right 0x12 */
        for (int chip = 0; chip < 2; ++chip) {
            int ry = 358 + chip * 37;
            bool chip_ok = (chip == 0) ? st->mag_has0 : st->mag_has1;
            bool chip_hot = (chip == 0) ? l_hot : r_hot;
            uint16_t badge_c = !chip_ok ? LV_C_DIM : (chip_hot ? ((chip == 0) ? l_col : r_col) : LV_C_SILVER);
            mp_gfx_fill_round_rect(fb, 26, ry + 1, 34, 28, 7, LV_C_PILL_BG);
            mp_gfx_stroke_round_rect(fb, 26, ry + 1, 34, 28, 7, 1,
                                     chip_hot ? badge_c : LV_C_RULE, 220u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 26, ry + 4, 34, MP_ALIGN_CENTER,
                                 (chip == 0) ? (en ? "L" : "左") : (en ? "R" : "右"),
                                 badge_c, 255u);

            for (int a = 0; a < 3; ++a) {
                int ax = chip * 3 + a;
                uint8_t bit = (uint8_t)(1u << ax);
                int cx = 70 + a * 129;
                bool is_base_clip = (st->mag_base_overflow_axes & bit) != 0u;
                bool is_unclip = (st->cur_unclip & bit) != 0u;
                bool is_new_sat = (st->cur_new_sat & bit) != 0u;
                float val = st->disp_d6[ax];

                char cell[20];
                uint16_t txt_c = k_ax_col[a];
                if (!mag_ok || !chip_ok) {
                    snprintf(cell, sizeof(cell), "%c --", k_ax_ch[a]);
                    txt_c = LV_C_DIM;
                } else if (is_new_sat) {
                    snprintf(cell, sizeof(cell), "%c %s", k_ax_ch[a], en ? "SAT" : "超限");
                    txt_c = LV_C_POLE_N;
                } else if (is_unclip) {
                    snprintf(cell, sizeof(cell), "%c %s", k_ax_ch[a], en ? "UNCL" : "解饱");
                    txt_c = LV_C_POLE_S;
                } else if (is_base_clip) {
                    snprintf(cell, sizeof(cell), "%c %s", k_ax_ch[a], en ? "BASE" : "基饱");
                    txt_c = MP_C_WARN;
                } else {
                    int iv = mp_clampi(lv_round_i(val), -9999, 9999);
                    snprintf(cell, sizeof(cell), "%c %+d", k_ax_ch[a], iv);
                }
                mp_font_draw(fb, MP_FONT_SM, cx, ry, cell, txt_c, 255u);
                lv_draw_bipolar_bar(fb, cx, ry + 23, 118, 5,
                                    is_unclip ? 450.0f : val,
                                    is_unclip ? LV_C_POLE_S : k_ax_col[a],
                                    is_base_clip && !is_unclip, is_new_sat);
            }
        }
    } else {
        /* Full 6-Axis Dual-Lane Rolling Oscilloscope (Upper = L 0x11, Lower = R 0x12) */
        int max_abs = 80;
        uint8_t n = st->hist_count;
        uint8_t start = (n < LV_MAG_HIST_LEN) ? 0u : st->hist_head;
        for (uint8_t i = 0u; i < n; ++i) {
            uint8_t idx = (uint8_t)((start + i) % LV_MAG_HIST_LEN);
            for (int a = 0; a < 6; ++a) {
                int v = (int)st->hist_6[a][idx];
                if (v < 0) v = -v;
                if (v > max_abs) max_abs = v;
            }
        }
        const int ox = 56, ow = 398;
        float dx_px = (float)ow / (float)(LV_MAG_HIST_LEN - 1u);
        for (int chip = 0; chip < 2; ++chip) {
            int oy = 357 + chip * 38;
            int oh = 34;
            int mid_y = oy + oh / 2;
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, oy + 6, 26, MP_ALIGN_CENTER,
                                 (chip == 0) ? (en ? "L" : "左") : (en ? "R" : "右"),
                                 (chip == 0) ? l_col : r_col, 255u);
            mp_gfx_fill_round_rect(fb, ox, oy, ow, oh, 4, LV_C_MAG_WELL);
            mp_gfx_stroke_round_rect(fb, ox, oy, ow, oh, 4, 1, LV_C_RULE, 180u);
            mp_gfx_hline(fb, ox, mid_y, ow, LV_C_RULE, 200u);

            if (n >= 2u) {
                float inv_s = (float)(oh / 2 - 2) / (float)max_abs;
                for (int a = 0; a < 3; ++a) {
                    int ax = chip * 3 + a;
                    float px_prev = 0.0f, py_prev = 0.0f;
                    for (uint8_t i = 0u; i < n; ++i) {
                        uint8_t idx = (uint8_t)((start + i) % LV_MAG_HIST_LEN);
                        float x_cur = (float)ox + (float)i * dx_px;
                        float y_cur = (float)mid_y - (float)st->hist_6[ax][idx] * inv_s;
                        y_cur = mp_clampf(y_cur, (float)(oy + 1), (float)(oy + oh - 2));
                        if (i > 0u) {
                            mp_gfx_line(fb, px_prev, py_prev, x_cur, y_cur, 1.4f, k_ax_col[a], 235u);
                        }
                        px_prev = x_cur;
                        py_prev = y_cur;
                    }
                }
            }
        }
    }
}

/* ============================================================================
 * Tab 2 Renderer: 6-Axis Magnetic Fingerprint Calibration & Recognizer (Mag ID)
 * ========================================================================== */
static void lv_render_mag_id(mp_ctx_t *ctx, const level_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    bool mag_ok = (ctx->sensors && ctx->sensors->mag_valid);
    const mp_store_t *store = ctx->store;
    bool has_match = mag_ok && st->mag_tare_ready && (st->matched_slot >= 0);
    const lv_tag_preset_t *m_pr = has_match ? lv_tag_preset(store, (uint8_t)st->matched_slot) : NULL;
    uint16_t m_col = m_pr ? mp_rgb565(m_pr->hex) : LV_C_EMERALD;

    /* 1. Top Hero Live Recognition / Calibration Card (x=24..456, y=58..178, h=120) */
    const int hx = 24, hy = 58, hw = 432, hh = 120;
    uint16_t h_bg = has_match ? LV_C_CARD_MATCH : LV_C_MAG_WELL;
    uint16_t h_bd = st->learn_active ? LV_C_EMERALD
                  : (has_match ? m_col
                  : ((st->warn_flash_ms > 0u) ? MP_C_WARN
                  : ((st->learn_flash_ms > 0u) ? LV_C_EMERALD : LV_C_MAG_RING)));
    mp_gfx_fill_round_rect(fb, hx, hy, hw, hh, 14, h_bg);
    mp_gfx_stroke_round_rect(fb, hx, hy, hw, hh, 14, (has_match || st->learn_active || st->warn_flash_ms > 0u) ? 2 : 1, h_bd, 240u);

    const uint16_t k_ax_col[3] = {MP_C_ORANGE, LV_C_EMERALD, LV_C_POLE_S};
    const char *k_ax6_lbl[6] = {"LX", "LY", "LZ", "RX", "RY", "RZ"};

    if (!mag_ok) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, hx, hy + 44, hw, MP_ALIGN_CENTER,
                             en ? "Magnetometer Unavailable" : "磁力计未就绪", MP_C_WARN, 255u);
    } else if (st->learn_active) {
        const lv_tag_preset_t *lp = lv_tag_preset(store, st->learn_slot);
        char lt[48], sub[56];
        int pct = (int)((uint32_t)st->learn_frames * 100u / LV_MAG_LEARN_SAMPLES);
        snprintf(lt, sizeof(lt), en ? "Learning · %s (%d%%)" : "正在标定 · %s (%d%%)",
                 en ? lp->en : lp->zh, pct);
        snprintf(sub, sizeof(sub), en ? "Hold object steady · ΔB %d µT" : "请保持物件静止 · 磁变 %d µT",
                 lv_round_i(st->disp_delta));
        mp_font_draw(fb, MP_FONT_BODY, hx + 18, hy + 18, lt, LV_C_EMERALD, 255u);
        mp_gfx_fill_round_rect(fb, hx + 18, hy + 56, hw - 36, 14, 7, LV_C_SEG_OFF);
        int fill_w = (int)((uint32_t)(hw - 36) * st->learn_frames / LV_MAG_LEARN_SAMPLES);
        if (fill_w > 6) mp_gfx_fill_round_rect(fb, hx + 18, hy + 56, fill_w, 14, 7, LV_C_EMERALD);
        mp_font_draw(fb, MP_FONT_SM, hx + 18, hy + 86, sub, LV_C_SILVER, 255u);
    } else if (has_match && m_pr && store) {
        const mp_mag_tag_t *mt = &store->mag_tags[(uint8_t)st->matched_slot];
        char cf_s[16], sub[64];
        snprintf(cf_s, sizeof(cf_s), "%u%%", (unsigned)st->matched_conf);
        snprintf(sub, sizeof(sub), en ? "L %d · R %d µT · %u hits" : "左 %d · 右 %d µT · 识别 %u 次",
                 lv_round_i(st->disp_d0), lv_round_i(st->disp_d1), (unsigned)mt->hits);

        mp_gfx_fill_circle(fb, (float)(hx + 24), (float)(hy + 25), 5.0f, m_col, 255u);
        mp_font_draw(fb, MP_FONT_SM, hx + 36, hy + 14, en ? "6-AXIS RECOGNIZED" : "已识别 6 轴磁印", m_col, 255u);
        mp_font_draw(fb, MP_FONT_LG, hx + 18, hy + 42, en ? m_pr->en : m_pr->zh, MP_C_WHITE, 255u);
        /* Confidence pill */
        mp_gfx_fill_round_rect(fb, hx + 184, hy + 47, 68, 28, 14, LV_C_PILL_BG);
        mp_gfx_stroke_round_rect(fb, hx + 184, hy + 47, 68, 28, 14, 1, m_col, 235u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, hx + 184, hy + 49, 68, MP_ALIGN_CENTER, cf_s, m_col, 255u);
        mp_font_draw(fb, MP_FONT_SM, hx + 18, hy + 88, sub, LV_C_SILVER, 255u);

        /* Right compact 6-axis fingerprint vertical bars */
        for (int a = 0; a < 6; ++a) {
            int bx = hx + 276 + a * 24 + ((a >= 3) ? 8 : 0);
            int by = hy + 22, bh = 58;
            int mid = by + bh / 2;
            mp_gfx_fill_rect(fb, bx, by, 14, bh, LV_C_SEG_OFF);
            mp_gfx_hline(fb, bx, mid, 14, LV_C_RULE, 200u);
            float v = st->disp_d6[a];
            int ph = (int)(lv_log_norm(fabsf(v), 600.0f) * (float)(bh / 2 - 2) + 0.5f);
            if (ph > 1) {
                if (v >= 0.0f) mp_gfx_fill_rect(fb, bx + 2, mid - ph, 10, ph, k_ax_col[a % 3]);
                else mp_gfx_fill_rect(fb, bx + 2, mid + 1, 10, ph, k_ax_col[a % 3]);
            }
            mp_font_draw_aligned(fb, MP_FONT_SM, bx - 4, by + bh + 6, 22, MP_ALIGN_CENTER,
                                 (a < 3) ? (a == 0 ? "X" : (a == 1 ? "Y" : "Z"))
                                         : (a == 3 ? "X" : (a == 4 ? "Y" : "Z")),
                                 LV_C_DIM, 230u);
        }
    } else {
        /* Scanning / Live 6-Axis Preview before Learning */
        int learned = 0;
        if (store) {
            for (unsigned i = 0u; i < MP_MAG_TAG_MAX; ++i)
                if (store->mag_tags[i].valid) learned++;
        }
        char r_val[36];
        snprintf(r_val, sizeof(r_val), "ΔB %d µT  (L%d/R%d)",
                 lv_round_i(st->disp_delta), lv_round_i(st->disp_d0), lv_round_i(st->disp_d1));
        mp_font_draw(fb, MP_FONT_SM, hx + 16, hy + 11,
                     en ? "LIVE 6-AXIS FIELD" : "实时 6 轴磁场", LV_C_SILVER, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, hx + 180, hy + 11, hw - 196, MP_ALIGN_RIGHT,
                             r_val, (st->disp_delta >= 25.0f) ? MP_C_ORANGE : LV_C_DIM, 255u);

        /* 6 compact horizontal/bipolar axis meters across the hero card */
        for (int a = 0; a < 6; ++a) {
            int gx = hx + 16 + a * 66 + ((a >= 3) ? 8 : 0);
            int gw = 58;
            uint8_t bit = (uint8_t)(1u << a);
            bool b_clip = (st->mag_base_overflow_axes & bit) != 0u;
            bool u_clip = (st->cur_unclip & bit) != 0u;
            bool n_sat = (st->cur_new_sat & bit) != 0u;
            mp_font_draw_aligned(fb, MP_FONT_SM, gx, hy + 38, gw, MP_ALIGN_CENTER,
                                 k_ax6_lbl[a], k_ax_col[a % 3], 235u);
            lv_draw_bipolar_bar(fb, gx, hy + 63, gw, 8,
                                u_clip ? 450.0f : st->disp_d6[a],
                                u_clip ? LV_C_POLE_S : k_ax_col[a % 3],
                                b_clip && !u_clip, n_sat);
        }
        mp_gfx_vline(fb, hx + 216, hy + 40, 34, LV_C_RULE, 200u);

        const char *hint;
        uint16_t hint_c;
        if (!st->mag_tare_ready) {
            hint = en ? "Auto-taring chassis magnets..." : "正在自动扣除机身磁铁本底...";
            hint_c = LV_C_EMERALD;
        } else if (st->warn_flash_ms > 0u) {
            hint = en ? "Hold magnetic object close first!" : "请先将磁吸物件靠近设备再标定";
            hint_c = MP_C_WARN;
        } else if (st->disp_delta >= 25.0f || st->cur_new_sat || st->cur_unclip) {
            hint = en ? "Object detected · Tap Learn below to save"
                      : "检测到磁吸物件 · 点击下方「标定当前」录入";
            hint_c = MP_C_ORANGE;
        } else if (learned > 0) {
            hint = en ? "Bring a calibrated object close to recognize"
                      : "将已标定物件靠近设备即可自动识别";
            hint_c = LV_C_SILVER;
        } else {
            hint = en ? "Hold an object close, select slot & tap Learn"
                      : "将磁吸物件靠近设备，选槽位后点「标定当前」";
            hint_c = LV_C_DIM;
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, hx + 12, hy + 88, hw - 24, MP_ALIGN_CENTER, hint, hint_c, 255u);
    }

    /* 2. 6-Slot Fingerprint Grid (2 cols x 3 rows, y=188..366) */
    for (uint8_t i = 0u; i < MP_MAG_TAG_MAX; ++i) {
        int col = (int)(i % 2u);
        int row = (int)(i / 2u);
        int cx = 24 + col * 222;
        int cy = 188 + row * 62;
        int cw = 210, ch = 54;

        const mp_mag_tag_t *t = store ? &store->mag_tags[i] : NULL;
        bool valid = (t && t->valid);
        bool is_sel = (st->sel_slot == i);
        bool is_match = (st->matched_slot == (int8_t)i);
        const lv_tag_preset_t *pr = lv_tag_preset(store, i);
        uint16_t tag_c = mp_rgb565(pr->hex);

        uint16_t bg = is_match ? LV_C_CARD_MATCH : (is_sel ? LV_C_CARD_SEL : LV_C_CARD_BG);
        uint16_t bd = is_match ? tag_c : (is_sel ? MP_C_ORANGE : (valid ? LV_C_MAG_RING : LV_C_RULE));
        mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 10, bg);
        mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 10, (is_match || is_sel) ? 2 : 1, bd, 240u);

        mp_gfx_fill_circle(fb, (float)(cx + 15), (float)(cy + 18), 4.5f, valid ? tag_c : LV_C_DIM, 255u);
        mp_font_draw(fb, MP_FONT_SM, cx + 26, cy + 7, en ? pr->en : pr->zh,
                     valid ? MP_C_WHITE : LV_C_SILVER, 255u);

        char rt[24];
        uint16_t rt_c = LV_C_DIM;
        if (!valid) {
            snprintf(rt, sizeof(rt), "%s", en ? "Empty" : "空槽");
        } else if (is_match) {
            snprintf(rt, sizeof(rt), "%u%%", (unsigned)st->matched_conf);
            rt_c = tag_c;
        } else if (st->slot_score[i] >= 15u) {
            snprintf(rt, sizeof(rt), "%u%%", (unsigned)st->slot_score[i]);
            rt_c = LV_C_SILVER;
        } else {
            snprintf(rt, sizeof(rt), "%dµT", lv_round_i(lv_tag_mag_ut(t)));
            rt_c = LV_C_DIM;
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, cx + 96, cy + 7, cw - 106, MP_ALIGN_RIGHT, rt, rt_c, 255u);

        if (!valid) {
            mp_font_draw(fb, MP_FONT_SM, cx + 12, cy + 30,
                         is_sel ? (en ? "Ready · Tap Learn" : "已选中 · 点下方标定")
                                : (en ? "Tap to select" : "点击选中"),
                         is_sel ? MP_C_ORANGE : LV_C_DIM, 220u);
        } else {
            /* Live match bar + axis count summary */
            int bw = 136;
            mp_gfx_fill_round_rect(fb, cx + 12, cy + 37, bw, 6, 3, LV_C_SEG_OFF);
            uint8_t sc = is_match ? st->matched_conf : st->slot_score[i];
            int fw = (int)((uint32_t)bw * sc / 100u);
            if (fw >= 4) {
                mp_gfx_fill_round_rect(fb, cx + 12, cy + 37, fw, 6, 3, is_match ? tag_c : LV_C_SILVER);
            }
            char ax_s[16];
            uint8_t ax_n = lv_popcount6((uint8_t)(t->mask | t->sat_mask | t->unclip_mask));
            snprintf(ax_s, sizeof(ax_s), en ? "%u-AX" : "%u轴", (unsigned)ax_n);
            mp_font_draw_aligned(fb, MP_FONT_SM, cx + 152, cy + 28, 48, MP_ALIGN_RIGHT, ax_s, LV_C_DIM, 230u);
        }
    }

    /* 3. Bottom 3-Button Action Strip (y=376..424, h=46) */
    bool can_learn = mag_ok && st->mag_tare_ready && !st->learn_active &&
                     ((st->disp_delta >= 25.0f) || st->cur_new_sat || st->cur_unclip);
    bool sel_valid = (store && st->sel_slot < MP_MAG_TAG_MAX && store->mag_tags[st->sel_slot].valid);
    int sm_lh = mp_font_line_height(MP_FONT_SM);

    /* Button 0: Learn (x=24..210, w=186) */
    mp_gfx_fill_round_rect(fb, 24, 376, 186, 46, 12, can_learn ? mp_rgb565(0x0B291Bu) : LV_C_PILL_BG);
    mp_gfx_stroke_round_rect(fb, 24, 376, 186, 46, 12, can_learn ? 2 : 1,
                             can_learn ? LV_C_EMERALD : LV_C_RULE, 240u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 376 + (46 - sm_lh) / 2, 186, MP_ALIGN_CENTER,
                         st->learn_active ? (en ? "Learning..." : "标定中...")
                         : (sel_valid ? (en ? "Re-Learn" : "重新标定") : (en ? "Learn Object" : "标定当前")),
                         can_learn ? LV_C_EMERALD : LV_C_SILVER, 255u);

    /* Button 1: Label (x=220..344, w=124) */
    mp_gfx_fill_round_rect(fb, 220, 376, 124, 46, 12, LV_C_PILL_BG);
    mp_gfx_stroke_round_rect(fb, 220, 376, 124, 46, 12, 1, LV_C_MAG_RING, 230u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 220, 376 + (46 - sm_lh) / 2, 124, MP_ALIGN_CENTER,
                         en ? "Label" : "换名称", MP_C_TEXT, 255u);

    /* Button 2: Clear (x=354..456, w=102) */
    mp_gfx_fill_round_rect(fb, 354, 376, 102, 46, 12, LV_C_PILL_BG);
    mp_gfx_stroke_round_rect(fb, 354, 376, 102, 46, 12, 1,
                             sel_valid ? LV_C_POLE_N : LV_C_RULE, sel_valid ? 210u : 180u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 354, 376 + (46 - sm_lh) / 2, 102, MP_ALIGN_CENTER,
                         en ? "Clear" : "清除", sel_valid ? LV_C_POLE_N : LV_C_DIM, 255u);
}

/* ============================================================================
 * Main Render: Pure #000000 OLED Chassis + Slim Top Row + 3-Tab Bottom Bar
 * ========================================================================== */
static void lv_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const level_state_t *st = (const level_state_t *)state;
    if (!ctx || !st || !fb) return;
    bool en = ctx->lang_en;
    bool imu_ok = (ctx->sensors && ctx->sensors->imu_valid);
    bool mag_ok = (ctx->sensors && ctx->sensors->mag_valid);

    mp_canvas_clear(fb, LV_C_BG);

    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    mp_compact_header_left(fb, en ? "Level & Mag" : "水平磁探", 300, MP_C_TEXT);

    if (st->tab == 0u) {
        bool has_zero = (fabsf(st->zero_pitch) > 0.35f || fabsf(st->zero_roll) > 0.35f);
        uint16_t cal_col = !imu_ok ? LV_C_DIM
                         : ((st->cal_flash_ms > 0u) ? LV_C_EMERALD
                         : (has_zero ? LV_C_BRASS : LV_C_SILVER));
        const char *cal_lbl = en ? "Zero Cal" : "归零校准";
        mp_font_draw_aligned(fb, MP_FONT_SM, 300, 28 - sm_lh / 2, 152, MP_ALIGN_RIGHT,
                             cal_lbl, cal_col, 255u);
        if (has_zero && imu_ok) {
            int cw = mp_font_measure(MP_FONT_SM, cal_lbl);
            mp_gfx_fill_circle(fb, (float)(452 - cw - 10), 28.0f, 3.0f, LV_C_EMERALD, 255u);
        }
    } else {
        const char *tare_lbl = st->mag_taring ? (en ? "Taring..." : "归零中...")
                                              : (en ? "Tare Zero" : "去本底");
        uint16_t tare_col = !mag_ok ? LV_C_DIM
                          : ((st->mag_taring || st->mag_tare_flash_ms > 0u) ? LV_C_EMERALD
                          : LV_C_SILVER);
        mp_font_draw_aligned(fb, MP_FONT_SM, 300, 28 - sm_lh / 2, 152, MP_ALIGN_RIGHT,
                             tare_lbl, tare_col, 255u);
        if (st->mag_tare_ready && mag_ok) {
            int cw = mp_font_measure(MP_FONT_SM, tare_lbl);
            mp_gfx_fill_circle(fb, (float)(452 - cw - 10), 28.0f, 3.0f, LV_C_EMERALD, 255u);
        }
    }
    mp_gfx_hline(fb, 24, 48, 432, LV_C_RULE, 255u);

    if (st->tab == 0u) {
        lv_render_spirit_level(ctx, st, fb);
    } else if (st->tab == 1u) {
        lv_render_mag_probe(ctx, st, fb);
    } else {
        lv_render_mag_id(ctx, st, fb);
    }

    const char *tabs[] = {
        en ? "Level" : "水平仪",
        en ? "6-Axis" : "6轴磁探",
        en ? "Mag ID" : "磁印识别",
    };
    mp_compact_tabs(fb, tabs, 3, st->tab);
}

static void save_session(void *dst, const void *state)
{
    memcpy(dst, state, sizeof(level_state_t));
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(level_state_t));
}

const mp_app_desc_t mp_app_level = {
    .id = MP_APP_LEVEL,
    .slug = "level",
    .name_zh = "水平磁探",
    .name_en = "Level",
    .icon = MP_ICO_LEVEL,
    .page = 2,
    .slot = 0,
    .flags = MP_APP_FLAG_NEEDS_IMU | MP_APP_FLAG_NEEDS_MAG | MP_APP_FLAG_KEEP_AWAKE,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(level_state_t),
    .on_enter = lv_enter,
    .on_exit = lv_exit,
    .on_input = lv_input,
    .on_tick = lv_tick,
    .on_render = lv_render,
    .on_mcp_cmd = lv_mcp_cmd,
};
