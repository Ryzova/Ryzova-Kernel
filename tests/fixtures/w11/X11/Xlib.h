/* SPDX-License-Identifier: GPL-3.0-only */
/* Declaration subset for build hosts without the X11 development headers. */
typedef struct _XDisplay Display;
typedef unsigned long Window, Atom;
typedef struct _XGC *GC;
typedef struct {
    int type; unsigned long serial; int send_event; Display *display; Window window;
} XAnyEvent;
typedef struct {
    int type; unsigned long serial; int send_event; Display *display; Window window;
    Atom message_type; int format; union { long l[5]; } data;
} XClientMessageEvent;
typedef union { int type; XAnyEvent xany; XClientMessageEvent xclient; long pad[24]; } XEvent;
extern Atom XInternAtom(Display *,const char *,int);
extern int XSetWMProtocols(Display *,Window,Atom *,int);
enum { KeyPress=2, ButtonPress=4, DestroyNotify=17, ClientMessage=33,
       KeyPressMask=1, ButtonPressMask=4, ExposureMask=32768 };
extern Display *XOpenDisplay(const char *);
extern Window XDefaultRootWindow(Display *);
extern Window XCreateSimpleWindow(Display *,Window,int,int,unsigned,unsigned,unsigned,unsigned long,unsigned long);
extern int XStoreName(Display *,Window,const char *);
extern int XSelectInput(Display *,Window,long);
extern GC XCreateGC(Display *,Window,unsigned long,void *);
extern int XMapWindow(Display *,Window);
extern int XNextEvent(Display *,XEvent *);
extern int XSetForeground(Display *,GC,unsigned long);
extern int XFillRectangle(Display *,Window,GC,int,int,unsigned,unsigned);
extern int XFlush(Display *);
extern int XFreeGC(Display *,GC);
extern int XDestroyWindow(Display *,Window);
extern int XCloseDisplay(Display *);
