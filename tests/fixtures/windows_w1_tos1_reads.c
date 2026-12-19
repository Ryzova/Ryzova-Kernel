/* SPDX-License-Identifier: GPL-3.0-only */
/* Test-only linker wrapper for the console probe. No file provider is attached. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

ssize_t __real_read(int,void *,size_t);
static size_t total;

static void report(void) {
    fprintf(stderr,"input_bytes=%zu\n",total);
}

ssize_t __wrap_read(int fd,void *p,size_t n) {
    static int first=1;
    const char *mode=getenv("TOS1_W1_READ");
    ssize_t got;
    if(!mode)return __real_read(fd,p,n);
    if(first){
        first=0;
        if(atexit(report))abort();
        if(*mode!='c'){
            errno=EINTR;
            return -1;
        }
    }
    if(*mode=='e'){
        if(total>=512)return 0;
        if(n>512-total)n=512-total;
    }
    if(*mode!='c' && n>64)n=64;
    got=__real_read(fd,p,n);
    if(got>0)total+=(size_t)got;
    return got;
}
