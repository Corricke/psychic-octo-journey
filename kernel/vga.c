#include "vga.h"
#include "io.h"
#include "string.h"

static volatile uint16_t *const vmem = (uint16_t *)0xB8000;
static uint16_t cells[VGA_COLS * VGA_ROWS];     /* the same: reading vmem is
                                 * slow, very slow in a virtual machine */
static int cur_row, cur_col;    /* cur_col is VGA_COLS after a full line; the
                                 * wrap waits for the next character */
static uint8_t base_attr = 0x07;        /* light grey on black */
static uint8_t attr = 0x07;     /* base_attr, or what ESC [ m made of it */

/* Escape sequence being received: ESC [ param ; param final */
#define MAX_PARAMS 8
static enum { TEXT, GOT_ESC, IN_CSI } state;
static int param[MAX_PARAMS + 1], nparam, private;     /* + 1: overflow */

static void set_cell(int i, uint16_t v)
{
    if (cells[i] != v)
        vmem[i] = cells[i] = v;
}

/* Ports are slow too, so the cursor follows the text only at every tick. */
void vga_tick(void)
{
    static uint16_t shown = 0xFFFF;
    int col = cur_col < VGA_COLS ? cur_col : VGA_COLS - 1;
    uint16_t pos = (uint16_t)(cur_row * VGA_COLS + col);
    if (pos == shown)
        return;
    shown = pos;
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)(pos >> 8));
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)pos);
}

void vga_set_color(uint8_t fg, uint8_t bg)
{
    base_attr = attr = (uint8_t)((bg << 4) | (fg & 0x0F));
}

void vga_clear(void)
{
    uint16_t blank = (uint16_t)(attr << 8) | ' ';
    for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
        vmem[i] = cells[i] = blank;
    cur_row = 0;
    cur_col = 0;
}

static void scroll(void)
{
    int last = (VGA_ROWS - 1) * VGA_COLS;
    for (int i = 0; i < last; i++)
        set_cell(i, cells[i + VGA_COLS]);
    for (int i = last; i < last + VGA_COLS; i++)
        set_cell(i, (uint16_t)(attr << 8) | ' ');
    cur_row = VGA_ROWS - 1;
}

static void erase(int from, int to)
{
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
        if (private && param[0] == 25) {        /* show or hide the cursor */
            uint32_t flags = irq_save();        /* vga_tick uses the ports */
            outb(0x3D4, 0x0A);
            outb(0x3D5, (uint8_t)((inb(0x3D5) & ~0x20) |
                                  (final == 'l' ? 0x20 : 0)));
            irq_restore(flags);
        }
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

void vga_putc(char c)
{
    if (escape(c))
        return;

    switch (c) {
    case '\n':
        cur_col = 0;
        cur_row++;
        break;
    case '\r':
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
            cur_col = 0;
            if (++cur_row >= VGA_ROWS)
                scroll();
        }
        set_cell(cur_row * VGA_COLS + cur_col,
                 (uint16_t)(attr << 8) | (uint8_t)c);
        cur_col++;
        break;
    }

    if (cur_row >= VGA_ROWS)
        scroll();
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
