/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the same redirected stream across CRT and Win32 entry points. */
typedef unsigned int Dword;
typedef unsigned long long Word;
extern Word (*const __acrt_iob_func)(Dword);
extern Word (*const _get_osfhandle)(int);
extern int (*const getc)(Word);
extern Word (*const fwrite)(const void *,Word,Word,Word);
extern int (*const puts)(const char *);
extern int (*const fclose)(Word);
extern int (*const ReadFile)(Word,void *,Dword,Dword *,void *);
extern int (*const WriteFile)(Word,const void *,Dword,Dword *,void *);
extern void (*const ExitProcess)(Dword);

void entry(void) {
    Word input=__acrt_iob_func(0);
    Word handle=_get_osfhandle(0);
    unsigned char bytes[2];
    Dword n;
    int first;
    /* Leave a CR at a refill boundary when a full block of padding is used. */
    do { first=getc(input); } while(first==' ');
    if(first<0)ExitProcess(10);
    bytes[0]=(unsigned char)first;
    if(!ReadFile(handle,bytes+1,1,&n,0) || n!=1)ExitProcess(11);
    if(fwrite(bytes,1,2,__acrt_iob_func(1))!=2)ExitProcess(12);
    if(!WriteFile(_get_osfhandle(2),"!",1,&n,0) || n!=1)ExitProcess(13);
    if(puts("ok")<0)ExitProcess(14);
    if(fclose(input) || ReadFile(handle,bytes,1,&n,0))ExitProcess(15);
    ExitProcess(0);
}
