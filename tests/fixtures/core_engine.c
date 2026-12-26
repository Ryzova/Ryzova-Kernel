/* SPDX-License-Identifier: GPL-3.0-only */
/* Compare architectural state at every possible poll boundary. The oracle
 * is the original one-instruction interface, including its fault behavior. */
#include "../../ryzova/compat/linux/process.h"
#include "../../ryzova/compat/windows/runtime.h"
#include "../../ryzova/compat/macos/m8_start.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../sys/include/ryzloop.h"
#ifdef K12_HOST_CHECK
#include "../../ryzova-foundations/phase1-core/k12_amd64.h"
#endif

static unsigned char code[8192], stack[CW_STACK];
static RyzLinuxMemory memory;
static RyzLinuxProcess process;
static CwMachine initial;
static uint32_t seed=0x912ec811U;

static uint32_t sample(void)
{
    seed=seed*1664525U+1013904223U;
    return seed;
}

static void compare(unsigned length,unsigned max)
{
    CwMachine m=initial, reference;
    RyzVmResult result={0}, expected={0};
    RyzCpu linuxcpu, scalar;
    uint64_t clock, start, last=0;
    unsigned i, n=max, q=64-max;
    int status, slow=CW_OK;

    ryz_cpu_init(&linuxcpu,&process,&memory,0,0,&result);
    for(i=0;i<16;i++){
        uint64_t hi=sample();
        m.r[i]=linuxcpu.r[i]=(hi<<32)|sample();
    }
    m.flags=linuxcpu.flags=(sample()&0x8d5U)|2;
    reference=m;
    scalar=linuxcpu;
    scalar.result=&expected;
    status=cw_cpu_batch(&m,NULL,&n);
    assert(n && n<=max);
    for(i=0;i<n;i++){
        last=reference.ip;
        slow=cw_cpu_step(&reference);
        if(slow)break;
    }
    assert(status==slow && m.ip==reference.ip && m.last_guest_ip==last);
    assert(!memcmp(m.r,reference.r,sizeof m.r) && m.flags==reference.flags);
    assert(m.ip<=length || status!=CW_OK);
    start=clock=sample()&1 ? 100 : UINT64_MAX-3;
    status=ryz_cpu_slice(&linuxcpu,&q,&clock);
    for(i=0;i<max;i++){
        slow=ryz_cpu_tick(&scalar);
        if(slow)break;
    }
    assert(status==slow && q==63);
    assert(clock==(UINT64_MAX-start<max-1 ? UINT64_MAX : start+max-1));
    assert(linuxcpu.ip==scalar.ip && linuxcpu.flags==scalar.flags);
    assert(!memcmp(linuxcpu.r,scalar.r,sizeof scalar.r));
    assert(result.executed_steps==expected.executed_steps);
    assert(result.last_rip==expected.last_rip && !result.syscall_count);
}

static void corpus(void)
{
    static const unsigned char ops[]={
        0x01,0x03,0x09,0x0b,0x11,0x13,0x19,0x1b,0x21,0x23,
        0x29,0x2b,0x31,0x33,0x39,0x3b,0x83,0x85,0x89,0x8b,0xff
    };
    unsigned i,j,k,n,op;
    initial.stack=stack;
    initial.stack_base=0x40000;
    initial.image=code;
    initial.plan.image_bytes=sizeof code;
    initial.plan.count=1;
    initial.plan.sections[0].size=4096;
    initial.plan.sections[0].permissions=CW_R|CW_X;
    memory.bytes=code;
    memory.size=sizeof code;
    memory.pages[0]=RYZ_MAP|RYZ_EXEC|RYZ_READ;
    for(i=0;i<4096;i++){
        n=0;
        for(j=0;j<64;j++){
            if((sample()>>16)%5==0){
                code[n++]=0x70+(sample()>>28);
                code[n++]=1;
                code[n++]=0x90;
                continue;
            }
            if(sample()&0x100)code[n++]=0x40+(sample()>>28);
            op=ops[sample()%(sizeof ops)];
            code[n++]=(unsigned char)op;
            k=(sample()>>8)&(op==0xff?15:63);
            code[n++]=(unsigned char)(0xc0+k);
            if(op==0x83)code[n++]=(unsigned char)(sample()>>24);
        }
        compare(n,i%64+1);
    }
}

