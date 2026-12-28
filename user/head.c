#include "lib.h"

/* head [-n N] [FILE]: print the first N lines. */

static char buf[4096];

static int usage(void)
{
    fdprintf(2, "usage: head [-n N] [FILE]   (N lines, normally 10)\n");
    return 1;
}

/* A number of lines, or -1. Digits that would overflow are ignored: what
 * is left is still more lines than fit on the disk. */
static int parse_count(const char *s)
{
    int n = 0;
    if (!*s)
        return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        if (n < 100000000)
            n = n * 10 + (*s - '0');
    }
    return n;
}

int main(const char *args)
{
    char word[ARGS_MAX], path[ARGS_MAX] = "";
    int lines = 10;

    while (*args) {
        args = next_word(args, word, sizeof(word));
        if (args && strcmp(word, "-n") == 0) {
            args = next_word(args, word, sizeof(word));
            lines = parse_count(word);
        } else if (*word == '-' || *path) {
            return usage();
        } else {
            memcpy(path, word, sizeof(path));
        }
        if (!args || lines < 0)
            return usage();
    }

    int fd = *path ? open(path, O_RDONLY) : 0;
    if (fd < 0)
        return 1;

    /* Ask for more only while lines are missing: whoever writes to the
     * pipe may never stop on its own. */
    int n;
    while (lines && (n = read(fd, buf, sizeof(buf))) > 0) {
        int len = 0;
        while (len < n && lines)
            if (buf[len++] == '\n')
                lines--;
        if (write(1, buf, len) != len) {
            fdprintf(2, "head: write error\n");
            return 1;
        }
    }
    return close(1) < 0;        /* the kernel has said why */
}
