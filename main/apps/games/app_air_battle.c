// SPDX-License-Identifier: Apache-2.0
/**
 * Page 6 Slot 1: Neon Rain / Air Battle (霓虹雨 · 霓虹空战)
 * HTML Air Battle faithful 480x480 vertical arcade shooter for Mosaico Pocket:
 *  - 2-layer parallax starfield + pre-spawned opening V-formation on frame 1
 *  - Sculpted swept-delta player fighter jet with twin animated exhaust plumes,
 *    dashed aim guide, and invulnerability shield ring
 *  - 4 distinct enemy archetypes (Scout dart, Twin-wing interceptor, Heavy
 *    armored cruiser with HP bar & telegraph lock, Boss dreadnought with
 *    glowing reactor core & radial/fan/turret bullet patterns)
 *  - Multi-frame orange/gold/white particle explosions, burst rings & floating
 *    score/combo popups
 *  - 48px-offset touch drag, optional IMU tilt aim & Joystick, BOOT smart-bomb
 *    EMP wave ring, and R60-safe top HUD + telemetry rails
 */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

#define NR_TWO_PI_F      6.28318531f
#define NR_DEG2RAD_F     0.01745329f

#define NR_STARS_FAR     32
#define NR_STARS_NEAR    16
#define NR_MAX_PBUL      32
#define NR_MAX_EBUL      56
#define NR_MAX_ENEM      12
#define NR_MAX_PARTS     56
#define NR_MAX_RINGS     10
#define NR_MAX_POPS      10

#define NR_MAX_HP        4
#define NR_MAX_EMP       3
#define NR_EMP_KILLS_REQ 12

#define NR_PLAY_MIN_X    34.0f
#define NR_PLAY_MAX_X    446.0f
#define NR_PLAY_MIN_Y    98.0f
#define NR_PLAY_MAX_Y    434.0f

/* Exact RGB565 palette accents projected from air-battle.css & sprites */
#define NR_C_RED         ((uint16_t)0xE9A5u) /* #E8362D --brand-red */
#define NR_C_RED_DARK    ((uint16_t)0x8882u) /* #881214 crimson shade */
#define NR_C_GOLD        ((uint16_t)0xFEC9u) /* #FFD84D explosion gold */
#define NR_C_CYAN        ((uint16_t)0x6F7Fu) /* #68ECFF EMP wave inner */
#define NR_C_CANOPY      ((uint16_t)0x1946u) /* #1E2832 cockpit visor */
#define NR_C_ARMOR       ((uint16_t)0x2966u) /* #2B2D32 heavy cruiser hull */
#define NR_C_STAR_DIM    ((uint16_t)0x422Au) /* #444750 far star */
#define NR_C_STAR_WARM   ((uint16_t)0xDEFCu) /* #D8DCE6 near star */

typedef enum {
    NR_ENEM_SCOUT = 0,       /* Crimson dart trident (enemy-a) */
    NR_ENEM_INTERCEPTOR = 1, /* Orange twin-wing banking striker (enemy-b/c) */
    NR_ENEM_CRUISER = 2,     /* Heavy armored cruiser with HP bar (enemy-d) */
    NR_ENEM_BOSS = 3,        /* Boss dreadnought with glowing core & radial patterns */
} nr_enem_kind_t;

typedef struct {
    float x, y;
    float speed;
    uint8_t size;
    uint8_t bright;
} nr_star_t;

typedef struct {
    float x, y;
    float vx, vy;
    float angle_rad;
    uint8_t style;
    bool active;
} nr_bul_t;

typedef struct {
    float x, y;
    float vx, vy;
    float origin_x;
    float amp;
    float phase;
    float omega;
    float bank_rad;
    int16_t hp;
    int16_t max_hp;
    uint8_t kind;
    uint8_t pattern_idx;
    uint16_t entry_ms;
    uint16_t hit_flash_ms;
    uint16_t fire_ms;
    uint16_t turn_ms;
    uint16_t turn_every_ms;
    bool active;
} nr_enem_t;

typedef struct {
    float x, y;
    float vx, vy;
    float r;
    uint16_t age_ms;
    uint16_t life_ms;
    uint16_t color;
    uint8_t kind; /* 0=ember dot, 1=spark streak, 2=boom flash core */
    bool active;
} nr_part_t;

typedef struct {
    float x, y;
    float r_start;
    float r_end;
    float thickness;
    uint16_t age_ms;
    uint16_t life_ms;
    uint16_t color;
    uint8_t style; /* 0=burst/combo ring, 1=EMP dual wave */
    bool active;
} nr_ring_t;

typedef struct {
    float x, y;
    uint16_t age_ms;
    uint16_t life_ms;
    uint16_t color;
    char text[16];
    bool active;
} nr_pop_t;

typedef struct {
    float px, py;
    float tx, ty;
    float bank_rad;
    int hp;
    int weapon_lvl;          /* 1..3 */
    int emp_charges;         /* 0..NR_MAX_EMP */
    int emp_kill_prog;       /* 0..NR_EMP_KILLS_REQ-1 */

    float aim_deg;           /* -26..+26 deg (IMU tilt aiming) */
    float imu_neutral_roll;
    float imu_filt_roll;
    bool imu_calibrated;
    bool imu_active;
    bool touch_active;
    bool ia_chord_latched;
    uint16_t ia_emp_cd_ms;
    float ia_vel_x;

    uint32_t score;
    uint32_t best_at_start;
    int wave;
    int wave_kills;
    int wave_target_kills;
    int boss_spawned_wave;
    int combo;
    int max_combo;
    int multiplier;          /* 1..4 */
    uint32_t combo_ms;
    bool new_best;
    bool game_over;
    uint16_t game_over_ms;

    uint32_t active_ms;
    uint32_t fire_cd_ms;
    uint32_t spawn_ms;
    uint32_t invuln_ms;
    uint32_t damage_flash_ms;
    uint32_t shake_ms;
    uint32_t emp_flash_ms;
    uint32_t muzzle_flash_ms;
    uint32_t banner_ms;
    uint8_t banner_kind;     /* 0=none, 1=wave, 2=boss, 3=best */

    nr_star_t stars_far[NR_STARS_FAR];
    nr_star_t stars_near[NR_STARS_NEAR];
    nr_bul_t pbul[NR_MAX_PBUL];
    nr_bul_t ebul[NR_MAX_EBUL];
    nr_enem_t enem[NR_MAX_ENEM];
    nr_part_t parts[NR_MAX_PARTS];
    nr_ring_t rings[NR_MAX_RINGS];
    nr_pop_t pops[NR_MAX_POPS];

    uint32_t rng;
} nr_state_t;

_Static_assert(sizeof(nr_state_t) <= MP_APP_STATE_ARENA_BYTES, "nr_state_t exceeds 64 KiB arena");

static inline float nr_absf(float x)
{
    return x < 0.0f ? -x : x;
}

static inline uint32_t nr_rng(nr_state_t *st)
{
    st->rng = st->rng * 1664525u + 1013904223u;
    return st->rng >> 8;
}

static inline float nr_rngf(nr_state_t *st)
{
    return (float)(nr_rng(st) & 0xFFFFu) * (1.0f / 65536.0f);
}

static inline void nr_rot(float cx, float cy, float lx, float ly,
                          float cs, float sn, float *ox, float *oy)
{
    *ox = cx + lx * cs - ly * sn;
    *oy = cy + lx * sn + ly * cs;
}

static void nr_fill_tri_rot(mp_canvas_t *fb, float cx, float cy, float cs, float sn,
                            float x0, float y0, float x1, float y1, float x2, float y2,
                            uint16_t color, uint8_t alpha)
{
    float ax, ay, bx, by, dx, dy;
    nr_rot(cx, cy, x0, y0, cs, sn, &ax, &ay);
    nr_rot(cx, cy, x1, y1, cs, sn, &bx, &by);
    nr_rot(cx, cy, x2, y2, cs, sn, &dx, &dy);
    mp_gfx_fill_tri(fb, ax, ay, bx, by, dx, dy, color, alpha);
}

static void nr_line_rot(mp_canvas_t *fb, float cx, float cy, float cs, float sn,
                        float x0, float y0, float x1, float y1,
                        float thickness, uint16_t color, uint8_t alpha)
{
    float ax, ay, bx, by;
    nr_rot(cx, cy, x0, y0, cs, sn, &ax, &ay);
    nr_rot(cx, cy, x1, y1, cs, sn, &bx, &by);
    mp_gfx_line(fb, ax, ay, bx, by, thickness, color, alpha);
}

static void nr_seed_stars(nr_state_t *st)
{
    /* Stratified 2-layer parallax starfield guarantees dense even coverage on frame 1 */
    for (int i = 0; i < NR_STARS_FAR; i++) {
        int band = i / 4;
        int col = i % 4;
        st->stars_far[i].x = 20.0f + (float)col * 110.0f + nr_rngf(st) * 102.0f;
        st->stars_far[i].y = 74.0f + (float)band * 50.0f + nr_rngf(st) * 46.0f;
        st->stars_far[i].speed = 18.0f + nr_rngf(st) * 14.0f;
        st->stars_far[i].size = (nr_rng(st) % 4u == 0u) ? 2u : 1u;
        st->stars_far[i].bright = (uint8_t)(nr_rng(st) % 3u);
    }
    for (int i = 0; i < NR_STARS_NEAR; i++) {
        int band = i / 4;
        int col = i % 4;
        st->stars_near[i].x = 24.0f + (float)col * 108.0f + nr_rngf(st) * 98.0f;
        st->stars_near[i].y = 82.0f + (float)band * 96.0f + nr_rngf(st) * 88.0f;
        st->stars_near[i].speed = 62.0f + nr_rngf(st) * 28.0f;
        st->stars_near[i].size = 2u;
        st->stars_near[i].bright = (uint8_t)(i % 3);
    }
}

static void nr_spawn_pbul(nr_state_t *st, float x, float y, float angle_rad, float speed, uint8_t style)
{
    for (int i = 0; i < NR_MAX_PBUL; i++) {
        if (!st->pbul[i].active) {
            st->pbul[i].x = x;
            st->pbul[i].y = y;
            st->pbul[i].vx = mp_sinf(angle_rad) * speed;
            st->pbul[i].vy = -mp_cosf(angle_rad) * speed;
            st->pbul[i].angle_rad = angle_rad;
            st->pbul[i].style = style;
            st->pbul[i].active = true;
            return;
        }
    }
}

static void nr_spawn_ebul(nr_state_t *st, float x, float y, float vx, float vy, uint8_t style)
{
    for (int i = 0; i < NR_MAX_EBUL; i++) {
        if (!st->ebul[i].active) {
            st->ebul[i].x = x;
            st->ebul[i].y = y;
            st->ebul[i].vx = vx;
            st->ebul[i].vy = vy;
            st->ebul[i].angle_rad = mp_atan2f(vx, vy);
            st->ebul[i].style = style;
            st->ebul[i].active = true;
            return;
        }
    }
}

static void nr_spawn_part(nr_state_t *st, float x, float y, float vx, float vy,
                          float r, uint16_t life_ms, uint16_t color, uint8_t kind)
{
    int slot = -1;
    uint16_t oldest = 0u;
    for (int i = 0; i < NR_MAX_PARTS; i++) {
        if (!st->parts[i].active) {
            slot = i;
            break;
        }
        if (st->parts[i].age_ms >= oldest) {
            oldest = st->parts[i].age_ms;
            slot = i;
        }
    }
    if (slot < 0) return;
    st->parts[slot] = (nr_part_t){
        .x = x, .y = y, .vx = vx, .vy = vy, .r = r,
        .age_ms = 0u, .life_ms = life_ms, .color = color, .kind = kind, .active = true
    };
}

static void nr_spawn_ring(nr_state_t *st, float x, float y, float r0, float r1,
                          float thick, uint16_t life_ms, uint16_t color, uint8_t style)
{
    int slot = 0;
    uint16_t oldest = 0u;
    for (int i = 0; i < NR_MAX_RINGS; i++) {
        if (!st->rings[i].active) {
            slot = i;
            break;
        }
        if (st->rings[i].age_ms >= oldest) {
            oldest = st->rings[i].age_ms;
            slot = i;
        }
    }
    st->rings[slot] = (nr_ring_t){
        .x = x, .y = y, .r_start = r0, .r_end = r1, .thickness = thick,
        .age_ms = 0u, .life_ms = life_ms, .color = color, .style = style, .active = true
    };
}

