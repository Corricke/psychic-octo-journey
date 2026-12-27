#include "lib.h"

/* cp SRC DST: copy a file. */

#define CHUNK 16384             /* how much memory to ask for at a time */
#define LIMIT (1024 * 1024)     /* the kernel saves no larger file */

int main(const char *args)
{
    char src[128], dst[128];    /* an argument string is never longer */
    const char *rest = next_word(args, src, sizeof(src));
    if (rest)
        rest = next_word(rest, dst, sizeof(dst));
    if (!rest || *rest || !*dst || *src == '-' || *dst == '-') {
        fdprintf(2, "usage: cp SRC DST\n");
        return 1;
    }

    int in = open(src, O_RDONLY);
    if (in < 0) {
        fdprintf(2, "cp: cannot read %s\n", src);
        return 1;
    }

    /*
     * Read everything before opening DST, which loses its old contents
     * even if nothing can be written. The data is all there is on the heap
     * (malloc is not used), so each sbrk continues it in place.
     */
    char *data = sbrk(0);
    unsigned size = 0, total = 0;
    int n;
    do {
        if (total == size) {
            if (sbrk(CHUNK) == (void *)-1) {
                fdprintf(2, "cp: out of memory\n");
                return 1;
            }
            size += CHUNK;
        }
        n = read(in, data + total, (int)(size - total));
        if (n > 0)
            total += (unsigned)n;
        if (total > LIMIT) {
            fdprintf(2, "cp: %s is too large to copy (over 1 MiB)\n", src);
            return 1;
        }
    } while (n > 0);
    close(in);                  /* frees the kernel's copy */

    int out = open(dst, O_WRONLY);
    if (out < 0) {
        fdprintf(2, "cp: cannot write %s\n", dst);
        return 1;
    }
    /* One call, which takes all or nothing: half a copy is worse than none,
     * and whatever has been written is saved in the end. */
    int failed = write(out, data, (int)total) != (int)total;
    if (failed)
        fdprintf(2, "cp: write error, %s is empty now\n", dst);
    if (close(out) < 0) {       /* only this writes to the disk */
        fdprintf(2, "cp: cannot save %s\n", dst);
        failed = 1;
    }
    if (failed)
        return 1;
    printf("%u bytes copied\n", total);
    return 0;
}
