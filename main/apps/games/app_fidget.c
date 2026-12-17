// SPDX-License-Identifier: Apache-2.0
/**
 * Page 5 Slot 5: CNC Machined Titanium Haptic Tactile Toy Suite (解压玩具)
 *  - Pure #000000 OLED chassis, slim top row (y=12..44) & slim flat bottom
 *    5-tab hairline bar: 棘轮 | 泡泡 | 滚珠 | 开关 | 木鱼.
 *  - Tab 0 (棘轮): cx=240, cy=224, R=138 CNC-machined titanium knurled ratchet
 *    gear (24 sculpted teeth, anisotropic brushed radial metallic shading,
 *    spring-loaded #FF4C01 clicker pawl at 12 o'clock, DISP_48 click counter).
 *  - Tab 1 (泡泡): 4x4 glossy sculpted 3D dome silicone pop-it grid with real
 *    3D concave dimple inversion shading, swipe-to-pop & 一键复原.
 *  - Tab 2 (滚珠): Sleek recessed brushed-brass circular dual track responding
 *    to BMI270 tilt & touch nudge with polished 3D brass bearing ball.
 *  - Tab 3 (开关): Giant centerpiece machined aviation aluminum toggle switch
 *    with glowing green/orange pilot jewel LED & crisp metallic snap haptic.
 *  - Tab 4 (木鱼): Sculpted warm rosewood woodfish drum with animated mallet,
 *    floating 功德 +1 glowing amber calligraphy ripples, session-persisted
 *    total counter, MP_SFX_MOKUGYO & MP_HAPTIC_HEAVY (tap & BOOT both knock).
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *fg_psram_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void fg_psram_free(void *ptr)
{
    if (ptr) heap_caps_free(ptr);
}
#else
static void *fg_psram_alloc(size_t bytes)
{
    return malloc(bytes);
}
static void fg_psram_free(void *ptr)
{
    free(ptr);
}
#endif

/* -------------------------------------------------------------------------- */
/* CNC Titanium / Braun OLED True-Black Tokens (480x480 R60-safe)             */
/* -------------------------------------------------------------------------- */
#define FG_PI_F             3.14159265f
#define FG_TWO_PI_F         6.28318531f
#define FG_DEG2RAD          (FG_PI_F / 180.0f)
#define FG_RAD2DEG          (180.0f / FG_PI_F)

#define FG_C_INK            MP_C_TEXT                    /* #FCFCFF */
#define FG_C_SEC            MP_C_TEXT_SEC                /* #91919B */
#define FG_C_QUIET          mp_rgb565(0x636670u)         /* calm instrument grey */
#define FG_C_MUTED          mp_rgb565(0x464952u)         /* subtle micro-index */
#define FG_C_RULE           mp_rgb565(0x222428u)         /* 1px OLED hairline */
#define FG_C_AMBER          mp_rgb565(0xFDA711u)         /* glowing Zen amber */
#define FG_C_GOLD_DIM       mp_rgb565(0x8C745Cu)         /* warm rosewood ink */
#define FG_C_IVORY          mp_rgb565(0xF6E9D8u)         /* warm calligraphy ink */


/* Ratchet Gear Geometry (Tab 0) */
#define FG_GEAR_CX          240.0f
#define FG_GEAR_CY          224.0f
#define FG_GEAR_R_OUT       138.0f
#define FG_GEAR_R_BODY      122.0f

/* 4x4 Silicone Bubble Grid (Tab 1) */
#define FG_POP_COLS         4
#define FG_POP_ROWS         4
#define FG_POP_ALL_MASK     0xFFFFu
#define FG_POP_X0           126
#define FG_POP_Y0           110
#define FG_POP_PITCH        76
#define FG_POP_R            29.0f

/* Recessed Brass Circular Track (Tab 2) */
#define FG_TRK_CX           240.0f
#define FG_TRK_CY           234.0f
#define FG_TRK_R_OUT        152.0f
#define FG_TRK_R_RACE       136.0f
#define FG_TRK_R_WALL_OUT   88.0f
#define FG_TRK_R_WALL_IN    76.0f
#define FG_TRK_R_GOAL       24.0f
#define FG_BALL_R           13.0f

/* Woodfish Ripple / Popup Pool (Tab 4) */
#define FG_FISH_POOL        4

/* PSRAM Static 3D Surface Cache Dimensions (zero internal SRAM) */
#define FG_RATCHET_HALF     122   /* 122x122 half-res -> 244x244 titanium disc (29.8 KiB PSRAM) */
#define FG_BUBBLE_SZ        60    /* 60x60 RGB565 dome sprites x2 (14.4 KiB PSRAM) */
#define FG_BRASS_HALF       152   /* 152x152 half-res -> 304x304 brass dish (46.2 KiB PSRAM) */

#define FG_CACHE_TRY_RATCHET (1u << 0)
#define FG_CACHE_TRY_BUBBLE  (1u << 1)
#define FG_CACHE_TRY_BRASS   (1u << 2)

typedef struct {
    uint8_t tab;            /* 0=Ratchet, 1=Bubble, 2=BrassBall, 3=Switch, 4=Woodfish */

    /* Tab 0: CNC Titanium Ratchet Wheel */
    float dial_deg;
    float dial_vel;
    float last_drag_ang;
    bool dial_dragging;
    int last_detent;
    uint32_t ratchet_clicks;
    float pawl_deflect;     /* -1..+1 physical angular deflection */
    float pawl_vel;
    float pawl_dir;

    /* Tab 1: 4x4 Silicone Bubble Pop */
    uint32_t bubble_mask;   /* lower 16 bits: 1 = popped */
    float bubble_anim[16];  /* 1.0 -> 0.0 elastic pop spring */
    bool bubble_dragging;
    int16_t bubble_x, bubble_y;
    uint32_t dial_move_ms;

    /* Tab 2: Miniature Brass Pocket Ball */
    float bx;
    float by;
    float bvx;
    float bvy;
    int maze_wins;
    float goal_flash;
    bool ball_dragging;
    int16_t target_x, target_y;

    /* Tab 3: Heavy Aviation Toggle Switch */
    uint8_t switches;       /* bit 0 mirrors toggle_on */
    bool toggle_on;
    float toggle_pos;       /* -1.0 (OFF/down) .. +1.0 (ON/up) */
    float toggle_vel;
    uint32_t switch_flips;
    bool toggle_dragging;
    bool toggle_drag_flipped;
    int16_t toggle_drag_y0;

    /* Tab 4: Sculpted Zen Woodfish */
    uint32_t merit;
    float fish_bounce;      /* 1.0 -> 0.0 drum compression */
    float mallet_t;         /* 1.0 -> 0.0 mallet strike swing */
    float ripple_t[FG_FISH_POOL];
    float pop_t[FG_FISH_POOL];
    float pop_x[FG_FISH_POOL];
    uint8_t pop_cursor;

    /* Lazy PSRAM static 3D shaded surface caches (freed in fg_exit) */
    uint16_t *ratchet_cache;
    uint16_t *bubble_up_cache;
    uint16_t *bubble_dn_cache;
    uint16_t *brass_cache;
    uint8_t cache_tried;
} fidget_state_t;

_Static_assert(sizeof(fidget_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "fidget_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* Session-persistent woodfish merit total (mp_store_t has no woodfish_count field) */
static uint32_t s_woodfish_total = 0u;

/* -------------------------------------------------------------------------- */
/* Fast Pure-Float / Integer Color & Chrome Helpers (Zero Double)             */
/* -------------------------------------------------------------------------- */
static inline uint16_t fg_rgb565_clamped(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return mp_rgb565_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static int fg_popcount16(uint32_t mask)
{
    int c = 0;
    for (int i = 0; i < 16; ++i) {
        if ((mask & (1u << (unsigned)i)) != 0u) c++;
    }
    return c;
}

static void fg_draw_slim_header(mp_canvas_t *fb, const char *title,
                                const char *right_txt, uint16_t right_col)
{
    mp_compact_header(fb, title, right_txt, right_col);
    mp_gfx_hline(fb, 24, MP_COMPACT_HEADER_H, 432, FG_C_RULE, 255u);
}

static void fg_draw_bottom_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab)
{
    static const char *const zh[] = {"棘轮", "泡泡", "滚珠", "开关", "木鱼"};
    static const char *const en_labels[] = {"Dial", "Pop", "Ball", "Switch", "Fish"};
    mp_compact_tabs(fb, en ? en_labels : zh, 5, active_tab);
}

/* -------------------------------------------------------------------------- */
/* Toy Actions                                                                */
/* -------------------------------------------------------------------------- */
static void fg_trigger_ratchet_click(mp_ctx_t *ctx, fidget_state_t *st, int new_detent)
{
    int dir = (new_detent > st->last_detent) ? 1 : -1;
    st->last_detent = new_detent;
    st->ratchet_clicks++;
    st->pawl_dir = (float)dir;
    st->pawl_deflect = (float)dir * 1.0f;
    st->pawl_vel = (float)dir * 6.5f;
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void fg_pop_bubble_at(mp_ctx_t *ctx, fidget_state_t *st, int px, int py)
{
    for (int r = 0; r < FG_POP_ROWS; ++r) {
        for (int c = 0; c < FG_POP_COLS; ++c) {
            float cx = (float)(FG_POP_X0 + c * FG_POP_PITCH);
            float cy = (float)(FG_POP_Y0 + r * FG_POP_PITCH);
            float dx = (float)px - cx;
            float dy = (float)py - cy;
            if (dx * dx + dy * dy <= 34.0f * 34.0f) {
                int bit = r * FG_POP_COLS + c;
                uint32_t m = 1u << (unsigned)bit;
                if ((st->bubble_mask & m) == 0u) {
                    st->bubble_mask |= m;
                    st->bubble_anim[bit] = 1.0f;
                    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_POP);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    if ((st->bubble_mask & FG_POP_ALL_MASK) == FG_POP_ALL_MASK) {
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                    }
                }
                return;
            }
        }
    }
}

static void fg_reset_bubbles(mp_ctx_t *ctx, fidget_state_t *st)
{
    st->bubble_mask = 0u;
    for (int i = 0; i < 16; ++i) {
        st->bubble_anim[i] = 1.0f;
    }
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
}

static void fg_reset_ball(fidget_state_t *st)
{
    st->bx = FG_TRK_CX - 112.0f;
    st->by = FG_TRK_CY;
    st->bvx = 0.0f;
    st->bvy = -30.0f;
}

static void fg_flip_toggle(mp_ctx_t *ctx, fidget_state_t *st, bool new_on)
{
    if (st->toggle_on == new_on) return;
    st->toggle_on = new_on;
    st->switches = new_on ? 1u : 0u;
    st->switch_flips++;
    st->toggle_vel = new_on ? 14.0f : -14.0f;
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
    if (ctx && ctx->haptic) ctx->haptic(ctx, new_on ? MP_HAPTIC_HEAVY : MP_HAPTIC_CLICK);
}

static void fg_strike_woodfish(mp_ctx_t *ctx, fidget_state_t *st)
{
    s_woodfish_total++;
    st->merit = s_woodfish_total;
    st->fish_bounce = 1.0f;
    st->mallet_t = 1.0f;

    uint8_t idx = st->pop_cursor % FG_FISH_POOL;
    st->pop_cursor = (uint8_t)((st->pop_cursor + 1u) % FG_FISH_POOL);
    st->ripple_t[idx] = 1.0f;
    st->pop_t[idx] = 1.0f;
    /* Subtle organic horizontal offset for overlapping merit streams */
    static const float k_pop_ox[FG_FISH_POOL] = {0.0f, -26.0f, 24.0f, -12.0f};
    st->pop_x[idx] = 240.0f + k_pop_ox[idx];

    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_MOKUGYO);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
}

/* -------------------------------------------------------------------------- */
/* Lifecycle & Physics Tick                                                   */
/* -------------------------------------------------------------------------- */
static void fg_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)ctx;
    if (!state) return;
    fidget_state_t *st = (fidget_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->tab = (tab <= 4u) ? tab : 0u;
    st->pawl_dir = 1.0f;
    fg_reset_ball(st);
    st->toggle_on = false;
    st->switches = 0u;
    st->toggle_pos = -1.0f;
    st->toggle_vel = 0.0f;
    st->toggle_drag_flipped = false;
    st->merit = s_woodfish_total;
}

