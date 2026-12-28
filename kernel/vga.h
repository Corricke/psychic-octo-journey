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
int vga_partial(void);          /* is a UTF-8 character still incomplete? */
int vga_other(void);            /* is it the second screen that is shown? */
int utf8_rest(uint8_t c);       /* how many bytes follow the first one, c */
void vga_set_color(uint8_t fg, uint8_t bg);

#endif
