/* SPDX-License-Identifier: GPL-3.0-only */
/* K4. One Compact interpreter is one job, including its guest-side tasks.
 * Keep launch data separate from the public status and capture records. */
enum {
	K4Slots = 16, K4Limit = 65536, K4Line = 256, K4Id = 24,
	K4Held = 0, K4Running, K4Paused, K4Stopping, K4Draining,
	K4Exited, K4Failed, K4Stopped,
	K4Invalid = 0, K4Start, K4Hold, K4List, K4Status, K4Wait,
	K4Pause, K4Resume, K4Stop, K4Out, K4Err, K4Forget
};

typedef struct K4Stream K4Stream;
typedef struct K4Record K4Record;
struct K4Stream {
	int used, cut, error;
	char data[K4Limit];
};
struct K4Record {
	char id[K4Id], *target, *mode;
	int state;
	unsigned long elapsed;
	K4Stream out, err;
};

static char *k4states[] = {
	"held", "running", "paused", "stopping", "draining",
	"exited", "failed", "stopped"
};

static int
k4operation(char *name)
{
	static char *names[] = {
		"", "start", "hold", "list", "status", "wait", "pause",
		"resume", "stop", "out", "err", "forget"
	};
	int i;

	for(i=1; i<=K4Forget; i++)
		if(!strcmp(name, names[i]))
			return i;
	return K4Invalid;
}

static int
k4validid(char *s)
{
	return *s >= '1' && *s <= '9' && strlen(s) <= 20 &&
	       strspn(s, "0123456789") == strlen(s);
}

/* Reuse the exact foreground argv builder. No strings are evaluated and
 * the protocol never accepts a path or command from another client. */
static char*
k4prepare(CorePlan *p, int argc, char **argv, char ***v)
{
	char *err;

	if(argc < 2)
		return "expected proc start|hold [OPTIONS] IMAGE [ARGS...]";
	argv[0] = "auto";
	err = coreprepare(p, argc, argv, v);
	if(err)
		return err;
	if(p->display || p->input || p->stream){
		free(*v);
		*v = 0;
		return "background jobs require a noninteractive terminal launch";
	}
	return 0;
}

static void
k4capture(K4Stream *s, char *data, int n)
{
	int keep;

	keep = K4Limit-s->used;
	if(keep > n)
		keep = n;
	if(keep)
		memmove(s->data+s->used, data, keep);
	s->used += keep;
	if(keep < n)
		s->cut = 1;
}

/* The controller commits these transitions only after the OS operation
 * succeeds. A terminal record is immutable until explicitly forgotten. */
static int
k4next(int state, int op)
{
	switch(op){
	case K4Pause:
		if(state == K4Running)
			return K4Paused;
		break;
	case K4Resume:
		if(state == K4Paused || state == K4Held)
			return K4Running;
		break;
	case K4Stop:
		if(state == K4Held || state == K4Running || state == K4Paused)
			return K4Stopping;
		return state;
	case K4Forget:
		if(state >= K4Exited)
			return state;
		break;
	case K4Status:
	case K4Out:
	case K4Err:
		return state;
	}
	return -1;
}

static int
k4result(int state, int success, int ioerror)
{
	if(state == K4Stopping)
		return K4Stopped;
	return success && !ioerror ? K4Exited : K4Failed;
}

static int
k4summary(K4Record *r, char *buf)
{
#ifdef RYZ_PLAN9
	return snprint(buf, K4Line,
		"job=%s target=%s state=%s mode=%s stdout=%d stderr=%d out_cut=%d err_cut=%d elapsed_ms=%lud\n",
#else
	return snprintf(buf, K4Line,
		"job=%s target=%s state=%s mode=%s stdout=%d stderr=%d out_cut=%d err_cut=%d elapsed_ms=%lu\n",
#endif
		r->id, r->target, k4states[r->state], r->mode, r->out.used,
		r->err.used, r->out.cut, r->err.cut, r->elapsed);
}
