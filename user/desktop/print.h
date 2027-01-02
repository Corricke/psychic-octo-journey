#ifndef DESKTOP_PRINT_H
#define DESKTOP_PRINT_H

#include "desktop.h"

/*
 * Save as PDF: what a window shows, on paper, in a file that other computers
 * know. A page is drawn with the functions of draw.h, as a window is, but what
 * they draw goes into the file: letters as letters, and the rest as shapes. So
 * what is on the paper looks as it does on the screen, dot for dot, with 72 of
 * them in an inch.
 *
 * Nothing can be turned round on paper (INVERTED), and nothing is selected.
 */
#define PAPER_W 480             /* dots for drawing: 80 letters of TERMINAL */
#define PAPER_H 680

struct printing {
    const char *what;           /* "note", for the question */
    const char *name;           /* for the file, without an ending */
    /* Draw this page, from 0 on: 0, 0 is at its left top, and there is room for
     * PAPER_W and PAPER_H. 0 if there is no such page: then nothing is
     * drawn. The pages are asked for one after the other. */
    int (*draw)(struct window *w, int page);
    int width, height;          /* of this room, if it isn't PAPER_W and
                                 * PAPER_H: then all of it is made larger or
                                 * smaller, to fill the paper */
};

/* Ask for a name, and write the file. */
void save_as_pdf(struct window *w);

/* While a page is drawn: a click there leads to this address. Does nothing on
 * the screen. */
void link_area(const struct rect *r, const char *address);

#endif
