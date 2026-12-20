/* SPDX-License-Identifier: GPL-3.0-only */
/* Use the same planner, state machine and byte capture as the native job. */
#define main inspector_main
#include "../../sys/src/cmd/ryzwork/ryzwork.c"
#undef main
#include "../../sys/src/cmd/ryzwork/process.h"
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

int main(int argc,char **argv)
{
	static CorePlan p;
	char **v, *err;
	int i;

	if(argc==1){
		lifecycle();
		return 0;
	}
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
