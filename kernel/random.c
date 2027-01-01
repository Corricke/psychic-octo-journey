#include "random.h"
#include "io.h"
#include "rtc.h"
#include "string.h"

#define SAMPLES 8

/* What nobody knows. Everything that is stirred in changes all of it, and all
 * numbers come from it. */
static uint32_t key[8];
static uint32_t sample[SAMPLES];        /* waiting to be mixed into it */
static uint32_t samples;
static uint32_t ready[8];               /* numbers not handed out yet */
static uint32_t left;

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

/* What the numbers in s begin with. It is added to the end of them, too. */
static void add_start(const uint32_t k[8], const uint32_t other[4],
                      uint32_t s[16])
{
    static const uint32_t words[4] = {
        0x61707865, 0x3320646E, 0x79622D32, 0x6B206574
    };
    for (int i = 0; i < 4; i++) {
        s[i] += words[i];
        s[12 + i] += other[i];
    }
    for (int i = 0; i < 8; i++)
        s[4 + i] += k[i];
}

/* ChaCha20 (RFC 8439): makes a key of 8 numbers and 4 others into 16 that say
 * nothing about the key. */
static void chacha(const uint32_t k[8], const uint32_t other[4],
                   uint32_t s[16])
{
    memset(s, 0, 16 * sizeof(*s));
    add_start(k, other, s);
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
    add_start(k, other, s);
}

/* With interrupts off: the samples go into the key. The first half of what
 * comes out is the next key: nobody who learns that finds out the one before,
 * nor what it was used for. The other half is `numbers`, if that isn't null. */
static void mix(const uint32_t other[4], uint32_t *numbers)
{
    uint32_t out[16];

    for (int i = 0; i < SAMPLES; i++)
        key[i] ^= sample[i];
    chacha(key, other, out);
    memcpy(key, out, sizeof(key));
    if (numbers)
        memcpy(numbers, out + 8, 8 * sizeof(*numbers));
    samples = 0;
    memset(out, 0, sizeof(out));        /* no copy stays on the stack: the */
    __asm__ volatile ("" : : "r"(out) : "memory");  /* compiler can't know why */
}

static void add(uint32_t x)
{
    static const uint32_t none[4];

    uint32_t flags = irq_save();
    sample[samples++] = x;
    if (samples == SAMPLES)
        mix(none, 0);
    irq_restore(flags);
}

void random_stir(uint32_t x)
{
    add((uint32_t)rdtsc() ^ rotate(x, 16));
}

/*
 * Before the first number. In QEMU there have been a hundred interrupts by
 * then, and somebody who knows when each of them was due still has to guess
 * more than ten bits of the clock at which it came. That is plenty. But another
 * computer may be a quieter one, so here is a second reason: how long a port
 * takes to answer is never quite the same. The CPU and what it waits for have
 * clocks of their own, and in a virtual machine it is a program that answers.
 * One such time was worth 2 bits usually, and 0.4 on the quietest of 20 starts,
 * so this takes many of them. No test can see whether this is done: the numbers
 * look the same without it.
 */
#define CHANGES 1024
#define PATIENCE 8192

static void gather(void)
{
    struct datetime t;
    uint32_t last = 0, changes = 0;

    rtc_read(&t);               /* the least of all: another key every time */
    add((uint32_t)(t.second | t.minute << 6 | t.hour << 12 | t.day << 17));
    for (int i = 0; i < PATIENCE && changes < CHANGES; i++) {
        uint32_t before = (uint32_t)rdtsc();
        inb(0x61);
        uint32_t took = (uint32_t)rdtsc() - before;
        changes += took != last;
        last = took;
        add(took);
    }
}

/* The CPU's own random numbers, if it has some. Nobody can look into how they
 * are made, so they are only added to all others. */
static void ask_cpu(uint32_t x[4])
{
    uint32_t eax = 1, ecx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=c"(ecx) : : "ebx", "edx");
    for (int i = 0; i < 4; i++) {
        x[i] = 0;
        if (ecx & 1u << 30)     /* rdrand eax; 0 if it has none just now */
            __asm__ volatile (".byte 0x0F, 0xC7, 0xF0" : "=a"(x[i]) : : "cc");
    }
}

uint32_t random_u32(void)
{
    static int gathered;

    if (!left) {
        uint32_t other[4];
        if (!gathered)
            gather();
        gathered = 1;
        random_stir(0);
        ask_cpu(other);
        uint32_t flags = irq_save();
        mix(other, ready);
        irq_restore(flags);
        left = 8;
    }
    uint32_t x = ready[--left];
    ready[left] = 0;
    return x;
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
