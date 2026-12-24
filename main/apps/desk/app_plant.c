// SPDX-License-Identifier: Apache-2.0
/**
 * Page 5 Slot 4: Precision Illuminated Glass Terrarium & Botanical Micro-Climate
 * Monitor (电子盆栽) — Pure OLED #000000 Braun/TE instrument layout with a 328x350
 * beveled glass chamber, copper LED grow-bar with volumetric light cone,
 * stratified moss/humus/pebble soil cross-section, 4-stage sculpted botanical
 * plant with leaf veins & dew droplets, vertical micro-climate telemetry rail,
 * and flat hairline bottom hardware triggers.
 */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_care_events.h"
#include "mp_notify.h"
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

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *pl_psram_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void pl_psram_free(void *p) { heap_caps_free(p); }
#else
static void *pl_psram_alloc(size_t n) { return malloc(n); }
static void pl_psram_free(void *p) { free(p); }
#endif

#if defined(__GNUC__) || defined(__clang__)
typedef uint32_t pl_u32_alias_t __attribute__((__may_alias__));
#endif

/* ── Geometry & Layout Constants (480x480 R60-Safe Braun Grid) ─────────────── */
#define PL_PI_F          3.14159265f
#define PL_TWO_PI_F      6.28318531f

/* Hero Illuminated Glass Terrarium Chamber (x=28..356, y=56..406) */
#define PL_CH_X          28
#define PL_CH_Y          56
#define PL_CH_W          328
#define PL_CH_H          350
#define PL_CH_R          28
#define PL_BG_W          (PL_CH_W / 2)
#define PL_BG_H          (PL_CH_H / 2)
#define PL_CH_CX         192.0f
#define PL_SOIL_BASE_Y   318.0f

/* Right-Side Micro-Climate Telemetry Rail (x=368..458, y=64..400) */
#define PL_RAIL_X        368
#define PL_RAIL_W        90

/* Slim Flat Bottom Hardware Trigger Bar (y=420..466, R60-safe x=44..436) */
#define PL_BAR_Y         420
#define PL_BAR_X0        44
#define PL_BAR_X1        436
#define PL_BAR_MID_X     240

#define PL_MOTE_N        12
#define PL_DROP_N        10
#define PL_PEBBLE_N      24
#define PL_MIST_N        18
#define PL_LAMP_MIN_X    104.0f
#define PL_LAMP_MAX_X    280.0f

typedef struct {
    float x;
    float y;
    float r;
    float alpha;
} pl_mist_t;

typedef struct {
    bool active;
    float x;
    float y;
    float life_s;
} pl_dewdrop_t;

typedef struct {
    float x;
    float y;
    float vy;
    float phase;
    float size;
} pl_mote_t;

typedef struct {
    float x;
    float y_off;
    float speed;
    float radius;
} pl_drop_t;

typedef struct {
    float x;
    float y;
    float rx;
    float ry;
    uint8_t shade;
} pl_pebble_t;

typedef struct {
    bool album;
    uint32_t opening_ms;
    float sway;
    float sway_v;
    float drag_target;
    uint32_t brush_ms;
    bool brushing;
    float imu_lean;
    float breeze_t;
    float moisture_pct;     /* 18..100 smooth display & micro-climate gauge */
    float lamp_glow;        /* 0..1 smooth overhead grow-lamp transition */
    float lamp_x;           /* draggable grow-light horizontal rail position */
    bool lamp_purple;       /* false=warm-white, true=full-spectrum purple */
    bool lamp_dragging;
    bool lamp_drag_moved;
    int16_t last_lamp_detent;
    float photo_lean;       /* subtle phototropism sway toward lamp_x */
    float dew_level;        /* 0.25..1.0 glistening dew intensity on leaves */
    bool grow_lamp_on;
    uint32_t water_anim_ms;
    uint32_t sun_anim_ms;
    uint32_t last_pour_ms;
    uint32_t last_rustle_ms;
    uint32_t last_patter_ms;
    uint32_t last_wipe_haptic_ms;
    uint8_t patter_left;
    bool pour_armed;
    bool dirty;
    pl_mote_t motes[PL_MOTE_N];
    pl_mist_t mist[PL_MIST_N];
    float mist_density;     /* 0..1 glass condensation from long-press watering */
    pl_dewdrop_t dew;       /* periodic collectible leaf dewdrop (+5 XP on tap) */
    uint32_t dew_spawn_ms;

    /* Half-res PSRAM static chamber + river-pebble cache (164x175x2 = 57.4 KiB, 0 SRAM) */
    uint16_t *bg_cache;
    uint32_t bg_cache_key;
    bool bg_cache_failed;
} plant_state_t;

_Static_assert(sizeof(plant_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "plant_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* Hand-composed river pebbles along bottom drainage layer (y=375..401) */
static const pl_pebble_t k_pebbles[PL_PEBBLE_N] = {
    { 54.0f, 381.0f, 11.0f, 5.5f, 1}, { 78.0f, 385.0f, 13.0f, 6.0f, 2},
    {104.0f, 380.0f, 12.0f, 5.5f, 0}, {130.0f, 386.0f, 14.0f, 6.2f, 3},
    {158.0f, 381.0f, 12.5f, 5.8f, 1}, {184.0f, 386.0f, 13.5f, 6.0f, 2},
    {212.0f, 380.0f, 12.0f, 5.6f, 0}, {238.0f, 386.0f, 14.0f, 6.2f, 3},
    {266.0f, 381.0f, 12.0f, 5.5f, 1}, {292.0f, 385.0f, 13.0f, 6.0f, 2},
    {318.0f, 381.0f, 11.5f, 5.5f, 0}, {336.0f, 386.0f,  9.5f, 5.0f, 1},
    { 64.0f, 395.0f, 12.5f, 6.0f, 0}, { 92.0f, 396.0f, 14.0f, 6.2f, 3},
    {120.0f, 395.0f, 12.0f, 5.8f, 1}, {148.0f, 397.0f, 14.5f, 6.0f, 2},
    {176.0f, 396.0f, 12.5f, 5.8f, 0}, {204.0f, 397.0f, 13.5f, 6.2f, 1},
    {232.0f, 395.0f, 13.0f, 5.8f, 3}, {260.0f, 397.0f, 14.0f, 6.0f, 2},
    {288.0f, 396.0f, 12.5f, 5.8f, 0}, {314.0f, 395.0f, 12.0f, 5.6f, 1},
    { 46.0f, 390.0f,  9.0f, 4.8f, 2}, {338.0f, 393.0f,  9.0f, 4.8f, 3},
};

/* Staggered watering droplets falling from upper canopy zone */
static const pl_drop_t k_drops[PL_DROP_N] = {
    {118.0f,   0.0f, 1.00f, 3.6f},
    {146.0f,  42.0f, 1.12f, 4.2f},
    {174.0f,  16.0f, 0.94f, 3.8f},
    {196.0f,  58.0f, 1.08f, 4.4f},
    {222.0f,  24.0f, 1.02f, 3.6f},
    {248.0f,  70.0f, 1.15f, 4.0f},
    {272.0f,  10.0f, 0.96f, 3.5f},
    {132.0f,  86.0f, 1.06f, 3.4f},
    {208.0f,  94.0f, 1.10f, 3.9f},
    {258.0f,  50.0f, 0.98f, 3.6f},
};

/* ── Pure-Float Geometry & Shading Helpers (Zero Double) ─────────────────── */
static inline uint32_t pl_hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static inline float pl_sdf_rrect(float px, float py, float hx, float hy, float r)
{
    float qx = fabsf(px) - (hx - r);
    float qy = fabsf(py) - (hy - r);
    float mx = qx > 0.0f ? qx : 0.0f;
    float my = qy > 0.0f ? qy : 0.0f;
    float in_d = qx > qy ? qx : qy;
    if (in_d > 0.0f) in_d = 0.0f;
    return mp_sqrtf(mx * mx + my * my) + in_d - r;
}

static inline float pl_soil_surface_y(float fx)
{
    float dx = (fx - PL_CH_CX) * 0.015f;
    float mound = 6.5f / (1.0f + dx * dx * 2.4f);
    float wave = 2.8f * mp_sinf((fx - (float)PL_CH_X) * 0.044f) +
                 1.4f * mp_cosf((fx - (float)PL_CH_X) * 0.105f);
    return PL_SOIL_BASE_Y + 3.0f - mound + wave;
}

static inline float pl_pebble_line_y(float fx)
{
    return 371.0f + 2.4f * mp_sinf((fx - (float)PL_CH_X) * 0.058f + 0.6f);
}

static uint16_t pl_stage_xp_next(uint8_t stage)
{
    switch (stage) {
    case 0: return 20u;
    case 1: return 60u;
    case 2: return 120u;
    default: return 200u;
    }
}

static uint16_t pl_stage_xp_base(uint8_t stage)
{
    switch (stage) {
    case 0: return 0u;
    case 1: return 20u;
    case 2: return 60u;
    default: return 120u;
    }
}

static uint16_t pl_effective_lux(const mp_ctx_t *ctx, const plant_state_t *st)
{
    uint32_t ambient = 140u;
    if (ctx && ctx->sensors && ctx->sensors->interact_ready) {
        ambient = ctx->sensors->interact_lux;
    }
    uint32_t lamp_add = (uint32_t)(st->lamp_glow * 540.0f + 0.5f);
    if (st->sun_anim_ms > 0u) {
        lamp_add += (st->sun_anim_ms * 180u) / 1100u;
    }
    uint32_t total = ambient + lamp_add;
    if (total > 9999u) total = 9999u;
    return (uint16_t)total;
}

static void pl_init_motes(plant_state_t *st)
{
    for (int i = 0; i < PL_MOTE_N; ++i) {
        uint32_t h1 = pl_hash_u32((uint32_t)i * 97u + 13u);
        uint32_t h2 = pl_hash_u32((uint32_t)i * 193u + 41u);
        st->motes[i].x = (float)(PL_CH_X + 36) + (float)(h1 & 255u) * ((float)(PL_CH_W - 72) / 255.0f);
        st->motes[i].y = (float)(PL_CH_Y + 34) + (float)(h2 & 255u) * (224.0f / 255.0f);
        st->motes[i].vy = 5.0f + (float)((h1 >> 8) & 31u) * 0.28f;
        st->motes[i].phase = (float)((h2 >> 8) & 255u) * (PL_TWO_PI_F / 255.0f);
        st->motes[i].size = 1.4f + (float)((h1 >> 16) & 7u) * 0.22f;
    }
}

/* ── Lifecycle & Persistence (Preserves All mp_store_t plant_* Fields) ────── */
#include "mp_plant_flowers.h"

static const char *pl_name(int kind, bool en)
{
    static const char *const zh[] = {"雏菊","向日葵","玫瑰","郁金香","百合","绣球","蓝罂粟","黑鸢尾","玉兰","昙花"};
    static const char *const english[] = {"Daisy","Sunflower","Rose","Tulip","Lily","Hydrangea","Blue poppy","Black iris","Magnolia","Night cereus"};
    return en ? english[kind] : zh[kind];
}

static void pl_pick(mp_ctx_t *ctx)
{
    mp_store_t *cfg = ctx->store;
    uint32_t hash = pl_hash_u32(ctx->now_ms ^ (ctx->sensors ? ctx->sensors->epoch_s : 0u)
                                ^ (cfg->flower_album << 16) ^ cfg->flower_seed);
    unsigned pool = 0x3ffu & ~cfg->flower_album;
    if (!pool) pool = cfg->flower_seed ? 0x3ffu & ~(1u << (cfg->flower_seed - 1)) : 0x3ffu;
    /* Draw unseen species first, with one chance in four for the rare group. */
    if ((pool & 63) && (pool & ~63u)) pool &= (hash & 3) ? 63u : ~63u;
    unsigned index = (hash >> 2) % __builtin_popcount(pool);
    while (index--) pool &= pool - 1;
    cfg->flower_seed = 1 + __builtin_ctz(pool);
}

static void pl_album(mp_canvas_t *fb, const mp_store_t *cfg, bool en)
{
    char title[64];
    snprintf(title, sizeof(title), "%s   %d / 10", en ? "Flowers" : "花朵图鉴",
             __builtin_popcount(cfg->flower_album));
    mp_compact_header_left(fb, title, 448, MP_C_WHITE);
    for (int i = 0; i < 10; ++i) {
        int x = 22 + (i%2)*222, y = 62 + (i/2)*67;
        bool found = cfg->flower_album & (1u << i);
        mp_gfx_fill_round_rect(fb, x,y,214,60,16,mp_rgb565(found ? 0x173329 : 0x101b1a));
        if (found) pl_flower(fb,x+32,y+30,24,0,i);
        else mp_font_draw(fb, MP_FONT_BODY,x+26,y+15,"?",mp_rgb565(0x73857c),255);
        const char *label = found ? pl_name(i,en) : i >= 6 ? (en ? "Rare" : "稀有") : (en ? "Unknown" : "未知");
        mp_font_draw(fb,MP_FONT_SM,x+64,y+19,label,i >= 6 ? mp_rgb565(0xffd085) :
                     found ? MP_C_WHITE : mp_rgb565(0x8ea398),255);
    }
    bool ready = cfg->plant_stage == 3;
    mp_gfx_fill_round_rect(fb,65,407,350,54,27,mp_rgb565(ready ? 0xb8f6cb : 0x19332c));
    mp_font_draw_aligned(fb,MP_FONT_SM,65,423,350,MP_ALIGN_CENTER,
        ready ? (en ? "Sow a new seed" : "播下新种子") : (en ? "Back to garden" : "继续养花"),
        ready ? MP_C_BG : MP_C_WHITE,255);
}

static void pl_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)tab;
    if (!state) return;
    plant_state_t *st = (plant_state_t *)state;
    memset(st, 0, sizeof(*st));
    const mp_store_t *cfg = ctx ? ctx->store : NULL;
    uint32_t now_ms = ctx ? ctx->now_ms : 0u;

    st->sway = 0.0f;
    st->sway_v = 0.0f;
    st->imu_lean = 0.0f;
    st->breeze_t = 0.85f; /* Pre-warmed gentle organic pose for Frame 1 */
    st->grow_lamp_on = true;
    st->lamp_glow = 1.0f;
    st->lamp_x = PL_CH_CX;
    st->lamp_purple = false;
    st->photo_lean = 0.0f;
    st->last_lamp_detent = (int16_t)(PL_CH_CX / 22.0f);
    st->dew_level = 0.55f;
    st->water_anim_ms = 0u;
    st->sun_anim_ms = 0u;
    st->last_pour_ms = now_ms;
    st->last_rustle_ms = now_ms;
    st->last_patter_ms = now_ms;
    st->patter_left = 0u;
    st->pour_armed = true;

    /* Derive initial moisture realistically from persisted last_water_s */
    float moist = 76.0f;
    if (cfg && cfg->plant_last_water_s > 0u && ctx->sensors &&
        ctx->sensors->epoch_s >= cfg->plant_last_water_s) {
        uint32_t elapsed_s = ctx->sensors->epoch_s - cfg->plant_last_water_s;
        float drop = (float)elapsed_s * (1.0f / 1800.0f); /* ~2%/hr evaporation */
        moist = mp_clampf(94.0f - drop, 24.0f, 98.0f);
    }
    st->moisture_pct = moist;
    st->bg_cache = NULL;
    st->bg_cache_key = 0u;
    st->bg_cache_failed = false;
    pl_init_motes(st);
    if (cfg && cfg->plant_stage == 3 && !cfg->flower_seed) {
        pl_pick(ctx);
        ctx->store->flower_album |= 1u << (cfg->flower_seed - 1);
        st->dirty = true;
    }
}

