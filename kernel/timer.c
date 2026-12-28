#include "timer.h"
#include "io.h"

#define PIT_HZ   1193182
#define DIVISOR  (PIT_HZ / TIMER_HZ)
#define BIOS_DIV 0x10000        /* 18.2 Hz, as a BIOS has it */

static volatile uint32_t ticks;
static volatile uint32_t waited;        /* of these, waiting for a disk */
static volatile int waiting_now;

static void pit_start(uint32_t divisor)
{
    outb(0x43, 0x34);           /* channel 0, lo/hi, counts down to 1 */
    outb(0x40, (uint8_t)divisor);
    outb(0x40, (uint8_t)(divisor >> 8));
}

void timer_init(void)
{
    pit_start(DIVISOR);
}

void timer_tick(void)
{
    ticks++;
    if (waiting_now)
        waited++;
}

void timer_disk_waits(int on)
{
    waiting_now = on;
}

uint32_t timer_ticks(void)
{
    return ticks;
}

void timer_tone(uint32_t hz)
{
    uint8_t port = inb(0x61) & 0x0C;    /* the rest of it is only read */
    if (hz) {
        uint16_t divisor = (uint16_t)(PIT_HZ / hz);
        outb(0x43, 0xB6);       /* channel 2, lo/hi, square wave */
        outb(0x42, (uint8_t)divisor);
        outb(0x42, (uint8_t)(divisor >> 8));
        port |= 0x03;           /* let it run, and to the speaker */
    }
    outb(0x61, port);
}

/* ---- lending the timer to the BIOS -------------------------------------- */

/*
 * The CPU's own clock tells how long the BIOS had it. Counting the BIOS's
 * ticks would not do: it can keep interrupts off for longer than from one
 * to the next.
 */

static uint32_t per_tick;       /* CPU clocks in a tick, 0 until measured */
static uint64_t uncounted;      /* CPU clocks that are not in ticks yet */
static uint64_t lent_at;
static uint32_t lent_from, lent_until;  /* the last time, in ticks */
static uint64_t lent_time;      /* CPU clocks that the BIOS had in all */

/* n / d for a quotient of 32 bits, or all ones if it has more. */
static uint32_t div64(uint64_t n, uint32_t d, uint32_t *rest)
{
    uint32_t lo = (uint32_t)n, hi = (uint32_t)(n >> 32);
    *rest = 0;
    if (hi >= d)
        return 0xFFFFFFFF;
    __asm__ ("divl %2" : "+a"(lo), "+d"(hi) : "rm"(d) : "cc");
    *rest = hi;
    return lo;
}

/* How far the PIT is from its next tick. */
static uint32_t pit_left(void)
{
    outb(0x43, 0x00);           /* hold the count of channel 0 */
    uint32_t left = inb(0x40);
    left |= (uint32_t)inb(0x40) << 8;
    return left ? left : BIOS_DIV;
}

/* Is there a tick that the CPU has not been told of? */
static int tick_waiting(void)
{
    outb(0x20, 0x0A);           /* the PIC's next answer is on requests */
    return inb(0x20) & 0x01;
}

/* Read both clocks at the same time. Something can come in between, so
 * take the closest of several pairs. */
static uint32_t read_both(uint32_t *tsc)
{
    uint32_t left = 0, best = 0xFFFFFFFF;
    *tsc = 0;
    for (int i = 0; i < 5; i++) {
        uint32_t before = (uint32_t)rdtsc();
        uint32_t l = pit_left();
        uint32_t took = (uint32_t)rdtsc() - before;
        if (took < best) {
            best = took;
            left = l;
            *tsc = before;
        }
    }
    return left;
}

uint32_t timer_us(void)
{
    static uint32_t last;
    uint32_t flags = irq_save(), rest, left;
    int waiting;
    /* In a virtual machine the count can begin anew a moment before there is
     * a tick to be seen. Wait for that, but no longer than 0.3 ms. */
    do {
        left = pit_left();
        waiting = tick_waiting();
    } while (!waiting && left > DIVISOR - DIVISOR / 32);
    uint32_t now = ticks, past = left < DIVISOR ? DIVISOR - left : 0;
    if (per_tick)               /* what the last loan has left over */
        past += div64(uncounted * DIVISOR, per_tick, &rest);
    irq_restore(flags);

    if (waiting && left > DIVISOR / 2)
        now++;                  /* it began anew before it was read */
    uint32_t us = now * (1000000 / TIMER_HZ) +
                  past * (1000000 / TIMER_HZ) / DIVISOR;
    /* The tick can be later than that. But TCP needs a higher number every
     * time, not even the same one. (If it is lower by more than a second,
     * that comes from a long pause.) */
    while (last - us < 1000000)
        us += 1000000 / TIMER_HZ;
    return last = us;
}

/* CPU clocks in a tick, measured for as long as one takes. */
static uint32_t measure(void)
{
    uint32_t start, end, rest;
    pit_start(BIOS_DIV);
    uint32_t left = read_both(&start);
    while (left - pit_left() < DIVISOR)
        ;
    uint32_t went = left - read_both(&end);
    return div64((uint64_t)(end - start) * DIVISOR, went ? went : 1, &rest);
}

void timer_measure(void)
{
    uint32_t flags = irq_save();
    timer_lend();
    uint32_t last = 0, now = measure();
    for (int i = 0; i < 20 && now - last + now / 256 > now / 128; i++) {
        last = now;
        now = measure();        /* until two agree */
    }
    per_tick = now;
    timer_take_back();
    irq_restore(flags);
}

void timer_lend(void)
{
    uint32_t rest;
    /* The BIOS would take a tick that is waiting for one of its own. */
    while (tick_waiting())
        __asm__ volatile ("sti; nop; cli");
    uncounted += div64((uint64_t)per_tick * (DIVISOR - pit_left()), DIVISOR,
                       &rest);
    lent_from = ticks;
    lent_at = rdtsc();
    pit_start(BIOS_DIV);
}

void timer_take_back(void)
{
    /* In this order: the PIT counts from when it is started, and in a
     * virtual machine that takes long enough to add up. */
    uint64_t lent = rdtsc() - lent_at;
    pit_start(DIVISOR);
    uint32_t rest, n = div64(uncounted + lent, per_tick, &rest);
    uncounted = rest;
    if (n == 0xFFFFFFFF)        /* somebody has changed the clock */
        return;
    lent_time += lent;
    if (!n)
        return;
    lent_until = ticks + n;
    ticks += n - 1;
    /* The last one is the interrupt's, with all that is to be done at every
     * tick. It might not come by itself for as long as a program keeps the
     * disk busy, since the PIT starts anew every time. */
    if (!tick_waiting())
        __asm__ volatile ("int $32" : : : "memory");
}

uint32_t timer_own(void)
{
    uint32_t rest;
    uint32_t lent = per_tick ? div64(lent_time, per_tick, &rest) : 0;
    return ticks - waited - lent;
}

uint32_t timer_arrival(void)
{
    return ticks == lent_until ? lent_from : ticks;
}
