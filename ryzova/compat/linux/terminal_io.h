/* SPDX-License-Identifier: GPL-3.0-only */
/* Single guest terminal. AMD64 Linux kernel termios is four little-endian
 * flag words, a line discipline byte and 19 control characters. */
#ifndef RYZ_LINUX_TERMINAL_IO_H
#define RYZ_LINUX_TERMINAL_IO_H
#define TTY_ISIG 1U
#define TTY_CANON 2U
#define TTY_ECHO 8U
#define TTY_ECHOE 16U
#define TTY_NOFLSH 128U
#define TTY_TOSTOP 256U
#define TTY_ECHOCTL 512U
#define TTY_EOF 256U
#define TTY_EOL 512U

static uint32_t tty_word(const unsigned char *p)
{
    uint32_t n;
    memcpy(&n,p,4);
    return n;
}

void ryz_terminal_init(RyzTerminal *t,const RyzTerminalPort *port)
{
    static const unsigned char cc[19]={3,28,127,21,4,0,1,0,17,19,26,0,18,15,23,22,0,0,0};
    memset(t,0,sizeof *t);
    t->port=port;
    encode(t->size,port->rows,2);encode(t->size+2,port->columns,2);
    encode(t->settings,0x100,4); /* ICRNL */
    encode(t->settings+4,5,4); /* OPOST | ONLCR */
    encode(t->settings+8,0xbf,4); /* B38400 | CS8 | CREAD */
    encode(t->settings+12,0x23b,4); /* ISIG ICANON ECHO ECHOE ECHOK ECHOCTL */
    memcpy(t->settings+17,cc,sizeof cc);
}

static void tty_resize(RyzTerminal *t,const unsigned char *size)
{
    if(memcmp(size,t->size,8)){
        memcpy(t->size,size,8);
        t->group(t->jobs,t->foreground,28); /* SIGWINCH */
    }
}

/* Charge the expanded output and line discipline echo to the same world
 * budget as ordinary writes. Both sides use the caller's existing sink. */
static int64_t tty_emit(RyzLinuxProcess *p,int stream,const unsigned char *s,size_t n,uint64_t *total)
{
    unsigned char out[256];
    size_t i=0,len,start,off;
    int64_t sent;
    int crlf=(tty_word(p->world->terminal->settings+4)&5)==5;
    while(i<n){
        start=i;len=0;
        while(i<n && len<sizeof out-1){
            if(crlf && s[i]=='\n')out[len++]='\r';
            out[len++]=s[i++];
        }
        if(len>RYZ_LINUX_FILE_MAX-*total)return start?(int64_t)start:-L_ENOSPC;
        for(off=0;off<len;off+=(size_t)sent){
            sent=p->write_output(p->write_context,stream,out+off,len-off);
            if(sent<=0 || (uint64_t)sent>len-off)return start?(int64_t)start:-L_EIO;
            *total+=(uint64_t)sent;
        }
    }
    return (int64_t)n;
}

static void tty_flush(RyzTerminal *t)
{
    t->head=t->used=t->ready=0;
}

static int tty_input(RyzLinuxProcess *p,unsigned int ch)
{
    RyzTerminal *t=p->world->terminal;
    unsigned int local=tty_word(t->settings+12),input=tty_word(t->settings);
    unsigned int n=0,sig=0,tail;
    unsigned char *cc=t->settings+17,echo[3];
    int canon=(local&TTY_CANON)!=0;
    if(ch=='\r'){
        if(input&128)return 1;
        if(input&256)ch='\n';
    }else if(ch=='\n' && (input&64))ch='\r';
    if(ch && (local&TTY_ISIG)){
        if(ch==cc[0])sig=2;
        else if(ch==cc[1])sig=3;
        else if(ch==cc[10])sig=20;
    }
    if(sig){
        if(!(local&TTY_NOFLSH))tty_flush(t);
        t->group(t->jobs,t->foreground,sig);
    }else if(canon && ch && (ch==cc[2] || ch==cc[3])){
        if(t->used==t->ready)return 1;
        if(ch==cc[3]){
            t->used=t->ready;
            if((local&0x28)==0x28)echo[n++]='\n';
        }else{
            t->used--;
            if((local&(TTY_ECHO|TTY_ECHOE))==(TTY_ECHO|TTY_ECHOE)){
                echo[n++]='\b';echo[n++]=' ';echo[n++]='\b';
            }
        }
        goto emit;
    }else{
        tail=(t->head+t->used)%RYZ_TERM_QUEUE;
        if(canon && ch && ch==cc[4]){
            if(t->used==t->ready){t->queue[tail]=TTY_EOF;t->used++;}
            else t->queue[(tail+RYZ_TERM_QUEUE-1)%RYZ_TERM_QUEUE]|=TTY_EOL;
            t->ready=t->used;return 1;
        }
        /* Reserve a final delimiter in the canonical input line. */
        if(canon && t->used==RYZ_TERM_QUEUE-1 && ch!='\n' && t->ready==0)return 1;
        t->queue[tail]=(uint16_t)ch;t->used++;
        if(!canon)t->ready=t->used;
        else if(ch=='\n' || (ch && ch==cc[11])){
            t->queue[tail]|=TTY_EOL;t->ready=t->used;
        }
    }
    if(local&TTY_ECHO){
        if((local&TTY_ECHOCTL) && (ch<32 || ch==127) && ch!='\t' && ch!='\n'){
            echo[n++]='^';echo[n++]=(unsigned char)(ch^64);
        }else echo[n++]=(unsigned char)ch;
    }else if(canon && ch=='\n' && (local&64))echo[n++]='\n';
 emit:
    return !n || tty_emit(p,1,echo,n,&p->world->output_bytes)==(int64_t)n?1:-1;
}

