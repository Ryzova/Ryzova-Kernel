/* SPDX-License-Identifier: GPL-3.0-only */
/* Each foreground interpreter has one private display list. Only validated
 * coordinates, colors and text cross the existing W10 pipe. */
#ifndef RYZ_W11_H
#define RYZ_W11_H
typedef struct W11Canvas W11Canvas;
struct W11Canvas {
    unsigned data[16384], used, color;
    int width, height, dirty, closed;
};
static W11Canvas canvas;

static int
w11open(int w,int h,unsigned bg)
{
    if(w<=0 || h<=0 || w>1280 || h>800)return 0;
    memset(&canvas,0,sizeof canvas);
    canvas.width=w;
    canvas.height=h;
    canvas.data[0]=0x315a5952U;
    canvas.data[1]=w;
    canvas.data[2]=h;
    canvas.data[3]=bg|0xff000000U;
    canvas.used=4;
    return 1;
}

static int
w11box(int x,int y,int w,int h,unsigned color)
{
    unsigned *p;
    if(!canvas.used || w<0 || h<0 || w>65535 || h>65535)return 0;
    if(!w || !h || x>=canvas.width || y>=canvas.height || x<=-w || y<=-h)return 1;
    if(x<0){w+=x;x=0;}
    if(y<0){h+=y;y=0;}
    if(w>canvas.width-x)w=canvas.width-x;
    if(h>canvas.height-y)h=canvas.height-y;
    if(!x && !y && w==canvas.width && h==canvas.height){
        canvas.data[3]=color|0xff000000U;
        canvas.used=4;
    }else{
        if(canvas.used>16384-5)return 0;
        p=canvas.data+canvas.used;
        p[0]=1;p[1]=x|(y<<16);p[2]=w|(h<<16);
        p[3]=color|0xff000000U;p[4]=0;
        canvas.used+=5;
    }
    canvas.dirty=1;
    return 1;
}

#ifndef W11_COCOA
static int
w11line(int x,int y,int u,int v,unsigned color)
{
    unsigned *p;
    if(!canvas.used || canvas.used>16384-5 || x< -32768 || x>32767 || y< -32768 ||
       y>32767 || u< -32768 || u>32767 || v< -32768 || v>32767)return 0;
    p=canvas.data+canvas.used;
    p[0]=2;p[1]=((unsigned)x&65535)|((unsigned)y<<16);
    p[2]=((unsigned)u&65535)|((unsigned)v<<16);
    p[3]=color|0xff000000U;p[4]=0;
    canvas.used+=5;
    canvas.dirty=1;
    return 1;
}

static int
w11text(int x,int y,const unsigned char *s,unsigned n,unsigned stride,unsigned color)
{
    unsigned *p,i,words;
    if(!canvas.used || !s || !n || n>255 || x< -32768 || x>32767 || y< -32768 || y>32767)return 0;
    words=(n+3)/4;
    if(canvas.used+5+words>16384)return 0;
    p=canvas.data+canvas.used;
    p[0]=3;p[1]=((unsigned)x&65535)|((unsigned)y<<16);p[2]=n|(1<<16);
    p[3]=color|0xff000000U;p[4]=0;
    memset(p+5,0,4*words);
    for(i=0;i<n;i++){
        if(s[i*stride]<32 || s[i*stride]>126 || (stride==2 && s[i*stride+1]))return 0;
        ((unsigned char *)(p+5))[i]=s[i*stride];
    }
    canvas.used+=5+words;
    canvas.dirty=1;
    return 1;
}
#endif

static int
w11next(int (*present)(const unsigned char *,unsigned int))
{
    int event;
    if(!present || !canvas.used || canvas.closed)return -1;
    event=present((const unsigned char *)canvas.data,canvas.used*4);
    canvas.dirty=0;
    if(!event)canvas.closed=1;
    return event;
}
#endif
