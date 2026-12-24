// SPDX-License-Identifier: Apache-2.0
#include "mp_transfer_media.h"
#include "mp_assets.h"
#include "mp_hw_bridge.h"
#include "mp_storage_nand.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

static _Atomic uint8_t s_echo_import_mask;

uint8_t mp_media_take_echo_import_mask(void)
{
    return atomic_exchange_explicit(&s_echo_import_mask, 0u, memory_order_acq_rel);
}

bool mp_media_take_echo_change(void)
{
    return mp_media_take_echo_import_mask() != 0u;
}

static void *media_alloc(size_t n)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

bool mp_media_select(bool echo, int index, char file[32])
{
    file[0] = 0;
    if (echo) {
        mp_storage_echo_info_t e;
        if (!mp_storage_echo_info(index, &e)) return false;
        snprintf(file, 32, "%s", e.name);
    } else {
        mp_storage_photo_info_t p;
        if (!mp_storage_photo_info(index, &p)) return false;
        snprintf(file, 32, "%s", p.name);
    }
    return mp_storage_valid_filename(file, echo ? ".wav" : ".jpg");
}

size_t mp_media_offer_json(const char *file, char *buf, size_t cap)
{
    uint32_t bytes;
    bool echo = mp_storage_valid_filename(file, ".wav");
    if (!buf || !mp_storage_file_stat(echo, file, &bytes) || !bytes) return 0;
    int n = snprintf(buf, cap,
        "{\"send\":true,\"%s\":[],\"%s\":[{\"name\":\"%s\",\"bytes\":%lu}]}",
        echo ? "photos" : "echos", echo ? "echos" : "photos", file, (unsigned long)bytes);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static mp_import_result_t save_photo(const uint16_t *frame, char name[32])
{
    if (mp_storage_photo_count() >= MP_STORAGE_MAX_PHOTOS) return MP_IMPORT_FULL;
    return mp_storage_photo_import(frame, MP_MEDIA_WIDTH, MP_MEDIA_HEIGHT, mp_hw_current_epoch_s(), name, 32)
        ? MP_IMPORT_OK : MP_IMPORT_STORAGE;
}

/* Check the baseline frame dimensions before handing untrusted input to ROM.
 * Skip length-delimited tables and metadata, allow 0xFF fill bytes, grayscale
 * or YCbCr (1 or 3 components), and tolerate trailing bytes after EOI. */
static bool shortcut_jpeg(const uint8_t *p, size_t n)
{
    if (!p || n < 4u || p[0] != 0xffu || p[1] != 0xd8u) return false;
    bool frame = false;
    uint8_t ncomp = 0u;
    for (size_t i = 2u; i < n;) {
        if (p[i] != 0xffu) return false;
        while (i < n && p[i] == 0xffu) ++i;
        if (i >= n) return false;
        uint8_t marker = p[i++];
        if (marker == 0x00u || marker == 0xd8u || marker == 0xd9u) return false;
        if (marker == 0x01u || (marker >= 0xd0u && marker <= 0xd7u)) continue;
        if (i + 2u > n) return false;
        size_t len = ((size_t)p[i] << 8) | p[i + 1u];
        if (len < 2u || len > n - i) return false;
        if (marker == 0xda) {
            if (!frame || len != (size_t)(6u + 2u * ncomp) || p[i + 2u] != ncomp) return false;
            size_t scan = i + len;
            if (scan + 2u > n) return false;
            bool saw_entropy = false;
            for (size_t k = scan; k < n;) {
                if (p[k] != 0xffu) {
                    saw_entropy = true;
                    ++k;
                    continue;
                }
                while (k < n && p[k] == 0xffu) ++k;
                if (k >= n) return false;
                uint8_t m = p[k++];
                if (m == 0x00u || (m >= 0xd0u && m <= 0xd7u)) {
                    saw_entropy = true;
                    continue;
                }
                return (m == 0xd9u) && saw_entropy;
            }
            return false;
        }
        if (marker == 0xc0) {
            if (frame || len < 11u) return false;
            uint8_t c = p[i + 7u];
            if ((c != 1u && c != 3u) || len != (size_t)(8u + 3u * c) || p[i + 2u] != 8u) {
                return false;
            }
            int h = (p[i + 3u] << 8) | p[i + 4u];
            int w = (p[i + 5u] << 8) | p[i + 6u];
            if (!w || !h || w > MP_MEDIA_WIDTH || h > MP_MEDIA_WIDTH) return false;
            ncomp = c;
            frame = true;
        } else if (marker != 0xc4u && marker != 0xdbu && marker != 0xddu &&
                   marker != 0xfeu && (marker < 0xe0u || marker > 0xefu)) {
            return false;
        }
        i += len;
    }
    return false;
}

mp_import_result_t mp_media_import_jpeg(size_t n, void *ctx,
                                       bool (*read_all)(void *, void *, size_t), char name[32])
{
    name[0] = 0;
    if (n < 4 || n > 256u * 1024u) return MP_IMPORT_INVALID;
    if (!mp_storage_is_mounted()) return MP_IMPORT_STORAGE;
    uint8_t *jpg = media_alloc(n);
    if (!jpg) return MP_IMPORT_STORAGE;
    mp_import_result_t result = MP_IMPORT_INTERRUPTED;
    uint16_t *src = NULL, *dst = NULL;
    if (!read_all(ctx, jpg, n)) goto done;
    result = MP_IMPORT_INVALID;
    if (!shortcut_jpeg(jpg, n)) goto done;
    result = MP_IMPORT_FULL;
    if (mp_storage_photo_count() >= MP_STORAGE_MAX_PHOTOS) goto done;
    const size_t pixels = MP_MEDIA_WIDTH * MP_MEDIA_WIDTH;
    result = MP_IMPORT_STORAGE;
    src = media_alloc(pixels * sizeof(*src));
    if (!src) goto done;
    int w, h;
    result = MP_IMPORT_INVALID;
    if (!mp_jpeg_decode_rgb565(jpg, n, src, pixels, &w, &h) ||
        w <= 0 || h <= 0 || w > MP_MEDIA_WIDTH || h > MP_MEDIA_WIDTH) goto done;
    free(jpg);
    jpg = NULL;
    result = MP_IMPORT_STORAGE;
    dst = media_alloc(MP_MEDIA_WIDTH * MP_MEDIA_HEIGHT * sizeof(*dst));
    if (!dst) goto done;
    memset(dst, 0, MP_MEDIA_WIDTH * MP_MEDIA_HEIGHT * sizeof(*dst));
    /* Fit portrait and landscape photos into the same 4:3 canvas as the portal. */
    int dw = MP_MEDIA_WIDTH, dh = MP_MEDIA_HEIGHT;
    if (w * dh > h * dw) dh = (h * dw + w / 2) / w;
    else dw = (w * dh + h / 2) / h;
    if (!dw) dw = 1;
    if (!dh) dh = 1;
    int offset = (MP_MEDIA_HEIGHT - dh) / 2 * MP_MEDIA_WIDTH + (MP_MEDIA_WIDTH - dw) / 2;
    for (int y = 0; y < dh; ++y) {
        for (int x = 0; x < dw; ++x)
            dst[offset + y * MP_MEDIA_WIDTH + x] = src[(y * h / dh) * w + x * w / dw];
    }
    result = save_photo(dst, name);
done:
    free(dst);
    free(src);
    free(jpg);
    return result;
}

mp_import_result_t mp_media_import(bool photo, size_t n, void *ctx,
                                   bool (*read_all)(void *, void *, size_t), char name[32])
{
    name[0] = 0;
    if (photo ? n != MP_MEDIA_WIDTH * MP_MEDIA_HEIGHT * 2u :
                (!n || (n & 1u) || n > MP_MEDIA_AUDIO_BYTES)) return MP_IMPORT_INVALID;
    if (!mp_storage_is_mounted()) return MP_IMPORT_STORAGE;
    /* Both the S31 and host simulator are little-endian. No partial import:
     * stage the entire bounded frame before handing it to NAND. */
    void *data = media_alloc(n);
    if (!data) return MP_IMPORT_STORAGE;
    if (!read_all(ctx, data, n)) {
        free(data);
        return MP_IMPORT_INTERRUPTED;
    }
    /* Read a valid frame before reporting FULL. Closing with an unread
     * request body can reset TCP while the phone is still writing. */
    if (photo) {
        mp_import_result_t result = save_photo(data, name);
        free(data);
        return result;
    }
    int slot = 0;
    mp_storage_echo_info_t info;
    while (slot < MP_ECHO_SLOTS && mp_storage_echo_info(slot, &info)) ++slot;
    if (slot == MP_ECHO_SLOTS) {
        free(data);
        return MP_IMPORT_FULL;
    }
    snprintf(name, 32, "ECHO_%02d.wav", slot + 1);
    bool saved = mp_storage_echo_import(slot, data, n / 2);
    free(data);
    if (!saved) return MP_IMPORT_STORAGE;
    atomic_fetch_or_explicit(&s_echo_import_mask, (uint8_t)(1u << slot), memory_order_release);
    return MP_IMPORT_OK;
}
