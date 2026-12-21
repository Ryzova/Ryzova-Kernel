/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>

#ifdef BUILD_DYLIB
static volatile int increment = 1;

int
ryzova_step(int value)
{
    puts("Ryzova14");
    return value + increment;
}
#else
extern int ryzova_step(int);
static volatile int start = 41;
static volatile int result;

int
main(void)
{
    result = ryzova_step(start);
    return result != 42;
}
#endif
