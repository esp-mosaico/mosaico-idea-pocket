// SPDX-License-Identifier: Apache-2.0
#include "mp_assets.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_vibe_icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_mmap_assets.h"
#include "esp_opus_dec.h"
#include "mosaico_product_assets.h"

static const char *TAG = "mp_assets";
static mmap_assets_handle_t s_mmap_handle = NULL;
#else
#include <opus/opus.h>
#endif

static const uint8_t *s_pack_raw = NULL;
static size_t s_pack_raw_size = 0u;
static const uint8_t *s_pack_base = NULL;
static size_t s_pack_size = 0u;
static const uint8_t *s_pack_blob_base = NULL;
static size_t s_pack_blob_size = 0u;
static uint8_t *s_pack_meta_owned = NULL;
static const uint8_t *s_icons = NULL;
static size_t s_icons_size = 0u;
static uint8_t *s_icons_inflated = NULL;
static bool s_assets_mapped = false;
static bool s_pack_attach_failed = false;
static uint8_t *s_orbit_pcm[2] = {NULL, NULL};
static uint32_t s_orbit_samples[2] = {0u, 0u};
#ifdef ESP_PLATFORM
static const uint8_t *s_orbit_raw = NULL;
static size_t s_orbit_raw_size = 0u;
#else
static uint8_t *s_pack_heap = NULL;
static uint8_t *s_icons_file_heap = NULL;
static uint8_t *s_orbit_clip = NULL;
static size_t s_orbit_clip_size = 0u;
static uint8_t *s_gfb_heap = NULL;
static uint8_t *s_otf_heap = NULL;
#endif

static inline uint16_t rd_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t rd_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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

static bool attach_fortune_blob(const uint8_t *mem, size_t bytes, bool *out_corrupt)
{
    if (out_corrupt) *out_corrupt = false;
    if (!mem || bytes < 20u) {
        if (out_corrupt) *out_corrupt = true;
        return false;
    }
    if (memcmp(mem, "MPFZ", 4) == 0) {
        const uint32_t meta_raw = rd_u32_le(mem + 4);
        const uint32_t meta_comp = rd_u32_le(mem + 8);
        const uint32_t meta_adler = rd_u32_le(mem + 12);
        const uint32_t total = rd_u32_le(mem + 16);
        if (meta_raw < sizeof(mp_fp_header_t) || meta_raw > 2u * 1024u * 1024u ||
            meta_comp == 0u || total > bytes || total < 20u ||
            (size_t)meta_comp > (size_t)total - 20u) {
            if (out_corrupt) *out_corrupt = true;
            return false;
        }
        uint8_t *meta = (uint8_t *)mp_asset_alloc_psram(meta_raw);
        if (!meta) return false;
        if (!mp_zlib_inflate(mem + 20, meta_comp, meta, meta_raw, meta_adler) ||
            !validate_fortune_pack(meta, meta_raw)) {
            mp_asset_free(meta);
            if (out_corrupt) *out_corrupt = true;
            return false;
        }
        mp_asset_free(s_pack_meta_owned);
        s_pack_meta_owned = meta;
        s_pack_base = meta;
        s_pack_size = meta_raw;
        s_pack_blob_base = mem;
        s_pack_blob_size = total;
        return true;
    }
    if (validate_fortune_pack(mem, bytes)) {
        mp_asset_free(s_pack_meta_owned);
        s_pack_meta_owned = NULL;
        s_pack_base = mem;
        s_pack_size = bytes;
        s_pack_blob_base = mem;
        s_pack_blob_size = bytes;
        return true;
    }
    if (out_corrupt) *out_corrupt = true;
    return false;
}

