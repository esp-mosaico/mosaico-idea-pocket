// SPDX-License-Identifier: Apache-2.0
/* Full-screen aquarium. Physics is shared by all seven procedural renderers. */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_store.h"
#include "mp_care_events.h"
#include "mp_notify.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_compact_ui.h"
#include "mp_ui.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *aq_psram_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void aq_psram_free(void *p) { heap_caps_free(p); }
#else
static void *aq_psram_alloc(size_t n) { return malloc(n); }
static void aq_psram_free(void *p) { free(p); }
#endif

/* ── Geometry & Simulation Constants (480x480 R60-Safe) ───────────────────── */
#define AQ_PI_F          3.14159265f
#define AQ_TWO_PI_F      6.28318531f

/* Inset geometry for the specimen catalog only. */
#define AQ_TX            14
#define AQ_TY            54
#define AQ_TW            452
#define AQ_TH            372
#define AQ_TR            36
#define AQ_TCX           240.0f
#define AQ_TCY           240.0f
#define AQ_WATER_Y       18.0f
#define AQ_SAND_BASE_Y   464.0f

/* Slim Flat Bottom Bar (y=432..470, 4 equal flat buttons inside R60) */
#define AQ_BAR_Y         432
#define AQ_BAR_X0        36
#define AQ_BAR_W         408
#define AQ_BAR_COL_W     102

/* Entity Budgets */
#define AQ_TETRA_N       5
#define AQ_PELLET_MAX    18
#define AQ_BUBBLE_MAX    44
#define AQ_RIPPLE_MAX    8
#define AQ_SPARK_MAX     28

typedef enum {
    AQ_THEME_DAY = 0,
    AQ_THEME_DUSK = 1,
    AQ_THEME_NIGHT = 2,
    AQ_THEME_COUNT = 3
} aq_theme_t;

typedef enum {
    AQ_SP_CLOWN = 0,    /* 小丑鱼 尼莫 */
    AQ_SP_TANG = 1,     /* 蓝吊 多莉 */
    AQ_SP_TETRA = 2,    /* 霓虹灯鱼群 (x5) */
    AQ_SP_KOI = 3,      /* 招财锦鲤 */
    AQ_SP_JELLY = 4,    /* 夜光水母 */
    AQ_SP_PUFFER = 5,   /* 萌河豚 */
    AQ_SP_COUNT = 6
} aq_species_t;

typedef enum { AQ_KOI, AQ_INK, AQ_DEEP, AQ_PAPER, AQ_REEF, AQ_MOON, AQ_PRISM, AQ_STYLES } aq_style_t;
static const char *const aq_style_names[] = {"Koi", "Line", "Deep", "Paper", "Reef", "Moon", "Prism"};
static const char *const aq_style_zh[] = {"锦鲤", "线条", "深海", "折纸", "珊瑚", "月夜", "棱镜"};
static uint8_t last_style, variants[AQ_STYLES];

typedef struct {
    float heading;
    float turn;
    float x;
    float y;
    float vx;
    float vy;
    float tx;           /* wander / home target */
    float ty;
    float face;         /* smooth facing -1.0f (left) .. +1.0f (right) */
    float phase;        /* sinusoidal tail / bell propulsion phase */
    float scale;
    float wander_t;
    float dart_t;       /* startled / excited speed boost */
    float chomp_t;      /* mouth chomp flash */
    float puff;         /* 0..1 puffer inflation amount */
    float puff_v;       /* puffer inflation spring velocity */
    uint32_t puff_ms;   /* remaining puffer inflation duration */
    uint8_t species;    /* aq_species_t */
} aq_swimmer_t;

typedef struct {
    float x;
    float y;
    float vx;
    float vy;
    float face;
    float phase;
    float dart_t;
} aq_tetra_t;

typedef struct {
    bool active;
    float x;
    float y;
    float vx;
    float vy;
    float phase;
    float ttl;
} aq_pellet_t;

typedef struct {
    bool active;
    bool burst;         /* extra bubble from airstone burst / puff */
    float x;
    float y;
    float vy;
    float radius;
    float phase;
} aq_bubble_t;

typedef struct {
    bool active;
    bool shock;         /* wide shockwave vs gentle tap ripple */
    float x;
    float y;
    float r;
    float max_r;
    float alpha;
} aq_ripple_t;

typedef struct {
    bool active;
    float x;
    float y;
    float vx;
    float vy;
    float life;
    float max_life;
    float radius;
    uint32_t rgb;
} aq_spark_t;

typedef struct {
    /* Primary creatures: 0=Clown, 1=Tang, 2=Koi, 3=Jelly, 4=Puffer */
    aq_swimmer_t heroes[5];
    aq_tetra_t tetras[AQ_TETRA_N];
    float flock_tx;
    float flock_ty;
    float flock_t;

    aq_pellet_t pellets[AQ_PELLET_MAX];
    aq_bubble_t bubbles[AQ_BUBBLE_MAX];
    aq_ripple_t ripples[AQ_RIPPLE_MAX];
    aq_spark_t sparks[AQ_SPARK_MAX];

    /* Physical water meniscus & IMU coupling */
    float sim_t;
    float water_tilt;       /* smooth water slope (px delta over half-width) */
    float water_tilt_v;
    float slosh_pos;        /* damped spring wave amplitude */
    float slosh_vel;
    float splash_x;
    float splash_amp;
    float imu_drift_x;      /* smooth lateral bubble drift */
    float prev_ax_g;
    float prev_ay_g;
    float prev_az_g;
    float lure_x, lure_y;
    float lure_vx, lure_vy;
    float follow_s, flee_s;
    uint32_t lure_ms;
    bool imu_primed;

    /* Modes & aquarium telemetry */
    uint8_t theme;          /* aq_theme_t */
    uint8_t tab;            /* 0=Tank, 1=Catalog (图鉴) */
    bool clock_on;
    float satiety;          /* 0..100% */
    float mood;             /* 0..100% */
    uint16_t meals[10];
    uint16_t eaten;
    uint8_t population;
    uint32_t save_ms;
    uint32_t progress_ms;
    uint16_t xp;
    uint16_t feed_count[AQ_SP_COUNT];
    uint16_t interact_count[AQ_SP_COUNT];

    /* Tactile UI feedback timers */
    uint32_t feed_flash_ms;
    uint32_t last_stir_ms;
    uint32_t burst_cd_ms;
    int8_t dex_focus;       /* tapped card in catalog (-1 none) */
    uint32_t dex_focus_ms;
    uint32_t rng;

    uint16_t *bg_cache;
    uint8_t bg_cache_key;
    bool bg_cache_failed;
    uint8_t style, variant;
    uint32_t controls_ms;
} aq_state_t;

