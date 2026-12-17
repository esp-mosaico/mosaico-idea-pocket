// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_store.h"
#include <string.h>

_Static_assert(sizeof(((cube_app_t *)0)->best_ms) <= MP_APP_DATA_BYTES, "Cube records must fit the app store");

static void enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)tab;
    cube_app_t *s = state;
    cube_reset(&s->game.cube);
    mp_app_read(ctx, MP_ID_CUBE, s->best_ms, sizeof(s->best_ms));
    mp_scene_open(&s->scene, false);
}

static void leave(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    cube_app_t *s = state;
    mp_scene_close(&s->scene);
}

static void checkpoint(void *dst, const void *src)
{
    const cube_app_t *s = src;
    cube_app_t *out = dst;
    out->game = s->game;
    if (out->game.cube.held) cube_cancel(&out->game.cube);
    out->game.updated_ms = 0; /* The foreground clock starts afresh on re-entry. */
    out->scene.camera = s->scene.camera;
}

/* Sticker identity encodes colour. Accept all whole-cube orientations, including
 * solutions reached with middle-slice moves that displaced the centres. */
bool cube_solved(const cube_state_t *cube)
{
    for (int i = 0; i < 54; ++i)
        if (cube->stickers[i].face != cube->stickers[i / 9 * 9].face) return false;
    return true;
}

static void replay(cube_game_t *g, bool demo)
{
    cube_reset(&g->cube);
    for (unsigned i = 0; i < g->length; ++i) {
        cube_move_t t = g->scramble[i];
        cube_turn(&g->cube, t.axis, t.layer, t.sign, false);
    }
    g->phase = demo ? CUBE_DEMO : CUBE_READY;
    g->steps = g->elapsed_ms = g->history_count = 0;
    g->assisted = g->record = false;
    g->demo_left = g->length;
    g->demo_delay = 420;
}

static void scramble(cube_game_t *g, cube_level_t level, uint32_t seed)
{
    g->level = level;
    g->length = level == CUBE_ONE ? 1 : level == CUBE_THREE ? 3 : 24;
    do {
        int last = -1;
        for (unsigned i = 0; i < g->length; ++i) {
            seed = seed * 1664525u + 1013904223u;
            int axis = last < 0 ? (int)((seed >> 16) % 3) : (last + 1 + (int)(seed >> 31)) % 3;
            int layer = level != CUBE_CHALLENGE || (seed & 0x1000) ? 1 : -1;
            g->scramble[i] = (cube_move_t){axis, layer, seed & 0x10000 ? 1 : -1};
            last = axis;
        }
        replay(g, false);
    } while (cube_solved(&g->cube));
}

static void advance_clock(cube_game_t *g, uint32_t active_ms)
{
    g->elapsed_ms += active_ms - g->updated_ms;
    g->updated_ms = active_ms;
}

static void score(cube_app_t *s, mp_ctx_t *ctx, uint32_t now)
{
    cube_game_t *g = &s->game;
    /* Score the snapped result at release, without charging for settle animation. */
    cube_state_t result = g->cube;
    cube_tick(&result, 1.f);
    advance_clock(g, now);
    if (!cube_solved(&result)) return;
    g->phase = CUBE_WON;
    if (g->level != CUBE_FREE && !g->assisted && g->elapsed_ms) {
        uint32_t *best = &s->best_ms[g->level];
        if (!*best || g->elapsed_ms < *best) {
            *best = g->elapsed_ms;
            g->record = true;
            mp_app_save(ctx, MP_ID_CUBE, s->best_ms, sizeof(s->best_ms));
        }
    }
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
}