static void ensure_assets_mapped(void)
{
    if (s_assets_mapped) return;
    s_assets_mapped = true;
#ifdef ESP_PLATFORM
    mmap_assets_config_t cfg = mosaico_product_assets_config_default();
    esp_err_t err = mmap_assets_new(&cfg, &s_mmap_handle);
    if (err != ESP_OK || !s_mmap_handle) {
        ESP_LOGW(TAG, "product_assets mmap mount failed: %s", esp_err_to_name(err));
        return;
    }
    for (int i = 0; i < mmap_assets_get_stored_files(s_mmap_handle); ++i) {
        const uint8_t *mem = mmap_assets_get_mem(s_mmap_handle, i);
        int bytes = mmap_assets_get_size(s_mmap_handle, i);
        if (!mem || bytes < 8) continue;
        if (!memcmp(mem, "MPFZ", 4) || !memcmp(mem, "MPFP", 4)) {
            s_pack_raw = mem;
            s_pack_raw_size = (size_t)bytes;
        } else if (!memcmp(mem, "VIC2", 4) || !memcmp(mem, "VIC3", 4)) {
            s_icons = mem;
            s_icons_size = (size_t)bytes;
        } else if (!memcmp(mem, "ORV3", 4) || !memcmp(mem, "ORV2", 4)) {
            s_orbit_raw = mem;
            s_orbit_raw_size = (size_t)bytes;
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
                    s_icons_file_heap = data;
                    s_icons = data;
                    s_icons_size = (size_t)bytes;
                } else free(data);
            }
        }
        fclose(icons);
    }
#endif
    /* Also attach the dynamic OTF subset + fallback GFB1 bundle on Host Sim if present */
#ifdef MP_SIM_SYSTEM_FONT_OTF
    if (!s_otf_heap) {
        FILE *of = fopen(MP_SIM_SYSTEM_FONT_OTF, "rb");
        if (of) {
            long osz = fseek(of, 0, SEEK_END) == 0 ? ftell(of) : -1;
            if (osz > 1024 && osz < (long)(8 * 1024 * 1024)) {
                rewind(of);
                uint8_t *ob = (uint8_t *)malloc((size_t)osz);
                if (ob && fread(ob, 1u, (size_t)osz, of) == (size_t)osz &&
                    mp_font_attach_ttf(ob, (size_t)osz)) {
                    s_otf_heap = ob;
                } else {
                    free(ob);
                }
            }
            fclose(of);
        }
    }
#endif
    if (!s_gfb_heap) {
        const char *gcands[4] = {
#ifdef MP_PRODUCT_ASSETS_DIR
            MP_PRODUCT_ASSETS_DIR "/../build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts_fallback.gspb",
            MP_PRODUCT_ASSETS_DIR "/../build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
#else
            NULL,
            NULL,
#endif
            "build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts_fallback.gspb",
            "build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
        };
        for (int i = 0; i < 4; ++i) {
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

bool mp_assets_get_fortune_pack(mp_fortune_pack_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    ensure_assets_mapped();

    if (!s_pack_base && !s_pack_attach_failed) {
#ifndef ESP_PLATFORM
        if (!s_pack_raw) {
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
                            if (fread(buf, 1u, (size_t)fsz, f) == (size_t)fsz) {
                                s_pack_heap = buf;
                                s_pack_raw = buf;
                                s_pack_raw_size = (size_t)fsz;
                                fclose(f);
                                break;
                            }
                            free(buf);
                        }
                    }
                }
                fclose(f);
            }
        }
#endif
        if (s_pack_raw) {
            bool corrupt = false;
            if (!attach_fortune_blob(s_pack_raw, s_pack_raw_size, &corrupt) && corrupt) {
                s_pack_attach_failed = true;
            }
        }
    }

    if (!s_pack_base || s_pack_size < sizeof(mp_fp_header_t)) return false;
    out->base = s_pack_base;
    out->size = s_pack_size;
    out->blob_base = s_pack_blob_base ? s_pack_blob_base : s_pack_base;
    out->blob_size = s_pack_blob_base ? s_pack_blob_size : s_pack_size;
    out->hdr = (const mp_fp_header_t *)s_pack_base;
    if (out->hdr->extra_cjk_count > 0u) {
        mp_font_attach_extra_cjk(
            (const mp_extra_cjk_glyph_t *)(out->base + out->hdr->extra_cjk_off),
            out->hdr->extra_cjk_count,
            out->base, out->hdr->total_size);
    }
    return true;
}

void mp_assets_release_fortune_pack(void)
{
    mp_font_attach_extra_cjk(NULL, 0u, NULL, 0u);
    mp_asset_free(s_pack_meta_owned);
    s_pack_meta_owned = NULL;
    s_pack_base = NULL;
    s_pack_size = 0u;
    s_pack_blob_base = NULL;
    s_pack_blob_size = 0u;
}

