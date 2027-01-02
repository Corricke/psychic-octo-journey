#ifndef DESKTOP_SHEET_H
#define DESKTOP_SHEET_H

#include "../lib.h"

/*
 * The cells of a sheet, and the steps that lead back to what it was. This
 * knows nothing of windows: cells.c keeps the cells and changes them,
 * formula.c understands formulas and calculates, and table.c reads and writes
 * the files. Rows and columns count from 0 here.
 */
#define ROWS    9999
#define COLUMNS 256             /* A to IV */

/* All four belong to it. */
struct area {
    int top, left, bottom, right;
};
/* A whole column goes to the last row, and a whole row to the last column. */
#define WHOLE_COLUMNS(a) ((a)->top == 0 && (a)->bottom == ROWS - 1)
#define WHOLE_ROWS(a)    ((a)->left == 0 && (a)->right == COLUMNS - 1)

enum kind {
    NOTHING, EMPTY,             /* the second one has a look */
    NUMBER, PERCENT,            /* typed as 12%, and shown so */
    LOGICAL, TEXT, MISTAKE, FORMULA
};
enum mistake {
    DIVIDED_BY_0, WRONG_KIND, GONE, NO_NAME, NO_RESULT, LOOP,
    NO_ROOM                     /* no memory for the text that it gives */
};

/* How numbers look, and whether all is bold. */
enum { AS_TYPED, WHOLE, CENTS, PERCENTS, NUMBER_LOOK = 3, IS_BOLD = 4 };

struct formula;
struct cell {
    double number;              /* or 0 or 1 if LOGICAL, or which MISTAKE */
    union {
        char *text;
        struct formula *formula;
    };
    unsigned char column, look;
    unsigned char kind;         /* what has been typed, */
    unsigned char shows;        /* and what there is to see: not a FORMULA */
};

/* ---- cells.c ------------------------------------------------------------ */

/* The cells of a row, from the left. */
struct row {
    struct cell *cells;
    unsigned short count;
    unsigned char room;         /* times 4 */
    unsigned char look;         /* of cells that aren't there yet, if it isn't
                                 * that of their column */
};

/* Small pieces of memory, all of which go away together. */
#define SIZES 33
struct pool {
    void *spare[SIZES];         /* times 8 bytes: one leads to the next */
    struct slab *slabs;
    struct large *large;
    char *rest;
    int left;                   /* times 8 bytes */
};

struct step;
struct work;
struct sheet {
    struct row *rows;
    int count;                  /* with empty ones at the end */
    unsigned short widths[COLUMNS];     /* in dots, or 0 if nobody has said */
    unsigned char looks[COLUMNS];
    struct pool pool;

    struct step *undo, *redo;   /* the next ones */
    int steps, last_id, bottom, saved, is_open;
    struct area selected;       /* each step remembers it, and the way back
                                 * leads there. Top can be below bottom here */

    /* What is calculated now: see formula.c. */
    struct work *work;
    struct cell *now;           /* this one's formula, or null */
    unsigned round;             /* goes up when everything has to be
                                 * calculated again */
    int row, index;             /* the next one to look at */
    int news;                   /* something shows another result than before:
                                 * who draws it sets this back to 0 */

    /* As a .csv file has it; comma: that is the point. */
    char separator, is_dos, has_mark, comma;
    char loses;                 /* line ends and tabs in its texts */
};

struct sheet *sheet_new(void);  /* null if there isn't enough memory */
void sheet_free(struct sheet *s);

/* Null if nothing is there. It stays where it is until the next change. */
const struct cell *sheet_cell(const struct sheet *s, int row, int column);
/* The next cell that is there in an area, row by row, from this place on,
 * which becomes its own. Null if there are no more. */
struct cell *sheet_next(const struct sheet *s, const struct area *a, int *row,
                        int *column);
int sheet_look(const struct sheet *s, int row, int column);
/* What its row and its column say about that, for a cell that isn't there. */
int sheet_usual(const struct sheet *s, int row, int column);
/* The smallest area from A1 on with all that isn't empty; bottom is -1 if
 * everything is. */
struct area sheet_used(const struct sheet *s);

/*
 * Each of these is a step that can be undone. They return 0 if there isn't
 * enough memory: then nothing has changed.
 */
int sheet_put(struct sheet *s, int row, int column, struct cell *new);
int sheet_clear(struct sheet *s, const struct area *a, int looks);  /* too */
/* Only the bits of mask get another value. */
int sheet_set_look(struct sheet *s, const struct area *a, int mask, int look);
#define WIDTH_LEAST 16          /* dots, with the line at its right */
#define WIDTH_MOST  400
int sheet_set_widths(struct sheet *s, const unsigned short widths[COLUMNS]);
/* Of the first row into the others, or if there is only one, of the row above
 * it; and the same for columns. */
int sheet_fill(struct sheet *s, const struct area *a, int down);
/* By the contents of a column. */
int sheet_sort(struct sheet *s, const struct area *a, int column, int down);
/* Is there room for so many more rows or columns? Something at the end would
 * get lost. */
int sheet_has_room(const struct sheet *s, int in_rows, int n);
int sheet_insert(struct sheet *s, int in_rows, int at, int n);
int sheet_delete(struct sheet *s, int in_rows, int at, int n);
/* What was copied from an area of another sheet, or of the same, to this
 * place. What is cut stays there until then. If it comes from here, it goes
 * there now, and all formulas that use it follow; but if anything else has
 * changed since then, it is only a copy. Plain is only for what the cells
 * contain. */
