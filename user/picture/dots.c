#include "inside.h"

/* From the dots of a file, in any order and number, to black and white ones in
 * the size that is wanted. */

/* A yellow sun or a light grey arrow would only be some loose dots. So a picture
 * with no more dots than this, an icon, gets darker until the darkest of them
 * is DARK, but not more than MOST times as dark. */
#define SMALL 4096
#define DARK  170
#define MOST  4

static int axis_begin(struct picture_reader *r, struct axis *a,
                      const struct side *side, int screen)
{
    unsigned at = 0, rest = 0;
    a->file = side->dots;
    a->screen = screen;
    a->grid = min(a->file, screen);
    a->at = picture_room(r, (unsigned)(a->file + 1) * sizeof(a->at[0]));
    if (!a->at)
        return 0;
    if (a->grid == a->file) {           /* one to one */
        for (int i = 0; i <= a->file; i++)
            a->at[i] = (unsigned)i * UNIT;
        return 1;
    }
    /* at[i] = i * each / size, without a number that is too large. */
    unsigned size = (unsigned)side->size;
    unsigned each = (unsigned)a->grid * UNIT * (unsigned)side->step;
    for (int i = 0; i < a->file; i++) {
        a->at[i] = at;
        at += each / size;
        rest += each % size;
        if (rest >= size) {
            rest -= size;
            at++;
        }
    }
    a->at[a->file] = (unsigned)a->grid * UNIT;
    return 1;
}

int dots_begin(struct picture_reader *r, const struct side *x,
               const struct side *y, int in_order)
{
    struct dots *d = &r->dots;
    int w = r->want_w, h = r->want_h;
    if (!axis_begin(r, &d->x, x, w) || !axis_begin(r, &d->y, y, h))
        return 0;
    d->all = !in_order || w * h <= SMALL;
    d->times = UNIT;
    unsigned rows = d->all ? (unsigned)d->y.grid : 2;
    /* One more, for the last dot of the file: it gives nothing to what comes
     * behind the row, but it does so, too. */
    d->sum = picture_room(r, (unsigned)(d->x.grid + 1) * sizeof(d->sum[0]));
    d->grid = picture_room(r, (unsigned)d->x.grid * rows * sizeof(d->grid[0]));
    d->near[0] = picture_room(r, 3 * (unsigned)(w + 2));
    d->off[0] = picture_room(r, 3 * (unsigned)(w + 3) * sizeof(d->off[0][0]));
    d->out.words = picture_room(r, (unsigned)(WORDS(w) * h) * 4);
    d->out.w = w;
    d->out.h = h;
    if (r->ended)
        return 0;
    for (int i = 1; i < 3; i++) {
        d->near[i] = d->near[0] + i * (w + 2);
        d->off[i] = d->off[0] + i * (w + 3);
    }
    return 1;
}

/* ---- to the grid -------------------------------------------------------- */

void dots_add(struct dots *d, int x, int step, const unsigned char *bright,
              int n)
{
    const unsigned *at = d->x.at + x;
    for (; n--; at += step) {
        unsigned dark = 255u - *bright++, from = at[0], to = at[1];
        unsigned *sum = d->sum + from / UNIT;
        for (; from / UNIT != to / UNIT; from = (from | (UNIT - 1)) + 1)
            *sum++ += dark * (UNIT - from % UNIT);
        *sum += dark * (to - from);
    }
}

static unsigned short *grid_row(const struct dots *d, int y)
{
    return d->grid + (d->all ? y : y % 2) * d->x.grid;
}

void dots_row(struct dots *d, int y)
{
    unsigned from = d->y.at[y], to = d->y.at[y + 1], n;
    for (; from < to; from += n) {
        unsigned short *row = grid_row(d, (int)(from / UNIT));
        n = UNIT - from % UNIT;
        n = n < to - from ? n : to - from;
        for (int i = 0; i < d->x.grid; i++)
            row[i] += (unsigned short)((d->sum[i] * n + UNIT / 2) / UNIT);
    }
    memset(d->sum, 0, (unsigned)d->x.grid * sizeof(d->sum[0]));
    if (!d->all)
        d->ready = (int)(to / UNIT);
}

