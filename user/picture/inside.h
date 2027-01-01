#ifndef PICTURE_INSIDE_H
#define PICTURE_INSIDE_H

#include "picture.h"

/*
 * What the files here know of each other.
 *
 * Each format is a file of its own, whose rows of grey go to dots.c. That makes
 * them smaller or larger and then black and white. All of it works in small
 * steps: picture_work makes as many of them as fit in a millisecond or two.
 *
 * Paint reads its files itself, as they can be large, but what becomes black in
 * them is decided here as well: see user/desktop/bmp.c.
 */

/* ---- dots.c ------------------------------------------------------------- */

#define UNIT 256                /* parts of a dot */

/*
 * From the file to the screen in one direction. In between is the grid, which
 * has as many dots as the smaller one of both. Where dots get lost, each of the
 * file's covers a piece of the grid, and gives that much of its darkness to
 * what is there. Where there are more of them on the screen, dots of the grid
 * are repeated.
 */
struct axis {
    int file, grid, screen;
    unsigned *at;               /* file + 1 places in the grid, in UNITs */
};

struct dots {
    struct axis x, y;
    unsigned *sum;              /* how dark the present row is, at each dot of
                                 * the grid. 255 * UNIT is black, so what never
                                 * comes is white */
    unsigned short *grid;       /* and the same for rows of the grid: all of
                                 * them, */
    int all;                    /* or if this is 0 only two, by turns: a row of
                                 * the file lies in two of them at most */
    unsigned times;             /* so much darker all of it gets, in UNITs */
    int ready;                  /* so many rows of the grid are complete, */
    int next;                   /* and so many of the screen are known */
    unsigned char *near[3];     /* the last three of them, with one more dot at
                                 * both ends: the middle one is the next to
                                 * become black and white */
    short *off[3];              /* what makes up for the mistakes of the rows
                                 * before, there and in the next two */
    struct bitmap out;
};

struct picture_reader;

/* So many dots come from the file in one direction. Each covers `step` of the
 * `size` that the picture has there, the last one maybe less. */
struct side {
    int dots, step, size;
};
/* in_order: the rows come from the top to the bottom. 0 if there isn't enough
 * memory. */
int dots_begin(struct picture_reader *r, const struct side *x,
               const struct side *y, int in_order);
/* n dots of a row, with 0 for black and 255 for white: at x, at x + step and
 * so on. */
void dots_add(struct dots *d, int x, int step, const unsigned char *bright,
              int n);
/* That was all there is in this row for now. Only once in a step, and at its
 * end. */
void dots_row(struct dots *d, int y);
/* All rows above this one are white. */
void dots_from(struct dots *d, int y);
/* Is there a row for the screen that could be made now? That has to be done
 * before more comes in. dots_make does it, and returns how much work it was. */
int dots_waiting(const struct dots *d);
int dots_make(struct dots *d);

/* ---- picture.c ---------------------------------------------------------- */

/* More dots than this would take too long, and nobody puts them in a page. But
 * a small file can say that it has more than that. */
#define DOTS_MOST 40000000

#define BLOCKS 12

struct picture_reader {
    const unsigned char *bytes, *end;       /* the file */
    int w, h;                   /* its size */
    int want_w, want_h;
    const struct format *format;
    void *own;                  /* what the format has to remember */
    struct dots dots;
    int ended;                  /* there are no more steps */
    int some;                   /* there is something to be seen */
    const char *problem;
    void *blocks[BLOCKS];       /* all memory that has been taken */
    int count;
    unsigned memory;
};

struct format {
    /* As picture_size. */
    int (*size)(const unsigned char *bytes, int n, int *w, int *h);
    /* The size is known already, and that it makes sense. */
    void (*begin)(struct picture_reader *r);
    /* A little work, at most a tenth of a millisecond or so. It returns how
     * much that was: 1 is about as long as one dot takes. */
    int (*step)(struct picture_reader *r);
};
extern const struct format gif_format, png_format, jpeg_format, bmp_format;

/* So many bytes, all 0, or as they are if it is a lot. Null if there aren't
 * enough: then the reader has ended, and nothing has to be said. All of it is
 * given back at the end. */
void *picture_room(struct picture_reader *r, unsigned size);
void *picture_room_raw(struct picture_reader *r, unsigned size);
/* It ends here, because of this. What has been read until now can be seen. */
void picture_give_up(struct picture_reader *r, const char *problem);
/* What to say then. */
extern const char is_damaged[], is_cut_off[], is_too_large[], is_unknown[];

/* Numbers with the highest byte first, and with the lowest. */
static inline unsigned high16(const unsigned char *b)
{
    return (unsigned)(b[0] << 8 | b[1]);
}

static inline unsigned high32(const unsigned char *b)
{
    return high16(b) << 16 | high16(b + 2);
}

static inline unsigned low16(const unsigned char *b)
{
    return (unsigned)(b[1] << 8 | b[0]);
}

static inline unsigned low32(const unsigned char *b)
{
    return low16(b + 2) << 16 | low16(b);
}

/* How bright a colour is. Green looks brighter than red, and blue darker. */
static inline unsigned char brightness(unsigned red, unsigned green,
                                       unsigned blue)
{
    return (unsigned char)((red * 77 + green * 150 + blue * 29 + 128) >> 8);
}

/* The same if it can be seen through (0) or not (255), with white behind it. */
static inline unsigned char on_white(unsigned bright, unsigned alpha)
{
    unsigned dark = (255 - bright) * alpha + 128;
    return (unsigned char)(255 - ((dark + (dark >> 8)) >> 8));
}

#endif
