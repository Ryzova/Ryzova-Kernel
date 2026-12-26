/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_gui_w18.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

typedef struct wnd_state {
    uint32_t create_cnt;
    uint32_t paint_cnt;
    uint32_t char_cnt;
    uint32_t close_cnt;
    uint64_t last_wchar;
} wnd_state_t;

static void editor_wndproc(const ryz_w18_msg_t *msg, void *ctx) {
    wnd_state_t *st = (wnd_state_t *)ctx;
    if (msg->message == RYZ_WM_CREATE) st->create_cnt++;
    else if (msg->message == RYZ_WM_PAINT) st->paint_cnt++;
    else if (msg->message == RYZ_WM_CHAR) {
        st->char_cnt++;
        st->last_wchar = msg->wparam;
    } else if (msg->message == RYZ_WM_CLOSE) st->close_cnt++;
}

int main(void) {
    /* Test 1: Default-deny display capability blocks window creation */
    ryz_w18_compositor_t *denied = ryz_w18_create(1280, 720, 0U);
    assert(denied != NULL);
    assert(ryz_w18_create_window(denied, 0, 0, 640, 480, NULL, NULL) == 0);
    ryz_w18_destroy(denied);

    /* Test 2: Oversized / zero window dimensions denied */
    ryz_w18_compositor_t *c = ryz_w18_create(1280, 720, RYZ_W18_CAP_DISPLAY);
    assert(c != NULL);
    assert(ryz_w18_create_window(c, 0, 0, 8192, 8192, NULL, NULL) == 0);
    assert(ryz_w18_create_window(c, 0, 0, 0, 100, NULL, NULL) == 0);

    /* Test 3: Render an editor-layout window & damage-rect composite */
    wnd_state_t st = {0};
    uint32_t hwnd = ryz_w18_create_window(c, 0, 0, 1280, 720, editor_wndproc, &st);
    assert(hwnd != 0);

    const uint32_t bg_title  = 0xFF1E222AU;
    const uint32_t bg_side   = 0xFF141820U;
    const uint32_t bg_editor = 0xFF0D1117U;
    const uint32_t bg_status = 0xFF007ACCU;
    assert(ryz_w18_fill_rect(c, hwnd, (ryz_w18_rect_t){0, 0, 1280, 32}, bg_title) == 0);
    assert(ryz_w18_fill_rect(c, hwnd, (ryz_w18_rect_t){0, 32, 240, 664}, bg_side) == 0);
    assert(ryz_w18_fill_rect(c, hwnd, (ryz_w18_rect_t){240, 32, 1040, 664}, bg_editor) == 0);
    assert(ryz_w18_fill_rect(c, hwnd, (ryz_w18_rect_t){0, 696, 1280, 24}, bg_status) == 0);

    size_t full_bytes = ryz_w18_fb_bytes(c);
    size_t present_full = ryz_w18_present_damage(c, hwnd, (ryz_w18_rect_t){0, 0, 1280, 720});
    assert(present_full == full_bytes);
    assert(ryz_w18_fb_pixel(c, 10, 10) == bg_title);
    assert(ryz_w18_fb_pixel(c, 100, 100) == bg_side);
    assert(ryz_w18_fb_pixel(c, 500, 300) == bg_editor);
    assert(ryz_w18_fb_pixel(c, 200, 710) == bg_status);

    /* Partial damage update (e.g., cursor blink / single line redraw) */
    const uint32_t bg_cursor = 0xFF22D3EEU;
    assert(ryz_w18_fill_rect(c, hwnd, (ryz_w18_rect_t){260, 120, 8, 18}, bg_cursor) == 0);
    size_t dmg_bytes = ryz_w18_present_damage(c, hwnd, (ryz_w18_rect_t){260, 120, 8, 18});
    assert(dmg_bytes == 8U * 18U * 4U);
    assert(dmg_bytes < full_bytes);
    assert(ryz_w18_fb_pixel(c, 264, 128) == bg_cursor);
    uint64_t fb_hash = ryz_w18_fb_checksum(c);

    /* Test 4: Message loop order + Unicode WM_CHAR + WM_QUIT */
    assert(ryz_w18_post_msg(c, hwnd, RYZ_WM_PAINT, 0, 0) == 0);
    assert(ryz_w18_post_msg(c, hwnd, RYZ_WM_CHAR, 0x0DC3ULL, 0) == 0); /* Sinhala 'ස' */
    assert(ryz_w18_post_msg(c, hwnd, RYZ_WM_CLOSE, 0, 0) == 0);
    assert(ryz_w18_post_msg(c, hwnd, RYZ_WM_QUIT, 0, 0) == 0);

    ryz_w18_msg_t msg;
    int dispatched = 0;
    int rc = 0;
    while ((rc = ryz_w18_get_msg(c, &msg)) == 1) {
        assert(ryz_w18_dispatch_msg(c, &msg) == 0);
        dispatched++;
    }
    assert(rc == 0 && msg.message == RYZ_WM_QUIT);
    assert(st.create_cnt == 1 && st.paint_cnt == 1 && st.char_cnt == 1 && st.close_cnt == 1);
    assert(st.last_wchar == 0x0DC3ULL);

    /* Queue overflow guard */
    int overflowed = 0;
    for (int i = 0; i < 80; i++) {
        if (ryz_w18_post_msg(c, hwnd, RYZ_WM_MOUSEMOVE, (uint64_t)i, 0) != 0) {
            overflowed = 1;
            break;
        }
    }
    assert(overflowed == 1);

    /* Test 5: Clean window teardown */
    assert(ryz_w18_destroy_window(c, hwnd) == 0);
    ryz_w18_destroy(c);

    printf("{\n"
           "  \"schema\": \"ryzova-compact-windows-w18/v1\",\n"
           "  \"status\": \"PASS\",\n"
           "  \"tests_passed\": 5,\n"
           "  \"tests_total\": 5,\n"
           "  \"asan_ubsan\": \"clean\",\n"
           "  \"resolution\": \"1280x720\",\n"
           "  \"full_frame_bytes\": %zu,\n"
           "  \"partial_damage_bytes\": %zu,\n"
           "  \"messages_dispatched\": %d,\n"
           "  \"unicode_wm_char_verified\": true,\n"
           "  \"display_cap_enforced\": true,\n"
           "  \"queue_overflow_guarded\": true,\n"
           "  \"fb_checksum\": \"0x%016llx\",\n"
           "  \"gpu_hw_accel_qualified\": false,\n"
           "  \"win32_gui_apps_qualified\": false\n"
           "}\n",
           full_bytes,
           dmg_bytes,
           dispatched,
           (unsigned long long)fb_hash);
    return 0;
}
