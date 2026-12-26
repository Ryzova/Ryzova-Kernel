/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H8_H
#define RYZOVA_H8_H
#include "../h6/h6.h"
#include "../h7/h7.h"

enum {
	H8Max = H2MaxWorkers,
	H8Config = 9 + H8Max*25,
	H8Token = 2*(1+H6Device+H8Config)+1,
	H8Binding = 2*(1+H7Descriptor)+1,
};

typedef struct H8Interface H8Interface;
typedef struct H8Device H8Device;

struct H8Interface {
	H2Port port;
	int report;	/* zero means inventory only */
};

struct H8Device {
	int count;
	H8Interface iface[H8Max];	/* indexed by bInterfaceNumber */
	char token[H8Token];
};

/* H9 keeps this snapshot only for the lifetime of an open control channel. */
typedef struct H8Review H8Review;
struct H8Review {
	char device[H8Token];
	char binding[H8Max][H8Binding];
};

int h8request(int, int, char*, char**, H8Review*);
int h8parse(H8Device*, int, unsigned char*, int, unsigned char*, int, int);

/* One control channel per invocation. Only the broker links USB I/O. */
int h8connect(int);
void h8disconnect(void);
int h8snapshot(H8Device*);
int h8descriptor(H8Interface*, unsigned char*);
int h8protocol(int);
int h8select(int, int);
int h8open(H8Interface*);
int h8read(int, unsigned char*);
int h8close(int);
int h8dedicated(void);
#endif
