#include "cipher.h"
#include "hash.h"
#include "number.h"
#include "../lib.h"

/* The bytes of a word on the network, the lowest first, wherever they are. */
static uint32_t load(const unsigned char *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}

static void store(unsigned char *p, uint32_t x)
{
    p[0] = (unsigned char)x;
    p[1] = (unsigned char)(x >> 8);
    p[2] = (unsigned char)(x >> 16);
    p[3] = (unsigned char)(x >> 24);
}

static uint32_t swap(uint32_t x)
{
    return x << 24 | (x & 0xFF00) << 8 | (x >> 8 & 0xFF00) | x >> 24;
}

/* ---- AES (FIPS 197) ----------------------------------------------------- */

/*
 * A table that is looked up with secret bytes gives them away: how long that
 * takes depends on what is in the cache. So there is none. Two blocks are
 * encrypted at once, their 32 bytes in 8 words: word i has bit i of each byte.
 * In a word, bits 0 to 7 are the first row of both blocks, 8 to 15 the second,
 * and so on; in each of these come the four columns, two bits for each: one of
 * either block.
 */

/* From w[2 * column + block], with the first row in the lowest byte, to that
 * form, and back: each of the four squares of 8 x 8 bits changes its rows for
 * its columns. */
static void turn(uint32_t w[8])
{
    static const uint32_t masks[3] = { 0x55555555, 0x33333333, 0x0F0F0F0F };
    for (int k = 0; k < 3; k++) {
        int far = 1 << k;
        for (int i = 0; i < 8; i++) {
            if (i & far)
                continue;
            uint32_t differ = (w[i] >> far ^ w[i + far]) & masks[k];
            w[i + far] ^= differ;
            w[i] ^= differ << far;
        }
    }
}

/*
 * Every byte x becomes 1 / x (0 stays 0), and then its bits are mixed. That is
 * calculated with nothing but AND, OR and XOR, for 32 bytes at once.
 *
 * The field of 256 elements is one over a smaller field of 16, as the complex
 * numbers are over the real ones: x is two halves, a and b. With them,
 *
 *     1 / x = (b / n, a / n), where n = ab + c(a + b)^2, and c is a constant
 *
 * and in the field of 16 the same is done again, with halves of two bits. A
 * product there takes 9 ANDs of sums of bits. All other steps are sums. Which
 * elements stand for the halves is free: here it is those that need the fewest
 * steps, found by trying all of them.
 */
