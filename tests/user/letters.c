#include "lib.h"

/* Prints two letters with a width, and then the characters that can be typed
 * as ranges, and those that have another case with the other one. */

int main(const char *args)
{
    (void)args;
    printf("width [%4s]\n", "\xC3\xA4\xE2\x82\xAC");    /* two characters */
    unsigned first = 0;
    char big[5], small[5];
    /* The tables end before 0x10000. After that a few are enough: a slow
     * computer would take long for a million. */
    for (unsigned c = 0; c <= 0x110000; c += c < 0x10000 ? 1 : 0x100) {
        if (utf8_plain(c) && !first)
            first = c;
        if (!utf8_plain(c) && first) {
            printf("range %x %x\n", first, c - 1);
            first = 0;
        }
        unsigned s = utf8_small(c), b = utf8_capital(c);
        if (s != c)
            printf("small %x %x\n", c, s);
        if (b != c)
            printf("capital %x %x\n", c, b);
        /* What the kernel and the programs rely on. */
        if (utf8_put(c, big) != utf8_put(s, small) ||
            utf8_small(s) != s || (b != c && utf8_small(b) != utf8_small(c)))
            printf("bad %x\n", c);
        unsigned got = 0;
        big[utf8_put(c, big)] = '\0';
        int len = utf8_get(big, 4, &got);
        if (c < 0x110000 && (c < 0xD800 || c >= 0xE000) ? got != c : len)
            printf("bad %x\n", c);
    }
    return 0;
}
