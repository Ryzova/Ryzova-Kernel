/* SPDX-License-Identifier: GPL-3.0-only */
/* One descriptor and one short sample per isolated process. */
#ifdef H7_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <string.h>
#endif
#include "h7.h"

void
h7hex(char *out, unsigned char *buf, int n)
{
	char *hex = "0123456789abcdef";

	while(n-- > 0){
		*out++ = hex[*buf>>4];
		*out++ = hex[*buf++&15];
	}
	*out = 0;
}

int
h7close(H7Session *s)
{
	if(!s || s->pid <= 0)
		return 0;
	if(!h2stop(s->pid, s->fd)){
		s->pid = -1;
		return 0;
	}
	s->pid = 0;
	return 1;
}

int
h7open(H7Session *s, int profile, unsigned char *desc, int n, int maximum,
	H5Program *program, char *approval)
{
	unsigned char hello[H7Header], ready[H2Ready], ack[H7Ack];
	int pid, fd;

	if(!s || s->pid || !desc || n < 1 || n > H7Descriptor ||
	   maximum < 1 || maximum > H7Packet || !h5valid(program, profile) ||
	   !h5approved(program, approval) || (profile == Keyboard && program->bytes[2] < 2))
		return 0;
	pid = h2start(profile, &fd);
	if(pid <= 0)
		return 0;
	s->pid = pid;
	s->fd = fd;
	hello[0] = n;
	hello[1] = n>>8;
	hello[2] = maximum;
	memcpy(hello+3, program->bytes, H5Frame);
	if(!h2recv(fd, ready, H2Ready) || memcmp(ready, "h7rdy", H2Ready) ||
	   !h2send(fd, hello, sizeof hello) || !h2send(fd, desc, n) ||
	   !h2recv(fd, ack, sizeof ack) || ack[0] != 7 || ack[1] != profile ||
	   ack[2] <= (ack[3] != 0) || ack[2] > maximum){
		h7close(s);
		return 0;
	}
	s->profile = profile;
	s->length = ack[2];
	s->id = ack[3];
	s->next = 1;
	return 1;
}

int
h7read(H7Session *s, unsigned char *data, int n, H2Event *out)
{
	unsigned char request[1+H7Packet], reply[H7Reply], *v;
	H2Event event;

	if(!s || s->pid <= 0 || !out || !data || s->next > (s->profile == Keyboard ? 2 : 1))
		return 0;
	if(n != s->length || n < 1 || n > H7Packet || (s->id && data[0] != s->id))
		goto failed;
	request[0] = s->next;
	memcpy(request+1, data, n);
	if(!h2send(s->fd, request, n+1) || !h2recv(s->fd, reply, sizeof reply) ||
	   reply[0] != s->next || reply[1] != s->profile)
		goto failed;
	event.profile = s->profile;
	v = reply+2;
	event.a = v[0];
	if(event.profile == Keyboard){
		if(v[0] > 6 || v[1] > 8 || v[2] || (s->next == 2 && (v[0] || v[1])))
			goto failed;
		event.b = v[1];
		event.c = 0;
	}else{
		if(v[0] > 7 || v[1] == 255 || v[2] == 255)
			goto failed;
		event.b = v[1]-127;
		event.c = v[2]-127;
	}
	s->next++;
	*out = event;
	return 1;
failed:
	h7close(s);
	return 0;
}
