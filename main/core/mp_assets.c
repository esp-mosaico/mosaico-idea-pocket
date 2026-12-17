// SPDX-License-Identifier: Apache-2.0
#include "mp_assets.h"
#include "mp_font.h"
#include "mp_vibe_icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp32s31/rom/tjpgd.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mmap_assets.h"
#include "mosaico_product_assets.h"

static const char *TAG = "mp_assets";
static mmap_assets_handle_t s_mmap_handle = NULL;
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

static const uint8_t *s_pack_base = NULL;
static size_t s_pack_size = 0u;
static const uint8_t *s_icons;
static size_t s_icons_size;
static bool s_pack_attempted = false;
#ifndef ESP_PLATFORM
static uint8_t *s_pack_heap = NULL;
static uint8_t *s_gfb_heap = NULL;
#endif

void *mp_asset_alloc_psram(size_t bytes)
{
    if (bytes == 0u) return NULL;
#ifdef ESP_PLATFORM
    void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
    return p;
#else
    return malloc(bytes);
#endif
}

void mp_asset_free(void *ptr)
{
    if (!ptr) return;
#ifdef ESP_PLATFORM
    heap_caps_free(ptr);
#else
    free(ptr);
#endif
}

static bool validate_fortune_pack(const uint8_t *base, size_t size)
{
    if (!base || size < sizeof(mp_fp_header_t)) return false;
    mp_fp_header_t hdr;
    memcpy(&hdr, base, sizeof(hdr));
    if (hdr.magic != MPFP_MAGIC || hdr.version != MPFP_VERSION) return false;
    if (hdr.total_size == 0u || hdr.total_size > size) return false;
    if (hdr.images_off + (size_t)hdr.image_count * sizeof(mp_fp_img_entry_t) > hdr.total_size) return false;
    if (hdr.glyphs_off + (size_t)hdr.glyph_count * sizeof(mp_fp_glyph_entry_t) > hdr.total_size) return false;
    if (hdr.extra_cjk_off + (size_t)hdr.extra_cjk_count * sizeof(mp_fp_extra_cjk_t) > hdr.total_size) return false;
    if (hdr.lots_off + (size_t)hdr.lot_count * sizeof(mp_fp_lot_t) > hdr.total_size) return false;
    if (hdr.answers_off + (size_t)hdr.answer_count * sizeof(mp_fp_answer_t) > hdr.total_size) return false;
    if (hdr.tarots_off + (size_t)hdr.tarot_count * sizeof(mp_fp_tarot_t) > hdr.total_size) return false;
    if (hdr.bodies_off + (size_t)hdr.astro_body_count * sizeof(mp_fp_astro_body_t) > hdr.total_size) return false;
    if (hdr.signs_off + (size_t)hdr.astro_sign_count * sizeof(mp_fp_astro_sign_t) > hdr.total_size) return false;
    if (hdr.houses_off + (size_t)hdr.astro_house_count * sizeof(mp_fp_astro_house_t) > hdr.total_size) return false;
    if (hdr.helps_off + (size_t)hdr.help_count * sizeof(mp_fp_help_t) > hdr.total_size) return false;
    if (hdr.strings_off >= hdr.total_size) return false;
    return true;
}

