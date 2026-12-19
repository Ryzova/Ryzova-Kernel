/* SPDX-License-Identifier: GPL-3.0-only */
/* Parse from the descriptor in bounded reads. Never execute image metadata. */
enum { MaxDeps=64, DepLen=256, MaxGrants=16 };
typedef struct Dependencies Dependencies;
struct Dependencies {
    unsigned n;
    char interp[DepLen],name[MaxDeps][DepLen];
};
#define MuslName "ld-musl-x86_64.so.1"
static Offset
quad(unsigned char *p)
{
    return dword(p) | (Offset)dword(p+4)<<32;
}

static int
depstring(WorkImage *w, Offset off, Offset size, char *out)
{
    unsigned char b[DepLen];
    unsigned i, n;

    n=size>sizeof b?sizeof b:size;
    if(!n || !fetch(w,off,b,n))return 0;
    for(i=0;i<n;i++){
        out[i]=b[i];
        if(!b[i])return i>0;
        if(b[i]<32 || b[i]>=127)return 0;
    }
    return 0;
}

static int
elfdeps(WorkImage *w,Dependencies *d)
{
    unsigned char hdr[64],ph[32][56],buf[16],*p;
    unsigned i,n,done=0;
    Offset pos,len,off=0,size=0,str=0,sz=0,va,delta,needed[MaxDeps];

    if(!fetch(w,0,hdr,64))return 0;
    n=word(hdr+56);
    if(!n || n>32 || !fetch(w,quad(hdr+32),(unsigned char *)ph,n*56))return 0;
    for(i=0;i<n;i++){
        p=ph[i];
        pos=quad(p+8);
        len=quad(p+32);
        if(pos>w->bytes || len>w->bytes-pos)return 0;
        if(dword(p)==3){
            if(d->interp[0] || len>DepLen || !depstring(w,pos,len,d->interp)
               || strlen(d->interp)+1!=len)return 0;
        }else if(dword(p)==2){
            if(size || !len || len%16 || len>4096*16)return 0;
            off=pos;
            size=len;
        }
    }
    if(!size)return !d->interp[0];
    for(pos=0;pos<size;pos+=16){
        if(!fetch(w,off+pos,buf,16))return 0;
        if(!quad(buf)){done=1;break;}
        if(quad(buf)==1){
            if(d->n==MaxDeps)return 0;
            needed[d->n++]=quad(buf+8);
        }
        if(quad(buf)==5)str=quad(buf+8);
        if(quad(buf)==10)sz=quad(buf+8);
    }
    if(!done)return 0;
    if(!d->n)return 1;
    for(i=0;i<n;i++){
        p=ph[i];
        va=quad(p+16);
        len=quad(p+32);
        if(dword(p)!=1 || str<va || str-va>=len)continue;
        delta=str-va;
        if(!sz || sz>len-delta)return 0;
        off=quad(p+8)+delta;
        break;
    }
    if(i==n)return 0;
    for(i=0;i<d->n;i++)
        if(needed[i]>=sz || !depstring(w,off+needed[i],sz-needed[i],d->name[i]))return 0;
    return 1;
}

static int
peoffset(WorkImage *w,unsigned char *sec,unsigned count,unsigned addr,Offset *off,unsigned *left)
{
    unsigned i,va,raw,sz;
    for(i=0;i<count;i++,sec+=40){
        va=dword(sec+12);
        sz=dword(sec+16);
        raw=dword(sec+20);
        if(addr<va || addr-va>=sz)continue;
        if(raw>w->bytes || sz>w->bytes-raw)return 0;
        *off=(Offset)raw+(addr-va);
        *left=sz-(addr-va);
        return 1;
    }
    return 0;
}

static int
pedeps(WorkImage *w,Dependencies *d)
{
    unsigned char h[64],pe[24+128],sec[96*40],row[20];
    unsigned n,len,rva,bytes,left,i;
    Offset base,off,name;
    if(!fetch(w,0,h,64))return 0;
    base=dword(h+60);
    if(!fetch(w,base,pe,sizeof pe))return 0;
    n=word(pe+6);
    len=word(pe+20);
    if(n>96 || !fetch(w,base+24+len,sec,40*n))return 0;
    if(dword(pe+24+108)<2)return 1;
    if(len<128)return 0;
    rva=dword(pe+24+120);
    bytes=dword(pe+24+124);
    if(!rva && !bytes)return 1;
    if(!rva || !peoffset(w,sec,n,rva,&off,&left) || bytes>left)return 0;
    for(i=0;i<=MaxDeps && i*20+20<=bytes;i++){
        if(!fetch(w,off+i*20,row,20))return 0;
        if(!(quad(row)|quad(row+8)|dword(row+16)))return 1;
        if(d->n>=MaxDeps || !peoffset(w,sec,n,dword(row+12),&name,&left)
           || !depstring(w,name,left,d->name[d->n]))return 0;
        d->n++;
    }
    return 0;
}

