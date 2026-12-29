#ifndef DESKTOP_ART_H
#define DESKTOP_ART_H

#include "draw.h"

enum {
    OCTOPUS, BIG_OCTOPUS,
    /* icons, up to 32 x 32: they stand at the bottom of that square */
    DISK, FOLDER, OPEN_FOLDER, TEXT_FILE, PROGRAM, OTHER_FILE, BIN, FULL_BIN,
    SNAKE, BLOCKS, CALC, EDIT,  /* programs, too */
    NOTE, CAUTION, STOP,
    /* for lists, up to 12 x 10 */
    SMALL_FOLDER, SMALL_TEXT_FILE, SMALL_PROGRAM, SMALL_OTHER_FILE,
    /* pointers, see show_pointer in window.c */
    ARROW, BEAM, WAIT,
    PICTURES
};

extern struct picture art[PICTURES];

void load_art(void);

#endif