static void substitute(uint32_t w[8])
{
    uint32_t x0 = w[0], x1 = w[1], x2 = w[2], x3 = w[3],
             x4 = w[4], x5 = w[5], x6 = w[6], x7 = w[7];

    /* The sums of bits of a and b that are multiplied. */
    uint32_t t0 = x5 ^ x6, t1 = x4 ^ x7, t2 = x1 ^ x3, t3 = x0 ^ t0,
             t4 = x2 ^ t2, t5 = t1 ^ t2, t6 = x1 ^ t3, t7 = x2 ^ x7,
             t8 = x2 ^ t1, t9 = x6 ^ t4, t10 = x7 ^ t3, t11 = x5 ^ t4,
             t12 = t6 ^ t7, t13 = t0 ^ t5, t14 = x0 ^ t9, t15 = x1 ^ t8,
             t16 = x4 ^ t3, t17 = x2 ^ x4, t18 = x0 ^ t5, t19 = x5 ^ t8,
             t20 = x5 ^ x7, t21 = x1 ^ x7, t22 = x4 ^ t0;

    /* n = i3 i2 i1 i0 */
    uint32_t p0 = t14 & t10, p1 = t3 | t6, p2 = t11 & t21, p3 = x0 & t16,
             p4 = t18 & t12, p5 = t5 & t15, p6 = t9 | t1, p7 = t13 & t7,
             p8 = t19 & t17;
    uint32_t p9 = p7 ^ p8, p10 = p6 ^ p8, p11 = p5 ^ p10, p12 = p0 ^ p1,
             p13 = p1 ^ p2, p14 = p4 ^ p11, p15 = p10 ^ p13, p16 = p9 ^ p12,
             p17 = p3 ^ p4, p18 = p9 ^ p17, i0 = p15 ^ t22, i1 = p16, i2 = p14,
             i3 = p18 ^ t20;

    /* 1 / n = i16 i12 i18 i9, and the sums of these */
    uint32_t i4 = i3 ^ i2, i5 = i2 & i0, i6 = i5 ^ i4, i7 = i6 ^ i0,
             i8 = i6 | i1, i9 = i8 ^ i7, i10 = i7 & i4, i11 = i3 & i1,
             i12 = i11 ^ i10, i13 = i12 & i2, i14 = i5 | i1, i15 = i6 | i3,
             i16 = i15 ^ i13, i17 = i11 & i0, i18 = i17 ^ i14;
    uint32_t s0 = i12 ^ i16, s1 = i9 ^ i18, s2 = i12 ^ i9, s3 = i16 ^ i18,
             s4 = s2 ^ s3;

    /* 1 / n times b, and times a */
    uint32_t q0 = i12 & t10, q1 = i16 & t6, q2 = s0 & t21, q3 = i9 & t16,
             q4 = i18 & t12, q5 = s1 & t15, q6 = s2 & t1, q7 = s3 & t7,
             q8 = s4 & t17, q9 = i12 & t14, q10 = i16 & t3, q11 = s0 & t11,
             q12 = i9 & x0, q13 = i18 & t18, q14 = s1 & t5, q15 = s2 & t9,
             q16 = s3 & t13, q17 = s4 & t19;

    /* The bits of both, and the mixing that comes at the end */
    uint32_t q18 = q6 ^ q8, q19 = q4 ^ q18, q20 = q5 ^ q19, q21 = q2 ^ q16,
             q22 = q12 ^ q14, q23 = q10 ^ q17, q24 = q13 ^ q20, q25 = q0 ^ q21,
             q26 = q22 ^ q25, q27 = q1 ^ q18, q28 = q14 ^ q24, q29 = q11 ^ q23,
             q30 = q9 ^ q27, q31 = q15 ^ q20, q32 = q6 ^ q7, q33 = q12 ^ q24,
             q34 = q29 ^ q31, q35 = q10 ^ q28, q36 = q26 ^ q32,
             q37 = q10 ^ q33, q38 = q11 ^ q22, q39 = q15 ^ q28, q40 = q3 ^ q29,
             q41 = q19 ^ q26, q42 = q17 ^ q39, q43 = q21 ^ q23,
             q44 = q40 ^ q41, q45 = q30 ^ q43, q46 = q30 ^ q38,
             q47 = q11 ^ q35, q48 = q15 ^ q36, q49 = q9 ^ q37, q50 = q2 ^ q46;

    w[0] = ~q50; w[1] = ~q45; w[2] = q44; w[3] = q49;
    w[4] = q47; w[5] = ~q48; w[6] = ~q42; w[7] = q34;
}

static void shift_rows(uint32_t w[8])
{
    for (int i = 0; i < 8; i++) {
        uint32_t x = w[i];
        w[i] = (x & 0x000000FF) |
               (x & 0x0000FC00) >> 2 | (x & 0x00000300) << 6 |
               (x & 0x00F00000) >> 4 | (x & 0x000F0000) << 4 |
               (x & 0xC0000000) >> 6 | (x & 0x3F000000) << 2;
    }
}

/* Each byte becomes 2 * (it + the next) + the next + the two after that, going
 * round in the column. To double a byte is to shift it, and to add 0x1B if its
 * highest bit was set. */
static void mix_columns(uint32_t w[8])
{
    uint32_t last = w[7] ^ (w[7] >> 8 | w[7] << 24), carry = last;
    for (int i = 0; i < 8; i++) {
        uint32_t next = w[i] >> 8 | w[i] << 24;
        uint32_t both = w[i] ^ next;
        w[i] = last ^ next ^ (both >> 16 | both << 16);
        if (0x1B >> i & 1 && i)
            w[i] ^= carry;
        last = both;
    }
}

static void add_key(uint32_t w[8], const uint32_t *key)
{
    for (int i = 0; i < 8; i++)
        w[i] ^= key[i];
}

