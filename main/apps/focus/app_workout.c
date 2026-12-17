// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 4: Motorsport Pit-Board Interval & Set Chronograph (间歇训练)
 *  - Pure #000000 OLED chassis, slim flat top row + hairline-separated controls,
 *    zero bloated rounded pill clutter.
 *  - Tab 0 (间歇 HIIT — High-Tension Pit-Board Chrono):
 *      * Full-width phase banner stripe (#FF4C01 WORK / #00E676 REST) + 01/08 counter
 *      * 24-segment motorsport phase progress rail (x=24..456, y=86..102)
 *      * Giant centered MP_FONT_DISP_80 tabular countdown flanked by machined
 *        telemetry ticks + animated intensity pulse ring behind timer
 *      * 8-Round Pit-Board Lap Bar (01..08) lighting #FF4C01 & pulsing active round
 *      * Flat inline mechanical keycaps: Reset | Start/Pause (BOOT) | Skip
 *  - Tab 1 (力量组数 / Sets — Mechanical Split-Flap Set Counter & Rest Chrono):
 *      * 10-exercise selector strip (chevrons + swipe)
 *      * Giant SET 01 / 04 mechanical split-flap plates with 3D leaf-fold animation
 *      * Segmented rest countdown bar (tappable rest presets) + direct +1 Set & Start Rest
 *  - Slim flat bottom tab line: 间歇 HIIT | 力量组数.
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
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ── Geometry & Math Constants (Pure float, zero double) ─────────────────── */
#define WK_TWO_PI_F        6.28318531f
#define WK_HALF_PI_F       1.57079633f
#define WK_FLIP_DUR_MS     210u

#define WK_HDR_LINE_Y      48
#define WK_ACT_LINE_Y      354
#define WK_ACT_BTN_Y       366
#define WK_ACT_BTN_H       52

#define WK_FLAP_L_X        48
#define WK_FLAP_R_X        268
#define WK_FLAP_Y          110
#define WK_FLAP_W          164
#define WK_FLAP_H          132

/* ── Motorsport Pit-Board Pure OLED Palette ──────────────────────────────── */
#define WK_C_BG            MP_C_BG                    /* #000000 pure OLED */
#define WK_C_INK           MP_C_TEXT                  /* #FCFCFF primary ink */
#define WK_C_SEC           MP_C_TEXT_SEC              /* #91919B steel gray */
#define WK_C_TER           MP_C_TEXT_TER              /* #D6D6DE crisp silver */
#define WK_C_DIM           mp_rgb565(0x646872u)       /* quiet telemetry */
#define WK_C_HAIRLINE      mp_rgb565(0x22252Bu)       /* 1px OLED rule */
#define WK_C_HAIRLINE_SUB  mp_rgb565(0x1B1E23u)       /* subtle divider */
#define WK_C_SEG_OFF       mp_rgb565(0x1C1F26u)       /* unlit pit bar */
#define WK_C_TICK_DIM      mp_rgb565(0x323640u)       /* telemetry ticks */
#define WK_C_KEY_BG        mp_rgb565(0x13151Au)       /* matte flat keycap */
#define WK_C_KEY_BD        mp_rgb565(0x2E323Cu)       /* hairline key border */
#define WK_C_PRESS_BG      mp_rgb565(0x1B1E25u)       /* press flash */
#define WK_C_REST          mp_rgb565(0x00E676u)       /* vivid #00E676 REST */
#define WK_C_FLAP_TOP      mp_rgb565(0x16181Du)       /* upper matte flap */
#define WK_C_FLAP_BOT      mp_rgb565(0x101216u)       /* lower matte flap */
#define WK_C_FLAP_BD       mp_rgb565(0x2A2E38u)       /* flap housing rim */
#define WK_C_FLAP_HL       mp_rgb565(0x3B404Cu)       /* top bevel glint */

static const char *const k_ex_zh[10] = {
    "俯卧撑","深蹲","平板支撑","靠墙静蹲","卷腹","开合跳","弓步","臀桥","波比跳","引体向上"
};
static const char *const k_ex_en[10] = {
    "Push-ups","Squats","Plank(s)","WallSit","Crunches","Jacks","Lunges","Bridge","Burpees","Pull-ups"
};

static const uint16_t k_work_s[3] = {20u, 40u, 45u};
static const uint16_t k_rest_s[3] = {10u, 20u, 15u};
static const uint8_t  k_rest_presets[5] = {30u, 45u, 60u, 75u, 90u};

typedef struct {
    uint8_t tab;       /* 0=Interval HIIT, 1=Strength Sets */
    bool running;
    bool in_rest;
    bool finished;
    uint8_t preset;    /* 0=Tabata 20/10, 1=HIIT 40/20, 2=Core 45/15 */
    uint8_t round;     /* 1..8 */
    uint32_t rem_ms;
    int last_sec_cue;
    int ex_idx;        /* 0..9 */
    uint32_t rest_ms;
    uint32_t rest_total_ms;
    /* Mechanical split-flap turnover & pulse animation */
    uint8_t prev_set;
    uint16_t flip_ms;
    float pulse_phase;
    uint8_t press_id;  /* 1=reset, 2=start/pause, 3=skip, 4=+1 set, 5=rest */
    uint16_t press_ms;
} workout_state_t;

_Static_assert(sizeof(workout_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "workout_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ── Helpers ─────────────────────────────────────────────────────────────── */
static void load_preset(mp_ctx_t *ctx, workout_state_t *st, uint8_t p)
{
    st->preset = (uint8_t)(p % 3u);
    st->running = false;
    st->in_rest = false;
    st->finished = false;
    st->round = 1u;
    st->rem_ms = (uint32_t)k_work_s[st->preset] * 1000u;
    st->last_sec_cue = -1;
    if (ctx && ctx->store) {
        ctx->store->interval_work_s = k_work_s[st->preset];
        ctx->store->interval_rest_s = k_rest_s[st->preset];
        ctx->store->interval_rounds = 8u;
    }
}

static void advance_interval_phase(mp_ctx_t *ctx, workout_state_t *st, bool play_cue)
{
    if (!st) return;
    uint8_t pr = (uint8_t)(st->preset % 3u);
    if (!st->in_rest) {
        st->in_rest = true;
        st->rem_ms = (uint32_t)k_rest_s[pr] * 1000u;
        if (play_cue && ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        }
    } else if (st->round < 8u) {
        st->in_rest = false;
        st->round++;
        st->rem_ms = (uint32_t)k_work_s[pr] * 1000u;
        if (play_cue && ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_BEAT_ACCENT);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
        }
    } else {
        st->running = false;
        st->in_rest = false;
        st->finished = true;
        st->rem_ms = 0u;
        if (ctx && ctx->store) {
            if (ctx->store->workout_7d[6] < 65535u) ctx->store->workout_7d[6]++;
        }
        if (ctx && ctx->request_save) ctx->request_save(ctx);
        if (play_cue && ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_ALERT);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_ALERT);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Workout complete!" : "本轮训练完成");
        }
    }
    st->last_sec_cue = -1;
}

