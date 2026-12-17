// SPDX-License-Identifier: Apache-2.0
/**
 * Page 6 Slot 5: Classic Arcade 4-in-1 (经典街机)
 * 1:1 ESP-GSP Industrial Minimalism on 480x480 pure-#000000 OLED canvas:
 *  - Shared Chrome: Slim minimalist top bar (y=10..44, thin '<' back chevron,
 *    clean game title, plain right text 重来/NEW) + flat bottom tab bar
 *    (y=436..474, 1px #24262A top hairline, #FF4C01 active underline)
 *  - Tab 0 (方块堆叠 / Block Drop): Commanding 10x16 warm dark-bronze well
 *    (x=46..286, y=54..426, 23px cells, #5A3326 rim, #141010 lattice),
 *    refined matte industrial 7-piece palette, subtle dashed ghost outline,
 *    spacious right typography sidebar (SCORE, LINES, BEST, hairline NEXT box,
 *    quiet gesture cues)
 *  - Tab 1 (贪吃蛇 / Snake): 18x15 dark-emerald grid arena, sage-jade tiles
 *    with crisp borders, ivory head, coral apple, direct swipe/tap steering
 *  - Tab 2 (打砖块 / Bricks): 5x8 warm-industrial matte brick wall, sparks,
 *    crisp motion-trailed ball, titanium-orange paddle, touch/IMU/joy steering
 *  - Tab 3 (像素飞鸟 / Bird): Midnight pixel-city skyline with twinkling stars,
 *    stepped clouds, amber windows & red beacons, classic emerald pipes,
 *    diamond amber gems & golden pixel-styled bird
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- Shared Chrome Geometry (480x480 R60-Safe) ---------- */
#define ARC_TOP_H        48
#define ARC_PLAY_Y0      50
#define ARC_PLAY_Y1      434

/* ---------- Tab 0: Blocks (10x16 Commanding Playfield) ---------- */
#define BLK_W            10
#define BLK_H            16
#define BLK_CS           23
#define BLK_WELL_X       46
#define BLK_WELL_Y       54
#define BLK_WELL_W       240
#define BLK_WELL_H       372
#define BLK_GX0          (BLK_WELL_X + 5)
#define BLK_GY0          (BLK_WELL_Y + 2)
#define BLK_SIDE_X       304
#define BLK_NEXT_X       312
#define BLK_NEXT_Y       206
#define BLK_NEXT_W       128
#define BLK_NEXT_H       88

/* ---------- Tab 1: Snake (18x15 Emerald Grid Arena) ---------- */
#define SNK_W            18
#define SNK_H            15
#define SNK_CS           22
#define SNK_MAX          (SNK_W * SNK_H + 4)
#define SNK_ARENA_X      34
#define SNK_ARENA_Y      80
#define SNK_ARENA_W      412
#define SNK_ARENA_H      348
#define SNK_GX0          (SNK_ARENA_X + 8)
#define SNK_GY0          (SNK_ARENA_Y + 9)

/* ---------- Tab 2: Bricks (5x8 Warm-Industrial Brick Breaker) ---------- */
#define BRK_ROWS         5
#define BRK_COLS         8
#define BRK_TRAIL_N      7
#define BRK_SPARK_N      16
#define BRK_ARENA_X      24
#define BRK_ARENA_Y      80
#define BRK_ARENA_W      432
#define BRK_ARENA_H      348
#define BRK_WALL_X0      34
#define BRK_WALL_Y0      98
#define BRK_CELL_W       52
#define BRK_CELL_H       22
#define BRK_BRICK_W      48
#define BRK_BRICK_H      17
#define BRK_PAD_Y        394
#define BRK_PAD_HALF     52.0f

/* ---------- Tab 3: Bird (Midnight Skyline & Emerald Pipes) ---------- */
#define BIRD_ARENA_X     24
#define BIRD_ARENA_Y     80
#define BIRD_ARENA_W     432
#define BIRD_ARENA_H     348
#define BIRD_GROUND_Y    412
#define BIRD_PX          128.0f
#define BIRD_HOVER_Y     240.0f
#define BIRD_PIPE_N      4
#define BIRD_PIPE_W      48.0f
#define BIRD_CAP_W       58.0f
#define BIRD_CAP_H       20.0f
#define BIRD_PIPE_GAP_X  168.0f

typedef struct {
    float x, y, vx, vy;
    uint16_t color;
    uint16_t life_ms;
} brk_spark_t;

typedef struct {
    float x;
    float gap_y;
    float gap_half;
    float gem_y;
    bool passed;
    bool gem_taken;
    uint16_t id;
} bird_pipe_t;

typedef struct {
    uint8_t tab; /* 0=Blocks, 1=Snake, 2=Bricks, 3=Bird */
    uint32_t rng;
    float anim_t;

    /* Tab 0: Blocks (10x16 Tetrominoes) */
    uint8_t grid[BLK_H][BLK_W];
    uint8_t bag[7];
    uint8_t bag_pos;
    int cur_p, cur_r, cur_x, cur_y;
    int next_p;
    uint32_t fall_ms;
    uint32_t blk_score;
    uint16_t blk_lines;
    uint8_t blk_combo;
    uint16_t blk_flash_ms;
    uint16_t blk_flash_mask;
    bool blk_over;
    bool blk_new_best;
    bool blk_drag_active;
    bool blk_drag_moved;
    int16_t blk_drag_acc_x;

    /* Tab 1: Snake (18x15 Grid) */
    int8_t snk_x[SNK_MAX];
    int8_t snk_y[SNK_MAX];
    int snk_len;
    int8_t snk_dx, snk_dy;
    int8_t snk_qdx[2], snk_qdy[2];
    uint8_t snk_qlen;
    int8_t food_x, food_y;
    uint32_t snk_step_ms;
    uint32_t snk_score;
    uint16_t snk_eat_fx_ms;
    int8_t snk_eat_x, snk_eat_y;
    bool snk_started;
    bool snk_over;
    bool snk_won;
    bool snk_new_best;

    /* Tab 2: Bricks (Brick Breaker) */
    float pad_x;
    float ball_x, ball_y, ball_vx, ball_vy;
    float ball_tx[BRK_TRAIL_N], ball_ty[BRK_TRAIL_N];
    uint8_t ball_tcnt;
    uint8_t bricks[BRK_ROWS][BRK_COLS];
    uint32_t brk_score;
    uint8_t brk_lives;
    uint8_t brk_wave;
    uint16_t brk_respawn_ms;
    bool brk_over;
    bool brk_new_best;
    brk_spark_t sparks[BRK_SPARK_N];

    /* Tab 3: Bird (Midnight Pixel-City) */
    uint8_t bird_phase; /* 0=Ready hover, 1=Playing, 2=Over */
    float bird_y;
    float bird_vy;
    float bird_world_x;
    float bird_wing_t;
    uint16_t bird_flap_fx_ms;
    uint16_t bird_pop_ms;
    uint8_t bird_pop_kind; /* 1=gate, 2=gem */
    bird_pipe_t pipes[BIRD_PIPE_N];
    uint16_t bird_next_id;
    int16_t bird_hit_id;
    uint32_t bird_score;
    uint16_t bird_gates;
    uint16_t bird_gems;
    bool bird_new_best;

    /* Shared input / overlay guards & joystick latches */
    uint16_t over_guard_ms;
    bool bird_boot_flapped;
    int8_t joy_latched_x;
    int8_t joy_latched_y;

    /* Right-slot Interaction board handheld DAS/ARR & L+R chord */
    bool ia_chord_latched;
    uint16_t ia_chord_cd_ms;
    int8_t blk_das_dir;
    uint16_t blk_das_ms;
    int8_t blk_last_ia_dir;
    uint16_t blk_last_ia_ms;
} arcade_state_t;

_Static_assert(sizeof(arcade_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "arcade_state_t must fit inside MP_APP_STATE_ARENA_BYTES");

static inline int arc_absi(int v)
{
    return (v < 0) ? -v : v;
}

static inline float arc_absf(float v)
{
    return (v < 0.0f) ? -v : v;
}

static uint32_t arc_rng(arcade_state_t *st)
{
    st->rng = st->rng * 1664525u + 1013904223u;
    return st->rng >> 8;
}

static void arc_commit_score(mp_ctx_t *ctx, uint8_t tab, uint32_t score, bool *out_new_best)
{
    if (!ctx || !ctx->store) return;
    uint32_t *field = NULL;
    if (tab == 0u) field = &ctx->store->best_blocks;
    else if (tab == 1u) field = &ctx->store->best_stack;
    else if (tab == 2u) field = &ctx->store->best_bricks;
    else field = &ctx->store->best_runner;
    if (score > *field) {
        *field = score;
        if (out_new_best) *out_new_best = true;
        if (ctx->request_save) ctx->request_save(ctx);
    }
}

static uint32_t arc_best_for_tab(const mp_ctx_t *ctx, const arcade_state_t *st, uint8_t tab)
{
    uint32_t stored = 0u;
    uint32_t cur = 0u;
    if (tab == 0u) {
        stored = (ctx && ctx->store) ? ctx->store->best_blocks : 0u;
        cur = st ? st->blk_score : 0u;
    } else if (tab == 1u) {
        stored = (ctx && ctx->store) ? ctx->store->best_stack : 0u;
        cur = st ? st->snk_score : 0u;
    } else if (tab == 2u) {
        stored = (ctx && ctx->store) ? ctx->store->best_bricks : 0u;
        cur = st ? st->brk_score : 0u;
    } else {
        stored = (ctx && ctx->store) ? ctx->store->best_runner : 0u;
        cur = st ? st->bird_score : 0u;
    }
    return (cur > stored) ? cur : stored;
}

/* ---------- Refined Industrial Piece Palette (Blocks) ---------- */
typedef struct {
    uint32_t live;  /* Falling piece: crisp matte-vivid */
    uint32_t fixed; /* Settled piece: slightly calm/desaturated */
    uint32_t hi;    /* 1px top inner chamfer */
    uint32_t lo;    /* 1px bottom inner shade */
    uint32_t edge;  /* Falling piece crisp 1px rim */
} blk_style_t;

static const blk_style_t k_blk_style[7] = {
    {0xD2D5DCu, 0xA4A8B0u, 0xF2F4F8u, 0x666A73u, 0xECEDF2u}, /* I: Titanium-Silver */
    {0xE5AD35u, 0xB88B2Bu, 0xF7D783u, 0x7A5915u, 0xF4CF7Bu}, /* O: Matte Gold */
    {0xEF6524u, 0xBA4E1Du, 0xFF9F70u, 0x82300Du, 0xF8A379u}, /* T: Amber-Orange */
    {0x62BA72u, 0x4B8F58u, 0x9EE0AAu, 0x2B5C35u, 0xA3DCA9u}, /* S: Sage-Jade */
    {0xDE4A40u, 0xAC3A32u, 0xF68E87u, 0x73201Bu, 0xF1948Eu}, /* Z: Warm Coral-Red */
    {0x5C89BAu, 0x476B92u, 0x94B8DEu, 0x2B4664u, 0x9BBAD8u}, /* J: Steel-Blue */
    {0x9174B8u, 0x725A92u, 0xC2ADE0u, 0x4A3963u, 0xC2B0D9u}, /* L: Muted Violet */
};

/* 7 classic tetrominoes as 4x4 bitmasks across 4 rotations */
static const uint16_t k_tet[7][4] = {
    {0x0F00u, 0x2222u, 0x00F0u, 0x4444u}, /* I */
    {0x6600u, 0x6600u, 0x6600u, 0x6600u}, /* O */
    {0x4E00u, 0x4640u, 0x0E40u, 0x4C40u}, /* T */
    {0x6C00u, 0x4620u, 0x06C0u, 0x8C40u}, /* S */
    {0xC600u, 0x2640u, 0x0C60u, 0x4C80u}, /* Z */
    {0x8E00u, 0x6440u, 0x0E20u, 0x44C0u}, /* J */
    {0x2E00u, 0x4460u, 0x0E80u, 0xC440u}, /* L */
};

/* ============================================================================
 * TAB 0: BLOCKS (10x16 Tetrominoes)
 * ========================================================================== */

static void blk_refill_bag(arcade_state_t *st)
{
    for (uint8_t i = 0; i < 7u; i++) st->bag[i] = i;
    for (int i = 6; i > 0; i--) {
        int j = (int)(arc_rng(st) % (uint32_t)(i + 1));
        uint8_t tmp = st->bag[i];
        st->bag[i] = st->bag[j];
        st->bag[j] = tmp;
    }
    st->bag_pos = 0u;
}

static int blk_draw_from_bag(arcade_state_t *st)
{
    if (st->bag_pos >= 7u) blk_refill_bag(st);
    return (int)st->bag[st->bag_pos++];
}

static bool blk_fits(const arcade_state_t *st, int p, int r, int gx, int gy)
{
    uint16_t m = k_tet[p % 7][r & 3];
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (!(m & (uint16_t)(0x8000u >> (y * 4 + x)))) continue;
            int nx = gx + x;
            int ny = gy + y;
            if (nx < 0 || nx >= BLK_W || ny >= BLK_H) return false;
            if (ny >= 0 && st->grid[ny][nx] != 0u) return false;
        }
    }
    return true;
}

static uint32_t blk_fall_interval(const arcade_state_t *st)
{
    uint32_t lv = (uint32_t)(st->blk_lines / 5u);
    return (lv >= 10u) ? 150u : (500u - lv * 35u);
}

static void blk_spawn(arcade_state_t *st)
{
    st->cur_p = st->next_p;
    st->next_p = blk_draw_from_bag(st);
    st->cur_r = 0;
    st->cur_x = 3;
    st->cur_y = 0;
    st->fall_ms = blk_fall_interval(st);
    if (!blk_fits(st, st->cur_p, st->cur_r, st->cur_x, st->cur_y)) {
        st->blk_over = true;
        st->over_guard_ms = 450u;
    }
}

