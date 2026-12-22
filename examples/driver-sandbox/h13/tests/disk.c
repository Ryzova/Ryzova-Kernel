/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../h13.h"

void
h13testfault(char *s)
{
	if(!s)
		return;
	if(!strcmp(s, "outside"))
		fault = Ftag;
	if(!strcmp(s, "oversize"))
		fault = Fkind;
	if(!strcmp(s, "fakefile"))
		fault = Fshort;
}

int
h13testread(unsigned lba, unsigned char *data, int n)
{
	FILE *image;
	char *s;
	static int once;

	assert(n == H13Sector);
	s = getenv("H12_CASE");
	if(s && !strcmp(s, "fragment") && lba == 20000 && !once++)
		return 0;
	image = fopen(getenv("H13_DISK"), "rb");
	assert(image && !fseek(image, lba*H13Sector, SEEK_SET));
	assert(fread(data, 1, n, image) == (size_t)n);
	assert(!fclose(image));
	return 1;
}
