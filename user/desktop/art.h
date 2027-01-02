#ifndef DESKTOP_ART_H
#define DESKTOP_ART_H

#include "draw.h"

#define ERASERS 4
extern const int erasers[ERASERS];      /* the sizes that Paint has, in dots */

enum {
    OCTOPUS, BIG_OCTOPUS,
    /* icons, up to 32 x 32: they stand at the bottom of that square */
    DISK, FOLDER, OPEN_FOLDER, TEXT_FILE, BASIC_FILE, PICTURE_FILE,
    WEB_PICTURE, WEB_FILE, PDF_FILE, SHEET_FILE, PROGRAM, OTHER_FILE, BIN,
    FULL_BIN,
    SNAKE, BLOCKS, CALC, EDIT,  /* programs, too */
    NOTE, CAUTION, STOP,
    /* for lists, up to 12 x 10 */
    SMALL_FOLDER, SMALL_TEXT_FILE, SMALL_BASIC_FILE, SMALL_PICTURE_FILE,
    SMALL_WEB_FILE, SMALL_PDF_FILE, SMALL_SHEET_FILE, SMALL_PROGRAM,
    SMALL_OTHER_FILE,
    /* the tools of Paint, up to 20 x 18, in the order of its window */
    SELECT_TOOL, HAND_TOOL, PENCIL_TOOL, BRUSH_TOOL, SPRAY_TOOL, ERASER_TOOL,
    LINE_TOOL, FILL_TOOL, TEXT_TOOL, ZOOM_TOOL, BOX_TOOL, FULL_BOX_TOOL,
    OVAL_TOOL, FULL_OVAL_TOOL,
    /* the buttons of Web */
    BACK_SIGN, FORWARD_SIGN, HOME_SIGN, RELOAD_SIGN, STOP_SIGN,
    LOCK_SIGN,
    /* and in its pages, for a picture that isn't there yet */
    PICTURE_SIGN,
    /* pointers, see show_pointer in window.c. The last one is there in four
     * sizes, for the eraser. */
    ARROW, BEAM, WAIT, CROSS, PALM, FINGER, WIDEN, SQUARE,
    PICTURES = SQUARE + ERASERS
};

extern struct picture art[PICTURES];

void load_art(void);

#endif
