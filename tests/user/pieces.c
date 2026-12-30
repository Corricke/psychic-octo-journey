#include "lib.h"

/*
 * Files in pieces, with a pause in the middle: until there is a file WHEN.
 *
 * pieces read FILE WHEN: opens it, and reads it after the pause.
 * pieces write FILE BYTES WHEN: writes so much, and saves it after the pause.
 * pieces drop FILE BYTES WHEN: the same with discard.
 * pieces log FILE WHEN: adds a line, again and again, until there is WHEN.
 */

static char part[10000];

/* Not a multiple of anything on the disk. */
#define PART 9999

static int exists(const char *name)
{
    int fd = open(name, O_TRY);
    if (fd >= 0)
        close(fd);
    return fd >= 0;
}

static void pause(const char *when)
{
    while (!exists(when))
        sleep(1);
}

static int keep_a_log(const char *name, const char *when)
{
    int lines = 0;
    for (; !exists(when); lines++) {
        int fd = open(name, O_APPEND);
        if (fd < 0 || write(fd, "one more line\n", 14) != 14 ||
            close(fd) < 0)
            return 1;
        if (!lines)
            printf("%s has a line\n", name);
    }
    printf("%s has %d lines\n", name, lines);
    return 0;
}

int main(const char *args)
{
    char what[ARGS_MAX], name[ARGS_MAX], bytes[ARGS_MAX] = "", when[ARGS_MAX];
    unsigned sum = 0, total = 0;
    int n;
    args = next_word(args, what, sizeof(what));
    args = next_word(args, name, sizeof(name));
    if (*what == 'w' || *what == 'd')
        args = next_word(args, bytes, sizeof(bytes));
    next_word(args, when, sizeof(when));
    if (*what == 'l')
        return keep_a_log(name, when);

    int fd = open(name, *what == 'r' ? O_RDONLY : O_WRONLY);
    if (fd < 0)
        return 1;
    if (*what == 'r') {
        printf("%s is open\n", name);
        pause(when);
        while ((n = read(fd, part, PART)) > 0)
            for (int i = 0; i < n; i++, total++)
                sum = sum * 31 + (unsigned char)part[i];
        printf("%s %s: %u bytes, sum %x\n", name,
               n < 0 ? "failed" : "is read", total, sum);
        return n < 0;
    }

    unsigned size = (unsigned)parse_count(bytes);
    for (int i = 0; i < PART; i++)
        part[i] = (char)('a' + i % 23);
    for (; total < size; total += (unsigned)n) {
        n = size - total < PART ? (int)(size - total) : PART;
        if (write(fd, part, n) != n)
            break;
    }
    printf("%s has %u bytes\n", name, total);
    pause(when);
    n = *what == 'd' ? discard(fd) : close(fd);
    printf("%s is closed: %d\n", name, n);
    return 0;
}
