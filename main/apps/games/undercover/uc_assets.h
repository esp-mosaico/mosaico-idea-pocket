// SPDX-License-Identifier: Apache-2.0
// Illustrated Noir Spy 3-card deck, hero card back, and crimson-gold atmospheric backdrop
// (decoded into PSRAM on enter, freed on exit -> 0 B persistent SRAM/PSRAM).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UC_ASSET_BG_W    480
#define UC_ASSET_BG_H    480
#define UC_ASSET_DECK_W  324
#define UC_ASSET_DECK_H  192
#define UC_ASSET_CARD_W  132
#define UC_ASSET_CARD_H  184

typedef struct {
    uint16_t *bg_rgb565;
    uint8_t *deck_raw;
    const uint16_t *deck_rgb565;
    const uint8_t *deck_alpha;
    uint8_t *card_raw;
    const uint16_t *card_rgb565;
    const uint8_t *card_alpha;
} uc_assets_t;

bool uc_assets_ensure(uc_assets_t *a);
void uc_assets_release(uc_assets_t *a);

#ifdef __cplusplus
}
#endif
