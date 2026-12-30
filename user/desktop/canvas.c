#include "canvas.h"

/* The most that all steps of a picture take together, in bytes: enough for a
 * long afternoon of lines. But a large picture always has some. */
#define KEPT_MOST (256 * 1024)
#define KEPT_LEAST 4            /* times the whole picture */

/* What a step has changed: it is exchanged with what is in the picture. All
 * in whole words, so that no dot has to be moved. */
struct step {
    struct step *older;
    int id;
    int x, y, w, h;             /* x and w in words */
    unsigned words[];
};

static const struct rect nothing;

/* ---- bitmaps ------------------------------------------------------------ */

int new_bitmap(struct bitmap *b, int w, int h)
{
    size_t size = (size_t)(h * WORDS(w)) * sizeof(unsigned);
    *b = (struct bitmap){ w, h, malloc(size) };
    if (b->words)
        memset(b->words, 0, size);
    return b->words != 0;
}

static unsigned *place(const struct bitmap *b, int word, int y)
{
    return b->words + y * WORDS(b->w) + word;
}

int dot(const struct bitmap *b, int x, int y)
{
    return __builtin_bswap32(*place(b, x / 32, y)) >> (31 - x % 32) & 1;
}

/* n words of each row, from one picture into another of the same size. */
static void copy(const struct bitmap *from, const struct bitmap *to, int x,
                 int y, int w, int h)
{
    for (int end = y + h; y < end; y++)
        memcpy(place(to, x, y), place(from, x, y),
               (size_t)w * sizeof(unsigned));
}

/* ---- steps -------------------------------------------------------------- */

static void free_steps(struct step **list)
{
    while (*list) {
        struct step *s = *list;
        *list = s->older;
        free(s);
    }
}

/* What the picture is now has a number: that of the step that led to it. */
static int state(const struct canvas *c)
{
    return c->undo ? c->undo->id : c->bottom;
}

int canvas_changed(const struct canvas *c)
{
    return c->changed.w > 0 || state(c) != c->saved;
}

void canvas_saved(struct canvas *c)
{
    c->saved = state(c);
}

int canvas_init(struct canvas *c, const struct bitmap *b)
{
    memset(c, 0, sizeof(*c));
    c->dots = *b;
    if (!b->words || !new_bitmap(&c->before, b->w, b->h)) {
        free(b->words);
        c->dots.words = 0;
        return 0;
    }
    copy(&c->dots, &c->before, 0, 0, WORDS(b->w), b->h);
    return 1;
}

void canvas_free(struct canvas *c)
{
    free_steps(&c->undo);
    free_steps(&c->redo);
    free(c->dots.words);
    free(c->before.words);
}

void canvas_touch(struct canvas *c, const struct rect *r)
{
    struct rect all = { 0, 0, c->dots.w, c->dots.h }, *old = &c->changed;
    struct rect new = common(r, &all);
    if (new.w <= 0 || new.h <= 0)
        return;
    if (old->w > 0) {
        int right = max(old->x + old->w, new.x + new.w);
        int bottom = max(old->y + old->h, new.y + new.h);
        new.x = min(old->x, new.x);
        new.y = min(old->y, new.y);
        new.w = right - new.x;
        new.h = bottom - new.y;
    }
    *old = new;
}

/* The words that have something of a rectangle in them. */
static struct rect in_words(const struct rect *r)
{
    int first = r->x / 32;
    return (struct rect){ first, r->y, WORDS(r->x + r->w) - first, r->h };
}

struct rect canvas_take_back(struct canvas *c)
{
    struct rect r = c->changed, in = in_words(&r);
    copy(&c->before, &c->dots, in.x, in.y, in.w, in.h);
    c->changed = nothing;
    return r;
}

static int same_row(const struct canvas *c, const struct rect *r, int y)
{
    return memcmp(place(&c->dots, r->x, y), place(&c->before, r->x, y),
                  (size_t)r->w * sizeof(unsigned)) == 0;
}

static int same_column(const struct canvas *c, const struct rect *r, int x)
{
    for (int y = r->y; y < r->y + r->h; y++)
        if (*place(&c->dots, x, y) != *place(&c->before, x, y))
            return 0;
    return 1;
}

/* Leave out what has been touched, but is as it was. */
static struct rect really_changed(const struct canvas *c)
{
    struct rect r = in_words(&c->changed);
    if (c->changed.w <= 0)
        return nothing;
    for (; r.h && same_row(c, &r, r.y); r.y++)
        r.h--;
    while (r.h && same_row(c, &r, r.y + r.h - 1))
        r.h--;
    if (!r.h)
        return nothing;
    for (; same_column(c, &r, r.x); r.x++)
        r.w--;
    while (same_column(c, &r, r.x + r.w - 1))
        r.w--;
    return r;
}

/* The memory for a step of so many words. */
static int size_of(int words)
{
    return (int)sizeof(struct step) + words * (int)sizeof(unsigned);
}

/* Forget the oldest ones until all others take no more than this. */
static void forget_steps(struct canvas *c, int most)
{
    struct step **s = &c->undo;
    for (; *s; s = &(*s)->older) {
        most -= size_of((*s)->w * (*s)->h);
        if (most < 0) {
            c->bottom = (*s)->id;
            free_steps(s);
            return;
        }
    }
}

static int kept(const struct canvas *c)
{
    int bytes = 0;
    for (const struct step *s = c->undo; s; s = s->older)
        bytes += size_of(s->w * s->h);
    return bytes;
}

