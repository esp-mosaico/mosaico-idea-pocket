// SPDX-License-Identifier: Apache-2.0
/**
 * Pre-baked 4-bit anti-aliased UTF-8 font engine.
 * Zero runtime FreeType stack hazard; exact Mosaico Display + Mosaico Text + CJK.
 */
#pragma once

#include "mp_gfx.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_FONT_SM = 0,     /* 18px Inter + CJK (labels, captions, icon names) */
    MP_FONT_BODY,       /* 24px Inter + CJK (nav title, secondary values, body) */
    MP_FONT_LG,         /* 30px Inter + CJK (list row primary, buttons) */
    MP_FONT_DISP_24,    /* Legacy ID sharing the 24px body face */
    MP_FONT_DISP_48,    /* 48px Archivo Extended (clocks, BPM, scores) */
    MP_FONT_DISP_80,    /* 80px Archivo Extended (Hero numerals, stopwatch, dB) */
    MP_FONT_COUNT
} mp_font_id_t;

typedef enum {
    MP_ALIGN_LEFT = 0,
    MP_ALIGN_CENTER,
    MP_ALIGN_RIGHT,
} mp_align_t;

typedef struct {
    uint32_t codepoint;
    uint32_t offset;
    uint8_t w;
    uint8_t h;
    int8_t xoff;
    int8_t yoff;
    uint8_t adv;
    uint16_t rle_size;  /* Zero for raw A4, otherwise encoded byte count */
} mp_glyph_t;

typedef struct {
    uint8_t line_height;
    uint8_t ascent;
    uint16_t glyph_count;
    const mp_glyph_t *glyphs;
    const uint8_t *bitmap;
} mp_font_face_t;

uint32_t mp_utf8_next(const char **p);
const mp_font_face_t *mp_font_get(mp_font_id_t id);
/* Exact baked glyphs for instruments and artwork. Use the text APIs for fallback. */
const mp_glyph_t *mp_font_find_glyph(const mp_font_face_t *face, uint32_t cp);
void mp_font_blit_glyph(mp_canvas_t *c, const mp_font_face_t *face, const mp_glyph_t *glyph,
                        int x, int y, float scale, uint16_t color, uint8_t alpha);
/* Rasterize a scaled glyph once for repeated A8 compositing. The mask is
 * tightly packed, rounded to the same pixel dimensions as mp_font_blit_glyph. */
bool mp_font_scale_mask(const mp_font_face_t *face, const mp_glyph_t *glyph,
                        float scale, uint8_t *mask, size_t capacity);
int mp_font_measure(mp_font_id_t id, const char *utf8);
int mp_font_line_height(mp_font_id_t id);
void mp_font_draw(mp_canvas_t *c, mp_font_id_t id, int x, int y,
                  const char *utf8, uint16_t color, uint8_t alpha);
void mp_font_draw_aligned(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          mp_align_t align, const char *utf8, uint16_t color, uint8_t alpha);
void mp_font_draw_ellipsized(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                             mp_align_t align, const char *utf8, uint16_t color);
void mp_font_draw_wrapped(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          int max_lines, const char *utf8, uint16_t color, uint8_t alpha);

/* Attach an optional GSPB/GFB1 8-bit A8 fallback font bundle (zero-copy).
 * On ESP32-S31 this auto-binds to the mmap'd `font` partition (6,651 CJK glyphs). */
bool mp_font_attach_gfb_bundle(const void *data, size_t len);

typedef struct {
    uint32_t codepoint;
    uint32_t pix_off;
    uint8_t w;
    uint8_t h;
    int8_t bx;
    int8_t top;
    uint8_t adv;
    uint8_t px_size;
    uint16_t pad;
} mp_extra_cjk_glyph_t;

/* Attach optional sorted supplementary A8 CJK table (e.g., Traditional Guan Di glyphs). */
void mp_font_attach_extra_cjk(const mp_extra_cjk_glyph_t *table, size_t count,
                              const uint8_t *base, size_t base_len);

/* Measure total pixel height of wrapped UTF-8 text & draw vertical CJK column. */
int mp_font_measure_wrapped_h(mp_font_id_t id, int max_w, const char *utf8);
void mp_font_draw_vertical(mp_canvas_t *c, mp_font_id_t id, int cx, int y, int step_y,
                           const char *utf8, uint16_t color, uint8_t alpha);

#ifdef __cplusplus
}
#endif
