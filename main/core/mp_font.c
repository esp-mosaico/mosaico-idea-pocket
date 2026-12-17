// SPDX-License-Identifier: Apache-2.0
#include "mp_font.h"
#include "mp_alpha4.h"
#ifdef MP_UI_INSPECT
#include "mp_review.h"
#endif
#include "mp_fonts_data.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

/* ============================================================================
 * Zero-Copy GSPB / GFB1 Fallback Font (6,651-CJK `font` Partition on ESP32-S31)
 * ========================================================================== */

#define GFB_MEMBER_KIND   3u
#define GFB_SEC_METRICS   0x0201u
#define GFB_SEC_GLYPHS    0x0202u
#define GFB_SEC_CMAP      0x0203u
#define GFB_SEC_ATLAS     0x0204u
#define GFB_ASCII_COUNT   95u
#define GFB_PAGE_HDR_LEN  64u
#define GFB_MAX_PAGES     8u

typedef struct {
    bool loaded;
    bool auto_tried;
    uint16_t px_size;
    uint16_t glyph_count;
    uint16_t replacement;
    const uint8_t *records;
    const uint8_t *cmap_ext;
    uint32_t cmap_ext_count;
    uint8_t page_count;
    const uint8_t *page_pix[GFB_MAX_PAGES];
    uint16_t page_w[GFB_MAX_PAGES];
    uint16_t page_h[GFB_MAX_PAGES];
} gfb_fallback_t;

static gfb_fallback_t s_gfb;

/* CJK cmap entries store both the codepoint and the glyph index in flash.
 * Cache only the location, and verify it on each hit. */
static uint16_t s_gfb_cache[64];

static const mp_extra_cjk_glyph_t *s_extra_tbl = NULL;
static size_t s_extra_count = 0u;
static const uint8_t *s_extra_base = NULL;
static size_t s_extra_base_len = 0u;

void mp_font_attach_extra_cjk(const mp_extra_cjk_glyph_t *table, size_t count,
                              const uint8_t *base, size_t base_len)
{
    s_extra_tbl = table;
    s_extra_count = (table && base) ? count : 0u;
    s_extra_base = base;
    s_extra_base_len = base_len;
}

