/* SPDX-License-Identifier: GPL-3.0-only */
#include "ryzgrant.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    ryz_grant_table_t tbl;
    ryz_grant_init(&tbl);

    /* 1. Default-deny unknown handle */
    assert(ryz_grant_check(&tbl, 999, RYZ_CAP_FS_READ) == 0);

    /* 2. Root created with bounded mask */
    uint64_t root = 0;
    assert(ryz_grant_create_root(&tbl, RYZ_CAP_FS_READ | RYZ_CAP_FS_WRITE | RYZ_CAP_DISPLAY | RYZ_CAP_EXEC_COMPACT, &root) == 0);
    assert(ryz_grant_check(&tbl, root, RYZ_CAP_FS_READ | RYZ_CAP_DISPLAY) == 1);
    assert(ryz_grant_check(&tbl, root, RYZ_CAP_NET_OUT) == 0);

    /* 3. Escalation on derive MUST fail */
    uint64_t child = 0;
    assert(ryz_grant_derive(&tbl, root, RYZ_CAP_FS_READ | RYZ_CAP_NET_OUT, &child) == -1);

    /* 4. Valid attenuation derives child -> grandchild */
    assert(ryz_grant_derive(&tbl, root, RYZ_CAP_FS_READ | RYZ_CAP_DISPLAY, &child) == 0);
    uint64_t grand = 0;
    assert(ryz_grant_derive(&tbl, child, RYZ_CAP_FS_READ | RYZ_CAP_DISPLAY, &grand) == 0);

    /* 5. #Z/grant control line narrowing + escalation rejection + malformed rejection */
    assert(ryz_grant_ctl(&tbl, child, "narrow fs_read") == 0);
    assert(ryz_grant_check(&tbl, child, RYZ_CAP_FS_READ) == 1);
    assert(ryz_grant_check(&tbl, child, RYZ_CAP_DISPLAY) == 0);
    assert(ryz_grant_ctl(&tbl, child, "narrow fs_read net_out") == -1);
    assert(ryz_grant_ctl(&tbl, child, "grant_all") == -1);
    assert(ryz_grant_ctl(&tbl, child, "revoke extra_junk") == -1);

    /* 6. Format check */
    char fmt[128];
    assert(ryz_grant_format(&tbl, child, fmt, sizeof(fmt)) == 0);
    assert(strcmp(fmt, "id=2 gen=2 state=active caps=fs_read") == 0);

    /* 7. Recursive revocation invalidates parent, child, and grandchild */
    assert(ryz_grant_revoke(&tbl, child) == 0);
    assert(ryz_grant_check(&tbl, child, RYZ_CAP_FS_READ) == 0);
    assert(ryz_grant_check(&tbl, grand, RYZ_CAP_FS_READ) == 0);
    assert(ryz_grant_check(&tbl, root, RYZ_CAP_FS_READ) == 1); /* root untouched */

    /* 8. Unknown capability bits rejected */
    uint64_t bad = 0;
    assert(ryz_grant_create_root(&tbl, 0x8000u, &bad) == -1);

    printf("{\"status\":\"PASS\",\"tests_passed\":8,\"formatted_sample\":\"%s\",\"recursive_revocation\":true,\"escalation_blocked\":true}\n", fmt);
    return 0;
}
