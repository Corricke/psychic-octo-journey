#include <stdint.h>
#include "mouse.h"
#include "idt.h"
#include "io.h"
#include "keyboard.h"
#include "screen.h"
#include "timer.h"

/* ---- the controller ----------------------------------------------------- */

#define DATA    0x60
#define STATUS  0x64            /* to read; commands are written there */

#define ST_THERE 0x01           /* a byte is waiting in DATA */
#define ST_BUSY  0x02           /* it hasn't taken the last one from us */
#define ST_MOUSE 0x20           /* the byte is from the mouse */

#define CMD_GET_CONFIG 0x20
#define CMD_SET_CONFIG 0x60
#define CMD_TO_MOUSE   0xD4     /* the next byte is for it */
#define CMD_MOUSE_OFF  0xA7
#define CMD_KEYS_OFF   0xAD     /* the keyboard has to wait, */
#define CMD_KEYS_ON    0xAE     /* and goes on */

#define CONFIG_MOUSE_IRQ 0x02
#define CONFIG_KEYS_OFF  0x10
#define CONFIG_MOUSE_OFF 0x20

/* What the mouse understands. It says ACK to each. */
#define SET_DEFAULTS 0xF6       /* 100 packets a second, and no sending yet */
#define SEND         0xF4
#define DONT_SEND    0xF5
#define ACK          0xFA

#define PATIENCE 5              /* ticks. A mouse has 25 ms for its answer */

static volatile int listening;  /* there is a mouse, and somebody wants it */
static uint8_t old_config;

static void mouse_byte(uint8_t b);

/* Take the byte that is waiting, and see to it that nobody's is lost.
 * Without a second port, the bit for the mouse means something else. */
static uint8_t take(uint8_t status)
{
    uint32_t flags = irq_save();
    uint8_t b = inb(DATA);
    if (!(status & ST_MOUSE))
        keyboard_byte(b);
    irq_restore(flags);
    return b;
}

void ps2_irq(void)
{
    uint8_t status;
    /* The interrupt may be for a byte that mouse_on has taken already. And
     * more than one can be waiting, if it took a while to get here. */
    for (int i = 0; i < 16 && (status = inb(STATUS)) & ST_THERE; i++) {
        if (listening && status & ST_MOUSE)
            mouse_byte(inb(DATA));
        else
            take(status & (uint8_t)~ST_MOUSE);
    }
}

/* The rest is with interrupts, but without those of keyboard and mouse. */

/* Wait until it has done what it was told. */
static void settle(void)
{
    uint32_t start = timer_ticks();
    while (inb(STATUS) & ST_BUSY && timer_ticks() - start <= PATIENCE)
        ;
}

static void put(uint16_t port, uint8_t b)
{
    settle();
    outb(port, b);
}

/* Wait for something to read, but not for long after this moment. Returns
 * the status, or 0 if nothing comes. */
static uint8_t wait(uint32_t start)
{
    uint8_t status;
    while (!((status = inb(STATUS)) & ST_THERE))
        if (timer_ticks() - start > PATIENCE)
            return 0;
    return status;
}

/* Take all that is there. */
static void drain(void)
{
    uint8_t status;
    settle();                   /* until then, more can come */
    for (int i = 0; i < 64 && (status = inb(STATUS)) & ST_THERE; i++)
        take(status);
}

/* Tell the mouse something. 0 if it has understood, -1 if there is none. */
static int tell(uint8_t b)
{
    uint8_t status;
    put(STATUS, CMD_TO_MOUSE);
    put(DATA, b);
    uint32_t start = timer_ticks();
    while ((status = wait(start)))      /* or keys, or the rest of a packet */
        if (take(status) == ACK && status & ST_MOUSE)
            return 0;
    return -1;
}

static void set_config(uint8_t config)
{
    put(STATUS, CMD_SET_CONFIG);
    put(DATA, config);
    drain();
}

static int find_mouse(void)
{
    /* The answer to this looks like something from the keyboard, so have
     * that wait meanwhile. It keeps what is typed. The mouse may be on as
     * well, if the BIOS has used it. */
    put(STATUS, CMD_MOUSE_OFF);
    put(STATUS, CMD_KEYS_OFF);
    drain();
    put(STATUS, CMD_GET_CONFIG);
    if (!wait(timer_ticks())) {
        put(STATUS, CMD_KEYS_ON);
        return -1;
    }
    /* Later the mouse stays off in any case. Nobody would take what it says
     * then, and no key could get past that. */
    old_config = (inb(DATA) & (uint8_t)~CONFIG_KEYS_OFF) | CONFIG_MOUSE_OFF;
    set_config((old_config | CONFIG_MOUSE_IRQ) & (uint8_t)~CONFIG_MOUSE_OFF);
    if (tell(SET_DEFAULTS) == 0 && tell(SEND) == 0)
        return 0;
    set_config(old_config);
    return -1;
}

/* ---- the mouse ---------------------------------------------------------- */

static uint8_t packet[3];
static int have;                /* bytes of it so far */
static uint32_t last;           /* when the last one came */

static int host_poll(int *dx);

/* How far has it gone? A 9-bit number, and a bit for more than that. */
static int distance(uint8_t low, int negative, int too_far)
{
    if (too_far)
        return negative ? -255 : 255;
    return low - (negative ? 256 : 0);
}

