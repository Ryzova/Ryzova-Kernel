/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * ryzgrant.h — Kernel-level #Z/grant per-process capability model for Ryzova.
 *
 * Designed to pair with sys/src/9/port/devryzova.c (#Z identity device):
 *   - Default-deny: a fresh Compact launcher starts with mask = 0.
 *   - Monotonic attenuation: derive/narrow may only DROP capability bits.
 *   - Generation-bound revocation: revoking a parent invalidates derived views.
 *   - Read/write control grammar for #Z/grant:
 *       "grant fs_read fs_write display"
 *       "narrow fs_read"
 *       "revoke"
 */
#ifndef RYZGRANT_H
#define RYZGRANT_H

#include <stdint.h>
#include <stddef.h>

#define RYZ_CAP_NONE         0u
#define RYZ_CAP_FS_READ      (1u << 0)
#define RYZ_CAP_FS_WRITE     (1u << 1)
#define RYZ_CAP_NET_OUT      (1u << 2)
#define RYZ_CAP_DISPLAY      (1u << 3)
#define RYZ_CAP_EXEC_COMPACT (1u << 4)
#define RYZ_CAP_CLUSTER      (1u << 5)
#define RYZ_CAP_ALL_KNOWN    0x3fu

typedef struct ryz_grant_entry {
    uint64_t id;
    uint64_t parent_id;      /* 0 for root policy */
    uint32_t mask;
    uint32_t generation;
    uint8_t  revoked;
    uint8_t  in_use;
} ryz_grant_entry_t;

#define RYZ_GRANT_MAX_ENTRIES 64u

typedef struct {
    ryz_grant_entry_t entries[RYZ_GRANT_MAX_ENTRIES];
    uint64_t next_id;
} ryz_grant_table_t;

void ryz_grant_init(ryz_grant_table_t *tbl);

/* Admin/root creation (only from trusted launcher namespace). */
int ryz_grant_create_root(ryz_grant_table_t *tbl, uint32_t initial_mask, uint64_t *id_out);

/* Child derivation: fails with -1 if requested_mask tries to escalate beyond parent. */
int ryz_grant_derive(ryz_grant_table_t *tbl, uint64_t parent_id, uint32_t requested_mask, uint64_t *id_out);

/* In-place narrowing: fails if new_mask has bits not in current mask. */
int ryz_grant_narrow(ryz_grant_table_t *tbl, uint64_t id, uint32_t new_mask);

/* Recursive revocation of id and all derived descendants. */
int ryz_grant_revoke(ryz_grant_table_t *tbl, uint64_t id);

/* Returns 1 iff entry exists, neither it nor any ancestor is revoked, and all required bits are held. */
int ryz_grant_check(const ryz_grant_table_t *tbl, uint64_t id, uint32_t required_bits);

/* Parse/apply #Z/grant control line (e.g. "narrow fs_read display" or "revoke"). */
int ryz_grant_ctl(ryz_grant_table_t *tbl, uint64_t id, const char *line);

/* Format current effective mask into Plan 9-style text for reading #Z/grant. */
int ryz_grant_format(const ryz_grant_table_t *tbl, uint64_t id, char *buf, size_t buf_len);

#endif
