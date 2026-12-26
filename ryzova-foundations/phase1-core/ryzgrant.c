/* SPDX-License-Identifier: GPL-3.0-only */
#include "ryzgrant.h"
#include <stdio.h>
#include <string.h>

static ryz_grant_entry_t *find_mut(ryz_grant_table_t *tbl, uint64_t id) {
    if (id == 0) return NULL;
    for (size_t i = 0; i < RYZ_GRANT_MAX_ENTRIES; i++) {
        if (tbl->entries[i].in_use && tbl->entries[i].id == id) {
            return &tbl->entries[i];
        }
    }
    return NULL;
}

static const ryz_grant_entry_t *find_const(const ryz_grant_table_t *tbl, uint64_t id) {
    if (id == 0) return NULL;
    for (size_t i = 0; i < RYZ_GRANT_MAX_ENTRIES; i++) {
        if (tbl->entries[i].in_use && tbl->entries[i].id == id) {
            return &tbl->entries[i];
        }
    }
    return NULL;
}

static ryz_grant_entry_t *alloc_slot(ryz_grant_table_t *tbl) {
    for (size_t i = 0; i < RYZ_GRANT_MAX_ENTRIES; i++) {
        if (!tbl->entries[i].in_use) {
            return &tbl->entries[i];
        }
    }
    return NULL;
}

static int ancestor_revoked(const ryz_grant_table_t *tbl, const ryz_grant_entry_t *e) {
    uint32_t guard = 0;
    const ryz_grant_entry_t *cur = e;
    while (cur && guard++ < RYZ_GRANT_MAX_ENTRIES) {
        if (cur->revoked) return 1;
        if (cur->parent_id == 0) return 0;
        cur = find_const(tbl, cur->parent_id);
        if (!cur) return 1; /* dangling parent fails closed */
    }
    return 1; /* cycle fails closed */
}

void ryz_grant_init(ryz_grant_table_t *tbl) {
    memset(tbl, 0, sizeof(*tbl));
    tbl->next_id = 1;
}

int ryz_grant_create_root(ryz_grant_table_t *tbl, uint32_t initial_mask, uint64_t *id_out) {
    if (!tbl || !id_out) return -1;
    if ((initial_mask & ~RYZ_CAP_ALL_KNOWN) != 0) return -1;
    ryz_grant_entry_t *slot = alloc_slot(tbl);
    if (!slot) return -1;
    slot->id = tbl->next_id++;
    slot->parent_id = 0;
    slot->mask = initial_mask;
    slot->generation = 1;
    slot->revoked = 0;
    slot->in_use = 1;
    *id_out = slot->id;
    return 0;
}

int ryz_grant_derive(ryz_grant_table_t *tbl, uint64_t parent_id, uint32_t requested_mask, uint64_t *id_out) {
    if (!tbl || !id_out) return -1;
    if ((requested_mask & ~RYZ_CAP_ALL_KNOWN) != 0) return -1;
    const ryz_grant_entry_t *parent = find_const(tbl, parent_id);
    if (!parent || ancestor_revoked(tbl, parent)) return -1;
    if ((requested_mask & ~parent->mask) != 0) return -1; /* escalation denied */

    ryz_grant_entry_t *slot = alloc_slot(tbl);
    if (!slot) return -1;
    slot->id = tbl->next_id++;
    slot->parent_id = parent->id;
    slot->mask = requested_mask;
    slot->generation = 1;
    slot->revoked = 0;
    slot->in_use = 1;
    *id_out = slot->id;
    return 0;
}

int ryz_grant_narrow(ryz_grant_table_t *tbl, uint64_t id, uint32_t new_mask) {
    if (!tbl) return -1;
    if ((new_mask & ~RYZ_CAP_ALL_KNOWN) != 0) return -1;
    ryz_grant_entry_t *e = find_mut(tbl, id);
    if (!e || ancestor_revoked(tbl, e)) return -1;
    if ((new_mask & ~e->mask) != 0) return -1; /* cannot widen */
    e->mask = new_mask;
    e->generation++;
    return 0;
}

static void revoke_descendants(ryz_grant_table_t *tbl, uint64_t root_id) {
    for (size_t i = 0; i < RYZ_GRANT_MAX_ENTRIES; i++) {
        ryz_grant_entry_t *cand = &tbl->entries[i];
        if (cand->in_use && !cand->revoked && cand->parent_id == root_id) {
            cand->revoked = 1;
            cand->mask = 0;
            cand->generation++;
            revoke_descendants(tbl, cand->id);
        }
    }
}

