/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared with the W14 host reader. A directory size bounds the descriptors,
 * and a section's actual file bytes independently bound every lookup. */
#ifndef RYZ_K10PE_H
#define RYZ_K10PE_H
#include "k10read.h"

enum { K10Sections=96, K10Modules=256, K10Slots=16384, K10Name=256 };
typedef struct K10Section K10Section;
typedef struct K10Table K10Table;
struct K10Section {
    K10Word va, span, raw, bytes;
};
struct K10Table {
    unsigned modules,slots,ordinals,matched,missing,unknown;
};

/* Return the number of contiguous, file-backed bytes remaining. */
static K10Word
k10locate(K10Section *sections, unsigned count, K10Word va, K10Word *off)
{
    K10Section *s;
    unsigned i;

    for(i=0;i<count;i++){
        s=&sections[i];
        if(va>=s->va && va-s->va<s->bytes){
            *off=s->raw+(va-s->va);
            return s->bytes-(va-s->va);
        }
    }
    return 0;
}

static int
k10name(K10Input *in,K10Section *s,unsigned n,K10Word va,unsigned hint,char *out)
{
    K10Word off,left;
    unsigned i;
    unsigned char b;

    left=k10locate(s,n,va,&off);
    if(left<=hint)return 0;
    for(i=0;i<K10Name && i<left-hint;i++){
        if(!k10get(in,off+hint+i,&b,1))return 0;
        out[i]=b;
        if(!b)return i!=0;
        if(b<33 || b>126)return 0;
    }
    return 0;
}

static int
k10imports(K10Input *in,K10Section *s,unsigned n,unsigned rva,unsigned size,
           int delay,int strict,int (*lookup)(const char *,const char *),K10Table *t)
{
    unsigned char d[32],v[8];
    char module[K10Name],symbol[K10Name];
    K10Word pos=0,table=0,left,iat=0,iatleft,entry;
    unsigned width,i,j,name,ilt,first;
    int result;

    memset(t,0,sizeof *t);
    if(!rva && !size)return 1;
    width=delay?32:20;
    if(!rva || size<width || k10locate(s,n,rva,&pos)<size)return 0;
    for(i=0;i<=K10Modules && (i+1)*width<=size;i++){
        if(!k10get(in,pos+i*width,d,width))return 0;
        for(j=0;j<width && !d[j];j++)
            ;
        /* GNU ld may include a lone null record even without imports. */
        if(j==width)return 1;
        if(i==K10Modules || (delay && k10u32(d)!=1))return 0;
        name=k10u32(d+(delay?4:12));
        first=k10u32(d+(delay?12:16));
        ilt=k10u32(d+(delay?16:0));
        if(!delay && !ilt)ilt=first;
        if(!first || !ilt || !k10name(in,s,n,name,0,module))return 0;
        left=k10locate(s,n,ilt,&table);
        iatleft=k10locate(s,n,first,&iat);
        t->modules++;
        for(j=0;;j++){
            if((j+1)*8>left || (j+1)*8>iatleft || !k10get(in,table+8*j,v,8))return 0;
            entry=k10u64(v);
            if(!entry){
                if(!j)return 0;
                break;
            }
            if(t->slots>=K10Slots)return 0;
            t->slots++;
            if(entry>>63){
                if((entry&0x7fffffffffff0000ULL) || strict)return 0;
                t->ordinals++;
            }else{
                if(entry>0xffffffffULL || !k10name(in,s,n,entry,2,symbol))return 0;
                if(lookup){
                    result=lookup(module,symbol);
                    if(strict && result!=1)return 0;
                    if(result==1)t->matched++;
                    else if(result==0)t->missing++;
                    else t->unknown++;
                }
            }
        }
    }
    return 0;
}
#endif
