#include "lib.h"

/* Stops in the middle of writing /keep.txt: by waiting to be killed (k)
 * or by crashing (f). */

int main(const char *args)
{
    int fd = open("/keep.txt", O_WRONLY);
    write(fd, "half", 4);
    puts("output so far\n");
    fdprintf(2, "half written\n");
    if (args[0] == 'f')
        *(volatile int *)0 = 0;
    for (;;)
        yield();
}
