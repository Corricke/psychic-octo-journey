#include "desktop.h"

/* Puzzle: slide the tiles until they are in order. */

#define SIDE 4
#define TILE 34                 /* with a dot between two of them */
#define EDGE 6
#define ALL  (SIDE * SIDE)

static unsigned char tiles[ALL];        /* 0 is the gap */
static int moves;
static unsigned random;

/* The tile there and all between it and the gap move by one. 0 if they aren't
 * in one row or column. */
static int slide(int place)
{
    int gap = 0;
    while (tiles[gap])
        gap++;
    int step = place / SIDE == gap / SIDE ? 1 :
               place % SIDE == gap % SIDE ? SIDE : 0;
    if (!step || place == gap)
        return 0;
    if (place < gap)
        step = -step;
    for (; gap != place; gap += step)
        tiles[gap] = tiles[gap + step];
    tiles[place] = 0;
    return 1;
}

static int solved(void)
{
    for (int i = 0; i < ALL - 1; i++)
        if (tiles[i] != i + 1)
            return 0;
    return 1;
}

/* Only from moves: half of all arrangements can't be solved. */
static void shuffle(void)
{
    for (int i = 0; i < ALL; i++)
        tiles[i] = (unsigned char)((i + 1) % ALL);
    random += ticks();
    for (int done = 0; done < 300 || solved();) {
        random = random * 1103515245 + 12345;
        done += slide((int)(random >> 16) % ALL);
    }
    moves = 0;
}

static void draw(struct window *w)
{
    fill(0, 0, w->w, w->h, GREY);
    for (int i = 0; i < ALL; i++) {
        int x = EDGE + i % SIDE * TILE, y = EDGE + i / SIDE * TILE;
        char text[4];
        if (!tiles[i])
            continue;
        fill_round(x, y, TILE - 1, TILE - 1, 4, BLACK);
        fill_round(x + 1, y + 1, TILE - 4, TILE - 4, 3, WHITE);
        snprintf(text, sizeof(text), "%d", tiles[i]);
        draw_text_in(SYSTEM, x, y + 8, TILE - 2, text, BLACK, CENTER);
    }
}

static void move(struct window *w, int place)
{
    char text[80];
    if (!slide(place))
        return;
    moves++;
    redraw(w);
    if (!solved())
        return;
    snprintf(text, sizeof(text), "That's it! You did it in %d moves.", moves);
    if (ask(NOTE, text, "New Puzzle|OK") == 0) {
        shuffle();
        redraw(w);
    }
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    (void)clicks;
    (void)mods;
    x = (x - EDGE) / TILE;
    y = (y - EDGE) / TILE;
    if (x < SIDE && y < SIDE)
        move(w, y * SIDE + x);
}

/* The arrows say where a tile goes. */
static void key(struct window *w, int key, const struct event *e)
{
    int gap = 0;
    (void)e;
    while (tiles[gap])
        gap++;
    if (key == KEY_UP && gap / SIDE < SIDE - 1)
        move(w, gap + SIDE);
    else if (key == KEY_DOWN && gap / SIDE > 0)
        move(w, gap - SIDE);
    else if (key == KEY_LEFT && gap % SIDE < SIDE - 1)
        move(w, gap + 1);
    else if (key == KEY_RIGHT && gap % SIDE > 0)
        move(w, gap - 1);
}

static const struct window_kind kind = {
    .draw = draw, .click = click, .key = key,
};

void open_puzzle(void)
{
    int side = SIDE * TILE - 1 + 2 * EDGE;
    if (raise_window(&kind))
        return;
    shuffle();
    open_window(&kind, "Puzzle", side, side, 0);
}
