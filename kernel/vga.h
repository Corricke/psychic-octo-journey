#ifndef VGA_H
#define VGA_H

#include <stdint.h>

#define VGA_COLS 80
#define VGA_ROWS 25

void vga_init(void);
void vga_clear(void);
void vga_putc(char c);
void vga_tick(void);            /* from the timer interrupt */
int vga_column(void);           /* of the cursor; VGA_COLS after a full line */
int vga_wrapped(void);          /* did its text begin in a row further up? A
                                 * wider terminal is in another column then */
void vga_goes_on(int yes);      /* The row above the cursor's is full, and the
                                 * newline that is out already doesn't end
                                 * its line, or it does. The desktop copies
                                 * such rows as one line. */
int vga_partial(void);          /* is a UTF-8 character or an escape sequence
                                 * still incomplete? */
int vga_other(void);            /* is it the second screen that is shown? */
int vga_plain(void);            /* is it the first one, with the cursor and
                                 * the usual colours? */
void vga_set_color(uint8_t fg, uint8_t bg);

/* Is the text on the screen? Not while gfx.c has the VGA: then it is only
 * kept here, and vga_show(1) writes all of it. */
void vga_show(int on);

struct console_view;            /* see screen.h */
void vga_look(struct console_view *v);  /* cells and cursor */
int vga_changed(void);          /* anything of that, since then? */

#endif
