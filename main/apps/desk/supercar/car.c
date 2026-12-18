// SPDX-License-Identifier: Apache-2.0
/* Original front-engined Aero GT berlinetta. Positive X is the nose.
 * The two axles reuse a wheel. Body panels, aperture trim and the frame-free
 * doors are baked in the latched position and transformed only as needed. */
#include "app_private.h"
#include "mp_assets.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { vec3_t point; uint16_t normal; uint8_t ao; } car_vertex_t;
typedef struct { float nx, ny, nz, distance; } face_plane_t;
enum { FLAT, COAT, GLAZING, HEADLIGHT, TAILLIGHT, COURTESY, INDICATOR, TAIL_CORE, LEATHER, METAL, SATIN };
typedef struct { uint32_t color; unsigned finish; } material_t;

#include "car_geometry.inc"

#define ELEMENTS(x) (sizeof(x) / sizeof((x)[0]))
#define HINGE_X .66f
#define HINGE_Z .865f
#define BELT_Y .212f
#define BELT_Z .754f

typedef struct { float x, y; } joint_t;
typedef struct {
    float c, s, glass_height;
    bool across_car;
    joint_t pivot, position;
    float scale, outset;
} hinge_t;
typedef struct { hinge_t blade, drive, follower; } spoiler_t;
typedef struct { uint32_t head, tail, courtesy, indicator, tail_core; } lighting_t;

typedef struct {
    vec3_t paint_normals[CAR_PAINT_NORMAL_COUNT];
    car_vertex_t vertices[CAR_VERTEX_COUNT];
    face_plane_t planes[CAR_PLANE_COUNT];
    uint16_t commands[CAR_COMMAND_COUNT];
} car_geom_t;

struct car_cache {
    const car_geom_t *geom;
    mesh_point_t proj[CAR_VERTEX_COUNT];
    uint16_t vgen[CAR_VERTEX_COUNT];
    uint8_t nu[CAR_PAINT_NORMAL_COUNT];
    uint8_t nv[CAR_PAINT_NORMAL_COUNT];
    uint8_t nshade[CAR_PAINT_NORMAL_COUNT];
    uint16_t ngen[CAR_PAINT_NORMAL_COUNT];
    uint16_t gen;
};

typedef struct {
    car_cache_t halves[2];
    car_geom_t geom;
} car_cache_bundle_t;

static inline int16_t car_rd_i16(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint16_t car_rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

enum { SHADE_FLAT = 0, SHADE_MATCAP = 1, SHADE_PAL = 2 };

typedef struct {
    const void *matcap;
    const uint16_t *palette;
    uint16_t flat_color;
    uint8_t shift;
    uint8_t tag_mat;
    uint8_t mode;
    unsigned flags;
    bool skip;
} resolved_mat_t;

car_cache_t *car_cache_create(void)
{
    car_cache_bundle_t *b = mesh_alloc(sizeof(*b));
    if (!b) return NULL;
    uint8_t *soa = (uint8_t *)mp_asset_alloc_psram(CAR_GEOM_RAW_LEN);
    if (!soa) {
        free(b);
        return NULL;
    }
    if (!mp_zlib_inflate(k_car_geom_z, sizeof(k_car_geom_z), soa, CAR_GEOM_RAW_LEN, CAR_GEOM_ADLER32)) {
        mp_asset_free(soa);
        free(b);
        return NULL;
    }
    const uint8_t *p = soa;
    const float inv_n = 1.0f / 32767.0f;
    const float inv_p = 1.0f / 10000.0f;
    for (unsigned i = 0; i < CAR_PAINT_NORMAL_COUNT; ++i, p += 6) {
        b->geom.paint_normals[i] = (vec3_t){
            car_rd_i16(p + 0) * inv_n,
            car_rd_i16(p + 2) * inv_n,
            car_rd_i16(p + 4) * inv_n,
        };
    }
    for (unsigned i = 0; i < CAR_VERTEX_COUNT; ++i, p += 6) {
        b->geom.vertices[i].point = (vec3_t){
            car_rd_i16(p + 0) * inv_p,
            car_rd_i16(p + 2) * inv_p,
            car_rd_i16(p + 4) * inv_p,
        };
    }
    for (unsigned i = 0; i < CAR_VERTEX_COUNT; ++i, p += 2) {
        b->geom.vertices[i].normal = car_rd_u16(p);
    }
    for (unsigned i = 0; i < CAR_VERTEX_COUNT; ++i, ++p) {
        b->geom.vertices[i].ao = *p;
    }
    for (unsigned i = 0; i < CAR_PLANE_COUNT; ++i, p += 6) {
        b->geom.planes[i].nx = car_rd_i16(p + 0) * inv_n;
        b->geom.planes[i].ny = car_rd_i16(p + 2) * inv_n;
        b->geom.planes[i].nz = car_rd_i16(p + 4) * inv_n;
    }
    for (unsigned i = 0; i < CAR_PLANE_COUNT; ++i, p += 2) {
        b->geom.planes[i].distance = car_rd_i16(p) * inv_p;
    }
    for (unsigned i = 0; i < CAR_COMMAND_COUNT; ++i, p += 2) {
        b->geom.commands[i] = car_rd_u16(p);
    }
    mp_asset_free(soa);
    b->halves[0].geom = &b->geom;
    b->halves[1].geom = &b->geom;
    return &b->halves[0];
}

static void cache_next_batch(car_cache_t *cc)
{
    if (++cc->gen == 0) {
        memset(cc->vgen, 0, sizeof(cc->vgen));
        memset(cc->ngen, 0, sizeof(cc->ngen));
        cc->gen = 1;
    }
}

static inline uint16_t pack565(uint32_t rgb)
{
    return (uint16_t)((((rgb >> 16) & 255u) >> 3) << 11 |
                      (((rgb >> 8) & 255u) >> 2) << 5 |
                      ((rgb & 255u) >> 3));
}

static uint32_t light_mix(uint32_t off, uint32_t on, float value)
{
    unsigned t = (unsigned)(fminf(1.f, fmaxf(0.f, value)) * 256.f + .5f), rgb = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned a = (off >> shift) & 255u, b = (on >> shift) & 255u;
        rgb |= ((a * (256 - t) + b * t + 128) >> 8) << shift;
    }
    return rgb;
}

