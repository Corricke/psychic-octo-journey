#include "lib.h"

/*
 * Doubles to decimal text and back.
 *
 * A double is a whole number times a power of two. Written in decimal that
 * is exact, in at most 767 digits. So the conversions work on the digits:
 * they are multiplied and divided by powers of two as on paper, and rounded
 * once, at the end. The result is always the nearest there is.
 *
 * The number to read may have more digits. The middle between two doubles
 * has at most 768, so of the others it only matters whether there are any.
 */

#define DIGITS 800
#define STEP   28               /* most powers of two at a time */

struct decimal {                /* 0.d[0]d[1]d[2]... times 10^point */
    int n, point;
    int more;                   /* it had other digits, not all zero */
    unsigned char d[DIGITS];
};

union bits {                    /* sign, 11 bits exponent, 52 of fraction */
    double v;
    unsigned long long all;
    unsigned half[2];
};

/* Digit i, from the left. There are zeros on both sides of the number. */
static int digit(const struct decimal *a, int i)
{
    return i >= 0 && i < a->n ? a->d[i] : 0;
}

/* a = a * 2^k + add, for k up to STEP. To add anything but 0, a has to be a
 * whole number with its last digit in front of the point. */
static void multiply(struct decimal *a, int k, unsigned add)
{
    const int more = 9;         /* 2^STEP has that many digits */
    unsigned carry = add;
    int zeros = 0;

    for (int i = a->n + more - 1; i >= 0; i--) {
        carry += (unsigned)digit(a, i - more) << k;
        if (i < DIGITS)
            a->d[i] = (unsigned char)(carry % 10);
        else if (carry % 10)
            a->more = 1;
        carry /= 10;
    }
    a->n = a->n + more < DIGITS ? a->n + more : DIGITS;
    while (zeros < a->n && !a->d[zeros])
        zeros++;
    a->n -= zeros;
    a->point += more - zeros;
    memmove(a->d, a->d + zeros, a->n);
}

/* a = a / 2^k, for k up to STEP. */
static void divide(struct decimal *a, int k)
{
    unsigned rest = 0;
    int n = 0;

    for (int i = 0; i < a->n || rest; i++) {
        rest = rest * 10 + (unsigned)digit(a, i);
        unsigned d = rest >> k;
        rest &= (1u << k) - 1;
        if (!n && !d)
            a->point--;
        else if (n < DIGITS)
            a->d[n++] = (unsigned char)d;
        else if (d)
            a->more = 1;
    }
    a->n = n;
}

/* a = a * 2^k, for any k. */
static void scale(struct decimal *a, int k)
{
    while (k) {
        int step = k > STEP ? STEP : k < -STEP ? -STEP : k;
        if (step > 0)
            multiply(a, step, 0);
        else
            divide(a, -step);
        k -= step;
    }
}

/* Keep the first n digits. If a is exactly in the middle between two
 * results, take the even one. */
static void round_to(struct decimal *a, int n)
{
    if (n >= a->n)
        return;
    if (n < 0) {
        a->n = 0;
        return;
    }
    int more = a->more;
    for (int i = n + 1; i < a->n; i++)
        more |= a->d[i];
    int up = a->d[n] + (more || digit(a, n - 1) % 2) > 5;

    while (up && n && a->d[n - 1] == 9)
        n--;
    a->n = n;
    if (up && n) {
        a->d[n - 1]++;
    } else if (up) {            /* nothing but nines */
        a->d[0] = 1;
        a->n = 1;
        a->point++;
    }
}

