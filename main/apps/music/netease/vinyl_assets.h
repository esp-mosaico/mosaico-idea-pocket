// SPDX-License-Identifier: Apache-2.0
// Photorealistic 225x225 vinyl platter + 112x228 brushed-metal tonearm sprites
// (bit-exact lossless port from demo/bt-speaker; inflated into PSRAM on enter, freed on exit).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NCM_ASSET_VINYL_R_OUTER   112
#define NCM_ASSET_VINYL_R_LABEL   43
#define NCM_ASSET_VINYL_DIM       225

#define NCM_ASSET_TONEARM_W       112
#define NCM_ASSET_TONEARM_H       228
#define NCM_ASSET_TONEARM_PIVOT_X 86.94f
#define NCM_ASSET_TONEARM_PIVOT_Y 36.16f

typedef struct {
    uint8_t *raw_buf;
    const uint16_t *vinyl_rgb565;
    const uint8_t *vinyl_alpha;
    const uint16_t *tonearm_rgb565;
    const uint8_t *tonearm_alpha;
} ncm_vinyl_assets_t;

bool ncm_vinyl_assets_ensure(ncm_vinyl_assets_t *a);
void ncm_vinyl_assets_release(ncm_vinyl_assets_t *a);

#ifdef __cplusplus
}
#endif
