/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_media_m16.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HASH_BUCKETS 256U
#define REC_MAGIC    0x4D313643U /* "M16C" */

typedef struct slab_node {
    uint64_t index;
    uint8_t *data;
    struct slab_node *hnext;
    struct slab_node *prev;
    struct slab_node *next;
} slab_node_t;

typedef struct cache_meta {
    uint64_t index;
    uint64_t file_off;
    uint64_t checksum;
    struct cache_meta *next;
} cache_meta_t;

struct ryz_m16_cache {
    uint64_t timeline_bytes;
    uint64_t max_slabs_total;
    uint32_t max_resident;
    uint32_t prefetch_ahead;
    int      media_fd;
    int      render_fd;
    uint64_t cache_quota;
    uint64_t cache_cursor;
    uint64_t last_idx;
    uint8_t  has_last;

    slab_node_t  *buckets[HASH_BUCKETS];
    slab_node_t  *lru_head;
    slab_node_t  *lru_tail;
    cache_meta_t *meta[HASH_BUCKETS];
    ryz_m16_stats_t stats;
};

static uint32_t hidx(uint64_t v) {
    v ^= v >> 30;
    v *= 0xbf58476d1ce4e5b9ULL;
    v ^= v >> 27;
    return (uint32_t)(v & (HASH_BUCKETS - 1U));
}

