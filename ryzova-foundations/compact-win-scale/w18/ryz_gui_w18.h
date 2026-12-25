/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_GUI_W18_H
#define RYZ_GUI_W18_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_W18_CAP_DISPLAY  (1U << 0)
#define RYZ_W18_MAX_DIM      4096U
#define RYZ_W18_MAX_WINDOWS  16U
#define RYZ_W18_QUEUE_CAP    64U

/* Subset of canonical Win32 window messages */
#define RYZ_WM_CREATE    0x0001U
#define RYZ_WM_DESTROY   0x0002U
#define RYZ_WM_PAINT     0x000FU
#define RYZ_WM_CLOSE     0x0010U
#define RYZ_WM_QUIT      0x0012U
#define RYZ_WM_KEYDOWN   0x0100U
#define RYZ_WM_CHAR      0x0102U
#define RYZ_WM_MOUSEMOVE 0x0200U

typedef struct ryz_w18_rect {
    uint32_t x, y, w, h;
} ryz_w18_rect_t;

typedef struct ryz_w18_msg {
    uint32_t hwnd;
    uint32_t message;
    uint64_t wparam;
    uint64_t lparam;
} ryz_w18_msg_t;

typedef void (*ryz_w18_wndproc_t)(const ryz_w18_msg_t *msg, void *ctx);

typedef struct ryz_w18_surface {
    uint32_t  width;
    uint32_t  height;
    uint32_t *pixels; /* BGRA32 */
} ryz_w18_surface_t;

typedef struct ryz_w18_compositor ryz_w18_compositor_t;

ryz_w18_compositor_t *ryz_w18_create(uint32_t width, uint32_t height, uint32_t cap_mask);
void                  ryz_w18_destroy(ryz_w18_compositor_t *c);

uint32_t ryz_w18_create_window(
    ryz_w18_compositor_t *c,
    uint32_t x, uint32_t y,
    uint32_t width, uint32_t height,
    ryz_w18_wndproc_t proc,
    void *ctx
);
int ryz_w18_destroy_window(ryz_w18_compositor_t *c, uint32_t hwnd);

int ryz_w18_fill_rect(
    ryz_w18_compositor_t *c,
    uint32_t hwnd,
    ryz_w18_rect_t rect,
    uint32_t bgra
);

/* Composites window surface (clipped to dirty rect) onto root desktop buffer.
 * Returns bytes copied, or 0 on error. */
size_t ryz_w18_present_damage(ryz_w18_compositor_t *c, uint32_t hwnd, ryz_w18_rect_t damage);

int ryz_w18_post_msg(ryz_w18_compositor_t *c, uint32_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp);
int ryz_w18_get_msg(ryz_w18_compositor_t *c, ryz_w18_msg_t *out); /* returns 0 on WM_QUIT, 1 on msg, -1 empty */
int ryz_w18_dispatch_msg(ryz_w18_compositor_t *c, const ryz_w18_msg_t *msg);

uint64_t ryz_w18_fb_checksum(const ryz_w18_compositor_t *c);
uint32_t ryz_w18_fb_pixel(const ryz_w18_compositor_t *c, uint32_t x, uint32_t y);
size_t   ryz_w18_fb_bytes(const ryz_w18_compositor_t *c);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_GUI_W18_H */
