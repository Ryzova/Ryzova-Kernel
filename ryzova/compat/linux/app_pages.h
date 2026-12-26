/* SPDX-License-Identifier: GPL-3.0-only */
/* The contiguous address reservation keeps checked syscall buffers usable.
 * Permission checks precede faults. Publish a page only after a full read. */
static int
app_fault(RyzLinuxMemory *m,size_t page)
{
    RyzAppSpace *vm=m->vm;
    unsigned int tag=vm->state[page],image;
    unsigned char *dst=m->bytes+page*RYZ_PAGE;
    uint64_t lo,hi,at,off;
    size_t n;
    const RyzElf64Segment *s;
    const RyzLinuxExec *g;

    if(tag&RYZ_READY)return 1;
    memset(dst,0,RYZ_PAGE);
    if(tag>=RYZ_GRANT){
        if(tag-RYZ_GRANT>=m->world->exec_count)return 0;
        g=&m->world->execs[tag-RYZ_GRANT];
        off=(uint64_t)vm->offset[page]*RYZ_PAGE;
        if(off>=g->size)return 0;
        n=g->size-(size_t)off;
        if(n>RYZ_PAGE)n=RYZ_PAGE;
        memcpy(dst,g->image+(size_t)off,n);
        vm->grant_faults++;
    }else if(tag){
        image=(tag-1)/RYZ_ELF64_MAX_LOAD;
        s=&vm->plans[image].loads[(tag-1)%RYZ_ELF64_MAX_LOAD];
        at=m->base+page*RYZ_PAGE;
        lo=at>s->address?at:s->address;
        hi=s->address+s->file_bytes;
        if(hi>at+RYZ_PAGE)hi=at+RYZ_PAGE;
        if(hi>lo){
            n=(size_t)(hi-lo);
            off=s->file_offset+(lo-s->address);
            dst+=(size_t)(lo-at);
            if(!image && vm->source){
                if(!vm->source->read(vm->source->context,off,dst,n))return 0;
                vm->read_bytes+=n;
            }else memcpy(dst,vm->images[image]+(size_t)off,n);
        }
        vm->elf_faults++;
    }
    vm->state[page]=RYZ_READY;
    vm->faults++;
    if(++vm->live>vm->peak)vm->peak=vm->live;
    return 1;
}

/* Forget all provenance on MAP_FIXED, shrink, unmap and DONTNEED.
 * Fresh anonymous reads return zero even if host discard is unavailable. */
static void
app_reset(RyzLinuxMemory *m,uint64_t lo,uint64_t hi)
{
    RyzAppSpace *vm=m->vm;
    size_t i;
    uint64_t previous;
    if(!vm){
        memset(m->bytes+(size_t)(lo-m->base),0,(size_t)(hi-lo));
        return;
    }
    previous=vm->discarded;
    for(i=(size_t)((lo-m->base)/RYZ_PAGE);i<(hi-m->base)/RYZ_PAGE;i++){
        if(vm->state[i]&RYZ_READY){
            vm->live--;
            vm->discarded++;
        }
        vm->state[i]=0;
    }
    if(previous!=vm->discarded && vm->release)vm->release(m->bytes+(size_t)(lo-m->base),(size_t)(hi-lo));
}

/* mremap relocates only private or memfd pages. Untouched holes stay lazy. */
static void
app_move(RyzLinuxMemory *m,uint64_t lo,uint64_t to,uint64_t old)
{
    size_t i,src=(size_t)(lo-m->base),dst=(size_t)(to-m->base);
    if(!m->vm)memcpy(m->bytes+dst,m->bytes+src,(size_t)old);
    else for(i=0;i<old;i+=RYZ_PAGE){
        if(m->vm->state[(src+i)/RYZ_PAGE]&RYZ_READY){
            memcpy(m->bytes+dst+i,m->bytes+src+i,RYZ_PAGE);
            m->vm->state[(dst+i)/RYZ_PAGE]=RYZ_READY;
            m->vm->state[(src+i)/RYZ_PAGE]=0;
        }
    }
    /* Moved pages retain their charge. Release the old backing separately. */
    if(!m->vm)app_reset(m,lo,lo+old);
    else if(m->vm->release)m->vm->release(m->bytes+src,(size_t)old);
}
