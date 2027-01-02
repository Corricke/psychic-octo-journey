#ifndef DESKTOP_PRINT_H
#define DESKTOP_PRINT_H

#include "desktop.h"
#include "pdf.h"

/*
 * Save as PDF: what a window shows, on paper, in a file that other computers
 * know. A page is drawn with the functions of draw.h, as a window is, but what
 * they draw goes into the file: letters as letters, and the rest as shapes. So
 * what is on the paper looks as it does on the screen, dot for dot, with 72 of
 * them in an inch. There is room for PAPER_W and PAPER_H of them: 480 x 680, or
 * 80 letters of TERMINAL in a line.
 *
 * Nothing can be turned round on paper (INVERTED), and nothing is selected.
 */
struct printing {
    const char *what;           /* "note", for the question */
    const char *name;           /* for the file, without an ending. It is also
                                 * the title, */
    int unnamed;                /* unless it has none yet: then the name that
                                 * the file gets is */
    /* Draw this page, from 0 on: 0, 0 is at its left top, and there is room for
     * PAPER_W and PAPER_H. 0 if there is no such page: then nothing is
     * drawn. The pages are asked for one after the other. */
    int (*draw)(struct window *w, int page);
    int width, height;          /* of this room, if it isn't PAPER_W and
                                 * PAPER_H: then all of it is made larger or
                                 * smaller, to fill the paper */
    /* All that follows may be missing. */
    const char *path;           /* of the file in the window, or "": the new
                                 * one goes into the same folder */
    /* How much of it is on the pages so far, in thousandths? */
    int (*done)(struct window *w);
    /* This comes before the question, and with 0 after the last page: what the
     * window shows has to stay the same between them. */
    void (*hold)(struct window *w, int on);
    /* How much isn't there yet? It is asked again and again until that is 0,
     * while everything else goes on: with ALL_PAGES for what has to be known to
     * tell where pages end, and then for each page before it is drawn. */
    int (*waits)(struct window *w, int page);
#define ALL_PAGES -1
};

/* Ask for a name, and write the file. */
void save_as_pdf(struct window *w);

/* While a page is drawn: a click there leads to this address, which has to
 * begin with http. Does nothing on the screen. */
void link_area(const struct rect *r, const char *address);

#endif
