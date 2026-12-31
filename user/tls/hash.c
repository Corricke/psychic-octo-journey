#include "hash.h"
#include "../lib.h"

/* The first 64 bits of the fractions of the cube roots of the first 80 primes.
 * SHA-256 has the first 32 bits of 64 of them. */
static const uint64_t cube_roots[80] = {
    0x428A2F98D728AE22, 0x7137449123EF65CD, 0xB5C0FBCFEC4D3B2F,
    0xE9B5DBA58189DBBC, 0x3956C25BF348B538, 0x59F111F1B605D019,
    0x923F82A4AF194F9B, 0xAB1C5ED5DA6D8118, 0xD807AA98A3030242,
    0x12835B0145706FBE, 0x243185BE4EE4B28C, 0x550C7DC3D5FFB4E2,
    0x72BE5D74F27B896F, 0x80DEB1FE3B1696B1, 0x9BDC06A725C71235,
    0xC19BF174CF692694, 0xE49B69C19EF14AD2, 0xEFBE4786384F25E3,
    0x0FC19DC68B8CD5B5, 0x240CA1CC77AC9C65, 0x2DE92C6F592B0275,
    0x4A7484AA6EA6E483, 0x5CB0A9DCBD41FBD4, 0x76F988DA831153B5,
    0x983E5152EE66DFAB, 0xA831C66D2DB43210, 0xB00327C898FB213F,
    0xBF597FC7BEEF0EE4, 0xC6E00BF33DA88FC2, 0xD5A79147930AA725,
    0x06CA6351E003826F, 0x142929670A0E6E70, 0x27B70A8546D22FFC,
    0x2E1B21385C26C926, 0x4D2C6DFC5AC42AED, 0x53380D139D95B3DF,
    0x650A73548BAF63DE, 0x766A0ABB3C77B2A8, 0x81C2C92E47EDAEE6,
    0x92722C851482353B, 0xA2BFE8A14CF10364, 0xA81A664BBC423001,
    0xC24B8B70D0F89791, 0xC76C51A30654BE30, 0xD192E819D6EF5218,
    0xD69906245565A910, 0xF40E35855771202A, 0x106AA07032BBD1B8,
    0x19A4C116B8D2D0C8, 0x1E376C085141AB53, 0x2748774CDF8EEB99,
    0x34B0BCB5E19B48A8, 0x391C0CB3C5C95A63, 0x4ED8AA4AE3418ACB,
    0x5B9CCA4F7763E373, 0x682E6FF3D6B2B8A3, 0x748F82EE5DEFB2FC,
    0x78A5636F43172F60, 0x84C87814A1F0AB72, 0x8CC702081A6439EC,
    0x90BEFFFA23631E28, 0xA4506CEBDE82BDE9, 0xBEF9A3F7B2C67915,
    0xC67178F2E372532B, 0xCA273ECEEA26619C, 0xD186B8C721C0C207,
    0xEADA7DD6CDE0EB1E, 0xF57D4F7FEE6ED178, 0x06F067AA72176FBA,
    0x0A637DC5A2C898A6, 0x113F9804BEF90DAE, 0x1B710B35131C471B,
    0x28DB77F523047D84, 0x32CAAB7B40C72493, 0x3C9EBE0A15C9BEBC,
    0x431D67C49C100D4C, 0x4CC5D4BECB3E42B6, 0x597F299CFC657E2A,
    0x5FCB6FAB3AD6FAEC, 0x6C44198C4A475817,
};

/* The same for the square roots of the first 16. SHA-512 and SHA-256 begin
 * with the first 8 of them, SHA-384 with the others. */
static const uint64_t square_roots[16] = {
    0x6A09E667F3BCC908, 0xBB67AE8584CAA73B, 0x3C6EF372FE94F82B,
    0xA54FF53A5F1D36F1, 0x510E527FADE682D1, 0x9B05688C2B3E6C1F,
    0x1F83D9ABFB41BD6B, 0x5BE0CD19137E2179, 0xCBBB9D5DC1059ED8,
    0x629A292A367CD507, 0x9159015A3070DD17, 0x152FECD8F70E5939,
    0x67332667FFC00B31, 0x8EB44A8768581511, 0xDB0C2E0D64F98FA7,
    0x47B5481DBEFA4FA4,
};

static uint32_t rotate(uint32_t x, int n)
{
    return x >> n | x << (32 - n);
}

static uint64_t rotate_long(uint64_t x, int n)
{
    return x >> n | x << (64 - n);
}

/* From the order of bytes on the network to ours, and back. */
static uint32_t swap(uint32_t x)
{
    return x << 24 | (x & 0xFF00) << 8 | (x >> 8 & 0xFF00) | x >> 24;
}