static void pl_exit(mp_ctx_t *ctx, void *state)
{
    if (!state) return;
    plant_state_t *st = (plant_state_t *)state;
    if (st->dirty && ctx && ctx->request_save) {
        ctx->request_save(ctx);
        st->dirty = false;
    }
    if (st->bg_cache) {
        pl_psram_free(st->bg_cache);
        st->bg_cache = NULL;
    }
    st->bg_cache_key = 0u;
    st->bg_cache_failed = false;
}

static bool feed_xp(mp_ctx_t *ctx, plant_state_t *st, uint16_t xp, bool is_sun)
{
    if (!ctx || !st || !ctx->store) return false;
    mp_store_t *cfg = ctx->store;
    if (!cfg->flower_seed) pl_pick(ctx);
    uint32_t next_xp = (uint32_t)cfg->plant_xp + xp;
    cfg->plant_xp = (uint16_t)(next_xp > 9999u ? 9999u : next_xp);
    uint8_t new_stage = (cfg->plant_xp >= 120u) ? 3u
                        : ((cfg->plant_xp >= 60u) ? 2u
                           : ((cfg->plant_xp >= 20u) ? 1u : 0u));
    bool leveled_up = false;
    if (new_stage > cfg->plant_stage) {
        cfg->plant_stage = new_stage;
        leveled_up = true;
        if (new_stage == 3) {
            cfg->flower_album |= 1u << (cfg->flower_seed - 1);
            st->opening_ms = 1400;
            mp_care_event(MP_BLOOM);
            if (ctx) mp_notify_post(ctx, MP_APP_PLANT, 1, 0,
                                    ctx->lang_en ? "Your flower has bloomed" : "你的花开了", NULL);
        }
        if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        if (ctx->toast) {
            ctx->toast(ctx, new_stage == 3 ? pl_name(cfg->flower_seed-1, ctx->lang_en) : ctx->lang_en ? "Plant Leveled Up!" : "植物成长!");
        }
    } else {
        if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_POP);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }

    uint32_t epoch_s = ctx->sensors ? ctx->sensors->epoch_s : 0u;
    if (is_sun) {
        st->sun_anim_ms = 1100u;
        if (epoch_s > 0u) cfg->plant_last_sun_s = epoch_s;
    } else {
        st->water_anim_ms = 1350u;
        st->moisture_pct = mp_clampf(st->moisture_pct + 18.0f, 20.0f, 100.0f);
        st->dew_level = 1.0f;
        st->patter_left = 2u;
        st->last_patter_ms = ctx->now_ms;
        if (epoch_s > 0u) cfg->plant_last_water_s = epoch_s;
    }
    st->sway_v = mp_clampf(st->sway_v + (is_sun ? 22.0f : 36.0f), -180.0f, 180.0f);
    st->dirty = true;
    if (ctx->request_save) {
        ctx->request_save(ctx);
        st->dirty = false;
    }
    return leveled_up;
}

static void pl_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!ctx || !state) return;
    plant_state_t *st = (plant_state_t *)state;
    if (st->album) return;
    st->opening_ms = st->opening_ms > dt_ms ? st->opening_ms - dt_ms : 0;
    float dt = mp_clampf((float)dt_ms * 0.001f, 0.001f, 0.05f);

    /* Spring-damper foliage sway + continuous ambient micro-breeze */
    st->breeze_t += dt;
    if (st->breeze_t > 1000.0f) st->breeze_t -= 1000.0f;

    if (ctx->now_ms - st->brush_ms > 240u) st->brushing = false;
    float acc = st->brushing ? (st->drag_target - st->sway) * 110.0f - st->sway_v * 17.0f
                             : -st->sway * 26.0f - st->sway_v * 3.4f;
    st->sway_v = mp_clampf(st->sway_v + acc * dt, -220.0f, 220.0f);
    st->sway = mp_clampf(st->sway + st->sway_v * dt, -46.0f, 46.0f);

    /* Smooth grow-lamp fade, phototropism lean & gradual dew/moisture evaporation */
    float lamp_target = st->grow_lamp_on ? 1.0f : 0.0f;
    st->lamp_glow += (lamp_target - st->lamp_glow) * mp_clampf(dt * 6.5f, 0.0f, 1.0f);
    float photo_tgt = st->grow_lamp_on
        ? mp_clampf((st->lamp_x - PL_CH_CX) * 0.14f, -12.0f, 12.0f) : 0.0f;
    st->photo_lean += (photo_tgt - st->photo_lean) * mp_clampf(dt * 2.2f, 0.0f, 1.0f);
    st->dew_level = mp_clampf(st->dew_level - dt * 0.014f, 0.22f, 1.0f);
    st->moisture_pct = mp_clampf(st->moisture_pct - dt * (st->grow_lamp_on ? 0.045f : 0.02f),
                                 18.0f, 100.0f);

    /* Periodic collectible glistening leaf dewdrop (tap for +5 XP) */
    if (ctx->store && (ctx->store->plant_xp > 0u || ctx->store->plant_stage > 0u)) {
        if (st->dew.active) {
            st->dew.life_s -= dt;
            if (st->dew.life_s <= 0.0f) {
                st->dew.active = false;
                st->dew_spawn_ms = 0u;
            }
        } else {
            st->dew_spawn_ms += dt_ms;
            uint32_t interval = (st->moisture_pct >= 72.0f) ? 6500u : 9500u;
            if (st->dew_spawn_ms >= interval) {
                uint32_t h = pl_hash_u32(ctx->now_ms ^ (uint32_t)ctx->store->plant_xp * 31u);
                uint8_t stage = ctx->store->plant_stage % 4u;
                float side = (h & 1u) ? 1.0f : -1.0f;
                float dx = side * (22.0f + (float)((h >> 2) & 31u));
                float base_y = (stage == 0u) ? 248.0f : ((stage == 1u) ? 204.0f : 182.0f);
                st->dew.x = mp_clampf(PL_CH_CX + dx, (float)(PL_CH_X + 54), (float)(PL_CH_X + PL_CH_W - 54));
                st->dew.y = base_y + (float)((h >> 8) & 31u) - 14.0f;
                st->dew.life_s = 14.0f;
                st->dew.active = true;
                st->dew_spawn_ms = 0u;
            }
        }
    }

    /* Drift warm atmospheric motes lazily upward inside light cone */
    for (int i = 0; i < PL_MOTE_N; ++i) {
        pl_mote_t *m = &st->motes[i];
        m->y -= m->vy * dt * (0.4f + 0.8f * st->lamp_glow);
        m->x += mp_sinf(st->breeze_t * 0.9f + m->phase) * 4.5f * dt;
        if (m->y < (float)(PL_CH_Y + 24)) {
            m->y = PL_SOIL_BASE_Y - 12.0f;
            m->x = (float)(PL_CH_X + 40) +
                   (float)(pl_hash_u32((uint32_t)i * 73u + ctx->now_ms) & 255u) *
                       ((float)(PL_CH_W - 80) / 255.0f);
        }
    }

    if (st->water_anim_ms > 0u) {
        st->water_anim_ms = (dt_ms >= st->water_anim_ms) ? 0u : (st->water_anim_ms - dt_ms);
        if (st->patter_left > 0u && (ctx->now_ms - st->last_patter_ms >= 220u)) {
            st->patter_left--;
            st->last_patter_ms = ctx->now_ms;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
    }
    if (st->sun_anim_ms > 0u) {
        st->sun_anim_ms = (dt_ms >= st->sun_anim_ms) ? 0u : (st->sun_anim_ms - dt_ms);
    }

    /* BMI270 gentle live tilt lean + tilt > 28 deg pour-to-water (NVS protected) */
    if (ctx->sensors && ctx->sensors->imu_valid) {
        float roll = mp_clampf(ctx->sensors->roll_deg, -90.0f, 90.0f);
        float target_lean = mp_clampf(roll * 0.42f, -16.0f, 16.0f);
        st->imu_lean += (target_lean - st->imu_lean) * mp_clampf(dt * 7.0f, 0.0f, 1.0f);

        float ar = fabsf(roll);
        if (ar < 15.0f) {
            st->pour_armed = true;
        } else if (st->pour_armed && ar > 28.0f && (ctx->now_ms - st->last_pour_ms >= 1500u)) {
            st->pour_armed = false;
            st->last_pour_ms = ctx->now_ms;
            (void)feed_xp(ctx, st, 8u, false);
        }
    }
}

static void pl_spawn_mist(mp_ctx_t *ctx, plant_state_t *st)
{
    uint32_t seed = (ctx ? ctx->now_ms : 1u) ^ 0x5A17C3u;
    for (int i = 0; i < PL_MIST_N; ++i) {
        uint32_t h1 = pl_hash_u32(seed + (uint32_t)i * 89u);
        uint32_t h2 = pl_hash_u32(seed + (uint32_t)i * 197u + 7u);
        st->mist[i].x = (float)(PL_CH_X + 24) + (float)(h1 & 255u) * ((float)(PL_CH_W - 48) / 255.0f);
        st->mist[i].y = (float)(PL_CH_Y + 46) + (float)(h2 & 255u) * ((float)(PL_CH_H - 120) / 255.0f);
        st->mist[i].r = 4.2f + (float)((h1 >> 8) & 7u) * 0.65f;
        st->mist[i].alpha = 0.62f + (float)((h2 >> 8) & 7u) * 0.05f;
    }
    st->mist_density = 0.85f;
}

