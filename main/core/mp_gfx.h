// SPDX-License-Identifier: Apache-2.0
/**
 * Thin compatibility wrapper forwarding to SDK `mosaico_gfx.h`
 * (`components/mosaico_gfx`).
 */
#pragma once

#include "mosaico_gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef mosaico_gfx_rect_t mp_rect_t;
typedef mosaico_canvas_t mp_canvas_t;

static inline float mp_sinf(float radians) { return mosaico_sinf(radians); }
static inline float mp_cosf(float radians) { return mosaico_cosf(radians); }
static inline float mp_atan2f(float y, float x) { return mosaico_atan2f(y, x); }
static inline int mp_clampi(int v, int lo, int hi) { return mosaico_clampi(v, lo, hi); }
static inline float mp_clampf(float v, float lo, float hi) { return mosaico_clampf(v, lo, hi); }
static inline int mp_ifloorf(float x) { return mosaico_ifloorf(x); }
static inline int mp_iceilf(float x) { return mosaico_iceilf(x); }
static inline float mp_sqrtf(float x) { return mosaico_sqrtf(x); }
static inline uint16_t mp_blend565(uint16_t dst, uint16_t src, uint8_t alpha)
{
    return mosaico_blend565(dst, src, alpha);
}
static inline uint16_t mp_lerp_rgb(uint32_t rgb_a, uint32_t rgb_b, uint8_t t)
{
    return mosaico_lerp_rgb(rgb_a, rgb_b, t);
}
static inline uint32_t mp_hsv_to_rgb888(float h_deg, float s, float v)
{
    return mosaico_hsv_to_rgb888(h_deg, s, v);
}

static inline void mp_canvas_init(mp_canvas_t *c, uint16_t *pixels, int16_t w, int16_t h)
{
    mosaico_canvas_init(c, pixels, w, h);
}
static inline void mp_canvas_reset_clip(mp_canvas_t *c) { mosaico_canvas_reset_clip(c); }
static inline void mp_canvas_set_clip(mp_canvas_t *c, int x, int y, int w, int h)
{
    mosaico_canvas_set_clip(c, x, y, w, h);
}
static inline void mp_canvas_mark_dirty(mp_canvas_t *c, int x, int y, int w, int h)
{
    mosaico_canvas_mark_dirty(c, x, y, w, h);
}
static inline void mp_canvas_clear_dirty(mp_canvas_t *c) { mosaico_canvas_clear_dirty(c); }
static inline void mp_canvas_clear(mp_canvas_t *c, uint16_t color) { mosaico_canvas_clear(c, color); }

