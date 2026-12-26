/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZOVA_H10_H
#define RYZOVA_H10_H
#include "../h9/h9.h"

enum { H10Ports = 4 };
int h10hold(void);
int h10slot(void);
void h10print(char*, ...);
int h10done(void);
int h9watch(int, char**);
#endif