static inline void cam_project(const mesh_cam_t *cam, vec3_t w, mesh_point_t *out)
{
    float z0 = -cam->sy * w.x + cam->cy * w.z;
    float cx = cam->cy * w.x + cam->sy * w.z;
    float cy = cam->cp * w.y - cam->sp * z0;
    float cz = cam->sp * w.y + cam->cp * z0;
    float inv_d = 1.f / (8.6f - cz);
    float sc = cam->focal * inv_d;
    out->x = cam->cx + cx * sc;
    out->y = cam->cy_scr - cy * sc;
    out->inv_depth = 134217728.f * inv_d;
}

static inline float box_l(float value, float center, float inv_hw)
{
    float t = 1.f - fabsf(value - center) * inv_hw;
    if (t < 0.f) t = 0.f;
    return t * t * (3.f - 2.f * t);
}

/* Compute camera-space MatCap (u, v) AND 1D studio shading intensity in one transform */
static inline void cam_normal_all(const mesh_cam_t *cam, vec3_t n, uint8_t *u, uint8_t *v, uint8_t *shade)
{
    float z0 = -cam->sy * n.x + cam->cy * n.z;
    float nx = cam->cy * n.x + cam->sy * n.z;
    float ny = cam->cp * n.y - cam->sp * z0;
    float nz = cam->sp * n.y + cam->cp * z0;

    float ux = nx, uy = ny;
    if (nz < 0.f) {
        float r2 = ux * ux + uy * uy;
        if (r2 > 1e-6f) {
            float inv = 0.99f / sqrtf(r2);
            ux *= inv; uy *= inv;
        }
        nz = 0.f;
    }
    int iu = (int)(ux * 124.95f + 128.f);
    int iv = (int)(128.f - uy * 124.95f);
    *u = (uint8_t)(iu < 0 ? 0 : iu > 255 ? 255 : iu);
    *v = (uint8_t)(iv < 0 ? 0 : iv > 255 ? 255 : iv);

    float key = -0.35f * nx + 0.78f * ny + 0.52f * nz;
    if (key < 0.f) key = 0.f;
    float fill = 0.48f * nx + 0.34f * ny + 0.81f * nz;
    if (fill < 0.f) fill = 0.f;
    float rx = 2.f * nz * nx, ry = 2.f * nz * ny;
    float sb1 = box_l(ry - 0.13f * rx, 0.52f, 4.0f);
    float sb2 = box_l(rx + 0.10f * ry, -0.70f, 5.8f);
    float rim = 1.f - nz;
    int lv = (int)(44.f + 88.f * key + 26.f * fill + 22.f * rim * rim + 72.f * sb1 + 36.f * sb2);
    *shade = (uint8_t)(lv < 0 ? 0 : lv > 255 ? 255 : lv);
}

