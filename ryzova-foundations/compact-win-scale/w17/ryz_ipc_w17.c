/* SPDX-License-Identifier: GPL-3.0-only */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "ryz_ipc_w17.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static ryz_w17_handle_t *lookup(ryz_w17_table_t *t, uint32_t h) {
    if (!t || h == 0) return NULL;
    for (uint32_t i = 0; i < RYZ_W17_MAX_HANDLES; i++) {
        if (t->slots[i].in_use &&
            t->slots[i].id == h &&
            t->slots[i].owner_pid == t->owner_pid) {
            return &t->slots[i];
        }
    }
    return NULL;
}

static ryz_w17_handle_t *alloc_slot(ryz_w17_table_t *t) {
    for (uint32_t i = 0; i < RYZ_W17_MAX_HANDLES; i++) {
        if (!t->slots[i].in_use) {
            memset(&t->slots[i], 0, sizeof(t->slots[i]));
            t->slots[i].in_use = 1;
            t->slots[i].id = t->next_id++;
            if (t->next_id == 0) t->next_id = 1;
            t->slots[i].owner_pid = t->owner_pid;
            t->slots[i].fd = -1;
            return &t->slots[i];
        }
    }
    return NULL;
}

void ryz_w17_table_init(ryz_w17_table_t *t, uint32_t owner_pid) {
    memset(t, 0, sizeof(*t));
    t->owner_pid = owner_pid;
    t->next_id = 100U;
    for (uint32_t i = 0; i < RYZ_W17_MAX_HANDLES; i++) {
        t->slots[i].fd = -1;
    }
}

void ryz_w17_table_destroy(ryz_w17_table_t *t) {
    if (!t) return;
    for (uint32_t i = 0; i < RYZ_W17_MAX_HANDLES; i++) {
        if (t->slots[i].in_use) {
            ryz_w17_close_handle(t, t->slots[i].id);
        }
    }
}

int ryz_w17_create_pipe(ryz_w17_table_t *t, uint32_t *h_read, uint32_t *h_write) {
    if (!t || !h_read || !h_write) return -1;
    int fds[2] = { -1, -1 };
    if (pipe(fds) != 0) return -1;
    ryz_w17_handle_t *sr = alloc_slot(t);
    ryz_w17_handle_t *sw = alloc_slot(t);
    if (!sr || !sw) {
        if (sr) sr->in_use = 0;
        if (sw) sw->in_use = 0;
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    sr->kind = RYZ_W17_HKIND_PIPE_R;
    sr->fd = fds[0];
    sr->rights = RYZ_W17_RIGHT_READ;

    sw->kind = RYZ_W17_HKIND_PIPE_W;
    sw->fd = fds[1];
    sw->rights = RYZ_W17_RIGHT_WRITE;

    *h_read = sr->id;
    *h_write = sw->id;
    return 0;
}

ssize_t ryz_w17_write_pipe(ryz_w17_table_t *t, uint32_t h, const void *buf, size_t len) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s || s->kind != RYZ_W17_HKIND_PIPE_W || !(s->rights & RYZ_W17_RIGHT_WRITE)) {
        return -1;
    }
    return write(s->fd, buf, len);
}

ssize_t ryz_w17_read_pipe(ryz_w17_table_t *t, uint32_t h, void *buf, size_t len) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s || s->kind != RYZ_W17_HKIND_PIPE_R || !(s->rights & RYZ_W17_RIGHT_READ)) {
        return -1;
    }
    return read(s->fd, buf, len);
}

int ryz_w17_create_shm(ryz_w17_table_t *t, size_t size, uint32_t rights, uint32_t *h_out) {
    if (!t || !h_out || size == 0) return -1;
    void *ptr = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (ptr == MAP_FAILED) return -1;
    ryz_w17_handle_t *s = alloc_slot(t);
    if (!s) {
        munmap(ptr, size);
        return -1;
    }
    s->kind = RYZ_W17_HKIND_SHM;
    s->shm_ptr = ptr;
    s->shm_size = size;
    s->rights = rights;
    *h_out = s->id;
    return 0;
}

void *ryz_w17_map_shm(ryz_w17_table_t *t, uint32_t h, uint32_t requested_right) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s || s->kind != RYZ_W17_HKIND_SHM) return NULL;
    if ((requested_right & s->rights) != requested_right) {
        return NULL; /* Deny privilege escalation (e.g. RW on RO handle) */
    }
    return s->shm_ptr;
}

int ryz_w17_dup_handle(
    ryz_w17_table_t *src,
    uint32_t src_h,
    ryz_w17_table_t *dst,
    uint32_t attenuated_rights,
    uint32_t *dst_h
) {
    ryz_w17_handle_t *s = lookup(src, src_h);
    if (!s || !dst || !dst_h) return -1;
    if ((attenuated_rights & ~s->rights) != 0U) {
        return -1; /* Cannot escalate rights during duplication */
    }
    ryz_w17_handle_t *d = alloc_slot(dst);
    if (!d) return -1;
    d->kind = s->kind;
    d->rights = attenuated_rights;
    if (s->fd >= 0) {
        d->fd = dup(s->fd);
        if (d->fd < 0) {
            d->in_use = 0;
            return -1;
        }
    } else if (s->kind == RYZ_W17_HKIND_SHM) {
        d->shm_ptr = s->shm_ptr;
        d->shm_size = s->shm_size;
    } else if (s->kind == RYZ_W17_HKIND_EVENT) {
        d->ev_ptr = s->ev_ptr;
    }
    *dst_h = d->id;
    return 0;
}

