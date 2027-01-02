#include "math.h"

/*
 * The x87 registers hold 64 bits of a number, a double only 53. All steps
 * in between use long double, which is the size of the registers, so that
 * their errors are far too small to matter in the result.
 */

/* ---- x87 instructions -------------------------------------------------- */

#define PRECISION     0x0300    /* bits of the FPU's control word */
#define PRECISION_53  0x0200
#define ROUNDING      0x0C00
#define ROUNDING_DOWN 0x0400
#define ROUNDING_UP   0x0800

static unsigned short get_control(void)
{
    unsigned short word;
    __asm__ volatile ("fnstcw %0" : "=m"(word));
    return word;
}

static void set_control(unsigned short word)
{
    __asm__ volatile ("fldcw %0" : : "m"(word));
}

/* The next whole number, in the given direction. */
static double whole(double x, unsigned direction)
{
    unsigned short old = get_control();
    long double r;
    set_control((unsigned short)((old & ~ROUNDING) | direction));
    __asm__ volatile ("frndint" : "=t"(r) : "0"((long double)x));
    set_control(old);
    return (double)r;
}

static long double nearest(long double x)
{
    long double r;
    __asm__ ("frndint" : "=t"(r) : "0"(x));
    return r;
}

static long double root(long double x)
{
    long double r;
    __asm__ ("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

/* y * (logarithm of x to the base 2) */
static long double y_log2(long double y, long double x)
{
    long double r;
    __asm__ ("fyl2x" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

/* 2^x * 2^n, for x between -1 and 1 and a whole number n. */
static long double power_of_2(long double x, long double n)
{
    long double r;
    __asm__ ("f2xm1" : "=t"(r) : "0"(x));
    __asm__ ("fscale" : "=t"(r) : "0"(r + 1), "u"(n));
    return r;
}

/* The angle of the point (x, y). */
static long double angle(long double y, long double x)
{
    long double r;
    __asm__ ("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

/* ---- roots and whole numbers ------------------------------------------- */

double sqrt(double x)
{
    /* Rounding first to 64 bits and then to 53 can go wrong, so let the
     * FPU round to 53 bits right away. */
    unsigned short old = get_control();
    long double r;
    set_control((unsigned short)((old & ~PRECISION) | PRECISION_53));
    __asm__ volatile ("fsqrt" : "=t"(r) : "0"((long double)x));
    set_control(old);
    return (double)r;
}

double floor(double x)
{
    return whole(x, ROUNDING_DOWN);
}

double ceil(double x)
{
    return whole(x, ROUNDING_UP);
}

double fmod(double x, double y)
{
    long double r = x;
    unsigned short status;
    do                          /* each round takes up to 63 bits off x */
        __asm__ ("fprem\n\tfnstsw %1"
                 : "+t"(r), "=a"(status) : "u"((long double)y));
    while (status & 0x0400);
    return (double)r;
}

double round_to(double v, int digits)
{
    long double unit = 1, scaled;
    if (digits > 15 || digits < -300)
        return digits > 0 ? v : 0;
    for (int i = digits < 0 ? -digits : digits; i; i--)
        unit *= 10;
    scaled = digits < 0 ? fabs(v) / unit : fabs(v) * unit;
    if (scaled >= 1e15)
        return v;
    scaled = floor((double)(scaled + 0.5L + scaled * 1e-15L));
    scaled = digits < 0 ? scaled * unit : scaled / unit;
    return (double)(v < 0 ? -scaled : scaled);
}

/* ---- powers and logarithms --------------------------------------------- */

#define LOG2_E   1.44269504088896340735992L
#define LN_2     0.693147180559945309417232L
#define LOG10_2  0.301029995663981195213739L
/* LN_2 in two parts. The first has few digits, so that its product with an
 * exponent is exact. */
#define LN_2_BIG  0x1.62E42FEEp-1L
#define LN_2_TINY 1.90821492927058781614427e-10L

double exp(double x)
{
    if (x > 710)
        return INFINITY;
    if (x < -746)
        return 0;
    /* x * LOG2_E can be 1024 and more, which costs ten bits of what comes
     * after the point. So split off the power of two before. */
    long double n = nearest(x * LOG2_E);
    long double rest = x - n * LN_2_BIG - n * LN_2_TINY;
    return (double)power_of_2(rest * LOG2_E, n);
}

double pow(double x, double y)
{
    if (y == 0 || x == 1)
        return 1;

    int odd = fabs(fmod(y, 2)) == 1;
    if (x < 0 && !isinf(x) && floor(y) != y)
        return NAN;

    long double r, power = fabs(x) == 1 ? 0 : y_log2(y, fabs(x));
    if (power > 1100) {
        r = INFINITY;
    } else if (power < -1100) {
        r = 0;
    } else {
        long double n = nearest(power);
        r = power_of_2(power - n, n);
    }
    /* 1 / x tells -0 from 0. */
    return (double)(odd && (x < 0 || (x == 0 && 1 / x < 0)) ? -r : r);
}

double log(double x)
{
    return (double)y_log2(LN_2, x);
}

double log10(double x)
{
    return (double)y_log2(LOG10_2, x);
}

double log2(double x)
{
    return (double)y_log2(1, x);
}

/* ---- angles ------------------------------------------------------------ */

#define PI_2 1.57079632679489661923132L

/* 2/pi in binary: what comes after the point, 32 bits in each word. That is
 * enough for the largest double. */
static const unsigned two_over_pi[38] = {
    0xA2F9836E, 0x4E441529, 0xFC2757D1, 0xF534DDC0, 0xDB629599, 0x3C439041,
    0xFE5163AB, 0xDEBBC561, 0xB7246E3A, 0x424DD2E0, 0x06492EEA, 0x09D1921C,
    0xFE1DEB1C, 0xB129A73E, 0xE88235F5, 0x2EBB4484, 0xE99C7026, 0xB45F7E41,
    0x3991D639, 0x835339F4, 0x9C845F8B, 0xBDF9283B, 0x1FF897FF, 0xDE05980F,
    0xEF2F118B, 0x5A0A6D1F, 0x6D367ECF, 0x27CB09B7, 0x4F463F66, 0x9E5FEA2D,
    0x7527BAC7, 0xEBE5F17B, 0x3D0739F7, 0x8A5292EA, 0x6BFB5FB1, 0x1F8D5D08,
    0x56033046, 0xFC7B6BAB,
};

/*
 * Find n and r so that x = n * pi/2 + r, with r between -pi/4 and pi/4.
 * Returns the last two bits of n: the others stand for full circles.
 *
 * The FPU does this with 66 bits of pi. That is not enough when x is large
 * or close to a multiple of pi. So multiply x by 2/pi in whole numbers, and
 * leave out only what adds full circles or is far too small.
 */
static int quarter_turns(double x, long double *r)
{
    union {
        double v;
        unsigned half[2];
    } b = { x };
    int exponent = b.half[1] >> 20 & 0x7FF, n;

    *r = x;
    if (fabs(x) <= PI_2 / 2)
        return 0;
    if (exponent == 0x7FF) {
        *r = NAN;
        return 0;
    }

    /* |x| = m * 2^(32 * words), where m is a whole number of three words */
    int words = (exponent - 1075 + 64) / 32 - 2;
    int shift = (exponent - 1075 + 64) % 32;
    unsigned long long low = (unsigned long long)b.half[0] << shift;
    unsigned long long high =
        ((unsigned long long)(b.half[1] & 0xFFFFF) + 0x100000) << shift;
    high += low >> 32;
    unsigned m[3] = { (unsigned)low, (unsigned)high, (unsigned)(high >> 32) };

    /* The product: a whole number in p[0], and what comes after the point.
     * Long multiplication, column by column from the right. */
    unsigned p[7];
    unsigned long long carry = 0;
    for (int k = 6; k >= 0; k--) {
        unsigned long long sum = carry;
        carry = 0;
        for (int i = 0; i < 3; i++) {
            int j = words + i + k - 1;
            if (j < 0)
                continue;
            unsigned long long one = (unsigned long long)m[i] * two_over_pi[j];
            sum += (unsigned)one;
            carry += one >> 32;
        }
        p[k] = (unsigned)sum;
        carry += sum >> 32;
    }

    /* Round to the nearest whole number: the rest may become negative. */
    n = (int)(p[0] & 3);
    int minus = p[1] >> 31;
    if (minus) {
        n++;
        carry = 1;
        for (int k = 6; k > 0; k--) {
            carry += ~p[k];
            p[k] = (unsigned)carry;
            carry >>= 32;
        }
    }
    long double rest = 0;
    for (int k = 6; k > 0; k--)
        rest = (rest + p[k]) / 4294967296.0L;
    rest *= PI_2;

    if (x < 0) {
        minus = !minus;
        n = -n;
    }
    *r = minus ? -rest : rest;
    return n & 3;
}

/*
 * The sine of r + n * pi/2, for r from quarter_turns, with the well-known
 * series r - r^3/3! + r^5/5! - ... or 1 - r^2/2! + r^4/4! - ... After eleven
 * terms the rest is too small to matter. (fsin would do on a real FPU, but
 * QEMU computes it with fewer digits.)
 */
static long double sine(long double r, int n)
{
    int k = n & 1 ? 0 : 1;
    long double term = k ? r : 1, sum = term;
    for (int i = 0; i < 10; i++) {
        k += 2;
        term *= -r * r / (k * (k - 1));
        sum += term;
    }
    return n & 2 ? -sum : sum;
}

double sin(double x)
{
    long double r;
    int n = quarter_turns(x, &r);
    return x == 0 ? x : (double)sine(r, n);     /* keep the sign of -0 */
}

double cos(double x)
{
    long double r;
    int n = quarter_turns(x, &r);
    return (double)sine(r, n + 1);
}

double tan(double x)
{
    long double r;
    int n = quarter_turns(x, &r);
    return x == 0 ? x : (double)(sine(r, n) / sine(r, n + 1));
}

double asin(double x)
{
    return (double)angle(x, root((1 - (long double)x) * (1 + (long double)x)));
}

double acos(double x)
{
    return (double)(2 * angle(root(1 - (long double)x),
                              root(1 + (long double)x)));
}

double atan(double x)
{
    return (double)angle(x, 1);
}

double atan2(double y, double x)
{
    return (double)angle(y, x);
}
