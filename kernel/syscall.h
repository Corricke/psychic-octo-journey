#ifndef SYSCALL_H
#define SYSCALL_H

#include "idt.h"

/* int 0x80, number in eax, args in ebx/ecx/edx, result in eax. */
#define SYS_EXIT    1
#define SYS_PUTC    2
#define SYS_GETC    3
#define SYS_PUTS    4
#define SYS_TICKS   5
#define SYS_YIELD   6
#define SYS_OPEN    7
#define SYS_CLOSE   8
#define SYS_READ    9
#define SYS_WRITE   10
#define SYS_GETARGS 11
#define SYS_SBRK    12
#define SYS_CONMODE 13
#define SYS_SLEEP   14
#define SYS_WAITKEY 15
#define SYS_TONE    16
#define SYS_NETUP   20          /* the network, see net.h */
#define SYS_NETINFO 21
#define SYS_PING    22
#define SYS_CONNECT 23
#define SYS_UDP     24
#define SYS_LISTEN  25
#define SYS_ACCEPT  26
#define SYS_POLL    27
#define SYS_RANDOM  28
#define SYS_LIST    29
#define SYS_TAKE    30          /* the screen as a picture, see screen.h */
#define SYS_SHOW    31
#define SYS_EVENT   32
#define SYS_POINTER 33
#define SYS_LOOK    34
#define SYS_TYPE    35
#define SYS_REMOVE  36
#define SYS_RENAME  37
#define SYS_MKDIR   38
#define SYS_MESSAGE 39
#define SYS_MACHINE 40          /* see machine.h */
#define SYS_POWER   41
#define SYS_SETTING 42
#define SYS_LAYOUT  43
#define SYS_DISCARD 44
#define SYS_REPORT  45          /* see fat.h */
#define SYS_UNSAVED 46

/* Failed calls return -1, but those for the network and for reading from it
 * return one of the numbers in net.h, and opening a file that isn't there
 * returns this: */
#define E_MISSING -2

int syscall_dispatch(struct regs *r);

#endif