int ryz_w17_close_handle(ryz_w17_table_t *t, uint32_t h) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s) return -1;
    if (s->fd >= 0) close(s->fd);
    if (s->kind == RYZ_W17_HKIND_SHM && s->shm_ptr && s->owner_pid == t->owner_pid) {
        /* Only unmap on close when shm_size > 0 and caller owns primary mapping */
        munmap(s->shm_ptr, s->shm_size);
    }
    if (s->kind == RYZ_W17_HKIND_EVENT && s->ev_ptr) {
        ryz_w17_event_t *ev = (ryz_w17_event_t *)s->ev_ptr;
        pthread_cond_destroy(&ev->cv);
        pthread_mutex_destroy(&ev->mu);
        free(ev);
    }
    memset(s, 0, sizeof(*s));
    s->fd = -1;
    return 0;
}

int ryz_w17_create_event(ryz_w17_table_t *t, uint8_t manual_reset, uint8_t init_state, uint32_t *h_out) {
    if (!t || !h_out) return -1;
    ryz_w17_event_t *ev = (ryz_w17_event_t *)calloc(1, sizeof(*ev));
    if (!ev) return -1;
    pthread_mutex_init(&ev->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&ev->cv, &attr);
    pthread_condattr_destroy(&attr);
    ev->manual_reset = manual_reset;
    ev->signaled = init_state;

    ryz_w17_handle_t *s = alloc_slot(t);
    if (!s) {
        pthread_cond_destroy(&ev->cv);
        pthread_mutex_destroy(&ev->mu);
        free(ev);
        return -1;
    }
    s->kind = RYZ_W17_HKIND_EVENT;
    s->ev_ptr = ev;
    s->rights = RYZ_W17_RIGHT_WAIT | RYZ_W17_RIGHT_WRITE;
    *h_out = s->id;
    return 0;
}

int ryz_w17_set_event(ryz_w17_table_t *t, uint32_t h) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s || s->kind != RYZ_W17_HKIND_EVENT || !(s->rights & RYZ_W17_RIGHT_WRITE)) return -1;
    ryz_w17_event_t *ev = (ryz_w17_event_t *)s->ev_ptr;
    pthread_mutex_lock(&ev->mu);
    ev->signaled = 1;
    if (ev->manual_reset) pthread_cond_broadcast(&ev->cv);
    else pthread_cond_signal(&ev->cv);
    pthread_mutex_unlock(&ev->mu);
    return 0;
}

int ryz_w17_reset_event(ryz_w17_table_t *t, uint32_t h) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s || s->kind != RYZ_W17_HKIND_EVENT || !(s->rights & RYZ_W17_RIGHT_WRITE)) return -1;
    ryz_w17_event_t *ev = (ryz_w17_event_t *)s->ev_ptr;
    pthread_mutex_lock(&ev->mu);
    ev->signaled = 0;
    pthread_mutex_unlock(&ev->mu);
    return 0;
}

uint32_t ryz_w17_wait_event(ryz_w17_table_t *t, uint32_t h, uint32_t timeout_ms) {
    ryz_w17_handle_t *s = lookup(t, h);
    if (!s || s->kind != RYZ_W17_HKIND_EVENT || !(s->rights & RYZ_W17_RIGHT_WAIT)) {
        return RYZ_W17_WAIT_FAILED;
    }
    ryz_w17_event_t *ev = (ryz_w17_event_t *)s->ev_ptr;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_sec += (time_t)(timeout_ms / 1000U);
    ts.tv_nsec += (long)((timeout_ms % 1000U) * 1000000UL);
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }

    pthread_mutex_lock(&ev->mu);
    while (!ev->signaled) {
        int rc = pthread_cond_timedwait(&ev->cv, &ev->mu, &ts);
        if (rc == ETIMEDOUT) {
            pthread_mutex_unlock(&ev->mu);
            return RYZ_W17_WAIT_TIMEOUT;
        }
    }
    if (!ev->manual_reset) ev->signaled = 0;
    pthread_mutex_unlock(&ev->mu);
    return RYZ_W17_WAIT_OBJECT_0;
}

void ryz_w17_cs_init(ryz_w17_cs_t *cs) {
    pthread_mutex_init(&cs->mu, NULL);
}

void ryz_w17_cs_lock(ryz_w17_cs_t *cs) {
    pthread_mutex_lock(&cs->mu);
}

void ryz_w17_cs_unlock(ryz_w17_cs_t *cs) {
    pthread_mutex_unlock(&cs->mu);
}

void ryz_w17_cs_destroy(ryz_w17_cs_t *cs) {
    pthread_mutex_destroy(&cs->mu);
}

uint64_t ryz_w17_fnv1a(const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}
