#include "serial.h"
#include "io.h"
#include "console.h"

#define COM1 0x3F8

static int present;
static int held;                /* RTS is off */
static int fifo = 1;            /* bytes an empty transmitter has room for */

void serial_init(void)
{
    /* Without a UART the port reads as all ones, forever. */
    if (inb(COM1 + 5) == 0xFF)
        return;
    present = 1;

    /* Anything that arrived before init would be discarded by the FIFO
     * reset below -- hand it to the console buffer first. */
    serial_irq();

    outb(COM1 + 1, 0x00);       /* disable interrupts during setup */
    outb(COM1 + 3, 0x80);       /* DLAB on */
    outb(COM1 + 0, 0x01);       /* divisor 1 -> 115200 baud */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);       /* 8N1, DLAB off */
    outb(COM1 + 2, 0xC7);       /* FIFO on, clear, 14-byte threshold */
    if ((inb(COM1 + 2) & 0xC0) == 0xC0)
        fifo = 16;              /* a 16550A, not something older */
    outb(COM1 + 4, 0x0B);       /* DTR + RTS + OUT2 (OUT2 gates the IRQ) */
    outb(COM1 + 1, 0x01);       /* interrupt on received data */
}

void serial_putc(char c)
{
    static int room;
    if (!present)
        return;
    if (c == '\n')
        serial_putc('\r');
    if (!room) {
        while (!(inb(COM1 + 5) & 0x20))
            ;
        room = fifo;
    }
    outb(COM1, (uint8_t)c);
    room--;
}

void serial_irq(void)
{
    static char last;
    /* What there is no room for stays in the UART. console.c comes back
     * for it, and a good terminal program waits. */
    while (present && console_room() && (inb(COM1 + 5) & 0x01)) {
        char c = (char)inb(COM1);
        if (c != '\n' || last != '\r')  /* CR LF is one Enter */
            console_input(c);
        last = c;
    }
    serial_hold(console_room() < SPARE_ROOM);
}

/* A real line doesn't wait: what doesn't fit into the UART is lost. But a
 * terminal program with hardware flow control stops without RTS. It may still
 * send what its own UART has, up to 16 bytes, or more with a USB adapter. */
void serial_hold(int on)
{
    if (present && on != held)
        outb(COM1 + 4, on ? 0x09 : 0x0B);
    held = on;
}
