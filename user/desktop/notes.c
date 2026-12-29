#include "desktop.h"

/* Notes: a text in a window. */

static void draw(struct window *w)
{
    (void)w;
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES, .min_w = 120, .min_h = 64, .line = 11,
    .draw = draw,
};

/* A new, empty text. */
void open_notes(void)
{
    open_window(&kind, "Untitled", 330, 220, 0);
}

void open_document(const char *path)
{
    open_window(&kind, path, 330, 220, 0);
}

void path_changed(const char *from, const char *to)
{
    (void)from;
    (void)to;
}
