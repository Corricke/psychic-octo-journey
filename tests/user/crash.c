#include "syscall.h"

/* Dies in the way named by its argument. */

int main(const char *args)
{
    switch (args[0]) {
    case 'n': *(volatile int *)0 = 1; break;            /* null write */
    case 'k': *(volatile int *)0x10000 = 1; break;      /* kernel write */
    case 'c': __asm__ volatile ("cli"); break;          /* privileged */
    case 'd': __asm__ volatile ("div %0" : : "r"(0) : "eax", "edx"); break;
    case 'u': __asm__ volatile ("ud2"); break;          /* bad opcode */
    case 'p':                                           /* port I/O */
        __asm__ volatile ("inb %%dx, %%al" : : "d"(0x1F7) : "eax");
        break;
    case 'f': __asm__ volatile ("fldz"); break;         /* no FPU */
    case 'g':                                           /* full-screen, */
        conmode(1);
        open("unsaved", O_WRONLY);
        puts("\x1b[?1049h\x1b[?25l\x1b[1;31;47mGAME");
        if (args[1])                                    /* or by a key */
            sleep(FOREVER);
        *(volatile int *)0 = 1;
        break;
    case 'w':                                           /* after some words */
        puts("some words\n");
        *(volatile int *)0 = 1;
        break;
    case 's':                                           /* stack overflow */
        for (volatile char *p = (char *)&args; ; p -= 512)
            *p = 1;
    }
    puts("crash: still alive\n");
    return 0;
}
