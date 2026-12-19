/* SPDX-License-Identifier: GPL-3.0-only */
/* Host harness for the same interpreter hooks used by the three launchers. */
#define _GNU_SOURCE
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "surface.h"
#include "input.h"
static Surface screen;
static int readkey(void) {return getchar();}
static int present(const unsigned char *frame,unsigned bytes)
{
    int event;
    if(!render(&screen,frame,bytes))return -1;
    do event=vtinput(readkey,screen.width,screen.height);while(event<0);
    return event;
}
static void finish(void)
{
    FILE *fp;
    if(!screen.frames)return;
    fp=fopen(getenv("W11_CAPTURE"),"wb");
    if(!fp)abort();
    fprintf(fp,"P6\n%d %d\n255\n",screen.width,screen.height);
    if(fwrite(screen.rgb,3,screen.width*screen.height,fp)!=(size_t)(screen.width*screen.height))abort();
    fclose(fp);
    fprintf(stderr,"W11_FRAMES=%u\n",screen.frames);
    free(screen.rgb);
}
#if defined(W11_ELF) || defined(W11_PE)
#define main probe
#ifdef W11_ELF
#include "jobs_probe.c"
#include "x11.h"
#else
#include "api_probe.c"
#endif
#undef main
int main(int argc,char **argv)
{
    if(getenv("W11_GRANT")){
#ifdef W11_ELF
        ryz_linux_present=present;
        x11enable();
#else
        cw_present=present;
#endif
    }
    atexit(finish);
    return probe(argc,argv);
}
#else
#include "m8_start.h"
#include "runtime.h"
int main(int argc,char **argv)
{
    unsigned char *arena=calloc(1,Mac8ArenaBytes),*data=malloc(Mac8Limit);
    FILE *fp;
    int rc;
    unsigned n;
    Mac8Stop out={0};
    if(!arena || !data || argc!=2 || !(fp=fopen(argv[1],"rb")))return 2;
    n=fread(data,1,Mac8Limit,fp);
    if(getenv("W11_GRANT"))cw_present=present;
    rc=mac9_run(data,n,arena,Mac8ArenaBytes,123456,1,(const char*const*)(argv+1),
                Mac8MaxBudget,NULL,NULL,0,&out);
    fclose(fp);
    free(arena);
    free(data);
    finish();
    return rc==2?(int)out.exit_code:1;
}
#endif
