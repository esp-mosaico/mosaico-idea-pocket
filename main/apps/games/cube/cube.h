// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "scene3d/model.h"

typedef struct {
    int8_t cell[3];
    uint8_t face;
} cube_sticker_t;

typedef struct {
    cube_sticker_t stickers[54];
    vec3_t anchor;
    int face, tangent, axis, layer, turn_sign;
    float angle, settle_start, settle_target, settle_time;
    bool held, settling;
} cube_state_t;

void cube_reset(cube_state_t *s);
void cube_turn(cube_state_t *s, int axis, int layer, int sign, bool animate);
void cube_model(mesh_t *m, const cube_state_t *s);

/* Rays use model coordinates. A new drag must start on a visible sticker. */
bool cube_drag_begin(cube_state_t *s, vec3_t origin, vec3_t direction);
/* move, end, tick and cancel return whether the view needs updating. */
bool cube_drag_move(cube_state_t *s, vec3_t origin, vec3_t direction);
bool cube_drag_end(cube_state_t *s);
bool cube_tick(cube_state_t *s, float dt_seconds);
bool cube_cancel(cube_state_t *s);
