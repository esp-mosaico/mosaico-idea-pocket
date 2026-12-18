// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: 1-bpp QR code renderer interface. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_QR_MIN_STRIDE(size) (((size) + 7) / 8)

bool mosaico_qr_render(const void *data, uint32_t data_len, int32_t size,
                       bool quiet_zone, uint8_t *bits, int32_t stride);

#ifdef __cplusplus
}
#endif