static bool pl_wipe_mist_at(mp_ctx_t *ctx, plant_state_t *st, float wx, float wy, float wipe_r)
{
    if (st->mist_density <= 0.005f) return false;
    bool wiped_any = false;
    int prev_active = 0;
    int rem_active = 0;
    float sum_a = 0.0f;
    float r2_lim = wipe_r * wipe_r;

    for (int i = 0; i < PL_MIST_N; ++i) {
        if (st->mist[i].alpha <= 0.04f) continue;
        prev_active++;
        float dx = st->mist[i].x - wx;
        float dy = st->mist[i].y - wy;
        if (dx * dx + dy * dy <= r2_lim) {
            st->mist[i].alpha = 0.0f;
            wiped_any = true;
        } else {
            rem_active++;
            sum_a += st->mist[i].alpha;
        }
    }
    st->mist_density = (rem_active > 0) ? mp_clampf(sum_a / (float)PL_MIST_N * 1.15f, 0.0f, 1.0f) : 0.0f;
    if (wiped_any && ctx) {
        if (ctx->haptic && (ctx->now_ms - st->last_wipe_haptic_ms >= 90u)) {
            st->last_wipe_haptic_ms = ctx->now_ms;
            ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
        if (prev_active > 0 && rem_active == 0) {
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Glass wiped clean!" : "玻璃水雾已擦净");
        }
    }
    return wiped_any;
}

static void pl_toggle_spectrum(mp_ctx_t *ctx, plant_state_t *st)
{
    if (!ctx || !st) return;
    if (!st->grow_lamp_on) {
        st->grow_lamp_on = true;
        st->sun_anim_ms = 600u;
    } else {
        st->lamp_purple = !st->lamp_purple;
        st->sun_anim_ms = 550u;
    }
    if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    if (ctx->toast) {
        ctx->toast(ctx, st->lamp_purple
                            ? (ctx->lang_en ? "Full-Spectrum Grow LED" : "全光谱补光模式")
                            : (ctx->lang_en ? "Warm-White Grow LED" : "暖白光补光模式"));
    }
}

static void pl_toggle_lamp(mp_ctx_t *ctx, plant_state_t *st)
{
    if (!ctx || !st) return;
    st->grow_lamp_on = !st->grow_lamp_on;
    if (st->grow_lamp_on) {
        uint16_t bonus = (ctx->sensors && ctx->sensors->interact_ready &&
                          ctx->sensors->interact_lux > 300u) ? 15u : 8u;
        bool leveled = feed_xp(ctx, st, bonus, true);
        if (ctx->toast && !leveled) {
            ctx->toast(ctx, ctx->lang_en ? "Grow Lamp ON +XP" : "补光灯开启 · 光合+XP");
        }
    } else {
        if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        if (ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Grow Lamp OFF" : "补光灯已关闭");
        }
    }
}

static void pl_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    plant_state_t *st = (plant_state_t *)state;

    if (st->album) {
        if (ev->type == MP_INP_SWIPE_RIGHT) st->album = false;
        if (ev->type != MP_INP_TAP) return;
        if (mp_ui_hit_back(ev->x, ev->y)) st->album = false;
        if (mp_ui_hit_rect(ev->x, ev->y,65,407,350,54)) {
            mp_store_t *cfg = ctx->store;
            if (cfg && cfg->plant_stage == 3) {
                pl_pick(ctx);
                cfg->plant_stage = cfg->plant_xp = 0;
                cfg->plant_last_water_s = cfg->plant_last_sun_s = 0;
                pl_exit(ctx,st);
                pl_enter(ctx,st,0);
                if (ctx->request_save) ctx->request_save(ctx);
            }
            st->album = false;
        }
        return;
    }
    if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL || ev->type == MP_INP_IMU_SHAKE) {
        st->brushing = false;
        st->lamp_dragging = false;
        if (ev->type == MP_INP_CANCEL) st->lamp_drag_moved = false;
    }
    if (ev->type == MP_INP_DOWN) {
        st->brushing = false;
        st->lamp_dragging = false;
        st->lamp_drag_moved = false;
        if (mp_ui_hit_rect(ev->x, ev->y, PL_CH_X + 12, PL_CH_Y, PL_CH_W - 24, 34)) {
            st->lamp_dragging = true;
            return;
        }
    }
    if (ev->type == MP_INP_LONG_PRESS) {
        bool on_water = (ev->y >= PL_BAR_Y - 10 && ev->x < PL_BAR_MID_X);
        bool in_chamber = mp_ui_hit_rect(ev->x, ev->y, PL_CH_X, PL_CH_Y + 34, PL_CH_W, PL_CH_H - 40);
        if (on_water || in_chamber) {
            (void)feed_xp(ctx, st, 12u, false);
            pl_spawn_mist(ctx, st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            if (ctx->toast) {
                ctx->toast(ctx, ctx->lang_en ? "Misted · Swipe glass" : "雾化 · 滑动擦雾");
            }
            return;
        }
    }
    if (ev->type == MP_INP_IMU_SHAKE) {
        st->sway_v = mp_clampf(st->sway_v + ((st->sway >= 0.0f) ? -90.0f : 90.0f), -180.0f, 180.0f);
        if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        return;
    }
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        if (st->lamp_drag_moved) {
            st->lamp_drag_moved = false;
            return;
        }
        if (st->mist_density > 0.02f) {
            for (int step = 0; step < 5; ++step) {
                float sx = (float)(PL_CH_X + 40 + step * 62);
                (void)pl_wipe_mist_at(ctx, st, sx, (float)ev->y, 56.0f);
            }
        }
        st->sway_v = mp_clampf(st->sway_v + (float)ev->dx * 0.45f, -180.0f, 180.0f);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        (void)feed_xp(ctx, st, 10u, false);
        return;
    }
    if (ev->type == MP_INP_MOVE && st->lamp_dragging) {
        st->lamp_drag_moved = true;
        st->lamp_x = mp_clampf((float)ev->x, PL_LAMP_MIN_X, PL_LAMP_MAX_X);
        if (!st->grow_lamp_on) st->grow_lamp_on = true;
        int16_t det = (int16_t)(st->lamp_x / 22.0f + 0.5f);
        if (det != st->last_lamp_detent) {
            st->last_lamp_detent = det;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
        return;
    }
    if (ev->type == MP_INP_MOVE &&
        mp_ui_hit_rect(ev->x, ev->y, PL_CH_X, PL_CH_Y + 24, PL_CH_W, PL_CH_H - 40)) {
        (void)pl_wipe_mist_at(ctx, st, (float)ev->x, (float)ev->y, 38.0f);
        if (!st->brushing) st->drag_target = st->sway;
        st->brushing = true;
        st->brush_ms = ctx->now_ms;
        st->drag_target = mp_clampf(st->drag_target + (float)ev->dx * 0.65f, -40.0f, 40.0f);
        if (ctx->haptic && (ev->dx > 5 || ev->dx < -5) &&
            (ctx->now_ms - st->last_rustle_ms >= 140u)) {
            st->last_rustle_ms = ctx->now_ms;
            ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
        return;
    }
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (st->lamp_drag_moved) {
        st->lamp_drag_moved = false;
        return;
    }

    if (mp_ui_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    if (ev->x >= 268 && ev->y < 48 && ctx->trigger_xiaozhi) {
        ctx->trigger_xiaozhi(ctx,"查盆栽进度");
        return;
    }
    if (ctx->store && mp_ui_hit_rect(ev->x,ev->y,55,347,274,56)) {
        st->album = true;
        return;
    }
    /* Slim Flat Bottom Hardware Triggers (y=414..480) */
    if (ev->y >= PL_BAR_Y - 6) {
        if (ev->x < PL_BAR_MID_X) {
            (void)feed_xp(ctx, st, 10u, false);
        } else {
            pl_toggle_lamp(ctx, st);
        }
        return;
    }

    /* Interactive Right Telemetry Rail (x=360..466, y=56..413) */
    if (ev->x >= 360 && ev->y >= 56 && ev->y < PL_BAR_Y - 6) {
        if (ev->y < 140) {
            (void)feed_xp(ctx, st, 10u, false);
        } else if (ev->y < 232) {
            pl_toggle_lamp(ctx, st);
        } else {
            st->sway_v = mp_clampf(st->sway_v + 42.0f, -180.0f, 180.0f);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
            if (ctx->toast && ctx->store) {
                static const char *const k_st_zh[4] = {"发芽期", "小苗期", "花苞期", "盛开期"};
                static const char *const k_st_en[4] = {"Sprout", "Seedling", "Budding", "Blooming"};
                uint8_t s_idx = ctx->store->plant_stage % 4u;
                char tbuf[48];
                snprintf(tbuf, sizeof(tbuf), "%s · XP %u",
                         ctx->lang_en ? k_st_en[s_idx] : k_st_zh[s_idx],
                         (unsigned)ctx->store->plant_xp);
                ctx->toast(ctx, tbuf);
            }
        }
        return;
    }

    /* Tapping top copper grow-bar switches warm-white <-> full-spectrum purple */
    if (mp_ui_hit_rect(ev->x, ev->y, PL_CH_X + 12, PL_CH_Y, PL_CH_W - 24, 38)) {
        pl_toggle_spectrum(ctx, st);
        return;
    }

    /* Tapping glistening leaf dewdrop collects +5 bonus XP */
    if (st->dew.active) {
        float ddx = (float)ev->x - st->dew.x;
        float ddy = (float)ev->y - st->dew.y;
        if (ddx * ddx + ddy * ddy <= 30.0f * 30.0f) {
            st->dew.active = false;
            st->dew_spawn_ms = 0u;
            bool leveled = feed_xp(ctx, st, 5u, false);
            if (ctx->toast && !leveled) {
                ctx->toast(ctx, ctx->lang_en ? "Dewdrop +5 XP!" : "采集露珠 +5 XP!");
            }
            return;
        }
    }

    /* Tapping plant foliage gently strokes/rustles leaves */
    if (mp_ui_hit_rect(ev->x, ev->y, PL_CH_X, PL_CH_Y + 34, PL_CH_W, PL_CH_H - 34)) {
        float dir = ((float)ev->x < PL_CH_CX) ? 46.0f : -46.0f;
        st->sway_v = mp_clampf(st->sway_v + dir, -180.0f, 180.0f);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    }
}

static bool pl_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                       int32_t p1, const char *p2, char *reply, size_t cap)
{
    (void)p1;
    (void)p2;
    if (!ctx || !state || !action) return false;
    plant_state_t *st = (plant_state_t *)state;

    if (!strcmp(action,"bloom") && ctx->store) {
        const mp_store_t *cfg = ctx->store;
        if (reply && cap) snprintf(reply,cap,"%s, XP %u, %d/10",
            cfg->plant_stage == 3 && cfg->flower_seed ? pl_name(cfg->flower_seed-1,ctx->lang_en)
            : cfg->plant_stage == 2 ? (ctx->lang_en ? "Budding" : "花苞期")
            : cfg->plant_stage == 1 ? (ctx->lang_en ? "Seedling" : "小苗期")
            : cfg->plant_xp ? (ctx->lang_en ? "Sprout" : "发芽期")
            : (ctx->lang_en ? "Mystery seed" : "神秘种子"),cfg->plant_xp,__builtin_popcount(cfg->flower_album));
        return true;
    }
    if (!strcmp(action,"auto_water")) {
        if (st->album || !ctx->store) return false;
        action = "water";
    }
    if (strcmp(action, "water") == 0 || strcmp(action, "plant_water") == 0) {
        (void)feed_xp(ctx, st, 10u, false);
        if (reply && cap > 0u) {
            uint16_t xp = ctx->store ? ctx->store->plant_xp : 0u;
            uint8_t stage = ctx->store ? ctx->store->plant_stage : 0u;
            snprintf(reply, cap, "Watered plant (XP %u, stage %u)",
                     (unsigned)xp, (unsigned)stage);
        }
        return true;
    }
    if (strcmp(action, "lamp") == 0 || strcmp(action, "sun") == 0 ||
        strcmp(action, "plant_lamp") == 0) {
        pl_toggle_lamp(ctx, st);
        if (reply && cap > 0u) {
            uint16_t xp = ctx->store ? ctx->store->plant_xp : 0u;
            snprintf(reply, cap, "Grow lamp %s (XP %u)",
                     st->grow_lamp_on ? "ON" : "OFF", (unsigned)xp);
        }
        return true;
    }
    return false;
}

/* ── Glass Chamber, Stratified Soil & Botanical Rendering ────────────────── */
static uint32_t pl_chamber_cache_key(const plant_state_t *st, uint8_t stage,
                                     float *out_lamp_pwr, float *out_wet_darken,
                                     float *out_lamp_x, bool *out_purple)
{
    float lamp_pwr = st->lamp_glow;
    if (st->sun_anim_ms > 0u) {
        lamp_pwr += 0.35f * ((float)st->sun_anim_ms * (1.0f / 1100.0f));
    }
    float wet_darken = (st->water_anim_ms > 0u)
                           ? 0.80f
                           : (0.94f - (st->moisture_pct - 50.0f) * 0.0018f);
    wet_darken = mp_clampf(wet_darken, 0.76f, 1.0f);

    float lx_clamped = mp_clampf(st->lamp_x, PL_LAMP_MIN_X, PL_LAMP_MAX_X);
    uint32_t lx_q = (uint32_t)(((lx_clamped - PL_LAMP_MIN_X) / (PL_LAMP_MAX_X - PL_LAMP_MIN_X)) * 28.0f + 0.5f);
    if (lx_q > 28u) lx_q = 28u;
    float q_lx = PL_LAMP_MIN_X + ((float)lx_q / 28.0f) * (PL_LAMP_MAX_X - PL_LAMP_MIN_X);

    /* Quantize lamp_glow to 16 levels (0..22 with sun pulse) & moisture/wet to 16 levels */
    uint32_t lamp_q = (uint32_t)(lamp_pwr * 16.0f + 0.5f);
    uint32_t wet_q  = (uint32_t)((wet_darken - 0.75f) * 64.0f + 0.5f);
    if (out_lamp_pwr) *out_lamp_pwr = (float)lamp_q * (1.0f / 16.0f);
    if (out_wet_darken) *out_wet_darken = mp_clampf(0.75f + (float)wet_q * (1.0f / 64.0f), 0.76f, 1.0f);
    if (out_lamp_x) *out_lamp_x = q_lx;
    if (out_purple) *out_purple = st->lamp_purple;
    return (lamp_q & 0x3Fu) | ((wet_q & 0x3Fu) << 6) | (((uint32_t)stage & 0x07u) << 12) |
           ((lx_q & 0x1Fu) << 15) | ((st->lamp_purple ? 1u : 0u) << 20) | 0x01000000u;
}

/* Bake static glass gradient + angled volumetric light cone + soil strata + 24 river pebbles */
static void pl_bake_chamber_cache(uint16_t *cache, float lamp_pwr, float wet_darken,
                                  float lamp_x, bool lamp_purple)
{
    const float cx = (float)PL_CH_X + (float)PL_CH_W * 0.5f;
    const float cy = (float)PL_CH_Y + (float)PL_CH_H * 0.5f;
    const float hx = (float)PL_CH_W * 0.5f;
    const float hy = (float)PL_CH_H * 0.5f;
    const float rf = (float)PL_CH_R;
    const float inv_hx = 1.0f / hx;
    const float inv_ch_h = 1.0f / (float)PL_CH_H;

    float surf_y[PL_BG_W];
    float peb_y[PL_BG_W];
    for (int bx = 0; bx < PL_BG_W; ++bx) {
        float fx = (float)(PL_CH_X + bx * 2) + 1.0f;
        surf_y[bx] = pl_soil_surface_y(fx);
        peb_y[bx] = pl_pebble_line_y(fx);
    }

    for (int by = 0; by < PL_BG_H; ++by) {
        uint16_t *row = &cache[by * PL_BG_W];
        int py_full = PL_CH_Y + by * 2;
        float fy = (float)py_full + 1.0f;
        float rel_y = (fy - (float)PL_CH_Y) * inv_ch_h;
        float lamp_dy = fy - (float)(PL_CH_Y + 14);
        float cone_half_w = 54.0f + (lamp_dy > 0.0f ? lamp_dy * 0.44f : 0.0f);
        float inv_cone_w = 1.0f / cone_half_w;
        float cone_atten = (lamp_dy > 0.0f)
                               ? mp_clampf(1.0f - lamp_dy * 0.0029f, 0.14f, 1.0f)
                               : 0.0f;
        bool in_corner_band = (by < (PL_CH_R / 2) + 2 || by >= PL_BG_H - (PL_CH_R / 2) - 2);

        for (int bx = 0; bx < PL_BG_W; ++bx) {
            int px_full = PL_CH_X + bx * 2;
            float fx = (float)px_full + 1.0f;
            uint8_t cov = 255u;
            if (in_corner_band) {
                float d = pl_sdf_rrect(fx - cx, fy - cy, hx, hy, rf);
                if (d >= 0.5f) {
                    row[bx] = MP_C_BG;
                    continue;
                }
                if (d > -0.5f) cov = (uint8_t)((0.5f - d) * 255.0f);
            }

            float sy = surf_y[bx];
            uint16_t pix;
            if (fy < sy) {
                float r_f = 11.0f - rel_y * 4.5f;
                float g_f = 23.0f - rel_y * 7.5f;
                float b_f = 19.0f - rel_y * 6.5f;

                float ex = (fx - cx) * inv_hx;
                float vig = 1.0f - 0.24f * ex * ex;
                r_f *= vig;
                g_f *= vig;
                b_f *= vig;

                if (lamp_pwr > 0.01f && lamp_dy > 0.0f) {
                    float beam_cx = lamp_x + (PL_CH_CX - lamp_x) * mp_clampf(lamp_dy * (1.0f / 320.0f), 0.0f, 1.0f) * 0.48f;
                    float nx = fabsf(fx - beam_cx) * inv_cone_w;
                    if (nx < 1.35f) {
                        float radial = 1.0f - nx * (1.0f / 1.35f);
                        float beam = radial * radial * cone_atten * lamp_pwr;
                        if (lamp_purple) {
                            r_f += beam * 58.0f;
                            g_f += beam * 18.0f;
                            b_f += beam * 66.0f;
                        } else {
                            r_f += beam * 54.0f;
                            g_f += beam * 46.0f;
                            b_f += beam * 22.0f;
                        }
                    }
                }
                pix = mp_rgb565_rgb(
                    (uint8_t)mp_clampi((int)r_f, 0, 255),
                    (uint8_t)mp_clampi((int)g_f, 0, 255),
                    (uint8_t)mp_clampi((int)b_f, 0, 255));
            } else if (fy < sy + 13.5f) {
                float depth = fy - sy;
                uint32_t h = pl_hash_u32((uint32_t)(px_full * 31 + py_full * 17));
                float grain = (float)(int)(h & 15u) - 7.5f;
                float lit = (depth < 3.6f) ? (1.16f + 0.16f * lamp_pwr) : (1.0f - depth * 0.024f);
                int ri = mp_clampi((int)((34.0f * lit + grain * 0.55f) * wet_darken), 12, 86);
                int gi = mp_clampi((int)((76.0f * lit + grain * 0.90f) * wet_darken), 26, 134);
                int bi = mp_clampi((int)((46.0f * lit + grain * 0.55f) * wet_darken), 16, 86);
                pix = mp_rgb565_rgb((uint8_t)ri, (uint8_t)gi, (uint8_t)bi);
            } else if (fy < peb_y[bx]) {
                float depth = mp_clampf((fy - (sy + 13.5f)) * (1.0f / 42.0f), 0.0f, 1.0f);
                uint32_t h = pl_hash_u32((uint32_t)(px_full * 73 + py_full * 139));
                uint32_t spec = h & 63u;
                float r_f = (44.0f - depth * 12.0f) * wet_darken;
                float g_f = (31.0f - depth * 9.0f) * wet_darken;
                float b_f = (22.0f - depth * 6.5f) * wet_darken;
                if (spec == 0u) {
                    r_f = 112.0f; g_f = 104.0f; b_f = 94.0f;
                } else if (spec <= 3u) {
                    r_f += 34.0f; g_f += 23.0f; b_f += 13.0f;
                } else if (spec <= 10u) {
                    r_f *= 0.68f; g_f *= 0.68f; b_f *= 0.68f;
                }
                pix = mp_rgb565_rgb(
                    (uint8_t)mp_clampi((int)r_f, 0, 255),
                    (uint8_t)mp_clampi((int)g_f, 0, 255),
                    (uint8_t)mp_clampi((int)b_f, 0, 255));
            } else {
                uint32_t h = pl_hash_u32((uint32_t)(px_full * 53 + py_full * 97));
                int v = 22 + (int)(h & 11u);
                pix = mp_rgb565_rgb((uint8_t)(v + 2), (uint8_t)v, (uint8_t)(v - 1));
            }
            row[bx] = (cov >= 255u) ? pix : mp_blend565(MP_C_BG, pix, cov);
        }
    }

    /* Bake all 24 river pebbles strictly inside inner chamber SDF into cache */
    static const uint32_t k_peb_cols[4] = {
        0x3E3A36u, 0x4C4640u, 0x33302Cu, 0x575049u
    };
    const float phx = hx - 2.0f;
    const float phy = hy - 2.0f;
    const float prf = (float)(PL_CH_R - 2);
    const uint16_t rim_c = mp_rgb565(0x161412u);
    const uint16_t hi_c = mp_rgb565(0x787067u);

    for (int i = 0; i < PL_PEBBLE_N; ++i) {
        const pl_pebble_t *p = &k_pebbles[i];
        int bx0 = mp_clampi(mp_ifloorf((p->x - p->rx - 1.0f - (float)PL_CH_X) * 0.5f), 1, PL_BG_W - 1);
        int bx1 = mp_clampi(mp_iceilf((p->x + p->rx + 1.0f - (float)PL_CH_X) * 0.5f), 1, PL_BG_W - 1);
        int by0 = mp_clampi(mp_ifloorf((p->y - p->ry - 1.0f - (float)PL_CH_Y) * 0.5f), 1, PL_BG_H - 1);
        int by1 = mp_clampi(mp_iceilf((p->y + p->ry + 1.0f - (float)PL_CH_Y) * 0.5f), 1, PL_BG_H - 1);

        uint16_t body_c = mp_rgb565(k_peb_cols[p->shade & 3u]);
        float inv_rx = 1.0f / p->rx;
        float inv_ry = 1.0f / p->ry;

        for (int by = by0; by < by1; ++by) {
            float fy = (float)(PL_CH_Y + by * 2) + 1.0f;
            float ny = (fy - p->y) * inv_ry;
            float ny2 = ny * ny;
            if (ny2 > 1.08f) continue;
            uint16_t *row = &cache[by * PL_BG_W];
            for (int bx = bx0; bx < bx1; ++bx) {
                float fx = (float)(PL_CH_X + bx * 2) + 1.0f;
                if (pl_sdf_rrect(fx - cx, fy - cy, phx, phy, prf) > -0.3f) continue;
                float nx = (fx - p->x) * inv_rx;
                float d2 = nx * nx + ny2;
                if (d2 > 1.02f) continue;
                uint16_t c = (d2 > 0.78f) ? rim_c : body_c;
                if (nx < 0.25f && ny < -0.15f && d2 < 0.58f) {
                    c = mp_blend565(c, hi_c, 92u);
                }
                row[bx] = c;
            }
        }
    }
}

/* Safe direct-scanline fallback if PSRAM cache allocation fails */
static void draw_terrarium_chamber_fallback(mp_canvas_t *fb, const plant_state_t *st)
{
    int ix0 = mp_clampi(PL_CH_X, fb->clip.x0, fb->clip.x1);
    int iy0 = mp_clampi(PL_CH_Y, fb->clip.y0, fb->clip.y1);
    int ix1 = mp_clampi(PL_CH_X + PL_CH_W, fb->clip.x0, fb->clip.x1);
    int iy1 = mp_clampi(PL_CH_Y + PL_CH_H, fb->clip.y0, fb->clip.y1);
    if (ix0 >= ix1 || iy0 >= iy1) return;

    const float cx = (float)PL_CH_X + (float)PL_CH_W * 0.5f;
    const float cy = (float)PL_CH_Y + (float)PL_CH_H * 0.5f;
    const float hx = (float)PL_CH_W * 0.5f;
    const float hy = (float)PL_CH_H * 0.5f;
    const float rf = (float)PL_CH_R;

    float lamp_pwr = 0.0f, wet_darken = 1.0f, lamp_x = PL_CH_CX;
    bool lamp_purple = false;
    (void)pl_chamber_cache_key(st, 0u, &lamp_pwr, &wet_darken, &lamp_x, &lamp_purple);

    float surf_y[PL_CH_W];
    float peb_y[PL_CH_W];
    for (int col = 0; col < PL_CH_W; ++col) {
        float fx = (float)(PL_CH_X + col) + 0.5f;
        surf_y[col] = pl_soil_surface_y(fx);
        peb_y[col] = pl_pebble_line_y(fx);
    }

    for (int py = iy0; py < iy1; ++py) {
        uint16_t *row = &fb->pixels[py * fb->width];
        float fy = (float)py + 0.5f;
        float rel_y = (fy - (float)PL_CH_Y) * (1.0f / (float)PL_CH_H);
        float lamp_dy = fy - (float)(PL_CH_Y + 14);
        float cone_half_w = 54.0f + (lamp_dy > 0.0f ? lamp_dy * 0.44f : 0.0f);
        float inv_cone_w = 1.0f / cone_half_w;
        float cone_atten = (lamp_dy > 0.0f) ? mp_clampf(1.0f - lamp_dy * 0.0029f, 0.14f, 1.0f) : 0.0f;
        bool in_corner_band = (py < PL_CH_Y + PL_CH_R + 2 || py >= PL_CH_Y + PL_CH_H - PL_CH_R - 2);

        for (int px = ix0; px < ix1; ++px) {
            float fx = (float)px + 0.5f;
            uint8_t cov = 255u;
            if (in_corner_band) {
                float d = pl_sdf_rrect(fx - cx, fy - cy, hx, hy, rf);
                if (d >= 0.5f) continue;
                if (d > -0.5f) cov = (uint8_t)((0.5f - d) * 255.0f);
            }
            int col_idx = px - PL_CH_X;
            float sy = surf_y[col_idx];
            uint16_t pix;
            if (fy < sy) {
                float r_f = 11.0f - rel_y * 4.5f;
                float g_f = 23.0f - rel_y * 7.5f;
                float b_f = 19.0f - rel_y * 6.5f;
                float ex = (fx - cx) * (1.0f / hx);
                float vig = 1.0f - 0.24f * ex * ex;
                r_f *= vig; g_f *= vig; b_f *= vig;
                if (lamp_pwr > 0.01f && lamp_dy > 0.0f) {
                    float beam_cx = lamp_x + (PL_CH_CX - lamp_x) * mp_clampf(lamp_dy * (1.0f / 320.0f), 0.0f, 1.0f) * 0.48f;
                    float nx = fabsf(fx - beam_cx) * inv_cone_w;
                    if (nx < 1.35f) {
                        float radial = 1.0f - nx * (1.0f / 1.35f);
                        float beam = radial * radial * cone_atten * lamp_pwr;
                        if (lamp_purple) {
                            r_f += beam * 58.0f; g_f += beam * 18.0f; b_f += beam * 66.0f;
                        } else {
                            r_f += beam * 54.0f; g_f += beam * 46.0f; b_f += beam * 22.0f;
                        }
                    }
                }
                pix = mp_rgb565_rgb((uint8_t)mp_clampi((int)r_f, 0, 255),
                                    (uint8_t)mp_clampi((int)g_f, 0, 255),
                                    (uint8_t)mp_clampi((int)b_f, 0, 255));
            } else if (fy < sy + 13.5f) {
                float depth = fy - sy;
                uint32_t h = pl_hash_u32((uint32_t)(px * 31 + py * 17));
                float grain = (float)(int)(h & 15u) - 7.5f;
                float lit = (depth < 3.6f) ? (1.16f + 0.16f * lamp_pwr) : (1.0f - depth * 0.024f);
                pix = mp_rgb565_rgb(
                    (uint8_t)mp_clampi((int)((34.0f * lit + grain * 0.55f) * wet_darken), 12, 86),
                    (uint8_t)mp_clampi((int)((76.0f * lit + grain * 0.90f) * wet_darken), 26, 134),
                    (uint8_t)mp_clampi((int)((46.0f * lit + grain * 0.55f) * wet_darken), 16, 86));
            } else if (fy < peb_y[col_idx]) {
                float depth = mp_clampf((fy - (sy + 13.5f)) * (1.0f / 42.0f), 0.0f, 1.0f);
                pix = mp_rgb565_rgb(
                    (uint8_t)mp_clampi((int)((44.0f - depth * 12.0f) * wet_darken), 0, 255),
                    (uint8_t)mp_clampi((int)((31.0f - depth * 9.0f) * wet_darken), 0, 255),
                    (uint8_t)mp_clampi((int)((22.0f - depth * 6.5f) * wet_darken), 0, 255));
            } else {
                uint32_t h = pl_hash_u32((uint32_t)(px * 53 + py * 97));
                int v = 22 + (int)(h & 11u);
                pix = mp_rgb565_rgb((uint8_t)(v + 2), (uint8_t)v, (uint8_t)(v - 1));
            }
            row[px] = (cov >= 255u) ? pix : mp_blend565(row[px], pix, cov);
        }
    }
    mp_canvas_mark_dirty(fb, ix0, iy0, ix1 - ix0, iy1 - iy0);
}

static bool draw_terrarium_chamber_interior(mp_canvas_t *fb, plant_state_t *st, uint8_t stage)
{
    if (!fb || !fb->pixels) return false;
    int ix0 = mp_clampi(PL_CH_X, fb->clip.x0, fb->clip.x1);
    int iy0 = mp_clampi(PL_CH_Y, fb->clip.y0, fb->clip.y1);
    int ix1 = mp_clampi(PL_CH_X + PL_CH_W, fb->clip.x0, fb->clip.x1);
    int iy1 = mp_clampi(PL_CH_Y + PL_CH_H, fb->clip.y0, fb->clip.y1);
    if (ix0 >= ix1 || iy0 >= iy1) return false;

    if (!st->bg_cache && !st->bg_cache_failed) {
        st->bg_cache = (uint16_t *)pl_psram_alloc((size_t)PL_BG_W * (size_t)PL_BG_H * sizeof(uint16_t));
        if (!st->bg_cache) {
            st->bg_cache_failed = true;
        } else {
            st->bg_cache_key = 0u;
        }
    }
    if (!st->bg_cache) {
        draw_terrarium_chamber_fallback(fb, st);
        return false;
    }

    float lamp_pwr = 0.0f, wet_darken = 1.0f, lamp_x = PL_CH_CX;
    bool lamp_purple = false;
    uint32_t key = pl_chamber_cache_key(st, stage, &lamp_pwr, &wet_darken, &lamp_x, &lamp_purple);
    if (st->bg_cache_key != key) {
        pl_bake_chamber_cache(st->bg_cache, lamp_pwr, wet_darken, lamp_x, lamp_purple);
        st->bg_cache_key = key;
    }

    /* Fast 2x blit from 164x175 PSRAM cache into 328x350 chamber (zero SDF/sqrtf/pebbles) */
    const bool full_ch = (ix0 == PL_CH_X && ix1 == PL_CH_X + PL_CH_W &&
                          iy0 == PL_CH_Y && iy1 == PL_CH_Y + PL_CH_H);
    if (full_ch) {
        const size_t row_bytes = (size_t)PL_CH_W * sizeof(uint16_t);
        for (int by = 0; by < PL_BG_H; ++by) {
            const uint16_t *src = &st->bg_cache[by * PL_BG_W];
            uint16_t *d0 = &fb->pixels[(PL_CH_Y + by * 2) * fb->width + PL_CH_X];
            uint16_t *d1 = d0 + fb->width;
#if defined(__GNUC__) || defined(__clang__)
            if ((((uintptr_t)src & 3u) == 0u) && (((uintptr_t)d0 & 3u) == 0u)) {
                const pl_u32_alias_t *s32 = (const pl_u32_alias_t *)(const void *)src;
                pl_u32_alias_t *p32 = (pl_u32_alias_t *)(void *)d0;
                for (int k = 0; k < (PL_BG_W / 2); ++k) {
                    uint32_t two = s32[k];
                    uint32_t c0 = two & 0xFFFFu;
                    uint32_t c1 = two >> 16;
                    p32[k * 2]     = c0 | (c0 << 16);
                    p32[k * 2 + 1] = c1 | (c1 << 16);
                }
            } else
#endif
            {
                for (int bx = 0; bx < PL_BG_W; ++bx) {
                    uint16_t c = src[bx];
                    d0[bx * 2] = c;
                    d0[bx * 2 + 1] = c;
                }
            }
            memcpy(d1, d0, row_bytes);
        }
    } else {
        for (int py = iy0; py < iy1; ++py) {
            const uint16_t *src = &st->bg_cache[((py - PL_CH_Y) >> 1) * PL_BG_W];
            uint16_t *row = &fb->pixels[py * fb->width];
            for (int px = ix0; px < ix1; ++px) {
                row[px] = src[(px - PL_CH_X) >> 1];
            }
        }
    }

    mp_canvas_mark_dirty(fb, ix0, iy0, ix1 - ix0, iy1 - iy0);
    return true;
}

static void draw_river_pebbles_and_moss(mp_canvas_t *fb, const plant_state_t *st, bool pebbles_cached)
{
    if (!pebbles_cached) {
        static const uint32_t k_peb_cols[4] = {
            0x3E3A36u, 0x4C4640u, 0x33302Cu, 0x575049u
        };

        /* Draw rounded smooth river pebbles strictly inside chamber SDF (fallback path only) */
        const float cx = (float)PL_CH_X + (float)PL_CH_W * 0.5f;
        const float cy = (float)PL_CH_Y + (float)PL_CH_H * 0.5f;
        const float hx = (float)PL_CH_W * 0.5f - 2.0f;
        const float hy = (float)PL_CH_H * 0.5f - 2.0f;
        const float rf = (float)(PL_CH_R - 2);

        for (int i = 0; i < PL_PEBBLE_N; ++i) {
            const pl_pebble_t *p = &k_pebbles[i];
            int min_x = PL_CH_X + 2;
            int max_x = PL_CH_X + PL_CH_W - 2;
            int min_y = PL_CH_Y + 2;
            int max_y = PL_CH_Y + PL_CH_H - 2;
            if (min_x < fb->clip.x0) min_x = fb->clip.x0;
            if (max_x > fb->clip.x1) max_x = fb->clip.x1;
            if (min_y < fb->clip.y0) min_y = fb->clip.y0;
            if (max_y > fb->clip.y1) max_y = fb->clip.y1;
            int x0 = mp_clampi(mp_ifloorf(p->x - p->rx - 1.0f), min_x, max_x);
            int x1 = mp_clampi(mp_iceilf(p->x + p->rx + 1.0f), min_x, max_x);
            int y0 = mp_clampi(mp_ifloorf(p->y - p->ry - 1.0f), min_y, max_y);
            int y1 = mp_clampi(mp_iceilf(p->y + p->ry + 1.0f), min_y, max_y);

            uint16_t rim_c = mp_rgb565(0x161412u);
            uint16_t body_c = mp_rgb565(k_peb_cols[p->shade & 3u]);
            uint16_t hi_c = mp_rgb565(0x787067u);
            float inv_rx = 1.0f / p->rx;
            float inv_ry = 1.0f / p->ry;

            for (int py = y0; py < y1; ++py) {
                float fy = (float)py + 0.5f;
                float ny = (fy - p->y) * inv_ry;
                float ny2 = ny * ny;
                if (ny2 > 1.08f) continue;
                uint16_t *row = &fb->pixels[py * fb->width];
                for (int px = x0; px < x1; ++px) {
                    float fx = (float)px + 0.5f;
                    if (pl_sdf_rrect(fx - cx, fy - cy, hx, hy, rf) > -0.3f) continue;
                    float nx = (fx - p->x) * inv_rx;
                    float d2 = nx * nx + ny2;
                    if (d2 > 1.02f) continue;
                    uint16_t c = (d2 > 0.78f) ? rim_c : body_c;
                    if (nx < 0.25f && ny < -0.15f && d2 < 0.58f) {
                        c = mp_blend565(c, hi_c, 92u);
                    }
                    row[px] = c;
                }
            }
        }
    }

    /* Subtle organic root tendrils peeking into upper humus under stem */
    uint16_t root_c = mp_rgb565(0x523C29u);
    mp_gfx_line(fb, PL_CH_CX, PL_SOIL_BASE_Y + 2.0f, PL_CH_CX - 18.0f, PL_SOIL_BASE_Y + 25.0f, 1.8f, root_c, 155u);
    mp_gfx_line(fb, PL_CH_CX, PL_SOIL_BASE_Y + 3.0f, PL_CH_CX + 14.0f, PL_SOIL_BASE_Y + 28.0f, 1.8f, root_c, 150u);
    mp_gfx_line(fb, PL_CH_CX - 10.0f, PL_SOIL_BASE_Y + 14.0f, PL_CH_CX - 28.0f, PL_SOIL_BASE_Y + 21.0f, 1.2f, root_c, 120u);

    /* Delicate moss surface tuft blades catching overhead grow-lamp */
    uint16_t tuft_c = (st->lamp_glow > 0.4f) ? mp_rgb565(0x3D7F4Eu) : mp_rgb565(0x285636u);
    for (int px = PL_CH_X + 16; px < PL_CH_X + PL_CH_W - 16; px += 9) {
        float fx = (float)px;
        float sy = pl_soil_surface_y(fx);
        uint32_t h = pl_hash_u32((uint32_t)px * 43u);
        float bh = 3.5f + (float)(h & 7u) * 0.55f;
        float tilt = ((float)(int)((h >> 4) & 7u) - 3.5f) * 0.6f;
        mp_gfx_line(fb, fx, sy + 1.0f, fx + tilt, sy - bh, 1.5f, tuft_c, 185u);
    }
}

static void draw_copper_grow_bar(mp_canvas_t *fb, const plant_state_t *st)
{
    /* Full-width brushed guide rail + sliding anodized copper LED grow-bar */
    const int rail_x0 = PL_CH_X + 26;
    const int rail_w = PL_CH_W - 52;
    const int bw = 116;
    const int bh = 9;
    const int by = 64;
    const int bx = mp_clampi((int)(st->lamp_x + 0.5f) - bw / 2,
                             PL_CH_X + 18, PL_CH_X + PL_CH_W - 18 - bw);

    mp_gfx_fill_round_rect(fb, rail_x0, PL_CH_Y + 4, rail_w, 3, 1, mp_rgb565(0x3B2B22u));

    /* Mounting carriage stanchions */
    uint16_t stanchion = mp_rgb565(0x5E3824u);
    mp_gfx_fill_rect(fb, bx + 16, PL_CH_Y + 5, 3, by - (PL_CH_Y + 5), stanchion);
    mp_gfx_fill_rect(fb, bx + bw - 19, PL_CH_Y + 5, 3, by - (PL_CH_Y + 5), stanchion);

    /* Soft overhead LED bloom when grow-lamp is ON */
    if (st->lamp_glow > 0.04f) {
        uint8_t halo_a = (uint8_t)(st->lamp_glow * 58.0f);
        uint16_t halo_c = st->lamp_purple ? mp_rgb565(0xD946EFu) : mp_rgb565(0xF5B959u);
        mp_gfx_fill_round_rect_a(fb, bx + 2, by + 5, bw - 4, 14, 7, halo_c, halo_a);
    }

    /* Brushed copper housing + top metallic specular bevel */
    mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 4, mp_rgb565(0x8C4E2Cu));
    mp_gfx_fill_round_rect(fb, bx + 2, by + 1, bw - 4, 3, 2, mp_rgb565(0xD68D5Eu));
    mp_gfx_hline(fb, bx + 10, by + 1, bw - 20, mp_rgb565(0xF0BA92u), 165u);

    /* Recessed diffuser LED bar underneath */
    uint32_t led_hi = st->lamp_purple ? 0xF5A8FFu : 0xFFF4D4u;
    uint16_t led_col = mp_lerp_rgb(0x2F2620u, led_hi, (uint8_t)(st->lamp_glow * 255.0f));
    mp_gfx_fill_round_rect(fb, bx + 10, by + bh - 2, bw - 20, 3, 1, led_col);
}