int ryz_grant_revoke(ryz_grant_table_t *tbl, uint64_t id) {
    if (!tbl) return -1;
    ryz_grant_entry_t *e = find_mut(tbl, id);
    if (!e) return -1;
    e->revoked = 1;
    e->mask = 0;
    e->generation++;
    revoke_descendants(tbl, id);
    return 0;
}

int ryz_grant_check(const ryz_grant_table_t *tbl, uint64_t id, uint32_t required_bits) {
    if (!tbl) return 0;
    if ((required_bits & ~RYZ_CAP_ALL_KNOWN) != 0) return 0;
    const ryz_grant_entry_t *e = find_const(tbl, id);
    if (!e || ancestor_revoked(tbl, e)) return 0;
    return (e->mask & required_bits) == required_bits;
}

static int parse_cap_token(const char *tok, uint32_t *bit_out) {
    if (strcmp(tok, "fs_read") == 0) { *bit_out = RYZ_CAP_FS_READ; return 1; }
    if (strcmp(tok, "fs_write") == 0) { *bit_out = RYZ_CAP_FS_WRITE; return 1; }
    if (strcmp(tok, "net_out") == 0) { *bit_out = RYZ_CAP_NET_OUT; return 1; }
    if (strcmp(tok, "display") == 0) { *bit_out = RYZ_CAP_DISPLAY; return 1; }
    if (strcmp(tok, "exec_compact") == 0) { *bit_out = RYZ_CAP_EXEC_COMPACT; return 1; }
    if (strcmp(tok, "cluster") == 0) { *bit_out = RYZ_CAP_CLUSTER; return 1; }
    if (strcmp(tok, "none") == 0) { *bit_out = RYZ_CAP_NONE; return 1; }
    return 0;
}

int ryz_grant_ctl(ryz_grant_table_t *tbl, uint64_t id, const char *line) {
    if (!tbl || !line || strlen(line) >= 128) return -1;
    char buf[128];
    strncpy(buf, line, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char *tok = strtok(buf, " \t\r\n");
    if (!tok) return -1;
    if (strcmp(tok, "revoke") == 0) {
        if (strtok(NULL, " \t\r\n") != NULL) return -1; /* reject trailing garbage */
        return ryz_grant_revoke(tbl, id);
    }
    if (strcmp(tok, "narrow") != 0) {
        return -1; /* unknown verb — fail closed */
    }
    uint32_t mask = 0;
    int saw_any = 0;
    while ((tok = strtok(NULL, " \t\r\n")) != NULL) {
        uint32_t bit = 0;
        if (!parse_cap_token(tok, &bit)) return -1;
        mask |= bit;
        saw_any = 1;
    }
    if (!saw_any) return -1;
    return ryz_grant_narrow(tbl, id, mask);
}

int ryz_grant_format(const ryz_grant_table_t *tbl, uint64_t id, char *buf, size_t buf_len) {
    if (!tbl || !buf || buf_len == 0) return -1;
    const ryz_grant_entry_t *e = find_const(tbl, id);
    if (!e) return -1;
    int revoked = ancestor_revoked(tbl, e);
    int n = snprintf(buf, buf_len, "id=%llu gen=%u state=%s caps=",
                     (unsigned long long)e->id, e->generation, revoked ? "revoked" : "active");
    if (n < 0 || (size_t)n >= buf_len) return -1;
    size_t pos = (size_t)n;
    const struct { uint32_t bit; const char *name; } names[] = {
        { RYZ_CAP_FS_READ, "fs_read" },
        { RYZ_CAP_FS_WRITE, "fs_write" },
        { RYZ_CAP_NET_OUT, "net_out" },
        { RYZ_CAP_DISPLAY, "display" },
        { RYZ_CAP_EXEC_COMPACT, "exec_compact" },
        { RYZ_CAP_CLUSTER, "cluster" },
    };
    int wrote_cap = 0;
    if (!revoked) {
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
            if (e->mask & names[i].bit) {
                int k = snprintf(buf + pos, buf_len - pos, "%s%s", wrote_cap ? "," : "", names[i].name);
                if (k < 0 || (size_t)k >= buf_len - pos) return -1;
                pos += (size_t)k;
                wrote_cap = 1;
            }
        }
    }
    if (!wrote_cap) {
        int k = snprintf(buf + pos, buf_len - pos, "none");
        if (k < 0 || (size_t)k >= buf_len - pos) return -1;
    }
    return 0;
}
