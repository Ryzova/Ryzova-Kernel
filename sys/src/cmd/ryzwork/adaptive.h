/* SPDX-License-Identifier: GPL-3.0-only */
/* K7. Convert native 9front counters to conservative admission limits.
 * Samples are short-lived. No global reservations or process controls. */
typedef struct K7Sample K7Sample;
struct K7Sample {
	int cpus, load;
	int available, reserve, usable;
};

static int
k7number(char **p, unsigned *value)
{
	char *q;
	unsigned n, d;

	q = *p;
	if(*q<'0' || *q>'9')
		return 0;
	n = 0;
	do{
		d = *q++ - '0';
		if(n > (0xffffffffU-d)/10)
			return 0;
		n = n*10+d;
	}while(*q>='0' && *q<='9');
	*value = n;
	*p = q;
	return 1;
}

/* Only CPU zero maintains the decaying system load in milli-CPUs.
 * Bound the scan to the CPUs we can actually use for wired workers. */
static int
k7cpus(K7Sample *s, char *p)
{
	int i, j, load;
	unsigned n;

	load = 0;
	for(i=0; *p && i<K4Slots; i++){
		for(j=0; j<10; j++){
			while(*p == ' ')
				p++;
			if(!k7number(&p, &n) || (j<9 && *p!=' '))
				return 0;
			if(j==0 && n!=(unsigned)i)
				return 0;
			if(!i && j==7){
				if(n > 0x7fffffffU)
					return 0;
				load = n;
			}
		}
		while(*p == ' ')
			p++;
		if(*p++ != '\n')
			return 0;
	}
	s->load = load;
	return i;
}

/* /dev/swap's user count already discounts reclaimable pages.
 * Never add the reclaim or disk swap figures to this estimate. */
static int
k7memory(K7Sample *s, char *p)
{
	char *end, *tag;
	unsigned page, used, total;
	RyzMemWord bytes, available, reserve;

	page = used = total = 0;
	for(; *p; p=end+1){
		end = strchr(p, '\n');
		if(!end)
			return 0;
		tag = strchr(p, ' ');
		if(!tag || tag>=end)
			return 0;
		if(end-tag==9 && !strncmp(tag, " pagesize", 9)){
			if(page || !k7number(&p, &page) || p!=tag || page<1024 ||
			   page>RyzMemMiB || (page & (page-1)))
				return 0;
		}else if(end-tag==5 && !strncmp(tag, " user", 5)){
			if(total || !k7number(&p, &used) || *p++!='/' ||
			   !k7number(&p, &total) || p!=tag || !total || used>total)
				return 0;
		}
	}
	if(!page || !total)
		return 0;
	bytes = (RyzMemWord)total*page;
	available = (RyzMemWord)(total-used)*page/RyzMemMiB;
	reserve = (bytes+8*RyzMemMiB-1)/(8*RyzMemMiB);
	if(reserve < 16)
		reserve = 16;
	if(available > 0x7fffffffU)
		return 0;
	s->available = available;
	s->reserve = reserve;
	s->usable = available > reserve ? available-reserve : 0;
	return 1;
}

/* Remove one lane per full CPU of load, always keeping one for progress. */
static int
k7width(K7Sample *s)
{
	int lanes;

	lanes = s->cpus - s->load/1000;
	return lanes>0 ? lanes : 1;
}

/* Sample only at first admission and after an entire worker and both
 * drains finish. A downturn stops refills without evicting active jobs. */
static char*
k7update(K6Batch *b, K7Sample *s)
{
	int width, i;

	if(!s)
		return "adaptive memory sample unavailable";
	if(!s->cpus && b->pin)
		return "cannot determine active CPUs for --pin";
	width = k7width(s);
	if(width > b->width)
		width = b->width;
	if(b->samples && width>b->limit+1)
		width = b->limit+1;
	b->limit = width;
	b->room = s->usable < b->budget ? s->usable : b->budget;
	b->refresh = 0;
	b->samples++;
	if(!s->cpus)
		b->fallbacks++;
	if(width<b->width || b->room<b->budget)
		b->limited++;
	if(!b->next){
		for(i=0; i<b->count; i++)
			if(b->tasks[i].mib > b->room)
				return "application exceeds adaptive memory headroom";
	}else if(!b->active && b->next<b->count && b->tasks[b->order[b->next]].mib>b->room)
		return "adaptive memory headroom fell below next reservation";
	return 0;
}
