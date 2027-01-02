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

/* A picture of any size. Every row begins with a new word, and the first dot
 * is the highest bit of the first byte, as on the screen. What is left over in
 * the last word of a row stays 0. */
struct bitmap {
    int w, h;
    unsigned *words;            /* h * WORDS(w) */
};
#define WORDS(w) (((w) + 31) / 32)

int overlap(const struct rect *a, const struct rect *b);
int inside(const struct rect *r, int x, int y);
/* What two rectangles have in common; w or h is 0 or less if nothing. */
struct rect common(const struct rect *a, const struct rect *b);

void draw_on(int x, int y, const struct rect *clip);    /* both on the screen */
/* From now on, everything here draws into this one, whose first dot is the
 * origin. Null: on the screen again. Not in a function that draws a window. */
void draw_into(const struct bitmap *b);
/* Is any of this going to be seen? Saves the drawing of long lists. And which
 * part, in the dots of the whole picture: w or h is 0 or less if nothing. */
int is_seen(int x, int y, int w, int h);
struct rect seen_part(int x, int y, int w, int h);

/* Leave only a part of the clipping rectangle, until clip_back. */
struct rect clip_to(const struct rect *r);
void clip_back(const struct rect *before);

/* The grey patterns belong to the screen, so that two areas join up. INVERTED
 * and GREY_INVERTED turn round all dots or every other one, and doing so again
 * brings back what was there. PATTERN + i is one of those below. */
enum { WHITE, BLACK, GREY, LIGHT_GREY, INVERTED, GREY_INVERTED, PATTERN };

/* Eight rows of eight dots, over and over. The first two are all white and all
 * black. */
#define PATTERNS 16
extern const unsigned char patterns[PATTERNS][8];

void fill(int x, int y, int w, int h, int color);
void frame(int x, int y, int w, int h);                 /* one dot wide */
void draw_box(int x, int y, int w, int h, int pen, int color);
void fill_round(int x, int y, int w, int h, int radius, int color);
void fill_oval(int x, int y, int w, int h, int color);
/* The outline of that, so many dots wide. */
void draw_oval(int x, int y, int w, int h, int pen, int color);
/* With a pen of so many dots in the square. */
void draw_line(int x0, int y0, int x1, int y1, int pen);
/* With any pen. */
struct pen {
    int size, round, color;
};
void draw_stroke(int x0, int y0, int x1, int y1, const struct pen *pen);

/* Up to 32 dots of a row, the leftmost in the highest bit: only those that
 * are 1 are drawn, in BLACK or WHITE, or with GREY every other one of them. */
void draw_row(int x, int y, unsigned bits, int color);
/* All of another picture, also what is white in it. */
void draw_bitmap(const struct bitmap *b, int x, int y);
/* Only what is black in it, in BLACK or WHITE. */
void draw_dots(const struct bitmap *b, int x, int y, int color);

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
 * the right of each letter. GREY is for what can't be chosen now; only the
 * system font can still be read then. */
int draw_text(int font, int x, int y, const char *s, int color);
int draw_bytes(int font, int x, int y, const char *s, int n, int color);
int text_width(int font, const char *s);
int bytes_width(int font, const char *s, int n);
int char_width(int font, unsigned c);

/* The same for pages. BOLD is a dot wider for each character, but not in the
 * terminal's font, and the line below makes room for what hangs down, or where
 * nearly everything does, it is two rows lower. */
#define BOLD       1
#define UNDERLINED 2
int draw_styled(int font, int x, int y, const char *s, int n, int style);

/* How many of the n bytes are characters that fit into so many dots? */
int bytes_that_fit(int font, const char *s, int n, int width);
/* The place between two characters that is closest to x, counted in bytes. */
int byte_at(int font, const char *s, int n, int x);

/* No wider than width; what is too long has an ellipsis in the middle, as the
 * end of a name can be what matters: "copy 2.txt". */
enum { LEFT, CENTER, RIGHT };
void draw_text_in(int font, int x, int y, int width, const char *s, int color,
                  int place);

/* How many of the n bytes go into one line: up to a newline or, if there is
 * more than fits, up to a space, which then belongs to neither line. */
int bytes_in_line(int font, const char *s, int n, int width);
/* In several lines, broken between words and at each newline. Returns their
 * height. With height_only nothing is drawn. */
int draw_paragraph(int font, int x, int y, int width, const char *s,
                   int height_only);

/* A list to choose from while it is closed: what is chosen, with its foot in
 * this row, and an arrow. See choose_from in desktop.h. */
void draw_list(const struct rect *r, int foot, const char *chosen, int color);

/* n characters of code page 437 for the terminal's screen. The ground is
 * drawn as well. */
#define CELL_INVERSE 1
#define CELL_BOLD    2
void draw_cells(int x, int y, const unsigned char *s, int n, int style);
/* The same character in Unicode. */
unsigned cell_char(unsigned char c);

/* ---- on paper ----------------------------------------------------------- */

/* From now on, until draw_into, everything here goes on a page of pdf.h, and
 * what has no better place there into this bitmap of it. The paper is white:
 * what is white in a picture or a pattern isn't drawn, and nothing that is
 * white covers letters, pictures or patterns. */
void draw_on_paper(const struct bitmap *shapes);
extern int on_paper;

/* A letter has a number in its font, below 512: its character in Unicode as far
 * as that is below 0x180, or 0 if the font hasn't got it. All looks that it can
 * have are drawings of their own. */
enum { AS_IT_IS, IN_BOLD, GREY_EVEN, GREY_ODD, LOOKS };
#define LETTER_ROWS 16
/* Its rows, the leftmost dot in the highest bit, and its character. Returns how
 * wide it is. */
int letter_dots(int font, int look, int number, unsigned rows[LETTER_ROWS],
                unsigned *c);
int letter_foot(int font);      /* this row is the first one below its foot */

/* The drawings: see font_system.c. */
extern const char *const font_system_drawing[];
extern const char *const font_small_drawing[];
extern const char *const font_terminal_drawing[];

#endif
