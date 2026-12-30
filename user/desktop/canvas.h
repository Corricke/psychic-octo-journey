#ifndef DESKTOP_CANVAS_H
#define DESKTOP_CANVAS_H

#include "draw.h"

/*
 * A picture for Paint, and the steps that lead back to what it was. This
 * knows nothing of windows and files.
 *
 * All that is drawn until canvas_done is one step. As long as it goes on, what
 * was there before isn't lost: so a shape can follow the mouse.
 */

#define CANVAS_MOST 1024        /* dots in each direction */

struct canvas {
    struct bitmap dots;
    struct bitmap before;       /* the same without this step, */
    struct rect changed;        /* which has only changed this; w is 0 if
                                 * nothing has */
    struct step *undo, *redo;   /* the next ones */
    int last_id, bottom, saved;
};

/* A white one. 0 if there isn't enough memory. free(b->words) ends it. */
int new_bitmap(struct bitmap *b, int w, int h);
/* Is this dot black? It has to be in there. */
int dot(const struct bitmap *b, int x, int y);

/* Takes over a picture, also if there isn't enough memory for it: 0. */
int canvas_init(struct canvas *c, const struct bitmap *b);
void canvas_free(struct canvas *c);

/* Something is drawn there. */
void canvas_touch(struct canvas *c, const struct rect *r);
/* Everything as it was before this step. Returns where that is. */
struct rect canvas_take_back(struct canvas *c);
/* The step ends here. 0 if there isn't enough memory to undo it later: then
 * it goes on, and may be taken back, or ends with canvas_keep. After that,
 * nothing can be undone. */
int canvas_done(struct canvas *c);
void canvas_keep(struct canvas *c);
/* The same again takes it back: these return where. */
struct rect canvas_undo(struct canvas *c);
struct rect canvas_redo(struct canvas *c);

/* Everything around this dot that has its colour and hangs together. A 0
 * says that there isn't enough memory. */
int canvas_fill(struct canvas *c, int x, int y, const unsigned char *pattern);

int canvas_changed(const struct canvas *c);     /* since canvas_saved */
void canvas_saved(struct canvas *c);

#endif
