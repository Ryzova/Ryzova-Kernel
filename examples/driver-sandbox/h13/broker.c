/* SPDX-License-Identifier: GPL-3.0-only */
/* Single request, single drive. There is no filesystem or device path RPC. */
#ifdef H11_NATIVE
#include <u.h>
#include <libc.h>
#define fileentry(filename,amount) print("H13_FILE %s bytes=%ud\n", filename, amount)
#else
#include <stdio.h>
#include <string.h>
#define print printf
#define fileentry(filename,amount) printf("H13_FILE %s bytes=%u\n", filename, amount)
#endif
#include "h13.h"

typedef struct Result Result;
struct Result {
	H13Byte buf[H12Max];
	unsigned value;
	int kind;
};

static int
validrows(H13Byte *buf, unsigned count)
{
	unsigned i, j;
	H13Byte *row;

	for(i = 0; i < count; i++){
		row = buf+i*H13Row;
		if(row[H13Name-1] || !h13name((char*)row) || row[H13Name] > 1 ||
		   (row[H13Name] && h13get(row+H13Name+1)))
			return 0;
		for(j = 0; j < i; j++)
			if(!strcmp((char*)row, (char*)buf+j*H13Row))
				return 0;
	}
	return 1;
}

static int
exchange(H12Port *p, int fd, H13Byte *args, Result *r)
{
	H13Byte msg[5], sector[H13Sector], ack;
	unsigned blocks, value, bytes, reads;
	int type;

	if(!h2recv(fd, msg, H2Ready) || memcmp(msg, "h13ok", H2Ready) ||
	   !h2send(fd, args, H13Args))
		return 0;
	blocks = h13get(args+1);
	reads = bytes = 0;
	for(;;){
		if(!h2recv(fd, msg, sizeof msg))
			return 0;
		type = msg[0];
		value = h13get(msg+1);
		if(type != H13Meta && type != H13Data)
			break;
		if(reads++ == H13Budget || value >= blocks)
			return 0;
		if(type == H13Meta){
			if(bytes || !h12sector(p, blocks, value, sector) ||
			   !h2send(fd, sector, sizeof sector))
				return 0;
		}else{
			if(args[0] == H13List || bytes == H12Max ||
			   !h12sector(p, blocks, value, r->buf+bytes))
				return 0;
			bytes += H13Sector;
			ack = H13Data;
			if(!h2send(fd, &ack, 1))
				return 0;
		}
	}
	r->kind = type;
	r->value = value;
	if(type == H13Deny)
		return !value && !bytes;
	if(!reads)
		return 0;
	if(type == H13Directory)
		return args[0] == H13List && value <= H13Entries &&
			(!value || h2recv(fd, r->buf, value*H13Row)) && validrows(r->buf, value);
	return type == H13File && args[0] != H13List && value <= H12Max &&
		(value+H13Sector-1)/H13Sector == bytes/H13Sector;
}

/* Escape all controls, high bytes and literal backslashes, even inside
 * a file that looks like text. Never use media bytes as a format string. */
static void
showfile(H13Byte *data, unsigned size, int hex)
{
	char line[4*H12Row+1], *digits = "0123456789abcdef";
	unsigned i, j, n, c;

	while(size){
		n = size > H12Row ? H12Row : size;
		if(hex){
			h7hex(line, data, n);
			print("H13_HEX %s\n", line);
		}else{
			j = 0;
			for(i = 0; i < n; i++){
				c = data[i];
				if(c >= 32 && c < 127 && c != 92)
					line[j++] = c;
				else{
					line[j++] = 92;
					line[j++] = 'x';
					line[j++] = digits[c>>4];
					line[j++] = digits[c&15];
				}
			}
			line[j] = 0;
			print("H13_TEXT %s\n", line);
		}
		data += n;
		size -= n;
	}
}

int
h13request(H12Port *p, int op, char *path)
{
	H11Capacity cap;
	H13Byte args[H13Args], *row;
	Result r;
	int pid, fd, ok;
	unsigned i;

	memset(args, 0, sizeof args);
	args[0] = op;
	if(!h13path((char*)args+5, path)){
		print("H13_DENIED path\n");
		return 1;
	}
	if(!h12current(p) || !h11measure(&p->match, &cap) || !h12current(p))
		return 0;
	if(cap.block != H13Sector){
		print("H13_DENIED sector size\n");
		return 1;
	}
	h13put(args+1, cap.bytes/H13Sector);
	pid = h2start(H13FS, &fd);
	if(pid <= 0)
		return 0;
	ok = exchange(p, fd, args, &r);
	if(!h2stop(pid, fd) || !ok || !h12current(p))
		return 0;
	if(r.kind == H13Deny)
		print("H13_DENIED filesystem or entry\n");
	else{
		if(r.kind == H13Directory){
			print("H13_LIST entries=%d\n", (int)r.value);
			for(i = 0; i < r.value; i++){
				row = r.buf+i*H13Row;
				if(row[H13Name])
					print("H13_DIR %s\n", (char*)row);
				else
					fileentry((char*)row, h13get(row+H13Name+1));
			}
		}else{
			print("H13_CONTENT bytes=%d\n", (int)r.value);
			showfile(r.buf, r.value, op == H13Hex);
		}
		print("H13_END generation=%d\n", p->generation);
	}
	return 1;
}
