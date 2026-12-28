#include "lib.h"

/* Asks for raw input, reads all of its standard input, then waits for a
 * key on the console and shows it. With an argument it puts an end to the
 * raw input before that. */

int main(const char *args)
{
    char buf[256];

    fdprintf(2, "raw: %d\n", conmode(1));
    while (read(0, buf, sizeof(buf)) > 0)
        ;
    if (*args)
        fdprintf(2, "no longer: %d\n", conmode(0));
    if (read(2, buf, 1) == 1)
        fdprintf(2, "key %x\n", (unsigned)buf[0]);
    return 0;
}
