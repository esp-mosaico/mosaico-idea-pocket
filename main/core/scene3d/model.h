// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct { float x, y, z; } vec3_t;
typedef struct mesh mesh_t;
enum {
    MESH_TWOSIDED     = 1,
    MESH_UNLIT        = 2,
    MESH_GLOSS        = 4,
    MESH_ENAMEL       = 8,
    MESH_CLEARCOAT    = 16,
    MESH_TINTED_GLASS = 32,
    MESH_METAL        = 64,
    MESH_SATIN        = 128,
    MESH_THIN_AA      = 256
};
/* Convex planar faces, 3..24 vertices. Outward winding is counterclockwise. */
void mesh_face(mesh_t *mesh, const vec3_t *vertices, int count, uint32_t rgb, unsigned flags);
/* Convex car panels can interpolate 2D camera-space normal MatCap (u, v) + vertex AO. */
vec3_t mesh_eye(const mesh_t *mesh);
typedef struct { float x, y, inv_depth; } mesh_point_t;
typedef struct { float cy, sy, cp, sp, focal, cx, cy_scr; } mesh_cam_t;
void mesh_camera(const mesh_t *mesh, mesh_cam_t *out);
const void *mesh_resolve_matcap(mesh_t *mesh, uint32_t rgb, unsigned flags, uint8_t *out_shift);
const uint16_t *mesh_resolve_palette(mesh_t *mesh, uint32_t rgb, unsigned flags);
void mesh_car_face_fast(mesh_t *mesh, const mesh_point_t *pts, unsigned count,
                        uint16_t flat_color, const void *matcap, uint8_t matcap_shift,
                        unsigned flags, uint8_t mat_id,
                        const uint8_t *u, const uint8_t *v, const uint8_t *ao);
void mesh_car_face_pal(mesh_t *mesh, const mesh_point_t *pts, unsigned count,
                       const uint16_t *palette, unsigned flags, uint8_t mat_id,
                       const uint8_t *shade);
typedef void (*mesh_half_fn_t)(mesh_t *mesh, int half, void *ctx);
void mesh_run_halves(mesh_t *mesh, mesh_half_fn_t fn, void *ctx);
typedef enum { CAR_NONE, CAR_BODY, CAR_DOOR_NEAR, CAR_DOOR_FAR, CAR_LAMP, CAR_SPOILER, CAR_HOOD, CAR_TRUNK } car_part_t;
typedef struct {
    float door[2]; /* +Z and -Z hinges, 0 closed through 1 open. */
    float lamp, welcome, spoiler, hood, trunk;
} car_pose_t;
void mesh_pick_group(mesh_t *mesh, car_part_t part);
