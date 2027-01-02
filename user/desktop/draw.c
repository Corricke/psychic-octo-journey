#include "draw.h"
#include "pdf.h"

/* The leftmost dot is the highest bit of a byte, but the processor puts the
 * lowest byte first. So all rows of dots are worked out as words whose
 * highest bit is the leftmost dot, and turned round when they are written. */

unsigned char screen_bits[SCREEN_H * SCREEN_PITCH]
    __attribute__((aligned(4)));

static const struct bitmap screen = {
    SCREEN_W, SCREEN_H, (unsigned *)(void *)screen_bits
};
static const struct bitmap *target = &screen;
static struct rect clip = { 0, 0, SCREEN_W, SCREEN_H };
static int origin_x, origin_y;
int on_paper;

static unsigned *row_words(int y)
{
    return target->words + y * WORDS(target->w);
}

/* ---- rectangles --------------------------------------------------------- */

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
    struct rect all = { 0, 0, target->w, target->h };
    origin_x = x;
    origin_y = y;
    clip = common(area, &all);
}

void draw_into(const struct bitmap *b)
{
    target = b ? b : &screen;
    on_paper = 0;
    struct rect all = { 0, 0, target->w, target->h };
    draw_on(0, 0, &all);
}

void draw_on_paper(const struct bitmap *shapes)
{
    draw_into(shapes);
    on_paper = 1;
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

struct rect seen_part(int x, int y, int w, int h)
{
    struct rect r = { x + origin_x, y + origin_y, w, h };
    return common(&r, &clip);
}

int is_seen(int x, int y, int w, int h)
{
    struct rect r = { x + origin_x, y + origin_y, w, h };
    return overlap(&r, &clip);
}

/* ---- filling ------------------------------------------------------------ */

const unsigned char patterns[PATTERNS][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },     /* white, */
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },     /* black, */
    { 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD },     /* and between */
    { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 },     /* them: GREY, */
    { 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 },     /* LIGHT_GREY */
    { 0x80, 0x00, 0x08, 0x00, 0x80, 0x00, 0x08, 0x00 },
    { 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00 },     /* lines */
    { 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88 },
    { 0x11, 0x22, 0x44, 0x88, 0x11, 0x22, 0x44, 0x88 },
    { 0x88, 0x44, 0x22, 0x11, 0x88, 0x44, 0x22, 0x11 },
    { 0xFF, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 },     /* a grid */
    { 0x82, 0x44, 0x28, 0x10, 0x28, 0x44, 0x82, 0x01 },     /* a net */
    { 0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F },     /* squares */
    { 0xFF, 0x80, 0x80, 0x80, 0xFF, 0x08, 0x08, 0x08 },     /* bricks */
    { 0x18, 0x24, 0x42, 0x81, 0x18, 0x24, 0x42, 0x81 },     /* waves */
    { 0x80, 0x80, 0x41, 0x3E, 0x08, 0x08, 0x14, 0xE3 },     /* scales */
};

/* The dots of a row that are to be black, or turned round. All bytes of a
 * pattern are the same, so there is nothing to be swapped in it. */
