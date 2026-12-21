/* SPDX-License-Identifier: GPL-3.0-only */
/* Write a receipt only after EOF. Dirty process state and close the handles
 * so that a second successful receipt requires a fresh guest. */
typedef unsigned int Dword;
typedef unsigned long long Handle;
extern Handle (*const GetStdHandle)(Dword);
extern int (*const ReadFile)(Handle,void *,Dword,Dword *,void *);
extern int (*const WriteFile)(Handle,const void *,Dword,Dword *,void *);
extern int (*const CloseHandle)(Handle);
extern void (*const ExitProcess)(Dword);
extern Dword (*const TlsAlloc)(void);
extern Dword (*const GetLastError)(void);
extern void (*const SetLastError)(Dword);
extern unsigned char *(*const VirtualAlloc)(void *,Handle,Dword,Dword);
extern void *(*const memset)(void *,int,Handle);

void entry(void) {
    unsigned char buf[64],*heap;
    /* Last byte of the writable section, beyond the import names. */
    volatile unsigned char *volatile flag=(unsigned char *)0x1400025ffULL;
    Dword n,i;
    Handle in,out;
    if(GetLastError() || TlsAlloc()!=0 || *flag)ExitProcess(10);
    *flag=1;
    heap=VirtualAlloc(0,524288,0x3000,4);
    if(!heap || heap[0])ExitProcess(11);
    heap[0]=1;
    in=GetStdHandle((Dword)-10);
    out=GetStdHandle((Dword)-11);
    if(!ReadFile(in,buf,1,&n,0))ExitProcess(12);
    if(n){
        if(buf[0]=='!')ExitProcess(37);
        if(buf[0]=='?')ExitProcess(0);
        if(buf[0]=='~')for(;;){}
        if(buf[0]=='#')
            for(i=0;i<8;i++)if(memset(heap,1,524288)!=heap)ExitProcess(13);
        if(buf[0]=='+' && !WriteFile(GetStdHandle((Dword)-12),"!",1,&n,0))ExitProcess(14);
    }
    do {
        if(!ReadFile(in,buf,sizeof(buf),&n,0))ExitProcess(15);
    }while(n);
    if(!WriteFile(out,"OK\n",3,&n,0) || n!=3)ExitProcess(16);
    if(!CloseHandle(in) || !CloseHandle(out))ExitProcess(17);
    SetLastError(123);
    ExitProcess(0);
}
