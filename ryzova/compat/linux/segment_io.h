/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_SEGMENT_IO_H
#define RYZ_SEGMENT_IO_H
/* Both harnesses use a single open descriptor from first page through last
 * segment. File lengths originate in signed 64-bit stat fields. */
static int
read_segment(void *context,uint64_t offset,unsigned char *dst,size_t count)
{
    int fd=*(int *)context;
    while(count){
        size_t step=count>65536U?65536U:count;
        long n=pread(fd,dst,step,offset);
        if(n<=0)return 0;
        dst+=n;
        offset+=(uint64_t)n;
        count-=(size_t)n;
    }
    return 1;
}
#endif
