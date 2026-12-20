/* SPDX-License-Identifier: GPL-3.0-only */
/* Build on macOS for each reference CPU. Run the very same bytes in M8. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

static unsigned char payload[8];
static unsigned char *volatile data = payload;

int
main(void)
{
    int pair[2], alias, writer, flags;
    struct pollfd item;
    struct timeval now = {0, 0};
    fd_set readers;
    unsigned int mask;

    if(pipe(pair) || pair[0]<0 || pair[0]>=16)
        return 11;
    alias = dup(pair[0]);
    if(alias<0 || alias>=16 || close(pair[0]))
        return 12;
    flags = fcntl(alias, F_GETFL);
    if(flags<0 || fcntl(alias, F_SETFL, flags|O_NONBLOCK))
        return 13;
    if(read(alias, data, 1)!=-1 || errno!=EAGAIN)
        return 14;
    item.fd = alias;
    item.events = POLLIN;
    item.revents = 0;
    if(poll(&item, 1, 0)!=0)
        return 15;
    writer = dup(pair[1]);
    if(writer<0 || close(pair[1]) || read(0, data, sizeof payload)!=sizeof payload)
        return 16;
    if(write(writer, data, sizeof payload)!=sizeof payload)
        return 17;
    memset(data, 0, sizeof payload);
    if(poll(&item, 1, 0)!=1 || !(item.revents&POLLIN))
        return 18;
    /* The first 16 slots are in the low word of a Darwin fd_set. */
    memset(&readers, 0, sizeof readers);
    mask = 1U<<alias;
    memcpy(&readers, &mask, sizeof mask);
    if(select(alias+1, &readers, 0, 0, &now)!=1)
        return 19;
    memcpy(&mask, &readers, sizeof mask);
    if(mask!=(1U<<alias))
        return 23;
    if(close(writer) || read(alias, data, sizeof payload)!=sizeof payload)
        return 20;
    if(read(alias, data, 1)!=0 || close(alias))
        return 21;
    if(write(1, data, sizeof payload)!=sizeof payload)
        return 22;
    return 0;
}
