#include "lib.h"

/* Shows each byte that is typed, in hexadecimal, until a q. Of what is pasted
 * it wants to know where it begins and ends. */

int main(const char *args)
{
    unsigned char c;

    (void)args;
    conmode(1);
    puts("\x1b[?2004hkeys:\n");
    while (read(0, &c, 1) == 1 && c != 'q')
        printf("%x ", c);
    puts("\x1b[?2004l\n");
    return 0;
}
