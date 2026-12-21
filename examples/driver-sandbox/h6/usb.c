/* SPDX-License-Identifier: GPL-3.0-only */
/* Dedicated emulated bus only. Borrow the control channel of one address
 * and never create, reset or configure an endpoint. */
#include <u.h>
#include <libc.h>
#include <thread.h>
#include "usb.h"
#include "h6.h"
#include "qemu.h"

static H4Registry registry;

static int
discover(Dev *d, H6Candidate *candidate)
{
	uchar device[H6Device], config[H6Config], active;
	int type;

	type = Rd2h|Rstd|Rdev;
	if(usbcmd(d, type, Rgetdesc, Ddev<<8, 0, device, sizeof device) != sizeof device ||
	   usbcmd(d, type, Rgetdesc, Dconf<<8, 0, config, sizeof config) != sizeof config ||
	   usbcmd(d, type, Rgetconf, 0, 0, &active, 1) != 1)
		return 0;
	if(!h6parse(candidate, d->id, device, sizeof device, config, sizeof config, active)){
		print("H6_UNSUPPORTED descriptor\n");
		return 0;
	}
	return 1;
}

static int
event(int fd, H5Run *r, H2Port *port, H2Event *out)
{
	uchar data[MaxReport+1];
	int n;

	n = h2readusb(fd, data, sizeof data);
	if(n < 1 || (unsigned)n > port->maximum)
		return 0;
	if(port->key.protocol == Pointer && n == 4 && data[3] == 0)
		n = 3;
	return h5report(r, r->handle, port, data, n, out);
}

static int
sample(Dev *d, H6Candidate *candidate, H5Program *program, char *approval)
{
	H5Run r = {0};
	H6Candidate current;
	H2Port port;
	H2Event e, release;
	uchar data[MaxReport+1], empty[MaxReport] = {0};
	char path[48];
	int fd, original, restore, ok;

	port = candidate->port;
	snprint(path, sizeof path, "/dev/usb/ep%d.%d/data", d->id, port.endpoint&15);
	fd = open(path, OREAD|OCEXEC);
	if(fd < 0)
		return 0;
	ok = restore = 0;
	if(!discover(d, &current) || strcmp(current.token, candidate->token))
		goto done;
	original = h2getprotocol(d);
	if(original == 1){
		restore = 1;
		if(!h2setprotocol(d, 0))
			goto done;
	}else if(original != 0)
		goto done;
	port.boot = 1;
	if(!h5start(&r, &port, program, approval))
		goto done;
	print("H6_READY workers=%d\n", h3count());
	if(!event(fd, &r, &port, &e))
		goto done;
	if(e.profile == Keyboard){
		/* A masking module must never manufacture a release. */
		if(h2readusb(fd, data, sizeof data) != MaxReport ||
		   memcmp(data, empty, MaxReport) ||
		   !h5report(&r, r.handle, &port, data, MaxReport, &release) ||
		   release.a || release.b)
			goto done;
	}
	ok = 1;
done:
	if((r.state == H5Active || r.state == H5Failed) && !h5stop(&r, r.handle))
		ok = 0;
	if(restore && !h2setprotocol(d, 1))
		ok = 0;
	if(close(fd) < 0)
		ok = 0;
	if(ok){
		if(e.profile == Pointer)
			print("H6_POINTER buttons=%d dx=%d dy=%d\n", e.a, e.b, e.c);
		else
			print("H6_KEYBOARD keys=%d modifiers=%d released=yes\n", e.a, e.b);
	}
	return ok;
}

int
h3main(int argc, char **argv)
{
	H6Candidate candidate;
	H5Program program;
	H4Package *choice;
	Dev *d;
	int scan, id, ok;
	char path[48];

	scan = argc == 3 && !strcmp(argv[1], "scan");
	if(!scan && !(argc == 7 && !strcmp(argv[1], "run"))){
		fprint(2, "usage: h6usb scan ID | run ID DEVICE PACKAGE MODULE APPROVAL\n");
		return 0;
	}
	id = h6address(argv[2]);
	if(!id || !h2dedicated()){
		fprint(2, "H6_DENIED dedicated USB guest and numeric address required\n");
		return 0;
	}
	if(!scan && !h5load(&program, argv[5], argv[6])){
		print("H6_DENIED module\n");
		return 0;
	}
	if(!h4lock(&registry)){
		print("H6_DENIED registry\n");
		return 0;
	}
	ok = 0;
	snprint(path, sizeof path, "/dev/usb/ep%d.0", id);
	d = opendev(path);
	if(!d || d->id != id || opendevdata(d, ORDWR) < 0 || !discover(d, &candidate)){
		print("H6_DENIED unsupported or unavailable\n");
		goto done;
	}
	if(scan){
		choice = h4pick(&registry, &candidate.port.key);
		print("H6_SCAN id=%d capability=%s package=%s workers=%d\n", id,
			h4cap(candidate.port.key.protocol), h4choice(choice), h3count());
		print("H6_DEVICE %s\n", candidate.token);
		ok = 1;
	}else if(!h6approve(&candidate, &registry, &program, argv[3], argv[4], argv[6]))
		print("H6_DENIED device, package or profile\n");
	else
		ok = sample(d, &candidate, &program, argv[6]);
done:
	if(d)
		closedev(d);
	if(!h3shutdown())
		ok = 0;
	return h4unlock() && ok;
}