static void complete_set(mp_ctx_t *ctx, workout_state_t *st)
{
    if (!ctx || !st || !ctx->store) return;
    st->ex_idx = mp_clampi(st->ex_idx, 0, 9);
    mp_workout_ex_t *ex = &ctx->store->workout[st->ex_idx];
    uint8_t target_sets = (ex->sets > 0u) ? ex->sets : 4u;
    st->prev_set = ex->done_today;
    st->flip_ms = 1u;
    if (ex->done_today < target_sets) {
        ex->done_today++;
        st->rest_total_ms = (uint32_t)(ex->rest_sec > 0u ? ex->rest_sec : 60u) * 1000u;
        st->rest_ms = st->rest_total_ms;
        if (ctx->store->workout_7d[6] < 65535u) ctx->store->workout_7d[6]++;
        mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        if (ex->done_today >= target_sets && ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "All sets done!" : "本轮训练完成");
        }
    } else {
        ex->done_today = 0u;
        st->rest_ms = 0u;
        st->rest_total_ms = 0u;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        mp_audio_note(ctx->audio, MP_WAVE_CLICK, 960.0f, 340.0f, 16u, 0.14f);
    }
    if (ctx->request_save) ctx->request_save(ctx);
}

/* Fixed-pitch tabular MP_FONT_DISP_80 MM:SS renderer (zero horizontal jitter) */
static void wk_draw_disp80_mmss(mp_canvas_t *fb, int cx, int cy,
                                uint32_t mm, uint32_t ss,
                                uint16_t ink, uint16_t colon_col, uint8_t colon_a)
{
    if (mm > 99u) mm = 99u;
    if (ss > 59u) ss = 59u;

    const int cell_w = 62;
    const int colon_w = 16;
    const int total_w = cell_w * 4 + colon_w; /* 264px */
    const int x0 = cx - total_w / 2;
    const int draw_y = cy - 44;

    char d[4][2] = {
        {(char)('0' + (mm / 10u)), '\0'},
        {(char)('0' + (mm % 10u)), '\0'},
        {(char)('0' + (ss / 10u)), '\0'},
        {(char)('0' + (ss % 10u)), '\0'},
    };
    const int xs[4] = {
        x0,
        x0 + cell_w,
        x0 + cell_w * 2 + colon_w,
        x0 + cell_w * 3 + colon_w,
    };
    for (int i = 0; i < 4; ++i) {
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, xs[i], draw_y, cell_w,
                             MP_ALIGN_CENTER, d[i], ink, 255u);
    }

    const float col_x = (float)(x0 + cell_w * 2 + colon_w / 2);
    mp_gfx_fill_circle(fb, col_x, (float)(cy - 13), 4.0f, colon_col, colon_a);
    mp_gfx_fill_circle(fb, col_x, (float)(cy + 13), 4.0f, colon_col, colon_a);
}

static void wk_draw_keycap(mp_canvas_t *fb, int x, int y, int w, int h,
                           const char *label, bool accent_fill,
                           uint16_t accent_col, bool accent_border, bool pressed)
{
    uint16_t bg = accent_fill ? accent_col : (pressed ? WK_C_PRESS_BG : WK_C_KEY_BG);
    uint16_t bd = accent_fill ? accent_col : (accent_border ? accent_col : WK_C_KEY_BD);
    uint16_t fg = accent_fill ? MP_C_WHITE : (accent_border ? accent_col : WK_C_TER);

    mp_gfx_fill_round_rect(fb, x, y, w, h, 6, bg);
    if (!accent_fill) {
        mp_gfx_stroke_round_rect(fb, x, y, w, h, 6, 1, bd, 255u);
    } else if (pressed) {
        mp_gfx_fill_round_rect_a(fb, x, y, w, h, 6, MP_C_WHITE, 36u);
    }
    if (label) {
        int lh = mp_font_line_height(MP_FONT_BODY);
        mp_font_draw_aligned(fb, MP_FONT_BODY, x, y + (h - lh) / 2, w,
                             MP_ALIGN_CENTER, label, fg, 255u);
    }
}

