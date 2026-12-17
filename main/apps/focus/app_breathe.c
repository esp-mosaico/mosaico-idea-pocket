// SPDX-License-Identifier: Apache-2.0
/**
 * Page 2 Slot 3: Precision Bio-Rhythm Instruments — Breathe & Resonance Bowl (呼吸冥想)
 *  - Tab 0 (节律呼吸): 12-Blade Mechanical Camera Iris Breath Pacer (cx=240, cy=224, R=144),
 *                      60-tick machined lens barrel, glowing #FF4C01 phase arc, smooth
 *                      cosine-eased aperture dilation (54..116px), integer-tenths countdown,
 *                      and eyes-closed PWM haptic breathing.
 *  - Tab 1 (颂钵冥想): Sculpted top-down hammered-bronze acoustic singing bowl (cx=240, cy=224,
 *                      R=140), rotating standing-wave harmonic interference ripples, rim-rub &
 *                      tap/BOOT strike synthesis, and 396/432/528 Hz preset selector.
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
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ── Geometry & Math Constants (Pure single-precision float, zero double) ─── */
#define BR_PI_F            3.14159265f
#define BR_TWO_PI_F        6.28318531f
#define BR_HALF_PI_F       1.57079633f
#define BR_DEG2RAD_F       (BR_PI_F / 180.0f)

#define BR_CX              240.0f
#define BR_CY              224.0f
#define BR_IRIS_BARREL_R   144.0f
#define BR_IRIS_OUTER_R    126.0f
#define BR_IRIS_MIN_R      54.0f
#define BR_IRIS_MAX_R      116.0f
#define BR_IRIS_BLADES     12

#define BR_BOWL_R          140.0f
#define BR_BOWL_RIM_R      130.0f

/* Vertical chrome bands (pure OLED #000000, R60 corner safe, zero gray pills) */
#define BR_HDR_LINE_Y      48
#define BR_CTRL_LINE_Y     386
#define BR_NAV_LINE_Y      MP_COMPACT_TAB_Y

/* Restrained Braun / Leica / Teenage Engineering OLED Palette */
#define BR_C_BG            MP_C_BG                    /* #000000 pure OLED */
#define BR_C_INK           MP_C_TEXT                  /* #FCFCFF primary ink */
#define BR_C_SEC           MP_C_TEXT_SEC              /* #91919B muted text */
#define BR_C_DIM           mp_rgb565(0x646872u)       /* quiet secondary */
#define BR_C_HAIRLINE      mp_rgb565(0x22252Bu)       /* 1px OLED rule */
#define BR_C_PRESS_BG      mp_rgb565(0x13151Au)       /* subtle press flash */
#define BR_C_CAVITY        mp_rgb565(0x0D0F13u)       /* recessed lens interior */
#define BR_C_BLADE_EDGE    mp_rgb565(0x3B404Bu)       /* razor blade bevel */
#define BR_C_BLADE_SHADOW  mp_rgb565(0x08090Cu)       /* overlap crease */
#define BR_C_TICK_MIN      mp_rgb565(0x2E323Au)       /* 60-tick minor */
#define BR_C_TICK_MAJ      mp_rgb565(0x707582u)       /* 12-tick major */

/* Hammered-bronze acoustic bowl tokens */
#define BR_C_BRONZE_DARK   mp_rgb565(0x17110Bu)
#define BR_C_BRONZE_WELL   mp_rgb565(0x0D0906u)
#define BR_C_BRONZE_MID    mp_rgb565(0x4E341Bu)
#define BR_C_AMBER         mp_rgb565(0xE8A85Au)       /* warm singing bowl amber */
#define BR_C_AMBER_HI      mp_rgb565(0xF6D39Eu)       /* specular bronze highlight */

typedef struct {
    const char *name_zh;
    const char *name_en;
    uint8_t inhale_s;
    uint8_t hold1_s;
    uint8_t exhale_s;
    uint8_t hold2_s;
} breath_pat_t;

static const breath_pat_t k_pats[3] = {
    {"4-7-8 助眠",   "4-7-8 Sleep", 4u, 7u, 8u, 0u},
    {"4-4-4-4 方块", "4-4-4-4 Box", 4u, 4u, 4u, 4u},
    {"5-5 放松",     "5-5 Calm",    5u, 0u, 5u, 0u},
};

static const uint16_t k_bowl_hz[3] = {396u, 432u, 528u};

typedef struct {
    uint8_t tab;            /* 0=Breathe Iris, 1=Singing Bowl */
    uint8_t pat_idx;        /* 0..2 */
    bool running;
    bool haptic_guide;
    uint32_t elapsed_ms;
    uint16_t cycles;
    uint8_t last_phase;
    float iris_open;        /* smoothed [0..1] aperture dilation */
    /* Singing bowl */
    uint8_t bowl_freq_idx;  /* 0=396, 1=432, 2=528 */
    float bowl_energy;
    float bowl_wave_phase;
    float bowl_ripple[3];   /* 0=inactive, (0..1]=expanding wave */
    float last_angle;
    float touch_angle;
    bool rubbing;
    /* Brief tactile press highlight */
    uint8_t press_id;       /* 1=left ctrl, 2=right ctrl, 3..5=bowl freq */
    uint16_t press_ms;
    uint8_t last_pwm;       /* cached motor PWM to avoid 30Hz zeroing clobbering clicks */
#ifndef MP_UI_INSPECT
    bool rend_iris_valid;
    uint8_t rend_pat;
    bool rend_haptic;
    bool rend_en;
    uint32_t rend_elapsed;
    uint16_t rend_cycles;
    float rend_open;
#endif
} breathe_state_t;

