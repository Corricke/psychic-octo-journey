#include "desktop.h"

/* Terminal: the text screen in a window. */

static void draw(struct window *w)
{
    (void)w;
}

static const struct window_kind kind = { .flags = ALL_KEYS, .draw = draw };

void open_terminal(void)
{
    if (!raise_window(&kind))
        open_window(&kind, "Terminal", 486, 256, 0);
}

void run_in_terminal(const char *command)
{
    (void)command;
    open_terminal();
}
