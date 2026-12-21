/* SPDX-License-Identifier: GPL-3.0-only */
/* Host-only measurement. No load, allocation of the guest arena or execution.
 * The image descriptor is inherited from the verifier. stdin supplies only
 * bounded, whitespace-free pairs from the separate import inventory. */
#include "api.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

static int measure(int fd, int mode)
{
    CwInput input;
    CwPlan plan;
    int status;
    const char *reason;
    off_t position;

    if(lseek(fd, 0, SEEK_SET)!=0)
        return 0;
    status = cw_read_image(fd, mode, &input);
    position = lseek(fd, 0, SEEK_CUR);
    if(position<0 || status<0 || status==CW_MEMORY)
        return 0;
    if(status)
        reason = input.error;
    else {
        status = cw_plan_input(&input, 0, &plan, 0);
        reason = cw_status_name(status);
    }
    printf("%d %lld %s %s\n", status, (long long)position,
           input.error ? "input" : "plan", reason);
    free(input.bytes);
    return 1;
}

int main(int argc, char **argv)
{
    char module[256], name[256];
    int fd, id, n;

    if(argc!=2 || sscanf(argv[1], "%d", &fd)!=1 || fd<3)
        return 64;
    printf("%u %u %u %u %u\n", CW_MAX_FILE, CW_MAX_MEMORY, CW_STACK,
           CW_MAX_IMPORTS, CW_MAX_SECTIONS);
    if(!measure(fd, CW_INPUT_LEGACY) || !measure(fd, CW_INPUT_PREFIX) ||
       !measure(fd, CW_INPUT_SECTIONS))
        return 1;
    while((n=scanf("%255s %255s", module, name))==2){
        id = cw_api_id(name);
        if(!cw_api_module_id(module))
            puts("unknown_module");
        else if(id<0 || !cw_api_module_matches((unsigned)id, module))
            puts("missing_export");
        else
            puts("registry_match");
    }
    return n!=EOF || ferror(stdin) || ferror(stdout);
}
