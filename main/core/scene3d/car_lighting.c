// SPDX-License-Identifier: Apache-2.0
#include "car_lighting.h"
#include "mesh.h"
#include "mp_gfx.h"
#include "scene_dither.h"

#include <math.h>
#include <stddef.h>

enum { UNIT = 4096 };
static const float eye_distance = 8.6f;

typedef struct { float sy, cy, sp, cp, focal, center_x, center_y, floor_y; } camera_t;

static int min_int(int a, int b) { return a < b ? a : b; }
static int max_int(int a, int b) { return a > b ? a : b; }

/* Project a world-space floor ellipse through the same perspective transform
 * as mesh.c. In screen space its conic is another ellipse. Each scanline
 * can then be sampled with just one square root and integer pixel steps. */
static void add_pool(car_lighting_t *l, const camera_t *c, float x, float z,
                     float radius_x, float radius_z, float power, uint16_t color)
{
    int strength = (int)(power * 32.f + .5f);
    if (strength <= 0 || l->count == sizeof(l->spots) / sizeof(l->spots[0])) return;

    float floor_y = c->floor_y;
    float forward = -c->sy * x + c->cy * z;
    float lateral = c->cy * x + c->sy * z;
    float vertical = c->cp * floor_y - c->sp * forward;
    float depth = eye_distance - c->sp * floor_y - c->cp * forward;
    float scale = c->focal / depth;
    float px = lateral * scale, py = -vertical * scale;

    /* Differential of (pixel offset)/(1 + k dot unit_disc) at its center. */
    float kx = c->cp * c->sy * radius_x / depth;
    float kz = -c->cp * c->cy * radius_z / depth;
    float ux = scale * c->cy * radius_x - px * kx;
    float uz = scale * c->sy * radius_z - px * kz;
    float vx = -scale * c->sp * c->sy * radius_x - py * kx;
    float vz = scale * c->sp * c->cy * radius_z - py * kz;
    float d = 1.f - kx * kx - kz * kz;
    float ox = -(ux * kx + uz * kz) / d;
    float oy = -(vx * kx + vz * kz) / d;
    float xx = (ux * ux + uz * uz) / d + ox * ox;
    float yy = (vx * vx + vz * vz) / d + oy * oy;
    float xy = (ux * vx + uz * vz) / d + ox * oy;
    if (yy < .25f) return;
    float row_xx = xx - xy * xy / yy;
    if (row_xx < .25f) return;
    float px_center = c->center_x + px + ox;
    float py_center = c->center_y + py + oy;
    float rx = sqrtf(xx), ry = sqrtf(yy);
    int left = max_int(0, mp_ifloorf(px_center - rx));
    int right = min_int(STAGE_W - 1, mp_iceilf(px_center + rx));
    int top = max_int(0, mp_ifloorf(py_center - ry));
    int bottom = min_int(STAGE_H - 1, mp_iceilf(py_center + ry));
    if (left > right || top > bottom) return;

    float row_radius = sqrtf(row_xx);
    l->spots[l->count++] = (car_light_spot_t){
        .x = px_center, .y = py_center, .inv_radius_y = 1.f / ry,
        .row_shear = xy / yy, .row_radius_x = row_radius,
        .box = { left, top, right, bottom },
        .x_step = (uint16_t)(UNIT / row_radius + .5f),
        .strength = (uint8_t)min_int(32, strength), .tint = color,
    };
}

void car_lighting_prepare(car_lighting_t *l, const car_pose_t *pose,
                          float sy, float cy, float sp, float cp,
                          float focal, float center_x, float center_y)
{
    l->count = 0;
    camera_t camera = { sy, cy, sp, cp, focal, center_x, center_y, -.632f };
    for (int side = 0; side < 2; ++side) {
        float sign = side == 0 ? 1.f : -1.f;
        float door = pose->door[side];
        /* The two forward pools start below the bumper. The amber
         * indicator reflection stays directly under its own lamp. */
        add_pool(l, &camera, 2.58f, sign * .58f, .94f, .43f,
                 pose->lamp * .86f, 0xf7ff);
        add_pool(l, &camera, 2.12f, sign * .80f, .49f, .38f,
                 pose->welcome * .82f, 0xfdec);

        /* The open door carries its downlight out from the rocker. A
         * slimmer warm reflection remains close to the fixed sill. */
        float courtesy = fmaxf(door, pose->welcome * .69f);
        add_pool(l, &camera, -.12f, sign * (1.03f + .30f * door),
                 .81f, .36f + .13f * door, courtesy * .88f, 0xfeef);
        add_pool(l, &camera, -.05f, sign * 1.05f, .61f, .115f,
                 courtesy * .89f, 0xffb9);
    }
}

