#ifndef USER_BASIC_H
#define USER_BASIC_H

#include <stddef.h>

/*
 * An interpreter for BASIC that knows nothing of windows, files or the
 * console. All it shows, asks or hears goes through functions of its host, and
 * it never waits by itself: it does so many steps, returns, and says how to go
 * on. Several programs can be there at once, each with its own struct basic.
 *
 * This is all there is to do:
 *
 *     struct basic *b = basic_new(&host, text, size);
 *     for (;;) {
 *         switch (basic_run(b, 2000)) {
 *         case BASIC_RUNS:       it can go on at once. Now and then look for
 *                                events, and show what has been drawn
 *         case BASIC_WAITS:      call again when ticks() is basic_wake(b), or
 *                                earlier: that does no harm. Show the picture
 *                                if basic_pauses(b)
 *         case BASIC_ASKS:       show the picture, let somebody type a line,
 *                                and give it to basic_answer
 *         case BASIC_ENDED:      it is over
 *         case BASIC_MISTAKE:    and why, says basic_mistake. What the program
 *                                handles itself, nobody else hears of
 *         }
 *     }
 *     basic_free(b);
 *
 * To run a program again, free it and make a new one from its text: for one of
 * a few hundred lines that takes some milliseconds, and never more than about
 * a second, however long it is.
 *
 * All of this needs up to 3 KB of the stack, and what the host's functions do
 * comes on top of that.
 */

struct basic;

/* The numbers of mistakes, as ERR has them: those of old BASICs. The
 * README says what they mean. */
enum {
    NO_GOSUB = 3, NO_DATA, BAD_VALUE, TOO_BIG, NO_MEMORY, OUTSIDE = 9,
    BY_ZERO = 11, WRONG_TYPE = 13, TOO_LONG = 15, NO_MISTAKE = 20,
    TOO_DEEP = 28, NOT_OPEN = 52, NO_FILE, WRONG_WAY, IS_OPEN,
    DISK_FULL = 61, NO_MORE, BAD_NAME = 64, NOT_ALLOWED = 70, DISK_ERROR,
    NO_FOLDER = 76
};

/* ---- what a host has to offer ------------------------------------------- */

struct basic_time {
    int year, month, day, hour, minute, second;
};

/* The size of the picture at the beginning, and the largest and smallest that
 * WINDOW can make. */
#define BASIC_W     384
#define BASIC_H     256
#define BASIC_MAX_W 480
#define BASIC_MAX_H 300
#define BASIC_MIN   64

/*
 * Something to draw. It can lie outside of the picture, completely or in part,
 * but all numbers are tame: places are between -5000 and 5000, w and h between
 * 1 and 10000, or 1 and 512 for ovals. What is larger in the program has been
 * cut to what can be seen of it, or comes in parts.
 *
 * (x, y) is the left upper corner, and (x + w, y + h) is outside already.
 */
enum basic_shape_kind {
    BASIC_LINE,                 /* from (x, y) to (x2, y2), pen dots wide */
    BASIC_BOX, BASIC_FILLBOX,   /* PLOT is a FILLBOX of 1 x 1 */
    BASIC_OVAL, BASIC_FILLOVAL, /* circles as well */
    BASIC_PAINT,                /* all around (x, y) that has its colour and
                                 * hangs together. It is in the picture */
    BASIC_TEXT,                 /* `text` in one line, from there on. What is
                                 * around the letters stays as it is */
    BASIC_PICTURE,              /* the file with the name `text`: a path, or a
                                 * name in the directory of the program. What is
                                 * white in it isn't drawn, or no two figures
                                 * could stand side by side. This may take as
                                 * long as reading it */
};

struct basic_shape {
    int kind;
    int color;                  /* 0 to 15: one of the patterns of Paint. 0 is
                                 * white and 1 black */
    int pen;                    /* 1 to 16, for LINE, BOX and OVAL: how wide
                                 * the line is. It is inside of the box */
    int x, y;
    int w, h;                   /* for BOX and OVAL, filled or not */
    int x2, y2;                 /* for LINE */
    const char *text;           /* n bytes, and a NUL behind the name of a
                                 * file. For TEXT there can be more, which are
                                 * too far at the right to be seen */
    int n;
    int large;                  /* the font of TEXT */
};

/* What `key` returns for keys without a character. These are the numbers
 * that key_of in the desktop has for them, too. */
enum {
    BASIC_UP = 0x110000, BASIC_DOWN, BASIC_RIGHT, BASIC_LEFT, BASIC_HOME,
    BASIC_END, BASIC_DELETE, BASIC_PAGE_UP, BASIC_PAGE_DOWN,
};

/*
 * The functions are called only inside of basic_run, basic_answer and
 * basic_free, and must not call any of these. None may wait, or take longer
 * than some milliseconds, except for what the disk needs. Each gets `data`.
 * Those that return a text can fail: it is the sentence for the program's
 * mistake, and null if all is well. In front of it is its number, one of those
 * above: "53 there is no file tree.bmp." It is copied at once.
 */
struct basic_host {
    void *data;
    size_t memory;              /* the most the program may use, compiled and
                                 * with all its variables: at least 64 KB */

    /* For PRINT, and also for the question of an INPUT: n bytes in UTF-8. A
     * '\n' begins a new line, and so does the right edge. Other control
     * characters can be in there, and mean nothing. */
    void (*print)(void *data, const char *text, int n);
    /* An empty picture; PRINT goes on at its upper left. */
    void (*cls)(void *data);
    /* PRINT goes on there. From 1 on; up to 10000, and what is too large means
     * the last one. */
    void (*locate)(void *data, int row, int column);
    /* So many letters fit into a row now. 0: there are no rows, as in a
     * file. */
    int (*cols)(void *data);

