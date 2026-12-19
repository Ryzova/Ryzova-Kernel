/* SPDX-License-Identifier: GPL-3.0-only */
/* gcc win32.c -mwindows -luser32 -lgdi32 */
#include <windows.h>
static int on;
static void box(HDC dc, int x, int y, int w, int h, COLORREF color)
{
    RECT rect = {x, y, x+w, y+h};
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}
static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM key, LPARAM data)
{
    PAINTSTRUCT paint;
    HDC dc;
    switch (message) {
    case WM_KEYDOWN:
    case WM_LBUTTONDOWN:
        on = !on;
        InvalidateRect(window, NULL, TRUE);
        return 0;
    case WM_PAINT:
        dc = BeginPaint(window, &paint);
        box(dc, 0, 0, 320, 200, RGB(17,24,39));
        box(dc, 72, 64, 176, 72, RGB(51,65,85));
        box(dc, on ? 184 : 80, 72, 56, 56, on ? RGB(45,212,191) : RGB(251,113,133));
        EndPaint(window, &paint);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, key, data);
}
int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR args, int show)
{
    WNDCLASSW cls = {0};
    HWND window;
    MSG msg;
    (void)previous; (void)args;
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.lpszClassName = L"Signal";
    if (!RegisterClassW(&cls)) return 1;
    window = CreateWindowExW(0, L"Signal", L"Signal", WS_POPUP, 60, 60,
                             320, 200, NULL, NULL, instance, NULL);
    if (!window) return 2;
    ShowWindow(window, show);
    UpdateWindow(window);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
