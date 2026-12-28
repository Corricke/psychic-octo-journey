#include "lib.h"
#include "math.h"

/*
 * Answers questions about floating-point numbers, one in each input line,
 * so that the test can compare with Python. Numbers go in and out as the 16
 * hexadecimal digits of their bits.
 *
 *   %8.3f 3ff0000000000000                what printf makes of it
 *   strtod 1.5e3x                         the number, how much was used
 *   pow 4000000000000000 4008000000000000 the result of a math function
 *   others                                the other things printf can do
 */

union bits {
    double v;
    unsigned half[2];
};

static const struct {
    const char *name;
    double (*one)(double);
    double (*two)(double, double);
} functions[] = {
    { "sqrt", sqrt, 0 }, { "floor", floor, 0 }, { "ceil", ceil, 0 },
    { "exp", exp, 0 }, { "log", log, 0 }, { "log10", log10, 0 },
    { "log2", log2, 0 }, { "sin", sin, 0 }, { "cos", cos, 0 },
    { "tan", tan, 0 }, { "asin", asin, 0 }, { "acos", acos, 0 },
    { "atan", atan, 0 }, { "fmod", 0, fmod }, { "pow", 0, pow },
    { "atan2", 0, atan2 },
};

static double from_hex(const char *s)
{
    union bits b;
    for (int half = 1; half >= 0; half--) {
        b.half[half] = 0;
        for (int i = 0; i < 8 && *s; i++, s++)
            b.half[half] = b.half[half] << 4 |
                           (unsigned)(*s <= '9' ? *s - '0' : *s - 'a' + 10);
    }
    return b.v;
}

static void print_bits(double v)
{
    union bits b = { v };
    for (int half = 1; half >= 0; half--)
        for (int shift = 28; shift >= 0; shift -= 4)
            printf("%x", b.half[half] >> shift & 15);
}

int main(const char *args)
{
    static struct reader r;
    char *line, word[32], x[32], y[32];

    (void)args;
    reader_init(&r, 0);
    while ((line = read_line(&r))) {
        const char *rest = next_word(line, word, sizeof(word));
        if (*word == '%') {
            printf(word, from_hex(rest));
        } else if (strcmp(word, "strtod") == 0) {
            const char *start = strchr(line, ' ') + 1, *end;
            print_bits(strtod(start, &end));
            printf(" %d", (int)(end - start));
        } else if (strcmp(word, "others") == 0) {
            printf("%d,%5d,%2d,%u,%12u,%x,%9x,", -120, -120, -120,
                   4000000000u, 4000000000u, 0xBEEF, 0xBEEF);
            printf("%s,%5s,%2s,%c,%%,%d,%u", "abc", "abc", "abc", 'x',
                   -2147483647 - 1, 0);
        } else {
            rest = next_word(rest, x, sizeof(x));
            next_word(rest, y, sizeof(y));
            for (unsigned i = 0;
                 i < sizeof(functions) / sizeof(functions[0]); i++)
                if (strcmp(functions[i].name, word) == 0)
                    print_bits(functions[i].one
                               ? functions[i].one(from_hex(x))
                               : functions[i].two(from_hex(x), from_hex(y)));
        }
        printf("\n");
        free(line);
    }
    return 0;
}
