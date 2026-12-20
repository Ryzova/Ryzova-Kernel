/* SPDX-License-Identifier: GPL-3.0-only */
/* Run unmodified on the reference Mac, the hosted runner and Ryzova. */
#include <sys/types.h>
#include <sys/event.h>
#include <sys/time.h>
#include <unistd.h>

static unsigned char payload[8];
static unsigned char *volatile bytes = payload;
static const struct timespec poll_now = {0, 0}, limit = {1, 0};

int
main(void)
{
    struct kevent change, event;
    int pair[2], queue = kqueue();
    if(queue<0 || pipe(pair))
        return 11;
    EV_SET(&change, pair[0], EVFILT_READ, EV_ADD|EV_ONESHOT, 0, 0, bytes);
    if(kevent(queue, &change, 1, &event, 1, &poll_now)!=0)
        return 12;
    EV_SET(&change, pair[1], EVFILT_WRITE, EV_ADD|EV_ONESHOT, 0, 0, bytes);
    if(kevent(queue, &change, 1, &event, 1, &poll_now)!=1 ||
       event.filter!=EVFILT_WRITE || event.udata!=bytes || (event.flags&EV_ERROR))
        return 13;
    if(read(0, bytes, sizeof payload)!=sizeof payload ||
       write(pair[1], bytes, sizeof payload)!=sizeof payload)
        return 14;
    if(kevent(queue, 0, 0, &event, 1, &poll_now)!=1 ||
       event.filter!=EVFILT_READ || event.data!=sizeof payload || event.udata!=bytes)
        return 15;
    if(kevent(queue, 0, 0, &event, 1, &poll_now)!=0 ||
       read(pair[0], bytes, sizeof payload)!=sizeof payload)
        return 16;
    EV_SET(&change, 81, EVFILT_USER, EV_ADD|EV_CLEAR, 0, 0, bytes);
    if(kevent(queue, &change, 1, 0, 0, 0))
        return 17;
    EV_SET(&change, 81, EVFILT_USER, 0, NOTE_TRIGGER|NOTE_FFCOPY|7, 42, bytes);
    if(kevent(queue, &change, 1, &event, 1, &poll_now)!=1 ||
       event.filter!=EVFILT_USER || event.fflags!=7 || event.data!=42 ||
       event.udata!=bytes || kevent(queue, 0, 0, &event, 1, &poll_now)!=0)
        return 18;
    EV_SET(&change, 82, EVFILT_TIMER, EV_ADD|EV_ONESHOT, 0, 5, bytes);
    if(kevent(queue, &change, 1, &event, 1, &limit)!=1 ||
       event.filter!=EVFILT_TIMER || event.ident!=82 || event.data<1 ||
       (event.flags&EV_ERROR) || event.udata!=bytes)
        return 19;
    if(kevent(queue, 0, 0, &event, 1, &poll_now)!=0 ||
       close(pair[1]) || close(pair[0]) || close(queue))
        return 20;
    return write(1, bytes, sizeof payload)==sizeof payload ? 0 : 21;
}
