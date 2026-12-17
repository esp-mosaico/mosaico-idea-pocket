// SPDX-License-Identifier: Apache-2.0
/**
 * Page 6 Slot 4: Physical Toy Box (掌上弹珠 / Toy Box)
 *  - Mode 0 (Pachinko / 昭和手打弹珠机): Direct pure-float port of mosaico-ui V4
 *    pachinko_model.c (240 Hz swept continuous collision, Coulomb friction,
 *    hold-to-compress pretensioned spring launcher, 3 illuminated bumpers,
 *    5 translucent ruby/emerald catch cups, FEVER lamp, live-populated start).
 *  - Mode 1 (Rolling Maze / 3钢珠重力迷宫): Direct pure-float port of mosaico-ui V4
 *    maze_model.c (120 Hz rounded-rectangle concentric enamel corridor maze,
 *    Celadon #1D5B57 & Amber #7A4312 finishes, 3 elastic steel balls, BMI270
 *    IMU + touch-drag virtual tilt + Dijkstra autopilot solver).
 */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Legacy Host CTest compatibility symbols (test_mosaico_pocket.c)
 * ============================================================================ */

typedef struct {
    uint8_t guess[4];
    uint8_t exact;
    uint8_t partial;
} mp_cipher_row_compat_t;

void mp_cipher_score(const uint8_t secret[4], const uint8_t guess[4],
                     uint8_t *out_exact, uint8_t *out_partial)
{
    uint8_t ex = 0u, part = 0u;
    uint8_t s_cnt[8] = {0}, g_cnt[8] = {0};
    for (int i = 0; i < 4; ++i) {
        if (secret[i] == guess[i]) {
            ++ex;
        } else {
            if (secret[i] < 8u) ++s_cnt[secret[i]];
            if (guess[i] < 8u) ++g_cnt[guess[i]];
        }
    }
    for (int c = 0; c < 8; ++c) {
        part += (s_cnt[c] < g_cnt[c]) ? s_cnt[c] : g_cnt[c];
    }
    if (out_exact) *out_exact = ex;
    if (out_partial) *out_partial = part;
}

int mp_cipher_count_remaining(const mp_cipher_row_compat_t *rows, int row_count)
{
    int rem = 0;
    uint8_t cand[4];
    for (int a = 0; a < 6; ++a) {
        cand[0] = (uint8_t)a;
        for (int b = 0; b < 6; ++b) {
            cand[1] = (uint8_t)b;
            for (int c = 0; c < 6; ++c) {
                cand[2] = (uint8_t)c;
                for (int d = 0; d < 6; ++d) {
                    cand[3] = (uint8_t)d;
                    bool ok = true;
                    for (int r = 0; r < row_count; ++r) {
                        uint8_t ex = 0u, pa = 0u;
                        mp_cipher_score(cand, rows[r].guess, &ex, &pa);
                        if (ex != rows[r].exact || pa != rows[r].partial) {
                            ok = false;
                            break;
                        }
                    }
                    if (ok) ++rem;
                }
            }
        }
    }
    return rem;
}

/* ============================================================================
 * Pure-Float Math Utilities (Zero double promotion)
 * ============================================================================ */

#define TB_PI_F  3.14159265f
#define TB_TAU_F 6.28318531f

static inline bool tb_finitef(float v)
{
    return (v == v) && (v > -1.0e30f) && (v < 1.0e30f);
}

static inline float tb_len2f(float x, float y)
{
    return mp_sqrtf(x * x + y * y);
}

static inline float tb_minf(float a, float b) { return a < b ? a : b; }
static inline float tb_maxf(float a, float b) { return a > b ? a : b; }
static inline float tb_absf(float a) { return a < 0.0f ? -a : a; }

