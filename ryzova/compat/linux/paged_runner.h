/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_PAGED_RUNNER_H
#define RYZ_PAGED_RUNNER_H
#include "paged_tasks.h"
#include "demand_tasks.h"
#ifdef RYZ_PLAN9
#include <ryzswap.h>
#else
#include "../../../sys/include/ryzswap.h"
#include <errno.h>
#endif

/* Only the launcher touches descriptor zero. The guest sees a private,
 * read-only byte stream. Reject excess input before the first instruction. */
typedef struct PgSnapshot PgSnapshot;
struct PgSnapshot {
    size_t at,used;
    unsigned char data[RYZ_INPUT_LIMIT+1];
};

static int
pg_snapshot_read(void *context,unsigned char *out,size_t n)
{
    PgSnapshot *s=context;
    if(n>s->used-s->at)n=s->used-s->at;
    memcpy(out,s->data+s->at,n);
    s->at+=n;
    return (int)n;
}

static PgSnapshot *
pg_capture(void)
{
    PgSnapshot *s;
    long n;
    s=malloc(sizeof *s);
    if(!s)return NULL;
    s->used=s->at=0;
    while(s->used<sizeof s->data){
        n=read(0,s->data+s->used,sizeof s->data-s->used);
#ifndef RYZ_PLAN9
        if(n<0 && errno==EINTR)continue;
#endif
        if(n<0)break;
        if(!n)return s;
        s->used+=n;
    }
    free(s);
#ifdef RYZ_PLAN9
    fprint(2,"cannot read stdin or input exceeds 64 KiB\n");
#else
    fprintf(stderr,"cannot read stdin or input exceeds 64 KiB\n");
#endif
    return NULL;
}

static uint64_t
pg_stack(PgSpace *s,int argc,char **argv,const unsigned char *header,RyzElf64Plan *plan)
{
    uint64_t words[RYZ_PROCESS_ARGS+23],sp=RYZ_STACK_TOP,off,delta;
    RyzElf64Segment *r;
    unsigned j,count;
    size_t n;
    int i;
    if(argc<1 || argc>(int)RYZ_PROCESS_ARGS)return 0;
    memset(words,0,sizeof words);
    words[0]=argc;
    for(i=argc-1;i>=0;i--){
        n=strlen(argv[i])+1;
        if(n>RYZ_PAGE || sp-n<RYZ_STACK_TOP-RYZ_PROCESS_STACK+sizeof words)return 0;
        sp-=n;
        if(!pg_transfer(s,sp,(unsigned char *)argv[i],n,RYZ_WRITE))return 0;
        words[i+1]=sp;
    }
    /* argv terminator and empty env precede the AMD64 auxiliary vector.
     * The ELF planner checked e_phoff, e_phnum and 56-byte entries. Advertise
     * AT_PHDR only if the entire table is readable from a loaded segment. */
    n=argc+3;
    memcpy(&off,header+32,8);
    count=header[56]+256U*header[57];
    for(j=0;j<plan->load_count;j++){
        r=&plan->loads[j];
        if(!(r->flags&RYZ_READ) || off<r->file_offset)continue;
        delta=off-r->file_offset;
        if(delta>r->file_bytes || count*56U>r->file_bytes-delta)continue;
        words[n++]=3;words[n++]=r->address+delta;
        words[n++]=4;words[n++]=56;
        words[n++]=5;words[n++]=count;
        break;
    }
    words[n++]=6;words[n++]=RYZ_PAGE;
    words[n++]=9;words[n++]=plan->entry;
    for(j=11;j<=14;j++){
        words[n++]=j;words[n++]=PG_ID;
    }
    n=(n+2)*sizeof words[0]; /* AT_NULL */
    sp=(sp-n)&~UINT64_C(15);
    if(!pg_transfer(s,sp,(unsigned char *)words,n,RYZ_WRITE))return 0;
    return sp;
}

