#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdint.h>

/* What the keyboard has sent. With interrupts disabled. */
void keyboard_byte(uint8_t scancode);
int keyboard_mods(void);        /* the MOD_ keys (screen.h) that are down */

/* Use the layout of that name, like "de"; -1 if there is none. */
int keyboard_set(const char *name);
/* Or the one of that number, see below; less than 0 changes nothing. Returns
 * the number of the one in use, or -1 if there is none of that number. */
int keyboard_use(int i);

/* The layouts one after the other: returns the name of number i and what
 * country it is for, or 0 after the last. *used: is it the one in use? */
const char *keyboard_layout(int i, const char **country, int *used);

#endif
