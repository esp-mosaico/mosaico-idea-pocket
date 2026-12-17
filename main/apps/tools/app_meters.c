// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 2: Precision Lab SPL Sound Meter & Sekonic Optical Lux Meter
 * (环境监测) — Brüel & Kjær / Sekonic OLED Instrument Edition.
 *  - Tab 0 (分贝仪): Giant MP_FONT_DISP_80 integer-tenths dB(A) readout with
 *                    threshold color-shift (<65 white, 65-80 amber, >80 #FF4C01),
 *                    compact right PEAK & env tag, 36-segment horizontal analog
 *                    VU peak bar (30..110 dB) with floating #FF4C01 peak-hold,
 *                    full-width 32-band RTA spectrum analyzer (30/60/90 dB lines,
 *                    falling peak caps, living room-floor micro-activity when
 *                    idle/quiet), and flat MIN/AVG/PEAK telemetry strip.
 *  - Tab 1 (光照计): Commanding Sekonic semicircular logarithmic exposure dial
 *                    (10..100..1k..10k lx), giant centered lux readout, real
 *                    photography exposure guidance (EV / ISO / f-stop / shutter),
 *                    and clean flat auto-brightness row.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_dsp.h"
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
 * Brüel & Kjær / Sekonic Precision OLED Palette & Geometry (Pure #000000)
 * ========================================================================== */
#define MT_DEG2RAD_F         0.0174532925f

#define MT_C_BG              MP_C_BG                   /* #000000 OLED */
#define MT_C_RULE            mp_rgb565(0x22252Au)      /* crisp 1px hairline */
#define MT_C_DIM             mp_rgb565(0x6E737Cu)      /* quiet label */
#define MT_C_SILVER          mp_rgb565(0xB8BDC6u)      /* brushed silver */
#define MT_C_EMERALD         mp_rgb565(0x00E676u)      /* safe lab emerald */
#define MT_C_EMERALD_MID     mp_rgb565(0x22C578u)      /* RTA lower emerald */
#define MT_C_EMERALD_DARK    mp_rgb565(0x0F1C15u)      /* unlit emerald LED */
#define MT_C_AMBER_DARK      mp_rgb565(0x1E180Cu)      /* unlit amber LED */
#define MT_C_ORANGE_DARK     mp_rgb565(0x20100Au)      /* unlit orange LED */
#define MT_C_WELL_BG         mp_rgb565(0x06080Bu)      /* recessed RTA chassis */
#define MT_C_WELL_BD         mp_rgb565(0x1F232Au)      /* RTA 1px hairline */
#define MT_C_SLOT            mp_rgb565(0x0E1116u)      /* 32-band channel slot */
#define MT_C_GRID            mp_rgb565(0x272C34u)      /* 30/60/90 dB gridline */
#define MT_C_OCTAVE          mp_rgb565(0x13171Eu)      /* faint octave vertical */
#define MT_C_AXIS            mp_rgb565(0x3B414Bu)      /* baseline axis */
#define MT_C_CAP_HOT         mp_rgb565(0xFFE0B2u)      /* bright peak-hold core */

/* Sekonic Optical Dial Geometry (Tab 1) */
#define MT_LUX_CX            240.0f
#define MT_LUX_CY            224.0f
#define MT_LUX_R             136.0f
#define MT_C_LUX_TRACK       mp_rgb565(0x161920u)
#define MT_C_LUX_RIM         mp_rgb565(0x343944u)
#define MT_C_LUX_INNER       mp_rgb565(0x20242Cu)
#define MT_C_LUX_GOLD        mp_rgb565(0xF5B041u)

typedef struct {
    uint8_t tab;                /* 0=dB(A) SPL, 1=Lux Light */
    bool slow_mode;
    uint8_t alert_db;           /* 0=off, 65, 75, 85 */
    uint8_t iso_idx;            /* 0=100, 1=200, 2=400, 3=800 */
    uint8_t fstop_idx;          /* 0=1.4, 1=2.0, 2=2.8, 3=4.0, 4=5.6, 5=8.0 */
    bool stats_init;
    float db_min;
    float db_cur;
    float sim_peak_db;
    float vu_peak_db;
    uint32_t vu_hold_ms;
    float vis_bands[32];        /* smoothed 0..1 normalized (22..100 dB) */
    float vis_peaks[32];        /* falling peak caps 0..1 */
    float disp_lux;
    bool lux_init;
    uint32_t last_alert_ms;
    uint32_t reset_flash_ms;
    uint8_t last_auto_bri;
    uint32_t last_auto_bri_ms;
} meters_state_t;

_Static_assert(sizeof(meters_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "meters_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ============================================================================
 * Acoustic & Optical Pure-Float Helpers (ZERO double, ZERO %f)
 * ========================================================================== */
static float mt_fast_log2f(float x)
{
    if (!(x > 0.0f)) return -128.0f;
    uint32_t bits = 0u;
    memcpy(&bits, &x, sizeof(bits));
    int32_t exp = (int32_t)((bits >> 23) & 0xFFu) - 127;
    uint32_t mbits = (bits & 0x007FFFFFu) | 0x3F800000u;
    float m = 1.0f;
    memcpy(&m, &mbits, sizeof(m));
    float u = (m - 1.0f) / (m + 1.0f);
    float u2 = u * u;
    float p = u * (2.88539008f + u2 * (0.96179669f + u2 * (0.57707802f + u2 * 0.41219858f)));
    return (float)exp + p;
}

static float mt_fast_log10f(float x)
{
    return mt_fast_log2f(x) * 0.301029996f;
}

static bool mt_has_live_mic(const mp_dsp_t *d)
{
    if (!d) return false;
    if (d->sample_seq > 0u) return true;
    if (d->rms_dbfs > -82.0f) return true;
    for (int i = 0; i < 32; ++i) {
        if (d->bands32[i] > 0.02f) return true;
    }
    return false;
}

static float mt_db_to_bar_norm(float db)
{
    /* Calibrated so 30/60/90 dB align exactly to y=364/294/224 on plot_top=202..plot_bot=382 */
    return mp_clampf((db - 22.286f) * (1.0f / 77.143f), 0.0f, 1.0f);
}

static uint16_t mt_spl_color(float db)
{
    if (db > 80.0f) return MP_C_ORANGE;
    if (db >= 65.0f) return MP_C_WARN;
    return MP_C_WHITE;
}

static void mt_reset_all_stats(mp_ctx_t *ctx, meters_state_t *st)
{
    if (!ctx || !st) return;
    mp_dsp_reset_stats(ctx->dsp);
    bool live = mt_has_live_mic(ctx->dsp);
    if (live) {
        float cur = st->slow_mode ? ctx->dsp->db_slow : ctx->dsp->db_fast;
        st->db_cur = cur;
        st->db_min = cur;
        st->sim_peak_db = cur;
        st->vu_peak_db = cur;
        st->stats_init = true;
    } else {
        st->db_cur = 0.0f;
        st->db_min = 0.0f;
        st->sim_peak_db = 0.0f;
        st->vu_peak_db = 0.0f;
        memset(st->vis_bands, 0, sizeof(st->vis_bands));
        st->stats_init = false;
    }
    st->vu_hold_ms = 0u;
    for (int i = 0; i < 32; ++i) {
        st->vis_peaks[i] = st->vis_bands[i];
    }
    st->reset_flash_ms = 500u;
}

static void mt_toggle_auto_lux(mp_ctx_t *ctx)
{
    if (!ctx) return;
    if (!ctx->store) {
        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        return;
    }
    ctx->store->auto_lux_bri = ctx->store->auto_lux_bri ? 0u : 1u;
    if (ctx->request_save) ctx->request_save(ctx);
    mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    if (ctx->toast) {
        bool on = (ctx->store->auto_lux_bri != 0u);
        bool ready = (ctx->sensors && ctx->sensors->interact_ready);
        if (on && !ready) {
            ctx->toast(ctx, ctx->lang_en ? "Auto ON (Needs Interact)" : "自动调光开 · 需接入右侧交互板");
        } else {
            ctx->toast(ctx, on ? (ctx->lang_en ? "Auto-Brightness ON" : "自动调光已开启")
                               : (ctx->lang_en ? "Auto-Brightness OFF" : "自动调光已关闭"));
        }
    }
}

static void mt_update_spectrum(const mp_dsp_t *d, meters_state_t *st,
                               uint32_t now_ms, uint32_t dt_ms, bool snap_init)
{
    (void)now_ms;
    bool live = mt_has_live_mic(d);
    if (!live) {
        memset(st->vis_bands, 0, sizeof(st->vis_bands));
        memset(st->vis_peaks, 0, sizeof(st->vis_peaks));
        return;
    }
    float fall_step = mp_clampf((float)dt_ms * 0.00028f, 0.004f, 0.025f);

    for (int i = 0; i < 32; ++i) {
        float raw = mp_clampf(d->bands32[i], 0.0f, 1.0f);
        float tgt_db = (raw > 0.0005f) ? (96.0f + 24.0f * mt_fast_log10f(raw)) : 22.0f;
        float tgt_norm = mt_db_to_bar_norm(tgt_db);
        if (snap_init) {
            st->vis_bands[i] = tgt_norm;
            st->vis_peaks[i] = tgt_norm;
        } else {
            float rate = (tgt_norm > st->vis_bands[i]) ? 0.62f : 0.24f;
            st->vis_bands[i] += (tgt_norm - st->vis_bands[i]) * rate;
            if (st->vis_bands[i] >= st->vis_peaks[i]) {
                st->vis_peaks[i] = st->vis_bands[i];
            } else {
                st->vis_peaks[i] -= fall_step;
                if (st->vis_peaks[i] < st->vis_bands[i]) st->vis_peaks[i] = st->vis_bands[i];
            }
        }
    }
}

/* Nearest standard Leica/Sekonic camera shutter speed label */
static const char *mt_shutter_label(float inv_t_sec)
{
    static const float k_thresh[14] = {
        0.35f, 0.70f, 1.41f, 2.82f, 5.65f, 11.0f, 21.0f,
        42.0f, 88.0f, 176.0f, 353.0f, 707.0f, 1414.0f, 2828.0f
    };
    static const char *const k_lbl[15] = {
        "4s", "2s", "1s", "1/2s", "1/4s", "1/8s", "1/15s",
        "1/30s", "1/60s", "1/125s", "1/250s", "1/500s", "1/1000s", "1/2000s", "1/4000s"
    };
    for (int i = 0; i < 14; ++i) {
        if (inv_t_sec < k_thresh[i]) return k_lbl[i];
    }
    return k_lbl[14];
}

/* ============================================================================
 * Lifecycle & Input
 * ========================================================================== */
static void mt_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    meters_state_t *st = (meters_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    uint8_t init_tab = tab;
    if (ctx && init_tab == 0u && ctx->initial_tab <= 1u) {
        init_tab = ctx->initial_tab;
    }
    st->tab = (init_tab <= 1u) ? init_tab : 0u;
    st->alert_db = 75u;
    st->iso_idx = 2u;    /* ISO 400 default -> 340 lx = EV 7, f/2.8 1/60s */
    st->fstop_idx = 2u;  /* f/2.8 default */
    if (!ctx) return;

    mp_dsp_reset_stats(ctx->dsp);

    bool live = mt_has_live_mic(ctx->dsp);
    if (live) {
        float init_db = ctx->dsp->db_fast;
        st->db_cur = init_db;
        st->db_min = init_db;
        st->sim_peak_db = ctx->dsp->db_max;
        st->vu_peak_db = init_db;
        st->vu_hold_ms = 700u;
        st->stats_init = true;
    } else {
        st->stats_init = false;
    }
    mt_update_spectrum(ctx->dsp, st, ctx->now_ms, 33u, true);

    st->disp_lux = (ctx->sensors && ctx->sensors->interact_ready) ? (float)ctx->sensors->interact_lux : 0.0f;
    st->lux_init = true;
}

static void mt_exit(mp_ctx_t *ctx, void *state)
{
    meters_state_t *st = (meters_state_t *)state;
    if (st) {
        st->reset_flash_ms = 0u;
        st->vu_hold_ms = 0u;
        st->stats_init = false;
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void mt_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    meters_state_t *st = (meters_state_t *)state;
    if (!ctx || !st) return;
    if (dt_ms > 200u) dt_ms = 200u;
    const mp_dsp_t *d = ctx->dsp;

    if (st->reset_flash_ms > 0u) {
        st->reset_flash_ms = (dt_ms >= st->reset_flash_ms) ? 0u : (st->reset_flash_ms - dt_ms);
    }

    bool live = mt_has_live_mic(d);
    if (!live) {
        st->stats_init = false;
        st->db_cur = 0.0f;
        st->db_min = 0.0f;
        st->sim_peak_db = 0.0f;
        st->vu_peak_db = 0.0f;
        st->vu_hold_ms = 0u;
        mt_update_spectrum(d, st, ctx->now_ms, dt_ms, false);
    } else {
        float db = st->slow_mode ? d->db_slow : d->db_fast;
        db = mp_clampf(db, 28.0f, 118.0f);
        st->db_cur = db;

        if (!st->stats_init) {
            st->db_min = db;
            st->sim_peak_db = db;
            st->vu_peak_db = db;
            st->stats_init = true;
            mt_update_spectrum(d, st, ctx->now_ms, dt_ms, true);
        } else {
            if (db < st->db_min) st->db_min = db;
            if (db > st->sim_peak_db) st->sim_peak_db = db;

            if (db >= st->vu_peak_db) {
                st->vu_peak_db = db;
                st->vu_hold_ms = 900u;
            } else if (st->vu_hold_ms > dt_ms) {
                st->vu_hold_ms -= dt_ms;
            } else {
                st->vu_hold_ms = 0u;
                st->vu_peak_db -= (float)dt_ms * 0.015f;
                if (st->vu_peak_db < db) st->vu_peak_db = db;
            }
            mt_update_spectrum(d, st, ctx->now_ms, dt_ms, false);
        }

        /* High-SPL haptic alert (live mic only) */
        if (st->tab == 0u && st->alert_db > 0u && db >= (float)st->alert_db &&
            (ctx->now_ms - st->last_alert_ms >= 2000u)) {
            st->last_alert_ms = ctx->now_ms;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }

    /* Smooth Lux needle damping + Auto-brightness hook (guarded for NULL sensors) */
    bool ready = (ctx->sensors && ctx->sensors->interact_ready);
    float tgt_lux = ready ? (float)ctx->sensors->interact_lux : 0.0f;
    if (!st->lux_init) {
        st->disp_lux = tgt_lux;
        st->lux_init = true;
    } else {
        float damp = mp_clampf((float)dt_ms * 0.012f, 0.08f, 0.40f);
        st->disp_lux += (tgt_lux - st->disp_lux) * damp;
    }

    if (ctx->store && ctx->store->auto_lux_bri && ready && ctx->set_brightness) {
        int target = mp_clampi(18 + (int)ctx->sensors->interact_lux / 8, 15, 100);
        if (abs(target - (int)st->last_auto_bri) >= 3 &&
            (st->last_auto_bri_ms == 0u || (ctx->now_ms - st->last_auto_bri_ms) >= 500u)) {
            ctx->store->brightness_pct = (uint8_t)target;
            ctx->set_brightness(ctx, (uint8_t)target);
            st->last_auto_bri = (uint8_t)target;
            st->last_auto_bri_ms = ctx->now_ms;
        }
    }
}

static void mt_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    meters_state_t *st = (meters_state_t *)state;
    if (!ctx || !st || !ev) return;

    /* Swipe the ISO or aperture cell vertically to step in either direction. */
    if (st->tab == 1u && (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN)) {
        int x = ev->x - ev->dx, y = ev->y - ev->dy;
        if (mp_ui_hit_rect(x, y, 24, 310, 288, 66)) {
            bool up = ev->type == MP_INP_SWIPE_UP;
            if (x < 168) st->iso_idx = (uint8_t)((st->iso_idx + (up ? 1 : 3)) % 4);
            else st->fstop_idx = (uint8_t)((st->fstop_idx + (up ? 1 : 5)) % 6);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            mt_reset_all_stats(ctx, st);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Peak Cleared" : "峰值已清零");
        } else {
            mt_toggle_auto_lux(ctx);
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

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    if (mp_compact_hit_right(ev->x, ev->y)) {
        if (st->tab == 0u) {
            mt_reset_all_stats(ctx, st);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Peak Cleared" : "峰值已清零");
        } else {
            mt_toggle_auto_lux(ctx);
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
        return;
    }

    if (st->tab == 0u) {
        /* Tap left hero / weighting -> toggle FAST/SLOW */
        if (mp_ui_hit_rect(ev->x, ev->y, 20, 52, 290, 102)) {
            st->slow_mode = !st->slow_mode;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) {
                ctx->toast(ctx, st->slow_mode
                                    ? (ctx->lang_en ? "Time Weighting: SLOW" : "响应模式: 慢速 SLOW")
                                    : (ctx->lang_en ? "Time Weighting: FAST" : "响应模式: 快速 FAST"));
            }
        } else if (mp_ui_hit_rect(ev->x, ev->y, 316, 52, 144, 102)) {
            /* Tap right PEAK/Env block -> cycle warning threshold */
            st->alert_db = (st->alert_db == 0u) ? 65u
                         : ((st->alert_db == 65u) ? 75u
                         : ((st->alert_db == 75u) ? 85u : 0u));
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) {
                char msg[40];
                if (st->alert_db > 0u) {
                    snprintf(msg, sizeof(msg),
                             ctx->lang_en ? "SPL Alert > %u dB" : "噪声提醒 > %u dB",
                             (unsigned)st->alert_db);
                } else {
                    snprintf(msg, sizeof(msg), "%s", ctx->lang_en ? "SPL Alert OFF" : "噪声提醒 已关");
                }
                ctx->toast(ctx, msg);
            }
        } else if (mp_ui_hit_rect(ev->x, ev->y, 24, 392, 432, 40)) {
            /* Tap flat telemetry strip -> reset peak/min stats */
            mt_reset_all_stats(ctx, st);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Stats Reset" : "统计已清零");
        }
    } else {
        /* Tab 1: Interactive Sekonic ISO / Aperture & flat Auto-Brightness row */
        if (mp_ui_hit_rect(ev->x, ev->y, 24, 310, 144, 66)) {
            st->iso_idx = (uint8_t)((st->iso_idx + 1u) % 4u);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_ui_hit_rect(ev->x, ev->y, 168, 310, 144, 66)) {
            st->fstop_idx = (uint8_t)((st->fstop_idx + 1u) % 6u);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_ui_hit_rect(ev->x, ev->y, 312, 310, 144, 66)) {
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) {
                ctx->toast(ctx, ctx->lang_en ? "Auto-computed from Lux" : "自动计算快门");
            }
        } else if (mp_ui_hit_rect(ev->x, ev->y, 24, 382, 432, 48)) {
            mt_toggle_auto_lux(ctx);
        }
    }
}

static bool mt_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                       int32_t p1, const char *p2, char *reply, size_t cap)
{
    meters_state_t *st = (meters_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "tab") == 0) {
        st->tab = (p1 == 1 || (p2 && strcmp(p2, "lux") == 0)) ? 1u : 0u;
        if (reply && cap > 0u) snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "auto_lux") == 0) {
        if (!ctx->store) return false;
        ctx->store->auto_lux_bri = (p1 != 0) ? 1u : 0u;
        if (ctx->request_save) ctx->request_save(ctx);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"auto_lux\":%s}", ctx->store->auto_lux_bri ? "true" : "false");
        return true;
    }
    if (strcmp(action, "reset") == 0 || strcmp(action, "reset_peak") == 0) {
        mt_reset_all_stats(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "SPL peak and stats reset.");
        return true;
    }
    if (strcmp(action, "slow") == 0) {
        st->slow_mode = true;
        if (reply && cap > 0u) snprintf(reply, cap, "SPL mode set to SLOW.");
        return true;
    }
    if (strcmp(action, "fast") == 0) {
        st->slow_mode = false;
        if (reply && cap > 0u) snprintf(reply, cap, "SPL mode set to FAST.");
        return true;
    }
    return false;
}

/* ============================================================================
 * Tab 0 Renderer: Brüel & Kjær Precision Lab SPL Meter (分贝计)
 * ========================================================================== */
static void mt_render_spl(mp_ctx_t *ctx, const meters_state_t *st, mp_canvas_t *fb)
{
    const mp_dsp_t *d = ctx->dsp;
    bool en = ctx->lang_en;
    bool live = mt_has_live_mic(d);

    float db = live ? (st->stats_init ? st->db_cur : d->db_fast) : 0.0f;
    db = mp_clampf(db, 0.0f, 199.9f);
    float db_peak = live ? d->db_max : 0.0f;
    db_peak = mp_clampf(db_peak, db, 199.9f);
    float db_avg = live ? d->db_avg : 0.0f;
    db_avg = mp_clampf(db_avg, 0.0f, 199.9f);
    float db_min = live ? (st->stats_init ? st->db_min : db) : 0.0f;
    db_min = mp_clampf(db_min, 0.0f, db);

    uint16_t hero_col = live ? mt_spl_color(db) : MT_C_DIM;

    /* 1. Top Hero Digital Readout (y=52..154) */
    char big[32];
    if (live) {
        int db10 = mp_clampi((int)(db * 10.0f + 0.5f), 0, 1999);
        snprintf(big, sizeof(big), "%d.%d", db10 / 10, db10 % 10);
    } else {
        snprintf(big, sizeof(big), "--.-");
    }
    mp_font_draw(fb, MP_FONT_DISP_80, 24, 58, big, hero_col, 255u);

    int big_w = mp_font_measure(MP_FONT_DISP_80, big);
    int unit_x = 24 + big_w + 10;
    if (unit_x > 296) unit_x = 296;
    mp_font_draw(fb, MP_FONT_SM, unit_x, 80,
                 st->slow_mode ? "SLOW" : "FAST",
                 MT_C_DIM, 255u);
    mp_font_draw(fb, MP_FONT_SM, unit_x, 111, "dB(A)", live ? MT_C_SILVER : MT_C_DIM, 255u);

    /* Right-aligned compact PEAK & Environment Tag */
    char pks[32];
    if (live) {
        int pk10 = mp_clampi((int)(db_peak * 10.0f + 0.5f), 0, 1999);
        snprintf(pks, sizeof(pks), "%d.%d", pk10 / 10, pk10 % 10);
    } else {
        snprintf(pks, sizeof(pks), "--.-");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 340, 60, 116, MP_ALIGN_RIGHT,
                         "PEAK", MT_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 336, 83, 120, MP_ALIGN_RIGHT,
                         pks, (live && db_peak >= 75.0f) ? MP_C_ORANGE : (live ? MP_C_TEXT : MT_C_DIM), 255u);

    const char *env_tag = !live         ? (en ? "NO MIC" : "无音频")
                        : (db < 45.0f)  ? (en ? "Library" : "图书馆")
                        : (db < 65.0f)  ? (en ? "Office"  : "办公室")
                        : (db < 80.0f)  ? (en ? "Street"  : "街道")
                        : (en ? "Loud!" : "嘈杂警报");
    uint16_t env_col = !live        ? MT_C_DIM
                     : (db < 45.0f) ? MT_C_EMERALD
                     : (db < 65.0f) ? MT_C_SILVER
                     : (db < 80.0f) ? MP_C_WARN : MP_C_ORANGE;
    mp_font_draw_aligned(fb, MP_FONT_SM, 340, 118, 116, MP_ALIGN_RIGHT,
                         env_tag, env_col, 255u);

    /* 2. Horizontal Analog VU Peak Bar (x=24..456, y=162..178) — 36 LED Ticks (30..110 dB) */
    const int vu_n = 36;
    const int vu_x = 25;
    const int vu_y = 162;
    const int vu_h = 16;
    int vu_lit = 0;
    if (live) {
        float vu_norm = mp_clampf((db - 30.0f) / 80.0f, 0.0f, 1.0f);
        vu_lit = (int)(vu_norm * (float)vu_n + 0.5f);
        if (vu_lit == 0 && db >= 29.0f) vu_lit = 1;
    }

    for (int i = 0; i < vu_n; ++i) {
        int sx = vu_x + i * 12;
        bool on = (i < vu_lit);
        uint16_t col;
        if (i < 16) {          /* 30..65 dB */
            col = on ? MT_C_EMERALD : MT_C_EMERALD_DARK;
        } else if (i < 23) {   /* 65..80 dB */
            col = on ? MP_C_WARN : MT_C_AMBER_DARK;
        } else {               /* 80..110 dB */
            col = on ? MP_C_ORANGE : MT_C_ORANGE_DARK;
        }
        mp_gfx_fill_rect(fb, sx, vu_y, 9, vu_h, col);
    }

    /* Floating #FF4C01 Peak-Hold Marker on VU Rail (live mic only) */
    if (live) {
        float vu_pk_val = st->stats_init ? st->vu_peak_db : db;
        int pk_idx = mp_clampi((int)((vu_pk_val - 30.0f) * (36.0f / 80.0f)), 0, vu_n - 1);
        int pk_x = vu_x + pk_idx * 12;
        mp_gfx_fill_rect(fb, pk_x, vu_y - 2, 9, vu_h + 4, MP_C_ORANGE);
        mp_gfx_fill_rect(fb, pk_x + 2, vu_y, 5, vu_h, MT_C_CAP_HOT);
    }

    /* Subtle calibrated dB index ticks under VU bar (30 / 65 / 80 / 110) */
    mp_gfx_fill_rect(fb, vu_x, 182, 1, 4, MT_C_DIM);
    mp_gfx_fill_rect(fb, vu_x + 16 * 12 - 2, 182, 1, 4, MP_C_WARN);
    mp_gfx_fill_rect(fb, vu_x + 23 * 12 - 2, 182, 1, 4, MP_C_ORANGE);
    mp_gfx_fill_rect(fb, vu_x + 35 * 12 + 8, 182, 1, 4, MT_C_DIM);

    /* 3. Full-Width Real-Time 32-Band Acoustic Spectrum Analyzer (x=24..456, y=194..388) */
    const int rta_x = 24;
    const int rta_y = 194;
    const int rta_w = 432;
    const int rta_h = 194;
    mp_gfx_fill_round_rect(fb, rta_x, rta_y, rta_w, rta_h, 4, MT_C_WELL_BG);
    mp_gfx_stroke_round_rect(fb, rta_x, rta_y, rta_w, rta_h, 4, 1, MT_C_WELL_BD, 255u);

    const int plot_top = 202;
    const int plot_bot = 382;
    const int plot_h = plot_bot - plot_top; /* 180 px */
    const int bars_x0 = 30;                 /* 32 * 12 = 384 -> x=30..410 */

    /* Subtle vertical octave separators */
    for (int oct = 8; oct < 32; oct += 8) {
        mp_gfx_vline(fb, bars_x0 + oct * 12 - 2, plot_top, plot_h, MT_C_OCTAVE, 220u);
    }

    /* Recessed channel slots for all 32 bands */
    for (int i = 0; i < 32; ++i) {
        mp_gfx_fill_rect(fb, bars_x0 + i * 12, plot_top, 8, plot_h, MT_C_SLOT);
    }

    /* Crisp 90 / 60 / 30 dB Horizontal Hairline Gridlines + Right Labels */
    static const int k_grid_y[3] = {224, 294, 364};
    static const char *const k_grid_lbl[3] = {"90", "60", "30"};
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    for (int g = 0; g < 3; ++g) {
        int gy = k_grid_y[g];
        mp_gfx_hline(fb, rta_x + 4, gy, 386, MT_C_GRID, 210u);
        uint16_t lc = (g == 0 && db > 80.0f) ? MP_C_ORANGE : MT_C_DIM;
        mp_font_draw_aligned(fb, MP_FONT_SM, 416, gy - sm_lh / 2, 34, MP_ALIGN_RIGHT,
                             k_grid_lbl[g], lc, 230u);
    }
    mp_gfx_hline(fb, rta_x + 4, plot_bot, 386, MT_C_AXIS, 220u);

    /* 32 Sleek Vertical Spectrum Bars (3-Zone Lab Color Banding) + Falling Peak Caps */
    for (int i = 0; i < 32; ++i) {
        int bx = bars_x0 + i * 12;
        float bn = mp_clampf(st->vis_bands[i], 0.0f, 1.0f);
        float pn = mp_clampf(st->vis_peaks[i], bn, 1.0f);
        if (bn <= 0.001f && pn <= 0.001f) continue;

        int bh = (int)(bn * (float)plot_h + 0.5f);
        if (bh < 2 && bn > 0.001f) bh = 2;
        if (bh > plot_h) bh = plot_h;
        int by_top = plot_bot - bh;

        /* Zone 1: < 60 dB (y=294..382) crisp B&K emerald */
        int z1_top = (by_top > 294) ? by_top : 294;
        if (z1_top < plot_bot) {
            mp_gfx_fill_rect(fb, bx, z1_top, 8, plot_bot - z1_top, MT_C_EMERALD_MID);
        }
        /* Zone 2: 60..90 dB (y=224..294) warm instrument amber */
        if (by_top < 294) {
            int z2_top = (by_top > 224) ? by_top : 224;
            mp_gfx_fill_rect(fb, bx, z2_top, 8, 294 - z2_top, MP_C_WARN);
        }
        /* Zone 3: > 90 dB (y=202..224) Leica safety orange */
        if (by_top < 224) {
            mp_gfx_fill_rect(fb, bx, by_top, 8, 224 - by_top, MP_C_ORANGE);
        }

        /* Crisp 3px falling peak cap */
        int pk_y = plot_bot - (int)(pn * (float)plot_h + 0.5f);
        if (pk_y < plot_top) pk_y = plot_top;
        if (pk_y > plot_bot - 3) pk_y = plot_bot - 3;
        uint16_t cap_col = (pk_y < 224) ? MP_C_ORANGE
                         : ((pk_y < 294) ? MP_C_WARN : MP_C_TEXT);
        mp_gfx_fill_rect(fb, bx, pk_y, 8, 2, cap_col);
    }

    /* 4. Clean Flat Telemetry Strip (y=396..428): 最小 32 · 均值 39 · 峰值 68 dB */
    char tline[64];
    if (live) {
        int min_i = (int)(db_min + 0.5f);
        int avg_i = (int)(db_avg + 0.5f);
        int max_i = (int)(db_peak + 0.5f);
        snprintf(tline, sizeof(tline),
                 en ? "MIN %d · AVG %d · PEAK %d dB" : "最小 %d · 均值 %d · 峰值 %d dB",
                 min_i, avg_i, max_i);
    } else {
        snprintf(tline, sizeof(tline), "%s",
                 en ? "MIC IDLE · NO AUDIO" : "无音频输入 · 待机");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 401, 432, MP_ALIGN_CENTER,
                         tline, live ? MT_C_SILVER : MT_C_DIM, 255u);
}

/* ============================================================================
 * Tab 1 Renderer: Sekonic Optical Lux Meter (光照度计)
 * ========================================================================== */
static void mt_render_lux(mp_ctx_t *ctx, const meters_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    bool ready = (ctx->sensors && ctx->sensors->interact_ready);
    uint16_t lux_u = ready ? ctx->sensors->interact_lux : 0u;
    float lux_f = st->lux_init ? st->disp_lux : (float)lux_u;
    if (!ready) lux_f = 0.0f;

    /* 1. Commanding Semicircular Optical Exposure/Lux Dial (cx=240, cy=224, R=136) */
    mp_gfx_arc(fb, MT_LUX_CX, MT_LUX_CY, MT_LUX_R + 7.0f, 1.5f, 270.0f, 180.0f, MT_C_LUX_RIM, 220u);
    mp_gfx_arc(fb, MT_LUX_CX, MT_LUX_CY, MT_LUX_R, 10.0f, 270.0f, 180.0f, MT_C_LUX_TRACK, 255u);
    mp_gfx_arc(fb, MT_LUX_CX, MT_LUX_CY, MT_LUX_R - 22.0f, 1.2f, 270.0f, 180.0f, MT_C_LUX_INNER, 200u);

    /* Logarithmic scale 10 .. 100 .. 1000 .. 10000 lx (3 decades across 180°) */
    float log_lux = (lux_f > 1.0f) ? mt_fast_log10f(lux_f) : 0.0f;
    float norm = mp_clampf((log_lux - 1.0f) / 3.0f, 0.0f, 1.0f);
    float sweep = norm * 180.0f;
    uint16_t arc_col = !ready ? MT_C_DIM : ((lux_f >= 1000.0f) ? MP_C_ORANGE : MT_C_LUX_GOLD);

    if (ready && sweep > 1.0f) {
        mp_gfx_arc(fb, MT_LUX_CX, MT_LUX_CY, MT_LUX_R, 10.0f, 270.0f, sweep, arc_col, 235u);
    }

    /* Logarithmic Sub-Ticks across 3 Decades (10, 20..90, 100, 200..900, 1k..10k) */
    static const float k_log10_mult[9] = {
        0.000000f, 0.301030f, 0.477121f, 0.602060f, 0.698970f,
        0.778151f, 0.845098f, 0.903090f, 0.954243f
    };
    for (int dec = 0; dec < 3; ++dec) {
        for (int mult = 1; mult <= 9; ++mult) {
            float u = ((float)dec + k_log10_mult[mult - 1]) / 3.0f;
            float deg_cw = 270.0f + u * 180.0f;
            float rad = (deg_cw - 90.0f) * MT_DEG2RAD_F;
            float ca = mp_cosf(rad);
            float sa = mp_sinf(rad);
            bool is_dec = (mult == 1);
            bool is_mid = (mult == 5);
            float r_in = is_dec ? 117.0f : (is_mid ? 123.0f : 127.5f);
            float r_out = is_dec ? 142.0f : (is_mid ? 139.0f : 136.5f);
            float w = is_dec ? 2.4f : (is_mid ? 1.6f : 1.0f);
            uint16_t tc = is_dec ? MP_C_WHITE : (is_mid ? MT_C_SILVER : MT_C_DIM);
            mp_gfx_line(fb,
                        MT_LUX_CX + ca * r_in, MT_LUX_CY + sa * r_in,
                        MT_LUX_CX + ca * r_out, MT_LUX_CY + sa * r_out,
                        w, tc, 255u);
        }
    }
    /* Final 10000 lx end tick at 3 o'clock */
    mp_gfx_line(fb, MT_LUX_CX + 117.0f, MT_LUX_CY, MT_LUX_CX + 142.0f, MT_LUX_CY, 2.4f, MP_C_WHITE, 255u);

    /* Decade Scale Labels radially aligned outside outer rim (10 / 100 / 1k / 10k) */
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, 48, (int)MT_LUX_CY - sm_lh / 2, 40, MP_ALIGN_RIGHT,
                         "10", MT_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 129, 72, 54, MP_ALIGN_CENTER,
                         "100", MT_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 297, 72, 54, MP_ALIGN_CENTER,
                         "1k", MT_C_SILVER, 255u);
    mp_font_draw(fb, MP_FONT_SM, 392, (int)MT_LUX_CY - sm_lh / 2, "10k", MT_C_DIM, 255u);

    /* Floating Sekonic Optical Pointer Needle on Dial Rim */
    if (ready) {
        float n_rad = (270.0f + sweep - 90.0f) * MT_DEG2RAD_F;
        float ca = mp_cosf(n_rad);
        float sa = mp_sinf(n_rad);
        float px = -sa;
        float py = ca;
        mp_gfx_line(fb,
                    MT_LUX_CX + ca * 110.0f, MT_LUX_CY + sa * 110.0f,
                    MT_LUX_CX + ca * 145.0f, MT_LUX_CY + sa * 145.0f,
                    3.0f, MP_C_ORANGE, 255u);
        mp_gfx_fill_tri(fb,
                        MT_LUX_CX + ca * 107.0f, MT_LUX_CY + sa * 107.0f,
                        MT_LUX_CX + ca * 118.0f + px * 5.0f, MT_LUX_CY + sa * 118.0f + py * 5.0f,
                        MT_LUX_CX + ca * 118.0f - px * 5.0f, MT_LUX_CY + sa * 118.0f - py * 5.0f,
                        MP_C_WHITE, 255u);
    }

    /* 2. Giant Centered Lux Readout (340 lx or -- lx) inside Semicircular Optical Dome */
    char num_s[32];
    if (ready) {
        snprintf(num_s, sizeof(num_s), "%u", (unsigned)lux_u);
    } else {
        snprintf(num_s, sizeof(num_s), "--");
    }
    int nw = mp_font_measure(MP_FONT_DISP_48, num_s);
    int uw = mp_font_measure(MP_FONT_BODY, "lx");
    int tot_w = nw + 8 + uw;
    int rx0 = 240 - tot_w / 2;
    mp_font_draw(fb, MP_FONT_DISP_48, rx0, 172, num_s, ready ? MP_C_WHITE : MT_C_DIM, 255u);
    mp_font_draw(fb, MP_FONT_BODY, rx0 + nw + 8, 196, "lx", arc_col, 255u);

    /* Crisp Semicircle Base Chord Hairline */
    mp_gfx_hline(fb, 94, 236, 292, MT_C_RULE, 255u);

    /* 3. Authentic Photography Exposure Guidance Line */
    static const int k_iso_vals[4] = {100, 200, 400, 800};
    static const float k_fstop_sq[6] = {1.96f, 4.0f, 7.84f, 16.0f, 31.36f, 64.0f};
    static const char *const k_fstop_lbl[6] = {"f/1.4", "f/2.0", "f/2.8", "f/4.0", "f/5.6", "f/8.0"};

    int iso = k_iso_vals[st->iso_idx & 3u];
    int f_i = (st->fstop_idx < 6u) ? (int)st->fstop_idx : 2;
    float f2 = k_fstop_sq[f_i];
    const char *f_lbl = k_fstop_lbl[f_i];

    float ev100 = (lux_u > 1u) ? mt_fast_log2f((float)lux_u / 2.5f) : 0.0f;
    int ev_round = (ev100 >= 0.0f) ? (int)(ev100 + 0.5f) : (int)(ev100 - 0.5f);
    if (ev_round < -4) ev_round = -4;
    if (ev_round > 20) ev_round = 20;

    /* Incident meter relation: 1/t = (lux / 2.5) * (ISO / 100) / N^2 */
    float inv_t = ((float)lux_u * (1.0f / 250.0f)) * (float)iso / f2;
    const char *shutter_s = ready ? mt_shutter_label(inv_t) : "--";

    const char *scene = !ready        ? (en ? "No Sensor" : "未插光感")
                      : (lux_u < 30u) ? (en ? "Dim Light" : "偏暗微光")
                      : (lux_u < 120u)? (en ? "Soft Indoor" : "室内微暗")
                      : (lux_u < 600u)? (en ? "Indoor Read" : "室内阅读")
                      : (lux_u < 2000u)? (en ? "Bright Room" : "明亮办公")
                      : (en ? "Daylight" : "室外强光");

    char guide[72];
    if (ready) {
        snprintf(guide, sizeof(guide),
                 en ? "%s · EV %d · %s %s" : "%s · 约 EV %d · %s %s",
                 scene, ev_round, f_lbl, shutter_s);
    } else {
        snprintf(guide, sizeof(guide), "%s",
                 en ? "Insert Right Interact Module" : "请插入右侧光感交互模块");
    }
    mp_font_id_t gf = mp_ui_label_font(guide, 432);
    int g_lh = mp_font_line_height(gf);
    mp_font_draw_aligned(fb, gf, 24, 274 - g_lh / 2, 432, MP_ALIGN_CENTER,
                         guide, ready ? MP_C_TEXT : MP_C_WARN, 255u);

    /* 4. Flat 3-Column Sekonic Exposure Table (y=310..374, ZERO pill boxes!) */
    mp_gfx_hline(fb, 24, 310, 432, MT_C_RULE, 255u);
    mp_gfx_hline(fb, 24, 374, 432, MT_C_RULE, 255u);
    mp_gfx_vline(fb, 168, 322, 40, MT_C_RULE, 220u);
    mp_gfx_vline(fb, 312, 322, 40, MT_C_RULE, 220u);

    char iso_s[32];
    snprintf(iso_s, sizeof(iso_s), "%d", iso);

    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 317, 144, MP_ALIGN_CENTER, "ISO", MT_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 24, 341, 144, MP_ALIGN_CENTER, iso_s, MP_C_TEXT, 255u);

    mp_font_draw_aligned(fb, MP_FONT_SM, 168, 317, 144, MP_ALIGN_CENTER,
                         en ? "APERTURE" : "光圈", MT_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 168, 341, 144, MP_ALIGN_CENTER, f_lbl, MT_C_LUX_GOLD, 255u);

    mp_font_draw_aligned(fb, MP_FONT_SM, 312, 317, 144, MP_ALIGN_CENTER,
                         en ? "SHUTTER" : "快门", MT_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 312, 341, 144, MP_ALIGN_CENTER, shutter_s, MP_C_TEXT, 255u);

    /* 5. Clean Flat Auto-Brightness Row (y=386..426, ZERO rounded pill!) */
    bool auto_on = (ctx->store && ctx->store->auto_lux_bri != 0u);
    int row_y = 406 - sm_lh / 2;
    mp_font_draw(fb, MP_FONT_SM, 28, row_y,
                 en ? "Auto-Brightness" : "自动光感调光", MT_C_SILVER, 255u);

    const char *st_txt = auto_on ? (en ? "ON" : "已开启") : (en ? "OFF" : "已关闭");
    int st_w = mp_font_measure(MP_FONT_SM, st_txt);
    mp_gfx_fill_circle(fb, (float)(452 - st_w - 12), 406.0f, 4.0f,
                       auto_on ? MP_C_ORANGE : MT_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 310, row_y, 142, MP_ALIGN_RIGHT,
                         st_txt, auto_on ? MP_C_ORANGE : MT_C_DIM, 255u);
}