static void fg_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    fidget_state_t *st = (fidget_state_t *)state;
    if (!st) return;
    fg_psram_free(st->ratchet_cache);
    st->ratchet_cache = NULL;
    fg_psram_free(st->bubble_up_cache);
    st->bubble_up_cache = NULL;
    fg_psram_free(st->bubble_dn_cache);
    st->bubble_dn_cache = NULL;
    fg_psram_free(st->brass_cache);
    st->brass_cache = NULL;
    st->cache_tried = 0u;
}

static bool fg_ball_in_gate(float nx, float ny)
{
    /* Two 48-deg wide transfer gates at 12 o'clock (ny < 0) and 6 o'clock (ny > 0)
     * |nx| < sin(24 deg) ~= 0.407 -> generous clearance for r=13 ball! */
    return fabsf(nx) < 0.42f && fabsf(ny) > 0.88f;
}

static void fg_tick_brass_ball(mp_ctx_t *ctx, fidget_state_t *st, float dt)
{
    if (st->goal_flash > 0.0f) {
        st->goal_flash -= dt * 2.4f;
        if (st->goal_flash < 0.0f) st->goal_flash = 0.0f;
    }

    if (st->ball_dragging) {
        /* Keep tracking a stationary finger without bypassing wall collisions. */
        float t = mp_clampf(dt * 22.0f, 0.0f, 1.0f);
        st->bvx += (mp_clampf((st->target_x - st->bx) * 7.0f, -380.0f, 380.0f) - st->bvx) * t;
        st->bvy += (mp_clampf((st->target_y - st->by) * 7.0f, -380.0f, 380.0f) - st->bvy) * t;
    } else {
        bool has_imu = (ctx && ctx->sensors && ctx->sensors->imu_valid);
        float ax = has_imu ? (mp_clampf(ctx->sensors->ax_g, -4.0f, 4.0f) * 560.0f) : 0.0f;
        float ay = has_imu ? (-mp_clampf(ctx->sensors->ay_g, -4.0f, 4.0f) * 560.0f) : 0.0f;

        /* Subtle magnetic dimple pull inside center brass pocket */
        float cdx = FG_TRK_CX - st->bx;
        float cdy = FG_TRK_CY - st->by;
        float cdist = mp_sqrtf(cdx * cdx + cdy * cdy);
        if (cdist > 0.5f && cdist < 30.0f) {
            ax += (cdx / cdist) * 180.0f;
            ay += (cdy / cdist) * 180.0f;
        }

        float damp = 1.0f - mp_clampf(dt * 1.45f, 0.0f, 0.25f);
        st->bvx = mp_clampf((st->bvx + ax * dt) * damp, -420.0f, 420.0f);
        st->bvy = mp_clampf((st->bvy + ay * dt) * damp, -420.0f, 420.0f);
    }

    float prev_dx = st->bx - FG_TRK_CX;
    float prev_dy = st->by - FG_TRK_CY;
    float prev_r = mp_sqrtf(prev_dx * prev_dx + prev_dy * prev_dy);

    float nx_pos = st->bx + st->bvx * dt;
    float ny_pos = st->by + st->bvy * dt;
    float dx = nx_pos - FG_TRK_CX;
    float dy = ny_pos - FG_TRK_CY;
    float r = mp_sqrtf(dx * dx + dy * dy);
    bool hit = false;
    float impact_v = 0.0f;

    /* Outer circular brass wall collision */
    float r_max = FG_TRK_R_RACE - FG_BALL_R;
    if (r > r_max && r > 0.001f) {
        float ux = dx / r;
        float uy = dy / r;
        nx_pos = FG_TRK_CX + ux * r_max;
        ny_pos = FG_TRK_CY + uy * r_max;
        float vn = st->bvx * ux + st->bvy * uy;
        if (vn > 0.0f) {
            impact_v = vn;
            st->bvx -= 1.55f * vn * ux;
            st->bvy -= 1.55f * vn * uy;
            hit = true;
        }
        dx = nx_pos - FG_TRK_CX;
        dy = ny_pos - FG_TRK_CY;
        r = r_max;
    }

    /* Concentric inner brass baffle ring (r in [76..88], open at 12 & 6 o'clock gates) */
    if (r > 0.001f) {
        float ux = dx / r;
        float uy = dy / r;
        float r_in_lim = FG_TRK_R_WALL_IN - FG_BALL_R;   /* 63.0 */
        float r_out_lim = FG_TRK_R_WALL_OUT + FG_BALL_R; /* 101.0 */
        if (r > r_in_lim && r < r_out_lim && !fg_ball_in_gate(ux, uy)) {
            float mid = (FG_TRK_R_WALL_IN + FG_TRK_R_WALL_OUT) * 0.5f;
            if (prev_r >= mid) {
                nx_pos = FG_TRK_CX + ux * r_out_lim;
                ny_pos = FG_TRK_CY + uy * r_out_lim;
                float vn = st->bvx * ux + st->bvy * uy;
                if (vn < 0.0f) {
                    impact_v = -vn;
                    st->bvx -= 1.55f * vn * ux;
                    st->bvy -= 1.55f * vn * uy;
                    hit = true;
                }
            } else {
                nx_pos = FG_TRK_CX + ux * r_in_lim;
                ny_pos = FG_TRK_CY + uy * r_in_lim;
                float vn = st->bvx * ux + st->bvy * uy;
                if (vn > 0.0f) {
                    impact_v = vn;
                    st->bvx -= 1.55f * vn * ux;
                    st->bvy -= 1.55f * vn * uy;
                    hit = true;
                }
            }
        }
    }

    st->bx = nx_pos;
    st->by = ny_pos;

    if (hit && impact_v > 55.0f) {
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }

    /* Center goal pocket check */
    float gdx = st->bx - FG_TRK_CX;
    float gdy = st->by - FG_TRK_CY;
    if (gdx * gdx + gdy * gdy < 15.0f * 15.0f) {
        st->maze_wins++;
        st->goal_flash = 1.0f;
        fg_reset_ball(st);
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    }
}