static vec3_t apply_hinge(vec3_t p, const hinge_t *h)
{
    if (h->across_car) {
        float x = p.x - h->pivot.x, y = p.y - h->pivot.y;
        float k = h->scale ? h->scale : 1.f;
        return (vec3_t){h->position.x + k*(h->c*x - h->s*y), h->position.y + k*(h->s*x + h->c*y),
                       h->outset + k*p.z};
    }
    p.y = BELT_Y + (p.y - BELT_Y) * h->glass_height;
    float z = BELT_Z + (p.z - BELT_Z) * h->glass_height - HINGE_Z;
    float x = p.x - HINGE_X;
    return (vec3_t){HINGE_X + h->c * x + h->s * z, p.y, HINGE_Z - h->s * x + h->c * z};
}
static vec3_t hinge_eye(vec3_t eye, const hinge_t *h)
{
    if (h->across_car) {
        float x = eye.x - h->position.x, y = eye.y - h->position.y;
        float k = h->scale ? 1.f/h->scale : 1.f;
        return (vec3_t){h->pivot.x + k*(h->c*x + h->s*y), h->pivot.y + k*(-h->s*x + h->c*y),
                       (eye.z - h->outset)*k};
    }
    float x = eye.x - HINGE_X, z = eye.z - HINGE_Z;
    return (vec3_t){HINGE_X + h->c * x - h->s * z, BELT_Y + (eye.y - BELT_Y) / h->glass_height,
                    BELT_Z + (HINGE_Z + h->s * x + h->c * z - BELT_Z) / h->glass_height};
}
static vec3_t hinge_normal(vec3_t n, const hinge_t *h)
{
    if (h->across_car) return (vec3_t){h->c * n.x - h->s * n.y, h->s * n.x + h->c * n.y, n.z};
    if (h->glass_height != 1.f) {
        n.x *= h->glass_height;
        float inv = 1.f / sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        n.x *= inv; n.y *= inv; n.z *= inv;
    }
    return (vec3_t){h->c * n.x + h->s * n.z, n.y, -h->s * n.x + h->c * n.z};
}

static hinge_t pinned_motion(joint_t a0, joint_t b0, joint_t a, joint_t b)
{
    float x0 = b0.x - a0.x, y0 = b0.y - a0.y, x = b.x - a.x, y = b.y - a.y;
    float inv = 1.f / (x0 * x0 + y0 * y0);
    return (hinge_t){.c = (x0 * x + y0 * y) * inv, .s = (x0 * y - y0 * x) * inv,
                     .across_car = true, .pivot = a0, .position = a};
}

static spoiler_t spoiler_motion(float progress)
{
    const joint_t a = {-2.18f, .070f}, b = {-2.0983045f, .055f};
    const joint_t p0 = {-1.990f, .136f}, q0 = {-1.930f, .145f};
    float angle = 1.009575f * progress, c = cosf(angle), s = sinf(angle);
    float ax = p0.x - a.x, ay = p0.y - a.y;
    joint_t p = {a.x + c * ax - s * ay, a.y + s * ax + c * ay};
    float dx = b.x - p.x, dy = b.y - p.y, distance2 = dx * dx + dy * dy;
    float span2 = (q0.x - p0.x) * (q0.x - p0.x) + (q0.y - p0.y) * (q0.y - p0.y);
    float follower2 = (q0.x - b.x) * (q0.x - b.x) + (q0.y - b.y) * (q0.y - b.y);
    float along = (span2 - follower2 + distance2) / (2.f * distance2);
    float across = sqrtf(fmaxf(0.f, span2 / distance2 - along * along));
    joint_t q = {p.x + along * dx - across * dy, p.y + along * dy + across * dx};
    return (spoiler_t){.blade = pinned_motion(p0, q0, p, q),
                       .drive = {.c = c, .s = s, .across_car = true, .pivot = a, .position = a},
                       .follower = pinned_motion(b, q0, b, q)};
}

