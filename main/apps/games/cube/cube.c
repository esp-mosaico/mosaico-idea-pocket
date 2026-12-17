// SPDX-License-Identifier: Apache-2.0
#include "cube.h"
#include <float.h>
#include <math.h>
#include <string.h>

/* Each sticker keeps its color by identity and its integer position after
 * each snapped quarter-turn. Only the current turn uses floating point. */
#define STEP .826f
#define BODY_RADIUS .079f
#define BODY_HALF (1.5f * STEP - .008f)
#define STICKER_PLANE (BODY_HALF + .021f)
#define TILE_HALF .359f
#define TILE_RADIUS .111f
#define QUARTER 1.57079633f
#define SETTLE_SECONDS .115f

static const uint32_t colors[6] = {
    0x12d581, 0x2086ff,  /* left, right */
    0xffda26, 0xfffefa,  /* bottom, top */
    0xff8118, 0xff3741,  /* back, front */
};

static float get(vec3_t p, int axis)
{
    return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
}

static vec3_t vec(const float p[3])
{
    return (vec3_t){p[0], p[1], p[2]};
}

static void rotate_pair(float *u, float *v, float c, float sn)
{
    const float a = *u, b = *v;
    *u = c * a - sn * b;
    *v = sn * a + c * b;
}

static vec3_t rotated(vec3_t p, int axis, float c, float sn)
{
    if (axis == 0) rotate_pair(&p.y, &p.z, c, sn);
    else if (axis == 1) rotate_pair(&p.z, &p.x, c, sn);
    else if (axis == 2) rotate_pair(&p.x, &p.y, c, sn);
    return p;
}

void cube_reset(cube_state_t *s)
{
    memset(s, 0, sizeof(*s));
    s->axis = -1;
    for (int f = 0; f < 6; ++f) {
        const int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                cube_sticker_t *tile = &s->stickers[9 * f + 3 * row + col];
                tile->face = f;
                tile->cell[a] = (f & 1) ? 1 : -1;
                tile->cell[u] = col - 1;
                tile->cell[v] = row - 1;
            }
        }
    }
}

static void quarter_turn(int8_t p[3], int axis, int sign)
{
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    const int8_t tmp = p[u];
    p[u] = -sign * p[v];
    p[v] = sign * tmp;
}

static void finish_settle(cube_state_t *s)
{
    if (s->settle_target != 0.f) {
        const int sign = s->settle_target < 0.f ? -1 : 1;
        for (int i = 0; i < 54; ++i) {
            cube_sticker_t *tile = &s->stickers[i];
            if (tile->cell[s->axis] != s->layer) continue;
            quarter_turn(tile->cell, s->axis, sign);
            int8_t normal[3] = {0};
            normal[tile->face / 2] = (tile->face & 1) ? 1 : -1;
            quarter_turn(normal, s->axis, sign);
            for (int a = 0; a < 3; ++a) {
                if (normal[a]) {
                    tile->face = 2 * a + (normal[a] > 0);
                    break;
                }
            }
        }
    }
    s->settling = false;
    s->axis = -1;
    s->angle = 0.f;
}

void cube_turn(cube_state_t *s, int axis, int layer, int sign, bool animate)
{
    if (s->settling) finish_settle(s);
    s->held = false;
    s->axis = axis;
    s->layer = layer;
    s->settle_start = s->settle_time = s->angle = 0.f;
    s->settle_target = sign * QUARTER;
    s->settling = true;
    if (!animate) finish_settle(s);
}

static bool plane_point(vec3_t o, vec3_t d, int f, vec3_t *point, float *distance)
{
    const int a = f / 2;
    const float plane = (f & 1) ? STICKER_PLANE : -STICKER_PLANE;
    const float dir = get(d, a);
    if (fabsf(dir) < .0001f) return false;
    const float t = (plane - get(o, a)) / dir;
    if (!(t > 0.f)) return false;
    *point = (vec3_t){o.x + t * d.x, o.y + t * d.y, o.z + t * d.z};
    *distance = t;
    return true;
}

static int cell_index(float x)
{
    return x < -.5f * STEP ? -1 : x > .5f * STEP ? 1 : 0;
}

