/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Win32 byte copier. Short reads are not EOF. */
typedef unsigned int Dword;
typedef unsigned long long Handle;
extern Handle (*const GetStdHandle)(Dword);
extern int (*const ReadFile)(Handle,void *,Dword,Dword *,void *);
extern int (*const WriteFile)(Handle,const void *,Dword,Dword *,void *);
extern int (*const CloseHandle)(Handle);
extern void (*const ExitProcess)(Dword);

void entry(void) {
    unsigned char buf[509];
    Dword got,sent;
    Handle input=GetStdHandle((Dword)-10),output=GetStdHandle((Dword)-11);
    if(!input)ExitProcess(10);
    for(;;){
        if(!ReadFile(input,buf,sizeof(buf),&got,0))ExitProcess(11);
        if(!got)break;
        if(!WriteFile(output,buf,got,&sent,0) || sent!=got)ExitProcess(12);
    }
    if(!CloseHandle(input))ExitProcess(13);
    ExitProcess(0);
}
