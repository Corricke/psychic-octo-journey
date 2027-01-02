#ifndef DESKTOP_WALK_H
#define DESKTOP_WALK_H

#include "disk.h"

/*
 * All that is in a folder, and in the folders there, as deep as they go. No
 * function calls itself for that, as the stack is small. What was found last
 * may be deleted before the next step, and somebody else may change anything:
 * what is left keeps its place in its folder.
 */
struct walk {
    char path[PATH_SIZE];       /* what this step is about */
    size_t top;                 /* the length of the first folder's path */
    int depth;                  /* so many folders further down */
    enum step {
        FIRST, A_FILE,
        INTO,                   /* a folder, before all that is in it, */
        OUT_OF,                 /* and once more after that */
        LOST,                   /* here it can't go on, but further up */
        LAST
    } step;
    struct dir_entry e;
    unsigned pos[PATH_SIZE / 2];        /* where to go on, at each depth */
};
void walk_into(struct walk *w, const char *folder);
enum step next_step(struct walk *w);
/* Is this step about something that no other was about? */
int is_next(const struct walk *w);
void walk_past(struct walk *w);         /* not into the folder of this step */

#endif
