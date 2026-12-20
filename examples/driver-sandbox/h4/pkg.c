/* SPDX-License-Identifier: GPL-3.0-only */
#ifdef H4_NATIVE
#include <u.h>
#include <libc.h>
#else
#include <stdio.h>
#include <string.h>
#define print printf
#endif
#include "h4.h"

static int
action(H4Registry *r, int argc, char **argv, H4Package *p, char *data, int n)
{
	Rzdevkey key = {RzbusUsb, 0, 0, 3, 1, 0, 0};
	H4Package *q;
	int i;

	if(argc == 2 && !strcmp(argv[1], "list")){
		for(i = 0; i < r->count; i++){
			q = &r->items[i];
			print("%s capability=%s\n", q->token, h4cap(q->profile));
		}
		print("installed=%d auto-bind=no\n", r->count);
		return 1;
	}
	if(argc == 4 && !strcmp(argv[1], "match")){
		if(!strcmp(argv[2], "keyboard"))
			key.protocol = Keyboard;
		else if(!strcmp(argv[2], "pointer"))
			key.protocol = Pointer;
		else
			return 0;
		if(!h4id(argv[3], &key.vendor, &key.device))
			return 0;
		q = h4pick(r, &key);
		print("candidate=%s\n", h4choice(q));
		return 1;
	}
	if(argc == 4 && !strcmp(argv[1], "install")){
		if(!h4add(r, p)){
			print("registry full or conflicting package\n");
			return 0;
		}
		if(!h4publish(p, data, n))
			return 0;
		print("installed %s\n", p->token);
		return 1;
	}
	if(argc == 3 && !strcmp(argv[1], "remove")){
		for(i = 0; i < r->count; i++){
			q = &r->items[i];
			if(!strcmp(q->token, argv[2]) && h4remove(q)){
				print("removed %s\n", q->token);
				return 1;
			}
		}
	}
	return 0;
}

static int
command(int argc, char **argv)
{
	H4Registry r;
	H4Package p;
	char data[H4Bytes+1];
	int n, ok;

	if(argc == 1 || (argc == 2 && !strcmp(argv[1], "help"))){
		print("h4pkg init | list | inspect FILE | install FILE APPROVAL\n");
		print("h4pkg match keyboard|pointer VVVV-PPPP | remove APPROVAL\n");
		print("Use a lowercase hex ID. Installation starts no workers.\n");
		return 1;
	}
	if(argc == 2 && !strcmp(argv[1], "init")){
		if(!h4init())
			return 0;
		print("registry ready\n");
		return 1;
	}
	n = 0;
	if((argc == 3 && !strcmp(argv[1], "inspect")) ||
	   (argc == 4 && !strcmp(argv[1], "install"))){
		n = h4read(argv[2], data);
		if(!h4parse(&p, data, n)){
			print("invalid driver package\n");
			return 0;
		}
		if(argc == 3){
			print("approval=%s capability=%s\n", p.token, h4cap(p.profile));
			return 1;
		}
		if(strcmp(p.token, argv[3])){
			print("approval mismatch\n");
			return 0;
		}
	}
	if(!h4lock(&r)){
		print("registry missing, busy or invalid\n");
		return 0;
	}
	ok = action(&r, argc, argv, &p, data, n);
	return h4unlock() && ok;
}

#ifdef H4_NATIVE
void
main(int argc, char **argv)
{
	if(!command(argc, argv))
		sysfatal("H4 package operation rejected");
	exits(nil);
}
#else
int
main(int argc, char **argv)
{
	if(command(argc, argv))
		return 0;
	fprintf(stderr, "H4 package operation rejected\n");
	return 1;
}
#endif