static void fg_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    fidget_state_t *st = (fidget_state_t *)state;
    if (!ctx || !st) return;
    float dt = mp_clampf((float)dt_ms * 0.001f, 0.001f, 0.05f);

    /* Tab 0: Ratchet rotational momentum + detent snapping + pawl spring */
    if (st->tab == 0u) {
        if (!st->dial_dragging) {
            if (fabsf(st->dial_vel) > 3.0f) {
                st->dial_deg += st->dial_vel * dt;
                float fric = 1.0f - mp_clampf(dt * 2.6f, 0.0f, 0.35f);
                st->dial_vel *= fric;
                int det = mp_ifloorf(st->dial_deg / 15.0f);
                if (det != st->last_detent) {
                    fg_trigger_ratchet_click(ctx, st, det);
                }
            } else {
                /* Magnetic tooth valley settling */
                st->dial_vel = 0.0f;
                float target = (float)mp_ifloorf((st->dial_deg + 7.5f) / 15.0f) * 15.0f;
                st->dial_deg += (target - st->dial_deg) * mp_clampf(dt * 14.0f, 0.0f, 1.0f);
            }
            while (st->dial_deg >= 360.0f) {
                st->dial_deg -= 360.0f;
                st->last_detent -= 24;
            }
            while (st->dial_deg < -360.0f) {
                st->dial_deg += 360.0f;
                st->last_detent += 24;
            }
        }
        /* Damped spring return on 12 o'clock orange clicker pawl */
        float k_spring = 260.0f;
        float k_damp = 19.0f;
        float acc = -k_spring * st->pawl_deflect - k_damp * st->pawl_vel;
        st->pawl_vel += acc * dt;
        st->pawl_deflect = mp_clampf(st->pawl_deflect + st->pawl_vel * dt, -1.25f, 1.25f);
        if (fabsf(st->pawl_deflect) < 0.005f && fabsf(st->pawl_vel) < 0.05f) {
            st->pawl_deflect = 0.0f;
            st->pawl_vel = 0.0f;
        }
    }

    /* Tab 1: Bubble elastic spring animations */
    for (int i = 0; i < 16; ++i) {
        if (st->bubble_anim[i] > 0.0f) {
            st->bubble_anim[i] -= dt * 7.5f;
            if (st->bubble_anim[i] < 0.0f) st->bubble_anim[i] = 0.0f;
        }
    }

    /* Tab 2: Recessed brass ball physics */
    if (st->tab == 2u) {
        fg_tick_brass_ball(ctx, st, dt);
    }

    /* Tab 3: Heavy mechanical toggle lever snap spring */
    {
        float tgt = st->toggle_on ? 1.0f : -1.0f;
        float err = tgt - st->toggle_pos;
        st->toggle_vel += (err * 320.0f - st->toggle_vel * 22.0f) * dt;
        st->toggle_pos = mp_clampf(st->toggle_pos + st->toggle_vel * dt, -1.08f, 1.08f);
        if (fabsf(err) < 0.004f && fabsf(st->toggle_vel) < 0.05f) {
            st->toggle_pos = tgt;
            st->toggle_vel = 0.0f;
        }
    }

    /* Tab 4: Woodfish elastic bounce, mallet swing, ripples & floating merit */
    if (st->fish_bounce > 0.0f) {
        st->fish_bounce -= dt * 5.8f;
        if (st->fish_bounce < 0.0f) st->fish_bounce = 0.0f;
    }
    if (st->mallet_t > 0.0f) {
        st->mallet_t -= dt * 6.4f;
        if (st->mallet_t < 0.0f) st->mallet_t = 0.0f;
    }
    for (int i = 0; i < FG_FISH_POOL; ++i) {
        if (st->ripple_t[i] > 0.0f) {
            st->ripple_t[i] -= dt * 1.55f;
            if (st->ripple_t[i] < 0.0f) st->ripple_t[i] = 0.0f;
        }
        if (st->pop_t[i] > 0.0f) {
            st->pop_t[i] -= dt * 1.15f;
            if (st->pop_t[i] < 0.0f) st->pop_t[i] = 0.0f;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Input Handling                                                             */
/* -------------------------------------------------------------------------- */
static void fg_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    fidget_state_t *st = (fidget_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_IMU_SHAKE) {
        if (st->tab == 0u) {
            st->dial_vel = mp_clampf(st->dial_vel + 540.0f, -960.0f, 960.0f);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab == 1u) {
            fg_reset_bubbles(ctx, st);
        } else if (st->tab == 2u) {
            st->bvx = mp_clampf(st->bvx + 180.0f, -420.0f, 420.0f);
            st->bvy = mp_clampf(st->bvy - 220.0f, -420.0f, 420.0f);
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab == 3u) {
            fg_flip_toggle(ctx, st, !st->toggle_on);
        } else {
            fg_strike_woodfish(ctx, st);
        }
        return;
    }
    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        st->tab = (ev->type == MP_INP_INTERACT_RIGHT)
                      ? (uint8_t)((st->tab + 1u) % 5u)
                      : (uint8_t)((st->tab + 4u) % 5u);
        st->dial_dragging = false;
        st->bubble_dragging = false;
        st->ball_dragging = false;
        st->toggle_dragging = false;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            st->dial_vel = mp_clampf(st->dial_vel + 460.0f, -960.0f, 960.0f);
        } else if (st->tab == 1u) {
            fg_reset_bubbles(ctx, st);
        } else if (st->tab == 2u) {
            fg_reset_ball(st);
            if (!ctx->sensors || !ctx->sensors->imu_valid) {
                st->bvy = -140.0f;
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab == 3u) {
            fg_flip_toggle(ctx, st, !st->toggle_on);
        } else {
            fg_strike_woodfish(ctx, st);
        }
        return;
    }

    /* Tab 0: Direct rotary drag on CNC titanium gear */
    if (st->tab == 0u) {
        if (ev->type == MP_INP_DOWN && ev->y >= 54 && ev->y < 430) {
            st->dial_dragging = true;
            st->dial_move_ms = ev->now_ms;
            st->dial_vel = 0.0f;
            st->last_drag_ang = mp_atan2f((float)ev->y - FG_GEAR_CY,
                                          (float)ev->x - FG_GEAR_CX) * FG_RAD2DEG;
            return;
        }
        if (ev->type == MP_INP_MOVE && st->dial_dragging) {
            float a = mp_atan2f((float)ev->y - FG_GEAR_CY,
                                (float)ev->x - FG_GEAR_CX) * FG_RAD2DEG;
            float da = a - st->last_drag_ang;
            if (da > 180.0f) da -= 360.0f;
            if (da < -180.0f) da += 360.0f;
            st->last_drag_ang = a;
            st->dial_deg += da;
            uint32_t elapsed = ev->now_ms - st->dial_move_ms;
            st->dial_move_ms = ev->now_ms;
            float rate = da * 1000.0f / (float)(elapsed < 12u ? 12u : elapsed);
            st->dial_vel += (mp_clampf(rate, -960.0f, 960.0f) - st->dial_vel) * 0.65f;
            int det = mp_ifloorf(st->dial_deg / 15.0f);
            if (det != st->last_detent) {
                fg_trigger_ratchet_click(ctx, st, det);
            }
            return;
        }
        if (ev->type == MP_INP_UP) {
            if (ev->now_ms - st->dial_move_ms > 100u) st->dial_vel = 0.0f;
            st->dial_dragging = false;
        }
    }

    /* Tab 1: Press & swipe-pop across 4x4 silicone bubbles */
    if (st->tab == 1u) {
        if (ev->type == MP_INP_DOWN && ev->y >= 60 && ev->y < 390) {
            st->bubble_dragging = true;
            st->bubble_x = ev->x;
            st->bubble_y = ev->y;
            fg_pop_bubble_at(ctx, st, ev->x, ev->y);
            return;
        }
        if ((ev->type == MP_INP_MOVE || ev->type == MP_INP_UP) && st->bubble_dragging) {
            /* Fill gaps between sparse touch samples in travel order. */
            int dx = ev->x - st->bubble_x, dy = ev->y - st->bubble_y;
            int steps = 1 + (abs(dx) + abs(dy)) / 14;
            for (int i = 1; i <= steps; ++i)
                fg_pop_bubble_at(ctx, st, st->bubble_x + dx * i / steps, st->bubble_y + dy * i / steps);
            st->bubble_x = ev->x;
            st->bubble_y = ev->y;
            if (ev->type == MP_INP_UP) st->bubble_dragging = false;
            return;
        }
    }

    /* Tab 2: Touch-nudge assist for desktop play on brass track */
    if (st->tab == 2u) {
        if (ev->type == MP_INP_DOWN && ev->y >= 64 && ev->y < 418) {
            st->ball_dragging = true;
            st->target_x = ev->x;
            st->target_y = ev->y;
            st->bvx = mp_clampf(((float)ev->x - st->bx) * 4.5f, -340.0f, 340.0f);
            st->bvy = mp_clampf(((float)ev->y - st->by) * 4.5f, -340.0f, 340.0f);
            return;
        }
        if (ev->type == MP_INP_MOVE && st->ball_dragging) {
            st->target_x = ev->x;
            st->target_y = ev->y;
            return;
        }
        if (ev->type == MP_INP_UP) {
            st->ball_dragging = false;
        }
        if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
            ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN) {
            st->bvx = mp_clampf(st->bvx + (float)ev->dx * 2.2f, -400.0f, 400.0f);
            st->bvy = mp_clampf(st->bvy + (float)ev->dy * 2.2f, -400.0f, 400.0f);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
            return;
        }
    }

    /* Tab 3: Direct vertical flick on heavy aviation toggle switch */
    if (st->tab == 3u) {
        if (ev->type == MP_INP_DOWN && ev->y >= 64 && ev->y < 418) {
            st->toggle_dragging = true;
            st->toggle_drag_flipped = false;
            st->toggle_drag_y0 = ev->y;
            return;
        }
        if (ev->type == MP_INP_MOVE && st->toggle_dragging) {
            int dy = ev->y - st->toggle_drag_y0;
            if (dy < -24 && !st->toggle_on) {
                fg_flip_toggle(ctx, st, true);
                st->toggle_drag_flipped = true;
                st->toggle_drag_y0 = ev->y;
            } else if (dy > 24 && st->toggle_on) {
                fg_flip_toggle(ctx, st, false);
                st->toggle_drag_flipped = true;
                st->toggle_drag_y0 = ev->y;
            }
            return;
        }
        if (ev->type == MP_INP_UP) {
            st->toggle_dragging = false;
        }
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Top back chevron */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Bottom flat 5-tab bar */
    int t = mp_compact_tab_at(ev->x, ev->y, 5);
    if (t >= 0) {
        st->tab = (uint8_t)t;
        st->dial_dragging = false;
        st->bubble_dragging = false;
        st->ball_dragging = false;
        st->toggle_dragging = false;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Per-tab tap interactions */
    if (st->tab == 0u && ev->y >= 54 && ev->y < 430) {
        /* Tap right half spins CW, left half spins CCW */
        st->dial_vel = mp_clampf(st->dial_vel + ((ev->x >= 240) ? 320.0f : -320.0f), -960.0f, 960.0f);
    } else if (st->tab == 1u) {
        /* Top-right counter or bottom '一键复原' resets all bubbles */
        if (mp_compact_hit_right(ev->x, ev->y) || (ev->y >= 390 && ev->y < 430)) {
            fg_reset_bubbles(ctx, st);
        } else if (ev->y >= 60 && ev->y < 390) {
            fg_pop_bubble_at(ctx, st, ev->x, ev->y);
        }
    } else if (st->tab == 3u && ev->y >= 64 && ev->y < 424) {
        if (!st->toggle_drag_flipped) {
            fg_flip_toggle(ctx, st, !st->toggle_on);
        }
        st->toggle_drag_flipped = false;
    } else if (st->tab == 4u && ev->y >= 54 && ev->y < 430) {
        fg_strike_woodfish(ctx, st);
    }
}

/* -------------------------------------------------------------------------- */
/* Fast PSRAM 3D Surface Cache Helpers (2x Circular Blit & 60x60 Sprites)     */
/* -------------------------------------------------------------------------- */
static void fg_blit_half_circle_2x(mp_canvas_t *fb, int dst_x0, int dst_y0,
                                   const uint16_t *src, int half_dim)
{
    const float r_h = (float)half_dim * 0.5f;
    const float r_h2 = r_h * r_h;
    const int full_dim = half_dim << 1;

    int dx0 = mp_clampi(dst_x0, fb->clip.x0, fb->clip.x1);
    int dy0 = mp_clampi(dst_y0, fb->clip.y0, fb->clip.y1);
    int dx1 = mp_clampi(dst_x0 + full_dim, fb->clip.x0, fb->clip.x1);
    int dy1 = mp_clampi(dst_y0 + full_dim, fb->clip.y0, fb->clip.y1);
    if (dx0 >= dx1 || dy0 >= dy1) return;

    const int cx0 = fb->clip.x0;
    const int cx1 = fb->clip.x1;

    for (int hy = 0; hy < half_dim; ++hy) {
        int py0 = dst_y0 + (hy << 1);
        int py1 = py0 + 1;
        if (py1 < dy0 || py0 >= dy1) continue;

        float dy_h = (float)hy + 0.5f - r_h;
        float rem = r_h2 - dy_h * dy_h;
        if (rem <= 0.0f) continue;

        float sp = mp_sqrtf(rem);
        int hx0 = mp_clampi((int)(r_h - sp), 0, half_dim);
        int hx1 = mp_clampi((int)(r_h + sp) + 1, 0, half_dim);
        const uint16_t *srow = src + hy * half_dim;

        while (hx0 < hx1 && srow[hx0] == 0u) ++hx0;
        while (hx1 > hx0 && srow[hx1 - 1] == 0u) --hx1;
        if (hx0 >= hx1) continue;

        int span_x0 = dst_x0 + (hx0 << 1);
        int span_x1 = dst_x0 + (hx1 << 1);
        bool unclipped_x = (span_x0 >= cx0 && span_x1 <= cx1);

        /* Two sequential linear passes over the same L1-hot source scanline */
        for (int pass = 0; pass < 2; ++pass) {
            int py = py0 + pass;
            if (py < dy0 || py >= dy1) continue;
            uint16_t *drow = fb->pixels + py * fb->width;
            if (unclipped_x) {
                uint16_t *dst = drow + span_x0;
                for (int hx = hx0; hx < hx1; ++hx) {
                    uint32_t c = srow[hx];
                    uint32_t pair = c | (c << 16);
                    memcpy(dst, &pair, sizeof(pair));
                    dst += 2;
                }
            } else {
                for (int hx = hx0; hx < hx1; ++hx) {
                    uint16_t c = srow[hx];
                    int px = dst_x0 + (hx << 1);
                    if (px >= cx0 && px < cx1) drow[px] = c;
                    if (px + 1 >= cx0 && px + 1 < cx1) drow[px + 1] = c;
                }
            }
        }
    }
    mp_canvas_mark_dirty(fb, dx0, dy0, dx1 - dx0, dy1 - dy0);
}

static void fg_bake_ratchet_disc(uint16_t *dst)
{
    const float half_f = (float)FG_RATCHET_HALF;
    const float r_lim2 = FG_GEAR_R_BODY * FG_GEAR_R_BODY;
    const float sheen_rad = 38.0f * FG_DEG2RAD;
    const float sc_x = mp_cosf(sheen_rad);
    const float sc_y = mp_sinf(sheen_rad);

    for (int hy = 0; hy < FG_RATCHET_HALF; ++hy) {
        float dy = ((float)hy + 0.5f) * 2.0f - half_f;
        float dy2 = dy * dy;
        uint16_t *row = dst + hy * FG_RATCHET_HALF;
        for (int hx = 0; hx < FG_RATCHET_HALF; ++hx) {
            float dx = ((float)hx + 0.5f) * 2.0f - half_f;
            float r2 = dx * dx + dy2;
            if (r2 > r_lim2) {
                row[hx] = 0u;
                continue;
            }
            float r = mp_sqrtf(r2);
            float inv_r = (r > 0.001f) ? (1.0f / r) : 0.0f;
            float nx = dx * inv_r;
            float ny = dy * inv_r;
            float lit = -0.60f * nx - 0.80f * ny;

            uint16_t col;
            if (r < 52.0f) {
                int v = 11;
                if (dy < -14.0f && r > 33.0f && r < 49.0f) {
                    float gl = mp_clampf((-dy - 14.0f) * 0.055f, 0.0f, 1.0f);
                    v += (int)(gl * 22.0f);
                }
                col = fg_rgb565_clamped(v, v + 1, v + 3);
            } else if (r < 57.0f) {
                int v = (int)(92.0f + 56.0f * lit);
                col = fg_rgb565_clamped(v - 2, v, v + 6);
            } else if (r < 64.0f) {
                int v = (int)(26.0f - 14.0f * lit);
                col = fg_rgb565_clamped(v, v + 1, v + 4);
            } else if (r < 115.0f) {
                float u = nx * sc_x + ny * sc_y;
                float bowtie = u * u;
                float bowtie4 = bowtie * bowtie;
                float lathe = (((int)(r * 1.55f)) & 1) ? 4.5f : -4.5f;
                int v = (int)(54.0f + 56.0f * bowtie + 28.0f * bowtie4 + 20.0f * lit + lathe);
                col = fg_rgb565_clamped(v - 3, v, v + 7);
            } else {
                int v = (int)(102.0f + 70.0f * lit);
                col = fg_rgb565_clamped(v - 2, v + 1, v + 8);
            }
            row[hx] = (col == 0u) ? 0x0841u : col;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Tab 0 Renderer: CNC Machined Titanium Ratchet Wheel                        */
/* -------------------------------------------------------------------------- */
static void fg_render_ratchet(const mp_ctx_t *ctx, fidget_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), en ? "%u" : "%u 次", (unsigned)st->ratchet_clicks);
    fg_draw_slim_header(fb, en ? "Titanium Ratchet" : "钛金棘轮", cnt_buf, FG_C_SEC);

    /* 1. 24 Sculpted CNC Perimeter Ratchet Teeth (R=118..138; valley sits at 12 o'clock at 0 deg) */
    for (int i = 0; i < 24; ++i) {
        float deg = st->dial_deg + (float)i * 15.0f - 82.5f;
        float rad = deg * FG_DEG2RAD;
        float a_base_l = rad - 0.125f;
        float a_tip_l  = rad - 0.045f;
        float a_tip_r  = rad + 0.065f;
        float a_base_r = rad + 0.115f;

        float bx0 = FG_GEAR_CX + mp_cosf(a_base_l) * 118.0f;
        float by0 = FG_GEAR_CY + mp_sinf(a_base_l) * 118.0f;
        float tx0 = FG_GEAR_CX + mp_cosf(a_tip_l)  * FG_GEAR_R_OUT;
        float ty0 = FG_GEAR_CY + mp_sinf(a_tip_l)  * FG_GEAR_R_OUT;
        float tx1 = FG_GEAR_CX + mp_cosf(a_tip_r)  * (FG_GEAR_R_OUT - 2.0f);
        float ty1 = FG_GEAR_CY + mp_sinf(a_tip_r)  * (FG_GEAR_R_OUT - 2.0f);
        float bx1 = FG_GEAR_CX + mp_cosf(a_base_r) * 118.0f;
        float by1 = FG_GEAR_CY + mp_sinf(a_base_r) * 118.0f;

        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);
        float lit = -0.58f * ca - 0.81f * sa; /* -1..+1 overhead keylight */
        int base_v = (int)(86.0f + 56.0f * lit);
        uint16_t tooth_col = fg_rgb565_clamped(base_v - 2, base_v, base_v + 6);
        uint16_t flank_col = fg_rgb565_clamped(base_v - 26, base_v - 24, base_v - 18);

        mp_gfx_fill_tri(fb, bx0, by0, tx0, ty0, bx1, by1, tooth_col, 255u);
        mp_gfx_fill_tri(fb, tx0, ty0, tx1, ty1, bx1, by1, flank_col, 255u);
        if (lit > -0.15f) {
            uint16_t hi_col = fg_rgb565_clamped(base_v + 38, base_v + 40, base_v + 48);
            mp_gfx_line(fb, bx0, by0, tx0, ty0, 1.3f, hi_col, 200u);
        }
    }

    /* 2. Brushed Radial Metallic Titanium Disc (PSRAM 122x122 -> 2x blit, safe fallback) */
    if (!st->ratchet_cache && (st->cache_tried & FG_CACHE_TRY_RATCHET) == 0u) {
        st->cache_tried |= FG_CACHE_TRY_RATCHET;
        st->ratchet_cache = (uint16_t *)fg_psram_alloc(
            (size_t)FG_RATCHET_HALF * (size_t)FG_RATCHET_HALF * sizeof(uint16_t));
        if (st->ratchet_cache) {
            fg_bake_ratchet_disc(st->ratchet_cache);
        }
    }

    if (st->ratchet_cache) {
        fg_blit_half_circle_2x(fb, (int)(FG_GEAR_CX - FG_GEAR_R_BODY),
                               (int)(FG_GEAR_CY - FG_GEAR_R_BODY),
                               st->ratchet_cache, FG_RATCHET_HALF);
        mp_gfx_stroke_circle(fb, FG_GEAR_CX, FG_GEAR_CY, FG_GEAR_R_BODY - 0.3f,
                             1.8f, mp_rgb565(0x6E7482u), 215u);
    } else {
        int x0 = mp_clampi((int)(FG_GEAR_CX - FG_GEAR_R_BODY) - 1, fb->clip.x0, fb->clip.x1);
        int x1 = mp_clampi((int)(FG_GEAR_CX + FG_GEAR_R_BODY) + 2, fb->clip.x0, fb->clip.x1);
        int y0 = mp_clampi((int)(FG_GEAR_CY - FG_GEAR_R_BODY) - 1, fb->clip.y0, fb->clip.y1);
        int y1 = mp_clampi((int)(FG_GEAR_CY + FG_GEAR_R_BODY) + 2, fb->clip.y0, fb->clip.y1);

        float sheen_rad = (st->dial_deg * 0.22f + 38.0f) * FG_DEG2RAD;
        float sc_x = mp_cosf(sheen_rad);
        float sc_y = mp_sinf(sheen_rad);
        float r_lim2 = (FG_GEAR_R_BODY + 1.0f) * (FG_GEAR_R_BODY + 1.0f);

        for (int py = y0; py < y1; ++py) {
            uint16_t *row = &fb->pixels[py * fb->width];
            float dy = (float)py + 0.5f - FG_GEAR_CY;
            float dy2 = dy * dy;
            for (int px = x0; px < x1; ++px) {
                float dx = (float)px + 0.5f - FG_GEAR_CX;
                float r2 = dx * dx + dy2;
                if (r2 > r_lim2) continue;

                float r = mp_sqrtf(r2);
                float inv_r = (r > 0.001f) ? (1.0f / r) : 0.0f;
                float nx = dx * inv_r;
                float ny = dy * inv_r;
                float lit = -0.60f * nx - 0.80f * ny;

                uint16_t col;
                if (r < 52.0f) {
                    int v = 11;
                    if (dy < -14.0f && r > 33.0f && r < 49.0f) {
                        float gl = mp_clampf((-dy - 14.0f) * 0.055f, 0.0f, 1.0f);
                        v += (int)(gl * 22.0f);
                    }
                    col = fg_rgb565_clamped(v, v + 1, v + 3);
                } else if (r < 57.0f) {
                    int v = (int)(92.0f + 56.0f * lit);
                    col = fg_rgb565_clamped(v - 2, v, v + 6);
                } else if (r < 64.0f) {
                    int v = (int)(26.0f - 14.0f * lit);
                    col = fg_rgb565_clamped(v, v + 1, v + 4);
                } else if (r < 115.0f) {
                    float u = nx * sc_x + ny * sc_y;
                    float bowtie = u * u;
                    float bowtie4 = bowtie * bowtie;
                    float lathe = (((int)(r * 1.55f)) & 1) ? 4.5f : -4.5f;
                    int v = (int)(54.0f + 56.0f * bowtie + 28.0f * bowtie4 + 20.0f * lit + lathe);
                    col = fg_rgb565_clamped(v - 3, v, v + 7);
                } else {
                    int v = (int)(102.0f + 70.0f * lit);
                    col = fg_rgb565_clamped(v - 2, v + 1, v + 8);
                }

                if (r > FG_GEAR_R_BODY - 0.5f) {
                    float cov = mp_clampf(FG_GEAR_R_BODY + 0.5f - r, 0.0f, 1.0f);
                    row[px] = mp_blend565(row[px], col, (uint8_t)(cov * 255.0f));
                } else {
                    row[px] = col;
                }
            }
        }
        mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
    }

    /* 3. 24 Laser-Etched Precision Index Ticks + 6 Machined Recessed Grip Dimples */
    for (int i = 0; i < 24; ++i) {
        float rad = (st->dial_deg + (float)i * 15.0f - 90.0f) * FG_DEG2RAD;
        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);
        bool major = (i % 6 == 0);
        float r_a = major ? 102.0f : 107.0f;
        float r_b = 113.5f;
        uint16_t tcol = (i == 0) ? MP_C_ORANGE : (major ? FG_C_INK : mp_rgb565(0x888E9Au));
        mp_gfx_line(fb, FG_GEAR_CX + ca * r_a, FG_GEAR_CY + sa * r_a,
                    FG_GEAR_CX + ca * r_b, FG_GEAR_CY + sa * r_b,
                    major ? 2.4f : 1.3f, tcol, major ? 245u : 175u);
    }

    for (int i = 0; i < 6; ++i) {
        float rad = (st->dial_deg + (float)i * 60.0f - 90.0f) * FG_DEG2RAD;
        float dcx = FG_GEAR_CX + mp_cosf(rad) * 84.0f;
        float dcy = FG_GEAR_CY + mp_sinf(rad) * 84.0f;
        /* Recessed machined bore: outer lower catchlight + dark chamfer bore */
        mp_gfx_fill_circle(fb, dcx + 1.0f, dcy + 1.2f, 11.5f, mp_rgb565(0x8E94A0u), 165u);
        mp_gfx_fill_circle(fb, dcx, dcy, 11.0f, mp_rgb565(0x16181Du), 255u);
        mp_gfx_stroke_circle(fb, dcx, dcy, 10.5f, 1.2f, mp_rgb565(0x090A0Du), 220u);
        if (i == 0) {
            /* Signature Braun #FF4C01 anodized index pin in 0-deg socket */
            mp_gfx_fill_circle(fb, dcx, dcy, 5.2f, MP_C_ORANGE, 255u);
            mp_gfx_fill_circle(fb, dcx - 1.5f, dcy - 1.5f, 1.6f, mp_rgb565(0xFFA070u), 200u);
        } else {
            mp_gfx_fill_circle(fb, dcx, dcy, 3.2f, mp_rgb565(0x282C34u), 255u);
        }
    }

    /* 4. Spring-Loaded #FF4C01 Anodized Clicker Pawl at 12 o'clock */
    {
        /* Smooth continuous tooth-crest climb (0 in valley, 1 at crest) + damped spring kick */
        float tooth_rad = st->dial_deg * (FG_TWO_PI_F / 15.0f);
        float crest_lift = 0.5f * (1.0f - mp_cosf(tooth_rad));
        float ang_rad = st->pawl_deflect * 0.38f + st->pawl_dir * crest_lift * 0.14f;

        float piv_x = 240.0f;
        float piv_y = 66.0f;
        float sa = mp_sinf(ang_rad);
        float ca = mp_cosf(ang_rad);
        float tip_x = piv_x + sa * 28.0f;
        float tip_y = piv_y + ca * 28.0f;
        float px_l = piv_x - ca * 7.5f;
        float py_l = piv_y + sa * 7.5f;
        float px_r = piv_x + ca * 7.5f;
        float py_r = piv_y - sa * 7.5f;

        /* Titanium mounting bridge & leaf spring wire */
        mp_gfx_fill_round_rect(fb, 220, 56, 40, 18, 5, mp_rgb565(0x2A2E36u));
        mp_gfx_stroke_round_rect(fb, 220, 56, 40, 18, 5, 1, mp_rgb565(0x525866u), 230u);
        mp_gfx_line(fb, 206.0f, 68.0f, piv_x - ca * 6.0f, piv_y + 10.0f, 1.8f, mp_rgb565(0x8A909Cu), 210u);
        mp_gfx_line(fb, 274.0f, 68.0f, piv_x + ca * 6.0f, piv_y + 10.0f, 1.8f, mp_rgb565(0x8A909Cu), 210u);

        /* Sculpted anodized orange clicker pawl blade */
        mp_gfx_fill_tri(fb, px_l, py_l, px_r, py_r, tip_x, tip_y, MP_C_ORANGE, 255u);
        mp_gfx_line(fb, px_l, py_l, tip_x, tip_y, 1.4f, mp_rgb565(0xFF9864u), 220u);
        /* Steel pivot screw head */
        mp_gfx_fill_circle(fb, piv_x, piv_y, 5.2f, mp_rgb565(0xB6BCC8u), 255u);
        mp_gfx_fill_circle(fb, piv_x, piv_y, 2.2f, mp_rgb565(0x1E2026u), 255u);
    }

    /* 5. Crisp Central Digital Click Counter (MP_FONT_DISP_48) */
    {
        char num_buf[32];
        snprintf(num_buf, sizeof(num_buf), "%u", (unsigned)(st->ratchet_clicks % 10000u));
        mp_font_id_t nf = (st->ratchet_clicks < 100u) ? MP_FONT_DISP_48 : MP_FONT_LG;
        int nh = mp_font_line_height(nf);
        mp_font_draw_aligned(fb, nf, 188, 217 - nh / 2, 104, MP_ALIGN_CENTER,
                             num_buf, FG_C_INK, 255u);

        int idx24 = ((st->last_detent % 24) + 24) % 24;
        char det_buf[32];
        snprintf(det_buf, sizeof(det_buf), "%02d/24", idx24);
        mp_font_draw_aligned(fb, MP_FONT_SM, 196, 246, 88, MP_ALIGN_CENTER,
                             det_buf, MP_C_ORANGE, 235u);
    }

    /* 6. Quiet Machined Telemetry Caption Below Wheel */
    mp_font_draw_aligned(fb, MP_FONT_SM, 40, 392, 400, MP_ALIGN_CENTER,
                         en ? "24T CNC TITANIUM · DRAG OR FLICK" : "24齿 CNC 钛金棘轮 · 滑转或按 BOOT 拨动",
                         FG_C_QUIET, 255u);
}