static void reset_blocks(arcade_state_t *st)
{
    memset(st->grid, 0, sizeof(st->grid));
    /* Calm industrial starter stack (bottom 4 rows, open col 4 slot) */
    static const uint8_t k_seed_rows[4][BLK_W] = {
        {0, 0, 0, 0, 0, 0, 0, 6, 0, 0},
        {0, 2, 2, 0, 0, 0, 6, 6, 6, 0},
        {5, 2, 2, 4, 0, 3, 3, 7, 7, 1},
        {5, 5, 4, 4, 0, 3, 1, 1, 7, 1},
    };
    for (int r = 0; r < 4; r++) {
        memcpy(st->grid[BLK_H - 4 + r], k_seed_rows[r], BLK_W);
    }
    blk_refill_bag(st);
    st->cur_p = 3; /* Sage-Jade S hovering high like classic-games reference */
    st->cur_r = 0;
    st->cur_x = 3;
    st->cur_y = 1;
    st->next_p = 4; /* Warm Coral-Red Z ready in hairline NEXT box */
    st->blk_score = 0u;
    st->blk_lines = 0u;
    st->blk_combo = 0u;
    st->blk_flash_ms = 0u;
    st->blk_flash_mask = 0u;
    st->blk_over = false;
    st->blk_new_best = false;
    st->blk_drag_active = false;
    st->blk_drag_moved = false;
    st->blk_drag_acc_x = 0;
    st->blk_das_dir = 0;
    st->blk_das_ms = 0u;
    st->blk_last_ia_dir = 0;
    st->blk_last_ia_ms = 0u;
    st->fall_ms = 500u;
    st->over_guard_ms = 0u;
}

static void blk_lock(mp_ctx_t *ctx, arcade_state_t *st)
{
    uint16_t m = k_tet[st->cur_p % 7][st->cur_r & 3];
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (!(m & (uint16_t)(0x8000u >> (y * 4 + x)))) continue;
            int nx = st->cur_x + x;
            int ny = st->cur_y + y;
            if (ny >= 0 && ny < BLK_H && nx >= 0 && nx < BLK_W) {
                st->grid[ny][nx] = (uint8_t)(st->cur_p + 1);
            }
        }
    }

    int cleared = 0;
    uint16_t fmask = 0u;
    for (int r = 0; r < BLK_H; r++) {
        bool full = true;
        for (int c = 0; c < BLK_W; c++) {
            if (st->grid[r][c] == 0u) { full = false; break; }
        }
        if (full) fmask |= (uint16_t)(1u << (unsigned)r);
    }
    for (int r = BLK_H - 1; r >= 0; r--) {
        bool full = true;
        for (int c = 0; c < BLK_W; c++) {
            if (st->grid[r][c] == 0u) { full = false; break; }
        }
        if (full) {
            cleared++;
            for (int rr = r; rr > 0; rr--) {
                memcpy(st->grid[rr], st->grid[rr - 1], BLK_W);
            }
            memset(st->grid[0], 0, BLK_W);
            r++;
        }
    }

    st->blk_score += 4u;
    if (cleared > 0) {
        st->blk_combo++;
        st->blk_lines = (uint16_t)(st->blk_lines + (uint16_t)cleared);
        st->blk_score += (uint32_t)(cleared * cleared * 100 * (int)st->blk_combo);
        st->blk_flash_ms = 240u;
        st->blk_flash_mask = fmask;
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    } else {
        st->blk_combo = 0u;
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }

    arc_commit_score(ctx, 0u, st->blk_score, &st->blk_new_best);

    blk_spawn(st);
    if (st->blk_over) {
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    }
}

