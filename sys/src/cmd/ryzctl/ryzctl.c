// SPDX-License-Identifier: GPL-3.0-only
#include <u.h>
#include <libc.h>
#include <libsec.h>
#include <fcall.h>
#include <thread.h>
#include <9p.h>

enum { Njob=16, Ncmd=768, Nout=4096, Narg=8 };
typedef struct Job Job;
struct Job {
	long id;
	uchar fingerprint[32];
	char args[Narg][128], pin[65], grant[8];
	int argc, notefd, cancelled, done, nout;
	char state[32], action[40];
	char output[Nout];
};
typedef struct Reply Reply;
struct Reply { int n; char data[Nout+1]; };

static Job jobs[Njob];
static long latest;
static char *owner, *name;
static QLock lk;
static Srv service;
static int rescue;

static void
result(Job *j, char *state, char *action)
{
	snprint(j->state, sizeof j->state, "%s", state);
	snprint(j->action, sizeof j->action, "%s", action);
}

static int
hexarg(char *out, char *s)
{
	int n, i, c;
	char pair[3];
	if(strcmp(s,"-")==0){
		*out=0;
		return 0;
	}
	n=strlen(s);
	if(n==0 || n%2 || n>254 || strspn(s,"0123456789abcdef")!=n)
		return -1;
	pair[2]=0;
	for(i=0;i<n;i+=2){
		memmove(pair,s+i,2);
		c=strtol(pair,nil,16);
		if(c==0) return -1;
		*out++=c;
	}
	*out=0;
	return 0;
}

static void
closeextra(void)
{
	Dir *dir;
	char *end;
	int f, n, i, fd;
	f = open("/fd", OREAD);
	if(f < 0) sysfatal("fd inventory");
	n = dirreadall(f, &dir);
	close(f);
	if(n < 0) sysfatal("fd inventory");
	for(i=0; i<n; i++){
		fd=strtol(dir[i].name,&end,10);
		if(*end==0 && fd>2) close(fd);
	}
	free(dir);
}

static void
run(Job *j)
{
	int p[2], pid, n, keep, total;
	char buf[512], *av[Narg+6];
	Waitmsg *w;

	if(pipe(p)<0)
		goto failed;
	
	pid=rfork(RFPROC|RFFDG|RFNAMEG|RFNOTEG|RFENVG);
	if(pid<0){
		close(p[0]); close(p[1]);
		goto failed;
	}
	if(pid==0){
		close(p[0]);
		n=open("/dev/null",OREAD);
		if(n<0) exits("stdio");
		dup(n,0); close(n);
		dup(p[1],1);
		close(p[1]);
		n=open("/dev/null",OWRITE);
		if(n<0) exits("stdio");
		dup(n,2);
		close(n);
		av[0]="rc"; av[1]="/rc/lib/ryz-run-package"; av[2]=j->pin; av[3]=j->grant;
		for(n=0;n<j->argc;n++) av[n+4]=j->args[n];
		av[n+4]=nil;
		closeextra();
		exec("/bin/rc",av);
		exits("launcher");
	}
	close(p[1]);
	qlock(&lk);
	j->notefd=open(smprint("/proc/%d/notepg",pid),OWRITE|OCEXEC);
	if(j->cancelled && j->notefd>=0) write(j->notefd,"kill",4);
	qunlock(&lk);
	total=0;
	while((n=read(p[0],buf,sizeof buf))>0){
		qlock(&lk);
		keep=Nout-j->nout;
		if(keep>n) keep=n;
		memmove(j->output+j->nout,buf,keep);
		j->nout+=keep;
		qunlock(&lk);
		total+=n;
		if(total>65536){
			postnote(PNGROUP,pid,"kill");
			break;
		}
	}
	close(p[0]);
	w=wait();
	qlock(&lk);
	if(j->cancelled && w && w->pid==pid && w->msg[0]!=0) result(j,"cancelled","relaunch");
	else if(w && w->pid==pid && w->msg[0]==0 && total<=65536) result(j,"exited","none");
	else result(j,"launch-failed","check-package-grant-and-runtime");
	j->done=1;
	if(j->notefd>=0) close(j->notefd);
	j->notefd=-1;
	memset(j->args,0,sizeof j->args);
	qunlock(&lk);
	free(w);
	exits(nil);
failed:
	qlock(&lk);
	result(j,"launch-failed","check-process-resources");
	j->done=1;
	qunlock(&lk);
	exits("spawn");
}

static void
attach(Req *r)
{
	respond(r,strcmp(r->fid->uid,owner)==0 ? nil : "denied");
}

static void
rpcopen(Req *r)
{
	if(!(r->fid->qid.type&QTDIR))
		r->fid->aux=emalloc9p(sizeof(Reply));
	respond(r,nil);
}