static int
paged_run_input(int argc,char **argv,RyzLinuxWrite out,const RyzPagedInput *input)
{
    DmGroup group;
    PgPool pool;
    PgStore store;
    int first=3,swapmib=0;
    PgTask *root;
    RyzPagedInput stream;
    PgSnapshot *snapshot=NULL;
    RyzVmResult result;
    RyzElf64Source src;
    RyzElf64Plan plan;
    uint64_t sp;
    unsigned char header[RYZ_PAGE];
    int fd,status=RYZ_VM_BAD_INPUT;
    unsigned mib=0;
    size_t n;
    char *p;
#ifdef RYZ_PLAN9
    Dir *d;
#else
    struct stat st;
#endif
    if(argc<4)return 64;
    if(!strcmp(argv[1],"--demand") && !ryzmem_mib(argv[2]))return 64;
    for(p=argv[2];*p;p++){
        if(*p<'0' || *p>'9')return 64;
        mib=mib*10+(*p-'0');
        if(mib>4112)return 64;
    }
    if(!mib)return 64;
    if(!strcmp(argv[3],"--swap")){
        if(strcmp(argv[1],"--demand") || argc<6 || !(swapmib=ryzmem_mib(argv[4])))return 64;
        first=5;
    }
#ifdef RYZ_PLAN9
    fd=open(argv[first],OREAD);
    if(fd<0)return 66;
    d=dirfstat(fd);
    if(!d || (d->mode&DMDIR) || d->length<64){free(d);close(fd);return 66;}
    src.length=d->length;
    free(d);
#else
    fd=open(argv[first],O_RDONLY);
    if(fd<0)return 66;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<64){close(fd);return 66;}
    src.length=(uint64_t)st.st_size;