/* Sculpted shaded botanical leaf with center midrib & lateral veins */
static void draw_botanical_leaf(mp_canvas_t *fb, float bx, float by,
                                float angle_rad, float len, float half_w,
                                uint8_t tier, float lamp_glow, bool draw_dew, float dew_level)
{
    float ux = mp_cosf(angle_rad);
    float uy = mp_sinf(angle_rad);
    float nx = -uy;
    float ny = ux;

    /* Tiered emerald-jade botanical palette (0=deep lower, 1=mid jade, 2=sunlit upper) */
    uint32_t dark_rgb = (tier == 0u) ? 0x164E31u : ((tier == 1u) ? 0x1D6B3Fu : 0x26824Cu);
    uint32_t lit_rgb  = (tier == 0u) ? 0x29874Fu : ((tier == 1u) ? 0x38AE62u : 0x56CC7Bu);
    uint32_t tip_rgb  = (tier == 0u) ? 0x45AD68u : ((tier == 1u) ? 0x67D488u : 0x8DE8A4u);
    uint8_t warm_mix = (uint8_t)(lamp_glow * 46.0f);
    uint16_t col_dark = mp_rgb565(dark_rgb);
    uint16_t col_lit  = mp_lerp_rgb(lit_rgb, 0xB8F078u, warm_mix);
    uint16_t col_tip  = mp_lerp_rgb(tip_rgb, 0xE6F7A2u, warm_mix);
    uint16_t col_vein = mp_lerp_rgb(0x7AD996u, 0xD9FBC4u, (uint8_t)(lamp_glow * 160.0f));

    /* Pointed organic botanical profile via 5 overlapping elliptical discs (10 circles, 2.4x faster) */
    static const float k_t[5]        = {0.09f, 0.27f, 0.46f, 0.65f, 0.83f};
    static const float k_sin_pi_t[5] = {0.278991f, 0.750111f, 0.992115f, 0.891007f, 0.509041f};
    static const float k_env[5]      = {0.809017f, 0.998102f, 0.847289f, 0.571850f, 0.275842f};
    for (int i = 0; i < 5; ++i) {
        float t = k_t[i];
        float arch_up = k_sin_pi_t[i] * (half_w * 0.22f);
        float px = bx + ux * (t * len);
        float py = by + uy * (t * len) - arch_up;

        /* Slightly fuller radius keeps identical smooth almond silhouette with 10 circles */
        float r = half_w * k_env[i] * 1.04f;
        if (r < 2.0f) r = 2.0f;

        /* Shadow underside slightly offset downward */
        mp_gfx_fill_circle(fb, px, py + 1.5f, r, col_dark, 245u);
        /* Sunlit upper leaf blade */
        uint16_t blade_c = (t > 0.62f) ? col_tip : col_lit;
        mp_gfx_fill_circle(fb, px - ux * (r * 0.06f), py - 1.1f, r * 0.85f, blade_c, 238u);
    }

    /* Crisp pointed apex tip */
    float tip_x = bx + ux * (len + 3.2f);
    float tip_y = by + uy * (len + 3.2f);
    float sh_x = bx + ux * (len * 0.82f);
    float sh_y = by + uy * (len * 0.82f) - half_w * 0.12f;
    mp_gfx_fill_tri(fb, tip_x, tip_y,
                    sh_x + nx * (half_w * 0.34f), sh_y + ny * (half_w * 0.34f),
                    sh_x - nx * (half_w * 0.34f), sh_y - ny * (half_w * 0.34f),
                    col_tip, 240u);

    /* Center midrib leaf vein + delicate lateral veins */
    float mid_x = bx + ux * (len * 0.48f);
    float mid_y = by + uy * (len * 0.48f) - half_w * 0.22f;
    float end_x = bx + ux * (len * 0.88f);
    float end_y = by + uy * (len * 0.88f) - half_w * 0.08f;
    mp_gfx_line(fb, bx + ux * 2.0f, by + uy * 2.0f, mid_x, mid_y, 1.5f, col_vein, 185u);
    mp_gfx_line(fb, mid_x, mid_y, end_x, end_y, 1.1f, col_vein, 165u);

    /* 2 pairs of fine diagonal lateral veins */
    for (int v = 0; v < 2; ++v) {
        float vt = (v == 0) ? 0.34f : 0.60f;
        float vlen = half_w * ((v == 0) ? 0.68f : 0.46f);
        float vx0 = bx + ux * (len * vt);
        float vy0 = by + uy * (len * vt) - mp_sinf(vt * PL_PI_F) * (half_w * 0.22f);
        mp_gfx_line(fb, vx0, vy0,
                    vx0 + ux * (vlen * 0.55f) + nx * (vlen * 0.78f),
                    vy0 + uy * (vlen * 0.55f) + ny * (vlen * 0.78f),
                    1.0f, col_vein, 105u);
        mp_gfx_line(fb, vx0, vy0,
                    vx0 + ux * (vlen * 0.55f) - nx * (vlen * 0.78f),
                    vy0 + uy * (vlen * 0.55f) - ny * (vlen * 0.78f),
                    1.0f, col_vein, 95u);
    }

    /* Optional shimmering crystal water dew bead on leaf surface */
    if (draw_dew && dew_level > 0.25f) {
        float dx = bx + ux * (len * 0.54f) + nx * (half_w * 0.28f);
        float dy = by + uy * (len * 0.54f) - half_w * 0.20f;
        uint8_t da = (uint8_t)(mp_clampf(dew_level, 0.0f, 1.0f) * 235.0f);
        mp_gfx_fill_circle(fb, dx, dy + 1.0f, 3.6f, mp_rgb565(0x0B3824u), (uint8_t)(da / 2u));
        mp_gfx_fill_circle(fb, dx, dy, 3.2f, mp_rgb565(0x88E7F7u), da);
        mp_gfx_fill_circle(fb, dx - 1.0f, dy - 1.0f, 1.2f, MP_C_WHITE, 250u);
    }
}

