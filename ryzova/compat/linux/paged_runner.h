/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_PAGED_RUNNER_H
#define RYZ_PAGED_RUNNER_H
#include "pager.h"

static uint64_t
pg_stack(PgSpace *s,int argc,char **argv)
{
    uint64_t words[RYZ_PROCESS_ARGS+8],sp=RYZ_STACK_TOP;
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
    /* argv terminator, empty env, AT_PAGESZ, AT_NULL. AMD64 little endian. */
    words[argc+3]=6;
    words[argc+4]=RYZ_PAGE;
    sp=(sp-sizeof words)&~UINT64_C(15);
    if(!pg_transfer(s,sp,(unsigned char *)words,sizeof words,RYZ_WRITE))return 0;
    return sp;
}

static int
paged_run_input(int argc,char **argv,RyzLinuxWrite out,const RyzPagedInput *input)
{
    PgPool pool;
    PgSpace space;
    RyzLinuxProcess *process;
    RyzLinuxMemory mem;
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
    memset(&mem,0,sizeof mem);
    memset(&result,0,sizeof result);
    result.instruction_limit=16777216;
    process=malloc(sizeof *process);
    if(process && read_segment(&fd,0,header,n) &&
       ryz_elf64_plan_paged(header,n,src.length,&plan)==RYZ_ELF_OK &&
       pg_init(&space,&pool,&plan,&src)){
        memset(process,0,sizeof *process);
        process->write_output=out;
        mem.pager=&space;
        mem.paged_input=input;
        mem.transfer=pg_transfer;
        sp=pg_stack(&space,argc-3,argv+3);
        if(sp)status=ryz_cpu_run(process,&mem,plan.entry,sp,&result);
        pg_drop(&space);
    }
    free(process);
    close(fd);
#ifdef RYZ_PLAN9
    fprint(2,"WORK_PAGED status=%d peak_pages=%ud faults=%ud evictions=%ud steps=%ud\n",
#else
    fprintf(stderr,"WORK_PAGED status=%d peak_pages=%u faults=%u evictions=%u steps=%u\n",
#endif
           status,pool.peak,pool.faults,pool.evictions,result.executed_steps);
    if(pool.live || status!=RYZ_VM_OK || !result.exited)return 65;
    return result.exit_status;
}

/* Production launches never inherit the host terminal or descriptors. */
static int
paged_run(int argc,char **argv,RyzLinuxWrite out)
{
    return paged_run_input(argc,argv,out,NULL);
}
#endif