#endif
    src.context=&fd;
    src.read=read_segment;
    n=src.length>RYZ_PAGE?RYZ_PAGE:(size_t)src.length;
    memset(&group,0,sizeof group);
    memset(&pool,0,sizeof pool);
    pool.limit=mib*(1048576/RYZ_PAGE);
    pool.demand=!strcmp(argv[1],"--demand");
    if(swapmib && !pg_swap_open(&store,&pool,swapmib)){close(fd);return 66;}
    memset(&result,0,sizeof result);
    result.instruction_limit=16777216;
    root=malloc(sizeof *root);
    if(root)memset(root,0,sizeof *root);
    if(root && read_segment(&fd,0,header,n) &&
       ryz_elf64_plan_paged(header,n,src.length,&plan)==RYZ_ELF_OK &&
       pg_init(&root->space,&pool,&plan,&src)){
        root->process.write_output=out;
        root->process.ns.pid=root->process.ns.uid=root->process.ns.gid=PG_ID;
        root->process.parent_pid=1;
        root->memory.pager=&root->space;
        root->memory.paged_input=input;
        root->memory.transfer=pg_transfer;
        root->memory.code_window=pg_code;
        sp=pg_stack(&root->space,argc-first,argv+first,header,&plan);
        if(sp && !input && !strcmp(argv[1],"--paged-stdin")){
            snapshot=pg_capture();
            if(!snapshot)sp=0;
            else{
                stream.context=snapshot;
                stream.read_input=pg_snapshot_read;
                stream.finite=1;
                root->memory.paged_input=&stream;
            }
        }
        if(sp && pool.demand)
            status=dm_run(&root->space,&root->memory,&root->process,plan.entry,sp,&result,&group);
        else if(sp)status=pg_schedule(root,plan.entry,sp,&result);
        free(snapshot);
        pg_drop(&root->space);
    }
    free(root);
    close(fd);
    if(!pool.demand && result.forks){
#ifdef RYZ_PLAN9
        fprint(2,"WORK_PAGED_TASKS forks=%ud peak=%ud copies=%ud waits=%ud live_pages=%ud\n",
#else
        fprintf(stderr,"WORK_PAGED_TASKS forks=%u peak=%u copies=%u waits=%u live_pages=%u\n",
#endif
                result.forks,result.peak_tasks,pool.copies,result.blocked_syscalls,pool.live);
    }
#ifdef RYZ_PLAN9
    fprint(2,"WORK_PAGED status=%d peak_pages=%ud faults=%ud evictions=%ud steps=%ud\n",
#else
    fprintf(stderr,"WORK_PAGED status=%d peak_pages=%u faults=%u evictions=%u steps=%u\n",
#endif
           status,pool.peak,pool.faults,pool.evictions,result.executed_steps);
    if(pool.demand){
#ifdef RYZ_PLAN9
        fprint(2,"K3_PAGES charged_peak=%ud packed=%ud restored=%ud remaining=%ud\n",
#else
        fprintf(stderr,"K3_PAGES charged_peak=%u packed=%u restored=%u remaining=%u\n",
#endif
               pool.peak_charged,pool.packs,pool.restores,pool.live+pool.packed);
    }
    if(pool.demand && (group.peak || result.forks || group.waits)){
#ifdef RYZ_PLAN9
        fprint(2,"L9_IPC forks=%ud tasks=%ud cow=%ud copied_records=%ud objects=%ud faults_shared=%ud waits=%ud wakes=%ud remaining_objects=%ud\n",
#else
        fprintf(stderr,"L9_IPC forks=%u tasks=%u cow=%u copied_records=%u objects=%u faults_shared=%u waits=%u wakes=%u remaining_objects=%u\n",
#endif
            result.forks,result.peak_tasks,pool.copies,group.packed_copies,group.peak,group.shared_faults,
            group.waits,group.wakes,group.objects);
    }
    if(group.threads || group.files || group.timeouts || group.reclaimed){
#ifdef RYZ_PLAN9
        fprint(2,"L10_VM threads=%ud memfds=%ud timeouts=%ud reclaimed=%ud remaining_pins=%ud\n",
#else
        fprintf(stderr,"L10_VM threads=%u memfds=%u timeouts=%u reclaimed=%u remaining_pins=%u\n",
#endif
            group.threads,group.files,group.timeouts,group.reclaimed,group.pins);
    }
    if(group.mtforks || group.deaths || group.walks || group.requeues || group.wakeops || group.sweeps){
#ifdef RYZ_PLAN9
        fprint(2,"L11_SYNC mtforks=%ud deaths=%ud walked=%ud ownerwakes=%ud requeued=%ud wakeops=%ud sweeps=%ud relieved=%ud\n",
#else
        fprintf(stderr,"L11_SYNC mtforks=%u deaths=%u walked=%u ownerwakes=%u requeued=%u wakeops=%u sweeps=%u relieved=%u\n",
#endif
            group.mtforks,group.deaths,group.walks,group.ownerwakes,group.requeues,
            group.wakeops,group.sweeps,group.relieved);
    }
    if(group.sched_changes || group.pi_locks || group.pi_waits || group.batches || group.resizes || group.populated){
#ifdef RYZ_PLAN9
        fprint(2,"L12_SCHED policies=%ud boosted=%ud pi_locks=%ud pi_waits=%ud handoffs=%ud batches=%ud parallel_steps=%ud moves=%ud resizes=%ud populated=%ud\n",
#else
        fprintf(stderr,"L12_SCHED policies=%u boosted=%u pi_locks=%u pi_waits=%u handoffs=%u batches=%u parallel_steps=%u moves=%u resizes=%u populated=%u\n",
#endif
            group.sched_changes,group.boosted,group.pi_locks,group.pi_waits,group.handoffs,
            group.batches,group.parallel_steps,group.moves,group.resizes,group.populated);
    }
    if(!pg_swap_close(&pool))return 65;
    if(group.live || group.pins || group.objects || pool.live || pool.packed || status!=RYZ_VM_OK || !result.exited)return 65;
    return result.exit_status;
}

/* Ordinary --paged launches have no input source. */
static int
paged_run(int argc,char **argv,RyzLinuxWrite out)
{
    return paged_run_input(argc,argv,out,NULL);
}
#endif