static void draw_curved_stem(mp_canvas_t *fb, float x0, float y0, float cx, float cy,
                             float x1, float y1, float w0, float w1,
                             uint32_t col0_rgb, uint32_t col1_rgb)
{
    const int segs = 14;
    float px = x0;
    float py = y0;
    for (int i = 1; i <= segs; ++i) {
        float t = (float)i / (float)segs;
        float inv = 1.0f - t;
        float nx = inv * inv * x0 + 2.0f * inv * t * cx + t * t * x1;
        float ny = inv * inv * y0 + 2.0f * inv * t * cy + t * t * y1;
        float w = w0 + (w1 - w0) * t;
        uint16_t col = mp_lerp_rgb(col0_rgb, col1_rgb, (uint8_t)(t * 255.0f));
        mp_gfx_line(fb, px, py, nx, ny, w, col, 255u);
        /* Crisp warm sunlit rim along left edge of woody/green stem */
        mp_gfx_line(fb, px - w * 0.24f, py, nx - w * 0.24f, ny,
                    w * 0.26f, mp_rgb565(0x7CB87Du), 95u);
        px = nx;
        py = ny;
    }
}

static void pl_bud(mp_canvas_t *fb, float bx, float by, float scale)
{
        /* Sculpted unopened coral-amber flower bud nestled in green calyx */
        mp_gfx_fill_circle(fb, bx, by + 3.0f * scale, 7.0f * scale, mp_rgb565(0x287846u), 255u);
        mp_gfx_fill_circle(fb, bx, by - 2.0f * scale, 9.5f * scale, mp_rgb565(0xE8531Eu), 255u);
        mp_gfx_fill_circle(fb, bx - 2.0f * scale, by - 5.0f * scale, 6.2f * scale, mp_rgb565(0xFF934Fu), 245u);
        mp_gfx_fill_circle(fb, bx - 3.0f * scale, by - 7.5f * scale, 2.4f * scale, mp_rgb565(0xFFD8A8u), 230u);
}