/* Encrypts the two blocks in w[2 * column + block]. */
static void aes(const struct cipher *c, uint32_t w[8])
{
    turn(w);
    add_key(w, c->key);
    for (int i = 1; i <= c->rounds; i++) {
        substitute(w);
        shift_rows(w);
        if (i < c->rounds)
            mix_columns(w);
        add_key(w, c->key + 8 * i);
    }
    turn(w);
}

static void aes_begin(struct cipher *c, const unsigned char *key, int size)
{
    uint32_t k[15 * 4], add = 1;

    c->rounds = size + 6;
    for (int i = 0; i < 4 * (c->rounds + 1); i++) {
        if (i < size) {
            k[i] = load(key + 4 * i);
            continue;
        }
        uint32_t w[8] = { k[i - 1] };
        if (i % size == 0 || (size == 8 && i % size == 4)) {
            turn(w);
            substitute(w);
            turn(w);
        }
        if (i % size == 0) {
            w[0] = (w[0] >> 8 | w[0] << 24) ^ add;
            add = add << 1 ^ (add >> 7) * 0x11B;
        }
        k[i] = k[i - size] ^ w[0];
        wipe(w, sizeof(w));
    }
    for (int i = 0; i <= c->rounds; i++) {
        uint32_t *w = c->key + 8 * i;
        for (int j = 0; j < 8; j++)
            w[j] = k[4 * i + j / 2];
        turn(w);
    }
    wipe(k, sizeof(k));
}

/* The next 64 bytes of the stream: four numbers of blocks, encrypted. */
static void aes_stream(struct cipher *c, uint32_t out[16])
{
    for (int i = 0; i < 16; i += 8) {
        uint32_t w[8];
        for (int j = 0; j < 8; j++)
            w[j] = c->counter[j / 2];
        w[6] = swap(c->counter[3]++);
        w[7] = swap(c->counter[3]++);
        aes(c, w);
        for (int j = 0; j < 8; j++)
            out[i + j] = w[2 * (j % 4) + j / 4];
    }
}

/* ---- the tag of GCM (SP 800-38D) ---------------------------------------- */

/* a * b for polynomials: like multiplying numbers, but nothing is carried from
 * one bit to the next. Of each number, one bit in four is taken at a time, so
 * that there is room for what the processor carries: 8 ones at most come
 * together, which stay in the four bits. Only the first of these is wanted. */
static uint64_t multiply(uint32_t a, uint32_t b)
{
    const uint32_t mask = 0x11111111;
    const uint64_t wide = 0x1111111111111111;
    uint32_t a0 = a & mask, b0 = b & mask,
             a1 = a & mask << 1, b1 = b & mask << 1,
             a2 = a & mask << 2, b2 = b & mask << 2,
             a3 = a & mask << 3, b3 = b & mask << 3;
    uint64_t r0 = (uint64_t)a0 * b0 ^ (uint64_t)a1 * b3 ^
                  (uint64_t)a2 * b2 ^ (uint64_t)a3 * b1;
    uint64_t r1 = (uint64_t)a0 * b1 ^ (uint64_t)a1 * b0 ^
                  (uint64_t)a2 * b3 ^ (uint64_t)a3 * b2;
    uint64_t r2 = (uint64_t)a0 * b2 ^ (uint64_t)a1 * b1 ^
                  (uint64_t)a2 * b0 ^ (uint64_t)a3 * b3;
    uint64_t r3 = (uint64_t)a0 * b3 ^ (uint64_t)a1 * b2 ^
                  (uint64_t)a2 * b1 ^ (uint64_t)a3 * b0;
    return (r0 & wide) | (r1 & wide << 1) | (r2 & wide << 2) |
           (r3 & wide << 3);
}

/* The same for two words each, with three products in place of four:
 * (a0 + a1)(b0 + b1) has both of the mixed ones, and the other two. */
static void multiply_two(uint32_t r[4], const uint32_t a[2],
                         const uint32_t b[2])
{
    uint64_t low = multiply(a[0], b[0]), high = multiply(a[1], b[1]);
    uint64_t middle = multiply(a[0] ^ a[1], b[0] ^ b[1]) ^ low ^ high;
    r[0] = (uint32_t)low;
    r[1] = (uint32_t)(low >> 32) ^ (uint32_t)middle;
    r[2] = (uint32_t)high ^ (uint32_t)(middle >> 32);
    r[3] = (uint32_t)(high >> 32);
}

