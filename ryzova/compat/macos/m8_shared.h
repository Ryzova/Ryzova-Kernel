/* SPDX-License-Identifier: GPL-3.0-only */
/* Private to m8_start.c. The public Mac8Image and arena sizes stay fixed.
 * Anonymous mappings occupy unused image tail pages, never heap blocks.
 * There are six permanent Intel sections in the services profile. */
enum { MmCount = 8, MmSpan = 128*1024, MmFixed = Mac8Segments+1 };

typedef struct MmView MmView;
struct MmView {
    unsigned int size, rights;
};

typedef struct MmSpace MmSpace;
struct MmSpace {
    Mac8Image image; /* first member, passed to the guest access helpers */
    MmView views[MmCount];
    unsigned int changed;
};

static Word
mm_base(unsigned int i)
{
    return MAC8_BASE+Mac8Limit-(i+1)*MmSpan;
}

static int
mm_access(const Mac8Image *plan, Word addr, unsigned int size, unsigned int rights)
{
    const MmSpace *space = (const MmSpace *)plan;
    const MmView *v;
    unsigned int i;
    if(!size || addr<mm_base(MmCount-1) || addr>=SERVICE_BASE)
        return 0;
    i = (SERVICE_BASE-1-addr)/MmSpan;
    v = &space->views[i];
    return (v->rights&rights)==rights && size<=v->size && addr-mm_base(i)<=v->size-size;
}

/* Saved CPUs can outlive both a mapping and its protection settings. */
static void
mm_sections(const MmSpace *space, CwMachine *machine)
{
    unsigned int i;
    CwSection *s;
    if(!space->changed)
        return;
    machine->plan.count = MmFixed;
    for(i=0; i<MmCount; i++){
        if(!space->views[i].size)
            continue;
        s = &machine->plan.sections[machine->plan.count++];
        s->rva = mm_base(i)-MAC8_BASE;
        s->size = space->views[i].size;
        s->permissions = space->views[i].rights;
    }
}
