/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H7_H
#define RYZOVA_H7_H
#include "../h5/h5.h"

enum {
	H7Descriptor = 256,
	H7Packet = 64,
	H7Fields = 80,
	H7Header = 3 + H5Frame,
	H7Ack = 4,
	H7Reply = 5,
};

typedef struct H7Field H7Field;
typedef struct H7Layout H7Layout;
typedef struct H7Session H7Session;

struct H7Field {
	int bit, width, low, high, type, usage;
};

/* Private to the isolated worker in live sessions. */
struct H7Layout {
	int profile, id, length, count;
	H7Field fields[H7Fields];
};

struct H7Session {
	int pid, fd, profile, id, length, next;
};

int h7parse(H7Layout*, int, unsigned char*, int, int);
int h7decode(H7Layout*, unsigned char*, int, unsigned char*);
int h7open(H7Session*, int, unsigned char*, int, int, H5Program*, char*);
int h7read(H7Session*, unsigned char*, int, H2Event*);
int h7close(H7Session*);
void h7hex(char*, unsigned char*, int);
#endif
