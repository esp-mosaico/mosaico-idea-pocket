// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 1: Precision Machined Glass Spirit Level & Military Lensatic
 * Compass (水平罗盘) — Starrett Brass / Leica OLED Instrument Edition.
 *  - Tab 0 (水平仪): Machined brushed-steel outer degree bezel (36 ticks),
 *                    translucent emerald-obsidian liquid glass dome (#0A1912),
 *                    etched 1°/5°/15° rings & crosshairs, realistic floating
 *                    air bubble (r=26) turning emerald #00E676 + haptic click
 *                    within ±1.5° dead-level, flat tabular pitch/roll readout.
 *  - Tab 1 (指南针): Rotating 360° lensatic compass rose (72 ticks, Leica red
 *                    #E8362D N, white E/S/W, fixed #FF4C01 top lubber triangle,
 *                    optional bearing lock), giant heading readout, and sleek
 *                    segmented µT magnetic field / metal detector bar.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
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

#define LV_DIAL_CX            240.0f
#define LV_DIAL_CY            216.0f
#define LV_DIAL_R             144.0f
#define LV_GLASS_R            117.0f
#define LV_BUBBLE_R           26.0f
#define LV_LOCK_ENTER_DEG     1.5f
#define LV_LOCK_EXIT_DEG      1.8f

#define LV_C_BG               MP_C_BG                   /* #000000 OLED */
#define LV_C_RULE             mp_rgb565(0x222528u)      /* 1px crisp hairline */
#define LV_C_DIM              mp_rgb565(0x6C7178u)      /* quiet label */
#define LV_C_SILVER           mp_rgb565(0xB8BDC6u)      /* brushed silver */

/* Starrett Brushed-Steel & Brass Bezel */
#define LV_C_STEEL_OUTER      mp_rgb565(0x191D20u)      /* machined steel body */
#define LV_C_STEEL_RIM_HI     mp_rgb565(0x5E666Eu)      /* top-left machined sheen */
#define LV_C_STEEL_RIM_LO     mp_rgb565(0x0B0D0Fu)      /* lower chamfer shadow */
#define LV_C_STEEL_TICK_MAJ   mp_rgb565(0xDCE2E8u)      /* cardinal bezel tick */
#define LV_C_STEEL_TICK_MID   mp_rgb565(0x969EA6u)      /* 30-deg bezel tick */
#define LV_C_STEEL_TICK_MIN   mp_rgb565(0x525960u)      /* 10-deg bezel tick */
#define LV_C_BRASS            mp_rgb565(0xBFA05Au)      /* Starrett satin brass */

/* Emerald-Obsidian Liquid Vial Dome (#0A1912 base) */
#define LV_C_VIAL_BASE        mp_rgb565(0x0A1912u)      /* #0A1912 liquid dome */
#define LV_C_VIAL_MID         mp_rgb565(0x0F251Bu)      /* translucent mid depth */
#define LV_C_VIAL_CORE        mp_rgb565(0x143325u)      /* central optical lens */
#define LV_C_VIAL_VIGNETTE    mp_rgb565(0x040B08u)      /* rim meniscus shadow */
#define LV_C_VIAL_SHEEN       mp_rgb565(0x5D8F76u)      /* curved glass highlight */
#define LV_C_ETCH_OUTER       mp_rgb565(0x274D3Bu)      /* 15-deg etched ring */
#define LV_C_ETCH_MID         mp_rgb565(0x31624Au)      /* 5-deg etched ring */
#define LV_C_ETCH_INNER       mp_rgb565(0x4A8C6Cu)      /* 1-deg reticle ring */
#define LV_C_ETCH_LBL         mp_rgb565(0x5B9377u)      /* etched degree text */

/* Floating Air Bubble Optics */
#define LV_C_EMERALD          mp_rgb565(0x00E676u)      /* vivid dead-level lock */
#define LV_C_EMERALD_CORE     mp_rgb565(0x70FFB8u)      /* locked bubble inner */
#define LV_C_EMERALD_RIM      mp_rgb565(0xB4FFD8u)      /* locked liquid rim */
#define LV_C_BUB_BODY         mp_rgb565(0x22B86Cu)      /* active spirit bubble */
#define LV_C_BUB_CORE         mp_rgb565(0x63E6A4u)      /* inner translucent lift */
#define LV_C_BUB_RIM          mp_rgb565(0x6CF2B0u)      /* surface-tension rim */
#define LV_C_BUB_SHADOW       mp_rgb565(0x020805u)      /* meniscus drop shadow */
#define LV_C_BUB_REFRACT      mp_rgb565(0x0B2E1Du)      /* inner refraction rim */

/* Lensatic Compass Palette */
#define LV_C_LEICA_RED        mp_rgb565(0xE8362Du)      /* Leica #E8362D North */
#define LV_C_COMP_PLATE       mp_rgb565(0x090B0Du)      /* matte compass dial */
#define LV_C_COMP_WELL        mp_rgb565(0x050608u)      /* deep azimuth center */
#define LV_C_COMP_RING        mp_rgb565(0x383D44u)      /* outer lensatic bezel */
#define LV_C_COMP_INNER_RING  mp_rgb565(0x1E2229u)      /* inner azimuth hairline */
#define LV_C_SEG_OFF          mp_rgb565(0x16191Du)      /* unlit µT segment */

typedef struct {
    uint8_t tab;                 /* 0=Bubble Level, 1=Compass & Metal */
    bool init_done;
    float zero_pitch;
    float zero_roll;
    float disp_pitch;            /* smoothly damped vial pitch */
    float disp_roll;             /* smoothly damped vial roll */
    float disp_hdg;              /* smoothly damped compass heading */
    bool was_locked;
    bool brg_locked;             /* lensatic bezel target bearing lock */
    float brg_lock_deg;
    uint32_t last_metal_tick_ms;
    uint32_t cal_flash_ms;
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

static float lv_wrap_deg(float deg)
{
    if (!lv_is_finite_f(deg)) return 0.0f;
    if (deg < -3600.0f || deg > 3600.0f) {
        deg = fmodf(deg, 360.0f);
    }
    while (deg < 0.0f) deg += 360.0f;
    while (deg >= 360.0f) deg -= 360.0f;
    return deg;
}

static int lv_round_tenths(float v)
{
    float clamped = mp_clampf(v, -999.9f, 999.9f);
    float scaled = clamped * 10.0f;
    int t = (scaled >= 0.0f) ? (int)(scaled + 0.5f) : (int)(scaled - 0.5f);
    return mp_clampi(t, -9999, 9999);
}

static void lv_fmt_signed_deg(char *buf, size_t cap, float deg)
{
    int t = lv_round_tenths(deg);
    int at = (t < 0) ? -t : t;
    char sign = (t < 0) ? '-' : '+';
    snprintf(buf, cap, "%c%d.%d°", sign, at / 10, at % 10);
}

static const char *lv_heading_dir(float deg, bool en)
{
    static const char *const k_zh[8] = {"北", "东北", "东", "东南", "南", "西南", "西", "西北"};
    static const char *const k_en[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    float w = lv_wrap_deg(deg);
    int idx = mp_clampi(((int)(w + 22.5f) / 45) % 8, 0, 7);
    return en ? k_en[idx] : k_zh[idx];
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
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Factory Zero Restored" : "已恢复绝对零点");
    } else {
        st->zero_pitch = lv_is_finite_f(s->pitch_deg) ? s->pitch_deg : 0.0f;
        st->zero_roll = lv_is_finite_f(s->roll_deg) ? s->roll_deg : 0.0f;
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Zero Calibrated" : "已归零校准");
    }
    st->cal_flash_ms = 550u;
    mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

static void lv_toggle_brg_lock(mp_ctx_t *ctx, level_state_t *st)
{
    if (!ctx || !st || !ctx->sensors) return;
    if (!ctx->sensors->mag_valid) {
        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Mag Unavailable" : "磁力计未就绪");
        return;
    }
    st->brg_locked = !st->brg_locked;
    st->brg_lock_deg = lv_wrap_deg(ctx->sensors->mag_heading_deg);
    mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    if (ctx->toast) {
        ctx->toast(ctx, st->brg_locked
                            ? (ctx->lang_en ? "Bearing Locked" : "已锁定目标方位")
                            : (ctx->lang_en ? "Bearing Unlocked" : "已解除方位锁定"));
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
    uint8_t init_tab = tab;
    if (ctx && init_tab == 0u && ctx->initial_tab <= 1u) {
        init_tab = ctx->initial_tab;
    }
    st->tab = (init_tab <= 1u) ? init_tab : 0u;
    if (ctx && ctx->sensors) {
        if (ctx->sensors->imu_valid) {
            st->disp_pitch = lv_is_finite_f(ctx->sensors->pitch_deg) ? ctx->sensors->pitch_deg : 0.0f;
            st->disp_roll = lv_is_finite_f(ctx->sensors->roll_deg) ? ctx->sensors->roll_deg : 0.0f;
            st->init_done = true;
        }
        st->disp_hdg = ctx->sensors->mag_valid ? lv_wrap_deg(ctx->sensors->mag_heading_deg) : 0.0f;
    }
}

static void lv_exit(mp_ctx_t *ctx, void *state)
{
    level_state_t *st = (level_state_t *)state;
    if (st) {
        st->cal_flash_ms = 0u;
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

    if (st->cal_flash_ms > 0u) {
        st->cal_flash_ms = (dt_ms >= st->cal_flash_ms) ? 0u : (st->cal_flash_ms - dt_ms);
    }

    float damp = mp_clampf((float)dt_ms * 0.014f, 0.08f, 0.48f);

    if (s->imu_valid) {
        float tgt_p = lv_is_finite_f(s->pitch_deg) ? s->pitch_deg : 0.0f;
        float tgt_r = lv_is_finite_f(s->roll_deg) ? s->roll_deg : 0.0f;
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

    if (s->mag_valid) {
        float tgt_hdg = lv_wrap_deg(s->mag_heading_deg);
        float dh = tgt_hdg - st->disp_hdg;
        while (dh > 180.0f) dh -= 360.0f;
        while (dh < -180.0f) dh += 360.0f;
        st->disp_hdg = lv_wrap_deg(st->disp_hdg + dh * damp);
    }

    if (st->tab == 0u) {
        if (s->imu_valid) {
            float p = (lv_is_finite_f(s->pitch_deg) ? s->pitch_deg : 0.0f) - st->zero_pitch;
            float r = (lv_is_finite_f(s->roll_deg) ? s->roll_deg : 0.0f) - st->zero_roll;
            bool locked = st->was_locked
                        ? (fabsf(p) <= LV_LOCK_EXIT_DEG && fabsf(r) <= LV_LOCK_EXIT_DEG)
                        : (fabsf(p) <= LV_LOCK_ENTER_DEG && fabsf(r) <= LV_LOCK_ENTER_DEG);
            if (locked && !st->was_locked && ctx->haptic) {
                ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            st->was_locked = locked;
        }
    } else if (s->mag_valid && s->mag_field_ut > 85.0f) {
        uint32_t interval = (s->mag_field_ut > 150.0f) ? 140u : 320u;
        if (ctx->now_ms - st->last_metal_tick_ms >= interval) {
            st->last_metal_tick_ms = ctx->now_ms;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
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
        } else {
            lv_toggle_brg_lock(ctx, st);
        }
        return;
    }

    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
        ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        uint8_t next = (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) ? 1u : 0u;
        if (next != st->tab) {
            st->tab = next;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (ev->type == MP_INP_DOUBLE_TAP && ev->y >= 64 && ev->y < 372) {
        if (st->tab == 0u) lv_do_zero_cal(ctx, st);
        else lv_toggle_brg_lock(ctx, st);
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    if (mp_compact_hit_right(ev->x, ev->y)) {
        if (st->tab == 0u) {
            lv_do_zero_cal(ctx, st);
        } else {
            lv_toggle_brg_lock(ctx, st);
        }
        return;
    }

    int tab_hit = mp_compact_tab_at(ev->x, ev->y, 2);
    if (tab_hit >= 0) {
        if ((uint8_t)tab_hit != st->tab) {
            st->tab = (uint8_t)tab_hit;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }
}

static bool lv_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                       int32_t p1, const char *p2, char *reply, size_t cap)
{
    level_state_t *st = (level_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "tab") == 0) {
        st->tab = (p1 == 1 || (p2 && strcmp(p2, "compass") == 0)) ? 1u : 0u;
        if (reply && cap > 0u) snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "zero") == 0 || strcmp(action, "calibrate") == 0) {
        if (!ctx->sensors || !ctx->sensors->imu_valid) {
            if (reply && cap > 0u) snprintf(reply, cap, "IMU unavailable.");
            return false;
        }
        st->zero_pitch = lv_is_finite_f(ctx->sensors->pitch_deg) ? ctx->sensors->pitch_deg : 0.0f;
        st->zero_roll = lv_is_finite_f(ctx->sensors->roll_deg) ? ctx->sensors->roll_deg : 0.0f;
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

    float raw_p = imu_ok ? ((lv_is_finite_f(s->pitch_deg) ? s->pitch_deg : 0.0f) - st->zero_pitch) : 0.0f;
    float raw_r = imu_ok ? ((lv_is_finite_f(s->roll_deg) ? s->roll_deg : 0.0f) - st->zero_roll) : 0.0f;
    float disp_p = imu_ok ? (st->disp_pitch - st->zero_pitch) : 0.0f;
    float disp_r = imu_ok ? (st->disp_roll - st->zero_roll) : 0.0f;
    bool locked = imu_ok && (fabsf(raw_p) <= LV_LOCK_ENTER_DEG && fabsf(raw_r) <= LV_LOCK_ENTER_DEG);

    /* 1. Machined Brushed-Steel Outer Housing & Starrett Brass Pinstripe */
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R + 1.0f, LV_C_STEEL_RIM_LO, 255u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R, LV_C_STEEL_OUTER, 255u);
    /* Top-left directional brushed-metal bevel sheen + lower shadow */
    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R - 0.8f, 2.0f, 225.0f, 175.0f, LV_C_STEEL_RIM_HI, 175u);
    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R - 0.8f, 2.0f, 45.0f, 175.0f, LV_C_STEEL_RIM_LO, 220u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R - 4.5f, 1.2f,
                         locked ? LV_C_EMERALD : LV_C_BRASS, locked ? 230u : 145u);

    /* 36 Radial Precision Degree Ticks around brushed-steel bezel */
    for (int i = 0; i < 36; ++i) {
        float ang = (float)i * (2.0f * LV_PI_F / 36.0f) - (LV_PI_F * 0.5f);
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool card = (i % 9 == 0);
        bool major = (i % 3 == 0);
        float r_in = card ? 119.5f : (major ? 123.0f : 127.0f);
        float r_out = card ? 137.5f : (major ? 136.5f : 135.0f);
        float w = card ? 2.2f : (major ? 1.5f : 1.0f);
        uint16_t col = card ? (locked ? LV_C_EMERALD : LV_C_STEEL_TICK_MAJ)
                     : (major ? LV_C_STEEL_TICK_MID : LV_C_STEEL_TICK_MIN);
        mp_gfx_line(fb,
                    LV_DIAL_CX + ca * r_in, LV_DIAL_CY + sa * r_in,
                    LV_DIAL_CX + ca * r_out, LV_DIAL_CY + sa * r_out,
                    w, col, 255u);
    }

    /* Recessed Dark Step Lip into Liquid Glass Dome */
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R + 1.5f, 3.0f, LV_C_STEEL_RIM_LO, 255u);

    /* 2. Deep Translucent Emerald-Obsidian Liquid Glass Dome (#0A1912) */
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R, LV_C_VIAL_BASE, 255u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 94.0f, LV_C_VIAL_MID, 115u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX - 6.0f, LV_DIAL_CY - 8.0f, 62.0f, LV_C_VIAL_CORE, 85u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R - 3.5f, 7.0f, LV_C_VIAL_VIGNETTE, 165u);

    /* Etched Hairline Crosshairs with precision reticle notches */
    mp_gfx_hline(fb, (int)(LV_DIAL_CX - LV_GLASS_R + 4.0f), (int)LV_DIAL_CY,
                 (int)(LV_GLASS_R * 2.0f - 8.0f), LV_C_ETCH_OUTER, 185u);
    mp_gfx_vline(fb, (int)LV_DIAL_CX, (int)(LV_DIAL_CY - LV_GLASS_R + 4.0f),
                 (int)(LV_GLASS_R * 2.0f - 8.0f), LV_C_ETCH_OUTER, 185u);
    for (int k = -3; k <= 3; ++k) {
        if (k == 0) continue;
        int off = k * 30;
        mp_gfx_vline(fb, (int)LV_DIAL_CX + off, (int)LV_DIAL_CY - 3, 7, LV_C_ETCH_MID, 180u);
        mp_gfx_hline(fb, (int)LV_DIAL_CX - 3, (int)LV_DIAL_CY + off, 7, LV_C_ETCH_MID, 180u);
    }

    /* Etched Concentric Calibration Rings (15° / 5° / 1°) */
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 94.0f, 1.0f, LV_C_ETCH_OUTER, 195u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 64.0f, 1.0f, LV_C_ETCH_MID, 210u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 34.0f, locked ? 2.0f : 1.5f,
                         locked ? LV_C_EMERALD : LV_C_ETCH_INNER, 240u);

    /* Etched micro-degree markings along upper-right quadrant */
    mp_font_draw(fb, MP_FONT_SM, 244, 182 - 17, "1°", locked ? LV_C_EMERALD : LV_C_ETCH_LBL, 170u);
    mp_font_draw(fb, MP_FONT_SM, 244, 152 - 17, "5°", LV_C_ETCH_LBL, 155u);
    mp_font_draw(fb, MP_FONT_SM, 244, 122 - 17, "15°", LV_C_ETCH_LBL, 145u);

    /* 3. Realistic Floating Glass Air Bubble (r=26) — only when IMU valid */
    if (imu_ok) {
        float tilt = mp_sqrtf(disp_r * disp_r + disp_p * disp_p);
        float bx = 0.0f;
        float by = 0.0f;
        if (tilt > 0.001f) {
            /* Smooth optically curved dome response: dead-accurate near 0°, never clips rim */
            float rad_px = 86.0f * (tilt / (tilt + 8.0f));
            bx = (disp_r / tilt) * rad_px;
            by = (disp_p / tilt) * rad_px;
        }
        /* Real spirit-level bubble floats toward the HIGH edge (+X right, +Y up -> -screenY) */
        float bcx = LV_DIAL_CX + bx;
        float bcy = LV_DIAL_CY - by;

        /* Meniscus shadow & ambient emerald bloom */
        mp_gfx_fill_circle(fb, bcx + 2.0f, bcy + 3.0f, LV_BUBBLE_R + 0.5f, LV_C_BUB_SHADOW, 135u);
        mp_gfx_fill_circle(fb, bcx, bcy, LV_BUBBLE_R + 5.0f,
                           locked ? LV_C_EMERALD : LV_C_BUB_BODY, locked ? 65u : 30u);

        /* Translucent glowing liquid bubble body + caustic inner gradient */
        mp_gfx_fill_circle(fb, bcx, bcy, LV_BUBBLE_R,
                           locked ? LV_C_EMERALD : LV_C_BUB_BODY, locked ? 215u : 185u);
        mp_gfx_fill_circle(fb, bcx - 2.5f, bcy - 3.5f, 18.5f,
                           locked ? LV_C_EMERALD_CORE : LV_C_BUB_CORE, locked ? 155u : 125u);
        mp_gfx_fill_circle(fb, bcx + 4.5f, bcy + 6.5f, 9.5f,
                           locked ? LV_C_EMERALD_RIM : LV_C_BUB_RIM, 75u);

        /* Crisp luminous surface-tension rim + inner refraction edge */
        mp_gfx_stroke_circle(fb, bcx, bcy, LV_BUBBLE_R - 0.5f, 2.2f,
                             locked ? LV_C_EMERALD_RIM : LV_C_BUB_RIM, 245u);
        mp_gfx_stroke_circle(fb, bcx, bcy, LV_BUBBLE_R - 3.0f, 1.2f, LV_C_BUB_REFRACT, 115u);

        /* Crisp white curved glass specular crescent highlight + pinpoint glint */
        mp_gfx_arc(fb, bcx, bcy, 17.5f, 3.2f, 294.0f, 52.0f, MP_C_WHITE, 235u);
        mp_gfx_fill_circle(fb, bcx - 16.5f, bcy - 3.5f, 2.0f, MP_C_WHITE, 205u);
        mp_gfx_arc(fb, bcx, bcy, 18.5f, 1.4f, 118.0f, 36.0f, LV_C_EMERALD_RIM, 120u);
    } else {
        int sm_lh_d = mp_font_line_height(MP_FONT_SM);
        mp_gfx_fill_round_rect(fb, 168, (int)LV_DIAL_CY - 16, 144, 32, 8, LV_C_VIAL_VIGNETTE);
        mp_gfx_stroke_round_rect(fb, 168, (int)LV_DIAL_CY - 16, 144, 32, 8, 1, MP_C_WARN, 180u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 168, (int)LV_DIAL_CY - sm_lh_d / 2, 144,
                             MP_ALIGN_CENTER, en ? "NO IMU" : "姿态未就绪", MP_C_WARN, 255u);
    }

    /* Outer crystal dome specular sheen + subtle top-glass target ring over bubble */
    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_GLASS_R - 8.5f, 2.0f, 292.0f, 64.0f, LV_C_VIAL_SHEEN, 80u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 34.0f, 1.0f,
                         locked ? LV_C_EMERALD : LV_C_ETCH_INNER, 105u);
    /* Crisp center target reticle pips on top so dead-center lock reads razor-sharp */
    if (imu_ok) {
        mp_gfx_hline(fb, (int)LV_DIAL_CX - 7, (int)LV_DIAL_CY, 15,
                     locked ? MP_C_WHITE : LV_C_ETCH_INNER, locked ? 210u : 150u);
        mp_gfx_vline(fb, (int)LV_DIAL_CX, (int)LV_DIAL_CY - 7, 15,
                     locked ? MP_C_WHITE : LV_C_ETCH_INNER, locked ? 210u : 150u);
    }

    /* 4. Clean Flat Telemetry Row Below (y=376..422, 1px top hairline, ZERO pills!) */
    mp_gfx_hline(fb, 24, 376, 432, LV_C_RULE, 255u);
    mp_gfx_vline(fb, 240, 388, 24, LV_C_RULE, 230u);

    char p_str[32];
    char r_str[32];
    if (imu_ok) {
        lv_fmt_signed_deg(p_str, sizeof(p_str), raw_p);
        lv_fmt_signed_deg(r_str, sizeof(r_str), raw_r);
    } else {
        snprintf(p_str, sizeof(p_str), "--.-°");
        snprintf(r_str, sizeof(r_str), "--.-°");
    }

    const char *p_lbl = en ? "PITCH" : "俯仰";
    const char *r_lbl = en ? "ROLL" : "横滚";
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int d24_lh = mp_font_line_height(MP_TYPE_LABEL);
    int row_cy = 400;

    int pw_lbl = mp_font_measure(MP_FONT_SM, p_lbl);
    int pw_val = mp_font_measure(MP_TYPE_LABEL, p_str);
    int p_tot = pw_lbl + 10 + pw_val;
    int px = 24 + (208 - p_tot) / 2;
    uint16_t p_col = !imu_ok ? LV_C_DIM : ((fabsf(raw_p) <= LV_LOCK_ENTER_DEG) ? LV_C_EMERALD : MP_C_TEXT);
    mp_font_draw(fb, MP_FONT_SM, px, row_cy - sm_lh / 2 + 1, p_lbl, LV_C_DIM, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, px + pw_lbl + 10, row_cy - d24_lh / 2, p_str, p_col, 255u);

    int rw_lbl = mp_font_measure(MP_FONT_SM, r_lbl);
    int rw_val = mp_font_measure(MP_TYPE_LABEL, r_str);
    int r_tot = rw_lbl + 10 + rw_val;
    int rx = 248 + (208 - r_tot) / 2;
    uint16_t r_col = !imu_ok ? LV_C_DIM : ((fabsf(raw_r) <= LV_LOCK_ENTER_DEG) ? LV_C_EMERALD : MP_C_TEXT);
    mp_font_draw(fb, MP_FONT_SM, rx, row_cy - sm_lh / 2 + 1, r_lbl, LV_C_DIM, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, rx + rw_lbl + 10, row_cy - d24_lh / 2, r_str, r_col, 255u);
}

/* ============================================================================
 * Tab 1 Renderer: Military Lensatic Compass (cx=240, cy=216, R=144)
 * ========================================================================== */
static void lv_render_compass(mp_ctx_t *ctx, const level_state_t *st, mp_canvas_t *fb)
{
    const mp_sensors_t *s = ctx->sensors;
    bool en = ctx->lang_en;
    bool mag_ok = (s && s->mag_valid);
    float hdg = mag_ok ? st->disp_hdg : 0.0f;

    /* 1. Outer Machined Lensatic Dial Chassis */
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R, LV_C_COMP_PLATE, 255u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R, 2.5f, LV_C_COMP_RING, 255u);
    mp_gfx_arc(fb, LV_DIAL_CX, LV_DIAL_CY, LV_DIAL_R - 0.5f, 1.5f, 225.0f, 160.0f, LV_C_STEEL_RIM_HI, 140u);
    mp_gfx_fill_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 84.0f, LV_C_COMP_WELL, 255u);
    mp_gfx_stroke_circle(fb, LV_DIAL_CX, LV_DIAL_CY, 84.0f, 1.2f, LV_C_COMP_INNER_RING, 230u);

    /* Subtle fixed crosshairs inside azimuth center */
    mp_gfx_hline(fb, (int)LV_DIAL_CX - 80, (int)LV_DIAL_CY, 160, LV_C_COMP_INNER_RING, 120u);
    mp_gfx_vline(fb, (int)LV_DIAL_CX, (int)LV_DIAL_CY - 80, 160, LV_C_COMP_INNER_RING, 120u);

    /* 2. Rotating 360° Precision Compass Rose — 72 Degree Ticks (every 5°) */
    for (int i = 0; i < 72; ++i) {
        float az_deg = (float)i * 5.0f;
        float rad = (az_deg - hdg - 90.0f) * LV_DEG2RAD_F;
        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);

        bool is_north = (i == 0);
        bool is_card = (i % 18 == 0);    /* 0/90/180/270 */
        bool is_30   = (i % 6 == 0);     /* every 30° */
        bool is_15   = (i % 3 == 0);     /* every 15° */

        float r_in = is_north ? 115.0f : (is_card ? 117.0f : (is_30 ? 122.0f : (is_15 ? 126.5f : 130.5f)));
        float r_out = 138.0f;
        float thick = is_north ? 3.2f : (is_card ? 2.5f : (is_30 ? 1.8f : (is_15 ? 1.3f : 1.0f)));
        uint16_t col = !mag_ok ? (is_card ? LV_C_DIM : mp_rgb565(0x363A40u))
                     : (is_north ? LV_C_LEICA_RED
                     : (is_card ? MP_C_WHITE
                     : (is_30   ? LV_C_SILVER
                     : (is_15   ? mp_rgb565(0x787E88u) : mp_rgb565(0x464B52u)))));

        mp_gfx_line(fb,
                    LV_DIAL_CX + ca * r_in, LV_DIAL_CY + sa * r_in,
                    LV_DIAL_CX + ca * r_out, LV_DIAL_CY + sa * r_out,
                    thick, col, 255u);
    }

    /* Leica Red North Pointer Chevron on Rotating Rose */
    if (mag_ok) {
        float n_rad = (0.0f - hdg - 90.0f) * LV_DEG2RAD_F;
        float ca = mp_cosf(n_rad);
        float sa = mp_sinf(n_rad);
        float px = -sa;
        float py = ca;
        float tip_x = LV_DIAL_CX + ca * 143.0f;
        float tip_y = LV_DIAL_CY + sa * 143.0f;
        float b1_x  = LV_DIAL_CX + ca * 135.5f + px * 5.0f;
        float b1_y  = LV_DIAL_CY + sa * 135.5f + py * 5.0f;
        float b2_x  = LV_DIAL_CX + ca * 135.5f - px * 5.0f;
        float b2_y  = LV_DIAL_CY + sa * 135.5f - py * 5.0f;
        mp_gfx_fill_tri(fb, tip_x, tip_y, b1_x, b1_y, b2_x, b2_y, LV_C_LEICA_RED, 255u);
    }

    /* Optional Locked Target Bearing Bezel Pip (Military Lensatic Feature) */
    if (mag_ok && st->brg_locked) {
        float l_rad = (st->brg_lock_deg - hdg - 90.0f) * LV_DEG2RAD_F;
        float ca = mp_cosf(l_rad);
        float sa = mp_sinf(l_rad);
        float px = -sa;
        float py = ca;
        mp_gfx_fill_tri(fb,
                        LV_DIAL_CX + ca * 116.0f, LV_DIAL_CY + sa * 116.0f,
                        LV_DIAL_CX + ca * 126.0f + px * 5.5f, LV_DIAL_CY + sa * 126.0f + py * 5.5f,
                        LV_DIAL_CX + ca * 126.0f - px * 5.5f, LV_DIAL_CY + sa * 126.0f - py * 5.5f,
                        MP_C_WARN, 255u);
    }

    /* Rotating Cardinal Letters: bold N in Leica Red #E8362D, E/S/W pure white */
    static const char *const k_cards[4] = {"N", "E", "S", "W"};
    int d24_lh = mp_font_line_height(MP_TYPE_LABEL);
    for (int c = 0; c < 4; ++c) {
        float rad = ((float)c * 90.0f - hdg - 90.0f) * LV_DEG2RAD_F;
        float lx = LV_DIAL_CX + mp_cosf(rad) * 100.0f;
        float ly = LV_DIAL_CY + mp_sinf(rad) * 100.0f;
        int gw = mp_font_measure(MP_TYPE_LABEL, k_cards[c]);
        uint16_t cc = !mag_ok ? LV_C_DIM : ((c == 0) ? LV_C_LEICA_RED : MP_C_WHITE);
        mp_font_draw(fb, MP_TYPE_LABEL,
                     (int)(lx + 0.5f) - gw / 2,
                     (int)(ly + 0.5f) - d24_lh / 2,
                     k_cards[c], cc, 255u);
    }

    /* Fixed Top #FF4C01 Lubber-Line Index Triangle + Sighting Line */
    uint16_t lub_col = mag_ok ? MP_C_ORANGE : LV_C_DIM;
    mp_gfx_fill_tri(fb,
                    LV_DIAL_CX, 74.0f,
                    LV_DIAL_CX - 8.5f, 60.0f,
                    LV_DIAL_CX + 8.5f, 60.0f,
                    lub_col, 255u);
    mp_gfx_fill_rect(fb, (int)LV_DIAL_CX - 1, 74, 2, 14, lub_col);

    /* 3. Centered Giant Heading Readout (042° + 东北) or Truthful NO MAG */
    if (mag_ok) {
        int hdg_int = ((int)(lv_wrap_deg(s->mag_heading_deg) + 0.5f)) % 360;
        char hs[32];
        snprintf(hs, sizeof(hs), "%03d°", hdg_int);
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, 150, 172, 180, MP_ALIGN_CENTER,
                             hs, MP_C_WHITE, 255u);

        const char *dir_s = lv_heading_dir(s->mag_heading_deg, en);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 160, 232, 160, MP_ALIGN_CENTER,
                             dir_s, MP_C_ORANGE, 255u);

        if (st->brg_locked) {
            int lk_int = ((int)(lv_wrap_deg(st->brg_lock_deg) + 0.5f)) % 360;
            char lks[32];
            snprintf(lks, sizeof(lks), en ? "SET %03d°" : "锁定 %03d°", lk_int);
            mp_font_draw_aligned(fb, MP_FONT_SM, 164, 148, 152, MP_ALIGN_CENTER,
                                 lks, MP_C_WARN, 230u);
        }
    } else {
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, 150, 172, 180, MP_ALIGN_CENTER,
                             "---°", LV_C_DIM, 255u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 150, 232, 180, MP_ALIGN_CENTER,
                             en ? "NO MAG" : "磁力计未就绪", MP_C_WARN, 255u);
    }

    /* 4. Sleek Bottom Magnetic Field Strength Bar (y=376..424, 1px hairline) */
    mp_gfx_hline(fb, 24, 376, 432, LV_C_RULE, 255u);

    float ut = mag_ok ? (lv_is_finite_f(s->mag_field_ut) ? s->mag_field_ut : 0.0f) : 0.0f;
    if (ut < 0.0f) ut = 0.0f;
    bool metal = (mag_ok && ut > 85.0f);
    bool elevated = (mag_ok && ut > 65.0f && !metal);

    char mag_l[48];
    if (!mag_ok) {
        snprintf(mag_l, sizeof(mag_l), en ? "-- µT · Metal Detect" : "-- µT · 金属探测");
    } else {
        int ut10 = lv_round_tenths(ut);
        if (metal) {
            snprintf(mag_l, sizeof(mag_l), en ? "%d.%d µT · METAL ALERT" : "%d.%d µT · 金属警报",
                     ut10 / 10, ut10 % 10);
        } else {
            snprintf(mag_l, sizeof(mag_l), en ? "%d.%d µT · Metal Detect" : "%d.%d µT · 金属探测",
                     ut10 / 10, ut10 % 10);
        }
    }
    mp_font_draw(fb, MP_FONT_SM, 26, 382, mag_l,
                 !mag_ok ? LV_C_DIM : (metal ? MP_C_ORANGE : (elevated ? MP_C_WARN : MP_C_TEXT)), 255u);

    const char *mag_st = !mag_ok ? (en ? "NO MAG" : "未就绪")
                       : metal   ? (en ? "NEAR" : "强磁靠近")
                       : elevated ? (en ? "HIGH" : "磁场偏强")
                       : (en ? "EARTH NORM" : "地磁正常");
    mp_font_draw_aligned(fb, MP_FONT_SM, 310, 382, 144, MP_ALIGN_RIGHT,
                         mag_st, !mag_ok ? MP_C_WARN : (metal ? MP_C_ORANGE : LV_C_DIM), 255u);

    /* 36 crisp micro-segmented µT bar ticks (0..160 µT, threshold marker at 85 µT) */
    const int seg_n = 36;
    const int bar_x = 26;
    const int bar_y = 410;
    float norm_ut = mag_ok ? mp_clampf(ut / 160.0f, 0.0f, 1.0f) : 0.0f;
    int lit = mag_ok ? (int)(norm_ut * (float)seg_n + 0.5f) : 0;
    if (mag_ok && lit == 0 && ut > 2.0f) lit = 1;
    for (int i = 0; i < seg_n; ++i) {
        int sx = bar_x + i * 12;
        bool on = (i < lit);
        uint16_t sc = LV_C_SEG_OFF;
        if (on) {
            if (i >= 19) sc = MP_C_ORANGE;       /* >85 µT metal anomaly */
            else if (i >= 15) sc = MP_C_WARN;    /* 65..85 µT elevated */
            else sc = LV_C_EMERALD;              /* 0..65 µT earth normal */
        }
        mp_gfx_fill_rect(fb, sx, bar_y, 9, 8, sc);
    }
    /* Calibrated 85 µT metal threshold tick notch */
    mp_gfx_fill_rect(fb, bar_x + 19 * 12 - 2, bar_y - 2, 1, 12, LV_C_SILVER);
}

/* ============================================================================
 * Main Render: Pure #000000 OLED Chassis + Slim Top Row + Slim Flat Tab Line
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
    mp_compact_header_left(fb, en ? "Level & Compass" : "水平罗盘", 300, MP_C_TEXT);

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
        const char *brg_lbl = st->brg_locked ? (en ? "Unlock" : "解除锁定")
                                             : (en ? "Lock Brg" : "锁定方位");
        uint16_t brg_col = !mag_ok ? LV_C_DIM : (st->brg_locked ? MP_C_WARN : LV_C_SILVER);
        mp_font_draw_aligned(fb, MP_FONT_SM, 300, 28 - sm_lh / 2, 152, MP_ALIGN_RIGHT,
                             brg_lbl, brg_col, 255u);
    }
    mp_gfx_hline(fb, 24, 48, 432, LV_C_RULE, 255u);

    /* Main Instrument Viewport */
    if (st->tab == 0u) {
        lv_render_spirit_level(ctx, st, fb);
    } else {
        lv_render_compass(ctx, st, fb);
    }

    const char *tabs[] = {en ? "Level" : "水平仪", en ? "Compass" : "指南针"};
    mp_compact_tabs(fb, tabs, 2, st->tab);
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
    .name_zh = "水平罗盘",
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