/* -------------------------------------------------------------------------- */
/* Tab 1 Renderer: 4x4 Glossy Sculpted Silicone Bubble Pop                    */
/* -------------------------------------------------------------------------- */
static void fg_draw_silicone_dome(mp_canvas_t *fb, float cx, float cy, float R,
                                  bool popped, float anim_t)
{
    int rad_i = (int)R + 2;
    int x0 = mp_clampi((int)cx - rad_i, fb->clip.x0, fb->clip.x1);
    int x1 = mp_clampi((int)cx + rad_i + 1, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi((int)cy - rad_i, fb->clip.y0, fb->clip.y1);
    int y1 = mp_clampi((int)cy + rad_i + 1, fb->clip.y0, fb->clip.y1);

    /* Curvature inversion sign: +1 convex raised dome, -1 concave sunken dimple */
    float k = popped ? (-1.0f + anim_t * 0.55f) : (1.0f - anim_t * 0.40f);
    float inv_R = 1.0f / R;
    float r_seat = R + 1.5f;
    float r_seat2 = r_seat * r_seat;

    for (int py = y0; py < y1; ++py) {
        uint16_t *row = &fb->pixels[py * fb->width];
        float dy = (float)py + 0.5f - cy;
        float dy2 = dy * dy;
        for (int px = x0; px < x1; ++px) {
            float dx = (float)px + 0.5f - cx;
            float r2 = dx * dx + dy2;
            if (r2 > r_seat2) continue;

            float r = mp_sqrtf(r2);
            if (r > R) {
                /* Molded silicone perimeter seam groove */
                float cov = mp_clampf(r_seat - r, 0.0f, 1.0f);
                row[px] = mp_blend565(row[px], mp_rgb565(0x060709u), (uint8_t)(cov * 235.0f));
                continue;
            }

            float rx = dx * inv_R;
            float ry = dy * inv_R;
            float rr = rx * rx + ry * ry;
            float nz = mp_sqrtf(rr < 0.96f ? (1.0f - rr) : 0.04f);
            float nx = rx * k;
            float ny = ry * k;

            float diff = nx * (-0.50f) + ny * (-0.60f) + nz * 0.62f;
            if (diff < 0.0f) diff = 0.0f;

            float nh = nx * (-0.28f) + ny * (-0.34f) + nz * 0.89f;
            if (nh < 0.0f) nh = 0.0f;
            float s2 = nh * nh;
            float s4 = s2 * s2;
            float spec = s4 * s4 * s4; /* glossy soft silicone highlight */

            uint16_t col;
            if (!popped) {
                /* Plush convex Braun signal-orange satin silicone hemisphere */
                float ao = 0.58f + 0.42f * nz;
                float lit = (0.28f + 0.85f * diff) * ao;
                int cr = (int)(242.0f * lit + 195.0f * spec);
                int cg = (int)(78.0f  * lit + 165.0f * spec);
                int cb = (int)(10.0f  * lit + 145.0f * spec);
                col = fg_rgb565_clamped(cr, cg, cb);
            } else {
                /* 3D Inverted Concave Dimple: deep top-left pit + lower-right catchlight */
                float rim_lip = (r > R - 4.2f) ? mp_clampf((r - (R - 4.2f)) / 4.2f, 0.0f, 1.0f) : 0.0f;
                float depth = 0.42f + 0.58f * (1.0f - nz * 0.65f);
                float lit = (0.14f + 0.95f * diff) * depth;
                /* Subtle concentric molded ring inside popped dimple */
                float ring = (fabsf(r - R * 0.52f) < 1.3f) ? 14.0f : 0.0f;
                int cr = (int)(44.0f * lit + 95.0f * rim_lip * (0.35f + diff) + 65.0f * spec + ring);
                int cg = (int)(46.0f * lit + 34.0f * rim_lip * (0.35f + diff) + 58.0f * spec + ring * 0.7f);
                int cb = (int)(54.0f * lit + 18.0f * rim_lip * (0.35f + diff) + 62.0f * spec + ring * 0.6f);
                col = fg_rgb565_clamped(cr, cg, cb);
            }

            if (r > R - 0.8f) {
                float cov = mp_clampf(R + 0.2f - r, 0.0f, 1.0f);
                row[px] = mp_blend565(row[px], col, (uint8_t)(cov * 255.0f));
            } else {
                row[px] = col;
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

static void fg_bake_bubble_sprite(uint16_t *dst, bool popped)
{
    const float R = 28.5f;
    const float inv_R = 1.0f / R;
    const float r_seat = 30.0f;
    const float r_seat2 = r_seat * r_seat;
    const float k = popped ? -1.0f : 1.0f;
    const uint16_t tray_bg = mp_rgb565(0x111317u);
    const uint16_t seam_col = mp_rgb565(0x060709u);

    for (int py = 0; py < FG_BUBBLE_SZ; ++py) {
        uint16_t *row = dst + py * FG_BUBBLE_SZ;
        float dy = (float)py + 0.5f - 30.0f;
        float dy2 = dy * dy;
        for (int px = 0; px < FG_BUBBLE_SZ; ++px) {
            float dx = (float)px + 0.5f - 30.0f;
            float r2 = dx * dx + dy2;
            if (r2 > r_seat2) {
                row[px] = tray_bg;
                continue;
            }
            float r = mp_sqrtf(r2);
            if (r > R) {
                float cov = mp_clampf(r_seat - r, 0.0f, 1.0f);
                row[px] = mp_blend565(tray_bg, seam_col, (uint8_t)(cov * 235.0f));
                continue;
            }

            float rx = dx * inv_R;
            float ry = dy * inv_R;
            float rr = rx * rx + ry * ry;
            float nz = mp_sqrtf(rr < 0.96f ? (1.0f - rr) : 0.04f);
            float nx = rx * k;
            float ny = ry * k;

            float diff = nx * (-0.50f) + ny * (-0.60f) + nz * 0.62f;
            if (diff < 0.0f) diff = 0.0f;
            float nh = nx * (-0.28f) + ny * (-0.34f) + nz * 0.89f;
            if (nh < 0.0f) nh = 0.0f;
            float s2 = nh * nh;
            float s4 = s2 * s2;
            float spec = s4 * s4 * s4;

            uint16_t col;
            if (!popped) {
                float ao = 0.58f + 0.42f * nz;
                float lit = (0.28f + 0.85f * diff) * ao;
                int cr = (int)(242.0f * lit + 195.0f * spec);
                int cg = (int)(78.0f  * lit + 165.0f * spec);
                int cb = (int)(10.0f  * lit + 145.0f * spec);
                col = fg_rgb565_clamped(cr, cg, cb);
            } else {
                float rim_lip = (r > R - 4.2f) ? mp_clampf((r - (R - 4.2f)) / 4.2f, 0.0f, 1.0f) : 0.0f;
                float depth = 0.42f + 0.58f * (1.0f - nz * 0.65f);
                float lit = (0.14f + 0.95f * diff) * depth;
                float ring = (fabsf(r - R * 0.52f) < 1.3f) ? 14.0f : 0.0f;
                int cr = (int)(44.0f * lit + 95.0f * rim_lip * (0.35f + diff) + 65.0f * spec + ring);
                int cg = (int)(46.0f * lit + 34.0f * rim_lip * (0.35f + diff) + 58.0f * spec + ring * 0.7f);
                int cb = (int)(54.0f * lit + 18.0f * rim_lip * (0.35f + diff) + 62.0f * spec + ring * 0.6f);
                col = fg_rgb565_clamped(cr, cg, cb);
            }

            if (r > R - 0.8f) {
                float cov = mp_clampf(R + 0.2f - r, 0.0f, 1.0f);
                row[px] = mp_blend565(seam_col, col, (uint8_t)(cov * 255.0f));
            } else {
                row[px] = col;
            }
        }
    }
}

static void fg_blit_bubble_sprite(mp_canvas_t *fb, int cx, int cy, const uint16_t *sprite)
{
    static const uint8_t k_circ30_x0[30] = {
        23, 20, 17, 15, 13, 12, 11,  9,  8,  7,
         6,  6,  5,  4,  4,  3,  2,  2,  2,  1,
         1,  1,  0,  0,  0,  0,  0,  0,  0,  0
    };
    const int dst_x0 = cx - 30;
    const int dst_y0 = cy - 30;
    int y0 = mp_clampi(dst_y0, fb->clip.y0, fb->clip.y1);
    int y1 = mp_clampi(dst_y0 + FG_BUBBLE_SZ, fb->clip.y0, fb->clip.y1);
    if (y0 >= y1) return;

    int dirty_x0 = fb->clip.x1;
    int dirty_x1 = fb->clip.x0;
    for (int py = y0; py < y1; ++py) {
        int sy = py - dst_y0;
        int inset = (int)k_circ30_x0[(sy < 30) ? sy : (59 - sy)];
        int rx0 = mp_clampi(dst_x0 + inset, fb->clip.x0, fb->clip.x1);
        int rx1 = mp_clampi(dst_x0 + FG_BUBBLE_SZ - inset, fb->clip.x0, fb->clip.x1);
        if (rx0 >= rx1) continue;
        if (rx0 < dirty_x0) dirty_x0 = rx0;
        if (rx1 > dirty_x1) dirty_x1 = rx1;
        memcpy(&fb->pixels[py * fb->width + rx0],
               &sprite[sy * FG_BUBBLE_SZ + (rx0 - dst_x0)],
               (size_t)(rx1 - rx0) * sizeof(uint16_t));
    }
    if (dirty_x0 < dirty_x1) {
        mp_canvas_mark_dirty(fb, dirty_x0, y0, dirty_x1 - dirty_x0, y1 - y0);
    }
}

static void fg_render_bubbles(const mp_ctx_t *ctx, fidget_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    int popped = fg_popcount16(st->bubble_mask);
    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), "%d/16", popped);
    fg_draw_slim_header(fb, en ? "Silicone Pop" : "硅胶泡泡",
                        cnt_buf, (popped == 16) ? MP_C_ORANGE : FG_C_SEC);

    /* Recessed matte silicone-titanium frame tray (x=76..404, y=60..388) */
    mp_gfx_fill_round_rect(fb, 76, 60, 328, 328, 32, mp_rgb565(0x111317u));
    mp_gfx_stroke_round_rect(fb, 76, 60, 328, 328, 32, 1, mp_rgb565(0x282B33u), 255u);
    mp_gfx_hline(fb, 108, 61, 264, mp_rgb565(0x3B404Bu), 150u);

    /* 4 subtle corner machined micro-rivets */
    static const int k_riv[4][2] = {{94, 78}, {386, 78}, {94, 370}, {386, 370}};
    for (int i = 0; i < 4; ++i) {
        mp_gfx_fill_circle(fb, (float)k_riv[i][0], (float)k_riv[i][1], 2.5f, mp_rgb565(0x2D313Au), 255u);
    }

    /* Lazily bake TWO 60x60 RGB565 sprites (unpopped + popped = 14.4 KiB PSRAM) */
    if ((!st->bubble_up_cache || !st->bubble_dn_cache) &&
        (st->cache_tried & FG_CACHE_TRY_BUBBLE) == 0u) {
        st->cache_tried |= FG_CACHE_TRY_BUBBLE;
        const size_t spr_bytes = (size_t)FG_BUBBLE_SZ * (size_t)FG_BUBBLE_SZ * sizeof(uint16_t);
        uint16_t *up = (uint16_t *)fg_psram_alloc(spr_bytes);
        uint16_t *dn = up ? (uint16_t *)fg_psram_alloc(spr_bytes) : NULL;
        if (up && dn) {
            fg_bake_bubble_sprite(up, false);
            fg_bake_bubble_sprite(dn, true);
            st->bubble_up_cache = up;
            st->bubble_dn_cache = dn;
        } else {
            fg_psram_free(up);
            fg_psram_free(dn);
        }
    }

    /* 4x4 Sculpted Glossy Domes */
    bool use_sprites = (st->bubble_up_cache != NULL && st->bubble_dn_cache != NULL);
    for (int r = 0; r < FG_POP_ROWS; ++r) {
        for (int c = 0; c < FG_POP_COLS; ++c) {
            int bit = r * FG_POP_COLS + c;
            bool pop = (st->bubble_mask & (1u << (unsigned)bit)) != 0u;
            int icx = FG_POP_X0 + c * FG_POP_PITCH;
            int icy = FG_POP_Y0 + r * FG_POP_PITCH;
            if (use_sprites) {
                fg_blit_bubble_sprite(fb, icx, icy, pop ? st->bubble_dn_cache : st->bubble_up_cache);
                float anim = st->bubble_anim[bit];
                if (anim > 0.02f) {
                    float pr = pop ? (19.0f + (1.0f - anim) * 9.0f) : (27.5f - anim * 5.0f);
                    uint8_t pa = (uint8_t)mp_clampi((int)(anim * 165.0f), 0, 220);
                    mp_gfx_stroke_circle(fb, (float)icx, (float)icy, pr, 2.0f,
                                         pop ? MP_C_ORANGE : MP_C_WHITE, pa);
                }
            } else {
                fg_draw_silicone_dome(fb, (float)icx, (float)icy, FG_POP_R, pop, st->bubble_anim[bit]);
            }
        }
    }

    /* Flat hairline '一键复原' trigger (y=396..430) */
    uint16_t rst_col = (popped > 0) ? MP_C_ORANGE : FG_C_QUIET;
    mp_font_draw_aligned(fb, MP_FONT_BODY, 140, 398, 200, MP_ALIGN_CENTER,
                         en ? "Reset All" : "一键复原", rst_col, 255u);
    if (popped > 0) {
        mp_gfx_fill_rect(fb, 198, 427, 84, 2, MP_C_ORANGE);
    }
}

/* -------------------------------------------------------------------------- */
/* Tab 2 Renderer: Miniature Brass Pocket Ball in Recessed Circular Track     */
/* -------------------------------------------------------------------------- */
static void fg_bake_brass_dish(uint16_t *dst)
{
    const float half_f = (float)FG_BRASS_HALF;
    const float r_lim2 = FG_TRK_R_OUT * FG_TRK_R_OUT;

    for (int hy = 0; hy < FG_BRASS_HALF; ++hy) {
        float dy = ((float)hy + 0.5f) * 2.0f - half_f;
        float dy2 = dy * dy;
        uint16_t *row = dst + hy * FG_BRASS_HALF;
        for (int hx = 0; hx < FG_BRASS_HALF; ++hx) {
            float dx = ((float)hx + 0.5f) * 2.0f - half_f;
            float r2 = dx * dx + dy2;
            if (r2 > r_lim2) {
                row[hx] = 0u;
                continue;
            }
            float r = mp_sqrtf(r2);
            float inv_r = (r > 0.001f) ? (1.0f / r) : 0.0f;
            float nx = dx * inv_r;
            float ny = dy * inv_r;
            float lit = -0.60f * nx - 0.80f * ny;
            float u = nx * 0.72f + ny * 0.69f;
            float sheen = u * u;

            uint16_t col;
            if (r >= FG_TRK_R_RACE) {
                float bevel = (r > FG_TRK_R_OUT - 3.5f) ? (lit * 34.0f)
                            : ((r < FG_TRK_R_RACE + 3.5f) ? (-lit * 36.0f) : 0.0f);
                float v = 94.0f + 56.0f * sheen + 28.0f * lit + bevel;
                col = fg_rgb565_clamped((int)(v * 1.24f), (int)(v * 0.96f), (int)(v * 0.52f));
            } else if (r >= FG_TRK_R_WALL_IN && r <= FG_TRK_R_WALL_OUT && !fg_ball_in_gate(nx, ny)) {
                float wall_edge = (r > FG_TRK_R_WALL_OUT - 2.5f) ? (lit * 28.0f)
                                : ((r < FG_TRK_R_WALL_IN + 2.5f) ? (-lit * 28.0f) : 0.0f);
                float v = 90.0f + 46.0f * sheen + 24.0f * lit + wall_edge;
                col = fg_rgb565_clamped((int)(v * 1.22f), (int)(v * 0.94f), (int)(v * 0.50f));
            } else if (r < FG_TRK_R_GOAL) {
                float rim = (r > FG_TRK_R_GOAL - 3.2f) ? 1.0f : 0.0f;
                if (rim > 0.5f) {
                    int cr = (int)(178.0f - lit * 40.0f);
                    int cg = (int)(92.0f  - lit * 25.0f);
                    int cb = 22;
                    col = fg_rgb565_clamped(cr, cg, cb);
                } else {
                    float v = 14.0f - 8.0f * lit;
                    col = fg_rgb565_clamped((int)(v * 1.25f), (int)(v * 0.92f), (int)(v * 0.55f));
                }
            } else {
                float groove = 0.0f;
                if (r > FG_TRK_R_RACE - 10.0f) {
                    groove = -12.0f * lit * ((r - (FG_TRK_R_RACE - 10.0f)) * 0.1f);
                }
                float lathe = (((int)(r * 0.9f)) & 1) ? 2.5f : -2.0f;
                float v = 22.0f + 10.0f * sheen + groove + lathe;
                col = fg_rgb565_clamped((int)(v * 1.15f), (int)(v * 0.96f), (int)(v * 0.68f));
            }

            if (r > FG_TRK_R_OUT - 1.2f) {
                float cov = mp_clampf((FG_TRK_R_OUT - r) * (1.0f / 1.2f), 0.0f, 1.0f);
                col = mp_blend565(MP_C_BG, col, (uint8_t)(cov * 255.0f));
            }
            row[hx] = col;
        }
    }
}

static void fg_render_brass_ball(const mp_ctx_t *ctx, fidget_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), en ? "Goal %d" : "%d 胜", st->maze_wins);
    fg_draw_slim_header(fb, en ? "Brass Track" : "黄铜滚珠", cnt_buf,
                        (st->goal_flash > 0.1f) ? MP_C_ORANGE : FG_C_SEC);

    /* 1. Machined brushed-brass dual-track dish (PSRAM 152x152 -> 2x blit, safe fallback) */
    if (!st->brass_cache && (st->cache_tried & FG_CACHE_TRY_BRASS) == 0u) {
        st->cache_tried |= FG_CACHE_TRY_BRASS;
        st->brass_cache = (uint16_t *)fg_psram_alloc(
            (size_t)FG_BRASS_HALF * (size_t)FG_BRASS_HALF * sizeof(uint16_t));
        if (st->brass_cache) {
            fg_bake_brass_dish(st->brass_cache);
        }
    }

    if (st->brass_cache) {
        fg_blit_half_circle_2x(fb, (int)(FG_TRK_CX - FG_TRK_R_OUT),
                               (int)(FG_TRK_CY - FG_TRK_R_OUT),
                               st->brass_cache, FG_BRASS_HALF);
        if (st->goal_flash > 0.02f) {
            uint8_t fa = (uint8_t)mp_clampi((int)(st->goal_flash * 145.0f), 0, 210);
            mp_gfx_fill_circle(fb, FG_TRK_CX, FG_TRK_CY, FG_TRK_R_GOAL, FG_C_AMBER, fa);
            mp_gfx_stroke_circle(fb, FG_TRK_CX, FG_TRK_CY, FG_TRK_R_GOAL - 1.5f,
                                 2.4f, MP_C_ORANGE, (uint8_t)mp_clampi((int)(st->goal_flash * 235.0f), 0, 255));
        }
    } else {
        int rad_i = (int)FG_TRK_R_OUT + 2;
        int x0 = mp_clampi((int)FG_TRK_CX - rad_i, fb->clip.x0, fb->clip.x1);
        int x1 = mp_clampi((int)FG_TRK_CX + rad_i + 1, fb->clip.x0, fb->clip.x1);
        int y0 = mp_clampi((int)FG_TRK_CY - rad_i, fb->clip.y0, fb->clip.y1);
        int y1 = mp_clampi((int)FG_TRK_CY + rad_i + 1, fb->clip.y0, fb->clip.y1);
        float r_lim2 = (FG_TRK_R_OUT + 1.0f) * (FG_TRK_R_OUT + 1.0f);

        for (int py = y0; py < y1; ++py) {
            uint16_t *row = &fb->pixels[py * fb->width];
            float dy = (float)py + 0.5f - FG_TRK_CY;
            float dy2 = dy * dy;
            for (int px = x0; px < x1; ++px) {
                float dx = (float)px + 0.5f - FG_TRK_CX;
                float r2 = dx * dx + dy2;
                if (r2 > r_lim2) continue;

                float r = mp_sqrtf(r2);
                float inv_r = (r > 0.001f) ? (1.0f / r) : 0.0f;
                float nx = dx * inv_r;
                float ny = dy * inv_r;
                float lit = -0.60f * nx - 0.80f * ny;
                float u = nx * 0.72f + ny * 0.69f;
                float sheen = u * u;

                uint16_t col;
                if (r >= FG_TRK_R_RACE) {
                    float bevel = (r > FG_TRK_R_OUT - 3.5f) ? (lit * 34.0f)
                                : ((r < FG_TRK_R_RACE + 3.5f) ? (-lit * 36.0f) : 0.0f);
                    float v = 94.0f + 56.0f * sheen + 28.0f * lit + bevel;
                    col = fg_rgb565_clamped((int)(v * 1.24f), (int)(v * 0.96f), (int)(v * 0.52f));
                } else if (r >= FG_TRK_R_WALL_IN && r <= FG_TRK_R_WALL_OUT && !fg_ball_in_gate(nx, ny)) {
                    float wall_edge = (r > FG_TRK_R_WALL_OUT - 2.5f) ? (lit * 28.0f)
                                    : ((r < FG_TRK_R_WALL_IN + 2.5f) ? (-lit * 28.0f) : 0.0f);
                    float v = 90.0f + 46.0f * sheen + 24.0f * lit + wall_edge;
                    col = fg_rgb565_clamped((int)(v * 1.22f), (int)(v * 0.94f), (int)(v * 0.50f));
                } else if (r < FG_TRK_R_GOAL) {
                    float rim = (r > FG_TRK_R_GOAL - 3.2f) ? 1.0f : 0.0f;
                    float fl = st->goal_flash * 95.0f;
                    if (rim > 0.5f) {
                        int cr = (int)(178.0f + fl - lit * 40.0f);
                        int cg = (int)(92.0f  + fl * 0.6f - lit * 25.0f);
                        int cb = (int)(22.0f  + fl * 0.2f);
                        col = fg_rgb565_clamped(cr, cg, cb);
                    } else {
                        float v = 14.0f - 8.0f * lit + fl * 0.55f;
                        col = fg_rgb565_clamped((int)(v * 1.25f), (int)(v * 0.92f), (int)(v * 0.55f));
                    }
                } else {
                    float groove = 0.0f;
                    if (r > FG_TRK_R_RACE - 10.0f) {
                        groove = -12.0f * lit * ((r - (FG_TRK_R_RACE - 10.0f)) * 0.1f);
                    }
                    float lathe = (((int)(r * 0.9f)) & 1) ? 2.5f : -2.0f;
                    float v = 22.0f + 10.0f * sheen + groove + lathe;
                    col = fg_rgb565_clamped((int)(v * 1.15f), (int)(v * 0.96f), (int)(v * 0.68f));
                }

                if (r > FG_TRK_R_OUT - 0.6f) {
                    float cov = mp_clampf(FG_TRK_R_OUT + 0.4f - r, 0.0f, 1.0f);
                    row[px] = mp_blend565(row[px], col, (uint8_t)(cov * 255.0f));
                } else {
                    row[px] = col;
                }
            }
        }
        mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
    }

    /* 2. Bezel Degree Ticks, 4 Corner Brass Screws & Transfer Gate Caps */
    for (int i = 0; i < 4; ++i) {
        float ang = ((float)i * 90.0f + 45.0f) * FG_DEG2RAD;
        float sx = FG_TRK_CX + mp_cosf(ang) * 144.0f;
        float sy = FG_TRK_CY + mp_sinf(ang) * 144.0f;
        mp_gfx_fill_circle(fb, sx, sy, 4.0f, mp_rgb565(0x3D2E16u), 255u);
        mp_gfx_line(fb, sx - 2.6f, sy - 2.0f, sx + 2.6f, sy + 2.0f, 1.2f, mp_rgb565(0xD8B46Au), 220u);
    }
    /* Rounded CNC brass end-caps flanking 12 & 6 o'clock transfer gates */
    static const float k_gate_caps[4][2] = {
        {-0.42f, -0.907f}, {0.42f, -0.907f}, {-0.42f, 0.907f}, {0.42f, 0.907f}
    };
    for (int i = 0; i < 4; ++i) {
        float gx = FG_TRK_CX + k_gate_caps[i][0] * 82.0f;
        float gy = FG_TRK_CY + k_gate_caps[i][1] * 82.0f;
        mp_gfx_fill_circle(fb, gx, gy, 5.8f, mp_rgb565(0xB89048u), 255u);
        mp_gfx_fill_circle(fb, gx - 1.4f, gy - 1.4f, 2.2f, mp_rgb565(0xE8C882u), 190u);
    }
    /* Subtle orange gate markers at 12 and 6 o'clock */
    mp_gfx_fill_circle(fb, FG_TRK_CX, FG_TRK_CY - 82.0f, 2.8f, MP_C_ORANGE, 220u);
    mp_gfx_fill_circle(fb, FG_TRK_CX, FG_TRK_CY + 82.0f, 2.8f, MP_C_ORANGE, 220u);
    mp_gfx_stroke_circle(fb, FG_TRK_CX, FG_TRK_CY, 14.0f, 1.6f, MP_C_ORANGE, 200u);

    /* 3. 3D Polished Brass Bearing Ball + Cast Drop Shadow */
    mp_gfx_fill_circle(fb, st->bx + 4.0f, st->by + 5.0f, FG_BALL_R, MP_C_BG, 140u);
    {
        int br = (int)FG_BALL_R + 2;
        int bx0 = mp_clampi((int)st->bx - br, fb->clip.x0, fb->clip.x1);
        int bx1 = mp_clampi((int)st->bx + br + 1, fb->clip.x0, fb->clip.x1);
        int by0 = mp_clampi((int)st->by - br, fb->clip.y0, fb->clip.y1);
        int by1 = mp_clampi((int)st->by + br + 1, fb->clip.y0, fb->clip.y1);
        float inv_b = 1.0f / FG_BALL_R;
        for (int py = by0; py < by1; ++py) {
            uint16_t *row = &fb->pixels[py * fb->width];
            float dy = (float)py + 0.5f - st->by;
            for (int px = bx0; px < bx1; ++px) {
                float dx = (float)px + 0.5f - st->bx;
                float r2 = dx * dx + dy * dy;
                if (r2 > (FG_BALL_R + 0.8f) * (FG_BALL_R + 0.8f)) continue;
                float r = mp_sqrtf(r2);
                float nx = dx * inv_b;
                float ny = dy * inv_b;
                float rr = nx * nx + ny * ny;
                float nz = mp_sqrtf(rr < 0.98f ? (1.0f - rr) : 0.02f);

                float diff = nx * (-0.52f) + ny * (-0.62f) + nz * 0.58f;
                if (diff < 0.0f) diff = 0.0f;
                float nh = nx * (-0.30f) + ny * (-0.38f) + nz * 0.87f;
                if (nh < 0.0f) nh = 0.0f;
                float s2 = nh * nh;
                float s4 = s2 * s2;
                float spec = s4 * s4 * s4;
                float rim_b = mp_clampf(nx * 0.45f + ny * 0.55f, 0.0f, 1.0f) * (1.0f - nz);

                int cr = (int)(54.0f + 188.0f * diff + 185.0f * spec + 62.0f * rim_b);
                int cg = (int)(40.0f + 146.0f * diff + 178.0f * spec + 44.0f * rim_b);
                int cb = (int)(18.0f + 78.0f  * diff + 150.0f * spec + 18.0f * rim_b);
                uint16_t bcol = fg_rgb565_clamped(cr, cg, cb);

                if (r > FG_BALL_R - 0.6f) {
                    float cov = mp_clampf(FG_BALL_R + 0.4f - r, 0.0f, 1.0f);
                    row[px] = mp_blend565(row[px], bcol, (uint8_t)(cov * 255.0f));
                } else {
                    row[px] = bcol;
                }
            }
        }
        mp_canvas_mark_dirty(fb, bx0, by0, bx1 - bx0, by1 - by0);
    }

    mp_font_draw_aligned(fb, MP_FONT_SM, 40, 404, 400, MP_ALIGN_CENTER,
                         en ? "TILT OR DRAG · ROLL INTO CENTER" : "倾斜机身或轻划 · 滚珠入心",
                         FG_C_QUIET, 255u);
}

/* -------------------------------------------------------------------------- */
/* Tab 3 Renderer: Heavy Aviation Aluminum Mechanical Toggle Switch           */
/* -------------------------------------------------------------------------- */
static void fg_render_toggle_switch(const mp_ctx_t *ctx, const fidget_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), en ? "%u" : "%u 次", (unsigned)st->switch_flips);
    fg_draw_slim_header(fb, en ? "Toggle Switch" : "机械开关", cnt_buf,
                        st->toggle_on ? MP_C_OK : FG_C_SEC);

    /* 1. Machined Aviation Aluminum Faceplate (x=114..366, y=66..412, 252x346) */
    const int fx = 114, fy = 66, fw = 252, fh = 346;
    mp_gfx_fill_vgrad_round_rect(fb, fx, fy, fw, fh, 20, 0x262A32u, 0x12151Au);
    mp_gfx_stroke_round_rect(fb, fx, fy, fw, fh, 20, 1, mp_rgb565(0x3F4552u), 255u);
    /* Crisp top aluminum chamfer catchlight + fine horizontal brushed grain */
    mp_gfx_hline(fb, fx + 20, fy + 1, fw - 40, mp_rgb565(0x666E7Eu), 185u);
    for (int gy = fy + 10; gy < fy + fh - 10; gy += 4) {
        uint8_t ga = ((gy & 4) != 0) ? 14u : 8u;
        mp_gfx_hline(fb, fx + 8, gy, fw - 16, MP_C_WHITE, ga);
    }
    /* Inner recessed engraving border */
    mp_gfx_stroke_round_rect(fb, fx + 14, fy + 14, fw - 28, fh - 28, 12, 1,
                             mp_rgb565(0x2F343Eu), 160u);

    /* 4 Corner CNC Slotted Titanium Mounting Screws */
    static const int k_scr[4][2] = {
        {134, 86}, {346, 86}, {134, 392}, {346, 392}
    };
    for (int i = 0; i < 4; ++i) {
        float sx = (float)k_scr[i][0];
        float sy = (float)k_scr[i][1];
        mp_gfx_fill_circle(fb, sx, sy, 6.8f, mp_rgb565(0x0D0F13u), 255u);
        mp_gfx_fill_circle(fb, sx, sy, 5.4f, mp_rgb565(0x464C58u), 255u);
        mp_gfx_line(fb, sx - 3.6f, sy - 2.2f, sx + 3.6f, sy + 2.2f, 1.6f, mp_rgb565(0x14161Bu), 255u);
    }

    /* 2. Glowing Aviation Pilot Jewel LED (cx=240, cy=104) */
    {
        float lx = 240.0f;
        float ly = 104.0f;
        uint16_t led_col = st->toggle_on ? MP_C_OK : MP_C_ORANGE;
        uint16_t led_core = st->toggle_on ? mp_rgb565(0xD8FFE0u) : mp_rgb565(0xFFD6BEu);

        /* Soft radial OLED bloom */
        mp_gfx_fill_circle(fb, lx, ly, 26.0f, led_col, st->toggle_on ? 44u : 28u);
        mp_gfx_fill_circle(fb, lx, ly, 18.0f, led_col, st->toggle_on ? 88u : 56u);
        /* Chrome bezel housing */
        mp_gfx_fill_circle(fb, lx, ly, 13.5f, mp_rgb565(0x707786u), 255u);
        mp_gfx_fill_circle(fb, lx, ly, 11.0f, mp_rgb565(0x14161Bu), 255u);
        /* Luminous jewel dome */
        mp_gfx_fill_circle(fb, lx, ly, 9.0f, led_col, 255u);
        mp_gfx_fill_circle(fb, lx - 2.8f, ly - 2.8f, 3.2f, led_core, 235u);
    }

    /* Silkscreened ON / OFF Aviation Legends (clear of lever throw!) */
    mp_font_draw_aligned(fb, MP_FONT_BODY, 170, 132, 140, MP_ALIGN_CENTER,
                         "ON", st->toggle_on ? MP_C_OK : FG_C_MUTED, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 170, 352, 140, MP_ALIGN_CENTER,
                         "OFF", !st->toggle_on ? MP_C_ORANGE : FG_C_MUTED, 255u);

    /* 3. Machined Hexagonal Threaded Bushing Nut (cx=240, cy=248) */
    {
        float pcx = 240.0f;
        float pcy = 248.0f;
        float hex_r = 46.0f;
        /* Cast shadow behind hex bushing */
        mp_gfx_fill_circle(fb, pcx + 3.0f, pcy + 5.0f, 45.0f, MP_C_BG, 165u);
        /* 6 faceted triangles forming CNC machined hex nut */
        for (int i = 0; i < 6; ++i) {
            float a0 = ((float)i * 60.0f - 30.0f) * FG_DEG2RAD;
            float a1 = ((float)(i + 1) * 60.0f - 30.0f) * FG_DEG2RAD;
            float mid = (a0 + a1) * 0.5f;
            float lit = -0.58f * mp_cosf(mid) - 0.81f * mp_sinf(mid);
            int v = (int)(92.0f + 56.0f * lit);
            uint16_t fcol = fg_rgb565_clamped(v - 2, v, v + 6);
            mp_gfx_fill_tri(fb, pcx, pcy,
                            pcx + mp_cosf(a0) * hex_r, pcy + mp_sinf(a0) * hex_r,
                            pcx + mp_cosf(a1) * hex_r, pcy + mp_sinf(a1) * hex_r,
                            fcol, 255u);
        }
        /* Circular machined washer shoulder + recessed dark rubber boot */
        mp_gfx_fill_circle(fb, pcx, pcy, 34.0f, mp_rgb565(0x323742u), 255u);
        mp_gfx_stroke_circle(fb, pcx, pcy, 34.0f, 1.6f, mp_rgb565(0x8890A0u), 210u);
        mp_gfx_fill_circle(fb, pcx, pcy, 25.0f, mp_rgb565(0x0B0C10u), 255u);
        /* Pivot steel ball inside socket */
        mp_gfx_fill_circle(fb, pcx, pcy, 15.0f, mp_rgb565(0x505664u), 255u);
        mp_gfx_fill_circle(fb, pcx - 4.0f, pcy - 4.0f, 5.0f, mp_rgb565(0xB8C0CEu), 190u);

        /* 4. Heavy Tapered CNC Machined Aluminum Toggle Bat Lever */
        float pos = st->toggle_pos; /* -1..+1 */
        float tip_y = pcy - pos * 58.0f;

        /* Dynamic cast shadow on faceplate */
        mp_gfx_line(fb, pcx + 6.0f, pcy + 8.0f, pcx + 12.0f, tip_y + 12.0f,
                    26.0f, MP_C_BG, 115u);

        /* Scanline-exact brushed tapered cylinder shaft directly into framebuffer */
        int sy_min = mp_clampi((int)(pcy < tip_y ? pcy : tip_y), fb->clip.y0, fb->clip.y1 - 1);
        int sy_max = mp_clampi((int)(pcy > tip_y ? pcy : tip_y), fb->clip.y0, fb->clip.y1 - 1);
        float span = tip_y - pcy;
        if (fabsf(span) > 1.0f) {
            float inv_span = 1.0f / span;
            int dirty_x0 = (int)(pcx - 26.0f);
            for (int py = sy_min; py <= sy_max; ++py) {
                float t = mp_clampf(((float)py - pcy) * inv_span, 0.0f, 1.0f);
                float w_half = 11.5f + 11.0f * t;
                int ix0 = mp_clampi((int)(pcx - w_half), fb->clip.x0, fb->clip.x1);
                int ix1 = mp_clampi((int)(pcx + w_half) + 1, fb->clip.x0, fb->clip.x1);
                bool is_band = (t > 0.72f && t < 0.83f);
                bool is_groove = (fabsf(t - 0.56f) < 0.025f || fabsf(t - 0.64f) < 0.025f);
                uint16_t *row = &fb->pixels[py * fb->width];
                for (int px = ix0; px < ix1; ++px) {
                    float u = ((float)px + 0.5f - pcx) / w_half;
                    if (fabsf(u) > 1.0f) continue;
                    float cyl_n = mp_sqrtf(u * u < 0.98f ? (1.0f - u * u) : 0.02f);
                    float spec_d = u + 0.32f;
                    float spec = mp_clampf(1.0f - spec_d * spec_d * 5.5f, 0.0f, 1.0f);
                    float shade = 0.28f + 0.58f * cyl_n + 0.55f * spec * spec;
                    uint16_t scol;
                    if (is_band) {
                        if (st->toggle_on) {
                            scol = fg_rgb565_clamped((int)(65.0f * shade), (int)(195.0f * shade), (int)(96.0f * shade));
                        } else {
                            scol = fg_rgb565_clamped((int)(240.0f * shade), (int)(74.0f * shade), (int)(8.0f * shade));
                        }
                    } else if (is_groove) {
                        int gv = (int)(44.0f * shade);
                        scol = fg_rgb565_clamped(gv, gv + 2, gv + 5);
                    } else {
                        int av = (int)(178.0f * shade);
                        scol = fg_rgb565_clamped(av - 4, av, av + 8);
                    }
                    row[px] = scol;
                }
            }
            mp_canvas_mark_dirty(fb, dirty_x0, sy_min, 52, sy_max - sy_min + 1);
        }

        /* Domed machined aluminum end cap at tip_y */
        float cap_r = 22.0f;
        mp_gfx_fill_circle(fb, pcx, tip_y, cap_r, mp_rgb565(0x8890A0u), 255u);
        mp_gfx_fill_circle(fb, pcx - 4.0f, tip_y - (pos >= 0.0f ? 4.0f : -4.0f),
                           cap_r * 0.72f, mp_rgb565(0xC8D0DCu), 210u);
        mp_gfx_fill_circle(fb, pcx - 7.0f, tip_y - 6.0f, 6.2f, MP_C_WHITE, 190u);
        mp_gfx_stroke_circle(fb, pcx, tip_y, cap_r, 1.4f, mp_rgb565(0x363B46u), 220u);
    }
}

