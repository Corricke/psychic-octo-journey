#ifndef PICTURE_PICTURE_H
#define PICTURE_PICTURE_H

#include "../desktop/draw.h"    /* struct bitmap */

/*
 * Pictures that other computers have made: from the bytes of a file to black
 * and white dots, in the size that is wanted. This knows nothing of windows, of
 * the disk or the network, and it trusts nothing that is in the file.
 *
 *   GIF   all; of one that moves, the first picture
 *   PNG   all
 *   JPEG  baseline and progressive, in colour or grey. Not those for printing
 *         (CMYK), and not the kinds that nobody uses (arithmetic, lossless,
 *         12 bits)
 *   BMP   with 1, 4, 8, 24 or 32 bits for each dot, not packed
 *
 * What is transparent is white. What is only black and white, and isn't made
 * smaller, stays exactly as it is. An icon that is pale all over gets darker.
 *
 * It is used like this, once all the bytes are there:
 *
 *     int w, h;
 *     if (picture_size(bytes, n, &w, &h) > 0) {
 *         picture_fit(&w, &h, 0, 0, 400);
 *         r = picture_begin(bytes, n, w, h);
 *     }
 *
 * and then, whenever there is time, as long as it says PICTURE_BUSY:
 *
 *     switch (picture_work(r)) {
 *     case PICTURE_DONE:
 *         picture_take(r, &dots);
 *         picture_end(r);
 *         ... draw_bitmap(&dots, x, y) as often as needed, and at the end
 *         free(dots.words)
 *     case PICTURE_FAILED:
 *         ... picture_problem(r) says why
 *         picture_end(r);
 *
 * To show it in another size, begin again with the same bytes.
 */

/* What is it? The first 8 bytes say that, never a name or a type. */
enum picture_kind {
    PICTURE_UNKNOWN, PICTURE_GIF, PICTURE_PNG, PICTURE_JPEG, PICTURE_BMP
};
enum picture_kind picture_kind(const void *bytes, int n);
/* The same for a server that wants to know what can be read here. */
#define PICTURE_TYPES "image/png, image/jpeg, image/gif, image/bmp"

/* How many dots does it have? Returns 1 if w and h are there now, and 0 if that
 * comes later than in these n bytes: ask again when there are more. (Most say
 * it in the first 30, but a JPEG can have 100 KB in front of it.) -1 if there
 * is nothing to be read, ever. This takes no time. */
int picture_size(const void *bytes, int n, int *w, int *h);

/* How large is it shown? w and h are its own size before, and then the one for
 * picture_begin. The page may want another width or height: 0 if it doesn't
 * say, and if it says only one of them, the other one follows. What is wider
 * than `widest` gets smaller, all of it. Neither is ever 0. */
void picture_fit(int *w, int *h, int want_w, int want_h, int widest);

/*
 * Begin to read it, in this size. Null if there isn't enough memory even for
 * that. Everything else that can be wrong comes out later. The bytes aren't
 * copied: they have to stay where they are until picture_end.
 */
struct picture_reader;
struct picture_reader *picture_begin(const void *bytes, int n, int w, int h);

/*
 * Go on for 1 to 2 ms in QEMU without KVM. The next call can be at any time.
 *
 * A photo of 3000 x 2000 dots takes 0.1 to 0.3 s as a JPEG, and 0.6 to 0.9 s as
 * GIF or PNG. What has more than 40 million dots fails at once, so a file that
 * only wants to be a nuisance can take some seconds, but not more.
 */
enum picture_state { PICTURE_BUSY, PICTURE_DONE, PICTURE_FAILED };
enum picture_state picture_work(struct picture_reader *r);

/* What is wrong, to be said after its name: "is damaged." Null if nothing is.
 * PICTURE_DONE can have a problem, too: then the file ends too early or has a
 * mistake somewhere, and the dots are what could be read. The rest is white. */
const char *picture_problem(const struct picture_reader *r);
extern const char picture_no_memory[];  /* this one can be over later */

/* The dots, only after PICTURE_DONE, and once. They belong to the caller from
 * now on, who has to free(dots->words). */
void picture_take(struct picture_reader *r, struct bitmap *dots);

/* Give back all memory, at any moment. Null is fine. */
void picture_end(struct picture_reader *r);

/*
 * So much memory has been taken until now, in bytes. Most of it comes with the
 * first calls, and none of it is given back before picture_end. When there
 * isn't enough, the picture has failed, and that is all.
 *
 * It is about 50 KB, with 4 bytes for each row and each column of the file, two
 * rows of the file in a PNG, and the dots themselves (W * H / 8 bytes). A photo
 * for a page needs 100 KB of that kind, and nothing more than 1.5 MB. Some come
 * in another order than from the top to the bottom, and need more:
 *   - interlaced GIF and PNG: 2 bytes for each dot on the screen
 *   - progressive JPEG: 2 bytes for each dot of the file, or 0.6 if it becomes
 *     at least 2 times smaller, 0.12 for 4 times and 0.03 for 8 times. For 480
 *     x 320 dots on the screen that is 1.5 MB at most
 * The file itself is there as well, and a program can't have more than 4 MB for
 * everything.
 */
unsigned picture_memory(const struct picture_reader *r);

#endif
