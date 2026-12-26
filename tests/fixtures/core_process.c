/* SPDX-License-Identifier: GPL-3.0-only */
/* Use the same planner, state machine and byte capture as the native job. */
#define main inspector_main
#include "../../sys/src/cmd/ryzwork/ryzwork.c"
#undef main
#include "../../sys/src/cmd/ryzwork/process.h"
#include "../../sys/src/cmd/ryzwork/parallel.h"
#include <assert.h>

static void lifecycle(void)
{
	static K4Record r;
	char line[K4Line], chunk[4096];
	int i, op, next, state;

	assert(k4validid("4") && k4validid("4294967300"));
	assert(!k4validid("") && !k4validid("0") && !k4validid("01"));
	assert(!k4validid("1/ctl") && !k4validid("123456789012345678901"));
	assert(k4operation("pause")==K4Pause && k4operation("wait")==K4Wait);
	assert(!k4operation("kill") && !k4operation("stop 1"));
	for(state=K4Held; state<=K4Stopped; state++){
		for(op=K4Invalid; op<=K4Forget; op++){
			next = k4next(state, op);
			if(op==K4Forget)assert((next==state)==(state>=K4Exited));
			if(op==K4Status || op==K4Out || op==K4Err)assert(next==state);
			if(op==K4Pause)assert((next==K4Paused)==(state==K4Running));
			if(op==K4Resume)assert((next==K4Running)==(state==K4Held || state==K4Paused));
			if(op==K4Stop)assert(next==(state<K4Stopping ? K4Stopping : state));
			if(op<=K4List || op==K4Wait)assert(next==-1);
			if(state>=K4Exited)assert(next==state || next==-1);
		}
	}
	assert(k4result(K4Stopping,0,0)==K4Stopped);
	assert(k4result(K4Draining,1,0)==K4Exited);
	assert(k4result(K4Draining,0,0)==K4Failed);
	assert(k4result(K4Draining,1,1)==K4Failed);
	for(i=0; i<4096; i++)chunk[i]=(char)(i%253);
	for(i=0; i<16; i++)k4capture(&r.out,chunk,sizeof chunk);
	assert(!r.out.cut && r.out.used==K4Limit);
	k4capture(&r.out,"extra",5);
	assert(r.out.cut && !memcmp(r.out.data+K4Limit-sizeof chunk,chunk,sizeof chunk));
	for(i=0; i<17; i++)k4capture(&r.err,chunk,4095);
	assert(r.err.cut && r.err.used==K4Limit);
	assert(!memcmp(r.err.data+65520,chunk,16));
	strcpy(r.id,"12345678901234567890");
	r.target = "windows";
	r.mode = "sections";
	r.state = K4Exited;
	r.elapsed = 391;
	assert(k4summary(&r,line)<K4Line);
	assert(strstr(line,"target=windows state=exited mode=sections"));
	assert(strstr(line,"stdout=65536 stderr=65536 out_cut=1 err_cut=1 elapsed_ms=391\n"));
}

/* Simulate a busy sample while three lanes are occupied, then recover.
 * Keep the worker on the high lane running through both transitions. */
static void pressure(void)
{
	K6Batch *b;
	K7Sample s = {4, 0, 80, 16, 64};
	K6Task *a, *c, *d;
	int i;

	b = calloc(1, sizeof *b);
	assert(b);
	b->adaptive = b->refresh = 1;
	b->width = 4;
	b->budget = 64;
	b->count = 7;
	for(i=0; i<b->count; i++){
		b->tasks[i].mib = 16;
		b->order[i] = i;
	}
	assert(!k6take(b));
	assert(k7update(b, NULL));
	s.usable = 15;
	assert(k7update(b, &s) && !b->next);
	b->samples = 0;
	s.usable = 64;
	assert(!k7update(b, &s));
	a = k6take(b);
	c = k6take(b);
	d = k6take(b);
	assert(a->lane==0 && c->lane==1 && d->lane==2);
	k6finish(b, a);
	assert(!k6take(b));
	s.load = 5000;
	s.usable = 8;
	assert(!k7update(b, &s) && b->limit==1 && b->room==8);
	assert(!k6take(b) && b->used==32 && b->active==2);
	k6finish(b, c);
	s.load = 0;
	assert(!k7update(b, &s) && b->limit==2 && !k6take(b));
	k6finish(b, d);
	assert(k7update(b, &s) && !b->active && !b->used && !b->lanes);
	free(b);

	b = calloc(1, sizeof *b);
	assert(b);
	b->adaptive = b->refresh = 1;
	b->count = b->width = 4;
	b->budget = 32;
	for(i=0; i<b->count; i++){
		b->order[i] = i;
		b->tasks[i].mib = 8;
	}
	s.usable = 1024;
	s.cpus = 0;
	b->pin = 1;
	assert(k7update(b, &s) && !b->next);
	b->pin = 0;
	assert(!k7update(b, &s) && b->fallbacks==1 && b->room==32);
	a = k6take(b);
	assert(a && !k6take(b));
	k6finish(b, a);
	s.cpus = 4;
	assert(!k7update(b, &s) && b->limit==2);
	a = k6take(b);
	c = k6take(b);
	assert(a && c && !k6take(b));
	k6finish(b, a);
	assert(!k7update(b, &s) && b->limit==3);
	d = k6take(b);
	assert(d && d->lane!=c->lane);
	k6finish(b, c);
	k6finish(b, d);
	assert(!b->used && !b->active && !b->lanes && !b->refresh);
	free(b);
}

