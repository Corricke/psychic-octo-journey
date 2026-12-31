#ifndef PICTURE_PICTURE_H
#define PICTURE_PICTURE_H

#include "../desktop/draw.h"    /* struct bitmap */

/*
 * Pictures from files that other computers have made: from the bytes of one to
 * black and white dots, in the size that is wanted. This knows nothing of
 * windows, of the disk or the network, and it trusts nothing that is in a file.
 *
 *   GIF   all; of one that moves, the first picture
 *   PNG   all
 *   JPEG  baseline and progressive, in colour or grey. Not those for printing
 *         (CMYK), and not the kinds that nobody uses (arithmetic, lossless,
 *         12 bits)
 *   BMP   with 1, 4, 8, 24 and 32 bits for each dot, not compressed
 *
 * How to use it, once all the bytes are there:
 *
 *     int w, h;
 *     if (picture_size(bytes, n, &w, &h) > 0) {
 *         picture_fit(&w, &h, 0, 0, 400);
 *         r = picture_begin(bytes, n, w, h);
 *     }
 *     ... and then, whenever there is time:
 *     switch (picture_work(r)) {
 *     case PICTURE_BUSY:   there is more to do: call it again soon
 *     case PICTURE_FAILED: picture_problem(r) says why. picture_end(r)
 *     case PICTURE_DONE:   picture_take(r, &dots); picture_end(r)
 *     }
 *     ... draw_bitmap(&dots, x, y) as often as needed, and free(dots.words)
 */

/* What is it? The first bytes say that, never a name or a type: 8 of them are
 * enough. */
enum picture_kind {
    PICTURE_UNKNOWN, PICTURE_GIF, PICTURE_PNG, PICTURE_JPEG, PICTURE_BMP
};
enum picture_kind picture_kind(const void *bytes, int n);

/* How many dots does it have? 1 if w and h are there now. 0 if that comes in
 * later bytes than these n: ask again when there are more (most have it in the
 * first 30, but a JPEG can have 100 KB before it). -1 if there is nothing to be
 * read here, ever. It is quick, so it can be asked for each piece that comes. */
int picture_size(const void *bytes, int n, int *w, int *h);

/* How large is it shown? w and h are its own size before, and then the one that
 * picture_begin gets. The page may want another width or height (0: it says
 * nothing. With only one of them the other one follows). What is wider than
 * `widest` gets smaller, all of it. Neither is ever 0. */
void picture_fit(int *w, int *h, int want_w, int want_h, int widest);

/*
 * Begin to read it, in this size. Null if there isn't enough memory even for
 * that. Everything else that can be wrong comes out later. The bytes aren't
 * copied: they have to stay where they are until picture_end.
 */
struct picture_reader;
struct picture_reader *picture_begin(const void *bytes, int n, int w, int h);

/* Goes on for 1 to 2 ms in QEMU without KVM. Nothing is lost if it isn't called
 * for a long time. */
enum picture_state { PICTURE_BUSY, PICTURE_DONE, PICTURE_FAILED };
enum picture_state picture_work(struct picture_reader *r);

/* What is wrong, to be said after its name: "is damaged." Null if nothing is.
 * It can also be there with PICTURE_DONE: then the picture ends too early, and
 * the rest of it is white. */
const char *picture_problem(const struct picture_reader *r);

/* The dots, only once and only with PICTURE_DONE. They belong to the caller
 * from now on: free(dots->words). */
void picture_take(struct picture_reader *r, struct bitmap *dots);

/* Gives back all memory, at any moment. Null is fine. */
void picture_end(struct picture_reader *r);

/*
 * How much memory has it taken, in bytes, with the dots? Nearly all of it is
 * taken in picture_begin or, for a JPEG, soon after; nothing is given back
 * before picture_end. What there isn't enough memory for has failed, and
 * nothing has been lost.
 */
unsigned picture_memory(const struct picture_reader *r);

#endif
