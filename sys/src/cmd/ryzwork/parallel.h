/* SPDX-License-Identifier: GPL-3.0-only */
/* K6. A foreground queue of independent Compact launches. No shell text. */
enum { K6Default = 4, K6Children = 3 };

typedef struct K6Task K6Task;
typedef struct K6Batch K6Batch;
struct K6Task {
	char *target, **v;
	int mib, swap, lane, failed, rank, skipped;
	int pid[K6Children], gate;
	K4Stream out, err;
};
struct K6Batch {
	int count, width, budget, stats, pin;
	int next, active, used, peak, peakmib;
	int swapbudget, swapused, peakswap;
	int adaptive, refresh, limit, room;
	int samples, limited, fallbacks, bypasses;
	int order[K4Slots];
	unsigned lanes;
	K6Task tasks[K4Slots];
};

#include "adaptive.h"

static void
k6free(K6Batch *b)
{
	int i, j;

	for(i=0; i<b->count; i++){
		for(j=0; b->tasks[i].v[j]; j++)
			free(b->tasks[i].v[j]);
		free(b->tasks[i].v);
	}
	free(b);
}

/* Charge the runtime ceiling when a job has no explicit K2 limit.
 * A K3 frame pool already has a smaller, mandatory cap. */
static int
k6charge(CorePlan *p)
{
	int cap;

	if(p->pages)
		return p->page_mib;
	if(!strcmp(p->image.target, "linux"))
		cap = RyzMemLinuxMaxMiB;
	else if(!strcmp(p->image.target, "windows"))
		cap = RyzMemWinMax/RyzMemMiB;
	else
		cap = (RyzMemMacArena+RyzMemMiB-1)/RyzMemMiB;
	return p->memory && p->memory_mib < cap ? p->memory_mib : cap;
}

static char*
k6add(K6Batch *b, int n, char **args)
{
	CorePlan p;
	K6Task *t;
	char **v, *err, *saved;
	int i;

	if(!n)
		return "empty parallel application";
	if(b->count == K4Slots)
		return "at most 16 parallel applications";
	/* k4prepare expects a verb before the options. Borrow the preceding
	 * separator or queue option and restore it before parsing more. */
	saved = args[0];
	err = k4prepare(&p, n+1, args, &v);
	args[0] = saved;
	if(err)
		return err == p.image.diagnostic ? "unsupported application architecture" : err;
	t = &b->tasks[b->count];
	t->mib = k6charge(&p);
	t->swap = p.swap_mib;
	if(t->swap > b->swapbudget){
		free(v);
		return "application exceeds parallel swap budget";
	}
	if(t->mib > b->budget){
		free(v);
		return "application exceeds parallel budget";
	}
	/* corevector uses both plan fields and scratch buffers for grants.
	 * Freeze the entire argv before preparing another application. */
	for(i=0; v[i]; i++){
		v[i] = strdup(v[i]);
		if(!v[i]){
			while(i)
				free(v[--i]);
			free(v);
			return "cannot allocate parallel arguments";
		}
	}
	t->target = p.image.target;
	t->v = v;
	t->gate = -1;
	b->order[b->count] = b->count;
	b->count++;
	return 0;
}

