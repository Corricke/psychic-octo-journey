#include "desktop.h"

/* Clock: a round one with three hands. */

#define SIZE   112
#define MIDDLE (SIZE / 2)

/* The sine of so many sixtieths of a turn, times 1024. */
static int sine(int i)
{
    static const short quarter[] = {
        0, 107, 213, 316, 416, 512, 602, 685, 761, 828, 887, 935, 974, 1002,
        1018, 1024
    };
    i %= 60;
    return i <= 15 ? quarter[i] : i <= 30 ? quarter[30 - i] : -sine(i - 30);
}

/* A line from the middle, or from further out. */
static void draw_hand(int sixtieth, int from, int to, int pen)
{
    int x = sine(sixtieth), y = -sine(sixtieth + 15);
    int half = 512;                     /* to round, not to cut off */
    draw_line(MIDDLE + (x * from + (x < 0 ? -half : half)) / 1024,
              MIDDLE + (y * from + (y < 0 ? -half : half)) / 1024,
              MIDDLE + (x * to + (x < 0 ? -half : half)) / 1024,
              MIDDLE + (y * to + (y < 0 ? -half : half)) / 1024, pen);
}

static void draw(struct window *w)
{
    (void)w;
    fill_oval(5, 5, SIZE - 9, SIZE - 9, BLACK);
    fill_oval(7, 7, SIZE - 13, SIZE - 13, WHITE);
    for (int i = 0; i < 60; i += 5)
        draw_hand(i, i % 15 ? 44 : 41, 45, i % 15 ? 2 : 3);
    draw_hand(machine.hour % 12 * 5 + machine.minute / 12, 0, 24, 5);
    draw_hand(machine.minute, 0, 36, 3);
    draw_hand(machine.second, 0, 40, 1);
}

static const struct window_kind kind = { .draw = draw, .tick = redraw };

void open_clock(void)
{
    if (!raise_window(&kind))
        open_window(&kind, "Clock", SIZE + 1, SIZE + 1, 0);
}
