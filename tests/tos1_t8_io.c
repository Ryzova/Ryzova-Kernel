/* SPDX-License-Identifier: GPL-3.0-only */
/* Force short writes and a name change during a failed write. Test only. */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <unistd.h>

static int replace_on_write;

static ssize_t
test_write(int fd,const void *buf,size_t size);

#define main helper_main
#define write test_write
#include "../sys/src/cmd/ryzwork/ryzwork.c"
#undef write
#undef main

static ssize_t
test_write(int fd,const void *buf,size_t size)
{
    int other;

    if(!replace_on_write)return write(fd,buf,size>1 ? 1 : size);
    if(rename("./new","./moved")<0)exit(2);
    other=open("./new",O_CREAT|O_EXCL|O_WRONLY,0600);
    if(other<0 || write(other,"kept",4)!=4 || close(other)<0)exit(2);
    return -1;
}

int
main(void)
{
    char *first[]={"ryzwork","file","new","./short","several writes",NULL};
    char *second[]={"ryzwork","file","new","./new","failed",NULL};

    if(helper_main(5,first)!=0)return 2;
    replace_on_write=1;
    return helper_main(5,second)!=1;
}
