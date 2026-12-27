#include "syscall.h"

/* Rewrites one file over and over, to collide with whatever the shell is
 * doing to the disk and the kernel heap. */

static char buf[8192];

int main(const char *args)
{
    (void)args;
    for (unsigned i = 0; i < sizeof(buf); i++)
        buf[i] = 'S';

    int bad = 0;
    for (int k = 0; k < 150; k++) {
        int fd = open("/storm.txt", O_WRONLY);
        if (fd < 0 || write(fd, buf, sizeof(buf)) != sizeof(buf) ||
            close(fd) < 0)
            bad++;
    }
    puts(bad ? "storm: FAILED\n" : "storm: finished\n");
    return bad;
}