static void draw_part(mesh_t *m, car_cache_t *cc, const mesh_cam_t *cam,
                      const resolved_mat_t *rmats,
                      unsigned begin, unsigned end, float wheel_x, int side,
                      vec3_t eye, const hinge_t *hinge)
{
    if (hinge) eye = hinge_eye(eye, hinge);
    eye.x -= wheel_x;
    const uint16_t gen = cc->gen;
    const float fside = (float)side;
    const car_geom_t *geom = cc->geom;
    const uint16_t *commands = geom->commands;
    const face_plane_t *planes = geom->planes;
    const car_vertex_t *vertices = geom->vertices;
    const vec3_t *paint_normals = geom->paint_normals;

    for (unsigned offset = begin; offset < end; ) {
        unsigned command = commands[offset++];
        unsigned count = command & 15;
        unsigned mat_idx = command >> 4;
        const face_plane_t *plane = &planes[commands[offset + (side < 0)]];
        const uint16_t *indices = commands + offset + 2;
        offset += 2 + count;
        if (plane->nx * eye.x + plane->ny * eye.y + plane->nz * eye.z + plane->distance < -.002f) continue;

        const resolved_mat_t *rm = &rmats[mat_idx];
        if (rm->skip) continue;

        mesh_point_t points[8];
        uint8_t us[8], vs[8], aos[8], sh[8];
        const uint8_t mode = rm->mode;
        const bool is_glass = (rm->flags & MESH_TINTED_GLASS) != 0;

        for (unsigned i = 0; i < count; ++i) {
            uint16_t vi = indices[i];
            const car_vertex_t *v = &vertices[vi];
            unsigned dest = side > 0 ? i : count - 1 - i;

            if (cc->vgen[vi] != gen) {
                vec3_t p = hinge ? apply_hinge(v->point, hinge) : v->point;
                vec3_t world = {p.x + wheel_x, p.y, p.z * fside};
                cam_project(cam, world, &cc->proj[vi]);
                cc->vgen[vi] = gen;
            }
            points[dest] = cc->proj[vi];

            if (mode != SHADE_FLAT) {
                uint16_t ni = v->normal;
                if (cc->ngen[ni] != gen) {
                    vec3_t n = paint_normals[ni];
                    if (hinge) n = hinge_normal(n, hinge);
                    n.z *= fside;
                    cam_normal_all(cam, n, &cc->nu[ni], &cc->nv[ni], &cc->nshade[ni]);
                    cc->ngen[ni] = gen;
                }
                if (mode == SHADE_MATCAP) {
                    aos[dest] = v->ao;
                    us[dest] = cc->nu[ni];
                    if (is_glass) {
                        int v_bias = (int)cc->nv[ni] - (int)((v->point.y - .42f) * 58.f);
                        vs[dest] = (uint8_t)(v_bias < 0 ? 0 : v_bias > 255 ? 255 : v_bias);
                    } else {
                        vs[dest] = cc->nv[ni];
                    }
                } else {
                    /* Fold baked Vertex AO directly into 1D shade level -> zero per-pixel AO cost! */
                    sh[dest] = (uint8_t)((cc->nshade[ni] * (unsigned)v->ao + 128u) >> 8);
                }
            }
        }

        if (mode == SHADE_PAL) {
            mesh_car_face_pal(m, points, count, rm->palette, rm->flags, rm->tag_mat, sh);
        } else {
            mesh_car_face_fast(m, points, count, rm->flat_color, rm->matcap, rm->shift,
                               rm->flags, rm->tag_mat, us, vs, aos);
        }
    }
}

typedef struct {
    car_cache_t *cache;
    car_variant_t variant;
    mesh_cam_t cam;
    resolved_mat_t rmats[ELEMENTS(materials)];
    vec3_t camera;
    int nearest;
    car_pose_t pose;
    bool raised;
    float transform;
    spoiler_t spoiler;
} car_build_ctx_t;

