#include "vga.h"
#include "io.h"
#include "screen.h"
#include "string.h"
#include "utf8.h"

static volatile uint16_t *const vmem = (uint16_t *)0xB8000;
static uint16_t cells[VGA_COLS * VGA_ROWS];     /* the same: reading vmem is
                                 * slow, very slow in a virtual machine */
static int off;                 /* gfx.c has the VGA: there are only cells */
static int cur_row, cur_col;    /* cur_col is VGA_COLS after a full line; the
                                 * wrap waits for the next character */
static int wrapped;             /* the text began in a row further up */
static uint8_t goes_on[VGA_ROWS];       /* a line does, in the next row */
static uint8_t base_attr = 0x07;        /* light grey on black */
static uint8_t attr = 0x07;     /* base_attr, or what ESC [ m made of it */

/* A full-screen program can have a second screen, from ESC [ ?1049h to l.
 * What is on the first one is kept here meanwhile. */
static uint16_t aside[VGA_COLS * VGA_ROWS];
static uint8_t aside_goes_on[VGA_ROWS];
static int aside_row, aside_col, aside_wrapped;
static int other;               /* the second one is shown */
static int hidden;              /* the cursor is, by ESC [ ?25l */
static int marks;               /* ESC [ ?2004h: around what is pasted */

/* What has happened since the last vga_look? */
static int changed;             /* a cell did */
static int cursor_then;         /* cursor_state was this */

/* What ESC 7 keeps for ESC 8. */
static int saved_row, saved_col, saved_wrapped;
static uint8_t saved_attr = 0x07;

/* Escape sequence being received: ESC [ param ; param final */
#define MAX_PARAMS 8
static enum { TEXT, GOT_ESC, IN_CSI } state;
static int param[MAX_PARAMS + 1], nparam, private;     /* + 1: overflow */

/* UTF-8 character being received: how many bytes are still to come. Its
 * first one is on the screen already, as itself, in case none do. */
static int utf8_left;
static uint32_t utf8_code;

/* What the font has for U+00A0 to U+00FF, or what comes closest. */
static const char latin1[] =
    "\377\255\233\234?\235|\025\"c\246\256\252-r-"
    "\370\361\3753'\346\024\372,1\247\257\254\253?\250"
    "AAAA\216\217\222\200E\220EEIIII"
    "D\245OOOO\231xOUUU\232Y?\341"
    "\205\240\203a\204\206\221\207\212\202\210\211\215\241\214\213"
    "?\244\225\242\223o\224\366o\227\243\226\201y?\230";

/* The other characters that it has, from 0x9E on (0 for one in latin1). */
static const uint16_t signs[] = {
    0x20A7, 0x0192, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x2310, 0, 0, 0, 0, 0, 0,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0, 0x03C4,
    0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0, 0x2265, 0x2264, 0x2320, 0x2321, 0, 0x2248,
    0, 0x2219, 0, 0x221A, 0x207F, 0, 0x25A0,
};

/* And some that texts are full of: dashes, quotes, dots and arrows. */
static const struct { uint16_t code; char shown; } near[] = {
    { 0x2013, '-' }, { 0x2014, '-' }, { 0x2018, '\'' }, { 0x2019, '\'' },
    { 0x201A, ',' }, { 0x201C, '"' }, { 0x201D, '"' }, { 0x201E, '"' },
    { 0x2022, 7 }, { 0x202F, ' ' }, { 0x2190, 27 }, { 0x2191, 24 },
    { 0x2192, 26 }, { 0x2193, 25 },
};

static void set_cell(int i, uint16_t v)
{
    if (cells[i] == v)
        return;
    cells[i] = v;
    changed = 1;
    if (!off)
        vmem[i] = v;
}

static int cursor_pos(void)
{
    int col = cur_col < VGA_COLS ? cur_col : VGA_COLS - 1;
    return cur_row * VGA_COLS + col;
}

/* Ports are slow too, so the cursor follows the text only at every tick. */
#define NOWHERE 0xFFFF
static volatile uint16_t cursor_at = NOWHERE;

void vga_tick(void)
{
    uint16_t pos = (uint16_t)cursor_pos();
    if (off || pos == cursor_at)
        return;
    cursor_at = pos;
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)pos);
}

static void show_cursor(void)
{
    uint32_t flags = irq_save();        /* vga_tick uses the ports, too */
    if (!off) {
        outb(0x3D4, 0x0A);
        outb(0x3D5, (uint8_t)((inb(0x3D5) & ~0x20) | (hidden ? 0x20 : 0)));
    }
    irq_restore(flags);
}

void vga_show(int on)
{
    off = !on;
    if (off)
        return;
    for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
        vmem[i] = cells[i];
    show_cursor();
    cursor_at = NOWHERE;
}

