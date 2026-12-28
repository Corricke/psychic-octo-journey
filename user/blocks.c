#include "game.h"

/* blocks: pieces fall, and full rows go away. */

#define WIDTH  12               /* a cell is two columns wide */
#define HEIGHT 20
#define LEFT   20               /* the field on the screen */
#define TOP    2
#define PANEL  52

/* Each one fills a square of size * size cells, in which it turns. */
static const struct shape {
    int size;
    const char *cells;
    int color;
} shapes[] = {
    { 4, "    " "####" "    " "    ", GREEN },
    { 3, "   " "###" "   ",           MAGENTA },
    { 3, "#  " "###" "   ",           CYAN },
    { 3, "  #" "###" "   ",           YELLOW },
    { 3, " # " "###" "   ",           RED },
    { 3, " ##" "## " "   ",           WHITE },
    { 3, "## " " ##" "   ",           BLUE },
    { 2, "##" "##",                   MAGENTA },
    { 2, "# " "##",                   GREEN },
};
#define SHAPES ((int)(sizeof(shapes) / sizeof(shapes[0])))

static unsigned char field[HEIGHT][WIDTH];      /* the colours, 0 if empty */
static const struct shape *piece, *next;
static int x, y, turned;        /* the piece's square, and quarter turns */
static int bag[SHAPES], in_bag; /* the shapes still to come before all of */
                                /* them come again */
static int rows;                /* that were cleared */
static unsigned score;

static const struct note land_tune[] = { {110, 3}, {0, 0} };
static const struct note row_tune[] = { {660, 5}, {990, 8}, {0, 0} };
static const struct note level_tune[] = {
    {523, 6}, {659, 6}, {784, 6}, {1047, 14}, {0, 0}
};
static const struct note over_tune[] = {
    {392, 12}, {330, 12}, {262, 12}, {131, 40}, {0, 0}
};

static int level(void)
{
    return game_level(rows / 8);
}

/* Ticks for which a piece stays in a row. */
static unsigned pace(void)
{
    static const unsigned char ticks[LEVELS] = {
        70, 58, 48, 40, 33, 27, 22, 17, 13, 9
    };
    return ticks[level() - 1];
}

/* Is there a part of the shape in row r and column c of its square? */
static int part(const struct shape *s, int turns, int r, int c)
{
    int last = s->size - 1, old;
    for (; turns; turns--) {    /* where was it before the last turn? */
        old = r;
        r = last - c;
        c = old;
    }
    return r >= 0 && r <= last && c >= 0 && c <= last &&
           s->cells[r * s->size + c] == '#';
}

static int fits(int to_x, int to_y, int turns)
{
    for (int r = 0; r < piece->size; r++)
        for (int c = 0; c < piece->size; c++) {
            if (!part(piece, turns, r, c))
                continue;
            int fx = to_x + c, fy = to_y + r;
            if (fx < 0 || fx >= WIDTH || fy < 0 || fy >= HEIGHT ||
                field[fy][fx])
                return 0;
        }
    return 1;
}

static int move(int by_x, int by_y)
{
    if (!fits(x + by_x, y + by_y, turned))
        return 0;
    x += by_x;
    y += by_y;
    return 1;
}

/* A quarter turn, if need be a little to the side. */
static void rotate(void)
{
    static const signed char aside[] = { 0, -1, 1, -2, 2 };
    int to = (turned + 1) % 4;
    for (int i = 0; i < 5; i++)
        if (fits(x + aside[i], y, to)) {
            x += aside[i];
            turned = to;
            return;
        }
}

static const struct shape *take_shape(void)
{
    if (!in_bag)
        while (in_bag < SHAPES) {
            bag[in_bag] = in_bag;
            in_bag++;
        }
    int i = (int)game_random((unsigned)in_bag), s = bag[i];
    bag[i] = bag[--in_bag];
    return &shapes[s];
}

/* Returns 0 if there is no room for it. */
static int new_piece(void)
{
    piece = next;
    next = take_shape();
    x = (WIDTH - piece->size) / 2;
    y = 0;
    turned = 0;
    return fits(x, y, turned);
}

