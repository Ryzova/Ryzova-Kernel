/* SPDX-License-Identifier: GPL-3.0-only */
/* Link declarations only for cross-compiling without the macOS SDK. */
typedef struct { double x,y; } NSPoint;
typedef struct { double width,height; } NSSize;
typedef struct { NSPoint origin; NSSize size; } NSRect;
static inline NSRect NSMakeRect(double x,double y,double w,double h){return (NSRect){{x,y},{w,h}};}
#define nil ((id)0)
#define NO ((signed char)0)
#define YES ((signed char)1)
#define NSEventMaskAny (~0UL)
enum { NSWindowStyleMaskTitled=1, NSBackingStoreBuffered=2,
       NSEventTypeLeftMouseDown=1, NSEventTypeKeyDown=10, NSEventTypeApplicationDefined=15 };
extern id const NSDefaultRunLoopMode;
extern void NSRectFill(NSRect);
@interface NSColor
+ (id)colorWithCalibratedRed:(double)r green:(double)g blue:(double)b alpha:(double)a;
- (void)setFill;
@end
@interface NSEvent
- (unsigned long)type;
@end
@interface NSDate
+ (id)distantFuture;
@end
@interface NSView
- (void)lockFocus;
- (void)unlockFocus;
@end
@interface NSWindow
+ (id)alloc;
- (id)initWithContentRect:(NSRect)r styleMask:(unsigned long)s backing:(unsigned long)b defer:(signed char)d;
- (id)contentView;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)flushWindow;
- (void)close;
@end
@interface NSApplication
+ (id)sharedApplication;
- (void)finishLaunching;
- (id)nextEventMatchingMask:(unsigned long)mask untilDate:(id)date inMode:(id)mode dequeue:(signed char)dequeue;
- (void)sendEvent:(id)event;
@end
