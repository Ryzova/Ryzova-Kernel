/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Win64 client for record progress and large CRT growth. */
typedef unsigned int Dword;
typedef unsigned long long Word;
extern const unsigned short *(*const GetCommandLineW)(void);
extern Word (*const GetStdHandle)(Dword);
extern int (*const WriteFile)(Word,const void *,Dword,Dword *,void *);
extern void (*const ExitProcess)(Dword);
extern Dword (*const GetLastError)(void);
extern unsigned char *(*const malloc)(Word);
extern unsigned char *(*const realloc)(void *,Word);
extern void (*const free)(void *);
extern int *(*const _errno)(void);
extern Word (*const __acrt_iob_func)(Dword);
extern int (*const _setmode)(int,int);
extern Word (*const fread)(void *,Word,Word,Word);

#define MIB 1048576U
#define CHUNK (MIB/4)

__attribute__((noinline)) static void delay(void) {
    __asm__ volatile(".rept 1030\nnop\n.endr");
}

void entry(void) {
    const unsigned short *line=GetCommandLineW();
    Dword op=line[0]=='"'?line[1]:line[0],n,i;
    Word out=GetStdHandle((Dword)-11),old,stream;
    unsigned char *p,*q;
    if(op=='g' || op=='f' || op=='x'){
        p=malloc(5*MIB);
        if(!p)ExitProcess(10);
        p[0]='X';p[5*MIB-1]='Y';
        old=(Word)p;
        q=realloc(p,8*MIB);
        if(op=='f'){
            if(q || *_errno()!=12 || p[0]!='X' || p[5*MIB-1]!='Y')ExitProcess(11);
            free(p);
            ExitProcess(0);
        }
        if(!q || (Word)q==old || q[0]!='X' || q[5*MIB-1]!='Y' || q[8*MIB-1])ExitProcess(12);
        if(op=='x')free((void *)old);
        if(WriteFile(out,(void *)old,1,&n,0) || n || GetLastError()!=998)ExitProcess(13);
        if(realloc(q,8*MIB+1) || *_errno()!=12 || q[0]!='X')ExitProcess(14);
        if(!WriteFile(out,q+5*MIB-1,1,&n,0) || n!=1)ExitProcess(15);
        free(q);
        ExitProcess(0);
    }
    p=malloc(2*CHUNK);
    if(!p || _setmode(0,0x8000)<0)ExitProcess(16);
    stream=__acrt_iob_func(0);
    if(op=='w'){
        if(!WriteFile(out,p,CHUNK,&n,0) || n!=CHUNK)ExitProcess(17);
        delay();
        ExitProcess(18);
    }
    for(i=0;i<(op=='t'?12U:1U);i++){
        Dword want=op=='u'?CHUNK-1:op=='b'?2*CHUNK:CHUNK;
        if(fread(p,1,want,stream)!=want)ExitProcess(19);
        delay();
    }
    if(op=='b')for(;;){}
    if(!WriteFile(out,p,1,&n,0) || n!=1)ExitProcess(20);
    ExitProcess(0);
}