static void nr_spawn_pop(nr_state_t *st, float x, float y, uint16_t color, const char *txt)
{
    int slot = 0;
    uint16_t oldest = 0u;
    for (int i = 0; i < NR_MAX_POPS; i++) {
        if (!st->pops[i].active) {
            slot = i;
            break;
        }
        if (st->pops[i].age_ms >= oldest) {
            oldest = st->pops[i].age_ms;
            slot = i;
        }
    }
    nr_pop_t *p = &st->pops[slot];
    p->x = mp_clampf(x, 60.0f, 420.0f);
    p->y = mp_clampf(y, 92.0f, 420.0f);
    p->age_ms = 0u;
    p->life_ms = 620u;
    p->color = color;
    snprintf(p->text, sizeof(p->text), "%s", txt ? txt : "");
    p->active = true;
}

static void nr_spawn_explosion(nr_state_t *st, float x, float y, int intensity)
{
    /* Multi-frame boom core (mirrors Air Battle boom-0 -> boom-1 -> boom-2) */
    float core_r = (intensity >= 3) ? 24.0f : ((intensity == 2) ? 16.0f : 12.0f);
    nr_spawn_part(st, x, y, 0.0f, 0.0f, core_r, 240u, MP_C_WHITE, 2u);

    int count = (intensity >= 3) ? 24 : ((intensity == 2) ? 14 : 9);
    for (int i = 0; i < count; i++) {
        float ang = ((float)i / (float)count) * NR_TWO_PI_F + (nr_rngf(st) - 0.5f) * 0.45f;
        float spd = (intensity >= 3) ? (95.0f + nr_rngf(st) * 185.0f) : (65.0f + nr_rngf(st) * 135.0f);
        uint16_t col = (i % 3 == 0) ? MP_C_WHITE : ((i % 3 == 1) ? NR_C_GOLD : MP_C_ORANGE);
        uint8_t pkind = (i % 2 == 0) ? 1u : 0u;
        float pr = (intensity >= 3) ? (2.2f + nr_rngf(st) * 2.8f) : (1.6f + nr_rngf(st) * 2.2f);
        uint16_t life = (uint16_t)(240u + (nr_rng(st) % 240u));
        nr_spawn_part(st, x, y, mp_cosf(ang) * spd, mp_sinf(ang) * spd, pr, life, col, pkind);
    }

    nr_spawn_ring(st, x, y, 6.0f, (intensity >= 3) ? 88.0f : ((intensity == 2) ? 46.0f : 32.0f),
                  (intensity >= 3) ? 4.0f : 2.5f, (intensity >= 3) ? 420u : 280u,
                  (intensity >= 3) ? NR_C_GOLD : MP_C_ORANGE, 0u);
    if (intensity >= 3) {
        nr_spawn_ring(st, x, y, 12.0f, 124.0f, 3.0f, 520u, MP_C_WHITE, 0u);
    }
}

static bool nr_has_boss(const nr_state_t *st)
{
    for (int i = 0; i < NR_MAX_ENEM; i++) {
        if (st->enem[i].active && st->enem[i].kind == NR_ENEM_BOSS) return true;
    }
    return false;
}

static void nr_init_enemy(nr_state_t *st, nr_enem_t *e, nr_enem_kind_t kind,
                          float x, float y, bool instant_visible)
{
    memset(e, 0, sizeof(*e));
    e->active = true;
    e->kind = (uint8_t)kind;
    e->x = x;
    e->y = y;
    e->entry_ms = instant_visible ? 0u : 260u;

    float wscale = 1.0f + (float)(st->wave - 1) * 0.14f;
    if (wscale > 1.85f) wscale = 1.85f;

    if (kind == NR_ENEM_SCOUT) {
        e->hp = (int16_t)(1 + (st->wave >= 3 ? 1 : 0));
        e->max_hp = e->hp;
        e->vx = (nr_rngf(st) - 0.5f) * 32.0f;
        e->vy = (76.0f + nr_rngf(st) * 36.0f) * wscale;
        e->fire_ms = (uint16_t)(1350u + (nr_rng(st) % 700u));
    } else if (kind == NR_ENEM_INTERCEPTOR) {
        e->hp = (int16_t)(2 + (st->wave >= 2 ? 1 : 0));
        e->max_hp = e->hp;
        float dir = (x < 240.0f) ? 1.0f : -1.0f;
        e->vx = dir * (68.0f + nr_rngf(st) * 34.0f) * wscale;
        e->vy = (64.0f + nr_rngf(st) * 26.0f) * wscale;
        e->turn_every_ms = (uint16_t)(720u + (nr_rng(st) % 360u));
        e->turn_ms = e->turn_every_ms;
        e->fire_ms = (uint16_t)(1050u + (nr_rng(st) % 500u));
    } else if (kind == NR_ENEM_CRUISER) {
        e->hp = (int16_t)(5 + st->wave * 2);
        e->max_hp = e->hp;
        e->amp = 36.0f + nr_rngf(st) * 36.0f;
        e->origin_x = mp_clampf(x, 62.0f + e->amp, 418.0f - e->amp);
        e->x = e->origin_x;
        e->phase = nr_rngf(st) * NR_TWO_PI_F;
        e->omega = 1.45f + nr_rngf(st) * 0.75f;
        e->vy = (36.0f + nr_rngf(st) * 14.0f) * wscale;
        e->fire_ms = (uint16_t)(980u + (nr_rng(st) % 420u));
    } else {
        /* Boss Dreadnought */
        e->hp = (int16_t)(24 + st->wave * 12);
        e->max_hp = e->hp;
        e->x = 240.0f;
        e->y = instant_visible ? 128.0f : 72.0f;
        e->vx = 84.0f + (float)st->wave * 8.0f;
        e->vy = 48.0f;
        e->fire_ms = 850u;
    }
}

static void nr_spawn_opening_formation(nr_state_t *st)
{
    /* Active 3-ship opening V-formation on frame 1 (zero empty black void!) */
    nr_init_enemy(st, &st->enem[0], NR_ENEM_CRUISER, 240.0f, 134.0f, true);
    st->enem[0].origin_x = 240.0f;
    st->enem[0].amp = 46.0f;
    st->enem[0].phase = 0.0f;
    st->enem[0].fire_ms = 1150u;

    nr_init_enemy(st, &st->enem[1], NR_ENEM_INTERCEPTOR, 124.0f, 182.0f, true);
    st->enem[1].vx = 68.0f;
    st->enem[1].bank_rad = -0.18f;
    st->enem[1].fire_ms = 1280u;

    nr_init_enemy(st, &st->enem[2], NR_ENEM_SCOUT, 356.0f, 182.0f, true);
    st->enem[2].vx = -22.0f;
    st->enem[2].fire_ms = 1480u;

    /* Opening live player plasma bolts streaking upward for instant visual read */
    nr_spawn_pbul(st, 234.0f, 294.0f, 0.0f, 540.0f, 0u);
    nr_spawn_pbul(st, 246.0f, 294.0f, 0.0f, 540.0f, 0u);
    nr_spawn_pbul(st, 240.0f, 224.0f, 0.0f, 540.0f, 0u);
}

static void nr_reset(mp_ctx_t *ctx, nr_state_t *st)
{
    memset(st, 0, sizeof(*st));
    st->rng = ((ctx ? ctx->now_ms : 0u) ? (ctx ? ctx->now_ms : 0u) : 0x51A7u) ^ 0xBEEF12u;

    st->px = 240.0f;
    st->py = 376.0f;
    st->tx = 240.0f;
    st->ty = 376.0f;
    st->hp = NR_MAX_HP;
    st->weapon_lvl = 1;
    st->emp_charges = 2;
    st->wave = 1;
    st->wave_target_kills = 8;
    st->multiplier = 1;
    st->best_at_start = (ctx && ctx->store) ? ctx->store->best_neon_rain : 0u;
    st->fire_cd_ms = 140u;
    st->spawn_ms = 920u;
    st->muzzle_flash_ms = 65u;

    if (ctx && ctx->sensors && ctx->sensors->imu_valid) {
        st->imu_neutral_roll = ctx->sensors->roll_deg;
        st->imu_filt_roll = ctx->sensors->roll_deg;
        st->imu_calibrated = true;
    }

    nr_seed_stars(st);
    nr_spawn_opening_formation(st);
}

static void nr_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)tab;
    nr_reset(ctx, (nr_state_t *)state);
}

static void nr_exit(mp_ctx_t *ctx, void *state)
{
    nr_state_t *st = (nr_state_t *)state;
    if (st) st->touch_active = false;
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
    if (ctx && ctx->store && st && st->score > ctx->store->best_neon_rain) {
        ctx->store->best_neon_rain = st->score;
        if (ctx->request_save) ctx->request_save(ctx);
    }
}

static void nr_award_kill(mp_ctx_t *ctx, nr_state_t *st, nr_enem_t *e)
{
    bool was_boss = (e->kind == NR_ENEM_BOSS);
    float ex = e->x, ey = e->y;
    uint8_t kind = e->kind;
    e->active = false;

    st->combo = (st->combo_ms > 0u) ? (st->combo + 1) : 1;
    st->combo_ms = 2200u;
    st->multiplier = 1 + (st->combo / 4);
    if (st->multiplier > 4) st->multiplier = 4;
    if (st->combo > st->max_combo) st->max_combo = st->combo;

    uint32_t base = 20u;
    if (kind == NR_ENEM_INTERCEPTOR) base = 35u;
    else if (kind == NR_ENEM_CRUISER) base = 60u;
    else if (was_boss) base = 300u;

    uint32_t pts = base * (uint32_t)st->multiplier;
    st->score += pts;

    if (ctx && ctx->store && st->score > ctx->store->best_neon_rain) {
        ctx->store->best_neon_rain = st->score;
        if (ctx->request_save) ctx->request_save(ctx);
        if (!st->new_best && st->best_at_start > 0u) {
            st->new_best = true;
            st->banner_kind = 3u;
            st->banner_ms = 1200u;
        }
    }

    char ptxt[16];
    snprintf(ptxt, sizeof(ptxt), "+%u", (unsigned)pts);
    nr_spawn_pop(st, ex, ey - 6.0f, was_boss ? MP_C_WHITE : NR_C_GOLD, ptxt);

    if (st->combo == 3 || st->combo == 5 || (st->combo >= 8 && (st->combo % 4 == 0))) {
        char ctxt[16];
        snprintf(ctxt, sizeof(ctxt), "COMBO ×%d", st->multiplier);
        nr_spawn_pop(st, ex, ey - 24.0f, MP_C_ORANGE, ctxt);
        nr_spawn_ring(st, ex, ey, 10.0f, 56.0f, 2.5f, 340u, MP_C_WARN, 0u);
    }

    int intensity = was_boss ? 3 : ((kind == NR_ENEM_CRUISER) ? 2 : 1);
    nr_spawn_explosion(st, ex, ey, intensity);

    /* Recharge EMP progress on regular kills */
    if (!was_boss) {
        st->wave_kills++;
        st->emp_kill_prog++;
        if (st->emp_kill_prog >= NR_EMP_KILLS_REQ) {
            st->emp_kill_prog = 0;
            if (st->emp_charges < NR_MAX_EMP) {
                st->emp_charges++;
                nr_spawn_pop(st, st->px, st->py - 28.0f, NR_C_CYAN, "+1 EMP");
            }
        }
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_POP);
        if (ctx && ctx->haptic) ctx->haptic(ctx, (kind == NR_ENEM_CRUISER) ? MP_HAPTIC_CLICK : MP_HAPTIC_TICK);
    } else {
        /* Boss defeated: clear bullets, level up weapon & wave, reward EMP + HP */
        for (int b = 0; b < NR_MAX_EBUL; b++) {
            if (st->ebul[b].active) {
                nr_spawn_part(st, st->ebul[b].x, st->ebul[b].y, 0.0f, -24.0f, 2.0f, 220u, NR_C_GOLD, 0u);
                st->ebul[b].active = false;
            }
        }
        st->wave++;
        st->wave_kills = 0;
        st->wave_target_kills = 6 + st->wave * 2;
        if (st->weapon_lvl < 3) {
            st->weapon_lvl++;
            char utxt[24];
            snprintf(utxt, sizeof(utxt), "LV%d POWER", st->weapon_lvl);
            nr_spawn_pop(st, st->px, st->py - 32.0f, MP_C_WHITE, utxt);
        }
        if (st->hp < NR_MAX_HP) st->hp++;
        if (st->emp_charges < NR_MAX_EMP) st->emp_charges++;
        st->shake_ms = 280u;
        st->banner_kind = 1u;
        st->banner_ms = 1250u;
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    }
}