bool mp_assets_get_fortune_pack(mp_fortune_pack_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));

    if (!s_pack_attempted) {
        s_pack_attempted = true;
#ifdef ESP_PLATFORM
        mmap_assets_config_t cfg = mosaico_product_assets_config_default();
        esp_err_t err = mmap_assets_new(&cfg, &s_mmap_handle);
        if (err != ESP_OK || !s_mmap_handle) {
            ESP_LOGW(TAG, "product_assets mmap mount failed: %s", esp_err_to_name(err));
            return false;
        }
        for (int i = 0; i < mmap_assets_get_stored_files(s_mmap_handle); ++i) {
            const uint8_t *mem = mmap_assets_get_mem(s_mmap_handle, i);
            int bytes = mmap_assets_get_size(s_mmap_handle, i);
            if (!mem || bytes < 8) continue;
            if (validate_fortune_pack(mem, (size_t)bytes)) {
                s_pack_base = mem;
                s_pack_size = (size_t)bytes;
            } else if (!memcmp(mem, "VIC2", 4)) {
                s_icons = mem;
                s_icons_size = (size_t)bytes;
            }
        }
#else
#ifdef MP_PRODUCT_ASSETS_DIR
        FILE *icons = fopen(MP_PRODUCT_ASSETS_DIR "/vibe_icons.bin", "rb");
        if (icons) {
            if (fseek(icons, 0, SEEK_END) == 0) {
                long bytes = ftell(icons);
                rewind(icons);
                if (bytes >= 8 && bytes < 512 * 1024) {
                    uint8_t *data = malloc((size_t)bytes);
                    if (data && fread(data, 1, (size_t)bytes, icons) == (size_t)bytes) {
                        s_icons = data;
                        s_icons_size = (size_t)bytes;
                    } else free(data);
                }
            }
            fclose(icons);
        }
#endif
        const char *cands[5] = {
#ifdef MP_PRODUCT_ASSETS_DIR
            MP_PRODUCT_ASSETS_DIR "/fortune_pack.bin",
#else
            NULL,
#endif
            "assets/fortune_pack.bin",
            "../assets/fortune_pack.bin",
            "../../assets/fortune_pack.bin",
            "demo/mosaico-pocket/assets/fortune_pack.bin",
        };
        for (int i = 0; i < 5; ++i) {
            if (!cands[i]) continue;
            FILE *f = fopen(cands[i], "rb");
            if (!f) continue;
            if (fseek(f, 0, SEEK_END) == 0) {
                long fsz = ftell(f);
                if (fsz > (long)sizeof(mp_fp_header_t) && fsz < (long)(8 * 1024 * 1024)) {
                    rewind(f);
                    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
                    if (buf) {
                        if (fread(buf, 1u, (size_t)fsz, f) == (size_t)fsz &&
                            validate_fortune_pack(buf, (size_t)fsz)) {
                            s_pack_heap = buf;
                            s_pack_base = buf;
                            s_pack_size = (size_t)fsz;
                            fclose(f);
                            break;
                        }
                        free(buf);
                    }
                }
            }
            fclose(f);
        }
        /* Also attach the built GSPB/GFB1 6,651-CJK font bundle on Host Sim if present */
        if (!s_gfb_heap) {
            const char *gcands[3] = {
#ifdef MP_PRODUCT_ASSETS_DIR
                MP_PRODUCT_ASSETS_DIR "/../build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
#else
                NULL,
#endif
                "build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
                "../build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
            };
            for (int i = 0; i < 3; ++i) {
                if (!gcands[i]) continue;
                FILE *gf = fopen(gcands[i], "rb");
                if (!gf) continue;
                if (fseek(gf, 0, SEEK_END) == 0) {
                    long gsz = ftell(gf);
                    if (gsz > 1024 && gsz < (long)(8 * 1024 * 1024)) {
                        rewind(gf);
                        uint8_t *gb = (uint8_t *)malloc((size_t)gsz);
                        if (gb && fread(gb, 1u, (size_t)gsz, gf) == (size_t)gsz &&
                            mp_font_attach_gfb_bundle(gb, (size_t)gsz)) {
                            s_gfb_heap = gb;
                            fclose(gf);
                            break;
                        }
                        free(gb);
                    }
                }
                fclose(gf);
            }
        }
#endif
    }

    if (!s_pack_base || s_pack_size < sizeof(mp_fp_header_t)) return false;
    out->base = s_pack_base;
    out->size = s_pack_size;
    out->hdr = (const mp_fp_header_t *)s_pack_base;
    if (out->hdr->extra_cjk_count > 0u) {
        mp_font_attach_extra_cjk(
            (const mp_extra_cjk_glyph_t *)(out->base + out->hdr->extra_cjk_off),
            out->hdr->extra_cjk_count,
            out->base, out->hdr->total_size);
    }
    return true;
}

#ifndef ESP_PLATFORM
static uint8_t *s_orbit_clip;
#endif

