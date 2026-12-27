#include "lib.h"

/* Reads lines from the console, whatever its input is, and shows each one
 * in brackets. */

int main(const char *args)
{
    struct reader r;
    char *line;

    (void)args;
    reader_init(&r, 2);
    while ((line = read_line(&r))) {
        fdprintf(2, "[%s]\n", line);
        free(line);
    }
    return 0;
}
