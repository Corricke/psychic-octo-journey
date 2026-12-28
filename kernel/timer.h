#ifndef TIMER_H
#define TIMER_H

#include <stdint.h>

#define TIMER_HZ 100

void timer_init(void);
void timer_tick(void);
uint32_t timer_ticks(void);

/* The PC speaker hangs on the same chip. */
#define TONE_MIN 20             /* Hz; the chip can't go below 19 */
#define TONE_MAX 20000
void timer_tone(uint32_t hz);   /* until the next call; 0 for silence */

#endif
