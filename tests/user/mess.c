#include "lib.h"
#include "screen.h"

/*
 * mess SEED TIMES: writes, adds to, copies, moves, removes and reads files at
 * random, as many of these as there are running all with the same few names.
 *
 * A file is made of records, each with its length and what its bytes were
 * made from in front. So anybody can see whether a file is complete, and the
 * same for a record that was added.
 */

struct head {
    char mark[4];
    unsigned size, seed;
};

static char part[20000], other[1000];
static unsigned state, bad;

static unsigned any(unsigned n)
{
    state = state * 1103515245 + 12345;
    return (state >> 16) % n;
}

static void make(char *to, unsigned n, unsigned *seed)
{
    while (n--) {
        *seed = *seed * 69069 + 1;
        *to++ = (char)(*seed >> 24);
    }
}

static const char *any_name(char name[20])
{
    snprintf(name, 20, "/mess/%u", any(9));
    return name;
}

/* Save a new record, or add it. */
static void put(const char *name, int mode)
{
    struct head h = { { 'M', 'E', 'S', 'S' }, any(4) ? any(30000)
                                                     : any(300000), any(9999) };
    unsigned seed = h.seed;
    int fd = open(name, mode);
    if (fd < 0)
        return;
    int ok = write(fd, &h, sizeof(h)) == sizeof(h);
    for (unsigned left = h.size, n; ok && left; left -= n) {
        n = any(sizeof(part)) + 1;
        if (n > left)
            n = left;
        make(part, n, &seed);
        ok = write(fd, part, (int)n) == (int)n;
    }
    if (any(10) == 0)
        discard(fd);
    else
        close(fd);
}

static void copy(const char *from, const char *to)
{
    int in = open(from, O_TRY), out, n;
    if (in < 0)
        return;
    if ((out = open(to, O_WRONLY)) >= 0) {
        while ((n = read(in, part, sizeof(part))) > 0 &&
               write(out, part, n) == n)
            ;
        if (n < 0)
            discard(out);
        else
            close(out);
    }
    close(in);
}

/* All of its records, to the last byte. */
static void look(const char *name)
{
    struct head h;
    int fd = open(name, O_TRY), n;
    if (fd < 0)
        return;
    while ((n = read(fd, &h, sizeof(h))) == sizeof(h) &&
           memcmp(h.mark, "MESS", 4) == 0) {
        for (unsigned left = h.size, size; left; left -= size) {
            size = left < sizeof(other) ? left : sizeof(other);
            make(other, size, &h.seed);
            n = read(fd, part, (int)size);
            if (n != (int)size || memcmp(part, other, size) != 0) {
                n = -2;
                break;
            }
        }
        if (n < 0)
            break;
    }
    if (n && n != -1) {         /* that is an error of the disk */
        bad++;
        printf("%s is wrong\n", name);
    }
    close(fd);
}

int main(const char *args)
{
    char word[ARGS_MAX], a[20], b[20];
    args = next_word(args, word, sizeof(word));
    state = (unsigned)parse_count(word);
    next_word(args, word, sizeof(word));
    for (int n = 0, times = parse_count(word); n < times; n++) {
        if (n == 9)
            printf("mess is busy\n");
        switch (any(8)) {
        case 0:
        case 1:
            put(any_name(a), O_WRONLY);
            break;
        case 2:
        case 3:
            put(any_name(a), O_APPEND);
            break;
        case 4:
            copy(any_name(a), any_name(b));
            break;
        case 5:
            remove(any_name(a));
            break;
        case 6:
            rename(any_name(a), any_name(b));
            break;
        case 7:
            look(any_name(a));
            break;
        }
    }
    printf("mess ends, %u bad\n", bad);
    return 0;
}