static int
macdeps(WorkImage *w,Dependencies *d)
{
    unsigned char h[32];
    unsigned n,cmd,len,pos;
    Offset off=32,end;
    if(!fetch(w,0,h,32))return 0;
    n=dword(h+16);
    end=32+(Offset)dword(h+20);
    if(n>4096 || end>w->bytes)return 0;
    while(n--){
        if(end-off<8 || !fetch(w,off,h,8))return 0;
        cmd=dword(h)&0x7fffffff;
        len=dword(h+4);
        if(len<8 || len%8 || len>end-off)return 0;
        if(cmd==12 || cmd==24 || cmd==31 || cmd==32 || cmd==35 || cmd==14){
            if(len<12 || !fetch(w,off+8,h,4))return 0;
            pos=dword(h);
            if(pos<(cmd==14?12:24) || pos>=len)return 0;
            if(cmd==14){
                if(d->interp[0] || !depstring(w,off+pos,len-pos,d->interp))return 0;
            }else{
                if(d->n==MaxDeps || !depstring(w,off+pos,len-pos,d->name[d->n]))return 0;
                d->n++;
            }
        }
        off+=len;
    }
    return off==end;
}

static int
addlib(Dependencies *libs,char *s)
{
    unsigned i;
    char *p;
    if(!strcmp(s,"libc.so"))return 1;
    if(!*s || *s=='.' || *s=='-' || strlen(s)>100 || strstr(s,".."))return 0;
    for(p=s;*p;p++)
        if(!((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9')
             || *p=='.' || *p=='_' || *p=='-' || *p=='+'))return 0;
    for(i=0;i<libs->n;i++)if(!strcmp(s,libs->name[i]))return 1;
    if(libs->n==MaxGrants)return 0;
    strcpy(libs->name[libs->n++],s);
    return 1;
}

static int
library(WorkImage *w,char *dir,char *name)
{
    char path[1024];
    unsigned char hdr[20];
#ifdef RYZ_PLAN9
    Dir *d;
#else
    struct stat st;
#endif
    if(strlen(dir)+strlen(name)+2>sizeof path)return 0;
    strcpy(path,dir);
    strcat(path,"/");
    strcat(path,name);
    memset(w,0,sizeof *w);
#ifdef RYZ_PLAN9
    w->fd=open(path,OREAD);
    if(w->fd<0)return 0;
    d=dirfstat(w->fd);
    if(d && !(d->mode&DMDIR) && d->length>0)w->bytes=d->length;
    free(d);
#else
    w->fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(w->fd<0)return 0;
    if(!fstat(w->fd,&st) && S_ISREG(st.st_mode))w->bytes=st.st_size;
#endif
    if(w->bytes<=SmallImage && !inspect(w) && !strcmp(w->target,"linux") &&
       fetch(w,0,hdr,sizeof hdr) && word(hdr+16)==3)return 1;
    close(w->fd);
    return 0;
}

/* Breadth first, deduplicated, flat /lib grant set. Emit nothing on error. */
static char *
dependencies(WorkImage *w,char *dir,Dependencies **resolved)
{
    static Dependencies d,libs;
    WorkImage child;
    unsigned i,j;
    int ok;
    memset(&d,0,sizeof d);
    if(!strcmp(w->target,"linux"))ok=elfdeps(w,&d);
    else if(!strcmp(w->target,"windows"))ok=pedeps(w,&d);
    else ok=macdeps(w,&d);
    if(!ok)return "invalid or oversized dependency table";
    if(dir){
        if(!*dir || strcmp(w->target,"linux") || w->bytes>SmallImage ||
           strcmp(d.interp,"/lib/" MuslName))return "expected musl AMD64 executable";
        memset(&libs,0,sizeof libs);
        addlib(&libs,MuslName);
        for(i=0;i<d.n;i++)if(!addlib(&libs,d.name[i]))return "invalid library grant";
        for(i=0;i<libs.n;i++){
            if(!library(&child,dir,libs.name[i]))return "missing or invalid shared object";
            memset(&d,0,sizeof d);
            ok=elfdeps(&child,&d);
            close(child.fd);
            if(!ok || d.interp[0])return "invalid shared object metadata";
            for(j=0;j<d.n;j++)if(!addlib(&libs,d.name[j]))return "invalid transitive library";
        }
        if(resolved){*resolved=&libs;return 0;}
        for(i=0;i<libs.n;i++)workprint("%s\n",libs.name[i]);
    }else{
        if(d.interp[0])workprint("loader %s\n",d.interp);
        for(i=0;i<d.n;i++)workprint("need %s\n",d.name[i]);
        if(!d.n && !d.interp[0])workprint("%s\n","no declared dependencies");
    }
    return 0;
}
