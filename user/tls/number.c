#include "number.h"

uint32_t number_add(uint32_t *r, const uint32_t *a, const uint32_t *b, int n)
{
    uint64_t sum = 0;
    for (int i = 0; i < n; i++) {
        sum += (uint64_t)a[i] + b[i];
        r[i] = (uint32_t)sum;
        sum >>= 32;
    }
    return (uint32_t)sum;
}

uint32_t number_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, int n)
{
    uint32_t borrow = 0;
    for (int i = 0; i < n; i++) {
        uint64_t rest = (uint64_t)a[i] - b[i] - borrow;
        r[i] = (uint32_t)rest;
        borrow = (uint32_t)(rest >> 32) & 1;
    }
    return borrow;
}

void number_take(uint32_t *r, const uint32_t *a, uint32_t mask, int n)
{
    for (int i = 0; i < n; i++)
        r[i] ^= (r[i] ^ a[i]) & mask;
}

void number_swap(uint32_t *a, uint32_t *b, uint32_t mask, int n)
{
    for (int i = 0; i < n; i++) {
        uint32_t differ = (a[i] ^ b[i]) & mask;
        a[i] ^= differ;
        b[i] ^= differ;
    }
}

uint32_t number_is_zero(const uint32_t *a, int n)
{
    uint32_t any = 0;
    for (int i = 0; i < n; i++)
        any |= a[i];
    return is_zero(any);
}

uint32_t number_less(const uint32_t *a, const uint32_t *b, int n)
{
    uint32_t borrow = 0;
    for (int i = 0; i < n; i++)
        borrow = (uint32_t)(((uint64_t)a[i] - b[i] - borrow) >> 32) & 1;
    return borrow;
}

void number_from(uint32_t *r, int n, const unsigned char *bytes, size_t size)
{
    for (int i = 0; i < n; i++)
        r[i] = 0;
    for (size_t i = 0; i < size; i++)
        r[i / 4] |= (uint32_t)bytes[size - 1 - i] << i % 4 * 8;
}

void number_to(unsigned char *bytes, const uint32_t *a, int n)
{
    for (int i = 0; i < n * 4; i++)
        bytes[n * 4 - 1 - i] = (unsigned char)(a[i / 4] >> i % 4 * 8);
}

/* r + top * 2^(32 * n) is less than 2 * m. Subtract m if that is possible. */
static void reduce(uint32_t *r, uint32_t top, const struct modulus *m)
{
    uint32_t less = number_less(r, m->m, m->size);
    uint32_t mask = mask_if(top | (less ^ 1)), borrow = 0;
    for (int i = 0; i < m->size; i++) {
        uint64_t rest = (uint64_t)r[i] - (m->m[i] & mask) - borrow;
        r[i] = (uint32_t)rest;
        borrow = (uint32_t)(rest >> 32) & 1;
    }
}

void mod_add(uint32_t *r, const uint32_t *a, const uint32_t *b,
             const struct modulus *m)
{
    reduce(r, number_add(r, a, b, m->size), m);
}

void mod_sub(uint32_t *r, const uint32_t *a, const uint32_t *b,
             const struct modulus *m)
{
    uint32_t mask = mask_if(number_sub(r, a, b, m->size));
    uint64_t sum = 0;
    for (int i = 0; i < m->size; i++) {         /* add m if it was too much */
        sum += (uint64_t)r[i] + (m->m[i] & mask);
        r[i] = (uint32_t)sum;
        sum >>= 32;
    }
}

/* r = x + a * b + carry, for x and b of n words; returns what doesn't fit. This
 * is where all the time goes. */
static uint32_t add_times(uint32_t *r, const uint32_t *x, const uint32_t *b,
                          uint32_t a, uint32_t carry, int n)
{
    for (int i = 0; i < n; i++) {
        uint64_t sum = (uint64_t)a * b[i] + x[i] + carry;
        r[i] = (uint32_t)sum;
        carry = (uint32_t)(sum >> 32);
    }
    return carry;
}

void mod_mul(uint32_t *r, const uint32_t *a, const uint32_t *b,
             const struct modulus *m)
{
    uint32_t top = 0;
    int n = m->size;

    for (int i = 0; i < n; i++)
        r[i] = 0;
    /* r is always less than b + m, so one more bit on top of it is enough. Each
     * word of a times b is added, and then so many m that the lowest word is 0
     * and all others can move down by one. */
    for (int i = 0; i < n; i++) {
        uint64_t sum = add_times(r, r, b, a[i], 0, n);
        uint32_t times = r[0] * m->inverse, lowest;
        uint32_t carry = add_times(&lowest, r, m->m, times, 0, 1);
        sum += add_times(r, r + 1, m->m + 1, times, carry, n - 1);
        sum += top;
        r[n - 1] = (uint32_t)sum;
        top = (uint32_t)(sum >> 32);
    }
    reduce(r, top, m);
}

static void copy(uint32_t *r, const uint32_t *a, int n)
{
    for (int i = 0; i < n; i++)
        r[i] = a[i];
}

void mod_power(uint32_t *r, const uint32_t *x, uint32_t *t, uint32_t bit,
               const struct modulus *m)
{
    mod_mul(t, r, r, m);
    if (bit)
        mod_mul(r, t, x, m);
    else
        copy(r, t, m->size);
}

void mod_invert(uint32_t *r, const uint32_t *x, uint32_t *t, int i,
                const struct modulus *m)
{
    /* All of these primes end with more than 2: nothing is borrowed. */
    uint32_t word = m->m[i / 32] - (i < 32 ? 2 : 0);
    mod_power(r, x, t, word >> i % 32 & 1, m);
}

uint32_t word_inverse(uint32_t x)
{
    uint32_t y = x;             /* right in the lowest 3 bits, */
    for (int i = 0; i < 4; i++)
        y *= 2 - x * y;         /* and then in twice as many each time */
    return 0 - y;
}
