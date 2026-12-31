#ifndef TLS_NUMBER_H
#define TLS_NUMBER_H

#include <stddef.h>
#include <stdint.h>

/*
 * Large numbers, for curve.c: arrays of 32-bit words, the lowest first, all of
 * the same size. How long something takes depends on that size only, never on
 * the numbers, and there are no branches or places in memory that depend on
 * them: they may be secret.
 */

#define WORDS_CURVE 12          /* the largest curve has 384 bits, */
#define WORDS_RSA   128         /* and RSA 4096 */

/* What is needed to count modulo an odd number m. Numbers that are to be
 * multiplied are kept in the form of Montgomery: x stands there as x * R
 * modulo m, where R is the first power of 2^32 that is larger than m. */
struct modulus {
    int size;                   /* words */
    uint32_t inverse;           /* -1 / m modulo 2^32 */
    const uint32_t *m;
    const uint32_t *square;     /* R * R modulo m, which brings x there */
};

/* r = a + b or a - b; returns what is carried over, 0 or 1. */
uint32_t number_add(uint32_t *r, const uint32_t *a, const uint32_t *b, int n);
uint32_t number_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, int n);

/* All of the bits if the condition (0 or 1) is 1, else none. */
static inline uint32_t mask_if(uint32_t condition)
{
    __asm__ ("" : "+r"(condition));     /* the compiler shan't know more */
    return 0 - condition;
}
/* 1 if x is zero, else 0. */
static inline uint32_t is_zero(uint32_t x)
{
    return (~x & (x - 1)) >> 31;
}

/* r = a where the mask has bits, else r stays. */
void number_take(uint32_t *r, const uint32_t *a, uint32_t mask, int n);
/* The two change places where the mask has bits. */
void number_swap(uint32_t *a, uint32_t *b, uint32_t mask, int n);
/* 1 or 0. */
uint32_t number_is_zero(const uint32_t *a, int n);
uint32_t number_less(const uint32_t *a, const uint32_t *b, int n);

static inline uint32_t number_bit(const uint32_t *a, int i)
{
    return a[i / 32] >> i % 32 & 1;
}

/* From bytes as they are sent, the highest first, at most n * 4 of them; and
 * back into n * 4. */
void number_from(uint32_t *r, int n, const unsigned char *bytes, size_t size);
void number_to(unsigned char *bytes, const uint32_t *a, int n);

/* r = a + b or a - b modulo m. All are less than m, and r can be a or b. */
void mod_add(uint32_t *r, const uint32_t *a, const uint32_t *b,
             const struct modulus *m);
void mod_sub(uint32_t *r, const uint32_t *a, const uint32_t *b,
             const struct modulus *m);

/* r = a * b / R modulo m, which is less than m if one of a and b is; the other
 * may be any number of that size. r must be a place of its own. */
void mod_mul(uint32_t *r, const uint32_t *a, const uint32_t *b,
             const struct modulus *m);

/* One step on the way to r = x^e, from the highest bit of e to the lowest: r is
 * x for the first of them, and this is for each of the others. t is any place of
 * that size. The exponent is no secret. */
void mod_power(uint32_t *r, const uint32_t *x, uint32_t *t, uint32_t bit,
               const struct modulus *m);

/* The same for 1 / x modulo a prime number m, which is x^(m - 2): the steps for
 * the bits i from m's second highest to 0. */
void mod_invert(uint32_t *r, const uint32_t *x, uint32_t *t, int i,
                const struct modulus *m);

/* -1 / x modulo 2^32, for an odd x. */
uint32_t word_inverse(uint32_t x);

#endif