static void mouse_byte(uint8_t b)
{
    /* The bytes of a packet come within 5 ms, but a virtual machine can
     * stand still in between. After a much longer pause, or if the first one
     * can't be one, some have been lost: start again. (Those that wait while
     * the BIOS has the machine are not late.) The two highest bits are for
     * more than 255 dots both ways at once. A small step back, such as 0xFE,
     * has them as well, and is what comes instead of a first byte then. */
    if ((int32_t)(timer_arrival() - last) > TIMER_HZ / 4)
        have = 0;
    last = timer_ticks();
    if (!have && (!(b & 0x08) || (b & 0xC0) == 0xC0))
        return;
    packet[have++] = b;
    if (have < 3)
        return;
    have = 0;

    int dx = distance(packet[1], packet[0] & 0x10, packet[0] & 0x40);
    int dy = distance(packet[2], packet[0] & 0x20, packet[0] & 0x80);
    int from_host = host_poll(&dx);
    screen_push(dx, -dy);
    if (!from_host)
        screen_buttons(MOUSE_PS2, packet[0] & 3);
}

/* ---- the pointer of the computer around a virtual machine --------------- */

/*
 * QEMU and VMware can say where the pointer is in their window, through a
 * port of their own: a number goes in and out in every register. So it needs
 * no "grabbing" there. This is only looked for in a virtual machine: on a
 * real one, anything could have that port.
 *
 * Whenever something is to be fetched there, QEMU also has the PS/2 mouse
 * send a packet, for the interrupt. It says that the mouse has moved by one
 * dot to the right.
 */
#define HOST_MAGIC   0x564D5868
#define HOST_PORT    0x5658
#define HOST_VERSION 10
#define HOST_DATA    39
#define HOST_STATUS  40         /* how many numbers wait there */
#define HOST_COMMAND 41

#define HOST_START   0x45414552
#define HOST_STOP    0x000000F5
#define HOST_WHERE   0x53424152 /* tell where it is, not how far it went */
#define HOST_KNOWN   0x3442554A

static int host;                /* it is there */
static uint32_t host_x, host_y; /* what it said last */
static int host_steps;          /* dots to the right that mean nothing */

struct answer { uint32_t a, b, c, d; };

static struct answer ask_host(uint32_t what, uint32_t arg)
{
    struct answer r;
    __asm__ volatile ("inl %%dx, %%eax"
                      : "=a"(r.a), "=b"(r.b), "=c"(r.c), "=d"(r.d)
                      : "a"(HOST_MAGIC), "b"(arg), "c"(what), "d"(HOST_PORT));
    return r;
}

static void host_start(void)
{
    uint32_t eax = 1, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (!(ecx >> 31) || ask_host(HOST_VERSION, 0).b != HOST_MAGIC)
        return;
    ask_host(HOST_COMMAND, HOST_START);
    if (!(ask_host(HOST_STATUS, 0).a & 0xFFFF) ||
        ask_host(HOST_DATA, 1).a != HOST_KNOWN)
        return;
    ask_host(HOST_COMMAND, HOST_WHERE);
    host_x = host_y = 0;
    host_steps = 0;
    host = 1;
}

/* From 0 to 0xFFFF for the whole width or height, to dots. */
static int to_dots(uint32_t v, int size)
{
    return (int)((v * (uint32_t)size + 0x8000) >> 16);
}

/* Fetch what is there. *dx is how far the PS/2 mouse says that it has gone
 * to the right: leave what is true of that. Returns 1 if the packet came only
 * for this. Then its buttons mean nothing either: they can be from before. */
static int host_poll(int *dx)
{
    if (!host)
        return 0;
    while ((ask_host(HOST_STATUS, 0).a & 0xFFFF) >= 4) {
        struct answer r = ask_host(HOST_DATA, 4);
        /* A button alone comes with the place from before, and the PS/2
         * mouse can have moved it since. */
        if (r.b != host_x || r.c != host_y)
            screen_point(to_dots(r.b, SCREEN_W), to_dots(r.c, SCREEN_H));
        host_x = r.b;
        host_y = r.c;
        screen_buttons(MOUSE_HOST, (r.a >> 5 & 1) | (r.a >> 3 & 2));
        host_steps++;
    }
    int steps = *dx < 0 ? 0 : *dx < host_steps ? *dx : host_steps;
    host_steps -= steps;
    *dx -= steps;
    return steps > 0;
}

/* ---- on and off --------------------------------------------------------- */

void mouse_on(void)
{
    if (inb(STATUS) == 0xFF)    /* there is no controller */
        return;
    irq_ignore(1);
    have = 0;
    listening = find_mouse() == 0;
    if (listening) {
        host_start();
        irq_listen(12, ps2_irq);
    }
    irq_listen(1, ps2_irq);
}

void mouse_off(void)
{
    if (!listening)
        return;
    irq_ignore(1);
    irq_ignore(12);
    if (host)
        ask_host(HOST_COMMAND, HOST_STOP);
    host = 0;
    tell(DONT_SEND);
    set_config(old_config);
    listening = 0;
    irq_listen(1, ps2_irq);
}
