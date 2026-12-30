#include "lib.h"
#include "screen.h"

/* hold N FILE [WHEN]: has a file open N times, or as often as it can, until it
 * is killed. If the file is large, the kernel keeps 64 KB of it in its memory
 * for each time. With WHEN it waits until there is a file of that name, and
 * makes a directory /held when it is done. */

int main(const char *args)
{
    char number[ARGS_MAX], name[ARGS_MAX], when[ARGS_MAX];
    int n, fd;
    args = next_word(args, number, sizeof(number));
    args = next_word(args, name, sizeof(name));
    next_word(args, when, sizeof(when));
    while (*when && (fd = open(when, O_TRY)) < 0)
        sleep(1);
    if (*when)
        close(fd);
    for (n = 0; n < parse_count(number); n++)
        if (open(name, O_RDONLY) < 0)
            break;
    printf("holds %d\n", n);
    if (*when)
        make_dir("/held");
    for (;;)
        sleep(1000);
}
