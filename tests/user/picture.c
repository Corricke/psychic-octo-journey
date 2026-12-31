#include "lib.h"
#include "screen.h"
#include "picture/picture.h"

/*
 * picture [-d|-t] FILE [WIDEST [W H]]
 *     Read a picture, as Web would show it in a page with so much room that
 *     wants it W x H dots large (0: it doesn't say). Tell its size, and a sum
 *     of all dots.
 *     -d: show them all, as # and .
 *     -t: how long did it take, and the longest call? By this computer's own
 *         clock: that is wrong if others get much of its time.
 * picture -m FILE N
 *     Change some of its bytes in N ways, and read all that.
 */

static double each;             /* so much passes in a tenth of a millisecond
                                 * of this: */
static unsigned long long now(void)
{
    unsigned low, high;
    __asm__ volatile ("rdtsc" : "=a"(low), "=d"(high));
    return (unsigned long long)high << 32 | low;
}

static void measure_time(void)
{
    unsigned start = ticks(), end;
    while ((end = ticks()) == start)
        ;
    unsigned long long from = now();
    while (ticks() - end < 20)
        ;
    each = (double)(now() - from) / 2000;
}

static char *read_file(const char *name, int *n)
{
    static char part[4096];
    char *all;
    int got, size = 0, fd = open(name, O_RDONLY);
    if (fd < 0)
        return 0;
    while ((got = read(fd, part, sizeof(part))) > 0)
        size += got;
    close(fd);
    all = malloc((size_t)size + 1);
    fd = open(name, O_RDONLY);
    while (all && (got = read(fd, all + *n, size - *n)) > 0)
        *n += got;
    close(fd);
    return all;
}

static unsigned free_memory(void)
{
    struct machine m;
    machine_info(&m);
    return m.memory_free;
}

static void show(const struct bitmap *b)
{
    for (int y = 0; y < b->h; y++) {
        const unsigned char *row = (const unsigned char *)
                                   (b->words + y * WORDS(b->w));
        for (int x = 0; x < b->w; x++)
            putc(row[x / 8] & 0x80 >> x % 8 ? '#' : '.');
        putc('\n');
    }
}

static unsigned sum_of(const struct bitmap *b)
{
    const unsigned char *bytes = (const unsigned char *)b->words;
    unsigned sum = 0;
    for (int i = 0; i < b->h * WORDS(b->w) * 4; i++)
        sum = sum * 31 + bytes[i];
    return sum & 0xFFFFFF;
}

/* The time that something takes, if that matters. */
static unsigned long long all, longest;
static int calls, long_ones;
#define TIMED(what) do { \
        unsigned long long took = now(); \
        what; \
        took = now() - took; \
        all += took; \
        longest = took > longest ? took : longest; \
        long_ones += each && (double)took > 20 * each; \
        calls++; \
    } while (0)

/* Read it, and say how that went. The dots are the caller's: no words if it has
 * failed. */
static struct bitmap work(const char *bytes, int n, int w, int h, int quiet)
{
    struct bitmap dots = { 0, 0, 0 };
    unsigned taken;
    enum picture_state state;
    struct picture_reader *r;
    all = longest = 0;
    calls = long_ones = 0;
    TIMED(r = picture_begin(bytes, n, w, h));
    if (!r) {
        printf("no memory\n");
        return dots;
    }
    do
        TIMED(state = picture_work(r));
    while (state == PICTURE_BUSY);
    taken = picture_memory(r);

    if (state == PICTURE_DONE)
        picture_take(r, &dots);
    if (state == PICTURE_DONE && !quiet)
        printf("%d x %d, sum %x", dots.w, dots.h, sum_of(&dots));
    if (picture_problem(r) && !quiet)
        printf("%s%s", state == PICTURE_DONE ? ", but it " : "it ",
               picture_problem(r));
    TIMED(picture_end(r));
    if (!quiet)
        printf("\n");
    if (each)
        printf("%.1f ms in %d calls, the longest %.1f ms, %d above 2 ms; "
               "%u bytes\n", (double)all / each / 10, calls,
               (double)longest / each / 10, long_ones, taken);
    return dots;
}

static void mess(const char *bytes, int n, int times)
{
    char *copy = malloc((size_t)n);
    unsigned seed = 1;
    int shown = 0;
    for (int i = 0; i < times && copy; i++) {
        int w, h;
        memcpy(copy, bytes, (size_t)n);
        for (int k = i % 7; k >= 0; k--) {
            seed = seed * 1103515245 + 12345;
            int at = (int)((seed >> 8) % (unsigned)n);
            copy[k % 2 ? at : at % min(n, 200)] = (char)(seed >> 3);
        }
        if (picture_size(copy, n, &w, &h) <= 0)
            continue;
        picture_fit(&w, &h, 0, 0, 100);
        struct bitmap dots = work(copy, n, w, min(h, 200), 1);
        shown += dots.words != 0;
        free(dots.words);
    }
    free(copy);
    printf("%d are shown\n", shown);
}

int main(const char *args)
{
    static const char *const kinds[] = { "nothing", "GIF", "PNG", "JPEG",
                                         "BMP" };
    char word[ARGS_MAX], name[ARGS_MAX], how = ' ';
    int n = 0, w = 0, h = 0, wants[3] = { 480, 0, 0 };
    args = next_word(args, name, sizeof(name));
    if (*name == '-') {
        how = name[1];
        args = next_word(args, name, sizeof(name));
    }
    for (int i = 0; i < 3 && *args; i++) {
        args = next_word(args, word, sizeof(word));
        wants[i] = parse_count(word);
    }

    unsigned memory = free_memory();
    char *bytes = read_file(name, &n);
    if (!bytes)
        return 1;
    if (how == 'm') {
        mess(bytes, n, wants[0]);
    } else {
        int known = picture_size(bytes, n, &w, &h);
        printf("%s, ", kinds[picture_kind(bytes, n)]);
        if (known <= 0) {
            printf("size %d\n", known);
            return 0;
        }
        printf("%d x %d: ", w, h);
        picture_fit(&w, &h, wants[1], wants[2], wants[0]);

        /* QEMU takes a moment for code that is new to it, so only the second
         * time counts. */
        if (how == 't') {
            measure_time();
            free(work(bytes, n, w, h, 0).words);
        }
        struct bitmap dots = work(bytes, n, w, h, 0);
        if (how == 'd')
            show(&dots);
        free(dots.words);
    }
    free(bytes);
    if (free_memory() + 64 < memory)
        printf("%u KB didn't come back\n", memory - free_memory());
    return 0;
}
