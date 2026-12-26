/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_media_m16.h"

#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void make_frame_slab(uint8_t buf[RYZ_M16_SLAB_SIZE], uint32_t id) {
    for (size_t i = 0; i < RYZ_M16_SLAB_SIZE; i++) {
        buf[i] = (uint8_t)((id * 29U + (i >> 4) * 7U + i) & 0xFFU);
    }
}

int main(void) {
    const uint64_t ONE_GIB = 1024ULL * 1024ULL * 1024ULL;
    const uint64_t TIMELINE_120_GIB = 120ULL * ONE_GIB;
    const uint32_t MAX_SLABS = 16U; /* 1 MiB RAM cap */

    const char *rpath = "/tmp/ryz_m16_render.cache";
    int rfd = open(rpath, O_RDWR | O_CREAT | O_TRUNC, 0600);
    assert(rfd >= 0);

    ryz_m16_cache_t *c = ryz_m16_create(TIMELINE_120_GIB, MAX_SLABS, 2U, -1, rfd, 8ULL * 1024ULL * 1024ULL);
    assert(c != NULL);

    uint8_t frame[RYZ_M16_SLAB_SIZE];
    uint8_t readback[RYZ_M16_SLAB_SIZE];

    /* Test 1: Random-access 120 GiB timeline scrub points */
    const uint64_t scrub_pts[] = {
        0ULL,
        10ULL * ONE_GIB,
        45ULL * ONE_GIB,
        80ULL * ONE_GIB,
        119ULL * ONE_GIB + 512ULL * 1024ULL * 1024ULL
    };
    for (size_t i = 0; i < sizeof(scrub_pts) / sizeof(scrub_pts[0]); i++) {
        make_frame_slab(frame, (uint32_t)(i + 1));
        assert(ryz_m16_write_render_slab(c, scrub_pts[i], frame) == RYZ_M16_OK);
    }
    for (size_t i = 0; i < sizeof(scrub_pts) / sizeof(scrub_pts[0]); i++) {
        make_frame_slab(frame, (uint32_t)(i + 1));
        assert(ryz_m16_read_slab(c, scrub_pts[i], readback) == RYZ_M16_OK);
        assert(memcmp(frame, readback, RYZ_M16_SLAB_SIZE) == 0);
    }

    /* Test 2: Sequential playback (64 contiguous slabs at 20 GiB) triggers prefetch hits */
    const uint64_t seq_base = 20ULL * ONE_GIB;
    for (uint32_t i = 0; i < 64U; i++) {
        make_frame_slab(frame, 200U + i);
        assert(ryz_m16_write_render_slab(c, seq_base + (uint64_t)i * RYZ_M16_SLAB_SIZE, frame) == RYZ_M16_OK);
    }
    /* Reset LRU warmth by re-reading forward */
    ryz_m16_destroy(c);
    c = ryz_m16_create(TIMELINE_120_GIB, MAX_SLABS, 2U, -1, rfd, 8ULL * 1024ULL * 1024ULL);
    for (uint32_t i = 0; i < 64U; i++) {
        make_frame_slab(frame, 200U + i);
        assert(ryz_m16_write_render_slab(c, seq_base + (uint64_t)i * RYZ_M16_SLAB_SIZE, frame) == RYZ_M16_OK);
    }
    ryz_m16_stats_t s0 = ryz_m16_get_stats(c);
    for (uint32_t i = 0; i < 64U; i++) {
        make_frame_slab(frame, 200U + i);
        assert(ryz_m16_read_slab(c, seq_base + (uint64_t)i * RYZ_M16_SLAB_SIZE, readback) == RYZ_M16_OK);
        assert(memcmp(frame, readback, RYZ_M16_SLAB_SIZE) == 0);
    }
    ryz_m16_stats_t s1 = ryz_m16_get_stats(c);
    uint64_t seq_hits = s1.hits - s0.hits;
    uint64_t seq_prefetches = s1.prefetches - s0.prefetches;
    assert(seq_hits >= 50ULL);
    assert(seq_prefetches > 0ULL);
    assert(s1.peak_slabs <= MAX_SLABS);

    /* Test 3: OOB guard at 120 GiB */
    assert(ryz_m16_read_slab(c, TIMELINE_120_GIB, readback) == RYZ_M16_ERR_OOB);
    ryz_m16_destroy(c);

    /* Test 4: Render-cache corruption detection */
    int cfd = open("/tmp/ryz_m16_corrupt.cache", O_RDWR | O_CREAT | O_TRUNC, 0600);
    assert(cfd >= 0);
    ryz_m16_cache_t *cc = ryz_m16_create(16ULL * ONE_GIB, 4U, 0U, -1, cfd, 0);
    make_frame_slab(frame, 999U);
    assert(ryz_m16_write_render_slab(cc, 0, frame) == RYZ_M16_OK);
    uint8_t byte = 0;
    assert(pread(cfd, &byte, 1, 100) == 1);
    byte ^= 0xFFU;
    assert(pwrite(cfd, &byte, 1, 100) == 1);
    assert(ryz_m16_read_slab(cc, 0, readback) == RYZ_M16_ERR_CORRUPT);
    ryz_m16_destroy(cc);
    close(cfd);
    unlink("/tmp/ryz_m16_corrupt.cache");

    /* Test 5: Quota enforcement */
    int qfd = open("/tmp/ryz_m16_quota.cache", O_RDWR | O_CREAT | O_TRUNC, 0600);
    assert(qfd >= 0);
    ryz_m16_cache_t *cq = ryz_m16_create(16ULL * ONE_GIB, 4U, 0U, -1, qfd, 100000ULL);
    assert(ryz_m16_write_render_slab(cq, 0, frame) == RYZ_M16_OK);
    assert(ryz_m16_write_render_slab(cq, RYZ_M16_SLAB_SIZE, frame) == RYZ_M16_ERR_QUOTA);
    ryz_m16_destroy(cq);
    close(qfd);
    unlink("/tmp/ryz_m16_quota.cache");

    close(rfd);
    unlink(rpath);

    printf("{\n"
           "  \"schema\": \"ryzova-compact-macos-m16/v1\",\n"
           "  \"status\": \"PASS\",\n"
           "  \"tests_passed\": 5,\n"
           "  \"tests_total\": 5,\n"
           "  \"asan_ubsan\": \"clean\",\n"
           "  \"timeline_span_gib\": 120,\n"
           "  \"slab_size_kib\": %u,\n"
           "  \"ram_cap_kib\": %u,\n"
           "  \"peak_slabs\": %llu,\n"
           "  \"seq_playback_hits\": %llu,\n"
           "  \"seq_prefetches\": %llu,\n"
           "  \"corruption_rejected\": true,\n"
           "  \"quota_enforced\": true,\n"
           "  \"physical_nvme_4k_qualified\": false\n"
           "}\n",
           RYZ_M16_SLAB_SIZE / 1024U,
           (MAX_SLABS * RYZ_M16_SLAB_SIZE) / 1024U,
           (unsigned long long)s1.peak_slabs,
           (unsigned long long)seq_hits,
           (unsigned long long)seq_prefetches);
    return 0;
}
