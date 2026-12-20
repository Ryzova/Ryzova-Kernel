/* SPDX-License-Identifier: GPL-3.0-only */
/* Explicitly requested, disposable QEMU test only. Never run on a host bus.
 * nusb/usbd has enumerated the device. No class driver owns it in this VM. */
#include <u.h>
#include <libc.h>
#include <thread.h>
#include "usb.h"
#include "h2.h"

enum { HidGetProtocol = 3, HidSetProtocol = 11 };

int h2readmouse(int, uchar*, int);

static int
enabled(char *path)
{
	char buf[3];
	int fd, n;

	fd = open(path, OREAD);
	if(fd < 0)
		return 0;
	n = read(fd, buf, sizeof buf);
	close(fd);
	return (n == 1 || (n == 2 && buf[1] == 0)) && buf[0] == '1';
}

static int
getprotocol(Dev *dev)
{
	uchar value;

	if(usbcmd(dev, Rd2h|Rclass|Riface, HidGetProtocol, 0, 0, &value, 1) != 1)
		return -1;
	return value;
}

static int
setprotocol(Dev *dev, int value)
{
	return usbcmd(dev, Rh2d|Rclass|Riface, HidSetProtocol, value, 0, nil, 0) == 0 &&
		getprotocol(dev) == value;
}

static int
mouseport(Dev *dev, H2Port *p)
{
	Usbdev *u;
	Conf *c;
	Iface *f;
	Ep *ep;
	int i;

	u = dev->usb;
	if(u == nil || u->vid != 0x0627 || u->did != 1 || u->nconf != 1 ||
	   u->product == nil || strcmp(u->product, "QEMU USB Mouse") != 0)
		return 0;
	c = u->conf[0];
	if(c == nil || c->iface[0] == nil)
		return 0;
	for(i = 1; i < Niface; i++)
		if(c->iface[i] != nil)
			return 0;
	f = c->iface[0];
	if(f->id || f->alt || f->next != nil || f->csp != CSP(3, 1, Pointer))
		return 0;
	ep = f->ep[0];
	if(ep == nil || f->ep[1] != nil || ep->next != nil || ep->id != 1 ||
	   ep->type != Eintr || ep->dir != Ein || ep->attrib != 3 || ep->maxpkt != 4)
		return 0;
	p->key.bus = RzbusUsb;
	p->key.vendor = u->vid;
	p->key.device = u->did;
	p->key.revision = u->dno;
	p->key.classcode = Class(f->csp);
	p->key.subclass = Subclass(f->csp);
	p->key.protocol = Proto(f->csp);
	p->address = dev->id;
	p->number = f->id;
	p->endpoint = 0x80|ep->id;
	p->attributes = ep->attrib;
	p->maximum = ep->maxpkt;
	return 1;
}

int
h2mouse(char *id)
{
	H2Port port = {0};
	H2Lease lease = {0};
	H2Event event;
	char path[48], *end;
	uchar report[5];
	Dev *dev;
	unsigned grant;
	int original, data, ok, n, changed;
	long number;

	if(!enabled("#ec/h2qemu") || !enabled("#ec/nousbrc")){
		fprint(2, "H2 requires a dedicated USB test guest\n");
		return 0;
	}
	number = strtol(id, &end, 10);
	if(*id < '1' || *id > '9' || *end || number < 1 || number > 127)
		return 0;
	argv0 = "h2usb";
	dev = getdev(id);
	if(dev == nil)
		return 0;
	ok = changed = 0;
	data = original = -1;
	if(dev->id != number || !mouseport(dev, &port))
		goto done;
	/* Only open the existing interrupt endpoint. Do not create, reset,
	 * reconfigure or detach any endpoint. The kernel enforces exclusive use. */
	snprint(path, sizeof path, "/dev/usb/ep%ld.1/data", number);
	data = open(path, OREAD|OCEXEC);
	if(data < 0)
		goto done;
	original = getprotocol(dev);
	if(original != 0 && original != 1)
		goto done;
	if(original == 1){
		changed = 1;
		if(!setprotocol(dev, 0))
			goto done;
	}
	port.boot = 1;
	grant = h2grant(&lease, &port, 1);
	if(!grant)
		goto done;
	print("H2_USB_READY\n");
	n = h2readmouse(data, report, sizeof report);
	/* A QEMU mouse can pad a boot report with a zero wheel byte. */
	if(n == 4 && report[3] == 0)
		n = 3;
	if(n != 3 || !h2report(&lease, grant, &port, report, n, &event))
		goto done;
	print("H2_USB_EVENT buttons=%d dx=%d dy=%d\n", event.a, event.b, event.c);
	ok = 1;
done:
	if(lease.pid > 0 && !h2drop(&lease, lease.generation))
		ok = 0;
	if(lease.pid != 0)
		ok = 0;
	if(changed && !setprotocol(dev, original))
		ok = 0;
	if(data >= 0)
		close(data);
	closedev(dev);
	return ok;
}
