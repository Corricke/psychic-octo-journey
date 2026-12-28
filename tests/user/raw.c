#include "lib.h"

/* Asks for raw input, reads all of its standard input, then waits for a
 * key on the console and shows it. "raw N" ends after N ticks instead. */

int main(const char *args)
{
    char buf[256];

    unsigned n = 0;

    for (const char *s = args; *s; s++)
        n = n * 10 + (unsigned)(*s - '0');
    fdprintf(2, "raw: %d\n", conmode(1));
    while (read(0, buf, sizeof(buf)) > 0)
        ;
    if (n)
        sleep(n);
    else if (read(2, buf, 1) == 1)
        fdprintf(2, "key %x\n", (unsigned)buf[0]);
    return 0;
}