static uint64_t fnv1a_64(const uint8_t *b, size_t n) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= (uint64_t)b[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static int pread_full(int fd, off_t off, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pread(fd, p + done, len - done, off + (off_t)done);
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

static int pwrite_full(int fd, off_t off, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = pwrite(fd, p + done, len - done, off + (off_t)done);
        if (n <= 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

static void lru_remove(ryz_m16_cache_t *c, slab_node_t *s) {
    if (s->prev) s->prev->next = s->next;
    else c->lru_head = s->next;
    if (s->next) s->next->prev = s->prev;
    else c->lru_tail = s->prev;
    s->prev = NULL;
    s->next = NULL;
}

static void lru_push(ryz_m16_cache_t *c, slab_node_t *s) {
    s->prev = NULL;
    s->next = c->lru_head;
    if (c->lru_head) c->lru_head->prev = s;
    else c->lru_tail = s;
    c->lru_head = s;
}

static slab_node_t *find_slab(ryz_m16_cache_t *c, uint64_t idx) {
    for (slab_node_t *s = c->buckets[hidx(idx)]; s; s = s->hnext) {
        if (s->index == idx) return s;
    }
    return NULL;
}

static cache_meta_t *find_meta(ryz_m16_cache_t *c, uint64_t idx) {
    for (cache_meta_t *m = c->meta[hidx(idx)]; m; m = m->next) {
        if (m->index == idx) return m;
    }
    return NULL;
}

static void evict_lru(ryz_m16_cache_t *c) {
    slab_node_t *v = c->lru_tail;
    if (!v) return;
    lru_remove(c, v);
    slab_node_t **pp = &c->buckets[hidx(v->index)];
    while (*pp) {
        if (*pp == v) {
            *pp = v->hnext;
            break;
        }
        pp = &(*pp)->hnext;
    }
    free(v->data);
    free(v);
    c->stats.live_slabs--;
    c->stats.evictions++;
}

static ryz_m16_status_t load_slab(ryz_m16_cache_t *c, uint64_t idx, slab_node_t **out_s, int is_prefetch) {
    slab_node_t *ex = find_slab(c, idx);
    if (ex) {
        if (!is_prefetch) {
            c->stats.hits++;
            lru_remove(c, ex);
            lru_push(c, ex);
        }
        *out_s = ex;
        return RYZ_M16_OK;
    }
    if (!is_prefetch) c->stats.misses++;
    else c->stats.prefetches++;

    if (c->stats.live_slabs >= c->max_resident) {
        evict_lru(c);
    }

    uint8_t *buf = (uint8_t *)calloc(1, RYZ_M16_SLAB_SIZE);
    if (!buf) return RYZ_M16_ERR_OOM;

    cache_meta_t *m = find_meta(c, idx);
    if (m && c->render_fd >= 0) {
        uint32_t magic = 0;
        if (pread_full(c->render_fd, (off_t)m->file_off, &magic, 4) != 0 || magic != REC_MAGIC ||
            pread_full(c->render_fd, (off_t)(m->file_off + 4ULL), buf, RYZ_M16_SLAB_SIZE) != 0) {
            free(buf);
            return RYZ_M16_ERR_CORRUPT;
        }
        if (fnv1a_64(buf, RYZ_M16_SLAB_SIZE) != m->checksum) {
            free(buf);
            return RYZ_M16_ERR_CORRUPT;
        }
        c->stats.cache_reads++;
    } else if (c->media_fd >= 0) {
        uint64_t foff = idx * (uint64_t)RYZ_M16_SLAB_SIZE;
        if (pread_full(c->media_fd, (off_t)foff, buf, RYZ_M16_SLAB_SIZE) != 0) {
            free(buf);
            return RYZ_M16_ERR_IO;
        }
    }

    slab_node_t *s = (slab_node_t *)malloc(sizeof(*s));
    if (!s) {
        free(buf);
        return RYZ_M16_ERR_OOM;
    }
    s->index = idx;
    s->data = buf;
    uint32_t b = hidx(idx);
    s->hnext = c->buckets[b];
    c->buckets[b] = s;
    s->prev = NULL;
    s->next = NULL;
    lru_push(c, s);
    c->stats.live_slabs++;
    if (c->stats.live_slabs > c->stats.peak_slabs) {
        c->stats.peak_slabs = c->stats.live_slabs;
    }
    *out_s = s;
    return RYZ_M16_OK;
}

ryz_m16_cache_t *ryz_m16_create(
    uint64_t timeline_bytes,
    uint32_t max_slabs,
    uint32_t prefetch_ahead,
    int media_fd,
    int render_cache_fd,
    uint64_t cache_quota_bytes
) {
    if (timeline_bytes == 0 || (timeline_bytes % RYZ_M16_SLAB_SIZE) != 0 || max_slabs == 0) {
        return NULL;
    }
    ryz_m16_cache_t *c = (ryz_m16_cache_t *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->timeline_bytes = timeline_bytes;
    c->max_slabs_total = timeline_bytes / RYZ_M16_SLAB_SIZE;
    c->max_resident = max_slabs;
    c->prefetch_ahead = prefetch_ahead;
    c->media_fd = media_fd;
    c->render_fd = render_cache_fd;
    c->cache_quota = cache_quota_bytes;
    return c;
}

void ryz_m16_destroy(ryz_m16_cache_t *c) {
    if (!c) return;
    for (uint32_t i = 0; i < HASH_BUCKETS; i++) {
        slab_node_t *s = c->buckets[i];
        while (s) {
            slab_node_t *nx = s->hnext;
            free(s->data);
            free(s);
            s = nx;
        }
        cache_meta_t *m = c->meta[i];
        while (m) {
            cache_meta_t *nx = m->next;
            free(m);
            m = nx;
        }
    }
    free(c);
}

ryz_m16_status_t ryz_m16_read_slab(ryz_m16_cache_t *c, uint64_t offset, uint8_t out[RYZ_M16_SLAB_SIZE]) {
    if (!c || !out || (offset % RYZ_M16_SLAB_SIZE) != 0) return RYZ_M16_ERR_ARG;
    uint64_t idx = offset / RYZ_M16_SLAB_SIZE;
    if (idx >= c->max_slabs_total) return RYZ_M16_ERR_OOB;

    slab_node_t *s = NULL;
    ryz_m16_status_t st = load_slab(c, idx, &s, 0);
    if (st != RYZ_M16_OK) return st;
    memcpy(out, s->data, RYZ_M16_SLAB_SIZE);

    /* Predictive sequential prefetch when playing forward */
    if (c->has_last && idx == c->last_idx + 1ULL && c->prefetch_ahead > 0) {
        for (uint32_t p = 1; p <= c->prefetch_ahead; p++) {
            uint64_t next_idx = idx + p;
            if (next_idx < c->max_slabs_total && !find_slab(c, next_idx)) {
                slab_node_t *pf = NULL;
                (void)load_slab(c, next_idx, &pf, 1);
            }
        }
    }
    c->last_idx = idx;
    c->has_last = 1;
    return RYZ_M16_OK;
}

ryz_m16_status_t ryz_m16_write_render_slab(ryz_m16_cache_t *c, uint64_t offset, const uint8_t data[RYZ_M16_SLAB_SIZE]) {
    if (!c || !data || c->render_fd < 0 || (offset % RYZ_M16_SLAB_SIZE) != 0) return RYZ_M16_ERR_ARG;
    uint64_t idx = offset / RYZ_M16_SLAB_SIZE;
    if (idx >= c->max_slabs_total) return RYZ_M16_ERR_OOB;

    uint64_t rec_sz = 4ULL + (uint64_t)RYZ_M16_SLAB_SIZE;
    if (c->cache_quota > 0 && c->cache_cursor + rec_sz > c->cache_quota) {
        return RYZ_M16_ERR_QUOTA;
    }
    uint32_t magic = REC_MAGIC;
    uint64_t foff = c->cache_cursor;
    if (pwrite_full(c->render_fd, (off_t)foff, &magic, 4) != 0 ||
        pwrite_full(c->render_fd, (off_t)(foff + 4ULL), data, RYZ_M16_SLAB_SIZE) != 0) {
        return RYZ_M16_ERR_IO;
    }
    c->cache_cursor += rec_sz;

    cache_meta_t *m = find_meta(c, idx);
    if (!m) {
        m = (cache_meta_t *)malloc(sizeof(*m));
        if (!m) return RYZ_M16_ERR_OOM;
        uint32_t b = hidx(idx);
        m->index = idx;
        m->next = c->meta[b];
        c->meta[b] = m;
        c->stats.live_cached_meta++;
    }
    m->file_off = foff;
    m->checksum = fnv1a_64(data, RYZ_M16_SLAB_SIZE);
    c->stats.cache_writes++;

    /* Invalidate any stale resident copy */
    slab_node_t *ex = find_slab(c, idx);
    if (ex) {
        memcpy(ex->data, data, RYZ_M16_SLAB_SIZE);
    }
    return RYZ_M16_OK;
}

ryz_m16_stats_t ryz_m16_get_stats(const ryz_m16_cache_t *c) {
    ryz_m16_stats_t z;
    memset(&z, 0, sizeof(z));
    return c ? c->stats : z;
}
