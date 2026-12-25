/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ryz_gui_w18.h"

#include <stdlib.h>
#include <string.h>

typedef struct ryz_w18_win {
    uint32_t          hwnd;
    uint32_t          x, y;
    ryz_w18_surface_t surf;
    ryz_w18_wndproc_t proc;
    void             *ctx;
    uint8_t           in_use;
} ryz_w18_win_t;

struct ryz_w18_compositor {
    uint32_t          cap_mask;
    ryz_w18_surface_t root;
    uint32_t          next_hwnd;
    ryz_w18_win_t     wins[RYZ_W18_MAX_WINDOWS];
    ryz_w18_msg_t     queue[RYZ_W18_QUEUE_CAP];
    uint32_t          q_head;
    uint32_t          q_tail;
    uint32_t          q_count;
};

static int dims_ok(uint32_t w, uint32_t h) {
    return w > 0 && h > 0 && w <= RYZ_W18_MAX_DIM && h <= RYZ_W18_MAX_DIM;
}

static ryz_w18_win_t *find_win(ryz_w18_compositor_t *c, uint32_t hwnd) {
    if (!c || hwnd == 0) return NULL;
    for (uint32_t i = 0; i < RYZ_W18_MAX_WINDOWS; i++) {
        if (c->wins[i].in_use && c->wins[i].hwnd == hwnd) return &c->wins[i];
    }
    return NULL;
}

