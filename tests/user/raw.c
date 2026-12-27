#include "lib.h"

/* Asks for raw input, reads all of its standard input, then waits for a
 * key on the console and shows it. */

int main(const char *args)
{
    char buf[256];

    (void)args;
    fdprintf(2, "raw: %d\n", conmode(1));
    while (read(0, buf, sizeof(buf)) > 0)
        ;
    if (read(2, buf, 1) == 1)
        fdprintf(2, "key %x\n", (unsigned)buf[0]);
    return 0;
}
