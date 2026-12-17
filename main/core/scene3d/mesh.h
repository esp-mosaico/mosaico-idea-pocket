// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "model.h"
#include <stddef.h>

enum { STAGE_X=0, STAGE_Y=48, STAGE_W=480, STAGE_H=332 };

#define SCENE_MIN_ZOOM .65f
#define SCENE_MAX_ZOOM 2.f
void *mesh_alloc(size_t bytes);
mesh_t *mesh_create(bool car);
void mesh_destroy(mesh_t *m);
void mesh_background(mesh_t *m, bool car);
void mesh_begin_view(mesh_t *m, bool car, float yaw, float pitch,
                     float zoom, float pan_x, float pan_y);
/* A clipped animation may replace the final opaque faces while keeping all
 * earlier geometry, camera and material data intact for rendering and picks. */
typedef struct { vec3_t o, x, y, z; } mesh_frame_t;
typedef void (*mesh_tail_fn)(mesh_t *, mesh_frame_t, uint32_t, const void *);
void mesh_save_prefix(mesh_t *m, mesh_frame_t frame, uint32_t color, mesh_tail_fn tail);
bool mesh_rebuild_tail(mesh_t *m, const void *state);
/* Disable the single-sample edge filter when resolving multiple jittered samples. */
void mesh_set_edge_aa(mesh_t *m, bool enable);
/* Set rotating 4x4 Bayer phase (0..15) for multi-sample still accumulation; -1 uses default phase 0. */
void mesh_set_dither_phase(mesh_t *m, int phase);
void mesh_ray(const mesh_t *m, int screen_x, int screen_y, vec3_t *origin, vec3_t *dir);
void mesh_draw(mesh_t *m, int x, int y, int w, int h, uint16_t *pixels, int stride);
bool mesh_overflowed(const mesh_t *m);
void mesh_bounds(const mesh_t *m, int rect[4]);
void mesh_restore_bg(const mesh_t *m, uint16_t *dst, const int old[4], const int box[4]);
car_part_t mesh_pick(const mesh_t *m, int x, int y);
void mesh_foot_shadows(mesh_t *m, const vec3_t feet[2], float floor);
void mesh_car_lighting(mesh_t *m, const car_pose_t *pose);