/* The same generated body drives two real interpreters and, on AMD64
 * Linux, a separately compiled native iteration. No arbitrary guest input
 * is ever handed to the host emitter. */
static void loops(void)
{
    static const unsigned char ops[]={
        0x01,0x03,0x09,0x0b,0x11,0x13,0x19,0x1b,0x21,0x23,
        0x29,0x2b,0x31,0x33,0x39,0x3b,0x83,0x85,0x89,0x8b,0xff
    };
    unsigned i,j,n,count,op,modrm;
    K12Loop loop;
    static const unsigned char truncated[]={0x01,0xc0,0x48,0x83,0xe9};
    static const unsigned char memory_op[]={0x01,0xc0,0x8b,0x00};
    static const unsigned char inner[]={0x01,0xc0,0x75,0xfc};
    static const unsigned char carry[]={0x01,0xc1,0x89,0xd3,0x11,0xc0,0xff,0xca};
    static const unsigned char dead[]={0x31,0xd8,0x90,0x83,0xe9,0x01};

    assert(!k12translate(&loop,truncated,sizeof truncated));
    assert(!k12translate(&loop,memory_op,sizeof memory_op));
    assert(!k12translate(&loop,inner,sizeof inner));
    assert(k12translate(&loop,carry,sizeof carry));
    assert(loop.ops[0].kind==0 && loop.ops[2].kind==2);
    assert(k12translate(&loop,dead,sizeof dead));
    assert(loop.ops[0].kind==K12XorFast && loop.ticks==4 && loop.count==2);
    memset(code,0x90,sizeof code);
    memcpy(code,dead,sizeof dead);
    assert(k12translate(&loop,code,sizeof dead+K12MaxOps-3));
    assert(!k12translate(&loop,code,sizeof dead+K12MaxOps-2));
#ifdef K12_HOST_CHECK
    {
        K12Native block={0};
        unsigned char small[8];
        assert(k12translate(&loop,dead,sizeof dead));
        assert(!k12emit(small,sizeof small,&loop));
        loop.ops[0].dst=16;
        assert(!k12compile(&block,&loop) && !block.page);
    }
#endif
    for(i=0;i<2048;i++){
        memset(code,0x90,128);
        count=1+(sample()>>16)%12;
        n=0;
        for(j=0;j<count;j++){
            if(sample()&0x400)code[n++]=0x40+(sample()>>28);
            op=ops[(sample()>>8)%sizeof ops];
            code[n++]=(unsigned char)op;
            modrm=(sample()>>16)&(op==0xff?15:63);
            code[n++]=(unsigned char)(0xc0+modrm);
            if(op==0x83)code[n++]=(unsigned char)(sample()>>24);
        }
        assert(k12translate(&loop,code,n));
        assert(loop.count==count && loop.ticks==count+1);
        code[n]=(i&16)?0x70+(i&15):0xeb;
        code[n+1]=(unsigned char)(0U-n-2);
        compare(128,64);
        compare(128,1+i%64);
#ifdef K12_HOST_CHECK
        {
            K12Native block={0};
            CwMachine m=initial, ref;
            unsigned round;
            for(j=0;j<16;j++){
                uint64_t high=sample();
                m.r[j]=(high<<32)|sample();
            }
            m.flags=0x202|(sample()&0x8d5);
            ref=m;
            assert(k12compile(&block,&loop));
            assert(!k12compile(&block,&loop));
            for(round=0;round<4;round++){
                ref.ip=0;
                for(j=0;j<count;j++)assert(cw_cpu_step(&ref)==CW_OK);
                k12invoke(&block,m.r,&m.flags);
                assert(ref.ip==n && ref.flags==m.flags);
                assert(!memcmp(ref.r,m.r,sizeof m.r));
            }
            k12release(&block);
            assert(!block.page && !block.size);
        }
#endif
    }
}

