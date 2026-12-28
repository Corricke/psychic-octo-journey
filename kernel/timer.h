#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>

#define TIMER_HZ 100

void timer_init(void);
void timer_tick(void);
uint32_t timer_ticks(void);
/* Microseconds. More with every call, but it starts again after 71 minutes. */
uint32_t timer_us(void);

/* The PC speaker hangs on the same chip. */
#define TONE_MIN 20             /* Hz; the chip can't go below 19 */
#define TONE_MAX 20000
void timer_tone(uint32_t hz);   /* until the next call; 0 for silence */

/* While the BIOS runs, it has the timer, at the rate that it expects. The
 * time it took is added to the ticks afterwards. Call timer_measure once
 * before, and the others with interrupts disabled. */
void timer_measure(void);
void timer_lend(void);
void timer_take_back(void);

/* When did the input come that is there now? What is found right after the
 * BIOS has had the machine can be as old as the beginning of that. */
uint32_t timer_arrival(void);

/* Ticks without those in which no program could run, because the BIOS had
 * the machine or the kernel waited for a disk. It can go back by one, so
 * look at the sign of a difference. */
uint32_t timer_own(void);
void timer_disk_waits(int on);

#endif
