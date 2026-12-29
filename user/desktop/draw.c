#include "draw.h"

/* The leftmost dot is the highest bit of a byte, but the processor puts the
 * lowest byte first. So all rows of dots are worked out as words whose
 * highest bit is the leftmost dot, and turned round when they are written. */

#define WORDS (SCREEN_PITCH / 4)        /* in a row */

unsigned char screen_bits[SCREEN_H * SCREEN_PITCH]
    __attribute__((aligned(4)));

static struct rect clip = { 0, 0, SCREEN_W, SCREEN_H };
static int origin_x, origin_y;

static unsigned *row_words(int y)
{
    return (unsigned *)(void *)screen_bits + y * WORDS;
}

/* ---- rectangles ---------------------------------------------------------- */

static int max(int a, int b) { return a > b ? a : b; }
static int min(int a, int b) { return a < b ? a : b; }

struct rect common(const struct rect *a, const struct rect *b)
{
    struct rect r = { max(a->x, b->x), max(a->y, b->y), 0, 0 };
    r.w = min(a->x + a->w, b->x + b->w) - r.x;
    r.h = min(a->y + a->h, b->y + b->h) - r.y;
    return r;
}

int overlap(const struct rect *a, const struct rect *b)
{
    struct rect r = common(a, b);
    return r.w > 0 && r.h > 0;
}

int inside(const struct rect *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

void draw_on(int x, int y, const struct rect *area)
{
    static const struct rect screen = { 0, 0, SCREEN_W, SCREEN_H };
    origin_x = x;
    origin_y = y;
    clip = common(area, &screen);
}

struct rect clip_to(const struct rect *r)
{
    struct rect before = clip, on_screen = *r;
    on_screen.x += origin_x;
    on_screen.y += origin_y;
    clip = common(&on_screen, &clip);
    return before;
}

void clip_back(const struct rect *before)
{
    clip = *before;
}

int is_seen(int x, int y, int w, int h)
{
    struct rect r = { x + origin_x, y + origin_y, w, h };
    return overlap(&r, &clip);
}

/* ---- filling ------------------------------------------------------------- */

/* The dots of a row that are to be black, or turned round. All bytes of a
 * pattern are the same, so there is nothing to be swapped in it. */
static unsigned pattern(int color, int y)
{
    switch (color) {
    case BLACK:
    case INVERTED:      return 0xFFFFFFFF;
    case GREY:          return y & 1 ? 0x55555555 : 0xAAAAAAAA;
    /* The other way round, to be seen on the grey ground as well. */
    case GREY_INVERTED: return y & 1 ? 0xAAAAAAAA : 0x55555555;
    case LIGHT_GREY:    return y & 1 ? 0x22222222 : 0x88888888;
    }
    return 0;
}

void fill(int x, int y, int w, int h, int color)
{
    struct rect r = { x + origin_x, y + origin_y, w, h };
    r = common(&r, &clip);
    if (r.w <= 0)
        return;
    int last = r.x + r.w - 1, words = last / 32 - r.x / 32;
    unsigned left = __builtin_bswap32(0xFFFFFFFF >> r.x % 32);
    unsigned right = __builtin_bswap32(0xFFFFFFFF << (31 - last % 32));
    if (words == 0)
        left &= right;
    for (y = r.y; y < r.y + r.h; y++) {
        unsigned *p = row_words(y) + r.x / 32, bits = pattern(color, y);
        unsigned mask = left;
        for (int i = 0; i <= words; i++) {
            if (color >= INVERTED)
                p[i] ^= bits & mask;
            else
                p[i] = (p[i] & ~mask) | (bits & mask);
            mask = i + 1 == words ? right : 0xFFFFFFFF;
        }
    }
}

void frame(int x, int y, int w, int h)
{
    fill(x, y, w, 1, BLACK);
    fill(x, y + h - 1, w, 1, BLACK);
    fill(x, y, 1, h, BLACK);
    fill(x + w - 1, y, 1, h, BLACK);
}

/* ---- what is round ------------------------------------------------------- */

static int square_root(int v)
{
    int r = 0;
    while ((r + 1) * (r + 1) <= v)
        r++;
    return r;
}

/* Row i of an oval begins so many dots further in than its box. All in half
 * dots: the middle of the row is h - 2i - 1 of them above the centre. */
static int oval_inset(int w, int h, int i)
{
    int up = h - 2 * i - 1;
    int half = square_root((h * h - up * up) * w / h * w / h);
    return (w - half) / 2;
}

void fill_oval(int x, int y, int w, int h, int color)
{
    for (int i = 0; i < h; i++) {
        int in = oval_inset(w, h, i);
        fill(x + in, y + i, w - 2 * in, 1, color);
    }
}

void fill_round(int x, int y, int w, int h, int radius, int color)
{
    for (int i = 0; i < radius; i++) {
        int in = oval_inset(2 * radius, 2 * radius, i);
        fill(x + in, y + i, w - 2 * in, 1, color);
        fill(x + in, y + h - 1 - i, w - 2 * in, 1, color);
    }
    fill(x, y + radius, w, h - 2 * radius, color);
}

void draw_line(int x0, int y0, int x1, int y1, int pen)
{
    int dx = max(x0, x1) - min(x0, x1), step_x = x1 > x0 ? 1 : -1;
    int dy = max(y0, y1) - min(y0, y1), step_y = y1 > y0 ? 1 : -1;
    int steps = max(dx, dy), ex = steps / 2, ey = steps / 2;
    for (int i = 0; i <= steps; i++) {
        fill(x0 - pen / 2, y0 - pen / 2, pen, pen, BLACK);
        if ((ex += dx) >= steps) {
            ex -= steps;
            x0 += step_x;
        }
        if ((ey += dy) >= steps) {
            ey -= steps;
            y0 += step_y;
        }
    }
}

/* ---- rows of dots --------------------------------------------------------- */

void draw_row(int x, int y, unsigned bits, int color)
{
    x += origin_x;
    y += origin_y;
    if (y < clip.y || y >= clip.y + clip.h || x <= clip.x - 32 ||
        x >= clip.x + clip.w)
        return;
    if (x < clip.x)
        bits &= 0xFFFFFFFF >> (clip.x - x);
    if (x + 32 > clip.x + clip.w)
        bits &= 0xFFFFFFFF << (x + 32 - clip.x - clip.w);

    /* They lie across two words of the screen. x may be negative. */
    unsigned *p = row_words(y) + (x >> 5);
    unsigned first = __builtin_bswap32(bits >> (x & 31));
    unsigned second = x & 31 ? __builtin_bswap32(bits << (32 - (x & 31))) : 0;
    if (color == GREY) {
        first &= pattern(GREY, y);
        second &= pattern(GREY, y);
    }
    /* A word without any of them may be outside the screen. */
    if (first)
        p[0] = color == WHITE ? p[0] & ~first : p[0] | first;
    if (second)
        p[1] = color == WHITE ? p[1] & ~second : p[1] | second;
}

void draw_picture(const struct picture *p, int x, int y, int inverted)
{
    for (int i = 0; i < p->h; i++) {
        draw_row(x, y + i, p->mask[i], inverted ? BLACK : WHITE);
        draw_row(x, y + i, p->bits[i], inverted ? WHITE : BLACK);
    }
}
