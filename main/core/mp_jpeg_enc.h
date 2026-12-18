// SPDX-License-Identifier: Apache-2.0
/* Thin compatibility wrapper delegating to SDK mosaico_jpeg_encode_rgb565(). */
#pragma once

#include "mosaico_jpeg.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline size_t mp_jpeg_encode_rgb565(const uint16_t *rgb565, int w, int h,
                                           bool mirror_x, int quality,
                                           uint8_t *out_buf, size_t out_cap)
{
    return mosaico_jpeg_encode_rgb565(rgb565, w, h, mirror_x, quality, out_buf, out_cap);
}

#ifdef __cplusplus
}
#endif