static void build_side_body(mesh_t *m, car_cache_t *cc, const car_build_ctx_t *ctx, int side)
{
    vec3_t eye = {ctx->camera.x, ctx->camera.y, ctx->camera.z * (float)side};
    float open = fminf(1.f, fmaxf(0.f, ctx->pose.door[side < 0]));
    bool spider = ctx->variant == CAR_SPIDER;
    bool cabin_open = spider || (ctx->pose.door[0] > .001f || ctx->pose.door[1] > .001f);

    cache_next_batch(cc);
    mesh_pick_group(m, CAR_BODY);
    draw_part(m, cc, &ctx->cam, ctx->rmats, BODY_BEGIN, LAMP_BEGIN, 0, side, eye, NULL);

    if (spider) {
        draw_part(m, cc, &ctx->cam, ctx->rmats, SPIDER_BEGIN, TRACK_BEGIN, 0, side, eye, NULL);
    } else {
        draw_part(m, cc, &ctx->cam, ctx->rmats, ROOF_BEGIN, SPIDER_BEGIN, 0, side, eye, NULL);
        if (ctx->variant == CAR_TRACK)
            draw_part(m, cc, &ctx->cam, ctx->rmats, TRACK_BEGIN, TRACK_WING_BEGIN, 0, side, eye, NULL);
    }

    /* Keep the wells in the chassis coordinate system. A tap on an exposed
     * well closes its lid, even if the raised panel is edge-on. */
    bool hood = ctx->pose.hood > .001f, trunk = ctx->pose.trunk > .001f;
    mesh_pick_group(m, CAR_HOOD);
    if (hood) {
        draw_part(m, cc, &ctx->cam, ctx->rmats, ENGINE_BEGIN, HATCH_BEGIN, 0, side, eye, NULL);
    }
    mesh_pick_group(m, CAR_TRUNK);
    draw_part(m, cc, &ctx->cam, ctx->rmats, trunk ? CARGO_BEGIN : SHELF_BEGIN,
              trunk ? CAR_COMMAND_COUNT : CARGO_BEGIN, 0, side, eye, NULL);

    /* Closed doors occlude the cabin, except for the open Spider cockpit. */
    mesh_pick_group(m, side > 0 ? CAR_DOOR_NEAR : CAR_DOOR_FAR);
    if (open <= .001f) {
        draw_part(m, cc, &ctx->cam, ctx->rmats, DOOR_BEGIN,
                  spider ? WINDOW_BEGIN : cabin_open ? LINER_BEGIN : WINDOW_BACK_BEGIN, 0, side, eye, NULL);
        if (spider) draw_part(m, cc, &ctx->cam, ctx->rmats, LINER_BEGIN, JAMB_BEGIN, 0, side, eye, NULL);
    }

    mesh_pick_group(m, CAR_TRUNK);
    draw_part(m, cc, &ctx->cam, ctx->rmats, REAR_DECK_BEGIN, WING_WELL_BEGIN, 0, side, eye, NULL);
    mesh_pick_group(m, CAR_SPOILER);
    if (ctx->raised) draw_part(m, cc, &ctx->cam, ctx->rmats, WING_WELL_BEGIN, WING_BEGIN, 0, side, eye, NULL);
    else draw_part(m, cc, &ctx->cam, ctx->rmats, WING_BEGIN, WING_UNDER_BEGIN, 0, side, eye, NULL);

    mesh_pick_group(m, CAR_LAMP);
    draw_part(m, cc, &ctx->cam, ctx->rmats, LAMP_BEGIN, DOOR_BEGIN, 0, side, eye, NULL);

    mesh_pick_group(m, CAR_BODY);
    draw_part(m, cc, &ctx->cam, ctx->rmats, cabin_open ? JAMB_BEGIN : INTERIOR_BEGIN,
              side < 0 ? TIRE_BEGIN : DRIVER_BEGIN, 0, side, eye, NULL);

    if (open > .001f) {
        mesh_pick_group(m, side > 0 ? CAR_DOOR_NEAR : CAR_DOOR_FAR);
        hinge_t hinge = {.c = cosf(1.075f * open), .s = sinf(1.075f * open), .glass_height = 1.f};
        cache_next_batch(cc);
        draw_part(m, cc, &ctx->cam, ctx->rmats, DOOR_BEGIN, WINDOW_BEGIN, 0, side, eye, &hinge);
        draw_part(m, cc, &ctx->cam, ctx->rmats, LINER_BEGIN, JAMB_BEGIN, 0, side, eye, &hinge);
        if (!spider) {
            hinge.glass_height = 1.f - .80f * fminf(1.f, open * 2.5f);
            cache_next_batch(cc);
            draw_part(m, cc, &ctx->cam, ctx->rmats, WINDOW_BEGIN, LINER_BEGIN, 0, side, eye, &hinge);
        }
    }

    if (ctx->variant == CAR_TRACK) {
        const float angle = -.39f * ctx->pose.spoiler;
        hinge_t wing = {.c = cosf(angle), .s = sinf(angle), .across_car = true,
                        .pivot = {-2.13f, .526f}, .position = {-2.13f, .526f}};
        mesh_pick_group(m, CAR_SPOILER);
        cache_next_batch(cc);
        draw_part(m, cc, &ctx->cam, ctx->rmats, TRACK_WING_BEGIN, HOOD_BEGIN, 0, side, eye, &wing);
    } else if (ctx->raised) {
        mesh_pick_group(m, CAR_SPOILER);
        cache_next_batch(cc);
        draw_part(m, cc, &ctx->cam, ctx->rmats, WING_BEGIN, WING_ARM_BEGIN, 0, side, eye, &ctx->spoiler.blade);
        cache_next_batch(cc);
        draw_part(m, cc, &ctx->cam, ctx->rmats, WING_ARM_BEGIN, WING_FOLLOWER_BEGIN, 0, side, eye, &ctx->spoiler.drive);
        cache_next_batch(cc);
        draw_part(m, cc, &ctx->cam, ctx->rmats, WING_FOLLOWER_BEGIN, ROOF_BEGIN, 0, side, eye, &ctx->spoiler.follower);
    }

    mesh_pick_group(m, CAR_HOOD);
    float a = ctx->pose.hood * 1.19f;
    joint_t front = {1.065f, .17f};
    hinge_t bonnet = {.across_car = true, .pivot = front, .position = front, .c = cosf(a), .s = sinf(a)};
    cache_next_batch(cc);
    draw_part(m, cc, &ctx->cam, ctx->rmats, HOOD_BEGIN,
              ctx->variant == CAR_TRACK ? HOOD_INNER_BEGIN : HOOD_TRACK_BEGIN,
              0, side, eye, hood ? &bonnet : NULL);
    if (hood) draw_part(m, cc, &ctx->cam, ctx->rmats, HOOD_INNER_BEGIN, ENGINE_BEGIN, 0, side, eye, &bonnet);

    mesh_pick_group(m, CAR_TRUNK);
    float b = -ctx->pose.trunk * (spider ? 1.1f : 1.22f);
    joint_t rear = spider ? (joint_t){-.76f, .46f} : (joint_t){-.79f, .72f};
    hinge_t hatch = {.across_car = true, .pivot = rear, .position = rear, .c = cosf(b), .s = sinf(b)};
    cache_next_batch(cc);
    draw_part(m, cc, &ctx->cam, ctx->rmats, HATCH_BEGIN, HATCH_ROOF_BEGIN, 0, side, eye, trunk ? &hatch : NULL);
    draw_part(m, cc, &ctx->cam, ctx->rmats, spider ? HATCH_SPIDER_BEGIN : HATCH_ROOF_BEGIN,
              spider ? HATCH_TRIM_BEGIN : HATCH_SPIDER_BEGIN, 0, side, eye, trunk ? &hatch : NULL);
    if (trunk)
        draw_part(m, cc, &ctx->cam, ctx->rmats, spider ? SPIDER_TRIM_BEGIN : HATCH_TRIM_BEGIN,
                  spider ? SHELF_BEGIN : SPIDER_TRIM_BEGIN, 0, side, eye, &hatch);
}

