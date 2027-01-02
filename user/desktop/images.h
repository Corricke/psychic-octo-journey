#ifndef DESKTOP_IMAGES_H
#define DESKTOP_IMAGES_H

#include "html.h"

/*
 * The pictures of a page: they are loaded, read and given to the page as dots,
 * a little at each call. Only those in the window and shortly below it are
 * asked for, and others when somebody scrolls there.
 *
 * What was loaded stays as long as there is room: the dots, and the file in
 * case the window gets another width. All pages together may keep 1 MB that
 * isn't needed now, or half of what is free on a small computer. If it is more,
 * or if anybody else needs memory (see out_of_memory in lib.h), what hasn't been
 * seen for the longest time goes, and is loaded once more if it is needed
 * again.
 */

#define AT_ONCE 4               /* so many come at a time */

struct images {
    struct page *page;          /* null: there is nothing to do */
    struct coming {
        int file;               /* its number in the page, or -1 */
        struct http *http;      /* from here, or null, */
        int fd;                 /* or from here, or -1 */
        unsigned length;        /* of a file on the disk */
        char *bytes;            /* so far; or null */
        int size, room;
        int waits;              /* for more room, */
        unsigned waited;        /* and when it did so last, or 0 */
        int alone;              /* no other one of the page came with it */
    } coming[AT_ONCE];
    int encrypted;              /* as the page is, so they have to be, too */
    int stopped;                /* nobody wants more of them than are here */
    int modest;                 /* there wasn't enough memory for several at a
                                 * time: now they come one after the other */
    int top, bottom;            /* these lines were looked at last, */
    int fitted;                 /* when the pictures had these sizes, */
    unsigned seen;              /* and that was this look among all looks */
    int look;                   /* it is time to look again */
    int turn;
    int wants;                  /* something can't begin yet, as others have to
                                 * end first: */
    unsigned asked, served;     /* when one was to be read, or 0, and at which
                                 * look the last one began */
    int arrived;                /* there are new dots in the page */
    const char *problem;        /* why the last one can't be shown: "is
                                 * damaged." */
    struct images *next;
};

/* A page is shown now, or it isn't any more: that comes before html_free. If it
 * has come `encrypted`, nothing else may be in it: for all pictures https is
 * asked, whatever their addresses say. */
void images_begin(struct images *m, struct page *p, int encrypted);
void images_end(struct images *m);

/*
 * Do a little for the lines from top to bottom. The links in the page begin at
 * `base`, and so many more files and connections may be opened now, or with
 * NOT_NOW none, and nobody waits for that. Returns in how many ticks there is
 * more to do.
 *
 * With EACH_ONCE instead of the bottom, each picture of the page is read once.
 * After that its size is known, and it can go again.
 */
#define NOT_NOW (-1000)
#define EACH_ONCE 0x7FFFFFFF
unsigned images_work(struct images *m, const char *base, int top, int bottom,
                     int most);

int images_open(const struct images *m);        /* files and connections */
int images_busy(const struct images *m);
int images_unread(const struct images *m);      /* so many haven't been here */
/* While this isn't 0, all that has come stays as long as there is memory. */
extern int images_stay;
/* What isn't here yet comes later, or with `for_good` never. */
void images_pause(struct images *m, int for_good);
/* Close one connection, for something that is more important. 0 if there is
 * none. */
int images_give_way(struct images *m);

#endif
