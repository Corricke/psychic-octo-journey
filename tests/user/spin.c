#include "syscall.h"

/* Never ends and never makes another system call. */

int main(const char *args)
{
    (void)args;
    puts("spinning\n");
    for (;;)
        ;
}
