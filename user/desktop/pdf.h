#ifndef DESKTOP_PDF_H
#define DESKTOP_PDF_H

#include "draw.h"

/*
 * A file in PDF, for other computers. It is written as it grows: what stays in
 * memory is one page with only its shapes, and where each part of the file
 * begins. This knows nothing of windows.
 */

/* Where the dots of a page are on the paper, whose size is given in points: 72
 * in an inch. It is as wide as A4 and as high as US Letter, so it fits on
 * both. */
#define PAPER_W     480
#define PAPER_H     680
#define SHEET_W     595
#define SHEET_H     792
#define SHEET_LEFT  57
#define SHEET_ABOVE 48
#define NUMBER_GAP  20          /* between the page and its number */

/* A file that is open for writing gets this title. */
void pdf_begin(int fd, const char *title);
/* What is drawn now goes on the next page, which has so many dots, as each of
 * them has: they are made larger or smaller to fill PAPER_W or PAPER_H. 0 if
 * that can't be. */
int pdf_page(int w, int h);
/* The page is ready, or there is none, and nothing was drawn. It gets a number,
 * the first one only if there is another one. */
void pdf_page_ends(int is_there);
/* After a 0 the file is worth nothing: the kernel has said why, or there isn't
 * enough memory. With pdf_ends all of it is written, or if not `all`, it isn't
 * needed any more. */
int pdf_works(void);
int pdf_ends(int all);

/* ---- what is drawn ------------------------------------------------------ */

/*
 * While a page is drawn, draw.c and text.c put letters, pictures and patterns
 * here. All else is in the page's bitmap, as it would be on the screen, and
 * becomes shapes when the page ends. All places are in dots on the page, and
 * none is outside of it.
 */
struct letter {
    int font, look;
    int number, width;          /* see letter_dots in draw.h */
    unsigned c;                 /* what it stands for, if its number is 0 */
};
void pdf_letter(const struct letter *l, int x, int y);
/* This part of a picture that lies at x, y; or with this pattern, of none. */
void pdf_dots(const struct rect *r, const struct bitmap *b, int x, int y,
              const unsigned char *pattern);
/* A link to this address, which has to be one for the network. */
void pdf_link(const struct rect *r, const char *address);

#endif
