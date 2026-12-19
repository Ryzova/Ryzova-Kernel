/* SPDX-License-Identifier: GPL-3.0-only */
/* Small ELF64 dynamic binding profile for Xlib programs. Addresses stay in
 * guest memory. There is no host ELF linker, X connection or library path. */
#ifdef RYZ_PLAN9
#include <ryzw11.h>
#else
#include "../../../sys/include/ryzw11.h"
#endif
enum { XSlots=128, XRoot=1, XWindow=2, XPen=3, XTcb=1024 };
static struct {
    RyzLinuxMemory *owner;
    uint64_t display;
    unsigned mask,background,count;
    int expose,live,opened,protocol;
    char symbol[XSlots][64];
} xs;

static uint64_t
xget(const unsigned char *p,unsigned n)
{
    uint64_t v=0;
    while(n)v=v*256+p[--n];
    return v;
}
static void
xput(unsigned char *p,uint64_t v,unsigned n)
{
    while(n--){*p++=(unsigned char)v;v>>=8;}
}
static unsigned char *
xmem(RyzLinuxMemory *m,uint64_t address,unsigned n,unsigned rights)
{
    if(!m->bytes || !n || !ryz_memory_access(m,address,n,rights))return NULL;
    return m->bytes+(size_t)(address-m->base);
}
static int
xname(const unsigned char *strings,unsigned bytes,uint64_t at,char *name)
{
    unsigned n;
    if(at>=bytes)return 0;
    for(n=0;n<64 && at+n<bytes;n++){
        name[n]=(char)strings[at+n];
        if(!name[n])return n!=0;
    }
    return 0;
}

/* Validate the dynamic table, both RELA lists and all writable targets
 * before committing any relocation. Only libX11 and libc are admitted. */
static int
xlink(RyzLinuxMemory *m,const unsigned char *image,uint64_t bias)
{
    const unsigned char *ph,*dyn=NULL,*str,*rel,*sym;
    unsigned char *page;
    unsigned char *slot[XSlots];
    uint64_t values[XSlots];
    uint64_t tags[32],needed[2],nbytes=0,tag,value,info,offset,idx,add;
    unsigned i,j,k,n=0,nlib=0,hasx=0;
    char name[64];
    memset(tags,0,sizeof tags);
    memset(&xs,0,sizeof xs);
    /* Program headers and PT_DYNAMIC file spans were checked by elf64.c. */
    ph=image+(size_t)xget(image+32,8);
    for(i=0;i<xget(image+56,2);i++,ph+=56){
        if(xget(ph,4)==7)return 0;
        if(xget(ph,4)!=2)continue;
        if(dyn)return 0;
        nbytes=xget(ph+32,8);
        dyn=image+(size_t)xget(ph+8,8);
    }
    if(!dyn || !nbytes || nbytes%16 || nbytes>4096)return 0;
    for(i=0;i<nbytes;i+=16){
        tag=xget(dyn+i,8);value=xget(dyn+i+8,8);
        if(!tag)break;
        if(tag==1){
            if(nlib>=2)return 0;
            needed[nlib++]=value;
        }else if(tag==17 || tag==18 || tag==19 || tag==22 || tag==35 || tag==36 || tag==37)return 0;
        else if(tag<32)tags[tag]=value;
    }
    if(i==nbytes || !tags[5] || !tags[6] || !tags[10] || tags[10]>65536 ||
       tags[11]!=24 || (tags[8] && tags[9]!=24) || (tags[2] && tags[20]!=7) ||
       tags[5]>UINT64_MAX-bias || tags[6]>UINT64_MAX-bias)return 0;
    str=xmem(m,bias+tags[5],(unsigned)tags[10],RYZ_READ);
    if(!str)return 0;
    for(i=0;i<nlib;i++){
        if(!xname(str,(unsigned)tags[10],needed[i],name))return 0;
        if(!strcmp(name,"libX11.so.6"))hasx++;
        else if(strcmp(name,"libc.so.6"))return 0;
    }
    if(hasx!=1)return 0;
    for(k=0;k<2;k++){
        offset=tags[k?23:7];nbytes=tags[k?2:8];
        if(!nbytes)continue;
        if(!offset || offset>UINT64_MAX-bias || nbytes%24 || nbytes>24*XSlots)return 0;
        rel=xmem(m,bias+offset,(unsigned)nbytes,RYZ_READ);
        if(!rel)return 0;
        for(i=0;i<nbytes;i+=24){
            offset=xget(rel+i,8);info=xget(rel+i+8,8);add=xget(rel+i+16,8);
            idx=info>>32;
            if(n>=XSlots || offset%8 || offset>UINT64_MAX-bias ||
               !(slot[n]=xmem(m,bias+offset,8,RYZ_WRITE)))return 0;
            for(j=0;j<n;j++)if(slot[j]==slot[n])return 0;
            if(info==8 && !k){
                if(add>UINT64_MAX-bias || !xmem(m,bias+add,1,RYZ_READ))return 0;
                values[n]=bias+add;
            }else{
                if(!idx || idx>4096 || add || ((unsigned)info!=6 && (unsigned)info!=7) ||
                   tags[6]+bias>UINT64_MAX-idx*24)return 0;
                sym=xmem(m,bias+tags[6]+idx*24,24,RYZ_READ);
                if(!sym || xget(sym+6,2) || !xname(str,(unsigned)tags[10],xget(sym,4),xs.symbol[n]))return 0;
                if(xs.symbol[n][0]=='X' || !strcmp(xs.symbol[n],"__libc_start_main") ||
                   !strcmp(xs.symbol[n],"__stack_chk_fail"))
                    values[n]=RYZ_X11_BASE+16*(n+1);
                else if((sym[4]>>4)==2){values[n]=0;xs.symbol[n][0]=0;}
                else return 0;
            }
            n++;
        }
    }
    if(!n || m->heap>m->stack-RYZ_PAGE*2 || m->heap<m->base || m->heap%RYZ_PAGE)return 0;
    xs.display=m->heap;
    m->pages[(m->heap-m->base)/RYZ_PAGE]=RYZ_MAP|RYZ_READ;
    page=m->bytes+(size_t)(m->heap-m->base);
    m->heap+=RYZ_PAGE;m->brk=m->heap;
    /* A private, read-only thread pointer with the AMD64 libc guard.
     * A failed stack check always stops the interpreter. */
    xput(page+XTcb,xs.display+XTcb,8);
    xput(page+XTcb+16,xs.display+XTcb,8);
    if(ryz_world_random(m->world,page+XTcb+40,16)!=16)return 0;
    page[XTcb+40]=0;
    /* Read-only LP64 Display and Screen prefix for common Xlib macros. */
    xput(page+228,1,4);xput(page+232,xs.display+512,8);
    page+=512;
    xput(page+8,xs.display,8);xput(page+16,XRoot,8);
    xput(page+24,1280,4);xput(page+28,800,4);xput(page+56,24,4);
    xput(page+72,XPen,8);xput(page+88,0xffffff,8);
    for(i=0;i<n;i++)xput(slot[i],values[i],8);
    xs.count=n;xs.owner=m;
    return 1;
}

