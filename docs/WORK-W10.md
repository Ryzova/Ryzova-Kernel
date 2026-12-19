# Work W10 · Foreground GUI applications

Ryzova keeps its terminal login, shell and prompt. A GUI launch gives one
Compact application a private graphics connection for its lifetime. Closing
the app returns to the calling shell. No desktop, background compositor,
startup daemon, network port or persistent display permission is installed.

## Run an app

Use an image containing W10 and source /rc/lib/ryz-env. Supply an application
built for this interface. The dispatcher checks its header and routes it to
Compact Linux, Windows or macOS.

    ryz gui ./sketch-linux
    ryz open --gui ./sketch-windows.exe
    ryz open --gui ./sketch-macos
    ryz work run studio --gui ./sketch-linux

On a draw-capable terminal, the app uses a libdraw surface. The image scales
to fit with preserved proportions and letterboxing. Mouse coordinates map back
to logical pixels. Resize triggers another presentation. Escape and Ctrl-Q
close the app. In a serial console, the fallback uses an alternate VT screen
with 24-bit foreground and background, a half-block preview and SGR mouse
input. Use a UTF-8 terminal with at least 72 columns and 21 rows. Force this
path with the following command.

    ryz open --tty ./sketch-linux

Ctrl-Q closes the display. In Sketch, q exits, WASD or the arrow keys in VT
move the brush, Space paints, 1 through 8 select colors, g toggles the grid,
u swaps undo and redo, and c clears. Click or drag to paint, right click to
erase. The low-resolution VT preview favors keyboard input. A terminal that
intercepts Ctrl-Q can use q in Sketch. The current canvas lives in app memory.

For an exact P6 RGB capture, redirect an event stream and the output. EOF
requests a clean shutdown. A capture contains the last complete app frame.
This example selects color 6, paints at the current position and toggles the grid.

    echo -n '6 g' >/tmp/keys
    ryz open --capture ./sketch-linux </tmp/keys >scene.ppm

The capture path also accepts SGR mouse events with the same 72 by 20
coordinate system as the VT backend. No app-provided string is executed or
copied into a terminal escape sequence. Ordinary command-line applications
continue using the existing launchers without the display option.

## Build and install

The native build stages install ryzgui and the updated launchers. For an
existing source installation also copy sys/include/ryzdisplay.h into the
guest include tree. Build libdraw with the matching draw.h from the same
checkout. Rebuild compact-linux, compact-windows, compact-macos-m8,
ryzgui and ryzline and install the updated rc/lib/ryz-env. On a development
host with Python and Zig 0.13.0, build the three example binaries together.

    python3 -m venv /tmp/w10-tools
    /tmp/w10-tools/bin/pip install ziglang==0.13.0
    /tmp/w10-tools/bin/python scripts/work_gui.py /tmp/w10-apps

Copy the desired binary to the guest through your existing transfer method.
The outputs target the Compact interpreters. Do not launch them directly
on a host OS. The GUI instruction is private to the interpreters. The macOS
compile places zero-initialized data in the file so its segment layout fits
the current compact loader. The Windows build uses the console startup ABI.

## Application contract

The SDK in ryzova/sdk/ryzgui.h and the resident example in
examples/w10/sketch.c are the reference implementation. Each app owns a
word buffer, builds a complete frame with rz_begin, draws with rz_box,
rz_line, rz_text and rz_pixels, checks the frame error flag, then calls
rz_present. Input returns to the same running application. The app owns its
state, processes the event and presents the next frame. Zero requests exit.

* The AMD64 guest trap is INT 0x72 with EAX 0x315a5952, RDI pointing to readable
  guest bytes and RSI containing the byte count. No native interrupt handler
  is installed. Only a dedicated graphics launch binds the transport.
* All fields are little-endian 32-bit words. The first four words hold magic,
  width, height and opaque background color. Subsequent commands have five
  words for operation, packed signed 16-bit x/y, a pair of 16-bit arguments,
  ARGB color and an auxiliary word. Low halves come first.
* Box (1) uses width, height and corner radius. Line (2) uses a signed
  endpoint. Text (3) uses length and scale, followed by printable ASCII bytes
  padded to four bytes. The compact font folds lowercase into capitals and
  displays unknown punctuation as a question mark. Pixels (4) uses tile
  width, height, a zero color field and integer scale, followed by row-major
  non-premultiplied ARGB words. Drawing clips at the logical surface.
* Event type is in the high byte. Keyboard (1) carries a key in the low bits.
  Left (2), right (3), middle (4), release (5) and resize (6) carry 12-bit
  coordinates or dimensions. No keyboard state outside this session is read.
* The renderer validates the entire packet before touching the previous
  surface. Caps are 1280 by 800 pixels, 64 KiB per frame, 2048 commands,
  8,388,608 raster work units, 4096 frames and 64 MiB of traffic per session.
  The interpreter's existing instruction budget also applies.

The supported surface is a software 2D, event-driven application interface
for AMD64. Existing apps using Win32 GUI, Cocoa, X11, Wayland, OpenGL or
DirectX need a toolkit adapter or a port. No GPU acceleration, ARM64 GUI
entry, multi-window desktop, or general third-party GUI compatibility is
claimed. The [K1 launcher](TOS1-CORE.md) can combine a display with an explicit
read grant. Network, dynamic library and paging grants remain separate.

## Verification

    python3 -m unittest discover -s tests -p test_phase9_gui.py -v

The host oracle executes Sketch with address and undefined behavior
sanitizers, checks invalid packets and work limits, and fixes the initial
and edited frame hashes. Native guest qualification compiles three images,
rejects each without a GUI grant, checks the exact initial and edited PPM
hashes and four-frame event sequence per OS, exercises VT rendering, rejects
a plain CLI in capture mode and executes a fresh CLI afterward. Look for
W10_GUI_linux, W10_GUI_windows, W10_GUI_macos and W10_RETURN_OK in the U1
serial log. These checks exercise capture and VT. A separate hands-on check
is needed for a physical display, mouse, window resizes and terminal behavior
on each frontend.
