#include "lib.h"

/* sleep <seconds>: do nothing for a while. Decimals are fine: 0.5 */

#define SECONDS_MAX 10000000u   /* so that the ticks can't overflow */

/* The number in ticks, rounded up; -1 if it isn't one. Without floating
 * point, which some old machines don't have. */
static int to_ticks(const char *s)
{
    unsigned n = 0, digits = 0, more = 0;
    for (; *s >= '0' && *s <= '9'; s++, digits++) {
        n = n * 10 + (unsigned)(*s - '0');
        if (n > SECONDS_MAX)
            return -1;
    }
    n *= 100;
    if (*s == '.') {
        unsigned unit = 10;
        for (s++; *s >= '0' && *s <= '9'; s++, digits++, unit /= 10) {
            n += unit * (unsigned)(*s - '0');
            more |= !unit && *s != '0';
        }
    }
    return *s || !digits ? -1 : (int)(n + more);
}

int main(const char *args)
{
    char word[32];
    const char *rest = next_word(args, word, sizeof(word));
    int n = rest && !*rest ? to_ticks(word) : -1;
    if (n < 0) {
        fdprintf(2, "usage: sleep <seconds>   (such as 2 or 0.5)\n");
        return 1;
    }
    /* The first tick may come at any moment, so it doesn't count. */
    if (n)
        sleep((unsigned)n + 1);
    return 0;
}
