/* SPDX-License-Identifier: GPL-3.0-only */
/* Complete little-endian display lists. The app never supplies host pointers.
 * Validate lengths, operands and raster work for the whole frame before commit. */
#ifdef RYZ_PLAN9
#include <u.h>
#include <libc.h>
#else
#include <stdlib.h>
#endif
#include "surface.h"

static unsigned
get32(const unsigned char *p)
{
    return p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24;
}

static int
signed16(unsigned a)
{
    return (int)(a&32767)-(int)(a&32768);
}

static void
pixel(Surface *s,int x,int y,unsigned color)
{
    unsigned char *p;
    unsigned a=color>>24,ia=255-a;

    if(x<0 || x>=s->width || y<0 || y>=s->height || !a)return;
    p=s->rgb+3*(y*s->width+x);
    if(a==255){
        p[0]=color>>16;
        p[1]=color>>8;
        p[2]=color;
    }else{
        p[0]=(a*((color>>16)&255)+ia*p[0]+127)/255;
        p[1]=(a*((color>>8)&255)+ia*p[1]+127)/255;
        p[2]=(a*(color&255)+ia*p[2]+127)/255;
    }
}

static void
rectangle(Surface *s,int x,int y,int w,int h,int r,unsigned color)
{
    int i,j,dx,dy;
    for(j=0;j<h;j++){
        if(j+y<0 || j+y>=s->height)continue;
        dy=j<r?r-1-j:j>=h-r?j-h+r:0;
        for(i=0;i<w;i++){
            if(r && dy){
                dx=i<r?r-1-i:i>=w-r?i-w+r:0;
                if(dx*dx+dy*dy>r*r)continue;
            }
            pixel(s,x+i,y+j,color);
        }
    }
}

static void
segment(Surface *s,int x,int y,int u,int v,unsigned color)
{
    int dx=abs(u-x),dy=-abs(v-y),sx=x<u?1:-1,sy=y<v?1:-1,e=dx+dy,t;
    for(;;){
        pixel(s,x,y,color);
        if(x==u && y==v)return;
        t=e*2;
        if(t>=dy){e+=dy;x+=sx;}
        if(t<=dx){e+=dx;y+=sy;}
    }
}

/* Five-bit rows, top to bottom. Lowercase folds to the compact capitals. */
static const unsigned char letters[][7]={
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {15,16,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
    {7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,17,25,21,19,17,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14},{0,0,0,31,0,0,0},{1,1,2,4,8,16,16},
    {0,0,0,0,0,6,6},{0,4,4,31,4,4,0},{0,4,4,0,4,4,0},
    {4,4,4,4,4,0,4},{14,17,1,2,4,0,4},{0,0,0,0,0,0,31}
};

static void
glyph(Surface *s,int x,int y,unsigned size,unsigned color,int ch)
{
    int i,j,k;
    if(ch==' ')return;
    if(ch>='a' && ch<='z')ch-='a'-'A';
    if(ch>='A' && ch<='Z')k=ch-'A';
    else if(ch>='0' && ch<='9')k=26+ch-'0';
    else switch(ch){
    case '-': k=36;break;
    case '/': k=37;break;
    case '.': k=38;break;
    case '+': k=39;break;
    case ':': k=40;break;
    case '!': k=41;break;
    case '_': k=43;break;
    default: k=42;
    }
    for(j=0;j<7;j++)
        for(i=0;i<5;i++)
            if(letters[k][j]&(16>>i))rectangle(s,x+i*(int)size,y+j*(int)size,size,size,0,color);
}

static int
walk(Surface *s,const unsigned char *p,unsigned n)
{
    unsigned op,wh,color,arg,w,h,cost,extra,i,work=0,count=0;
    int x,y,u,v;

    while(n){
        if(n<20 || ++count>2048)return 0;
        op=get32(p);
        x=signed16(get32(p+4));y=signed16(get32(p+4)>>16);
        wh=get32(p+8);w=wh&65535;h=wh>>16;
        color=get32(p+12);arg=get32(p+16);
        p+=20;n-=20;
        extra=0;
        switch(op){
        case 1:
            if(!w || !h || w>MaxWidth || h>MaxHeight || arg>w/2 || arg>h/2)return 0;
            cost=w*h;
            break;
        case 2:
            if(arg)return 0;
            u=signed16(w);
            v=signed16(h);
            cost=1+abs(x-u)+abs(y-v);
            break;
        case 3:
            if(!w || w>255 || !h || h>8 || arg)return 0;
            extra=(w+3)&~3U;
            if(extra>n)return 0;
            for(i=0;i<w;i++)if(p[i]<32 || p[i]>126)return 0;
            cost=w*h*h*35;
            break;
        case 4:
            if(!w || !h || w>MaxWidth || h>MaxHeight || !arg || arg>32 || color)return 0;
            extra=w*h*4;
            if(extra>n)return 0;
            cost=w*h*arg*arg;
            break;
        default:
            return 0;
        }
        if(cost>MaxWork-work)return 0;
        work+=cost;
        if(s)switch(op){
        case 1:
            rectangle(s,x,y,w,h,arg,color);
            break;
        case 2:
            segment(s,x,y,signed16(w),signed16(h),color);
            break;
        case 3:
            for(i=0;i<w;i++)glyph(s,x+(int)(6*h*i),y,h,color,p[i]);
            break;
        case 4:
            for(i=0;i<w*h;i++)
                rectangle(s,x+(int)((i%w)*arg),y+(int)((i/w)*arg),arg,arg,0,get32(p+4*i));
            break;
        }
        p+=extra;n-=extra;
    }
    return 1;
}

int
render(Surface *s,const unsigned char *buf,unsigned n)
{
    unsigned w,h,bg,i;
    unsigned char *p;

    if(!s || !buf || n<16 || n>MaxFrame || n%4 || get32(buf)!=0x315a5952U)return 0;
    w=get32(buf+4);h=get32(buf+8);bg=get32(buf+12);
    if(!w || !h || w>MaxWidth || h>MaxHeight || (bg>>24)!=255 ||
       !walk(0,buf+16,n-16))return 0;
    if(!s->rgb || (unsigned)s->width!=w || (unsigned)s->height!=h){
        p=malloc(w*h*3);
        if(!p)return 0;
        free(s->rgb);
        s->rgb=p;
        s->width=w;
        s->height=h;
    }
    p=s->rgb;
    for(i=0;i<w*h;i++){
        *p++=bg>>16;
        *p++=bg>>8;
        *p++=bg;
    }
    walk(s,buf+16,n-16);
    s->frames++;
    return 1;
}
