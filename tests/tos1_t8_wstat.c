/* SPDX-License-Identifier: GPL-3.0-only */
/* Run the Plan 9 rename branch against a deterministic metadata server.
 * Like mntwstat in sys/src/9/port/devmnt.c it can return a byte count. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RYZ_PLAN9 1
typedef unsigned long long Offset;
typedef struct { Offset path; } Qid;
typedef struct { int dev,type,mode; Qid qid; Offset length; char *name; } Dir;
enum { WorkPath=1024, DMDIR=1 };

static int occupied,server_result,calls;
static Dir *dirstat(char *path)
{
    Dir *d;

    if(!strcmp(path,"./docs/new")){
        if(!occupied)return NULL;
    }else
        assert(!strcmp(path,"./docs/old"));
    d=calloc(1,sizeof *d);
    assert(d);
    d->mode=DMDIR;
    return d;
}

static void nulldir(Dir *d)
{
    d->mode=-1;
    d->length=~(Offset)0;
    d->name=NULL;
}

static int dirwstat(char *path,Dir *change)
{
    assert(!strcmp(path,"./docs/old") && !strcmp(change->name,"new"));
    assert(change->mode==-1 && change->length==~(Offset)0);
    calls++;
    return server_result;
}

/* Only the metadata requests above are expected in this test. */
#define create(path,flags,mode) (abort(),-1)
#define dirfstat(fd) (abort(),(Dir*)0)
#define print(...) (abort(),-1)
#define workprint(...) (abort(),-1)
#define workspace_error(subject,reason) 0
#define workspace_path(path) (*(path)=='/')
#define search_component(name) (!strchr(name,'/'))
#include "../sys/src/cmd/ryzwork/files.h"

int
main(void)
{
    char *args[]={"ryzwork","file","rename","folder","./docs/old","new"};

    server_result=52;
    assert(workspace_file(6,args)==1 && calls==1);
    server_result=0;
    assert(workspace_file(6,args)==1 && calls==2);
    server_result=-1;
    assert(workspace_file(6,args)==0 && calls==3);
    occupied=1;
    assert(workspace_file(6,args)==0 && calls==3);
    return 0;
}