static inline void mp_gfx_pixel(mp_canvas_t *c, int x, int y, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_pixel(c, x, y, color, alpha);
}
static inline void mp_gfx_fill_rect(mp_canvas_t *c, int x, int y, int w, int h, uint16_t color)
{
    mosaico_gfx_fill_rect(c, x, y, w, h, color);
}
static inline void mp_gfx_fill_rect_a(mp_canvas_t *c, int x, int y, int w, int h,
                                      uint16_t color, uint8_t alpha)
{
    mosaico_gfx_fill_rect_a(c, x, y, w, h, color, alpha);
}
static inline void mp_gfx_hline(mp_canvas_t *c, int x, int y, int w, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_hline(c, x, y, w, color, alpha);
}
static inline void mp_gfx_vline(mp_canvas_t *c, int x, int y, int h, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_vline(c, x, y, h, color, alpha);
}
static inline void mp_gfx_dim_rect(mp_canvas_t *c, int x, int y, int w, int h, uint8_t dim_alpha)
{
    mosaico_gfx_dim_rect(c, x, y, w, h, dim_alpha);
}
static inline void mp_gfx_fill_round_rect(mp_canvas_t *c, int x, int y, int w, int h, int r,
                                          uint16_t color)
{
    mosaico_gfx_fill_round_rect(c, x, y, w, h, r, color);
}
static inline void mp_gfx_fill_round_rect_a(mp_canvas_t *c, int x, int y, int w, int h, int r,
                                            uint16_t color, uint8_t alpha)
{
    mosaico_gfx_fill_round_rect_a(c, x, y, w, h, r, color, alpha);
}
static inline void mp_gfx_stroke_round_rect(mp_canvas_t *c, int x, int y, int w, int h, int r,
                                            int thickness, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_stroke_round_rect(c, x, y, w, h, r, thickness, color, alpha);
}
static inline void mp_gfx_fill_circle(mp_canvas_t *c, float cx, float cy, float r,
                                      uint16_t color, uint8_t alpha)
{
    mosaico_gfx_fill_circle(c, cx, cy, r, color, alpha);
}
static inline void mp_gfx_stroke_circle(mp_canvas_t *c, float cx, float cy, float r,
                                        float thickness, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_stroke_circle(c, cx, cy, r, thickness, color, alpha);
}
static inline void mp_gfx_arc(mp_canvas_t *c, float cx, float cy, float r, float thickness,
                              float start_deg, float sweep_deg, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_arc(c, cx, cy, r, thickness, start_deg, sweep_deg, color, alpha);
}
static inline void mp_gfx_line(mp_canvas_t *c, float x0, float y0, float x1, float y1,
                               float thickness, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_line(c, x0, y0, x1, y1, thickness, color, alpha);
}
static inline void mp_gfx_fill_tri(mp_canvas_t *c, float x0, float y0, float x1, float y1,
                                   float x2, float y2, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_fill_tri(c, x0, y0, x1, y1, x2, y2, color, alpha);
}
static inline void mp_gfx_fill_vgrad_round_rect(mp_canvas_t *c, int x, int y, int w, int h, int r,
                                                uint32_t top_rgb, uint32_t bot_rgb)
{
    mosaico_gfx_fill_vgrad_round_rect(c, x, y, w, h, r, top_rgb, bot_rgb);
}
static inline void mp_gfx_blit_rgb565_fit(mp_canvas_t *c, int dst_x, int dst_y,
                                          int dst_w, int dst_h,
                                          const uint16_t *src, int src_w, int src_h)
{
    mosaico_gfx_blit_rgb565_fit(c, dst_x, dst_y, dst_w, dst_h, src, src_w, src_h);
}
static inline void mp_gfx_blit_rgb565_fit_ex(mp_canvas_t *c, int dst_x, int dst_y,
                                             int dst_w, int dst_h,
                                             const uint16_t *src, int src_w, int src_h,
                                             bool mirror_x)
{
    mosaico_gfx_blit_rgb565_fit_ex(c, dst_x, dst_y, dst_w, dst_h, src, src_w, src_h, mirror_x);
}
static inline void mp_gfx_blit_alpha4(mp_canvas_t *c, int dst_x, int dst_y,
                                      const uint8_t *alpha4, int gw, int gh,
                                      uint16_t color, uint8_t alpha)
{
    mosaico_gfx_blit_alpha4(c, dst_x, dst_y, alpha4, gw, gh, color, alpha);
}
static inline void mp_gfx_blit_alpha4_ex(mp_canvas_t *c, int dst_x, int dst_y,
                                         const uint8_t *alpha4, int gw, int gh,
                                         uint16_t color, uint8_t alpha, size_t rle_size)
{
    mosaico_gfx_blit_alpha4_ex(c, dst_x, dst_y, alpha4, gw, gh, color, alpha, rle_size);
}
static inline void mp_gfx_blit_alpha8_scaled(mp_canvas_t *c, int dst_x, int dst_y,
                                             int dst_w, int dst_h,
                                             const uint8_t *alpha8_origin, int src_stride,
                                             int src_w, int src_h,
                                             uint16_t color, uint8_t alpha)
{
    mosaico_gfx_blit_alpha8_scaled(c, dst_x, dst_y, dst_w, dst_h, alpha8_origin,
                                   src_stride, src_w, src_h, color, alpha);
}

#ifdef __cplusplus
}
#endif
