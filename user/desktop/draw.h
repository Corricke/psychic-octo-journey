#ifndef DESKTOP_DRAW_H
#define DESKTOP_DRAW_H

#include "../lib.h"
#include "../screen.h"

/*
 * Drawing into a picture of the screen in memory. Everything here takes
 * coordinates from an origin and leaves the dots outside the clipping
 * rectangle alone. A window draws itself with both of them set for it: see
 * desktop.h.
 */

struct rect {
    int x, y, w, h;
};

static inline int min(int a, int b) { return a < b ? a : b; }
static inline int max(int a, int b) { return a > b ? a : b; }
/* v if it lies between the two, or else the one that is closer; low if there
 * is no room between them. */
static inline int limit(int v, int low, int high)
{
    return max(min(v, high), low);
}

extern unsigned char screen_bits[SCREEN_H * SCREEN_PITCH];

int overlap(const struct rect *a, const struct rect *b);
int inside(const struct rect *r, int x, int y);
/* What two rectangles have in common; w or h is 0 or less if nothing. */
struct rect common(const struct rect *a, const struct rect *b);

void draw_on(int x, int y, const struct rect *clip);    /* both on the screen */
/* Is any of this going to be seen? Saves the drawing of long lists. */
int is_seen(int x, int y, int w, int h);

/* Leave only a part of the clipping rectangle, until clip_back. */
struct rect clip_to(const struct rect *r);
void clip_back(const struct rect *before);

/* The grey patterns belong to the screen, so that two areas join up. The last
 * two turn round all dots or every other one, and doing so again brings back
 * what was there. */
enum { WHITE, BLACK, GREY, LIGHT_GREY, INVERTED, GREY_INVERTED };

void fill(int x, int y, int w, int h, int color);
void frame(int x, int y, int w, int h);                 /* one dot wide */
void fill_round(int x, int y, int w, int h, int radius, int color);
void fill_oval(int x, int y, int w, int h, int color);
/* With a pen of so many dots in the square. */
void draw_line(int x0, int y0, int x1, int y1, int pen);

/* Up to 32 dots of a row, the leftmost in the highest bit: only those that
 * are 1 are drawn, in BLACK or WHITE, or with GREY every other one of them. */
void draw_row(int x, int y, unsigned bits, int color);

/*
 * An icon or a pointer, at most 32 x 32. It is drawn in art.c, with a string
 * for every row: # is black, a space white, and a dot lets the ground
 * through.
 */
struct picture {
    int w, h;
    unsigned bits[32], mask[32];        /* the leftmost dot: highest bit */
};

void draw_picture(const struct picture *p, int x, int y, int inverted);

/* ---- text --------------------------------------------------------------- */

enum { SYSTEM, SMALL, TERMINAL, FONTS };

#define SYSTEM_HEIGHT   16      /* from one line to the next */
#define SMALL_HEIGHT    11
#define TERMINAL_HEIGHT 10
#define TERMINAL_WIDTH  6

void load_fonts(void);
int line_height(int font);

/* Text is in UTF-8. y is where its line begins, and there is a dot of room at
 * the right of each character. GREY is for what can't be chosen now; only the
 * system font can still be read then. */
int draw_text(int font, int x, int y, const char *s, int color);
int draw_bytes(int font, int x, int y, const char *s, int n, int color);
int text_width(int font, const char *s);
int bytes_width(int font, const char *s, int n);
int char_width(int font, unsigned c);

/* How many of the n bytes are characters that fit into so many dots? */
int bytes_that_fit(int font, const char *s, int n, int width);
/* The place between two characters that is closest to x, counted in bytes. */
int byte_at(int font, const char *s, int n, int x);

/* No wider than width; what is too long ends in an ellipsis. */
enum { LEFT, CENTER, RIGHT };
void draw_text_in(int font, int x, int y, int width, const char *s, int color,
                  int place);

/* In several lines, broken between words and at each newline. Returns their
 * height. With height_only nothing is drawn. */
int draw_paragraph(int font, int x, int y, int width, const char *s,
                   int height_only);

/* n characters of code page 437 for the terminal's screen. The ground is
 * drawn as well. */
#define CELL_INVERSE 1
#define CELL_BOLD    2
void draw_cells(int x, int y, const unsigned char *s, int n, int style);
/* The same character in Unicode. */
unsigned cell_char(unsigned char c);

/* The drawings: see font_system.c. */
extern const char *const font_system_drawing[];
extern const char *const font_small_drawing[];
extern const char *const font_terminal_drawing[];

#endif