bool cube_drag_begin(cube_state_t *s, vec3_t o, vec3_t d)
{
    if (s->held) return false;
    int hit_face = -1;
    float nearest = FLT_MAX;
    vec3_t hit = {0};
    for (int f = 0; f < 6; ++f) {
        const int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
        if ((f & 1 ? 1.f : -1.f) * get(d, a) >= 0.f) continue;
        float t;
        vec3_t p;
        if (!plane_point(o, d, f, &p, &t) || t >= nearest ||
            fabsf(get(p, u)) > STICKER_PLANE || fabsf(get(p, v)) > STICKER_PLANE) continue;
        hit_face = f;
        hit = p;
        nearest = t;
    }
    if (hit_face < 0) return false;
    const int a = hit_face / 2, u = (a + 1) % 3, v = (a + 2) % 3;
    const float du = fabsf(get(hit, u) - STEP * cell_index(get(hit, u)));
    const float dv = fabsf(get(hit, v) - STEP * cell_index(get(hit, v)));
    const float cu = fmaxf(0, du - (TILE_HALF - TILE_RADIUS));
    const float cv = fmaxf(0, dv - (TILE_HALF - TILE_RADIUS));
    if (cu * cu + cv * cv > TILE_RADIUS * TILE_RADIUS) return false;
    if (s->settling) finish_settle(s);
    s->held = true;
    s->face = hit_face;
    s->anchor = hit;
    s->axis = -1;
    s->angle = 0.f;
    return true;
}

bool cube_drag_move(cube_state_t *s, vec3_t o, vec3_t d)
{
    if (!s->held) return false;
    vec3_t p;
    float t;
    if (!plane_point(o, d, s->face, &p, &t)) return false;
    if (s->axis < 0) {
        const int n = s->face / 2, u = (n + 1) % 3, v = (n + 2) % 3;
        const float du = fabsf(get(p, u) - get(s->anchor, u));
        const float dv = fabsf(get(p, v) - get(s->anchor, v));
        if (fmaxf(du, dv) < .085f) return false;
        s->tangent = du >= dv ? u : v;
        s->axis = du >= dv ? v : u;
        s->turn_sign = (s->face & 1 ? 1 : -1) * (du >= dv ? 1 : -1);
        s->layer = cell_index(get(s->anchor, s->axis));
    }
    const float displacement = get(p, s->tangent) - get(s->anchor, s->tangent);
    const float angle = fminf(QUARTER, fmaxf(-QUARTER, s->turn_sign * displacement / STEP));
    if (s->angle == angle) return false;
    s->angle = angle;
    return true;
}

bool cube_drag_end(cube_state_t *s)
{
    if (!s->held) return false;
    s->held = false;
    if (s->axis < 0) return false;
    s->settle_target = fabsf(s->angle) < .5f * QUARTER ? 0.f : copysignf(QUARTER, s->angle);
    s->settle_start = s->angle;
    s->settle_time = 0.f;
    s->settling = true;
    if (fabsf(s->angle - s->settle_target) < .001f) finish_settle(s);
    return true;
}

bool cube_tick(cube_state_t *s, float dt_seconds)
{
    if (!s->settling || !(dt_seconds > 0.f)) return false;
    s->settle_time += dt_seconds;
    if (s->settle_time >= SETTLE_SECONDS) {
        finish_settle(s);
    } else {
        const float t = 1.f - s->settle_time / SETTLE_SECONDS;
        s->angle = s->settle_target + (s->settle_start - s->settle_target) * t * t * t;
    }
    return true;
}

bool cube_cancel(cube_state_t *s)
{
    const bool changed = s->angle != 0.f;
    s->held = s->settling = false;
    s->axis = -1;
    s->angle = 0.f;
    return changed;
}

typedef struct {
    int axis;
    float c, sn;
} rotation_t;

static vec3_t apply(vec3_t p, rotation_t rot)
{
    return rot.axis < 0 ? p : rotated(p, rot.axis, rot.c, rot.sn);
}

typedef struct {
    const cube_state_t *cube;
    rotation_t turn;
    float radii[6][6];
} cube_build_t;

static const float arc[6] = {-1.f, -.41421356f, 0, 0, .41421356f, 1.f};

/* Round all twelve edges and the eight corners of each cubie. Adjacent
 * patches share the same boundary points, even during a middle-slice turn. */