int canvas_done(struct canvas *c)
{
    struct rect r = really_changed(c);
    int size = size_of(r.w * r.h);
    int all = size_of(WORDS(c->dots.w) * c->dots.h);
    struct step *s;
    if (!r.w) {
        c->changed = nothing;
        return 1;
    }
    free_steps(&c->redo);
    forget_steps(c, max(KEPT_MOST, KEPT_LEAST * all) - size);
    while (!(s = malloc((size_t)size))) {
        if (!c->undo)
            return 0;
        forget_steps(c, kept(c) - 1);   /* one after another */
    }
    *s = (struct step){ c->undo, ++c->last_id, r.x, r.y, r.w, r.h };
    for (int y = 0; y < r.h; y++)
        memcpy(s->words + y * r.w, place(&c->before, r.x, r.y + y),
               (size_t)r.w * sizeof(unsigned));
    c->undo = s;
    copy(&c->dots, &c->before, r.x, r.y, r.w, r.h);
    c->changed = nothing;
    return 1;
}

void canvas_keep(struct canvas *c)
{
    struct rect r = in_words(&c->changed);
    free_steps(&c->undo);
    free_steps(&c->redo);
    c->bottom = ++c->last_id;
    copy(&c->dots, &c->before, r.x, r.y, r.w, r.h);
    c->changed = nothing;
}

/* Undo the first step of one list, and put it into the other. Returns where
 * the dots are that have changed, to the dot. */
static struct rect turn(struct canvas *c, struct step **list,
                        struct step **other)
{
    struct step *s = *list;
    unsigned *kept = s->words;
    unsigned first = 0, last = 0;       /* what changes in these columns */
    int right = s->x + s->w;
    for (int y = s->y; y < s->y + s->h; y++) {
        for (int x = s->x; x < right; x++) {
            unsigned now = *place(&c->dots, x, y);
            if (x == s->x)
                first |= now ^ *kept;
            if (x == right - 1)
                last |= now ^ *kept;
            *place(&c->dots, x, y) = *place(&c->before, x, y) = *kept;
            *kept++ = now;
        }
    }
    *list = s->older;
    s->older = *other;
    *other = s;
    int left = 32 * s->x + __builtin_clz(__builtin_bswap32(first));
    right = 32 * right - __builtin_ctz(__builtin_bswap32(last));
    return (struct rect){ left, s->y, right - left, s->h };
}

struct rect canvas_undo(struct canvas *c)
{
    return turn(c, &c->undo, &c->redo);
}

struct rect canvas_redo(struct canvas *c)
{
    return turn(c, &c->redo, &c->undo);
}

/* ---- filling ------------------------------------------------------------ */

/*
 * The area to be filled grows in a picture of its own, row by row. So it
 * doesn't matter what the pattern is, and it takes the same memory for every
 * maze.
 *
 * This lets it go on in one row: from the dots that it has there already, and
 * from the rows above and below. 1 if there are more now.
 */
static int spread(const struct canvas *c, const struct bitmap *area, int y,
                  int color)
{
    int n = WORDS(area->w), more = 0;
    unsigned next_to = 0;               /* a dot of the word before */
    for (int turn = 0; turn < 2 * n; turn++) {
        int back = turn >= n, i = back ? 2 * n - 1 - turn : turn;
        unsigned open = __builtin_bswap32(*place(&c->dots, i, y));
        unsigned old = __builtin_bswap32(*place(area, i, y)), now = old;
        if (!color)
            open = ~open;
        if (i == n - 1 && area->w % 32)
            open &= ~(0xFFFFFFFF >> area->w % 32);
        if (turn != n)
            now |= next_to;
        if (!back && y > 0)
            now |= __builtin_bswap32(*place(area, i, y - 1));
        if (!back && y < area->h - 1)
            now |= __builtin_bswap32(*place(area, i, y + 1));
        now &= open;
        for (unsigned last = 0; now != last; ) {
            last = now;
            now |= (now << 1 | now >> 1) & open;
        }
        next_to = back ? now >> 31 : now << 31;
        if (now != old) {
            *place(area, i, y) = __builtin_bswap32(now);
            more = 1;
        }
    }
    return more;
}

int canvas_fill(struct canvas *c, int x, int y, const unsigned char *pattern)
{
    static unsigned char waiting[CANVAS_MOST + 2];      /* row y is y + 1 */
    struct bitmap area;
    int color = dot(&c->dots, x, y), top = y, bottom = y;
    if (!new_bitmap(&area, c->dots.w, c->dots.h))
        return 0;
    *place(&area, x / 32, y) = __builtin_bswap32(0x80000000 >> x % 32);
    memset(waiting, 0, sizeof(waiting));
    memset(waiting + y, 1, 3);          /* this one and its neighbours */

    /* Down, up again, and so on, but only where a neighbour has grown. */
    for (int step = 1, more = 1; more; step = -step) {
        more = 0;
        for (y = step > 0 ? 0 : area.h - 1; y >= 0 && y < area.h; y += step) {
            if (!waiting[y + 1])
                continue;
            waiting[y + 1] = 0;
            if (spread(c, &area, y, color)) {
                waiting[y] = waiting[y + 2] = more = 1;
                top = min(top, y);
                bottom = max(bottom, y);
            }
        }
    }

    struct rect r = { 0, top, area.w, bottom - top + 1 };
    canvas_touch(c, &r);
    for (y = top; y <= bottom; y++) {
        /* All bytes of a pattern's row are the same. */
        unsigned bits = pattern[y % 8] * 0x01010101u;
        for (int i = 0; i < WORDS(area.w); i++) {
            unsigned in = *place(&area, i, y), *to = place(&c->dots, i, y);
            *to = (*to & ~in) | (bits & in);
        }
    }
    free(area.words);
    return 1;
}
