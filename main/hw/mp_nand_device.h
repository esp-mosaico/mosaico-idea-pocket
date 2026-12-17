// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "esp_blockdev.h"
#include "spi_nand_flash.h"

esp_err_t mp_nand_device_init(spi_nand_flash_config_t *cfg, esp_blockdev_handle_t *out);
void mp_nand_prepare_space(esp_blockdev_handle_t dev);
int mp_nand_prepare_ms(void);
int mp_nand_seed_blocks(void);
