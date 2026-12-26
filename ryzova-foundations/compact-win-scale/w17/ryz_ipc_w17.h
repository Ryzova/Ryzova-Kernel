/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_IPC_W17_H
#define RYZ_IPC_W17_H

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <pthread.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_W17_MAX_HANDLES   64U
#define RYZ_W17_WAIT_OBJECT_0 0U
#define RYZ_W17_WAIT_TIMEOUT  258U
#define RYZ_W17_WAIT_FAILED   0xFFFFFFFFU

/* Handle access rights (default-deny, monotonically attenuable) */
#define RYZ_W17_RIGHT_READ   (1U << 0)
#define RYZ_W17_RIGHT_WRITE  (1U << 1)
#define RYZ_W17_RIGHT_WAIT   (1U << 2)
#define RYZ_W17_RIGHT_MAP_RO (1U << 3)
#define RYZ_W17_RIGHT_MAP_RW (1U << 4)

typedef enum ryz_w17_hkind {
    RYZ_W17_HKIND_NONE = 0,
    RYZ_W17_HKIND_PIPE_R = 1,
    RYZ_W17_HKIND_PIPE_W = 2,
    RYZ_W17_HKIND_EVENT = 3,
    RYZ_W17_HKIND_SHM = 4
} ryz_w17_hkind_t;

typedef struct ryz_w17_handle {
    uint32_t        id;
    uint32_t        owner_pid;
    uint32_t        rights;
    ryz_w17_hkind_t kind;
    int             fd;
    void           *shm_ptr;
    size_t          shm_size;
    void           *ev_ptr;
    uint8_t         in_use;
} ryz_w17_handle_t;

typedef struct ryz_w17_table {
    uint32_t         owner_pid;
    uint32_t         next_id;
    ryz_w17_handle_t slots[RYZ_W17_MAX_HANDLES];
} ryz_w17_table_t;

typedef struct ryz_w17_event {
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    uint8_t         manual_reset;
    uint8_t         signaled;
} ryz_w17_event_t;

typedef struct ryz_w17_cs {
    pthread_mutex_t mu;
} ryz_w17_cs_t;

void ryz_w17_table_init(ryz_w17_table_t *t, uint32_t owner_pid);
void ryz_w17_table_destroy(ryz_w17_table_t *t);

/* Pipes */
int     ryz_w17_create_pipe(ryz_w17_table_t *t, uint32_t *h_read, uint32_t *h_write);
ssize_t ryz_w17_write_pipe(ryz_w17_table_t *t, uint32_t h, const void *buf, size_t len);
ssize_t ryz_w17_read_pipe(ryz_w17_table_t *t, uint32_t h, void *buf, size_t len);

/* Shared Memory (CreateFileMappingW / MapViewOfFile model) */
int   ryz_w17_create_shm(ryz_w17_table_t *t, size_t size, uint32_t rights, uint32_t *h_out);
void *ryz_w17_map_shm(ryz_w17_table_t *t, uint32_t h, uint32_t requested_right);

/* Handle duplication with monotonic right attenuation */
int ryz_w17_dup_handle(
    ryz_w17_table_t *src,
    uint32_t src_h,
    ryz_w17_table_t *dst,
    uint32_t attenuated_rights,
    uint32_t *dst_h
);

int ryz_w17_close_handle(ryz_w17_table_t *t, uint32_t h);

/* Win32-style Event & CRITICAL_SECTION */
int      ryz_w17_create_event(ryz_w17_table_t *t, uint8_t manual_reset, uint8_t init_state, uint32_t *h_out);
int      ryz_w17_set_event(ryz_w17_table_t *t, uint32_t h);
int      ryz_w17_reset_event(ryz_w17_table_t *t, uint32_t h);
uint32_t ryz_w17_wait_event(ryz_w17_table_t *t, uint32_t h, uint32_t timeout_ms);

void ryz_w17_cs_init(ryz_w17_cs_t *cs);
void ryz_w17_cs_lock(ryz_w17_cs_t *cs);
void ryz_w17_cs_unlock(ryz_w17_cs_t *cs);
void ryz_w17_cs_destroy(ryz_w17_cs_t *cs);

/* Deterministic helper for IPC payload verification */
uint64_t ryz_w17_fnv1a(const void *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_IPC_W17_H */
