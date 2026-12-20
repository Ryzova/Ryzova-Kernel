/* SPDX-License-Identifier: GPL-3.0-only */
/* Test binary only. Runs behind the same framing and syscall filter. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "worker.h"

int
decode(unsigned profile, const unsigned char *r, unsigned long n, unsigned char event[Fields])
{
	static const unsigned char oversized[40] = {0};

	if(profile != Pointer || n != 3)
		return 0;
	switch(r[0]){
	case 0:
		(void)syscall(SYS_openat, AT_FDCWD, "/dev/null", O_RDONLY, 0);
		break;
	case 1:
		if(write(1, "x", 1) != 1)
			_exit(24);
		break;
	case 2:
		if(write(0, oversized, sizeof oversized) != sizeof oversized)
			_exit(25);
		break;
	case 3:
		event[0] = 8;  /* invalid button mask */
		event[1] = event[2] = 127;
		return 1;
	case 4:
		_exit(23);
	case 5:
		/* A second read blocks until the broker times out. */
		if(read(0, event, Fields) != Fields)
			_exit(26);
		break;
	}
	return 0;
}