static int find_extra_cjk_idx(uint32_t cp)
{
    if (!s_extra_tbl || s_extra_count == 0u) return -1;
    int lo = 0;
    int hi = (int)s_extra_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t mcp = s_extra_tbl[mid].codepoint;
        if (mcp == cp) return mid;
        if (mcp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

#ifdef ESP_PLATFORM
extern const void *mosaico_pocket_get_font_partition_mmap(size_t *out_size) __attribute__((weak));
#endif

static inline uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool parse_gfb1_pack(const uint8_t *base, size_t len, gfb_fallback_t *out)
{
    if (!base || len < 0x20u || memcmp(base, "GFB1", 4) != 0) return false;
    uint32_t size = rd_le32(base + 8);
    uint32_t sec_count = rd_le32(base + 16);
    if (size < 0x20u || size > len || sec_count == 0u || sec_count > 16u) return false;
    if (0x20u + (size_t)sec_count * 16u > size) return false;

    uint32_t m_off = 0u, m_len = 0u;
    uint32_t g_off = 0u, g_len = 0u, g_items = 0u;
    uint32_t c_off = 0u, c_len = 0u;
    uint32_t a_off = 0u, a_len = 0u, a_items = 0u;
    bool has_m = false, has_g = false, has_c = false, has_a = false;

    for (uint32_t i = 0u; i < sec_count; ++i) {
        const uint8_t *s = base + 0x20u + (size_t)i * 16u;
        uint16_t kind = rd_le16(s + 0);
        uint32_t off = rd_le32(s + 4);
        uint32_t slen = rd_le32(s + 8);
        uint32_t items = rd_le32(s + 12);
        if ((size_t)off > size || (size_t)slen > size - (size_t)off) return false;
        if (kind == GFB_SEC_METRICS) { m_off = off; m_len = slen; has_m = true; }
        else if (kind == GFB_SEC_GLYPHS) { g_off = off; g_len = slen; g_items = items; has_g = true; }
        else if (kind == GFB_SEC_CMAP) { c_off = off; c_len = slen; has_c = true; }
        else if (kind == GFB_SEC_ATLAS) { a_off = off; a_len = slen; a_items = items; has_a = true; }
    }
    if (!has_m || !has_g || !has_c || !has_a) return false;
    if (m_len < 18u) return false;

    const uint8_t *m = base + m_off;
    uint16_t px_size = rd_le16(m + 0);
    uint16_t glyph_count = rd_le16(m + 14);
    uint16_t replacement = rd_le16(m + 16);
    if (px_size == 0u || glyph_count == 0u || glyph_count != g_items) return false;
    if ((size_t)glyph_count * 16u > g_len) return false;
    if (c_len < GFB_ASCII_COUNT * 2u) return false;
    if (a_items == 0u || a_items > GFB_MAX_PAGES) return false;

    gfb_fallback_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.px_size = px_size;
    tmp.glyph_count = glyph_count;
    tmp.replacement = replacement;
    tmp.records = base + g_off;
    tmp.cmap_ext = base + c_off + GFB_ASCII_COUNT * 2u;
    tmp.cmap_ext_count = (c_len - GFB_ASCII_COUNT * 2u) / 6u;

    size_t cursor = a_off;
    size_t atlas_end = (size_t)a_off + (size_t)a_len;
    for (uint32_t p = 0u; p < a_items; ++p) {
        if (atlas_end - cursor < GFB_PAGE_HDR_LEN) return false;
        uint32_t data_off = rd_le32(base + cursor + 0);
        uint16_t pw = rd_le16(base + cursor + 4);
        uint16_t ph = rd_le16(base + cursor + 6);
        if (data_off < 8u || data_off > atlas_end - cursor || !pw || !ph) return false;
        size_t pix_start = cursor + (size_t)data_off;
        size_t pix_bytes = (size_t)pw * (size_t)ph;
        if (pix_bytes > atlas_end - pix_start) return false;
        tmp.page_pix[p] = base + pix_start;
        tmp.page_w[p] = pw;
        tmp.page_h[p] = ph;
        cursor = pix_start + pix_bytes;
        if (pw <= atlas_end - cursor) cursor += pw;
    }
    tmp.page_count = (uint8_t)a_items;
    tmp.loaded = true;
    *out = tmp;
    return true;
}

bool mp_font_attach_gfb_bundle(const void *data, size_t len)
{
    if (!data) {
        memset(&s_gfb, 0, sizeof(s_gfb));
        memset(s_gfb_cache, 0, sizeof(s_gfb_cache));
        return true;
    }
    if (len < 0x20u) return false;
    const uint8_t *base = (const uint8_t *)data;
    if (memcmp(base, "GFB1", 4) == 0) {
        gfb_fallback_t parsed;
        if (!parse_gfb1_pack(base, len, &parsed)) return false;
        s_gfb = parsed;
        s_gfb.auto_tried = true;
        memset(s_gfb_cache, 0, sizeof(s_gfb_cache));
        return true;
    }
    if (memcmp(base, "GSPB", 4) != 0) return false;
    uint32_t bsize = rd_le32(base + 8);
    uint32_t count = rd_le32(base + 16);
    if (bsize < 0x20u || bsize > len || count == 0u || count > 64u) return false;
    if (0x20u + (size_t)count * 24u > bsize) return false;

    gfb_fallback_t best;
    memset(&best, 0, sizeof(best));
    for (uint32_t i = 0u; i < count; ++i) {
        const uint8_t *m = base + 0x20u + (size_t)i * 24u;
        uint32_t kind = rd_le32(m + 0);
        uint32_t off = rd_le32(m + 4);
        uint32_t mlen = rd_le32(m + 8);
        if ((kind & 0xFFFFu) != GFB_MEMBER_KIND) continue;
        if ((size_t)off > bsize || (size_t)mlen > bsize - (size_t)off) continue;
        gfb_fallback_t cand;
        if (parse_gfb1_pack(base + off, mlen, &cand)) {
            if (!best.loaded || cand.cmap_ext_count > best.cmap_ext_count) {
                best = cand;
            }
        }
    }
    if (!best.loaded) return false;
    s_gfb = best;
    s_gfb.auto_tried = true;
    memset(s_gfb_cache, 0, sizeof(s_gfb_cache));
    return true;
}

static void ensure_gfb_fallback(void)
{
    if (s_gfb.loaded || s_gfb.auto_tried) return;
#ifdef ESP_PLATFORM
    if (mosaico_pocket_get_font_partition_mmap) {
        size_t sz = 0u;
        const void *ptr = mosaico_pocket_get_font_partition_mmap(&sz);
        if (ptr && sz >= 0x20u) {
            (void)mp_font_attach_gfb_bundle(ptr, sz);
        }
    }
#endif
    s_gfb.auto_tried = true;
}

static int find_gfb_glyph_idx(uint32_t cp)
{
    if (!s_gfb.loaded || !s_gfb.cmap_ext_count) return -1;
    uint32_t slot = (cp ^ (cp >> 6) ^ (cp >> 12)) & 63u;
    uint16_t cached = s_gfb_cache[slot];
    if (cached) {
        const uint8_t *entry = s_gfb.cmap_ext + (size_t)(cached - 1) * 6u;
        if (rd_le32(entry) == cp) return rd_le16(entry + 4);
    }
    int lo = 0;
    int hi = (int)s_gfb.cmap_ext_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        const uint8_t *e = s_gfb.cmap_ext + (size_t)mid * 6u;
        uint32_t mcp = rd_le32(e);
        if (mcp == cp) {
            uint16_t gi = rd_le16(e + 4);
            if (gi >= s_gfb.glyph_count || gi == s_gfb.replacement) return -1;
            if (mid < UINT16_MAX) s_gfb_cache[slot] = (uint16_t)(mid + 1);
            return gi;
        }
        if (mcp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static inline int gfb_scale_round(int v, int num, int den)
{
    if (num == den) return v;
    if (v >= 0) return (v * num + den / 2) / den;
    return -((-v * num + den / 2) / den);
}

static inline int gfb_target_px(mp_font_id_t face_id)
{
    switch (face_id) {
    case MP_FONT_SM:   return 18;
    case MP_FONT_BODY: return 24;
    case MP_FONT_LG:   return 30;
    default:           return 24;
    }
}

uint32_t mp_utf8_next(const char **p)
{
    const uint8_t *s = p ? (const uint8_t *)*p : NULL;
    if (!s || *s == 0u) return 0u;
    uint8_t c0 = *s++;
    uint32_t cp = c0;
    if ((c0 & 0x80u) == 0u) {
        cp = c0;
    } else if ((c0 & 0xE0u) == 0xC0u && (s[0] & 0xC0u) == 0x80u) {
        cp = ((uint32_t)(c0 & 0x1Fu) << 6) | (uint32_t)(s[0] & 0x3Fu);
        s += 1;
    } else if ((c0 & 0xF0u) == 0xE0u &&
               (s[0] & 0xC0u) == 0x80u && (s[1] & 0xC0u) == 0x80u) {
        cp = ((uint32_t)(c0 & 0x0Fu) << 12) |
             ((uint32_t)(s[0] & 0x3Fu) << 6) |
             (uint32_t)(s[1] & 0x3Fu);
        s += 2;
    } else if ((c0 & 0xF8u) == 0xF0u &&
               (s[0] & 0xC0u) == 0x80u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        cp = ((uint32_t)(c0 & 0x07u) << 18) |
             ((uint32_t)(s[0] & 0x3Fu) << 12) |
             ((uint32_t)(s[1] & 0x3Fu) << 6) |
             (uint32_t)(s[2] & 0x3Fu);
        s += 3;
    } else {
        cp = '?';
    }
    *p = (const char *)s;
    return cp;
}

const mp_glyph_t *mp_font_find_glyph(const mp_font_face_t *face, uint32_t cp)
{
    if (!face || !face->glyphs) return NULL;
    /* Printable ASCII is contiguous in the text faces. Verify the slot for
     * sparse display faces, including the digit-only hero font. */
    uint32_t slot = cp - 0x20u;
    if (slot < 95u && slot < face->glyph_count && face->glyphs[slot].codepoint == cp)
        return &face->glyphs[slot];

    int lo = 0, hi = (int)face->glyph_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const mp_glyph_t *g = &face->glyphs[mid];
        if (g->codepoint == cp) return g;
        if (g->codepoint < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static inline unsigned sample4(const uint8_t *row, int x, int w)
{
    if (!row || (unsigned)x >= (unsigned)w) return 0;
    return (x & 1) ? row[x >> 1] & 15u : row[x >> 1] >> 4;
}

/* Bilinear sampling for note names, puzzle artwork and the digital rain lens.
 * Source rows advance monotonically, so only two packed rows are live. */
static bool scale_glyph(mp_canvas_t *c, const mp_font_face_t *face, const mp_glyph_t *g,
                        int x, int y, float scale, uint16_t color, uint8_t alpha,
                        uint8_t *mask, size_t capacity)
{
    int dw = (int)(g->w * scale + 0.5f), dh = (int)(g->h * scale + 0.5f);
    if (dw < 1 || dh < 1) return false;
    int x0 = 0, y0 = 0, x1 = dw, y1 = dh;
    if (c) {
        x0 = mp_clampi(x, c->clip.x0, c->clip.x1);
        y0 = mp_clampi(y, c->clip.y0, c->clip.y1);
        x1 = mp_clampi(x + dw, c->clip.x0, c->clip.x1);
        y1 = mp_clampi(y + dh, c->clip.y0, c->clip.y1);
        if (x0 >= x1 || y0 >= y1) return false;
    } else if ((size_t)dw > capacity / (size_t)dh) {
        return false;
    }
    const uint8_t *src = face->bitmap + g->offset;
    const uint8_t *end = src + g->rle_size;
    const uint8_t *pair[2] = {NULL, NULL};
    uint8_t rows[2][MP_A4_ROW_BYTES];
    int stride = (g->w + 1) / 2;
    int next = 0;
    int step = (int)(65536.0f / scale + 0.5f);
    /* Bias by one pixel to keep the initial half-pixel offset positive. */
    int start = step / 2 + 32768;
    for (int py = y0; py < y1; ++py) {
        int sy = (py - y) * step + start;
        int iy = (sy >> 16) - 1;
        while (next <= iy + 1 && next < g->h) {
            int slot = next++ & 1;
            if (g->rle_size) {
                src = mp_a4_unpack_row(src, end, rows[slot], stride);
                if (!src) return false;
                pair[slot] = rows[slot];
            } else {
                pair[slot] = src;
                src += stride;
            }
        }
        const uint8_t *a = iy >= 0 ? pair[iy & 1] : NULL;
        const uint8_t *b = iy + 1 < g->h ? pair[(iy + 1) & 1] : NULL;
        unsigned fy = (sy >> 8) & 255;
        int sx = (x0 - x) * step + start;
        uint16_t *dst = c ? c->pixels + py * c->width : NULL;
        for (int px = x0; px < x1; ++px, sx += step) {
            int ix = (sx >> 16) - 1;
            unsigned fx = (sx >> 8) & 255;
            unsigned top = sample4(a, ix, g->w) * (256 - fx) + sample4(a, ix + 1, g->w) * fx;
            unsigned bot = sample4(b, ix, g->w) * (256 - fx) + sample4(b, ix + 1, g->w) * fx;
            unsigned sum = top * (256 - fy) + bot * fy;
            unsigned cov = (sum * 17 + 32768) >> 16;
            if (mask) *mask++ = (uint8_t)cov;
            else if (cov) dst[px] = mp_blend565(dst[px], color, (uint8_t)((cov * alpha + 127) / 255));
        }
    }
    if (c) mp_canvas_mark_dirty(c, x0, y0, x1 - x0, y1 - y0);
    return true;
}

bool mp_font_scale_mask(const mp_font_face_t *face, const mp_glyph_t *g,
                        float scale, uint8_t *mask, size_t capacity)
{
    if (!face || !face->bitmap || !g || !mask || !(scale > 0.0f && scale <= INT16_MAX)) return false;
    return scale_glyph(NULL, face, g, 0, 0, scale, 0, 0, mask, capacity);
}

void mp_font_blit_glyph(mp_canvas_t *c, const mp_font_face_t *face, const mp_glyph_t *g,
                        int x, int y, float scale, uint16_t color, uint8_t alpha)
{
    if (!c || !face || !face->bitmap || !g || !g->w || !g->h || alpha <= 3) return;
    if (!(scale > 0.0f && scale <= INT16_MAX) || x >= c->clip.x1 || y >= c->clip.y1) return;
    if (scale == 1.0f) {
        mp_gfx_blit_alpha4_ex(c, x, y, face->bitmap + g->offset, g->w, g->h, color, alpha, g->rle_size);
    } else {
        scale_glyph(c, face, g, x, y, scale, color, alpha, NULL, 0);
    }
}

typedef struct {
    const mp_glyph_t *glyph;
    uint16_t gfb_idx;
    uint16_t extra_idx;
    uint8_t face_id;
    int8_t y_adj;
    uint8_t adv;
} resolved_glyph_t;

static resolved_glyph_t resolve_glyph(mp_font_id_t id, uint32_t cp)
{
    const mp_font_face_t *face = &g_mp_fonts[id];
    const mp_glyph_t *g = mp_font_find_glyph(face, cp);
    if (g) return (resolved_glyph_t){g, 0xFFFFu, 0xFFFFu, (uint8_t)id, 0, g->adv};

    mp_font_id_t target_id = id;
    int8_t y_adj = 0;
    if (id == MP_FONT_DISP_48 || id == MP_FONT_DISP_80) {
        g = mp_font_find_glyph(&g_mp_fonts[MP_FONT_LG], cp);
        target_id = MP_FONT_LG;
        y_adj = (int8_t)(((int)face->line_height - (int)g_mp_fonts[MP_FONT_LG].line_height) / 2);
        if (g) return (resolved_glyph_t){g, 0xFFFFu, 0xFFFFu, (uint8_t)MP_FONT_LG, y_adj, g->adv};
    }

    /* Full 6,651-CJK fallback via zero-copy mmap'd `font` partition (GSPB/GFB1) */
    if (cp >= 0x80u) {
        ensure_gfb_fallback();
        int gi = find_gfb_glyph_idx(cp);
        if (gi >= 0) {
            const uint8_t *rec = s_gfb.records + (size_t)gi * 16u;
            int src_adv = (int)rd_le16(rec + 10);
            int tpx = gfb_target_px(target_id);
            int adv = gfb_scale_round(src_adv, tpx, (int)s_gfb.px_size);
            if (adv < 1) adv = 1;
            if (adv > 255) adv = 255;
            return (resolved_glyph_t){NULL, (uint16_t)gi, 0xFFFFu, (uint8_t)target_id, y_adj, (uint8_t)adv};
        }
        int ei = find_extra_cjk_idx(cp);
        if (ei >= 0) {
            const mp_extra_cjk_glyph_t *eg = &s_extra_tbl[ei];
            int tpx = gfb_target_px(target_id);
            int spx = eg->px_size > 0u ? (int)eg->px_size : 32;
            int adv = gfb_scale_round((int)eg->adv, tpx, spx);
            if (adv < 1) adv = 1;
            if (adv > 255) adv = 255;
            return (resolved_glyph_t){NULL, 0xFFFFu, (uint16_t)ei, (uint8_t)target_id, y_adj, (uint8_t)adv};
        }
    }

#ifdef MP_UI_INSPECT
    mp_review_glyph(cp);
#endif
    g = mp_font_find_glyph(&g_mp_fonts[target_id], '?');
    uint8_t fallback_adv = g ? g->adv : (uint8_t)(face->line_height / 2u);
    return (resolved_glyph_t){g, 0xFFFFu, 0xFFFFu, (uint8_t)target_id, y_adj, fallback_adv};
}

static inline void draw_resolved_glyph(mp_canvas_t *c, int cx, int y,
                                       const resolved_glyph_t *rg,
                                       uint16_t color, uint8_t alpha)
{
    if (rg->glyph) {
        const mp_glyph_t *g = rg->glyph;
        if (g->w > 0 && g->h > 0) {
            mp_gfx_blit_alpha4_ex(c, cx + g->xoff, y + rg->y_adj + g->yoff,
                                  g_mp_fonts[rg->face_id].bitmap + g->offset, g->w, g->h,
                                  color, alpha, g->rle_size);
        }
        return;
    }
    /* Both system and supplementary masks use the same baseline and scaling. */
    const uint8_t *origin;
    int sw, sh, bx, top, stride, spx;
    if (rg->gfb_idx < s_gfb.glyph_count && s_gfb.loaded) {
        const uint8_t *rec = s_gfb.records + (size_t)rg->gfb_idx * 16u;
        uint16_t page = rd_le16(rec);
        int ax = rd_le16(rec + 2);
        int ay = rd_le16(rec + 4);
        sw = rec[6];
        sh = rec[7];
        if (!sw || !sh) return;
        bx = (int8_t)rec[8];
        top = (int8_t)rec[9];
        if (page >= s_gfb.page_count) return;
        stride = s_gfb.page_w[page];
        if (ax + sw > stride || ay + sh > s_gfb.page_h[page]) return;
        origin = s_gfb.page_pix[page] + (size_t)ay * stride + ax;
        spx = s_gfb.px_size;
    } else if (rg->extra_idx < s_extra_count && s_extra_tbl && s_extra_base) {
        const mp_extra_cjk_glyph_t *eg = &s_extra_tbl[rg->extra_idx];
        sw = stride = eg->w;
        sh = eg->h;
        if (!sw || !sh) return;
        bx = eg->bx;
        top = eg->top;
        if (eg->pix_off > s_extra_base_len ||
            (size_t)sw * sh > s_extra_base_len - eg->pix_off) return;
        origin = s_extra_base + eg->pix_off;
        spx = eg->px_size ? eg->px_size : 32;
    } else {
        return;
    }
    int tpx = gfb_target_px((mp_font_id_t)rg->face_id);
    int dw = gfb_scale_round(sw, tpx, spx);
    int dh = gfb_scale_round(sh, tpx, spx);
    int x0 = cx + gfb_scale_round(bx, tpx, spx);
    int y0 = y + rg->y_adj + g_mp_fonts[rg->face_id].ascent - gfb_scale_round(top, tpx, spx);
    mp_gfx_blit_alpha8_scaled(c, x0, y0, dw > 0 ? dw : 1, dh > 0 ? dh : 1,
                              origin, stride, sw, sh, color, alpha);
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

/* A null canvas measures the same run. A bounded run stops before the first
 * glyph that does not fit, without copying or splitting a UTF-8 sequence. */
static int line_run(mp_canvas_t *c, mp_font_id_t id, int x, int y, const char *p,
                    int limit, uint16_t color, uint8_t alpha)
{
    int w = 0;
    while (*p) {
        uint32_t cp = mp_utf8_next(&p);
        if (cp == '\n') break;
        resolved_glyph_t rg = resolve_glyph(id, cp);
        if (rg.adv > limit - w) break;
        if (c) draw_resolved_glyph(c, x + w, y, &rg, color, alpha);
        w += rg.adv;
    }
    return w;
}

int mp_font_measure(mp_font_id_t id, const char *utf8)
{
    if (!utf8) return 0;
    if ((unsigned)id >= MP_FONT_COUNT) id = MP_FONT_BODY;
    return line_run(NULL, id, 0, 0, utf8, INT_MAX, 0, 0);
}

void mp_font_draw(mp_canvas_t *c, mp_font_id_t id, int x, int y,
                  const char *utf8, uint16_t color, uint8_t alpha)
{
    if (!c || !utf8 || alpha <= 3u) return;
    if ((unsigned)id >= MP_FONT_COUNT) id = MP_FONT_BODY;
    line_run(c, id, x, y, utf8, INT_MAX, color, alpha);
}

static void draw_aligned(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                         mp_align_t align, const char *text, uint16_t color, uint8_t alpha,
                         bool ellipsize)
{
    if (!c || !text || max_w <= 0 || alpha <= 3u) return;
    if ((unsigned)id >= MP_FONT_COUNT) id = MP_FONT_BODY;
#ifdef MP_UI_INSPECT
    /* Check the original label before truncation can hide a layout problem. */
    mp_review_text(id, max_w, text);
#endif
    mp_rect_t saved = c->clip;
    int left = x > saved.x0 ? x : saved.x0;
    int right = x + max_w < saved.x1 ? x + max_w : saved.x1;
    if (left >= right) return;

    int width = (ellipsize || align != MP_ALIGN_LEFT) ? mp_font_measure(id, text) : 0;
    int limit = INT_MAX;
    if (ellipsize && width > max_w) {
        int dots = mp_font_measure(id, "...");
        if (dots > max_w) return;
        limit = line_run(NULL, id, 0, 0, text, max_w - dots, 0, 0);
        width = limit + dots;
    }
    if (align == MP_ALIGN_CENTER) x += (max_w - width) / 2;
    else if (align == MP_ALIGN_RIGHT) x += max_w - width;

    c->clip.x0 = (int16_t)left;
    c->clip.x1 = (int16_t)right;
    line_run(c, id, x, y, text, limit, color, alpha);
    if (limit != INT_MAX) line_run(c, id, x + limit, y, "...", INT_MAX, color, alpha);
    c->clip = saved;
}

void mp_font_draw_aligned(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          mp_align_t align, const char *utf8, uint16_t color, uint8_t alpha)
{
    draw_aligned(c, id, x, y, max_w, align, utf8, color, alpha, false);
}

void mp_font_draw_ellipsized(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                             mp_align_t align, const char *utf8, uint16_t color)
{
    draw_aligned(c, id, x, y, max_w, align, utf8, color, 255, true);
}

static inline bool is_ascii_word_char(uint32_t cp)
{
    return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') ||
           (cp >= 'a' && cp <= 'z') || cp == '=' || cp == '.' || cp == '-' || cp == '%' || cp == '_';
}

static inline bool is_kinsoku_no_start(uint32_t cp)
{
    return cp == 0x3002u || cp == 0xFF0Cu || cp == 0x3001u || cp == 0xFF01u ||
           cp == 0xFF1Fu || cp == 0xFF1Bu || cp == 0xFF1Au || cp == 0x201Du ||
           cp == 0x2019u || cp == 0xFF09u || cp == 0x300Bu || cp == 0x300Du ||
           cp == 0x300Fu || cp == 0x3011u || cp == '.' || cp == ',' ||
           cp == '!' || cp == '?' || cp == ';' || cp == ':';
}

/* Null canvas measures exactly the same line breaks as drawing. */
static int layout_wrapped(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          int max_lines, const char *utf8, uint16_t color, uint8_t alpha)
{
    if (!utf8 || !*utf8 || max_w <= 0 || max_lines <= 0) return 0;
    if ((unsigned)id >= (unsigned)MP_FONT_COUNT) id = MP_FONT_BODY;
    const mp_font_face_t *face = &g_mp_fonts[id];
    int lh = face->line_height + 4;
    int line = 0;
    int cx = x;
    int cy = y;
    bool prev_was_word = false;
    const char *p = utf8;

    while (*p && line < max_lines) {
        const char *tok_start = p;
        uint32_t cp = mp_utf8_next(&p);
        if (cp == '\n') {
            line++;
            cx = x;
            cy += lh;
            prev_was_word = false;
            continue;
        }
        bool is_word = is_ascii_word_char(cp);
        /* Measure contiguous ASCII alphanumeric tokens ONCE at word start (O(N), not O(N^2)) */
        if (is_word && !prev_was_word && cx > x) {
            int tok_w = 0;
            const char *q = tok_start;
            while (*q) {
                const char *prev = q;
                uint32_t tc = mp_utf8_next(&q);
                if (!is_ascii_word_char(tc)) { q = prev; break; }
                resolved_glyph_t trg = resolve_glyph(id, tc);
                tok_w += (int)trg.adv;
            }
            if (tok_w <= max_w && (cx - x) + tok_w > max_w) {
                line++;
                if (line >= max_lines) break;
                cx = x;
                cy += lh;
            }
        }
        prev_was_word = is_word;

        resolved_glyph_t rg = resolve_glyph(id, cp);
        int adv = (int)rg.adv;
        int limit_w = is_kinsoku_no_start(cp) ? (max_w + adv + 2) : max_w;
        if (cx > x && (cx - x) + adv > limit_w) {
            line++;
            if (line >= max_lines) break;
            cx = x;
            cy += lh;
            if (cp == ' ') continue;
        }
        if (c) draw_resolved_glyph(c, cx, cy, &rg, color, alpha);
        cx += adv;
    }
    return (line < max_lines ? line + 1 : max_lines) * lh;
}

void mp_font_draw_wrapped(mp_canvas_t *c, mp_font_id_t id, int x, int y, int max_w,
                          int max_lines, const char *utf8, uint16_t color, uint8_t alpha)
{
    if (c && alpha > 3u)
        layout_wrapped(c, id, x, y, max_w, max_lines, utf8, color, alpha);
}

int mp_font_measure_wrapped_h(mp_font_id_t id, int max_w, const char *utf8)
{
    return layout_wrapped(NULL, id, 0, 0, max_w, INT_MAX, utf8, 0, 0);
}

void mp_font_draw_vertical(mp_canvas_t *c, mp_font_id_t id, int cx, int y, int step_y,
                           const char *utf8, uint16_t color, uint8_t alpha)
{
    if (!c || !utf8 || alpha <= 3u) return;
    if ((unsigned)id >= (unsigned)MP_FONT_COUNT) id = MP_FONT_BODY;
    if (step_y <= 0) step_y = g_mp_fonts[id].line_height + 2;
    int cy = y;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = mp_utf8_next(&p);
        if (cp == '\n') continue;
        resolved_glyph_t rg = resolve_glyph(id, cp);
        draw_resolved_glyph(c, cx - (int)rg.adv / 2, cy, &rg, color, alpha);
        cy += step_y;
    }
}
