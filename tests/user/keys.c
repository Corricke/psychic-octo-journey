#include "lib.h"

/* Shows each byte that is typed, in hexadecimal, until a q. Of what is pasted
 * it wants to know where it begins and ends. It doesn't read as long as there
 * is a file with the name that it is given. */

int main(const char *args)
{
    unsigned char c;
    int fd;

    conmode(1);
    puts("\x1b[?2004hkeys:\n");
    while (*args && (fd = open(args, O_TRY)) >= 0) {
        close(fd);
        sleep(1);
    }
    while (read(0, &c, 1) == 1 && c != 'q')
        printf("%x ", c);
    puts("\x1b[?2004l\n");
    return 0;
}
