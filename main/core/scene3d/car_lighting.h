// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "model.h"

typedef struct {
    float x, y, inv_radius_y, row_shear, row_radius_x;
    int16_t box[4];
    uint16_t x_step;
    uint8_t strength;
    uint16_t tint;
} car_light_spot_t;

typedef struct {
    car_light_spot_t spots[8];
    unsigned count;
} car_lighting_t;

void car_lighting_contacts(car_lighting_t *l, const mesh_cam_t *cam, const vec3_t feet[2], float floor);
void car_lighting_prepare(car_lighting_t *lighting, const car_pose_t *pose,
                          float sy, float cy, float sp, float cp,
                          float focal, float center_x, float center_y);

/* x/y are stage-local. out points to the first pixel of this tile.
 * Optional z buffer (same stride as out) skips pixels already occluded by opaque geometry. */
void car_lighting_draw(const car_lighting_t *lighting, int x, int y, int w,
                       int h, uint16_t *out, int stride);
void car_lighting_draw_z(const car_lighting_t *lighting, int x, int y, int w,
                         int h, uint16_t *out, const int32_t *z, int stride);

/* Returns stage-local inclusive bounds, or false for an unlit frame. */
bool car_lighting_bounds(const car_lighting_t *lighting, int rect[4]);
