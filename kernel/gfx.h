#ifndef GFX_H
#define GFX_H

#include <stdint.h>
#include "screen.h"

/* The VGA as a picture, with a pointer on top. While that is off, vga.c has
 * it, for text. */

int gfx_there(void);            /* is there a VGA? */
void gfx_on(void);              /* all black at first, and no pointer */
/* Back to the text, as it is by now. This also works from the middle of
 * gfx_on or gfx_off, for a panic, and does no harm if there was no picture. */
void gfx_off(void);

/* Rows top to bottom - 1 of a picture. */
void gfx_show(const uint32_t *bits, int top, int bottom);

/* What the pointer looks like, or 0 to hide it, and which dot it points at.
 * The next tick draws it. */
void gfx_pointer(const struct pointer *p);
void gfx_point(int x, int y);
void gfx_tick(void);

#endif
