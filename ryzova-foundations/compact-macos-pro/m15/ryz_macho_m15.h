/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_MACHO_M15_H
#define RYZ_MACHO_M15_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "../../../sys/src/cmd/ryzwork/k10types.h"

/* Streaming Mach-O64 parser over POSIX fd */
ryz_m15_status_t ryz_m15_inspect_fd(int fd, uint64_t file_size, ryz_m15_report_t *out);

/* Simple adjacency DAG cycle detector (returns RYZ_M15_ERR_CYCLE if cyclic).
 * adj[u * n + v] == 1 means dylib u depends on dylib v. */
ryz_m15_status_t ryz_m15_check_dag_acyclic(const uint8_t *adj, uint32_t n);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_MACHO_M15_H */
