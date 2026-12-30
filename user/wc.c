#include "lib.h"

/* wc [file]: count lines, words, and bytes. */

static char buf[4096];

int main(const char *args)
{
    char path[ARGS_MAX];
    const char *rest = next_word(args, path, sizeof(path));
    if (!rest || *rest || *path == '-') {
        fdprintf(2, "usage: wc [file]\n");
        return 1;
    }

    int fd = *path ? open(path, O_RDONLY) : 0;
    if (fd < 0)
        return 1;

    unsigned lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    int n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++) {
            char c = buf[i];
            bytes++;
            if (c == '\n')
                lines++;
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                words++;
            }
        }
    }

    if (n < 0)
        return 1;               /* the kernel has said why */
    printf("%u lines, %u words, %u bytes\n", lines, words, bytes);
    return close(1) < 0;        /* the kernel has said why */
}
