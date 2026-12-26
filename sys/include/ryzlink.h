/* SPDX-License-Identifier: GPL-3.0-only */
/* K9. Bind explicit, fixed-base private PE images. File names from a guest
 * are lookup keys only. All addresses in the binding table are guest VAs. */
#ifndef RYZ_LINK_H
#define RYZ_LINK_H

enum {
    K9Libraries=4, K9Imports=2048, K9Exports=2048, K9Name=96,
    K9Pages=8, K9Reads=4096,
    /* One terminating null per dependency edge. */
    K9Slots=K9Imports+(K9Libraries+1)*K9Libraries
};
typedef struct K9Module K9Module;
typedef struct K9Link K9Link;
typedef struct K9Index K9Index;

struct K9Module {
    int fd;
    RyzMemWord length,base,end,iatfile;
    unsigned id,edges,first,slots;
    unsigned exports,exbytes,imports,imbytes,iat,iatbytes;
    unsigned start,symbols,ordinal;
    char name[K9Name];
    DemandImage image;
};
struct K9Link {
    K9Module files[K9Libraries+1];
    unsigned count,segments,imports,slots,reads,bytes,fills;
    PgSegment loads[RyzMemRegions];
    RyzMemWord targets[K9Slots];
};
/* Discard the name index and metadata cache before guest execution. */
struct K9Index {
    K9Link *link;
    unsigned used,next;
    unsigned order[K9Exports],seen[K9Exports];
    char names[K9Exports][K9Name];
    RyzMemWord va[K9Exports],tag[K9Pages];
    unsigned char page[K9Pages][PgSize];
};

static int
k9readfile(K9Module *m,RyzMemWord off,unsigned char *p,unsigned n)
{
    long got;

    if(off>m->length || n>m->length-off)return 0;
    while(n){
        got=pread(m->fd,p,n,off);
        if(got<=0)return 0;
        off+=got;
        p+=got;
        n-=got;
    }
    return 1;
}

/* Cache by file and byte offset, independent of the layout of guest pages. */
static unsigned char*
k9page(K9Index *x,K9Module *m,RyzMemWord off)
{
    K9Link *g=x->link;
    RyzMemWord key,at;
    unsigned i,n;

    if(off>=m->length)return 0;
    at=off-off%PgSize;
    key=((RyzMemWord)(m->id+1)<<32)|at;
    for(i=0;i<K9Pages;i++)if(x->tag[i]==key)return x->page[i];
    if(g->reads>=K9Reads)return 0;
    i=x->next++%K9Pages;
    n=m->length-at<PgSize?(unsigned)(m->length-at):PgSize;
    if(!k9readfile(m,at,x->page[i],n))return 0;
    g->reads++;
    g->bytes+=n;
    x->tag[i]=key;
    return x->page[i];
}

/* Only backed section bytes. Never interpret a header, a zero-fill tail,
 * executable instructions or an IAT slot as link metadata. */
static int
k9offset(K9Module *m,RyzMemWord rva,unsigned n,unsigned rights,RyzMemWord *off)
{
    unsigned i;
    RyzMemWord start;
    PgSegment *s;

    if(!n || rva>=m->end-m->base || n>m->end-m->base-rva)return 0;
    for(i=1;i<m->image.count;i++){
        s=&m->image.loads[i];
        start=s->address-m->base;
        if(rva<start || n>s->file_bytes || rva-start>s->file_bytes-n)continue;
        if((s->flags&(PgR|PgX))!=rights)return 0;
        *off=s->file_offset+(rva-start);
        return 1;
    }
    return 0;
}

static int
k9meta(K9Index *x,K9Module *m,RyzMemWord rva,unsigned char *p,unsigned n)
{
    RyzMemWord off;
    unsigned char *page;
    unsigned part;

    if((rva<(RyzMemWord)m->iat+m->iatbytes && m->iat<rva+n) ||
       !k9offset(m,rva,n,PgR,&off))return 0;
    while(n){
        page=k9page(x,m,off);
        if(!page)return 0;
        part=PgSize-off%PgSize;
        if(part>n)part=n;
        memmove(p,page+off%PgSize,part);
        p+=part;
        off+=part;
        n-=part;
    }
    return 1;
}

static int
k9string(K9Index *x,K9Module *m,RyzMemWord at,char *name)
{
    unsigned i;
    unsigned char c;

    for(i=0;i<K9Name;i++){
        if(!k9meta(x,m,at+i,&c,1))return 0;
        name[i]=c;
        if(!c)return i!=0;
        if(c<33 || c>126)return 0;
    }
    return 0;
}

