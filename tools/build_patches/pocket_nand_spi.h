// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "driver/spi_master.h"

/* Only included in spi_nand_oper.c. This device serializes all commands and
 * always waits for completion. Poll just the tiny status/command transfers;
 * keep page and checkpoint data transfers on the normal interrupt path. */
static inline esp_err_t pocket_nand_transmit(spi_device_handle_t dev, spi_transaction_t *transaction)
{
    if (transaction->length <= 32u && transaction->rxlength <= 32u) {
        return spi_device_polling_transmit(dev, transaction);
    }
    return spi_device_transmit(dev, transaction);
}

#define spi_device_transmit pocket_nand_transmit
