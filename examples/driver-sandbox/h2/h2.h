/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H2_H
#define RYZOVA_H2_H
#include "../worker.h"
#include "ryzovadrvmatch.h"

enum {
	H2MaxWorkers = 4,
#ifdef H3_BROKER
	H2Slots = H2MaxWorkers,
#else
	H2Slots = 1,
#endif
	H2Ready = 5,
	H2Reply = Tag + 1 + Fields,
	H2Deadline = 1500,
	H2MaxSerial = 0x7fffffff,
};

typedef struct H2Port H2Port;
typedef struct H2Lease H2Lease;
typedef struct H2Event H2Event;

struct H2Port {
	Rzdevkey key;
	unsigned address, number, endpoint, attributes, maximum, boot;
};

struct H2Lease {
	H2Port port;
	unsigned generation, serial;
	int fd, pid, pending;
};

struct H2Event {
	unsigned profile;
	int a, b, c;
};

/* A zero-initialized lease belongs to one single-threaded broker. */
int h2profile(H2Port*);
unsigned h2grant(H2Lease*, H2Port*, int);
int h2submit(H2Lease*, unsigned, H2Port*, unsigned char*, unsigned long);
int h2collect(H2Lease*, unsigned, H2Event*);
int h2report(H2Lease*, unsigned, H2Port*, unsigned char*, unsigned long, H2Event*);
int h2drop(H2Lease*, unsigned);
int h2worker(unsigned);
int h2checks(void);
int h2fixture(unsigned, char*, H2Event*);
void h2failed(int);
#ifdef H3_BROKER
int h3main(int, char**);
#endif

/* Process adapter, implemented by either native.c or host.c. */
int h2start(unsigned, int*);
int h2stop(int, int);
int h2isolate(void);
int h2send(int, unsigned char*, int);
int h2recv(int, unsigned char*, int);
void h2say(char*);

#ifdef H2_TEST
enum { Fnormal, Fsetup, Fexit, Fstall, Ftag, Fkind, Fvalue, Fshort };
extern int fault;
void h2stall(void);
#endif
#endif
