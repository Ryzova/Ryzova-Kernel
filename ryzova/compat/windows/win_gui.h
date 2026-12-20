/* SPDX-License-Identifier: GPL-3.0-only */
/* Imported calls are bound to the original PE import names, never names
 * read from mutable guest memory. A single interpreter runs one PE. */
#ifdef CW_PLAN9
#include <ryzw11.h>
#else
#include "../../../sys/include/ryzw11.h"
#endif
enum { WinHandle=0x101, WinDC=0x102, WinBrush=0x200, WinBrushCount=32 };
typedef struct WinGui WinGui;
struct WinGui {
    CwMachine *owner;
    char dll[CW_MAX_IMPORTS][64], name[CW_MAX_IMPORTS][128];
    unsigned char cmd[CW_COMMAND_UNITS+8];
    unsigned brushes[WinBrushCount], pen, text;
    uint64_t proc;
    int paint, destroy, quit, code, x, y, live;
};
static WinGui wg;

void
cw_gui_attach(CwMachine *m,const unsigned char *file)
{
    unsigned i,j;
    memset(&wg,0,sizeof wg);
    memset(&canvas,0,sizeof canvas);
    wg.owner=m;
    for(i=0;i<m->plan.import_count;i++){
        if(!cw_import_label(file,&m->plan,i+1,wg.dll[i],wg.name[i]))continue;
        for(j=0;wg.dll[i][j];j++)
            if(wg.dll[i][j]>='A' && wg.dll[i][j]<='Z')wg.dll[i][j]+='a'-'A';
    }
}

static unsigned
winrgb(unsigned c)
{
    return ((c&255)<<16)|(c&0xff00)|((c>>16)&255);
}

static void
winput(unsigned char *p,uint64_t v)
{
    put32(p,(unsigned)v);put32(p+4,(unsigned)(v>>32));
}

/* Dispatch is a guest tail call, reusing the checked return address and
 * Win64 shadow space. No host function pointer comes from the application. */
static int
winproc(CwMachine *m,unsigned message,uint64_t key,uint64_t data)
{
    if(!wg.live || !cw_memory(m,wg.proc,1,CW_X))return CW_ABI;
    m->r[1]=WinHandle;m->r[2]=message;m->r[8]=key;m->r[9]=data;
    m->ip=wg.proc;
    return CW_OK;
}

static int
winmsg(unsigned char *msg)
{
    int ev,kind;
    unsigned type,data=0,key=0;
    memset(msg,0,48);
    if(wg.quit){put32(msg+8,18);put32(msg+16,wg.code);return 0;}
    if(wg.destroy){
        wg.destroy=0;type=2;
    }else if(wg.paint){
        wg.paint=0;type=15;
    }else{
        ev=w11next(cw_present);
        if(ev<0)return -1;
        kind=ev>>24;
        if(!kind)type=16;
        else if(kind==1){type=256;key=ev&0x1fffff;if(key>='a' && key<='z')key-=32;}
        else{
            type=kind==2?513:kind==3?516:kind==4?519:kind==5?514:kind==6?5:512;
            data=(ev&4095)|(((ev>>12)&4095)<<16);
            put32(msg+36,ev&4095);put32(msg+40,(ev>>12)&4095);
        }
    }
    winput(msg,WinHandle);put32(msg+8,type);put32(msg+16,key);put32(msg+24,data);
    return 1;
}

