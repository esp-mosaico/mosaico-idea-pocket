// SPDX-License-Identifier: Apache-2.0
/* Internal A4 mask format shared by native and bilinear rendering. */
#pragma once

#include <stdint.h>
#include <string.h>

enum { MP_A4_ROW_BYTES = (UINT8_MAX + 1) / 2 };

/* A4 row tokens from tools/gen_fonts.py. 0x70 escapes a literal, 0x71..77
 * repeat 00 and 0x79..7f repeat ff (low three bits + 1). */
static inline int mp_a4_read_run(const uint8_t **src, const uint8_t *end, uint8_t *byte)
{
    if (*src >= end) return 0;
    uint8_t b = *(*src)++;
    if ((b >> 4) != 7) {
        *byte = b;
        return 1;
    }
    if (b == 0x70) {
        if (*src >= end) return 0;
        *byte = *(*src)++;
        return 1;
    }
    *byte = (b & 8) ? 255 : 0;
    return (b & 7) + 1;
}

/* A NULL destination skips a clipped row while still validating its runs. */
static inline const uint8_t *mp_a4_unpack_row(const uint8_t *src, const uint8_t *end,
                                               uint8_t *row, int stride)
{
    for (int i = 0; i < stride;) {
        uint8_t b;
        int n = mp_a4_read_run(&src, end, &b);
        if (!n || i + n > stride) return NULL;
        if (row) memset(row + i, b, n);
        i += n;
    }
    return src;
}