/* Validate the entire submission before creating any interpreter. */
static char*
k6plan(K6Batch *b, int argc, char **argv, int cpus)
{
	int i, start, width, budget;
	char *err;

	width = budget = 0;
	for(i=1; i<argc; i++){
		if(!strcmp(argv[i], "--jobs")){
			if(width || ++i == argc || !(width = ryzmem_mib(argv[i])) || width>K4Slots)
				return "expected one --jobs N (1-16)";
		}else if(!strcmp(argv[i], "--budget")){
			if(budget || ++i == argc || !(budget = ryzmem_mib(argv[i])))
				return "expected one --budget MIB (1-4112)";
		}else if(!strcmp(argv[i], "--swap-budget")){
			if(b->swapbudget || ++i == argc || !(b->swapbudget = ryzmem_mib(argv[i])))
				return "expected one --swap-budget MIB (1-4112)";
		}else if(!strcmp(argv[i], "--adaptive")){
			if(b->adaptive)
				return "duplicate --adaptive";
			b->adaptive = b->refresh = 1;
		}else if(!strcmp(argv[i], "--stats")){
			if(b->stats)
				return "duplicate --stats";
			b->stats = 1;
		}else if(!strcmp(argv[i], "--pin")){
			if(b->pin)
				return "duplicate --pin";
			b->pin = 1;
		}else
			break;
	}
	if(cpus < 1 && b->pin)
		return "cannot determine active CPUs for --pin";
	if(cpus < 1)
		cpus = 1;
	if(!width)
		width = K6Default;
	b->limit = b->width = width < cpus ? width : cpus;
	if(!b->swapbudget)
		b->swapbudget = RyzMemMaxMiB;
	b->room = b->budget = budget ? budget : RyzMemMaxMiB;
	for(start=i; i<=argc; i++){
		if(i<argc && strcmp(argv[i], "::"))
			continue;
		err = k6add(b, i-start, argv+start-1);
		if(err)
			return err;
		start = i+1;
	}
	if(b->count < 2)
		return "expected parallel [--adaptive] [--jobs N] [--budget MIB] APP [ARGS] :: APP [ARGS]";
	return 0;
}

/* Keep captures and worker identities fixed. Only the dispatch indices
 * move. Each waiting application can be passed at most once. */
static K6Task*
k6take(K6Batch *b)
{
	K6Task *t;
	int lane, i, j, index;

	if(b->refresh || b->active >= b->limit)
		return 0;
	for(i=b->next; i<b->count; i++){
		t = &b->tasks[b->order[i]];
		if(t->mib <= b->room-b->used && t->swap <= b->swapbudget-b->swapused)
			break;
		if(!b->adaptive || !b->active || t->skipped)
			return 0;
	}
	if(i == b->count)
		return 0;
	index = b->order[i];
	t = &b->tasks[index];
	if(i>b->next){
		b->bypasses++;
		for(j=i; j>b->next; j--){
			b->order[j] = b->order[j-1];
			b->tasks[b->order[j]].skipped = 1;
		}
		b->order[b->next] = index;
	}
	t->rank = b->next+1;
	for(lane=0; lane<b->limit; lane++)
		if(!(b->lanes & (1U<<lane)))
			break;
	t->lane = lane;
	b->lanes |= 1U<<lane;
	b->next++;
	b->active++;
	b->used += t->mib;
	b->swapused += t->swap;
	if(b->swapused > b->peakswap)
		b->peakswap = b->swapused;
	if(b->active > b->peak)
		b->peak = b->active;
	if(b->used > b->peakmib)
		b->peakmib = b->used;
	return t;
}

static void
k6finish(K6Batch *b, K6Task *t)
{
	b->lanes &= ~(1U<<t->lane);
	b->active--;
	b->refresh = b->adaptive && b->next < b->count;
	b->used -= t->mib;
	b->swapused -= t->swap;
	if(t->out.error || t->err.error || t->out.cut || t->err.cut)
		t->failed = 1;
}

/* A worker exit alone cannot free a lane. Both independent drains must
 * have reached EOF before their captures can be published. */
static int
k6reap(K6Batch *b, int pid, int failed)
{
	K6Task *t;
	int i, j;

	if(pid <= 0)
		return 0;
	for(i=0; i<b->next; i++){
		t = &b->tasks[b->order[i]];
		for(j=0; j<K6Children; j++){
			if(t->pid[j] != pid)
				continue;
			t->pid[j] = 0;
			if(failed)
				t->failed = 1;
			if(!t->pid[0] && !t->pid[1] && !t->pid[2])
				k6finish(b, t);
			return 1;
		}
	}
	return 0;
}
