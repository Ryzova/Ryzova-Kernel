/* SPDX-License-Identifier: GPL-3.0-only */
/* clang cocoa.m -framework Cocoa */
#import <Cocoa/Cocoa.h>
static void box(double x, double y, double w, double h, int r, int g, int b)
{
    [[NSColor colorWithCalibratedRed:r/255.0 green:g/255.0 blue:b/255.0 alpha:1] setFill];
    NSRectFill(NSMakeRect(x, y, w, h));
}
int main(void)
{
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(40, 40, 320, 200)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        NSView *view = [window contentView];
        int on = 0;
        [app finishLaunching];
        [window makeKeyAndOrderFront:nil];
        for (;;) {
            [view lockFocus];
            box(0, 0, 320, 200, 17, 24, 39);
            box(72, 64, 176, 72, 51, 65, 85);
            if (on) box(184, 72, 56, 56, 45, 212, 191);
            else box(80, 72, 56, 56, 251, 113, 133);
            [view unlockFocus];
            [window flushWindow];
            NSEvent *event = [app nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate distantFuture]
                inMode:NSDefaultRunLoopMode dequeue:YES];
            if (!event || [event type] == NSEventTypeApplicationDefined) break;
            if ([event type] == NSEventTypeLeftMouseDown || [event type] == NSEventTypeKeyDown) on = !on;
            else [app sendEvent:event];
        }
        [window close];
    }
    return 0;
}
