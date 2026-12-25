/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * ryzpager_k8.c — Standalone K8 24-byte sparse dirty-page packer & tests
 *                 aligned with docs/TOS1-K8.md.
 *
 * Contract:
 *   - Evicted dirty 4 KiB page whose nonzero bytes fit inside one 8-byte
 *     window packs into exactly 24 bytes on AMD64 (down from 32 bytes).
 *   - Low 12 bits of `addr_and_off` carry intra-page window offset (0..4088).
 *   - All-zero dirty pages still emit a record (underlying file may be nonzero).
 *   - Pages with a 9th nonzero byte outside the window are rejected (kept resident).
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>

#define RYZ_PAGE_SIZE 4096u
#define RYZ_MAX_OFF   (RYZ_PAGE_SIZE - 8u) /* 4088 */

typedef struct ryz_k8_record {
    uint64_t addr_and_off; /* page base (aligned 4 KiB) | window_offset (0..4088) */
    struct ryz_k8_record *next;
    uint8_t bytes[8];
} ryz_k8_record_t;

_Static_assert(sizeof(ryz_k8_record_t) == 24, "K8 packed record must be 24 bytes on AMD64");

int ryz_k8_pack_page(uint64_t page_addr, const uint8_t page[RYZ_PAGE_SIZE], ryz_k8_record_t *out) {
    if ((page_addr & 0xfffULL) != 0) return -1;

    /* Find first nonzero byte, skipping 8-byte zero blocks quickly. */
    size_t first = RYZ_PAGE_SIZE;
    for (size_t i = 0; i < RYZ_PAGE_SIZE; i += 8) {
        uint64_t w;
        memcpy(&w, page + i, 8);
        if (w != 0) {
            for (size_t j = 0; j < 8; j++) {
                if (page[i + j] != 0) {
                    first = i + j;
                    break;
                }
            }
            break;
        }
    }

    if (first == RYZ_PAGE_SIZE) {
        /* All-zero dirty page still requires a record. */
        out->addr_and_off = page_addr;
        out->next = NULL;
        memset(out->bytes, 0, 8);
        return 1;
    }

    size_t win_off = (first > RYZ_MAX_OFF) ? RYZ_MAX_OFF : first;
    size_t suffix = win_off + 8;

    /* Verify entire suffix after window is zero. */
    for (size_t i = suffix; i < RYZ_PAGE_SIZE; i++) {
        if (page[i] != 0) {
            return 0; /* dense page: keep resident */
        }
    }

    out->addr_and_off = page_addr | (uint64_t)win_off;
    out->next = NULL;
    memcpy(out->bytes, page + win_off, 8);
    return 1;
}

void ryz_k8_unpack_page(const ryz_k8_record_t *rec, uint8_t out_page[RYZ_PAGE_SIZE]) {
    memset(out_page, 0, RYZ_PAGE_SIZE);
    size_t off = (size_t)(rec->addr_and_off & 0xfffULL);
    assert(off <= RYZ_MAX_OFF);
    memcpy(out_page + off, rec->bytes, 8);
}

int main(void) {
    uint8_t page[RYZ_PAGE_SIZE];
    uint8_t restored[RYZ_PAGE_SIZE];
    ryz_k8_record_t rec;

    /* 1. All-zero dirty page */
    memset(page, 0, sizeof(page));
    assert(ryz_k8_pack_page(0x100000ULL, page, &rec) == 1);
    ryz_k8_unpack_page(&rec, restored);
    assert(memcmp(page, restored, RYZ_PAGE_SIZE) == 0);

    /* 2. Every possible start offset 0..4088 */
    for (size_t off = 0; off <= RYZ_MAX_OFF; off++) {
        memset(page, 0, sizeof(page));
        page[off] = (uint8_t)(0x5a ^ (off & 0xff));
        page[off + 7] = (uint8_t)(0xa5 ^ (off & 0xff));
        int rc = ryz_k8_pack_page(0x200000ULL + (off * RYZ_PAGE_SIZE), page, &rec);
        assert(rc == 1);
        ryz_k8_unpack_page(&rec, restored);
        assert(memcmp(page, restored, RYZ_PAGE_SIZE) == 0);
    }

    /* 3. Tail byte at 4095 snaps window to 4088 */
    memset(page, 0, sizeof(page));
    page[4095] = 0xfe;
    assert(ryz_k8_pack_page(0x400000ULL, page, &rec) == 1);
    assert((rec.addr_and_off & 0xfffULL) == 4088);
    ryz_k8_unpack_page(&rec, restored);
    assert(memcmp(page, restored, RYZ_PAGE_SIZE) == 0);

    /* 4. 9th nonzero byte outside window must be refused */
    memset(page, 0, sizeof(page));
    page[100] = 1;
    page[108] = 2;
    assert(ryz_k8_pack_page(0x500000ULL, page, &rec) == 0);

    /* 5. Misaligned address rejected */
    assert(ryz_k8_pack_page(0x500001ULL, page, &rec) == -1);

    printf("{\"status\":\"PASS\",\"record_bytes\":%zu,\"offsets_tested\":%u,\"saved_per_million_bytes\":%llu}\n",
           sizeof(ryz_k8_record_t),
           RYZ_MAX_OFF + 1u,
           (unsigned long long)((32u - sizeof(ryz_k8_record_t)) * 1000000ULL));
    return 0;
}
