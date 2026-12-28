#include "syscall.h"

/* Never ends and never makes another system call, except that it sleeps for
 * a tick again and again if it has an argument. */

int main(const char *args)
{
    puts("spinning\n");
    for (;;)
        if (*args)
            sleep(1);
}
