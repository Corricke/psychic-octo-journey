#include "random.h"
#include "io.h"
#include "string.h"

#define POOL 8

static uint32_t pool[POOL];     /* what has been stirred in */
static uint32_t stirred;
static uint32_t key[8];
static uint32_t ready[8];       /* numbers not handed out yet */
static uint32_t left;

static uint32_t rotate(uint32_t x, int n)
{
    return x << n | x >> (32 - n);
}

/* The CPU's clock counter. Every Pentium has one, but a virtual machine
 * may hide it. */
static uint32_t clocks(void)
{
    static int have = -1;
    uint32_t eax = 1, edx;
    if (have < 0) {
        __asm__ volatile ("cpuid" : "+a"(eax), "=d"(edx) : : "ebx", "ecx");
        have = edx >> 4 & 1;
    }
    if (!have)
        return 0;
    __asm__ volatile ("rdtsc" : "=a"(eax), "=d"(edx));
    return eax ^ edx;
}

void random_stir(uint32_t x)
{
    uint32_t *p = &pool[stirred++ % POOL];
    *p = rotate(*p, 7) + (x ^ clocks());
}

static void quarter(uint32_t *s, int a, int b, int c, int d)
{
    s[a] += s[b]; s[d] = rotate(s[d] ^ s[a], 16);
    s[c] += s[d]; s[b] = rotate(s[b] ^ s[c], 12);
    s[a] += s[b]; s[d] = rotate(s[d] ^ s[a], 8);
    s[c] += s[d]; s[b] = rotate(s[b] ^ s[c], 7);
}

/* ChaCha20: makes a key of 8 numbers and 4 others into 16 that say nothing
 * about the key. */
static void chacha(const uint32_t k[8], const uint32_t other[4],
                   uint32_t out[16])
{
    uint32_t in[16] = { 0x61707865, 0x3320646E, 0x79622D32, 0x6B206574 };
    uint32_t *s = out;

    memcpy(in + 4, k, 8 * sizeof(*k));
    memcpy(in + 12, other, 4 * sizeof(*other));
    memcpy(s, in, sizeof(in));
    for (int i = 0; i < 10; i++) {
        quarter(s, 0, 4, 8, 12);
        quarter(s, 1, 5, 9, 13);
        quarter(s, 2, 6, 10, 14);
        quarter(s, 3, 7, 11, 15);
        quarter(s, 0, 5, 10, 15);
        quarter(s, 1, 6, 11, 12);
        quarter(s, 2, 7, 8, 13);
        quarter(s, 3, 4, 9, 14);
    }
    for (int i = 0; i < 16; i++)
        s[i] += in[i];
}

/* Half of what comes out is the next key, so that the numbers handed out
 * can't be found out later. */
static void refill(void)
{
    uint32_t k[8], other[4] = { 0 }, out[16];

    uint32_t flags = irq_save();
    random_stir(left);
    for (int i = 0; i < 8; i++) {
        k[i] = key[i] ^ pool[i];
        other[i % 4] += pool[i] ^ stirred;
    }
    irq_restore(flags);

    chacha(k, other, out);
    memcpy(key, out, sizeof(key));
    memcpy(ready, out + 8, sizeof(ready));
    left = 8;
}

uint32_t random_u32(void)
{
    if (!left)
        refill();
    return ready[--left];
}

uint32_t random_for(uint32_t a, uint32_t b)
{
    static uint32_t secret[8];
    static int have;
    uint32_t other[4] = { a, b }, out[16];
    for (; have < 8; have++)
        secret[have] = random_u32();
    chacha(secret, other, out);
    return out[0];
}
