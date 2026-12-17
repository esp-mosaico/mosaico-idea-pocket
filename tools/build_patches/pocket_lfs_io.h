// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "littlefs/lfs.h"

/* LittleFS uses copy-on-write. O_TRUNC changes the open handle only, until
 * close commits the complete new contents and attributes. Do not issue the
 * VFS's early sync of an empty file here. Never retry a failed write on close. */
static inline int pocket_lfs_store(lfs_t *fs, const char *path, const void *data,
                                   lfs_size_t size, const struct lfs_file_config *cfg)
{
    lfs_file_t file;
    int rc = lfs_file_opencfg(fs, &file, path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC, cfg);
    if (rc < 0) return rc;
    lfs_ssize_t n = lfs_file_write(fs, &file, data, size);
    if (n != (lfs_ssize_t)size) {
        file.flags |= LFS_F_ERRED;
        lfs_file_close(fs, &file);
        return n < 0 ? (int)n : LFS_ERR_IO;
    }
    return lfs_file_close(fs, &file);
}

/* Directory entries already include the size. Avoid repeated path and
 * timestamp lookups for each photo. The callback must not re-enter VFS. */
static inline int pocket_lfs_list(lfs_t *fs, const char *path,
                                  void (*visit)(const char *, uint32_t, void *), void *arg)
{
    lfs_dir_t dir;
    int rc = lfs_dir_open(fs, &dir, path);
    if (rc < 0) return rc;
    struct lfs_info info;
    while ((rc = lfs_dir_read(fs, &dir, &info)) > 0) {
        if (info.type == LFS_TYPE_REG) visit(info.name, info.size, arg);
    }
    int closed = lfs_dir_close(fs, &dir);
    return rc < 0 ? rc : closed;
}
