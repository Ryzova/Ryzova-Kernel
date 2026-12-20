/* SPDX-License-Identifier: GPL-3.0-only */
/* Opt-in H4 policy on the H3 disposable emulated USB topology. */
#include <u.h>
#include <libc.h>
#include "h4.h"
#ifdef H5_RUNTIME
#include "../h5/h5.h"

static H5Program motion;
static H5Program counts = {{H5Version, Keyboard, 2, 1, H5Pass}};

/* Keep the release check on unmodified keyboard counts. */
unsigned
h5usbopen(H2Port *port)
{
	return h5launch(port, h3probe(port) == Pointer ? &motion : &counts);
}
#endif

static H4Registry registry;
static char **approval;

static int
policy(H2Port *kbd, H2Port *mouse)
{
	H4Package *k, *m;

	if(h3probe(kbd) != Keyboard || h3probe(mouse) != Pointer)
		return 0;
	k = h4pick(&registry, &kbd->key);
	m = h4pick(&registry, &mouse->key);
	print("H4_SCAN keyboard=%s pointer=%s workers=%d\n",
		h4choice(k), h4choice(m), h3count());
	if(!approval)
		return 1;
	if(!k || !m || strcmp(k->token, approval[0]) || strcmp(m->token, approval[1])){
		print("H4_DENIED no matching approval\n");
		return 0;
	}
	print("H4_APPROVED key-counts pointer-events\n");
	return 1;
}

int
h3main(int argc, char **argv)
{
	int pair, ok;

#ifdef H5_RUNTIME
	pair = argc == 6 && !strcmp(argv[1], "pair");
	if(!pair || !h5load(&motion, argv[4], argv[5]) || !h5valid(&motion, Pointer)){
		print("H5_DENIED invalid module or approval\n");
		return 0;
	}
#else
	pair = argc == 4 && !strcmp(argv[1], "pair");
	if(!pair && !(argc == 2 && !strcmp(argv[1], "scan")))
		return 0;
#endif
	approval = pair ? argv+2 : nil;
	if(!h4lock(&registry)){
		print("H4_DENIED registry missing, busy or invalid\n");
		return 0;
	}
	ok = h3pair(pair, policy);
	return h4unlock() && ok;
}
