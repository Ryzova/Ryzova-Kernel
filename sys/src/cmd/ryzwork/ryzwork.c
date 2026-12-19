/* SPDX-License-Identifier: GPL-3.0-only */
/* Routing and launch policy. The interpreter revalidates its input. */
#ifdef RYZ_PLAN9
#include <u.h>
#include <libc.h>
typedef uvlong Offset;
#define workprint print
#else
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>
typedef unsigned long long Offset;
#define workprint printf
#endif

#ifdef RYZ_PLAN9
#include "universal.h"
#else
#include "../../../../ryzova/compat/macos/universal.h"
#endif

enum { SmallImage = 4*1024*1024 };
typedef struct WorkImage WorkImage;
struct WorkImage {
	int fd;
	Offset bytes,base;
	char *target, *format, *cpu, *mode;
	char diagnostic[80];
};

static unsigned
word(unsigned char *p)
{
	return p[0] | (unsigned)p[1]<<8;
}

static unsigned
dword(unsigned char *p)
{
	return word(p) | word(p+2)<<16;
}

static int
fetch(WorkImage *w, Offset off, unsigned char *buf, unsigned n)
{
	long got;

	if(off > w->bytes || n > w->bytes-off)
		return 0;
	while(n){
		got = pread(w->fd, buf, n, w->base+off);
		if(got <= 0)
			return 0;
		buf += got;
		off += got;
		n -= got;
	}
	return 1;
}

static char*
inspect(WorkImage *w)
{
	unsigned char h[64], pe[26];
	unsigned n, size;
	Offset off;

	w->mode = "buffer";
	if(fat_select(w->fd,w->bytes,SmallImage,&w->base,&w->bytes)<0)
		return "invalid or unsupported universal Mach-O";
	if(w->base)w->mode="universal";
	w->cpu = "amd64";
	if(!fetch(w, 0, h, 4))
		return "unknown executable format";
	if(memcmp(h, "\177ELF", 4) == 0){
		if(!fetch(w, 0, h, 64))
			return "truncated ELF64 header";
		if(h[4] != 2 || h[5] != 1 || h[6] != 1 || (h[7] != 0 && h[7] != 3) || h[8] != 0)
			return "expected little-endian ELF64";
		if(word(h+18) != 62)
			return "unsupported ELF machine: expected AMD64";
		if((word(h+16) != 2 && word(h+16) != 3) || dword(h+20) != 1 ||
		   word(h+52) != 64 || word(h+54) != 56)
			return "unsupported ELF header";
		off = dword(h+32) | (Offset)dword(h+36)<<32;
		n = word(h+56);
		if(!n || n > 32 || off < 64 || off > w->bytes || 56*n > w->bytes-off)
			return "invalid ELF program table";
		if(w->bytes > SmallImage){
			if(word(h+16) != 2 || off+56*n > 4096)
				return "large ELF requires ET_EXEC and first-page program headers";
			w->mode = "segments";
		}
		w->target = "linux";
		w->format = "ELF64";
	}else if(h[0] == 'M' && h[1] == 'Z'){
		if(!fetch(w, 0, h, 64))
			return "truncated Windows DOS header";
		off = dword(h+60);
		if(off < 64 || !fetch(w, off, pe, sizeof pe))
			return "truncated Windows PE header";
		if(memcmp(pe, "PE\0\0", 4))
			return "invalid Windows PE signature";
		if(word(pe+4) != 0x8664){
#ifdef RYZ_PLAN9
			snprint(w->diagnostic, sizeof w->diagnostic,
				"unsupported PE machine 0x%ux: expected AMD64", word(pe+4));
#else
			snprintf(w->diagnostic, sizeof w->diagnostic,
				"unsupported PE machine 0x%x: expected AMD64", word(pe+4));
#endif
			return w->diagnostic;
		}
		n = word(pe+6);
		size = word(pe+20);
		if(!n || size < 112 || word(pe+24) != 0x20b ||
		   size + 40*n > w->bytes-off-24 || !(word(pe+22)&2) || (word(pe+22)&0x2000))
			return "expected PE32+ executable with section table";
		w->target = "windows";
		w->format = "PE32+";
	}else if(dword(h) == 0xfeedfacfU){
		if(!fetch(w, 0, h, 32))
			return "truncated Mach-O64 header";
		if(dword(h+4) == 0x0100000c)
			w->cpu = "arm64";
		else if(dword(h+4) != 0x01000007)
			return "unsupported Mach-O CPU";
		n = dword(h+16);
		size = dword(h+20);
		if(dword(h+12) != 2 || !n || n > size/8 || size > w->bytes-32)
			return "invalid Mach-O executable commands";
		w->target = "macos";
		w->format = "Mach-O64";
	}else
		return "unknown executable format";
	if(w->bytes > SmallImage && strcmp(w->target, "linux"))
		return "Compact PE/Mach-O image exceeds 4 MiB";
	return 0;
}

#include "deps.h"
#include "workspace.h"

