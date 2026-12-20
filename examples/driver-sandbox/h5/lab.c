/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H5_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <stdio.h>
#include <string.h>
#define print printf
#endif
#include "../h4/h4.h"
#include "h5.h"

static int
packet(char *s, unsigned char *data, int n)
{
	int i, v;

	if((unsigned long)strlen(s) != (unsigned long)(2*n))
		return 0;
	for(i = 0; i < n*2; i++){
		v = s[i];
		if(v >= '0' && v <= '9')
			v -= '0';
		else if(v >= 'a' && v <= 'f')
			v -= 'a'-10;
		else
			return 0;
		if((i&1) == 0)
			data[i/2] = v<<4;
		else
			data[i/2] |= v;
	}
	return 1;
}

static int
run(H5Program *program, char *approval, int count, char **args)
{
	H2Port port = {{RzbusUsb, 0xaa01, 1, 3, 1, 0, 1}, 1, 0, 0x81, 3, 8, 1};
	H5Run r = {0};
	H2Event e;
	unsigned char data[MaxReport];
	int i, n, ok;

	port.key.protocol = program->bytes[1];
	n = port.key.protocol == Keyboard ? 8 : 3;
	if(count > program->bytes[2] || count*program->bytes[3] > H5Fuel ||
	   !h5start(&r, &port, program, approval))
		return 0;
	ok = 1;
	for(i = 0; i < count; i++){
		if(!packet(args[i], data, n) || !h5report(&r, r.handle, &port, data, n, &e)){
			ok = 0;
			break;
		}
		if(e.profile == Pointer)
			print("H5 pointer buttons=%d dx=%d dy=%d\n", e.a, e.b, e.c);
		else
			print("H5 keyboard keys=%d modifiers=%d\n", e.a, e.b);
	}
	if(r.state != H5Closed && !h5stop(&r, r.handle))
		ok = 0;
	return ok;
}

int
h3main(int argc, char **argv)
{
	H5Program program;
	char buf[H4Bytes+1], token[H5Token];
	int n, ok;

	if(argc == 1)
		return h5checks();
	if(argc == 3 && !strcmp(argv[1], "inspect")){
		n = h4read(argv[2], buf);
		if(!h5compile(&program, buf, n))
			return 0;
		h5token(&program, token);
		print("H5 approval=%s capability=%s reports=%d ops=%d fuel=%d\n",
			token, h4cap(program.bytes[1]), program.bytes[2], program.bytes[3], H5Fuel);
		return 1;
	}
	if(argc >= 5 && !strcmp(argv[1], "run") && h5load(&program, argv[2], argv[3])){
		ok = run(&program, argv[3], argc-4, argv+4);
		return h3shutdown() && ok;
	}
	h2say("usage: h5lab inspect MODULE | run MODULE APPROVAL HEX ...");
	return 0;
}
