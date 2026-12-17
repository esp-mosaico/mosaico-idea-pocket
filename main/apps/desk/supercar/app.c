// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_theme.h"
#include "mp_mcp_tools.h"
#include <math.h>
#include <stdlib.h>

static void select_car(supercar_app_t *s, mp_ctx_t *ctx, car_variant_t variant)
{
    if (s->car.robot || s->car.variant != variant) mp_mcp_context_changed();
    s->portrait.valid = false;
    supercar_voice_reset(s, ctx);
    s->car = (car_state_t){.variant = variant, .lights = true, .pose.lamp = 1.f, .welcome_time = -1.f};
    s->pressed = s->pending = CAR_NONE;
    s->held = false;
    mp_scene_invalidate(&s->scene);
}

static void enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    supercar_app_t *s = state;
    s->cache = car_cache_create();
    if (s->cache) mp_scene_open(&s->scene, true);
    select_car(s, ctx, tab < CAR_VARIANTS ? (car_variant_t)tab : CAR_GT);
}

static void leave(mp_ctx_t *ctx, void *state)
{
    supercar_app_t *s = state;
    supercar_voice_reset(s, ctx);
    mp_scene_close(&s->scene);
    free(s->cache);
    s->cache = NULL;
}

static void checkpoint(void *dst, const void *src)
{
    const supercar_app_t *s = src;
    supercar_app_t *out = dst;
    out->scene.camera = s->scene.camera;
    out->car = s->car;
    out->car.attention = out->car.mouth = 0.f;
    out->car.voice = 0;
    out->car.motion = (orbit_motion_t){.stand = s->car.motion.stand};
}

static car_part_t pick(const mesh_t *mesh, int x, int y)
{
    x -= STAGE_X;
    y -= STAGE_Y;
    car_part_t part = mesh_pick(mesh, x, y);
    if (part != CAR_NONE) return part;
    static const int8_t offsets[][2] = {{0,6}, {0,-6}, {6,0}, {-6,0}, {5,5}, {-5,5}, {5,-5}, {-5,-5}};
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        part = mesh_pick(mesh, x + offsets[i][0], y + offsets[i][1]);
        if (part == CAR_LAMP || part == CAR_SPOILER) return part;
    }
    return CAR_NONE;
}

static void toggle(car_state_t *c, car_part_t part)
{
    c->welcome_time = -1.f;
    c->pose.welcome = 0.f;
    if (part == CAR_DOOR_NEAR || part == CAR_DOOR_FAR) {
        int side = part == CAR_DOOR_FAR;
        c->door_open[side] = !c->door_open[side];
    } else if (part == CAR_SPOILER) c->spoiler_up = !c->spoiler_up;
    else if (part == CAR_HOOD) c->hood_open = !c->hood_open;
    else if (part == CAR_TRUNK) c->trunk_open = !c->trunk_open;
    else c->lights = !c->lights;
}

/* Wait out the Shell double-tap window before starting a voice session.
 * Pending taps are transient and never survive app suspension or a pinch. */
static void single_tap(supercar_app_t *s, mp_ctx_t *ctx)
{
    car_part_t part = s->pending;
    s->pending = CAR_NONE;
    if (!s->car.robot) {
        toggle(&s->car, part);
    } else if (s->car.transform == 1.f) {
        supercar_greet(s, ctx);
    }
}