static void show(void)
{
    draw_clear();
    draw_status("BLOCKS", score, level());
    for (int r = 0; r < HEIGHT; r++) {
        draw(TOP + r, LEFT - 2, ON(CYAN), "  ");
        draw(TOP + r, LEFT + 2 * WIDTH, ON(CYAN), "  ");
        for (int c = 0; c < WIDTH; c++) {
            int color = field[r][c];
            if (!color && part(piece, turned, r - y, c - x))
                color = piece->color;
            if (color)
                draw(TOP + r, LEFT + 2 * c, BRIGHT + color + ON(color), "[]");
            else
                draw(TOP + r, LEFT + 2 * c, BRIGHT + BLACK, " .");
        }
    }
    for (int c = -1; c <= WIDTH; c++)
        draw(TOP + HEIGHT, LEFT + 2 * c, ON(CYAN), "  ");

    draw(TOP + 1, PANEL, WHITE, "Next");
    for (int r = 0; r < next->size; r++)
        for (int c = 0; c < next->size; c++)
            if (part(next, 0, r, c))
                draw(TOP + 3 + r, PANEL + 2 * c,
                     BRIGHT + next->color + ON(next->color), "[]");
    draw_number(TOP + 7, draw(TOP + 7, PANEL, WHITE, "Rows  "),
                BRIGHT + WHITE, (unsigned)rows);

    draw(TOP + 10, PANEL, WHITE, "Left, Right  move");
    draw(TOP + 11, PANEL, WHITE, "Up           turn");
    draw(TOP + 12, PANEL, WHITE, "Down         one row down");
    draw(TOP + 13, PANEL, WHITE, "Space        drop");
    draw(TOP + 14, PANEL, WHITE, "(or A, D, W and S)");
    draw_help("M: sound   P: pause   Q: quit");
}

static int is_full(int row)
{
    for (int c = 0; c < WIDTH; c++)
        if (!field[row][c])
            return 0;
    return 1;
}

/* The piece stays where it is. Returns 0 if that was the end. */
static int land(void)
{
    static const unsigned char worth[5] = { 0, 5, 15, 30, 60 };  /* tens */
    int full = 0, before = level();

    for (int r = 0; r < piece->size; r++)
        for (int c = 0; c < piece->size; c++)
            if (part(piece, turned, r, c))
                field[y + r][x + c] = (unsigned char)piece->color;

    show();
    for (int r = 0; r < HEIGHT; r++)
        if (is_full(r)) {
            full++;
            for (int c = 0; c < WIDTH; c++)
                draw(TOP + r, LEFT + 2 * c, BLACK + ON(WHITE), "==");
        }
    rows += full;
    score += 5 + (unsigned)(worth[full] * 10 * before);
    game_sound(level() > before ? level_tune : full ? row_tune : land_tune);
    if (full) {
        game_wait(ticks() + 12);        /* for everyone to see it */
        for (int r = 0; r < HEIGHT; r++)
            if (is_full(r)) {
                memmove(field[1], field[0], (size_t)(r * WIDTH));
                memset(field[0], 0, WIDTH);
            }
    }
    return new_piece();
}

static int play(void)
{
    memset(field, 0, sizeof(field));
    in_bag = rows = 0;
    score = 0;
    next = take_shape();
    new_piece();
    show();
    unsigned due = next_due(ticks(), pace());

    for (;;) {
        int down = 0, on = 1;
        int key = game_key(turn_based ? 0 : due);
        if (key == 'p' || key == 'q') {
            key = game_menu("PAUSE", 0);
            if (key == 'n')
                return key;
            due = next_due(ticks(), pace());
        }
        switch (key) {
        case KEY_QUIT:
            return key;
        case KEY_LEFT:
            move(-1, 0);
            break;
        case KEY_RIGHT:
            move(1, 0);
            break;
        case KEY_UP:
            rotate();
            break;
        case ' ':
            while (move(0, 1))
                ;
            down = 1;
            break;
        case KEY_DOWN:
        case KEY_TIME:
            down = 1;
            break;
        }
        if (down) {
            if (!move(0, 1))
                on = land();
            due = next_due(ticks(), pace());
        }
        show();
        if (!on) {
            game_sound(over_tune);
            return game_menu("GAME OVER", 1);
        }
    }
}

int main(const char *args)
{
    return game_run("blocks", args, play);
}
