/* SPDX-License-Identifier: GPL-3.0-only */
/* Only for a disposable QEMU guest with emulated input and no USB passthrough. */
#include <u.h>
#include <libc.h>
#include <thread.h>
#include "usb.h"
#include "h3.h"
#include "qemu.h"
#ifdef H5_RUNTIME
#include "../h5/h5.h"
#endif

typedef struct Input Input;
struct Input {
	Dev *dev;
	H2Port port;
	int data, restore;
	unsigned handle;
};

/* Discover existing interrupt endpoints. Reject duplicate profiles rather
 * than guessing which device the caller meant to use. No worker yet. */
static int
discover(Input *inputs)
{
	Dir *dirs;
	Dev *dev;
	H2Port p;
	int fd, i, n, kind, ok;
	char id[12], *s, *end;
	long number;

	fd = open("/dev/usb", OREAD);
	if(fd < 0)
		return 0;
	dirs = nil;
	n = dirreadall(fd, &dirs);
	close(fd);
	ok = 0;
	for(i = 0; i < n; i++){
		s = dirs[i].name;
		if(strncmp(s, "ep", 2) || s[2] < '1' || s[2] > '9')
			continue;
		number = strtol(s+2, &end, 10);
		if(number < 1 || number > 127 || strcmp(end, ".1"))
			continue;
		snprint(id, sizeof id, "%ld", number);
		dev = getdev(id);
		if(dev == nil)
			goto done;
		kind = h2usbport(dev, &p);
		if(!kind || dev->id != number || inputs[kind].dev != nil){
			closedev(dev);
			goto done;
		}
		inputs[kind].dev = dev;
		inputs[kind].port = p;
	}
	ok = inputs[Keyboard].dev != nil && inputs[Pointer].dev != nil;
done:
	free(dirs);
	return ok;
}

static int
claim(Input *d)
{
	char path[48];
	int protocol;

	snprint(path, sizeof path, "/dev/usb/ep%d.1/data", d->dev->id);
	d->data = open(path, OREAD|OCEXEC);
	if(d->data < 0)
		return 0;
	protocol = h2getprotocol(d->dev);
	if(protocol == 1){
		d->restore = 1;
		if(!h2setprotocol(d->dev, 0))
			return 0;
	}else if(protocol != 0)
		return 0;
	d->port.boot = 1;
#ifdef H5_RUNTIME
	d->handle = h5usbopen(&d->port);
#else
	d->handle = h3open(&d->port, 1);
#endif
	return d->handle != 0;
}

static int
release(Input *d)
{
	int ok;

	ok = 1;
	if(d->restore && !h2setprotocol(d->dev, 1))
		ok = 0;
	if(d->data >= 0 && close(d->data) < 0)
		ok = 0;
	if(d->dev != nil)
		closedev(d->dev);
	return ok;
}

static int
sample(Input *kbd, Input *mouse)
{
	uchar buf[MaxReport+1];
	H2Event key, motion;
	int n;

	if(!claim(kbd) || !claim(mouse) || h3count() != 2)
		return 0;
	print("H3_PAIR_READY workers=2\n");
	n = h2readusb(kbd->data, buf, sizeof buf);
	if(n != 8 || !h3submit(kbd->handle, &kbd->port, buf, n))
		return 0;
	n = h2readusb(mouse->data, buf, sizeof buf);
	if(n == 4 && buf[3] == 0)
		n = 3;
	if(n != 3 || !h3submit(mouse->handle, &mouse->port, buf, n))
		return 0;
	if(!h3collect(mouse->handle, &motion) || !h3collect(kbd->handle, &key))
		return 0;
	print("H3_MOUSE buttons=%d dx=%d dy=%d\n", motion.a, motion.b, motion.c);
	print("H3_KEYBOARD keys=%d modifiers=%d\n", key.a, key.b);
	/* Only aggregate counts leave the decoder. Require a release report. */
	n = h2readusb(kbd->data, buf, sizeof buf);
	if(n != 8 || !h3submit(kbd->handle, &kbd->port, buf, n) ||
	   !h3collect(kbd->handle, &key) || key.a || key.b)
		return 0;
	print("H3_KEYBOARD_RELEASED\n");
	return 1;
}

int
h3pair(int pair, int (*policy)(H2Port*, H2Port*))
{
	Input inputs[Pointer+1];
	Input *kbd, *mouse;
	int ok;

	if(!h2dedicated()){
		fprint(2, "H3 requires a dedicated USB test guest\n");
		return 0;
	}
	memset(inputs, 0, sizeof inputs);
	kbd = &inputs[Keyboard];
	mouse = &inputs[Pointer];
	kbd->data = mouse->data = -1;
	ok = discover(inputs);
	if(ok){
		print("H3_DISCOVER keyboard=%d mouse=%d workers=%d\n",
			kbd->dev->id, mouse->dev->id, h3count());
		/* Evaluate registry policy before opening either interrupt endpoint. */
		if(policy != nil)
			ok = policy(&kbd->port, &mouse->port);
		if(ok && pair)
			ok = sample(kbd, mouse);
	}
	if(!h3shutdown())
		ok = 0;
	if(!release(mouse))
		ok = 0;
	if(!release(kbd))
		ok = 0;
	return ok;
}

#ifndef H4_BROKER
int
h3main(int argc, char **argv)
{
	if(argc != 2 || (strcmp(argv[1], "list") && strcmp(argv[1], "pair")))
		return 0;
	return h3pair(!strcmp(argv[1], "pair"), nil);
}
#endif