static void build_side_wheels(mesh_t *m, car_cache_t *cc, const car_build_ctx_t *ctx, int side)
{
    vec3_t eye = {ctx->camera.x, ctx->camera.y, ctx->camera.z * (float)side};
    mesh_pick_group(m, CAR_BODY);
    unsigned wheel_end = eye.z < .94f ? WHEEL_BEGIN : REAR_DECK_BEGIN;
    cache_next_batch(cc);
    draw_part(m, cc, &ctx->cam, ctx->rmats, TIRE_BEGIN, wheel_end, -1.31f, side, eye, NULL);
    cache_next_batch(cc);
    draw_part(m, cc, &ctx->cam, ctx->rmats, TIRE_BEGIN, wheel_end,  1.29f, side, eye, NULL);
}

/* Each moving group keeps the original vertices, paint and lamp lenses.
 * Fold the bonnet into the breastplate and the tail toward the lower legs.
 * Retract the glazing first, then the metal skin and finally the tires. */
static hinge_t fold(joint_t from, joint_t to, float angle, float scale, float outset, float t)
{
    return (hinge_t){.across_car=true, .pivot=from, .c=cosf(angle*t), .s=sinf(angle*t),
        .position={from.x+(to.x-from.x)*t, from.y+(to.y-from.y)*t},
        .scale=1.f+(scale-1.f)*t, .outset=outset*t};
}