const uint8_t *mp_assets_orbit_hello(bool lang_en, uint32_t *samples)
{
    if (!samples) return NULL;
    *samples = 0;
    /* ORV2 contains two little-endian sample counts, then Chinese and English PCM. */
    enum { HEADER_SIZE = 12, MAX_SAMPLES = 5 * 16000, MAX_BYTES = HEADER_SIZE + 4 * MAX_SAMPLES };
    const uint8_t *clip = NULL;
    size_t bytes = 0;
#ifdef ESP_PLATFORM
    if (!s_pack_attempted) {
        mp_fortune_pack_t pack;
        (void)mp_assets_get_fortune_pack(&pack);
    }
    if (!s_mmap_handle) return NULL;
    for (int i = 0; i < mmap_assets_get_stored_files(s_mmap_handle); ++i) {
        const uint8_t *mem = mmap_assets_get_mem(s_mmap_handle, i);
        int len = mmap_assets_get_size(s_mmap_handle, i);
        if (mem && len >= HEADER_SIZE && !memcmp(mem, "ORV2", 4)) {
            clip = mem;
            bytes = (size_t)len;
            break;
        }
    }
#elif defined(MP_PRODUCT_ASSETS_DIR)
    static size_t loaded;
    if (!s_orbit_clip) {
        FILE *fp = fopen(MP_PRODUCT_ASSETS_DIR "/orbit_hello.bin","rb");
        if (!fp) return NULL;
        fseek(fp,0,SEEK_END);
        long len = ftell(fp);
        rewind(fp);
        if (len > HEADER_SIZE && len <= MAX_BYTES) {
            uint8_t *mem = malloc((size_t)len);
            if (mem && fread(mem,1,(size_t)len,fp) == (size_t)len) {
                s_orbit_clip = mem;
                loaded = (size_t)len;
            } else free(mem);
        }
        fclose(fp);
    }
    clip = s_orbit_clip;
    bytes = loaded;
#endif
    if (!clip || bytes <= HEADER_SIZE || bytes > MAX_BYTES || memcmp(clip, "ORV2", 4)) return NULL;
    uint32_t zh, en;
    memcpy(&zh, clip + 4, sizeof(zh));
    memcpy(&en, clip + 8, sizeof(en));
    if (!zh || !en || zh > MAX_SAMPLES || en > MAX_SAMPLES ||
        2u * (zh + en) != bytes - HEADER_SIZE) return NULL;
    *samples = lang_en ? en : zh;
    return clip + HEADER_SIZE + (lang_en ? 2u * zh : 0);
}

void mp_assets_deinit(void)
{
    mp_font_attach_extra_cjk(NULL, 0u, NULL, 0u);
#ifdef ESP_PLATFORM
    if (s_mmap_handle) {
        (void)mmap_assets_del(s_mmap_handle);
        s_mmap_handle = NULL;
    }
#else
    if (s_gfb_heap) {
        (void)mp_font_attach_gfb_bundle(NULL, 0u);
        free(s_gfb_heap);
        s_gfb_heap = NULL;
    }
    free(s_orbit_clip);
    s_orbit_clip = NULL;
    free((void *)s_icons);
    free(s_pack_heap);
    s_pack_heap = NULL;
#endif
    s_pack_base = NULL;
    s_pack_size = 0u;
    s_icons = NULL;
    s_icons_size = 0;
    s_pack_attempted = false;
}

const char *mp_fp_str(const mp_fortune_pack_t *pk, uint32_t off)
{
    if (!pk || !pk->base || !pk->hdr) return "";
    size_t abs_off = (size_t)pk->hdr->strings_off + (size_t)off;
    if (abs_off >= pk->hdr->total_size) return "";
    return (const char *)(pk->base + abs_off);
}

const mp_fp_lot_t *mp_fp_lot(const mp_fortune_pack_t *pk, int index)
{
    if (!pk || !pk->base || !pk->hdr || index < 0 || index >= (int)pk->hdr->lot_count) return NULL;
    return ((const mp_fp_lot_t *)(pk->base + pk->hdr->lots_off)) + index;
}

const mp_fp_answer_t *mp_fp_answer(const mp_fortune_pack_t *pk, int index)
{
    if (!pk || !pk->base || !pk->hdr || index < 0 || index >= (int)pk->hdr->answer_count) return NULL;
    return ((const mp_fp_answer_t *)(pk->base + pk->hdr->answers_off)) + index;
}

const mp_fp_tarot_t *mp_fp_tarot(const mp_fortune_pack_t *pk, int index)
{
    if (!pk || !pk->base || !pk->hdr || index < 0 || index >= (int)pk->hdr->tarot_count) return NULL;
    return ((const mp_fp_tarot_t *)(pk->base + pk->hdr->tarots_off)) + index;
}

const char *mp_fp_major_refl(const mp_fortune_pack_t *pk, int major_idx)
{
    if (!pk || !pk->base || !pk->hdr || major_idx < 0 || major_idx >= 22) return "";
    const uint32_t *tbl = (const uint32_t *)(pk->base + pk->hdr->major_refl_off);
    return mp_fp_str(pk, tbl[major_idx]);
}

const char *mp_fp_suit_ctx(const mp_fortune_pack_t *pk, int suit_idx)
{
    if (!pk || !pk->base || !pk->hdr || suit_idx < 0 || suit_idx >= 4) return "";
    const uint32_t *tbl = (const uint32_t *)(pk->base + pk->hdr->suit_ctx_off);
    return mp_fp_str(pk, tbl[suit_idx]);
}

const mp_fp_astro_body_t *mp_fp_astro_body(const mp_fortune_pack_t *pk, int index)
{
    if (!pk || !pk->base || !pk->hdr || index < 0 || index >= (int)pk->hdr->astro_body_count) return NULL;
    return ((const mp_fp_astro_body_t *)(pk->base + pk->hdr->bodies_off)) + index;
}

