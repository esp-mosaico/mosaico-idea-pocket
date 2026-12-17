// SPDX-License-Identifier: Apache-2.0
/* Wrapper/patch code is Apache-2.0; included upstream littlefs (littlefs/lfs.c)
 * is licensed under BSD-3-Clause (Copyright 2022 The littlefs authors; 2017 Arm Limited). */
/* Build inside the component so the allocator stays private to LittleFS. */
#include "littlefs/lfs.c"

/* Probe only the current, locked volume. Dhara maps every programmed page,
 * including pages filled with 0xff. An unmapped page cannot be a committed
 * file data block. Directory pairs, however, can own an unprogrammed twin.
 * Protect both halves via the metadata tail chain on a consistent mount. */
static int pocket_reserve_dirs(lfs_t *fs)
{
    lfs_mdir_t dir = {.tail = {0, 1}};
    struct lfs_tortoise_t cycle = {
        .pair = {LFS_BLOCK_NULL, LFS_BLOCK_NULL}, .period = 1,
    };
    while (!lfs_pair_isnull(dir.tail)) {
        if (lfs_tortoise_detectcycles(&dir, &cycle) < 0) return LFS_ERR_CORRUPT;
        for (int i = 0; i < 2; ++i) {
            if (dir.tail[i] >= fs->block_count) return LFS_ERR_CORRUPT;
            lfs_alloc_lookahead(fs, dir.tail[i]);
        }
        int rc = lfs_dir_fetch(fs, &dir, dir.tail);
        if (rc < 0) return rc;
    }
    return 0;
}

/* Publish only a contiguous run of proven unused blocks. Do not mark stale
 * mappings as permanently busy: when the run is spent, LittleFS resumes its
 * usual full traversal with the original checkpoint and accounting. */
int mp_lfs_seed_window(lfs_t *fs, int (*unmapped)(void *, uint32_t), void *ctx)
{
    if (!unmapped || fs->lookahead.size || fs->lookahead.next || fs->mlist ||
        fs->lookahead.ckpoint != fs->block_count || fs->block_count < 128 ||
        fs->cfg->lookahead_size * 8 < fs->block_count ||
        !lfs_gstate_iszero(&fs->gstate) || !lfs_gstate_iszero(&fs->gdisk) ||
        !lfs_gstate_iszero(&fs->gdelta) || fs->pcache.block != LFS_BLOCK_NULL) {
        return 0;
    }
#ifdef LFS_MIGRATE
    if (fs->lfs1) return 0;
#endif
    const lfs_block_t start = fs->lookahead.start;
    fs->lookahead.size = fs->block_count;
    memset(fs->lookahead.buffer, 0, fs->cfg->lookahead_size);
    int rc = pocket_reserve_dirs(fs);
    if (rc < 0) goto drop;

    /* A bounded number of short lookups avoids reading any file chains.
     * Jump past dense regions instead of searching an entire used volume. */
    const lfs_size_t goal = lfs_min(4096, fs->block_count);
    lfs_size_t best = 0, run = 0, first = 0, probes = 0, misses = 0;
    for (lfs_size_t off = 0; off < fs->block_count && probes < goal + 256; ) {
        bool reserved = fs->lookahead.buffer[off / 8] & (1u << (off % 8));
        int vacant = 0;
        if (!reserved) {
            ++probes;
            vacant = unmapped(ctx, (start + off) % fs->block_count);
            if (vacant < 0) {
                rc = LFS_ERR_IO;
                goto drop;
            }
        }
        if (vacant == 1) {
            ++run;
            ++off;
            if (run > best) {
                best = run;
                first = off - run;
            }
            if (best == goal) break;
        } else {
            if (best >= 512 || ++misses >= 64) break;
            off += reserved ? 1 : lfs_max(1, fs->block_count / 64);
            run = 0;
        }
    }
    if (best >= 128) {
        memset(fs->lookahead.buffer, 0, fs->cfg->lookahead_size);
        fs->lookahead.start = (start + first) % fs->block_count;
        fs->lookahead.size = best;
        return (int)best;
    }

drop:
    /* lfs_bd_read tags the read cache before asking the device. Do not
     * let a failed probe serve stale bytes to a subsequent allocation. */
    if (rc < 0) lfs_cache_drop(fs, &fs->rcache);
    lfs_alloc_drop(fs);
    return rc;
}
