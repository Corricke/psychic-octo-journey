#include "timer.h"
#include "io.h"

static volatile uint32_t ticks;

#define PIT_HZ 1193182

void timer_init(void)
{
    uint16_t divisor = PIT_HZ / TIMER_HZ;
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