const mp_fp_astro_sign_t *mp_fp_astro_sign(const mp_fortune_pack_t *pk, int index)
{
    if (!pk || !pk->base || !pk->hdr || index < 0 || index >= (int)pk->hdr->astro_sign_count) return NULL;
    return ((const mp_fp_astro_sign_t *)(pk->base + pk->hdr->signs_off)) + index;
}

const mp_fp_astro_house_t *mp_fp_astro_house(const mp_fortune_pack_t *pk, int index)
{
    if (!pk || !pk->base || !pk->hdr || index < 0 || index >= (int)pk->hdr->astro_house_count) return NULL;
    return ((const mp_fp_astro_house_t *)(pk->base + pk->hdr->houses_off)) + index;
}

const mp_fp_help_t *mp_fp_help(const mp_fortune_pack_t *pk, int mode_idx)
{
    if (!pk || !pk->base || !pk->hdr || mode_idx < 0 || mode_idx >= (int)pk->hdr->help_count) return NULL;
    return ((const mp_fp_help_t *)(pk->base + pk->hdr->helps_off)) + mode_idx;
}

const uint8_t *mp_fp_glyph(const mp_fortune_pack_t *pk, int glyph_idx, int *out_w, int *out_h)
{
    if (!pk || !pk->base || !pk->hdr || glyph_idx < 0 || glyph_idx >= (int)pk->hdr->glyph_count) {
        return NULL;
    }
    const mp_fp_glyph_entry_t *e = ((const mp_fp_glyph_entry_t *)(pk->base + pk->hdr->glyphs_off)) + glyph_idx;
    size_t need = ((size_t)e->width * (size_t)e->height + 1u) / 2u;
    if ((size_t)e->offset + need > pk->hdr->total_size) return NULL;
    if (out_w) *out_w = (int)e->width;
    if (out_h) *out_h = (int)e->height;
    return pk->base + e->offset;
}

bool mp_fp_image_dims(const mp_fortune_pack_t *pk, int img_id, int *out_w, int *out_h)
{
    if (!pk || !pk->base || !pk->hdr || img_id < 0 || img_id >= (int)pk->hdr->image_count) return false;
    const mp_fp_img_entry_t *e = ((const mp_fp_img_entry_t *)(pk->base + pk->hdr->images_off)) + img_id;
    if (out_w) *out_w = (int)e->width;
    if (out_h) *out_h = (int)e->height;
    return true;
}

/* ============================================================================
 * JPEG -> RGB565 Decoder (ESP32-S31 Silicon Mask ROM tjpgd / Host ImageIO)
 * ========================================================================== */
#ifdef ESP_PLATFORM
typedef struct {
    const uint8_t *src;
    size_t len;
    size_t pos;
    uint16_t *dst;
    int dst_w;
    int dst_h;
} rom_jpg_ctx_t;

static UINT rom_jpg_in(JDEC *jd, BYTE *buff, UINT nbyte)
{
    rom_jpg_ctx_t *c = (rom_jpg_ctx_t *)jd->device;
    size_t rem = (c->pos < c->len) ? (c->len - c->pos) : 0u;
    UINT take = (nbyte < rem) ? nbyte : (UINT)rem;
    if (buff && take > 0u) {
        memcpy(buff, c->src + c->pos, take);
    }
    c->pos += take;
    return take;
}

static UINT rom_jpg_out(JDEC *jd, void *bitmap, JRECT *rect)
{
    rom_jpg_ctx_t *c = (rom_jpg_ctx_t *)jd->device;
    const uint8_t *rgb = (const uint8_t *)bitmap;
    int rw = (int)(rect->right - rect->left + 1);
    for (int y = rect->top; y <= rect->bottom; ++y) {
        if (y >= c->dst_h) break;
        uint16_t *row = c->dst + (size_t)y * (size_t)c->dst_w + rect->left;
        const uint8_t *s = rgb + (size_t)(y - rect->top) * (size_t)rw * 3u;
        int w_copy = rw;
        if (rect->left + w_copy > c->dst_w) w_copy = c->dst_w - rect->left;
        for (int x = 0; x < w_copy; ++x) {
            uint8_t r = s[x * 3 + 0];
            uint8_t g = s[x * 3 + 1];
            uint8_t b = s[x * 3 + 2];
            row[x] = (uint16_t)(((uint16_t)(r & 0xF8u) << 8) |
                                ((uint16_t)(g & 0xFCu) << 3) |
                                ((uint16_t)(b >> 3)));
        }
    }
    return 1u;
}
#endif