static void nr_trigger_emp(mp_ctx_t *ctx, nr_state_t *st)
{
    if (st->game_over) return;
    if (st->emp_charges <= 0) {
        nr_spawn_pop(st, st->px, st->py - 26.0f, MP_C_TEXT_SEC, "EMP 0");
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    st->emp_charges--;
    st->emp_flash_ms = 170u;
    st->shake_ms = 190u;
    if (st->invuln_ms < 650u) st->invuln_ms = 650u;

    /* Dual expanding EMP shockwave rings */
    nr_spawn_ring(st, st->px, st->py, 16.0f, 430.0f, 5.5f, 520u, NR_C_CYAN, 1u);
    nr_spawn_ring(st, st->px, st->py, 8.0f, 360.0f, 3.0f, 460u, MP_C_WARN, 0u);
    nr_spawn_pop(st, st->px, st->py - 34.0f, NR_C_CYAN, (ctx && ctx->lang_en) ? "EMP WAVE!" : "EMP 清屏!");

    /* Vaporize all enemy bullets into golden sparks */
    uint32_t bonus = 0u;
    for (int i = 0; i < NR_MAX_EBUL; i++) {
        if (st->ebul[i].active) {
            nr_spawn_part(st, st->ebul[i].x, st->ebul[i].y,
                          (nr_rngf(st) - 0.5f) * 60.0f, (nr_rngf(st) - 0.5f) * 60.0f,
                          2.2f, 240u, NR_C_CYAN, 0u);
            st->ebul[i].active = false;
            bonus += 5u;
        }
    }
    if (bonus > 0u) {
        st->score += bonus;
        if (ctx && ctx->store && st->score > ctx->store->best_neon_rain) {
            ctx->store->best_neon_rain = st->score;
            if (ctx->request_save) ctx->request_save(ctx);
        }
    }

    /* Deal heavy EMP shock damage to all enemies in arena */
    for (int e = 0; e < NR_MAX_ENEM; e++) {
        if (!st->enem[e].active) continue;
        st->enem[e].hit_flash_ms = 120u;
        st->enem[e].hp = (int16_t)(st->enem[e].hp - 4);
        if (st->enem[e].hp <= 0) {
            nr_award_kill(ctx, st, &st->enem[e]);
        }
    }

    if (ctx && ctx->audio) mp_audio_note(ctx->audio, MP_WAVE_SINE, 860.0f, 160.0f, 260u, 0.45f);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
}

static void nr_damage_player(mp_ctx_t *ctx, nr_state_t *st)
{
    if (st->invuln_ms > 0u || st->game_over) return;
    st->hp--;
    st->invuln_ms = 1250u;
    st->damage_flash_ms = 220u;
    st->shake_ms = 160u;
    st->combo = 0;
    st->combo_ms = 0u;
    st->multiplier = 1;
    nr_spawn_explosion(st, st->px, st->py, 1);
    if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    if (st->hp <= 0) {
        st->hp = 0;
        st->game_over = true;
        st->game_over_ms = 0u;
        st->touch_active = false;
        nr_spawn_explosion(st, st->px, st->py, 3);
    }
}

static void nr_fire_player(nr_state_t *st)
{
    float base_rad = st->aim_deg * NR_DEG2RAD_F;
    float cs = mp_cosf(base_rad);
    float sn = mp_sinf(base_rad);
    uint8_t style = (st->multiplier >= 4) ? 2u : 0u;
    float spd = (st->multiplier >= 4) ? 590.0f : 540.0f;

    /* Twin synchronized nose bolts (or central triple/quad stream on higher weapon levels) */
    float ox1, oy1, ox2, oy2;
    nr_rot(st->px, st->py, -6.5f, -16.0f, cs, sn, &ox1, &oy1);
    nr_rot(st->px, st->py,  6.5f, -16.0f, cs, sn, &ox2, &oy2);
    nr_spawn_pbul(st, ox1, oy1, base_rad, spd, style);
    nr_spawn_pbul(st, ox2, oy2, base_rad, spd, style);

    if (st->weapon_lvl >= 2) {
        float lx, ly, rx, ry;
        nr_rot(st->px, st->py, -15.0f, -6.0f, cs, sn, &lx, &ly);
        nr_rot(st->px, st->py,  15.0f, -6.0f, cs, sn, &rx, &ry);
        nr_spawn_pbul(st, lx, ly, base_rad - 0.16f, spd * 0.96f, 1u);
        nr_spawn_pbul(st, rx, ry, base_rad + 0.16f, spd * 0.96f, 1u);
    }
    if (st->weapon_lvl >= 3) {
        float ox, oy;
        nr_rot(st->px, st->py, 0.0f, -22.0f, cs, sn, &ox, &oy);
        nr_spawn_pbul(st, ox, oy, base_rad, spd * 1.06f, 2u);
    }
    st->muzzle_flash_ms = 48u;
}

static void nr_fire_enemy(nr_state_t *st, nr_enem_t *e)
{
    float dx = st->px - e->x;
    float dy = st->py - e->y;
    float dist = mp_sqrtf(dx * dx + dy * dy);
    if (dist < 1.0f) dist = 1.0f;

    if (e->kind == NR_ENEM_BOSS) {
        uint8_t pat = e->pattern_idx % 3u;
        e->pattern_idx++;
        if (pat == 0u) {
            /* Radial bullet ring */
            int n = (st->wave >= 3) ? 10 : 8;
            float twist = (float)(e->pattern_idx) * 0.28f;
            float spd = 148.0f + (float)st->wave * 8.0f;
            if (spd > 210.0f) spd = 210.0f;
            for (int k = 0; k < n; k++) {
                float a = ((float)k / (float)n) * NR_TWO_PI_F + twist;
                nr_spawn_ebul(st, e->x, e->y + 4.0f, mp_cosf(a) * spd, mp_sinf(a) * spd, 1u);
            }
            e->fire_ms = 1050u;
        } else if (pat == 1u) {
            /* 5-shot aimed fan spread */
            float aim = mp_atan2f(dx, dy > 8.0f ? dy : 8.0f);
            float spd = 178.0f + (float)st->wave * 8.0f;
            if (spd > 235.0f) spd = 235.0f;
            for (int k = -2; k <= 2; k++) {
                float a = aim + (float)k * 0.16f;
                nr_spawn_ebul(st, e->x, e->y + 18.0f, mp_sinf(a) * spd, mp_cosf(a) * spd, 2u);
            }
            e->fire_ms = 980u;
        } else {
            /* Dual flanking turret pod bursts */
            float spd = 188.0f + (float)st->wave * 6.0f;
            if (spd > 240.0f) spd = 240.0f;
            for (int side = -1; side <= 1; side += 2) {
                float tx = e->x + (float)side * 28.0f;
                float ty = e->y + 18.0f;
                float ldx = st->px - tx;
                float ldy = st->py - ty;
                float ld = mp_sqrtf(ldx * ldx + ldy * ldy);
                if (ld < 1.0f) ld = 1.0f;
                nr_spawn_ebul(st, tx, ty, (ldx / ld) * spd, (ldy / ld) * spd, 0u);
                nr_spawn_ebul(st, tx, ty, (ldx / ld) * (spd * 0.78f), (ldy / ld) * (spd * 0.78f), 1u);
            }
            e->fire_ms = 920u;
        }
        return;
    }

    /* Regular enemies require a fair safe vertical gap above player */
    if (e->y < 96.0f || e->y + 68.0f >= st->py) {
        e->fire_ms = 380u;
        return;
    }

    if (e->kind == NR_ENEM_CRUISER) {
        float aim = mp_clampf(mp_atan2f(dx, dy > 16.0f ? dy : 16.0f), -0.52f, 0.52f);
        float spd = 172.0f + (float)st->wave * 10.0f;
        if (spd > 245.0f) spd = 245.0f;
        int volley = (st->wave >= 3) ? 3 : 2;
        if (volley == 2) {
            nr_spawn_ebul(st, e->x - 13.0f, e->y + 18.0f, mp_sinf(aim - 0.11f) * spd, mp_cosf(aim - 0.11f) * spd, 0u);
            nr_spawn_ebul(st, e->x + 13.0f, e->y + 18.0f, mp_sinf(aim + 0.11f) * spd, mp_cosf(aim + 0.11f) * spd, 0u);
        } else {
            for (int k = -1; k <= 1; k++) {
                float a = aim + (float)k * 0.16f;
                nr_spawn_ebul(st, e->x, e->y + 18.0f, mp_sinf(a) * spd, mp_cosf(a) * spd, 0u);
            }
        }
        e->fire_ms = (uint16_t)((st->wave >= 3) ? 1050u : 1280u);
    } else if (e->kind == NR_ENEM_INTERCEPTOR) {
        float aim = mp_clampf(mp_atan2f(dx, dy > 16.0f ? dy : 16.0f), -0.48f, 0.48f);
        float spd = 185.0f + (float)st->wave * 8.0f;
        if (spd > 250.0f) spd = 250.0f;
        nr_spawn_ebul(st, e->x, e->y + 16.0f, mp_sinf(aim) * spd, mp_cosf(aim) * spd, 0u);
        e->fire_ms = 1380u;
    } else {
        /* Scout dart shoots occasionally from wave 2+ */
        if (st->wave >= 2) {
            float spd = 175.0f + (float)st->wave * 6.0f;
            nr_spawn_ebul(st, e->x, e->y + 16.0f, (dx / dist) * spd, (dy / dist) * spd, 0u);
        }
        e->fire_ms = 1650u;
    }
}

static void nr_tick_fx(nr_state_t *st, uint32_t dt_ms, float dt)
{
    /* Parallax stars keep drifting softly even on game over for alive backdrop */
    float star_mul = st->game_over ? 0.35f : (st->multiplier >= 4 ? 1.35f : 1.0f);
    for (int i = 0; i < NR_STARS_FAR; i++) {
        st->stars_far[i].y += st->stars_far[i].speed * star_mul * dt;
        if (st->stars_far[i].y > 474.0f) {
            st->stars_far[i].y = 70.0f;
            st->stars_far[i].x = 20.0f + nr_rngf(st) * 440.0f;
        }
    }
    for (int i = 0; i < NR_STARS_NEAR; i++) {
        st->stars_near[i].y += st->stars_near[i].speed * star_mul * dt;
        if (st->stars_near[i].y > 476.0f) {
            st->stars_near[i].y = 70.0f;
            st->stars_near[i].x = 22.0f + nr_rngf(st) * 436.0f;
        }
    }

    /* Particles */
    for (int i = 0; i < NR_MAX_PARTS; i++) {
        nr_part_t *p = &st->parts[i];
        if (!p->active) continue;
        p->age_ms = (uint16_t)(p->age_ms + dt_ms);
        if (p->age_ms >= p->life_ms) {
            p->active = false;
            continue;
        }
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->vx *= (1.0f - 2.2f * dt);
        p->vy *= (1.0f - 2.2f * dt);
    }

    /* Expanding burst & EMP rings */
    for (int i = 0; i < NR_MAX_RINGS; i++) {
        nr_ring_t *r = &st->rings[i];
        if (!r->active) continue;
        r->age_ms = (uint16_t)(r->age_ms + dt_ms);
        if (r->age_ms >= r->life_ms) r->active = false;
    }

    /* Floating score / combo popups */
    for (int i = 0; i < NR_MAX_POPS; i++) {
        nr_pop_t *p = &st->pops[i];
        if (!p->active) continue;
        p->age_ms = (uint16_t)(p->age_ms + dt_ms);
        if (p->age_ms >= p->life_ms) {
            p->active = false;
            continue;
        }
        p->y -= 34.0f * dt;
    }

    if (st->shake_ms > 0u) st->shake_ms = (dt_ms >= st->shake_ms) ? 0u : (st->shake_ms - dt_ms);
    if (st->emp_flash_ms > 0u) st->emp_flash_ms = (dt_ms >= st->emp_flash_ms) ? 0u : (st->emp_flash_ms - dt_ms);
    if (st->damage_flash_ms > 0u) st->damage_flash_ms = (dt_ms >= st->damage_flash_ms) ? 0u : (st->damage_flash_ms - dt_ms);
    if (st->muzzle_flash_ms > 0u) st->muzzle_flash_ms = (dt_ms >= st->muzzle_flash_ms) ? 0u : (st->muzzle_flash_ms - dt_ms);
    if (st->banner_ms > 0u) st->banner_ms = (dt_ms >= st->banner_ms) ? 0u : (st->banner_ms - dt_ms);
}

static void nr_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    nr_state_t *st = (nr_state_t *)state;
    if (!st || dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;
    float dt = (float)dt_ms * 0.001f;

    nr_tick_fx(st, dt_ms, dt);
    if (st->game_over) {
        if (st->game_over_ms < 60000u) {
            uint32_t next_go = (uint32_t)st->game_over_ms + dt_ms;
            st->game_over_ms = (next_go > 60000u) ? 60000u : (uint16_t)next_go;
        }
        return;
    }

    st->active_ms += dt_ms;
    if (st->invuln_ms > 0u) st->invuln_ms = (dt_ms >= st->invuln_ms) ? 0u : (st->invuln_ms - dt_ms);
    if (st->combo_ms > 0u) {
        if (dt_ms >= st->combo_ms) {
            st->combo_ms = 0u;
            st->combo = 0;
            st->multiplier = 1;
        } else {
            st->combo_ms -= dt_ms;
        }
    }

    if (st->ia_emp_cd_ms > 0u) {
        st->ia_emp_cd_ms = (dt_ms >= st->ia_emp_cd_ms) ? 0u : (uint16_t)(st->ia_emp_cd_ms - dt_ms);
    }

    /* Optional Joystick & Interaction key steering + L+R Smart Bomb EMP */
    if (!st->touch_active && ctx && ctx->sensors && ctx->sensors->joystick_ready) {
        int jx = (int)ctx->sensors->joy_x;
        int jy = (int)ctx->sensors->joy_y;
        if (jx > 8 || jx < -8 || jy > 8 || jy < -8) {
            st->tx = mp_clampf(st->tx + (float)jx * 3.1f * dt, NR_PLAY_MIN_X, NR_PLAY_MAX_X);
            st->ty = mp_clampf(st->ty + (float)jy * 3.1f * dt, NR_PLAY_MIN_Y, NR_PLAY_MAX_Y);
        }
    }
    if (ctx && ctx->sensors && ctx->sensors->interact_ready) {
        bool kl = ctx->sensors->interact_key_l;
        bool kr = ctx->sensors->interact_key_r;
        if (kl && kr) {
            st->ia_vel_x = 0.0f;
            if (!st->ia_chord_latched && st->ia_emp_cd_ms == 0u) {
                st->ia_chord_latched = true;
                st->ia_emp_cd_ms = 650u;
                nr_trigger_emp(ctx, st);
            }
        } else {
            if (!kl && !kr) st->ia_chord_latched = false;
            float dir = (!st->ia_chord_latched) ? ((kr ? 1.0f : 0.0f) - (kl ? 1.0f : 0.0f)) : 0.0f;
            float target_v = dir * 305.0f;
            st->ia_vel_x += (target_v - st->ia_vel_x) * mp_clampf(18.0f * dt, 0.0f, 1.0f);
            if (!st->touch_active && nr_absf(st->ia_vel_x) > 4.0f) {
                st->tx = mp_clampf(st->tx + st->ia_vel_x * dt, NR_PLAY_MIN_X, NR_PLAY_MAX_X);
            }
        }
    } else {
        st->ia_chord_latched = false;
        st->ia_vel_x = 0.0f;
    }

    /* Optional IMU tilt aiming (matching Air Battle game.js deadzone & smooth filter) */
    if (ctx && ctx->sensors && ctx->sensors->imu_valid) {
        float roll = ctx->sensors->roll_deg;
        if (!st->imu_calibrated) {
            st->imu_neutral_roll = roll;
            st->imu_filt_roll = roll;
            st->imu_calibrated = true;
        } else {
            st->imu_filt_roll += 0.22f * (roll - st->imu_filt_roll);
        }
        float delta = mp_clampf(st->imu_filt_roll - st->imu_neutral_roll, -24.0f, 24.0f);
        float mag = nr_absf(delta);
        if (mag > 3.5f) {
            float norm = (mag - 3.5f) / 20.5f;
            float sgn = (delta >= 0.0f) ? 1.0f : -1.0f;
            st->aim_deg = sgn * norm * norm * 26.0f;
            st->imu_active = true;
            /* Gentle tilt-assisted lateral glide when not actively finger-dragging */
            if (!st->touch_active && mag > 7.0f) {
                st->tx = mp_clampf(st->tx + sgn * (mag - 7.0f) * 10.5f * dt, NR_PLAY_MIN_X, NR_PLAY_MAX_X);
            }
        } else {
            st->aim_deg *= (1.0f - 8.0f * dt);
            if (nr_absf(st->aim_deg) < 0.25f) st->aim_deg = 0.0f;
            st->imu_active = false;
        }
    } else {
        st->aim_deg = 0.0f;
        st->imu_active = false;
    }

    /* Smooth responsive ship tracking toward target + visual banking */
    float prev_px = st->px;
    float mdx = st->tx - st->px;
    float mdy = st->ty - st->py;
    float mdist = mp_sqrtf(mdx * mdx + mdy * mdy);
    float max_step = 980.0f * dt;
    if (mdist <= max_step || mdist < 0.5f) {
        st->px = st->tx;
        st->py = st->ty;
    } else {
        float r = max_step / mdist;
        st->px += mdx * r;
        st->py += mdy * r;
    }
    float vx_inst = (st->px - prev_px) / dt;
    float target_bank = mp_clampf(vx_inst * 0.00045f + st->aim_deg * 0.005f, -0.22f, 0.22f);
    st->bank_rad += (target_bank - st->bank_rad) * mp_clampf(12.0f * dt, 0.0f, 1.0f);

    /* Auto-fire player bolts */
    if (st->fire_cd_ms <= dt_ms) {
        uint32_t base_cd = (st->weapon_lvl >= 3) ? 148u : 178u;
        if (st->multiplier >= 4) base_cd = (base_cd * 82u) / 100u;
        st->fire_cd_ms = base_cd;
        nr_fire_player(st);
    } else {
        st->fire_cd_ms -= dt_ms;
    }

    /* Spawn Boss or enemy waves */
    bool boss_live = nr_has_boss(st);
    if (!boss_live && st->wave_kills >= st->wave_target_kills && st->boss_spawned_wave < st->wave) {
        for (int i = 0; i < NR_MAX_ENEM; i++) {
            if (!st->enem[i].active) {
                nr_init_enemy(st, &st->enem[i], NR_ENEM_BOSS, 240.0f, 72.0f, false);
                st->boss_spawned_wave = st->wave;
                st->banner_kind = 2u;
                st->banner_ms = 1150u;
                if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_ALERT);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                boss_live = true;
                break;
            }
        }
    }

    if (st->spawn_ms <= dt_ms) {
        int active_cnt = 0;
        int cruiser_cnt = 0;
        for (int i = 0; i < NR_MAX_ENEM; i++) {
            if (st->enem[i].active) {
                active_cnt++;
                if (st->enem[i].kind == NR_ENEM_CRUISER) cruiser_cnt++;
            }
        }
        int cap = boss_live ? 3 : mp_clampi(4 + st->wave, 4, 8);
        uint32_t next_cd = (uint32_t)mp_clampi(1020 - st->wave * 85, 560, 1020);
        if (boss_live) next_cd += 650u;
        st->spawn_ms = next_cd;

        if (active_cnt < cap) {
            for (int i = 0; i < NR_MAX_ENEM; i++) {
                if (st->enem[i].active) continue;
                uint32_t r = nr_rng(st) % 100u;
                nr_enem_kind_t kind = NR_ENEM_SCOUT;
                if (!boss_live && cruiser_cnt < 2 && r < (uint32_t)(18 + st->wave * 4)) {
                    kind = NR_ENEM_CRUISER;
                } else if (r < 62u) {
                    kind = NR_ENEM_INTERCEPTOR;
                }
                float sx = 54.0f + nr_rngf(st) * 372.0f;
                /* Avoid stacking directly on top of another freshly spawned enemy */
                for (int tries = 0; tries < 4; tries++) {
                    bool crowded = false;
                    for (int j = 0; j < NR_MAX_ENEM; j++) {
                        if (st->enem[j].active && st->enem[j].y < 145.0f &&
                            nr_absf(sx - st->enem[j].x) < 62.0f) {
                            crowded = true;
                            break;
                        }
                    }
                    if (!crowded) break;
                    sx = 54.0f + nr_rngf(st) * 372.0f;
                }
                nr_init_enemy(st, &st->enem[i], kind, sx, 74.0f, false);
                break;
            }
        }
    } else {
        st->spawn_ms -= dt_ms;
    }

    /* Update player bullets & resolve enemy hits */
    for (int i = 0; i < NR_MAX_PBUL; i++) {
        nr_bul_t *b = &st->pbul[i];
        if (!b->active) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        if (b->y < 62.0f || b->x < -12.0f || b->x > 492.0f) {
            b->active = false;
            continue;
        }
        for (int e = 0; e < NR_MAX_ENEM; e++) {
            nr_enem_t *en = &st->enem[e];
            if (!en->active || en->entry_ms > 120u) continue;
            float rx = (en->kind == NR_ENEM_BOSS) ? 44.0f : ((en->kind == NR_ENEM_CRUISER) ? 26.0f : 20.0f);
            float ry = (en->kind == NR_ENEM_BOSS) ? 28.0f : ((en->kind == NR_ENEM_CRUISER) ? 22.0f : 19.0f);
            if (nr_absf(b->x - en->x) <= rx && nr_absf(b->y - en->y) <= ry) {
                b->active = false;
                en->hp--;
                en->hit_flash_ms = 90u;
                nr_spawn_part(st, b->x, b->y, (nr_rngf(st) - 0.5f) * 90.0f, 35.0f + nr_rngf(st) * 45.0f,
                              1.8f, 150u, NR_C_GOLD, 0u);
                if (en->hp <= 0) {
                    nr_award_kill(ctx, st, en);
                }
                break;
            }
        }
    }

    /* Update enemies, movement patterns, firing & player body collision */
    for (int e = 0; e < NR_MAX_ENEM; e++) {
        nr_enem_t *en = &st->enem[e];
        if (!en->active) continue;

        if (en->hit_flash_ms > 0u) {
            en->hit_flash_ms = (dt_ms >= en->hit_flash_ms) ? 0u : (uint16_t)(en->hit_flash_ms - dt_ms);
        }
        if (en->entry_ms > 0u) {
            en->entry_ms = (dt_ms >= en->entry_ms) ? 0u : (uint16_t)(en->entry_ms - dt_ms);
        }

        if (en->kind == NR_ENEM_BOSS) {
            if (en->y < 130.0f) {
                en->y += en->vy * dt;
                if (en->y > 130.0f) en->y = 130.0f;
            } else {
                en->x += en->vx * dt;
                if (en->x < 84.0f) { en->x = 84.0f; en->vx = nr_absf(en->vx); }
                if (en->x > 396.0f) { en->x = 396.0f; en->vx = -nr_absf(en->vx); }
            }
        } else if (en->kind == NR_ENEM_CRUISER) {
            en->phase += en->omega * dt;
            en->vx = en->amp * mp_cosf(en->phase) * en->omega;
            en->x = mp_clampf(en->origin_x + en->amp * mp_sinf(en->phase), 54.0f, 426.0f);
            en->y += en->vy * dt;
            en->bank_rad = mp_clampf(-en->vx * 0.0014f, -0.18f, 0.18f);
        } else if (en->kind == NR_ENEM_INTERCEPTOR) {
            if (en->turn_ms <= dt_ms) {
                en->vx = -en->vx;
                en->turn_ms = en->turn_every_ms;
            } else {
                en->turn_ms = (uint16_t)(en->turn_ms - dt_ms);
            }
            en->x += en->vx * dt;
            en->y += en->vy * dt;
            if (en->x < 44.0f) { en->x = 44.0f; en->vx = nr_absf(en->vx); }
            if (en->x > 436.0f) { en->x = 436.0f; en->vx = -nr_absf(en->vx); }
            en->bank_rad = mp_clampf(-en->vx * 0.0022f, -0.26f, 0.26f);
        } else {
            /* Scout dart */
            en->x += en->vx * dt;
            en->y += en->vy * dt;
            if (en->x < 38.0f || en->x > 442.0f) en->vx = -en->vx;
            en->bank_rad = mp_clampf(-en->vx * 0.0020f, -0.18f, 0.18f);
        }

        if (en->y > 498.0f) {
            en->active = false;
            continue;
        }

        if (en->entry_ms == 0u) {
            if (en->fire_ms <= dt_ms) {
                nr_fire_enemy(st, en);
            } else {
                en->fire_ms = (uint16_t)(en->fire_ms - dt_ms);
            }
        }

        /* Player collision check (compact fair inner hitbox) */
        if (st->invuln_ms == 0u && en->entry_ms == 0u) {
            float hr = (en->kind == NR_ENEM_BOSS) ? 38.0f : ((en->kind == NR_ENEM_CRUISER) ? 24.0f : 18.0f);
            float dx = en->x - st->px;
            float dy = en->y - st->py;
            if (dx * dx + dy * dy <= (hr + 8.0f) * (hr + 8.0f)) {
                if (en->kind != NR_ENEM_BOSS) {
                    nr_spawn_explosion(st, en->x, en->y, 1);
                    en->active = false;
                }
                nr_damage_player(ctx, st);
                if (st->game_over) return;
            }
        }
    }

    /* Enemy bullets vs tight bullet-hell player hitbox (9px radius) */
    for (int i = 0; i < NR_MAX_EBUL; i++) {
        nr_bul_t *b = &st->ebul[i];
        if (!b->active) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        if (b->x < -12.0f || b->x > 492.0f || b->y < 58.0f || b->y > 492.0f) {
            b->active = false;
            continue;
        }
        if (st->invuln_ms == 0u) {
            float dx = b->x - st->px;
            float dy = b->y - st->py;
            if (dx * dx + dy * dy <= 10.5f * 10.5f) {
                b->active = false;
                nr_damage_player(ctx, st);
                if (st->game_over) return;
            }
        }
    }
}