static void draw_botanical_plant(mp_canvas_t *fb, const plant_state_t *st, uint8_t stage, int kind)
{
    /* Combine gentle living breeze + damped spring sway + IMU tilt + phototropism lean */
    float breeze = mp_sinf(st->breeze_t * 1.15f) * 3.6f +
                   mp_sinf(st->breeze_t * 2.45f + 1.1f) * 1.2f;
    float sway = mp_clampf(st->sway + st->imu_lean + st->photo_lean + breeze, -44.0f, 44.0f);
    float sway_ang = sway * 0.011f;

    float root_x = PL_CH_CX;
    float root_y = PL_SOIL_BASE_Y + 2.0f;

    /* Height & curvature scale across 4 stages */
    float stem_h = (stage == 0u) ? 74.0f
                   : ((stage == 1u) ? 142.0f
                      : ((stage == 2u) ? 166.0f : 182.0f));
    float tip_x = root_x + sway * (stage == 0u ? 0.55f : 0.92f);
    float tip_y = root_y - stem_h;
    float ctrl_x = root_x + sway * 0.30f - (stage >= 1u ? 10.0f : 0.0f);
    float ctrl_y = root_y - stem_h * 0.52f;

    /* Helper lambda-style Bezier sampler for branching nodes along main stem */
    /* Node at t=0.38 (lower), t=0.68 (mid), t=0.92 (upper) */
    float t1 = 0.38f, i1 = 1.0f - t1;
    float n1x = i1 * i1 * root_x + 2.0f * i1 * t1 * ctrl_x + t1 * t1 * tip_x;
    float n1y = i1 * i1 * root_y + 2.0f * i1 * t1 * ctrl_y + t1 * t1 * tip_y;

    float t2 = 0.68f, i2 = 1.0f - t2;
    float n2x = i2 * i2 * root_x + 2.0f * i2 * t2 * ctrl_x + t2 * t2 * tip_x;
    float n2y = i2 * i2 * root_y + 2.0f * i2 * t2 * ctrl_y + t2 * t2 * tip_y;

    float t3 = 0.92f, i3 = 1.0f - t3;
    float n3x = i3 * i3 * root_x + 2.0f * i3 * t3 * ctrl_x + t3 * t3 * tip_x;
    float n3y = i3 * i3 * root_y + 2.0f * i3 * t3 * ctrl_y + t3 * t3 * tip_y;

    /* 1. Draw main curved woody-to-emerald stem */
    float base_w = (stage == 0u) ? 5.0f : ((stage == 1u) ? 7.6f : ((stage == 2u) ? 8.8f : 9.8f));
    float top_w  = (stage == 0u) ? 3.2f : 3.6f;
    uint32_t root_col = (stage == 0u) ? 0x357A46u : 0x5A3F28u;
    draw_curved_stem(fb, root_x, root_y, ctrl_x, ctrl_y, tip_x, tip_y,
                     base_w, top_w, root_col, 0x3B9456u);

    if (stage == 0u) {
        /* Stage 0: Sprouting seedling — 2 lush cotyledon leaves + tender heart shoot */
        draw_botanical_leaf(fb, tip_x - 1.0f, tip_y + 6.0f, -2.55f + sway_ang,
                            46.0f, 18.0f, 1u, st->lamp_glow, true, st->dew_level);
        draw_botanical_leaf(fb, tip_x + 1.0f, tip_y + 4.0f, -0.58f + sway_ang,
                            46.0f, 18.0f, 2u, st->lamp_glow, false, 0.0f);
        draw_botanical_leaf(fb, tip_x, tip_y + 2.0f, -1.56f + sway_ang,
                            28.0f, 11.0f, 2u, st->lamp_glow, false, 0.0f);
        return;
    }

    /* 2. Side woody branches for Stages 1..3 */
    float br_lx = n1x - 28.0f + sway * 0.25f;
    float br_ly = n1y - 16.0f;
    draw_curved_stem(fb, n1x, n1y, n1x - 14.0f, n1y - 4.0f, br_lx, br_ly,
                     4.2f, 2.4f, 0x4E3E29u, 0x3A884Fu);

    float br_rx = n2x + 30.0f + sway * 0.35f;
    float br_ry = n2y - 15.0f;
    draw_curved_stem(fb, n2x, n2y, n2x + 16.0f, n2y - 5.0f, br_rx, br_ry,
                     3.8f, 2.2f, 0x3E6E3Fu, 0x3E9858u);

    /* Back-layer deep-emerald foliage */
    draw_botanical_leaf(fb, br_lx + 2.0f, br_ly + 2.0f, 2.86f + sway_ang,
                        56.0f, 21.0f, 0u, st->lamp_glow, false, 0.0f);
    draw_botanical_leaf(fb, n1x + 3.0f, n1y + 4.0f, 0.22f + sway_ang,
                        58.0f, 22.0f, 0u, st->lamp_glow, true, st->dew_level);

    /* Mid-tier vibrant jade foliage */
    draw_botanical_leaf(fb, br_lx, br_ly, -2.35f + sway_ang,
                        54.0f, 21.0f, 1u, st->lamp_glow, true, st->dew_level);
    draw_botanical_leaf(fb, br_rx, br_ry, -0.32f + sway_ang,
                        54.0f, 21.0f, 1u, st->lamp_glow, false, 0.0f);
    draw_botanical_leaf(fb, n2x - 2.0f, n2y + 2.0f, -2.62f + sway_ang,
                        52.0f, 20.0f, 1u, st->lamp_glow, false, 0.0f);

    /* Upper sunlit emerald crown leaves */
    draw_botanical_leaf(fb, n3x - 2.0f, n3y + 2.0f, -2.18f + sway_ang,
                        46.0f, 18.0f, 2u, st->lamp_glow, false, 0.0f);
    draw_botanical_leaf(fb, n3x + 2.0f, n3y + 2.0f, -0.92f + sway_ang,
                        48.0f, 19.0f, 2u, st->lamp_glow, true, st->dew_level);

    if (stage == 1u) {
        /* Stage 1 (Default Frame 1): Lush bonsai seedling with upright sunlit heart leaf */
        draw_botanical_leaf(fb, tip_x, tip_y + 2.0f, -1.55f + sway_ang * 1.2f,
                            38.0f, 15.0f, 2u, st->lamp_glow, false, 0.0f);
    } else if (stage == 2u) {
        /* Stage 2: Budding bonsai — additional foliage + 2 sculpted coral flower buds */
        draw_botanical_leaf(fb, br_rx - 2.0f, br_ry + 2.0f, 0.45f + sway_ang,
                            42.0f, 17.0f, 0u, st->lamp_glow, false, 0.0f);
        pl_bud(fb, tip_x, tip_y - 4.0f, 1.05f);
        pl_bud(fb, br_rx + 8.0f, br_ry - 8.0f, 0.78f);
    } else {
        /* Stage 3: Full blooming botanical specimen — lush canopy + 3 sculpted blossoms */
        draw_botanical_leaf(fb, br_rx - 2.0f, br_ry + 2.0f, 0.48f + sway_ang,
                            46.0f, 18.0f, 0u, st->lamp_glow, false, 0.0f);
        draw_botanical_leaf(fb, br_lx - 4.0f, br_ly - 6.0f, -1.85f + sway_ang,
                            40.0f, 16.0f, 2u, st->lamp_glow, false, 0.0f);
        float scale = 1.0f - 0.8f * st->opening_ms / 1400.0f;
        if (kind != 1 && kind != 3 && kind != 9) {
            pl_flower(fb,br_lx-9,br_ly-8,26*scale,st->breeze_t+1,kind);
            pl_flower(fb,br_rx+14,br_ry,22*scale,st->breeze_t+2,kind);
        }
        pl_flower(fb,tip_x,tip_y+5,45*scale,st->breeze_t,kind);
    }
}

