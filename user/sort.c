#include "lib.h"

/*
 * sort [-r] [-n] [file]: sort lines by their bytes, or with -n by the
 * whole number they start with. Lines that compare equal stay in order,
 * with -r too.
 */

#define CHUNK 16384             /* how much to grow the text at a time */

static int reverse, numeric;

static char out[4096];
static int out_len;

static void fail(const char *why)
{
    fdprintf(2, "sort: %s\n", why);
    exit(1);
}

static void flush(void)
{
    if (write(1, out, out_len) != out_len)
        fail("write error");
    out_len = 0;
}

static void put(const char *s, unsigned len)
{
    while (len) {
        unsigned part = sizeof(out) - (unsigned)out_len;
        if (part > len)
            part = len;
        memcpy(out + out_len, s, part);
        out_len += (int)part;
        s += part;
        len -= part;
        if (out_len == sizeof(out))
            flush();
    }
}

/* Read everything. The text is all there is on the heap (malloc is not
 * used), so each sbrk continues it in place. The result ends with a
 * newline, unless it is empty. If not all can be read, there is none. */
static char *read_all(int fd, unsigned *len)
{
    char *text = sbrk(0);
    unsigned size = 0;
    int n;

    *len = 0;
    do {
        if (*len == size) {
            if (sbrk(CHUNK) == (void *)-1)
                fail("out of memory, the input is too large");
            size += CHUNK;
        }
        n = read(fd, text + *len, (int)(size - *len));
        if (n < 0)
            exit(1);            /* the kernel has said why */
        if (n > 0)
            *len += (unsigned)n;
        else if (*len && text[*len - 1] != '\n')
            text[(*len)++] = '\n';      /* there is room, see above */
    } while (n > 0);
    return text;
}

/* The character of a line at p, or -1 at the end, be it LF or CR LF. */
static int char_at(const char *p)
{
    if (*p == '\n' || (*p == '\r' && p[1] == '\n'))
        return -1;
    return (unsigned char)*p;
}

static int by_text(const char *a, const char *b)
{
    while (char_at(a) == char_at(b) && char_at(a) >= 0) {
        a++;
        b++;
    }
    return char_at(a) - char_at(b);
}

/* A number as its digits, so that it can have any size. */
struct number {
    int sign;                   /* 0 for zero, and if there is no number */
    const char *digits;
    int len;
};

static struct number parse_number(const char *s)
{
    struct number v = { 1, 0, 0 };
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-') {
        v.sign = -1;
        s++;
    }
    while (*s == '0')
        s++;
    v.digits = s;
    while (*s >= '0' && *s <= '9')
        s++;
    v.len = (int)(s - v.digits);
    if (!v.len)
        v.sign = 0;
    return v;
}

static int by_number(const char *a, const char *b)
{
    struct number x = parse_number(a), y = parse_number(b);
    if (x.sign != y.sign)
        return x.sign - y.sign;
    int order = x.len != y.len ? x.len - y.len
                               : memcmp(x.digits, y.digits, (size_t)x.len);
    return x.sign < 0 ? -order : order;
}

static int compare(const char *a, const char *b)
{
    int order = numeric ? by_number(a, b) : by_text(a, b);
    return reverse ? -order : order;
}

/*
 * Merge sort from the bottom up: runs of 1, 2, 4... lines are merged back
 * and forth between the two arrays. It needs no recursion, so the small
 * stack doesn't matter. Returns the array that holds the result.
 */
static const char **sort(const char **from, const char **to, unsigned n)
{
    for (unsigned run = 1; run < n; run *= 2) {
        for (unsigned start = 0; start < n; start += 2 * run) {
            unsigned mid = start + run < n ? start + run : n;
            unsigned end = mid + run < n ? mid + run : n;
            unsigned a = start, b = mid;
            for (unsigned i = start; i < end; i++) {
                if (b == end || (a < mid && compare(from[a], from[b]) <= 0))
                    to[i] = from[a++];
                else
                    to[i] = from[b++];
            }
        }
        const char **t = from;
        from = to;
        to = t;
    }
    return from;
}

static int usage(void)
{
    fdprintf(2, "usage: sort [-r] [-n] [file]   "
                "(-r: backwards, -n: by number)\n");
    return 1;
}

int main(const char *args)
{
    char word[ARGS_MAX], path[ARGS_MAX] = "";

    while (*args) {
        args = next_word(args, word, sizeof(word));
        if (!args)
            return usage();
        if (*word != '-') {
            if (*path)
                return usage();
            memcpy(path, word, sizeof(path));
            continue;
        }
        const char *opt = word + 1;
        do {
            if (*opt == 'r')
                reverse = 1;
            else if (*opt == 'n')
                numeric = 1;
            else
                return usage();
        } while (*++opt);
    }

    int fd = *path ? open(path, O_RDONLY) : 0;
    if (fd < 0)
        return 1;

    unsigned len, n = 0;
    const char *text = read_all(fd, &len);
    for (unsigned i = 0; i < len; i++)
        n += text[i] == '\n';

    const char **lines = sbrk(2 * n * sizeof(*lines));
    if (lines == (void *)-1)
        fail("out of memory, too many lines");
    n = 0;
    for (unsigned i = 0; i < len; i++)
        if (i == 0 || text[i - 1] == '\n')
            lines[n++] = text + i;

    lines = sort(lines, lines + n, n);
    for (unsigned i = 0; i < n; i++) {
        const char *end = lines[i];
        while (*end++ != '\n')
            ;
        put(lines[i], (unsigned)(end - lines[i]));
    }
    flush();
    return close(1) < 0;        /* the kernel has said why */
}