/* -------------------------------------------------------------------------- */
/* Tab 4 Renderer: Sculpted Zen Rosewood Woodfish                             */
/* -------------------------------------------------------------------------- */
static void fg_render_woodfish(const mp_ctx_t *ctx, const fidget_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    char cnt_buf[32];
    snprintf(cnt_buf, sizeof(cnt_buf), en ? "%u" : "总计 %u", (unsigned)st->merit);
    fg_draw_slim_header(fb, en ? "Zen Woodfish" : "禅意木鱼", cnt_buf, FG_C_AMBER);

    /* 1. Expanding Glowing Amber Zen Ripples */
    for (int i = 0; i < FG_FISH_POOL; ++i) {
        if (st->ripple_t[i] > 0.02f) {
            float prog = 1.0f - st->ripple_t[i];
            float rr = 78.0f + prog * 116.0f;
            uint8_t ra = (uint8_t)(st->ripple_t[i] * st->ripple_t[i] * 185.0f);
            mp_gfx_stroke_circle(fb, 240.0f, 224.0f, rr, 2.2f, FG_C_AMBER, ra);
        }
    }

    /* 2. Seated Cushion Shadow Ring Beneath Rosewood Drum */
    mp_gfx_fill_round_rect_a(fb, 154, 286, 172, 22, 11, mp_rgb565(0x2A180Du), 190u);
    mp_gfx_stroke_round_rect(fb, 154, 286, 172, 22, 11, 1, mp_rgb565(0x6A3F1Eu), 140u);

    /* 3. Sculpted Carved Rosewood Drum (per-pixel volumetric woodgrain shader) */
    {
        float b = st->fish_bounce;
        float sc_x = 1.0f + b * 0.045f;
        float sc_y = 1.0f - b * 0.065f;
        float wcx = 236.0f;
        float wcy = 224.0f + b * 5.0f;
        float rx_rad = 104.0f * sc_x;
        float ry_rad = 74.0f * sc_y;
        float inv_rx = 1.0f / rx_rad;
        float inv_ry = 1.0f / ry_rad;

        int x0 = mp_clampi((int)(wcx - rx_rad) - 2, fb->clip.x0, fb->clip.x1);
        int x1 = mp_clampi((int)(wcx + rx_rad) + 3, fb->clip.x0, fb->clip.x1);
        int y0 = mp_clampi((int)(wcy - ry_rad) - 2, fb->clip.y0, fb->clip.y1);
        int y1 = mp_clampi((int)(wcy + ry_rad) + 3, fb->clip.y0, fb->clip.y1);

        for (int py = y0; py < y1; ++py) {
            uint16_t *row = &fb->pixels[py * fb->width];
            float dy = (float)py + 0.5f - wcy;
            float ny_u = dy * inv_ry;
            for (int px = x0; px < x1; ++px) {
                float dx = (float)px + 0.5f - wcx;
                float nx_u = dx * inv_rx;
                /* Slightly tapered organic woodfish profile (fuller front-left, gentle tail-right) */
                float taper = (nx_u > 0.0f) ? (1.0f + nx_u * 0.14f) : (1.0f - nx_u * 0.04f);
                float ey = ny_u * taper;
                /* Slightly flatter seated belly */
                if (ey > 0.35f) ey = 0.35f + (ey - 0.35f) * 1.12f;
                float e2 = nx_u * nx_u + ey * ey;
                if (e2 > 1.03f) continue;

                float e = mp_sqrtf(e2);
                float nz = mp_sqrtf(e2 < 0.98f ? (1.0f - e2) : 0.02f);

                /* Warm overhead Zen studio keylight + lacquered rosewood sheen */
                float diff = nx_u * (-0.45f) + ey * (-0.64f) + nz * 0.62f;
                if (diff < 0.0f) diff = 0.0f;
                float nh = nx_u * (-0.26f) + ey * (-0.42f) + nz * 0.87f;
                if (nh < 0.0f) nh = 0.0f;
                float s2 = nh * nh;
                float s4 = s2 * s2;
                float spec = s4 * s4;

                /* Subtle organic carved rosewood woodgrain rings */
                float grain_arg = (dx * 0.075f + mp_sinf(dy * 0.06f) * 1.4f);
                float grain = 0.90f + 0.12f * mp_sinf(grain_arg * 2.2f + dy * 0.09f);
                float lit = (0.24f + 0.88f * diff) * grain;

                int cr = (int)(136.0f * lit + 108.0f * spec + b * 22.0f);
                int cg = (int)(62.0f  * lit + 66.0f  * spec + b * 14.0f);
                int cb = (int)(26.0f  * lit + 34.0f  * spec + b * 4.0f);
                uint16_t wcol = fg_rgb565_clamped(cr, cg, cb);

                if (e > 0.975f) {
                    float cov = mp_clampf((1.015f - e) / 0.04f, 0.0f, 1.0f);
                    row[px] = mp_blend565(row[px], wcol, (uint8_t)(cov * 255.0f));
                } else {
                    row[px] = wcol;
                }
            }
        }
        mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

        /* Subtle antique-gold carved Zen scroll relief arc along brow */
        mp_gfx_arc(fb, wcx - 8.0f, wcy - 6.0f, 56.0f * sc_y, 2.2f,
                   -148.0f, 92.0f, mp_rgb565(0xB87E3Cu), 110u);
        if (b > 0.08f) {
            /* Warm amber impact bloom where mallet strikes the rosewood crown */
            mp_gfx_fill_circle(fb, wcx + 26.0f, wcy - 48.0f * sc_y, 18.0f * (1.2f - b * 0.4f),
                               FG_C_AMBER, (uint8_t)(b * 135.0f));
        }

        /* Carved resonance mouth slit + eye bore with beveled rosewood rim */
        int slit_y = (int)(wcy + 10.0f * sc_y);
        int slit_x = (int)(wcx - 42.0f * sc_x);
        int slit_w = (int)(132.0f * sc_x);
        mp_gfx_fill_round_rect(fb, slit_x, slit_y - 6, slit_w, 13, 6, mp_rgb565(0x070301u));
        mp_gfx_hline(fb, slit_x + 6, slit_y + 7, slit_w - 14, mp_rgb565(0x8C4A22u), 165u);

        float eye_x = wcx - 50.0f * sc_x;
        float eye_y = wcy + 10.0f * sc_y;
        mp_gfx_fill_circle(fb, eye_x, eye_y, 16.5f * sc_y, mp_rgb565(0x6E3718u), 210u);
        mp_gfx_fill_circle(fb, eye_x, eye_y, 13.5f * sc_y, mp_rgb565(0x060301u), 255u);
        mp_gfx_arc(fb, eye_x, eye_y, 14.5f * sc_y, 1.6f, 20.0f, 130.0f, mp_rgb565(0xA45C2Eu), 175u);

        /* 4. Sculpted Wooden Mallet (swings down smoothly on knock) */
        float swing = st->mallet_t; /* 1.0 = hitting crown, 0.0 = poised */
        float hx0 = 384.0f;
        float hy0 = 132.0f + swing * 10.0f;
        float head_x = 310.0f - swing * 44.0f;
        float head_y = 136.0f + swing * 24.0f;
        mp_gfx_line(fb, hx0, hy0, head_x, head_y, 6.5f, mp_rgb565(0x68381Au), 255u);
        mp_gfx_line(fb, hx0, hy0 - 1.5f, head_x, head_y - 1.5f, 1.6f, mp_rgb565(0xA8683Cu), 180u);
        /* Wrapped felt striker head */
        mp_gfx_fill_circle(fb, head_x, head_y, 14.0f, mp_rgb565(0xC49F74u), 255u);
        mp_gfx_fill_circle(fb, head_x - 3.5f, head_y - 3.5f, 5.0f, mp_rgb565(0xEAD4B4u), 215u);
        mp_gfx_stroke_circle(fb, head_x, head_y, 14.0f, 1.2f, mp_rgb565(0x5A3A1Eu), 200u);
    }

    /* 5. Floating '功德 +1' Glowing Amber Calligraphy Popups */
    for (int i = 0; i < FG_FISH_POOL; ++i) {
        if (st->pop_t[i] > 0.04f) {
            float t = st->pop_t[i];
            int py = 134 - (int)((1.0f - t) * 66.0f);
            int px = (int)st->pop_x[i] - 80;
            uint8_t a = (uint8_t)(mp_clampf(t * 1.4f, 0.0f, 1.0f) * 255.0f);
            mp_font_draw_aligned(fb, MP_FONT_BODY, px, py, 160, MP_ALIGN_CENTER,
                                 en ? "Merit +1" : "功德 +1", FG_C_AMBER, a);
        }
    }

    /* 6. Luminous Persisted Merit Readout Below Drum */
    mp_font_draw_aligned(fb, MP_FONT_SM, 80, 336, 320, MP_ALIGN_CENTER,
                         en ? "TOTAL MERIT · TAP OR BOOT" : "累计功德 · 轻敲或按 BOOT",
                         FG_C_GOLD_DIM, 255u);
    {
        char mbuf[32];
        snprintf(mbuf, sizeof(mbuf), "%u", (unsigned)st->merit);
        mp_font_id_t mf = (st->merit < 100000u) ? MP_FONT_DISP_48 : MP_FONT_LG;
        int mh = mp_font_line_height(mf);
        mp_font_draw_aligned(fb, mf, 40, 392 - mh / 2, 400, MP_ALIGN_CENTER,
                             mbuf, FG_C_IVORY, 255u);
    }
}

