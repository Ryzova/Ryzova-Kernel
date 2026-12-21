/* SPDX-License-Identifier: GPL-3.0-only */
/* Deterministic negative tests of the native setup sequence. These stand-ins
 * model success and failure of calls, never actual Ryzova enforcement. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

enum {
	RFCNAMEG = 1, RFCENVG = 2, RFFDG = 4, RFNOTEG = 8,
	RFREND = 16, RFNOMNT = 32, OREAD = 0, OWRITE = 1, AEXIST = 0,
};
enum {
	Success, Fork, Cwd, FirstOpen, SecondOpen, ReadStart, ReadEnd,
	CloseExtra, CloseListing, Leftover, BadName, NoChannel, NoListing,
	MaskOpen, MaskShort, MaskClose, Drivers, Fds, Environ, Proc, Bus, MappedBus, Bin, Path,
	FreshPipe, LostSocket, Last,
};
typedef struct { char *name; } Dir;

static int fail, stage, listing, readpos, extra, probes;

static int
rfork(int flags)
{
	assert(stage++ == 0);
	assert(flags == (RFCNAMEG|RFCENVG|RFFDG|RFNOTEG|RFREND|RFNOMNT));
	return fail == Fork ? -1 : 0;
}

static int
chdir(char *s)
{
	assert(stage++ == 1 && !strcmp(s, "/"));
	return fail == Cwd ? -1 : 0;
}

static int
open(char *s, int mode)
{
	if(!strcmp(s, "#d")){
		assert(mode == OREAD && stage == 2 && listing < 2);
		readpos = 0;
		listing++;
		if(fail == LostSocket)
			return 0;
		return fail == (listing == 1 ? FirstOpen : SecondOpen) ? -1 : 1;
	}
	assert(stage++ == 2 && listing == 2 && !extra);
	assert(mode == OWRITE && !strcmp(s, "#c/drivers"));
	return fail == MaskOpen ? -1 : 1;
}

static long
dirread(int fd, Dir **out)
{
	static Dir entries[] = {{"0"}, {"0ctl"}, {"1"}, {"1ctl"}, {"4999"}, {"4999ctl"}};
	static Dir bad = {"4999x"};

	assert(fd == 1 && stage == 2);
	if(readpos++ == 0){
		if(fail == ReadStart)
			return -1;
		*out = entries + (fail == NoChannel);
		return fail == NoChannel ? 1 : 2;
	}
	if(readpos == 2){
		*out = entries+2+(fail == NoListing);
		return fail == NoListing ? 1 : 2;
	}
	if(readpos == 3 && (extra || fail == Leftover)){
		*out = fail == BadName ? &bad : entries+4;
		return fail == BadName ? 1 : 2;
	}
	return fail == ReadEnd ? -1 : 0;
}

static int
close(int fd)
{
	if(fail == LostSocket && fd == 0)
		return 0;
	if(fd == 4999){
		assert(stage == 2 && extra);
		extra = 0;
		return fail == CloseExtra ? -1 : 0;
	}
	assert(fd == 1);
	if(stage == 2)
		return fail == CloseListing ? -1 : 0;
	assert(stage++ == 4);
	return fail == MaskClose ? -1 : 0;
}

static long
write(int fd, char *s, long n)
{
	assert(stage++ == 3 && fd == 1 && n == 7 && !strcmp(s, "chdev ~"));
	return fail == MaskShort ? 6 : 7;
}

static int
access(char *s, int mode)
{
	static char *names[] = {"#c/drivers", "#d", "#e", "#p", "#u/usb", "/dev/usb", "/bin/rc", "./h2lab"};

	assert(stage == 5 && mode == AEXIST && probes < 8 && !strcmp(s, names[probes]));
	return fail == Drivers+probes++ ? 0 : -1;
}

static int
pipe(int *p)
{
	(void)p;
	assert(stage++ == 5 && probes == 8);
	return fail == FreshPipe ? 0 : -1;
}

#define free(x) ((void)(x))
#include "isolate9.h"
#undef free

int
main(void)
{
	for(fail = Success; fail < Last; fail++){
		stage = listing = readpos = probes = 0;
		extra = 1;
		assert(h2isolate() == (fail == Success));
		if(fail == Success)
			assert(stage == 6 && !extra && probes == 8);
	}
	printf("PASS native isolation control flow, 1 success and %d simulated failures\n", Last-1);
	return 0;
}