static void boundaries(void)
{
    CwMachine m;
    RyzVmResult result;
    RyzCpu c;
    uint64_t clock;
    unsigned n,q,i;
    static const unsigned char loop[]={0x83,0xc0,0x01,0xeb,0xfb};
    memcpy(code,loop,sizeof loop);
    for(i=1;i<=129;i++){
        m=initial;
        assert(cw_run(&m,i)==CW_BUDGET && m.instructions==i);
        assert(m.r[0]==(i+1)/2 && m.ip==(i&1?3:0));
        assert(m.last_guest_ip==(i&1?0:3));
        memset(&result,0,sizeof result);
        result.instruction_limit=i;
        ryz_cpu_init(&c,&process,&memory,0,0,&result);
        clock=0;
        for(q=0;;q++){
            int status=ryz_cpu_slice(&c,&q,&clock);
            if(status==RYZ_VM_STEP_LIMIT)break;
            assert(status==RYZ_VM_OK);
            clock++;
        }
        assert(result.executed_steps==i && clock==i);
        assert(c.r[0]==m.r[0] && c.ip==m.ip && result.last_rip==m.last_guest_ip);
    }
    m=initial;
    n=999;
    assert(cw_cpu_batch(&m,NULL,&n)==CW_OK && n==64 && !m.ip);
    /* Replace instructions and revoke executable rights between calls. */
    code[1]=0xe8;
    n=2;
    assert(cw_cpu_batch(&m,NULL,&n)==CW_OK && m.r[0]==31);
    m.plan.sections[0].permissions=CW_R;
    assert(cw_cpu_batch(&m,NULL,&n)==CW_MEMORY && m.r[0]==31 && !m.ip);
    /* A partial register operation may not consume a non-executable byte. */
    code[4094]=0x83;code[4095]=0xc0;code[4096]=0x7f;
    m=initial;m.ip=4094;n=32;
    assert(cw_cpu_batch(&m,NULL,&n)==CW_MEMORY && !m.r[0] && m.ip==4094);
    memset(&result,0,sizeof result);
    ryz_cpu_init(&c,&process,&memory,4094,0,&result);
    q=0;clock=0;
    assert(ryz_cpu_slice(&c,&q,&clock)==RYZ_VM_MAP_ERROR && !c.r[0] && c.ip==4094);
    /* Illegal encodings and exceptions stay at the faulting instruction. */
    for(i=0;i<3;i++){
        const unsigned char fault[][3]={{0x0f,0x0b,0},{0xf7,0xf1,0},{0xf0,0x31,0xc0}};
        code[0]=0x31;code[1]=0xc0;
        memcpy(code+2,fault[i],3);
        m=initial;
        assert(cw_run(&m,8)==(i==1?CW_DIVIDE:CW_OPCODE));
        assert(m.instructions==2 && m.ip==2 && m.last_guest_ip==2);
        memset(&result,0,sizeof result);
        ryz_cpu_init(&c,&process,&memory,0,0,&result);
        q=0;clock=0;
        assert(ryz_cpu_slice(&c,&q,&clock)==(i==1?RYZ_VM_ARITHMETIC_ERROR:RYZ_VM_OPCODE_UNSUPPORTED));
        assert(result.executed_steps==2 && result.last_rip==2 && c.ip==2);
    }
}

/* Exercise the ordinary PE loader and M8 dyld path with a variable budget. */
static unsigned char image[Mac8Limit], arena[Mac8ArenaBytes];
int main(int argc,char **argv)
{
    FILE *fp;
    unsigned budget,size;
    int status;
    if(argc==1){
        corpus();
        loops();
        boundaries();
        return 0;
    }
    assert(argc==4);
    fp=fopen(argv[2],"rb");
    assert(fp);
    size=(unsigned)fread(image,1,sizeof image,fp);
    assert(feof(fp) && !fclose(fp));
    budget=(unsigned)strtoul(argv[3],NULL,10);
    if(!strcmp(argv[1],"windows")){
        CwMachine m;
        assert(cw_load_profile(image,size,0,arena,sizeof arena,&m,CW_PROFILE_TRACE)==CW_OK);
        status=cw_run(&m,budget);
        printf("%d %u %u %llu\n",status,m.instructions,m.exit_code,(unsigned long long)m.last_guest_ip);
        return status || m.exit_code;
    }else{
        Mac8Stop out={0};
        const char *args[]={"loop"};
        status=mac8_run(image,size,arena,sizeof arena,0x1234567800000000ULL,
                        1,args,budget,NULL,0,&out);
        printf("%d %u %u %llu\n",status,out.steps,out.exit_code,out.last_pc);
        return status!=2 || out.exit_code;
    }
}
