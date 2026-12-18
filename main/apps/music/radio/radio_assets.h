// SPDX-License-Identifier: Apache-2.0
// Photorealistic retro transistor radio chassis + rotatable 3D knurled aluminum knob
// (decoded into PSRAM on enter, freed on exit -> 0 B persistent SRAM/PSRAM).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RAD_ASSET_BG_W     480
#define RAD_ASSET_BG_H     480
#define RAD_ASSET_KNOB_DIM 136
#define RAD_ASSET_KNOB_CX  378
#define RAD_ASSET_KNOB_CY  316

typedef struct {
    uint16_t *bg_rgb565;
    uint8_t *knob_raw;
    const uint16_t *knob_rgb565;
    const uint8_t *knob_alpha;
} radio_assets_t;

bool radio_assets_ensure(radio_assets_t *a);
void radio_assets_release(radio_assets_t *a);

#ifdef __cplusplus
}
#endif