static int
xevent(unsigned char *p)
{
    int ev,kind,type=12;
    unsigned x=0,y=0,detail=0;
    if(xs.expose)xs.expose=0;
    else for(;;){
        ev=w11next(ryz_linux_present);
        if(ev<0)return 0;
        kind=ev>>24;
        if(!kind){type=xs.protocol?33:17;break;}
        if(kind==1 && (xs.mask&1)){type=2;detail=ev&0x1fffff;break;}
        if(kind>=2 && kind<=5 && (xs.mask&(kind==5?8:4))){
            type=kind==5?5:4;detail=kind==3?3:kind==4?2:1;
            x=ev&4095;y=(ev>>12)&4095;break;
        }
        if(kind==6)break;
    }
    memset(p,0,192);
    xput(p,type,4);xput(p+24,xs.display,8);xput(p+32,XWindow,8);
    if(type==12){xput(p+48,canvas.width,4);xput(p+52,canvas.height,4);}
    else if(type==17)xput(p+40,XWindow,8);
    else if(type==33){xput(p+40,4,8);xput(p+48,32,4);xput(p+56,5,8);}
    else{
        xput(p+40,XRoot,8);
        xput(p+64,x,4);xput(p+68,y,4);xput(p+72,x,4);xput(p+76,y,4);
        xput(p+84,detail,4);xput(p+88,1,4);
    }
    return 1;
}

