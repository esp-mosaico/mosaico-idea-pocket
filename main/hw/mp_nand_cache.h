// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* Dhara checkpoint records are 132 bytes. Cache only these short physical
 * reads, never logical sectors or the result of a program operation. */
#define MP_NAND_RECORD_BYTES 132u
#define MP_NAND_CACHE_BITS 8u
#define MP_NAND_CACHE_LINES (1u << MP_NAND_CACHE_BITS)

typedef struct {
    uint32_t tags[MP_NAND_CACHE_LINES]; /* Physical byte offset + 1, zero is invalid. */
    uint8_t data[MP_NAND_CACHE_LINES][MP_NAND_RECORD_BYTES];
} mp_nand_cache_t;

static inline unsigned mp_nand_cache_slot(uint32_t offset)
{
    return (offset * UINT32_C(2654435769)) >> (32u - MP_NAND_CACHE_BITS);
}

static inline bool mp_nand_cache_read(const mp_nand_cache_t *cache, uint32_t offset, void *dst)
{
    unsigned i = mp_nand_cache_slot(offset);
    if (cache->tags[i] != offset + 1u) return false;
    memcpy(dst, cache->data[i], MP_NAND_RECORD_BYTES);
    return true;
}

static inline void mp_nand_cache_fill(mp_nand_cache_t *cache, uint32_t offset, const void *src)
{
    unsigned i = mp_nand_cache_slot(offset);
    memcpy(cache->data[i], src, MP_NAND_RECORD_BYTES);
    cache->tags[i] = offset + 1u;
}

/* Invalidate before trying the mutation, including on a partial failure. */
static inline void mp_nand_cache_forget(mp_nand_cache_t *cache, uint64_t offset, size_t bytes)
{
    if (!bytes || offset >= UINT32_MAX) return;
    uint64_t end = offset + bytes;
    for (unsigned i = 0; i < MP_NAND_CACHE_LINES; ++i) {
        if (!cache->tags[i]) continue;
        uint32_t start = cache->tags[i] - 1u;
        if (start < end && start + MP_NAND_RECORD_BYTES > offset) cache->tags[i] = 0;
    }
}