static void draw_chamber_atmosphere(mp_canvas_t *fb, const plant_state_t *st)
{
    /* Clip particles strictly inside glass walls */
    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, PL_CH_X + 4, PL_CH_Y + 14, PL_CH_W - 8, PL_CH_H - 20);

    /* 1. Floating warm/full-spectrum light motes when grow-lamp is active */
    if (st->lamp_glow > 0.08f) {
        uint16_t mote_halo = st->lamp_purple ? mp_rgb565(0xD946EFu) : mp_rgb565(0xF5B959u);
        uint16_t mote_core = st->lamp_purple ? mp_rgb565(0xF5D0FEu) : mp_rgb565(0xFFF3C4u);
        for (int i = 0; i < PL_MOTE_N; ++i) {
            const pl_mote_t *m = &st->motes[i];
            float pulse = 0.55f + 0.45f * mp_sinf(st->breeze_t * 1.9f + m->phase);
            uint8_t a_halo = (uint8_t)(pulse * st->lamp_glow * 52.0f);
            uint8_t a_core = (uint8_t)(pulse * st->lamp_glow * 195.0f);
            mp_gfx_fill_circle(fb, m->x, m->y, m->size * 2.4f, mote_halo, a_halo);
            mp_gfx_fill_circle(fb, m->x, m->y, m->size, mote_core, a_core);
        }
    }

    /* 1b. Interactive collectible glistening leaf dewdrop (+5 XP on tap) */
    if (st->dew.active) {
        float pulse = 0.5f + 0.5f * mp_sinf(st->breeze_t * 4.5f);
        float dx = st->dew.x;
        float dy = st->dew.y;
        mp_gfx_stroke_circle(fb, dx, dy, 8.0f + pulse * 4.0f, 1.3f,
                             mp_rgb565(0x67E8F9u), (uint8_t)(70.0f + pulse * 100.0f));
        mp_gfx_fill_circle(fb, dx, dy + 1.2f, 5.4f, mp_rgb565(0x0B3824u), 115u);
        mp_gfx_fill_circle(fb, dx, dy, 5.2f, mp_rgb565(0x7DD3FCu), 235u);
        mp_gfx_fill_circle(fb, dx - 1.5f, dy - 1.6f, 2.0f, MP_C_WHITE, 255u);
    }

    /* 1c. Glass condensation mist veil & wipeable droplets from long-press watering */
    if (st->mist_density > 0.01f) {
        uint8_t fog_a = (uint8_t)(st->mist_density * 28.0f);
        if (fog_a >= 2u) {
            mp_gfx_fill_round_rect_a(fb, PL_CH_X + 6, PL_CH_Y + 18, PL_CH_W - 12, PL_CH_H - 36,
                                     22, mp_rgb565(0xB8E8E4u), fog_a);
        }
        for (int i = 0; i < PL_MIST_N; ++i) {
            const pl_mist_t *md = &st->mist[i];
            if (md->alpha <= 0.04f) continue;
            uint8_t ma = (uint8_t)(md->alpha * 175.0f);
            mp_gfx_fill_circle(fb, md->x, md->y + 1.0f, md->r, mp_rgb565(0x132E2Bu), (uint8_t)(ma / 2u));
            mp_gfx_fill_circle(fb, md->x, md->y, md->r, mp_rgb565(0xCCFBF1u), ma);
            mp_gfx_stroke_circle(fb, md->x, md->y, md->r, 1.0f, MP_C_WHITE, (uint8_t)(ma / 2u));
            mp_gfx_fill_circle(fb, md->x - md->r * 0.30f, md->y - md->r * 0.30f,
                               md->r * 0.28f, MP_C_WHITE, ma);
        }
    }

    /* 2. Animated falling water droplets + splashing moss rings when watering */
    if (st->water_anim_ms > 0u) {
        float prog = 1.0f - (float)st->water_anim_ms / 1350.0f;
        uint16_t drop_body = mp_rgb565(0x5EEAD4u);
        uint16_t drop_core = mp_rgb565(0xE0F2FEu);
        for (int i = 0; i < PL_DROP_N; ++i) {
            const pl_drop_t *d = &k_drops[i];
            float fall_y = (float)(PL_CH_Y + 26) - d->y_off + prog * 310.0f * d->speed;
            float surf = pl_soil_surface_y(d->x);
            if (fall_y > (float)(PL_CH_Y + 18) && fall_y < surf) {
                /* Teardrop tail + bright water bead */
                mp_gfx_fill_tri(fb, d->x, fall_y - d->radius * 2.3f,
                                d->x - d->radius * 0.85f, fall_y,
                                d->x + d->radius * 0.85f, fall_y,
                                drop_body, 220u);
                mp_gfx_fill_circle(fb, d->x, fall_y, d->radius, drop_body, 235u);
                mp_gfx_fill_circle(fb, d->x - d->radius * 0.28f, fall_y - d->radius * 0.25f,
                                   d->radius * 0.35f, drop_core, 240u);
            } else if (fall_y >= surf && fall_y < surf + 42.0f) {
                /* Expanding splash ring on mossy soil */
                float sp = (fall_y - surf) / 42.0f;
                uint8_t sa = (uint8_t)((1.0f - sp) * 195.0f);
                float sr = 3.0f + sp * 14.0f;
                mp_gfx_stroke_circle(fb, d->x, surf, sr, 1.4f, drop_core, sa);
            }
        }
    }

    fb->clip = saved;
}

static void draw_glass_rim_and_highlights(mp_canvas_t *fb)
{
    /* Subtle etched laboratory height markings on right interior glass wall */
    uint16_t etch_c = mp_rgb565(0x456257u);
    for (int ty = 112; ty <= 292; ty += 20) {
        bool major = ((ty - 112) % 60 == 0);
        int tw = major ? 9 : 5;
        mp_gfx_hline(fb, PL_CH_X + PL_CH_W - 6 - tw, ty, tw, etch_c, major ? 120u : 70u);
    }

    /* Crisp beveled outer glass wall rim (#2D423A) + thin inner optical catchlight */
    mp_gfx_stroke_round_rect(fb, PL_CH_X, PL_CH_Y, PL_CH_W, PL_CH_H, PL_CH_R,
                             2, mp_rgb565(0x2D423Au), 248u);
    mp_gfx_stroke_round_rect(fb, PL_CH_X + 2, PL_CH_Y + 2, PL_CH_W - 4, PL_CH_H - 4,
                             PL_CH_R - 2, 1, mp_rgb565(0x5A7E70u), 78u);

    /* Glossy curved upper-left glass specular highlight arc + vertical streak */
    mp_gfx_arc(fb, (float)(PL_CH_X + PL_CH_R), (float)(PL_CH_Y + PL_CH_R),
               (float)(PL_CH_R - 5), 2.4f, 276.0f, 76.0f, MP_C_WHITE, 78u);
    mp_gfx_fill_round_rect_a(fb, PL_CH_X + 7, PL_CH_Y + 34, 3, 126, 1, MP_C_WHITE, 44u);
    mp_gfx_fill_round_rect_a(fb, PL_CH_X + 8, PL_CH_Y + 42, 2, 62, 1, MP_C_WHITE, 74u);

    /* Subtle counter-reflection glint along lower-right glass curve */
    mp_gfx_arc(fb, (float)(PL_CH_X + PL_CH_W - PL_CH_R), (float)(PL_CH_Y + PL_CH_H - PL_CH_R),
               (float)(PL_CH_R - 5), 1.8f, 102.0f, 68.0f, MP_C_WHITE, 48u);
    mp_gfx_fill_round_rect_a(fb, PL_CH_X + PL_CH_W - 10, PL_CH_Y + 206, 2, 92, 1, MP_C_WHITE, 26u);
}

/* ── Right-Side Minimal Braun Micro-Climate Telemetry Rail ───────────────── */
static void draw_vertical_micro_gauge(mp_canvas_t *fb, int x, int y, int h,
                                      float frac, uint16_t fill_col, uint16_t cap_col)
{
    frac = mp_clampf(frac, 0.0f, 1.0f);
    /* Dark recessed hairline track + micro graduated side ticks */
    mp_gfx_fill_rect(fb, x, y, 5, h, mp_rgb565(0x18201Du));
    for (int k = 0; k <= 4; ++k) {
        int ty = y + (h * k) / 4;
        mp_gfx_hline(fb, x + 6, ty, (k == 0 || k == 4) ? 4 : 2, mp_rgb565(0x2D3833u), 180u);
    }
    int fill_h = (int)((float)h * frac + 0.5f);
    if (fill_h > 0) {
        int fy = y + h - fill_h;
        mp_gfx_fill_rect(fb, x, fy, 5, fill_h, fill_col);
        /* Crisp glowing top meniscus cap */
        mp_gfx_fill_rect(fb, x, fy, 5, fill_h >= 3 ? 3 : fill_h, cap_col);
    }
}

