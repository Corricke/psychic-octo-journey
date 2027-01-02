#ifndef USER_SCREEN_H
#define USER_SCREEN_H

#include "syscall.h"
#include "../kernel/settings.h" /* SET_KEYBOARD and so on */

/* The screen as a picture, the mouse, and what else a program needs that
 * takes the place of the text screen. The kernel's side is kernel/screen.h. */

#define SCREEN_W     512        /* dots, one bit each: 1 is black, and the */
#define SCREEN_H     342        /* highest bit of a byte is the leftmost */
#define SCREEN_PITCH 64         /* bytes in a row */

/* Take (1) or give back (0) the screen, the PS/2 keyboard and the mouse.
 * -1 if another program has them, or if this computer has no VGA. Below,
 * "-1" is also what a program gets that doesn't have the screen. It begins
 * black and without a pointer, whose place is the middle. */
static inline int screen_take(int on) { return _sys(30, on, 0, 0); }

/* Show the rows from top to bottom - 1 of a picture of the whole screen. */
static inline int screen_show(const unsigned char *bits, int top, int bottom)
{
    return _sys(31, (int)bits, top, bottom);
}

enum {
    EV_KEY = 1,
    EV_DOWN,                    /* the left button */
    EV_UP,
    EV_MOVE,                    /* only the newest one is kept. The right
                                 * button is this as well, and so are Shift,
                                 * Ctrl and Alt while a button is down */
    EV_CONSOLE,                 /* the text console has changed since the
                                 * last console_look */
};

#define MOD_SHIFT 1
#define MOD_CTRL  2
#define MOD_ALT   4

struct event {
    int type;
    int x, y;                   /* where the pointer is */
    int buttons;                /* bit 0: the left one is down, 1: the right */
    int mods;                   /* If the button is Ctrl with the space bar,
                                 * it has no MOD_CTRL for that, and neither
                                 * has what follows but keys. */
    unsigned when;              /* ticks() */
    char key[8];                /* EV_KEY: what a terminal would send, such as
                                 * "a", "\xc3\xa9", "\x03" or "\x1b[A" */
};

/* What has happened next, or what does within n ticks (or FOREVER). Returns
 * 1, or 0 if there was nothing. */
static inline int next_event(struct event *e, unsigned ticks)
{
    return _sys(32, (int)e, (int)ticks, 0);
}

/* The kernel draws the pointer, so it moves whatever the program does. Where
 * mask has a 1, the dot of bits covers the screen. */
struct pointer {
    unsigned short bits[16], mask[16];  /* the highest bit is the leftmost */
    int hot_x, hot_y;           /* the dot of it that points */
};

/* A null pointer hides it. */
static inline int set_pointer(const struct pointer *p)
{
    return _sys(33, (int)p, 0, 0);
}

/* The text console goes on while it isn't shown. */
#define CONSOLE_ROWS 25
#define CONSOLE_COLS 80

struct console_view {
    /* As in the VGA's memory: the low byte is a character of code page 437,
     * the high one its colours. */
    unsigned short cells[CONSOLE_ROWS][CONSOLE_COLS];
    unsigned char goes_on[CONSOLE_ROWS];        /* does the line in this row,
                                 * in the next one? */
    int row, col, cursor_shown;
    int marks;                  /* the program in front wants ESC [ 200~ and
                                 * ESC [ 201~ around what is pasted */
    int idle;                   /* the shell waits, and its line is empty */
    char running[64];           /* the program in front, without the
                                 * directories before its name, or "" */
};

static inline int console_look(struct console_view *v)
{
    return _sys(34, (int)v, 0, 0);
}

/* As if it had been typed. Returns how many bytes there was room for; no
 * character is cut in two. With a null text, forget what has been typed by
 * anybody and not been read yet. */
static inline int console_type(const char *text, int n)
{
    return _sys(35, (int)text, n, 0);
}

/* What the kernel has said about this program's calls since the last time:
 * from a program that has the screen it doesn't go to the console. At most
 * n - 1 bytes and a NUL. Returns how many. */
static inline int last_message(char *text, int n)
{
    return _sys(39, (int)text, n, 0);
}

/* Files, for any program. 0, or -1 and the kernel has said why. */

/* A file, or a directory with nothing in it. */
static inline int remove(const char *path) { return _sys(36, (int)path, 0, 0); }
/* The same, but also if it is read-only: for a user who was asked. */
static inline int remove_any(const char *path)
{
    return _sys(36, (int)path, 1, 0);
}

/* Another name, or another directory, for a file or a directory. Nothing is
 * ever replaced. */
static inline int rename(const char *from, const char *to)
{
    return _sys(37, (int)from, (int)to, 0);
}
static inline int make_dir(const char *path)
{
    return _sys(38, (int)path, 0, 0);
}

struct machine {
    int year, month, day, hour, minute, second;     /* now */
    unsigned disk_total, disk_free;                 /* KiB; free is -1 if
                                                     * nobody knows */
    unsigned memory_total, memory_free;             /* KiB. OctoOS can't use
                                                     * more than 72 MiB */
    unsigned memory_for_programs;                   /* the kernel has the rest
                                                     * of what is free */
    unsigned disk_changes;      /* goes up with every change of a file or a
                                 * directory, whoever makes it */
    char version[16];           /* of OctoOS */
};

/* For any program. */
static inline int machine_info(struct machine *m)
{
    return _sys(40, (int)m, 0, 0);
}

/* What the start has found on the disk that wasn't right, for the first who
 * asks: then it is forgotten. At most n - 1 bytes and a NUL. Returns how
 * many. */
static inline int disk_report(char *text, int n)
{
    return _sys(45, (int)text, n, 0);
}

/* Is there something in the program with the screen that isn't saved (1), or
 * not (0)? If so, the shell's shutdown and reboot have to be typed twice. */
static inline int unsaved(int yes) { return _sys(46, yes, 0, 0); }

/* As the shell's shutdown and reboot, for the program that has the screen.
 * All programs end, and the files that they or the shell were writing are
 * saved. */
#define POWER_OFF     1
#define POWER_RESTART 2
static inline int power(int how) { return _sys(41, how, 0, 0); }

/* What holds for the whole computer until it is switched off, for the program
 * that has the screen: with SET_KEYBOARD the number of the layout, see below;
 * with SET_SOUND whether any program can be heard; with SET_BACKGROUND a
 * number that the kernel only keeps; and with SET_CLOCK how the clock is put
 * right, see ../kernel/settings.h. Returns what it is now. A value less than
 * 0 only asks, and one that isn't possible gives -1. */
static inline int setting(int which, int value)
{
    return _sys(42, which, value, 0);
}

/* The layouts that there are, from number 0 on. Returns -1 after the last,
 * else whether it is in use. */
struct keyboard_layout {
    char name[8], country[40];  /* "de", "Germany, Austria" */
};
static inline int keyboard_layout(int i, struct keyboard_layout *l)
{
    return _sys(43, i, (int)l, 0);
}

#endif
