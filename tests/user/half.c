#include "lib.h"

/* Stops in the middle of writing /keep.txt: by waiting to be killed (k)
 * or by crashing (f). A digit after that: which descriptor the file takes. */

int main(const char *args)
{
    if (args[0] && args[1])
        close(args[1] - '0');
    int fd = open("/keep.txt", O_WRONLY);
    write(fd, "half", 4);
    puts("output so far\n");
    fdprintf(2, "half written\n");
    if (args[0] == 'f')
        *(volatile int *)0 = 0;
    for (;;)
        yield();
}
