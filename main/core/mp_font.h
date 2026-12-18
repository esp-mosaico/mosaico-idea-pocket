// SPDX-License-Identifier: Apache-2.0
/**
 * Product-specific 6-face font binding backed by SDK `mosaico_canvas_font.h`
 * (`components/mosaico_canvas_font`).
 */
#pragma once

#include "mp_gfx.h"
#include "mosaico_canvas_font.h"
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

typedef mosaico_align_t mp_align_t;
#define MP_ALIGN_LEFT   MOSAICO_ALIGN_LEFT
#define MP_ALIGN_CENTER MOSAICO_ALIGN_CENTER
#define MP_ALIGN_RIGHT  MOSAICO_ALIGN_RIGHT

typedef mosaico_cfont_glyph_t mp_glyph_t;
typedef mosaico_cfont_extra_glyph_t mp_extra_cjk_glyph_t;

/* Matches generated main/generated/mp_fonts_data.c initializer layout. */
typedef struct {
    uint8_t line_height;
    uint8_t ascent;
    uint16_t glyph_count;
    const mp_glyph_t *glyphs;
    const uint8_t *bitmap;
} mp_font_face_t;

static inline uint32_t mp_utf8_next(const char **p) { return mosaico_utf8_next(p); }
const mp_font_face_t *mp_font_get(mp_font_id_t id);
const mp_glyph_t *mp_font_find_glyph(const mp_font_face_t *face, uint32_t cp);
void mp_font_blit_glyph(mp_canvas_t *c, const mp_font_face_t *face, const mp_glyph_t *glyph,
                        int x, int y, float scale, uint16_t color, uint8_t alpha);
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

bool mp_font_attach_gfb_bundle(const void *data, size_t len);
bool mp_font_attach_ttf(const void *data, size_t len);
void mp_font_deinit(void);
void mp_font_attach_extra_cjk(const mp_extra_cjk_glyph_t *table, size_t count,
                              const uint8_t *base, size_t base_len);

int mp_font_measure_wrapped_h(mp_font_id_t id, int max_w, const char *utf8);
void mp_font_draw_vertical(mp_canvas_t *c, mp_font_id_t id, int cx, int y, int step_y,
                           const char *utf8, uint16_t color, uint8_t alpha);

#ifdef __cplusplus
}
#endif
