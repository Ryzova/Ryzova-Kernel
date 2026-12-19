/* SPDX-License-Identifier: GPL-3.0-only */
/* cc x11.c -lX11 */
#include <X11/Xlib.h>

int main(void)
{
    Display *d = XOpenDisplay(0);
    Window window;
    GC pen;
    XEvent e;
    Atom close;
    int on = 0;
    if (!d) return 1;
    window = XCreateSimpleWindow(d, XDefaultRootWindow(d), 0, 0, 320, 200, 0, 0, 0x111827);
    XStoreName(d, window, "Signal");
    close = XInternAtom(d, "WM_DELETE_WINDOW", 0);
    XSetWMProtocols(d, window, &close, 1);
    XSelectInput(d, window, ExposureMask | KeyPressMask | ButtonPressMask);
    pen = XCreateGC(d, window, 0, 0);
    XMapWindow(d, window);
    for (;;) {
        XNextEvent(d, &e);
        if (e.xany.window != window) continue;
        if (e.type == DestroyNotify || (e.type == ClientMessage && (Atom)e.xclient.data.l[0] == close)) break;
        if (e.type == KeyPress || e.type == ButtonPress) on = !on;
        XSetForeground(d, pen, 0x111827);
        XFillRectangle(d, window, pen, 0, 0, 320, 200);
        XSetForeground(d, pen, 0x334155);
        XFillRectangle(d, window, pen, 72, 64, 176, 72);
        XSetForeground(d, pen, on ? 0x2dd4bf : 0xfb7185);
        XFillRectangle(d, window, pen, on ? 184 : 80, 72, 56, 56);
        XFlush(d);
    }
    XFreeGC(d, pen);
    XDestroyWindow(d, window);
    XCloseDisplay(d);
    return 0;
}
