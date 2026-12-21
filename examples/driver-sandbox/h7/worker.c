/* SPDX-License-Identifier: GPL-3.0-only */
/* No USB library, filesystem reader or module compiler in this worker. */
#include "h7.h"

#ifdef H2_TEST
int fault;
#endif

int
h2worker(unsigned kind)
{
	H7Layout layout;
	H5Program program;
	unsigned char hello[H7Header], desc[H7Descriptor], ack[H7Ack];
	unsigned char request[1+H7Packet], reply[H7Reply], *v;
	int i, n, seq, count;

	if((kind != Pointer && kind != Keyboard) || !h2isolate())
		return 0;
	if(!h2send(0, (unsigned char*)"h7rdy", H2Ready) || !h2recv(0, hello, sizeof hello))
		return 0;
	n = hello[0] | (hello[1]<<8);
	for(i = 0; i < H5Frame; i++)
		program.bytes[i] = hello[3+i];
	count = kind == Keyboard ? 2 : 1;
	if(n <= 0 || n > H7Descriptor || !h5valid(&program, kind) ||
	   program.bytes[2] < count || count*program.bytes[3] > H5Fuel ||
	   !h2recv(0, desc, n) || !h7parse(&layout, kind, desc, n, hello[2]))
		return 0;
	ack[0] = 7;
	ack[1] = kind;
	ack[2] = layout.length;
	ack[3] = layout.id;
	if(!h2send(0, ack, sizeof ack))
		return 0;
	v = reply+2;
	for(seq = 1; seq <= count; seq++){
		if(!h2recv(0, request, layout.length+1) || request[0] != seq ||
		   !h7decode(&layout, request+1, layout.length, v))
			return 0;
		/* Validate the actual release before any masking instructions. */
		if(seq == 2 && (v[0] || v[1] || v[2]))
			return 0;
		if(!h5execute(&program, kind, v))
			return 0;
		reply[0] = seq;
		reply[1] = kind;
#ifdef H2_TEST
		switch(fault){
		case Fexit: return 0;
		case Fstall: h2stall(); return 0;
		case Ftag: reply[0] ^= 1; break;
		case Fkind: reply[1] ^= 3; break;
		case Fvalue: reply[2] = 255; break;
		case Fshort: h2send(0, reply, 3); return 0;
		}
#endif
		if(!h2send(0, reply, sizeof reply))
			return 0;
	}
	return 1;
}
