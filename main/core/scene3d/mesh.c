// SPDX-License-Identifier: Apache-2.0
#include "mesh.h"
#include "mp_gfx.h"
#include "scene_dither.h"
#include "car_lighting.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#endif

enum {
    BIN_HEIGHT = 6,
    STRIP = BIN_HEIGHT + 2, /* 8 rows (~54 KiB strip_t, fits ESP32-S31 64 KiB L1 D-cache) */
    BIN_COUNT = (STAGE_H + BIN_HEIGHT - 1) / BIN_HEIGHT,
    EDGE_WORDS = (STAGE_W + 31) / 32,
    SUB_BASE = 1600,
    FACE_LIMIT = 3200,
    GLASS_LIMIT = 256,
    BIN_REF_LIMIT = 24576,
    PALETTE_LIMIT = 20,
    SHADOW_W = 128,
    SHADOW_H = 64,
    FP = 65536,
    HALO_X = 2
};

typedef mesh_point_t point_t;

enum { MODE_FLAT = 0, MODE_PAL = 1, MODE_MATCAP = 2 };

/* Exactly 64 bytes (1 PSRAM cache line!) on both RV32 and x86_64! */
typedef struct {
    float x[4], y[4];           /* 32 B */
    float dzdx, dzdy, zbase;    /* 12 B */
    uint8_t u[4], v[4];         /*  8 B */
    int16_t ymin, ymax;         /*  4 B */
    uint8_t xmin2, xmax2;       /*  2 B: coarse x/2 bounds [xmin2*2 .. xmax2*2] */
    uint16_t color;             /*  2 B: flat RGB565 OR packed 4x4-bit AO for MODE_MATCAP */
    uint8_t tex_id;             /*  1 B: 0=flat, 1=paint64, 2=glass64, 3..22=palettes[id-3] */
    uint8_t meta;               /*  1 B: count:3 | smode:2 | transparent:1 | thin_aa:1 | has_ao:1 */
    uint8_t tag;                /*  1 B */
    uint8_t part;               /*  1 B */
} face_t;

_Static_assert(sizeof(face_t) == 64, "face_t must fit in one 64-byte cache line");

#define FACE_COUNT(f)  ((int)((f)->meta & 7u))
#define FACE_SMODE(f)  (((f)->meta >> 3) & 3u)
#define FACE_TRANS(f)  (((f)->meta & 32u) != 0)
#define FACE_THIN(f)   (((f)->meta & 64u) != 0)
#define FACE_HAS_AO(f) (((f)->meta & 128u) != 0)

enum { MAX_SLIVERS = 512 };

typedef struct {
    int32_t depth;
    uint16_t r_loc;             /* (rslot << 9) | loc */
    uint8_t wl;                 /* (slope_l << 5) | phase_l */
    uint8_t wr;                 /* (slope_r << 5) | phase_r */
} sliver_t;

/* Reuse the two AA overlap rows by swapping their coverage tables. Each
 * edge mask selects the initialized elements in its table. */
typedef struct {
    uint16_t e_ct[STAGE_W], h_bot_ct[STAGE_W], h_top_ct[STAGE_W];
} coverage_row_t;

/* Both strips are owned by the foreground scene and live in PSRAM. */
typedef struct {
    int32_t z[STRIP * STAGE_W];
    uint16_t color[STRIP * STAGE_W];
    coverage_row_t coverage[STRIP];
    coverage_row_t *ct[STRIP];
    sliver_t slivers[MAX_SLIVERS];
    uint8_t tag[STRIP * STAGE_W];
    uint32_t edges[STRIP][EDGE_WORDS];
    uint32_t h_bot_edge[STRIP][EDGE_WORDS];
    uint32_t h_top_edge[STRIP][EDGE_WORDS];
    uint16_t sliver_count;
} strip_t;

typedef struct {
    uint32_t key;
    uint16_t levels[256];
} pal_entry_t;

struct mesh {
    face_t *faces;
    int face_base, face_cap;
    strip_t *strip;
    uint16_t *bg;
    int count, sub_count;
    int face_bounds[4];
    bool overflow, car, edge_aa, bins_ready;
    int dither_phase;
    uint16_t *bin_faces;
    uint16_t bin_offset[BIN_COUNT + 1];
    uint16_t bin_opaque_end[BIN_COUNT];
    uint16_t bin_count[BIN_COUNT];
    uint32_t bin_work[BIN_COUNT];
    uint16_t f_bins[FACE_LIMIT]; /* packed (b0 | (b1 << 6) | (trans << 12)) for ultra-fast binning! */
    uint16_t glass_idx[GLASS_LIMIT];
    float glass_depth[GLASS_LIMIT];
    unsigned glass_count;
    uint32_t paint_key, glass_key;
    uint32_t *paint_matcap, *glass_matcap;
    uint8_t *glass_alpha;
    pal_entry_t *palettes;
    unsigned palette_count;
    uint8_t *shadow_map;
    int shadow_bounds[4];
    car_lighting_t illumination;
    car_part_t pick_group;
    float cy, sy, cp, sp, focal, center_x, center_y;
    float cube_shadow_x, cube_shadow_y, cube_shadow_zoom;
    int cube_shadow_bounds[4];
    struct {
        mesh_tail_fn draw;
        mesh_frame_t frame;
        uint32_t color;
        int count, bounds[4];
        uint16_t bin_count[BIN_COUNT];
        uint32_t bin_work[BIN_COUNT];
    } prefix;
#ifdef ESP_PLATFORM
    strip_t *second_strip;
    struct mesh *sub_mesh;
    SemaphoreHandle_t done;
    TaskHandle_t worker;
    bool worker_checked;
    int job_kind;
    struct { int x, y, w, h, stride; uint16_t *pixels; } band;
    struct { mesh_half_fn_t fn; void *ctx; } half_job;
#endif
};

const uint8_t mp_scene_noise[64 * 64] = {
#include "blue_noise.inc"
};

static inline unsigned ctz32(uint32_t x)
{
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctz(x);
#else
    static const uint8_t lut[32] = {
         0,  1, 28,  2, 29, 14, 24,  3, 30, 22, 20, 15, 25, 17,  4,  8,
        31, 27, 13, 23, 21, 19, 16,  7, 26, 12, 18,  6, 11,  5, 10,  9
    };
    return lut[((uint32_t)(x & (0u - x)) * 0x077CB531u) >> 27];
#endif
}

#include "mesh_coverage.inc"