_Static_assert(sizeof(aq_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "aq_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* ── Theme Palettes ───────────────────────────────────────────────────────── */
typedef struct {
    uint32_t meniscus_rgb;
    uint32_t accent_rgb;
} aq_theme_pal_t;

static const aq_theme_pal_t k_themes[AQ_THEME_COUNT] = {
    {0x8eeadd, 0x75eddb}, {0xffc095, 0xffb866}, {0x67e8f9, 0xc084fc}
};

/* ── Deterministic Fast RNG & Pure-Float Geometry Helpers ─────────────────── */
static inline uint32_t aq_hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static inline float aq_rand01(aq_state_t *st)
{
    st->rng = st->rng * 1664525u + 1013904223u;
    return (float)((st->rng >> 8) & 0xFFFFu) * (1.0f / 65535.0f);
}

static inline float aq_rand_range(aq_state_t *st, float lo, float hi)
{
    return lo + (hi - lo) * aq_rand01(st);
}

static inline float aq_sand_y(float fx)
{
    float rel = fx - (float)AQ_TX;
    /* Gently contoured warm reef seabed: higher coral mound on right & left bank */
    float dx_r = (fx - 368.0f) * 0.0115f;
    float dx_l = (fx - 118.0f) * 0.0135f;
    float mound_r = 16.0f / (1.0f + dx_r * dx_r * 1.9f);
    float mound_l = 10.5f / (1.0f + dx_l * dx_l * 2.1f);
    float ripple = 2.6f * mp_sinf(rel * 0.026f + 0.5f) +
                   1.2f * mp_cosf(rel * 0.068f);
    return AQ_SAND_BASE_Y + 6.0f - mound_r - mound_l + ripple;
}

static inline float aq_surface_y(const aq_state_t *st, float fx)
{
    float nx = (fx - AQ_TCX) * (1.0f / ((float)AQ_TW * 0.5f)); /* -1..+1 */
    float tilt_y = (st->water_tilt + st->slosh_pos) * nx;
    float energy = mp_clampf(fabsf(st->slosh_pos) * 0.14f + fabsf(st->slosh_vel) * 0.018f, 0.0f, 1.4f);
    float rel = fx - (float)AQ_TX;
    float w1 = (2.1f + energy * 4.4f) * mp_sinf(rel * 0.032f + st->sim_t * 2.3f);
    float w2 = (1.1f + energy * 2.4f) * mp_cosf(rel * 0.074f - st->sim_t * 3.4f);
    float splash = 0.0f;
    if (st->splash_amp > 0.08f) {
        float d = (fx - st->splash_x) * 0.022f;
        float env = 1.0f / (1.0f + d * d * 2.5f);
        splash = st->splash_amp * env * mp_cosf(fabsf(fx - st->splash_x) * 0.11f - st->sim_t * 11.0f);
    }
    return mp_clampf(AQ_WATER_Y + tilt_y + w1 + w2 + splash,
                     0.0f, 54.0f);
}

/* ── Particle & Effect Spawners ───────────────────────────────────────────── */
static void aq_spawn_ripple(aq_state_t *st, float x, float y, float max_r, bool shock)
{
    int slot = 0;
    float best_a = 2.0f;
    for (int i = 0; i < AQ_RIPPLE_MAX; ++i) {
        if (!st->ripples[i].active) {
            slot = i;
            break;
        }
        if (st->ripples[i].alpha < best_a) {
            best_a = st->ripples[i].alpha;
            slot = i;
        }
    }
    st->ripples[slot].active = true;
    st->ripples[slot].shock = shock;
    st->ripples[slot].x = x;
    st->ripples[slot].y = y;
    st->ripples[slot].r = shock ? 10.0f : 5.0f;
    st->ripples[slot].max_r = max_r;
    st->ripples[slot].alpha = 1.0f;
}

static void aq_spawn_spark(aq_state_t *st, float x, float y, float vx, float vy,
                           float life, float radius, uint32_t rgb)
{
    int slot = 0;
    float lowest = 999.0f;
    for (int i = 0; i < AQ_SPARK_MAX; ++i) {
        if (!st->sparks[i].active) {
            slot = i;
            break;
        }
        if (st->sparks[i].life < lowest) {
            lowest = st->sparks[i].life;
            slot = i;
        }
    }
    st->sparks[slot].active = true;
    st->sparks[slot].x = x;
    st->sparks[slot].y = y;
    st->sparks[slot].vx = vx;
    st->sparks[slot].vy = vy;
    st->sparks[slot].life = life;
    st->sparks[slot].max_life = life > 0.05f ? life : 0.05f;
    st->sparks[slot].radius = radius;
    st->sparks[slot].rgb = rgb;
}

static void aq_spawn_burst_bubble(aq_state_t *st, float x, float y, float r_min, float r_max)
{
    for (int i = 24; i < AQ_BUBBLE_MAX; ++i) {
        if (!st->bubbles[i].active) {
            st->bubbles[i].active = true;
            st->bubbles[i].burst = true;
            st->bubbles[i].x = x;
            st->bubbles[i].y = y;
            st->bubbles[i].vy = aq_rand_range(st, 42.0f, 88.0f);
            st->bubbles[i].radius = aq_rand_range(st, r_min, r_max);
            st->bubbles[i].phase = aq_rand_range(st, 0.0f, AQ_TWO_PI_F);
            return;
        }
    }
    /* Recycle oldest burst slot if saturated */
    int idx = 24 + (int)(st->rng % (uint32_t)(AQ_BUBBLE_MAX - 24));
    st->bubbles[idx].active = true;
    st->bubbles[idx].burst = true;
    st->bubbles[idx].x = x;
    st->bubbles[idx].y = y;
    st->bubbles[idx].vy = aq_rand_range(st, 44.0f, 84.0f);
    st->bubbles[idx].radius = aq_rand_range(st, r_min, r_max);
    st->bubbles[idx].phase = aq_rand_range(st, 0.0f, AQ_TWO_PI_F);
}

/* The same individuals live through every art and lighting change. */
static const uint16_t aq_arrival[] = {0,0,5,12,21,32,45,60,77,96};

static int aq_population(unsigned eaten)
{
    int n = 2;
    while (n < 10 && eaten >= aq_arrival[n]) ++n;
    return n;
}

static float aq_size(const aq_state_t *st, int slot)
{
    float age = mp_clampf((float)st->eaten - aq_arrival[slot],0,140);
    float progress = mp_clampf(st->meals[slot]*.044f + age*.006f,0,1);
    return .41f + .66f*progress;
}

static void aq_progress(const aq_state_t *st, bool en, char *buf, size_t len)
{
    if (st->population < 10) {
        snprintf(buf,len,en ? "%u fish   ·   %u bites to next" : "%u 条鱼   ·   再吃 %u 粒添新鱼",
                 st->population,aq_arrival[st->population]-st->eaten);
    } else {
        snprintf(buf,len,en ? "10 fish   ·   %u bites" : "10 条鱼   ·   已吃 %u 粒",st->eaten);
    }
}

static void aq_drop_food(mp_ctx_t *ctx, aq_state_t *st, float x, float y, int count)
{
    st->progress_ms = 4800;
    float cx = mp_clampf(x, (float)(AQ_TX + 34), (float)(AQ_TX + AQ_TW - 34));
    float sy = aq_surface_y(st, cx);
    float drop_y = mp_clampf(y, sy + 4.0f, aq_sand_y(cx) - 42.0f);

    for (int k = 0; k < count; ++k) {
        int slot = -1;
        float min_ttl = 999.0f;
        for (int i = 0; i < AQ_PELLET_MAX; ++i) {
            if (!st->pellets[i].active) {
                slot = i;
                break;
            }
            if (st->pellets[i].ttl < min_ttl) {
                min_ttl = st->pellets[i].ttl;
                slot = i;
            }
        }
        if (slot < 0) slot = 0;
        float spread = ((float)k - (float)(count - 1) * 0.5f) * 14.0f;
        st->pellets[slot].active = true;
        st->pellets[slot].x = mp_clampf(cx + spread + aq_rand_range(st, -4.0f, 4.0f),
                                        (float)(AQ_TX + 30), (float)(AQ_TX + AQ_TW - 30));
        st->pellets[slot].y = drop_y + aq_rand_range(st, -5.0f, 6.0f);
        st->pellets[slot].vx = aq_rand_range(st, -14.0f, 14.0f);
        st->pellets[slot].vy = aq_rand_range(st, 22.0f, 34.0f);
        st->pellets[slot].phase = aq_rand_range(st, 0.0f, AQ_TWO_PI_F);
        st->pellets[slot].ttl = 14.0f;
    }

    aq_spawn_ripple(st, cx, drop_y, 56.0f, false);
    st->splash_x = cx;
    st->splash_amp = mp_clampf(st->splash_amp + 5.0f, 0.0f, 11.0f);
    st->slosh_vel = mp_clampf(st->slosh_vel + ((cx < AQ_TCX) ? 16.0f : -16.0f), -90.0f, 90.0f);
    st->feed_flash_ms = 550u;

    for (int b = 0; b < 3; ++b) {
        aq_spawn_burst_bubble(st, cx + aq_rand_range(st, -12.0f, 12.0f),
                              drop_y + aq_rand_range(st, -2.0f, 6.0f), 1.6f, 3.0f);
    }

    if (ctx && ctx->audio) {
        mp_audio_sfx(ctx->audio, MP_SFX_POP);
        mp_audio_note(ctx->audio, MP_WAVE_SINE, 460.0f, 1140.0f, 72u, 0.24f);
    }
    if (ctx && ctx->haptic) {
        ctx->haptic(ctx, (count >= 4) ? MP_HAPTIC_DOUBLE : MP_HAPTIC_TICK);
    }
}

static void aq_trigger_shockwave(mp_ctx_t *ctx, aq_state_t *st, float ox, float oy, bool heavy)
{
    aq_spawn_ripple(st, ox, oy, 138.0f, true);
    aq_spawn_ripple(st, ox, oy, 86.0f, false);

    st->splash_x = ox;
    st->splash_amp = 11.5f;
    st->slosh_vel = mp_clampf(st->slosh_vel + (heavy ? 76.0f : 54.0f), -110.0f, 110.0f);

    /* Champagne airstone bubble burst from left airstone */
    for (int i = 0; i < 14; ++i) {
        aq_spawn_burst_bubble(st,
                              52.0f + aq_rand_range(st, -14.0f, 20.0f),
                              356.0f - aq_rand_range(st, 0.0f, 34.0f),
                              2.0f, 5.2f);
    }

    /* Suppress feeding and course corrections long enough to see the escape. */
    st->follow_s = 0.0f;
    st->flee_s = heavy ? 0.62f : 0.42f;
    st->flock_t = 0;
    if (heavy && st->style == AQ_REEF && st->population >= 5) {
        st->heroes[4].puff_ms = 1850u;
        st->heroes[4].puff_v = 9.0f;
    }
    /* Fish dart playfully away from shockwave origin */
    for (int i = 0; i < 5 && i < st->population; ++i) {
        aq_swimmer_t *f = &st->heroes[i];
        float dx = f->x - ox;
        float dy = f->y - oy;
        float d = mp_sqrtf(dx * dx + dy * dy) + 1.0f;
        if (d < 6.0f) {
            dx = f->face;
            dy = (i & 1) ? -0.6f : 0.6f;
            d = 1.16f;
        }
        f->wander_t = 0;
        float boost = (f->species == AQ_SP_JELLY) ? 55.0f : (heavy ? 255.0f : 185.0f);
        f->vx = mp_clampf(f->vx + (dx / d) * boost, -180.0f, 180.0f);
        f->vy = mp_clampf(f->vy + (dy / d) * boost * 0.7f, -120.0f, 120.0f);
        f->dart_t = 1.25f;
    }
    for (int i = 0; i + 5 < st->population; ++i) {
        aq_tetra_t *t = &st->tetras[i];
        /* Fan out instead of leaving in a tight group. */
        float dx = t->x - ox + (t->x - st->tetras[0].x) * 5.0f;
        float dy = t->y - oy + (float)(i - 2) * 82.0f;
        float d = mp_sqrtf(dx * dx + dy * dy) + 1.0f;
        t->vx = mp_clampf(t->vx + (dx / d) * 165.0f, -210.0f, 210.0f);
        t->vy = mp_clampf(t->vy + (dy / d) * 115.0f, -150.0f, 150.0f);
        t->dart_t = 1.1f;
    }

    if (ctx && ctx->audio) {
        mp_audio_sfx(ctx->audio, MP_SFX_POP);
        mp_audio_note(ctx->audio, MP_WAVE_SINE, 300.0f, 860.0f, 110u, 0.25f);
    }
    if (ctx && ctx->haptic) {
        ctx->haptic(ctx, heavy ? MP_HAPTIC_HEAVY : MP_HAPTIC_CLICK);
    }
}

static void aq_trigger_puffer_puff(mp_ctx_t *ctx, aq_state_t *st)
{
    aq_swimmer_t *pf = &st->heroes[4];
    pf->puff_ms = 3000u;
    pf->puff_v = 11.5f;
    pf->dart_t = 0.7f;
    if (st->interact_count[AQ_SP_PUFFER] < 999u) {
        st->interact_count[AQ_SP_PUFFER]++;
    }
    if (st->xp < 9999u) st->xp += 5u;
    st->mood = mp_clampf(st->mood + 4.0f, 20.0f, 100.0f);

    aq_spawn_ripple(st, pf->x, pf->y, 74.0f, true);
    for (int b = 0; b < 8; ++b) {
        float ang = (float)b * (AQ_TWO_PI_F / 8.0f) + aq_rand_range(st, -0.2f, 0.2f);
        aq_spawn_burst_bubble(st, pf->x + mp_cosf(ang) * 16.0f,
                              pf->y + mp_sinf(ang) * 16.0f, 2.2f, 4.6f);
        aq_spawn_spark(st, pf->x + mp_cosf(ang) * 18.0f, pf->y + mp_sinf(ang) * 18.0f,
                       mp_cosf(ang) * 65.0f, mp_sinf(ang) * 65.0f - 12.0f,
                       0.55f, 2.4f, 0xFEF08Au);
    }

    if (ctx && ctx->audio) {
        mp_audio_sfx(ctx->audio, MP_SFX_POP);
        mp_audio_note(ctx->audio, MP_WAVE_SINE, 260.0f, 690.0f, 145u, 0.34f);
    }
    if (ctx && ctx->haptic) {
        ctx->haptic(ctx, MP_HAPTIC_ALERT);
    }
    if (ctx && ctx->toast) {
        ctx->toast(ctx, ctx->lang_en ? "Puffer puffed up!" : "萌河豚鼓气啦!");
    }
}

/* ── Lifecycle: Hero Frame 1 Choreographed Initialization ─────────────────── */
static void aq_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    aq_state_t *st = (aq_state_t *)state;
    memset(st, 0, sizeof(*st));

    st->rng = (ctx && ctx->now_ms) ? (ctx->now_ms ^ 0x5A3C9E17u) : 0x13579BDFu;
    st->style = last_style;
    st->variant = variants[last_style];
    st->controls_ms = 4200;
    st->theme = AQ_THEME_DAY;
    st->tab = (tab == 1u) ? 1u : 0u;
    st->clock_on = false;
    st->sim_t = 1.4f; /* Pre-warmed gentle sway phase for Frame 1 */
    st->satiety = 88.0f;
    st->mood = 92.0f;
    st->xp = 0;
    st->dex_focus = -1;
    st->bg_cache = NULL;
    st->bg_cache_key = 0xFFu;
    st->bg_cache_failed = false;

    /* Choreographed Frame 1 Hero Composition (balanced across all 4 quadrants) */
    /* 0: 小丑鱼 尼莫 — nestled affectionately above right sea anemone */
    st->heroes[0] = (aq_swimmer_t){
        .x = 362.0f, .y = 294.0f, .vx = -18.0f, .vy = -4.0f,
        .tx = 374.0f, .ty = 286.0f, .face = -1.0f, .phase = 0.6f,
        .scale = 1.00f, .wander_t = 2.4f, .species = AQ_SP_CLOWN
    };
    /* 1: 蓝吊 多莉 — vibrant mid-left cruiser heading rightward */
    st->heroes[1] = (aq_swimmer_t){
        .x = 148.0f, .y = 248.0f, .vx = 32.0f, .vy = -5.0f,
        .tx = 310.0f, .ty = 228.0f, .face = 1.0f, .phase = 1.9f,
        .scale = 1.04f, .wander_t = 3.2f, .species = AQ_SP_TANG
    };
    /* 2: 招财锦鲤 — graceful centerpiece cruising right in upper-mid water */
    st->heroes[2] = (aq_swimmer_t){
        .x = 228.0f, .y = 166.0f, .vx = 24.0f, .vy = 2.0f,
        .tx = 350.0f, .ty = 178.0f, .face = 1.0f, .phase = 0.3f,
        .scale = 1.08f, .wander_t = 3.8f, .species = AQ_SP_KOI
    };
    /* 3: 夜光水母 — dreamy upper-left bioluminescent drifter */
    st->heroes[3] = (aq_swimmer_t){
        .x = 104.0f, .y = 152.0f, .vx = 6.0f, .vy = -7.0f,
        .tx = 122.0f, .ty = 142.0f, .face = 1.0f, .phase = 1.1f,
        .scale = 1.02f, .wander_t = 4.2f, .species = AQ_SP_JELLY
    };
    /* 4: 萌河豚 — adorable mid-right focal point inviting an immediate tap! */
    st->heroes[4] = (aq_swimmer_t){
        .x = 278.0f, .y = 262.0f, .vx = -15.0f, .vy = 3.0f,
        .tx = 212.0f, .ty = 258.0f, .face = -1.0f, .phase = 2.5f,
        .scale = 1.00f, .wander_t = 3.0f, .species = AQ_SP_PUFFER
    };

    /* 5-Fish Neon Tetra Boids School in tight luminous upper-right formation */
    static const float k_tx[AQ_TETRA_N] = {338.0f, 356.0f, 368.0f, 352.0f, 382.0f};
    static const float k_ty[AQ_TETRA_N] = {138.0f, 126.0f, 142.0f, 152.0f, 134.0f};
    for (int i = 0; i < AQ_TETRA_N; ++i) {
        st->tetras[i] = (aq_tetra_t){
            .x = k_tx[i], .y = k_ty[i],
            .vx = -36.0f, .vy = (i & 1) ? 4.0f : -4.0f,
            .face = -1.0f, .phase = (float)i * 1.15f, .dart_t = 0.0f
        };
    }
    st->flock_tx = 185.0f;
    st->flock_ty = 136.0f;
    st->flock_t = 3.0f;

    if (ctx && ctx->store) memcpy(st->meals,ctx->store->fish_meals,sizeof(st->meals));
    for (int i = 0; i < 10; ++i) {
        unsigned species = i < 5 ? st->heroes[i].species : AQ_SP_TETRA;
        st->feed_count[species] += st->meals[i];
        st->eaten += st->meals[i];
    }
    st->population = aq_population(st->eaten);
    st->xp = mp_clampi(st->eaten*3,0,9999);
    static const float positions[5][2] = {{346,325},{136,270},{268,135},{93,121},{245,380}};
    for (int i = 0; i < 5; ++i) {
        aq_swimmer_t *f = &st->heroes[i];
        f->scale = aq_size(st,i);
        f->x = positions[i][0];
        f->y = positions[i][1];
        f->heading = mp_atan2f(f->vy, f->vx);
    }

    /* Pre-seed 24 steady pearl airstone bubbles spanning full height on Frame 1 */
    for (int i = 0; i < 24; ++i) {
        float frac = (float)i / 24.0f;
        uint32_t h = aq_hash_u32((uint32_t)i * 97u + 19u);
        float spread = ((float)(h & 255u) * (1.0f / 255.0f) - 0.5f) * 20.0f;
        st->bubbles[i].active = true;
        st->bubbles[i].burst = false;
        st->bubbles[i].x = 54.0f + spread;
        st->bubbles[i].y = 92.0f + frac * 268.0f;
        st->bubbles[i].vy = 34.0f + (float)((h >> 8) & 31u) * 1.1f;
        st->bubbles[i].radius = 1.7f + (float)((h >> 16) & 15u) * 0.19f;
        st->bubbles[i].phase = (float)((h >> 20) & 255u) * (AQ_TWO_PI_F / 255.0f);
    }
}

static void aq_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    if (!state) return;
    aq_state_t *st = (aq_state_t *)state;
    if (st->save_ms && ctx && ctx->request_save) ctx->request_save(ctx);
    st->save_ms = 0;
    if (st->bg_cache) {
        aq_psram_free(st->bg_cache);
        st->bg_cache = NULL;
    }
    st->bg_cache_key = 0xFFu;
    st->bg_cache_failed = false;
}