static int capacity(char *stat, char *swap)
{
	K7Sample s = {0};

	s.cpus = k7cpus(&s, stat);
	if(!k7memory(&s, swap))
		return 1;
	printf("%d %d %d %d %d %d\n", s.cpus, s.load, k7width(&s),
		s.available, s.reserve, s.usable);
	return 0;
}

/* Drive the same admission and completion code as the native command.
 * Complete the newest admitted worker first, then deliver its readers
 * out of order. The scheduler must not reuse its lane prematurely. */
static int parallel(int argc, char **argv)
{
	K6Batch *b;
	K6Task *t;
	char *err, *cpus;
	K7Sample s = {0};
	int i, j, id, used, active, reserved;

	b = calloc(1, sizeof *b);
	assert(b);
	cpus = getenv("K6_CPUS");
	err = k6plan(b, argc, argv, cpus ? atoi(cpus) : 2);
	if(err){
		fprintf(stderr, "%s\n", err);
		k6free(b);
		return 1;
	}
	s.cpus = cpus ? atoi(cpus) : 2;
	s.usable = RyzMemMaxMiB;
	while(b->next < b->count || b->active){
		if(b->refresh)
			assert(!k7update(b, &s));
		while((t=k6take(b)) != NULL){
			assert(b->swapused <= b->swapbudget);
			assert(b->used <= b->budget && b->active <= b->width);
			for(j=0; j<3; j++)
				t->pid[j] = 3*b->next+j;
		}
		assert(b->active);
		for(j=b->next-1; j>=0 && !b->tasks[b->order[j]].pid[0]; j--);
		assert(j>=0);
		i = b->order[j];
		assert(i>=0);
		t = &b->tasks[i];
		active = b->active;
		used = b->used;
		reserved = b->swapused;
		id = t->pid[0];
		assert(!k6reap(b, 0, 1) && !k6reap(b, 999, 1));
		assert(k6reap(b, id, 0) && !k6reap(b, id, 1));
		assert(k6reap(b, id+2, 0));
		assert(reserved == b->swapused);
		assert(active == b->active && used == b->used && !k6take(b));
		if(i==0)t->err.error=1;
		if(i==1)t->out.cut=1;
		assert(k6reap(b, id+1, i==2));
		assert(t->failed == (i<3));
		assert(b->swapused==reserved-t->swap);
		assert(b->active==active-1 && b->used==used-t->mib);
	}
	assert(!b->used && !b->lanes && !b->active && !b->swapused);
	printf("%d %d %d %d %d\n", b->width, b->peak, b->peakmib, b->pin, b->stats);
	for(i=0; i<b->count; i++){
		t = &b->tasks[i];
		if(b->adaptive)
			printf("%d %d ", t->rank, t->skipped);
		printf("%s %d %d\n", t->target, t->lane, t->mib);
		for(j=0; t->v[j]; j++)
			fwrite(t->v[j], 1, strlen(t->v[j])+1, stdout);
		putchar('\n');
	}
	k6free(b);
	return 0;
}

int main(int argc,char **argv)
{
	static CorePlan p;
	char **v, *err;
	int i;

	if(argc==1){
		lifecycle();
		return 0;
	}
	if(argc==2 && !strcmp(argv[1],"pressure")){
		pressure();
		return 0;
	}
	if(argc==4 && !strcmp(argv[1],"capacity"))return capacity(argv[2],argv[3]);
	if(!strcmp(argv[1],"parallel"))return parallel(argc-1,argv+1);
	if(strcmp(argv[1],"start") && strcmp(argv[1],"hold"))return 1;
	err=k4prepare(&p,argc-1,argv+1,&v);
	if(err){
		fprintf(stderr,"%s\n",err);
		return 1;
	}
	for(i=0;v[i];i++)fwrite(v[i],1,strlen(v[i])+1,stdout);
	free(v);
	return 0;
}
