#ifndef TLS_NUMBER_H
#define TLS_NUMBER_H

#include <stddef.h>
#include <stdint.h>

/*
 * Large numbers: arrays of 32-bit words, the lowest first. (Only for curve.c.)
 */
#define WORDS_CURVE 12          /* 384 bits */
#define WORDS_RSA   128         /* 4096 bits */

#endif
