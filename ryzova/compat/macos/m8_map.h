/* SPDX-License-Identifier: GPL-3.0-only */
/* Darwin MAP_SHARED | MAP_ANON. Whole-view lifetime and page rounding. */
static int
mm_service(MmSpace *space, unsigned char *arena, const char *name, Word address,
           Word bytes, Word protection, Word flags, Word fd, Word offset, Word *result)
{
    unsigned int i, size, page = space->image.page;
    int create = !strcmp(name, "_mmap"), remove_view = !strcmp(name, "_munmap");
    MmView *v;
    Word base;
    if(!strcmp(name, "_getpagesize")){
        *result = page;
        return 1;
    }
    if(!create && !remove_view && strcmp(name, "_mprotect"))
        return 0;
    if(!bytes || bytes>MmSpan)
        return fd_fail(arena, result, !bytes || !create ? FdArg : 12);
    size = ((unsigned int)bytes+page-1)&~(page-1);
    if(!remove_view && (unsigned int)protection!=0 && (unsigned int)protection!=1 &&
       (unsigned int)protection!=3)
        return fd_fail(arena, result, 13);
    if(create){
        if(address || offset || (unsigned int)flags!=0x1001 || (unsigned int)fd!=~0U)
            return fd_fail(arena, result, FdUnsupported);
        for(i=0; i<MmCount; i++){
            base = mm_base(i);
            if(base-MAC8_BASE<space->image.mapped_bytes)
                break;
            v = &space->views[i];
            if(v->size)
                continue;
            memset(arena+(base-MAC8_BASE), 0, size);
            v->size = size;
            v->rights = (unsigned int)protection;
            space->changed = 1;
            *result = base;
            return 1;
        }
        return fd_fail(arena, result, 12);
    }
    for(i=0; i<MmCount; i++){
        v = &space->views[i];
        if(address!=mm_base(i) || v->size!=size)
            continue;
        if(remove_view){
            memset(arena+(address-MAC8_BASE), 0, size);
            v->size = v->rights = 0;
        }else
            v->rights = (unsigned int)protection;
        return 1;
    }
    return fd_fail(arena, result, FdArg);
}
