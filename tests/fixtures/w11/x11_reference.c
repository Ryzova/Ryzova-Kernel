/* SPDX-License-Identifier: GPL-3.0-only */
/* Runs inside a new Xvfb server with just the example as a client. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static Window find_client(Display *d)
{
    Window root,parent,*children,w=None;
    unsigned n,i;
    if (!XQueryTree(d,DefaultRootWindow(d),&root,&parent,&children,&n)) return None;
    for (i=0;i<n;i++) {
        char *name=NULL;
        if (XFetchName(d,children[i],&name) && name) {
            if (!strcmp(name,"Signal")) w=children[i];
            XFree(name);
        }
    }
    if (children) XFree(children);
    return w;
}

static int matches(Display *d,Window w,int on)
{
    XWindowAttributes a;
    if (!XGetWindowAttributes(d,w,&a) || a.map_state!=IsViewable || a.width!=320 || a.height!=200) return 0;
    XImage *image=XGetImage(d,w,0,0,320,200,AllPlanes,ZPixmap);
    if (!image) return 0;
    int ok=1,left=on?184:80;
    for (int y=0;y<200;y++) for (int x=0;x<320;x++) {
        unsigned color=0x111827;
        if (x>=72 && x<248 && y>=64 && y<136) color=0x334155;
        if (x>=left && x<left+56 && y>=72 && y<128) color=on?0x2dd4bf:0xfb7185;
        if (XGetPixel(image,x,y)!=color) ok=0;
    }
    XDestroyImage(image);
    return ok;
}

int main(void)
{
    Display *d=XOpenDisplay(NULL);
    Window w=None;
    int i;
    if (!d) return 2;
    for (i=0;i<200 && !w;i++) { usleep(20000); w=find_client(d); }
    if (!w) return 3;
    for (int on=0;on<2;on++) {
        for (i=0;i<200 && !matches(d,w,on);i++) usleep(20000);
        if (i==200) return 4;
        XEvent e={0};
        e.xany.display=d;
        e.xany.window=w;
        if (!on) {
            e.type=ButtonPress;e.xbutton.button=Button1;e.xbutton.x=122;e.xbutton.y=105;
            XSendEvent(d,w,False,ButtonPressMask,&e);
        } else {
            e.type=ClientMessage;
            e.xclient.message_type=XInternAtom(d,"WM_PROTOCOLS",False);
            e.xclient.data.l[0]=XInternAtom(d,"WM_DELETE_WINDOW",False);
            e.xclient.format=32;
            XSendEvent(d,w,False,NoEventMask,&e);
        }
        XFlush(d);
    }
    XCloseDisplay(d);
    puts("W11_X11_NATIVE_PIXELS_OK");
    return 0;
}