/* sum = sum * H. In a block, the highest bit of the first byte is the lowest
 * power of x. So the first four bytes are the highest word here, all powers go
 * down, and the product is x times too large: H has been divided by x. */
static void hash_multiply(struct cipher *c)
{
    const uint32_t *h = c->hash_key;
    uint32_t *a = c->sum, p[8], middle[4];
    uint32_t a2[2] = { a[0] ^ a[2], a[1] ^ a[3] };
    uint32_t h2[2] = { h[0] ^ h[2], h[1] ^ h[3] };

    multiply_two(p, a, h);
    multiply_two(p + 4, a + 2, h + 2);
    multiply_two(middle, a2, h2);
    for (int i = 0; i < 4; i++)
        middle[i] ^= p[i] ^ p[i + 4];
    for (int i = 0; i < 4; i++)
        p[i + 2] ^= middle[i];

    /* x^128 is x^7 + x^2 + x + 1. */
    for (int i = 0; i < 4; i++) {
        uint32_t x = p[i];
        p[i + 3] ^= x << 31 ^ x << 30 ^ x << 25;
        p[i + 4] ^= x ^ x >> 1 ^ x >> 2 ^ x >> 7;
    }
    for (int i = 0; i < 4; i++)
        a[i] = p[i + 4];
}

static void gcm_block(struct cipher *c, const unsigned char *block)
{
    for (int i = 0; i < 4; i++)
        c->sum[3 - i] ^= swap(load(block + 4 * i));
    hash_multiply(c);
}

/* H is the block of zeros, encrypted; and here divided by x. What falls out at
 * the top comes back: 1 / x is x^127 + x^6 + x + 1. */
static void gcm_begin(struct cipher *c)
{
    uint32_t w[8] = { 0 };

    aes(c, w);
    uint32_t mask = mask_if(swap(w[0]) >> 31);
    for (int i = 0; i < 4; i++)
        c->hash_key[i] = swap(w[2 * (3 - i)]) << 1 |
                         (i ? swap(w[2 * (4 - i)]) >> 31 : 0);
    c->hash_key[3] ^= mask & 0xC2000000;
    c->hash_key[0] ^= mask & 1;
    wipe(w, sizeof(w));
}

/* ---- ChaCha20 and Poly1305 (RFC 8439) ----------------------------------- */

static uint32_t rotate(uint32_t x, int n)
{
    return x << n | x >> (32 - n);
}

static void quarter(uint32_t *s, int a, int b, int c, int d)
{
    s[a] += s[b]; s[d] = rotate(s[d] ^ s[a], 16);
    s[c] += s[d]; s[b] = rotate(s[b] ^ s[c], 12);
    s[a] += s[b]; s[d] = rotate(s[d] ^ s[a], 8);
    s[c] += s[d]; s[b] = rotate(s[b] ^ s[c], 7);
}

/* What each block of the stream begins with, which is added to its end once
 * more. There is no copy of it that would have to be wiped. */
static void add_start(const struct cipher *c, uint32_t s[16])
{
    static const uint32_t words[4] = {
        0x61707865, 0x3320646E, 0x79622D32, 0x6B206574
    };
    for (int i = 0; i < 4; i++) {
        s[i] += words[i];
        s[12 + i] += c->counter[(i + 3) % 4];
    }
    for (int i = 0; i < 8; i++)
        s[4 + i] += c->key[i];
}

/* The next 64 bytes of the stream. */
static void chacha_stream(struct cipher *c, uint32_t out[16])
{
    memset(out, 0, 64);
    add_start(c, out);
    for (int i = 0; i < 10; i++) {
        for (int j = 0; j < 4; j++)
            quarter(out, j, j + 4, j + 8, j + 12);
        for (int j = 0; j < 4; j++)
            quarter(out, j, (j + 1) % 4 + 4, (j + 2) % 4 + 8, (j + 3) % 4 + 12);
    }
    add_start(c, out);
    c->counter[3]++;
}

