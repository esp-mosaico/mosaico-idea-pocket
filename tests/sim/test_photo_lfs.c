// SPDX-License-Identifier: Apache-2.0
/* Exercise the same LittleFS code as the NAND build on a memory-backed disk. */
#include "pocket_lfs_io.h"
#include <assert.h>
#include <string.h>

enum { PAGE = 2048, PAGES = 1024, INDEX_BYTES = 16 + 128 * 48 };
static uint8_t disk[PAGES][PAGE], baseline[PAGES][PAGE];
static uint8_t before[INDEX_BYTES], after[INDEX_BYTES];
static unsigned writes, syncs, fail_at, steps;
static bool failed, fail_reads;
static bool mapped[PAGES], baseline_map[PAGES], live[PAGES];

static bool fail_now(void)
{
    if (failed || ++steps == fail_at) failed = true;
    return failed;
}

static int read_page(const struct lfs_config *cfg, lfs_block_t b, lfs_off_t off, void *dst, lfs_size_t n)
{
    (void)cfg;
    if (failed || fail_reads) return LFS_ERR_IO;
    assert(b < PAGES && off + n <= PAGE);
    memcpy(dst, disk[b] + off, n);
    return 0;
}

static int program_page(const struct lfs_config *cfg, lfs_block_t b, lfs_off_t off, const void *src, lfs_size_t n)
{
    (void)cfg;
    assert(b < PAGES && off + n <= PAGE);
    if (fail_now()) return LFS_ERR_IO;
    ++writes;
    mapped[b] = true;
    memcpy(disk[b] + off, src, n);
    return 0;
}

static int erase_page(const struct lfs_config *cfg, lfs_block_t b)
{
    (void)cfg;
    assert(b < PAGES);
    if (fail_now()) return LFS_ERR_IO;
    mapped[b] = false;
    memset(disk[b], 0xff, PAGE);
    return 0;
}

static int sync_disk(const struct lfs_config *cfg)
{
    (void)cfg;
    if (fail_now()) return LFS_ERR_IO;
    ++syncs;
    return 0;
}

static const struct lfs_config cfg = {
    .read = read_page, .prog = program_page, .erase = erase_page, .sync = sync_disk,
    .read_size = PAGE, .prog_size = PAGE, .block_size = PAGE, .block_count = PAGES,
    .block_cycles = 512, .cache_size = PAGE, .lookahead_size = 8192,
};

static void visit(const char *name, uint32_t bytes, void *arg)
{
    assert(!strcmp(name, "index.bin") && bytes == INDEX_BYTES);
    ++*(int *)arg;
}

int mp_lfs_seed_window(lfs_t *fs, int (*unmapped)(void *, uint32_t), void *ctx);

static int check_sector(void *arg, uint32_t block)
{
    (void)arg;
    assert(block < PAGES);
    return !mapped[block];
}

static int map_error(void *arg, uint32_t block)
{
    (void)block;
    return ++*(int *)arg == 5 ? -1 : 1;
}

static int mark_live(void *arg, lfs_block_t block)
{
    (void)arg;
    assert(block < PAGES);
    live[block] = true;
    return 0;
}

static void verify_window(lfs_t *fs)
{
    memset(live, 0, sizeof(live));
    assert(!lfs_fs_traverse(fs, mark_live, NULL));
    for (unsigned i = 0; i < fs->lookahead.size; ++i) {
        unsigned b = (fs->lookahead.start + i) % PAGES;
        assert(!live[b] && !mapped[b]);
    }
}

static int all_mapped(void *ctx, uint32_t sector)
{
    ++*(unsigned *)ctx;
    (void)sector;
    return 0;
}