static bool parse_vop1_header(const uint8_t *data, size_t len, uint32_t max_samples,
                              uint32_t *out_samples, uint16_t *out_skip, uint16_t *out_pkts)
{
    if (!data || len < 16u || memcmp(data, "VOP1", 4) != 0) return false;
    if (rd_u16_le(data + 4) != 16000u || data[6] != 60u || data[7] != 1u) return false;
    uint32_t samples = rd_u32_le(data + 8);
    uint16_t skip = rd_u16_le(data + 12);
    uint16_t pkts = rd_u16_le(data + 14);
    if (samples == 0u || samples > max_samples || pkts == 0u) return false;
    *out_samples = samples;
    *out_skip = skip;
    *out_pkts = pkts;
    return true;
}

static bool decode_vop1_pcm16(const uint8_t *data, size_t len, uint32_t max_samples, int16_t *dst)
{
    enum { FRAME_SAMPLES = 960 }; /* 60 ms at 16 kHz mono */
    uint32_t samples_rem = 0u;
    uint16_t skip_rem = 0u;
    uint16_t pkt_count = 0u;
    if (!dst || !parse_vop1_header(data, len, max_samples, &samples_rem, &skip_rem, &pkt_count)) {
        return false;
    }
    int16_t *frame = (int16_t *)mp_asset_alloc_psram(FRAME_SAMPLES * sizeof(int16_t));
    if (!frame) return false;

    bool ok = true;
    size_t off = 16u;
    size_t written = 0u;
#ifdef ESP_PLATFORM
    esp_opus_dec_cfg_t cfg = ESP_OPUS_DEC_CONFIG_DEFAULT();
    cfg.sample_rate = 16000;
    cfg.channel = 1;
    cfg.frame_duration = ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    cfg.self_delimited = false;
    void *dec = NULL;
    if (esp_opus_dec_open(&cfg, sizeof(cfg), &dec) != ESP_AUDIO_ERR_OK) {
        mp_asset_free(frame);
        return false;
    }
    for (uint16_t i = 0u; i < pkt_count && samples_rem > 0u; ++i) {
        if (off + 2u > len) { ok = false; break; }
        uint16_t psz = rd_u16_le(data + off);
        off += 2u;
        if (psz == 0u || psz > len - off) { ok = false; break; }
        esp_audio_dec_in_raw_t raw = {
            .buffer = (uint8_t *)(data + off),
            .len = psz,
            .frame_recover = ESP_AUDIO_DEC_RECOVERY_NONE,
        };
        esp_audio_dec_out_frame_t out = {
            .buffer = (uint8_t *)frame,
            .len = FRAME_SAMPLES * sizeof(int16_t),
        };
        esp_audio_dec_info_t info;
        memset(&info, 0, sizeof(info));
        esp_audio_err_t err = esp_opus_dec_decode(dec, &raw, &out, &info);
        off += psz;
        if (err != ESP_AUDIO_ERR_OK || raw.consumed != psz || out.decoded_size == 0u ||
            (out.decoded_size % sizeof(int16_t)) != 0u ||
            info.sample_rate != 16000 || info.channel != 1 || info.bits_per_sample != 16) {
            ok = false;
            break;
        }
        size_t dec_n = out.decoded_size / sizeof(int16_t);
        size_t skip = skip_rem < dec_n ? skip_rem : dec_n;
        skip_rem = (uint16_t)(skip_rem - skip);
        dec_n -= skip;
        size_t take = dec_n < samples_rem ? dec_n : samples_rem;
        if (take > 0u) {
            memcpy(dst + written, frame + skip, take * sizeof(int16_t));
            written += take;
            samples_rem -= (uint32_t)take;
        }
    }
    esp_opus_dec_close(dec);
#else
    int err = 0;
    OpusDecoder *dec = opus_decoder_create(16000, 1, &err);
    if (err != OPUS_OK || !dec) {
        mp_asset_free(frame);
        return false;
    }
    for (uint16_t i = 0u; i < pkt_count && samples_rem > 0u; ++i) {
        if (off + 2u > len) { ok = false; break; }
        uint16_t psz = rd_u16_le(data + off);
        off += 2u;
        if (psz == 0u || psz > len - off) { ok = false; break; }
        int got = opus_decode(dec, data + off, (opus_int32)psz, frame, FRAME_SAMPLES, 0);
        off += psz;
        if (got <= 0) { ok = false; break; }
        size_t dec_n = (size_t)got;
        size_t skip = skip_rem < dec_n ? skip_rem : dec_n;
        skip_rem = (uint16_t)(skip_rem - skip);
        dec_n -= skip;
        size_t take = dec_n < samples_rem ? dec_n : samples_rem;
        if (take > 0u) {
            memcpy(dst + written, frame + skip, take * sizeof(int16_t));
            written += take;
            samples_rem -= (uint32_t)take;
        }
    }
    opus_decoder_destroy(dec);
#endif
    mp_asset_free(frame);
    return ok && samples_rem == 0u;
}