static void cubie(mesh_t *m, const int cell[3], const cube_build_t *build, rotation_t rot)
{
    const float inset = BODY_HALF - STEP - BODY_RADIUS;
    int slice_axis = build->turn.axis;
    for (int f = 0; f < 6; ++f) {
        int a = f / 2, u = (a + 1) % 3, v = (a + 2) % 3;
        int sign = (f & 1) ? 1 : -1;
        bool exposed = cell[a] == sign || a == slice_axis;
        vec3_t grid[6][6];
        for (int i = 0; i < 6; ++i) {
            for (int j = 0; j < 6; ++j) {
                float k = build->radii[i][j];
                float p[3];
                p[a] = cell[a] * STEP + sign * (inset + k);
                p[u] = cell[u] * STEP + (i < 3 ? -inset : inset) + k * arc[i];
                p[v] = cell[v] * STEP + (j < 3 ? -inset : inset) + k * arc[j];
                grid[i][j] = apply(vec(p), rot);
            }
        }
        for (int i = 0; i < 5; ++i) {
            for (int j = 0; j < 5; ++j) {
                bool edge = (i != 2 && (cell[u] == (i < 2 ? -1 : 1) || u == slice_axis)) ||
                            (j != 2 && (cell[v] == (j < 2 ? -1 : 1) || v == slice_axis));
                if (!exposed && !edge) continue;
                vec3_t q[] = {grid[i][j], grid[i+1][j], grid[i+1][j+1], grid[i][j+1]};
                if (sign < 0) {
                    vec3_t tmp = q[1]; q[1] = q[3]; q[3] = tmp;
                }
                mesh_face(m, q, 4, exposed ? 0x222633 : 0x0e1018, MESH_GLOSS);
            }
        }
    }
}

/* Five arc segments per quadrant. A raised lip connects the face to the
 * plastic beneath it, so even the grazing silhouette has a continuous radius. */
static void tile(mesh_t *m, const cube_sticker_t *t, uint32_t rgb, rotation_t rot)
{
    static const float curve[6] = {0, .309017f, .587785f, .809017f, .951057f, 1.f};
    const int a = t->face / 2, u = (a + 1) % 3, v = (a + 2) % 3;
    const int sign = (t->face & 1) ? 1 : -1;
    vec3_t top[24], rim[24];
    for (int k = 0; k < 24; ++k) {
        int corner = k / 6, i = k % 6;
        float x = curve[5-i], y = curve[i];
        for (int j = 0; j < corner; ++j) {
            float tmp = x; x = -y; y = tmp;
        }
        float cx = STEP * t->cell[u] + (corner == 0 || corner == 3 ? 1 : -1) * (TILE_HALF - TILE_RADIUS);
        float cy = STEP * t->cell[v] + sign * (corner < 2 ? 1 : -1) * (TILE_HALF - TILE_RADIUS);
        float p[3];
        p[a] = sign * STICKER_PLANE;
        p[u] = cx + x * TILE_RADIUS;
        p[v] = cy + sign * y * TILE_RADIUS;
        top[k] = apply(vec(p), rot);
        p[a] = sign * (BODY_HALF - .013f);
        p[u] += x * .017f;
        p[v] += sign * y * .017f;
        rim[k] = apply(vec(p), rot);
    }
    mesh_face(m, top, 24, rgb, MESH_ENAMEL);
    for (int i = 0, j = 23; i < 24; j = i++) {
        vec3_t side[] = {rim[j], rim[i], top[i], top[j]};
        uint32_t edge = rgb - ((rgb & 0xf8f8f8u) >> 3);
        mesh_face(m, side, 4, edge, MESH_GLOSS | MESH_THIN_AA);
    }
}

/* Preserve face order. The second batch also builds all the sticker rims. */
static void build_cube_half(mesh_t *m, int half, void *context)
{
    const cube_build_t *build = context;
    const cube_state_t *s = build->cube;
    const rotation_t still = {.axis = -1}, turn = build->turn;
    bool open = turn.axis >= 0;
    enum { SPLIT = 19 };
    for (int i = half ? SPLIT : 0; i < (half ? 27 : SPLIT); ++i) {
        const int cell[3] = {i % 3 - 1, i / 3 % 3 - 1, i / 9 - 1};
        cubie(m, cell, build, open && cell[s->axis] == s->layer ? turn : still);
    }
    if (!half) return;
    vec3_t eye = mesh_eye(m);
    for (int i = 0; i < 54; ++i) {
        const cube_sticker_t *t = s->stickers + i;
        bool moving = open && t->cell[s->axis] == s->layer;
        if (!moving && (t->face & 1 ? 1.f : -1.f) * get(eye, t->face / 2) < STICKER_PLANE) continue;
        tile(m, t, colors[i / 9], moving ? turn : still);
    }
}

void cube_model(mesh_t *m, const cube_state_t *s)
{
    cube_build_t build = {.cube = s, .turn = {.axis = -1}};
    if (s->axis >= 0 && s->angle != 0.f)
        build.turn = (rotation_t){s->axis, cosf(s->angle), sinf(s->angle)};
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j)
            build.radii[i][j] = BODY_RADIUS / sqrtf(1.f + arc[i]*arc[i] + arc[j]*arc[j]);
    /* The render worker only reads shared palettes, even on the first turn. */
    for (int i = 0; i < 6; ++i) mesh_resolve_palette(m, colors[i], MESH_ENAMEL);
    mesh_run_halves(m, build_cube_half, &build);
}