int ryz_terminal_pump(RyzLinuxProcess *p,int wait)
{
    RyzTerminal *t=p->world->terminal;
    unsigned int a=0,b=0;
    unsigned char size[8];
    int event;
    if(t->end || t->used==RYZ_TERM_QUEUE)return 0;
    if(t->events==RYZ_TERM_EVENTS){
        t->end=1;t->ready=t->used;return 1;
    }
    event=t->port->next(t->port->context,wait,&a,&b);
    if(event==RYZ_TERM_NONE)return 0;
    t->events++;
    if(event==RYZ_TERM_END){t->end=1;t->ready=t->used;return 1;}
    if(event==RYZ_TERM_BYTE && a<=255)return tty_input(p,a);
    if(event==RYZ_TERM_SIZE && a && b && a<=65535 && b<=65535){
        encode(size,a,2);encode(size+2,b,2);encode(size+4,0,4);
        tty_resize(t,size);return 1;
    }
    return -1;
}

/* Block a background caller until its process group is continued and
 * brought to the foreground. A masked or ignored TTIN cannot stop a read. */
static int64_t tty_background(RyzLinuxProcess *p,unsigned int sig)
{
    RyzTerminal *t=p->world->terminal;
    if(p->session_pid!=t->session || p->group_pid==t->foreground)return 0;
    if((p->signal_mask&(UINT64_C(1)<<(sig-1))) || word64(RYZ_ACTION(p,sig-1))==1)
        return sig==21?-L_EIO:0;
    t->group(t->jobs,p->group_pid,sig);
    return RYZ_LINUX_BLOCKED;
}

static int64_t tty_read(RyzLinuxProcess *p,uint64_t fd,unsigned char *buf,size_t n)
{
    RyzTerminal *t=p->world->terminal;
    size_t i=0;
    unsigned int ch;
    int64_t error;
    if(p->fds[fd].mode==1)return -L_EBADF;
    error=tty_background(p,21);if(error)return error;
    if(!t->ready){
        if(t->end)return 0;
        if(p->fds[fd].nonblock)return -11;
        if(!(tty_word(t->settings+12)&TTY_CANON) && !t->settings[23])return 0;
        t->waiting=1;return RYZ_LINUX_BLOCKED;
    }
    while(i<n && t->ready){
        ch=t->queue[t->head];
        t->head=(t->head+1)%RYZ_TERM_QUEUE;t->used--;t->ready--;
        if(ch==TTY_EOF)break;
        buf[i++]=(unsigned char)ch;
        if(ch&TTY_EOL)break;
    }
    return (int64_t)i;
}

static int64_t tty_write(RyzLinuxProcess *p,uint64_t fd,const unsigned char *buf,size_t n)
{
    int64_t error;
    if(p->fds[fd].mode==0)return -L_EBADF;
    if(tty_word(p->world->terminal->settings+12)&TTY_TOSTOP){
        error=tty_background(p,22);if(error)return error;
    }
    return tty_emit(p,p->fds[fd].description==3?2:1,buf,n,&p->output_bytes);
}

static unsigned int tty_poll(RyzLinuxProcess *p,uint64_t fd,unsigned int events)
{
    RyzTerminal *t=p->world->terminal;
    unsigned int ready=p->fds[fd].mode?4:0;
    if((events&1) && p->fds[fd].mode!=1){
        if(t->ready || t->end)ready|=1;
        else t->waiting=1;
    }
    return (ready&events)|(t->end?16:0);
}

static int64_t tty_ioctl(RyzLinuxProcess *p,const RyzLinuxRegs *r)
{
    RyzTerminal *t=p->world->terminal;
    unsigned char *arg;
    unsigned int n=4,group,local;
    int getter=0;
    int64_t error;
    switch(r->rsi){
    case 0x5401:getter=1;n=36;break; /* TCGETS */
    case 0x5402:case 0x5403:case 0x5404:n=36;break;
    case 0x540f:case 0x5429:getter=1;break; /* TIOCGPGRP, TIOCGSID */
    case 0x5410:break;
    case 0x5413:getter=1;n=8;break;
    case 0x5414:n=8;break;
    default:return -25;
    }
    if((r->rsi==0x540f || r->rsi==0x5410 || r->rsi==0x5429) && p->session_pid!=t->session)return -25;
    if(!buffer(p,r->rdx,n,getter,&arg))return -L_EFAULT;
    if(!getter && r->rsi!=0x5414){
        error=tty_background(p,22);if(error)return error;
    }
    switch(r->rsi){
    case 0x5401:memcpy(arg,t->settings,n);break;
    case 0x5402:case 0x5403:case 0x5404:
        local=tty_word(arg+12);
        if(arg[16] || (!(local&TTY_CANON) && (arg[22] || arg[23]>1)))return -95;
        if(r->rsi==0x5404)tty_flush(t);
        if(!(local&TTY_CANON))t->ready=t->used;
        memcpy(t->settings,arg,n);break;
    case 0x540f:encode(arg,t->foreground,n);break;
    case 0x5410:
        group=tty_word(arg);
        if((int32_t)group<0)return -L_EINVAL;
        if(!t->group(t->jobs,group,0))return -3;
        t->foreground=group;break;
    case 0x5429:encode(arg,t->session,n);break;
    case 0x5413:memcpy(arg,t->size,n);break;
    case 0x5414:tty_resize(t,arg);break;
    }
    return 0;
}
#endif
