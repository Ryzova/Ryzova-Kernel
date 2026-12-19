/* SPDX-License-Identifier: GPL-3.0-only */
/* W10 version 1. Build for an AMD64 Compact target, launched with --gui.
 * The display call is an emulated instruction, never a native OS syscall. */
#ifndef RYZ_GUI_SDK
#define RYZ_GUI_SDK
#define RZ_MAGIC 0x315a5952u
#define RZ_KIND(e) ((e)>>24)
#define RZ_X(e) ((e)&4095u)
#define RZ_Y(e) (((e)>>12)&4095u)
#define RZ_KEY(e) ((e)&0x1fffffu)
enum { RzClose, RzKey, RzLeft, RzRight, RzMiddle, RzUp, RzResize, RzMove };
typedef struct {
    unsigned *data,used,capacity;
    int error;
} RzFrame;

static inline void rz_begin(RzFrame *f,unsigned *buf,unsigned words,unsigned w,unsigned h,unsigned bg)
{
    f->data=buf;
    f->capacity=words>16384?16384:words;
    f->used=4;
    f->error=!buf || words<4 || !w || !h || w>1280 || h>800;
    if(f->error)return;
    buf[0]=RZ_MAGIC;
    buf[1]=w;
    buf[2]=h;
    buf[3]=bg;
}
static inline unsigned *rz_command(RzFrame *f,unsigned op,int x,int y,unsigned a,unsigned b,
                                   unsigned argb,unsigned arg,unsigned extra)
{
    unsigned *p;
    if(f->error || x< -32768 || x>32767 || y< -32768 || y>32767 || a>65535 || b>65535 ||
       extra>16384 || 5+extra>f->capacity-f->used){f->error=1;return 0;}
    p=f->data+f->used;
    f->used+=5+extra;
    p[0]=op;
    p[1]=((unsigned)x&65535u)|((unsigned)y<<16);
    p[2]=a|(b<<16);
    p[3]=argb;
    p[4]=arg;
    return p+5;
}
static inline void rz_box(RzFrame *f,int x,int y,unsigned w,unsigned h,unsigned radius,unsigned color)
{
    rz_command(f,1,x,y,w,h,color,radius,0);
}
static inline void rz_line(RzFrame *f,int x,int y,int x2,int y2,unsigned color)
{
    if(x2< -32768 || x2>32767 || y2< -32768 || y2>32767){f->error=1;return;}
    rz_command(f,2,x,y,(unsigned)x2&65535,(unsigned)y2&65535,color,0,0);
}
static inline void rz_text(RzFrame *f,int x,int y,unsigned size,unsigned color,const char *text)
{
    unsigned n=0,i;
    unsigned char *p;
    if(!text || size<1 || size>8){f->error=1;return;}
    while(n<256 && text[n])n++;
    if(!n || n==256){f->error=1;return;}
    p=(unsigned char *)rz_command(f,3,x,y,n,size,color,0,(n+3)/4);
    if(!p)return;
    for(i=0;i<n;i++)p[i]=(unsigned char)text[i];
    for(;i%4;i++)p[i]=0;
}
/* Row-major, non-premultiplied 0xAARRGGBB pixels, integer nearest-neighbor scale. */
static inline unsigned *rz_pixels(RzFrame *f,int x,int y,unsigned w,unsigned h,unsigned scale)
{
    if(!w || !h || h>16384 || w>16384/h || !scale || scale>32){f->error=1;return 0;}
    return rz_command(f,4,x,y,w,h,0,scale,w*h);
}
static inline unsigned rz_present(RzFrame *f)
{
    unsigned reply;
    if(f->error)return 0;
#ifdef RZ_HOST_PRESENT
    reply=RZ_HOST_PRESENT(f->data,f->used*4);
#else
    __asm__ volatile("int $0x72" : "=a"(reply) :
                     "a"(RZ_MAGIC),"D"(f->data),"S"((unsigned long long)f->used*4) : "memory","cc");
#endif
    return reply;
}
#endif
