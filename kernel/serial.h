#ifndef SERIAL_H
#define SERIAL_H

#define COM1 0x3F8

/* COM1. Without one, output goes nowhere and there is no input. */

void serial_init(void);
void serial_putc(char c);
void serial_irq(void);          /* pass received bytes to the console, and
                                 * let the other side wait if it gets full */
void serial_hold(int on);       /* ask the other side to wait, or go on */

#endif