static void
rpcdestroy(Fid *f)
{
	free(f->aux);
}

static void
rpcread(Req *r)
{
	Reply *v=r->fid->aux;
	if(v==nil) { respond(r,"no reply"); return; }
	qlock(&lk);
	readbuf(r,v->data,v->n);
	qunlock(&lk);
	respond(r,nil);
}

static int
probe(char *kind)
{
	Waitmsg *w;
	int pid, fd, ok;
	pid=rfork(RFPROC|RFFDG|RFNAMEG|RFNOTEG);
	if(pid<0) return 0;
	if(pid==0){
		fd=open("/dev/null",OWRITE);
		if(fd<0) exits("stdio");
		dup(fd,1); dup(fd,2);
		closeextra();
		alarm(2500);
		if(strcmp(kind,"service")==0)
			execl("/bin/ryzsvc","ryzsvc","status",nil);
		else
			execl("/bin/ryzsvc","ryzsvc","mount","/mnt",nil);
		exits("probe");
	}
	w=wait();
	ok=w && w->pid==pid && w->msg[0]==0;
	free(w);
	return ok;
}

/* Independently posted supervisor. Only fixed local operations cross into the
 * terminal service. Each child closes the supervisor's posted descriptors. */
static int
terminal(char **args)
{
	int fd, pid, ok;
	Waitmsg *w;

	pid=rfork(RFPROC|RFFDG|RFNAMEG|RFNOTEG);
	if(pid<0) return 0;
	if(pid==0){
		fd=open("/dev/null",ORDWR);
		if(fd<0) exits("stdio");
		dup(fd,0); dup(fd,1); dup(fd,2);
		closeextra();
		alarm(5000);
		exec("/bin/ryzctl",args);
		exits("terminal");
	}
	w=wait();
	ok=w && w->pid==pid && w->msg[0]==0;
	free(w);
	return ok;
}

static char*
recover(char **f, int n, Reply *reply)
{
	char *ping[]={"ryzctl","request","v1","ping","1",nil};
	char *start[]={"ryzctl","start",nil};
	char *launch[]={"ryzctl","request","v1","launch",nil,nil,"none",nil};
	if(strcmp(f[1],"recover-terminal")==0 && n==3){
		if(!terminal(ping)){
			terminal(start);
			if(!terminal(ping)) return "terminal unavailable";
		}
	}else if(strcmp(f[1],"recover-app")==0 && n==4){
		if(strlen(f[3])!=64 || strspn(f[3],"0123456789abcdef")!=64)
			return "invalid pin";
		launch[4]=f[2]; launch[5]=f[3];
		if(!terminal(launch)) return "launch rejected";
	}else return "unknown recovery operation";
	reply->n=snprint(reply->data,sizeof reply->data,"v1 %s accepted\n",f[2]);
	return nil;
}

static char*
dispatch(char *cmd, Reply *reply)
{
	char buf[Ncmd], *f[Narg+6], *end;
	uchar fp[32];
	int n,i,pid;
	long id;
	Job *j;
	snprint(buf,sizeof buf,"%s",cmd);
	n=getfields(buf,f,nelem(f),0," ");
	if(n<3 || strcmp(f[0],"v1")!=0 || strlen(f[2])>9 || f[2][0]<'1' || f[2][0]>'9')
		return "bad request";
	id=strtol(f[2],&end,10);
	if(*end || id<=0) return "invalid id";
	if(rescue) return recover(f,n,reply);
	if(n==3 && strcmp(f[1],"ping")==0){
		reply->n=snprint(reply->data,sizeof reply->data,"v1 ready %d\n",service.spid);
		return nil;
	}
	j=&jobs[id%Njob];
	if(strcmp(f[1],"launch")==0 || strcmp(f[1],"probe")==0){
		sha2_256((uchar*)cmd,strlen(cmd),fp,nil);
		if(j->id==id){
			if(memcmp(j->fingerprint,fp,32)!=0) return "id conflict";
		}else{
			if(id<=latest || (j->id && !j->done)) return "expired or busy";
			if(strcmp(f[1],"launch")==0){
				if(n<5 || n>5+Narg || strlen(f[3])!=64 || strspn(f[3],"0123456789abcdef")!=64 ||
				  (strcmp(f[4],"none") && strcmp(f[4],"file") && strcmp(f[4],"dir")))
					return "invalid package or grant";
				for(i=5;i<n;i++){
					char tmp[128];
					if(hexarg(tmp,f[i])<0) return "invalid argument";
				}
			}else if(n!=4 || (strcmp(f[3],"service") && strcmp(f[3],"mount")))
				return "unknown probe";
			memset(j,0,sizeof *j);
			j->id=latest=id;
			memmove(j->fingerprint,fp,32);
			j->notefd=-1;
			if(strcmp(f[1],"probe")==0){
				if(probe(f[3])) result(j,"available","none");
				else if(strcmp(f[3],"service")==0) result(j,"service-unavailable","restart-managed-ramfs");
				else result(j,"mount-unavailable","check-service-and-remount");
				j->done=1;
			}else{
				strcpy(j->pin,f[3]); strcpy(j->grant,f[4]);
				j->argc=n-5;
				for(i=5;i<n;i++) hexarg(j->args[i-5],f[i]);
				result(j,"running","wait-or-cancel");
				pid=rfork(RFPROC|RFMEM|RFENVG|RFNAMEG|RFNOTEG|RFNOWAIT);
				if(pid==0) run(j);
				if(pid<0){ j->done=1; result(j,"launch-failed","check-process-resources"); }
			}
		}
	}else{
		if(n!=3 || j->id!=id) return "unknown request";
		if(strcmp(f[1],"output")==0){
			reply->n=j->nout;
			memmove(reply->data,j->output,j->nout);
			return nil;
		}
		if(strcmp(f[1],"cancel")==0){
			if(!j->done){
				j->cancelled=1;
				if(j->notefd>=0) write(j->notefd,"kill",4);
			}
		}else if(strcmp(f[1],"status")!=0)
			return "unknown operation";
	}
	reply->n=snprint(reply->data,sizeof reply->data,"v1 %ld %s %s\n",id,j->state,j->action);
	return nil;
}