bool mp_jpeg_decode_rgb565(const uint8_t *jpg_data, size_t jpg_len,
                           uint16_t *dst_rgb565, size_t dst_cap_pixels,
                           int *out_w, int *out_h)
{
    if (!jpg_data || jpg_len < 4u || !dst_rgb565 || dst_cap_pixels == 0u) return false;
#ifdef ESP_PLATFORM
    /* Allocate 4 KiB ROM tjpgd work pool in PSRAM (0 B internal SRAM) */
    uint8_t *work = (uint8_t *)mp_asset_alloc_psram(4096u);
    if (!work) return false;
    JDEC jdec;
    rom_jpg_ctx_t ctx = {
        .src = jpg_data, .len = jpg_len, .pos = 0u,
        .dst = dst_rgb565, .dst_w = 0, .dst_h = 0,
    };
    JRESULT jr = jd_prepare(&jdec, rom_jpg_in, work, 4096u, &ctx);
    if (jr != JDR_OK || jdec.width == 0u || jdec.height == 0u ||
        (size_t)jdec.width * (size_t)jdec.height > dst_cap_pixels) {
        mp_asset_free(work);
        return false;
    }
    ctx.dst_w = (int)jdec.width;
    ctx.dst_h = (int)jdec.height;
    jr = jd_decomp(&jdec, rom_jpg_out, 0u);
    mp_asset_free(work);
    if (jr != JDR_OK) return false;
    if (out_w) *out_w = ctx.dst_w;
    if (out_h) *out_h = ctx.dst_h;
    return true;
#elif defined(__APPLE__)
    CFDataRef cf_data = CFDataCreateWithBytesNoCopy(
        kCFAllocatorDefault, jpg_data, (CFIndex)jpg_len, kCFAllocatorNull);
    if (!cf_data) return false;
    CGImageSourceRef src = CGImageSourceCreateWithData(cf_data, NULL);
    CFRelease(cf_data);
    if (!src) return false;
    CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, NULL);
    CFRelease(src);
    if (!img) return false;

    size_t w = CGImageGetWidth(img);
    size_t h = CGImageGetHeight(img);
    if (w == 0u || h == 0u || w * h > dst_cap_pixels) {
        CGImageRelease(img);
        return false;
    }
    uint8_t *rgba = (uint8_t *)malloc(w * h * 4u);
    if (!rgba) {
        CGImageRelease(img);
        return false;
    }
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef cg = CGBitmapContextCreate(
        rgba, w, h, 8, w * 4u, cs,
        (CGBitmapInfo)kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(cs);
    if (!cg) {
        free(rgba);
        CGImageRelease(img);
        return false;
    }
    CGContextDrawImage(cg, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), img);
    CGContextRelease(cg);
    CGImageRelease(img);

    size_t n = w * h;
    for (size_t i = 0u; i < n; ++i) {
        uint8_t r = rgba[i * 4u + 0u];
        uint8_t g = rgba[i * 4u + 1u];
        uint8_t b = rgba[i * 4u + 2u];
        dst_rgb565[i] = (uint16_t)(((uint16_t)(r & 0xF8u) << 8) |
                                   ((uint16_t)(g & 0xFCu) << 3) |
                                   ((uint16_t)(b >> 3)));
    }
    free(rgba);
    if (out_w) *out_w = (int)w;
    if (out_h) *out_h = (int)h;
    return true;
#else
    (void)out_w;
    (void)out_h;
    return false;
#endif
}

bool mp_fp_decode_image(const mp_fortune_pack_t *pk, int img_id,
                        uint16_t *dst_rgb565, size_t dst_cap_pixels,
                        int *out_w, int *out_h)
{
    if (!pk || !pk->base || !pk->hdr || img_id < 0 || img_id >= (int)pk->hdr->image_count) return false;
    const mp_fp_img_entry_t *e = ((const mp_fp_img_entry_t *)(pk->base + pk->hdr->images_off)) + img_id;
    if ((size_t)e->offset + (size_t)e->size > pk->hdr->total_size) return false;
    return mp_jpeg_decode_rgb565(pk->base + e->offset, e->size, dst_rgb565, dst_cap_pixels, out_w, out_h);
}

/* ============================================================================
 * Fast RGB565 Blending & Geometric Blit Primitives
 * ========================================================================== */