static const mp_box_t k_replay = {96, 304, 288, 70};

static void nr_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    nr_state_t *st = (nr_state_t *)state;
    if (!st || !ev) return;

    if (st->game_over) {
        if ((ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) &&
            ev->x < 76 && ev->y < 68) {
            if (ctx && ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (st->game_over_ms < 420u) return;
        bool hit_cta = (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) &&
                       mp_box_hit(k_replay, ev->x, ev->y);
        if (hit_cta || ev->type == MP_INP_BOOT_CLICK ||
            ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
            nr_reset(ctx, st);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        return;
    }

    if (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) {
        if (ev->x < 76 && ev->y < 68) {
            if (ctx && ctx->pause_app) ctx->pause_app(ctx);
            else if (ctx && ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 152, 36, 86, 30)) {
            nr_trigger_emp(ctx, st);
            return;
        }
    }

    if (ev->type == MP_INP_DOWN || ev->type == MP_INP_MOVE) {
        if (ev->y >= 68 || st->touch_active) {
            st->touch_active = true;
            /* 48px vertical offset so finger never occludes fighter jet */
            st->tx = mp_clampf((float)ev->x, NR_PLAY_MIN_X, NR_PLAY_MAX_X);
            st->ty = mp_clampf((float)(ev->y - 48), NR_PLAY_MIN_Y, NR_PLAY_MAX_Y);
        }
        return;
    }

    if (ev->type == MP_INP_UP) {
        st->touch_active = false;
        return;
    }

    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        if (ctx && ctx->sensors && ctx->sensors->interact_key_l && ctx->sensors->interact_key_r) {
            /* L+R chord triggers EMP Smart Bomb cleanly in nr_tick */
            return;
        }
        if (st->touch_active) return;
        float step = (ev->type == MP_INP_INTERACT_RIGHT) ? 16.0f : -16.0f;
        st->tx = mp_clampf(st->tx + step, NR_PLAY_MIN_X, NR_PLAY_MAX_X);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK || ev->type == MP_INP_IMU_SHAKE) {
        nr_trigger_emp(ctx, st);
    }
}

/* --- Sculpted Rendering Primitives --- */

static void nr_draw_telemetry_rails(mp_canvas_t *fb, const nr_state_t *st, uint32_t now_ms)
{
    bool hit = (st->damage_flash_ms > 0u);
    bool hot = (st->combo >= 2 || st->banner_ms > 0u);
    int climb = hot ? (((int)((now_ms / 160u) % 3u) - 1) * 4) : 0;

    static const int k_mod_y[3] = {104, 218, 338};
    static const int k_mod_h[3] = {50, 72, 54};

    for (int side = 0; side < 2; side++) {
        int x = (side == 0) ? 14 : 464;
        int tick_x = (side == 0) ? 14 : 458;
        int node_x = (side == 0) ? 13 : 462;
        for (int m = 0; m < 3; m++) {
            int my = k_mod_y[m] + (m == 1 ? climb : 0);
            int mh = k_mod_h[m];
            uint16_t rail_c = MP_C_GRAY5;
            uint16_t node_c = MP_C_ORANGE;
            uint8_t rail_a = 175u;

            if (st->game_over) {
                rail_c = MP_C_CARD;
                node_c = MP_C_GRAY5;
            } else if (hit) {
                if (m == 1) {
                    rail_c = NR_C_RED;
                    node_c = NR_C_RED;
                    rail_a = 255u;
                } else {
                    rail_a = 55u;
                }
            } else if (hot && m == 1) {
                rail_c = MP_C_ORANGE;
                node_c = MP_C_WARN;
                rail_a = 240u;
            }

            if (hit && m == 1) {
                for (int dy = 0; dy < mh; dy += 8) {
                    mp_gfx_fill_rect_a(fb, x, my + dy, 2, 4, rail_c, rail_a);
                }
            } else {
                mp_gfx_fill_rect_a(fb, x, my, 2, mh, rail_c, rail_a);
            }
            mp_gfx_hline(fb, tick_x, my, 7, rail_c, rail_a);
            mp_gfx_hline(fb, tick_x, my + mh - 1, 7, rail_c, rail_a);
            mp_gfx_fill_rect(fb, node_x, my + mh / 2 - 2, 5, 5, node_c);
        }
    }
}

static void nr_draw_stars(mp_canvas_t *fb, const nr_state_t *st, float sx, float sy)
{
    for (int i = 0; i < NR_STARS_FAR; i++) {
        int x = (int)(st->stars_far[i].x + sx * 0.35f);
        int y = (int)(st->stars_far[i].y + sy * 0.35f);
        uint16_t col = (st->stars_far[i].bright == 2u) ? MP_C_GRAY4 : NR_C_STAR_DIM;
        int sz = (int)st->stars_far[i].size;
        mp_gfx_fill_rect(fb, x, y, sz, sz, col);
    }
    for (int i = 0; i < NR_STARS_NEAR; i++) {
        int x = (int)(st->stars_near[i].x + sx * 0.7f);
        int y = (int)(st->stars_near[i].y + sy * 0.7f);
        uint16_t col = (st->stars_near[i].bright == 0u) ? MP_C_WHITE : NR_C_STAR_WARM;
        mp_gfx_fill_rect(fb, x, y, 2, 2, col);
        if (st->stars_near[i].bright == 0u) {
            /* Crisp star cross glint on brightest near stars */
            mp_gfx_pixel(fb, x - 1, y, MP_C_GRAY4, 180u);
            mp_gfx_pixel(fb, x + 2, y, MP_C_GRAY4, 180u);
            mp_gfx_pixel(fb, x, y - 1, MP_C_GRAY4, 180u);
            mp_gfx_pixel(fb, x, y + 2, MP_C_GRAY4, 180u);
        }
    }
}

static void nr_draw_telegraph(mp_canvas_t *fb, float x, float y, uint32_t now_ms)
{
    uint8_t a = (uint8_t)(145u + (((now_ms / 60u) & 1u) ? 105u : 0u));
    int ix = (int)x;
    int iy = (int)y;
    /* Air Battle yellow lock-on brackets [ | ] */
    mp_gfx_vline(fb, ix - 9, iy - 4, 8, MP_C_WARN, a);
    mp_gfx_hline(fb, ix - 9, iy + 3, 5, MP_C_WARN, a);
    mp_gfx_vline(fb, ix + 8, iy - 4, 8, MP_C_WARN, a);
    mp_gfx_hline(fb, ix + 4, iy + 3, 5, MP_C_WARN, a);
    mp_gfx_fill_rect_a(fb, ix - 1, iy - 3, 2, 6, MP_C_WHITE, a);
}

static void nr_draw_enemy(mp_canvas_t *fb, const nr_enem_t *e, uint32_t now_ms, float sx, float sy)
{
    float x = e->x + sx;
    float y = e->y + sy;
    uint8_t alpha = 255u;
    if (e->entry_ms > 0u) {
        int a = 255 - ((int)e->entry_ms * 190) / 260;
        alpha = (uint8_t)mp_clampi(a, 65, 255);
    }
    bool flash = (e->hit_flash_ms > 0u);
    float cs = mp_cosf(e->bank_rad);
    float sn = mp_sinf(e->bank_rad);

    if (e->kind == NR_ENEM_SCOUT) {
        uint16_t hull = flash ? MP_C_WHITE : NR_C_RED;
        uint16_t shade = flash ? NR_C_GOLD : NR_C_RED_DARK;
        /* Center spear fuselage */
        nr_fill_tri_rot(fb, x, y, cs, sn,  0.0f, 18.0f, -6.0f, -12.0f,  6.0f, -12.0f, hull, alpha);
        nr_fill_tri_rot(fb, x, y, cs, sn,  0.0f, 14.0f, -3.0f, -10.0f,  3.0f, -10.0f, shade, alpha);
        /* Twin swept-forward outer trident blades */
        nr_fill_tri_rot(fb, x, y, cs, sn, -17.0f, -9.0f, -12.0f, 8.0f,  -7.0f, -4.0f, hull, alpha);
        nr_fill_tri_rot(fb, x, y, cs, sn,  17.0f, -9.0f,  12.0f, 8.0f,   7.0f, -4.0f, hull, alpha);
        nr_line_rot(fb, x, y, cs, sn, -11.0f, -1.0f, -4.0f, 2.0f, 2.4f, hull, alpha);
        nr_line_rot(fb, x, y, cs, sn,  11.0f, -1.0f,  4.0f, 2.0f, 2.4f, hull, alpha);
        /* Glowing amber sensor eye */
        mp_gfx_fill_circle(fb, x, y + 2.0f, 3.3f, flash ? MP_C_WHITE : MP_C_WARN, alpha);
        mp_gfx_fill_circle(fb, x, y + 2.0f, 1.3f, MP_C_WHITE, alpha);
    } else if (e->kind == NR_ENEM_INTERCEPTOR) {
        uint16_t hull = flash ? MP_C_WHITE : MP_C_ORANGE;
        uint16_t fin = flash ? NR_C_GOLD : MP_C_ORANGE_ACT;
        /* Twin rear stabilizer spikes */
        nr_fill_tri_rot(fb, x, y, cs, sn, -11.0f, -5.0f, -14.0f, -18.0f, -5.0f, -5.0f, fin, alpha);
        nr_fill_tri_rot(fb, x, y, cs, sn,  11.0f, -5.0f,  14.0f, -18.0f,  5.0f, -5.0f, fin, alpha);
        /* Wide angular twin-wing main body */
        nr_fill_tri_rot(fb, x, y, cs, sn,   0.0f, 18.0f, -21.0f,  -6.0f, 21.0f, -6.0f, hull, alpha);
        nr_fill_tri_rot(fb, x, y, cs, sn,   0.0f, 12.0f,  -8.0f,  -6.0f,  8.0f, -6.0f,
                        flash ? MP_C_WHITE : NR_C_RED_DARK, alpha);
        /* Crisp white wingtip flares */
        nr_line_rot(fb, x, y, cs, sn, -21.0f, -6.0f, -15.0f, -1.0f, 2.4f, MP_C_WHITE, alpha);
        nr_line_rot(fb, x, y, cs, sn,  21.0f, -6.0f,  15.0f, -1.0f, 2.4f, MP_C_WHITE, alpha);
        /* Cockpit core */
        mp_gfx_fill_circle(fb, x, y + 1.0f, 3.6f, flash ? MP_C_WHITE : NR_C_GOLD, alpha);
        if (e->entry_ms == 0u && e->fire_ms <= 340u) {
            nr_draw_telegraph(fb, x, y + 22.0f, now_ms);
        }
    } else if (e->kind == NR_ENEM_CRUISER) {
        uint16_t armor = flash ? MP_C_WHITE : NR_C_ARMOR;
        uint16_t trim = flash ? NR_C_GOLD : MP_C_ORANGE;
        /* Heavy outer wing pods */
        nr_fill_tri_rot(fb, x, y, cs, sn, -26.0f, -8.0f, -12.0f, -15.0f, -18.0f, 13.0f, armor, alpha);
        nr_fill_tri_rot(fb, x, y, cs, sn,  26.0f, -8.0f,  12.0f, -15.0f,  18.0f, 13.0f, armor, alpha);
        /* Armored central hull */
        mp_gfx_fill_round_rect_a(fb, (int)x - 20, (int)y - 13, 40, 25, 7, armor, alpha);
        mp_gfx_stroke_round_rect(fb, (int)x - 20, (int)y - 13, 40, 25, 7, 1, MP_C_GRAY4, alpha);
        /* Fiery orange armor flank bars */
        nr_line_rot(fb, x, y, cs, sn, -22.0f, -6.0f, -14.0f,  8.0f, 3.0f, trim, alpha);
        nr_line_rot(fb, x, y, cs, sn,  22.0f, -6.0f,  14.0f,  8.0f, 3.0f, trim, alpha);
        /* Twin forward cannons */
        mp_gfx_fill_rect_a(fb, (int)x - 15, (int)y + 10, 4, 9, MP_C_GRAY4, alpha);
        mp_gfx_fill_rect_a(fb, (int)x + 11, (int)y + 10, 4, 9, MP_C_GRAY4, alpha);
        mp_gfx_fill_rect_a(fb, (int)x - 15, (int)y + 17, 4, 3, MP_C_WARN, alpha);
        mp_gfx_fill_rect_a(fb, (int)x + 11, (int)y + 17, 4, 3, MP_C_WARN, alpha);
        /* Pulsing central reactor core */
        float pulse = 1.0f + 0.16f * mp_sinf((float)(now_ms % 1000u) * 0.012f);
        mp_gfx_fill_circle(fb, x, y, 7.2f * pulse, flash ? MP_C_WHITE : NR_C_RED, alpha);
        mp_gfx_fill_circle(fb, x, y, 4.4f * pulse, trim, alpha);
        mp_gfx_fill_circle(fb, x, y, 2.0f, MP_C_WHITE, alpha);

        /* Crisp miniature HP bar above heavy cruiser */
        int bw = 38;
        int bx = (int)x - bw / 2;
        int by = (int)y - 22;
        mp_gfx_fill_rect(fb, bx - 1, by - 1, bw + 2, 6, MP_C_BG);
        mp_gfx_fill_rect(fb, bx, by, bw, 4, MP_C_GRAY5);
        int fill = (e->max_hp > 0) ? ((int)e->hp * bw) / (int)e->max_hp : 0;
        fill = mp_clampi(fill, 0, bw);
        uint16_t hcol = (e->hp * 3 <= e->max_hp) ? NR_C_RED : MP_C_ORANGE;
        if (fill > 0) mp_gfx_fill_rect(fb, bx, by, fill, 4, flash ? MP_C_WHITE : hcol);

        if (e->entry_ms == 0u && e->fire_ms <= 360u) {
            nr_draw_telegraph(fb, x, y + 25.0f, now_ms);
        }
    } else {
        /* Boss Dreadnought flagship */
        uint16_t hull = flash ? MP_C_WHITE : NR_C_ARMOR;
        uint16_t card = flash ? NR_C_GOLD : MP_C_CARD;
        uint16_t trim = flash ? MP_C_WHITE : MP_C_ORANGE;
        bool telegraph = (e->entry_ms == 0u && e->fire_ms <= 360u);

        /* Swept armored wing sponsons */
        mp_gfx_fill_tri(fb, x - 44.0f, y - 4.0f, x - 20.0f, y - 22.0f, x - 24.0f, y + 18.0f, hull, alpha);
        mp_gfx_fill_tri(fb, x + 44.0f, y - 4.0f, x + 20.0f, y - 22.0f, x + 24.0f, y + 18.0f, hull, alpha);
        /* Main heavy dreadnought fuselage */
        mp_gfx_fill_round_rect_a(fb, (int)x - 32, (int)y - 20, 64, 40, 12, card, alpha);
        mp_gfx_stroke_round_rect(fb, (int)x - 32, (int)y - 20, 64, 40, 12, 2, trim, alpha);
        /* Command dorsal bridge */
        mp_gfx_fill_round_rect_a(fb, (int)x - 18, (int)y - 26, 36, 12, 5, hull, alpha);
        mp_gfx_hline(fb, (int)x - 14, (int)y - 23, 28, MP_C_GRAY4, alpha);
        /* Armor bevel stripes */
        mp_gfx_line(fb, x - 40.0f, y - 2.0f, x - 25.0f, y + 12.0f, 3.0f, trim, alpha);
        mp_gfx_line(fb, x + 40.0f, y - 2.0f, x + 25.0f, y + 12.0f, 3.0f, trim, alpha);
        mp_gfx_line(fb, x - 36.0f, y - 10.0f, x - 22.0f, y - 16.0f, 2.0f, NR_C_RED, alpha);
        mp_gfx_line(fb, x + 36.0f, y - 10.0f, x + 22.0f, y - 16.0f, 2.0f, NR_C_RED, alpha);

        /* Flanking twin turret pods */
        for (int side = -1; side <= 1; side += 2) {
            int tx = (int)(x + (float)side * 28.0f);
            int ty = (int)y + 12;
            mp_gfx_fill_round_rect_a(fb, tx - 5, ty - 4, 10, 14, 3, MP_C_GRAY5, alpha);
            mp_gfx_fill_circle(fb, (float)tx, (float)(ty + 9), telegraph ? 3.5f : 2.3f,
                               telegraph ? MP_C_WHITE : MP_C_WARN, alpha);
        }

        /* Pulsing multi-ring reactor core */
        float spin = (float)((now_ms / 5u) % 360u);
        float pulse = telegraph ? 1.24f : (1.0f + 0.12f * mp_sinf((float)(now_ms % 1200u) * 0.01f));
        mp_gfx_fill_circle(fb, x, y + 2.0f, 16.0f * pulse, NR_C_RED, 95u);
        mp_gfx_arc(fb, x, y + 2.0f, 14.5f, 2.2f, spin, 105.0f, MP_C_WARN, alpha);
        mp_gfx_arc(fb, x, y + 2.0f, 14.5f, 2.2f, spin + 180.0f, 105.0f, MP_C_WARN, alpha);
        mp_gfx_fill_circle(fb, x, y + 2.0f, 10.5f * pulse, flash ? MP_C_WHITE : NR_C_RED, alpha);
        mp_gfx_fill_circle(fb, x, y + 2.0f, 7.0f * pulse, telegraph ? NR_C_GOLD : MP_C_ORANGE, alpha);
        mp_gfx_fill_circle(fb, x, y + 2.0f, 3.4f * pulse, MP_C_WHITE, alpha);

        if (telegraph) {
            nr_draw_telegraph(fb, x, y + 28.0f, now_ms);
        }
    }
}

static void nr_draw_player(mp_canvas_t *fb, const nr_state_t *st, uint32_t now_ms, float sx, float sy)
{
    if (st->game_over) return;

    float px = st->px + sx;
    float py = st->py + sy;

    /* Air Battle dashed targeting aim guide ray rising from ship nose */
    float aim_rad = st->aim_deg * NR_DEG2RAD_F;
    float adx = mp_sinf(aim_rad);
    float ady = -mp_cosf(aim_rad);
    uint16_t guide_c = st->imu_active ? MP_C_ORANGE : MP_C_GRAY4;
    uint8_t guide_a = st->imu_active ? 175u : 115u;
    for (int d = 0; d < 5; d++) {
        float t0 = 26.0f + (float)d * 13.0f;
        float t1 = t0 + 6.5f;
        mp_gfx_line(fb, px + adx * t0, py + ady * t0, px + adx * t1, py + ady * t1, 1.8f, guide_c, guide_a);
    }

    float cs = mp_cosf(st->bank_rad);
    float sn = mp_sinf(st->bank_rad);
    bool blink_dim = (st->invuln_ms > 0u) && (((st->invuln_ms / 75u) & 1u) != 0u);
    uint8_t hull_a = blink_dim ? 135u : 255u;

    /* Live animated twin orange-white thruster exhaust plumes */
    uint32_t ef = (now_ms / 65u) & 3u;
    float flen = (ef == 0u) ? 13.5f : ((ef == 1u) ? 18.0f : ((ef == 2u) ? 15.0f : 11.5f));
    if (st->multiplier >= 4) flen += 4.5f;

    float gx, gy;
    nr_rot(px, py, 0.0f, 19.0f, cs, sn, &gx, &gy);
    mp_gfx_fill_circle(fb, gx, gy, 14.0f, MP_C_ORANGE, blink_dim ? 28u : 52u);

    for (int s = -1; s <= 1; s += 2) {
        float nx = (float)s * 6.8f;
        nr_fill_tri_rot(fb, px, py, cs, sn, nx - 4.0f, 14.5f, nx + 4.0f, 14.5f, nx, 15.0f + flen,
                        MP_C_ORANGE, (uint8_t)((hull_a * 225u) / 255u));
        nr_fill_tri_rot(fb, px, py, cs, sn, nx - 2.4f, 14.5f, nx + 2.4f, 14.5f, nx, 15.0f + flen * 0.72f,
                        MP_C_WARN, hull_a);
        nr_fill_tri_rot(fb, px, py, cs, sn, nx - 1.2f, 14.5f, nx + 1.2f, 14.5f, nx, 15.0f + flen * 0.44f,
                        MP_C_WHITE, hull_a);
    }

    /* Sculpted swept delta wings (faithful to Air Battle player.png) */
    nr_fill_tri_rot(fb, px, py, cs, sn,  0.0f, -18.0f, -23.0f, 11.5f,  -6.5f, 13.0f, MP_C_WHITE, hull_a);
    nr_fill_tri_rot(fb, px, py, cs, sn,  0.0f, -18.0f,  23.0f, 11.5f,   6.5f, 13.0f, MP_C_WHITE, hull_a);
    /* Inner wing-root armor shading */
    nr_fill_tri_rot(fb, px, py, cs, sn, -2.5f,  -5.0f, -17.0f, 10.5f,  -6.0f, 10.0f, MP_C_GRAY2, hull_a);
    nr_fill_tri_rot(fb, px, py, cs, sn,  2.5f,  -5.0f,  17.0f, 10.5f,   6.0f, 10.0f, MP_C_GRAY2, hull_a);
    /* Crisp orange wingtip leading-edge accent stripes */
    nr_line_rot(fb, px, py, cs, sn, -14.5f, 2.5f, -21.5f, 10.5f, 2.2f, MP_C_ORANGE, hull_a);
    nr_line_rot(fb, px, py, cs, sn,  14.5f, 2.5f,  21.5f, 10.5f, 2.2f, MP_C_ORANGE, hull_a);

    /* Central tapered fuselage */
    nr_fill_tri_rot(fb, px, py, cs, sn,  0.0f, -24.0f,  -6.8f,  5.0f,   6.8f,  5.0f, MP_C_WHITE, hull_a);
    nr_fill_tri_rot(fb, px, py, cs, sn, -6.8f,   5.0f,  -9.0f, 15.5f,   9.0f, 15.5f, MP_C_WHITE, hull_a);
    nr_fill_tri_rot(fb, px, py, cs, sn, -6.8f,   5.0f,   9.0f, 15.5f,   6.8f,  5.0f, MP_C_WHITE, hull_a);
    nr_line_rot(fb, px, py, cs, sn, 0.0f, -20.0f, 0.0f, 13.0f, 1.3f, MP_C_GRAY4, (uint8_t)(hull_a / 2u));

    /* Twin rear thruster nozzle rims */
    for (int s = -1; s <= 1; s += 2) {
        float nx, ny;
        nr_rot(px, py, (float)s * 6.8f, 15.0f, cs, sn, &nx, &ny);
        mp_gfx_fill_circle(fb, nx, ny, 2.8f, NR_C_RED, hull_a);
    }

    /* Sculpted cockpit canopy with orange HUD glow & specular highlight */
    nr_fill_tri_rot(fb, px, py, cs, sn,  0.0f, -14.5f, -3.6f, -6.0f,  3.6f, -6.0f, NR_C_CANOPY, hull_a);
    nr_fill_tri_rot(fb, px, py, cs, sn,  0.0f,  -0.5f, -3.6f, -6.0f,  3.6f, -6.0f, NR_C_CANOPY, hull_a);
    nr_fill_tri_rot(fb, px, py, cs, sn,  0.0f, -12.5f, -1.8f, -6.5f,  1.8f, -6.5f, MP_C_ORANGE, hull_a);
    float hx, hy;
    nr_rot(px, py, -1.0f, -9.5f, cs, sn, &hx, &hy);
    mp_gfx_fill_circle(fb, hx, hy, 1.3f, MP_C_WHITE, hull_a);

    /* Weapon upgrade wingtip pods */
    if (st->weapon_lvl >= 2) {
        float lx, ly, rx, ry;
        nr_rot(px, py, -15.0f, 3.0f, cs, sn, &lx, &ly);
        nr_rot(px, py,  15.0f, 3.0f, cs, sn, &rx, &ry);
        mp_gfx_fill_circle(fb, lx, ly, 2.3f, MP_C_WARN, hull_a);
        mp_gfx_fill_circle(fb, rx, ry, 2.3f, MP_C_WARN, hull_a);
    }
    if (st->weapon_lvl >= 3) {
        float lx, ly, rx, ry;
        nr_rot(px, py, -21.0f, 10.0f, cs, sn, &lx, &ly);
        nr_rot(px, py,  21.0f, 10.0f, cs, sn, &rx, &ry);
        mp_gfx_fill_circle(fb, lx, ly, 2.0f, NR_C_GOLD, hull_a);
        mp_gfx_fill_circle(fb, rx, ry, 2.0f, NR_C_GOLD, hull_a);
    }

    /* Nose muzzle flash */
    if (st->muzzle_flash_ms > 0u) {
        float mx, my;
        nr_rot(px, py, 0.0f, -25.0f, cs, sn, &mx, &my);
        mp_gfx_fill_circle(fb, mx, my, 4.5f, MP_C_WARN, 175u);
        mp_gfx_fill_circle(fb, mx, my, 2.2f, MP_C_WHITE, 255u);
    }

    /* Protective shield flash ring while invulnerable */
    if (st->invuln_ms > 0u) {
        uint8_t sa = blink_dim ? 130u : 225u;
        uint16_t sc = blink_dim ? MP_C_WARN : NR_C_CYAN;
        mp_gfx_fill_circle(fb, px, py - 2.0f, 27.0f, sc, 24u);
        mp_gfx_stroke_circle(fb, px, py - 2.0f, 27.5f, 2.4f, sc, sa);
        float spin = (float)((now_ms / 4u) % 360u);
        mp_gfx_arc(fb, px, py - 2.0f, 31.5f, 2.0f, spin, 75.0f, MP_C_WHITE, sa);
        mp_gfx_arc(fb, px, py - 2.0f, 31.5f, 2.0f, spin + 180.0f, 75.0f, MP_C_WHITE, sa);
    }
}

static void nr_draw_heart_pip(mp_canvas_t *fb, int cx, int cy, bool filled, bool pulse)
{
    uint16_t c = filled ? (pulse ? MP_C_WARN : NR_C_RED) : MP_C_GRAY5;
    uint8_t a = filled ? 255u : 115u;
    mp_gfx_fill_circle(fb, (float)cx - 3.0f, (float)cy - 1.5f, 3.2f, c, a);
    mp_gfx_fill_circle(fb, (float)cx + 3.0f, (float)cy - 1.5f, 3.2f, c, a);
    mp_gfx_fill_tri(fb, (float)cx - 6.0f, (float)cy - 0.5f,
                    (float)cx + 6.0f, (float)cy - 0.5f,
                    (float)cx, (float)cy + 6.0f, c, a);
    if (filled) {
        mp_gfx_pixel(fb, cx - 3, cy - 3, MP_C_WHITE, 210u);
    }
}

static void nr_draw_hud(mp_canvas_t *fb, const mp_ctx_t *ctx, const nr_state_t *st)
{
    /* Dark translucent top HUD band so stars never reduce contrast */
    mp_gfx_fill_rect_a(fb, 0, 0, 480, 62, MP_C_BG, 224u);

    /* R60-safe 40px circular '<' pause/back button at (24, 16, 40, 40) */
    mp_gfx_fill_round_rect(fb, 24, 16, 40, 40, 20, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, 24, 16, 40, 40, 20, 1, MP_C_GRAY5, 220u);
    mp_icon_chevron_left(fb, 43, 36, 18, MP_C_WHITE);

    /* Crisp tabular Score + Wave pill badge */
    char sbuf[16];
    snprintf(sbuf, sizeof(sbuf), "%05u", (unsigned)st->score);
    mp_font_draw(fb, MP_TYPE_LABEL, 74, 13, sbuf, MP_C_WHITE, 255u);

    char wbuf[12];
    snprintf(wbuf, sizeof(wbuf), "W%d", st->wave);
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    mp_gfx_fill_round_rect(fb, 198, 15, 48, 24, 12, MP_C_HERO);
    mp_gfx_stroke_round_rect(fb, 198, 15, 48, 24, 12, 1, MP_C_ORANGE, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 198, 15 + (24 - sm_lh) / 2, 48, MP_ALIGN_CENTER, wbuf, MP_C_ORANGE, 255u);

    /* Visual heart HP pips (left) + EMP smart-bomb cells (middle) */
    uint32_t hud_ms = ctx ? ctx->now_ms : 0u;
    bool low_hp_pulse = (st->hp == 1) && (((hud_ms / 220u) & 1u) != 0u);
    for (int i = 0; i < NR_MAX_HP; i++) {
        nr_draw_heart_pip(fb, 81 + i * 18, 48, i < st->hp, low_hp_pulse);
    }

    /* EMP smart-bomb ring indicator + 3 charge pips */
    mp_gfx_stroke_circle(fb, 168.0f, 48.0f, 5.2f, 1.8f,
                         st->emp_charges > 0 ? NR_C_CYAN : MP_C_GRAY5, 235u);
    mp_gfx_fill_circle(fb, 168.0f, 48.0f, 2.0f,
                       st->emp_charges > 0 ? MP_C_WHITE : MP_C_GRAY5, 235u);
    for (int i = 0; i < NR_MAX_EMP; i++) {
        int ex = 179 + i * 16;
        if (i < st->emp_charges) {
            mp_gfx_fill_round_rect(fb, ex, 44, 12, 8, 3, NR_C_CYAN);
        } else if (i == st->emp_charges && st->emp_kill_prog > 0) {
            mp_gfx_fill_round_rect(fb, ex, 44, 12, 8, 3, MP_C_CARD);
            int pw = (st->emp_kill_prog * 12) / NR_EMP_KILLS_REQ;
            if (pw > 0) mp_gfx_fill_round_rect(fb, ex, 44, pw, 8, 2, MP_C_ORANGE);
        } else {
            mp_gfx_fill_round_rect(fb, ex, 44, 12, 8, 3, MP_C_GRAY5);
        }
    }

    /* Subtle micro L / R hardware key indicators beside EMP pips when Interaction board attached */
    if (ctx && ctx->sensors && ctx->sensors->interact_ready) {
        bool kl = ctx->sensors->interact_key_l;
        bool kr = ctx->sensors->interact_key_r;
        int bx[2] = {240, 258};
        bool bp[2] = {kl, kr};
        for (int k = 0; k < 2; k++) {
            uint16_t bg = (kl && kr) ? NR_C_CYAN : (bp[k] ? MP_C_ORANGE : MP_C_CARD);
            uint16_t bd = (kl && kr) ? MP_C_WHITE : (bp[k] ? MP_C_WARN : MP_C_GRAY5);
            uint16_t fg = (bp[k] || (kl && kr)) ? MP_C_WHITE : MP_C_TEXT_SEC;
            mp_gfx_fill_round_rect(fb, bx[k], 41, 15, 14, 4, bg);
            mp_gfx_stroke_round_rect(fb, bx[k], 41, 15, 14, 4, 1, bd, 210u);
            if (k == 0) {
                mp_gfx_vline(fb, bx[k] + 5, 44, 7, fg, 255u);
                mp_gfx_hline(fb, bx[k] + 5, 50, 5, fg, 255u);
            } else {
                mp_gfx_vline(fb, bx[k] + 5, 44, 7, fg, 255u);
                mp_gfx_hline(fb, bx[k] + 5, 44, 4, fg, 255u);
                mp_gfx_hline(fb, bx[k] + 5, 47, 4, fg, 255u);
                mp_gfx_vline(fb, bx[k] + 9, 45, 2, fg, 255u);
                mp_gfx_pixel(fb, bx[k] + 8, 48, fg, 255u);
                mp_gfx_pixel(fb, bx[k] + 9, 49, fg, 255u);
                mp_gfx_pixel(fb, bx[k] + 9, 50, fg, 255u);
            }
        }
    }

    /* Right cluster (R60-safe inside x <= 454): HI score + Combo / IMU / Weapon status */
    uint32_t best = (ctx && ctx->store) ? ctx->store->best_neon_rain : st->score;
    if (st->score > best) best = st->score;
    char hbuf[24];
    snprintf(hbuf, sizeof(hbuf), "HI %04u", (unsigned)best);
    mp_font_draw_aligned(fb, MP_FONT_SM, 272, 16, 174, MP_ALIGN_RIGHT, hbuf, MP_C_WARN, 255u);

    char rbuf[24];
    if (st->imu_active && nr_absf(st->aim_deg) >= 3.0f) {
        int deg = (int)(st->aim_deg + (st->aim_deg >= 0.0f ? 0.5f : -0.5f));
        snprintf(rbuf, sizeof(rbuf), "IMU %+d°", deg);
        mp_font_draw_aligned(fb, MP_FONT_SM, 280, 38, 172, MP_ALIGN_RIGHT, rbuf, MP_C_ORANGE, 255u);
    } else if (st->combo >= 2) {
        snprintf(rbuf, sizeof(rbuf), "COMBO ×%d", st->multiplier);
        mp_font_draw_aligned(fb, MP_FONT_SM, 280, 38, 172, MP_ALIGN_RIGHT, rbuf, MP_C_WARN, 255u);
    } else {
        snprintf(rbuf, sizeof(rbuf), "LV%d", st->weapon_lvl);
        mp_font_draw_aligned(fb, MP_FONT_SM, 280, 38, 134, MP_ALIGN_RIGHT, rbuf, MP_C_TEXT_SEC, 255u);
        for (int i = 0; i < 3; i++) {
            mp_gfx_fill_round_rect(fb, 420 + i * 11, 43, 8, 8, 2,
                                   i < st->weapon_lvl ? MP_C_ORANGE : MP_C_GRAY5);
        }
    }

    /* Signature Air Battle angled cockpit bulkhead divider + wave progress meter */
    mp_gfx_hline(fb, 16, 62, 138, MP_C_GRAY5, 210u);
    mp_gfx_line(fb, 154.0f, 62.0f, 168.0f, 72.0f, 1.3f, MP_C_GRAY5, 210u);
    mp_gfx_hline(fb, 168, 72, 144, MP_C_GRAY5, 210u);
    mp_gfx_line(fb, 312.0f, 72.0f, 326.0f, 62.0f, 1.3f, MP_C_GRAY5, 210u);
    mp_gfx_hline(fb, 326, 62, 138, MP_C_GRAY5, 210u);

    mp_gfx_fill_rect(fb, 172, 66, 136, 3, MP_C_CARD);
    bool boss_live = nr_has_boss(st);
    int wfill = boss_live ? 136 : (st->wave_target_kills > 0
                                   ? mp_clampi((st->wave_kills * 136) / st->wave_target_kills, 0, 136)
                                   : 0);
    if (wfill > 0) {
        mp_gfx_fill_rect(fb, 172, 66, wfill, 3, boss_live ? NR_C_RED : MP_C_ORANGE);
    }

    /* Active Boss HP bar cleanly centered beneath HUD shelf */
    for (int e = 0; e < NR_MAX_ENEM; e++) {
        if (st->enem[e].active && st->enem[e].kind == NR_ENEM_BOSS) {
            int bx = 136, by = 78, bw = 208, bh = 8;
            mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 4, MP_C_CARD);
            mp_gfx_stroke_round_rect(fb, bx, by, bw, bh, 4, 1, MP_C_GRAY5, 220u);
            int fill = (st->enem[e].max_hp > 0)
                           ? mp_clampi(((int)st->enem[e].hp * (bw - 2)) / (int)st->enem[e].max_hp, 0, bw - 2)
                           : 0;
            if (fill > 0) {
                uint16_t bcol = (st->enem[e].hit_flash_ms > 0u) ? MP_C_WHITE : NR_C_RED;
                mp_gfx_fill_round_rect(fb, bx + 1, by + 1, fill, bh - 2, 3, bcol);
            }
            for (int q = 1; q < 4; q++) {
                mp_gfx_vline(fb, bx + (bw * q) / 4, by + 1, bh - 2, MP_C_BG, 160u);
            }
            break;
        }
    }

    /* Air Battle live combo decay strip on top-left playfield */
    if (!st->game_over && st->combo >= 2 && st->combo_ms > 0u) {
        char cbuf[20];
        snprintf(cbuf, sizeof(cbuf), "%d×%d", st->combo, st->multiplier);
        mp_font_draw(fb, MP_FONT_SM, 26, 73, cbuf, MP_C_WARN, 240u);
        int cw = mp_clampi((int)((st->combo_ms * 76u) / 2200u), 0, 76);
        mp_gfx_fill_rect(fb, 26, 94, 76, 2, MP_C_CARD);
        if (cw > 0) mp_gfx_fill_rect(fb, 26, 94, cw, 2, MP_C_WARN);
    }
}

