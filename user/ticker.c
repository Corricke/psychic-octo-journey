#include "syscall.h"

/* Prints a tick mark every half second, five times. Run it in the
 * background (`ticker &`) to watch it interleave with the shell. */

int main(const char *args)
{
    (void)args;
    for (int i = 0; i < 5; i++) {
        sleep(50);
        puts("[tick]");
    }
    puts("\nticker done\n");
    return 0;
}
