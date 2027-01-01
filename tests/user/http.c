#include "lib.h"
#include "http.h"
#include "left.h"

/*
 * http [-n N] [-m N] [-w N] BASE LINK...
 *     Ask for all of these addresses at once, in one loop that reads up to N
 *     bytes at a time, and show what each gives. The key 1 closes the first of
 *     them, whatever it is doing then, and so on. With -m, only N KB of memory
 *     are left for them. With -w, nobody calls the first one any more once it
 *     has been busy N times, until all others are done. At the end, show if
 *     something is left of them all.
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
    int size = sizeof(buf), count = 0, open = 0, room = -1, waits = -1;

    args = next_word(args, word, sizeof(word));
    if (strcmp(word, "-") == 0)
        return join_lines();
    while (*word == '-') {
        char option = word[1];
        args = next_word(args, word, sizeof(word));
        *(option == 'n' ? &size : option == 'w' ? &waits : &room) =
            parse_count(word);
        args = next_word(args, word, sizeof(word));
    }
    memcpy(base, word, sizeof(base));
    char *before = top();
    int fd = lowest();
    void *taken = room < 0 ? 0 : take_all(room * 1024 + 1);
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
            if (!all[i] || (i == 0 && waits == 0 && open > 1))
                continue;
            int n = http_read(all[i], buf, size);
            if (n == HTTP_LATER) {
                waits -= i == 0 && waits > 0 && http_wants(all[i]) == HTTP_BUSY;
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
    give_back(taken);
    printf("left over: %d files, %d bytes\n", lowest() - fd,
           (int)(top() - before));
    return 0;
}
