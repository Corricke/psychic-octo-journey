#ifndef UTF8_H
#define UTF8_H

#include <stdint.h>

/*
 * Text is in UTF-8, where characters outside ASCII take 2 to 4 bytes. The
 * programs use this file too.
 */

/* How many bytes follow the first one, c. */
int utf8_rest(uint8_t c);

/* Read the character at s, where at least one byte and at most max are to
 * be had. Returns how many it takes, or 0 if this isn't UTF-8. Never looks
 * past a NUL. */
int utf8_get(const char *s, uint32_t max, uint32_t *c);

/* Write a character, up to 4 bytes. Returns how many. */
int utf8_put(uint32_t c, char *out);

/* How many characters there are in a string. */
int utf8_count(const char *s);

/* Some editors put a mark at the start of a text in UTF-8. How many bytes does
 * it take? 0 if there is none. */
int utf8_mark(const char *s, uint32_t size);

/*
 * Can this character be typed, be part of a file's name, and be edited?
 * That is so for the Latin, Greek, Cyrillic, Armenian and Georgian scripts
 * and many signs. These take exactly one column on a terminal, unless it is
 * set up for old Chinese or Japanese programs. Others are wide (Chinese,
 * emoji), go on top of the one before (accents that come on their own), or
 * run from right to left.
 */
int utf8_plain(uint32_t c);

/*
 * The small letter that belongs to a capital one; the same for all others.
 * Two characters are the same but for their case if this makes them equal.
 * It takes the same number of bytes. The rules are those of Windows, as far
 * as utf8_plain goes: the two sigmas are one letter, but letters that only
 * have a capital in common with others are not the same, such as the i
 * without a dot, nor is there a capital sharp s.
 */
uint32_t utf8_small(uint32_t c);
uint32_t utf8_capital(uint32_t c);      /* and the other way round */

#endif
