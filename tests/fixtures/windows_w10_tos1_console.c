/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding AMD64 client. All calls go through the PE import table. */
typedef unsigned int Dword;
typedef unsigned short Wide;
typedef unsigned long long Word;
extern const Wide *(*const GetCommandLineW)(void);
extern Word (*const GetStdHandle)(Dword);
extern void (*const ExitProcess)(Dword);
extern Dword (*const GetLastError)(void);
extern int (*const CloseHandle)(Word);
extern int (*const ReadFile)(Word,void *,Dword,Dword *,void *);
extern int (*const WriteFile)(Word,const void *,Dword,Dword *,void *);
extern int (*const GetConsoleMode)(Word,Dword *);
extern int (*const SetConsoleMode)(Word,Dword);
extern Dword (*const GetConsoleCP)(void);
extern Dword (*const GetConsoleOutputCP)(void);
extern int (*const ReadConsoleW)(Word,Wide *,Dword,Dword *,void *);
extern int (*const WriteConsoleW)(Word,const Wide *,Dword,Dword *,void *);
extern int (*const _isatty)(int);
extern int (*const _crt_atexit)(void (*)(void));
extern void (*const abort)(void);

static void callback(void){ExitProcess(91);}

void entry(void) {
    const Wide *line=GetCommandLineW();
    Dword op=line[0]=='"'?line[1]:line[0],mode,n,written;
    Word in=GetStdHandle((Dword)-10),out=GetStdHandle((Dword)-11),err=GetStdHandle((Dword)-12);
    Wide text[256];
    if(op=='d'){
        if(_isatty(0) || _isatty(1) || GetConsoleMode(in,&mode) || GetLastError()!=6)ExitProcess(10);
        if(WriteFile(out,"!",1,0,0) || GetLastError()!=87)ExitProcess(11);
        ExitProcess(0);
    }
    if(op=='a'){
        if(_crt_atexit(callback) || !WriteFile(err,"!",1,&n,0))ExitProcess(12);
        abort();
        ExitProcess(92);
    }
    if(op=='h'){
        if(err || _isatty(2) || GetConsoleMode(out+1,&mode) || GetLastError()!=6)ExitProcess(13);
        if(WriteConsoleW(out+1,text,1,&n,0) || GetLastError()!=6)ExitProcess(14);
        ExitProcess(0);
    }
    if(!_isatty(0) || !_isatty(1) || !_isatty(2) || _isatty(3))ExitProcess(15);
    if(GetConsoleCP()!=65001 || GetConsoleOutputCP()!=65001)ExitProcess(16);
    if(!GetConsoleMode(in,&mode) || mode || !GetConsoleMode(out,&mode) || mode)ExitProcess(17);
    if(!SetConsoleMode(out,0) || SetConsoleMode(out,4) || GetLastError()!=87)ExitProcess(18);
    if(!SetConsoleMode(in,2) || SetConsoleMode(in,6) || GetLastError()!=87)ExitProcess(19);
    if(!GetConsoleMode(in,&mode) || mode!=2 || !GetConsoleMode(err,&mode) || mode)ExitProcess(20);
    if(op=='c'){
        if(!CloseHandle(in) || _isatty(0) || ReadConsoleW(in,text,1,&n,0) || GetLastError()!=6)ExitProcess(21);
        if(!CloseHandle(out) || _isatty(1) || SetConsoleMode(out,0) || GetLastError()!=6)ExitProcess(22);
        if(WriteConsoleW(out,text,1,&n,0) || GetLastError()!=6)ExitProcess(23);
        ExitProcess(0);
    }
    if(op=='p'){
        if(ReadConsoleW(in,text,1,&n,0) || n || GetLastError()!=122)ExitProcess(24);
        if(!ReadConsoleW(in,text,2,&n,0) || n!=2 || text[0]!=0xd83d || text[1]!=0xde80)ExitProcess(25);
        if(!WriteConsoleW(err,text,2,&n,0) || n!=2)ExitProcess(26);
    }
    if(op=='v'){
        if(ReadConsoleW(out,text,1,&n,0) || GetLastError()!=6)ExitProcess(27);
        if(WriteConsoleW(in,text,1,&n,0) || GetLastError()!=6)ExitProcess(28);
        if(ReadConsoleW(in,text,1,0,0) || GetLastError()!=87)ExitProcess(29);
        if(ReadConsoleW(in,text,1,&n,text) || GetLastError()!=50)ExitProcess(30);
        if(ReadConsoleW(in,text,16385,&n,0) || GetLastError()!=87)ExitProcess(31);
        if(ReadConsoleW(in,(Wide *)1,2,&n,0) || GetLastError()!=998)ExitProcess(32);
        if(ReadConsoleW(in,text,2,(Dword *)text,0) || GetLastError()!=87)ExitProcess(33);
        if(WriteConsoleW(out,text,1,&n,text) || GetLastError()!=50)ExitProcess(34);
        if(WriteConsoleW(out,text,1,(Dword *)1,0) || GetLastError()!=998)ExitProcess(35);
        if(!ReadConsoleW(in,0,0,&n,0) || n || !WriteConsoleW(out,0,0,&n,0) || n)ExitProcess(36);
        text[0]='!';text[1]=0xd800;
        if(WriteConsoleW(out,text,2,&n,0) || n || GetLastError()!=1113)ExitProcess(37);
        text[1]=0xdc00;
        if(WriteConsoleW(out,text,2,&n,0) || n || GetLastError()!=1113)ExitProcess(38);
    }
    if(op=='m'){
        if(!ReadConsoleW(in,text,256,&n,0) || n!=3 || text[2]!=10)ExitProcess(39);
        if(!WriteConsoleW(out,text,n,0,0))ExitProcess(40);
        if(!ReadFile(in,text,512,&n,0) || n!=2)ExitProcess(41);
        if(!WriteFile(err,text,n,0,0))ExitProcess(42);
    }
    if(op=='r' && !SetConsoleMode(in,0))ExitProcess(43);
    for(;;){
        if(!ReadConsoleW(in,text,256,&n,0))ExitProcess(44);
        if(!n)ExitProcess(0);
        if(!WriteConsoleW(out,text,n,&written,0) || written!=n)ExitProcess(45);
    }
}
