#include "desktop.h"

/* About OctoOS: its version, and how much room there is. */

static void draw_line_of(const char *name, int y, unsigned total,
                         unsigned left)
{
    char size[24], text[64];
    draw_text_in(SMALL, 0, y, 58, name, BLACK, RIGHT);
    frame(66, y + 1, 72, 9);
    if (left == (unsigned)-1 || !total) {
        draw_text(SMALL, 146, y, "?", BLACK);
        return;
    }
    fill(67, y + 2, (int)(70 * ((total - left) / 64) / (total / 64 + 1)), 7,
         GREY);
    size_text(size, left);
    snprintf(text, sizeof(text), "%s free", size);
    draw_text(SMALL, 146, y, text, BLACK);
}

static void draw(struct window *w)
{
    char text[32];
    draw_text_in(SYSTEM, 0, 10, w->w, "OctoOS", BLACK, CENTER);
    snprintf(text, sizeof(text), "Version %s", machine.version);
    draw_text_in(SMALL, 0, 27, w->w, text, BLACK, CENTER);
    fill(16, 46, w->w - 32, 1, GREY);
    draw_line_of("Memory", 55, machine.memory_total, machine.memory_free);
    draw_line_of("Disk", 71, machine.disk_total, machine.disk_free);
}

static const struct window_kind kind = { .draw = draw, .tick = redraw };

void open_about(void)
{
    if (!raise_window(&kind))
        open_window(&kind, "About OctoOS", 224, 92, 0);
}