    unsigned (*ticks)(void *data);      /* 100 in a second */
    void (*now)(void *data, struct basic_time *t);

    /* The next key that was pressed, or 0 if there is none: its character in
     * Unicode, with '\n' for Enter, '\b' for Backspace, '\t' and 27, or one
     * from above. */
    int (*key)(void *data);

    /* A tone until the next one; 0 is silence. A program silences only what
     * it has begun itself, and does so when it ends. But if somebody else has
     * begun another tone meanwhile, the host has to leave that alone. */
    void (*tone)(void *data, unsigned hz);

    /* Files. What a name means is up to the host. `read` and `remove` return
     * "" if there is no such file, and `exists` returns 0. But they do so only
     * then, and not if the disk has an error: a program that doesn't find its
     * file writes a new one in its place. */
    int (*exists)(void *data, const char *name);
    /* Give all that is in a file to basic_take, piece by piece. If that
     * returns 0 there is no room for more, which isn't a failure here. */
    const char *(*read)(void *data, const char *name, struct basic *b);
    /* A new file with these n bytes, in the place of an old one, or with `add`
     * all of them behind what is there. If that fails, what was there is as
     * before. With a null pointer nothing happens at all, but if it couldn't
     * be done, that is said now. */
    const char *(*write)(void *data, const char *name, const char *bytes,
                         int n, int add);
    const char *(*remove)(void *data, const char *name);

    /* The picture. All of these are null if there is none: then a program
     * that uses it is a mistake, which basic_new finds. */
    const char *(*window)(void *data, int w, int h);    /* a new one; see
                                                         * cls */
    const char *(*draw)(void *data, const struct basic_shape *shape);
    int (*point)(void *data, int x, int y);     /* 1 if this dot is black. It
                                                 * is always in the picture */
    /* The mouse, in the picture: where it is, and with BASIC_BUTTON whether
     * its button is down, or was at any time since the last BASIC_BUTTON. */
    int (*mouse)(void *data, int what);
};
enum { BASIC_X, BASIC_Y, BASIC_BUTTON };

/* ---- a program ---------------------------------------------------------- */

enum basic_state {
    BASIC_RUNS,
    BASIC_WAITS,                /* until ticks() is basic_wake(b): PAUSE,
                                 * SOUND and PLAY */
    BASIC_ASKS,                 /* for basic_answer. The question has been
                                 * printed, and the line that is typed belongs
                                 * behind it */
    BASIC_ENDED,
    BASIC_MISTAKE,              /* before it began, or while it ran */
};

/*
 * Compile a text of so many bytes, with a NUL behind them. It isn't needed any
 * more after that. The host's struct is copied, and so may go as well, but not
 * its data. Returns null only if there is no memory at all; if anything is
 * wrong with the text, basic_run returns BASIC_MISTAKE from the first time on.
 * So it does on a computer without a floating-point unit.
 *
 * The picture begins white, and the pointer for PRINT at its upper left. That
 * is up to the host.
 */
struct basic *basic_new(const struct basic_host *host, const char *text,
                        int size);

/*
 * Go on for about so many steps, and say how it stands then. With 0 steps
 * nothing happens but that. A step takes about as long as an addition, a tenth
 * of a microsecond in QEMU, and what is slower counts as several: 2000 usually
 * take less than 1 ms. It can be up to 10 with arrays, texts and tunes that
 * fill all the memory. What the host does itself isn't in that, although
 * everything that is drawn or printed counts for what it usually takes. So to
 * give a program 10 ms, call this until so much time is over.
 *
 * It returns earlier if the program has to wait, also for a PAUSE of 0, and
 * with BASIC_RUNS if that asks for a key and there is none, or after a mistake
 * that it handles itself: a good moment to look for events.
 */
int basic_run(struct basic *b, int steps);

/* When it wants to go on. Later is never a problem: compare it like this,
 * (int)(ticks() - basic_wake(b)) >= 0, as the ticks begin again at 0 after 497
 * days. */
unsigned basic_wake(const struct basic *b);

/* Does it wait because of a PAUSE? With that, a program says that its picture
 * is complete, but not with a tone: it goes on drawing after that. */
int basic_pauses(const struct basic *b);

/* The line for an INPUT, without its newline. The host has shown it, and what
 * is printed next begins a new line. If it isn't what the program needs, that
 * is said, and basic_run returns BASIC_ASKS once more. With a null pointer
 * nobody is going to type any more: that is a mistake. */
void basic_answer(struct basic *b, const char *line, int n);

/* What is wrong, for BASIC_MISTAKE: "Line 12: there is no FOR for this NEXT."
 * The line is the 12th in the text, counted from 1, or 0 if it has to do with
 * none. The sentence is gone after basic_free. */
const char *basic_mistake(struct basic *b);
int basic_line(const struct basic *b);

/* Only for `read` of the host. */
int basic_take(struct basic *b, const char *bytes, int n);

/* The name of a file, as it stands in a sentence: in one line, and if it is
 * long, "..." and its end. Returns text. */
#define BASIC_NAME 48
const char *basic_name(char text[BASIC_NAME], const char *name);

/* At any time between the other calls, however the program stands. It falls
 * silent, and all its memory is free. What is still open isn't saved: only a
 * program that comes to its end does that. Null is all right. */
void basic_free(struct basic *b);

#endif
