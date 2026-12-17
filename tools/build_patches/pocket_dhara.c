// SPDX-License-Identifier: Apache-2.0
/* Wrapper/patch code is Apache-2.0; included upstream espressif/dhara
 * (dhara_glue.c) is licensed under ISC (Copyright 2013 Daniel Beer). */
/* Use the component's actual private mapping type without exporting it or
 * duplicating its layout. No on-media metadata is created by this query. */
#include "dhara_glue.c"

#if defined(CONFIG_NAND_FLASH_ENABLE_BDL)
int mp_dhara_unmapped(void *ctx, uint32_t sector)
{
    esp_blockdev_handle_t wl = ctx;
    esp_blockdev_handle_t raw = wl->ctx;
    spi_nand_flash_device_t *dev = raw ? raw->ctx : NULL;
    if (!dev || dev->ops != &dhara_nand_ops || !dev->ops_priv_data ||
        dev->chip.page_size != wl->geometry.read_size) return -1;
    spi_nand_flash_dhara_priv_data_t *priv = dev->ops_priv_data;
    if (priv->bdl_handle != raw || priv->parent_handle != dev) return -1;

    /* The mount lock excludes other filesystem operations. Use the same
     * recursive driver lock as spi_nand_flash_read_page for the map itself. */
    if (xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY) != pdTRUE) return -1;
    dhara_error_t err = DHARA_E_NONE;
    dhara_page_t location;
    int rc = dhara_map_find(&priv->dhara_map, sector, &location, &err);
    xSemaphoreGiveRecursive(dev->mutex);
    if (rc == 0) return 0;
    return err == DHARA_E_NOT_FOUND ? 1 : -1;
}
#endif