static uint64_t swap_long(uint64_t x)
{
    return (uint64_t)swap((uint32_t)x) << 32 | swap((uint32_t)(x >> 32));
}

/* Both of these mix the block that is waiting into the state. The schedule
 * takes the place of the block: only the last 16 numbers are needed. */
static void mix_256(struct hash *h)
{
    uint32_t *w = h->block.w, *s = h->state.w;
    uint32_t a = s[0], b = s[1], c = s[2], d = s[3],
             e = s[4], f = s[5], g = s[6], last = s[7];

    for (int i = 0; i < 16; i++)
        w[i] = swap(w[i]);
    for (int i = 0; i < 64; i++) {
        uint32_t *now = &w[i % 16];
        if (i >= 16) {
            uint32_t x = w[(i + 1) % 16], y = w[(i + 14) % 16];
            *now += w[(i + 9) % 16] +
                    (rotate(x, 7) ^ rotate(x, 18) ^ x >> 3) +
                    (rotate(y, 17) ^ rotate(y, 19) ^ y >> 10);
        }
        uint32_t one = last + *now + (uint32_t)(cube_roots[i] >> 32) +
                       (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) +
                       ((e & f) ^ (~e & g));
        uint32_t two = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) +
                       ((a & b) ^ (a & c) ^ (b & c));
        last = g, g = f, f = e, e = d + one;
        d = c, c = b, b = a, a = one + two;
    }
    s[0] += a, s[1] += b, s[2] += c, s[3] += d;
    s[4] += e, s[5] += f, s[6] += g, s[7] += last;
}

static void mix_512(struct hash *h)
{
    uint64_t *w = h->block.d, *s = h->state.d;
    uint64_t a = s[0], b = s[1], c = s[2], d = s[3],
             e = s[4], f = s[5], g = s[6], last = s[7];

    for (int i = 0; i < 16; i++)
        w[i] = swap_long(w[i]);
    for (int i = 0; i < 80; i++) {
        uint64_t *now = &w[i % 16];
        if (i >= 16) {
            uint64_t x = w[(i + 1) % 16], y = w[(i + 14) % 16];
            *now += w[(i + 9) % 16] +
                    (rotate_long(x, 1) ^ rotate_long(x, 8) ^ x >> 7) +
                    (rotate_long(y, 19) ^ rotate_long(y, 61) ^ y >> 6);
        }
        uint64_t one = last + *now + cube_roots[i] +
                       (rotate_long(e, 14) ^ rotate_long(e, 18) ^
                        rotate_long(e, 41)) +
                       ((e & f) ^ (~e & g));
        uint64_t two = (rotate_long(a, 28) ^ rotate_long(a, 34) ^
                        rotate_long(a, 39)) +
                       ((a & b) ^ (a & c) ^ (b & c));
        last = g, g = f, f = e, e = d + one;
        d = c, c = b, b = a, a = one + two;
    }
    s[0] += a, s[1] += b, s[2] += c, s[3] += d;
    s[4] += e, s[5] += f, s[6] += g, s[7] += last;
}

static uint32_t block_size(int which)
{
    return which == HASH_256 ? 64 : 128;
}

void hash_begin(struct hash *h, int which)
{
    h->which = which;
    h->waiting = 0;
    h->total = 0;
    for (int i = 0; i < 8; i++)
        if (which == HASH_256)
            h->state.w[i] = (uint32_t)(square_roots[i] >> 32);
        else
            h->state.d[i] = square_roots[which == HASH_384 ? i + 8 : i];
}

void hash_add(struct hash *h, const void *bytes, size_t n)
{
    const unsigned char *from = bytes;
    uint32_t size = block_size(h->which);

    h->total += n;
    while (n) {
        uint32_t some = size - h->waiting;
        if (some > n)
            some = (uint32_t)n;
        memcpy(h->block.bytes + h->waiting, from, some);
        h->waiting += some;
        from += some;
        n -= some;
        if (h->waiting == size) {
            if (h->which == HASH_256)
                mix_256(h);
            else
                mix_512(h);
            h->waiting = 0;
        }
    }
}

void hash_end(struct hash *h, unsigned char *out)
{
    static const unsigned char filling[128 + 8] = { 0x80 };
    uint32_t size = block_size(h->which), room = size / 8;
    uint64_t bits = swap_long(h->total * 8);

    /* One bit, zeros up to the end of a block, and there how many bits it
     * was, in a number of 64 or 128. */
    uint32_t zeros = (2 * size - room - 1 - h->waiting) % size;
    hash_add(h, filling, 1 + zeros + room - 8);
    hash_add(h, &bits, 8);

    for (int i = 0; i < 8; i++)
        if (h->which == HASH_256)
            h->state.w[i] = swap(h->state.w[i]);
        else
            h->state.d[i] = swap_long(h->state.d[i]);
    memcpy(out, &h->state, (size_t)hash_size(h->which));
    wipe(h, sizeof(*h));
}

