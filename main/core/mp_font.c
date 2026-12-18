// SPDX-License-Identifier: Apache-2.0
/**
 * Thin product face table wrapper around SDK `mosaico_canvas_font`.
 */
#include "mp_font.h"
#include "mp_fonts_data.h"
#ifdef MP_UI_INSPECT
#include "mp_review.h"
#endif

#include <stddef.h>

static mosaico_cfont_face_t s_sdk_faces[MP_FONT_COUNT];
static mosaico_cfont_t s_cfont;
static bool s_inited = false;

#ifdef MP_UI_INSPECT
static void review_missing_cb(uint32_t cp, void *user_ctx)
{
    (void)user_ctx;
    mp_review_glyph(cp);
}

static void review_aligned_cb(int face_id, int max_w, const char *utf8, void *user_ctx)
{
    (void)user_ctx;
    mp_review_text((mp_font_id_t)face_id, max_w, utf8);
}
#endif

static mosaico_cfont_t *ensure_cfont(void)
{
    if (s_inited) return &s_cfont;
    static const uint8_t k_target_px[MP_FONT_COUNT] = {18u, 24u, 30u, 24u, 48u, 80u};
    for (int i = 0; i < (int)MP_FONT_COUNT; ++i) {
        const bool is_disp = (i == MP_FONT_DISP_48 || i == MP_FONT_DISP_80);
        s_sdk_faces[i] = (mosaico_cfont_face_t){
            .line_height = g_mp_fonts[i].line_height,
            .ascent = g_mp_fonts[i].ascent,
            .glyph_count = g_mp_fonts[i].glyph_count,
            .glyphs = g_mp_fonts[i].glyphs,
            .bitmap = g_mp_fonts[i].bitmap,
            .target_px = k_target_px[i],
            .fallback_face = is_disp ? (uint8_t)MP_FONT_LG : (uint8_t)MOSAICO_CFONT_NO_FALLBACK,
            .prefer_otf_cjk = !is_disp,
        };
    }
    mosaico_cfont_init(&s_cfont, s_sdk_faces, MP_FONT_COUNT, MP_FONT_BODY);
#ifdef MP_UI_INSPECT
    mosaico_cfont_hooks_t hooks = {
        .on_missing_glyph = review_missing_cb,
        .on_draw_aligned = review_aligned_cb,
        .user_ctx = NULL,
    };
    mosaico_cfont_set_hooks(&s_cfont, &hooks);
#endif
    s_inited = true;
    return &s_cfont;
}

static inline mosaico_cfont_face_t wrap_face(const mp_font_face_t *face)
{
    return (mosaico_cfont_face_t){
        .line_height = face->line_height,
        .ascent = face->ascent,
        .glyph_count = face->glyph_count,
        .glyphs = face->glyphs,
        .bitmap = face->bitmap,
        .target_px = face->line_height,
        .fallback_face = MOSAICO_CFONT_NO_FALLBACK,
        .prefer_otf_cjk = false,
    };
}

const mp_font_face_t *mp_font_get(mp_font_id_t id)
{
    if ((unsigned)id >= (unsigned)MP_FONT_COUNT) id = MP_FONT_BODY;
    return &g_mp_fonts[id];
}

int mp_font_line_height(mp_font_id_t id)
{
    return mp_font_get(id)->line_height;
}

const mp_glyph_t *mp_font_find_glyph(const mp_font_face_t *face, uint32_t cp)
{
    if (!face) return NULL;
    mosaico_cfont_face_t f = wrap_face(face);
    return mosaico_cfont_find_glyph(&f, cp);
}

bool mp_font_scale_mask(const mp_font_face_t *face, const mp_glyph_t *g,
                        float scale, uint8_t *mask, size_t capacity)
{
    if (!face) return false;
    mosaico_cfont_face_t f = wrap_face(face);
    return mosaico_cfont_scale_mask(&f, g, scale, mask, capacity);
}

void mp_font_blit_glyph(mp_canvas_t *c, const mp_font_face_t *face, const mp_glyph_t *g,
                        int x, int y, float scale, uint16_t color, uint8_t alpha)
{
    if (!face) return;
    mosaico_cfont_face_t f = wrap_face(face);
    mosaico_cfont_blit_glyph(c, &f, g, x, y, scale, color, alpha);
}

bool mp_font_attach_ttf(const void *data, size_t len)
{
    return mosaico_cfont_attach_ttf(ensure_cfont(), data, len);
}

bool mp_font_attach_gfb_bundle(const void *data, size_t len)
{
    return mosaico_cfont_attach_gfb_bundle(ensure_cfont(), data, len);
}

void mp_font_attach_extra_cjk(const mp_extra_cjk_glyph_t *table, size_t count,
                              const uint8_t *base, size_t base_len)
{
    mosaico_cfont_attach_extra_a8(ensure_cfont(), table, count, base, base_len);
}

void mp_font_deinit(void)
{
    if (s_inited) {
        mosaico_cfont_deinit(&s_cfont);
        s_inited = false;
    }
}

int mp_font_measure(mp_font_id_t id, const char *utf8)
{
    return mosaico_cfont_measure(ensure_cfont(), (int)id, utf8);
}

void mp_font_draw(mp_canvas_t *c, mp_font_id_t id, int x, int y,
                  const char *utf8, uint16_t color, uint8_t alpha)
{
    mosaico_cfont_draw(ensure_cfont(), c, (int)id, x, y, utf8, color, alpha);
}

void mp_font_draw_aligned(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          mp_align_t align, const char *utf8, uint16_t color, uint8_t alpha)
{
    mosaico_cfont_draw_aligned(ensure_cfont(), c, (int)id, x, y, max_w, align, utf8, color, alpha);
}

void mp_font_draw_ellipsized(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                             mp_align_t align, const char *utf8, uint16_t color)
{
    mosaico_cfont_draw_ellipsized(ensure_cfont(), c, (int)id, x, y, max_w, align, utf8, color);
}

void mp_font_draw_wrapped(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          int max_lines, const char *utf8, uint16_t color, uint8_t alpha)
{
    mosaico_cfont_draw_wrapped(ensure_cfont(), c, (int)id, x, y, max_w, max_lines, utf8, color, alpha);
}

int mp_font_measure_wrapped_h(mp_font_id_t id, int max_w, const char *utf8)
{
    return mosaico_cfont_measure_wrapped_h(ensure_cfont(), (int)id, max_w, utf8);
}

void mp_font_draw_vertical(mp_canvas_t *c, mp_font_id_t id, int cx, int y, int step_y,
                           const char *utf8, uint16_t color, uint8_t alpha)
{
    mosaico_cfont_draw_vertical(ensure_cfont(), c, (int)id, cx, y, step_y, utf8, color, alpha);
}