_Static_assert(sizeof(breathe_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "breathe_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ── Breathing Phase Math (pure float & integer, zero double) ─────────────── */
static void br_phase_info(const breathe_state_t *st, int *out_phase,
                          float *out_seg_frac, float *out_open, uint32_t *out_rem_ms)
{
    const breath_pat_t *p = &k_pats[st->pat_idx % 3u];
    uint32_t t0 = (uint32_t)p->inhale_s * 1000u;
    uint32_t t1 = t0 + (uint32_t)p->hold1_s * 1000u;
    uint32_t t2 = t1 + (uint32_t)p->exhale_s * 1000u;
    uint32_t total_ms = t2 + (uint32_t)p->hold2_s * 1000u;
    if (total_ms == 0u) total_ms = 10000u;

    uint32_t m = st->elapsed_ms % total_ms;
    if (m < t0) {
        float u = (t0 > 0u) ? ((float)m / (float)t0) : 1.0f;
        *out_phase = 0;
        *out_seg_frac = u;
        *out_open = 0.5f - 0.5f * mp_cosf(u * BR_PI_F);
        *out_rem_ms = t0 - m;
    } else if (m < t1) {
        float u = (t1 > t0) ? ((float)(m - t0) / (float)(t1 - t0)) : 1.0f;
        *out_phase = 1;
        *out_seg_frac = u;
        *out_open = 1.0f - 0.025f * (0.5f - 0.5f * mp_cosf(u * BR_TWO_PI_F));
        *out_rem_ms = t1 - m;
    } else if (m < t2) {
        float u = (t2 > t1) ? ((float)(m - t1) / (float)(t2 - t1)) : 1.0f;
        *out_phase = 2;
        *out_seg_frac = u;
        *out_open = 0.5f + 0.5f * mp_cosf(u * BR_PI_F);
        *out_rem_ms = t2 - m;
    } else {
        float u = (total_ms > t2) ? ((float)(m - t2) / (float)(total_ms - t2)) : 1.0f;
        *out_phase = 3;
        *out_seg_frac = u;
        *out_open = 0.02f * (0.5f - 0.5f * mp_cosf(u * BR_TWO_PI_F));
        *out_rem_ms = total_ms - m;
    }
}

static void br_spawn_ripple(breathe_state_t *st)
{
    int slot = 0;
    float oldest = -1.0f;
    for (int i = 0; i < 3; ++i) {
        if (st->bowl_ripple[i] <= 0.001f) { slot = i; break; }
        if (st->bowl_ripple[i] > oldest) { oldest = st->bowl_ripple[i]; slot = i; }
    }
    st->bowl_ripple[slot] = 0.01f;
}

static void br_set_pwm(mp_ctx_t *ctx, breathe_state_t *st, uint8_t pwm)
{
    if (!ctx || !st || !ctx->haptic_pwm) return;
    if (pwm != st->last_pwm) {
        st->last_pwm = pwm;
        ctx->haptic_pwm(ctx, pwm);
    }
}

static void br_strike_bowl(mp_ctx_t *ctx, breathe_state_t *st, float boost, float gain)
{
    if (!ctx || !st) return;
    uint16_t hz = k_bowl_hz[st->bowl_freq_idx % 3u];
    st->bowl_energy = mp_clampf(st->bowl_energy + boost, 0.0f, 1.0f);
    br_spawn_ripple(st);
    /* Warm sub-octave fundamental + selected singing harmonic overtone */
    mp_audio_note(ctx->audio, MP_WAVE_BOWL, (float)hz * 0.5f, 0.0f, 2600u, gain);
    mp_audio_note(ctx->audio, MP_WAVE_BOWL, (float)hz, 0.0f, 1800u, gain * 0.36f);
    if (ctx->haptic) ctx->haptic(ctx, (boost >= 0.45f) ? MP_HAPTIC_HEAVY : MP_HAPTIC_SOFT);
}

static void br_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)ctx;
    breathe_state_t *st = (breathe_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->tab = (tab <= 1u) ? tab : 0u;
    st->pat_idx = 0u;
    st->running = true;
    st->haptic_guide = true;
    /* Start visibly alive in early inhale on Frame 1 (active arc + open iris motion) */
    st->elapsed_ms = 600u;
    st->cycles = 0u;
    st->last_phase = 0u;
    int ph = 0; float sf = 0.0f, open = 0.0f; uint32_t rem = 0u;
    br_phase_info(st, &ph, &sf, &open, &rem);
    st->iris_open = open;
    st->bowl_freq_idx = 1u; /* 432 Hz default */
    st->touch_angle = -BR_HALF_PI_F;
    st->last_pwm = 0u;
}

static void br_exit(mp_ctx_t *ctx, void *state)
{
    breathe_state_t *st = (breathe_state_t *)state;
    if (st) st->last_pwm = 0u;
    if (!ctx) return;
    if (ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
    mp_audio_set_bowl_rub(ctx->audio, 0.0f);
}

static void br_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    breathe_state_t *st = (breathe_state_t *)state;
    if (!ctx || !st) return;
    if (dt_ms > 200u) dt_ms = 200u;

    if (st->press_ms > 0u) {
        st->press_ms = (dt_ms >= st->press_ms) ? 0u : (uint16_t)(st->press_ms - dt_ms);
        if (st->press_ms == 0u) st->press_id = 0u;
    }

    if (st->tab == 0u) {
        if (st->running) {
            const breath_pat_t *p = &k_pats[st->pat_idx % 3u];
            uint32_t cyc_ms = (uint32_t)(p->inhale_s + p->hold1_s + p->exhale_s + p->hold2_s) * 1000u;
            if (cyc_ms == 0u) cyc_ms = 10000u;
            uint32_t prev = st->elapsed_ms / cyc_ms;
            st->elapsed_ms += dt_ms;
            if (st->elapsed_ms / cyc_ms > prev) st->cycles++;

            int ph = 0; float sf = 0.0f, target_open = 0.0f; uint32_t rem = 0u;
            br_phase_info(st, &ph, &sf, &target_open, &rem);

            /* Smooth mechanical blade inertia */
            float alpha = mp_clampf((float)dt_ms * 0.014f, 0.08f, 1.0f);
            st->iris_open += (target_open - st->iris_open) * alpha;

            if ((uint8_t)ph != st->last_phase) {
                st->last_phase = (uint8_t)ph;
                if (st->haptic_guide && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
            }

            uint8_t pwm = 0u;
            if (st->haptic_guide) {
                if (ph == 0) pwm = (uint8_t)(16.0f + st->iris_open * 54.0f);
                else if (ph == 1) pwm = 22u;
                else if (ph == 2) pwm = (uint8_t)(st->iris_open * 48.0f);
            }
            br_set_pwm(ctx, st, pwm);
        } else {
            br_set_pwm(ctx, st, 0u);
        }
    } else {
        float decay = 1.0f - 0.00042f * (float)dt_ms;
        if (decay < 0.72f) decay = 0.72f;
        st->bowl_energy *= decay;
        if (st->bowl_energy < 0.008f) st->bowl_energy = 0.0f;

        /* Advance standing-wave harmonic rotation & expanding strike ripples */
        float spin = (0.45f + st->bowl_energy * 2.8f) * ((float)dt_ms * 0.001f);
        st->bowl_wave_phase += spin;
        if (st->bowl_wave_phase >= BR_TWO_PI_F) st->bowl_wave_phase -= BR_TWO_PI_F;

        for (int i = 0; i < 3; ++i) {
            if (st->bowl_ripple[i] > 0.0f) {
                st->bowl_ripple[i] += (float)dt_ms * 0.00058f;
                if (st->bowl_ripple[i] >= 1.0f) st->bowl_ripple[i] = 0.0f;
            }
        }
        mp_audio_set_bowl_rub(ctx->audio, st->bowl_energy);
        br_set_pwm(ctx, st, st->haptic_guide ? (uint8_t)(st->bowl_energy * 42.0f) : 0u);
    }
}

static void br_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    breathe_state_t *st = (breathe_state_t *)state;
    if (!ctx || !st || !ev) return;
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            st->running = !st->running;
            if (!st->running) br_set_pwm(ctx, st, 0u);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            br_strike_bowl(ctx, st, 0.72f, 0.56f);
        }
        return;
    }

    if (st->tab == 1u) {
        if (ev->type == MP_INP_IMU_SHAKE) {
            br_strike_bowl(ctx, st, 0.72f, 0.56f);
            return;
        }
        if (ev->type == MP_INP_DOWN) {
            st->rubbing = false;
            float dx = (float)ev->x - BR_CX;
            float dy = (float)ev->y - BR_CY;
            float d = mp_sqrtf(dx * dx + dy * dy);
            if (d >= 48.0f && d <= 152.0f) {
                st->rubbing = true;
                st->last_angle = mp_atan2f(dy, dx);
                st->touch_angle = st->last_angle;
            }
        } else if (ev->type == MP_INP_MOVE && st->rubbing) {
            float dx = (float)ev->x - BR_CX;
            float dy = (float)ev->y - BR_CY;
            /* Ignore jumps through the hollow center and beyond the rim. */
            float r2 = dx * dx + dy * dy;
            if (r2 < 36.0f * 36.0f || r2 > 170.0f * 170.0f) {
                st->rubbing = false;
                return;
            }
            float a = mp_atan2f(dy, dx);
            float da = a - st->last_angle;
            if (da > BR_PI_F) da -= BR_TWO_PI_F;
            if (da < -BR_PI_F) da += BR_TWO_PI_F;
            st->last_angle = a;
            st->touch_angle = a;
            float ada = fabsf(da);
            st->bowl_energy = mp_clampf(st->bowl_energy + ada * 0.28f, 0.0f, 1.0f);
            if (ada > 0.24f && st->bowl_ripple[0] <= 0.001f &&
                st->bowl_ripple[1] <= 0.001f && st->bowl_ripple[2] <= 0.001f) {
                br_spawn_ripple(st);
            }
        } else if (ev->type == MP_INP_UP) {
            st->rubbing = false;
        }
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (mp_compact_hit_right(ev->x, ev->y)) {
        st->haptic_guide = !st->haptic_guide;
        if (!st->haptic_guide) br_set_pwm(ctx, st, 0u);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) {
            ctx->toast(ctx, st->haptic_guide
                ? (ctx->lang_en ? "Haptic Guide ON" : "闭眼震动: 开")
                : (ctx->lang_en ? "Haptic Guide OFF" : "闭眼震动: 关"));
        }
        return;
    }

    int t = mp_compact_tab_at(ev->x, ev->y, 2);
    if (t >= 0) {
        if (st->tab != (uint8_t)t) {
            st->tab = (uint8_t)t;
            st->rubbing = false;
            br_set_pwm(ctx, st, 0u);
            if (st->tab == 0u) mp_audio_set_bowl_rub(ctx->audio, 0.0f);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (st->tab == 0u) {
        /* Flat control strip (y=386..436): Left pattern switcher | Right Pause/Resume */
        if (ev->y >= BR_CTRL_LINE_Y - 4 && ev->y < MP_COMPACT_TAB_TOP) {
            if (ev->x >= 16 && ev->x < 264) {
                st->pat_idx = (uint8_t)((st->pat_idx + 1u) % 3u);
                st->elapsed_ms = 0u;
                st->cycles = 0u;
                st->last_phase = 0u;
                if (!st->running) st->iris_open = 0.0f;
                st->press_id = 1u;
                st->press_ms = 140u;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            } else if (ev->x >= 264 && ev->x < 464) {
                st->running = !st->running;
                if (!st->running) br_set_pwm(ctx, st, 0u);
                st->press_id = 2u;
                st->press_ms = 140u;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                return;
            }
        }
        /* Tapping center of iris also toggles pause/resume smoothly */
        float dx = (float)ev->x - BR_CX;
        float dy = (float)ev->y - BR_CY;
        if (dx * dx + dy * dy <= 76.0f * 76.0f) {
            st->running = !st->running;
            if (!st->running) br_set_pwm(ctx, st, 0u);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    } else {
        /* Flat frequency preset line (y=386..436): 396 | 432 | 528 Hz */
        if (ev->y >= BR_CTRL_LINE_Y - 4 && ev->y < MP_COMPACT_TAB_TOP &&
            ev->x >= 20 && ev->x < 460) {
            int idx = (ev->x - 24) / 144;
            idx = mp_clampi(idx, 0, 2);
            st->bowl_freq_idx = (uint8_t)idx;
            st->press_id = (uint8_t)(3 + idx);
            st->press_ms = 140u;
            br_strike_bowl(ctx, st, 0.36f, 0.34f);
            return;
        }
        /* Tap singing bowl body to strike */
        float dx = (float)ev->x - BR_CX;
        float dy = (float)ev->y - BR_CY;
        if (dx * dx + dy * dy <= BR_BOWL_R * BR_BOWL_R) {
            st->touch_angle = mp_atan2f(dy, dx);
            br_strike_bowl(ctx, st, 0.58f, 0.54f);
        }
    }
}

/* ── Tab 0 Render: 12-Blade Precision Optical Camera Iris ─────────────────── */
static void br_render_iris(mp_canvas_t *fb, const breathe_state_t *st, bool en)
{
    int ph = 0;
    float seg_frac = 0.0f;
    float raw_open = 0.0f;
    uint32_t rem_ms = 0u;
    br_phase_info(st, &ph, &seg_frac, &raw_open, &rem_ms);

    float open = mp_clampf(st->iris_open, 0.0f, 1.0f);
    float r_ap = BR_IRIS_MIN_R + open * (BR_IRIS_MAX_R - BR_IRIS_MIN_R);

    /* 1. Recessed machined lens cavity & outer anodized barrel */
    mp_gfx_fill_circle(fb, BR_CX, BR_CY, BR_IRIS_OUTER_R + 1.0f, BR_C_CAVITY, 255u);
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, BR_IRIS_BARREL_R + 3.0f, 1.5f,
                         mp_rgb565(0x23262Du), 220u);
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, BR_IRIS_BARREL_R - 12.0f, 1.0f,
                         mp_rgb565(0x1C1F26u), 200u);

    /* 2. 60 precision radial lens-barrel ticks (12 major ticks at 30-deg blade pivots) */
    for (int i = 0; i < 60; ++i) {
        float ang = ((float)i * 6.0f - 90.0f) * BR_DEG2RAD_F;
        float ca = mp_cosf(ang);
        float sa = mp_sinf(ang);
        bool major = (i % 5 == 0);
        float r0 = major ? 131.0f : 135.5f;
        float r1 = major ? 142.0f : 141.0f;
        uint16_t tcol = (i == 0) ? MP_C_ORANGE : (major ? BR_C_TICK_MAJ : BR_C_TICK_MIN);
        float tw = (i == 0) ? 2.4f : (major ? 1.6f : 1.0f);
        mp_gfx_line(fb, BR_CX + ca * r0, BR_CY + sa * r0,
                    BR_CX + ca * r1, BR_CY + sa * r1, tw, tcol, major ? 245u : 190u);
    }

    /* 3. Glowing #FF4C01 phase progress arc around outer barrel (R=144) */
    float sweep_deg = seg_frac * 360.0f;
    if (sweep_deg > 1.0f) {
        uint16_t arc_col = (ph == 0 || ph == 1) ? MP_C_ORANGE
                                                : mp_lerp_rgb(MP_RGB_ORANGE, 0xFF8C42u, 70u);
        uint8_t arc_alpha = st->running ? ((ph == 2) ? 215u : 255u) : 110u;
        mp_gfx_arc(fb, BR_CX, BR_CY, BR_IRIS_BARREL_R, 8.0f, 0.0f, sweep_deg, MP_C_ORANGE,
                   st->running ? 40u : 16u);
        mp_gfx_arc(fb, BR_CX, BR_CY, BR_IRIS_BARREL_R, 3.6f, 0.0f, sweep_deg, arc_col, arc_alpha);

        /* Precision leading index bead on the progress ring */
        float tip_rad = (sweep_deg - 90.0f) * BR_DEG2RAD_F;
        float tx = BR_CX + mp_cosf(tip_rad) * BR_IRIS_BARREL_R;
        float ty = BR_CY + mp_sinf(tip_rad) * BR_IRIS_BARREL_R;
        mp_gfx_fill_circle(fb, tx, ty, 3.8f, st->running ? MP_C_WHITE : BR_C_SEC, 255u);
    }

    /* 4. 12 overlapping tangential mechanical iris blades */
    const float step = BR_TWO_PI_F / (float)BR_IRIS_BLADES; /* 30 deg */
    const float cos_half = 0.9659258f; /* cos(15 deg) */
    const float sin_half = 0.2588190f; /* sin(15 deg) */
    const float half_step = 0.2617994f; /* 15 deg in rad */
    const float rot_offset = open * 0.38f;

    float d_apothem = r_ap * cos_half;
    float half_chord = r_ap * sin_half;
    float rem_sq = BR_IRIS_OUTER_R * BR_IRIS_OUTER_R - d_apothem * d_apothem;
    if (rem_sq < 4.0f) rem_sq = 4.0f;
    float s_max = mp_sqrtf(rem_sq);
    float da_max = mp_atan2f(s_max, d_apothem);

    float p0x[BR_IRIS_BLADES], p0y[BR_IRIS_BLADES];
    float p1x[BR_IRIS_BLADES], p1y[BR_IRIS_BLADES];
    float tex[BR_IRIS_BLADES], tey[BR_IRIS_BLADES];
    float bnx[BR_IRIS_BLADES], bny[BR_IRIS_BLADES];

    for (int i = 0; i < BR_IRIS_BLADES; ++i) {
        float mid = (float)i * step + rot_offset - BR_HALF_PI_F + half_step;
        float nx = mp_cosf(mid);
        float ny = mp_sinf(mid);
        float tx = -ny;
        float ty = nx;
        bnx[i] = nx;
        bny[i] = ny;

        p0x[i] = BR_CX + d_apothem * nx - half_chord * tx;
        p0y[i] = BR_CY + d_apothem * ny - half_chord * ty;
        p1x[i] = BR_CX + d_apothem * nx + half_chord * tx;
        p1y[i] = BR_CY + d_apothem * ny + half_chord * ty;
        tex[i] = BR_CX + d_apothem * nx + s_max * tx;
        tey[i] = BR_CY + d_apothem * ny + s_max * ty;

        float ang_q0 = mid - half_step;
        float ang_q1 = mid - half_step + (da_max + half_step) * 0.35f;
        float ang_q2 = mid - half_step + (da_max + half_step) * 0.70f;
        float r_fill = BR_IRIS_OUTER_R + 1.2f;
        float q0x = BR_CX + r_fill * mp_cosf(ang_q0);
        float q0y = BR_CY + r_fill * mp_sinf(ang_q0);
        float q1x = BR_CX + r_fill * mp_cosf(ang_q1);
        float q1y = BR_CY + r_fill * mp_sinf(ang_q1);
        float q2x = BR_CX + r_fill * mp_cosf(ang_q2);
        float q2y = BR_CY + r_fill * mp_sinf(ang_q2);

        /* Subtle studio-lit charcoal-graphite shading across the 12 overlapping blades */
        float lit = 0.5f - 0.5f * (nx * 0.55f + ny * 0.83f);
        uint8_t shade_t = (uint8_t)mp_clampi((int)(lit * 210.0f) + ((i & 1) ? 28 : 0), 0, 255);
        uint16_t bcol = mp_lerp_rgb(0x131519u, 0x20232Au, shade_t);

        mp_gfx_fill_tri(fb, p0x[i], p0y[i], tex[i], tey[i], q2x, q2y, bcol, 255u);
        mp_gfx_fill_tri(fb, p0x[i], p0y[i], q2x, q2y, q1x, q1y, bcol, 255u);
        mp_gfx_fill_tri(fb, p0x[i], p0y[i], q1x, q1y, q0x, q0y, bcol, 255u);
    }

    /* Crisp overlapping tangential blade seams (symmetric across all 12 blades) */
    for (int i = 0; i < BR_IRIS_BLADES; ++i) {
        /* Shadow crease behind overlapping edge */
        mp_gfx_line(fb, p1x[i] + bnx[i] * 1.4f, p1y[i] + bny[i] * 1.4f,
                    tex[i] + bnx[i] * 1.4f, tey[i] + bny[i] * 1.4f,
                    1.8f, BR_C_BLADE_SHADOW, 200u);
        /* Razor metallic edge */
        mp_gfx_line(fb, p1x[i], p1y[i], tex[i], tey[i], 1.3f, BR_C_BLADE_EDGE, 235u);
    }

    /* 5. Pure OLED #000000 polygonal aperture opening + warm inner rim glow */
    for (int i = 0; i < BR_IRIS_BLADES; ++i) {
        mp_gfx_fill_tri(fb, BR_CX, BR_CY, p0x[i], p0y[i], p1x[i], p1y[i], BR_C_BG, 255u);
    }
    uint8_t rim_mix = (uint8_t)(110.0f + open * 145.0f);
    uint16_t rim_col = mp_lerp_rgb(0x6E3820u, MP_RGB_ORANGE, rim_mix);
    uint8_t glow_a = (uint8_t)(32.0f + open * 46.0f);
    for (int i = 0; i < BR_IRIS_BLADES; ++i) {
        mp_gfx_line(fb, p0x[i], p0y[i], p1x[i], p1y[i], 4.8f, MP_C_ORANGE, glow_a);
        mp_gfx_line(fb, p0x[i], p0y[i], p1x[i], p1y[i], 1.8f, rim_col, 255u);
    }

    /* Outer lens retaining lip covering blade roots */
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, BR_IRIS_OUTER_R + 1.0f, 3.0f,
                         mp_rgb565(0x282C34u), 255u);

    /* 6. Luminous Aperture Center Readout (engineered to fit cleanly inside min r=54px) */
    static const char *const k_ph_zh[4] = {"吸气", "屏息", "呼气", "静息"};
    static const char *const k_ph_en[4] = {"INHALE", "HOLD", "EXHALE", "REST"};
    const char *ph_lbl = st->running
        ? (en ? k_ph_en[ph] : k_ph_zh[ph])
        : (en ? "PAUSED" : "已暂停");
    mp_font_draw_aligned(fb, MP_FONT_BODY, 170, 175, 140, MP_ALIGN_CENTER,
                         ph_lbl, st->running ? BR_C_INK : BR_C_SEC, 255u);

    /* Tabular integer-tenths countdown ("4.0s" — zero %f, zero double) */
    int rem10 = (int)((rem_ms + 50u) / 100u);
    if (rem10 < 0) rem10 = 0;
    if (rem10 > 999) rem10 = 999;
    char num_s[32];
    snprintf(num_s, sizeof(num_s), "%d.%d", rem10 / 10, rem10 % 10);
    int nw = mp_font_measure(MP_FONT_DISP_48, num_s);
    int sw = mp_font_measure(MP_TYPE_LABEL, "s");
    int tot_w = nw + 2 + sw;
    int nx0 = 240 - tot_w / 2;
    mp_font_draw(fb, MP_FONT_DISP_48, nx0, 198, num_s, BR_C_INK, 255u);
    mp_font_draw(fb, MP_TYPE_LABEL, nx0 + nw + 2, 220, "s", MP_C_ORANGE, 255u);

    char cyc_s[32];
    snprintf(cyc_s, sizeof(cyc_s), en ? "CYCLE %u" : "第 %u 轮", (unsigned)(st->cycles + 1u));
    mp_font_draw_aligned(fb, MP_FONT_SM, 170, 250, 140, MP_ALIGN_CENTER,
                         cyc_s, BR_C_SEC, 255u);

    /* 7. Flat hairline-separated inline controls (y=386..436, zero gray pills) */
    mp_gfx_hline(fb, 24, BR_CTRL_LINE_Y, 432, BR_C_HAIRLINE, 255u);
    if (st->press_id == 1u) {
        mp_gfx_fill_rect(fb, 24, BR_CTRL_LINE_Y + 1, 239, BR_NAV_LINE_Y - BR_CTRL_LINE_Y - 1, BR_C_PRESS_BG);
    } else if (st->press_id == 2u) {
        mp_gfx_fill_rect(fb, 265, BR_CTRL_LINE_Y + 1, 191, BR_NAV_LINE_Y - BR_CTRL_LINE_Y - 1, BR_C_PRESS_BG);
    }
    mp_gfx_vline(fb, 264, BR_CTRL_LINE_Y + 14, 24, BR_C_HAIRLINE, 240u);

    const breath_pat_t *pat = &k_pats[st->pat_idx % 3u];
    const char *pat_lbl = en ? pat->name_en : pat->name_zh;
    int pw = mp_font_measure(MP_FONT_BODY, pat_lbl);
    int px = 24 + (240 - (pw + 14)) / 2;
    mp_gfx_fill_circle(fb, (float)(px + 3), (float)(BR_CTRL_LINE_Y + 26), 3.5f, MP_C_ORANGE, 255u);
    mp_font_draw(fb, MP_FONT_BODY, px + 14, BR_CTRL_LINE_Y + 12, pat_lbl, BR_C_INK, 255u);

    const char *act_lbl = st->running ? (en ? "Pause" : "暂停") : (en ? "Resume" : "继续");
    uint16_t act_col = st->running ? BR_C_INK : MP_C_ORANGE;
    int aw = mp_font_measure(MP_FONT_BODY, act_lbl);
    int ax = 264 + (192 - (aw + 22)) / 2;
    mp_icon_play_pause(fb, ax + 6, BR_CTRL_LINE_Y + 26, 14, act_col, st->running);
    mp_font_draw(fb, MP_FONT_BODY, ax + 22, BR_CTRL_LINE_Y + 12, act_lbl, act_col, 255u);
}