static void test_fallback(void)
{
    lfs_t fs;
    lfs_file_t file;
    assert(!lfs_mount(&fs, &cfg));
    /* Never probe a volume while recovery or a pending program owns it. */
    unsigned probes = 0;
    lfs_gstate_t *states[] = {&fs.gstate, &fs.gdisk, &fs.gdelta};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        states[i]->tag = 1;
        assert(!mp_lfs_seed_window(&fs, all_mapped, &probes));
        states[i]->tag = 0;
    }
    lfs_block_t cached = fs.pcache.block;
    fs.pcache.block = 0;
    assert(!mp_lfs_seed_window(&fs, all_mapped, &probes));
    fs.pcache.block = cached;
    assert(!lfs_file_open(&fs, &file, "photos/index.bin", LFS_O_RDONLY));
    assert(!mp_lfs_seed_window(&fs, all_mapped, &probes));
    assert(!lfs_file_close(&fs, &file));
    assert(!probes);
    lfs_block_t start = fs.lookahead.start;
    assert(!mp_lfs_seed_window(&fs, all_mapped, &probes) && !fs.lookahead.size);
    assert(probes > 0 && probes <= 64 && start == fs.lookahead.start);
    assert(!lfs_mkdir(&fs, "photos/sub"));
    uint8_t ff[PAGE];
    memset(ff, 0xff, sizeof(ff));
    const struct lfs_file_config fc = {0};
    assert(!pocket_lfs_store(&fs, "photos/sub/ff", ff, sizeof(ff), &fc));
    assert(!lfs_unmount(&fs));

    /* Limit the run, then write through its end so the normal allocator
     * has to take over. Also cover stale mappings and an all-0xff file. */
    assert(!lfs_mount(&fs, &cfg));
    for (uint32_t b = 191; b < PAGES; b += 192) mapped[b] = true;
    int count = mp_lfs_seed_window(&fs, check_sector, NULL);
    assert(count >= 128 && count < 256);
    verify_window(&fs);
    assert(!lfs_file_open(&fs, &file, "large", LFS_O_CREAT | LFS_O_WRONLY));
    for (unsigned i = 0; i < 256; ++i) {
        memset(ff, i, sizeof(ff));
        assert(lfs_file_write(&fs, &file, ff, sizeof(ff)) == PAGE);
    }
    assert(!lfs_file_close(&fs, &file));
    assert(!lfs_unmount(&fs));
    assert(!lfs_mount(&fs, &cfg));
    assert(!lfs_file_open(&fs, &file, "large", LFS_O_RDONLY));
    for (unsigned i = 0; i < 256; ++i) {
        assert(lfs_file_read(&fs, &file, ff, sizeof(ff)) == PAGE);
        for (unsigned k = 0; k < sizeof(ff); ++k) assert(ff[k] == i);
    }
    assert(!lfs_file_close(&fs, &file));
    assert(!lfs_file_open(&fs, &file, "photos/sub/ff", LFS_O_RDONLY));
    assert(lfs_file_read(&fs, &file, ff, sizeof(ff)) == PAGE);
    for (unsigned k = 0; k < sizeof(ff); ++k) assert(ff[k] == 0xff);
    assert(!lfs_file_close(&fs, &file));
    assert(!lfs_unmount(&fs));
}

int main(void)
{
    lfs_t fs;
    uint64_t stamp = 123;
    struct lfs_attr attr = {.type = 't', .buffer = &stamp, .size = sizeof(stamp)};
    const struct lfs_file_config fc = {.attrs = &attr, .attr_count = 1};
    memset(before, 0xaa, sizeof(before));
    memset(after, 0x55, sizeof(after));
    memset(disk, 0xff, sizeof(disk));
    assert(!lfs_format(&fs, &cfg) && !lfs_mount(&fs, &cfg));
    assert(!lfs_mkdir(&fs, "photos"));
    const char *path = "photos/index.bin";
    assert(!pocket_lfs_store(&fs, path, before, sizeof(before), &fc));
    assert(!lfs_unmount(&fs));
    memcpy(baseline, disk, sizeof(disk));
    memcpy(baseline_map, mapped, sizeof(mapped));

    /* Interrupt each erase, program or sync in turn, with no subsequent IO
     * allowed until a fresh mount. A committed prefix is never a valid index. */
    unsigned total = 0;
    for (unsigned cut = 0; cut <= total; ++cut) {
        memcpy(disk, baseline, sizeof(disk));
        memcpy(mapped, baseline_map, sizeof(mapped));
        assert(!lfs_mount(&fs, &cfg));
        writes = syncs = 0;
        fail_reads = true;
        assert(mp_lfs_seed_window(&fs, check_sector, NULL) < 0 && !fs.lookahead.size);
        fail_reads = false;
        assert(fs.rcache.block >= fs.block_count);
        int calls = 0;
        assert(mp_lfs_seed_window(&fs, map_error, &calls) < 0 && !fs.lookahead.size);
        assert(mp_lfs_seed_window(&fs, check_sector, NULL) >= 128);
        assert(!mp_lfs_seed_window(&fs, check_sector, NULL));
        verify_window(&fs);
        assert(!writes && !syncs);
        int entries = 0;
        assert(!pocket_lfs_list(&fs, "photos", visit, &entries) && entries == 1);
        steps = 0;
        fail_at = cut;
        stamp = 456;
        int rc = pocket_lfs_store(&fs, path, after, sizeof(after), &fc);
        if (!cut) {
            assert(!rc && writes && syncs);
            total = steps;
        } else {
            assert(failed && rc < 0);
        }
        assert(!lfs_unmount(&fs));
        failed = false;
        fail_at = 0;
        assert(!lfs_mount(&fs, &cfg));
        uint8_t got[INDEX_BYTES];
        lfs_file_t f;
        assert(!lfs_file_open(&fs, &f, path, LFS_O_RDONLY));
        assert(lfs_file_size(&fs, &f) == INDEX_BYTES);
        assert(lfs_file_read(&fs, &f, got, sizeof(got)) == INDEX_BYTES);
        assert(!lfs_file_close(&fs, &f));
        bool committed = !memcmp(got, after, sizeof(got));
        assert(committed || (cut && !memcmp(got, before, sizeof(got))));
        assert(lfs_getattr(&fs, path, 't', &stamp, sizeof(stamp)) == sizeof(stamp));
        assert(stamp == (committed ? 456 : 123));
        assert(!lfs_unmount(&fs));
    }
    test_fallback();
    return 0;
}
