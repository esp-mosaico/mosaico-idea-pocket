// SPDX-License-Identifier: Apache-2.0
/**
 * Product-asset pack loader (`product_assets` Flash mmap on ESP32-S31,
 * file-backed on Host Simulator), ROM tjpgd JPEG->RGB565 decoder, and
 * high-speed RGB565 compositing primitives (opaque, lighten, multiply,
 * affine scale/rotate, perspective card flip, and 24-strip page curl).
 */
#pragma once

#include "mp_gfx.h"
#include "mosaico_jpeg.h"
#include "mosaico_zlib.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MPFP_MAGIC   0x5046504Du /* 'MPFP' */
#define MPFZ_MAGIC   0x5A46504Du /* 'MPFZ' (zlib-compressed metadata + raw JPEG tail) */
#define MPFP_VERSION 1u

typedef enum {
    MP_FP_IMG_CYLINDER = 0,
    MP_FP_IMG_LOT,
    MP_FP_IMG_ANSWER_COVER,
    MP_FP_IMG_ANSWER_PAGE,
    MP_FP_IMG_JIAOBEI_FLAT,
    MP_FP_IMG_JIAOBEI_CONVEX,
    MP_FP_IMG_TAROT_BACK,
    MP_FP_IMG_ASTRO_BG,
    MP_FP_IMG_ASTRO_PAPER,
    MP_FP_IMG_ASTRO_BACK_BODY,
    MP_FP_IMG_ASTRO_BACK_SIGN,
    MP_FP_IMG_ASTRO_BACK_HOUSE,
    MP_FP_IMG_TAROT_BASE = 12,      /* 12..89: 78 RWS 1909 tarot fronts */
    MP_FP_IMG_ASTRO_FACE_BASE = 90, /* 90..101 bodies, 102..113 signs, 114..125 houses */
    MP_FP_IMG_TOTAL = 126
} mp_fp_img_id_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t image_count;
    uint16_t glyph_count;
    uint16_t extra_cjk_count;
    uint16_t lot_count;
    uint16_t answer_count;
    uint16_t tarot_count;
    uint16_t astro_body_count;
    uint16_t astro_sign_count;
    uint16_t astro_house_count;
    uint16_t help_count;
    uint16_t pad_hdr;
    uint32_t images_off;
    uint32_t glyphs_off;
    uint32_t extra_cjk_off;
    uint32_t lots_off;
    uint32_t answers_off;
    uint32_t tarots_off;
    uint32_t major_refl_off;
    uint32_t suit_ctx_off;
    uint32_t bodies_off;
    uint32_t signs_off;
    uint32_t houses_off;
    uint32_t helps_off;
    uint32_t strings_off;
    uint32_t total_size;
} mp_fp_header_t;

typedef struct {
    uint32_t offset;
    uint32_t size;
    uint16_t width;
    uint16_t height;
} mp_fp_img_entry_t;

typedef struct {
    uint32_t offset;
    uint16_t width;
    uint16_t height;
} mp_fp_glyph_entry_t;

typedef struct {
    uint16_t number;
    uint16_t pad;
    uint32_t grade_off;
    uint32_t story_off;
    uint32_t poem_off[4];
    uint32_t title_off;
    uint32_t overview_off;
    uint32_t trans_off[4];
    uint32_t context_off;
    uint32_t reflection_off;
} mp_fp_lot_t;

typedef struct {
    uint32_t title_off;
    uint32_t copy_off;
    uint32_t meta_off;
} mp_fp_answer_t;

typedef struct {
    uint8_t suit_id;   /* 0=major, 1=wands, 2=cups, 3=swords, 4=pentacles */
    uint8_t card_num;
    uint16_t pad;
    uint32_t title_off;
    uint32_t value_off;
    uint32_t meta_off;
    uint32_t copy_off;
} mp_fp_tarot_t;

typedef struct {
    uint32_t name_off;
    uint32_t keyword_off;
    uint32_t action_off;
    uint32_t meaning_off;
    uint32_t practice_off;
} mp_fp_astro_body_t;

