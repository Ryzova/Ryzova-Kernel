/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_MEDIA_M16_H
#define RYZ_MEDIA_M16_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_M16_SLAB_SIZE 65536U /* 64 KiB media GOP/frame slab */

typedef enum ryz_m16_status {
    RYZ_M16_OK = 0,
    RYZ_M16_ERR_ARG = 1,
    RYZ_M16_ERR_OOB = 2,
    RYZ_M16_ERR_IO = 3,
    RYZ_M16_ERR_QUOTA = 4,
    RYZ_M16_ERR_CORRUPT = 5,
    RYZ_M16_ERR_OOM = 6
} ryz_m16_status_t;

typedef struct ryz_m16_stats {
    uint64_t hits;
    uint64_t misses;
    uint64_t prefetches;
    uint64_t evictions;
    uint64_t cache_writes;
    uint64_t cache_reads;
    uint64_t peak_slabs;
    uint64_t live_slabs;
    uint64_t live_cached_meta;
} ryz_m16_stats_t;

typedef struct ryz_m16_cache ryz_m16_cache_t;

ryz_m16_cache_t *ryz_m16_create(
    uint64_t timeline_bytes,
    uint32_t max_slabs,
    uint32_t prefetch_ahead,
    int media_fd,
    int render_cache_fd,
    uint64_t cache_quota_bytes
);

void ryz_m16_destroy(ryz_m16_cache_t *c);

/* Reads one slab by timeline byte offset (must be slab-aligned).
 * Automatically triggers sequential read-ahead prefetch when playing forward. */
ryz_m16_status_t ryz_m16_read_slab(ryz_m16_cache_t *c, uint64_t offset, uint8_t out[RYZ_M16_SLAB_SIZE]);

/* Stores a rendered/graded slab into the quota-bounded disk render cache. */
ryz_m16_status_t ryz_m16_write_render_slab(ryz_m16_cache_t *c, uint64_t offset, const uint8_t data[RYZ_M16_SLAB_SIZE]);

ryz_m16_stats_t ryz_m16_get_stats(const ryz_m16_cache_t *c);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_MEDIA_M16_H */
