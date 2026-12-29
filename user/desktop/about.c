#include "desktop.h"

/* About OctoOS: its version, and how much room there is. */

#define WIDTH 224
#define BAR   72

/* The kernel has no use for more memory than this, in KiB. */
#define MOST_MEMORY (72 * 1024)

/* A bar, grey as far as it is used, and what is left. */
static void draw_room(int y, const char *name, unsigned total, unsigned left)
{
    char size[24], text[64] = "?";
    draw_text_in(SMALL, 0, y, 58, name, BLACK, RIGHT);
    frame(66, y + 1, BAR, 9);
    if (left <= total && total) {
        unsigned used = (total - left) / 64 * (BAR - 2) / (total / 64 + 1);
        fill(67, y + 2, (int)used, 7, GREY);
        size_text(size, left);
        snprintf(text, sizeof(text), "%s free", size);
    }
    draw_text(SMALL, 66 + BAR + 8, y, text, BLACK);
}

static void draw(struct window *w)
{
    unsigned memory = machine.memory_total;
    char text[32];
    draw_text_in(SYSTEM, 0, 10, w->w, "OctoOS", BLACK, CENTER);
    snprintf(text, sizeof(text), "Version %s", machine.version);
    draw_text_in(SMALL, 0, 27, w->w, text, BLACK, CENTER);
    fill(16, 46, w->w - 32, 1, GREY);
    draw_room(55, "Memory", memory > MOST_MEMORY ? MOST_MEMORY : memory,
              machine.memory_free);
    draw_room(71, "Disk", machine.disk_total, machine.disk_free);
}

/* As if it was a dialog. */
static void key(struct window *w, int key, const struct event *e)
{
    (void)e;
    if (key == '\n' || key == 27)
        close_window(w);
}

static const struct window_kind kind = {
    .draw = draw, .key = key, .tick = redraw,
};

void open_about(void)
{
    if (!raise_window(&kind))
        open_window(&kind, "About OctoOS", WIDTH, 92, 0);
}
