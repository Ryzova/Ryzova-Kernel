/* SPDX-License-Identifier: GPL-3.0-only */
/* K10 is a read-only inventory. Never use it to authorize an execution. */
#include "k10pe.h"
#include "k10mach.h"

typedef struct K10Cache K10Cache;
struct K10Cache {
    WorkImage *image;
    unsigned next,fills,bytes;
    Offset tag[8];
    unsigned char pages[8][PgSize];
};

static int
k10read(void *context,K10Word off,unsigned char *p,unsigned n)
{
    K10Cache *c=context;
    Offset page;
    unsigned i,part;

    while(n){
        page=off-off%PgSize;
        for(i=0;i<8;i++)if(c->tag[i]==page+1)break;
        if(i==8){
            if(c->fills>=1024)return 0;
            i=c->next++%8;
            part=PgSize;
            if(c->image->bytes-page<part)part=(unsigned)(c->image->bytes-page);
            if(!fetch(c->image,page,c->pages[i],part))return 0;
            c->tag[i]=page+1;
            c->fills++;
            c->bytes+=part;
        }
        part=PgSize-off%PgSize;
        if(part>n)part=n;
        memmove(p,c->pages[i]+off%PgSize,part);
        p+=part;
        n-=part;
        off+=part;
    }
    return 1;
}

static char*
k10windows(K10Input *in,K10Cache *cache)
{
    unsigned char dos[64],nt[264],h[40],*opt;
    K10Word pe,image,headers,va,raw,size,align,off;
    K10Section s[K10Sections],*r;
    K10Table normal,delay;
    unsigned count,i,j,subsystem,flags,entry,backed=0;

    if(!k10get(in,0,dos,64))return "invalid PE header";
    pe=dword(dos+60);
    if(pe<64 || !k10get(in,pe,nt,sizeof nt) || dword(nt)!=0x4550 ||
       word(nt+4)!=0x8664 || word(nt+20)!=240 || (word(nt+22)&0x3002)!=2)
        return "expected AMD64 PE32+ executable";
    count=word(nt+6);
    opt=nt+24;
    align=dword(opt+32);
    entry=dword(opt+16);
    image=dword(opt+56);
    headers=dword(opt+60);
    subsystem=word(opt+68);
    if(word(opt)!=0x20b || dword(opt+108)!=16 || !count || count>K10Sections ||
       headers<pe+264+count*40 || headers>in->size || headers>image ||
       align<4096 || (align&(align-1)) || image%align ||
       (subsystem!=2 && subsystem!=3))return "invalid PE image layout";
    for(i=0;i<count;i++){
        if(!k10get(in,pe+264+40*i,h,40))return "short PE section table";
        r=&s[i];
        r->va=dword(h+12);
        r->bytes=dword(h+16);
        r->raw=dword(h+20);
        r->span=dword(h+8);
        if(r->bytes>r->span)r->span=r->bytes;
        flags=dword(h+36);
        if(!r->span || r->va<headers || r->va%align || r->va+r->span>image ||
           (r->bytes && (r->raw<headers || r->raw+r->bytes>in->size)) ||
           (flags&0xa0000000U)==0xa0000000U)return "invalid PE section";
        for(j=0;j<i;j++)
            if((r->va<s[j].va+s[j].span && s[j].va<r->va+r->span) ||
               (r->bytes && s[j].bytes && r->raw<s[j].raw+s[j].bytes &&
                s[j].raw<r->raw+r->bytes))return "overlapping PE sections";
        if((flags&0x20000000U) && entry>=r->va && entry-r->va<r->bytes)backed=1;
    }
    if(!backed)return "invalid PE entry";
    for(i=0;i<16;i++){
        va=dword(opt+112+8*i);
        size=dword(opt+116+8*i);
        if(!va && !size)continue;
        if(!va || !size)return "incomplete PE directory";
        if(i==4){
            /* Certificate directory uses a raw offset and confers no trust. */
            raw=va;
            if(raw%8 || raw<headers || raw+size>in->size)return "invalid PE certificate range";
            for(j=0;j<count;j++)
                if(s[j].bytes && raw<s[j].raw+s[j].bytes && s[j].raw<raw+size)
                    return "overlapping PE certificate range";
        }else if(k10locate(s,count,va,&off)<size)return "unbacked PE directory";
    }
    if(!k10imports(in,s,count,dword(opt+120),dword(opt+124),0,0,0,&normal) ||
       !k10imports(in,s,count,dword(opt+216),dword(opt+220),1,0,0,&delay))
        return "invalid or oversized PE imports";
#ifdef RYZ_PLAN9
    print("target=windows cpu=amd64 image_bytes=%llud",image);
#else
    printf("target=windows cpu=amd64 image_bytes=%llu",image);
#endif
    workprint(" sections=%d gui=%d imports=%d delay=%d modules=%d delay_modules=%d tls=%d",
        (int)count,subsystem==2,(int)normal.slots,(int)delay.slots,(int)normal.modules,
        (int)delay.modules,dword(opt+184)!=0);
    workprint(" metadata_bytes=%d check=metadata execution=off signature=unverified\n",(int)cache->bytes);
    return 0;
}

static char*
k10macos(K10Input *in,K10Cache *cache)
{
    ryz_m15_report_t m;

    if(k10mach(in,&m)!=RYZ_M15_OK)return "invalid or unsupported Mach-O metadata";
#ifdef RYZ_PLAN9
    print("target=macos cpu=%s image_bytes=%llud",
#else
    printf("target=macos cpu=%s image_bytes=%llu",
#endif
          m.cputype==RYZ_CPU_TYPE_ARM64?"arm64":"amd64",m.virtual_span);
    workprint(" dylibs=%d strong=%d weak=%d reexport=%d objc_classes=%d initializers=%d tls=%d chained=%d",
        (int)m.dylib_total,(int)m.dylib_strong,(int)m.dylib_weak,(int)m.dylib_reexport,
        (int)m.objc_classes,(int)m.mod_init_funcs,(int)m.has_tls,(int)m.has_chained_fixups);
    workprint(" metadata_bytes=%d check=metadata execution=off signature=unverified\n",(int)cache->bytes);
    return 0;
}

static char*
k10inspect(WorkImage *w)
{
    K10Cache *cache;
    K10Input in;
    char *err;
    unsigned char magic[4];

    if(fat_select(w->fd,w->bytes,~0U,&w->base,&w->bytes)<0)
        return "invalid or unsupported universal Mach-O";
    cache=malloc(sizeof *cache);
    if(!cache)return "metadata allocation failed";
    memset(cache,0,sizeof *cache);
    cache->image=w;
    in.context=cache;
    in.read=k10read;
    in.size=w->bytes;
    in.bytes=0;
    err="expected PE32+ or Mach-O64";
    if(k10get(&in,0,magic,4)){
        if(dword(magic)==RYZ_MH_MAGIC_64)err=k10macos(&in,cache);
        else if(!w->bundle && !w->base && word(magic)==0x5a4d)err=k10windows(&in,cache);
    }
    free(cache);
    return err;
}
