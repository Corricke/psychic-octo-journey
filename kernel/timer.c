#include "timer.h"
#include "io.h"

#define DIVISOR (1193182 / TIMER_HZ)

static volatile uint32_t ticks;

void timer_init(void)
{
    uint16_t divisor = DIVISOR;
    outb(0x43, 0x36);           /* channel 0, lo/hi, square wave */
    outb(0x40, (uint8_t)divisor);
    outb(0x40, (uint8_t)(divisor >> 8));
}

void timer_tick(void)
{
    ticks++;
}

uint32_t timer_ticks(void)
{
    return ticks;
}

/* Making a square wave, the PIT counts down twice in every tick, in steps
 * of two, first with its output high and then with it low. */
uint32_t timer_us(void)
{
    uint32_t flags = irq_save();
    outb(0x43, 0xC2);           /* keep channel 0's status and count */
    int high = inb(0x40) & 0x80;
    uint32_t count = inb(0x40);
    count |= (uint32_t)inb(0x40) << 8;
    outb(0x20, 0x0A);           /* is the next tick waiting to be counted? */
    int waiting = inb(0x20) & 1;
    uint32_t now = ticks;
    irq_restore(flags);

    uint32_t past = count < DIVISOR ? (DIVISOR - count) / 2 : 0;
    if (waiting && high)
        now++;
    if (!high)
        past += DIVISOR / 2;
    return now * (1000000 / TIMER_HZ) + past * (1000000 / TIMER_HZ) / DIVISOR;
}
