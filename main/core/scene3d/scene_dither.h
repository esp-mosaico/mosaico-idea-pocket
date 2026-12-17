// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdint.h>

extern const uint8_t mp_scene_noise[64 * 64];

/* Anchor thresholds to the screen, independent of tiles, camera and frame. */
static inline unsigned scene_noise_at(int x, int y)
{
    return mp_scene_noise[((y & 63) << 6) | (x & 63)];
}

static inline uint16_t scene_dim565(uint16_t pixel, unsigned scale, unsigned threshold)
{
    unsigned r = ((pixel >> 11) * scale + threshold) >> 8;
    unsigned g = (((pixel >> 5) & 63) * scale + threshold) >> 8;
    unsigned b = ((pixel & 31) * scale + threshold) >> 8;
    return (uint16_t)(r << 11 | g << 5 | b);
}