static inline uint32_t tb_xorshift32(uint32_t *st)
{
    uint32_t x = *st;
    if (x == 0u) x = 1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static inline uint32_t tb_mix_seed(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* ============================================================================
 * Mode 0: Pachinko Pure-C Physics Engine (Direct Port of pachinko_model.c)
 * ============================================================================ */

#define PACHI_CAPACITY           10
#define PACHI_MAX_PEGS           64
#define PACHI_MAX_WALLS          64
#define PACHI_BUMPERS            3
#define PACHI_BALL_RADIUS        5.5f
#define PACHI_PEG_RADIUS         2.6f
#define PACHI_WALL_RADIUS        2.5f
#define PACHI_FIXED_DT           (1.0f / 240.0f)
#define PACHI_GRAVITY            510.0f
#define PACHI_PRELOAD_SECONDS    0.30f
#define PACHI_CHARGE_SECONDS     1.20f
#define PACHI_RETURN_SECONDS     0.075f
#define PACHI_LAUNCH_SPEED       830.0f
#define PACHI_MIN_COMPRESSION    0.65f
#define PACHI_CAPTURE_SECONDS    0.28f
#define PACHI_COLLISION_INTERVAL 0.035f
#define PACHI_TRAIL_LEN          5
#define PACHI_MAX_POPS           6
#define PACHI_FLIP_LEN           68.0f
#define PACHI_FLIP_RADIUS        4.4f
#define PACHI_FLIP_ANG_REST      0.349066f
#define PACHI_FLIP_ANG_UP        (-0.558505f)

typedef enum {
    PACHI_BALL_UNUSED = 0,
    PACHI_BALL_PENDING = 1,
    PACHI_BALL_FLYING = 2,
    PACHI_BALL_CAPTURING = 3,
} pachi_ball_phase_t;

typedef enum {
    PACHI_MATERIAL_NONE = 0,
    PACHI_MATERIAL_WALL = 1,
    PACHI_MATERIAL_PEG = 2,
    PACHI_MATERIAL_BUMPER = 3,
    PACHI_MATERIAL_BALL = 4,
    PACHI_MATERIAL_FLIPPER = 5,
} pachi_material_t;

typedef struct {
    float x, y, impulse, timestamp;
    int material, ball, other;
} pachi_collision_t;

typedef struct {
    float x, y, radius, flash;
} pachi_circle_t;

typedef struct {
    float ax, ay, bx, by;
} pachi_wall_t;

typedef struct {
    float x, y, vx, vy, age;
    float peg_hit_at[PACHI_MAX_PEGS];
    float bumper_hit_at[PACHI_BUMPERS];
    bool active, entered;
    pachi_ball_phase_t phase;
    float capture_elapsed;
    int capture_cup;
} pachi_ball_t;

typedef struct {
    uint32_t seed, rng, board_variant, score, shots, event_serial;
    pachi_ball_t balls[PACHI_CAPACITY];
    pachi_circle_t pegs[PACHI_MAX_PEGS];
    pachi_circle_t bumpers[PACHI_BUMPERS];
    pachi_wall_t walls[PACHI_MAX_WALLS];
    int peg_count, wall_count, ammo, active_count, combo, best_combo, cup_streak;
    int last_reward, last_cup;
    float elapsed, accumulator, power, launch_cooldown, combo_seconds, fever_seconds;
    bool finished;
    int pending_slot;
    float pending_remaining, locked_power, locked_vx;
    float launcher_compression, launcher_return, launcher_return_start;
    bool charging;
    float charge_seconds, charge_progress;
    uint32_t release_serial, collision_serial;
    float collision_cooldown;
    pachi_collision_t collision, collision_candidate;
    /* Impact visual hooks updated strictly from physics contact events */
    float bumper_ring[PACHI_BUMPERS];
    int last_bumper_hit;
    int last_bumper_pts;
    uint32_t bumper_serial;
    /* Mechanical L/R pinball flippers (continuous hold-raise / release-drop) */
    bool flip_l_down, flip_r_down;
    float flip_l_pos, flip_r_pos;
    float flip_l_vel, flip_r_vel;
} pachi_model_t;

typedef struct {
    float time;
    int kind, ball, other;
} pachi_sweep_t;

static const float k_pachi_cups[5] = {92.0f, 166.0f, 240.0f, 314.0f, 388.0f};
static const int k_pachi_cup_points[5] = {100, 250, 500, 250, 100};
static const int k_pachi_cup_ammo[5] = {1, 1, 3, 1, 1};

static void pachi_add_wall(pachi_model_t *m, float ax, float ay, float bx, float by)
{
    if (m->wall_count < PACHI_MAX_WALLS) {
        m->walls[m->wall_count++] = (pachi_wall_t){ax, ay, bx, by};
    }
}

static void pachi_build_board(pachi_model_t *m)
{
    m->wall_count = 0;
    m->peg_count = 0;

    static const float k_outline[9][2] = {
        {43.0f, 386.0f}, {43.0f, 169.0f}, {50.0f, 143.0f}, {73.0f, 118.0f},
        {117.0f, 95.0f}, {352.0f, 95.0f}, {398.0f, 101.0f}, {443.0f, 145.0f},
        {443.0f, 386.0f}
    };
    for (unsigned i = 1u; i < 9u; ++i) {
        pachi_add_wall(m, k_outline[i - 1u][0], k_outline[i - 1u][1],
                       k_outline[i][0], k_outline[i][1]);
    }
    /* Shooter lane inner chrome divider */
    pachi_add_wall(m, 414.0f, 150.0f, 414.0f, 386.0f);

    /* Five catch cup guide funnels (drains lie between cups) */
    for (int i = 0; i < 5; ++i) {
        float cx = k_pachi_cups[i];
        pachi_add_wall(m, cx - 24.0f, 345.0f, cx - 18.0f, 360.0f);
        pachi_add_wall(m, cx - 18.0f, 360.0f, cx - 18.0f, 386.0f);
        pachi_add_wall(m, cx + 24.0f, 345.0f, cx + 18.0f, 360.0f);
        pachi_add_wall(m, cx + 18.0f, 360.0f, cx + 18.0f, 386.0f);
    }

    static const float k_bumper_layout[3][3][2] = {
        {{139.0f, 211.0f}, {331.0f, 211.0f}, {240.0f, 280.0f}},
        {{158.0f, 194.0f}, {317.0f, 232.0f}, {217.0f, 286.0f}},
        {{119.0f, 238.0f}, {328.0f, 188.0f}, {264.0f, 281.0f}}
    };
    uint32_t vidx = (m->board_variant >= 1u && m->board_variant <= 3u)
                  ? (m->board_variant - 1u) : 0u;
    for (int b = 0; b < PACHI_BUMPERS; ++b) {
        m->bumpers[b] = (pachi_circle_t){
            k_bumper_layout[vidx][b][0],
            k_bumper_layout[vidx][b][1],
            13.0f,
            0.0f
        };
    }

    for (int row = 0; row < 6; ++row) {
        float py = 150.0f + (float)row * 29.0f;
        for (int col = 0; col < 8; ++col) {
            float px = 73.0f + (float)col * 43.0f + ((row & 1) ? 16.0f : 0.0f);
            if (m->board_variant == 2u) px += ((row & 1) ? -7.0f : 5.0f);
            if (m->board_variant == 3u) px += (float)((row % 3) - 1) * 7.0f;
            if (px > 399.0f || (px > 204.0f && px < 275.0f && py > 170.0f && py < 255.0f)) {
                continue;
            }
            /* Keep lower twin pinball flipper sweep zones completely unobstructed */
            if (py >= 278.0f && ((px >= 96.0f && px <= 182.0f) || (px >= 275.0f && px <= 362.0f))) {
                continue;
            }
            bool clear = true;
            for (int b = 0; b < PACHI_BUMPERS; ++b) {
                if (tb_len2f(px - m->bumpers[b].x, py - m->bumpers[b].y) < 29.0f) {
                    clear = false;
                    break;
                }
            }
            if (clear && m->peg_count < PACHI_MAX_PEGS) {
                m->pegs[m->peg_count++] = (pachi_circle_t){px, py, PACHI_PEG_RADIUS, 0.0f};
            }
        }
    }
}

static void pachi_model_reset(pachi_model_t *m)
{
    uint32_t seed = m->seed;
    uint32_t variant = m->board_variant;
    memset(m, 0, sizeof(*m));
    m->seed = seed;
    m->board_variant = (variant >= 1u && variant <= 3u) ? variant : 1u;
    m->rng = seed ^ (m->board_variant * 0x9e3779b9u);
    if (m->rng == 0u) m->rng = 1u;
    m->ammo = 15;
    m->power = 0.5f;
    m->last_cup = -1;
    m->pending_slot = -1;
    m->last_bumper_hit = -1;
    m->collision.ball = -1;
    m->collision.other = -1;
    pachi_build_board(m);
}

static void pachi_model_init(pachi_model_t *m, uint32_t seed)
{
    memset(m, 0, sizeof(*m));
    m->seed = seed;
    m->board_variant = 1u;
    pachi_model_reset(m);
}

static bool pachi_model_can_launch(const pachi_model_t *m)
{
    if (m->pending_slot >= 0 || m->launch_cooldown > 0.0f ||
        m->ammo <= 0 || m->active_count >= PACHI_CAPACITY) {
        return false;
    }
    bool free_slot = false;
    for (int i = 0; i < PACHI_CAPACITY; ++i) {
        if (m->balls[i].active && m->balls[i].phase != PACHI_BALL_CAPTURING &&
            tb_len2f(m->balls[i].x - 429.0f, m->balls[i].y - 365.0f) < 22.0f) {
            return false;
        }
        if (!m->balls[i].active) free_slot = true;
    }
    return free_slot;
}

static void pachi_reserve_ball(pachi_model_t *m)
{
    int slot = 0;
    while (slot < PACHI_CAPACITY && m->balls[slot].active) ++slot;
    if (slot >= PACHI_CAPACITY) return;
    pachi_ball_t *ball = &m->balls[slot];
    memset(ball, 0, sizeof(*ball));
    ball->active = true;
    ball->phase = PACHI_BALL_PENDING;
    ball->x = 429.0f;
    ball->y = 365.0f;
    ball->capture_cup = -1;
    m->pending_slot = slot;
    m->locked_vx = 0.0f;
    m->launcher_compression = 0.0f;
    m->launcher_return = 0.0f;
    m->launcher_return_start = 0.0f;
    for (int p = 0; p < PACHI_MAX_PEGS; ++p) ball->peg_hit_at[p] = -1.0f;
    for (int b = 0; b < PACHI_BUMPERS; ++b) ball->bumper_hit_at[b] = -1.0f;
    ++m->active_count;
    m->finished = false;
}

static void pachi_start_return(pachi_model_t *m)
{
    m->launcher_return_start = m->launcher_compression;
    m->launcher_return = PACHI_RETURN_SECONDS;
}

static void pachi_release_spring(pachi_model_t *m)
{
    pachi_ball_t *ball = &m->balls[m->pending_slot];
    float disp = PACHI_MIN_COMPRESSION + (1.0f - PACHI_MIN_COMPRESSION) * m->locked_power;
    ball->phase = PACHI_BALL_FLYING;
    ball->vx = m->locked_vx;
    ball->vy = -PACHI_LAUNCH_SPEED * disp;
    m->pending_slot = -1;
    ++m->release_serial;
    pachi_start_return(m);
}

static bool pachi_model_launch(pachi_model_t *m, float power)
{
    if (!tb_finitef(power) || !pachi_model_can_launch(m)) return false;
    if (power < 0.0f) power = m->power;
    pachi_reserve_ball(m);
    m->pending_remaining = PACHI_PRELOAD_SECONDS;
    m->locked_power = mp_clampf(power, 0.0f, 1.0f);
    m->charging = false;
    m->charge_seconds = 0.0f;
    m->charge_progress = 0.0f;
    --m->ammo;
    ++m->shots;
    m->launch_cooldown = PACHI_PRELOAD_SECONDS + PACHI_RETURN_SECONDS;
    return true;
}

static bool pachi_model_begin_charge(pachi_model_t *m)
{
    if (!pachi_model_can_launch(m)) return false;
    pachi_reserve_ball(m);
    m->charging = true;
    m->charge_seconds = 0.0f;
    m->charge_progress = 0.0f;
    m->pending_remaining = 0.0f;
    m->locked_power = 0.0f;
    return true;
}

static bool pachi_model_release_charge(pachi_model_t *m)
{
    if (!m->charging || m->pending_slot < 0) return false;
    m->charging = false;
    --m->ammo;
    ++m->shots;
    m->launch_cooldown = PACHI_RETURN_SECONDS;
    pachi_release_spring(m);
    return true;
}

static bool pachi_model_cancel_charge(pachi_model_t *m)
{
    if (!m->charging || m->pending_slot < 0) return false;
    memset(&m->balls[m->pending_slot], 0, sizeof(m->balls[0]));
    m->pending_slot = -1;
    --m->active_count;
    m->charging = false;
    m->charge_seconds = 0.0f;
    m->charge_progress = 0.0f;
    m->pending_remaining = 0.0f;
    m->launch_cooldown = PACHI_RETURN_SECONDS;
    pachi_start_return(m);
    return true;
}

static void pachi_score_contact(pachi_model_t *m, int points)
{
    if (m->combo_seconds <= 0.0f) m->combo = 0;
    ++m->combo;
    m->combo_seconds = 1.8f;
    if (m->combo > m->best_combo) m->best_combo = m->combo;
    int bonus = 1 + (m->combo > 16 ? 2 : (m->combo > 7 ? 1 : 0));
    int mult = (m->fever_seconds > 0.0f) ? 2 : 1;
    m->score += (uint32_t)(points * bonus * mult);
}

static float pachi_reflect(pachi_ball_t *ball, float nx, float ny,
                           float restitution, float friction)
{
    float normal = ball->vx * nx + ball->vy * ny;
    if (normal >= 0.0f) return 0.0f;
    float effective = (normal > -12.0f) ? 0.0f : restitution;
    float impulse = -(1.0f + effective) * normal;
    ball->vx += impulse * nx;
    ball->vy += impulse * ny;
    float tangent = -ball->vx * ny + ball->vy * nx;
    float tang_imp = mp_clampf(tangent, -friction * impulse, friction * impulse);
    ball->vx += tang_imp * ny;
    ball->vy -= tang_imp * nx;
    return impulse;
}

static void pachi_record_collision(pachi_model_t *m, float x, float y, float impulse,
                                   int material, int ball, int other)
{
    if (impulse < 18.0f || impulse <= m->collision_candidate.impulse) return;
    m->collision_candidate = (pachi_collision_t){
        x, y, impulse, m->elapsed, material, ball, other
    };
}

static void pachi_publish_collision(pachi_model_t *m)
{
    if (m->collision_cooldown > 0.0f || m->collision_candidate.impulse <= 0.0f) return;
    m->collision = m->collision_candidate;
    memset(&m->collision_candidate, 0, sizeof(m->collision_candidate));
    ++m->collision_serial;
    m->collision_cooldown = PACHI_COLLISION_INTERVAL;
}

static void pachi_wall_contact(pachi_model_t *m, pachi_ball_t *ball,
                               const pachi_wall_t *w, int idx)
{
    const float contact = PACHI_BALL_RADIUS + PACHI_WALL_RADIUS;
    if (ball->x + contact + 0.001f < tb_minf(w->ax, w->bx) ||
        ball->x - contact - 0.001f > tb_maxf(w->ax, w->bx) ||
        ball->y + contact + 0.001f < tb_minf(w->ay, w->by) ||
        ball->y - contact - 0.001f > tb_maxf(w->ay, w->by)) {
        return;
    }
    float dx = w->bx - w->ax;
    float dy = w->by - w->ay;
    float denom = dx * dx + dy * dy;
    float t = denom > 0.000001f
            ? mp_clampf(((ball->x - w->ax) * dx + (ball->y - w->ay) * dy) / denom, 0.0f, 1.0f)
            : 0.0f;
    float nx = ball->x - w->ax - t * dx;
    float ny = ball->y - w->ay - t * dy;
    float dist = tb_len2f(nx, ny);
    if (dist > contact + 0.001f) return;
    if (dist > 0.00001f) {
        nx /= dist;
        ny /= dist;
    } else {
        float span = tb_len2f(dx, dy);
        if (span > 0.00001f) {
            nx = -dy / span;
            ny = dx / span;
        } else {
            nx = 0.0f;
            ny = -1.0f;
        }
    }
    float corr = tb_maxf(0.0f, contact - dist + 0.0001f);
    ball->x += nx * corr;
    ball->y += ny * corr;
    float impulse = pachi_reflect(ball, nx, ny, 0.79f, 0.035f);
    pachi_record_collision(m, w->ax + t * dx + nx * PACHI_WALL_RADIUS,
                           w->ay + t * dy + ny * PACHI_WALL_RADIUS,
                           impulse, PACHI_MATERIAL_WALL, (int)(ball - m->balls), idx);
}

static void pachi_circle_contact(pachi_model_t *m, pachi_ball_t *ball,
                                 pachi_circle_t *circle, int idx, bool is_bumper)
{
    float nx = ball->x - circle->x;
    float ny = ball->y - circle->y;
    float rad = PACHI_BALL_RADIUS + circle->radius;
    if (tb_absf(nx) > rad + 0.001f || tb_absf(ny) > rad + 0.001f) return;
    float dist = tb_len2f(nx, ny);
    if (dist > rad + 0.001f) return;
    if (dist > 0.00001f) {
        nx /= dist;
        ny /= dist;
    } else {
        nx = 0.0f;
        ny = -1.0f;
    }
    float normal = ball->vx * nx + ball->vy * ny;
    float corr = tb_maxf(0.0f, rad - dist + 0.0001f);
    ball->x += nx * corr;
    ball->y += ny * corr;
    float impulse = pachi_reflect(ball, nx, ny,
                                  is_bumper ? 0.90f : 0.56f,
                                  is_bumper ? 0.06f : 0.02f);
    pachi_record_collision(m, circle->x + nx * circle->radius,
                           circle->y + ny * circle->radius,
                           impulse, is_bumper ? PACHI_MATERIAL_BUMPER : PACHI_MATERIAL_PEG,
                           (int)(ball - m->balls), idx);
    float *last = is_bumper ? &ball->bumper_hit_at[idx] : &ball->peg_hit_at[idx];
    if (normal < -22.0f && m->elapsed - *last >= 0.10f) {
        *last = m->elapsed;
        circle->flash = is_bumper ? 0.36f : 0.20f;
        if (is_bumper) {
            int pts = (idx == 2) ? 100 : 50;
            uint32_t prev = m->score;
            pachi_score_contact(m, pts);
            m->bumper_ring[idx] = 1.0f;
            m->last_bumper_hit = idx;
            m->last_bumper_pts = (int)(m->score - prev);
            ++m->bumper_serial;
        } else {
            pachi_score_contact(m, 5);
        }
    }
}

static void pachi_ball_contact(pachi_model_t *m, pachi_ball_t *a, pachi_ball_t *b)
{
    float nx = b->x - a->x;
    float ny = b->y - a->y;
    float dist = tb_len2f(nx, ny);
    const float diam = 2.0f * PACHI_BALL_RADIUS;
    if (dist > diam + 0.001f) return;
    if (dist > 0.00001f) {
        nx /= dist;
        ny /= dist;
    } else {
        nx = 1.0f;
        ny = 0.0f;
    }
    const float inv_a = (a->phase == PACHI_BALL_PENDING) ? 0.0f : 1.0f;
    const float inv_b = (b->phase == PACHI_BALL_PENDING) ? 0.0f : 1.0f;
    float inv_mass = inv_a + inv_b;
    if (inv_mass == 0.0f) return;
    float corr = tb_maxf(0.0f, diam - dist + 0.0001f) / inv_mass;
    a->x -= nx * corr * inv_a;
    a->y -= ny * corr * inv_a;
    b->x += nx * corr * inv_b;
    b->y += ny * corr * inv_b;
    float rel = (b->vx - a->vx) * nx + (b->vy - a->vy) * ny;
    if (rel < 0.0f) {
        float rest = (rel > -12.0f) ? 0.0f : 0.86f;
        float impulse = -rel * (1.0f + rest) / inv_mass;
        a->vx -= impulse * nx * inv_a;
        a->vy -= impulse * ny * inv_a;
        b->vx += impulse * nx * inv_b;
        b->vy += impulse * ny * inv_b;
        pachi_record_collision(m, (a->x + b->x) * 0.5f, (a->y + b->y) * 0.5f,
                               impulse, PACHI_MATERIAL_BALL,
                               (int)(a - m->balls), (int)(b - m->balls));
    }
}

static void pachi_retire_ball(pachi_model_t *m, pachi_ball_t *ball)
{
    ball->active = false;
    ball->phase = PACHI_BALL_UNUSED;
    if (m->active_count > 0) --m->active_count;
}

static void pachi_collect(pachi_model_t *m, pachi_ball_t *ball, int cup)
{
    ++m->event_serial;
    m->last_cup = cup;
    m->last_reward = 0;
    if (cup >= 0) {
        ball->phase = PACHI_BALL_CAPTURING;
        ball->capture_elapsed = 0.0f;
        ball->capture_cup = cup;
        uint32_t prev = m->score;
        pachi_score_contact(m, k_pachi_cup_points[cup]);
        m->last_reward = (int)(m->score - prev);
        m->ammo += k_pachi_cup_ammo[cup];
        if (m->ammo > 99) m->ammo = 99;
        ++m->cup_streak;
        if (cup == 2) {
            m->fever_seconds = 8.0f;
        } else if (m->cup_streak >= 2) {
            m->fever_seconds = tb_maxf(m->fever_seconds, 6.0f);
        }
    } else {
        m->cup_streak = 0;
        pachi_retire_ball(m, ball);
    }
}

static void pachi_launcher_step(pachi_model_t *m, float dt)
{
    if (m->charging) {
        m->charge_seconds = tb_minf(PACHI_CHARGE_SECONDS, m->charge_seconds + dt);
        if (m->charge_seconds + 0.00001f >= PACHI_CHARGE_SECONDS) {
            m->charge_seconds = PACHI_CHARGE_SECONDS;
        }
        m->charge_progress = mp_clampf(m->charge_seconds / PACHI_CHARGE_SECONDS, 0.0f, 1.0f);
        m->locked_power = m->charge_progress;
        m->launcher_compression = m->charge_progress;
    } else if (m->pending_slot >= 0) {
        m->pending_remaining = tb_maxf(0.0f, m->pending_remaining - dt);
        float prog = 1.0f - m->pending_remaining / PACHI_PRELOAD_SECONDS;
        float comp = PACHI_MIN_COMPRESSION + (1.0f - PACHI_MIN_COMPRESSION) * m->locked_power;
        m->launcher_compression = comp * prog * prog * (3.0f - 2.0f * prog);
        if (m->pending_remaining <= 0.000001f) {
            m->launcher_compression = comp;
            pachi_release_spring(m);
        }
    } else if (m->launcher_return > 0.0f) {
        m->launcher_return = tb_maxf(0.0f, m->launcher_return - dt);
        m->launcher_compression = m->launcher_return_start * m->launcher_return / PACHI_RETURN_SECONDS;
    } else {
        m->launcher_compression = 0.0f;
    }
}

static bool pachi_circle_time(float px, float py, float vx, float vy,
                              float radius, float limit, float *out_t)
{
    float speed2 = vx * vx + vy * vy;
    float approach = px * vx + py * vy;
    if (speed2 < 0.000001f || approach >= -0.00001f) return false;
    float sep = px * px + py * py - radius * radius;
    if (sep <= 0.0f) {
        *out_t = 0.0f;
        return true;
    }
    float disc = approach * approach - speed2 * sep;
    if (disc <= 0.0f) return false;
    float t = sep / (-approach + mp_sqrtf(disc));
    if (t < 0.0f || t > limit) return false;
    *out_t = t;
    return true;
}

static bool pachi_wall_time(const pachi_ball_t *b, const pachi_wall_t *w,
                            float limit, float *out_t)
{
    float rad = PACHI_BALL_RADIUS + PACHI_WALL_RADIUS;
    float ex = b->x + b->vx * limit;
    float ey = b->y + b->vy * limit;
    if (tb_maxf(b->x, ex) + rad < tb_minf(w->ax, w->bx) ||
        tb_minf(b->x, ex) - rad > tb_maxf(w->ax, w->bx) ||
        tb_maxf(b->y, ey) + rad < tb_minf(w->ay, w->by) ||
        tb_minf(b->y, ey) - rad > tb_maxf(w->ay, w->by)) {
        return false;
    }
    bool found = false;
    float best = limit, t = 0.0f;
    float dx = w->bx - w->ax;
    float dy = w->by - w->ay;
    float span = tb_len2f(dx, dy);
    if (span > 0.000001f) {
        float tx = dx / span, ty = dy / span;
        float nx = -ty, ny = tx;
        float offset = (b->x - w->ax) * nx + (b->y - w->ay) * ny;
        float vel = b->vx * nx + b->vy * ny;
        for (int side = -1; side <= 1; side += 2) {
            if (vel * (float)side >= -0.00001f) continue;
            t = ((float)side * rad - offset) / vel;
            if (t < 0.0f || t > best) continue;
            float along = (b->x + b->vx * t - w->ax) * tx + (b->y + b->vy * t - w->ay) * ty;
            if (along >= 0.0f && along <= span) {
                best = t;
                found = true;
            }
        }
    }
    if (pachi_circle_time(b->x - w->ax, b->y - w->ay, b->vx, b->vy, rad, best, &t)) {
        best = t;
        found = true;
    }
    if (pachi_circle_time(b->x - w->bx, b->y - w->by, b->vx, b->vy, rad, best, &t)) {
        best = t;
        found = true;
    }
    *out_t = best;
    return found;
}

static void pachi_flipper_endpoints(bool is_right, float pos,
                                    float *ax, float *ay, float *bx, float *by)
{
    float px = is_right ? 349.0f : 108.0f;
    float py = 318.0f;
    float ang = PACHI_FLIP_ANG_REST + (PACHI_FLIP_ANG_UP - PACHI_FLIP_ANG_REST) * pos;
    float c = mp_cosf(ang);
    float s = mp_sinf(ang);
    *ax = px;
    *ay = py;
    *bx = px + (is_right ? -c : c) * PACHI_FLIP_LEN;
    *by = py + s * PACHI_FLIP_LEN;
}

static void pachi_flipper_contact(pachi_model_t *m, pachi_ball_t *ball, bool is_right)
{
    float pos = is_right ? m->flip_r_pos : m->flip_l_pos;
    float fvel = is_right ? m->flip_r_vel : m->flip_l_vel;
    float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
    pachi_flipper_endpoints(is_right, pos, &ax, &ay, &bx, &by);

    const float contact = PACHI_BALL_RADIUS + PACHI_FLIP_RADIUS;
    if (ball->x + contact + 0.001f < tb_minf(ax, bx) ||
        ball->x - contact - 0.001f > tb_maxf(ax, bx) ||
        ball->y + contact + 0.001f < tb_minf(ay, by) ||
        ball->y - contact - 0.001f > tb_maxf(ay, by)) {
        return;
    }

    float dx = bx - ax;
    float dy = by - ay;
    float denom = dx * dx + dy * dy;
    float t = denom > 0.000001f
            ? mp_clampf(((ball->x - ax) * dx + (ball->y - ay) * dy) / denom, 0.0f, 1.0f)
            : 0.0f;
    float cx = ax + t * dx;
    float cy = ay + t * dy;
    float nx = ball->x - cx;
    float ny = ball->y - cy;
    float dist = tb_len2f(nx, ny);
    if (dist > contact + 0.001f) return;
    if (dist > 0.00001f) {
        nx /= dist;
        ny /= dist;
    } else {
        nx = 0.0f;
        ny = -1.0f;
    }

    float corr = tb_maxf(0.0f, contact - dist + 0.0005f);
    ball->x += nx * corr;
    ball->y += ny * corr;

    /* Surface tangential velocity from angular sweep of the flipper */
    float ang = PACHI_FLIP_ANG_REST + (PACHI_FLIP_ANG_UP - PACHI_FLIP_ANG_REST) * pos;
    float omega = (PACHI_FLIP_ANG_UP - PACHI_FLIP_ANG_REST) * fvel;
    float arm = t * PACHI_FLIP_LEN;
    float svx = (is_right ? 1.0f : -1.0f) * arm * mp_sinf(ang) * omega;
    float svy = arm * mp_cosf(ang) * omega;

    float rel_n = (ball->vx - svx) * nx + (ball->vy - svy) * ny;
    if (rel_n < 0.0f) {
        bool rising = (fvel > 0.5f && ny < -0.10f);
        float rest = rising ? 0.88f : 0.66f;
        float impulse = -(1.0f + rest) * rel_n;
        if (rising) {
            float bat_min = 145.0f + 260.0f * t;
            if (impulse < bat_min) impulse = bat_min;
        }
        ball->vx += impulse * nx;
        ball->vy += impulse * ny;
        /* Keep velocity bounded for clean swept collision behavior */
        float spd = tb_len2f(ball->vx, ball->vy);
        if (spd > 960.0f) {
            float sc = 960.0f / spd;
            ball->vx *= sc;
            ball->vy *= sc;
        }
        pachi_record_collision(m, cx + nx * PACHI_FLIP_RADIUS, cy + ny * PACHI_FLIP_RADIUS,
                               impulse, PACHI_MATERIAL_FLIPPER,
                               (int)(ball - m->balls), is_right ? 1 : 0);
    }
}

static void pachi_solve_contacts(pachi_model_t *m)
{
    for (int iter = 0; iter < 3; ++iter) {
        for (int i = 0; i < PACHI_CAPACITY; ++i) {
            if (!m->balls[i].active || m->balls[i].phase == PACHI_BALL_CAPTURING) continue;
            for (int j = i + 1; j < PACHI_CAPACITY; ++j) {
                if (!m->balls[j].active || m->balls[j].phase == PACHI_BALL_CAPTURING) continue;
                pachi_ball_contact(m, &m->balls[i], &m->balls[j]);
            }
        }
        for (int i = 0; i < PACHI_CAPACITY; ++i) {
            pachi_ball_t *b = &m->balls[i];
            if (!b->active || b->phase != PACHI_BALL_FLYING) continue;
            for (int w = 0; w < m->wall_count; ++w) pachi_wall_contact(m, b, &m->walls[w], w);
            for (int p = 0; p < m->peg_count; ++p) pachi_circle_contact(m, b, &m->pegs[p], p, false);
            for (int p = 0; p < PACHI_BUMPERS; ++p) pachi_circle_contact(m, b, &m->bumpers[p], p, true);
            pachi_flipper_contact(m, b, false);
            pachi_flipper_contact(m, b, true);
        }
    }
}

static void pachi_move_balls(pachi_model_t *m, float dt)
{
    for (int i = 0; i < PACHI_CAPACITY; ++i) {
        pachi_ball_t *b = &m->balls[i];
        if (!b->active || b->phase == PACHI_BALL_PENDING) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
    }
}

static void pachi_swept_motion(pachi_model_t *m, float dt)
{
    pachi_solve_contacts(m);
    float rem = dt;
    for (int contact = 0; contact < 32 && rem > 0.0000001f; ++contact) {
        pachi_sweep_t hit = {rem, PACHI_MATERIAL_NONE, -1, -1};
        float t = 0.0f;
        for (int i = 0; i < PACHI_CAPACITY; ++i) {
            pachi_ball_t *b = &m->balls[i];
            if (!b->active || b->phase == PACHI_BALL_CAPTURING) continue;
            for (int j = i + 1; j < PACHI_CAPACITY; ++j) {
                pachi_ball_t *other = &m->balls[j];
                if (!other->active || other->phase == PACHI_BALL_CAPTURING) continue;
                if (pachi_circle_time(b->x - other->x, b->y - other->y,
                                      b->vx - other->vx, b->vy - other->vy,
                                      2.0f * PACHI_BALL_RADIUS, hit.time, &t)) {
                    hit = (pachi_sweep_t){t, PACHI_MATERIAL_BALL, i, j};
                }
            }
            if (b->phase != PACHI_BALL_FLYING) continue;
            for (int w = 0; w < m->wall_count; ++w) {
                if (pachi_wall_time(b, &m->walls[w], hit.time, &t)) {
                    hit = (pachi_sweep_t){t, PACHI_MATERIAL_WALL, i, w};
                }
            }
            for (int p = 0; p < m->peg_count; ++p) {
                pachi_circle_t *peg = &m->pegs[p];
                if (pachi_circle_time(b->x - peg->x, b->y - peg->y, b->vx, b->vy,
                                      PACHI_BALL_RADIUS + peg->radius, hit.time, &t)) {
                    hit = (pachi_sweep_t){t, PACHI_MATERIAL_PEG, i, p};
                }
            }
            for (int p = 0; p < PACHI_BUMPERS; ++p) {
                pachi_circle_t *bmp = &m->bumpers[p];
                if (pachi_circle_time(b->x - bmp->x, b->y - bmp->y, b->vx, b->vy,
                                      PACHI_BALL_RADIUS + bmp->radius, hit.time, &t)) {
                    hit = (pachi_sweep_t){t, PACHI_MATERIAL_BUMPER, i, p};
                }
            }
        }
        pachi_move_balls(m, hit.time);
        rem -= hit.time;
        if (hit.kind == PACHI_MATERIAL_NONE) return;
        pachi_ball_t *hb = &m->balls[hit.ball];
        if (hit.kind == PACHI_MATERIAL_WALL) {
            pachi_wall_contact(m, hb, &m->walls[hit.other], hit.other);
        } else if (hit.kind == PACHI_MATERIAL_PEG) {
            pachi_circle_contact(m, hb, &m->pegs[hit.other], hit.other, false);
        } else if (hit.kind == PACHI_MATERIAL_BUMPER) {
            pachi_circle_contact(m, hb, &m->bumpers[hit.other], hit.other, true);
        } else {
            pachi_ball_contact(m, hb, &m->balls[hit.other]);
        }
    }
    pachi_solve_contacts(m);
}

static void pachi_fixed_step(pachi_model_t *m)
{
    const float dt = PACHI_FIXED_DT;
    m->elapsed += dt;
    m->power = 0.5f + 0.5f * mp_sinf(m->elapsed * 3.7f);
    m->launch_cooldown = tb_maxf(0.0f, m->launch_cooldown - dt);
    m->collision_cooldown = tb_maxf(0.0f, m->collision_cooldown - dt);
    pachi_launcher_step(m, dt);

    /* Advance spring-loaded L/R pinball flippers (snappy rise, controlled return) */
    {
        float tgt_l = m->flip_l_down ? 1.0f : 0.0f;
        float prev_l = m->flip_l_pos;
        if (m->flip_l_pos < tgt_l) m->flip_l_pos = tb_minf(tgt_l, m->flip_l_pos + 14.5f * dt);
        else if (m->flip_l_pos > tgt_l) m->flip_l_pos = tb_maxf(tgt_l, m->flip_l_pos - 8.5f * dt);
        m->flip_l_vel = (m->flip_l_pos - prev_l) / dt;

        float tgt_r = m->flip_r_down ? 1.0f : 0.0f;
        float prev_r = m->flip_r_pos;
        if (m->flip_r_pos < tgt_r) m->flip_r_pos = tb_minf(tgt_r, m->flip_r_pos + 14.5f * dt);
        else if (m->flip_r_pos > tgt_r) m->flip_r_pos = tb_maxf(tgt_r, m->flip_r_pos - 8.5f * dt);
        m->flip_r_vel = (m->flip_r_pos - prev_r) / dt;
    }
    m->combo_seconds = tb_maxf(0.0f, m->combo_seconds - dt);
    if (m->combo_seconds == 0.0f) m->combo = 0;
    m->fever_seconds = tb_maxf(0.0f, m->fever_seconds - dt);
    for (int p = 0; p < m->peg_count; ++p) {
        m->pegs[p].flash = tb_maxf(0.0f, m->pegs[p].flash - dt);
    }
    for (int b = 0; b < PACHI_BUMPERS; ++b) {
        m->bumpers[b].flash = tb_maxf(0.0f, m->bumpers[b].flash - dt);
        m->bumper_ring[b] = tb_maxf(0.0f, m->bumper_ring[b] - dt * 2.3f);
    }
    for (int i = 0; i < PACHI_CAPACITY; ++i) {
        pachi_ball_t *b = &m->balls[i];
        if (!b->active || b->phase == PACHI_BALL_PENDING) continue;
        b->age += dt;
        b->vy += PACHI_GRAVITY * dt;
        float drag = 1.0f - 0.055f * dt;
        b->vx *= drag;
        b->vy *= drag;
        if (b->phase == PACHI_BALL_CAPTURING) {
            b->capture_elapsed += dt;
            if (b->capture_elapsed + 0.0000001f >= PACHI_CAPTURE_SECONDS) {
                pachi_retire_ball(m, b);
            }
        } else if (b->x < 406.0f && b->y < 340.0f) {
            b->entered = true;
        }
    }
    pachi_swept_motion(m, dt);
    for (int i = 0; i < PACHI_CAPACITY; ++i) {
        pachi_ball_t *b = &m->balls[i];
        if (!b->active || b->phase != PACHI_BALL_FLYING) continue;
        if (b->y >= 368.0f && b->vy > 0.0f) {
            int cup = -1;
            for (int c = 0; c < 5; ++c) {
                if (tb_absf(b->x - k_pachi_cups[c]) < 13.0f) cup = c;
            }
            if (cup >= 0) {
                pachi_collect(m, b, cup);
                continue;
            }
        }
        if (b->y >= 384.0f) pachi_collect(m, b, -1);
    }
    pachi_publish_collision(m);
    m->finished = (m->ammo == 0 && m->active_count == 0);
}

static void pachi_model_advance(pachi_model_t *m, float seconds)
{
    if (!tb_finitef(seconds) || seconds <= 0.0f) return;
    m->accumulator += tb_minf(seconds, 0.06f);
    while (m->accumulator + 0.0000001f >= PACHI_FIXED_DT) {
        pachi_fixed_step(m);
        m->accumulator -= PACHI_FIXED_DT;
    }
}

/* ============================================================================
 * Mode 1: Rolling Maze Pure-C Physics Engine (Direct Port of maze_model.c)
 * ============================================================================ */

#define MAZE_BALLS                 3
#define MAZE_RINGS                 4
#define MAZE_NAV_SAMPLES           72
#define MAZE_NAV_NODES             (1 + MAZE_RINGS * MAZE_NAV_SAMPLES)
#define MAZE_MAX_WALLS             1024
#define MAZE_BALL_RADIUS           7.0f
#define MAZE_WALL_RADIUS           2.5f
#define MAZE_CONTACT_RADIUS        (MAZE_BALL_RADIUS + MAZE_WALL_RADIUS)
#define MAZE_OUTER_RADIUS          195.0f
#define MAZE_OUTER_HALF_HEIGHT     165.0f
#define MAZE_OUTER_CORNER_RADIUS   20.0f
#define MAZE_BOWL_RADIUS           36.0f
#define MAZE_FIXED_DT              (1.0f / 120.0f)
#define MAZE_GRAVITY_ACCEL         490.0f
#define MAZE_COLLISION_INTERVAL    0.035f
#define MAZE_COLLISION_MIN_IMPULSE 18.0f

typedef struct {
    float x, y;
} maze_vec2_t;

typedef struct {
    float ax, ay, bx, by;
    float min_x, min_y, max_x, max_y;
} maze_wall_t;

typedef struct {
    float x, y, vx, vy, quiet_seconds;
    bool settled;
} maze_ball_t;

typedef struct {
    float x, y, impulse, time;
    int material;
} maze_collision_t;

typedef struct {
    uint32_t session_seed, seed, level;
    maze_ball_t balls[MAZE_BALLS];
    maze_wall_t walls[MAZE_MAX_WALLS];
    int wall_count;
    int gate[MAZE_RINGS], barrier[MAZE_RINGS];
    maze_vec2_t nav[MAZE_NAV_NODES];
    float nav_distance[MAZE_NAV_NODES];
    int nav_next[MAZE_NAV_NODES];
    maze_vec2_t requested_tilt, gravity;
    float accumulator, elapsed, auto_plan_seconds;
    maze_vec2_t auto_waypoint;
    int auto_ball;
    bool automatic, complete;
    unsigned settled_count;
    maze_collision_t collision, collision_candidate;
    uint32_t collision_serial;
    float collision_cooldown;
} maze_model_t;

static const float k_maze_inner_r[MAZE_RINGS] = {36.0f, 75.0f, 114.0f, 153.0f};
static const float k_maze_lane_r[MAZE_RINGS] = {55.5f, 94.5f, 133.5f, 174.0f};

static int maze_wrapped(int sample)
{
    return (sample + MAZE_NAV_SAMPLES) % MAZE_NAV_SAMPLES;
}

static int maze_angular_steps(int a, int b)
{
    int d = (a - b + MAZE_NAV_SAMPLES) % MAZE_NAV_SAMPLES;
    return (d > MAZE_NAV_SAMPLES / 2) ? (MAZE_NAV_SAMPLES - d) : d;
}

static void maze_contour(float radius, float *height, float *corner)
{
    float blend = mp_clampf((radius - MAZE_BOWL_RADIUS) /
                            (MAZE_OUTER_RADIUS - MAZE_BOWL_RADIUS), 0.0f, 1.0f);
    *height = radius - (MAZE_OUTER_RADIUS - MAZE_OUTER_HALF_HEIGHT) * blend;
    *corner = tb_minf(radius, MAZE_BOWL_RADIUS -
                      (MAZE_BOWL_RADIUS - MAZE_OUTER_CORNER_RADIUS) * blend);
}

static maze_vec2_t maze_polar(float radius, float angle)
{
    float ux = mp_cosf(angle);
    float uy = mp_sinf(angle);
    if (radius <= MAZE_BOWL_RADIUS) {
        return (maze_vec2_t){radius * ux, radius * uy};
    }
    float ax = tb_absf(ux), ay = tb_absf(uy);
    float height = 0.0f, corner = 0.0f;
    maze_contour(radius, &height, &corner);
    float dist;
    if (ax > 0.000001f && radius * ay <= (height - corner) * ax) {
        dist = radius / ax;
    } else if (ay > 0.000001f && height * ax <= (radius - corner) * ay) {
        dist = height / ay;
    } else {
        float cx = radius - corner;
        float cy = height - corner;
        float proj = ax * cx + ay * cy;
        float disc = proj * proj - cx * cx - cy * cy + corner * corner;
        dist = proj + mp_sqrtf(tb_maxf(0.0f, disc));
    }
    return (maze_vec2_t){dist * ux, dist * uy};
}

static inline float maze_dot(maze_vec2_t a, maze_vec2_t b)
{
    return a.x * b.x + a.y * b.y;
}

static inline maze_vec2_t maze_sub(maze_vec2_t a, maze_vec2_t b)
{
    return (maze_vec2_t){a.x - b.x, a.y - b.y};
}

static inline float maze_cross(maze_vec2_t a, maze_vec2_t b)
{
    return a.x * b.y - a.y * b.x;
}

static float maze_point_seg_sq(maze_vec2_t p, maze_vec2_t a, maze_vec2_t b)
{
    maze_vec2_t ab = maze_sub(b, a);
    maze_vec2_t ap = maze_sub(p, a);
    float div = maze_dot(ab, ab);
    float t = div > 0.000001f ? mp_clampf(maze_dot(ap, ab) / div, 0.0f, 1.0f) : 0.0f;
    float dx = p.x - a.x - ab.x * t;
    float dy = p.y - a.y - ab.y * t;
    return dx * dx + dy * dy;
}

static float maze_seg_dist_sq(maze_vec2_t a, maze_vec2_t b, maze_vec2_t c, maze_vec2_t d)
{
    maze_vec2_t ab = maze_sub(b, a);
    maze_vec2_t cd = maze_sub(d, c);
    maze_vec2_t ac = maze_sub(c, a);
    float denom = maze_cross(ab, cd);
    if (tb_absf(denom) > 0.000001f) {
        float t = maze_cross(ac, cd) / denom;
        float u = maze_cross(ac, ab) / denom;
        if (t >= 0.0f && t <= 1.0f && u >= 0.0f && u <= 1.0f) return 0.0f;
    }
    float best = maze_point_seg_sq(a, c, d);
    best = tb_minf(best, maze_point_seg_sq(b, c, d));
    best = tb_minf(best, maze_point_seg_sq(c, a, b));
    return tb_minf(best, maze_point_seg_sq(d, a, b));
}

static bool maze_path_clear(const maze_model_t *m, maze_vec2_t a, maze_vec2_t b, float clearance)
{
    float min_x = tb_minf(a.x, b.x) - clearance;
    float max_x = tb_maxf(a.x, b.x) + clearance;
    float min_y = tb_minf(a.y, b.y) - clearance;
    float max_y = tb_maxf(a.y, b.y) + clearance;
    float clr2 = clearance * clearance;
    for (int i = 0; i < m->wall_count; ++i) {
        const maze_wall_t *w = &m->walls[i];
        if (max_x < w->min_x || min_x > w->max_x || max_y < w->min_y || min_y > w->max_y) {
            continue;
        }
        if (maze_seg_dist_sq(a, b, (maze_vec2_t){w->ax, w->ay},
                             (maze_vec2_t){w->bx, w->by}) < clr2) {
            return false;
        }
    }
    return true;
}

static void maze_add_wall(maze_model_t *m, maze_vec2_t a, maze_vec2_t b)
{
    if (m->wall_count >= MAZE_MAX_WALLS) return;
    m->walls[m->wall_count++] = (maze_wall_t){
        a.x, a.y, b.x, b.y,
        tb_minf(a.x, b.x), tb_minf(a.y, b.y),
        tb_maxf(a.x, b.x), tb_maxf(a.y, b.y)
    };
}

static void maze_add_contour_span(maze_model_t *m, float radius,
                                  float start, float end, int depth)
{
    maze_vec2_t a = maze_polar(radius, start);
    maze_vec2_t b = maze_polar(radius, end);
    maze_vec2_t mid = maze_polar(radius, (start + end) * 0.5f);
    if (depth < 8 && (tb_len2f(b.x - a.x, b.y - a.y) > 7.0f ||
                      maze_point_seg_sq(mid, a, b) > 0.04f)) {
        float half = (start + end) * 0.5f;
        maze_add_contour_span(m, radius, start, half, depth + 1);
        maze_add_contour_span(m, radius, half, end, depth + 1);
    } else {
        maze_add_wall(m, a, b);
    }
}

static void maze_add_arc(maze_model_t *m, float radius, float start, float sweep)
{
    int count = mp_iceilf(radius * sweep / 7.0f);
    if (count < 1) count = 1;
    for (int i = 0; i < count; ++i) {
        maze_add_contour_span(m, radius,
                              start + sweep * (float)i / (float)count,
                              start + sweep * (float)(i + 1) / (float)count, 0);
    }
}

static int maze_node_idx(int ring, int sample)
{
    return 1 + ring * MAZE_NAV_SAMPLES + maze_wrapped(sample);
}

static void maze_relax(maze_model_t *m, int cur, int nbr)
{
    if (!maze_path_clear(m, m->nav[cur], m->nav[nbr], MAZE_CONTACT_RADIUS - 0.10f)) return;
    maze_vec2_t delta = maze_sub(m->nav[cur], m->nav[nbr]);
    float dist = m->nav_distance[cur] + tb_len2f(delta.x, delta.y);
    if (dist < m->nav_distance[nbr]) {
        m->nav_distance[nbr] = dist;
        m->nav_next[nbr] = cur;
    }
}

static void maze_make_navigation(maze_model_t *m)
{
    bool visited[MAZE_NAV_NODES];
    memset(visited, 0, sizeof(visited));
    m->nav[0] = (maze_vec2_t){0.0f, 0.0f};
    for (int r = 0; r < MAZE_RINGS; ++r) {
        for (int s = 0; s < MAZE_NAV_SAMPLES; ++s) {
            m->nav[maze_node_idx(r, s)] = maze_polar(k_maze_lane_r[r],
                                                     TB_TAU_F * (float)s / (float)MAZE_NAV_SAMPLES);
        }
    }
    for (int i = 0; i < MAZE_NAV_NODES; ++i) {
        m->nav_distance[i] = FLT_MAX;
        m->nav_next[i] = -1;
    }
    m->nav_distance[0] = 0.0f;
    for (int iter = 0; iter < MAZE_NAV_NODES; ++iter) {
        int cur = -1;
        float best = FLT_MAX;
        for (int i = 0; i < MAZE_NAV_NODES; ++i) {
            if (!visited[i] && m->nav_distance[i] < best) {
                cur = i;
                best = m->nav_distance[i];
            }
        }
        if (cur < 0) break;
        visited[cur] = true;
        if (cur == 0) {
            maze_relax(m, cur, maze_node_idx(0, m->gate[0]));
            continue;
        }
        int r = (cur - 1) / MAZE_NAV_SAMPLES;
        int s = (cur - 1) % MAZE_NAV_SAMPLES;
        if (s != m->barrier[r]) maze_relax(m, cur, maze_node_idx(r, s + 1));
        if (maze_wrapped(s - 1) != m->barrier[r]) maze_relax(m, cur, maze_node_idx(r, s - 1));
        if (s == m->gate[r]) maze_relax(m, cur, (r == 0) ? 0 : maze_node_idx(r - 1, s));
        if (r + 1 < MAZE_RINGS && s == m->gate[r + 1]) {
            maze_relax(m, cur, maze_node_idx(r + 1, s));
        }
    }
}

static void maze_generate(maze_model_t *m)
{
    uint32_t code = m->seed;
    m->wall_count = 0;
    m->gate[0] = (int)(code % (uint32_t)MAZE_NAV_SAMPLES);
    code /= (uint32_t)MAZE_NAV_SAMPLES;
    for (int r = 1; r < MAZE_RINGS; ++r) {
        m->gate[r] = maze_wrapped(m->gate[r - 1] + 12 + (int)(code % 49u));
        code /= 49u;
    }
    uint32_t shuffle = 0x9b87346du;
    for (int r = 0; r < MAZE_RINGS; ++r) {
        shuffle = tb_mix_seed(shuffle ^ ((uint32_t)m->gate[r] + (uint32_t)r * 113u));
    }
    if (shuffle == 0u) shuffle = 1u;

    for (int r = 0; r < MAZE_RINGS; ++r) {
        int choices[MAZE_NAV_SAMPLES];
        int count = 0;
        for (int b = 0; b < MAZE_NAV_SAMPLES; ++b) {
            if (maze_angular_steps(b, m->gate[r]) >= 11 &&
                (r + 1 == MAZE_RINGS || maze_angular_steps(b, m->gate[r + 1]) >= 8)) {
                choices[count++] = b;
            }
        }
        for (int i = count - 1; i > 0; --i) {
            int other = (int)(tb_xorshift32(&shuffle) % (uint32_t)(i + 1));
            int saved = choices[i];
            choices[i] = choices[other];
            choices[other] = saved;
        }
        int bar = choices[code % (uint32_t)count];
        code /= (uint32_t)count;
        m->barrier[r] = bar;
        float gate_ang = TB_TAU_F * (float)m->gate[r] / (float)MAZE_NAV_SAMPLES;
        float half_gap = ((r == 0) ? 35.0f : 15.0f) * TB_PI_F / 180.0f;
        maze_add_arc(m, k_maze_inner_r[r], gate_ang + half_gap, TB_TAU_F - 2.0f * half_gap);
        float outer = (r == MAZE_RINGS - 1) ? MAZE_OUTER_RADIUS : k_maze_inner_r[r + 1];
        float ang = TB_TAU_F * ((float)bar + 0.5f) / (float)MAZE_NAV_SAMPLES;
        maze_add_wall(m, maze_polar(k_maze_inner_r[r], ang), maze_polar(outer, ang));
    }
    maze_add_arc(m, MAZE_OUTER_RADIUS, 0.0f, TB_TAU_F);
    maze_make_navigation(m);
}

static void maze_reset_balls(maze_model_t *m)
{
    uint32_t rng = m->seed ^ 0xf28e4c79u;
    if (rng == 0u) rng = 1u;
    for (int i = 0; i < MAZE_BALLS; ++i) {
        int sample = maze_wrapped(m->barrier[3] + 12 + i * 18 + (int)(tb_xorshift32(&rng) % 8u));
        maze_vec2_t p = maze_polar(k_maze_lane_r[3],
                                   TB_TAU_F * (float)sample / (float)MAZE_NAV_SAMPLES);
        m->balls[i] = (maze_ball_t){.x = p.x, .y = p.y};
    }
    m->gravity = (maze_vec2_t){0.0f, 0.0f};
    m->requested_tilt = m->gravity;
    m->accumulator = 0.0f;
    m->elapsed = 0.0f;
    m->settled_count = 0u;
    m->complete = false;
    m->auto_ball = -1;
    m->auto_plan_seconds = 0.0f;
    m->auto_waypoint = m->gravity;
    memset(&m->collision, 0, sizeof(m->collision));
    memset(&m->collision_candidate, 0, sizeof(m->collision_candidate));
    m->collision_serial = 0u;
    m->collision_cooldown = 0.0f;
}

static void maze_model_init(maze_model_t *m, uint32_t seed)
{
    memset(m, 0, sizeof(*m));
    m->session_seed = seed;
    m->seed = tb_mix_seed(seed);
    m->level = 1u;
    maze_generate(m);
    maze_reset_balls(m);
}

static void maze_model_next(maze_model_t *m)
{
    ++m->level;
    m->seed = tb_mix_seed(m->session_seed + (m->level - 1u) * 0x9e3779b9u);
    maze_generate(m);
    maze_reset_balls(m);
}

static void maze_model_set_tilt(maze_model_t *m, float x, float y)
{
    if (!tb_finitef(x) || !tb_finitef(y)) {
        x = 0.0f;
        y = 0.0f;
    }
    float mag = tb_len2f(x, y);
    if (mag > 1.0f) {
        x /= mag;
        y /= mag;
    }
    m->requested_tilt = (maze_vec2_t){x, y};
}

static void maze_model_set_auto(maze_model_t *m, bool automatic)
{
    m->automatic = automatic;
    m->auto_ball = -1;
    m->auto_plan_seconds = 0.0f;
    m->requested_tilt = (maze_vec2_t){0.0f, 0.0f};
}

static maze_vec2_t maze_plan_waypoint(const maze_model_t *m, const maze_ball_t *ball)
{
    maze_vec2_t start = {ball->x, ball->y};
    maze_vec2_t result = start;
    float best = FLT_MAX, remaining = FLT_MAX;
    for (int i = 0; i < MAZE_NAV_NODES; ++i) {
        maze_vec2_t delta = maze_sub(m->nav[i], start);
        float dist = tb_len2f(delta.x, delta.y);
        if (dist > 65.0f) continue;
        float cost = m->nav_distance[i] + dist;
        if (cost > best + 0.1f ||
            (cost >= best - 0.1f && m->nav_distance[i] >= remaining) ||
            !maze_path_clear(m, start, m->nav[i], MAZE_CONTACT_RADIUS - 0.15f)) {
            continue;
        }
        best = tb_minf(best, cost);
        remaining = m->nav_distance[i];
        result = m->nav[i];
    }
    return result;
}

static void maze_autopilot(maze_model_t *m)
{
    int sel = m->auto_ball;
    if (sel < 0 || tb_len2f(m->balls[sel].x, m->balls[sel].y) < 25.0f) {
        sel = -1;
        float nearest = FLT_MAX;
        for (int i = 0; i < MAZE_BALLS; ++i) {
            float rad = tb_len2f(m->balls[i].x, m->balls[i].y);
            if (rad >= 25.0f && rad < nearest) {
                sel = i;
                nearest = rad;
            }
        }
        if (sel != m->auto_ball) m->auto_plan_seconds = 0.0f;
        m->auto_ball = sel;
    }
    if (sel < 0) {
        m->requested_tilt = (maze_vec2_t){0.0f, 0.0f};
        return;
    }
    const maze_ball_t *ball = &m->balls[sel];
    m->auto_plan_seconds -= MAZE_FIXED_DT;
    if (m->auto_plan_seconds <= 0.0f) {
        m->auto_waypoint = maze_plan_waypoint(m, ball);
        m->auto_plan_seconds = 0.075f;
    }
    float dx = m->auto_waypoint.x - ball->x;
    float dy = m->auto_waypoint.y - ball->y;
    float dist = tb_len2f(dx, dy);
    float speed = tb_minf(58.0f, dist * 2.5f);
    float des_x = dist > 0.01f ? dx * speed / dist : 0.0f;
    float des_y = dist > 0.01f ? dy * speed / dist : 0.0f;
    float gx = ((des_x - ball->vx) * 5.2f + des_x * 0.7f) / MAZE_GRAVITY_ACCEL;
    float gy = ((des_y - ball->vy) * 5.2f + des_y * 0.7f) / MAZE_GRAVITY_ACCEL;
    float mag = tb_len2f(gx, gy);
    if (mag > 0.40f) {
        gx *= 0.40f / mag;
        gy *= 0.40f / mag;
    }
    m->requested_tilt = (maze_vec2_t){gx, gy};
}

static void maze_record_collision(maze_model_t *m, float x, float y, float impulse, int mat)
{
    if (impulse < MAZE_COLLISION_MIN_IMPULSE || impulse <= m->collision_candidate.impulse) return;
    m->collision_candidate = (maze_collision_t){x, y, impulse, m->elapsed, mat};
}

static void maze_publish_collision(maze_model_t *m)
{
    if (m->collision_cooldown > 0.0f || m->collision_candidate.impulse <= 0.0f) return;
    m->collision = m->collision_candidate;
    memset(&m->collision_candidate, 0, sizeof(m->collision_candidate));
    ++m->collision_serial;
    m->collision_cooldown = MAZE_COLLISION_INTERVAL;
}

static void maze_wall_contact(maze_model_t *m, maze_ball_t *ball, const maze_wall_t *w)
{
    if (ball->x + MAZE_CONTACT_RADIUS < w->min_x || ball->x - MAZE_CONTACT_RADIUS > w->max_x ||
        ball->y + MAZE_CONTACT_RADIUS < w->min_y || ball->y - MAZE_CONTACT_RADIUS > w->max_y) {
        return;
    }
    float abx = w->bx - w->ax;
    float aby = w->by - w->ay;
    float ab2 = abx * abx + aby * aby;
    float t = ab2 > 0.000001f
            ? mp_clampf(((ball->x - w->ax) * abx + (ball->y - w->ay) * aby) / ab2, 0.0f, 1.0f)
            : 0.0f;
    float dx = ball->x - w->ax - abx * t;
    float dy = ball->y - w->ay - aby * t;
    float sq = dx * dx + dy * dy;
    if (sq >= MAZE_CONTACT_RADIUS * MAZE_CONTACT_RADIUS) return;
    float dist = mp_sqrtf(sq);
    float nx, ny;
    if (dist > 0.0001f) {
        nx = dx / dist;
        ny = dy / dist;
    } else {
        float sz = tb_len2f(abx, aby);
        nx = sz > 0.00001f ? -aby / sz : 0.0f;
        ny = sz > 0.00001f ? abx / sz : -1.0f;
        if (nx * ball->vx + ny * ball->vy > 0.0f) {
            nx = -nx;
            ny = -ny;
        }
    }
    float depth = MAZE_CONTACT_RADIUS - dist + 0.0001f;
    ball->x += nx * depth;
    ball->y += ny * depth;
    float nspd = ball->vx * nx + ball->vy * ny;
    if (nspd < 0.0f) {
        ball->vx -= 1.46f * nspd * nx;
        ball->vy -= 1.46f * nspd * ny;
        float tspd = -ball->vx * ny + ball->vy * nx;
        float fric = tb_minf(tb_absf(tspd), -nspd * 0.075f);
        float sgn = (tspd < 0.0f) ? -1.0f : 1.0f;
        ball->vx += sgn * fric * ny;
        ball->vy -= sgn * fric * nx;
        maze_record_collision(m, w->ax + abx * t + nx * MAZE_WALL_RADIUS,
                              w->ay + aby * t + ny * MAZE_WALL_RADIUS, -1.46f * nspd, 1);
    }
}

static void maze_ball_contact(maze_model_t *m, maze_ball_t *a, maze_ball_t *b)
{
    float dx = b->x - a->x;
    float dy = b->y - a->y;
    float d2 = dx * dx + dy * dy;
    const float diam = 2.0f * MAZE_BALL_RADIUS;
    if (d2 >= diam * diam) return;
    float dist = mp_sqrtf(d2);
    float nx = (dist > 0.0001f) ? (dx / dist) : 1.0f;
    float ny = (dist > 0.0001f) ? (dy / dist) : 0.0f;
    float corr = (diam - dist + 0.0001f) * 0.5f;
    a->x -= nx * corr;
    a->y -= ny * corr;
    b->x += nx * corr;
    b->y += ny * corr;
    float rel = (b->vx - a->vx) * nx + (b->vy - a->vy) * ny;
    if (rel < 0.0f) {
        float impulse = -1.64f * rel * 0.5f;
        a->vx -= impulse * nx;
        a->vy -= impulse * ny;
        b->vx += impulse * nx;
        b->vy += impulse * ny;
        maze_record_collision(m, (a->x + b->x) * 0.5f, (a->y + b->y) * 0.5f, impulse, 4);
    }
}

static void maze_step(maze_model_t *m)
{
    m->collision_cooldown = tb_maxf(0.0f, m->collision_cooldown - MAZE_FIXED_DT);
    if (m->automatic) maze_autopilot(m);
    const float smooth = MAZE_FIXED_DT / (0.13f + MAZE_FIXED_DT);
    m->gravity.x += (m->requested_tilt.x - m->gravity.x) * smooth;
    m->gravity.y += (m->requested_tilt.y - m->gravity.y) * smooth;

    for (int i = 0; i < MAZE_BALLS; ++i) {
        maze_ball_t *b = &m->balls[i];
        float rad = tb_len2f(b->x, b->y);
        float bowl = mp_clampf((MAZE_BOWL_RADIUS - rad) / 6.0f, 0.0f, 1.0f);
        float ax = m->gravity.x * MAZE_GRAVITY_ACCEL - 18.0f * b->x * bowl;
        float ay = m->gravity.y * MAZE_GRAVITY_ACCEL - 18.0f * b->y * bowl;
        b->vx += ax * MAZE_FIXED_DT;
        b->vy += ay * MAZE_FIXED_DT;
        float spd = tb_len2f(b->vx, b->vy);
        if (spd > 0.0f) {
            float loss = (12.0f + (0.70f + 4.5f * bowl) * spd + 0.003f * spd * spd) * MAZE_FIXED_DT;
            float ret = tb_maxf(0.0f, spd - loss) / spd;
            if (spd * ret > 600.0f) ret = 600.0f / spd;
            b->vx *= ret;
            b->vy *= ret;
        }
        b->x += b->vx * MAZE_FIXED_DT;
        b->y += b->vy * MAZE_FIXED_DT;
    }

    for (int iter = 0; iter < 3; ++iter) {
        for (int i = 0; i < MAZE_BALLS; ++i) {
            for (int j = i + 1; j < MAZE_BALLS; ++j) {
                maze_ball_contact(m, &m->balls[i], &m->balls[j]);
            }
        }
        for (int i = 0; i < MAZE_BALLS; ++i) {
            for (int w = 0; w < m->wall_count; ++w) {
                maze_wall_contact(m, &m->balls[i], &m->walls[w]);
            }
        }
    }

    m->settled_count = 0u;
    for (int i = 0; i < MAZE_BALLS; ++i) {
        maze_ball_t *b = &m->balls[i];
        float rad = tb_len2f(b->x, b->y);
        float spd = tb_len2f(b->vx, b->vy);
        if (rad < 25.0f && spd < 4.0f) b->quiet_seconds += MAZE_FIXED_DT;
        else b->quiet_seconds = 0.0f;
        if (rad >= 28.0f || spd > 18.0f) b->settled = false;
        if (b->quiet_seconds > 0.75f) b->settled = true;
        if (b->settled) ++m->settled_count;
    }
    m->complete = (m->settled_count == MAZE_BALLS);
    maze_publish_collision(m);
    m->elapsed += MAZE_FIXED_DT;
}

static void maze_model_advance(maze_model_t *m, float seconds)
{
    if (!tb_finitef(seconds) || seconds <= 0.0f) return;
    m->accumulator += tb_minf(seconds, 0.06f);
    while (m->accumulator + 0.0000001f >= MAZE_FIXED_DT) {
        maze_step(m);
        m->accumulator -= MAZE_FIXED_DT;
    }
}

/* ============================================================================
 * Toy Box Unified State (Verified <= MP_APP_STATE_ARENA_BYTES)
 * ============================================================================ */

typedef struct {
    float x, y;
    float age, dur;
    int value;
    uint8_t kind; /* 0=bumper, 1=emerald cup, 2=ruby/fever cup */
    bool active;
} tb_pop_t;

typedef struct {
    float x[PACHI_TRAIL_LEN];
    float y[PACHI_TRAIL_LEN];
    uint8_t count;
} tb_trail_t;

typedef enum {
    TB_CHARGE_NONE = 0,
    TB_CHARGE_TOUCH = 1,
    TB_CHARGE_BOOT = 2,
} tb_charge_src_t;

typedef struct {
    uint8_t tab;            /* 0 = Pachinko, 1 = Rolling Maze */
    uint8_t maze_theme;     /* 0 = Celadon (#1D5B57), 1 = Amber (#7A4312) */

    /* Authoritative firmware-grade models */
    pachi_model_t pachi;
    maze_model_t maze;

    /* Pachinko UI / feedback tracking */
    tb_charge_src_t charge_src;
    int charge_bucket;
    float last_shot_power;
    bool has_last_shot;
    uint32_t last_pachi_coll;
    uint32_t last_pachi_event;
    uint32_t last_pachi_release;
    uint32_t last_pachi_bumper;
    bool pachi_finish_sfx;
    float impact_shimmer;
    uint16_t pachi_over_guard_ms;
    uint16_t maze_win_guard_ms;
    bool suppress_next_tap;
    bool suppress_next_boot_click;
    tb_trail_t trails[PACHI_CAPACITY];
    tb_pop_t pops[PACHI_MAX_POPS];
    uint32_t best_pachi_score;

    /* Maze UI / tilt / feedback tracking */
    bool maze_dragging;
    bool maze_drag_moved;
    int16_t drag_start_x;
    int16_t drag_start_y;
    float touch_tx, touch_ty;
    bool maze_started;
    bool maze_demo_used;
    bool maze_win_sfx;
    float maze_manual_sec;
    uint32_t maze_best_ds;  /* Best manual clear time in tenths of a second (0=none) */
    float auto_next_timer;
    float bowl_pulse;
    unsigned last_settled;
    uint32_t last_maze_coll;

    /* Interaction subboard handheld flipper & L+R launch chord state */
    bool ia_prev_l;
    bool ia_prev_r;
    bool ia_chord_latched;
    uint16_t ia_chord_cd_ms;
} toybox_state_t;

_Static_assert(sizeof(toybox_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "toybox_state_t must fit inside MP_APP_STATE_ARENA_BYTES (64 KiB)");

/* ============================================================================
 * View Transforms & Hit Geometry (480x480, R60 Safe)
 * ============================================================================ */

/* Pachinko playfield transform inside x=28..452, y=58..400 */
#define PACHI_VIEW_SCALE 0.98f
#define PACHI_VIEW_OX    1.86f
#define PACHI_VIEW_OY    (-9.0f)

static inline float pachi_sx(float mx) { return PACHI_VIEW_OX + mx * PACHI_VIEW_SCALE; }
static inline float pachi_sy(float my) { return PACHI_VIEW_OY + my * PACHI_VIEW_SCALE; }

/* Maze playfield transform inside x=37..443, y=66..392 */
#define MAZE_VIEW_CX     240.0f
#define MAZE_VIEW_CY     228.5f
#define MAZE_VIEW_SCALE  0.935f

static inline float maze_sx(float mx) { return MAZE_VIEW_CX + mx * MAZE_VIEW_SCALE; }
static inline float maze_sy(float my) { return MAZE_VIEW_CY + my * MAZE_VIEW_SCALE; }

/* ============================================================================
 * Populated First-Frame Seeder & FX Helpers
 * ============================================================================ */

static void tb_spawn_pop(toybox_state_t *st, float mx, float my, int value, uint8_t kind)
{
    int slot = 0;
    float oldest = -1.0f;
    for (int i = 0; i < PACHI_MAX_POPS; ++i) {
        if (!st->pops[i].active) {
            slot = i;
            break;
        }
        if (st->pops[i].age > oldest) {
            oldest = st->pops[i].age;
            slot = i;
        }
    }
    st->pops[slot] = (tb_pop_t){
        .x = mx, .y = my, .age = 0.0f, .dur = 0.85f,
        .value = value, .kind = kind, .active = true
    };
}

static void tb_pachi_seed_live_frame(toybox_state_t *st)
{
    pachi_model_t *m = &st->pachi;
    memset(st->trails, 0, sizeof(st->trails));
    memset(st->pops, 0, sizeof(st->pops));

    /* Two gleaming steel balls ALREADY mid-play in the pin matrix + 15 reserve balls */
    static const float k_live[2][4] = {
        {178.0f, 134.0f,  68.0f, 34.0f},
        {296.0f, 162.0f, -74.0f, 48.0f},
    };
    m->ammo = 15;
    m->active_count = 0;
    for (int i = 0; i < 2; ++i) {
        pachi_ball_t *b = &m->balls[i];
        memset(b, 0, sizeof(*b));
        b->active = true;
        b->entered = true;
        b->phase = PACHI_BALL_FLYING;
        b->x = k_live[i][0];
        b->y = k_live[i][1];
        b->vx = k_live[i][2];
        b->vy = k_live[i][3];
        b->capture_cup = -1;
        for (int p = 0; p < PACHI_MAX_PEGS; ++p) b->peg_hit_at[p] = -1.0f;
        for (int bm = 0; bm < PACHI_BUMPERS; ++bm) b->bumper_hit_at[bm] = -1.0f;
        ++m->active_count;

        /* Pre-seed short trail behind live starter balls so Frame 1 feels in motion */
        tb_trail_t *tr = &st->trails[i];
        tr->count = 3u;
        for (int k = 0; k < 3; ++k) {
            float back = (float)(2 - k) * 0.018f;
            tr->x[k] = b->x - b->vx * back;
            tr->y[k] = b->y - b->vy * back;
        }
    }
    pachi_solve_contacts(m);
    st->last_pachi_coll = m->collision_serial;
    st->last_pachi_event = m->event_serial;
    st->last_pachi_release = m->release_serial;
    st->last_pachi_bumper = m->bumper_serial;
    st->pachi_finish_sfx = false;
    st->charge_src = TB_CHARGE_NONE;
    st->charge_bucket = -1;
    st->impact_shimmer = 0.0f;
}

static void tb_reset_pachinko(mp_ctx_t *ctx, toybox_state_t *st, bool next_board)
{
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
    if (next_board) {
        st->pachi.board_variant = (st->pachi.board_variant % 3u) + 1u;
    }
    pachi_model_reset(&st->pachi);
    tb_pachi_seed_live_frame(st);
    st->has_last_shot = false;
    st->pachi_over_guard_ms = 0u;
}

static void tb_reset_maze_flags(toybox_state_t *st)
{
    st->maze_dragging = false;
    st->maze_drag_moved = false;
    st->touch_tx = 0.0f;
    st->touch_ty = 0.0f;
    st->maze_started = false;
    st->maze_demo_used = st->maze.automatic;
    st->maze_win_sfx = false;
    st->maze_manual_sec = 0.0f;
    st->maze_win_guard_ms = 0u;
    st->auto_next_timer = 0.0f;
    st->bowl_pulse = 0.0f;
    st->last_settled = 0u;
    st->last_maze_coll = st->maze.collision_serial;
}

static void tb_cancel_pachi_charge(mp_ctx_t *ctx, toybox_state_t *st)
{
    if (st->charge_src != TB_CHARGE_NONE) {
        pachi_model_cancel_charge(&st->pachi);
        st->charge_src = TB_CHARGE_NONE;
        st->charge_bucket = -1;
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

/* ============================================================================
 * Audio & Haptic Feedback Dispatch (Event-Serial Driven)
 * ============================================================================ */

static void tb_save_scores(mp_ctx_t *ctx, const toybox_state_t *st)
{
    if (!ctx || !ctx->store || !st) return;
    bool changed = false;
    if (st->best_pachi_score > ctx->store->best_hop) {
        ctx->store->best_hop = st->best_pachi_score;
        changed = true;
    }
    if (st->maze_best_ds > 0u) {
        uint16_t ds16 = (st->maze_best_ds > 65535u) ? 65535u : (uint16_t)st->maze_best_ds;
        if (ctx->store->best_react_aud_ms == 0u || ds16 < ctx->store->best_react_aud_ms) {
            ctx->store->best_react_aud_ms = ds16;
            changed = true;
        }
    }
    if (changed && ctx->request_save) {
        ctx->request_save(ctx);
    }
}

static void tb_pachi_feedback(mp_ctx_t *ctx, toybox_state_t *st)
{
    pachi_model_t *m = &st->pachi;

    /* 1. High score persistence */
    if (m->score > st->best_pachi_score) {
        st->best_pachi_score = m->score;
        tb_save_scores(ctx, st);
    }

    /* 2. Charging ratchet ticks & continuous spring tension motor PWM */
    if (m->charging) {
        int bucket = (int)(m->charge_progress * 10.0f);
        if (bucket > 10) bucket = 10;
        if (ctx && ctx->haptic_pwm) {
            ctx->haptic_pwm(ctx, (uint8_t)(12.0f + m->charge_progress * 48.0f));
        }
        if (bucket > st->charge_bucket) {
            st->charge_bucket = bucket;
            if (bucket > 0) {
                if (ctx && ctx->audio) {
                    mp_audio_note(ctx->audio, MP_WAVE_CLICK,
                                  245.0f + (float)bucket * 18.0f,
                                  260.0f + (float)bucket * 18.0f,
                                  bucket == 10 ? 48u : 22u, 0.14f);
                }
                if ((bucket % 3 == 0 || bucket == 10) && ctx && ctx->haptic) {
                    ctx->haptic(ctx, bucket == 10 ? MP_HAPTIC_CLICK : MP_HAPTIC_TICK);
                }
            }
        }
    }

    /* 3. Spring release twang */
    if (m->release_serial != st->last_pachi_release) {
        st->last_pachi_release = m->release_serial;
        st->last_shot_power = m->locked_power;
        st->has_last_shot = true;
        if (ctx && ctx->audio) {
            float base = 250.0f + m->locked_power * 110.0f;
            mp_audio_note(ctx->audio, MP_WAVE_PLUCK, base, base * 0.78f, 95u, 0.28f);
        }
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }

    /* 4. Bumper floating +50 / +100 score popup */
    if (m->bumper_serial != st->last_pachi_bumper) {
        st->last_pachi_bumper = m->bumper_serial;
        int bi = m->last_bumper_hit;
        if (bi >= 0 && bi < PACHI_BUMPERS) {
            tb_spawn_pop(st, m->bumpers[bi].x, m->bumpers[bi].y - 16.0f,
                         m->last_bumper_pts, 0u);
        }
    }

    /* 5. Material-coded collision chime + micro-haptics */
    if (m->collision_serial != st->last_pachi_coll) {
        st->last_pachi_coll = m->collision_serial;
        const pachi_collision_t *c = &m->collision;
        float str = mp_clampf((c->impulse - 18.0f) / 620.0f, 0.0f, 1.0f);
        st->impact_shimmer = tb_maxf(st->impact_shimmer, str);
        if (ctx && ctx->audio) {
            float x_norm = mp_clampf((c->x - 43.0f) / 400.0f, 0.0f, 1.0f);
            if (c->material == PACHI_MATERIAL_BUMPER) {
                float hz = (c->other == 2) ? 660.0f : 523.25f;
                mp_audio_note(ctx->audio, MP_WAVE_BOWL, hz, hz * 1.04f,
                              90u, 0.20f + 0.14f * str);
            } else if (c->material == PACHI_MATERIAL_PEG) {
                float hz = 780.0f + x_norm * 540.0f;
                mp_audio_note(ctx->audio, MP_WAVE_SINE, hz, hz * 0.98f,
                              36u, 0.10f + 0.12f * str);
            } else if (c->material == PACHI_MATERIAL_BALL) {
                mp_audio_note(ctx->audio, MP_WAVE_SINE, 1180.0f, 1140.0f,
                              42u, 0.12f + 0.12f * str);
            } else if (c->material == PACHI_MATERIAL_FLIPPER) {
                mp_audio_note(ctx->audio, MP_WAVE_PLUCK, 360.0f + 80.0f * str, 250.0f,
                              48u, 0.16f + 0.12f * str);
            } else if (c->material == PACHI_MATERIAL_WALL && c->impulse > 90.0f) {
                mp_audio_note(ctx->audio, MP_WAVE_CLICK, 300.0f, 260.0f,
                              26u, 0.09f + 0.08f * str);
            }
        }
        if (ctx && ctx->haptic) {
            if (c->material == PACHI_MATERIAL_BUMPER || c->material == PACHI_MATERIAL_FLIPPER) {
                ctx->haptic(ctx, MP_HAPTIC_CLICK);
            } else if ((c->material == PACHI_MATERIAL_PEG || c->material == PACHI_MATERIAL_BALL) &&
                       c->impulse > 95.0f) {
                ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
        }
    }

    /* 6. Catch cup reward & FEVER celebration */
    if (m->event_serial != st->last_pachi_event) {
        st->last_pachi_event = m->event_serial;
        if (m->last_cup >= 0 && m->last_cup < 5 && m->last_reward > 0) {
            bool is_ruby = (m->last_cup == 2 || m->fever_seconds > 0.0f);
            tb_spawn_pop(st, k_pachi_cups[m->last_cup], 342.0f,
                         m->last_reward, is_ruby ? 2u : 1u);
            if (ctx && ctx->audio) {
                if (m->last_cup == 2) {
                    mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                    mp_audio_note(ctx->audio, MP_WAVE_BOWL, 1046.5f, 1046.5f, 170u, 0.28f);
                } else {
                    mp_audio_sfx(ctx->audio, MP_SFX_COIN);
                }
            }
            if (ctx && ctx->haptic) {
                ctx->haptic(ctx, (m->last_cup == 2) ? MP_HAPTIC_HEAVY : MP_HAPTIC_DOUBLE);
            }
        }
    }

    /* 7. Round complete chime */
    if (m->finished && !st->pachi_finish_sfx) {
        st->pachi_finish_sfx = true;
        st->pachi_over_guard_ms = 450u;
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    }
}

static void tb_maze_feedback(mp_ctx_t *ctx, toybox_state_t *st)
{
    maze_model_t *m = &st->maze;

    /* 1. Wall / steel ball collision feedback */
    if (m->collision_serial != st->last_maze_coll) {
        st->last_maze_coll = m->collision_serial;
        const maze_collision_t *c = &m->collision;
        float str = mp_clampf((c->impulse - 18.0f) / 360.0f, 0.0f, 1.0f);
        if (ctx && ctx->audio) {
            if (c->material == 4) {
                mp_audio_note(ctx->audio, MP_WAVE_SINE, 1140.0f, 1110.0f,
                              40u, 0.12f + 0.12f * str);
            } else if (c->impulse > 40.0f) {
                float hz = 280.0f + str * 140.0f;
                mp_audio_note(ctx->audio, MP_WAVE_CLICK, hz, hz * 0.85f,
                              26u, 0.09f + 0.10f * str);
            }
        }
        if (ctx && ctx->haptic && (c->material == 4 || c->impulse > 85.0f)) {
            ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }

    /* 2. Ball settled in central shallow bowl */
    if (m->settled_count > st->last_settled) {
        st->bowl_pulse = 1.0f;
        if (!m->complete) {
            static const float k_chimes[3] = {523.25f, 659.25f, 783.99f};
            unsigned idx = (m->settled_count >= 1u && m->settled_count <= 3u)
                         ? (m->settled_count - 1u) : 0u;
            if (ctx && ctx->audio) {
                mp_audio_note(ctx->audio, MP_WAVE_BOWL, k_chimes[idx], k_chimes[idx],
                              150u, 0.24f);
            }
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        }
    }
    st->last_settled = m->settled_count;

    /* 3. All 3 steel balls settled -> 3/3 过关! */
    if (m->complete && !st->maze_win_sfx) {
        st->maze_win_sfx = true;
        st->maze_win_guard_ms = 450u;
        st->bowl_pulse = 1.0f;
        if (!st->maze_demo_used && st->maze_started) {
            uint32_t ds = (uint32_t)(st->maze_manual_sec * 10.0f + 0.5f);
            if (ds < 1u) ds = 1u;
            if (st->maze_best_ds == 0u || ds < st->maze_best_ds) {
                st->maze_best_ds = ds;
                tb_save_scores(ctx, st);
            }
        }
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    } else if (!m->complete) {
        st->maze_win_sfx = false;
    }
}

/* ============================================================================
 * Lifecycle: on_enter / on_exit / on_tick / on_input
 * ============================================================================ */

static void tb_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    toybox_state_t *st = (toybox_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));

    uint8_t init_tab = (tab <= 1u) ? tab : (ctx ? ctx->initial_tab : 0u);
    st->tab = (init_tab == 1u) ? 1u : 0u;
    st->maze_theme = 0u; /* Celadon default */

    uint32_t seed = ((ctx ? ctx->now_ms : 12345u) ^ 0x5A3C91E7u) | 1u;
    pachi_model_init(&st->pachi, seed);
    tb_pachi_seed_live_frame(st);

    maze_model_init(&st->maze, seed ^ 0x31415927u);
    tb_reset_maze_flags(st);

    st->best_pachi_score = (ctx && ctx->store) ? ctx->store->best_hop : 0u;
    st->maze_best_ds = (ctx && ctx->store) ? ctx->store->best_react_aud_ms : 0u;
}

static bool tb_on_back(mp_ctx_t *ctx, void *state)
{
    toybox_state_t *st = (toybox_state_t *)state;
    if (st) {
        tb_cancel_pachi_charge(ctx, st);
        st->maze_dragging = false;
        st->suppress_next_tap = false;
        st->suppress_next_boot_click = false;
        maze_model_set_tilt(&st->maze, 0.0f, 0.0f);
    }
    return false;
}

static void tb_exit(mp_ctx_t *ctx, void *state)
{
    toybox_state_t *st = (toybox_state_t *)state;
    if (st) {
        tb_cancel_pachi_charge(ctx, st);
        st->maze_dragging = false;
        maze_model_set_tilt(&st->maze, 0.0f, 0.0f);
        tb_save_scores(ctx, st);
    } else if (ctx && ctx->haptic_pwm) {
        ctx->haptic_pwm(ctx, 0u);
    }
}

static float tb_deadzone_tilt(float deg)
{
    const float dz = 2.8f;
    if (deg > dz) return mp_clampf((deg - dz) / 26.0f, 0.0f, 1.0f);
    if (deg < -dz) return mp_clampf((deg + dz) / 26.0f, -1.0f, 0.0f);
    return 0.0f;
}

static void tb_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    toybox_state_t *st = (toybox_state_t *)state;
    if (!st || dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;
    float dt = (float)dt_ms * 0.001f;

    if (st->pachi_over_guard_ms > 0u) {
        st->pachi_over_guard_ms = (dt_ms >= st->pachi_over_guard_ms)
                                      ? 0u
                                      : (uint16_t)(st->pachi_over_guard_ms - dt_ms);
    }
    if (st->maze_win_guard_ms > 0u) {
        st->maze_win_guard_ms = (dt_ms >= st->maze_win_guard_ms)
                                    ? 0u
                                    : (uint16_t)(st->maze_win_guard_ms - dt_ms);
    }
    if (st->ia_chord_cd_ms > 0u) {
        st->ia_chord_cd_ms = (dt_ms >= st->ia_chord_cd_ms)
                                 ? 0u
                                 : (uint16_t)(st->ia_chord_cd_ms - dt_ms);
    }

    const mp_sensors_t *ia_sen = ctx ? ctx->sensors : NULL;
    const bool kl = ia_sen && ia_sen->interact_ready && ia_sen->interact_key_l;
    const bool kr = ia_sen && ia_sen->interact_ready && ia_sen->interact_key_r;

    if (st->tab == 0u) {
        /* Direct physical pinball flipper drive: hold L/R to raise, release to drop; L+R chord launches ball */
        st->pachi.flip_l_down = kl;
        st->pachi.flip_r_down = kr;
        if ((kl && !st->ia_prev_l) || (kr && !st->ia_prev_r)) {
            if (ctx && ctx->audio) mp_audio_note(ctx->audio, MP_WAVE_CLICK, 310.0f, 520.0f, 22u, 0.14f);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        if (kl && kr) {
            if (!st->ia_chord_latched && st->ia_chord_cd_ms == 0u) {
                st->ia_chord_latched = true;
                st->ia_chord_cd_ms = 280u;
                if (st->pachi.finished) {
                    if (st->pachi_over_guard_ms == 0u) {
                        tb_reset_pachinko(ctx, st, false);
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    }
                } else if (st->charge_src == TB_CHARGE_NONE) {
                    if (pachi_model_launch(&st->pachi, -1.0f) && ctx && ctx->haptic) {
                        ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    }
                }
            }
        } else {
            st->ia_chord_latched = false;
        }
        st->ia_prev_l = kl;
        st->ia_prev_r = kr;

        pachi_model_advance(&st->pachi, dt);
        st->impact_shimmer = tb_maxf(0.0f, st->impact_shimmer - dt * 5.0f);

        /* Update per-ball short motion trails */
        for (int i = 0; i < PACHI_CAPACITY; ++i) {
            const pachi_ball_t *b = &st->pachi.balls[i];
            tb_trail_t *tr = &st->trails[i];
            if (!b->active || b->phase != PACHI_BALL_FLYING) {
                tr->count = 0u;
                continue;
            }
            if (tr->count < PACHI_TRAIL_LEN) {
                tr->x[tr->count] = b->x;
                tr->y[tr->count] = b->y;
                ++tr->count;
            } else {
                for (int k = 0; k < PACHI_TRAIL_LEN - 1; ++k) {
                    tr->x[k] = tr->x[k + 1];
                    tr->y[k] = tr->y[k + 1];
                }
                tr->x[PACHI_TRAIL_LEN - 1] = b->x;
                tr->y[PACHI_TRAIL_LEN - 1] = b->y;
            }
        }

        /* Advance floating score popups */
        for (int i = 0; i < PACHI_MAX_POPS; ++i) {
            if (!st->pops[i].active) continue;
            st->pops[i].age += dt;
            if (st->pops[i].age >= st->pops[i].dur) st->pops[i].active = false;
        }

        tb_pachi_feedback(ctx, st);
    } else {
        st->pachi.flip_l_down = false;
        st->pachi.flip_r_down = false;
        st->ia_prev_l = kl;
        st->ia_prev_r = kr;
        st->ia_chord_latched = false;

        /* Rolling Maze: rotated IMU gravity is primary; L/R keys give gentle micro-nudge assist */
        if ((kl || kr) && st->maze.automatic && !st->maze.complete) {
            maze_model_set_auto(&st->maze, false);
        }
        if (!st->maze.automatic) {
            float tx = 0.0f, ty = 0.0f;
            if (st->maze.complete) {
                st->maze_dragging = false;
                st->touch_tx = 0.0f;
                st->touch_ty = 0.0f;
            } else if (st->maze_dragging) {
                tx = st->touch_tx;
                ty = st->touch_ty;
            } else {
                /* Smoothly decay lingering virtual tilt after touch release */
                st->touch_tx *= tb_maxf(0.0f, 1.0f - dt * 10.0f);
                st->touch_ty *= tb_maxf(0.0f, 1.0f - dt * 10.0f);
                if (tb_absf(st->touch_tx) < 0.01f) st->touch_tx = 0.0f;
                if (tb_absf(st->touch_ty) < 0.01f) st->touch_ty = 0.0f;

                const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
                if (sen && sen->joystick_ready &&
                    (sen->joy_x > 8 || sen->joy_x < -8 || sen->joy_y > 8 || sen->joy_y < -8)) {
                    tx = mp_clampf((float)sen->joy_x * 0.01f, -1.0f, 1.0f);
                    ty = mp_clampf((float)sen->joy_y * 0.01f, -1.0f, 1.0f);
                } else if (sen && sen->imu_valid) {
                    tx = tb_deadzone_tilt(sen->roll_deg);
                    ty = tb_deadzone_tilt(sen->pitch_deg);
                }
                if (kl && !kr) tx -= 0.48f;
                else if (kr && !kl) tx += 0.48f;
                else if (kl && kr) ty -= 0.42f;
                tx = mp_clampf(tx + st->touch_tx, -1.0f, 1.0f);
                ty = mp_clampf(ty + st->touch_ty, -1.0f, 1.0f);
            }
            maze_model_set_tilt(&st->maze, tx, ty);
            if (!st->maze_demo_used && !st->maze.complete && tb_len2f(tx, ty) > 0.04f) {
                st->maze_started = true;
            }
        }

        maze_model_advance(&st->maze, dt);
        st->bowl_pulse = tb_maxf(0.0f, st->bowl_pulse - dt * 1.8f);

        if (st->maze_started && !st->maze.complete && !st->maze_demo_used) {
            st->maze_manual_sec += dt;
        }
        if (st->maze.automatic && st->maze.complete) {
            st->auto_next_timer += dt;
            if (st->auto_next_timer >= 2.8f) {
                maze_model_next(&st->maze);
                st->maze_theme = (uint8_t)((st->maze.level - 1u) & 1u);
                tb_reset_maze_flags(st);
            }
        } else {
            st->auto_next_timer = 0.0f;
        }

        tb_maze_feedback(ctx, st);
    }
}

static bool tb_hit_plunger(int x, int y)
{
    /* Bottom-right physical plunger key (x=294..434, y=414..456) OR right shooter lane */
    return (x >= 286 && x <= 452 && y >= 404 && y <= 474) ||
           (x >= 400 && x <= 452 && y >= 150 && y <= 404);
}

static void tb_begin_pachi_charge(mp_ctx_t *ctx, toybox_state_t *st, tb_charge_src_t src)
{
    if (st->pachi.finished) {
        if (st->pachi_over_guard_ms > 0u) return;
        tb_reset_pachinko(ctx, st, false);
        if (src == TB_CHARGE_TOUCH) st->suppress_next_tap = true;
        else if (src == TB_CHARGE_BOOT) st->suppress_next_boot_click = true;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }
    if (st->charge_src == src) {
        tb_cancel_pachi_charge(ctx, st);
    }
    if (st->charge_src != TB_CHARGE_NONE) return;
    if (pachi_model_begin_charge(&st->pachi)) {
        st->charge_src = src;
        st->charge_bucket = -1;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx && ctx->audio) mp_audio_note(ctx->audio, MP_WAVE_CLICK, 235.0f, 250.0f, 28u, 0.14f);
    }
}

static void tb_release_pachi_charge(mp_ctx_t *ctx, toybox_state_t *st, tb_charge_src_t src)
{
    if (st->charge_src != src) return;
    st->charge_src = TB_CHARGE_NONE;
    st->charge_bucket = -1;
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
    if (pachi_model_release_charge(&st->pachi)) {
        if (src == TB_CHARGE_TOUCH) st->suppress_next_tap = true;
        else if (src == TB_CHARGE_BOOT) st->suppress_next_boot_click = true;
    }
}

static void tb_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    toybox_state_t *st = (toybox_state_t *)state;
    if (!st || !ev) return;

    /* Physical BOOT button: continuous hold/release plunger in Pachinko; click-only reset/next in Maze */
    if (ev->type == MP_INP_BOOT_DOWN) {
        st->suppress_next_boot_click = false;
        if (st->tab == 0u) {
            tb_begin_pachi_charge(ctx, st, TB_CHARGE_BOOT);
        }
        return;
    }
    if (ev->type == MP_INP_BOOT_UP) {
        if (st->tab == 0u) {
            tb_release_pachi_charge(ctx, st, TB_CHARGE_BOOT);
        }
        return;
    }
    if (ev->type == MP_INP_BOOT_HOLD) {
        /* Consumed while holding plunger so system settings overlay does not interrupt */
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->suppress_next_boot_click) {
            st->suppress_next_boot_click = false;
            return;
        }
        if (st->tab == 0u) {
            if (st->pachi.finished) {
                if (st->pachi_over_guard_ms > 0u) return;
                tb_reset_pachinko(ctx, st, false);
            } else if (st->charge_src == TB_CHARGE_NONE) {
                pachi_model_launch(&st->pachi, -1.0f);
            }
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            if (st->maze.complete) {
                if (st->maze_win_guard_ms > 0u) return;
                maze_model_next(&st->maze);
                st->maze_theme = (uint8_t)((st->maze.level - 1u) & 1u);
            } else {
                maze_reset_balls(&st->maze);
            }
            tb_reset_maze_flags(st);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        return;
    }

    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        bool right = (ev->type == MP_INP_INTERACT_RIGHT);
        if (st->tab == 0u) {
            /* Tab 0: L/R drive left/right flippers directly in tb_tick; L+R chord launches ball */
            if (st->pachi.finished && st->pachi_over_guard_ms == 0u) {
                tb_reset_pachinko(ctx, st, false);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
        } else {
            if (st->maze.complete) {
                if (st->maze_win_guard_ms == 0u) {
                    maze_model_next(&st->maze);
                    st->maze_theme = (uint8_t)((st->maze.level - 1u) & 1u);
                    tb_reset_maze_flags(st);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else {
                if (st->maze.automatic) maze_model_set_auto(&st->maze, false);
                st->touch_tx = mp_clampf(st->touch_tx + (right ? 0.34f : -0.34f), -0.80f, 0.80f);
                if (!st->maze_demo_used) st->maze_started = true;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
        }
        return;
    }

    /* Raw touch press/drag/release for Pachinko spring hold & Maze virtual tilt */
    if (ev->type == MP_INP_DOWN) {
        st->suppress_next_tap = false;
        if (st->tab == 0u) {
            if (tb_hit_plunger(ev->x, ev->y)) {
                tb_begin_pachi_charge(ctx, st, TB_CHARGE_TOUCH);
                return;
            }
        } else if (!st->maze.complete) {
            if (ev->y >= 58 && ev->y <= 402 && ev->x >= 28 && ev->x <= 452) {
                st->maze_dragging = true;
                st->maze_drag_moved = false;
                st->drag_start_x = ev->x;
                st->drag_start_y = ev->y;
                if (st->maze.automatic) maze_model_set_auto(&st->maze, false);
                float rx = ((float)ev->x - MAZE_VIEW_CX) / 145.0f;
                float ry = ((float)ev->y - MAZE_VIEW_CY) / 125.0f;
                if (tb_len2f(rx, ry) > 0.16f) {
                    st->touch_tx = mp_clampf(rx, -1.0f, 1.0f);
                    st->touch_ty = mp_clampf(ry, -1.0f, 1.0f);
                } else {
                    st->touch_tx = 0.0f;
                    st->touch_ty = 0.0f;
                }
                return;
            }
        }
        return;
    }

    if (ev->type == MP_INP_MOVE) {
        if (st->tab == 1u && st->maze_dragging && !st->maze.complete) {
            float ddx = (float)(ev->x - st->drag_start_x);
            float ddy = (float)(ev->y - st->drag_start_y);
            if (ddx * ddx + ddy * ddy > 81.0f) st->maze_drag_moved = true;
            if (st->maze_drag_moved) {
                /* Keep a small neutral area when dragging back to the origin. */
                float distance = tb_len2f(ddx, ddy);
                float gain = distance > 8.0f ? (distance - 8.0f) / (77.0f * distance) : 0.0f;
                float vx = ddx * gain;
                float vy = ddy * gain;
                float mag = tb_len2f(vx, vy);
                if (mag > 1.0f) {
                    vx /= mag;
                    vy /= mag;
                }
                st->touch_tx = vx;
                st->touch_ty = vy;
            }
            return;
        }
        return;
    }

    if (ev->type == MP_INP_UP) {
        if (st->tab == 0u && st->charge_src == TB_CHARGE_TOUCH) {
            tb_release_pachi_charge(ctx, st, TB_CHARGE_TOUCH);
            return;
        }
        if (st->tab == 1u && st->maze_dragging) {
            st->maze_dragging = false;
            return;
        }
        return;
    }

    /* Tap / Double-Tap UI controls */
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Top-left machined Back indent centered at (52, 32) */
    if (ev->x < 96 && ev->y < 58) {
        tb_cancel_pachi_charge(ctx, st);
        st->maze_dragging = false;
        st->suppress_next_tap = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx && ctx->pause_app) ctx->pause_app(ctx);
        else if (ctx && ctx->go_home) ctx->go_home(ctx);
        return;
    }

    /* Top-right machined square button centered at (412, 32): 重来 or 青瓷/琥珀 */
    if (ev->x >= 372 && ev->y < 58) {
        if (st->tab == 0u) {
            tb_reset_pachinko(ctx, st, false);
        } else {
            st->maze_theme ^= 1u;
        }
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }

    /* Top recessed mechanical LCD plaque (x=118..362): cycle Pachinko board or reset Maze */
    if (ev->x >= 96 && ev->x < 372 && ev->y < 58) {
        if (st->tab == 0u) {
            tb_reset_pachinko(ctx, st, true);
        } else {
            maze_reset_balls(&st->maze);
            tb_reset_maze_flags(st);
        }
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Bottom machined control deck (y=404..474) */
    if (ev->y >= 404) {
        /* Left twin square mode keys: 弹珠 (x=47..105) | 迷宫 (x=109..167) */
        if (ev->x >= 34 && ev->x < 107) {
            if (st->tab != 0u) {
                st->maze_dragging = false;
                maze_model_set_tilt(&st->maze, 0.0f, 0.0f);
                st->tab = 0u;
                if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        if (ev->x >= 107 && ev->x < 176) {
            if (st->tab != 1u) {
                tb_cancel_pachi_charge(ctx, st);
                st->tab = 1u;
                if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        /* Maze recessed AUTO toggle key (x=184..252) */
        if (st->tab == 1u && ev->x >= 176 && ev->x < 262) {
            bool next_auto = !st->maze.automatic;
            st->maze_dragging = false;
            maze_model_set_auto(&st->maze, next_auto);
            if (next_auto) st->maze_demo_used = true;
            if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        /* Synthetic tap fallback on Pachinko plunger key (x=294..434) */
        if (st->tab == 0u && ev->x >= 286) {
            if (st->suppress_next_tap) {
                st->suppress_next_tap = false;
                return;
            }
            if (st->pachi.finished) {
                if (st->pachi_over_guard_ms == 0u) tb_reset_pachinko(ctx, st, false);
            } else {
                pachi_model_launch(&st->pachi, -1.0f);
            }
            return;
        }
    }

    /* In-field overlay CTA taps */
    if (st->tab == 0u && st->pachi.finished && st->pachi_over_guard_ms == 0u &&
        mp_ui_hit_rect(ev->x, ev->y, 146, 266, 188, 56)) {
        tb_reset_pachinko(ctx, st, false);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }
    if (st->tab == 1u && st->maze.complete && st->maze_win_guard_ms == 0u &&
        mp_ui_hit_rect(ev->x, ev->y, 150, 286, 180, 56)) {
        maze_model_next(&st->maze);
        st->maze_theme = (uint8_t)((st->maze.level - 1u) & 1u);
        tb_reset_maze_flags(st);
        if (ctx && ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }
}

/* ============================================================================
 * High-Craft V4 Hardware Material Primitives
 * (Brushed Aluminum, Radial Glazed Enamel, Chrome Bearing Balls, Screws, Keys)
 * ============================================================================ */

/* Exact 0..256 -> 0..255 integer square-root LUT for zero-sqrtf linear radial gradients */
static const uint8_t k_tb_sqrt256[257] = {
      0,  16,  23,  28,  32,  36,  39,  42,  45,  48,  50,  53,  55,  57,  60,  62,
     64,  66,  68,  70,  71,  73,  75,  77,  78,  80,  81,  83,  84,  86,  87,  89,
     90,  92,  93,  94,  96,  97,  98, 100, 101, 102, 103, 105, 106, 107, 108, 109,
    110, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126,
    128, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142,
    143, 144, 144, 145, 146, 147, 148, 149, 150, 151, 151, 152, 153, 154, 155, 156,
    156, 157, 158, 159, 160, 160, 161, 162, 163, 164, 164, 165, 166, 167, 167, 168,
    169, 170, 170, 171, 172, 173, 173, 174, 175, 176, 176, 177, 178, 178, 179, 180,
    181, 181, 182, 183, 183, 184, 185, 185, 186, 187, 187, 188, 189, 189, 190, 191,
    192, 192, 193, 193, 194, 195, 195, 196, 197, 197, 198, 199, 199, 200, 201, 201,
    202, 202, 203, 204, 204, 205, 206, 206, 207, 207, 208, 209, 209, 210, 210, 211,
    212, 212, 213, 213, 214, 215, 215, 216, 216, 217, 218, 218, 219, 219, 220, 220,
    221, 222, 222, 223, 223, 224, 224, 225, 226, 226, 227, 227, 228, 228, 229, 229,
    230, 231, 231, 232, 232, 233, 233, 234, 234, 235, 235, 236, 236, 237, 238, 238,
    239, 239, 240, 240, 241, 241, 242, 242, 243, 243, 244, 244, 245, 245, 246, 246,
    247, 247, 248, 248, 249, 249, 250, 250, 251, 251, 252, 252, 253, 253, 254, 254,
    255
};

static inline uint16_t tb_rgb565_clamped(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return mp_rgb565_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static inline uint32_t tb_lerp_rgb888(uint32_t a, uint32_t b, int t)
{
    if (t <= 0) return a;
    if (t >= 255) return b;
    int inv = 255 - t;
    int ar = (int)((a >> 16) & 0xFFu), ag = (int)((a >> 8) & 0xFFu), ab = (int)(a & 0xFFu);
    int br = (int)((b >> 16) & 0xFFu), bg = (int)((b >> 8) & 0xFFu), bb = (int)(b & 0xFFu);
    uint32_t rr = (uint32_t)((ar * inv + br * t + 127) / 255);
    uint32_t rg = (uint32_t)((ag * inv + bg * t + 127) / 255);
    uint32_t rb = (uint32_t)((ab * inv + bb * t + 127) / 255);
    return (rr << 16) | (rg << 8) | rb;
}

static void tb_fill_radial_rrect(mp_canvas_t *fb, int rx, int ry, int rw, int rh, int cr,
                                 int gcx, int gcy, int max_r,
                                 uint32_t c_inner, uint32_t c_mid, uint32_t c_rim,
                                 int grain_amp)
{
    if (!fb || !fb->pixels || rw <= 0 || rh <= 0) return;
    int x0 = mp_clampi(rx, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(ry, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(rx + rw, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(ry + rh, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    int max_cr = (rw < rh ? rw : rh) / 2;
    if (cr > max_cr) cr = max_cr;
    if (cr < 0) cr = 0;
    int max_r2 = max_r * max_r;
    if (max_r2 < 1) max_r2 = 1;
    bool use_mul = (max_r2 > 256);
    uint32_t d2_mul = use_mul ? (uint32_t)((((uint64_t)256u << 32) + (uint64_t)max_r2 - 1u) / (uint64_t)max_r2) : 0u;

    /* Build clamped-pad 288-entry RGB565 LUT so per-pixel row_grain skips clamping. */
    uint16_t lut_pad[256 + 32];
    uint16_t *lut = lut_pad + 16;
    for (int i = 0; i < 256; ++i) {
        uint32_t rgb = (i < 116)
                     ? tb_lerp_rgb888(c_inner, c_mid, (i * 255) / 116)
                     : tb_lerp_rgb888(c_mid, c_rim, ((i - 116) * 255) / 139);
        lut[i] = mp_rgb565(rgb);
    }
    for (int i = 0; i < 16; ++i) {
        lut_pad[i] = lut[0];
        lut[256 + i] = lut[255];
    }

    int cr2_in = (cr > 1) ? (cr - 1) * (cr - 1) : 0;
    int cr2_out = (cr + 1) * (cr + 1);
    float crf = (float)cr;
    int top_lim = ry + cr;
    int bot_lim = ry + rh - cr;
    int left_lim = rx + cr;
    int right_lim = rx + rw - cr;

    for (int py = y0; py < y1; ++py) {
        uint16_t *row = &fb->pixels[py * fb->width];
        int dy = py - gcy;
        int dy2 = dy * dy;
        bool in_corner_y = (cr > 0) && (py < top_lim || py >= bot_lim);
        int cy_ref = (py < top_lim) ? top_lim : (bot_lim - 1);
        int cdy = py - cy_ref;
        int cdy2 = cdy * cdy;
        int row_grain = grain_amp > 0
                      ? ((int)(((uint32_t)(py * 2654435761u) >> 24) & 15u) - 7) * grain_amp / 8
                      : 0;

        if (!in_corner_y && use_mul && row_grain >= -16 && row_grain <= 16) {
            const uint16_t *rlut = lut + row_grain;
            uint16_t rim_c = rlut[k_tb_sqrt256[256]];
            if (dy2 >= max_r2) {
                for (int px = x0; px < x1; ++px) row[px] = rim_c;
            } else {
                int rem = max_r2 - dy2;
                int hw = (int)mp_sqrtf((float)(rem - 1));
                while ((hw + 1) * (hw + 1) < rem) ++hw;
                while (hw > 0 && hw * hw >= rem) --hw;
                int ix0 = mp_clampi(gcx - hw, x0, x1);
                int ix1 = mp_clampi(gcx + hw + 1, ix0, x1);
                for (int px = x0; px < ix0; ++px) row[px] = rim_c;
                int dl = gcx - ix0;
                int dr = ix1 - 1 - gcx;
                if (dl >= 0 && dr >= 0) {
                    int db = dl < dr ? dl : dr;
                    row[gcx] = rlut[k_tb_sqrt256[((uint64_t)(uint32_t)dy2 * d2_mul) >> 32]];
                    for (int d = 1; d <= db; ++d) {
                        uint32_t idx = (uint32_t)(((uint64_t)(uint32_t)(d * d + dy2) * d2_mul) >> 32);
                        uint16_t c = rlut[k_tb_sqrt256[idx]];
                        row[gcx - d] = c;
                        row[gcx + d] = c;
                    }
                    for (int d = db + 1; d <= dl; ++d) {
                        uint32_t idx = (uint32_t)(((uint64_t)(uint32_t)(d * d + dy2) * d2_mul) >> 32);
                        row[gcx - d] = rlut[k_tb_sqrt256[idx]];
                    }
                    for (int d = db + 1; d <= dr; ++d) {
                        uint32_t idx = (uint32_t)(((uint64_t)(uint32_t)(d * d + dy2) * d2_mul) >> 32);
                        row[gcx + d] = rlut[k_tb_sqrt256[idx]];
                    }
                } else {
                    for (int px = ix0; px < ix1; ++px) {
                        int dx = px - gcx;
                        uint32_t idx = (uint32_t)(((uint64_t)(uint32_t)(dx * dx + dy2) * d2_mul) >> 32);
                        row[px] = rlut[k_tb_sqrt256[idx]];
                    }
                }
                for (int px = ix1; px < x1; ++px) row[px] = rim_c;
            }
        } else {
            for (int px = x0; px < x1; ++px) {
                uint8_t cov_a = 255u;
                if (in_corner_y && (px < left_lim || px >= right_lim)) {
                    int cx_ref = (px < left_lim) ? left_lim : (right_lim - 1);
                    int cdx = px - cx_ref;
                    int cd2 = cdx * cdx + cdy2;
                    if (cd2 >= cr2_out) continue;
                    if (cd2 > cr2_in) {
                        float cov = mp_clampf(crf + 0.5f - mp_sqrtf((float)cd2), 0.0f, 1.0f);
                        if (cov <= 0.01f) continue;
                        cov_a = (uint8_t)(cov * 255.0f);
                    }
                }
                int dx = px - gcx;
                int d2 = dx * dx + dy2;
                int idx;
                if (d2 >= max_r2) idx = 256;
                else if (use_mul) idx = (int)(((uint64_t)(uint32_t)d2 * d2_mul) >> 32);
                else idx = (d2 * 256) / max_r2;
                int t = (int)k_tb_sqrt256[idx] + row_grain;
                if (t < 0) t = 0; else if (t > 255) t = 255;
                uint16_t col = lut[t];
                row[px] = (cov_a >= 255u) ? col : mp_blend565(row[px], col, cov_a);
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

/* Studio-shaded radial chrome steel bearing ball (with metallic horizon & pinpoint gleam) */
static void tb_draw_steel_ball(mp_canvas_t *fb, float cx, float cy, float r,
                               float sh_dx, float sh_dy, uint8_t alpha, bool settled_glow)
{
    if (!fb || !fb->pixels || r <= 0.5f || alpha == 0u) return;

    /* Directional soft cast shadow */
    if (sh_dx != 0.0f || sh_dy != 0.0f) {
        uint8_t sh_a = (uint8_t)(((uint32_t)alpha * 105u) >> 8);
        mp_gfx_fill_circle(fb, cx + sh_dx, cy + sh_dy, r * 0.96f, mp_rgb565(0x130F0Bu), sh_a);
    }

    int ix0 = mp_clampi(mp_ifloorf(cx - r - 1.2f), fb->clip.x0, fb->clip.x1);
    int iy0 = mp_clampi(mp_ifloorf(cy - r - 1.2f), fb->clip.y0, fb->clip.y1);
    int ix1 = mp_clampi(mp_iceilf(cx + r + 1.2f), fb->clip.x0, fb->clip.x1);
    int iy1 = mp_clampi(mp_iceilf(cy + r + 1.2f), fb->clip.y0, fb->clip.y1);
    if (ix0 >= ix1 || iy0 >= iy1) return;

    float inv_r = 1.0f / r;
    for (int py = iy0; py < iy1; ++py) {
        float fy = (float)py + 0.5f - cy;
        uint16_t *row = &fb->pixels[py * fb->width];
        for (int px = ix0; px < ix1; ++px) {
            float fx = (float)px + 0.5f - cx;
            float dist = mp_sqrtf(fx * fx + fy * fy);
            float cov = mp_clampf(r + 0.55f - dist, 0.0f, 1.0f);
            if (cov <= 0.01f) continue;

            float u = fx * inv_r;
            float v = fy * inv_r;
            float rr = u * u + v * v;
            if (rr > 0.995f) rr = 0.995f;
            float nz = mp_sqrtf(1.0f - rr);

            /* Studio chrome environment map: bright cool sky, crisp dark horizon band, warm floor bounce */
            float h = v + 0.14f * u;
            float br_r, br_g, br_b;
            if (h < 0.08f) {
                float k = mp_clampf((0.08f - h) * 1.45f, 0.0f, 1.0f);
                br_r = 152.0f + k * 78.0f;
                br_g = 160.0f + k * 78.0f;
                br_b = 168.0f + k * 76.0f;
            } else if (h < 0.30f) {
                float dip = 1.0f - tb_absf((h - 0.19f) / 0.11f);
                br_r = 96.0f - dip * 54.0f;
                br_g = 104.0f - dip * 54.0f;
                br_b = 112.0f - dip * 52.0f;
            } else {
                float k = mp_clampf((h - 0.30f) * 1.6f, 0.0f, 1.0f);
                br_r = 106.0f + k * 66.0f;
                br_g = 108.0f + k * 58.0f;
                br_b = 104.0f + k * 46.0f;
            }

            /* Directional top-left modeling & crisp dark chrome Fresnel rim */
            float rim = mp_clampf(nz * 1.85f, 0.24f, 1.0f);
            float lit = mp_clampf(0.76f - 0.24f * u - 0.26f * v, 0.45f, 1.22f);
            float cr = br_r * rim * lit;
            float cg = br_g * rim * lit;
            float cb = br_b * rim * lit;

            /* Razor-sharp off-center chrome specular highlight */
            float su = u + 0.34f;
            float sv = v + 0.36f;
            float sp2 = su * su + sv * sv;
            if (sp2 < 0.16f) {
                float sp = (0.16f - sp2) * (1.0f / 0.16f);
                sp = sp * sp;
                cr += sp * 175.0f;
                cg += sp * 175.0f;
                cb += sp * 170.0f;
            }

            uint16_t scol = tb_rgb565_clamped((int)cr, (int)cg, (int)cb);
            uint8_t pa = (uint8_t)(cov * (float)alpha);
            row[px] = (pa >= 255u) ? scol : mp_blend565(row[px], scol, pa);
        }
    }
    mp_canvas_mark_dirty(fb, ix0, iy0, ix1 - ix0, iy1 - iy0);

    if (settled_glow) {
        mp_gfx_stroke_circle(fb, cx, cy, r + 1.3f, 1.4f, mp_rgb565(0x7CF4B2u), 205u);
    }
}

static void tb_draw_chrome_rail(mp_canvas_t *fb, float ax, float ay, float bx, float by, float w)
{
    mp_gfx_line(fb, ax + 1.2f, ay + 2.8f, bx + 1.2f, by + 2.8f,
                w + 1.8f, mp_rgb565(0x3B281Bu), 96u);
    mp_gfx_line(fb, ax, ay, bx, by, w + 0.9f, mp_rgb565(0x1C2225u), 255u);
    mp_gfx_line(fb, ax - 0.2f, ay - 0.55f, bx - 0.2f, by - 0.55f,
                tb_maxf(1.4f, w - 0.7f), mp_rgb565(0xB4BEC2u), 255u);
    mp_gfx_line(fb, ax - 0.65f, ay - 1.15f, bx - 0.65f, by - 1.15f,
                tb_maxf(0.9f, w * 0.28f), mp_rgb565(0xFFFDF2u), 245u);
}

/* Realistic slotted metallic chassis corner screw with machined counterbore */
static void tb_draw_chassis_screw(mp_canvas_t *fb, float cx, float cy, float r)
{
    /* Recessed counterbore ring in brushed chassis */
    mp_gfx_fill_circle(fb, cx - 0.4f, cy - 0.5f, r + 1.6f, mp_rgb565(0x3B4148u), 210u);
    mp_gfx_fill_circle(fb, cx + 0.6f, cy + 0.8f, r + 1.5f, mp_rgb565(0xDCE0E6u), 185u);
    mp_gfx_fill_circle(fb, cx, cy, r + 0.9f, mp_rgb565(0x1E2328u), 255u);

    /* Machined chrome screw head */
    mp_gfx_fill_circle(fb, cx, cy, r, mp_rgb565(0x5B636Bu), 255u);
    mp_gfx_fill_circle(fb, cx - r * 0.14f, cy - r * 0.16f, r * 0.82f, mp_rgb565(0xB8C0C8u), 255u);
    mp_gfx_fill_circle(fb, cx - r * 0.28f, cy - r * 0.30f, r * 0.45f, mp_rgb565(0xEEF2F5u), 235u);

    /* Angled flat-head screwdriver slot + bottom specular catch edge */
    float dx = r * 0.64f;
    float dy = r * 0.48f;
    mp_gfx_line(fb, cx - dx, cy + dy, cx + dx, cy - dy, tb_maxf(1.1f, r * 0.30f),
                mp_rgb565(0x20252Bu), 250u);
    mp_gfx_line(fb, cx - dx + 0.5f, cy + dy + 0.8f, cx + dx + 0.5f, cy - dy + 0.8f,
                0.85f, mp_rgb565(0xE8EDF2u), 190u);
}

/* Miniature recessed enamel tray screw / plaque rivet */
static void tb_draw_mini_screw(mp_canvas_t *fb, float cx, float cy)
{
    mp_gfx_fill_circle(fb, cx + 0.5f, cy + 1.0f, 3.1f, mp_rgb565(0x162426u), 130u);
    mp_gfx_fill_circle(fb, cx, cy, 2.9f, mp_rgb565(0x46555Cu), 255u);
    mp_gfx_fill_circle(fb, cx - 0.5f, cy - 0.5f, 2.1f, mp_rgb565(0xD8E0DCu), 255u);
    mp_gfx_line(fb, cx - 1.5f, cy + 1.1f, cx + 1.5f, cy - 1.1f, 0.95f, mp_rgb565(0x323E44u), 240u);
}

/* CNC-milled physical square mechanical keycap embedded directly into chassis */
static void tb_draw_mech_key(mp_canvas_t *fb, int kx, int ky, int kw, int kh,
                             uint32_t top_rgb, uint32_t bot_rgb,
                             uint32_t bevel_hi_rgb, uint32_t bevel_lo_rgb,
                             bool pressed, bool has_led, bool led_on, uint32_t led_rgb,
                             bool has_bar, uint32_t bar_rgb,
                             const char *label, uint32_t label_rgb, bool deboss_light)
{
    /* Milled chassis recess well (dark top/left shadow, bright bottom/right metallic catchlight) */
    mp_gfx_fill_round_rect(fb, kx - 2, ky - 2, kw + 4, kh + 4, 5, mp_rgb565(0x393F47u));
    mp_gfx_hline(fb, kx - 1, ky + kh + 2, kw + 2, mp_rgb565(0xDFE3E9u), 220u);
    mp_gfx_vline(fb, kx + kw + 2, ky - 1, kh + 3, mp_rgb565(0xD5DAE0u), 195u);
    mp_gfx_fill_round_rect(fb, kx - 1, ky - 1, kw + 2, kh + 2, 4, mp_rgb565(0x171A1Eu));

    /* 3D beveled square keycap face (pressed shifts 1px down with tighter shadow skirt) */
    int dy = pressed ? 1 : 0;
    int fh = kh - (pressed ? 1 : 2);
    if (!pressed) {
        mp_gfx_fill_round_rect(fb, kx, ky + 2, kw, kh - 2, 3, mp_rgb565(bevel_lo_rgb));
    }
    mp_gfx_fill_vgrad_round_rect(fb, kx, ky + dy, kw, fh, 3, top_rgb, bot_rgb);
    mp_gfx_hline(fb, kx + 2, ky + dy, kw - 4, mp_rgb565(bevel_hi_rgb), pressed ? 165u : 230u);
    mp_gfx_vline(fb, kx, ky + dy + 2, fh - 4, mp_rgb565(bevel_hi_rgb), 115u);
    mp_gfx_hline(fb, kx + 2, ky + dy + fh - 1, kw - 4, mp_rgb565(bevel_lo_rgb), 220u);

    int text_y_off = 0;
    if (has_led) {
        float lx = (float)kx + (float)kw * 0.5f;
        float ly = (float)(ky + dy + 6);
        mp_gfx_fill_circle(fb, lx, ly, 3.6f, mp_rgb565(0x1A1E22u), 240u);
        if (led_on) {
            mp_gfx_fill_circle(fb, lx, ly, 5.4f, mp_rgb565(led_rgb), 85u);
            mp_gfx_fill_circle(fb, lx, ly, 2.5f, mp_rgb565(led_rgb), 255u);
            mp_gfx_fill_circle(fb, lx - 0.7f, ly - 0.8f, 0.95f, MP_C_WHITE, 235u);
        } else {
            mp_gfx_fill_circle(fb, lx, ly, 2.2f, mp_rgb565(0x2F353Bu), 255u);
        }
        text_y_off = 5;
    } else if (has_bar) {
        int bw = kw - 20;
        mp_gfx_fill_round_rect(fb, kx + 10, ky + dy + 3, bw, 4, 2, mp_rgb565(bar_rgb));
        mp_gfx_hline(fb, kx + 11, ky + dy + 3, bw - 2, MP_C_WHITE, 110u);
        text_y_off = 5;
    }

    int lh = mp_font_line_height(MP_FONT_SM);
    int ty = ky + dy + (fh - lh) / 2 + text_y_off + 1;
    if (deboss_light) {
        mp_font_draw_aligned(fb, MP_FONT_SM, kx, ty + 1, kw, MP_ALIGN_CENTER,
                             label, mp_rgb565(0xFFF9ECu), 150u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, kx, ty + 1, kw, MP_ALIGN_CENTER,
                             label, mp_rgb565(0x0D1012u), 170u);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, kx, ty, kw, MP_ALIGN_CENTER,
                         label, mp_rgb565(label_rgb), 255u);
}

/* ============================================================================
 * Shared V4 Brushed Silver-Pewter Chassis, Top Mechanical LCD & Bottom Deck
 * ============================================================================ */

static void tb_render_chassis_bg(mp_canvas_t *fb)
{
    if (!fb || !fb->pixels) return;

    /* Full 480x480 CNC-brushed silver-pewter metallic chassis plate
     * (#C8CCD2 top highlight -> #8F959E brushed mid -> #646A73 lower steel) */
    for (int py = 0; py < MP_LCD_H; ++py) {
        uint32_t row_rgb;
        if (py < 58) {
            row_rgb = tb_lerp_rgb888(0xC8CCD2u, 0xA8AEB6u, (py * 255) / 57);
        } else if (py < 398) {
            row_rgb = tb_lerp_rgb888(0xA4AAB2u, 0x828891u, ((py - 58) * 255) / 340);
        } else {
            row_rgb = tb_lerp_rgb888(0x969CA5u, 0x646A73u, ((py - 398) * 255) / 81);
        }

        int br_r = (int)((row_rgb >> 16) & 0xFFu);
        int br_g = (int)((row_rgb >> 8) & 0xFFu);
        int br_b = (int)(row_rgb & 0xFFu);

        /* Subtle horizontal brushed aluminum grain per scanline */
        int grain = (int)(((uint32_t)(py * 2654435761u) >> 24) & 15u) - 7;
        grain = (grain * 5) / 8;

        /* Soft specular top lip at bottom control deck transition (y=404..416) */
        if (py >= 405 && py <= 414) {
            int boost = (415 - py) * 2;
            br_r += boost;
            br_g += boost;
            br_b += boost;
        }

        uint16_t *row = &fb->pixels[py * fb->width];
        bool split_well = (py >= 64 && py < 394);
        int seg_x0[2] = {0, 446};
        int seg_x1[2] = {split_well ? 34 : MP_LCD_W, MP_LCD_W};
        int segs = split_well ? 2 : 1;

        for (int sg = 0; sg < segs; ++sg) {
            for (int px = seg_x0[sg]; px < seg_x1[sg]; ++px) {
                /* Gentle horizontal metallic reflection band peaking near x=190 */
                int dx = px - 190;
                int sheen = 10 - (dx * dx) / 3800;
                int micro = (int)(((uint32_t)((px * 73u + py * 37u) * 2654435761u) >> 29) & 3u) - 1;
                int delta = grain + sheen + micro;
                row[px] = tb_rgb565_clamped(br_r + delta, br_g + delta, br_b + delta);
            }
        }
    }
    mp_canvas_mark_dirty(fb, 0, 0, MP_LCD_W, MP_LCD_H);

    /* Subtle horizontal CNC bezel step seams separating top instrument bar & bottom deck */
    mp_gfx_hline(fb, 20, 54, 440, mp_rgb565(0x4A5058u), 190u);
    mp_gfx_hline(fb, 20, 55, 440, mp_rgb565(0xDCE0E6u), 165u);
    mp_gfx_hline(fb, 20, 404, 440, mp_rgb565(0x454B54u), 200u);
    mp_gfx_hline(fb, 20, 405, 440, mp_rgb565(0xDDE1E7u), 180u);

    /* R60-safe machined outer chrome chamfer bezel */
    mp_gfx_stroke_round_rect(fb, 0, 0, MP_LCD_W, MP_LCD_H, 60, 4, mp_rgb565(0x32373Eu), 240u);
    mp_gfx_stroke_round_rect(fb, 4, 4, 472, 472, 56, 2, mp_rgb565(0xE4E8EEu), 215u);
    mp_gfx_stroke_round_rect(fb, 6, 6, 468, 468, 54, 1, mp_rgb565(0x5A616Au), 205u);

    /* 4 realistic slotted metallic corner screws cleanly clear of top Back/Theme controls */
    tb_draw_chassis_screw(fb, 16.0f, 68.0f, 4.4f);
    tb_draw_chassis_screw(fb, 464.0f, 68.0f, 4.4f);
    tb_draw_chassis_screw(fb, 20.0f, 434.0f, 4.4f);
    tb_draw_chassis_screw(fb, 460.0f, 434.0f, 4.4f);

    /* 2 tiny brushed plaque rivets flanking the top recessed LCD window */
    tb_draw_mini_screw(fb, 106.0f, 32.0f);
    tb_draw_mini_screw(fb, 374.0f, 32.0f);
}

static void tb_render_top_window(mp_ctx_t *ctx, const toybox_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;

    /* 1. Left machined circular Back indent centered at (52, 32) */
    mp_gfx_fill_circle(fb, 51.3f, 31.2f, 16.8f, mp_rgb565(0x444A52u), 235u);
    mp_gfx_fill_circle(fb, 52.8f, 32.8f, 16.8f, mp_rgb565(0xE2E6ECu), 215u);
    /* Concave reversed metallic dish (darker top shadow, lighter lower reflection) */
    mp_gfx_fill_vgrad_round_rect(fb, 36, 16, 32, 32, 16, 0x7A8088u, 0xBCC2CAu);
    mp_gfx_stroke_circle(fb, 52.0f, 32.0f, 15.6f, 1.1f, mp_rgb565(0x525860u), 185u);
    mp_icon_chevron_left(fb, 51, 33, 16, mp_rgb565(0xE6EAEFu));
    mp_icon_chevron_left(fb, 51, 32, 16, mp_rgb565(0x23282Eu));

    /* Micro L/R handheld indicator caps nestled in brushed bezel gap (x=80..113) */
    if (ctx && ctx->sensors && ctx->sensors->interact_ready) {
        bool kl = ctx->sensors->interact_key_l;
        bool kr = ctx->sensors->interact_key_r;
        mp_gfx_fill_round_rect(fb, 80, 24, 15, 16, 4, kl ? MP_C_ORANGE : mp_rgb565(0x2A3036u));
        mp_gfx_stroke_round_rect(fb, 80, 24, 15, 16, 4, 1, kl ? mp_rgb565(0xFFF3B8u) : mp_rgb565(0x646D76u), 215u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 80, 23, 15, MP_ALIGN_CENTER, "L", kl ? MP_C_WHITE : mp_rgb565(0xC6CCD2u), 245u);
        mp_gfx_fill_round_rect(fb, 98, 24, 15, 16, 4, kr ? MP_C_ORANGE : mp_rgb565(0x2A3036u));
        mp_gfx_stroke_round_rect(fb, 98, 24, 15, 16, 4, 1, kr ? mp_rgb565(0xFFF3B8u) : mp_rgb565(0x646D76u), 215u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 98, 23, 15, MP_ALIGN_CENTER, "R", kr ? MP_C_WHITE : mp_rgb565(0xC6CCD2u), 245u);
    }

    /* 2. Top Recessed Mechanical LCD Plaque (x=118..362, y=14..50, w=244, h=36) */
    mp_gfx_fill_round_rect(fb, 116, 12, 248, 40, 6, mp_rgb565(0x434952u));
    mp_gfx_hline(fb, 118, 51, 244, mp_rgb565(0xE0E4EAu), 225u);
    mp_gfx_vline(fb, 363, 14, 37, mp_rgb565(0xD6DBE2u), 190u);
    /* Dark anodized machined inner bezel */
    mp_gfx_fill_round_rect(fb, 118, 14, 244, 36, 5, mp_rgb565(0x141A18u));
    mp_gfx_stroke_round_rect(fb, 118, 14, 244, 36, 5, 1, mp_rgb565(0x2E3834u), 220u);
    /* Vintage sage-olive/dark recessed mechanical LCD glass (#1A241E -> #233027) */
    mp_gfx_fill_vgrad_round_rect(fb, 121, 17, 238, 30, 3, 0x1A241Eu, 0x233027u);
    /* Recessed inner glass top shadow & bottom rim reflection */
    mp_gfx_fill_rect_a(fb, 122, 17, 236, 3, mp_rgb565(0x0B110Eu), 210u);
    mp_gfx_hline(fb, 123, 46, 234, mp_rgb565(0x3B4F43u), 155u);
    /* Faint angled glass sheen inside LCD window */
    mp_gfx_line(fb, 134.0f, 18.0f, 150.0f, 45.0f, 7.0f, MP_C_WHITE, 14u);

    char buf[32];
    int lh_sm = mp_font_line_height(MP_FONT_SM);
    int lh_d24 = mp_font_line_height(MP_TYPE_LABEL);
    int ty_sm = 17 + (30 - lh_sm) / 2;
    int ty_d24 = 17 + (30 - lh_d24) / 2;

    if (st->tab == 0u) {
        /* 6-digit recessed cylindrical mechanical score drum (x=126..246) */
        uint32_t sc = st->pachi.score > 999999u ? 999999u : st->pachi.score;
        snprintf(buf, sizeof(buf), "%06u", (unsigned)sc);
        for (int d = 0; d < 6; ++d) {
            int dx = 126 + d * 20;
            char ch[4] = {buf[d], '\0', '\0', '\0'};
            mp_gfx_fill_rect(fb, dx + 1, 19, 18, 26, mp_rgb565(0x131C17u));
            mp_gfx_hline(fb, dx + 1, 19, 18, mp_rgb565(0x0A100Du), 220u);
            mp_gfx_hline(fb, dx + 1, 44, 18, mp_rgb565(0x0C1310u), 210u);
            mp_font_draw_aligned(fb, MP_TYPE_LABEL, dx, ty_d24, 20, MP_ALIGN_CENTER,
                                 ch, mp_rgb565(0xEEF4DCu), 255u);
            if (d > 0) {
                mp_gfx_vline(fb, dx, 19, 26, mp_rgb565(0x2F4036u), 210u);
            }
        }

        /* Machined LCD divider */
        mp_gfx_vline(fb, 252, 20, 24, mp_rgb565(0x415649u), 225u);

        if (st->pachi.fever_seconds > 0.0f) {
            bool blink = mp_sinf(st->pachi.elapsed * 9.0f) >= 0.0f;
            uint16_t fbg = blink ? mp_rgb565(0xB82A14u) : mp_rgb565(0x6E1B0Eu);
            mp_gfx_fill_round_rect(fb, 257, 20, 98, 24, 3, fbg);
            mp_gfx_stroke_round_rect(fb, 257, 20, 98, 24, 3, 1, mp_rgb565(0xF5CE74u), 225u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 257, 20 + (24 - lh_sm) / 2, 98, MP_ALIGN_CENTER,
                                 "FEVER x2", mp_rgb565(0xFFF5C2u), 255u);
        } else {
            /* Gleaming miniature steel ball + reserve ball counter + combo/board plate */
            tb_draw_steel_ball(fb, 266.0f, 32.0f, 5.4f, 0.0f, 0.0f, 255u, false);
            snprintf(buf, sizeof(buf), "%02d", st->pachi.ammo);
            mp_font_draw(fb, MP_TYPE_LABEL, 276, ty_d24, buf, mp_rgb565(0xF4CA70u), 255u);
            if (st->pachi.combo >= 2) {
                snprintf(buf, sizeof(buf), "x%d", st->pachi.combo);
                mp_font_draw_aligned(fb, MP_FONT_SM, 314, ty_sm, 42, MP_ALIGN_RIGHT,
                                     buf, mp_rgb565(0xFF8342u), 255u);
            } else {
                static const char *const k_board[3] = {"B1", "B2", "B3"};
                uint32_t vi = (st->pachi.board_variant >= 1u && st->pachi.board_variant <= 3u)
                            ? (st->pachi.board_variant - 1u) : 0u;
                mp_gfx_fill_round_rect(fb, 320, 21, 34, 22, 3, mp_rgb565(0x28382Fu));
                mp_gfx_stroke_round_rect(fb, 320, 21, 34, 22, 3, 1, mp_rgb565(0x4F6859u), 205u);
                mp_font_draw_aligned(fb, MP_FONT_SM, 320, 21 + (22 - lh_sm) / 2, 34,
                                     MP_ALIGN_CENTER, k_board[vi], mp_rgb565(0xDCEEE0u), 255u);
            }
        }
    } else {
        /* Maze recessed mechanical LCD readout: LV01 | 0:00 | 3 bowl lamps + 0/3 */
        snprintf(buf, sizeof(buf), "LV%02u", (unsigned)(st->maze.level % 100u));
        mp_font_draw_aligned(fb, MP_FONT_SM, 124, ty_sm, 52, MP_ALIGN_CENTER,
                             buf, mp_rgb565(0xEBD694u), 255u);
        mp_gfx_vline(fb, 180, 20, 24, mp_rgb565(0x3B5044u), 220u);

        float disp_sec = st->maze_demo_used ? st->maze.elapsed : st->maze_manual_sec;
        int tot_s = (int)disp_sec;
        if (tot_s < 0) tot_s = 0;
        snprintf(buf, sizeof(buf), "%d:%02d", (tot_s / 60) % 100, tot_s % 60);
        mp_font_draw_aligned(fb, MP_TYPE_LABEL, 184, ty_d24, 74, MP_ALIGN_CENTER,
                             buf, st->maze.complete ? mp_rgb565(0x7CF4B2u) : mp_rgb565(0xEEF5E2u),
                             255u);
        mp_gfx_vline(fb, 262, 20, 24, mp_rgb565(0x3B5044u), 220u);

        bool amber_th = (st->maze_theme == 1u);
        uint16_t lit_col = amber_th ? mp_rgb565(0xF5C96Bu) : mp_rgb565(0x6AF0A8u);
        for (int i = 0; i < MAZE_BALLS; ++i) {
            float lx = 275.0f + (float)i * 14.0f;
            bool home = st->maze.balls[i].settled;
            mp_gfx_fill_circle(fb, lx, 32.0f, 4.9f, mp_rgb565(0x111A15u), 255u);
            if (home) {
                mp_gfx_fill_circle(fb, lx, 32.0f, 6.2f, lit_col, 70u);
                mp_gfx_fill_circle(fb, lx, 32.0f, 3.6f, lit_col, 255u);
                mp_gfx_fill_circle(fb, lx - 1.0f, 30.9f, 1.2f, MP_C_WHITE, 235u);
            } else {
                mp_gfx_fill_circle(fb, lx, 32.0f, 3.6f, mp_rgb565(0x5A7666u), 255u);
                mp_gfx_stroke_circle(fb, lx, 32.0f, 4.4f, 1.0f, mp_rgb565(0x88A896u), 210u);
            }
        }
        snprintf(buf, sizeof(buf), "%u/3", st->maze.settled_count);
        mp_font_draw_aligned(fb, MP_FONT_SM, 314, ty_sm, 40, MP_ALIGN_CENTER,
                             buf, st->maze.complete ? mp_rgb565(0x7CF4B2u) : mp_rgb565(0xD9E8D8u),
                             255u);
    }

    /* 3. Right machined square mechanical button centered at (412, 32) — NO rounded pills */
    if (st->tab == 0u) {
        tb_draw_mech_key(fb, 384, 15, 56, 34,
                         0xE6DFCB, 0xBBB299, 0xFFFBF0, 0x5B5546,
                         false, false, false, 0u,
                         true, 0xD43B1Eu,
                         en ? "RST" : "重来", 0x26221Cu, true);
    } else {
        bool amber = (st->maze_theme == 1u);
        tb_draw_mech_key(fb, 384, 15, 56, 34,
                         0xE8E0CB, 0xBEB49B, 0xFFFBF0, 0x5A5445,
                         false, false, false, 0u,
                         true, amber ? 0xC98738u : 0x4E9A90u,
                         amber ? (en ? "AMB" : "琥珀") : (en ? "CEL" : "青瓷"),
                         0x24201Au, true);
    }
}

static void tb_render_bottom_deck(mp_ctx_t *ctx, const toybox_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;

    /* Integrated straight into the brushed metallic chassis (y=406..466) — ZERO floating pill bar! */

    /* Left (x=46..168, y=414..456): Twin recessed physical square tactile mode keys (弹珠 | 迷宫) */
    for (int i = 0; i < 2; ++i) {
        int kx = 47 + i * 62;
        bool active = (st->tab == (uint8_t)i);
        const char *lbl = (i == 0) ? (en ? "BALL" : "弹珠") : (en ? "MAZE" : "迷宫");
        if (active) {
            tb_draw_mech_key(fb, kx, 415, 58, 40,
                             0xEFE6CFu, 0xC9BD9Eu, 0xFFFBF0u, 0x625A48u,
                             true, true, true, MP_RGB_ORANGE,
                             false, 0u, lbl, 0x231F18u, true);
        } else {
            tb_draw_mech_key(fb, kx, 415, 58, 40,
                             0x3A4047u, 0x24292Fu, 0x656E78u, 0x15181Cu,
                             false, true, false, 0u,
                             false, 0u, lbl, 0xCDC6B6u, false);
        }
    }

    if (st->tab == 0u) {
        /* Pachinko Center (x=180..284, y=414..456): Recessed analog mechanical spring tension gauge */
        int gx = 180, gy = 414, gw = 104, gh = 42;
        /* Machined recessed bezel cutout in aluminum chassis */
        mp_gfx_fill_round_rect(fb, gx - 1, gy - 1, gw + 2, gh + 2, 5, mp_rgb565(0x414750u));
        mp_gfx_hline(fb, gx, gy + gh + 1, gw, mp_rgb565(0xE0E4EAu), 215u);
        mp_gfx_vline(fb, gx + gw + 1, gy, gh + 1, mp_rgb565(0xD5DAE0u), 185u);
        mp_gfx_fill_vgrad_round_rect(fb, gx, gy, gw, gh, 4, 0x2D333Au, 0x1D2227u);

        /* Antique brushed-brass micro scale header strip */
        mp_gfx_fill_vgrad_round_rect(fb, gx + 14, gy + 3, gw - 28, 7, 2, 0xC8C2AEu, 0x8F8B7Bu);
        for (int t = 0; t < 5; ++t) {
            int tx = gx + 18 + t * 17;
            mp_gfx_vline(fb, tx, gy + 4, 5, mp_rgb565(0x36342Du), 210u);
        }

        /* Recessed vintage analog segmented spring power scale */
        int sx = gx + 5, sy = gy + 13, sw = gw - 10, sh = 24;
        mp_gfx_fill_round_rect(fb, sx, sy, sw, sh, 3, mp_rgb565(0x101511u));
        mp_gfx_hline(fb, sx + 1, sy, sw - 2, mp_rgb565(0x070A08u), 240u);
        mp_gfx_hline(fb, sx + 1, sy + sh - 1, sw - 2, mp_rgb565(0x46514Au), 175u);

        float meter = st->pachi.charging ? st->pachi.charge_progress
                                         : st->pachi.launcher_compression;
        const int segs = 15;
        const int seg_w = 5;
        const int seg_gap = 1;
        int bx0 = sx + 2;
        for (int s = 0; s < segs; ++s) {
            float pos = ((float)s + 0.5f) / (float)segs;
            bool lit = (meter >= pos - 0.03f && meter > 0.01f);
            uint32_t on_rgb;
            uint32_t dim_rgb;
            if (s < 5) {
                on_rgb = 0x52C464u;
                dim_rgb = 0x284729u;
            } else if (s < 9) {
                on_rgb = 0xB8C242u;
                dim_rgb = 0x454E24u;
            } else if (s < 12) {
                on_rgb = 0xE89634u;
                dim_rgb = 0x5E3E1Cu;
            } else {
                on_rgb = 0xE84426u;
                dim_rgb = 0x592219u;
            }
            int seg_x = bx0 + s * (seg_w + seg_gap);
            mp_gfx_fill_rect(fb, seg_x, sy + 4, seg_w, 16, mp_rgb565(lit ? on_rgb : dim_rgb));
            if (lit) {
                mp_gfx_fill_rect(fb, seg_x + 1, sy + 5, seg_w - 2, 3, mp_rgb565(0xFFF6D4u));
            }
        }

        /* Last-shot subtle brass memory tick */
        if (st->has_last_shot) {
            int lx = bx0 + (int)(mp_clampf(st->last_shot_power, 0.0f, 1.0f) * (float)(segs * (seg_w + seg_gap) - 2));
            mp_gfx_fill_rect(fb, lx, sy + 1, 2, 4, mp_rgb565(0xF6D98Au));
        }

        /* Crisp 3D sliding mechanical ivory-chrome indicator needle */
        int nx = bx0 + (int)(mp_clampf(meter, 0.0f, 1.0f) * (float)(segs * (seg_w + seg_gap) - 3));
        mp_gfx_fill_rect(fb, nx + 1, sy + 2, 3, 21, mp_rgb565(0x080A08u));
        mp_gfx_fill_rect(fb, nx, sy + 1, 3, 22, mp_rgb565(0xECE6CEu));
        mp_gfx_vline(fb, nx, sy + 1, 22, MP_C_WHITE, 230u);

        /* Pachinko Right (x=294..434, y=414..456): Chrome-and-vermilion 发射 physical plunger key */
        int px = 294, py = 414, pw = 140, ph = 42;
        bool pressed = st->pachi.charging;
        bool ready = pachi_model_can_launch(&st->pachi) || pressed || st->pachi.finished;
        float comp = pressed ? st->pachi.charge_progress : st->pachi.launcher_compression;
        int travel = (int)(mp_clampf(comp, 0.0f, 1.0f) * 22.0f);

        /* Milled chrome spring-plunger channel recessed directly into brushed chassis */
        mp_gfx_fill_round_rect(fb, px - 2, py - 2, pw + 4, ph + 4, 7, mp_rgb565(0x3D434Cu));
        mp_gfx_hline(fb, px, py + ph + 1, pw, mp_rgb565(0xE1E5EBu), 225u);
        mp_gfx_vline(fb, px + pw + 1, py, ph + 1, mp_rgb565(0xD8DCE2u), 195u);
        mp_gfx_fill_vgrad_round_rect(fb, px, py, pw, ph, 5, 0x111519u, 0x22282Eu);
        mp_gfx_stroke_round_rect(fb, px, py, pw, ph, 5, 1, mp_rgb565(0x4D5660u), 205u);

        /* Horizontal steel guide shaft + visible compressing helical spring coils */
        float shaft_y = (float)(py + ph / 2);
        int cap_w = 78;
        int cap_x = (px + pw - 3 - cap_w) - travel; /* slides cleanly left as spring compresses */
        float spring_l = (float)(px + 6);
        float spring_r = (float)(cap_x - 2);
        tb_draw_chrome_rail(fb, spring_l, shaft_y, (float)(px + pw - 8), shaft_y, 2.8f);

        const int coils = 7;
        float coil_span = tb_maxf(14.0f, spring_r - spring_l);
        float step = coil_span / (float)coils;
        for (int c = 0; c < coils; ++c) {
            float cx0 = spring_l + (float)c * step + 1.5f;
            float cx1 = cx0 + step * 0.45f;
            mp_gfx_line(fb, cx0, shaft_y - 11.5f, cx1, shaft_y + 11.5f,
                        2.8f, mp_rgb565(0x161B1Eu), 255u);
            mp_gfx_line(fb, cx0 - 0.5f, shaft_y - 11.0f, cx1 - 0.5f, shaft_y + 11.0f,
                        1.5f, mp_rgb565(0xD2D6CEu), 250u);
            mp_gfx_pixel(fb, (int)cx0, (int)(shaft_y - 10.0f), MP_C_WHITE, 210u);
        }

        /* Gleaming stepped chrome collar + lush vermilion physical plunger cap */
        int cap_y = py + 3;
        int cap_h = ph - 6;
        mp_gfx_fill_vgrad_round_rect(fb, cap_x - 2, cap_y - 1, cap_w + 4, cap_h + 2, 6,
                                     0xE2E6EAu, 0x5B646Du);
        mp_gfx_stroke_round_rect(fb, cap_x - 2, cap_y - 1, cap_w + 4, cap_h + 2, 6, 1,
                                 mp_rgb565(0x22282Eu), 220u);

        uint32_t vt = !ready ? 0x623428u : (pressed ? 0xFF6B2Cu : 0xEB4920u);
        uint32_t vb = !ready ? 0x3D1D16u : (pressed ? 0xB8240Du : 0x991C0Eu);
        mp_gfx_fill_vgrad_round_rect(fb, cap_x + 1, cap_y + 1, cap_w - 2, cap_h - 2, 4, vt, vb);
        mp_gfx_hline(fb, cap_x + 4, cap_y + 2, cap_w - 8, mp_rgb565(0xFFA980u), pressed ? 175u : 225u);
        mp_gfx_fill_round_rect_a(fb, cap_x + 8, cap_y + 4, cap_w - 16, 6, 3,
                                 MP_C_WHITE, pressed ? 45u : 75u);

        const char *plbl;
        if (st->pachi.finished) plbl = en ? "AGAIN" : "重来";
        else if (pressed) plbl = en ? "HOLD" : "蓄力";
        else plbl = en ? "FIRE" : "发射";
        mp_font_id_t p_fid = (mp_font_measure(MP_FONT_BODY, plbl) <= cap_w - 4)
                                 ? MP_FONT_BODY : MP_FONT_SM;
        int lh_p = mp_font_line_height(p_fid);
        int pty = cap_y + (cap_h - lh_p) / 2 + 2;
        mp_font_draw_aligned(fb, p_fid, cap_x + 1, pty + 1, cap_w - 2, MP_ALIGN_CENTER,
                             plbl, mp_rgb565(0x4A0F08u), ready ? 210u : 110u);
        mp_font_draw_aligned(fb, p_fid, cap_x + 1, pty, cap_w - 2, MP_ALIGN_CENTER,
                             plbl, MP_C_WHITE, ready ? 255u : 155u);
    } else {
        /* Maze Center (x=184..252, y=414..456): Physical recessed AUTO square toggle key */
        bool aut = st->maze.automatic;
        if (aut) {
            tb_draw_mech_key(fb, 185, 415, 66, 40,
                             0x2D5F49u, 0x193B2Cu, 0x7CF4B2u, 0x10241Bu,
                             true, true, true, 0x6CF5A8u,
                             false, 0u, "AUTO", 0xECFFF0u, false);
        } else {
            tb_draw_mech_key(fb, 185, 415, 66, 40,
                             0x3A4047u, 0x24292Fu, 0x67707Au, 0x15181Cu,
                             false, true, false, 0u,
                             false, 0u, "AUTO", 0xC8D0C6u, false);
        }

        /* Maze Right (x=268..434, y=418..452): Authentic machined glass-tube green bubble spirit level */
        int lx = 268, ly = 418, lw = 166, lh = 34;

        /* Milled chrome housing recess in brushed chassis */
        mp_gfx_fill_round_rect(fb, lx - 2, ly - 2, lw + 4, lh + 4, 8, mp_rgb565(0x3C424Au));
        mp_gfx_hline(fb, lx, ly + lh + 1, lw, mp_rgb565(0xE2E6ECu), 225u);
        mp_gfx_vline(fb, lx + lw + 1, ly, lh + 1, mp_rgb565(0xD8DCE2u), 195u);
        mp_gfx_fill_vgrad_round_rect(fb, lx, ly, lw, lh, 6, 0x2B3138u, 0x4E5660u);

        /* Brushed steel tubular end collars (left & right brass/steel vial caps) */
        mp_gfx_fill_vgrad_round_rect(fb, lx + 2, ly + 2, 10, lh - 4, 3, 0x9CA4ACu, 0x3D444Cu);
        mp_gfx_fill_vgrad_round_rect(fb, lx + lw - 12, ly + 2, 10, lh - 4, 3, 0x9CA4ACu, 0x3D444Cu);

        /* Cylindrical green spirit liquid glass tube (x=278..424, y=420..450, h=30) */
        int vx = lx + 10, vy = ly + 2, vw = lw - 20, vh = lh - 4;
        if (fb && fb->pixels) {
            int cx0 = mp_clampi(vx, fb->clip.x0, fb->clip.x1);
            int cy0 = mp_clampi(vy, fb->clip.y0, fb->clip.y1);
            int cx1 = mp_clampi(vx + vw, fb->clip.x0, fb->clip.x1);
            int cy1 = mp_clampi(vy + vh, fb->clip.y0, fb->clip.y1);
            for (int py = cy0; py < cy1; ++py) {
                int rel = ((py - vy) * 255) / (vh > 1 ? vh - 1 : 1);
                uint32_t col888;
                if (rel < 76) {
                    col888 = tb_lerp_rgb888(0x123622u, 0x389452u, (rel * 255) / 76);
                } else if (rel < 156) {
                    col888 = tb_lerp_rgb888(0x389452u, 0x62C974u, ((rel - 76) * 255) / 80);
                } else if (rel < 220) {
                    col888 = tb_lerp_rgb888(0x62C974u, 0x286B3Eu, ((rel - 156) * 255) / 64);
                } else {
                    col888 = tb_lerp_rgb888(0x286B3Eu, 0x102E1Du, ((rel - 220) * 255) / 35);
                }
                uint16_t row_c = mp_rgb565(col888);
                uint16_t *row = &fb->pixels[py * fb->width];
                for (int px = cx0; px < cx1; ++px) {
                    /* Subtle cylindrical darkening right next to the steel end-caps */
                    int edge_d = (px - vx < vx + vw - 1 - px) ? (px - vx) : (vx + vw - 1 - px);
                    row[px] = (edge_d < 5) ? mp_blend565(row_c, mp_rgb565(0x0A1F14u), (uint8_t)((5 - edge_d) * 32))
                                           : row_c;
                }
            }
            mp_canvas_mark_dirty(fb, cx0, cy0, cx1 - cx0, cy1 - cy0);
        }
        mp_gfx_stroke_round_rect(fb, vx, vy, vw, vh, 4, 1, mp_rgb565(0x0B2216u), 210u);

        /* Floating luminous air bubble tracking real tilt (behind calibration index rings!) */
        float vcx = (float)vx + (float)vw * 0.5f;
        float vcy = (float)vy + (float)vh * 0.5f;
        float bx = vcx + mp_clampf(st->maze.gravity.x, -1.0f, 1.0f) * 52.0f;
        float by = vcy + mp_clampf(st->maze.gravity.y, -1.0f, 1.0f) * 5.2f;
        bool flat = (tb_len2f(st->maze.gravity.x, st->maze.gravity.y) < 0.06f);

        /* Soft green buoyancy shadow underneath bubble */
        mp_gfx_fill_round_rect_a(fb, (int)(bx - 12.0f), (int)(by - 4.0f), 24, 13, 6,
                                 mp_rgb565(0x0E3A20u), 135u);
        /* Translucent luminous air bubble capsule */
        mp_gfx_fill_round_rect_a(fb, (int)(bx - 11.5f), (int)(by - 7.0f), 23, 14, 7,
                                 flat ? mp_rgb565(0xD6FFDCu) : mp_rgb565(0xB8F8C6u), 230u);
        mp_gfx_stroke_round_rect(fb, (int)(bx - 11.5f), (int)(by - 7.0f), 23, 14, 7, 1,
                                 mp_rgb565(0xF2FFF4u), 235u);
        /* Crisp curved top-left bubble meniscus highlight */
        mp_gfx_fill_round_rect_a(fb, (int)(bx - 8.0f), (int)(by - 5.2f), 13, 4, 2,
                                 MP_C_WHITE, 230u);

        /* Etched calibration index rings & center crosshair on outer glass */
        uint16_t ring_dark = mp_rgb565(0x0C2216u);
        uint16_t ring_hi = flat ? mp_rgb565(0xD8FFE4u) : mp_rgb565(0x98DDB0u);
        mp_gfx_hline(fb, vx + 8, (int)vcy, vw - 16, ring_dark, 85u);
        mp_gfx_vline(fb, (int)vcx, vy + 3, vh - 6, ring_dark, 115u);
        /* Dual center tolerance rings */
        mp_gfx_vline(fb, (int)vcx - 15, vy + 1, vh - 2, ring_dark, 225u);
        mp_gfx_vline(fb, (int)vcx - 14, vy + 2, vh - 4, ring_hi, 150u);
        mp_gfx_vline(fb, (int)vcx + 15, vy + 1, vh - 2, ring_dark, 225u);
        mp_gfx_vline(fb, (int)vcx + 16, vy + 2, vh - 4, ring_hi, 150u);
        /* Outer graduation ticks */
        mp_gfx_vline(fb, (int)vcx - 42, vy + 6, vh - 12, ring_dark, 145u);
        mp_gfx_vline(fb, (int)vcx + 42, vy + 6, vh - 12, ring_dark, 145u);

        /* Glossy curved glass-tube specular reflection strip */
        mp_gfx_fill_round_rect_a(fb, vx + 5, vy + 3, vw - 10, 4, 2, MP_C_WHITE, 92u);
        mp_gfx_hline(fb, vx + 8, vy + 4, vw - 16, MP_C_WHITE, 140u);
        mp_gfx_hline(fb, vx + 12, vy + vh - 4, vw - 24, mp_rgb565(0xA6F0BAu), 75u);
    }
}

/* ============================================================================
 * Mode 0 Renderer: 昭和手打弹珠机 (Pachinko — V4 Brushed Chrome & Lacquer)
 * ============================================================================ */

static void tb_draw_pachi_cup(mp_canvas_t *fb, float cx, float cy, int idx,
                              bool fever, float elapsed, bool front)
{
    bool ruby = (idx == 2);
    float pulse = (ruby && fever) ? (0.5f + 0.5f * mp_sinf(elapsed * 8.0f)) : 0.0f;

    if (!front) {
        /* Back catch throat shadow & rear bowl recess (behind steel balls) */
        mp_gfx_fill_round_rect(fb, (int)(cx - 17.0f), (int)(cy - 6.0f), 34, 16, 7,
                               mp_rgb565(0x211813u));
        mp_gfx_fill_round_rect(fb, (int)(cx - 14.0f), (int)(cy - 4.0f), 28, 11, 5,
                               ruby ? mp_rgb565(0x520B08u) : mp_rgb565(0x0B2E1Bu));
        return;
    }

    /* Translucent ruby / emerald flared tulip cup with brass-chrome trim */
    uint16_t body = ruby ? mp_rgb565(0xBC1F17u) : mp_rgb565(0x16753Fu);
    uint16_t glow = ruby ? mp_rgb565(0xFF7554u) : mp_rgb565(0x5AE088u);
    uint16_t deep = ruby ? mp_rgb565(0x630D09u) : mp_rgb565(0x0B3D20u);
    uint16_t brass = mp_rgb565(0xD8C48Eu);

    /* Tapered jewel-toned tulip horns */
    mp_gfx_fill_tri(fb, cx - 22.0f, cy - 8.0f, cx - 13.0f, cy + 16.0f, cx, cy + 6.0f,
                    body, 228u);
    mp_gfx_fill_tri(fb, cx + 22.0f, cy - 8.0f, cx + 13.0f, cy + 16.0f, cx, cy + 6.0f,
                    body, 228u);
    mp_gfx_fill_round_rect_a(fb, (int)(cx - 16.0f), (int)(cy - 1.0f), 32, 18, 7, body, 232u);
    mp_gfx_fill_round_rect_a(fb, (int)(cx - 12.0f), (int)(cy + 8.0f), 24, 9, 4, deep, 220u);

    /* Polished brass/chrome flared lip edges & translucent glass vertical highlights */
    mp_gfx_line(fb, cx - 21.0f, cy - 8.0f, cx - 14.0f, cy + 2.5f, 2.1f, brass, 230u);
    mp_gfx_line(fb, cx + 21.0f, cy - 8.0f, cx + 14.0f, cy + 2.5f, 2.1f, brass, 230u);
    mp_gfx_hline(fb, (int)(cx - 14.0f), (int)(cy + 1.0f), 28, glow, 235u);
    mp_gfx_vline(fb, (int)(cx - 7.0f), (int)(cy + 2.0f), 11, MP_C_WHITE, 160u);
    mp_gfx_vline(fb, (int)(cx + 6.0f), (int)(cy + 3.0f), 9, glow, 145u);

    /* Metallic brass-chrome base collar */
    mp_gfx_fill_round_rect(fb, (int)(cx - 10.0f), (int)(cy + 15.0f), 20, 4, 2, brass);
    mp_gfx_hline(fb, (int)(cx - 9.0f), (int)(cy + 15.0f), 18, MP_C_WHITE, 165u);

    if (pulse > 0.05f) {
        mp_gfx_stroke_circle(fb, cx, cy + 4.0f, 20.0f, 1.8f, mp_rgb565(0xFFE088u),
                             (uint8_t)(pulse * 165.0f));
    }
}

static void tb_draw_pachi_bumper(mp_canvas_t *fb, float cx, float cy, float r,
                                 float flash, float ring, int idx)
{
    bool ruby = (idx == 2);
    /* Soft directional drop shadow */
    mp_gfx_fill_circle(fb, cx + 1.8f, cy + 3.2f, r + 0.6f, mp_rgb565(0x342216u), 115u);
    /* Multi-tone machined chrome outer bezel */
    mp_gfx_fill_circle(fb, cx, cy, r, mp_rgb565(0x3D4C54u), 255u);
    mp_gfx_fill_circle(fb, cx - 0.8f, cy - 0.9f, r - 0.7f, mp_rgb565(0xE8ECE0u), 255u);
    mp_gfx_fill_circle(fb, cx, cy, r - 2.0f, mp_rgb565(0xDDD8BEu), 255u);
    /* Inner metallic retainer ring */
    mp_gfx_stroke_circle(fb, cx, cy, r - 3.6f, 1.0f, mp_rgb565(0x707874u), 200u);

    /* Lush ruby / sapphire jewel lens cap */
    uint16_t core = ruby ? mp_rgb565(0xA41D11u) : mp_rgb565(0x164C7Cu);
    uint16_t lit = ruby ? mp_rgb565(0xFF743Au) : mp_rgb565(0x72BCEAu);
    mp_gfx_fill_circle(fb, cx, cy, r - 4.4f, core, 255u);
    mp_gfx_fill_circle(fb, cx - 1.7f, cy - 2.3f, r - 6.7f, lit, 205u);
    mp_gfx_arc(fb, cx, cy, r - 6.4f, 1.5f, 290.0f, 92.0f, mp_rgb565(0xFFFCE2u), 245u);
    mp_gfx_fill_circle(fb, cx - 2.8f, cy - 3.2f, 1.6f, MP_C_WHITE, 220u);

    /* 3 micro machined bezel rivets */
    static const float k_riv[3][2] = {
        { 0.825f,  0.565f},
        {-0.904f,  0.427f},
        { 0.087f, -0.996f},
    };
    for (int k = 0; k < 3; ++k) {
        mp_gfx_fill_circle(fb, cx + k_riv[k][0] * (r - 1.1f),
                           cy + k_riv[k][1] * (r - 1.1f), 1.0f, mp_rgb565(0x4E5650u), 255u);
    }

    if (flash > 0.01f) {
        uint8_t fa = (uint8_t)mp_clampf(flash * 420.0f, 0.0f, 195.0f);
        mp_gfx_fill_circle(fb, cx, cy, r - 1.5f, mp_rgb565(0xFFF8C4u), fa);
    }
    if (ring > 0.02f) {
        float rr = r + 2.0f + (1.0f - ring) * 16.0f;
        uint8_t ra = (uint8_t)mp_clampf(ring * 230.0f, 0.0f, 230.0f);
        mp_gfx_stroke_circle(fb, cx, cy, rr, 2.2f,
                             ruby ? mp_rgb565(0xFFA060u) : mp_rgb565(0x9EE2FFu), ra);
    }
}

static void tb_draw_pachi_spring(mp_canvas_t *fb, float compression)
{
    /* Visible vertical helical steel spring directly inside right shooter lane */
    float lane_x = pachi_sx(428.5f);
    float top_y = pachi_sy(371.0f) + compression * 18.0f;
    float bot_y = 390.0f;
    if (top_y > bot_y - 10.0f) top_y = bot_y - 10.0f;

    mp_gfx_line(fb, lane_x, pachi_sy(365.0f), lane_x, bot_y, 2.6f, mp_rgb565(0x434C52u), 255u);
    mp_gfx_line(fb, lane_x - 0.6f, pachi_sy(365.0f), lane_x - 0.6f, bot_y,
                1.0f, mp_rgb565(0xDCE4E4u), 220u);

    const int coils = 7;
    float span = bot_y - top_y;
    float step = span / (float)coils;
    for (int i = 0; i < coils; ++i) {
        float y0 = top_y + (float)i * step;
        float y1 = y0 + step * 0.55f;
        mp_gfx_line(fb, lane_x - 7.5f, y0 + 0.8f, lane_x + 7.5f, y1 + 0.8f,
                    2.6f, mp_rgb565(0x1D2225u), 255u);
        mp_gfx_line(fb, lane_x - 7.0f, y0, lane_x + 7.0f, y1,
                    1.5f, mp_rgb565(0xDCD8C4u), 255u);
    }

    /* Crimson-chrome plunger cradle cup under the waiting steel ball */
    mp_gfx_fill_round_rect(fb, (int)(lane_x - 9.0f), (int)(top_y - 4.0f), 18, 6, 3,
                           mp_rgb565(0xBA2A18u));
    mp_gfx_hline(fb, (int)(lane_x - 7.0f), (int)(top_y - 3.0f), 14, mp_rgb565(0xFFB28Eu), 225u);

    /* Brushed chrome spring bottom anchor plate */
    mp_gfx_fill_round_rect(fb, (int)(lane_x - 10.0f), (int)(bot_y - 2.0f), 20, 4, 2,
                           mp_rgb565(0x96A0A6u));
}

static void tb_render_pachinko(mp_ctx_t *ctx, const toybox_state_t *st, mp_canvas_t *fb)
{
    const pachi_model_t *m = &st->pachi;
    bool en = ctx && ctx->lang_en;

    /* 1. Recessed machined chrome & dark anodized playfield well (x=28..452, y=58..400) */
    mp_gfx_fill_round_rect(fb, 26, 56, 428, 346, 22, mp_rgb565(0x464C54u));
    mp_gfx_stroke_round_rect(fb, 27, 57, 426, 344, 21, 1, mp_rgb565(0xDFE3E9u), 165u);
    mp_gfx_fill_vgrad_round_rect(fb, 28, 58, 424, 342, 20, 0xD8DDE0u, 0x5E676Fu);
    mp_gfx_stroke_round_rect(fb, 29, 59, 422, 340, 19, 1, mp_rgb565(0xF6F8F5u), 190u);
    mp_gfx_fill_round_rect(fb, 33, 63, 414, 332, 17, mp_rgb565(0x161B1Eu));

    /* Deep glossy Showa crimson-lacquer inner frame */
    mp_gfx_fill_vgrad_round_rect(fb, 35, 65, 410, 328, 15, 0xB42219u, 0x5E0E0Cu);
    mp_gfx_stroke_round_rect(fb, 36, 66, 408, 326, 14, 1, mp_rgb565(0xE0604Au), 95u);

    /* 2. Warm radial cream-parchment Showa backplate with floral sunburst lacquer pattern */
    tb_fill_radial_rrect(fb, 41, 84, 398, 307, 12,
                         224, 224, 242,
                         0xFAF0D4u, 0xECD6A6u, 0xCCA86Du, 3);

    mp_canvas_set_clip(fb, 42, 84, 368, 282);
    float bcx = pachi_sx(226.0f), bcy = pachi_sy(232.0f);

    /* 12 outer Showa sunburst botanical petals (terracotta, sage-celadon, warm marigold) */
    for (int k = 0; k < 12; ++k) {
        float a0 = (float)k * (TB_TAU_F / 12.0f);
        float a1 = a0 + 0.145f;
        float a2 = a0 - 0.145f;
        float r_mid = 90.0f;
        float r_tip = 148.0f;
        uint16_t pcol = (k % 3 == 0) ? mp_rgb565(0xE09270u)
                      : (k % 3 == 1 ? mp_rgb565(0xA4BE92u) : mp_rgb565(0xE6BD68u));
        float tip_x = bcx + mp_cosf(a0) * r_tip;
        float tip_y = bcy + mp_sinf(a0) * r_tip;
        mp_gfx_fill_tri(fb, bcx, bcy,
                        bcx + mp_cosf(a1) * r_mid, bcy + mp_sinf(a1) * r_mid,
                        tip_x, tip_y, pcol, 112u);
        mp_gfx_fill_tri(fb, bcx, bcy,
                        bcx + mp_cosf(a2) * r_mid, bcy + mp_sinf(a2) * r_mid,
                        tip_x, tip_y, pcol, 112u);
        mp_gfx_fill_circle(fb, bcx + mp_cosf(a0) * 116.0f, bcy + mp_sinf(a0) * 116.0f,
                           12.5f, pcol, 85u);
    }
    /* Secondary ring of soft inner petals offset by 15 deg */
    for (int k = 0; k < 12; ++k) {
        float a0 = ((float)k + 0.5f) * (TB_TAU_F / 12.0f);
        uint16_t pcol = (k & 1) ? mp_rgb565(0xE8C87Cu) : mp_rgb565(0xC2CCA0u);
        mp_gfx_fill_circle(fb, bcx + mp_cosf(a0) * 58.0f, bcy + mp_sinf(a0) * 58.0f,
                           10.5f, pcol, 95u);
    }
    /* Vintage coral center rosette medallion */
    mp_gfx_fill_circle(fb, bcx, bcy, 30.0f, mp_rgb565(0xFAF0D6u), 160u);
    mp_gfx_fill_circle(fb, bcx, bcy, 25.0f, mp_rgb565(0xE49672u), 155u);
    mp_gfx_stroke_circle(fb, bcx, bcy, 33.0f, 1.1f, mp_rgb565(0xC89D6Au), 115u);

    /* Subtle vintage diagonal diamond micro-lattice */
    uint16_t lat_c = mp_rgb565(0xB49264u);
    for (int ly = 90; ly < 354; ly += 20) {
        int off = ((ly / 20) & 1) ? 10 : 0;
        for (int lx = 52 + off; lx < 404; lx += 20) {
            mp_gfx_pixel(fb, lx, ly, lat_c, 92u);
            mp_gfx_pixel(fb, lx + 1, ly + 1, lat_c, 60u);
            mp_gfx_pixel(fb, lx - 1, ly + 1, lat_c, 60u);
        }
    }
    mp_canvas_reset_clip(fb);

    /* Glossy crimson-lacquer Showa upper corner spandrels outside top curved chrome arch */
    uint16_t crim = mp_rgb565(0x931913u);
    mp_gfx_fill_tri(fb, 39.0f, 76.0f, pachi_sx(117.0f), 76.0f,
                    pachi_sx(117.0f), pachi_sy(95.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 39.0f, 76.0f, pachi_sx(117.0f), pachi_sy(95.0f),
                    pachi_sx(73.0f), pachi_sy(118.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 39.0f, 76.0f, pachi_sx(73.0f), pachi_sy(118.0f),
                    pachi_sx(50.0f), pachi_sy(143.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 39.0f, 76.0f, pachi_sx(50.0f), pachi_sy(143.0f),
                    pachi_sx(43.0f), pachi_sy(169.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 39.0f, 76.0f, pachi_sx(43.0f), pachi_sy(169.0f),
                    39.0f, pachi_sy(169.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 441.0f, 76.0f, pachi_sx(352.0f), 76.0f,
                    pachi_sx(352.0f), pachi_sy(95.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 441.0f, 76.0f, pachi_sx(352.0f), pachi_sy(95.0f),
                    pachi_sx(398.0f), pachi_sy(101.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 441.0f, 76.0f, pachi_sx(398.0f), pachi_sy(101.0f),
                    pachi_sx(443.0f), pachi_sy(145.0f), crim, 255u);
    mp_gfx_fill_tri(fb, 441.0f, 76.0f, pachi_sx(443.0f), pachi_sy(145.0f),
                    441.0f, pachi_sy(145.0f), crim, 255u);

    /* Gold-rimmed Showa ruby diamond emblem nestled in upper-left crimson spandrel */
    float emx = 57.0f, emy = 92.0f;
    mp_gfx_fill_tri(fb, emx, emy - 11.0f, emx + 9.0f, emy, emx, emy + 11.0f, mp_rgb565(0xDFB45Cu), 255u);
    mp_gfx_fill_tri(fb, emx, emy - 11.0f, emx - 9.0f, emy, emx, emy + 11.0f, mp_rgb565(0xDFB45Cu), 255u);
    mp_gfx_fill_tri(fb, emx, emy - 7.5f, emx + 6.0f, emy, emx, emy + 7.5f, mp_rgb565(0xC82218u), 255u);
    mp_gfx_fill_tri(fb, emx, emy - 7.5f, emx - 6.0f, emy, emx, emy + 7.5f, mp_rgb565(0x88130Du), 255u);
    mp_gfx_line(fb, emx - 4.0f, emy - 1.5f, emx, emy - 6.0f, 1.1f, mp_rgb565(0xFFAC8Au), 210u);

    /* Shaded recessed right shooter channel groove */
    mp_gfx_fill_rect_a(fb, (int)pachi_sx(414.0f), (int)pachi_sy(148.0f),
                       (int)(29.0f * PACHI_VIEW_SCALE), (int)(242.0f * PACHI_VIEW_SCALE),
                       mp_rgb565(0x88724Eu), 52u);

    /* 3. Bottom drain trough back layer */
    mp_gfx_fill_round_rect(fb, (int)pachi_sx(45.0f), (int)pachi_sy(371.0f),
                           (int)(366.0f * PACHI_VIEW_SCALE), 22, 4, mp_rgb565(0x141918u));
    tb_draw_chrome_rail(fb, pachi_sx(47.0f), pachi_sy(371.5f),
                        pachi_sx(410.0f), pachi_sy(371.5f), 2.2f);

    /* 4. Gleaming chrome walls & shooter arch directly from C model */
    for (int i = 0; i < m->wall_count; ++i) {
        const pachi_wall_t *w = &m->walls[i];
        tb_draw_chrome_rail(fb, pachi_sx(w->ax), pachi_sy(w->ay),
                            pachi_sx(w->bx), pachi_sy(w->by), 4.6f);
    }

    /* 5. Visible compressing helical spring in right shooter lane */
    tb_draw_pachi_spring(fb, m->launcher_compression);

    /* 6. Catch cup rear throats */
    for (int c = 0; c < 5; ++c) {
        tb_draw_pachi_cup(fb, pachi_sx(k_pachi_cups[c]), pachi_sy(368.0f),
                          c, m->fever_seconds > 0.0f, m->elapsed, false);
    }

    /* 7. Gleaming 3D shaded brass/chrome pins (bright top-left specular + dark drop shadow) */
    for (int p = 0; p < m->peg_count; ++p) {
        float px = pachi_sx(m->pegs[p].x);
        float py = pachi_sy(m->pegs[p].y);
        float pr = m->pegs[p].radius * PACHI_VIEW_SCALE;
        mp_gfx_fill_circle(fb, px + 1.1f, py + 2.1f, pr + 0.35f, mp_rgb565(0x463420u), 110u);
        mp_gfx_fill_circle(fb, px, py, pr + 0.35f, mp_rgb565(0x3B382Eu), 255u);
        mp_gfx_fill_circle(fb, px - 0.25f, py - 0.30f, pr - 0.15f, mp_rgb565(0xD6C89Cu), 255u);
        mp_gfx_fill_circle(fb, px - 0.85f, py - 0.95f, 1.15f, MP_C_WHITE, 245u);
        if (m->pegs[p].flash > 0.01f) {
            uint8_t ga = (uint8_t)mp_clampf(m->pegs[p].flash * 1200.0f, 0.0f, 235.0f);
            mp_gfx_fill_circle(fb, px, py, pr + 2.2f, mp_rgb565(0xFFF7B8u), ga);
            mp_gfx_fill_circle(fb, px, py, pr + 0.5f, MP_C_WHITE, ga);
        }
    }

    /* 8. Lush ruby & sapphire mechanical bumpers */
    for (int b = 0; b < PACHI_BUMPERS; ++b) {
        tb_draw_pachi_bumper(fb, pachi_sx(m->bumpers[b].x), pachi_sy(m->bumpers[b].y),
                             m->bumpers[b].radius * PACHI_VIEW_SCALE,
                             m->bumpers[b].flash, m->bumper_ring[b], b);
    }

    /* 8b. Twin Showa crimson-rubber & chrome mechanical flippers (L/R handheld keys) */
    for (int f = 0; f < 2; ++f) {
        bool is_r = (f == 1);
        float pos = is_r ? m->flip_r_pos : m->flip_l_pos;
        bool active = is_r ? m->flip_r_down : m->flip_l_down;
        float fax = 0.0f, fay = 0.0f, fbx = 0.0f, fby = 0.0f;
        pachi_flipper_endpoints(is_r, pos, &fax, &fay, &fbx, &fby);
        float sax = pachi_sx(fax), say = pachi_sy(fay);
        float sbx = pachi_sx(fbx), sby = pachi_sy(fby);
        /* Drop shadow onto warm lacquered playfield */
        mp_gfx_line(fb, sax + 1.5f, say + 3.0f, sbx + 1.5f, sby + 3.0f, 10.5f, mp_rgb565(0x3C2614u), 130u);
        /* Crimson/vermilion elastomer rubber sleeve (brightens under solenoid lift) */
        uint16_t rub = active ? mp_rgb565(0xFF5D2Au) : mp_rgb565(0xC82D1Eu);
        mp_gfx_line(fb, sax, say, sbx, sby, 9.2f, mp_rgb565(0x3B100Au), 255u);
        mp_gfx_line(fb, sax, say, sbx, sby, 7.2f, rub, 255u);
        /* Brushed-ivory/chrome core spine + specular highlight */
        mp_gfx_line(fb, sax, say, sbx, sby, 3.4f, active ? mp_rgb565(0xFFF6D6u) : mp_rgb565(0xE8E2CEu), 255u);
        mp_gfx_line(fb, sax, say - 0.8f, sbx, sby - 0.8f, 1.2f, MP_C_WHITE, 215u);
        /* Machined brass pivot rivet & tip cap */
        mp_gfx_fill_circle(fb, sbx, sby, 3.6f, rub, 255u);
        mp_gfx_fill_circle(fb, sax, say, 6.4f, mp_rgb565(0x3D3528u), 255u);
        mp_gfx_fill_circle(fb, sax, say, 4.8f, mp_rgb565(0xDEC27Cu), 255u);
        mp_gfx_fill_circle(fb, sax - 1.1f, say - 1.1f, 1.6f, MP_C_WHITE, 235u);
    }

    /* 9. Photorealistic chrome steel balls + subtle fast exposure trails */
    for (int i = 0; i < PACHI_CAPACITY; ++i) {
        const pachi_ball_t *b = &m->balls[i];
        if (!b->active) continue;

        if (b->phase == PACHI_BALL_FLYING && st->trails[i].count > 1u &&
            tb_len2f(b->vx, b->vy) > 175.0f) {
            const tb_trail_t *tr = &st->trails[i];
            for (uint8_t k = 0u; k + 1u < tr->count; ++k) {
                uint8_t ta = (uint8_t)(16u + k * 13u);
                float rr = (3.4f + (float)k * 0.42f) * PACHI_VIEW_SCALE;
                mp_gfx_fill_circle(fb, pachi_sx(tr->x[k]), pachi_sy(tr->y[k]),
                                   rr, mp_rgb565(0xDCE4E8u), ta);
            }
        }

        float bx = pachi_sx(b->x);
        float by = pachi_sy(b->y);
        uint8_t alpha = 255u;

        if (b->phase == PACHI_BALL_PENDING) {
            by = pachi_sy(365.0f) + m->launcher_compression * 18.0f;
        } else if (b->phase == PACHI_BALL_CAPTURING) {
            float prog = mp_clampf(b->capture_elapsed / PACHI_CAPTURE_SECONDS, 0.0f, 1.0f);
            alpha = (uint8_t)mp_clampf((1.0f - prog * 0.82f) * 255.0f, 40.0f, 255.0f);
            if (b->capture_cup >= 0 && b->capture_cup < 5) {
                float cpx = pachi_sx(k_pachi_cups[b->capture_cup]);
                float cpy = pachi_sy(368.0f);
                mp_canvas_set_clip(fb, (int)(cpx - 16.0f), (int)(cpy - 18.0f), 32, 22);
            }
        }

        tb_draw_steel_ball(fb, bx, by, PACHI_BALL_RADIUS * PACHI_VIEW_SCALE,
                           1.2f, 2.3f, alpha, false);

        if (b->phase == PACHI_BALL_CAPTURING) mp_canvas_reset_clip(fb);
    }

    /* 10. Front brushed-metal drain sill lip (occludes missed balls cleanly) */
    int sill_x = (int)pachi_sx(43.0f);
    int sill_y = (int)pachi_sy(378.0f);
    int sill_w = (int)(370.0f * PACHI_VIEW_SCALE);
    mp_gfx_fill_vgrad_round_rect(fb, sill_x, sill_y, sill_w, 391 - sill_y, 5, 0x989D93u, 0x2A302Eu);
    mp_gfx_hline(fb, sill_x + 2, sill_y, sill_w - 4, mp_rgb565(0xFAF6DFu), 245u);
    mp_gfx_hline(fb, sill_x + 2, sill_y + 2, sill_w - 4, mp_rgb565(0x3B4442u), 210u);

    tb_draw_chrome_rail(fb, pachi_sx(414.0f), pachi_sy(365.0f),
                        pachi_sx(414.0f), 390.0f, 4.4f);

    /* 11. Front translucent ruby/emerald catch cups + crisp sill point markings */
    for (int c = 0; c < 5; ++c) {
        float cpx = pachi_sx(k_pachi_cups[c]);
        float cpy = pachi_sy(368.0f);
        tb_draw_pachi_cup(fb, cpx, cpy, c, m->fever_seconds > 0.0f, m->elapsed, true);
        if (c != 2) {
            char cbuf[32];
            snprintf(cbuf, sizeof(cbuf), "%d", k_pachi_cup_points[c]);
            mp_font_draw_aligned(fb, MP_FONT_SM, (int)(cpx - 22.0f), 370, 44, MP_ALIGN_CENTER,
                                 cbuf, mp_rgb565(0xE2E6D2u), 225u);
        }
    }

    /* FEVER indicator jewel lamp + 500 mounted cleanly beneath center ruby cup */
    float fx = pachi_sx(240.0f), fy = 381.5f;
    bool fever_on = (m->fever_seconds > 0.0f);
    mp_gfx_fill_circle(fb, fx - 24.0f, fy, 5.8f, mp_rgb565(0x282D2Eu), 255u);
    if (fever_on) {
        bool hi = mp_sinf(m->elapsed * 10.0f) >= 0.0f;
        mp_gfx_fill_circle(fb, fx - 24.0f, fy, 10.5f, mp_rgb565(0xFF7B26u), hi ? 120u : 60u);
        mp_gfx_fill_circle(fb, fx - 24.0f, fy, 4.4f,
                           hi ? mp_rgb565(0xFFF3A8u) : mp_rgb565(0xFF6820u), 255u);
    } else {
        mp_gfx_fill_circle(fb, fx - 24.0f, fy, 3.9f, mp_rgb565(0x522118u), 255u);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, (int)(fx - 12.0f), 370, 46, MP_ALIGN_LEFT,
                         "500", fever_on ? mp_rgb565(0xFFE882u) : mp_rgb565(0xF6D99Cu), 245u);

    /* 12. Subtle cover-glass reflection streak across upper-left corner & impact edge shimmer */
    mp_canvas_set_clip(fb, 38, 68, 404, 322);
    mp_gfx_line(fb, 52.0f, 152.0f, 146.0f, 64.0f, 22.0f, MP_C_WHITE, 26u);
    mp_gfx_line(fb, 68.0f, 168.0f, 174.0f, 68.0f, 6.0f, MP_C_WHITE, 22u);
    mp_canvas_reset_clip(fb);

    if (st->impact_shimmer > 0.12f) {
        mp_gfx_vline(fb, 40, 76, 304, MP_C_WHITE,
                     (uint8_t)mp_clampf(st->impact_shimmer * 95.0f, 0.0f, 95.0f));
    }

    /* 13. Floating +50 / +100 / +250 / +500 pop labels */
    for (int i = 0; i < PACHI_MAX_POPS; ++i) {
        const tb_pop_t *pop = &st->pops[i];
        if (!pop->active) continue;
        float t = pop->age / pop->dur;
        uint8_t a = (uint8_t)mp_clampf((1.0f - t) * 340.0f, 0.0f, 255.0f);
        char pbuf[32];
        snprintf(pbuf, sizeof(pbuf), "+%d", pop->value);
        int tx = (int)pachi_sx(pop->x) - 30;
        int ty = (int)(pachi_sy(pop->y) - t * 22.0f);
        uint16_t pcol = (pop->kind == 2u) ? mp_rgb565(0xFFE97Du)
                      : (pop->kind == 1u ? mp_rgb565(0x98FFBAu) : mp_rgb565(0xFFF7D6u));
        mp_font_draw_aligned(fb, MP_FONT_SM, tx + 1, ty + 1, 60, MP_ALIGN_CENTER,
                             pbuf, mp_rgb565(0x3A1A10u), a);
        mp_font_draw_aligned(fb, MP_FONT_SM, tx, ty, 60, MP_ALIGN_CENTER, pbuf, pcol, a);
    }

    /* 14. Brushed-brass hardware plaque Round Complete modal (ZERO generic pill chrome) */
    if (m->finished) {
        mp_gfx_fill_round_rect_a(fb, 108, 148, 264, 184, 10, mp_rgb565(0x161411u), 240u);
        mp_gfx_stroke_round_rect(fb, 108, 148, 264, 184, 10, 2, mp_rgb565(0xD8B978u), 240u);
        mp_gfx_stroke_round_rect(fb, 112, 152, 256, 176, 7, 1, mp_rgb565(0x6E5D3Cu), 185u);
        tb_draw_mini_screw(fb, 121.0f, 161.0f);
        tb_draw_mini_screw(fb, 359.0f, 161.0f);
        tb_draw_mini_screw(fb, 121.0f, 319.0f);
        tb_draw_mini_screw(fb, 359.0f, 319.0f);

        mp_font_draw_aligned(fb, MP_FONT_SM, 114, 166, 252, MP_ALIGN_CENTER,
                             en ? "ROUND COMPLETE" : "本局结算", mp_rgb565(0xE8C174u), 255u);
        char sbuf[32];
        snprintf(sbuf, sizeof(sbuf), "%u", (unsigned)m->score);
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, 114, 192, 252, MP_ALIGN_CENTER,
                             sbuf, mp_rgb565(0xFFF6DFu), 255u);
        snprintf(sbuf, sizeof(sbuf), "%s %u", en ? "BEST" : "最高", (unsigned)st->best_pachi_score);
        mp_font_draw_aligned(fb, MP_FONT_SM, 114, 242, 252, MP_ALIGN_CENTER,
                             sbuf, mp_rgb565(0xB8C2C0u), 255u);

        tb_draw_mech_key(fb, 154, 272, 172, 44,
                         0xEB4D22u, 0xA82010u, 0xFFA880u, 0x521208u,
                         false, false, false, 0u,
                         false, 0u,
                         en ? "PLAY AGAIN" : "再来一局", 0xFFFFFFu, false);
    }
}

/* ============================================================================
 * Mode 1 Renderer: V4 Glazed Celadon & Amber 3-Ball Rolling Maze (迷宫)
 * ============================================================================ */

typedef struct {
    uint32_t hi_rgb;        /* Glazed upper-left porcelain highlight */
    uint32_t mid_rgb;       /* Core translucent glaze center */
    uint32_t rim_rgb;       /* Deeper ceramic glaze rim */
    uint32_t ink_rgb;       /* Deep glaze halftone / resting bowl dimple */
    uint32_t accent_rgb;    /* Diagonal ceramic corner accent */
    uint32_t wall_sh_rgb;   /* Raised porcelain wall drop shadow */
    uint32_t wall_side_rgb; /* Raised porcelain wall side bevel */
    uint32_t bowl_hi_rgb;   /* Illuminated upper-left bowl slope */
} maze_palette_t;

static const maze_palette_t k_maze_palettes[2] = {
    {
        /* 0: 青瓷 CELADON (#4E9A90 warm jade-teal center -> #245E5A deeper celadon rim) */
        .hi_rgb        = 0x72B7ADu,
        .mid_rgb       = 0x4E9A90u,
        .rim_rgb       = 0x245E5Au,
        .ink_rgb       = 0x163E42u,
        .accent_rgb    = 0xEBC278u,
        .wall_sh_rgb   = 0x194748u,
        .wall_side_rgb = 0xA3B7B2u,
        .bowl_hi_rgb   = 0x8BC7BCu,
    },
    {
        /* 1: 琥珀 AMBER (#C98738 warm honey-amber center -> #7C4716 deeper amber rim) */
        .hi_rgb        = 0xE4B86Bu,
        .mid_rgb       = 0xC98738u,
        .rim_rgb       = 0x7C4716u,
        .ink_rgb       = 0x542B0Bu,
        .accent_rgb    = 0xB55A3Au,
        .wall_sh_rgb   = 0x62340Fu,
        .wall_side_rgb = 0xCBB188u,
        .bowl_hi_rgb   = 0xEED08Cu,
    },
};

/* Smooth per-pixel radial-shaded concave glazed ceramic bowl */
static void tb_draw_maze_bowl(mp_canvas_t *fb, const maze_palette_t *pal,
                              float cx, float cy, float br)
{
    if (!fb || !fb->pixels || br <= 2.0f) return;

    int x0 = mp_clampi(mp_ifloorf(cx - br - 1.5f), fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(mp_ifloorf(cy - br - 1.5f), fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(mp_iceilf(cx + br + 1.5f), fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(mp_iceilf(cy + br + 1.5f), fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    /* Offset resting dimple center toward bottom-right for realistic top-left light concavity */
    float ox = cx + 4.8f;
    float oy = cy + 6.4f;
    float inv_span = 1.0f / (br * 1.15f);

    for (int py = y0; py < y1; ++py) {
        float fy = (float)py + 0.5f;
        float dy = fy - cy;
        float dy2 = dy * dy;
        uint16_t *row = &fb->pixels[py * fb->width];
        for (int px = x0; px < x1; ++px) {
            float fx = (float)px + 0.5f;
            float dx = fx - cx;
            float dist = mp_sqrtf(dx * dx + dy2);
            float cov = mp_clampf(br + 0.5f - dist, 0.0f, 1.0f);
            if (cov <= 0.01f) continue;

            float gdx = fx - ox;
            float gdy = fy - oy;
            float g = mp_clampf(mp_sqrtf(gdx * gdx + gdy * gdy) * inv_span, 0.0f, 1.0f);
            uint32_t rgb;
            if (g < 0.36f) {
                rgb = tb_lerp_rgb888(pal->ink_rgb, pal->rim_rgb, (int)(g * (255.0f / 0.36f)));
            } else if (g < 0.72f) {
                rgb = tb_lerp_rgb888(pal->rim_rgb, pal->mid_rgb, (int)((g - 0.36f) * (255.0f / 0.36f)));
            } else if (g < 0.92f) {
                rgb = tb_lerp_rgb888(pal->mid_rgb, pal->bowl_hi_rgb, (int)((g - 0.72f) * (255.0f / 0.20f)));
            } else {
                rgb = tb_lerp_rgb888(pal->bowl_hi_rgb, pal->rim_rgb, (int)((g - 0.92f) * (255.0f / 0.08f)));
            }

            uint16_t bcol = mp_rgb565(rgb);
            uint8_t a = (uint8_t)(cov * 255.0f);
            row[px] = (a >= 255u) ? bcol : mp_blend565(row[px], bcol, a);
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Porcelain outer bowl rim + upper-left lit glaze crescent + inner shade arc */
    mp_gfx_stroke_circle(fb, cx, cy, br - 0.8f, 1.5f, mp_rgb565(0xF5F3DFu), 205u);
    mp_gfx_arc(fb, cx, cy, br - 3.6f, 1.4f, 292.0f, 112.0f, mp_rgb565(0xFBF9E8u), 215u);
    mp_gfx_arc(fb, cx, cy, br - 4.8f, 1.2f, 112.0f, 108.0f, mp_rgb565(pal->ink_rgb), 155u);
}

static void tb_draw_maze_walls_pass(mp_canvas_t *fb, const maze_model_t *m,
                                    float dx, float dy, float thick, uint16_t col)
{
    int i = 0;
    while (i < m->wall_count) {
        float ax = maze_sx(m->walls[i].ax);
        float ay = maze_sy(m->walls[i].ay);
        float bx = maze_sx(m->walls[i].bx);
        float by = maze_sy(m->walls[i].by);

        /* Coalesce consecutive axis-aligned segments to cut draw count & prevent seams */
        bool horiz = (tb_absf(by - ay) < 0.35f);
        bool vert = (tb_absf(bx - ax) < 0.35f);
        int j = i + 1;
        while ((horiz || vert) && j < m->wall_count) {
            float nax = maze_sx(m->walls[j].ax);
            float nay = maze_sy(m->walls[j].ay);
            float nbx = maze_sx(m->walls[j].bx);
            float nby = maze_sy(m->walls[j].by);
            if (tb_absf(nax - bx) > 0.4f || tb_absf(nay - by) > 0.4f) break;
            if (horiz && tb_absf(nby - ay) < 0.35f) {
                bx = nbx;
                by = nby;
                ++j;
            } else if (vert && tb_absf(nbx - ax) < 0.35f) {
                bx = nbx;
                by = nby;
                ++j;
            } else {
                break;
            }
        }
        mp_gfx_line(fb, ax + dx, ay + dy, bx + dx, by + dy, thick, col, 255u);
        i = j;
    }
}

static void tb_render_maze(mp_ctx_t *ctx, const toybox_state_t *st, mp_canvas_t *fb)
{
    const maze_model_t *m = &st->maze;
    const maze_palette_t *pal = &k_maze_palettes[st->maze_theme & 1u];
    bool en = ctx && ctx->lang_en;

    /* 1. Identical machined brushed-chrome & anodized playfield well (x=28..452, y=58..400) */
    mp_gfx_fill_round_rect(fb, 26, 56, 428, 346, 22, mp_rgb565(0x464C54u));
    mp_gfx_stroke_round_rect(fb, 27, 57, 426, 344, 21, 1, mp_rgb565(0xDFE3E9u), 165u);
    mp_gfx_fill_vgrad_round_rect(fb, 28, 58, 424, 342, 20, 0xD8DDE0u, 0x5E676Fu);
    mp_gfx_stroke_round_rect(fb, 29, 59, 422, 340, 19, 1, mp_rgb565(0xF6F8F5u), 190u);
    mp_gfx_fill_round_rect(fb, 34, 63, 412, 332, 16, mp_rgb565(0x162426u));
    mp_gfx_stroke_round_rect(fb, 35, 64, 410, 330, 15, 1, mp_rgb565(0xF6F0DCu), 130u);

    /* 2. Warm Radial Glazed Ceramic Enamel Surface (Celadon #4E9A90->#245E5A or Amber #C98738->#7C4716) */
    tb_fill_radial_rrect(fb, 37, 66, 406, 326, 14,
                         214, 198, 265,
                         pal->hi_rgb, pal->mid_rgb, pal->rim_rgb, 2);

    mp_canvas_set_clip(fb, 37, 66, 406, 326);

    /* Diagonal ceramic corner accent marks + delicate screen-printed registration strokes */
    uint16_t acc_c = mp_rgb565(pal->accent_rgb);
    mp_gfx_fill_tri(fb, 37.0f, 66.0f, 118.0f, 66.0f, 37.0f, 147.0f, acc_c, 58u);
    mp_gfx_fill_tri(fb, 443.0f, 392.0f, 362.0f, 392.0f, 443.0f, 311.0f, acc_c, 58u);

    uint16_t reg_hi = mp_rgb565(0xF6EED2u);
    for (int k = 0; k < 5; ++k) {
        float off = (float)k * 5.0f;
        mp_gfx_line(fb, 54.0f + off, 69.0f, 39.0f, 84.0f + off, 1.0f, reg_hi, 48u);
        mp_gfx_line(fb, 441.0f, 356.0f + off, 405.0f + off, 390.0f, 1.0f, reg_hi, 48u);
    }

    /* Subtle micro-dot ceramic glaze halftone texture */
    uint16_t ink_c = mp_rgb565(pal->ink_rgb);
    for (int gy = 74; gy < 386; gy += 8) {
        int shift = ((gy / 8) & 1) ? 4 : 0;
        for (int gx = 45 + shift; gx < 436; gx += 8) {
            mp_gfx_pixel(fb, gx, gy, ink_c, 42u);
        }
    }

    /* 4 realistic machined inner tray screws */
    tb_draw_mini_screw(fb, 48.0f, 76.0f);
    tb_draw_mini_screw(fb, 432.0f, 76.0f);
    tb_draw_mini_screw(fb, 48.0f, 382.0f);
    tb_draw_mini_screw(fb, 432.0f, 382.0f);

    /* 3. Smooth Radial-Shaded Recessed Central Glazed Ceramic Bowl */
    float br = MAZE_BOWL_RADIUS * MAZE_VIEW_SCALE;
    tb_draw_maze_bowl(fb, pal, MAZE_VIEW_CX, MAZE_VIEW_CY, br);

    if (st->bowl_pulse > 0.02f) {
        uint8_t pa = (uint8_t)mp_clampf(st->bowl_pulse * 210.0f, 0.0f, 210.0f);
        mp_gfx_fill_circle(fb, MAZE_VIEW_CX, MAZE_VIEW_CY, br * 0.86f,
                           mp_rgb565(0x88F7BAu), (uint8_t)(pa / 3u));
        mp_gfx_stroke_circle(fb, MAZE_VIEW_CX, MAZE_VIEW_CY,
                             br + (1.0f - st->bowl_pulse) * 18.0f,
                             2.4f, mp_rgb565(0xA4FFD0u), pa);
    }

    /* 4. Sculpted 3D Raised White Porcelain Walls (shadow + side bevel + #F7F5EE top + highlight) */
    tb_draw_maze_walls_pass(fb, m, 2.0f, 3.8f, 7.6f, mp_rgb565(pal->wall_sh_rgb));
    tb_draw_maze_walls_pass(fb, m, 0.4f, 1.5f, 5.9f, mp_rgb565(pal->wall_side_rgb));
    tb_draw_maze_walls_pass(fb, m, -0.2f, -0.4f, 4.5f, mp_rgb565(0xF7F5EEu));
    tb_draw_maze_walls_pass(fb, m, -0.7f, -1.1f, 1.3f, mp_rgb565(0xFFFDF6u));

    /* 5. Three Photorealistic Chrome Steel Balls (soft cast shadows shifted by tilt!) */
    float sh_x = 1.6f + m->gravity.x * 1.8f;
    float sh_y = 2.8f + m->gravity.y * 1.8f;
    for (int i = 0; i < MAZE_BALLS; ++i) {
        const maze_ball_t *b = &m->balls[i];
        tb_draw_steel_ball(fb, maze_sx(b->x), maze_sy(b->y),
                           MAZE_BALL_RADIUS * MAZE_VIEW_SCALE,
                           sh_x, sh_y, 255u, b->settled);
    }

    /* 6. Subtle moving crystal glass cover glare responding to real tilt */
    float gx_glare = 136.0f + m->gravity.x * 26.0f;
    mp_gfx_line(fb, gx_glare, 64.0f, gx_glare + 68.0f, 394.0f, 18.0f, MP_C_WHITE, 14u);
    mp_gfx_line(fb, gx_glare + 20.0f, 64.0f, gx_glare + 88.0f, 394.0f, 5.0f, MP_C_WHITE, 22u);

    /* Subtle inner glass rim reflection */
    mp_gfx_stroke_round_rect(fb, 38, 67, 404, 324, 13, 1, mp_rgb565(0xE8F2E4u), 68u);

    /* Subtle virtual thumbstick tilt reticle while touch-dragging */
    if (st->maze_dragging) {
        float ax = (float)st->drag_start_x;
        float ay = (float)st->drag_start_y;
        mp_gfx_stroke_circle(fb, ax, ay, 24.0f, 1.5f, MP_C_WHITE, 105u);
        mp_gfx_fill_circle(fb, ax + st->touch_tx * 20.0f, ay + st->touch_ty * 20.0f,
                           6.0f, mp_rgb565(0xA4FFD0u), 175u);
    }

    mp_canvas_reset_clip(fb);

    /* Non-blocking settling cue only while a steel ball is actively settling in the bowl */
    bool settling = false;
    for (int i = 0; i < MAZE_BALLS; ++i) {
        if (!m->balls[i].settled && tb_len2f(m->balls[i].x, m->balls[i].y) < 28.0f) {
            settling = true;
            break;
        }
    }
    if (settling && !m->complete) {
        mp_gfx_fill_round_rect_a(fb, 184, 166, 112, 24, 4, mp_rgb565(0x142624u), 215u);
        mp_gfx_stroke_round_rect(fb, 184, 166, 112, 24, 4, 1, mp_rgb565(0xC2DCD4u), 160u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 184, 169, 112, MP_ALIGN_CENTER,
                             en ? "STEADY..." : "稳住入碗...",
                             mp_rgb565(0xFFF0A2u), 255u);
    }

    /* 7. Celebratory 3/3 Clear Hardware Plaque Modal (ZERO generic pill chrome) */
    if (m->complete) {
        mp_gfx_fill_round_rect_a(fb, 104, 150, 272, 196, 10, mp_rgb565(0x132022u), 240u);
        mp_gfx_stroke_round_rect(fb, 104, 150, 272, 196, 10, 2, mp_rgb565(0x88D8C0u), 240u);
        mp_gfx_stroke_round_rect(fb, 108, 154, 264, 188, 7, 1, mp_rgb565(0x466D68u), 185u);
        tb_draw_mini_screw(fb, 117.0f, 163.0f);
        tb_draw_mini_screw(fb, 363.0f, 163.0f);
        tb_draw_mini_screw(fb, 117.0f, 333.0f);
        tb_draw_mini_screw(fb, 363.0f, 333.0f);

        mp_font_draw_aligned(fb, MP_FONT_LG, 108, 168, 264, MP_ALIGN_CENTER,
                             en ? "3/3 CLEARED!" : "3/3 过关!", mp_rgb565(0x80F6B4u), 255u);

        char tbuf[40];
        float used = st->maze_demo_used ? m->elapsed : st->maze_manual_sec;
        int tot = (int)used;
        snprintf(tbuf, sizeof(tbuf), "%s %d:%02d",
                 st->maze_demo_used ? "AUTO" : (en ? "TIME" : "用时"),
                 (tot / 60) % 100, tot % 60);
        mp_font_draw_aligned(fb, MP_TYPE_LABEL, 108, 210, 264, MP_ALIGN_CENTER,
                             tbuf, mp_rgb565(0xF7F5EAu), 255u);

        if (st->maze_best_ds > 0u) {
            uint32_t bs = st->maze_best_ds / 10u;
            uint32_t bd = st->maze_best_ds % 10u;
            snprintf(tbuf, sizeof(tbuf), "%s %u:%02u.%u", en ? "BEST" : "最佳",
                     (unsigned)(bs / 60u), (unsigned)(bs % 60u), (unsigned)bd);
            mp_font_draw_aligned(fb, MP_FONT_SM, 108, 248, 264, MP_ALIGN_CENTER,
                                 tbuf, mp_rgb565(0xF2CC78u), 255u);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, 108, 248, 264, MP_ALIGN_CENTER,
                                 en ? "Tap or press BOOT" : "点击或按 BOOT 进入下一关",
                                 mp_rgb565(0xB4C6C0u), 255u);
        }

        tb_draw_mech_key(fb, 156, 288, 168, 44,
                         0xEFE6CFu, 0xC6B99Au, 0xFFFBF0u, 0x5C5544u,
                         false, false, false, 0u,
                         false, 0u,
                         en ? "NEXT LEVEL" : "下一关", 0x201D18u, true);
    }
}

/* ============================================================================
 * Main Render Entry & App Descriptor
 * ============================================================================ */

static void tb_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const toybox_state_t *st = (const toybox_state_t *)state;
    if (!st || !fb) return;
    tb_render_chassis_bg(fb);
    tb_render_top_window(ctx, st, fb);

    if (st->tab == 0u) {
        tb_render_pachinko(ctx, st, fb);
    } else {
        tb_render_maze(ctx, st, fb);
    }

    tb_render_bottom_deck(ctx, st, fb);
}

static void save_session(void *dst, const void *state)
{
    toybox_state_t *v = dst;
    memcpy(dst, state, sizeof(toybox_state_t));
    tb_cancel_pachi_charge(NULL, v);
    v->pachi.flip_l_down = v->pachi.flip_r_down = false;
    v->maze_dragging = v->maze_drag_moved = v->ia_chord_latched = false;
    v->suppress_next_tap = v->suppress_next_boot_click = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(toybox_state_t));
}

const mp_app_desc_t mp_app_reflex = {
    .id = MP_APP_REFLEX,
    .slug = "toybox",
    .name_zh = "掌上弹珠",
    .name_en = "Toy Box",
    .icon = MP_ICO_REFLEX,
    .page = 5,
    .slot = 3,
    .flags = MP_APP_FLAG_GAME_PAUSE_ON_ALERT | MP_APP_FLAG_KEEP_AWAKE |
             MP_APP_FLAG_NO_EDGE_BACK | MP_APP_FLAG_BOOT_HOLD_OWNED | MP_APP_FLAG_NEEDS_IMU,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(toybox_state_t),
    .on_enter = tb_enter,
    .on_exit = tb_exit,
    .on_input = tb_input,
    .on_tick = tb_tick,
    .on_render = tb_render,
    .on_back = tb_on_back,
};
