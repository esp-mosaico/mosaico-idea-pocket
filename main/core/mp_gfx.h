// SPDX-License-Identifier: Apache-2.0
/**
 * High-speed pure-float / integer 480x480 RGB565 anti-aliased 2D renderer.
 * Zero soft-float double symbols; 4-px aligned dirty tracking for CO5300.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t x0;
    int16_t y0;
    int16_t x1;
    int16_t y1;
} mp_rect_t;

typedef struct {
    uint16_t *pixels;
    int16_t width;
    int16_t height;
    mp_rect_t clip;
    bool dirty_valid;
    bool preserved; /* True only when pixels still hold the exact previous clean frame of this app. */
    bool no_change; /* Set by an app when it intentionally skipped drawing because pixels are unchanged. */
    mp_rect_t dirty;
} mp_canvas_t;

/* Fast LUT trig & float helpers (zero double, zero libm sinf/floorf traps) */
float mp_sinf(float radians);
float mp_cosf(float radians);
float mp_atan2f(float y, float x);

static inline int mp_clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float mp_clampf(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;
    if (v > hi) return hi;
    return v;
}

static inline int mp_ifloorf(float x)
{
    int i = (int)x;
    return (x < (float)i) ? (i - 1) : i;
}

static inline int mp_iceilf(float x)
{
    int i = (int)x;
    return (x > (float)i) ? (i + 1) : i;
}

static inline float mp_sqrtf(float x)
{
    return (!(x > 0.0f)) ? 0.0f : __builtin_sqrtf(x);
}

static inline uint16_t mp_blend565(uint16_t dst, uint16_t src, uint8_t alpha)
{
    if (alpha >= 252u) return src;
    if (alpha <= 3u) return dst;
    uint32_t a = ((uint32_t)alpha + 4u) >> 3; /* 1..31 */
    uint32_t ia = 32u - a;
    uint32_t s = ((uint32_t)src | ((uint32_t)src << 16)) & 0x07E0F81Fu;
    uint32_t d = ((uint32_t)dst | ((uint32_t)dst << 16)) & 0x07E0F81Fu;
    uint32_t res = ((s * a + d * ia) >> 5) & 0x07E0F81Fu;
    return (uint16_t)(res | (res >> 16));
}

uint16_t mp_lerp_rgb(uint32_t rgb_a, uint32_t rgb_b, uint8_t t);
uint32_t mp_hsv_to_rgb888(float h_deg, float s, float v);

/* Canvas setup & clipping */
void mp_canvas_init(mp_canvas_t *c, uint16_t *pixels, int16_t w, int16_t h);
void mp_canvas_reset_clip(mp_canvas_t *c);
void mp_canvas_set_clip(mp_canvas_t *c, int x, int y, int w, int h);
void mp_canvas_mark_dirty(mp_canvas_t *c, int x, int y, int w, int h);
void mp_canvas_clear_dirty(mp_canvas_t *c);
void mp_canvas_clear(mp_canvas_t *c, uint16_t color);

/* Pixel & primitive drawing */
void mp_gfx_pixel(mp_canvas_t *c, int x, int y, uint16_t color, uint8_t alpha);
void mp_gfx_fill_rect(mp_canvas_t *c, int x, int y, int w, int h, uint16_t color);
void mp_gfx_fill_rect_a(mp_canvas_t *c, int x, int y, int w, int h, uint16_t color, uint8_t alpha);
void mp_gfx_hline(mp_canvas_t *c, int x, int y, int w, uint16_t color, uint8_t alpha);
void mp_gfx_vline(mp_canvas_t *c, int x, int y, int h, uint16_t color, uint8_t alpha);
void mp_gfx_dim_rect(mp_canvas_t *c, int x, int y, int w, int h, uint8_t dim_alpha);

void mp_gfx_fill_round_rect(mp_canvas_t *c, int x, int y, int w, int h, int r, uint16_t color);
void mp_gfx_fill_round_rect_a(mp_canvas_t *c, int x, int y, int w, int h, int r, uint16_t color, uint8_t alpha);
void mp_gfx_stroke_round_rect(mp_canvas_t *c, int x, int y, int w, int h, int r, int thickness, uint16_t color, uint8_t alpha);

void mp_gfx_fill_circle(mp_canvas_t *c, float cx, float cy, float r, uint16_t color, uint8_t alpha);
void mp_gfx_stroke_circle(mp_canvas_t *c, float cx, float cy, float r, float thickness, uint16_t color, uint8_t alpha);
void mp_gfx_arc(mp_canvas_t *c, float cx, float cy, float r, float thickness,
                float start_deg, float sweep_deg, uint16_t color, uint8_t alpha);

void mp_gfx_line(mp_canvas_t *c, float x0, float y0, float x1, float y1,
                 float thickness, uint16_t color, uint8_t alpha);
void mp_gfx_fill_tri(mp_canvas_t *c, float x0, float y0, float x1, float y1,
                     float x2, float y2, uint16_t color, uint8_t alpha);
void mp_gfx_fill_vgrad_round_rect(mp_canvas_t *c, int x, int y, int w, int h, int r,
                                  uint32_t top_rgb, uint32_t bot_rgb);

/* Blit RGB565 image (for live camera frames / thumbnails) */
void mp_gfx_blit_rgb565_fit(mp_canvas_t *c, int dst_x, int dst_y, int dst_w, int dst_h,
                            const uint16_t *src, int src_w, int src_h);
void mp_gfx_blit_rgb565_fit_ex(mp_canvas_t *c, int dst_x, int dst_y, int dst_w, int dst_h,
                               const uint16_t *src, int src_w, int src_h, bool mirror_x);

/* 4-bit alpha glyph blit */
void mp_gfx_blit_alpha4(mp_canvas_t *c, int dst_x, int dst_y,
                        const uint8_t *alpha4, int gw, int gh, uint16_t color, uint8_t alpha);

/* A nonzero rle_size selects row-encoded A4 masks with an 8-bit width. */
void mp_gfx_blit_alpha4_ex(mp_canvas_t *c, int dst_x, int dst_y, const uint8_t *alpha4,
                           int gw, int gh, uint16_t color, uint8_t alpha, size_t rle_size);

/* 8-bit A8 atlas glyph blit with exact 1:1 fast path and 2x2 bilinear scaling */
void mp_gfx_blit_alpha8_scaled(mp_canvas_t *c, int dst_x, int dst_y, int dst_w, int dst_h,
                               const uint8_t *alpha8_origin, int src_stride,
                               int src_w, int src_h, uint16_t color, uint8_t alpha);

#ifdef __cplusplus
}
#endif
