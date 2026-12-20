/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H4_H
#define RYZOVA_H4_H
#include "../h3/h3.h"

enum { H4Bytes = 256, H4Limit = 8, H4Name = 21, H4Token = 56 };

typedef struct H4Package H4Package;
typedef struct H4Registry H4Registry;

struct H4Package {
	char name[H4Name], token[H4Token];
	int profile, exact;
	unsigned vendor, product;
};

struct H4Registry {
	H4Package items[H4Limit];
	int count;
};

int h4parse(H4Package*, char*, int);
int h4add(H4Registry*, H4Package*);
H4Package *h4pick(H4Registry*, Rzdevkey*);
char *h4cap(int);
char *h4choice(H4Package*);
int h4id(char*, unsigned*, unsigned*);

/* Only a successful lock requires unlock. All changes happen under it. */
int h4init(void);
int h4lock(H4Registry*);
int h4unlock(void);
int h4read(char*, char*);
int h4publish(H4Package*, char*, int);
int h4remove(H4Package*);
#endif
