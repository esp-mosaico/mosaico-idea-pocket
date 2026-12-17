// SPDX-License-Identifier: Apache-2.0
/* Wrapper/patch code is Apache-2.0; included upstream joltwallet/littlefs
 * (esp_littlefs_guarded.c) is licensed under MIT (Copyright 2020 Brian Pugh). */
/* Include the build-local source with the framework grow guard applied. */
#include "esp_littlefs_guarded.c"
#include "pocket_lfs_io.h"

#if ESP_LITTLEFS_HAS_BLOCKDEV
extern int mp_lfs_seed_window(lfs_t *fs, int (*unmapped)(void *, uint32_t), void *ctx);

static esp_littlefs_t *pocket_lock_fs(esp_blockdev_handle_t dev)
{
    int index;
    if (esp_littlefs_by_blockdev(dev, &index) != ESP_OK) return NULL;
    esp_littlefs_t *efs = _efs[index];
    if (sem_take(efs) != pdTRUE) return NULL;
    if (efs->fs && efs->cache_size && !efs->read_only) return efs;
    sem_give(efs);
    return NULL;
}

int mp_lfs_prepare_space(esp_blockdev_handle_t dev, int (*unmapped)(void *, uint32_t))
{
    esp_littlefs_t *efs = pocket_lock_fs(dev);
    if (!efs) return -1;
    const uint32_t block = efs->cfg.block_size;
    int available = 0;
    if (block && dev->geometry.read_size == block && dev->geometry.write_size == block &&
        dev->geometry.erase_size == block && efs->fs->block_count <= dev->geometry.disk_size / block) {
        available = mp_lfs_seed_window(efs->fs, unmapped, dev);
    }
    sem_give(efs);
    return available;
}

esp_err_t mp_lfs_store_photo(esp_blockdev_handle_t dev, const char *path, const void *data, size_t bytes)
{
    esp_littlefs_t *efs = pocket_lock_fs(dev);
    if (!efs) return ESP_ERR_INVALID_STATE;
    struct lfs_file_config cfg = {0};
#if CONFIG_LITTLEFS_USE_MTIME
    time_t stamp = esp_littlefs_get_updated_time(efs, NULL, path);
    struct lfs_attr attr = {.type = ESP_LITTLEFS_ATTR_MTIME, .buffer = &stamp, .size = sizeof(stamp)};
    cfg.attrs = &attr;
    cfg.attr_count = 1;
#endif
    int rc = pocket_lfs_store(efs->fs, path, data, bytes, &cfg);
    sem_give(efs);
    return rc == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t mp_lfs_list_photos(esp_blockdev_handle_t dev, const char *path,
                             void (*visit)(const char *, uint32_t, void *), void *arg)
{
    esp_littlefs_t *efs = pocket_lock_fs(dev);
    if (!efs) return ESP_ERR_INVALID_STATE;
    int rc = pocket_lfs_list(efs->fs, path, visit, arg);
    sem_give(efs);
    return rc == 0 ? ESP_OK : ESP_FAIL;
}
#endif