static void blk_try_rotate(mp_ctx_t *ctx, arcade_state_t *st)
{
    if (st->blk_over) return;
    int nr = (st->cur_r + 1) & 3;
    static const int8_t k_kicks[9][2] = {
        {0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}, {-1, -1}, {1, -1}, {0, -2}
    };
    for (int i = 0; i < 9; i++) {
        int nx = st->cur_x + k_kicks[i][0];
        int ny = st->cur_y + k_kicks[i][1];
        if (blk_fits(st, st->cur_p, nr, nx, ny)) {
            st->cur_r = nr;
            st->cur_x = nx;
            st->cur_y = ny;
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    }
}

static void blk_hard_drop(mp_ctx_t *ctx, arcade_state_t *st)
{
    if (st->blk_over) return;
    uint32_t dist = 0u;
    while (blk_fits(st, st->cur_p, st->cur_r, st->cur_x, st->cur_y + 1)) {
        st->cur_y++;
        dist++;
    }
    st->blk_score += dist * 2u;
    blk_lock(ctx, st);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
}

/* ============================================================================
 * TAB 1: SNAKE (18x15 Dark-Emerald Grid Arena)
 * ========================================================================== */

static bool snk_occupies(const arcade_state_t *st, int x, int y, int limit)
{
    for (int i = 0; i < limit; i++) {
        if (st->snk_x[i] == x && st->snk_y[i] == y) return true;
    }
    return false;
}

static bool snk_place_food(arcade_state_t *st)
{
    if (st->snk_len >= SNK_W * SNK_H) return false;
    for (int tries = 0; tries < 80; tries++) {
        int fx = (int)(arc_rng(st) % (uint32_t)SNK_W);
        int fy = (int)(arc_rng(st) % (uint32_t)SNK_H);
        if (!snk_occupies(st, fx, fy, st->snk_len)) {
            st->food_x = (int8_t)fx;
            st->food_y = (int8_t)fy;
            return true;
        }
    }
    for (int y = 0; y < SNK_H; y++) {
        for (int x = 0; x < SNK_W; x++) {
            if (!snk_occupies(st, x, y, st->snk_len)) {
                st->food_x = (int8_t)x;
                st->food_y = (int8_t)y;
                return true;
            }
        }
    }
    return false;
}

static void reset_snake(arcade_state_t *st)
{
    st->snk_len = 4;
    for (int i = 0; i < st->snk_len; i++) {
        st->snk_x[i] = (int8_t)(8 - i);
        st->snk_y[i] = 7;
    }
    st->snk_dx = 1;
    st->snk_dy = 0;
    st->snk_qlen = 0u;
    st->food_x = 13;
    st->food_y = 7;
    st->snk_step_ms = 215u;
    st->snk_score = 0u;
    st->snk_eat_fx_ms = 0u;
    st->snk_started = false;
    st->snk_over = false;
    st->snk_won = false;
    st->snk_new_best = false;
    st->over_guard_ms = 0u;
}

static void snk_enqueue_dir(mp_ctx_t *ctx, arcade_state_t *st, int8_t dx, int8_t dy)
{
    if (st->snk_over) return;
    if (!st->snk_started) {
        /* Reject immediate reversal into body on launch */
        if (dx == -1 && dy == 0) {
            st->snk_started = true;
            return;
        }
        st->snk_dx = dx;
        st->snk_dy = dy;
        st->snk_started = true;
        st->snk_step_ms = 120u;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    int8_t ref_dx = (st->snk_qlen > 0u) ? st->snk_qdx[st->snk_qlen - 1u] : st->snk_dx;
    int8_t ref_dy = (st->snk_qlen > 0u) ? st->snk_qdy[st->snk_qlen - 1u] : st->snk_dy;
    if ((ref_dx + dx == 0 && ref_dy + dy == 0) || (ref_dx == dx && ref_dy == dy)) return;
    if (st->snk_qlen >= 2u) return;
    st->snk_qdx[st->snk_qlen] = dx;
    st->snk_qdy[st->snk_qlen] = dy;
    st->snk_qlen++;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void snk_step(mp_ctx_t *ctx, arcade_state_t *st)
{
    if (st->snk_over || !st->snk_started) return;
    if (st->snk_qlen > 0u) {
        st->snk_dx = st->snk_qdx[0];
        st->snk_dy = st->snk_qdy[0];
        st->snk_qdx[0] = st->snk_qdx[1];
        st->snk_qdy[0] = st->snk_qdy[1];
        st->snk_qlen--;
    }

    int nx = (int)st->snk_x[0] + (int)st->snk_dx;
    int ny = (int)st->snk_y[0] + (int)st->snk_dy;
    bool ate = (nx == (int)st->food_x && ny == (int)st->food_y);
    bool hit_wall = (nx < 0 || nx >= SNK_W || ny < 0 || ny >= SNK_H);
    bool hit_self = snk_occupies(st, nx, ny, ate ? st->snk_len : st->snk_len - 1);

    if (hit_wall || hit_self) {
        st->snk_over = true;
        st->snk_won = false;
        st->over_guard_ms = 450u;
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
        return;
    }

    if (ate && st->snk_len < SNK_MAX - 1) {
        st->snk_len++;
    }
    for (int i = st->snk_len - 1; i > 0; i--) {
        st->snk_x[i] = st->snk_x[i - 1];
        st->snk_y[i] = st->snk_y[i - 1];
    }
    st->snk_x[0] = (int8_t)nx;
    st->snk_y[0] = (int8_t)ny;

    if (ate) {
        st->snk_score += 10u;
        st->snk_eat_fx_ms = 240u;
        st->snk_eat_x = (int8_t)nx;
        st->snk_eat_y = (int8_t)ny;
        arc_commit_score(ctx, 1u, st->snk_score, &st->snk_new_best);
        if (!snk_place_food(st)) {
            st->snk_over = true;
            st->snk_won = true;
            st->over_guard_ms = 450u;
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            return;
        }
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_COIN);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    }
}

/* ============================================================================
 * TAB 2: BRICKS (5x8 Warm-Industrial Brick Breaker)
 * ========================================================================== */

typedef struct {
    uint32_t base;
    uint32_t hi;
    uint32_t lo;
    uint16_t pts;
} brk_row_style_t;

static const brk_row_style_t k_brk_row[BRK_ROWS] = {
    {0xDE4A40u, 0xF68E87u, 0x73201Bu, 50u}, /* Row 0: Warm Coral-Red */
    {0xEF6524u, 0xFF9F70u, 0x82300Du, 40u}, /* Row 1: Amber-Orange */
    {0xE5AD35u, 0xF7D783u, 0x7A5915u, 30u}, /* Row 2: Matte Gold */
    {0x5EB36Eu, 0x9AD9A6u, 0x2B5C35u, 20u}, /* Row 3: Sage-Jade */
    {0xB8BDC6u, 0xEAECEFu, 0x676C75u, 15u}, /* Row 4: Titanium-Silver */
};

static void brk_spawn_sparks(arcade_state_t *st, float cx, float cy, uint16_t color)
{
    int spawned = 0;
    for (int i = 0; i < BRK_SPARK_N && spawned < 4; i++) {
        if (st->sparks[i].life_ms > 0u) continue;
        float ang = (float)(arc_rng(st) % 360u) * (3.14159265f / 180.0f);
        float spd = 72.0f + (float)(arc_rng(st) % 105u);
        st->sparks[i].x = cx;
        st->sparks[i].y = cy;
        st->sparks[i].vx = mp_cosf(ang) * spd;
        st->sparks[i].vy = mp_sinf(ang) * spd;
        st->sparks[i].color = color;
        st->sparks[i].life_ms = 230u;
        spawned++;
    }
}

static void brk_serve_ball(arcade_state_t *st)
{
    st->ball_x = st->pad_x;
    st->ball_y = (float)(BRK_PAD_Y - 24);
    float spd_scale = 1.0f + (float)(st->brk_wave > 1u ? (st->brk_wave - 1u) : 0u) * 0.08f;
    if (spd_scale > 1.45f) spd_scale = 1.45f;
    st->ball_vx = ((arc_rng(st) & 1u) ? 136.0f : -136.0f) * spd_scale;
    st->ball_vy = -220.0f * spd_scale;
    for (int i = 0; i < BRK_TRAIL_N; i++) {
        st->ball_tx[i] = st->ball_x - st->ball_vx * 0.008f * (float)i;
        st->ball_ty[i] = st->ball_y - st->ball_vy * 0.008f * (float)i;
    }
    st->ball_tcnt = 4u;
}

static void reset_bricks(arcade_state_t *st)
{
    st->pad_x = 240.0f;
    st->brk_score = 0u;
    st->brk_lives = 3u;
    st->brk_wave = 1u;
    st->brk_respawn_ms = 0u;
    st->brk_over = false;
    st->brk_new_best = false;
    st->over_guard_ms = 0u;
    for (int r = 0; r < BRK_ROWS; r++) {
        for (int c = 0; c < BRK_COLS; c++) st->bricks[r][c] = 1u;
    }
    memset(st->sparks, 0, sizeof(st->sparks));
    brk_serve_ball(st);
}

/* ============================================================================
 * TAB 3: BIRD (Midnight Pixel-City & Emerald Pipes)
 * ========================================================================== */

static float bird_gap_half(uint16_t gates)
{
    float gh = 60.0f - (float)(gates / 4u) * 2.0f;
    return mp_clampf(gh, 46.0f, 60.0f);
}

static void bird_init_pipe(arcade_state_t *st, bird_pipe_t *p, float px, float prev_gap_y)
{
    float gh = bird_gap_half(st->bird_gates);
    float min_y = (float)BIRD_ARENA_Y + 30.0f + gh;
    float max_y = (float)BIRD_GROUND_Y - 30.0f - gh;
    int delta = (int)(arc_rng(st) % 104u) - 52;
    float gy = mp_clampf(prev_gap_y + (float)delta, min_y, max_y);
    int goff = ((arc_rng(st) & 1u) ? 20 : -20);

    p->x = px;
    p->gap_y = gy;
    p->gap_half = gh;
    p->gem_y = mp_clampf(gy + (float)goff, gy - gh + 20.0f, gy + gh - 20.0f);
    p->passed = false;
    p->gem_taken = false;
    p->id = st->bird_next_id++;
}

static void reset_bird(arcade_state_t *st)
{
    st->bird_phase = 0u; /* Ready hover with live pipes visible */
    st->bird_y = BIRD_HOVER_Y;
    st->bird_vy = 0.0f;
    st->bird_world_x = 0.0f;
    st->bird_wing_t = 0.0f;
    st->bird_flap_fx_ms = 0u;
    st->bird_pop_ms = 0u;
    st->bird_pop_kind = 0u;
    st->bird_next_id = 1u;
    st->bird_hit_id = -1;
    st->bird_score = 0u;
    st->bird_gates = 0u;
    st->bird_gems = 0u;
    st->bird_new_best = false;
    st->over_guard_ms = 0u;
    st->bird_boot_flapped = false;

    static const float k_init_gy[BIRD_PIPE_N] = {246.0f, 212.0f, 268.0f, 224.0f};
    for (int i = 0; i < BIRD_PIPE_N; i++) {
        st->pipes[i].x = 264.0f + (float)i * BIRD_PIPE_GAP_X;
        st->pipes[i].gap_y = k_init_gy[i];
        st->pipes[i].gap_half = 60.0f;
        st->pipes[i].gem_y = k_init_gy[i] + ((i & 1) ? -20.0f : 18.0f);
        st->pipes[i].passed = false;
        st->pipes[i].gem_taken = false;
        st->pipes[i].id = st->bird_next_id++;
    }
}

static void bird_flap(mp_ctx_t *ctx, arcade_state_t *st)
{
    if (st->bird_phase == 2u) return;
    st->bird_phase = 1u;
    st->bird_vy = -218.0f;
    st->bird_flap_fx_ms = 170u;
    if (ctx && ctx->audio) mp_audio_note(ctx->audio, MP_WAVE_TRI, 340.0f, 520.0f, 75, 0.32f);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void bird_score_add(mp_ctx_t *ctx, arcade_state_t *st, uint8_t kind)
{
    st->bird_score += 1u;
    st->bird_pop_ms = 340u;
    st->bird_pop_kind = kind;
    arc_commit_score(ctx, 3u, st->bird_score, &st->bird_new_best);
    mp_audio_sfx(ctx ? ctx->audio : NULL, (kind == 2u) ? MP_SFX_COIN : MP_SFX_SUCCESS);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

/* ============================================================================
 * LIFECYCLE & TICK
 * ========================================================================== */

static void reset_active_tab(arcade_state_t *st)
{
    st->over_guard_ms = 0u;
    if (st->tab == 0u) reset_blocks(st);
    else if (st->tab == 1u) reset_snake(st);
    else if (st->tab == 2u) reset_bricks(st);
    else reset_bird(st);
}

static void arc_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    arcade_state_t *st = (arcade_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->tab = (tab <= 3u) ? tab : ((ctx && ctx->initial_tab <= 3u) ? ctx->initial_tab : 0u);
    uint32_t seed_t = ctx ? ctx->now_ms : 1u;
    st->rng = (seed_t ^ 0xA4CADE51u) | 1u;
    reset_blocks(st);
    reset_snake(st);
    reset_bricks(st);
    reset_bird(st);
}

static void arc_exit(mp_ctx_t *ctx, void *state)
{
    arcade_state_t *st = (arcade_state_t *)state;
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
    if (!st) return;
    st->blk_drag_active = false;
    st->blk_drag_moved = false;
    st->bird_boot_flapped = false;
    st->joy_latched_x = 0;
    st->joy_latched_y = 0;
    st->ia_chord_latched = false;
    st->ia_chord_cd_ms = 0u;
    st->blk_das_dir = 0;
    st->blk_das_ms = 0u;
    st->blk_last_ia_dir = 0;
    st->blk_last_ia_ms = 0u;
    arc_commit_score(ctx, 0u, st->blk_score, &st->blk_new_best);
    arc_commit_score(ctx, 1u, st->snk_score, &st->snk_new_best);
    arc_commit_score(ctx, 2u, st->brk_score, &st->brk_new_best);
    arc_commit_score(ctx, 3u, st->bird_score, &st->bird_new_best);
}

static void arc_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    arcade_state_t *st = (arcade_state_t *)state;
    if (!st || dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;
    float dt = (float)dt_ms * 0.001f;
    st->anim_t += dt;
    if (st->anim_t > 6283.0f) st->anim_t -= 6283.0f;

    if (st->over_guard_ms > 0u) {
        st->over_guard_ms = (dt_ms >= st->over_guard_ms)
                                ? 0u
                                : (uint16_t)(st->over_guard_ms - dt_ms);
    }
    if (st->ia_chord_cd_ms > 0u) {
        st->ia_chord_cd_ms = (dt_ms >= st->ia_chord_cd_ms)
                                 ? 0u
                                 : (uint16_t)(st->ia_chord_cd_ms - dt_ms);
    }
    if (st->blk_last_ia_ms > 0u) {
        st->blk_last_ia_ms = (dt_ms >= st->blk_last_ia_ms)
                                 ? 0u
                                 : (uint16_t)(st->blk_last_ia_ms - dt_ms);
        if (st->blk_last_ia_ms == 0u) st->blk_last_ia_dir = 0;
    }

    const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
    if (sen && sen->interact_ready) {
        bool kl = sen->interact_key_l;
        bool kr = sen->interact_key_r;
        if (!kl && !kr) {
            st->ia_chord_latched = false;
            st->blk_das_dir = 0;
            st->blk_das_ms = 0u;
        } else if (kl && kr) {
            st->blk_das_dir = 0;
            st->blk_das_ms = 0u;
            if (!st->ia_chord_latched && st->ia_chord_cd_ms == 0u) {
                st->ia_chord_latched = true;
                st->ia_chord_cd_ms = 240u;
                if (st->tab == 0u) {
                    if (st->blk_over) {
                        if (st->over_guard_ms == 0u) {
                            reset_blocks(st);
                            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                        }
                    } else {
                        /* Undo brief staggered 1-col jitter when both thumbs land within 85ms */
                        if (st->blk_last_ia_ms > 0u && st->blk_last_ia_dir != 0) {
                            int ux = st->cur_x - st->blk_last_ia_dir;
                            if (blk_fits(st, st->cur_p, st->cur_r, ux, st->cur_y)) {
                                st->cur_x = ux;
                            }
                            st->blk_last_ia_ms = 0u;
                            st->blk_last_ia_dir = 0;
                        }
                        blk_try_rotate(ctx, st);
                    }
                } else if (st->tab == 2u) {
                    if (st->brk_over) {
                        if (st->over_guard_ms == 0u) {
                            reset_bricks(st);
                            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                        }
                    } else if (st->brk_respawn_ms > 0u) {
                        st->brk_respawn_ms = 0u;
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    } else if (ctx && ctx->pause_app) {
                        ctx->pause_app(ctx);
                    }
                }
            }
        } else if (!st->ia_chord_latched && st->tab == 0u && !st->blk_over) {
            /* Blocks smooth DAS (165ms) + ARR (56ms) continuous hold-shift */
            int8_t dir = kr ? 1 : -1;
            if (dir != st->blk_das_dir) {
                st->blk_das_dir = dir;
                st->blk_das_ms = 165u;
            } else if (st->blk_das_ms <= dt_ms) {
                st->blk_das_ms = 56u;
                if (blk_fits(st, st->cur_p, st->cur_r, st->cur_x + dir, st->cur_y)) {
                    st->cur_x += dir;
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            } else {
                st->blk_das_ms = (uint16_t)(st->blk_das_ms - dt_ms);
            }
        }
    } else {
        st->ia_chord_latched = false;
        st->blk_das_dir = 0;
        st->blk_das_ms = 0u;
    }
    if (sen && sen->joystick_ready && st->tab != 2u) {
        if (arc_absi((int)sen->joy_x) <= 25 && arc_absi((int)sen->joy_y) <= 25) {
            st->joy_latched_x = 0;
            st->joy_latched_y = 0;
        } else if (st->joy_latched_x == 0 && st->joy_latched_y == 0) {
            int jx = (sen->joy_x >= 45) ? 1 : ((sen->joy_x <= -45) ? -1 : 0);
            int jy = (sen->joy_y >= 45) ? 1 : ((sen->joy_y <= -45) ? -1 : 0);
            if (st->tab == 0u && !st->blk_over) {
                if (arc_absi((int)sen->joy_x) >= arc_absi((int)sen->joy_y) && jx != 0) {
                    st->joy_latched_x = (int8_t)jx;
                    if (blk_fits(st, st->cur_p, st->cur_r, st->cur_x + jx, st->cur_y)) {
                        st->cur_x += jx;
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    }
                } else if (jy == -1) {
                    st->joy_latched_y = -1;
                    blk_try_rotate(ctx, st);
                } else if (jy == 1) {
                    st->joy_latched_y = 1;
                    if (blk_fits(st, st->cur_p, st->cur_r, st->cur_x, st->cur_y + 1)) {
                        st->cur_y++;
                        st->blk_score += 1u;
                        arc_commit_score(ctx, 0u, st->blk_score, &st->blk_new_best);
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    }
                }
            } else if (st->tab == 1u && !st->snk_over) {
                if (arc_absi((int)sen->joy_x) >= arc_absi((int)sen->joy_y) && jx != 0) {
                    st->joy_latched_x = (int8_t)jx;
                    snk_enqueue_dir(ctx, st, (int8_t)jx, 0);
                } else if (jy != 0) {
                    st->joy_latched_y = (int8_t)jy;
                    snk_enqueue_dir(ctx, st, 0, (int8_t)jy);
                }
            } else if (st->tab == 3u && st->bird_phase != 2u && jy == -1) {
                st->joy_latched_y = -1;
                bird_flap(ctx, st);
            }
        }
    }

    if (st->tab == 0u) {
        if (st->blk_flash_ms > 0u) {
            st->blk_flash_ms = (dt_ms >= st->blk_flash_ms)
                                   ? 0u
                                   : (uint16_t)(st->blk_flash_ms - dt_ms);
        }
        if (!st->blk_over) {
            if (st->fall_ms <= dt_ms) {
                st->fall_ms = blk_fall_interval(st);
                if (blk_fits(st, st->cur_p, st->cur_r, st->cur_x, st->cur_y + 1)) {
                    st->cur_y++;
                } else {
                    blk_lock(ctx, st);
                }
            } else {
                st->fall_ms -= dt_ms;
            }
        }
    } else if (st->tab == 1u) {
        if (st->snk_eat_fx_ms > 0u) {
            st->snk_eat_fx_ms = (dt_ms >= st->snk_eat_fx_ms)
                                    ? 0u
                                    : (uint16_t)(st->snk_eat_fx_ms - dt_ms);
        }
        if (!st->snk_over && st->snk_started) {
            if (st->snk_step_ms <= dt_ms) {
                uint32_t step = 215u;
                uint32_t accel = (st->snk_score / 20u) * 10u;
                step = (accel >= 95u) ? 120u : (step - accel);
                st->snk_step_ms = step;
                snk_step(ctx, st);
            } else {
                st->snk_step_ms -= dt_ms;
            }
        }
    } else if (st->tab == 2u) {
        for (int i = 0; i < BRK_SPARK_N; i++) {
            if (st->sparks[i].life_ms == 0u) continue;
            st->sparks[i].x += st->sparks[i].vx * dt;
            st->sparks[i].y += st->sparks[i].vy * dt;
            st->sparks[i].vy += 280.0f * dt;
            st->sparks[i].life_ms = (dt_ms >= st->sparks[i].life_ms)
                                        ? 0u
                                        : (uint16_t)(st->sparks[i].life_ms - dt_ms);
        }
        if (st->brk_over) return;

        if (sen && sen->imu_valid && arc_absf(sen->roll_deg) > 4.0f) {
            st->pad_x = mp_clampf(st->pad_x + sen->roll_deg * 8.5f * dt, 80.0f, 400.0f);
        }
        if (sen && sen->joystick_ready && sen->joy_x != 0) {
            st->pad_x = mp_clampf(st->pad_x + (float)sen->joy_x * 3.4f * dt, 80.0f, 400.0f);
        }
        if (sen && sen->interact_ready && !st->ia_chord_latched) {
            if (sen->interact_key_l && !sen->interact_key_r) {
                st->pad_x = mp_clampf(st->pad_x - 320.0f * dt, 80.0f, 400.0f);
            } else if (sen->interact_key_r && !sen->interact_key_l) {
                st->pad_x = mp_clampf(st->pad_x + 320.0f * dt, 80.0f, 400.0f);
            }
        }

        if (st->brk_respawn_ms > 0u) {
            st->brk_respawn_ms = (dt_ms >= st->brk_respawn_ms)
                                     ? 0u
                                     : (uint16_t)(st->brk_respawn_ms - dt_ms);
            st->ball_x = st->pad_x;
            st->ball_y = (float)(BRK_PAD_Y - 18);
            return;
        }

        for (int i = BRK_TRAIL_N - 1; i > 0; i--) {
            st->ball_tx[i] = st->ball_tx[i - 1];
            st->ball_ty[i] = st->ball_ty[i - 1];
        }
        st->ball_tx[0] = st->ball_x;
        st->ball_ty[0] = st->ball_y;
        if (st->ball_tcnt < BRK_TRAIL_N) st->ball_tcnt++;

        /* Sub-step at <=16ms to prevent brick tunneling and double-hit trapping */
        int steps = 1;
        while (steps < 4 && dt / (float)steps > 0.016f) steps++;
        float sub_dt = dt / (float)steps;

        for (int sub = 0; sub < steps; sub++) {
            st->ball_x += st->ball_vx * sub_dt;
            st->ball_y += st->ball_vy * sub_dt;

            if (st->ball_x < (float)(BRK_ARENA_X + 10)) {
                st->ball_x = (float)(BRK_ARENA_X + 10);
                st->ball_vx = arc_absf(st->ball_vx);
            }
            if (st->ball_x > (float)(BRK_ARENA_X + BRK_ARENA_W - 10)) {
                st->ball_x = (float)(BRK_ARENA_X + BRK_ARENA_W - 10);
                st->ball_vx = -arc_absf(st->ball_vx);
            }
            if (st->ball_y < (float)(BRK_ARENA_Y + 10)) {
                st->ball_y = (float)(BRK_ARENA_Y + 10);
                st->ball_vy = arc_absf(st->ball_vy);
            }

            /* Missed paddle -> lose life */
            if (st->ball_y > (float)(BRK_ARENA_Y + BRK_ARENA_H - 6)) {
                if (st->brk_lives > 1u) {
                    st->brk_lives--;
                    st->brk_respawn_ms = 550u;
                    brk_serve_ball(st);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                } else {
                    st->brk_lives = 0u;
                    st->brk_over = true;
                    st->over_guard_ms = 450u;
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                }
                return;
            }

            /* Paddle collision */
            if (st->ball_vy > 0.0f &&
                st->ball_y >= (float)(BRK_PAD_Y - 10) &&
                st->ball_y <= (float)(BRK_PAD_Y + 8) &&
                arc_absf(st->ball_x - st->pad_x) <= (BRK_PAD_HALF + 6.5f)) {
                st->ball_y = (float)(BRK_PAD_Y - 10);
                st->ball_vy = -arc_absf(st->ball_vy);
                float offset = mp_clampf((st->ball_x - st->pad_x) / BRK_PAD_HALF, -1.0f, 1.0f);
                st->ball_vx = offset * 245.0f;
                if (arc_absf(st->ball_vx) < 38.0f) {
                    st->ball_vx = (offset >= 0.0f) ? 38.0f : -38.0f;
                }
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }

            /* 5x8 Brick circle-vs-rect collision (r = 7.0f) with clean separation */
            int rem_bricks = 0;
            bool hit_brick = false;
            for (int r = 0; r < BRK_ROWS; r++) {
                for (int c = 0; c < BRK_COLS; c++) {
                    if (st->bricks[r][c] == 0u) continue;
                    rem_bricks++;
                    if (hit_brick) continue;
                    float bx0 = (float)(BRK_WALL_X0 + c * BRK_CELL_W);
                    float by0 = (float)(BRK_WALL_Y0 + r * BRK_CELL_H);
                    float bx1 = bx0 + (float)BRK_BRICK_W;
                    float by1 = by0 + (float)BRK_BRICK_H;
                    float cx = mp_clampf(st->ball_x, bx0, bx1);
                    float cy = mp_clampf(st->ball_y, by0, by1);
                    float dx = st->ball_x - cx;
                    float dy = st->ball_y - cy;
                    if (dx * dx + dy * dy <= 49.0f) {
                        st->bricks[r][c]--;
                        if (st->bricks[r][c] == 0u) rem_bricks--;
                        hit_brick = true;
                        if (dx == 0.0f && dy == 0.0f) {
                            float pl = st->ball_x - bx0;
                            float pr = bx1 - st->ball_x;
                            float pt = st->ball_y - by0;
                            float pb = by1 - st->ball_y;
                            float mx = (pl < pr) ? pl : pr;
                            float my = (pt < pb) ? pt : pb;
                            if (mx < my) {
                                st->ball_x = (pl < pr) ? (bx0 - 7.2f) : (bx1 + 7.2f);
                                st->ball_vx = (pl < pr) ? -arc_absf(st->ball_vx) : arc_absf(st->ball_vx);
                            } else {
                                st->ball_y = (pt < pb) ? (by0 - 7.2f) : (by1 + 7.2f);
                                st->ball_vy = (pt < pb) ? -arc_absf(st->ball_vy) : arc_absf(st->ball_vy);
                            }
                        } else if (arc_absf(dx) > arc_absf(dy)) {
                            st->ball_x = (dx >= 0.0f) ? (bx1 + 7.2f) : (bx0 - 7.2f);
                            st->ball_vx = (dx >= 0.0f) ? arc_absf(st->ball_vx) : -arc_absf(st->ball_vx);
                        } else {
                            st->ball_y = (dy >= 0.0f) ? (by1 + 7.2f) : (by0 - 7.2f);
                            st->ball_vy = (dy >= 0.0f) ? arc_absf(st->ball_vy) : -arc_absf(st->ball_vy);
                        }
                        st->brk_score += k_brk_row[r].pts;
                        brk_spawn_sparks(st, (bx0 + bx1) * 0.5f, (by0 + by1) * 0.5f,
                                         mp_rgb565(k_brk_row[r].base));
                        arc_commit_score(ctx, 2u, st->brk_score, &st->brk_new_best);
                        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_POP);
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    }
                }
            }
            if (hit_brick && rem_bricks == 0) {
                st->brk_wave++;
                st->brk_score += 150u;
                for (int r = 0; r < BRK_ROWS; r++) {
                    for (int c = 0; c < BRK_COLS; c++) {
                        st->bricks[r][c] = (r == 0 && st->brk_wave >= 2u) ? 2u : 1u;
                    }
                }
                brk_serve_ball(st);
                arc_commit_score(ctx, 2u, st->brk_score, &st->brk_new_best);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                return;
            }
        }
    } else {
        /* Tab 3: Bird */
        if (st->bird_flap_fx_ms > 0u) {
            st->bird_flap_fx_ms = (dt_ms >= st->bird_flap_fx_ms)
                                      ? 0u
                                      : (uint16_t)(st->bird_flap_fx_ms - dt_ms);
        }
        if (st->bird_pop_ms > 0u) {
            st->bird_pop_ms = (dt_ms >= st->bird_pop_ms)
                                  ? 0u
                                  : (uint16_t)(st->bird_pop_ms - dt_ms);
        }
        if (st->bird_phase == 0u) {
            st->bird_wing_t += dt * 7.2f;
            st->bird_world_x += 30.0f * dt;
            st->bird_y = BIRD_HOVER_Y + mp_sinf(st->anim_t * 3.4f) * 8.0f;
            return;
        }
        if (st->bird_phase != 1u) return;

        st->bird_wing_t += dt * ((st->bird_flap_fx_ms > 0u) ? 17.0f : 8.5f);
        float spd = 104.0f + (float)(st->bird_gates > 16u ? 16u : st->bird_gates) * 2.5f;
        st->bird_world_x += spd * dt;
        st->bird_vy += 560.0f * dt;
        if (st->bird_vy > 340.0f) st->bird_vy = 340.0f;
        st->bird_y += st->bird_vy * dt;

        float farthest_x = st->pipes[0].x;
        float farthest_gy = st->pipes[0].gap_y;
        for (int i = 0; i < BIRD_PIPE_N; i++) {
            st->pipes[i].x -= spd * dt;
            if (st->pipes[i].x > farthest_x) {
                farthest_x = st->pipes[i].x;
                farthest_gy = st->pipes[i].gap_y;
            }
        }
        for (int i = 0; i < BIRD_PIPE_N; i++) {
            bird_pipe_t *p = &st->pipes[i];
            if (!p->passed && (p->x + BIRD_PIPE_W + 4.0f) < (BIRD_PX - 16.0f)) {
                p->passed = true;
                st->bird_gates++;
                bird_score_add(ctx, st, 1u);
            }
            if (!p->gem_taken) {
                float gx = p->x + BIRD_PIPE_W * 0.5f;
                float dx = BIRD_PX - gx;
                float dy = st->bird_y - p->gem_y;
                if (dx * dx + dy * dy <= 24.0f * 24.0f) {
                    p->gem_taken = true;
                    st->bird_gems++;
                    bird_score_add(ctx, st, 2u);
                }
            }
            if (p->x < (float)BIRD_ARENA_X - BIRD_CAP_W - 8.0f) {
                bird_init_pipe(st, p, farthest_x + BIRD_PIPE_GAP_X, farthest_gy);
                farthest_x = p->x;
                farthest_gy = p->gap_y;
            }
        }

        const float b_left = BIRD_PX - 14.0f;
        const float b_right = BIRD_PX + 15.0f;
        const float b_top = st->bird_y - 11.0f;
        const float b_bot = st->bird_y + 11.0f;
        bool crashed = false;
        if (b_top <= (float)BIRD_ARENA_Y + 4.0f || b_bot >= (float)BIRD_GROUND_Y - 2.0f) {
            crashed = true;
            st->bird_hit_id = -1;
            st->bird_y = mp_clampf(st->bird_y,
                                   (float)BIRD_ARENA_Y + 14.0f,
                                   (float)BIRD_GROUND_Y - 12.0f);
        } else {
            for (int i = 0; i < BIRD_PIPE_N; i++) {
                const bird_pipe_t *p = &st->pipes[i];
                float pl = p->x - 3.0f;
                float pr = p->x + BIRD_PIPE_W + 3.0f;
                if (b_right > pl && b_left < pr) {
                    if (b_top < p->gap_y - p->gap_half || b_bot > p->gap_y + p->gap_half) {
                        crashed = true;
                        st->bird_hit_id = (int16_t)p->id;
                        break;
                    }
                }
            }
        }
        if (crashed) {
            st->bird_phase = 2u;
            st->over_guard_ms = 450u;
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
        }
    }
}

/* ============================================================================
 * INPUT HANDLING
 * ========================================================================== */

static bool arc_hit_top_back(int x, int y)
{
    return x >= 0 && x < 92 && y >= 0 && y < ARC_TOP_H;
}

static bool arc_hit_top_restart(int x, int y)
{
    return x >= 368 && x < MP_LCD_W && y >= 0 && y < ARC_TOP_H;
}

static void arc_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    arcade_state_t *st = (arcade_state_t *)state;
    if (!st || !ev) return;

    /* Zero-latency Bird flap on DOWN / BOOT_DOWN during active hover or flight */
    if (st->tab == 3u) {
        if (ev->type == MP_INP_BOOT_DOWN) {
            st->bird_boot_flapped = false;
            if (st->bird_phase != 2u) {
                bird_flap(ctx, st);
                st->bird_boot_flapped = true;
            }
            return;
        }
        /* BOOT_CLICK follows BOOT_UP. Keep the latch until that click. */
        if (ev->type == MP_INP_BOOT_UP) return;
        if (ev->type == MP_INP_DOWN && st->bird_phase != 2u &&
            ev->y >= ARC_PLAY_Y0 && ev->y < ARC_PLAY_Y1) {
            bird_flap(ctx, st);
            return;
        }
    }

    /* Blocks smooth direct horizontal drag inside playfield (reset stale drag flag on ANY DOWN) */
    if (st->tab == 0u) {
        if (ev->type == MP_INP_DOWN) {
            st->blk_drag_moved = false;
            if (!st->blk_over &&
                mp_ui_hit_rect(ev->x, ev->y, BLK_WELL_X - 8, BLK_WELL_Y,
                               BLK_WELL_W + 16, BLK_WELL_H)) {
                st->blk_drag_active = true;
                st->blk_drag_acc_x = ev->x;
                return;
            }
            st->blk_drag_active = false;
        }
        if (ev->type == MP_INP_MOVE && !st->blk_over && st->blk_drag_active) {
            while ((int)ev->x - (int)st->blk_drag_acc_x >= BLK_CS) {
                st->blk_drag_acc_x = (int16_t)(st->blk_drag_acc_x + BLK_CS);
                if (blk_fits(st, st->cur_p, st->cur_r, st->cur_x + 1, st->cur_y)) {
                    st->cur_x++;
                    st->blk_drag_moved = true;
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            while ((int)ev->x - (int)st->blk_drag_acc_x <= -BLK_CS) {
                st->blk_drag_acc_x = (int16_t)(st->blk_drag_acc_x - BLK_CS);
                if (blk_fits(st, st->cur_p, st->cur_r, st->cur_x - 1, st->cur_y)) {
                    st->cur_x--;
                    st->blk_drag_moved = true;
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        }
        if (ev->type == MP_INP_UP && st->blk_drag_active) {
            st->blk_drag_active = false;
            return;
        }
    }

    /* Physical BOOT click actions */
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            if (st->blk_over) {
                if (st->over_guard_ms == 0u) {
                    reset_blocks(st);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else {
                blk_hard_drop(ctx, st);
            }
        } else if (st->tab == 1u) {
            if (st->snk_over) {
                if (st->over_guard_ms == 0u) {
                    reset_snake(st);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else if (!st->snk_started) {
                st->snk_started = true;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else {
                int8_t ndx = -st->snk_dy;
                int8_t ndy = st->snk_dx;
                snk_enqueue_dir(ctx, st, ndx, ndy);
            }
        } else if (st->tab == 2u) {
            if (st->brk_over) {
                if (st->over_guard_ms == 0u) {
                    reset_bricks(st);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else if (st->brk_respawn_ms > 0u) {
                st->brk_respawn_ms = 0u;
            }
        } else {
            if (st->bird_phase == 2u) {
                if (st->over_guard_ms == 0u) {
                    reset_bird(st);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else if (!st->bird_boot_flapped) {
                bird_flap(ctx, st);
            }
            st->bird_boot_flapped = false;
        }
        return;
    }

    /* Hardware interaction keys */
    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        bool right = (ev->type == MP_INP_INTERACT_RIGHT);
        bool both_held = (ctx && ctx->sensors &&
                          ctx->sensors->interact_key_l && ctx->sensors->interact_key_r);
        if (st->tab == 0u) {
            if (both_held) {
                /* L+R chord rotates cleanly in arc_tick */
                return;
            }
            if (st->blk_over) {
                if (st->over_guard_ms == 0u) {
                    reset_blocks(st);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else {
                int8_t dir = right ? 1 : -1;
                int nx = st->cur_x + dir;
                if (blk_fits(st, st->cur_p, st->cur_r, nx, st->cur_y)) {
                    st->cur_x = nx;
                    st->blk_last_ia_dir = dir;
                    st->blk_last_ia_ms = 85u;
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
                st->blk_das_dir = dir;
                st->blk_das_ms = 165u;
            }
        } else if (st->tab == 1u) {
            if (st->snk_over) {
                if (st->over_guard_ms == 0u) {
                    reset_snake(st);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else {
                int8_t ref_dx = (st->snk_qlen > 0u) ? st->snk_qdx[st->snk_qlen - 1u] : st->snk_dx;
                int8_t ref_dy = (st->snk_qlen > 0u) ? st->snk_qdy[st->snk_qlen - 1u] : st->snk_dy;
                int8_t ndx = right ? (int8_t)(-ref_dy) : ref_dy;
                int8_t ndy = right ? ref_dx : (int8_t)(-ref_dx);
                snk_enqueue_dir(ctx, st, ndx, ndy);
            }
        } else if (st->tab == 2u) {
            if (both_held) {
                /* L+R chord serves / pauses cleanly in arc_tick */
                return;
            }
            if (st->brk_over) {
                if (st->over_guard_ms == 0u) {
                    reset_bricks(st);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else if (st->brk_respawn_ms > 0u) {
                st->brk_respawn_ms = 0u;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            } else {
                st->pad_x = mp_clampf(st->pad_x + (right ? 18.0f : -18.0f), 80.0f, 400.0f);
            }
        } else {
            if (st->bird_phase == 2u) {
                if (st->over_guard_ms == 0u) {
                    reset_bird(st);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else {
                bird_flap(ctx, st);
            }
        }
        return;
    }

    /* Brick Breaker direct touch drag paddle tracking */
    if (st->tab == 2u && (ev->type == MP_INP_DOWN || ev->type == MP_INP_MOVE) &&
        ev->y >= ARC_PLAY_Y0 && ev->y < ARC_PLAY_Y1 && !st->brk_over) {
        st->pad_x = mp_clampf((float)ev->x, 80.0f, 400.0f);
        return;
    }

    /* Short thumb flicks finish below the shell's full swipe threshold. */
    if (st->tab == 1u && !st->snk_over && ev->type == MP_INP_UP &&
        ev->y - ev->dy >= ARC_PLAY_Y0 && ev->y - ev->dy < ARC_PLAY_Y1) {
        int x = abs(ev->dx), y = abs(ev->dy);
        if (x < MP_GESTURE_SWIPE_MIN && y < MP_GESTURE_SWIPE_MIN && (x >= 20 || y >= 20)) {
            if (x >= y) snk_enqueue_dir(ctx, st, ev->dx < 0 ? -1 : 1, 0);
            else snk_enqueue_dir(ctx, st, 0, ev->dy < 0 ? -1 : 1);
        }
        return;
    }

    /* Directional swipes for Blocks & Snake */
    if (st->tab == 0u && !st->blk_over) {
        if (ev->type == MP_INP_SWIPE_LEFT) {
            if (!st->blk_drag_moved &&
                blk_fits(st, st->cur_p, st->cur_r, st->cur_x - 1, st->cur_y)) {
                st->cur_x--;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            st->blk_drag_moved = false;
            return;
        }
        if (ev->type == MP_INP_SWIPE_RIGHT) {
            if (!st->blk_drag_moved &&
                blk_fits(st, st->cur_p, st->cur_r, st->cur_x + 1, st->cur_y)) {
                st->cur_x++;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            st->blk_drag_moved = false;
            return;
        }
        if (ev->type == MP_INP_SWIPE_UP) {
            blk_try_rotate(ctx, st);
            return;
        }
        if (ev->type == MP_INP_SWIPE_DOWN) {
            blk_hard_drop(ctx, st);
            return;
        }
    } else if (st->tab == 1u && !st->snk_over) {
        if (ev->type == MP_INP_SWIPE_LEFT)  { snk_enqueue_dir(ctx, st, -1,  0); return; }
        if (ev->type == MP_INP_SWIPE_RIGHT) { snk_enqueue_dir(ctx, st,  1,  0); return; }
        if (ev->type == MP_INP_SWIPE_UP)    { snk_enqueue_dir(ctx, st,  0, -1); return; }
        if (ev->type == MP_INP_SWIPE_DOWN)  { snk_enqueue_dir(ctx, st,  0,  1); return; }
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Slim minimalist top bar navigation & restart */
    if (arc_hit_top_back(ev->x, ev->y)) {
        st->blk_drag_active = false;
        st->blk_drag_moved = false;
        st->bird_boot_flapped = false;
        if (ctx && ctx->pause_app) ctx->pause_app(ctx);
        else if (ctx && ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (arc_hit_top_restart(ev->x, ev->y)) {
        reset_active_tab(st);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }

    /* Slim flat bottom 4-tab switcher */
    int t = mp_compact_tab_at(ev->x, ev->y, 4);
    if (t >= 0) {
        st->tab = (uint8_t)t;
        st->blk_drag_active = false;
        st->blk_drag_moved = false;
        st->over_guard_ms = 0u;
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (ev->y < ARC_PLAY_Y0 || ev->y >= ARC_PLAY_Y1) return;

    /* Per-game tap controls */
    if (st->tab == 0u) {
        if (st->blk_over) {
            if (st->over_guard_ms == 0u && mp_ui_hit_rect(ev->x, ev->y, 102, 258, 276, 58)) {
                reset_blocks(st);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        /* Tapping bottom-right gesture area triggers clean hard-drop */
        if (mp_ui_hit_rect(ev->x, ev->y, BLK_SIDE_X - 4, 304, 158, 128)) {
            blk_hard_drop(ctx, st);
            return;
        }
        /* Tapping anywhere in the well rotates cleanly (TAP ROTATE) */
        if (mp_ui_hit_rect(ev->x, ev->y, BLK_WELL_X - 6, BLK_WELL_Y,
                           BLK_WELL_W + 12, BLK_WELL_H)) {
            blk_try_rotate(ctx, st);
        }
    } else if (st->tab == 1u) {
        if (st->snk_over) {
            if (st->over_guard_ms == 0u && mp_ui_hit_rect(ev->x, ev->y, 102, 258, 276, 58)) {
                reset_snake(st);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        if (!st->snk_started) {
            st->snk_started = true;
            st->snk_step_ms = 120u;
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        int hx = SNK_GX0 + (int)st->snk_x[0] * SNK_CS + SNK_CS / 2;
        int hy = SNK_GY0 + (int)st->snk_y[0] * SNK_CS + SNK_CS / 2;
        if (st->snk_dx != 0) {
            snk_enqueue_dir(ctx, st, 0, (ev->y < hy) ? -1 : 1);
        } else {
            snk_enqueue_dir(ctx, st, (ev->x < hx) ? -1 : 1, 0);
        }
    } else if (st->tab == 2u) {
        if (st->brk_over) {
            if (st->over_guard_ms == 0u && mp_ui_hit_rect(ev->x, ev->y, 102, 258, 276, 58)) {
                reset_bricks(st);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
        } else if (st->brk_respawn_ms > 0u) {
            st->brk_respawn_ms = 0u;
        }
    } else if (st->tab == 3u && st->bird_phase == 2u) {
        if (st->over_guard_ms == 0u && mp_ui_hit_rect(ev->x, ev->y, 102, 258, 276, 58)) {
            reset_bird(st);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    }
}

/* ============================================================================
 * SHARED INDUSTRIAL RENDER HELPERS
 * ========================================================================== */

static void draw_ind_block_cell(mp_canvas_t *fb, int x, int y, int sz, int r,
                                const blk_style_t *bs, bool falling)
{
    uint16_t c_fill = mp_rgb565(falling ? bs->live : bs->fixed);
    uint16_t c_hi = mp_rgb565(bs->hi);
    uint16_t c_lo = mp_rgb565(bs->lo);

    mp_gfx_fill_round_rect(fb, x, y, sz, sz, r, c_fill);
    if (sz >= 10) {
        /* Crisp 1px top inner chamfer + subtle 1px bottom shade */
        mp_gfx_hline(fb, x + 3, y + 1, sz - 6, c_hi, falling ? 145 : 90);
        mp_gfx_hline(fb, x + 3, y + sz - 2, sz - 6, c_lo, 145);
    }
    if (falling) {
        mp_gfx_stroke_round_rect(fb, x, y, sz, sz, r, 1, mp_rgb565(bs->edge), 150);
    }
}

static void draw_ghost_cell(mp_canvas_t *fb, int x, int y, int sz)
{
    /* Whisper-warm recessed tint + thin 1px dashed warm-grey outline (alpha 80) */
    uint16_t c_tint = mp_rgb565(0x5D2812u);
    uint16_t c_dash = mp_rgb565(0xE0DAD6u);
    const uint8_t da = 80u;

    mp_gfx_fill_round_rect_a(fb, x + 1, y + 1, sz - 2, sz - 2, 3, c_tint, 38);

    /* Crisp 4px dashes / 3px gaps around all 4 edges */
    for (int d = 2; d < sz - 2; d += 7) {
        int seg = (d + 4 <= sz - 2) ? 4 : (sz - 2 - d);
        if (seg <= 0) break;
        mp_gfx_hline(fb, x + d, y, seg, c_dash, da);
        mp_gfx_hline(fb, x + d, y + sz - 1, seg, c_dash, da);
        mp_gfx_vline(fb, x, y + d, seg, c_dash, da);
        mp_gfx_vline(fb, x + sz - 1, y + d, seg, c_dash, da);
    }
}

static void mask_round_corners(mp_canvas_t *fb, int x, int y, int w, int h, int r, uint16_t bg)
{
    float rf = (float)r - 0.5f;
    float r2 = rf * rf;
    for (int dy = 0; dy < r; dy++) {
        float fy = (float)(r - 1 - dy) + 0.5f;
        for (int dx = 0; dx < r; dx++) {
            float fx = (float)(r - 1 - dx) + 0.5f;
            if (fx * fx + fy * fy > r2) {
                mp_gfx_pixel(fb, x + dx, y + dy, bg, 255);
                mp_gfx_pixel(fb, x + w - 1 - dx, y + dy, bg, 255);
                mp_gfx_pixel(fb, x + dx, y + h - 1 - dy, bg, 255);
                mp_gfx_pixel(fb, x + w - 1 - dx, y + h - 1 - dy, bg, 255);
            }
        }
    }
}

static void draw_micro_key_badge(mp_canvas_t *fb, int x, int y, bool is_r, bool pressed)
{
    uint16_t bg = pressed ? MP_C_ORANGE : mp_rgb565(0x181A1Eu);
    uint16_t bd = pressed ? MP_C_WARN   : mp_rgb565(0x464A52u);
    uint16_t fg = pressed ? MP_C_WHITE  : mp_rgb565(0x8C9098u);
    mp_gfx_fill_round_rect(fb, x, y, 16, 16, 5, bg);
    mp_gfx_stroke_round_rect(fb, x, y, 16, 16, 5, 1, bd, pressed ? 255u : 190u);
    if (!is_r) {
        /* Crisp 5x7 micro 'L' */
        mp_gfx_vline(fb, x + 6, y + 4, 8, fg, 255u);
        mp_gfx_hline(fb, x + 6, y + 11, 5, fg, 255u);
    } else {
        /* Crisp 5x7 micro 'R' */
        mp_gfx_vline(fb, x + 5, y + 4, 8, fg, 255u);
        mp_gfx_hline(fb, x + 5, y + 4, 5, fg, 255u);
        mp_gfx_hline(fb, x + 5, y + 8, 5, fg, 255u);
        mp_gfx_vline(fb, x + 10, y + 5, 3, fg, 255u);
        mp_gfx_pixel(fb, x + 9, y + 9, fg, 255u);
        mp_gfx_pixel(fb, x + 10, y + 10, fg, 255u);
        mp_gfx_pixel(fb, x + 10, y + 11, fg, 255u);
    }
}

static void draw_minimal_header(mp_canvas_t *fb, const mp_ctx_t *ctx,
                                const char *title, const char *right_text)
{
    /* Thin minimalist '<' back chevron centered at (32, 26) */
    mp_gfx_line(fb, 36.0f, 18.0f, 28.0f, 26.0f, 2.0f, MP_C_WHITE, 245);
    mp_gfx_line(fb, 28.0f, 26.0f, 36.0f, 34.0f, 2.0f, MP_C_WHITE, 245);

    /* Restrained micro L / R hardware key indicator dots when Interaction board attached */
    if (ctx && ctx->sensors && ctx->sensors->interact_ready) {
        draw_micro_key_badge(fb, 58, 18, false, ctx->sensors->interact_key_l);
        draw_micro_key_badge(fb, 78, 18, true,  ctx->sensors->interact_key_r);
    }

    /* Clean centered game title */
    if (title) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 102, 13, 276, MP_ALIGN_CENTER,
                             title, MP_C_TEXT, 255);
    }

    /* Plain right-side restart label (zero bordered pills) */
    if (right_text) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 368, 17, 78, MP_ALIGN_RIGHT,
                             right_text, MP_C_GRAY3, 255);
    }
}

static void draw_game_over_sheet(mp_canvas_t *fb, bool en, const char *title,
                                 uint32_t score, uint32_t best, bool new_best)
{
    mp_gfx_fill_rect_a(fb, 0, ARC_PLAY_Y0, MP_LCD_W, ARC_PLAY_Y1 - ARC_PLAY_Y0, MP_C_BG, 145);

    const int sx = 76;
    const int sy = 148;
    const int sw = 328;
    const int sh = 176;
    mp_gfx_fill_round_rect_a(fb, sx, sy, sw, sh, 14, mp_rgb565(0x181819u), 246);
    mp_gfx_stroke_round_rect(fb, sx, sy, sw, sh, 14, 1, mp_rgb565(0x404044u), 245);
    mp_gfx_fill_round_rect(fb, sx + 124, sy + 1, 80, 3, 1, new_best ? MP_C_WARN : MP_C_ORANGE);

    mp_font_draw_aligned(fb, MP_FONT_LG, sx + 16, sy + 16, sw - 32, MP_ALIGN_CENTER,
                         title, MP_C_WHITE, 255);

    char stat[48];
    if (en) {
        snprintf(stat, sizeof(stat), "SCORE %u  ·  BEST %u",
                 (unsigned)score, (unsigned)best);
    } else {
        snprintf(stat, sizeof(stat), "得分 %u  ·  最高 %u",
                 (unsigned)score, (unsigned)best);
    }
    mp_font_id_t stat_font = (mp_font_measure(MP_FONT_BODY, stat) <= sw - 32)
                                 ? MP_FONT_BODY
                                 : MP_FONT_SM;
    int stat_y = (stat_font == MP_FONT_BODY) ? (sy + 58) : (sy + 62);
    mp_font_draw_aligned(fb, stat_font, sx + 16, stat_y, sw - 32, MP_ALIGN_CENTER,
                         stat, new_best ? MP_C_WARN : MP_C_TEXT_TER, 255);

    if (new_best) {
        mp_font_draw_aligned(fb, MP_FONT_SM, sx + 16, sy + 90, sw - 32, MP_ALIGN_CENTER,
                             en ? "NEW RECORD" : "新记录达成", MP_C_WARN, 255);
    }

    mp_gfx_fill_round_rect(fb, sx + 34, sy + 118, sw - 68, 42, 10, MP_C_ORANGE);
    mp_font_draw_aligned(fb, MP_FONT_BODY, sx + 34, sy + 124, sw - 68, MP_ALIGN_CENTER,
                         en ? "PLAY AGAIN" : "点击重来", MP_C_WHITE, 255);
}

/* ============================================================================
 * PER-TAB RENDERERS
 * ========================================================================== */

static void render_blocks(mp_ctx_t *ctx, const arcade_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    uint32_t best_blk = arc_best_for_tab(ctx, st, 0u);

    /* 1. Wide Commanding 10x16 Industrial Playfield (x=46..286, y=54..426) */
    mp_gfx_fill_round_rect(fb, BLK_WELL_X, BLK_WELL_Y, BLK_WELL_W, BLK_WELL_H, 12,
                           mp_rgb565(0x18110Eu));

    mp_canvas_set_clip(fb, BLK_WELL_X + 1, BLK_WELL_Y + 1, BLK_WELL_W - 2, BLK_WELL_H - 2);

    /* Signature classic-games warm dark-bronze ambient radial glow */
    float gcx = (float)(BLK_WELL_X + BLK_WELL_W / 2);
    float gcy = (float)(BLK_WELL_Y + 132);
    uint16_t c_glow = mp_rgb565(0xFF4C01u);
    mp_gfx_fill_circle(fb, gcx, gcy, 152.0f, c_glow, 6);
    mp_gfx_fill_circle(fb, gcx, gcy, 118.0f, c_glow, 7);
    mp_gfx_fill_circle(fb, gcx, gcy, 86.0f, c_glow, 7);
    mp_gfx_fill_circle(fb, gcx, gcy, 54.0f, c_glow, 7);
    mp_gfx_fill_circle(fb, gcx, gcy, 28.0f, c_glow, 5);

    /* Subtle recessed #141010 lattice gridlines */
    uint16_t c_grid = mp_rgb565(0x141010u);
    for (int c = 0; c <= BLK_W; c++) {
        mp_gfx_vline(fb, BLK_GX0 + c * BLK_CS, BLK_WELL_Y, BLK_WELL_H, c_grid, 235);
    }
    for (int r = 0; r <= BLK_H; r++) {
        mp_gfx_hline(fb, BLK_WELL_X, BLK_GY0 + r * BLK_CS, BLK_WELL_W, c_grid, 235);
    }

    /* Locked stack blocks (settled calm industrial tones) */
    for (int r = 0; r < BLK_H; r++) {
        for (int c = 0; c < BLK_W; c++) {
            uint8_t v = st->grid[r][c];
            if (v == 0u) continue;
            const blk_style_t *bs = &k_blk_style[(v - 1u) % 7u];
            draw_ind_block_cell(fb, BLK_GX0 + c * BLK_CS + 1, BLK_GY0 + r * BLK_CS + 1,
                                BLK_CS - 2, 4, bs, false);
        }
    }

    /* Line-clear flash sweep */
    if (st->blk_flash_ms > 0u) {
        uint8_t fa = (uint8_t)((uint32_t)st->blk_flash_ms * 175u / 240u);
        for (int r = 0; r < BLK_H; r++) {
            if (st->blk_flash_mask & (uint16_t)(1u << (unsigned)r)) {
                mp_gfx_fill_rect_a(fb, BLK_GX0, BLK_GY0 + r * BLK_CS,
                                   BLK_W * BLK_CS, BLK_CS, MP_C_WARN, fa);
            }
        }
    }

    /* Subtle Ghost Piece + Crisp Falling Tetromino */
    if (!st->blk_over) {
        int gy = st->cur_y;
        while (blk_fits(st, st->cur_p, st->cur_r, st->cur_x, gy + 1)) gy++;

        uint16_t m = k_tet[st->cur_p % 7][st->cur_r & 3];
        const blk_style_t *bs = &k_blk_style[st->cur_p % 7];

        if (gy > st->cur_y) {
            for (int y = 0; y < 4; y++) {
                for (int x = 0; x < 4; x++) {
                    if (!(m & (uint16_t)(0x8000u >> (y * 4 + x)))) continue;
                    int nx = st->cur_x + x;
                    int gny = gy + y;
                    if (gny >= 0 && gny < BLK_H) {
                        draw_ghost_cell(fb, BLK_GX0 + nx * BLK_CS + 1,
                                        BLK_GY0 + gny * BLK_CS + 1, BLK_CS - 2);
                    }
                }
            }
        }

        for (int y = 0; y < 4; y++) {
            for (int x = 0; x < 4; x++) {
                if (!(m & (uint16_t)(0x8000u >> (y * 4 + x)))) continue;
                int nx = st->cur_x + x;
                int ny = st->cur_y + y;
                if (ny >= 0 && ny < BLK_H) {
                    draw_ind_block_cell(fb, BLK_GX0 + nx * BLK_CS + 1,
                                        BLK_GY0 + ny * BLK_CS + 1,
                                        BLK_CS - 2, 4, bs, true);
                }
            }
        }
    }

    mp_canvas_reset_clip(fb);

    /* Crisp rounded corners + warm dark-bronze #5A3326 1px hairline outer rim */
    mask_round_corners(fb, BLK_WELL_X, BLK_WELL_Y, BLK_WELL_W, BLK_WELL_H, 12, MP_C_BG);
    mp_gfx_stroke_round_rect(fb, BLK_WELL_X, BLK_WELL_Y, BLK_WELL_W, BLK_WELL_H,
                             12, 1, mp_rgb565(0x5A3326u), 245);

    /* 2. Clean, Spacious Right Sidebar (x=304..452) */
    uint16_t c_muted = mp_rgb565(0x7A7E86u);
    uint16_t c_rule = mp_rgb565(0x24262Au);
    uint16_t c_gold = mp_rgb565(0xD6A65Cu);

    /* SCORE label + large crisp white tabular number */
    mp_font_draw(fb, MP_FONT_SM, BLK_SIDE_X + 4, 54,
                 en ? "SCORE" : "得分", c_muted, 255);
    if (st->blk_combo > 1u) {
        char cb_s[32];
        snprintf(cb_s, sizeof(cb_s), "×%u", (unsigned)st->blk_combo);
        mp_font_draw_aligned(fb, MP_FONT_SM, BLK_SIDE_X + 72, 54, 72, MP_ALIGN_RIGHT,
                             cb_s, MP_C_ORANGE, 255);
    }

    char sc_s[32];
    if (st->blk_score < 1000u) {
        snprintf(sc_s, sizeof(sc_s), "%03u", (unsigned)st->blk_score);
    } else {
        snprintf(sc_s, sizeof(sc_s), "%u", (unsigned)st->blk_score);
    }
    mp_font_id_t sc_font = (mp_font_measure(MP_FONT_DISP_48, sc_s) <= 142)
                               ? MP_FONT_DISP_48
                               : MP_FONT_LG;
    int sc_y = (sc_font == MP_FONT_DISP_48) ? 74 : 82;
    mp_font_draw(fb, sc_font, BLK_SIDE_X + 4, sc_y, sc_s, MP_C_WHITE, 255);

    mp_gfx_hline(fb, BLK_SIDE_X + 4, 126, 138, c_rule, 255);

    /* LINES & BEST compact tabular readouts */
    char ln_s[32];
    char bs_s[32];
    snprintf(ln_s, sizeof(ln_s), "%02u", (unsigned)st->blk_lines);
    snprintf(bs_s, sizeof(bs_s), "%u", (unsigned)best_blk);

    mp_font_draw(fb, MP_FONT_SM, BLK_SIDE_X + 4, 134,
                 en ? "LINES" : "消行", c_muted, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, BLK_SIDE_X + 56, 129, 86, MP_ALIGN_RIGHT,
                         ln_s, MP_C_WHITE, 255);

    mp_font_draw(fb, MP_FONT_SM, BLK_SIDE_X + 4, 160,
                 en ? "BEST" : "最高", c_muted, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, BLK_SIDE_X + 56, 155, 86, MP_ALIGN_RIGHT,
                         bs_s, c_gold, 255);

    /* Minimal hairline-framed NEXT preview box (x=312, y=206, 128x88) */
    mp_font_draw(fb, MP_FONT_SM, BLK_NEXT_X, 184,
                 en ? "NEXT" : "下一个", c_muted, 255);
    mp_gfx_fill_round_rect(fb, BLK_NEXT_X, BLK_NEXT_Y, BLK_NEXT_W, BLK_NEXT_H, 10,
                           mp_rgb565(0x0E0D0Du));
    mp_gfx_stroke_round_rect(fb, BLK_NEXT_X, BLK_NEXT_Y, BLK_NEXT_W, BLK_NEXT_H, 10, 1,
                             mp_rgb565(0x3D3531u), 235);

    uint16_t nm = k_tet[st->next_p % 7][0];
    const blk_style_t *nbs = &k_blk_style[st->next_p % 7];
    int min_x = 4, max_x = 0, min_y = 4, max_y = 0;
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (nm & (uint16_t)(0x8000u >> (y * 4 + x))) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    const int ncs = 18;
    int pw = (max_x - min_x + 1) * ncs;
    int ph = (max_y - min_y + 1) * ncs;
    int ox = BLK_NEXT_X + (BLK_NEXT_W - pw) / 2;
    int oy = BLK_NEXT_Y + (BLK_NEXT_H - ph) / 2;
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (nm & (uint16_t)(0x8000u >> (y * 4 + x))) {
                draw_ind_block_cell(fb, ox + (x - min_x) * ncs + 1,
                                    oy + (y - min_y) * ncs + 1,
                                    ncs - 2, 3, nbs, false);
            }
        }
    }

    /* Quiet bottom-right gesture cues (tapping drops cleanly) */
    mp_gfx_hline(fb, BLK_NEXT_X, 310, BLK_NEXT_W, c_rule, 255);
    mp_font_draw(fb, MP_FONT_SM, BLK_NEXT_X + 2, 326,
                 en ? "DRAG · MOVE" : "拖动移动", c_muted, 255);
    mp_font_draw(fb, MP_FONT_SM, BLK_NEXT_X + 2, 356,
                 en ? "TAP · ROTATE" : "轻点旋转", c_muted, 255);
    mp_font_draw(fb, MP_FONT_SM, BLK_NEXT_X + 2, 386,
                 en ? "FLICK · DROP" : "下滑速降", c_muted, 255);
    mp_gfx_fill_circle(fb, (float)(BLK_NEXT_X + BLK_NEXT_W - 4), 395.0f, 3.0f, MP_C_ORANGE, 175);

    if (st->blk_over) {
        draw_game_over_sheet(fb, en, en ? "STACK FULL" : "堆顶结束",
                             st->blk_score, best_blk, st->blk_new_best);
    }
}

static void render_snake(mp_ctx_t *ctx, const arcade_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    uint32_t best_snk = arc_best_for_tab(ctx, st, 1u);
    uint16_t c_muted = mp_rgb565(0x7A7E86u);
    uint16_t c_gold = mp_rgb565(0xD6A65Cu);

    /* Flat typographic HUD strip (y=50..76, zero pill borders) */
    char s_sc[32];
    char s_ln[32];
    char s_bs[32];
    snprintf(s_sc, sizeof(s_sc), "%02u", (unsigned)st->snk_score);
    snprintf(s_ln, sizeof(s_ln), en ? "LENGTH %02d" : "长度 %02d", st->snk_len);
    snprintf(s_bs, sizeof(s_bs), en ? "BEST %u" : "最高 %u", (unsigned)best_snk);

    mp_font_draw(fb, MP_FONT_SM, SNK_ARENA_X + 2, 53,
                 en ? "SCORE" : "得分", c_muted, 255);
    int sc_x = SNK_ARENA_X + (en ? 66 : 44);
    mp_font_id_t sc_f = mp_ui_label_font(s_sc, 64);
    mp_font_draw(fb, sc_f, sc_x, (sc_f == MP_FONT_BODY) ? 48 : 53, s_sc, MP_C_WHITE, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 166, 53, 148, MP_ALIGN_CENTER,
                         s_ln, MP_C_GRAY3, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 320, 53, SNK_ARENA_X + SNK_ARENA_W - 320,
                         MP_ALIGN_RIGHT, s_bs, c_gold, 255);

    /* Dark-emerald grid arena (1:1 classic-games Snake) */
    mp_gfx_fill_round_rect(fb, SNK_ARENA_X, SNK_ARENA_Y, SNK_ARENA_W, SNK_ARENA_H, 14,
                           mp_rgb565(0x101411u));
    mp_canvas_set_clip(fb, SNK_ARENA_X + 1, SNK_ARENA_Y + 1,
                       SNK_ARENA_W - 2, SNK_ARENA_H - 2);

    /* Subtle centered emerald ambient glow */
    float gcx = (float)(SNK_ARENA_X + SNK_ARENA_W / 2);
    float gcy = (float)(SNK_ARENA_Y + SNK_ARENA_H / 2 - 12);
    uint16_t c_eglow = mp_rgb565(0x63C270u);
    mp_gfx_fill_circle(fb, gcx, gcy, 156.0f, c_eglow, 5);
    mp_gfx_fill_circle(fb, gcx, gcy, 114.0f, c_eglow, 6);
    mp_gfx_fill_circle(fb, gcx, gcy, 72.0f, c_eglow, 6);

    /* Subtle lattice gridlines */
    uint16_t c_grid = mp_rgb565(0x3B3C3Du);
    for (int c = 0; c <= SNK_W; c++) {
        mp_gfx_vline(fb, SNK_GX0 + c * SNK_CS, SNK_ARENA_Y, SNK_ARENA_H, c_grid, 52);
    }
    for (int r = 0; r <= SNK_H; r++) {
        mp_gfx_hline(fb, SNK_ARENA_X, SNK_GY0 + r * SNK_CS, SNK_ARENA_W, c_grid, 52);
    }

    /* Warm coral-orange apple with tiny stem (matches sim-snake-board-verified.png) */
    float pulse = 0.5f * mp_sinf(st->anim_t * 4.5f);
    float fx = (float)(SNK_GX0 + (int)st->food_x * SNK_CS) + (float)SNK_CS * 0.5f;
    float fy = (float)(SNK_GY0 + (int)st->food_y * SNK_CS) + (float)SNK_CS * 0.5f;
    mp_gfx_fill_circle(fb, fx, fy + 1.0f, 7.2f + pulse, mp_rgb565(0xFF5A2Au), 255);
    mp_gfx_fill_circle(fb, fx - 2.2f, fy - 1.5f, 1.8f, mp_rgb565(0xFFB08Fu), 210);
    mp_gfx_line(fb, fx, fy - 6.0f, fx + 2.5f, fy - 9.5f, 1.8f, mp_rgb565(0x70BA7Cu), 240);

    /* Sage-jade snake body tiles with crisp 1px #8AD194 borders */
    uint16_t c_body = mp_rgb565(0x4D8F56u);
    uint16_t c_edge = mp_rgb565(0x8AD194u);
    for (int i = st->snk_len - 1; i >= 1; i--) {
        int sx = SNK_GX0 + (int)st->snk_x[i] * SNK_CS + 1;
        int sy = SNK_GY0 + (int)st->snk_y[i] * SNK_CS + 1;
        int sz = SNK_CS - 2;
        uint8_t fade = (uint8_t)mp_clampi((i * 70) / (st->snk_len > 1 ? st->snk_len : 1), 0, 70);
        uint16_t bcol = (fade > 0u) ? mp_lerp_rgb(0x4D8F56u, 0x35693Du, fade) : c_body;
        mp_gfx_fill_round_rect(fb, sx, sy, sz, sz, 5, bcol);
        mp_gfx_stroke_round_rect(fb, sx, sy, sz, sz, 5, 1, c_edge, 215);
    }

    /* Signature ivory/cream snake head with crisp directional eye */
    int hx = SNK_GX0 + (int)st->snk_x[0] * SNK_CS + 1;
    int hy = SNK_GY0 + (int)st->snk_y[0] * SNK_CS + 1;
    int hsz = SNK_CS - 2;
    mp_gfx_fill_round_rect(fb, hx, hy, hsz, hsz, 6, mp_rgb565(0xF2EFEAu));
    mp_gfx_hline(fb, hx + 4, hy + 1, hsz - 8, MP_C_WHITE, 180);

    float hcx = (float)hx + (float)hsz * 0.5f;
    float hcy = (float)hy + (float)hsz * 0.5f;
    float ex = hcx + (float)st->snk_dx * 3.8f + ((st->snk_dx == 0) ? 3.5f : 0.0f);
    float ey = hcy + (float)st->snk_dy * 3.8f - ((st->snk_dy == 0) ? 3.5f : 0.0f);
    mp_gfx_fill_circle(fb, ex, ey, 2.3f, mp_rgb565(0x161816u), 255);

    /* Subtle eat ring feedback */
    if (st->snk_eat_fx_ms > 0u) {
        float prog = 1.0f - (float)st->snk_eat_fx_ms / 240.0f;
        float rx = (float)(SNK_GX0 + (int)st->snk_eat_x * SNK_CS) + (float)SNK_CS * 0.5f;
        float ry = (float)(SNK_GY0 + (int)st->snk_eat_y * SNK_CS) + (float)SNK_CS * 0.5f;
        mp_gfx_stroke_circle(fb, rx, ry, 9.0f + prog * 12.0f, 1.6f,
                             MP_C_WARN, (uint8_t)((1.0f - prog) * 200.0f));
    }

    /* Clean bottom prompt before first swipe (matches sim-snake-board-verified.png) */
    if (!st->snk_started && !st->snk_over) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, SNK_ARENA_X, SNK_ARENA_Y + SNK_ARENA_H - 42,
                             SNK_ARENA_W, MP_ALIGN_CENTER,
                             en ? "SWIPE TO START" : "滑动开始", MP_C_ORANGE, 245);
    }

    mp_canvas_reset_clip(fb);
    mask_round_corners(fb, SNK_ARENA_X, SNK_ARENA_Y, SNK_ARENA_W, SNK_ARENA_H, 14, MP_C_BG);
    mp_gfx_stroke_round_rect(fb, SNK_ARENA_X, SNK_ARENA_Y, SNK_ARENA_W, SNK_ARENA_H,
                             14, 1, mp_rgb565(0x2B3B2Eu), 235);

    if (st->snk_over) {
        const char *snk_title = st->snk_won
                                    ? (en ? "BOARD CLEAR!" : "全屏通关！")
                                    : (en ? "TRAIL ENDED" : "贪吃蛇撞壁");
        draw_game_over_sheet(fb, en, snk_title,
                             st->snk_score, best_snk, st->snk_new_best);
    }
}

static void render_bricks(mp_ctx_t *ctx, const arcade_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    uint32_t best_brk = arc_best_for_tab(ctx, st, 2u);
    uint16_t c_muted = mp_rgb565(0x7A7E86u);
    uint16_t c_gold = mp_rgb565(0xD6A65Cu);

    /* Flat typographic HUD strip (y=50..76) */
    char s_sc[32];
    char s_bs[32];
    snprintf(s_sc, sizeof(s_sc), en ? "%03u · W%u" : "%u · 第%u关",
             (unsigned)st->brk_score, (unsigned)st->brk_wave);
    snprintf(s_bs, sizeof(s_bs), en ? "BEST %u" : "最高 %u", (unsigned)best_brk);

    mp_font_draw(fb, MP_FONT_SM, BRK_ARENA_X + 2, 53,
                 en ? "SCORE" : "得分", c_muted, 255);
    mp_font_id_t brk_f = mp_ui_label_font(s_sc, 130);
    mp_font_draw(fb, brk_f, BRK_ARENA_X + (en ? 66 : 44), (brk_f == MP_FONT_BODY) ? 48 : 53,
                 s_sc, MP_C_WHITE, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 224, 53, 152, MP_ALIGN_RIGHT, s_bs, c_gold, 255);

    /* 3 crisp minimal industrial life bars */
    for (int i = 0; i < 3; i++) {
        int lx = 394 + i * 20;
        int ly = 59;
        bool alive = ((uint8_t)i < st->brk_lives);
        mp_gfx_fill_round_rect(fb, lx, ly, 14, 7, 2,
                               alive ? MP_C_ORANGE : mp_rgb565(0x282A2Fu));
    }

    /* Warm-industrial minimal arena */
    mp_gfx_fill_round_rect(fb, BRK_ARENA_X, BRK_ARENA_Y, BRK_ARENA_W, BRK_ARENA_H, 14,
                           mp_rgb565(0x131110u));
    mp_canvas_set_clip(fb, BRK_ARENA_X + 1, BRK_ARENA_Y + 1,
                       BRK_ARENA_W - 2, BRK_ARENA_H - 2);

    /* Subtle warm bronze ambient center glow */
    mp_gfx_fill_circle(fb, 240.0f, 220.0f, 160.0f, mp_rgb565(0xFF4C01u), 5);
    mp_gfx_fill_circle(fb, 240.0f, 220.0f, 100.0f, mp_rgb565(0xFF4C01u), 5);

    /* Subtle vertical architectural grid lines */
    uint16_t rail_c = mp_rgb565(0x201D1Bu);
    for (int c = 1; c < BRK_COLS; c++) {
        mp_gfx_vline(fb, BRK_WALL_X0 + c * BRK_CELL_W - 2, BRK_ARENA_Y, BRK_ARENA_H, rail_c, 160);
    }

    /* 5x8 Matte Industrial Brick Wall */
    for (int r = 0; r < BRK_ROWS; r++) {
        const brk_row_style_t *rs = &k_brk_row[r];
        uint16_t c_base = mp_rgb565(rs->base);
        uint16_t c_hi = mp_rgb565(rs->hi);
        uint16_t c_lo = mp_rgb565(rs->lo);
        for (int c = 0; c < BRK_COLS; c++) {
            uint8_t hp = st->bricks[r][c];
            if (hp == 0u) continue;
            int bx = BRK_WALL_X0 + c * BRK_CELL_W;
            int by = BRK_WALL_Y0 + r * BRK_CELL_H;
            mp_gfx_fill_round_rect(fb, bx, by, BRK_BRICK_W, BRK_BRICK_H, 4, c_base);
            mp_gfx_hline(fb, bx + 3, by + 1, BRK_BRICK_W - 6, c_hi, 140);
            mp_gfx_hline(fb, bx + 3, by + BRK_BRICK_H - 2, BRK_BRICK_W - 6, c_lo, 160);
            if (hp >= 2u) {
                mp_gfx_stroke_round_rect(fb, bx, by, BRK_BRICK_W, BRK_BRICK_H, 4, 1,
                                         MP_C_WHITE, 170);
            }
        }
    }

    /* Crisp spark bursts */
    for (int i = 0; i < BRK_SPARK_N; i++) {
        if (st->sparks[i].life_ms == 0u) continue;
        uint8_t sa = (uint8_t)((uint32_t)st->sparks[i].life_ms * 240u / 230u);
        mp_gfx_fill_circle(fb, st->sparks[i].x, st->sparks[i].y, 2.5f, st->sparks[i].color, sa);
    }

    /* Clean tapered motion trail */
    for (int i = (int)st->ball_tcnt - 1; i >= 0; i--) {
        float frac = (float)(i + 1) / (float)(BRK_TRAIL_N + 1);
        float tr = 5.6f * (1.0f - frac * 0.65f);
        uint8_t ta = (uint8_t)((1.0f - frac) * 115.0f);
        uint16_t tc = mp_lerp_rgb(0xE8B968u, 0xFF4C01u, (uint8_t)(frac * 255.0f));
        mp_gfx_fill_circle(fb, st->ball_tx[i], st->ball_ty[i], tr, tc, ta);
    }

    /* Crisp ball */
    mp_gfx_fill_circle(fb, st->ball_x, st->ball_y, 6.8f, MP_C_WHITE, 255);
    mp_gfx_fill_circle(fb, st->ball_x - 1.8f, st->ball_y - 1.8f, 1.8f, MP_C_WHITE, 255);

    /* Sleek matte titanium-orange paddle */
    int px = (int)st->pad_x - (int)BRK_PAD_HALF;
    int py = BRK_PAD_Y;
    mp_gfx_fill_round_rect(fb, px, py, (int)(BRK_PAD_HALF * 2.0f), 12, 6, mp_rgb565(0x2B2D33u));
    mp_gfx_stroke_round_rect(fb, px, py, (int)(BRK_PAD_HALF * 2.0f), 12, 6, 1,
                             mp_rgb565(0x5A5E69u), 210);
    mp_gfx_fill_round_rect(fb, px + 20, py + 3, 64, 6, 3, MP_C_ORANGE);
    mp_gfx_hline(fb, px + 23, py + 3, 58, mp_rgb565(0xFFA67Au), 150);

    mp_canvas_reset_clip(fb);
    mask_round_corners(fb, BRK_ARENA_X, BRK_ARENA_Y, BRK_ARENA_W, BRK_ARENA_H, 14, MP_C_BG);
    mp_gfx_stroke_round_rect(fb, BRK_ARENA_X, BRK_ARENA_Y, BRK_ARENA_W, BRK_ARENA_H,
                             14, 1, mp_rgb565(0x4E3429u), 235);

    if (st->brk_over) {
        draw_game_over_sheet(fb, en, en ? "GAME OVER" : "砖块游戏结束",
                             st->brk_score, best_brk, st->brk_new_best);
    }
}

static void render_bird(mp_ctx_t *ctx, const arcade_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    uint32_t best_bird = arc_best_for_tab(ctx, st, 3u);
    uint16_t c_muted = mp_rgb565(0x7A7E86u);
    uint16_t c_gold = mp_rgb565(0xD6A65Cu);

    /* Flat typographic HUD strip (y=50..76, zero sky clutter) */
    char sc_s[32];
    char bs_s[32];
    snprintf(sc_s, sizeof(sc_s), "%02u", (unsigned)st->bird_score);
    snprintf(bs_s, sizeof(bs_s), en ? "BEST %u" : "最高 %u", (unsigned)best_bird);

    mp_font_draw(fb, MP_FONT_SM, BIRD_ARENA_X + 2, 53,
                 en ? "SCORE :" : "得分", c_muted, 255);
    mp_font_draw(fb, MP_TYPE_LABEL, BIRD_ARENA_X + (en ? 76 : 44), 48, sc_s, MP_C_WHITE, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 280, 53, BIRD_ARENA_X + BIRD_ARENA_W - 280,
                         MP_ALIGN_RIGHT, bs_s, c_gold, 255);

    /* 1. Deep Midnight Pixel-Night Sky (1:1 sim-bird-board-verified.png) */
    mp_gfx_fill_vgrad_round_rect(fb, BIRD_ARENA_X, BIRD_ARENA_Y, BIRD_ARENA_W, BIRD_ARENA_H, 14,
                                 0x040814u, 0x0B152Bu);

    mp_canvas_set_clip(fb, BIRD_ARENA_X + 1, BIRD_ARENA_Y + 1,
                       BIRD_ARENA_W - 2, BIRD_ARENA_H - 2);

    /* 2. Twinkling Pixel Stars */
    static const int16_t k_stars[16][2] = {
        {40, 102}, {98, 128}, {154, 96}, {214, 118}, {272, 104}, {330, 134}, {378, 100}, {420, 122},
        {64, 174}, {132, 188}, {196, 162}, {252, 198}, {310, 172}, {368, 190}, {412, 164}, {28, 148},
    };
    int star_shift = (int)(st->bird_world_x * 0.05f) % 432;
    for (int i = 0; i < 16; i++) {
        int sx = BIRD_ARENA_X + ((k_stars[i][0] - star_shift + 432) % 432);
        int sy = k_stars[i][1];
        float tw = 0.5f + 0.5f * mp_sinf(st->anim_t * 2.8f + (float)i * 1.15f);
        uint8_t sa = (uint8_t)(85 + (int)(tw * 145.0f));
        uint16_t scol = ((i & 2) == 0) ? mp_rgb565(0xF5E7C4u) : mp_rgb565(0x7DA2D6u);
        mp_gfx_fill_rect_a(fb, sx, sy, 3, 3, scol, sa);
    }

    /* 3. Stepped Dark-Blue Pixel Clouds (echoes sim-bird-board-verified.png) */
    uint16_t c_cloud = mp_rgb565(0x13284Bu);
    int cld_shift = (int)(st->bird_world_x * 0.09f) % 460;
    static const int16_t k_clouds[4][3] = {
        {54, 172, 64}, {178, 136, 72}, {314, 168, 60}, {416, 224, 68}
    };
    for (int i = 0; i < 4; i++) {
        int cx = BIRD_ARENA_X + ((k_clouds[i][0] - cld_shift + 460) % 460) - 30;
        int cy = k_clouds[i][1];
        int cw = k_clouds[i][2];
        mp_gfx_fill_rect_a(fb, cx, cy + 12, cw, 12, c_cloud, 135);
        mp_gfx_fill_rect_a(fb, cx + 10, cy + 5, cw - 20, 9, c_cloud, 145);
        mp_gfx_fill_rect_a(fb, cx + 20, cy, cw - 40, 6, c_cloud, 130);
    }

    /* 4. Midnight City Silhouette with Amber Windows & Red Rooftop Beacons */
    static const uint8_t k_far_h[12] = {68, 102, 56, 114, 78, 52, 106, 86, 62, 94, 72, 88};
    uint16_t c_far = mp_rgb565(0x0B101Du);
    int far_px = (int)(st->bird_world_x * 0.14f);
    if (far_px < 0) far_px = 0;
    int far_step = far_px / 38;
    int far_sub = far_px % 38;
    for (int i = 0; i < 14; i++) {
        int bx = BIRD_ARENA_X + i * 38 - far_sub;
        int idx = (i + far_step) % 12;
        int bh = (int)k_far_h[idx];
        int top_y = BIRD_GROUND_Y - bh;
        mp_gfx_fill_rect(fb, bx, top_y, 34, bh, c_far);
        if ((idx % 3) == 1) {
            mp_gfx_fill_rect(fb, bx + 15, top_y - 10, 2, 10, c_far);
            mp_gfx_fill_rect_a(fb, bx + 14, top_y - 12, 4, 4, mp_rgb565(0xE8362Du), 215);
        }
    }

    static const uint8_t k_near_h[10] = {54, 80, 44, 66, 88, 50, 72, 60, 82, 46};
    uint16_t c_near = mp_rgb565(0x080B12u);
    uint16_t c_win_a = mp_rgb565(0xFDA711u);
    uint16_t c_win_b = mp_rgb565(0xCC7B14u);
    int near_px = (int)(st->bird_world_x * 0.28f);
    if (near_px < 0) near_px = 0;
    int near_step = near_px / 46;
    int near_sub = near_px % 46;
    for (int i = 0; i < 12; i++) {
        int bx = BIRD_ARENA_X + i * 46 - near_sub;
        int idx = (i + near_step) % 10;
        int bh = (int)k_near_h[idx];
        int top_y = BIRD_GROUND_Y - bh;
        mp_gfx_fill_rect(fb, bx, top_y, 42, bh, c_near);
        for (int wr = 0; top_y + 8 + wr * 11 < BIRD_GROUND_Y - 8; wr++) {
            int wy = top_y + 8 + wr * 11;
            for (int wc = 0; wc < 3; wc++) {
                uint32_t h = (uint32_t)((idx * 37 + wr * 13 + wc * 7) & 7);
                if (h < 3u) {
                    mp_gfx_fill_rect_a(fb, bx + 6 + wc * 11, wy, 4, 5,
                                       (h == 0u) ? c_win_b : c_win_a, 175);
                }
            }
        }
    }

    /* 5. Classic Crisp Emerald Pipes + Flared Caps + Diamond Amber Gems */
    for (int i = 0; i < BIRD_PIPE_N; i++) {
        const bird_pipe_t *p = &st->pipes[i];
        int px = (int)p->x;
        int pw = (int)BIRD_PIPE_W;
        if (px + pw + 10 < BIRD_ARENA_X || px - 10 > BIRD_ARENA_X + BIRD_ARENA_W) continue;

        bool hit = (st->bird_phase == 2u && st->bird_hit_id == (int16_t)p->id);
        uint16_t c_rim = mp_rgb565(hit ? 0x330806u : 0x091A0Eu);
        uint16_t c_mid = mp_rgb565(hit ? 0xDE3D32u : 0x35AA52u);
        uint16_t c_hi  = mp_rgb565(hit ? 0xFF8C84u : 0x76E48Bu);
        uint16_t c_sh  = mp_rgb565(hit ? 0x8F1812u : 0x1E6C32u);

        int top_end = (int)(p->gap_y - p->gap_half);
        int bot_start = (int)(p->gap_y + p->gap_half);
        int cap_x = px - 5;
        int cap_w = (int)BIRD_CAP_W;
        int cap_h = (int)BIRD_CAP_H;

        /* Top pipe */
        int top_h = top_end - BIRD_ARENA_Y;
        if (top_h > 0) {
            mp_gfx_fill_rect(fb, px, BIRD_ARENA_Y, pw, top_h, c_mid);
            mp_gfx_fill_rect(fb, px + 5, BIRD_ARENA_Y, 8, top_h, c_hi);
            mp_gfx_fill_rect(fb, px + pw - 9, BIRD_ARENA_Y, 9, top_h, c_sh);
            mp_gfx_vline(fb, px, BIRD_ARENA_Y, top_h, c_rim, 255);
            mp_gfx_vline(fb, px + pw - 1, BIRD_ARENA_Y, top_h, c_rim, 255);

            int cy = top_end - cap_h;
            mp_gfx_fill_round_rect(fb, cap_x, cy, cap_w, cap_h, 4, c_mid);
            mp_gfx_fill_rect(fb, cap_x + 7, cy + 2, 10, cap_h - 4, c_hi);
            mp_gfx_fill_rect(fb, cap_x + cap_w - 11, cy + 2, 9, cap_h - 4, c_sh);
            mp_gfx_stroke_round_rect(fb, cap_x, cy, cap_w, cap_h, 4, 2, c_rim, 255);
        }

        /* Bottom pipe */
        int bot_h = BIRD_GROUND_Y - bot_start;
        if (bot_h > 0) {
            mp_gfx_fill_rect(fb, px, bot_start, pw, bot_h, c_mid);
            mp_gfx_fill_rect(fb, px + 5, bot_start, 8, bot_h, c_hi);
            mp_gfx_fill_rect(fb, px + pw - 9, bot_start, 9, bot_h, c_sh);
            mp_gfx_vline(fb, px, bot_start, bot_h, c_rim, 255);
            mp_gfx_vline(fb, px + pw - 1, bot_start, bot_h, c_rim, 255);

            mp_gfx_fill_round_rect(fb, cap_x, bot_start, cap_w, cap_h, 4, c_mid);
            mp_gfx_fill_rect(fb, cap_x + 7, bot_start + 2, 10, cap_h - 4, c_hi);
            mp_gfx_fill_rect(fb, cap_x + cap_w - 11, bot_start + 2, 9, cap_h - 4, c_sh);
            mp_gfx_stroke_round_rect(fb, cap_x, bot_start, cap_w, cap_h, 4, 2, c_rim, 255);
        }

        /* Crisp diamond amber gem inside pipe gap (matches sim-bird-board-verified.png) */
        if (!p->gem_taken) {
            float gx = p->x + BIRD_PIPE_W * 0.5f;
            float gy = p->gem_y + mp_sinf(st->anim_t * 4.2f + (float)p->id) * 3.0f;
            mp_gfx_fill_tri(fb, gx, gy - 11.0f, gx - 10.5f, gy, gx + 10.5f, gy, mp_rgb565(0x0B0C10u), 255);
            mp_gfx_fill_tri(fb, gx, gy + 11.0f, gx - 10.5f, gy, gx + 10.5f, gy, mp_rgb565(0x0B0C10u), 255);
            mp_gfx_fill_tri(fb, gx, gy - 9.0f, gx - 8.5f, gy, gx + 8.5f, gy, MP_C_WARN, 255);
            mp_gfx_fill_tri(fb, gx, gy + 9.0f, gx - 8.5f, gy, gx + 8.5f, gy, mp_rgb565(0xD98208u), 255);
            mp_gfx_fill_tri(fb, gx, gy - 5.0f, gx - 4.5f, gy, gx + 4.5f, gy, mp_rgb565(0xFF5A2Au), 255);
            mp_gfx_fill_tri(fb, gx, gy + 5.0f, gx - 4.5f, gy, gx + 4.5f, gy, mp_rgb565(0xFF5A2Au), 255);
            mp_gfx_fill_circle(fb, gx, gy, 2.2f, mp_rgb565(0xFFF6D6u), 255);
        }
    }

    /* 6. Dark Midnight Ground Band */
    mp_gfx_fill_rect(fb, BIRD_ARENA_X, BIRD_GROUND_Y, BIRD_ARENA_W,
                     BIRD_ARENA_Y + BIRD_ARENA_H - BIRD_GROUND_Y, mp_rgb565(0x060C18u));
    mp_gfx_hline(fb, BIRD_ARENA_X, BIRD_GROUND_Y, BIRD_ARENA_W, mp_rgb565(0x1C345Au), 235);
    mp_gfx_hline(fb, BIRD_ARENA_X, BIRD_GROUND_Y + 2, BIRD_ARENA_W, mp_rgb565(0x10213Cu), 210);

    /* 7. Iconic Golden-Yellow Pixel-Styled Bird (1:1 sim-bird-board-verified.png) */
    float bx = BIRD_PX;
    float by = st->bird_y;
    float flap = mp_sinf(st->bird_wing_t);

    /* Bold dark outline + golden-yellow chunky body */
    mp_gfx_fill_circle(fb, bx, by, 15.0f, mp_rgb565(0x080A0Eu), 255);
    mp_gfx_fill_circle(fb, bx, by, 13.0f, mp_rgb565(0xFFD229u), 255);
    mp_gfx_fill_circle(fb, bx - 1.0f, by + 3.0f, 10.0f, mp_rgb565(0xE8A812u), 120);
    mp_gfx_fill_circle(fb, bx - 1.5f, by - 3.5f, 8.5f, mp_rgb565(0xFFE36Au), 140);

    /* Crisp white side wing (flaps vertically) */
    float wy = by + 1.5f + flap * 4.5f;
    mp_gfx_fill_round_rect(fb, (int)(bx - 16.0f), (int)(wy - 4.0f), 14, 9, 4, mp_rgb565(0x080A0Eu));
    mp_gfx_fill_round_rect(fb, (int)(bx - 14.0f), (int)(wy - 2.0f), 10, 5, 2, MP_C_WHITE);

    /* Prominent coral-orange rounded beak */
    mp_gfx_fill_round_rect(fb, (int)(bx + 6.0f), (int)(by - 1.0f), 16, 11, 5, mp_rgb565(0x080A0Eu));
    mp_gfx_fill_round_rect(fb, (int)(bx + 8.0f), (int)(by + 1.0f), 12, 7, 3, mp_rgb565(0xF25C43u));
    mp_gfx_hline(fb, (int)(bx + 10.0f), (int)(by + 2.0f), 7, mp_rgb565(0xFF9C8Au), 190);

    /* Expressive crisp white eye with dark rim & pupil */
    mp_gfx_fill_circle(fb, bx + 5.5f, by - 5.0f, 6.2f, mp_rgb565(0x080A0Eu), 255);
    mp_gfx_fill_circle(fb, bx + 5.5f, by - 5.0f, 4.8f, MP_C_WHITE, 255);
    mp_gfx_fill_circle(fb, bx + 6.8f, by - 5.0f, 2.1f, mp_rgb565(0x080A0Eu), 255);

    /* Floating score pop */
    if (st->bird_pop_ms > 0u) {
        float prog = 1.0f - (float)st->bird_pop_ms / 340.0f;
        uint8_t pa = (uint8_t)((1.0f - prog) * 255.0f);
        uint16_t pc = (st->bird_pop_kind == 2u) ? MP_C_WARN : MP_C_OK;
        mp_font_draw(fb, MP_FONT_SM, (int)bx + 18, (int)(by - 24.0f - prog * 16.0f),
                     "+1", pc, pa);
    }

    /* Ready Hover Cue (1:1 bottom pill in sim-bird-board-verified.png) */
    if (st->bird_phase == 0u) {
        mp_gfx_fill_round_rect_a(fb, 156, 372, 168, 32, 16, mp_rgb565(0x14161Bu), 205);
        mp_gfx_stroke_round_rect(fb, 156, 372, 168, 32, 16, 1, mp_rgb565(0x454850u), 210);
        mp_font_draw_aligned(fb, MP_FONT_SM, 156, 378, 168, MP_ALIGN_CENTER,
                             en ? "TAP TO FLAP" : "轻点起飞", mp_rgb565(0xE8EAF2u), 255);
    }

    mp_canvas_reset_clip(fb);
    mask_round_corners(fb, BIRD_ARENA_X, BIRD_ARENA_Y, BIRD_ARENA_W, BIRD_ARENA_H, 14, MP_C_BG);
    mp_gfx_stroke_round_rect(fb, BIRD_ARENA_X, BIRD_ARENA_Y, BIRD_ARENA_W, BIRD_ARENA_H,
                             14, 1, mp_rgb565(0x22304Au), 220);

    if (st->bird_phase == 2u) {
        draw_game_over_sheet(fb, en, en ? "FLIGHT ENDED" : "飞行结束",
                             st->bird_score, best_bird, st->bird_new_best);
    }
}

/* ============================================================================
 * TOP-LEVEL RENDER & DESCRIPTOR
 * ========================================================================== */

static void arc_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const arcade_state_t *st = (const arcade_state_t *)state;
    if (!st || !fb) return;
    bool en = ctx && ctx->lang_en;

    static const char *const k_hdr_zh[4]  = {"方块堆叠", "贪吃蛇", "打砖块", "像素飞鸟"};
    static const char *const k_hdr_en[4]  = {"Block Drop", "Snake", "Bricks", "Bird"};
    static const char *const k_tabs_zh[4] = {"方块堆叠", "贪吃蛇", "打砖块", "像素飞鸟"};
    static const char *const k_tabs_en[4] = {"Block Drop", "Snake", "Bricks", "Bird"};
    const char *const *hdrs = en ? k_hdr_en : k_hdr_zh;
    const char *const *tabs = en ? k_tabs_en : k_tabs_zh;

    mp_canvas_clear(fb, MP_C_BG);
    draw_minimal_header(fb, ctx, hdrs[st->tab & 3u], en ? "NEW" : "重来");

    if (st->tab == 0u) render_blocks(ctx, st, fb);
    else if (st->tab == 1u) render_snake(ctx, st, fb);
    else if (st->tab == 2u) render_bricks(ctx, st, fb);
    else render_bird(ctx, st, fb);

    mp_compact_tabs(fb, tabs, 4, st->tab);
}

static void save_session(void *dst, const void *state)
{
    arcade_state_t *v = dst;
    memcpy(dst, state, sizeof(arcade_state_t));
    v->blk_drag_active = v->blk_drag_moved = v->bird_boot_flapped = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(arcade_state_t));
}

const mp_app_desc_t mp_app_arcade = {
    .id = MP_APP_ARCADE,
    .slug = "arcade",
    .name_zh = "经典街机",
    .name_en = "Arcade",
    .icon = MP_ICO_ARCADE,
    .page = 5,
    .slot = 4,
    .flags = MP_APP_FLAG_GAME_PAUSE_ON_ALERT | MP_APP_FLAG_KEEP_AWAKE | MP_APP_FLAG_NO_EDGE_BACK,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(arcade_state_t),
    .on_enter = arc_enter,
    .on_exit = arc_exit,
    .on_input = arc_input,
    .on_tick = arc_tick,
    .on_render = arc_render,
};