/* sum = (sum + the block + 2^128) * r modulo 2^130 - 5, but it can be a little
 * larger than that. r has zeros in some places, so that nothing here is too
 * large for 64 bits, and r[1] to r[3] can be divided by 4: that times 5 is what
 * a product counts that is 2^130 or more. */
static void poly_block(struct cipher *c, const unsigned char *block)
{
    const uint32_t *r = c->hash_key;
    uint32_t *h = c->sum;
    uint32_t r1 = r[1] + (r[1] >> 2), r2 = r[2] + (r[2] >> 2),
             r3 = r[3] + (r[3] >> 2);
    uint64_t x = 0;
    uint32_t a[4];

    for (int i = 0; i < 4; i++) {
        x += (uint64_t)h[i] + load(block + 4 * i);
        a[i] = (uint32_t)x;
        x >>= 32;
    }
    uint32_t top = h[4] + (uint32_t)x + 1;

    x = (uint64_t)a[0] * r[0] + (uint64_t)a[1] * r3 + (uint64_t)a[2] * r2 +
        (uint64_t)a[3] * r1;
    h[0] = (uint32_t)x;
    x = (x >> 32) + (uint64_t)a[0] * r[1] + (uint64_t)a[1] * r[0] +
        (uint64_t)a[2] * r3 + (uint64_t)a[3] * r2 + top * r1;
    h[1] = (uint32_t)x;
    x = (x >> 32) + (uint64_t)a[0] * r[2] + (uint64_t)a[1] * r[1] +
        (uint64_t)a[2] * r[0] + (uint64_t)a[3] * r3 + (uint64_t)top * r2;
    h[2] = (uint32_t)x;
    x = (x >> 32) + (uint64_t)a[0] * r[3] + (uint64_t)a[1] * r[2] +
        (uint64_t)a[2] * r[1] + (uint64_t)a[3] * r[0] + (uint64_t)top * r3;
    h[3] = (uint32_t)x;
    top = (uint32_t)(x >> 32) + top * r[0];

    /* All above 2^130 comes back at the bottom, 5 times. */
    h[4] = top & 3;
    x = (uint64_t)(top >> 2) * 5;
    for (int i = 0; i < 4; i++) {
        x += h[i];
        h[i] = (uint32_t)x;
        x >>= 32;
    }
    h[4] += (uint32_t)x;
}

/* The tag: the sum modulo 2^130 - 5, plus the key's other half. */
static void poly_end(struct cipher *c, uint32_t tag[4])
{
    uint32_t *h = c->sum, less[4];
    uint64_t x = 5;

    for (int i = 0; i < 4; i++) {       /* 2^130 - 5 less, if that works */
        x += h[i];
        less[i] = (uint32_t)x;
        x >>= 32;
    }
    uint32_t mask = mask_if((h[4] + (uint32_t)x) >> 2 & 1);
    x = 0;
    for (int i = 0; i < 4; i++) {
        x += (uint64_t)(h[i] ^ ((h[i] ^ less[i]) & mask)) + c->last[i];
        tag[i] = (uint32_t)x;
        x >>= 32;
    }
}

/* ---- both together ------------------------------------------------------ */

static int is_aes(const struct cipher *c)
{
    return c->which != CIPHER_CHACHA20_POLY1305;
}

int cipher_key_size(int which)
{
    return which == CIPHER_AES_128_GCM ? 16 : 32;
}

void cipher_begin(struct cipher *c, int which, const unsigned char *key)
{
    memset(c, 0, sizeof(*c));
    c->which = which;
    if (is_aes(c)) {
        aes_begin(c, key, cipher_key_size(which) / 4);
        gcm_begin(c);
    } else {
        for (int i = 0; i < 8; i++)
            c->key[i] = load(key + 4 * i);
    }
}

static void stream(struct cipher *c, uint32_t out[16])
{
    if (is_aes(c))
        aes_stream(c, out);
    else
        chacha_stream(c, out);
}

static void add_block(struct cipher *c, const unsigned char *block)
{
    if (is_aes(c))
        gcm_block(c, block);
    else
        poly_block(c, block);
}