const uint8_t *mp_assets_orbit_hello(bool lang_en, uint32_t *samples)
{
    if (!samples) return NULL;
    *samples = 0;
    const int slot = lang_en ? 1 : 0;
    if (s_orbit_pcm[slot] && s_orbit_samples[slot]) {
        *samples = s_orbit_samples[slot];
        return s_orbit_pcm[slot];
    }
    /* ORV2 holds raw PCM16LE; ORV3 holds two VOP1 (16 kHz mono 60 ms Opus) clips. */
    enum { HEADER_SIZE = 12, MAX_SAMPLES = 5 * 16000, MAX_BYTES = HEADER_SIZE + 4 * MAX_SAMPLES };
    const uint8_t *clip = NULL;
    size_t bytes = 0;
#ifdef ESP_PLATFORM
    ensure_assets_mapped();
    clip = s_orbit_raw;
    bytes = s_orbit_raw_size;
#elif defined(MP_PRODUCT_ASSETS_DIR)
    if (!s_orbit_clip) {
        FILE *fp = fopen(MP_PRODUCT_ASSETS_DIR "/orbit_hello.bin", "rb");
        if (!fp) return NULL;
        long len = fseek(fp, 0, SEEK_END) == 0 ? ftell(fp) : -1;
        rewind(fp);
        if (len > HEADER_SIZE && len <= MAX_BYTES) {
            uint8_t *mem = malloc((size_t)len);
            if (mem && fread(mem, 1, (size_t)len, fp) == (size_t)len) {
                s_orbit_clip = mem;
                s_orbit_clip_size = (size_t)len;
            } else free(mem);
        }
        fclose(fp);
    }
    clip = s_orbit_clip;
    bytes = s_orbit_clip_size;
#endif
    if (!clip || bytes <= HEADER_SIZE || bytes > MAX_BYTES) return NULL;
    if (memcmp(clip, "ORV3", 4) == 0) {
        if (bytes < 16u) return NULL;
        uint32_t zh_off = rd_u32_le(clip + 4);
        uint32_t zh_len = rd_u32_le(clip + 8);
        uint32_t en_len = rd_u32_le(clip + 12);
        if (zh_off < 16u || zh_off > bytes || zh_len > bytes - zh_off ||
            en_len > bytes - zh_off - zh_len) {
            return NULL;
        }
        const uint8_t *seg = lang_en ? (clip + zh_off + zh_len) : (clip + zh_off);
        const uint32_t seg_len = lang_en ? en_len : zh_len;
        uint32_t seg_n = 0u;
        uint16_t skip = 0u, pkts = 0u;
        if (!parse_vop1_header(seg, seg_len, MAX_SAMPLES, &seg_n, &skip, &pkts)) return NULL;
        uint8_t *pcm = (uint8_t *)mp_asset_alloc_psram(2u * (size_t)seg_n);
        if (!pcm) return NULL;
        if (!decode_vop1_pcm16(seg, seg_len, MAX_SAMPLES, (int16_t *)pcm)) {
            mp_asset_free(pcm);
#ifdef ESP_PLATFORM
            ESP_LOGW(TAG, "ORV3 %s Opus decode failed", lang_en ? "en" : "zh");
#endif
            return NULL;
        }
        s_orbit_pcm[slot] = pcm;
        s_orbit_samples[slot] = seg_n;
        *samples = seg_n;
        return pcm;
    }
    if (memcmp(clip, "ORV2", 4) != 0) return NULL;
    uint32_t zh = rd_u32_le(clip + 4);
    uint32_t en = rd_u32_le(clip + 8);
    if (!zh || !en || zh > MAX_SAMPLES || en > MAX_SAMPLES ||
        2u * (zh + en) != bytes - HEADER_SIZE) return NULL;
    *samples = lang_en ? en : zh;
    return clip + HEADER_SIZE + (lang_en ? 2u * zh : 0);
}

