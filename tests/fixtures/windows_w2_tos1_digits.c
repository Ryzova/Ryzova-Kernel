/* SPDX-License-Identifier: GPL-3.0-only */
static volatile unsigned values[] = {3, 1, 4, 1, 5, 9};
unsigned entry(void) {
    unsigned sum=0;
    for(unsigned i=0;i<sizeof(values)/sizeof(values[0]);i++)
        sum=10*sum+values[i];
    return sum;
}
