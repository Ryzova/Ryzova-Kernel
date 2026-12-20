/* SPDX-License-Identifier: GPL-3.0-only */
/* Internal per-launch state. No read occurs until the guest asks for data. */
typedef struct MacStreamReader MacStreamReader;
struct MacStreamReader {
    Mac9Stream *io;
    Mac9Ready ready;
    Mac9Wait waitfn;
    unsigned int pos, end;
    int exhausted;
    unsigned char data[Mac9StreamChunk];
};

static int
stream_refill(MacStreamReader *r)
{
    Mac9Stream *io = r->io;
    unsigned int room = Mac9StreamLimit-io->received;
    unsigned int request = room<Mac9StreamChunk ? room : Mac9StreamChunk;
    long n;

    if(r->pos<r->end)
        return 1;
    if(r->exhausted)
        return 0;
    /* Probe for overflow only on demand, after delivering the last byte. */
    if(!request)
        request = 1;
    n = io->pull(io->context, r->data, request);
    if(n<0 || n>(long)request){
        io->error = "stream read failed";
        return -1;
    }
    if(!n){
        r->exhausted = 1;
        return 0;
    }
    if(!room){
        io->error = "stream input exceeds 1 MiB";
        return -1;
    }
    io->received += n;
    r->pos = 0;
    r->end = n;
    return 1;
}

/* Copy through newline for fgets, or fill the entire fread request unless
 * EOF intervenes. Preserve the rest of each short read for the next call. */
static int
stream_take(MacStreamReader *r, unsigned char *dest, unsigned int count,
            int line, unsigned int *eof)
{
    unsigned int done = 0, n, i;
    int status;
    while(done<count && !*eof){
        status = stream_refill(r);
        if(status<0)
            return -1;
        if(!status){
            *eof = 1;
            break;
        }
        n = r->end-r->pos;
        if(n>count-done)
            n = count-done;
        if(line){
            for(i=0; i<n; i++)
                if(r->data[r->pos+i]=='\n'){
                    n = i+1;
                    break;
                }
        }
        memcpy(dest+done, r->data+r->pos, n);
        r->pos += n;
        done += n;
        if(line && dest[done-1]=='\n')
            break;
    }
    return done;
}

/* Unbuffered writes provide backpressure. Never replay an accepted prefix.
 * Reject an over-budget call before delivering any of its bytes. */
static int
stream_send(Mac9Stream *io, unsigned int channel, const unsigned char *src, unsigned int count)
{
    unsigned int *total = &io->delivered[channel-1];
    unsigned int request;
    long n;
    if(count>Mac9StreamLimit-*total){
        io->error = "stream output exceeds 1 MiB";
        return 0;
    }
    while(count){
        request = count<Mac9StreamChunk ? count : Mac9StreamChunk;
        n = io->push(io->context, channel, src, request);
        if(n<=0 || n>(long)request){
            io->error = "stream write failed";
            return 0;
        }
        *total += n;
        src += n;
        count -= n;
    }
    return 1;
}
