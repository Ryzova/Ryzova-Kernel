/* SPDX-License-Identifier: GPL-3.0-only */
/* Linux unit-test transport only. Preserve the real kernel pipes. */
#include <errno.h>
#include <unistd.h>

ssize_t __real_read(int,void *,size_t);
ssize_t __real_write(int,const void *,size_t);

ssize_t __wrap_read(int fd,void *dst,size_t bytes) {
    static unsigned calls;
    if(fd==0) {
        if(calls++%4==0){errno=EINTR;return -1;}
        if(bytes>43)bytes=43;
    }
    return __real_read(fd,dst,bytes);
}

ssize_t __wrap_write(int fd,const void *src,size_t bytes) {
    static unsigned calls;
    if(fd==1) {
        if(calls++%3==0){errno=EINTR;return -1;}
        if(bytes>7)bytes=7;
    }
    return __real_write(fd,src,bytes);
}