static void fold_side(mesh_t *m, car_cache_t *cc, const car_build_ctx_t *ctx, int side)
{
    vec3_t eye = {ctx->camera.x, ctx->camera.y, ctx->camera.z * side};
    bool spider = ctx->variant == CAR_SPIDER;
    float t = ctx->transform;
    float u = t*t*(3.f-2.f*t);
    float spread = sinf(3.14159265f*t);
    hinge_t nose = fold((joint_t){1.43f,0}, (joint_t){0,.475f}, -.66f, .316f, 0, u);
    hinge_t tail = fold((joint_t){-1.42f,0}, (joint_t){-.04f,-.63f}, 1.26f, .30f, 0, u);
    hinge_t door = fold((joint_t){0,0}, (joint_t){.055f,.06f}, 1.4f, .255f, .47f, u);
    door.outset += spread*.37f;
    hinge_t core = fold((joint_t){0,0}, (joint_t){-.10f,.227f}, .86f, .185f, 0, u);
    cache_next_batch(cc);
    draw_part(m,cc,&ctx->cam,ctx->rmats,BODY_BEGIN,NOSE_BEGIN,0,side,eye,&core);
    draw_part(m,cc,&ctx->cam,ctx->rmats,spider ? SPIDER_BEGIN : ROOF_BEGIN,
              spider ? TRACK_BEGIN : SPIDER_BEGIN,0,side,eye,&core);
    if (ctx->variant == CAR_TRACK)
        draw_part(m,cc,&ctx->cam,ctx->rmats,TRACK_BEGIN,TRACK_WING_BEGIN,0,side,eye,&core);
    cache_next_batch(cc);
    draw_part(m,cc,&ctx->cam,ctx->rmats,NOSE_BEGIN,TAIL_BEGIN,0,side,eye,&nose);
    draw_part(m,cc,&ctx->cam,ctx->rmats,FRONT_LIGHTS_BEGIN,DOOR_BEGIN,0,side,eye,&nose);
    draw_part(m,cc,&ctx->cam,ctx->rmats,HOOD_BEGIN,ctx->variant==CAR_TRACK ? HOOD_INNER_BEGIN : HOOD_TRACK_BEGIN,
              0,side,eye,&nose);
    cache_next_batch(cc);
    draw_part(m,cc,&ctx->cam,ctx->rmats,TAIL_BEGIN,FRONT_LIGHTS_BEGIN,0,side,eye,&tail);
    draw_part(m,cc,&ctx->cam,ctx->rmats,REAR_DECK_BEGIN,WING_WELL_BEGIN,0,side,eye,&tail);
    draw_part(m,cc,&ctx->cam,ctx->rmats,WING_BEGIN,WING_UNDER_BEGIN,0,side,eye,&tail);
    if (ctx->variant == CAR_TRACK)
        draw_part(m,cc,&ctx->cam,ctx->rmats,TRACK_WING_BEGIN,HOOD_BEGIN,0,side,eye,&tail);
    draw_part(m,cc,&ctx->cam,ctx->rmats,HATCH_BEGIN,spider ? HATCH_ROOF_BEGIN : HATCH_SPIDER_BEGIN,0,side,eye,&tail);
    if (spider) draw_part(m,cc,&ctx->cam,ctx->rmats,HATCH_SPIDER_BEGIN,HATCH_TRIM_BEGIN,0,side,eye,&tail);
    cache_next_batch(cc);
    draw_part(m,cc,&ctx->cam,ctx->rmats,DOOR_BEGIN,spider ? WINDOW_BEGIN : WINDOW_BACK_BEGIN,0,side,eye,&door);
    draw_part(m,cc,&ctx->cam,ctx->rmats,LINER_BEGIN,JAMB_BEGIN,0,side,eye,&door);
    for (int i=0; i<2; ++i) {
        float x = i ? 1.29f : -1.31f;
        float k = i ? .43f : .312f;
        joint_t dest = i ? (joint_t){.0f,.6f} : (joint_t){.04f,-.92f};
        hinge_t wheel = fold((joint_t){0,-.213f},dest,i ? -1.7f : 1.7f,k,(i?.73f:.404f)-.87f*k,u);
        wheel.position.x += x*(1.f-u);
        wheel.outset += .22f*spread;
        cache_next_batch(cc);
        draw_part(m,cc,&ctx->cam,ctx->rmats,TIRE_BEGIN,eye.z<0 ? WHEEL_BEGIN : REAR_DECK_BEGIN,
                  0,side,eye,&wheel);
    }
}

/* Balanced 50/50 split across both S31 cores:
 * Core 0 (half 0): near-side body, door, interior, lamps, wing
 * Core 1 (half 1): near-side full wheels (244 faces) + far-side body, door, interior & far tires */
static void build_car_half(mesh_t *m, int half, void *raw_ctx)
{
    const car_build_ctx_t *ctx = raw_ctx;
    car_cache_t *cc = &ctx->cache[half];
    if (ctx->transform > 0.f) {
        fold_side(m,cc,ctx,half ? -ctx->nearest : ctx->nearest);
    } else if (half == 0) {
        build_side_body(m, cc, ctx, ctx->nearest);
    } else {
        build_side_wheels(m, cc, ctx, ctx->nearest);
        build_side_body(m, cc, ctx, -ctx->nearest);
        build_side_wheels(m, cc, ctx, -ctx->nearest);
    }
}