static void
rpcwrite(Req *r)
{
	char buf[Ncmd], *err;
	Reply *v=r->fid->aux;
	int n=r->ifcall.count;
	if(v==nil || n<1 || n>=Ncmd || r->ifcall.offset!=0 || memchr(r->ifcall.data,0,n)!=nil){
		respond(r,"bad frame"); return;
	}
	memmove(buf,r->ifcall.data,n);
	if(buf[n-1]=='\n') n--;
	buf[n]=0;
	if(strpbrk(buf,"\n\r\t")!=nil){respond(r,"bad frame"); return;}
	qlock(&lk); v->n=0;
	err=dispatch(buf,v); qunlock(&lk);
	r->ofcall.count=r->ifcall.count;
	respond(r,err);
}

void
main(int argc, char **argv)
{
	char *path, cmd[Ncmd], reply[Nout];
	int fd,n,i,len;
	Dir *d, *again;
	File *rpc;
	owner=getuser();
	rescue=argc>1 && (strcmp(argv[1],"rescue-start")==0 || strcmp(argv[1],"rescue-request")==0);
	name=smprint("ryz-%s-%s",rescue ? "recovery" : "control",owner);
	if(argc==2 && strcmp(argv[1],rescue ? "rescue-start" : "start")==0){
		service.tree=alloctree(owner,owner,DMDIR|0500,nil);
		rpc=createfile(service.tree->root,"rpc",owner,0600,nil);
		if(rpc==nil) sysfatal("create rpc: %r");
		closefile(rpc);
		service.attach=attach; service.open=rpcopen; service.read=rpcread;
		service.write=rpcwrite; service.destroyfid=rpcdestroy;
		postmountsrv(&service,name,nil,0);
		exits(nil);
	}
	if(argc<3 || strcmp(argv[1],rescue ? "rescue-request" : "request")!=0)
		sysfatal("usage: ryzctl start | request v1 OP ID [FIELDS...]");
	len=0;
	for(i=2;i<argc;i++){
		n=strlen(argv[i]);
		if(n==0 || n+len+2>=sizeof cmd || strpbrk(argv[i]," \n\t\r")) sysfatal("bad field");
		if(i!=2) cmd[len++]=' ';
		memmove(cmd+len,argv[i],n);
		len+=n;
	}
	path=smprint("/srv/%s",name);
	d=dirstat(path);
	if(d==nil || strcmp(d->uid,owner)!=0) sysfatal("control service unavailable");
	if(rfork(RFNAMEG)<0 || (fd=open(path,ORDWR))<0)
		sysfatal("open control: %r");
	again=dirstat(path);
	if(again==nil || again->qid.path!=d->qid.path || strcmp(again->uid,owner)!=0)
		sysfatal("control endpoint changed");
	free(again); free(d);
	if(mount(fd,-1,"/mnt",MREPL,"")<0)
		sysfatal("mount control: %r");
	fd=open("/mnt/rpc",ORDWR);
	if(fd<0 || pwrite(fd,cmd,len,0)!=len) sysfatal("request: %r");
	for(len=0;len<Nout;len+=n){
		n=pread(fd,reply+len,Nout-len,len);
		if(n<0) sysfatal("reply: %r");
		if(n==0) break;
	}
	if(write(1,reply,len)!=len) sysfatal("output: %r");
	exits(nil);
}
