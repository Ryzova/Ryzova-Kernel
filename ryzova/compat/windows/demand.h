/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared by the PE and Mach-O launchers. The CPU only sees checked copies
 * of operands, never a frame pointer that another fault could invalidate. */
#ifndef CW_DEMAND_H
#define CW_DEMAND_H
#include "runtime.h"
#ifdef CW_PLAN9
#include <ryzmem.h>
#include <ryzpager.h>
#include <ryzswap.h>
#include <ryzdemand.h>
#define K9_PLAN9
#include <ryzlink.h>
#else
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include "../../../sys/include/ryzmem.h"
#include "../../../sys/include/ryzpager.h"
#include "../../../sys/include/ryzswap.h"
#include "../../../sys/include/ryzdemand.h"
#include "../../../sys/include/ryzlink.h"
#endif

static int
dm_read(void *context,uint64_t off,unsigned char *buf,size_t bytes)
{
    int fd=*(int *)context;
    long n;
    while(bytes){
        n=pread(fd,buf,bytes,off);
        if(n<=0)return 0;
        buf+=n;
        off+=n;
        bytes-=n;
    }
    return 1;
}

/* Read a page into the guest frame. Reapply only this page's bindings
 * on clean refaults. Dirty restores go through the ordinary K8 pager. */
static int
dm_linkread(void *context,uint64_t tag,unsigned char *buf,size_t bytes)
{
    K9Link *g=context;
    K9Module *m;
    RyzMemWord off=tag&0xffffffffULL,at,end,v;
    unsigned i;

    if((tag>>32)>=g->count || bytes>PgSize)return 0;
    m=&g->files[tag>>32];
    if(!k9readfile(m,off,buf,(unsigned)bytes))return 0;
    at=m->iatfile;
    end=at+m->iatbytes;
    if(off>=end || off+bytes<=at)return 1;
    if(at<off)at=off;
    if(end>off+bytes)end=off+bytes;
    if(at%8 || end%8)return 0;
    g->fills++;
    for(;at<end;at+=8){
        v=g->targets[m->first+(at-m->iatfile)/8];
        for(i=0;i<8;i++)buf[at-off+i]=(unsigned char)(v>>(8*i));
    }
    return 1;
}

static int
dm_transfer(void *context,uint64_t at,unsigned char *data,size_t n,unsigned rights)
{
    if(rights!=CW_R && rights!=CW_W && rights!=CW_X)return 0;
    return pg_transfer(context,at,data,n,rights==CW_R?PgR:rights==CW_W?PgW:PgX);
}

static int
dm_run(int mac,int argc,char **argv)
{
    K9Link *g=0;
    char *paths[K9Libraries],*path;
    unsigned n=0;
    int ready;
    PgPool pool;
    PgStore store;
    int swapmib=0;
    PgSpace space;
    DemandImage image;
    CwMachine *m;
    CwPageIO io;
    unsigned char header[PgSize];
    uint64_t length,token=UINT64_MAX;
    int fd,limit,status=CW_HEADER;
    unsigned steps=0,code=0;
#ifdef CW_PLAN9
    Dir *d;
#else
    struct stat st;
#endif
    if(argc<2)return 64;
    limit=ryzmem_mib(argv[0]);
    argc--;
    argv++;
    if(!strcmp(argv[0],"--swap")){
        if(argc<3 || !(swapmib=ryzmem_mib(argv[1])))return 64;
        argc-=2;
        argv+=2;
    }
    while(argc>1){
        if(mac || argc<3 || n==K9Libraries || strcmp(argv[0],"--dll") || !*argv[1])return 64;
        paths[n++]=argv[1];
        argv+=2;
        argc-=2;
    }
    path=argv[0];
    if(!limit)return 64;
#ifdef CW_PLAN9
    fd=open(path,OREAD);
    if(fd<0)return 66;
    d=dirfstat(fd);
    if(!d || (d->mode&DMDIR) || d->length<32){free(d);close(fd);return 66;}
    length=d->length;
    free(d);
#else
    fd=open(path,O_RDONLY);
    if(fd<0)return 66;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<32){close(fd);return 66;}
    length=st.st_size;
#endif
    memset(&pool,0,sizeof pool);
    pool.limit=limit*(RyzMemMiB/PgSize);
    pool.demand=1;
    if(swapmib && !pg_swap_open(&store,&pool,swapmib)){close(fd);return 66;}
    if(n){
        g=k9plan(fd,length,n,paths);
        ready=g && pg_start(&space,&pool,g->loads,g->segments,g,dm_linkread,0);
        if(ready)image.entry=g->files[0].image.entry;
    }else{
        ready=dm_read(&fd,0,header,length<PgSize?(size_t)length:PgSize) &&
              dm_plan(&image,mac,header,length) &&
              pg_start(&space,&pool,image.loads,image.count,&fd,dm_read,0);
    }
    if(ready){
        status=CW_MEMORY;
        m=malloc(sizeof *m);
        if(m){
            memset(m,0,sizeof *m);
            io.context=&space;
            io.transfer=dm_transfer;
            io.code_window=pg_code;
            m->ip=image.entry;
            m->stack_base=RYZ_STACK_TOP-CW_STACK;
            m->initial_sp=m->r[4]=RYZ_STACK_TOP-(mac?8:40);
            m->flags=2;
            m->x87_control=0x037f;
            m->x87_tag=0xffff;
            m->mxcsr=0x1f80;
            /* Synthetic caller with checked, balanced return. No API dispatch. */
            if(pg_transfer(&space,m->initial_sp,(unsigned char *)&token,8,PgW)){
                while(steps<CW_TRACE_MAX_STEPS){
                    unsigned count=CW_TRACE_MAX_STEPS-steps;
                    status=cw_cpu_batch(m,&io,&count);
                    steps+=count;
                    if(status || m->exited)break;
                }
                if(!status && !m->exited)status=CW_BUDGET;
                code=m->exit_code;
            }
            free(m);
        }
        pg_drop(&space);
    }
    if(g){
#ifdef CW_PLAN9
        fprint(2,"K9_LINK libs=%ud imports=%ud metadata_reads=%ud metadata_bytes=%ud iat_fills=%ud\n",
#else
        fprintf(stderr,"K9_LINK libs=%u imports=%u metadata_reads=%u metadata_bytes=%u iat_fills=%u\n",
#endif
               n,g->imports,g->reads,g->bytes,g->fills);
    }
    k9drop(g);
    close(fd);
#ifdef CW_PLAN9
    fprint(2,"K3_PAGES status=%d peak_pages=%ud charged_peak=%ud faults=%ud evictions=%ud packed=%ud restored=%ud remaining=%ud steps=%ud code=%ud\n",
#else
    fprintf(stderr,"K3_PAGES status=%d peak_pages=%u charged_peak=%u faults=%u evictions=%u packed=%u restored=%u remaining=%u steps=%u code=%u\n",
#endif
           status,pool.peak,pool.peak_charged,pool.faults,pool.evictions,pool.packs,
           pool.restores,pool.live+pool.packed,steps,code);
    if(!pg_swap_close(&pool) || status || pool.live || pool.packed)return 65;
    return code>255?1:(int)code;
}
#endif
