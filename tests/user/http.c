#include "lib.h"
#include "http.h"

/*
 * http [-n N] BASE LINK...
 *     Ask for all of these addresses at once, in one loop that reads up to N
 *     bytes at a time, and show what each gives. The key 1 closes the first of
 *     them, whatever it is doing then, and so on. At the end, show if something
 *     is left of them all.
 * http -
 *     Each line of the input is a base, or - for none, a space and a link: show
 *     the address, or why there is none.
 */

#define MANY 9

static struct http *all[MANY];
static unsigned bytes[MANY], sum[MANY];

static int join_lines(void)
{
    static char to[URL_MAX];
    struct reader r;
    char *line;
    reader_init(&r, 0);
    while ((line = read_line(&r))) {
        char *link = strchr(line, ' ');
        *link++ = '\0';
        const char *why = url_join(to, strcmp(line, "-") ? line : 0, link);
        printf("%s%s\n", to, why ? why : "");
        free(line);
    }
    return 0;
}

/* How much memory the program has, when nothing is in use. */
static char *top(void)
{
    free(malloc(100000));       /* so much is given back to the kernel */
    return sbrk(0);
}

/* The next thing that can be opened gets the lowest number that is free. */
static int lowest(void)
{
    int fd = open("/hello.txt", O_RDONLY);
    close(fd);
    return fd;
}

static void show(int i, int n)
{
    const struct http *h = all[i];
    const struct http_info *info = http_info(h);
    printf("%d: ", i + 1);
    if (info)
        printf("%s, %s, length %u%s, ", info->url, info->reason, info->length,
               info->packed ? ", packed" : "");
    if (info && *info->type)
        printf("%s, ", info->type);
    if (info)
        printf("%u bytes, sum %u, ", bytes[i], sum[i]);
    printf("%s%s\n", n ? http_error(h) : "end",
           n && http_trouble(h) == TLS_UNPROVEN ? " (unproven)" :
           n && http_trouble(h) == TLS_FOREIGN ? " (foreign)" : "");
}

int main(const char *args)
{
    static char url[URL_MAX], buf[4096], base[ARGS_MAX];
    char word[ARGS_MAX];
    int size = sizeof(buf), count = 0, open = 0;

    args = next_word(args, word, sizeof(word));
    if (strcmp(word, "-") == 0)
        return join_lines();
    if (strcmp(word, "-n") == 0) {
        args = next_word(args, word, sizeof(word));
        size = parse_count(word);
        args = next_word(args, word, sizeof(word));
    }
    memcpy(base, word, sizeof(base));
    char *before = top();
    int fd = lowest();
    for (; *args && count < MANY; count++) {
        args = next_word(args, word, sizeof(word));
        all[count] = http_open(url_join(url, base, word) ? word : url);
        open += all[count] != 0;
    }
    printf("%d open\n", open);

    conmode(2);                 /* each key at once */
    while (open) {
        unsigned want = 0;
        int busy = 0;
        for (int i = 0; i < count; i++) {
            if (!all[i])
                continue;
            int n = http_read(all[i], buf, size);
            if (n == HTTP_LATER) {
                want |= http_wants(all[i]);
                busy |= http_wants(all[i]) == HTTP_BUSY;
                continue;
            }
            busy = 1;
            if (n > 0) {
                for (int k = 0; k < n; k++)
                    sum[i] = (sum[i] * 31 + (unsigned char)buf[k]) & 0xFFFFFF;
                bytes[i] += (unsigned)n;
                continue;
            }
            show(i, n);
            http_close(all[i]);
            all[i] = 0;
            open--;
        }
        if (!busy && net_wait(want, 10) < 0)
            printf("net_wait: it doesn't know these\n");
        if (waitkey(0) > 0) {
            int i = getc() - '1';
            if (i >= 0 && i < count && all[i]) {
                http_close(all[i]);
                all[i] = 0;
                open--;
                printf("%d: closed\n", i + 1);
            }
        }
    }
    conmode(0);
    printf("left over: %d files, %d bytes\n", lowest() - fd,
           (int)(top() - before));
    return 0;
}