/* ---- keys --------------------------------------------------------------- */

/* A hash that begins with a block of the key, each byte of it changed. */
static void begin_with_key(struct hash *h, int which, const void *key,
                           size_t n, unsigned char change)
{
    unsigned char block[128] = { 0 };

    if (n > block_size(which)) {
        hash_begin(h, which);
        hash_add(h, key, n);
        hash_end(h, block);
    } else {
        memcpy(block, key, n);
    }
    for (int i = 0; i < 128; i++)
        block[i] ^= change;
    hash_begin(h, which);
    hash_add(h, block, block_size(which));
    wipe(block, sizeof(block));
}

/* HMAC in pieces: hmac_begin, then hash_add, and at the end the key again. */
static void hmac_begin(struct hash *h, int which, const void *key, size_t n)
{
    begin_with_key(h, which, key, n, 0x36);
}

static void hmac_end(struct hash *h, const void *key, size_t n,
                     unsigned char *out)
{
    unsigned char inner[HASH_MAX];
    int which = h->which;

    hash_end(h, inner);
    begin_with_key(h, which, key, n, 0x5C);
    hash_add(h, inner, (size_t)hash_size(which));
    hash_end(h, out);
    wipe(inner, sizeof(inner));
}

void hmac(int which, const void *key, size_t key_size,
          const void *text, size_t n, unsigned char *out)
{
    struct hash h;
    hmac_begin(&h, which, key, key_size);
    hash_add(&h, text, n);
    hmac_end(&h, key, key_size, out);
}

void hkdf_extract(int which, const void *salt, size_t salt_size,
                  const void *key, size_t key_size, unsigned char *out)
{
    hmac(which, salt, salt_size, key, key_size, out);
}

void hkdf_expand(int which, const unsigned char *secret,
                 const void *info, size_t info_size,
                 unsigned char *out, size_t n)
{
    size_t size = (size_t)hash_size(which), before = 0;
    unsigned char block[HASH_MAX], count = 1;
    struct hash h;

    while (n) {
        size_t some = n < size ? n : size;
        hmac_begin(&h, which, secret, size);
        hash_add(&h, block, before);
        hash_add(&h, info, info_size);
        hash_add(&h, &count, 1);
        hmac_end(&h, secret, size, block);
        memcpy(out, block, some);
        out += some;
        n -= some;
        before = size;
        count++;
    }
    wipe(block, sizeof(block));
}

void hkdf_expand_label(int which, const unsigned char *secret,
                       const char *label,
                       const void *context, size_t context_size,
                       unsigned char *out, size_t n)
{
    static const char tls[] = "tls13 ";
    unsigned char info[2 + 1 + 6 + LABEL_MAX + 1 + CONTEXT_MAX], *p = info;
    size_t length = strlen(label);

    *p++ = (unsigned char)(n >> 8);
    *p++ = (unsigned char)n;
    *p++ = (unsigned char)(6 + length);
    memcpy(p, tls, 6);
    memcpy(p + 6, label, length);
    p += 6 + length;
    *p++ = (unsigned char)context_size;
    memcpy(p, context, context_size);
    p += context_size;
    hkdf_expand(which, secret, info, (size_t)(p - info), out, n);
}

void prf_12(int which, const void *secret, size_t secret_size,
            const char *label, const void *seed, size_t seed_size,
            unsigned char *out, size_t n)
{
    size_t size = (size_t)hash_size(which), length = strlen(label);
    unsigned char a[HASH_MAX], block[HASH_MAX];
    struct hash h;

    /* A(1) is made from the label and the seed, and each other A from the one
     * before. A block of the result is made from an A and both again. */
    hmac_begin(&h, which, secret, secret_size);
    hash_add(&h, label, length);
    hash_add(&h, seed, seed_size);
    hmac_end(&h, secret, secret_size, a);
    while (n) {
        size_t some = n < size ? n : size;
        hmac_begin(&h, which, secret, secret_size);
        hash_add(&h, a, size);
        hash_add(&h, label, length);
        hash_add(&h, seed, seed_size);
        hmac_end(&h, secret, secret_size, block);
        memcpy(out, block, some);
        out += some;
        n -= some;
        hmac(which, secret, secret_size, a, size, a);
    }
    wipe(a, sizeof(a));
    wipe(block, sizeof(block));
}

/* ---- */

int same_bytes(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    unsigned differ = 0;
    for (size_t i = 0; i < n; i++)
        differ |= x[i] ^ y[i];
    return !differ;
}

void wipe(void *p, size_t n)
{
    memset(p, 0, n);
    __asm__ volatile ("" : : "r"(p) : "memory");
}
