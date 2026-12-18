// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: expansion subboard ABI types. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_BOARD_SUBBOARD_ABI_VERSION         1u
#define MOSAICO_BOARD_SUBBOARD_SLOT_COUNT          2u
#define MOSAICO_BOARD_SUBBOARD_CONNECTOR_PIN_COUNT 6u

typedef enum {
    MOSAICO_BOARD_SUBBOARD_SLOT_LEFT = 0,
    MOSAICO_BOARD_SUBBOARD_SLOT_RIGHT,
    MOSAICO_BOARD_SUBBOARD_SLOT_LIMIT,
} mosaico_board_subboard_slot_t;

typedef struct {
    mosaico_board_subboard_slot_t slot;
    uint8_t eeprom_address;
    int16_t address_select_gpio;
    uint8_t address_select_level;
    int16_t connector_gpio[MOSAICO_BOARD_SUBBOARD_CONNECTOR_PIN_COUNT];
    bool rotated_180;
} mosaico_board_subboard_slot_info_t;

typedef struct {
    uint32_t abi_version;
    uint32_t struct_size;
} mosaico_board_subboard_config_t;

#ifdef __cplusplus
}
#endif
