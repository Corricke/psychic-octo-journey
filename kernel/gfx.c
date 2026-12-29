#include "gfx.h"
#include "io.h"
#include "string.h"
#include "vga.h"

/* ---- the mode ------------------------------------------------------------ */

/* The VGA's registers, in groups: a port for the number of one, and the
 * next for its value. The attributes have the same port for both. */
#define MISC   0x3C2            /* to write; it is read from here: */
#define MISC_R 0x3CC
#define SEQ    0x3C4
#define GRAPH  0x3CE
#define CRTC   0x3D4
#define ATTR   0x3C0            /* and to read from the next one */
#define STATUS 0x3DA            /* reading it makes ATTR expect a number */

#define DARK    0x20            /* in SEQ 1: show nothing */
#define PROTECT 0x80            /* in CRTC 0x11: 0 to 7 can't be written */
#define SHOW    0x20            /* with the number for ATTR: the palette is
                                 * not being changed */

struct registers {
    uint8_t misc, seq[5], crtc[25], graph[9], attr[21];
};

/*
 * 512x342 dots, as the first Macintosh had. For the monitor it is 640x480
 * at 60 Hz, which every one can show: 800 dots of 25.175 MHz in a line, 525
 * lines, and both sync pulses negative. There are 64 characters of 8 dots in
 * place of 80, and fewer lines. The pulses are 8 characters and 69 lines
 * earlier than usual, so that this is in the middle.
 *
 * It is mode 11h apart from that: one bit for a dot, in plane 0. Nothing is
 * written to the others, where the text has its colours and its font.
 */
static const struct registers picture_mode = {
    .misc  = 0xE3,
    .seq   = { 0x03, 0x01, 0x01, 0x00, 0x06 },
    .crtc  = { 0x5F, 0x3F, 0x40, 0x82, 0x4C, 0x98, 0x0B, 0x3E,
               0x00, 0x40, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00,
               0xA5, 0x87, 0x55, 0x20, 0x00, 0xA2, 0xBF, 0xC3, 0xFF },
    .graph = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x0F, 0xFF },
    .attr  = { [0x10] = 0x01, [0x12] = 0x01 },
};

static struct registers text_mode;      /* as it was, from CHANGING on */
static volatile enum { TEXT, SAVING, CHANGING, ON } state;

static void set(uint16_t port, int number, uint8_t value)
{
    outb(port, (uint8_t)number);
    outb(port + 1, value);
}

static uint8_t get(uint16_t port, int number)
{
    outb(port, (uint8_t)number);
    return inb(port + 1);
}

int gfx_there(void)
{
    /* Bit 0 is clear if it is on a monochrome monitor, with other ports. An
     * EGA can't read its registers. */
    uint8_t misc = inb(MISC_R);
    if (misc == 0xFF || !(misc & 1))
        return 0;
    uint8_t old = get(GRAPH, 8);
    set(GRAPH, 8, 0x5A);
    int there = get(GRAPH, 8) == 0x5A;
    set(GRAPH, 8, old);
    return there;
}

static void save_mode(struct registers *r)
{
    r->misc = inb(MISC_R);
    for (int i = 0; i < 5; i++)
        r->seq[i] = get(SEQ, i);
    for (int i = 0; i < 25; i++)
        r->crtc[i] = get(CRTC, i);
    for (int i = 0; i < 9; i++)
        r->graph[i] = get(GRAPH, i);
    for (int i = 0; i < 21; i++) {
        inb(STATUS);
        outb(ATTR, (uint8_t)i);
        r->attr[i] = inb(ATTR + 1);
    }
    inb(STATUS);
    outb(ATTR, SHOW);
}

/* The screen stays dark until light(): the memory doesn't fit yet. */
static void set_mode(const struct registers *r)
{
    set(SEQ, 0, 0x01);          /* halt it while its clock changes */
    set(SEQ, 1, r->seq[1] | DARK);
    outb(MISC, r->misc);
    for (int i = 2; i < 5; i++)
        set(SEQ, i, r->seq[i]);
    set(SEQ, 0, r->seq[0]);

    set(CRTC, 0x11, r->crtc[0x11] & (uint8_t)~PROTECT);
    for (int i = 0; i < 25; i++)
        set(CRTC, i, r->crtc[i]);
    for (int i = 0; i < 9; i++)
        set(GRAPH, i, r->graph[i]);
    inb(STATUS);
    for (int i = 0; i < 21; i++) {
        outb(ATTR, (uint8_t)i);
        outb(ATTR, r->attr[i]);
    }
    outb(ATTR, SHOW);
}

static void light(const struct registers *r)
{
    set(SEQ, 1, r->seq[1]);
}

/* ---- the picture --------------------------------------------------------- */

#define WORDS (SCREEN_PITCH / 4)        /* in a row, of 32 dots */