/* ============================================================================
 * Main Render: Pure #000000 OLED Chassis + Slim Top Row + Slim Flat Tab Line
 * ========================================================================== */
static void mt_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const meters_state_t *st = (const meters_state_t *)state;
    if (!ctx || !st || !fb) return;
    bool en = ctx->lang_en;

    mp_canvas_clear(fb, MT_C_BG);

    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    mp_compact_header_left(fb, en ? "Env Meters" : "环境监测", 300, MP_C_TEXT);

    if (st->tab == 0u) {
        uint16_t rc = (st->reset_flash_ms > 0u) ? MT_C_EMERALD : MT_C_SILVER;
        mp_font_draw_aligned(fb, MP_FONT_SM, 300, 28 - sm_lh / 2, 152, MP_ALIGN_RIGHT,
                             en ? "Reset Peak" : "峰值清零", rc, 255u);
    } else {
        bool auto_on = (ctx->store && ctx->store->auto_lux_bri != 0u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 300, 28 - sm_lh / 2, 152, MP_ALIGN_RIGHT,
                             auto_on ? (en ? "Auto ON" : "自动调光 开")
                                     : (en ? "Auto OFF" : "自动调光"),
                             auto_on ? MP_C_ORANGE : MT_C_SILVER, 255u);
    }
    mp_gfx_hline(fb, 24, 48, 432, MT_C_RULE, 255u);

    if (st->tab == 0u) {
        mt_render_spl(ctx, st, fb);
    } else {
        mt_render_lux(ctx, st, fb);
    }

    const char *tabs[] = {en ? "Sound" : "分贝仪", en ? "Light" : "光照计"};
    mp_compact_tabs(fb, tabs, 2, st->tab);
}

static void save_session(void *dst, const void *state)
{
    memcpy(dst, state, sizeof(meters_state_t));
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(meters_state_t));
}

const mp_app_desc_t mp_app_meters = {
    .id = MP_APP_METERS,
    .slug = "meters",
    .name_zh = "环境监测",
    .name_en = "Meters",
    .icon = MP_ICO_METERS,
    .page = 2,
    .slot = 1,
    .flags = MP_APP_FLAG_NEEDS_MIC | MP_APP_FLAG_KEEP_AWAKE,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(meters_state_t),
    .on_enter = mt_enter,
    .on_exit = mt_exit,
    .on_input = mt_input,
    .on_tick = mt_tick,
    .on_render = mt_render,
    .on_mcp_cmd = mt_mcp_cmd,
};
