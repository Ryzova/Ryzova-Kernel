/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H3_H
#define RYZOVA_H3_H
#include "../h2/h2.h"

/* Development SDK for a single trusted, single-threaded broker process.
 * H2Port and H2Event are the shared descriptor and typed event formats.
 * Discovery has no side effects. Only an explicit grant starts a worker.
 * Handles are local to this broker and never reused during its lifetime. */
enum { H3Version = 1, H3Capacity = H2MaxWorkers };

int h3probe(H2Port*);
unsigned h3open(H2Port*, int approved);
int h3submit(unsigned handle, H2Port*, unsigned char*, unsigned long);
int h3collect(unsigned handle, H2Event*);
int h3close(unsigned handle);
int h3detach(unsigned handle);
int h3count(void);
int h3shutdown(void);
int h3pair(int, int (*)(H2Port*, H2Port*));
#endif