/* Writing there is slow, in a virtual machine very slow, and reading as
 * well. So this has what the program wants to be seen, and only words that
 * change are written. */
static volatile uint32_t (*const vmem)[WORDS] =
    (volatile uint32_t (*)[WORDS])0xA0000;
static uint32_t picture[SCREEN_H][WORDS];

/* The pointer, as it should be and as it is on the screen. */
static struct sprite {
    struct pointer p;
    int x, y;                   /* where it points */
    int shown;
} wanted, drawn;
static volatile int moved;      /* they differ */

/* The dots of a word as they are on the screen, if the pointer is at s. The
 * first byte is at the left, so the numbers are turned round. */
static uint32_t dots(const struct sprite *s, int y, int w)
{
    uint32_t v = picture[y][w];
    int row = y - (s->y - s->p.hot_y);
    int shift = s->x - s->p.hot_x - w * 32;
    if (!s->shown || row < 0 || row >= 16 || shift <= -16 || shift >= 32)
        return v;
    uint32_t bits = (uint32_t)s->p.bits[row] << 16;
    uint32_t mask = (uint32_t)s->p.mask[row] << 16;
    bits = shift < 0 ? bits << -shift : bits >> shift;
    mask = shift < 0 ? mask << -shift : mask >> shift;
    v = __builtin_bswap32(v);
    return __builtin_bswap32((v & ~mask) | (bits & mask));
}

void gfx_show(const uint32_t *bits, int top, int bottom)
{
    const uint32_t *in = bits + top * WORDS;
    for (int y = top; y < bottom; y++)
        for (int w = 0; w < WORDS; w++, in++) {
            if (picture[y][w] == *in)
                continue;
            /* The pointer can move at any tick. */
            uint32_t flags = irq_save();
            picture[y][w] = *in;
            vmem[y][w] = dots(&drawn, y, w);
            irq_restore(flags);
        }
}

static int min(int a, int b)
{
    return a < b ? a : b;
}

static int max(int a, int b)
{
    return a > b ? a : b;
}

/* Every word goes straight from what it was to what it is to be, so there
 * is no moment without a pointer, and it doesn't flicker. */
void gfx_tick(void)
{
    if (state != ON || !moved)
        return;
    int top = min(drawn.y - drawn.p.hot_y, wanted.y - wanted.p.hot_y);
    int bottom = max(drawn.y - drawn.p.hot_y, wanted.y - wanted.p.hot_y) + 16;
    int left = min(drawn.x - drawn.p.hot_x, wanted.x - wanted.p.hot_x);
    int right = max(drawn.x - drawn.p.hot_x, wanted.x - wanted.p.hot_x) + 16;

    for (int y = max(top, 0); y < min(bottom, SCREEN_H); y++)
        for (int w = max(left, 0) / 32; w * 32 < min(right, SCREEN_W); w++) {
            uint32_t v = dots(&wanted, y, w);
            if (v != dots(&drawn, y, w))
                vmem[y][w] = v;
        }
    drawn = wanted;
    moved = 0;
}

void gfx_pointer(const struct pointer *p)
{
    uint32_t flags = irq_save();
    wanted.shown = p != 0;
    if (p) {
        wanted.p = *p;          /* or it could be anywhere */
        wanted.p.hot_x = max(0, min(p->hot_x, 15));
        wanted.p.hot_y = max(0, min(p->hot_y, 15));
    }
    moved = 1;
    irq_restore(flags);
}

void gfx_point(int x, int y)
{
    uint32_t flags = irq_save();
    wanted.x = x;
    wanted.y = y;
    moved = 1;
    irq_restore(flags);
}

/* ---- to and fro ---------------------------------------------------------- */

void gfx_on(void)
{
    struct registers r = picture_mode;

    vga_show(0);                /* it uses the ports, too, at every tick */
    state = SAVING;
    save_mode(&text_mode);
    state = CHANGING;
    /* Black and white are as in the text, and a 1 is black. */
    r.attr[0] = text_mode.attr[15];
    r.attr[1] = r.attr[0x11] = text_mode.attr[0];
    r.attr[0x14] = text_mode.attr[0x14];

    memset(&wanted, 0, sizeof(wanted));
    drawn = wanted;
    memset(picture, 0xFF, sizeof(picture));
    set_mode(&r);
    for (int y = 0; y < SCREEN_H; y++)
        for (int w = 0; w < WORDS; w++)
            vmem[y][w] = picture[y][w];
    light(&r);
    state = ON;
}

void gfx_off(void)
{
    if (state == TEXT)
        return;
    if (state == SAVING) {      /* only in a panic */
        inb(STATUS);
        outb(ATTR, SHOW);
        vga_show(1);
    } else {
        state = CHANGING;       /* the pointer stays away */
        set_mode(&text_mode);
        vga_show(1);
        light(&text_mode);
    }
    state = TEXT;
}
