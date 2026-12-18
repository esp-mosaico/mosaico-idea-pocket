// SPDX-License-Identifier: Apache-2.0
// Studio-lit flanking Wi-Fi wave backdrop + 270-deg Gaussian-bloom cyan-to-orange gauge sprite
// (decoded into PSRAM on enter, freed on exit -> 0 B persistent SRAM/PSRAM).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NT_ASSET_BG_W   480
#define NT_ASSET_BG_H   480
#define NT_ASSET_ARC_W  296
#define NT_ASSET_ARC_H  296
#define NT_ASSET_GAUGE_CX 240
#define NT_ASSET_GAUGE_CY 220

typedef struct {
    uint16_t *bg_rgb565;
    uint8_t *arc_raw;
    const uint16_t *arc_rgb565;
    const uint8_t *arc_alpha;
} nt_assets_t;

bool nt_assets_ensure(nt_assets_t *a);
void nt_assets_release(nt_assets_t *a);

#ifdef __cplusplus
}
#endif