typedef struct {
    uint32_t name_off;
    uint32_t element_off;
    uint32_t keyword_off;
    uint32_t manner_off;
    uint32_t meaning_off;
} mp_fp_astro_sign_t;

typedef struct {
    uint32_t name_off;
    uint32_t keyword_off;
    uint32_t topic_off;
    uint32_t meaning_off;
    uint32_t question_off;
} mp_fp_astro_house_t;

typedef struct {
    uint32_t origin_off;
    uint32_t purpose_off;
    uint32_t how_off;
    uint32_t credit_off;
    uint32_t note_off;
} mp_fp_help_t;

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
} mp_fp_extra_cjk_t;

_Static_assert(sizeof(mp_fp_header_t) == 84u, "mp_fp_header_t layout");
_Static_assert(sizeof(mp_fp_extra_cjk_t) == 16u, "mp_fp_extra_cjk_t layout");
_Static_assert(sizeof(mp_fp_img_entry_t) == 12u, "mp_fp_img_entry_t layout");
_Static_assert(sizeof(mp_fp_glyph_entry_t) == 8u, "mp_fp_glyph_entry_t layout");
_Static_assert(sizeof(mp_fp_lot_t) == 60u, "mp_fp_lot_t layout");
_Static_assert(sizeof(mp_fp_answer_t) == 12u, "mp_fp_answer_t layout");
_Static_assert(sizeof(mp_fp_tarot_t) == 20u, "mp_fp_tarot_t layout");
_Static_assert(sizeof(mp_fp_astro_body_t) == 20u, "mp_fp_astro_body_t layout");
_Static_assert(sizeof(mp_fp_astro_sign_t) == 20u, "mp_fp_astro_sign_t layout");
_Static_assert(sizeof(mp_fp_astro_house_t) == 20u, "mp_fp_astro_house_t layout");
_Static_assert(sizeof(mp_fp_help_t) == 20u, "mp_fp_help_t layout");

typedef struct {
    const uint8_t *base;
    size_t size;
    const uint8_t *blob_base;
    size_t blob_size;
    const mp_fp_header_t *hdr;
} mp_fortune_pack_t;

typedef mosaico_blend_mode_t mp_blend_mode_t;
#define MP_BLEND_OPAQUE   MOSAICO_BLEND_OPAQUE
#define MP_BLEND_LIGHTEN  MOSAICO_BLEND_LIGHTEN
#define MP_BLEND_MULTIPLY MOSAICO_BLEND_MULTIPLY

/* Lifecycle (safe to call repeatedly; lazy-mounts product_assets on first use) */
bool mp_assets_get_fortune_pack(mp_fortune_pack_t *out);
/* Release inflated MPFZ fortune metadata and detach extra CJK glyphs on exit. */
void mp_assets_release_fortune_pack(void);
/* Read-only 16 kHz mono PCM16LE, decoded per language on demand until teardown. */
const uint8_t *mp_assets_orbit_hello(bool lang_en, uint32_t *samples);
void mp_assets_deinit(void);

/* Zero-copy Fortune pack accessors (direct pointers into mmap Flash / host buffer) */
const char *mp_fp_str(const mp_fortune_pack_t *pk, uint32_t off);
const mp_fp_lot_t *mp_fp_lot(const mp_fortune_pack_t *pk, int index);
const mp_fp_answer_t *mp_fp_answer(const mp_fortune_pack_t *pk, int index);
const mp_fp_tarot_t *mp_fp_tarot(const mp_fortune_pack_t *pk, int index);
const char *mp_fp_major_refl(const mp_fortune_pack_t *pk, int major_idx);
const char *mp_fp_suit_ctx(const mp_fortune_pack_t *pk, int suit_idx); /* 0..3: wands/cups/swords/pentacles */
const mp_fp_astro_body_t *mp_fp_astro_body(const mp_fortune_pack_t *pk, int index);
const mp_fp_astro_sign_t *mp_fp_astro_sign(const mp_fortune_pack_t *pk, int index);
const mp_fp_astro_house_t *mp_fp_astro_house(const mp_fortune_pack_t *pk, int index);
const mp_fp_help_t *mp_fp_help(const mp_fortune_pack_t *pk, int mode_idx);
const uint8_t *mp_fp_glyph(const mp_fortune_pack_t *pk, int glyph_idx, int *out_w, int *out_h);

