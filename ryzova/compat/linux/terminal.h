/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_LINUX_TERMINAL_H
#define RYZ_LINUX_TERMINAL_H

/* Caller end of a single, private terminal. Only wait=1 may block.
 * One event per call. BYTE uses a, SIZE uses a=rows and b=columns.
 * NONE means no event yet, END closes input. Negative results fail the job.
 * The existing bounded output sink is the other half of the caller end. */
enum { RYZ_TERM_NONE, RYZ_TERM_BYTE, RYZ_TERM_SIZE, RYZ_TERM_END };
typedef struct RyzTerminalPort {
    int (*next)(void *context,int wait,unsigned int *a,unsigned int *b);
    void *context;
    unsigned int rows,columns;
} RyzTerminalPort;

#define RYZ_TERM_QUEUE 4096U
#define RYZ_TERM_EVENTS 65536U
typedef struct RyzTerminal {
    const RyzTerminalPort *port;
    void *jobs;
    /* Signal zero checks for a live group in the controlling session. */
    int (*group)(void *,uint32_t,unsigned int);
    uint32_t session,foreground;
    unsigned char settings[36],size[8];
    uint16_t queue[RYZ_TERM_QUEUE]; /* 256 marks a canonical EOF. */
    unsigned int head,used,ready,events;
    int end,waiting,signalled;
} RyzTerminal;
#endif