/* The inspector and K1 planner use one descriptor until routing is done. */
static char*
openimage(WorkImage *w, char *path)
{
#ifdef RYZ_PLAN9
	Dir *d;

	w->fd = open(path, OREAD);
	if(w->fd < 0)
		return "application file missing";
	d = dirfstat(w->fd);
	if(!d || (d->mode&DMDIR) || d->length < 0){
		free(d);
		close(w->fd);
		return "expected readable application file";
	}
	w->bytes = d->length;
	free(d);
#else
	struct stat st;

	w->fd = open(path, O_RDONLY|O_NONBLOCK);
	if(w->fd < 0)
		return "application file missing";
	if(fstat(w->fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0){
		close(w->fd);
		return "expected readable application file";
	}
	w->bytes = st.st_size;
#endif
	return 0;
}

#include "launch.h"

static char*
command(int argc, char **argv)
{
	static WorkImage w;
	char *err, *op;

	if(argc < 2)
		return "expected ryzwork command";
	op = argv[1];
	if(!strcmp(op, "plan") || !strcmp(op, "launch"))
		return corelaunch(argc-2, argv+2, !strcmp(op, "plan"));
	if(!(!strcmp(op, "libs") && argc == 4) &&
	   !(argc == 3 && (!strcmp(op, "route") || !strcmp(op, "inspect") || !strcmp(op, "deps"))))
		return "usage: ryzwork inspect|route|deps FILE | libs FILE DIR | plan|launch TARGET [OPTIONS] IMAGE [ARGS...]";
	err = openimage(&w, argv[2]);
	if(err)
		return err;
	err = inspect(&w);
	if(!err && (!strcmp(op, "deps") || argc == 4))
		err = dependencies(&w, argc == 4 ? argv[3] : 0, 0);
	close(w.fd);
	if(err || !strcmp(op, "deps") || argc == 4)
		return err;
	if(!strcmp(op, "route"))
		workprint("%s\n", w.target);
	else
#ifdef RYZ_PLAN9
		print("target=%s format=%s cpu=%s bytes=%llud mode=%s execution=compact check=header\n",
#else
		printf("target=%s format=%s cpu=%s bytes=%llu mode=%s execution=compact check=header\n",
#endif
			w.target, w.format, w.cpu, w.bytes, w.mode);
	return 0;
}

#ifdef RYZ_PLAN9
/* Fixed trusted code only. No caller-supplied bytes, path or entry point.
 * These inheritance checks do not constitute a foreign syscall sandbox. */
static volatile int canary = 17;

static void
probe(void)
{
	int token, pid;
	Waitmsg *msg;
	char *value;

	if(rfork(RFNAMEG|RFCENVG|RFFDG) < 0)
		sysfatal("private probe context: %r");
	if(putenv("ryzworkprobe", "parent") < 0 ||
	   bind("/amd64/bin", "/tmp", MREPL) < 0)
		sysfatal("probe setup: %r");
	token = open("/tmp/ryzwork", OREAD);
	if(token < 0 || access("#e/ryzworkprobe", AREAD) < 0)
		sysfatal("probe control: %r");
	pid = rfork(RFPROC|RFCNAMEG|RFCENVG|RFCFDG|RFNOTEG|RFREND|RFNOMNT);
	if(pid < 0)
		sysfatal("worker creation: %r");
	if(pid == 0){
		canary = 42;
		if(dup(token, -1) >= 0)
			_exits("descriptor inherited");
		if(access("#e/ryzworkprobe", AREAD) == 0)
			_exits("environment inherited");
		if(access("/tmp/ryzwork", AREAD) == 0)
			_exits("binding inherited");
		_exits(nil);
	}
	msg = wait();
	if(msg == nil || msg->pid != pid)
		sysfatal("worker wait: %r");
	if(msg->msg[0])
		sysfatal("isolation probe: %s", msg->msg);
	free(msg);
	value = getenv("ryzworkprobe");
	if(canary != 17 || value == nil || strcmp(value, "parent") ||
	   access("/tmp/ryzwork", AREAD) < 0 || dup(token, -1) < 0)
		sysfatal("parent controls changed");
	print("worker=native memory=private fd=clear env=clear binding=clear foreign-native=disabled\n");
	exits(nil);
}

void
main(int argc, char **argv)
{
	char *err;
	int state;

	state = workspace(argc, argv);
	if(state == 0)
		sysfatal("invalid, missing or conflicting workspace");
	if(state == 1)
		exits(nil);
	if(argc == 2 && strcmp(argv[1], "probe") == 0)
		probe();
	err = command(argc, argv);
	if(err)
		sysfatal("%s", err);
	exits(nil);
}
#else
int
main(int argc, char **argv)
{
	char *err;
	int state;

	state = workspace(argc, argv);
	if(state >= 0)
		return !state;
	err = command(argc, argv);
	if(err)
		fprintf(stderr, "%s\n", err);
	return err != 0;
}
#endif
