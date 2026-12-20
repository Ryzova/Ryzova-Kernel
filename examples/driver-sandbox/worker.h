/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LAB_WORKER_H
#define LAB_WORKER_H

enum { Keyboard = 1, Pointer = 2, Tag = 8, MaxReport = 8, Fields = 3 };

/* Returns one for an event, zero to end the session on bad input. */
int decode(unsigned profile, const unsigned char *report, unsigned long size,
           unsigned char event[Fields]);

#endif