struct copied {
    struct sheet *cells;        /* from A1 on */
    struct area from;
    struct sheet *cut_from;     /* or null */
    struct area cut;            /* whole rows or columns go on to the end */
    int state;                  /* of that sheet then */
    int is_plain;
};
int sheet_paste(struct sheet *s, const struct copied *c, const struct area *to);
/* What there is now has a number: that of the step that led to it. */
int sheet_state(const struct sheet *s);
/* The cells of an area as another sheet, whose first one is A1. */
struct sheet *sheet_copy(const struct sheet *s, const struct area *a);

/* If there is such a step in s->undo or s->redo. They tell what was selected
 * before it, and never fail. */
void sheet_undo(struct sheet *s, struct area *selected);
void sheet_redo(struct sheet *s, struct area *selected);
int sheet_changed(const struct sheet *s);       /* since the last of this: */
void sheet_saved(struct sheet *s);

/* While a file is read: these aren't steps. The second one is about a whole row
 * or column: the other one of them is -1. */
int sheet_add(struct sheet *s, int row, int column, struct cell *new);
int sheet_add_line(struct sheet *s, int row, int column, int width, int look);

/* For formula.c and table.c. */
/* Rather than do without the memory, it gives up what could be undone. */
void *sheet_take(struct sheet *s, int size);
void sheet_give(struct sheet *s, void *block, int size);
char *sheet_text(struct sheet *s, const char *text);    /* a copy */
void sheet_lose(struct sheet *s, struct cell *c);       /* what belongs to it */

/* ---- formula.c ---------------------------------------------------------- */

#define CONTENT_SIZE 2048       /* of what a cell contains, with its NUL, */
#define TYPED_SIZE   2016       /* as it is typed: in a file, more stands in the
                                 * line */
#define RESULT_SIZE  1024       /* and of a text that a formula makes */
#define NUMBER_TEXT  32

/* How the references in a formula change. */
struct shift {
    enum { COPIED, TAKEN, MOVED_ROWS, MOVED_COLUMNS } how;
    int rows, columns;          /* COPIED, TAKEN: so far */
    struct area from;           /* TAKEN: only what was in here */
    int at, by;                 /* MOVED_...: so many are new there, or if it is
                                 * less than 0, gone */
};

/* What is wrong in what somebody has typed, and after how many bytes. */
struct problem {
    char text[100];
    int at;
};

/* What a text means as the contents of a cell. Returns 1, 0 if there isn't
 * enough memory, or -1 and what is wrong: only for what is TYPED. From
 * elsewhere, what can't be a formula is a text. In a table, the point is always
 * a point, or always a comma; the last one has no numbers. The look isn't
 * set. */
enum reading_from { TYPED, IN_SHEET, IN_TABLE, IN_COMMA_TABLE, IN_WORDS };
int cell_read(struct sheet *s, struct cell *c, const char *text,
              enum reading_from from, struct problem *wrong);
/* Which of them is it, if this is a number? '.' or ',', or 0 if nobody can
 * tell: 1,250 can be either. */
char point_of(const char *text);
/* The same back again: what the line above shows. */
void cell_content(const struct cell *c, char to[CONTENT_SIZE]);
/* The text that it shows, or "" if it shows something else. */
const char *cell_string(const struct cell *c);
/* What it shows, in so many significant digits at most, if that matters. This
 * needs some room only for numbers. */
#define MOST_DIGITS 12
const char *cell_shown(const struct cell *c, char to[DOUBLE_TEXT], int digits);

/* "B4" */
void cell_name(char to[8], int row, int column);
void column_name(char to[4], int column);
/* A place at the beginning of a text, such as B4, B or 4: then one of them is
 * -1. Returns how long it is. */
int read_place(const char *s, int *row, int *column);

int formula_copy(struct sheet *s, const struct cell *from, struct cell *to);
int formula_size(const struct formula *f);
/* 1 if something has changed. */
int formula_shift(struct formula *f, const struct shift *how);
/* Would something be lost if the opposite was done after that? Then `to`, a
 * copy, becomes a formula with the same result of `how`, but that isn't so. */
int formula_prepare(const struct formula *f, const struct shift *how,
                    struct formula *to);
void formula_lose(struct sheet *s, struct formula *f);
/* The first cell with a mistake that a formula uses: 0 if there is none. */
int formula_blames(const struct sheet *s, const struct cell *c, int *row,
                   int *column);

/* Of the numbers that an area shows. It is a PERCENT if all of them look so.
 * Returns how many they are. */
int sheet_sum(const struct sheet *s, const struct area *a, struct cell *sum);

/* Everything has to be calculated again. */
void sheet_restart(struct sheet *s);
/* Do about so many steps of that. 1 if everything is right. */
int sheet_calculate(struct sheet *s, int steps);
static inline int sheet_is_right(const struct sheet *s)
{
    return !s->now && s->row >= s->count;
}

/* ---- table.c ------------------------------------------------------------ */

enum loaded {
    LOADED,
    TOO_LARGE, NONSENSE,        /* a part is there: what is missing is at the
                                 * end, or in lines that can't be understood */
    NO_MEMORY, NO_SHEET, TOO_NEW, FAILED
};
enum loaded sheet_load(struct sheet *s, const char *path, int is_csv);
/* 1 if that has worked. */
int sheet_write(const struct sheet *s, int fd, int is_csv);
/* Would a .csv lose something? */
int sheet_is_more(const struct sheet *s);
/* A text with tabs: the cells of an area as they are shown, to be freed; and
 * the other way round. Null if there isn't enough memory. */
char *sheet_as_text(const struct sheet *s, const struct area *a, int *n);
struct sheet *sheet_from_text(const char *text, int n, struct area *a);

#endif
