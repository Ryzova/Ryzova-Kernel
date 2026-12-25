/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_PAGER_W15_H
#define RYZ_PAGER_W15_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_W15_PAGE_SIZE 4096U
#define RYZ_W15_PAGE_SHIFT 12U

/* K8-compatible 24-byte sparse dirty-page record (8B window) */
typedef struct ryz_w15_sparse_rec {
    uint64_t vpn_and_off; /* upper 52 bits = vpn, low 12 bits = byte offset [0..4088] */
    struct ryz_w15_sparse_rec *next;
    uint8_t  bytes[8];
} ryz_w15_sparse_rec_t;

_Static_assert(sizeof(ryz_w15_sparse_rec_t) == 24, "K8 sparse record must be 24 bytes");

typedef enum ryz_w15_status {
    RYZ_W15_OK = 0,
    RYZ_W15_ERR_ARG = 1,
    RYZ_W15_ERR_OOB = 2,
    RYZ_W15_ERR_OOM = 3,
    RYZ_W15_ERR_IO = 4,
    RYZ_W15_ERR_SWAP_QUOTA = 5,
    RYZ_W15_ERR_CORRUPT_SWAP = 6
} ryz_w15_status_t;

typedef struct ryz_w15_stats {
    uint64_t faults;
    uint64_t clean_loads;
    uint64_t clean_evictions;
    uint64_t sparse_packs;
    uint64_t sparse_restores;
    uint64_t swap_spills;
    uint64_t swap_restores;
    uint64_t swap_raw_bytes;
    uint64_t swap_stored_bytes;
    uint64_t swap_peak_bytes;
    uint64_t peak_frames;
    uint64_t live_frames;
    uint64_t live_sparse;
    uint64_t live_swap;
} ryz_w15_stats_t;

typedef struct ryz_w15_pager ryz_w15_pager_t;

/* Creates a 64-bit demand pager spanning [0, virtual_limit_bytes).
 * backing_fd: optional read-only image file (-1 for anonymous zero space).
 * swap_fd: optional read-write swap backing file (-1 disables Tier B swap).
 * max_frames: resident 4 KiB frame cap (enforces tight RAM budget).
 * swap_quota_bytes: maximum bytes written to swap_fd (0 => unlimited). */
ryz_w15_pager_t *ryz_w15_create(
    uint64_t virtual_limit_bytes,
    uint32_t max_frames,
    int backing_fd,
    uint64_t backing_size,
    int swap_fd,
    uint64_t swap_quota_bytes
);

void ryz_w15_destroy(ryz_w15_pager_t *p);

ryz_w15_status_t ryz_w15_write_page(ryz_w15_pager_t *p, uint64_t vaddr, const uint8_t data[RYZ_W15_PAGE_SIZE]);
ryz_w15_status_t ryz_w15_read_page(ryz_w15_pager_t *p, uint64_t vaddr, uint8_t out[RYZ_W15_PAGE_SIZE]);
ryz_w15_stats_t  ryz_w15_get_stats(const ryz_w15_pager_t *p);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_PAGER_W15_H */
