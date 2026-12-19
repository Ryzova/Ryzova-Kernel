/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Microsoft x64 ABI. Each extern denotes a PE IAT slot. */
typedef unsigned short Wide;
typedef unsigned int Dword;
typedef unsigned long long Handle;
extern const Wide *(*const GetCommandLineW)(void);
extern Dword (*const GetEnvironmentVariableW)(const Wide *,Wide *,Dword);
extern Handle (*const GetStdHandle)(Dword);
extern int (*const WideCharToMultiByte)(Dword,Dword,const Wide *,int,char *,int,void *,void *);
extern int (*const WriteFile)(Handle,const void *,Dword,Dword *,void *);
extern void (*const SetLastError)(Dword);
extern Dword (*const GetLastError)(void);
extern void (*const ExitProcess)(Dword);

static int line(Dword stream,const Wide *text) {
    char buffer[3072];
    Dword written=0;
    int n=WideCharToMultiByte(65001,0x80,text,-1,buffer,sizeof(buffer),0,0);
    if(n<=0)return 0;
    buffer[n-1]='\n';
    return WriteFile(GetStdHandle(stream),buffer,(Dword)n,&written,0) && written==(Dword)n;
}

void entry(void) {
    static const Wide name[]={'W','3','_','V','A','L','U','E',0};
    Wide value[256];
    Dword n;
    SetLastError(37);
    if(GetLastError()!=37)ExitProcess(1);
    n=GetEnvironmentVariableW(name,value,256);
    if(!n || n>=256)ExitProcess(2);
    if(!line((Dword)-11,GetCommandLineW()))ExitProcess(3);
    if(!line((Dword)-12,value))ExitProcess(4);
    ExitProcess(0);
}