static void draw_telemetry_rail(mp_canvas_t *fb, const mp_ctx_t *ctx, const plant_state_t *st)
{
    const mp_store_t *cfg = ctx ? ctx->store : NULL;
    bool en = ctx ? ctx->lang_en : false;
    uint8_t stage = cfg ? (cfg->plant_stage % 4u) : 1u;
    uint16_t plant_xp = cfg ? cfg->plant_xp : 25u;

    uint16_t col_lbl = mp_rgb565(0x7E8D87u);
    uint16_t col_div = mp_rgb565(0x1D2522u);

    /* 1. 水分 (Moisture % + animated teal-white vertical hairline gauge) */
    int moist_i = mp_clampi((int)(st->moisture_pct + 0.5f), 0, 100);
    draw_vertical_micro_gauge(fb, PL_RAIL_X + 2, 70, 58, st->moisture_pct * 0.01f,
                              mp_rgb565(0x4FD1C5u), mp_rgb565(0xE6FFFAu));
    mp_font_draw(fb, MP_FONT_SM, PL_RAIL_X + 16, 68, en ? "H2O" : "水分", col_lbl, 255u);
    char m_buf[32];
    snprintf(m_buf, sizeof(m_buf), "%d%%", moist_i);
    mp_font_draw(fb, MP_FONT_BODY, PL_RAIL_X + 16, 94, m_buf, mp_rgb565(0xE6FFFAu), 255u);
    mp_gfx_hline(fb, PL_RAIL_X, 140, PL_RAIL_W, col_div, 255u);

    /* 2. 光照 (LUX + warm amber vertical hairline gauge) */
    uint16_t lux = pl_effective_lux(ctx, st);
    float lux_frac = mp_clampf((float)lux / 900.0f, 0.06f, 1.0f);
    draw_vertical_micro_gauge(fb, PL_RAIL_X + 2, 154, 66, lux_frac,
                              st->grow_lamp_on ? mp_rgb565(0xE89B24u) : mp_rgb565(0x4A4032u),
                              st->grow_lamp_on ? mp_rgb565(0xFEF3C7u) : mp_rgb565(0x786B58u));
    mp_font_draw(fb, MP_FONT_SM, PL_RAIL_X + 16, 150, en ? "LIGHT" : "光照", col_lbl, 255u);
    char l_buf[32];
    if (lux >= 1000u) {
        snprintf(l_buf, sizeof(l_buf), "%u.%uk", (unsigned)(lux / 1000u), (unsigned)((lux % 1000u) / 100u));
    } else {
        snprintf(l_buf, sizeof(l_buf), "%u", (unsigned)lux);
    }
    mp_font_draw(fb, MP_FONT_BODY, PL_RAIL_X + 16, 175, l_buf,
                 st->grow_lamp_on ? (st->lamp_purple ? mp_rgb565(0xE879F9u) : mp_rgb565(0xFDE68Au))
                                  : mp_rgb565(0x9CA3AFu), 255u);
    mp_font_draw(fb, MP_FONT_SM, PL_RAIL_X + 16, 203,
                 (st->grow_lamp_on && st->lamp_purple) ? (en ? "FULL" : "全光谱") : "LUX",
                 (st->grow_lamp_on && st->lamp_purple) ? mp_rgb565(0xD946EFu) : mp_rgb565(0x5E6864u), 255u);
    mp_gfx_hline(fb, PL_RAIL_X, 232, PL_RAIL_W, col_div, 255u);

    /* 3. 成长 (LV + XP progress vertical hairline gauge) */
    uint16_t xp_base = pl_stage_xp_base(stage);
    uint16_t xp_next = pl_stage_xp_next(stage);
    float xp_frac = 1.0f;
    if (stage < 3u && xp_next > xp_base) {
        int32_t rel = (int32_t)plant_xp - (int32_t)xp_base;
        xp_frac = mp_clampf((float)rel / (float)(xp_next - xp_base), 0.08f, 1.0f);
    }
    draw_vertical_micro_gauge(fb, PL_RAIL_X + 2, 246, 66, xp_frac,
                              mp_rgb565(0x34B864u), mp_rgb565(0xBBF7D0u));
    mp_font_draw(fb, MP_FONT_SM, PL_RAIL_X + 16, 242, en ? "GROW" : "成长", col_lbl, 255u);
    char lv_buf[32], xp_buf[32];
    snprintf(lv_buf, sizeof(lv_buf), "LV%u", (unsigned)(stage + 1u));
    if (plant_xp >= 1000u) {
        snprintf(xp_buf, sizeof(xp_buf), "XP %uk", (unsigned)(plant_xp / 1000u));
    } else {
        snprintf(xp_buf, sizeof(xp_buf), "XP %u", (unsigned)plant_xp);
    }
    mp_font_draw(fb, MP_FONT_BODY, PL_RAIL_X + 16, 267, lv_buf, MP_C_TEXT, 255u);
    mp_font_draw(fb, MP_FONT_SM, PL_RAIL_X + 16, 295, xp_buf, MP_C_OK, 255u);
    mp_gfx_hline(fb, PL_RAIL_X, 324, PL_RAIL_W, col_div, 255u);

    /* 4. Plant Mood Status (舒展 / 缺水 / 沐光) */
    const char *mood_zh;
    const char *mood_en;
    uint16_t mood_col;
    if (moist_i < 42) {
        mood_zh = "缺水";
        mood_en = "Dry";
        mood_col = mp_rgb565(0xFB923Cu);
    } else if (st->grow_lamp_on && (st->sun_anim_ms > 0u || lux >= 620u)) {
        mood_zh = "沐光";
        mood_en = "Sun";
        mood_col = mp_rgb565(0xFDE68Au);
    } else {
        mood_zh = "舒展";
        mood_en = "Lush";
        mood_col = mp_rgb565(0x6EE7B7u);
    }
    mp_gfx_fill_rect(fb, PL_RAIL_X + 2, 340, 5, 48, mood_col);
    mp_font_draw(fb, MP_FONT_SM, PL_RAIL_X + 16, 336, en ? "MOOD" : "状态", col_lbl, 255u);
    mp_font_draw(fb, MP_FONT_BODY, PL_RAIL_X + 16, 363, en ? mood_en : mood_zh, mood_col, 255u);
}

/* ── Slim Flat Bottom Hardware Trigger Bar (Zero Rounded Pills) ─────────── */
static void draw_droplet_icon(mp_canvas_t *fb, float cx, float cy, uint16_t col)
{
    mp_gfx_fill_tri(fb, cx, cy - 8.5f, cx - 5.5f, cy + 1.2f, cx + 5.5f, cy + 1.2f, col, 255u);
    mp_gfx_fill_circle(fb, cx, cy + 2.2f, 5.5f, col, 255u);
    mp_gfx_fill_circle(fb, cx - 1.8f, cy + 1.2f, 1.5f, MP_C_WHITE, 230u);
}

static void draw_bottom_triggers(mp_canvas_t *fb, const plant_state_t *st, bool en)
{
    uint16_t rule_c = mp_rgb565(0x232D28u);
    mp_gfx_hline(fb, PL_BAR_X0, PL_BAR_Y, PL_BAR_X1 - PL_BAR_X0, rule_c, 255u);
    mp_gfx_vline(fb, PL_BAR_MID_X, PL_BAR_Y + 11, 24, rule_c, 235u);

    /* Left flat trigger: [Droplet] 浇水 */
    const char *w_lbl = en ? "Water" : "浇水";
    int w_tw = mp_font_measure(MP_FONT_BODY, w_lbl);
    int w_cx = (PL_BAR_X0 + PL_BAR_MID_X) / 2;
    int w_start = w_cx - (w_tw + 22) / 2;
    bool watering = (st->water_anim_ms > 0u);
    uint16_t drop_c = watering ? mp_rgb565(0x7DD3FCu) : mp_rgb565(0x5EEAD4u);
    draw_droplet_icon(fb, (float)(w_start + 7), (float)(PL_BAR_Y + 23), drop_c);
    mp_font_draw(fb, MP_FONT_BODY, w_start + 22, PL_BAR_Y + 10, w_lbl,
                 watering ? mp_rgb565(0xE0F2FEu) : MP_C_TEXT, 255u);
    if (watering) {
        mp_gfx_fill_rect(fb, w_cx - 24, PL_BAR_Y + 42, 48, 2, mp_rgb565(0x5EEAD4u));
    }

    /* Right flat trigger: [Sun] 补光灯 */
    const char *l_lbl = en ? "Lamp" : "补光灯";
    int l_tw = mp_font_measure(MP_FONT_BODY, l_lbl);
    int l_cx = (PL_BAR_MID_X + PL_BAR_X1) / 2;
    int l_start = l_cx - (l_tw + 26) / 2;
    uint16_t sun_c = st->grow_lamp_on ? mp_rgb565(0xFDA711u) : mp_rgb565(0x6E7672u);
    mp_icon_sun(fb, l_start + 9, PL_BAR_Y + 24, 18, sun_c);
    mp_font_draw(fb, MP_FONT_BODY, l_start + 25, PL_BAR_Y + 10, l_lbl,
                 st->grow_lamp_on ? MP_C_TEXT : MP_C_TEXT_SEC, 255u);
    if (st->grow_lamp_on) {
        mp_gfx_fill_rect(fb, l_cx - 26, PL_BAR_Y + 42, 52, 2, MP_C_ORANGE);
    }
}

/* ── Main Render Entry ────────────────────────────────────────────────────── */
static void pl_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    plant_state_t *st = (plant_state_t *)state;
    const mp_store_t *cfg = ctx->store;
    bool en = ctx->lang_en;
    uint8_t stage = cfg ? (cfg->plant_stage % 4u) : 1u;

    static const char *const k_st_zh[4] = {"发芽期", "小苗期", "花苞期", "盛开期"};
    static const char *const k_st_en[4] = {"Sprout", "Seedling", "Budding", "Blooming"};

    /* Pure #000000 OLED chassis */
    mp_canvas_clear(fb, MP_C_BG);

    if (cfg && st->album) {
        pl_album(fb,cfg,en);
        return;
    }
    bool seed = cfg && !cfg->plant_xp && !stage;
    int kind = cfg && cfg->flower_seed ? cfg->flower_seed-1 : 0;
    /* Slim Braun Top Row (y=12..44, zero bulky pills) */
    mp_compact_header_left(fb, en ? "Terrarium" : "电子盆栽", 268, MP_C_WHITE);

    const char *st_str = seed ? (en ? "Seed" : "种子") : stage == 3 ? pl_name(kind,en) : en ? k_st_en[stage] : k_st_zh[stage];
    int st_w = mp_font_measure(MP_FONT_SM, st_str);
    int st_x = 452 - st_w;
    uint16_t dot_c = st->grow_lamp_on ? mp_rgb565(0x6EE7B7u) : mp_rgb565(0x4B5563u);
    mp_gfx_fill_circle(fb, (float)(st_x - 11), 27.0f, 3.5f, dot_c, 255u);
    mp_font_draw(fb, MP_FONT_SM, st_x, 17, st_str, mp_rgb565(0x86EFACu), 255u);
    mp_gfx_hline(fb, PL_CH_X, 48, 424, mp_rgb565(0x18211Du), 255u);

    /* Hero Illuminated Glass Terrarium Chamber (x=28..356, y=56..406) */
    bool pebbles_cached = draw_terrarium_chamber_interior(fb, st, stage);
    draw_river_pebbles_and_moss(fb, st, pebbles_cached);
    draw_copper_grow_bar(fb, st);
    {
        mp_rect_t plant_clip = fb->clip;
        mp_canvas_set_clip(fb, PL_CH_X + 3, PL_CH_Y + 3, PL_CH_W - 6, PL_CH_H - 6);
        if (seed) {
            float r = 22 + 3*mp_sinf(st->breeze_t*2);
            mp_gfx_fill_circle(fb,192,307,r,mp_rgb565(0xffdb78),48);
            mp_gfx_fill_circle(fb,192,307,14,mp_rgb565(0x834021),255);
            mp_gfx_fill_circle(fb,194,304,11,mp_rgb565(0xd99445),255);
            mp_gfx_fill_circle(fb,198,299,4,mp_rgb565(0xffdf90),255);
            mp_font_draw_aligned(fb,MP_FONT_BODY,32,196,320,MP_ALIGN_CENTER,
                                 en ? "Mystery seed" : "神秘种子",MP_C_WHITE,255);
            mp_font_draw_aligned(fb,MP_FONT_SM,32,235,320,MP_ALIGN_CENTER,
                                 en ? "Water to sprout" : "浇水让种子发芽",mp_rgb565(0xb9edb0),255);
        } else draw_botanical_plant(fb, st, stage, kind);
        fb->clip = plant_clip;
    }
    draw_chamber_atmosphere(fb, st);
    draw_glass_rim_and_highlights(fb);
    char album[64];
    snprintf(album,sizeof(album),"%s  %d/10  >",stage == 3 ? (en ? "Flowers / Sow" : "图鉴 / 播种") :
             (en ? "Flowers" : "花朵图鉴"),cfg ? __builtin_popcount(cfg->flower_album) : 0);
    mp_gfx_fill_round_rect_a(fb,70,352,244,44,22,mp_rgb565(0x061711),225);
    mp_font_draw_aligned(fb,MP_FONT_SM,70,363,244,MP_ALIGN_CENTER,album,mp_rgb565(0xc6f9d4),255);

    /* Right-Side Minimal Micro-Climate Telemetry Rail (x=368..458, y=64..400) */
    draw_telemetry_rail(fb, ctx, st);

    /* Slim Flat Bottom Hardware Trigger Bar (y=420..466, R60-safe) */
    draw_bottom_triggers(fb, st, en);
}

static bool pl_back(mp_ctx_t *ctx, void *state)
{
    plant_state_t *st = (plant_state_t *)state;
    if (!st) return false;
    if (st->album) {
        st->album = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_plant = {
    .id = MP_APP_PLANT,
    .slug = "plant",
    .name_zh = "桌宠",
    .name_en = "Plant",
    .icon = MP_ICO_PLANT,
    .page = 4,
    .slot = 3,
    .flags = MP_APP_FLAG_NEEDS_IMU,
    .state_size = sizeof(plant_state_t),
    .on_enter = pl_enter,
    .on_exit = pl_exit,
    .on_input = pl_input,
    .on_tick = pl_tick,
    .on_render = pl_render,
    .on_back = pl_back,
    .on_mcp_cmd = pl_mcp_cmd,
};
