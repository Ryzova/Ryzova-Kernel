# Work W11 · Native GUI API compatibility

Ryzova boots into the terminal. A command grants one foreground application
access to the [W10 display](WORK-W10.md) for its lifetime. Closing it returns
to the prompt. W11 translates a limited set of native application calls to
that display. The application uses its original platform headers and APIs.
There is no Ryzova code in the client, binary patch step or installed desktop.

## Try Signal

Use a W11 source build with the updated Compact interpreters, ryzgui and
/rc/lib/ryz-env installed. The examples are independent, single-window
programs. Each draws a two-state switch. Press a key or click to toggle it.
Ctrl-Q closes the foreground display. In capture mode EOF closes the display.

    . /rc/lib/ryz-env
    ryz gui ./signal-linux
    ryz gui ./signal-windows.exe
    ryz gui ./signal-macos

For a serial terminal with 24-bit color, choose the VT backend explicitly.
For a full-size P6 capture, redirect an event stream. The first command
below is interactive. The second example selects the on state and exits.

    ryz open --tty ./signal-linux
    echo -n a >/tmp/input
    ryz open --capture ./signal-windows.exe </tmp/input >on.ppm

Existing shell launches keep the display disabled. A launch may fail when
an import, processor instruction, relocation or GUI operation falls outside
the supported subset. A GUI launch has no automatic host file, library,
network or GPU grant.

## What runs

| AMD64 target | Supported path | Important limits |
| --- | --- | --- |
| Linux ELF64 | Dynamic glibc startup, libX11.so.6, simple window, GC, solid fills, lines, ASCII strings, expose, key, button and close events | One display and screen, one drawing context, bounded RELA tables, a single thread guard, no application TLS blocks or general glibc emulation |
| Windows PE32+ | GUI subsystem, WinMain startup, User32 class registration, window procedure, message loop, paint and invalidation, GDI brushes, lines and text | One top-level window, fixed client size, limited message and object semantics, no child controls or general DLL execution |
| Intel macOS Mach-O | Classic dyld streams, Cocoa or AppKit and Objective-C imports, NSApplication, NSWindow, NSView, NSColor, NSRectFill and NSEvent dispatch | Selected selectors, opaque fills, integer logical pixels, manual event loop, no custom classes, nib loading or ARM64 GUI |

The implementations present a complete frame when the program waits for
input. Title, flush, activation and synchronization calls have limited or
no visible effect. Window decoration, focus across apps and independent
background painting are outside this profile. Input is normalized to W10
events, so key values and mouse state differ from full hardware key maps.
The W10 frame, raster, traffic and interpreter budgets apply. Wayland, GTK,
Qt, Chromium, DirectX, Metal, OpenGL and arbitrary commercial applications
are outside the qualification matrix.

## Building without editing the application

On a Linux x86-64 build host, install a C compiler, libX11 and Python.
The cross compiler is pinned to match the existing terminal developer loop.

    python3 -m venv /tmp/w11-tools
    /tmp/w11-tools/bin/pip install ziglang==0.13.0
    /tmp/w11-tools/bin/python scripts/work_native_gui.py /tmp/w11-apps

Copy the desired output from /tmp/w11-apps into the guest. The build record
contains source and executable SHA-256 digests. The Windows build uses MinGW
headers and import libraries. Linux links to the installed Xlib. The macOS
cross build uses declaration-only headers and text stubs for missing SDK
symbols. These stubs supply no executable implementation. The cross-built
files exercise Compact. Use the home SDK builds for native desktop testing.

The reference builds use the same source files from [examples/w11](../examples/w11).
Run the appropriate command on each platform with its SDK installed.

    cc x11.c -lX11 -o signal
    clang win32.c -mwindows -luser32 -lgdi32 -o signal.exe
    clang cocoa.m -framework Cocoa -o signal

## Implementation and checks

* Linux validates the bounded ELF dynamic table, names, relocation slots
  and guest permissions before installing import tokens. The client uses a
  read-only display page and standard AMD64 argument registers.
* Windows binds deferred imports against the immutable PE. Dispatch returns
  to interpreted guest code at the registered executable callback using the
  Win64 calling convention. The grant is required for the GUI subsystem.
* macOS keeps system and framework ordinals separate. The Intel interpreter
  handles a fixed set of object tokens and selector strings, validates
  NSRect arguments and converts bounded color components.
* Run the host tests with the pinned Python environment using
  `python tests/test_work_native_gui.py -v`. They exercise interactive input,
  repeat painting, display denial, incorrect imports and unchanged file bytes
  with the real interpreters and software renderer under ASan and UBSan.
* The native QEMU session checks both 320 × 200 PPM frames against an
  independent pixel oracle, verifies input image digests before and after,
  exercises VT and then runs a normal CLI. Required markers are
  W11_API_linux, W11_API_windows, W11_API_macos and W11_RETURN_OK.
* Native SDK jobs verify source digests and compile the clients on all
  three systems. Linux also replays the exact guest ELF under Xvfb and
  verifies every pixel in both states. Windows and macOS desktop operation
  and physical libdraw input need separate hands-on qualification.
