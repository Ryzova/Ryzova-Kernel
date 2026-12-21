/* SPDX-License-Identifier: GPL-3.0-only */
/* Private terminal launcher. Each record runs in a separate process with
 * a private arena. A pipe transfers only the fixed-size interpreter result.
 * Parent buffers all results until every child has been reaped. */
#ifndef MAC_PLAN9
#include <sys/wait.h>
#endif

enum { BatchMax = 16, BatchWorkers = 4 };

static int
batch_transfer(int fd, Mac8Stop *stop, int sending)
{
    unsigned int done = 0;
    unsigned char *at = (unsigned char *)stop;
    long n;
    while(done<sizeof(*stop)){
        n = sending ? write(fd, at+done, sizeof(*stop)-done) :
                      read(fd, at+done, sizeof(*stop)-done);
#ifndef MAC_PLAN9
        if(n<0 && errno==EINTR)
            continue;
#endif
        if(n<=0)
            return 0;
        done += n;
    }
    return 1;
}

static int
batch_reap(int *pids, unsigned int count)
{
    unsigned int i;
    int ok = 1;
#ifdef MAC_PLAN9
    Waitmsg *w;
    unsigned int j;
    for(i=0; i<count; i++){
        w = wait();
        if(!w)
            return 0;
        for(j=0; j<count && pids[j]!=w->pid; j++)
            ;
        if(j==count || w->msg[0])
            ok = 0;
        else
            pids[j] = -1;
        free(w);
    }
#else
    int pid, status;
    for(i=0; i<count; i++){
        do {
            pid = waitpid(pids[i], &status, 0);
        } while(pid<0 && errno==EINTR);
        if(pid!=pids[i] || !WIFEXITED(status) || WEXITSTATUS(status))
            ok = 0;
    }
#endif
    return ok;
}

static int
batch_output(unsigned int channel, unsigned char *data, unsigned int count)
{
    long n;
    while(count){
        n = terminal_push(0, channel, data, count);
        if(n<=0)
            return 0;
        count -= n;
        data += n;
    }
    return 1;
}

static int
batch_run(unsigned int workers, const unsigned char *image, unsigned int bytes,
          unsigned char *arena, unsigned long long guard, unsigned int argc,
          const char *const *argv, const unsigned char *input, unsigned int length)
{
    unsigned int offset[BatchMax+1], count = 0, i, j, first, index, launched;
    int fd[2], pipes[BatchWorkers], pids[BatchWorkers], pid, status, ok = 1;
    Mac8Stop *results, *r;

    if(workers<2 || workers>BatchWorkers || length>Mac8StdinLimit)
        return 125;
    offset[0] = 0;
    for(i=0; i<length; i++){
        if(input[i]=='\n' || i+1==length){
            if(count==BatchMax)
                return 125;
            offset[++count] = i+1;
        }
    }
    /* Empty input still goes through Mach-O admission and one guest run. */
    if(!count)
        offset[++count] = 0;
    results = malloc(count*sizeof(*results));
    if(!results)
        return 125;
    memset(results, 0, count*sizeof(*results));
    status = 0;
    for(first=0; first<count && !status; first+=workers){
        launched = 0;
        while(launched<workers && first+launched<count){
            if(pipe(fd)<0){
                ok = 0;
                break;
            }
            index = first+launched;
            pid = fork();
            if(pid==0){
                close(fd[0]);
                for(j=0; j<launched; j++)
                    close(pipes[j]);
                r = &results[index];
                ok = mac9_run_stdin(image, bytes, arena, Mac8ArenaBytes, guard, argc, argv,
                                    Mac8MaxBudget/count, input+offset[index],
                                    offset[index+1]-offset[index], r)==2;
                if(ok)
                    ok = batch_transfer(fd[1], r, 1);
                close(fd[1]);
#ifdef MAC_PLAN9
                _exits(ok ? nil : "parallel record");
#else
                _exit(ok ? 0 : 1);
#endif
            }
            close(fd[1]);
            if(pid<0){
                close(fd[0]);
                ok = 0;
                break;
            }
            pipes[launched] = fd[0];
            pids[launched++] = pid;
        }
        for(i=0; i<launched; i++){
            r = &results[first+i];
            if(!batch_transfer(pipes[i], r, 0) ||
               r->stdout_bytes>Mac8OutputLimit || r->stderr_bytes>Mac8OutputLimit)
                ok = 0;
            close(pipes[i]);
            if(!status)
                status = r->exit_code&255;
        }
        if(!batch_reap(pids, launched) || !ok)
            status = 125;
    }
    for(i=0; i<count && !status; i++){
        r = &results[i];
        if(!batch_output(1, r->stdout_data, r->stdout_bytes) ||
           !batch_output(2, r->stderr_data, r->stderr_bytes))
            status = 125;
    }
    free(results);
    return status;
}