ryz_w18_compositor_t *ryz_w18_create(uint32_t width, uint32_t height, uint32_t cap_mask) {
    if (!dims_ok(width, height)) return NULL;
    ryz_w18_compositor_t *c = (ryz_w18_compositor_t *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->cap_mask = cap_mask;
    c->next_hwnd = 1001U;
    c->root.width = width;
    c->root.height = height;
    size_t px = (size_t)width * (size_t)height;
    c->root.pixels = (uint32_t *)calloc(px, sizeof(uint32_t));
    if (!c->root.pixels) {
        free(c);
        return NULL;
    }
    return c;
}

void ryz_w18_destroy(ryz_w18_compositor_t *c) {
    if (!c) return;
    for (uint32_t i = 0; i < RYZ_W18_MAX_WINDOWS; i++) {
        if (c->wins[i].in_use) {
            free(c->wins[i].surf.pixels);
            c->wins[i].surf.pixels = NULL;
            c->wins[i].in_use = 0;
        }
    }
    free(c->root.pixels);
    free(c);
}

uint32_t ryz_w18_create_window(
    ryz_w18_compositor_t *c,
    uint32_t x, uint32_t y,
    uint32_t width, uint32_t height,
    ryz_w18_wndproc_t proc,
    void *ctx
) {
    if (!c || !(c->cap_mask & RYZ_W18_CAP_DISPLAY)) return 0; /* default-deny */
    if (!dims_ok(width, height)) return 0;
    for (uint32_t i = 0; i < RYZ_W18_MAX_WINDOWS; i++) {
        if (!c->wins[i].in_use) {
            size_t px = (size_t)width * (size_t)height;
            uint32_t *buf = (uint32_t *)calloc(px, sizeof(uint32_t));
            if (!buf) return 0;
            c->wins[i].in_use = 1;
            c->wins[i].hwnd = c->next_hwnd++;
            c->wins[i].x = x;
            c->wins[i].y = y;
            c->wins[i].surf.width = width;
            c->wins[i].surf.height = height;
            c->wins[i].surf.pixels = buf;
            c->wins[i].proc = proc;
            c->wins[i].ctx = ctx;
            (void)ryz_w18_post_msg(c, c->wins[i].hwnd, RYZ_WM_CREATE, 0, 0);
            return c->wins[i].hwnd;
        }
    }
    return 0;
}

int ryz_w18_destroy_window(ryz_w18_compositor_t *c, uint32_t hwnd) {
    ryz_w18_win_t *w = find_win(c, hwnd);
    if (!w) return -1;
    free(w->surf.pixels);
    memset(w, 0, sizeof(*w));
    return 0;
}

int ryz_w18_fill_rect(
    ryz_w18_compositor_t *c,
    uint32_t hwnd,
    ryz_w18_rect_t rect,
    uint32_t bgra
) {
    ryz_w18_win_t *w = find_win(c, hwnd);
    if (!w) return -1;
    uint32_t x0 = rect.x < w->surf.width ? rect.x : w->surf.width;
    uint32_t y0 = rect.y < w->surf.height ? rect.y : w->surf.height;
    uint64_t x1 = (uint64_t)x0 + rect.w;
    uint64_t y1 = (uint64_t)y0 + rect.h;
    if (x1 > w->surf.width) x1 = w->surf.width;
    if (y1 > w->surf.height) y1 = w->surf.height;
    for (uint32_t y = y0; y < (uint32_t)y1; y++) {
        uint32_t *row = w->surf.pixels + (size_t)y * w->surf.width;
        for (uint32_t x = x0; x < (uint32_t)x1; x++) {
            row[x] = bgra;
        }
    }
    return 0;
}

size_t ryz_w18_present_damage(ryz_w18_compositor_t *c, uint32_t hwnd, ryz_w18_rect_t damage) {
    ryz_w18_win_t *w = find_win(c, hwnd);
    if (!w) return 0;
    uint32_t sx0 = damage.x < w->surf.width ? damage.x : w->surf.width;
    uint32_t sy0 = damage.y < w->surf.height ? damage.y : w->surf.height;
    uint64_t sx1 = (uint64_t)sx0 + damage.w;
    uint64_t sy1 = (uint64_t)sy0 + damage.h;
    if (sx1 > w->surf.width) sx1 = w->surf.width;
    if (sy1 > w->surf.height) sy1 = w->surf.height;

    size_t copied = 0;
    for (uint32_t sy = sy0; sy < (uint32_t)sy1; sy++) {
        uint64_t dy = (uint64_t)w->y + sy;
        if (dy >= c->root.height) break;
        uint32_t *dst_row = c->root.pixels + (size_t)dy * c->root.width;
        const uint32_t *src_row = w->surf.pixels + (size_t)sy * w->surf.width;
        uint32_t span = (uint32_t)(sx1 - sx0);
        uint64_t dx0 = (uint64_t)w->x + sx0;
        if (dx0 >= c->root.width) continue;
        if (dx0 + span > c->root.width) span = (uint32_t)(c->root.width - dx0);
        memcpy(dst_row + dx0, src_row + sx0, (size_t)span * sizeof(uint32_t));
        copied += (size_t)span * sizeof(uint32_t);
    }
    return copied;
}

int ryz_w18_post_msg(ryz_w18_compositor_t *c, uint32_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp) {
    if (!c || c->q_count >= RYZ_W18_QUEUE_CAP) return -1;
    ryz_w18_msg_t *slot = &c->queue[c->q_tail];
    slot->hwnd = hwnd;
    slot->message = msg;
    slot->wparam = wp;
    slot->lparam = lp;
    c->q_tail = (c->q_tail + 1U) % RYZ_W18_QUEUE_CAP;
    c->q_count++;
    return 0;
}

int ryz_w18_get_msg(ryz_w18_compositor_t *c, ryz_w18_msg_t *out) {
    if (!c || !out || c->q_count == 0) return -1;
    *out = c->queue[c->q_head];
    c->q_head = (c->q_head + 1U) % RYZ_W18_QUEUE_CAP;
    c->q_count--;
    return (out->message == RYZ_WM_QUIT) ? 0 : 1;
}

int ryz_w18_dispatch_msg(ryz_w18_compositor_t *c, const ryz_w18_msg_t *msg) {
    if (!c || !msg) return -1;
    ryz_w18_win_t *w = find_win(c, msg->hwnd);
    if (!w || !w->proc) return -1;
    w->proc(msg, w->ctx);
    return 0;
}

uint64_t ryz_w18_fb_checksum(const ryz_w18_compositor_t *c) {
    if (!c) return 0;
    const uint8_t *p = (const uint8_t *)c->root.pixels;
    size_t len = ryz_w18_fb_bytes(c);
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

uint32_t ryz_w18_fb_pixel(const ryz_w18_compositor_t *c, uint32_t x, uint32_t y) {
    if (!c || x >= c->root.width || y >= c->root.height) return 0;
    return c->root.pixels[(size_t)y * c->root.width + x];
}

size_t ryz_w18_fb_bytes(const ryz_w18_compositor_t *c) {
    if (!c) return 0;
    return (size_t)c->root.width * (size_t)c->root.height * sizeof(uint32_t);
}
