#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>

#define TIMER_HZ 100

void timer_init(void);
void timer_tick(void);
uint32_t timer_ticks(void);

/* While the BIOS runs, it has the timer, at the rate that it expects. The
 * time it took is added to the ticks afterwards. Call timer_measure once
 * before, and the others with interrupts disabled. */
void timer_measure(void);
void timer_lend(void);
void timer_take_back(void);

/* When did the input come that is there now? What is found right after the
 * BIOS has had the machine can be as old as the beginning of that. */
uint32_t timer_arrival(void);

#endif