/* ── Tab 1 Render: Sculpted Hammered-Bronze Acoustic Singing Bowl ─────────── */
static void br_render_bowl(mp_canvas_t *fb, const breathe_state_t *st, bool en)
{
    float e = mp_clampf(st->bowl_energy, 0.0f, 1.0f);
    uint8_t e_u8 = (uint8_t)(e * 255.0f);

    /* 1. Radiating acoustic resonance ripples outside bowl rim */
    for (int i = 0; i < 3; ++i) {
        float rp = st->bowl_ripple[i];
        if (rp > 0.001f) {
            float rr = BR_BOWL_RIM_R + 4.0f + rp * 26.0f;
            float fade = (1.0f - rp) * (1.0f - rp);
            uint8_t ra = (uint8_t)(fade * (120.0f + e * 110.0f));
            if (ra > 4u) {
                mp_gfx_stroke_circle(fb, BR_CX, BR_CY, rr, 2.2f - rp * 1.1f, BR_C_AMBER, ra);
            }
        }
    }
    if (e > 0.02f) {
        mp_gfx_stroke_circle(fb, BR_CX, BR_CY, BR_BOWL_R + 3.0f + e * 7.0f, 3.0f,
                             MP_C_ORANGE, (uint8_t)(e * 78.0f));
    }

    /* 2. Sculpted top-down hammered-bronze acoustic body */
    mp_gfx_fill_circle(fb, BR_CX, BR_CY, BR_BOWL_R, mp_rgb565(0x1E150Du), 255u);
    mp_gfx_fill_circle(fb, BR_CX, BR_CY, 121.0f, BR_C_BRONZE_DARK, 255u);
    mp_gfx_fill_circle(fb, BR_CX, BR_CY, 98.0f, mp_rgb565(0x130E09u), 255u);
    mp_gfx_fill_circle(fb, BR_CX, BR_CY, 70.0f, BR_C_BRONZE_WELL, 255u);

    /* Concentric hammered patina shading & hand-beaten dimple facets */
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, 108.0f, 10.0f, mp_rgb565(0x23180Eu), 140u);
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, 84.0f, 7.0f, mp_rgb565(0x1A120Bu), 140u);
    for (int i = 0; i < 24; ++i) {
        float ang = (float)i * (BR_TWO_PI_F / 24.0f);
        float ca = mp_cosf(ang), sa = mp_sinf(ang);
        uint16_t dcol = (i & 1) ? mp_rgb565(0x473018u) : mp_rgb565(0x281B0Eu);
        mp_gfx_fill_circle(fb, BR_CX + ca * 111.0f, BR_CY + sa * 111.0f, 4.2f, dcol, 72u);
    }
    for (int i = 0; i < 16; ++i) {
        float ang = (float)i * (BR_TWO_PI_F / 16.0f) + 0.19f;
        float ca = mp_cosf(ang), sa = mp_sinf(ang);
        uint16_t dcol = (i & 1) ? mp_rgb565(0x3B2814u) : mp_rgb565(0x22160Bu);
        mp_gfx_fill_circle(fb, BR_CX + ca * 85.0f, BR_CY + sa * 85.0f, 3.6f, dcol, 68u);
    }

    /* Thick forged metallic rim with top-left specular sheen & energy glow */
    uint16_t rim_col = mp_lerp_rgb(0x7B5328u, 0xE8A85Au, (uint8_t)(70u + (e_u8 * 185u) / 255u));
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, BR_BOWL_RIM_R, 11.0f, rim_col, 255u);
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, 136.0f, 2.2f, mp_rgb565(0x3C2814u), 240u);
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, 124.0f, 1.8f, mp_rgb565(0x352312u), 230u);
    /* Specular top-left & opposing rim reflections */
    mp_gfx_arc(fb, BR_CX, BR_CY, BR_BOWL_RIM_R, 3.0f, 295.0f, 95.0f, BR_C_AMBER_HI,
               (uint8_t)(120u + (e_u8 * 110u) / 255u));
    mp_gfx_arc(fb, BR_CX, BR_CY, BR_BOWL_RIM_R, 2.0f, 115.0f, 80.0f, BR_C_AMBER,
               (uint8_t)(80u + (e_u8 * 90u) / 255u));

    /* Subtle rim contact glow when rubbing or struck */
    if (e > 0.04f) {
        float gx = BR_CX + mp_cosf(st->touch_angle) * BR_BOWL_RIM_R;
        float gy = BR_CY + mp_sinf(st->touch_angle) * BR_BOWL_RIM_R;
        mp_gfx_fill_circle(fb, gx, gy, 8.0f + e * 5.0f, MP_C_ORANGE, (uint8_t)(e * 95.0f));
        mp_gfx_fill_circle(fb, gx, gy, 3.2f, BR_C_AMBER_HI, (uint8_t)(e * 220.0f));
    }

    /* 3. Rotating standing-wave harmonic interference rings inside bowl cavity */
    const int segs = 48;
    float w_amp1 = 1.6f + e * 7.5f;
    float w_amp2 = 1.2f + e * 5.2f;
    uint8_t w1_a = (uint8_t)(42.0f + e * 185.0f);
    uint8_t w2_a = (uint8_t)(28.0f + e * 140.0f);
    uint16_t w1_col = mp_lerp_rgb(0x8C5E2Eu, 0xE8A85Au, e_u8);
    uint16_t w2_col = mp_lerp_rgb(0x6C4420u, MP_RGB_ORANGE, e_u8);

    float prev1x = 0.0f, prev1y = 0.0f, prev2x = 0.0f, prev2y = 0.0f;
    for (int i = 0; i <= segs; ++i) {
        float ang = (float)i * (BR_TWO_PI_F / (float)segs);
        float ca = mp_cosf(ang), sa = mp_sinf(ang);
        float r1 = 96.0f + w_amp1 * mp_sinf(ang * 4.0f + st->bowl_wave_phase);
        float r2 = 74.0f + w_amp2 * mp_sinf(ang * 3.0f - st->bowl_wave_phase * 1.35f);
        float x1 = BR_CX + ca * r1, y1 = BR_CY + sa * r1;
        float x2 = BR_CX + ca * r2, y2 = BR_CY + sa * r2;
        if (i > 0) {
            mp_gfx_line(fb, prev1x, prev1y, x1, y1, 1.5f + e * 0.9f, w1_col, w1_a);
            mp_gfx_line(fb, prev2x, prev2y, x2, y2, 1.2f + e * 0.6f, w2_col, w2_a);
        }
        prev1x = x1; prev1y = y1;
        prev2x = x2; prev2y = y2;
    }

    /* Inner etched bronze medallion hairline */
    mp_gfx_stroke_circle(fb, BR_CX, BR_CY, 58.0f, 1.2f, BR_C_BRONZE_MID, 180u);

    /* 4. Live Acoustic Frequency & Harmonic Decay Readout inside Bowl Well */
    uint16_t hz = k_bowl_hz[st->bowl_freq_idx % 3u];
    char hz_num[32];
    snprintf(hz_num, sizeof(hz_num), "%u", (unsigned)hz);
    int nw = mp_font_measure(MP_FONT_DISP_48, hz_num);
    int uw = mp_font_measure(MP_FONT_SM, "Hz");
    int sx = 240 - (nw + 6 + uw) / 2;
    mp_font_draw(fb, MP_FONT_DISP_48, sx, 184, hz_num, BR_C_INK, 255u);
    mp_font_draw(fb, MP_FONT_SM, sx + nw + 6, 210, "Hz", BR_C_AMBER, 255u);

    char stat_s[48];
    if (e > 0.03f) {
        int pct = mp_clampi((int)(e * 100.0f + 0.5f), 1, 100);
        snprintf(stat_s, sizeof(stat_s), en ? "RESONATING · %d%%" : "共振中 · %d%%", pct);
        mp_font_draw_aligned(fb, MP_FONT_SM, 120, 242, 240, MP_ALIGN_CENTER,
                             stat_s, BR_C_AMBER, 255u);
    } else {
        snprintf(stat_s, sizeof(stat_s), "%s", en ? "Tap or Rub Rim" : "轻敲或沿钵沿画圈");
        mp_font_draw_aligned(fb, MP_FONT_SM, 120, 242, 240, MP_ALIGN_CENTER,
                             stat_s, BR_C_SEC, 255u);
    }

    /* Hairline harmonic decay level gauge beneath readout */
    mp_gfx_fill_rect(fb, 196, 272, 88, 3, mp_rgb565(0x282018u));
    int bar_w = (int)(e * 88.0f);
    if (bar_w > 0) {
        mp_gfx_fill_rect(fb, 196, 272, bar_w, 3, (e > 0.55f) ? MP_C_ORANGE : BR_C_AMBER);
    }

    /* 5. Clean Flat Frequency Preset Line (y=386..436: 396 | 432 | 528 Hz) */
    mp_gfx_hline(fb, 24, BR_CTRL_LINE_Y, 432, BR_C_HAIRLINE, 255u);
    mp_gfx_vline(fb, 168, BR_CTRL_LINE_Y + 14, 24, BR_C_HAIRLINE, 220u);
    mp_gfx_vline(fb, 312, BR_CTRL_LINE_Y + 14, 24, BR_C_HAIRLINE, 220u);

    for (int i = 0; i < 3; ++i) {
        int bx = 24 + i * 144;
        bool sel = (i == (int)st->bowl_freq_idx);
        if (st->press_id == (uint8_t)(3 + i)) {
            mp_gfx_fill_rect(fb, bx + 2, BR_CTRL_LINE_Y + 1, 140, BR_NAV_LINE_Y - BR_CTRL_LINE_Y - 1, BR_C_PRESS_BG);
        }
        char flbl[32];
        snprintf(flbl, sizeof(flbl), "%u Hz", (unsigned)k_bowl_hz[i]);
        mp_font_draw_aligned(fb, MP_FONT_BODY, bx, BR_CTRL_LINE_Y + 12, 144, MP_ALIGN_CENTER,
                             flbl, sel ? BR_C_AMBER : BR_C_DIM, 255u);
        if (sel) {
            mp_gfx_fill_circle(fb, (float)(bx + 72), (float)(BR_CTRL_LINE_Y + 44), 2.5f, MP_C_ORANGE, 255u);
        }
    }
}