/* Mechanical Braun Split-Flap Plate for Tab 1 Strength Sets */
static void wk_draw_split_flap(mp_canvas_t *fb, int x, int y, int w, int h,
                               const char *top_tag, uint16_t tag_col,
                               uint8_t prev_val, uint8_t cur_val,
                               uint16_t flip_ms, bool right_mark, uint16_t mark_col)
{
    const int hinge_y = y + h / 2;
    const int half_h = h / 2;

    mp_gfx_fill_round_rect(fb, x, y, w, h, 10, WK_C_FLAP_BOT);
    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, x, y, w, half_h);
    mp_gfx_fill_round_rect(fb, x, y, w, h, 10, WK_C_FLAP_TOP);
    fb->clip = saved;

    mp_gfx_stroke_round_rect(fb, x, y, w, h, 10, 1, WK_C_FLAP_BD, 255u);
    mp_gfx_hline(fb, x + 10, y + 1, w - 20, WK_C_FLAP_HL, 130u);

    if (top_tag) {
        mp_font_draw_aligned(fb, MP_FONT_SM, x, y + 7, w, MP_ALIGN_CENTER,
                             top_tag, tag_col, 255u);
    }

    char cur_s[32];
    char prev_s[32];
    snprintf(cur_s, sizeof(cur_s), "%02u", (unsigned)cur_val);
    snprintf(prev_s, sizeof(prev_s), "%02u", (unsigned)prev_val);

    const int draw_y = hinge_y - 36;
    uint16_t ink_top = WK_C_INK;
    uint16_t ink_bot = mp_rgb565(0xE2E5ECu);

    if (flip_ms == 0u || flip_ms >= WK_FLIP_DUR_MS) {
        mp_canvas_set_clip(fb, x + 4, y + 26, w - 8, hinge_y - (y + 26));
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_top, 255u);
        mp_canvas_set_clip(fb, x + 4, hinge_y, w - 8, (y + h - 8) - hinge_y);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_bot, 255u);
        fb->clip = saved;
    } else {
        float t = (float)flip_ms / (float)WK_FLIP_DUR_MS;
        mp_canvas_set_clip(fb, x + 4, y + 26, w - 8, hinge_y - (y + 26));
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_top, 215u);
        mp_canvas_set_clip(fb, x + 4, hinge_y, w - 8, (y + h - 8) - hinge_y);
        mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, prev_s, ink_bot, 215u);
        fb->clip = saved;

        if (t < 0.5f) {
            float u = t * 2.0f;
            int fh = mp_ifloorf((float)(half_h - 28) * mp_cosf(u * WK_HALF_PI_F));
            if (fh > 2) {
                mp_gfx_fill_rect(fb, x + 2, hinge_y - fh, w - 4, fh, WK_C_FLAP_TOP);
                mp_canvas_set_clip(fb, x + 4, hinge_y - fh, w - 8, fh);
                uint8_t a = (uint8_t)mp_clampi(255 - (int)(u * 110.0f), 100, 255);
                mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, prev_s, ink_top, a);
                fb->clip = saved;
                mp_gfx_hline(fb, x + 2, hinge_y - fh, w - 4, WK_C_FLAP_HL, 160u);
            }
        } else {
            float u = (t - 0.5f) * 2.0f;
            int fh = mp_ifloorf((float)(half_h - 20) * mp_sinf(u * WK_HALF_PI_F));
            if (fh > 2) {
                mp_gfx_fill_rect(fb, x + 2, hinge_y, w - 4, fh, WK_C_FLAP_BOT);
                mp_canvas_set_clip(fb, x + 4, hinge_y, w - 8, fh);
                uint8_t a = (uint8_t)mp_clampi(145 + (int)(u * 110.0f), 120, 255);
                mp_font_draw_aligned(fb, MP_FONT_DISP_80, x, draw_y, w, MP_ALIGN_CENTER, cur_s, ink_bot, a);
                fb->clip = saved;
                mp_gfx_hline(fb, x + 2, hinge_y + fh - 1, w - 4, WK_C_FLAP_HL, 150u);
            }
        }
    }

    /* Crisp 2px fold hinge crease + machined axle cutouts */
    mp_gfx_fill_rect(fb, x + 1, hinge_y - 1, w - 2, 2, WK_C_BG);
    mp_gfx_hline(fb, x + 2, hinge_y + 1, w - 4, WK_C_FLAP_HL, 130u);
    mp_gfx_fill_rect(fb, x + 2, hinge_y - 6, 4, 12, WK_C_BG);
    mp_gfx_fill_rect(fb, x + w - 6, hinge_y - 6, 4, 12, WK_C_BG);
    mp_gfx_fill_rect(fb, x + 3, hinge_y - 4, 2, 8, WK_C_FLAP_BD);
    mp_gfx_fill_rect(fb, x + w - 5, hinge_y - 4, 2, 8, WK_C_FLAP_BD);

    if (right_mark) {
        mp_gfx_fill_round_rect(fb, x + w + 4, hinge_y - 2, 8, 4, 1, mark_col);
    }
}

/* ── Lifecycle ───────────────────────────────────────────────────────────── */
static void wk_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    workout_state_t *st = (workout_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    uint8_t start_tab = (tab <= 1u) ? tab : 0u;
    if (ctx && tab == 0u && ctx->initial_tab <= 1u) {
        start_tab = ctx->initial_tab;
    }
    st->tab = start_tab;
    /* Start pulse mid-wave so Frame 1 feels visibly charged with athletic energy */
    st->pulse_phase = 1.1f;

    uint8_t saved_preset = 0u;
    if (ctx && ctx->store) {
        for (uint8_t i = 0u; i < 3u; ++i) {
            if (ctx->store->interval_work_s == k_work_s[i] &&
                ctx->store->interval_rest_s == k_rest_s[i]) {
                saved_preset = i;
                break;
            }
        }
    }
    load_preset(ctx, st, saved_preset);
}