static int cursor_state(void)
{
    return cursor_pos() | hidden << 15;
}

int vga_changed(void)
{
    return changed || cursor_state() != cursor_then;
}

void vga_look(struct console_view *v)
{
    int pos = cursor_pos();
    memcpy(v->cells, cells, sizeof(cells));
    memcpy(v->goes_on, goes_on, sizeof(goes_on));
    v->row = pos / VGA_COLS;
    v->col = pos % VGA_COLS;
    v->cursor_shown = !hidden;
    v->marks = marks;
    changed = 0;
    cursor_then = cursor_state();
}

void vga_set_color(uint8_t fg, uint8_t bg)
{
    base_attr = attr = (uint8_t)((bg << 4) | (fg & 0x0F));
}

void vga_clear(void)
{
    uint16_t blank = (uint16_t)(attr << 8) | ' ';
    for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
        cells[i] = blank;
    vga_show(1);
    cur_row = 0;
    cur_col = 0;
    wrapped = 0;
}

static void scroll(void)
{
    int last = (VGA_ROWS - 1) * VGA_COLS;
    for (int i = 0; i < last; i++)
        set_cell(i, cells[i + VGA_COLS]);
    for (int i = last; i < last + VGA_COLS; i++)
        set_cell(i, (uint16_t)(attr << 8) | ' ');
    memmove(goes_on, goes_on + 1, VGA_ROWS - 1);
    goes_on[VGA_ROWS - 1] = 0;
    cur_row = VGA_ROWS - 1;
}

static void erase(int from, int to)
{
    for (int row = from / VGA_COLS; (row + 1) * VGA_COLS <= to; row++)
        goes_on[row] = 0;
    for (int i = from; i < to; i++)
        set_cell(i, (uint16_t)(attr << 8) | ' ');
}

static int clamp(int v, int max)
{
    return v < 0 ? 0 : v > max ? max : v;
}