static inline uint16_t px_blend_mode(uint16_t dst, uint16_t src,
                                     mp_blend_mode_t mode, uint8_t alpha)
{
    uint16_t out = src;
    if (mode == MP_BLEND_LIGHTEN) {
        uint32_t dr = (dst >> 11) & 31u, dg = (dst >> 5) & 63u, db = dst & 31u;
        uint32_t sr = (src >> 11) & 31u, sg = (src >> 5) & 63u, sb = src & 31u;
        uint32_t r = (sr > dr) ? sr : dr;
        uint32_t g = (sg > dg) ? sg : dg;
        uint32_t b = (sb > db) ? sb : db;
        out = (uint16_t)((r << 11) | (g << 5) | b);
    } else if (mode == MP_BLEND_MULTIPLY) {
        uint32_t dr = (dst >> 11) & 31u, dg = (dst >> 5) & 63u, db = dst & 31u;
        uint32_t sr = (src >> 11) & 31u, sg = (src >> 5) & 63u, sb = src & 31u;
        uint32_t r = (dr * sr + 15u) / 31u;
        uint32_t g = (dg * sg + 31u) / 63u;
        uint32_t b = (db * sb + 15u) / 31u;
        out = (uint16_t)((r << 11) | (g << 5) | b);
    }
    if (alpha >= 254u) return out;
    if (alpha == 0u) return dst;
    return mp_blend565(dst, out, alpha);
}