void dots_from(struct dots *d, int y)
{
    if (!d->all)
        d->ready = (int)(d->y.at[y] / UNIT);
}

/* ---- to the screen ------------------------------------------------------ */

/* Which dot of the grid is shown at the first one, or at any other one? */
static int shown_at(const struct axis *a, int i)
{
    return a->grid == a->screen ? i :
           (int)((unsigned)i * (unsigned)a->grid / (unsigned)a->screen);
}

int dots_waiting(const struct dots *d)
{
    if (d->next == d->y.screen)
        return d->next > 0;             /* the last one waits for nothing */
    return d->next < d->y.screen && shown_at(&d->y, d->next) < d->ready;
}

/*
 * A row of brightnesses, between those above and below it, becomes a row of
 * dots.
 *
 * First each one gets three times as far away from the mean of its eight
 * neighbours. Thin lines and small letters are only grey in a picture that has
 * become smaller, or has smooth edges: so they stay lines and letters, and
 * faces keep their eyes. An even grey remains what it is, and so does what is
 * only black and white.
 *
 * Then what a dot is brighter or darker than it should be makes up for its
 * neighbours, in Atkinson's way: six of them get an eighth of it each. The rest
 * is dropped, so what is nearly black or white stays clean.
 */
static void make_black(unsigned char *const near[3], unsigned char *out, int w,
                       short *const off[3])
{
    const unsigned char *above = near[0], *here = near[1], *below = near[2];
    for (int x = 0; x < w; x++, above++, here++, below++) {
        int around = above[0] + above[1] + above[2] + here[0] + here[2] +
                     below[0] + below[1] + below[2];
        int v = limit(3 * here[1] - around / 4, 0, 255) + off[0][x + 1];
        int black = v < 128;
        short part = (short)((v - (black ? 0 : 255)) / 8);
        if (black)
            out[x / 8] |= (unsigned char)(0x80 >> x % 8);
        off[0][x + 2] += part;
        off[0][x + 3] += part;
        off[1][x] += part;
        off[1][x + 1] += part;
        off[1][x + 2] += part;
        off[2][x + 1] += part;
    }
}

/* All of the grid is there. */
static void find_times(struct dots *d)
{
    unsigned most = 0;
    for (int i = 0; i < d->x.grid * d->y.grid; i++)
        most = d->grid[i] > most ? d->grid[i] : most;
    most /= UNIT;
    if (most && most < DARK)
        d->times = most * MOST < DARK ? MOST * UNIT : DARK * UNIT / most;
}

/* The next row of the grid, or the same again. */
static void take_row(struct dots *d, int y, unsigned char *row)
{
    int w = d->x.screen, from = shown_at(&d->y, y);
    unsigned short *grid = grid_row(d, from);
    for (int x = 0; x < w; x++) {
        unsigned dark = grid[shown_at(&d->x, x)] * d->times / UNIT;
        row[x + 1] = (unsigned char)(255 - (dark + UNIT / 2) / UNIT);
    }
    row[0] = row[1];
    row[w + 1] = row[w];
    if (!d->all && (y + 1 == d->y.screen || shown_at(&d->y, y + 1) != from))
        memset(grid, 0, (unsigned)d->x.grid * sizeof(grid[0]));
}

int dots_make(struct dots *d)
{
    int w = d->x.screen, y = d->next++;
    unsigned char *last = d->near[0];
    if (y == 0 && w * d->y.screen <= SMALL)
        find_times(d);
    d->near[0] = d->near[1];
    d->near[1] = d->near[2];
    d->near[2] = last;
    if (y < d->y.screen)
        take_row(d, y, last);
    else                                /* there is nothing below the last one:
                                         * the same again */
        memcpy(last, d->near[1], (unsigned)w + 2);
    if (y == 0) {
        memcpy(d->near[1], last, (unsigned)w + 2);
        return w;
    }

    short *used = d->off[0];
    make_black(d->near, (unsigned char *)(d->out.words + (y - 1) * WORDS(w)),
               w, d->off);
    memset(used, 0, (unsigned)(w + 3) * sizeof(used[0]));
    d->off[0] = d->off[1];
    d->off[1] = d->off[2];
    d->off[2] = used;
    return 2 * w;
}