static inline int lower(int a, int b) { return a < b ? a : b; }
static inline int upper(int a, int b) { return a > b ? a : b; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static uint16_t pack(int r, int g, int b)
{
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

static inline uint32_t rgb565_lanes(uint16_t color)
{
    return ((uint32_t)color | ((uint32_t)color << 16)) & 0x07e0f81fU;
}

static inline uint16_t blend_lanes(uint32_t from, uint32_t to, unsigned weight, uint32_t rounding)
{
    uint32_t mixed = (from + (((to - from) * weight + rounding) >> 5)) & 0x07e0f81fU;
    return (uint16_t)(mixed | (mixed >> 16));
}

static const uint32_t rgb565_half_step = 0x02008010U;

static float box_light(float value, float center, float half_width)
{
    float t = fmaxf(0.f, 1.f - fabsf(value - center) / half_width);
    return t * t * (3.f - 2.f * t);
}

static float smoothstepf(float e0, float e1, float x)
{
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

static void bake_matcap(uint32_t *tex, uint8_t *alpha_tex, uint32_t rgb, unsigned finish, int dim_x, int dim_y)
{
    float br = (float)(rgb >> 16);
    float bg = (float)((rgb >> 8) & 255);
    float bb = (float)(rgb & 255);

    for (int iy = 0; iy < dim_y; iy++) {
        float ny = (0.5f - (iy + 0.5f) / (float)dim_y) / 0.49f;
        for (int ix = 0; ix < dim_x; ix++) {
            float nx = ((ix + 0.5f) / (float)dim_x - 0.5f) / 0.49f;
            float r2 = nx * nx + ny * ny;
            float cx = nx, cy = ny;
            if (r2 > 0.992f) {
                float inv = sqrtf(0.992f / r2);
                cx *= inv; cy *= inv; r2 = 0.992f;
            }
            float nz = sqrtf(1.f - r2);
            float rx = 2.f * nz * cx;
            float ry = 2.f * nz * cy;

            float key  = fmaxf(0.f, -0.35f * cx + 0.78f * cy + 0.52f * nz);
            float fill = fmaxf(0.f,  0.48f * cx + 0.34f * cy + 0.81f * nz);
            float sky_grad = smoothstepf(-0.10f, 0.82f, cy);

            float soft1 = box_light(ry - 0.13f * rx, 0.52f, 0.27f);
            float soft2 = box_light(rx + 0.10f * ry, -0.70f, 0.19f);
            float soft3 = box_light(rx - 0.14f * ry,  0.78f, 0.18f) * 0.52f;
            float horizon_sky = smoothstepf(-0.06f, 0.20f, ry);
            float horizon_dark = box_light(ry, -0.05f, 0.16f);
            float floor_bounce = smoothstepf(-0.08f, -0.46f, ry);

            float fresnel = powf(1.f - nz, 3.0f);
            float out_r, out_g, out_b;

            if (finish == MESH_CLEARCOAT) {
                float flop = 0.48f + 0.52f * powf(nz, 0.65f);
                float diff = (0.20f + 0.66f * key + 0.20f * fill + 0.14f * sky_grad) * flop;
                float pr = br * diff, pg = bg * diff, pb = bb * diff;

                float er = 26.f + 148.f * horizon_sky + 90.f * floor_bounce;
                float eg = 38.f + 162.f * horizon_sky + 86.f * floor_bounce;
                float eb = 46.f + 168.f * horizon_sky + 78.f * floor_bounce;
                float dark_band = 1.f - 0.54f * horizon_dark;
                er *= dark_band; eg *= dark_band; eb *= dark_band;

                float sb = clampf(0.82f * soft1 + 0.46f * soft2 + 0.30f * soft3, 0.f, 1.f);
                er += (248.f - er) * sb;
                eg += (250.f - eg) * sb;
                eb += (249.f - eb) * sb;

                float refl = clampf(0.11f + 0.56f * fresnel + 0.34f * sb * (0.45f + 0.55f * fresnel), 0.f, 0.86f);
                float glint = powf(soft1, 3.0f) * 0.45f + powf(soft2, 3.0f) * 0.22f;

                out_r = pr * (1.f - refl) + er * refl + (248.f - pr) * glint * 0.45f;
                out_g = pg * (1.f - refl) + eg * refl + (250.f - pg) * glint * 0.45f;
                out_b = pb * (1.f - refl) + eb * refl + (249.f - pb) * glint * 0.45f;
            } else {
                float sb = clampf(0.68f * soft1 + 0.34f * soft2 + 0.18f * soft3, 0.f, 1.f);
                float sky = smoothstepf(-0.18f, 0.72f, ry);
                float tr = br * (0.48f + 0.42f * key);
                float tg = bg * (0.48f + 0.42f * key);
                float tb = bb * (0.50f + 0.45f * key);
                float sr = 112.f + 108.f * sky;
                float sg = 136.f + 96.f * sky;
                float sb_c = 154.f + 84.f * sky;
                float r_mix = clampf(0.14f + 0.50f * fresnel + 0.36f * sb, 0.f, 0.84f);
                out_r = tr * (1.f - r_mix) + sr * r_mix + 34.f * sb * sb;
                out_g = tg * (1.f - r_mix) + sg * r_mix + 38.f * sb * sb;
                out_b = tb * (1.f - r_mix) + sb_c * r_mix + 40.f * sb * sb;
                if (alpha_tex) {
                    float a = clampf(0.54f + 0.34f * fresnel + 0.22f * sb, 0.52f, 0.88f);
                    alpha_tex[iy * 32 + ix] = (uint8_t)lower(31, upper(15, (int)(a * 32.f + 0.5f)));
                }
            }

            int r5 = lower(31, upper(0, (int)(out_r * (31.f / 255.f) + 0.5f)));
            int g6 = lower(63, upper(0, (int)(out_g * (63.f / 255.f) + 0.5f)));
            int b5 = lower(31, upper(0, (int)(out_b * (31.f / 255.f) + 0.5f)));
            tex[iy * dim_x + ix] = rgb565_lanes((uint16_t)((r5 << 11) | (g6 << 5) | b5));
        }
    }
}

const void *mesh_resolve_matcap(mesh_t *m, uint32_t rgb, unsigned finish, uint8_t *out_shift)
{
    unsigned kind = finish & (MESH_CLEARCOAT | MESH_TINTED_GLASS);
    uint32_t key = (rgb & 0xffffffu) | (kind << 24);
    *out_shift = 6;
    if (kind == MESH_CLEARCOAT && m->paint_matcap) {
        if (m->paint_key != key) {
            bake_matcap(m->paint_matcap, NULL, rgb, MESH_CLEARCOAT, 64, 64);
            m->paint_key = key;
        }
        return m->paint_matcap;
    }
    if (kind == MESH_TINTED_GLASS && m->glass_matcap) {
        if (m->glass_key != key) {
            bake_matcap(m->glass_matcap, m->glass_alpha, rgb, MESH_TINTED_GLASS, 32, 32);
            m->glass_key = key;
        }
        return m->glass_matcap;
    }
    return NULL;
}

const uint16_t *mesh_resolve_palette(mesh_t *m, uint32_t rgb, unsigned flags)
{
    unsigned kind = flags & (MESH_METAL | MESH_SATIN | MESH_ENAMEL);
    uint32_t key = (rgb & 0xffffffu) | (kind << 24);
    for (unsigned i = 0; i < m->palette_count; i++) {
        if (m->palettes[i].key == key) return m->palettes[i].levels;
    }
    if (m->palette_count >= PALETTE_LIMIT) return NULL;
    unsigned idx = m->palette_count++;
    m->palettes[idx].key = key;
    float r = (float)(rgb >> 16), g = (float)((rgb >> 8) & 255), b = (float)(rgb & 255);
    bool metal = (kind == MESH_METAL);
    for (int i = 0; i < 256; i++) {
        float t = i * (1.f / 255.f);
        float out_r, out_g, out_b;
        if (kind == MESH_ENAMEL) {
            float diffuse = .44f + .59f * t;
            float spec = .28f * smoothstepf(.78f, 1.f, t);
            out_r = r * diffuse * (1.f - spec) + 250.f * spec;
            out_g = g * diffuse * (1.f - spec) + 253.f * spec;
            out_b = b * diffuse * (1.f - spec) + 255.f * spec;
        } else if (metal) {
            float body = 0.24f + 0.96f * smoothstepf(0.05f, 0.72f, t);
            float spec = smoothstepf(0.56f, 0.98f, t);
            spec *= spec;
            out_r = r * body * (1.f - 0.55f * spec) + 248.f * 0.55f * spec;
            out_g = g * body * (1.f - 0.55f * spec) + 250.f * 0.55f * spec;
            out_b = b * body * (1.f - 0.55f * spec) + 250.f * 0.55f * spec;
        } else {
            float body = 0.20f + 0.88f * fminf(1.f, t / 0.72f);
            float sheen = smoothstepf(0.62f, 1.0f, t);
            sheen = sheen * sheen * 0.22f;
            out_r = r * body * (1.f - sheen) + 236.f * sheen;
            out_g = g * body * (1.f - sheen) + 232.f * sheen;
            out_b = b * body * (1.f - sheen) + 224.f * sheen;
        }
        int r5 = lower(31, upper(0, (int)(out_r * (31.f / 255.f) + 0.5f)));
        int g6 = lower(63, upper(0, (int)(out_g * (63.f / 255.f) + 0.5f)));
        int b5 = lower(31, upper(0, (int)(out_b * (31.f / 255.f) + 0.5f)));
        m->palettes[idx].levels[i] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
    }
    return m->palettes[idx].levels;
}

static inline uint8_t tex_ptr_to_id(const mesh_t *m, const void *tex)
{
    if (!tex) return 0;
    if (tex == (const void *)m->paint_matcap) return 1;
    if (tex == (const void *)m->glass_matcap) return 2;
    if (m->palettes) {
        ptrdiff_t off = (const uint8_t *)tex - (const uint8_t *)m->palettes;
        if (off >= 0 && off < (ptrdiff_t)(PALETTE_LIMIT * sizeof(pal_entry_t)))
            return (uint8_t)(3u + (unsigned)(off / (ptrdiff_t)sizeof(pal_entry_t)));
    }
    return 0;
}

static inline const void *tex_id_to_ptr(const mesh_t *m, uint8_t id)
{
    if (id == 1) return m->paint_matcap;
    if (id == 2) return m->glass_matcap;
    if (id >= 3) return m->palettes[id - 3].levels;
    return NULL;
}

void *mesh_alloc(size_t bytes)
{
#ifdef ESP_PLATFORM
    /* Unaligned 64-byte faces straddle two S31 cache lines. The normal
     * PSRAM allocation still works if fragmentation prevents alignment. */
    uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    void *p = heap_caps_aligned_calloc(64, 1, bytes, caps);
    return p ? p : heap_caps_calloc(1, bytes, caps);
#else
    return calloc(1, bytes);
#endif
}

mesh_t *mesh_create(bool car)
{
    mesh_t *m = mesh_alloc(sizeof(*m));
    if (!m) return NULL;
    m->edge_aa = true;
    m->dither_phase = -1;
    m->face_cap = FACE_LIMIT;
    m->strip = mesh_alloc(sizeof(strip_t));
    m->bin_faces = mesh_alloc(sizeof(uint16_t) * BIN_REF_LIMIT);
    m->faces = mesh_alloc(sizeof(face_t) * FACE_LIMIT);
    m->bg = mesh_alloc(STAGE_W * STAGE_H * sizeof(uint16_t));
    m->palettes = mesh_alloc(PALETTE_LIMIT * sizeof(pal_entry_t));
    if (car) {
        m->paint_matcap = mesh_alloc(64 * 64 * sizeof(uint32_t));
        m->glass_matcap = mesh_alloc(32 * 32 * sizeof(uint32_t));
        m->glass_alpha = mesh_alloc(32 * 32);
        m->shadow_map = mesh_alloc(SHADOW_W * SHADOW_H);
    }
    if (!m->strip || !m->faces || !m->bg || !m->bin_faces || !m->palettes ||
        (car && (!m->shadow_map || !m->paint_matcap || !m->glass_matcap ||
                 !m->glass_alpha))) {
        mesh_destroy(m);
        return NULL;
    }
    mesh_background(m, car);
    return m;
}

void mesh_destroy(mesh_t *m)
{
    if (!m) return;
#ifdef ESP_PLATFORM
    /* Each submitted band or geometry batch has joined before returning. */
    if (m->worker) vTaskDeleteWithCaps(m->worker);
    if (m->done) vSemaphoreDelete(m->done);
    free(m->second_strip);
    free(m->sub_mesh);
#endif
    free(m->strip);
    free(m->shadow_map);
    free(m->palettes);
    free(m->glass_alpha);
    free(m->glass_matcap);
    free(m->paint_matcap);
    free(m->bin_faces);
    free(m->faces);
    free(m->bg);
    free(m);
}

/* Fade both ends of the studio into the black system chrome. */
static uint16_t backdrop(int x, int y, bool car, float shadow)
{
    const float dx = (x - STAGE_W * .5f) / (STAGE_W * .60f);
    const float dy = (y - STAGE_H * .5f) / (STAGE_H * .5f);
    float fade = 1.f - dy * dy;
    if (fade < 0.f) fade = 0.f;
    float glow = fade * (car ? fade : (1.f - dy * dy * .28f)) * (1.f - .64f * dx * dx);
    const float noise = (scene_noise_at(x, y) + .5f) * (1.f / 256.f);
    float level = car ? (43.f + 106.f * smoothstepf(-.37f, .16f, dy)) * glow
                      : (54.f + 19.f * dy) * glow;
    level *= 1.f - shadow;
    unsigned r = (unsigned)(level * (car ? .91f : .55f) * (31.f / 255.f) + noise);
    unsigned g = (unsigned)(level * (car ? .98f : .75f) * (63.f / 255.f) + noise);
    unsigned b = (unsigned)(level * (car ? 1.10f : 1.05f) * (31.f / 255.f) + noise);
    return (uint16_t)(r << 11 | g << 5 | b);
}

static void studio_floor(mesh_t *m)
{
    for (int y = 0; y < STAGE_H; ++y)
        for (int x = 0; x < STAGE_W; ++x)
            m->bg[y * STAGE_W + x] = backdrop(x, y, true, 0.f);
    for (int v = 0; v < SHADOW_H; v++) {
        for (int u = 0; u < SHADOW_W; u++) {
            float x = ((u + .5f) / SHADOW_W - .5f) * 5.1f;
            float z = ((v + .5f) / SHADOW_H - .5f) * 2.76f;
            float length = x * x / (2.55f * 2.55f), width = z * z / (1.38f * 1.38f);
            float underbody = fmaxf(0.f, 1.f - length * length - width);
            float dx = (fabsf(x + .01f) - 1.30f) / .58f, dz = (fabsf(z) - .83f) / .37f;
            float contact = fmaxf(0.f, 1.f - dx * dx - dz * dz);
            m->shadow_map[v * SHADOW_W + u] = (uint8_t)(65.f * underbody * underbody + 66.f * contact * contact);
        }
    }
}

static void cube_background(mesh_t *m, float x_center, float y_center, float zoom, bool full)
{
    const float rx = 110.f * zoom, ry = 12.f * zoom;
    int current[4] = {
        upper(0, lower(STAGE_W, mp_ifloorf(x_center - rx))),
        upper(0, lower(STAGE_H, mp_ifloorf(y_center - ry))),
        upper(0, lower(STAGE_W, mp_iceilf(x_center + rx) + 1)),
        upper(0, lower(STAGE_H, mp_iceilf(y_center + ry) + 1))
    };
    int *old = m->cube_shadow_bounds;
    int left = full ? 0 : lower(old[0], current[0]), top = full ? 0 : lower(old[1], current[1]);
    int right = full ? STAGE_W : upper(old[2], current[2]), bottom = full ? STAGE_H : upper(old[3], current[3]);
    for (int y = top; y < bottom; y++) {
        float dy = (y - y_center) / ry;
        for (int x = left; x < right; x++) {
            float dx = (x - x_center) / rx;
            float u = 1.f - dx * dx - dy * dy;
            if (u < 0.f) u = 0.f;
            m->bg[y * STAGE_W + x] = backdrop(x, y, false, u * u * .90f);
        }
    }
    memcpy(old, current, sizeof(current));
    m->cube_shadow_x = x_center; m->cube_shadow_y = y_center; m->cube_shadow_zoom = zoom;
}

void mesh_background(mesh_t *m, bool car)
{
    if (car) studio_floor(m);
    else cube_background(m, STAGE_W * .5f, 300.f, 1.f, true);
}

/* The rasterizer paints every pixel in the new box, background included.
 * Only the exposed portion of the previous box needs restoring. */
void mesh_restore_bg(const mesh_t *m, uint16_t *dst, const int old[4], const int box[4])
{
    if (!old || old[0] >= old[2] || old[1] >= old[3]) {
        memcpy(dst, m->bg, STAGE_W * STAGE_H * sizeof(*dst));
        return;
    }
    for (int y = old[1]; y < old[3]; ++y) {
        int start = y * STAGE_W;
        int left = upper(old[0], box[0]), right = lower(old[2], box[2]);
        if (y < box[1] || y >= box[3] || left >= right) {
            left = right = old[2];
        }
        if (left > old[0]) {
            int i = start + old[0];
            memcpy(dst + i, m->bg + i, (size_t)(left - old[0]) * sizeof(*dst));
        }
        if (old[2] > right) {
            int i = start + right;
            memcpy(dst + i, m->bg + i, (size_t)(old[2] - right) * sizeof(*dst));
        }
    }
}

static vec3_t to_camera(const mesh_t *m, vec3_t v)
{
    float z = -m->sy * v.x + m->cy * v.z;
    return (vec3_t){m->cy * v.x + m->sy * v.z, m->cp * v.y - m->sp * z, m->sp * v.y + m->cp * z};
}

static vec3_t to_world(const mesh_t *m, vec3_t v)
{
    float z = -m->sp * v.y + m->cp * v.z;
    return (vec3_t){m->cy * v.x - m->sy * z, m->cp * v.y + m->sp * v.z, m->sy * v.x + m->cy * z};
}

void mesh_camera(const mesh_t *m, mesh_cam_t *out)
{
    *out = (mesh_cam_t){m->cy, m->sy, m->cp, m->sp, m->focal, m->center_x, m->center_y};
}

static void reset_faces(mesh_t *m)
{
    m->prefix.draw = NULL;
    m->face_cap = FACE_LIMIT;
    m->count = 0;
    m->sub_count = 0;
    m->glass_count = 0;
    m->overflow = false;
    m->bins_ready = false;
    m->face_bounds[0] = STAGE_W; m->face_bounds[1] = STAGE_H;
    m->face_bounds[2] = m->face_bounds[3] = 0;
    m->pick_group = CAR_BODY;
    memset(m->bin_count, 0, sizeof(m->bin_count));
    memset(m->bin_work, 0, sizeof(m->bin_work));
}

void mesh_save_prefix(mesh_t *m, mesh_frame_t frame, uint32_t color, mesh_tail_fn tail)
{
    if (m->overflow || m->sub_count || m->glass_count || m->face_base) return;
    m->prefix.draw = tail;
    m->prefix.frame = frame;
    m->prefix.color = color;
    m->prefix.count = m->count;
    memcpy(m->prefix.bounds, m->face_bounds, sizeof(m->face_bounds));
    memcpy(m->prefix.bin_count, m->bin_count, sizeof(m->bin_count));
    memcpy(m->prefix.bin_work, m->bin_work, sizeof(m->bin_work));
}

bool mesh_rebuild_tail(mesh_t *m, const void *state)
{
    if (!m->prefix.draw || m->overflow || m->sub_count || m->glass_count) return false;
    /* The old tail can have a different polygon count. Rebuild its bin
     * references in the original order, never appending to the prior frame. */
    m->bins_ready = false;
    m->count = m->prefix.count;
    memcpy(m->face_bounds, m->prefix.bounds, sizeof(m->face_bounds));
    memcpy(m->bin_count, m->prefix.bin_count, sizeof(m->bin_count));
    memcpy(m->bin_work, m->prefix.bin_work, sizeof(m->bin_work));
    m->prefix.draw(m, m->prefix.frame, m->prefix.color, state);
    return !m->overflow;
}

void mesh_begin_view(mesh_t *m, bool car, float yaw, float pitch, float zoom, float pan_x, float pan_y)
{
    reset_faces(m);
    m->car = car;
    m->cy = cosf(yaw); m->sy = sinf(yaw);
    m->cp = cosf(pitch); m->sp = sinf(pitch);
    zoom = clampf(zoom, SCENE_MIN_ZOOM, SCENE_MAX_ZOOM);
    m->focal = (car ? 772.f : 610.f) * zoom;
    m->center_x = STAGE_W * .5f + pan_x;
    m->center_y = (car ? 160.f : 151.f) + pan_y;
    if (!car) {
        float shadow_y = m->center_y + 142.f * zoom;
        if (m->cube_shadow_x != m->center_x || m->cube_shadow_y != shadow_y || m->cube_shadow_zoom != zoom)
            cube_background(m, m->center_x, shadow_y, zoom, false);
    } else {
        int *r = m->shadow_bounds;
        r[0] = STAGE_W; r[1] = STAGE_H; r[2] = r[3] = 0;
        for (int i = 0; i < 4; i++) {
            vec3_t v = to_camera(m, (vec3_t){i & 1 ? 2.55f : -2.55f, -.632f, i & 2 ? 1.38f : -1.38f});
            float scale = m->focal / (8.6f - v.z);
            float x = m->center_x + v.x * scale, y = m->center_y - v.y * scale;
            if (x < r[0]) r[0] = mp_ifloorf(x);
            if (y < r[1]) r[1] = mp_ifloorf(y);
            if (x > r[2]) r[2] = mp_iceilf(x);
            if (y > r[3]) r[3] = mp_iceilf(y);
        }
        r[0] = upper(0, r[0]); r[1] = upper(0, r[1]);
        r[2] = lower(STAGE_W, r[2]); r[3] = lower(STAGE_H, r[3]);
    }
}

bool mesh_overflowed(const mesh_t *m) { return m->overflow; }
void mesh_set_edge_aa(mesh_t *m, bool enable) { m->edge_aa = enable; }
void mesh_set_dither_phase(mesh_t *m, int phase) { m->dither_phase = phase; }
void mesh_pick_group(mesh_t *m, car_part_t part) { m->pick_group = part; }

void mesh_car_lighting(mesh_t *m, const car_pose_t *pose)
{
    car_lighting_prepare(&m->illumination, pose, m->sy, m->cy, m->sp, m->cp, m->focal, m->center_x, m->center_y);
}

void mesh_foot_shadows(mesh_t *m, const vec3_t feet[2], float floor)
{
    mesh_cam_t cam;
    mesh_camera(m, &cam);
    car_lighting_contacts(&m->illumination, &cam, feet, floor);
    m->shadow_bounds[0] = STAGE_W;
    m->shadow_bounds[1] = STAGE_H;
    m->shadow_bounds[2] = m->shadow_bounds[3] = 0;
}

vec3_t mesh_eye(const mesh_t *m)
{
    return to_world(m, (vec3_t){0, 0, 8.6f});
}

void mesh_ray(const mesh_t *m, int x, int y, vec3_t *origin, vec3_t *dir)
{
    *origin = mesh_eye(m);
    *dir = to_world(m, (vec3_t){(x - STAGE_X - m->center_x) / m->focal,
                                -(y - STAGE_Y - m->center_y) / m->focal, -1});
}

static uint16_t surface_color(uint32_t rgb, float normal_z, float light, unsigned flags)
{
    float factor = (flags & MESH_UNLIT) ? 1.f : .72f + .32f * (light > 0.f ? light : 0.f);
    float highlight = 0.f;
    if (flags & MESH_GLOSS) {
        float rim = 1.f - mp_clampf(fabsf(normal_z), 0.f, 1.f);
        float sheen = 1.f - fabsf(light - .72f) * 9.f;
        highlight = 17.f * rim * rim + 15.f * (sheen > 0.f ? sheen : 0.f);
    }
    return pack(lower(255, (int)((rgb >> 16) * factor + highlight)),
                lower(255, (int)(((rgb >> 8) & 255) * factor + highlight)),
                lower(255, (int)((rgb & 255) * factor + highlight)));
}

/* Emit a strictly planar 3- or 4-vertex 64-byte face_t (splits non-planar quads into 2 tris). */
static void push_planar(mesh_t *m, const point_t *pts, int n, uint16_t flat_color,
                        uint8_t tex_id, uint8_t shade_mode,
                        const uint8_t *us, const uint8_t *vs, const uint8_t *aos,
                        uint8_t tag, unsigned flags,
                        bool has_plane, float dzdx, float dzdy, float zbase, float pre_det)
{
    float xmin = pts[0].x, xmax = pts[0].x, ymin = pts[0].y, ymax = pts[0].y;
    for (int i = 1; i < n; i++) {
        if (pts[i].x < xmin) xmin = pts[i].x;
        if (pts[i].x > xmax) xmax = pts[i].x;
        if (pts[i].y < ymin) ymin = pts[i].y;
        if (pts[i].y > ymax) ymax = pts[i].y;
    }
    int ix0 = upper(0, mp_ifloorf(xmin));
    int ix1 = lower(STAGE_W, mp_iceilf(xmax));
    int iy0 = upper(0, mp_iceilf(ymin - .5f));
    int iy1 = lower(STAGE_H, mp_iceilf(ymax - .5f));
    if (ix1 <= ix0 || iy1 <= iy0) return;

    if (has_plane && (fabsf(dzdx) > 900000.f || fabsf(dzdy) > 900000.f)) {
        dzdx = dzdy = 0.f;
        zbase = pts[0].inv_depth;
    }
    if (!has_plane) {
        float dx1 = pts[1].x - pts[0].x, dy1 = pts[1].y - pts[0].y, dz1 = pts[1].inv_depth - pts[0].inv_depth;
        float dx2 = pts[2].x - pts[0].x, dy2 = pts[2].y - pts[0].y, dz2 = pts[2].inv_depth - pts[0].inv_depth;
        float det = pre_det != 0.f ? pre_det : (dx1 * dy2 - dy1 * dx2);
        if (fabsf(det) < 1e-3f) {
            if (n == 4) {
                /* Try the second triangle (0, 2, 3) */
                point_t t2[3] = {pts[0], pts[2], pts[3]};
                uint8_t u2[3], v2[3], a2[3];
                if (us) { u2[0]=us[0]; u2[1]=us[2]; u2[2]=us[3]; }
                if (vs) { v2[0]=vs[0]; v2[1]=vs[2]; v2[2]=vs[3]; }
                if (aos){ a2[0]=aos[0];a2[1]=aos[2];a2[2]=aos[3]; }
                push_planar(m, t2, 3, flat_color, tex_id, shade_mode,
                            us?u2:NULL, vs?v2:NULL, aos?a2:NULL, tag, flags, false, 0, 0, 0, 0);
            }
            return;
        }
        float inv_det = 1.f / det;
        dzdx = (dz1 * dy2 - dz2 * dy1) * inv_det;
        dzdy = (dx1 * dz2 - dx2 * dz1) * inv_det;
        zbase = pts[0].inv_depth - dzdx * pts[0].x - dzdy * pts[0].y;
        if (fabsf(dzdx) > 900000.f || fabsf(dzdy) > 900000.f) {
            /* Nearly edge-on grazing sliver: use constant average depth */
            float avg = 0.f;
            for (int i = 0; i < n; i++) avg += pts[i].inv_depth;
            dzdx = 0.f; dzdy = 0.f; zbase = avg * (1.f / (float)n);
        } else if (n == 4) {
            float pred = zbase + dzdx * pts[3].x + dzdy * pts[3].y;
            if (fabsf(pts[3].inv_depth - pred) > 600000.f) {
                /* Split strongly non-planar quad into 2 exact planar triangles */
                push_planar(m, pts, 3, flat_color, tex_id, shade_mode, us, vs, aos, tag, flags,
                            true, dzdx, dzdy, zbase, 0.f);
                point_t t2[3] = {pts[0], pts[2], pts[3]};
                uint8_t u2[3], v2[3], a2[3];
                if (us) { u2[0]=us[0]; u2[1]=us[2]; u2[2]=us[3]; }
                if (vs) { v2[0]=vs[0]; v2[1]=vs[2]; v2[2]=vs[3]; }
                if (aos){ a2[0]=aos[0];a2[1]=aos[2];a2[2]=aos[3]; }
                push_planar(m, t2, 3, flat_color, tex_id, shade_mode,
                            us?u2:NULL, vs?v2:NULL, aos?a2:NULL, tag, flags, false, 0, 0, 0, 0);
                return;
            }
        }
    }

    if (m->count >= m->face_cap) { m->overflow = true; return; }

    int global_idx = m->face_base + m->count;
    m->count++;
    face_t *f = &m->faces[global_idx];
    for (int i = 0; i < n; i++) { f->x[i] = pts[i].x; f->y[i] = pts[i].y; }
    f->dzdx = dzdx; f->dzdy = dzdy; f->zbase = zbase;
    f->ymin = (int16_t)iy0; f->ymax = (int16_t)iy1;
    f->xmin2 = (uint8_t)(ix0 >> 1);
    f->xmax2 = (uint8_t)((ix1 + 1) >> 1);
    f->tex_id = tex_id;
    f->tag = tag ? tag : 1;
    f->part = (uint8_t)m->pick_group;

    uint8_t sm = tex_id ? shade_mode : MODE_FLAT;
    bool trans = (flags & MESH_TINTED_GLASS) != 0;
    bool thin = (flags & MESH_THIN_AA) != 0;
    bool has_ao = false;

    if (sm == MODE_MATCAP) {
        uint8_t min_ao = 255;
        uint16_t ao_pk = 0;
        for (int i = 0; i < n; i++) {
            f->u[i] = us[i]; f->v[i] = vs[i];
            uint8_t a = aos ? aos[i] : 255;
            if (a < min_ao) min_ao = a;
            int a4 = lower(15, upper(0, ((int)a - 128 + 4) >> 3));
            ao_pk |= (uint16_t)(a4 << (i * 4));
        }
        has_ao = (!trans && min_ao < 226);
        f->color = ao_pk;
    } else if (sm == MODE_PAL) {
        for (int i = 0; i < n; i++) f->u[i] = us[i];
        f->color = 0;
    } else {
        f->color = flat_color;
    }
    f->meta = (uint8_t)(((unsigned)n & 7u) | ((unsigned)sm << 3) |
                        (trans ? 32u : 0u) | (thin ? 64u : 0u) | (has_ao ? 128u : 0u));

    m->face_bounds[0] = lower(m->face_bounds[0], ix0);
    m->face_bounds[1] = lower(m->face_bounds[1], iy0);
    m->face_bounds[2] = upper(m->face_bounds[2], ix1);
    m->face_bounds[3] = upper(m->face_bounds[3], iy1);

    int b0 = iy0 / BIN_HEIGHT, b1 = (iy1 - 1) / BIN_HEIGHT;
    m->f_bins[global_idx] = (uint16_t)((unsigned)b0 | ((unsigned)b1 << 6) | (trans ? 4096u : 0u));
    uint32_t fwork = (uint32_t)(ix1 - ix0) * (has_ao ? 3u : (sm == MODE_MATCAP ? 2u : 1u)) + 96u;
    for (int bin = b0; bin <= b1; bin++) {
        m->bin_count[bin]++;
        m->bin_work[bin] += fwork;
    }

    if (trans && m->glass_count < GLASS_LIMIT) {
        float avg_z = 0.f;
        for (int i = 0; i < n; i++) avg_z += pts[i].inv_depth;
        m->glass_idx[m->glass_count] = (uint16_t)global_idx;
        m->glass_depth[m->glass_count] = avg_z * (1.f / (float)n);
        m->glass_count++;
    }
}

void mesh_car_face_fast(mesh_t *m, const mesh_point_t *pts, unsigned count,
                        uint16_t flat_color, const void *matcap_ptr, uint8_t matcap_shift,
                        unsigned flags, uint8_t mat_id,
                        const uint8_t *us, const uint8_t *vs, const uint8_t *aos)
{
    (void)matcap_shift;
    if (count < 3 || count > 8) return;
    float dx1 = pts[1].x - pts[0].x, dy1 = pts[1].y - pts[0].y;
    float dx2 = pts[2].x - pts[0].x, dy2 = pts[2].y - pts[0].y;
    float det = dx1 * dy2 - dy1 * dx2;
    if (det >= 0.f && !(flags & MESH_TWOSIDED)) return;

    uint8_t tid = tex_ptr_to_id(m, matcap_ptr);
    uint8_t mode = tid ? MODE_MATCAP : MODE_FLAT;
    uint8_t tag = (uint8_t)(((unsigned)(m->pick_group & 7u) << 5) | (mat_id & 31u));
    if (tag == 0) tag = 1;

    if (count <= 4) {
        push_planar(m, pts, (int)count, flat_color, tid, mode, us, vs, aos, tag, flags,
                    false, 0.f, 0.f, 0.f, det);
        return;
    }
    for (unsigned k = 1; k + 1 < count; k += 2) {
        int sub_n = (k + 2 < count) ? 4 : 3;
        point_t sp[4];
        uint8_t su[4] = {0}, sv[4] = {0}, sao[4] = {0};
        unsigned idx[4] = {0, k, k + 1, (k + 2 < count) ? k + 2 : 0};
        for (int i = 0; i < sub_n; i++) {
            sp[i] = pts[idx[i]];
            if (tid) { su[i] = us[idx[i]]; sv[i] = vs[idx[i]]; sao[i] = aos ? aos[idx[i]] : 255; }
        }
        push_planar(m, sp, sub_n, flat_color, tid, mode, su, sv, sao, tag, flags,
                    false, 0.f, 0.f, 0.f, 0.f);
    }
}

void mesh_car_face_pal(mesh_t *m, const mesh_point_t *pts, unsigned count,
                       const uint16_t *palette, unsigned flags, uint8_t mat_id,
                       const uint8_t *shade)
{
    if (count < 3 || count > 8) return;
    float dx1 = pts[1].x - pts[0].x, dy1 = pts[1].y - pts[0].y;
    float dx2 = pts[2].x - pts[0].x, dy2 = pts[2].y - pts[0].y;
    float det = dx1 * dy2 - dy1 * dx2;
    if (det >= 0.f && !(flags & MESH_TWOSIDED)) return;

    uint8_t tid = tex_ptr_to_id(m, palette);
    uint8_t tag = (uint8_t)(((unsigned)(m->pick_group & 7u) << 5) | (mat_id & 31u));
    if (tag == 0) tag = 1;

    if (count <= 4) {
        push_planar(m, pts, (int)count, 0, tid, MODE_PAL, shade, NULL, NULL, tag, flags,
                    false, 0.f, 0.f, 0.f, det);
        return;
    }
    for (unsigned k = 1; k + 1 < count; k += 2) {
        int sub_n = (k + 2 < count) ? 4 : 3;
        point_t sp[4];
        uint8_t ss[4] = {0};
        unsigned idx[4] = {0, k, k + 1, (k + 2 < count) ? k + 2 : 0};
        for (int i = 0; i < sub_n; i++) {
            sp[i] = pts[idx[i]];
            ss[i] = shade[idx[i]];
        }
        push_planar(m, sp, sub_n, 0, tid, MODE_PAL, ss, NULL, NULL, tag, flags,
                    false, 0.f, 0.f, 0.f, 0.f);
    }
}

void mesh_face(mesh_t *m, const vec3_t *v, int n, uint32_t rgb, unsigned flags)
{
    if (n < 3 || n > 24) return;
    vec3_t a = to_camera(m, v[0]), b = to_camera(m, v[1]), c = to_camera(m, v[2]);
    vec3_t ab = {b.x - a.x, b.y - a.y, b.z - a.z}, ac = {c.x - a.x, c.y - a.y, c.z - a.z};
    vec3_t normal = {ab.y * ac.z - ab.z * ac.y, ab.z * ac.x - ab.x * ac.z, ab.x * ac.y - ab.y * ac.x};
    float facing = normal.z * (8.6f - a.z) - normal.x * a.x - normal.y * a.y;
    if (fabsf(facing) < 1e-8f || (facing < 0 && !(flags & MESH_TWOSIDED))) return;

    uint16_t color;
    if ((flags & MESH_UNLIT) && !(flags & MESH_GLOSS)) {
        color = pack((int)(rgb >> 16), (int)((rgb >> 8) & 255), (int)(rgb & 255));
    } else {
        float signed_inv = (facing > 0 ? 1.f : -1.f) / sqrtf(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
        color = surface_color(rgb, normal.z * signed_inv,
                              (-.30f * normal.x + .77f * normal.y + .56f * normal.z) * signed_inv, flags);
    }
    /* A broad studio reflection rolls over each tile as the view rotates. */
    const uint16_t *enamel = (flags & MESH_ENAMEL) ? mesh_resolve_palette(m, rgb, flags) : NULL;
    uint8_t shades[24], tex_id = tex_ptr_to_id(m, enamel);
    float intensity = 0.f, center_y = 0.f;
    if (enamel) {
        float key = -.35f * normal.x + .82f * normal.y + .48f * normal.z;
        center_y = (a.y + to_camera(m, v[n/2]).y) * .5f;
        intensity = 164.f + 35.f * key / sqrtf(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    }
    point_t pts[24];
    for (int i = 0; i < n; i++) {
        vec3_t p = i == 0 ? a : i == 1 ? b : i == 2 ? c : to_camera(m, v[i]);
        if (enamel) {
            float light = intensity + 18.f * p.y - 7.f * p.x + 31.f * (p.y - center_y);
            shades[i] = (uint8_t)clampf(light, 56.f, 252.f);
        }
        float inv_d = 1.f / (8.6f - p.z);
        float scale = m->focal * inv_d;
        pts[i] = (point_t){m->center_x + p.x * scale, m->center_y - p.y * scale, 134217728.f * inv_d};
    }
    const float unit = 134217728.f / facing;
    float dzdx = -normal.x * unit / m->focal;
    float dzdy = normal.y * unit / m->focal;
    float zbase = normal.z * unit - dzdx * m->center_x - dzdy * m->center_y;

    uint8_t tag = (uint8_t)((((rgb >> 19) * 7u + ((rgb >> 11) & 31u) * 3u + ((rgb >> 3) & 31u)) % 250u) + 1u);

    if (n <= 4) {
        push_planar(m, pts, n, color, tex_id, MODE_PAL, enamel ? shades : NULL, NULL, NULL, tag, flags,
                    true, dzdx, dzdy, zbase, 0.f);
        return;
    }
    for (int k = 1; k + 1 < n; k += 2) {
        int sub_n = (k + 2 < n) ? 4 : 3;
        point_t sp[4] = {pts[0], pts[k], pts[k + 1], (k + 2 < n) ? pts[k + 2] : pts[0]};
        uint8_t levels[4] = {0};
        if (enamel) {
            levels[0] = shades[0];
            levels[1] = shades[k];
            levels[2] = shades[k+1];
            levels[3] = sub_n == 4 ? shades[k+2] : 0;
        }
        push_planar(m, sp, sub_n, color, tex_id, MODE_PAL, enamel ? levels : NULL, NULL, NULL, tag, flags,
                    true, dzdx, dzdy, zbase, 0.f);
    }
}

static void bin_range_opaque(mesh_t *m, int start, int stop, uint16_t *cursor)
{
    const uint16_t *fb = m->f_bins;
    uint16_t *bf = m->bin_faces;
    for (int i = start; i < stop; i++) {
        unsigned info = fb[i];
        if (info & 4096u) continue;
        int b0 = (int)(info & 63u), b1 = (int)((info >> 6) & 63u);
        for (int b = b0; b <= b1; b++) bf[cursor[b]++] = (uint16_t)i;
    }
}

static void ensure_bins(mesh_t *m)
{
    if (m->bins_ready) return;
    uint16_t cursor[BIN_COUNT];
    unsigned total = 0;
    for (int b = 0; b < BIN_COUNT; b++) {
        m->bin_offset[b] = (uint16_t)total;
        cursor[b] = (uint16_t)total;
        total += m->bin_count[b];
    }
    m->bin_offset[BIN_COUNT] = (uint16_t)total;
    if (total > BIN_REF_LIMIT) {
        m->overflow = true;
        memset(m->bin_offset, 0, sizeof(m->bin_offset));
        memset(m->bin_opaque_end, 0, sizeof(m->bin_opaque_end));
        m->bins_ready = true;
        return;
    }
    bin_range_opaque(m, 0, m->count, cursor);
    if (m->sub_count > 0) bin_range_opaque(m, SUB_BASE, SUB_BASE + m->sub_count, cursor);
    memcpy(m->bin_opaque_end, cursor, sizeof(m->bin_opaque_end));

    for (unsigned i = 1; i < m->glass_count; i++) {
        uint16_t key_i = m->glass_idx[i];
        float key_d = m->glass_depth[i];
        unsigned j = i;
        while (j > 0 && m->glass_depth[j - 1] > key_d) {
            m->glass_idx[j] = m->glass_idx[j - 1];
            m->glass_depth[j] = m->glass_depth[j - 1];
            j--;
        }
        m->glass_idx[j] = key_i;
        m->glass_depth[j] = key_d;
    }
    for (unsigned g = 0; g < m->glass_count; g++) {
        uint16_t fi = m->glass_idx[g];
        unsigned info = m->f_bins[fi];
        int b0 = (int)(info & 63u), b1 = (int)((info >> 6) & 63u);
        for (int b = b0; b <= b1; b++)
            m->bin_faces[cursor[b]++] = fi;
    }
    m->bins_ready = true;
}

static inline void mark_edge(uint32_t *bits, uint16_t *e_ct,
                             int32_t edge, unsigned slope, uint8_t tag,
                             bool is_right, int32_t depth, int32_t old_z)
{
    int mid = edge - 32768, first = mid >> 16;
    if ((unsigned)first >= STAGE_W - 1) return;
    uint32_t bit = 1u << (first & 31);
    unsigned phase = (unsigned)((mid & 65535) >> 11);
    uint8_t enc = (uint8_t)((slope << 5) | phase);
    /* Coplanar outer-silhouette guard: never let an inward sticker/decal at same depth shrink the outer edge! */
    if ((bits[first >> 5] & bit) && old_z && (depth - old_z) < 1500000) {
        uint16_t cur = e_ct[first];
        unsigned old_p = cur & 31u;
        uint8_t keep = (is_right ? (phase >= old_p) : (phase <= old_p)) ? enc : (uint8_t)cur;
        e_ct[first] = (uint16_t)(((unsigned)tag << 8) | keep);
        return;
    }
    bits[first >> 5] |= bit;
    e_ct[first] = (uint16_t)(((unsigned)tag << 8) | enc);
}

static inline void clamp_interp(int32_t *val, int32_t *dval, int len, int32_t max_v)
{
    int32_t v0 = *val;
    int32_t v1 = v0 + (len - 1) * (*dval);
    if ((uint32_t)v0 <= (uint32_t)max_v && (uint32_t)v1 <= (uint32_t)max_v) return;
    if (v0 < 0) v0 = 0; else if (v0 > max_v) v0 = max_v;
    if (v1 < 0) v1 = 0; else if (v1 > max_v) v1 = max_v;
    *val = v0;
    *dval = (len > 1) ? (int32_t)((float)(v1 - v0) / (float)(len - 1)) : 0;
}

static __attribute__((noinline)) void
span_flat_aa(int32_t *zp, uint16_t *cp, uint8_t *tp, int len,
             int32_t depth, int32_t dz, uint16_t fc, uint8_t tag)
{
    int32_t *end = zp + len;
    for (; zp < end; zp++, cp++, tp++, depth += dz) {
        if (depth >= *zp) { *zp = depth; *tp = tag; *cp = fc; }
    }
}

static __attribute__((noinline)) void
span_flat_noaa(int32_t *zp, uint16_t *cp, int len, int32_t depth, int32_t dz, uint16_t fc)
{
    int32_t *end = zp + len;
    for (; zp < end; zp++, cp++, depth += dz) {
        if (depth >= *zp) { *zp = depth; *cp = fc; }
    }
}

static __attribute__((noinline)) void
span_pal(int32_t *zp, uint16_t *cp, uint8_t *tp, int len,
         int32_t depth, int32_t dz, int32_t sh, int32_t dsh,
         int32_t off, const uint16_t *tex, uint8_t tag, bool flip_off)
{
    int32_t *end = zp + len;
    if (flip_off) {
        for (; zp < end; zp++, cp++, tp++, depth += dz, sh += dsh, off = -off) {
            if (depth >= *zp) {
                *zp = depth; *tp = tag;
                *cp = tex[(unsigned)(sh + off) >> 8];
            }
        }
    } else {
        sh += off;
        for (; zp < end; zp++, cp++, depth += dz, sh += dsh) {
            if (depth >= *zp) {
                *zp = depth;
                *cp = tex[(unsigned)sh >> 8];
            }
        }
    }
}

/* Fast 3-tap C0-continuous barycentric filter on pre-unpacked RGB565 lanes. */
static inline uint32_t bilerp_matcap64_lanes(const uint32_t *tbase, uint32_t p)
{
    const uint32_t *row0 = tbase + (((p >> 20) & 0xFC0u) | ((p >> 10) & 63u));
    unsigned fu = (p >> 6) & 15u, fv = (p >> 22) & 15u;
    unsigned sum = fu + fv;
    uint32_t acc;
    if (sum <= 16u) {
        acc = row0[0] * (16u - sum) + row0[1] * fu + row0[64] * fv;
    } else {
        acc = row0[65] * (sum - 16u) + row0[64] * (16u - fu) + row0[1] * (16u - fv);
    }
    return ((acc + 0x01004008U) >> 4) & 0x07e0f81fU;
}

static inline uint32_t bilerp_matcap32_lanes(const uint32_t *tbase, uint32_t p)
{
    const uint32_t *row0 = tbase + (((p >> 22) & 0x3E0u) | ((p >> 11) & 31u));
    unsigned fu = (p >> 7) & 15u, fv = (p >> 23) & 15u;
    unsigned sum = fu + fv;
    uint32_t acc;
    if (sum <= 16u) {
        acc = row0[0] * (16u - sum) + row0[1] * fu + row0[32] * fv;
    } else {
        acc = row0[33] * (sum - 16u) + row0[32] * (16u - fu) + row0[1] * (16u - fv);
    }
    return ((acc + 0x01004008U) >> 4) & 0x07e0f81fU;
}

static __attribute__((noinline)) void
span_matcap(int32_t *zp, uint16_t *cp, uint8_t *tp, int len,
            int32_t depth, int32_t dz, uint32_t uv, uint32_t duv,
            const uint32_t *tex, uint8_t tag)
{
    int32_t *end = zp + len;
    const uint32_t *tbase = tex;
    for (; zp < end; zp++, cp++, tp++, depth += dz, uv += duv) {
        if (depth >= *zp) {
            uint32_t p = uv;
#ifdef ESP_PLATFORM
            __asm__ volatile("" : "+r"(p));
#endif
            *zp = depth;
            *tp = tag;
            uint32_t out = bilerp_matcap64_lanes(tbase, p);
            *cp = (uint16_t)(out | (out >> 16));
        }
    }
}

static __attribute__((noinline)) void
span_matcap_ao(int32_t *zp, uint16_t *cp, uint8_t *tp, int len,
               int32_t depth, int32_t dz, uint32_t uv, uint32_t duv,
               int32_t ao, int32_t dao,
               const uint32_t *tex, uint8_t tag)
{
    int32_t *end = zp + len;
    const uint32_t *tbase = tex;
    for (; zp < end; zp++, cp++, tp++, depth += dz, uv += duv, ao += dao) {
        if (depth >= *zp) {
            uint32_t p = uv;
            int32_t a = ao;
#ifdef ESP_PLATFORM
            __asm__ volatile("" : "+r"(p), "+r"(a));
#endif
            *zp = depth;
            *tp = tag;
            uint32_t col = bilerp_matcap64_lanes(tbase, p);
            unsigned scale5 = (unsigned)lower(32, upper(16, (a + 128) >> 8));
            uint32_t out = ((col * scale5 + rgb565_half_step) >> 5) & 0x07e0f81fU;
            *cp = (uint16_t)(out | (out >> 16));
        }
    }
}

static __attribute__((noinline)) void
span_glass(int32_t *zp, uint16_t *cp, uint8_t *tp, int len,
           int32_t depth, int32_t dz, uint32_t uv, uint32_t duv,
           const uint32_t *tex, const uint8_t *glass_alpha, uint8_t tag)
{
    int32_t *end = zp + len;
    const uint32_t *tbase = tex;
    for (; zp < end; zp++, cp++, tp++, depth += dz, uv += duv) {
        if (depth >= *zp) {
            uint32_t p = uv;
#ifdef ESP_PLATFORM
            __asm__ volatile("" : "+r"(p));
#endif
            *zp = depth;
            *tp = tag;
            uint32_t gc = bilerp_matcap32_lanes(tbase, p);
            unsigned alpha = glass_alpha[((p >> 22) & 0x3E0u) | ((p >> 11) & 31u)];
            *cp = blend_lanes(rgb565_lanes(*cp), gc, alpha, rgb565_half_step);
        }
    }
}

/* Out-of-line near-horizontal analytic vertical edge marker (keeps draw_face register pressure tiny!) */
static __attribute__((noinline)) void
mark_h_edge(const face_t *f, int n, float ax, float ay, float bx, float by,
            strip_t *s, int x, int y, int w, int first, int last, int slot0, int32_t dz)
{
    float lx = ax, ly = ay, rx = bx, ry_v = by;
    if (lx > rx) { float t = lx; lx = rx; rx = t; t = ly; ly = ry_v; ry_v = t; }
    int edge_l = upper(0, mp_iceilf(lx - .5f));
    int edge_r = lower(STAGE_W, mp_iceilf(rx - .5f));
    int col_l = upper(x, edge_l), col_r = lower(x + w, edge_r);
    if (col_l >= col_r) return;

    float sum_x = 0.f, sum_y = 0.f;
    for (int k = 0; k < n; k++) { sum_x += f->x[k]; sum_y += f->y[k]; }
    int32_t dzy = (int32_t)lrintf(f->dzdy);

    float dx_e = rx - lx, dy_e = ry_v - ly;
    float dy_dx = dy_e / dx_e;
    unsigned vslope = fabsf(dy_dx) < 0.25f ? 0u : 1u;
    /* Exact 2D cross-product test scaled by n > 0 (avoids 1/n float divide). */
    float fn = (float)n;
    bool is_top = dx_e * (sum_y - fn * ly) > dy_e * (sum_x - fn * lx);
    int32_t ypos = (int32_t)((ly + (edge_l + .5f - lx) * dy_dx) * FP);
    int32_t ystep = (edge_r - edge_l > 1) ? (int32_t)(dy_dx * FP) : 0;
    ypos += (col_l - edge_l) * ystep;
    int32_t d_col = (int32_t)(f->zbase + f->dzdx * (edge_l + .5f) + f->dzdy * (f->ymin + .5f))
                  + (col_l - edge_l) * dz;

    /* Clamp [col_l, col_r) to the exact columns where in_row lies in [first, last). */
    int32_t y_lo = (first - (int)is_top) * FP + 32768;
    int32_t y_hi = (last - (int)is_top) * FP + 32767;
    if (ystep == 0) {
        if (ypos < y_lo || ypos > y_hi) return;
    } else if (ystep > 0) {
        if (ypos < y_lo) {
            int64_t skip = ((int64_t)y_lo - (int64_t)ypos + ystep - 1) / ystep;
            if (skip >= col_r - col_l) return;
            col_l += (int)skip;
            ypos += (int32_t)skip * ystep;
            d_col += (int32_t)skip * dz;
        }
        if (ypos > y_hi) return;
        int64_t max_steps = ((int64_t)y_hi - (int64_t)ypos) / ystep + 1;
        if (max_steps < col_r - col_l) col_r = col_l + (int)max_steps;
    } else {
        int64_t neg = -(int64_t)ystep;
        if (ypos > y_hi) {
            int64_t skip = ((int64_t)ypos - (int64_t)y_hi + neg - 1) / neg;
            if (skip >= col_r - col_l) return;
            col_l += (int)skip;
            ypos += (int32_t)skip * ystep;
            d_col += (int32_t)skip * dz;
        }
        if (ypos < y_lo) return;
        int64_t max_steps = ((int64_t)ypos - (int64_t)y_lo) / neg + 1;
        if (max_steps < col_r - col_l) col_r = col_l + (int)max_steps;
    }

    uint16_t tag_hi = (uint16_t)((unsigned)f->tag << 8);
    uint8_t vslope_bits = (uint8_t)(vslope << 5);
    int cur_row = -1;
    int32_t row_dz = 0;
    const int32_t *z_row = NULL;
    uint32_t *eb_row = NULL;
    uint16_t *ct_row = NULL;
    if (is_top) {
        for (int col = col_l; col < col_r; col++, ypos += ystep, d_col += dz) {
            int32_t mid = ypos - 32768;
            int in_row = (mid >> 16) + 1;
            if (in_row != cur_row) {
                cur_row = in_row;
                int in_slot = in_row - y + slot0;
                row_dz = (in_row - f->ymin) * dzy;
                z_row = s->z + in_slot * w - x;
                eb_row = s->h_top_edge[in_slot];
                ct_row = s->ct[in_slot]->h_top_ct;
            }
            int32_t d_in = d_col + row_dz;
            int32_t old_z = z_row[col];
            if (d_in < old_z) continue;
            unsigned phase = (unsigned)((mid & 65535) >> 11);
            uint32_t bit = 1u << (col & 31);
            uint32_t *eb = &eb_row[col >> 5];
            uint16_t *ct = &ct_row[col];
            uint8_t keep = (!(*eb & bit) || !old_z || (d_in - old_z) >= 1500000 || phase <= (*ct & 31u))
                           ? (uint8_t)(vslope_bits | phase) : (uint8_t)*ct;
            *eb |= bit;
            *ct = (uint16_t)(tag_hi | keep);
        }
    } else {
        for (int col = col_l; col < col_r; col++, ypos += ystep, d_col += dz) {
            int32_t mid = ypos - 32768;
            int in_row = mid >> 16;
            if (in_row != cur_row) {
                cur_row = in_row;
                int in_slot = in_row - y + slot0;
                row_dz = (in_row - f->ymin) * dzy;
                z_row = s->z + in_slot * w - x;
                eb_row = s->h_bot_edge[in_slot];
                ct_row = s->ct[in_slot]->h_bot_ct;
            }
            int32_t d_in = d_col + row_dz;
            int32_t old_z = z_row[col];
            if (d_in < old_z) continue;
            unsigned phase = (unsigned)((mid & 65535) >> 11);
            uint32_t bit = 1u << (col & 31);
            uint32_t *eb = &eb_row[col >> 5];
            uint16_t *ct = &ct_row[col];
            uint8_t keep = (!(*eb & bit) || !old_z || (d_in - old_z) >= 1500000 || phase >= (*ct & 31u))
                           ? (uint8_t)(vslope_bits | phase) : (uint8_t)*ct;
            *eb |= bit;
            *ct = (uint16_t)(tag_hi | keep);
        }
    }
}

/* Flat faces use a smaller stack and skip material interpolation. */
static __attribute__((noinline)) void
draw_face_flat(const face_t *f, strip_t *s, int x, int y, int w, int first, int last, int slot0, bool aa)
{
    int32_t left[STRIP], right[STRIP];
    uint8_t slope_l[STRIP], slope_r[STRIP];
    const int n = FACE_COUNT(f);
    const bool thin_aa = FACE_THIN(f) && aa;
    int32_t dz = (int32_t)lrintf(f->dzdx);

    for (int i = first - y; i < last - y; i++) {
        left[i] = INT32_MAX; right[i] = INT32_MIN;
    }

    for (int i = 0, j = n - 1; i < n; j = i++) {
        float ax = f->x[j], ay = f->y[j], bx = f->x[i], by = f->y[i];
        if (aa) {
            float ey_min = ay < by ? ay : by, ey_max = ay > by ? ay : by;
            if (ey_max >= (float)first - 1.0f && ey_min <= (float)last + 1.0f) {
                float adx = fabsf(bx - ax), ady = ey_max - ey_min;
                if (adx > 2.25f * ady && adx > 1e-4f)
                    mark_h_edge(f, n, ax, ay, bx, by, s, x, y, w, first, last, slot0, dz);
            }
        }
        if (ay > by) { float tx = ax; ax = bx; bx = tx; float ty = ay; ay = by; by = ty; }
        int edge_top = upper(f->ymin, mp_iceilf(ay - .5f));
        int edge_bottom = lower(f->ymax, mp_iceilf(by - .5f));
        int top = upper(first, edge_top), bottom = lower(last, edge_bottom);
        if (top >= bottom) continue;

        float dx = (bx - ax) / (by - ay);
        float abs_slope = fabsf(dx);
        uint8_t eslope = abs_slope <= 2.25f ? (uint8_t)(abs_slope * 2.f + .5f) : 255u;
        int32_t pos = (int32_t)((ax + (edge_top + .5f - ay) * dx) * FP);
        int32_t step = (edge_bottom - edge_top > 1) ? (int32_t)(dx * FP) : 0;
        pos += (top - edge_top) * step;
        for (int row = top - y; row < bottom - y; row++, pos += step) {
            if (pos < left[row])  { left[row] = pos;  slope_l[row] = eslope; }
            if (pos > right[row]) { right[row] = pos; slope_r[row] = eslope; }
        }
    }

    uint16_t fc = f->color;
    uint8_t tag = f->tag;
    for (int yy = first; yy < last; yy++) {
        int i = yy - y;
        if (right[i] < left[i]) continue;
        int span_left = upper(0, (left[i] + 32767) >> 16);
        int span_right = lower(STAGE_W, (right[i] + 32767) >> 16);
        int rslot = slot0 + i;

        if (span_right <= span_left) {
            if (right[i] > left[i]) {
                if (thin_aa) {
                    int px = (left[i] + right[i]) >> 17;
                    if (px >= x && px < x + w) {
                        int32_t depth = (int32_t)(f->zbase + f->dzdx * (px + .5f) + f->dzdy * (yy + .5f));
                        int at = rslot * w + (px - x);
                        if (depth >= s->z[at]) {
                            unsigned cov = (unsigned)lower(31, upper(4, (right[i] - left[i]) >> 11));
                            s->color[at] = blend_lanes(rgb565_lanes(s->color[at]), rgb565_lanes(fc), cov, rgb565_half_step);
                            if (cov >= 16) { s->z[at] = depth; s->tag[at] = tag; }
                        }
                    }
                } else if (aa && span_left == span_right) {
                    int px = span_left;
                    if (px > x && px < x + w && s->sliver_count < MAX_SLIVERS) {
                        int base = ((px - 1) << 16) + 32768;
                        int pl = lower(31, upper(0, (left[i] - base) >> 11));
                        int pr = lower(31, upper(0, (right[i] - base) >> 11));
                        int32_t depth = (int32_t)(f->zbase + f->dzdx * (float)px + f->dzdy * (yy + .5f));
                        sliver_t *sl = &s->slivers[s->sliver_count++];
                        sl->depth = depth;
                        sl->r_loc = (uint16_t)((rslot << 9) | (px - 1));
                        sl->wl = (uint8_t)(((slope_l[i] < 8 ? slope_l[i] : 4u) << 5) | pl);
                        sl->wr = (uint8_t)(((slope_r[i] < 8 ? slope_r[i] : 4u) << 5) | pr);
                    }
                }
            }
            continue;
        }

        int x0 = upper(x, span_left), x1 = lower(x + w, span_right);
        int len = x1 - x0;
        if (len <= 0) continue;
        int32_t depth = (int32_t)(f->zbase + f->dzdx * (span_left + .5f) + f->dzdy * (yy + .5f)) + (x0 - span_left) * dz;
        int at = rslot * w + (x0 - x), end = at + len;

        if (aa) {
            uint32_t *edge_bits = s->edges[rslot];
            if (x0 == span_left && slope_l[i] < 8 && depth >= s->z[at])
                mark_edge(edge_bits, s->ct[rslot]->e_ct, left[i], slope_l[i], tag, false, depth, s->z[at]);
            if (x1 == span_right && slope_r[i] < 8 && depth + (len - 1) * dz >= s->z[end - 1])
                mark_edge(edge_bits, s->ct[rslot]->e_ct, right[i], slope_r[i], tag, true, depth + (len - 1) * dz, s->z[end - 1]);
            span_flat_aa(s->z + at, s->color + at, s->tag + at, len, depth, dz, fc, tag);
        } else {
            span_flat_noaa(s->z + at, s->color + at, len, depth, dz, fc);
        }
    }
}

/* Compact IRAM planar scanline rasterizer dispatching flat fast-path vs shaded leaf span fillers! */
static void draw_face(const mesh_t *m, const face_t *f, strip_t *s, int x, int y, int w, int h,
                      int slot0, bool aa, int dither_phase)
{
    int first = upper(y, f->ymin), last = lower(y + h, f->ymax);
    if (first >= last || x >= (int)f->xmax2 * 2 || x + w <= (int)f->xmin2 * 2) return;

    const unsigned smode = FACE_SMODE(f);
    if (smode == MODE_FLAT) {
        draw_face_flat(f, s, x, y, w, first, last, slot0, aa);
        return;
    }

    int32_t left[STRIP], right[STRIP];
    int32_t ul[STRIP], ur[STRIP], vl[STRIP], vr[STRIP], aol[STRIP], aor[STRIP];
    uint8_t slope_l[STRIP], slope_r[STRIP];

    const int n = FACE_COUNT(f);
    const void *tex = tex_id_to_ptr(m, f->tex_id);
    const bool has_ao = FACE_HAS_AO(f);
    const bool transparent = FACE_TRANS(f);
    const bool thin_aa = FACE_THIN(f) && aa;

    for (int i = first - y; i < last - y; i++) {
        left[i] = INT32_MAX; right[i] = INT32_MIN;
    }

    int32_t dz = (int32_t)lrintf(f->dzdx);

    for (int i = 0, j = n - 1; i < n; j = i++) {
        float ax = f->x[j], ay = f->y[j], bx = f->x[i], by = f->y[i];
        /* Analytic 1/16-px vertical edge coverage for near-horizontal edges (|dx/dy| > 2.25) */
        if (aa) {
            float ey_min = ay < by ? ay : by, ey_max = ay > by ? ay : by;
            if (ey_max >= (float)first - 1.0f && ey_min <= (float)last + 1.0f) {
                float adx = fabsf(bx - ax), ady = ey_max - ey_min;
                if (adx > 2.25f * ady && adx > 1e-4f)
                    mark_h_edge(f, n, ax, ay, bx, by, s, x, y, w, first, last, slot0, dz);
            }
        }
        bool reversed = ay > by;
        if (reversed) { float tx = ax; ax = bx; bx = tx; float ty = ay; ay = by; by = ty; }
        int edge_top = upper(f->ymin, mp_iceilf(ay - .5f));
        int edge_bottom = lower(f->ymax, mp_iceilf(by - .5f));
        int top = upper(first, edge_top), bottom = lower(last, edge_bottom);
        if (top >= bottom) continue;

        float inv_dy = 1.f / (by - ay);
        float dx = (bx - ax) * inv_dy;
        float abs_slope = fabsf(dx);
        /* Horizontal analytic coverage handles |dx/dy| <= 2.25; near-horizontal uses h_edge above! */
        uint8_t eslope = abs_slope <= 2.25f ? (uint8_t)(abs_slope * 2.f + .5f) : 255u;

        int advance = top - edge_top;
        int32_t pos = (int32_t)((ax + (edge_top + .5f - ay) * dx) * FP);
        int32_t step = (edge_bottom - edge_top > 1) ? (int32_t)(dx * FP) : 0;
        pos += advance * step;

        if (smode == MODE_MATCAP) {
            int i0 = reversed ? i : j, i1 = reversed ? j : i;
            float su = (f->u[i1] - f->u[i0]) * inv_dy;
            float sv = (f->v[i1] - f->v[i0]) * inv_dy;
            int32_t u  = (int32_t)((f->u[i0] + (edge_top + .5f - ay) * su) * 256.f);
            int32_t v  = (int32_t)((f->v[i0] + (edge_top + .5f - ay) * sv) * 256.f);
            int32_t du = (edge_bottom - edge_top > 1) ? (int32_t)(su * 256.f) : 0;
            int32_t dv = (edge_bottom - edge_top > 1) ? (int32_t)(sv * 256.f) : 0;
            u += advance * du; v += advance * dv;
            if (has_ao) {
                int a0 = (int)((f->color >> (i0 * 4)) & 15u);
                int a1 = (int)((f->color >> (i1 * 4)) & 15u);
                if (a0 == 15) a0 = 16;
                if (a1 == 15) a1 = 16;
                float sao = (float)(a1 - a0) * inv_dy;
                int32_t ao  = (int32_t)(((16 + a0) + (edge_top + .5f - ay) * sao) * 256.f);
                int32_t dao = (edge_bottom - edge_top > 1) ? (int32_t)(sao * 256.f) : 0;
                ao += advance * dao;
                for (int row = top - y; row < bottom - y; row++, pos += step, u += du, v += dv, ao += dao) {
                    if (pos < left[row])  { left[row] = pos;  slope_l[row] = eslope; ul[row] = u; vl[row] = v; aol[row] = ao; }
                    if (pos > right[row]) { right[row] = pos; slope_r[row] = eslope; ur[row] = u; vr[row] = v; aor[row] = ao; }
                }
            } else {
                for (int row = top - y; row < bottom - y; row++, pos += step, u += du, v += dv) {
                    if (pos < left[row])  { left[row] = pos;  slope_l[row] = eslope; ul[row] = u; vl[row] = v; }
                    if (pos > right[row]) { right[row] = pos; slope_r[row] = eslope; ur[row] = u; vr[row] = v; }
                }
            }
        } else { /* MODE_PAL */
            int i0 = reversed ? i : j, i1 = reversed ? j : i;
            float su = (f->u[i1] - f->u[i0]) * inv_dy;
            int32_t u = (int32_t)((f->u[i0] + (edge_top + .5f - ay) * su) * 256.f);
            int32_t du = (edge_bottom - edge_top > 1) ? (int32_t)(su * 256.f) : 0;
            u += advance * du;
            for (int row = top - y; row < bottom - y; row++, pos += step, u += du) {
                if (pos < left[row])  { left[row] = pos;  slope_l[row] = eslope; ul[row] = u; }
                if (pos > right[row]) { right[row] = pos; slope_r[row] = eslope; ur[row] = u; }
            }
        }
    }

    uint8_t tag = f->tag;
    const uint8_t *glass_alpha = m->glass_alpha;

    for (int yy = first; yy < last; yy++) {
        int i = yy - y;
        if (right[i] < left[i]) continue;
        int span_left = upper(0, (left[i] + 32767) >> 16);
        int span_right = lower(STAGE_W, (right[i] + 32767) >> 16);
        int rslot = slot0 + i;

        if (span_right <= span_left) {
            if (right[i] > left[i]) {
                if (thin_aa) {
                    int px = (left[i] + right[i]) >> 17;
                    if (px >= x && px < x + w) {
                        int32_t depth = (int32_t)(f->zbase + f->dzdx * (px + .5f) + f->dzdy * (yy + .5f));
                        int at = rslot * w + (px - x);
                        if (depth >= s->z[at]) {
                            unsigned cov = (unsigned)lower(31, upper(4, (right[i] - left[i]) >> 11));
                            uint16_t fc;
                            if (smode == MODE_PAL) {
                                fc = ((const uint16_t *)tex)[lower(255, upper(0, (ul[i] + ur[i]) >> 9))];
                            } else if (transparent) {
                                int ui = lower(31, upper(0, (ul[i] + ur[i]) >> 12));
                                int vi = lower(31, upper(0, (vl[i] + vr[i]) >> 12));
                                uint32_t l = ((const uint32_t *)tex)[(vi << 5) | ui];
                                fc = (uint16_t)(l | (l >> 16));
                            } else {
                                int ui = lower(63, upper(0, (ul[i] + ur[i]) >> 11));
                                int vi = lower(63, upper(0, (vl[i] + vr[i]) >> 11));
                                uint32_t l = ((const uint32_t *)tex)[(vi << 6) | ui];
                                fc = (uint16_t)(l | (l >> 16));
                            }
                            s->color[at] = blend_lanes(rgb565_lanes(s->color[at]), rgb565_lanes(fc), cov, rgb565_half_step);
                            if (cov >= 16) { s->z[at] = depth; s->tag[at] = tag; }
                        }
                    }
                } else if (aa && !transparent && span_left == span_right) {
                    int px = span_left;
                    if (px > x && px < x + w && s->sliver_count < MAX_SLIVERS) {
                        int base = ((px - 1) << 16) + 32768;
                        int pl = lower(31, upper(0, (left[i] - base) >> 11));
                        int pr = lower(31, upper(0, (right[i] - base) >> 11));
                        int32_t depth = (int32_t)(f->zbase + f->dzdx * (float)px + f->dzdy * (yy + .5f));
                        sliver_t *sl = &s->slivers[s->sliver_count++];
                        sl->depth = depth;
                        sl->r_loc = (uint16_t)((rslot << 9) | (px - 1));
                        sl->wl = (uint8_t)(((slope_l[i] < 8 ? slope_l[i] : 4u) << 5) | pl);
                        sl->wr = (uint8_t)(((slope_r[i] < 8 ? slope_r[i] : 4u) << 5) | pr);
                    }
                }
            }
            continue;
        }

        int x0 = upper(x, span_left), x1 = lower(x + w, span_right);
        int len = x1 - x0;
        if (len <= 0) continue;
        int origin_x = span_left;

        int32_t depth = (int32_t)(f->zbase + f->dzdx * (origin_x + .5f) + f->dzdy * (yy + .5f)) + (x0 - origin_x) * dz;
        int at = rslot * w + (x0 - x), end = at + len;

        if (aa) {
            uint32_t *edge_bits = s->edges[rslot];
            if (x0 == span_left && slope_l[i] < 8 && depth >= s->z[at])
                mark_edge(edge_bits, s->ct[rslot]->e_ct, left[i], slope_l[i], tag, false, depth, s->z[at]);
            if (x1 == span_right && slope_r[i] < 8 && depth + (len - 1) * dz >= s->z[end - 1])
                mark_edge(edge_bits, s->ct[rslot]->e_ct, right[i], slope_r[i], tag, true, depth + (len - 1) * dz, s->z[end - 1]);
        }

        if (smode == MODE_PAL) {
            int span_fp = right[i] - left[i];
            float inv_span = span_fp > 16 ? FP / (float)span_fp : 0.f;
            float xl = left[i] * (1.f / FP);
            float duf = (ur[i] - ul[i]) * inv_span;
            int32_t sh = (int32_t)(ul[i] + (origin_x + .5f - xl) * duf);
            int full_len = span_right - span_left;
            int32_t dsh = (full_len > 1) ? (int32_t)duf : 0;
            int32_t s0 = sh, s1 = sh + (full_len - 1) * dsh;
            if (s0 < 128 || s0 > 65150 || s1 < 128 || s1 > 65150) {
                if (s0 < 128) s0 = 128; else if (s0 > 65150) s0 = 65150;
                if (s1 < 128) s1 = 128; else if (s1 > 65150) s1 = 65150;
                sh = s0;
                dsh = (full_len > 1) ? (int32_t)((float)(s1 - s0) / (float)(full_len - 1)) : 0;
            }
            sh += (x0 - origin_x) * dsh;
            int32_t off = (dither_phase >= 0) ? ((dither_phase & 7) * 32 - 112) : (((x0 ^ yy) & 1) ? 96 : -96);
            span_pal(s->z + at, s->color + at, s->tag + at, len, depth, dz, sh, dsh, off, (const uint16_t *)tex, tag, dither_phase < 0);
            continue;
        }

        if (smode == MODE_MATCAP) {
            int span_fp = right[i] - left[i];
            float inv_span = span_fp > 16 ? FP / (float)span_fp : 0.f;
            float xl = left[i] * (1.f / FP);
            float frac0 = origin_x + .5f - xl;
            float duf = (ur[i] - ul[i]) * inv_span;
            float dvf = (vr[i] - vl[i]) * inv_span;
            int32_t u = (int32_t)(ul[i] + frac0 * duf);
            int32_t v = (int32_t)(vl[i] + frac0 * dvf);
            int full_len = span_right - span_left;
            int32_t du = (full_len > 1) ? (int32_t)duf : 0;
            int32_t dv = (full_len > 1) ? (int32_t)dvf : 0;
            /* Clamp so bilinear neighbors stay strictly inside 64x64 paint or 32x32 glass! */
            int32_t max_uv = transparent ? 63487 : 64511;
            clamp_interp(&u, &du, full_len, max_uv);
            clamp_interp(&v, &dv, full_len, max_uv);
            u += (x0 - origin_x) * du;
            v += (x0 - origin_x) * dv;

            uint32_t uv = ((uint32_t)v << 16) | (uint32_t)u;
            uint32_t duv = ((uint32_t)dv << 16) + (uint32_t)du;
            if (transparent) {
                span_glass(s->z + at, s->color + at, s->tag + at, len, depth, dz, uv, duv, (const uint32_t *)tex, glass_alpha, tag);
            } else if (has_ao) {
                float daof = (aor[i] - aol[i]) * inv_span;
                int32_t ao = (int32_t)(aol[i] + frac0 * daof);
                int32_t dao = (full_len > 1) ? (int32_t)daof : 0;
                ao += (x0 - origin_x) * dao;
                span_matcap_ao(s->z + at, s->color + at, s->tag + at, len, depth, dz, uv, duv, ao, dao, (const uint32_t *)tex, tag);
            } else {
                span_matcap(s->z + at, s->color + at, s->tag + at, len, depth, dz, uv, duv, (const uint32_t *)tex, tag);
            }
        }
    }
}

static void ground_shadow_z(const mesh_t *m, uint16_t *colors, const int32_t *zbuf, int x, int y, int w, int h)
{
    int left = upper(x, m->shadow_bounds[0]), right = lower(x + w, m->shadow_bounds[2]);
    if (left >= right) return;
    int first = upper(y, m->shadow_bounds[1]), last = lower(y + h, m->shadow_bounds[3]);
    for (int row = first; row < last; row++) {
        float vy = (m->center_y - row - .5f) / m->focal;
        float depth = (-.632f - 8.6f * m->sp) / (m->cp * vy - m->sp);
        float lateral = (m->shadow_bounds[0] + .5f - m->center_x) * depth / m->focal;
        float forward = 8.6f * m->cp + depth * (-m->sp * vy - m->cp);
        float world_x = m->cy * lateral - m->sy * forward, world_z = m->sy * lateral + m->cy * forward;
        int u = (int)((world_x / 5.1f + .5f) * SHADOW_W * FP);
        int v = (int)((world_z / 2.76f + .5f) * SHADOW_H * FP);
        int du = (int)(m->cy * depth * SHADOW_W * FP / (m->focal * 5.1f));
        int dv = (int)(m->sy * depth * SHADOW_H * FP / (m->focal * 2.76f));
        u += (left - m->shadow_bounds[0]) * du; v += (left - m->shadow_bounds[0]) * dv;
        int row_off = (row - y) * w + left - x;
        uint16_t *pixel = colors + row_off;
        const int32_t *zr = zbuf ? (zbuf + row_off) : NULL;
        for (int col = left; col < right; col++, u += du, v += dv, pixel++) {
            if (zr && *zr++) continue;
            if ((unsigned)u >= SHADOW_W * FP || (unsigned)v >= SHADOW_H * FP) continue;
            int density = m->shadow_map[(v >> 16) * SHADOW_W + (u >> 16)];
            if (!density) continue;
            *pixel = scene_dim565(*pixel, 256 - density, scene_noise_at(col + 23, row + 41));
        }
    }
}

static inline bool high_contrast_565(uint16_t a, uint16_t b)
{
    int dg = (int)((a >> 5) & 63u) - (int)((b >> 5) & 63u);
    if (dg < -6 || dg > 6) return true;
    int dr = (int)(a >> 11) - (int)(b >> 11);
    if (dr < -4 || dr > 4) return true;
    int db = (int)(a & 31u) - (int)(b & 31u);
    return db < -4 || db > 4;
}

/* Exact 4-pixel analytic oblique coverage with HP-SRAM fast-reject before single 16-bit PSRAM read! */
static void antialias_oblique_row(const uint32_t *edges, const uint16_t *e_ct,
                                           const uint8_t *tags, const int32_t *zs,
                                           int x, int width, uint16_t *dst, const uint16_t *row)
{
    memcpy(dst, row, (size_t)width * sizeof(*dst));
    int first = upper(0, x - 2), last = lower(x + width + 1, STAGE_W - 1);
    if (first >= last) return;
    unsigned start_word = (unsigned)first >> 5, end_word = (unsigned)(last - 1) >> 5;
    for (unsigned word = start_word; word <= end_word; word++) {
        uint32_t candidates = edges[word];
        if (!candidates) continue;
        if (word == start_word) candidates &= ~0u << (first & 31);
        if (word == end_word) candidates &= ~0u >> (31 - ((last - 1) & 31));
        while (candidates) {
            int loc = (int)(word * 32 + ctz32(candidates)), i = loc - x;
            candidates &= candidates - 1;
            uint16_t a = row[i], b = row[i + 1];
            if (a == b) continue;
            uint8_t tl = tags[i], tr = tags[i + 1];
            int32_t dz = zs[i] - zs[i + 1];
            /* Reject 80% of internal seams using HP SRAM ONLY before touching PSRAM e_ct! */
            if (tl == tr && dz > -1500000 && dz < 1500000 && !high_contrast_565(a, b)) continue;
            uint16_t ct = e_ct[loc];
            uint8_t et = (uint8_t)(ct >> 8);
            if (tl != tr) {
                if (dz > 1500000) {
                    if (et != tl) continue;
                } else if (dz < -1500000) {
                    if (et != tr) continue;
                } else {
                    if (et != tl && et != tr) continue;
                }
            } else {
                if (et != tl) continue;
            }
            uint32_t cov = oblique_coverage[ct & 255u];
            uint32_t left_color = rgb565_lanes(a), right_color = rgb565_lanes(b);
            unsigned wl = cov & 31u, wr = (cov >> 5) & 31u;
            if (wl && (unsigned)i < (unsigned)width)
                dst[i] = blend_lanes(rgb565_lanes(dst[i]), right_color, wl, rgb565_half_step);
            if (wr && (unsigned)(i + 1) < (unsigned)width)
                dst[i + 1] = blend_lanes(rgb565_lanes(dst[i + 1]), left_color, wr, rgb565_half_step);
            if (cov >> 10) {
                unsigned ol = (cov >> 10) & 31u, or_ = cov >> 15;
                if (ol && (unsigned)(i - 1) < (unsigned)width && tags[i - 1] == tl)
                    dst[i - 1] = blend_lanes(rgb565_lanes(dst[i - 1]), right_color, ol, rgb565_half_step);
                if (or_ && (unsigned)(i + 2) < (unsigned)width && tags[i + 2] == tr)
                    dst[i + 2] = blend_lanes(rgb565_lanes(dst[i + 2]), left_color, or_, rgb565_half_step);
            }
        }
    }
}

/* Exact 1/32-px analytic vertical coverage with HP-SRAM fast-reject before single 16-bit PSRAM read! */
static void apply_analytic_v_edge(const uint32_t *h_bot_e, const uint32_t *h_top_e,
                                           const uint16_t *h_bot_ct, const uint16_t *h_top_ct,
                                           const uint8_t *tag_top, const uint8_t *tag_bot,
                                           const int32_t *z_top, const int32_t *z_bot,
                                           int raw_x, int x, int w, bool bottom_side,
                                           const uint16_t *raw_top, const uint16_t *raw_bot, uint16_t *dst)
{
    int end_x = x + w;
    unsigned start_word = (unsigned)x >> 5, end_word = (unsigned)(end_x - 1) >> 5;
    for (unsigned word = start_word; word <= end_word; word++) {
        uint32_t hb = h_bot_e[word], ht = h_top_e[word];
        uint32_t cand = hb | ht;
        if (!cand) continue;
        if (word == start_word) cand &= ~0u << (x & 31);
        if (word == end_word) cand &= ~0u >> (31 - ((end_x - 1) & 31));
        while (cand) {
            int col = (int)(word * 32 + ctz32(cand));
            uint32_t bit = 1u << (col & 31);
            cand &= cand - 1;
            int roff = col - raw_x;
            uint16_t ct = raw_top[roff], cb = raw_bot[roff];
            if (ct == cb) continue;
            uint8_t tt = tag_top[roff], tb = tag_bot[roff];
            int32_t zt = z_top[roff], zb = z_bot[roff];
            if (tt == tb && (zt - zb) > -1500000 && (zt - zb) < 1500000 && !high_contrast_565(ct, cb)) continue;
            uint8_t enc;
            if (zt > zb) {
                if (!(hb & bit)) continue;
                uint16_t pk = h_bot_ct[col];
                if ((uint8_t)(pk >> 8) != tt) continue;
                enc = (uint8_t)pk;
            } else if (zb > zt) {
                if (!(ht & bit)) continue;
                uint16_t pk = h_top_ct[col];
                if ((uint8_t)(pk >> 8) != tb) continue;
                enc = (uint8_t)pk;
            } else {
                uint16_t pk;
                if ((hb & bit) && (uint8_t)((pk = h_bot_ct[col]) >> 8) == tt) enc = (uint8_t)pk;
                else if ((ht & bit) && (uint8_t)((pk = h_top_ct[col]) >> 8) == tb) enc = (uint8_t)pk;
                else continue;
            }
            uint32_t cov = oblique_coverage[enc];
            unsigned wt = bottom_side ? ((cov >> 5) & 31u) : (cov & 31u);
            if (!wt) continue;
            int di = col - x;
            uint16_t cur = dst[di], oth = bottom_side ? ct : cb;
            if (cur != oth)
                dst[di] = blend_lanes(rgb565_lanes(cur), rgb565_lanes(oth), wt, rgb565_half_step);
        }
    }
}

static void rasterize_rows(const mesh_t *m, strip_t *s, int raw_x, int ry, int rw, int rows,
                           int slot0, bool aa)
{
    for (int off = 0; off < rows; ) {
        int gy = ry + off;
        int bin = gy / BIN_HEIGHT;
        int chunk = lower(rows - off, (bin + 1) * BIN_HEIGHT - gy);
        int s0 = slot0 + off;
        uint16_t b_start = m->bin_offset[bin], b_op_end = m->bin_opaque_end[bin], b_end = m->bin_offset[bin + 1];
        bool has_faces = (b_end > b_start);

        if (has_faces || aa) memset(s->z + s0 * rw, 0, (size_t)(chunk * rw) * sizeof(int32_t));
        if (aa) {
            memset(s->tag + s0 * rw, 0, (size_t)(chunk * rw) * sizeof(uint8_t));
            memset(s->edges[s0], 0, (size_t)chunk * sizeof(s->edges[0]));
            memset(s->h_bot_edge[s0], 0, (size_t)chunk * sizeof(s->h_bot_edge[0]));
            memset(s->h_top_edge[s0], 0, (size_t)chunk * sizeof(s->h_top_edge[0]));
        }

        for (int i = 0; i < chunk; i++)
            memcpy(s->color + (s0 + i) * rw, m->bg + (gy + i) * STAGE_W + raw_x, (size_t)rw * sizeof(uint16_t));

        /* 1. Draw opaque geometry first so Early-Z skips occluded shadow/light pixels! */
        s->sliver_count = 0;
        const uint16_t *indices = m->bin_faces;
        for (uint16_t j = b_start; j < b_op_end; j++)
            draw_face(m, &m->faces[indices[j]], s, raw_x, gy, rw, chunk, s0, aa, m->dither_phase);
        /* 1b. Resolve sub-pixel grazing silhouette slivers order-independently against final Z! */
        if (aa && s->sliver_count) {
            for (unsigned k = 0; k < s->sliver_count; k++) {
                const sliver_t *sl = &s->slivers[k];
                int r = sl->r_loc >> 9;
                int loc = sl->r_loc & 511;
                int idx = r * rw + (loc - raw_x);
                int32_t zL = s->z[idx], zR = s->z[idx + 1];
                if (zL == zR) continue;
                uint32_t *eb = s->edges[r];
                uint32_t bit = 1u << (loc & 31);
                uint16_t *ct = &s->ct[r]->e_ct[loc];
                if (zL > zR) {
                    if (sl->depth >= zR && sl->depth >= zL - 2500000) {
                        if (!(eb[loc >> 5] & bit) || (sl->wr & 31u) > (*ct & 31u)) {
                            eb[loc >> 5] |= bit;
                            *ct = (uint16_t)(((unsigned)s->tag[idx] << 8) | sl->wr);
                        }
                    }
                } else {
                    if (sl->depth >= zL && sl->depth >= zR - 2500000) {
                        if (!(eb[loc >> 5] & bit) || (sl->wl & 31u) < (*ct & 31u)) {
                            eb[loc >> 5] |= bit;
                            *ct = (uint16_t)(((unsigned)s->tag[idx + 1] << 8) | sl->wl);
                        }
                    }
                }
            }
        }

        /* 2. Draw floor contact shadow & welcome/headlamp pools ONLY on visible floor pixels (z == 0)! */
        if (m->car) {
            const int32_t *zptr = has_faces ? (s->z + s0 * rw) : NULL;
            ground_shadow_z(m, s->color + s0 * rw, zptr, raw_x, gy, rw, chunk);
            car_lighting_draw_z(&m->illumination, raw_x, gy, rw, chunk, s->color + s0 * rw, zptr, rw);
        }

        /* 3. Draw back-to-front translucent glass OVER interior & visible floor! */
        for (uint16_t j = b_op_end; j < b_end; j++)
            draw_face(m, &m->faces[indices[j]], s, raw_x, gy, rw, chunk, s0, aa, m->dither_phase);
        off += chunk;
    }
}

static void resolve_strip_aa(const mesh_t *m, strip_t *s, int raw_x, int rw, int buf_y,
                                      int x, int w, int ready_top, int ready_end, int y,
                                      uint16_t *pixels, int stride)
{
    int raw_right = raw_x + rw;
    int left = x - raw_x;

    int scan_l = upper(raw_x, m->face_bounds[0] - 2);
    int scan_r = lower(raw_right, m->face_bounds[2] + 2);
    if (scan_l >= scan_r || ready_end <= m->face_bounds[1] - 1 || ready_top >= m->face_bounds[3] + 1) {
        for (int gy = ready_top; gy < ready_end; gy++) {
            int r = gy - buf_y;
            memcpy(pixels + (gy - y) * stride, s->color + r * rw + left, (size_t)w * sizeof(uint16_t));
        }
        return;
    }

    for (int gy = ready_top; gy < ready_end; gy++) {
        int r = gy - buf_y;
        uint16_t *dst = pixels + (gy - y) * stride;
        antialias_oblique_row(s->edges[r], s->ct[r]->e_ct,
                              s->tag + r * rw + left, s->z + r * rw + left,
                              x, w, dst, s->color + r * rw + left);
        if (gy > 0)
            apply_analytic_v_edge(s->h_bot_edge[r - 1], s->h_top_edge[r],
                                  s->ct[r - 1]->h_bot_ct, s->ct[r]->h_top_ct,
                                  s->tag + (r - 1) * rw, s->tag + r * rw,
                                  s->z + (r - 1) * rw, s->z + r * rw,
                                  raw_x, x, w, true,
                                  s->color + (r - 1) * rw, s->color + r * rw, dst);
        if (gy + 1 < STAGE_H)
            apply_analytic_v_edge(s->h_bot_edge[r], s->h_top_edge[r + 1],
                                  s->ct[r]->h_bot_ct, s->ct[r + 1]->h_top_ct,
                                  s->tag + r * rw, s->tag + (r + 1) * rw,
                                  s->z + r * rw, s->z + (r + 1) * rw,
                                  raw_x, x, w, false,
                                  s->color + r * rw, s->color + (r + 1) * rw, dst);
    }
}

static void draw_band(mesh_t *m, strip_t *s, int x, int y, int w, int h, uint16_t *pixels, int stride)
{
    ensure_bins(m);
    bool aa = m->edge_aa;
    if (!aa) {
        for (int yy = y; yy < y + h; ) {
            int bin = yy / BIN_HEIGHT;
            int rows = lower(STRIP, lower(y + h - yy, (bin + 1) * BIN_HEIGHT - yy));
            rasterize_rows(m, s, x, yy, w, rows, 0, false);
            for (int i = 0; i < rows; i++)
                memcpy(pixels + (yy - y + i) * stride, s->color + i * w, (size_t)w * sizeof(uint16_t));
            yy += rows;
        }
        return;
    }

    if (!s->ct[0]) {
        for (int i = 0; i < STRIP; ++i) s->ct[i] = &s->coverage[i];
    }
    int raw_x = upper(0, x - HALO_X);
    int raw_right = lower(STAGE_W, x + w + HALO_X);
    int rw = raw_right - raw_x;
    int raw_start = upper(0, y - 1);
    int raw_end = lower(STAGE_H, y + h + 1);

    int next_raw = raw_start;
    int buf_y = raw_start;
    int buf_h = 0;
    int emitted_y = y;

    while (next_raw < raw_end) {
        if (buf_h >= 2) {
            int keep = 2;
            int src0 = buf_h - keep;
            memmove(s->z, s->z + src0 * rw, (size_t)(keep * rw) * sizeof(int32_t));
            memmove(s->color, s->color + src0 * rw, (size_t)(keep * rw) * sizeof(uint16_t));
            memmove(s->tag, s->tag + src0 * rw, (size_t)(keep * rw) * sizeof(uint8_t));
            memcpy(s->edges[1], s->edges[buf_h - 1], sizeof(s->edges[0]));
            memmove(s->h_bot_edge, s->h_bot_edge + src0, (size_t)keep * sizeof(s->h_bot_edge[0]));
            memmove(s->h_top_edge, s->h_top_edge + src0, (size_t)keep * sizeof(s->h_top_edge[0]));
            for (int i = 0; i < keep; ++i) {
                coverage_row_t *old = s->ct[i];
                s->ct[i] = s->ct[src0 + i];
                s->ct[src0 + i] = old;
            }
            buf_y += src0;
            buf_h = keep;
        }
        int bin = next_raw / BIN_HEIGHT;
        int bin_rem = (bin + 1) * BIN_HEIGHT - next_raw;
        int add = lower(STRIP - buf_h, raw_end - next_raw);
        if (buf_h > 0 || (bin_rem >= 3 && bin_rem < add)) add = lower(add, bin_rem);
        rasterize_rows(m, s, raw_x, next_raw, rw, add, buf_h, true);
        next_raw += add;
        buf_h += add;

        int ready_top = upper(emitted_y, buf_y + (buf_y > 0 ? 1 : 0));
        int ready_end = lower(y + h, buf_y + buf_h - (buf_y + buf_h < STAGE_H ? 1 : 0));
        if (ready_top < ready_end) {
            resolve_strip_aa(m, s, raw_x, rw, buf_y, x, w, ready_top, ready_end, y, pixels, stride);
            emitted_y = ready_end;
        }
    }
}

#ifdef ESP_PLATFORM
static int split_band(const mesh_t *m, int y, int height)
{
    int end = y + height;
    int sh_y0 = m->car ? m->shadow_bounds[1] : STAGE_H;
    int sh_y1 = m->car ? m->shadow_bounds[3] : 0;
    uint32_t work = 0;
    for (int row = y; row < end; ) {
        int bin = row / BIN_HEIGHT, next = lower(end, (bin + 1) * BIN_HEIGHT);
        uint32_t extra = (row < sh_y1 && next > sh_y0) ? 900u : 0u;
        work += (uint32_t)(next - row) * (256u + m->bin_work[bin] + extra);
        row = next;
    }
    /* Give Core 0 51% on car for near-exact dual-core balance */
    uint32_t remaining = m->car ? ((work * 51u) / 100u) : (work / 2u);
    for (int row = y; row < end; ) {
        int bin = row / BIN_HEIGHT, next = lower(end, (bin + 1) * BIN_HEIGHT);
        uint32_t extra = (row < sh_y1 && next > sh_y0) ? 900u : 0u;
        uint32_t per_row = 256u + m->bin_work[bin] + extra;
        uint32_t cost = (uint32_t)(next - row) * per_row;
        if (remaining <= cost) {
            int split = row - y + (int)((remaining + per_row / 2) / per_row);
            return upper(1, lower(height - 1, split));
        }
        remaining -= cost;
        row = next;
    }
    return height / 2;
}

static void render_worker(void *context)
{
    mesh_t *m = context;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (m->job_kind == 0) {
            draw_band(m, m->second_strip, m->band.x, m->band.y, m->band.w, m->band.h,
                      m->band.pixels, m->band.stride);
        } else {
            m->half_job.fn(m->sub_mesh, 1, m->half_job.ctx);
        }
        xSemaphoreGive(m->done);
    }
}

static void start_render_worker(mesh_t *m)
{
    m->worker_checked = true;
    m->second_strip = mesh_alloc(sizeof(strip_t));
    m->sub_mesh = mesh_alloc(sizeof(mesh_t));
    m->done = xSemaphoreCreateBinary();
    if (m->second_strip && m->done &&
        xTaskCreatePinnedToCoreWithCaps(render_worker, "mp_3d", 5120, m, uxTaskPriorityGet(NULL),
                                       &m->worker, 1 - xPortGetCoreID(),
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return;
    free(m->second_strip);
    free(m->sub_mesh);
    if (m->done) vSemaphoreDelete(m->done);
    m->second_strip = NULL;
    m->sub_mesh = NULL;
    m->done = NULL;
    m->worker = NULL;
}
#endif

void mesh_run_halves(mesh_t *m, mesh_half_fn_t fn, void *ctx)
{
#ifdef ESP_PLATFORM
    if (!m->worker_checked) start_render_worker(m);
    if (m->worker && m->sub_mesh) {
        m->face_cap = SUB_BASE;
        mesh_t *sub = m->sub_mesh;
        reset_faces(sub);
        sub->faces = m->faces;
        sub->face_base = SUB_BASE;
        sub->face_cap = FACE_LIMIT - SUB_BASE;
        sub->paint_matcap = m->paint_matcap;
        sub->glass_matcap = m->glass_matcap;
        sub->palettes = m->palettes;
        sub->palette_count = m->palette_count;
        sub->car = m->car;
        sub->cy = m->cy; sub->sy = m->sy;
        sub->cp = m->cp; sub->sp = m->sp;
        sub->focal = m->focal;
        sub->center_x = m->center_x; sub->center_y = m->center_y;

        m->job_kind = 1;
        m->half_job.fn = fn;
        m->half_job.ctx = ctx;
        xTaskNotifyGive(m->worker);
        fn(m, 0, ctx);
        xSemaphoreTake(m->done, portMAX_DELAY);

        if (m->overflow || sub->overflow) {
            /* A very uneven view can still fit in the unsplit buffer. */
            reset_faces(m);
            fn(m, 0, ctx);
            fn(m, 1, ctx);
            return;
        }
        m->sub_count = sub->count;
        if (sub->count > 0) {
            memcpy(m->f_bins + SUB_BASE, sub->f_bins + SUB_BASE, (size_t)sub->count * sizeof(uint16_t));
            m->face_bounds[0] = lower(m->face_bounds[0], sub->face_bounds[0]);
            m->face_bounds[1] = lower(m->face_bounds[1], sub->face_bounds[1]);
            m->face_bounds[2] = upper(m->face_bounds[2], sub->face_bounds[2]);
            m->face_bounds[3] = upper(m->face_bounds[3], sub->face_bounds[3]);
            for (int b = 0; b < BIN_COUNT; b++) {
                m->bin_count[b] += sub->bin_count[b];
                m->bin_work[b] += sub->bin_work[b];
            }
            for (unsigned g = 0; g < sub->glass_count && m->glass_count < GLASS_LIMIT; g++) {
                m->glass_idx[m->glass_count] = sub->glass_idx[g];
                m->glass_depth[m->glass_count] = sub->glass_depth[g];
                m->glass_count++;
            }
        }
        return;
    }
    m->face_cap = FACE_LIMIT;
#endif
    fn(m, 0, ctx);
    fn(m, 1, ctx);
}

void mesh_draw(mesh_t *m, int x, int y, int w, int h, uint16_t *pixels, int stride)
{
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > STAGE_W || y + h > STAGE_H || stride < w) return;
#ifdef ESP_PLATFORM
    if (!m->worker_checked) start_render_worker(m);
    ensure_bins(m);
    if (m->worker && h >= 8 && w * h >= 1500) {
        int split = split_band(m, y, h);
        m->job_kind = 0;
        m->band.x = x; m->band.y = y + split; m->band.w = w; m->band.h = h - split;
        m->band.pixels = pixels + split * stride; m->band.stride = stride;
        xTaskNotifyGive(m->worker);
        draw_band(m, m->strip, x, y, w, split, pixels, stride);
        xSemaphoreTake(m->done, portMAX_DELAY);
        return;
    }
#else
    ensure_bins(m);
#endif
    draw_band(m, m->strip, x, y, w, h, pixels, stride);
}

void mesh_bounds(const mesh_t *m, int r[4])
{
    r[0] = STAGE_W; r[1] = STAGE_H; r[2] = 0; r[3] = 0;
    if (m->car) {
        memcpy(r, m->shadow_bounds, sizeof(m->shadow_bounds));
        int light[4];
        if (car_lighting_bounds(&m->illumination, light)) {
            r[0] = lower(r[0], light[0]); r[1] = lower(r[1], light[1]);
            r[2] = upper(r[2], light[2] + 1); r[3] = upper(r[3], light[3] + 1);
        }
    } else {
        memcpy(r, m->cube_shadow_bounds, sizeof(m->cube_shadow_bounds));
    }
    if (m->count || m->sub_count) {
        int pad_x = 2, pad_y = 2;
        r[0] = lower(r[0], upper(0, m->face_bounds[0] - pad_x));
        r[1] = lower(r[1], upper(0, m->face_bounds[1] - pad_y));
        r[2] = upper(r[2], lower(STAGE_W, m->face_bounds[2] + pad_x));
        r[3] = upper(r[3], lower(STAGE_H, m->face_bounds[3] + pad_y));
    }
}

car_part_t mesh_pick(const mesh_t *m, int x, int y)
{
    if (!m->car || x < 0 || x >= STAGE_W || y < 0 || y >= STAGE_H) return CAR_NONE;
    ensure_bins((mesh_t *)m);
    float sx = x + .5f, sy = y + .5f, nearest = 0.f;
    car_part_t hit = CAR_NONE;
    int bin = y / BIN_HEIGHT;
    uint16_t b0 = m->bin_offset[bin], b1 = m->bin_offset[bin + 1];
    for (uint16_t i = b0; i < b1; i++) {
        const face_t *f = &m->faces[m->bin_faces[i]];
        if (x < (int)f->xmin2 * 2 || x >= (int)f->xmax2 * 2 || y < f->ymin || y >= f->ymax) continue;
        int n = FACE_COUNT(f);
        float left = 1.e10f, right = -1.e10f;
        for (int a = 0, b = n - 1; a < n; b = a++) {
            float vx = f->x[a], vy = f->y[a], ux = f->x[b], uy = f->y[b];
            if ((vy > sy) == (uy > sy)) continue;
            float t = (sy - uy) / (vy - uy);
            float edge = ux + (vx - ux) * t;
            if (edge < left)  left = edge;
            if (edge > right) right = edge;
        }
        if (sx < left || sx >= right) continue;
        float depth = f->zbase + f->dzdx * sx + f->dzdy * sy;
        if (depth >= nearest) {
            nearest = depth;
            hit = (car_part_t)f->part;
        }
    }
    return hit;
}
