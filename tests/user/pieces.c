#include "lib.h"
#include "screen.h"

/*
 * Files in pieces, with a pause in the middle: until there is a file WHEN.
 *
 * pieces read FILE WHEN: opens it, and reads it after the pause.
 * pieces write FILE BYTES WHEN: writes so much, and saves it after the pause.
 * pieces drop FILE BYTES WHEN: the same with discard.
 * pieces log FILE WHEN: adds a line, again and again, until there is WHEN.
 * pieces turns FILE WHEN: files of other sizes take turns in its place, until
 *     there is WHEN, or something else is there.
 * pieces gulp FILE BYTES: reads so much with one call.
 * pieces pour FILE BYTES: writes so much with one call.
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

static int take_turns(const char *name, const char *when)
{
    char other[ARGS_MAX + 4];
    for (int i = 0; i < 20; i++) {
        snprintf(other, sizeof(other), "%s%d", name, i);
        int fd = open(other, O_WRONLY);
        write(fd, part, i + 1);
        close(fd);
    }
    printf("%s changes\n", name);
    for (int i = 0; !exists(when); i = (i + 1) % 20) {
        snprintf(other, sizeof(other), "%s%d", name, i);
        if (rename(other, name) < 0)
            break;
        yield();
        rename(name, other);
    }
    return 0;
}

static int at_once(int writes, const char *name, int size)
{
    int fd = open(name, writes ? O_WRONLY : O_RDONLY);
    char *all = malloc((size_t)size);
    if (fd < 0 || !all)
        return 1;
    printf("%s is open\n", name);
    int n = writes ? write(fd, all, size) : read(fd, all, size);
    printf("%d bytes at once\n", n);
    return 0;
}

int main(const char *args)
{
    char what[ARGS_MAX], name[ARGS_MAX], bytes[ARGS_MAX] = "", when[ARGS_MAX];
    unsigned sum = 0, total = 0;
    int n;
    args = next_word(args, what, sizeof(what));
    args = next_word(args, name, sizeof(name));
    if (strchr("wdgp", *what))
        args = next_word(args, bytes, sizeof(bytes));
    next_word(args, when, sizeof(when));
    if (*what == 'l')
        return keep_a_log(name, when);
    if (*what == 't')
        return take_turns(name, when);
    if (*what == 'g' || *what == 'p')
        return at_once(*what == 'p', name, parse_count(bytes));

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