static int
xcall(RyzCpu *cpu)
{
    uint64_t a=cpu->r[7],b=cpu->r[6],c=cpu->r[2],d=cpu->r[1],e=cpu->r[8],f=cpu->r[9];
    uint64_t sp=cpu->r[4],token=cpu->ip-RYZ_X11_BASE,result=1,ret;
    RyzLinuxMemory *m=cpu->m;
    unsigned char *stack,*p;
    const char *name;
    unsigned size;
    if(m!=xs.owner || !ryz_linux_present || token%16 || token>16*xs.count)return RYZ_VM_MAP_ERROR;
    if(!token){
        cpu->p->exited=1;cpu->p->exit_status=(uint8_t)cpu->r[0];
        return RYZ_VM_OK;
    }
    name=xs.symbol[token/16-1];
    if((sp&15)!=8 || !(stack=xmem(m,sp,8,RYZ_READ)))return RYZ_VM_MAP_ERROR;
    ret=xget(stack,8);
#define XI(s) (!strcmp(name,s))
    if(XI("__stack_chk_fail"))return RYZ_VM_BAD_INPUT;
    if(XI("__libc_start_main")){
        if(!xmem(m,a,1,RYZ_EXEC) || !xmem(m,sp,8,RYZ_WRITE) || b>RYZ_PROCESS_ARGS)return RYZ_VM_MAP_ERROR;
        cpu->fsbase=xs.display+XTcb;
        xput(stack,RYZ_X11_BASE,8);
        cpu->r[7]=b;cpu->r[6]=c;cpu->r[2]=c+(b+1)*8;cpu->ip=a;
        return RYZ_VM_OK;
    }
    if(XI("XOpenDisplay")){
        if(xs.opened || a)return RYZ_VM_BAD_INPUT;
        xs.opened=1;result=xs.display;
    }else if(XI("XLookupKeysym") && xs.opened){
        p=xmem(m,a,96,RYZ_READ);
        if(!p || xget(p,4)!=2 || xget(p+24,8)!=xs.display || b)return RYZ_VM_BAD_INPUT;
        result=xget(p+84,4);
    }else if(!xs.opened || a!=xs.display)return RYZ_VM_BAD_INPUT;
    else if(XI("XInternAtom")){
        p=xmem(m,b,13,RYZ_READ);
        if(p && !memcmp(p,"WM_PROTOCOLS",13))result=4;
        else if((p=xmem(m,b,17,RYZ_READ)) && !memcmp(p,"WM_DELETE_WINDOW",17))result=5;
        else return RYZ_VM_BAD_INPUT;
    }else if(XI("XSetWMProtocols")){
        if(b!=XWindow || d!=1 || !(p=xmem(m,c,8,RYZ_READ)) || xget(p,8)!=5)return RYZ_VM_BAD_INPUT;
        xs.protocol=1;
    }
    else if(XI("XDefaultRootWindow") || XI("XRootWindow"))result=XRoot;
    else if(XI("XDefaultScreen") || XI("XBlackPixel") || XI("XPending"))result=XI("XPending")?xs.expose:0;
    else if(XI("XWhitePixel"))result=0xffffff;
    else if(XI("XDisplayWidth"))result=1280;
    else if(XI("XDisplayHeight"))result=800;
    else if(XI("XCreateSimpleWindow")){
        if(xs.live || b!=XRoot || !(stack=xmem(m,sp,32,RYZ_READ)))return RYZ_VM_BAD_INPUT;
        xs.background=(unsigned)xget(stack+24,8);
        if(!w11open((int)e,(int)f,xs.background))return RYZ_VM_BAD_INPUT;
        xs.live=1;result=XWindow;
    }else if(XI("XCreateGC") || XI("XDefaultGC")){
        if(XI("XCreateGC") && c)return RYZ_VM_BAD_INPUT;
        result=XPen;
    }else if(XI("XSelectInput"))xs.mask=(unsigned)c;
    else if(XI("XMapWindow") || XI("XMapRaised"))xs.expose=1;
    else if(XI("XNextEvent")){
        p=xmem(m,b,192,RYZ_WRITE);
        if(!xs.live || !p || !xevent(p))return RYZ_VM_MAP_ERROR;
        result=0;
    }else if(XI("XSetForeground") && b==XPen)canvas.color=(unsigned)c;
    else if(XI("XSetBackground") && b==XPen)xs.background=(unsigned)c;
    else if(XI("XClearWindow")){
        if(!w11box(0,0,canvas.width,canvas.height,xs.background))return RYZ_VM_BAD_INPUT;
    }else if(XI("XFillRectangle") || XI("XDrawLine") || XI("XDrawString")){
        if(b!=XWindow || c!=XPen || !(stack=xmem(m,sp,16,RYZ_READ)))return RYZ_VM_MAP_ERROR;
        size=(unsigned)xget(stack+8,4);
        if(XI("XFillRectangle")){
            if(!w11box((int)d,(int)e,(int)f,(int)size,canvas.color))return RYZ_VM_BAD_INPUT;
        }else if(XI("XDrawLine")){
            if(!w11line((int)d,(int)e,(int)f,(int)size,canvas.color))return RYZ_VM_BAD_INPUT;
        }else if(size>255 || (int)e< -32760 || !w11text((int)d,(int)e-7,xmem(m,f,size,RYZ_READ),size,1,canvas.color))return RYZ_VM_BAD_INPUT;
    }else if(XI("XDestroyWindow"))xs.live=0;
    else if(XI("XCloseDisplay")){
        if(canvas.dirty && !canvas.closed && w11next(ryz_linux_present)<0)return RYZ_VM_BAD_INPUT;
        xs.opened=0;result=0;
    }else if(XI("XStoreName") || XI("XFlush") || XI("XSync") || XI("XFreeGC"))result=1;
    else return RYZ_VM_SYSCALL_UNSUPPORTED;
#undef XI
    cpu->r[0]=result;cpu->ip=ret;cpu->r[4]+=8;
    return RYZ_VM_OK;
}

static void
x11enable(void)
{
    ryz_x11_load=xlink;
    ryz_x11_call=xcall;
}
