/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_macho_m15.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../../sys/src/cmd/ryzwork/k10mach.h"

static int m15_read(void *context, K10Word off, unsigned char *p, unsigned n) {
    while (n) {
        ssize_t got = pread(*(int *)context, p, n, (off_t)off);
        if (got <= 0) return 0;
        n -= (unsigned)got;
        off += got;
        p += got;
    }
    return 1;
}

ryz_m15_status_t ryz_m15_inspect_fd(int fd, uint64_t size, ryz_m15_report_t *out) {
    K10Input in = {&fd, m15_read, size, 0};
    if (fd < 0 || !out) return RYZ_M15_ERR_IO;
    return k10mach(&in, out);
}

static int dfs_cycle(const uint8_t *adj, uint32_t n, uint32_t u, uint8_t *color) {
    color[u] = 1; /* visiting */
    for (uint32_t v = 0; v < n; v++) {
        if (adj[u * n + v]) {
            if (color[v] == 1) return 1;
            if (color[v] == 0 && dfs_cycle(adj, n, v, color)) return 1;
        }
    }
    color[u] = 2; /* done */
    return 0;
}

ryz_m15_status_t ryz_m15_check_dag_acyclic(const uint8_t *adj, uint32_t n) {
    if (!adj || n == 0 || n > RYZ_M15_MAX_DYLIBS) return RYZ_M15_ERR_LIMIT;
    uint8_t *color = (uint8_t *)calloc(n, 1);
    if (!color) return RYZ_M15_ERR_IO;
    for (uint32_t i = 0; i < n; i++) {
        if (color[i] == 0 && dfs_cycle(adj, n, i, color)) {
            free(color);
            return RYZ_M15_ERR_CYCLE;
        }
    }
    free(color);
    return RYZ_M15_OK;
}