static int
k9basename(char *name)
{
    unsigned i;
    char c;

    for(i=0;name[i];i++){
        c=name[i];
        if(c>='A' && c<='Z')c=name[i]=c+'a'-'A';
        if(!(c>='a' && c<='z') && !(c>='0' && c<='9') &&
           c!='_' && c!='-' && c!='.')return 0;
    }
    return i>4 && name[0]!='.' && !strcmp(name+i-4,".dll");
}

static int
k9exports(K9Index *x,K9Module *m,char *path)
{
    unsigned char h[40],b[4];
    unsigned i,n,rva;
    RyzMemWord functions,names,ordinals,off;
    char *p,*name,base[K9Name];

    for(p=path;*p;p++)if(*p=='/')path=p+1;
    if(strlen(path)>=K9Name)return 0;
    strcpy(base,path);
    if(!k9basename(base) || m->exbytes<40 ||
       !k9offset(m,m->exports,m->exbytes,PgR,&off) ||
       !k9meta(x,m,m->exports,h,40) || dm32(h) ||
       !k9string(x,m,dm32(h+12),m->name) || !k9basename(m->name) ||
       strcmp(base,m->name))return 0;
    for(i=1;i<m->id;i++)if(!strcmp(x->link->files[i].name,base))return 0;
    m->ordinal=dm32(h+16);
    n=dm32(h+20);
    if(!n || n>K9Exports-x->used || dm32(h+24)!=n ||
       !m->ordinal || m->ordinal>65536-n)return 0;
    functions=dm32(h+28);
    names=dm32(h+32);
    ordinals=dm32(h+36);
    m->start=x->used;
    m->symbols=n;
    /* Dense named exports, sorted as required by PE. Store targets in
     * ordinal order and keep the name-to-ordinal permutation separately. */
    for(i=0;i<n;i++){
        if(!k9meta(x,m,functions+4*i,b,4))return 0;
        rva=dm32(b);
        if((rva>=m->exports && rva-m->exports<m->exbytes) ||
           !k9offset(m,rva,1,PgR|PgX,&off))return 0;
        x->va[m->start+i]=m->base+rva;
        name=x->names[m->start+i];
        if(!k9meta(x,m,names+4*i,b,4) || !k9string(x,m,dm32(b),name) ||
           (i && strcmp(x->names[m->start+i-1],name)>=0) ||
           !k9meta(x,m,ordinals+2*i,b,2) || dm16(b)>=n ||
           x->seen[m->start+dm16(b)])return 0;
        x->seen[m->start+dm16(b)]=1;
        x->order[m->start+i]=m->start+dm16(b);
    }
    x->used+=n;
    return 1;
}

static RyzMemWord
k9resolve(K9Index *x,K9Module *m,K9Module *dep,RyzMemWord value)
{
    char name[K9Name];
    unsigned char hint[2];
    unsigned lo,hi,mid;
    int cmp;

    if(value>>63){
        if(value&0x7fffffffffff0000ULL)return 0;
        lo=(unsigned)value-dep->ordinal;
        return lo<dep->symbols?x->va[dep->start+lo]:0;
    }
    if(value>0xffffffffULL || (value&1) || !k9meta(x,m,value,hint,2) ||
       !k9string(x,m,value+2,name))return 0;
    lo=dep->start;
    hi=lo+dep->symbols;
    while(lo<hi){
        mid=(lo+hi)/2;
        cmp=strcmp(name,x->names[mid]);
        if(!cmp)return x->va[x->order[mid]];
        if(cmp<0)hi=mid;
        else lo=mid+1;
    }
    return 0;
}

static int
k9imports(K9Index *x,K9Module *m)
{
    K9Link *g=x->link;
    unsigned char h[20],b[8],*page;
    unsigned i,j;
    RyzMemWord list,slot,off,v,va;
    K9Module *dep;
    char name[K9Name];

    if(!m->imports)return !m->iat;
    if(m->imbytes<20 || !k9offset(m,m->imports,m->imbytes,PgR,&off))return 0;
    if(m->iat && (m->iat%8 || m->iatbytes%8 || m->iatbytes/8>K9Slots-g->slots ||
       !k9offset(m,m->iat,m->iatbytes,PgR,&m->iatfile)))return 0;
    m->first=g->slots;
    /* GNU ld includes the rest of .idata in the directory size. Scan only
     * the bounded descriptor prefix, including its mandatory null record. */
    for(i=0;i<=K9Libraries*20 && i+20<=m->imbytes;i+=20){
        if(!k9meta(x,m,(RyzMemWord)m->imports+i,h,20))return 0;
        list=dm32(h);
        if(!list){
            for(j=0;j<20;j++)if(h[j])return 0;
            return (i || m->id) && m->slots*8==m->iatbytes;
        }
        if(!m->iat || list%8 || dm32(h+4) || dm32(h+8) ||
           dm32(h+16)!=(RyzMemWord)m->iat+m->slots*8 ||
           !k9string(x,m,dm32(h+12),name) || !k9basename(name))return 0;
        for(j=1;j<g->count;j++)if(!strcmp(name,g->files[j].name))break;
        if(j==g->count || (m->edges&(1U<<j)))return 0;
        dep=&g->files[j];
        m->edges|=1U<<j;
        for(j=0;;j++){
            if(m->slots>=m->iatbytes/8 || !k9meta(x,m,list+8*j,b,8))return 0;
            v=dm64(b);
            /* Raw offsets and slots are 8-aligned. No slot straddles a page. */
            slot=m->iatfile+8*m->slots;
            page=k9page(x,m,slot);
            if(!page || dm64(page+slot%PgSize)!=v)return 0;
            m->slots++;
            g->slots++;
            if(!v){
                if(!j)return 0;
                break;
            }
            if(g->imports>=K9Imports || !(va=k9resolve(x,m,dep,v)))return 0;
            g->targets[g->slots-1]=va;
            g->imports++;
        }
    }
    return 0;
}

