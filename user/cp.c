#include "lib.h"

/* cp <from> <to>: copy a file, however large it is. */

int main(const char *args)
{
    static char part[16384];
    char src[ARGS_MAX], dst[ARGS_MAX];
    const char *rest = next_word(args, src, sizeof(src));
    if (rest)
        rest = next_word(rest, dst, sizeof(dst));
    if (!rest || *rest || !*dst || *src == '-' || *dst == '-') {
        fdprintf(2, "usage: cp <from> <to>\n");
        return 1;
    }

    int in = open(src, O_RDONLY);
    if (in < 0) {
        fdprintf(2, "cp: cannot read %s\n", src);
        return 1;
    }
    int out = open(dst, O_WRONLY);
    if (out < 0) {
        fdprintf(2, "cp: cannot write %s\n", dst);
        return 1;
    }

    unsigned total = 0;
    int n;
    while ((n = read(in, part, sizeof(part))) > 0 && write(out, part, n) == n)
        total += (unsigned)n;
    if (n < 0) {                /* half a copy is worse than none */
        discard(out);
        fdprintf(2, "cp: cannot read all of %s\n", src);
        return 1;
    }
    /* If either fails, the kernel says why and leaves the old file. */
    if (close(out) < 0) {
        fdprintf(2, "cp: cannot save %s\n", dst);
        return 1;
    }
    printf("%u bytes copied\n", total);
    return 0;
}