void car_model(mesh_t *m, const void *state)
{
    const supercar_app_t *app = state;
    float t = app->car.transform;
    if (t >= ROBOT_WHEEL_TRANSFER) {
        float f = app->car.attention;
        float wide = app->car.motion.wide;
        if (f > 0.f || wide > 0.f) {
            /* Move in for dialogue, leaving the original orbit and zoom intact. */
            f = f*f*(3.f-2.f*f);
            const mp_scene_camera_t *view = &app->scene.camera;
            mesh_cam_t cam;
            mesh_camera(m,&cam);
            float zoom = view->zoom+(1.73f-view->zoom)*f;
            float pitch = view->pitch+(.12f-view->pitch)*f;
            float offset = 86.f*f;
            /* Keep the soles above the voice caption during limb gestures. */
            if (wide > 0.f) {
                wide = wide*wide*(3.f-2.f*wide);
                zoom += (.87f-zoom)*wide;
                pitch += (.12f-pitch)*wide;
                offset += (-23.f-offset)*wide;
            }
            mesh_begin_view(m,true,view->yaw,pitch,zoom,cam.cx-STAGE_W*.5f,cam.cy_scr-160.f+offset);
        }
        robot_model(m, &app->car);
        return;
    }
    const car_pose_t *pose = &app->car.pose;
    car_build_ctx_t ctx;
    ctx.cache = app->cache;
    ctx.variant = app->car.variant;
    ctx.transform = t / ROBOT_WHEEL_TRANSFER;
    mesh_car_lighting(m, pose);
    mesh_camera(m, &ctx.cam);

    lighting_t lighting = {
        light_mix(0x89A8AD, 0xF2FFFA, pose->lamp),
        light_mix(0x8A2A34, 0xFF4236, pose->lamp),
        light_mix(0x42413B, 0xFFDDA6, pose->welcome),
        pose->welcome > .002f ? light_mix(0x334147, 0xFFC054, pose->welcome) : 0,
        light_mix(0x923448, 0xFFA298, pose->lamp),
    };

    for (unsigned i = 0; i < ELEMENTS(materials); i++) {
        material_t mat = materials[i];
        if (mat.finish == COAT) {
            if (ctx.variant == CAR_SPIDER) mat.color = 0xf33824;
            if (ctx.variant == CAR_TRACK) mat.color = 0xffbd18;
        }
        resolved_mat_t *rm = &ctx.rmats[i];
        rm->matcap = NULL; rm->palette = NULL; rm->shift = 0; rm->skip = false;
        rm->mode = SHADE_FLAT;
        rm->tag_mat = (uint8_t)((i % 30u) + 1u);
        if (mat.finish == INDICATOR && !lighting.indicator) {
            rm->skip = true;
            continue;
        }
        if (mat.finish == COAT || mat.finish == GLAZING) {
            rm->flags = (mat.finish == COAT) ? MESH_CLEARCOAT : MESH_TINTED_GLASS;
            rm->matcap = mesh_resolve_matcap(m, mat.color, rm->flags, &rm->shift);
            if (rm->matcap) {
                rm->mode = SHADE_MATCAP;
                rm->flat_color = 0;
            } else {
                rm->flat_color = pack565(mat.color);
            }
        } else if (mat.finish == METAL || mat.finish == LEATHER || mat.finish == SATIN) {
            rm->flags = (mat.finish == METAL) ? (MESH_METAL | MESH_THIN_AA) : MESH_SATIN;
            rm->palette = mesh_resolve_palette(m, mat.color, rm->flags);
            if (rm->palette) {
                rm->mode = SHADE_PAL;
                rm->flat_color = 0;
            } else {
                rm->flat_color = pack565(mat.color);
            }
        } else {
            switch (mat.finish) {
            case HEADLIGHT: mat.color = lighting.head; rm->flags = MESH_UNLIT | MESH_THIN_AA; break;
            case TAILLIGHT: mat.color = lighting.tail; rm->flags = MESH_UNLIT | MESH_THIN_AA; break;
            case TAIL_CORE: mat.color = lighting.tail_core; rm->flags = MESH_UNLIT | MESH_THIN_AA; break;
            case COURTESY:  mat.color = lighting.courtesy; rm->flags = MESH_UNLIT; break;
            case INDICATOR: mat.color = lighting.indicator; rm->flags = MESH_UNLIT | MESH_THIN_AA; break;
            default: rm->flags = 0; break;
            }
            rm->flat_color = pack565(mat.color);
        }
    }

    ctx.camera = mesh_eye(m);
    ctx.nearest = ctx.camera.z >= 0.f ? 1 : -1;
    ctx.pose = *pose;
    float extension = fminf(1.f, fmaxf(0.f, pose->spoiler));
    ctx.raised = ctx.variant != CAR_TRACK && extension > .001f;
    if (ctx.raised) ctx.spoiler = spoiler_motion(extension);

    mesh_run_halves(m, build_car_half, &ctx);
    if (t > .2f) robot_model(m, &app->car);
    mesh_pick_group(m, CAR_BODY);
}
