// SPDX-License-Identifier: Apache-2.0
/**
 * Thin compatibility wrapper forwarding to SDK `mosaico_alpha4.h`
 * (`components/mosaico_gfx`).
 */
#pragma once

#include "mosaico_alpha4.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MP_A4_ROW_BYTES = MOSAICO_A4_ROW_BYTES };

static inline int mp_a4_read_run(const uint8_t **src, const uint8_t *end, uint8_t *byte)
{
    return mosaico_a4_read_run(src, end, byte);
}

static inline const uint8_t *mp_a4_unpack_row(const uint8_t *src, const uint8_t *end,
                                              uint8_t *row, int stride)
{
    return mosaico_a4_unpack_row(src, end, row, stride);
}

#ifdef __cplusplus
}
#endif