/* Cross-platform JPEG -> RGB565 decode (SDK mosaico_jpeg: ROM tjpgd on ESP32-S31, pure-C11 on host) */
bool mp_fp_image_dims(const mp_fortune_pack_t *pk, int img_id, int *out_w, int *out_h);
bool mp_fp_decode_image(const mp_fortune_pack_t *pk, int img_id,
                        uint16_t *dst_rgb565, size_t dst_cap_pixels,
                        int *out_w, int *out_h);
static inline bool mp_jpeg_decode_rgb565(const uint8_t *jpg_data, size_t jpg_len,
                                         uint16_t *dst_rgb565, size_t dst_cap_pixels,
                                         int *out_w, int *out_h)
{
    return mosaico_jpeg_decode_rgb565(jpg_data, jpg_len, dst_rgb565, dst_cap_pixels, out_w, out_h);
}

/* PSRAM allocation helpers & shared zlib inflate (SDK mosaico_zlib). */
static inline void *mp_asset_alloc_psram(size_t bytes) { return mosaico_psram_malloc(bytes); }
static inline void *mp_asset_realloc_psram(void *ptr, size_t bytes)
{
    return mosaico_psram_realloc(ptr, bytes);
}
static inline void mp_asset_free(void *ptr) { mosaico_psram_free(ptr); }
static inline bool mp_zlib_inflate(const uint8_t *src, size_t src_len,
                                   uint8_t *dst, size_t dst_len, uint32_t expected_adler)
{
    return mosaico_zlib_inflate(src, src_len, dst, dst_len, expected_adler);
}

/* Fast RGB565 compositing & geometric transforms (SDK mosaico_gfx) */
static inline void mp_blit_rgb565_ex(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                                     int dx, int dy, mp_blend_mode_t blend, uint8_t alpha)
{
    mosaico_gfx_blit_rgb565_ex(fb, src, sw, sh, dx, dy, blend, alpha);
}
static inline void mp_blit_rgb565_scaled(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                                         int dx, int dy, int dw, int dh,
                                         mp_blend_mode_t blend, uint8_t alpha)
{
    mosaico_gfx_blit_rgb565_scaled(fb, src, sw, sh, dx, dy, dw, dh, blend, alpha);
}
static inline void mp_blit_rgb565_xform(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                                        float dst_cx, float dst_cy,
                                        float scale_x, float scale_y, float angle_rad,
                                        mp_blend_mode_t blend, uint8_t alpha)
{
    mosaico_gfx_blit_rgb565_xform(fb, src, sw, sh, dst_cx, dst_cy,
                                  scale_x, scale_y, angle_rad, blend, alpha);
}
static inline void mp_blit_rgb565_strip(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                                        int sx0, int sx1, int sy0, int sy1,
                                        float dst_x0, float dst_y0, float dst_w, float dst_h,
                                        uint16_t shade_256)
{
    mosaico_gfx_blit_rgb565_strip(fb, src, sw, sh, sx0, sx1, sy0, sy1,
                                  dst_x0, dst_y0, dst_w, dst_h, shade_256);
}
static inline void mp_blit_alpha4_glyph(mp_canvas_t *fb, const uint8_t *mask4, int gw, int gh,
                                        int dx, int dy, uint16_t color, uint8_t alpha)
{
    mosaico_gfx_blit_alpha4_packed(fb, mask4, gw, gh, dx, dy, color, alpha);
}

#ifdef __cplusplus
}
#endif