static inline uint16_t px_shade(uint16_t c, uint16_t scale_256)
{
    if (scale_256 >= 256u) return c;
    uint32_t r = (((c >> 11) & 31u) * scale_256) >> 8;
    uint32_t g = (((c >> 5) & 63u) * scale_256) >> 8;
    uint32_t b = ((c & 31u) * scale_256) >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

void mp_blit_rgb565_ex(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                       int dx, int dy, mp_blend_mode_t blend, uint8_t alpha)
{
    if (!fb || !fb->pixels || !src || sw <= 0 || sh <= 0 || alpha == 0u) return;
    int x0 = dx < 0 ? 0 : dx;
    int y0 = dy < 0 ? 0 : dy;
    int x1 = dx + sw > fb->width ? fb->width : dx + sw;
    int y1 = dy + sh > fb->height ? fb->height : dy + sh;
    if (x0 >= x1 || y0 >= y1) return;

    mp_canvas_mark_dirty(fb, x0, y0, x1 - 1, y1 - 1);
    int w = x1 - x0;
    int sx0 = x0 - dx;
    if (blend == MP_BLEND_OPAQUE && alpha >= 254u) {
        for (int y = y0; y < y1; ++y) {
            memcpy(&fb->pixels[(size_t)y * (size_t)fb->width + (size_t)x0],
                   &src[(size_t)(y - dy) * (size_t)sw + (size_t)sx0],
                   (size_t)w * sizeof(uint16_t));
        }
        return;
    }
    for (int y = y0; y < y1; ++y) {
        uint16_t *drow = &fb->pixels[(size_t)y * (size_t)fb->width + (size_t)x0];
        const uint16_t *srow = &src[(size_t)(y - dy) * (size_t)sw + (size_t)sx0];
        for (int x = 0; x < w; ++x) {
            drow[x] = px_blend_mode(drow[x], srow[x], blend, alpha);
        }
    }
}

void mp_blit_rgb565_scaled(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                           int dx, int dy, int dw, int dh,
                           mp_blend_mode_t blend, uint8_t alpha)
{
    if (!fb || !fb->pixels || !src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || alpha == 0u) return;
    if (dw == sw && dh == sh) {
        mp_blit_rgb565_ex(fb, src, sw, sh, dx, dy, blend, alpha);
        return;
    }
    int x0 = dx < 0 ? 0 : dx;
    int y0 = dy < 0 ? 0 : dy;
    int x1 = dx + dw > fb->width ? fb->width : dx + dw;
    int y1 = dy + dh > fb->height ? fb->height : dy + dh;
    if (x0 >= x1 || y0 >= y1) return;

    mp_canvas_mark_dirty(fb, x0, y0, x1 - 1, y1 - 1);
    uint32_t step_x = ((uint32_t)sw << 16) / (uint32_t)dw;
    uint32_t step_y = ((uint32_t)sh << 16) / (uint32_t)dh;
    uint32_t sy_fp = (uint32_t)(y0 - dy) * step_y;
    uint32_t sx_start = (uint32_t)(x0 - dx) * step_x;
    for (int y = y0; y < y1; ++y, sy_fp += step_y) {
        int sy = (int)(sy_fp >> 16);
        if (sy >= sh) sy = sh - 1;
        const uint16_t *srow = src + (size_t)sy * (size_t)sw;
        uint16_t *drow = fb->pixels + (size_t)y * (size_t)fb->width;
        uint32_t sx_fp = sx_start;
        if (blend == MP_BLEND_OPAQUE && alpha >= 254u) {
            for (int x = x0; x < x1; ++x, sx_fp += step_x) {
                int sx = (int)(sx_fp >> 16);
                if (sx >= sw) sx = sw - 1;
                drow[x] = srow[sx];
            }
        } else {
            for (int x = x0; x < x1; ++x, sx_fp += step_x) {
                int sx = (int)(sx_fp >> 16);
                if (sx >= sw) sx = sw - 1;
                drow[x] = px_blend_mode(drow[x], srow[sx], blend, alpha);
            }
        }
    }
}

void mp_blit_rgb565_xform(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                          float dst_cx, float dst_cy,
                          float scale_x, float scale_y, float angle_rad,
                          mp_blend_mode_t blend, uint8_t alpha)
{
    if (!fb || !fb->pixels || !src || sw <= 0 || sh <= 0 || alpha == 0u) return;
    float asx = scale_x < 0.0f ? -scale_x : scale_x;
    float asy = scale_y < 0.0f ? -scale_y : scale_y;
    if (asx < 0.015f || asy < 0.015f) return;

    /* Axis-aligned fast path when angle is ~0 */
    if (angle_rad > -0.002f && angle_rad < 0.002f && scale_x > 0.0f && scale_y > 0.0f) {
        int dw = (int)((float)sw * scale_x + 0.5f);
        int dh = (int)((float)sh * scale_y + 0.5f);
        int dx = (int)(dst_cx - (float)dw * 0.5f + 0.5f);
        int dy = (int)(dst_cy - (float)dh * 0.5f + 0.5f);
        mp_blit_rgb565_scaled(fb, src, sw, sh, dx, dy, dw, dh, blend, alpha);
        return;
    }

    float c = mp_cosf(angle_rad);
    float s = mp_sinf(angle_rad);
    float hw = (float)sw * 0.5f * asx;
    float hh = (float)sh * 0.5f * asy;
    float ac = c < 0.0f ? -c : c;
    float as = s < 0.0f ? -s : s;
    float bx = hw * ac + hh * as + 2.0f;
    float by = hw * as + hh * ac + 2.0f;

    int x0 = (int)(dst_cx - bx);
    int y0 = (int)(dst_cy - by);
    int x1 = (int)(dst_cx + bx) + 1;
    int y1 = (int)(dst_cy + by) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x0 >= x1 || y0 >= y1) return;

    mp_canvas_mark_dirty(fb, x0, y0, x1 - 1, y1 - 1);

    /* Inverse affine step in 16.16 fixed point for inner-loop speed */
    float inv_sx = 1.0f / scale_x;
    float inv_sy = 1.0f / scale_y;
    int32_t dudx = (int32_t)(c * inv_sx * 65536.0f);
    int32_t dvdx = (int32_t)(-s * inv_sy * 65536.0f);
    int32_t dudy = (int32_t)(s * inv_sx * 65536.0f);
    int32_t dvdy = (int32_t)(c * inv_sy * 65536.0f);
    float scx = (float)sw * 0.5f;
    float scy = (float)sh * 0.5f;

    float dx0 = (float)x0 + 0.5f - dst_cx;
    float dy0 = (float)y0 + 0.5f - dst_cy;
    int32_t u_row = (int32_t)(((dx0 * c + dy0 * s) * inv_sx + scx) * 65536.0f);
    int32_t v_row = (int32_t)(((-dx0 * s + dy0 * c) * inv_sy + scy) * 65536.0f);

    for (int y = y0; y < y1; ++y, u_row += dudy, v_row += dvdy) {
        int32_t u = u_row;
        int32_t v = v_row;
        uint16_t *drow = fb->pixels + (size_t)y * (size_t)fb->width;
        for (int x = x0; x < x1; ++x, u += dudx, v += dvdx) {
            int su = u >> 16;
            int sv = v >> 16;
            if ((unsigned)su < (unsigned)sw && (unsigned)sv < (unsigned)sh) {
                uint16_t sp = src[(size_t)sv * (size_t)sw + (size_t)su];
                if (blend == MP_BLEND_OPAQUE && alpha >= 254u) {
                    drow[x] = sp;
                } else {
                    drow[x] = px_blend_mode(drow[x], sp, blend, alpha);
                }
            }
        }
    }
}

