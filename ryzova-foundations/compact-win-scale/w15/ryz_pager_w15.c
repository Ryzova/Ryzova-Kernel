/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_pager_w15.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HASH_BUCKETS 1024U
#define SWAP_MAGIC   0x52595A35U /* "RYZ5" */

typedef struct ryz_w15_frame {
    uint64_t vpn;
    uint8_t  dirty;
    uint8_t *data;
    struct ryz_w15_frame *hnext;
    struct ryz_w15_frame *lru_prev;
    struct ryz_w15_frame *lru_next;
} ryz_w15_frame_t;

typedef struct ryz_w15_swap_rec {
    uint64_t vpn;
    uint64_t file_off;
    uint64_t checksum;
    uint32_t stored_len; /* bytes of payload after 4B magic */
    struct ryz_w15_swap_rec *next;
} ryz_w15_swap_rec_t;

struct ryz_w15_pager {
    uint64_t virtual_limit;
    uint64_t max_vpn;
    uint32_t max_frames;
    int      backing_fd;
    uint64_t backing_size;
    int      swap_fd;
    uint64_t swap_quota_bytes;
    uint64_t swap_cursor;

    ryz_w15_frame_t    *frames[HASH_BUCKETS];
    ryz_w15_frame_t    *lru_head; /* MRU */
    ryz_w15_frame_t    *lru_tail; /* LRU */
    ryz_w15_sparse_rec_t *sparse[HASH_BUCKETS];
    ryz_w15_swap_rec_t *swap[HASH_BUCKETS];

    ryz_w15_stats_t stats;
};

static uint32_t hash_vpn(uint64_t vpn) {
    vpn ^= vpn >> 30;
    vpn *= 0xbf58476d1ce4e5b9ULL;
    vpn ^= vpn >> 27;
    vpn *= 0x94d049bb133111ebULL;
    vpn ^= vpn >> 31;
    return (uint32_t)(vpn & (HASH_BUCKETS - 1U));
}