static unsigned pattern(int color, int y)
{
    if (color >= PATTERN)
        return patterns[color - PATTERN][y % 8] * 0x01010101u;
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

/* The same for paper, where only these aren't shapes. Else it is null. */
static const unsigned char *grey_pattern(int color)
{
    int i = color >= PATTERN ? color - PATTERN : color == GREY ? 3 :
            color == LIGHT_GREY ? 4 : 0;
    return i > 1 ? patterns[i] : 0;
}

void fill(int x, int y, int w, int h, int color)
{
    struct rect r = { x + origin_x, y + origin_y, w, h };
    r = common(&r, &clip);
    if (r.w <= 0)
        return;
    if (on_paper && grey_pattern(color)) {
        struct rect seen = r;           /* r itself can stay in registers */
        if (r.h > 0)
            pdf_dots(&seen, 0, 0, 0, grey_pattern(color));
        return;
    }
    int last = r.x + r.w - 1, words = last / 32 - r.x / 32;
    unsigned left = __builtin_bswap32(0xFFFFFFFF >> r.x % 32);
    unsigned right = __builtin_bswap32(0xFFFFFFFF << (31 - last % 32));
    if (words == 0)
        left &= right;
    for (y = r.y; y < r.y + r.h; y++) {
        unsigned *p = row_words(y) + r.x / 32, bits = pattern(color, y);
        unsigned mask = left;
        for (int i = 0; i <= words; i++) {
            if (color == INVERTED || color == GREY_INVERTED)
                p[i] ^= bits & mask;
            else
                p[i] = (p[i] & ~mask) | (bits & mask);
            mask = i + 1 == words ? right : 0xFFFFFFFF;
        }
    }
}

void draw_box(int x, int y, int w, int h, int pen, int color)
{
    int across = min(pen, w), down = min(pen, h);
    fill(x, y, w, down, color);
    fill(x, y + h - down, w, down, color);
    fill(x, y, across, h, color);
    fill(x + w - across, y, across, h, color);
}

void frame(int x, int y, int w, int h)
{
    draw_box(x, y, w, h, 1, BLACK);
}

/* ---- what is round ------------------------------------------------------ */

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
    return (w - max(half, 1)) / 2;      /* there is something in each row */
}

void fill_oval(int x, int y, int w, int h, int color)
{
    for (int i = 0; i < h; i++) {
        int in = oval_inset(w, h, i);
        fill(x + in, y + i, w - 2 * in, 1, color);
    }
}

void draw_oval(int x, int y, int w, int h, int pen, int color)
{
    for (int i = 0; i < h; i++) {
        int in = oval_inset(w, h, i), k = i - pen, thick = w - 2 * in;
        if (w > 2 * pen && k >= 0 && k < h - 2 * pen) {
            int inner = pen + oval_inset(w - 2 * pen, h - 2 * pen, k);
            /* In a flat one that isn't enough: it has to join up with the row
             * further out, or a pattern would run out of it. */
            int out = oval_inset(w, h, i < h / 2 ? i - 1 : i + 1);
            thick = max(max(inner, out), in + 1) - in;
        }
        fill(x + in, y + i, thick, 1, color);
        fill(x + w - in - thick, y + i, thick, 1, color);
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

void draw_stroke(int x0, int y0, int x1, int y1, const struct pen *pen)
{
    int n = pen->size;
    int dx = max(x0, x1) - min(x0, x1), step_x = x1 > x0 ? 1 : -1;
    int dy = max(y0, y1) - min(y0, y1), step_y = y1 > y0 ? 1 : -1;
    int steps = max(dx, dy), ex = steps / 2, ey = steps / 2;
    for (int i = 0; i <= steps; i++) {
        if (pen->round)
            fill_oval(x0 - n / 2, y0 - n / 2, n, n, pen->color);
        else
            fill(x0 - n / 2, y0 - n / 2, n, n, pen->color);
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

void draw_line(int x0, int y0, int x1, int y1, int pen)
{
    struct pen square = { pen, 0, BLACK };
    draw_stroke(x0, y0, x1, y1, &square);
}

/* ---- rows of dots ------------------------------------------------------- */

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

void draw_dots(const struct bitmap *b, int x, int y, int color)
{
    const unsigned *row = b->words;
    if (on_paper && color == BLACK) {
        struct rect r = seen_part(x, y, b->w, b->h);
        if (r.w > 0 && r.h > 0)
            pdf_dots(&r, b, x + origin_x, y + origin_y, 0);
        return;
    }
    for (int i = 0; i < b->h; i++, row += WORDS(b->w)) {
        if (!is_seen(x, y + i, b->w, 1))
            continue;
        for (int left = 0; left < b->w; left += 32)
            draw_row(x + left, y + i, __builtin_bswap32(row[left / 32]),
                     color);
    }
}

void draw_bitmap(const struct bitmap *b, int x, int y)
{
    fill(x, y, b->w, b->h, WHITE);
    draw_dots(b, x, y, BLACK);
}

void draw_picture(const struct picture *p, int x, int y, int inverted)
{
    for (int i = 0; i < p->h; i++) {
        draw_row(x, y + i, p->mask[i], inverted ? BLACK : WHITE);
        draw_row(x, y + i, p->bits[i], inverted ? WHITE : BLACK);
    }
}
