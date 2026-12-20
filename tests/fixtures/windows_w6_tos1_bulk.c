/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Win64 client. The image builder maps a zero-filled 4 MiB
 * tail at RVA 0x3000. The first letter of argv[0] selects a test. */
typedef unsigned int Dword;
typedef unsigned long long Word;
extern const unsigned short *(*const GetCommandLineW)(void);
extern Word (*const GetStdHandle)(Dword);
extern int (*const ReadFile)(Word,void *,Dword,Dword *,void *);
extern int (*const WriteFile)(Word,const void *,Dword,Dword *,void *);
extern void (*const ExitProcess)(Dword);
extern Dword (*const GetLastError)(void);
extern Word (*const __acrt_iob_func)(Dword);
extern int (*const _setmode)(int,int);
extern Word (*const fread)(void *,Word,Word,Word);
extern Word (*const fwrite)(const void *,Word,Word,Word);
extern char *(*const fgets)(char *,int,Word);
extern int (*const puts)(const char *);
extern int (*const fputs)(const char *,Word);
extern int (*const _write)(int,const void *,Dword);
extern void *(*const memcpy)(void *,const void *,Word);
extern void *(*const memmove)(void *,const void *,Word);
extern void *(*const memset)(void *,int,Word);
extern int (*const memcmp)(const void *,const void *,Word);

#define SIZE 4194304U
#define BLOCK 131072U

void entry(void) {
    char *p=(char *)0x140003000ULL;
    const unsigned short *line=GetCommandLineW();
    Dword op=line[0]=='"'?line[1]:line[0],n=0,k=0;
    Word input=__acrt_iob_func(0),output=__acrt_iob_func(1);
    Word in=GetStdHandle((Dword)-10),out=GetStdHandle((Dword)-11);
    if(op=='w'){
        do {
            if(!ReadFile(in,p+n,SIZE-n,&k,0) || k>SIZE-n)ExitProcess(10);
            n+=k;
        }while(k && n<SIZE);
        if(!WriteFile(out,p,n,&k,0) || k!=n)ExitProcess(11);
    }else if(op=='a'){
        Word elements;
        if(_setmode(0,0x8000)<0 || _setmode(1,0x8000)<0)ExitProcess(41);
        elements=fread(p,4,SIZE/4,input);
        if(fwrite(p,4,elements,output)!=elements)ExitProcess(42);
    }else if(op=='b' || op=='t' || op=='d'){
        if(_setmode(0,0x8000)<0)ExitProcess(12);
        if(op=='b' && _setmode(1,0x8000)<0)ExitProcess(13);
        if(fread(p,4,BLOCK/4,input)!=BLOCK/4)ExitProcess(14);
        if(op=='d'){
            if(_write(1,p,BLOCK)!=BLOCK)ExitProcess(15);
        }else if(fwrite(p,8,BLOCK/8,output)!=BLOCK/8)ExitProcess(16);
    }else if(op=='l'){
        if(fgets(p,BLOCK,input)!=p || fputs(p,output)<0)ExitProcess(17);
    }else if(op=='p'){
        if(fgets(p,BLOCK,input)!=p || puts(p)<0)ExitProcess(18);
    }else if(op=='m'){
        if(memset(p,'A',BLOCK)!=p || memcpy(p+BLOCK,p,BLOCK)!=p+BLOCK)ExitProcess(19);
        if(memcmp(p,p+BLOCK,BLOCK))ExitProcess(20);
        p[BLOCK-1]='Z';
        if(memmove(p+1,p,BLOCK)!=p+1 || p[BLOCK]!='Z')ExitProcess(21);
        if(memmove(p,p+1,BLOCK)!=p || p[BLOCK-1]!='Z')ExitProcess(22);
        if(_write(1,p,BLOCK)!=BLOCK)ExitProcess(23);
    }else if(op=='q' || op=='r'){
        for(n=0;n<4;n++)if(memset(p,'B',SIZE)!=p)ExitProcess(24);
        if(op=='q')memset(p,1,BLOCK);
        if(_write(1,p,2)!=2)ExitProcess(25);
    }else if(op=='i'){
        if(ReadFile(in,p+1,SIZE,&k,0) || k || GetLastError()!=998)ExitProcess(26);
        if(!ReadFile(in,p,1,&k,0) || k!=1)ExitProcess(27);
        if(WriteFile(out,p+1,SIZE,&k,0) || k || GetLastError()!=998)ExitProcess(28);
        if(!WriteFile(out,p,1,&k,0) || k!=1)ExitProcess(29);
    }else if(op=='s'){
        if(ReadFile(in,p,SIZE+1,&k,0) || k || GetLastError()!=87)ExitProcess(30);
        if(WriteFile(out,p,SIZE+1,&k,0) || k || GetLastError()!=87)ExitProcess(31);
    }else if(op=='v'){
        fwrite(p+1,1,SIZE,output);
        ExitProcess(32);
    }else if(op=='x'){
        memcpy(p+1,p,BLOCK);
        ExitProcess(33);
    }else if(op=='z'){
        fwrite(p,0x8000000000000001ULL,2,output);
        ExitProcess(34);
    }else if(op=='y'){
        fread(p,2,0x8000000000000001ULL,input);
        ExitProcess(35);
    }else if(op=='h'){
        fread(p+1,1,SIZE,input);
        ExitProcess(36);
    }else if(op=='j'){
        memset(p,'Z',SIZE+1ULL);
        ExitProcess(37);
    }else if(op=='e'){
        if(_write(2,"!",1)!=1 || memset(p,'T',BLOCK)!=p)ExitProcess(38);
        if(_write(1,p,BLOCK)!=BLOCK)ExitProcess(39);
    }else ExitProcess(40);
    ExitProcess(0);
}