void double_text(char text[DOUBLE_TEXT], double v, char kind, int precision)
{
    union bits b = { v };
    int exponent = b.half[1] >> 20 & 0x7FF;
    unsigned high = b.half[1] & 0xFFFFF, low = b.half[0];
    char *out = text;

    if (exponent == 0x7FF && (high | low)) {
        memcpy(text, "nan", 4);
        return;
    }
    if (b.half[1] >> 31)
        *out++ = '-';
    if (exponent == 0x7FF) {
        memcpy(out, "inf", 4);
        return;
    }

    /* Very small numbers have no hidden bit. */
    if (exponent)
        high |= 0x100000;
    else
        exponent = 1;
    struct decimal a;
    a.n = a.point = a.more = 0;
    multiply(&a, 0, high);
    multiply(&a, 16, low >> 16);
    multiply(&a, 16, low & 0xFFFF);
    scale(&a, exponent - 1075);

    if (precision > 80)
        precision = 80;
    int decimals = precision, power = 0;
    if (kind == 'g') {
        if (!precision)
            precision = 1;
        round_to(&a, precision);
        while (a.n && !a.d[a.n - 1])
            a.n--;
        if (a.n && (a.point < -3 || a.point > precision)) {
            power = a.point - 1;
            a.point = 1;
        }
        decimals = a.n > a.point ? a.n - a.point : 0;
    } else {
        round_to(&a, a.point + decimals);
    }

    for (int i = a.point > 0 ? 0 : a.point - 1; i < a.point + decimals; i++) {
        if (i == a.point)
            *out++ = '.';
        *out++ = (char)('0' + digit(&a, i));
    }
    if (power) {
        *out++ = 'e';
        *out++ = power < 0 ? '-' : '+';
        power = power < 0 ? -power : power;
        if (power > 99)
            *out++ = (char)('0' + power / 100);
        *out++ = (char)('0' + power / 10 % 10);
        *out++ = (char)('0' + power % 10);
    }
    *out = '\0';
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

double strtod(const char *s, const char **end)
{
    const char *p = s;
    struct decimal a;
    union bits b = { 0 };
    int minus = 0, digits = 0, point = 0;

    if (end)
        *end = s;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '-' || *p == '+')
        minus = *p++ == '-';

    a.n = a.point = a.more = 0;
    for (; is_digit(*p) || (*p == '.' && !point); p++) {
        if (*p == '.') {
            point = 1;
            continue;
        }
        digits = 1;
        if (!point)
            a.point++;
        if (!a.n && *p == '0')
            a.point--;          /* zeros in front don't count */
        else if (a.n < DIGITS)
            a.d[a.n++] = (unsigned char)(*p - '0');
        else if (*p != '0')
            a.more = 1;
    }
    if (!digits)
        return 0;

    if (*p == 'e' || *p == 'E') {
        int power = 0, down = p[1] == '-';
        const char *q = p + 1 + (p[1] == '-' || p[1] == '+');
        /* Without a digit here, the e is not part of the number. */
        for (; is_digit(*q); p = ++q)
            if (power < 100000000)
                power = power * 10 + (*q - '0');
        a.point += down ? -power : power;
    }
    if (end)
        *end = p;

    if (a.n && a.point > 310) {
        b.half[1] = 0x7FF00000;         /* infinity */
    } else if (a.n && a.point > -330) {
        /*
         * Find e so that a * 2^e is the number and 0.5 <= a < 1. Three
         * powers of two are a bit less than one power of ten.
         */
        int e = 0;
        while (a.point || a.d[0] < 5) {
            int k = a.point ? -3 * a.point : 1;
            scale(&a, k);
            e -= k;
        }
        /* Then round it to a whole number of 53 bits, or less if the
         * exponent would be too low for a double. */
        int low = e - 53 < -1074 ? -1074 : e - 53;
        scale(&a, e - low);
        round_to(&a, a.point);
        for (int i = 0; i < a.point; i++)
            b.all = b.all * 10 + (unsigned)digit(&a, i);
        /* The hidden bit adds the 1 that is missing in the exponent. */
        if (low <= 971)
            b.half[1] += (unsigned)(low + 1074) << 20;
        else
            b.half[1] = 0x7FF00000, b.half[0] = 0;
    }
    if (minus)
        b.half[1] |= 0x80000000;
    return b.v;
}
