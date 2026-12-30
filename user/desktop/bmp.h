#ifndef DESKTOP_BMP_H
#define DESKTOP_BMP_H

#include "canvas.h"

/* Pictures in files as other programs know them, too: .bmp, not compressed. */

/* No picture that Paint can show has a larger file. */
#define BMP_MOST (CANVAS_MOST * CANVAS_MOST * 4 + 65536)
extern const char bmp_too_large[];

/*
 * A new bitmap from an open file. Returns null, or what is wrong, to be said
 * after the name of the file. Black and white is read as it is, dot by dot:
 * then exact is 1. Colours and greys become black dots, more of them where it
 * is darker.
 */
const char *bmp_read(int fd, struct bitmap *b, int *exact);
int bmp_write(int fd, const struct bitmap *b);          /* 1 if it worked */

#endif
