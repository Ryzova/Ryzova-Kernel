/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_PAGED_RUNNER_H
#define RYZ_PAGED_RUNNER_H
#include "paged_tasks.h"
#ifndef RYZ_PLAN9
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
    PgPool pool;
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
    for(p=argv[2];*p;p++){
        if(*p<'0' || *p>'9')return 64;
        mib=mib*10+(*p-'0');
        if(mib>4112)return 64;
    }
    if(!mib)return 64;
#ifdef RYZ_PLAN9
    fd=open(argv[3],OREAD);
    if(fd<0)return 66;
    d=dirfstat(fd);
    if(!d || (d->mode&DMDIR) || d->length<64){free(d);close(fd);return 66;}
    src.length=d->length;
    free(d);
#else
    fd=open(argv[3],O_RDONLY);
    if(fd<0)return 66;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<64){close(fd);return 66;}
    src.length=(uint64_t)st.st_size;
#endif
    src.context=&fd;
    src.read=read_segment;
    n=src.length>RYZ_PAGE?RYZ_PAGE:(size_t)src.length;
    memset(&pool,0,sizeof pool);
    pool.limit=mib*(1048576/RYZ_PAGE);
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
        sp=pg_stack(&root->space,argc-3,argv+3,header,&plan);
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
        if(sp)status=pg_schedule(root,plan.entry,sp,&result);
        free(snapshot);
        pg_drop(&root->space);
    }
    free(root);
    close(fd);
    if(result.forks){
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
    if(pool.live || status!=RYZ_VM_OK || !result.exited)return 65;
    return result.exit_status;
}

/* Ordinary --paged launches have no input source. */
static int
paged_run(int argc,char **argv,RyzLinuxWrite out)
{
    return paged_run_input(argc,argv,out,NULL);
}
#endif