static void finish_drag(cube_app_t *s, mp_ctx_t *ctx, uint32_t now)
{
    cube_game_t *g = &s->game;
    cube_state_t *c = &g->cube;
    cube_move_t turn = {c->axis, c->layer, c->angle > 0 ? 1 : -1};
    if (!cube_drag_end(c) || c->settle_target == 0.f) return;
    if (g->phase == CUBE_HOME || g->phase == CUBE_WON) {
        g->level = CUBE_FREE;
        g->history_count = g->steps = 0;
        g->assisted = g->record = false;
    }
    if (g->phase != CUBE_RUNNING) {
        g->elapsed_ms = 0;
        g->updated_ms = s->press_ms;
        g->phase = CUBE_RUNNING;
    }
    if (g->history_count == sizeof(g->history) / sizeof(g->history[0])) {
        --g->history_count;
        memmove(g->history, g->history + 1, g->history_count * sizeof(g->history[0]));
    }
    g->history[g->history_count++] = turn;
    ++g->steps;
    score(s, ctx, now);
    if (g->phase != CUBE_WON && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void button(cube_app_t *s, mp_ctx_t *ctx, int index, uint32_t now, uint32_t seed)
{
    cube_game_t *g = &s->game;
    if (g->phase == CUBE_HOME || g->phase == CUBE_WON) {
        scramble(g, (cube_level_t)index, seed);
    } else if (index == 2) {
        *g = (cube_game_t){0};
        cube_reset(&g->cube);
    } else if (index == 0) {
        if (g->level == CUBE_FREE) scramble(g, CUBE_CHALLENGE, seed);
        else replay(g, false);
    } else if (g->level == CUBE_ONE || g->level == CUBE_THREE) {
        /* Practice uses only the three faces visible in the initial view. */
        mp_scene_reset_view(&s->scene);
        replay(g, true);
    } else if (g->history_count) {
        cube_move_t t = g->history[--g->history_count];
        cube_turn(&g->cube, t.axis, t.layer, -t.sign, true);
        g->assisted = true;
        ++g->steps;
        score(s, ctx, now);
    }
    mp_scene_invalidate(&s->scene);
}

static void input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    cube_app_t *s = state;
    mp_scene_t *v = &s->scene;
    cube_state_t *c = &s->game.cube;
    mp_scene_action_t action = mp_scene_input(v, ctx, ev);
    /* Use the actual touch timestamp between ticks, including on a one-move solve. */
    uint32_t active_ms = ctx->foreground_ms + (ev->now_ms - ctx->now_ms);
    vec3_t origin, ray;
    switch (action) {
    case SCENE_DOWN:
        if (s->game.phase == CUBE_DEMO || s->game.phase == CUBE_SHOWN) break;
        mesh_ray(v->mesh, ev->x, ev->y, &origin, &ray);
        if (cube_drag_begin(c, origin, ray)) {
            s->press_ms = active_ms;
            mp_scene_invalidate(v);
        }
        break;
    case SCENE_MOVE:
    case SCENE_UP:
        if (c->held) {
            mesh_ray(v->mesh, ev->x, ev->y, &origin, &ray);
            if (cube_drag_move(c, origin, ray)) mp_scene_invalidate(v);
            if (action == SCENE_UP) finish_drag(s, ctx, active_ms);
        } else mp_scene_orbit(v, ev->x, ev->y);
        break;
    case SCENE_CANCEL:
        if (c->held && cube_cancel(c)) mp_scene_invalidate(v);
        break;
    case SCENE_FIRST:
    case SCENE_SECOND:
    case SCENE_THIRD:
        button(s, ctx, action - SCENE_FIRST, active_ms, ev->now_ms);
        break;
    default: break;
    }
}

static void tick(mp_ctx_t *ctx, void *state, uint32_t ms)
{
    cube_app_t *s = state;
    cube_game_t *g = &s->game;
    if (g->phase == CUBE_RUNNING) advance_clock(g, ctx->foreground_ms);
    if (g->phase == CUBE_DEMO && !g->cube.settling) {
        if (!g->demo_left) g->phase = CUBE_SHOWN;
        else if (ms < g->demo_delay) g->demo_delay -= ms;
        else {
            cube_move_t t = g->scramble[--g->demo_left];
            cube_turn(&g->cube, t.axis, t.layer, -t.sign, true);
            g->demo_delay = 380;
        }
    }
    if (cube_tick(&g->cube, ms * (g->phase == CUBE_DEMO ? .00020f : .001f)))
        mp_scene_invalidate(&s->scene);
    mp_scene_tick(&s->scene, ms);
}

const mp_app_desc_t mp_app_cube = {
    MP_INFO_CUBE,
    .flags = MP_APP_FLAG_PINCH | MP_APP_FLAG_NO_EDGE_BACK | MP_APP_FLAG_GAME_PAUSE_ON_ALERT,
    .state_size = sizeof(cube_app_t),
    .on_enter = enter, .on_exit = leave, .on_input = input, .on_tick = tick, .on_render = cube_render,
    .save_session = checkpoint, .restore_session = checkpoint,
};
