/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Win64 client. All calls go through the PE import table. */
typedef unsigned int Dword;
typedef unsigned long long Word;
extern const unsigned short *(*const GetCommandLineW)(void);
extern Word (*const GetStdHandle)(Dword);
extern int (*const WriteFile)(Word,const void *,Dword,Dword *,void *);
extern int (*const ReadFile)(Word,void *,Dword,Dword *,void *);
extern void (*const ExitProcess)(Dword);
extern Dword (*const GetLastError)(void);
extern int (*const VirtualFree)(void *,Word,Dword);
extern unsigned char *(*const malloc)(Word);
extern unsigned char *(*const calloc)(Word,Word);
extern unsigned char *(*const realloc)(void *,Word);
extern void (*const free)(void *);
extern int *(*const _errno)(void);

#define MIB 1048576U
void entry(void) {
    const unsigned short *line=GetCommandLineW();
    Dword op=line[0]=='"'?line[1]:line[0],n;
    Word out=GetStdHandle((Dword)-11),old;
    unsigned char *a,*p,*q;
    if(op=='m'){
        /* Move from the normal arena into the pool, then between slots. */
        a=malloc(MIB);
        if(!a)ExitProcess(10);
        a[0]=42;a[MIB-1]=90;
        p=realloc(a,3*MIB+1);
        if(!p || p[0]!=42 || p[MIB-1]!=90)ExitProcess(11);
        p[3*MIB]=77;
        old=(Word)p;
        q=realloc(p,4*MIB);
        if(!q || (Word)q==old || q[0]!=42 || q[MIB-1]!=90 || q[3*MIB]!=77)ExitProcess(12);
        if(realloc(q,0))ExitProcess(13);
        ExitProcess(0);
    }
    a=malloc(3*MIB);
    if(!a)ExitProcess(14);
    p=calloc(1,MIB+1);
    if(op=='n'){
        if(p || *_errno()!=12)ExitProcess(15);
        free(a);
        ExitProcess(0);
    }
    if(!p || p[0] || p[MIB])ExitProcess(16);
    if(op=='i')free(p+1);
    if(op=='d'){free(p);free(p);}
    if(op=='e')ExitProcess(37);
    if(op=='x')__asm__ volatile("ud2");
    if(op=='s')for(;;){}
    if(VirtualFree(p,0,0x8000) || GetLastError()!=487)ExitProcess(17);
    if(WriteFile(out,p+MIB,2,&n,0) || n || GetLastError()!=998)ExitProcess(18);
    if(!ReadFile(GetStdHandle((Dword)-10),p+MIB,1,&n,0) || n!=1)ExitProcess(19);
    if(realloc(p,2*MIB) || *_errno()!=12)ExitProcess(20);
    if(!WriteFile(out,p+MIB,1,&n,0) || n!=1)ExitProcess(21);
    old=(Word)p;
    free(p);
    q=calloc(1,MIB+1);
    if(!q || (Word)q==old || q[MIB])ExitProcess(22);
    if(WriteFile(out,(void *)old,1,&n,0) || n || GetLastError()!=998)ExitProcess(23);
    free(q);free(a);
    ExitProcess(0);
}
