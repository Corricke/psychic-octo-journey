#ifndef DESKTOP_DOCUMENT_H
#define DESKTOP_DOCUMENT_H

/*
 * A long text for Notes, broken into rows as wide as its window, and the
 * steps that lead back to what it was. This knows nothing of windows and
 * files.
 *
 * Places in the text count bytes. A place is never inside of a character,
 * nor between a CR and its LF. A byte that isn't part of a character in
 * UTF-8 counts as one of its own, and stays what it is.
 */

#define DOC_MOST (1024 * 1024)  /* bytes: all of it is in memory */

struct document {
    char *bytes;                /* with a gap at the place of the last edit */
    int size, room, gap;

    /* Where the rows begin; there is always one, and the last one may be
     * empty. This has a gap as well: see document.c. */
    int *rows;
    int count, rows_room, front;
    int width;                  /* of a row, in dots */
    int font;                   /* SMALL or TERMINAL: choose it before
                                 * doc_wrap, and call that after a change */

    int from, to;               /* what is selected; the caret is at to */
    int at_end;                 /* between two rows, the caret is at the end
                                 * of the upper one */
    int crlf;                   /* lines end in CR LF, as the first one does */

    struct step *undo, *redo;   /* the next ones */
    int run;                    /* what one more key goes on with, or 0 */
    int last_id, bottom, saved;

    int first, last;            /* the rows that the last edit has changed */
};

void doc_free(struct document *d);

/* Make room for n more bytes. 0 if there isn't enough memory. */
int doc_reserve(struct document *d, int n);
/* n bytes in one piece, until the next edit or call of this. */
char *doc_bytes(struct document *d, int pos, int n);

/* Break all of it into rows. 0 if there isn't enough memory: then call it
 * with the last width again. */
int doc_wrap(struct document *d, int width);

int doc_row_of(const struct document *d, int pos);
int doc_caret_row(const struct document *d);
/* Where a row begins. The one after the last begins at the end. */
int doc_row_start(const struct document *d, int row);
/* Its end, without the line end if it has one. */
int doc_row_end(struct document *d, int row);
/* The end of a row that begins there and has another width, and in *next where
 * the one after it begins, or -1. */
int doc_row_on_paper(struct document *d, int start, int width, int *next);
/* How many dots are in front of this place in the row, and what is there
 * after a character. */
int doc_x(struct document *d, int row, int pos);
int doc_advance(const struct document *d, int x, unsigned c);
/* The place in a row that is closest to x, and what at_end has to be for it.
 * Above the first row is the beginning, and below the last one the end. */
int doc_place(struct document *d, int row, int x, int *at_end);

int doc_next(struct document *d, int pos);
int doc_previous(struct document *d, int pos);
/* Is there a part of a word before this place, or after it? */
int doc_word_before(struct document *d, int pos);
int doc_word_after(struct document *d, int pos);
/* The first place from *from on where these words are, see find.h. Returns 0
 * if there is none, or 1 with both their ends. */
int doc_find(struct document *d, const char *word, int *from, int *to);

/* Put n bytes in the place of those between from and to, as a step that can
 * be undone. The caret is behind them then. A run of TYPED, BACKSPACED or
 * DELETED is one step, but typed text one for each word. 0 if there isn't
 * enough memory: then the text hasn't changed. With FOR_GOOD it needs less,
 * but neither this nor what was before can be undone. */
enum { ONCE, TYPED, BACKSPACED, DELETED, FOR_GOOD };
int doc_replace(struct document *d, int kind, int from, int to,
                const char *text, int n);
/* 0 if there isn't enough memory. */
int doc_undo(struct document *d);
int doc_redo(struct document *d);

int doc_changed(const struct document *d);      /* since the last doc_saved */
void doc_saved(struct document *d);

#endif
