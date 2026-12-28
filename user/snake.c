#include "game.h"

/* snake: eat, grow, and don't run into anything. */

#define WIDTH  38               /* a cell is two columns wide */
#define HEIGHT 20
#define CELLS  (WIDTH * HEIGHT)

enum { EMPTY, SNAKE, FOOD };

static unsigned char field[CELLS];
static short body[CELLS];       /* where it is, a ring from the tail on */
static int tail, length;
static int x, y, dx, dy;        /* its head, and where that goes */
static int growing;             /* steps for which the tail stays */
static int eaten;
static unsigned score;

static const struct note eat_tune[] = { {880, 3}, {1320, 4}, {0, 0} };
static const struct note level_tune[] = {
    {660, 5}, {880, 5}, {1100, 5}, {1320, 10}, {0, 0}
};
static const struct note over_tune[] = {
    {440, 12}, {330, 12}, {262, 12}, {196, 30}, {0, 0}
};
static const struct note won_tune[] = {
    {523, 12}, {659, 12}, {784, 12}, {1047, 24}, {784, 12}, {1047, 40}, {0, 0}
};

static int level(void)
{
    return game_level(eaten / 5);
}

/* Ticks between two steps. */
static unsigned pace(void)
{
    static const unsigned char ticks[LEVELS] = {
        16, 14, 12, 11, 10, 9, 8, 7, 6, 5
    };
    return ticks[level() - 1];
}

/* Every empty cell is as likely as any other. */
static void place_food(void)
{
    int n = (int)game_random((unsigned)(CELLS - length)), i = 0;
    while (field[i] != EMPTY || n-- > 0)
        i++;
    field[i] = FOOD;
}

static void new_game(void)
{
    memset(field, EMPTY, sizeof(field));
    tail = growing = eaten = 0;
    score = 0;
    y = HEIGHT / 2;
    dx = 1;
    dy = 0;
    for (length = 0; length < 4; length++) {
        x = 3 + length;
        body[length] = (short)(y * WIDTH + x);
        field[body[length]] = SNAKE;
    }
    place_food();
}

static void show(void)
{
    draw_clear();
    draw_status("SNAKE", score, level());
    for (int c = 0; c < 2 * WIDTH + 2; c++) {
        draw(1, c, ON(BLUE), " ");
        draw(HEIGHT + 2, c, ON(BLUE), " ");
    }
    for (int r = 0; r < HEIGHT; r++) {
        draw(r + 2, 0, ON(BLUE), " ");
        draw(r + 2, 2 * WIDTH + 1, ON(BLUE), " ");
        for (int c = 0; c < WIDTH; c++) {
            int what = field[r * WIDTH + c];
            if (what == FOOD)
                draw(r + 2, 2 * c + 1, BRIGHT + RED, "<>");
            else if (what == SNAKE)
                draw(r + 2, 2 * c + 1, BRIGHT + GREEN + ON(GREEN), "()");
        }
    }
    draw(y + 2, 2 * x + 1, BLACK + ON(YELLOW), "oo");
    draw_help(turn_based ? "Arrows or WASD: move   Space: ahead   M: sound   "
                           "P: pause   Q: quit"
                         : "Arrows or WASD: turn   M: sound   P: pause   "
                           "Q: quit");
}

/* Point it where a key says. Returns 0 if that is backwards or nowhere, 1 if
 * it goes there anyway, 2 for a turn. */
static int turn(int key)
{
    int to_x = key == KEY_RIGHT ? 1 : key == KEY_LEFT ? -1 : 0;
    int to_y = key == KEY_DOWN ? 1 : key == KEY_UP ? -1 : 0;
    if ((!to_x && !to_y) || (to_x && to_x == -dx) || (to_y && to_y == -dy))
        return 0;
    if (to_x == dx && to_y == dy)
        return 1;
    dx = to_x;
    dy = to_y;
    return 2;
}

/* Returns 0 if that was the end of it. */
static int step(void)
{
    if (x + dx < 0 || x + dx >= WIDTH || y + dy < 0 || y + dy >= HEIGHT)
        return 0;

    /* The tail goes first: the head may follow it closely. */
    if (growing) {
        growing--;
    } else {
        field[body[tail]] = EMPTY;
        tail = (tail + 1) % CELLS;
        length--;
    }
    int to = (y + dy) * WIDTH + x + dx, what = field[to];
    if (what == SNAKE)
        return 0;
    x += dx;
    y += dy;
    field[to] = SNAKE;
    body[(tail + length++) % CELLS] = (short)to;

    if (what == FOOD) {
        int before = level();
        score += (unsigned)before * 10;
        eaten++;
        growing += 3;
        game_sound(level() > before ? level_tune : eat_tune);
        if (length == CELLS)
            return 0;           /* there is no room for more */
        place_food();
    }
    return 1;
}

static int play(void)
{
    int turned = 0;
    new_game();
    show();
    unsigned due = next_due(ticks(), pace());

    for (;;) {
        int key = KEY_TIME;
        /* One turn for each step. Others that are typed already stay where
         * they are until then: two quick ones are a U-turn of two steps. */
        if (turned && !turn_based)
            game_wait(due);
        else
            key = game_key(turn_based ? 0 : due);

        if (key == 'p' || key == 'q') {
            key = game_menu("PAUSE", 0);
            if (key == 'n')
                return key;
            due = next_due(ticks(), pace());
        }
        if (key == KEY_QUIT)
            return key;
        int way = turn(key);
        turned = way == 2;
        if (key == KEY_TIME || (turn_based && (way || key == ' '))) {
            turned = 0;
            if (!step()) {
                int won = length == CELLS;
                show();
                game_sound(won ? won_tune : over_tune);
                return game_menu(won ? "THE FIELD IS FULL: YOU HAVE WON"
                                     : "GAME OVER", 1);
            }
            due = next_due(due, pace());
        }
        show();
    }
}

int main(const char *args)
{
    return game_run("snake", args, play);
}
