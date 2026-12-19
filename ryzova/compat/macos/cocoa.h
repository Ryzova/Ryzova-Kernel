/* SPDX-License-Identifier: GPL-3.0-only */
/* Intel Cocoa subset. Object and selector values stay inside the guest.
 * No native Objective-C runtime is loaded or invoked. */
#define W11_COCOA
#ifdef MAC_PLAN9
#include <ryzw11.h>
#else
#include "../../../sys/include/ryzw11.h"
#endif
enum {
    CaAppClass=0x1a000, CaWindowClass, CaColorClass, CaDateClass,
    CaApp, CaWindow, CaView, CaColor, CaDate, CaEvent, CaPool, CaMode,
    CaModeOffset=3800
};
static unsigned caColor,caKind,caKey,caFocus;

static Word
cocoa_data(const char *name)
{
    if(!strcmp(name,"_OBJC_CLASS_$_NSApplication"))return CaAppClass;
    if(!strcmp(name,"_OBJC_CLASS_$_NSWindow"))return CaWindowClass;
    if(!strcmp(name,"_OBJC_CLASS_$_NSColor"))return CaColorClass;
    if(!strcmp(name,"_OBJC_CLASS_$_NSDate"))return CaDateClass;
    if(!strcmp(name,"_NSDefaultRunLoopMode"))return SERVICE_BASE+CaModeOffset;
    return 0;
}

/* Convert bounded finite CGFloat values without executing any guest FP. */
static int
cocoa_number(const unsigned char *p,int scale,int *result)
{
    Word bits=read_le(p,8),mantissa;
    int exponent=(int)((bits>>52)&2047)-1023;
    if(exponent>15 || (scale==255 && ((bits>>63) || bits>0x3ff0000000000000ULL)))return 0;
    if(exponent< -10){*result=0;return 1;}
    mantissa=((bits&0xfffffffffffffULL)|0x10000000000000ULL)*scale;
    *result=(int)((mantissa+(1ULL<<(51-exponent)))>>(52-exponent));
    if(bits>>63)*result=-*result;
    return 1;
}

static int
cocoa_rect(CwMachine *m,int *r)
{
    unsigned char *p=cw_memory(m,m->r[4]+8,32,CW_R);
    int i;
    if(!p)return 0;
    for(i=0;i<4;i++)if(!cocoa_number(p+8*i,1,r+i))return 0;
    return 1;
}

static int
cocoa_call(CwMachine *m,unsigned library,const char *name,Word *result)
{
    unsigned char *p;
    Word target=m->r[7],sel=m->r[6];
    int r[4],ev,i;
    char selector[96];
    *result=0;
    if(library==2 && !strcmp(name,"_NSRectFill")){
        if(!caFocus || !cocoa_rect(m,r))return -1;
        return w11box(r[0],canvas.height-r[1]-r[3],r[2],r[3],canvas.color)?1:-1;
    }
    if(library!=3)return 0;
    if(!strcmp(name,"_objc_autoreleasePoolPush")){*result=CaPool;return 1;}
    if(!strcmp(name,"_objc_autoreleasePoolPop"))return target==CaPool?1:-1;
    if(!strcmp(name,"_objc_alloc") && target==CaWindowClass){*result=CaWindow;return 1;}
    if(strcmp(name,"_objc_msgSend"))return 0;
    if(!target)return 1;
    for(i=0;i<96;i++){
        p=cw_memory(m,sel+i,1,CW_R);
        if(!p)return -1;
        selector[i]=(char)*p;
        if(!*p)break;
    }
    if(i==96)return -1;
#define SEL(obj,s) (target==(obj) && !strcmp(selector,s))
    if(SEL(CaAppClass,"sharedApplication"))*result=CaApp;
    else if(SEL(CaWindowClass,"alloc"))*result=CaWindow;
    else if(SEL(CaWindow,"initWithContentRect:styleMask:backing:defer:")){
        if(canvas.used || !cocoa_rect(m,r) || !w11open(r[2],r[3],0xffffff))return -1;
        *result=CaWindow;
    }else if(SEL(CaWindow,"contentView"))*result=CaView;
    else if(SEL(CaView,"lockFocus"))caFocus=1;
    else if(SEL(CaView,"unlockFocus"))caFocus=0;
    else if(SEL(CaColorClass,"colorWithCalibratedRed:green:blue:alpha:") ||
            SEL(CaColorClass,"colorWithSRGBRed:green:blue:alpha:")){
        for(i=0;i<4;i++)if(!cocoa_number(m->xmm[i],255,r+i))return -1;
        if(r[3]!=255)return -1;
        caColor=(r[0]<<16)|(r[1]<<8)|r[2];
        *result=CaColor;
    }else if(SEL(CaColor,"setFill") || SEL(CaColor,"set"))canvas.color=caColor;
    else if(SEL(CaDateClass,"distantFuture"))*result=CaDate;
    else if(SEL(CaApp,"nextEventMatchingMask:untilDate:inMode:dequeue:")){
        if(m->r[8]!=CaMode || !(m->r[9]&255))return -1;
        ev=w11next(cw_present);
        if(ev<0)return -1;
        if(ev){
            caKind=(ev>>24)==1?10:(ev>>24)==2?1:(ev>>24)==3?3:(ev>>24)==5?2:13;
            caKey=ev&0x1fffff;
            *result=CaEvent;
        }
    }else if(SEL(CaEvent,"type"))*result=caKind;
    else if(SEL(CaEvent,"keyCode"))*result=caKey;
    else if(SEL(CaApp,"finishLaunching") || SEL(CaApp,"sendEvent:") ||
            SEL(CaWindow,"makeKeyAndOrderFront:") || SEL(CaWindow,"flushWindow") ||
            SEL(CaWindow,"close") || SEL(CaWindow,"release"))return 1;
    else return 0;
#undef SEL
    return 1;
}
