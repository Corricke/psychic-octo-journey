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

/* ChaCha20: 16 numbers from the key and the pool that say nothing about
 * either. Half of them are the next key, so that the numbers handed out
 * can't be found out later. */
static void refill(void)
{
    uint32_t in[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };
    uint32_t s[16];

    uint32_t flags = irq_save();
    random_stir(left);
    for (int i = 0; i < 8; i++) {
        in[4 + i] = key[i] ^ pool[i];
        in[12 + i % 4] += pool[i] ^ stirred;
    }
    irq_restore(flags);

    memcpy(s, in, sizeof(s));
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
    for (int i = 0; i < 8; i++) {
        key[i] = s[i] + in[i];
        ready[i] = s[8 + i] + in[8 + i];
    }
    left = 8;
}

uint32_t random_u32(void)
{
    if (!left)
        refill();
    return ready[--left];
}