/* ── Pellet Search & Eating Helper ────────────────────────────────────────── */
static int aq_find_nearest_pellet(const aq_state_t *st, float x, float y, float max_dist)
{
    int best = -1;
    float best_d2 = max_dist * max_dist;
    for (int i = 0; i < AQ_PELLET_MAX; ++i) {
        if (!st->pellets[i].active) continue;
        float dx = st->pellets[i].x - x;
        float dy = st->pellets[i].y - y;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static void aq_eat_pellet(mp_ctx_t *ctx, aq_state_t *st, int pellet_idx, int slot)
{
    if (slot < 0 || slot >= st->population) return;
    int species = slot < 5 ? st->heroes[slot].species : AQ_SP_TETRA;
    if (pellet_idx < 0 || pellet_idx >= AQ_PELLET_MAX) return;
    aq_pellet_t *p = &st->pellets[pellet_idx];
    if (!p->active) return;

    float px = p->x;
    float py = p->y;
    p->active = false;

    st->satiety = mp_clampf(st->satiety + 4.5f, 0.0f, 100.0f);
    st->mood = mp_clampf(st->mood + 2.5f, 0.0f, 100.0f);
    if (st->meals[slot] < 999) {
        st->meals[slot]++;
        st->feed_count[species]++;
        st->eaten++;
        st->xp = mp_clampi(st->xp+3,0,9999);
        if (ctx && ctx->store) {
            ctx->store->fish_meals[slot] = st->meals[slot];
            if (!st->save_ms) st->save_ms = 2500;
        }
        st->progress_ms = 2800;
        int next = aq_population(st->eaten);
        if (next > st->population) {
            int newborn = st->population;
            st->population = next;
            mp_care_event(MP_NEW_FRY);
            if (ctx) mp_notify_post(ctx, MP_APP_LIQUID, 1, 0,
                                    ctx->lang_en ? "New fry in your tank" : "新鱼苗加入了鱼群", NULL);
            float x = newborn < 5 ? st->heroes[newborn].x : st->tetras[newborn-5].x;
            float y = newborn < 5 ? st->heroes[newborn].y : st->tetras[newborn-5].y;
            aq_spawn_ripple(st,x,y,72,false);
            if (ctx && ctx->toast) ctx->toast(ctx,ctx->lang_en ? "New fry!" : "新鱼苗来了");
        }
    }

    /* Mouth-chomp golden crumb sparkle + tiny satisfied bubble */
    for (int k = 0; k < 5; ++k) {
        float ang = (float)k * (AQ_TWO_PI_F / 5.0f) + aq_rand_range(st, -0.3f, 0.3f);
        aq_spawn_spark(st, px, py,
                       mp_cosf(ang) * aq_rand_range(st, 22.0f, 52.0f),
                       mp_sinf(ang) * aq_rand_range(st, 22.0f, 48.0f) - 8.0f,
                       0.42f, 2.0f, (k & 1) ? 0xFFF3B0u : 0xF59E0Bu);
    }
    aq_spawn_burst_bubble(st, px, py - 3.0f, 1.5f, 2.6f);

    if (ctx && ctx->audio) {
        mp_audio_note(ctx->audio, MP_WAVE_SINE, 720.0f, 1280.0f, 44u, 0.16f);
    }
    if (ctx && ctx->haptic) {
        ctx->haptic(ctx, MP_HAPTIC_SOFT);
    }
}

/* ── Physics & Living AI Simulation Tick ──────────────────────────────────── */
static void aq_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!state) return;
    aq_state_t *st = (aq_state_t *)state;
    float dt = mp_clampf((float)dt_ms * 0.001f, 0.004f, 0.067f);

    if (st->save_ms) {
        st->save_ms = dt_ms < st->save_ms ? st->save_ms-dt_ms : 0;
        if (!st->save_ms && ctx && ctx->request_save) ctx->request_save(ctx);
    }
    st->progress_ms = dt_ms < st->progress_ms ? st->progress_ms-dt_ms : 0;
    st->controls_ms = dt_ms < st->controls_ms ? st->controls_ms - dt_ms : 0;
    st->follow_s = st->tab ? 0.0f : mp_clampf(st->follow_s - dt, 0.0f, 1.25f);
    st->flee_s = mp_clampf(st->flee_s - dt, 0.0f, 0.65f);
    st->lure_vx *= 1.0f - 5.5f * dt;
    st->lure_vy *= 1.0f - 5.5f * dt;
    st->sim_t += dt;
    if (st->sim_t > 2000.0f) st->sim_t -= 2000.0f;

    if (st->feed_flash_ms > 0u) {
        st->feed_flash_ms = (dt_ms >= st->feed_flash_ms) ? 0u : (st->feed_flash_ms - dt_ms);
    }
    if (st->burst_cd_ms > 0u) {
        st->burst_cd_ms = (dt_ms >= st->burst_cd_ms) ? 0u : (st->burst_cd_ms - dt_ms);
    }
    if (st->dex_focus_ms > 0u) {
        st->dex_focus_ms = (dt_ms >= st->dex_focus_ms) ? 0u : (st->dex_focus_ms - dt_ms);
        if (st->dex_focus_ms == 0u) st->dex_focus = -1;
    }

    /* Gentle natural digestion so feeding always stays meaningful */
    st->satiety = mp_clampf(st->satiety - dt * 0.055f, 18.0f, 100.0f);

    /* 1. BMI270 Tilt & Sloshing Water Surface Physics */
    float target_tilt = 0.0f;
    float target_drift = 0.0f;
    if (ctx && ctx->sensors && ctx->sensors->imu_valid) {
        /* Lateral tilt from roll_deg (derived from ay_g) keeps resting upright/flat dead level */
        float roll = mp_clampf(ctx->sensors->roll_deg, -38.0f, 38.0f);
        float ax_g = mp_clampf(ctx->sensors->ax_g, -8.0f, 8.0f);
        float ay_g = mp_clampf(ctx->sensors->ay_g, -8.0f, 8.0f);
        target_tilt = roll * 0.56f;
        target_drift = mp_clampf(-ay_g * 44.0f, -38.0f, 38.0f);

        float az_g = mp_clampf(ctx->sensors->az_g, -8.0f, 8.0f);
        if (st->imu_primed) {
            float dax = ax_g - st->prev_ax_g;
            float day = ay_g - st->prev_ay_g;
            float daz = az_g - st->prev_az_g;
            float jerk = fabsf(dax) + fabsf(day);
            /* Gravity rotates with the screen. Require a change in load as well. */
            float g2 = ax_g * ax_g + ay_g * ay_g + az_g * az_g;
            if (!st->tab && !st->burst_cd_ms && (g2 > 1.72f || g2 < 0.46f) &&
                dax * dax + day * day + daz * daz > 0.20f) {
                st->burst_cd_ms = 900u;
                aq_trigger_shockwave(ctx, st, AQ_TCX + mp_clampf(day * 78, -92, 92),
                                     AQ_TCY + mp_clampf(dax * 54, -68, 68), true);
            }
            if (jerk > 0.14f) {
                float kick = (day >= 0.0f ? 1.0f : -1.0f) * mp_clampf(jerk * 95.0f, 0.0f, 65.0f);
                st->slosh_vel = mp_clampf(st->slosh_vel + kick, -110.0f, 110.0f);
            }
        }
        st->prev_az_g = az_g;
        st->prev_ax_g = ax_g;
        st->prev_ay_g = ay_g;
        st->imu_primed = true;
    } else {
        st->imu_primed = false;
    }

    float tilt_acc = (target_tilt - st->water_tilt) * 26.0f - st->water_tilt_v * 5.2f;
    st->water_tilt_v = mp_clampf(st->water_tilt_v + tilt_acc * dt, -140.0f, 140.0f);
    st->water_tilt = mp_clampf(st->water_tilt + st->water_tilt_v * dt, -22.0f, 22.0f);

    float slosh_acc = -st->slosh_pos * 28.0f - st->slosh_vel * 2.7f;
    st->slosh_vel = mp_clampf(st->slosh_vel + slosh_acc * dt, -120.0f, 120.0f);
    st->slosh_pos = mp_clampf(st->slosh_pos + st->slosh_vel * dt, -18.0f, 18.0f);
    st->splash_amp *= mp_clampf(1.0f - dt * 2.8f, 0.0f, 1.0f);
    st->imu_drift_x += (target_drift - st->imu_drift_x) * mp_clampf(dt * 6.0f, 0.0f, 1.0f);

    /* 2. Food Pellets Sinking Physics */
    for (int i = 0; i < AQ_PELLET_MAX; ++i) {
        aq_pellet_t *p = &st->pellets[i];
        if (!p->active) continue;
        p->ttl -= dt;
        if (p->ttl <= 0.0f) {
            p->active = false;
            continue;
        }
        p->phase += dt * 3.4f;
        p->vx = p->vx * (1.0f - dt * 2.4f) +
                (mp_sinf(p->phase) * 14.0f - st->imu_drift_x * 0.25f) * dt;
        p->vy = mp_clampf(p->vy + 14.0f * dt, 14.0f, 34.0f);
        p->x += p->vx * dt;
        p->y += p->vy * dt;

        p->x = mp_clampf(p->x, (float)(AQ_TX + 28), (float)(AQ_TX + AQ_TW - 28));
        float sy = aq_surface_y(st, p->x) + 4.0f;
        float floor_y = aq_sand_y(p->x) - 3.0f;
        if (p->y < sy) p->y = sy;
        if (p->y >= floor_y) {
            p->y = floor_y;
            p->vx *= 0.85f;
            p->vy = 0.0f;
            p->ttl -= dt * 1.6f; /* dissolves gently on sand */
        }
    }

    /* 3. Rising Pearl Micro-Bubbles (drift opposite gravity tilt) */
    for (int i = 0; i < AQ_BUBBLE_MAX; ++i) {
        aq_bubble_t *b = &st->bubbles[i];
        if (!b->active) continue;
        b->phase += dt * 3.1f;
        b->y -= b->vy * dt;
        b->x += (mp_sinf(b->phase) * 9.5f + st->imu_drift_x * 0.65f) * dt;
        b->x = mp_clampf(b->x, (float)(AQ_TX + 22), (float)(AQ_TX + AQ_TW - 22));

        float top_y = aq_surface_y(st, b->x) + 3.0f;
        if (b->y <= top_y) {
            if (b->burst) {
                b->active = false;
            } else {
                /* Continuous left airstone bubble respawn */
                b->x = 52.0f + aq_rand_range(st, -9.0f, 11.0f);
                b->y = 358.0f + aq_rand_range(st, -4.0f, 4.0f);
                b->vy = aq_rand_range(st, 34.0f, 66.0f);
                b->radius = aq_rand_range(st, 1.6f, 4.4f);
                b->phase = aq_rand_range(st, 0.0f, AQ_TWO_PI_F);
            }
        }
    }

    /* 4. Ripples & Chomp Sparkles */
    for (int i = 0; i < AQ_RIPPLE_MAX; ++i) {
        aq_ripple_t *rp = &st->ripples[i];
        if (!rp->active) continue;
        rp->r += dt * (rp->shock ? 150.0f : 82.0f);
        rp->alpha = mp_clampf(1.0f - (rp->r / rp->max_r), 0.0f, 1.0f);
        if (rp->r >= rp->max_r || rp->alpha <= 0.02f) {
            rp->active = false;
        }
    }
    for (int i = 0; i < AQ_SPARK_MAX; ++i) {
        aq_spark_t *sp = &st->sparks[i];
        if (!sp->active) continue;
        sp->life -= dt;
        if (sp->life <= 0.0f) {
            sp->active = false;
            continue;
        }
        sp->vx *= (1.0f - dt * 3.5f);
        sp->vy = sp->vy * (1.0f - dt * 3.5f) - 12.0f * dt;
        sp->x += sp->vx * dt;
        sp->y += sp->vy * dt;
    }

    bool fleeing = st->flee_s > 0;
    bool following = !fleeing && st->follow_s > 0;
    float lead_x = st->lure_x + st->lure_vx * 0.105f;
    float lead_y = st->lure_y + st->lure_vy * 0.105f;
    float drive = mp_clampf((fabsf(st->lure_vx) + fabsf(st->lure_vy)) / 440.0f, 0, 1);

    /* 5. Update 5 Hero Living Species (Clown, Tang, Koi, Jelly, Puffer) */
    for (int i = 0; i < 5 && i < st->population; ++i) {
        aq_swimmer_t *f = &st->heroes[i];
        f->scale += (aq_size(st,i)-f->scale) * dt * 3;
        if (f->dart_t > 0.0f) f->dart_t = mp_clampf(f->dart_t - dt, 0.0f, 2.0f);
        if (f->chomp_t > 0.0f) f->chomp_t = mp_clampf(f->chomp_t - dt, 0.0f, 1.0f);

        /* Puffer inflation spring (1.8x spiky ball for 3s!) */
        if (f->species == AQ_SP_PUFFER) {
            if (f->puff_ms > 0u) {
                f->puff_ms = (dt_ms >= f->puff_ms) ? 0u : (f->puff_ms - dt_ms);
            }
            float p_tgt = (f->puff_ms > 0u) ? 1.0f : 0.0f;
            float p_acc = (p_tgt - f->puff) * 58.0f - f->puff_v * 7.8f;
            f->puff_v += p_acc * dt;
            f->puff = mp_clampf(f->puff + f->puff_v * dt, 0.0f, 1.12f);
        }

        float min_x = 52.0f;
        float max_x = 428.0f;
        float min_y = aq_surface_y(st, f->x) + 34.0f;
        float max_y = aq_sand_y(f->x) - 30.0f;

        if (f->species == AQ_SP_JELLY && (st->style == AQ_DEEP || st->style == AQ_REEF)) {
            int nearby = aq_find_nearest_pellet(st,f->x,f->y,24*f->scale);
            if (!fleeing && nearby >= 0) aq_eat_pellet(ctx,st,nearby,i);
            /* Pulsating jellyfish bell rhythm */
            f->phase += dt * (2.2f + f->dart_t * 2.0f);
            if (f->phase >= AQ_TWO_PI_F) f->phase -= AQ_TWO_PI_F;
            float pulse = mp_sinf(f->phase);
            f->wander_t -= dt;
            if (f->wander_t <= 0.0f) {
                f->wander_t = aq_rand_range(st, 3.2f, 5.5f);
                f->tx = aq_rand_range(st, 78.0f, 235.0f);
                f->ty = aq_rand_range(st, 126.0f, 232.0f);
            }
            float dx = f->tx - f->x;
            float dy = f->ty - f->y;
            if (following) {
                dx = (lead_x - f->x) * 2.6f;
                dy = (lead_y - f->y) * 2.2f;
            }
            float surge = (pulse > 0.15f) ? (pulse - 0.15f) * 34.0f : 0.0f;
            f->vx += (dx * 0.55f + st->imu_drift_x * 0.35f) * dt;
            f->vy += (dy * 0.65f - surge + 11.0f) * dt;
            f->vx *= (1.0f - dt * 1.9f);
            f->vy *= (1.0f - dt * 2.0f);
            f->vx = mp_clampf(f->vx, -55.0f, 55.0f);
            f->vy = mp_clampf(f->vy, -46.0f, 38.0f);
            f->x += f->vx * dt;
            f->y += f->vy * dt;
            if (f->x < min_x) { f->x = min_x; f->vx = fabsf(f->vx); }
            if (f->x > max_x) { f->x = max_x; f->vx = -fabsf(f->vx); }
            if (f->y < min_y + 10.0f) { f->y = min_y + 10.0f; f->vy = fabsf(f->vy) * 0.5f; }
            if (f->y > max_y - 36.0f) { f->y = max_y - 36.0f; f->vy = -fabsf(f->vy) * 0.6f; }
            continue;
        }

        /* Active food pursuit for swimming fish */
        int food_idx = (following || fleeing || f->puff > 0.35f) ? -1 : aq_find_nearest_pellet(st, f->x, f->y, 540.0f);
        float goal_x = f->tx;
        float goal_y = f->ty;
        float max_spd = 46.0f;
        float steer_k = 2.6f;

        if (f->species == AQ_SP_CLOWN) {
            max_spd = 52.0f;
            steer_k = 3.1f;
        } else if (f->species == AQ_SP_TANG) {
            max_spd = 68.0f;
            steer_k = 3.2f;
        } else if (f->species == AQ_SP_KOI) {
            max_spd = 42.0f;
            steer_k = 2.2f;
        } else if (f->species == AQ_SP_PUFFER) {
            max_spd = (f->puff > 0.25f) ? 20.0f : 42.0f;
            steer_k = 2.5f;
        }

        if (st->style == AQ_INK) max_spd *= 0.81f;
        if (st->style == AQ_PAPER) max_spd *= 1.17f;
        if (fleeing) {
            goal_x = f->x + f->vx;
            goal_y = f->y + f->vy;
            max_spd = (f->puff > 0.4f ? 62.0f : 138.0f) * (0.4f + st->flee_s);
            steer_k = 4.5f;
        } else if (following) {
            /* Different arrival lanes keep the animals visible at the fingertip. */
            static const int8_t lanes[5][2] = {{49, 37}, {-46, -30}, {35, -74}, {0, 0}, {-45, 76}};
            goal_x = mp_clampf(lead_x + lanes[i][0], min_x + 4, max_x - 4);
            goal_y = mp_clampf(lead_y + lanes[i][1], min_y + 4, max_y - 4);
            max_spd *= 3.2f + 1.6f * drive;
            steer_k *= 3.1f;
            f->wander_t = 0;
        } else if (food_idx >= 0) {
            goal_x = st->pellets[food_idx].x;
            goal_y = st->pellets[food_idx].y;
            max_spd *= 1.65f;
            steer_k *= 1.85f;
            float reach = st->style == AQ_REEF ? 20*f->scale : 28*f->scale;
            float hx = st->style == AQ_REEF || st->style == AQ_DEEP ? (f->face > 0 ? 1 : -1) : mp_cosf(f->heading);
            float hy = st->style == AQ_REEF || st->style == AQ_DEEP ? 0 : mp_sinf(f->heading);
            float mdx = goal_x - f->x - reach*hx;
            float mdy = goal_y - f->y - reach*hy;
            if (mdx * mdx + mdy * mdy < 16.0f * 16.0f ||
                (goal_x-f->x)*(goal_x-f->x) + (goal_y-f->y)*(goal_y-f->y) < 196) {
                aq_eat_pellet(ctx, st, food_idx, i);
                f->chomp_t = 0.32f;
            }
        } else {
            f->wander_t -= dt;
            float dgx = goal_x - f->x;
            float dgy = goal_y - f->y;
            if (f->wander_t <= 0.0f || (dgx * dgx + dgy * dgy < 26.0f * 26.0f)) {
                if (f->species == AQ_SP_CLOWN) {
                    /* Clownfish affectionately orbits near the right sea anemone */
                    f->wander_t = aq_rand_range(st, 2.0f, 3.8f);
                    if (aq_rand01(st) < 0.72f) {
                        f->tx = aq_rand_range(st, 308.0f, 408.0f);
                        f->ty = aq_rand_range(st, 250.0f, 312.0f);
                    } else {
                        f->tx = aq_rand_range(st, 210.0f, 360.0f);
                        f->ty = aq_rand_range(st, 210.0f, 296.0f);
                    }
                } else if (f->species == AQ_SP_TANG) {
                    /* Blue tang patrols wide reef arcs */
                    f->wander_t = aq_rand_range(st, 2.4f, 4.4f);
                    f->tx = aq_rand_range(st, 74.0f, 404.0f);
                    f->ty = aq_rand_range(st, 128.0f, 294.0f);
                } else if (f->species == AQ_SP_KOI) {
                    /* Koi cruises gracefully in upper-mid water */
                    f->wander_t = aq_rand_range(st, 3.0f, 5.2f);
                    f->tx = aq_rand_range(st, 96.0f, 392.0f);
                    f->ty = aq_rand_range(st, 122.0f, 224.0f);
                } else {
                    /* Puffer meanders cheerfully in mid-lower tank */
                    f->wander_t = aq_rand_range(st, 2.4f, 4.5f);
                    f->tx = aq_rand_range(st, 110.0f, 360.0f);
                    f->ty = aq_rand_range(st, 186.0f, 306.0f);
                }
                if (st->style != AQ_REEF) f->ty = aq_rand_range(st, 70, 405);
                goal_x = f->tx;
                goal_y = f->ty;
            }
        }

        if (!fleeing && f->dart_t > 0.0f) {
            max_spd *= (1.0f + f->dart_t * 0.85f);
        }

        float dx = goal_x - f->x;
        float dy = goal_y - f->y;
        float dist = mp_sqrtf(dx * dx + dy * dy) + 0.001f;
        float speed = following ? mp_clampf(dist * 5.6f, 0, max_spd) : max_spd;
        float desired_vx = (dx / dist) * speed;
        float desired_vy = (dy / dist) * speed * (following ? 0.96f : 0.72f) + mp_sinf(st->sim_t * 1.9f + (float)i * 1.4f) * 6.0f;

        /* Anticipate crossings to avoid stacking bodies around a target. */
        if (!fleeing) {
            float range = following || food_idx >= 0 ? 60 : 102;
            for (int k = 0; k < 5 && k < st->population; ++k) {
                if (k == i) continue;
                const aq_swimmer_t *other = &st->heroes[k];
                float rx = f->x - other->x + (f->vx - other->vx)*.19f;
                float ry = f->y - other->y + (f->vy - other->vy)*.19f;
                float d2 = rx*rx + ry*ry;
                if (d2 >= range*range) continue;
                float repulse = (range / (mp_sqrtf(d2)+1) - 1)*1.6f;
                desired_vx += rx * repulse;
                desired_vy += ry * repulse;
            }
        }
        f->vx += (desired_vx - f->vx) * mp_clampf(steer_k * dt, 0.0f, 1.0f);
        f->vy += (desired_vy - f->vy) * mp_clampf(steer_k * dt, 0.0f, 1.0f);

        float spd = mp_sqrtf(f->vx * f->vx + f->vy * f->vy);
        if (spd > max_spd * 1.35f) {
            float s = (max_spd * 1.35f) / spd;
            f->vx *= s;
            f->vy *= s;
            spd = max_spd * 1.35f;
        }

        f->x += f->vx * dt;
        f->y += f->vy * dt;

        /* Soft tank boundary containment */
        if (f->x < min_x) { f->x = min_x; f->vx = fabsf(f->vx) * 0.7f + 12.0f; }
        if (f->x > max_x) { f->x = max_x; f->vx = -fabsf(f->vx) * 0.7f - 12.0f; }
        if (f->y < min_y) { f->y = min_y; f->vy = fabsf(f->vy) * 0.5f + 6.0f; }
        if (f->y > max_y) { f->y = max_y; f->vy = -fabsf(f->vy) * 0.5f - 6.0f; }

        /* Smooth facing interpolation + speed-coupled swim undulation */
        if (fabsf(f->vx) > 4.0f) {
            float want_face = (f->vx >= 0.0f) ? 1.0f : -1.0f;
            f->face += (want_face - f->face) * mp_clampf(dt * 8.5f, 0.0f, 1.0f);
            if (fabsf(f->face) < 0.15f) f->face = (want_face > 0.0f) ? 0.15f : -0.15f;
        }
        /* Steer through the short arc and carry the bend down the spine. */
        float err = spd > 5 ? mp_atan2f(f->vy, f->vx) - f->heading : 0;
        if (err > AQ_PI_F) err -= AQ_TWO_PI_F;
        if (err < -AQ_PI_F) err += AQ_TWO_PI_F;
        f->heading += mp_clampf(err, -0.8f, 0.8f) * dt * (following || fleeing ? 11 : 6);
        if (f->heading > AQ_PI_F) f->heading -= AQ_TWO_PI_F;
        if (f->heading < -AQ_PI_F) f->heading += AQ_TWO_PI_F;
        f->turn += (mp_clampf(err, -1, 1) - f->turn) * dt * 7;
        float wave_rate = (st->style == AQ_INK ? 2.1f : 3.4f) + mp_clampf(spd * 0.059f, 0, 10);
        f->phase += dt * wave_rate;
        if (f->phase >= AQ_TWO_PI_F) f->phase -= AQ_TWO_PI_F;
    }

    int tetra_count = st->population - 5;
    if (tetra_count <= 0) return;
    /* 6. Boids Schooling Update for 5 Neon Tetras */
    st->flock_t -= dt;
    float cx_sum = 0.0f, cy_sum = 0.0f, vx_sum = 0.0f, vy_sum = 0.0f;
    for (int i = 0; i < tetra_count; ++i) {
        cx_sum += st->tetras[i].x;
        cy_sum += st->tetras[i].y;
        vx_sum += st->tetras[i].vx;
        vy_sum += st->tetras[i].vy;
    }
    float flock_cx = cx_sum * (1.0f / (float)tetra_count);
    float flock_cy = cy_sum * (1.0f / (float)tetra_count);
    float flock_vx = vx_sum * (1.0f / (float)tetra_count);
    float flock_vy = vy_sum * (1.0f / (float)tetra_count);

    int flock_food = aq_find_nearest_pellet(st, flock_cx, flock_cy, 300.0f);
    if (following) {
        st->flock_tx = mp_clampf(lead_x + 48, 60, 410);
        st->flock_ty = mp_clampf(lead_y - 32, 110, 305);
        st->flock_t = 0;
    } else if (flock_food >= 0) {
        st->flock_tx = st->pellets[flock_food].x;
        st->flock_ty = st->pellets[flock_food].y;
    } else if (st->flock_t <= 0.0f ||
               ((st->flock_tx - flock_cx) * (st->flock_tx - flock_cx) +
                (st->flock_ty - flock_cy) * (st->flock_ty - flock_cy) < 42.0f * 42.0f)) {
        st->flock_t = aq_rand_range(st, 2.8f, 4.8f);
        st->flock_tx = aq_rand_range(st, 96.0f, 386.0f);
        st->flock_ty = aq_rand_range(st, 118.0f, 246.0f);
    }

    for (int i = 0; i < tetra_count; ++i) {
        aq_tetra_t *t = &st->tetras[i];
        if (t->dart_t > 0.0f) t->dart_t = mp_clampf(t->dart_t - dt, 0.0f, 2.0f);

        /* Boids: Cohesion + Alignment + Separation + Goal seek */
        float sep_x = 0.0f, sep_y = 0.0f;
        for (int j = 0; j < tetra_count; ++j) {
            if (j == i) continue;
            float dx = t->x - st->tetras[j].x;
            float dy = t->y - st->tetras[j].y;
            float d2 = dx * dx + dy * dy;
            if (d2 < 24.0f * 24.0f && d2 > 0.01f) {
                float d = mp_sqrtf(d2);
                float push = (24.0f - d) / 24.0f;
                sep_x += (dx / d) * push * 135.0f;
                sep_y += (dy / d) * push * 135.0f;
            }
        }

        float gx = st->flock_tx - t->x;
        float gy = st->flock_ty - t->y;
        float gd = mp_sqrtf(gx * gx + gy * gy) + 0.001f;
        float goal_pull = (flock_food >= 0) ? 145.0f : 68.0f;

        float ax = (flock_cx - t->x) * 1.45f + (flock_vx - t->vx) * 1.8f + sep_x + (gx / gd) * goal_pull;
        float ay = (flock_cy - t->y) * 1.45f + (flock_vy - t->vy) * 1.8f + sep_y + (gy / gd) * goal_pull;

        if (fleeing) {
            ax = sep_x - t->vx * 0.9f;
            ay = sep_y - t->vy * 0.9f;
        } else if (following) {
            float seek = mp_clampf(4.2f * gd, 0, 198 + 100 * drive) / gd;
            ax = (gx * seek - t->vx) * 8.0f + sep_x * 4.0f;
            ay = (gy * seek - t->vy) * 8.0f + sep_y * 4.0f;
        }
        t->vx += ax * dt;
        t->vy += ay * dt;

        float spd = mp_sqrtf(t->vx * t->vx + t->vy * t->vy) + 0.001f;
        float max_s = (flock_food >= 0) ? 112.0f : (76.0f + t->dart_t * 60.0f);
        if (fleeing || following) max_s = 300;
        float min_s = following ? 8.0f : 32.0f;
        if (spd > max_s) {
            t->vx *= max_s / spd;
            t->vy *= max_s / spd;
            spd = max_s;
        } else if (spd < min_s) {
            t->vx *= min_s / spd;
            t->vy *= min_s / spd;
            spd = min_s;
        }

        t->x += t->vx * dt;
        t->y += t->vy * dt;

        float tmin_y = aq_surface_y(st, t->x) + 22.0f;
        float tmax_y = aq_sand_y(t->x) - 34.0f;
        if (t->x < (float)(AQ_TX + 34)) { t->x = (float)(AQ_TX + 34); t->vx = fabsf(t->vx); }
        if (t->x > (float)(AQ_TX + AQ_TW - 34)) { t->x = (float)(AQ_TX + AQ_TW - 34); t->vx = -fabsf(t->vx); }
        if (t->y < tmin_y) { t->y = tmin_y; t->vy = fabsf(t->vy); }
        if (t->y > tmax_y) { t->y = tmax_y; t->vy = -fabsf(t->vy); }

        if (fabsf(t->vx) > 3.0f) {
            float wf = (t->vx >= 0.0f) ? 1.0f : -1.0f;
            t->face += (wf - t->face) * mp_clampf(dt * 11.0f, 0.0f, 1.0f);
        }
        t->phase += dt * (7.5f + spd * 0.13f);
        if (t->phase >= AQ_TWO_PI_F) t->phase -= AQ_TWO_PI_F;

        /* Check if this tetra grabs a pellet */
        int near_p = aq_find_nearest_pellet(st, t->x, t->y, 13.0f);
        if (!fleeing && near_p >= 0) {
            aq_eat_pellet(ctx, st, near_p, 5+i);
        }
    }
}

