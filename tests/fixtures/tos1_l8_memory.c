/* SPDX-License-Identifier: GPL-3.0-only */
/* Run the same static AMD64 ELF on Linux and in the jobs interpreter. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <linux/memfd.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#define PAGE 4096
#define CHECK(expr) do { if(!(expr))return __LINE__%240+1; } while(0)
static long invoke(long nr,long a,long b,long c,long d,long e,long g)
{
    register long r10 __asm__("r10")=d;
    register long r8 __asm__("r8")=e;
    register long r9 __asm__("r9")=g;
    long result;
    __asm__ volatile("syscall":"=a"(result):"a"(nr),"D"(a),"S"(b),"d"(c),
                     "r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return result;
}
#define C(n,a,b,c) invoke(SYS_##n,(long)(a),(long)(b),(long)(c),0,0,0)
#define NEW(name,flags) C(memfd_create,name,flags,0)
#define SIZE(fd,n) C(ftruncate,fd,n,0)
#define CLOSE(fd) C(close,fd,0,0)
#define ADD(fd,bits) C(fcntl,fd,F_ADD_SEALS,bits)
#define GET(fd) C(fcntl,fd,F_GET_SEALS,0)
#define MAP(fd,count,prot,flags,off) ((volatile unsigned char *)invoke(SYS_mmap,0,(count)*PAGE,prot,flags,fd,off))
#define ANON(n) MAP(-1,n,3,MAP_PRIVATE|MAP_ANONYMOUS,0)
#define UNMAP(p,n) C(munmap,p,(n)*PAGE,0)
#define REMAP(p,old,n,flags) ((volatile unsigned char *)invoke(SYS_mremap,(long)(p),(old)*PAGE,(n)*PAGE,flags,0,0))
#define DISCARD(p,n) C(madvise,p,n,MADV_DONTNEED)
#define AT(n,fd,p,len,off) invoke(SYS_##n,fd,(long)(p),len,off,0,0)
#define WAIT(pid,status) C(wait4,pid,status,0)
#define FUTEX(p,op,val,timeout) invoke(SYS_futex,(long)(p),op,val,(long)(timeout),0,0)
#define VALID(p) ((long)(p)>0)

static int same(const char *a,const char *b)
{
    while(*a && *a==*b){a++;b++;}
    return *a==*b;
}

long app_main(long argc,char **argv)
{
    volatile unsigned char *p,*q,*r,*maps[4];
    long i,fd,alias,pid,n;
    int status=0;
    unsigned char buf[16]={0};
    CHECK(argc==2);
    if(same(argv[1],"resize")){
        /* Remove the middle page of a single reservation to force an
         * in-place expansion followed by relocation around a live guard. */
        p=ANON(3);
        CHECK(VALID(p));
        p[0]=44;p[PAGE-1]=95;p[2*PAGE]=88;
        CHECK(!UNMAP(p+PAGE,1));
        CHECK(REMAP(p,1,2,0)==p && !p[PAGE] && p[PAGE-1]==95);
        p[PAGE]=36;
        CHECK((long)REMAP(p,2,5,0)==-ENOMEM && p[0]==44 && p[PAGE]==36);
        q=REMAP(p,2,5,MREMAP_MAYMOVE);
        CHECK(VALID(q) && q!=p && q[0]==44 && q[PAGE]==36 && !q[4*PAGE]);
        CHECK(C(mprotect,p,PAGE,1)==-ENOMEM && p[2*PAGE]==88);
        q[4*PAGE]=88;
        CHECK(REMAP(q,5,2,0)==q && REMAP(q,2,5,0)==q && q[4*PAGE]==0);
        CHECK(!DISCARD(q,1) && q[0]==0 && q[PAGE]==36);
        CHECK(!UNMAP(q,5) && !UNMAP(p+2*PAGE,1));
    }else if(same(argv[1],"identity")){
        unsigned long stat[18];
        fd=NEW("a/b",MFD_CLOEXEC|MFD_ALLOW_SEALING);
        CHECK(fd>=0 && GET(fd)==0 && C(fcntl,fd,F_GETFD,0)==1);
        CHECK(C(write,fd,"hello",5)==5 && !C(fstat,fd,stat,0));
        CHECK(stat[2]==0 && stat[6]==5);
        alias=C(dup,fd,0,0);
        CHECK(alias>=0 && !C(fcntl,alias,F_GETFD,0));
        CHECK(AT(pwrite64,alias,"XX",2,1)==2 && C(lseek,fd,0,1)==5);
        CHECK(AT(pread64,fd,buf,5,0)==5 && same((char *)buf,"hXXlo"));
        CHECK(!ADD(alias,F_SEAL_SHRINK) && GET(fd)==F_SEAL_SHRINK);
        CHECK(SIZE(fd,0)==-EPERM && !SIZE(alias,2*PAGE));
        CHECK(!ADD(fd,F_SEAL_GROW) && SIZE(alias,3*PAGE)==-EPERM);
        CHECK(AT(pwrite64,alias,"z",1,2*PAGE)==-EPERM);
        CHECK(!ADD(fd,F_SEAL_WRITE|F_SEAL_SEAL) && GET(alias)==15);
        CHECK(C(write,fd,"x",1)==-EPERM && ADD(alias,0)==-EPERM);
        CHECK(!CLOSE(fd) && !CLOSE(alias));
        fd=NEW("a/b",0);
        CHECK(fd>=0 && GET(fd)==F_SEAL_SEAL && ADD(fd,F_SEAL_WRITE)==-EPERM);
        CHECK(C(read,fd,buf,1)==0);
    }else if(same(argv[1],"growth")){
        unsigned long v[4]={(long)"X",1,(long)"Y",1};
        fd=NEW("no-growth",2);
        CHECK(fd>=0 && C(write,fd,"abcd",4)==4 && !ADD(fd,F_SEAL_GROW));
        CHECK(AT(pwrite64,fd,"XY",2,3)==-EPERM);
        CHECK(C(lseek,fd,3,0)==3 && C(writev,fd,v,2)==-EPERM);
        CHECK(C(lseek,fd,0,1)==3 && AT(pread64,fd,buf,4,0)==4);
        CHECK(same((char *)buf,"abcd") && C(write,fd,"Z",1)==1);
    }else if(same(argv[1],"busy")){
        fd=NEW("shared",2);
        CHECK(fd>=0 && !SIZE(fd,3*PAGE));
        p=MAP(fd,1,3,MAP_SHARED,0);
        CHECK(VALID(p) && !C(mprotect,p,PAGE,PROT_READ));
        CHECK(ADD(fd,F_SEAL_WRITE|F_SEAL_GROW)==-EBUSY && !GET(fd));
        CHECK(!C(mprotect,p,PAGE,3));
        p[0]=27;
        q=REMAP(p,1,3,MREMAP_MAYMOVE);
        CHECK(VALID(q) && q[0]==27);
        q[2*PAGE]=29;
        CHECK(AT(pread64,fd,buf,1,2*PAGE)==1 && buf[0]==29);
        CHECK(REMAP(q,3,1,0)==q && ADD(fd,F_SEAL_WRITE)==-EBUSY);
        /* A remap never extends the inode. Access beyond the new EOF
         * must signal the child, and regrowth must yield zeroes. */
        CHECK(!SIZE(fd,0));
        pid=C(fork,0,0,0);
        CHECK(pid>=0);
        if(!pid){q[0]=61;return 99;}
        CHECK(WAIT(pid,&status)==pid && (status&127)==7);
        CHECK(!SIZE(fd,PAGE) && !q[0]);
        q[0]=27;
        CHECK(!UNMAP(q,1) && !ADD(fd,F_SEAL_WRITE));
        CHECK((long)MAP(fd,1,3,MAP_SHARED,0)==-EPERM);
        q=MAP(fd,1,1,MAP_SHARED,0);
        CHECK(VALID(q) && q[0]==27 && C(mprotect,q,PAGE,3)==-EACCES);
        q=REMAP(q,1,2,MREMAP_MAYMOVE);
        CHECK(VALID(q) && q[0]==27 && C(mprotect,q+PAGE,PAGE,3)==-EACCES);
        p=MAP(fd,1,3,MAP_PRIVATE,0);
        CHECK(VALID(p));
        p[0]=22;
        CHECK(q[0]==27 && p[0]==22);
    }else if(same(argv[1],"future")){
        fd=NEW("future",2);
        CHECK(fd>=0 && !SIZE(fd,PAGE));
        p=MAP(fd,1,3,MAP_SHARED,0);
        CHECK(VALID(p) && !ADD(fd,F_SEAL_FUTURE_WRITE));
        CHECK(C(write,fd,"x",1)==-EPERM && (long)MAP(fd,1,3,MAP_SHARED,0)==-EPERM);
        p[0]=33;
        CHECK(AT(pread64,fd,buf,1,0)==1 && buf[0]==33);
        CHECK(ADD(fd,F_SEAL_WRITE)==-EBUSY && !UNMAP(p,1) && !ADD(fd,F_SEAL_WRITE));
    }else if(same(argv[1],"cow")){
        fd=NEW("copy",2);
        CHECK(fd>=0 && !SIZE(fd,4*PAGE));
        p=MAP(fd,1,3,MAP_PRIVATE,PAGE);
        q=MAP(fd,3,3,MAP_SHARED,PAGE);
        CHECK(VALID(p) && VALID(q));
        q[0]=18;p[0]=91;q[0]=22;q[2*PAGE]=99;
        r=REMAP(p,1,3,MREMAP_MAYMOVE);
        CHECK(VALID(r) && r[0]==91 && r[2*PAGE]==99);
        CHECK(!CLOSE(fd) && !DISCARD(r,1) && r[0]==22);
        CHECK(!DISCARD(q,3*PAGE) && q[2*PAGE]==99);
        CHECK(!UNMAP(q,3) && r[2*PAGE]==99);
    }else if(same(argv[1],"futex")){
        int pipe[2];
        long deadline[2]={3,0},pause[2]={0,100000};
        fd=NEW("wait",2);
        CHECK(fd>=0 && !SIZE(fd,4*PAGE) && !C(pipe,pipe,0,0));
        p=MAP(fd,1,3,MAP_SHARED,PAGE);
        CHECK(VALID(p));
        *(volatile int *)p=1;
        pid=C(fork,0,0,0);
        CHECK(pid>=0);
        if(!pid){
            q=MAP(fd,1,3,MAP_SHARED,PAGE);
            CHECK(VALID(q) && q!=p && !UNMAP(p,1) && !CLOSE(fd));
            CHECK(C(write,pipe[1],"w",1)==1);
            CHECK(!FUTEX(q,FUTEX_WAIT,1,deadline));
            CHECK(q[12]==79);
            q[13]=61;
            return 38;
        }
        CHECK(C(read,pipe[0],buf,1)==1);
        r=REMAP(p,1,3,MREMAP_MAYMOVE);
        CHECK(VALID(r) && !CLOSE(fd));
        r[12]=79;
        for(i=0;i<2000;i++){
            n=FUTEX(r,FUTEX_WAKE,1,0);
            CHECK(n>=0);
            if(n)break;
            C(nanosleep,pause,0,0);
        }
        CHECK(n==1 && WAIT(pid,&status)==pid && status==(38<<8) && r[13]==61);
    }else if(same(argv[1],"inherit")){
        fd=NEW("pin",2);
        CHECK(fd>=0 && !SIZE(fd,PAGE));
        p=MAP(fd,1,3,MAP_SHARED,0);
        CHECK(VALID(p));
        pid=C(fork,0,0,0);
        CHECK(pid>=0);
        if(!pid){
            CHECK(!UNMAP(p,1) && ADD(fd,F_SEAL_WRITE)==-EBUSY);
            CHECK(!ADD(fd,F_SEAL_SHRINK));
            return 23;
        }
        CHECK(WAIT(pid,&status)==pid && status==(23<<8) && GET(fd)==F_SEAL_SHRINK);
        CHECK(!UNMAP(p,1) && !ADD(fd,F_SEAL_WRITE));
    }else if(same(argv[1],"exec")){
        char *av[]={argv[0],"after",0},*ev[]={0};
        fd=NEW("exec",MFD_CLOEXEC|MFD_ALLOW_SEALING);
        CHECK(fd==3 && !SIZE(fd,PAGE) && C(dup,fd,0,0)==4);
        p=MAP(fd,1,3,MAP_SHARED,0);
        CHECK(VALID(p));
        p[0]=51;
        C(execve,argv[0],av,ev);
        return 99;
    }else if(same(argv[1],"after")){
        CHECK(GET(3)==-EBADF && !ADD(4,F_SEAL_WRITE));
        CHECK(AT(pread64,4,buf,1,0)==1 && buf[0]==51);
    }else if(same(argv[1],"reuse")){
        for(i=0;i<70;i++){
            fd=NEW("never-persist",2);
            CHECK(fd>=0 && !GET(fd) && !SIZE(fd,PAGE));
            p=MAP(fd,1,3,MAP_SHARED,0);
            CHECK(VALID(p) && !CLOSE(fd) && !p[0]);
            p[0]=44;
            alias=NEW("never-persist",2);
            CHECK(alias>=0 && !SIZE(alias,PAGE));
            q=MAP(alias,1,3,MAP_SHARED,0);
            CHECK(VALID(q) && !q[0] && p[0]==44);
            CHECK(!CLOSE(alias) && !UNMAP(q,1) && !UNMAP(p,1));
        }
    }else if(same(argv[1],"bad")){
        char label[251];
        for(i=0;i<250;i++)label[i]='a';
        label[250]=0;
        CHECK(NEW(label,0)==-EINVAL && NEW((void *)1,0)==-EFAULT);
        p=ANON(2);
        CHECK(VALID(p) && !C(mprotect,p+PAGE,PAGE,0));
        p[PAGE-2]='a';
        fd=NEW(p+PAGE-2,0);
        CHECK(fd>=0 && !CLOSE(fd));
        p[PAGE-1]='b';
        CHECK(NEW(p+PAGE-2,0)==-EFAULT);
        label[249]=0;
        fd=NEW(label,2);
        CHECK(fd>=0 && ADD(fd,0x8000)==-EINVAL && !GET(fd));
        CHECK(AT(pwrite64,fd,1,8,0)==-EFAULT && !C(lseek,fd,0,2));
        CHECK(AT(pread64,fd,buf,1,-2)==-EINVAL && GET(-1)==-EBADF);
        CHECK((long)REMAP(1,1,2,1)==-EINVAL);
        CHECK(DISCARD(1,PAGE)==-EINVAL);
    }else if(same(argv[1],"limit")){
        unsigned long limit[2]={PAGE,PAGE};
        p=ANON(2);
        CHECK(VALID(p));
        p[0]=65;
        CHECK(!C(setrlimit,9,limit,0));
        CHECK((long)REMAP(p,2,4,1)==-ENOMEM && p[0]==65);
        CHECK(REMAP(p,2,1,0)==p && p[0]==65);
    /* Interpreter-specific limits and recovery. */
    }else if(same(argv[1],"fds")){
        for(i=3;i<16;i++)CHECK(NEW("full",2)==i);
        for(i=0;i<40;i++)CHECK(NEW("failed",2)==-EMFILE);
        CHECK(!CLOSE(9) && NEW("retry",0)==9 && GET(9)==F_SEAL_SEAL);
    }else if(same(argv[1],"pool")){
        volatile unsigned char *held[31];
        for(i=0;i<31;i++){
            fd=NEW("held",2);
            CHECK(fd>=0 && !SIZE(fd,PAGE));
            held[i]=MAP(fd,1,3,MAP_SHARED,0);
            CHECK(VALID(held[i]) && !CLOSE(fd));
            held[i][0]=(unsigned char)(i+1);
        }
        CHECK(NEW("full",2)==-ENOSPC);
        CHECK(!UNMAP(held[13],1));
        fd=NEW("fresh",2);
        CHECK(fd>=0 && !SIZE(fd,PAGE));
        p=MAP(fd,1,3,MAP_SHARED,0);
        CHECK(VALID(p) && !p[0]);
        for(i=0;i<31;i++)if(i!=13)CHECK(held[i][0]==i+1);
    }else if(same(argv[1],"capacity")){
        fd=NEW("quota",2);
        CHECK(fd>=0 && SIZE(fd,65537)==-EFBIG && !SIZE(fd,65536));
        for(i=0;i<4;i++){
            maps[i]=MAP(fd,16,3,MAP_SHARED,0);
            CHECK(VALID(maps[i]));
        }
        maps[0][0]=72;
        CHECK((long)REMAP(maps[0],16,17,1)==-ENOMEM && maps[1][0]==72);
        CHECK(!UNMAP(maps[3],16) && REMAP(maps[1],16,8,0)==maps[1]);
        CHECK(!UNMAP(maps[1],8) && !UNMAP(maps[0],16) && !UNMAP(maps[2],16));
        CHECK(!ADD(fd,F_SEAL_WRITE));
    }else if(same(argv[1],"bounds")){
        p=ANON(2);q=ANON(1);
        CHECK(VALID(p) && VALID(q) && q+PAGE==p);
        q[0]=33;p[0]=72;
        CHECK((long)REMAP(q,3,4,1)==-EFAULT && (long)REMAP(p,1,2,1)==-EFAULT);
        CHECK((long)REMAP(p,2,4,3)==-EINVAL && (long)REMAP(p,2,4,5)==-EINVAL);
        CHECK((long)REMAP(p,2,4097,1)==-ENOMEM && q[0]==33 && p[0]==72);
        CHECK(C(mprotect,p,PAGE,1)==0 && (long)REMAP(p,2,3,1)==-EFAULT);
        CHECK(DISCARD(p,3*PAGE)==-ENOMEM && p[0]==72);
        CHECK(DISCARD(-PAGE,PAGE)==-EINVAL && DISCARD(p,-1)==-EINVAL);
        CHECK(C(madvise,p,PAGE,77)==-EINVAL && C(mprotect,p,PAGE,7)==-EPERM);
        CHECK(NEW("bad",4)==-EINVAL && (long)MAP(-1,1,7,34,0)==-EPERM);
    }else if(same(argv[1],"snapshot")){
        fd=NEW("not-in-tree",2);
        CHECK(fd>=0 && C(write,fd,"L8-transient-data",17)==17);
        CHECK(C(open,"/tmp/not-in-tree",0,0)==-ENOENT);
    }else if(same(argv[1],"vector")){
        unsigned long v[4]={(long)"abc",3,(long)"def",3};
        fd=NEW("vector",2);
        CHECK(fd>=0 && C(write,fd,"123456",6)==6);
        CHECK(!C(fcntl,fd,F_SETFL,O_APPEND));
        CHECK(invoke(SYS_pwritev2,fd,(long)v,2,0,0,32)==6);
        CHECK(C(lseek,fd,0,1)==6 && AT(pread64,fd,buf,6,0)==6 && same((char *)buf,"abcdef"));
        v[2]=1;
        CHECK(invoke(SYS_pwritev2,fd,(long)v,2,1,0,32)==-EFAULT);
        CHECK(invoke(SYS_pwritev2,fd,(long)v,2,1,0,4)==-EOPNOTSUPP);
        CHECK(AT(pread64,fd,buf,6,0)==6 && same((char *)buf,"abcdef"));
        CHECK(!ADD(fd,F_SEAL_WRITE) && C(writev,fd,v,1)==-EPERM);
    }else return 99;
    CHECK(C(write,1,"TOS1-L8 OK\n",11)==11);
    return 0;
}
