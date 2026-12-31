#ifndef RANDOM_H
#define RANDOM_H

#include <stdint.h>

/*
 * Numbers that nobody can guess, for what others on the network must not know:
 * the keys of an encrypted connection above all. They come from the moments at
 * which interrupts arrive, counted in CPU clocks, from how long the hardware
 * takes to answer, and from the CPU itself if it has some to give.
 */

/* An interrupt has come; x is anything that differs. Safe in interrupts. */
void random_stir(uint32_t x);

uint32_t random_u32(void);

/* Always the same for the same a and b, until OctoOS is started again. */
uint32_t random_for(uint32_t a, uint32_t b);

#endif
