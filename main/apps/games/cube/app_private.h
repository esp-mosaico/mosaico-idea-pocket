// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "scene3d/scene.h"
#include "cube.h"

typedef struct { int8_t axis, layer, sign; } cube_move_t;
typedef enum { CUBE_CHALLENGE, CUBE_ONE, CUBE_THREE, CUBE_FREE } cube_level_t;
typedef enum { CUBE_HOME, CUBE_READY, CUBE_RUNNING, CUBE_WON, CUBE_DEMO, CUBE_SHOWN } cube_phase_t;
typedef struct {
    cube_state_t cube;
    cube_move_t scramble[24], history[64];
    cube_level_t level;
    cube_phase_t phase;
    unsigned length, history_count, demo_left, demo_delay;
    uint32_t updated_ms, elapsed_ms, steps;
    bool assisted, record;
} cube_game_t;
typedef struct {
    mp_scene_t scene;
    cube_game_t game;
    uint32_t best_ms[3];
    uint32_t press_ms;
} cube_app_t;

void cube_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool cube_solved(const cube_state_t *cube);
