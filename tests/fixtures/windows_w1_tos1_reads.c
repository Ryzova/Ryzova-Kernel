/* SPDX-License-Identifier: GPL-3.0-only */
/* Count and fault only the loader's reads, independent of libc fortification. */
#include "../../ryzova/compat/windows/api.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

static size_t total;

static void report(void) {
    fprintf(stderr,"input_bytes=%zu\n",total);
}

static ssize_t observed_read(int fd,void *p,size_t n) {
    static int first=1;
    const char *mode=getenv("TOS1_W1_READ");
    ssize_t got;
    if(!mode)return read(fd,p,n);
    if(first){
        first=0;
        if(atexit(report))abort();
        if(*mode!='c' && *mode!='t'){
            errno=EINTR;
            return -1;
        }
    }
    if(*mode=='e'){
        if(total>=512)return 0;
        if(n>512-total)n=512-total;
    }
    if(*mode=='t')fprintf(stderr,"offset=%ld bytes=%zu\n",(long)lseek(fd,0,SEEK_CUR),n);
    else if(*mode!='c' && n>64)n=64;
    got=read(fd,p,n);
    if(got>0)total+=(size_t)got;
    return got;
}

static off_t observed_seek(int fd,off_t offset,int whence) {
    const char *mode=getenv("TOS1_W1_READ");
    if(mode && !strcmp(mode,"seek-error")){errno=EIO;return -1;}
    return lseek(fd,offset,whence);
}

/* A linker wrapper for read misses calls compiled to __read_chk. */
#define read observed_read
#define lseek observed_seek
#include "../../ryzova/compat/windows/loader.c"
#undef lseek
#undef read