static uint64_t fnv1a_64(const uint8_t *buf, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)buf[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static int pread_full(int fd, off_t off, void *buf, size_t len) {
    uint8_t *dst = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread(fd, dst + done, len - done, off + (off_t)done);
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

static int pwrite_full(int fd, off_t off, const void *buf, size_t len) {
    const uint8_t *src = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pwrite(fd, src + done, len - done, off + (off_t)done);
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

/* Simple bounded PackBits-style RLE codec for swap extents (deterministic, zero deps).
 * Encodes runs >= 3 bytes as [0x80 | (count-1), val]; literals as [count-1, bytes...]. */
static size_t rle_compress(const uint8_t *in, size_t len, uint8_t *out, size_t out_cap) {
    size_t i = 0, o = 0;
    while (i < len) {
        size_t run = 1;
        while (i + run < len && run < 128 && in[i + run] == in[i]) run++;
        if (run >= 3) {
            if (o + 2 > out_cap) return 0;
            out[o++] = (uint8_t)(0x80U | (run - 1U));
            out[o++] = in[i];
            i += run;
        } else {
            size_t lit = 0;
            while (i + lit < len && lit < 128) {
                size_t ahead = 1;
                while (i + lit + ahead < len && ahead < 3 && in[i + lit + ahead] == in[i + lit]) ahead++;
                if (ahead >= 3) break;
                lit++;
            }
            if (lit == 0) lit = 1;
            if (o + 1 + lit > out_cap) return 0;
            out[o++] = (uint8_t)(lit - 1U);
            memcpy(out + o, in + i, lit);
            o += lit;
            i += lit;
        }
    }
    return o;
}

static int rle_decompress(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len) {
    size_t i = 0, o = 0;
    while (i < in_len) {
        uint8_t hdr = in[i++];
        if (hdr & 0x80U) {
            size_t cnt = (size_t)(hdr & 0x7FU) + 1U;
            if (i >= in_len || o + cnt > out_len) return -1;
            uint8_t v = in[i++];
            memset(out + o, v, cnt);
            o += cnt;
        } else {
            size_t cnt = (size_t)hdr + 1U;
            if (i + cnt > in_len || o + cnt > out_len) return -1;
            memcpy(out + o, in + i, cnt);
            i += cnt;
            o += cnt;
        }
    }
    return (o == out_len) ? 0 : -1;
}

/* Returns 1 if all nonzero bytes fit in a single 8-byte window (K8 rule). */
static int try_sparse_window(const uint8_t page[RYZ_W15_PAGE_SIZE], uint16_t *off_out, uint8_t bytes_out[8]) {
    size_t first = RYZ_W15_PAGE_SIZE;
    for (size_t i = 0; i < RYZ_W15_PAGE_SIZE; i++) {
        if (page[i] != 0) {
            first = i;
            break;
        }
    }
    if (first == RYZ_W15_PAGE_SIZE) {
        /* All-zero dirty page still needs a record to mask nonzero backing file bytes */
        *off_out = 0;
        memset(bytes_out, 0, 8);
        return 1;
    }
    if (first > RYZ_W15_PAGE_SIZE - 8U) {
        first = RYZ_W15_PAGE_SIZE - 8U;
    }
    for (size_t i = first + 8U; i < RYZ_W15_PAGE_SIZE; i++) {
        if (page[i] != 0) return 0;
    }
    *off_out = (uint16_t)first;
    memcpy(bytes_out, page + first, 8);
    return 1;
}

static void lru_remove(ryz_w15_pager_t *p, ryz_w15_frame_t *f) {
    if (f->lru_prev) f->lru_prev->lru_next = f->lru_next;
    else p->lru_head = f->lru_next;
    if (f->lru_next) f->lru_next->lru_prev = f->lru_prev;
    else p->lru_tail = f->lru_prev;
    f->lru_prev = NULL;
    f->lru_next = NULL;
}

static void lru_push_front(ryz_w15_pager_t *p, ryz_w15_frame_t *f) {
    f->lru_prev = NULL;
    f->lru_next = p->lru_head;
    if (p->lru_head) p->lru_head->lru_prev = f;
    else p->lru_tail = f;
    p->lru_head = f;
}

static ryz_w15_frame_t *find_frame(ryz_w15_pager_t *p, uint64_t vpn) {
    uint32_t b = hash_vpn(vpn);
    for (ryz_w15_frame_t *f = p->frames[b]; f; f = f->hnext) {
        if (f->vpn == vpn) return f;
    }
    return NULL;
}

static void remove_frame_hash(ryz_w15_pager_t *p, ryz_w15_frame_t *target) {
    uint32_t b = hash_vpn(target->vpn);
    ryz_w15_frame_t **pp = &p->frames[b];
    while (*pp) {
        if (*pp == target) {
            *pp = target->hnext;
            return;
        }
        pp = &(*pp)->hnext;
    }
}

static ryz_w15_sparse_rec_t *pop_sparse(ryz_w15_pager_t *p, uint64_t vpn) {
    uint32_t b = hash_vpn(vpn);
    ryz_w15_sparse_rec_t **pp = &p->sparse[b];
    while (*pp) {
        if (((*pp)->vpn_and_off >> RYZ_W15_PAGE_SHIFT) == vpn) {
            ryz_w15_sparse_rec_t *r = *pp;
            *pp = r->next;
            p->stats.live_sparse--;
            return r;
        }
        pp = &(*pp)->next;
    }
    return NULL;
}

static ryz_w15_swap_rec_t *pop_swap(ryz_w15_pager_t *p, uint64_t vpn) {
    uint32_t b = hash_vpn(vpn);
    ryz_w15_swap_rec_t **pp = &p->swap[b];
    while (*pp) {
        if ((*pp)->vpn == vpn) {
            ryz_w15_swap_rec_t *r = *pp;
            *pp = r->next;
            p->stats.live_swap--;
            return r;
        }
        pp = &(*pp)->next;
    }
    return NULL;
}

static ryz_w15_status_t evict_one(ryz_w15_pager_t *p) {
    ryz_w15_frame_t *v = p->lru_tail;
    if (!v) return RYZ_W15_ERR_OOM;

    if (!v->dirty) {
        p->stats.clean_evictions++;
    } else {
        uint16_t off = 0;
        uint8_t win[8];
        if (try_sparse_window(v->data, &off, win)) {
            ryz_w15_sparse_rec_t *old = pop_sparse(p, v->vpn);
            free(old);
            ryz_w15_sparse_rec_t *r = (ryz_w15_sparse_rec_t *)malloc(sizeof(*r));
            if (!r) return RYZ_W15_ERR_OOM;
            r->vpn_and_off = (v->vpn << RYZ_W15_PAGE_SHIFT) | (uint64_t)(off & 0xFFFU);
            memcpy(r->bytes, win, 8);
            uint32_t b = hash_vpn(v->vpn);
            r->next = p->sparse[b];
            p->sparse[b] = r;
            p->stats.sparse_packs++;
            p->stats.live_sparse++;
        } else {
            if (p->swap_fd < 0) return RYZ_W15_ERR_OOM;
            uint8_t cbuf[RYZ_W15_PAGE_SIZE + 128];
            size_t clen = rle_compress(v->data, RYZ_W15_PAGE_SIZE, cbuf, sizeof(cbuf));
            uint8_t raw_mode = 0;
            const uint8_t *payload = cbuf;
            uint32_t store_len = (uint32_t)clen;
            if (clen == 0 || clen >= RYZ_W15_PAGE_SIZE) {
                raw_mode = 1;
                payload = v->data;
                store_len = RYZ_W15_PAGE_SIZE;
            }
            uint64_t rec_bytes = 5ULL + (uint64_t)store_len; /* 4B magic + 1B mode + payload */
            if (p->swap_quota_bytes > 0 && p->swap_cursor + rec_bytes > p->swap_quota_bytes) {
                return RYZ_W15_ERR_SWAP_QUOTA;
            }
            uint8_t hdr[5];
            uint32_t magic = SWAP_MAGIC;
            memcpy(hdr, &magic, 4);
            hdr[4] = raw_mode;
            uint64_t off_file = p->swap_cursor;
            if (pwrite_full(p->swap_fd, (off_t)off_file, hdr, 5) != 0 ||
                pwrite_full(p->swap_fd, (off_t)(off_file + 5ULL), payload, store_len) != 0) {
                return RYZ_W15_ERR_IO;
            }
            p->swap_cursor += rec_bytes;

            ryz_w15_swap_rec_t *old = pop_swap(p, v->vpn);
            free(old);
            ryz_w15_swap_rec_t *sr = (ryz_w15_swap_rec_t *)malloc(sizeof(*sr));
            if (!sr) return RYZ_W15_ERR_OOM;
            sr->vpn = v->vpn;
            sr->file_off = off_file;
            sr->checksum = fnv1a_64(v->data, RYZ_W15_PAGE_SIZE);
            sr->stored_len = store_len;
            uint32_t b = hash_vpn(v->vpn);
            sr->next = p->swap[b];
            p->swap[b] = sr;

            p->stats.swap_spills++;
            p->stats.swap_raw_bytes += RYZ_W15_PAGE_SIZE;
            p->stats.swap_stored_bytes += rec_bytes;
            if (p->swap_cursor > p->stats.swap_peak_bytes) {
                p->stats.swap_peak_bytes = p->swap_cursor;
            }
            p->stats.live_swap++;
        }
    }

    lru_remove(p, v);
    remove_frame_hash(p, v);
    free(v->data);
    free(v);
    p->stats.live_frames--;
    return RYZ_W15_OK;
}

static ryz_w15_status_t fault_in(ryz_w15_pager_t *p, uint64_t vpn, ryz_w15_frame_t **out_f) {
    ryz_w15_frame_t *existing = find_frame(p, vpn);
    if (existing) {
        lru_remove(p, existing);
        lru_push_front(p, existing);
        *out_f = existing;
        return RYZ_W15_OK;
    }

    p->stats.faults++;
    if (p->stats.live_frames >= p->max_frames) {
        ryz_w15_status_t ev = evict_one(p);
        if (ev != RYZ_W15_OK) return ev;
    }

    uint8_t *page = (uint8_t *)calloc(1, RYZ_W15_PAGE_SIZE);
    if (!page) return RYZ_W15_ERR_OOM;
    uint8_t dirty = 0;

    ryz_w15_sparse_rec_t *sp = pop_sparse(p, vpn);
    if (sp) {
        uint16_t off = (uint16_t)(sp->vpn_and_off & 0xFFFU);
        if (off > RYZ_W15_PAGE_SIZE - 8U) {
            free(sp);
            free(page);
            return RYZ_W15_ERR_CORRUPT_SWAP;
        }
        memcpy(page + off, sp->bytes, 8);
        free(sp);
        dirty = 1;
        p->stats.sparse_restores++;
    } else {
        ryz_w15_swap_rec_t *sr = pop_swap(p, vpn);
        if (sr) {
            uint8_t hdr[5];
            if (pread_full(p->swap_fd, (off_t)sr->file_off, hdr, 5) != 0) {
                free(sr);
                free(page);
                return RYZ_W15_ERR_IO;
            }
            uint32_t magic = 0;
            memcpy(&magic, hdr, 4);
            if (magic != SWAP_MAGIC || sr->stored_len > RYZ_W15_PAGE_SIZE + 128U) {
                free(sr);
                free(page);
                return RYZ_W15_ERR_CORRUPT_SWAP;
            }
            uint8_t tmp[RYZ_W15_PAGE_SIZE + 128];
            if (pread_full(p->swap_fd, (off_t)(sr->file_off + 5ULL), tmp, sr->stored_len) != 0) {
                free(sr);
                free(page);
                return RYZ_W15_ERR_IO;
            }
            if (hdr[4] == 1) {
                if (sr->stored_len != RYZ_W15_PAGE_SIZE) {
                    free(sr);
                    free(page);
                    return RYZ_W15_ERR_CORRUPT_SWAP;
                }
                memcpy(page, tmp, RYZ_W15_PAGE_SIZE);
            } else {
                if (rle_decompress(tmp, sr->stored_len, page, RYZ_W15_PAGE_SIZE) != 0) {
                    free(sr);
                    free(page);
                    return RYZ_W15_ERR_CORRUPT_SWAP;
                }
            }
            if (fnv1a_64(page, RYZ_W15_PAGE_SIZE) != sr->checksum) {
                free(sr);
                free(page);
                return RYZ_W15_ERR_CORRUPT_SWAP;
            }
            free(sr);
            dirty = 1;
            p->stats.swap_restores++;
        } else {
            /* Clean load from optional backing image file */
            uint64_t foff = vpn << RYZ_W15_PAGE_SHIFT;
            if (p->backing_fd >= 0 && foff < p->backing_size) {
                uint64_t avail = p->backing_size - foff;
                size_t to_read = avail < RYZ_W15_PAGE_SIZE ? (size_t)avail : RYZ_W15_PAGE_SIZE;
                if (pread_full(p->backing_fd, (off_t)foff, page, to_read) != 0) {
                    free(page);
                    return RYZ_W15_ERR_IO;
                }
            }
            p->stats.clean_loads++;
        }
    }

    ryz_w15_frame_t *f = (ryz_w15_frame_t *)malloc(sizeof(*f));
    if (!f) {
        free(page);
        return RYZ_W15_ERR_OOM;
    }
    f->vpn = vpn;
    f->dirty = dirty;
    f->data = page;
    uint32_t b = hash_vpn(vpn);
    f->hnext = p->frames[b];
    p->frames[b] = f;
    f->lru_prev = NULL;
    f->lru_next = NULL;
    lru_push_front(p, f);

    p->stats.live_frames++;
    if (p->stats.live_frames > p->stats.peak_frames) {
        p->stats.peak_frames = p->stats.live_frames;
    }
    *out_f = f;
    return RYZ_W15_OK;
}

ryz_w15_pager_t *ryz_w15_create(
    uint64_t virtual_limit_bytes,
    uint32_t max_frames,
    int backing_fd,
    uint64_t backing_size,
    int swap_fd,
    uint64_t swap_quota_bytes
) {
    if (virtual_limit_bytes == 0 || (virtual_limit_bytes & (RYZ_W15_PAGE_SIZE - 1U)) != 0 || max_frames == 0) {
        return NULL;
    }
    ryz_w15_pager_t *p = (ryz_w15_pager_t *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->virtual_limit = virtual_limit_bytes;
    p->max_vpn = virtual_limit_bytes >> RYZ_W15_PAGE_SHIFT;
    p->max_frames = max_frames;
    p->backing_fd = backing_fd;
    p->backing_size = backing_size;
    p->swap_fd = swap_fd;
    p->swap_quota_bytes = swap_quota_bytes;
    return p;
}

void ryz_w15_destroy(ryz_w15_pager_t *p) {
    if (!p) return;
    for (uint32_t i = 0; i < HASH_BUCKETS; i++) {
        ryz_w15_frame_t *f = p->frames[i];
        while (f) {
            ryz_w15_frame_t *nx = f->hnext;
            free(f->data);
            free(f);
            f = nx;
        }
        ryz_w15_sparse_rec_t *sp = p->sparse[i];
        while (sp) {
            ryz_w15_sparse_rec_t *nx = sp->next;
            free(sp);
            sp = nx;
        }
        ryz_w15_swap_rec_t *sr = p->swap[i];
        while (sr) {
            ryz_w15_swap_rec_t *nx = sr->next;
            free(sr);
            sr = nx;
        }
    }
    free(p);
}

ryz_w15_status_t ryz_w15_write_page(ryz_w15_pager_t *p, uint64_t vaddr, const uint8_t data[RYZ_W15_PAGE_SIZE]) {
    if (!p || !data) return RYZ_W15_ERR_ARG;
    if ((vaddr & (RYZ_W15_PAGE_SIZE - 1U)) != 0) return RYZ_W15_ERR_ARG;
    uint64_t vpn = vaddr >> RYZ_W15_PAGE_SHIFT;
    if (vpn >= p->max_vpn) return RYZ_W15_ERR_OOB;

    ryz_w15_frame_t *f = NULL;
    ryz_w15_status_t st = fault_in(p, vpn, &f);
    if (st != RYZ_W15_OK) return st;
    memcpy(f->data, data, RYZ_W15_PAGE_SIZE);
    f->dirty = 1;
    return RYZ_W15_OK;
}

ryz_w15_status_t ryz_w15_read_page(ryz_w15_pager_t *p, uint64_t vaddr, uint8_t out[RYZ_W15_PAGE_SIZE]) {
    if (!p || !out) return RYZ_W15_ERR_ARG;
    if ((vaddr & (RYZ_W15_PAGE_SIZE - 1U)) != 0) return RYZ_W15_ERR_ARG;
    uint64_t vpn = vaddr >> RYZ_W15_PAGE_SHIFT;
    if (vpn >= p->max_vpn) return RYZ_W15_ERR_OOB;

    ryz_w15_frame_t *f = NULL;
    ryz_w15_status_t st = fault_in(p, vpn, &f);
    if (st != RYZ_W15_OK) return st;
    memcpy(out, f->data, RYZ_W15_PAGE_SIZE);
    return RYZ_W15_OK;
}

ryz_w15_stats_t ryz_w15_get_stats(const ryz_w15_pager_t *p) {
    ryz_w15_stats_t z;
    memset(&z, 0, sizeof(z));
    return p ? p->stats : z;
}
