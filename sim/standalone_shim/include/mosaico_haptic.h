// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: haptic pattern identifiers. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MOSAICO_HAPTIC_TICK = 0,
    MOSAICO_HAPTIC_CLICK,
    MOSAICO_HAPTIC_DOUBLE,
    MOSAICO_HAPTIC_ALERT,
    MOSAICO_HAPTIC_COUNT,
} mosaico_haptic_t;

#ifdef __cplusplus
}
#endif