/* Bytes for the tag, with zeros up to a multiple of 16. */
static void add_bytes(struct cipher *c, const unsigned char *p, size_t n)
{
    for (; n >= 16; p += 16, n -= 16)
        add_block(c, p);
    if (n) {
        unsigned char block[16] = { 0 };
        memcpy(block, p, n);
        add_block(c, block);
    }
}

static void crypt(struct cipher *c, unsigned char *p, size_t n)
{
    uint32_t s[16];
    for (; n >= 64; p += 64, n -= 64) {
        stream(c, s);
        for (int i = 0; i < 16; i++)
            store(p + 4 * i, load(p + 4 * i) ^ s[i]);
    }
    if (n) {
        stream(c, s);
        for (size_t i = 0; i < n; i++)
            p[i] ^= (unsigned char)(s[i / 4] >> i % 4 * 8);
    }
    wipe(s, sizeof(s));
}

void seal_begin(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
                const void *extra, size_t extra_size)
{
    uint32_t s[16];

    for (int i = 0; i < 3; i++)
        c->counter[i] = load(nonce + 4 * i);
    memset(c->sum, 0, sizeof(c->sum));
    /* The first block of the stream is for the tag. That is the block 0 of
     * ChaCha20, and here 32 bytes of it are used; AES begins with the block 1,
     * and one block. */
    c->counter[3] = is_aes(c) ? 1 : 0;
    stream(c, s);
    if (is_aes(c)) {
        c->counter[3] = 2;
        memcpy(c->last, s, 16);
    } else {
        c->hash_key[0] = s[0] & 0x0FFFFFFF;
        for (int i = 1; i < 4; i++)
            c->hash_key[i] = s[i] & 0x0FFFFFFC;
        memcpy(c->last, s + 4, 16);
    }
    wipe(s, sizeof(s));

    c->extra_size = (uint32_t)extra_size;
    c->size = 0;
    add_bytes(c, extra, extra_size);
}

void seal_add(struct cipher *c, unsigned char *bytes, size_t n)
{
    crypt(c, bytes, n);
    add_bytes(c, bytes, n);
    c->size += (uint32_t)n;
}

void seal_end(struct cipher *c, unsigned char tag[CIPHER_TAG])
{
    unsigned char block[16] = { 0 };
    uint32_t t[4];

    if (is_aes(c)) {
        store(block + 4, swap(c->extra_size * 8));
        store(block + 12, swap(c->size * 8));
        gcm_block(c, block);
        for (int i = 0; i < 4; i++)
            t[i] = swap(c->sum[3 - i]) ^ c->last[i];
    } else {
        store(block, c->extra_size);
        store(block + 8, c->size);
        poly_block(c, block);
        poly_end(c, t);
    }
    for (int i = 0; i < 4; i++)
        store(tag + 4 * i, t[i]);
}

void seal(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
          const void *extra, size_t extra_size,
          unsigned char *bytes, size_t n, unsigned char tag[CIPHER_TAG])
{
    seal_begin(c, nonce, extra, extra_size);
    seal_add(c, bytes, n);
    seal_end(c, tag);
}

void unseal_begin(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
                  const void *extra, size_t extra_size)
{
    seal_begin(c, nonce, extra, extra_size);
}

void unseal_add(struct cipher *c, unsigned char *bytes, size_t n)
{
    add_bytes(c, bytes, n);
    crypt(c, bytes, n);
    c->size += (uint32_t)n;
}

int unseal_end(struct cipher *c, const unsigned char tag[CIPHER_TAG])
{
    unsigned char right[CIPHER_TAG];

    seal_end(c, right);
    int same = same_bytes(right, tag, CIPHER_TAG);
    wipe(right, sizeof(right));
    return same;
}

int unseal(struct cipher *c, const unsigned char nonce[CIPHER_NONCE],
           const void *extra, size_t extra_size,
           unsigned char *bytes, size_t n, const unsigned char tag[CIPHER_TAG])
{
    unseal_begin(c, nonce, extra, extra_size);
    unseal_add(c, bytes, n);
    if (unseal_end(c, tag))
        return 1;
    wipe(bytes, n);
    return 0;
}
