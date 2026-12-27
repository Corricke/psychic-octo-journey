#include "syscall.h"

/* Enters the kernel with registers it must not trust: null DS/ES and the
 * direction flag set, both through a syscall and through the timer.
 * (Real CPUs fault on a null DS; QEMU without KVM lets it pass, so there
 * this mostly checks that the program gets its own registers back.) */

int main(const char *args)
{
    (void)args;
    unsigned t;
    __asm__ volatile (
        "push %%ds\n"
        "push %%es\n"
        "xor %%ecx, %%ecx\n"
        "mov %%ecx, %%ds\n"
        "mov %%ecx, %%es\n"
        "std\n"
        "mov $5, %%eax\n"       /* SYS_TICKS */
        "int $0x80\n"
        "mov $30000000, %%ecx\n"
        "1: loop 1b\n"          /* long enough for timer interrupts */
        "cld\n"
        "pop %%es\n"
        "pop %%ds\n"
        : "=a"(t) : : "ecx", "ebx", "edx", "memory");
    (void)t;
    puts("hostile: kernel survived\n");
    return 0;
}