/* ESC [ ... m: colours. ANSI numbers them RGB, the VGA BGR. */
static void set_graphics(void)
{
    static const uint8_t color[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

    for (int i = 0; i < nparam && i < MAX_PARAMS; i++) {
        int p = param[i];
        if (p == 0)
            attr = base_attr;
        else if (p == 1)
            attr |= 0x08;
        else if (p == 7)
            attr = (uint8_t)((attr << 4) | (attr >> 4));
        else if (p >= 30 && p <= 37)
            attr = (uint8_t)((attr & 0xF8) | color[p - 30]);
        else if (p >= 40 && p <= 47)
            attr = (uint8_t)((attr & 0x0F) | (color[p - 40] << 4));
    }
}

static void switch_screen(int second)
{
    if (second == other)
        return;
    other = second;
    if (other) {
        memcpy(aside, cells, sizeof(cells));
        memcpy(aside_goes_on, goes_on, sizeof(goes_on));
        aside_row = cur_row;
        aside_col = cur_col;
        aside_wrapped = wrapped;
        erase(0, VGA_COLS * VGA_ROWS);
    } else {
        for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
            set_cell(i, aside[i]);
        memcpy(goes_on, aside_goes_on, sizeof(goes_on));
        cur_row = aside_row;
        cur_col = aside_col;
        wrapped = aside_wrapped;
    }
}

int vga_other(void)
{
    return other;
}

int vga_plain(void)
{
    return !other && !hidden && attr == base_attr && !vga_partial();
}

static void save_cursor(void)
{
    saved_row = cur_row;
    saved_col = cur_col;
    saved_wrapped = wrapped;
    saved_attr = attr;
}

static void restore_cursor(void)
{
    cur_row = saved_row;
    cur_col = saved_col;
    wrapped = saved_wrapped;
    attr = saved_attr;
}

/* The subset of ANSI control sequences that OctoOS programs use. */
static void control(char final)
{
    if (final >= 'A' && final <= 'K')   /* these need a real position */
        cur_col = clamp(cur_col, VGA_COLS - 1);
    int pos = cur_row * VGA_COLS + cur_col;
    int n = param[0] ? param[0] : 1;

    switch (final) {
    case 'A': cur_row = clamp(cur_row - n, VGA_ROWS - 1); break;
    case 'B': cur_row = clamp(cur_row + n, VGA_ROWS - 1); break;
    case 'C': cur_col = clamp(cur_col + n, VGA_COLS - 1); break;
    case 'D': cur_col = clamp(cur_col - n, VGA_COLS - 1); break;
    case 'H':
        wrapped = 0;
        cur_row = clamp(param[0] - 1, VGA_ROWS - 1);
        cur_col = clamp(param[1] - 1, VGA_COLS - 1);
        break;
    case 'J':
        erase(param[0] ? 0 : pos, param[0] == 1 ? pos + 1
                                                : VGA_COLS * VGA_ROWS);
        break;
    case 'K':
        erase(param[0] ? pos - cur_col : pos,
              param[0] == 1 ? pos + 1 : pos - cur_col + VGA_COLS);
        break;
    case 'm':
        set_graphics();
        break;
    case 'h': case 'l':
        if (private && param[0] == 25) {
            hidden = final == 'l';
            show_cursor();
        }
        if (private && param[0] == 1049)
            switch_screen(final == 'h');
        if (private && param[0] == 2004)
            marks = final == 'h';
        break;
    }
}

/* Returns 1 if the character was part of an escape sequence. */
static int escape(char c)
{
    if (c == 27) {              /* also in the middle of another one */
        state = GOT_ESC;
        return 1;
    }
    switch (state) {
    case TEXT:
        return 0;
    case GOT_ESC:
        if (c == '7' || c == '8') {
            state = TEXT;
            if (c == '7')
                save_cursor();
            else
                restore_cursor();
            return 1;
        }
        if (c != '[') {
            state = TEXT;
            return 0;
        }
        state = IN_CSI;
        memset(param, 0, sizeof(param));
        nparam = 1;
        private = 0;
        return 1;
    case IN_CSI:
        if (c >= '0' && c <= '9') {
            int *p = &param[nparam - 1];
            if (*p < 1000)
                *p = *p * 10 + (c - '0');
        } else if (c == ';') {
            if (nparam <= MAX_PARAMS)
                nparam++;
        } else if (c == '?') {
            private = 1;
        } else {
            state = TEXT;
            if (c < '@')
                return 0;       /* malformed: treat as text */
            control(c);
        }
        return 1;
    }
    return 0;
}

/* The character of the font for one that isn't ASCII. */
static uint8_t glyph(uint32_t c)
{
    if (c - 0xA0 < sizeof(latin1) - 1)
        return (uint8_t)latin1[c - 0xA0];
    for (uint32_t i = 0; i < sizeof(signs) / sizeof(signs[0]); i++)
        if (signs[i] == c && c)
            return (uint8_t)(0x9E + i);
    for (uint32_t i = 0; i < sizeof(near) / sizeof(near[0]); i++)
        if (near[i].code == c)
            return (uint8_t)near[i].shown;
    return '?';
}

/* Text is in UTF-8: a character of several bytes gets one cell. Returns 1
 * if c was the rest of one. */
static int utf8(uint8_t c)
{
    if (utf8_left && (c & 0xC0) == 0x80) {
        utf8_code = utf8_code << 6 | (c & 0x3F);
        if (--utf8_left == 0)
            set_cell(cur_row * VGA_COLS + cur_col - 1,
                     (uint16_t)(attr << 8) | glyph(utf8_code));
        return 1;
    }
    utf8_left = utf8_rest(c);
    utf8_code = c & (0x3Fu >> utf8_left);
    return 0;
}

void vga_putc(char c)
{
    if (utf8((uint8_t)c) || escape(c))
        return;

    switch (c) {
    case '\n':
        goes_on[cur_row] = 0;
        wrapped = 0;
        cur_col = 0;
        cur_row++;
        break;
    case '\r':
        wrapped = 0;
        cur_col = 0;
        break;
    case '\b':                  /* move only; back over a wrapped line too */
        if (cur_col > 0) {
            cur_col--;
        } else if (cur_row > 0) {
            cur_row--;
            cur_col = VGA_COLS - 1;
        }
        break;
    case '\t':
        cur_col = clamp((cur_col + 8) & ~7, VGA_COLS);
        break;
    default:
        if (cur_col >= VGA_COLS) {
            goes_on[cur_row] = 1;
            wrapped = 1;
            cur_col = 0;
            if (++cur_row >= VGA_ROWS)
                scroll();
        }
        set_cell(cur_row * VGA_COLS + cur_col,
                 (uint16_t)(attr << 8) | (uint8_t)c);
        if (++cur_col == VGA_COLS)
            goes_on[cur_row] = 0;
        break;
    }

    if (cur_row >= VGA_ROWS)
        scroll();
}

int vga_partial(void)
{
    return utf8_left || state != TEXT;
}

void vga_goes_on(int yes)
{
    if (cur_row)
        goes_on[cur_row - 1] = (uint8_t)yes;
}

int vga_wrapped(void)
{
    return wrapped || cur_col == VGA_COLS;
}

int vga_column(void)
{
    return cur_col;
}

void vga_init(void)
{
    /* Bit 7 of the attribute means a bright background, not blinking. */
    inb(0x3DA);                 /* next write to 0x3C0 is an index */
    outb(0x3C0, 0x10 | 0x20);
    uint8_t mode = inb(0x3C1);
    outb(0x3C0, mode & (uint8_t)~0x08);
    vga_clear();
}