static void nr_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const nr_state_t *st = (const nr_state_t *)state;
    bool en = ctx ? ctx->lang_en : false;
    uint32_t now_ms = ctx ? ctx->now_ms : 0u;

    mp_canvas_clear(fb, MP_C_BG);

    /* Subtle deterministic camera shake offset on impact/EMP/Boss kill */
    float sx = 0.0f, sy = 0.0f;
    if (st->shake_ms > 0u) {
        float mag = (st->shake_ms > 150u) ? 4.0f : 2.5f;
        uint32_t ph = now_ms / 24u;
        sx = ((ph & 1u) ? mag : -mag) * (((ph >> 1) & 1u) ? 0.6f : 1.0f);
        sy = (((ph >> 1) & 1u) ? mag : -mag) * ((ph & 1u) ? 0.5f : 0.9f);
    }

    /* 1. Two-layer parallax starfield + state-aware telemetry rails */
    nr_draw_stars(fb, st, sx, sy);
    nr_draw_telemetry_rails(fb, st, now_ms);

    /* 2. Expanding explosion, combo & EMP shockwave rings */
    for (int i = 0; i < NR_MAX_RINGS; i++) {
        const nr_ring_t *r = &st->rings[i];
        if (!r->active || r->life_ms == 0u) continue;
        float t = (float)r->age_ms / (float)r->life_ms;
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        float rad = r->r_start + (r->r_end - r->r_start) * ease;
        uint8_t a = (uint8_t)mp_clampi((int)((1.0f - t) * 235.0f), 0, 235);
        mp_gfx_stroke_circle(fb, r->x + sx, r->y + sy, rad, r->thickness, r->color, a);
        if (r->style == 1u && rad > 14.0f) {
            mp_gfx_stroke_circle(fb, r->x + sx, r->y + sy, rad - 10.0f, 2.2f, MP_C_WHITE,
                                 (uint8_t)((a * 170u) / 255u));
        }
    }

    /* 3. Player glowing plasma bolts */
    for (int i = 0; i < NR_MAX_PBUL; i++) {
        const nr_bul_t *b = &st->pbul[i];
        if (!b->active) continue;
        float bx = b->x + sx;
        float by = b->y + sy;
        float dx = mp_sinf(b->angle_rad);
        float dy = -mp_cosf(b->angle_rad);
        uint16_t glow = (b->style == 2u) ? NR_C_GOLD : MP_C_ORANGE;
        uint16_t core = (b->style == 2u) ? MP_C_WHITE : MP_C_WARN;
        mp_gfx_line(fb, bx - dx * 6.0f, by - dy * 6.0f, bx + dx * 7.0f, by + dy * 7.0f, 4.8f, glow, 105u);
        mp_gfx_line(fb, bx - dx * 5.0f, by - dy * 5.0f, bx + dx * 6.5f, by + dy * 6.5f, 2.4f, core, 255u);
        mp_gfx_fill_circle(fb, bx + dx * 6.0f, by + dy * 6.0f, 1.6f, MP_C_WHITE, 255u);
    }

    /* 4. Enemies (4 distinct Air Battle archetypes) */
    for (int e = 0; e < NR_MAX_ENEM; e++) {
        if (st->enem[e].active) {
            nr_draw_enemy(fb, &st->enem[e], now_ms, sx, sy);
        }
    }

    /* 5. Enemy bullets (diamond darts & glowing boss radial orbs) */
    for (int i = 0; i < NR_MAX_EBUL; i++) {
        const nr_bul_t *b = &st->ebul[i];
        if (!b->active) continue;
        float bx = b->x + sx;
        float by = b->y + sy;
        if (b->style == 1u) {
            mp_gfx_fill_circle(fb, bx, by, 7.0f, MP_C_ORANGE, 90u);
            mp_gfx_fill_circle(fb, bx, by, 4.8f, NR_C_RED, 255u);
            mp_gfx_fill_circle(fb, bx, by, 2.2f, MP_C_WHITE, 255u);
        } else {
            /* Air Battle sharp 4-point diamond bolt aligned to flight angle */
            float cs = mp_cosf(-b->angle_rad);
            float sn = mp_sinf(-b->angle_rad);
            uint16_t outer = (b->style == 2u) ? MP_C_ORANGE : NR_C_RED;
            nr_fill_tri_rot(fb, bx, by, cs, sn,  0.0f,  7.5f, -4.5f, -1.5f,  4.5f, -1.5f, outer, 255u);
            nr_fill_tri_rot(fb, bx, by, cs, sn,  0.0f, -7.0f, -4.5f, -1.5f,  4.5f, -1.5f, outer, 255u);
            nr_line_rot(fb, bx, by, cs, sn, 0.0f, -3.5f, 0.0f, 3.5f, 1.8f, MP_C_WHITE, 255u);
        }
    }

    /* 6. Sculpted player fighter jet */
    nr_draw_player(fb, st, now_ms, sx, sy);

    /* 7. Multi-frame particle explosions & fiery embers */
    for (int i = 0; i < NR_MAX_PARTS; i++) {
        const nr_part_t *p = &st->parts[i];
        if (!p->active || p->life_ms == 0u) continue;
        float t = (float)p->age_ms / (float)p->life_ms;
        uint8_t a = (uint8_t)mp_clampi((int)((1.0f - t) * 255.0f), 0, 255);
        float px = p->x + sx;
        float py = p->y + sy;
        if (p->kind == 2u) {
            /* Multi-frame boom core: hot white -> gold -> orange -> ember */
            if (t < 0.35f) {
                mp_gfx_fill_circle(fb, px, py, p->r * (0.65f + t), MP_C_ORANGE, 170u);
                mp_gfx_fill_circle(fb, px, py, p->r * (0.45f + t * 0.8f), MP_C_WHITE, 255u);
            } else if (t < 0.72f) {
                mp_gfx_fill_circle(fb, px, py, p->r * (1.15f - t * 0.3f), NR_C_RED, a);
                mp_gfx_fill_circle(fb, px, py, p->r * (0.85f - t * 0.4f), NR_C_GOLD, a);
            } else {
                mp_gfx_stroke_circle(fb, px, py, p->r * (0.9f + t * 0.4f), 2.0f, MP_C_GRAY4, a);
            }
        } else if (p->kind == 1u) {
            float tx = px - p->vx * 0.032f;
            float ty = py - p->vy * 0.032f;
            mp_gfx_line(fb, tx, ty, px, py, p->r, p->color, a);
        } else {
            mp_gfx_fill_circle(fb, px, py, p->r * (1.0f - t * 0.45f), p->color, a);
        }
    }

    /* 8. Floating score & combo feedback popups */
    for (int i = 0; i < NR_MAX_POPS; i++) {
        const nr_pop_t *p = &st->pops[i];
        if (!p->active || p->life_ms == 0u) continue;
        float t = (float)p->age_ms / (float)p->life_ms;
        uint8_t a = (uint8_t)mp_clampi((int)((1.0f - t * t) * 255.0f), 0, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)p->x - 64, (int)p->y - 9, 128,
                             MP_ALIGN_CENTER, p->text, p->color, a);
    }

    /* 9. EMP flash & Air Battle red hit-flash side ticks */
    if (st->emp_flash_ms > 0u) {
        uint8_t ea = (uint8_t)mp_clampi((int)(st->emp_flash_ms / 3u), 0, 72);
        mp_gfx_fill_rect_a(fb, 0, 64, 480, 416, NR_C_CYAN, ea);
    }
    if (st->damage_flash_ms > 0u) {
        uint8_t ha = (uint8_t)mp_clampi((int)st->damage_flash_ms, 0, 230);
        mp_gfx_fill_rect_a(fb, 0, 64, 480, 416, NR_C_RED, (uint8_t)(ha / 5u));
        mp_gfx_fill_rect_a(fb, 0, 236, 44, 3, NR_C_RED, ha);
        mp_gfx_fill_rect_a(fb, 436, 236, 44, 3, NR_C_RED, ha);
    }

    /* 10. Non-blocking Wave / Boss Warning / New Best status banner */
    if (!st->game_over && st->banner_ms > 0u && st->banner_kind != 0u) {
        int bx = 112, by = 186, bw = 256, bh = 46;
        uint16_t edge = MP_C_GRAY5;
        uint16_t txt_c = MP_C_WHITE;
        char btxt[28];
        if (st->banner_kind == 2u) {
            edge = NR_C_RED;
            txt_c = NR_C_RED;
            snprintf(btxt, sizeof(btxt), "%s", en ? "BOSS WARNING" : "头目警报");
        } else if (st->banner_kind == 3u) {
            edge = MP_C_WARN;
            txt_c = MP_C_WARN;
            by = 116;
            snprintf(btxt, sizeof(btxt), "%s", en ? "NEW BEST" : "新记录");
        } else {
            edge = MP_C_ORANGE;
            txt_c = MP_C_WHITE;
            if (en) snprintf(btxt, sizeof(btxt), "WAVE %02d", st->wave);
            else snprintf(btxt, sizeof(btxt), "第 %d 波", st->wave);
        }
        int d24_lh = mp_font_line_height(MP_TYPE_LABEL);
        mp_gfx_fill_rect_a(fb, bx, by, bw, bh, MP_C_BG, 215u);
        mp_gfx_hline(fb, bx, by, bw, edge, 240u);
        mp_gfx_hline(fb, bx, by + bh - 1, bw, edge, 240u);
        mp_font_draw_aligned(fb, MP_TYPE_LABEL, bx, by + (bh - d24_lh) / 2, bw, MP_ALIGN_CENTER, btxt, txt_c, 255u);
    }

    /* 11. R60-safe Top HUD strip & angled cockpit divider */
    nr_draw_hud(fb, ctx, st);

    /* 12. Styled Air Battle Game Over card */
    if (st->game_over) {
        mp_gfx_dim_rect(fb, 0, 0, 480, 480, 192u);
        int cx = 56, cy = 96, cw = 368, ch = 288;
        uint16_t border = st->new_best ? MP_C_WARN : MP_C_GRAY5;
        mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 28, MP_C_CARD);
        mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 28, 2, border, 235u);

        const char *title = st->new_best
                                ? (en ? "NEW BEST!" : "新记录!")
                                : (en ? "MISSION OVER" : "战机坠毁");
        mp_font_draw_aligned(fb, MP_TYPE_LABEL, cx, cy + 22, cw, MP_ALIGN_CENTER,
                             title, st->new_best ? MP_C_WARN : NR_C_RED, 255u);

        uint32_t best = (ctx && ctx->store) ? ctx->store->best_neon_rain : st->score;
        if (st->score > best) best = st->score;

        char v1[24], v2[24], v3[24];
        snprintf(v1, sizeof(v1), "%u", (unsigned)st->score);
        snprintf(v2, sizeof(v2), "%u", (unsigned)best);
        snprintf(v3, sizeof(v3), "W%d · ×%d", st->wave, st->max_combo > 0 ? st->max_combo : 1);

        int rx = cx + 28;
        int rw = cw - 56;
        mp_gfx_hline(fb, rx, cy + 62, rw, MP_C_GRAY5, 180u);

        mp_font_draw(fb, MP_FONT_BODY, rx, cy + 72, en ? "SCORE" : "得分", MP_C_ORANGE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, rx, cy + 72, rw, MP_ALIGN_RIGHT, v1, MP_C_WHITE, 255u);
        mp_gfx_hline(fb, rx, cy + 108, rw, MP_C_GRAY5, 130u);

        mp_font_draw(fb, MP_FONT_BODY, rx, cy + 118, en ? "BEST" : "最佳", MP_C_ORANGE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, rx, cy + 118, rw, MP_ALIGN_RIGHT, v2, MP_C_WARN, 255u);
        mp_gfx_hline(fb, rx, cy + 154, rw, MP_C_GRAY5, 130u);

        mp_font_draw(fb, MP_FONT_BODY, rx, cy + 164, en ? "WAVE · COMBO" : "波次 · 连击", MP_C_ORANGE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, rx, cy + 164, rw, MP_ALIGN_RIGHT, v3, MP_C_TEXT_TER, 255u);
        mp_gfx_hline(fb, rx, cy + 200, rw, MP_C_GRAY5, 180u);

        mp_ui_action(fb, k_replay, en ? "Play again" : "再来一局", MP_ACTION_PRIMARY, false);
    }
}

static void save_session(void *dst, const void *state)
{
    nr_state_t *v = dst;
    memcpy(dst, state, sizeof(nr_state_t));
    v->touch_active = v->ia_chord_latched = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(nr_state_t));
}

const mp_app_desc_t mp_app_neon_rain = {
    .id = MP_APP_NEON_RAIN,
    .slug = "neon_rain",
    .name_zh = "霓虹雨",
    .name_en = "AirBattle",
    .icon = MP_ICO_NEON_RAIN,
    .page = 5,
    .slot = 0,
    .flags = MP_APP_FLAG_GAME_PAUSE_ON_ALERT | MP_APP_FLAG_KEEP_AWAKE | MP_APP_FLAG_NO_EDGE_BACK,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(nr_state_t),
    .on_enter = nr_enter,
    .on_exit = nr_exit,
    .on_input = nr_input,
    .on_tick = nr_tick,
    .on_render = nr_render,
};
