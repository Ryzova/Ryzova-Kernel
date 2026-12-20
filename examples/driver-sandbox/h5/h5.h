/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H5_H
#define RYZOVA_H5_H
#include "../h3/h3.h"

enum {
	H5Version = 1,
	H5Ops = 12,
	H5Frame = 4 + H5Ops,
	H5Reports = 16,
	H5Fuel = 64,
	H5Token = 36,
	H5Empty = 0, H5Active, H5Failed, H5Closed,
};

typedef struct H5Program H5Program;
typedef struct H5Run H5Run;

/* Fixed wire representation. Zero padding is mandatory. */
struct H5Program {
	unsigned char bytes[H5Frame];
};

struct H5Run {
	H2Port port;
	H5Program program;
	unsigned handle;
	int state, remaining, fuel, restarted;
};

int h5valid(H5Program*, unsigned);
int h5execute(H5Program*, unsigned, unsigned char*);
int h5compile(H5Program*, char*, int);
int h5load(H5Program*, char*, char*);
void h5token(H5Program*, char*);
int h5approved(H5Program*, char*);
unsigned h5launch(H2Port*, H5Program*);
int h5live(unsigned);
int h5start(H5Run*, H2Port*, H5Program*, char*);
int h5report(H5Run*, unsigned, H2Port*, unsigned char*, unsigned long, H2Event*);
int h5restart(H5Run*, unsigned, char*);
int h5stop(H5Run*, unsigned);
int h5checks(void);
unsigned h5usbopen(H2Port*);

/* Opcodes are stable across hosts. No jumps, addresses or general I/O. */
enum {
	H5Pass = 1, H5Swap, H5FlipX, H5FlipY, H5DoubleX, H5DoubleY,
	H5HalfX, H5HalfY, H5SwapButtons, H5NoButtons,
	H5HideKeys, H5HideModifiers, H5Presence,
};
#endif