static int
k9open(K9Module *m,char *path)
{
#ifdef K9_PLAN9
    Dir *d;

    m->fd=open(path,OREAD);
    if(m->fd<0)return 0;
    d=dirfstat(m->fd);
    if(!d || (d->mode&DMDIR) || d->length<64){free(d);return 0;}
    m->length=d->length;
    free(d);
#else
    struct stat st;

    m->fd=open(path,O_RDONLY|O_NONBLOCK);
    if(m->fd<0 || fstat(m->fd,&st) || !S_ISREG(st.st_mode) || st.st_size<64)return 0;
    m->length=st.st_size;
#endif
    return 1;
}

static int
k9build(K9Index *x,unsigned n,char **paths)
{
    K9Link *g=x->link;
    K9Module *m,*prev;
    unsigned i,j;
    RyzMemWord total=0;
    unsigned char *h,*o;
    PgSegment *s;

    for(i=0;i<=n;i++){
        m=&g->files[i];
        m->id=i;
        g->count=i+1;
        if(i && !k9open(m,paths[i-1]))return 0;
        if(m->length>0x100000000ULL || !(h=k9page(x,m,0)) ||
           !dm_pe(&m->image,h,m->length,i?DmLibrary:DmClient))return 0;
        o=h+dm32(h+60)+24;
        m->base=dm64(o+24);
        m->end=m->base+dm32(o+56);
        total+=m->end-m->base;
        if(total>ryzmem_bytes(RyzMemMaxMiB) ||
           m->image.count>RyzMemRegions-g->segments)return 0;
        for(j=0;j<i;j++){
            prev=&g->files[j];
            if(m->base<prev->end && prev->base<m->end)return 0;
        }
        m->exports=dm32(o+112);
        m->exbytes=dm32(o+116);
        m->imports=dm32(o+120);
        m->imbytes=dm32(o+124);
        m->iat=dm32(o+208);
        m->iatbytes=dm32(o+212);
        if(i && !k9exports(x,m,paths[i-1]))return 0;
        for(j=0;j<m->image.count;j++){
            s=&g->loads[g->segments++];
            *s=m->image.loads[j];
            /* pg_fault adds offsets within this file, never to a host VA. */
            s->file_offset|=(RyzMemWord)i<<32;
        }
    }
    for(i=0;i<g->count;i++)if(!k9imports(x,&g->files[i]))return 0;
    /* Transitive closure. Refuse cycles and grants unreachable from the EXE. */
    for(i=1;i<g->count;i++)
        for(j=0;j<g->count;j++)
            if(g->files[j].edges&(1U<<i))g->files[j].edges|=g->files[i].edges;
    for(i=1;i<g->count;i++)if(g->files[i].edges&(1U<<i))return 0;
    return g->files[0].edges==(1U<<g->count)-2;
}

static void
k9drop(K9Link *g)
{
    unsigned i;

    if(!g)return;
    /* The caller owns the primary image descriptor. */
    for(i=1;i<g->count;i++)if(g->files[i].fd>=0)close(g->files[i].fd);
    free(g);
}

static K9Link*
k9plan(int fd,RyzMemWord length,unsigned n,char **paths)
{
    K9Link *g;
    K9Index *x;
    int ok;

    if(!n || n>K9Libraries)return 0;
    g=malloc(sizeof *g);
    x=malloc(sizeof *x);
    if(!g || !x){free(g);free(x);return 0;}
    memset(g,0,sizeof *g);
    memset(x,0,sizeof *x);
    g->files[0].fd=fd;
    g->files[0].length=length;
    x->link=g;
    ok=k9build(x,n,paths);
    free(x);
    if(ok)return g;
    k9drop(g);
    return 0;
}
#endif
