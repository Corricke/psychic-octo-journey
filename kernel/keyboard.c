#include <stdint.h>
#include "keyboard.h"
#include "io.h"
#include "console.h"

/* PS/2 keyboard, scancode set 1. Translated characters are pushed into
 * the console input buffer; special keys become escape sequences. */

/* The numeric keypad always types digits; Num Lock is ignored. */
#define KEYPAD \
    [0x47] = '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0', '.',

static const char map_lower[128] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0, ' ', KEYPAD
};

static const char map_upper[128] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
    '*', 0, ' ', KEYPAD
};

static int shift, ctrl, alt;    /* a bit for each of the two keys */
static int caps, ext;

static void send(const char *s)
{
    while (*s)
        console_input(*s++);
}

/* Scancodes after an E0 prefix: right Ctrl and Alt, and the grey keys. */
static void extended(uint8_t sc)
{
    switch (sc) {
    case 0x1D: ctrl |= 2; break;
    case 0x9D: ctrl &= ~2; break;
    case 0x38: alt |= 2; break;
    case 0xB8: alt &= ~2; break;
    case 0x1C: send("\n"); break;       /* keypad Enter */
    case 0x35: send("/"); break;        /* keypad / */
    case 0x48: send("\x1b[A"); break;
    case 0x50: send("\x1b[B"); break;
    case 0x4D: send("\x1b[C"); break;
    case 0x4B: send("\x1b[D"); break;
    case 0x47: send("\x1b[H"); break;
    case 0x4F: send("\x1b[F"); break;
    case 0x53: send("\x1b[3~"); break;
    case 0x49: send("\x1b[5~"); break;
    case 0x51: send("\x1b[6~"); break;
    }
}

void keyboard_irq(void)
{
    uint8_t sc = inb(0x60);

    if (sc == 0xE0) {           /* extended prefix */
        ext = 1;
        return;
    }
    if (ext) {
        ext = 0;
        extended(sc);
        return;
    }

    switch (sc) {
    case 0x2A: shift |= 1; return;
    case 0xAA: shift &= ~1; return;
    case 0x36: shift |= 2; return;
    case 0xB6: shift &= ~2; return;
    case 0x1D: ctrl |= 1; return;
    case 0x9D: ctrl &= ~1; return;
    case 0x38: alt |= 1; return;
    case 0xB8: alt &= ~1; return;
    case 0x3A: caps = !caps; return;
    }
    if (sc & 0x80)              /* other key release */
        return;

    char c = shift ? map_upper[sc] : map_lower[sc];
    if (!c || alt)
        return;
    if (ctrl) {
        c = map_lower[sc];
        if ((c >= 'a' && c <= 'z') || c == '\\')
            console_input(CTRL(c));
        return;
    }
    if (caps && !shift && c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    else if (caps && shift && c >= 'A' && c <= 'Z')
        c = (char)(c - 'A' + 'a');
    console_input(c);
}