static void tap_model(supercar_app_t *s, mp_ctx_t *ctx, const mp_input_evt_t *ev)
{
    car_state_t *c = &s->car;
    if (s->pending && ev->now_ms - s->tap_ms <= MP_KEY_DBL_WINDOW_MS &&
        abs(ev->x - s->tap_x) < 40 && abs(ev->y - s->tap_y) < 40) {
        s->pending = CAR_NONE;
        supercar_set_robot(s, ctx, !c->robot);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    } else {
        if (s->pending && !c->robot) single_tap(s, ctx);
        s->pending = s->pressed;
        s->tap_x = ev->x;
        s->tap_y = ev->y;
        s->tap_ms = ev->now_ms;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    supercar_app_t *s = state;
    mp_scene_t *v = &s->scene;
    car_state_t *c = &s->car;
    mp_scene_action_t action = mp_scene_input(v, ctx, ev);
    if (ev->type == MP_INP_DOWN && action != SCENE_DOWN) s->pending = CAR_NONE;
    /* If the first contact missed a walking robot, the second half of a
     * double-tap must never turn into an accidental voice request. */
    if (ev->type == MP_INP_DOUBLE_TAP && c->robot) s->pending = CAR_NONE;
    switch (action) {
    case SCENE_FIRST:
    case SCENE_SECOND:
    case SCENE_THIRD: {
        car_variant_t variant = (car_variant_t)(action - SCENE_FIRST);
        if (variant != c->variant || c->robot) select_car(s, ctx, variant);
        break;
    }
    case SCENE_DOWN:
        s->pressed = pick(v->mesh, ev->x, ev->y);
        if (!s->pressed) s->pending = CAR_NONE;
        s->held = false;
        break;
    case SCENE_MOVE:
        if (v->moved) s->pending = CAR_NONE;
        mp_scene_orbit(v, ev->x, ev->y);
        break;
    case SCENE_HOLD:
        if (s->pressed != CAR_NONE) {
            s->held = true;
            s->pending = CAR_NONE;
            if (c->robot || c->transform > 0.f) break;
            c->welcome_time = 0.f;
            c->welcome_open = !(c->door_open[0] && c->door_open[1]);
            if (c->welcome_open) c->lights = true;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        break;
    case SCENE_UP:
        mp_scene_orbit(v, ev->x, ev->y);
        if (!v->moved && !s->held && s->pressed != CAR_NONE) {
            if (c->transform == (c->robot ? 1.f : 0.f)) tap_model(s, ctx, ev);
        }
        s->pressed = CAR_NONE;
        break;
    case SCENE_CANCEL:
        s->pending = s->pressed = CAR_NONE;
        s->held = false;
        break;
    default: break;
    }
}

static float approach(float value, bool on, float step)
{
    return on ? fminf(1.f, value + step) : fmaxf(0.f, value - step);
}
static float ease(float t) { return t * t * (3.f - 2.f * t); }
static float flash(float t, float center)
{
    return ease(fmaxf(0.f, 1.f - fabsf(t - center) / .14f));
}
static bool move_panel(float *travel, float *pose, bool open, float dt)
{
    float t = approach(*travel, open, dt / .78f);
    if (t == *travel) return false;
    *travel = t;
    *pose = ease(t);
    return true;
}

static void tick(mp_ctx_t *ctx, void *state, uint32_t ms)
{
    supercar_app_t *s = state;
    car_state_t *g = &s->car;
    float dt = ms * .001f;
    bool changed = false;
    if (s->pending && !s->scene.dragging) {
        int32_t age = (int32_t)(ctx->now_ms - s->tap_ms);
        if (age > 800) s->pending = CAR_NONE;
        else if (age > (int32_t)MP_KEY_DBL_WINDOW_MS) single_tap(s, ctx);
    }
    if (g->welcome_time >= 0.f) {
        g->welcome_time += dt;
        float t = g->welcome_time;
        g->pose.welcome = flash(t, .14f) + flash(t, .49f);
        if (t >= .17f) g->door_open[0] = g->welcome_open;
        if (t >= .38f) g->door_open[1] = g->welcome_open;
        if (t >= .64f) g->welcome_time = -1.f;
        changed = true;
    }
    changed |= move_panel(&g->door_travel[0], &g->pose.door[0], g->door_open[0], dt);
    changed |= move_panel(&g->door_travel[1], &g->pose.door[1], g->door_open[1], dt);
    changed |= move_panel(&g->spoiler_travel, &g->pose.spoiler, g->spoiler_up, dt);
    changed |= move_panel(&g->hood_travel, &g->pose.hood, g->hood_open, dt);
    changed |= move_panel(&g->trunk_travel, &g->pose.trunk, g->trunk_open, dt);
    float light = approach(g->pose.lamp, g->lights, dt / .24f);
    if (light != g->pose.lamp) { g->pose.lamp = light; changed = true; }
    if (g->robot || g->transform > 0.f) {
        /* Latch moving panels before the chassis folds. */
        if (!g->hood_travel && !g->trunk_travel && !g->spoiler_travel &&
            !g->door_travel[0] && !g->door_travel[1]) {
            if (g->transform == 1.f && g->robot) {
                supercar_voice_tick(s, ctx, dt);
                orbit_motion_tick(&g->motion, dt);
                if (!g->attention && !g->motion.facing && !s->scene.dragging && !s->scene.pinching && !s->pending) {
                    /* Keep the initial acceleration outside the repeating cycle. */
                    g->walk += dt;
                    if (g->walk >= 13.44f) g->walk -= 6.72f;
                }
            } else {
                g->transform = approach(g->transform, g->robot, dt / 1.7f);
            }
            changed = true;
        }
    }
    if (changed) mp_scene_invalidate(&s->scene);
    mp_scene_tick(&s->scene, ms);
}

const mp_app_desc_t mp_app_supercar = {
    MP_INFO_SUPERCAR,
    .flags = MP_APP_FLAG_PINCH,
    .state_size = sizeof(supercar_app_t),
    .on_enter = enter, .on_exit = leave, .on_input = input, .on_tick = tick, .on_render = supercar_render,
    .on_mcp_cmd = supercar_action,
    .save_session = checkpoint, .restore_session = checkpoint,
};