static void br_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    breathe_state_t *st = (breathe_state_t *)state;
    if (!ctx || !st || !fb || !fb->pixels) return;
    bool en = ctx->lang_en;

#ifndef MP_UI_INSPECT
    if (st->tab == 0u && !st->running && st->press_id == 0u) {
        if (fb->preserved && st->rend_iris_valid &&
            st->rend_pat == st->pat_idx && st->rend_haptic == st->haptic_guide &&
            st->rend_en == en && st->rend_elapsed == st->elapsed_ms &&
            st->rend_cycles == st->cycles && st->rend_open == st->iris_open) {
            fb->no_change = true;
            return;
        }
        st->rend_iris_valid = true;
        st->rend_pat = st->pat_idx;
        st->rend_haptic = st->haptic_guide;
        st->rend_en = en;
        st->rend_elapsed = st->elapsed_ms;
        st->rend_cycles = st->cycles;
        st->rend_open = st->iris_open;
    } else {
        st->rend_iris_valid = false;
    }
#endif

    mp_canvas_clear(fb, BR_C_BG);

    /* Slim Flat Braun/Leica Top Row (y=12..44, hairline at y=48, zero gray pills) */
    mp_compact_header_left(fb, en ? "Breathe" : "呼吸冥想", MP_NAV_ACTION_X, BR_C_INK);

    const char *hap_lbl = st->haptic_guide
        ? (en ? "Haptic ON" : "闭眼震动")
        : (en ? "Visual" : "仅视觉");
    int hw = mp_font_measure(MP_FONT_SM, hap_lbl);
    int hx = 446 - hw;
    if (st->haptic_guide) {
        mp_gfx_fill_circle(fb, (float)(hx - 11), 28.0f, 3.5f, MP_C_ORANGE, 255u);
    } else {
        mp_gfx_stroke_circle(fb, (float)(hx - 11), 28.0f, 3.5f, 1.4f, BR_C_DIM, 255u);
    }
    mp_font_draw(fb, MP_FONT_SM, hx, 18, hap_lbl, st->haptic_guide ? BR_C_INK : BR_C_DIM, 255u);
    mp_gfx_hline(fb, 20, BR_HDR_LINE_Y, 440, BR_C_HAIRLINE, 255u);

    if (st->tab == 0u) {
        br_render_iris(fb, st, en);
    } else {
        br_render_bowl(fb, st, en);
    }

    const char *tabs[] = {en ? "Breathe" : "节律呼吸", en ? "Bowl" : "颂钵冥想"};
    mp_compact_tabs(fb, tabs, 2, st->tab);
}

static void save_session(void *dst, const void *state)
{
    breathe_state_t *v = dst;
    memcpy(dst, state, sizeof(breathe_state_t));
    v->running = v->rubbing = false;
    v->last_pwm = 0;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(breathe_state_t));
#ifndef MP_UI_INSPECT
    ((breathe_state_t *)state)->rend_iris_valid = false;
#endif
}

const mp_app_desc_t mp_app_breathe = {
    .id = MP_APP_BREATHE,
    .slug = "breathe",
    .name_zh = "呼吸",
    .name_en = "Breathe",
    .icon = MP_ICO_BREATHE,
    .page = 1,
    .slot = 2,
    .flags = MP_APP_FLAG_KEEP_AWAKE,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(breathe_state_t),
    .on_enter = br_enter,
    .on_exit = br_exit,
    .on_input = br_input,
    .on_tick = br_tick,
    .on_render = br_render,
};