void car_lighting_contacts(car_lighting_t *l, const mesh_cam_t *cam, const vec3_t feet[2], float floor)
{
    camera_t c = {cam->sy, cam->cy, cam->sp, cam->cp, cam->focal, cam->cx, cam->cy_scr, floor};
    l->count = 0;
    add_pool(l, &c, (feet[0].x + feet[1].x) * .5f, (feet[0].z + feet[1].z) * .5f,
             1.22f, 1.22f, .38f, 0x0800);
    for (int i = 0; i < 2; ++i) {
        float weight = fmaxf(.1f, .89f - (feet[i].y - floor) * 3.6f);
        add_pool(l, &c, feet[i].x, feet[i].z, .49f, .48f, weight, 0);
    }
}

static void draw_pool(const car_light_spot_t *p, int x, int y, int w, int h,
                      uint16_t *out, const int32_t *z, int stride)
{
    int left = max_int(x, p->box[0]);
    int right = min_int(x + w - 1, p->box[2]);
    int top = max_int(y, p->box[1]);
    int bottom = min_int(y + h - 1, p->box[3]);
    if (left > right || top > bottom) return;

    /* Thresholds in screen coordinates keep the subtle RGB565 gradient
     * identical for a full frame, tiled updates and parallel band splits. */
    unsigned tr = p->tint >> 11, tg = (p->tint >> 5) & 63, tb = p->tint & 31;
    for (int row = top; row <= bottom; ++row) {
        float dy = row + .5f - p->y;
        float v = dy * p->inv_radius_y;
        float remaining = 1.f - v * v;
        if (remaining <= 0.f) continue;
        float middle = p->x + p->row_shear * dy;
        float radius = p->row_radius_x * sqrtf(remaining);
        int lo = max_int(left, mp_iceilf(middle - radius - .5f));
        int hi = min_int(right, mp_ifloorf(middle + radius - .5f));
        if (lo > hi) continue;

        int mid_col = mp_ifloorf(middle);
        int q = (lo - mid_col) * p->x_step +
                (int)lrintf((mid_col + .5f - middle) * p->x_step);
        int row_level = (int)(remaining * UNIT);
        int row_off = (row - y) * stride + (lo - x);
        uint16_t *pixel = out + row_off;
        const int32_t *zrow = z ? (z + row_off) : NULL;
        for (int col = lo; col <= hi; ++col, ++pixel, q += p->x_step) {
            if (zrow && *zrow++) continue;
            int level = row_level - (q * q >> 12);
            if (level <= 0) continue;
            level >>= 4;
            unsigned alpha = (level * level * p->strength + 1024) >> 11;
            if (!alpha) continue;
            unsigned weight = 1024 - alpha, src = *pixel;
            unsigned threshold = scene_noise_at(col + 37, row + 9) * 4 + 2;
            unsigned r = ((src >> 11) * weight + tr * alpha + threshold) >> 10;
            unsigned g = (((src >> 5) & 63) * weight + tg * alpha + threshold) >> 10;
            unsigned b = ((src & 31) * weight + tb * alpha + threshold) >> 10;
            *pixel = (uint16_t)(r << 11 | g << 5 | b);
        }
    }
}

void car_lighting_draw_z(const car_lighting_t *l, int x, int y, int w, int h,
                         uint16_t *out, const int32_t *z, int stride)
{
    for (unsigned i = 0; i < l->count; ++i) {
        draw_pool(&l->spots[i], x, y, w, h, out, z, stride);
    }
}

void car_lighting_draw(const car_lighting_t *l, int x, int y, int w, int h,
                       uint16_t *out, int stride)
{
    car_lighting_draw_z(l, x, y, w, h, out, NULL, stride);
}

bool car_lighting_bounds(const car_lighting_t *l, int rect[4])
{
    if (!l->count) return false;
    for (int k = 0; k < 4; ++k) rect[k] = l->spots[0].box[k];
    for (unsigned i = 1; i < l->count; ++i) {
        const int16_t *box = l->spots[i].box;
        rect[0] = min_int(rect[0], box[0]);
        rect[1] = min_int(rect[1], box[1]);
        rect[2] = max_int(rect[2], box[2]);
        rect[3] = max_int(rect[3], box[3]);
    }
    return true;
}