static void wk_exit(mp_ctx_t *ctx, void *state)
{
    workout_state_t *st = (workout_state_t *)state;
    if (st) {
        st->running = false;
        st->rest_ms = 0u;
        st->rest_total_ms = 0u;
        st->press_id = 0u;
        st->press_ms = 0u;
        st->flip_ms = 0u;
        st->last_sec_cue = -1;
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void wk_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    workout_state_t *st = (workout_state_t *)state;
    if (!st) return;
    if (dt_ms > 200u) dt_ms = 200u;

    if (st->press_ms > 0u) {
        st->press_ms = (dt_ms >= st->press_ms) ? 0u : (uint16_t)(st->press_ms - dt_ms);
        if (st->press_ms == 0u) st->press_id = 0u;
    }
    if (st->flip_ms > 0u) {
        uint32_t nxt = (uint32_t)st->flip_ms + dt_ms;
        st->flip_ms = (nxt >= WK_FLIP_DUR_MS) ? 0u : (uint16_t)nxt;
    }

    float dt_s = (float)dt_ms * 0.001f;
    if (dt_s > 0.05f) dt_s = 0.05f;
    float rate = st->running ? (st->in_rest ? 2.6f : 5.4f) : 2.1f;
    st->pulse_phase += dt_s * rate;
    if (st->pulse_phase >= WK_TWO_PI_F) st->pulse_phase -= WK_TWO_PI_F;

    if (st->running) {
        if (dt_ms >= st->rem_ms) {
            advance_interval_phase(ctx, st, true);
        } else {
            st->rem_ms -= dt_ms;
            int sec = (int)((st->rem_ms + 999u) / 1000u);
            if (sec <= 3 && sec > 0 && sec != st->last_sec_cue) {
                st->last_sec_cue = sec;
                if (ctx) {
                    mp_audio_sfx(ctx->audio, MP_SFX_BEAT_NORMAL);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
        }
    }

    if (st->rest_ms > 0u) {
        if (dt_ms >= st->rest_ms) {
            st->rest_ms = 0u;
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
        } else {
            st->rest_ms -= dt_ms;
        }
    }
}

static void wk_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    workout_state_t *st = (workout_state_t *)state;
    if (!ctx || !st || !ev) return;
    st->ex_idx = mp_clampi(st->ex_idx, 0, 9);

    /* Physical BOOT action key */
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            if (st->finished || st->rem_ms == 0u) load_preset(ctx, st, st->preset);
            st->running = !st->running;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        } else {
            complete_set(ctx, st);
        }
        return;
    }

    /* Swipes and side keys follow the same order on both pages. */
    bool next = ev->type == MP_INP_INTERACT_RIGHT || ev->type == MP_INP_SWIPE_LEFT;
    if (next || ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        int dir = next ? 1 : 2;
        if (st->tab == 0u) {
            if (st->running) {
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Pause timer to switch" : "请先暂停");
            } else {
                load_preset(ctx, st, (uint8_t)((st->preset + (uint8_t)dir) % 3u));
                if (ctx->request_save) ctx->request_save(ctx);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                mp_audio_note(ctx->audio, MP_WAVE_CLICK, 1180.0f, 380.0f, 14u, 0.12f);
            }
        } else {
            st->ex_idx = (st->ex_idx + (next ? 1 : 9)) % 10;
            st->flip_ms = 0u;
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Top-right preset cycle in Tab 0 (20s/10s -> 40s/20s -> 45s/15s) */
    if (ev->x >= 270 && ev->y < 54 && st->tab == 0u) {
        load_preset(ctx, st, (uint8_t)(st->preset + 1u));
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        mp_audio_note(ctx->audio, MP_WAVE_CLICK, 1180.0f, 380.0f, 14u, 0.12f);
        return;
    }

    int t = mp_compact_tab_at(ev->x, ev->y, 2);
    if (t >= 0) {
        if (st->tab != (uint8_t)t) {
            st->tab = (uint8_t)t;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (st->tab == 0u) {
        /* 8-Round Pit-Board tap when stopped lets user select starting round */
        if (!st->running && ev->y >= 282 && ev->y <= 336 && ev->x >= 28 && ev->x < 452) {
            int r_idx = (ev->x - 28) / 54;
            r_idx = mp_clampi(r_idx, 0, 7);
            st->round = (uint8_t)(r_idx + 1);
            st->in_rest = false;
            st->finished = false;
            st->rem_ms = (uint32_t)k_work_s[st->preset % 3u] * 1000u;
            st->last_sec_cue = -1;
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* Flat inline action row (y=356..424): Reset | Start/Pause | Skip */
        if (ev->y >= WK_ACT_LINE_Y && ev->y < MP_COMPACT_TAB_TOP) {
            if (ev->x >= 20 && ev->x < 138) {
                load_preset(ctx, st, st->preset);
                st->press_id = 1u;
                st->press_ms = 140u;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            } else if (ev->x >= 138 && ev->x < 342) {
                if (st->finished || st->rem_ms == 0u) load_preset(ctx, st, st->preset);
                st->running = !st->running;
                st->press_id = 2u;
                st->press_ms = 140u;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
            } else if (ev->x >= 342 && ev->x < 460) {
                if (st->finished) {
                    load_preset(ctx, st, st->preset);
                } else {
                    advance_interval_phase(ctx, st, false);
                }
                st->press_id = 3u;
                st->press_ms = 140u;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                mp_audio_note(ctx->audio, MP_WAVE_CLICK, 1080.0f, 400.0f, 14u, 0.12f);
            }
            return;
        }
    } else {
        /* Tab 1: Exercise selector chevrons (y=52..98) */
        if (ev->y >= 52 && ev->y < 100) {
            if (ev->x < 120) {
                st->ex_idx = (st->ex_idx + 9) % 10;
                st->flip_ms = 0u;
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            } else if (ev->x >= 360) {
                st->ex_idx = (st->ex_idx + 1) % 10;
                st->flip_ms = 0u;
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
        }

        /* Tapping left split-flap completes +1 set; tapping right flap cycles target sets 3..8 */
        if (mp_ui_hit_rect(ev->x, ev->y, WK_FLAP_L_X, WK_FLAP_Y, WK_FLAP_W, WK_FLAP_H)) {
            complete_set(ctx, st);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, WK_FLAP_R_X, WK_FLAP_Y, WK_FLAP_W, WK_FLAP_H) &&
            ctx->store) {
            mp_workout_ex_t *ex = &ctx->store->workout[st->ex_idx];
            uint8_t cur = (ex->sets > 0u) ? ex->sets : 4u;
            ex->sets = (cur >= 8u) ? 3u : (uint8_t)(cur + 1u);
            if (ex->done_today > ex->sets) ex->done_today = ex->sets;
            if (ctx->request_save) ctx->request_save(ctx);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* Tapping rest bar cycles rest duration 30/45/60/75/90s */
        if (ev->y >= 270 && ev->y <= 350 && ev->x >= 24 && ev->x < 456 && ctx->store) {
            mp_workout_ex_t *ex = &ctx->store->workout[st->ex_idx];
            int nxt = 2;
            for (int i = 0; i < 5; ++i) {
                if (ex->rest_sec == k_rest_presets[i]) { nxt = (i + 1) % 5; break; }
            }
            ex->rest_sec = k_rest_presets[nxt];
            if (st->rest_ms > 0u) {
                st->rest_total_ms = (uint32_t)ex->rest_sec * 1000u;
                st->rest_ms = st->rest_total_ms;
            }
            if (ctx->request_save) ctx->request_save(ctx);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }

        /* Flat direct-tap action row (y=356..424): +1 组 | 开始组间休 */
        if (ev->y >= WK_ACT_LINE_Y && ev->y < MP_COMPACT_TAB_TOP) {
            if (ev->x >= 20 && ev->x < 240) {
                complete_set(ctx, st);
                st->press_id = 4u;
                st->press_ms = 140u;
            } else if (ev->x >= 240 && ev->x < 460 && ctx->store) {
                const mp_workout_ex_t *ex = &ctx->store->workout[st->ex_idx];
                if (st->rest_ms > 0u) {
                    st->rest_ms = 0u;
                    mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                } else {
                    uint16_t rs = (ex->rest_sec > 0u) ? ex->rest_sec : 60u;
                    st->rest_total_ms = (uint32_t)rs * 1000u;
                    st->rest_ms = st->rest_total_ms;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
                }
                st->press_id = 5u;
                st->press_ms = 140u;
            }
        }
    }
}

/* ── Tab 0 Render: Motorsport Pit-Board Interval Chronograph ─────────────── */
static void wk_render_hiit(const workout_state_t *st, mp_canvas_t *fb, bool en)
{
    uint8_t pr = (uint8_t)(st->preset % 3u);
    uint16_t work_s = k_work_s[pr];
    uint16_t rest_s = k_rest_s[pr];
    uint32_t phase_total_ms = (uint32_t)(st->in_rest ? rest_s : work_s) * 1000u;
    if (phase_total_ms == 0u) phase_total_ms = 20000u;

    uint16_t phase_col = (st->in_rest || st->finished) ? WK_C_REST : MP_C_ORANGE;
    float pulse = 0.5f + 0.5f * mp_sinf(st->pulse_phase);

    /* 1. Full-Width Crisp Phase Banner Stripe (y=55..79) */
    uint8_t strip_a = st->running ? (uint8_t)(28.0f + pulse * 16.0f) : 24u;
    mp_gfx_fill_rect_a(fb, 24, 55, 432, 24, phase_col, strip_a);
    mp_gfx_fill_rect(fb, 24, 55, 4, 24, phase_col);

    const char *banner_lbl;
    if (st->finished) {
        banner_lbl = en ? "SESSION COMPLETE · FINISH" : "训练完成  FINISH";
    } else if (st->in_rest) {
        banner_lbl = en ? "RECOVERY · REST" : "恢复休息  REST";
    } else {
        banner_lbl = en ? "HIGH INTENSITY · WORK" : "高强度训练  WORK";
    }
    mp_font_draw(fb, MP_FONT_SM, 36, 56, banner_lbl, phase_col, 255u);

    char rnd_s[32];
    snprintf(rnd_s, sizeof(rnd_s), "%02u / 08", (unsigned)st->round);
    mp_font_draw_aligned(fb, MP_FONT_SM, 330, 56, 118, MP_ALIGN_RIGHT, rnd_s, WK_C_INK, 255u);

    /* 2. Commanding Full-Width 24-Segment Phase Progress Rail (x=24..456, y=86..102) */
    mp_gfx_hline(fb, 24, 85, 432, WK_C_HAIRLINE, 220u);
    mp_gfx_hline(fb, 24, 103, 432, WK_C_HAIRLINE, 220u);
    float frac = st->finished ? 0.0f
        : mp_clampf((float)st->rem_ms / (float)phase_total_ms, 0.0f, 1.0f);
    int lit_segs = st->finished ? 0 : mp_clampi((int)(frac * 24.0f + 0.999f), 0, 24);
    for (int i = 0; i < 24; ++i) {
        int sx = 26 + i * 18;
        bool lit = (i < lit_segs);
        bool edge = (lit && i == lit_segs - 1 && st->running);
        uint16_t scol = lit ? phase_col : WK_C_SEG_OFF;
        if (edge) {
            scol = mp_lerp_rgb(st->in_rest ? 0x00E676u : MP_RGB_ORANGE, 0xFFFFFFu,
                               (uint8_t)(pulse * 120.0f));
        }
        mp_gfx_fill_round_rect(fb, sx, 87, 14, 14, 2, scol);
    }

    /* 3. Hero Center Countdown Arena + Animated Intensity Pulse Ring + Telemetry Ticks */
    const float cx = 240.0f;
    const float cy = 192.0f;

    /* Subtle concentric intensity rings behind giant timer (alive on Frame 1!) */
    mp_gfx_stroke_circle(fb, cx, cy, 80.0f, 1.0f, WK_C_HAIRLINE, 220u);
    float p_rad = 68.0f + pulse * (st->running ? 14.0f : 9.0f);
    uint8_t p_alpha = (uint8_t)(st->running ? (28.0f + (1.0f - pulse) * 44.0f)
                                            : (22.0f + (1.0f - pulse) * 24.0f));
    mp_gfx_stroke_circle(fb, cx, cy, p_rad, 3.0f, phase_col, p_alpha);
    mp_gfx_stroke_circle(fb, cx, cy, 56.0f + pulse * 6.0f, 1.2f, phase_col,
                         (uint8_t)(p_alpha / 2u));

    /* Flanking machined telemetry tick scales (x=28..72 and x=408..452) */
    char w_tag[32];
    char r_tag[32];
    snprintf(w_tag, sizeof(w_tag), "WORK %us", (unsigned)work_s);
    snprintf(r_tag, sizeof(r_tag), "REST %us", (unsigned)rest_s);
    mp_font_draw(fb, MP_FONT_SM, 26, 118, w_tag, !st->in_rest ? MP_C_ORANGE : WK_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 344, 118, 110, MP_ALIGN_RIGHT, r_tag,
                         st->in_rest ? WK_C_REST : WK_C_DIM, 255u);

    mp_gfx_vline(fb, 30, 144, 96, WK_C_HAIRLINE, 220u);
    mp_gfx_vline(fb, 450, 144, 96, WK_C_HAIRLINE, 220u);
    for (int i = 0; i < 11; ++i) {
        int ty = 144 + (i * 96) / 10;
        bool mid = (i == 5);
        bool maj = (i == 0 || i == 5 || i == 10);
        int len = mid ? 22 : (maj ? 14 : 8);
        uint16_t lc = mid ? phase_col : (maj ? WK_C_SEC : WK_C_TICK_DIM);
        mp_gfx_fill_rect(fb, 32, ty, len, mid ? 2 : 1, lc);
        mp_gfx_fill_rect(fb, 448 - len, ty, len, mid ? 2 : 1, lc);
    }

    /* Giant centered MP_FONT_DISP_80 tabular countdown (00:20) */
    uint32_t rem_s = (st->rem_ms + 999u) / 1000u;
    bool final3 = st->running && rem_s <= 3u && rem_s > 0u;
    uint16_t num_col = final3 ? phase_col : WK_C_INK;
    uint8_t col_a = st->running ? (uint8_t)(165.0f + pulse * 90.0f) : 235u;
    wk_draw_disp80_mmss(fb, (int)cx, (int)cy, rem_s / 60u, rem_s % 60u,
                        num_col, phase_col, col_a);

    /* Athletic micro status below numerals */
    const char *sub_s;
    if (st->finished) {
        sub_s = en ? "ALL 8 ROUNDS COMPLETE" : "8 轮训练全部完成";
    } else if (!st->running) {
        bool at_start = (st->round == 1u && !st->in_rest &&
                         st->rem_ms == (uint32_t)work_s * 1000u);
        sub_s = at_start ? (en ? "READY · PRESS BOOT" : "准备就绪 · 按 BOOT 开始")
                         : (en ? "PAUSED · PRESS BOOT" : "已暂停 · 按 BOOT 继续");
    } else if (st->in_rest) {
        sub_s = en ? "RECOVER · NEXT ROUND" : "调整呼吸 · 准备下轮";
    } else {
        sub_s = en ? "PUSH HARD · KEEP PACE" : "全力输出 · 保持节奏";
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 80, 244, 320, MP_ALIGN_CENTER,
                         sub_s, st->running ? phase_col : WK_C_SEC, 255u);

    /* 4. 8-Round Pit-Board Lap Bar (x=28..452, y=288..328) */
    mp_gfx_hline(fb, 28, 276, 424, WK_C_HAIRLINE_SUB, 220u);
    for (int i = 0; i < 8; ++i) {
        int bx = 28 + i * 54;
        int by = 288;
        int bw = 46;
        int bh = 40;
        int rnum = i + 1;
        bool done = st->finished || (rnum < (int)st->round);
        bool active = (!st->finished && rnum == (int)st->round);

        if (done) {
            mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 4, MP_C_ORANGE);
            mp_gfx_hline(fb, bx + 4, by + 1, bw - 8, MP_C_WHITE, 90u);
        } else if (active) {
            uint8_t fill_a = (uint8_t)(28.0f + pulse * (st->running ? 46.0f : 22.0f));
            mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 4, WK_C_KEY_BG);
            mp_gfx_fill_round_rect_a(fb, bx, by, bw, bh, 4, phase_col, fill_a);
            mp_gfx_stroke_round_rect(fb, bx, by, bw, bh, 4, 2, phase_col, 255u);
            /* Bottom active progress bar inside active round block (only while advancing) */
            int prog_w = (int)((1.0f - frac) * (float)(bw - 8) + 0.5f);
            if (prog_w > 2) {
                mp_gfx_fill_rect(fb, bx + 4, by + bh - 5, mp_clampi(prog_w, 3, bw - 8), 3, phase_col);
            }
        } else {
            mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 4, WK_C_KEY_BG);
            mp_gfx_stroke_round_rect(fb, bx, by, bw, bh, 4, 1, WK_C_KEY_BD, 220u);
        }

        char nb[32];
        snprintf(nb, sizeof(nb), "%02d", rnum);
        uint16_t nc = done ? MP_C_WHITE : (active ? WK_C_INK : WK_C_DIM);
        int lh = mp_font_line_height(MP_FONT_BODY);
        mp_font_draw_aligned(fb, MP_FONT_BODY, bx, by + (bh - lh) / 2 - (active ? 2 : 0),
                             bw, MP_ALIGN_CENTER, nb, nc, 255u);
    }

    /* 5. Flat Inline Action Controls (y=356..420, 1px top hairline) */
    mp_gfx_hline(fb, 24, WK_ACT_LINE_Y, 432, WK_C_HAIRLINE, 255u);
    wk_draw_keycap(fb, 28, WK_ACT_BTN_Y, 104, WK_ACT_BTN_H,
                   en ? "Reset" : "复位", false, MP_C_ORANGE, false, st->press_id == 1u);

    const char *mid_lbl = st->running
        ? (en ? "Pause" : "暂停")
        : (st->finished ? (en ? "Restart" : "重新开始") : (en ? "Start" : "开始训练"));
    wk_draw_keycap(fb, 144, WK_ACT_BTN_Y, 192, WK_ACT_BTN_H,
                   mid_lbl, !st->running, phase_col, st->running, st->press_id == 2u);

    wk_draw_keycap(fb, 348, WK_ACT_BTN_Y, 104, WK_ACT_BTN_H,
                   en ? "Skip" : "跳过", false, MP_C_ORANGE, false, st->press_id == 3u);
}

/* ── Tab 1 Render: Strength Sets Split-Flap Counter & Rest Chronograph ───── */
static void wk_render_sets(const mp_ctx_t *ctx, const workout_state_t *st, mp_canvas_t *fb, bool en)
{
    int ex_i = mp_clampi(st->ex_idx, 0, 9);
    mp_workout_ex_t fallback = {0};
    fallback.sets = 4u;
    fallback.reps = 15u;
    fallback.rest_sec = 60u;
    const mp_workout_ex_t *ex = (ctx && ctx->store) ? &ctx->store->workout[ex_i] : &fallback;
    uint8_t target_sets = (ex->sets > 0u) ? ex->sets : 4u;
    bool all_done = (ex->done_today >= target_sets);
    bool resting = (st->rest_ms > 0u);

    /* 1. Exercise Selector Strip (y=54..96, hairline at y=98) */
    mp_icon_chevron_left(fb, 38, 74, 18, WK_C_SEC);
    mp_icon_chevron_right(fb, 442, 74, 18, WK_C_SEC);

    char ex_hdr[48];
    bool is_sec_ex = (ex_i == 2 || ex_i == 3);
    snprintf(ex_hdr, sizeof(ex_hdr), "%s · %u%s",
             en ? k_ex_en[ex_i] : k_ex_zh[ex_i],
             (unsigned)ex->reps,
             is_sec_ex ? (en ? "s" : "秒") : (en ? " reps" : "次"));
    mp_font_draw_aligned(fb, MP_FONT_BODY, 64, 59, 352, MP_ALIGN_CENTER,
                         ex_hdr, WK_C_INK, 255u);
    mp_gfx_hline(fb, 24, 98, 432, WK_C_HAIRLINE, 255u);

    /* 2. Giant SET 01 / 05 Mechanical Split-Flap Counter (y=110..242) */
    wk_draw_split_flap(fb, WK_FLAP_L_X, WK_FLAP_Y, WK_FLAP_W, WK_FLAP_H,
                       "SET", all_done ? WK_C_REST : MP_C_ORANGE,
                       st->prev_set, ex->done_today, st->flip_ms,
                       true, all_done ? WK_C_REST : MP_C_ORANGE);

    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 212, 148, 56, MP_ALIGN_CENTER,
                         "/", WK_C_DIM, 255u);

    wk_draw_split_flap(fb, WK_FLAP_R_X, WK_FLAP_Y, WK_FLAP_W, WK_FLAP_H,
                       en ? "TARGET" : "目标组数", WK_C_SEC,
                       target_sets, target_sets, 0u,
                       false, WK_C_DIM);

    /* Segmented per-set completion bar beneath split-flap (y=252..258) */
    {
        int gap = 6;
        int total_w = 384;
        int n = (int)target_sets;
        if (n < 1) n = 1;
        if (n > 8) n = 8;
        int bw = (total_w - (n - 1) * gap) / n;
        int bx0 = 240 - (n * bw + (n - 1) * gap) / 2;
        for (int i = 0; i < n; ++i) {
            bool done = (i < (int)ex->done_today);
            mp_gfx_fill_round_rect(fb, bx0 + i * (bw + gap), 252, bw, 6, 2,
                                   done ? (all_done ? WK_C_REST : MP_C_ORANGE) : WK_C_SEG_OFF);
        }
    }

    /* 3. Rest Countdown Bar (y=270..340) */
    mp_gfx_hline(fb, 24, 270, 432, WK_C_HAIRLINE, 255u);

    uint16_t rest_cfg_s = (ex->rest_sec > 0u) ? ex->rest_sec : 60u;
    uint32_t rest_rem_s = resting ? ((st->rest_ms + 999u) / 1000u) : (uint32_t)rest_cfg_s;

    mp_font_draw(fb, MP_FONT_SM, 28, 281,
                 resting ? (en ? "REST COUNTDOWN" : "组间休息倒计时")
                         : (en ? "REST TIMER · TAP BAR" : "组间休息设定"),
                 resting ? WK_C_REST : WK_C_SEC, 255u);

    char rest_val[32];
    if (rest_rem_s >= 60u) {
        snprintf(rest_val, sizeof(rest_val), "%02u:%02u",
                 (unsigned)(rest_rem_s / 60u), (unsigned)(rest_rem_s % 60u));
    } else {
        snprintf(rest_val, sizeof(rest_val), "%02us", (unsigned)rest_rem_s);
    }
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 280, 275, 172, MP_ALIGN_RIGHT,
                         rest_val, resting ? WK_C_REST : WK_C_INK, 255u);

    /* 20-segment Motorsport Rest Progress Bar (x=28..452, y=314..332) */
    float rest_frac = 1.0f;
    if (resting) {
        uint32_t tot = (st->rest_total_ms > 0u) ? st->rest_total_ms
                                                : ((uint32_t)rest_cfg_s * 1000u);
        rest_frac = (tot > 0u) ? mp_clampf((float)st->rest_ms / (float)tot, 0.0f, 1.0f) : 0.0f;
    }
    int lit_r = resting ? mp_clampi((int)(rest_frac * 20.0f + 0.999f), 0, 20) : 0;
    for (int i = 0; i < 20; ++i) {
        int sx = 28 + i * 21 + 2;
        uint16_t scol = resting ? ((i < lit_r) ? WK_C_REST : WK_C_SEG_OFF) : WK_C_SEG_OFF;
        mp_gfx_fill_round_rect(fb, sx, 314, 17, 16, 2, scol);
        if (!resting && i < (int)((rest_cfg_s * 20u) / 90u)) {
            mp_gfx_fill_rect(fb, sx + 2, 326, 13, 2, WK_C_DIM);
        }
    }

    /* 4. Direct-Tap Flat Action Controls (y=356..420): +1 组 | 开始组间休 */
    mp_gfx_hline(fb, 24, WK_ACT_LINE_Y, 432, WK_C_HAIRLINE, 255u);
    wk_draw_keycap(fb, 28, WK_ACT_BTN_Y, 206, WK_ACT_BTN_H,
                   all_done ? (en ? "Reset Sets" : "重置组数") : (en ? "+1 Set" : "+1 组"),
                   !all_done, MP_C_ORANGE, all_done, st->press_id == 4u);

    wk_draw_keycap(fb, 246, WK_ACT_BTN_Y, 206, WK_ACT_BTN_H,
                   resting ? (en ? "End Rest" : "结束休息") : (en ? "Start Rest" : "开始组间休"),
                   false, WK_C_REST, resting, st->press_id == 5u);
}

static void wk_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const workout_state_t *st = (const workout_state_t *)state;
    if (!ctx || !st || !fb) return;
    bool en = ctx->lang_en;

    mp_canvas_clear(fb, WK_C_BG);

    /* Slim Flat Top Row (y=12..44, hairline at y=48, ZERO gray pills) */
    mp_compact_header_left(fb, en ? "Workout" : "间歇训练", 270, WK_C_INK);

    char hdr_r[48];
    if (st->tab == 0u) {
        uint8_t pr = (uint8_t)(st->preset % 3u);
        snprintf(hdr_r, sizeof(hdr_r), en ? "%us/%us · 8R" : "%us/%us · 8轮",
                 (unsigned)k_work_s[pr], (unsigned)k_rest_s[pr]);
        int rw = mp_font_measure(MP_FONT_SM, hdr_r);
        mp_gfx_fill_circle(fb, (float)(446 - rw - 11), 28.0f, 3.2f, MP_C_ORANGE, 255u);
        mp_font_draw(fb, MP_FONT_SM, 446 - rw, 18, hdr_r, WK_C_TER, 255u);
    } else {
        uint16_t today_sets = ctx->store ? ctx->store->workout_7d[6] : 0u;
        snprintf(hdr_r, sizeof(hdr_r), en ? "TODAY %u" : "今日 %u 组", (unsigned)today_sets);
        mp_font_draw_aligned(fb, MP_FONT_SM, 270, 18, 176, MP_ALIGN_RIGHT,
                             hdr_r, today_sets > 0u ? MP_C_ORANGE : WK_C_SEC, 255u);
    }
    mp_gfx_hline(fb, 20, WK_HDR_LINE_Y, 440, WK_C_HAIRLINE, 255u);

    if (st->tab == 0u) {
        wk_render_hiit(st, fb, en);
    } else {
        wk_render_sets(ctx, st, fb, en);
    }

    const char *tabs[] = {en ? "HIIT" : "间歇 HIIT", en ? "Sets" : "力量组数"};
    mp_compact_tabs(fb, tabs, 2, st->tab);
}

static void save_session(void *dst, const void *state)
{
    workout_state_t *v = dst;
    memcpy(dst, state, sizeof(workout_state_t));
    v->running = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(workout_state_t));
}

const mp_app_desc_t mp_app_workout = {
    .id = MP_APP_WORKOUT,
    .slug = "workout",
    .name_zh = "健身",
    .name_en = "Workout",
    .icon = MP_ICO_WORKOUT,
    .page = 2,
    .slot = 3,
    .flags = MP_APP_FLAG_KEEP_AWAKE,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(workout_state_t),
    .on_enter = wk_enter,
    .on_exit = wk_exit,
    .on_input = wk_input,
    .on_tick = wk_tick,
    .on_render = wk_render,
};
