/* SPDX-License-Identifier: GPL-3.0-only */
/* Freestanding Win64 CRT and handle interoperation, without a host CRT. */
typedef unsigned int U;
typedef unsigned long long Q;
extern const unsigned short *(*const GetCommandLineW)(void);
extern void (*const ExitProcess)(U);
extern U (*const GetLastError)(void);
extern int (*const ReadFile)(Q,void *,U,U *,void *);
extern int (*const WriteFile)(Q,const void *,U,U *,void *);
extern int (*const CloseHandle)(Q);
extern Q (*const CreateFileW)(const unsigned short *,U,U,void *,U,U,void *);
extern int (*const _open)(const char *,int);
extern int (*const _close)(int);
extern int (*const _read)(int,void *,U);
extern int (*const _stat64)(const char *,void *);
extern int (*const _fstat64)(int,void *);
extern int *(*const _errno)(void);
extern Q (*const _fdopen)(int,const char *);
extern Q (*const _get_osfhandle)(int);
extern Q (*const _wfopen)(const unsigned short *,const unsigned short *);
extern int (*const _fileno)(Q);
extern int (*const fclose)(Q);
extern Q (*const fread)(void *,Q,Q,Q);
extern unsigned char *(*const malloc)(Q);
#define CHECK(test,n) do { if(!(test))ExitProcess(n); } while(0)
#define BINARY 0x8000

void entry(void) {
    const unsigned short *cmd=GetCommandLineW();
    const unsigned short file[]={'a','.','t','x','t',0},mode[]={'r','b',0};
    U op=cmd[0]=='"'?cmd[1]:cmd[0],i,n;
    Q stat[8],f,h,second;
    unsigned char b[12],*large;
    int fd,slots[13];
    if(op=='n'){
        CHECK(_open("other.txt",0)==-1 && *_errno()==2,11);
        CHECK(_open("..\\a.txt",0)==-1 && *_errno()==22,12);
        CHECK(_open("D:\\a.txt",0)==-1 && *_errno()==13,13);
        CHECK(_open("a.txt",1)==-1 && *_errno()==13,14);
        CHECK(_open("a.txt",0x100)==-1 && *_errno()==22,15);
        CHECK(_open("a.txt",0xc000)==-1 && *_errno()==22,16);
        CHECK(CreateFileW(file,0x40000000,3,0,2,0,0)==~(Q)0 && GetLastError()==5,17);
        CHECK(_stat64("other.txt",stat)==-1 && *_errno()==2,18);
    }else if(op=='s'){
        h=CreateFileW(file,0x80000000,0,0,3,0,0);
        CHECK(h!=~(Q)0,20);
        CHECK(_open("a.txt",BINARY)==-1 && *_errno()==13,21);
        CHECK(!WriteFile(h,"X",1,&n,0) && GetLastError()==5 && !n,22);
        CHECK(CloseHandle(h),23);
        CHECK(_open("a.txt",BINARY)==3,24);
    }else if(op=='t'){
        fd=_open("a.txt",0x4000);
        CHECK(fd==3 && _read(fd,b,12)==3 && b[0]=='A' && b[1]==10 && b[2]=='B',30);
        CHECK(_read(fd,b,12)==0 && !_close(fd),31);
        CHECK(_close(fd)==-1 && *_errno()==9,32);
        CHECK(_fstat64(fd,stat)==-1 && *_errno()==9,33);
    }else if(op=='e'){
        for(i=0;i<13;i++){
            slots[i]=_open("a.txt",0);
            CHECK(slots[i]==(int)i+3,40);
        }
        CHECK(_open("a.txt",0)==-1 && *_errno()==24,41);
        CHECK(!_close(slots[4]) && _open("a.txt",0)==slots[4],42);
    }else if(op=='q'){
        large=malloc(65536);
        CHECK(large!=0,50);
        for(i=0;i<65;i++){
            fd=_open("a.txt",BINARY);
            CHECK(fd==3,51);
            if(i==64)CHECK(_read(fd,large,1)==-1 && *_errno()==5,52);
            else CHECK(_read(fd,large,65536)==65536 && large[65535]=='X',53);
            CHECK(!_close(fd),54);
        }
    }else if(op=='z'){
        fd=_open("a.txt",BINARY);
        CHECK(fd==3 && !_fstat64(fd,stat) && !stat[3] && !_read(fd,b,1),60);
    }else if(op=='p'){
        fd=_open("a.txt",BINARY);
        CHECK(_read(fd,(void *)1,4)==-1,61);
    }else{
        stat[7]=1234;
        CHECK(!_stat64("C:\\A.TXT",stat) && stat[3]==6 && stat[7]==1234,70);
        CHECK(stat[0]==((Q)0x8100<<48) && stat[1]==1 && !stat[2],71);
        CHECK(!stat[4] && !stat[5] && !stat[6],72);
        fd=_open("A.txt",BINARY);
        CHECK(fd==3 && !_fstat64(fd,stat) && stat[3]==6,73);
        CHECK(_read(fd,b,65537)==-1 && *_errno()==22,74);
        CHECK(_read(fd,b,1)==1 && b[0]=='A',75);
        h=_get_osfhandle(fd);
        CHECK(ReadFile(h,b,1,&n,0) && n==1 && b[0]==13,76);
        CHECK(!_fdopen(fd,"w") && *_errno()==22,77);
        f=_fdopen(fd,"rb");
        CHECK(f && _fileno(f)==fd && !_fstat64(fd,stat) && stat[3]==6,78);
        CHECK(!_fdopen(fd,"rb") && _close(fd)==-1 && *_errno()==9,79);
        second=_wfopen(file,mode);
        CHECK(second && _fileno(second)==4 && fread(b,1,1,second)==1 && b[0]=='A',80);
        CHECK(fread(b,1,8,f)==4 && b[0]==10 && b[2]==26 && b[3]=='C',81);
        CHECK(!fclose(f) && !fclose(second),82);
        CHECK(!ReadFile(h,b,1,&n,0) && GetLastError()==6,83);
        fd=_open("a.txt",BINARY);
        CHECK(fd==3 && _get_osfhandle(fd)!=h && _fdopen(fd,"rb")!=f,84);
        if(op=='x')fread(b,1,1,f);
    }
    ExitProcess(0);
}
