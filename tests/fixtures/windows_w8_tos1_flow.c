/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Win64 probe for the exact bytes and state at a slice boundary. */
typedef unsigned int Dword;
typedef unsigned long long Word;
extern const unsigned short *(*const GetCommandLineW)(void);
extern Word (*const GetStdHandle)(Dword);
extern int (*const WriteFile)(Word,const void *,Dword,Dword *,void *);
extern void (*const ExitProcess)(Dword);
extern void (*const SetLastError)(Dword);
extern Dword (*const GetLastError)(void);
extern Dword (*const TlsAlloc)(void);
extern int (*const TlsSetValue)(Dword,Word);
extern Word (*const TlsGetValue)(Dword);
extern void *(*const VirtualAlloc)(void *,Word,Dword,Dword);
extern Word (*const __acrt_iob_func)(Dword);
extern int (*const _setmode)(int,int);
extern Word (*const fread)(void *,Word,Word,Word);
extern void *(*const memset)(void *,int,Word);
extern unsigned char *(*const malloc)(Word);
extern unsigned char *(*const calloc)(Word,Word);
extern unsigned char *(*const realloc)(void *,Word);
extern void (*const free)(void *);

/* Force execution across a 1024-step boundary inside an ordinary call. */
__attribute__((noinline)) static void delay(void) {
    __asm__ volatile(".rept 1030\nnop\n.endr");
}

static void heap_test(void) {
    unsigned char *tiny=malloc(32),*page=malloc(4096),*next=malloc(8192);
    unsigned char *large,*again;
    Dword n;
    if(!tiny || !page || !next || (Word)next+8192!=(Word)page)ExitProcess(31);
    tiny[0]=11;
    page[0]=22;
    next[8191]=33;
    /* Occupy everything except the three initial allocations. */
    large=malloc(3*1024*1024-32-4096-8192);
    if(!large || (Word)large+(3*1024*1024-32-4096-8192)!=(Word)next)ExitProcess(32);
    large[0]=44;
    if(malloc(1) || realloc(next,8193) || next[8191]!=33)ExitProcess(33);
    free(next);
    again=calloc(1,8192);
    if(!again || again[8191] || tiny[0]!=11 || page[0]!=22 || large[0]!=44)ExitProcess(34);
    free(large);
    if(WriteFile(GetStdHandle((Dword)-11),large,1,&n,0) || n || GetLastError()!=998)
        ExitProcess(35);
    free(page);
    free(again);
    free(tiny);
    ExitProcess(0);
}

void entry(void) {
    const unsigned short *line=GetCommandLineW();
    Dword op=line[0]=='"'?line[1]:line[0],n,i;
    Word out=GetStdHandle((Dword)-11),slot;
    unsigned char *p;
    if(op=='h')heap_test();
    p=VirtualAlloc(0,524288,0x3000,4);
    if(!p)ExitProcess(10);
    slot=TlsAlloc();
    if(slot || !TlsSetValue(slot,(Word)p))ExitProcess(11);
    if(op=='r' || op=='u' || op=='c'){
        Dword want=op=='r'?65536:(op=='u'?65535:32768);
        if(_setmode(0,0x8000)<0 || fread(p,1,want,__acrt_iob_func(0))!=want)ExitProcess(12);
    }
    if(op=='k'){
        for(i=0;i<8;i++){
            if(!WriteFile(out,p,65536,&n,0) || n!=65536)ExitProcess(18);
            delay();
        }
        ExitProcess(19);
    }
    if(op=='m')for(i=0;i<8;i++)if(memset(p,0,524288)!=p)ExitProcess(13);
    if(op!='r' && op!='u' && op!='i'){
        Dword bytes=op=='s'?65535:(op=='c'?32768:(op=='b'?131072:65536));
        if(!WriteFile(out,p,bytes,&n,0) || n!=bytes)ExitProcess(14);
    }
    p[0]=42;
    SetLastError(321);
    delay();
    if(GetLastError()!=321 || TlsGetValue(slot)!=(Word)p || p[0]!=42)ExitProcess(15);
    if(op=='e')ExitProcess(37);
    if(op=='x')__asm__ volatile("ud2");
    if(op=='b')for(;;){}
    if(op=='m')for(i=0;i<25;i++)if(memset(p,0,524288)!=p)ExitProcess(16);
    if(!WriteFile(out,"OK\n",3,&n,0) || n!=3)ExitProcess(17);
    ExitProcess(0);
}
