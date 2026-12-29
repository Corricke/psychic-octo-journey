#ifndef MOUSE_H
#define MOUSE_H

/* The PS/2 controller has the keyboard and the mouse, and one place where
 * the next byte of either waits. This is for the interrupts of both. */
void ps2_irq(void);

/* While a program has the screen as a picture, the mouse tells screen.c
 * where it goes. Without one, nothing happens. */
void mouse_on(void);
void mouse_off(void);

#endif
