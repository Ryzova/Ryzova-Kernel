/* SPDX-License-Identifier: GPL-3.0-only */
/* One unmodified Darwin CLI for macOS, the hosted interpreter and Ryzova. */
#include <dispatch/dispatch.h>
#include <unistd.h>

static int pair[2];
static unsigned char payload[8], received[8];
static unsigned char *volatile bytes = payload;
static dispatch_source_t reader;
static dispatch_semaphore_t done;
static int status;

static void
send_bytes(void *context)
{
    if(write(pair[1], context, sizeof payload)!=sizeof payload)
        status = 11;
}

static void
receive(void *context)
{
    if(context!=bytes || dispatch_source_get_data(reader)<sizeof received ||
       read(pair[0], received, sizeof received)!=sizeof received)
        status = 12;
    dispatch_source_cancel(reader);
}

static void
cancelled(void *context)
{
    if(context!=bytes || !dispatch_source_testcancel(reader))
        status = 13;
    dispatch_semaphore_signal(done);
}

static void
finish(void *context)
{
    if(write(1, context, sizeof received)!=sizeof received)
        status = 14;
    dispatch_semaphore_signal(done);
}

static int
wait_done(void)
{
    return dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 1000000000LL))!=0;
}

int
main(void)
{
    dispatch_queue_t queue = dispatch_queue_create("ryzova.m9", DISPATCH_QUEUE_SERIAL);
    done = dispatch_semaphore_create(0);
    if(!queue || !done || pipe(pair) || read(0, bytes, sizeof payload)!=sizeof payload)
        return 15;
    reader = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, pair[0], 0, queue);
    if(!reader)
        return 16;
    dispatch_set_context(reader, bytes);
    dispatch_source_set_event_handler_f(reader, receive);
    dispatch_source_set_cancel_handler_f(reader, cancelled);
    dispatch_resume(reader);
    dispatch_async_f(queue, bytes, send_bytes);
    if(wait_done() || status)
        return 17;
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 5000000), queue, received, finish);
    if(wait_done() || close(pair[1]) || close(pair[0]))
        return 18;
    dispatch_release(reader);
    dispatch_release(done);
    dispatch_release(queue);
    return status;
}
