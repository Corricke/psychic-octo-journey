#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>

#define TIMER_HZ 100

void timer_init(void);
void timer_tick(void);
uint32_t timer_ticks(void);
uint32_t timer_us(void);        /* microseconds; starts again after 71 min */

#endif