void mp_blit_rgb565_strip(mp_canvas_t *fb, const uint16_t *src, int sw, int sh,
                          int sx0, int sx1, int sy0, int sy1,
                          float dst_x0, float dst_y0, float dst_w, float dst_h,
                          uint16_t shade_256)
{
    if (!fb || !fb->pixels || !src || sw <= 0 || sh <= 0) return;
    if (sx0 < 0) sx0 = 0;
    if (sx1 > sw) sx1 = sw;
    if (sy0 < 0) sy0 = 0;
    if (sy1 > sh) sy1 = sh;
    int sspan_x = sx1 - sx0;
    int sspan_y = sy1 - sy0;
    if (sspan_x <= 0 || sspan_y <= 0 || dst_h < 1.0f) return;

    bool flip_x = (dst_w < 0.0f);
    float left = flip_x ? (dst_x0 + dst_w) : dst_x0;
    float width = flip_x ? -dst_w : dst_w;
    if (width < 0.8f) return;

    int x0 = (int)(left);
    int x1 = (int)(left + width + 0.99f);
    int y0 = (int)(dst_y0);
    int y1 = (int)(dst_y0 + dst_h + 0.5f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x0 >= x1 || y0 >= y1) return;

    mp_canvas_mark_dirty(fb, x0, y0, x1 - 1, y1 - 1);
    float inv_w = (float)sspan_x / width;
    float inv_h = (float)sspan_y / dst_h;
    for (int y = y0; y < y1; ++y) {
        int sy = sy0 + (int)(((float)y - dst_y0) * inv_h);
        if (sy < sy0) sy = sy0;
        if (sy >= sy1) sy = sy1 - 1;
        const uint16_t *srow = src + (size_t)sy * (size_t)sw;
        uint16_t *drow = fb->pixels + (size_t)y * (size_t)fb->width;
        for (int x = x0; x < x1; ++x) {
            float u = ((float)x - left) * inv_w;
            int sx = flip_x ? (sx1 - 1 - (int)u) : (sx0 + (int)u);
            if (sx < sx0) sx = sx0;
            if (sx >= sx1) sx = sx1 - 1;
            drow[x] = px_shade(srow[sx], shade_256);
        }
    }
}

void mp_blit_alpha4_glyph(mp_canvas_t *fb, const uint8_t *mask4, int gw, int gh,
                          int dx, int dy, uint16_t color, uint8_t alpha)
{
    if (!fb || !fb->pixels || !mask4 || gw <= 0 || gh <= 0 || alpha == 0u) return;
    int x0 = dx < 0 ? 0 : dx;
    int y0 = dy < 0 ? 0 : dy;
    int x1 = dx + gw > fb->width ? fb->width : dx + gw;
    int y1 = dy + gh > fb->height ? fb->height : dy + gh;
    if (x0 >= x1 || y0 >= y1) return;

    mp_canvas_mark_dirty(fb, x0, y0, x1 - 1, y1 - 1);
    for (int y = y0; y < y1; ++y) {
        int sy = y - dy;
        uint16_t *drow = fb->pixels + (size_t)y * (size_t)fb->width;
        int row_idx = sy * gw;
        for (int x = x0; x < x1; ++x) {
            int idx = row_idx + (x - dx);
            uint8_t byte = mask4[idx >> 1];
            uint8_t nib = (idx & 1) ? (byte & 0x0Fu) : (byte >> 4);
            if (nib == 0u) continue;
            uint8_t a = (uint8_t)((nib * 17u * (uint32_t)alpha + 127u) / 255u);
            if (a >= 254u) drow[x] = color;
            else if (a > 0u) drow[x] = mp_blend565(drow[x], color, a);
        }
    }
}

/* Unaligned little-endian directory; icon data stays in mapped flash. */
bool mp_vibe_icon(mp_canvas_t *fb, mp_vibe_icon_t id, int cx, int cy)
{
    if (!s_pack_attempted) {
        mp_fortune_pack_t pack;
        (void)mp_assets_get_fortune_pack(&pack);
    }
    const size_t header = 8u + 8u * MP_VI_COUNT;
    if (!fb || (unsigned)id >= MP_VI_COUNT || !s_icons || s_icons_size < header ||
        memcmp(s_icons, "VIC2", 4)) return false;
    const uint8_t *entry = s_icons + 8u + 8u * id;
    uint32_t count, offset;
    memcpy(&count, s_icons + 4, 4);
    memcpy(&offset, entry + 4, 4);
    int w = entry[0] | entry[1] << 8, h = entry[2] | entry[3] << 8;
    if (count != MP_VI_COUNT || !w || !h || offset > s_icons_size - header) return false;
    const uint8_t *px = s_icons + header + offset;
    if (id >= MP_VI_QR_GUIDE_EN) {
        unsigned stride = (w + 7) / 8;
        if (w > 270 || h > 270 || stride * h > s_icons_size - header - offset) return false;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x)
                mp_gfx_pixel(fb, cx - w / 2 + x, cy - h / 2 + y,
                             (px[x / 8] & (128u >> (x & 7))) ? 0xffff : 0, 255);
            px += stride;
        }
        return true;
    }
    if (w > 64 || h > 64 || 3u * w * h > s_icons_size - header - offset) return false;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++, px += 3) {
            if (px[2]) mp_gfx_pixel(fb, cx - w / 2 + x, cy - h / 2 + y,
                                    (uint16_t)(px[0] | px[1] << 8), px[2]);
        }
    }
    return true;
}
