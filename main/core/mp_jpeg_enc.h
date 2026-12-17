// SPDX-License-Identifier: Apache-2.0
/**
 * Compact zero-allocation baseline JPEG (JFIF 1.01, YCbCr 4:2:0) encoder
 * for RGB565 camera frames (used by XiaoZhi Cloud Vision explain upload).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Encode an RGB565 image into a standard baseline YCbCr 4:2:0 JPEG stream.
 *
 * @param rgb565   Source RGB565 pixel buffer (w * h pixels).
 * @param w        Image width in pixels (1..1024).
 * @param h        Image height in pixels (1..1024).
 * @param mirror_x Horizontally mirror pixels during encoding (selfie mode).
 * @param quality  JPEG quality factor 1..100 (72 recommended for VLM upload).
 * @param out_buf  Caller-provided destination buffer (recommend PSRAM).
 * @param out_cap  Capacity of out_buf in bytes.
 * @return Encoded JPEG byte length on success, or 0 on invalid arg / overflow.
 */
size_t mp_jpeg_encode_rgb565(const uint16_t *rgb565, int w, int h,
                             bool mirror_x, int quality,
                             uint8_t *out_buf, size_t out_cap);

#ifdef __cplusplus
}
#endif
