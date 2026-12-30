#include "lib.h"

/*
 * more [file]: show text a screenful at a time. The text may come from a
 * pipe, so keys are read from fd 2, which is always the console.
 */

#define COLS 80
#define PAGE 23                 /* rows of text, and one for the prompt: there
                                 * are terminals with no more than these */

static const char prompt[] = "-- more -- (space: page, Enter: line, q: quit)";

static struct reader in;

static char out[512];
static int out_len;

static int col;                 /* where the cursor is */
static int rows_left = PAGE;    /* until the next prompt */

static void flush(void)
{
    if (write(1, out, out_len) != out_len) {
        fdprintf(2, "more: write error\n");
        exit(1);
    }
    out_len = 0;
}

static void put(char c)
{
    if (out_len == sizeof(out))
        flush();
    out[out_len++] = c;
}

/*
 * One key, with the escape sequences of the down arrow and Page Down
 * turned into Enter and space, and others left out. The state of a
 * sequence is kept while waiting, so that after the Esc key, which sends
 * just the first byte of one, the next key still counts.
 */
static int read_key(void)
{
    enum { NONE, ESC, SEQUENCE } state = NONE;
    int param = 0;

    for (;;) {
        char c;
        if (read(2, &c, 1) != 1)
            return 'q';
        if (c == 27) {
            state = ESC;
        } else if (state == ESC && (c == '[' || c == 'O')) {
            state = SEQUENCE;
            param = 0;
        } else if (state != SEQUENCE || c < ' ') {
            return c;
        } else if (c >= '0' && c <= '9') {
            param = param * 10 + (c - '0');
        } else if (c >= '@') {
            state = NONE;
            if (c == 'B')
                return '\n';
            if (c == '~' && param == 6)
                return ' ';
        }
    }
}

/* The screen is full: ask how to go on. */
static void pause(void)
{
    flush();

    /* Raw only for this moment, so that Ctrl-C keeps working while waiting
     * for the pipe. It fails in the background; then the key is read, with
     * Enter after it, once the program has been brought to the front. */
    conmode(1);
    fdprintf(2, "%s", prompt);
    while (!rows_left) {
        switch (read_key()) {
        case ' ':
            rows_left = PAGE;
            break;
        case '\r':
        case '\n':
            rows_left = 1;
            break;
        case 'q':
        case 'Q':
        case 'C' & 0x1F:        /* Ctrl-C is an ordinary key now */
        case 'D' & 0x1F:
            rows_left = -1;
            break;
        }
    }

    /* Back over the prompt rather than to the start of the row: a terminal
     * wider than the screen still has text there. After that others may
     * write there again. */
    fdprintf(2, "\x1b[%dD\x1b[K", (int)sizeof(prompt) - 1);
    conmode(0);
    if (rows_left < 0)
        exit(0);
}

/* Put a byte on the screen, keeping track of the rows. After a full row the
 * cursor waits at its end, and wraps with the next character. One of several
 * bytes, in UTF-8, takes one column, and there is no stop inside it. */
static void show(char c)
{
    static int rest;            /* bytes of a character still to come */
    unsigned char b = (unsigned char)c;

    if (rest && (b & 0xC0) == 0x80) {
        rest--;
        put(c);
        return;
    }
    rest = b < 0xC2 ? 0 : b < 0xE0 ? 1 : b < 0xF0 ? 2 : b < 0xF5 ? 3 : 0;

    if (c != '\n' && col == COLS) {
        col = 0;
        rows_left--;
    }
    if (!rows_left)
        pause();
    put(c);
    if (c == '\n') {
        col = 0;
        rows_left--;
    } else {
        col++;
    }
}

int main(const char *args)
{
    char path[ARGS_MAX];
    const char *rest = next_word(args, path, sizeof(path));
    if (!rest || *rest || *path == '-') {
        fdprintf(2, "usage: more [file]\n");
        return 1;
    }

    int fd = *path ? open(path, O_RDONLY) : 0;
    if (fd < 0)
        return 1;
    reader_init(&in, fd);

    /* Only the console can be read as well as written. Into a file or a
     * pipe the text goes as it is, without stopping. */
    char none;
    int screen = read(1, &none, 0) == 0;

    int was_cr = 0;
    for (;;) {
        if (in.pos == in.len)
            flush();            /* the next byte may be long in coming */
        int c = read_byte(&in);
        if (c < 0)
            break;
        if (!screen) {
            put((char)c);
            continue;
        }
        if (was_cr && c != '\n') {
            show('^');
            show('M');
        }
        was_cr = c == '\r';
        if (c == '\t') {
            do
                show(' ');
            while (col % 8);
        } else if (c == '\n' || (c >= ' ' && c != 127)) {
            show((char)c);
        } else if (c != '\r') { /* could be anything, like "clear" */
            show('^');
            show((char)(c ^ 64));
        }
    }
    flush();
    return close(1) < 0 || in.failed;   /* the kernel has said why */
}
