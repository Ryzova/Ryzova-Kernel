/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H6_H
#define RYZOVA_H6_H
#include "../h4/h4.h"
#include "../h5/h5.h"

enum {
	H6Device = 18,
	H6Config = 9+9+9+7,
	H6Token = 2*(1+H6Device+H6Config)+1,
};

typedef struct H6Candidate H6Candidate;
struct H6Candidate {
	H2Port port;
	char token[H6Token];
};

int h6address(char*);
int h6parse(H6Candidate*, unsigned, unsigned char*, int, unsigned char*, int, unsigned);
int h6approve(H6Candidate*, H4Registry*, H5Program*, char*, char*, char*);
#endif
