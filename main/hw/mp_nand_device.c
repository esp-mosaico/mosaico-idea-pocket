// SPDX-License-Identifier: Apache-2.0
#ifndef LOG_LOCAL_LEVEL
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "mp_nand_device.h"
#include "mp_nand_cache.h"
#include <stdatomic.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_nand_blockdev.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* This raw device is private to Dhara. Its lock serializes the callbacks.
 * Keep the driver's ctx untouched and bind the cache to this device's ops. */
typedef struct {
    esp_blockdev_ops_t ops;
    const esp_blockdev_ops_t *driver;
    mp_nand_cache_t cache;
} cached_nand_t;

static cached_nand_t *cached(esp_blockdev_handle_t dev)
{
    return (cached_nand_t *)dev->ops;
}

static esp_err_t cached_read(esp_blockdev_handle_t dev, uint8_t *dst, size_t cap,
                             uint64_t addr, size_t len)
{
    cached_nand_t *c = cached(dev);
    if (len != MP_NAND_RECORD_BYTES || !dst || cap < len || addr > UINT32_MAX - len) {
        return c->driver->read(dev, dst, cap, addr, len);
    }
    if (mp_nand_cache_read(&c->cache, (uint32_t)addr, dst)) return ESP_OK;
    esp_err_t err = c->driver->read(dev, dst, cap, addr, len);
    if (err == ESP_OK) mp_nand_cache_fill(&c->cache, (uint32_t)addr, dst);
    return err;
}

static esp_err_t cached_write(esp_blockdev_handle_t dev, const uint8_t *src, uint64_t addr, size_t len)
{
    cached_nand_t *c = cached(dev);
    mp_nand_cache_forget(&c->cache, addr, len);
    return c->driver->write(dev, src, addr, len);
}

static esp_err_t cached_erase(esp_blockdev_handle_t dev, uint64_t addr, size_t len)
{
    cached_nand_t *c = cached(dev);
    mp_nand_cache_forget(&c->cache, addr, len);
    return c->driver->erase(dev, addr, len);
}

static esp_err_t cached_ioctl(esp_blockdev_handle_t dev, uint8_t cmd, void *args)
{
    cached_nand_t *c = cached(dev);
    if (cmd == ESP_BLOCKDEV_CMD_COPY_PAGE && args) {
        const esp_blockdev_cmd_arg_copy_page_t *copy = args;
        size_t page = dev->geometry.write_size;
        mp_nand_cache_forget(&c->cache, (uint64_t)copy->dst_page * page, page);
    } else if (cmd != ESP_BLOCKDEV_CMD_IS_BAD_BLOCK && cmd != ESP_BLOCKDEV_CMD_IS_FREE_PAGE) {
        /* Also cover mark-bad and future driver-specific mutations. */
        memset(c->cache.tags, 0, sizeof(c->cache.tags));
    }
    return c->driver->ioctl(dev, cmd, args);
}

static esp_err_t cached_release(esp_blockdev_handle_t dev)
{
    cached_nand_t *c = cached(dev);
    dev->ops = c->driver;
    heap_caps_free(c);
    return dev->ops->release(dev);
}

esp_err_t mp_nand_device_init(spi_nand_flash_config_t *cfg, esp_blockdev_handle_t *out)
{
    /* Match spi_nand_flash_init_with_layers, inserting the optional read cache
     * below wear leveling, where the checkpoint addresses are physical. */
    if (!cfg->gc_factor) cfg->gc_factor = 45;
    esp_blockdev_handle_t raw = NULL;
    esp_err_t err = nand_flash_get_blockdev(cfg, &raw);
    if (err != ESP_OK) return err;
    cached_nand_t *c = heap_caps_calloc(1, sizeof(*c), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (c) {
        c->driver = raw->ops;
        c->ops = *raw->ops;
        c->ops.read = cached_read;
        c->ops.write = cached_write;
        c->ops.erase = cached_erase;
        c->ops.ioctl = cached_ioctl;
        c->ops.release = cached_release;
        raw->ops = &c->ops;
    }
    err = spi_nand_flash_wl_get_blockdev(raw, out);
    if (err != ESP_OK) raw->ops->release(raw);
    return err;
}

/* Other runtime builds can supply their own VFS instead of Pocket's
 * private LittleFS wrapper. In that case retain on-demand allocation. */
extern int mp_dhara_unmapped(void *ctx, uint32_t sector);
extern int mp_lfs_prepare_space(esp_blockdev_handle_t dev,
                                int (*unmapped)(void *, uint32_t)) __attribute__((weak));

static atomic_int s_prepare_ms = -1;
static atomic_int s_seed_blocks;

int mp_nand_seed_blocks(void)
{
    return atomic_load(&s_seed_blocks);
}

int mp_nand_prepare_ms(void)
{
    return atomic_load(&s_prepare_ms);
}

static void prepare_task(void *arg)
{
    int64_t start = esp_timer_get_time();
    int blocks = mp_lfs_prepare_space(arg, mp_dhara_unmapped);
    int ms = (int)((esp_timer_get_time() - start) / 1000);
    atomic_store(&s_seed_blocks, blocks);
    atomic_store(&s_prepare_ms, ms);
    ESP_LOGI("mp_photo", "allocator blocks=%d ms=%d", blocks, ms);
    vTaskDelete(NULL);
}

void mp_nand_prepare_space(esp_blockdev_handle_t dev)
{
    /* The ESP volume stays mounted for the lifetime of the system. Failure
     * leaves the standard on-demand scan in place for the next allocation. */
    if (!mp_lfs_prepare_space) return;
    if (xTaskCreate(prepare_task, "mp_nand", 6144, dev, 2, NULL) != pdPASS) {
        ESP_LOGW("mp_photo", "No memory for allocator warmup");
    }
}