/* ── Input & Back Handling ────────────────────────────────────────────────── */
static bool aq_back(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    aq_state_t *st = (aq_state_t *)state;
    if (st->tab != 0u) {
        st->tab = 0u;
        return true;
    }
    return false;
}

static void aq_select_style(mp_ctx_t *ctx, aq_state_t *st, int style)
{
    st->style = last_style = (uint8_t)(style % AQ_STYLES);
    st->variant = variants[st->style];
    if (st->style != AQ_REEF) {
        st->heroes[4].puff_ms = 0u;
        st->heroes[4].puff = 0.0f;
        st->heroes[4].puff_v = 0.0f;
    }
    st->tab = 0;
    st->controls_ms = 2200;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void aq_cycle_theme(mp_ctx_t *ctx, aq_state_t *st)
{
    st->theme = (uint8_t)((st->theme + 1u) % AQ_THEME_COUNT);
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

/* A decaying target survives release but cannot stick after gesture cancellation. */
static void aq_guide(aq_state_t *st, const mp_input_evt_t *ev)
{
    float seconds = mp_clampf((float)(ev->now_ms - st->lure_ms) * 0.001f, 0.016f, 0.09f);
    st->lure_ms = ev->now_ms;
    st->lure_x = ev->x;
    st->lure_y = ev->y;
    float k = st->follow_s > 0 ? 0.52f : 1.0f;
    st->lure_vx += (mp_clampf(ev->dx / seconds, -480, 480) - st->lure_vx) * k;
    st->lure_vy += (mp_clampf(ev->dy / seconds, -480, 480) - st->lure_vy) * k;
    st->follow_s = 1.25f;
}

static void aq_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    aq_state_t *st = (aq_state_t *)state;

    if (ev->type == MP_INP_IMU_SHAKE) {
        if (!st->tab && st->burst_cd_ms == 0u) {
            st->burst_cd_ms = 900u;
            aq_trigger_shockwave(ctx, st, AQ_TCX, AQ_TCY, true);
        }
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK) {
        st->tab = 0u;
        aq_drop_food(ctx, st, AQ_TCX, AQ_WATER_Y + 20.0f, 5);
        return;
    }

    if (ev->type == MP_INP_INTERACT_LEFT) {
        aq_select_style(ctx, st, st->style + 1);
        return;
    }

    if (ev->type == MP_INP_INTERACT_RIGHT) {
        st->tab = 0u;
        aq_drop_food(ctx, st, AQ_TCX + aq_rand_range(st, -32.0f, 32.0f),
                     AQ_WATER_Y + 20.0f, 3);
        return;
    }

    if (!st->tab && !st->clock_on && (st->controls_ms || st->progress_ms) &&
        ev->type == MP_INP_TAP && ev->y >= 23 && ev->y <= 63 && ev->x <= 455) {
        char buf[80];
        aq_progress(st,ctx->lang_en,buf,sizeof(buf));
        if (ev->x >= 455 - mp_font_measure(MP_FONT_SM,buf) - 32) {
            if (ctx->trigger_xiaozhi) ctx->trigger_xiaozhi(ctx,"查鱼缸进度");
            return;
        }
    }
    /* A bottom tap brings back the drawer without dropping food. */
    if (!st->tab && (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP)) {
        if (!st->controls_ms && ev->y >= 385) {
            st->controls_ms = 5000;
            return;
        }
        if (st->controls_ms && ev->y >= 362 && ev->y < AQ_BAR_Y - 4) {
            int index = mp_clampi((ev->x - 30) / 60, 0, AQ_STYLES - 1);
            if (index == st->style) variants[index] = (st->variant + 1) % 3;
            aq_select_style(ctx, st, index);
            return;
        }
        if (st->controls_ms && ev->y >= AQ_BAR_Y - 4) st->controls_ms = 4200;
    }
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
        ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN) {
        if (st->tab == 1u && ev->type == MP_INP_SWIPE_RIGHT) {
            st->tab = 0u;
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab == 0u && mp_ui_hit_rect(ev->x, ev->y, 0, 0, 480, 480)) {
            /* A short gesture may arrive as DOWN + UP only. */
            if (!st->follow_s || ev->now_ms - st->lure_ms > 110u) aq_guide(st, ev);
            st->slosh_vel = mp_clampf(st->slosh_vel + (float)ev->dx * 0.45f, -100.0f, 100.0f);
            aq_spawn_ripple(st, (float)ev->x, (float)ev->y, 44.0f, false);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
        return;
    }

    if (ev->type == MP_INP_DOUBLE_TAP) {
        if (st->tab == 0u && (!st->controls_ms || !mp_ui_hit_back(ev->x, ev->y)) && ev->y < AQ_BAR_Y - 4 &&
            mp_ui_hit_rect(ev->x, ev->y, 0, 0, 480, 480)) {
            aq_trigger_shockwave(ctx, st, (float)ev->x, (float)ev->y, false);
            return;
        }
    }

    if (ev->type == MP_INP_MOVE || ev->type == MP_INP_LONG_PRESS) {
        if (!st->tab && st->controls_ms && ev->y >= 360) return;
        if (st->tab == 0u && mp_ui_hit_rect(ev->x, ev->y, 0, 0, 480, 480)) {
            if (ev->type == MP_INP_LONG_PRESS || ev->dx || ev->dy) aq_guide(st, ev);
            st->slosh_vel = mp_clampf(st->slosh_vel + (float)ev->dx * 0.55f, -95.0f, 95.0f);
            if (ctx->now_ms - st->last_stir_ms >= 150u && (abs((int)ev->dx) + abs((int)ev->dy)) >= 6) {
                st->last_stir_ms = ctx->now_ms;
                aq_spawn_ripple(st, (float)ev->x, (float)ev->y, 38.0f, false);
                aq_spawn_burst_bubble(st, (float)ev->x, (float)ev->y, 1.5f, 2.8f);
            }
        }
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Back is only active while the button is visible. */
    if ((st->tab && mp_ui_hit_back(ev->x, ev->y)) ||
        (!st->tab && st->controls_ms && mp_ui_hit_rect(ev->x, ev->y, 13, 12, 64, 64))) {
        if (st->tab != 0u) {
            st->tab = 0u;
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (ctx->go_home) {
            ctx->go_home(ctx);
        }
        return;
    }

    /* Slim Bottom Flat Bar (y >= 428): 投喂 | 日间/落日/夜光 | 图鉴 | 时钟 */
    if (ev->y >= AQ_BAR_Y - 4) {
        int col;
        if (ev->x < AQ_BAR_X0 + AQ_BAR_COL_W) col = 0;
        else if (ev->x < AQ_BAR_X0 + AQ_BAR_COL_W * 2) col = 1;
        else if (ev->x < AQ_BAR_X0 + AQ_BAR_COL_W * 3) col = 2;
        else col = 3;

        if (col == 0) {
            st->tab = 0u;
            aq_drop_food(ctx, st, AQ_TCX + aq_rand_range(st, -38.0f, 38.0f),
                         AQ_WATER_Y + 22.0f, 3);
        } else if (col == 1) {
            aq_cycle_theme(ctx, st);
        } else if (col == 2) {
            st->tab = (st->tab == 0u) ? 1u : 0u;
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            st->clock_on = !st->clock_on;
            if (st->clock_on) st->tab = 0u;
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Catalog (图鉴) Card Tap — triggers lively mini-specimen reaction */
    if (st->tab == 1u) {
        if (mp_ui_hit_rect(ev->x, ev->y, AQ_TX + 4, AQ_TY + 4, AQ_TW - 8, AQ_TH - 8)) {
            int c = (ev->x >= 240) ? 1 : 0;
            int r = mp_clampi((ev->y - (AQ_TY + 6)) / 120, 0, 2);
            int idx = r * 2 + c;
            st->dex_focus = (int8_t)idx;
            st->dex_focus_ms = 2200u;
            if (idx >= 0 && idx < AQ_SP_COUNT && st->interact_count[idx] < 999u) {
                st->interact_count[idx]++;
            }
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_POP);
            if (ctx->haptic) {
                ctx->haptic(ctx, (idx == AQ_SP_PUFFER) ? MP_HAPTIC_ALERT : MP_HAPTIC_TICK);
            }
        }
        return;
    }

    /* Tank Interactive Tap */
    if (mp_ui_hit_rect(ev->x, ev->y, 0, 0, 480, 480)) {
        st->controls_ms = 0;
        st->follow_s = 0;
        float fx = (float)ev->x;
        float fy = (float)ev->y;

        /* Priority 1: Check direct tap on 萌河豚 (only inflates in AQ_REEF) */
        aq_swimmer_t *pf = &st->heroes[4];
        float pdx = fx - pf->x;
        float pdy = fy - pf->y;
        float hit_r = (st->style == AQ_REEF) ? (36.0f + pf->puff * 14.0f) : 32.0f;
        if (st->population >= 5 && pdx * pdx + pdy * pdy <= hit_r * hit_r) {
            if (st->style == AQ_REEF) {
                aq_trigger_puffer_puff(ctx, st);
                return;
            }
            pf->dart_t = 0.95f;
            float d = mp_sqrtf(pdx * pdx + pdy * pdy) + 1.0f;
            pf->vx = mp_clampf(pf->vx - (pdx / d) * 110.0f, -180.0f, 180.0f);
            pf->vy = mp_clampf(pf->vy - (pdy / d) * 80.0f, -120.0f, 120.0f);
            aq_spawn_ripple(st, pf->x, pf->y, (st->style == AQ_DEEP) ? 68.0f : 52.0f,
                            st->style == AQ_DEEP);
            if (st->style == AQ_DEEP) {
                float lx = pf->x + (pf->face > 0.0f ? 1.0f : -1.0f) * 38.0f * pf->scale;
                float ly = pf->y - 24.0f * pf->scale;
                for (int b = 0; b < 8; ++b) {
                    float ang = (float)b * (AQ_TWO_PI_F / 8.0f);
                    aq_spawn_spark(st, lx, ly,
                                   mp_cosf(ang) * 58.0f, mp_sinf(ang) * 58.0f,
                                   0.65f, 2.8f, 0xFFCE7Bu);
                }
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
            }
            if (st->interact_count[AQ_SP_PUFFER] < 999u) {
                st->interact_count[AQ_SP_PUFFER]++;
            }
        }

        /* Priority 2: Check tap directly on another hero creature for friendly reaction */
        for (int i = 0; i < 4 && i < st->population; ++i) {
            aq_swimmer_t *f = &st->heroes[i];
            float dx = fx - f->x;
            float dy = fy - f->y;
            if (dx * dx + dy * dy <= 28.0f * 28.0f) {
                f->dart_t = 0.85f;
                if (f->species < AQ_SP_COUNT && st->interact_count[f->species] < 999u) {
                    st->interact_count[f->species]++;
                }
                break;
            }
        }

        /* Open water tap: drop 3 sinking golden food pellets + ripple + bloop! */
        aq_drop_food(ctx, st, fx, fy, 3);
    }
}

static bool aq_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                       int32_t p1, const char *p2, char *reply, size_t cap)
{
    if (!state || !action) return false;
    aq_state_t *st = (aq_state_t *)state;

    if (!strcmp(action,"auto_feed")) {
        if (st->tab) return false;
        action = "feed";
    }
    if (strcmp(action, "feed") == 0 || strcmp(action, "food") == 0) {
        st->tab = 0u;
        int n = (p1 >= 1 && p1 <= 8) ? (int)p1 : 3;
        aq_drop_food(ctx, st, AQ_TCX, AQ_WATER_Y + 24.0f, n);
        if (reply && cap > 0u) {
            snprintf(reply, cap, "Dropped %d pellets (satiety %d%%)", n, (int)(st->satiety + 0.5f));
        }
        return true;
    }
    if (!strcmp(action, "growth")) {
        if (reply && cap) aq_progress(st,ctx->lang_en,reply,cap);
        return true;
    }
    if (!strcmp(action, "variant")) {
        if (p1 < 1 || p1 > 3) return false;
        variants[st->style] = st->variant = p1 - 1;
        st->controls_ms = 2200;
        if (reply && cap) snprintf(reply, cap, "%s %d", aq_style_names[st->style], (int)p1);
        return true;
    }
    if (!strcmp(action, "style")) {
        int i = p1;
        if (p2 && *p2) {
            for (i = 0; i < AQ_STYLES; ++i)
                if (!strcasecmp(p2, aq_style_names[i]) || !strcmp(p2, aq_style_zh[i])) break;
        }
        if (i < 0 || i >= AQ_STYLES) return false;
        aq_select_style(ctx, st, i);
        if (reply && cap) snprintf(reply, cap, "%s", aq_style_names[i]);
        return true;
    }
    if (strcmp(action, "theme") == 0 || strcmp(action, "light") == 0 || strcmp(action, "mode") == 0) {
        if (p2 && *p2) {
            if (strcmp(p2, "dusk") == 0 || strcmp(p2, "sunset") == 0) st->theme = AQ_THEME_DUSK;
            else if (strcmp(p2, "night") == 0 || strcmp(p2, "neon") == 0) st->theme = AQ_THEME_NIGHT;
            else st->theme = AQ_THEME_DAY;
        } else if (p1 >= 0 && p1 < AQ_THEME_COUNT) {
            st->theme = (uint8_t)p1;
        } else {
            st->theme = (uint8_t)((st->theme + 1u) % AQ_THEME_COUNT);
        }
        if (reply && cap > 0u) {
            snprintf(reply, cap, "Aquarium theme set to %u", (unsigned)st->theme);
        }
        return true;
    }
    if (strcmp(action, "puff") == 0 || strcmp(action, "puffer") == 0) {
        if (st->style != AQ_REEF || st->population < 5) return false;
        st->tab = 0u;
        aq_trigger_puffer_puff(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "Pufferfish inflated 1.8x");
        return true;
    }
    if (strcmp(action, "clock") == 0) {
        st->clock_on = (p1 == 0) ? false : ((p1 == 1) ? true : !st->clock_on);
        if (st->clock_on) st->tab = 0u;
        if (reply && cap > 0u) snprintf(reply, cap, "Aquarium clock %s", st->clock_on ? "ON" : "OFF");
        return true;
    }
    if (strcmp(action, "dex") == 0 || strcmp(action, "catalog") == 0) {
        st->tab = (p1 == 0) ? 0u : ((p1 == 1) ? 1u : (uint8_t)(st->tab ^ 1u));
        if (reply && cap > 0u) snprintf(reply, cap, "Aquarium catalog %s", st->tab ? "OPEN" : "CLOSED");
        return true;
    }
    if (strcmp(action, "shake") == 0 || strcmp(action, "splash") == 0 || strcmp(action, "bubble") == 0) {
        st->tab = 0u;
        aq_trigger_shockwave(ctx, st, AQ_TCX, AQ_TCY, true);
        if (reply && cap > 0u) snprintf(reply, cap, "Aquarium shockwave + bubbles");
        return true;
    }
    return false;
}

static void aq_draw_eye(mp_canvas_t *fb, float ex, float ey, float r, float look_dx, bool startled)
{
    float er = startled ? (r * 1.38f) : r;
    mp_gfx_fill_circle(fb, ex, ey, er + 1.0f, mp_rgb565(0x0A101Au), 245u);
    mp_gfx_fill_circle(fb, ex, ey, er, MP_C_WHITE, 255u);
    float pr = startled ? (er * 0.44f) : (er * 0.56f);
    mp_gfx_fill_circle(fb, ex + look_dx * (er * 0.22f), ey, pr, mp_rgb565(0x060910u), 255u);
    mp_gfx_fill_circle(fb, ex - er * 0.28f, ey - er * 0.30f, er * 0.28f, MP_C_WHITE, 255u);
}

/* Species 0: 小丑鱼 尼莫 — vibrant #FF6B1A orange + 3 black-rimmed crisp white bands */
static void draw_clownfish(mp_canvas_t *fb, float cx, float cy, float face,
                           float scale, float phase, uint8_t theme)
{
    float dir = face * 0.76f + (face >= 0.0f ? 0.24f : -0.24f);
    float s = scale;
    float wig1 = mp_sinf(phase) * 2.8f * s;
    float wig2 = mp_sinf(phase - 1.2f) * 5.2f * s;

    uint16_t c_org  = mp_rgb565(0xFF6B1Au);
    uint16_t c_hi   = mp_rgb565(0xFFA252u);
    uint16_t c_shd  = mp_rgb565(0xC94308u);
    uint16_t c_blk  = mp_rgb565(0x10131Au);
    uint16_t c_wht  = MP_C_WHITE;
    if (theme == AQ_THEME_NIGHT) {
        c_org = mp_rgb565(0xFF7B29u);
    }

    /* Undulating rounded orange caudal tail fin with black rim */
    float tail_bx = cx - dir * 13.0f * s;
    float tail_by = cy + wig1 * 0.65f;
    float tail_ex = cx - dir * 23.0f * s;
    float tail_ey = cy + wig2;
    mp_gfx_fill_tri(fb, tail_bx, tail_by,
                    tail_ex, tail_ey - 8.2f * s,
                    tail_ex, tail_ey + 8.2f * s, c_blk, 240u);
    mp_gfx_fill_tri(fb, tail_bx, tail_by,
                    tail_ex + dir * 1.4f * s, tail_ey - 6.8f * s,
                    tail_ex + dir * 1.4f * s, tail_ey + 6.8f * s, c_org, 250u);

    /* Scalloped dorsal & ventral fins (black-trimmed) */
    mp_gfx_fill_circle(fb, cx + dir * 1.0f * s, cy - 8.6f * s, 6.4f * s, c_blk, 235u);
    mp_gfx_fill_circle(fb, cx + dir * 1.0f * s, cy - 7.8f * s, 5.2f * s, c_org, 248u);
    mp_gfx_fill_circle(fb, cx - dir * 6.0f * s, cy - 7.2f * s + wig1 * 0.3f, 4.8f * s, c_blk, 235u);
    mp_gfx_fill_circle(fb, cx - dir * 6.0f * s, cy - 6.5f * s + wig1 * 0.3f, 3.8f * s, c_org, 248u);
    mp_gfx_fill_circle(fb, cx - dir * 3.5f * s, cy + 7.5f * s + wig1 * 0.3f, 4.2f * s, c_blk, 235u);
    mp_gfx_fill_circle(fb, cx - dir * 3.5f * s, cy + 6.8f * s + wig1 * 0.3f, 3.2f * s, c_org, 248u);

    /* Articulated 5-segment plump body */
    static const float k_bx[5] = { 10.5f, 4.5f, -2.0f, -8.0f, -13.0f };
    static const float k_br[5] = {  7.6f, 9.8f,  9.6f,  7.4f,   4.8f };
    for (int i = 4; i >= 0; --i) {
        float w_off = (i >= 2) ? wig1 * ((float)(i - 1) * 0.30f) : 0.0f;
        float px = cx + dir * k_bx[i] * s;
        float py = cy + w_off;
        float r = k_br[i] * s;
        mp_gfx_fill_circle(fb, px, py + 0.8f * s, r, c_shd, 250u);
        mp_gfx_fill_circle(fb, px, py, r * 0.94f, c_org, 255u);
        if (i <= 2) {
            mp_gfx_fill_circle(fb, px, py - r * 0.34f, r * 0.48f, c_hi, 175u);
        }
    }

    /* 3 Crisp White Saddle Bands with Thin Black Outlines */
    /* Band 1: Head collar */
    mp_gfx_line(fb, cx + dir * 6.8f * s, cy - 7.8f * s, cx + dir * 6.2f * s, cy + 7.8f * s, 4.8f * s, c_blk, 245u);
    mp_gfx_line(fb, cx + dir * 6.8f * s, cy - 7.4f * s, cx + dir * 6.2f * s, cy + 7.4f * s, 3.0f * s, c_wht, 255u);
    /* Band 2: Mid-body saddle */
    float m_y = cy + wig1 * 0.25f;
    mp_gfx_line(fb, cx - dir * 2.2f * s, m_y - 8.8f * s, cx - dir * 2.8f * s, m_y + 8.6f * s, 5.4f * s, c_blk, 245u);
    mp_gfx_line(fb, cx - dir * 2.2f * s, m_y - 8.4f * s, cx - dir * 2.8f * s, m_y + 8.2f * s, 3.5f * s, c_wht, 255u);
    /* Band 3: Tail peduncle band */
    float t_y = cy + wig1 * 0.60f;
    mp_gfx_line(fb, cx - dir * 11.4f * s, t_y - 4.4f * s, cx - dir * 11.8f * s, t_y + 4.4f * s, 3.6f * s, c_blk, 245u);
    mp_gfx_line(fb, cx - dir * 11.4f * s, t_y - 4.0f * s, cx - dir * 11.8f * s, t_y + 4.0f * s, 2.0f * s, c_wht, 255u);

    /* Fluttering side pectoral fin */
    float pf_flap = mp_sinf(phase * 1.4f) * 2.4f * s;
    mp_gfx_fill_circle(fb, cx + dir * 2.2f * s, cy + 3.2f * s + pf_flap, 3.9f * s, c_blk, 225u);
    mp_gfx_fill_circle(fb, cx + dir * 2.6f * s, cy + 2.8f * s + pf_flap, 3.0f * s, c_hi, 245u);

    /* Expressive eye */
    aq_draw_eye(fb, cx + dir * 11.8f * s, cy - 1.8f * s, 2.7f * s, dir, false);
}

/* Species 1: 蓝吊 多莉 — electric royal blue + black palette mark + bright yellow wedge tail */
static void draw_bluetang(mp_canvas_t *fb, float cx, float cy, float face,
                          float scale, float phase, uint8_t theme)
{
    float dir = face * 0.76f + (face >= 0.0f ? 0.24f : -0.24f);
    float s = scale;
    float wig1 = mp_sinf(phase) * 2.5f * s;
    float wig2 = mp_sinf(phase - 1.15f) * 5.6f * s;

    uint16_t c_blue = mp_rgb565(theme == AQ_THEME_NIGHT ? 0x3B82F6u : 0x1D62E8u);
    uint16_t c_hi   = mp_rgb565(0x60B6FFu);
    uint16_t c_deep = mp_rgb565(0x13389Cu);
    uint16_t c_blk  = mp_rgb565(0x0A0E18u);
    uint16_t c_yel  = mp_rgb565(0xFDE047u);
    uint16_t c_yel2 = mp_rgb565(0xEAB308u);

    /* Bold bright lemon-yellow wedge caudal tail */
    float tbx = cx - dir * 13.5f * s;
    float tby = cy + wig1 * 0.6f;
    float tex = cx - dir * 26.5f * s;
    float tey = cy + wig2;
    mp_gfx_fill_tri(fb, tbx, tby,
                    tex, tey - 10.2f * s,
                    tex, tey + 10.2f * s, c_yel2, 248u);
    mp_gfx_fill_tri(fb, tbx - dir * 1.2f * s, tby,
                    tex + dir * 1.5f * s, tey - 8.2f * s,
                    tex + dir * 1.5f * s, tey + 8.2f * s, c_yel, 255u);
    mp_gfx_line(fb, tbx, tby - 2.0f * s, tex, tey - 10.0f * s, 1.8f * s, c_blk, 220u);
    mp_gfx_line(fb, tbx, tby + 2.0f * s, tex, tey + 10.0f * s, 1.8f * s, c_blk, 220u);

    /* Sleek dorsal & anal fins */
    mp_gfx_fill_tri(fb, cx + dir * 9.0f * s, cy - 8.0f * s,
                    cx - dir * 11.0f * s, cy - 12.6f * s + wig1 * 0.4f,
                    cx - dir * 14.0f * s, cy - 4.0f * s + wig1 * 0.5f, c_blue, 242u);
    mp_gfx_line(fb, cx + dir * 8.0f * s, cy - 8.6f * s,
                cx - dir * 11.5f * s, cy - 12.6f * s + wig1 * 0.4f, 2.2f * s, c_blk, 235u);
    mp_gfx_fill_tri(fb, cx + dir * 6.0f * s, cy + 8.2f * s,
                    cx - dir * 11.0f * s, cy + 11.8f * s + wig1 * 0.4f,
                    cx - dir * 14.0f * s, cy + 4.0f * s + wig1 * 0.5f, c_deep, 242u);

    /* Teardrop electric royal-blue articulated body */
    static const float k_bx[5] = { 13.5f, 6.2f, -1.5f, -8.8f, -14.2f };
    static const float k_br[5] = {  6.2f, 10.4f, 11.0f, 8.2f,   4.6f };
    for (int i = 4; i >= 0; --i) {
        float w_off = (i >= 2) ? wig1 * ((float)(i - 1) * 0.28f) : 0.0f;
        float px = cx + dir * k_bx[i] * s;
        float py = cy + w_off;
        float r = k_br[i] * s;
        mp_gfx_fill_circle(fb, px, py + 0.9f * s, r, c_deep, 250u);
        mp_gfx_fill_circle(fb, px, py, r * 0.94f, c_blue, 255u);
        if (i <= 2) {
            mp_gfx_fill_circle(fb, px, py - r * 0.35f, r * 0.44f, c_hi, 155u);
        }
    }

    /* Signature black surgeonfish "palette" sweep with enclosed blue oval */
    mp_gfx_line(fb, cx + dir * 9.5f * s, cy - 3.0f * s,
                cx - dir * 2.0f * s, cy - 6.8f * s, 5.8f * s, c_blk, 242u);
    mp_gfx_line(fb, cx - dir * 2.0f * s, cy - 6.8f * s,
                cx - dir * 13.5f * s, cy - 1.5f * s + wig1 * 0.55f, 5.2f * s, c_blk, 242u);
    mp_gfx_fill_circle(fb, cx - dir * 2.2f * s, cy - 2.6f * s, 4.4f * s, c_blue, 255u);

    /* Bright yellow-tipped pectoral fin */
    float flap = mp_sinf(phase * 1.3f) * 2.0f * s;
    mp_gfx_fill_tri(fb, cx + dir * 3.5f * s, cy + 1.8f * s,
                    cx - dir * 4.2f * s, cy + 4.0f * s + flap,
                    cx - dir * 3.2f * s, cy + 8.0f * s + flap, c_yel, 232u);

    /* Crisp eye */
    aq_draw_eye(fb, cx + dir * 11.4f * s, cy - 2.2f * s, 2.7f * s, dir, false);
}

/* Species 2: 霓虹灯鱼 (Single Neon Tetra — used x5 in Boids school & in catalog) */
static void draw_neon_tetra(mp_canvas_t *fb, float cx, float cy, float face,
                            float scale, float phase, uint8_t theme)
{
    float dir = face * 0.76f + (face >= 0.0f ? 0.24f : -0.24f);
    float s = scale;
    float wig = mp_sinf(phase) * 3.0f * s;
    bool night = (theme == AQ_THEME_NIGHT);

    uint16_t c_cyan = mp_rgb565(0x00F5FFu);
    uint16_t c_glow = mp_rgb565(0x22D3EEu);
    uint16_t c_red  = mp_rgb565(0xFF2A4Bu);
    uint16_t c_silv = mp_rgb565(0xCBD5E1u);
    uint16_t c_fin  = mp_rgb565(0xA5F3FCu);

    /* Electric cyan bioluminescent aura in night mode */
    if (night) {
        mp_gfx_fill_circle(fb, cx, cy, 11.5f * s, c_glow, 42u);
    }

    /* Forked translucent tail fin */
    float tx = cx - dir * 8.5f * s;
    float tex = cx - dir * 15.5f * s;
    mp_gfx_fill_tri(fb, tx, cy + wig * 0.35f,
                    tex, cy + wig - 5.2f * s,
                    tex + dir * 2.2f * s, cy + wig, c_fin, 180u);
    mp_gfx_fill_tri(fb, tx, cy + wig * 0.35f,
                    tex, cy + wig + 5.2f * s,
                    tex + dir * 2.2f * s, cy + wig, c_fin, 180u);

    /* Sleek silver translucent body */
    mp_gfx_line(fb, cx + dir * 8.0f * s, cy, cx - dir * 8.0f * s, cy + wig * 0.35f, 6.4f * s, c_silv, 225u);

    /* Vivid crimson-red rear lower flank */
    mp_gfx_line(fb, cx - dir * 0.5f * s, cy + 1.4f * s,
                cx - dir * 8.4f * s, cy + 1.2f * s + wig * 0.35f, 3.8f * s, c_red, 252u);

    /* Electric glowing cyan dorsal stripe from snout to tail */
    mp_gfx_line(fb, cx + dir * 8.6f * s, cy - 1.1f * s,
                cx - dir * 6.8f * s, cy - 1.3f * s + wig * 0.30f, 3.0f * s, c_cyan, 255u);
    mp_gfx_line(fb, cx + dir * 7.6f * s, cy - 1.3f * s,
                cx - dir * 5.0f * s, cy - 1.4f * s + wig * 0.25f, 1.2f * s, MP_C_WHITE, 210u);

    /* Bright jewel eye */
    mp_gfx_fill_circle(fb, cx + dir * 6.4f * s, cy - 0.6f * s, 1.9f * s, c_cyan, 255u);
    mp_gfx_fill_circle(fb, cx + dir * 6.6f * s, cy - 0.6f * s, 1.0f * s, mp_rgb565(0x050810u), 255u);
}

/* Species 3: 招财锦鲤 — graceful 6-segment S-curve ivory & vermilion-gold Kohaku koi */
static void draw_koi(mp_canvas_t *fb, float cx, float cy, float face,
                     float scale, float phase, uint8_t theme)
{
    float dir = face * 0.76f + (face >= 0.0f ? 0.24f : -0.24f);
    float s = scale;
    (void)theme;

    uint16_t c_ivory = mp_rgb565(0xF8FAFCu);
    uint16_t c_shd   = mp_rgb565(0xCBD5E1u);
    uint16_t c_red   = mp_rgb565(0xEF4444u);
    uint16_t c_gold  = mp_rgb565(0xF59E0Bu);
    uint16_t c_silk  = mp_rgb565(0xE0F2FEu);

    /* Compute 6 articulated spine points along an undulating S-curve */
    static const float k_sx[6] = { 18.0f, 10.5f, 2.5f, -5.5f, -13.0f, -19.5f };
    static const float k_sr[6] = {  6.4f,  8.6f, 8.2f,  6.8f,   4.8f,   2.9f };
    float px[6], py[6];
    for (int i = 0; i < 6; ++i) {
        float t = (float)i / 5.0f;
        px[i] = cx + dir * k_sx[i] * s;
        py[i] = cy + mp_sinf(phase - t * 2.5f) * (1.2f + t * t * 6.8f) * s;
    }

    /* Graceful flowing translucent dual-lobe butterfly silk tail */
    float tail_x = px[5];
    float tail_y = py[5];
    float t_ang = mp_sinf(phase - 2.9f) * 5.2f * s;
    mp_gfx_fill_tri(fb, tail_x, tail_y,
                    tail_x - dir * 16.5f * s, tail_y - 12.5f * s + t_ang,
                    tail_x - dir * 8.5f * s,  tail_y - 1.5f * s + t_ang * 0.5f, c_silk, 205u);
    mp_gfx_fill_tri(fb, tail_x, tail_y,
                    tail_x - dir * 16.5f * s, tail_y + 12.5f * s + t_ang,
                    tail_x - dir * 8.5f * s,  tail_y + 1.5f * s + t_ang * 0.5f, c_silk, 205u);
    mp_gfx_line(fb, tail_x, tail_y, tail_x - dir * 15.0f * s, tail_y - 10.5f * s + t_ang, 1.3f * s, MP_C_WHITE, 170u);
    mp_gfx_line(fb, tail_x, tail_y, tail_x - dir * 15.0f * s, tail_y + 10.5f * s + t_ang, 1.3f * s, MP_C_WHITE, 170u);

    /* Swept translucent silk pectoral fins (left/right dorsal perspective) */
    float pf_sw = mp_sinf(phase * 1.15f) * 2.5f * s;
    mp_gfx_fill_tri(fb, px[1], py[1] + 2.5f * s,
                    px[2] - dir * 4.5f * s, py[2] + 13.0f * s + pf_sw,
                    px[2] + dir * 2.5f * s, py[2] + 9.2f * s + pf_sw, c_silk, 195u);
    mp_gfx_fill_tri(fb, px[1], py[1] - 4.0f * s,
                    px[3] - dir * 2.0f * s, py[3] - 11.0f * s,
                    px[3] + dir * 3.0f * s, py[3] - 4.0f * s, c_silk, 175u);

    /* Render body segments back-to-front */
    for (int i = 5; i >= 0; --i) {
        float r = k_sr[i] * s;
        mp_gfx_fill_circle(fb, px[i], py[i] + 1.1f * s, r, c_shd, 245u);
        mp_gfx_fill_circle(fb, px[i], py[i], r * 0.94f, c_ivory, 255u);
    }

    /* Lucky Kohaku vermilion-red & warm gold spots along the articulated spine */
    mp_gfx_fill_circle(fb, px[0] - dir * 1.5f * s, py[0] - 2.2f * s, 3.6f * s, c_red, 248u);   /* Tancho crown */
    mp_gfx_fill_circle(fb, px[2] + dir * 1.5f * s, py[2] - 2.4f * s, 6.2f * s, c_red, 245u);   /* Mid saddle */
    mp_gfx_fill_circle(fb, px[2] - dir * 2.0f * s, py[2] - 1.0f * s, 4.4f * s, c_gold, 220u);  /* Gold sheen */
    mp_gfx_fill_circle(fb, px[4] + dir * 1.0f * s, py[4] - 1.2f * s, 3.8f * s, c_red, 240u);   /* Rear blotch */
    mp_gfx_fill_circle(fb, px[1], py[1] - 3.8f * s, 2.8f * s, MP_C_WHITE, 190u);

    /* Delicate koi whiskers/barbels + calm eye */
    mp_gfx_line(fb, px[0] + dir * 5.2f * s, py[0] + 1.4f * s,
                px[0] + dir * 9.5f * s, py[0] + 4.4f * s, 1.1f * s, c_gold, 210u);
    aq_draw_eye(fb, px[0] + dir * 2.2f * s, py[0] - 1.6f * s, 2.3f * s, dir, false);
}

/* Species 4: 夜光水母 — pulsating translucent bell dome + 4 sinusoidal glowing tentacles */
static void draw_jellyfish(mp_canvas_t *fb, float cx, float cy, float scale,
                           float phase, uint8_t theme)
{
    float s = scale;
    bool night = (theme == AQ_THEME_NIGHT);
    float pulse = mp_sinf(phase); /* -1..+1 bell contraction cycle */
    float bell_rx = (16.5f + pulse * 3.0f) * s;
    float bell_lift = pulse * 2.2f * s;

    uint16_t c_aura = mp_rgb565(night ? 0x22D3EEu : (theme == AQ_THEME_DUSK ? 0xF0ABFCu : 0x67E8F9u));
    uint16_t c_bell = mp_rgb565(night ? 0x38BDF8u : (theme == AQ_THEME_DUSK ? 0xE879F9u : 0xA5F3FCu));
    uint16_t c_core = mp_rgb565(night ? 0xE879F9u : (theme == AQ_THEME_DUSK ? 0xFDE68Au : 0xC4B5FDu));
    uint16_t c_tent = mp_rgb565(night ? 0x67E8F9u : (theme == AQ_THEME_DUSK ? 0xF5D0FEu : 0xBAE6FDu));

    /* Outer bioluminescent halo (radiant in Night mode!) */
    mp_gfx_fill_circle(fb, cx, cy - 2.0f * s, bell_rx * (night ? 1.85f : 1.38f),
                       c_aura, night ? 56u : 28u);
    if (night) {
        mp_gfx_fill_circle(fb, cx, cy - 3.0f * s, bell_rx * 1.25f, c_core, 48u);
    }

    /* 4 Trailing Sinusoidal Tentacles (drawn behind bell rim) */
    static const float k_tx_off[4] = { -0.58f, -0.20f, 0.20f, 0.58f };
    static const float k_tlen[4]   = { 27.0f, 34.0f, 32.0f, 25.0f };
    for (int t = 0; t < 4; ++t) {
        float x0 = cx + k_tx_off[t] * bell_rx;
        float y0 = cy + 2.0f * s;
        float len = k_tlen[t] * s;
        float px = x0, py = y0;
        for (int k = 1; k <= 5; ++k) {
            float u = (float)k / 5.0f;
            float nx = x0 + mp_sinf(phase * 1.3f - u * 3.1f + (float)t * 1.25f) * (3.5f + u * 5.0f) * s;
            float ny = y0 + u * len;
            uint8_t ta = (uint8_t)((night ? 225.0f : 165.0f) * (1.0f - u * 0.45f));
            mp_gfx_line(fb, px, py, nx, ny, (2.2f - u * 0.9f) * s, (t == 1 || t == 2) ? c_core : c_tent, ta);
            if (night && (k == 3 || k == 5)) {
                mp_gfx_fill_circle(fb, nx, ny, 1.8f * s, MP_C_WHITE, 195u);
            }
            px = nx;
            py = ny;
        }
    }

    /* Translucent dome bell rendered cleanly via upper-hemisphere clipped ellipse */
    mp_rect_t saved_clip = fb->clip;
    int dome_bot = mp_clampi(mp_iceilf(cy + 3.0f * s), saved_clip.y0, saved_clip.y1);
    int dome_top = saved_clip.y0;
    if (dome_bot > dome_top) {
        mp_canvas_set_clip(fb, saved_clip.x0, dome_top,
                           saved_clip.x1 - saved_clip.x0, dome_bot - dome_top);
        /* Outer dome shell */
        mp_gfx_fill_circle(fb, cx, cy + 2.0f * s, bell_rx, c_bell, night ? 155u : 120u);
        mp_gfx_stroke_circle(fb, cx, cy + 2.0f * s, bell_rx - 0.8f * s, 1.8f * s,
                             MP_C_WHITE, night ? 210u : 165u);
        /* Glowing internal clover crown */
        mp_gfx_fill_circle(fb, cx - 4.2f * s, cy - 3.6f * s + bell_lift * 0.45f, 4.4f * s, c_core, night ? 220u : 165u);
        mp_gfx_fill_circle(fb, cx + 4.2f * s, cy - 3.6f * s + bell_lift * 0.45f, 4.4f * s, c_core, night ? 220u : 165u);
        mp_gfx_fill_circle(fb, cx, cy - 6.0f * s + bell_lift * 0.55f, 4.0f * s, MP_C_WHITE, night ? 200u : 145u);
        /* Glossy dome top specular highlight */
        mp_gfx_arc(fb, cx, cy + 2.0f * s, bell_rx * 0.72f, 2.2f * s, 300.0f, 65.0f, MP_C_WHITE, 195u);
        fb->clip = saved_clip;
    }

    /* Scalloped luminescent bell rim */
    for (int k = -3; k <= 3; ++k) {
        float sx = cx + ((float)k / 3.2f) * (bell_rx * 0.92f);
        float sy = cy + 2.4f * s + (float)(k & 1) * 1.4f * s;
        mp_gfx_fill_circle(fb, sx, sy, 2.5f * s, c_bell, night ? 225u : 175u);
    }
}

/* Species 5: 萌河豚 — golden-olive round puffer that inflates 1.8x into a spiky ball! */
static void draw_pufferfish(mp_canvas_t *fb, float cx, float cy, float face,
                            float scale, float phase, float puff, uint8_t theme)
{
    float dir = face * 0.76f + (face >= 0.0f ? 0.24f : -0.24f);
    float p = mp_clampf(puff, 0.0f, 1.1f);
    float s = scale;
    float r_mult = 1.0f + 0.80f * p; /* 1.0x -> 1.8x inflation! */
    float br = 12.2f * s * r_mult;
    (void)theme;

    uint16_t c_olive = mp_rgb565(0xB89B35u);
    uint16_t c_gold  = mp_rgb565(0xEAB308u);
    uint16_t c_belly = mp_rgb565(0xFEF3C7u);
    uint16_t c_spot  = mp_rgb565(0x785F19u);
    uint16_t c_spine = mp_rgb565(0xFDE68Au);
    uint16_t c_fin   = mp_rgb565(0xFCD34Du);

    /* Radiating spikes when inflated (puff > 0.06) */
    if (p > 0.06f) {
        float sp_len = (7.5f * p) * s;
        for (int i = 0; i < 14; ++i) {
            float a = (float)i * (AQ_TWO_PI_F / 14.0f) + 0.14f;
            float ca = mp_cosf(a), sa = mp_sinf(a);
            float tx = -sa, ty = ca;
            float base_x = cx + ca * (br - 1.5f * s);
            float base_y = cy + sa * (br - 1.5f * s);
            float tip_x  = cx + ca * (br + sp_len);
            float tip_y  = cy + sa * (br + sp_len);
            mp_gfx_fill_tri(fb, tip_x, tip_y,
                            base_x + tx * (2.6f * s), base_y + ty * (2.6f * s),
                            base_x - tx * (2.6f * s), base_y - ty * (2.6f * s),
                            c_spine, (uint8_t)mp_clampi((int)(p * 255.0f), 0, 255));
        }
    }

    /* Stubby cute fluttering tail fin */
    float tail_w = mp_sinf(phase * 1.4f) * 3.2f * s;
    float tail_bx = cx - dir * (br * 0.90f);
    mp_gfx_fill_tri(fb, tail_bx, cy,
                    tail_bx - dir * (8.5f * s), cy - 5.8f * s + tail_w,
                    tail_bx - dir * (8.5f * s), cy + 5.8f * s + tail_w,
                    c_fin, 235u);

    /* Plump golden-olive body (oval when calm -> round sphere when puffed) */
    float oval_dx = (1.0f - p * 0.85f) * 3.2f * s;
    mp_gfx_fill_circle(fb, cx - dir * oval_dx, cy, br * 0.96f, c_olive, 255u);
    mp_gfx_fill_circle(fb, cx + dir * oval_dx, cy, br, c_olive, 255u);
    mp_gfx_fill_circle(fb, cx + dir * (oval_dx * 0.5f), cy - br * 0.14f, br * 0.84f, c_gold, 230u);

    /* Soft creamy belly */
    mp_gfx_fill_circle(fb, cx + dir * (oval_dx * 0.6f), cy + br * 0.34f, br * 0.64f, c_belly, 242u);

    /* Cute olive spots across dorsal back */
    mp_gfx_fill_circle(fb, cx - dir * (br * 0.25f), cy - br * 0.44f, 2.2f * s * r_mult, c_spot, 195u);
    mp_gfx_fill_circle(fb, cx + dir * (br * 0.08f), cy - br * 0.52f, 2.0f * s * r_mult, c_spot, 185u);
    mp_gfx_fill_circle(fb, cx - dir * (br * 0.48f), cy - br * 0.20f, 1.8f * s * r_mult, c_spot, 175u);

    /* Tiny fluttering side paddle fin */
    float flap = mp_sinf(phase * 1.8f) * 2.4f * s;
    mp_gfx_fill_circle(fb, cx - dir * (br * 0.18f), cy + br * 0.18f + flap, 3.6f * s, c_fin, 238u);

    /* Rosy startled cheek when puffed + cute little "o" mouth */
    if (p > 0.2f) {
        mp_gfx_fill_circle(fb, cx + dir * (br * 0.45f), cy + br * 0.12f, 3.4f * s * r_mult,
                           mp_rgb565(0xFB7185u), (uint8_t)(p * 145.0f));
    }
    mp_gfx_stroke_circle(fb, cx + dir * (br * 0.84f), cy + br * 0.12f,
                         (1.8f + p * 1.4f) * s, 1.3f * s, mp_rgb565(0x7C2D12u), 235u);

    /* Big adorable expressive eye (widens in shock when puffed!) */
    aq_draw_eye(fb, cx + dir * (br * 0.52f), cy - br * 0.20f, 3.4f * s * (1.0f + p * 0.18f),
                dir, p > 0.25f);
}

/* Unified dispatcher for both Live Tank and 2x3 Specimen Catalog */
static void aq_draw_species(mp_canvas_t *fb, aq_species_t sp, float cx, float cy,
                            float face, float scale, float phase, float puff, uint8_t theme)
{
    switch (sp) {
    case AQ_SP_CLOWN:
        draw_clownfish(fb, cx, cy, face, scale, phase, theme);
        break;
    case AQ_SP_TANG:
        draw_bluetang(fb, cx, cy, face, scale, phase, theme);
        break;
    case AQ_SP_TETRA:
        draw_neon_tetra(fb, cx, cy, face, scale, phase, theme);
        break;
    case AQ_SP_KOI:
        draw_koi(fb, cx, cy, face, scale, phase, theme);
        break;
    case AQ_SP_JELLY:
        draw_jellyfish(fb, cx, cy, scale, phase, theme);
        break;
    case AQ_SP_PUFFER:
    default:
        draw_pufferfish(fb, cx, cy, face, scale, phase, puff, theme);
        break;
    }
}

/* ── Layer 4: Bubbles, Pellets, Ripples, Sparkles, Clock & Glass Frame ────── */
static void draw_tank_effects(mp_canvas_t *fb, const aq_state_t *st, const aq_theme_pal_t *pal)
{
    uint16_t bub_rim = mp_rgb565(st->theme == AQ_THEME_NIGHT ? 0x67E8F9u : 0xBAE6FDu);
    uint16_t bub_fil = mp_rgb565(st->theme == AQ_THEME_NIGHT ? 0x0EA5E9u : 0x38BDF8u);

    /* Pearl micro-bubbles */
    for (int i = 0; i < AQ_BUBBLE_MAX; ++i) {
        const aq_bubble_t *b = &st->bubbles[i];
        if (!b->active || (!b->burst && st->style != AQ_REEF && st->style != AQ_DEEP)) continue;
        mp_gfx_fill_circle(fb, b->x, b->y, b->radius, bub_fil, 52u);
        mp_gfx_stroke_circle(fb, b->x, b->y, b->radius, 1.0f, bub_rim, 175u);
        mp_gfx_fill_circle(fb, b->x - b->radius * 0.34f, b->y - b->radius * 0.34f,
                           b->radius * 0.32f, MP_C_WHITE, 240u);
    }

    /* Sinking golden fish-food pellets */
    uint16_t pel_halo = mp_rgb565(0xF59E0Bu);
    uint16_t pel_core = mp_rgb565(0xFDE047u);
    for (int i = 0; i < AQ_PELLET_MAX; ++i) {
        const aq_pellet_t *p = &st->pellets[i];
        if (!p->active) continue;
        mp_gfx_fill_circle(fb, p->x, p->y, 5.4f, pel_halo, 62u);
        mp_gfx_fill_circle(fb, p->x, p->y, 3.0f, mp_rgb565(0xB45309u), 245u);
        mp_gfx_fill_circle(fb, p->x - 0.6f, p->y - 0.6f, 2.0f, pel_core, 255u);
    }

    /* Water tap ripples & shockwave rings */
    uint16_t rip_c = mp_rgb565(pal->meniscus_rgb);
    for (int i = 0; i < AQ_RIPPLE_MAX; ++i) {
        const aq_ripple_t *rp = &st->ripples[i];
        if (!rp->active) continue;
        uint8_t a = (uint8_t)(rp->alpha * (rp->shock ? 185.0f : 155.0f));
        mp_gfx_stroke_circle(fb, rp->x, rp->y, rp->r, rp->shock ? 2.0f : 1.3f, rip_c, a);
        if (rp->r > 12.0f) {
            mp_gfx_stroke_circle(fb, rp->x, rp->y, rp->r * 0.64f, 1.0f, MP_C_WHITE, (uint8_t)(a / 2u));
        }
    }

    /* Mouth-chomp golden crumb & bubble sparkles */
    for (int i = 0; i < AQ_SPARK_MAX; ++i) {
        const aq_spark_t *sp = &st->sparks[i];
        if (!sp->active) continue;
        float f = mp_clampf(sp->life / sp->max_life, 0.0f, 1.0f);
        mp_gfx_fill_circle(fb, sp->x, sp->y, sp->radius * (0.4f + 0.6f * f),
                           mp_rgb565(sp->rgb), (uint8_t)(f * 245.0f));
    }
}

static void draw_clock_overlay(mp_canvas_t *fb, const mp_ctx_t *ctx, const aq_state_t *st)
{
    if (!st->clock_on) return;

    uint8_t hh = 10u;
    uint8_t mm = 9u;
    uint8_t ss = 0u;
    if (ctx && ctx->sensors &&
        (ctx->sensors->time_synced || ctx->sensors->hour > 0u || ctx->sensors->minute > 0u)) {
        hh = ctx->sensors->hour % 24u;
        mm = ctx->sensors->minute % 60u;
        ss = ctx->sensors->second % 60u;
    }

    char tbuf[32];
    snprintf(tbuf, sizeof(tbuf), "%02u:%02u", (unsigned)hh, (unsigned)mm);

    /* Ultra-clean translucent floating digital time in upper water column */
    uint16_t shd_col = mp_rgb565(0x020A14u);
    uint16_t clk_col = mp_rgb565(st->theme == AQ_THEME_DUSK ? 0xFEF3C7u
                                 : (st->theme == AQ_THEME_NIGHT ? 0xA5F3FCu : 0xF0F9FFu));
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, AQ_TX + 2, 101, AQ_TW, MP_ALIGN_CENTER, tbuf, shd_col, 95u);
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, AQ_TX,     99,  AQ_TW, MP_ALIGN_CENTER, tbuf, clk_col, 212u);

    /* Delicate seconds pulse micro-dot under colon */
    uint8_t dot_a = ((ss & 1u) == 0u) ? 165u : 70u;
    mp_gfx_fill_circle(fb, AQ_TCX, 154.0f, 2.2f, clk_col, dot_a);
}

static void draw_specimen_catalog(mp_canvas_t *fb, const aq_state_t *st, bool en)
{
    static const char *const k_name_zh[AQ_SP_COUNT] = {
        "小丑鱼 尼莫", "蓝吊 多莉", "霓虹灯鱼群",
        "招财锦鲤",   "夜光水母",  "萌河豚"
    };
    static const char *const k_name_en[AQ_SP_COUNT] = {
        "Nemo Clown", "Dory Tang", "Neon Tetra",
        "Lucky Koi",  "Glow Jelly", "Pufferfish"
    };
    static const char *const k_trait_zh[AQ_SP_COUNT] = {
        "亲近海葵", "灵动巡游", "五鱼荧光群",
        "丝尾招财", "脉动夜光伞", "轻点鼓刺球"
    };
    static const char *const k_trait_en[AQ_SP_COUNT] = {
        "Anemone pal", "Reef cruiser", "5-fish flock",
        "Silk-tail koi", "Biolum bell", "Tap to puff"
    };

    /* Subtle dark abyssal glass frame housing the 2x3 specimen grid */
    mp_gfx_fill_round_rect(fb, AQ_TX, AQ_TY, AQ_TW, AQ_TH, AQ_TR, mp_rgb565(0x040A12u));
    mp_gfx_stroke_round_rect(fb, AQ_TX, AQ_TY, AQ_TW, AQ_TH, AQ_TR, 1, mp_rgb565(0x1B3147u), 235u);

    const int card_w = 208;
    const int card_h = 110;
    const int gap_x = 12;
    const int gap_y = 10;
    const int start_x = AQ_TX + 12;
    const int start_y = AQ_TY + 11;

    for (int i = 0; i < AQ_SP_COUNT; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int cx0 = start_x + col * (card_w + gap_x);
        int cy0 = start_y + row * (card_h + gap_y);
        bool focused = (st->dex_focus == (int8_t)i && st->dex_focus_ms > 0u);

        uint16_t card_bg = mp_rgb565(focused ? 0x0C2236u : 0x081524u);
        uint16_t card_bd = mp_rgb565(focused ? 0x38BDF8u : 0x162C42u);
        mp_gfx_fill_round_rect(fb, cx0, cy0, card_w, card_h, 18, card_bg);
        mp_gfx_stroke_round_rect(fb, cx0, cy0, card_w, card_h, 18, 1, card_bd, 235u);

        /* Mini underwater vignette box on left of card */
        int vx = cx0 + 7;
        int vy = cy0 + 13;
        int vw = 72;
        int vh = 84;
        mp_gfx_fill_round_rect(fb, vx, vy, vw, vh, 12,
                               mp_rgb565(st->theme == AQ_THEME_NIGHT ? 0x030B18u : 0x07263Du));

        mp_rect_t saved = fb->clip;
        mp_canvas_set_clip(fb, vx + 1, vy + 1, vw - 2, vh - 2);
        float px = (float)(vx + vw / 2);
        float py = (float)(vy + vh / 2) + ((i == AQ_SP_JELLY) ? -8.0f : 0.0f);
        float ph = st->sim_t * (focused ? 9.5f : 5.2f) + (float)i * 1.1f;

        if (i == AQ_SP_TETRA) {
            /* Mini 3-fish neon tetra formation inside catalog vignette */
            draw_neon_tetra(fb, px - 8.0f, py - 10.0f, 1.0f, 0.76f, ph, st->theme);
            draw_neon_tetra(fb, px + 7.0f, py + 1.0f,  1.0f, 0.82f, ph + 1.2f, st->theme);
            draw_neon_tetra(fb, px - 5.0f, py + 13.0f, 1.0f, 0.74f, ph + 2.4f, st->theme);
        } else {
            float sc = (i == AQ_SP_KOI) ? 0.76f : ((i == AQ_SP_PUFFER && focused) ? 0.70f : 0.84f);
            float pf_amt = (i == AQ_SP_PUFFER && focused) ? 0.92f : 0.0f;
            aq_draw_species(fb, (aq_species_t)i, px, py, 1.0f, sc, ph, pf_amt, st->theme);
        }
        fb->clip = saved;

        /* Right text column (116px wide, guaranteed zero clip) */
        int tx = cx0 + 86;
        int tw = card_w - 92;
        mp_font_draw_aligned(fb, MP_FONT_SM, tx, cy0 + 14, tw, MP_ALIGN_LEFT,
                             en ? k_name_en[i] : k_name_zh[i], MP_C_TEXT, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, tx, cy0 + 44, tw, MP_ALIGN_LEFT,
                             en ? k_trait_en[i] : k_trait_zh[i], mp_rgb565(0x7DA8C4u), 255u);

        char stat_buf[64];
        if (i == AQ_SP_PUFFER) {
            if (en) {
                snprintf(stat_buf, sizeof(stat_buf), "Puff %u/%u",
                         (unsigned)st->interact_count[i], (unsigned)st->feed_count[i]);
            } else if (st->interact_count[i] >= 100u || st->feed_count[i] >= 100u) {
                snprintf(stat_buf, sizeof(stat_buf), "鼓%u · 喂%u",
                         (unsigned)st->interact_count[i], (unsigned)st->feed_count[i]);
            } else {
                snprintf(stat_buf, sizeof(stat_buf), "鼓气 %u · 喂 %u",
                         (unsigned)st->interact_count[i], (unsigned)st->feed_count[i]);
            }
        } else if (i == AQ_SP_JELLY) {
            snprintf(stat_buf, sizeof(stat_buf), en ? "Glow · %ux" : "互动 %u · 荧光",
                     (unsigned)(st->interact_count[i] + 1u));
        } else {
            snprintf(stat_buf, sizeof(stat_buf), en ? "Fed %ux" : "喂食 %u 次",
                     (unsigned)st->feed_count[i]);
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, tx, cy0 + 74, tw, MP_ALIGN_LEFT,
                             stat_buf, focused ? MP_C_ORANGE : mp_rgb565(0x67E8F9u), 255u);
    }
}

/* ── Top & Bottom Minimalist Flat Chrome (Zero Rounded Pills, R60-Safe) ───── */
static void draw_top_bar(mp_canvas_t *fb, const mp_ctx_t *ctx, const aq_state_t *st,
                         const aq_theme_pal_t *pal, bool en)
{
    mp_compact_header_left(fb, en ? "Aqua" : "电子鱼缸", 220, MP_C_WHITE);

    (void)ctx;
    (void)pal;
    char tele[64];
    snprintf(tele, sizeof(tele), en ? "Fed %d%% · XP %u" : "饱食 %d%% · XP %u",
             (int)(st->satiety + 0.5f), (unsigned)st->xp);
    mp_font_draw_aligned(fb, MP_FONT_SM, 220, 17, 226, MP_ALIGN_RIGHT,
                         tele, mp_rgb565(0x9FB7C8u), 255u);

    /* Subtle 1px top hairline at y=48 */
    mp_gfx_hline(fb, 26, 48, 428, mp_rgb565(0x18242Fu), 255u);
}

static void draw_bottom_bar(mp_canvas_t *fb, const aq_state_t *st,
                            const aq_theme_pal_t *pal, bool en)
{
    static const char *const k_th_zh[AQ_THEME_COUNT] = {"日间", "落日", "夜光"};
    static const char *const k_th_en[AQ_THEME_COUNT] = {"Day", "Dusk", "Neon"};

    uint16_t rule_c = mp_rgb565(0x1E2933u);
    uint16_t div_c  = mp_rgb565(0x18212Au);

    /* 1px top hairline at y=432 */
    mp_gfx_hline(fb, AQ_BAR_X0, AQ_BAR_Y, AQ_BAR_W, rule_c, 255u);

    /* 3 micro vertical hairlines dividing 4 equal flat buttons */
    for (int d = 1; d <= 3; ++d) {
        mp_gfx_vline(fb, AQ_BAR_X0 + d * AQ_BAR_COL_W, AQ_BAR_Y + 11, 18, div_c, 235u);
    }

    const char *labels[4] = {
        en ? "Feed" : "投喂",
        en ? k_th_en[st->theme % AQ_THEME_COUNT] : k_th_zh[st->theme % AQ_THEME_COUNT],
        en ? "Dex" : "图鉴",
        en ? "Clock" : "时钟",
    };

    uint16_t accent = mp_rgb565(pal->accent_rgb);
    bool active[4] = {
        st->feed_flash_ms > 0u,
        true,
        st->tab == 1u,
        st->clock_on,
    };
    uint16_t cols[4] = {
        (st->feed_flash_ms > 0u) ? mp_rgb565(0xFDE047u) : MP_C_TEXT,
        accent,
        (st->tab == 1u) ? MP_C_ORANGE : mp_rgb565(0x9BAAB8u),
        st->clock_on ? mp_rgb565(0x67E8F9u) : mp_rgb565(0x9BAAB8u),
    };
    uint16_t bar_cols[4] = {
        mp_rgb565(0xFDE047u),
        accent,
        MP_C_ORANGE,
        mp_rgb565(0x67E8F9u),
    };

    for (int i = 0; i < 4; ++i) {
        int bx = AQ_BAR_X0 + i * AQ_BAR_COL_W;
        mp_font_draw_aligned(fb, MP_FONT_SM, bx, AQ_BAR_Y + 10, AQ_BAR_COL_W,
                             MP_ALIGN_CENTER, labels[i], cols[i], 255u);
        if (active[i]) {
            int uw = (i == 1) ? 20 : 32;
            mp_gfx_fill_rect(fb, bx + (AQ_BAR_COL_W - uw) / 2, AQ_BAR_Y + 34, uw, 2, bar_cols[i]);
        }
    }
}

/* ── Main Render Entry ────────────────────────────────────────────────────── */
#include "mp_aquarium_art.h"

static void aq_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!state || !fb || !fb->pixels) return;
    aq_state_t *st = (aq_state_t *)state;
    bool en = ctx ? ctx->lang_en : false;
    const aq_theme_pal_t *pal = &k_themes[st->theme % AQ_THEME_COUNT];

    if (st->tab) {
        mp_canvas_clear(fb, MP_C_BG);
        draw_top_bar(fb, ctx, st, pal, en);
        draw_specimen_catalog(fb, st, en);
        draw_bottom_bar(fb, st, pal, en);
        return;
    }
    aq_scene(fb, st);
    draw_tank_effects(fb, st, pal);
    draw_clock_overlay(fb, ctx, st);
    if ((st->controls_ms || st->progress_ms) && !st->clock_on) {
        char buf[80];
        aq_progress(st,en,buf,sizeof(buf));
        int w = mp_font_measure(MP_FONT_SM,buf)+32;
        mp_gfx_fill_round_rect_a(fb,455-w,23,w,40,20,mp_rgb565(0x05121c),180);
        mp_font_draw_aligned(fb,MP_FONT_SM,455-w,32,w,MP_ALIGN_CENTER,buf,MP_C_WHITE,255);
    }
    if (st->controls_ms) {
        mp_gfx_fill_round_rect_a(fb, 18, 360, 444, 119, 32, mp_rgb565(0x05121c), 224);
        for (int i = 0; i < AQ_STYLES; ++i) {
            int x = 30 + 60 * i;
            bool sel = st->style == i;
            if (sel) mp_gfx_fill_round_rect(fb, x, 366, 60, 56, 18, mp_rgb565(0xc1faed));
            mp_font_draw_aligned(fb, MP_FONT_SM, x, 378, 60, MP_ALIGN_CENTER,
                en ? aq_style_names[i] : aq_style_zh[i], sel ? mp_rgb565(0x082b30) : MP_C_WHITE, 255);
            if (sel) for (int j = 0; j < 3; ++j)
                mp_gfx_fill_circle(fb, x + 20 + 10*j, 408, st->variant == j ? 3 : 2,
                                   mp_rgb565(0x082b30), st->variant == j ? 255 : 85);
        }
        draw_bottom_bar(fb, st, pal, en);
        mp_gfx_fill_circle(fb, 45, 43, 22, MP_C_BG, 125);
        mp_icon_chevron_left(fb, 45, 43, 18, MP_C_WHITE);
    }
}

const mp_app_desc_t mp_app_liquid = {
    .id = MP_APP_LIQUID,
    .slug = "aquarium",
    .name_zh = "电子鱼缸",
    .name_en = "Aqua",
    .icon = MP_ICO_LIQUID,
    .page = 4,
    .slot = 0,
    .flags = MP_APP_FLAG_KEEP_AWAKE | MP_APP_FLAG_NEEDS_IMU,
    .state_size = sizeof(aq_state_t),
    .on_enter = aq_enter,
    .on_exit = aq_exit,
    .on_input = aq_input,
    .on_tick = aq_tick,
    .on_render = aq_render,
    .on_back = aq_back,
    .on_mcp_cmd = aq_mcp_cmd,
};