void mp_assets_deinit(void)
{
    mp_icons_deinit();
    mp_assets_release_fortune_pack();
    mp_asset_free(s_icons_inflated);
    s_icons_inflated = NULL;
    for (int i = 0; i < 2; ++i) {
        mp_asset_free(s_orbit_pcm[i]);
        s_orbit_pcm[i] = NULL;
        s_orbit_samples[i] = 0u;
    }
#ifdef ESP_PLATFORM
    if (s_mmap_handle) {
        (void)mmap_assets_del(s_mmap_handle);
        s_mmap_handle = NULL;
    }
    s_orbit_raw = NULL;
    s_orbit_raw_size = 0u;
#else
    if (s_otf_heap) {
        (void)mp_font_attach_ttf(NULL, 0u);
        free(s_otf_heap);
        s_otf_heap = NULL;
    }
    if (s_gfb_heap) {
        (void)mp_font_attach_gfb_bundle(NULL, 0u);
        free(s_gfb_heap);
        s_gfb_heap = NULL;
    }
    free(s_orbit_clip);
    s_orbit_clip = NULL;
    s_orbit_clip_size = 0u;
    free(s_icons_file_heap);
    s_icons_file_heap = NULL;
    free(s_pack_heap);
    s_pack_heap = NULL;
#endif
    s_pack_raw = NULL;
    s_pack_raw_size = 0u;
    s_icons = NULL;
    s_icons_size = 0u;
    s_assets_mapped = false;
    s_pack_attach_failed = false;
}

const char *mp_fp_str(const mp_fortune_pack_t *pk, uint32_t off)
{
    if (!pk || !pk->base || !pk->hdr) return "";
    size_t abs_off = (size_t)pk->hdr->strings_off + (size_t)off;
    if (abs_off >= pk->hdr->total_size || abs_off >= pk->size) return "";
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

bool mp_fp_decode_image(const mp_fortune_pack_t *pk, int img_id,
                        uint16_t *dst_rgb565, size_t dst_cap_pixels,
                        int *out_w, int *out_h)
{
    if (!pk || !pk->base || !pk->hdr || img_id < 0 || img_id >= (int)pk->hdr->image_count) return false;
    const mp_fp_img_entry_t *e = ((const mp_fp_img_entry_t *)(pk->base + pk->hdr->images_off)) + img_id;
    if (e->size == 0u) return false;
    const uint8_t *blob = pk->blob_base ? pk->blob_base : pk->base;
    size_t bsz = pk->blob_base ? pk->blob_size : pk->hdr->total_size;
    if ((size_t)e->offset > bsz || (size_t)e->size > bsz - (size_t)e->offset) return false;
    return mosaico_jpeg_decode_rgb565(blob + e->offset, e->size, dst_rgb565, dst_cap_pixels, out_w, out_h);
}

/* Unaligned little-endian directory; VIC3 is lazily inflated into PSRAM on first use. */
bool mp_vibe_icon(mp_canvas_t *fb, mp_vibe_icon_t id, int cx, int cy)
{
    ensure_assets_mapped();
    if (s_icons && s_icons_size >= 12u && !memcmp(s_icons, "VIC3", 4)) {
        uint32_t raw_size = rd_u32_le(s_icons + 4);
        uint32_t adler = rd_u32_le(s_icons + 8);
        if (raw_size >= 8u && raw_size <= 1024u * 1024u) {
            uint8_t *buf = (uint8_t *)mp_asset_alloc_psram(raw_size);
            if (!buf) return false; /* transient OOM: retry on next draw */
            if (mp_zlib_inflate(s_icons + 12, s_icons_size - 12u, buf, raw_size, adler) &&
                !memcmp(buf, "VIC2", 4)) {
                s_icons_inflated = buf;
                s_icons = buf;
                s_icons_size = raw_size;
            } else {
                mp_asset_free(buf);
                s_icons = NULL;
                s_icons_size = 0u;
                return false;
            }
        } else {
#ifdef ESP_PLATFORM
            ESP_LOGW(TAG, "invalid VIC3 header (raw=%u)", (unsigned)raw_size);
#endif
            s_icons = NULL;
            s_icons_size = 0u;
            return false;
        }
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
