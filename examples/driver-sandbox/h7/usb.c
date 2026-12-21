/* SPDX-License-Identifier: GPL-3.0-only */
/* Report protocol only, inside a disposable H6-compatible USB guest. */
#include <u.h>
#include <libc.h>
#include <thread.h>
#include "usb.h"
#include "../h6/h6.h"
#include "h7.h"
#include "qemu.h"

typedef struct Device Device;
struct Device {
	H6Candidate candidate;
	uchar desc[H7Descriptor+1];
	int length;
};
static H4Registry registry;

static int
discover(Dev *d, Device *device)
{
	uchar info[H6Device], config[H6Config], active;
	int type, n;

	type = Rd2h|Rstd|Rdev;
	if(usbcmd(d, type, Rgetdesc, Ddev<<8, 0, info, sizeof info) != sizeof info ||
	   usbcmd(d, type, Rgetdesc, Dconf<<8, 0, config, sizeof config) != sizeof config ||
	   usbcmd(d, type, Rgetconf, 0, 0, &active, 1) != 1 ||
	   !h6parse(&device->candidate, d->id, info, sizeof info, config, sizeof config, active))
		return 0;
	/* H6 verified the exact config, interface and HID declaration. Only the
	 * isolated worker interprets the variable-length report descriptor. */
	n = config[25] | (config[26]<<8);
	if(n < 1 || n > H7Descriptor ||
	   usbcmd(d, Rd2h|Rstd|Riface, Rgetdesc, Dreport<<8, 0, device->desc, n+1) != n)
		return 0;
	device->length = n;
	return 1;
}

static int
matches(Dev *d, Device *approved)
{
	Device current;

	return discover(d, &current) && !strcmp(current.candidate.token, approved->candidate.token) &&
		current.length == approved->length && !memcmp(current.desc, approved->desc, current.length);
}

static int
start(H7Session *s, Device *device, H5Program *p, char *token)
{
	H2Port *port;

	port = &device->candidate.port;
	return h7open(s, port->key.protocol, device->desc, device->length, port->maximum, p, token);
}

static int
inspect(Device *device, char *descriptor)
{
	H7Session s = {0};
	H5Program pass = {{1, Pointer, 2, 1, H5Pass}};
	char token[H5Token];
	H2Port *p;

	p = &device->candidate.port;
	pass.bytes[1] = p->key.protocol;
	h5token(&pass, token);
	if(!start(&s, device, &pass, token) || !h7close(&s))
		return 0;
	print("H7_SCAN id=%d bytes=%d report-id=%d package=%s\n", p->address, s.length, s.id,
		h4choice(h4pick(&registry, &p->key)));
	print("H7_DEVICE %s\nH7_DESCRIPTOR %s\n", device->candidate.token, descriptor);
	return 1;
}

static int
sample(Dev *d, Device *device, H5Program *program, char *approval)
{
	H7Session s = {0};
	H2Port *p;
	H2Event e, release;
	char path[48];
	uchar data[H7Packet+1];
	int fd, protocol, restore, ok, n;

	/* Validate the layout in isolation before opening the input endpoint. */
	if(!start(&s, device, program, approval))
		return 0;
	p = &device->candidate.port;
	snprint(path, sizeof path, "/dev/usb/ep%d.%d/data", d->id, p->endpoint&15);
	fd = open(path, OREAD|OCEXEC);
	restore = ok = 0;
	if(fd < 0 || !matches(d, device))
		goto done;
	protocol = h2getprotocol(d);
	if(protocol == 0){
		restore = 1;
		if(!h2setprotocol(d, 1) || !matches(d, device))
			goto done;
	}else if(protocol != 1)
		goto done;
	print("H7_READY protocol=report\n");
	n = h2readusb(fd, data, sizeof data);
	if(!h7read(&s, data, n, &e))
		goto done;
	if(e.profile == Keyboard){
		n = h2readusb(fd, data, sizeof data);
		if(!h7read(&s, data, n, &release))
			goto done;
	}
	ok = 1;
done:
	if(s.pid > 0 && !h7close(&s))
		ok = 0;
	if(restore && !h2setprotocol(d, 0))
		ok = 0;
	if(fd >= 0 && close(fd) < 0)
		ok = 0;
	if(ok){
		if(e.profile == Pointer)
			print("H7_POINTER buttons=%d dx=%d dy=%d\n", e.a, e.b, e.c);
		else
			print("H7_KEYBOARD keys=%d modifiers=%d released=yes\n", e.a, e.b);
	}
	return ok;
}

int
h3main(int argc, char **argv)
{
	Dev *d;
	Device device;
	H5Program program;
	char path[48], descriptor[2*H7Descriptor+1];
	int scan, id, ok;

	scan = argc == 3 && !strcmp(argv[1], "scan");
	if(!scan && !(argc == 8 && !strcmp(argv[1], "run"))){
		fprint(2, "usage: h7usb scan ID | run ID DEVICE DESCRIPTOR PACKAGE MODULE APPROVAL\n");
		return 0;
	}
	id = h6address(argv[2]);
	if(!id || !h2dedicated()){
		fprint(2, "H7_DENIED dedicated USB guest and numeric address required\n");
		return 0;
	}
	if(!scan && !h5load(&program, argv[6], argv[7])){
		print("H7_DENIED module\n");
		return 0;
	}
	if(!h4lock(&registry)){
		print("H7_DENIED registry\n");
		return 0;
	}
	ok = 0;
	snprint(path, sizeof path, "/dev/usb/ep%d.0", id);
	d = opendev(path);
	if(!d || d->id != id || opendevdata(d, ORDWR) < 0 || !discover(d, &device)){
		print("H7_DENIED unsupported or unavailable\n");
		goto done;
	}
	h7hex(descriptor, device.desc, device.length);
	if(scan)
		ok = inspect(&device, descriptor);
	else if(strcmp(descriptor, argv[4]) ||
	   !h6approve(&device.candidate, &registry, &program, argv[3], argv[5], argv[7]))
		print("H7_DENIED descriptor, device, package or profile\n");
	else
		ok = sample(d, &device, &program, argv[7]);
done:
	if(d)
		closedev(d);
	return h4unlock() && ok;
}
