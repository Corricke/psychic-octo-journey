#ifndef DESKTOP_UNDO_H
#define DESKTOP_UNDO_H

#include "disk.h"

/*
 * What was done with files last, so that it can be taken back: one step, which
 * can be about many things. Like disk.c, this knows nothing of windows.
 */

/* What has happened to one of them. */
struct deed {
    struct deed *next;
    enum { MOVED, COPIED, MADE } what;  /* MADE: a new folder */
    int done;                   /* or it has been taken back */
    /* Where it is when it isn't done, and when it is. Once a copy is taken
     * back, it is in the trash, and a new folder is nowhere. There is room for
     * the number that a name can get in the trash. */
    char *path[2];
    size_t room;
    /* What the step has made, and what is there now: see look_at_deeds. */
    struct look {
        int is_there;
        unsigned start;         /* of a folder: see start_of. 0 for a file */
        unsigned mark;          /* the same as long as nobody changes it */
    } was, is;
    int is_short;               /* its name isn't all of it: see move_into */
};
extern struct deed *deeds;
#define EACH_DEED(d, is_done) \
    for (struct deed *d = deeds; d; d = d->next) \
        if (d->done == (is_done))

/* Another step begins. But if nothing comes of it, the last one stays. */
void new_step(void);
/* It is at `to` now. `from` is where it was, or what it was copied from, or
 * what a new folder was called first. Returns null if there isn't enough memory
 * for all of this step. Then none of it is known: nothing is ever taken back by
 * halves without a word. */
struct deed *add_deed(int what, const char *from, const char *to);
void forget_deeds(void);
/* What is in the trash is gone for good: forget that. */
void forget_trash(void);

/* At the end of a step, with made = 1: what has come of it? And before
 * turn_round: what is there now? 0 if it was stopped, as what is in the folders
 * that are copies counts as well. */
int look_at_deeds(int is_done, int made, may_go_on *go_on);
/* Take it back, or do it again. 1, or 0 if that isn't possible: then it is as
 * it was, and can be tried again. */
int turn_round(struct deed *d);

#endif