static int
winapi(CwMachine *m,unsigned slot)
{
    char *dll=wg.dll[slot],*name=wg.name[slot];
    unsigned char *p,*frame;
    unsigned i,n,j;
    int rc,x,y,w,h;
    uint64_t result=1,ret,sp=m->r[4],a=m->r[1],b=m->r[2],c=m->r[8],d=m->r[9];
    if(wg.owner!=m || (sp&15)!=8 || sp<m->stack_base || sp-m->stack_base>CW_STACK-40 ||
       !(frame=cw_memory(m,sp,40,CW_R)) || !cw_memory(m,sp+8,32,CW_W))return CW_ABI;
    ret=get64(frame);
#define IS(s) (!strcmp(name,s))
#define BOTH(s) (IS(s "W") || IS(s "A"))
    if(!strcmp(dll,"user32.dll")){
        if(BOTH("RegisterClass") || BOTH("RegisterClassEx")){
            n=BOTH("RegisterClass")?72:80;
            p=cw_memory(m,a,n,CW_R);
            if(!p || wg.live || !cw_memory(m,get64(p+8),1,CW_X))return CW_ABI;
            wg.proc=get64(p+8);
        }else if(BOTH("CreateWindowEx")){
            p=cw_memory(m,sp+40,64,CW_R);
            if(!wg.proc || wg.live || !p || get64(p+32) ||
               !w11open((int)get64(p+16),(int)get64(p+24),0xffffff))return CW_API;
            wg.paint=wg.live=1;
            result=WinHandle;
        }else if(IS("ShowWindow") || BOTH("SetWindowText")){
            if(a!=WinHandle || !wg.live)return CW_API;
        }else if(IS("InvalidateRect")){
            if(a!=WinHandle)return CW_API;
            wg.paint=1;
        }else if(IS("UpdateWindow")){
            if(a!=WinHandle)return CW_API;
            if(wg.paint){wg.paint=0;return winproc(m,15,0,0);}
        }else if(BOTH("GetMessage")){
            p=cw_memory(m,a,48,CW_W);
            if(!p || (b && b!=WinHandle) || c || d)return CW_API;
            rc=winmsg(p);
            if(rc<0)return CW_API;
            result=rc;
        }else if(IS("TranslateMessage") || BOTH("DispatchMessage")){
            p=cw_memory(m,a,48,CW_R);
            if(!p || get64(p)!=WinHandle)return CW_API;
            if(!IS("TranslateMessage"))return winproc(m,(unsigned)get64(p+8),get64(p+16),get64(p+24));
            result=0;
        }else if(BOTH("DefWindowProc")){
            if(a!=WinHandle)return CW_API;
            if(b==16)wg.destroy=1;
            result=0;
        }else if(IS("DestroyWindow")){
            if(a!=WinHandle)return CW_API;
            wg.destroy=1;
        }else if(IS("PostQuitMessage")){
            wg.quit=1;wg.code=(int)a;
        }else if(IS("GetClientRect") || IS("BeginPaint")){
            n=IS("BeginPaint")?72:16;
            if(a!=WinHandle || !(p=cw_memory(m,b,n,CW_W)))return CW_MEMORY;
            memset(p,0,n);
            if(n==72){winput(p,WinDC);p+=12;result=WinDC;}
            put32(p+8,canvas.width);put32(p+12,canvas.height);
        }else if(IS("EndPaint") || IS("ReleaseDC") || IS("GetDC")){
            if(a!=WinHandle)return CW_API;
            if(IS("GetDC"))result=WinDC;
        }else if(IS("FillRect")){
            p=cw_memory(m,b,16,CW_R);
            if(a!=WinDC || !p || c<WinBrush || c>=WinBrush+WinBrushCount || !wg.brushes[c-WinBrush])return CW_API;
            x=(int)get64(p);y=(int)get64(p+4);
            w=(int)get64(p+8);h=(int)(get64(p+8)>>32);
            if(x< -32768 || y< -32768 || x>32767 || y>32767 || w< -32768 || h< -32768 ||
               w>32767 || h>32767 || !w11box(x,y,w-x,h-y,wg.brushes[c-WinBrush]))return CW_API;
        }else return CW_UNIMPLEMENTED;
    }else if(!strcmp(dll,"gdi32.dll")){
        if(IS("CreateSolidBrush")){
            for(i=0;i<WinBrushCount && wg.brushes[i];i++);
            if(i==WinBrushCount)return CW_API;
            wg.brushes[i]=winrgb((unsigned)a)|0xff000000U;result=WinBrush+i;
        }else if(IS("DeleteObject")){
            if(a<WinBrush || a>=WinBrush+WinBrushCount || !wg.brushes[a-WinBrush])return CW_API;
            wg.brushes[a-WinBrush]=0;
        }else if(a!=WinDC)return CW_UNIMPLEMENTED;
        else if(IS("SetTextColor")){result=winrgb(wg.text);wg.text=winrgb((unsigned)b);}
        else if(IS("SetDCPenColor")){result=winrgb(wg.pen);wg.pen=winrgb((unsigned)b);}
        else if(IS("MoveToEx") || IS("LineTo")){
            if(IS("MoveToEx") && d){
                if(!(p=cw_memory(m,d,8,CW_W)))return CW_MEMORY;
                put32(p,wg.x);put32(p+4,wg.y);
            }
            if(IS("LineTo") && !w11line(wg.x,wg.y,(int)b,(int)c,wg.pen))return CW_API;
            wg.x=(int)b;wg.y=(int)c;
        }else if(BOTH("TextOut")){
            if(!(p=cw_memory(m,sp+40,4,CW_R)))return CW_ABI;
            n=p[0];j=IS("TextOutW")?2:1;
            if(p[1] || p[2] || p[3] || !w11text((int)b,(int)c,cw_memory(m,d,n*j,CW_R),n,j,wg.text))return CW_API;
        }else return CW_UNIMPLEMENTED;
    }else if(!strcmp(dll,"kernel32.dll") && BOTH("GetStartupInfo")){
        if(!(p=cw_memory(m,a,104,CW_W)))return CW_MEMORY;
        memset(p,0,104);put32(p,104);p[64]=1;
    }else if(!strcmp(dll,"api-ms-win-crt-runtime-l1-1-0.dll") && IS("__p__acmdln")){
        result=m->services->command_base+49152;
        winput(wg.cmd,result+8);
        for(i=0;i<CW_COMMAND_UNITS;i++){
            if(m->services->launch.command_line[i]>127)return CW_API;
            wg.cmd[8+i]=(unsigned char)m->services->launch.command_line[i];
            if(!wg.cmd[8+i])break;
        }
    }else if(!strcmp(dll,"api-ms-win-crt-multibyte-l1-1-0.dll") && IS("_ismbblead")){
        result=0;
    }else return CW_UNIMPLEMENTED;
#undef BOTH
#undef IS
    m->r[0]=result;m->r[4]+=8;
    if(ret>=CW_TLS_RETURN)return cw_bootstrap_return(m,ret,sp);
    m->ip=ret;
    return CW_OK;
}