/* -------------------------------------------------------------------------- */
/* Top-Level Render & Descriptor                                              */
/* -------------------------------------------------------------------------- */
static void fg_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    fidget_state_t *st = (fidget_state_t *)state;
    if (!ctx || !st || !fb || !fb->pixels) return;

    mp_canvas_clear(fb, MP_C_BG);

    if (st->tab == 0u) {
        fg_render_ratchet(ctx, st, fb);
    } else if (st->tab == 1u) {
        fg_render_bubbles(ctx, st, fb);
    } else if (st->tab == 2u) {
        fg_render_brass_ball(ctx, st, fb);
    } else if (st->tab == 3u) {
        fg_render_toggle_switch(ctx, st, fb);
    } else {
        fg_render_woodfish(ctx, st, fb);
    }

    fg_draw_bottom_tabs(fb, ctx->lang_en, st->tab);
}

static void save_session(void *dst, const void *state)
{
    fidget_state_t *v = dst;
    memcpy(dst, state, offsetof(fidget_state_t, ratchet_cache));
    v->dial_dragging = v->bubble_dragging = v->ball_dragging = v->toggle_dragging = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, offsetof(fidget_state_t, ratchet_cache));
}

const mp_app_desc_t mp_app_fidget = {
    .id = MP_APP_FIDGET,
    .slug = "fidget",
    .name_zh = "解压",
    .name_en = "Fidget",
    .icon = MP_ICO_FIDGET,
    .page = 4,
    .slot = 4,
    .flags = MP_APP_FLAG_NEEDS_IMU | MP_APP_FLAG_NO_EDGE_BACK,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(fidget_state_t),
    .on_enter = fg_enter,
    .on_exit = fg_exit,
    .on_input = fg_input,
    .on_tick = fg_tick,
    .on_render = fg_render,
};
