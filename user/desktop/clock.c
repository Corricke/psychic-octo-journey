#include "desktop.h"

/* Clock: a round one with three hands, and the date. */

#define SIZE   112
#define HEIGHT (SIZE + 26)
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

static const char *date(void)
{
    static const char *const months[] = {
        "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December"
    };
    static char text[24];
    snprintf(text, sizeof(text), "%d %s %d", machine.day,
             months[machine.month - 1], machine.year);
    return text;
}

static const char *day_of_the_week(void)
{
    static const char *const days[] = {
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
        "Saturday"
    };
    /* The days since a year began in March: so the 29th of February, if there
     * is one, is the last day of the year before. */
    int year = machine.year - (machine.month < 3);
    int month = (machine.month + 9) % 12;
    return days[(year + year / 4 - year / 100 + year / 400 +
                 (month * 306 + 5) / 10 + machine.day + 2) % 7];
}

static void draw(struct window *w)
{
    fill_oval(5, 5, SIZE - 9, SIZE - 9, BLACK);
    fill_oval(7, 7, SIZE - 13, SIZE - 13, WHITE);
    for (int i = 0; i < 60; i += 5)
        draw_hand(i, i % 15 ? 44 : 41, 45, i % 15 ? 2 : 3);
    draw_hand(machine.hour % 12 * 5 + machine.minute / 12, 0, 24, 5);
    draw_hand(machine.minute, 0, 36, 3);
    draw_hand(machine.second, 0, 40, 1);
    draw_text_in(SMALL, 0, SIZE - 2, w->w, day_of_the_week(), BLACK, CENTER);
    draw_text_in(SMALL, 0, SIZE + 10, w->w, date(), BLACK, CENTER);
}

/* For a letter. */
static int can(struct window *w, int command)
{
    (void)w;
    return command == DO_COPY;
}

static void command(struct window *w, int command)
{
    (void)w;
    (void)command;
    set_clipboard(date(), (int)strlen(date()));
}

static const struct window_kind kind = {
    .draw = draw, .tick = redraw, .can = can, .command = command,
};

void open_clock(void)
{
    if (!raise_window(&kind))
        open_window(&kind, "Clock", SIZE + 1, HEIGHT, 0);
}
