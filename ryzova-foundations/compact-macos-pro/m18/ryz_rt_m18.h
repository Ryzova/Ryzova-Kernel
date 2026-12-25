/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_RT_M18_H
#define RYZ_RT_M18_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RYZ_M18_RING_CAP 256U /* power of 2 */

/* Lock-free single-producer single-consumer (SPSC) frame/audio ring buffer */
typedef struct ryz_m18_spsc {
    uint64_t buf[RYZ_M18_RING_CAP];
    _Alignas(64) uint64_t head; /* producer writes */
    _Alignas(64) uint64_t tail; /* consumer writes */
} ryz_m18_spsc_t;

void ryz_m18_spsc_init(ryz_m18_spsc_t *r);
int  ryz_m18_spsc_push(ryz_m18_spsc_t *r, uint64_t val); /* 0 ok, -1 full */
int  ryz_m18_spsc_pop(ryz_m18_spsc_t *r, uint64_t *out); /* 0 ok, -1 empty */

/* W^X x86-64 native pixel/DSP gain+bias kernel: out = ((val * gain) >> 8) + bias */
typedef uint64_t (*ryz_m18_dsp_fn_t)(uint64_t val, uint64_t gain, uint64_t bias);
int  ryz_m18_build_wx_dsp(void **page_out, size_t *sz_out, int *rx_verified);
void ryz_m18_free_wx_dsp(void *page, size_t sz);

#ifdef __cplusplus
}
#endif

#endif /* RYZ_RT_M18_H */
