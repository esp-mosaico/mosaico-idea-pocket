// SPDX-License-Identifier: Apache-2.0
// Photorealistic Swiss Industrial CNC lanyard pass backdrop (Theme 0)
// (decoded into PSRAM on enter, freed on exit -> 0 B persistent SRAM/PSRAM).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BADGE_ASSET_BG_W  480
#define BADGE_ASSET_BG_H  480
#define BADGE_ASSET_AV_CX 107
#define BADGE_ASSET_AV_CY 204
#define BADGE_ASSET_AV_R  47

typedef struct {
    uint16_t *theme0_rgb565;
} badge_assets_t;

bool badge_assets_ensure(badge_assets_t *a);
void badge_assets_release(badge_assets_t *a);

#ifdef __cplusplus
}
#endif
